#include <Arduino.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "screen_watchlist.h"
#include "ui_common.h"
#include "ui_std.h"
#include "widget_sparkline.h"

// Redesigned Standard Watchlist (finboard-handoff/prototyp/Lcd.dc.html):
// Full-bleed 820 x 306 canvas (above the 5 px bottom progress bar & 9 px pure-black ST7701 guard band).
// Supports all 5 densities (1x1 Hero, 2x1, 2x2, 3x2, 4x2), grid & cards styles,
// sparkline & mini-candles chart types, and Dark/Light themes — zero object recreation on price updates.
static const unsigned long FLASH_MS = 900;

struct Tile {
    lv_obj_t*        box;
    lv_obj_t*        accent;       // 7 px top accent bar shown in cards style
    lv_obj_t*        symbol;
    lv_obj_t*        change;       // clean right-aligned colored % (no pill box)
    lv_obj_t*        price;        // bold tabular Polish-formatted price
    lv_obj_t*        spark;        // PSRAM lv_canvas (3 px line or mini-candles)
    lv_coord_t       inner_w;
    lv_coord_t       pad_x;
    lv_coord_t       top_y;
    const lv_font_t* chg_font;
    lv_coord_t       chg_ls;
    int              last_dir;     // +1 / -1 / 0 from latest quote
    bool             has_quote;
    float            last_price;
    unsigned long    flash_until_ms;
    bool             flashing;
};

static bool is_caps54_safe(const char* s) {
    if (!s || !s[0]) return false;
    for (const char* p = s; *p; p++) {
        const char c = *p;
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                        c == ' ' || c == '$' || c == '%' || c == '+' ||
                        c == ',' || c == '-' || c == '.';
        if (!ok) return false;
    }
    return true;
}

static void fit_symbol_width(Tile& t, const char* chg_txt) {
    if (!t.symbol || !t.chg_font || t.inner_w <= 0) return;
    const lv_coord_t cw = lv_txt_get_width(chg_txt ? chg_txt : "", strlen(chg_txt ? chg_txt : ""),
                                           t.chg_font, t.chg_ls, LV_TEXT_FLAG_NONE);
    lv_coord_t sw = t.inner_w - cw - 6;
    if (sw < 36) sw = 36;
    lv_obj_set_width(t.symbol, sw);
}

static lv_obj_t* s_cont = NULL;
static Tile      s_tiles[WL_MAX];

lv_obj_t* screen_watchlist_create() {
    lv_obj_t* scr = NULL;
    lv_obj_t* safe = std_screen_create(&scr, COL_BG);
    std_screen_mark_fullbleed(SCR_WATCHLIST, true);

    s_cont = std_box(safe, 0, 0, STD_SCREEN_W, STD_CONTENT_H, COL_LINE, 0);
    memset(s_tiles, 0, sizeof(s_tiles));

    const lv_coord_t init_w = 270;
    const lv_coord_t init_h = 150;

    for (int i = 0; i < WL_MAX; i++) {
        Tile& t = s_tiles[i];
        t.box = std_box(s_cont, 0, 0, init_w, init_h, COL_BG, 0);

        t.accent = std_box(t.box, 0, 0, init_w, 7, COL_LINE, 0);
        lv_obj_add_flag(t.accent, LV_OBJ_FLAG_HIDDEN);

        t.symbol = std_label(t.box, "", COL_TEXT, STD_FONT_28);
        t.change = std_label(t.box, STD_EMDASH, COL_MUTE, STD_FONT_28);
        t.price  = std_label(t.box, STD_EMDASH, COL_TEXT, STD_FONT_44N);
        t.spark  = sparkline_create(t.box, init_w - 36, 48);
    }

    screen_watchlist_apply_config();
    if (DBG) Serial.println("[ScrWL] Created (Standard Lcd.dc.html)");
    return scr;
}

