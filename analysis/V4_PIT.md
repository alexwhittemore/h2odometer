# V4 0.6.2 pit firmware · December 17, 2026

**Budget 196–245 days on a 3 Ah cell for one hour at full rate each day.** This release measures both standby and forced 100 Hz operation on the fast-wake build. The full-rate measurement replaces the estimate from the [bootloader experiment](V4_WAKE.md). The range allows 80–100% usable capacity. Bench current is measured. Battery lifetime and metering accuracy still need field validation.

[Interactive traces and calculator](v4_pit.html) · [Integrated cycles](v4_pit_cycles.json) · [Reproduce the analysis](v4_pit.py) · [Commissioning](../README.md#heltec-v4--lis2mdl-experimental-counter)

## Operating modes

| State | Between reports | Including reports |
|---|---:|---:|
| 20 Hz LIS2MDL monitoring | 209 µA | 0.376 mA |
| 100 Hz XYZ acquisition | 1.585 mA | 3.604 mA |
| Development with Wi-Fi and OLED | — | 61.9 mA |

The main CPU sleeps between reports. After about two seconds of stable readings, the LIS2MDL switches to 20 Hz monitoring against a fixed reference. The next check-in arms GPIO3 for a latched field interrupt and stops the ULP timer. Scheduled standby reports now leave that timer stopped. A threshold crossing or development request restarts acquisition. An interrupt arriving during a scheduled report stays latched until sleep entry.

A settled check-in took about 166 ms and used 19.72 mC. Transmission used 14.36 mC of that total, or 73%. Peak 1 ms mean across the settled reports was 268 mA. Radio timings and reporting cadence are unchanged. The [0.6.0 measurements](V4_SLEEP.md) were 0.498 mA idle and 5.003 mA active. Both builds had the green LED disconnected. The improvement includes WARN logging and the fast-wake bootloader introduced in 0.6.1.

## Battery budget at 3.8 V

| Full-rate hours/day | Average mA | Average mW | mAh/day | Days on 2,400–3,000 mAh |
|---|---:|---:|---:|---:|
| 0 | 0.376 | 1.43 | 9.03 | 266–332 |
| 0.25 | 0.410 | 1.56 | 9.84 | 244–305 |
| 1 | 0.511 | 1.94 | 12.26 | 196–245 |
| 2 | 0.645 | 2.45 | 15.49 | 155–194 |
| 4 | 0.914 | 3.47 | 21.94 | 109–137 |
| 24 | 3.604 | 13.70 | 86.50 | 28–35 |

Allow for time spent settling after each draw. Frequent starts, missed LoRa replies, NVS writes, development sessions, cold and cell aging can reduce lifetime. The node reported about 3.63 V at a nominal 3.8 V. Verify the ADC against a meter before relying on it as a fuel gauge.

## Verification

- The PPK2 supplied 3.8 V at the battery connector. The capture used 100 ksample/s, averaged into 1 ms bins. The PPK2 calibration flag was zero, so absolute accuracy is unverified.
- The temporary 0.6.2-ppk image held full rate through report 4. Three complete cycles ran from 73.767–103.023 s. The counter advanced by 2,966 samples, approximately 101.4 Hz. The node was stationary. There was no mechanical rotation or real-flow calibration.
- After report 6 the test shifted the X reference. The second wake began at 122.410 s, about 14 ms after sleep entry. The wake count advanced once, 200 more samples arrived, then acquisition stopped. This exercises the interrupt circuit. The delay depends on sensor phase and does not establish how much motion can be missed at flow onset.
- The test image rolled back automatically after report 9. The authenticated V4 page identified normal 0.6.2 in ota_1. Remote start and stop worked. The base showed no manual V4 total, while the V3 remained the production source. No sensor reading was entered.
- Normal standby was measured over three settled intervals from 296.637–650.393 s, each including one complete report. The first long sleep after development drew about 133 µA between reports and was excluded, consistent with the earlier post-reboot transient. Development was measured over two TX-to-TX intervals from 39.686 to 59.685 s.
- A separate 18 s power cycle with no development request confirmed sampling followed by low power, Wi-Fi off, zero gaps and zero bus errors. The base received 16.6 °C from the LIS2MDL and 16.1 °C from the ESP32. The node remained in Learning with no manual baseline.
- Production app SHA-256 is `1d4608e25881017eb40e2a8b48cfe475d15236102750a2f9ed79f8e997fbdb62`. It targets the installed bootloader that skips image validation only on deep-sleep wakes. Power-on, reset and OTA still validate. The temporary bootloader updater is absent. Build the normal app with `H2O_SENSOR=lis2mdl` and `POWER_TEST=0`.
