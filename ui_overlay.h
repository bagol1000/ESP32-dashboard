#pragma once
#include <stdint.h>
#include "config.h"

// Full-bleed Standard overlays on lv_layer_top() (820 x 311, keeping y = 311..319 pure black):
//   - Message banner ("Komunikat")
//   - Pomodoro focus timer ("Pomodoro")
//   - Big Mover / Price Alert ("Duzy ruch" / "Alert cenowy")
//   - Full-screen US Macro Alert ("Dane makro z USA")
//   - Pairing PIN display ("Parowanie aplikacji")
//   - First-boot Wi-Fi SoftAP Setup ("Konfiguracja Wi-Fi")
//   - Live OTA firmware update progress ("Aktualizacja oprogramowania")
//   - Standard Night Ambient Clock (dark #050507 clock + Polish date + up to 2 pinned prices)
// All LVGL calls assume example_lvgl_lock() is already held.

void ui_overlay_init();
void ui_overlay_show_message(const char* text, uint32_t duration_sec);
void ui_overlay_show_pomodoro(const char* label, uint32_t total_sec, uint32_t remaining_sec, bool running);
void ui_overlay_show_alert(const char* symbol, float change_pct, float price, uint32_t duration_sec,
                           const char* kind = NULL);
void ui_overlay_show_macro_alert(const char* title, const char* countdown, const char* detail, uint32_t duration_sec);
void ui_overlay_show_pairing(const char* pin6, uint32_t duration_sec);
void ui_overlay_show_wifi_setup(const char* ap_ssid);
void ui_overlay_show_ota(const char* phase_text, uint8_t pct);
void ui_overlay_show_factory_reset(uint8_t remain_sec, uint8_t pct);
void ui_overlay_clear();
bool     ui_overlay_is_active();
uint32_t ui_overlay_remaining_sec();
void     ui_overlay_tick(unsigned long now_ms);

void ui_overlay_show_night(const AssetData* wl_cache, bool preview);
void ui_overlay_clear_night();
bool ui_overlay_night_is_active();
