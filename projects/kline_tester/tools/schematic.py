#!/usr/bin/env python3
"""Draws the kline_listener and kline_tester schematics as SVG.

Usage (from the repo root):
  python3 projects/kline_tester/tools/schematic.py \
      projects/kline_listener/docs/circuit.svg projects/kline_tester/docs/circuit.svg
Keep it in step with the BOM / wiring tables in both docs/README.md files.
Plain black-on-white (with its own white background) so it reads in GitHub's
light and dark themes.
"""
import sys

INK = "#1a1a1a"
MUTED = "#5c5b57"
ACCENT = "#1c5cab"   # GPIO / signal labels
WARN = "#9a3412"     # protection parts


class Svg:
    def __init__(self, w, h, title):
        self.w, self.h = w, h
        self.out = [
            f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}" '
            f'font-family="Helvetica, Arial, sans-serif" font-size="13">',
            f'<title>{title}</title>',
            f'<rect width="{w}" height="{h}" fill="#ffffff"/>',
            f'<g stroke="{INK}" stroke-width="1.6" fill="none" stroke-linecap="round" stroke-linejoin="round">',
        ]
        self.texts = []

    # ---- primitives ----
    def line(self, *pts):
        d = " ".join(f"{x},{y}" for x, y in pts)
        self.out.append(f'<polyline points="{d}"/>')

    def dot(self, x, y):
        self.out.append(f'<circle cx="{x}" cy="{y}" r="3.2" fill="{INK}"/>')

    def text(self, x, y, s, anchor="start", color=INK, size=13, weight="normal"):
        s = s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")
        self.texts.append(f'<text x="{x}" y="{y}" text-anchor="{anchor}" fill="{color}" font-size="{size}" '
                          f'font-weight="{weight}" stroke="none">{s}</text>')

    # ---- parts ----
    def res_h(self, x1, x2, y, ref, val, color=INK):
        cx = (x1 + x2) / 2
        self.line((x1, y), (cx - 22, y))
        self.line((cx + 22, y), (x2, y))
        self.out.append(f'<rect x="{cx-22}" y="{y-7}" width="44" height="14" stroke="{color}"/>')
        self.text(cx, y - 13, f"{ref} {val}", "middle", color)

    def res_v(self, x, y1, y2, ref, val, color=INK, label_left=False):
        cy = (y1 + y2) / 2
        self.line((x, y1), (x, cy - 22))
        self.line((x, cy + 22), (x, y2))
        self.out.append(f'<rect x="{x-7}" y="{cy-22}" width="14" height="44" stroke="{color}"/>')
        if label_left:
            self.text(x - 12, cy - 2, ref, "end", color)
            self.text(x - 12, cy + 13, val, "end", color)
        else:
            self.text(x + 12, cy - 2, ref, "start", color)
            self.text(x + 12, cy + 13, val, "start", color)

    def cap_v(self, x, y1, y2, ref, val):
        cy = (y1 + y2) / 2
        self.line((x, y1), (x, cy - 4))
        self.line((x, cy + 4), (x, y2))
        self.line((x - 11, cy - 4), (x + 11, cy - 4))
        self.line((x - 11, cy + 4), (x + 11, cy + 4))
        self.text(x + 15, cy - 2, ref)
        self.text(x + 15, cy + 13, val)

    def diode_h(self, x1, x2, y, ref, val, color=INK):
        """Anode at x1, cathode at x2 (current flows left to right)."""
        cx = (x1 + x2) / 2
        self.line((x1, y), (cx - 9, y))
        self.line((cx + 9, y), (x2, y))
        self.out.append(f'<polygon points="{cx-9},{y-9} {cx-9},{y+9} {cx+9},{y}" stroke="{color}" fill="#ffffff"/>')
        self.out.append(f'<line x1="{cx+9}" y1="{y-9}" x2="{cx+9}" y2="{y+9}" stroke="{color}"/>')
        self.text(cx, y - 15, f"{ref} {val}", "middle", color)

    def tvs_v(self, x, y1, y2, ref, val):
        """Unidirectional TVS: cathode at top (y1), anode at bottom (y2)."""
        cy = (y1 + y2) / 2
        self.line((x, y1), (x, cy - 9))
        self.line((x, cy + 9), (x, y2))
        self.out.append(f'<polygon points="{x-9},{cy+9} {x+9},{cy+9} {x},{cy-9}" stroke="{WARN}" fill="#ffffff"/>')
        self.out.append(f'<polyline points="{x-12},{cy-13} {x-9},{cy-9} {x+9},{cy-9} {x+12},{cy-5}" stroke="{WARN}"/>')
        self.text(x + 16, cy - 2, ref, color=WARN)
        self.text(x + 16, cy + 13, val, color=WARN)

    def fuse_h(self, x1, x2, y, ref, val):
        cx = (x1 + x2) / 2
        self.line((x1, y), (cx - 20, y))
        self.line((cx + 20, y), (x2, y))
        self.out.append(f'<rect x="{cx-20}" y="{y-7}" width="40" height="14" stroke="{WARN}"/>')
        self.out.append(f'<line x1="{cx-20}" y1="{y}" x2="{cx+20}" y2="{y}" stroke="{WARN}"/>')
        self.text(cx, y - 13, f"{ref} {val}", "middle", WARN)

    def gnd(self, x, y):
        self.line((x, y), (x, y + 6))
        self.line((x - 10, y + 6), (x + 10, y + 6))
        self.line((x - 6, y + 10), (x + 6, y + 10))
        self.line((x - 2, y + 14), (x + 2, y + 14))

    def clamp(self, x, y, ref):
        """BAT54S clamp drawn as a labelled block hanging off a node at (x, y)."""
        self.line((x, y), (x, y - 26))
        self.out.append(f'<rect x="{x-38}" y="{y-58}" width="76" height="32" rx="4" stroke="{WARN}" '
                        f'stroke-dasharray="4 3"/>')
        self.text(x, y - 45, f"{ref} BAT54S", "middle", WARN, 12)
        self.text(x, y - 32, "to 3V3 + GND", "middle", WARN, 11)

    def npn(self, cx, cy, ref, val):
        """NPN with base on the left, collector top, emitter bottom. Returns (base, collector, emitter) points."""
        self.out.append(f'<circle cx="{cx}" cy="{cy}" r="24"/>')
        self.line((cx - 8, cy - 13), (cx - 8, cy + 13))
        self.line((cx - 30, cy), (cx - 8, cy))
        self.line((cx - 8, cy - 6), (cx + 10, cy - 20), (cx + 10, cy - 34))
        self.line((cx - 8, cy + 6), (cx + 10, cy + 20), (cx + 10, cy + 34))
        self.out.append(f'<polygon points="{cx+10},{cy+20} {cx+1},{cy+19} {cx+6},{cy+12}" fill="{INK}"/>')
        self.text(cx + 30, cy - 2, ref)
        self.text(cx + 30, cy + 13, val)
        return (cx - 30, cy), (cx + 10, cy - 34), (cx + 10, cy + 34)

    def npn_r(self, cx, cy, ref, val):
        """NPN with base on the RIGHT, collector top, emitter bottom (both at cx-10)."""
        self.out.append(f'<circle cx="{cx}" cy="{cy}" r="24"/>')
        self.line((cx + 8, cy - 13), (cx + 8, cy + 13))
        self.line((cx + 30, cy), (cx + 8, cy))
        self.line((cx + 8, cy - 6), (cx - 10, cy - 20), (cx - 10, cy - 34))
        self.line((cx + 8, cy + 6), (cx - 10, cy + 20), (cx - 10, cy + 34))
        self.out.append(f'<polygon points="{cx-10},{cy+20} {cx-1},{cy+19} {cx-6},{cy+12}" fill="{INK}"/>')
        self.text(cx - 40, cy - 2, ref, "end")
        self.text(cx - 40, cy + 13, val, "end")
        return (cx + 30, cy), (cx - 10, cy - 34), (cx - 10, cy + 34)

    def connector(self, x, y_top, y_bot, title, pins):
        self.out.append(f'<rect x="{x}" y="{y_top}" width="120" height="{y_bot-y_top}" rx="8" fill="#f4f3f0"/>')
        self.text(x + 60, y_top - 10, title, "middle", INK, 14, "bold")
        for y, label in pins:
            self.text(x + 12, y + 4, label, "start", INK, 13)
            self.dot(x + 120, y)

    def mcu(self, x, y_top, y_bot, title, pins):
        self.out.append(f'<rect x="{x}" y="{y_top}" width="140" height="{y_bot-y_top}" rx="8" fill="#eef4fc"/>')
        self.text(x + 70, y_top - 10, title, "middle", INK, 14, "bold")
        for y, label, note in pins:
            self.dot(x, y)
            self.text(x + 10, y + 4, label, "start", ACCENT, 13, "bold")
            if note:
                self.text(x + 10, y + 18, note, "start", MUTED, 11)

    def note(self, x, y, lines, size=12):
        for i, s in enumerate(lines):
            self.text(x, y + i * (size + 5), s, color=MUTED, size=size)

    def save(self, path):
        self.out.append("</g>")
        self.out.extend(self.texts)
        self.out.append("</svg>")
        with open(path, "w") as f:
            f.write("\n".join(self.out) + "\n")


