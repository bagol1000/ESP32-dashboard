#include "fb_poster.h"
#include "fb_kit.h"
#include <string.h>
#include <stdio.h>
#include <math.h>
LV_FONT_DECLARE(fb_anton_300) LV_FONT_DECLARE(fb_anton_240) LV_FONT_DECLARE(fb_anton_182) LV_FONT_DECLARE(fb_anton_156)
LV_FONT_DECLARE(fb_anton_116) LV_FONT_DECLARE(fb_anton_84) LV_FONT_DECLARE(fb_anton_82) LV_FONT_DECLARE(fb_anton_64) LV_FONT_DECLARE(fb_anton_50)
LV_FONT_DECLARE(fb_archivo_19) LV_FONT_DECLARE(fb_archivo_24) LV_FONT_DECLARE(fb_archivo_26) LV_FONT_DECLARE(fb_archivo_34)

static fb_t strip;                                          // taśma (Hero) albo kolumna tickera (Alert)
void poster_end(void) { fb_free(&strip); }

static void minus(char *o, size_t cap, const char *s) {     // '-' -> U+2212
    size_t k = 0; for (; *s && k + 4 < cap; s++) { if (*s == '-') { memcpy(o + k, "\xE2\x88\x92", 3); k += 3; } else o[k++] = *s; } o[k] = 0;
}
static const lv_font_t *fit(const char *s, int ls, int max, const lv_font_t *a, const lv_font_t *b) { return fb_text_w(a, s, ls) <= max ? a : b; }

// ---------- HERO ----------
#define FIELD_W 596
#define FIELD_H 268
static const k_pal_t *pal; static const lv_font_t *h_font; static char h_pct[24];
static int16_t h_top[FIELD_W]; static int h_prog, h_base, h_dot, h_disc; static uint32_t tape_x;

static void hero_cols(int x1, int x2) {                     // przerysuj kolumny pola razem z liczbą na wierzchu
    lv_color_t f = FB_HEX(pal->field), s = FB_HEX(pal->shape), p = FB_HEX(pal->prog);
    for (int y = 0; y < FIELD_H; y++) { lv_color_t *d = fb.px + y * FB_W;
        for (int x = x1; x < x2; x++) d[x] = y < h_top[x] ? f : x < h_prog ? p : s; }
    lv_area_t c; c.x1 = x1; c.x2 = x2 - 1; c.y1 = 0; c.y2 = FIELD_H - 1;
    fb_text(&fb, h_font, h_pct, 20, h_base, -4, FB_HEX(pal->ink), &c, 0, 256);
    bool big = h_font == &fb_anton_300;
    fb_text(&fb, big ? &fb_anton_82 : &fb_anton_64, "%", big ? 28 : 24, big ? 112 : 104, 0, FB_HEX(pal->ink), &c, 0, 256);
    fb_dirty(x1, 0, x2 - x1, FIELD_H);
}
void poster_hero(const hero_t *d) {
    char b[24]; poster_end();
    pal = d->pct[0] == '-' ? &K_DN : &K_UP; minus(h_pct, sizeof h_pct, d->pct);
    h_font = fit(h_pct, -4, 560, &fb_anton_300, &fb_anton_240);
    h_base = h_font == &fb_anton_300 ? 271 : 258; h_prog = 0;
    for (int x = 0; x < FIELD_W; x++) {                     // górna krawędź sylwetki
        float u = d->n > 1 ? (float)x / (FIELD_W - 1) * (d->n - 1) : 0; int i = LV_MIN((int)u, LV_MAX(d->n - 2, 0));
        float v = d->n > 1 ? d->spark[i] + (d->spark[i + 1] - d->spark[i]) * (u - i) : 0;
        h_top[x] = (int16_t)(262 - v * 225);
    }
    hero_cols(0, FIELD_W);
    fb_fill(&fb, FIELD_W, 0, FB_W - FIELD_W, FB_H, FB_HEX(0x000000));
    fb_fill(&fb, 0, FIELD_H, FB_W, FB_H - FIELD_H, FB_HEX(0x000000));
    FB_TEXT(&fb_archivo_19, d->hhmm, 612, 26, 0, 0xFFFFFF);
    FB_TEXT(&fb_archivo_19, d->date, 670, 26, 0, 0xA9B8AF);
    FB_TEXT(fit(d->ticker, 0, 192, &fb_anton_82, &fb_anton_64), d->ticker, 612, 113, 0, 0xF2FFF7);
    const char *dot = strrchr(d->price, '.'); size_t k = dot ? (size_t)(dot - d->price) : strlen(d->price);
    memcpy(b, d->price, k); b[k] = 0;
    int x = FB_TEXT(&fb_anton_50, b, 612, 188, 0, 0xF2FFF7);
    if (dot) x = FB_TEXT(&fb_anton_50, dot, x, 188, 0, 0x9DB3A6);
    int cw = fb_text_w(&fb_archivo_19, d->cur, 0); bool wide = x + 12 + cw > 808;
    if (!wide) FB_TEXT(&fb_archivo_19, d->cur, LV_MAX(x + 12, 756), 186, 0, 0xA9B8AF);
    snprintf(b, sizeof b, "%s %s", wide ? d->cur : "WATCHLIST", d->page);
    FB_TEXT(&fb_archivo_19, b, 612, 222, 0, 0xA9B8AF);
    h_dot = FB_TEXT(&fb_archivo_19, d->status, 612, 252, 0, pal->live) + 23; h_disc = -1;
    int w = fb_text_w(&fb_archivo_24, d->tape, 0);          // taśma: jeden raz do bufora, potem tylko kopiowanie
    strip = fb_new(w, 36); fb_fill(&strip, 0, 0, w, 36, FB_HEX(0x000000)); tape_x = 0;
    fb_text(&strip, &fb_archivo_24, d->tape, 0, 28, 0, FB_HEX(0xF2FFF7), NULL, 0, 256);
    fb_dirty(0, 0, FB_W, FB_H);
}
void poster_hero_tick(uint32_t ms, uint32_t slot) {
    int p = LV_MIN((int)((uint64_t)ms * FIELD_W / slot) & ~3, FIELD_W);
    if (p > h_prog) { int a = h_prog; h_prog = p; hero_cols(a, p); }     // postęp = 4 px kolumny co ok. 100 ms
    tape_x = (ms * 46 / 1000) % (uint32_t)strip.w;
    for (int y = 0; y < 36; y++) {
        lv_color_t *d = fb.px + (272 + y) * FB_W, *s = strip.px + y * strip.w;
        for (int x = 0, o = (int)tape_x; x < FB_W; ) { int n = LV_MIN(FB_W - x, strip.w - o);
            memcpy(d + x, s + o, (size_t)n * sizeof(lv_color_t)); x += n; o = 0; }
    }
    fb_dirty(0, 272, FB_W, 36);
    int q = (int)lroundf((5 + sinf(ms * .004f) * 1.5f) * 4);
    if (q != h_disc) { h_disc = q; fb_fill(&fb, h_dot - 8, 238, 17, 17, FB_HEX(0x000000)); fb_disc(&fb, h_dot, 246, q / 4.f, FB_HEX(pal->live)); fb_dirty(h_dot - 8, 238, 17, 17); }
}

