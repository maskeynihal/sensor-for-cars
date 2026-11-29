# trip_tracker

GPS (NEO-6M) + accelerometer (GY-61/ADXL335) trip tracker with 3.5" ILI9488 TFT and WiFi dashboard

| | |
|---|---|
| Board | ESP32-S3 DevKitC-1 (N16R8) (`esp32:esp32:esp32s3`) |
| Emulator board | ESP32-S3 DevKitC-1 (`esp32:esp32:esp32s3`) |
| Serial | 115200 baud |
| Status | scaffolded 2026-11-16 |

## Folders

| Path | What | Rule |
|---|---|---|
| `firmware/trip_tracker/` | Uploadable sketch for the real board | Only changed via `make promote`, or by hand when the change cannot be simulated |
| `emulator/wokwi/trip_tracker_sim/` | Sim copy, where changes are made and tested | Same code as firmware once promoted |
| `emulator/wokwi/diagram.json` | Wokwi circuit | Keep in step with `docs/README.md` wiring |
| `emulator/wokwi/scenarios/` | Wokwi automation scenarios | One per behaviour |
| `emulator/native/` | Host tests (`test_*.cpp`) | Run against both copies |
| `docs/` | Wiring, BOM, architecture for this project | |

## Commands

```sh
make test     P=trip_tracker     # host tests, no hardware
make sim      P=trip_tracker     # Wokwi scenarios (needs WOKWI_CLI_TOKEN)
make promote  P=trip_tracker     # sim copy -> firmware
make upload   P=trip_tracker PORT=/dev/cu.usbmodemXXXX
```

## Docs

- [Hardware + wiring](docs/README.md)
- [Software architecture](docs/architecture.md)
