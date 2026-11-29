# trip_tracker serial dashboard (laptop side)

A live web page for the board's USB serial output. Python stdlib only, so nothing to install.

```sh
python3 projects/trip_tracker/tools/serial_dashboard/server.py --port /dev/cu.usbserial-XXXX   # real board
python3 projects/trip_tracker/tools/serial_dashboard/server.py --demo                          # no board needed
# then open http://localhost:8790/
python3 projects/trip_tracker/tools/serial_dashboard/console.py   # optional: coloured terminal view of the same stream
```

In the Claude desktop app, `.claude/launch.json` has the `trip-dashboard` entry, which runs on port 8790.

## What it does

- **Opens the serial port directly** (termios, 115200 8N1, exclusive), so it needs no `arduino-cli` or pty.
- **Shows** speed, GPS, g-ball, per-axis mV and g, a 30 s g chart, events, and the ESP32's WiFi AP (SSID, password, IP, connected phones).
- **Console:** send commands such as `status`, `wifi`, `raw 5`, `nmea on`, `cal x+`, `cal save`, `wifi pass <new>`.
- **Logs everything** to `build/trip_tracker/serial-logs/<date>-board.log` (gitignored). The page also has a **download log** link.

  ```
  2026-11-16 18:10:56.529 > wifi                                   (command sent by the laptop)
  2026-11-16 18:10:56.537 < wifi ap trip_tracker 192.168.4.1 ...   (line from the ESP32)
  2026-11-16 18:10:52.999 # {"connected": true, ...}               (bridge status change)
  ```

## Connection states

| Page shows | Meaning |
|---|---|
| connected | Lines are arriving from the board. |
| opening… | The port is open but no line has arrived yet. |
| port busy: held by X | Another program has the port, usually the Arduino IDE Serial Monitor or `make monitor`. Close it, and the page reconnects within 2–3 s. |
| board not plugged in | The `/dev/cu.*` device is missing. |

Only one program can hold the port at a time. **Stop this server before `make upload`.**

## The ESP32's own dashboard (no laptop)

The firmware runs a WiFi access point plus a web page. Type `wifi` here, or press **refresh WiFi info**, to get the password. Then on a phone:

1. Join WiFi `trip_tracker` with the password `tt-xxxxxxxx`. It is unique per board and derived from its MAC.
2. Open `http://192.168.4.1/`. The page polls `/api/status` twice a second.

To change the password, send `wifi pass <8–63 chars>`. To go back to the default, send `wifi pass clear`.
