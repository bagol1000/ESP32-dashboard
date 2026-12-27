// 12. PORTFOLIO P&L: full-bleed colored hero + live position rows
#include "fb_kit.h"
#include <stdio.h>
#include <string.h>

static fb_meta_t em;
static char e1[28], e2[28];
static bool empty_scr;
static int prog;

static void upcpy(char *dst, size_t cap, const char *src) {
    if (!cap) return;
    size_t k = 0;
    if (src) {
        for (; src[k] && k + 1 < cap; k++) {
            unsigned char c = (unsigned char)src[k];
            if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 32);
            else if (c == '|') c = '/';
            else if (c == '_') c = ' ';
            dst[k] = (char)c;
        }
    }
    dst[k] = 0;
}

static void fmt_num(char *out, size_t cap, const char *src) {
    char up[32];
    upcpy(up, sizeof up, src);
    if (!up[0] || strcmp(up, "--") == 0) {
        snprintf(out, cap, "--");
    } else {
        k_num(out, cap, up);
    }
}

static void draw_hero(const fb_port_t *d) {
    static const lv_font_t *const VF[]  = { &fb_anton_72, &fb_anton_64, &fb_anton_50, &fb_anton_38 };
    static const lv_font_t *const PF[]  = { &fb_anton_46, &fb_anton_38, &fb_anton_30 };
    static const lv_font_t *const PCF[] = { &fb_anton_30, &fb_anton_24 };
    const k_pal_t *p = d->total_up ? &K_UP : &K_DN;
    uint32_t bg  = d->has_data ? p->field : 0x161B18;
    uint32_t ink = d->has_data ? p->ink   : K_WHT;

    k_clip(0, 0, 348, K_BOT);
    k_fill(0, 0, 348, 228, bg);
    k_txt(&fb_archivo_19, "PORTFOLIO VALUE", 14, 28, 0, d->has_data ? ink : K_GRY);

    if (d->has_data) {
        char tv[24], tp[24], tc[20];
        fmt_num(tv, sizeof tv, d->total_val);
        fmt_num(tp, sizeof tp, d->total_pnl);
        fmt_num(tc, sizeof tc, d->total_pct);

        const lv_font_t *vf = k_fit(tv, -1, 320, VF, 4);
        int y = 42 + k_cap(vf);
        k_txt(vf, tv, 14, y, -1, ink);

        const lv_font_t *pf = k_fit(tp, -1, 320, PF, 3);
        y += 16 + k_cap(pf);
        k_txt(pf, tp, 14, y, -1, ink);

        const lv_font_t *pcf = k_fit(tc, 0, 320, PCF, 2);
        y += 12 + k_cap(pcf);
        if (y > 220) y = 220;
        k_txt(pcf, tc, 14, y, 0, ink);
    } else {
        k_txt(&fb_anton_72, "--", 14, 102, 0, K_GRY);
        k_txt(&fb_archivo_19, "WAITING FOR DATA", 14, 152, 0, K_GRY);
    }

    // Bottom Today contrast strip (y = 228..279)
    k_fill(0, 228, 348, K_BOT - 228, 0x0A0D0B);
    k_txt(&fb_archivo_19, "TODAY", 14, 260, 0, K_GRY);

    if (d->has_data) {
        char dp[24], dc[20], both[48];
        fmt_num(dp, sizeof dp, d->day_pnl);
        fmt_num(dc, sizeof dc, d->day_pct);
        uint32_t dcol = d->day_up ? K_UP.live : K_DN.live;

        if (d->day_pct[0]) snprintf(both, sizeof both, "%s  %s", dp, dc);
        else               snprintf(both, sizeof both, "%s", dp);

        int max_w = 334 - 88;
        if (fb_text_w(&fb_archivo_24, both, 0) <= max_w) {
            k_txr(&fb_archivo_24, both, 334, 262, 0, dcol);
        } else if (fb_text_w(&fb_archivo_19, both, 0) <= max_w) {
            k_txr(&fb_archivo_19, both, 334, 260, 0, dcol);
        } else {
            k_txr(&fb_archivo_19, dp, 334, 249, 0, dcol);
            k_txr(&fb_archivo_19, dc, 334, 271, 0, dcol);
        }
    } else {
        k_txr(&fb_archivo_24, "--", 334, 262, 0, K_GRY);
    }
    k_noclip();
}

