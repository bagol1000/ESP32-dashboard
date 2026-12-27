#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <cstdio>
#include <cstring>
#include "esp_random.h"
#include "net_config.h"
#include "config.h"
#include "ui_common.h"
#include "lvgl_port.h"
#include "secrets.h"

static Preferences       s_net_prefs;
static SemaphoreHandle_t s_net_mux = NULL;

static char s_wifi_ssid[NET_SSID_MAX]    = "";
static char s_wifi_pass[NET_PASS_MAX]    = "";
static bool s_has_nvs_wifi               = false;
static bool s_pair_enabled               = false;
static char s_pair_token[NET_TOKEN_MAX]  = "";
static char s_ota_url[NET_OTA_URL_MAX]   = "";

static void lock_net()   { if (s_net_mux) xSemaphoreTake(s_net_mux, portMAX_DELAY); }
static void unlock_net() { if (s_net_mux) xSemaphoreGive(s_net_mux); }

static bool begin_flash_write(bool with_lvgl_lock) {
    const bool locked = with_lvgl_lock && example_lvgl_lock(-1);
    if (locked) vTaskDelay(pdMS_TO_TICKS(35));
    return locked;
}

static void end_flash_write(bool locked) {
    if (locked) {
        vTaskDelay(pdMS_TO_TICKS(35));
        lvgl_port_rgb_restart();
        vTaskDelay(pdMS_TO_TICKS(65));
        example_lvgl_unlock();
    } else {
        lvgl_port_rgb_restart();
    }
}

void net_config_init() {
    if (!s_net_mux) s_net_mux = xSemaphoreCreateMutex();
    lock_net();
    s_net_prefs.begin("finboard_net", true);
    String ssid  = s_net_prefs.getString("ssid", "");
    String pass  = s_net_prefs.getString("pass", "");
    bool paired  = s_net_prefs.getBool("paired", false);
    String token = s_net_prefs.getString("token", "");
    String ota   = s_net_prefs.getString("ota_url", "");
    s_net_prefs.end();

    s_has_nvs_wifi = (ssid.length() > 0);
    strncpy(s_wifi_ssid, ssid.c_str(), sizeof(s_wifi_ssid) - 1);
    s_wifi_ssid[sizeof(s_wifi_ssid) - 1] = '\0';
    strncpy(s_wifi_pass, pass.c_str(), sizeof(s_wifi_pass) - 1);
    s_wifi_pass[sizeof(s_wifi_pass) - 1] = '\0';

    s_pair_enabled = paired && (token.length() >= 8);
    strncpy(s_pair_token, token.c_str(), sizeof(s_pair_token) - 1);
    s_pair_token[sizeof(s_pair_token) - 1] = '\0';

    strncpy(s_ota_url, ota.c_str(), sizeof(s_ota_url) - 1);
    s_ota_url[sizeof(s_ota_url) - 1] = '\0';
    unlock_net();

    if (DBG) {
        Serial.printf("[NetCfg] Loaded: nvs_wifi=%d paired=%d ota_url=%s\n",
                      (int)s_has_nvs_wifi, (int)s_pair_enabled, s_ota_url[0] ? s_ota_url : "(default)");
    }
}

bool net_config_has_saved_wifi() {
    lock_net();
    const bool has = s_has_nvs_wifi;
    unlock_net();
    return has;
}

bool net_config_get_wifi(char* ssid, size_t ssid_sz, char* pass, size_t pass_sz) {
    if (ssid && ssid_sz > 0) ssid[0] = '\0';
    if (pass && pass_sz > 0) pass[0] = '\0';

    lock_net();
    if (s_has_nvs_wifi && s_wifi_ssid[0]) {
        if (ssid && ssid_sz > 0) { strncpy(ssid, s_wifi_ssid, ssid_sz - 1); ssid[ssid_sz - 1] = '\0'; }
        if (pass && pass_sz > 0) { strncpy(pass, s_wifi_pass, pass_sz - 1); pass[pass_sz - 1] = '\0'; }
        unlock_net();
        return true;
    }
    unlock_net();

#ifdef WIFI_SSID
    if (WIFI_SSID[0] != '\0') {
        if (ssid && ssid_sz > 0) { strncpy(ssid, WIFI_SSID, ssid_sz - 1); ssid[ssid_sz - 1] = '\0'; }
#ifdef WIFI_PASSWORD
        if (pass && pass_sz > 0) { strncpy(pass, WIFI_PASSWORD, pass_sz - 1); pass[pass_sz - 1] = '\0'; }
#endif
        return true;
    }
#endif
    return false;
}

bool net_config_set_wifi(const char* ssid, const char* pass, bool with_lvgl_lock) {
    if (!ssid || !ssid[0] || strlen(ssid) >= NET_SSID_MAX) return false;
    const char* pw = pass ? pass : "";
    if (strlen(pw) >= NET_PASS_MAX) return false;

    const bool locked = begin_flash_write(with_lvgl_lock);
    lock_net();
    s_net_prefs.begin("finboard_net", false);
    s_net_prefs.putString("ssid", ssid);
    s_net_prefs.putString("pass", pw);
    s_net_prefs.end();
    strncpy(s_wifi_ssid, ssid, sizeof(s_wifi_ssid) - 1);
    s_wifi_ssid[sizeof(s_wifi_ssid) - 1] = '\0';
    strncpy(s_wifi_pass, pw, sizeof(s_wifi_pass) - 1);
    s_wifi_pass[sizeof(s_wifi_pass) - 1] = '\0';
    s_has_nvs_wifi = true;
    unlock_net();
    end_flash_write(locked);
    return true;
}

