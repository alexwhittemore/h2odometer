// Callbacks the HTTP/OTA server (ota_http.cpp) invokes back into the main
// firmware (main.cpp) during a development session, so the OTA path can keep
// the session alive and checkpoint the meter before it reboots.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// An OTA upload is in progress: push the development-mode idle timeout out so a
// long flash does not end the session mid-transfer (mirrors the ESPHome OTA
// on_begin/on_progress handlers).
void dev_ota_activity(void);

// About to reboot into freshly flashed firmware (a cold start that restores the
// last checkpoint): persist the meter count now so usage since the last
// periodic checkpoint is not lost (mirrors the ESPHome OTA on_end handler).
void dev_ota_before_reboot(void);

#ifdef __cplusplus
}
#endif
