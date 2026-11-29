# trip_tracker -- architecture

Hardware, pins and calibration: [README.md](README.md). This page is the electrical engineer's design intent for
the firmware. The thresholds and timings below are starting defaults to tune on the road. The sketch owns the final
code, the defines and the log format.

## Block diagram

```
                 ignition/ACC 12 V (stage 2)            USB 5 V (stage 1, bench)
                         │                                   │
              F1 1A ─ D1 ─ D2 TVS ─ C1 ─ D36V28F5 ── 5V ─────┘   (never both at once)
                         │                           │
                    (opt) 100k/10k ── GPIO7 ADC1      ├────────────── GPS GY-NEO6MV2 (5 V in, 3.3 V IO)
                                                      │                 TX ──► GPIO18 (UART1 RX, 9600 8N1)
                                                      │                 RX ◄── GPIO17 (UART1 TX)
                                                 ┌────┴─────────────┐
                                                 │ ESP32-S3 DevKitC-1│
                                                 │  3V3 LDO ─────────┼──┬── GY-61 ADXL335 (own LDO → Vs)
                                                 │                   │  │     X ► GPIO4  Y ► GPIO5  Z ► GPIO6 (ADC1)
                                                 │                   │  └── ILI9488 3.5" TFT 480x320 (SPI, write-only)
                                                 │                   │        CS 10  DC 9  RST 8  SDI 11  SCK 12  LED 13
                                                 │  GPIO21 ──[330]──►|  status LED
                                                 │  WiFi softAP ))) phone/laptop: web dashboard
                                                 │  UART0 (USB bridge): console log
                                                 │  NVS: accel calibration, trip checkpoint
                                                 └───────────────────┘
```

## Data flow

```
 GPS UART ─► NMEA parser ─► gps {fix, lat, lon, speed, heading, sats, hdop, utc, age} ─┐
                                                                                       ├─► trip {distance, time moving,
 ADC 4/5/6 ─► oversample ─► mV ─► tumble cal (zero, gain) ─► g ─► mount level ─► LPF ──┤    max speed, max g, events}
   (100 Hz)    (16–64x)                                       (pitch/roll)   (~150 ms) │
                                                                                       ├─► event detector ─► event log
 ADC 7 (opt) ─► V_supply ─► sag detect ─► checkpoint now ──────────────────────────────┤
                                                                                       ├─► TFT (changed fields only, ≤ 4 Hz)
                                                                                       ├─► web dashboard (JSON, 1–2 Hz)
                                                                                       └─► Serial log (state changes)
```

- GPS distance: sum of haversine steps between fixes, only while the speed is above about 3 km/h. This stops a
  parked car's position jitter adding distance.
