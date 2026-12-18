if(H2O_LIS2MDL)
    idf_component_register(SRCS "lis2mdl.cpp" "ssd1306.c" "wifi_dev.cpp" "ota_http.cpp" "sx1262.c"
        REQUIRES ulp driver esp_driver_tsens esp_timer esp_wifi esp_netif esp_event esp_http_server app_update nvs_flash mbedtls)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE H2O_HOSTNAME="water-sensor-v4")
    if(H2O_POWER_TEST)
        target_compile_definitions(${COMPONENT_LIB} PRIVATE H2O_POWER_TEST=1)
    endif()
    ulp_embed_binary(ulp_lis_main "lis_ulp.c" "lis2mdl.cpp")
    return()
endif()

# The portable shared headers (compact protocol, meter/calibration core, ULP
# CPU-side driver) live in ../../esphome and are reused verbatim here, so the
# ESP-IDF sensor and the ESPHome base stay byte-for-byte compatible. A dedicated
# shared/ dir is a later cleanup.
idf_component_register(
    SRCS "main.cpp" "sx1262.c"
         # Development mode (Wi-Fi + web/OTA + OLED), gated on a dev request.
         "wifi_dev.cpp" "ota_http.cpp" "ssd1306.c"
    INCLUDE_DIRS "."
    # ulp: the RISC-V coprocessor + its RTC-I2C driver (CPU side).
    # esp_hw_support: esp_rtc_get_time_us (RTC clock across deep sleep).
    # esp_wifi/esp_netif/esp_event: development-mode Wi-Fi (STA + SoftAP).
    # esp_http_server + app_update: the dev web page and native OTA upload.
    # mbedtls: base64 for the OTA endpoint's HTTP Basic auth.
    REQUIRES driver esp_driver_tsens esp_timer nvs_flash ulp esp_hw_support
             esp_wifi esp_netif esp_event esp_http_server app_update mbedtls
)
target_include_directories(${COMPONENT_LIB} PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/../../esphome"
    "${CMAKE_CURRENT_LIST_DIR}/../../esphome/ulp")
# The shared headers were authored under ESPHome's warning flags; silence the
# ones ESP-IDF's -Werror=all would otherwise turn into build failures (GCC's
# misleading-indentation on the compact one-line guards; the RTC-retained
# "defined but not used" statics that only some builds reference).
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-misleading-indentation -Wno-unused-variable)

# Build ulp/meter_counter.c for the ULP RISC-V core and embed it. The app name
# "ulp_main" makes the generated header "ulp_main.h" and exports each ULP global
# as ulp_<name> (ulp_counter, ulp_counter_busy), which ulp_runtime.h expects.
# The ULP source's quote-includes ("shared_counter.h", "phase_tracker.h",
# "auto_cal.h") resolve next to it in esphome/ulp/, so no extra ULP include dir
# is needed; the ULP-side RTC-I2C headers come from the ulp component.
set(ulp_app_name ulp_main)
set(ulp_sources "${CMAKE_CURRENT_LIST_DIR}/../../esphome/ulp/meter_counter.c")
set(ulp_exp_dep_srcs "main.cpp")
ulp_embed_binary(${ulp_app_name} "${ulp_sources}" "${ulp_exp_dep_srcs}")

if(H2O_POWER_TEST)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE H2O_POWER_TEST=1)
endif()