void net_config_clear_wifi(bool with_lvgl_lock) {
    const bool locked = begin_flash_write(with_lvgl_lock);
    lock_net();
    s_net_prefs.begin("finboard_net", false);
    s_net_prefs.remove("ssid");
    s_net_prefs.remove("pass");
    s_net_prefs.end();
    s_wifi_ssid[0] = '\0';
    s_wifi_pass[0] = '\0';
    s_has_nvs_wifi = false;
    unlock_net();
    end_flash_write(locked);
}

void net_config_mac4(char* out, size_t sz) {
    if (!out || sz == 0) return;
    uint64_t mac = ESP.getEfuseMac();
    // Upper 16 bits of ESP.getEfuseMac() hold the last 2 bytes of the base MAC
    uint8_t b4 = (uint8_t)((mac >> 32) & 0xFFU);
    uint8_t b5 = (uint8_t)((mac >> 40) & 0xFFU);
    snprintf(out, sz, "%02X%02X", (unsigned)b4, (unsigned)b5);
}

bool net_config_is_paired() {
    lock_net();
    const bool p = s_pair_enabled && (s_pair_token[0] != '\0');
    unlock_net();
    return p;
}

bool net_config_check_token(const char* candidate) {
    if (!candidate || !candidate[0]) return false;
    lock_net();
    bool ok = false;
    if (s_pair_enabled && s_pair_token[0]) {
        // Constant-time comparison against stored pairing token
        const size_t a_len = strlen(candidate);
        const size_t b_len = strlen(s_pair_token);
        if (a_len == b_len) {
            uint8_t diff = 0;
            for (size_t i = 0; i < b_len; i++) diff |= (uint8_t)(candidate[i] ^ s_pair_token[i]);
            ok = (diff == 0);
        }
    }
    unlock_net();
    return ok;
}

void net_config_generate_token(char* out, size_t sz) {
    if (!out || sz < 17) return;
    uint8_t rnd[16];
    esp_fill_random(rnd, sizeof(rnd));
    static const char HEX_CHARS[] = "0123456789abcdef";
    const size_t max_bytes = ((sz - 1) / 2 < 16) ? ((sz - 1) / 2) : 16;
    for (size_t i = 0; i < max_bytes; i++) {
        out[i * 2]     = HEX_CHARS[(rnd[i] >> 4) & 0x0F];
        out[i * 2 + 1] = HEX_CHARS[rnd[i] & 0x0F];
    }
    out[max_bytes * 2] = '\0';
}

bool net_config_set_pairing(bool enabled, const char* token, bool with_lvgl_lock) {
    const char* tok = token ? token : "";
    if (enabled && strlen(tok) < 8) return false;
    if (strlen(tok) >= NET_TOKEN_MAX) return false;

    const bool locked = begin_flash_write(with_lvgl_lock);
    lock_net();
    s_net_prefs.begin("finboard_net", false);
    s_net_prefs.putBool("paired", enabled);
    if (enabled) s_net_prefs.putString("token", tok);
    else         s_net_prefs.remove("token");
    s_net_prefs.end();
    s_pair_enabled = enabled;
    if (enabled) {
        strncpy(s_pair_token, tok, sizeof(s_pair_token) - 1);
        s_pair_token[sizeof(s_pair_token) - 1] = '\0';
    } else {
        s_pair_token[0] = '\0';
    }
    unlock_net();
    end_flash_write(locked);
    return true;
}

void net_config_get_ota_url(char* out, size_t sz) {
    if (!out || sz == 0) return;
    lock_net();
    if (s_ota_url[0]) {
        strncpy(out, s_ota_url, sz - 1);
        out[sz - 1] = '\0';
    } else {
        strncpy(out, OTA_DEFAULT_MANIFEST_URL, sz - 1);
        out[sz - 1] = '\0';
    }
    unlock_net();
}

bool net_config_set_ota_url(const char* url, bool with_lvgl_lock) {
    const char* u = url ? url : "";
    if (strlen(u) >= NET_OTA_URL_MAX) return false;
    const bool locked = begin_flash_write(with_lvgl_lock);
    lock_net();
    s_net_prefs.begin("finboard_net", false);
    if (u[0]) s_net_prefs.putString("ota_url", u);
    else      s_net_prefs.remove("ota_url");
    s_net_prefs.end();
    strncpy(s_ota_url, u, sizeof(s_ota_url) - 1);
    s_ota_url[sizeof(s_ota_url) - 1] = '\0';
    unlock_net();
    end_flash_write(locked);
    return true;
}

void net_config_factory_reset(bool with_lvgl_lock) {
    const bool locked = begin_flash_write(with_lvgl_lock);
    lock_net();
    s_net_prefs.begin("finboard_net", false);
    s_net_prefs.clear();
    s_net_prefs.end();
    s_wifi_ssid[0] = '\0';
    s_wifi_pass[0] = '\0';
    s_has_nvs_wifi = false;
    s_pair_enabled = false;
    s_pair_token[0] = '\0';
    s_ota_url[0]   = '\0';
    unlock_net();
    end_flash_write(locked);
}
