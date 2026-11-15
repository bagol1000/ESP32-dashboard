#include <Arduino.h>
#include <time.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "widget_candles.h"
#include "ui_theme.h"

// Geometry inside the widget (pixels)
static const lv_coord_t AXIS_W     = 54;   // right gutter for price labels
static const lv_coord_t TIME_H     = 16;   // bottom row for time labels
static const lv_coord_t VOL_H      = 34;   // volume area height
static const lv_coord_t GAP        = 4;    // gap between price and volume areas
static const int        GRID_ROWS  = 5;
static const int        MIN_SLOTS  = 40;   // few candles are not stretched across the whole width

struct CandleWidget {
    CandleSeries s;
};

// Mirrored in tests/host/math.test.mjs
static lv_coord_t price_to_y(float v, float lo, float hi, lv_coord_t top, lv_coord_t h) {
    if (hi - lo < 1e-9f) return top + h / 2;
    return top + (lv_coord_t)lroundf((hi - v) * (float)(h - 1) / (hi - lo));
}
static float y_to_price(lv_coord_t y, float lo, float hi, lv_coord_t top, lv_coord_t h) {
    return hi - (float)(y - top) * (hi - lo) / (float)(h - 1);
}

static void fmt_axis(char* buf, size_t sz, float v, bool big) {
    if (big) {
        long iv = lroundf(v);
        if (iv >= 1000) snprintf(buf, sz, "%ld,%03ld", iv / 1000, iv % 1000);
        else            snprintf(buf, sz, "%ld", iv);
    } else {
        snprintf(buf, sz, "%.2f", v);
    }
}

static void fill_rect(lv_draw_ctx_t* ctx, lv_coord_t x1, lv_coord_t y1, lv_coord_t x2, lv_coord_t y2,
                      uint32_t col, lv_opa_t opa) {
    if (x2 < x1 || y2 < y1) return;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(col);
    d.bg_opa = opa;
    d.border_width = 0;
    d.radius = 0;
    lv_area_t a = {x1, y1, x2, y2};
    lv_draw_rect(ctx, &d, &a);
}

static void hline(lv_draw_ctx_t* ctx, lv_coord_t x1, lv_coord_t x2, lv_coord_t y, uint32_t col,
                  lv_coord_t dash, lv_coord_t gap, lv_opa_t opa) {
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = lv_color_hex(col);
    d.width = 1;
    d.opa = opa;
    d.dash_width = dash;
    d.dash_gap = gap;
    lv_point_t p1 = {x1, y}, p2 = {x2, y};
    lv_draw_line(ctx, &d, &p1, &p2);
}

