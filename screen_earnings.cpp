#include <Arduino.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "screen_earnings.h"
#include "ui_common.h"
#include "ui_std.h"

// Redesigned Standard Earnings (finboard-handoff/prototyp/Lcd.dc.html):
// Full-bleed 820 x 306 canvas (above the 5 px progress bar & 9 px pure-black ST7701 guard band).
// Up to 5 clean typographic rows (SYMBOL | RELATIVE DAY | SESSION | EPS EST | REV EST)
// with 2 px COL_LINE dividers (omitted on last visible row) and Polish StdEmptyState.
static const int        MAX_ROWS = 5;
static const lv_coord_t LIST_X   = 28;
static const lv_coord_t LIST_W   = STD_SCREEN_W - 2 * LIST_X;   // 764 (x = 28..792)
static const lv_coord_t LIST_Y   = 6;
static const lv_coord_t AVAIL_H  = 294;                         // y = 6..300 (<= 305)
static const lv_coord_t MAX_ROW_H = 74;

// Column geometry across 764 px (STD_FONT_32)
static const lv_coord_t X_SYM  = 0;
static const lv_coord_t W_SYM  = 134;
static const lv_coord_t X_DAY  = 140;
static const lv_coord_t W_DAY  = 144;
static const lv_coord_t X_SESS = 290;
static const lv_coord_t W_SESS = 88;
static const lv_coord_t X_EPS  = 385;
static const lv_coord_t W_EPS  = 185;
static const lv_coord_t W_REV  = 194;

struct EarnRow {
    StdRow    row;
    lv_obj_t* sym;
    lv_obj_t* day;
    lv_obj_t* sess;
    lv_obj_t* eps;
    lv_obj_t* rev;
};

static EarnRow       s_rows[MAX_ROWS];
static StdEmptyState s_empty      = {NULL, NULL, NULL};
static lv_coord_t    s_last_row_h = 0;

