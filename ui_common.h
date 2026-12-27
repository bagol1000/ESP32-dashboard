#pragma once
#include "lvgl.h"
#include "config.h"
#include "ui_theme.h"
#include "app_config.h"

#ifdef __cplusplus
extern "C" {
#endif
  bool example_lvgl_lock(int timeout_ms);
  void example_lvgl_unlock(void);
#ifdef __cplusplus
}
#endif

extern lv_obj_t* g_screens[SCR_COUNT];
extern ScreenIndex g_current_scr;
// UI-task copy of the runtime settings (watchlist, interval, transition...). Written only
// by the UI consumer task while it holds the LVGL lock.
extern AppSettings g_ui_cfg;
// Bitmask of screens currently skipped by SmartSkip (updated by ui_consumer_task under LVGL lock).
extern uint16_t g_ui_skip_mask;

// ---- header / navigation (header + page dots live on lv_layer_top) ----
void ui_init();
void ui_set_chrome_visible(bool visible);            // hides standard header+dots while poster screen is active
// Status on the right of the header: text + dot inside a pre-mixed tinted pill.
void ui_header_set_status(const char* text, uint32_t color, bool pulse);
void ui_header_status_tick();                        // call ~1x/s (drives the pulse)
void ui_header_update_clock();                       // HH:MM + date, call ~1x/s
void ui_header_set_progress(uint8_t pct);            // 0..100 rotation progress bar
void ui_set_screen_title(ScreenIndex idx, const char* title);
void ui_set_screen_badge(ScreenIndex idx, const char* text, uint32_t color);  // "" hides
void ui_register_screen(ScreenIndex idx, lv_obj_t* scr);
void ui_show_screen(ScreenIndex idx);                // immediate (boot)
void ui_navigate_next();                             // animated switch to the next active screen
void ui_navigate_prev();                             // animated switch to the previous active screen
void ui_navigate_to(ScreenIndex idx);                // animated switch to a specific registered screen
void ui_dots_update();
void ui_anim_tick();
bool ui_anim_is_busy();                              // true while a screen transition is running

// ---- building blocks ----
// New black screen; returns the content container (820 x CONTENT_H at y = CONTENT_Y).
lv_obj_t* ui_screen_create(lv_obj_t** out_screen);
lv_obj_t* ui_panel(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_coord_t h);
lv_obj_t* ui_label(lv_obj_t* parent, const char* text, uint32_t color, const lv_font_t* font);
lv_obj_t* ui_caps_label(lv_obj_t* parent, const char* text, uint32_t color);
lv_obj_t* ui_hline(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, uint32_t color);
lv_obj_t* ui_vline(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t h, uint32_t color);
lv_obj_t* ui_dot(lv_obj_t* parent, lv_coord_t size, uint32_t color);

// Pre-mixed opaque pill badge (rounded container + centred label, LV_OPA_COVER).
struct UiPill {
    lv_obj_t* box;
    lv_obj_t* lbl;
};
UiPill ui_pill_create(lv_obj_t* parent, const char* text, uint32_t fg, uint32_t bg,
                      const lv_font_t* font, lv_coord_t pad_x = 7, lv_coord_t pad_y = 2);
void   ui_pill_set(UiPill& pill, const char* text, uint32_t fg, uint32_t bg);

// Big price: integer part (big font) + dimmed ".cents" (small font) sharing a baseline.
struct UiPrice {
    lv_obj_t* whole;
    lv_obj_t* cents;
};
UiPrice ui_price_create(lv_obj_t* parent, const lv_font_t* big, const lv_font_t* small,
                        lv_coord_t x, lv_coord_t y);
void    ui_price_set(UiPrice& p, float price);   // price <= 0 -> "--"

// ---- formatting / safe setters ----
void ui_fmt_thousands(char* buf, int sz, long v);              // 97514 -> "97,514"
void ui_fmt_price(char* buf, int sz, float price);             // smart precision: 0 / 2 / 4 dec
void ui_fmt_change(char* buf, int sz, float pct);              // "+1.84%"
void ui_set_change_color(lv_obj_t* lbl, float pct);
uint32_t ui_change_bg_color(float pct);                        // COL_UP_BG / COL_DOWN_BG / COL_SURFACE_HI
bool ui_label_set_text_safe(lv_obj_t* lbl, const char* text);  // skip if unchanged
void ui_set_color_safe(lv_obj_t* obj, uint32_t hex_color);
void ui_set_bg_color_safe(lv_obj_t* obj, uint32_t hex_color);
