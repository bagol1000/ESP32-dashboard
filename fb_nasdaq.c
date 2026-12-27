// 4. MOVERS (plakat = pasek szerokości rynku) i 5. HEATMAP 8x4
#include "fb_kit.h"
#include <stdio.h>
#include <math.h>
static fb_movers_t mv; static int E, e_now, prog, grow; static float mx;
static const char *pc(char *o, size_t n, float v, const char *fmt) { char t[24]; snprintf(t, sizeof t, fmt, (double)v); return k_num(o, n, t); }
static int len(int s, int i) { return (int)((s ? FB_W - E - 8 : E - 8) * (fabsf(s ? mv.lose[i].pct : mv.gain[i].pct) / mx)); }
static void mbody(void) {
    char b[24]; int tot = mv.up + mv.down;
    k_fill(0, 0, e_now, K_BOT, K_UP.field); k_fill(e_now, 0, FB_W - e_now, K_BOT, K_DN.field);
    snprintf(b, sizeof b, "%d", mv.up); int x = k_txt(&fb_anton_116, b, 12, 116, -2, K_UP.ink) + 12;
    k_txt(&fb_anton_38, "ADVANCING", x, 88, 0, K_UP.ink); snprintf(b, sizeof b, "OF %d STOCKS", tot); k_txt(&fb_archivo_19, b, x, 116, 0, K_UP.ink);
    snprintf(b, sizeof b, "%d", mv.down); int w = fb_text_w(&fb_anton_116, b, -2); k_txr(&fb_anton_116, b, 808, 116, -2, K_WHT);
    k_txr(&fb_anton_30, "DECLINING", 798 - w, 88, 0, K_WHT); snprintf(b, sizeof b, "OF %d", tot); k_txr(&fb_archivo_19, b, 798 - w, 116, 0, K_WHT);
    for (int i = 0; i < 3; i++) { int y = 134 + i * 48, l = LV_MIN(len(0, i), grow), r = LV_MIN(len(1, i), grow); char q[24]; const fb_stock_t *g = &mv.gain[i], *s = &mv.lose[i];
        if (l) k_fill(E - l, y + 2, e_now - E + l, 44, K_UP.prog);
        if (r) k_fill(e_now, y + 2, E + r - e_now, 44, K_DN.prog);
        snprintf(b, sizeof b, "%d", i + 1); k_txt(&fb_anton_30, b, 14, y + 37, 0, K_UP.ink); k_txr(&fb_anton_30, b, 806, y + 37, 0, K_WHT);
        k_txr(&fb_anton_38, pc(q, sizeof q, g->pct, "%+.2f%%"), E - 18, y + 40, 0, K_UP.ink);
        // szeroka strona: ticker i cena obok siebie; wąska: jedno pod drugim
        if (E >= 400) { k_txt(&fb_anton_38, g->sym, 42, y + 40, 0, K_UP.ink); k_txt(&fb_archivo_19, g->price, 164, y + 38, 0, K_UP.ink); }
        else { k_txt(&fb_anton_24, g->sym, 38, y + 25, 0, K_UP.ink); k_txt(&fb_archivo_19, g->price, 38, y + 43, 0, K_UP.ink); }
        if (FB_W - E >= 400) { k_txr(&fb_anton_38, s->sym, 778, y + 40, 0, K_WHT); k_txr(&fb_archivo_19, s->price, 656, y + 38, 0, K_WHT); }
        else { k_txr(&fb_anton_24, s->sym, 782, y + 25, 0, K_WHT); k_txr(&fb_archivo_19, s->price, 782, y + 43, 0, K_WHT); }
        k_txt(&fb_anton_38, pc(q, sizeof q, s->pct, "%+.2f%%"), E + 18, y + 40, 0, K_WHT); }
    k_fill(e_now - 4, 0, 8, K_BOT - prog, K_BLK); k_fill(e_now - 4, K_BOT - prog, 8, prog, K_WHT);
}
void fb_movers(const fb_meta_t *m, const fb_movers_t *in) {
    char b[32], q[32]; mv = *in; int tot = LV_MAX(mv.up + mv.down, 1); E = LV_CLAMP(FB_W * 34 / 100, FB_W * mv.up / tot, FB_W * 66 / 100); e_now = E; prog = grow = 0; mx = .01f;
    for (int i = 0; i < 3; i++) { mx = LV_MAX(mx, fabsf(mv.gain[i].pct)); mx = LV_MAX(mx, fabsf(mv.lose[i].pct)); }
    k_noclip(); mbody(); k_footer(m, NULL); k_txt(&fb_archivo_19, m->date, 72, 302, 0, K_GRY);
    snprintf(b, sizeof b, "NASDAQ %+.2f%%", (double)mv.index); k_txc(&fb_anton_24, k_num(q, sizeof q, b), 390, 304, 0, mv.index < 0 ? K_DN.live : K_UP.live);
    snprintf(b, sizeof b, "MOVERS %d/%d", m->page, m->pages); if (fb_text_w(&fb_archivo_19, k_status(m->status, NULL), 0) < 120) k_txr(&fb_archivo_19, b, 640, 302, 0, K_GRY);
    fb_dirty(0, 0, FB_W, FB_H);
}
void fb_movers_tick(uint32_t ms, uint32_t slot) {
    if (grow < FB_W) { float k = LV_MIN(ms / 700.f, 1.f); int a = grow; grow = ms >= 700 ? FB_W : (int)((1 - powf(1 - k, 3)) * LV_MAX(E, FB_W - E));      // paski wyrastają z granicy
        for (int i = 0; i < 3; i++) for (int s = 0; s < 2; s++) { int l0 = LV_MIN(len(s, i), a), l1 = LV_MIN(len(s, i), grow); if (l1 > l0) { int x = s ? E + l0 : E - l1, y = 134 + i * 48; k_clip(x, y, l1 - l0, 48); mbody(); k_noclip(); fb_dirty(x, y, l1 - l0, 48); } } }
    int e = E + (int)lroundf(sinf(ms * .0013f) * 3 + sinf(ms * .0029f) * 2), p = LV_MIN((int)((uint64_t)ms * K_BOT / slot), K_BOT);
    if (e != e_now) { int lo = LV_MIN(e, e_now) - 4, w = LV_ABS(e - e_now) + 8; e_now = e; prog = LV_MAX(p, prog); k_clip(lo, 0, w, K_BOT); mbody(); k_noclip(); fb_dirty(lo, 0, w, K_BOT); }
    else if (p > prog) { k_fill(e - 4, K_BOT - p, 8, p - prog, K_WHT); fb_dirty(e - 4, K_BOT - p, 8, p - prog); prog = p; }
    k_footer_tick(ms);
}
// ---------- HEATMAP ----------
static fb_stock_t hs[28]; static struct { int16_t x, y, w, h; } hb[28]; static int hn, cur;
static void color(float v, uint32_t *f, uint32_t *i) {
    float a = fabsf(v); int k = a <= .75f ? 0 : a <= 1.75f ? 1 : a <= 3.25f ? 2 : 3;
    if (a < .05f) { *f = 0x2B302D; *i = K_WHT; } else if (v > 0) { *f = K_UP.hm_bg[k]; *i = K_UP.hm_ink[k]; } else { *f = K_DN.hm_bg[k]; *i = K_DN.hm_ink[k]; }
}
static void htile(int n) {
    static const lv_font_t *const F[] = { &fb_anton_46, &fb_anton_38, &fb_anton_30 }; uint32_t f, k; char q[24]; int x = hb[n].x, y = hb[n].y, w = hb[n].w, h = hb[n].h;
    color(hs[n].pct, &f, &k); k_fill(x, y, w, h, f); pc(q, sizeof q, hs[n].pct, "%+.2f%%");
    if (w > 180) { int pw = fb_text_w(&fb_anton_24, q, 0); k_txt(k_fit(hs[n].sym, 0, w - 30 - pw, F, 3), hs[n].sym, x + 10, y + h - 14, 0, k); k_txr(&fb_anton_24, q, x + w - 10, y + h - 14, 0, k); }
    else { k_txt(&fb_anton_30, hs[n].sym, x + 8, y + 35, 0, k); k_txt(&fb_archivo_19, q, x + 8, y + h - 10, 0, k); }
    if (n == cur) { k_fill(x, y, w, 5, k); k_fill(x, y + h - 5, w, 5, k); k_fill(x, y, 5, h, k); k_fill(x + w - 5, y, 5, h, k); }
}
void fb_heatmap(const fb_meta_t *m, const fb_stock_t *s, int n, int up, int down, float index) {
    char b[40], q[40]; hn = LV_MIN(n, 28); cur = -1;
    int cols = hn == 28 ? 8 : hn > 24 ? 7 : hn > 20 ? 6 : hn > 16 ? 5 : 4, rows = hn == 28 ? 4 : (hn + cols - 1) / cols, c = 0, r = 0; if (rows < 1) rows = 1;
    k_noclip(); k_fill(0, 0, FB_W, FB_H, K_BLK);
    for (int i = 0; i < hn; i++) { int sp = hn == 28 && (i < 2 || i > 25) ? 2 : 1; hs[i] = s[i];     // 28 spółek: po dwie skrajne mają podwójny kafelek
        hb[i].x = (int16_t)(c * FB_W / cols); hb[i].w = (int16_t)((c + sp) * FB_W / cols - hb[i].x); hb[i].y = (int16_t)(r * K_BOT / rows); hb[i].h = (int16_t)((r + 1) * K_BOT / rows - hb[i].y);
        htile(i); c += sp; if (c >= cols) { c = 0; r++; } }
    k_footer(m, NULL); snprintf(b, sizeof b, "NASDAQ %+.2f%%", (double)index); k_txt(&fb_anton_24, k_num(q, sizeof q, b), 80, 304, 0, index < 0 ? K_DN.live : K_UP.live);
    snprintf(b, sizeof b, "%d UP / %d DOWN / %d TOTAL", up, down, up + down); k_txc(&fb_archivo_19, b, 398, 302, 0, K_WHT);
    int sx = 806 - fb_text_w(&fb_archivo_19, k_status(m->status, NULL), 0) - 32; snprintf(b, sizeof b, "TOP %d  %d/%d", hn, m->page, m->pages); if (sx - fb_text_w(&fb_archivo_19, b, 0) > 540) k_txr(&fb_archivo_19, b, sx, 302, 0, K_GRY);
    fb_dirty(0, 0, FB_W, FB_H);
}
void fb_heatmap_tick(uint32_t ms, uint32_t slot) {
    int c = hn ? LV_MIN((int)((uint64_t)ms * hn / slot), hn - 1) : -1;
    if (c != cur) { int o = cur; cur = c; if (o >= 0) { htile(o); fb_dirty(hb[o].x, hb[o].y, hb[o].w, hb[o].h); } if (c >= 0) { htile(c); fb_dirty(hb[c].x, hb[c].y, hb[c].w, hb[c].h); } }
    k_footer_tick(ms);
}
