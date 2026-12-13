#!/usr/bin/env python3
"""Analyze a dual-instrument power capture (see power_capture.py).

Cross-calibrates the HP 34401A (OUT voltage) against the CurrentRanger by a
least-squares fit over the whole run, so the HP's high-resolution, 1.67 s-
integrated averages are reported in mA on the CurrentRanger's calibration.

Two modes:
  --mode normal    : overall stats for a single-mode capture (floor, burst,
                     period, duty, mean, battery life).
  --mode schedule  : find the power-test cycle anchor (the DEV->ACTIVE drop) and
                     slice one cycle by the known segment durations, reporting
                     per-mode mean current (CurrentRanger and HP) + battery life.

    python3 analyze_power.py data/normal_active --mode normal
    python3 analyze_power.py data/powertest_run1 --mode schedule --json results_pt.json
"""
import argparse
import json

import numpy as np

# Power-test schedule (mirror of power_test.h, seconds).
SEG_ORDER = ["ACTIVE", "IDLE", "CALIBRATION", "DEV"]
SEG_SECONDS = {"ACTIVE": 120.0, "IDLE": 300.0, "CALIBRATION": 90.0, "DEV": 180.0}
CYCLE_S = sum(SEG_SECONDS.values())

CAPACITY_MAH = 3000.0
USABLE = 0.90


def load(basename):
    cr = np.loadtxt(basename + ".cr.csv", delimiter=",", skiprows=1)
    try:
        hp = np.loadtxt(basename + ".hp.csv", delimiter=",", skiprows=1)
    except (OSError, ValueError):
        hp = np.empty((0, 2))
    if cr.ndim == 1:
        cr = cr.reshape(-1, 2)
    if hp.ndim == 1 and hp.size:
        hp = hp.reshape(-1, 2)
    return cr, hp


def one_sec_bins(t, v, dt=1.0):
    """Mean of v over fixed dt-second bins. Returns (bin_center_t, mean_v)."""
    if len(t) == 0:
        return np.array([]), np.array([])
    b = np.floor(t / dt).astype(int)
    b -= b.min()
    n = b.max() + 1
    sums = np.bincount(b, weights=v, minlength=n)
    cnts = np.bincount(b, minlength=n).astype(float)
    with np.errstate(invalid="ignore"):
        means = np.where(cnts > 0, sums / cnts, np.nan)
    centers = (np.arange(n) + 0.5) * dt + np.floor(t.min() / dt) * dt
    return centers, means


def _fit(pairs):
    """Robust-ish linear fit hp_V = b*cr_mA + a. Returns dict + to_mA()."""
    pairs = np.asarray(pairs)
    x, y = pairs[:, 0], pairs[:, 1]
    b, a = np.polyfit(x, y, 1)
    resid = y - (b * x + a)
    ss_res = float(np.sum(resid ** 2))
    ss_tot = float(np.sum((y - y.mean()) ** 2)) or 1e-30
    r2 = 1.0 - ss_res / ss_tot
    rms_mA = float(np.sqrt(np.mean(resid ** 2)) / abs(b) * 1000.0)
    a, b = float(a), float(b)
    return {
        "a_volts": a, "b_volts_per_mA": b, "mV_per_mA": b * 1000.0,
        "offset_mA": -a / b, "n": int(len(pairs)), "r2": r2,
        "resid_rms_mA": rms_mA, "to_mA": (lambda bb, aa: (lambda v: (np.asarray(v) - aa) / bb))(b, a),
    }


def hp_calibration(cr, hp):
    """Fit hp_volts = a + b*cr_mA. Each HP reading integrates ~1.67 s but its
    timestamp lags the integration window by the serial round-trip; search a
    small time offset to align the CR pairing window, which otherwise corrupts
    the fit at 10 s burst edges (the means are unaffected either way)."""
    if len(hp) < 5:
        return None
    ct, cmA = cr[:, 0], cr[:, 1]
    best = None
    for off in np.arange(-2.5, 2.6, 0.25):
        pairs = []
        for t, v in hp:
            lo, hi = t - 1.67 + off, t + off
            m = (ct >= lo) & (ct <= hi)
            if m.sum() >= 5:
                pairs.append((cmA[m].mean(), v))
        if len(pairs) < 5:
            continue
        f = _fit(pairs)
        f["offset_s"] = float(off)
        if best is None or f["r2"] > best["r2"]:
            best = f
    return best


def life_days(mean_mA):
    return CAPACITY_MAH * USABLE / (mean_mA * 24.0)


def detect_bursts(ct, cmA, floor_thresh=15.0, min_gap_s=3.0):
    """Return burst onset times: 1 s-bins crossing above floor_thresh after being
    below it. Used to measure report cadence."""
    above = cmA > floor_thresh
    onsets = []
    for i in range(1, len(above)):
        if above[i] and not above[i - 1]:
            if not onsets or ct[i] - onsets[-1] >= min_gap_s:
                onsets.append(ct[i])
    return np.array(onsets)


