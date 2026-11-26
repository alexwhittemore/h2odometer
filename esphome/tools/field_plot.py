#!/usr/bin/env python3
"""Turn the sensor's development-mode field trace into an interactive 3-D plot.

The sensor (firmware 0.4.1+) logs every mirrored magnetometer sample while in
development mode:
    [D][magtrace]: <ulp sample #> <ms> <x uT> <y uT> <z uT> <ULP turns>
and every 10 s its calibration:
    [I][magcal]: valid=1 axes=0/1 center=.../.../... radius=.../.../... mode=0 ...

Capture the log from the sensor's web server (it streams log lines as server-
sent events), for example for 60 s while water runs:
    curl -sN -u admin:devpass1 --max-time 60 http://SENSOR_IP/events > trace.txt
A serial log (esphome logs ...) works too. Then:
    python3 field_plot.py trace.txt field.html
"""
import json
import re
import sys

ANSI = re.compile(r"\x1b\[[0-9;]*m")
NUM = r"(-?\d+(?:\.\d+)?)"
TRACE = re.compile(r"\[magtrace[^\]]*\]:?\s+(\d+) (\d+) " + " ".join([NUM] * 4))
CAL = re.compile(r"\[magcal[^\]]*\]:?\s+valid=(\d) axes=(\d+)/(\d+) center=" + "/".join([NUM] * 3) +
                 " radius=" + "/".join([NUM] * 3) + r" mode=(\d+)")


def parse(lines):
    samples, cals, seen = [], [], set()
    for line in lines:
        line = ANSI.sub("", line)
        m = TRACE.search(line)
        if m:
            n = int(m.group(1))
            if n in seen:
                continue
            seen.add(n)
            samples.append([n, int(m.group(2))] + [float(m.group(i)) for i in range(3, 7)])
            continue
        m = CAL.search(line)
        if m and m.group(1) == "1":
            cals.append({"t": samples[-1][1] if samples else 0, "axes": [int(m.group(2)), int(m.group(3))],
                         "center": [float(m.group(i)) for i in range(4, 7)],
                         "radius": [float(m.group(i)) for i in range(7, 10)], "mode": int(m.group(10))})
    samples.sort()
    return samples, cals


