# Heltec V4 and LIS2MDL power profile (historical 0.5.2)

See [V4 0.6.0](V4_SLEEP.md) for the interrupt-driven design and LED removal.

**At one active hour per day, expect roughly 37–46 days on a 3 Ah LiPo.** With no activity, the corresponding estimate is 154–193 days. The lower number assumes 2,400 usable mAh and the upper number assumes 3,000. Both assume successful replies, Wi-Fi off and no significant false wakes. The V4 is an experimental magnetic counter. These measurements do not validate water counting.

[Interactive current traces and battery comparison](v4_power_budget.html) · [Cycle measurements](v4_ppk_cycles.json) · [V3 results](MMC5983MA_POWER.md) · [Bench procedure](PPK_BENCH.md)

## What determines lifetime

The LIS2MDL watches for motion while the ESP32 sleeps. Once awake, this firmware runs the main processor, reads XYZ at about 100 Hz, updates the OLED and reports over LoRa. It waits for 15 seconds of stillness before establishing a new baseline. Include this tail and rearming time in the active budget. For example, 40 separate events with no overlap add at least 10 minutes of waiting each day. The test did not measure real household flow or the number of magnetic wakes.

| Daily active time | V4 days at 3,000 mAh | V3 days at 3,000 mAh |
|---|---:|---:|
| None | 193 | 124 |
| 5 minutes | 152 | 122 |
| 10 minutes | 126 | 119 |
| 15 minutes | 107 | 117 |
| 30 minutes | 74 | 111 |
| 60 minutes | 46 | 101 |
| 120 minutes | 26 | 85 |

At equal active times the crossover is about **11.7 minutes per day**. V3 keeps counting on the ULP in deep sleep, so its active time costs much less. The comparison uses the earlier V3 0.5.0 bench results, before temperature reporting. The two nodes may spend different amounts of time active in the same installation.

For V4, multiply idle hours by 0.649, active hours by 50.67 and Wi-Fi development hours by 72.07. The three durations should total 24 hours. Divide usable mAh by the resulting mAh/day. This approximation excludes extra startup and transition costs. Voltage, cell condition, cold weather, radio peaks and cutoff affect usable capacity.

## Measured at the battery input

| Operating condition | Mean current | Mean power at 3.8 V |
|---|---:|---:|
| ESP32 asleep, LIS2MDL at 20 Hz, excluding reports | 0.394 mA | 1.50 mW |
| Idle including successful reports | 0.649 mA | 2.47 mW |
| Active with OLED and normal reports | 50.67 mA | 192.5 mW |
| Wi-Fi development with OLED and reports | 72.07 mA | 273.9 mW |

Between conversions the median 1 ms reading was 343 µA. The V4 saves energy by avoiding the larger V3 conversion pulses. Each successful idle wake lasted 429 ms and used 29.98 mC, including about 39 ms transmitting with a peak 1 ms average of 269 mA. A forced timeout lasted 854 ms and used 59.17 mC. The base still heard the outgoing test packets. The node waited through its 450 ms receive window.

## What to improve first

1. **Reduce awake time.** Each additional active minute costs about 0.834 mAh over idle. Test a shorter stillness delay and verify that pauses in flow do not lose counts. Log real wake counts and awake seconds before sizing the battery.
2. **Separate display and CPU costs.** Run a headless active test with identical sampling. Then test sleep between data-ready events. The current result includes both the processor and OLED, so it cannot establish the display's share.
3. **Investigate idle draw.** The 343 µA floor warrants isolating the board, regulator, radio front end and sensor. Reports add about 255 µA on average. Doubling the report interval could save about 127 µA at the cost of longer command latency.
4. **Check sampling continuity.** The base recorded three gaps during the restored build's initial awake session. Verify motion tracking across radio exchanges and sleep transitions before using the counter for consumption totals.

## Evidence and reproduction

On 16 December 2026 the PPK2 supplied a nominal 3.8 V with no battery or sensor USB. The 747 s record contains 74.7 million samples at 100 kHz. The instrument reported Calibrated=0. The decoder used device coefficients without an independent accuracy check. The six-bit counter showed 9,316 isolated deviations, no lasting phase shift and no invalid range codes. Wall time was 747.001 s.

The first part of the capture includes OTA work and radio troubleshooting. V4 0.5.1 completed TX without a base reply. After correcting front-end switching, the normal 0.5.2 build completed four of four exchanges before the temporary bench run. The test image measured connected Wi-Fi over two report intervals (213.044–234.283 s), active sampling over four (256.613–298.694 s), then three timer wakes with a changed sync word. The test used short timer sleeps solely to measure missed-reply wake charge. The normal 0.5.2 image returned in ota_0 and the base acknowledged the Wi-Fi stop request.

Three consecutive normal sleep-entry to sleep-entry intervals lasted 117.070, 115.129 and 119.037 seconds. They averaged 0.6484, 0.6533 and 0.6445 mA. The combined average uses total charge divided by elapsed time. The ESPHome native API received both temperatures at every idle check-in. The final readings were 18.75 °C from the LIS2MDL and 20.1 °C from the ESP32 die.

Run `python analysis/v4_profile.py` from the project root with NumPy and the local capture in `build/ppk/v4/live.raw.csv`. The script uses the specific time windows of this run. The raw stream and CSV are kept locally under the ignored build directory.
