#include <Arduino.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <time.h>
#include "widget_candles.h"
#include "ui_theme.h"
#include "ui_std.h"
#include "ui_common.h"

// Standard Redesign candlestick widget (600 x 306 left plot of Candles screen):
// Single LV_EVENT_DRAW_MAIN handler, zero child objects, zero runtime alpha (LV_OPA_COVER).
// Features:
//   - Right price axis (nice_step gridlines + Polish-formatted labels + dashed last-price line & tag)
//   - Candle-colored pre-mixed volume bars (40% COL_UP / COL_DOWN over COL_BG)
//   - Visible High / Low callouts ("H ..." / "L ...") near extreme wicks
//   - Bottom time axis (HH:MM or DD.MM)
//   - EMA(9) and EMA(20) 3 px overlays
static const lv_coord_t AXIS_W      = 82;                     // right gutter for price labels
static const lv_coord_t TIME_H      = 30;                     // bottom band for STD_FONT_24 time labels
static const lv_coord_t VOL_H       = 42;                     // volume band height
static const lv_coord_t VOL_GAP     = 8;                      // separator gap between candles & volume
static const lv_coord_t TIME_LBL_W  = 66;                     // single time label box width
static const int        GRID_ROWS   = 4;                      // target nice_step grid ticks
static const int        MIN_SLOTS   = 44;                     // avoid over-stretching sparse series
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
    lv_coord_t y = top + (lv_coord_t)lroundf((hi - v) * (float)(h - 1) / (hi - lo));
    if (y < top) y = top;
    if (y > top + h - 1) y = top + h - 1;
    return y;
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