PAGE = """<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Meter Field Trace</title>
<script src="https://cdn.jsdelivr.net/npm/plotly.js-dist-min@2.35.2/plotly.min.js"></script>
<style>
:root{--bg:#fbfaf8;--fg:#1d1c1a;--muted:#6b6862;--line:#e4e1dc}
@media (prefers-color-scheme:dark){:root{--bg:#171615;--fg:#ecebe8;--muted:#9c9890;--line:#2d2b29}}
body{margin:0;background:var(--bg);color:var(--fg);font:15px/1.45 system-ui,sans-serif}
main{max-width:1100px;margin:0 auto;padding:20px 16px}
h1{font-size:20px;margin:0 0 4px} p{color:var(--muted);margin:0 0 14px}
.plot{width:100%;border-top:1px solid var(--line)} #p3{height:min(75vh,680px)} #pt{height:300px}
</style></head><body><main>
<h1>Meter field trace</h1><p id="sub"></p>
<div id="p3" class="plot"></div><div id="pt" class="plot"></div>
</main><script>
const S = __SAMPLES__, C = __CALS__;
const dark = matchMedia('(prefers-color-scheme: dark)').matches;
const fg = dark ? '#ecebe8' : '#1d1c1a', grid = dark ? '#2d2b29' : '#e4e1dc';
const t0 = S.length ? S[0][1] : 0, t = S.map(s => (s[1] - t0) / 1000);
const col = i => S.map(s => s[i]);
const dur = t.length ? t[t.length - 1] : 0, turns = S.length ? S[S.length - 1][5] - S[0][5] : 0;
document.getElementById('sub').textContent =
  `${S.length} samples over ${dur.toFixed(1)} s, ${Math.abs(turns).toFixed(2)} ULP turns. Color is time. Drag to rotate.`;
const traces = [{type: 'scatter3d', mode: 'lines', x: col(2), y: col(3), z: col(4), name: 'field',
  line: {width: 4, color: t, colorscale: 'Viridis', colorbar: {title: 's', thickness: 10}},
  hovertemplate: 'x %{x:.2f}<br>y %{y:.2f}<br>z %{z:.2f} µT<extra></extra>'}];
if (C.length) {
  const c = C[C.length - 1], lo = c.center.map((v, i) => v - c.radius[i]), hi = c.center.map((v, i) => v + c.radius[i]);
  const ex = [], ey = [], ez = [];
  const P = (a, b, d) => [a ? hi[0] : lo[0], b ? hi[1] : lo[1], d ? hi[2] : lo[2]];
  for (const [a, b] of [[0,1],[2,3],[4,5],[6,7],[0,2],[1,3],[4,6],[5,7],[0,4],[1,5],[2,6],[3,7]]) {
    const pa = P(a & 1, a & 2, a & 4), pb = P(b & 1, b & 2, b & 4);
    ex.push(pa[0], pb[0], null); ey.push(pa[1], pb[1], null); ez.push(pa[2], pb[2], null);
  }
  traces.push({type: 'scatter3d', mode: 'lines', x: ex, y: ey, z: ez, name: 'calibrated range',
    line: {width: 2, color: dark ? '#9c9890' : '#8a867f', dash: 'dash'}, hoverinfo: 'skip'});
  traces.push({type: 'scatter3d', mode: 'markers', x: [c.center[0]], y: [c.center[1]], z: [c.center[2]],
    name: `center (axes ${'XYZ'[c.axes[0]]}${'XYZ'[c.axes[1]]})`, marker: {size: 5, color: '#d9480f'}});
}
traces.push({type: 'scatter3d', mode: 'markers', x: [S[0] && S[0][2]], y: [S[0] && S[0][3]], z: [S[0] && S[0][4]],
  name: 'now', marker: {size: 6, color: fg}});
const axis = n => ({title: n + ' µT', color: fg, gridcolor: grid, zerolinecolor: grid, backgroundcolor: 'rgba(0,0,0,0)'});
Plotly.newPlot('p3', traces, {paper_bgcolor: 'rgba(0,0,0,0)', font: {color: fg}, margin: {l: 0, r: 0, t: 10, b: 0},
  legend: {orientation: 'h'}, scene: {xaxis: axis('X'), yaxis: axis('Y'), zaxis: axis('Z'), aspectmode: 'data', camera: {eye: {x: 1.9, y: -1.9, z: 1.3}}},
  updatemenus: [{type: 'buttons', x: 0, y: 1.08, showactive: false, bgcolor: dark ? '#2d2b29' : '#fff', font: {color: fg},
    buttons: [{label: 'Play', method: 'skip', args: []}]}]}, {responsive: true});
const now = traces.length - 1;
let timer = null;
document.getElementById('p3').on('plotly_buttonclicked', () => {
  if (timer) { clearInterval(timer); timer = null; return; }
  let i = 0; const step = Math.max(1, Math.round(S.length / 600));
  timer = setInterval(() => {
    if (i >= S.length) { clearInterval(timer); timer = null; return; }
    Plotly.restyle('p3', {x: [[S[i][2]]], y: [[S[i][3]]], z: [[S[i][4]]]}, [now]); i += step;
  }, 33);
});
const tl = (n, i, c) => ({x: t, y: col(i), name: n, mode: 'lines', line: {width: 1.5, color: c}});
Plotly.newPlot('pt', [tl('X', 2, '#2f6fb3'), tl('Y', 3, '#2f9e6b'), tl('Z', 4, '#b8742a'),
  {x: t, y: col(5), name: 'turns', yaxis: 'y2', mode: 'lines', line: {width: 2, color: fg, dash: 'dot'}}],
  {paper_bgcolor: 'rgba(0,0,0,0)', plot_bgcolor: 'rgba(0,0,0,0)', font: {color: fg}, margin: {l: 50, r: 50, t: 10, b: 40},
   legend: {orientation: 'h'}, xaxis: {title: 's', gridcolor: grid}, yaxis: {title: 'µT', gridcolor: grid},
   yaxis2: {title: 'turns', overlaying: 'y', side: 'right', showgrid: false}}, {responsive: true});
</script></body></html>
"""


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    with open(sys.argv[1], errors="replace") as f:
        samples, cals = parse(f)
    if not samples:
        sys.exit("No magtrace lines found: is the sensor in development mode on firmware 0.4.1 or later?")
    page = PAGE.replace("__SAMPLES__", json.dumps(samples)).replace("__CALS__", json.dumps(cals))
    with open(sys.argv[2], "w") as f:
        f.write(page)
    print(f"{len(samples)} samples, {len(cals)} calibration lines -> {sys.argv[2]}")


if __name__ == "__main__":
    main()
