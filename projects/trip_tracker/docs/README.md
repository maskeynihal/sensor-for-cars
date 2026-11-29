# trip_tracker -- hardware

A standalone car trip tracker. It reads a NEO-6M GPS (position, speed, heading, time) and a GY-61 / ADXL335 analog
accelerometer (longitudinal, lateral and vertical g). It shows the live trip on a 3.5" ILI9488 480x320 SPI TFT (the same module as `hj60_coolant`) and serves a
WiFi dashboard from its own access point (softAP). It flags harsh braking, harsh acceleration and hard cornering.
Software side: [architecture.md](architecture.md).

The unit is passive. It has no outputs into the car and taps nothing except one fused, ignition-switched 12 V feed
(stage 2). It shares nothing with `hj60_coolant`.

Keep this file in step with `emulator/wokwi/diagram.json`.

Status: design. Stage 1 is the bench build on USB. Stage 2 is hard-wired 12 V in the car.

Display change (2026-11-16): the display moved from a 0.96" SSD1306 I2C OLED to the 3.5" ILI9488 SPI TFT, at the
owner's request. The sim copy (`emulator/wokwi/trip_tracker_sim`) and `diagram.json` already use the TFT. The
uploadable `firmware/trip_tracker` still has the OLED code until the next promote, so it does not match this file
yet. Nothing in this file is verified on real hardware. The TFT sim shim folder is not in the project yet (see
[Sim vs real differences](#sim-vs-real-differences)).

## Bill of materials

Prices are approximate (USD, 2026, AliExpress / Pololu / LCSC class) and only a guide.

### Stage 1: bench (USB)

| Qty | Part | Part number / example | ~Cost | Notes |
|---|---|---|---|---|
| 1 | ESP32-S3 DevKitC-1, N16R8 | Espressif ESP32-S3-DevKitC-1-N16R8 (or clone) | owned | Module ESP32-S3-WROOM-1-N16R8, **rated −40 to 65 °C** (octal PSRAM variant), not 85 °C. GPIO26–37 are flash/PSRAM: do not use them. |
| 1 | GPS breakout | GY-NEO6MV2 (u-blox NEO-6M, ceramic patch on u.FL, backup cell, onboard 3.3 V LDO) | 6 | 3–5 V in, 3.3 V logic. 9600 8N1 NMEA, 1 Hz default. |
| 1 | Accelerometer breakout | GY-61 (ADXL335, ±3 g analog, onboard LDO, usually XC6206 "662K") | 4 | Some boards regulate to 3.0 V instead of 3.3 V. Measure in step B4. |
| 1 | TFT | ILI9488 3.5" 480x320 SPI TFT module, 9-pin header (same part as [hj60_coolant](../../hj60_coolant/docs/README.md), [ADR 0010](../../../docs/adr/0010-hj60-ili9488-tft-and-sim-shim.md)) | TBD | 3.3 V logic. MISO not connected. Library `DIYables_TFT_SPI`. Pin order varies: **wire by the silkscreen, not by position**. Check the LED pin (see the next row and step B3). Operating temperature: TBD, check the seller's listing. |
| (optional) | Backlight switch: NPN (2N2222 / S8050) + 1 kΩ base resistor, or a logic-level MOSFET | | 0.2 | Only if the module has **no** transistor on the LED pin (the backlight pulls 60–100 mA, far more than a GPIO should source). The other option, as on hj60's wiring page: tie LED to 3V3 (always on, no dimming). Switch polarity depends on how the module wires its backlight: TBD on hardware. |
| 1 | Status LED, 3 mm or 5 mm, **red or amber** | Vf ≈ 2 V | 0.1 | External, on GPIO21 (see [Status LED](#status-led)). Not green/blue/white: those are Vf ≈ 3 V and give only ~1 mA at 3.3 V. |
| (optional) | 3 × 1 MΩ resistors | GPIO4/5/6 to GND | 0.05 | Makes a broken X/Y/Z wire read near 0 V, so `FAULT_RAIL` trips reliably (a floating pin can read anything). Shifts gain/offset by ~3%, which the tumble absorbs **only if fitted before calibration**. |
| 1 | 330 Ω resistor, 1/4 W | | 0.02 | LED series resistor, ~4 mA |
| 1 | USB cable (to the DevKit **UART** port) | | owned | Power and serial console on the bench |
| - | Perfboard, JST-XH (or other locking) connectors, hook-up wire 24–26 AWG, heat-shrink | | 5 | No breadboard or loose Dupont wires in the car |
| 1 | Enclosure, ABS/PC, vented, size TBD | Hammond 1591 series or similar | 5+ | Main unit: ESP32 + GY-61 rigidly inside. TFT in a front window. A 3.5" module is roughly 85–100 mm wide, so 100x60 mm is too small: measure the module first. |

### Stage 2: 12 V front end (car)

Follows [ADR 0009](../../../docs/adr/0009-hj60-12v-power-front-end.md) (fuse, reverse protection, TVS, wide-input buck
into the 5V pin).

| Qty | Ref | Part | Part number / example | ~Cost | Notes |
|---|---|---|---|---|---|
| 1 | F1 | Fuse tap ("add-a-fuse") + **1 A** blade fuse | Match the car's fuse type (ATO / Mini / Low-profile mini / Micro2) | 5 | On an ignition-switched or ACC fuse in the cabin fuse box |
| 1 | D1 | Series Schottky, 100 V, ≥1 A | STPS2H100A (SMA, 100 V 2 A) or SS210 | 0.5 | Reverse polarity and negative pulses. 100 V rating rides through ISO 7637 pulse 1 at the tap's source impedance. |
| 1 | D2 | TVS, unidirectional, 28 V standoff, 600 W | SMBJ28A (V_BR 31.1 V min, V_C 45.4 V at I_pp) | 0.3 | Survives a 24–26 V jump start; clamps below the buck's 50 V max. Upgrade to SMCJ28A / SM8S28A for a car without central load-dump clamping. |
| 1 | C1 | 47–100 µF, 50 V, low-ESR electrolytic, 105 °C | e.g. Panasonic EEU-FR1H470 | 0.3 | Input bulk after the TVS |
| 1 | C2 | 1 µF, 50 V, X7R ceramic | | 0.1 | Input HF decoupling, at the buck input pins |
| 1 | U1 | Buck 5 V, 5.3–50 V in, 3.2 A | **Pololu D36V28F5** (#3782) | 15 | ≤3 mA no-load quiescent, reverse protected to 40 V (Pololu). Do **not** use MP1584 / LM2596 / "mini-360" modules (28–40 V max input). |
| 1 | J1 | 2-pin locking connector for 12 V in | e.g. Molex Micro-Fit 3.0 or JST-VH | 1 | Strain-relieved at the enclosure |
| - | | 0.5 mm² (20 AWG) automotive wire (FLRY / TXL), red + black, ring terminal M6 for ground | | 3 | |

Optional supply-voltage sense (logs the car voltage and lets the firmware checkpoint on a sag; see
[Power](#power)):

| Qty | Ref | Part | Notes |
|---|---|---|---|
| 1 | R1 | 100 kΩ 1% 0603/1206 or 1/4 W | Top of divider, from V_PROT (after D1) |
| 1 | R2 | 10 kΩ 1% | Bottom of divider, to GND |
| 1 | C3 | 100 nF X7R | GPIO7 node to GND (RC filter, low source impedance for the ADC) |
| 1 | R3 | 1 kΩ | Series between the divider node and GPIO7 |
| 1 | D3 | BAT54S (SOT-23) | Clamp on the GPIO7 side: to 3V3 and GND |

Front-end total about USD 25 with the Pololu buck. Whole unit about USD 45 plus the DevKit.

**Alternative for stage 2 (simplest):** a good-quality 12 V socket → USB adapter into the DevKit's UART USB port, as
`hj60_coolant` does. No soldering on 12 V, but transient handling is unknown, and the plug can fall out. The optional
supply sense is not possible this way.

## Pins

ESP32-S3 pin rules (from [ADR 0012](../../../docs/adr/0012-hj60-move-to-esp32-s3.md)): avoid the strapping pins 0, 3,
45 and 46, USB 19/20, flash/PSRAM 26–37, JTAG 39–42 and UART0 43/44 (console). ADC1 is GPIO1–10 and works with WiFi;
ADC2 does not.

| Function | GPIO | Peripheral | Note |
|---|---|---|---|
| GPS TX → ESP RX | **18** | UART1 RX | `Serial1.begin(9600, SERIAL_8N1, 18, 17)`. Pass the pins explicitly. |
| ESP TX → GPS RX | **17** | UART1 TX | Only needed to configure the GPS (rate, UBX). The GPS forgets its config without its backup cell, so re-send it at every boot. |
| Accel X (car forward) | **4** | ADC1_CH3 | `analogReadMilliVolts`, 12 dB attenuation (the core default; older name "11 dB"), range about 0–3100 mV |
| Accel Y (car left) | **5** | ADC1_CH4 | |
| Accel Z (car up) | **6** | ADC1_CH5 | |
| Supply sense (optional) | **7** | ADC1_CH6 | 100k/10k divider from V_PROT, so 1 V at the pin = 11 V at V_PROT. Leave unconnected in stage 1. |
| TFT RESET | **8** | GPIO out | Same as hj60 |
| TFT DC/RS | **9** | GPIO out | Same as hj60 |
| TFT CS | **10** | FSPI CS | Same as hj60 |
| TFT MOSI/SDI | **11** | FSPI MOSI | FSPI default. Same as hj60 |
| TFT SCK | **12** | FSPI SCK | FSPI default. Same as hj60 |
| TFT LED (backlight) | **13** | GPIO out | hj60 uses 18, but 18 is the GPS RX here. GPIO13 is the S3's default FSPI MISO, so the sketch calls `SPI.begin(12, -1, 11, -1)` (MISO = -1) to keep it a plain GPIO. Check that in the firmware before you promote. |
| TFT MISO/SDO | not connected | | Write-only bus. The firmware cannot read anything back from the TFT. |
| Status LED (external) | **21** | GPIO out | Active HIGH, through 330 Ω to LED anode, cathode to GND |
| GPS PPS | not connected | | Spare if needed later (suggest GPIO16) |
| Onboard RGB LED | not used | | GPIO48 (board v1.0) or GPIO38 (v1.1). See [Status LED](#status-led). |

None of the used pins is a strapping, USB, JTAG, flash or PSRAM pin. No I2C bus is used. Spare pins: 1, 2, 14, 15, 16, 47 (and 38 or 48,
whichever is not the RGB LED).

### Status LED

External LED on GPIO21. Reasons:

- The onboard RGB LED moved between board revisions: **GPIO48 on DevKitC-1 v1.0, GPIO38 on v1.1**. Clones (for
  example YD-ESP32-S3) use GPIO48 and sometimes need an "RGB" solder jumper bridged. A plain LED works the same on
  every board.
- It is a plain digital pin, so the native tests (`sim::pinLevel`) and Wokwi can check it, and it can sit in the
  enclosure front panel. The onboard LED is hidden once the board is in a box.

To find which revision you have, for the case where you want to use the onboard LED too:

1. Look at the back of the PCB. The silkscreen says `ESP32-S3-DevKitC-1 V1.0` or `V1.1`.
2. If there is no marking (clone), flash a test sketch that calls `rgbLedWrite(48, 0, 0, 40)`, then
   `rgbLedWrite(38, 40, 0, 0)`. Blue = 48, red = 38. Nothing lit = check for an unbridged "RGB" jumper.

## Wiring

Wire colours are a suggestion. Keep them consistent: red = 5 V, orange = 3V3, black = GND.

| From | To | Wire | Notes |
|---|---|---|---|
| DevKit **5V** | GPS VCC | red | The breakout LDO makes 3.3 V. Gives the LDO headroom and keeps the GPS's 67 mA peak off the DevKit 3.3 V regulator. Do step B5 first. |
| DevKit GND | GPS GND | black | |
| GPS TX | GPIO18 | white | 3.3 V logic. Check it is ≤3.4 V before you connect (B5). |
| GPIO17 | GPS RX | grey | |
| DevKit **3V3** | GY-61 VCC | orange | Not 5V. On 3V3 the X/Y/Z outputs can never exceed 3.3 V on any GY-61 variant, with or without an LDO. |
| DevKit GND | GY-61 GND | black | Same GND pin block as the ADC reference; keep this wire short |
| GY-61 X | GPIO4 | violet | Keep the module's 0.1 µF output caps. They set ~50 Hz bandwidth and give the ADC a low-impedance source (ADXL335 output is ~32 kΩ). |
| GY-61 Y | GPIO5 | green | |
| GY-61 Z | GPIO6 | brown | |
| GY-61 ST | not connected | | Self-test. Leave open (internal pull-down). |
| DevKit **3V3** | TFT VCC | orange | Same as hj60. Many 3.5" modules accept 3.3–5 V on VCC and carry their own regulator, with a selector or jumper for 3.3 V: check yours (B3). The backlight then loads the DevKit 3V3 LDO: see [Power](#power). |
| DevKit GND | TFT GND | black | |
| GPIO10 | TFT CS | blue | 3.3 V logic |
| GPIO8 | TFT RESET | yellow | |
| GPIO9 | TFT DC/RS | cyan | |
| GPIO11 | TFT SDI (MOSI) | blue/white | |
| GPIO12 | TFT SCK | yellow/white | |
| GPIO13 | TFT LED | pink | Straight to the module's LED pin only if B3 shows it draws under about 20 mA. Otherwise via the backlight switch (BOM), or tie LED to 3V3. |
| TFT SDO (MISO) | not connected | | |
| GPIO21 | 330 Ω → LED anode | any | LED cathode to GND |
| Stage 2: buck 5 V OUT | DevKit **5V** pin | red, 22 AWG | **USB must be unplugged** whenever the buck feeds the 5V pin (see Power) |
| Stage 2: buck GND | DevKit GND | black, 22 AWG | |
| Stage 2 optional: divider node (R1/R2) | R3 1 kΩ → GPIO7 | white/red | C3 and D3 at GPIO7 |

Bench schematic (stage 1):

```
 USB (UART port) ── DevKit 5V ──┬── GPS VCC    GPS TX ──► GPIO18
                                │              GPS RX ◄── GPIO17
                  DevKit 3V3 ───┼── GY-61 VCC  X ► GPIO4   Y ► GPIO5   Z ► GPIO6
                                └── TFT VCC    GPIO10 ► CS   GPIO8 ► RESET   GPIO9 ► DC
                                               GPIO11 ► SDI  GPIO12 ► SCK    GPIO13 ► LED   (SDO open)
                  GPIO21 ──[330 Ω]──►|── GND   (status LED)
                  GND common to all modules
```

## Power

### Stage 1: USB (now)

- Power through the DevKit's **UART** USB port (the one that enumerates as `/dev/cu.usbserial-*`). That port is also
  the console.
- Budget at 5 V: ESP32-S3 with softAP about 100–150 mA average, WiFi TX peaks about 350–500 mA; GPS 40–67 mA; TFT
  logic about 10–20 mA plus backlight 60–100 mA (hj60's figure, module-dependent: measure it in B3); GY-61 0.35 mA;
  LED 4 mA. Total **about 220–340 mA average, about 700 mA peak**. The average fits any USB 2.0 port (500 mA). The
  peak is above 500 mA for a few ms, so use a good cable and a 1 A or larger charger or power bank. If it resets
  on a laptop port, that is why.
- The DevKit 3.3 V LDO carries the ESP32 module, the GY-61, the LED and the TFT (logic, and the backlight too when
  TFT VCC is on 3V3). The GPS is on 5 V, so the LDO does not carry it.
- **Flag: the 3V3 budget is tight at the peak.** Estimate: module WiFi TX peak 350–500 mA + TFT 70–120 mA + GY-61 and
  LED about 5 mA = **about 430–630 mA**. The LDO rating of the DevKitC-1: **TBD**, I could not confirm it from here.
  Read the part and its rating on your board's schematic. Assume about 600 mA until then. Peaks are a few ms
  and the board has bulk capacitance, so this is a risk, not a fault. What to do:
  1. Measure in B7: watch the 3V3 pin during WiFi TX (scope, or a meter in min/max mode). Below 3.0 V = too tight.
  2. If it is tight, and the module has an onboard regulator that accepts 5 V on VCC, feed TFT VCC from the 5V pin
     instead. The backlight current then comes from 5 V, not from the LDO. Check the module first (B3). The wiring
     above keeps 3V3, as specified.
  3. Dim the backlight (lower duty) if the sketch supports it. Less current, less heat.

### Stage 2: 12 V hard-wired (later)

```
 Fuse box ignition/ACC fuse ── fuse tap ── F1 1 A ──► D1 STPS2H100A ──┬── V_PROT ──┬───────────┬── U1 D36V28F5 VIN
                                                       (A→K)          │            │           │      VOUT ── DevKit 5V
                                                                  D2 SMBJ28A     C1 47µ/50V  C2 1µ   GND ─── DevKit GND
                                                                  (K to V_PROT)    │           │
 Chassis ground bolt (cabin) ──────────────────────────────────────────┴────────────┴───────────┴── GND
                                                       V_PROT ── R1 100k ──┬── R3 1k ──┬── GPIO7   (optional)
                                                                           R2 10k     C3 100n, D3 BAT54S to 3V3/GND
                                                                           GND
```

Design notes:

- **Feed: ignition-switched (or ACC).** The unit is fully unpowered when the car is off, so the **parked quiescent
  current is 0 mA**. Do not use a constant feed: the Pololu draws up to 3 mA with no load and the ESP32 far more.
  Pick a cabin fuse that is live in ACC and ON (the 12 V socket fuse is often a good choice). Check it with a meter
  (step C1).
- **Fuse F1 1 A** in the tap's added slot, as close to the fuse box as possible. Normal draw is about 0.15 A at 12 V,
  about 0.3 A at a 6 V crank dip (TFT included). A WiFi TX peak at 6 V is about 0.65 A: still under the fuse.
- **D1 series Schottky**: reverse battery (−14 V) is blocked, nothing conducts and the fuse does not blow. It also
  blocks negative ISO 7637 pulse 1 (−75/−100 V), which the TVS alone could not absorb. Cost: about 0.4–0.6 V drop at 0.2 A (check the STPS2H100A datasheet curve;
  measure it in step F5).
- **D2 SMBJ28A** after D1: standoff 28 V, so a 24–26 V jump start does not make it conduct. It clamps load dump
  (Test B, 35 V clamped) and pulse 3b to about 45 V, under the D36V28F5's 50 V maximum. A car without a centrally
  clamped alternator (Test A, 79–101 V) needs a bigger part (SM8S28A).
- **U1 Pololu D36V28F5**: 5.3–50 V input (plus about 0.5–1 V dropout at load), 5 V out, 3.2 A, reverse protected to
  40 V. 5 V goes into the DevKit **5V** pin, never 3V3, never 12 V.
- **Cranking**: 6 V at the tap minus 0.5 V (D1) is about 5.5 V. The buck then drops out to about 4.5–5 V, and the
  DevKit LDO still holds 3.3 V down to about 3.7 V on 5V. A deep crank can still reset the ESP32 (brownout). That is
  acceptable: it boots in about 1 s, and the GPS backup cell gives a hot start.
- **Ignition off = instant power loss.** No hold-up is planned. The firmware must checkpoint the trip to flash
  periodically (see [architecture.md](architecture.md#fail-safe-behaviour)). With the optional supply sense, it can
  also checkpoint when V_PROT starts to fall.
- **Ground**: ring terminal on a cabin chassis bolt near the fuse box, with paint removed (step C2). This is a
  sensor-less unit (no ADC taps on car signals), so ground offset only matters for the supply-sense reading.
- **USB and 12 V at the same time: DON'T.** It has not been verified whether the DevKitC-1 (or a clone) has a diode
  between the USB VBUS and the 5V header pin. Without one, the buck back-feeds the laptop's USB port. Until step B2
  shows a diode, unplug the 12 V connector J1 before you plug in USB. For serial logs in the car, power from USB only
  (laptop or USB power bank).

### Supply sense (optional, stage 2)

- Divider 100k/10k: V_GPIO7 = V_PROT × 10 / 110. 6 V → 0.55 V, 12 V → 1.09 V, 14.4 V → 1.31 V, 16 V → 1.45 V, 26 V
  (jump start) → 2.36 V. All inside the ADC's 0–3100 mV range.
- At the 45 V TVS clamp the node would be 4.1 V. R3 (1 kΩ) plus D3 (BAT54S) clamp GPIO7 to about 3.6 V.
- It reads V_PROT, which is the car voltage minus D1's 0.4–0.6 V. Add the measured drop in firmware, or calibrate
  against a meter (step C3).
- It must tap the **same ignition-switched feed** as the buck. A constant feed with the ESP unpowered would back-feed
  the chip through the GPIO's ESD diode.
- Divider current: 12 V / 110 kΩ ≈ 0.11 mA, only while the ignition is on.

## Mounting

- **Temperature is the hard limit.** The ESP32-S3-WROOM-1-**N16R8** module is rated −40 to **65 °C** (Espressif
  datasheet ordering table: the octal-PSRAM variants are 65 °C parts). The TFT module is **TBD** (check the listing: LCD panels
  often have a narrower range than the chips). The GPS and ADXL335 are 85 °C. A dashboard top in summer sun goes past 85 °C. So:
  - The **main unit** (ESP32 + GY-61 + TFT) goes in the cabin, **out of direct sun**: lower dash, centre console,
    under the seat (TFT on a short lead if needed: keep the SPI wires about 20 cm or less, or lower the SPI clock). Never on the dash top, never under the hood.
  - In hot climates, take the unit out or shade the windscreen when parking in the sun.
- **GPS antenna needs sky view.** The ceramic patch faces up (the ceramic side faces the sky, with the metal ground
  plane under it). A metal roof blocks it. Options, best first:
  1. GPS breakout on a 0.5–1 m lead at the top of the windscreen, behind the rear-view mirror (shaded, sky view).
     The UART at 9600 baud and 5 V power run fine on 1 m of 4-core cable.
  2. Main unit on the lower dash with the patch facing up through a gap.
  - Some windscreens are metallized (heat-reflective / "athermic") and block GPS. They usually have an uncoated
    "window" near the mirror. If there is no fix after 5 minutes outside, the glass is likely the cause.
- **Accelerometer: rigid mount, on the main unit, aligned with the car.** Recommended axes (ISO 8855 vehicle frame):
  **X = forward, Y = left, Z = up**. The ADXL335 frame is right-handed. So mount the GY-61 flat, component side up,
  with the silkscreen X arrow pointing to the front of the car. Y then points left, if the board's silkscreen matches
  the ADXL335 datasheet (not verified for every clone: check it with calibration part 2, step 5).
  - Sign convention (what the firmware should see after calibration): accelerating gives +X, braking −X, a left
    turn +Y, a right turn −Y. At rest Z ≈ +1 g.
  - Screw or bond the GY-61 to the enclosure (M2 standoffs, no foam tape: foam is a spring and adds resonance).
    Screw or bond the enclosure to a rigid body or console part, not to a flexible trim panel, a mount on a
    suction cup, or a gooseneck.
  - Square the X axis to the car's centreline as well as you can. Gravity calibration fixes tilt (pitch and roll)
    but cannot see a yaw error. A 10° yaw error leaks 17% of braking into the lateral axis.
- **Vibration and connectors:** solder to perfboard, locking connectors, strain relief on every cable at the
  enclosure, no Dupont jumpers. Run the 12 V lead away from the ignition coil, the alternator and the ECU harness.

## Accelerometer calibration

Two parts. Part 1 (tumble) calibrates the sensor and is done once on the bench. Part 2 (level) calibrates the mount
and is done in the car after every remount. The firmware must store both in NVS (`Preferences`) so they survive a
reboot, and must offer a way to start each one (web dashboard button or a serial command). Until part 1 is done,
the firmware uses nominal values and marks events "uncal".

### Part 1: 6-position tumble (bench, once per GY-61)

What you need: a flat, level table (check with a spirit level or a phone level app) and the GY-61 already screwed
into its enclosure (or onto a small square block), so you can rest each face flat.

1. Power the unit and let it warm up for 5 minutes (zero-g drifts with temperature).
2. Start tumble calibration from the dashboard or the serial console.
3. For each of the 6 positions, place the unit, keep it still, and confirm. The firmware averages at least 2 s
   (1000+ samples) of each axis in mV.

   | Step | Position | Axis that reads +1 g |
   |---|---|---|
   | 1 | Component side up (normal) | +Z |
   | 2 | Upside down | −Z |
   | 3 | Standing on its back edge, X arrow pointing up | +X |
   | 4 | X arrow pointing down | −X |
   | 5 | Y arrow pointing up | +Y |
   | 6 | Y arrow pointing down | −Y |

4. The firmware computes, per axis: `zero_mV = (up + down) / 2`, `gain_mV_per_g = (up − down) / 2`.
5. Sanity check (the firmware should reject outside these and ask you to redo it):
   - gain 270–360 mV/g (nominal 300 mV/g at a 3.0 V supply, 330 mV/g at 3.3 V);
   - X and Y zero within Vs/2 ± 150 mV, Z within Vs/2 ± 300 mV (ADXL335 datasheet zero-g spread); Vs is the
     value measured in B4;
   - in every position the two other axes read 0 ± 0.05 g after the correction.
6. The firmware saves `zero` and `gain` for X, Y, Z. Record them in your notes as well.

### Part 2: mount level (in the car, after every remount)

1. Park on the flattest ground you have, engine running (so the supply and the cabin temperature are normal), nobody
   moving in the car.
2. Start "level" from the dashboard. The firmware averages 5 s and stores the gravity vector.
3. Turn the car around 180° on the same spot and run level again. The firmware averages the two runs, which cancels
   the slope of the ground. (Optional, but it matters: a 2% slope is 0.02 g.)
4. The firmware turns the stored gravity vector into a pitch/roll correction. After that, a parked car must read
   X = 0 ± 0.03 g, Y = 0 ± 0.03 g, Z = 1.00 ± 0.03 g.
5. Sign check, parked: lift the front of the unit (or drive nose-up onto a ramp): X must rise. Lift the left side:
   Y must rise. If one is backwards, the GY-61 silkscreen arrow differs from the assumed frame. Fix it with the
   firmware's `ACC_SIGN_X/Y/Z` (or axis-swap) setting, not by guessing, and redo part 2. Otherwise left and right
   corners are reported the wrong way round.
6. Yaw check on a quiet road: brake firmly in a straight line. Y should stay under 15% of X. If not, the mount is
   twisted; square it up and redo part 2.

## Bring-up checklist (real hardware)

Use a multimeter on DC volts, black lead on DevKit GND, unless the step says otherwise. Do the steps in order. Do not
connect a module's signal wires until its power-only check passes.

| Step | Setup | Measure | Expect | If not |
|---|---|---|---|---|
| B1 | DevKit alone on USB (UART port) | 5V pin; 3V3 pin | 4.6–5.2 V; 3.25–3.35 V | Other cable or port; check for a short |
| B2 | *(only if you will use 12 V)* USB **unplugged**. Bench supply 5.0 V, 300 mA limit, into the 5V pin. Plug a USB cable into the UART port, other end loose. At the loose end (USB-C breakout or a cut cable) put a **1 kΩ resistor across VBUS and GND**, then measure across it. Repeat on the second (native USB) port. | VBUS to GND, loaded with 1 kΩ | ~0 V on both ports = a diode blocks back-feed | ~5 V = no diode. Never connect USB and 12 V together. Write it in this file. (Without the 1 kΩ, diode leakage into the meter's 10 MΩ can read several volts even when a diode is present.) |
| B3 | TFT module on 3V3 + GND **only** (check the silkscreen: pin order varies). Signals and LED pin **not** wired to the ESP. Set any 3.3 V / 5 V jumper per the module sheet: TBD for your module. Then LED pin to 3V3 through a meter on the 200 mA range (this simulates GPIO13 HIGH) | TFT VCC pin at the module; supply current; current into the LED pin | VCC 3.25–3.35 V. Current into the LED pin under about 20 mA (the module has a backlight transistor). Write down whether the backlight lights with the LED pin open | VCC under about 3.0 V: the module regulator is in the path, so change the jumper or feed 5V. LED pin 60–100 mA: no transistor, so do **not** drive it from GPIO13. Fit the backlight switch or tie LED to 3V3 |
| B3b | Wire CS→10, RESET→8, DC/RS→9, SDI→11, SCK→12, LED→13 (SDO open). Boot the firmware. The firmware cannot detect the TFT (MISO is not connected), so this check is visual | Screen and backlight; serial log | Backlight on and the trip screen within about 1 s of boot. Backlight current (USB meter, backlight on vs off) 60–100 mA | White or black screen: RESET or the module jumper. Backlight on but no picture: CS / DC / SDI / SCK swapped. No backlight: LED pin or switch. Garbled colours: wrong driver (must be ILI9488) |
| B4 | GY-61 powered from 3V3 + GND, unit flat, component side up | GY-61 VCC pin; ADXL335 supply Vs (the output pin of the small SOT-23 "662K" LDO, or the top of the 0.1 µF next to the ADXL335) | VCC 3.25–3.35 V; **Vs 2.95–3.35 V: write it down** (some boards are 3.0 V, some 3.3 V) | Vs 0 V: bad LDO. Vs > 3.6 V: stop, the ADXL335 limit is 3.6 V |
| B4b | Same | X, Y, Z output pins | X ≈ Y ≈ Vs/2 (±0.15 V); Z ≈ Vs/2 + 0.3 V | Stuck at 0 V or Vs: dead axis or short |
| B4c | Wire X→4, Y→5, Z→6. Compare the firmware's mV log with the meter on each pin | Difference | Within ±30 mV | Larger: ADC calibration issue; note the offset |
| B5 | GPS powered from 5V + GND only, TX/RX **not** wired to the ESP | GPS VCC; GPS TX to GND | VCC 4.6–5.2 V; TX 2.9–3.4 V (UART idle high; the meter averages the 1 Hz bursts) | TX > 3.6 V: power the GPS from 3V3 instead and re-measure; never connect >3.6 V to GPIO18 |
| B5b | Wire TX→18, RX→17. Unit near a window or outside | Serial log | NMEA (`$GPRMC`, `$GPGGA`) within 2 s; fix within 30–60 s cold (the onboard LED blinks at 1 Hz once fixed) | No sentences: TX/RX swapped or wrong baud. No fix after 5 min outdoors: antenna (u.FL seated?) |
| B6 | Red/amber status LED on GPIO21 | Voltage across the 330 Ω when on | ~1.2–1.4 V (≈4 mA). A green/blue/white LED reads ~0.3 V (≈1 mA, dim). | 0 V: LED reversed |
| B7 | Whole unit on USB through a USB power meter, WiFi AP on, phone connected, backlight on. Meter or scope on the DevKit 3V3 pin | Current at 5 V; 3V3 min during WiFi TX | 220–340 mA average. 3V3 stays above 3.0 V | > 450 mA steady: look for a hot part. 3V3 dips below 3.0 V: feed TFT VCC from 5V (see Power) |

Stage 2, front end on the bench first (bench supply with current limit 0.5 A, **USB unplugged**, DevKit not connected
until F4):

| Step | Setup | Measure | Expect |
|---|---|---|---|
| F1 | 12.0 V in, no load | Buck VOUT | 4.9–5.1 V |
| F2 | Reverse the supply (−12 V), current limit 0.1 A | Supply current; VOUT | ~0 mA (D1 blocks); 0 V |
| F3 | 26 V in for 60 s (jump-start test) | VOUT; D2 temperature by finger after power off | 5 V; D2 cold (it must not conduct at 26 V) |
| F4 | Connect the DevKit + modules, sweep 6, 9, 12, 14.4, 16 V | VOUT; does the unit stay up | 5 V from 9 V up; at 6 V VOUT may sag, a reset is acceptable |
| F5 | 12.0 V in, unit running. Optional supply sense fitted | Across D1 (anode to cathode); GPIO7 node | D1 0.4–0.6 V: write it down. GPIO7 ≈ (12.0 − V_D1) × 10/110 ≈ 1.04–1.05 V |

In the car:

| Step | Measure | Expect |
|---|---|---|
| C1 | Fuse tap output to chassis, ignition OFF / ACC / ON / cranking | 0 V / 12–13 V / 12–14.5 V / dips. **Must be 0 V with the key out** (otherwise wrong fuse: battery drain). |
| C2 | Engine running, unit on: meter between the unit's GND and the battery negative post | < 50 mV (bad ground bolt if more) |
| C3 | Engine running: meter at the fuse tap vs the firmware's supply reading | Within ±0.2 V after the D1 correction |
| C4 | Crank the engine with the unit on | It either stays up or reboots once and gets a fix again within ~5 s (hot start) |

## Sim vs real differences

The sim copy and `diagram.json` use the TFT. Details are in ADRs [0015](../../../docs/adr/0015-trip-tracker-wokwi-standins.md) and [0010](../../../docs/adr/0010-hj60-ili9488-tft-and-sim-shim.md) (all Proposed except 0010).

| Real hardware | Emulator | Why |
|---|---|---|
| ESP32-S3 DevKitC-1 (N16R8) | ESP32-S3 DevKitC-1 | Same chip |
| GY-NEO6MV2 (NEO-6M) | No Wokwi GPS part. Feed NMEA into UART1 RX from a custom chip, or from a second serial source in the scenario | Wokwi has no NEO-6M |
| GY-61 (ADXL335) | 3 potentiometers on GPIO4/5/6 (0–3.3 V) | Wokwi has no ADXL335. Pots model "voltage per axis" only, not noise or ratiometric behaviour. |
| ILI9488 3.5" 480x320 SPI TFT | `wokwi-ili9341` (320x240) through `DIYables_TFT_SPI_SimShim` | Wokwi has no ILI9488. Same approach as hj60: the UI scales. **Open:** `emulator/wokwi/shims/` does not exist in this project yet and `SIM_SHIMS` in `project.env` is empty, so the shim still has to be added before `make build-sim` can build the sim copy. |
| TFT backlight transistor, module regulator | Not modelled | The Wokwi part has a plain LED pin on GPIO13 |
| External LED on GPIO21 | `wokwi-led` + resistor | Same |
| 12 V front end, supply sense | Pot on GPIO7, if at all | Wokwi does not simulate the power path |
