#pragma once
// Persistent network, pairing, and OTA settings stored in a dedicated NVS namespace
// ("finboard_net") separate from UI AppSettings ("finboard").
// Keeping credentials and tokens separate ensures UI schema migrations never wipe Wi-Fi
// or pairing state, and secrets are never serialized into /api/v1/config.
#include <stddef.h>
#include <stdint.h>

#define NET_SSID_MAX     33
#define NET_PASS_MAX     65
#define NET_TOKEN_MAX    33   // 32-char hex session token + NUL
#define NET_OTA_URL_MAX 160

void net_config_init();

// Wi-Fi credentials (falls back to compile-time secrets.h when NVS has no saved SSID)
bool net_config_get_wifi(char* ssid, size_t ssid_sz, char* pass, size_t pass_sz);
bool net_config_has_saved_wifi();
bool net_config_set_wifi(const char* ssid, const char* pass, bool with_lvgl_lock);
void net_config_clear_wifi(bool with_lvgl_lock);

// Device identity derived from ESP32 eFuse MAC (last 4 hex chars, e.g. "9350")
void net_config_mac4(char* out, size_t sz);

// Consumer PIN pairing token (stored in finboard_net, checked via X-Api-Key header)
bool net_config_is_paired();
bool net_config_check_token(const char* candidate);
bool net_config_set_pairing(bool enabled, const char* token, bool with_lvgl_lock);
void net_config_generate_token(char* out, size_t sz);

// OTA manifest URL (optional override stored in NVS)
void net_config_get_ota_url(char* out, size_t sz);
bool net_config_set_ota_url(const char* url, bool with_lvgl_lock);

// Clears all credentials and pairing state (used on full factory reset)
void net_config_factory_reset(bool with_lvgl_lock);
