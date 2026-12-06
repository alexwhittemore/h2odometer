# Changelog

Changes to the H2ODometer sensor and base firmware. Both devices share one version number (`esphome/version.yaml`); update both whenever a version changes the radio link.

Entries before 0.4.9 were written afterwards from commit messages and development notes. 0.4.0 and 0.4.1 were never released separately; they are part of 0.4.2.

## 0.4.9 (2026-12-06): radio link moved to SF8 / 500 kHz

**Changed**
- The LoRa link uses spreading factor 8 at 500 kHz bandwidth, instead of SF7 at 125 kHz. Both devices must run 0.4.9 or later to hear each other.
  - **Airtime:** a ~204-byte report takes about 145 ms instead of about 320 ms, so each 10 s report and each base reply cost less than half the energy and spend less time where they can collide.
  - **FCC:** at 500 kHz the signal counts as digital modulation under Part 15.247, which allows up to 30 dBm on a fixed channel. At 125 kHz the 17 dBm link was far over the Part 15.249 limit for a single narrow channel. This is our reading of the rules, not legal advice.
  - **Margin:** SF8 decodes down to about −10 dB SNR. The wider bandwidth lets in more noise, so the measured SNR drops by roughly the expected 6 dB. Field results are below.
- Semtech errata fixes for 500 kHz, which ESPHome's drivers don't apply:
  - **Sensor (SX1262):** clears bit 2 of register 0x0889 before transmitting (datasheet section 15.1). Otherwise the base sees degraded modulation. See `sx1262_bw500.h`.
  - **Base (SX1276):** sets registers 0x36 = 0x02 and 0x3A = 0x64 (errata note section 2.1). This restores receiver sensitivity at 500 kHz. See `sx1276_bw500.h`.
  - Each device logs the register values it reads back: the base 20 s after boot, the sensor once a minute in development mode.

**Field results (installed meter, 17 dBm both ways)**

Measured at the base on 2026-12-06. The SF7 figures are the 12 hours before the switch, and include other devices' packets.

| Measure | SF7 / 125 kHz (0.4.8) | SF8 / 500 kHz (0.4.9) |
|---|---|---|
| Airtime, 204-byte report | about 320 ms | about 145 ms |
| SNR, typical | +9.0 dB (median) | +2.5 dB (median) |
| SNR, worst seen | +3.25 dB (5th percentile) | −0.8 dB |
| Demodulation limit | −7.5 dB | −10 dB |
| Margin, typical | about 16.5 dB | about 12.5 dB |
| Margin, worst | about 10.75 dB | about 9 dB |
| RSSI, median | −106 dBm | −108 dBm |

- **Flow test** (valve open about 4.5 minutes): 24 consecutive 10 s reports arrived, 10:27:03 to 10:30:53, with SNR +2.0 to +3.0 dB.
  - Two 10 s reports never reached the base: the second report after wake-on-flow (10:26:53), and the zero-flow report after the valve closed (10:31:13).
  - Both came at a change of reporting mode. Every report carries the cumulative count, so no water went uncounted. Not yet known whether this is radio loss or sensor timing; a longer soak should show whether it repeats.
- **Idle:** all 5 scheduled 2-minute reports arrived in the following 15 minutes, plus all 6 reports from two short flow events. SNR −0.8 to +2.5 dB.
- **Development mode** requests and replies work over the new link: the sensor joined Wi-Fi on request and left when the switch went off.
- The SNR drop is about what the 4× wider bandwidth predicts (6 dB more noise). SF8 gets back 2.5 dB, for a net loss of about 4 dB of typical margin. That leaves about 9–12 dB at 17 dBm.

## 0.4.8 (2026-12-05): clearer mode reporting, phase-tracker bridging

**Added**
- **Sensor Mode** is a text entity with fixed labels, for example "Low-power sensing (reports every 2 minutes)" or "Development mode: on Wi-Fi". The sensor still sends a small code; the base turns it into the label.
- **Sensor IP Address** (diagnostic) shows the sensor's address while it is on Wi-Fi in development mode, and 0.0.0.0 otherwise.

**Changed**
- When flow stops, the sensor sends one more 10 s report with zero flow and the final total before it goes back to 2-minute reports. Before, the last nonzero flow rate stayed on screen for up to 2 minutes.
- The sensor sends one 10 s report right after development mode ends, so the mode and IP entities update within about 20 s.
- **Phase-tracker bridging:** a few rejected magnetometer samples no longer lose the disc position.
  - The tracker keeps the last accepted angle through short gaps and integrates the full rotation from the next good sample.
  - How long a gap it bridges depends on how fast the disc was turning: about 0.12 s when slow, one sample when fast.
  - Longer gaps reset the phase as before.
  - Very slow flow through a weak part of the field now counts exactly.

## 0.4.7 (2026-12-05): stronger link, single-packet reports

**Changed**
- Both radios transmit at 17 dBm instead of 2 dBm. At 2 dBm the meter-pit link sat a few dB above the base's sensitivity, and whole reports were lost for minutes at a time.
- Every value is sent under a 2-letter id, so a full report fits in one packet of about 204 bytes. A report now arrives all or nothing, instead of as two packets that could leave half of the base's values stale.
- Development-mode requests are numbered. The sensor serves each number once, and it comes back on Wi-Fi after a firmware update if the switch is still on.
- The sensor reports its mode and its development-mode IP address over LoRa.
- Flow below 0.1 disc cycle per report reads as zero. The total still counts every cycle.

