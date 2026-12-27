#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include "screen_chart.h"
#include "ui_common.h"
#include "market_hours.h"
#include "widget_candles.h"

// Left elevated info panel (236 px) | 1 px divider | candlestick widget
static const lv_coord_t PANEL_W  = 236;
static const lv_coord_t PX       = 18;
static const lv_coord_t TRACK_W  = PANEL_W - 2 * PX;  // 200 px
static const lv_coord_t TRACK_Y  = 136;
static const lv_coord_t TRACK_H  = 6;
static const lv_coord_t MARK_W   = 4;
static const lv_coord_t MARK_H   = 12;

static lv_obj_t* s_pair             = NULL;
static lv_obj_t* s_span             = NULL;
static UiPrice   s_price;
static UiPill    s_change           = {NULL, NULL};
static lv_obj_t* s_abs              = NULL;
static UiPill    s_rsi              = {NULL, NULL};
static lv_obj_t* s_range_fill       = NULL;
static lv_obj_t* s_range_mark       = NULL;
static lv_obj_t* s_ohlc[4]          = {NULL};
static lv_obj_t* s_updated          = NULL;
static lv_obj_t* s_cycle[WL_MAX]    = {NULL};
static lv_obj_t* s_candles          = NULL;

static int       s_shown_idx        = -1;
static bool      s_has_series       = false;
static float     s_series_open      = 0.0f;
static float     s_series_close     = 0.0f;
static float     s_series_hi        = 0.0f;
static float     s_series_lo        = 0.0f;

lv_obj_t* screen_chart_create() {
    lv_obj_t* scr;
    lv_obj_t* cont = ui_screen_create(&scr);

    // Subtle elevated left info panel (LV_OPA_COVER, no alpha blending)
    lv_obj_t* panel = ui_panel(cont, 0, 0, PANEL_W, CONTENT_H);
    lv_obj_set_style_bg_color(panel, lv_color_hex(COL_SURFACE), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);

    // Pair label + timeframe span: y = 10..25 (font_semi_14 = 16 px)
    s_pair = ui_caps_label(panel, "", COL_SYMBOL);
    lv_obj_set_pos(s_pair, PX, 10);
    s_span = ui_caps_label(panel, "", COL_LABEL);
    lv_obj_align(s_span, LV_ALIGN_TOP_RIGHT, -PX, 10);

    // Big price: y = 36..77 (font_light_44 = 42 px)
    s_price = ui_price_create(panel, &font_light_44, &font_reg_22, PX, 36);

    // Tinted % change pill + absolute delta: y = 84..104 (font_med_16 = 17 + 4 pad = 21 px)
    s_change = ui_pill_create(panel, "--", COL_DIM, COL_SURFACE_HI, &font_med_16, 7, 2);
    lv_obj_set_pos(s_change.box, PX, 84);
    s_abs = ui_label(panel, "", COL_LABEL, &font_med_16);
    lv_obj_update_layout(s_change.box);
    lv_obj_align_to(s_abs, s_change.box, LV_ALIGN_OUT_RIGHT_MID, 8, 0);

    // Visual range bar + RSI(14) pill: label y = 114..129, pill y = 111..128, track y = 136..141, marker y = 133..144
    lv_obj_t* range_lbl = ui_caps_label(panel, "RANGE", COL_LABEL);
    lv_obj_set_pos(range_lbl, PX, 114);

    s_rsi = ui_pill_create(panel, "RSI --", COL_DIM, COL_SURFACE_HI, FONT_LABEL, 6, 1);
    lv_obj_align(s_rsi.box, LV_ALIGN_TOP_RIGHT, -PX, 111);

    lv_obj_t* track = ui_panel(panel, PX, TRACK_Y, TRACK_W, TRACK_H);
    lv_obj_set_style_bg_color(track, lv_color_hex(COL_TRACK), 0);
    lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(track, 3, 0);

    s_range_fill = ui_panel(panel, PX, TRACK_Y, 0, TRACK_H);
    lv_obj_set_style_bg_color(s_range_fill, lv_color_hex(COL_UP), 0);
    lv_obj_set_style_bg_opa(s_range_fill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_range_fill, 3, 0);
    lv_obj_add_flag(s_range_fill, LV_OBJ_FLAG_HIDDEN);

    s_range_mark = ui_panel(panel, PX, TRACK_Y - (MARK_H - TRACK_H) / 2, MARK_W, MARK_H);
    lv_obj_set_style_bg_color(s_range_mark, lv_color_hex(COL_WHITE), 0);
    lv_obj_set_style_bg_opa(s_range_mark, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_range_mark, 1, 0);
    lv_obj_add_flag(s_range_mark, LV_OBJ_FLAG_HIDDEN);

    // Compact 2x2 OHLC grid: row 0 = 154..190, row 1 = 198..234
    static const char* names[4] = {"OPEN", "HIGH", "LOW", "CLOSE"};
    for (int i = 0; i < 4; i++) {
        lv_coord_t x = PX + (i % 2) * 102;
        lv_coord_t y = 154 + (i / 2) * 44;
        lv_obj_t* l = ui_caps_label(panel, names[i], COL_LABEL);
        lv_obj_set_pos(l, x, y);
        s_ohlc[i] = ui_label(panel, "--", COL_VALUE, &font_med_18);
        lv_obj_set_pos(s_ohlc[i], x, y + 17);
    }

    // Updated timestamp: y = 244..259
    s_updated = ui_caps_label(panel, "", COL_LABEL);
    lv_obj_set_pos(s_updated, PX, 244);

    // Ticker cycle progress bars: y = 262..265 (up to WL_MAX = 8 x 16x4 px, crisp square edges)
    for (int i = 0; i < WL_MAX; i++) {
        s_cycle[i] = ui_panel(panel, PX + i * 22, 262, 16, 4);
        lv_obj_set_style_bg_color(s_cycle[i], lv_color_hex(COL_FAINT), 0);
        lv_obj_set_style_bg_opa(s_cycle[i], LV_OPA_COVER, 0);
        lv_obj_add_flag(s_cycle[i], LV_OBJ_FLAG_HIDDEN);
    }

    ui_vline(cont, PANEL_W - 1, 0, CONTENT_H, COL_DIV);

    s_candles = candles_create(cont, SCREEN_WIDTH - PANEL_W - 20, CONTENT_H - 14);
    lv_obj_set_pos(s_candles, PANEL_W + 12, 8);

    if (DBG) Serial.println("[ScrChart] Created");
    return scr;
}

