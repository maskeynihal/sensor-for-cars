# 0015. Wokwi stand-ins: neo6m-gps custom chip and potentiometers for GY-61

- Status: Proposed
- Date: 2026-11-16
- Projects: trip_tracker

Revised 2026-11-16: display changed to hj60's ILI9488 TFT at the owner's request. The display stand-in is added below.

## Context

- Wokwi has no NEO-6M GPS part and no ADXL335. It has an MPU6050 only.
  [Supported hardware](https://docs.wokwi.com/getting-started/supported-hardware).
- The Wokwi chips API supports UART: https://docs.wokwi.com/chips-api/uart. Chips are built with
  `wokwi-cli chip compile`. [ADR 0011](0011-hj60-wokwi-sender-chip.md) already uses this pattern.
- The chips API analog docs say the virtual ADC reference is 5 V: https://docs.wokwi.com/chips-api/analog.
  This may disagree with the 3.3 V ESP32 reading, TBD in sim.
- The MPU6050 is digital I2C. It would test a different code path than the real analog GY-61.

## Options

1. **MPU6050 as accelerometer stand-in**: exists, but wrong interface and wrong sketch code.
2. **Skip sim for these parts**: loses the wiring/boot/serial/TFT check.
3. **Custom chip `neo6m-gps` plus three `wokwi-potentiometer` parts for X/Y/Z**: matches real interfaces.

## Decision

Option 3.

- `neo6m-gps` chip: UART, emits RMC and GGA sentences with valid checksums. Controls: fix, speed, course, sats,
  silent (no output).
- GY-61 stand-in: three potentiometers on GPIO4/5/6. Position 0..1 maps to 0..3.3 V.
- Display stand-in: `wokwi-ili9341` (320x240) on the same SPI pins as the real ILI9488, through the `DIYables_TFT_SPI_SimShim` library, the same approach as hj60 ([ADR 0010](0010-hj60-ili9488-tft-and-sim-shim.md)). The shim must be added under `emulator/wokwi/shims/` and listed in `SIM_SHIMS` (not yet done).
- The chip and `diagram.json` live under `emulator/wokwi/`. The .ino stays identical to firmware (hard rule 2).

## Consequences

- Wokwi proves wiring, boot, serial output and TFT text (on the 320x240 stand-in).
- g-math correctness is proven by native tests, not Wokwi, because of the 5 V ADC reference caveat.
- Wokwi softAP and the web dashboard are not exercised in sim. Dashboard JSON is tested natively.
- Chip source is more code to maintain. Keep its sentences in sync with the parser tests ([ADR 0014](0014-trip-tracker-own-nmea-parser.md)).
