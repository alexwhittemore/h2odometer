# Battery life of the Heltec V3 with an MMC5983MA

**Plan on about 80–101 days from a 3 Ah LiPo** if the node spends one hour per day sampling at full rate, spends the remaining 23 hours idle, receives every base reply and keeps Wi-Fi off. The lower figure assumes 2,400 mAh usable and the upper figure assumes all 3,000 mAh. These are two capacity scenarios, not a measured range of battery life.

The estimate covers the **whole sensor node** at its battery connector, including the Heltec board, magnetometer and LoRa radio. It applies to the V3 ESP-IDF 0.5.0 power-test build. Other boards and firmware can have different sleep currents and radio timings.

## Choose a usage pattern

Count time spent learning or relearning the magnetic field as full-rate time, even if no water is flowing. Remaining hours use idle sampling. All rows include radio reports and successful replies.

| Full-rate time per day | Mean current | Daily charge | Days at 3,000 mAh usable | Days at 2,400 mAh usable |
|---|---:|---:|---:|---:|
| None, always idle | 1.008 mA | 24.2 mAh | 124 | 99 |
| 30 minutes | 1.125 mA | 27.0 mAh | 111 | 89 |
| **1 hour** | **1.243 mA** | **29.8 mAh** | **101** | **80** |
| 2 hours | 1.477 mA | 35.5 mAh | 85 | 68 |
| 4 hours | 1.946 mA | 46.7 mAh | 64 | 51 |
| 24 hours, including continuous learning | 6.637 mA | 159.3 mAh | 19 | 15 |

[Open the interactive trace and battery calculator](v3_power_budget.html) to change the hours, usable capacity, missed replies and Wi-Fi minutes. Download the HTML and open it locally if your repository viewer only shows source.

For a quick estimate with reliable replies and Wi-Fi off, multiply idle hours by 1.008 mA and full-rate hours by 6.637 mA. Add the two results to get mAh/day. Divide usable mAh by that daily charge to get days. For example, 23 × 1.008 + 1 × 6.637 gives about 29.8 mAh/day, or 4.72 mW average at 3.8 V.

## Where the charge goes

| State | What the node does | Measured current |
|---|---|---:|
| Idle between reports | About 20 magnetometer samples/s with the main CPU asleep | 0.722 mA |
| Idle including reports | One report about every 120 s | 1.008 mA |
| Full rate between reports | About 96 samples/s with the main CPU asleep | 3.236 mA |
| Full rate including reports | One report about every 10 s | 6.637 mA |
| Full rate with every reply missed | Radio waits for the 1.5 s timeout | 15.326 mA |
| Development | Connected Wi-Fi, OLED and periodic reports | 52.52 mA |

**Why a microamp reading does not predict months of runtime.** In 297 gaps between idle conversions, the median current within a gap was about 13.5 µA. The quietest 1 ms averaged about 1 µA in a typical gap, close to the instrument floor. Short ULP wakes roughly every 10 ms brought the typical gap average to about 61 µA. A roughly 8.4 mA pulse lasting about 4 ms every 50 ms brought the average to 722 µA before reports. Only the complete cycle captures all of these costs.

## How to extend runtime

**For an installed node**

1. **Check that it returns to idle.** Look for two-minute reports after the meter settles. Persistent ten-second reports during stillness warrant checking the base's sensor mode, mounting and magnetic calibration. Each extra hour at full rate costs about 5.63 mAh/day.
2. **Turn off development mode promptly.** Ten minutes each day in place of idle costs about 8.6 mAh/day. In the one-hour example, projected life falls from 101 to 78 days at full capacity.
3. **Keep the base reachable.** A missed reply extended a wake from 0.58 to 2.04 seconds and added about 0.024 mAh per short cycle. At 10% missed replies the one-hour example falls to about 93 days. That projection assumes the same extra charge per missed idle report. Only full-rate misses were measured directly.

**For firmware and hardware work**

- **Start with idle sampling.** It accounts for about 72% of idle current. In the one-hour example, idle sampling alone consumes 16.6 of 29.8 mAh/day. Test shorter conversion time, fewer ULP wakes or interrupt-driven sensing. Verify that slow starts and brief flows still register. Eliminating only the small intermediate wakes leaves the larger conversion pulses.
- **Reduce startup time before transmission.** A successful full-rate wake used 35.82 mC. About 25.24 mC preceded transmission, 8.02 mC went to the transmit interval and 2.56 mC followed it. Profile initialization and battery settling before reducing radio power, which can increase missed replies.
- **Measure the cost of slower reporting.** Doubling the idle report interval from 120 to 240 seconds would save about 0.143 mA while idle if wake charge stays constant. This would also double the maximum scheduled wait for commands. Validate wake-on-flow behavior and base freshness limits first.

## Measurement limits and evidence

A Nordic PPK2 powered the battery input at a nominal 3.8 V on 16 December 2026. The 100 kHz trace covers 540 seconds. Each periodic average integrates three complete wake-to-wake cycles. The connected development window spans 30 seconds and excludes joining Wi-Fi. The test forced the sampling cadence on a stationary bench and used a different LoRa sync word to induce missed replies. Actual flow transitions, periodic flash writes and a full LiPo discharge were outside the test.

The 80% usable-capacity example is a planning allowance. Temperature, cell age, regulator dropout, protection cutoff and voltage sag under radio load determine usable capacity. The PPK2 reported a zero calibration flag and its absolute accuracy was not independently checked. Confirm the estimate with an installed-node duty log and a full discharge test before setting maintenance intervals.

[Detailed bench notes](V3_PPK.md) · [Cycle measurements](v3_ppk_cycles.json) · [Repeat the test](PPK_BENCH.md)