def listener(path):
    s = Svg(980, 670, "kline_listener circuit (resistors only, listen-only)")
    s.text(20, 30, "kline_listener: listen-only K-line probe (resistors + clamps, no transmit path)", weight="bold", size=16)
    ox, mx = 30, 800
    # OBD plug and ESP32
    s.connector(ox, 80, 560, "OBD-II plug", [(120, "16  Battery"), (300, "7   K-line"), (520, "4/5 Ground")])
    s.mcu(mx, 80, 560, "ESP32-S3 DevKitC-1", [
        (120, "GPIO5", "ADC1 (battery)"), (260, "GPIO4", "ADC1 (pin 7)"),
        (400, "GPIO18", "UART2 RX"), (470, "GPIO8", "level input"), (530, "GND", "")])
    px = ox + 120  # plug pin x

    # Lane A: battery tap  pin16 -> R7 -> node -> GPIO5
    y = 120
    s.res_h(px, 330, y, "R7", "100k (at plug)")
    na = 450
    s.line((330, y), (na, y), (mx, y))
    s.dot(na, y)
    s.res_v(na, y, y + 90, "R8", "10k", label_left=True)
    s.gnd(na, y + 90)
    s.line((na, y + 18), (na + 60, y + 18))
    s.cap_v(na + 60, y + 18, y + 90, "C2", "100 nF")
    s.gnd(na + 60, y + 90)
    s.clamp(na + 170, y, "D3")
    s.dot(na + 170, y)

    # pin 7 bus
    s.line((px, 300), (200, 300))
    s.dot(200, 300)
    s.line((200, 260), (200, 400))

    # Lane B: pin 7 ADC tap  -> R5 1M -> node -> GPIO4
    y = 260
    s.res_h(200, 330, y, "R5", "1M")
    nb = 450
    s.line((330, y), (nb, y), (mx, y))
    s.dot(nb, y)
    s.res_v(nb, y, y + 90, "R6", "100k", label_left=True)
    s.gnd(nb, y + 90)
    s.line((nb, y + 18), (nb + 60, y + 18))
    s.cap_v(nb + 60, y + 18, y + 90, "C1", "100 nF")
    s.gnd(nb + 60, y + 90)
    s.clamp(nb + 170, y, "D2")
    s.dot(nb + 170, y)

    # Lane C: RX tap  -> R1 220k -> node -> R3 1k -> GPIO18 ; node -> R4 1k -> GPIO8
    y = 400
    s.res_h(200, 330, y, "R1", "220k")
    nc = 450
    s.line((330, y), (nc, y))
    s.dot(nc, y)
    s.res_v(nc, y, y + 100, "R2", "100k", label_left=True)
    s.gnd(nc, y + 100)
    s.line((nc, y), (590, y))
    s.dot(590, y)
    s.res_h(590, 720, y, "R3", "1k")
    s.line((720, y), (mx, y))
    s.line((590, y), (590, 470))
    s.res_h(590, 720, 470, "R4", "1k")
    s.line((720, 470), (mx, 470))
    s.clamp(390, y, "D1")
    s.dot(390, y)

    # grounds
    s.line((px, 520), (175, 520))
    s.gnd(175, 520)
    s.line((mx, 530), (775, 530))
    s.gnd(775, 530)

    s.note(30, 590, [
        "All ground symbols = OBD pins 4/5 = ESP32 GND.  Power the ESP32 from USB with the Mac on battery (ground loop otherwise).",
        "RX tap 100k / (220k + 100k) = 0.3125: reads HIGH at >= 7.9 V on pin 7. ADC taps are x11 (1M/100k and 100k/10k).",
        "GPIO8 duplicates GPIO18: ESP32 core 3.x won't digitalRead() a UART pin (ADR 0018).",
        "BAT54S (SOT-23): pin 3 to the node, pin 2 to 3V3, pin 1 to GND. Full BOM: docs/README.md, ADR 0021.",
    ])
    s.save(path)


