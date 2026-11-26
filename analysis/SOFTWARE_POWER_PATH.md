# Is there a software-only path to low sleep current?

**Short answer:** Yes — to **low single-digit mA, plausibly a few hundred µA average**,
with software only. **No** — not to the 24 µA idle-deep-sleep figure, because this
node must *sense continuously* to count the disc, and sensing has an irreducible
floor. The good news your research implies is real: the **board has no always-on
overhead to blame** — the 12 mA is the radio and the magnetometer, both of which
software controls.

---

## ✅ MEASURED (V1 flashed & captured 2026-11-26)

A one-line change — `id(lora).set_mode_sleep(true);` before `deep_sleep.enter`
(`sensor.yaml`) — was built, flashed, and captured on the BattLab the same way as
the baseline. Result:

| Build | Avg current | Deep-sleep floor | Life (3 Ah, 90 %) |
|---|---|---|---|
| V0 baseline | 29.6 mA | **12.4 mA** | 3.8 d |
| **V1 radio-sleep** | **22.7 mA** | **3.2 mA** | **5.0 d** |
| V1 + reports @ 60 s *(projected)* | 6.5 mA | 3.2 mA | **17.4 d** |
| V1 + 60 s + ½ listen window *(projected)* | 4.8 mA | 3.2 mA | **23 d** |

**Empirical attribution of the old 12.4 mA floor** (see `compare_v0_v1.png`):

- **Radio left in RX = 9.2 mA (74 % of the floor).** It was sitting in *continuous
  receive*, not merely standby — worse than estimated, and fixed outright.
- **Magnetometer + ULP = 3.2 mA.** The 0.34 mA minimum between magnetometer pulses
  is essentially true ESP32 deep sleep (radio asleep, ULP halted).

So **the magnetometer was never the majority — the radio was**, and V1 removed it.
The data below was the pre-measurement reasoning; it now reads as confirmed.

## Your framing is exactly right

The 24 µA vs 11 mA gap (≈460×) is "true deep sleep, nothing sensing" vs
"power-saving mode, radio still listening." Two independent lines of evidence say
our 12.4 mA floor is the latter, not hardware:

- **Schematic** (`schematic/heltec_v3.2_annotated.png`): on battery the only
  always-on rail is VBAT → U2 LDO (~55 µA) → VDD_3V3. The CP2102 USB-UART is
  powered solely from USB 5 V (off on battery), and there is **no hardwired power
  LED**. So the board's own floor is tens of µA — matching ropg's 24 µA and
  Heltec's 15 µA. The board is not the problem.
- **ropg/heltec_esp32_lora_v3** confirms the same silicon reaches ~24 µA (timer
  wake) once the radio is asleep and nothing else runs.

## What our 12.4 mA floor actually is (ranked, from the firmware)

| Consumer | Est. contribution | Evidence | Software-fixable? |
|---|---|---|---|
| **SX1262 radio not slept** | **~2–5 mA** | `sensor.yaml:643-647` enters deep sleep with **no radio sleep** — it's left in RX/standby after the listen window; `tcxo_voltage: 1_8V` keeps the DIO3-powered TCXO running | **Yes — easy** |
| **Magnetometer sampling** | ~1–3 mA | ULP triggers one 4 ms measurement per 10 ms (200 Hz BW) = ~40 % duty (`ulp/meter_counter.c:16-53`); this is the ~9↔16 mA ripple | Yes — rate |
| ESP32-S3 deep sleep + ULP | ~0.3–1 mA | ULP **already halts** between samples (`meter_counter.c:7-10`) — good, not busy-looping | Marginal |
| Vext LDO (U5) + OLED rail | small | Vext kept on for the magnetometer; OLED panel software-off | Only via (b) |

**Is the magnetometer the majority?** Most likely **no** — the un-slept radio is.
The magnetometer is ~40 % duty of a low-mA sensor; the radio in RX is a flat
~4–5 mA for the entire 10 s. But this is an estimate — the attribution test below
settles it with real numbers.

## The software path (no hardware changes)

1. **Sleep the SX1262 before `deep_sleep.enter`.** Biggest, cheapest win. The radio
   has nothing to do during sleep — the base only replies right after a report.
   Expect roughly **−3 to −5 mA**. (Implementation: ESPHome's `sx126x` may not
   expose a sleep action directly; likely a small lambda calling the component's
   sleep/standby-RC, or dropping to `STDBY_RC`. Needs a quick check of the ESPHome
   API — I can prototype it.)
2. **Adaptive sample rate.** 100 Hz is sized for peak flow, but a house meter is
   *idle almost all day*. Sample at ~1–5 Hz when still, ramp to 100 Hz on detected
   motion. During the (dominant) idle periods the magnetometer+ULP average collapses
   toward the halted-ULP floor (hundreds of µA). Totalizer risk is only a fraction
   of a second of flow onset before ramp-up — negligible.
3. **Longer report cadence** (60 s vs 10 s) — already in `REPORT.md`; compounds with
   the above because each avoided wake also avoids a radio-on window.

**Realistic target:** idle floor from 12.4 mA → **~0.3–1 mA**, i.e. the node spends
most of the day near the ESP32+ULP+radio-asleep floor plus a trickle of slow
sampling. Combined with 60 s reports, that moves battery life from **3.8 days to
several weeks–months** on the 3 Ah cell — software only.

