# Water meter prototype: installation and bench testing

These builds are **not a release candidate**. The sensor uses an experimental ULP counter that samples the magnetometer at ~100 Hz while awake and asleep. The main CPU wakes every ~10 seconds, reports, listens ~2 seconds for base requests (the base answers each heartbeat immediately), then sleeps. Actual power consumption, real-meter counting accuracy, and maximum reliable flow rate have not been measured. Magnetic calibration and development mode use repeatedly transmitted desired states; mechanical meter readings use numbered requests that the sensor acknowledges and that expire after 2 minutes. Calibration and totals use a single periodic checkpoint, so a power loss can lose recent usage; recovery still needs further validation. Do not rely on the water total for billing, leak protection, or automation. The base web page and native API are unauthenticated; use only on a trusted local network.

## Connect and check

1. Power both devices. Open the base's address (currently http://10.0.1.56/) on the local network. Check **Sensor Link Fresh** is on, **Sensor Low Power Sampler Health** is 1, and the battery reading updates. Magnetic field values are shown only on the sensor's screen in development mode. Watch **Sensor Low Power Read Errors** and **Rejected Samples** for increases. Wait for fresh data throughout this procedure; the link indicator becomes stale after 45 seconds without a heartbeat.
2. Mount the magnetometer securely in its final position against the meter. The sensor detects being moved and relearns its magnetic calibration from the next flow (see "Automatic magnetic recalibration" below). Values and timing must be checked at the actual meter; rotating the board indoors is only a software exercise.
3. The firmware uses cubic feet throughout. Enter readings in **Mechanical Meter Reading (ft³)** as a decimal without a comma, with up to three decimals: for 318,977.06 ft³ enter `318977.06`. A reading of 3189.7706 CCF is 318977.06 ft³. The base splits the reading into whole feet and thousandths so LoRa carries it exactly; the sensor calculates in double precision. The total transmitted to Home Assistant is a 32-bit float: near 318,977 ft³ it changes in increments of 0.03125 ft³. Calibration accuracy is unverified.

## Experimental magnetic capture

1. Start with water stopped. Turn **Magnetic Calibration Capture** on; wait until **Magnetic Calibration Status Code** is 1 and the sample count changes. If the sensor link is stale, stop and restore it first.
2. Run water so the meter's field covers several complete cycles. The capture holds at most the first 6000 samples the main CPU mirrors from the ULP (about 60 samples/s, so roughly 100 seconds). Turn the switch off after the samples have accumulated; the capture automatically times out at five minutes.
3. Wait for status 2 (accepted). Status -1 means insufficient or unsuitable signal; -2 means timeout. The status can be stale if the link is lost. A successful new magnetic calibration is treated like a move (below): the total keeps counting with the same volume per cycle once the direction has been seen again, and the next mechanical reading only sets the total. The algorithm's ability to count accurately at all flow rates remains unvalidated.

## Automatic magnetic recalibration

Implemented on the ULP in `ulp/auto_cal.h`, with the main CPU's decision in `ulp_calibration.h`; `tests/ulp_auto_cal_test.cpp` simulates removal, rotated and same-place reinstalls, handling with water running, and a first install. Not yet tested at the meter.

