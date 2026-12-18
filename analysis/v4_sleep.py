"""Integrate the Dec 16 0.6.0 PPK2 run. Windows identified by the V4 sequence log.
Run from the repo root with NumPy. For other captures identify boundaries anew.
"""
import json
from pathlib import Path
import numpy as np
from ppk_cycles import bursts, load


def cycles(x, start, stop, period):
    events = [(a, b) for a, b in bursts(x, 13, 100) if start < b < stop]
    if len(events) != 4:
        raise ValueError(f'Expected four boundaries in {start}..{stop}, found {events}')
    records = []
    for (_, begin), (a, b) in zip(events, events[1:]):
        duration = (b-begin)/1000
        if abs(duration-period) > period*.05:
            raise ValueError(f'Unexpected cadence at {a}')
        tx, = bursts(x[a:b], 170, 25)
        baseline = x[begin:a]
        records.append(dict(start_s=begin/1000, period_s=duration,
                            median_mA=np.median(baseline), sleep_mA=baseline.mean(),
                            report_ms=b-a, report_mC=x[a:b].sum()/1000,
                            tx_ms=tx[1]-tx[0], tx_mC=x[a+tx[0]:a+tx[1]].sum()/1000,
                            peak_1ms_mA=x[a:b].max(), cycle_mC=x[begin:b].sum()/1000))
    seconds = sum(r['period_s'] for r in records)
    energy = sum(r['cycle_mC'] for r in records)
    reports = sum(r['report_mC'] for r in records)
    sleep = seconds - sum(r['report_ms'] for r in records)/1000
    return dict(mean_mA=energy/seconds, sleep_mA=(energy-reports)/sleep,
                radio_cycle_percent=100*reports/energy, cycles=records)


def profile(x, before, after):
    def led(data, start):
        window = data[start:start+20000]
        if len(window) != 20000 or window.max() > 5:
            raise ValueError('Need a quiet 20 s window')
        return dict(median_mA=np.median(window), sleep_mA=window.mean())
    def window(a, b):
        z = x[a:b]
        return dict(start_s=a/1000, end_s=b/1000, mean_mA=z.mean(), median_mA=np.median(z))
    active = cycles(x, 341000, 373000, 10)
    idle = cycles(x, 541000, len(x), 118)
    days = {}
    for hours in [0, .25, 1, 2, 4, 24]:
        daily = (24-hours)*idle['mean_mA'] + hours*active['mean_mA']
        days[hours] = dict(mAh_day=daily, days_80_percent=2400/daily, days_ideal=3000/daily)
    # Development window after association, before next OTA. Align TX fronts.
    tx = bursts(x[265000:290000], 210, 32)
    if len(tx) != 3:
        raise ValueError('Expected two full development intervals')
    dev = window(265000+tx[0][0], 265000+tx[-1][0])
    return dict(development=dev, first_standby=window(425000,535000), post_motion=window(395000,401000),
                led_connected=led(before,395000), led_removed=led(after,40000),
                active=active, idle=idle, lifetime_by_active_hours=days)


if __name__ == '__main__':
    root = Path(__file__).resolve().parent.parent
    x, old, modified = (load(root/'build'/path) for path in
                        ('dual/test.raw.csv','ppk/v4/live.raw.csv','dual/led.raw.csv'))
    summary = profile(x, old, modified)
    here = root/'analysis'
    (here/'v4_sleep_cycles.json').write_text(json.dumps(summary, indent=2)+'\n')
    # Small, shareable trace excerpts. Each value is a 1 ms mean in mA.
    row = summary['idle']['cycles'][-1]
    end = round((row['start_s']+row['period_s'])*1000)
    excerpts = dict(development=x[278200:278700], standby=x[end-2000:end-1800], sampling=x[345000:345200],
                    report=x[end-500:end+20], trigger=x[391300:392400])
    traces = {k: np.round(v,5).tolist() for k,v in excerpts.items()}
    template = (here/'v4_sleep.template.html').read_text()
    html = template.replace('/*MEASUREMENTS*/', json.dumps(dict(
        idle=summary['idle']['mean_mA'], active=summary['active']['mean_mA'], traces=traces)))
    (here/'v4_sleep.html').write_text(html)
