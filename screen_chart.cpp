#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include "screen_chart.h"
#include "ui_common.h"
#include "ui_std.h"
#include "widget_candles.h"

// Redesigned Standard Candles screen (820 x 306 safe canvas above 5 px progress bar & 9 px black mask):
//   - Left 600 x 306: candlestick chart (nice_step price axis, dashed last price, H/L callouts,
//     candle-colored volume bars, EMA9/EMA20, time axis)
//   - 2 px vertical divider at x = 600
//   - Right 218 x 306 sidebar (inner x = 618..803, w = 186):
//     symbol, Polish-formatted price, daily % change, Low-High range bar + L/H values,
//     EMA legend, RSI(14) + interval, and Watchlist cycle position bars.
static const lv_coord_t CHART_W = 600;
static const lv_coord_t SIDE_X  = CHART_W + HAIRLINE_H + 16;   // 618
static const lv_coord_t SIDE_W  = STD_SCREEN_W - SIDE_X - 16;  // 186
static const lv_coord_t TRACK_Y = 164;
static const lv_coord_t TRACK_H = 8;
static const lv_coord_t MARK_W  = 4;
static const lv_coord_t MARK_H  = 16;

static lv_obj_t*        s_candles        = NULL;
static lv_obj_t*        s_sym            = NULL;
static lv_obj_t*        s_price          = NULL;
static lv_obj_t*        s_change         = NULL;
static lv_obj_t*        s_range_fill     = NULL;
static lv_obj_t*        s_range_mark     = NULL;
static lv_obj_t*        s_range_lo       = NULL;
static lv_obj_t*        s_range_hi       = NULL;
static lv_obj_t*        s_ema9           = NULL;
static lv_obj_t*        s_ema20          = NULL;
static lv_obj_t*        s_meta           = NULL;
static lv_obj_t*        s_cycle[WL_MAX]  = {NULL};
static const lv_font_t* s_sym_font       = NULL;
static const lv_font_t* s_price_font     = NULL;

static int              s_shown_idx      = -1;
static bool             s_has_series     = false;
static float            s_series_open    = 0.0f;
static float            s_series_close   = 0.0f;
static float            s_series_hi      = 0.0f;
static float            s_series_lo      = 0.0f;

// Wilder-smoothed RSI(14); returns -1.0f when fewer than 15 candles are available.
// Mirrored in tests/host/math.test.mjs
static float compute_rsi14(const Candle* k, int count) {
    if (!k || count < 15) return -1.0f;
    float gain = 0.0f, loss = 0.0f;
    for (int i = 1; i <= 14; i++) {
        float d = k[i].c - k[i - 1].c;
        if (d > 0.0f) gain += d;
        else if (d < 0.0f) loss -= d;
    }
    float avg_gain = gain / 14.0f;
    float avg_loss = loss / 14.0f;
    for (int i = 15; i < count; i++) {
        float d = k[i].c - k[i - 1].c;
        float g = (d > 0.0f) ? d : 0.0f;
        float l = (d < 0.0f) ? -d : 0.0f;
        avg_gain = (avg_gain * 13.0f + g) / 14.0f;
        avg_loss = (avg_loss * 13.0f + l) / 14.0f;
    }
    if (avg_gain == 0.0f && avg_loss == 0.0f) return 50.0f;
    if (avg_loss == 0.0f) return 100.0f;
    return 100.0f - (100.0f / (1.0f + avg_gain / avg_loss));
}

static void set_font_if_changed(lv_obj_t* lbl, const lv_font_t*& cur, const lv_font_t* next) {
    if (!lbl || !next || cur == next) return;
    lv_obj_set_style_text_font(lbl, next, 0);
    cur = next;
}

static const lv_font_t* pick_symbol_font(const char* sym) {
    if (!sym || !sym[0]) return STD_FONT_36B;
    const size_t len = strlen(sym);
    if (len < 6 && lv_txt_get_width(sym, (uint32_t)len, STD_FONT_36B, 0, LV_TEXT_FLAG_NONE) <= SIDE_W) {
        return STD_FONT_36B;
    }
    if (lv_txt_get_width(sym, (uint32_t)len, STD_FONT_32, 0, LV_TEXT_FLAG_NONE) <= SIDE_W) {
        return STD_FONT_32;
    }
    return STD_FONT_28;
}

