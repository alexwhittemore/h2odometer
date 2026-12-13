#!/usr/bin/env python3
"""Render the power-test capture to a self-contained SVG: the full CurrentRanger
trace (1 s mean + max envelope, log current axis) with the four power modes
shaded and labelled, and the HP 34401A integrated readings overlaid as dots.

    python3 gen_plot_powertest.py data/powertest_run1 results_powertest.json current_trace_powertest.svg
"""
import json
import math
import sys

import numpy as np

base = sys.argv[1] if len(sys.argv) > 1 else "data/powertest_run1"
resj = sys.argv[2] if len(sys.argv) > 2 else "results_powertest.json"
OUT = sys.argv[3] if len(sys.argv) > 3 else "current_trace_powertest.svg"

cr = np.loadtxt(base + ".cr.csv", delimiter=",", skiprows=1)
t, mA = cr[:, 0], cr[:, 1]
t = t - t.min()
hp = np.loadtxt(base + ".hp.csv", delimiter=",", skiprows=1)
res = json.load(open(resj))
segs = res["schedule"]["segments"]
cal = res["schedule"]["segment_calibration"]
hp_mA = (hp[:, 1] - cal["a_volts"]) / cal["b_volts_per_mA"]
hp_t = hp[:, 0] - cr[0, 0]

# 1 s bins
idx = np.floor(t).astype(int)
n = idx.max() + 1
s = np.bincount(idx, weights=mA, minlength=n)
c = np.bincount(idx, minlength=n).astype(float)
mean = s / np.where(c > 0, c, 1)
mx = np.zeros(n)
np.maximum.at(mx, idx, mA)

W, H = 1160, 460
ML, MR, MT, MB = 64, 16, 48, 44
PW, PH = W - ML - MR, H - MT - MB
T0, T1 = 0, n
YMIN, YMAX = 1.5, 520.0  # mA, log


def x(tt):
    return ML + PW * (tt - T0) / (T1 - T0)


def y(v):
    v = max(v, YMIN)
    return MT + PH * (1 - (math.log10(v) - math.log10(YMIN)) / (math.log10(YMAX) - math.log10(YMIN)))


FG, MUTED, GRID, BG = "#15202b", "#5a6b7b", "#e2e8f0", "#ffffff"
SEG_COLOR = {"ACTIVE": "#dbeafe", "IDLE": "#dcfce7", "CALIBRATION": "#fef3c7", "DEV": "#fee2e2"}
SEG_LABEL = {"ACTIVE": "ACTIVE 10s", "IDLE": "IDLE 120s", "CALIBRATION": "CALIBRATION", "DEV": "DEV (Wi-Fi)"}

svg = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}" '
       f'font-family="-apple-system,Segoe UI,Roboto,sans-serif" font-size="12">',
       f'<rect width="{W}" height="{H}" fill="{BG}"/>']

# mode bands
for seg, r in segs.items():
    s0, s1 = r["window_s"]
    svg.append(f'<rect x="{x(s0):.1f}" y="{MT}" width="{x(s1)-x(s0):.1f}" height="{PH}" '
               f'fill="{SEG_COLOR[seg]}"/>')
    mid = (s0 + s1) / 2
    svg.append(f'<text x="{x(mid):.1f}" y="{MT+14}" fill="{MUTED}" text-anchor="middle" '
               f'font-weight="600">{SEG_LABEL[seg]}</text>')
    svg.append(f'<text x="{x(mid):.1f}" y="{MT+30}" fill="{FG}" text-anchor="middle" '
               f'font-weight="700">{r["mean_mA_cr"]:.1f} mA</text>')

# y gridlines (log decades + a few)
for gv in [2, 5, 10, 20, 50, 100, 200, 500]:
    yy = y(gv)
    svg.append(f'<line x1="{ML}" y1="{yy:.1f}" x2="{W-MR}" y2="{yy:.1f}" stroke="{GRID}"/>')
    svg.append(f'<text x="{ML-6}" y="{yy+4:.1f}" fill="{MUTED}" text-anchor="end">{gv}</text>')
# x ticks every 120 s
for tv in range(0, n, 120):
    svg.append(f'<text x="{x(tv):.1f}" y="{H-MB+16}" fill="{MUTED}" text-anchor="middle">{tv}</text>')
svg.append(f'<text x="{ML-44}" y="{MT+PH/2}" fill="{FG}" text-anchor="middle" '
           f'transform="rotate(-90 {ML-44} {MT+PH/2})">current (mA, log)</text>')
svg.append(f'<text x="{ML+PW/2}" y="{H-6}" fill="{FG}" text-anchor="middle">time (s)</text>')

# max envelope (faint) then mean (solid)
pts_mx = " ".join(f"{x(i):.1f},{y(mx[i]):.1f}" for i in range(n))
svg.append(f'<polyline points="{pts_mx}" fill="none" stroke="#f9a8d4" stroke-width="0.6" opacity="0.8"/>')
pts = " ".join(f"{x(i):.1f},{y(mean[i]):.1f}" for i in range(n))
svg.append(f'<polyline points="{pts}" fill="none" stroke="{FG}" stroke-width="1.1"/>')

# HP readings as dots
for tt, vv in zip(hp_t, hp_mA):
    if 0 <= tt <= n:
        svg.append(f'<circle cx="{x(tt):.1f}" cy="{y(vv):.1f}" r="2.2" fill="#2563eb" opacity="0.85"/>')

svg.append(f'<text x="{W-MR}" y="{MT-30}" fill="{MUTED}" text-anchor="end">'
           f'black = CurrentRanger 1 s mean &#183; pink = 1 s max &#183; blue dots = HP 34401A (1.67 s integ.)</text>')
svg.append("</svg>")
open(OUT, "w").write("\n".join(svg))
print("wrote", OUT, len("\n".join(svg)), "bytes")
