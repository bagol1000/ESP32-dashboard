// 7A. POMODORO (czas = znikający papier) i 7B. MESSAGE
#include "fb_kit.h"
#include <stdio.h>
#include <string.h>
static char lab[32], inf[40], dig[6]; static fb_pomo_t ps; static uint32_t total; static int px, blk;
#define PAPER 0xF2FFF7
#define TAPE_Y 134
#define TAPE_H 56
static int cellw(int i) { return i == 2 ? fb_text_w(&fb_anton_300, ":", 0) : 150; }     // cyfry mają stałą szerokość, więc nic nie skacze
static int cellx(int i) { int x = (FB_W - 600 - cellw(2)) / 2; for (int k = 0; k < i; k++) x += cellw(k); return x; }
static void face(uint32_t bg, uint32_t ink) {
    k_fill(0, 0, FB_W, FB_H, bg); k_txt(&fb_archivo_24, lab, 14, 28, 0, ink); k_txr(&fb_archivo_24, inf, 806, 28, 0, ink);
    if (ps == POMO_DONE) { k_txc(&fb_anton_300, "DONE!", 410, 298, 0, ink); return; }
    for (int i = 0; i < 5; i++) { char c[2] = { dig[i], 0 }; k_txc(&fb_anton_300, c, cellx(i) + cellw(i) / 2, 298, 0, ink); }
}
static void pdraw(int x, int y, int w, int h) {                       // dwa kolory, granica dokładnie na krawędzi papieru
    int m = LV_CLAMP(x, px, x + w);
    if (m > x) { k_clip(x, y, m - x, h); face(ps == POMO_DONE ? K_YEL : PAPER, ps == POMO_DONE ? K_ACC.ink : 0x0A0A0A); }
    if (m < x + w) { k_clip(m, y, x + w - m, h); face(K_BLK, PAPER); }
    k_noclip(); fb_dirty(x, y, w, h);
}
static void setdig(uint32_t left) { uint32_t s = (left + 999) / 1000; snprintf(dig, sizeof dig, "%02u:%02u", (unsigned)(s / 60 % 100), (unsigned)(s % 60)); }
void fb_pomodoro(const char *label, const char *info, fb_pomo_t st, uint32_t left, uint32_t tot) {
    snprintf(lab, sizeof lab, "%s", label); snprintf(inf, sizeof inf, "%s", info); ps = st; total = LV_MAX(tot, 1); blk = -1; setdig(left);
    px = st == POMO_DONE ? FB_W : (int)((uint64_t)FB_W * left / total); pdraw(0, 0, FB_W, FB_H);
    if (st == POMO_PAUSED) { k_tape(&fb_anton_46, "PAUSED   /   ", TAPE_Y, TAPE_H, TAPE_Y + 48, K_ACC.ink, K_YEL); k_tape_tick(0, 30); }
}
void fb_pomodoro_tick(uint32_t ms, uint32_t left) {
    if (ps == POMO_PAUSED) { k_tape_tick(ms, 30); return; }
    if (ps == POMO_DONE) { int k = (int)(ms / 833 % 5); if (k != blk) { blk = k; for (int i = 0; i < 5; i++) k_fill(190 + i * 46, 11, 36, 18, i == k ? K_ACC.ink : K_ACC.dim); fb_dirty(190, 11, 220, 18); } return; }
    char old[6]; memcpy(old, dig, sizeof old); setdig(left);
    for (int i = 0; i < 5; i++) if (old[i] != dig[i]) pdraw(cellx(i), 36, cellw(i), 268);
    int x = (int)((uint64_t)FB_W * left / total); if (x < px) { int a = px; px = x; pdraw(x, 0, a - x, FB_H); }
}
// ---------- MESSAGE ----------
static bool pinned; static uint32_t mtot; static int bx; static char mleft[16];
static void bar(int x, int w) {                                        // biały pasek, napis odwraca kolor na jego krawędzi
    int m = LV_CLAMP(x, bx, x + w);
    if (m > x) { k_clip(x, 275, m - x, 36); k_fill(0, 275, FB_W, 36, K_WHT); k_txt(&fb_anton_24, mleft, 14, 303, 0, 0x0A1050); }
    if (m < x + w) { k_clip(m, 275, x + w - m, 36); k_fill(0, 275, FB_W, 36, K_BLK); k_txt(&fb_anton_24, mleft, 14, 303, 0, K_WHT); }
    k_noclip(); fb_dirty(x, 275, w, 36);
}
static void setleft(uint32_t l) { uint32_t s = (l + 999) / 1000; snprintf(mleft, sizeof mleft, "%02u:%02u LEFT", (unsigned)(s / 60), (unsigned)(s % 60)); }
static int wrap(const char *s, const lv_font_t *f, char out[3][160]) {   // zwraca liczbę wierszy albo 9, gdy się nie mieści
    int n = 0; out[0][0] = 0;
    while (*s) { while (*s == ' ') s++; const char *e = s; while (*e && *e != ' ') e++; if (e == s) break;
        char t[160]; int l = (int)(e - s);
        if (l == 1 && *s == '-' && out[n][0] && n < 2) { out[++n][0] = 0; s = e; continue; }      // samotny myślnik = koniec wiersza
        if (out[n][0]) snprintf(t, sizeof t, "%s %.*s", out[n], l, s); else snprintf(t, sizeof t, "%.*s", l, s);
        if (fb_text_w(f, t, -1) <= 792) memcpy(out[n], t, sizeof t);
        else { if (!out[n][0] || n == 2) return 9; n++; snprintf(out[n], 160, "%.*s", l, s); if (fb_text_w(f, out[n], -1) > 792) return 9; }
        s = e; }
    return n + 1;
}
void fb_message(const char *s, const char *clock, const char *date, uint32_t tot) {
    static const lv_font_t *const F[] = { &fb_anton_116, &fb_anton_84, &fb_anton_64, &fb_anton_46 }; char L[3][160]; int i, n = 0, cap = 0, gap = 0;
    for (i = 0; i < 4; i++) { n = wrap(s, F[i], L); cap = k_cap(F[i]); gap = cap * 22 / 100; if (n <= 3 && n * cap + (n - 1) * gap <= 224) break; }
    if (i == 4) { i = 3; n = LV_MIN(n, 3); }                            // awaryjnie najmniejszy font; tekst maks. 64 znaki zawsze się mieści
    if (n > 1) gap = LV_MIN(cap * 32 / 100, LV_MAX(gap, (224 - n * cap) / (n - 1)));       // miejsce na ogonki i kreski
    k_noclip(); k_fill(0, 0, FB_W, 275, K_BLU); k_txt(&fb_archivo_24, "MESSAGE", 14, 28, 0, K_WHT); k_txr(&fb_archivo_24, clock, 806, 28, 0, K_WHT); k_txr(&fb_archivo_24, date, 722, 28, 0, 0xAEB8FF);
    int y = 48 + (224 - n * cap - (n - 1) * gap) / 2 + cap; for (int k = 0; k < n; k++, y += cap + gap) k_txt(F[i], L[k], 14, y, -1, K_WHT);
    pinned = tot == 0; mtot = LV_MAX(tot, 1);
    if (pinned) { k_tape(&fb_anton_24, "PINNED   /   ", 275, 36, 303, 0x0A1050, K_WHT); k_tape_tick(0, 24); } else { bx = FB_W; setleft(tot); bar(0, FB_W); }
    fb_dirty(0, 0, FB_W, FB_H);
}
void fb_message_tick(uint32_t ms, uint32_t left) {
    if (pinned) { k_tape_tick(ms, 24); return; }
    int x = (int)((uint64_t)FB_W * left / mtot), a = bx; char o[16]; memcpy(o, mleft, sizeof o); setleft(left); bx = x;
    if (strcmp(o, mleft)) bar(0, 160);
    if (x < a) bar(x, a - x);
}