void screen_watchlist_apply_config() {
    if (!s_cont) return;

    int cnt = (int)g_ui_cfg.wl_count;
    if (cnt < 0) cnt = 0;
    if (cnt > WL_MAX) cnt = WL_MAX;

    const int dens   = (int)g_ui_cfg.wl_density;   // 0 = auto, or 1/2/4/6/8
    const int vis    = (dens > 0 && dens < cnt) ? dens : cnt;
    const bool cards = (g_ui_cfg.wl_style == WL_STYLE_CARDS);

    int cols, rows;
    if (dens == 1 || (dens == 0 && cnt <= 1))      { cols = 1; rows = 1; }
    else if (dens == 2 || (dens == 0 && cnt <= 2)) { cols = 2; rows = 1; }
    else if (dens == 4 || (dens == 0 && cnt <= 4)) { cols = 2; rows = 2; }
    else if (dens == 6 || (dens == 0 && cnt <= 6)) { cols = 3; rows = 2; }
    else                                           { cols = 4; rows = 2; }

    // Outer canvas fill forms the 2 px gridlines in grid mode, or subtle backdrop in cards mode
    ui_set_bg_color_safe(s_cont, cards ? COL_GRID_BG : COL_LINE);

    const lv_coord_t pad_outer = cards ? 10 : HAIRLINE_H;
    const lv_coord_t gap       = cards ? 10 : HAIRLINE_H;

    const lv_coord_t avail_w = STD_SCREEN_W  - 2 * pad_outer - (cols - 1) * gap;
    const lv_coord_t avail_h = STD_CONTENT_H - 2 * pad_outer - (rows - 1) * gap;
    const lv_coord_t base_w  = avail_w / cols;
    const lv_coord_t base_h  = avail_h / rows;

    // Typography and spacing per density matching Lcd.dc.html
    const lv_font_t* f_sym;
    const lv_font_t* f_price;
    lv_coord_t pad_x, top_y, sym_step, price_step, pad_bot;

    if (cols == 1 && rows == 1) {          // 1x1 Hero
        f_sym      = STD_FONT_54;
        f_price    = STD_FONT_108N;
        pad_x      = 24;
        top_y      = cards ? 22 : 14;
        sym_step   = 56;
        price_step = 110;
        pad_bot    = 12;
    } else if (cols == 2 && rows == 1) {   // 2x1
        f_sym      = STD_FONT_36B;
        f_price    = STD_FONT_84N;
        pad_x      = 20;
        top_y      = cards ? 20 : 14;
        sym_step   = 42;
        price_step = 88;
        pad_bot    = 12;
    } else if (cols == 2 && rows == 2) {   // 2x2
        f_sym      = STD_FONT_32;
        f_price    = STD_FONT_44N;
        pad_x      = 18;
        top_y      = cards ? 15 : 10;
        sym_step   = 34;
        price_step = 48;
        pad_bot    = 8;
    } else if (cols == 3 && rows == 2) {   // 3x2 (reference screen)
        f_sym      = STD_FONT_28;
        f_price    = STD_FONT_44N;
        pad_x      = cards ? 16 : 18;
        top_y      = cards ? 15 : 10;
        sym_step   = 30;
        price_step = 47;
        pad_bot    = 8;
    } else {                               // 4x2
        f_sym      = STD_FONT_24;
        f_price    = STD_FONT_36N;
        pad_x      = 10;
        top_y      = cards ? 14 : 10;
        sym_step   = 26;
        price_step = 39;
        pad_bot    = 7;
    }

    const uint32_t tile_bg = cards ? COL_CARD_BG : COL_BG;

    for (int i = 0; i < WL_MAX; i++) {
        Tile& t = s_tiles[i];
        if (!t.box) continue;

        t.last_dir       = 0;
        t.has_quote      = false;
        t.last_price     = 0.0f;
        t.flash_until_ms = 0;
        t.flashing       = false;
        ui_set_color_safe(t.price, COL_TEXT);

        if (i >= vis) {
            lv_obj_add_flag(t.box, LV_OBJ_FLAG_HIDDEN);
            continue;
        }

        const int col = i % cols;
        const int row = i / cols;
        const lv_coord_t x = pad_outer + col * (base_w + gap);
        const lv_coord_t y = pad_outer + row * (base_h + gap);
        const lv_coord_t w = (col == cols - 1) ? (STD_SCREEN_W  - pad_outer - x) : base_w;
        const lv_coord_t h = (row == rows - 1) ? (STD_CONTENT_H - pad_outer - y) : base_h;

        t.inner_w  = w - 2 * pad_x;
        t.pad_x    = pad_x;
        t.top_y    = top_y;
        t.chg_font = f_sym;
        t.chg_ls   = (cols == 4) ? -1 : 0;

        lv_obj_set_pos(t.box, x, y);
        lv_obj_set_size(t.box, w, h);
        ui_set_bg_color_safe(t.box, tile_bg);
        lv_obj_set_style_radius(t.box, cards ? 14 : 0, 0);
        lv_obj_set_style_clip_corner(t.box, cards, 0);
        lv_obj_clear_flag(t.box, LV_OBJ_FLAG_HIDDEN);

        if (t.accent) {
            if (cards) {
                lv_obj_set_pos(t.accent, 0, 0);
                lv_obj_set_size(t.accent, w, 7);
                ui_set_bg_color_safe(t.accent, COL_LINE);
                lv_obj_clear_flag(t.accent, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(t.accent, LV_OBJ_FLAG_HIDDEN);
            }
        }

        const char* sym_str = g_ui_cfg.wl[i].symbol;
        const lv_font_t* sf_actual = (f_sym == STD_FONT_54 && !is_caps54_safe(sym_str)) ? STD_FONT_36B : f_sym;
        lv_obj_set_style_text_font(t.symbol, sf_actual, 0);
        lv_obj_set_style_text_letter_space(t.symbol, t.chg_ls, 0);
        lv_label_set_long_mode(t.symbol, LV_LABEL_LONG_DOT);
        lv_obj_set_pos(t.symbol, pad_x, top_y);
        ui_set_color_safe(t.symbol, COL_TEXT);
        ui_label_set_text_safe(t.symbol, sym_str);

        lv_obj_set_style_text_font(t.change, f_sym, 0);
        lv_obj_set_style_text_letter_space(t.change, t.chg_ls, 0);
        ui_label_set_text_safe(t.change, STD_EMDASH);
        ui_set_color_safe(t.change, COL_MUTE);
        lv_obj_align(t.change, LV_ALIGN_TOP_RIGHT, -pad_x, top_y);
        fit_symbol_width(t, STD_EMDASH);

        const lv_coord_t price_y = top_y + sym_step;
        lv_obj_set_style_text_font(t.price, f_price, 0);
        lv_obj_set_pos(t.price, pad_x, price_y);
        ui_label_set_text_safe(t.price, STD_EMDASH);

        const lv_coord_t spark_y = price_y + price_step;
        const lv_coord_t spark_w = w - 2 * pad_x;
        lv_coord_t spark_h = h - spark_y - pad_bot;
        if (spark_h < 18) spark_h = 18;

        lv_obj_set_pos(t.spark, pad_x, spark_y);
        sparkline_set_bg(t.spark, tile_bg);
        sparkline_set_chart_type(t.spark, g_ui_cfg.wl_chart_type);
        sparkline_resize(t.spark, spark_w, spark_h);
    }
}

void screen_watchlist_update(int idx, float price, float change_pct) {
    if (idx < 0 || idx >= (int)g_ui_cfg.wl_count || idx >= WL_MAX) return;
    Tile& t = s_tiles[idx];
    if (!t.box) return;

    char pbuf[24];
    std_fmt_price(pbuf, sizeof(pbuf), price);
    ui_label_set_text_safe(t.price, pbuf);

    if (price > 0.0f && isfinite(price)) {
        if (t.last_price > 0.0f && fabsf(price - t.last_price) > 1e-7f) {
            const uint32_t flash_col = (price > t.last_price) ? COL_UP : COL_DOWN;
            ui_set_color_safe(t.price, flash_col);
            t.flash_until_ms = millis() + FLASH_MS;
            t.flashing = true;
        }
        t.last_price = price;

        const float pct = isfinite(change_pct) ? change_pct : 0.0f;
        char cb[16];
        std_fmt_pct(cb, sizeof(cb), pct, 2);
        const uint32_t col = std_change_color(pct);
        ui_label_set_text_safe(t.change, cb);
        ui_set_color_safe(t.change, col);
        lv_obj_align(t.change, LV_ALIGN_TOP_RIGHT, -t.pad_x, t.top_y);
        fit_symbol_width(t, cb);
        if (t.accent) ui_set_bg_color_safe(t.accent, (pct > 0.0f) ? COL_UP : (pct < 0.0f) ? COL_DOWN : COL_LINE);

        t.has_quote = true;
        t.last_dir  = (pct > 0.0f) ? 1 : (pct < 0.0f) ? -1 : 0;
    } else {
        ui_label_set_text_safe(t.change, STD_EMDASH);
        ui_set_color_safe(t.change, COL_MUTE);
        lv_obj_align(t.change, LV_ALIGN_TOP_RIGHT, -t.pad_x, t.top_y);
        fit_symbol_width(t, STD_EMDASH);
        if (t.accent) ui_set_bg_color_safe(t.accent, COL_LINE);
        t.has_quote = false;
        t.last_dir  = 0;
        t.flashing  = false;
        ui_set_color_safe(t.price, COL_TEXT);
    }
}

void screen_watchlist_update_series(int idx, const CandleSeries& s) {
    if (idx < 0 || idx >= (int)g_ui_cfg.wl_count || idx >= WL_MAX) return;
    Tile& t = s_tiles[idx];
    if (!t.spark) return;
    sparkline_set_data(t.spark, &s, t.last_dir);
}

void screen_watchlist_update_markets(time_t now) {
    // New Lcd.dc.html Standard Watchlist has no per-tile market dots; kept as no-op for API parity.
    (void)now;
}

void screen_watchlist_tick(unsigned long now_ms) {
    const int cnt = (g_ui_cfg.wl_count <= WL_MAX) ? (int)g_ui_cfg.wl_count : WL_MAX;
    for (int i = 0; i < cnt; i++) {
        Tile& t = s_tiles[i];
        if (!t.flashing) continue;
        if ((long)(now_ms - t.flash_until_ms) >= 0) {
            t.flashing = false;
            ui_set_color_safe(t.price, COL_TEXT);
        }
    }
}
