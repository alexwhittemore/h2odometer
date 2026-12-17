# Next steps

A rough plan for the next phase of H2ODometer, summarised from the evaluation of three questions:
- whether to support more magnetic sensors;
- how users can capture raw field data;
- whether the sensor should stay on ESPHome.

## Assumptions

1. **The sensor moves to ESP-IDF; the base stays on ESPHome.** ESPHome remains the base's bridge to Home Assistant.
2. **The LoRa report becomes a compact binary message.** It replaces ESPHome's `packet_transport`, which sends every value with its name.
3. **The sensor supports more than one magnetic sensor,** starting with the TMAG5273, including its interrupt output.
4. **Other people will use this,** so two guided workflows are needed:
   - deploying a sensor and base;
   - capturing magnetic data from a new meter type so it can be supported.

## ~~Switch the radio link to SF8 / BW500~~ (done in 0.4.9)

~~Move both radios from SF7 / 125 kHz to SF8 / 500 kHz at 17 dBm.~~ Done on 2026-12-06. Results are in `CHANGELOG.md`. Typical margin is about 12.5 dB, the worst seen is about 9 dB, and airtime is less than half.

Still open from this step:
- Confirm with an SDR or spectrum analyser that the 6 dB bandwidth really reaches 500 kHz, which the digital-modulation rule requires.
- Two 10 s reports were missed at flow start and stop during the first test. Watch whether this repeats.

**Later:** in the ESP-IDF protocol, the sensor adjusts its own transmit power. The base sends back the SNR it measured; the sensor steps down while the margin stays above about 10 dB, and returns to full power after a missed reply.

## Where things stand (0.4.9)

- **Sensor:**
  - Heltec V3 (ESP32-S3 + SX1262), on ESPHome.
  - An MMC5983MA magnetometer is sampled at about 100 Hz by the ULP coprocessor, which counts disc cycles through deep sleep.
  - The main CPU wakes to report every 10 s while water flows and every 2 minutes when idle. The ULP wakes it early when flow starts.
- **Base:** Heltec Wireless Stick V1 (SX1276), ESPHome. It replies only to the sensor's heartbeat.
- **Radio:** LoRa SF8 at 500 kHz, 915 MHz, 17 dBm both ways.
- **Report size:** one encrypted packet of about 204 bytes, even with 2-letter names on air.
- **Portable core:** the counting and calibration logic is plain C/C++ headers with host tests. This is the part to keep:
  - `phase_tracker.h`, `auto_cal.h`, `ulp_calibration.h`
  - `water_calibration.h`, `meter_reading.h`
  - `sensor_mode.h`, `development_request.h`, `battery_filter.h`, `firmware_version.h`

## 1. Sensor firmware on ESP-IDF

**Why:**
- **Airtime and battery:**
  - A binary report needs about 40–60 bytes, against about 204 now: roughly a quarter of the airtime.
  - The listen window after each report can shrink from about 2 s to well under 1 s.
  - Fewer collisions with the base.
- **No more working around the framework:**
  - the deep-sleep cycle;
  - radio cold sleep;
  - the ULP build workaround for paths with spaces;
  - start-up cost on every wake.
- **Simpler code:** `sensor.yaml` is mostly C++ embedded in YAML. The real logic already lives in headers that port directly.
- **Shipping to users:** this needs run-time pairing and provisioning, which has to be built on either platform anyway.

**Platform:** plain ESP-IDF (FreeRTOS), not bare metal:
- ESPHome already builds on it.
- Its ULP-RISC-V support is the most mature.
- Zephyr's ULP support is weak, and Rust would mean a full rewrite.

**What has to be rebuilt:**
- **Wi-Fi provisioning and captive portal:** the main user-facing cost.
- **Over-the-air updates:** ESP-IDF provides the mechanism. The web upload page and the development-mode flow are ours to write.
- **OLED status, logging,** and the development-mode web page.

**Plan:**
1. **ESP-IDF skeleton:**
   - ULP build;
   - SX1262 driver (RadioLib or a small custom driver);
   - deep-sleep cycle with radio cold sleep;
   - battery measurement.
2. **Port the core headers unchanged.** Keep the host tests running in CI.
3. **Development mode:**
   - numbered requests over LoRa;
   - Wi-Fi only on demand;
   - OTA, web page, 30-minute timeout.
4. **Behaviour parity with 0.4.8:**
   - 10 s / 2 min cadence and wake-on-flow;
   - zero-flow report before idling;
   - mode and IP reporting;
   - mechanical readings and calibration status.
