#!/usr/bin/env python3
"""trip_tracker serial dashboard bridge (stdlib only).

Opens the board's USB serial port directly (stdlib termios, 115200 8N1), splits its
output into lines and streams them to the browser with Server-Sent Events.
Commands typed in the page (status, raw 5, cal ...) are written back to the board.

    python3 server.py --port /dev/cu.usbserial-XXXX          # real board
    python3 server.py --demo                                  # fake data, no board

Then open http://localhost:8790/ . Only one program can hold the serial port: close
`make monitor` / the Arduino IDE Serial Monitor first, and stop this before uploading.
"""
import argparse
import fcntl
import json
import math
import os
import queue
import random
import subprocess
import termios
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

HERE = Path(__file__).resolve().parent
BACKLOG = 400

lock = threading.Lock()
backlog = []          # last BACKLOG lines
clients = []          # one queue.Queue per SSE client
status = {"source": "starting", "connected": False}
writer = None         # callable(str) -> None, sends a command line to the board
last_cmd = ("", 0.0)  # (command, time) of the last command sent, to drop duplicates from several tabs


LOG_DIR = HERE.parents[3] / "build" / "trip_tracker" / "serial-logs"   # build/ is gitignored
log_file = None
log_path = None


def open_log(tag):
    """One log file per server run: every line from the board (<), every command sent (>), status (#)."""
    global log_file, log_path
    LOG_DIR.mkdir(parents=True, exist_ok=True)
    log_path = LOG_DIR / f"{time.strftime('%Y%m%d-%H%M%S')}-{tag}.log"
    log_file = open(log_path, "a", buffering=1, encoding="utf-8")
    status["log"] = str(log_path)


def write_log(kind, text):
    if log_file is None or kind not in ("line", "sent", "status"):
        return
    mark = {"line": "<", "sent": ">", "status": "#"}[kind]
    ts = time.strftime("%Y-%m-%d %H:%M:%S") + f".{int(time.time() * 1000) % 1000:03d}"
    try:
        log_file.write(f"{ts} {mark} {text}\n")
    except OSError:
        pass


def publish(kind, text):
    msg = json.dumps({"k": kind, "t": text, "ts": time.time()})
    write_log(kind, text)
    with lock:
        if kind == "line":
            backlog.append(msg)
            del backlog[:-BACKLOG]
        for q in list(clients):
            try:
                q.put_nowait(msg)
            except queue.Full:
                pass


def set_status(**kw):
    if all(status.get(k) == v for k, v in kw.items()):
        return                       # no change: don't spam the page or the log
    status.update(kw)
    publish("status", json.dumps(status))


def port_holder(port):
    """Name + pid of another process that has the serial port open, or None."""
    try:
        out = subprocess.run(["lsof", "-Fpc", port], capture_output=True, text=True, timeout=3).stdout
    except (OSError, subprocess.TimeoutExpired):
        return None
    pid = cmd = None
    for ln in out.splitlines():
        if ln.startswith("p"):
            pid = ln[1:]
        elif ln.startswith("c"):
            cmd = ln[1:]
    if not pid:
        return None
    try:   # name the app that owns it (Arduino IDE's serial-monitor is the usual one)
        chain = subprocess.run(["ps", "-o", "command=", "-p", pid], capture_output=True, text=True).stdout
        if "Arduino" in chain or "arduino" in chain:
            ppid = subprocess.run(["ps", "-o", "ppid=", "-p", pid], capture_output=True, text=True).stdout.strip()
            parent = subprocess.run(["ps", "-o", "command=", "-p", ppid], capture_output=True, text=True).stdout
            if "Arduino IDE" in parent:
                cmd = "Arduino IDE Serial Monitor"
    except OSError:
        pass
    return f"{cmd} (pid {pid})"


# ---------------------------------------------------------------- real board
def open_serial(port, baud):
    """Open the USB serial port directly (no arduino-cli, no pty): raw 8N1, exclusive."""
    fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    try:
        fcntl.ioctl(fd, termios.TIOCEXCL)          # nobody else may open it while we hold it
    except OSError:
        pass
    a = termios.tcgetattr(fd)
    speed = getattr(termios, f"B{baud}")
    a[0] = 0                                       # iflag: no CR/LF translation, no flow control
    a[1] = 0                                       # oflag: raw output
    a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
    a[3] = 0                                       # lflag: no echo, not canonical
    a[4] = a[5] = speed
    a[6][termios.VMIN] = 1
    a[6][termios.VTIME] = 0
    termios.tcsetattr(fd, termios.TCSANOW, a)
    termios.tcflush(fd, termios.TCIOFLUSH)         # drop bytes queued before we opened
    fcntl.fcntl(fd, fcntl.F_SETFL, fcntl.fcntl(fd, fcntl.F_GETFL) & ~os.O_NONBLOCK)
    return fd


