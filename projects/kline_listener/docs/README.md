# kline_listener -- hardware

Listen-only probe for the OBD port's K-line (pin 7). Resistors and clamp diodes only: there is no transmit path,
so it can't disturb the car. Values follow the hardware review of 2026-11-27 (datasheet figures from the
[ESP32-S3 datasheet v2.2](https://documentation.espressif.com/esp32-s3_datasheet_en.pdf) and
[onsemi BAT54](https://www.onsemi.com/pdf/datasheet/bat54lt1-d.pdf)).

## Bill of materials

| Ref | Qty | Part | Notes |
|---|---|---|---|
| U1 | 1 | ESP32-S3 DevKitC-1 (N16R8) | ADR 0017 |
| R1 | 1 | 220k 1 % 0.25 W metal film | pin 7 -> RX node (top) |
| R2 | 1 | 100k 1 % | RX node -> GND (bottom). Ratio 0.3125: HIGH guaranteed at >= 7.9 V on the line |
| R3, R4 | 2 | 1k | RX node -> GPIO18, RX node -> GPIO8 (limits contention at power-up and clamp current) |
| R5 | 1 | 1M 1 % | pin 7 -> ADC node (top) |
| R6 | 1 | 100k 1 % | ADC node -> GND |
| R7 | 1 | 100k 1 % | pin 16 -> battery node. **Solder it at the plug end** of the lead, so a short draws < 0.2 mA |
| R8 | 1 | 10k 1 % | battery node -> GND |
| C1, C2 | 2 | 100 nF X7R | across R6 and R8 (ADC source impedance) |
| D1-D3 | 3 | BAT54S (SOT-23), or 2x BAT85 / BAT43 per node on a breadboard | clamp each node to 3V3 and GND. **Not 1N5819**: too much capacitance and leakage for these high-impedance nodes |
| J1 | 1 | OBD-II male plug / pigtail | don't push loose jumpers into the car's socket |
| F1 | (1) | 250 mA fast fuse, inline (optional here) | R7 at the plug already limits a fault |

BAT54S pinout (SOT-23, check the marking): pin 1 = anode of the lower diode -> GND, pin 2 = cathode of the upper
diode -> 3V3, pin 3 = common -> the node. With two through-hole diodes per node: one with its anode on the node and
cathode on 3V3, one with its anode on GND and cathode on the node.

## Wiring

| From | Through | To | Notes |
|---|---|---|---|
| OBD pin 7 (K-line) | R1 220k | RX node | |
| RX node | R2 100k | GND | |
| RX node | D1 BAT54S | 3V3 / GND | clamp |
| RX node | R3 1k | GPIO18 | UART2 RX |
| RX node | R4 1k | GPIO8 | level sampling (ADR 0018) |
| OBD pin 7 | R5 1M | ADC node | |
| ADC node | R6 100k ∥ C1 100 nF | GND | |
| ADC node | D2 BAT54S | 3V3 / GND | |
| ADC node | wire | GPIO4 | ADC1_CH3 |
| OBD pin 16 (battery) | R7 100k (at plug) | battery node | |
| battery node | R8 10k ∥ C2 100 nF | GND | |
| battery node | D3 BAT54S | 3V3 / GND | |
| battery node | wire | GPIO5 | ADC1_CH4 |
| OBD pin 4 + pin 5 | wire | ESP32 GND | chassis + signal ground |

Loading on pin 7: 320k ∥ 1.1M ≈ 248k (about 48 µA at 12 V). That's roughly 490 times weaker than a tester's 510 ohm
pull-up. If the ECU has its own pull-up R_e, pin 7 reads VB × 248k / (248k + R_e): 10k gives 0.96, 47k gives 0.84,
and 100k gives 0.71, right at the `pulled_up` threshold. With no ECU pull-up, it reads `low`, which is inconclusive.

## Power and ground

- The ESP32 is powered from USB. **Keep the Mac on battery while plugged into the car.**
- If the Mac is charged from the car (cigarette-socket charger, car USB, inverter), the USB cable's ground runs in
  parallel with the chassis path to OBD pin 4. Charge current then flows through the DevKit, causing offsets and
  noise on the taps, or a burnt cable.
- A wall charger may or may not be earthed: measure before connecting (check M5).
- Alternative: power the ESP32 from the car (ADR 0009 front end: fuse, reverse diode, TVS, 40-60 V buck) and use
  only the WiFi page.
- Draw from the car is about 0.1-0.2 mA through the taps. Don't leave it plugged in while parked.

## Checks before trusting a reading

| # | How | Expect |
|---|---|---|
| M1 | Probe unplugged, ignition ON, multimeter: pin 16 to pin 5, then pin 7 to pin 5 | battery voltage; pin 7 at the ECU's idle level (about battery, or about 0 V) |
| M2 | Probe plugged in: pin 7 again | drops no more than about 5 %; more means a weak ECU pull-up |
| M3 | Probe plugged in: RX node at idle; 3V3 at the DevKit | node >= 2.6 V; 3V3 at 3.25-3.35 V |
| M4 | Compare `batt=` / `k=` in the log with M1 | within about 0.6 V (ADC ±50 mV × 11) |
| M5 | Before any USB link: Mac USB-C shell to OBD pin 4, DC and AC volts, on battery and on each charger | < 0.1 V DC and < 1 V AC, otherwise use WiFi only |
| M6 | Scope (if available): the ECU's low level during a reply | under 2.6 V |

## Accuracy

- ADC at 11 dB: 0-2.9 V usable, ±50 mV, so ±0.55 V at the connector through the ×11 taps. The 0.70 / 0.20
  ratio thresholds have margin for that.
- The 1M/100k tap has a 9 ms time constant: during traffic the pin 7 reading is an average, not the idle level.
- BAT54 leakage rises in a hot cabin: allow 0.1-0.5 V error on the pin 7 reading. 470k/47k keeps the ×11 ratio
  (no firmware change) and halves it.

## Sim vs real differences

| Real hardware | Emulator (Wokwi) | Why |
|---|---|---|
| ESP32-S3 DevKitC-1 (N16R8) | `board-esp32-s3-devkitc-1` | same chip |
| Divider taps on pin 7 / pin 16 | potentiometers `kline` / `batt` on GPIO4 / GPIO5 | Wokwi has no analog front end; pots set the tap voltage directly |
| K-line on RX node (GPIO18 + GPIO8) | 10k pull-up + button `kpulse` on GPIO18 + GPIO8 | released = idle high, pressed = line low |
| Wokwi ADC reads about +0.14 V high | | scenarios check states, not exact volts |
