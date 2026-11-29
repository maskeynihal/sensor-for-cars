# kline_tester

K-line tester: NPN transmit + resistor receive; ISO 9141 / KWP2000 5-baud and fast init sweeps, auto-baud, read-only requests

| | |
|---|---|
| Board | ESP32-S3 DevKitC-1 (N16R8) (`esp32:esp32:esp32s3`), ADR 0017 |
| Emulator board | ESP32-S3 DevKitC-1 (`esp32:esp32:esp32s3`) |
| Serial | 115200 baud |
| Status | sim + firmware built, 39 host tests passing against a simulated ECU (2026-11-27). Wokwi scenario written but not run (free-tier minutes used up). Not yet built or run on real hardware. |

## Using it in the car

1. Build the circuit in [docs/README.md](docs/README.md) and bench-test it first (section *Bench test*).
2. Flash it once: `make upload P=kline_tester PORT=/dev/cu.usbmodemXXXX`.
3. Plug it into the OBD port, ignition on, ESP32 on the Mac's USB: `make monitor P=kline_tester`, or join the
   WiFi `KLINE-TESTER` (password printed at boot) and open http://192.168.4.1/.
4. `check` - pin 7 should read near battery voltage with `idle=high` (the tester supplies the pull-up).
5. `sweep quick` - 12 attempts (fast init to 0x33/0x10/0x11/0x13, 5-baud to 0x33/0x13/0x10/0x11 at 10400 and
   9600). Stops at the first `session open ...`. `sweep full` tries 11 addresses at 3 speeds; `sweep scan`
   tries every 5-baud address (about 6 minutes).
6. Once a session is open it reads `01 00`, `21 01`, `1A 80` by itself. Try more with `send 21 02` etc.
   Only read services are allowed (ADR 0020): `send 04` is refused.

What the failure messages tell you:

| Message | Means |
|---|---|
| `line stuck low` | Pin 7 stays low even with our pull-up: short to ground, NPN stuck on, or the ECU holding it |
| `line did not go low` | We drove the line but pin 7 stayed high: dead NPN / base resistor / wiring |
| `no echo: bytes not heard back` | The line moves but our own bytes don't come back: RX tap problem |
| `init5 sync timeout` | Address sent cleanly, nobody answered: wrong address, or the ECU doesn't use this wake-up |
| `init5 heard 0xNN (not 0x55)` | **Something answered**, at a different speed: try the same address at 9600 / 4800 |
| `init5 keyword timeout` / `no inverted address` | ECU started answering then stopped: timing or protocol mismatch, worth a capture |
| `fast no response` | Wake-up and StartComm sent (and echoed), no reply |

## Folders

| Path | What | Rule |
|---|---|---|
| `firmware/kline_tester/` | Uploadable sketch for the real board | Only changed via `make promote`, or by hand when the change cannot be simulated |
| `emulator/wokwi/kline_tester_sim/` | Sim copy, where changes are made and tested | Same code as firmware once promoted |
| `emulator/wokwi/diagram.json` | Wokwi circuit | Keep in step with `docs/README.md` wiring |
| `emulator/wokwi/scenarios/` | Wokwi automation scenarios | One per behaviour |
| `emulator/native/` | Host tests (`test_*.cpp`) | Run against both copies |
| `docs/` | Wiring, BOM, architecture for this project | |

## Commands

```sh
make test     P=kline_tester     # host tests, no hardware
make sim      P=kline_tester     # Wokwi scenarios (needs WOKWI_CLI_TOKEN)
make promote  P=kline_tester     # sim copy -> firmware
make upload   P=kline_tester PORT=/dev/cu.usbmodemXXXX
make monitor  P=kline_tester PORT=/dev/cu.usbmodemXXXX   # serial log + commands
```

## Docs

- [Hardware + wiring](docs/README.md)
- [Software architecture](docs/architecture.md)
- Decisions: [ADR 0017](../../docs/adr/0017-kline-probes-on-esp32-s3.md), [0018](../../docs/adr/0018-kline-level-sampling-on-second-gpio.md), [0019](../../docs/adr/0019-kline-drive-by-tx-inversion.md), [0020](../../docs/adr/0020-kline-read-only-and-ecu-model-tests.md)
- Electrical front end: [ADR 0021](../../docs/adr/0021-kline-electrical-front-end.md)
- Idea: [docs/ideas/2026-11-27-kline-probes.md](../../docs/ideas/2026-11-27-kline-probes.md)
