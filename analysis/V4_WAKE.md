# V4 wake timing bench log · December 17, 2026

The PPK2 uses the same 3.8 V source wiring as the previous run. No extra probes. The measured interval starts when the board current rises and ends at the LoRa TX current step. It includes both boot and application work. No direct timestamp for app entry is available.

## 1. Bootloader validation

The deployed HTTP OTA handler only updates one application slot. Skipping image validation on deep-sleep wake requires flashing a different bootloader. The installed bootloader was left intact for sections 1–3. Section 4 replaced it later. To measure the size-dependent part of startup, compare two temporary builds with identical execution paths, one containing an extra 512 KiB of mapped read-only data. This cannot measure fixed bootloader overhead or directly measure the skip-validation option.

## Control and test conditions

Each application runs in the inactive OTA slot and rolls back to normal 0.6.0. A 4.5 s deep-sleep timer accelerates sampling of independent wakes. The first timed wake follows initial acquisition and arms EXT1. For the primary results, exclude that wake, the cold boot, Wi-Fi sessions and the final rollback wake. All variants retain the same packet, +5 dBm setting and temperature measurements.

* Control is 915,568 bytes and uses INFO application logging.
* Size test is 1,439,856 bytes. The difference is exactly 524,288 bytes.
* Logging test is 915,568 bytes. Application default changes from INFO to WARN, keeping compiled maximum INFO. Bootloader remains unchanged.
* Radio test is 915,664 bytes with WARN logging. Odd report sequences from 3 use shorter delays. Even ones use the standard delays. Reset pulse changes from 2 ms to 200 µs, post-reset wait from 5 ms to 500 µs and post-calibration wait from 5 ms to 50 µs. BUSY polling, full calibration and TCXO settings stay in place.

### First observations

Control repeats the prior 366 ms timing within 1 ms. With 512 KiB more mapped data the first steady wakes took 460 ms. Additional image bytes cost roughly 93 ms per 512 KiB on this installation. Applying that slope to the entire original application gives a scale of roughly 160 ms. Some segments must still be copied at startup. This extrapolation is neither a measured saving nor a guarantee. The direct A/B needs a matching bootloader and application built with CONFIG_BOOTLOADER_SKIP_VALIDATE_IN_DEEP_SLEEP, followed by the same timed wakes. The option trades away image integrity checks on these wakes. Keep normal power-on and OTA verification enabled.

## 2. Application logging

The first steady WARN wake was 254 ms versus 366–367 ms with INFO. Changing the runtime default retains the radio, battery, ULP, OTA and both temperature paths. No serial wiring or serial log capture was used. The timing difference includes time spent formatting, emitting and waiting on startup logs. It cannot be attributed to any one log message.

## 3. SX1262 initialization

Compare adjacent short/standard pairs under WARN. Every pair uses the same firmware, so flash verification and compiled code size are identical. Test the finite startup waits only. Keeping the radio powered for warm-start retention would also change long-duration sleep current and needs a separate assessment.

Five shortened waits averaged 248.4 ms before TX against 253.8 ms on the five neighboring standard waits. The V4 log showed every report through sequence 13 and the receive phase stayed around 27–28 ms. The five pairs saved 5–6 ms each, well below the 11.25 ms nominal reduction in fixed waits. BUSY synchronization is a plausible explanation. The trace does not identify the individual wait states. This short run does not establish a safe timing margin at other temperatures or battery voltages.

## Measured results

| Test | Time before TX, ms | Charge before TX, mC | Entire wake, mC |
|---|---:|---:|---:|
| INFO control | 366.8 | 17.86 | 34.01 |
| INFO plus 512 KiB | 460.0 | 22.54 | 38.74 |
| WARN, same application size as control | 254.0 | 12.25 | 28.39 |
| WARN, alternating build, standard waits | 253.8 | 12.22 | 28.38 |
| WARN, alternating build, shorter waits | 248.4 | 11.90 | 28.06 |

**Recommendation.** Use WARN as the application default in the next production candidate. It saved 112.8 ms and 5.62 mC per check-in, about 16.5% of the whole wake. Keep conservative radio delays unless testing across supply and temperature justifies a further 0.32 mC per wake. WARN is now the default. The bootloader change was later measured directly in section 4, using an OTA-installed bootloader.

The application tests ran in a scratch build tree. Normal 0.6.0 automatically returned after the final test. The next normal timer wake took 365 ms before TX and the base received the idle report. PPK2 source output was then switched off. Production settings were left unchanged.

## 4. Skip-validation bootloader (measured over OTA, December 17)

The user approved replacing the V4's only second-stage bootloader over Wi-Fi. A temporary helper app (0.6.1-bench: WARN logging, the 4.5 s bench timer, the skip-validation app config) added three authenticated endpoints. One reads flash 0x0–0x9000, one replaces the bootloader and one restarts. The replace handler would only write when:

