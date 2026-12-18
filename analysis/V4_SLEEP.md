# V4 battery life with the LIS2MDL interrupt enabled

[Follow-up wake timing tests](V4_WAKE.md) compare startup logging, image size and radio initialization.

**With one hour per day at full rate, budget 146–182 days on a 3 Ah LiPo.** The range assumes 80–100% usable charge. The Heltec V4 had its green LED resistor removed. The main CPU slept between reports, and the OLED and Wi-Fi were off. These are bench projections. Meter accuracy, false wakes and actual pit radio reliability still need field testing.

[Interactive traces and calculator](v4_sleep.html) · [Per-cycle data](v4_sleep_cycles.json) · [Prior V4](V4_PPK.md) · [V3](MMC5983MA_POWER.md) · [Commissioning](../README.md#heltec-v4--lis2mdl-experimental-counter)

## Comparison at the battery input

| Hardware and build | Idle with reports | Full rate with reports | Days at 1 h/day, 2,400–3,000 mAh |
|---|---:|---:|---:|
| V3 · MMC5983MA | 1.008 mA | 6.637 mA | 80–101 |
| V4 · 0.5.2, LED connected | 0.649 mA | 50.668 mA | 37–46 |
| V4 · 0.6.0, LED disconnected | 0.498 mA | 5.003 mA | 146–182 |

These rows compare equal time in each state. Older V4 firmware kept the screen and processor awake for at least 15 seconds after motion. Include that time in the old budget. The new node waits about two seconds of stillness before arming and can take up to another report interval to reach its lowest current.

| Full-rate h/day | Mean mA | Mean mW at 3.8 V | mAh/day | Days at 80% | Days at 100% |
|---:|---:|---:|---:|---:|---:|
| 0 | 0.498 | 1.89 | 12.0 | 201 | 251 |
| 0.25 | 0.545 | 2.07 | 13.1 | 183 | 229 |
| 1 | 0.686 | 2.61 | 16.5 | 146 | 182 |
| 2 | 0.874 | 3.32 | 21.0 | 114 | 143 |
| 4 | 1.249 | 4.75 | 30.0 | 80 | 100 |
| 24 | 5.003 | 19.01 | 120.1 | 20 | 25 |

For `h` hours at full rate, daily consumption in mAh is approximately `(24 − h) × 0.498 + h × 5.003`. Divide usable mAh by that result. A series of very short draws can cost more because each wake can add an immediate transmission. Allow extra charge for development sessions, missed replies, battery aging, cold and cutoff voltage.

## What the current trace shows

* **Standby.** The LIS2MDL monitors all axes at 20 Hz. The median of the 1 ms means in the final sleep was 158 µA. Recurring sensor pulses bring the mean between reports to 209 µA. The first post-reboot sleep was lower at 133 µA over 425–535 s. It was excluded from the settled estimate.
* **Active acquisition.** The ULP checks data-ready every 3.5 ms and processes each new XYZ sample at about 100 Hz. The main cores sleep. Consumption between reports was 1.575 mA. Three complete intervals accumulated 3,049 samples in 30.14 seconds. This was forced full-rate operation on a stationary bench. A rotating field can change computation, flash writes and airtime.
* **Development.** With Wi-Fi and OLED enabled, two consecutive report intervals averaged 63.1 mA. A 30-minute session at that rate uses 31.6 mAh. This 268–288 s window included diagnostic access before the final CSV timestamp adjustment. It excludes association and the firmware upload.
* **Transition.** While the sensor is armed but the ULP timer is still running, the mean was 0.366 mA over 395–401 s. At the next check-in, the node disables that timer and arms EXT1. The test image shifted the X reference at report 6. The trace shows a second wake after about 14 ms of sleep, and the log shows one magnetic wake and 200 new samples before returning to quiet. This validates the interrupt path. The 14 ms depends on the sensor clock and test phase. It does not measure field-to-first-sample latency.
* **Reporting.** An idle report occupied 449 ms and used 34.0 mC. Transmission accounted for 54 ms and 14.3 mC. The rest includes boot, ADC, sensor temperature, radio initialization, receive and shutdown. Maximum 1 ms mean was 268 mA in the three settled reports. Size the supply for bursts.

## Green LED modification

With firmware held at 0.5.2, two quiet 20-second windows at the same 3.8 V setting gave these results.

| 10 kΩ LED resistor | Median of 1 ms means | Mean including sensor pulses |
|---|---:|---:|
| Installed | 343 µA | 394 µA |
| Removed | 236 µA | 286 µA |

The observed difference is **108 µA**, about 0.41 mW or 2.58 mAh/day if continuous. It implies roughly 1.08 V across 10 kΩ for a direct current path. The LED part number and rail are unknown. This is a battery-input comparison across sessions. The new profile already includes the saving.

## Where to focus next

1. Report wakes account for 58% of standby charge and 70% at full rate. Reduce the roughly 365 ms before transmit, then consider less frequent reports. At the same sleep current and charge per wake, a four-minute standby interval would average about 0.350 mA. Remote commands would take longer.
2. Compare V4 against the mechanical register and V3 across slow drips, short draws and rapid starts. The 4.8 µT threshold, filter settling and CPU startup can hide motion. Keep V4 diagnostic until that error is known. Lower thresholds increased bench wakes in development.
3. Check the voltage divider with a meter before treating V4 voltage as state of charge. The V4 reported about 3.63 V at the PPK2's 3.8 V setting. The estimates use measured current and nominal capacity.

## Measurement record

December 16, 2026. Nordic PPK2 in source mode, 3.8 V at the battery input, no USB or cell on the node, 915 MHz antenna attached. Base 0.5.0 responded over LoRa. V3 supplied production readings throughout the final run. Both temperature fields were present. The PPK2 returned Calibrated = 0, so absolute accuracy is unverified.

The capture used 100,000 samples/s. Integrate 1 ms means from one sleep entry to the next, with one complete report per period. The active segment was 341.348–371.485 s on 0.6.0-ppk and the settled idle segment was 541.528–893.295 s on normal 0.6.0 after automatic rollback. LED comparison windows were 395–415 s in the original trace and 40–60 s in the modified trace. [Analysis source](v4_sleep.py) uses local PPK2 CSVs and the [bench procedure](PPK_BENCH.md). The interactive chart embeds the trace excerpts for offline use.
