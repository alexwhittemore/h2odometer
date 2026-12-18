<p align="center"><img src="assets/logo.svg" alt="H2ODometer logo: a water drop with a meter dial" width="96"></p>

<h1 align="center">H2ODometer</h1>

### Heltec V4 + LIS2MDL experimental counter

Connect the LIS2MDL to always-on 3.3 V and GND, SDA GPIO4, SCL GPIO6 and INT GPIO3.
Use `H2O_SENSOR=lis2mdl sensor-idf/build.sh -p /dev/cu.usbmodem1101 flash` with the current USB port.
Specify the profile on every invocation; the default is the V3 MMC5983MA firmware.

Install base 0.5.0 or later before V4 0.6.3. Normal boot leaves the OLED and Wi-Fi off. The ESP32-S3 main CPU deep-sleeps between reports while GPIO3 wakes the ULP on each data-ready signal for 100 Hz acquisition. The ULP reads XYZ using software I²C on GPIO4 and GPIO6. Its timer runs briefly while the filter settles during the transition to quiet monitoring. After about two seconds of stable field the LIS2MDL switches to 20 Hz low-power monitoring. It compares all axes against a fixed reference, with a latched 32-count (4.8 µT) threshold on GPIO3. The next check-in disables ULP wake and arms EXT1. A separate timer keeps the 115–120 second heartbeat even when the field stays constant. Threshold crossings and development requests restart acquisition. The first fraction of a turn can be lost during wake-up, particularly on fast starts. Check low flows and short draws against the mechanical meter.

**Commissioning in the pit**

1. Secure both sensors. Leave the existing V3 controls and water entities alone. Use only the base's `/v4` page for the LIS2MDL.
2. Run water steadily for several turns. Wait for Learning to change to a locked axis pair. The V4 uses the same magnetic calibration and phase tracker as V3. Wait for the next report after stopping flow.
3. With water off, enter the mechanical total in ft³ and choose **Apply to V4 only**. Wait for acknowledgment. Until then V4 has no water total. The initial factor is an estimate. Direction is learned after 20 turns. Repeat with water off after at least 1 ft³ of use to measure the factor.
4. Download `/v4/log.csv` regularly. The base retains 64 V4 reports in RAM, each paired with the most recently received V3 values. These readings can differ in age. Compare changes between settled endpoints. A reboot clears the log. Mode 0 is quiet, 1 sampling and 2–4 development. Reading status 1 means baseline, 2 aligned, 3 calibrated and 4 flowing.
5. V4 retains state in RTC memory and checkpoints to flash at calibration, manual readings and about every 30,000 acquired samples. A power loss can lose recent turns and interrupts the factor measurement span. Check the baseline after a restart or repositioning.

Native USB disappears in deep sleep. Rotate the board or press RST to wake it; hold PRG while tapping RST for manual download mode. Attach a 915 MHz LoRa antenna before running this firmware.

**Home Assistant history (base 0.5.1 and later)**

Under Water Meter Base, compare changes in **Experimental Magnetic Cycles** (V3) and **Dev V4 Magnetic Cycles** (V4) between settled readings. Use **Main V3 Report Sequence** and **Dev V4 Report Sequence** to check timing even when counts stay constant. The nodes report independently. Allow both to check in after flow stops. Exclude resets, changes in axis pair and learning periods. Dev V4 Axis Pair Code uses 0 learning, 1 XY, 2 YZ and 3 XZ.

**Water Meter Total**, **Water Flow Rate** and the existing controls remain V3-only. **Dev V4 Water Meter Total** stays unknown until a V4 baseline is set. Keep this experimental channel out of the water dashboard to avoid double counting. Home Assistant Recorder must include the entities for history beyond the base's rolling buffer. Check History after the first reports. The base publishes live updates and cannot replay missed history.

**Relearning V3 with a V4 reference**

