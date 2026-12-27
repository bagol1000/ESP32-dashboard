#include <Arduino.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "ui_std.h"
#include "ui_common.h"

// ---------------------------------------------------------------- top-layer chrome

static lv_obj_t* s_black_mask = NULL;
static lv_obj_t* s_std_prog   = NULL;
static uint16_t  s_fullbleed_mask = 0;

static void strip_obj(lv_obj_t* o) {
    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
}

void std_chrome_init() {
    lv_obj_t* top = lv_layer_top();

    // Bottom 5 px rotation progress bar at y = 306..310 (white on dark, slate on light)
    s_std_prog = lv_obj_create(top);
    strip_obj(s_std_prog);
    lv_obj_set_pos(s_std_prog, 0, STD_PROG_Y);
    lv_obj_set_size(s_std_prog, 0, STD_PROG_H);
    lv_obj_set_style_bg_color(s_std_prog, lv_color_hex(COL_WHITE), 0);
    lv_obj_set_style_bg_opa(s_std_prog, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_std_prog, LV_OBJ_FLAG_HIDDEN);

    // Permanent 820 x 9 pure black strip covering y = 311..319 (px 0..8 on ST7701)
    s_black_mask = lv_obj_create(top);
    strip_obj(s_black_mask);
    lv_obj_set_pos(s_black_mask, 0, STD_SAFE_H);
    lv_obj_set_size(s_black_mask, STD_SCREEN_W, SCREEN_HEIGHT - STD_SAFE_H);
    lv_obj_set_style_bg_color(s_black_mask, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_black_mask, LV_OPA_COVER, 0);
}

void std_chrome_set_progress(uint8_t pct) {
    if (!s_std_prog) return;
    if (pct > 100) pct = 100;
    const lv_coord_t w = (lv_coord_t)((uint32_t)STD_SCREEN_W * pct / 100U);
    if (lv_obj_get_width(s_std_prog) != w) lv_obj_set_width(s_std_prog, w);
}

void std_chrome_set_prog_visible(bool visible) {
    if (!s_std_prog) return;
    if (visible) {
        lv_obj_clear_flag(s_std_prog, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_std_prog);
        if (s_black_mask) lv_obj_move_foreground(s_black_mask);
    } else {
        lv_obj_add_flag(s_std_prog, LV_OBJ_FLAG_HIDDEN);
    }
}

void std_screen_mark_fullbleed(ScreenIndex idx, bool fullbleed) {
    if (idx >= SCR_COUNT) return;
    const uint16_t bit = (uint16_t)(1U << (int)idx);
    if (fullbleed) s_fullbleed_mask |= bit;
    else           s_fullbleed_mask &= (uint16_t)~bit;
}

bool std_screen_is_fullbleed(ScreenIndex idx) {
    if (idx >= SCR_COUNT) return false;
    return (s_fullbleed_mask & (uint16_t)(1U << (int)idx)) != 0;
}

// ---------------------------------------------------------------- color math

uint32_t std_mix_rgb(uint32_t fg, uint32_t bg, uint8_t fg_pct) {
    if (fg_pct >= 100) return fg & 0xFFFFFFU;
    if (fg_pct == 0)   return bg & 0xFFFFFFU;
    const uint32_t inv = 100U - fg_pct;
    const uint32_t r = (((fg >> 16) & 0xFFU) * fg_pct + ((bg >> 16) & 0xFFU) * inv + 50U) / 100U;
    const uint32_t g = (((fg >>  8) & 0xFFU) * fg_pct + ((bg >>  8) & 0xFFU) * inv + 50U) / 100U;
    const uint32_t b = (( fg        & 0xFFU) * fg_pct + ( bg        & 0xFFU) * inv + 50U) / 100U;
    return (r << 16) | (g << 8) | b;
}

static float srgb_to_lin(float c) {
    return (c <= 0.04045f) ? (c / 12.92f) : powf((c + 0.055f) / 1.055f, 2.4f);
}

static float lin_to_srgb(float c) {
    if (c <= 0.0f) return 0.0f;
    if (c >= 1.0f) return 1.0f;
    return (c <= 0.0031308f) ? (12.92f * c) : (1.055f * powf(c, 1.0f / 2.4f) - 0.055f);
}

