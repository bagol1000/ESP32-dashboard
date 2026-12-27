#pragma once
// Shared Standard Redesign UI foundation (finboard-handoff/prototyp/Lcd.dc.html -> LVGL v8).
// Hard ST7701 rules enforced here:
//   - Safe drawable area: 820 x 311 (y = 0..310); y = 311..319 is masked pure #000000.
//   - All fills are opaque (LV_OPA_COVER), pre-mixed in RGB or OKLab (no runtime alpha).
//   - All dividers are >= 2 px thick.
//   - All text uses consolidated Inter Tight 4-bpp tabular fonts (>= 20 px SemiBold/Bold).
#include <stdint.h>
#include <time.h>
#include "lvgl.h"
#include "config.h"
#include "ui_theme.h"

// ---- Top-layer chrome (bottom black mask + 5 px progress bar at y = 306..310) ----
void std_chrome_init();
void std_chrome_set_progress(uint8_t pct);      // 0..100
void std_chrome_set_prog_visible(bool visible); // shown on rotating full-bleed screens only
void std_screen_mark_fullbleed(ScreenIndex idx, bool fullbleed);
bool std_screen_is_fullbleed(ScreenIndex idx);

// ---- Color math (opaque pre-mixing, OKLab matching CSS color-mix) ----
uint32_t std_mix_rgb(uint32_t fg, uint32_t bg, uint8_t fg_pct);      // 0..100
uint32_t std_oklab_mix(uint32_t a, uint32_t b, float t);             // t=0 -> a, t=1 -> b
uint32_t std_ink_for_bg(uint32_t bg);                                // #0B0D10 or #F3F6F8
uint32_t std_change_color(float pct);                                // COL_UP / COL_DOWN / COL_MUTE

// ---- Polish number & text formatters (Lcd.dc.html style) ----
// UTF-8 constants for Unicode minus (−), middle dot (·), and em-dash (—)
#define STD_MINUS  "\xE2\x88\x92"
#define STD_MDOT   "\xC2\xB7"
#define STD_EMDASH "\xE2\x80\x94"

void std_fmt_int(char* buf, int sz, long v);                         // 97420 -> "97 420"
void std_fmt_price(char* buf, int sz, float price, int force_dec = -1); // 182.4 -> "182,40", 97420 -> "97 420"
void std_fmt_pct(char* buf, int sz, float pct, int dec = 2);         // +2.91 -> "+2,91%", -1.47 -> "−1,47%"
void std_fmt_usd(char* buf, int sz, float v, bool signed_val, int dec = 0); // "$9 984", "+$1 220", "+$84,00"
void std_fmt_date_pl(char* buf, int sz, const struct tm& t);         // "wtorek, 22 grudnia"
void std_fmt_time(char* buf, int sz, int hour, int min, bool fmt_12h); // "16:42" or "4:42 PM"
void std_fmt_age_pl(char* buf, int sz, int age_sec);                 // "4 min", "2 h", "1 d"

// ---- Reusable Standard UI primitives (update-in-place, zero dynamic recreation) ----
// Creates an 820x320 screen (#000000) and returns the 820x311 safe canvas (COL_BG).
lv_obj_t* std_screen_create(lv_obj_t** out_screen, uint32_t bg_hex = 0xFFFFFFFFU);
lv_obj_t* std_box(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_coord_t h,
                  uint32_t bg_hex, lv_coord_t radius = 0);
lv_obj_t* std_hline(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, uint32_t color);
lv_obj_t* std_vline(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t h, uint32_t color);
lv_obj_t* std_label(lv_obj_t* parent, const char* text, uint32_t color, const lv_font_t* font);

// Watchlist / Pulse tile: supports flat grid mode (radius 0) and card mode (radius 14 + 7 px top accent bar).
struct StdTile {
    lv_obj_t* root;
    lv_obj_t* accent_bar;   // NULL in grid mode, 7 px top bar in cards mode
    bool      card_mode;
};
StdTile std_tile_create(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_coord_t h,
                        bool card_mode);
void    std_tile_set_accent(StdTile& tile, uint32_t color);

// Table row with optional 2 px bottom divider (Calendar, Earnings, Portfolio, News).
struct StdRow {
    lv_obj_t* root;
    lv_obj_t* div;
};
StdRow std_row_create(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_coord_t h,
                      bool bottom_divider);

// Centered empty / loading / error state message in new minimal Standard style.
struct StdEmptyState {
    lv_obj_t* root;
    lv_obj_t* title;
    lv_obj_t* sub;
};
StdEmptyState std_empty_create(lv_obj_t* parent, lv_coord_t w, lv_coord_t h,
                               const char* title, const char* sub = NULL);
void std_empty_set(StdEmptyState& st, const char* title, const char* sub = NULL,
                   uint32_t title_col = 0xFFFFFFFFU);