Base 0.5.5 provides two one-shot buttons for ESP-IDF V3 0.5.4. The base checks for 0.5.3 or 0.5.4 before sending either command. The legacy capture switch does not start this procedure. Monitor **V3 Reference Command** for acknowledgment or expiry (five minutes). These controls change V3 only. Keep development mode off and avoid concurrent manual readings.

1. With both sensors mounted and the water off, press **Relearn V3 Magnetic Field** once. Wait for acknowledgment and **Waiting for water to flow**. V3 discards its previous magnetic fit and holds its water total while learning. A command timeout does not cancel learning once acknowledged.
2. Run a steady draw of about a gallon. Watch **Magnetic Calibration Status** for a new lock. Allow at least 20 turns for direction detection. Stop flow and wait for both nodes to report low power.
3. Verify that V4 has a trustworthy baseline. Press **Align V3 Total to V4** once. Keep water off until acknowledgment. The base waits for a new quiet V4 report, then a quiet V3 report. It copies the LoRa total in thousandths of a cubic foot, avoiding rounding in Home Assistant. V3 starts a new baseline and retains its existing volume per turn. A correction can appear as usage in Home Assistant statistics.
4. Compare subsequent changes in magnetic cycles between quiet endpoints. A matching starting total alone does not establish accuracy. Check against the mechanical meter before relying on either node.

**Remote development:** Install the dual-sensor base first. Its water totals and production controls remain assigned to V3 ID 1. V4 temperatures have separate entities. Open `http://<base-IP>/v4` for the test node (ID 0x7584). V4 reports use distinct frame types and cannot supply a production water total. The base shows the last report, not a live stream; wait for a fresh report before interpreting the values. Both nodes share the radio, so overlapping transmissions can delay a check-in.

Use **Start Wi-Fi OTA** to request a 30-minute session, or **Stop Wi-Fi** to close one. The V4 checks for a reply every 10–12 seconds while awake and roughly every two minutes asleep. Requests expire after five minutes. Acknowledgment means the V4 processed the request; check the reported mode and IP for actual connectivity. Stop allows at least 25 seconds after upload activity. If the node reports fallback AP, wait 25 seconds and request Start again to retry home Wi-Fi. Commands use CRC and addressing, not radio authentication. Keep the base on a trusted LAN.

**Wi-Fi OTA:** Request Start Wi-Fi OTA on the base’s V4 page. Reset alone leaves Wi-Fi off. The node requests the DHCP hostname `water-sensor-v4` and shows its IP above the plot. Magnetic wakes alone do not start Wi-Fi. If joining fails, connect to the WaterSensor access point and use 192.168.4.1. Visit the displayed address for firmware and slot information. Use only on a trusted network (HTTP Basic authentication is not encrypted).

**Capture:** Run `python3 sensor-idf/record_field.py <displayed-IP> field.csv --seconds 300` after building with the matching credentials. The authenticated `/field.csv?from=0` endpoint returns up to 4096 recent samples from RAM. Capture starts with the development session and does not extend it. Boot milliseconds are estimated at 10 ms spacing for buffered samples. Sequence gaps indicate lost buffered rows; check timestamp spacing for sampling stalls. Multiply raw values by 0.15 to get µT.

**Diagnostics** — Open `/tracker` with the OTA credentials for a snapshot of calibration, turns, errors and radio counts. The OLED plots peak-to-peak field spans only during development. The older `sensor-idf/replay_lis2mdl.cpp` simulates the previous tracker. Use `esphome/tests/lis_meter_test.cpp` for the current counting path.

The pit V4 uses the fast-wake bootloader installed December 17. The LIS2MDL build reserves its RTC memory by default. Power-on, reset and OTA still validate the firmware. Deep-sleep wake skips that integrity check, so corruption could go undetected until a full boot. For a board with the original bootloader, prefix the build command with `H2O_FAST_WAKE=0`. App OTA does not change the bootloader. Keep `POWER_TEST` unset for installation.

