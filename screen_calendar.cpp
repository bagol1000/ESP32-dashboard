#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <time.h>
#include "screen_calendar.h"
#include "ui_common.h"

// Table: TIME | impact + EVENT (+ countdown pill on next) | FORECAST | PREVIOUS
// 6 visible rows inside CONTENT_H = 276 (today's events, or upcoming this week fallback)
#define CAL_ROWS 6
static const lv_coord_t CARD_X     = 16;
static const lv_coord_t CARD_W     = SCREEN_WIDTH - 2 * CARD_X;        // 788 (x = 16..804)
static const lv_coord_t X0         = CARD_X + 12;                      // 28
static const lv_coord_t COL_T      = 100;                              // fits "WED 14:30"
static const lv_coord_t COL_NUM    = 104;                              // FORECAST / PREVIOUS
static const lv_coord_t X_PREV     = CARD_X + CARD_W - 12 - COL_NUM;   // 688
static const lv_coord_t X_EST      = X_PREV - COL_NUM - 8;             // 576
static const lv_coord_t X_EV       = X0 + COL_T;                       // 128
static const lv_coord_t EV_RIGHT   = X_EST - 10;                       // 566
static const lv_coord_t PIPS_W     = 34;                               // 3 impact pips
static const lv_coord_t NAME_W_MAX = EV_RIGHT - (X_EV + PIPS_W);       // 404
static const lv_coord_t HEAD_Y     = 8;
static const lv_coord_t ROW_Y0     = 36;
static const lv_coord_t ROW_H      = 38;

static const char* const DAY_ABBR[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };

struct Row {
    lv_obj_t* bg;        // full-width highlight card for the next upcoming event
    lv_obj_t* accent;    // 4 px left vertical accent bar on the next row
    lv_obj_t* time;
    lv_obj_t* pip[3];    // impact: 2 lit = medium, 3 lit = high
    lv_obj_t* name;
    UiPill    cd;        // live countdown pill shown on the next upcoming row
    lv_obj_t* est;
    lv_obj_t* prev;
    lv_obj_t* sep;       // 2 px subtle divider below row (rows 0..CAL_ROWS-2)
};
static Row       s_rows[CAL_ROWS];
static lv_obj_t* s_msg = NULL;

