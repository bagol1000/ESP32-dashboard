#include <Arduino.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "screen_watchlist.h"
#include "ui_common.h"
#include "market_hours.h"
#include "widget_sparkline.h"

// Adaptive watchlist grid (2x1, 2x2, 3x2, or 4x2 based on g_ui_cfg.wl_count).
// Each tile shows: market dot + symbol (+ currency on wider layouts) + tinted % pill,
// big price with dimmed cents + subtle price-change flash, and a gradient sparkline.
static const lv_coord_t    DOT      = 8;
static const unsigned long FLASH_MS = 900;

struct Tile {
    lv_obj_t*     box;
    lv_obj_t*     dot;          // market state: open / pre+after / closed
    lv_obj_t*     symbol;
    lv_obj_t*     ccy;          // muted currency label shown on cols <= 3
    UiPill        change;       // pre-mixed tinted % change pill
    UiPrice       price;
    lv_obj_t*     spark;
    lv_coord_t    pad;          // active horizontal padding
    lv_coord_t    pill_y;       // active top offset for the % change pill
    int           last_dir;     // +1 / -1 / 0 from latest quote
    bool          has_quote;
    float         last_price;
    unsigned long flash_until_ms;
    bool          flashing;
};

static Tile      s_tiles[WL_MAX];
static lv_obj_t* s_vlines[3] = {NULL, NULL, NULL};
static lv_obj_t* s_hline     = NULL;

// Same odd-x bounce-buffer nudge rule as ui_vline() in ui_common.cpp.
static lv_coord_t nudge_vline_x(lv_coord_t x) {
    if (x % 2 == 0) x += 1;
    if (x % 10 == 9) x += 2;
    return x;
}

lv_obj_t* screen_watchlist_create() {
    lv_obj_t* scr;
    lv_obj_t* cont = ui_screen_create(&scr);
    memset(s_tiles, 0, sizeof(s_tiles));

    const lv_coord_t init_w = SCREEN_WIDTH / 4;   // 205
    const lv_coord_t init_h = CONTENT_H / 2;      // 138

    for (int i = 0; i < WL_MAX; i++) {
        Tile& t = s_tiles[i];
        t.box = ui_panel(cont, (i % 4) * init_w, (i / 4) * init_h, init_w, init_h);

        t.dot = ui_dot(t.box, DOT, COL_FAINT);
        lv_obj_set_pos(t.dot, 12, 15);

        t.symbol = ui_caps_label(t.box, "", COL_SYMBOL);
        lv_obj_set_pos(t.symbol, 12 + DOT + 6, 11);

        t.ccy = ui_caps_label(t.box, "", COL_DIM);
        lv_obj_add_flag(t.ccy, LV_OBJ_FLAG_HIDDEN);

        t.change = ui_pill_create(t.box, "--", COL_DIM, COL_SURFACE_HI, &font_med_16, 6, 2);
        lv_obj_align(t.change.box, LV_ALIGN_TOP_RIGHT, -12, 8);

        t.price = ui_price_create(t.box, &font_reg_28, &font_med_16, 12, 34);

        t.spark = sparkline_create(t.box, init_w - 24, 56);
        lv_obj_set_pos(t.spark, 12, 72);
    }

    // Hairline grid between tiles (repositioned / hidden in screen_watchlist_apply_config).
    for (int c = 0; c < 3; c++) {
        s_vlines[c] = ui_vline(cont, (c + 1) * init_w, 0, CONTENT_H, COL_DIV);
    }
    s_hline = ui_hline(cont, 0, init_h - HAIRLINE_H / 2, SCREEN_WIDTH, COL_DIV);

    screen_watchlist_apply_config();
    if (DBG) Serial.println("[ScrWL] Created");
    return scr;
}

