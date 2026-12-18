"""Measure Dec 17 V4 wake-to-TX timing from the 3.8 V PPK2 capture."""
import csv
from pathlib import Path
from statistics import mean
from ppk_cycles import bursts, load

here = Path(__file__).resolve().parent
bench = here.parent/'build/wake'


def analyze(x):
    # Each test starts after an acknowledged OTA. Its first timer wake
    # enters armed standby. The last wake includes automatic rollback.
    starts = [13.8, 66.3, 119.7, 170.4]  # recorded upload completions, s
    events = bursts(x, 13, 100)
    rows = []
    for test, start in enumerate(starts):
        end = starts[test+1] if test<3 else len(x)/1000
        group = [(a,b) for a,b in events if start+4 < a/1000 < end and b-a < 1000]
        count = 6 if test<3 else 11
        # 4.5 s sleeps plus one report, before rollback to normal firmware.
        group = group[:count]
        if len(group)!=count or any(not 4800 < c-a < 5200 for (a,b),(c,d) in zip(group,group[1:])):
            raise ValueError(f'Check timing for {test}: {group}')
        for seq,(a,b) in enumerate(group[1:],3):
            name = ('control','pad','quiet','short' if seq%2 else 'standard')[test]
            (t,u), = bursts(x[a:b],170,25)
            rows.append(dict(test=name, seq=seq, start_s=a/1000, pre_ms=t,
                             tx_ms=u-t, post_ms=b-a-u, pre_mC=round(x[a:a+t].sum()/1000,4),
                             wake_mC=round(x[a:b].sum()/1000,4)))
    return rows


if __name__=='__main__':
    rows = analyze(load(bench/'run.raw.csv'))
    with (here/'v4_wake.csv').open('w',newline='') as f:
        writer=csv.DictWriter(f,fieldnames=rows[0],lineterminator='\n')
        writer.writeheader()
        writer.writerows(rows)
    for name in ('control','pad','quiet','standard','short'):
        group=[r for r in rows if r['test']==name]
        print(name, [r['pre_ms'] for r in group],
              *(round(mean(r[k] for r in group),3) for k in ('pre_ms','pre_mC','wake_mC')))
