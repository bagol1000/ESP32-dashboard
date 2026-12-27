#include "fb_kit.h"
#include <string.h>
#include <stdio.h>
#include <math.h>
#define NEON_UP_INIT { \
    0x00B565, 0x00C972, 0x3BF29B, 0x007A45, 0x3BF29B, 0x04140B, 0x12E07E, \
    0x0B3D27, 0x0F5A38, 0x00C972, 0x0B4A2E, \
    0x007A45, 0x00462A, 0x010A05, \
    { 0x0B3D27, 0x007A45, 0x00B565, 0x3BF29B }, \
    { 0xFFFFFF, 0xFFFFFF, 0x04140B, 0x04140B } \
}
#define NEON_DN_INIT { \
    0xD8200F, 0xB3180A, 0x8A1006, 0x8A1006, 0x4A0703, 0xFFFFFF, 0xFF5A45, \
    0x4A0E08, 0x6E140B, 0xF2321F, 0x5E130A, \
    0xD8200F, 0x7D0F05, 0x0A0201, \
    { 0x4A0E08, 0x8A1006, 0xC01B0C, 0xEE2A16 }, \
    { 0xFFFFFF, 0xFFFFFF, 0xFFFFFF, 0xFFFFFF } \
}
#define DEFAULT_ACC_INIT { 0xFFCF0D, 0x1A1400, 0xD9A900, 0x4A3C00, 0xFF7A1A }

static const k_pal_t NEON_UP     = NEON_UP_INIT;
static const k_pal_t NEON_DN     = NEON_DN_INIT;
static const k_acc_t DEFAULT_ACC = DEFAULT_ACC_INIT;

k_pal_t K_UP  = NEON_UP_INIT;
k_pal_t K_DN  = NEON_DN_INIT;
k_acc_t K_ACC = DEFAULT_ACC_INIT;

static uint32_t k_mix(uint32_t a, uint32_t b, int t256) {
    int ar = (int)((a >> 16) & 0xFF), ag = (int)((a >> 8) & 0xFF), ab = (int)(a & 0xFF);
    int br = (int)((b >> 16) & 0xFF), bg = (int)((b >> 8) & 0xFF), bb = (int)(b & 0xFF);
    uint32_t r = (uint32_t)(ar + ((br - ar) * t256) / 256);
    uint32_t g = (uint32_t)(ag + ((bg - ag) * t256) / 256);
    uint32_t bl = (uint32_t)(ab + ((bb - ab) * t256) / 256);
    return (r << 16) | (g << 8) | bl;
}

static int k_lum(uint32_t c) {
    int r = (int)((c >> 16) & 0xFF), g = (int)((c >> 8) & 0xFF), b = (int)(c & 0xFF);
    return (r * 299 + g * 587 + b * 114) / 1000;
}

static k_pal_t k_derive_pal(uint32_t base) {
    k_pal_t p;
    base &= 0xFFFFFFU;
    const bool bright = (k_lum(base) >= 135);
    if (bright) {
        p.field = k_mix(0x000000, base, 218);     // ~85% saturation
        p.shape = k_mix(0x000000, base, 244);     // ~95% silhouette
        p.prog  = k_mix(base, 0xFFFFFF, 76);      // lightened progress highlight
        p.cbase = k_mix(0x000000, base, 146);     // darker mini-candles
        p.cprog = p.prog;
        p.ink   = 0x080C0E;
    } else {
        p.field = k_mix(0x000000, base, 206);     // ~80% deep poster field
        p.shape = k_mix(0x000000, base, 170);     // darker silhouette
        p.prog  = k_mix(0x000000, base, 128);     // deepest progress
        p.cbase = p.prog;
        p.cprog = k_mix(0x000000, base, 82);
        p.ink   = 0xFFFFFF;
    }
    p.live   = base;
    p.shut0  = k_mix(0x000000, base, 68);
    p.shut1  = k_mix(0x000000, base, 104);
    p.candle = base;
    p.vol    = k_mix(0x000000, base, 76);
    // Big Mover Alert always renders white typography on alert_field -> keep dark enough for contrast
    p.alert_field = (k_lum(base) >= 135) ? k_mix(0x000000, base, 136) : k_mix(0x000000, base, 204);
    p.alert_dark  = k_mix(0x000000, p.alert_field, 146);
    p.alert_col   = k_mix(0x000000, base, 16);
    // 4-level heatmap ramp with automatic luminance-checked text ink
    p.hm_bg[0] = k_mix(0x000000, base, 68);
    p.hm_bg[1] = k_mix(0x000000, base, 132);
    p.hm_bg[2] = k_mix(0x000000, base, 204);
    p.hm_bg[3] = bright ? k_mix(base, 0xFFFFFF, 46) : base;
    for (int i = 0; i < 4; i++) {
        p.hm_ink[i] = (k_lum(p.hm_bg[i]) >= 138) ? 0x080C0E : 0xFFFFFF;
    }
    return p;
}

