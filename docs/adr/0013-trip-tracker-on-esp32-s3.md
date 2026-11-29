# 0013. trip_tracker on ESP32-S3 DevKitC-1 (N16R8)

- Status: Proposed
- Date: 2026-11-16
- Projects: trip_tracker

Revised 2026-11-16: display changed to hj60's ILI9488 TFT at the owner's request. The OLED / I2C pins (SDA 8, SCL 9) are replaced by the SPI TFT pins below.

## Context

- The user's board was confirmed on 2026-11-16 with `esptool flash-id` on `/dev/cu.usbserial-A5069RR4`:
  ESP32-S3 QFN56 rev v0.2, 8 MB PSRAM, 16 MB flash (N16R8).
- It is the same board type as hj60_coolant ([ADR 0012](0012-hj60-move-to-esp32-s3.md)). Toolchain and Wokwi board
  (`board-esp32-s3-devkitc-1`) are already proven in this repo.
- The project needs: a UART for the GPS, three analog inputs for the accelerometer, an SPI bus for the 3.5" ILI9488 TFT
  (same module as hj60_coolant, [ADR 0010](0010-hj60-ili9488-tft-and-sim-shim.md)), and WiFi for the dashboard (softAP).
- On ESP32 family chips ADC2 cannot be used while WiFi is on. ADC1 can.
- With 11 dB attenuation the S3 ADC reads about 0-3100 mV. `analogReadMilliVolts()` applies the factory calibration.
- The tracker is a standalone unit. It does not share a board with hj60_coolant. The user chose this.
- Power: USB on the bench now. 12 V ignition-switched later (see project docs).

## Options

1. **ESP32-S3 DevKitC-1 N16R8**: have it, WiFi built in, spare UARTs, PSRAM for trip logs. Needs care with ADC choice.
2. **ESP32 DevKit V1**: works, but a different core and sim board than the other project, and not the board in hand.
3. **UNO R4 WiFi / AVR**: 5 V logic and a smaller RAM budget. Not a good fit for GPS + WiFi + web server.

## Decision

Use option 1. FQBN and sim FQBN are both `esp32:esp32:esp32s3`.

Pin allocation (final table lives in `projects/trip_tracker/docs/README.md`):

| Function | Pins | Why |
|---|---|---|
| GPS UART1 | RX GPIO18, TX GPIO17 | UART1 is free. UART0 stays on USB serial for the log. |
| GY-61 X / Y / Z | GPIO4 / 5 / 6 (ADC1) | ADC1 works with WiFi on. Read with `analogReadMilliVolts`. |
| TFT SPI | CS 10, DC 9, RESET 8, MOSI 11, SCK 12 | Same pins as hj60_coolant. FSPI default pins for MOSI/SCK. |
| TFT backlight | LED GPIO13 | hj60 uses 18, but 18 is the GPS RX here. GPIO13 is the default FSPI MISO: the sketch passes MISO = -1 so it stays a GPIO. |
| TFT MISO/SDO | not connected | Write-only bus. |
| Status LED | GPIO21 | Through 330 Ω, active HIGH. |

No I2C bus is used.

GY-61 is powered from 3.3 V so its outputs stay inside the 0-3100 mV ADC range.

## Consequences

- One board type across both ESP32 projects: shared tooling, shared know-how.
- Accelerometer inputs must stay on ADC1. Do not move them to ADC2 pins later.
- ADC noise with WiFi active is a real-hardware question. Plan for oversampling or averaging. Verify on the bench.
- The TFT backlight (60–100 mA) and logic load the DevKit 3V3 LDO together with the ESP32 module and the GY-61. The 3V3
  budget is tight at WiFi TX peaks. The LDO rating is TBD. See the Power section of the project README.
- A missing TFT cannot be detected (MISO not connected).
- Pin choices are Proposed until the project docs and `diagram.json` agree. Any mismatch must be fixed, not guessed.
