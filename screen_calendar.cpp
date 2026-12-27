#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <time.h>
#include "screen_calendar.h"
#include "market_hours.h"
#include "ui_common.h"
#include "ui_std.h"

// Redesigned Standard Economic Calendar (finboard-handoff/prototyp/Lcd.dc.html):
// Full-bleed 820 x 306 canvas with 4 equal 74 px rows (y = 6..302), 2 px bottom dividers
// on rows 0..2, inline red macro-alert row highlight (#D8200F), weekly fallback when today
// has 0 events, and minimal centered Polish empty/loading/error state.

#define CAL_ROWS 4

static const lv_coord_t ROW_Y0     = 6;
static const lv_coord_t ROW_H      = 74;
static const lv_coord_t TEXT_Y     = 17;   // vertically centered for STD_FONT_32 (line_height = 39)
static const lv_coord_t COL_TIME_X = 28;
static const lv_coord_t COL_TIME_W = 136;
static const lv_coord_t COL_NAME_X = 170;
static const lv_coord_t COL_NAME_W = 380;
static const lv_coord_t COL_FCST_X = 558;
static const lv_coord_t COL_FCST_W = 154;
static const lv_coord_t COL_IMP_X  = 732;  // 3 x 16 px + 2 x 6 px = 60 px -> right edge 792 (pad 28)
static const lv_coord_t IMP_SZ     = 16;
static const lv_coord_t IMP_GAP    = 6;
static const lv_coord_t IMP_Y      = 28;

static const uint32_t   ALERT_RED_BG   = 0xD8200FU;
static const uint32_t   ALERT_WHITE    = 0xFFFFFFU;
static const uint32_t   ALERT_IMP_DIM  = 0xE8796FU;  // rgba(255,255,255,0.4) pre-mixed over #D8200F

static const char* const DAY_ABBR_PL[7] = {
    "ND", "PN", "WT", "\xC5\x9AR", "CZ", "PT", "SB"
};

struct CalRow {
    StdRow    row;
    lv_obj_t* time;
    lv_obj_t* name;
    lv_obj_t* fcst;
    lv_obj_t* sq[3];
};

static CalRow        s_rows[CAL_ROWS];
static StdEmptyState s_empty = {NULL, NULL, NULL};

