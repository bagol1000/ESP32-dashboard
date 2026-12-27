// 3. ECONOMIC CALENDAR: żółty panel najbliższego wydarzenia + lista
#include "fb_kit.h"
#include <stdio.h>
#include <string.h>
static fb_event_t nx; static bool wk, empty_scr, loading, red_alert; static int left, prog, nrow, npast;
#define YI (K_ACC.ink)
static void lines2(const char *s, const lv_font_t *f, int max, char *a, char *b, size_t cap) {   // podział na 2 wiersze po słowach
    size_t cut = strlen(s); snprintf(a, cap, "%s", s); b[0] = 0;
    while (fb_text_w(f, a, 0) > max) { while (cut && s[cut - 1] != ' ') cut--; if (!cut) return; cut--; snprintf(a, cap, "%.*s", (int)cut, s); snprintf(b, cap, "%s", s + cut + 1); }
}
static void panel(void) {
    static const lv_font_t *const CF[] = { &fb_anton_116, &fb_anton_84, &fb_anton_64 }, *const NF[] = { &fb_anton_38, &fb_anton_30 };
    char cd[16], a[48], b[48], t[40], u[40]; bool now = left <= 0;
    uint32_t bg  = red_alert ? K_DN.alert_field : (now ? 0x000000 : K_YEL);
    uint32_t ink = red_alert ? K_WHT            : (now ? K_YEL    : YI);
    uint32_t dim = red_alert ? K_DN.alert_dark  : (now ? K_ACC.dark : K_ACC.dim);
    if (now) snprintf(cd, sizeof cd, "NOW"); else if (left < 60) snprintf(cd, sizeof cd, "%dM", left);
    else if (left < 1440) snprintf(cd, sizeof cd, "%dH %dM", left / 60, left % 60); else snprintf(cd, sizeof cd, "%dD %dH", left / 1440, left % 1440 / 60);
    k_fill(0, 0, 360, K_BOT, bg);
    if (now && !red_alert) { k_fill(0, 0, 360, 6, K_YEL); k_fill(0, K_BOT - 6, 360, 6, K_YEL); }
    if (red_alert) { k_fill(0, 0, 360, 6, K_WHT); k_fill(0, K_BOT - 6, 360, 6, K_WHT); }
    k_txt(&fb_archivo_19, red_alert ? "MACRO ALERT / IMMINENT" : (wk ? "US / THIS WEEK" : "US / MED + HIGH"), 14, 28, 0, ink);
    if (!now) k_txt(&fb_anton_38, "IN", 14, 76, 0, ink);
    const lv_font_t *nf = k_fit(nx.name, 0, 332, NF, 2), *f; lines2(nx.name, nf, 332, a, b, sizeof a);
    int two = b[0] != 0; f = k_fit(cd, -1, 332, CF + two, 3 - two);          // nazwa w 2 wierszach: mniejsze odliczanie
    int y = 86 + k_cap(f); k_txt(f, cd, 14, y, -1, ink); f = nf;
    y += (b[0] ? 10 : 20) + k_cap(f); k_txt(f, a, 14, y, 0, ink); if (b[0]) k_txt(f, b, 14, y + k_cap(f) + 8, 0, ink);
    snprintf(t, sizeof t, "%s%s%s", nx.day, nx.day[0] ? " " : "", nx.time); int e = k_txt(&fb_archivo_19, t, 14, 268, 0, ink); k_impact(e + 10, 268, nx.impact, ink, dim);
    snprintf(t, sizeof t, "F %s   P %s", nx.fcst, nx.prev); k_txr(&fb_archivo_19, k_num(u, sizeof u, t[2] == '-' && t[3] == '-' ? "" : t), 344, 268, 0, ink); if (t[2] == '-' && t[3] == '-') k_txr(&fb_archivo_19, t, 344, 268, 0, ink);
}
static void val(const char *pre, const char *v, int x, int base, uint32_t c) {      // "--" zostaje, "-1.8M" dostaje prawdziwy minus
    char t[20], u[28]; snprintf(t, sizeof t, "%s %s", pre, v); k_txt(&fb_archivo_19, strcmp(v, "--") ? k_num(u, sizeof u, t) : t, x, base, 0, c);
}
void fb_calendar(const fb_meta_t *m, bool week, const fb_event_t *next, int min_left, bool alert_red, const fb_event_t *r, int n) {
    nx = *next; wk = week; left = min_left; red_alert = alert_red; prog = 0; empty_scr = false; nrow = LV_MIN(n, 5); npast = 0;
    k_noclip(); k_fill(0, 0, FB_W, FB_H, K_BLK); panel(); k_fill(360, 0, 8, K_BOT, red_alert ? K_DN.alert_dark : K_ACC.dark);
    for (int i = 0; i < nrow; i++) { const fb_event_t *e = &r[i]; int y0 = i * K_BOT / nrow, mid = y0 + K_BOT / nrow / 2; char a[48], b[48];
        uint32_t c = e->past ? 0x7F8882 : K_WHT, c2 = e->past ? 0x7F8882 : K_GRY; npast += e->past;
        if (i && !(r[i - 1].past && !e->past)) k_fill(382, y0 - 1, 438, 2, 0x262B28);
        if (e->day[0]) { k_txt(&fb_archivo_19, e->day, 382, mid - 7, 0, c2); k_txt(&fb_anton_30, e->time, 382, mid + 21, 0, c); } else k_txt(&fb_anton_30, e->time, 382, mid + 13, 0, c);
        k_impact(464, mid + 9, e->impact, e->past ? c : K_YEL, 0x2B302D);
        lines2(e->name, &fb_archivo_19, 312, a, b, sizeof a); k_txt(&fb_archivo_19, a, 496, mid - 4, 0, c);
        val("F", e->fcst, 496, mid + 20, c2); val("P", e->prev, 620, mid + 20, c2); }
    if (!nrow) k_txc(&fb_archivo_24, "NO OTHER EVENTS", 594, 148, 0, K_GRY);
    if (npast) { int y = npast * K_BOT / LV_MAX(nrow, 1); y = LV_MIN(y, K_BOT - 2); k_fill(368, y - 2, 452, 4, K_YEL); }
    k_footer(m, "CALENDAR"); fb_dirty(0, 0, FB_W, FB_H);
}
void fb_calendar_left(int min_left) { if (empty_scr) return; left = min_left; k_noclip(); panel(); fb_dirty(0, 0, 360, K_BOT); }
static char e1[24], e2[24]; static fb_meta_t em;
static void efield(void) {
    k_fill(0, 0, prog, 252, 0x1626A8); k_fill(prog, 0, FB_W - prog, 252, K_BLU);
    k_txt(&fb_archivo_19, wk ? "US / THIS WEEK" : "US / MED + HIGH", 14, 26, 0, K_WHT); char b[20]; snprintf(b, sizeof b, "CALENDAR %d/%d", em.page, em.pages); k_txr(&fb_archivo_19, b, 806, 26, 0, K_WHT);
    k_txt(&fb_anton_116, e1, 12, 138, -1, K_WHT); k_txt(&fb_anton_116, e2, 12, 247, -1, K_WHT);
}
void fb_calendar_empty(const fb_meta_t *m, const char *l1, const char *l2, const char *sub, const char *foot, bool load) {
    char t[120]; em = *m; empty_scr = true; loading = load; prog = 0; wk = false; snprintf(e1, sizeof e1, "%s", l1); snprintf(e2, sizeof e2, "%s", l2);
    k_noclip(); efield(); snprintf(t, sizeof t, "%s   /   ", sub);
    if (!load) k_tape(&fb_archivo_24, t, 252, 27, 274, 0x0A1050, K_WHT);
    k_footer(m, NULL); k_txt(&fb_archivo_19, m->date, 72, 302, 0, K_GRY); k_txc(&fb_archivo_19, foot, 410, 302, 0, K_WHT); fb_dirty(0, 0, FB_W, FB_H);
}
void fb_calendar_tick(uint32_t ms, uint32_t slot) {
    if (empty_scr) {
        int p = LV_MIN((int)((uint64_t)ms * FB_W / slot) & ~3, FB_W);
        if (p > prog) { int a = prog; prog = p; k_clip(a, 0, p - a, 252); efield(); k_noclip(); fb_dirty(a, 0, p - a, 252); }
        if (!loading) k_tape_tick(ms, 46);
        else { int o = (int)(ms * 160 / 1000 % 80); k_fill(0, 252, FB_W, 27, K_WHT); for (int r = 0; r < 27; r++) for (int x = o - 80; x < FB_W + 20; x += 80) k_fill(x - r * 20 / 27, 252 + r, 40, 1, K_BLU); fb_dirty(0, 252, FB_W, 27); }
    } else {
        if (left > 0) { int o = (int)(ms * (red_alert ? 120 : (left < 60 ? 90 : 45)) / 1000 % 36);           // strzałki, szybciej przy alercie
            uint32_t cbg = red_alert ? K_DN.alert_field : K_YEL;
            uint32_t cfg = red_alert ? K_WHT            : YI;
            k_clip(66, 44, 282, 32); k_fill(66, 44, 282, 32, cbg);
            for (int r = 0; r < 32; r++) { int k = (r < 16 ? r : 31 - r) * 14 / 16; for (int x = 66 - 36 + o; x < 360; x += 36) k_fill(x + k, 44 + r, 12, 1, cfg); }
            k_noclip(); fb_dirty(66, 44, 282, 32); }
        int p = LV_MIN((int)((uint64_t)ms * K_BOT / slot), K_BOT);
        if (p > prog) { k_fill(360, prog, 8, p - prog, K_WHT); fb_dirty(360, prog, 8, p - prog); prog = p; }
    }
    k_footer_tick(ms);
}
