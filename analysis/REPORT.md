# Sensor power analysis — deep-sleep/report cycle at 3.7 V

> **Tags:** `firmware: esphome` · `sensor.yaml 0.3.3-era` · `historical` — superseded by
> [POWER_MODES_REPORT.md](POWER_MODES_REPORT.md) (ESPHome v0.4.9).

**Date:** 2026-11-26 · **Firmware:** 0.3.3-era `sensor.yaml` (BattLab reports device fw 1.002)
**Instrument:** BattLab-One (`esphome/tools/battlab.py`), 3.7 V preset (≈50 %‑charged LiPo),
high current range (800 µA–500 mA), measured stream rate **1251 S/s**, 120 s capture.
**DUT:** Heltec WiFi LoRa 32 V3, powered at its battery terminals (USB unplugged).

![Current trace](current_trace.png)

## Headline

| Metric | Value |
|---|---|
| **Average current (steady state)** | **29.6 mA** |
| Deep-sleep floor (between reports) | **12.4 mA** (DC ~9 mA + magnetometer pulses to ~16 mA) |
| Report burst peak (LoRa TX) | 114 mA |
| Report period | 9.98 s (firmware `sleep_duration: 10s`) |
| Report active window | ~3.2 s |
| Charge per day | 711 mAh/day |
| **Estimated battery life, 3 Ah cell @ 90 % usable** | **≈ 3.8 days** |

That life is far short of a battery sensor's goal, and the data shows exactly why:
nothing here is actually "low power" yet. Two problems dominate, roughly equally.

## Where the energy goes (per 10 s cycle)

| Bucket | Share of charge | What it is |
|---|---|---|
| **Always-on floor** (12.4 mA × 100 % of the time) | **~42 %** | Board + peripheral current that never goes away, even in deep sleep |
| **Report burst** (above the floor, ~3.2 s) | **~58 %** | Waking, sampling, LoRa TX, **and a long RX "listen" window** |

Within the report burst, the zoom panel shows the cost is mostly the **~50 mA
CPU-awake / RX-listen plateau (~3 s)**, not the LoRa transmit itself (a brief
~114 mA burst, <1 s). TX power is already minimal (`pa_power: 2`), so transmit
power is *not* a useful lever — the awake time is.

## 1) The deep-sleep floor is ~12 mA, not microamps — biggest target

An ESP32‑S3 in deep sleep (even with the ULP running) should idle well under 1 mA.
We measured **~9 mA of DC floor** plus the magnetometer's ~3 mA sampling pulses.
The ULP/magnetometer path is already reasonable — it is **duty-cycled**: one 4 ms
measurement per 10 ms wake at 200 Hz BW (`ulp/meter_counter.c:16-53`), which is
the ~9↔16 mA ripple you see. So the ~9 mA **DC** floor is the anomaly, and the
prime suspects are board/peripheral overhead rather than the ESP32 core:

- **Heltec V3 board overhead** (most likely dominant): the power LED, the onboard
  USB‑UART bridge powered off the 3.3 V rail, and regulator quiescent. These are
  notorious on this dev board and are largely a **hardware** fix (remove/disable
  the LED, cut USB‑UART power, or move to a bare ESP32‑S3 + LoRa module for a
  production build).
- **SX1262 radio left in standby** during deep sleep — no explicit radio‑sleep is
  issued before `deep_sleep.enter` (`sensor.yaml:645`); standby is ~0.6–1.5 mA.
- **Vext stays on** in sleep (`sensor.yaml:35`, GPIO36) — required to keep the
  magnetometer alive, but it also powers the OLED module's rail; the panel is
  software-off but confirm the module's quiescent draw on Vext.

**Recommended next measurement (I can run it):** attribute the 9 mA by capturing
the floor with one change at a time — (a) force the SX1262 to sleep before
`deep_sleep.enter`, (b) depower the OLED module, (c) temporarily disconnect the
magnetometer. Each delta tells us which fix is worth the effort. Dropping the
floor from 12.4 mA to ~1 mA alone takes life from **3.8 → ~6 days**.

## 2) Report cadence is every 10 s — cheap firmware win

`sleep_duration: 10s` means ~8,640 LoRa reports/day. For a water meter, 60 s is
almost certainly fine. It's a one-line change and cuts the report-burst energy ~6×:
**3.8 → ~7.6 days** on its own.

## 3) Shorten the wake / RX-listen window

The ~3 s awake plateau is dominated by keeping the radio listening for the base's
reply after each report (`sensor.yaml:740`). Options: a shorter listen timeout,
listening only when a command is actually expected (e.g., only right after a
meter-reading request), or acking less often. This is the largest part of the
report burst, so halving the awake time is worth roughly as much as (2).

## What-if: average current → battery life (3 Ah @ 90 % usable)

| Scenario | Avg current | Life |
|---|---|---|
| **As measured today** | 29.6 mA | **3.8 days** |
| Floor → 0.5 mA (fix board overhead) | 18.3 mA | 6.1 days |
| Report every 60 s (keep 12 mA floor) | 14.7 mA | 7.6 days |
| **Both: 60 s reports + ~0.5 mA floor** | **3.5 mA** | **≈ 32 days** |

Neither lever alone gets you there; **together** they move the node from "days" to
"a month," and that's the point at which shortening the wake window and the report
payload starts to matter for pushing toward multi-month.

## Caveats

- Single 120 s run at a fixed 3.7 V (mid-discharge). Life scales inversely with
  average current; a fuller picture would sweep 4.2 / 3.7 / 3.3 V, but the current
  is nearly flat across a LiPo's plateau so 3.7 V is representative.
- Life uses a flat-average model (charge/day ÷ capacity). It ignores LiPo
  self-discharge and temperature, so treat it as an optimistic ceiling.
- The low (10 µA–800 µA) range was not used: the sleep floor (~12 mA) is far above
  it, so the high range captures the whole cycle without clipping.

## Files in this folder

| File | What |
|---|---|
| `data/fullcycle_high_3v7.csv` | Raw capture: `t_seconds,current_mA` (150 k samples) |
| `analyze.py` | Segments the trace, computes the breakdown + battery life → `results.json` |
| `results.json` | All computed metrics (machine-readable) |
| `gen_plot.py` | Builds `current_trace.svg` from the CSV |
| `current_trace.svg` / `.png` | The trace figure above |
| `REPORT.md` | This report |

Reproduce: `python3 analyze.py data/fullcycle_high_3v7.csv --rate 1251 --capacity-mah 3000`
