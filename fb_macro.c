// 2. MACRO: pole w kolorze strefy VIX, liczba F&G jako naczynie, przekątna jako zegar
#include "fb_kit.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
static fb_macro_t d; static uint32_t fld, ink, fgc, dotc; static int prog, amp, last_k, lvl, fx; static int8_t off[9]; static const lv_font_t *fnt; static char num[8];
#define EX(y)  (486 - (y) * 94 / 311)          // krawędź przekątnej w wierszu y
#define SX(v)  (14 + (int)(LV_MIN((v), 60.f) * 6.1f))
#define GX(v)  (468 + (v) * 338 / 100)
#define NUM_Y  78
#define SL_H   18                               // 9 pasów po 18 px
#define VW     400                              // cyfry VIX nigdy nie sięgają przekątnej
#define G_TOP  90
#define G_BOT  246
static void edge(int y1, int y2, uint32_t c) { for (int y = y1; y < y2; y++) k_fill(EX(y) - 5, y, 10, 1, c); }
static void slice(int i) {
    lv_color_t f = FB_HEX(fld);
    for (int r = 0; r < SL_H; r++) { lv_color_t *o = fb.px + (NUM_Y + i * SL_H + r) * FB_W, *s = k_strip.px + (i * SL_H + r) * VW;
        for (int x = 0; x < VW; x++) { int q = x - off[i]; o[x] = q < 0 || q >= VW ? f : s[q]; } }
    fb_dirty(0, NUM_Y + i * SL_H, VW, SL_H);
}
static void glass(int y1, int y2, uint32_t ms) {                     // liczba F&G: poniżej fali kolor, powyżej grafit
    int w = fb_text_w(fnt, num, 0);
    for (int x = 0; x < w; x += 6) { int lv = lvl + (int)lroundf(sinf(x * .05f + ms * .0024f) * 3.5f);
        k_clip(fx + x, y1, 6, y2 - y1); k_fill(fx + x, y1, 6, y2 - y1, K_BLK);
        int a = LV_CLAMP(y1, lv, y2);
        if (a > y1) { k_clip(fx + x, y1, 6, a - y1); k_txt(fnt, num, fx, G_BOT, 0, 0x343B37); }
        if (a < y2) { k_clip(fx + x, a, 6, y2 - a); k_txt(fnt, num, fx, G_BOT, 0, fgc); } }
    k_noclip(); fb_dirty(fx, y1, w, y2 - y1);
}
void fb_macro(const fb_meta_t *m, const fb_macro_t *in) {
    static const char *const G1[] = { "EXTREME", "FEAR", "NEUTRAL", "GREED", "EXTREME" }, *const G2[] = { "FEAR", "", "", "", "GREED" };
    const uint32_t GC[] = { K_DN.candle, K_ACC.fg_warn, K_YEL, K_UP.shape, K_UP.prog };
    static const lv_font_t *const LF[] = { &fb_anton_46, &fb_anton_38, &fb_anton_30 }, *const NF[] = { &fb_anton_182, &fb_anton_156, &fb_anton_116 };
    char b[40], t[40]; d = *in; prog = 0; last_k = -1; memset(off, 0, sizeof off);
    int z = d.vix < 20 ? 0 : d.vix < 30 ? 1 : 2;
    fld = !d.vix_ok ? 0x2B302D : z == 0 ? K_UP.field : z == 1 ? K_YEL : K_DN.field; ink = !d.vix_ok ? K_WHT : z == 0 ? K_UP.ink : z == 1 ? K_ACC.ink : K_DN.ink;
    amp = (!d.vix_ok || !d.vix_jitter) ? 0 : LV_CLAMP(65, (int)(d.vix * d.vix * 24 / 100), 220);   // 1/100 px; żywe, spokojne drżenie (również przy VIX ~14) maks. 4 px
    k_noclip(); k_fill(0, 0, FB_W, FB_H, K_BLK);
    for (int y = 0; y < FB_H; y++) k_fill(0, y, EX(y) - 5, 1, fld);
    k_txt(&fb_archivo_19, m->clock, 14, 26, 0, ink); k_txt(&fb_archivo_19, m->date, 72, 26, 0, ink);
    snprintf(b, sizeof b, "VIX  %s", !d.vix_ok ? "NO DATA" : z == 0 ? "LOW" : z == 1 ? "ELEVATED" : "HIGH"); k_txt(&fb_anton_38, b, 14, 68, 0, ink);
    if (d.vix_ok) k_txr(&fb_archivo_24, k_num(t, sizeof t, d.vix_chg), 434, 66, 0, ink);
    fb_free(&k_strip); k_strip = fb_new(VW, SL_H * 9); fb_fill(&k_strip, 0, 0, VW, SL_H * 9, FB_HEX(fld));
    snprintf(b, sizeof b, "%.1f", (double)d.vix); if (!d.vix_ok) snprintf(b, sizeof b, "--");
    fb_text(&k_strip, &fb_anton_182, b, 14, SL_H * 9 - 2, 0, FB_HEX(ink), NULL, 0, 256);
    for (int i = 0; i < 9; i++) slice(i);
    static const int V[] = { 0, 20, 30, 60 };
    for (int i = 0; i < 3; i++) { int h = d.vix_ok && i == z ? 16 : 6, x = SX((float)V[i]) + (i ? 2 : 0); k_fill(x, 284 - h, SX((float)V[i + 1]) - x - (i < 2 ? 2 : 0), h, ink); }
    if (d.vix_ok) k_tri(SX(d.vix), 251, 10, 14, true, ink);
    k_txt(&fb_archivo_19, "0", 14, 304, 0, ink); k_txc(&fb_archivo_19, "20", SX(20.f), 304, 0, ink); k_txc(&fb_archivo_19, "30", SX(30.f), 304, 0, ink); k_txr(&fb_archivo_19, "60+", 380, 304, 0, ink);
    // prawa strona
    int g = !d.fg_ok ? -1 : d.fg < 25 ? 0 : d.fg < 45 ? 1 : d.fg < 55 ? 2 : d.fg < 75 ? 3 : 4; fgc = g < 0 ? 0x8A948E : GC[g];
    snprintf(b, sizeof b, "MACRO %d/%d   %s", m->page, m->pages, k_status(m->status, &dotc)); k_txr(&fb_archivo_19, b, 790, 26, 0, K_GRY);
    k_txr(&fb_anton_38, "CRYPTO FEAR & GREED", 806, 68, 0, K_WHT);
    snprintf(num, sizeof num, d.fg_ok ? "%d" : "--", d.fg); fnt = k_fit(num, 0, 200, NF, 3); fx = 468;
    lvl = d.fg_ok ? G_BOT - (G_BOT - G_TOP) * d.fg / 100 : G_BOT + 9; glass(G_TOP - 4, G_BOT + 4, 0);
    const char *l1 = g < 0 ? "NO" : G1[g], *l2 = g < 0 ? "DATA" : G2[g]; const lv_font_t *lf = k_fit(l1, 0, 138, LF, 3); int cap = k_cap(lf);
    k_txr(lf, l1, 806, 88 + cap, 0, fgc); if (*l2) k_txr(lf, l2, 806, 100 + 2 * cap, 0, fgc);
    for (int i = 0; i < 2; i++) { int v = i ? d.fg_7d : d.fg_yest; const char *n = i ? "7D" : "YEST";
        if (!d.fg_ok || v < 0) snprintf(b, sizeof b, "%s --", n); else snprintf(b, sizeof b, "%s %d (%+d)", n, v, d.fg - v);
        k_txr(&fb_archivo_19, k_num(t, sizeof t, d.fg_ok && v >= 0 ? b : ""), 806, 224 + i * 24, 0, 0xD7DED9); if (!d.fg_ok || v < 0) k_txr(&fb_archivo_19, b, 806, 224 + i * 24, 0, K_GRY); }
    static const int Q[] = { 0, 25, 45, 55, 75, 100 };
    for (int i = 0; i < 5; i++) { bool on = i == g; int h = on ? 16 : 6, x = GX(Q[i]) + (i ? 2 : 0); k_fill(x, 284 - h, GX(Q[i + 1]) - x - (i < 4 ? 2 : 0), h, on ? fgc : 0x4A524D); }
    for (int i = 0; i < 6; i++) { snprintf(b, sizeof b, "%d", Q[i]); if (!i) k_txt(&fb_archivo_19, b, 468, 304, 0, K_GRY); else if (i == 5) k_txr(&fb_archivo_19, b, 806, 304, 0, K_GRY); else k_txc(&fb_archivo_19, b, GX(Q[i]), 304, 0, K_GRY); }
    if (d.fg_ok) k_tri(GX(d.fg), 252, 9, 13, true, K_WHT);
    k_dot(803, 19, 100000 + 7, dotc, K_BLK); fb_dirty(0, 0, FB_W, FB_H);
}
void fb_macro_tick(uint32_t ms, uint32_t slot) {
    int k = (int)(ms * 3 / 1000);                                     // spokojne drżenie 3x/s (co 333 ms)
    if (amp && k != last_k) { last_k = k; for (int i = 0; i < 9; i++) { float e = sinf(i * 2.7f + k * 1.7f) * sinf(k * .9f + i), a = amp / 100.f;
        int o = LV_CLAMP(-4, (int)lroundf(e * a + (i % 4 == k % 4 ? (e < 0 ? -0.9f : 0.9f) * a : 0)), 4); if (o != off[i]) { off[i] = (int8_t)o; slice(i); } } }
    if (d.fg_ok) glass(LV_MAX(lvl - 5, G_TOP - 4), LV_MIN(lvl + 6, G_BOT + 4), ms);
    int p = LV_MIN((int)((uint64_t)ms * FB_H / slot), FB_H);
    if (p > prog) { edge(FB_H - p, FB_H - prog, K_WHT); fb_dirty(EX(FB_H - prog) - 6, FB_H - p, 12 + (p - prog), p - prog); prog = p; }
    k_dot(803, 19, ms, dotc, K_BLK);
}