static lv_obj_t* num_cell(lv_obj_t* p, lv_coord_t x, lv_coord_t y) {
    lv_obj_t* l = ui_label(p, "", COL_VALUE, &font_med_16);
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

static void set_bg_col(lv_obj_t* o, lv_color_t col) {
    if (lv_obj_get_style_bg_color(o, 0).full != col.full) lv_obj_set_style_bg_color(o, col, 0);
}

static void set_hidden(lv_obj_t* o, bool hidden) {
    if (!o) return;
    if (hidden) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    else        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void fmt_countdown(char* buf, size_t sz, long diff_sec) {
    if (diff_sec <= 60) {
        snprintf(buf, sz, "NOW");
    } else if (diff_sec < 3600) {
        int m = (int)((diff_sec + 30) / 60);
        snprintf(buf, sz, "IN %dM", m);
    } else if (diff_sec < 86400) {
        int h = (int)(diff_sec / 3600);
        int m = (int)((diff_sec % 3600) / 60);
        if (m > 0) snprintf(buf, sz, "IN %dH %dM", h, m);
        else       snprintf(buf, sz, "IN %dH", h);
    } else {
        int d = (int)(diff_sec / 86400);
        int h = (int)((diff_sec % 86400) / 3600);
        if (h > 0) snprintf(buf, sz, "IN %dD %dH", d, h);
        else       snprintf(buf, sz, "IN %dD", d);
    }
}

lv_obj_t* screen_calendar_create() {
    lv_obj_t* scr;
    lv_obj_t* cont = ui_screen_create(&scr);

    head_cell(cont, "TIME",     X0,            COL_T,      false);
    head_cell(cont, "EVENT",    X_EV + PIPS_W, NAME_W_MAX, false);
    head_cell(cont, "FORECAST", X_EST,         COL_NUM,    true);
    head_cell(cont, "PREVIOUS", X_PREV,        COL_NUM,    true);
    ui_hline(cont, CARD_X, 29, CARD_W, COL_DIV);

    const lv_coord_t cd_right_ofs = -(SCREEN_WIDTH - EV_RIGHT);

    for (int i = 0; i < CAL_ROWS; i++) {
        Row& r = s_rows[i];
        const lv_coord_t y  = ROW_Y0 + i * ROW_H;
        const lv_coord_t ty = y + 9;

        // Full-width row background card (COL_BG normally, COL_SURFACE_HI for next event)
        r.bg = ui_panel(cont, CARD_X, y + 1, CARD_W, ROW_H - 4);
        lv_obj_set_style_bg_color(r.bg, lv_color_hex(COL_BG), 0);
        lv_obj_set_style_bg_opa(r.bg, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(r.bg, 5, 0);

        // 4 px left vertical accent bar on the next upcoming event
        r.accent = ui_panel(cont, CARD_X, y + 4, 4, ROW_H - 10);
        lv_obj_set_style_bg_color(r.accent, lv_color_hex(COL_UP), 0);
        lv_obj_set_style_bg_opa(r.accent, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(r.accent, 2, 0);
        lv_obj_add_flag(r.accent, LV_OBJ_FLAG_HIDDEN);

        r.time = ui_label(cont, "", COL_SYMBOL, &font_med_16);
        lv_obj_set_pos(r.time, X0, ty);

        for (int k = 0; k < 3; k++) {
            r.pip[k] = ui_panel(cont, X_EV + k * 9, y + 12, 6, 12);
            lv_obj_set_style_bg_color(r.pip[k], lv_color_hex(COL_FAINT), 0);
            lv_obj_set_style_bg_opa(r.pip[k], LV_OPA_COVER, 0);
            lv_obj_set_style_radius(r.pip[k], 2, 0);
        }

        r.name = ui_label(cont, "", COL_TEXT, &font_med_16);
        lv_obj_set_width(r.name, NAME_W_MAX);
        lv_label_set_long_mode(r.name, LV_LABEL_LONG_DOT);
        lv_obj_set_pos(r.name, X_EV + PIPS_W, ty);

        r.cd = ui_pill_create(cont, "", COL_UP, COL_UP_BG, FONT_LABEL, 7, 2);
        lv_obj_align(r.cd.box, LV_ALIGN_TOP_RIGHT, cd_right_ofs, y + 8);
        lv_obj_add_flag(r.cd.box, LV_OBJ_FLAG_HIDDEN);

        r.est  = num_cell(cont, X_EST,  ty);
        r.prev = num_cell(cont, X_PREV, ty);

        r.sep = (i < CAL_ROWS - 1)
            ? ui_hline(cont, CARD_X + 12, y + ROW_H - 2, CARD_W - 24, COL_TRACK)
            : NULL;
    }

    s_msg = ui_label(cont, "LOADING CALENDAR", COL_VALUE, &font_med_18);
    lv_obj_set_style_text_letter_space(s_msg, 2, 0);
    lv_obj_align(s_msg, LV_ALIGN_CENTER, 0, 8);

    screen_calendar_update(NULL, 0, CAL_LOADING);
    if (DBG) Serial.println("[ScrCal] Created");
    return scr;
}

static bool same_local_day(time_t a, const struct tm& day) {
    struct tm t;
    localtime_r(&a, &t);
    return t.tm_year == day.tm_year && t.tm_yday == day.tm_yday;
}

int screen_calendar_update(const CalendarEvent* events, int count, CalendarState state) {
    if (!s_msg) return 0;
    const time_t now = time(NULL);
    const bool have_time = now > 1700000000;

    // Collect today's events (local date); list is sorted by time
    int shown[MAX_CAL_EVENTS];
    int n = 0;
    bool week_mode = false;

    if (state == CAL_OK && have_time && events) {
        struct tm day;
        localtime_r(&now, &day);
        for (int i = 0; i < count && n < MAX_CAL_EVENTS; i++) {
            if (same_local_day((time_t)events[i].timestamp, day)) shown[n++] = i;
        }

        // Weekly fallback when today has 0 events: show up to CAL_ROWS upcoming this week
        if (n == 0) {
            for (int i = 0; i < count && n < CAL_ROWS; i++) {
                if ((time_t)events[i].timestamp >= now - 300) shown[n++] = i;
            }
            if (n > 0) week_mode = true;
        }

        if (week_mode) ui_set_screen_badge(SCR_CALENDAR, "US \xC2\xB7 THIS WEEK", COL_LABEL);
        else           ui_set_screen_badge(SCR_CALENDAR, "US \xC2\xB7 MED + HIGH", COL_YELLOW);
    }

    // Next upcoming event (5 min grace so a release that is just out stays highlighted)
    int next = -1;
    for (int i = 0; i < n; i++) {
        if ((time_t)events[shown[i]].timestamp >= now - 300) { next = i; break; }
    }

    // More events than rows: start one row above the upcoming one, never leave empty rows
    int first = 0;
    if (n > CAL_ROWS) {
        first = (next < 0) ? n - CAL_ROWS : next - 1;
        if (first > n - CAL_ROWS) first = n - CAL_ROWS;
        if (first < 0) first = 0;
    }

    const char* msg = NULL;
    if (state == CAL_LOADING || (state == CAL_OK && !have_time)) msg = "LOADING CALENDAR";
    else if (state == CAL_FAILED)                                msg = "CALENDAR DATA UNAVAILABLE";
    else if (n == 0)                                             msg = "NO UPCOMING US EVENTS";
    if (msg) {
        ui_label_set_text_safe(s_msg, msg);
        lv_obj_align(s_msg, LV_ALIGN_CENTER, 0, 8);
    }
    set_hidden(s_msg, msg == NULL);

    const lv_color_t col_bg_def = lv_color_hex(COL_BG);
    const lv_color_t col_bg_hi  = lv_color_hex(COL_SURFACE_HI);
    const lv_color_t col_faint  = lv_color_hex(COL_FAINT);

    for (int i = 0; i < CAL_ROWS; i++) {
        Row& r = s_rows[i];
        const int  k       = first + i;
        const bool used    = k < n;
        const bool is_next = used && (k == next);
        const bool next_below = (k + 1 < n) && ((k + 1) == next);

        set_bg_col(r.bg, is_next ? col_bg_hi : col_bg_def);
        set_hidden(r.accent, !is_next);
        set_hidden(r.cd.box, !is_next);
        for (int p = 0; p < 3; p++) set_hidden(r.pip[p], !used);
        if (r.sep) set_hidden(r.sep, !(used && (k + 1 < n) && !is_next && !next_below));

        if (!used) {
            ui_label_set_text_safe(r.time, "");
            ui_label_set_text_safe(r.name, "");
            ui_label_set_text_safe(r.est,  "");
            ui_label_set_text_safe(r.prev, "");
            continue;
        }

        const CalendarEvent& e = events[shown[k]];
        const bool past = (time_t)e.timestamp < now - 300;
        const bool high = e.impact >= IMPACT_HIGH;

        char buf[16];
        const time_t ts = (time_t)e.timestamp;
        struct tm lt;
        localtime_r(&ts, &lt);
        if (week_mode) {
            const int wday = (lt.tm_wday >= 0 && lt.tm_wday < 7) ? lt.tm_wday : 0;
            snprintf(buf, sizeof(buf), "%s %02d:%02d", DAY_ABBR[wday], lt.tm_hour, lt.tm_min);
        } else {
            snprintf(buf, sizeof(buf), "%02d:%02d", lt.tm_hour, lt.tm_min);
        }
        ui_label_set_text_safe(r.time, buf);
        ui_label_set_text_safe(r.name, e.name);
        ui_label_set_text_safe(r.est,  e.forecast[0] ? e.forecast : "--");
        ui_label_set_text_safe(r.prev, e.previous[0] ? e.previous : "--");

        if (is_next) {
            const uint32_t acc_col = high ? COL_ORANGE    : COL_UP;
            const uint32_t cd_bg   = high ? COL_ORANGE_BG : COL_UP_BG;
            set_bg_col(r.accent, lv_color_hex(acc_col));

            fmt_countdown(buf, sizeof(buf), (long)(ts - now));
            ui_pill_set(r.cd, buf, acc_col, cd_bg);
            lv_obj_update_layout(r.cd.box);
            lv_coord_t name_w = NAME_W_MAX - lv_obj_get_width(r.cd.box) - 10;
            if (name_w < 160) name_w = 160;
            if (lv_obj_get_width(r.name) != name_w) lv_obj_set_width(r.name, name_w);
        } else {
            if (lv_obj_get_width(r.name) != NAME_W_MAX) lv_obj_set_width(r.name, NAME_W_MAX);
        }

        // Past events are dimmed; upcoming events are bright
        ui_set_color_safe(r.time, past ? COL_DIM : (is_next ? COL_WHITE : COL_TEXT));
        ui_set_color_safe(r.name, past ? COL_DIM : (is_next ? COL_WHITE : COL_TEXT));
        ui_set_color_safe(r.est,  past ? COL_DIM : COL_VALUE);
        ui_set_color_safe(r.prev, past ? COL_DIM : COL_VALUE);

        // Impact pips: pre-mixed dimmed color for past events (LV_OPA_COVER only)
        const uint32_t lit_hex = high ? COL_ORANGE : COL_YELLOW;
        const int      lit_n   = high ? 3 : 2;
        const lv_color_t lit_col = past
            ? lv_color_mix(lv_color_hex(lit_hex), col_bg_def, LV_OPA_30)
            : lv_color_hex(lit_hex);
        for (int p = 0; p < 3; p++) set_bg_col(r.pip[p], p < lit_n ? lit_col : col_faint);
    }

    return n;
}
