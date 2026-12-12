#pragma once
#include <stdint.h>

// Full-content opaque overlays rendered on lv_layer_top() (keeping header + bottom 9 px intact):
//   - Message banner ("Komunikat na ekran")
//   - Pomodoro focus timer ("Tryb Pomodoro")
//   - Big Mover / Test Alert banner
// All LVGL calls assume example_lvgl_lock() is already held.

void ui_overlay_init();
void ui_overlay_show_message(const char* text, uint32_t duration_sec);
void ui_overlay_show_pomodoro(const char* label, uint32_t total_sec, uint32_t remaining_sec, bool running);
void ui_overlay_show_alert(const char* symbol, float change_pct, float price, uint32_t duration_sec);
void ui_overlay_clear();
bool ui_overlay_is_active();
void ui_overlay_tick(unsigned long now_ms);
