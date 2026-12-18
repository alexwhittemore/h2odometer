# Heltec V3 battery-input trace • 16 December 2026

The running sensor identified itself as 0.5.0, built Dec 13 2026 14:58:35, app0. The base showed commit 0000000, so the exact source revision is unknown. The PPK2 sourced a nominal 3.8 V. Telemetry reported 3.611 V, so check terminal voltage with a meter before using the onboard ADC for battery estimates. Power values use the source setting.

[Trace](v3_ppk_trace.html) · [Capture utility](ppk_capture.py)

The retained local data in the ignored build/ppk directory are run.raw (little-endian PPK2 words), run.raw.json (instrument coefficients), run.raw.csv (1 ms mean and extrema) and states.txt (base events). The 150 s acquisition took 150.003 s and contained 15 million samples. The six-bit counter differed from the expected phase on 7,092 isolated samples and immediately recovered each time. No sustained phase change was observed. The instrument reported Calibrated=0. We used its returned coefficients and ppk2-api 0.9.2 range filtering without an independent accuracy check. Use averaged readings for budgeting.

## Learning with a responding base

The base reported disturbed calibration and paused counting. Seven complete intervals began at 10.083, 20.063, 30.049, 40.035, 50.009, 121.167 and 131.132 seconds. Each ends at the next wake. The fifth ends at 59.996 s and the last at 141.107 s. Cold boot and development transitions are excluded. Boundaries use 1 ms averages above 13 mA for wake and 110 mA for transmit. Labels are inferred from the waveform and firmware sequence. The post-transmit interval includes shutdown.

| Phase | Duration | Mean mA | Charge mC |
|---|---:|---:|---:|
| Wake through radio preparation | 479 ms | 52.72 | 25.27 |
| LoRa transmit | 56 ms | 142.07 | 8.00 |
| Post-transmit | 55 ms | 60.56 | 3.31 |
| Sleep with sampling | 9.389 s | 3.23 | 30.31 |
| Full cycle | 9.979 s | 6.70 | 66.88 |

At 3.8 V this is 25.47 mW, 160.86 mAh/day or 0.611 Wh/day if learning persists. The 2–9 s window contained 673 pulses, about 96 Hz. The 76–116 s Wi-Fi window averaged 52.86 mA including reports. Development was requested at 55.2 s and cancelled at 115.2 s. The base confirmed return to learning.

## Projection limits

Each ordinary wake adds about 34.67 mC above continued sampling. At one report per 120 seconds that would add 0.289 mA to the actual idle sampling current, assuming equal wake cost. That baseline remains unknown. Dividing the entire sampling current by five would also divide fixed board consumption and the cost of skipped ULP wakes.

For a daily budget, multiply hours in each state by its mean mA and add the results. Divide usable battery mAh by daily mAh for ideal days. Measure calibrated stillness, real motion and missed replies separately before forecasting deployment. Use a controlled moving magnetic field or the installed meter to acquire a valid lock. Confirm idle telemetry and record at least three full 120 s intervals. The learning trace alone cannot establish these values.

## Dedicated power sequence • same V3, 16 December 2026

[Interactive trace and daily budget](v3_power_budget.html) · [Per-cycle data](v3_ppk_cycles.json) · [Reproduction procedure](PPK_BENCH.md)

The subsequent OTA test ran 0.5.0-ppk in app1. Its status page confirmed the Dec 16 21:21:44 build. After automatic rollback the original Dec 13 14:58:35 build was verified in app0. Development was turned off and the PPK2 source switched off. No V4 measurements are included.

| Test condition | Mean current | Mean power at 3.8 V | Sleep with sampling | Wake duration |
|---|---:|---:|---:|---:|
| Gated, 119.65 s reports | 1.008 mA | 3.83 mW | 0.722 mA | 579 ms |
| Full rate, 9.98 s reports | 6.637 mA | 25.22 mW | 3.236 mA | 578 ms |
| Full rate, no replies | 15.326 mA | 58.24 mW | 3.254 mA | 2,040 ms |
| Wi-Fi and OLED connected | 52.518 mA | 199.57 mW | — | continuous |

Each periodic result integrates three consecutive cycles, excluding startup. The development mean spans 464.799–494.799 s, after association and before shutdown. The overview starts at 33.947 s in the capture. Full-rate and gated sampling were forced on a stationary bench with the existing ULP. This omits real flow transitions, calibration lock, ULP wake-on-flow events and periodic flash checkpoints. Idle cycle means spanned 1.004–1.016 mA. The forced sync-word mismatch added 86.74 mC per short cycle, including displaced sleep. The calculator assumes the same incremental charge per idle miss, rounded to one twelfth the report frequency. The 3,000 mAh capacity and one full-rate hour are illustrative. Real battery performance depends on voltage, temperature, cutoff and usage.

The local build/ppk/pass.raw capture contains 54 million samples in 540.002 s. The counter differed from its expected phase on 12,722 isolated words with no sustained shift. Same instrument calibration caveat as above. To reproduce the cycle table from the 1 ms export, run the following from the project root.

```sh
python analysis/ppk_cycles.py build/ppk/pass.raw.csv full=34:3 missed=64:3 idle=94:3
```
