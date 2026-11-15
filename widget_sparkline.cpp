#include <Arduino.h>
#include <cmath>
#include "esp_heap_caps.h"
#include "widget_sparkline.h"

lv_obj_t* sparkline_create(lv_obj_t* parent, lv_coord_t w, lv_coord_t h) {
    lv_obj_t* cv = lv_canvas_create(parent);
    size_t bytes = LV_CANVAS_BUF_SIZE_TRUE_COLOR(w, h);
    void* buf = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) {
        if (DBG) Serial.println("[Spark] canvas buffer alloc failed");
        lv_obj_set_size(cv, w, h);
        return cv;
    }
    // Buffer lives as long as the screen (screens are never deleted).
    lv_canvas_set_buffer(cv, buf, w, h, LV_IMG_CF_TRUE_COLOR);
    lv_canvas_fill_bg(cv, lv_color_hex(COL_BG), LV_OPA_COVER);
    return cv;
}

void sparkline_set_data(lv_obj_t* cv, const CandleSeries* s) {
    if (!cv) return;
    lv_img_dsc_t* img = lv_canvas_get_img(cv);
    if (!img || !img->data) return;
    const lv_coord_t w = img->header.w, h = img->header.h;

    lv_canvas_fill_bg(cv, lv_color_hex(COL_BG), LV_OPA_COVER);
    if (!s || !s->valid || s->count < 2) {
        lv_obj_invalidate(cv);
        return;
    }

    float lo = s->k[0].c, hi = s->k[0].c;
    for (int i = 1; i < s->count; i++) {
        if (s->k[i].c < lo) lo = s->k[i].c;
        if (s->k[i].c > hi) hi = s->k[i].c;
    }
    const float span = (hi - lo) > 1e-9f ? (hi - lo) : 1.0f;

    static lv_point_t pts[CANDLE_MAX];
    const int n = s->count;
    for (int i = 0; i < n; i++) {
        pts[i].x = (lv_coord_t)lroundf((float)i * (w - 1) / (float)(n - 1));
        pts[i].y = (lv_coord_t)lroundf(2.0f + (hi - s->k[i].c) * (float)(h - 5) / span);
    }

    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = lv_color_hex(s->k[n - 1].c >= s->k[0].c ? COL_UP : COL_DOWN);
    d.width = 2;
    d.round_start = 1;
    d.round_end = 1;
    lv_canvas_draw_line(cv, pts, n, &d);
}