void fb_kit_set_theme(uint8_t theme, uint32_t custom_up, uint32_t custom_down, uint32_t custom_accent) {
    if (theme == 0) {           // neon: exact original poster spec palette
        K_UP  = NEON_UP;
        K_DN  = NEON_DN;
        K_ACC = DEFAULT_ACC;
        return;
    }
    if (theme == 1) {           // classic (TradingView teal / coral red)
        K_UP  = k_derive_pal(0x26A69A);
        K_DN  = k_derive_pal(0xEF5350);
        K_ACC = DEFAULT_ACC;
        return;
    }
    if (theme == 2) {           // colorblind (Okabe-Ito blue / orange)
        K_UP  = k_derive_pal(0x3D9BFF);
        K_DN  = k_derive_pal(0xFF9F1C);
        K_ACC = DEFAULT_ACC;
        return;
    }
    // custom: derive UP, DOWN, and ACCENT from user's chosen hex colors
    K_UP = k_derive_pal(custom_up);
    K_DN = k_derive_pal(custom_down);
    uint32_t acc = custom_accent & 0xFFFFFFU;
    K_ACC.field   = acc;
    K_ACC.ink     = (k_lum(acc) >= 135) ? 0x101214 : 0xFFFFFF;
    K_ACC.dim     = k_mix(0x000000, acc, 206);
    K_ACC.dark    = k_mix(0x000000, acc, 78);
    K_ACC.fg_warn = k_mix(K_DN.candle, acc, 128);
}
fb_t k_strip;
static lv_area_t C = { 0, 0, FB_W - 1, FB_H - 1 };
void fb_plakat_end(void) { fb_free(&k_strip); }

void k_clip(int x, int y, int w, int h) {
    C.x1 = LV_MAX(x, 0); C.y1 = LV_MAX(y, 0); C.x2 = LV_MIN(x + w, FB_W) - 1; C.y2 = LV_MIN(y + h, FB_H) - 1;
}
void k_noclip(void) { k_clip(0, 0, FB_W, FB_H); }
void k_fill(int x, int y, int w, int h, uint32_t c) {
    int x2 = LV_MIN(x + w - 1, C.x2), y2 = LV_MIN(y + h - 1, C.y2); x = LV_MAX(x, C.x1); y = LV_MAX(y, C.y1);
    if (x <= x2 && y <= y2) fb_fill(&fb, x, y, x2 - x + 1, y2 - y + 1, FB_HEX(c));
}
int k_txt(const lv_font_t *f, const char *s, int x, int base, int ls, uint32_t c) { return fb_text(&fb, f, s, x, base, ls, FB_HEX(c), &C, 0, 256); }
void k_txr(const lv_font_t *f, const char *s, int xr, int base, int ls, uint32_t c) { k_txt(f, s, xr - fb_text_w(f, s, ls), base, ls, c); }
void k_txc(const lv_font_t *f, const char *s, int xc, int base, int ls, uint32_t c) { k_txt(f, s, xc - fb_text_w(f, s, ls) / 2, base, ls, c); }
int k_cap(const lv_font_t *f) { lv_font_glyph_dsc_t g; return lv_font_get_glyph_dsc(f, &g, '1', 0) ? g.box_h + g.ofs_y : f->line_height; }
const lv_font_t *k_fit(const char *s, int ls, int max, const lv_font_t *const *f, int n) {
    for (int i = 0; i < n - 1; i++) if (fb_text_w(f[i], s, ls) <= max) return f[i];
    return f[n - 1];
}
const char *k_num(char *o, size_t cap, const char *s) {
    size_t k = 0; for (; *s && k + 4 < cap; s++) { if (*s == '-') { memcpy(o + k, "\xE2\x88\x92", 3); k += 3; } else o[k++] = *s; }
    o[k] = 0; return o;
}
void k_tri(int cx, int y, int hw, int h, bool down, uint32_t c) {
    for (int r = 0; r < h; r++) { int w = (down ? h - r : r + 1) * hw / h; k_fill(cx - w, y + r, 2 * w, 1, c); }
}
void k_impact(int x, int base, int n, uint32_t on, uint32_t off) { for (int k = 0; k < 3; k++) k_fill(x + k * 8, base - 6 - k * 5, 6, 6 + k * 5, k < n ? on : off); }