def run_monitor(port, baud):
    global writer
    while True:
        if not os.path.exists(port):
            set_status(source=port, connected=False, error="board not plugged in (port missing)")
            time.sleep(2)
            continue
        holder = port_holder(port)
        if holder:
            set_status(source=port, connected=False, error=f"port busy: held by {holder}. Close it.")
            time.sleep(2)
            continue
        try:
            fd = open_serial(port, baud)
        except OSError as e:
            h = port_holder(port)
            set_status(source=port, connected=False,
                       error=(f"port busy: held by {h}. Close it." if h else f"cannot open port: {e.strerror}") + " — retrying")
            time.sleep(3)
            continue
        wlock = threading.Lock()

        def send(s, fd=fd):
            with wlock:
                os.write(fd, (s.strip() + "\r\n").encode())
        writer = send
        # "connected" only once real data arrives; until then we are just "opening".
        set_status(source=port, connected=False, error="opening port…")
        buf = b""
        while True:
            try:
                chunk = os.read(fd, 4096)
            except OSError:
                break                              # unplugged / reset of the USB bridge
            if not chunk:
                break
            buf += chunk
            if len(buf) > 8192:                    # no newline for a long time: garbage, drop it
                buf = b""
            *lines, buf = buf.split(b"\n")
            for raw in lines:
                line = raw.decode("utf-8", "replace").replace("\r", "").strip()
                if not line:
                    continue
                # drop the garbage bytes the ESP32 ROM prints at 74880 baud during reset,
                # and run-together lines (firmware lines are < 330 chars)
                if len(line) > 400 or sum(c.isprintable() for c in line) < 0.8 * len(line):
                    continue
                set_status(source=port, connected=True, error=None)
                publish("line", line)
        writer = None
        try:
            os.close(fd)
        except OSError:
            pass
        set_status(source=port, connected=False, error="port closed (unplugged or reset) — retrying")
        time.sleep(2)


# ---------------------------------------------------------------- demo stream
def run_demo():
    """Synthetic stream in the firmware's log format, for trying the page without a board."""
    global writer
    state = {"raw_hz": 2}
    cmds = queue.Queue()
    writer = lambda s: cmds.put(s.strip())
    set_status(source="demo", connected=True, error=None)
    t0 = time.time()
    lat, lon, crs, kmh = 27.7172, 85.3240, 90.0, 0.0
    gps, last_beat, last_raw, ev_until = "NO_DATA", 0, 0, 0
    for line in ["wifi ap trip_tracker 192.168.4.1 pass=tt-demo1234", "cal nominal",
                 "chip temp=40.0C", "trip_tracker boot ok reset=poweron"]:
        publish("line", line)
    while True:
        now = time.time() - t0
        ms = int(now * 1000)
        while not cmds.empty():
            c = cmds.get()
            if c == "tft sync":
                for op in ["tft F 0000", "tft R 0 0 480 36 18e3", "tft T 8 10 2 2 ffff 18e3 trip_tracker  DEMO",
                           "tft T 20 60 6 6 ffff 0000 " + f"{kmh:5.1f}", "tft T 380 100 2 2 c618 0000 km/h",
                           "tft C 390 220 60 7bef", "tft L 330 220 450 220 4208", "tft L 390 160 390 280 4208",
                           "tft c 390 220 6 07e0", "tft T 20 200 2 2 07e0 0000 GPS FIX  8 sats",
                           "tft r 4 290 472 26 4208", "tft T 10 298 1 2 ffe0 0000 WiFi trip_tracker  192.168.4.1"]:
                    publish("line", op)
                publish("line", "tft sync")
            elif c == "wifi":
                publish("line", "wifi ap trip_tracker 192.168.4.1 pass=tt-demo1234 clients=1 up=1")
            elif c == "status":
                publish("line", f"status gps={gps} sats=8 hdop=0.9 kmh={kmh:.1f} acc=UNCAL dist_m=0 (demo)")
            elif c.startswith("raw "):
                arg = c[4:]
                if arg.isdigit() and 1 <= int(arg) <= 20:
                    state["raw_hz"] = int(arg)
                    publish("line", f"raw on hz={arg}")
                else:
                    publish("line", f"raw reject hz={arg} (1..20)")
            else:
                publish("line", f"unknown command: {c} (demo)")
        if gps == "NO_DATA" and now > 3:
            publish("line", "gps cfg sent"); publish("line", "gps NO_DATA -> NO_FIX sats=0 hdop=--"); gps = "NO_FIX"
        if gps == "NO_FIX" and now > 8:
            publish("line", "gps NO_FIX -> FIX sats=8 hdop=0.9"); gps = "FIX"
        if gps == "FIX":
            kmh = 45 + 15 * math.sin(now / 7)
            crs = (crs + 2 * math.sin(now / 5)) % 360
        lon_g = 0.04 * math.sin(now * 1.3) + random.gauss(0, 0.01)
        lat_g = 0.08 * math.sin(now / 2.1) + random.gauss(0, 0.01)
        if int(now) % 23 == 20 and now > ev_until:
            ev_until = now + 3
        if now < ev_until and now > ev_until - 1.2:
            lon_g = -0.48
        if now >= ev_until and ev_until and now < ev_until + 0.1:
            publish("line", f"event BRAKE g=-0.48 ms=1200 kmh={kmh:.0f} flags=uncal")
            ev_until = 0
        if ms - last_beat >= 1000:
            last_beat = ms
            publish("line", f"heartbeat {ms // 1000}")
            publish("line", f"tft T 20 60 6 6 ffff 0000 {kmh:5.1f}")
            if gps == "FIX":
                d = kmh / 3.6 / 111320
                lat += d * math.cos(math.radians(crs)); lon += d * math.sin(math.radians(crs)) / math.cos(math.radians(lat))
                publish("line", f"fix lat={lat:.6f} lon={lon:.6f} kmh={kmh:.1f} crs={crs:.0f} sats=8")
        if ms - last_raw >= 1000 / state["raw_hz"]:
            last_raw = ms
            fx = gps == "FIX"
            gz = 1 + random.gauss(0, 0.01)
            publish("line",
                    f"raw t={ms} mvx={1650 + lon_g * 330:.0f} mvy={1650 + lat_g * 330:.0f} mvz={1650 + gz * 330:.0f} "
                    f"gx={lon_g:+.3f} gy={lat_g:+.3f} gz={gz:+.3f} lon={lon_g:+.3f} lat={lat_g:+.3f} "
                    f"gps={gps} sats={8 if fx else 0} hdop={'0.9' if fx else '--'} "
                    f"lat_deg={f'{lat:.6f}' if fx else '--'} lon_deg={f'{lon:.6f}' if fx else '--'} "
                    f"kmh={f'{kmh:.1f}' if fx else '--'} crs={f'{crs:.0f}' if fx else '--'} alt={'1400' if fx else '--'} "
                    f"utc={time.strftime('%H%M%S', time.gmtime())} wifi=1 cli=1")
        time.sleep(0.02)


