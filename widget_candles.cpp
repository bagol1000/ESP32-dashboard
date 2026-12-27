#include <Arduino.h>
#include <cmath>
#include <cstring>
#include "widget_candles.h"
#include "ui_theme.h"

// Minimal Standard Redesign candlestick widget (finboard-handoff/prototyp/Lcd.dc.html):
// Single LV_EVENT_DRAW_MAIN handler, zero child objects, zero alpha blending (LV_OPA_COVER).
// Designed for the 600 x 306 left plot area of the Candles screen (above the y = 306 progress bar).
static const int        MIN_SLOTS   = 44;                     // avoid over-stretching sparse series
static const lv_coord_t VOL_MIN_H   = 6;                      // min volume bar height (px)
static const lv_coord_t VOL_MAX_H   = 56;                     // max volume bar height (px)
static const float      EMA9_ALPHA  = 2.0f / (9.0f + 1.0f);   // EMA(9) smoothing factor (0.2)
static const float      EMA20_ALPHA = 2.0f / (20.0f + 1.0f);  // EMA(20) smoothing factor (~0.0952)

struct CandleWidget {
    CandleSeries s;
    uint8_t      flags;
    int8_t       trend;   // > 0 up, < 0 down, 0 auto (stored for API parity)
};

// Mirrored in tests/host/math.test.mjs
static lv_coord_t price_to_y(float v, float lo, float hi, lv_coord_t top, lv_coord_t h) {
    if (hi - lo < 1e-9f) return top + h / 2;
    lv_coord_t y = top + (lv_coord_t)lroundf((hi - v) * (float)(h - 1) / (hi - lo));
    if (y < top) y = top;
    if (y > top + h - 1) y = top + h - 1;
    return y;
}

// Centre x of candle i (0 = oldest) on a whole-pixel grid, newest candle at the right edge.
// Mirrored in tests/host/math.test.mjs
static lv_coord_t candle_xc(int i, int count, lv_coord_t x_right, lv_coord_t cw) {
    return x_right - (lv_coord_t)(count - 1 - i) * cw - cw / 2;
}

// Opaque integer-coordinate rectangle (LV_OPA_COVER, no alpha blending).
static void fill_rect(lv_draw_ctx_t* ctx, lv_coord_t x1, lv_coord_t y1, lv_coord_t x2, lv_coord_t y2,
                      lv_color_t col) {
    if (x2 < x1 || y2 < y1) return;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color     = col;
    d.bg_opa       = LV_OPA_COVER;
    d.border_width = 0;
    d.radius       = 0;
    lv_area_t a = { x1, y1, x2, y2 };
    lv_draw_rect(ctx, &d, &a);
}

