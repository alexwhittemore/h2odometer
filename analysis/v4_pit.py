"""Integrate the Dec 17 V4 0.6.2 PPK2 recording, using 1 ms means."""
import json
from pathlib import Path
import numpy as np
from ppk_cycles import bursts, load
from v4_sleep import cycles

here = Path(__file__).resolve().parent


def analyze(x):
    # Locate each session from the OTA and radio log. The first test report
    # ends a continuous upload/reboot burst. Include only the following sleep.
    active = cycles(x, 73000, 107000, 10)
    reports = [(a,b) for a,b in bursts(x,13,100) if a > 175000 and b-a < 500]
    if len(reports) < 4:
        raise ValueError('Need four settled standby reports')
    start = reports[-4][0]
    idle = cycles(x, start, len(x), 118)
    dev = bursts(x[35000:63000],170,25)
    if len(dev) != 3:
        raise ValueError('Expected three development transmissions')
    left, right = (35000+dev[k][0] for k in (0,-1))
    return dict(active=active, idle=idle,
                development=dict(start_s=left/1000, end_s=right/1000, mean_mA=x[left:right].mean()))


def render(x, result):
    last = result['idle']['cycles'][-1]
    end = round((last['start_s']+last['period_s'])*1000)
    excerpts = dict(development=x[49500:50000], standby=x[end-2000:end-1800],
                    sampling=x[75000:75200], report=x[end-220:end+20],
                    trigger=x[122000:122600])
    data = dict(idle=result['idle']['mean_mA'], active=result['active']['mean_mA'],
                traces={k: np.round(v,5).tolist() for k,v in excerpts.items()})
    template = (here/'v4_sleep.template.html').read_text().replace('0.6.0','0.6.2')
    template = template.replace("['V4 · 0.5.2',.6487,50.668]", "['V4 · 0.6.0',.498,5.003]")
    template = template.replace('The earlier V4 also had its green LED connected.',
                                'Both V4 measurements were taken with the green LED disconnected.')
    (here/'v4_pit.html').write_text(template.replace('/*MEASUREMENTS*/', json.dumps(data)))


if __name__ == '__main__':
    x = load(here.parent/'build/pit/run.raw.csv')
    result = analyze(x)
    (here/'v4_pit_cycles.json').write_text(json.dumps(result, indent=2)+'\n')
    render(x, result)
