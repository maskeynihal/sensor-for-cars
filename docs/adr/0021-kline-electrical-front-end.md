# 0021. K-line electrical front end: taps, clamps, pull-up, NPN protection

- Status: Proposed (values from a desk review; bench checks M1-M8 in the project docs still to do)
- Date: 2026-11-27
- Projects: kline_listener, kline_tester

## Context

- Both projects connect an ESP32-S3 (3.3 V GPIO, not 5 V tolerant) to the OBD port: pin 7 (K-line), pin 16
  (constant battery behind a fuse rated in amps), pins 4 / 5 (ground).
- Car transients (see ADR 0009): 9-16 V running, jump start 24-26 V, clamped load dump about 35 V, reverse battery
  -14 V, negative pulses.
- ESP32-S3 datasheet v2.2: VIH min 0.75 × VDD = 2.475 V, VIL max 0.825 V, input max VDD + 0.3 = 3.6 V,
  CIN 2 pF; ADC at 11 dB usable 0-2.9 V, ±50 mV. Strapping pins 0, 3, 45, 46. Table 2-2: GPIO8 and GPIO18 have
  60 µs power-up glitches.
- ISO 9141 / 14230: the tester supplies a 510 ohm pull-up. Receive thresholds about 0.3 / 0.7 × battery (from
  memory: check).
- The first design (given to the owner in chat before review) used 33k/10k taps, a 510 ohm - 1k pull-up with no
  wattage, any small NPN including S8050, and no fuse, diode or TVS. A hardware review on 2026-11-27 found that
  unsafe or marginal.

## Options

1. **Dedicated K-line transceiver (L9637D-class)**: battery-ratiometric thresholds, built-in protection. Not
   chosen for now: the owner wanted resistor-only and NPN builds. Before buying, check its logic level (5 V parts
   need an open-drain output pulled up to 3.3 V) and that it has no dominant-state timeout. LIN parts such as the
   TJA1021 time out after tens of ms, which breaks 200 ms 5-baud bits.
2. **Discrete front end with protection (chosen)**: resistor taps with clamps, a fused high-wattage pull-up, and a
   protected NPN.

## Decision

Common to both:

- **Digital tap ratio 0.3125**: listener 220k/100k, tester 22k/10k. A HIGH is guaranteed at 7.9 V or more on the
  line, a LOW at 2.6 V or less. The old 0.2326 ratio only guaranteed a HIGH at 10.6 V or more.
- **BAT54S clamp** on every tap node, to both 3V3 and GND. Through-hole alternative: two BAT85 / BAT43. **No
  1N5819** on high-impedance nodes: about 110 pF and µA-to-mA leakage (check).
- **1k series resistors** from the RX node to GPIO18 and to GPIO8, limiting contention during the power-up
  glitches and clamp current.
- **ADC taps ×11** (1M/100k listener pin 7, 100k/10k elsewhere) with 100 nF.
- **Ground loop rule**: the ESP32's USB link to the Mac only while the Mac is on battery. Otherwise power the ESP32
  from the car (ADR 0009 front end) and use WiFi. Measure the Mac's USB shell to OBD pin 4 first (check M5).

Listener: the pin 16 tap's 100k top resistor sits at the plug end of the lead, which limits a short to < 0.2 mA.
No TVS is needed, because every tap has at least 220k in series.

Tester:

- **250 mA fast fuse** (or Bourns MF-R010 PTC) on the pin 16 lead within 5 cm of the plug, before it splits.
  No TVS on the pin 16 lead itself: it would try to clamp the car's load dump and fail short.
- **Pull-up 1k 1 W metal oxide** (or 510 ohm 2 W). A line held low puts the whole battery across it: 0.26 W at
  16 V and 0.68 W at a 26 V jump start for 1k. 0.25 W and 0.5 W parts sit at 100 % of rating at 16 V.
- **SMBJ26A TVS** pin 7 to GND (about 28.9 V breakdown, check). About 500 pF is negligible at 10.4 kbaud.
- **1N4148 / BAS16 in series with the collector** (anode at pin 7). This blocks reverse battery and negative
  pulses from forward-biasing the collector-base junction. The line's low level becomes about 1 V, still under
  0.2 × battery.
- **NPN MPSA06 / MMBTA06 (80 V)**; PN2222A / BC547 are acceptable with the TVS fitted. **Not S8050 (25 V) or plain
  2N2222 (30 V)** (check). 1k base gives about 2.5 mA, which saturates at 29 mA collector current. A 10k
  base-emitter resistor keeps the transistor off through boot and reset.

## Consequences

- More parts than "two resistors and a transistor", but nothing on the build can be damaged by a stuck line, a
  jump start or a shorted jumper.
- Firmware didn't change for these values: the ADC ratios stay ×11. The optional 100k/15k (×7.67) for better ADC
  resolution would need the `*_TAP_RATIO` constants changed.
- Open checks, from memory rather than datasheets: transistor VCEO figures, SMBJ26A breakdown and capacitance,
  1N5819 figures, ISO thresholds, the LC100 pin 16 fuse rating. Confirm against the parts bought.
- Bench checks M1-M8 (project docs) are required before trusting readings.