- The trip summary is checkpointed to flash (NVS or LittleFS) every 60 s and when the car stops. Ignition off cuts
  the power with no warning (see [Fail-safe behaviour](#fail-safe-behaviour)).

## Timing

| Task | Period | Blocking? |
|---|---|---|
| Accel sample (3 axes, oversampled) | 10 ms (100 Hz) | no (millis); one oversampled read of 3 axes is well under 1 ms |
| GPS UART drain + parse | every loop | no; read only what `Serial1.available()` reports |
| Event detector | 10 ms, on the filtered values | no |
| TFT update | 250 ms check, redraw only fields that changed | A full 480x320 redraw takes about 0.1–0.15 s ([ADR 0010](../../../docs/adr/0010-hj60-ili9488-tft-and-sim-shim.md)), 10–15 accel samples. Do it only at boot and on a screen change. A value update is a small rectangle and is much shorter. See [Display](#display). |
| Web / JSON | on request, 1–2 Hz polling from the page | AsyncWebServer or `WebServer.handleClient()` every loop |
| Supply sense (opt) | 100 ms | no |
| Trip checkpoint | 60 s and on stop | short flash write |
| Heartbeat LED | 1 s | no |

## Display

- Panel: ILI9488 3.5", 480x320, SPI, write-only (MISO not connected). Library `DIYables_TFT_SPI`. Same module as
  `hj60_coolant`. Pins: CS 10, DC 9, RST 8, MOSI 11, SCK 12, backlight 13. The sketch owns the layout.
- **Draw the static frame once**, then redraw only the fields whose value changed. Never clear the whole screen to
  update a number.
- A full redraw (boot, switching screens) takes about 0.1–0.15 s. That stalls the 100 Hz accel sampling for 10–15
  samples, against 300–500 ms event holds. Acceptable at boot and on a screen change, **not** while driving. Keep one
  field update well under 10 ms (small rectangle), and never do a full redraw while an event is being held or
  while the car is moving.
- The panel is glanceable only. Calibration, level and settings are done parked, from the web dashboard.
- Backlight on GPIO13 (on/off, or dimmed with PWM if the sketch supports it). A bright 3.5" screen at night is a
  distraction: dim it.
- The sim shows the same sketch on a 320x240 ILI9341 (Wokwi has no ILI9488), so the layout scales to
  `width()` and `height()`. Check the real layout on the hardware.

## Module states

### GPS

| State | Condition (tunable) | Shown |
|---|---|---|
| `NO_DATA` | No valid NMEA sentence (good checksum) for 3 s | TFT `GPS: no data`; LED fast blink. Wiring or power fault. |
| `NO_FIX` | Sentences arrive, but RMC status `V` or GGA quality 0 | TFT `GPS: searching n sats` |
| `FIX` | RMC status `A`, sats ≥ 4, HDOP ≤ 5.0 | Speed, distance, heading |
| `STALE` | Had `FIX`, last valid fix older than 5 s (tunnel, car park) | Last values dimmed or with `?`. Distance paused. Speed-gated events fall back to accel-only and are marked `nogps`. |

Transitions log once each, e.g. `gps NO_FIX -> FIX sats=7 hdop=1.2`.

### Accelerometer

| State | Condition (tunable) | Behaviour |
|---|---|---|
| `UNCAL` | No tumble calibration in NVS | Runs on nominal values (zero = Vs/2, 330 mV/g). Events are flagged `uncal`. |
| `OK` | All checks pass | Normal |
| `FAULT_RAIL` | Any axis < 150 mV or > (Vs − 150 mV) for > 200 ms | Disconnected or shorted axis (a broken wire leaves the pin floating or near a rail). Event detection off, TFT `ACC FAULT`. |
| `FAULT_RANGE` | Calibrated magnitude \|a\| outside 0.7–1.3 g for > 10 s while GPS says stationary, or \|a\| > 2.5 g for > 1 s | Bad calibration, a loose mount or a failed sensor. Event detection off. |

Recovery: back to `OK` after 2 s of good readings. Every transition is logged.

## Event detection

There is no standard for "harsh" driving thresholds. Telematics vendors and studies mostly use cut-offs of about
0.3 g, with heavier vehicles lower. The defaults below are a starting point for a passenger car. Keep them as
`#define`/`const` at the top of the sketch.

Signal chain: per axis, oversample 16–64 ADC reads → mV → calibrated g → mount-level correction → first-order
low-pass, τ ≈ 150 ms. Raw single ADC reads are noisy (tens of mV ≈ 0.05–0.1 g), so never threshold raw samples.

| Event | Signal | Trigger | Hold | Release (hysteresis) | Gate | Lockout |
|---|---|---|---|---|---|---|
| Harsh brake | ax (forward) | ax ≤ **−0.35 g** | **≥ 300 ms** | ax > −0.25 g | GPS speed ≥ 15 km/h at the start (or `STALE`/`NO_FIX`: accel only, flagged) | 3 s |
| Harsh accel | ax | ax ≥ **+0.30 g** | **≥ 300 ms** | ax < +0.20 g | speed ≥ 5 km/h or rising | 3 s |
| Hard corner | ay (left +) | \|ay\| ≥ **0.40 g** | **≥ 500 ms** | \|ay\| < 0.30 g | speed ≥ 20 km/h | 3 s |

Suggested names: `EVT_BRAKE_G`, `EVT_ACCEL_G`, `EVT_CORNER_G`, `EVT_BRAKE_HOLD_MS`, `EVT_CORNER_HOLD_MS`,
`EVT_HYST_G`, `EVT_LOCKOUT_MS`, `EVT_MIN_SPEED_KMH`, `ACC_LPF_TAU_MS`, `ACC_OVERSAMPLE`. Also `ACC_SIGN_X/Y/Z`
(±1, or an axis-swap table), because the vehicle frame depends on how the GY-61 silkscreen and mount line up.
README calibration part 2, step 5 tells the user how to check it.

Temperature: log the S3's internal sensor (`temperatureRead()`) at boot and every minute. The module is rated to
65 °C, and the real risk is running right after a hot soak, so this gives real data for the mounting decision.

Each event records start time, peak g, duration, speed at the start, GPS position and the flags (`uncal`, `nogps`,
`unconfirmed`).

### Why the gates and cross-checks

- **Road grade** puts gravity on X: a 10% grade is about 0.1 g, almost a third of the brake threshold. Mount levelling
  only removes the mount tilt, not the road's. Cross-check: GPS longitudinal accel = Δspeed / Δt over 1–2 s. If a
  brake or accel event has a GPS Δspeed under 50% of the accel figure, flag it `unconfirmed`.
- **Bumps, potholes and door slams** are short. The 300–500 ms hold rejects them. The speed gate rejects a parked car.
- **Corners**: GPS lateral accel ≈ speed × heading rate. It is usable as a plausibility check above about 20 km/h.
- **Drift**: ADXL335 zero-g drifts with temperature (about ±1 mg/°C, datasheet typical; unverified for these
  boards). Optional slow bias tracking while stopped (GPS speed < 1 km/h for > 10 s): nudge the X/Y bias towards 0,
  limited to ±0.05 g in total, so parking on a slope cannot pull it far.

## Fail-safe behaviour

The unit only reads its own sensors and drives its own TFT and LED. It connects to nothing in the car except one
fused feed, so a firmware fault cannot affect the car.

| Failure | Behaviour |
|---|---|
| GPS lost (`NO_DATA` / `STALE`) | Keep the trip time and the accel events. Distance and speed pause. Show it on the TFT. |
| Accel fault | Event detection stops; GPS trip continues. TFT `ACC FAULT`. Never report events from a faulted sensor. |
| TFT missing or dead | **Cannot be detected**: the bus is write-only (MISO not connected), so the firmware logs nothing and keeps running. Status reports the TFT as present. The only check is to look at the screen (bring-up step B3b). Web dashboard and logging still run. |
| WiFi / softAP fails to start | Log it and retry every 60 s. Sensing and logging are unaffected. |
| Firmware hang | Task watchdog reboots. Reset reason is logged at boot. |
| Crank brownout | Normal reboot; resume the trip from the last checkpoint if it is less than 5 min old. |
| Ignition off (power gone instantly) | Up to 60 s of trip data lost since the last checkpoint. With the optional supply sense: V_PROT < 9 V for 50 ms while it was > 11 V → write the checkpoint immediately. Without a hold-up capacitor that is a best-effort race. |
| Flash wear | One checkpoint per 60 s is about 1000 writes per 16 h of driving. NVS wear-levels across its partition, so this is fine for years. Do not write per sample. |
| Supply sense out of range | Show `--`; it is information only and never drives a decision except the checkpoint. |

Driver distraction: the TFT is glanceable only. Calibration, level and settings are done parked, from the web
dashboard. Protect the softAP with WPA2 and a non-default password.

## Serial protocol (proposed)

Stable, one line per state change, so native tests and Wokwi can assert on it. The firmware owner finalises it.

| Line | Meaning |
|---|---|
| `trip_tracker boot ok reset=<reason>` | setup() finished |
| `gps <OLD> -> <NEW> sats=<n> hdop=<x.x>` | GPS state change |
| `acc <OLD> -> <NEW>` | Accel state change |
| `event <BRAKE\|ACCEL\|CORNER> peak=<g> ms=<dur> kmh=<v> flags=<...>` | Event finished |
| `cal tumble ok zx=<mV> gx=<mV/g> ...` / `cal tumble reject <why>` | Tumble result |
| `cal level ok pitch=<deg> roll=<deg>` | Level result |
| `supply <V>` | Optional supply sense, on change > 0.2 V |
| `heartbeat <s>` | Alive, uptime seconds |
