"""Reproduce the Dec 16 V4 profile from build/ppk/v4/live.raw.csv."""
import json
from pathlib import Path
import numpy as np
from ppk_cycles import bursts, load


def analyze(x):
    # Verify boundaries against the recorded API events and long current steps.
    wakes = bursts(x, 13, 100)
    misses = [(a, b) for a, b in wakes if 315000 < a < 345000]
    normal = [(a, b) for a, b in wakes if a > 349000 and b < len(x)]
    if len(misses) != 3 or len(normal) < 4:
        raise ValueError('Need three test timeouts and three completed production reports')
    if not 385000 < normal[0][1] < 395000:
        raise ValueError('Unexpected end of development session')

    def wake(a, b):
        (t, u), = bursts(x[a:b], 170, 25)
        return dict(start_s=a/1000, wake_ms=b-a, wake_mC=x[a:b].sum()/1000,
                    tx_ms=u-t, tx_mC=x[a+t:a+u].sum()/1000,
                    post_ms=b-a-u, peak_1ms_mA=x[a:b].max())

    cycles = []
    for (_, start), (a, b) in zip(normal, normal[1:]):
        if not 110000 < a-start < 125000:
            raise ValueError('Unexpected motion or timer cadence')
        cycles.append(dict(**wake(a, b), sleep_start_s=start/1000,
                           period_s=(b-start)/1000, sleep_mA=x[start:a].mean(),
                           mean_mA=x[start:b].mean(), cycle_mC=x[start:b].sum()/1000))
    idle = sum(c['cycle_mC'] for c in cycles)/sum(c['period_s'] for c in cycles)
    # Align to successive TX fronts to include complete intervals.
    def window(start, end):
        tx = bursts(x[start:end], 170, 28)
        a, b = start + tx[0][0], start + tx[-1][0]
        if len(tx) < 3:
            raise ValueError('Missing transmissions')
        return dict(start_s=a/1000, end_s=b/1000, intervals=len(tx)-1, mean_mA=x[a:b].mean())
    return dict(idle_mA=idle, idle_cycles=cycles, misses=[wake(a,b) for a,b in misses],
                active=window(250000,305000), wifi=window(212000,245000),
                quiet_median_mA=np.median(x[395000:495000]))


if __name__ == '__main__':
    here = Path(__file__).resolve().parent
    result = analyze(load(here.parent/'build/ppk/v4/live.raw.csv'))
    (here/'v4_ppk_cycles.json').write_text(json.dumps(result, indent=2)+'\n')
    print(json.dumps(result, indent=2))
