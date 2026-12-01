#include "ci_task.h"

#include <strings.h>

#include <cstring>
#include <mutex>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "network.h"

namespace dm::esp32 {

namespace {

const char *TAG = "ci";

// Largest answer read: the session asks for few items per page, a GitHub runs page is ~40 KB
constexpr size_t MAX_BODY = 160 * 1024;

TaskHandle_t g_task = nullptr;
std::mutex g_mutex;
esp_http_client_handle_t g_client = nullptr;
std::string g_host;  // scheme and host of g_client's connection
std::string g_etag;  // ETag of the current answer (written by the event handler)

esp_err_t on_event(esp_http_client_event_t *event) {
  if (event->event_id == HTTP_EVENT_ON_HEADER && !strcasecmp(event->header_key, "etag")) g_etag = event->header_value;
  return ESP_OK;
}

/**
 * @description "https://api.github.com" from "https://api.github.com/user/repos?…".
 */
std::string host_of(const std::string &url) {
  const size_t scheme = url.find("://");
  const size_t path = url.find('/', scheme == std::string::npos ? 0 : scheme + 3);
  return url.substr(0, path);
}

void drop_client() {
  if (g_client) esp_http_client_cleanup(g_client);
  g_client = nullptr;
  g_host.clear();
}

/**
 * @description One request on the kept connection. Returns false when the connection failed (the caller
 * retries once on a fresh one).
 */
bool request(const std::string &url, const std::vector<std::string> &headers, CiResponse &response) {
  const std::string host = host_of(url);
  if (g_client && host != g_host) drop_client();
  if (!g_client) {
    esp_http_client_config_t config = {};
    config.url = url.c_str();
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.event_handler = on_event;
    config.timeout_ms = 10000;
    config.keep_alive_enable = true;
    // Small buffers stay in internal RAM (allocations under 4 KB): keep them small
    config.buffer_size = 1024;
    config.buffer_size_tx = 768;
    g_client = esp_http_client_init(&config);
    if (!g_client) return false;
    g_host = host;
  } else {
    esp_http_client_set_url(g_client, url.c_str());
  }
  // Headers stay set between requests: drop the conditional one, the next request may not send it
  esp_http_client_delete_header(g_client, "If-None-Match");
  for (const std::string &header : headers) {
    const size_t colon = header.find(':');
    if (colon == std::string::npos) continue;
    const size_t start = header.find_first_not_of(' ', colon + 1);
    const std::string value = start == std::string::npos ? "" : header.substr(start);
    esp_http_client_set_header(g_client, header.substr(0, colon).c_str(), value.c_str());
  }
  g_etag.clear();
  if (esp_http_client_open(g_client, 0) != ESP_OK) return false;
  if (esp_http_client_fetch_headers(g_client) < 0) return false;
  response.status = esp_http_client_get_status_code(g_client);
  // Past 4 KB the allocation lands in PSRAM: growing from small sizes would take internal RAM
  response.body.reserve(16 * 1024);
  char chunk[1024];
  int n;
  bool too_big = false;
  while ((n = esp_http_client_read(g_client, chunk, sizeof chunk)) > 0) {
    if (response.body.size() + n > MAX_BODY) too_big = true;
    else response.body.append(chunk, n);
  }
  if (n < 0 || !esp_http_client_is_complete_data_received(g_client)) drop_client();
  if (too_big) {
    ESP_LOGW(TAG, "answer too large: %s", url.substr(0, url.find('?')).c_str());
    response.status = 0;
    response.body.clear();
  }
  response.etag = g_etag;
  return true;
}

void task(void *arg) {
  auto *session = static_cast<CiSession *>(arg);
  while (true) {
    network_wait_online(portMAX_DELAY);
    const int wait = session->poll();
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait * 1000));
  }
}

}  // namespace

CiResponse ci_http_get(const std::string &url, const std::vector<std::string> &headers) {
  std::lock_guard<std::mutex> lock(g_mutex);
  CiResponse response;
  if (!request(url, headers, response)) {
    // The kept connection may have been closed by the server: once more on a new one
    drop_client();
    response = {};
    if (!request(url, headers, response)) {
      drop_client();
      ESP_LOGW(TAG, "GET %s failed", url.substr(0, url.find('?')).c_str());
      return {};
    }
  }
  return response;
}

void ci_start(CiSession &session) {
  if (g_task) return;
  // Stack in PSRAM: internal RAM is what Wi-Fi and the HTTP server need, and this task never touches the
  // flash (allowed by CONFIG_SPIRAM_ALLOW_STACK_EXTERNAL_MEMORY). TLS runs here: mbedTLS needs the room.
  xTaskCreatePinnedToCoreWithCaps(task, "dm_ci", 10240, &session, 3, &g_task, tskNO_AFFINITY, MALLOC_CAP_SPIRAM);
}

void ci_wake() {
  if (g_task) xTaskNotifyGive(g_task);
}

}  // namespace dm::esp32
