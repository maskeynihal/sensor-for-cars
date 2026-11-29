# Idea: Car trip tracker (GPS + accelerometer)

- Date: 2026-11-16
- Status: Building -> projects/trip_tracker
- Board: ESP32-S3 DevKitC-1 N16R8 ([ADR 0013](../adr/0013-trip-tracker-on-esp32-s3.md))

## Problem

No record of how a trip went: where, how fast, how hard the driving was. Want speed and position from GPS, plus
harsh braking, harsh acceleration and hard cornering events from an accelerometer. View it live on a 3.5" TFT, on
a phone over WiFi, and in a serial log.

## Sketch of a solution

- Inputs (sensors): u-blox NEO-6M GPS (GY-NEO6MV2, UART, 9600 baud NMEA). GY-61 (ADXL335, analog 3-axis, +-3 g).
- Outputs (display, buzzer, relay, radio): 3.5" ILI9488 480x320 SPI TFT (same as hj60_coolant; revised 2026-11-16, was a 0.96" SSD1306 OLED). WiFi softAP with a web dashboard. Serial log.
- Power (12 V car / USB / battery): USB on the bench now. 12 V ignition-switched feed later. Front end is documented
  in `projects/trip_tracker/docs/`.
- Where it mounts: cabin only. Both sensors are rated -40 to +85 C ([ADR 0016](../adr/0016-trip-tracker-gps-and-accel-parts.md)).
  Accelerometer must be fixed rigidly and level, GPS antenna needs sky view (dash top or near the windscreen).

## Open questions

- Event thresholds for harsh brake / accel / corner: TBD. About 0.3 g is common in the literature. No industry
  standard. Make them tunable.
- Axis orientation and mounting calibration (zero-g offset, gravity removal when not level): TBD.
- Trip storage (RAM only, or flash/PSRAM log across power cycles): TBD.
- How the final 12 V front end is wired and fused: TBD (see project docs).
- Does the GY-61 analog output stay stable enough on the S3 ADC with WiFi on: TBD, check on real hardware.
- Whether to swap in a 3.3 V-only supply for the GY-61 or keep the module's on-board regulator: TBD.

## Notes / links

- Decisions: [0013 board and pins](../adr/0013-trip-tracker-on-esp32-s3.md),
  [0014 own NMEA parser](../adr/0014-trip-tracker-own-nmea-parser.md),
  [0015 Wokwi stand-ins](../adr/0015-trip-tracker-wokwi-standins.md),
  [0016 parts](../adr/0016-trip-tracker-gps-and-accel-parts.md)
- Harsh driving thresholds: https://arxiv.org/html/2304.10591v2, https://www.geotab.com/au/blog/what-is-g-force/
