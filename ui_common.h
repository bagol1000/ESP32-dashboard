#pragma once
#include "lvgl.h"
#include "config.h"

#ifdef __cplusplus
extern "C" {
#endif
  bool example_lvgl_lock(int timeout_ms);
  void example_lvgl_unlock(void);
  extern const lv_font_t font_ticker_60;
#ifdef __cplusplus
}
#endif

extern lv_obj_t* g_screens[SCR_COUNT];
extern ScreenIndex g_current_scr;

void ui_init();
void ui_header_set_wifi(bool connected);
void ui_header_update_clock();
void ui_header_update_date();
void ui_register_screen(ScreenIndex idx, lv_obj_t* scr);
void ui_navigate_next();
void ui_dots_update();
void ui_style_panel(lv_obj_t* obj);
lv_obj_t* ui_label(lv_obj_t* parent, const char* text, uint32_t color, const lv_font_t* font);
void ui_set_change_color(lv_obj_t* lbl, float pct);
void ui_fmt_price(char* buf, int sz, float price, int dec);
void ui_fmt_change(char* buf, int sz, float pct);

// skip update if unchanged — avoids flicker on RGB parallel display
bool ui_label_set_text_safe(lv_obj_t* lbl, const char* text);
void ui_set_color_safe(lv_obj_t* obj, uint32_t hex_color);

void ui_anim_tick();