static void set_hidden(lv_obj_t* o, bool hidden) {
    if (!o) return;
    if (hidden) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    else        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static bool same_local_day(time_t a, const struct tm& day) {
    struct tm t;
    localtime_r(&a, &t);
    return t.tm_year == day.tm_year && t.tm_yday == day.tm_yday;
}

// Formats ForexFactory forecast strings with Polish decimal comma and Unicode minus
// (e.g. "3.50%" -> "3,50%", "-0.2%" -> "−0,2%", "199K" -> "199K", "" -> "").
static void fmt_forecast_pl(char* dst, size_t sz, const char* src) {
    if (!dst || sz == 0) return;
    dst[0] = '\0';
    if (!src || !src[0]) return;

    size_t w = 0;
    const size_t len = strlen(src);
    for (size_t i = 0; i < len && w + 1 < sz; i++) {
        const char ch = src[i];
        if (i == 0 && ch == '-') {
            if (w + 3 < sz) {
                dst[w++] = '\xE2';
                dst[w++] = '\x88';
                dst[w++] = '\x92';
            }
        } else if (ch == '.' && i > 0 && i + 1 < len &&
                   src[i - 1] >= '0' && src[i - 1] <= '9' &&
                   src[i + 1] >= '0' && src[i + 1] <= '9') {
            dst[w++] = ',';
        } else {
            dst[w++] = ch;
        }
    }
    dst[w] = '\0';
}

static void fmt_alert_countdown(char* buf, size_t sz, long diff_sec) {
    if (diff_sec <= 60) {
        snprintf(buf, sz, "TERAZ");
    } else {
        int mins = (int)((diff_sec + 30) / 60);
        if (mins < 1) mins = 1;
        snprintf(buf, sz, "za %d min", mins);
    }
}

static void update_empty_state(CalendarState state, bool have_time, time_t now) {
    if (state == CAL_LOADING || (state == CAL_OK && !have_time)) {
        std_empty_set(s_empty,
                      "\xC5\x81" "adowanie kalendarza...",
                      "Pobieranie harmonogramu makro z USA",
                      COL_MUTE);
        return;
    }

    if (state == CAL_FAILED) {
        std_empty_set(s_empty,
                      "B\xC5\x82\xC4\x85" "d pobierania kalendarza",
                      "Ponowna pr\xC3\xB3" "ba za 5 min",
                      COL_DOWN);
        return;
    }

    const char* sub = "Brak danych US o \xC5\x9Brednim i wysokim wp\xC5\x82ywie";
    if (have_time) {
        switch (market_session(MKT_US, now)) {
            case SES_OPEN:
                sub = "Brak danych US o \xC5\x9Brednim i wysokim wp\xC5\x82ywie " STD_MDOT " Sesja US otwarta";
                break;
            case SES_PRE:
                sub = "Brak danych US o \xC5\x9Brednim i wysokim wp\xC5\x82ywie " STD_MDOT " Pre-market US";
                break;
            case SES_AFTER:
                sub = "Brak danych US o \xC5\x9Brednim i wysokim wp\xC5\x82ywie " STD_MDOT " After-hours US";
                break;
            default:
                sub = "Brak danych US o \xC5\x9Brednim i wysokim wp\xC5\x82ywie " STD_MDOT " Rynek US zamkni\xC4\x99ty";
                break;
        }
    }
    std_empty_set(s_empty, "Brak wydarze\xC5\x84 makro", sub, COL_MUTE);
}

lv_obj_t* screen_calendar_create() {
    lv_obj_t* scr = NULL;
    lv_obj_t* safe = std_screen_create(&scr, COL_BG);
    std_screen_mark_fullbleed(SCR_CALENDAR, true);

    memset(s_rows, 0, sizeof(s_rows));

    for (int i = 0; i < CAL_ROWS; i++) {
        CalRow& r = s_rows[i];
        const lv_coord_t y = ROW_Y0 + i * ROW_H;
        r.row = std_row_create(safe, 0, y, STD_SCREEN_W, ROW_H, i < CAL_ROWS - 1);
        lv_obj_set_style_bg_opa(r.row.root, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(r.row.root, lv_color_hex(COL_BG), 0);

        r.time = std_label(r.row.root, "", COL_ACCENT, STD_FONT_32);
        lv_obj_set_pos(r.time, COL_TIME_X, TEXT_Y);
        lv_obj_set_size(r.time, COL_TIME_W, 39);
        lv_label_set_long_mode(r.time, LV_LABEL_LONG_CLIP);

        r.name = std_label(r.row.root, "", COL_TEXT, STD_FONT_32);
        lv_obj_set_pos(r.name, COL_NAME_X, TEXT_Y);
        lv_obj_set_size(r.name, COL_NAME_W, 39);
        lv_label_set_long_mode(r.name, LV_LABEL_LONG_DOT);

        r.fcst = std_label(r.row.root, "", COL_MUTE, STD_FONT_32);
        lv_obj_set_pos(r.fcst, COL_FCST_X, TEXT_Y);
        lv_obj_set_size(r.fcst, COL_FCST_W, 39);
        lv_obj_set_style_text_align(r.fcst, LV_TEXT_ALIGN_RIGHT, 0);
        lv_label_set_long_mode(r.fcst, LV_LABEL_LONG_CLIP);

        for (int k = 0; k < 3; k++) {
            const lv_coord_t sx = COL_IMP_X + k * (IMP_SZ + IMP_GAP);
            r.sq[k] = std_box(r.row.root, sx, IMP_Y, IMP_SZ, IMP_SZ, COL_LINE, 0);
        }
    }

    s_empty = std_empty_create(safe, STD_SCREEN_W, STD_CONTENT_H,
                               "\xC5\x81" "adowanie kalendarza...",
                               "Pobieranie harmonogramu makro z USA");
    if (s_empty.sub) lv_obj_set_width(s_empty.sub, STD_SCREEN_W - 64);

    screen_calendar_update(NULL, 0, CAL_LOADING, false);
    if (DBG) Serial.println("[ScrCal] Created (Standard Lcd.dc.html)");
    return scr;
}

int screen_calendar_update(const CalendarEvent* events, int count, CalendarState state, bool alert_red) {
    if (!s_empty.root) return 0;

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
    }

    // Next upcoming event (5-minute grace window) & alert-eligible event (respects cal_alert_high_only)
    int next_idx  = -1;
    int alert_idx = -1;
    for (int i = 0; i < n; i++) {
        if ((time_t)events[shown[i]].timestamp >= now - 300) {
            if (next_idx < 0) next_idx = i;
            if (alert_idx < 0 && (!g_ui_cfg.cal_alert_high_only || events[shown[i]].impact >= 3)) {
                alert_idx = i;
            }
        }
    }
    if (alert_idx < 0) alert_idx = next_idx;

    // Sliding 4-row window: 1 past event for context above upcoming events, no empty trailing rows
    int first = 0;
    if (n > CAL_ROWS) {
        first = (next_idx < 0) ? (n - CAL_ROWS) : (next_idx - 1);
        if (first > n - CAL_ROWS) first = n - CAL_ROWS;
        if (first < 0) first = 0;
    }

    const bool is_empty = (state == CAL_LOADING || state == CAL_FAILED || !have_time || n == 0);
    set_hidden(s_empty.root, !is_empty);

    if (is_empty) {
        update_empty_state(state, have_time, now);
        for (int i = 0; i < CAL_ROWS; i++) set_hidden(s_rows[i].row.root, true);
        return 0;
    }

    for (int i = 0; i < CAL_ROWS; i++) {
        CalRow& r = s_rows[i];
        const int  k           = first + i;
        const bool used        = (k < n);
        const bool is_alert    = used && (k == alert_idx) && alert_red;
        const bool alert_below = used && (k + 1 < n) && ((k + 1) == alert_idx) && alert_red;

        set_hidden(r.row.root, !used);
        if (!used) continue;

        ui_set_bg_color_safe(r.row.root, is_alert ? ALERT_RED_BG : COL_BG);
        if (r.row.div) {
            const bool show_div = (k + 1 < n) && !is_alert && !alert_below;
            set_hidden(r.row.div, !show_div);
        }

        const CalendarEvent& e = events[shown[k]];
        const time_t ts = (time_t)e.timestamp;
        const bool past = ts < now - 300;

        struct tm lt;
        localtime_r(&ts, &lt);
        char tbuf[20];
        const bool is12 = (g_ui_cfg.time_fmt_12h != 0);
        const lv_font_t* tf = (week_mode || is12) ? STD_FONT_28 : STD_FONT_32;
        if (lv_obj_get_style_text_font(r.time, 0) != tf) {
            lv_obj_set_style_text_font(r.time, tf, 0);
            lv_obj_set_y(r.time, (week_mode || is12) ? (TEXT_Y + 3) : TEXT_Y);
        }
        if (week_mode) {
            const int wday = (lt.tm_wday >= 0 && lt.tm_wday < 7) ? lt.tm_wday : 0;
            if (is12) {
                int h12 = lt.tm_hour % 12;
                if (h12 == 0) h12 = 12;
                snprintf(tbuf, sizeof(tbuf), "%s %d:%02d%c", DAY_ABBR_PL[wday], h12, lt.tm_min, lt.tm_hour >= 12 ? 'p' : 'a');
            } else {
                snprintf(tbuf, sizeof(tbuf), "%s %02d:%02d", DAY_ABBR_PL[wday], lt.tm_hour, lt.tm_min);
            }
        } else {
            std_fmt_time(tbuf, sizeof(tbuf), lt.tm_hour, lt.tm_min, is12);
        }
        ui_label_set_text_safe(r.time, tbuf);
        ui_label_set_text_safe(r.name, e.name);

        char fbuf[24];
        if (is_alert) {
            fmt_alert_countdown(fbuf, sizeof(fbuf), (long)(ts - now));
        } else {
            fmt_forecast_pl(fbuf, sizeof(fbuf), e.forecast);
        }
        ui_label_set_text_safe(r.fcst, fbuf);

        if (is_alert) {
            ui_set_color_safe(r.time, ALERT_WHITE);
            ui_set_color_safe(r.name, ALERT_WHITE);
            ui_set_color_safe(r.fcst, ALERT_WHITE);
        } else {
            ui_set_color_safe(r.time, past ? COL_MUTE : COL_ACCENT);
            ui_set_color_safe(r.name, past ? COL_MUTE : COL_TEXT);
            ui_set_color_safe(r.fcst, COL_MUTE);
        }

        const int lit_n = (e.impact >= IMPACT_HIGH) ? 3 : (e.impact == IMPACT_MED ? 2 : 1);
        const uint32_t sq_on  = is_alert ? ALERT_WHITE   : COL_ACCENT;
        const uint32_t sq_off = is_alert ? ALERT_IMP_DIM : COL_LINE;
        for (int p = 0; p < 3; p++) {
            ui_set_bg_color_safe(r.sq[p], (p < lit_n) ? sq_on : sq_off);
        }
    }

    return n;
}