// ---------- NIGHT AMBIENT CLOCK (poster style) ----------
static int nc_x, nc_ph;
static void draw_night_colon_blocks(uint32_t col) {
    // fb_anton_182 has no ':' glyph; two crisp geometric squares match Anton's bold poster colon
    k_fill(nc_x, 86,  22, 22, col);
    k_fill(nc_x, 154, 22, 22, col);
}
static void night_colon(int ph) {
    k_noclip();
    draw_night_colon_blocks(ph ? 0x4A524D : 0xE6ECE8);
    fb_dirty(nc_x, 86, 22, 90);
}
void fb_night(const char *hh, const char *mm, const char *date, const char *window,
              bool preview, const fb_night_item_t *items, int n) {
    k_noclip();
    k_fill(0, 0, FB_W, FB_H, K_BLK);

    // Top quiet-hours header bar
    fb_disc(&fb, 20, 20, 4.5f, FB_HEX(K_ACC.field));
    k_txt(&fb_archivo_24, preview ? "NIGHT PREVIEW" : "NIGHT", 34, 28, 0, K_GRY);
    int xr = 806;
    if (window && window[0]) {
        k_txr(&fb_archivo_19, window, xr, 27, 0, 0x6E7873);
        xr -= fb_text_w(&fb_archivo_19, window, 0) + 18;
    }
    if (date && date[0]) k_txr(&fb_archivo_19, date, xr, 27, 0, K_GRY);

    // Center giant Swiss poster clock (HH : MM)
    int wh = fb_text_w(&fb_anton_182, hh, -2);
    int wc = 22;
    int wm = fb_text_w(&fb_anton_182, mm, -2);
    int gap = 18, tot = wh + wc + wm + 2 * gap;
    int x0 = (FB_W - tot) / 2;
    k_txt(&fb_anton_182, hh, x0, 202, -2, 0xE6ECE8);
    nc_x = x0 + wh + gap; nc_ph = 0;
    draw_night_colon_blocks(0xE6ECE8);
    k_txt(&fb_anton_182, mm, nc_x + wc + gap, 202, -2, 0xE6ECE8);

    // Bottom pinned ticker strip (y = 224..308, bottom 9 px stays pure black for ST7701)
    k_fill(14, 224, FB_W - 28, 2, 0x262B28);
    if (n > 2) n = 2;
    if (n == 1) {
        const fb_night_item_t *it = &items[0];
        const k_pal_t *p = it->up ? &K_UP : &K_DN;
        char pc[16]; k_num(pc, sizeof pc, it->pct);
        k_fill(44, 242, 6, 48, it->ok ? p->live : 0x555E59);
        int sx = k_txt(&fb_anton_46, it->sym, 62, 284, 0, 0xE6ECE8);
        int br = 776;
        if (it->ok) {
            int pw = fb_text_w(&fb_anton_38, pc, 0) + 24;
            int bx = br - pw;
            k_fill(bx, 242, pw, 48, p->field);
            k_txc(&fb_anton_38, pc, bx + pw / 2, 280, 0, p->ink);
            int prx = bx - 22;
            if (prx - fb_text_w(&fb_anton_46, it->price, 0) > sx + 16)
                k_txr(&fb_anton_46, it->price, prx, 284, 0, 0xB8C4BD);
            else
                k_txr(&fb_anton_38, it->price, prx, 282, 0, 0xB8C4BD);
        } else {
            k_txr(&fb_archivo_24, "LOADING", br, 276, 0, 0x6E7873);
        }
    } else if (n == 2) {
        k_fill(411, 236, 1, 62, 0x262B28);    // odd x for ST7701 bounce-buffer stability
        for (int i = 0; i < 2; i++) {
            const fb_night_item_t *it = &items[i];
            const k_pal_t *p = it->up ? &K_UP : &K_DN;
            char pc[16]; k_num(pc, sizeof pc, it->pct);
            int bx = i == 0 ? 14 : 426;
            int br = i == 0 ? 396 : 806;
            k_fill(bx, 244, 6, 44, it->ok ? p->live : 0x555E59);
            int sx = k_txt(&fb_anton_38, it->sym, bx + 16, 282, 0, 0xE6ECE8);
            if (it->ok) {
                int pw = fb_text_w(&fb_anton_30, pc, 0) + 18;
                int px = br - pw;
                k_fill(px, 245, pw, 42, p->field);
                k_txc(&fb_anton_30, pc, px + pw / 2, 277, 0, p->ink);
                int pr_avail = px - 12 - (sx + 10);
                const lv_font_t *pf = fb_text_w(&fb_anton_30, it->price, 0) <= pr_avail ? &fb_anton_30 : &fb_archivo_24;
                k_txr(pf, it->price, px - 12, pf == &fb_anton_30 ? 279 : 276, 0, 0xB8C4BD);
            } else {
                k_txr(&fb_archivo_19, "--", br, 276, 0, 0x6E7873);
            }
        }
    }
    fb_dirty(0, 0, FB_W, FB_H);
}
void fb_night_tick(uint32_t ms) {
    int ph = (int)((ms / 1000U) & 1U);
    if (ph != nc_ph) { nc_ph = ph; night_colon(ph); }
}

