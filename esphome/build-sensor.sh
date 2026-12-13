#!/bin/sh
# ESP-IDF's ULP build cannot handle this workspace's path containing spaces.
# Build in a private temporary directory, then optionally upload to a device.
set -eu
project_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
if [ -n "${ESPHOME_BIN:-}" ]; then
  esphome_bin=$ESPHOME_BIN
elif command -v esphome >/dev/null 2>&1; then
  esphome_bin=$(command -v esphome)
else
  esphome_bin='/Applications/ESPHome Device Builder.app/Contents/Resources/python/bin/esphome'
fi
. "$project_dir/git-commit.sh"
commit=$(firmware_git_commit "$project_dir")
printf 'Firmware commit: %s\n' "$commit"
umask 077
task_dir=$(mktemp -d /tmp/water-sensor-build.XXXXXX)
trap 'rm -rf "$task_dir"' EXIT HUP INT TERM
mkdir "$task_dir/ulp"
cp "$project_dir/sensor.yaml" "$project_dir/secrets.yaml" "$project_dir/meter_algorithm.h" "$project_dir/water_calibration.h" "$project_dir/ulp_calibration.h" "$project_dir/ulp_counter_snapshot.h" "$project_dir/ulp_runtime.h" "$project_dir/mag_plot.h" "$project_dir/battery_filter.h" "$project_dir/firmware_version.h" "$project_dir/development_request.h" "$project_dir/sensor_mode.h" "$project_dir/sx1262_bw500.h" "$project_dir/power_test.h" "$project_dir/version.yaml" "$task_dir/"
cp "$project_dir/ulp/phase_tracker.h" "$project_dir/ulp/auto_cal.h" "$project_dir/ulp/shared_counter.h" "$project_dir/ulp/meter_counter.c" "$task_dir/ulp/"
# POWER_TEST=1 builds the bench power-characterization variant (walks the
# schedule in power_test.h). Default 0 = normal firmware.
power_test=${POWER_TEST:-0}
if [ "$power_test" != "0" ]; then
  printf 'POWER-TEST build: WATER_POWER_TEST=%s\n' "$power_test"
fi
"$esphome_bin" -s git_commit "$commit" -s power_test "$power_test" compile "$task_dir/sensor.yaml"
cp "$task_dir/.esphome/build/water-meter-sensor/build/firmware.ota.bin" "$project_dir/firmware-sensor.ota.bin"
printf 'OTA binary: %s\n' "$project_dir/firmware-sensor.ota.bin"
if [ "$#" -gt 0 ]; then
  "$esphome_bin" -s git_commit "$commit" -s power_test "$power_test" upload "$task_dir/sensor.yaml" --device "$1"
fi
