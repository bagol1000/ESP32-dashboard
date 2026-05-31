#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <time.h>
#include "screen_calendar.h"
#include "ui_common.h"

#define CAL_ROWS MAX_CAL_EVENTS

static lv_obj_t* s_ev[CAL_ROWS][5];
static lv_obj_t* s_live_dots[CAL_ROWS];

lv_obj_t* screen_calendar_create() {
    lv_obj_t* scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    lv_obj_t* cont = lv_obj_create(scr);
    lv_obj_set_size(cont, CONTENT_W, CONTENT_H);
    lv_obj_align(cont, LV_ALIGN_TOP_LEFT, 0, CONTENT_Y);
    ui_style_panel(cont);
    lv_obj_set_style_pad_left(cont, 10, 0);
    lv_obj_set_style_pad_top(cont, 5, 0);

    ui_label(cont, "ECONOMIC CALENDAR", COL_TEXT2, NULL);
    lv_obj_t* sub = ui_label(cont, "US HIGH IMPACT", COL_RED, NULL);
    lv_obj_align(sub, LV_ALIGN_TOP_LEFT, 0, 18);

    const int START_Y = 40;
    const int CARD_H  = 88;
    const int CARD_W  = 295;  // 320 - 2*10 padding - margin

    for (int i = 0; i < CAL_ROWS; i++) {
        int y = START_Y + i * CARD_H;

        s_live_dots[i] = lv_obj_create(cont);
        lv_obj_set_size(s_live_dots[i], 6, 6);
        lv_obj_set_style_radius(s_live_dots[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(s_live_dots[i], lv_color_hex(COL_GREEN), 0);
        lv_obj_set_style_bg_opa(s_live_dots[i], LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(s_live_dots[i], 0, 0);
        lv_obj_align(s_live_dots[i], LV_ALIGN_TOP_LEFT, 0, y + 5);
        lv_obj_add_flag(s_live_dots[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_live_dots[i], LV_OBJ_FLAG_SCROLLABLE);

        s_ev[i][0] = ui_label(cont, "", COL_ACCENT, NULL);
        lv_obj_align(s_ev[i][0], LV_ALIGN_TOP_LEFT, 12, y);

        s_ev[i][1] = ui_label(cont, "", COL_TEXT, NULL);
        lv_obj_align(s_ev[i][1], LV_ALIGN_TOP_LEFT, 55, y);
        lv_obj_set_width(s_ev[i][1], 240);
        lv_label_set_long_mode(s_ev[i][1], LV_LABEL_LONG_DOT);

        s_ev[i][2] = ui_label(cont, "", COL_TEXT2, NULL);
        lv_obj_align(s_ev[i][2], LV_ALIGN_TOP_LEFT, 12, y + 22);

        s_ev[i][3] = ui_label(cont, "", COL_TEXT2, NULL);
        lv_obj_align(s_ev[i][3], LV_ALIGN_TOP_LEFT, 110, y + 22);

        s_ev[i][4] = ui_label(cont, "", COL_ACCENT, NULL);
        lv_obj_align(s_ev[i][4], LV_ALIGN_TOP_LEFT, 210, y + 22);

        if (i < CAL_ROWS - 1) {
            lv_obj_t* div = lv_obj_create(cont);
            lv_obj_set_size(div, CARD_W, 1);
            lv_obj_align(div, LV_ALIGN_TOP_LEFT, 0, y + CARD_H - 5);
            lv_obj_set_style_bg_color(div, lv_color_hex(COL_DIV), 0);
            lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(div, 0, 0);
            lv_obj_clear_flag(div, LV_OBJ_FLAG_SCROLLABLE);
        }
    }

    if (DBG) Serial.println("[ScrCal] Created");
    return scr;
}

void screen_calendar_update(const CalendarEvent* events, int count) {
    time_t now = time(NULL);

    for (int i = 0; i < CAL_ROWS; i++) {
        if (i < count) {
            ui_label_set_text_safe(s_ev[i][0], events[i].time_str);
            ui_label_set_text_safe(s_ev[i][1], events[i].name);

            char buf[20];
            if (events[i].previous != 0) {
                snprintf(buf, sizeof(buf), "Prev: %.2f", events[i].previous);
                ui_label_set_text_safe(s_ev[i][2], buf);
            } else {
                ui_label_set_text_safe(s_ev[i][2], "Prev: --");
            }

            if (events[i].estimate != 0) {
                snprintf(buf, sizeof(buf), "Est: %.2f", events[i].estimate);
                ui_label_set_text_safe(s_ev[i][3], buf);
            } else {
                ui_label_set_text_safe(s_ev[i][3], "Est: --");
            }

            if (events[i].has_actual) {
                snprintf(buf, sizeof(buf), "Act: %.2f", events[i].actual);
                ui_label_set_text_safe(s_ev[i][4], buf);
                if (events[i].estimate != 0) {
                    uint32_t c = (events[i].actual >= events[i].estimate) ? COL_GREEN : COL_RED;
                    ui_set_color_safe(s_ev[i][4], c);
                }
            } else {
                ui_label_set_text_safe(s_ev[i][4], "Act: --");
                ui_set_color_safe(s_ev[i][4], COL_DIM);
            }

            bool live = false;
            if (events[i].timestamp > 0 && now > 1700000000) {
                long diff = (long)(now - events[i].timestamp);
                live = (diff >= -300 && diff <= 300);
            }
            if (live) lv_obj_clear_flag(s_live_dots[i], LV_OBJ_FLAG_HIDDEN);
            else      lv_obj_add_flag(s_live_dots[i], LV_OBJ_FLAG_HIDDEN);

        } else {
            ui_label_set_text_safe(s_ev[i][0], "");
            ui_label_set_text_safe(s_ev[i][1], "");
            ui_label_set_text_safe(s_ev[i][2], "");
            ui_label_set_text_safe(s_ev[i][3], "");
            ui_label_set_text_safe(s_ev[i][4], "");
            lv_obj_add_flag(s_live_dots[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}
