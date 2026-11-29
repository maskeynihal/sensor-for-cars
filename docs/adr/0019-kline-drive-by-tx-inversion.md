# 0019. Drive the K-line by toggling UART TX inversion

- Status: Proposed (needs a Wokwi run and a bench check on real hardware)
- Date: 2026-11-27
- Projects: kline_tester

## Context

- The tester drives pin 7 through an NPN (open collector, 510 ohm pull-up to battery). The NPN inverts: GPIO high
  = line low. So the UART's TX must be inverted while its RX (resistor divider) must not.
- `HardwareSerial::begin(..., invert)` inverts RX and TX together. ESP-IDF `uart_set_line_inverse()` can invert TX
  alone (`UART_SIGNAL_TXD_INV`), and is available in core 3.3.12 (`driver/uart.h`).
- Inits need the line held low for long, exact periods that aren't UART bytes: 200 ms bits for a 5-baud address,
  25 ms for a fast-init wake-up.
- The obvious approach, ending the UART and bit-banging the TX pin as a GPIO, then calling `begin()` again, adds a
  glitch every time the UART re-attaches. It lands in the middle of a wake-up, right when the ECU is timing it.

## Options

1. **GPIO bit-bang with UART end/begin hand-over**: simple to read; glitches on re-attach, and core 3.x pin
   ownership (ADR 0018) makes hand-over fragile.
2. **Fast-init low pulse as a 0x00 byte at 360 baud, then change speed**: no hand-over for fast init, but it needs
   `updateBaudRate()` (not in the shared mocks) and still doesn't cover 5-baud bits.
3. **Keep UART2 attached at all times and toggle TX inversion**: inversion on = idle TX high on the line (line
   high); inversion off = idle TX drives the NPN on (line low). One mechanism covers 5-baud bits, the fast-init
   pulse and normal bytes.

## Decision

Option 3. `setLineLow(low)` calls `uart_set_line_inverse(UART_NUM_2, low ? UART_SIGNAL_INV_DISABLE :
UART_SIGNAL_TXD_INV)`. A 10k base pull-down keeps the NPN off while the pin is detached or
the board boots.

Revised 2026-11-27 after the hardware review: `Serial2.begin()` attaches TX before the inversion can be set, so
each begin dipped the line low for microseconds. The UART is now begun **once at boot**. Speed changes between
attempts use `uart_set_baudrate()` on the running UART, so TX is never re-attached and the line never glitches
between attempts (test `speed_change_never_glitches_the_line`). The boot dip stays: it happens before any init.

A new mock, `tools/native/mocks/driver/uart.h`, records the mask per port. The native ECU model (ADR 0020) reads
the line from it, so the host tests see exactly what the firmware drives.

## Consequences

- No pin hand-over; one code path for every way of driving the line.
- The firmware checks itself: 5 ms into a driven-low bit it reads GPIO8 and aborts with
  `line did not go low: NPN not pulling pin 7 down` if the line stayed high. That catches a dead transistor or
  base resistor on the bench.
- Not yet verified on a real core: whether changing TX inversion on a running UART takes effect immediately. The
  Wokwi scenario `line_drive_and_echo` (NOT gate standing in for the NPN) tests exactly that, but couldn't run on
  2026-11-27 (free-tier CI minutes used up). Run `make sim P=kline_tester` when the quota resets.
