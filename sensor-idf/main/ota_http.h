// Tiny HTTP server for development mode: a status page at "/" and a native
// firmware-upload endpoint at "/update" (HTTP Basic auth). Replaces the ESPHome
// web_server + OTA components; the sensor can't speak ESPHome's OTA protocol,
// so a new .bin is pushed with a raw POST, e.g.:
//   curl -u admin:<pass> --data-binary @build/h2o_sensor.bin http://<ip>/update
// which esp_ota_ops writes to the inactive OTA slot and then reboots into.
#pragma once

#include <stdbool.h>
#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

// Start the server. Returns NULL on failure.
httpd_handle_t ota_http_start(void);
bool ota_http_authorized(httpd_req_t *req);

// Stop the server.
void ota_http_stop(httpd_handle_t server);

#ifdef __cplusplus
}
#endif