static void rgb_to_oklab(uint32_t hex, float& L, float& a, float& b) {
    const float r = srgb_to_lin(((hex >> 16) & 0xFFU) / 255.0f);
    const float g = srgb_to_lin(((hex >>  8) & 0xFFU) / 255.0f);
    const float bl = srgb_to_lin((hex & 0xFFU) / 255.0f);
    const float l = cbrtf(0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * bl);
    const float m = cbrtf(0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * bl);
    const float s = cbrtf(0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * bl);
    L = 0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s;
    a = 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s;
    b = 0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s;
}

uint32_t std_oklab_mix(uint32_t c0, uint32_t c1, float t) {
    if (t <= 0.0f) return c0 & 0xFFFFFFU;
    if (t >= 1.0f) return c1 & 0xFFFFFFU;
    float L0, a0, b0, L1, a1, b1;
    rgb_to_oklab(c0, L0, a0, b0);
    rgb_to_oklab(c1, L1, a1, b1);
    const float L = L0 + (L1 - L0) * t;
    const float a = a0 + (a1 - a0) * t;
    const float b = b0 + (b1 - b0) * t;
    const float l_ = L + 0.3963377774f * a + 0.2158037573f * b;
    const float m_ = L - 0.1055613458f * a - 0.0638541728f * b;
    const float s_ = L - 0.0894841775f * a - 1.2914855480f * b;
    const float l = l_ * l_ * l_;
    const float m = m_ * m_ * m_;
    const float s = s_ * s_ * s_;
    const float r  = +4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s;
    const float g  = -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s;
    const float bl = -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s;
    const uint32_t R = (uint32_t)lroundf(lin_to_srgb(r)  * 255.0f);
    const uint32_t G = (uint32_t)lroundf(lin_to_srgb(g)  * 255.0f);
    const uint32_t B = (uint32_t)lroundf(lin_to_srgb(bl) * 255.0f);
    return ((R & 0xFFU) << 16) | ((G & 0xFFU) << 8) | (B & 0xFFU);
}

uint32_t std_ink_for_bg(uint32_t bg) {
    const uint32_t r = (bg >> 16) & 0xFFU;
    const uint32_t g = (bg >>  8) & 0xFFU;
    const uint32_t b =  bg        & 0xFFU;
    const uint32_t lum = (r * 299U + g * 587U + b * 114U) / 1000U;
    return (lum >= 145U) ? 0x0B0D10U : 0xF3F6F8U;
}

uint32_t std_change_color(float pct) {
    if (pct > 0.0f) return COL_UP;
    if (pct < 0.0f) return COL_DOWN;
    return COL_MUTE;
}

// ---------------------------------------------------------------- Polish formatters

void std_fmt_int(char* buf, int sz, long v) {
    if (!buf || sz <= 0) return;
    const bool neg = v < 0;
    const unsigned long u = neg ? (unsigned long)(-v) : (unsigned long)v;
    const char* sign = neg ? STD_MINUS : "";
    if (u >= 1000000UL) {
        snprintf(buf, sz, "%s%lu %03lu %03lu", sign,
                 u / 1000000UL, (u / 1000UL) % 1000UL, u % 1000UL);
    } else if (u >= 1000UL) {
        snprintf(buf, sz, "%s%lu %03lu", sign, u / 1000UL, u % 1000UL);
    } else {
        snprintf(buf, sz, "%s%lu", sign, u);
    }
}

void std_fmt_price(char* buf, int sz, float price, int force_dec) {
    if (!buf || sz <= 0) return;
    if (!(price > 0.0f) || !isfinite(price)) {
        snprintf(buf, sz, STD_EMDASH);
        return;
    }
    int dec = force_dec;
    if (dec < 0) {
        if (price >= 1000.0f)      dec = 0;
        else if (price >= 1.0f)    dec = 2;
        else                       dec = 4;
    }
    if (dec == 0) {
        std_fmt_int(buf, sz, lroundf(price));
        return;
    }
    const double mult = (dec == 1) ? 10.0 : (dec == 2) ? 100.0 : (dec == 3) ? 1000.0 : 10000.0;
    const long long scaled = llround((double)price * mult);
    const long whole = (long)(scaled / (long long)mult);
    const long frac  = (long)(scaled % (long long)mult);
    char w[24];
    std_fmt_int(w, sizeof(w), whole);
    if (dec == 1)      snprintf(buf, sz, "%s,%01ld", w, frac);
    else if (dec == 2) snprintf(buf, sz, "%s,%02ld", w, frac);
    else if (dec == 3) snprintf(buf, sz, "%s,%03ld", w, frac);
    else               snprintf(buf, sz, "%s,%04ld", w, frac);
}