void screen_watchlist_apply_config() {
    int cnt = (int)g_ui_cfg.wl_count;
    if (cnt < 0) cnt = 0;
    if (cnt > WL_MAX) cnt = WL_MAX;

    int cols, rows;
    if (cnt <= 2)      { cols = 2; rows = 1; }
    else if (cnt <= 4) { cols = 2; rows = 2; }
    else if (cnt <= 6) { cols = 3; rows = 2; }
    else               { cols = 4; rows = 2; }

    const lv_coord_t base_w   = SCREEN_WIDTH / cols;
    const lv_coord_t tile_h   = CONTENT_H / rows;
    const lv_coord_t pad      = (cols == 4) ? 12 : (cols == 3) ? 14 : 18;
    const lv_coord_t pill_y   = (rows == 1) ? 12 : 8;
    const lv_coord_t sym_y    = (rows == 1) ? 15 : 11;
    const lv_coord_t dot_y    = sym_y + 4;
    const lv_coord_t price_y  = (rows == 1) ? 44 : 34;
    const lv_coord_t spark_y  = (rows == 1) ? 84 : 72;
    const lv_coord_t spark_h  = tile_h - spark_y - ((rows == 1) ? 12 : 10);

    for (int i = 0; i < WL_MAX; i++) {
        Tile& t = s_tiles[i];
        if (!t.box) continue;

        t.last_dir       = 0;
        t.has_quote      = false;
        t.last_price     = 0.0f;
        t.flash_until_ms = 0;
        t.flashing       = false;
        ui_set_color_safe(t.price.whole, COL_TEXT);

        if (i >= cnt) {
            lv_obj_add_flag(t.box, LV_OBJ_FLAG_HIDDEN);
            continue;
        }

        const int col = i % cols;
        const int row = i / cols;
        const lv_coord_t x = col * base_w;
        const lv_coord_t y = row * tile_h;
        const lv_coord_t w = (col == cols - 1) ? (SCREEN_WIDTH - x) : base_w;

        t.pad    = pad;
        t.pill_y = pill_y;

        lv_obj_set_pos(t.box, x, y);
        lv_obj_set_size(t.box, w, tile_h);
        lv_obj_clear_flag(t.box, LV_OBJ_FLAG_HIDDEN);

        lv_obj_set_pos(t.dot, pad, dot_y);
        lv_obj_set_pos(t.symbol, pad + DOT + 6, sym_y);
        ui_label_set_text_safe(t.symbol, g_ui_cfg.wl[i].symbol);

        if (cols <= 3) {
            ui_label_set_text_safe(t.ccy, market_currency((Market)g_ui_cfg.wl[i].market));
            lv_obj_clear_flag(t.ccy, LV_OBJ_FLAG_HIDDEN);
            lv_obj_update_layout(t.symbol);
            lv_obj_align_to(t.ccy, t.symbol, LV_ALIGN_OUT_RIGHT_MID, 8, 0);
        } else {
            lv_obj_add_flag(t.ccy, LV_OBJ_FLAG_HIDDEN);
        }

        ui_pill_set(t.change, "--", COL_DIM, COL_SURFACE_HI);
        lv_obj_align(t.change.box, LV_ALIGN_TOP_RIGHT, -pad, pill_y);

        lv_obj_set_pos(t.price.whole, pad, price_y);
        ui_price_set(t.price, 0.0f);
        {
            const lv_font_t* big   = lv_obj_get_style_text_font(t.price.whole, 0);
            const lv_font_t* small = lv_obj_get_style_text_font(t.price.cents, 0);
            if (big && small) {
                lv_coord_t dy = -(big->base_line - small->base_line);
                lv_obj_align_to(t.price.cents, t.price.whole, LV_ALIGN_OUT_RIGHT_BOTTOM, 1, dy);
            }
        }

        const lv_coord_t spark_w = w - 2 * pad;
        lv_obj_set_pos(t.spark, pad, spark_y);
        sparkline_resize(t.spark, spark_w, spark_h);
    }

    const int vcount = (cnt <= 1) ? 0 : (cols - 1);
    for (int c = 0; c < 3; c++) {
        if (!s_vlines[c]) continue;
        if (c < vcount) {
            lv_obj_set_pos(s_vlines[c], nudge_vline_x((c + 1) * base_w), 0);
            lv_obj_clear_flag(s_vlines[c], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_vlines[c], LV_OBJ_FLAG_HIDDEN);
        }
    }

    if (s_hline) {
        if (rows > 1) {
            lv_obj_set_pos(s_hline, 0, tile_h - HAIRLINE_H / 2);
            lv_obj_clear_flag(s_hline, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_hline, LV_OBJ_FLAG_HIDDEN);
        }
    }

    screen_watchlist_update_markets(time(NULL));
}