static void draw_pos_row(int i, int cnt, const fb_port_row_t *r) {
    static const lv_font_t *const SF[] = { &fb_anton_30, &fb_anton_24 };
    const k_pal_t *rp = r->up ? &K_UP : &K_DN;
    int y0 = i * K_BOT / cnt;
    int y1 = (i + 1) * K_BOT / cnt;
    int rh = y1 - y0;
    int mid = y0 + rh / 2;

    if (i > 0) k_fill(366, y0 - 1, FB_W - 366 - 10, 2, 0x262B28);

    k_clip(356, y0, FB_W - 356, rh);

    // 6 px left status bar
    k_fill(360, y0 + 5, 6, rh - 10, r->ok ? rp->live : 0x3A423D);

    char sym[16], val[24], pa[24], pp[20];
    upcpy(sym, sizeof sym, r->sym);
    fmt_num(val, sizeof val, r->ok ? r->val     : "--");
    fmt_num(pa,  sizeof pa,  r->ok ? r->pnl_abs : "--");
    fmt_num(pp,  sizeof pp,  r->ok ? r->pnl_pct : "--");

    const lv_font_t *sf = k_fit(sym, 0, 108, SF, 2);
    int sym_end = k_txt(sf, sym, 374, mid + k_cap(sf) / 2, 0, K_WHT);

    // Right-aligned colored % pill
    int pw = fb_text_w(&fb_archivo_19, pp, 0);
    int pill_w = LV_CLAMP(74, pw + 14, 112);
    int pill_h = LV_MIN(28, rh - 10);
    int pill_x = 808 - pill_w;
    int pill_y = mid - pill_h / 2;
    uint32_t pbg = r->ok ? rp->field : 0x2B302D;
    uint32_t pfg = r->ok ? rp->ink   : K_GRY;
    k_fill(pill_x, pill_y, pill_w, pill_h, pbg);
    k_clip(pill_x + 2, pill_y, pill_w - 4, pill_h);
    k_txc(&fb_archivo_19, pp, pill_x + pill_w / 2, mid + k_cap(&fb_archivo_19) / 2, 0, pfg);

    // Right-aligned P&L $
    k_clip(356, y0, pill_x - 356 - 6, rh);
    int pa_w = fb_text_w(&fb_archivo_19, pa, 0);
    int pa_xr = pill_x - 10;
    int pa_x  = pa_xr - pa_w;
    k_txr(&fb_archivo_19, pa, pa_xr, mid + k_cap(&fb_archivo_19) / 2, 0, r->ok ? rp->live : K_GRY);

    // Middle: position value
    int vx = LV_MAX(482, sym_end + 10);
    if (pa_x - vx > 24) {
        k_clip(vx, y0, pa_x - vx - 8, rh);
        k_txt(&fb_archivo_19, val, vx, mid + k_cap(&fb_archivo_19) / 2, 0, 0xD7DED9);
    }
    k_noclip();
}

static void efield(void) {
    static const lv_font_t *const EF[] = { &fb_anton_116, &fb_anton_84, &fb_anton_64 };
    char b[28];
    k_fill(0, 0, prog, 252, 0x1626A8);
    k_fill(prog, 0, FB_W - prog, 252, K_BLU);
    k_txt(&fb_archivo_19, "PORTFOLIO P&L", 14, 26, 0, K_WHT);
    snprintf(b, sizeof b, "PORTFOLIO %d/%d", em.page, em.pages);
    k_txr(&fb_archivo_19, b, 806, 26, 0, K_WHT);

    const lv_font_t *f1 = k_fit(e1, -1, FB_W - 24, EF, 3);
    const lv_font_t *f2 = k_fit(e2, -1, FB_W - 24, EF, 3);
    k_txt(f1, e1, 12, 138, -1, K_WHT);
    k_txt(f2, e2, 12, 247, -1, K_WHT);
}

void fb_portfolio(const fb_meta_t *m, const fb_port_t *d) {
    if (!d) {
        fb_portfolio_empty(m, "NO PORTFOLIO", "CONFIGURED", "ADD POSITIONS IN SETTINGS");
        return;
    }
    prog = 0;
    empty_scr = false;

    const k_pal_t *p = d->total_up ? &K_UP : &K_DN;
    uint32_t spine_bg = d->has_data ? p->shut0 : 0x262B28;

    k_noclip();
    k_fill(0, 0, FB_W, FB_H, K_BLK);
    draw_hero(d);
    k_fill(348, 0, 8, K_BOT, spine_bg);

    int cnt = LV_CLAMP(0, d->count, 6);
    if (cnt <= 0) {
        k_txc(&fb_archivo_24, "NO POSITIONS", 356 + (FB_W - 356) / 2, 148, 0, K_GRY);
    } else {
        for (int i = 0; i < cnt; i++) {
            draw_pos_row(i, cnt, &d->rows[i]);
        }
    }

    k_footer(m, "PORTFOLIO");
    fb_dirty(0, 0, FB_W, FB_H);
}

void fb_portfolio_empty(const fb_meta_t *m, const char *l1, const char *l2, const char *sub) {
    char s[100], t[120];
    em = *m;
    empty_scr = true;
    prog = 0;
    upcpy(e1, sizeof e1, l1);
    upcpy(e2, sizeof e2, l2);
    upcpy(s,  sizeof s,  sub ? sub : "PORTFOLIO TRACKER");

    k_noclip();
    efield();
    snprintf(t, sizeof t, "%s   /   ", s);
    k_tape(&fb_archivo_24, t, 252, 27, 274, 0x0A1050, K_WHT);

    k_footer(m, "PORTFOLIO");
    fb_dirty(0, 0, FB_W, FB_H);
}

void fb_portfolio_tick(uint32_t ms, uint32_t slot_ms) {
    if (!slot_ms) slot_ms = 1;
    if (empty_scr) {
        int p = LV_MIN((int)((uint64_t)ms * FB_W / slot_ms) & ~3, FB_W);
        if (p > prog) {
            int a = prog;
            prog = p;
            k_clip(a, 0, p - a, 252);
            efield();
            k_noclip();
            fb_dirty(a, 0, p - a, 252);
        }
        if (k_strip.px && k_strip.w > 0) k_tape_tick(ms, 46);
    } else {
        int p = LV_MIN((int)((uint64_t)ms * K_BOT / slot_ms), K_BOT);
        if (p > prog) {
            k_fill(348, prog, 8, p - prog, K_WHT);
            fb_dirty(348, prog, 8, p - prog);
            prog = p;
        }
    }
    k_footer_tick(ms);
}
