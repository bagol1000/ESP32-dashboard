#include <Arduino.h>
#include <cstdio>
#include "screen_macro.h"
#include "ui_common.h"

// Left half: VIX value + zone bar. Right half: crypto Fear & Greed half gauge.
static const lv_coord_t HALF   = SCREEN_WIDTH / 2;   // 410
static const lv_coord_t PX     = 26;
static const lv_coord_t BAR_X  = PX;
static const lv_coord_t BAR_Y  = 174;
static const lv_coord_t BAR_W  = HALF - 2 * PX;      // 358
static const float      VIX_MAX = 80.0f;

static lv_obj_t* s_vix_val    = NULL;
static lv_obj_t* s_vix_level  = NULL;
static lv_obj_t* s_vix_marker = NULL;

static lv_obj_t* s_fg_meter = NULL;
static lv_meter_indicator_t* s_fg_needle = NULL;
static lv_obj_t* s_fg_val   = NULL;
static lv_obj_t* s_fg_label = NULL;

static lv_coord_t vix_x(float v) {
    if (v < 0) v = 0;
    if (v > VIX_MAX) v = VIX_MAX;
    return BAR_X + (lv_coord_t)(v / VIX_MAX * BAR_W);
}

static void zone(lv_obj_t* p, float from, float to, uint32_t col) {
    lv_coord_t x1 = vix_x(from) + (from > 0 ? 2 : 0);
    lv_coord_t x2 = vix_x(to) - (to < VIX_MAX ? 2 : 0);
    lv_obj_t* r = ui_panel(p, x1, BAR_Y, x2 - x1, 8);
    lv_obj_set_style_bg_color(r, lv_color_hex(col), 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_80, 0);
}

static void scale_label(lv_obj_t* p, const char* t, float v, bool right) {
    lv_obj_t* l = ui_label(p, t, COL_DIM, FONT_LABEL);
    lv_obj_update_layout(l);
    lv_coord_t x = right ? vix_x(v) - lv_obj_get_width(l) : vix_x(v) - (v > 0 ? lv_obj_get_width(l) / 2 : 0);
    lv_obj_set_pos(l, x, BAR_Y + 16);
}

