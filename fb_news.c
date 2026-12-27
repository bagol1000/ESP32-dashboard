// 13. MARKET NEWS: blue breaking lead block + headline wire list
#include "fb_kit.h"
#include <stdio.h>
#include <string.h>

static fb_news_item_t lead;
static fb_meta_t em;
static char e1[28], e2[28];
static bool empty_scr, loading;
static int prog;

// Normalize news text to uppercase 0x20..0x5A + U+2212 (handling common UTF-8 punctuation)
static void news_norm(char *dst, size_t cap, const char *src) {
    if (!cap) return;
    size_t k = 0;
    if (src) {
        const unsigned char *p = (const unsigned char *)src;
        while (*p && k + 1 < cap) {
            unsigned char c = *p;
            if (c < 0x80) {
                if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 32);
                else if (c == '\r' || c == '\n' || c == '\t' || c == '_') c = ' ';
                else if (c == '|') c = '/';
                else if (c == '[' || c == '{') c = '(';
                else if (c == ']' || c == '}') c = ')';
                else if (c == '~') c = '-';
                else if (c == '`' || c == '^') c = '\'';
                else if (c < 0x20 || c > 0x5A) c = ' ';
                if (!(c == ' ' && k > 0 && dst[k - 1] == ' ')) dst[k++] = (char)c;
                p++;
            } else if (c == 0xE2 && p[1] == 0x80 && p[2]) {
                unsigned char b2 = p[2];
                if (b2 == 0x93 || b2 == 0x94)      dst[k++] = '-';
                else if (b2 == 0x98 || b2 == 0x99) dst[k++] = '\'';
                else if (b2 == 0x9C || b2 == 0x9D) dst[k++] = '"';
                else if (b2 == 0xA6 && k + 3 < cap) { dst[k++] = '.'; dst[k++] = '.'; dst[k++] = '.'; }
                p += 3;
            } else if (c == 0xE2 && p[1] == 0x88 && p[2] == 0x92) {
                if (k + 3 < cap) { dst[k++] = (char)0xE2; dst[k++] = (char)0x88; dst[k++] = (char)0x92; }
                p += 3;
            } else if ((c & 0xE0) == 0xC0 && p[1]) {
                p += 2;
            } else if ((c & 0xF0) == 0xE0 && p[1] && p[2]) {
                p += 3;
            } else if ((c & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) {
                p += 4;
            } else {
                p++;
            }
        }
    }
    while (k > 0 && dst[k - 1] == ' ') k--;
    dst[k] = 0;
}

static void trunc_ell(const lv_font_t *f, const char *s, int max_w, char *out, size_t cap) {
    if (!cap) return;
    snprintf(out, cap, "%s", s);
    if (fb_text_w(f, out, 0) <= max_w) return;

    size_t len = strlen(out);
    while (len > 0) {
        // Step back over UTF-8 continuation bytes if any
        len--;
        while (len > 0 && (((unsigned char)out[len] & 0xC0) == 0x80)) len--;
        size_t trim = len;
        while (trim > 0 && out[trim - 1] == ' ') trim--;
        if (trim + 4 <= cap) {
            memcpy(out + trim, "...", 4);
            if (fb_text_w(f, out, 0) <= max_w) return;
        }
        out[len] = 0;
    }
    out[0] = 0;
}

