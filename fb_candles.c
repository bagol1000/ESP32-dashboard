// 6. CANDLES: kolorowy panel danych + wykres na czerni
#include "fb_kit.h"
#include <stdio.h>
static fb_chart_t d; static int shown, dash, bar; static const k_pal_t *pal;
#define CX0 250
#define CX1 738
#define Y(v) (212 - (int)(v) * 150 / 1000)
#define X(i) (266 + (int)(i) * 474 / LV_MAX(d.n, 1))
static void line(const uint16_t *e, uint32_t c, int x1, int x2) {    // 3 px, rysowana kolumnami
    int last = X(shown - 1) + 3;
    for (int x = LV_MAX(x1, X(0) + 3); x < LV_MIN(x2, last); x++) { int k = LV_MIN((x - 269) * d.n / 474, d.n - 2); k = LV_MAX(k, 0); if (X(k + 1) + 3 <= x) k++; if (k > d.n - 2) k = d.n - 2;
        int a = X(k) + 3, w = LV_MAX(X(k + 1) - X(k), 1), y0 = Y(e[k]) + (Y(e[k + 1]) - Y(e[k])) * (x - a) / w, y1 = Y(e[k]) + (Y(e[k + 1]) - Y(e[k])) * (x + 1 - a) / w;
        k_fill(x, LV_MIN(y0, y1) - 1, 1, LV_ABS(y1 - y0) + 3, c); }
}
static int tagw(const char *s) { return fb_text_w(&fb_archivo_19, s, 0) + 12; }
static int tagx(const char *s, int i) { return LV_CLAMP(CX0 + 6, X(i) + 3 - tagw(s) / 2, 734 - tagw(s)); }
static void tag(const char *s, int i, int v, bool above) {
    int w = tagw(s), x = tagx(s, i), y = above ? Y(v) - 24 : Y(v) + 6;
    k_fill(x, y, w, 20, K_WHT); k_txt(&fb_archivo_19, s, x + 6, y + 16, 0, K_BLK);
}
static int hi, lo; static char th[16], tl[16];
static void chart(int x, int y, int w, int h) {
    k_clip(x, y, w, h); k_fill(x, y, w, h, K_BLK);
    int bw = LV_MAX(474 / LV_MAX(d.n, 1) - 1, 3);
    for (int i = 0; i < shown; i++) { int cx = X(i); if (cx + bw < x || cx > x + w) continue;
        bool up = d.c[i] >= d.o[i]; int a = Y(LV_MAX(d.o[i], d.c[i])), b = Y(LV_MIN(d.o[i], d.c[i])), v = d.v[i] * 32 / 255; uint32_t c = up ? K_UP.candle : K_DN.candle;
        if (d.vol) k_fill(cx, 254 - v, bw, v, up ? K_UP.vol : K_DN.vol);
        k_fill(cx + bw / 2 - 1, Y(d.h[i]), 2, Y(d.l[i]) - Y(d.h[i]), c); k_fill(cx, a, bw, LV_MAX(b - a, 3), c); }
    if (d.ema && shown > 1) { line(d.e20, 0x8C9BFF, x, x + w); line(d.e9, K_YEL, x, x + w); }
    int py = Y(d.c[d.n - 1]); for (int q = CX0 + 2 + dash; q < CX1; q += 12) k_fill(q, py - 1, 6, 2, K_WHT);
    if (shown == d.n) { tag(th, hi, d.h[hi], true); tag(tl, lo, d.l[lo], false); }
    k_noclip(); fb_dirty(x, y, w, h);
}
static void blocks(int fill) {
    for (int i = 0; i < d.count && i < 8; i++) { int x = 356 + i * 26; k_fill(x, 288, 22, 14, i < d.idx ? K_GRY : 0x3A413D); if (i == d.idx) k_fill(x, 288, fill, 14, K_WHT); }
}
void fb_candles(const fb_meta_t *m, const fb_chart_t *in) {
    static const lv_font_t *const TF[] = { &fb_anton_64, &fb_anton_46, &fb_anton_38 }, *const PF[] = { &fb_anton_64, &fb_anton_50 }; static const char *const L[] = { "OPEN", "HIGH", "LOW", "CLOSE" };
    char b[24]; d = *in; if (d.n > 64) d.n = 64; if (d.n < 2) return; pal = d.pct[0] == '-' ? &K_DN : &K_UP; shown = 0; dash = 0; bar = -1; hi = lo = 0;
    for (int i = 0; i < d.n; i++) { if (d.h[i] > d.h[hi]) hi = i; if (d.l[i] < d.l[lo]) lo = i; }
    snprintf(th, sizeof th, "H %s", d.hi); snprintf(tl, sizeof tl, "L %s", d.lo); uint32_t k = pal->ink;
    k_noclip(); k_fill(0, 0, FB_W, FB_H, K_BLK); k_fill(0, 0, CX0, K_BOT, pal->field);
    snprintf(b, sizeof b, "/ %s", d.cur); int cw = LV_MAX(fb_text_w(&fb_archivo_19, b, 0), 66); k_txr(&fb_archivo_19, b, 236, 32, 0, k); snprintf(b, sizeof b, "%s / %s", d.tf, d.span); k_txr(&fb_archivo_19, b, 236, 58, 0, k);
    k_txt(k_fit(d.sym, 0, 214 - cw, TF, 3), d.sym, 14, 63, 0, k);
    k_txt(k_fit(d.price, 0, 224, PF, 2), d.price, 14, 128, 0, k); k_txt(&fb_anton_38, k_num(b, sizeof b, d.pct), 14, 170, 0, k); k_txr(&fb_archivo_19, k_num(b, sizeof b, d.chg), 236, 168, 0, k);
    k_fill(14, 180, 222, 4, k); k_fill(14 + d.c[d.n - 1] * 222 / 1000 - 4, 175, 8, 14, k);       // Range Bar
    for (int i = 0; i < 4; i++) { k_txt(&fb_archivo_19, L[i], 14, 210 + i * 21, 0, k); k_txr(&fb_archivo_19, d.ohlc[i], 236, 210 + i * 21, 0, k); }
    if (d.ema) { k_txt(&fb_archivo_19, "EMA9", 266, 26, 0, K_YEL); k_txt(&fb_archivo_19, "EMA20", 330, 26, 0, 0x8C9BFF); }
    if (d.vol) k_txt(&fb_archivo_19, "VOL", d.ema ? 410 : 266, 26, 0, K_GRY);
    if (d.rsi >= 0) { snprintf(b, sizeof b, "RSI %d", d.rsi); k_txr(&fb_anton_24, b, 736, 28, 0, d.rsi >= 70 ? K_DN.live : d.rsi <= 30 ? K_UP.live : K_WHT); }
    int py = Y(d.c[d.n - 1]);
    for (int i = 0; i < 3; i++) if (d.y[i].s[0] && LV_ABS(Y(d.y[i].pos) - py) > 24) k_txr(&fb_archivo_19, d.y[i].s, 812, Y(d.y[i].pos) + 7, 0, K_GRY);   // etykieta pod plakietką ceny znika
    for (int i = 0; i < 3; i++) if (d.x[i].s[0]) k_txc(&fb_archivo_19, d.x[i].s, X(d.x[i].i) + 3, 275, 0, K_GRY);
    k_fill(CX1, py - 15, FB_W - CX1, 30, pal->field); k_txr(&fb_anton_24, d.last, 814, py + 9, 0, k);
    k_footer(m, NULL); k_txt(&fb_archivo_19, m->date, 72, 302, 0, K_GRY); snprintf(b, sizeof b, "UPD %s", d.updated); k_txt(&fb_archivo_19, b, 200, 302, 0, K_GRY);
    int sx = 806 - fb_text_w(&fb_archivo_19, k_status(m->status, NULL), 0) - 32; snprintf(b, sizeof b, "CANDLES %d/%d", m->page, m->pages); if (sx - fb_text_w(&fb_archivo_19, b, 0) > 570) k_txr(&fb_archivo_19, b, sx, 302, 0, K_GRY);
    blocks(0); fb_dirty(0, 0, FB_W, FB_H);
}
void fb_candles_tick(uint32_t ms, uint32_t slot) {
    if (d.n < 2) return;
    int n = LV_MIN((int)(ms * d.n / 600) + 1, d.n);                    // świece dorysowują się od lewej w 0,6 s
    if (n > shown) { int a = shown ? X(shown - 1) - 1 : CX0; shown = n; chart(a, 34, LV_MIN(X(n - 1) + 28, CX1) - a, 224);
        if (n == d.n) { chart(tagx(th, hi), 34, tagw(th), 224); chart(tagx(tl, lo), 34, tagw(tl), 224); } }     // na końcu dochodzą plakietki H i L
    int o = (int)(ms * 12 / 1000 % 12); if (o != dash) { dash = o; chart(CX0, Y(d.c[d.n - 1]) - 1, CX1 - CX0, 2); }
    int f = LV_MIN((int)((uint64_t)ms * 22 / slot), 22); if (f != bar) { bar = f; blocks(f); fb_dirty(356, 288, 208, 14); }
    k_footer_tick(ms);
}