void std_fmt_pct(char* buf, int sz, float pct, int dec) {
    if (!buf || sz <= 0) return;
    if (!isfinite(pct)) {
        snprintf(buf, sz, STD_EMDASH);
        return;
    }
    const bool neg = pct < -0.0005f;
    const double a = fabs((double)pct);
    const char* sign = neg ? STD_MINUS : "+";
    if (dec == 1) {
        const long scaled = lround(a * 10.0);
        snprintf(buf, sz, "%s%ld,%01ld%%", sign, scaled / 10L, scaled % 10L);
    } else {
        const long scaled = lround(a * 100.0);
        snprintf(buf, sz, "%s%ld,%02ld%%", sign, scaled / 100L, scaled % 100L);
    }
}

void std_fmt_usd(char* buf, int sz, float v, bool signed_val, int dec) {
    if (!buf || sz <= 0) return;
    if (!isfinite(v)) {
        snprintf(buf, sz, STD_EMDASH);
        return;
    }
    const bool neg = v < -0.0005f;
    const double a = fabs((double)v);
    const char* sign = neg ? STD_MINUS : (signed_val ? "+" : "");
    if (dec == 0) {
        char w[24];
        std_fmt_int(w, sizeof(w), lround(a));
        snprintf(buf, sz, "%s$%s", sign, w);
    } else {
        const long long scaled = llround(a * 100.0);
        char w[24];
        std_fmt_int(w, sizeof(w), (long)(scaled / 100LL));
        snprintf(buf, sz, "%s$%s,%02ld", sign, w, (long)(scaled % 100LL));
    }
}

void std_fmt_date_pl(char* buf, int sz, const struct tm& t) {
    static const char* const DAYS[7] = {
        "niedziela", "poniedzia\xC5\x82" "ek", "wtorek", "\xC5\x9Broda",
        "czwartek", "pi\xC4\x85tek", "sobota"
    };
    static const char* const MONTHS[12] = {
        "stycznia", "lutego", "marca", "kwietnia", "maja", "czerwca",
        "lipca", "sierpnia", "wrze\xC5\x9Bnia", "pa\xC5\xBA" "dziernika", "listopada", "grudnia"
    };
    const int d = (t.tm_wday >= 0 && t.tm_wday < 7) ? t.tm_wday : 0;
    const int m = (t.tm_mon >= 0 && t.tm_mon < 12) ? t.tm_mon : 0;
    snprintf(buf, sz, "%s, %d %s", DAYS[d], t.tm_mday, MONTHS[m]);
}

void std_fmt_time(char* buf, int sz, int hour, int min, bool fmt_12h) {
    if (!buf || sz <= 0) return;
    if (hour < 0) hour = 0;
    if (hour > 23) hour %= 24;
    if (min < 0) min = 0;
    if (min > 59) min %= 60;
    if (fmt_12h) {
        const bool pm = (hour >= 12);
        int h12 = hour % 12;
        if (h12 == 0) h12 = 12;
        snprintf(buf, sz, "%d:%02d %s", h12, min, pm ? "PM" : "AM");
    } else {
        snprintf(buf, sz, "%02d:%02d", hour, min);
    }
}

void std_fmt_age_pl(char* buf, int sz, int age_sec) {
    if (age_sec < 60)         snprintf(buf, sz, "teraz");
    else if (age_sec < 3600)  snprintf(buf, sz, "%d min", age_sec / 60);
    else if (age_sec < 86400) snprintf(buf, sz, "%d h", age_sec / 3600);
    else                      snprintf(buf, sz, "%d d", age_sec / 86400);
}

// ---------------------------------------------------------------- UI primitives

lv_obj_t* std_screen_create(lv_obj_t** out_screen, uint32_t bg_hex) {
    const uint32_t bg = (bg_hex == 0xFFFFFFFFU) ? COL_BG : bg_hex;
    lv_obj_t* scr = lv_obj_create(NULL);
    strip_obj(scr);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    if (out_screen) *out_screen = scr;

    lv_obj_t* safe = std_box(scr, 0, 0, STD_SCREEN_W, STD_SAFE_H, bg, 0);
    return safe;
}

