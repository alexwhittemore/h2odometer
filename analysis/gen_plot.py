#!/usr/bin/env python3
"""Render the current capture to a self-contained SVG with two stacked panels:
the full multi-cycle trace as a min/max envelope, and one cycle at full
resolution showing the deep-sleep floor, CPU/RX plateau and LoRa-TX bursts.
Colors are level-coded (floor / CPU+RX / LoRa TX)."""
import sys

import numpy as np

CSV = sys.argv[1] if len(sys.argv) > 1 else "data/fullcycle_high_3v7.csv"
OUT = sys.argv[2] if len(sys.argv) > 2 else "current_trace.svg"
RATE = 1251.0
FLOOR, TX = 20.0, 90.0
C_FLOOR, C_CPU, C_TX = "#3b82f6", "#f59e0b", "#ef4444"
FG, MUTED, GRID, BG = "#15202b", "#5a6b7b", "#dde5ec", "#ffffff"


def color(v):
    return C_TX if v >= TX else (C_CPU if v >= FLOOR else C_FLOOR)


cur = np.genfromtxt(CSV, delimiter=",", skip_header=1)[:, 1]
n = cur.size
t = np.arange(n) / RATE

W, PH, PAD_L, PAD_R, PAD_T, PAD_B, GAP = 1000, 250, 56, 16, 34, 36, 54
H = PAD_T + PH + GAP + PAD_T + PH + PAD_B
YMAX = 120.0


def panel(y0, xmax, draw_fn, xlabel, title, subtitle):
    s = []
    px = lambda v: PAD_L + v / xmax * (W - PAD_L - PAD_R)
    py = lambda v: y0 + PH - min(v, YMAX) / YMAX * PH
    s.append(f'<text x="{PAD_L}" y="{y0-16}" font-size="15" font-weight="600" fill="{FG}">{title}</text>')
    s.append(f'<text x="{PAD_L}" y="{y0-2}" font-size="12" fill="{MUTED}">{subtitle}</text>')
    for g in range(0, int(YMAX) + 1, 20):
        yy = py(g)
        s.append(f'<line x1="{PAD_L}" y1="{yy:.1f}" x2="{W-PAD_R}" y2="{yy:.1f}" stroke="{GRID}"/>')
        s.append(f'<text x="{PAD_L-8}" y="{yy+4:.1f}" font-size="11" fill="{MUTED}" text-anchor="end">{g}</text>')
    step = 2 if xmax <= 12 else 20
    g = 0
    while g <= xmax + 1e-6:
        xx = px(g)
        s.append(f'<text x="{xx:.1f}" y="{y0+PH+18}" font-size="11" fill="{MUTED}" text-anchor="middle">{g:.0f}</text>')
        g += step
    s.append(f'<text x="{(PAD_L+W-PAD_R)/2:.0f}" y="{y0+PH+32}" font-size="11" fill="{MUTED}" text-anchor="middle">{xlabel}</text>')
    s.append(f'<text transform="translate(16,{y0+PH/2}) rotate(-90)" font-size="11" fill="{MUTED}" text-anchor="middle">current (mA)</text>')
    draw_fn(s, px, py)
    s.append(f'<rect x="{PAD_L}" y="{y0}" width="{W-PAD_L-PAD_R}" height="{PH}" fill="none" stroke="{GRID}"/>')
    return "\n".join(s)


# Panel 1: full-trace min/max envelope (~1200 columns).
cols = 1200
edges = np.linspace(0, n, cols + 1).astype(int)
def draw_full(s, px, py):
    for a, b in zip(edges[:-1], edges[1:]):
        if b <= a:
            continue
        seg = cur[a:b]
        lo, hi = float(seg.min()), float(seg.max())
        s.append(f'<line x1="{px(t[a]):.2f}" y1="{py(lo):.2f}" x2="{px(t[a]):.2f}" y2="{py(hi):.2f}" stroke="{color(hi)}" stroke-width="1"/>')

# Panel 2: one cycle at full resolution (~59.5..70 s), colored polyline segments.
z0, z1 = int(59.5 * RATE), int(70.0 * RATE)
def draw_zoom(s, px, py):
    k = z0
    while k < z1 - 1:
        # group consecutive samples of the same color into one polyline
        c = color(cur[k])
        pts = [f'{px(t[k]-t[z0]):.2f},{py(cur[k]):.2f}']
        while k < z1 - 1 and color(cur[k + 1]) == c:
            k += 1
            pts.append(f'{px(t[k]-t[z0]):.2f},{py(cur[k]):.2f}')
        s.append(f'<polyline points="{" ".join(pts)}" fill="none" stroke="{c}" stroke-width="1.3"/>')
        k += 1

legend = (f'<rect x="{PAD_L}" y="8" width="11" height="11" fill="{C_FLOOR}"/>'
          f'<text x="{PAD_L+16}" y="18" font-size="12" fill="{FG}">deep-sleep floor ~12.4 mA</text>'
          f'<rect x="{PAD_L+230}" y="8" width="11" height="11" fill="{C_CPU}"/>'
          f'<text x="{PAD_L+246}" y="18" font-size="12" fill="{FG}">CPU awake + RX listen ~50 mA</text>'
          f'<rect x="{PAD_L+500}" y="8" width="11" height="11" fill="{C_TX}"/>'
          f'<text x="{PAD_L+516}" y="18" font-size="12" fill="{FG}">LoRa TX ~114 mA</text>')

y1 = PAD_T + 28
y2 = y1 + PH + GAP + PAD_T
svg = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H+28}" viewBox="0 0 {W} {H+28}" font-family="-apple-system,Segoe UI,Roboto,sans-serif">',
       f'<rect width="{W}" height="{H+28}" fill="{BG}"/>', legend,
       panel(y1, t[-1], draw_full, "time (s)", "Full capture — 12 report cycles",
             "min/max envelope; a report every ~10 s, flat ~12 mA floor between"),
       panel(y2, (z1 - z0) / RATE, draw_zoom, "time within cycle (s)",
             "One cycle at full resolution",
             "~3.2 s wake: LoRa TX bursts + a long RX listen window, then deep sleep"),
       '</svg>']
open(OUT, "w").write("\n".join(svg))
print("wrote", OUT, "bytes", len("\n".join(svg)))
