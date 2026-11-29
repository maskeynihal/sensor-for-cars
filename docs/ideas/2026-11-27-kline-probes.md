# Idea: K-line probes for the Land Cruiser 100 (Toyota MOBD)

- Date: 2026-11-27
- Status: Building -> projects/kline_listener, projects/kline_tester
- Board: ESP32-S3 DevKitC-1 (N16R8)

## Problem

The HDJ100R (1HD-FTE diesel) has a standard 16-pin OBD port, but its engine ECU uses Toyota MOBD on the K-line
(pin 7). A Bluetooth ELM327 clone that works on CAN cars (a 2016 Ford) gets no answer on any protocol, address or
speed. The clone's firmware accepts any command with `OK`, so it can't apply Toyota settings. Generic apps on
iPhone/Mac can't read the car. The goal is live engine data and trouble codes on the Mac or iPhone, without
Techstream.

## Sketch of a solution

- Inputs: OBD pin 7 (K-line), pin 16 (battery), pin 4/5 (ground).
- Two builds:
  - `kline_listener`: resistors only, never transmits. Answers "is pin 7 alive?" (ratio to battery), and sniffs
    traffic: decodes 5-baud wake-ups and fast-init pulses, logs every frame. Useful alongside another tool on a
    Y-splitter.
  - `kline_tester`: NPN transmit + resistor receive. Runs ISO 9141 / KWP2000 5-baud and fast inits with full
    control, sweeps addresses and speeds, sends read-only requests only.
- Outputs: USB serial log + commands, WiFi softAP web page for an iPhone in the car.
- Power: USB from the Mac (the ESP32 isn't powered from the car).

## Open questions

- Does the 1HD-FTE ECU answer an ISO wake-up at all, or does MOBD use a non-ISO wake-up? The tester's sweep and the
  listener (next to a working tool) answer this.
- Which local identifiers (service 21) carry live data on this ECU? Unknown; find by reading 21 01..21 FF once a
  session opens.
- Does toggling TX inversion on a live UART work on the real S3 (ADR 0019)? Wokwi scenario written, not yet run.

## Notes / links

- [IH8MUD: Techstream, what if MOBD and not OBD2](https://forum.ih8mud.com/threads/techstream-what-if-mobd-and-not-obd2-help-requested-please.1125964/)
- [IH8MUD: MOBD or OBD](https://forum.ih8mud.com/threads/mobd-or-obd.1228805/), with owners reporting
  ELM327 v1.5 + ELMScan Toyota working on HDJ100
- [ELM327 datasheet](https://www.mouser.com/datasheet/2/813/ELM327DS-2489024.pdf), for the ISO wake-up timing
  that the ELM327 implements
- ADRs 0017-0021