def tester(path):
    s = Svg(1040, 940, "kline_tester circuit (NPN transmit + resistor receive)")
    s.text(20, 30, "kline_tester: K-line tester (NPN transmit, resistor receive, protected pull-up)", weight="bold", size=16)
    ox, mx = 30, 860
    s.connector(ox, 80, 840, "OBD-II plug", [(120, "16  Battery"), (330, "7   K-line"), (800, "4/5 Ground")])
    s.mcu(mx, 80, 840, "ESP32-S3 DevKitC-1", [
        (120, "GPIO5", "ADC1 (+B)"), (480, "GPIO17", "UART2 TX (inverted)"),
        (590, "GPIO18", "UART2 RX"), (650, "GPIO8", "level input"), (740, "GPIO4", "ADC1 (pin 7)"),
        (810, "GND", "")])
    px = ox + 120
    y = 120
    s.fuse_h(px, 290, y, "F1", "250 mA fast")
    bx = 330
    s.line((290, y), (bx, y))
    s.dot(bx, y)
    s.text(bx + 6, y + 22, "+B", color=WARN, weight="bold")
    s.res_h(bx, 480, y, "R7", "100k")
    na = 560
    s.line((480, y), (na, y), (mx, y))
    s.dot(na, y)
    s.res_v(na, y, y + 90, "R8", "10k", label_left=True)
    s.gnd(na, y + 90)
    s.line((na, y + 18), (na + 60, y + 18))
    s.cap_v(na + 60, y + 18, y + 90, "C2", "100 nF")
    s.gnd(na + 60, y + 90)
    s.clamp(na + 170, y, "D3")
    s.dot(na + 170, y)
    ky = 330
    s.res_v(bx, y, ky, "RPU", "1k 1 W", color=WARN)
    tx = 380
    s.line((px, ky), (610, ky))
    for x in (bx, tx, 450, 610):
        s.dot(x, ky)
    s.text(470, ky - 10, "K-line (pin 7)", color=ACCENT, weight="bold")
    s.line((450, ky), (450, ky + 20))
    s.tvs_v(450, ky + 20, ky + 90, "D4", "SMBJ26A")
    s.gnd(450, ky + 90)
    dx = 610
    cy = ky + 60
    s.line((dx, ky), (dx, cy - 9))
    s.out.append(f'<polygon points="{dx-9},{cy-9} {dx+9},{cy-9} {dx},{cy+9}" stroke="{WARN}" fill="#ffffff"/>')
    s.out.append(f'<line x1="{dx-9}" y1="{cy+9}" x2="{dx+9}" y2="{cy+9}" stroke="{WARN}"/>')
    s.text(dx + 16, cy - 2, "D5", color=WARN)
    s.text(dx + 16, cy + 13, "1N4148", color=WARN)
    qy = 480
    base, coll, emit = s.npn_r(dx + 10, qy, "Q1", "MPSA06 (not S8050)")
    s.line((dx, cy + 9), (coll[0], coll[1]))
    s.gnd(emit[0], emit[1])
    bnode = 690
    s.line(base, (bnode, qy))
    s.dot(bnode, qy)
    s.res_v(bnode, qy, qy + 64, "RBE", "10k")
    s.gnd(bnode, qy + 64)
    s.res_h(bnode, 830, qy, "RB", "1k")
    s.line((830, qy), (mx, qy))
    s.line((tx, ky), (tx, 740))
    y = 590
    s.res_h(tx, 490, y, "R1", "22k")
    nc = 580
    s.line((490, y), (nc, y))
    s.clamp(530, y, "D1")
    s.dot(530, y)
    s.dot(nc, y)
    s.res_v(nc, y, y + 80, "R2", "10k", label_left=True)
    s.gnd(nc, y + 80)
    s.line((nc, y), (700, y))
    s.dot(700, y)
    s.res_h(700, 820, y, "R3", "1k")
    s.line((820, y), (mx, y))
    s.line((700, y), (700, 650))
    s.res_h(700, 820, 650, "R4", "1k")
    s.line((820, 650), (mx, 650))
    y = 740
    s.res_h(tx, 490, y, "R5", "100k")
    nd = 560
    s.line((490, y), (mx, y))
    s.dot(nd, y)
    s.res_v(nd, y, y + 66, "R6", "10k", label_left=True)
    s.gnd(nd, y + 66)
    s.dot(nd + 70, y)
    s.cap_v(nd + 70, y, y + 60, "C1", "100 nF")
    s.gnd(nd + 70, y + 60)
    s.clamp(nd + 190, y, "D2")
    s.dot(nd + 190, y)
    s.line((px, 800), (190, 800))
    s.gnd(190, 800)
    s.line((mx, 810), (835, 810))
    s.gnd(835, 810)
    s.note(30, 875, [
        "All ground symbols = OBD pins 4/5 = ESP32 GND. Red parts are protection: 250 mA fuse within 5 cm of the plug, 1 W pull-up, TVS, collector diode.",
        "GPIO17 high = Q1 on = K-line low (~1 V). Firmware inverts UART TX, so an idle UART leaves the line high. RX tap 22k/10k reads HIGH at >= 7.9 V.",
        "No TVS on the pin 16 lead itself. Mac on battery while the USB cable is connected. Full BOM: docs/README.md, ADR 0021.",
    ])
    s.save(path)


if __name__ == "__main__":
    listener(sys.argv[1])
    tester(sys.argv[2])