5. **Run side by side.** The base accepts both the old and new formats until the ESP-IDF sensor matches the ESPHome one.

## 2. Compact LoRa protocol

**Message design:**
- **Header:** a version byte, a message type, and a sensor ID.
- **Report body:** fixed binary fields:
  - total (cycles and ft³);
  - flow, and the per-mode code;
  - battery;
  - calibration and volume status;
  - ULP health and rejected-sample counters;
  - firmware version and commit;
  - IP while in development mode;
  - a heartbeat or sequence number.
- **Optional extensions:** rarely changing fields go in tagged blocks, sent only when they change or every Nth report. This keeps the common report around 40 bytes.
- **Base reply:**
  - the development request ID;
  - the mechanical reading request (ID, whole, thousandths);
  - the calibration capture request.
- **Encryption:**
  - Use an AEAD cipher, such as AES-CCM, with a counter-based nonce. It replaces XXTEA, and the counter also rejects replayed packets.
  - Use per-device keys from pairing (section 5) instead of a key built into the firmware.

**Base side:** a custom ESPHome external component decodes the format and publishes the same entities as now, so Home Assistant sees no change. Build it first: it is useful whatever the sensor ends up running.

**Rules to keep:**
- A report is one packet and arrives complete or not at all.
- The base transmits only in reply to the sensor.
- Every field has a defined "unknown" value.
- The version byte lets old bases reject new formats cleanly.

## 3. Multiple magnetic sensors, starting with the TMAG5273

**2026-12-14 — On-meter test: pause TMAG5273 development.** The Heltec V4's OLED traces clearly showed the meter's rotating field on the TMAG5273A2. Even on the strongest axis, noise was a substantial fraction of the signal. This was a visual test, not a validation of counting accuracy. Filtering or the lower-range A1 might make reliable counting possible, but neither is proven. The TMAG bench firmware has been removed; retain these findings for reference. When the new boards arrive, test the LIS2MDL, MLX90393 and LIS3MDL against the existing MMC5983MA.

**Sensor-independent:** the counting and relearning logic works on three integer axes and doesn't care which chip produced them.

**Chip-specific, and moving into one profile per sensor:**
- the register reads (now in `ulp/meter_counter.c`);
- the code-to-µT conversion (`MMC_ZERO_CODE`, `MMC_CODES_PER_UT`) and the full-scale limit;
- the noise-dependent thresholds in `auto_cal.h`: `ULP_AC_TOL_ABS` (3 µT), `STILL_TOL` (2 µT), `GROW_FLOOR` (0.5 µT) and `MIN_RADIUS` (1 µT).

**The main risk is noise.** A Hall sensor like the TMAG5273 is typically 10–100× noisier than the MMC5983MA (check the datasheet figures for the chosen range and averaging). With the current fixed thresholds:
- the sensor would never look still;
- the "box grew" check would keep restarting relearning.

The fix is to derive these thresholds from each profile's measured noise and signal size. A saved calibration never moves between chips: a chip change means relearning.

**Interrupt support:**
- **What the chip can do:** sample on its own in a low-power wake-and-sleep mode, and assert INT when the field crosses a threshold. The ULP sleeps until then, instead of polling the magnetometer at 100 Hz.
- **Wiring:** INT goes to an RTC-capable GPIO. Check that the ESP32-S3 ULP-RISC-V can be woken by GPIO in the ESP-IDF version in use; otherwise the main CPU's EXT wake is the fallback.
- **Counting constraint:** the tracker needs successive samples less than 90° apart in disc angle. The interrupt threshold, and a timer-based backstop sample rate, must keep that true at the meter's maximum flow. One interrupt per significant field change is not enough by itself.
- **Fallback:** keep timer polling as a per-profile option, so a chip or meter where interrupts don't hold up still works.

**Power:**
- The roughly 3.2 mA "magnetometer plus coprocessor" figure includes 100 Hz ULP wakes. Those stay with either chip unless interrupts replace polling.
- The split between chip and coprocessor was never measured, because the BattLab meter failed.
- Measure with the serial-log method before and after.

**Original TMAG plan (on hold):**
1. **Go/no-go bench test** (a small ESP-IDF program, which also tests the ULP build on ESP-IDF):
   - read the MMC5983MA and the TMAG5273 side by side on the meter;
   - compare signal amplitude against noise;
   - estimate current.
