"""Compare six acquisition-only windows in a V4 0.6.3-ppk run.
Usage: python analysis/v4_drdy.py build/drdy/run.raw.csv build/drdy/base.csv
"""
import csv
import sys
from statistics import mean
from ppk_cycles import bursts, load


def compare(x, rows):
    # The first report follows OTA, the last runs into rollback. Locate the
    # five isolated reports between them, without using the current under test.
    events = bursts(x, 13, 100)
    matches = []
    for k in range(len(events)-6):
        group = events[k:k+7]
        # Reject the pre-upload interval. Interior bursts are ordinary reports.
        if any(not 100 <= b-a <= 500 for a,b in group[1:-1]):
            continue
        if all(9000 < c-b < 10200 for (_, b), (c, _) in zip(group, group[1:])):
            matches.append(group)
    if len(matches) != 1:
        raise ValueError(f'Expected one six-interval sequence, found {matches}')
    group, = matches
    logs = [rows[j:j+7] for j in range(len(rows)-6)
            if [int(r['seq']) for r in rows[j:j+7]] == list(range(1,8))
            and all(r['mode']=='1' for r in rows[j:j+7])]
    if not logs:
        raise ValueError('Missing active reports 1 through 7')
    log = logs[-1]
    if any(int(r['errors']) for r in log):
        raise ValueError('Sensor bus errors')
    values = []
    for i, ((_, b), (c, _)) in enumerate(zip(group, group[1:])):
        # Remove both edges, including the GPIO handover after report 4.
        a, z = b+200, c-200
        samples = int(log[i+1]['samples'])-int(log[i]['samples'])
        if not 900 <= samples <= 1080:
            raise ValueError(f'Interval {i+1}: unexpected sample count {samples}')
        values.append(float(x[a:z].mean()))
        print(f'{i+1} {a/1000:.3f}–{z/1000:.3f} s  {samples} samples between reports  {values[-1]:.5f} mA')
    timer, gpio = mean(values[:3]), mean(values[3:])
    print(f'Timer {timer:.5f} mA, DRDY {gpio:.5f} mA, saving {(timer-gpio)*1000:.1f} µA ({100*(1-gpio/timer):.2f}%)')


if __name__ == '__main__':
    with open(sys.argv[2]) as f:
        compare(load(sys.argv[1]), list(csv.DictReader(f)))