// Polish price format guaranteed to stay within STD_FONT_20N glyph range (digits, space, comma, minus).
static void fmt_axis_pl(char* buf, size_t sz, float v) {
    if (!isfinite(v)) {
        snprintf(buf, sz, STD_EMDASH);
        return;
    }
    const float av = fabsf(v);
    if (av >= 1000.0f) {
        std_fmt_int(buf, (int)sz, lroundf(v));
    } else if (av < 1.0f && av > 0.0f) {
        std_fmt_price(buf, (int)sz, av, 4);
    } else if (av > 0.0f) {
        std_fmt_price(buf, (int)sz, av, 2);
    } else {
        snprintf(buf, sz, "0");
    }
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

// 2 px horizontal line; dash > 0 splits it into long dashes.
static void hline(lv_draw_ctx_t* ctx, lv_coord_t x1, lv_coord_t x2, lv_coord_t y, lv_color_t col,
                  lv_coord_t dash, lv_coord_t gap) {
    if (dash <= 0) {
        fill_rect(ctx, x1, y, x2, y + HAIRLINE_H - 1, col);
        return;
    }
    for (lv_coord_t x = x1; x <= x2; x += dash + gap) {
        lv_coord_t xe = x + dash - 1;
        if (xe > x2) xe = x2;
        fill_rect(ctx, x, y, xe, y + HAIRLINE_H - 1, col);
    }
}

static void draw_text(lv_draw_ctx_t* ctx, const char* txt, lv_coord_t x1, lv_coord_t y1, lv_coord_t x2,
                      uint32_t col, const lv_font_t* font, lv_text_align_t align) {
    if (!txt || !txt[0]) return;
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font  = font;
    d.color = lv_color_hex(col);
    d.align = align;
    d.opa   = LV_OPA_COVER;
    d.flag  = LV_TEXT_FLAG_EXPAND;
    lv_area_t a = { x1, y1, x2, (lv_coord_t)(y1 + font->line_height) };
    lv_draw_label(ctx, &d, &a, txt, NULL);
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

    const lv_color_t c_bg = lv_color_hex(COL_BG);
    fill_rect(ctx, x0, y0, x0 + W - 1, y0 + H - 1, c_bg);

    const CandleSeries& s = w->s;
    if (!s.valid || s.count < 2) {
        const lv_font_t* font = STD_FONT_28;
        const lv_coord_t fh = font->line_height;
        draw_text(ctx, "\xC5\x81" "adowanie wykresu...", x0, y0 + (H - fh) / 2, x0 + W - 1,
                  COL_MUTE, font, LV_TEXT_ALIGN_CENTER);
        return;
    }

    const bool show_vol   = (w->flags & CHART_FLAG_VOLUME) != 0;
    const bool show_ema9  = (w->flags & CHART_FLAG_EMA9) != 0;
    const bool show_ema20 = (w->flags & CHART_FLAG_EMA20) != 0;

    const lv_coord_t plot_x_end = x0 + W - AXIS_W;         // right edge of plot before price axis
    const lv_coord_t x_left     = x0 + 6;
    const lv_coord_t x_right    = plot_x_end - 4;
    const lv_coord_t plot_w     = x_right - x_left + 1;
    const lv_coord_t plot_top   = y0 + 8;
    const lv_coord_t time_top   = y0 + H - TIME_H;         // y = 276..305
    const lv_coord_t vol_bot    = time_top - 3;            // y = 273
    const lv_coord_t vol_top    = vol_bot - VOL_H + 1;     // y = 232
    const lv_coord_t plot_bot   = show_vol ? (vol_top - VOL_GAP) : (time_top - 4);
    const lv_coord_t plot_h     = plot_bot - plot_top + 1;
    if (plot_w < 16 || plot_h < 24) return;

    int count = s.count;
    if (count > CANDLE_MAX) count = CANDLE_MAX;

    // Integer slot pitch + odd body width (3..9 px) with >= 2 px gap between bodies
    const int slots = (count > MIN_SLOTS) ? count : MIN_SLOTS;
    lv_coord_t cw = plot_w / slots;
    if (cw < 5) cw = 5;
    lv_coord_t bw = (lv_coord_t)lroundf((float)cw * 0.72f);
    if (bw > 9) bw = 9;
    if (bw > cw - 2) bw = cw - 2;
    if ((bw & 1) == 0) bw--;
    if (bw < 3) bw = 3;

    // First visible candle fitting inside [x_left..x_right]
    int first_vis = 0;
    for (int i = count - 1; i >= 0; i--) {
        const lv_coord_t xc = candle_xc(i, count, x_right, cw);
        if (xc - bw / 2 < x_left) {
            first_vis = i + 1;
            break;
        }
    }
    if (first_vis >= count) return;

    // Visible price range (with 6 % vertical margin so H/L callouts never crowd edges) + max volume
    float vis_lo = s.k[first_vis].l;
    float vis_hi = s.k[first_vis].h;
    int   hi_idx = first_vis;
    int   lo_idx = first_vis;
    float vmax   = 0.0f;
    for (int i = first_vis; i < count; i++) {
        if (s.k[i].l < vis_lo) { vis_lo = s.k[i].l; lo_idx = i; }
        if (s.k[i].h > vis_hi) { vis_hi = s.k[i].h; hi_idx = i; }
        if (s.k[i].v > vmax)   vmax = s.k[i].v;
    }
    float pad = (vis_hi - vis_lo) * 0.08f;
    if (pad <= 0.0f) pad = fabsf(vis_hi) * 0.001f + 0.01f;
    const float lo = vis_lo - pad;
    const float hi = vis_hi + pad;

    const lv_color_t c_line     = lv_color_hex(COL_LINE);
    const lv_color_t c_up       = lv_color_hex(COL_UP);
    const lv_color_t c_down     = lv_color_hex(COL_DOWN);
    const lv_color_t c_up_vol   = lv_color_mix(c_up,   c_bg, LV_OPA_40);
    const lv_color_t c_down_vol = lv_color_mix(c_down, c_bg, LV_OPA_40);

    // Precompute last-price tag Y so price-axis grid labels never collide with it
    const float last_p = s.k[count - 1].c;
    const bool  lup    = (w->trend != 0) ? (w->trend > 0) : (last_p >= s.k[first_vis].o);
    const lv_coord_t ly = price_to_y(last_p, lo, hi, plot_top, plot_h);
    const lv_coord_t axis_fh = STD_FONT_20N->line_height; // 21 px
    const lv_coord_t tag_h   = axis_fh + 4;               // 25 px
    lv_coord_t tag_y = ly - tag_h / 2;
    if (tag_y < plot_top) tag_y = plot_top;
    if (tag_y > plot_bot - tag_h + 1) tag_y = plot_bot - tag_h + 1;

    // 1. Horizontal nice_step price gridlines + right-gutter price labels (STD_FONT_20N)
    const float step = nice_step(hi - lo, GRID_ROWS);
    float first_tick = ceilf(lo / step) * step;
    lv_coord_t last_lbl_y = -1000;
    char buf[24];
    for (float tv = first_tick; tv <= hi + step * 0.001f; tv += step) {
        const lv_coord_t gy = price_to_y(tv, lo, hi, plot_top, plot_h);
        if (gy < plot_top + 2 || gy > plot_bot - 2) continue;
        hline(ctx, x0, plot_x_end - 1, gy, c_line, 0, 0);

        const lv_coord_t lbl_y = gy - axis_fh / 2;
        const bool clear_tag  = (lbl_y + axis_fh < tag_y - 2) || (lbl_y > tag_y + tag_h + 2);
        const bool clear_prev = (abs(lbl_y - last_lbl_y) >= axis_fh + 4);
        if (clear_tag && clear_prev && lbl_y >= y0 && lbl_y + axis_fh <= plot_bot + 4) {
            fmt_axis_pl(buf, sizeof(buf), tv);
            draw_text(ctx, buf, plot_x_end + 4, lbl_y, x0 + W - 4, COL_MUTE, STD_FONT_20N, LV_TEXT_ALIGN_RIGHT);
            last_lbl_y = lbl_y;
        }
    }

    // 2. Vertical 2 px separator between price plot and volume band
    if (show_vol) {
        hline(ctx, x0, plot_x_end - 1, vol_top - VOL_GAP / 2 - HAIRLINE_H / 2, c_line, 0, 0);
    }

    // 3. Precompute up to 4 well-spaced time-axis tick positions (oldest -> newest)
    int        time_idx[4];
    lv_coord_t time_lx[4];
    int        time_cnt = 0;
    const int  vis_count = count - first_vis;
    if (vis_count >= 4 && s.t[first_vis] > 1700000000UL && s.t[count - 1] > s.t[first_vis]) {
        const int target_ticks = 4;
        for (int j = 0; j < target_ticks; j++) {
            const int idx_t = first_vis + (j * (vis_count - 1)) / (target_ticks - 1);
            const lv_coord_t xc = candle_xc(idx_t, count, x_right, cw);
            lv_coord_t lx = xc - TIME_LBL_W / 2;
            if (lx < x0 + 2) lx = x0 + 2;
            if (lx + TIME_LBL_W > plot_x_end - 2) lx = plot_x_end - 2 - TIME_LBL_W;
            if (time_cnt > 0 && lx < time_lx[time_cnt - 1] + TIME_LBL_W + 12) continue;
            time_idx[time_cnt] = idx_t;
            time_lx[time_cnt]  = lx;
            time_cnt++;
        }
    }

    // 4. Candle-colored pre-mixed volume bars + candles (2 px wicks, odd bodies)
    for (int i = first_vis; i < count; i++) {
        const Candle& k = s.k[i];
        const bool up = (k.c >= k.o);
        const lv_color_t col = up ? c_up : c_down;
        const lv_coord_t xc  = candle_xc(i, count, x_right, cw);

        // Volume bar aligned to candle direction
        if (show_vol && vmax > 0.0f && k.v > 0.0f && isfinite(k.v)) {
            lv_coord_t vh = (lv_coord_t)lroundf((k.v / vmax) * (float)(VOL_H - 2));
            if (vh < 3) vh = 3;
            if (vh > VOL_H) vh = VOL_H;
            fill_rect(ctx, xc - bw / 2, vol_bot - vh + 1, xc + bw / 2, vol_bot,
                      up ? c_up_vol : c_down_vol);
        }

        // 2 px vertical wick
        lv_coord_t yh = price_to_y(k.h, lo, hi, plot_top, plot_h);
        lv_coord_t yl = price_to_y(k.l, lo, hi, plot_top, plot_h);
        if (yl < yh) { lv_coord_t tmp = yh; yh = yl; yl = tmp; }
        fill_rect(ctx, xc, yh, xc + 1, yl, col);

        // Solid odd-width body (min 2 px height for doji)
        const float top_p = (k.o > k.c) ? k.o : k.c;
        const float bot_p = (k.o > k.c) ? k.c : k.o;
        lv_coord_t yt = price_to_y(top_p, lo, hi, plot_top, plot_h);
        lv_coord_t yb = price_to_y(bot_p, lo, hi, plot_top, plot_h);
        if (yb < yt + 1) {
            yb = yt + 1;
            if (yb > plot_bot) { yb = plot_bot; yt = yb - 1; }
        }
        fill_rect(ctx, xc - bw / 2, yt, xc + bw / 2, yb, col);
    }

    // 5. EMA overlays (computed across full series; EMA(20) first so EMA(9) sits on top)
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
    if (show_ema20) draw_ema(EMA20_ALPHA, COL_EMA20);
    if (show_ema9)  draw_ema(EMA9_ALPHA,  COL_EMA);

    // 6. Visible High / Low callouts near extreme wicks (STD_FONT_24 has 'H' & 'L')
    const lv_font_t* call_f = STD_FONT_24;
    const lv_coord_t call_h = call_f->line_height;
    lv_coord_t hi_box_y = -1000;
    auto draw_callout = [&](const char* prefix, float val, int idx_c, bool is_low) {
        char pbuf[20], label[28];
        fmt_axis_pl(pbuf, sizeof(pbuf), val);
        snprintf(label, sizeof(label), "%s %s", prefix, pbuf);
        const lv_coord_t lw = lv_txt_get_width(label, (uint32_t)strlen(label), call_f, 0, LV_TEXT_FLAG_EXPAND);
        const lv_coord_t xc = candle_xc(idx_c, count, x_right, cw);
        const lv_coord_t wy = price_to_y(val, lo, hi, plot_top, plot_h);

        lv_coord_t mx = xc + 6;
        if (mx + lw > plot_x_end - 4) mx = xc - lw - 6;
        if (mx < x_left) mx = x_left;
        if (mx + lw > plot_x_end - 4) mx = plot_x_end - 4 - lw;

        lv_coord_t my = is_low ? (wy - call_h + 4) : (wy - 4);
        if (my < plot_top) my = plot_top;
        if (my > plot_bot - call_h) my = plot_bot - call_h;
        if (is_low && abs(my - hi_box_y) < call_h) return; // avoid overlap on flat series
        if (!is_low) hi_box_y = my;

        // Small opaque backdrop so the callout stays legible over gridlines/wicks
        fill_rect(ctx, mx - 2, my, mx + lw + 2, my + call_h - 3, c_bg);
        draw_text(ctx, label, mx, my, mx + lw, COL_MUTE, call_f, LV_TEXT_ALIGN_LEFT);
    };

    draw_callout("H", vis_hi, hi_idx, false);
    if ((vis_hi - vis_lo) > 1e-9f) draw_callout("L", vis_lo, lo_idx, true);

    // 7. Dashed last-price horizontal line + solid colored price tag in the right axis gutter
    lv_coord_t ly_line = ly;
    if (ly_line > plot_bot - HAIRLINE_H) ly_line = plot_bot - HAIRLINE_H;
    const lv_color_t last_col = lup ? c_up : c_down;
    hline(ctx, x0, plot_x_end - 1, ly_line, lv_color_mix(last_col, c_bg, LV_OPA_70), 8, 6);
    fill_rect(ctx, plot_x_end + 2, tag_y, x0 + W - 2, tag_y + tag_h - 1, last_col);
    fmt_axis_pl(buf, sizeof(buf), last_p);
    draw_text(ctx, buf, plot_x_end + 3, tag_y + (tag_h - axis_fh) / 2, x0 + W - 4,
              COL_BG, STD_FONT_20N, LV_TEXT_ALIGN_RIGHT);

    // 8. Bottom time-axis labels (HH:MM or DD.MM in STD_FONT_24)
    if (time_cnt > 0) {
        const lv_coord_t ty = time_top + 1;
        const bool dates = (s.t[count - 1] - s.t[first_vis]) > 36UL * 3600UL;
        for (int j = 0; j < time_cnt; j++) {
            time_t t = (time_t)s.t[time_idx[j]];
            struct tm tmv;
            localtime_r(&t, &tmv);
            if (dates) {
                snprintf(buf, sizeof(buf), "%02d.%02d", tmv.tm_mday, tmv.tm_mon + 1);
            } else if (g_ui_cfg.time_fmt_12h) {
                int h12 = tmv.tm_hour % 12;
                if (h12 == 0) h12 = 12;
                snprintf(buf, sizeof(buf), "%d:%02d%c", h12, tmv.tm_min, tmv.tm_hour >= 12 ? 'p' : 'a');
            } else {
                snprintf(buf, sizeof(buf), "%02d:%02d", tmv.tm_hour, tmv.tm_min);
            }
            draw_text(ctx, buf, time_lx[j], ty, time_lx[j] + TIME_LBL_W - 1,
                      COL_MUTE, STD_FONT_24, LV_TEXT_ALIGN_CENTER);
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
