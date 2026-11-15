#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <time.h>
#include "screen_calendar.h"
#include "ui_common.h"

// Table: TIME | EVENT | PREV | EST | ACT   (6 visible rows)
#define CAL_ROWS 6
static const lv_coord_t X0      = 20;
static const lv_coord_t COL_T   = 70;
static const lv_coord_t COL_NUM = 90;
static const lv_coord_t TABLE_W = SCREEN_WIDTH - 2 * X0;                   // 780
static const lv_coord_t COL_EV  = TABLE_W - COL_T - 3 * COL_NUM;          // 440
static const lv_coord_t HEAD_Y  = 12;
static const lv_coord_t ROW_Y0  = 38;
static const lv_coord_t ROW_H   = 38;

struct Row {
    lv_obj_t* dot;
    lv_obj_t* time;
    lv_obj_t* name;
    lv_obj_t* prev;
    lv_obj_t* est;
    lv_obj_t* act;
};
static Row       s_rows[CAL_ROWS];
static lv_obj_t* s_empty = NULL;

static lv_obj_t* num_cell(lv_obj_t* p, lv_coord_t x, lv_coord_t y, uint32_t col) {
    lv_obj_t* l = ui_label(p, "", col, &font_reg_14);
    lv_obj_set_width(l, COL_NUM);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(l, x, y);
    return l;
}

static lv_obj_t* head_cell(lv_obj_t* p, const char* t, lv_coord_t x, lv_coord_t w, bool right) {
    lv_obj_t* l = ui_caps_label(p, t, COL_LABEL);
    lv_obj_set_width(l, w);
    if (right) lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(l, x, HEAD_Y);
    return l;
}

lv_obj_t* screen_calendar_create() {
    lv_obj_t* scr;
    lv_obj_t* cont = ui_screen_create(&scr);

    const lv_coord_t x_ev = X0 + COL_T, x_prev = x_ev + COL_EV,
                     x_est = x_prev + COL_NUM, x_act = x_est + COL_NUM;

    head_cell(cont, "TIME", X0, COL_T, false);
    head_cell(cont, "EVENT", x_ev, COL_EV, false);
    head_cell(cont, "PREV", x_prev, COL_NUM, true);
    head_cell(cont, "EST", x_est, COL_NUM, true);
    head_cell(cont, "ACT", x_act, COL_NUM, true);
    ui_hline(cont, X0, ROW_Y0 - 6, TABLE_W, COL_GRID);

    for (int i = 0; i < CAL_ROWS; i++) {
        lv_coord_t y = ROW_Y0 + i * ROW_H;
        lv_coord_t ty = y + (ROW_H - 16) / 2 - 3;

        s_rows[i].dot = ui_dot(cont, 6, COL_UP);
        lv_obj_set_pos(s_rows[i].dot, X0 - 12, ty + 5);
        lv_obj_add_flag(s_rows[i].dot, LV_OBJ_FLAG_HIDDEN);

        s_rows[i].time = ui_label(cont, "", COL_SYMBOL, &font_reg_14);
        lv_obj_set_pos(s_rows[i].time, X0, ty);

        s_rows[i].name = ui_label(cont, "", COL_TEXT, &font_reg_14);
        lv_obj_set_width(s_rows[i].name, COL_EV - 16);
        lv_label_set_long_mode(s_rows[i].name, LV_LABEL_LONG_DOT);
        lv_obj_set_pos(s_rows[i].name, x_ev, ty);

        s_rows[i].prev = num_cell(cont, x_prev, ty, COL_LABEL);
        s_rows[i].est  = num_cell(cont, x_est, ty, COL_LABEL);
        s_rows[i].act  = num_cell(cont, x_act, ty, COL_DIM);

        if (i < CAL_ROWS - 1) ui_hline(cont, X0, y + ROW_H - 4, TABLE_W, COL_TRACK);
    }

    s_empty = ui_caps_label(cont, "NO HIGH-IMPACT EVENTS TODAY", COL_DIM);
    lv_obj_align(s_empty, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(s_empty, LV_OBJ_FLAG_HIDDEN);

    if (DBG) Serial.println("[ScrCal] Created");
    return scr;
}

static void fmt_num(char* buf, size_t sz, float v, bool present) {
    if (!present) snprintf(buf, sz, "--");
    else          snprintf(buf, sz, "%.2f", v);
}

void screen_calendar_update(const CalendarEvent* events, int count) {
    time_t now = time(NULL);
    // placeholder events (fetch failed / none today) have timestamp == 0
    bool empty = (count == 0) || (count == 1 && events[0].timestamp == 0);
    if (empty) lv_obj_clear_flag(s_empty, LV_OBJ_FLAG_HIDDEN);
    else       lv_obj_add_flag(s_empty, LV_OBJ_FLAG_HIDDEN);

    for (int i = 0; i < CAL_ROWS; i++) {
        Row& r = s_rows[i];
        if (empty || i >= count) {
            ui_label_set_text_safe(r.time, "");
            ui_label_set_text_safe(r.name, "");
            ui_label_set_text_safe(r.prev, "");
            ui_label_set_text_safe(r.est, "");
            ui_label_set_text_safe(r.act, "");
            lv_obj_add_flag(r.dot, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        const CalendarEvent& e = events[i];
        char buf[20];
        ui_label_set_text_safe(r.time, e.time_str);
        ui_label_set_text_safe(r.name, e.name);
        fmt_num(buf, sizeof(buf), e.previous, e.previous != 0);
        ui_label_set_text_safe(r.prev, buf);
        fmt_num(buf, sizeof(buf), e.estimate, e.estimate != 0);
        ui_label_set_text_safe(r.est, buf);
        fmt_num(buf, sizeof(buf), e.actual, e.has_actual);
        ui_label_set_text_safe(r.act, buf);
        if (e.has_actual && e.estimate != 0)
            ui_set_color_safe(r.act, e.actual >= e.estimate ? COL_UP : COL_DOWN);
        else
            ui_set_color_safe(r.act, e.has_actual ? COL_VALUE : COL_DIM);

        bool live = false;
        if (e.timestamp > 0 && now > 1700000000) {
            long diff = (long)(now - (time_t)e.timestamp);
            live = (diff >= -300 && diff <= 300);
        }
        if (live) lv_obj_clear_flag(r.dot, LV_OBJ_FLAG_HIDDEN);
        else      lv_obj_add_flag(r.dot, LV_OBJ_FLAG_HIDDEN);
    }
}