static void wrap2(const lv_font_t *f, const char *s, int max_w, char *l1, char *l2, size_t cap) {
    l1[0] = 0;
    l2[0] = 0;
    if (!s || !s[0]) return;
    if (fb_text_w(f, s, 0) <= max_w) {
        snprintf(l1, cap, "%s", s);
        return;
    }

    size_t total = strlen(s);
    size_t best_space = 0;
    size_t best_char = 0;
    for (size_t i = 1; i <= total && i < cap; i++) {
        if (i < total && (((unsigned char)s[i] & 0xC0) == 0x80)) continue;
        memcpy(l1, s, i);
        l1[i] = 0;
        if (fb_text_w(f, l1, 0) <= max_w) {
            best_char = i;
            if (i < total && s[i] == ' ') best_space = i;
        } else {
            break;
        }
    }

    size_t cut = best_space ? best_space : (best_char ? best_char : 1);
    if (cut >= cap) cut = cap - 1;
    memcpy(l1, s, cut);
    l1[cut] = 0;

    const char *rest = s + cut;
    while (*rest == ' ') rest++;
    if (*rest) trunc_ell(f, rest, max_w, l2, cap);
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

// Note: does NOT touch k_clip() so tick can repaint dirty vertical slices cleanly
static void lead_block(void) {
    char src[28], cat[16], age[16], hl[100], l1[100], l2[100];
    k_fill(0, 0, prog, 108, 0x1626A8);
    k_fill(prog, 0, FB_W - prog, 108, K_BLU);

    news_norm(src, sizeof src, lead.source);
    news_norm(cat, sizeof cat, lead.cat);
    news_norm(age, sizeof age, lead.age);
    news_norm(hl,  sizeof hl,  lead.headline);

    int x = 14;
    if (cat[0]) {
        int cw = fb_text_w(&fb_archivo_19, cat, 0);
        k_fill(x, 7, cw + 14, 21, K_YEL);
        k_txt(&fb_archivo_19, cat, x + 7, 24, 0, K_ACC.ink);
        x += cw + 24;
    }
    if (src[0]) {
        k_txt(&fb_archivo_19, src, x, 24, 0, K_WHT);
    }
    if (age[0]) {
        k_txr(&fb_archivo_19, age, 806, 24, 0, K_WHT);
    }

    const lv_font_t *hf = &fb_anton_30;
    wrap2(hf, hl, FB_W - 28, l1, l2, sizeof l1);
    int cap = k_cap(hf);
    if (l2[0]) {
        int y1 = 36 + cap;
        int y2 = y1 + cap + 8;
        if (y2 > 103) y2 = 103;
        k_txt(hf, l1, 14, y1, 0, K_WHT);
        k_txt(hf, l2, 14, y2, 0, K_WHT);
    } else {
        k_txt(hf, l1, 14, 68 + cap / 2, 0, K_WHT);
    }
}

static void draw_story_row(int i, int nrow, const fb_news_item_t *it) {
    int y0 = 110 + i * (K_BOT - 110) / nrow;
    int y1 = 110 + (i + 1) * (K_BOT - 110) / nrow;
    int rh = y1 - y0;

    if (i > 0) k_fill(14, y0 - 1, FB_W - 28, 2, 0x262B28);

    k_clip(0, y0, FB_W, rh);
    k_fill(14, y0 + 7, 5, rh - 14, (i & 1) ? K_BLU : K_YEL);

    char src[28], cat[16], age[16], meta[48], hl[100], line[100];
    news_norm(src, sizeof src, it->source);
    news_norm(cat, sizeof cat, it->cat);
    news_norm(age, sizeof age, it->age);
    news_norm(hl,  sizeof hl,  it->headline);

    if (src[0] && cat[0]) snprintf(meta, sizeof meta, "%s  /  %s", src, cat);
    else                  snprintf(meta, sizeof meta, "%s%s", src, cat);

    int top_base = y0 + (rh >= 64 ? 26 : 21);
    int bot_base = y1 - (rh >= 64 ? 14 : 9);

    int age_w = age[0] ? fb_text_w(&fb_archivo_19, age, 0) : 0;
    if (age[0]) k_txr(&fb_archivo_19, age, 806, top_base, 0, K_GRY);

    int meta_max = 806 - 28 - (age_w ? age_w + 14 : 0);
    if (meta[0] && meta_max > 20) {
        trunc_ell(&fb_archivo_19, meta, meta_max, line, sizeof line);
        k_txt(&fb_archivo_19, line, 28, top_base, 0, K_GRY);
    }

    trunc_ell(&fb_archivo_24, hl, FB_W - 42, line, sizeof line);
    k_txt(&fb_archivo_24, line, 28, bot_base, 0, K_WHT);
    k_noclip();
}

static void efield(void) {
    static const lv_font_t *const EF[] = { &fb_anton_116, &fb_anton_84, &fb_anton_64 };
    char b[28];
    k_fill(0, 0, prog, 252, 0x1626A8);
    k_fill(prog, 0, FB_W - prog, 252, K_BLU);
    k_txt(&fb_archivo_19, "MARKET NEWS", 14, 26, 0, K_WHT);
    snprintf(b, sizeof b, "NEWS %d/%d", em.page, em.pages);
    k_txr(&fb_archivo_19, b, 806, 26, 0, K_WHT);

    const lv_font_t *f1 = k_fit(e1, -1, FB_W - 24, EF, 3);
    const lv_font_t *f2 = k_fit(e2, -1, FB_W - 24, EF, 3);
    k_txt(f1, e1, 12, 138, -1, K_WHT);
    k_txt(f2, e2, 12, 247, -1, K_WHT);
}

void fb_news(const fb_meta_t *m, const fb_news_item_t *items, int n) {
    if (!items || n <= 0) {
        fb_news_empty(m, "NO NEWS", "AVAILABLE", "WAITING FOR MARKET HEADLINES", false);
        return;
    }
    lead = items[0];
    prog = 0;
    empty_scr = false;
    loading = false;

    k_noclip();
    k_fill(0, 0, FB_W, FB_H, K_BLK);
    k_clip(0, 0, FB_W, 108);
    lead_block();
    k_noclip();

    int nrow = LV_MIN(n - 1, 3);
    if (nrow <= 0) {
        k_txc(&fb_archivo_24, "NO ADDITIONAL HEADLINES", FB_W / 2, 198, 0, K_GRY);
    } else {
        for (int i = 0; i < nrow; i++) {
            draw_story_row(i, nrow, &items[i + 1]);
        }
    }

    k_footer(m, "NEWS");
    fb_dirty(0, 0, FB_W, FB_H);
}

void fb_news_empty(const fb_meta_t *m, const char *l1, const char *l2,
                   const char *sub, bool load) {
    char s[100], t[120];
    em = *m;
    empty_scr = true;
    loading = load;
    prog = 0;
    news_norm(e1, sizeof e1, l1);
    news_norm(e2, sizeof e2, l2);
    news_norm(s,  sizeof s,  sub ? sub : "MARKET NEWS WIRE");

    k_noclip();
    efield();
    if (!load) {
        snprintf(t, sizeof t, "%s   /   ", s);
        k_tape(&fb_archivo_24, t, 252, 27, 274, 0x0A1050, K_WHT);
    } else {
        draw_stripes(0);
    }

    k_footer(m, "NEWS");
    fb_dirty(0, 0, FB_W, FB_H);
}

void fb_news_tick(uint32_t ms, uint32_t slot_ms) {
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
        int p = LV_MIN((int)((uint64_t)ms * FB_W / slot_ms) & ~3, FB_W);
        if (p > prog) {
            int a = prog;
            prog = p;
            k_clip(a, 0, p - a, 108);
            lead_block();
            k_noclip();
            fb_dirty(a, 0, p - a, 108);
        }
    }
    k_footer_tick(ms);
}
