#include <Arduino.h>
#include <time.h>
#include <cstring>
#include "ui_common.h"
#include "app_config.h"

lv_obj_t* g_screens[SCR_COUNT] = {NULL};
ScreenIndex g_current_scr = SCR_WATCHLIST;

static lv_obj_t* s_hdr_clock = NULL;
static lv_obj_t* s_hdr_date  = NULL;
static lv_obj_t* s_hdr_status = NULL;
static lv_obj_t* s_hdr_dot   = NULL;
static lv_obj_t* s_dots[SCR_COUNT] = {NULL};

static bool          s_anim_busy  = false;
static unsigned long s_anim_start = 0;
static const unsigned long ANIM_GUARD_MS = 500;

void ui_init() {
    lv_obj_t* top = lv_layer_top();

    lv_obj_t* hdr = lv_obj_create(top);
    lv_obj_set_size(hdr, SCREEN_WIDTH, HEADER_HEIGHT);
    lv_obj_align(hdr, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_color(hdr, lv_color_hex(COL_HEADER), 0);
    lv_obj_set_style_bg_opa(hdr, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(hdr, 1, 0);
    lv_obj_set_style_border_side(hdr, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(hdr, lv_color_hex(COL_DIV), 0);
    lv_obj_set_style_radius(hdr, 0, 0);
    lv_obj_set_style_pad_left(hdr, 10, 0);
    lv_obj_set_style_pad_right(hdr, 10, 0);
    lv_obj_set_scrollbar_mode(hdr, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);

    s_hdr_clock = lv_label_create(hdr);
    lv_label_set_text(s_hdr_clock, "00:00:00");
    lv_obj_set_style_text_color(s_hdr_clock, lv_color_hex(COL_TEXT), 0);
    lv_obj_set_style_text_font(s_hdr_clock, &lv_font_montserrat_14, 0);
    lv_obj_align(s_hdr_clock, LV_ALIGN_LEFT_MID, 0, 0);

    s_hdr_date = lv_label_create(hdr);
    lv_label_set_text(s_hdr_date, "---");
    lv_obj_set_style_text_color(s_hdr_date, lv_color_hex(COL_DIM), 0);
    lv_obj_set_style_text_font(s_hdr_date, &lv_font_montserrat_14, 0);
    lv_obj_align(s_hdr_date, LV_ALIGN_LEFT_MID, 120, 0);

    s_hdr_status = lv_label_create(hdr);
    lv_label_set_text(s_hdr_status, "OFFLINE");
    lv_obj_set_style_text_color(s_hdr_status, lv_color_hex(COL_RED), 0);
    lv_obj_set_style_text_font(s_hdr_status, &lv_font_montserrat_14, 0);
    lv_obj_align(s_hdr_status, LV_ALIGN_RIGHT_MID, 0, 0);

    s_hdr_dot = lv_obj_create(hdr);
    lv_obj_set_size(s_hdr_dot, 8, 8);
    lv_obj_set_style_radius(s_hdr_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_hdr_dot, lv_color_hex(COL_RED), 0);
    lv_obj_set_style_bg_opa(s_hdr_dot, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_hdr_dot, 0, 0);
    lv_obj_align(s_hdr_dot, LV_ALIGN_RIGHT_MID, -75, 0);
    lv_obj_clear_flag(s_hdr_dot, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* dc = lv_obj_create(top);
    lv_obj_set_size(dc, SCREEN_WIDTH, DOTS_HEIGHT);
    lv_obj_align(dc, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_set_style_bg_color(dc, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_bg_opa(dc, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(dc, 0, 0);
    lv_obj_set_style_radius(dc, 0, 0);
    lv_obj_set_style_pad_all(dc, 0, 0);
    lv_obj_set_scrollbar_mode(dc, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(dc, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(dc, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(dc, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    for (int i = 0; i < SCR_COUNT; i++) {
        s_dots[i] = lv_obj_create(dc);
        lv_obj_set_size(s_dots[i], 6, 6);
        lv_obj_set_style_radius(s_dots[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(s_dots[i], lv_color_hex(COL_DIM), 0);
        lv_obj_set_style_bg_opa(s_dots[i], LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(s_dots[i], 0, 0);
        lv_obj_clear_flag(s_dots[i], LV_OBJ_FLAG_SCROLLABLE);
    }

    if (DBG) Serial.println("[UI] Header+dots init");
}

void ui_header_set_wifi(bool on) {
    if (!s_hdr_status) return;
    ui_label_set_text_safe(s_hdr_status, on ? "LIVE" : "OFFLINE");
    uint32_t c = on ? COL_GREEN : COL_RED;
    ui_set_color_safe(s_hdr_status, c);
    lv_color_t new_col = lv_color_hex(c);
    lv_color_t cur = lv_obj_get_style_bg_color(s_hdr_dot, 0);
    if (cur.full != new_col.full) {
        lv_obj_set_style_bg_color(s_hdr_dot, new_col, 0);
    }
}

void ui_header_update_clock() {
    if (!s_hdr_clock) return;
    time_t now = time(NULL);
    struct tm* t = localtime(&now);
    char buf[12];
    snprintf(buf, sizeof(buf), "%02d:%02d:%02d", t->tm_hour, t->tm_min, t->tm_sec);
    ui_label_set_text_safe(s_hdr_clock, buf);
}

void ui_header_update_date() {
    if (!s_hdr_date) return;
    time_t now = time(NULL);
    struct tm* t = localtime(&now);
    char buf[16];
    strftime(buf, sizeof(buf), "%b %d, %Y", t);
    ui_label_set_text_safe(s_hdr_date, buf);
}

void ui_register_screen(ScreenIndex idx, lv_obj_t* scr) {
    if (idx < SCR_COUNT) g_screens[idx] = scr;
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
            lv_scr_load_anim(g_screens[idx], LV_SCR_LOAD_ANIM_MOVE_LEFT, 300, 0, false);
            g_current_scr = (ScreenIndex)idx;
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
        if (!g_screens[i]) { lv_obj_add_flag(s_dots[i], LV_OBJ_FLAG_HIDDEN); continue; }
        lv_obj_clear_flag(s_dots[i], LV_OBJ_FLAG_HIDDEN);
        if (i == (int)g_current_scr) {
            lv_obj_set_style_bg_color(s_dots[i], lv_color_hex(COL_ACCENT), 0);
            lv_obj_set_size(s_dots[i], 8, 8);
        } else {
            lv_obj_set_style_bg_color(s_dots[i], lv_color_hex(COL_DIM), 0);
            lv_obj_set_size(s_dots[i], 6, 6);
        }
    }
}

void ui_style_panel(lv_obj_t* o) {
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_radius(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_set_scrollbar_mode(o, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
}

lv_obj_t* ui_label(lv_obj_t* parent, const char* text, uint32_t color, const lv_font_t* font) {
    lv_obj_t* l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(l, font ? font : &lv_font_montserrat_14, 0);
    lv_obj_set_style_pad_all(l, 0, 0);
    lv_obj_set_style_border_width(l, 0, 0);
    return l;
}

void ui_set_change_color(lv_obj_t* lbl, float pct) {
    if (!lbl) return;
    uint32_t c = (pct > 0) ? COL_GREEN : (pct < 0) ? COL_RED : COL_TEXT2;
    ui_set_color_safe(lbl, c);
}

void ui_fmt_price(char* buf, int sz, float price, int dec) {
    if (price >= 1000.0f) {
        int w = (int)price;
        int f = (int)((price - w) * 100);
        snprintf(buf, sz, "$%d,%03d.%02d", w/1000, w%1000, f);
    } else {
        snprintf(buf, sz, "$%.*f", dec, price);
    }
}

void ui_fmt_change(char* buf, int sz, float pct) {
    snprintf(buf, sz, "%+.2f%%", pct);
}

// skip if unchanged — lv_label_set_text invalidates the whole widget, causing flicker on RGB parallel
bool ui_label_set_text_safe(lv_obj_t* lbl, const char* text) {
    if (!lbl || !text) return false;
    const char* cur = lv_label_get_text(lbl);
    if (cur && strcmp(cur, text) == 0) return false;
    lv_label_set_text(lbl, text);
    return true;
}

void ui_set_color_safe(lv_obj_t* obj, uint32_t hex_color) {
    if (!obj) return;
    lv_color_t new_col = lv_color_hex(hex_color);
    lv_color_t cur = lv_obj_get_style_text_color(obj, 0);
    if (cur.full == new_col.full) return;
    lv_obj_set_style_text_color(obj, new_col, 0);
}