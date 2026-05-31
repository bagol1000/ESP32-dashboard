#include <Arduino.h>
#include <cstdio>
#include "screen_macro.h"
#include "ui_common.h"

static lv_obj_t* s_vix_val   = NULL;
static lv_obj_t* s_vix_level = NULL;
static lv_obj_t* s_vix_bar   = NULL;

static lv_obj_t* s_fg_meter  = NULL;
static lv_meter_indicator_t* s_fg_needle = NULL;
static lv_obj_t* s_fg_val    = NULL;
static lv_obj_t* s_fg_label  = NULL;

lv_obj_t* screen_macro_create() {
    lv_obj_t* scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    lv_obj_t* cont = lv_obj_create(scr);
    lv_obj_set_size(cont, CONTENT_W, CONTENT_H);
    lv_obj_align(cont, LV_ALIGN_TOP_LEFT, 0, CONTENT_Y);
    ui_style_panel(cont);

    lv_obj_t* vix_panel = lv_obj_create(cont);
    lv_obj_set_size(vix_panel, CONTENT_W, 360);
    lv_obj_align(vix_panel, LV_ALIGN_TOP_LEFT, 0, 0);
    ui_style_panel(vix_panel);
    lv_obj_set_style_pad_left(vix_panel, 20, 0);
    lv_obj_set_style_pad_top(vix_panel, 15, 0);

    ui_label(vix_panel, "VIX INDEX", COL_TEXT2, NULL);

    s_vix_val = ui_label(vix_panel, "--", COL_TEXT, &font_ticker_60);
    lv_obj_align(s_vix_val, LV_ALIGN_TOP_MID, 0, 50);

    s_vix_level = ui_label(vix_panel, "N/A", COL_DIM, NULL);
    lv_obj_align(s_vix_level, LV_ALIGN_TOP_MID, 0, 130);

    s_vix_bar = lv_bar_create(vix_panel);
    lv_obj_set_size(s_vix_bar, 280, 16);
    lv_obj_align(s_vix_bar, LV_ALIGN_TOP_MID, 0, 165);
    lv_bar_set_range(s_vix_bar, 0, 80);
    lv_bar_set_value(s_vix_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s_vix_bar, lv_color_hex(COL_DIV), 0);
    lv_obj_set_style_bg_color(s_vix_bar, lv_color_hex(COL_GREEN), LV_PART_INDICATOR);
    lv_obj_set_style_radius(s_vix_bar, 4, 0);
    lv_obj_set_style_radius(s_vix_bar, 4, LV_PART_INDICATOR);

    lv_obj_t* lb0 = ui_label(vix_panel, "0", COL_DIM, NULL);
    lv_obj_align(lb0, LV_ALIGN_TOP_LEFT, 20, 186);
    lv_obj_t* lb20 = ui_label(vix_panel, "20", COL_DIM, NULL);
    lv_obj_align(lb20, LV_ALIGN_TOP_LEFT, 88, 186);
    lv_obj_t* lb40 = ui_label(vix_panel, "40", COL_DIM, NULL);
    lv_obj_align(lb40, LV_ALIGN_TOP_LEFT, 156, 186);
    lv_obj_t* lb80 = ui_label(vix_panel, "80", COL_DIM, NULL);
    lv_obj_align(lb80, LV_ALIGN_TOP_LEFT, 284, 186);

    lv_obj_t* div = lv_obj_create(cont);
    lv_obj_set_size(div, 280, 1);
    lv_obj_align(div, LV_ALIGN_TOP_MID, 0, 355);
    lv_obj_set_style_bg_color(div, lv_color_hex(COL_DIV), 0);
    lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(div, 0, 0);
    lv_obj_clear_flag(div, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* fg_panel = lv_obj_create(cont);
    lv_obj_set_size(fg_panel, CONTENT_W, 400);
    lv_obj_align(fg_panel, LV_ALIGN_TOP_LEFT, 0, 365);
    ui_style_panel(fg_panel);

    lv_obj_t* fg_title = ui_label(fg_panel, "FEAR & GREED INDEX", COL_TEXT2, NULL);
    lv_obj_align(fg_title, LV_ALIGN_TOP_MID, 0, 5);

    lv_obj_t* fg_sub = ui_label(fg_panel, "CRYPTO", COL_DIM, NULL);
    lv_obj_align(fg_sub, LV_ALIGN_TOP_MID, 0, 22);

    s_fg_meter = lv_meter_create(fg_panel);
    lv_obj_set_size(s_fg_meter, 200, 200);
    lv_obj_align(s_fg_meter, LV_ALIGN_TOP_MID, 0, 40);

    lv_obj_set_style_bg_color(s_fg_meter, lv_color_hex(COL_BG), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_fg_meter, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_fg_meter, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_fg_meter, 10, LV_PART_MAIN);

    lv_obj_set_style_bg_color(s_fg_meter, lv_color_hex(COL_CARD), LV_PART_TICKS);

    lv_meter_scale_t* scale = lv_meter_add_scale(s_fg_meter);
    lv_meter_set_scale_ticks(s_fg_meter, scale, 21, 2, 8, lv_color_hex(COL_DIM));
    lv_meter_set_scale_major_ticks(s_fg_meter, scale, 5, 3, 12, lv_color_hex(COL_TEXT2), 12);
    lv_meter_set_scale_range(s_fg_meter, scale, 0, 100, 240, 150);

    lv_meter_indicator_t* a;
    a = lv_meter_add_arc(s_fg_meter, scale, 8, lv_color_hex(COL_RED), 0);
    lv_meter_set_indicator_start_value(s_fg_meter, a, 0);
    lv_meter_set_indicator_end_value(s_fg_meter, a, 25);
    a = lv_meter_add_arc(s_fg_meter, scale, 8, lv_color_hex(COL_ORANGE), 0);
    lv_meter_set_indicator_start_value(s_fg_meter, a, 25);
    lv_meter_set_indicator_end_value(s_fg_meter, a, 45);
    a = lv_meter_add_arc(s_fg_meter, scale, 8, lv_color_hex(COL_YELLOW), 0);
    lv_meter_set_indicator_start_value(s_fg_meter, a, 45);
    lv_meter_set_indicator_end_value(s_fg_meter, a, 55);
    a = lv_meter_add_arc(s_fg_meter, scale, 8, lv_color_hex(0x7BED9F), 0);
    lv_meter_set_indicator_start_value(s_fg_meter, a, 55);
    lv_meter_set_indicator_end_value(s_fg_meter, a, 75);
    a = lv_meter_add_arc(s_fg_meter, scale, 8, lv_color_hex(COL_GREEN), 0);
    lv_meter_set_indicator_start_value(s_fg_meter, a, 75);
    lv_meter_set_indicator_end_value(s_fg_meter, a, 100);

    s_fg_needle = lv_meter_add_needle_line(s_fg_meter, scale, 3, lv_color_hex(COL_TEXT), -10);
    lv_meter_set_indicator_value(s_fg_meter, s_fg_needle, 50);

    s_fg_val = ui_label(fg_panel, "--", COL_TEXT, &font_ticker_60);
    lv_obj_align(s_fg_val, LV_ALIGN_TOP_MID, 0, 250);

    s_fg_label = ui_label(fg_panel, "N/A", COL_DIM, NULL);
    lv_obj_align(s_fg_label, LV_ALIGN_TOP_MID, 0, 320);

    if (DBG) Serial.println("[ScrMacro] Created");
    return scr;
}

void screen_macro_update_vix(float vix) {
    if (!s_vix_val || !s_vix_bar) return;

    if (vix < 0.1f) {
        ui_label_set_text_safe(s_vix_val, "--");
        ui_label_set_text_safe(s_vix_level, "No API key");
        ui_set_color_safe(s_vix_level, COL_DIM);
        lv_bar_set_value(s_vix_bar, 0, LV_ANIM_OFF);
        return;
    }

    char buf[12];
    snprintf(buf, sizeof(buf), "%.1f", vix);
    ui_label_set_text_safe(s_vix_val, buf);
    lv_bar_set_value(s_vix_bar, (int)vix, LV_ANIM_ON);

    uint32_t col; const char* lvl;
    if (vix < 20)      { col = COL_GREEN;  lvl = "Low"; }
    else if (vix < 30) { col = COL_YELLOW; lvl = "Elevated"; }
    else                { col = COL_RED;    lvl = "High"; }

    lv_obj_set_style_bg_color(s_vix_bar, lv_color_hex(col), LV_PART_INDICATOR);
    ui_label_set_text_safe(s_vix_level, lvl);
    ui_set_color_safe(s_vix_level, col);
}

void screen_macro_update_fg(int val, const char* label) {
    if (!s_fg_meter || !s_fg_needle) return;

    if (val < 0) val = 0; if (val > 100) val = 100;
    lv_meter_set_indicator_value(s_fg_meter, s_fg_needle, val);

    char buf[8]; snprintf(buf, sizeof(buf), "%d", val);
    ui_label_set_text_safe(s_fg_val, buf);
    if (label) ui_label_set_text_safe(s_fg_label, label);

    uint32_t col;
    if (val < 25)      col = COL_RED;
    else if (val < 45) col = COL_ORANGE;
    else if (val < 55) col = COL_YELLOW;
    else if (val < 75) col = 0x7BED9F;
    else               col = COL_GREEN;
    ui_set_color_safe(s_fg_label, col);
}