static void fmt_level(char* buf, size_t sz, float v) {
    if (v >= 1000.0f)              ui_fmt_thousands(buf, (int)sz, lroundf(v));
    else if (v > 0.0f && v < 1.0f) snprintf(buf, sz, "%.4f", v);
    else                           snprintf(buf, sz, "%.2f", v);
}

// Compact uppercase duration ("45M", "5H", "64D"). Mirrored in tests/host/math.test.mjs
static void fmt_span(char* buf, size_t sz, uint32_t span_sec) {
    if (span_sec < 3600UL) {
        unsigned long m = (span_sec + 30UL) / 60UL;
        if (m < 1UL) m = 1UL;
        snprintf(buf, sz, "%luM", m);
    } else if (span_sec < 86400UL) {
        unsigned long h = (span_sec + 1800UL) / 3600UL;
        snprintf(buf, sz, "%luH", h);
    } else {
        unsigned long d = (span_sec + 43200UL) / 86400UL;
        snprintf(buf, sz, "%luD", d);
    }
}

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

// Absolute daily/24h delta derived from current price and percentage change.
// Mirrored in tests/host/math.test.mjs
static float daily_abs_diff(float price, float pct) {
    if (!isfinite(price) || !isfinite(pct) || price <= 0.0f) return 0.0f;
    float denom = 100.0f + pct;
    if (denom <= 1e-3f) return 0.0f;
    return price * pct / denom;
}

