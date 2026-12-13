#!/bin/sh
# Activate the ESP-IDF 5.5 toolchain that ESPHome already downloaded, without a
# separate multi-GB ESP-IDF install. ESPHome's cache uses a non-standard layout
# (penvs/, versioned tools/) that the stock export.sh can't parse, so we compose
# the environment by hand. Source this: `. ./idf-env.sh`.
C="$HOME/Library/Caches/esphome/idf"
IDF_VER=5.5.6
TC=esp-14.2.0_20260121  # bundled with IDF 5.5

export IDF_PATH="$C/frameworks/$IDF_VER"
export IDF_TOOLS_PATH="$C"
export IDF_PYTHON_ENV_PATH="$C/penvs/$IDF_VER"

_rom=$(ls -d "$C"/tools/esp-rom-elfs/* 2>/dev/null | head -1)
export ESP_ROM_ELF_DIR="$_rom"  # for gdbinit generation
_cmake=$(dirname "$(find "$C/tools/cmake" -name cmake -type f 2>/dev/null | head -1)")
_ninja=$(dirname "$(find "$C/tools/ninja" -name ninja -type f 2>/dev/null | head -1)")
export PATH="$C/tools/xtensa-esp-elf/$TC/xtensa-esp-elf/bin:$C/tools/riscv32-esp-elf/$TC/riscv32-esp-elf/bin:$_cmake:$_ninja:$_rom:$IDF_PYTHON_ENV_PATH/bin:$PATH"

# idf.py is a thin wrapper; run it through the IDF venv python.
idf() { "$IDF_PYTHON_ENV_PATH/bin/python" "$IDF_PATH/tools/idf.py" "$@"; }