# ---------------------------------------------------------------- http
class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        if self.path in ("/", "/index.html"):
            body = (HERE / "index.html").read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)
        elif self.path == "/log":
            body = log_path.read_bytes() if log_path and log_path.exists() else b""
            self.send_response(200)
            self.send_header("Content-Type", "text/plain; charset=utf-8")
            self.send_header("Content-Disposition", f'attachment; filename="{log_path.name if log_path else "trip.log"}"')
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        elif self.path == "/events":
            q = queue.Queue(maxsize=2000)
            with lock:
                for m in backlog:
                    q.put_nowait(m)
                clients.append(q)
            q.put_nowait(json.dumps({"k": "status", "t": json.dumps(status), "ts": time.time()}))
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            try:
                while True:
                    try:
                        m = q.get(timeout=15)
                        self.wfile.write(f"data: {m}\n\n".encode())
                    except queue.Empty:
                        self.wfile.write(b": ping\n\n")
                    self.wfile.flush()
            except (BrokenPipeError, ConnectionResetError):
                pass
            finally:
                with lock:
                    if q in clients:
                        clients.remove(q)
        else:
            self.send_error(404)

    def do_POST(self):
        if self.path != "/cmd":
            return self.send_error(404)
        n = int(self.headers.get("Content-Length", "0") or 0)
        cmd = self.rfile.read(min(n, 200)).decode("utf-8", "replace").strip()
        ok = bool(cmd) and len(cmd) <= 80 and cmd.isprintable() and writer is not None
        global last_cmd
        now = time.time()
        # several open dashboard tabs all send `wifi` / `tft sync` on (re)connect: send it once
        dup = ok and cmd in ("wifi", "tft sync", "status") and last_cmd[0] == cmd and now - last_cmd[1] < 2
        if ok and not dup:
            last_cmd = (cmd, now)
            publish("sent", cmd)
            writer(cmd)
        self.send_response(204 if ok else 400)
        self.end_headers()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", help="serial port, e.g. /dev/cu.usbserial-A5069RR4")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--http", type=int, default=8790, help="HTTP port (default 8790)")
    ap.add_argument("--demo", action="store_true", help="fake data, no board needed")
    a = ap.parse_args()
    if not a.demo and not a.port:
        ap.error("pass --port /dev/cu.usbserial-XXXX or --demo")
    open_log("demo" if a.demo else "board")
    target = run_demo if a.demo else (lambda: run_monitor(a.port, a.baud))
    threading.Thread(target=target, daemon=True).start()
    srv = ThreadingHTTPServer(("127.0.0.1", a.http), Handler)
    print(f"trip_tracker dashboard: http://localhost:{a.http}/  ({'demo' if a.demo else a.port})", flush=True)
    print(f"logging every line to {log_path}", flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main()