static void draw_cb(lv_event_t* e) {
    lv_obj_t* obj = lv_event_get_target(e);
    CandleWidget* w = (CandleWidget*)lv_obj_get_user_data(obj);
    lv_draw_ctx_t* ctx = lv_event_get_draw_ctx(e);
    if (!w || !ctx) return;

    lv_area_t c;
    lv_obj_get_coords(obj, &c);
    const lv_coord_t x0 = c.x1, y0 = c.y1;
    const lv_coord_t W = lv_area_get_width(&c), H = lv_area_get_height(&c);
    if (W <= 0 || H <= 0) return;

    // Solid opaque background
    fill_rect(ctx, x0, y0, x0 + W - 1, y0 + H - 1, lv_color_hex(COL_BG));

    const CandleSeries& s = w->s;
    if (!s.valid || s.count < 2) {
        const lv_font_t* font = STD_FONT_28;
        const lv_coord_t fh = font->line_height;
        lv_draw_label_dsc_t d;
        lv_draw_label_dsc_init(&d);
        d.font  = font;
        d.color = lv_color_hex(COL_MUTE);
        d.align = LV_TEXT_ALIGN_CENTER;
        d.opa   = LV_OPA_COVER;
        lv_area_t a = {
            x0,
            (lv_coord_t)(y0 + (H - fh) / 2),
            (lv_coord_t)(x0 + W - 1),
            (lv_coord_t)(y0 + (H + fh) / 2)
        };
        lv_draw_label(ctx, &d, &a, "\xC5\x81" "adowanie wykresu...", NULL);
        return;
    }

    // 3 horizontal 2 px gridlines at y = 66, 134, 202 across full plot width
    const lv_color_t c_line = lv_color_hex(COL_LINE);
    static const lv_coord_t GRID_Y[3] = { 66, 134, 202 };
    for (int g = 0; g < 3; g++) {
        const lv_coord_t gy = y0 + GRID_Y[g];
        if (gy + HAIRLINE_H - 1 < y0 + H) {
            fill_rect(ctx, x0, gy, x0 + W - 1, gy + HAIRLINE_H - 1, c_line);
        }
    }

    int count = s.count;
    if (count > CANDLE_MAX) count = CANDLE_MAX;

    const lv_coord_t x_left   = x0 + 10;
    const lv_coord_t x_right  = x0 + W - 10;
    const lv_coord_t plot_w   = x_right - x_left + 1;
    const lv_coord_t plot_top = y0 + 18;
    const lv_coord_t plot_bot = (y0 + 224 < y0 + H - 1) ? (y0 + 224) : (y0 + H - 1);
    const lv_coord_t plot_h   = plot_bot - plot_top + 1;
    const lv_coord_t vol_bot  = (y0 + 302 < y0 + H - 1) ? (y0 + 302) : (y0 + H - 1);
    if (plot_w < 12 || plot_h < 12) return;

    // Integer slot pitch + odd body width (3..9 px) with >= 2 px gap between bodies.
    // Fits 44..64 candles cleanly across x = 10..590 without overlap.
    const int slots = (count > MIN_SLOTS) ? count : MIN_SLOTS;
    lv_coord_t cw = plot_w / slots;
    if (cw < 5) cw = 5;
    lv_coord_t bw = (lv_coord_t)lroundf((float)cw * 0.75f);
    if (bw > 9) bw = 9;
    if (bw > cw - 2) bw = cw - 2;
    if ((bw & 1) == 0) bw--;
    if (bw < 3) bw = 3;

    // First candle that fits inside [x_left..x_right]
    int first_vis = 0;
    for (int i = count - 1; i >= 0; i--) {
        const lv_coord_t xc = candle_xc(i, count, x_right, cw);
        if (xc - bw / 2 < x_left) {
            first_vis = i + 1;
            break;
        }
    }
    if (first_vis >= count) return;

    // Price range across visible candles (with 4 % vertical padding) + max volume
    float lo = s.k[first_vis].l;
    float hi = s.k[first_vis].h;
    float vmax = 0.0f;
    for (int i = first_vis; i < count; i++) {
        if (s.k[i].l < lo) lo = s.k[i].l;
        if (s.k[i].h > hi) hi = s.k[i].h;
        if (s.k[i].v > vmax) vmax = s.k[i].v;
    }
    float pad = (hi - lo) * 0.04f;
    if (pad <= 0.0f) pad = fabsf(hi) * 0.001f + 0.01f;
    lo -= pad;
    hi += pad;

    const bool show_vol   = (w->flags & CHART_FLAG_VOLUME) != 0;
    const bool show_ema9  = (w->flags & CHART_FLAG_EMA9) != 0;
    const bool show_ema20 = (w->flags & CHART_FLAG_EMA20) != 0;

    // Volume bars: bottom-aligned at y = 302, heights 6..56 px, solid pre-mixed COL_VOL_BAR
    if (show_vol && vmax > 0.0f) {
        const lv_color_t c_vol = lv_color_hex(COL_VOL_BAR);
        for (int i = first_vis; i < count; i++) {
            const float v = s.k[i].v;
            if (!(v > 0.0f) || !isfinite(v)) continue;
            lv_coord_t vh = VOL_MIN_H + (lv_coord_t)lroundf((v / vmax) * (float)(VOL_MAX_H - VOL_MIN_H));
            if (vh < VOL_MIN_H) vh = VOL_MIN_H;
            if (vh > VOL_MAX_H) vh = VOL_MAX_H;
            const lv_coord_t xc = candle_xc(i, count, x_right, cw);
            fill_rect(ctx, xc - bw / 2, vol_bot - vh + 1, xc + bw / 2, vol_bot, c_vol);
        }
    }

    // Candles: 2 px vertical wicks + odd-width solid bodies (min 2 px height for doji)
    const lv_color_t c_up   = lv_color_hex(COL_UP);
    const lv_color_t c_down = lv_color_hex(COL_DOWN);
    for (int i = first_vis; i < count; i++) {
        const Candle& k = s.k[i];
        const lv_color_t col = (k.c >= k.o) ? c_up : c_down;
        const lv_coord_t xc  = candle_xc(i, count, x_right, cw);

        lv_coord_t yh = price_to_y(k.h, lo, hi, plot_top, plot_h);
        lv_coord_t yl = price_to_y(k.l, lo, hi, plot_top, plot_h);
        if (yl < yh) {
            lv_coord_t tmp = yh;
            yh = yl;
            yl = tmp;
        }
        fill_rect(ctx, xc, yh, xc + 1, yl, col);

        const float top_p = (k.o > k.c) ? k.o : k.c;
        const float bot_p = (k.o > k.c) ? k.c : k.o;
        lv_coord_t yt = price_to_y(top_p, lo, hi, plot_top, plot_h);
        lv_coord_t yb = price_to_y(bot_p, lo, hi, plot_top, plot_h);
        if (yb < yt + 1) {
            yb = yt + 1;
            if (yb > plot_bot) {
                yb = plot_bot;
                yt = yb - 1;
            }
        }
        fill_rect(ctx, xc - bw / 2, yt, xc + bw / 2, yb, col);
    }

    // EMA overlays computed across the full series; EMA(20) first so EMA(9) sits on top.
    auto draw_ema = [&](float alpha, uint32_t col) {
        lv_draw_line_dsc_t ld;
        lv_draw_line_dsc_init(&ld);
        ld.color       = lv_color_hex(col);
        ld.width       = 3;
        ld.opa         = LV_OPA_COVER;
        ld.round_start = 1;
        ld.round_end   = 1;

        float ema = s.k[0].c;
        lv_point_t prev_pt = { 0, 0 };
        bool has_prev = false;
        for (int i = 0; i < count; i++) {
            if (i > 0) ema = alpha * s.k[i].c + (1.0f - alpha) * ema;
            if (i < first_vis) continue;
            lv_point_t pt = {
                candle_xc(i, count, x_right, cw),
                price_to_y(ema, lo, hi, plot_top, plot_h)
            };
            if (has_prev) lv_draw_line(ctx, &ld, &prev_pt, &pt);
            prev_pt = pt;
            has_prev = true;
        }
    };
    if (show_ema20) draw_ema(EMA20_ALPHA, COL_MUTE);
    if (show_ema9)  draw_ema(EMA9_ALPHA,  COL_ACCENT);
}

