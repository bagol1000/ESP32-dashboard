#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include "screen_chart.h"
#include "ui_common.h"
#include "widget_candles.h"

// Left info panel (236 px) | hairline | candle widget
static const lv_coord_t PANEL_W = 236;
static const lv_coord_t PX      = 18;    // panel padding

static lv_obj_t* s_pair    = NULL;
static UiPrice   s_price;
static lv_obj_t* s_change  = NULL;
static lv_obj_t* s_abs     = NULL;
static lv_obj_t* s_ohlc[4] = {NULL};
static lv_obj_t* s_updated = NULL;
static lv_obj_t* s_candles = NULL;

lv_obj_t* screen_chart_create() {
    lv_obj_t* scr;
    lv_obj_t* cont = ui_screen_create(&scr);

    s_pair = ui_caps_label(cont, "BTC / USDT", COL_LABEL);
    lv_obj_set_pos(s_pair, PX, 16);

    s_price = ui_price_create(cont, &font_light_44, &font_light_20, PX, 38);

    s_change = ui_label(cont, "--", COL_DIM, &font_reg_16);
    lv_obj_set_pos(s_change, PX, 92);
    s_abs = ui_label(cont, "", COL_DIM, &font_reg_14);
    lv_obj_align_to(s_abs, s_change, LV_ALIGN_OUT_RIGHT_BOTTOM, 10, -1);

    static const char* names[4] = {"OPEN", "HIGH", "LOW", "CLOSE"};
    for (int i = 0; i < 4; i++) {
        lv_coord_t x = PX + (i % 2) * 104;
        lv_coord_t y = 132 + (i / 2) * 50;
        lv_obj_t* l = ui_caps_label(cont, names[i], COL_LABEL);
        lv_obj_set_pos(l, x, y);
        s_ohlc[i] = ui_label(cont, "--", COL_VALUE, &font_reg_16);
        lv_obj_set_pos(s_ohlc[i], x, y + 17);
    }

    s_updated = ui_caps_label(cont, "", COL_DIM);
    lv_obj_set_pos(s_updated, PX, 252);

    ui_vline(cont, PANEL_W, 10, CONTENT_H - 20, COL_DIV);

    s_candles = candles_create(cont, SCREEN_WIDTH - PANEL_W - 24, CONTENT_H - 16);
    lv_obj_set_pos(s_candles, PANEL_W + 12, 10);

    if (DBG) Serial.println("[ScrChart] Created");
    return scr;
}

static void fmt_level(char* buf, size_t sz, float v) {
    if (v >= 1000.0f) ui_fmt_thousands(buf, (int)sz, lroundf(v));
    else              snprintf(buf, sz, "%.2f", v);
}

void screen_chart_show(int idx, const CandleSeries& s) {
    if (!s_candles) return;

    char buf[32];
    if (idx >= 0 && idx < USER_WL_COUNT) {
        snprintf(buf, sizeof(buf), "%s / %s", USER_WL[idx], idx < CRYPTO_COUNT ? "USDT" : "USD");
        ui_label_set_text_safe(s_pair, buf);
    }

    candles_set_data(s_candles, &s);

    if (!s.valid || s.count < 2) {
        ui_price_set(s_price, 0.0f);
        ui_label_set_text_safe(s_change, "--");
        ui_set_color_safe(s_change, COL_DIM);
        ui_label_set_text_safe(s_abs, "");
        for (int i = 0; i < 4; i++) ui_label_set_text_safe(s_ohlc[i], "--");
        ui_label_set_text_safe(s_updated, "");
        return;
    }

    const Candle& first = s.k[0];
    const Candle& last  = s.k[s.count - 1];
    float hi = s.k[0].h, lo = s.k[0].l;
    for (int i = 1; i < s.count; i++) {
        if (s.k[i].h > hi) hi = s.k[i].h;
        if (s.k[i].l < lo) lo = s.k[i].l;
    }

    ui_price_set(s_price, last.c);

    float diff = last.c - first.o;
    float pct = first.o > 0.0f ? diff / first.o * 100.0f : 0.0f;
    ui_fmt_change(buf, sizeof(buf), pct);
    ui_label_set_text_safe(s_change, buf);
    ui_set_change_color(s_change, pct);

    char lvl[20];
    fmt_level(lvl, sizeof(lvl), fabsf(diff));
    snprintf(buf, sizeof(buf), "%s%s", diff >= 0 ? "+" : "-", lvl);
    ui_label_set_text_safe(s_abs, buf);
    lv_obj_align_to(s_abs, s_change, LV_ALIGN_OUT_RIGHT_BOTTOM, 10, -1);

    const float v[4] = {first.o, hi, lo, last.c};
    for (int i = 0; i < 4; i++) {
        fmt_level(lvl, sizeof(lvl), v[i]);
        ui_label_set_text_safe(s_ohlc[i], lvl);
    }

    snprintf(buf, sizeof(buf), "UPDATED %s", s.updated);
    ui_label_set_text_safe(s_updated, buf);
}
