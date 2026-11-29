# 0018. Sample the K-line level on a second GPIO, not the UART RX pin

- Status: Accepted
- Date: 2026-11-27
- Projects: kline_listener, kline_tester

## Context

- Both K-line projects need the raw line level as well as UART bytes: the listener decodes 5-baud wake-ups
  (200 ms bits) and fast-init pulses (25 ms low); the tester checks the bus is idle before an init (W5, 300 ms)
  and that pin 7 really goes low when it drives it.
- The first design read the level with `digitalRead(18)` on the same pin UART2 uses as RX. The native mocks
  allowed it, and all 22 listener host tests passed.
- The first Wokwi run (2026-11-27, real ESP32-S3 core, arduino-esp32 3.3.12) showed the level never changed:
  no fast-init pulse or 5-baud address was detected, while the ADC verdicts worked. arduino-esp32 core 3.x tracks
  pin ownership (peripheral manager); once UART2 owns GPIO18, `digitalRead()` doesn't read it and returns 0. The
  host mocks can't model this.

## Options

1. **Read the pad with ESP-IDF `gpio_get_level(18)`**: bypasses the core's pin manager, but depends on core
   internals and needs a new mock.
2. **Bit-bang / poll the UART RX in software**: loses the hardware UART.
3. **Wire the RX tap node to a second, plain GPIO (GPIO8) as well**: one extra jumper, no core tricks.

## Decision

Option 3. The divider node feeds GPIO18 (UART2 RX) and GPIO8 (`pinMode(INPUT)`, `digitalRead`). Both projects use
GPIO8 for every level decision.

Re-run on Wokwi after the change: `line_and_pulses` PASSED (pulled_up, `fastinit wakeup`, `init5 addr=0x33`, low,
no_battery).

## Consequences

- One more wire on the build; both GPIOs see the same high-impedance node, so loading doesn't change.
- Lesson for the repo: a pin's function can be blocked by the core's pin manager. Host tests can't catch that, so
  keep a Wokwi scenario that exercises any pin shared between a peripheral and plain GPIO.
