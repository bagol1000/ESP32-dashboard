#include <Arduino.h>
#include <time.h>
#include <cmath>
#include <cstring>
#include "ui_common.h"
#include "ui_std.h"
#include "ui_poster.h"
#include "app_config.h"

lv_obj_t* g_screens[SCR_COUNT] = {NULL};
ScreenIndex g_current_scr = SCR_WATCHLIST;
AppSettings g_ui_cfg;
uint16_t g_ui_skip_mask = 0;

static lv_obj_t* s_hdr_root     = NULL;
static lv_obj_t* s_dots_root    = NULL;
static lv_obj_t* s_hdr_clock    = NULL;
static lv_obj_t* s_hdr_date     = NULL;
static UiPill    s_hdr_badge    = {NULL, NULL};
static lv_obj_t* s_hdr_title    = NULL;
static lv_obj_t* s_hdr_live_box = NULL;
static lv_obj_t* s_hdr_dot      = NULL;
static lv_obj_t* s_hdr_status   = NULL;
static lv_obj_t* s_hdr_prog     = NULL;
static lv_obj_t* s_dots[SCR_COUNT] = {NULL};

static char     s_titles[SCR_COUNT][40];
static char     s_badges[SCR_COUNT][24];
static uint32_t s_badge_col[SCR_COUNT];

static bool          s_anim_busy  = false;
static unsigned long s_anim_start = 0;
static unsigned long s_anim_guard = 0;     // ms during which another navigation is ignored
static const uint32_t SLIDE_MS = 320;

// header status ("LIVE" etc.)
static uint32_t s_status_col   = 0;
static bool     s_status_pulse = false;
static bool     s_pulse_phase  = false;

// ---------------------------------------------------------------- building blocks

static void strip_style(lv_obj_t* o) {
    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
}

