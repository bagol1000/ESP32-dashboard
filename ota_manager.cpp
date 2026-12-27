#include <Arduino.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <Update.h>
#include <ArduinoJson.h>
#include <cstdio>
#include <cstring>
#include <cctype>
#include "esp_ota_ops.h"
#include "esp_heap_caps.h"
#include "mbedtls/sha256.h"
#include "ota_manager.h"
#include "api_server.h"
#include "net_config.h"
#include "ui_common.h"
#include "ui_overlay.h"
#include "lvgl_port.h"

static SemaphoreHandle_t s_ota_mux = NULL;
static OtaStatus         s_status;
static bool              s_task_running = false;

static void lock_ota()   { if (s_ota_mux) xSemaphoreTake(s_ota_mux, portMAX_DELAY); }
static void unlock_ota() { if (s_ota_mux) xSemaphoreGive(s_ota_mux); }

static void set_lcd_ota(const char* phase, uint8_t pct) {
    if (example_lvgl_lock(300)) {
        ui_overlay_show_ota(phase, pct);
        example_lvgl_unlock();
    }
}

static void clear_lcd_ota() {
    if (example_lvgl_lock(300)) {
        ui_overlay_clear();
        example_lvgl_unlock();
    }
}

// Compare dotted numeric versions ("6.6" vs "6.10" -> -1, "6.7" vs "6.6" -> +1)
static int cmp_semver(const char* a, const char* b) {
    int a1 = 0, a2 = 0, a3 = 0;
    int b1 = 0, b2 = 0, b3 = 0;
    if (a) sscanf(a, "%d.%d.%d", &a1, &a2, &a3);
    if (b) sscanf(b, "%d.%d.%d", &b1, &b2, &b3);
    if (a1 != b1) return (a1 > b1) ? 1 : -1;
    if (a2 != b2) return (a2 > b2) ? 1 : -1;
    if (a3 != b3) return (a3 > b3) ? 1 : -1;
    return 0;
}

const char* ota_state_name(OtaState st) {
    switch (st) {
        case OTA_CHECKING:    return "checking";
        case OTA_DOWNLOADING: return "downloading";
        case OTA_VERIFYING:   return "verifying";
        case OTA_FLASHING:    return "flashing";
        case OTA_DONE:        return "done";
        case OTA_ERROR:       return "error";
        default:              return "idle";
    }
}

void ota_manager_init() {
    if (!s_ota_mux) s_ota_mux = xSemaphoreCreateMutex();

    // Confirm this boot succeeded so ESP32 bootloader cancels automatic rollback
    esp_ota_mark_app_valid_cancel_rollback();

    const esp_partition_t* next_part = esp_ota_get_next_update_partition(NULL);

    lock_ota();
    memset(&s_status, 0, sizeof(s_status));
    s_status.state       = OTA_IDLE;
    s_status.ota_capable = (next_part != NULL);
    strncpy(s_status.current_ver, FIRMWARE_VER, sizeof(s_status.current_ver) - 1);
    unlock_ota();

    if (DBG) {
        Serial.printf("[OTA] Init: ver=%s ota_capable=%d next_slot=%s (%lu KB)\n",
                      FIRMWARE_VER, (int)(next_part != NULL),
                      next_part ? next_part->label : "none",
                      next_part ? (unsigned long)(next_part->size / 1024UL) : 0UL);
    }
}

bool ota_manager_is_active() {
    lock_ota();
    const bool act = s_task_running ||
                     s_status.state == OTA_DOWNLOADING ||
                     s_status.state == OTA_VERIFYING ||
                     s_status.state == OTA_FLASHING;
    unlock_ota();
    return act;
}

bool ota_manager_is_capable() {
    lock_ota();
    const bool cap = s_status.ota_capable;
    unlock_ota();
    return cap;
}

void ota_manager_get_status(OtaStatus& out) {
    lock_ota();
    out = s_status;
    unlock_ota();
}

static bool is_https(const char* url) {
    return url && strncmp(url, "https://", 8) == 0;
}

