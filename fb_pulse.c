// 9. GLOBAL PULSE: 3x2 Swiss Poster mosaic (indices, FX, commodities, bonds)
#include "fb_kit.h"
#include <string.h>

static fb_pulse_item_t pit[6];
static int pn, pprog;
static bool pcards;

typedef struct { int x, y, w, h; } pbox_t;
static pbox_t pbox(int i) {
    pbox_t b;
    int c = i % 3, r = i / 3, g = pcards ? 8 : 0;
    if (g) {
        int W = FB_W - g;
        b.x = g + c * W / 3;
        b.w = W / 3 - g;
        b.h = (K_BOT - g * 2) / 2;
        b.y = g + r * (b.h + g);
    } else {
        b.x = c * FB_W / 3;
        b.w = (c + 1) * FB_W / 3 - b.x;
        b.y = r * K_BOT / 2;
        b.h = (r + 1) * K_BOT / 2 - b.y;
    }
    return b;
}

static void ptile(int i) {
    const fb_pulse_item_t *t = &pit[i];
    pbox_t b = pbox(i);
    const k_pal_t *p = t->up ? &K_UP : &K_DN;
    uint32_t fld = t->ok ? p->field : 0x161B18;
    uint32_t prg = t->ok ? p->prog  : 0x222925;
    uint32_t ink = t->ok ? p->ink   : K_WHT;
    uint32_t sub = t->ok ? p->ink   : K_GRY;

    int split = LV_CLAMP(b.x, pprog, b.x + b.w);
    if (split > b.x)       k_fill(b.x, b.y, split - b.x, b.h, prg);
    if (split < b.x + b.w) k_fill(split, b.y, b.x + b.w - split, b.h, fld);

    int pad = 12, X = b.x + pad, R = b.x + b.w - pad;
    k_txt(&fb_archivo_19, t->cat, X, b.y + 24, 0, sub);

    static const lv_font_t *const NF[] = { &fb_anton_30, &fb_anton_24 };
    static const lv_font_t *const VF[] = { &fb_anton_38, &fb_anton_30, &fb_archivo_24 };
    static const lv_font_t *const PF[] = { &fb_anton_46, &fb_anton_38, &fb_anton_30 };

    const lv_font_t *nf = k_fit(t->name, 0, R - X - 72, NF, 2);
    k_txr(nf, t->name, R, b.y + 30, 0, ink);

    if (t->ok) {
        char pc[16];
        k_num(pc, sizeof pc, t->pct);
        const lv_font_t *vf = k_fit(t->val, 0, b.w - 2 * pad, VF, 3);
        k_txt(vf, t->val, X, b.y + 82, 0, ink);

        const lv_font_t *pf = k_fit(pc, -1, b.w - 2 * pad, PF, 3);
        k_txt(pf, pc, X, b.y + b.h - 10, -1, ink);
    } else {
        k_txt(&fb_anton_38, "--", X, b.y + 86, 0, K_GRY);
        k_txt(&fb_archivo_19, "LOADING", X, b.y + b.h - 14, 0, K_GRY);
    }

    if (!pcards) {
        // Hairline separators between adjacent full-bleed blocks
        if (i % 3 != 2) k_fill(b.x + b.w - 1, b.y, 1, b.h, K_BLK);
        if (i < 3)      k_fill(b.x, b.y + b.h - 2, b.w, 2, K_BLK);
    }
}

void fb_pulse(const fb_meta_t *m, const fb_pulse_item_t *items, int n, bool cards) {
    pn = LV_MIN(n, 6);
    pcards = cards;
    pprog = 0;
    memcpy(pit, items, sizeof(fb_pulse_item_t) * (size_t)pn);
    k_noclip();
    k_fill(0, 0, FB_W, FB_H, K_BLK);
    for (int i = 0; i < pn; i++) ptile(i);
    k_footer(m, "GLOBAL PULSE");
    fb_dirty(0, 0, FB_W, FB_H);
}

void fb_pulse_tick(uint32_t ms, uint32_t slot) {
    int p = LV_MIN((int)((uint64_t)ms * FB_W / slot) & ~3, FB_W);
    if (p > pprog) {
        int a = pprog;
        pprog = p;
        for (int i = 0; i < pn; i++) {
            pbox_t b = pbox(i);
            int x1 = LV_MAX(a, b.x), x2 = LV_MIN(p, b.x + b.w);
            if (x1 < x2) {
                k_clip(x1, b.y, x2 - x1, b.h);
                ptile(i);
                k_noclip();
                fb_dirty(x1, b.y, x2 - x1, b.h);
            }
        }
    }
    k_footer_tick(ms);
}