Build and upload the LIS2MDL app, entering `sensor_ota_password` from your local ESPHome secrets when prompted:

```sh
H2O_SENSOR=lis2mdl sensor-idf/build.sh build &&
curl --fail-with-body -u admin --data-binary @/tmp/h2o-idf-build/sensor-idf/build/h2o_sensor.bin http://<displayed-IP>/update
```

Replace `<displayed-IP>` before running. Upload activity extends the window. The new image requires working acquisition and a base reply to accept OTA. Keep the base reachable during the update.

> [!NOTE]
> This project is under heavy active development! It mostly works as-is, but it's not bug-free, I'm actively working on alternative hardware, and it's missing features on the roadmap. The documentation requires cleanup and build instructions, coming soon!

H2ODometer is a battery-powered LoRa reader for mechanical water meters, similar in idea to a Flume. A magnetometer strapped to the meter watches the field of the magnet on the meter's nutating disc. The sensor counts disc movement, converts it to a cumulative water total, and reports over LoRa to a base station. The base bridges to Home Assistant over Wi-Fi and hosts the calibration and diagnostic page.

**Status: prototype.** It runs on one Badger Recordall Model 40 meter. Accuracy and battery life are not yet validated. Do not rely on the total for billing or leak protection.

## How it works

- **Sensor:** a Heltec WiFi LoRa 32 V3 (ESP32-S3, SX1262, 128×64 OLED) with an MMC5983MA magnetometer on GPIO 3 (SDA) and GPIO 2 (SCL).
  - The ESP32-S3's low-power RISC-V coprocessor (ULP) samples the magnetometer at about 100 Hz and tracks the disc's phase. It keeps counting while the main processor is in deep sleep.
  - The main processor wakes and reports the cumulative count, water total, flow rate, battery voltage and status to the base: about every 10 seconds while water flows or the sensor is learning, and every 2 minutes when idle. The ULP wakes it early when flow starts. After each report it listens briefly for commands and goes back to sleep.
  - Totals and calibration are checkpointed to flash every few minutes. A power loss can lose the most recent few minutes of counting.
  - The model 40 makes about 22.45 nutations per gallon, so 100 Hz sampling covers flows well past the meter's rating.
- **Base station:** a Heltec Wireless Stick V1 (ESP32, SX1276, 64×32 OLED).
  - It receives the sensor's reports and exposes them to Home Assistant through the native ESPHome API. It transmits only in reply to a report, since it can't receive while transmitting.
  - Its web page takes mechanical meter readings, which keep the total and the volume calibration up to date, and controls magnetic calibration and the sensor's development mode.
- **Link** — All nodes use LoRa at SF8 and 500 kHz bandwidth. The ESP-IDF nodes use separate compact frames with CRC and no authentication. The older ESPHome node uses encrypted `packet_transport`. The default frequency is 915 MHz. Check local spectrum rules.
- **Development mode:** turned on from the base. The sensor stays awake, shows diagnostics on its OLED and joins Wi-Fi for wireless firmware updates.
  - If it can't join the configured network within about 10 seconds, it opens a hotspot called `WaterSensor`, password `devpass1`. Its web page is at http://192.168.4.1, user `admin` with the same password.
  - Use this only on a trusted network: the web page and the base's page are not encrypted.

## Node temperatures in Home Assistant

Update the base first (ESPHome 0.4.10 or later), then the sensor (ESP-IDF V3 0.5.1, ESP-IDF V4 0.5.2 or legacy ESPHome V3 0.4.10 or later). The updated base accepts older reports. Earlier V4 base firmware expects a shorter frame and will ignore the new V4 report.

The Water Meter Base exposes four temperature measurements through its ESPHome API. Look for **V3 Magnetometer Temperature** (MMC5983MA), **V3 ESP32 Die Temperature**, **V4 Magnetometer Temperature** (LIS2MDL) and **V4 ESP32 Die Temperature**. The V4 status page also shows both V4 readings. Values arrive in °C with normal LoRa reports. A missing reading appears as unknown. Check link freshness before relying on the last reported value.

