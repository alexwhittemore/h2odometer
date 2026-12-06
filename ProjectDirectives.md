# Project Directives

This file contains instructions for how to architect the project. It should not be modified unless I explicitly ask.

## Overall Architecture

This project, H2ODometer, implements an automated mechanical water meter reader similar to a Flume-brand device. The sensor node uses a magnetometer to track the water meter's measurement disc and communicates over LoRa with a base station. The base station bridges the sensor to Home Assistant over Wi-Fi and hosts the calibration and diagnostic interface.

Use off-the-shelf libraries and ESPHome components where practical to minimize novel code. ESPHome is the preferred starting point for both nodes, using LoRa packet transport and the native Home Assistant API where suitable. Custom code is expected for the meter-specific counting, calibration, reliable remote commands, and low-power operation. Confirm that the radio configurations are interoperable on the actual hardware.

The sensor is authoritative for measurement and cumulative consumption. It must continue counting water use if the base station, Wi-Fi, or Home Assistant is unavailable. Send cumulative readings rather than only interval deltas so a later successful report can recover from missed LoRa messages.

## Sensor

The sensor is a Heltec ESP32 LoRa V3 https://a.co/d/00dzZQc2 with an MMC5983MA magnetometer. It is currently connected to GPIO 41 (SDA) and GPIO 42 (SCL). These pins work for normal I²C but not for the ESP32-S3's RTC I²C peripheral. Investigate moving SDA to GPIO 3 and SCL to GPIO 2 for ULP operation, checking the exact board revision, pin conflicts, and boot behavior before rewiring.

The sensor node should:

* Track battery voltage and estimated state of charge as sensor values. The charge percentage is an estimate based on voltage, not a fuel-gauge measurement.
* Track disc nutations and fractional rotations from the magnetic field and convert the accumulated movement into cumulative water consumption. Determine the sampling rate from the meter's maximum speed so normal operation does not miss or alias movement.
* Use the lowest practical power while continuously detecting meter movement. Investigate the ESP32-S3 ULP coprocessor to sample the magnetometer and accumulate movement while the main processor sleeps. Keep the magnetometer powered as required, and measure actual power consumption and reliability on the hardware.
* Approximately every ten seconds, wake the main processor, report the latest cumulative counts, water total, battery voltage, estimated charge, and mode/status to the base, then listen briefly for pending remote commands before returning to low-power operation. Use cumulative counts and acknowledgments/retries as needed so lost packets do not lose water usage.
* Persist calibration and periodically checkpoint the cumulative count and water total across complete power loss, balancing flash wear against the amount of recent usage that could be lost. RTC memory may retain interim state across deep sleep but is not durable across power loss.
* Continue counting through calibration and communication interruptions. Applying a new volume-per-nutation factor should affect future usage without retroactively changing the cumulative water total, except when the user explicitly aligns the displayed reading to the mechanical meter.
* Accept remote commands for development and calibration modes. The base must retain and retry commands until the sensor acknowledges them; commands must be safe to retry and must report pending, accepted, completed, or failed status as appropriate.
* In development or calibration mode, remain awake as needed for responsive commands, higher-rate diagnostics, and the OLED. Show sensor values, connection and calibration state, and other useful diagnostics. Turn the OLED off during normal low-power operation. Automatically leave the awake mode after an appropriate inactivity timeout to avoid draining the battery.
* Retain a practical way to update sensor firmware. USB is an acceptable baseline; optionally provide a temporary sensor-side Wi-Fi development mode for OTA updates. A base-hosted page does not itself provide firmware transfer over LoRa, and LoRa OTA should not be assumed without a separately designed and tested mechanism. If temporary sensor Wi-Fi is implemented, connect to a known network when available and show its IP on the OLED; otherwise offer a captive portal with SSID `WaterSensorAAAA` and password `devpassAAAA`, where `AAAA` is the last four hexadecimal characters of the MAC address, with the option to select and configure a Wi-Fi network.

### Calibration

Calibration is controlled through the base station's browser interface and, where practical, corresponding Home Assistant controls. The sensor performs the measurements and stores the authoritative calibration. Support these separate workflows:

1. **Magnetic calibration:** With the sensor secured in its final position, capture several magnetic cycles as water flows. Characterize X/Y/Z field behavior and fit a reference that can track the disc's fractional movement. Validate signal quality, completeness, and the relationship between magnetic cycles and actual disc nutations rather than assuming one field cycle equals one nutation. Report progress and failure conditions to the base.
2. **Consumption calibration:** The user enters a mechanical meter reading and captures the instant it is valid, runs water, then enters and captures a second reading. Use the known volume difference and the sensor's accumulated nutations during that interval to determine volume per nutation and align the reported total with the second mechanical reading. A future update-calibration workflow should accept an additional mechanical reading and update both the current meter reading and the volume-per-nutation calibration using accumulated nutations since the last calibration.

For accurate reading capture, the sensor should remain awake and connected during calibration. Each capture records a sensor-side count when the command is received and returns an acknowledgment; the interface must clearly indicate when the reading has actually been recorded. Validate communication latency and its effect on accuracy, especially while water is flowing. Do not silently treat the original browser click as an exact capture time. If that accuracy is insufficient, add a precisely synchronized capture method or timestamped sensor history.

The sensor should report diagnostic values and calibration progress to the base at a rate appropriate for LoRa airtime. High-rate sampling and counting remain local to the sensor; the web interface may receive lower-rate summaries. Do not rely on constant LoRa streaming to preserve the count.

## Base Station

The base station is a Heltec Wireless Stick https://a.co/d/0eM2VwlY, believed to be a 2019 model. Confirm its exact revision and radio band where possible.

The base node should:

* Connect to the configured Wi-Fi network, bridge the sensor's LoRa data to Home Assistant, and show up automatically as an ESPHome device with a water sensor where discovery is available. Support manual addition if discovery fails.
* Expose the cumulative water total, battery voltage, estimated charge, sensor link and freshness, development/calibration status, and useful diagnostics. Configure the water total with appropriate Home Assistant water and total-increasing metadata and a supported volume unit.
* Host the browser-based calibration and diagnostic interface, available independently of Home Assistant when the base and local network are available. Provide a Home Assistant control to request development mode and, where practical, controls for both calibration workflows.
* Clearly display sensor connection status, command pending/acknowledged/completed/failed states, calibration progress, and stale data. Queue and retry remote requests until acknowledgment or an explicit timeout; prevent duplicate execution and handle sensor sleep, packet loss, resets, and reconnection.
* Provide the user with the start and finish actions, meter-reading inputs and capture acknowledgments described above. A custom web interface may be used if ESPHome's standard web page cannot provide a sufficiently clear guided workflow or diagnostic plots.
* Keep the user informed that sensor actions may wait until the next scheduled check-in and that the sensor remains awake while calibration is active.

## Design Flexibility

If a simpler implementation can meet the intended user experience and reliability requirements, propose it and flag the changes. Do not silently drop sensing, calibration, low-power, persistence, or firmware-update requirements.
