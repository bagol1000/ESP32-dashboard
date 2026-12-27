#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <time.h>
#include "screen_calendar.h"
#include "market_hours.h"
#include "ui_common.h"

// Table: TIME | impact + EVENT (+ countdown pill on next) | FORECAST | PREVIOUS
// 6 visible rows inside CONTENT_H = 274 (today's events, or upcoming this week fallback).
// When no events are available (empty week / loading / failed), the table headers hide and
// a full-width financial backdrop (subtle grid + candlestick silhouette + trendline) frames
// a crisp central status card with live US market session context.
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
static lv_obj_t* s_head[4]       = {NULL, NULL, NULL, NULL};
static lv_obj_t* s_head_sep      = NULL;

// Empty / loading / failed state UI
static lv_obj_t* s_empty_wrap    = NULL;
static lv_obj_t* s_empty_accent  = NULL;
static UiPill    s_empty_pill    = {NULL, NULL};
static lv_obj_t* s_empty_title   = NULL;
static lv_obj_t* s_empty_sub     = NULL;
static lv_obj_t* s_empty_foot    = NULL;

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

// Custom-drawn financial backdrop for the empty state: subtle 2 px grid, muted candlestick
// silhouette across the full 820x274 area, and a soft ascending trendline.
// All fills are pre-mixed opaque RGB (LV_OPA_COVER, no alpha blending, 2 px horizontal lines).
static void on_empty_bg_draw(lv_event_t* e) {
    lv_obj_t* obj = lv_event_get_target(e);
    lv_draw_ctx_t* draw_ctx = lv_event_get_draw_ctx(e);
    if (!draw_ctx) return;

    lv_area_t area;
    lv_obj_get_coords(obj, &area);
    const lv_coord_t x0 = area.x1;
    const lv_coord_t y0 = area.y1;
    const lv_coord_t w  = lv_area_get_width(&area);
    const lv_coord_t h  = lv_area_get_height(&area);

    const lv_color_t c_bg   = lv_color_hex(COL_BG);
    const lv_color_t c_grid = lv_color_hex(COL_GRID);
    const lv_color_t c_up   = lv_color_mix(lv_color_hex(COL_UP),   c_bg, 56);
    const lv_color_t c_dn   = lv_color_mix(lv_color_hex(COL_DOWN), c_bg, 56);
    const lv_color_t c_line = lv_color_mix(lv_color_hex(COL_EMA),  c_bg, 72);

    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    rd.bg_opa = LV_OPA_COVER;
    rd.border_opa = LV_OPA_TRANSP;
    rd.radius = 0;

    // 1) Subtle background grid (2 px horizontal lines to prevent ST7701 shimmer)
    rd.bg_color = c_grid;
    for (int gy = 54; gy < h - 20; gy += 54) {
        lv_area_t r = { x0, (lv_coord_t)(y0 + gy), (lv_coord_t)(x0 + w - 1), (lv_coord_t)(y0 + gy + 1) };
        lv_draw_rect(draw_ctx, &rd, &r);
    }
    for (int gx = 68; gx < w - 20; gx += 102) {
        lv_area_t r = { (lv_coord_t)(x0 + gx), y0, (lv_coord_t)(x0 + gx), (lv_coord_t)(y0 + h - 1) };
        lv_draw_rect(draw_ctx, &rd, &r);
    }

    // 2) Stylized financial candlestick watermark (22 bars across 820 px: h, l, o, c in 0..100)
    struct GhostBar { uint8_t h, l, o, c; };
    static const GhostBar bars[22] = {
        {38, 12, 18, 30}, {46, 20, 28, 40}, {44, 24, 38, 28}, {52, 26, 30, 46},
        {58, 34, 44, 52}, {55, 36, 50, 40}, {60, 38, 42, 54}, {66, 44, 54, 62},
        {64, 46, 60, 50}, {58, 40, 50, 44}, {62, 42, 46, 56}, {70, 50, 56, 66},
        {74, 54, 66, 58}, {68, 48, 58, 64}, {76, 56, 64, 72}, {82, 60, 72, 64},
        {78, 58, 64, 74}, {86, 64, 72, 82}, {84, 66, 80, 70}, {88, 66, 72, 84},
        {94, 72, 82, 90}, {96, 76, 88, 94}
    };

    const int n = 22;
    const int slot = 36;
    const int ox = (w - n * slot) / 2;
    const int pad_y = 20;
    const int span_y = h - 2 * pad_y;

    auto pct_y = [&](uint8_t v) -> lv_coord_t {
        return (lv_coord_t)(y0 + pad_y + ((100 - (int)v) * span_y) / 100);
    };

    lv_point_t ma_pts[22];
    for (int i = 0; i < n; i++) {
        const GhostBar& b = bars[i];
        const bool up = b.c >= b.o;
        const lv_coord_t cx = (lv_coord_t)(x0 + ox + i * slot + slot / 2);
        const lv_coord_t yh = pct_y(b.h);
        const lv_coord_t yl = pct_y(b.l);
        const lv_coord_t yo = pct_y(b.o);
        const lv_coord_t yc = pct_y(b.c);
        lv_coord_t bt = (yo < yc) ? yo : yc;
        lv_coord_t bb = (yo > yc) ? yo : yc;
        if (bb - bt < 3) bb = bt + 3;

        rd.bg_color = up ? c_up : c_dn;
        // 3 px wick
        lv_area_t wk = { (lv_coord_t)(cx - 1), yh, (lv_coord_t)(cx + 1), yl };
        lv_draw_rect(draw_ctx, &rd, &wk);
        // 11 px rounded body
        rd.radius = 2;
        lv_area_t bd = { (lv_coord_t)(cx - 5), bt, (lv_coord_t)(cx + 5), bb };
        lv_draw_rect(draw_ctx, &rd, &bd);
        rd.radius = 0;

        ma_pts[i].x = cx;
        ma_pts[i].y = (lv_coord_t)((yo + yc) / 2);
    }

    // 3) Subtle 2 px ascending trend line connecting the watermark midpoints
    lv_draw_line_dsc_t ld;
    lv_draw_line_dsc_init(&ld);
    ld.color = c_line;
    ld.width = 2;
    ld.opa = LV_OPA_COVER;
    ld.round_start = 1;
    ld.round_end = 1;
    for (int i = 0; i < n - 1; i++) {
        lv_draw_line(draw_ctx, &ld, &ma_pts[i], &ma_pts[i + 1]);
    }
}