- **Detection.** While counting, every sample must lie inside the calibration's 3-D box: each axis within its calibrated loop range plus 25% and 3 µT. Samples outside raise a score (+2, inside −1); at 300 (about 1.5 s mostly outside) the ULP declares a disturbance. It rolls the count and forward high-water mark back to the last moment the field was steadily inside, so handling adds nothing. All three axes are checked, so a rotated board is caught even if the field's magnitude is unchanged.
- **Learning.** The ULP grows per-axis min/max boxes from the field and runs a candidate tracker for each axis pair (XY, YZ, XZ). Each time a box grows by more than 1/16 of its range (at least 0.5 µT), that candidate's credited turns and phase coverage restart. A candidate is ready after covering 14 of 16 phase bins and counting 2 turns since its box last grew, with at most 1 in 8 samples rejected. The boxes restart when the field has been still for 60 s (the sensor has been put down) and after 30 s of learning with no ready candidate (for example, a box widened by handling while water ran).
- **Promotion.** At the next report (within ~10 s; the candidate keeps counting meanwhile), the main CPU picks the ready candidate with the largest smaller half-range. If the previous calibration, which keeps tracking during learning, counted within 10% of the candidate's turns, it is kept (status 6). Otherwise the candidate becomes the calibration (status 5) and the count continues from where learning began plus the turns the candidate counted. Expected loss is the first turn or two of flow after reinstalling.
- **Volume.** A disturbance closes the current calibration segment and resets the direction, but keeps the total and the volume per cycle (`WaterCalibration::sensor_moved`). The total stays frozen while learning and resumes once 20 cycles show the forward direction, counting those 20 too. The next reading only sets the total; later readings refine the factor from the closed segments plus the new one. Two spans in a row that agree with each other but not with the factor replace it (reading status 6). A cold boot other than a software restart also closes the segment (`count_gap`), because counts since the last checkpoint are lost.
- **Status codes** (**Magnetic Calibration Status Code**; **Magnetic Calibration Status** gives the text): 3 disturbed, 4 settled or uncalibrated and waiting for water, 5 relearned, 6 previous calibration kept. A mechanical reading turns 5 or 6 back into 2.
- **Unverified:** detection thresholds against real handling and temperature drift (no SET/RESET pulses are used, so a slow offset drift outside the box would trigger a relearn), learning at very low flow, ULP run time while learning (three extra trackers per sample), and false detections at the meter.

## Mechanical meter readings (volume calibration)

Volume calibration is ongoing; there is no capture mode. See `water_calibration.h` for the exact rules.

1. Enter the mechanical reading in **Mechanical Meter Reading (ft³)** and press **Apply Mechanical Meter Reading**. The base numbers the request and resends it until the sensor acknowledges it, for at most 2 minutes. The sensor applies it when it receives it, so read the meter with water stopped if you can.
2. The first reading after installation, a firmware upgrade from 0.1.x, a cold boot, or a magnetic recalibration (manual or automatic) sets **Water Meter Total** and starts a calibration baseline. After a cold boot or recalibration the volume per cycle and its history are kept. Before any calibration, the sensor uses a starting estimate of 0.0029773 ft³ per cycle (Badger Model 40, two magnetic cycles per nutation) and works out the flow direction after 20 cycles.
3. Each later reading sets the total. Readings are sent with one button, **Apply Mechanical Meter Reading**. When at least 1 ft³ has passed since the baseline and water was not flowing (cycles moved by no more than 0.5 between the last two reports), it also sets **Calibration Cubic Feet Per Cycle** to the water since the baseline divided by the cycles since the baseline, including segments closed by earlier gaps or moves.
4. **Mechanical Meter Reading Status** explains the result; **Mechanical Meter Reading Status Code** is 1 baseline started, 2 total set (under 1 ft³ since the baseline), 3 calibration updated, 4 total set but water was flowing, 5 total set and baseline restarted because the reading was below the baseline or more than 10% from a measured calibration (the volume per cycle is kept), 6 total set and volume per cycle replaced because two spans in a row agreed on a different value, -1 invalid or no magnetic calibration (nothing changes).
5. **Water Flow Rate** (gal/min) is the average over each report interval (about 10 seconds), from the disc's forward movement times the current volume per cycle, so applying a reading never shows as a flow spike. It is unavailable for the first report after a restart.
6. Compare changes in the total with the mechanical meter across several amounts and flow rates. This physical test is still needed to establish counting accuracy.

Home Assistant can discover **Water Meter Base** through the ESPHome integration, or it can be added manually by IP. **Water Meter Total** has water and total-increasing metadata; it becomes available after the first mechanical reading. The base may temporarily retain stale entity values when the radio link is down, so consult **Sensor Link Fresh**.

