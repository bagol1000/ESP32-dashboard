#include <Arduino.h>
#include <time.h>
#include <cmath>
#include <cstring>
#include "ui_common.h"
#include "app_config.h"

lv_obj_t* g_screens[SCR_COUNT] = {NULL};
ScreenIndex g_current_scr = SCR_WATCHLIST;

static lv_obj_t* s_hdr_clock  = NULL;
static lv_obj_t* s_hdr_date   = NULL;
static lv_obj_t* s_hdr_badge  = NULL;
static lv_obj_t* s_hdr_title  = NULL;
static lv_obj_t* s_hdr_dot    = NULL;
static lv_obj_t* s_hdr_status = NULL;
static lv_obj_t* s_dots[SCR_COUNT] = {NULL};

static char     s_titles[SCR_COUNT][40];
static char     s_badges[SCR_COUNT][20];
static uint32_t s_badge_col[SCR_COUNT];

static bool          s_anim_busy  = false;
static unsigned long s_anim_start = 0;
static const unsigned long ANIM_MS       = 250;
static const unsigned long ANIM_GUARD_MS = 400;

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
    return filled_rect(parent, x, y, w, 1, color);
}

lv_obj_t* ui_vline(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t h, uint32_t color) {
    return filled_rect(parent, x, y, 1, h, color);
}

lv_obj_t* ui_dot(lv_obj_t* parent, lv_coord_t size, uint32_t color) {
    lv_obj_t* d = filled_rect(parent, 0, 0, size, size, color);
    lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
    return d;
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
    char w[20], c[6];
    if (!(price > 0.0f) || !isfinite(price)) {
        strcpy(w, "--");
        c[0] = '\0';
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

void ui_init() {
    lv_obj_t* top = lv_layer_top();

    lv_obj_t* hdr = filled_rect(top, 0, 0, SCREEN_WIDTH, HEADER_HEIGHT, COL_BG);
    ui_hline(hdr, 0, HEADER_HEIGHT - 1, SCREEN_WIDTH, COL_DIV);

    s_hdr_clock = ui_label(hdr, "--:--", COL_TEXT, FONT_HEADER);
    lv_obj_align(s_hdr_clock, LV_ALIGN_LEFT_MID, 16, 0);

    s_hdr_date = ui_label(hdr, "", COL_DIM, FONT_HEADER);
    lv_obj_align(s_hdr_date, LV_ALIGN_LEFT_MID, 72, 0);

    // right group: [badge] [title] [dot LIVE]
    lv_obj_t* grp = lv_obj_create(hdr);
    strip_style(grp);
    lv_obj_set_size(grp, LV_SIZE_CONTENT, HEADER_HEIGHT - 1);
    lv_obj_set_flex_flow(grp, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(grp, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(grp, 18, 0);
    lv_obj_align(grp, LV_ALIGN_TOP_RIGHT, -16, 0);

    s_hdr_badge = ui_caps_label(grp, "", COL_LABEL);
    lv_obj_add_flag(s_hdr_badge, LV_OBJ_FLAG_HIDDEN);
    s_hdr_title = ui_caps_label(grp, "", COL_LABEL);

    lv_obj_t* live = lv_obj_create(grp);
    strip_style(live);
    lv_obj_set_size(live, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(live, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(live, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(live, 6, 0);
    s_hdr_dot = ui_dot(live, 6, COL_DOWN);
    s_hdr_status = ui_label(live, "OFFLINE", COL_LABEL, FONT_LABEL);

    // page dots
    lv_obj_t* dc = lv_obj_create(top);
    strip_style(dc);
    lv_obj_set_size(dc, SCREEN_WIDTH, DOTS_HEIGHT);
    lv_obj_align(dc, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_set_flex_flow(dc, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(dc, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(dc, 8, 0);
    for (int i = 0; i < SCR_COUNT; i++) {
        s_dots[i] = ui_dot(dc, 4, COL_FAINT);
        s_titles[i][0] = '\0';
        s_badges[i][0] = '\0';
        s_badge_col[i] = COL_LABEL;
    }

    if (DBG) Serial.println("[UI] Header+dots init");
}

static void apply_header_for(ScreenIndex idx) {
    ui_label_set_text_safe(s_hdr_title, s_titles[idx]);
    if (s_badges[idx][0]) {
        ui_label_set_text_safe(s_hdr_badge, s_badges[idx]);
        ui_set_color_safe(s_hdr_badge, s_badge_col[idx]);
        lv_obj_clear_flag(s_hdr_badge, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_hdr_badge, LV_OBJ_FLAG_HIDDEN);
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
    if (idx == g_current_scr && s_hdr_badge) apply_header_for(idx);
}

void ui_header_set_wifi(bool on) {
    if (!s_hdr_status) return;
    ui_label_set_text_safe(s_hdr_status, on ? "LIVE" : "OFFLINE");
    ui_set_color_safe(s_hdr_status, on ? COL_LABEL : COL_DOWN);
    lv_color_t col = lv_color_hex(on ? COL_UP : COL_DOWN);
    if (lv_obj_get_style_bg_color(s_hdr_dot, 0).full != col.full) {
        lv_obj_set_style_bg_color(s_hdr_dot, col, 0);
    }
}

void ui_header_update_clock() {
    if (!s_hdr_clock) return;
    time_t now = time(NULL);
    if (now < 1700000000) return;   // no NTP time yet
    struct tm t;
    localtime_r(&now, &t);
    char buf[20];
    snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
    ui_label_set_text_safe(s_hdr_clock, buf);
    strftime(buf, sizeof(buf), "%d %b %Y", &t);
    ui_label_set_text_safe(s_hdr_date, buf);
}

void ui_register_screen(ScreenIndex idx, lv_obj_t* scr) {
    if (idx < SCR_COUNT) g_screens[idx] = scr;
}

void ui_show_screen(ScreenIndex idx) {
    if (idx >= SCR_COUNT || !g_screens[idx]) return;
    lv_scr_load(g_screens[idx]);
    g_current_scr = idx;
    apply_header_for(idx);
    ui_dots_update();
}

void ui_navigate_next() {
    if (s_anim_busy && (millis() - s_anim_start < ANIM_GUARD_MS)) return;
    int start = (int)g_current_scr;
    for (int i = 1; i <= SCR_COUNT; i++) {
        int idx = (start + i) % SCR_COUNT;
        if (idx == start) continue;
        if (g_screens[idx] && app_config_is_screen_active((ScreenIndex)idx)) {
            s_anim_busy  = true;
            s_anim_start = millis();
            lv_scr_load_anim(g_screens[idx], LV_SCR_LOAD_ANIM_FADE_ON, ANIM_MS, 0, false);
            g_current_scr = (ScreenIndex)idx;
            apply_header_for(g_current_scr);
            ui_dots_update();
            if (DBG) Serial.printf("[UI] -> screen %d\n", idx);
            return;
        }
    }
}

void ui_anim_tick() {
    if (s_anim_busy && (millis() - s_anim_start >= ANIM_GUARD_MS)) s_anim_busy = false;
}

void ui_dots_update() {
    for (int i = 0; i < SCR_COUNT; i++) {
        if (!s_dots[i]) continue;
        if (!g_screens[i] || !app_config_is_screen_active((ScreenIndex)i)) {
            lv_obj_add_flag(s_dots[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_clear_flag(s_dots[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_color(s_dots[i], lv_color_hex(i == (int)g_current_scr ? COL_WHITE : COL_FAINT), 0);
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
    if (!(price > 0.0f)) { snprintf(buf, sz, "--"); return; }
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
