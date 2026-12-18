"""Dec 17 V4 skip-validation bootloader A/B from one 927 s, 3.8 V PPK2 capture.

Event times (s into build/fastboot/run.raw.csv, from build/fastboot/events.txt):
  262  helper 0.6.1-bench (4.5 s timer, WARN) running on the original bootloader
  340  original 0x0-0x9000 saved; 347 new bootloader written and read back
  351  helper restarted; deep-sleep wakes now use the new bootloader
  431  production 0.6.1 (WARN, skip-validation app config) installed
Compare the same helper app on both bootloaders, then measure production idle.
"""
import csv
from pathlib import Path
from statistics import mean
from ppk_cycles import bursts, integrate, load

here = Path(__file__).resolve().parent
bench = here.parent/'build/fastboot'


def timer_wakes(x, events, start, end, name):
    rows = []
    group = [(a, b) for a, b in events if start < a/1000 < end and b-a < 1000]
    for (a, b), nxt in zip(group, group[1:] + [None]):
        # Keep regular timer wakes only: one before the next 4.5 s sleep.
        if nxt and not 4500 < nxt[0]-a < 5200:
            continue
        tx = bursts(x[a:b], 170, 25)
        if len(tx) != 1:
            continue
        (t, u), = tx
        rows.append(dict(test=name, start_s=a/1000, pre_ms=t, tx_ms=u-t, post_ms=b-a-u,
                         pre_mC=round(x[a:a+t].sum()/1000, 4),
                         wake_mC=round(x[a:b].sum()/1000, 4)))
    return rows


if __name__ == '__main__':
    x = load(bench/'run.raw.csv')
    events = bursts(x, 13, 50)
    rows = (timer_wakes(x, events, 268, 332, 'helper, original bootloader') +
            timer_wakes(x, events, 360, 426, 'helper, skip-validation bootloader'))
    with (here/'v4_fastboot.csv').open('w', newline='') as f:
        w = csv.DictWriter(f, fieldnames=rows[0], lineterminator='\n')
        w.writeheader()
        w.writerows(rows)
    for name in dict.fromkeys(r['test'] for r in rows):
        g = [r for r in rows if r['test'] == name]
        print(f"{name}: n={len(g)} pre_ms={sorted({r['pre_ms'] for r in g})} "
              f"mean pre {mean(r['pre_ms'] for r in g):.1f} ms, "
              f"{mean(r['pre_mC'] for r in g):.3f} mC; wake {mean(r['wake_mC'] for r in g):.3f} mC")
    # Production idle: three complete ~2 min check-in cycles after initial lock.
    idle = integrate(x, bursts(x, 13, 50), 558.8, 3)
    for r in idle:
        print({k: round(v, 4) for k, v in r.items()})
    print('production idle mean mA', round(mean(r['mean_mA'] for r in idle), 4),
          'sleep mA', round(mean(r['sleep_mA'] for r in idle), 4),
          'wake mC', round(mean(r['wake_mC'] for r in idle), 3))
