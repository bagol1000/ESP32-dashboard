#include <Arduino.h>
#include <time.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "widget_candles.h"
#include "ui_theme.h"

// Geometry inside the widget (pixels)
static const lv_coord_t AXIS_W     = 70;   // right gutter for price labels
static const lv_coord_t TIME_H     = 20;   // bottom row for time labels
static const lv_coord_t VOL_H      = 34;   // volume area height
static const lv_coord_t GAP        = 6;    // gap between price and volume areas
static const int        GRID_ROWS  = 5;    // target tick count for nice_step
static const int        MIN_SLOTS  = 40;   // few candles are not stretched across the whole width
static const lv_coord_t LINE_H     = 2;    // horizontal lines are 2 px: 1 px rows flicker on this panel
static const lv_coord_t TIME_LBL_W  = 52;   // box of one time label
static const float      EMA9_ALPHA  = 2.0f / (9.0f + 1.0f);   // EMA(9) smoothing factor (0.2)
static const float      EMA20_ALPHA = 2.0f / (20.0f + 1.0f);  // EMA(20) smoothing factor (~0.0952)

struct CandleWidget {
    CandleSeries s;
    uint8_t      flags;
    int8_t       trend;   // > 0 up, < 0 down, 0 auto (last.c >= k[0].o)
};

// Mirrored in tests/host/math.test.mjs
static lv_coord_t price_to_y(float v, float lo, float hi, lv_coord_t top, lv_coord_t h) {
    if (hi - lo < 1e-9f) return top + h / 2;
    return top + (lv_coord_t)lroundf((hi - v) * (float)(h - 1) / (hi - lo));
}

// Standard 1 / 2 / 5 * 10^n tick step. Mirrored in tests/host/math.test.mjs
static float nice_step(float span, int target) {
    if (span <= 0.0f || target < 1) return 1.0f;
    float raw = span / (float)target;
    float mag = powf(10.0f, floorf(log10f(raw)));
    float norm = raw / mag;
    float step = (norm <= 1.5f) ? 1.0f : (norm <= 3.0f) ? 2.0f : (norm <= 7.0f) ? 5.0f : 10.0f;
    return step * mag;
}

// Centre x of candle i (0 = oldest) on a whole-pixel grid, newest candle at the right edge.
// Mirrored in tests/host/math.test.mjs
static lv_coord_t candle_xc(int i, int count, lv_coord_t x_right, lv_coord_t cw) {
    return x_right - (lv_coord_t)(count - 1 - i) * cw - cw / 2;
}

// Smart price formatting for AXIS_W = 70 (digits are 10 px wide in font_semi_14):
// >= 1,000,000 -> "1.2M"; >= 1,000 -> "105,400" (max 63 px); < 1 -> 4 dec; else 2 dec.
static void fmt_axis(char* buf, size_t sz, float v) {
    float av = fabsf(v);
    if (av >= 1000.0f) {
        long iv = lroundf(v);
        long aiv = labs(iv);
        if (aiv >= 1000000L) {
            snprintf(buf, sz, "%.1fM", v / 1000000.0f);
        } else {
            snprintf(buf, sz, "%s%ld,%03ld", iv < 0 ? "-" : "", aiv / 1000, aiv % 1000);
        }
    } else if (av < 1.0f) {
        snprintf(buf, sz, "%.4f", v);
    } else {
        snprintf(buf, sz, "%.2f", v);
    }
}

// Opaque rectangle. Colours are always pre-mixed (no alpha blending) and nothing uses a fine
// dash pattern, so the picture is stable from frame to frame.
static void fill_rect(lv_draw_ctx_t* ctx, lv_coord_t x1, lv_coord_t y1, lv_coord_t x2, lv_coord_t y2,
                      lv_color_t col) {
    if (x2 < x1 || y2 < y1) return;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = col;
    d.bg_opa = LV_OPA_COVER;
    d.border_width = 0;
    d.radius = 0;
    lv_area_t a = {x1, y1, x2, y2};
    lv_draw_rect(ctx, &d, &a);
}

// Horizontal line, LINE_H thick; dash > 0 splits it into long dashes
static void hline(lv_draw_ctx_t* ctx, lv_coord_t x1, lv_coord_t x2, lv_coord_t y, lv_color_t col,
                  lv_coord_t dash, lv_coord_t gap) {
    if (dash <= 0) {
        fill_rect(ctx, x1, y, x2, y + LINE_H - 1, col);
        return;
    }
    for (lv_coord_t x = x1; x <= x2; x += dash + gap) {
        lv_coord_t xe = x + dash - 1;
        if (xe > x2) xe = x2;
        fill_rect(ctx, x, y, xe, y + LINE_H - 1, col);
    }
}

