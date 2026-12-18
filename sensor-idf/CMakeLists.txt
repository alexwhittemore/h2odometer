# H2ODometer sensor firmware (ESP-IDF). Build with the bundled toolchain:
#   . ./idf-env.sh && idf set-target esp32s3 && idf build
cmake_minimum_required(VERSION 3.16)
# App version shown by esp_app_get_description() (web page); keep in step
# with FW_VERSION in main/main.cpp.
if(H2O_POWER_TEST)
    if(H2O_LIS2MDL)
        set(PROJECT_VER "0.6.3-ppk")
    else()
        set(PROJECT_VER "0.5.4-ppk")
    endif()
elseif(H2O_LIS2MDL)
    set(PROJECT_VER "0.6.3")
else()
    set(PROJECT_VER "0.5.4")
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(h2o_sensor)
