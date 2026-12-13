# H2ODometer sensor firmware (ESP-IDF). Build with the bundled toolchain:
#   . ./idf-env.sh && idf set-target esp32s3 && idf build
cmake_minimum_required(VERSION 3.16)
# App version shown by esp_app_get_description() (web page); keep in step
# with FW_VERSION in main/main.cpp.
set(PROJECT_VER "0.5.0")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(h2o_sensor)