static void set_hidden(lv_obj_t* o, bool hidden) {
    if (!o) return;
    if (hidden) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    else        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void fmt_earn_eps(char* buf, size_t sz, float eps) {
    if (!isfinite(eps)) {
        snprintf(buf, sz, "EPS " STD_EMDASH);
        return;
    }
    const bool neg = eps < -0.0005f;
    const long scaled = lround(fabs((double)eps) * 100.0);
    snprintf(buf, sz, "EPS %s%ld,%02ld", neg ? STD_MINUS : "", scaled / 100L, scaled % 100L);
}

static void fmt_scaled_rev(char* buf, size_t sz, double v, const char* suffix) {
    const long s10 = lround(v * 10.0);
    if (s10 >= 1000L) {
        snprintf(buf, sz, "REV %ld%s", lround(v), suffix);
    } else {
        snprintf(buf, sz, "REV %ld,%01ld%s", s10 / 10L, s10 % 10L, suffix);
    }
}

static void fmt_earn_rev(char* buf, size_t sz, float rev) {
    if (!isfinite(rev) || !(rev > 0.0f)) {
        snprintf(buf, sz, "REV " STD_EMDASH);
        return;
    }
    const double r = (double)rev;
    if (r >= 1.0e12)      fmt_scaled_rev(buf, sz, r / 1.0e12, "T");
    else if (r >= 1.0e9)  fmt_scaled_rev(buf, sz, r / 1.0e9,  "B");
    else if (r >= 1.0e6)  fmt_scaled_rev(buf, sz, r / 1.0e6,  "M");
    else if (r >= 1.0e3)  snprintf(buf, sz, "REV %ldK", lround(r / 1.0e3));
    else                  snprintf(buf, sz, "REV %ld",  lround(r));
}

static const char* fmt_session(const char* hour) {
    if (!hour || !hour[0]) return STD_EMDASH;
    if (strcasecmp(hour, "bmo") == 0) return "BMO";
    if (strcasecmp(hour, "amc") == 0) return "AMC";
    if (strcasecmp(hour, "dmh") == 0) return "DMH";
    return STD_EMDASH;
}

static void layout_rows(lv_coord_t row_h) {
    if (s_last_row_h == row_h) return;
    s_last_row_h = row_h;

    for (int i = 0; i < MAX_ROWS; i++) {
        EarnRow& r = s_rows[i];
        if (!r.row.root) continue;

        const lv_coord_t y = LIST_Y + i * row_h;
        lv_obj_set_pos(r.row.root, LIST_X, y);
        lv_obj_set_size(r.row.root, LIST_W, row_h);

        if (r.row.div) {
            lv_obj_set_pos(r.row.div, 0, row_h - HAIRLINE_H);
            lv_obj_set_size(r.row.div, LIST_W, HAIRLINE_H);
        }

        lv_obj_align(r.sym,  LV_ALIGN_LEFT_MID,  X_SYM,  -1);
        lv_obj_align(r.day,  LV_ALIGN_LEFT_MID,  X_DAY,  -1);
        lv_obj_align(r.sess, LV_ALIGN_LEFT_MID,  X_SESS, -1);
        lv_obj_align(r.eps,  LV_ALIGN_LEFT_MID,  X_EPS,  -1);
        lv_obj_align(r.rev,  LV_ALIGN_RIGHT_MID, 0,      -1);
    }
}

lv_obj_t* screen_earnings_create() {
    lv_obj_t* scr = NULL;
    lv_obj_t* safe = std_screen_create(&scr, COL_BG);
    std_screen_mark_fullbleed(SCR_EARNINGS, true);

    memset(s_rows, 0, sizeof(s_rows));
    s_last_row_h = 0;

    const lv_coord_t init_h = 73;

    for (int i = 0; i < MAX_ROWS; i++) {
        EarnRow& r = s_rows[i];
        r.row = std_row_create(safe, LIST_X, LIST_Y + i * init_h, LIST_W, init_h, true);

        r.sym = std_label(r.row.root, "", COL_TEXT, STD_FONT_32);
        lv_obj_set_width(r.sym, W_SYM);
        lv_label_set_long_mode(r.sym, LV_LABEL_LONG_DOT);

        r.day = std_label(r.row.root, "", COL_TEXT, STD_FONT_32);
        lv_obj_set_width(r.day, W_DAY);
        lv_label_set_long_mode(r.day, LV_LABEL_LONG_DOT);

        r.sess = std_label(r.row.root, "", COL_MUTE, STD_FONT_32);
        lv_obj_set_width(r.sess, W_SESS);

        r.eps = std_label(r.row.root, "", COL_TEXT, STD_FONT_32);
        lv_obj_set_width(r.eps, W_EPS);
        lv_label_set_long_mode(r.eps, LV_LABEL_LONG_DOT);

        r.rev = std_label(r.row.root, "", COL_MUTE, STD_FONT_32);
        lv_obj_set_width(r.rev, W_REV);
        lv_obj_set_style_text_align(r.rev, LV_TEXT_ALIGN_RIGHT, 0);
        lv_label_set_long_mode(r.rev, LV_LABEL_LONG_DOT);
    }

    layout_rows(init_h);

    s_empty = std_empty_create(safe, STD_SCREEN_W, STD_CONTENT_H,
                               "\xC5\x81" "adowanie raport\xC3\xB3w...");

    const int def_days = (g_ui_cfg.earn_days_before > 0) ? (int)g_ui_cfg.earn_days_before : 7;
    screen_earnings_update(NULL, 0, EARN_ST_LOADING, def_days);
    if (DBG) Serial.println("[ScrEarn] Created (Standard Lcd.dc.html)");
    return scr;
}

void screen_earnings_update(const EarningsEvent* items, int count, EarnLoadState state, int horizon_days) {
    if (!s_empty.root) return;

    const int days = (horizon_days > 0) ? horizon_days : 7;
    const int vis  = (state == EARN_ST_OK && items && count > 0)
        ? ((count > MAX_ROWS) ? MAX_ROWS : count)
        : 0;

    if (vis == 0) {
        for (int i = 0; i < MAX_ROWS; i++) set_hidden(s_rows[i].row.root, true);
        set_hidden(s_empty.root, false);

        if (state == EARN_ST_LOADING) {
            std_empty_set(s_empty, "\xC5\x81" "adowanie raport\xC3\xB3w...", NULL, COL_MUTE);
        } else if (state == EARN_ST_FAILED) {
            std_empty_set(s_empty, "B\xC5\x82\xC4\x85" "d pobierania raport\xC3\xB3w", NULL, COL_DOWN);
        } else {
            char buf[48];
            snprintf(buf, sizeof(buf), "Bez raport\xC3\xB3w przez %d dni", days);
            std_empty_set(s_empty, buf, NULL, COL_MUTE);
        }
        return;
    }

    set_hidden(s_empty.root, true);

    lv_coord_t row_h = (lv_coord_t)(AVAIL_H / vis);
    if (row_h > MAX_ROW_H) row_h = MAX_ROW_H;
    layout_rows(row_h);

    for (int i = 0; i < MAX_ROWS; i++) {
        EarnRow& r = s_rows[i];
        const bool used = (i < vis);
        set_hidden(r.row.root, !used);
        if (!used) continue;

        if (r.row.div) set_hidden(r.row.div, (i == vis - 1));

        const EarningsEvent& e = items[i];
        ui_label_set_text_safe(r.sym, e.symbol[0] ? e.symbol : STD_EMDASH);
        ui_set_color_safe(r.sym, COL_TEXT);

        char dbuf[24];
        if (e.days_away <= 0) {
            snprintf(dbuf, sizeof(dbuf), "dzi\xC5\x9B");
            ui_set_color_safe(r.day, COL_ACCENT);
        } else if (e.days_away == 1) {
            snprintf(dbuf, sizeof(dbuf), "jutro");
            ui_set_color_safe(r.day, COL_ACCENT);
        } else {
            snprintf(dbuf, sizeof(dbuf), "za %d dni", (int)e.days_away);
            ui_set_color_safe(r.day, COL_TEXT);
        }
        ui_label_set_text_safe(r.day, dbuf);

        ui_label_set_text_safe(r.sess, fmt_session(e.hour));
        ui_set_color_safe(r.sess, COL_MUTE);

        char ebuf[28];
        fmt_earn_eps(ebuf, sizeof(ebuf), e.eps_est);
        ui_label_set_text_safe(r.eps, ebuf);
        ui_set_color_safe(r.eps, COL_TEXT);

        char rbuf[28];
        fmt_earn_rev(rbuf, sizeof(rbuf), e.rev_est);
        ui_label_set_text_safe(r.rev, rbuf);
        ui_set_color_safe(r.rev, COL_MUTE);
    }
}
