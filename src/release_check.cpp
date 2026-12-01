#include "release_check.h"
#include "config.h"
#include "firmware_upload.h"
#include <Arduino.h>
#include <ArduinoJson.h>
#include <WiFi.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>
#include <atomic>
#include <time.h>

namespace release_check {
namespace {
QueueHandle_t results = nullptr;
QueueHandle_t installRequests = nullptr;
TaskHandle_t workerTask = nullptr;
std::atomic<Install> installState{Install::Idle};
constexpr char feed[] = "https://wangdashuai888.github.io/skyattitude/update.json";
constexpr char firmware[] = "https://wangdashuai888.github.io/skyattitude/firmware.bin";

esp_http_client_handle_t httpsClient(const char *url) {
    esp_http_client_config_t config{};
    config.url = url;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.timeout_ms = 5000;
    config.disable_auto_redirect = true;
    return esp_http_client_init(&config);
}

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
    Result out;
    out.status = Status::Unavailable;
    auto client = httpsClient(feed);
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
    const char *hash = doc["sha256"].as<const char *>();
    if (hash && strlen(hash) == 64 && strspn(hash, "0123456789abcdef") == 64)
        memcpy(out.sha256, hash, sizeof(out.sha256));
    return out;
}

bool download(esp_http_client_handle_t client, const char *expectedHash) {
    if (esp_http_client_open(client, 0) != ESP_OK) return false;
    const int64_t length = esp_http_client_fetch_headers(client);
    const auto *slot = esp_ota_get_next_update_partition(nullptr);
    if (esp_http_client_get_status_code(client) != 200 || !slot ||
        length < 288 || length > slot->size) return false;

    uint8_t buffer[1024];
    const int first = esp_http_client_read_response(client, reinterpret_cast<char *>(buffer), 288);
    if (first != 288 || !firmware_upload::applicationPrefix(buffer, first)) return false;
    esp_ota_handle_t ota;
    if (esp_ota_begin(slot, OTA_WITH_SEQUENTIAL_WRITES, &ota) != ESP_OK) return false;

    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    bool ok = mbedtls_sha256_starts(&sha, 0) == 0;
    int count = first, remaining = static_cast<int>(length);
    const uint32_t started = millis();
    while (ok) {
        ok = mbedtls_sha256_update(&sha, buffer, count) == 0 &&
             esp_ota_write(ota, buffer, count) == ESP_OK;
        remaining -= count;
        if (!ok || remaining == 0) break;
        if (millis() - started >= 180000) { ok = false; break; }
        const int capacity = sizeof(buffer);
        count = esp_http_client_read(client, reinterpret_cast<char *>(buffer),
                                     remaining < capacity ? remaining : capacity);
        ok = count > 0;
    }
    uint8_t digest[32];
    ok = ok && remaining == 0 && esp_http_client_is_complete_data_received(client) &&
         mbedtls_sha256_finish(&sha, digest) == 0;
    mbedtls_sha256_free(&sha);
    if (ok) {
        char hex[65];
        for (size_t i = 0; i < sizeof(digest); ++i) snprintf(hex + i * 2, 3, "%02x", digest[i]);
        ok = strcmp(hex, expectedHash) == 0;
    }
    if (!ok) {
        esp_ota_abort(ota);
        return false;
    }
    return esp_ota_end(ota) == ESP_OK && esp_ota_set_boot_partition(slot) == ESP_OK;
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
        while (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(nextCheckMs))) {
            Result request;
            if (xQueueReceive(installRequests, &request, 0) != pdTRUE) continue;
            auto client = httpsClient(firmware);
            const bool ok = client && download(client, request.sha256);
            if (client) esp_http_client_cleanup(client);
            installState = ok ? Install::Restarting : Install::Failed;
            if (!ok) break; // Refresh the release hash before offering a retry.
        }
    }
}
}

void start() {
    if (workerTask) return;
    results = xQueueCreate(1, sizeof(Result));
    installRequests = xQueueCreate(1, sizeof(Result));
    if (results && installRequests &&
        xTaskCreate(worker, "release-check", 8192, nullptr, 1, &workerTask) == pdPASS) return;
    if (results) vQueueDelete(results);
    if (installRequests) vQueueDelete(installRequests);
    results = nullptr;
    installRequests = nullptr;
    workerTask = nullptr;
}

Result result() {
    Result latest;
    if (results) xQueuePeek(results, &latest, 0);
    return latest;
}

bool requestInstall(const char *version) {
    const Result latest = result();
    const auto state = installState.load();
    if (!workerTask || state == Install::Running || state == Install::Restarting ||
        latest.status != Status::Available || !latest.sha256[0] ||
        strcmp(version, latest.version) != 0) return false;
    installState = Install::Running;
    xQueueOverwrite(installRequests, &latest);
    xTaskNotifyGive(workerTask);
    return true;
}

Install installStatus() { return installState.load(); }
}
