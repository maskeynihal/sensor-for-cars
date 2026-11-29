# kline_tester -- hardware

K-line tester for the OBD port: an NPN transistor transmits (pulls pin 7 low), and resistor taps receive. It
supplies the ISO 9141 tester pull-up itself. Values follow the hardware review of 2026-11-27 (datasheet figures
from the [ESP32-S3 datasheet v2.2](https://documentation.espressif.com/esp32-s3_datasheet_en.pdf) and
[onsemi BAT54](https://www.onsemi.com/pdf/datasheet/bat54lt1-d.pdf); transistor and TVS ratings marked
"check" are from memory, so confirm them against the part you buy).

## Bill of materials

| Ref | Qty | Part | Notes |
|---|---|---|---|
| U1 | 1 | ESP32-S3 DevKitC-1 (N16R8) | ADR 0017 |
| F1 | 1 | 250 mA fast fuse, 5×20 mm inline holder (or Bourns MF-R010 PTC) | on the pin 16 lead, **within 5 cm of the plug**, before it splits |
| RPU | 1 | **1k 1 W metal oxide** (e.g. Vishay PR01), or 510 ohm 2 W | tester pull-up, +B -> pin 7. A 0.25 W / 0.5 W part runs at 100 % of rating at 16 V if the line is held low |
| D4 | 1 | SMBJ26A TVS, unidirectional | cathode to pin 7, anode to GND. Clamps negative swings and spikes (check: ~28.9 V breakdown) |
| D5 | 1 | 1N4148 or BAS16 | in series with the collector: anode to pin 7, cathode to Q1 collector. Blocks reverse battery / negative spikes |
| Q1 | 1 | **MPSA06** (TO-92) / MMBTA06 (SOT-23), 80 V; or PN2222A / BC547 | **not S8050** (25 V, check) or plain 2N2222 (30 V, check). TO-92 pinouts differ: check yours |
| RB | 1 | 1k | GPIO17 -> base (~2.5 mA base current: saturates at 29 mA collector) |
| RBE | 1 | 10k | base -> emitter. Keeps Q1 off while the ESP32 boots or the pin is detached |
| R1 | 1 | 22k 1 % | pin 7 -> RX node (ratio 0.3125: HIGH at >= 7.9 V, LOW at <= 2.6 V) |
| R2 | 1 | 10k 1 % | RX node -> GND |
| R3, R4 | 2 | 1k | RX node -> GPIO18, RX node -> GPIO8 |
| R5, R6 | 2 | 100k 1 %, 10k 1 % | pin 7 ADC tap (×11) |
| R7, R8 | 2 | 100k 1 %, 10k 1 % | +B ADC tap (×11) |
| C1, C2 | 2 | 100 nF X7R | across R6, R8 |
| D1-D3 | 3 | BAT54S (or 2x BAT85 / BAT43 per node) | clamp each tap node to 3V3 and GND |
| J1 | 1 | OBD-II male plug / pigtail | |

**Don't put a TVS on the pin 16 lead itself.** It would try to clamp the whole car's load dump and fail short. The
fuse is the protection there.

## Wiring

| From | Through | To | Notes |
|---|---|---|---|
| OBD pin 16 | F1 250 mA | +B node | at the plug |
| +B | RPU 1k 1 W | OBD pin 7 | ISO 9141 tester pull-up |
| OBD pin 7 | D4 SMBJ26A (cathode at pin 7) | GND | |
| OBD pin 7 | D5 1N4148 (anode at pin 7) | Q1 collector | line low becomes ~1 V, still < 0.2 × battery |
| Q1 emitter | wire | GND | |
| GPIO17 | RB 1k | Q1 base | UART2 TX, inverted in firmware: TX high = line low |
| Q1 base | RBE 10k | GND | |
| OBD pin 7 | R1 22k | RX node | |
| RX node | R2 10k | GND | |
| RX node | D1 BAT54S | 3V3 / GND | |
| RX node | R3 1k | GPIO18 | UART2 RX (hears our own bytes as echo, plus the ECU) |
| RX node | R4 1k | GPIO8 | level sampling (ADR 0018) |
| OBD pin 7 | R5 100k -> node -> R6 10k ∥ C1 | GND | node + D2 clamp -> GPIO4 (ADC1_CH3) |
| +B | R7 100k -> node -> R8 10k ∥ C2 | GND | node + D3 clamp -> GPIO5 (ADC1_CH4) |
| OBD pin 4 + 5 | wire | ESP32 GND | |

Pins: GPIO4, 5, 8, 17 and 18 aren't strapping pins (those are 0, 3, 45, 46). GPIO17 resets as an input, so
the 10k keeps Q1 off through reset and flashing. GPIO4 and 5 are on ADC1, which works with WiFi on.

## Power and ground

- ESP32 from USB with the **Mac on battery**. A Mac charging from the car puts the USB ground in parallel with
  the chassis path: ground offset, noise, or a burnt cable.
- Alternatively, power the ESP32 from the car (ADR 0009 front end) and use only the WiFi page.
- Worst case: if the line is held low (stuck transmit, shorted transistor), RPU dissipates 0.26 W at 16 V for
  1k (0.5 W for 510 ohm), and 0.68 W at a 26 V jump start for 1k. Hence 1 W, and the fuse.
- The loop watchdog resets a hung sketch. After a reset, GPIO17 is an input and the 10k turns Q1 off, which
  releases the line.
- Don't leave it plugged in while parked: the pull-up holds battery voltage on the K-line of unpowered ECUs.

## Bench test (before the car)

1. 12 V bench supply (or the car battery through F1) on +B and GND, nothing on pin 7 except the tester itself.
2. `check`: expect `k=` close to `batt=` and `idle=high`.
3. `fast 10`: there's no ECU, so expect `fast no response`.
   - Not `line did not go low`: that would mean the transistor or base resistor is wrong.
   - Not `no echo`: that would mean the RX tap is wrong.
4. `init5 33`: expect `init5 sync timeout` after about 2.6 s.
5. Heat check: with the ESP32 unplugged, connect Q1's base to a 3.3 V source through a 1k resistor for 10 s
   (line held low). RPU must stay under about 60 °C.

## Checks before trusting a reading

| # | How | Expect |
|---|---|---|
| M1 | Tester unplugged, ignition ON: pin 16 and pin 7 to pin 5 | battery; the ECU's own idle level |
| M4 | `batt=` / `k=` vs a multimeter | within about 0.6 V |
| M5 | Before any USB link: Mac USB-C shell to OBD pin 4 (DC + AC), on battery and each charger | < 0.1 V DC, < 1 V AC |
| M6 | Scope: the ECU's low level in a reply | < 2.6 V |
| M7 | Scope: GPIO17 and pin 7 at boot and during a `sweep` | one short low at boot only, none between attempts |
| M8 | Line forced low 10 s | RPU < 60 °C |

## Sim vs real differences

| Real hardware | Native tests | Wokwi | Why |
|---|---|---|---|
| NPN + pull-up on pin 7 | `ecu_model.h` reads the line from the TX-inversion mock | NOT gate `npn` (GPIO17 -> inverted -> GPIO18 + GPIO8) | same logic: TX high = line low |
| Toyota 1HD-FTE ECU | simulated ISO 9141 / KWP2000 ECU with faults | none (no ECU: every init must fail cleanly) | no real ECU on the bench |
| ADC taps | `sim::analogMv` | pots `kline` / `batt` | |
| Protection parts (fuse, TVS, diode) | not modelled | not modelled | electrical only |
