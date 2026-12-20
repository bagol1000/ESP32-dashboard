#include <Arduino.h>
#include <cmath>
#include "esp_heap_caps.h"
#include "widget_sparkline.h"

struct SparkState {
    void*    buf;
    uint32_t bg_hex;
    uint8_t  chart_type;   // 0 = sparkline, 1 = mini candlesticks
};

static void on_sparkline_delete(lv_event_t* e) {
    lv_obj_t* cv = lv_event_get_target(e);
    SparkState* st = (SparkState*)lv_obj_get_user_data(cv);
    if (st) {
        lv_obj_set_user_data(cv, NULL);
        if (st->buf) heap_caps_free(st->buf);
        lv_mem_free(st);
    }
}

lv_obj_t* sparkline_create(lv_obj_t* parent, lv_coord_t w, lv_coord_t h) {
    lv_obj_t* cv = lv_canvas_create(parent);
    SparkState* st = (SparkState*)lv_mem_alloc(sizeof(SparkState));
    if (st) {
        st->buf        = NULL;
        st->bg_hex     = COL_BG;
        st->chart_type = 0;
    }
    lv_obj_set_user_data(cv, st);
    lv_obj_add_event_cb(cv, on_sparkline_delete, LV_EVENT_DELETE, NULL);
    sparkline_resize(cv, w, h);
    if ((!st || !st->buf) && w > 0 && h > 0) {
        lv_obj_set_size(cv, w, h);
    }
    return cv;
}

void sparkline_set_bg(lv_obj_t* cv, uint32_t bg_hex) {
    if (!cv) return;
    SparkState* st = (SparkState*)lv_obj_get_user_data(cv);
    if (st) st->bg_hex = bg_hex;
}

void sparkline_set_chart_type(lv_obj_t* cv, uint8_t chart_type) {
    if (!cv) return;
    SparkState* st = (SparkState*)lv_obj_get_user_data(cv);
    if (st) st->chart_type = chart_type;
}

void sparkline_resize(lv_obj_t* cv, lv_coord_t w, lv_coord_t h) {
    if (!cv || w <= 0 || h <= 0) return;

    SparkState* st = (SparkState*)lv_obj_get_user_data(cv);
    if (!st) return;
    const uint32_t bg_hex = st->bg_hex;

    lv_img_dsc_t* img = lv_canvas_get_img(cv);
    void* old_buf = st->buf;
    if (old_buf && img && img->data == old_buf &&
        img->header.w == (uint32_t)w && img->header.h == (uint32_t)h) {
        lv_canvas_fill_bg(cv, lv_color_hex(bg_hex), LV_OPA_COVER);
        lv_obj_invalidate(cv);
        return;
    }

    size_t bytes = LV_CANVAS_BUF_SIZE_TRUE_COLOR(w, h);
    void* new_buf = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!new_buf) {
        if (DBG) Serial.println("[Spark] canvas buffer alloc failed");
        return;
    }

    lv_canvas_set_buffer(cv, new_buf, w, h, LV_IMG_CF_TRUE_COLOR);
    st->buf = new_buf;
    if (old_buf) heap_caps_free(old_buf);

    lv_canvas_fill_bg(cv, lv_color_hex(bg_hex), LV_OPA_COVER);
    lv_obj_invalidate(cv);
}