// Crisp mini 3-bar rising candlestick emblem drawn inside the central status card
static void on_emblem_draw(lv_event_t* e) {
    lv_obj_t* obj = lv_event_get_target(e);
    lv_draw_ctx_t* draw_ctx = lv_event_get_draw_ctx(e);
    if (!draw_ctx) return;

    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    const lv_coord_t x0 = a.x1;
    const lv_coord_t y0 = a.y1;

    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    rd.bg_opa = LV_OPA_COVER;
    rd.border_opa = LV_OPA_TRANSP;

    struct MiniBar { lv_coord_t x, wh0, wh1, b0, b1; uint32_t col; };
    const MiniBar mb[3] = {
        { 4,  10, 24, 14, 22, COL_DOWN },
        { 14,  6, 22, 10, 18, COL_UP   },
        { 24,  2, 18,  5, 14, COL_UP   },
    };
    for (int i = 0; i < 3; i++) {
        rd.bg_color = lv_color_hex(mb[i].col);
        rd.radius = 0;
        lv_area_t wk = { (lv_coord_t)(x0 + mb[i].x + 2), (lv_coord_t)(y0 + mb[i].wh0),
                         (lv_coord_t)(x0 + mb[i].x + 2), (lv_coord_t)(y0 + mb[i].wh1) };
        lv_draw_rect(draw_ctx, &rd, &wk);
        rd.radius = 1;
        lv_area_t bd = { (lv_coord_t)(x0 + mb[i].x),     (lv_coord_t)(y0 + mb[i].b0),
                         (lv_coord_t)(x0 + mb[i].x + 4), (lv_coord_t)(y0 + mb[i].b1) };
        lv_draw_rect(draw_ctx, &rd, &bd);
    }
}

