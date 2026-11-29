#!/usr/bin/env python3
"""Formatted terminal view of the trip_tracker serial output.

Reads from the dashboard bridge (server.py), so the web page and this view can run at the same time.
    python3 server.py --port /dev/cu.usbserial-XXXX     # in one tab
    python3 console.py                                  # in another (Ctrl+C to quit)
Type a command (status, raw 5, cal ...) and press Enter to send it to the board.
"""
import json
import select
import sys
import termios
import time
import tty
import urllib.request

URL = sys.argv[1] if len(sys.argv) > 1 else "http://localhost:8790"
R, B, DIM = "\033[0m", "\033[1m", "\033[2m"
COL = {"FIX": "\033[32m", "NO_FIX": "\033[33m", "STALE": "\033[33m", "NO_DATA": "\033[31m"}
TAGS = [("event", "\033[31m", "EVENT"), ("gps", "\033[33m", "GPS"), ("acc", "\033[36m", "ACCEL"),
        ("wifi", "\033[32m", "WIFI"), ("cal", "\033[35m", "CAL"), ("level", "\033[35m", "CAL"),
        ("trip", "\033[34m", "TRIP"), ("status", "\033[37m", "STATUS"), ("> ", "\033[32m", "SENT")]

raw, log, typed, last = {}, [], "", 0.0


def kv(line):
    return dict(p.split("=", 1) for p in line.split()[1:] if "=" in p)


def tag(line):
    for pre, c, name in TAGS:
        if line.startswith(pre):
            return f"{c}{name:<6}{R}"
    return f"{DIM}{'INFO':<6}{R}"


def g(v):
    return "   --   " if v in (None, "--") else f"{float(v):+.3f} g"


def bar(v, lo=-1.0, hi=1.0, w=21):
    if v in (None, "--"):
        return DIM + "·" * w + R
    x = max(lo, min(hi, float(v)))
    pos = round((x - lo) / (hi - lo) * (w - 1))
    mid = (w - 1) // 2
    return "".join("█" if i == pos else ("│" if i == mid else "·") for i in range(w))


def draw():
    r = raw
    st = r.get("gps", "--")
    utc = r.get("utc", "--")
    utc = f"{utc[:2]}:{utc[2:4]}:{utc[4:]}" if len(utc) == 6 else "--"
    age = time.time() - last if last else None
    live = f"\033[32mlive{R}" if age is not None and age < 2 else f"\033[31mno data{R}"
    out = ["\033[H\033[2J", f"{B}TRIP TRACKER{R}  {live}   {DIM}{URL}  ·  t={r.get('t', '--')} ms  ·  UTC {utc}{R}", ""]
    out += [f"{B}GPS{R}    {COL.get(st, '')}{st:<8}{R} sats {r.get('sats', '--'):>2}   hdop {r.get('hdop', '--'):>5}",
            f"       speed {B}{r.get('kmh', '--'):>6}{R} km/h   heading {r.get('crs', '--'):>4}°   alt {r.get('alt', '--'):>5} m",
            f"       lat {r.get('lat_deg', '--'):>11}   lon {r.get('lon_deg', '--'):>11}", ""]
    out.append(f"{B}ACCEL{R}  {'axis':<5}{'raw mV':>8}{'g':>11}   -1 g ········ 0 ········ +1 g")
    for a, name in (("x", "X fwd"), ("y", "Y left"), ("z", "Z up")):
        ref = 1.0 if a == "z" else 0.0
        val = r.get("g" + a)
        out.append(f"       {name:<6}{r.get('mv' + a, '--'):>7}{g(val):>11}   "
                   f"{bar(None if val in (None, '--') else float(val) - ref)}" + ("  (−1 g)" if a == "z" else ""))
    out += ["", f"{B}G-FORCE{R} longitudinal {g(r.get('lon')):>9} {bar(r.get('lon'))}   brake ≤ −0.35, accel ≥ +0.30",
            f"        lateral      {g(r.get('lat')):>9} {bar(r.get('lat'))}   corner ≥ 0.40", "",
            f"{B}EVENTS & MESSAGES{R} {DIM}(newest last){R}"]
    out += [f"  {DIM}{t}{R} {tag(l)} {l}" for t, l in log[-14:]] or [f"  {DIM}none yet{R}"]
    out += ["", f"{DIM}commands: status · raw 5 · raw off · nmea on · cal · Ctrl+C quits{R}", f"> {typed}"]
    sys.stdout.write("\r\n".join(out))
    sys.stdout.flush()


def handle(m):
    global raw, last
    if m["k"] == "line":
        line = m["t"]
        if line.startswith("raw "):
            raw, last = kv(line), time.time()
        elif not line.startswith("heartbeat") and not line.startswith("fix "):
            log.append((time.strftime("%H:%M:%S"), line))
    elif m["k"] == "sent":
        log.append((time.strftime("%H:%M:%S"), "> " + m["t"]))
    del log[:-200]


def send(cmd):
    try:
        urllib.request.urlopen(urllib.request.Request(URL + "/cmd", data=cmd.encode(), method="POST"), timeout=3)
    except Exception as e:  # noqa: BLE001
        log.append((time.strftime("%H:%M:%S"), f"send failed: {e}"))


def main():
    global typed
    try:
        stream = urllib.request.urlopen(URL + "/events", timeout=30)
    except Exception as e:  # noqa: BLE001
        sys.exit(f"cannot reach {URL}: {e}\nstart it first: python3 server.py --port /dev/cu.usbserial-XXXX")
    old = termios.tcgetattr(sys.stdin)
    tty.setcbreak(sys.stdin.fileno())
    fd, buf, next_draw = stream.fileno(), b"", 0.0
    try:
        while True:
            ready, _, _ = select.select([fd, sys.stdin], [], [], 0.25)
            if fd in ready:
                chunk = stream.read1(65536)
                if not chunk:
                    sys.exit("\r\nbridge closed")
                buf += chunk
                while b"\n\n" in buf:
                    ev, buf = buf.split(b"\n\n", 1)
                    for ln in ev.split(b"\n"):
                        if ln.startswith(b"data: "):
                            handle(json.loads(ln[6:]))
            if sys.stdin in ready:
                ch = sys.stdin.read(1)
                if ch in ("\n", "\r"):
                    if typed.strip():
                        send(typed.strip())
                    typed = ""
                elif ch in ("\x7f", "\b"):
                    typed = typed[:-1]
                elif ch.isprintable():
                    typed += ch
            if time.time() >= next_draw:
                draw()
                next_draw = time.time() + 0.2
    except KeyboardInterrupt:
        pass
    finally:
        termios.tcsetattr(sys.stdin, termios.TCSADRAIN, old)
        sys.stdout.write(R + "\n")


if __name__ == "__main__":
    main()
