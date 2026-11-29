# 0020. K-line tester: read-only allowlist and a simulated ECU for tests

- Status: Proposed
- Date: 2026-11-27
- Projects: kline_tester

## Context

- The tester talks to a real engine ECU. Several K-line services change the car: 04 / 14 clear trouble codes and
  reset readiness monitors, 10 changes session, 11 resets the ECU, 27 unlocks security, 2E / 3B write data,
  2F / 30 actuate outputs, 31 runs routines, 34-37 download / upload.
- The owner wants diagnostics only.
- There's no ECU on the bench, and the free Wokwi tier is 50 sim-minutes a month, so the protocol has to be
  provable on the Mac.

## Decision

**Read-only allowlist.** `kline::isReadOnlyService()` allows only 01, 02, 03, 05, 06, 07, 09, 0A, 13, 17, 18,
1A, 21, 22, 3E, 81, 82. The `send` command checks it, and so does `sendService()`, the single function every
request goes through (defence in depth). A refused service is logged (`refused 04: not a read-only service`) and
never written to the UART. Tests check that the bytes never reach the wire, with and without an open session.
A mutation check (adding 0x04 to the list) made three tests fail.

**Simulated ECU** (`emulator/native/ecu_model.h`). The model sits on the simulated wire. It reads the line from the
TX inversion mock (ADR 0019), decodes 5-baud addresses by sampling mid-bit, and answers with 0x55 + keywords after
W1/W2/W3. It expects the inverted KB2 and replies with the inverted address. It detects the 25 ms fast-init pulse
and answers StartComm. It echoes every byte, as a single-wire bus does, and answers requests in ISO 9141-2 or
KWP2000 framing, including 7F xx 78 "response pending".

It also injects faults:
- wrong address (silence)
- wrong speed (junk instead of 0x55)
- reset after sync
- no inverted address
- bad checksum
- corrupted echo (collision)
- dead NPN
- dead RX tap
- line held low
- going mute mid-session

Pure protocol functions (checksum, frame build/parse, 5-baud bits, keywords, allowlist, hex parsing) are tested
directly in `test_kline_proto.cpp`.

## Consequences

- 39 host tests run in seconds and cover every init path and failure message.
- The model is written from ISO 9141-2 / ISO 14230 timing, not from a Toyota capture. **Passing tests prove the
  firmware matches the model, not that a 1HD-FTE ECU answers.** If the Land Cruiser answers in a way the model
  doesn't (different keywords, timing outside W1-W4 slack, a non-ISO wake-up), the fix is to capture it with the
  listener or tester, then extend the model to match.
- Adding a service to the allowlist is a safety decision: write a new ADR, don't just edit the list.