**Added**
- **Sensor Signal Strength** and **Sensor Signal To Noise** on the base, from the last packet heard.

## 2026-12-05: project renamed H2ODometer

- New project name in the docs and ESPHome project names (`h2odometer.base`, `h2odometer.sensor`). Hostnames and Home Assistant entities are unchanged.
- Logo added in `assets/`.

## 0.4.6 (2026-12-05): base transmits only in reply to the sensor

**Fixed**
- The base published its reading-request values every 3 s, and each publish transmits right away. The radio can't receive while it transmits, so two of every three 10 s reports were partly lost, and idle reports could be lost for 20–30 minutes at a time. The base now transmits only in reply to the sensor's heartbeat and when Apply is pressed. Bench result: 20 of 20 reports received (was 1 in 3).
- A reading request's whole and thousandths parts are updated before its id, so the id never goes out with a stale reading.

**Changed**
- Reading requests stay open for 5 minutes instead of 2, and an expired one reads "Not confirmed".

## 0.4.5 (2026-11-26): back to SF7

**Changed**
- Spreading factor back to 7 and the listen window back to 2 s. The "Disconnected" readings blamed on the link in 0.4.4 turned out to be the base's link timeout. SF9 tripled airtime and cut the base's replies that got through to about 25%.
- The 300 s link-fresh window from 0.4.4 stays.

## 0.4.4 (2026-11-26): SF9 and a wider link window

**Changed**
- Spreading factor raised from 7 to 9 on both devices for about 5 dB more margin. Reverted in 0.4.5.
- **Sensor Link Fresh** waits 300 s instead of 45 s, longer than the 120 s idle report period.

## 0.4.3 (2026-11-26): stay responsive until locked and idle

**Fixed**
- The 120 s idle period also applied while the sensor was uncalibrated or relearning the field, which stalled calibration after a reinstall. The sensor now uses it only when it is calibrated, locked and idle, and stays on 10 s reports otherwise.

## 0.4.2 (2026-11-26): low-power sleep and wake-on-flow

**Added**
- **Adaptive reporting:** every 10 s while water flows, every 120 s when idle.
- **Wake-on-flow:** the ULP wakes the main CPU as soon as new flow starts, so the long idle period adds no delay to flow reports.
- **Adaptive ULP sampling:** full rate while the disc turns, one fifth when it is still.
- **Automatic magnetic recalibration** (`ulp/auto_cal.h`).
- BattLab power-measurement tooling and a power analysis.

**Changed**
- The SX1262 sleeps before deep sleep, removing a ~9 mA receive floor. Standby current fell about 3×, from roughly 4 to about 23 days on a 3 Ah cell (bench model).

## 0.3.3 (2026-11-25)

**Fixed**
- The firmware version showed as unknown on most wakes. It is now sent with every report.

## 0.3.2 (2026-11-25)

**Fixed**
- The sensor lost its volume calibration on every wake from deep sleep. A default constructor was re-running on the RTC copy at each boot. The calibration is now stored as raw bytes, with a compile-time check that RTC structs are trivially constructible.

**Changed**
- A single **Apply Mechanical Meter Reading** button. A reading that doesn't fit the baseline now sets the total and restarts the baseline, keeping the volume per cycle.

## 0.3.1 (2026-11-25)

**Changed**
- In development mode the sensor tries home Wi-Fi for 10 s instead of 60 s before opening its hotspot.

## 0.3.0 (2026-11-25): water flow rate

**Added**
- **Water Flow Rate** (gal/min), from the disc's movement between reports, timed with the RTC clock so it spans deep sleep. Applying a mechanical reading never shows as a flow spike.

## 0.2.0 (2026-11-25): calibration from mechanical meter readings

**Added**
- Mechanical meter readings can be entered at any time. Each sets the total, and once 1 ft³ has passed since the baseline, it also recalculates the volume per cycle.
- Readings travel as numbered requests that the sensor acknowledges.
- Before the first calibration, the sensor starts from the Badger Model 40 figure and detects flow direction itself.

**Changed**
- Renamed to **Water Meter Total**. Raw magnetic X/Y/Z values are no longer sent.

## 0.1.2 (2026-11-25)

**Fixed**
- **Base Firmware Version** was never published. It now refreshes every 60 s.

## 0.1.1 (2026-11-25)

**Added**
- A shared firmware version, with builds stamped by git commit. Both devices' versions are shown in Home Assistant.

**Fixed**
- The battery reading waits for the divider to settle.

## 0.1.0 (2026-11-25): first prototype

- Sensor: Heltec WiFi LoRa 32 V3 with an MMC5983MA magnetometer sampled at about 100 Hz by the ULP coprocessor, reporting over LoRa every 10 s from deep sleep.
- Base: Heltec Wireless Stick V1 bridging the reports to Home Assistant.
- Host unit tests, bench probes and the earlier Arduino demos.