lv_obj_t* std_box(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_coord_t h,
                  uint32_t bg_hex, lv_coord_t radius) {
    lv_obj_t* o = lv_obj_create(parent);
    strip_obj(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg_hex), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    if (radius > 0) lv_obj_set_style_radius(o, radius, 0);
    return o;
}

lv_obj_t* std_hline(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, uint32_t color) {
    return std_box(parent, x, y, w, HAIRLINE_H, color, 0);
}

lv_obj_t* std_vline(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t h, uint32_t color) {
    return std_box(parent, x, y, HAIRLINE_H, h, color, 0);
}

lv_obj_t* std_label(lv_obj_t* parent, const char* text, uint32_t color, const lv_font_t* font) {
    lv_obj_t* l = lv_label_create(parent);
    lv_obj_set_style_pad_all(l, 0, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(l, font ? font : STD_FONT_28, 0);
    lv_label_set_text(l, text ? text : "");
    return l;
}

StdTile std_tile_create(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_coord_t h,
                        bool card_mode) {
    StdTile tile = {NULL, NULL, card_mode};
    if (card_mode) {
        // Rounded card (radius 14) with 7 px top accent bar. Inset bar horizontally by 8 px
        // with radius 3 to avoid costly per-pixel clip_corner masks during slide animations.
        tile.root = std_box(parent, x, y, w, h, COL_CARD_BG, 14);
        tile.accent_bar = std_box(tile.root, 0, 0, w, 7, COL_LINE, 0);
        lv_obj_set_style_clip_corner(tile.root, true, 0);
    } else {
        tile.root = std_box(parent, x, y, w, h, COL_BG, 0);
        tile.accent_bar = NULL;
    }
    return tile;
}

void std_tile_set_accent(StdTile& tile, uint32_t color) {
    if (tile.accent_bar) ui_set_bg_color_safe(tile.accent_bar, color);
}

StdRow std_row_create(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_coord_t h,
                      bool bottom_divider) {
    StdRow row = {NULL, NULL};
    row.root = lv_obj_create(parent);
    strip_obj(row.root);
    lv_obj_set_pos(row.root, x, y);
    lv_obj_set_size(row.root, w, h);
    lv_obj_set_style_bg_opa(row.root, LV_OPA_TRANSP, 0);
    if (bottom_divider && h >= HAIRLINE_H) {
        row.div = std_hline(row.root, 0, h - HAIRLINE_H, w, COL_LINE);
    }
    return row;
}

StdEmptyState std_empty_create(lv_obj_t* parent, lv_coord_t w, lv_coord_t h,
                               const char* title, const char* sub) {
    StdEmptyState st = {NULL, NULL, NULL};
    st.root = lv_obj_create(parent);
    strip_obj(st.root);
    lv_obj_set_pos(st.root, 0, 0);
    lv_obj_set_size(st.root, w, h);
    lv_obj_set_style_bg_color(st.root, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_bg_opa(st.root, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(st.root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(st.root, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(st.root, 10, 0);

    st.title = std_label(st.root, title ? title : "", COL_MUTE, STD_FONT_36B);
    lv_obj_set_style_text_align(st.title, LV_TEXT_ALIGN_CENTER, 0);
    st.sub = std_label(st.root, sub ? sub : "", COL_MUTE, STD_FONT_24);
    lv_obj_set_style_text_align(st.sub, LV_TEXT_ALIGN_CENTER, 0);
    if (!sub || !sub[0]) lv_obj_add_flag(st.sub, LV_OBJ_FLAG_HIDDEN);
    return st;
}

void std_empty_set(StdEmptyState& st, const char* title, const char* sub, uint32_t title_col) {
    if (st.title && title) {
        ui_label_set_text_safe(st.title, title);
        ui_set_color_safe(st.title, (title_col == 0xFFFFFFFFU) ? COL_MUTE : title_col);
    }
    if (st.sub) {
        if (sub && sub[0]) {
            ui_label_set_text_safe(st.sub, sub);
            lv_obj_clear_flag(st.sub, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(st.sub, LV_OBJ_FLAG_HIDDEN);
        }
    }
}
