#include <Arduino.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "screen_earnings.h"
#include "ui_common.h"

// Table: DATE | SESSION | SYMBOL | EPS EST | REV EST | WHEN
// 6 visible rows inside 820 x CONTENT_H (274), matching screen_calendar visual craft.
// Row 0 (soonest upcoming) is highlighted with COL_SURFACE_HI + a 4 px left accent bar.
#define EARN_ROWS 6

static const lv_coord_t CARD_X   = 16;
static const lv_coord_t CARD_W   = SCREEN_WIDTH - 2 * CARD_X;     // 788 (x = 16..804)
static const lv_coord_t X_RIGHT  = CARD_X + CARD_W - 12;          // 792
static const lv_coord_t X_DATE   = CARD_X + 12;                   // 28
static const lv_coord_t W_DATE   = 104;
static const lv_coord_t X_SESS   = 138;
static const lv_coord_t W_SESS   = 78;
static const lv_coord_t X_SYM    = 224;
static const lv_coord_t W_SYM    = 142;
static const lv_coord_t X_EPS    = 374;
static const lv_coord_t W_EPS    = 124;
static const lv_coord_t X_REV    = 508;
static const lv_coord_t W_REV    = 136;
static const lv_coord_t X_WHEN   = 656;
static const lv_coord_t W_WHEN   = X_RIGHT - X_WHEN;              // 136
static const lv_coord_t HEAD_Y   = 8;
static const lv_coord_t ROW_Y0   = 36;
static const lv_coord_t ROW_H    = 38;

static const char* const MONTH_ABBR[12] = {
    "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
    "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"
};

struct EarnRow {
    lv_obj_t* bg;
    lv_obj_t* accent;
    lv_obj_t* date;
    UiPill    sess;
    lv_obj_t* sym;
    lv_obj_t* eps;
    lv_obj_t* rev;
    UiPill    when;
    lv_obj_t* sep;
};

static EarnRow   s_rows[EARN_ROWS];
static lv_obj_t* s_head[6]      = {NULL, NULL, NULL, NULL, NULL, NULL};
static lv_obj_t* s_head_sep     = NULL;

// Empty / loading / failed centered card
static lv_obj_t* s_empty_wrap   = NULL;
static lv_obj_t* s_empty_accent = NULL;
static UiPill    s_empty_pill   = {NULL, NULL};
static lv_obj_t* s_empty_title  = NULL;
static lv_obj_t* s_empty_sub    = NULL;
static lv_obj_t* s_empty_foot   = NULL;

