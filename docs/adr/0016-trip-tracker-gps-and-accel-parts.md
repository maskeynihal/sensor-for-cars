# 0016. New parts: NEO-6M GPS and GY-61 (ADXL335); reuse hj60's ILI9488 TFT

- Status: Proposed
- Date: 2026-11-16
- Projects: trip_tracker

Revised 2026-11-16: display changed to hj60's ILI9488 TFT at the owner's request. The 0.96" SSD1306 OLED row is replaced by the TFT row.

## Context

New parts for the repo (the TFT is not new: it is reused from hj60_coolant). Specs and sources:

| Part | Key specs | Source |
|---|---|---|
| u-blox NEO-6M on GY-NEO6MV2 | UART NMEA, 9600 baud default, operating -40 to +85 C | [u-blox NEO-6 datasheet](https://content.u-blox.com/sites/default/files/products/documents/NEO-6_DataSheet_(GPS.G6-HW-09005).pdf) |
| GY-61 (ADXL335) | Analog 3-axis, about +-3 g, ratiometric about 330 mV/g at 3.3 V, zero-g about Vs/2, operating -40 to +85 C | Datasheet mirror: https://www.abelectronics.co.uk/viewpdf/adxl335. Verify against the analog.com primary PDF. |
| 3.5" ILI9488 480x320 SPI TFT | 3.3 V logic, write-only (MISO not connected), library `DIYables_TFT_SPI` 1.0.3. Backlight about 60–100 mA. Already chosen for hj60_coolant ([ADR 0010](0010-hj60-ili9488-tft-and-sim-shim.md)). Operating temperature: TBD, check the seller's listing. | existing, [hj60 docs](../../projects/hj60_coolant/docs/README.md) |

- Both new parts are rated -40 to +85 C. A car cabin in sun can approach that. Under the hood exceeds it.
- Harsh-driving thresholds have no industry standard. About 0.3 g is common:
  https://arxiv.org/html/2304.10591v2, https://www.geotab.com/au/blog/what-is-g-force/.
- Breakout boards add their own regulators and level behaviour. Check the exact GY-61 board: supply range and
  output filtering caps, TBD on hardware.

## Options

1. **NEO-6M + GY-61 + ILI9488 TFT**: cheap, common, simple interfaces, matches stock on hand. The TFT matches hj60.
2. **Digital IMU (MPU6050 / ADXL345 I2C)**: no ADC issues, but not the part chosen.
3. **Newer GNSS (NEO-M8N)**: better but costs more and not needed.

## Decision

Option 1. Mount in the cabin only. Thresholds stay tunable constants at the top of the sketch.

## Consequences

- Cabin mounting only. Do not place in the engine bay.
- The TFT backlight adds 60–100 mA, which the DevKit 3V3 LDO carries. Tight at WiFi TX peaks, rating TBD (project README, Power).
- The TFT module is larger than the OLED: the enclosure size is TBD.
- The TFT LCD temperature range is TBD. It may be narrower than the GPS and the GY-61.
- GY-61 values must be confirmed against the analog.com datasheet before final scaling constants are set.
- GPS cold start needs sky view, so bench tests indoors may show no fix.
- Analog accelerometer output on the ESP32 ADC is noisy. Needs averaging and a measured zero-g offset per unit.
- Sim stand-ins for these parts: [ADR 0015](0015-trip-tracker-wokwi-standins.md).