void screen_watchlist_update(int idx, float price, float change_pct) {
    if (idx < 0 || idx >= (int)g_ui_cfg.wl_count || idx >= WL_MAX) return;
    Tile& t = s_tiles[idx];
    if (!t.box) return;

    ui_price_set(t.price, price);

    if (price > 0.0f && isfinite(price)) {
        if (t.last_price > 0.0f && fabsf(price - t.last_price) > 1e-7f) {
            const uint32_t flash_col = (price > t.last_price) ? COL_UP : COL_DOWN;
            ui_set_color_safe(t.price.whole, flash_col);
            t.flash_until_ms = millis() + FLASH_MS;
            t.flashing = true;
        }
        t.last_price = price;

        const float pct = isfinite(change_pct) ? change_pct : 0.0f;
        char cb[12];
        ui_fmt_change(cb, sizeof(cb), pct);
        const uint32_t fg = (pct > 0.0f) ? COL_UP : (pct < 0.0f) ? COL_DOWN : COL_LABEL;
        const uint32_t bg = ui_change_bg_color(pct);
        ui_pill_set(t.change, cb, fg, bg);
        lv_obj_align(t.change.box, LV_ALIGN_TOP_RIGHT, -t.pad, t.pill_y);

        t.has_quote = true;
        t.last_dir  = (pct > 0.0f) ? 1 : (pct < 0.0f) ? -1 : 0;
    } else {
        ui_pill_set(t.change, "--", COL_DIM, COL_SURFACE_HI);
        lv_obj_align(t.change.box, LV_ALIGN_TOP_RIGHT, -t.pad, t.pill_y);
        t.has_quote = false;
        t.last_dir  = 0;
        t.flashing  = false;
        ui_set_color_safe(t.price.whole, COL_TEXT);
    }
}

void screen_watchlist_update_series(int idx, const CandleSeries& s) {
    if (idx < 0 || idx >= (int)g_ui_cfg.wl_count || idx >= WL_MAX) return;
    Tile& t = s_tiles[idx];
    if (!t.spark) return;
    sparkline_set_data(t.spark, &s, t.last_dir);
}

void screen_watchlist_update_markets(time_t now) {
    const int cnt = (g_ui_cfg.wl_count <= WL_MAX) ? (int)g_ui_cfg.wl_count : WL_MAX;
    for (int i = 0; i < cnt; i++) {
        if (!s_tiles[i].dot) continue;
        const MarketSession ses = market_session((Market)g_ui_cfg.wl[i].market, now);
        const uint32_t hex = (ses == SES_OPEN) ? COL_UP : (ses == SES_CLOSED) ? COL_FAINT : COL_YELLOW;
        ui_set_bg_color_safe(s_tiles[i].dot, hex);
    }
}

void screen_watchlist_tick(unsigned long now_ms) {
    const int cnt = (g_ui_cfg.wl_count <= WL_MAX) ? (int)g_ui_cfg.wl_count : WL_MAX;
    for (int i = 0; i < cnt; i++) {
        Tile& t = s_tiles[i];
        if (!t.flashing) continue;
        if ((long)(now_ms - t.flash_until_ms) >= 0) {
            t.flashing = false;
            ui_set_color_safe(t.price.whole, COL_TEXT);
        }
    }
}
