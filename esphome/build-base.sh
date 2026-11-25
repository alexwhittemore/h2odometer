#!/bin/sh
# Builds the base firmware, stamping it with the git commit, and optionally
# uploads it: ./build-base.sh [serial port or IP]
set -eu
project_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
esphome_bin=${ESPHOME_BIN:-$(command -v esphome || echo '/Applications/ESPHome Device Builder.app/Contents/Resources/python/bin/esphome')}
. "$project_dir/git-commit.sh"
commit=$(firmware_git_commit "$project_dir")
printf 'Firmware commit: %s\n' "$commit"
if [ "$#" -gt 0 ]; then
  "$esphome_bin" -s git_commit "$commit" run "$project_dir/base.yaml" --device "$1" --no-logs
else
  "$esphome_bin" -s git_commit "$commit" compile "$project_dir/base.yaml"
fi