static const lv_font_t* pick_price_font(const char* txt) {
    if (!txt || !txt[0]) return STD_FONT_54;
    const size_t len = strlen(txt);
    if (len <= 6 && lv_txt_get_width(txt, (uint32_t)len, STD_FONT_54, 0, LV_TEXT_FLAG_NONE) <= SIDE_W) {
        return STD_FONT_54;
    }
    if (lv_txt_get_width(txt, (uint32_t)len, STD_FONT_44N, 0, LV_TEXT_FLAG_NONE) <= SIDE_W) {
        return STD_FONT_44N;
    }
    return STD_FONT_36N;
}

lv_obj_t* screen_chart_create() {
    lv_obj_t* scr = NULL;
    lv_obj_t* safe = std_screen_create(&scr, COL_BG);
    std_screen_mark_fullbleed(SCR_CHART, true);

    s_candles = candles_create(safe, CHART_W, STD_CONTENT_H);
    lv_obj_set_pos(s_candles, 0, 0);

    std_vline(safe, CHART_W, 0, STD_CONTENT_H, COL_LINE);

    // Top stack (x = 618, width = 186)
    s_sym_font   = STD_FONT_36B;
    s_price_font = STD_FONT_54;

    s_sym = std_label(safe, "", COL_TEXT, s_sym_font);
    lv_obj_set_pos(s_sym, SIDE_X, 12);

    s_price = std_label(safe, STD_EMDASH, COL_TEXT, s_price_font);
    lv_obj_set_pos(s_price, SIDE_X, 56);

    s_change = std_label(safe, STD_EMDASH, COL_MUTE, STD_FONT_32);
    lv_obj_set_pos(s_change, SIDE_X, 114);

    // Middle: Low-High range bar + low/high numeric bounds (y = 160..200)
    std_box(safe, SIDE_X, TRACK_Y, SIDE_W, TRACK_H, COL_LINE, 4);

    s_range_fill = std_box(safe, SIDE_X, TRACK_Y, 0, TRACK_H, COL_UP, 4);
    lv_obj_add_flag(s_range_fill, LV_OBJ_FLAG_HIDDEN);

    s_range_mark = std_box(safe, SIDE_X, TRACK_Y - (MARK_H - TRACK_H) / 2, MARK_W, MARK_H, COL_TEXT, 2);
    lv_obj_add_flag(s_range_mark, LV_OBJ_FLAG_HIDDEN);

    s_range_lo = std_label(safe, STD_EMDASH, COL_MUTE, STD_FONT_20N);
    lv_obj_set_pos(s_range_lo, SIDE_X, 178);

    s_range_hi = std_label(safe, STD_EMDASH, COL_MUTE, STD_FONT_20N);
    lv_obj_set_width(s_range_hi, SIDE_W / 2 + 12);
    lv_obj_set_style_text_align(s_range_hi, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(s_range_hi, SIDE_X + SIDE_W - (SIDE_W / 2 + 12), 178);

    // Bottom stack: color-coded EMA9/EMA20 legend, crisp RSI + interval, Watchlist cycle bars
    s_ema9 = std_label(safe, "", COL_EMA, STD_FONT_24);
    lv_obj_set_pos(s_ema9, SIDE_X, 212);

    s_ema20 = std_label(safe, "", COL_EMA20, STD_FONT_24);
    lv_obj_set_pos(s_ema20, SIDE_X + 86, 212);

    s_meta = std_label(safe, "", COL_TEXT, STD_FONT_24);
    lv_obj_set_pos(s_meta, SIDE_X, 244);

    // Up to WL_MAX (8) cycle indicator bars at y = 284..289
    for (int i = 0; i < WL_MAX; i++) {
        s_cycle[i] = std_box(safe, SIDE_X + i * 24, 284, 18, 6, COL_LINE, 2);
        lv_obj_add_flag(s_cycle[i], LV_OBJ_FLAG_HIDDEN);
    }

    if (DBG) Serial.println("[ScrChart] Created (Standard + axes/range/cycle)");
    return scr;
}

static void update_cycle_bars(int active_idx) {
    const int cnt = (g_ui_cfg.wl_count <= WL_MAX) ? (int)g_ui_cfg.wl_count : WL_MAX;
    if (cnt <= 1) {
        for (int i = 0; i < WL_MAX; i++) {
            if (s_cycle[i]) lv_obj_add_flag(s_cycle[i], LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }
    const lv_coord_t gap = 5;
    lv_coord_t bar_w = (SIDE_W - (cnt - 1) * gap) / cnt;
    if (bar_w < 8) bar_w = 8;
    for (int i = 0; i < WL_MAX; i++) {
        if (!s_cycle[i]) continue;
        if (i < cnt) {
            lv_obj_set_pos(s_cycle[i], SIDE_X + i * (bar_w + gap), 284);
            lv_obj_set_size(s_cycle[i], bar_w, 6);
            ui_set_bg_color_safe(s_cycle[i], (i == active_idx) ? COL_ACCENT : COL_LINE);
            lv_obj_clear_flag(s_cycle[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_cycle[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void update_range_bar(float disp_price, int dir) {
    if (!s_range_fill || !s_range_mark) return;
    if (!s_has_series || !(s_series_hi > s_series_lo)) {
        lv_obj_add_flag(s_range_fill, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_range_mark, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    float ratio = (disp_price - s_series_lo) / (s_series_hi - s_series_lo);
    if (ratio < 0.0f) ratio = 0.0f;
    if (ratio > 1.0f) ratio = 1.0f;

    lv_coord_t fill_w = (lv_coord_t)lroundf(ratio * (float)SIDE_W);
    if (fill_w > 0) {
        if (lv_obj_get_width(s_range_fill) != fill_w) lv_obj_set_width(s_range_fill, fill_w);
        ui_set_bg_color_safe(s_range_fill, (dir < 0) ? COL_DOWN : COL_UP);
        lv_obj_clear_flag(s_range_fill, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_range_fill, LV_OBJ_FLAG_HIDDEN);
    }

    lv_coord_t mk_x = SIDE_X + fill_w - MARK_W / 2;
    if (mk_x < SIDE_X)                   mk_x = SIDE_X;
    if (mk_x > SIDE_X + SIDE_W - MARK_W) mk_x = SIDE_X + SIDE_W - MARK_W;
    if (lv_obj_get_x(s_range_mark) != mk_x) lv_obj_set_x(s_range_mark, mk_x);
    lv_obj_clear_flag(s_range_mark, LV_OBJ_FLAG_HIDDEN);
}

// Updates headline price, % change, range position, and chart trend.
static void apply_quote_ui(const AssetData* quote) {
    float disp_price = s_series_close;
    float pct        = 0.0f;
    int   dir        = 0;

    if (quote && quote->valid && quote->price > 0.0f && isfinite(quote->price)) {
        disp_price = quote->price;
        pct        = isfinite(quote->change_pct) ? quote->change_pct : 0.0f;
        dir        = (pct > 0.0f) ? 1 : (pct < 0.0f) ? -1 : 0;
    } else {
        const float diff = s_series_close - s_series_open;
        pct = (s_series_open > 0.0f) ? (diff / s_series_open * 100.0f) : 0.0f;
        dir = (diff > 0.0f) ? 1 : (diff < 0.0f) ? -1 : 0;
    }

    char pbuf[24];
    std_fmt_price(pbuf, sizeof(pbuf), disp_price);
    set_font_if_changed(s_price, s_price_font, pick_price_font(pbuf));
    ui_label_set_text_safe(s_price, pbuf);

    char cbuf[20];
    std_fmt_pct(cbuf, sizeof(cbuf), pct, 2);
    ui_label_set_text_safe(s_change, cbuf);
    ui_set_color_safe(s_change, std_change_color(pct));

    update_range_bar(disp_price, dir);
    candles_set_trend(s_candles, dir);
}

void screen_chart_show(int idx, const CandleSeries& s, const AssetData* quote) {
    if (!s_candles) return;

    s_shown_idx = idx;
    update_cycle_bars(idx);

    const char* sym = "";
    if (idx >= 0 && idx < (int)g_ui_cfg.wl_count) {
        sym = g_ui_cfg.wl[idx].symbol;
    } else if (s.symbol[0]) {
        sym = s.symbol;
    }
    set_font_if_changed(s_sym, s_sym_font, pick_symbol_font(sym));
    ui_label_set_text_safe(s_sym, sym);

    const uint8_t flags      = g_ui_cfg.chart_flags;
    const bool    show_ema9  = (flags & CHART_FLAG_EMA9) != 0;
    const bool    show_ema20 = (flags & CHART_FLAG_EMA20) != 0;
    const bool    show_rsi   = (flags & CHART_FLAG_RSI14) != 0;

    if (show_ema9) {
        ui_label_set_text_safe(s_ema9, "EMA 9");
        lv_obj_clear_flag(s_ema9, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_ema9, LV_OBJ_FLAG_HIDDEN);
    }
    if (show_ema20) {
        ui_label_set_text_safe(s_ema20, "EMA 20");
        lv_obj_set_pos(s_ema20, show_ema9 ? (SIDE_X + 82) : SIDE_X, 212);
        lv_obj_clear_flag(s_ema20, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_ema20, LV_OBJ_FLAG_HIDDEN);
    }

    const char* iv = s.interval[0] ? s.interval : g_ui_cfg.interval;

    candles_set_flags(s_candles, flags);
    candles_set_data(s_candles, &s);

    if (!s.valid || s.count < 2) {
        s_has_series = false;
        candles_set_trend(s_candles, 0);
        set_font_if_changed(s_price, s_price_font, STD_FONT_54);
        ui_label_set_text_safe(s_price, STD_EMDASH);
        ui_label_set_text_safe(s_change, STD_EMDASH);
        ui_set_color_safe(s_change, COL_MUTE);
        ui_label_set_text_safe(s_range_lo, STD_EMDASH);
        ui_label_set_text_safe(s_range_hi, STD_EMDASH);
        lv_obj_add_flag(s_range_fill, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_range_mark, LV_OBJ_FLAG_HIDDEN);
        ui_label_set_text_safe(s_meta, iv ? iv : "");
        ui_set_color_safe(s_meta, COL_MUTE);
        return;
    }

    float hi = s.k[0].h, lo = s.k[0].l;
    for (int i = 1; i < s.count; i++) {
        if (s.k[i].h > hi) hi = s.k[i].h;
        if (s.k[i].l < lo) lo = s.k[i].l;
    }

    char lbuf[20], hbuf[20];
    std_fmt_price(lbuf, sizeof(lbuf), lo);
    std_fmt_price(hbuf, sizeof(hbuf), hi);
    ui_label_set_text_safe(s_range_lo, lbuf);
    ui_label_set_text_safe(s_range_hi, hbuf);

    char mbuf[28];
    const float rsi = show_rsi ? compute_rsi14(s.k, s.count) : -1.0f;
    uint32_t meta_col = COL_TEXT;
    if (show_rsi && rsi >= 0.0f) {
        if (iv && iv[0]) snprintf(mbuf, sizeof(mbuf), "RSI %ld " STD_MDOT " %s", lroundf(rsi), iv);
        else             snprintf(mbuf, sizeof(mbuf), "RSI %ld", lroundf(rsi));
        if (rsi >= 70.0f)      meta_col = COL_DOWN;
        else if (rsi <= 30.0f) meta_col = COL_UP;
    } else {
        snprintf(mbuf, sizeof(mbuf), "%s", iv ? iv : "");
        meta_col = COL_MUTE;
    }
    ui_label_set_text_safe(s_meta, mbuf);
    ui_set_color_safe(s_meta, meta_col);

    s_has_series   = true;
    s_series_open  = s.k[0].o;
    s_series_close = s.k[s.count - 1].c;
    s_series_hi    = hi;
    s_series_lo    = lo;

    apply_quote_ui(quote);
}

void screen_chart_update_quote(int idx, const AssetData& quote) {
    if (!s_candles || !s_has_series || idx != s_shown_idx) return;
    apply_quote_ui(&quote);
}
