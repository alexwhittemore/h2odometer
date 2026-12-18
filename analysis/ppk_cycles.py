"""Integrate bench cycles from ppk_capture.py 1 ms means, including sleep.
Select clean groups by the approximate start of their first wake in seconds.
Example: python ppk_cycles.py pass.raw.csv full=34:3 missed=64:3 idle=94:3
"""
import argparse
import json
from pathlib import Path

import numpy as np


def bursts(x, threshold, minimum_ms):
    edges = np.diff(np.r_[False, x > threshold, False].astype(int))
    return [(int(a), int(b)) for a, b in zip(np.where(edges == 1)[0], np.where(edges == -1)[0])
            if b - a >= minimum_ms]


def integrate(x, starts, start_s, count):
    i = min(range(len(starts)), key=lambda j: abs(starts[j][0] - start_s * 1000))
    if abs(starts[i][0] - start_s * 1000) > 2000 or i + count >= len(starts):
        raise ValueError(f"Missing cycle boundaries near {start_s} s")
    rows = []
    for j in range(i, i + count):
        a, b = starts[j]
        c = starts[j + 1][0]
        if c <= b:
            raise ValueError("No sleep between wakes")
        tx = bursts(x[a:b], 110, 25)
        row = dict(start_s=a / 1000, period_s=(c-a)/1000, wake_ms=b-a,
                   mean_mA=x[a:c].mean(), sleep_mA=x[b:c].mean(),
                   wake_mC=x[a:b].sum()/1000, cycle_mC=x[a:c].sum()/1000)
        if len(tx) == 1:
            t, u = tx[0]
            row.update(tx_ms=u-t, tx_mC=x[a+t:a+u].sum()/1000, post_ms=b-a-u,
                       post_mC=x[a+u:b].sum()/1000)
        rows.append(row)
    return rows


def load(path):
    t, x = np.loadtxt(path, delimiter=',', skiprows=1, usecols=(0, 1), unpack=True)
    if not np.allclose(np.diff(t), .001) or not np.isfinite(x).all():
        raise ValueError("Expected consecutive finite 1 ms means")
    return x


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('csv', type=Path)
    parser.add_argument('groups', nargs='*')
    parser.add_argument('--threshold', type=float, default=13)
    parser.add_argument('--minimum-ms', type=int, default=100)
    args = parser.parse_args()
    x = load(args.csv)
    starts = bursts(x, args.threshold, args.minimum_ms)
    groups = {}
    for spec in args.groups:
        label, span = spec.split('=')
        start, count = span.split(':')
        groups[label] = integrate(x, starts, float(start), int(count))
    print(json.dumps(groups or starts, indent=2))
