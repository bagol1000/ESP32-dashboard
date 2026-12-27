// fb_core.h - wspólny bufor RGB565 + rysowanie. Działa z LVGL 8.3, C i C++.
#pragma once
#include <lvgl.h>
#ifdef __cplusplus
extern "C" {
#endif
#define FB_W 820
#define FB_H 311              // y = 311..319 zostaje czarne, nigdy tam nie rysujemy
#define FB_HEX(h) lv_color_make((uint8_t)((h) >> 16), (uint8_t)((h) >> 8), (uint8_t)(h))

typedef struct { lv_color_t *px; int w, h; } fb_t;   // dowolny bufor: ekran albo pasek pomocniczy
extern fb_t fb;                                      // ekran

void fb_init(lv_obj_t *parent);
fb_t fb_new(int w, int h);                           // bufor w PSRAM
void fb_free(fb_t *t);
void fb_dirty(int x, int y, int w, int h);           // odśwież TYLKO ten prostokąt
void fb_fill(fb_t *t, int x, int y, int w, int h, lv_color_t c);
void fb_disc(fb_t *t, int cx, int cy, float r, lv_color_t c);
int  fb_text_w(const lv_font_t *f, const char *s, int ls);
// base = linia bazowa pisma; clip może być NULL; s256 = skala pionowa (256 = 1.0) względem wiersza my
int  fb_text(fb_t *t, const lv_font_t *f, const char *s, int x, int base, int ls,
             lv_color_t c, const lv_area_t *clip, int my, int s256);
#define FB_TEXT(f, s, x, base, ls, hex)  fb_text(&fb, f, s, x, base, ls, FB_HEX(hex), NULL, 0, 256)
#ifdef __cplusplus
}
#endif