lv_obj_t* ui_panel(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_coord_t h) {
    lv_obj_t* o = lv_obj_create(parent);
    strip_style(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    return o;
}

lv_obj_t* ui_screen_create(lv_obj_t** out_screen) {
    lv_obj_t* scr = lv_obj_create(NULL);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(scr, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(scr, 0, 0);
    lv_obj_set_style_pad_all(scr, 0, 0);
    if (out_screen) *out_screen = scr;
    return ui_panel(scr, 0, CONTENT_Y, CONTENT_W, CONTENT_H);
}

lv_obj_t* ui_label(lv_obj_t* parent, const char* text, uint32_t color, const lv_font_t* font) {
    lv_obj_t* l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(l, font ? font : FONT_HEADER, 0);
    lv_obj_set_style_pad_all(l, 0, 0);
    return l;
}

lv_obj_t* ui_caps_label(lv_obj_t* parent, const char* text, uint32_t color) {
    lv_obj_t* l = ui_label(parent, text, color, FONT_LABEL);
    lv_obj_set_style_text_letter_space(l, LABEL_LETTER_SPACE, 0);
    return l;
}

static lv_obj_t* filled_rect(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_coord_t h,
                             uint32_t color) {
    lv_obj_t* o = ui_panel(parent, x, y, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}

lv_obj_t* ui_hline(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, uint32_t color) {
    return filled_rect(parent, x, y, w, HAIRLINE_H, color);
}

lv_obj_t* ui_vline(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t h, uint32_t color) {
    // A 1 px vertical line is one physical panel line. The divider at x = 410 flickered while the
    // ones at 205 and 615 did not; 410 differs from them by being even and by being the first
    // line of a 10-line bounce buffer. So dividers are nudged onto an odd x that is neither the
    // first nor the last line of a buffer. (x is taken as a screen coordinate: every caller
    // passes a parent that starts at x = 0.)
    if (x % 2 == 0) x += 1;
    if (x % 10 == 9) x += 2;
    return filled_rect(parent, x, y, 1, h, color);
}

lv_obj_t* ui_dot(lv_obj_t* parent, lv_coord_t size, uint32_t color) {
    lv_obj_t* d = filled_rect(parent, 0, 0, size, size, color);
    lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
    return d;
}

UiPill ui_pill_create(lv_obj_t* parent, const char* text, uint32_t fg, uint32_t bg,
                      const lv_font_t* font, lv_coord_t pad_x, lv_coord_t pad_y) {
    UiPill pill;
    pill.box = lv_obj_create(parent);
    strip_style(pill.box);
    lv_obj_set_size(pill.box, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(pill.box, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(pill.box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(pill.box, 5, 0);
    lv_obj_set_style_pad_hor(pill.box, pad_x, 0);
    lv_obj_set_style_pad_ver(pill.box, pad_y, 0);
    pill.lbl = ui_label(pill.box, text ? text : "", fg, font ? font : FONT_LABEL);
    if (!font || font == FONT_LABEL) lv_obj_set_style_text_letter_space(pill.lbl, LABEL_LETTER_SPACE, 0);
    return pill;
}

void ui_pill_set(UiPill& pill, const char* text, uint32_t fg, uint32_t bg) {
    if (!pill.box || !pill.lbl) return;
    if (text) ui_label_set_text_safe(pill.lbl, text);
    ui_set_color_safe(pill.lbl, fg);
    ui_set_bg_color_safe(pill.box, bg);
}

UiPrice ui_price_create(lv_obj_t* parent, const lv_font_t* big, const lv_font_t* small,
                        lv_coord_t x, lv_coord_t y) {
    UiPrice p;
    p.whole = ui_label(parent, "--", COL_TEXT, big);
    lv_obj_set_pos(p.whole, x, y);
    p.cents = ui_label(parent, "", COL_DIM, small);
    ui_price_set(p, 0.0f);
    return p;
}

void ui_price_set(UiPrice& p, float price) {
    if (!p.whole || !p.cents) return;
    char w[20], c[8];
    if (!(price > 0.0f) || !isfinite(price)) {
        strcpy(w, "--");
        c[0] = '\0';
    } else if (price >= 100000.0f) {
        // 6+ integer digits (e.g. BTC >= 100k): drop cents so it never clips in narrow panels
        ui_fmt_thousands(w, sizeof(w), lroundf(price));
        c[0] = '\0';
    } else if (price < 1.0f) {
        // Sub-dollar assets (e.g. DOGE/XRP): keep 4 decimals
        int frac = (int)lroundf(price * 10000.0f);
        if (frac >= 10000) {
            strcpy(w, "1");
            strcpy(c, ".0000");
        } else {
            strcpy(w, "0");
            snprintf(c, sizeof(c), ".%04d", frac);
        }
    } else {
        long whole = (long)floorf(price);
        int cents = (int)lroundf((price - (float)whole) * 100.0f);
        if (cents >= 100) { whole += 1; cents -= 100; }
        ui_fmt_thousands(w, sizeof(w), whole);
        snprintf(c, sizeof(c), ".%02d", cents);
    }
    bool changed = ui_label_set_text_safe(p.whole, w);
    changed |= ui_label_set_text_safe(p.cents, c);
    if (changed || lv_obj_get_x(p.cents) == 0) {
        const lv_font_t* big = lv_obj_get_style_text_font(p.whole, 0);
        const lv_font_t* small = lv_obj_get_style_text_font(p.cents, 0);
        lv_coord_t dy = -(big->base_line - small->base_line);
        lv_obj_align_to(p.cents, p.whole, LV_ALIGN_OUT_RIGHT_BOTTOM, 1, dy);
    }
}

// ---------------------------------------------------------------- header + dots

static uint32_t pill_bg_for(uint32_t fg) {
    if (fg == COL_UP)     return COL_UP_BG;
    if (fg == COL_DOWN)   return COL_DOWN_BG;
    if (fg == COL_YELLOW) return COL_WARN_BG;
    if (fg == COL_ORANGE) return COL_ORANGE_BG;
    return COL_SURFACE_HI;
}

void ui_init() {
    lv_obj_t* top = lv_layer_top();

    lv_obj_t* hdr = filled_rect(top, 0, 0, SCREEN_WIDTH, HEADER_HEIGHT, COL_BG);
    s_hdr_root = hdr;
    ui_hline(hdr, 0, HEADER_HEIGHT - HAIRLINE_H, SCREEN_WIDTH, COL_DIV);

    // 2 px rotation progress bar overlaid on the header hairline (updated 1x/s)
    s_hdr_prog = filled_rect(hdr, 0, HEADER_HEIGHT - HAIRLINE_H, 0, HAIRLINE_H, COL_SYMBOL);

    s_hdr_clock = ui_label(hdr, "--:--", COL_TEXT, FONT_HEADER);
    lv_obj_align(s_hdr_clock, LV_ALIGN_LEFT_MID, 16, -1);

    s_hdr_date = ui_caps_label(hdr, "", COL_SYMBOL);
    lv_obj_align(s_hdr_date, LV_ALIGN_LEFT_MID, 78, -1);

    // right group: [badge pill] [title] [status pill]
    lv_obj_t* grp = lv_obj_create(hdr);
    strip_style(grp);
    lv_obj_set_size(grp, SCREEN_WIDTH - 245 - 16, HEADER_HEIGHT - HAIRLINE_H);
    lv_obj_add_flag(grp, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_flex_flow(grp, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(grp, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(grp, 14, 0);
    lv_obj_align(grp, LV_ALIGN_TOP_RIGHT, -14, 0);

    s_hdr_badge = ui_pill_create(grp, "", COL_LABEL, COL_SURFACE_HI, FONT_LABEL, 7, 2);
    lv_obj_add_flag(s_hdr_badge.box, LV_OBJ_FLAG_HIDDEN);

    s_hdr_title = ui_caps_label(grp, "", COL_SYMBOL);

    s_hdr_live_box = lv_obj_create(grp);
    strip_style(s_hdr_live_box);
    lv_obj_set_size(s_hdr_live_box, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_add_flag(s_hdr_live_box, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_style_bg_color(s_hdr_live_box, lv_color_hex(COL_DOWN_BG), 0);
    lv_obj_set_style_bg_opa(s_hdr_live_box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_hdr_live_box, 5, 0);
    lv_obj_set_style_pad_hor(s_hdr_live_box, 8, 0);
    lv_obj_set_style_pad_ver(s_hdr_live_box, 2, 0);
    lv_obj_set_flex_flow(s_hdr_live_box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_hdr_live_box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_hdr_live_box, 6, 0);
    s_hdr_dot = ui_dot(s_hdr_live_box, 7, COL_DOWN);
    s_hdr_status = ui_caps_label(s_hdr_live_box, "OFFLINE", COL_DOWN);
    s_status_col = COL_DOWN;

    // page bar: opaque black strip on lv_layer_top; indicators sit at y = 307..310 (px 9..12)
    // so the bottom 9 px (px 0..8, start of every 10-line bounce buffer) stay pure black.
    lv_obj_t* dc = filled_rect(top, 0, SCREEN_HEIGHT - DOTS_HEIGHT, SCREEN_WIDTH, DOTS_HEIGHT, COL_BG);
    s_dots_root = dc;
    lv_obj_set_flex_flow(dc, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(dc, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_top(dc, 1, 0);
    lv_obj_set_style_pad_column(dc, 8, 0);
    for (int i = 0; i < SCR_COUNT; i++) {
        s_dots[i] = filled_rect(dc, 0, 0, 6, 4, COL_FAINT);
        s_titles[i][0] = '\0';
        s_badges[i][0] = '\0';
        s_badge_col[i] = COL_LABEL;
    }

    std_chrome_init();
    if (DBG) Serial.println("[UI] Header+dots+std chrome init");
}

static bool s_chrome_allowed = true;

static void sync_chrome_for(ScreenIndex idx) {
    if (!s_chrome_allowed) {
        if (s_hdr_root)  lv_obj_add_flag(s_hdr_root, LV_OBJ_FLAG_HIDDEN);
        if (s_dots_root) lv_obj_add_flag(s_dots_root, LV_OBJ_FLAG_HIDDEN);
        std_chrome_set_prog_visible(false);
        return;
    }
    const bool fb = std_screen_is_fullbleed(idx);
    if (s_hdr_root) {
        if (fb) lv_obj_add_flag(s_hdr_root, LV_OBJ_FLAG_HIDDEN);
        else    lv_obj_clear_flag(s_hdr_root, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_dots_root) {
        if (fb) lv_obj_add_flag(s_dots_root, LV_OBJ_FLAG_HIDDEN);
        else    lv_obj_clear_flag(s_dots_root, LV_OBJ_FLAG_HIDDEN);
    }
    std_chrome_set_prog_visible(fb);
}

void ui_set_chrome_visible(bool visible) {
    s_chrome_allowed = visible;
    sync_chrome_for(g_current_scr);
}

static void apply_header_for(ScreenIndex idx) {
    ui_label_set_text_safe(s_hdr_title, s_titles[idx]);
    if (s_badges[idx][0]) {
        ui_pill_set(s_hdr_badge, s_badges[idx], s_badge_col[idx], pill_bg_for(s_badge_col[idx]));
        lv_obj_clear_flag(s_hdr_badge.box, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_hdr_badge.box, LV_OBJ_FLAG_HIDDEN);
    }
}

void ui_set_screen_title(ScreenIndex idx, const char* title) {
    if (idx >= SCR_COUNT || !title) return;
    strncpy(s_titles[idx], title, sizeof(s_titles[idx]) - 1);
    s_titles[idx][sizeof(s_titles[idx]) - 1] = '\0';
    if (idx == g_current_scr && s_hdr_title) apply_header_for(idx);
}

void ui_set_screen_badge(ScreenIndex idx, const char* text, uint32_t color) {
    if (idx >= SCR_COUNT) return;
    strncpy(s_badges[idx], text ? text : "", sizeof(s_badges[idx]) - 1);
    s_badges[idx][sizeof(s_badges[idx]) - 1] = '\0';
    s_badge_col[idx] = color;
    if (idx == g_current_scr && s_hdr_badge.box) apply_header_for(idx);
}

void ui_header_set_progress(uint8_t pct) {
    std_chrome_set_progress(pct);
    if (!s_hdr_prog) return;
    if (pct > 100) pct = 100;
    const lv_coord_t w = (lv_coord_t)((uint32_t)SCREEN_WIDTH * pct / 100U);
    if (lv_obj_get_width(s_hdr_prog) != w) lv_obj_set_width(s_hdr_prog, w);
}

void ui_header_set_status(const char* text, uint32_t color, bool pulse) {
    if (!s_hdr_status || !text) return;
    ui_label_set_text_safe(s_hdr_status, text);
    ui_set_color_safe(s_hdr_status, color);
    ui_set_bg_color_safe(s_hdr_live_box, pill_bg_for(color));
    if (!pulse || !s_status_pulse || s_status_col != color) {
        ui_set_bg_color_safe(s_hdr_dot, color);
        s_pulse_phase = true;
    }
    s_status_col = color;
    s_status_pulse = pulse;
}

// Call about once per second: a pulsing dot alternates between full and dimmed colour.
void ui_header_status_tick() {
    if (!s_hdr_dot || !s_status_pulse) return;
    s_pulse_phase = !s_pulse_phase;
    if (s_pulse_phase) {
        ui_set_bg_color_safe(s_hdr_dot, s_status_col);
    } else {
        lv_color_t dim = lv_color_mix(lv_color_hex(s_status_col), lv_color_hex(pill_bg_for(s_status_col)), LV_OPA_30);
        if (lv_obj_get_style_bg_color(s_hdr_dot, 0).full != dim.full)
            lv_obj_set_style_bg_color(s_hdr_dot, dim, 0);
    }
}

void ui_header_update_clock() {
    if (!s_hdr_clock) return;
    time_t now = time(NULL);
    if (now < 1700000000) return;   // no NTP time yet
    struct tm t;
    localtime_r(&now, &t);
    char buf[24];
    snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
    ui_label_set_text_safe(s_hdr_clock, buf);
    strftime(buf, sizeof(buf), "\xC2\xB7  %a %d %b", &t);
    for (char* c = buf; *c; c++) if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 32);
    ui_label_set_text_safe(s_hdr_date, buf);
}

void ui_register_screen(ScreenIndex idx, lv_obj_t* scr) {
    if (idx < SCR_COUNT) g_screens[idx] = scr;
}

void ui_show_screen(ScreenIndex idx) {
    if (idx >= SCR_COUNT || !g_screens[idx]) return;
    lv_scr_load(g_screens[idx]);
    g_current_scr = idx;
    sync_chrome_for(idx);
    apply_header_for(idx);
    ui_dots_update();
    ui_header_set_progress(0);
}

static void navigate_load(ScreenIndex idx, bool forward) {
    if (idx >= SCR_COUNT || !g_screens[idx] || idx == g_current_scr) return;
    if (g_ui_cfg.ui_style == UI_STYLE_POSTER && ui_poster_is_screen_supported(idx)) {
        // Poster screen loads via ui_poster_show_* with hard cut (no flash of standard screen)
        s_anim_busy = false;
        g_current_scr = idx;
        if (DBG) Serial.printf("[UI] -> poster screen %d\n", (int)idx);
        return;
    }
    if (ui_poster_is_active()) ui_poster_leave();
    lv_scr_load_anim_t anim = forward ? LV_SCR_LOAD_ANIM_MOVE_LEFT : LV_SCR_LOAD_ANIM_MOVE_RIGHT;
    uint32_t ms = SLIDE_MS;
    if (g_ui_cfg.transition == TRANS_NONE || g_ui_cfg.ui_style == UI_STYLE_POSTER) {
        anim = LV_SCR_LOAD_ANIM_NONE;
        ms = 0;
    }
    s_anim_busy  = (ms > 0);
    s_anim_start = millis();
    s_anim_guard = ms + 120;
    lv_scr_load_anim(g_screens[idx], anim, ms, 0, false);
    g_current_scr = idx;
    sync_chrome_for(g_current_scr);
    apply_header_for(g_current_scr);
    ui_dots_update();
    ui_header_set_progress(0);
    if (DBG) Serial.printf("[UI] -> screen %d\n", (int)idx);
}

void ui_navigate_next() {
    if (s_anim_busy && (millis() - s_anim_start < s_anim_guard)) return;
    int start = (int)g_current_scr;
    for (int i = 1; i <= SCR_COUNT; i++) {
        int idx = (start + i) % SCR_COUNT;
        if (idx == start) continue;
        if (g_screens[idx] && app_config_is_screen_active((ScreenIndex)idx)) {
            navigate_load((ScreenIndex)idx, true);
            return;
        }
    }
}

void ui_navigate_prev() {
    if (s_anim_busy && (millis() - s_anim_start < s_anim_guard)) return;
    int start = (int)g_current_scr;
    for (int i = 1; i <= SCR_COUNT; i++) {
        int idx = (start - i + SCR_COUNT) % SCR_COUNT;
        if (idx == start) continue;
        if (g_screens[idx] && app_config_is_screen_active((ScreenIndex)idx)) {
            navigate_load((ScreenIndex)idx, false);
            return;
        }
    }
}

void ui_navigate_to(ScreenIndex idx) {
    if (s_anim_busy && (millis() - s_anim_start < s_anim_guard)) return;
    if (idx >= SCR_COUNT || !g_screens[idx] || idx == g_current_scr) return;
    const bool forward = ((int)idx > (int)g_current_scr);
    navigate_load(idx, forward);
}

void ui_anim_tick() {
    if (s_anim_busy && (millis() - s_anim_start >= s_anim_guard)) s_anim_busy = false;
}

bool ui_anim_is_busy() {
    return s_anim_busy && (millis() - s_anim_start < s_anim_guard);
}

void ui_dots_update() {
    for (int i = 0; i < SCR_COUNT; i++) {
        if (!s_dots[i]) continue;
        const bool active  = (i == (int)g_current_scr);
        const bool skipped = ((g_ui_skip_mask & (1U << i)) != 0) && !active;
        if (!g_screens[i] || !app_config_is_screen_active((ScreenIndex)i) || skipped) {
            lv_obj_add_flag(s_dots[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_clear_flag(s_dots[i], LV_OBJ_FLAG_HIDDEN);
        const lv_coord_t w = active ? 22 : 6;
        if (lv_obj_get_width(s_dots[i]) != w) lv_obj_set_width(s_dots[i], w);
        ui_set_bg_color_safe(s_dots[i], active ? COL_WHITE : COL_FAINT);
    }
}

// ---------------------------------------------------------------- formatting

void ui_fmt_thousands(char* buf, int sz, long v) {
    bool neg = v < 0;
    unsigned long u = neg ? (unsigned long)(-v) : (unsigned long)v;
    if (u >= 1000000UL)
        snprintf(buf, sz, "%s%lu,%03lu,%03lu", neg ? "-" : "", u / 1000000UL, (u / 1000UL) % 1000UL, u % 1000UL);
    else if (u >= 1000UL)
        snprintf(buf, sz, "%s%lu,%03lu", neg ? "-" : "", u / 1000UL, u % 1000UL);
    else
        snprintf(buf, sz, "%s%lu", neg ? "-" : "", u);
}

void ui_fmt_price(char* buf, int sz, float price) {
    if (!(price > 0.0f) || !isfinite(price)) { snprintf(buf, sz, "--"); return; }
    if (price >= 100000.0f) {
        ui_fmt_thousands(buf, sz, lroundf(price));
        return;
    }
    if (price < 1.0f) {
        snprintf(buf, sz, "%.4f", price);
        return;
    }
    long whole = (long)floorf(price);
    int cents = (int)lroundf((price - (float)whole) * 100.0f);
    if (cents >= 100) { whole += 1; cents -= 100; }
    char w[16];
    ui_fmt_thousands(w, sizeof(w), whole);
    snprintf(buf, sz, "%s.%02d", w, cents);
}

void ui_fmt_change(char* buf, int sz, float pct) {
    snprintf(buf, sz, "%+.2f%%", pct);
}

void ui_set_change_color(lv_obj_t* lbl, float pct) {
    if (!lbl) return;
    ui_set_color_safe(lbl, (pct > 0) ? COL_UP : (pct < 0) ? COL_DOWN : COL_LABEL);
}

uint32_t ui_change_bg_color(float pct) {
    return (pct > 0) ? COL_UP_BG : (pct < 0) ? COL_DOWN_BG : COL_SURFACE_HI;
}

// lv_label_set_text invalidates the widget; skipping identical text avoids needless redraws
bool ui_label_set_text_safe(lv_obj_t* lbl, const char* text) {
    if (!lbl || !text) return false;
    const char* cur = lv_label_get_text(lbl);
    if (cur && strcmp(cur, text) == 0) return false;
    lv_label_set_text(lbl, text);
    return true;
}

void ui_set_color_safe(lv_obj_t* obj, uint32_t hex_color) {
    if (!obj) return;
    lv_color_t col = lv_color_hex(hex_color);
    if (lv_obj_get_style_text_color(obj, 0).full == col.full) return;
    lv_obj_set_style_text_color(obj, col, 0);
}

void ui_set_bg_color_safe(lv_obj_t* obj, uint32_t hex_color) {
    if (!obj) return;
    lv_color_t col = lv_color_hex(hex_color);
    if (lv_obj_get_style_bg_color(obj, 0).full == col.full) return;
    lv_obj_set_style_bg_color(obj, col, 0);
}