2. **Per-sensor profiles:** a compile-time choice first, run-time detection later. Run the existing auto-cal and tracker tests against each profile with simulated noise.
3. **TMAG5273 driver on the ULP,** polled at first.
4. **Interrupt-driven sampling,** validated against the polled count on identical flows using raw captures (section 4).

## 4. Raw magnetic capture for porting to new meters

This is the prerequisite for supporting meters other than the Badger Recordall 40.

**User workflow:**
1. Turn on development mode, and open the sensor's web page.
2. Note the mechanical meter reading, then press **Start capture**.
3. Leave the water off for 30 s, then run a known volume through the meter (a 5-gallon bucket, for example) at a steady rate. A second run at a low trickle helps, if possible.
4. Press **Stop**, enter the final mechanical reading, the meter make and model, and any notes.
5. Download the file and send it in.

**Firmware:**
- Record raw sensor codes at full rate, unprocessed, to a dedicated flash partition. The Heltec V3 has no PSRAM. 1–2 MB holds several minutes at 100 Hz, and more with simple delta compression.
- Events go into the file as markers: start, the user's flow and stop markers, readings, and rejections.

**File format:**
- **Header:**
  - format version, firmware version and commit;
  - sensor type and profile, and the measured sample rate;
  - meter make and model;
  - before and after readings with units, and timestamps.
- **Body:** the samples, followed by the markers.

**Host replay tool:**
- Feeds a capture through the same `phase_tracker.h` and `auto_cal.h` code as the tests.
- Reports cycles counted, the implied volume per cycle, and the field's shape and amplitude per axis, with plots.
- This is how a new meter's parameters get designed and checked.
- Captures from different chips on the same flow also give the TMAG5273 comparison.
- It replaces the current log-based trace (`tools/field_plot.py`), which needs a serial cable or a log viewer.

**Privacy:** captures contain no network credentials. Say exactly what the file holds on the download page.

## 5. Guided deployment for other users

**Goal:** someone with the two boards and a magnetometer can get a working total in Home Assistant without building firmware.

**Plan:**
1. **Prebuilt releases:**
   - CI builds tagged sensor and base images and attaches them to releases;
   - the host tests run on every push.
2. **Browser flashing:** a web page using ESP Web Tools (Web Serial) flashes either board over USB, with no toolchain needed.
3. **Base setup:**
   - Wi-Fi via captive portal or Improv;
   - Home Assistant discovers it through ESPHome as now.
4. **Pairing:**
   - the sensor shows a short code on its OLED, entered at the base;
   - this creates the per-device key and sensor ID used by the protocol (section 2);
   - no secrets file and no rebuild.
5. **Guided bring-up** on the base's web page and in Home Assistant, using the Sensor Mode and status entities, in four steps:
   - **Mount:** a signal-strength check at the meter; better than about −115 dBm.
   - **Learn:** run water until the mode leaves "Learning the magnetic field".
   - **Calibrate:** enter the mechanical reading; once at least 1 ft³ has passed, enter a second reading.
   - **Done:** the total and flow are live.
6. **Supported-meter list:**
   - each supported meter has its profile values and a photo of where to strap the sensor;
   - an unsupported meter points to the capture workflow (section 4).
7. **Documentation cleanup:**
   - merge `instructions.md` and `BRINGUP.md` into a user guide and a developer guide;
   - check radio power limits (17 dBm now) for each region before publishing.

## Suggested order

1. **Screen alternative sensors on the meter** when they arrive. TMAG5273 work is paused (section 3).
2. **Compact protocol:** define and version it; build the base's ESPHome decoder component.
3. **ESP-IDF sensor port** to 0.4.8 parity, running side by side with the ESPHome sensor through the dual-format base.
4. **Raw capture and replay tool:** the replay tool first (it is host-only), then capture on the ESP-IDF sensor.
5. **Per-sensor profiles and drivers for promising candidates,** tuned using captures. Then interrupt-driven sampling.
6. **Pairing, browser flashing, guided bring-up and release CI,** before anyone else installs it.
7. **Very long-range: STM32WL sensor port for extremely low-power**

## Open questions

- **Sensor selection:** which alternative reliably counts slow and fast flow without false counts at rest?
- **Next hardware:** what is the alternative hardware? A LoRa SoC like the STM32WL would also rule out ESPHome, and could reach microamp sleep current, which the ESP32-S3 can't while sampling. The portable core keeps that option open.
- **Base reply contents:** should the base's reply carry anything new, such as a time sync or a configuration push for profile values?
- **Region:** which regions to support first; this sets frequency plans and transmit power limits.
