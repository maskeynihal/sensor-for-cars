# kline_listener -- software architecture

Listen-only. The sketch never writes to the K-line: UART2 is started with TX = -1, and a test
(`never_transmits_on_kline`) checks that nothing reaches `Serial2`.

## Files

| File | What |
|---|---|
| `kline_listener.ino` | Pins, ADC sampling, UART2 RX, commands, WiFi + web server |
| `kline_sniff.h` | Pure logic, no I/O: line verdict, `FiveBaudDecoder`, `WakeupDetector`, `FrameGrouper`, hex |
| `dashboard.h` | The web page (static HTML + JS polling `/status.json`) |

## Loop

```mermaid
flowchart TD
  S[setup: ADC atten, GPIO8 input, UART2 RX @10400, WiFi AP, web] --> L{loop, every ~1 ms}
  L --> W[watchLine: digitalRead GPIO8 -> 5-baud decoder + fast-init detector]
  W --> U[readUart: bytes -> frame grouper, flush after 15 ms gap]
  U --> A{250 ms since last ADC?}
  A -->|yes| V[read pin 16 + pin 7 taps, classify, log on change / every 5 s]
  A -->|no| C
  V --> C[serial commands, web handleClient]
  C --> L
```

## Detectors

| Detector | Input | Rule |
|---|---|---|
| Line verdict | pin 16 and pin 7 volts (x11 taps) | batt < 8 V: `no_battery`; ratio >= 0.70: `pulled_up`; <= 0.20: `low`; else `mid` |
| 5-baud wake-up | GPIO8 level each loop | Falling edge after >= 250 ms idle high; sample at 100 + 200*k ms; start low, stop high; 8 bits LSB first |
| Fast-init pulse | GPIO8 level each loop | Low pulse 20-30 ms after >= 250 ms idle high |
| Frames | UART2 bytes | Bytes <= 15 ms apart are one frame (K-line P1/P4 <= 20 ms inside a frame, P2/P3 >= 25 ms between) |

UART bytes that arrive during a 5-baud bit (a 10400-baud UART reads a 200 ms low as junk 0x00) are dropped.

GPIO8 rather than GPIO18 for the level: core 3.x won't `digitalRead()` a pin owned by the UART (ADR 0018).

## Timing

| Task | Period | Blocking? |
|---|---|---|
| line watch + UART read | every loop | no |
| ADC taps (8 samples each) | 250 ms | ~no (16 conversions) |
| `line ...` log | 5 s, and on every state change | no |

## Serial protocol

| Line | Meaning |
|---|---|
| `kline_listener boot ok` | setup() finished |
| `wifi ap KLINE-LISTENER pass kl-xxxxxxxx ip 192.168.4.1` / `wifi ap failed` | WiFi state |
| `state <s>: <help>` | verdict changed |
| `line batt=12.31V k=12.05V ratio=0.98 state=pulled_up` | periodic measurement |
| `rx baud=10400 bytes=55 08 08` | one frame heard |
| `init5 addr=0x33` / `init5 framing error` | a 5-baud wake-up decoded / bad stop bit |
| `fastinit wakeup low=25ms` | a fast-init wake-up pulse |
| `baud 9600` / `baud rejected 50` | UART speed changed / refused |

Commands (serial line or `GET /cmd?c=`): `baud <1200..115200>`, `status`, `clear`, `help`.

## Web

| Route | Returns |
|---|---|
| `/` | page (`dashboard.h`) |
| `/status.json` | `{batt, k, ratio, state, help, baud, frames, inits, wakeups, uptime, log[]}` |
| `/cmd?c=<command>` | `ok` / `rejected` / `unknown` |

## Tests

`emulator/native/test_kline_listener.cpp`: 23 tests. Boundaries at exactly 70 % / 20 % / 8 V, divider maths,
frame grouping, 5-baud 0x33 and 0x13, framing error, idle requirement, junk drop, fast-init pulse (25 ms
yes, 50 ms no, no idle no), web, never transmits.

Wokwi `scenarios/line_and_pulses.yaml`: pots on GPIO4/5 and a button on the GPIO18 + GPIO8 node exercise the
verdicts, a 25 ms pulse and a 5-baud 0x33 on a real ESP32-S3 core.
