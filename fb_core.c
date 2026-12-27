#include "fb_core.h"
#include <math.h>
#include <stdlib.h>
#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#define FB_ALLOC(n) heap_caps_malloc((n), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define FB_FREE(p)  heap_caps_free(p)
#else
#define FB_ALLOC(n) malloc(n)
#define FB_FREE(p)  free(p)
#endif

fb_t fb;
static lv_obj_t *cv;

fb_t fb_new(int w, int h) {
    fb_t t; t.w = w; t.h = h;
    t.px = (lv_color_t *)FB_ALLOC((size_t)w * h * sizeof(lv_color_t));
    LV_ASSERT_MALLOC(t.px);
    return t;
}
void fb_free(fb_t *t) { if (t->px) FB_FREE(t->px); t->px = NULL; }

void fb_init(lv_obj_t *parent) {
    fb = fb_new(FB_W, FB_H);
    fb_fill(&fb, 0, 0, FB_W, FB_H, FB_HEX(0x000000));
    cv = lv_canvas_create(parent);
    lv_canvas_set_buffer(cv, fb.px, FB_W, FB_H, LV_IMG_CF_TRUE_COLOR);
    lv_obj_set_pos(cv, 0, 0);
}
void fb_dirty(int x, int y, int w, int h) {
    lv_area_t a;
    a.x1 = cv->coords.x1 + x; a.y1 = cv->coords.y1 + y; a.x2 = a.x1 + w - 1; a.y2 = a.y1 + h - 1;
    lv_obj_invalidate_area(cv, &a);
}
void fb_fill(fb_t *t, int x, int y, int w, int h, lv_color_t c) {
    int x2 = LV_MIN(x + w, t->w), y2 = LV_MIN(y + h, t->h);
    x = LV_MAX(x, 0); y = LV_MAX(y, 0);
    if (x >= x2) return;
    for (; y < y2; y++) lv_color_fill(t->px + y * t->w + x, c, x2 - x);
}
void fb_disc(fb_t *t, int cx, int cy, float r, lv_color_t c) {
    int R = (int)r + 1;
    for (int y = cy - R; y <= cy + R; y++) for (int x = cx - R; x <= cx + R; x++) {
        if (x < 0 || y < 0 || x >= t->w || y >= t->h) continue;
        float d = r + .5f - sqrtf((float)((x - cx) * (x - cx) + (y - cy) * (y - cy)));
        if (d <= 0) continue;
        lv_color_t *p = t->px + y * t->w + x;
        *p = d >= 1 ? c : lv_color_mix(c, *p, (uint8_t)(d * 255));
    }
}
int fb_text_w(const lv_font_t *f, const char *s, int ls) {
    uint32_t i = 0, ch = _lv_txt_encoded_next(s, &i); int w = 0;
    while (ch) { uint32_t n = _lv_txt_encoded_next(s, &i); w += lv_font_get_glyph_width(f, ch, n) + ls; ch = n; }
    return w;
}
// Wymaga fontów 4 bpp bez kompresji (lv_font_conv --bpp 4 --no-compress).
int fb_text(fb_t *t, const lv_font_t *f, const char *s, int x, int base, int ls,
            lv_color_t c, const lv_area_t *clip, int my, int s256) {
    int cx1 = 0, cy1 = 0, cx2 = t->w - 1, cy2 = t->h - 1;
    if (clip) { cx1 = LV_MAX(cx1, clip->x1); cy1 = LV_MAX(cy1, clip->y1);
                cx2 = LV_MIN(cx2, clip->x2); cy2 = LV_MIN(cy2, clip->y2); }
    uint32_t i = 0, ch = _lv_txt_encoded_next(s, &i);
    while (ch) {
        uint32_t nx = _lv_txt_encoded_next(s, &i);
        lv_font_glyph_dsc_t g;
        if (lv_font_get_glyph_dsc(f, &g, ch, nx)) {
            const uint8_t *bm = lv_font_get_glyph_bitmap(f, ch);
            int gx = x + g.ofs_x, gy = base - g.box_h - g.ofs_y;
            int xa = LV_MAX(gx, cx1), xb = LV_MIN(gx + g.box_w - 1, cx2);
            int ya = cy1, yb = cy2;
            if (s256 == 256) { ya = LV_MAX(ya, gy); yb = LV_MIN(yb, gy + g.box_h - 1); }
            if (bm && g.box_w && xa <= xb && s256 > 0) for (int y = ya; y <= yb; y++) {
                int sy = s256 == 256 ? y : my + (int)floorf((y - my + .5f) * 256.f / s256);
                int r = sy - gy;
                if (r < 0 || r >= g.box_h) continue;
                lv_color_t *d = t->px + y * t->w + xa;
                uint32_t k = (uint32_t)r * g.box_w + (xa - gx);
                for (int xx = xa; xx <= xb; xx++, k++, d++) {
                    uint8_t a = (k & 1) ? (bm[k >> 1] & 15) : (bm[k >> 1] >> 4);
                    if (a == 15) *d = c; else if (a) *d = lv_color_mix(c, *d, (uint8_t)(a * 17));
                }
            }
            x += g.adv_w + ls;
        }
        ch = nx;
    }
    return x;
}