static uint32_t f_col; static int f_x, f_q;
const char *k_status(fb_status_t s, uint32_t *c) {
    static const char *const T[] = { "LIVE", "PRE-MARKET", "AFTER-HOURS", "MARKET CLOSED", "DELAYED", "ONLINE", "OFFLINE" };
    if (c) {
        switch (s) {
            case FBS_LIVE:
            case FBS_ONLINE:  *c = K_UP.live;   break;
            case FBS_OFFLINE: *c = K_DN.live;   break;
            case FBS_CLOSED:  *c = 0x8A948E;    break;
            default:          *c = K_ACC.field; break;
        }
    }
    return T[s];
}
void k_dot(int x, int y, uint32_t ms, uint32_t c, uint32_t bg) {
    int q = (int)lroundf((4.6f + sinf(ms * .004f) * 1.4f) * 4);
    if (q == f_q) return;
    f_q = q; fb_fill(&fb, x - 7, y - 7, 15, 15, FB_HEX(bg)); fb_disc(&fb, x, y, q / 4.f, FB_HEX(c)); fb_dirty(x - 7, y - 7, 15, 15);
}
void k_footer(const fb_meta_t *m, const char *title) {
    const char *s = k_status(m->status, &f_col); char b[32];
    k_fill(0, K_BOT, FB_W, FB_H - K_BOT, K_BLK);
    k_txt(&fb_archivo_19, m->clock, 14, 302, 0, K_WHT);
    k_txr(&fb_archivo_19, s, 806, 302, 0, f_col); f_x = 806 - fb_text_w(&fb_archivo_19, s, 0) - 15; f_q = -1;
    if (!title) return;
    k_txt(&fb_archivo_19, m->date, 72, 302, 0, K_GRY);
    snprintf(b, sizeof b, "%s %d/%d", title, m->page, m->pages); k_txc(&fb_archivo_19, b, 410, 302, 0, K_GRY);
}
void k_footer_tick(uint32_t ms) { k_dot(f_x, 295, ms, f_col, K_BLK); }

static int t_y, t_h; static uint32_t t_o;
void k_tape(const lv_font_t *f, const char *s, int y, int h, int base, uint32_t fg, uint32_t bg) {
    int w = LV_MAX(fb_text_w(f, s, 0), 1);
    fb_free(&k_strip); k_strip = fb_new(w, h); t_y = y; t_h = h; t_o = 0xFFFFFFFF;
    fb_fill(&k_strip, 0, 0, w, h, FB_HEX(bg)); fb_text(&k_strip, f, s, 0, base - y, 0, FB_HEX(fg), NULL, 0, 256);
}
void k_tape_tick(uint32_t ms, int px_s) {
    uint32_t o0 = (uint32_t)((uint64_t)ms * px_s / 1000) % (uint32_t)k_strip.w;
    if (o0 == t_o) return;
    t_o = o0;
    for (int y = 0; y < t_h; y++) { lv_color_t *d = fb.px + (t_y + y) * FB_W, *s = k_strip.px + y * k_strip.w;
        for (int x = 0, o = (int)o0; x < FB_W; ) { int n = LV_MIN(FB_W - x, k_strip.w - o); memcpy(d + x, s + o, (size_t)n * sizeof(lv_color_t)); x += n; o = 0; } }
    fb_dirty(0, t_y, FB_W, t_h);
}