def analyze_normal(cr, hp, cal):
    t, mA = cr[:, 0], cr[:, 1]
    dur = t[-1] - t[0]
    ct, cmean = one_sec_bins(t, mA)
    floor = float(np.nanpercentile(cmean, 10))
    mean = float(mA.mean())
    peak_inst = float(mA.max())
    peak_1s = float(np.nanmax(cmean))
    onsets = detect_bursts(ct, cmean)
    period = float(np.median(np.diff(onsets))) if len(onsets) > 2 else float("nan")
    out = {
        "duration_s": float(dur),
        "cr_samples": int(len(mA)),
        "cr_rate_sps": float(len(mA) / dur),
        "mean_mA_cr": mean,
        "floor_mA_p10": floor,
        "peak_inst_mA": peak_inst,
        "peak_1s_mA": peak_1s,
        "report_period_s": period,
        "n_bursts": int(len(onsets)),
        "life_days_cr": life_days(mean),
    }
    if cal:
        hp_mA = cal["to_mA"](hp[:, 1])
        out["mean_mA_hp"] = float(hp_mA.mean())
        out["life_days_hp"] = life_days(float(hp_mA.mean()))
        out["hp_readings"] = int(len(hp_mA))
    return out


def awake_blocks(ct, cmean, thresh=20.0, merge_gap_s=4.0, min_block_s=60.0):
    """Contiguous runs where the CPU is awake (the CALIBRATION/DEV plateau). The
    short bursts in the ACTIVE/IDLE sleep segments are brief and filtered out by
    min_block_s; brief dips within a plateau are bridged by merge_gap_s. NOTE:
    merge_gap_s must stay below the ACTIVE report gap (~7 s) or the 10 s-spaced
    ACTIVE bursts merge into a false plateau."""
    high = cmean > thresh
    runs = []
    i, n = 0, len(high)
    while i < n:
        if high[i]:
            j = i
            while j < n and high[j]:
                j += 1
            runs.append([ct[i], ct[j - 1]])
            i = j
        else:
            i += 1
    merged = []
    for s, e in runs:
        if merged and s - merged[-1][1] < merge_gap_s:
            merged[-1][1] = e
        else:
            merged.append([s, e])
    return [(s, e) for s, e in merged if e - s >= min_block_s]