static void create_empty_view(lv_obj_t* cont) {
    s_empty_wrap = ui_panel(cont, 0, 0, SCREEN_WIDTH, CONTENT_H);
    lv_obj_add_event_cb(s_empty_wrap, on_empty_bg_draw, LV_EVENT_DRAW_MAIN, NULL);

    // Central elevated status card
    const lv_coord_t cw = 548;
    const lv_coord_t ch = 192;
    const lv_coord_t cx = (SCREEN_WIDTH - cw) / 2;
    const lv_coord_t cy = (CONTENT_H - ch) / 2;

    lv_obj_t* card = ui_panel(s_empty_wrap, cx, cy, cw, ch);
    lv_obj_set_style_bg_color(card, lv_color_hex(COL_SURFACE), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(COL_BORDER), 0);
    lv_obj_set_style_border_width(card, 2, 0);
    lv_obj_set_style_radius(card, 12, 0);
    lv_obj_set_style_clip_corner(card, true, 0);

    // Top 4 px status accent bar
    s_empty_accent = ui_panel(card, 0, 0, cw, 4);
    lv_obj_set_style_bg_color(s_empty_accent, lv_color_hex(COL_UP), 0);
    lv_obj_set_style_bg_opa(s_empty_accent, LV_OPA_COVER, 0);

    // Top row: mini candlestick emblem + status pill, centered via flex row
    lv_obj_t* top_row = ui_panel(card, 16, 18, cw - 32, 30);
    lv_obj_set_flex_flow(top_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(top_row, 10, 0);

    lv_obj_t* emblem = ui_panel(top_row, 0, 0, 32, 26);
    lv_obj_add_event_cb(emblem, on_emblem_draw, LV_EVENT_DRAW_MAIN, NULL);

    s_empty_pill = ui_pill_create(top_row, "US MACRO \xC2\xB7 LOADING", COL_YELLOW, COL_WARN_BG, FONT_LABEL, 10, 3);

    // Prominent 26 px Medium headline
    s_empty_title = ui_label(card, "LOADING CALENDAR", COL_WHITE, &font_med_26);
    lv_obj_set_width(s_empty_title, cw - 32);
    lv_obj_set_style_text_align(s_empty_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_letter_space(s_empty_title, 1, 0);
    lv_obj_set_pos(s_empty_title, 16, 58);

    // Secondary descriptive subtitle
    s_empty_sub = ui_label(card, "Fetching ForexFactory weekly schedule", COL_VALUE, &font_med_16);
    lv_obj_set_width(s_empty_sub, cw - 36);
    lv_obj_set_style_text_align(s_empty_sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_empty_sub, 18, 98);

    // Subtle 2 px divider inside card
    ui_hline(card, 36, 134, cw - 72, COL_DIV);

    // Live market / footer context row
    s_empty_foot = ui_caps_label(card, "", COL_LABEL);
    lv_obj_set_width(s_empty_foot, cw - 32);
    lv_obj_set_style_text_align(s_empty_foot, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_empty_foot, 16, 150);
}

lv_obj_t* screen_calendar_create() {
    lv_obj_t* scr;
    lv_obj_t* cont = ui_screen_create(&scr);

    s_head[0]  = head_cell(cont, "TIME",     X0,            COL_T,      false);
    s_head[1]  = head_cell(cont, "EVENT",    X_EV + PIPS_W, NAME_W_MAX, false);
    s_head[2]  = head_cell(cont, "FORECAST", X_EST,         COL_NUM,    true);
    s_head[3]  = head_cell(cont, "PREVIOUS", X_PREV,        COL_NUM,    true);
    s_head_sep = ui_hline(cont, CARD_X, 29, CARD_W, COL_DIV);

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

    create_empty_view(cont);

    screen_calendar_update(NULL, 0, CAL_LOADING);
    if (DBG) Serial.println("[ScrCal] Created");
    return scr;
}

static bool same_local_day(time_t a, const struct tm& day) {
    struct tm t;
    localtime_r(&a, &t);
    return t.tm_year == day.tm_year && t.tm_yday == day.tm_yday;
}

static void update_empty_state(CalendarState state, bool have_time, time_t now) {
    const char* pill_txt  = "US MACRO \xC2\xB7 ALL CLEAR";
    const char* title_txt = "NO UPCOMING US EVENTS";
    const char* sub_txt   = "No medium or high impact releases left this week";
    uint32_t    acc_col   = COL_UP;
    uint32_t    pill_bg   = COL_UP_BG;

    if (state == CAL_LOADING || (state == CAL_OK && !have_time)) {
        pill_txt  = "US MACRO \xC2\xB7 SYNCING";
        title_txt = "LOADING CALENDAR";
        sub_txt   = "Fetching ForexFactory weekly schedule";
        acc_col   = COL_YELLOW;
        pill_bg   = COL_WARN_BG;
    } else if (state == CAL_FAILED) {
        pill_txt  = "US MACRO \xC2\xB7 FEED OFFLINE";
        title_txt = "CALENDAR UNAVAILABLE";
        sub_txt   = "ForexFactory feed temporarily unreachable";
        acc_col   = COL_DOWN;
        pill_bg   = COL_DOWN_BG;
    }

    set_bg_col(s_empty_accent, lv_color_hex(acc_col));
    ui_pill_set(s_empty_pill, pill_txt, acc_col, pill_bg);
    ui_label_set_text_safe(s_empty_title, title_txt);
    ui_label_set_text_safe(s_empty_sub, sub_txt);

    // Live US session footer line
    const char* foot_txt = "US MARKETS \xC2\xB7 FILTER: MED + HIGH IMPACT";
    uint32_t    foot_col = COL_LABEL;
    if (state == CAL_FAILED) {
        foot_txt = "AUTO RETRY IN 5 MIN \xC2\xB7 WATCHING US MED + HIGH";
        foot_col = COL_LABEL;
    } else if (have_time) {
        const MarketSession us = market_session(MKT_US, now);
        switch (us) {
            case SES_OPEN:
                foot_txt = "NYSE LIVE SESSION \xC2\xB7 MONITORING US MED + HIGH";
                foot_col = COL_UP;
                break;
            case SES_PRE:
                foot_txt = "US PRE-MARKET \xC2\xB7 REGULAR SESSION AT 09:30 NY";
                foot_col = COL_YELLOW;
                break;
            case SES_AFTER:
                foot_txt = "US AFTER-HOURS \xC2\xB7 REGULAR SESSION ENDED";
                foot_col = COL_ORANGE;
                break;
            default:
                foot_txt = "US MARKETS CLOSED \xC2\xB7 NEXT REFRESH IN 1H";
                foot_col = COL_LABEL;
                break;
        }
    }
    ui_label_set_text_safe(s_empty_foot, foot_txt);
    ui_set_color_safe(s_empty_foot, foot_col);
}

int screen_calendar_update(const CalendarEvent* events, int count, CalendarState state, bool alert_red) {
    if (!s_empty_wrap) return 0;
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

        if (alert_red) ui_set_screen_badge(SCR_CALENDAR, "MACRO ALERT", COL_DOWN);
        else if (week_mode) ui_set_screen_badge(SCR_CALENDAR, "US \xC2\xB7 THIS WEEK", COL_LABEL);
        else                ui_set_screen_badge(SCR_CALENDAR, "US \xC2\xB7 MED + HIGH", COL_YELLOW);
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

    const bool is_empty = (state == CAL_LOADING || state == CAL_FAILED || !have_time || n == 0);
    for (int i = 0; i < 4; i++) set_hidden(s_head[i], is_empty);
    set_hidden(s_head_sep, is_empty);
    set_hidden(s_empty_wrap, !is_empty);

    if (is_empty) {
        update_empty_state(state, have_time, now);
    }

    const lv_color_t col_bg_def = lv_color_hex(COL_BG);
    const lv_color_t col_bg_hi  = lv_color_hex(alert_red ? COL_DOWN_BG : COL_SURFACE_HI);
    const lv_color_t col_faint  = lv_color_hex(COL_FAINT);

    for (int i = 0; i < CAL_ROWS; i++) {
        Row& r = s_rows[i];
        const int  k       = first + i;
        const bool used    = !is_empty && (k < n);
        const bool is_next = used && (k == next);
        const bool next_below = used && (k + 1 < n) && ((k + 1) == next);

        set_hidden(r.bg, !used);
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
            const uint32_t acc_col = alert_red ? COL_DOWN : (high ? COL_ORANGE : COL_UP);
            const uint32_t cd_bg   = alert_red ? COL_DOWN_BG : (high ? COL_ORANGE_BG : COL_UP_BG);
            set_bg_col(r.accent, lv_color_hex(acc_col));

            char cdbuf[20];
            fmt_countdown(cdbuf, sizeof(cdbuf), (long)(ts - now));
            if (alert_red) snprintf(buf, sizeof(buf), "! %s", cdbuf);
            else           snprintf(buf, sizeof(buf), "%s", cdbuf);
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
