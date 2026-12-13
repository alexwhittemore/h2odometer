// Wi-Fi for development mode: join the configured network, and if it is out of
// range (the usual case at the meter) fall back to a "WaterSensor" SoftAP so a
// laptop can still reach the web/OTA server. Only ever up while the sensor is
// awake in development mode; torn down when the session ends.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Bring up Wi-Fi: try the configured STA network for ~10 s, else start the
// SoftAP. Blocks until one is up. Returns false only on a hard init failure.
bool wifi_dev_start(void);

// True once joined to the configured network with an IP (SENSOR_MODE_DEV_WIFI);
// false while still joining or running as the SoftAP (SENSOR_MODE_DEV_STARTING).
bool wifi_dev_is_connected(void);

// Running as the SoftAP fallback (the configured network was unreachable).
bool wifi_dev_is_softap(void);

// Current IPv4 as (a<<24)|(b<<16)|(c<<8)|d, matching the protocol's ip field
// (ih<<16 | il). The STA address when connected, else the SoftAP gateway.
uint32_t wifi_dev_ip(void);

// Tear Wi-Fi down and release the radio.
void wifi_dev_stop(void);

#ifdef __cplusplus
}
#endif
