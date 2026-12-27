// 1. WATCHLIST: 2x1, 2x2, 3x2, 4x2; grid albo cards; sylwetka albo świece
#include "fb_kit.h"
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#define W_ALLOC(n) heap_caps_calloc(1, (n), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#else
#include <stdlib.h>
#define W_ALLOC(n) calloc(1, (n))
#endif
typedef struct {
    fbw_item_t it[8];
    int16_t    top[8][410];
} fbw_buf_t;
static fbw_buf_t *wb = NULL;
#define it  (wb->it)
#define top (wb->top)
static fbw_style_t st; static int N, cols, rows, prog;
static uint32_t flash[8]; static bool fl_on[8]; static uint32_t now_ms;
typedef struct { int x, y, w, h; } box_t;
static box_t box(int i) {
    box_t b; int c = i % cols, r = i / cols, g = st.cards ? 8 : 0;
    if (g) { int W = FB_W - g; b.x = g + c * W / cols; b.w = W / cols - g; b.h = (K_BOT - g * rows) / rows; b.y = g + r * (b.h + g); }
    else { b.x = c * FB_W / cols; b.w = (c + 1) * FB_W / cols - b.x; b.y = r * K_BOT / rows; b.h = (r + 1) * K_BOT / rows - b.y; }
    return b;
}
// szerokość pola wykresu: w dużych kafelkach świece nie wchodzą pod cenę
static int chart_w(const box_t *b) { return st.candles && b->w >= 380 && b->h < 200 ? b->w - 130 : b->w; }
static void agg(const fbw_item_t *t, int k, int m, int *o, int *h, int *l, int *c) {   // połącz n świec w m
    int a = k * t->n / m, z = LV_MAX(a + 1, (k + 1) * t->n / m);
    *o = t->o[a]; *c = t->c[z - 1]; *h = 0; *l = 255;
    for (int i = a; i < z; i++) { *h = LV_MAX(*h, t->h[i]); *l = LV_MIN(*l, t->l[i]); }
}
static void tile(int i) {
    const fbw_item_t *t = &it[i]; box_t b = box(i); char pc[16]; k_num(pc, sizeof pc, t->pct);
    bool up = t->pct[0] != '-', shut = t->sess == FBW_SHUT; const k_pal_t *p = up ? &K_UP : &K_DN;
    uint32_t ink = shut ? p->live : p->ink, sub = shut ? 0xC9D3CD : ink, fld = shut ? 0x101412 : p->field;
    uint32_t c0 = shut ? p->shut0 : st.candles ? p->cbase : p->shape, c1 = shut ? p->shut1 : st.candles ? p->cprog : p->prog;
    bool tall = b.h >= 200, big = !tall && b.w >= 380, wide = !tall && !big && b.w > 240;
    int y0 = b.y + b.h, H = b.h * (tall || big ? 70 : 64) / 100 - 6, cw = chart_w(&b);
    k_fill(b.x, b.y, b.w, b.h, fld);
    if (!st.candles) for (int x = 0; x < b.w; x++) k_fill(b.x + x, top[i][x], 1, y0 - top[i][x], b.x + x < prog ? c1 : c0);
    else {
        int m = LV_MIN(t->n, b.w < 300 ? 24 : 28), s = LV_MAX(cw / m, 5), bw = s - 2;
        for (int k = 0; k < m; k++) {
            int o, h, l, c; agg(t, k, m, &o, &h, &l, &c);
            int x = b.x + k * s, yh = y0 - 4 - h * H / 255, yl = y0 - 4 - l * H / 255, ya = y0 - 4 - LV_MAX(o, c) * H / 255, bh = LV_MAX(LV_ABS(o - c) * H / 255, 3);
            for (int q = 0; q < bw; q++) { uint32_t col = x + q < prog ? c1 : c0;      // wzrost pełny, spadek pusty w środku
                if (q == bw / 2 - 1 || q == bw / 2) k_fill(x + q, yh, 1, yl - yh, col);
                k_fill(x + q, ya, 1, bh, col);
                if (c < o && bh > 6 && bw > 5 && q > 1 && q < bw - 2) k_fill(x + q, ya + 2, 1, bh - 4, fld); }
        }
    }
    int pad = b.w < 300 ? 12 : 16, X = b.x + pad, R = b.x + b.w - pad, mx = R - 8, my, px, pb, pw; const lv_font_t *pf, *f;
    static const lv_font_t *const S_T[] = { &fb_anton_30, &fb_anton_24 }, *const S_W[] = { &fb_anton_38, &fb_anton_30 }, *const S_B[] = { &fb_anton_46, &fb_anton_38, &fb_anton_30, &fb_anton_24 },
        *const S_H[] = { &fb_anton_64, &fb_anton_46, &fb_anton_38 }, *const P_B[] = { &fb_anton_116, &fb_anton_84, &fb_anton_64 }, *const P_H[] = { &fb_anton_182, &fb_anton_156, &fb_anton_116 }, *const P_N[] = { &fb_anton_72, &fb_anton_64 };
    if (tall) {
        f = k_fit(pc, -3, b.w - 78, P_H, 3); int yb = b.y + b.h - 22, e = k_txt(f, pc, X, yb, -3, ink); k_txt(&fb_anton_46, "%", e + 4, yb - k_cap(f) + 39, 0, ink);
        k_txt(k_fit(t->sym, 0, R - X - fb_text_w(&fb_anton_38, t->price, 0) - 14, S_H, 3), t->sym, X, b.y + 66, 0, ink);
        pf = &fb_anton_38; pb = b.y + 47; k_txr(&fb_archivo_19, t->cur, R - 22, b.y + 74, 0, sub); my = b.y + 67;
    } else if (big) {
        const lv_font_t *sf = k_fit(t->sym, 0, 104, S_B, 4); int side = LV_MAX(fb_text_w(sf, t->sym, 0), fb_text_w(&fb_anton_30, t->price, 0));
        f = k_fit(pc, -2, R - X - side - 40, P_B, 3); int yb = b.y + b.h - 19, e = k_txt(f, pc, X, yb, -2, ink); k_txt(&fb_anton_30, "%", e + 3, yb - k_cap(f) + 26, 0, ink);
        k_txr(sf, t->sym, R, b.y + 52, 0, ink);
        pf = &fb_anton_30; pb = b.y + 90; k_txr(&fb_archivo_19, t->cur, R - 22, b.y + 117, 0, sub); my = b.y + 110;
    } else {
        f = wide ? (st.cards ? &fb_anton_72 : &fb_anton_84) : st.cards ? &fb_anton_64 : k_fit(pc, -2, b.w - 46, P_N, 2);
        int yb = b.y + b.h - (st.cards ? 9 : 11), e = k_txt(f, pc, X - 2, yb, -2, ink); k_txt(&fb_anton_24, "%", e, yb - k_cap(f) + 21, 0, ink);
        k_txt(k_fit(t->sym, 0, b.w - 92, wide ? S_W : S_T, 2), t->sym, X, b.y + (wide ? 41 : 36), 0, ink);
        pf = &fb_archivo_19; pb = b.y + (wide ? (st.cards ? 49 : 52) : st.cards ? 57 : 59); k_txr(&fb_archivo_19, t->cur, R - 22, b.y + 27, 0, sub); my = b.y + 20;
    }
    pw = fb_text_w(pf, t->price, 0); px = tall || big || wide ? R - pw : X;
    if (fl_on[i]) { int hh = k_cap(pf); k_fill(px - 6, pb - hh - 4, pw + 12, hh + 8, ink); }
    k_txt(pf, t->price, px, pb, 0, fl_on[i] ? fld : ink);
    // sesja: pełne koło = otwarta, pół = pre/after, pusty kwadrat = zamknięta
    for (int dy = -7; dy <= 7; dy++) for (int dx = -7; dx <= 7; dx++) { int r2 = dx * dx + dy * dy; bool on;
        if (t->sess == FBW_OPEN) on = r2 <= 44; else if (t->sess == FBW_EXT) on = r2 <= 44 && (r2 >= 20 || dx < 0); else on = LV_ABS(dx) >= 4 || LV_ABS(dy) >= 4;
        if (on) k_fill(mx + dx, my + dy, 1, 1, ink); }
}
void fb_watch(const fb_meta_t *m, const fbw_item_t *items, int n, fbw_style_t style) {
    if (!wb) { wb = (fbw_buf_t *)W_ALLOC(sizeof(fbw_buf_t)); if (!wb) return; }
    N = LV_MIN(n, 8); st = style; cols = N <= 4 ? 2 : N <= 6 ? 3 : 4; rows = N <= 2 ? 1 : 2; prog = 0;
    memcpy(it, items, sizeof(fbw_item_t) * N); memset(fl_on, 0, sizeof fl_on);
    k_noclip(); k_fill(0, 0, FB_W, FB_H, K_BLK);
    for (int i = 0; i < N; i++) { box_t b = box(i); int H = b.h * (b.h >= 200 || b.w >= 380 ? 70 : 64) / 100 - 6;
        for (int x = 0; x < b.w; x++) { int u = x * (it[i].n - 1) * 256 / (b.w - 1), k = LV_MIN(u >> 8, it[i].n - 2), f = u - k * 256;   // sylwetka z cen zamknięcia
            int v = it[i].c[k] * (256 - f) + it[i].c[k + 1] * f; top[i][x] = (int16_t)(b.y + b.h - 6 - v / 256 * H * 94 / 25500); }
        tile(i); }
    k_footer(m, "WATCHLIST"); fb_dirty(0, 0, FB_W, FB_H);
}
static void redraw(int i, int x, int y, int w, int h) { k_clip(x, y, w, h); tile(i); k_noclip(); fb_dirty(x, y, w, h); }
void fb_watch_price(int i, const char *price, const char *pct) {
    if (!wb || i < 0 || i >= N) return;
    lv_snprintf(it[i].price, sizeof it[i].price, "%s", price); lv_snprintf(it[i].pct, sizeof it[i].pct, "%s", pct);
    fl_on[i] = true; flash[i] = now_ms + 350; box_t b = box(i); redraw(i, b.x, b.y, b.w, b.h);
}
void fb_watch_tick(uint32_t ms, uint32_t slot) {
    if (!wb) return;
    now_ms = ms;
    for (int i = 0; i < N; i++) if (fl_on[i] && ms >= flash[i]) { fl_on[i] = false; box_t b = box(i); redraw(i, b.x, b.y, b.w, LV_MIN(b.h, 100)); }
    int p = LV_MIN((int)((uint64_t)ms * FB_W / slot) & ~3, FB_W);
    if (p > prog) { int a = prog; prog = p;
        for (int i = 0; i < N; i++) { box_t b = box(i); int x1 = LV_MAX(a, b.x), x2 = LV_MIN(p, b.x + b.w); if (x1 < x2) redraw(i, x1, b.y, x2 - x1, b.h); } }
    k_footer_tick(ms);
}