static void text(lv_draw_ctx_t* ctx, const char* t, lv_coord_t x1, lv_coord_t y1, lv_coord_t x2,
                 uint32_t col, lv_text_align_t align) {
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = FONT_LABEL;
    d.color = lv_color_hex(col);
    d.align = align;
    lv_area_t a = {x1, y1, x2, (lv_coord_t)(y1 + FONT_LABEL->line_height)};
    lv_draw_label(ctx, &d, &a, t, NULL);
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
    const lv_coord_t plot_w = W - AXIS_W;
    const lv_coord_t plot_h = H - TIME_H - VOL_H - GAP;
    const lv_coord_t vol_top = y0 + plot_h + GAP;

    const CandleSeries& s = w->s;
    if (!s.valid || s.count < 2) {
        text(ctx, "WAITING FOR DATA", x0, y0 + plot_h / 2 - 8, x0 + W, COL_DIM, LV_TEXT_ALIGN_CENTER);
        return;
    }

    // Price range with 4 % padding
    float lo = s.k[0].l, hi = s.k[0].h, vmax = 0.0f;
    for (int i = 0; i < s.count; i++) {
        if (s.k[i].l < lo) lo = s.k[i].l;
        if (s.k[i].h > hi) hi = s.k[i].h;
        if (s.k[i].v > vmax) vmax = s.k[i].v;
    }
    float pad = (hi - lo) * 0.04f;
    if (pad <= 0.0f) pad = hi * 0.001f + 0.01f;
    lo -= pad; hi += pad;
    const bool big = hi >= 1000.0f;

    // Grid + axis labels
    char buf[24];
    for (int r = 1; r < GRID_ROWS; r++) {
        lv_coord_t gy = y0 + (lv_coord_t)(plot_h * r / GRID_ROWS);
        hline(ctx, x0, x0 + plot_w - 1, gy, COL_GRID, 2, 4, LV_OPA_COVER);
        fmt_axis(buf, sizeof(buf), y_to_price(gy, lo, hi, y0, plot_h), big);
        text(ctx, buf, x0 + plot_w + 8, gy - 8, x0 + W - 1, COL_DIM, LV_TEXT_ALIGN_LEFT);
    }

    // Candles (newest at the right edge)
    const int slots = s.count > MIN_SLOTS ? s.count : MIN_SLOTS;
    const float cw = (float)plot_w / (float)slots;
    lv_coord_t bw = (lv_coord_t)lroundf(cw * 0.62f);
    if (bw < 1) bw = 1;
    const int first_slot = slots - s.count;

    for (int i = 0; i < s.count; i++) {
        const Candle& k = s.k[i];
        const uint32_t col = (k.c >= k.o) ? COL_UP : COL_DOWN;
        const lv_coord_t xc = x0 + (lv_coord_t)((first_slot + i + 0.5f) * cw);

        // wick
        fill_rect(ctx, xc, price_to_y(k.h, lo, hi, y0, plot_h), xc, price_to_y(k.l, lo, hi, y0, plot_h),
                  col, LV_OPA_COVER);
        // body
        lv_coord_t yt = price_to_y(k.o > k.c ? k.o : k.c, lo, hi, y0, plot_h);
        lv_coord_t yb = price_to_y(k.o > k.c ? k.c : k.o, lo, hi, y0, plot_h);
        if (yb < yt + 1) yb = yt + 1;
        fill_rect(ctx, xc - bw / 2, yt, xc - bw / 2 + bw - 1, yb, col, LV_OPA_COVER);

        // volume
        if (vmax > 0.0f && k.v > 0.0f) {
            lv_coord_t vh = (lv_coord_t)lroundf(k.v / vmax * (VOL_H - 1));
            if (vh < 1) vh = 1;
            fill_rect(ctx, xc - bw / 2, vol_top + VOL_H - vh, xc - bw / 2 + bw - 1, vol_top + VOL_H - 1,
                      col, LV_OPA_30);
        }
    }

    // Last price: dashed line + filled tag in the axis gutter
    const float last = s.k[s.count - 1].c;
    const uint32_t lcol = (last >= s.k[0].o) ? COL_UP : COL_DOWN;
    const lv_coord_t ly = price_to_y(last, lo, hi, y0, plot_h);
    hline(ctx, x0, x0 + plot_w - 1, ly, lcol, 3, 3, LV_OPA_70);
    fill_rect(ctx, x0 + plot_w + 3, ly - 8, x0 + W - 1, ly + 8, lcol, LV_OPA_COVER);
    fmt_axis(buf, sizeof(buf), last, big);
    text(ctx, buf, x0 + plot_w + 3, ly - 7, x0 + W - 1, COL_BG, LV_TEXT_ALIGN_CENTER);

    // Time labels (local time), assuming evenly spaced candles between t_first and t_last
    if (s.t_last > s.t_first && s.t_first > 1700000000UL) {
        const lv_coord_t ty = y0 + H - TIME_H + 2;
        const int idx[4] = {0, s.count / 3, (2 * s.count) / 3, s.count - 1};
        for (int j = 0; j < 4; j++) {
            time_t t = (time_t)(s.t_first + (uint64_t)(s.t_last - s.t_first) * idx[j] / (s.count - 1));
            struct tm tmv;
            localtime_r(&t, &tmv);
            snprintf(buf, sizeof(buf), "%02d:%02d", tmv.tm_hour, tmv.tm_min);
            lv_coord_t xc = x0 + (lv_coord_t)((first_slot + idx[j] + 0.5f) * cw);
            lv_coord_t lx = xc - 20;
            if (lx < x0) lx = x0;
            if (lx > x0 + plot_w - 40) lx = x0 + plot_w - 40;
            text(ctx, buf, lx, ty, lx + 40, COL_DIM, LV_TEXT_ALIGN_CENTER);
        }
    }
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
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    CandleWidget* cw = (CandleWidget*)lv_mem_alloc(sizeof(CandleWidget));
    LV_ASSERT_MALLOC(cw);
    if (cw) memset(cw, 0, sizeof(CandleWidget));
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