bool ota_manager_check(const char* override_url, OtaStatus& out) {
    char url[NET_OTA_URL_MAX] = "";
    if (override_url && override_url[0]) {
        strncpy(url, override_url, sizeof(url) - 1);
    } else {
        net_config_get_ota_url(url, sizeof(url));
    }

    lock_ota();
    s_status.error[0] = '\0';
    if (!url[0]) {
        s_status.state     = OTA_IDLE;
        s_status.available = false;
        strncpy(s_status.latest_ver, FIRMWARE_VER, sizeof(s_status.latest_ver) - 1);
        strncpy(s_status.error, "Brak adresu serwera aktualizacji", sizeof(s_status.error) - 1);
        out = s_status;
        unlock_ota();
        return false;
    }
    s_status.state = OTA_CHECKING;
    unlock_ota();

    HTTPClient http;
    NetworkClientSecure sec_client;
    NetworkClient       plain_client;
    bool began = false;
    if (is_https(url)) {
        sec_client.setInsecure();
        began = http.begin(sec_client, url);
    } else {
        began = http.begin(plain_client, url);
    }
    http.setTimeout(10000);
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);

    int code = began ? http.GET() : -1;
    if (code != 200) {
        http.end();
        lock_ota();
        s_status.state = OTA_ERROR;
        snprintf(s_status.error, sizeof(s_status.error), "Blad pobierania manifestu (HTTP %d)", code);
        out = s_status;
        unlock_ota();
        return false;
    }

    String payload = http.getString();
    http.end();

    JsonDocument doc;
    if (deserializeJson(doc, payload) != DeserializationError::Ok) {
        lock_ota();
        s_status.state = OTA_ERROR;
        strncpy(s_status.error, "Nieprawidlowy plik manifestu OTA", sizeof(s_status.error) - 1);
        out = s_status;
        unlock_ota();
        return false;
    }

    const char* ver   = doc["version"] | "";
    const char* b_url = doc["url"]     | "";
    const char* sha   = doc["sha256"]  | "";
    const char* notes = doc["notes"]   | "";

    if (!ver[0] || !b_url[0]) {
        lock_ota();
        s_status.state = OTA_ERROR;
        strncpy(s_status.error, "Manifest OTA nie zawiera wersji lub URL", sizeof(s_status.error) - 1);
        out = s_status;
        unlock_ota();
        return false;
    }

    lock_ota();
    s_status.state     = OTA_IDLE;
    s_status.progress  = 0;
    s_status.available = (cmp_semver(ver, FIRMWARE_VER) > 0);
    strncpy(s_status.latest_ver, ver,   sizeof(s_status.latest_ver) - 1);
    strncpy(s_status.bin_url,    b_url, sizeof(s_status.bin_url) - 1);
    strncpy(s_status.sha256,     sha,   sizeof(s_status.sha256) - 1);
    strncpy(s_status.notes,      notes, sizeof(s_status.notes) - 1);
    s_status.error[0] = '\0';
    out = s_status;
    unlock_ota();
    return true;
}

static void fail_ota(const char* msg) {
    Update.abort();
    lock_ota();
    s_status.state = OTA_ERROR;
    strncpy(s_status.error, msg ? msg : "Blad aktualizacji", sizeof(s_status.error) - 1);
    s_task_running = false;
    unlock_ota();
    set_lcd_ota(msg ? msg : "Blad aktualizacji", 0);
    vTaskDelay(pdMS_TO_TICKS(3500));
    clear_lcd_ota();
    lvgl_port_rgb_restart();
}