void sparkline_set_data(lv_obj_t* cv, const CandleSeries* s, int trend_dir) {
    if (!cv) return;
    lv_img_dsc_t* img = lv_canvas_get_img(cv);
    if (!img || !img->data) return;
    const lv_coord_t w = img->header.w;
    const lv_coord_t h = img->header.h;
    if (w <= 0 || h <= 0) return;

    SparkState* st = (SparkState*)lv_obj_get_user_data(cv);
    const uint32_t bg_hex = st ? st->bg_hex : COL_BG;
    const uint8_t  mode   = st ? st->chart_type : 0;

    lv_canvas_fill_bg(cv, lv_color_hex(bg_hex), LV_OPA_COVER);
    if (!s || !s->valid || s->count < 2 || w < 8 || h < 10) {
        lv_obj_invalidate(cv);
        return;
    }

    const int n = (s->count > CANDLE_MAX) ? CANDLE_MAX : s->count;

    // ---- Mini candlesticks mode (WL_CHART_CANDLES) ----
    if (mode == 1) {
        lv_color_t* px = (st && st->buf) ? (lv_color_t*)st->buf : (lv_color_t*)img->data;

        const int x_left  = 2;
        const int x_right = (int)w - 3;
        const int plot_w  = x_right - x_left + 1;
        const int y_top   = 3;
        const int y_bot   = (int)h - 4;
        const int y_mid   = (y_top + y_bot) / 2;
        if (plot_w < 10 || y_bot <= y_top + 2) {
            lv_obj_invalidate(cv);
            return;
        }

        // Fit the most recent m candles with >= 5 px per slot (odd body >= 3 px, gap >= 2 px).
        // Layout math is mirrored 1:1 in tests/host/math.test.mjs.
        int max_fit = plot_w / 5;
        if (max_fit < 2) max_fit = 2;
        const int m     = (n > max_fit) ? max_fit : n;
        const int start = n - m;
        const int slot  = plot_w / m;
        int body_w = (slot * 68) / 100;
        if (body_w < 3) body_w = 3;
        if (body_w > 9) body_w = 9;
        if ((body_w & 1) == 0) body_w -= 1;
        while (body_w > slot - 2 && body_w >= 5) body_w -= 2;
        const int half_b = body_w / 2;
        const int ox     = x_left + (plot_w - m * slot) / 2;

        float lo = s->k[start].l;
        float hi = s->k[start].h;
        for (int j = 0; j < m; j++) {
            const Candle& k = s->k[start + j];
            const float kl = (k.l < k.o && k.l < k.c) ? k.l : (k.o < k.c ? k.o : k.c);
            const float kh = (k.h > k.o && k.h > k.c) ? k.h : (k.o > k.c ? k.o : k.c);
            if (kl < lo) lo = kl;
            if (kh > hi) hi = kh;
        }
        const bool  flat = (hi - lo) <= 1e-9f;
        const float span = flat ? 1.0f : (hi - lo);

        auto p_to_y = [&](float p) -> int {
            if (flat) return y_mid;
            int y = y_top + (int)lroundf((hi - p) * (float)(y_bot - y_top) / span);
            if (y < y_top) y = y_top;
            if (y > y_bot) y = y_bot;
            return y;
        };

        // Optional subtle 2 px horizontal grid lines on tall tiles (1x1 hero / 2x1).
        if (h >= 110) {
            const lv_color_t col_grid = lv_color_hex(COL_GRID);
            const int gys[2] = {
                y_top + (y_bot - y_top) / 3,
                y_top + (2 * (y_bot - y_top)) / 3
            };
            for (int gi = 0; gi < 2; gi++) {
                int gy = gys[gi];
                if (gy >= 0 && gy + 1 < h) {
                    for (int x = 0; x < w; x++) {
                        px[gy * w + x]       = col_grid;
                        px[(gy + 1) * w + x] = col_grid;
                    }
                }
            }
        }

        // 2 px dashed reference line at the first visible candle's open (ST7701 safe).
        {
            int by = p_to_y(s->k[start].o);
            if (by < 0) by = 0;
            if (by > h - 2) by = h - 2;
            const lv_color_t col_div = lv_color_hex(COL_DIV);
            for (int x = 0; x < w; x++) {
                if ((x % 11) < 6) {
                    px[by * w + x]       = col_div;
                    px[(by + 1) * w + x] = col_div;
                }
            }
        }

        const lv_color_t col_up = lv_color_hex(COL_UP);
        const lv_color_t col_dn = lv_color_hex(COL_DOWN);

        for (int j = 0; j < m; j++) {
            const Candle& k = s->k[start + j];
            const lv_color_t col = (k.c >= k.o) ? col_up : col_dn;

            const int cx  = ox + j * slot + slot / 2;
            const int bx0 = cx - half_b;
            const int bx1 = cx + half_b;

            const int yh = p_to_y(k.h);
            const int yl = p_to_y(k.l);
            const int yo = p_to_y(k.o);
            const int yc = p_to_y(k.c);
            int bt = (yo < yc) ? yo : yc;
            int bb = (yo > yc) ? yo : yc;

            // Keep bodies >= 2 px tall so flat/doji candles never shimmer on ST7701.
            if (bb - bt < 1) {
                if (bb < y_bot) bb++;
                else if (bt > y_top) bt--;
            }

            // 1 px vertical wick (vertical 1 px strokes do not shimmer on ST7701).
            if (cx >= 0 && cx < w) {
                const int wy0 = (yh < yl) ? yh : yl;
                const int wy1 = (yh > yl) ? yh : yl;
                for (int yy = wy0; yy <= wy1; yy++) {
                    if (yy >= 0 && yy < h) px[yy * w + cx] = col;
                }
            }

            // Solid candle body.
            const int rx0 = (bx0 < 0) ? 0 : bx0;
            const int rx1 = (bx1 >= w) ? (w - 1) : bx1;
            const int ry0 = (bt < 0) ? 0 : bt;
            const int ry1 = (bb >= h) ? (h - 1) : bb;
            for (int yy = ry0; yy <= ry1; yy++) {
                lv_color_t* row = px + yy * w;
                for (int xx = rx0; xx <= rx1; xx++) row[xx] = col;
            }
        }

        lv_obj_invalidate(cv);
        return;
    }

    float lo = s->k[0].c;
    float hi = s->k[0].c;
    for (int i = 1; i < n; i++) {
        if (s->k[i].c < lo) lo = s->k[i].c;
        if (s->k[i].c > hi) hi = s->k[i].c;
    }
    const bool flat = (hi - lo) <= 1e-9f;
    const float span = flat ? 1.0f : (hi - lo);

    // Margins keep the 2 px line and 5x5 end dot inside the canvas without clipping.
    const lv_coord_t x_left  = 2;
    const lv_coord_t x_right = w - 4;
    const lv_coord_t y_top   = 4;
    const lv_coord_t y_bot   = h - 5;
    const lv_coord_t y_mid   = (y_top + y_bot) / 2;

    static lv_point_t pts[CANDLE_MAX];
    for (int i = 0; i < n; i++) {
        pts[i].x = x_left + (lv_coord_t)lroundf((float)i * (float)(x_right - x_left) / (float)(n - 1));
        if (flat) {
            pts[i].y = y_mid;
        } else {
            pts[i].y = y_top + (lv_coord_t)lroundf((hi - s->k[i].c) * (float)(y_bot - y_top) / span);
        }
    }

    uint32_t trend_hex;
    if (trend_dir > 0)      trend_hex = COL_UP;
    else if (trend_dir < 0) trend_hex = COL_DOWN;
    else                    trend_hex = (s->k[n - 1].c >= s->k[0].c) ? COL_UP : COL_DOWN;

    const lv_color_t col_trend = lv_color_hex(trend_hex);
    lv_color_t* px = (st && st->buf) ? (lv_color_t*)st->buf : (lv_color_t*)img->data;

    // 1) Vertical gradient area fill under the curve (~32% intensity at curve decaying to 0% at bottom).
    // Precompute a 65-entry opaque RGB565 lookup table in integer math (no LVGL alpha blending).
    const int tr = (int)((trend_hex >> 16) & 0xFF);
    const int tg = (int)((trend_hex >>  8) & 0xFF);
    const int tb = (int)( trend_hex        & 0xFF);
    const int br = (int)((bg_hex >> 16) & 0xFF);
    const int bg = (int)((bg_hex >>  8) & 0xFF);
    const int bb = (int)( bg_hex        & 0xFF);

    lv_color_t grad_lut[65];
    for (int k = 0; k <= 64; k++) {
        const int a = (k * 82) / 64;   // 0..82 out of 256 (~32% peak)
        const uint8_t r = (uint8_t)(br + ((tr - br) * a) / 256);
        const uint8_t g = (uint8_t)(bg + ((tg - bg) * a) / 256);
        const uint8_t b = (uint8_t)(bb + ((tb - bb) * a) / 256);
        grad_lut[k] = lv_color_make(r, g, b);
    }

    int seg = 0;
    const int x_start = pts[0].x;
    const int x_end   = pts[n - 1].x;
    for (int x = x_start; x <= x_end; x++) {
        while (seg < n - 2 && pts[seg + 1].x < x) seg++;
        const int x0 = pts[seg].x;
        const int y0 = pts[seg].y;
        const int x1 = pts[seg + 1].x;
        const int y1 = pts[seg + 1].y;
        int cy;
        if (x1 > x0) {
            const int dx  = x1 - x0;
            const int num = (y1 - y0) * (x - x0);
            cy = y0 + (num >= 0 ? (num + dx / 2) / dx : (num - dx / 2) / dx);
        } else {
            cy = (y0 < y1) ? y0 : y1;
        }
        if (cy < 0) cy = 0;
        if (cy >= h) cy = h - 1;

        const int span_y = (h - 1) - cy;
        if (span_y > 0) {
            for (int yy = cy; yy < h; yy++) {
                const int idx = ((h - 1 - yy) * 64) / span_y;
                px[yy * w + x] = grad_lut[idx];
            }
        } else {
            px[cy * w + x] = grad_lut[64];
        }
    }

    // 2) 2 px dashed baseline at the first close's y (6 px dash / 5 px gap).
    {
        int by = pts[0].y;
        if (by < 0) by = 0;
        if (by > h - 2) by = h - 2;
        const lv_color_t col_div = lv_color_hex(COL_DIV);
        for (int x = 0; x < w; x++) {
            if ((x % 11) < 6) {
                px[by * w + x]       = col_div;
                px[(by + 1) * w + x] = col_div;
            }
        }
    }

    // 3) 2 px trend line.
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = col_trend;
    d.width = 2;
    d.round_start = 1;
    d.round_end = 1;
    lv_canvas_draw_line(cv, pts, n, &d);

    // 4) Crisp 5x5 end dot (colored rounded ring + pure white 3x3 core) centered on last point.
    {
        const int ex = pts[n - 1].x;
        const int ey = pts[n - 1].y;
        const lv_color_t col_core = lv_color_hex(0xFFFFFF);
        for (int dy = -2; dy <= 2; dy++) {
            const int yy = ey + dy;
            if (yy < 0 || yy >= h) continue;
            for (int dx = -2; dx <= 2; dx++) {
                if ((dx == -2 || dx == 2) && (dy == -2 || dy == 2)) continue;   // rounded corners
                const int xx = ex + dx;
                if (xx < 0 || xx >= w) continue;
                const bool core = (dx >= -1 && dx <= 1 && dy >= -1 && dy <= 1);
                px[yy * w + xx] = core ? col_core : col_trend;
            }
        }
    }

    lv_obj_invalidate(cv);
}