static void text(lv_draw_ctx_t* ctx, const char* t, lv_coord_t x1, lv_coord_t y1, lv_coord_t x2,
                 uint32_t col, lv_text_align_t align) {
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = FONT_LABEL;
    d.color = lv_color_hex(col);
    d.align = align;
    d.flag = LV_TEXT_FLAG_EXPAND;   // never wrap (',' is a break char)
    lv_area_t a = {x1, y1, x2, (lv_coord_t)(y1 + FONT_LABEL->line_height)};
    lv_draw_label(ctx, &d, &a, t, NULL);
}

static void draw_cb(lv_event_t* e) {
    lv_obj_t* obj = lv_event_get_target(e);
    CandleWidget* w = (CandleWidget*)lv_obj_get_user_data(obj);
    lv_draw_ctx_t* ctx = lv_event_get_draw_ctx(e);
    if (!w || !ctx) return;

    const bool show_vol   = (w->flags & CHART_FLAG_VOLUME) != 0;
    const bool show_ema9  = (w->flags & CHART_FLAG_EMA9) != 0;
    const bool show_ema20 = (w->flags & CHART_FLAG_EMA20) != 0;

    lv_area_t c;
    lv_obj_get_coords(obj, &c);
    const lv_coord_t x0 = c.x1, y0 = c.y1;
    const lv_coord_t W = lv_area_get_width(&c), H = lv_area_get_height(&c);
    const lv_coord_t plot_w = W - AXIS_W;
    const lv_coord_t plot_h = show_vol ? (H - TIME_H - VOL_H - GAP) : (H - TIME_H);
    const lv_coord_t vol_top = y0 + plot_h + GAP;
    const lv_coord_t font_h = FONT_LABEL->line_height;

    const CandleSeries& s = w->s;
    if (!s.valid || s.count < 2) {
        text(ctx, "WAITING FOR DATA", x0, y0 + plot_h / 2 - font_h / 2, x0 + W, COL_LABEL, LV_TEXT_ALIGN_CENTER);
        return;
    }

    const lv_color_t c_bg       = lv_color_hex(COL_BG);
    const lv_color_t c_grid     = lv_color_hex(COL_GRID);
    const lv_color_t c_div      = lv_color_hex(COL_DIV);
    const lv_color_t c_up       = lv_color_hex(COL_UP);
    const lv_color_t c_down     = lv_color_hex(COL_DOWN);
    const lv_color_t c_up_vol   = lv_color_mix(c_up, c_bg, LV_OPA_40);
    const lv_color_t c_down_vol = lv_color_mix(c_down, c_bg, LV_OPA_40);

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

    // Candle slot geometry: equal whole-pixel pitch and odd body width so wicks stay centred
    const int slots = s.count > MIN_SLOTS ? s.count : MIN_SLOTS;
    lv_coord_t cw = plot_w / slots;
    if (cw < 3) cw = 3;
    lv_coord_t bw = (lv_coord_t)lroundf(cw * 0.62f);
    if (bw % 2 == 0) bw++;
    if (bw > cw - 1) bw = cw - 1;
    if (bw < 1) bw = 1;
    const lv_coord_t x_right = x0 + plot_w - 1;

    // Pre-compute time label positions (newest first, skipping overlaps) so vertical grid
    // lines can be drawn behind candles at the exact placed x positions.
    int        time_idx[4];
    lv_coord_t time_lx[4];
    lv_coord_t time_xc[4];
    int        time_cnt = 0;
    if (s.t[0] > 1700000000UL) {
        const int cand[4] = {s.count - 1, (2 * s.count) / 3, s.count / 3, 0};
        lv_coord_t free_right = x0 + plot_w;
        for (int j = 0; j < 4; j++) {
            if (j > 0 && cand[j] == cand[j - 1]) continue;
            lv_coord_t xc = candle_xc(cand[j], s.count, x_right, cw);
            if (xc < x0) continue;
            lv_coord_t lx = xc - TIME_LBL_W / 2;
            if (lx > x0 + plot_w - TIME_LBL_W) lx = x0 + plot_w - TIME_LBL_W;
            if (lx < x0) lx = x0;
            if (lx + TIME_LBL_W > free_right) continue;
            time_idx[time_cnt] = cand[j];
            time_lx[time_cnt]  = lx;
            time_xc[time_cnt]  = xc;
            time_cnt++;
            free_right = lx - 6;
        }
    }

    // Subtle 1 px vertical grid lines inside the price plot at placed time-label x positions
    for (int j = 0; j < time_cnt; j++) {
        fill_rect(ctx, time_xc[j], y0, time_xc[j], y0 + plot_h - 1, c_grid);
    }

    // Pre-compute clamped last-price tag box so horizontal grid labels never collide with it
    const float last = s.k[s.count - 1].c;
    const bool lup = (w->trend != 0) ? (w->trend > 0) : (last >= s.k[0].o);
    const lv_coord_t ly = price_to_y(last, lo, hi, y0, plot_h);
    const lv_coord_t tag_h = font_h + 4;
    lv_coord_t tag_y = ly - tag_h / 2;
    if (tag_y < y0) tag_y = y0;
    if (tag_y > y0 + plot_h - tag_h) tag_y = y0 + plot_h - tag_h;
    const lv_coord_t tag_cy = tag_y + tag_h / 2;

    // Nice-number horizontal grid lines + Y-axis labels
    char buf[24];
    const float step = nice_step(hi - lo, GRID_ROWS);
    const float first_tick = ceilf(lo / step) * step;
    lv_coord_t prev_lbl_gy = -1000;
    for (int n = 0; n < 16; n++) {
        float tick = first_tick + (float)n * step;
        if (tick > hi) break;
        if (fabsf(tick) < step * 1e-4f) tick = 0.0f;
        lv_coord_t gy = price_to_y(tick, lo, hi, y0, plot_h);
        if (gy - y0 < font_h / 2 || (y0 + plot_h - 1) - gy < font_h / 2) continue;
        hline(ctx, x0, x0 + plot_w - 1, gy, c_grid, 0, 0);
        if (abs(gy - tag_cy) < tag_h) continue;
        if (abs(gy - prev_lbl_gy) < font_h + 2) continue;
        fmt_axis(buf, sizeof(buf), tick);
        text(ctx, buf, x0 + plot_w + 5, gy - font_h / 2, x0 + W - 1, COL_LABEL, LV_TEXT_ALIGN_LEFT);
        prev_lbl_gy = gy;
    }

    // Crisp 2 px separator between price plot and volume area
    if (show_vol) {
        hline(ctx, x0, x0 + plot_w - 1, vol_top - GAP / 2 - LINE_H / 2, c_div, 0, 0);
    }

    // Candles + volume bars; track visible high/low for callouts
    int   hi_idx = -1, lo_idx = -1;
    float vis_hi = -1e30f, vis_lo = 1e30f;

    for (int i = 0; i < s.count; i++) {
        const Candle& k = s.k[i];
        const bool up = k.c >= k.o;
        const lv_color_t col = up ? c_up : c_down;
        const lv_coord_t xc = candle_xc(i, s.count, x_right, cw);
        if (xc - bw / 2 < x0) continue;   // does not fit (more candles than pixels)

        if (hi_idx < 0 || k.h > vis_hi) { vis_hi = k.h; hi_idx = i; }
        if (lo_idx < 0 || k.l < vis_lo) { vis_lo = k.l; lo_idx = i; }

        // wick
        fill_rect(ctx, xc, price_to_y(k.h, lo, hi, y0, plot_h), xc, price_to_y(k.l, lo, hi, y0, plot_h), col);
        // body (at least 2 px high)
        lv_coord_t yt = price_to_y(k.o > k.c ? k.o : k.c, lo, hi, y0, plot_h);
        lv_coord_t yb = price_to_y(k.o > k.c ? k.c : k.o, lo, hi, y0, plot_h);
        if (yb < yt + 1) yb = yt + 1;
        fill_rect(ctx, xc - bw / 2, yt, xc + bw / 2, yb, col);

        // volume (at least 2 px high)
        if (show_vol && vmax > 0.0f && k.v > 0.0f) {
            lv_coord_t vh = (lv_coord_t)lroundf(k.v / vmax * (VOL_H - 1));
            if (vh < 2) vh = 2;
            fill_rect(ctx, xc - bw / 2, vol_top + VOL_H - vh, xc + bw / 2, vol_top + VOL_H - 1,
                      up ? c_up_vol : c_down_vol);
        }
    }

    // Subtle VOL label at top-left of volume band
    if (show_vol) {
        text(ctx, "VOL", x0 + 2, vol_top, x0 + 42, COL_DIM, LV_TEXT_ALIGN_LEFT);
    }

    // EMA overlays computed across the full series, drawn segment by segment for visible candles.
    // Draw EMA(20) first so EMA(9) sits cleanly on top.
    auto draw_ema = [&](float alpha, uint32_t col) {
        lv_draw_line_dsc_t ld;
        lv_draw_line_dsc_init(&ld);
        ld.color       = lv_color_hex(col);
        ld.width       = 2;
        ld.opa         = LV_OPA_COVER;
        ld.round_start = 1;
        ld.round_end   = 1;

        float ema = s.k[0].c;
        lv_point_t prev_pt = {0, 0};
        bool has_prev = false;
        for (int i = 0; i < s.count; i++) {
            if (i > 0) ema = alpha * s.k[i].c + (1.0f - alpha) * ema;
            const lv_coord_t xc = candle_xc(i, s.count, x_right, cw);
            if (xc - bw / 2 < x0) continue;
            lv_point_t pt = { xc, price_to_y(ema, lo, hi, y0, plot_h) };
            if (has_prev) lv_draw_line(ctx, &ld, &prev_pt, &pt);
            prev_pt = pt;
            has_prev = true;
        }
    };
    if (show_ema20) draw_ema(EMA20_ALPHA, COL_EMA20);
    if (show_ema9)  draw_ema(EMA9_ALPHA,  COL_EMA);

    lv_coord_t legend_x = x0 + 4;
    lv_coord_t legend_right_x = x0;
    auto draw_legend = [&](const char* lbl, uint32_t col) {
        lv_coord_t lw = lv_txt_get_width(lbl, (uint32_t)strlen(lbl), FONT_LABEL, 0, LV_TEXT_FLAG_EXPAND);
        text(ctx, lbl, legend_x, y0 + 2, legend_x + lw + 2, col, LV_TEXT_ALIGN_LEFT);
        legend_x += lw + 8;
        legend_right_x = legend_x;
    };
    if (show_ema9)  draw_legend("EMA9",  COL_EMA);
    if (show_ema20) draw_legend("EMA20", COL_EMA20);

    // Visible High / Low callouts near the extreme wicks, avoiding EMA legend(s) and plot edges
    auto draw_callout = [&](const char* prefix, float val, int idx_c) {
        char pbuf[20], label[28];
        fmt_axis(pbuf, sizeof(pbuf), val);
        snprintf(label, sizeof(label), "%s %s", prefix, pbuf);
        lv_coord_t lw = lv_txt_get_width(label, (uint32_t)strlen(label), FONT_LABEL, 0, LV_TEXT_FLAG_EXPAND);
        lv_coord_t xc = candle_xc(idx_c, s.count, x_right, cw);
        lv_coord_t wy = price_to_y(val, lo, hi, y0, plot_h);

        lv_coord_t mx = xc + 5;
        if (mx + lw > x0 + plot_w - 4) mx = xc - lw - 5;
        lv_coord_t max_x = x0 + plot_w - (lw + 4 > 64 ? lw + 4 : 64);
        if (mx < x0 + 4) mx = x0 + 4;
        if (mx > max_x)  mx = max_x;

        lv_coord_t my = wy - font_h / 2;
        if (my < y0 + 2) my = y0 + 2;
        if (my > y0 + plot_h - font_h - 2) my = y0 + plot_h - font_h - 2;

        // Clear top-left EMA legend(s)
        if (legend_right_x > x0 && my < y0 + font_h + 4 && mx < legend_right_x) {
            mx = legend_right_x;
            if (mx > max_x) mx = max_x;
        }
        text(ctx, label, mx, my, mx + lw, COL_LABEL, LV_TEXT_ALIGN_LEFT);
    };

    if (hi_idx >= 0) draw_callout("H", vis_hi, hi_idx);
    if (lo_idx >= 0 && (vis_hi - vis_lo) > 1e-9f) draw_callout("L", vis_lo, lo_idx);

    // Last price: long-dash line + clamped filled tag in the axis gutter
    lv_coord_t ly_line = ly;
    if (ly_line > y0 + plot_h - LINE_H) ly_line = y0 + plot_h - LINE_H;
    hline(ctx, x0, x0 + plot_w - 1, ly_line, lv_color_mix(lup ? c_up : c_down, c_bg, LV_OPA_70), 8, 6);
    fill_rect(ctx, x0 + plot_w + 3, tag_y, x0 + W - 1, tag_y + tag_h - 1, lup ? c_up : c_down);
    fmt_axis(buf, sizeof(buf), last);
    text(ctx, buf, x0 + plot_w + 3, tag_y + (tag_h - font_h) / 2, x0 + W - 1, COL_BG, LV_TEXT_ALIGN_CENTER);

    // Time labels (local time) at the pre-computed positions
    if (time_cnt > 0) {
        const lv_coord_t ty = y0 + H - TIME_H + 3;
        // a series longer than ~1.5 days: dates say more than hours
        const bool dates = (s.t[s.count - 1] - s.t[0]) > 36UL * 3600UL;
        for (int j = 0; j < time_cnt; j++) {
            time_t t = (time_t)s.t[time_idx[j]];
            struct tm tmv;
            localtime_r(&t, &tmv);
            if (dates) snprintf(buf, sizeof(buf), "%02d.%02d", tmv.tm_mday, tmv.tm_mon + 1);
            else       snprintf(buf, sizeof(buf), "%02d:%02d", tmv.tm_hour, tmv.tm_min);
            text(ctx, buf, time_lx[j], ty, time_lx[j] + TIME_LBL_W - 1, COL_LABEL, LV_TEXT_ALIGN_CENTER);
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
