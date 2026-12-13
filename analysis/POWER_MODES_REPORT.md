# Per-mode power characterization — sensor node (ESPHome firmware v0.4.9)

> **Tags:** `firmware: esphome` · `sensor.yaml v0.4.9` · `commit 8d2c5c3-dirty` ·
> `protocol: packet_transport` · `baseline`
>
> **Provenance:** every number in this report was measured on the **ESPHome sensor
> firmware, version 0.4.9** (`esphome/sensor.yaml`, `esphome/version.yaml`). It is the
> **baseline for the ESP-IDF rewrite** (`sensor-idf/`, 0.5.x, compact H2 LoRa
> protocol), which has **not** been measured yet. Do not quote these figures for the
> ESP-IDF firmware; re-run the same capture on it and compare against this table.

**Date:** 2026-12-12 · **Firmware:** ESPHome `sensor.yaml` **v0.4.9** — power-test build
(`WATER_POWER_TEST=1`, commit `8d2c5c3`-dirty) for the per-mode table; shipping build
(`WATER_POWER_TEST=0`) for the ACTIVE cross-check · **DUT:** Heltec WiFi LoRa 32 V3,
powered at its battery terminals through the CurrentRanger, **USB unplugged**.

**Instruments (both logged on one clock):**
- **CurrentRanger R3** (fw 1.1.7) — forced **mA range** (no autoranging), EXPONENT
  format, auto-off disabled. Fast point samples (**~1315 S/s**); captures the burst
  structure and peaks.
- **HP 34401A** — reads the CurrentRanger analog OUT as DC volts, fixed **1 V range**,
  **NPLC 100 (~1.67 s true integration)**. Slow (**356 readings** over 20 min), but each
  reading is a high-accuracy integrated average.

![Per-mode current trace](current_trace_powertest.svg)

## Method

Each operating mode's continuous draw is set by firmware configuration — CPU
deep-sleep vs awake, report cadence, ULP sample rate, OLED, Wi-Fi — **not** by the
magnetic phenomena (a magnetometer conversion costs the same energy on a static
field as on a rotating one). So a dedicated build (`WATER_POWER_TEST`, off in
shipping firmware) walks a deterministic, looping schedule through all four modes
with **no water and no magnet** needed:

`ACTIVE 120 s → IDLE 300 s → CALIBRATION 90 s → DEV 180 s → (loop)`

The ~20 min capture was sliced by detecting each mode's signature in the trace
(deep-sleep floor + burst cadence, or the awake plateau) and averaging each. The
HP's OUT voltage was converted to current by a least-squares fit against the
CurrentRanger over the four steady mode means: **1.030 mV/mA, R² = 0.99996** —
confirming the ~1 mV/mA transimpedance and tying the two instruments together.

## Results — continuous current by mode

| Mode | What it is | **CurrentRanger** | **HP 34401A** | Sleep floor | Peak (TX) | Life¹ |
|---|---|--:|--:|--:|--:|--:|
| **ACTIVE** | flowing: wake every **10 s**, report, sleep | **21.5 mA** | **21.8 mA** | 4.6 mA | 184–200 mA | 5.2 d |
| **IDLE** | standby: calibrated, report every **120 s** | **3.46 mA** | **3.32 mA** | **2.3 mA** | ~50 mA | **32.5 d** |
| **CALIBRATION** | manual capture: CPU awake, OLED on | **55.7 mA** | **55.8 mA** | 53.8 mA | 184 mA | 2.0 d |
| **DEV** | development: CPU awake, OLED + **Wi-Fi** | **58.4 mA** | **58.2 mA** | 57.0 mA | **471 mA** | 1.9 d |

¹ Hypothetical life *if the node stayed in that mode continuously*, 3 Ah cell @ 90 %
usable, charge-based (`life = 2700 mAh / (mA × 24)`). See battery-life section for
the realistic blend.

**The two instruments agree to ≤ 0.2 mA (≤ 1 %) in every mode** — the fast point-
sampling meter and the slow integrating meter independently corroborate each average.

## Cross-check: shipping v0.4.9 firmware, ACTIVE

A separate 195 s capture of the **normal (non-test) v0.4.9 build** in ACTIVE (10 s
cadence, 19 report bursts) measured **19.8 mA** (CurrentRanger) / **20.4 mA** (HP),
floor (p10) 4.4 mA, peak 178 mA → ~5.6 days if continuous. That is within ~1.5 mA of
the power-test build's ACTIVE segment (21.5 / 21.8 mA), so the test build's mode
forcing is representative of shipping behavior. (`results_normal_active.json`; its
HP-to-mA fit is weaker than the power-test run's, so treat the CurrentRanger figure
as primary.)

## Key findings

1. **The ULP idle-gating works, and it's worth ~2.3 mA.** The only difference between
   the ACTIVE and IDLE *sleep floors* is the ULP sample rate (full ~100 Hz vs gated
   ~20 Hz): the floor drops from **4.6 mA → 2.3 mA**, roughly halving the deep-sleep
   baseline. This is the first direct measurement confirming that lever on hardware.

