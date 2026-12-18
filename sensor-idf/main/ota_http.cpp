#include "ota_http.h"

#include <cstdio>
#include <cstring>

#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"

#include "dev_hooks.h"
#include "wifi_dev.h"
#include "wifi_secrets.h"

#ifndef OTA_HTTP_USER
#define OTA_HTTP_USER "admin"
#endif
#ifndef OTA_HTTP_PASSWORD
#define OTA_HTTP_PASSWORD "devpass1"
#endif

static const char *TAG = "ota";

// Precomputed "Basic base64(user:pass)" expected in the Authorization header.
static char s_expected_auth[128];

static void build_expected_auth(void) {
  char creds[96];
  const int n = std::snprintf(creds, sizeof creds, "%s:%s", OTA_HTTP_USER, OTA_HTTP_PASSWORD);
  unsigned char b64[128];
  size_t olen = 0;
  if (mbedtls_base64_encode(b64, sizeof b64, &olen, (const unsigned char *)creds, n) == 0)
    std::snprintf(s_expected_auth, sizeof s_expected_auth, "Basic %.*s", (int)olen, b64);
  else
    s_expected_auth[0] = '\0';
}

bool ota_http_authorized(httpd_req_t *req) {
  char hdr[160];
  if (httpd_req_get_hdr_value_str(req, "Authorization", hdr, sizeof hdr) != ESP_OK) return false;
  return s_expected_auth[0] && std::strcmp(hdr, s_expected_auth) == 0;
}

static esp_err_t require_auth(httpd_req_t *req) {
  httpd_resp_set_status(req, "401 Unauthorized");
  httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"H2ODometer\"");
  httpd_resp_sendstr(req, "Authentication required.\n");
  return ESP_OK;
}

static esp_err_t root_get(httpd_req_t *req) {
  const esp_app_desc_t *app = esp_app_get_description();
  const esp_partition_t *running = esp_ota_get_running_partition();
  char ip[16];
  const uint32_t a = wifi_dev_ip();
  if (a) std::snprintf(ip, sizeof ip, "%u.%u.%u.%u", (unsigned)(a >> 24), (unsigned)(a >> 16 & 255),
                       (unsigned)(a >> 8 & 255), (unsigned)(a & 255));
  else std::snprintf(ip, sizeof ip, "192.168.4.1");  // SoftAP fallback address
  char body[896];
  std::snprintf(
      body, sizeof body,
      "<!doctype html><meta name=viewport content=\"width=device-width,initial-scale=1\">"
      "<title>H2ODometer sensor</title>"
      "<h2>H2ODometer sensor &mdash; development mode</h2>"
#ifdef H2O_HOSTNAME
      "<p>" H2O_HOSTNAME " &middot; LIS2MDL &middot; <a href='/field.csv'>XYZ capture</a>"
      " &middot; <a href='/tracker'>Test counter</a></p>"
#endif
      "<p>Firmware: <b>%s</b><br>Built: %s %s<br>Running slot: %s<br>Free heap: %u B</p>"
      "<h3>Over-the-air update</h3>"
      "<p>POST a firmware image to <code>/update</code> (Basic auth):</p>"
      "<pre>curl -u %s:&lt;pass&gt; --data-binary @build/h2o_sensor.bin \\\n"
      "     http://%s/update</pre>",
      app->version, app->date, app->time, running ? running->label : "?",
      (unsigned)esp_get_free_heap_size(), OTA_HTTP_USER, ip);
  httpd_resp_set_type(req, "text/html");
  httpd_resp_send(req, body, HTTPD_RESP_USE_STRLEN);
  return ESP_OK;
}

static esp_err_t update_post(httpd_req_t *req) {
  if (!ota_http_authorized(req)) return require_auth(req);

  const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
  if (!part) {
    httpd_resp_set_status(req, "500 Internal Server Error");
    httpd_resp_sendstr(req, "no OTA partition\n");
    return ESP_OK;
  }
  if (!req->content_len || req->content_len > part->size)
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid firmware size");
  dev_ota_activity();
  ESP_LOGW(TAG, "OTA start -> %s (%d bytes)", part->label, req->content_len);

  esp_ota_handle_t handle = 0;
  if (esp_ota_begin(part, OTA_SIZE_UNKNOWN, &handle) != ESP_OK) {
    httpd_resp_set_status(req, "500 Internal Server Error");
    httpd_resp_sendstr(req, "esp_ota_begin failed\n");
    return ESP_OK;
  }

  char buf[1024];
  int remaining = req->content_len;
  bool ok = true;
  while (remaining > 0) {
    const int want = remaining < (int)sizeof buf ? remaining : (int)sizeof buf;
    const int r = httpd_req_recv(req, buf, want);
    if (r <= 0) {
      ok = false;
      break;
    }
    if (esp_ota_write(handle, buf, r) != ESP_OK) {
      ok = false;
      break;
    }
    remaining -= r;
    dev_ota_activity();  // keep the dev session alive across a long flash
  }

  if (!ok) {
    esp_ota_abort(handle);
    ESP_LOGE(TAG, "OTA receive/write failed");
    httpd_resp_set_status(req, "400 Bad Request");
    httpd_resp_sendstr(req, "OTA failed (receive/write)\n");
    return ESP_OK;
  }
  if (esp_ota_end(handle) != ESP_OK) {  // image verification (magic/signature)
    ESP_LOGE(TAG, "OTA verify failed");
    httpd_resp_set_status(req, "400 Bad Request");
    httpd_resp_sendstr(req, "OTA failed (verify)\n");
    return ESP_OK;
  }
  if (esp_ota_set_boot_partition(part) != ESP_OK) {
    httpd_resp_set_status(req, "500 Internal Server Error");
    httpd_resp_sendstr(req, "set_boot_partition failed\n");
    return ESP_OK;
  }

  httpd_resp_sendstr(req, "OK, rebooting into new firmware.\n");
  ESP_LOGW(TAG, "OTA ok; rebooting into %s", part->label);
  dev_ota_before_reboot();  // checkpoint the meter before the reboot
  vTaskDelay(pdMS_TO_TICKS(500));
  esp_restart();
  return ESP_OK;  // unreached
}

httpd_handle_t ota_http_start(void) {
  build_expected_auth();
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.stack_size = 8192;        // OTA flash writes need headroom
  cfg.recv_wait_timeout = 20;   // a slow upload must not drop the socket
  cfg.lru_purge_enable = true;
  httpd_handle_t server = NULL;
  if (httpd_start(&server, &cfg) != ESP_OK) {
    ESP_LOGE(TAG, "httpd_start failed");
    return NULL;
  }
  const httpd_uri_t root = {.uri = "/", .method = HTTP_GET, .handler = root_get, .user_ctx = NULL};
  const httpd_uri_t update = {.uri = "/update", .method = HTTP_POST, .handler = update_post, .user_ctx = NULL};
  httpd_register_uri_handler(server, &root);
  httpd_register_uri_handler(server, &update);
  ESP_LOGI(TAG, "web/OTA server up on :80");
  return server;
}

void ota_http_stop(httpd_handle_t server) {
  if (server) httpd_stop(server);
}
