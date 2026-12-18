# PPK2 bench procedure

The first procedure is for an isolated V3 bench node with a working ESP-IDF dual-slot OTA layout, rollback enabled, a reachable base, and an antenna. Keep other nodes with the same sensor ID off the air. The test sends reports under the normal V3 identity and will temporarily replace the live status at the base. Do not use this build for metering. It ignores reading commands and suppresses periodic meter checkpoints. The original firmware performs its normal pre-OTA checkpoint.

1. Use a separate build root to avoid mixing artifacts with production. From the project root run the following command.

   ```sh
   POWER_TEST=1 H2O_IDF_BUILD_ROOT=/tmp/h2o-ppk-v3 sensor-idf/build.sh build
   ```

2. Connect PPK2 VOUT and GND to the battery input with correct polarity. Disconnect sensor USB and battery. Install numpy and ppk2-api==0.9.2 in a virtual environment. Create the output directory and choose a fresh name for every capture.

   ```sh
   mkdir -p build/ppk
   python analysis/ppk_capture.py build/ppk/example.raw source 3800 900
   ```

3. Confirm a live load, enable development on the base and verify the sensor's build and slot on its status page. Upload only the application image from the separate build root using the authenticated OTA endpoint. Turn off the development request on the base. Keep the output powered continuously until the sequence finishes and the original application returns. Do not USB-flash this test or update it during its development segment.

4. The first successful LoRa reply confirms the temporary image. Step 0 includes startup. Steps 1–3 are 10 s cycles at full rate. Steps 4–6 use a different LoRa sync word for real receive timeouts. Steps 7–9 force the ULP's one-in-five sampling path and 120 s cadence. Step 10 returns to full rate and starts 50 s of Wi-Fi, OLED and OTA service. At completion the image selects the previous slot and reboots. A non-timer reset after confirmation also requests restoration. If the base is unreachable on initial boot, normal pending-image rollback applies.

5. Verify the original build and slot by briefly requesting development again. Clear that request and wait for ordinary sleep. To finish acquisition early, create an empty file alongside the raw data with the additional suffix `.stop`. The capture utility stops at a whole second, switches source output off and decodes 1 ms mean, minimum and maximum current in mA. The raw stream and instrument metadata are kept separately.

6. Run `python analysis/ppk_cycles.py build/ppk/example.raw.csv` to see candidate wake intervals in milliseconds. Pass groups as `name=first_wake_seconds:cycle_count` using the measured times. The analyzer integrates from wake to wake. Confirm the actual waveform before interpreting threshold crossings. The default 13 mA wake and 110 mA TX thresholds are V3-specific. For another board, inspect its trace before choosing thresholds.

A normal build explicitly sets H2O_POWER_TEST off.

## V4 with LIS2MDL

Use a separate build root and the same 3.8 V source setup. Verify battery polarity, antenna and isolation before enabling power. First install normal V4 0.5.2 over OTA and verify successful reports on the base's /v4 page. The authenticated /tracker response includes tx_attempts, tx_done and replies to distinguish completed transmissions from valid round trips. The base must already support the 42-byte report. The temporary image requires a valid previous OTA slot.

```sh
POWER_TEST=1 H2O_SENSOR=lis2mdl H2O_IDF_BUILD_ROOT=/tmp/h2o-v4-test sensor-idf/build.sh build
```

Upload the resulting V4 app through the V4's authenticated OTA endpoint. Keep the node still. The test requests Wi-Fi shutdown after 30 seconds, continues active sampling with the OLED until at least 95 seconds, then arms the normal 20 Hz interrupt. It uses three 10-second timer sleeps with a different radio sync word to exercise receive timeouts. The SX1276 may still decode these transmissions. Confirm the SX1262's 450 ms receive plateau in the trace. The next timer boot or an unexpected reset after confirmation returns to the previous firmware.

Verify the original slot and build on the V4 status page. Request **Stop Wi-Fi** at the base's /v4 page and allow at least 25 seconds from session start. Keep the board still for at least three normal reports after sleep starts. Integrate from sleep entry to the next sleep entry, including exactly one complete report per interval. The regular firmware randomizes the timer between 115 and 120 seconds. Use [the V4 profile](V4_PPK.md) for analysis windows from the December run. Re-identify the windows for new captures.

## V4 0.6.0 interrupt test

The preceding V4 procedure describes historical 0.5.2. Use base 0.5.0 or newer for 66-byte reports. Verify the antenna, supply isolation and polarity, then use 3.8 V. Start development from the base V4 page and verify the running slot. Use the same POWER_TEST build command above with a valid rollback slot and a reachable base. Keep the node still throughout. The test image forces continuous acquisition through report 4, then permits stillness detection. It deliberately changes X offset after report 6 to exercise the latched interrupt. Look for an early report with the wake count incremented, resumed sampling, and subsequent stillness. At report 9 it returns to the previous image. Verify the version before proceeding.

Install the normal build without POWER_TEST. Record several complete long idle intervals with Wi-Fi off. Include one entire radio exchange per interval. For reproducible analysis see [V4 sleep measurements](V4_SLEEP.md). Preserve the pre-modification LED state in the bench notes and keep the raw files local.

## V4 0.6.3 acquisition-only comparison

The 0.6.3-ppk image replaces the earlier threshold test. Use the same V4
OTA precautions above and keep the board stationary. Record through rollback.
Both arms hold 100 Hz continuous acquisition, including the same history writes.
Reports 1–4 bound three timer intervals. After sending report 4 the app
switches to GPIO3 high-level ULP wake. Reports 4–7 bound three DRDY intervals.
Report 7 triggers rollback. Save the base V4 log before the ring buffer wraps.

Run `python analysis/v4_drdy.py build/drdy/run.raw.csv build/drdy/base.csv`
with NumPy. Trim 200 ms inside each sleep boundary, excluding CPU and radio
bursts. Validate the sample deltas and bus errors before comparing means.
The results cover acquisition alone. This test does not exercise threshold
arming, real flow, or standby. Verify those separately before field deployment.

### December 17, 2026 · V4 0.6.3-ppk at 3.8 V

| ULP trigger | Three window means (mA) | Mean (mA) | Samples between successive reports |
|---|---|---:|---|
| 3.5 ms timer | 1.58418, 1.58435, 1.58916 | 1.58590 | 981, 973, 973 |
| GPIO3 DRDY | 1.53254, 1.53498, 1.54238 | 1.53663 | 984, 1002, 973 |

DRDY saved 49.3 µA (3.11%, 0.187 mW) during acquisition. Each interval
had about 101 current pulses/s above 2 mA in the 1 ms means. There were
no reported bus errors. Report counts include the edges omitted from power
integration. Each window was weighted equally. This single timer-first run
doesn't control for drift or establish a change in whole-day battery life.
The PPK2 captured 86 s in 86.003 s. Local run files are under
`build/drdy/`. Rollback to 0.6.2 in ota_1 was verified.