## Sensor wireless development updates

1. Turn **Sensor Development Mode** on at the base. Status 1 means Wi-Fi is starting; status 2 means connected to the configured network. The sensor OLED shows its IP while connected. The last observed address was `10.0.0.57`; it may change.
2. From this workspace, compile and upload using ESPHome Device Builder's installed command, substituting the OLED IP:

   ```sh
   esphome/build-sensor.sh SENSOR_IP
   ```

   The script builds in a temporary path without spaces and writes `esphome/firmware-sensor.ota.bin`; omit the IP to build without uploading. The OTA password, Wi-Fi credentials, and LoRa encryption key are in the local, gitignored `esphome/secrets.yaml`. Native ESPHome OTA was tested on this hardware. Keep the base development switch on while the sensor reboots; it re-enables Wi-Fi after receiving the request again.
3. If the configured network cannot be joined within about 10 seconds, the sensor offers `WaterSensor` with password `devpass1`, and its captive portal can be used to select a network. Its sensor-side web page uses username `admin` and the same password. The web firmware upload path and fallback portal have not been verified end to end. HTTP basic authentication is not encrypted; use only on a trusted network.
4. Turn development mode off when finished. It otherwise times out after 30 minutes, requiring the base switch to be turned off and on again to re-enable it. Active OTA progress extends the timeout. A base restart turns the request off.

USB ports observed during testing were `/dev/cu.usbserial-1` for the sensor and `/dev/cu.usbserial-0001` for the base; verify board identity because port names can change.

## Remaining work before release

- Validate ULP counting against the real meter across flow rates and interruptions, and establish the sampling rate required at maximum flow. Measure battery life in deployment. Atomic checkpoints are written after approximately 30,000 ULP sample attempts (about 5 minutes at 100 Hz), and successful calibrations are checkpointed; a power failure can still lose recent use.
- Implement a guided base-hosted workflow with command IDs, retries, explicit capture acknowledgments and timeout/recovery, and measure capture latency. Ensure the sensor continues counting throughout mode changes and recalibration.
- Make calibration and cumulative count/total checkpoints consistent and robust across resets and sudden power loss. Determine and document the maximum loss window and flash wear.
- Improve the precision of the Home Assistant total beyond the current float transport; verify volume accuracy against physical readings at multiple flow rates. Test successful calibration end to end and update-calibration behavior. Validate OTA fallback and verify the base and sensor radio band for the deployment region.

## Low-power counter experiment

`ulp/phase_tracker.h` is the fixed-point counter used in the experimental `sensor.yaml`. Its host tests cover simulated rotations, stationary readings, reverse motion, and rejection of excessive phase jumps. An isolated ULP probe compiled with it and sampled the magnetometer 358 times over three wake reports with 358 successful reads; its synthetic phase counter continued across those sleep cycles. A development-mode request and a checkpoint restore were also observed, but real-meter counting, all command and failure cases, and battery life remain unverified. The production candidate sleeps, but real-meter counting and accuracy are still unverified.

## Sampling rate

The ULP reads the measurement triggered on its previous wake, triggers the next one (MMC5983MA 200 Hz bandwidth, 4 ms conversion) and halts, so it never busy-waits. Sample spacing is the ULP timer (`wakeup_period: 8300us`) plus ~1.7 ms of run time, about 10 ms. The rate is not trimmed; the sensor measures it against the RTC clock over each report cycle and reports it as **Sensor Magnetometer Samples Per Second** (98–103 Hz observed per cycle, 100.5 Hz long-run). For a Badger M40 (~22.5 nutations per gallon, derived from Badger's EPT transmitter data) 100 Hz is more than 10 samples per disc cycle at 25 gpm. This assumes one magnetic cycle per nutation, which still needs a bucket test to confirm.
