#include "release_check.h"
#include "config.h"
#include <Arduino.h>
#include <ArduinoJson.h>
#include <WiFi.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <time.h>

namespace release_check {
namespace {
QueueHandle_t results = nullptr;
constexpr char feed[] = "https://wangdashuai888.github.io/skyattitude/update.json";

bool parseVersion(const char *text, unsigned (&parts)[3]) {
    if (!text) return false;
    for (int i = 0; i < 3; ++i) {
        unsigned value = 0;
        unsigned digits = 0;
        while (*text >= '0' && *text <= '9') {
            if (++digits > 5) return false;
            value = value * 10 + (*text++ - '0');
        }
        if (digits == 0 || *text++ != (i == 2 ? '\0' : '.')) return false;
        parts[i] = value;
    }
    return true;
}

Result check() {
    Result out{Status::Unavailable, {}};
    esp_http_client_config_t config{};
    config.url = feed;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.timeout_ms = 5000;
    config.disable_auto_redirect = true;
    auto client = esp_http_client_init(&config);
    if (!client) return out;
    char body[256];
    int size = 0;
    bool complete = false;
    if (esp_http_client_open(client, 0) == ESP_OK) {
        const int64_t length = esp_http_client_fetch_headers(client);
        if (length > 0 && length < sizeof(body) && esp_http_client_get_status_code(client) == 200) {
            size = esp_http_client_read_response(client, body, static_cast<int>(length));
            complete = size == length && esp_http_client_is_complete_data_received(client);
        }
    }
    esp_http_client_cleanup(client);
    if (!complete) return out;

    JsonDocument doc;
    if (deserializeJson(doc, body, size) || doc["schema"] != 1 ||
        doc["target"] != "esp32-s3-amoled-175") return out;
    const char *version = doc["version"].as<const char *>();
    unsigned remote[3], local[3];
    if (!parseVersion(version, remote) || !parseVersion(FW_VERSION, local)) return out;
    out.status = Status::Current;
    for (int i = 0; i < 3; ++i) {
        if (remote[i] == local[i]) continue;
        if (remote[i] > local[i]) out.status = Status::Available;
        break;
    }
    snprintf(out.version, sizeof(out.version), "%s", version);
    return out;
}

void worker(void *) {
    configTime(0, 0, "time.cloudflare.com", "pool.ntp.org");
    for (;;) {
        uint32_t nextCheckMs = 15000;
        if (WiFi.status() == WL_CONNECTED && time(nullptr) > 1700000000) {
            const Result latest = check();
            xQueueOverwrite(results, &latest);
            nextCheckMs = latest.status == Status::Unavailable ? 300000 : 21600000;
        }
        vTaskDelay(pdMS_TO_TICKS(nextCheckMs));
    }
}
}

void start() {
    if (results) return;
    results = xQueueCreate(1, sizeof(Result));
    if (results && xTaskCreate(worker, "release-check", 8192, nullptr, 1, nullptr) != pdPASS) {
        vQueueDelete(results);
        results = nullptr;
    }
}

Result result() {
    Result latest;
    if (results) xQueuePeek(results, &latest, 0);
    return latest;
}
}
