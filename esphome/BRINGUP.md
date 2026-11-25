# Water meter prototype: installation and bench testing

These builds are **not a release candidate**. The sensor uses an experimental ULP counter that samples the magnetometer at ~100 Hz while awake and asleep. The main CPU wakes every ~10 seconds, reports, listens ~2 seconds for base requests (the base answers each heartbeat immediately), then sleeps. Actual power consumption, real-meter counting accuracy, and maximum reliable flow rate have not been measured. The calibration controls use repeatedly transmitted desired states, not uniquely acknowledged commands, so resets, packet loss, and stale readings can produce incorrect captures. Calibration and totals use a single periodic checkpoint, so a power loss can lose recent usage; recovery still needs further validation. Do not rely on the experimental water total for billing, leak protection, or automation. The base web page and native API are unauthenticated; use only on a trusted local network.

## Connect and check

1. Power both devices. Open the base's address (currently http://10.0.1.56/) on the local network. Check **Sensor Link Fresh** is on, **Sensor Low Power Sampler Health** is 1, and battery and magnetic readings update. Watch **Sensor Low Power Read Errors** and **Rejected Samples** for increases. Wait for fresh data throughout this procedure; the link indicator becomes stale after 45 seconds without a heartbeat.
2. Mount the magnetometer securely in its final position against the meter. Movement of the sensor requires a new magnetic and volume calibration. Values and timing must be checked at the actual meter; rotating the board indoors is only a software exercise.
3. The firmware uses cubic feet throughout. Enter the reading in **Meter Reading Cubic Feet** as a decimal without a comma: for 318,977.06 ft³ enter `318977.06`. The user's recorded value 3189.7706 CCF represents 318977.06 ft³. The base splits the reading internally to preserve hundredths for calibration over LoRa. The total transmitted to Home Assistant is a 32-bit float: near 318,977 ft³ it changes in increments of 0.03125 ft³, so individual 0.01 ft³ changes cannot all be represented. Calibration accuracy is unverified.

## Experimental magnetic capture

1. Start with water stopped. Turn **Magnetic Calibration Capture** on; wait until **Magnetic Calibration Status Code** is 1 and the sample count changes. If the sensor link is stale, stop and restore it first.
2. Run water so the meter's field covers several complete cycles. The capture holds at most the first 6000 samples the main CPU mirrors from the ULP (about 60 samples/s, so roughly 100 seconds). Turn the switch off after the samples have accumulated; the capture automatically times out at five minutes.
3. Wait for status 2 (accepted). Status -1 means insufficient or unsuitable signal; -2 means timeout. The status can be stale if the link is lost. A successful new magnetic calibration invalidates the old water calibration: repeat the volume steps below. The algorithm's ability to count accurately at all flow rates remains unvalidated.

## Experimental volume capture

1. Stop all water flow. Read the mechanical meter in cubic feet. Enter it in **Meter Reading Cubic Feet** without commas, for example `318977.06`. Wait until both **Sensor Received** fields match. Keep water stopped while the LoRa command travels; capture occurs at the sensor when it receives the command.
2. Turn **Volume Calibration Capture** on. Wait for **Volume Calibration Status Code** 1 and confirm the **Captured Start** whole and hundredths fields match. If the link goes stale or this does not happen, stop and restart the procedure.
3. Run water, then stop all flow. Enter the new mechanical meter reading in the field, and wait for both **Sensor Received** values to match. It must be greater than the starting reading, and the magnetometer must have recorded at least one cycle.
4. Turn **Volume Calibration Capture** off. Wait for status 2 and check **Water Meter Total Experimental** against the meter, allowing for the float precision noted above. Status -1 means no valid magnetic calibration or input; -2 means the ending reading or movement was insufficient. If any acknowledgment, reading, or link state is ambiguous, do not trust the result. Resetting either device during capture requires starting over.
5. Run water again and compare changes in the experimental total with the mechanical meter across several amounts and flow rates. This physical test is still needed to establish counting accuracy and sampling adequacy; a successful status alone does not establish accuracy.

Home Assistant can discover **Water Meter Base** through the ESPHome integration, or it can be added manually by IP. The experimental water total has water and total-increasing metadata; it becomes available after a successful volume capture. The base may temporarily retain stale entity values when the radio link is down, so consult **Sensor Link Fresh**.

## Sensor wireless development updates

1. Turn **Sensor Development Mode** on at the base. Status 1 means Wi-Fi is starting; status 2 means connected to the configured network. The sensor OLED shows its IP while connected. The last observed address was `10.0.0.57`; it may change.
2. From this workspace, compile and upload using ESPHome Device Builder's installed command, substituting the OLED IP:

   ```sh
   esphome/build-sensor.sh SENSOR_IP
   ```

   The script builds in a temporary path without spaces and writes `esphome/firmware-sensor.ota.bin`; omit the IP to build without uploading. The OTA password, Wi-Fi credentials, and LoRa encryption key are in the local, gitignored `esphome/secrets.yaml`. Native ESPHome OTA was tested on this hardware. Keep the base development switch on while the sensor reboots; it re-enables Wi-Fi after receiving the request again.
3. If the configured network cannot be joined, after about 60 seconds the sensor offers `WaterSensor` with password `devpass1`, and its captive portal can be used to select a network. Its sensor-side web page uses username `admin` and the same password. The web firmware upload path and fallback portal have not been verified end to end. HTTP basic authentication is not encrypted; use only on a trusted network.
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
