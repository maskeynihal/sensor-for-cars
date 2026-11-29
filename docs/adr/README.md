# Architecture Decision Records

Format: [0000-template.md](0000-template.md). New ADR: `/adr <title>` (Claude Code), or copy the template.

| # | Decision | Status | Scope |
|---|---|---|---|
| [0001](0001-record-architecture-decisions.md) | Record architecture decisions | Accepted | all |
| [0002](0002-arduino-cli-and-vendored-libraries.md) | arduino-cli with vendored `libraries/` | Accepted | all |
| [0003](0003-projects-layout-firmware-vs-emulator.md) | `projects/<name>/` with separate firmware + emulator copies | Accepted | all |
| [0004](0004-two-tier-emulation.md) | Native host tests + Wokwi | Accepted | all |
| [0005](0005-sim-display-shim-sh1106.md) | SH1106 → SSD1306 shim for Wokwi | Accepted | water_monitor |
| [0006](0006-water-monitor-sim-on-avr-uno.md) | water_monitor sim on AVR Uno | Accepted | water_monitor |
| [0007](0007-hj60-coolant-on-esp32-devkit.md) | hj60_coolant on ESP32 DevKit V1 | Superseded by 0012 | hj60_coolant |
| [0008](0008-hj60-read-oem-sender-ratiometric.md) | Read the OEM gauge sender ratiometrically | Proposed | hj60_coolant |
| [0009](0009-hj60-12v-power-front-end.md) | 12 V automotive power front end | Proposed | hj60_coolant |
| [0010](0010-hj60-ili9488-tft-and-sim-shim.md) | ILI9488 TFT, DIYables library, ILI9341 shim in Wokwi | Accepted | hj60_coolant |
| [0011](0011-hj60-wokwi-sender-chip.md) | Custom Wokwi chip for the mode B sender circuit | Accepted | hj60_coolant |
| [0012](0012-hj60-move-to-esp32-s3.md) | hj60_coolant moves to ESP32-S3 DevKitC-1 (N16R8) | Accepted | hj60_coolant |
| [0013](0013-trip-tracker-on-esp32-s3.md) | trip_tracker on ESP32-S3 DevKitC-1 (N16R8), pin allocation | Proposed | trip_tracker |
| [0014](0014-trip-tracker-own-nmea-parser.md) | Own NMEA parser instead of TinyGPSPlus | Proposed | trip_tracker |
| [0015](0015-trip-tracker-wokwi-standins.md) | Wokwi stand-ins: neo6m-gps chip + potentiometers for GY-61 | Proposed | trip_tracker |
| [0016](0016-trip-tracker-gps-and-accel-parts.md) | New parts: NEO-6M GPS, GY-61 (ADXL335), ILI9488 TFT reuse | Proposed | trip_tracker |
| [0017](0017-kline-probes-on-esp32-s3.md) | K-line probes on ESP32-S3: two projects, listener and tester | Proposed | kline_listener, kline_tester |
| [0018](0018-kline-level-sampling-on-second-gpio.md) | Sample the K-line level on a second GPIO, not the UART RX pin | Accepted | kline_listener, kline_tester |
| [0019](0019-kline-drive-by-tx-inversion.md) | Drive the K-line by toggling UART TX inversion | Proposed | kline_tester |
| [0020](0020-kline-read-only-and-ecu-model-tests.md) | K-line tester: read-only allowlist and a simulated ECU for tests | Proposed | kline_tester |
| [0021](0021-kline-electrical-front-end.md) | K-line electrical front end: taps, clamps, pull-up, NPN protection | Proposed | kline_listener, kline_tester |
