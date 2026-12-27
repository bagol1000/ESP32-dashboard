// 11. EARNINGS CALENDAR: bold Swiss Poster split — hero next report + upcoming list
#include "fb_kit.h"
#include <stdio.h>
#include <string.h>

static fb_earn_item_t hero;
static fb_meta_t em;
static char e1[28], e2[28];
static bool empty_scr, loading;
static int prog, horiz;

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

static bool has_val(const char *s) {
    return s && s[0] && strcmp(s, "--") != 0 && strcmp(s, "-") != 0;
}

static void fmt_metric(char *out, size_t cap, const char *tag, const char *raw) {
    char up[24], tmp[36];
    upcpy(up, sizeof up, raw);
    size_t tl = strlen(tag);
    if (strncmp(up, tag, tl) == 0 && (up[tl] == ' ' || up[tl] == ':')) {
        snprintf(tmp, sizeof tmp, "%s", up);
    } else {
        snprintf(tmp, sizeof tmp, "%s %s", tag, up);
    }
    k_num(out, cap, tmp);
}

static void draw_stripes(uint32_t ms) {
    int o = (int)((uint64_t)ms * 160 / 1000 % 80);
    k_fill(0, 252, FB_W, 27, K_WHT);
    for (int r = 0; r < 27; r++) {
        for (int x = o - 80; x < FB_W + 20; x += 80) {
            k_fill(x - r * 20 / 27, 252 + r, 40, 1, K_BLU);
        }
    }
}

static void panel(void) {
    static const lv_font_t *const SF[] = { &fb_anton_84, &fb_anton_64, &fb_anton_50 };
    static const lv_font_t *const CF[] = { &fb_anton_64, &fb_anton_46, &fb_anton_38 };
    bool today = hero.days_away <= 0;
    uint32_t bg  = today ? K_BLK : K_YEL;
    uint32_t ink = today ? K_YEL : K_ACC.ink;
    char hdr[32], sym[16], cd[16], dt[24], sess[8], meta[36], eps[32], rev[32];

    k_clip(0, 0, 340, K_BOT);
    k_fill(0, 0, 340, K_BOT, bg);
    if (today) {
        k_fill(0, 0, 340, 6, K_YEL);
        k_fill(0, K_BOT - 6, 340, 6, K_YEL);
    }

    if (horiz > 0) snprintf(hdr, sizeof hdr, "NEXT EARNINGS / %dD", horiz);
    else           snprintf(hdr, sizeof hdr, "NEXT EARNINGS");
    k_txt(&fb_archivo_19, hdr, 14, 28, 0, ink);

    upcpy(sym, sizeof sym, hero.sym);
    upcpy(cd,  sizeof cd,  hero.cd);
    if (!cd[0]) {
        if (today) snprintf(cd, sizeof cd, "TODAY");
        else       snprintf(cd, sizeof cd, "IN %dD", hero.days_away);
    }

    const lv_font_t *sf = k_fit(sym, -1, 312, SF, 3);
    int y = 44 + k_cap(sf);
    k_txt(sf, sym, 14, y, -1, ink);

    const lv_font_t *cf = k_fit(cd, -1, 312, CF, 3);
    y += 18 + k_cap(cf);
    k_txt(cf, cd, 14, y, -1, ink);

    if (has_val(hero.rev) && y <= 216) {
        fmt_metric(rev, sizeof rev, "REV", hero.rev);
        k_txr(&fb_archivo_19, rev, 326, 238, 0, ink);
    }

    upcpy(dt, sizeof dt, hero.date_lbl);
    upcpy(sess, sizeof sess, hero.sess);
    if (dt[0] && sess[0]) snprintf(meta, sizeof meta, "%s  %s", dt, sess);
    else                  snprintf(meta, sizeof meta, "%s%s", dt, sess);
    k_txt(&fb_archivo_19, meta, 14, 264, 0, ink);

    if (has_val(hero.eps)) {
        fmt_metric(eps, sizeof eps, "EPS", hero.eps);
        k_txr(&fb_archivo_19, eps, 326, 264, 0, ink);
    }
    k_noclip();
}