## Why not 24 µA

24 µA is deep sleep with the radio asleep and **nothing sampling**. To count water
we must watch the disc often enough to catch its rotations, so there is always a
sensing duty-cycle floor. Adaptive sampling shrinks it toward the standby floor but
can't remove it. **True single-digit µA would require a hardware change** — a
wake-on-motion sensor (reed switch or a hall latch driving an RTC-GPIO interrupt)
replacing continuous phase-tracking with edge counting. That's a different
architecture, out of scope for "software only," but worth noting as the ceiling.

## Attribution test — let's get the real split (I'll run it)

Flash each variant; I capture the floor on the BattLab the same way (low-range where
it fits). Each delta names a consumer:

| Build | Change | Isolates |
|---|---|---|
| V0 | as-is (done) | 12.4 mA baseline |
| V1 | sleep the SX1262 before deep sleep | **radio** (V0 − V1) |
| V2 | V1 + ULP sample rate 10 Hz | **magnetometer duty** (V1 − V2) |
| V3 | V1 + magnetometer powered off/disconnected | ESP32+ULP+board floor |

If V1 alone drops us to ~7–8 mA, the radio was the majority and the fix is trivial.
If V2/V3 show the magnetometer dominating, adaptive sampling becomes the priority.
Either way we'll know the exact budget instead of estimating. Say the word and I'll
measure each build you flash.

---

# V2 validation — 2026-11-26 (serial-log method; BattLab failed mid-session)

**Instrument note:** partway through this session the BattLab-One's current
front-end stopped responding. Its MSP430 still answers firmware/calibration reads
(`p`=`0x03EA`/fw 1.002, `j`), but every command needing a **live INA233 read**
(`m`, and the `z`/`x` sample streams) returns nothing — `m` empty, `z` 0 bytes —
across bare-terminal power cycles and a forced MSP430 reboot. That's a hardware
fault in the INA233 sense chip / its internal I2C bus, not software. Newer vendor
PC releases (V1.2.2/V1.2.3 "fixes current capture") and firmware rev 1.03 exist but
can't revive a chip that won't ACK. **V2's absolute mA is therefore modeled, not
freshly measured** — but the model is anchored to the V1 BattLab capture and
validated to 0.3%.

## What the serial log proves (no BattLab needed)

Captured `data/v2_serial_log.txt` (3 full idle cycles over 105 s, USB-powered):

- **Adaptive reporting works.** Wake-to-wake period = **29.7 / 30.1 s** (woke
  18.63→48.33→78.38 s). The deep-sleep lambda overrides the static 10 s config and
  sleeps **~26.78 s** ("Sleeping for 26780000us") = 30 s − ~3.2 s awake. With no
  flow, `cycles` is constant (−10499.59) so `water_flowing()`=false → the idle
  (30 s) branch is selected exactly as designed.
- **Radio sleep is in the build** (`set_mode_sleep(true)` before `deep_sleep.enter`,
  sensor.yaml:650) — the V1 floor win (12.4→3.2 mA) carries into V2.
- **ULP survives sleep & is healthy:** `resume=1`, `samples=8990 errors=0
  rejected=1`, `cal_valid=1`, `rate≈97 Hz`.
- **Caveat confirmed:** ULP ran at **full 97 Hz**, *not* the ÷5 idle rate — adaptive
  *sampling* only gates once locked on a still **calibrated** disc, which can't
  happen on the bench (no meter magnet). Only adaptive *reporting* is bench-visible;
  the sampling-floor win must be validated on the deployed meter.

## Modeled battery life (anchored to measured V1)

Validated model `avg_mA(T) = floor + (Q_awake·3600 − floor·t_awake)/T`, with
measured **floor 3.214 mA**, **t_awake 3.22 s**, **Q_awake 0.05719 mAh/wake**.
Check: avg(10.03 s) = 22.71 mA vs **22.65 mA measured** ✓. Battery 3000 mAh × 0.9.

| Build / state | avg current | battery life |
|---|---|---|
| V0 radio ON, 10 s | 29.6 mA | **3.8 d** |
| V1 radio SLEEP, 10 s | 22.7 mA | **5.0 d** |
| V2 flowing (10 s) | 22.8 mA | 4.9 d |
| **V2 idle (30 s)** | **9.73 mA** | **11.6 d** |
| V2 realistic (≤1 h/day flow) | ~10.3 mA | **~11 d** |

**Net: V0 → V2 is 3.8 → ~11 days (≈3×), software only, bench-confirmed behavior.**

## Remaining headroom (the floor is now the target)

At 30 s idle, the 3.214 mA floor is ~66% of the average. It's the magnetometer +
ULP + RTC. If adaptive *sampling* (unverifiable on the bench) cuts it on the real
meter:

| idle floor | avg (30 s) | life |
|---|---|---|
| 3.21 mA (today) | 9.73 mA | 11.6 d |
| 2.0 mA | 8.65 mA | 13.0 d |
| 1.0 mA | 7.76 mA | 14.5 d |
| 0.5 mA | 7.31 mA | 15.4 d |

Next lever after confirming sampling on-meter: longer idle reporting (60–300 s) and
folding the dev-flag into the heartbeat reply, which push toward the weeks-range.