lv_obj_t* screen_macro_create() {
    lv_obj_t* scr;
    lv_obj_t* cont = ui_screen_create(&scr);

    // ---- VIX ----
    lv_obj_t* t = ui_caps_label(cont, "VIX \xC2\xB7 S&P 500 VOLATILITY", COL_LABEL);
    lv_obj_set_pos(t, PX, 20);

    s_vix_val = ui_label(cont, "--", COL_TEXT, &font_light_64);
    lv_obj_set_pos(s_vix_val, PX, 44);

    s_vix_level = ui_label(cont, "", COL_DIM, &font_reg_16);
    lv_obj_set_pos(s_vix_level, PX, 118);

    zone(cont, 0, 20, COL_UP);
    zone(cont, 20, 30, COL_YELLOW);
    zone(cont, 30, VIX_MAX, COL_DOWN);
    scale_label(cont, "0", 0, false);
    scale_label(cont, "20", 20, false);
    scale_label(cont, "30", 30, false);
    scale_label(cont, "80", VIX_MAX, true);

    s_vix_marker = ui_panel(cont, BAR_X, BAR_Y - 6, 2, 20);
    lv_obj_set_style_bg_color(s_vix_marker, lv_color_hex(COL_WHITE), 0);
    lv_obj_set_style_bg_opa(s_vix_marker, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_vix_marker, LV_OBJ_FLAG_HIDDEN);

    ui_vline(cont, HALF, 14, CONTENT_H - 28, COL_DIV);

    // ---- Fear & Greed ----
    t = ui_caps_label(cont, "FEAR & GREED \xC2\xB7 CRYPTO", COL_LABEL);
    lv_obj_set_pos(t, HALF + PX, 20);

    const lv_coord_t cx = HALF + HALF / 2, cy = 166, r = 110;   // meter box ends at 276 < CONTENT_H
    s_fg_meter = lv_meter_create(cont);
    lv_obj_remove_style_all(s_fg_meter);
    lv_obj_set_size(s_fg_meter, 2 * r, 2 * r);
    lv_obj_set_pos(s_fg_meter, cx - r, cy - r);
    lv_obj_clear_flag(s_fg_meter, LV_OBJ_FLAG_CLICKABLE);
    // needle pivot
    lv_obj_set_style_size(s_fg_meter, 10, LV_PART_INDICATOR);
    lv_obj_set_style_radius(s_fg_meter, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_fg_meter, lv_color_hex(COL_WHITE), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_fg_meter, LV_OPA_COVER, LV_PART_INDICATOR);

    lv_meter_scale_t* sc = lv_meter_add_scale(s_fg_meter);
    lv_meter_set_scale_ticks(s_fg_meter, sc, 0, 0, 0, lv_color_hex(COL_BG));   // no ticks
    lv_meter_set_scale_range(s_fg_meter, sc, 0, 100, 180, 180);                // left -> right

    struct { int a, b; uint32_t c; } arcs[5] = {
        {0, 24, COL_DOWN}, {26, 44, COL_ORANGE}, {46, 54, COL_YELLOW}, {56, 74, COL_LIGHTGREEN}, {76, 100, COL_UP}
    };
    for (auto& a : arcs) {
        lv_meter_indicator_t* ind = lv_meter_add_arc(s_fg_meter, sc, 10, lv_color_hex(a.c), 0);
        lv_meter_set_indicator_start_value(s_fg_meter, ind, a.a);
        lv_meter_set_indicator_end_value(s_fg_meter, ind, a.b);
    }
    s_fg_needle = lv_meter_add_needle_line(s_fg_meter, sc, 3, lv_color_hex(COL_WHITE), -22);
    lv_meter_set_indicator_value(s_fg_meter, s_fg_needle, 50);
    lv_obj_add_flag(s_fg_meter, LV_OBJ_FLAG_HIDDEN);   // shown once data arrives

    s_fg_val = ui_label(cont, "--", COL_TEXT, &font_light_44);
    lv_obj_set_width(s_fg_val, HALF);
    lv_obj_set_style_text_align(s_fg_val, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_fg_val, HALF, cy + 14);

    s_fg_label = ui_label(cont, "", COL_DIM, &font_reg_16);
    lv_obj_set_width(s_fg_label, HALF);
    lv_obj_set_style_text_align(s_fg_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_fg_label, HALF, cy + 60);

    if (DBG) Serial.println("[ScrMacro] Created");
    return scr;
}

void screen_macro_update_vix(float vix) {
    if (!s_vix_val) return;

    if (vix < 0.1f) {
        ui_label_set_text_safe(s_vix_val, "--");
        ui_label_set_text_safe(s_vix_level, "No data");
        ui_set_color_safe(s_vix_level, COL_DIM);
        lv_obj_add_flag(s_vix_marker, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    char buf[12];
    snprintf(buf, sizeof(buf), "%.1f", vix);
    ui_label_set_text_safe(s_vix_val, buf);

    uint32_t col; const char* lvl;
    if (vix < 20)      { col = COL_UP;     lvl = "Low"; }
    else if (vix < 30) { col = COL_YELLOW; lvl = "Elevated"; }
    else               { col = COL_DOWN;   lvl = "High"; }
    ui_label_set_text_safe(s_vix_level, lvl);
    ui_set_color_safe(s_vix_level, col);

    lv_obj_set_x(s_vix_marker, vix_x(vix) - 1);
    lv_obj_clear_flag(s_vix_marker, LV_OBJ_FLAG_HIDDEN);
}

void screen_macro_update_fg(int val, const char* label) {
    if (!s_fg_meter || !s_fg_needle) return;
    if (val < 0) val = 0;
    if (val > 100) val = 100;

    lv_obj_clear_flag(s_fg_meter, LV_OBJ_FLAG_HIDDEN);
    lv_meter_set_indicator_value(s_fg_meter, s_fg_needle, val);

    char buf[8];
    snprintf(buf, sizeof(buf), "%d", val);
    ui_label_set_text_safe(s_fg_val, buf);
    if (label) ui_label_set_text_safe(s_fg_label, label);

    uint32_t col;
    if (val < 25)      col = COL_DOWN;
    else if (val < 45) col = COL_ORANGE;
    else if (val < 55) col = COL_YELLOW;
    else if (val < 75) col = COL_LIGHTGREEN;
    else               col = COL_UP;
    ui_set_color_safe(s_fg_label, col);
}