static void set_hidden(lv_obj_t* o, bool hidden) {
    if (!o) return;
    if (hidden) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    else        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void set_bg_col(lv_obj_t* o, lv_color_t col) {
    if (!o) return;
    if (lv_obj_get_style_bg_color(o, 0).full != col.full) {
        lv_obj_set_style_bg_color(o, col, 0);
    }
}

static lv_obj_t* head_cell(lv_obj_t* p, const char* text, lv_coord_t x, lv_coord_t w, bool right) {
    lv_obj_t* l = ui_caps_label(p, text, COL_LABEL);
    lv_obj_set_width(l, w);
    if (right) lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(l, x, HEAD_Y);
    return l;
}

static lv_obj_t* num_cell(lv_obj_t* p, lv_coord_t x, lv_coord_t y, lv_coord_t w) {
    lv_obj_t* l = ui_label(p, "", COL_VALUE, &font_med_16);
    lv_obj_set_width(l, w);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(l, x, y);
    return l;
}

// Parse "YYYY-MM-DD" -> "MAY 14"
static void fmt_earn_date(char* buf, size_t sz, const char* iso) {
    if (!iso || strlen(iso) < 10 || iso[4] != '-' || iso[7] != '-') {
        snprintf(buf, sz, "--");
        return;
    }
    int m = (iso[5] - '0') * 10 + (iso[6] - '0');
    int d = (iso[8] - '0') * 10 + (iso[9] - '0');
    if (m < 1 || m > 12 || d < 1 || d > 31) {
        snprintf(buf, sz, "--");
        return;
    }
    snprintf(buf, sz, "%s %02d", MONTH_ABBR[m - 1], d);
}

static void fmt_eps(char* buf, size_t sz, float eps) {
    if (!isfinite(eps)) {
        snprintf(buf, sz, "--");
        return;
    }
    if (eps < 0.0f) snprintf(buf, sz, "-$%.2f", (double)fabsf(eps));
    else            snprintf(buf, sz, "$%.2f",  (double)eps);
}

static void fmt_rev(char* buf, size_t sz, float rev) {
    if (!isfinite(rev) || !(rev > 0.0f)) {
        snprintf(buf, sz, "--");
        return;
    }
    if (rev >= 1.0e12f) {
        snprintf(buf, sz, "$%.2fT", (double)(rev / 1.0e12f));
    } else if (rev >= 1.0e10f) {
        snprintf(buf, sz, "$%.1fB", (double)(rev / 1.0e9f));
    } else if (rev >= 1.0e9f) {
        snprintf(buf, sz, "$%.2fB", (double)(rev / 1.0e9f));
    } else if (rev >= 1.0e8f) {
        snprintf(buf, sz, "$%.0fM", (double)(rev / 1.0e6f));
    } else if (rev >= 1.0e6f) {
        snprintf(buf, sz, "$%.1fM", (double)(rev / 1.0e6f));
    } else if (rev >= 1.0e3f) {
        snprintf(buf, sz, "$%.0fK", (double)(rev / 1.0e3f));
    } else {
        snprintf(buf, sz, "$%.0f", (double)rev);
    }
}

static void create_empty_view(lv_obj_t* cont) {
    s_empty_wrap = ui_panel(cont, 0, 0, SCREEN_WIDTH, CONTENT_H);

    const lv_coord_t cw = 596;
    const lv_coord_t ch = 186;
    const lv_coord_t cx = (SCREEN_WIDTH - cw) / 2;
    const lv_coord_t cy = (CONTENT_H - ch) / 2;

    lv_obj_t* card = ui_panel(s_empty_wrap, cx, cy, cw, ch);
    lv_obj_set_style_bg_color(card, lv_color_hex(COL_SURFACE), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(COL_BORDER), 0);
    lv_obj_set_style_border_width(card, 2, 0);
    lv_obj_set_style_radius(card, 12, 0);
    lv_obj_set_style_clip_corner(card, true, 0);

    s_empty_accent = ui_panel(card, 0, 0, cw, 4);
    lv_obj_set_style_bg_color(s_empty_accent, lv_color_hex(COL_EMA), 0);
    lv_obj_set_style_bg_opa(s_empty_accent, LV_OPA_COVER, 0);

    lv_obj_t* top_row = ui_panel(card, 16, 18, cw - 32, 28);
    lv_obj_set_flex_flow(top_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    s_empty_pill = ui_pill_create(top_row, "EARNINGS \xC2\xB7 SYNCING", COL_YELLOW, COL_WARN_BG, FONT_LABEL, 10, 3);

    s_empty_title = ui_label(card, "LOADING EARNINGS", COL_WHITE, &font_med_26);
    lv_obj_set_width(s_empty_title, cw - 32);
    lv_obj_set_style_text_align(s_empty_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_letter_space(s_empty_title, 1, 0);
    lv_obj_set_pos(s_empty_title, 16, 56);

    s_empty_sub = ui_label(card, "Fetching Finnhub corporate earnings schedule", COL_VALUE, &font_med_16);
    lv_obj_set_width(s_empty_sub, cw - 36);
    lv_obj_set_style_text_align(s_empty_sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_empty_sub, 18, 96);

    ui_hline(card, 36, 130, cw - 72, COL_DIV);

    s_empty_foot = ui_caps_label(card, "TRACKING WATCHLIST + CUSTOM SYMBOLS", COL_LABEL);
    lv_obj_set_width(s_empty_foot, cw - 32);
    lv_obj_set_style_text_align(s_empty_foot, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_empty_foot, 16, 146);
}

lv_obj_t* screen_earnings_create() {
    lv_obj_t* scr;
    lv_obj_t* cont = ui_screen_create(&scr);
    memset(s_rows, 0, sizeof(s_rows));

    s_head[0]  = head_cell(cont, "DATE",    X_DATE, W_DATE, false);
    s_head[1]  = head_cell(cont, "SESSION", X_SESS, W_SESS, false);
    s_head[2]  = head_cell(cont, "SYMBOL",  X_SYM,  W_SYM,  false);
    s_head[3]  = head_cell(cont, "EPS EST", X_EPS,  W_EPS,  true);
    s_head[4]  = head_cell(cont, "REV EST", X_REV,  W_REV,  true);
    s_head[5]  = head_cell(cont, "WHEN",    X_WHEN, W_WHEN, true);
    s_head_sep = ui_hline(cont, CARD_X, 29, CARD_W, COL_DIV);

    const lv_coord_t when_right_ofs = -(SCREEN_WIDTH - X_RIGHT);

    for (int i = 0; i < EARN_ROWS; i++) {
        EarnRow& r = s_rows[i];
        const lv_coord_t y  = ROW_Y0 + i * ROW_H;
        const lv_coord_t ty = y + 9;

        r.bg = ui_panel(cont, CARD_X, y + 1, CARD_W, ROW_H - 4);
        lv_obj_set_style_bg_color(r.bg, lv_color_hex(COL_BG), 0);
        lv_obj_set_style_bg_opa(r.bg, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(r.bg, 5, 0);

        r.accent = ui_panel(cont, CARD_X, y + 4, 4, ROW_H - 10);
        lv_obj_set_style_bg_color(r.accent, lv_color_hex(COL_EMA), 0);
        lv_obj_set_style_bg_opa(r.accent, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(r.accent, 2, 0);
        lv_obj_add_flag(r.accent, LV_OBJ_FLAG_HIDDEN);

        r.date = ui_label(cont, "", COL_TEXT, &font_med_16);
        lv_obj_set_width(r.date, W_DATE);
        lv_obj_set_pos(r.date, X_DATE, ty);

        r.sess = ui_pill_create(cont, "--", COL_DIM, COL_SURFACE_HI, FONT_LABEL, 7, 2);
        lv_obj_set_pos(r.sess.box, X_SESS, y + 7);

        r.sym = ui_label(cont, "", COL_TEXT, &font_med_18);
        lv_obj_set_width(r.sym, W_SYM);
        lv_label_set_long_mode(r.sym, LV_LABEL_LONG_DOT);
        lv_obj_set_pos(r.sym, X_SYM, y + 8);

        r.eps = num_cell(cont, X_EPS, ty, W_EPS);
        r.rev = num_cell(cont, X_REV, ty, W_REV);

        r.when = ui_pill_create(cont, "", COL_UP, COL_UP_BG, FONT_LABEL, 8, 2);
        lv_obj_align(r.when.box, LV_ALIGN_TOP_RIGHT, when_right_ofs, y + 7);
        lv_obj_add_flag(r.when.box, LV_OBJ_FLAG_HIDDEN);

        r.sep = (i < EARN_ROWS - 1)
            ? ui_hline(cont, CARD_X + 12, y + ROW_H - 2, CARD_W - 24, COL_TRACK)
            : NULL;
    }

    create_empty_view(cont);

    const int def_days = (g_ui_cfg.earn_days_before > 0) ? (int)g_ui_cfg.earn_days_before : 7;
    screen_earnings_update(NULL, 0, EARN_ST_LOADING, def_days);
    if (DBG) Serial.println("[ScrEarn] Created");
    return scr;
}

static void update_empty_card(EarnLoadState state, int horizon_days) {
    char title_buf[48];
    const char* pill_txt = "EARNINGS \xC2\xB7 ALL CLEAR";
    const char* sub_txt  = "No tracked symbols report within this window";
    const char* foot_txt = "ADD SYMBOLS OR WIDEN HORIZON IN THE FINBOARD APP";
    uint32_t    acc_col  = COL_EMA;
    uint32_t    pill_bg  = COL_WARN_BG;

    if (state == EARN_ST_LOADING) {
        pill_txt = "EARNINGS \xC2\xB7 SYNCING";
        snprintf(title_buf, sizeof(title_buf), "LOADING EARNINGS");
        sub_txt  = "Fetching Finnhub corporate earnings schedule";
        foot_txt = "TRACKING WATCHLIST + CUSTOM SYMBOLS";
        acc_col  = COL_YELLOW;
        pill_bg  = COL_WARN_BG;
    } else if (state == EARN_ST_FAILED) {
        pill_txt = "EARNINGS \xC2\xB7 FEED OFFLINE";
        snprintf(title_buf, sizeof(title_buf), "EARNINGS UNAVAILABLE");
        sub_txt  = "Finnhub earnings calendar temporarily unreachable";
        foot_txt = "AUTO RETRY IN 5 MIN \xC2\xB7 CHECK NETWORK / API KEY";
        acc_col  = COL_DOWN;
        pill_bg  = COL_DOWN_BG;
    } else {
        if (horizon_days == 1) snprintf(title_buf, sizeof(title_buf), "NO EARNINGS IN NEXT 1 DAY");
        else                   snprintf(title_buf, sizeof(title_buf), "NO EARNINGS IN NEXT %d DAYS", horizon_days);
    }

    ui_set_bg_color_safe(s_empty_accent, acc_col);
    ui_pill_set(s_empty_pill, pill_txt, acc_col, pill_bg);
    ui_label_set_text_safe(s_empty_title, title_buf);
    ui_label_set_text_safe(s_empty_sub, sub_txt);
    ui_label_set_text_safe(s_empty_foot, foot_txt);
}

void screen_earnings_update(const EarningsEvent* items, int count, EarnLoadState state, int horizon_days) {
    if (!s_empty_wrap) return;

    const int days = (horizon_days > 0) ? horizon_days : 7;
    char badge[20];
    snprintf(badge, sizeof(badge), "NEXT %dD", days);
    ui_set_screen_badge(SCR_EARNINGS, badge, COL_EMA);

    const int n = (state == EARN_ST_OK && items && count > 0)
        ? ((count > EARN_ROWS) ? EARN_ROWS : count)
        : 0;
    const bool is_empty = (n == 0);

    for (int i = 0; i < 6; i++) set_hidden(s_head[i], is_empty);
    set_hidden(s_head_sep, is_empty);
    set_hidden(s_empty_wrap, !is_empty);

    if (is_empty) {
        update_empty_card(state, days);
    }

    const lv_color_t col_bg_def = lv_color_hex(COL_BG);
    const lv_color_t col_bg_hi  = lv_color_hex(COL_SURFACE_HI);
    const lv_color_t col_amc_bg = lv_color_mix(lv_color_hex(COL_EMA20), col_bg_def, 45);
    const lv_coord_t when_right_ofs = -(SCREEN_WIDTH - X_RIGHT);

    for (int i = 0; i < EARN_ROWS; i++) {
        EarnRow& r = s_rows[i];
        const bool used = !is_empty && (i < n);
        const bool hi   = used && (i == 0);

        set_hidden(r.bg, !used);
        set_bg_col(r.bg, hi ? col_bg_hi : col_bg_def);
        set_hidden(r.accent, !hi);
        set_hidden(r.sess.box, !used);
        set_hidden(r.when.box, !used);
        if (r.sep) set_hidden(r.sep, !(used && !hi && (i + 1 < n)));

        if (!used) {
            ui_label_set_text_safe(r.date, "");
            ui_label_set_text_safe(r.sym,  "");
            ui_label_set_text_safe(r.eps,  "");
            ui_label_set_text_safe(r.rev,  "");
            continue;
        }

        const EarningsEvent& e = items[i];
        const lv_coord_t y = ROW_Y0 + i * ROW_H;

        char buf[20];
        fmt_earn_date(buf, sizeof(buf), e.date);
        ui_label_set_text_safe(r.date, buf);
        ui_set_color_safe(r.date, hi ? COL_WHITE : COL_TEXT);

        // Session pill: BMO (yellow), AMC (cyan), DMH / -- (neutral)
        const uint32_t neutral_bg = hi ? COL_SURFACE : COL_SURFACE_HI;
        if (strcasecmp(e.hour, "bmo") == 0) {
            ui_pill_set(r.sess, "BMO", COL_YELLOW, COL_WARN_BG);
        } else if (strcasecmp(e.hour, "amc") == 0) {
            ui_label_set_text_safe(r.sess.lbl, "AMC");
            ui_set_color_safe(r.sess.lbl, COL_EMA20);
            set_bg_col(r.sess.box, col_amc_bg);
        } else if (strcasecmp(e.hour, "dmh") == 0) {
            ui_pill_set(r.sess, "DMH", COL_LABEL, neutral_bg);
        } else {
            ui_pill_set(r.sess, "--", COL_DIM, neutral_bg);
        }

        ui_label_set_text_safe(r.sym, e.symbol[0] ? e.symbol : "--");
        ui_set_color_safe(r.sym, hi ? COL_WHITE : COL_TEXT);

        fmt_eps(buf, sizeof(buf), e.eps_est);
        ui_label_set_text_safe(r.eps, buf);
        ui_set_color_safe(r.eps, isfinite(e.eps_est) ? (hi ? COL_TEXT : COL_VALUE) : COL_DIM);

        fmt_rev(buf, sizeof(buf), e.rev_est);
        ui_label_set_text_safe(r.rev, buf);
        ui_set_color_safe(r.rev, (isfinite(e.rev_est) && e.rev_est > 0.0f) ? (hi ? COL_TEXT : COL_VALUE) : COL_DIM);

        // Countdown pill + row 0 left accent color
        if (e.days_away <= 0) {
            ui_pill_set(r.when, "TODAY", COL_ORANGE, COL_ORANGE_BG);
            if (hi) ui_set_bg_color_safe(r.accent, COL_UP);
        } else if (e.days_away <= 3) {
            snprintf(buf, sizeof(buf), "IN %dD", (int)e.days_away);
            ui_pill_set(r.when, buf, COL_UP, COL_UP_BG);
            if (hi) ui_set_bg_color_safe(r.accent, COL_EMA);
        } else {
            snprintf(buf, sizeof(buf), "IN %dD", (int)e.days_away);
            ui_pill_set(r.when, buf, COL_SYMBOL, neutral_bg);
            if (hi) ui_set_bg_color_safe(r.accent, COL_EMA);
        }
        lv_obj_align(r.when.box, LV_ALIGN_TOP_RIGHT, when_right_ofs, y + 7);
    }
}
