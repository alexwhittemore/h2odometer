#!/usr/bin/env python3
"""V0 vs V1 comparison: one representative cycle from each capture on the same
axes, so the deep-sleep floor drop (radio sleep) is visible at a glance."""
import numpy as np

FG, MUTED, GRID, BG = "#15202b", "#5a6b7b", "#dde5ec", "#ffffff"
C_FLOOR, C_CPU, C_TX = "#3b82f6", "#f59e0b", "#ef4444"
FLOOR, TX = 20.0, 90.0
YMAX = 120.0


def color(v):
    return C_TX if v >= TX else (C_CPU if v >= FLOOR else C_FLOOR)


def load_cycle(path, rate, t0, t1):
    cur = np.genfromtxt(path, delimiter=",", skip_header=1)[:, 1]
    a, b = int(t0 * rate), int(t1 * rate)
    seg = cur[a:b]
    t = np.arange(len(seg)) / rate
    return t, seg


W, PH, PAD_L, PAD_R, PAD_T, PAD_B = 980, 230, 60, 20, 44, 40
GAP = 58
H = PAD_T + PH + GAP + PAD_T + PH + PAD_B


def panel(s, y0, t, cur, title, floor_mA):
    xmax = t[-1]
    px = lambda v: PAD_L + v / xmax * (W - PAD_L - PAD_R)
    py = lambda v: y0 + PH - min(v, YMAX) / YMAX * PH
    s.append(f'<text x="{PAD_L}" y="{y0-20}" font-size="15" font-weight="700" fill="{FG}">{title}</text>')
    for g in range(0, int(YMAX) + 1, 20):
        yy = py(g)
        s.append(f'<line x1="{PAD_L}" y1="{yy:.1f}" x2="{W-PAD_R}" y2="{yy:.1f}" stroke="{GRID}"/>')
        s.append(f'<text x="{PAD_L-8}" y="{yy+4:.1f}" font-size="11" fill="{MUTED}" text-anchor="end">{g}</text>')
    for g in range(0, int(xmax) + 1, 2):
        s.append(f'<text x="{px(g):.1f}" y="{y0+PH+18}" font-size="11" fill="{MUTED}" text-anchor="middle">{g}</text>')
    s.append(f'<text x="{PAD_L}" y="{y0+PH+34}" font-size="11" fill="{MUTED}">time (s)</text>')
    # floor marker
    fy = py(floor_mA)
    s.append(f'<line x1="{PAD_L}" y1="{fy:.1f}" x2="{W-PAD_R}" y2="{fy:.1f}" stroke="{C_FLOOR}" stroke-dasharray="6 4" stroke-width="1.4"/>')
    s.append(f'<text x="{W-PAD_R-6}" y="{fy-6:.1f}" font-size="12" font-weight="700" fill="{C_FLOOR}" text-anchor="end">floor {floor_mA:.1f} mA</text>')
    # trace, colored by level
    k = 0
    while k < len(cur) - 1:
        c = color(cur[k]); pts = [f'{px(t[k]):.2f},{py(cur[k]):.2f}']
        while k < len(cur) - 1 and color(cur[k + 1]) == c:
            k += 1; pts.append(f'{px(t[k]):.2f},{py(cur[k]):.2f}')
        s.append(f'<polyline points="{" ".join(pts)}" fill="none" stroke="{c}" stroke-width="1.3"/>')
        k += 1
    s.append(f'<rect x="{PAD_L}" y="{y0}" width="{W-PAD_L-PAD_R}" height="{PH}" fill="none" stroke="{GRID}"/>')


t0, c0 = load_cycle("data/fullcycle_high_3v7.csv", 1251.0, 49.5, 61.0)
t1, c1 = load_cycle("data/v1_radiosleep_high_3v7.csv", 1245.0, 27.5, 39.0)
s = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}" font-family="-apple-system,Segoe UI,Roboto,sans-serif">',
     f'<rect width="{W}" height="{H}" fill="{BG}"/>']
panel(s, PAD_T + 8, t0, c0, "V0 baseline — radio left in RX during deep sleep (floor 12.4 mA)", 12.4)
panel(s, PAD_T + 8 + PH + GAP, t1, c1, "V1 radio-sleep — one line added before deep sleep (floor 3.2 mA)", 3.2)
s.append('</svg>')
open("compare_v0_v1.svg", "w").write("\n".join(s))
print("wrote compare_v0_v1.svg")
