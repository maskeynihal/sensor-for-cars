# 0017. K-line probes on ESP32-S3: two projects, listener and tester

- Status: Proposed
- Date: 2026-11-27
- Projects: kline_listener, kline_tester

## Context

- The owner's Toyota Land Cruiser 100 (HDJ100R, 1HD-FTE diesel) uses Toyota MOBD on the OBD port's K-line
  (pin 7). Its service manual reportedly says the engine ECU follows ISO 14230 (KWP2000).
- A cheap Bluetooth "ELM327 v1.5" clone (YMIOT YM B02 board) connects to CAN cars but never gets an answer from
  this car. Tested from a Mac on 2026-11-27: every protocol, every K-line address and speed the ELM327 command set
  offers, all ending in `BUS INIT: ...ERROR`. The clone also answers `OK` to invalid commands (`ATXYZ`, `ATQQQ`,
  `ATIB99`), so its Toyota-specific settings were probably never applied.
- An ESP32 gives direct control of the K-line: any wake-up, address, speed and timing, plus visibility of every
  byte (including partial or malformed replies). The owner asked for two builds: one with resistors only, one with
  an NPN transistor.
- The repo's existing ESP32 choice is the ESP32-S3 DevKitC-1 (N16R8): ADR 0012, ADR 0013.

## Options

1. **One project with a "listen only" switch**: less duplication, but one firmware has to support two different
   circuits, and a resistor-only build could be told to transmit when it physically can't.
2. **Two projects, `kline_listener` (resistors, never transmits) and `kline_tester` (NPN + resistors)**: each
   firmware matches exactly one circuit; the listener is safe to plug in anywhere because it has no transmit path.
3. **Classic ESP32 or ESP32-C3**: cheaper, but a new board for the repo, and the owner already has S3 boards.

## Decision

Option 2 on the ESP32-S3 DevKitC-1 (FQBN `esp32:esp32:esp32s3`, Wokwi `board-esp32-s3-devkitc-1`), output over
USB serial plus a WiFi softAP web page (`KLINE-LISTENER` / `KLINE-TESTER`, http://192.168.4.1/).

Pin allocation (both projects, so the same perfboard can carry either circuit):

| Signal | GPIO | Why |
|---|---|---|
| K-line RX (UART2) | 18 | Free on N16R8; digital only, so ADC2 + WiFi don't matter |
| K-line level sampling | 8 | Second input on the RX node (ADR 0018) |
| K-line TX (tester only) | 17 | UART2 TX, not a strapping pin |
| ADC pin 7 tap | 4 | ADC1 (ADC2 can't be read with WiFi on) |
| ADC pin 16 tap | 5 | ADC1 |

GPIO 26-37 are flash/PSRAM on the N16R8 and are avoided, as are strapping pins 0, 3, 45, 46.

## Consequences

- Easier: each project's tests and docs describe one circuit. The listener can't disturb the car.
- Harder: some code is duplicated (line verdict, ADC taps, web page pattern). Accepted: the two sketches are small.
- Watch: the tester is a *diagnostic* tool, read-only by construction (ADR 0020). Nothing here proves the Land
  Cruiser answers; the tests prove the firmware matches the ISO 9141-2 / KWP2000 model only.