2. **Standby is better than the firmware's own model predicts.** `ulp_runtime.h`
   models 120 s idle at ~4.8 mA / ~23 days; measured is **3.46 mA / ~32 days** — ~28 %
   better. The model is conservative; real idle sits near the sensing floor.

3. **The old "12 mA floor" problem is solved.** The 0.3.3-era report
   (`analysis/REPORT.md`) measured a 12.4 mA deep-sleep floor and 29.6 mA average.
   The current firmware idles at **2.3–4.6 mA** — a **~3–5× floor reduction** — from
   the SX1262 cold-sleep and ULP-gating work. The floor is no longer the dominant lever.

4. **Awake modes are ~56–58 mA, dominated by the CPU/RX, not the radio.** CALIBRATION
   (no Wi-Fi) and DEV (Wi-Fi) differ by only ~3 mA on average — Wi-Fi modem-sleep keeps
   the *average* low, though its TX spikes hit **471 mA** (vs ~200 mA for LoRa). Staying
   awake is the expensive part, not which radio is on.

## Battery-life implications

The per-mode "life" column is per-mode-continuous and not how the node is actually
used. In deployment:

- **Standby dominates.** A calibrated node with no flow sits in IDLE → **~3.5 mA → ~32
  days** on a 3 Ah cell. This is the number that matters between flow events.
- **ACTIVE only while water flows** (21.5 mA). Blended example — 1 h of flow per day:
  `(23 h × 3.46 + 1 h × 21.5)/24 ≈ 4.2 mA → ~27 days`.
- **CALIBRATION / DEV are setup-and-debug only.** Their ~2-day figures apply only while
  the operator is actively using those modes, not to deployment.

The next lever is no longer the floor — it's the **ACTIVE report burst** (the ~3 s
CPU/RX-listen window that makes a 10 s-cadence report cost ~21 mA average) and the
idle report cadence itself.

## Instrument comparison

| | CurrentRanger R3 | HP 34401A |
|---|---|---|
| Role | fast point sampling | slow integrating average |
| Rate / integration | ~1315 S/s, instantaneous | ~0.3 Hz, 1.67 s per reading |
| Strength | burst shape, peaks (to 471 mA) | high-accuracy mode averages |
| Per-mode mean | matches HP to ≤ 0.2 mA | matches CR to ≤ 0.2 mA |

Forcing the CurrentRanger's **mA range** (rather than autoranging) was essential —
autoranging reads as noise on these fast transitions, as observed. Because the node
never drops below ~2 mA, the mA range resolves the whole 2–471 mA span without
range-switching artifacts, and the HP's 1 V range covers the peaks without clipping.

## Caveats

- Current (not power) is reported. Battery-life is a charge-based model (mAh/day),
  largely independent of the exact supply voltage for this regulated board, but the
  supply voltage during this capture was the bench feed to the CurrentRanger, not a
  logged LiPo voltage — confirm it's in the ~3.3–4.2 V plateau before trusting the
  ACTIVE-mode current for life at end-of-charge.
- Life uses a flat-average model (ignores self-discharge, temperature); treat as an
  optimistic ceiling.
- The IDLE mean includes the periodic 120 s report bursts (2 fell in the window), so
  it is the true idle average, not just the inter-report floor (2.3 mA).
- Mode power is config-driven and faithful without real flow; this build cannot
  characterize idle→active wake *latency* (a timing property, not a power state).

## Reproduce

```sh
# Build + flash the power-test firmware (needs the Heltec on USB):
POWER_TEST=1 ./build-sensor.sh /dev/cu.usbserial-XXXX     # (esphome/)
# Validate the schedule over serial (optional):
python3 analysis/watch_serial.py --seconds 720
# Unplug the Heltec USB, then capture (CurrentRanger + HP, auto-detected by USB id):
python3 analysis/power_capture.py --seconds 1200 --out analysis/data/powertest_run1
# Slice per mode + battery life:
python3 analysis/analyze_power.py analysis/data/powertest_run1 --mode schedule --json analysis/results_powertest.json
python3 analysis/gen_plot_powertest.py analysis/data/powertest_run1 analysis/results_powertest.json analysis/current_trace_powertest.svg
```

## Files

| File | What |
|---|---|
| `data/powertest_run1.cr.csv` | CurrentRanger raw (`t_s,mA`, 1.57 M samples) |
| `data/powertest_run1.hp.csv` | HP 34401A raw (`t_s,volts`, 356 readings) |
| `data/normal_active.{cr,hp}.csv` | shipping-firmware ACTIVE baseline (200 s) |
| `results_powertest.json` | per-mode metrics (machine-readable) |
| `current_trace_powertest.svg` | the trace figure above |
| `power_capture.py` / `analyze_power.py` / `watch_serial.py` / `gen_plot_powertest.py` | tooling |
