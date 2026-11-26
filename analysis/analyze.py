#!/usr/bin/env python3
"""Analyze a BattLab-One current capture of the water-meter sensor.

Reads a CSV (t_seconds,current_mA) produced by esphome/tools/battlab.py while the
sensor ran its normal deep-sleep -> wake -> report -> sleep cycle at 3.7 V, and
reports: steady-state average current, the per-cycle energy breakdown (always-on
floor vs the LoRa report burst), estimated battery life on a given cell, and the
payoff of the main power-reduction levers.

The BattLab streams at a measured ~1251 S/s (not the nominal 1000), so the time
axis is rebuilt from the true rate; average current is a sample mean and so is
rate-independent either way.

    python3 analyze.py data/fullcycle_high_3v7.csv --rate 1251 --capacity-mah 3000
"""
import argparse
import json
import os

import numpy as np

# State thresholds in mA (the floor oscillates ~9-16 mA as the ULP pulses the
# magnetometer; the CPU-active/RX plateau sits ~46-80 mA; LoRa TX tops ~95-114).
FLOOR_MAX = 20.0
TX_MIN = 90.0
EVENT_MIN = 25.0     # a report "event" is current sustained above this


def contiguous(mask, gap):
    """Yield (start,end) index spans where mask is True, bridging gaps<=gap."""
    idx = np.flatnonzero(mask)
    if idx.size == 0:
        return
    runs = []
    s = p = idx[0]
    for k in idx[1:]:
        if k - p <= gap:
            p = k
        else:
            runs.append((s, p)); s = p = k
    runs.append((s, p))
    yield from runs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("csv")
    ap.add_argument("--rate", type=float, default=1251.0, help="true samples/sec")
    ap.add_argument("--capacity-mah", type=float, default=3000.0)
    ap.add_argument("--usable", type=float, default=0.9,
                    help="usable fraction of rated capacity (default 0.9)")
    ap.add_argument("--trim-start-s", type=float, default=10.0,
                    help="seconds to drop at the start (cold boot) (default 10)")
    ap.add_argument("--out", default="results.json")
    args = ap.parse_args()

    raw = np.genfromtxt(args.csv, delimiter=",", skip_header=1)
    cur = raw[:, 1]
    n = cur.size
    t = np.arange(n) / args.rate           # real-time axis from the true rate
    dt = 1.0 / args.rate

    # Steady state: drop the cold-boot first cycle.
    keep = t >= args.trim_start_s
    tc, cc = t[keep], cur[keep]
    span = tc[-1] - tc[0]

    avg = cc.mean()
    floor_samples = cc[cc < FLOOR_MAX]
    floor = float(np.median(floor_samples))

    # Classify every steady-state sample.
    is_floor = cc < FLOOR_MAX
    is_tx = cc >= TX_MIN
    is_cpu = (~is_floor) & (~is_tx)
    frac = {k: float(v.mean()) for k, v in
            (("floor", is_floor), ("cpu", is_cpu), ("tx", is_tx))}
    # Charge share (mAh) of each class over the window.
    charge = {k: float(cc[m].sum() * dt / 3600.0) for k, m in
              (("floor", is_floor), ("cpu", is_cpu), ("tx", is_tx))}
    charge_total = avg * span / 3600.0

    # Report events: contiguous spans above EVENT_MIN, bridging <0.3 s dips.
    events = list(contiguous(cc >= EVENT_MIN, gap=int(0.3 * args.rate)))
    durs = [(e - s + 1) * dt for s, e in events]
    # charge ABOVE the floor that each event adds (the true cost of reporting)
    ev_charge = [float((cc[s:e + 1] - floor).sum() * dt / 3600.0) for s, e in events]
    starts = [tc[s] for s, _ in events]
    periods = list(np.diff(starts))

    period = float(np.median(periods)) if periods else float("nan")
    ev_dur = float(np.median(durs)) if durs else float("nan")
    ev_pk = float(cc.max())
    ev_add = float(np.median(ev_charge)) if ev_charge else float("nan")

    # Battery life (hours) = usable capacity / average current.
    usable_mah = args.capacity_mah * args.usable
    def life_days(mA):
        return usable_mah / mA / 24.0

    # Attack scenarios -----------------------------------------------------
    # The floor is present 100% of the time; report bursts add ev_add per period.
    report_mA = ev_add * 3600.0 / period            # time-avg current from reports
    base_floor_mA = avg - report_mA                  # ~ the always-on floor contribution
    scenarios = {
        "as_is": avg,
        "floor_to_0p5mA": 0.5 + report_mA,
        "report_every_60s": base_floor_mA + report_mA * (period / 60.0),
        "both": 0.5 + report_mA * (period / 60.0),
    }
    out = {
        "file": os.path.basename(args.csv),
        "rate_sps": args.rate,
        "steady_state_span_s": round(span, 2),
        "avg_mA": round(avg, 3),
        "floor_mA_median": round(floor, 3),
        "peak_mA": round(ev_pk, 2),
        "time_fraction": {k: round(v, 4) for k, v in frac.items()},
        "charge_share_mAh": {k: round(v, 5) for k, v in charge.items()},
        "charge_share_pct": {k: round(100 * charge[k] / charge_total, 1) for k in charge},
        "report": {
            "period_s": round(period, 2),
            "duration_s": round(ev_dur, 2),
            "peak_mA": round(ev_pk, 2),
            "charge_added_per_report_mAh": round(ev_add, 5),
            "time_avg_from_reports_mA": round(report_mA, 3),
            "n_events": len(events),
        },
        "battery": {
            "capacity_mAh": args.capacity_mah,
            "usable_fraction": args.usable,
            "usable_mAh": usable_mah,
            "life_days_as_is": round(life_days(avg), 2),
            "mAh_per_day": round(avg * 24, 2),
        },
        "scenarios_life_days": {k: round(life_days(v), 2) for k, v in scenarios.items()},
        "scenarios_avg_mA": {k: round(v, 3) for k, v in scenarios.items()},
    }
    print(json.dumps(out, indent=2))
    with open(args.out, "w") as f:
        json.dump(out, f, indent=2)
    print("\nwrote", args.out)


if __name__ == "__main__":
    main()