def analyze_schedule(cr, hp, cal):
    t, mA = cr[:, 0], cr[:, 1]
    ct, cmean = one_sec_bins(t, mA)
    blocks = awake_blocks(ct, cmean)
    if not blocks:
        raise SystemExit("no awake (CALIB/DEV) block found; is this a power-test run?")

    # Each mode is measured from wherever it first appears in full, so one cycle
    # of data anywhere in the capture suffices (no contiguous-cycle requirement).
    # CALIBRATION+DEV come from one awake block (CALIB first 90 s, DEV the rest).
    # ACTIVE+IDLE come from a sleep region beginning at an awake block's end
    # (= ACTIVE start) that runs >=415 s before the next block / capture end.
    # The firmware's boundary clamp keeps every transition on time, so slicing by
    # nominal durations from each detected edge is exact; ends are clamped to the
    # observed extent so a window never bleeds into the neighbouring mode.
    ca, dv = SEG_SECONDS["CALIBRATION"], SEG_SECONDS["DEV"]
    ac, idl = SEG_SECONDS["ACTIVE"], SEG_SECONDS["IDLE"]
    bounds = {}
    for s, e in blocks:
        if e - s >= ca + 120:  # full CALIB(90) + most of DEV(180)
            bounds["CALIBRATION"] = (s, min(s + ca, e))
            bounds["DEV"] = (s + ca, e)
            break
    for k, (s, e) in enumerate(blocks):
        region_start = e
        region_end = blocks[k + 1][0] if k + 1 < len(blocks) else t[-1]
        if region_end - region_start >= ac + 60:  # full ACTIVE(120) + >=60 s IDLE
            bounds["ACTIVE"] = (region_start, region_start + ac)
            bounds["IDLE"] = (region_start + ac, min(region_start + ac + idl, region_end))
            break
    missing = [s for s in SEG_ORDER if s not in bounds]
    if missing:
        raise SystemExit(f"capture too short: no full occurrence of {missing}; capture >= ~850 s.")
    t_start = bounds["ACTIVE"][0]

    # First pass: per-segment CR mean (mA) and HP mean (volts), trimming the
    # first 5 s of settling at each boundary. For DEV also hold out the Wi-Fi
    # join transient (first 25 s) to report the connected-idle plateau.
    rows = {}
    seg_pairs = []  # (cr_mA_mean, hp_V_mean) for self-calibration
    for seg, (s, e) in bounds.items():
        trim = 25.0 if seg == "DEV" else 5.0
        m = (t >= s + trim) & (t < e)
        seg_mA = mA[m]
        row = {"window_s": [float(s), float(e)], "cr_samples": int(seg_mA.size),
               "mean_mA_cr": float(seg_mA.mean()) if seg_mA.size else float("nan"),
               "life_days_cr": life_days(float(seg_mA.mean())) if seg_mA.size else float("nan")}
        if len(hp):
            hm = (hp[:, 0] >= s + trim) & (hp[:, 0] < e)
            if hm.sum():
                row["hp_V_mean"] = float(hp[hm, 1].mean())
                row["hp_readings"] = int(hm.sum())
                if seg_mA.size:
                    seg_pairs.append((row["mean_mA_cr"], row["hp_V_mean"]))
        rows[seg] = row

    # Self-calibrate the HP from the steady per-segment means (clean: no burst-
    # edge misalignment), then convert each segment's HP mean to mA.
    seg_cal = _fit(seg_pairs) if len(seg_pairs) >= 2 else None
    if seg_cal:
        for seg, row in rows.items():
            if "hp_V_mean" in row:
                mA_hp = float(seg_cal["to_mA"](row["hp_V_mean"]))
                row["mean_mA_hp"] = mA_hp
                row["life_days_hp"] = life_days(mA_hp)
    return {"t_start_s": float(t_start),
            "awake_blocks_s": [[float(s), float(e)] for s, e in blocks],
            "segment_calibration": {k: v for k, v in (seg_cal or {}).items() if k != "to_mA"},
            "segments": rows}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("basename")
    ap.add_argument("--mode", choices=["normal", "schedule"], default="normal")
    ap.add_argument("--json")
    args = ap.parse_args()

    cr, hp = load(args.basename)
    cal = hp_calibration(cr, hp)

    print(f"CurrentRanger: {len(cr)} samples over {cr[-1,0]-cr[0,0]:.1f} s "
          f"({len(cr)/(cr[-1,0]-cr[0,0]):.0f} S/s)")
    print(f"HP 34401A: {len(hp)} readings")
    if cal:
        print(f"HP->mA fit: {cal['mV_per_mA']:.4f} mV/mA, offset {cal['offset_mA']:.3f} mA, "
              f"n={cal['n']}, R2={cal['r2']:.4f}, align {cal.get('offset_s',0):+.2f} s, "
              f"residual RMS {cal['resid_rms_mA']:.3f} mA")
    else:
        print("HP->mA fit: unavailable (too few HP readings)")

    result = {"calibration": {k: v for k, v in (cal or {}).items() if k != "to_mA"}}
    if args.mode == "normal":
        result["normal"] = analyze_normal(cr, hp, cal)
        r = result["normal"]
        print("\n== NORMAL-OPERATION SUMMARY ==")
        print(f"  mean (CR)          {r['mean_mA_cr']:.2f} mA" +
              (f"   | mean (HP) {r['mean_mA_hp']:.2f} mA" if "mean_mA_hp" in r else ""))
        print(f"  floor (p10, 1 s)   {r['floor_mA_p10']:.2f} mA")
        print(f"  peak  (inst/1 s)   {r['peak_inst_mA']:.1f} / {r['peak_1s_mA']:.1f} mA")
        print(f"  report period      {r['report_period_s']:.1f} s ({r['n_bursts']} bursts)")
        print(f"  battery life (CR)  {r['life_days_cr']:.1f} d" +
              (f"   | (HP) {r['life_days_hp']:.1f} d" if "life_days_hp" in r else "") +
              f"   [{CAPACITY_MAH:.0f} mAh @ {USABLE*100:.0f}%]")
    else:
        result["schedule"] = analyze_schedule(cr, hp, cal)
        s = result["schedule"]
        sc = s.get("segment_calibration")
        if sc:
            print(f"HP->mA (from segment means): {sc['mV_per_mA']:.4f} mV/mA, "
                  f"offset {sc['offset_mA']:.3f} mA, R2={sc['r2']:.5f}")
        print(f"\n== POWER-TEST PER-MODE (cycle anchored at t={s['t_start_s']:.1f} s) ==")
        hdr = f"  {'mode':<12} {'CR mean':>9} {'HP mean':>9} {'life(CR)':>9} {'life(HP)':>9}  window"
        print(hdr)
        for seg in SEG_ORDER:
            r = s["segments"][seg]
            cr_m = f"{r['mean_mA_cr']:.2f}"
            hp_m = f"{r['mean_mA_hp']:.2f}" if "mean_mA_hp" in r else "-"
            lc = f"{r['life_days_cr']:.1f}d"
            lh = f"{r['life_days_hp']:.1f}d" if "life_days_hp" in r else "-"
            w = f"[{r['window_s'][0]:.0f},{r['window_s'][1]:.0f}]s"
            print(f"  {seg:<12} {cr_m:>7} mA {hp_m:>7} mA {lc:>9} {lh:>9}  {w}")

    if args.json:
        with open(args.json, "w") as f:
            json.dump(result, f, indent=2)
        print(f"\nwrote {args.json}")


if __name__ == "__main__":
    main()