// ---------- BIG MOVER ALERT ----------
#define COL_W 310
#define COL_H 240
#define TILE  112
static const k_pal_t *ap; static bool a_up; static int a_bar;
void poster_alert(const alert_t *d) {
    char b[24]; poster_end();
    a_up = d->pct[0] != '-'; ap = a_up ? &K_UP : &K_DN; minus(b, sizeof b, d->pct); a_bar = FB_W;
    fb_fill(&fb, 0, 0, FB_W, FB_H, FB_HEX(ap->alert_field));
    FB_TEXT(&fb_archivo_26, "BIG MOVER", 20, 36, 1, 0xFFFFFF);
    const lv_font_t *f = fit(b, -3, 476, &fb_anton_182, &fb_anton_156);
    FB_TEXT(f, b, 328, f == &fb_anton_182 ? 200 : 189, -3, 0xFFFFFF);
    int x = FB_TEXT(&fb_archivo_34, d->ticker, 334, 276, 0, 0xFFFFFF);
    x = FB_TEXT(&fb_archivo_34, d->price, LV_MAX(x + 8, 434), 276, 0, 0xFFFFFF);
    if (x < 720) FB_TEXT(&fb_archivo_26, d->hhmm, 800 - fb_text_w(&fb_archivo_26, d->hhmm, 0), 275, 0, 0xFFFFFF);
    fb_fill(&fb, 0, 297, FB_W, 14, FB_HEX(0xFFFFFF));
    // kolumna: 3 kafle po 112 px (biały, kolor, kolor), potem samo przewijanie bufora
    strip = fb_new(COL_W, 3 * TILE); fb_fill(&strip, 0, 0, COL_W, 3 * TILE, FB_HEX(ap->alert_col));
    f = fit(d->ticker, 0, 204, &fb_anton_116, fit(d->ticker, 0, 204, &fb_anton_84, &fb_anton_64));
    int tb = f == &fb_anton_116 ? 106 : f == &fb_anton_84 ? 92 : 83;   // linia bazowa w kaflu
    for (int i = 0; i < 3; i++) fb_text(&strip, f, d->ticker, 18, i * TILE + tb, 0, FB_HEX(i == 0 ? 0xFFFFFF : ap->alert_field), NULL, 0, 256);
    fb_dirty(0, 0, FB_W, FB_H);
}
void poster_alert_tick(uint32_t ms, uint32_t total) {
    int H = 3 * TILE, o = (int)(ms * 70 / 1000 % (uint32_t)H); if (!a_up) o = (H - o) % H;     // spadek: w dół, wzrost: w górę
    for (int y = 0; y < COL_H; y++) memcpy(fb.px + (50 + y) * FB_W, strip.px + ((y + o) % H) * COL_W, COL_W * sizeof(lv_color_t));
    int on = (int)(ms / 625 % 3); if (a_up) on = 2 - on;
    for (int i = 0; i < 3; i++) for (int r = 0; r < 44; r++) { int in = (a_up ? 43 - r : r) * 33 / 44;
        fb_fill(&fb, 226 + in, 78 + i * 66 + r, 66 - 2 * in, 1, FB_HEX(i == on ? 0xFFFFFF : ap->alert_dark)); }
    fb_dirty(0, 50, COL_W, COL_H);
    int w = ms >= total ? 0 : (int)((uint64_t)FB_W * (total - ms) / total);
    if (w < a_bar) { fb_fill(&fb, w, 297, a_bar - w, 14, FB_HEX(ap->alert_dark)); fb_dirty(w, 297, a_bar - w, 14); a_bar = w; }
}