The magnetometer measures its own package temperature. The ESP32 measures its die and can warm up during Wi-Fi sessions. Enclosure heat, sunlight and sensor placement affect both readings. Neither is a calibrated water or outdoor air thermometer. The V3 requests one temperature conversion per report through the ULP, while V4 reads the LIS2MDL temperature registers. The V3 bench estimates predate this telemetry change. The 0.6.0 V4 run includes both temperature fields.

## V4 battery life

The [0.6.3 acquisition test](analysis/PPK_BENCH.md#v4-063-acquisition-only-comparison) measured 1.537 mA between active reports. Use the [0.6.2 pit measurements](analysis/V4_PIT.md) and [battery calculator](analysis/v4_pit.html) as an approximate full-cycle budget. See the [V4 interrupt-driven profile](analysis/V4_SLEEP.md) for 0.6.0, including the green LED modification. The [earlier profile](analysis/V4_PPK.md) and [comparison](analysis/v4_power_budget.html) describe 0.5.2.

## V3 battery life

With a 3 Ah LiPo, one hour per day at full rate and 23 hours idle, the V3 ESP-IDF test projects **80–101 days** assuming 80–100% usable capacity, reliable base replies and Wi-Fi off. Continuous learning can reduce that to 15–19 days. See the [MMC5983MA battery-life report](analysis/MMC5983MA_POWER.md) for the measurements, usage scenarios and ways to extend runtime.

## Getting started

1. Copy `esphome/secrets.example.yaml` to `esphome/secrets.yaml` and fill in your Wi-Fi network, a LoRa key and a sensor OTA password. `secrets.yaml` is gitignored.
2. Build and flash the base with `esphome/build-base.sh <serial port or IP>`.
3. Build and flash the sensor with `esphome/build-sensor.sh <serial port or IP>`. The script is required because ESP-IDF's ULP build fails on paths containing spaces. It builds in a temporary folder and leaves `esphome/firmware-sensor.ota.bin` for manual uploads.
4. Mount the sensor on the meter and calibrate, following [instructions.md](instructions.md).

[esphome/BRINGUP.md](esphome/BRINGUP.md) has bring-up notes, wireless update details and known limitations.

## Versioning

The ESP-IDF V3 and V4 versions are selected independently in `sensor-idf/CMakeLists.txt`. The two ESPHome targets share the version in `esphome/version.yaml`, starting at 0.1.1. Bump the patch (0.0.1) for small tweaks and the minor (0.1.0) for larger features, in the same commit as the change. Commit before building: the build scripts stamp the firmware with the short git commit, marked `-dirty` if `esphome/` had uncommitted changes.

The version and commit appear in the boot log, at the top of the sensor's diagnostic screen, and on the base page as **Base Firmware Version** and **Sensor Firmware Version**. The sensor sends its version with every report.

## Files

### Project documents

| File | Purpose |
| --- | --- |
| `README.md` | This overview. |
| `instructions.md` | User quickstart: wiring, connecting, and the magnetic and volume calibration steps. |
| `ProjectDirectives.md` | Architecture and requirements for the project. |
| `esphome/BRINGUP.md` | Bring-up notes, wireless updates, sampling rate and known limitations. |

### Logo (`assets/`)

A water drop with a meter dial.

| File | Purpose |
| --- | --- |
| `logo.svg` | Full-colour logo (blue gradient drop, white dial). |
| `logo-mono.svg`, `logo-black.svg`, `logo-white.svg` | Single colour, with the dial cut out so the background shows through; white is for dark backgrounds. |
| `logo-512.png`, `logo-180.png`, `logo-32.png` | Transparent PNGs of `logo.svg` for app icons, Home Assistant and favicons. |

### ESPHome firmware (`esphome/`)

| File | Purpose |
| --- | --- |
| `sensor.yaml` | Sensor firmware: ULP sampling, deep-sleep reporting cycle, LoRa reports and commands, calibration, battery reading, OLED and development mode. |
| `base.yaml` | Base station firmware: LoRa receiver, web page, Home Assistant API and calibration controls. |
| `build-sensor.sh` | Builds the sensor firmware outside the space-containing path and optionally uploads it. |
| `build-base.sh` | Builds the base firmware and optionally uploads it. |
| `git-commit.sh` | Shared by the build scripts: the short commit stamped into the firmware. |
| `version.yaml` | Firmware version number, shared by both devices. |
| `secrets.example.yaml` | Template for the gitignored `secrets.yaml`. |
| `ulp/meter_counter.c` | ULP program. Reads the magnetometer about 100 times a second and updates the shared counter. |
| `ulp/shared_counter.h` | Counter state shared between the ULP and the main processor. |
| `ulp/phase_tracker.h` | Fixed-point phase tracker that turns magnetic field samples into disc turns. |
| `ulp/auto_cal.h` | Automatic magnetic recalibration on the ULP: detects a moved or removed sensor and relearns from the next flow. |
| `ulp_runtime.h` | Main-processor side of the ULP: loading, configuration, report timing, checkpoints and state kept across deep sleep. |
| `ulp_counter_snapshot.h` | Consistent reads of the counter while the ULP may be writing it. |
| `ulp_calibration.h` | Converts a magnetic calibration into the ULP tracker's parameters, and chooses which relearned calibration to use. |
| `meter_algorithm.h` | Magnetic calibration fit and the main-processor reference meter tracker. |
| `water_calibration.h` | Ongoing volume calibration from mechanical meter readings, and the cumulative total. |
| `meter_reading.h` | Base side of meter readings: parsing without floating-point rounding, request state and status text. |
| `sensor_mode.h` | The sensor's mode codes and Wi-Fi address, sent with every report, and their text on the base. |
| `development_request.h` | Numbered development-mode requests from the base, served once each. |
| `battery_filter.h` | Median filter for battery voltage, which rejects samples disturbed by radio current. |
| `firmware_version.h` | Encodes the sensor's version and commit for LoRa and formats them on the base. |
| `mag_plot.h` | Sample buffer for the OLED's magnetometer plot during calibration. |
| `tests/*.cpp` | Host unit tests for the headers above. Run each with `c++ -std=c++17 -I. -Iulp tests/<name>.cpp && ./a.out` from `esphome/`. |

#### Bench-only experiments

These were used to bring up the ULP and are not part of the deployed firmware. Flashing one replaces the sensor firmware; reflash `sensor.yaml` afterwards.

| File | Purpose |
| --- | --- |
| `sensor-awake.yaml` | Earlier always-awake sensor firmware without the ULP. |
| `sensor-ulp-probe.yaml`, `ulp-probe-header.h`, `ulp/probe.c` | First test of the ULP reading the magnetometer over RTC I²C. |
| `sensor-ulp-counter-probe.yaml`, `ulp/counter_probe.c` | Test of the phase tracker running on the ULP. |
| `sensor-ulp-integration-probe.yaml`, `ulp-integration-probe.h` | Test of the ULP counter running alongside deep sleep. |

### Earlier Arduino demos

These predate the ESPHome firmware and are kept for reference.

| File | Purpose |
| --- | --- |
| `Sensor/Sensor.ino` | Arduino LoRa sensor demo: sends a test value and displays raw magnetometer readings. |
| `BaseStation/BaseStation.ino` | Arduino LoRa base demo with a simple web page. |
| `Sensor/protocol.h`, `BaseStation/protocol.h` | Packet format from the earlier ESP-NOW demo on different hardware. |
| `HiAlex/HiAlex.ino` | OLED test sketch for a LOLIN32 board. |