static void ota_worker_task(void* arg) {
    (void)arg;
    char url[192] = "";
    char expected_sha[65] = "";
    lock_ota();
    strncpy(url, s_status.bin_url, sizeof(url) - 1);
    strncpy(expected_sha, s_status.sha256, sizeof(expected_sha) - 1);
    s_status.state    = OTA_DOWNLOADING;
    s_status.progress = 0;
    s_status.error[0] = '\0';
    unlock_ota();

    set_lcd_ota("Pobieranie...", 0);
    // Give task_data time to pause any in-flight TLS fetch
    vTaskDelay(pdMS_TO_TICKS(600));

    const esp_partition_t* next_part = esp_ota_get_next_update_partition(NULL);
    if (!next_part) {
        fail_ota("Brak drugiej partycji OTA");
        vTaskDelete(NULL);
        return;
    }

    HTTPClient http;
    NetworkClientSecure sec_client;
    NetworkClient       plain_client;
    bool began = false;
    if (is_https(url)) {
        sec_client.setInsecure();
        began = http.begin(sec_client, url);
    } else {
        began = http.begin(plain_client, url);
    }
    http.setTimeout(15000);
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);

    const int code = began ? http.GET() : -1;
    if (code != 200) {
        http.end();
        char eb[64];
        snprintf(eb, sizeof(eb), "Blad pobierania (HTTP %d)", code);
        fail_ota(eb);
        vTaskDelete(NULL);
        return;
    }

    const int total_len = http.getSize();
    if (total_len <= 0 || (size_t)total_len > next_part->size) {
        http.end();
        fail_ota("Nieprawidlowy rozmiar pliku firmware");
        vTaskDelete(NULL);
        return;
    }

    if (!Update.begin((size_t)total_len, U_FLASH)) {
        http.end();
        fail_ota("Nie mozna rozpoczac zapisu flash");
        vTaskDelete(NULL);
        return;
    }

    const size_t BUF_SZ = 4096;
    uint8_t* buf = (uint8_t*)heap_caps_malloc(BUF_SZ, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) buf = (uint8_t*)malloc(BUF_SZ);
    if (!buf) {
        http.end();
        fail_ota("Brak pamieci na bufor OTA");
        vTaskDelete(NULL);
        return;
    }

    mbedtls_sha256_context sha_ctx;
    mbedtls_sha256_init(&sha_ctx);
    mbedtls_sha256_starts(&sha_ctx, 0);

    NetworkClient* stream = http.getStreamPtr();
    size_t written = 0;
    uint8_t last_pct = 0;
    unsigned long last_rx_ms = millis();

    while (written < (size_t)total_len) {
        const size_t avail = stream->available();
        if (avail == 0) {
            if (!http.connected() || (millis() - last_rx_ms > 15000UL)) {
                free(buf);
                mbedtls_sha256_free(&sha_ctx);
                http.end();
                fail_ota("Przerwane polaczenie podczas pobierania");
                vTaskDelete(NULL);
                return;
            }
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        const size_t to_read = (avail < BUF_SZ) ? avail : BUF_SZ;
        const int n = stream->readBytes(buf, to_read);
        if (n <= 0) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        last_rx_ms = millis();
        mbedtls_sha256_update(&sha_ctx, buf, (size_t)n);

        // Guard flash write against LVGL DMA collision
        const bool locked = example_lvgl_lock(500);
        const size_t w = Update.write(buf, (size_t)n);
        if (locked) example_lvgl_unlock();

        if (w != (size_t)n) {
            free(buf);
            mbedtls_sha256_free(&sha_ctx);
            http.end();
            fail_ota("Blad zapisu do pamieci Flash");
            vTaskDelete(NULL);
            return;
        }
        written += w;

        const uint8_t pct = (uint8_t)((uint64_t)written * 100ULL / (uint64_t)total_len);
        if (pct >= last_pct + 2 || pct == 100) {
            last_pct = pct;
            lock_ota();
            s_status.state    = (pct < 95) ? OTA_DOWNLOADING : OTA_FLASHING;
            s_status.progress = pct;
            unlock_ota();
            set_lcd_ota((pct < 95) ? "Pobieranie..." : "Instalowanie...", pct);
        }
        vTaskDelay(1);
    }

    free(buf);
    http.end();

    // Verify SHA-256 checksum before committing OTA partition
    lock_ota();
    s_status.state    = OTA_VERIFYING;
    s_status.progress = 100;
    unlock_ota();
    set_lcd_ota("Weryfikacja...", 100);

    uint8_t digest[32];
    mbedtls_sha256_finish(&sha_ctx, digest);
    mbedtls_sha256_free(&sha_ctx);

    char actual_sha[65];
    static const char HEX_CHARS[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        actual_sha[i * 2]     = HEX_CHARS[(digest[i] >> 4) & 0x0F];
        actual_sha[i * 2 + 1] = HEX_CHARS[digest[i] & 0x0F];
    }
    actual_sha[64] = '\0';

    if (expected_sha[0] && strcasecmp(actual_sha, expected_sha) != 0) {
        if (DBG) Serial.printf("[OTA] SHA256 mismatch! got=%s exp=%s\n", actual_sha, expected_sha);
        fail_ota("Nieprawidlowa suma SHA-256");
        vTaskDelete(NULL);
        return;
    }

    const bool locked = example_lvgl_lock(1000);
    const bool ok = Update.end(true);
    if (locked) example_lvgl_unlock();

    if (!ok) {
        fail_ota("Blad finalizacji aktualizacji");
        vTaskDelete(NULL);
        return;
    }

    lock_ota();
    s_status.state    = OTA_DONE;
    s_status.progress = 100;
    s_task_running    = false;
    unlock_ota();

    set_lcd_ota("Gotowe! Restart...", 100);
    if (DBG) Serial.println("[OTA] Success! Rebooting into new partition...");
    vTaskDelay(pdMS_TO_TICKS(1800));
    ESP.restart();
    vTaskDelete(NULL);
}

bool ota_manager_start(const char* override_url, const char* override_sha256, char* err, size_t err_sz) {
    auto fail = [&](const char* msg) {
        if (err && err_sz > 0) { strncpy(err, msg, err_sz - 1); err[err_sz - 1] = '\0'; }
        return false;
    };

    lock_ota();
    if (!s_status.ota_capable) {
        unlock_ota();
        return fail("OTA wymaga partycji dual-slot (partitions.csv)");
    }
    if (s_task_running) {
        unlock_ota();
        return fail("Aktualizacja jest juz w toku");
    }
    if (override_url && override_url[0]) {
        strncpy(s_status.bin_url, override_url, sizeof(s_status.bin_url) - 1);
        s_status.bin_url[sizeof(s_status.bin_url) - 1] = '\0';
    }
    if (override_sha256) {
        strncpy(s_status.sha256, override_sha256, sizeof(s_status.sha256) - 1);
        s_status.sha256[sizeof(s_status.sha256) - 1] = '\0';
    }
    if (!s_status.bin_url[0]) {
        unlock_ota();
        return fail("Brak adresu pliku aktualizacji");
    }
    s_task_running    = true;
    s_status.state    = OTA_DOWNLOADING;
    s_status.progress = 0;
    s_status.error[0] = '\0';
    unlock_ota();

    if (xTaskCreatePinnedToCore(ota_worker_task, "ota", 12288, NULL, 2, NULL, 0) != pdPASS) {
        lock_ota();
        s_task_running = false;
        s_status.state = OTA_ERROR;
        unlock_ota();
        return fail("Nie mozna uruchomic zadania OTA");
    }
    return true;
}
