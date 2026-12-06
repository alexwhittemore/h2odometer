<p align="center"><img src="assets/logo.svg" alt="H2ODometer logo: a water drop with a meter dial" width="96"></p>

<h1 align="center">H2ODometer</h1>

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
- **Link:** ESPHome `packet_transport` over LoRa at SF8, 500 kHz bandwidth, encrypted with a shared key. Both radios are set to 915 MHz; change the frequency to suit your region.
- **Development mode:** turned on from the base. The sensor stays awake, shows diagnostics on its OLED and joins Wi-Fi for wireless firmware updates.
  - If it can't join the configured network within about 10 seconds, it opens a hotspot called `WaterSensor`, password `devpass1`. Its web page is at http://192.168.4.1, user `admin` with the same password.
  - Use this only on a trusted network: the web page and the base's page are not encrypted.

## Getting started

1. Copy `esphome/secrets.example.yaml` to `esphome/secrets.yaml` and fill in your Wi-Fi network, a LoRa key and a sensor OTA password. `secrets.yaml` is gitignored.
2. Build and flash the base with `esphome/build-base.sh <serial port or IP>`.
3. Build and flash the sensor with `esphome/build-sensor.sh <serial port or IP>`. The script is required because ESP-IDF's ULP build fails on paths containing spaces. It builds in a temporary folder and leaves `esphome/firmware-sensor.ota.bin` for manual uploads.
4. Mount the sensor on the meter and calibrate, following [instructions.md](instructions.md).

[esphome/BRINGUP.md](esphome/BRINGUP.md) has bring-up notes, wireless update details and known limitations.

## Versioning

Both firmwares share the version in `esphome/version.yaml`, starting at 0.1.1. Bump the patch (0.0.1) for small tweaks and the minor (0.1.0) for larger features, in the same commit as the change. Commit before building: the build scripts stamp the firmware with the short git commit, marked `-dirty` if `esphome/` had uncommitted changes.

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
