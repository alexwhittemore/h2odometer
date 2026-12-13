"""Is CurrentRanger autoranging data usable? Capture a few seconds WITHOUT
forcing a range, then look for range-switch artifacts.

With a large reservoir cap on the DUT rail the true current is smooth, so a
good capture should be continuous. Artifacts show up as:
  * bimodal readings: the uA-range and mA-range readings of the same current
    disagree (offset/gain mismatch between ranges)
  * spikes/dropouts on samples adjacent to a range switch (settling)
  * samples clamped at a range's full scale

The range of each sample is inferred from its magnitude and resolution
(< ~3 mA and fine-grained => uA range). Usage:
  python3 analysis/autorange_check.py [--seconds 5] [--out data/autorange]
"""
import argparse
import statistics as st
import time

import serial
import serial.tools.list_ports

CR_VID = 0x04D8


def port():
    for p in serial.tools.list_ports.comports():
        if p.vid == CR_VID:
            return p.device
    raise SystemExit("CurrentRanger not found on USB")


def drain(p, sec):
    t0, buf = time.time(), b""
    while time.time() - t0 < sec:
        buf += p.read(8192)
    return buf.decode("ascii", "replace")


def menu_line(p, key):
    p.reset_input_buffer()
    p.write(b"?")
    m = drain(p, 0.8)
    return next((l.strip() for l in m.splitlines() if l.strip().startswith(key)), "")


def ensure(p, key, good, cmd):
    for _ in range(4):
        if good(menu_line(p, key)):
            return True
        p.write(cmd)
        time.sleep(0.3)
    return False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seconds", type=float, default=5.0)
    ap.add_argument("--out", default="analysis/data/autorange")
    a = ap.parse_args()

    p = serial.Serial(port(), 230400, timeout=0.3)
    p.dtr = p.rts = True
    time.sleep(0.3)
    # NOTE: no range command sent -- leave the meter in whatever (auto)range state.
    print("logging:", ensure(p, "USB Logging:", lambda l: l.endswith("1"), b"u"),
          "exponent:", ensure(p, "LoggingFormat=", lambda l: l.endswith("0"), b"f"),
          "autooff:", ensure(p, "AutoOff=", lambda l: "DISABLED" in l, b"a"))
    print("menu:", menu_line(p, "Auto"), "|", menu_line(p, "Range"))

    p.reset_input_buffer()
    t0, rows, raw, buf = time.monotonic(), [], [], ""
    while time.monotonic() - t0 < a.seconds:
        buf += p.read(8192).decode("ascii", "replace").replace("\r", "\n")
        ts = time.monotonic() - t0
        *lines, buf = buf.split("\n")
        for ln in lines:
            ln = ln.strip()
            if "e" not in ln.lower():
                continue
            try:
                m, e = ln.lower().split("e")
                rows.append((ts, float(m) * 10 ** int(e) * 1e3))  # mA
                raw.append(ln)
            except ValueError:
                pass
    p.close()

    with open(a.out + ".csv", "w") as f:
        f.write("t_s,mA,raw\n")
        for (t, v), r in zip(rows, raw):
            f.write(f"{t:.4f},{v:.6f},{r}\n")

    v = [x for _, x in rows]
    n = len(v)
    print(f"\n{n} samples in {a.seconds:.1f} s ({n / a.seconds:.0f} S/s) -> {a.out}.csv")
    if n < 50:
        return
    s = sorted(v)
    q = lambda f: s[int(f * (n - 1))]
    print(f"mean {st.mean(v):.4f} mA  median {q(.5):.4f}  p1 {q(.01):.4f}  p99 {q(.99):.4f}  "
          f"min {s[0]:.4f}  max {s[-1]:.4f}")

    # Range inference: uA-range readings are < ~3.3 mA; mA-range readings carry
    # ~1 mA resolution (raw mantissa reflects that), so classify by magnitude
    # plus whether the value is a coarse multiple.
    def rng(x):
        return "uA" if abs(x) < 3.3 else "mA"
    r = [rng(x) for x in v]
    switches = [i for i in range(1, n) if r[i] != r[i - 1]]
    ua = [x for x, k in zip(v, r) if k == "uA"]
    ma = [x for x, k in zip(v, r) if k == "mA"]
    print(f"inferred: uA {len(ua)} ({100 * len(ua) / n:.1f}%), mA {len(ma)} ({100 * len(ma) / n:.1f}%), "
          f"{len(switches)} switches ({len(switches) / a.seconds:.1f}/s)")
    if ua:
        print(f"  uA-range readings: mean {st.mean(ua):.4f} mA, sd {st.pstdev(ua):.4f}")
    if ma:
        print(f"  mA-range readings: mean {st.mean(ma):.4f} mA, sd {st.pstdev(ma):.4f}")
    # Distinct values in each class reveal quantization (mA range is coarse).
    print(f"  distinct values: uA {len(set(round(x, 6) for x in ua))}, mA {len(set(round(x, 6) for x in ma))}")

    # Settling: compare samples right after a switch to the run's median.
    med = q(.5)
    post = [abs(v[i] - med) for i in switches if i < n]
    post2 = [abs(v[i + 1] - med) for i in switches if i + 1 < n]
    steady = [abs(v[i] - med) for i in range(n) if all(abs(i - j) > 3 for j in switches[:2000])] or [0]
    print(f"|dev from median|: at switch {st.mean(post) if post else 0:.4f}, "
          f"1 after {st.mean(post2) if post2 else 0:.4f}, away from switches {st.mean(steady):.4f} mA")
    # Time-block means: a usable capture has stable 0.5 s block means.
    blk = {}
    for t, x in rows:
        blk.setdefault(int(t / 0.5), []).append(x)
    bm = [st.mean(b) for k, b in sorted(blk.items()) if len(b) > 20]
    if len(bm) > 1:
        print(f"0.5 s block means: {', '.join(f'{x:.3f}' for x in bm)}  (sd {st.pstdev(bm):.4f})")
    print("\nfirst 40 raw lines:\n  " + "\n  ".join(raw[:40]))


if __name__ == "__main__":
    main()
