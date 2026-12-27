#pragma once
#include <stdint.h>
#include "config.h"

// Full-content opaque overlays rendered on lv_layer_top() (keeping header + bottom 9 px intact):
//   - Message banner ("Komunikat na ekran")
//   - Pomodoro focus timer ("Tryb Pomodoro")
//   - Big Mover / Test Alert banner
//   - Standard Night Ambient Clock (full-screen black clock + 1-2 pinned prices)
// All LVGL calls assume example_lvgl_lock() is already held.

void ui_overlay_init();
void ui_overlay_show_message(const char* text, uint32_t duration_sec);
void ui_overlay_show_pomodoro(const char* label, uint32_t total_sec, uint32_t remaining_sec, bool running);
void ui_overlay_show_alert(const char* symbol, float change_pct, float price, uint32_t duration_sec);
void ui_overlay_show_macro_alert(const char* title, const char* countdown, const char* detail, uint32_t duration_sec);
void ui_overlay_clear();
bool     ui_overlay_is_active();
uint32_t ui_overlay_remaining_sec();
void     ui_overlay_tick(unsigned long now_ms);

void ui_overlay_show_night(const AssetData* wl_cache, bool preview);
void ui_overlay_clear_night();
bool ui_overlay_night_is_active();