// Updates headline price, % change pill, absolute delta, range bar color and chart trend.
// Prefers the live daily/24h Watchlist quote so Candles stays consistent with Watchlist;
// falls back to the loaded candle window when no quote has arrived yet.
static void apply_quote_ui(const AssetData* quote) {
    float disp_price = s_series_close;
    float pct = 0.0f;
    float diff = 0.0f;
    int   dir = 0;

    if (quote && quote->valid && quote->price > 0.0f && isfinite(quote->price)) {
        disp_price = quote->price;
        pct  = isfinite(quote->change_pct) ? quote->change_pct : 0.0f;
        diff = daily_abs_diff(disp_price, pct);
        dir  = (pct > 0.0f) ? 1 : (pct < 0.0f) ? -1 : 0;
    } else {
        diff = s_series_close - s_series_open;
        pct  = (s_series_open > 0.0f) ? (diff / s_series_open * 100.0f) : 0.0f;
        dir  = (diff > 0.0f) ? 1 : (diff < 0.0f) ? -1 : 0;
    }

    ui_price_set(s_price, disp_price);

    char buf[40];
    ui_fmt_change(buf, sizeof(buf), pct);
    uint32_t chg_fg = (pct > 0.0f) ? COL_UP : (pct < 0.0f) ? COL_DOWN : COL_LABEL;
    ui_pill_set(s_change, buf, chg_fg, ui_change_bg_color(pct));

    char lvl[20];
    fmt_level(lvl, sizeof(lvl), fabsf(diff));
    snprintf(buf, sizeof(buf), "%s%s", diff >= 0.0f ? "+" : "-", lvl);
    ui_label_set_text_safe(s_abs, buf);
    lv_obj_update_layout(s_change.box);
    lv_obj_align_to(s_abs, s_change.box, LV_ALIGN_OUT_RIGHT_MID, 8, 0);

    // Visual range bar: fill up to candle close position + 4x12 white indicator marker
    float span = s_series_hi - s_series_lo;
    float ratio = (span > 1e-9f) ? (s_series_close - s_series_lo) / span : 0.5f;
    if (ratio < 0.0f) ratio = 0.0f;
    if (ratio > 1.0f) ratio = 1.0f;

    lv_coord_t fill_w = (lv_coord_t)lroundf(ratio * (float)TRACK_W);
    if (fill_w > 0) {
        lv_obj_clear_flag(s_range_fill, LV_OBJ_FLAG_HIDDEN);
        if (lv_obj_get_width(s_range_fill) != fill_w) lv_obj_set_width(s_range_fill, fill_w);
        ui_set_bg_color_safe(s_range_fill, diff >= 0.0f ? COL_UP : COL_DOWN);
    } else {
        lv_obj_add_flag(s_range_fill, LV_OBJ_FLAG_HIDDEN);
    }

    lv_coord_t mk_x = PX + fill_w - MARK_W / 2;
    if (mk_x < PX) mk_x = PX;
    if (mk_x > PX + TRACK_W - MARK_W) mk_x = PX + TRACK_W - MARK_W;
    lv_obj_clear_flag(s_range_mark, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_x(s_range_mark, mk_x);

    candles_set_trend(s_candles, dir);
}

void screen_chart_show(int idx, const CandleSeries& s, const AssetData* quote) {
    if (!s_candles) return;

    s_shown_idx = idx;
    char buf[40];
    if (idx >= 0 && idx < g_ui_cfg.wl_count) {
        const WlEntry& e = g_ui_cfg.wl[idx];
        snprintf(buf, sizeof(buf), "%s / %s", e.symbol, market_currency((Market)e.market));
        ui_label_set_text_safe(s_pair, buf);
    }

    // Update ticker cycle progress bars regardless of data validity
    for (int i = 0; i < WL_MAX; i++) {
        if (!s_cycle[i]) continue;
        if (i < g_ui_cfg.wl_count) {
            lv_obj_clear_flag(s_cycle[i], LV_OBJ_FLAG_HIDDEN);
            ui_set_bg_color_safe(s_cycle[i], (i == idx) ? COL_WHITE : COL_FAINT);
        } else {
            lv_obj_add_flag(s_cycle[i], LV_OBJ_FLAG_HIDDEN);
        }
    }

    candles_set_flags(s_candles, g_ui_cfg.chart_flags);
    candles_set_data(s_candles, &s);

    const bool show_rsi = (g_ui_cfg.chart_flags & CHART_FLAG_RSI14) != 0;

    if (!s.valid || s.count < 2) {
        s_has_series = false;
        candles_set_trend(s_candles, 0);
        ui_label_set_text_safe(s_span, "");
        ui_price_set(s_price, 0.0f);
        ui_pill_set(s_change, "--", COL_DIM, COL_SURFACE_HI);
        ui_label_set_text_safe(s_abs, "");
        if (!show_rsi) {
            lv_obj_add_flag(s_rsi.box, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_clear_flag(s_rsi.box, LV_OBJ_FLAG_HIDDEN);
            ui_pill_set(s_rsi, "RSI --", COL_DIM, COL_SURFACE_HI);
            lv_obj_update_layout(s_rsi.box);
            lv_obj_align(s_rsi.box, LV_ALIGN_TOP_RIGHT, -PX, 111);
        }
        lv_obj_add_flag(s_range_fill, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_range_mark, LV_OBJ_FLAG_HIDDEN);
        for (int i = 0; i < 4; i++) ui_label_set_text_safe(s_ohlc[i], "--");
        ui_label_set_text_safe(s_updated, "");
        return;
    }

    // Timeframe + compact span label (top-right, opposite s_pair)
    char iv[8];
    size_t iv_len = 0;
    for (; iv_len < sizeof(iv) - 1 && s.interval[iv_len]; iv_len++) {
        char c = s.interval[iv_len];
        iv[iv_len] = (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
    }
    iv[iv_len] = '\0';
    if (s.t[0] > 1700000000UL && s.t[s.count - 1] > s.t[0]) {
        char sp[16];
        fmt_span(sp, sizeof(sp), s.t[s.count - 1] - s.t[0]);
        if (iv[0]) snprintf(buf, sizeof(buf), "%s \xC2\xB7 %s", iv, sp);
        else       snprintf(buf, sizeof(buf), "%s", sp);
    } else {
        snprintf(buf, sizeof(buf), "%s", iv);
    }
    ui_label_set_text_safe(s_span, buf);
    lv_obj_align(s_span, LV_ALIGN_TOP_RIGHT, -PX, 10);

    // RSI(14) pill (top-right opposite RANGE)
    if (!show_rsi) {
        lv_obj_add_flag(s_rsi.box, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(s_rsi.box, LV_OBJ_FLAG_HIDDEN);
        float rsi = compute_rsi14(s.k, s.count);
        if (rsi < 0.0f) {
            ui_pill_set(s_rsi, "RSI --", COL_DIM, COL_SURFACE_HI);
        } else {
            snprintf(buf, sizeof(buf), "RSI %ld", lroundf(rsi));
            uint32_t fg = COL_LABEL, bg = COL_SURFACE_HI;
            if (rsi >= 70.0f)      { fg = COL_DOWN; bg = COL_DOWN_BG; }
            else if (rsi <= 30.0f) { fg = COL_UP;   bg = COL_UP_BG;   }
            ui_pill_set(s_rsi, buf, fg, bg);
        }
        lv_obj_update_layout(s_rsi.box);
        lv_obj_align(s_rsi.box, LV_ALIGN_TOP_RIGHT, -PX, 111);
    }

    const Candle& first = s.k[0];
    const Candle& last  = s.k[s.count - 1];
    float hi = s.k[0].h, lo = s.k[0].l;
    for (int i = 1; i < s.count; i++) {
        if (s.k[i].h > hi) hi = s.k[i].h;
        if (s.k[i].l < lo) lo = s.k[i].l;
    }

    s_has_series   = true;
    s_series_open  = first.o;
    s_series_close = last.c;
    s_series_hi    = hi;
    s_series_lo    = lo;

    apply_quote_ui(quote);

    char lvl[20];
    const float v[4] = {first.o, hi, lo, last.c};
    for (int i = 0; i < 4; i++) {
        fmt_level(lvl, sizeof(lvl), v[i]);
        ui_label_set_text_safe(s_ohlc[i], lvl);
    }

    snprintf(buf, sizeof(buf), "UPDATED %s", s.updated);
    ui_label_set_text_safe(s_updated, buf);
}

void screen_chart_update_quote(int idx, const AssetData& quote) {
    if (!s_candles || !s_has_series || idx != s_shown_idx) return;
    apply_quote_ui(&quote);
}