* flash encryption and secure boot were off,
* the running app was already marked valid,
* the caller supplied the SHA-256 of the current 0x0–0x5000 region and it matched, and
* the new image had the same flash mode, size and frequency header bytes.

It wrote through ESP-IDF's staged bootloader update, compared the written bytes with the payload and was set up to restore the saved original if verification failed. The host checked again after the write by reading the region back.

* Original bootloader: 18,736 B, saved to `build/fastboot/original-region.bin` (full 0x0–0x9000 region including the partition table). Header `e903023f…`.
* New bootloader: 19,040 B, ESP-IDF 5.5.6, `CONFIG_BOOTLOADER_SKIP_VALIDATE_IN_DEEP_SLEEP=y`, SHA-256 `6853120c…a2a7fa`. The read-back matched byte for byte. The partition table was unchanged.
* A clean rebuild from the repo (`H2O_SENSOR=lis2mdl ./build.sh build`) reproduces the bootloader. Only the build timestamp and image hash differ.

The A/B uses the same helper image on both bootloaders in one 927 s capture (`build/fastboot/run.raw.csv`, events in `build/fastboot/events.txt`):

| Configuration | Wakes | Time before TX, ms | Charge before TX, mC | Entire wake, mC |
|---|---:|---:|---:|---:|
| Helper, original bootloader | 14 | 257.3 (257–258) | 12.38 | 28.56 |
| Helper, skip-validation bootloader | 13 | 84.9 (84–85) | 3.58 | 19.74 |

**Skipping validation on deep-sleep wakes saved 172 ms and 8.8 mC per wake.** That is larger than the ~160 ms extrapolated from the padding test in section 1. Validation was the largest single part of the wake. Power-on, software reset and OTA boots still validate in full. A software restart and a fresh OTA image were both seen to boot normally on the new bootloader.

### Production 0.6.1 on the new bootloader

Production 0.6.1 (WARN default, original radio timings, skip-validation app config) was then installed over OTA. Three settled ~2-minute idle cycles, 558–910 s:

| Metric | 0.6.0 (V4_SLEEP.md) | 0.6.1 + new bootloader |
|---|---:|---:|
| Idle report wake | 449 ms, 34.0 mC | 167 ms, 19.77 mC |
| Wake to TX | 366 ms | 85 ms |
| Mean between reports | 209 µA | 209 µA |
| **Idle mean including reports** | **0.498 mA** | **0.378 mA** |

All three cycles were within 0.005 mA of each other. Transmission (54 ms, 14.4 mC) is now about 73% of each report wake. Further gains have to come from the radio exchange itself, from transmitting less often, or from the 209 µA standby floor.

The full-rate figure was not re-measured. Applying the measured 14.2 mC saving to its ~10 s report cadence moves the earlier 5.00 mA to about **3.6 mA (estimate)**. With one full-rate hour per day, daily use is ~12.3 mAh, so a 3 Ah cell lasts about **195–244 days** (80–100% usable), up from 146–182.

### Build and recovery notes

* `build.sh` now builds LIS2MDL with `CONFIG_BOOTLOADER_SKIP_VALIDATE_IN_DEEP_SLEEP=y` by default, matching the bootloader now on the V4. The app setting also reserves the bootloader's RTC retain-memory block, so app and bootloader must agree. `H2O_FAST_WAKE=0` builds for a V4 still on the original bootloader. The MMC5983MA build is unchanged.
* To go back, write `original-region.bin` (first 0x5000 bytes) at 0x0 over USB with esptool, or reuse the helper's replace path with the roles swapped.
* Trade-off: on deep-sleep wakes a flash corruption in the app will not be caught before it runs. A full boot still validates, and app rollback is unchanged.

[Bootloader A/B measurements](v4_fastboot.csv) · [Analysis script](v4_fastboot.py)

### Reproduction and trace boundaries

The 245 s run used 100 ksample/s reduced to 1 ms means. The first continuous interval above 13 mA lasting at least 100 ms marks a wake. The TX step is above 170 mA for at least 25 ms. Times have 1 ms resolution. Decimal values summarize five wakes each. Absolute current accuracy is unverified. PPK2 reported Calibrated = 0. The 4.5 s bench timer means current averaged over this complete capture would not be representative of deployment.

[Individual measurements](v4_wake.csv) · [Analysis script](v4_wake.py) · [Production profile](V4_SLEEP.md)

The script uses the local capture at `build/wake/run.raw.csv` and the four OTA completion times in seconds. In each test, sequence 2 is the first timed wake and sequence 3 is the first included wake. Sequences 3–7 are included for the first three tests and 3–12 for the paired radio test. Do not use those fixed time boundaries on another capture.
