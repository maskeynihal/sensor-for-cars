# 0014. Own NMEA parser instead of TinyGPSPlus

- Status: Proposed
- Date: 2026-11-16
- Projects: trip_tracker

## Context

- Root `libraries/` has no GPS library. Adding one means [add-a-library](../howto/add-a-library.md).
- TinyGPSPlus: the Arduino library index lists 1.0.3, GitHub has 1.1.0. Version conflict. Licence not verified
  (believed LGPL-2.1, TBD).
- `scripts/test.sh` compiles native tests only against `tools/native/mocks`. A vendored library would need harness
  changes.
- We need only RMC (time, status, speed, course, position) and GGA (fix quality, satellites, altitude).
- Tests that matter: bad checksum, partial or split sentences, no fix, stale fix.

## Options

1. **TinyGPSPlus 1.0.3 (mikalhart)**: well known. Version and licence questions. Needs harness work.
2. **NeoGPS (SlashDevin)**: lean and configurable. Same vendoring and harness cost, more complex setup.
3. **Own small parser in the sketch folder**: RMC + GGA, checksum verified. Fully unit-testable natively.

## Decision

Option 3. Write the parser inside the sketch folder, so firmware and emulator copies stay self-contained and
compile with only root `libraries/`.

## Consequences

- Parser is covered by native tests: bad checksum, split sentences, no-fix, stale fix.
- We own the parser bugs. It handles only the sentences we need.
- If more is needed, swap to TinyGPSPlus or NeoGPS with a new ADR that supersedes this one. That will also need
  the licence check and harness change.