static void delete_cb(lv_event_t* e) {
    lv_obj_t* obj = lv_event_get_target(e);
    void* w = lv_obj_get_user_data(obj);
    if (w) lv_mem_free(w);
    lv_obj_set_user_data(obj, NULL);
}

lv_obj_t* candles_create(lv_obj_t* parent, lv_coord_t w, lv_coord_t h) {
    lv_obj_t* obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_bg_color(obj, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    CandleWidget* cw = (CandleWidget*)lv_mem_alloc(sizeof(CandleWidget));
    LV_ASSERT_MALLOC(cw);
    if (cw) {
        memset(cw, 0, sizeof(CandleWidget));
        cw->flags = CHART_FLAGS_ALL;
        cw->trend = 0;
    }
    lv_obj_set_user_data(obj, cw);

    lv_obj_add_event_cb(obj, draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(obj, delete_cb, LV_EVENT_DELETE, NULL);
    return obj;
}

void candles_set_data(lv_obj_t* obj, const CandleSeries* s) {
    if (!obj) return;
    CandleWidget* w = (CandleWidget*)lv_obj_get_user_data(obj);
    if (!w) return;
    if (s) w->s = *s;
    else   w->s.valid = false;
    lv_obj_invalidate(obj);
}

void candles_set_flags(lv_obj_t* obj, uint8_t flags) {
    if (!obj) return;
    CandleWidget* w = (CandleWidget*)lv_obj_get_user_data(obj);
    if (!w || w->flags == flags) return;
    w->flags = flags;
    lv_obj_invalidate(obj);
}

void candles_set_trend(lv_obj_t* obj, int dir) {
    if (!obj) return;
    CandleWidget* w = (CandleWidget*)lv_obj_get_user_data(obj);
    if (!w) return;
    int8_t t = (dir > 0) ? 1 : (dir < 0) ? -1 : 0;
    if (w->trend == t) return;
    w->trend = t;
    lv_obj_invalidate(obj);
}
