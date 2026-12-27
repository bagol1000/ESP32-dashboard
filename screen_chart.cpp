#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include "screen_chart.h"
#include "ui_common.h"
#include "ui_std.h"
#include "widget_candles.h"

// Redesigned Standard Candles screen (finboard-handoff/prototyp/Lcd.dc.html):
// Full-bleed 820 x 306 safe canvas (above the 5 px progress bar & 9 px ST7701 black guard band):
//   - Left 600 x 306: candlestick chart (gridlines, volume bars, candles, EMA9/EMA20)
//   - 2 px vertical divider at x = 600
//   - Right 218 x 306 info sidebar (pad 22 px 20 px, inner x = 622, width = 178):
//     symbol, Polish-formatted price, daily/24h % change, EMA legend, RSI(14) + interval.
static const lv_coord_t CHART_W = 600;
static const lv_coord_t SIDE_X  = CHART_W + HAIRLINE_H + 20;  // 622
static const lv_coord_t SIDE_W  = STD_SCREEN_W - SIDE_X - 20; // 178

static lv_obj_t*        s_candles      = NULL;
static lv_obj_t*        s_sym          = NULL;
static lv_obj_t*        s_price        = NULL;
static lv_obj_t*        s_change       = NULL;
static lv_obj_t*        s_ema          = NULL;
static lv_obj_t*        s_meta         = NULL;
static const lv_font_t* s_sym_font     = NULL;
static const lv_font_t* s_price_font   = NULL;

static int              s_shown_idx    = -1;
static bool             s_has_series   = false;
static float            s_series_open  = 0.0f;
static float            s_series_close = 0.0f;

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

    // Top stack (x = 622, width = 178)
    s_sym_font   = STD_FONT_36B;
    s_price_font = STD_FONT_54;

    s_sym = std_label(safe, "", COL_TEXT, s_sym_font);
    lv_obj_set_pos(s_sym, SIDE_X, 22);

    s_price = std_label(safe, STD_EMDASH, COL_TEXT, s_price_font);
    lv_obj_set_pos(s_price, SIDE_X, 66);

    s_change = std_label(safe, STD_EMDASH, COL_MUTE, STD_FONT_32);
    lv_obj_set_pos(s_change, SIDE_X, 128);

    // Bottom stack (x = 622, pinned above y = 306 progress bar)
    s_ema = std_label(safe, "", COL_ACCENT, STD_FONT_28);
    lv_obj_set_pos(s_ema, SIDE_X, 228);

    s_meta = std_label(safe, "", COL_MUTE, STD_FONT_28);
    lv_obj_set_pos(s_meta, SIDE_X, 264);

    if (DBG) Serial.println("[ScrChart] Created (Standard Lcd.dc.html)");
    return scr;
}

// Updates headline price, % change and chart trend.
// Prefers the live daily/24h Watchlist quote so Candles stays consistent with Watchlist;
// falls back to the loaded candle window (open -> close) when no quote is available.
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

    candles_set_trend(s_candles, dir);
}

void screen_chart_show(int idx, const CandleSeries& s, const AssetData* quote) {
    if (!s_candles) return;

    s_shown_idx = idx;

    const char* sym = "";
    if (idx >= 0 && idx < (int)g_ui_cfg.wl_count) {
        sym = g_ui_cfg.wl[idx].symbol;
    } else if (s.symbol[0]) {
        sym = s.symbol;
    }
    set_font_if_changed(s_sym, s_sym_font, pick_symbol_font(sym));
    ui_label_set_text_safe(s_sym, sym);

    const uint8_t flags     = g_ui_cfg.chart_flags;
    const bool    show_ema9 = (flags & CHART_FLAG_EMA9) != 0;
    const bool    show_ema20= (flags & CHART_FLAG_EMA20) != 0;
    const bool    show_rsi  = (flags & CHART_FLAG_RSI14) != 0;

    const char* ema_txt = "";
    if (show_ema9 && show_ema20) ema_txt = "EMA 9, 20";
    else if (show_ema9)          ema_txt = "EMA 9";
    else if (show_ema20)         ema_txt = "EMA 20";
    ui_label_set_text_safe(s_ema, ema_txt);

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
        ui_label_set_text_safe(s_meta, iv ? iv : "");
        return;
    }

    char mbuf[28];
    const float rsi = show_rsi ? compute_rsi14(s.k, s.count) : -1.0f;
    if (show_rsi && rsi >= 0.0f) {
        if (iv && iv[0]) snprintf(mbuf, sizeof(mbuf), "RSI %ld " STD_MDOT " %s", lroundf(rsi), iv);
        else             snprintf(mbuf, sizeof(mbuf), "RSI %ld", lroundf(rsi));
    } else {
        snprintf(mbuf, sizeof(mbuf), "%s", iv ? iv : "");
    }
    ui_label_set_text_safe(s_meta, mbuf);

    s_has_series   = true;
    s_series_open  = s.k[0].o;
    s_series_close = s.k[s.count - 1].c;

    apply_quote_ui(quote);
}

void screen_chart_update_quote(int idx, const AssetData& quote) {
    if (!s_candles || !s_has_series || idx != s_shown_idx) return;
    apply_quote_ui(&quote);
}