static void draw_row(int i, int nrow, const fb_earn_item_t *e) {
    static const lv_font_t *const SF[] = { &fb_anton_30, &fb_anton_24 };
    int y0 = i * K_BOT / nrow;
    int y1 = (i + 1) * K_BOT / nrow;
    int rh = y1 - y0;
    int mid = y0 + rh / 2;

    if (i > 0) k_fill(362, y0 - 1, FB_W - 362 - 12, 2, 0x262B28);

    k_clip(348, y0, FB_W - 348, rh);
    if (e->days_away <= 0) k_fill(352, y0 + 6, 4, rh - 12, K_YEL);

    char sym[16], cd[16], dt[20], sess[8], eps[28], rev[28], sub[64];
    upcpy(sym,  sizeof sym,  e->sym);
    upcpy(cd,   sizeof cd,   e->cd);
    upcpy(dt,   sizeof dt,   e->date_lbl);
    upcpy(sess, sizeof sess, e->sess);
    if (!cd[0]) {
        if (e->days_away <= 0) snprintf(cd, sizeof cd, "TODAY");
        else                   snprintf(cd, sizeof cd, "IN %dD", e->days_away);
    }

    const lv_font_t *sf = k_fit(sym, 0, 114, SF, 2);
    k_txt(sf, sym, 362, mid + k_cap(sf) / 2, 0, K_WHT);

    int cd_w = fb_text_w(&fb_anton_24, cd, 0);
    int cd_x = 806 - cd_w;
    uint32_t cd_col = (e->days_away <= 1) ? K_YEL : K_WHT;
    k_txr(&fb_anton_24, cd, 806, mid + k_cap(&fb_anton_24) / 2, 0, cd_col);

    int mx = 486;
    int mr = cd_x - 10;
    if (mr > mx + 20) {
        k_clip(mx, y0, mr - mx, rh);
        int tx = k_txt(&fb_archivo_19, dt, mx, mid - 4, 0, K_WHT);
        if (sess[0]) {
            int sw = fb_text_w(&fb_archivo_19, sess, 0);
            int bx = tx + 8;
            if (bx + sw + 10 <= mr) {
                uint32_t bbg = 0x2B302D, bfg = K_WHT;
                if (strcmp(sess, "BMO") == 0)      { bbg = K_YEL; bfg = K_ACC.ink; }
                else if (strcmp(sess, "AMC") == 0) { bbg = K_BLU; bfg = K_WHT; }
                k_fill(bx, mid - 21, sw + 10, 20, bbg);
                k_txt(&fb_archivo_19, sess, bx + 5, mid - 4, 0, bfg);
            }
        }

        bool he = has_val(e->eps), hr = has_val(e->rev);
        sub[0] = 0;
        if (he && hr) {
            fmt_metric(eps, sizeof eps, "EPS", e->eps);
            fmt_metric(rev, sizeof rev, "REV", e->rev);
            snprintf(sub, sizeof sub, "%s  %s", eps, rev);
            if (fb_text_w(&fb_archivo_19, sub, 0) > mr - mx) {
                snprintf(sub, sizeof sub, "%s", eps);
            }
        } else if (he) {
            fmt_metric(sub, sizeof sub, "EPS", e->eps);
        } else if (hr) {
            fmt_metric(sub, sizeof sub, "REV", e->rev);
        } else {
            snprintf(sub, sizeof sub, "EPS --");
        }
        k_txt(&fb_archivo_19, sub, mx, mid + 20, 0, K_GRY);
    }
    k_noclip();
}

static void efield(void) {
    static const lv_font_t *const EF[] = { &fb_anton_116, &fb_anton_84, &fb_anton_64 };
    char b[28];
    k_fill(0, 0, prog, 252, 0x1626A8);
    k_fill(prog, 0, FB_W - prog, 252, K_BLU);
    k_txt(&fb_archivo_19, "EARNINGS CALENDAR", 14, 26, 0, K_WHT);
    snprintf(b, sizeof b, "EARNINGS %d/%d", em.page, em.pages);
    k_txr(&fb_archivo_19, b, 806, 26, 0, K_WHT);

    const lv_font_t *f1 = k_fit(e1, -1, FB_W - 24, EF, 3);
    const lv_font_t *f2 = k_fit(e2, -1, FB_W - 24, EF, 3);
    k_txt(f1, e1, 12, 138, -1, K_WHT);
    k_txt(f2, e2, 12, 247, -1, K_WHT);
}

void fb_earnings(const fb_meta_t *m, const fb_earn_item_t *items, int n, int horizon_days) {
    if (!items || n <= 0) {
        fb_earnings_empty(m, "NO EARNINGS", "IN WINDOW", "NO UPCOMING REPORTS SCHEDULED", "EARNINGS", false);
        return;
    }
    hero = items[0];
    horiz = horizon_days;
    prog = 0;
    empty_scr = false;
    loading = false;

    k_noclip();
    k_fill(0, 0, FB_W, FB_H, K_BLK);
    panel();
    k_fill(340, 0, 8, K_BOT, K_ACC.dark);

    int nrow = LV_MIN(n - 1, 5);
    if (nrow <= 0) {
        k_txc(&fb_archivo_24, "NO OTHER REPORTS IN WINDOW", 584, 148, 0, K_GRY);
    } else {
        for (int i = 0; i < nrow; i++) {
            draw_row(i, nrow, &items[i + 1]);
        }
    }

    k_footer(m, "EARNINGS");
    fb_dirty(0, 0, FB_W, FB_H);
}

void fb_earnings_empty(const fb_meta_t *m, const char *l1, const char *l2,
                       const char *sub, const char *foot, bool load) {
    char s[100], t[120], ft[32];
    em = *m;
    empty_scr = true;
    loading = load;
    prog = 0;
    upcpy(e1, sizeof e1, l1);
    upcpy(e2, sizeof e2, l2);
    upcpy(s,  sizeof s,  sub ? sub : "EARNINGS CALENDAR");
    upcpy(ft, sizeof ft, foot ? foot : "EARNINGS");

    k_noclip();
    efield();
    if (!load) {
        snprintf(t, sizeof t, "%s   /   ", s);
        k_tape(&fb_archivo_24, t, 252, 27, 274, 0x0A1050, K_WHT);
    } else {
        draw_stripes(0);
    }

    k_footer(m, NULL);
    k_txt(&fb_archivo_19, m->date, 72, 302, 0, K_GRY);
    k_txc(&fb_archivo_19, ft, 410, 302, 0, K_WHT);
    fb_dirty(0, 0, FB_W, FB_H);
}

void fb_earnings_tick(uint32_t ms, uint32_t slot_ms) {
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
        if (!loading) {
            if (k_strip.px && k_strip.w > 0) k_tape_tick(ms, 46);
        } else {
            draw_stripes(ms);
            fb_dirty(0, 252, FB_W, 27);
        }
    } else {
        int p = LV_MIN((int)((uint64_t)ms * K_BOT / slot_ms), K_BOT);
        if (p > prog) {
            k_fill(340, prog, 8, p - prog, K_WHT);
            fb_dirty(340, prog, 8, p - prog);
            prog = p;
        }
    }
    k_footer_tick(ms);
}