// ---------- MACRO DATA PRE-EVENT ALERT OVERLAY (poster style) ----------
static uint32_t ma_tot;
static int      ma_bx;
static char     ma_left[18];

static void ma_bar(int x, int w) {
    int m = LV_CLAMP(x, ma_bx, x + w);
    if (m > x) {
        k_clip(x, 275, m - x, 36);
        k_fill(0, 275, FB_W, 36, K_WHT);
        k_txt(&fb_anton_24, ma_left, 14, 303, 0, K_DN.alert_dark);
    }
    if (m < x + w) {
        k_clip(m, 275, x + w - m, 36);
        k_fill(0, 275, FB_W, 36, K_BLK);
        k_txt(&fb_anton_24, ma_left, 14, 303, 0, K_WHT);
    }
    k_noclip();
    fb_dirty(x, 275, w, 36);
}

static void ma_setleft(uint32_t l) {
    uint32_t s = (l + 999U) / 1000U;
    snprintf(ma_left, sizeof ma_left, "ALERT %02u:%02u", (unsigned)(s / 60U), (unsigned)(s % 60U));
}

void fb_macro_alert(const char *title, const char *countdown, const char *detail, uint32_t total_ms) {
    k_noclip();
    k_fill(0, 0, FB_W, 275, K_DN.alert_field);
    k_fill(0, 0, FB_W, 6, K_WHT);
    k_txt(&fb_archivo_24, "MACRO DATA ALERT", 14, 34, 0, K_WHT);
    if (detail && detail[0]) {
        char u[48];
        k_txr(&fb_archivo_24, k_num(u, sizeof u, detail), 806, 34, 0, K_WHT);
    }

    static const lv_font_t *const CF[] = { &fb_anton_116, &fb_anton_84, &fb_anton_64 };
    const lv_font_t *cf = k_fit(countdown ? countdown : "NOW", -1, 792, CF, 3);
    int cy = 48 + k_cap(cf);
    k_txt(cf, countdown ? countdown : "NOW", 14, cy, -1, K_WHT);

    static const lv_font_t *const TF[] = { &fb_anton_64, &fb_anton_46, &fb_anton_38, &fb_anton_30 };
    const lv_font_t *tf = k_fit(title ? title : "US MACRO RELEASE", 0, 792, TF, 4);
    k_txt(tf, title ? title : "US MACRO RELEASE", 14, 248, 0, K_WHT);

    ma_tot = LV_MAX(total_ms, 1U);
    ma_bx  = FB_W;
    ma_setleft(ma_tot);
    ma_bar(0, FB_W);
    fb_dirty(0, 0, FB_W, FB_H);
}

void fb_macro_alert_tick(uint32_t ms, uint32_t left_ms) {
    (void)ms;
    int x = (int)((uint64_t)FB_W * left_ms / ma_tot), a = ma_bx;
    char o[18];
    memcpy(o, ma_left, sizeof o);
    ma_setleft(left_ms);
    ma_bx = x;
    if (strcmp(o, ma_left) != 0) ma_bar(0, 200);
    if (x < a) ma_bar(x, a - x);
}
