#include "wifi_dev.h"

#include <cstring>
#include <string.h>  // strlcpy (BSD; newlib provides it in the global namespace)

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

#include "wifi_secrets.h"

#ifndef SOFTAP_SSID
#define SOFTAP_SSID "WaterSensor"
#endif
#ifndef SOFTAP_PASSWORD
#define SOFTAP_PASSWORD "devpass1"
#endif

static const char *TAG = "wifi";

#define STA_GOT_IP BIT0
#define STA_FAILED BIT1
#define STA_MAX_RETRY 3

static EventGroupHandle_t s_events;
static esp_netif_t *s_sta_netif;
static esp_netif_t *s_ap_netif;
static esp_event_handler_instance_t s_any_wifi;
static esp_event_handler_instance_t s_got_ip;
static volatile uint32_t s_ip;
static volatile bool s_connected;
static volatile bool s_softap;
static int s_retry;

static void on_event(void *, esp_event_base_t base, int32_t id, void *data) {
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
    esp_wifi_connect();
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    s_connected = false;
    s_ip = 0;
    if (s_retry < STA_MAX_RETRY) {
      s_retry++;
      esp_wifi_connect();
    } else {
      xEventGroupSetBits(s_events, STA_FAILED);
    }
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    const ip_event_got_ip_t *e = (const ip_event_got_ip_t *)data;
    const uint8_t *o = (const uint8_t *)&e->ip_info.ip.addr;  // network order: o[0] = first octet
    s_ip = ((uint32_t)o[0] << 24) | ((uint32_t)o[1] << 16) | ((uint32_t)o[2] << 8) | o[3];
    s_connected = true;
    s_retry = 0;
    ESP_LOGI(TAG, "joined %s: %u.%u.%u.%u", WIFI_DEV_SSID, o[0], o[1], o[2], o[3]);
    xEventGroupSetBits(s_events, STA_GOT_IP);
  }
}

static void start_softap(void) {
  ESP_LOGW(TAG, "configured network unreachable; starting SoftAP \"%s\"", SOFTAP_SSID);
  esp_wifi_stop();
  s_ap_netif = esp_netif_create_default_wifi_ap();

  wifi_config_t ap = {};
  strlcpy((char *)ap.ap.ssid, SOFTAP_SSID, sizeof ap.ap.ssid);
  ap.ap.ssid_len = std::strlen(SOFTAP_SSID);
  strlcpy((char *)ap.ap.password, SOFTAP_PASSWORD, sizeof ap.ap.password);
  ap.ap.channel = 1;
  ap.ap.max_connection = 4;
  ap.ap.authmode = std::strlen(SOFTAP_PASSWORD) ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;

  esp_wifi_set_mode(WIFI_MODE_AP);
  esp_wifi_set_config(WIFI_IF_AP, &ap);
  esp_wifi_start();
  s_softap = true;
  s_connected = false;
  s_ip = ((uint32_t)192 << 24) | (168 << 16) | (4 << 8) | 1;  // default AP gateway
}

bool wifi_dev_start(void) {
  s_events = xEventGroupCreate();
  s_ip = 0;
  s_connected = false;
  s_softap = false;
  s_retry = 0;

  esp_netif_init();
  if (esp_event_loop_create_default() == ESP_ERR_INVALID_STATE) { /* already created elsewhere */
  }
  s_sta_netif = esp_netif_create_default_wifi_sta();
#ifdef H2O_HOSTNAME
  ESP_ERROR_CHECK(esp_netif_set_hostname(s_sta_netif, H2O_HOSTNAME));
#endif

  wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT();
  if (esp_wifi_init(&ic) != ESP_OK) {
    ESP_LOGE(TAG, "wifi init failed");
    return false;
  }
  esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, nullptr, &s_any_wifi);
  esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, nullptr, &s_got_ip);

  wifi_config_t sta = {};
  strlcpy((char *)sta.sta.ssid, WIFI_DEV_SSID, sizeof sta.sta.ssid);
  strlcpy((char *)sta.sta.password, WIFI_DEV_PASSWORD, sizeof sta.sta.password);
  esp_wifi_set_mode(WIFI_MODE_STA);
  esp_wifi_set_config(WIFI_IF_STA, &sta);
  esp_wifi_start();

  const EventBits_t bits =
      xEventGroupWaitBits(s_events, STA_GOT_IP | STA_FAILED, pdFALSE, pdFALSE, pdMS_TO_TICKS(10000));
  if (!(bits & STA_GOT_IP)) start_softap();
  return true;
}

bool wifi_dev_is_connected(void) { return s_connected; }
bool wifi_dev_is_softap(void) { return s_softap; }
uint32_t wifi_dev_ip(void) { return s_ip; }

void wifi_dev_stop(void) {
  esp_wifi_stop();
  if (s_any_wifi) {
    esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, s_any_wifi);
    s_any_wifi = nullptr;
  }
  if (s_got_ip) {
    esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, s_got_ip);
    s_got_ip = nullptr;
  }
  esp_wifi_deinit();
  if (s_sta_netif) {
    esp_netif_destroy_default_wifi(s_sta_netif);
    s_sta_netif = nullptr;
  }
  if (s_ap_netif) {
    esp_netif_destroy_default_wifi(s_ap_netif);
    s_ap_netif = nullptr;
  }
  if (s_events) {
    vEventGroupDelete(s_events);
    s_events = nullptr;
  }
  s_connected = false;
  s_softap = false;
  s_ip = 0;
}
