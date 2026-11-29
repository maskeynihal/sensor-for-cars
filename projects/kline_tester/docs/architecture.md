# kline_tester -- software architecture

## Files

| File | What |
|---|---|
| `kline_tester.ino` | Pins, line drive, init state machine, session, commands, WiFi + web |
| `kline_proto.h` | Pure protocol: timing constants, checksum, KWP / ISO 9141 frames, parser, 5-baud bits, keywords, read-only allowlist, hex |
| `dashboard.h` | Web page |

## Driving the line (ADR 0019)

UART2 stays attached to GPIO17 / GPIO18. The NPN inverts, so TX is inverted with
`uart_set_line_inverse(UART_NUM_2, UART_SIGNAL_TXD_INV)`, and an idle UART leaves the line high.
`setLineLow(true)` clears the inversion: idle TX is then high, the NPN is on, and the line is low. 5-baud bits
and the fast-init 25 ms low are made this way, and normal bytes go through the UART. The level is read back on
GPIO8 (ADR 0018). UART2 is begun once at boot; speed changes use `uart_set_baudrate()` so TX is never
re-attached (no glitch between attempts). The loop watchdog is on.

## State machine

```mermaid
stateDiagram-v2
  [*] --> IDLE
  IDLE --> BUS_IDLE: init5 / fast / sweep
  BUS_IDLE --> 5B_BITS: 300 ms idle high (W5), 5-baud
  BUS_IDLE --> FAST_LOW: 300 ms idle high (W5), fast
  BUS_IDLE --> fail: line stuck low (1.3 s)
  5B_BITS --> 5B_SYNC: 10 bits x 200 ms (line-low check at 5 ms)
  5B_SYNC --> 5B_KB: 0x55 within W1 (300 ms)
  5B_SYNC --> fail: timeout / other byte (speed mismatch?)
  5B_KB --> 5B_W4: KB1, KB2
  5B_W4 --> 5B_ECHO: after 30 ms send ~KB2
  5B_ECHO --> 5B_INVADDR: echo matches
  5B_INVADDR --> SESSION: ~address
  FAST_LOW --> FAST_HIGH: 25 ms (line-low check at 5 ms)
  FAST_HIGH --> REQ_ECHO: after 25 ms send StartComm
  REQ_ECHO --> REQ_RESP: own bytes echoed
  REQ_RESP --> SESSION: response (C1 kb1 kb2) / data
  REQ_RESP --> REQ_RESP: 7F xx 78 response pending (5 s)
  SESSION --> REQ_ECHO: probe / send / keep-alive every 2 s
  fail --> GAP: sweeping
  fail --> IDLE: single attempt
  GAP --> BUS_IDLE: next attempt after 600 ms
```

After 3 failed exchanges in a session: `session lost`, back to IDLE.

## Timing (kline_proto.h)

| Name | Value | Spec |
|---|---|---|
| W5 idle before init | 300 ms | ISO 9141-2 / 14230-2 |
| 5-baud bit | 200 ms | |
| W1 sync wait | 300 ms (+20) | 20-300 ms |
| W2 / W3 keyword waits | 50 ms each | spec 5-20 / 0-20: slack for Toyota |
| W4 before ~KB2 | 30 ms | 25-50 ms |
| W4 max for ~address | 60 ms | |
| Fast init low / total | 25 / 50 ms | TiniL 25 +-1, TWup 50 +-1 |
| P2 response wait | 50 ms (5 s after 7F xx 78) | |
| P1 gap ends a frame | 20 ms | |
| Keep-alive | 2 s | P3 max 5 s |

## Sweeps

| Kind | Attempts |
|---|---|
| `quick` | fast 0x33, 0x10, 0x11, 0x13; 5-baud 0x33, 0x13, 0x10, 0x11 at 10400 and 9600 (12) |
| `full` | fast and 5-baud for 0x33, 0x01, 0x10-0x18; 5-baud at 10400, 9600, 4800 (44) |
| `scan` | 5-baud 0x00-0x7F at 10400 (128, about 6 min) |

A sweep stops at the first `session open`.

## Safety (ADR 0020)

`isReadOnlyService()` allows 01 02 03 05 06 07 09 0A 13 17 18 1A 21 22 3E 81 82. It is checked in `send` and
again in `sendService()`, the only function that frames a request. Refused requests never reach `Serial2`.

## Serial protocol

The full list of log lines is in the sketch header. The key ones:

| Line | Meaning |
|---|---|
| `attempt 3/12 init5 addr=0x13 baud=9600` | an init attempt starts |
| `init5 ok kb=08 08 proto=iso9141` / `fast ok kb=EF 8F proto=kwp2000` | the ECU answered the wake-up |
| `session open method=... addr=0x.. baud=... proto=... kb=.. ..` | ready for requests |
| `tx ...` / `rx ...` / `data ...` | request frame / raw response / response data |
| `refused 04: not a read-only service` | blocked by the allowlist |

## Tests

- `test_kline_proto.cpp` (10): known-good frames (`C1 33 F1 81 66`, `81 10 F1 81 03`, `68 6A F1 01 00 C4`),
  parsing (length in format byte, separate length byte, ISO), bad and incomplete frames, 5-baud bit patterns,
  keywords, allowlist, hex.
- `test_kline_tester.cpp` (29): every init path and failure message against `ecu_model.h`, plus spec timing:
  - W5, the 200 ms start bit, W4 25-50 ms, the 25 ms fast-init low
  - echo and collision
  - dead NPN, dead RX tap, line held low
  - response pending, keep-alive, session lost
  - sweeps that find 0x13 at 9600 and that finish empty
  - stop, bad arguments, web
- Mutation checks run: allowlist + 0x04 (3 tests fail), W4 = 10 ms (timing test fails).
- Wokwi `scenarios/line_drive_and_echo.yaml` (NOT gate = NPN, no ECU): proves the TX-inversion line drive and
  echo on a real core. **Not run yet** (free-tier quota).
