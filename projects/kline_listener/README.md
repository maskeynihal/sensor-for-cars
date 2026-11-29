# kline_listener

Listen-only K-line probe: measures OBD pin 7 vs battery and sniffs any K-line traffic (two resistor taps, no transmit)

| | |
|---|---|
| Board | ESP32-S3 DevKitC-1 (N16R8) (`esp32:esp32:esp32s3`), ADR 0017 |
| Emulator board | ESP32-S3 DevKitC-1 (`esp32:esp32:esp32s3`) |
| Serial | 115200 baud |
| Status | sim + firmware built, 23 host tests passing, Wokwi `line_and_pulses` passing (2026-11-27). Not yet built or run on real hardware. |

## Using it in the car

1. Build the circuit in [docs/README.md](docs/README.md). It only listens: there is no transmit path.
2. Flash it once: `make upload P=kline_listener PORT=/dev/cu.usbmodemXXXX`.
3. Plug it into the OBD port, ignition on, ESP32 on the Mac's USB:
   `make monitor P=kline_listener`, or join the WiFi `KLINE-LISTENER` (password printed at boot) and open
   http://192.168.4.1/ on the iPhone.
4. Read the verdict:

| `state` | Means |
|---|---|
| `pulled_up` | Pin 7 sits near battery voltage: something on the K-line pulls it up. An ECU is there. |
| `mid` | Pin 7 part-way up: a weak pull-up loaded by the probe, or the line is being driven. |
| `low` | **Inconclusive.** On ISO 9141 the *tester* supplies the pull-up, so an idle ECU line can read low even when it's wired. Try `kline_tester`. |
| `no_battery` | Pin 16 below 8 V: the probe isn't reading the car's battery (plug, ignition, wiring). |

5. Sniffing: with a Y-splitter, run the listener next to another tool (the ELM327, or Techstream). It logs the
   other tool's wake-up (`init5 addr=0x33`, `fastinit wakeup low=25ms`) and every frame either side sends
   (`rx baud=10400 bytes=...`). Change speed with `baud 9600`.

## Folders

| Path | What | Rule |
|---|---|---|
| `firmware/kline_listener/` | Uploadable sketch for the real board | Only changed via `make promote`, or by hand when the change cannot be simulated |
| `emulator/wokwi/kline_listener_sim/` | Sim copy, where changes are made and tested | Same code as firmware once promoted |
| `emulator/wokwi/diagram.json` | Wokwi circuit | Keep in step with `docs/README.md` wiring |
| `emulator/wokwi/scenarios/` | Wokwi automation scenarios | One per behaviour |
| `emulator/native/` | Host tests (`test_*.cpp`) | Run against both copies |
| `docs/` | Wiring, BOM, architecture for this project | |

## Commands

```sh
make test     P=kline_listener     # host tests, no hardware
make sim      P=kline_listener     # Wokwi scenarios (needs WOKWI_CLI_TOKEN)
make promote  P=kline_listener     # sim copy -> firmware
make upload   P=kline_listener PORT=/dev/cu.usbmodemXXXX
make monitor  P=kline_listener PORT=/dev/cu.usbmodemXXXX   # serial log + commands
```

## Docs

- [Hardware + wiring](docs/README.md)
- [Software architecture](docs/architecture.md)
- Decisions: [ADR 0017](../../docs/adr/0017-kline-probes-on-esp32-s3.md), [0018](../../docs/adr/0018-kline-level-sampling-on-second-gpio.md)
- Electrical front end: [ADR 0021](../../docs/adr/0021-kline-electrical-front-end.md)
- Idea: [docs/ideas/2026-11-27-kline-probes.md](../../docs/ideas/2026-11-27-kline-probes.md)
