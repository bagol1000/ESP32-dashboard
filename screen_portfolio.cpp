#include <Arduino.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "screen_portfolio.h"
#include "ui_common.h"

// Top summary strip (y = 6..84, 3 equal cards across 788 px):
//   Card 0: TOTAL VALUE   + big value ($48,250.00) + position count pill
//   Card 1: UNREALIZED P&L + big signed $ (+$6,420) + % pill (+15.35%)
//   Card 2: TODAY P&L     + big signed $ (+$840)    + % pill (+1.77%)
// Bottom positions table (y = 94..268, up to 5 visible rows sorted by market value desc):
//   SYMBOL | QTY @ AVG | VALUE | P&L $ | P&L %
#define PORT_ROWS 5

static const lv_coord_t CARD_X    = 16;
static const lv_coord_t CARD_W    = SCREEN_WIDTH - 2 * CARD_X;    // 788 (x = 16..804)
static const lv_coord_t SUM_Y     = 6;
static const lv_coord_t SUM_H     = 78;                           // y = 6..84
static const lv_coord_t SUM_GAP   = 10;
static const lv_coord_t SUM_W     = (CARD_W - 2 * SUM_GAP) / 3;   // 256 (256*3 + 20 = 788)

static const lv_coord_t TBL_HEAD_Y = 94;
static const lv_coord_t TBL_SEP_Y  = 113;
static const lv_coord_t ROW_Y0     = 118;
static const lv_coord_t ROW_H      = 30;                          // 118 + 5*30 = 268

static const lv_coord_t X_RIGHT   = CARD_X + CARD_W - 12;         // 792
static const lv_coord_t X_SYM     = CARD_X + 12;                  // 28
static const lv_coord_t W_SYM     = 122;
static const lv_coord_t X_QTY     = 156;
static const lv_coord_t W_QTY     = 216;
static const lv_coord_t X_VAL     = 380;
static const lv_coord_t W_VAL     = 144;
static const lv_coord_t X_PNL     = 534;
static const lv_coord_t W_PNL     = 136;
static const lv_coord_t X_PCT     = 682;
static const lv_coord_t W_PCT     = X_RIGHT - X_PCT;              // 110

struct SumCard {
    lv_obj_t* box;
    lv_obj_t* accent;
    lv_obj_t* title;
    UiPill    pill;
    lv_obj_t* val;
};

struct PortRow {
    lv_obj_t* bg;
    lv_obj_t* sym;
    lv_obj_t* qty_avg;
    lv_obj_t* val;
    lv_obj_t* pnl_usd;
    UiPill    pnl_pct;
    lv_obj_t* sep;
};

static SumCard   s_sum[3];
static PortRow   s_rows[PORT_ROWS];
static lv_obj_t* s_head[5]    = {NULL, NULL, NULL, NULL, NULL};
static lv_obj_t* s_head_sep   = NULL;
static lv_obj_t* s_empty_wrap = NULL;

static void set_hidden(lv_obj_t* o, bool hidden) {
    if (!o) return;
    if (hidden) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    else        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t* head_cell(lv_obj_t* p, const char* text, lv_coord_t x, lv_coord_t w, bool right) {
    lv_obj_t* l = ui_caps_label(p, text, COL_LABEL);
    lv_obj_set_width(l, w);
    if (right) lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(l, x, TBL_HEAD_Y);
    return l;
}

// Formats an unsigned USD amount using only digits, $, comma, dot (safe for font_reg_28).
// Drops cents at >= $100,000 so big portfolios never overflow the 256 px summary card.
static void fmt_usd_abs(char* buf, size_t sz, double v, bool keep_cents_under_100k) {
    if (!isfinite(v) || v < 0.0) {
        snprintf(buf, sz, "--");
        return;
    }
    char w[24];
    const double cents_limit = keep_cents_under_100k ? 100000.0 : 1000.0;
    if (v >= cents_limit) {
        ui_fmt_thousands(w, sizeof(w), (long)llround(v));
        snprintf(buf, sz, "$%s", w);
    } else {
        long whole = (long)floor(v);
        int cents = (int)llround((v - (double)whole) * 100.0);
        if (cents >= 100) { whole += 1; cents -= 100; }
        ui_fmt_thousands(w, sizeof(w), whole);
        snprintf(buf, sz, "$%s.%02d", w, cents);
    }
}

// Formats a signed USD P&L amount ("+$6,420", "-$315.40", "$0.00") using only digits + $.,+-.
static void fmt_usd_signed(char* buf, size_t sz, double v, bool compact_over_1k) {
    if (!isfinite(v)) {
        snprintf(buf, sz, "--");
        return;
    }
    const double av = fabs(v);
    const char* sign = (v > 0.004) ? "+" : (v < -0.004) ? "-" : "";
    char w[24];
    if (compact_over_1k && av >= 1000.0) {
        ui_fmt_thousands(w, sizeof(w), (long)llround(av));
        snprintf(buf, sz, "%s$%s", sign, w);
    } else if (av >= 100000.0) {
        ui_fmt_thousands(w, sizeof(w), (long)llround(av));
        snprintf(buf, sz, "%s$%s", sign, w);
    } else {
        long whole = (long)floor(av);
        int cents = (int)llround((av - (double)whole) * 100.0);
        if (cents >= 100) { whole += 1; cents -= 100; }
        ui_fmt_thousands(w, sizeof(w), whole);
        snprintf(buf, sz, "%s$%s.%02d", sign, w, cents);
    }
}

static void fmt_qty(char* buf, size_t sz, float qty) {
    if (!isfinite(qty) || !(qty > 0.0f)) {
        snprintf(buf, sz, "0");
        return;
    }
    if (fabsf(qty - roundf(qty)) < 0.0005f) {
        snprintf(buf, sz, "%ld", lroundf(qty));
        return;
    }
    if (qty >= 100.0f)     snprintf(buf, sz, "%.1f", (double)qty);
    else if (qty >= 1.0f)  snprintf(buf, sz, "%.2f", (double)qty);
    else                   snprintf(buf, sz, "%.4f", (double)qty);

    // Trim trailing zeros after decimal point for cleaner display (e.g. "0.4500" -> "0.45")
    char* dot = strchr(buf, '.');
    if (dot) {
        char* end = buf + strlen(buf) - 1;
        while (end > dot && *end == '0') *end-- = '\0';
        if (end == dot) *end = '\0';
    }
}

static void create_empty_view(lv_obj_t* cont) {
    s_empty_wrap = ui_panel(cont, 0, 0, SCREEN_WIDTH, CONTENT_H);

    const lv_coord_t cw = 548;
    const lv_coord_t ch = 184;
    const lv_coord_t cx = (SCREEN_WIDTH - cw) / 2;
    const lv_coord_t cy = (CONTENT_H - ch) / 2;

    lv_obj_t* card = ui_panel(s_empty_wrap, cx, cy, cw, ch);
    lv_obj_set_style_bg_color(card, lv_color_hex(COL_SURFACE), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(COL_BORDER), 0);
    lv_obj_set_style_border_width(card, 2, 0);
    lv_obj_set_style_radius(card, 12, 0);
    lv_obj_set_style_clip_corner(card, true, 0);

    lv_obj_t* acc = ui_panel(card, 0, 0, cw, 4);
    lv_obj_set_style_bg_color(acc, lv_color_hex(COL_EMA), 0);
    lv_obj_set_style_bg_opa(acc, LV_OPA_COVER, 0);

    lv_obj_t* top_row = ui_panel(card, 16, 18, cw - 32, 28);
    lv_obj_set_flex_flow(top_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    ui_pill_create(top_row, "PORTFOLIO \xC2\xB7 NO HOLDINGS", COL_EMA, COL_WARN_BG, FONT_LABEL, 10, 3);

    lv_obj_t* title = ui_label(card, "PORTFOLIO EMPTY", COL_WHITE, &font_med_26);
    lv_obj_set_width(title, cw - 32);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_letter_space(title, 1, 0);
    lv_obj_set_pos(title, 16, 56);

    lv_obj_t* sub = ui_label(card, "Add positions in the Finboard app", COL_VALUE, &font_med_16);
    lv_obj_set_width(sub, cw - 36);
    lv_obj_set_style_text_align(sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(sub, 18, 96);

    ui_hline(card, 36, 128, cw - 72, COL_DIV);

    lv_obj_t* foot = ui_caps_label(card, "LIVE VALUE, UNREALIZED P&L AND DAILY CHANGE", COL_LABEL);
    lv_obj_set_width(foot, cw - 32);
    lv_obj_set_style_text_align(foot, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(foot, 16, 144);
}

lv_obj_t* screen_portfolio_create() {
    lv_obj_t* scr;
    lv_obj_t* cont = ui_screen_create(&scr);
    memset(s_sum, 0, sizeof(s_sum));
    memset(s_rows, 0, sizeof(s_rows));

    static const char* const CARD_TITLES[3] = {
        "TOTAL VALUE", "UNREALIZED P&L", "TODAY P&L"
    };

    for (int i = 0; i < 3; i++) {
        SumCard& c = s_sum[i];
        const lv_coord_t x = CARD_X + i * (SUM_W + SUM_GAP);

        c.box = ui_panel(cont, x, SUM_Y, SUM_W, SUM_H);
        lv_obj_set_style_bg_color(c.box, lv_color_hex(COL_SURFACE), 0);
        lv_obj_set_style_bg_opa(c.box, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(c.box, 8, 0);
        lv_obj_set_style_clip_corner(c.box, true, 0);

        c.accent = ui_panel(c.box, 0, 0, SUM_W, HAIRLINE_H);
        lv_obj_set_style_bg_color(c.accent, lv_color_hex(i == 0 ? COL_EMA : COL_BORDER), 0);
        lv_obj_set_style_bg_opa(c.accent, LV_OPA_COVER, 0);

        c.title = ui_caps_label(c.box, CARD_TITLES[i], COL_LABEL);
        lv_obj_set_pos(c.title, 12, 12);

        c.pill = ui_pill_create(c.box, "--", COL_DIM, COL_SURFACE_HI, FONT_LABEL, 7, 2);
        lv_obj_align(c.pill.box, LV_ALIGN_TOP_RIGHT, -10, 9);

        c.val = ui_label(c.box, "--", COL_TEXT, &font_reg_28);
        lv_obj_set_pos(c.val, 12, 39);
    }

    s_head[0]  = head_cell(cont, "SYMBOL",    X_SYM, W_SYM, false);
    s_head[1]  = head_cell(cont, "QTY @ AVG", X_QTY, W_QTY, false);
    s_head[2]  = head_cell(cont, "VALUE",     X_VAL, W_VAL, true);
    s_head[3]  = head_cell(cont, "P&L $",     X_PNL, W_PNL, true);
    s_head[4]  = head_cell(cont, "P&L %",     X_PCT, W_PCT, true);
    s_head_sep = ui_hline(cont, CARD_X, TBL_SEP_Y, CARD_W, COL_DIV);

    const lv_coord_t pct_right_ofs = -(SCREEN_WIDTH - X_RIGHT);

    for (int i = 0; i < PORT_ROWS; i++) {
        PortRow& r = s_rows[i];
        const lv_coord_t y  = ROW_Y0 + i * ROW_H;
        const lv_coord_t ty = y + 5;

        r.bg = ui_panel(cont, CARD_X, y + 1, CARD_W, ROW_H - 3);
        lv_obj_set_style_bg_color(r.bg, lv_color_hex(COL_BG), 0);
        lv_obj_set_style_bg_opa(r.bg, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(r.bg, 4, 0);

        r.sym = ui_label(cont, "", COL_WHITE, &font_med_16);
        lv_obj_set_width(r.sym, W_SYM);
        lv_label_set_long_mode(r.sym, LV_LABEL_LONG_DOT);
        lv_obj_set_pos(r.sym, X_SYM, ty);

        r.qty_avg = ui_label(cont, "", COL_SYMBOL, &font_med_16);
        lv_obj_set_width(r.qty_avg, W_QTY);
        lv_label_set_long_mode(r.qty_avg, LV_LABEL_LONG_DOT);
        lv_obj_set_pos(r.qty_avg, X_QTY, ty);

        r.val = ui_label(cont, "", COL_TEXT, &font_med_16);
        lv_obj_set_width(r.val, W_VAL);
        lv_obj_set_style_text_align(r.val, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(r.val, X_VAL, ty);

        r.pnl_usd = ui_label(cont, "", COL_VALUE, &font_med_16);
        lv_obj_set_width(r.pnl_usd, W_PNL);
        lv_obj_set_style_text_align(r.pnl_usd, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(r.pnl_usd, X_PNL, ty);

        r.pnl_pct = ui_pill_create(cont, "--", COL_DIM, COL_SURFACE_HI, FONT_LABEL, 7, 2);
        lv_obj_align(r.pnl_pct.box, LV_ALIGN_TOP_RIGHT, pct_right_ofs, y + 4);

        r.sep = (i < PORT_ROWS - 1)
            ? ui_hline(cont, CARD_X + 12, y + ROW_H - 2, CARD_W - 24, COL_TRACK)
            : NULL;
    }

    create_empty_view(cont);

    screen_portfolio_update(g_ui_cfg, NULL);
    if (DBG) Serial.println("[ScrPort] Created");
    return scr;
}

void screen_portfolio_update(const AppSettings& cfg, const AssetData* prices) {
    if (!s_empty_wrap) return;

    int count = (int)cfg.port_count;
    if (count > PORT_MAX) count = PORT_MAX;
    const bool is_empty = (count <= 0);

    for (int i = 0; i < 3; i++) set_hidden(s_sum[i].box, is_empty);
    for (int i = 0; i < 5; i++) set_hidden(s_head[i], is_empty);
    set_hidden(s_head_sep, is_empty);
    set_hidden(s_empty_wrap, !is_empty);

    if (is_empty) {
        ui_set_screen_badge(SCR_PORTFOLIO, "", COL_LABEL);
        for (int i = 0; i < PORT_ROWS; i++) {
            set_hidden(s_rows[i].bg, true);
            set_hidden(s_rows[i].sym, true);
            set_hidden(s_rows[i].qty_avg, true);
            set_hidden(s_rows[i].val, true);
            set_hidden(s_rows[i].pnl_usd, true);
            set_hidden(s_rows[i].pnl_pct.box, true);
            if (s_rows[i].sep) set_hidden(s_rows[i].sep, true);
        }
        return;
    }

    struct CalcPos {
        int    idx;
        bool   priced;
        double mkt_val;
        double cost;
        double unrl_pnl;
        double unrl_pct;
        double day_pnl;
        double sort_key;
    };

    CalcPos calc[PORT_MAX];
    double total_val         = 0.0;
    double total_cost_priced = 0.0;
    double total_unrl_pnl    = 0.0;
    double total_day_pnl     = 0.0;
    double total_prev_val    = 0.0;
    int    priced_count      = 0;

    for (int i = 0; i < count; i++) {
        const PortfolioPos& p = cfg.port[i];
        CalcPos& c = calc[i];
        c.idx      = i;
        c.cost     = (double)p.qty * (double)p.avg_cost;
        c.mkt_val  = 0.0;
        c.unrl_pnl = 0.0;
        c.unrl_pct = 0.0;
        c.day_pnl  = 0.0;

        const bool ok = prices && prices[i].valid && prices[i].price > 0.0f && isfinite(prices[i].price);
        c.priced = ok;
        if (ok) {
            c.mkt_val  = (double)p.qty * (double)prices[i].price;
            c.unrl_pnl = c.mkt_val - c.cost;
            c.unrl_pct = (c.cost > 0.0) ? (c.unrl_pnl / c.cost * 100.0) : 0.0;

            const double chg = isfinite(prices[i].change_pct) ? (double)prices[i].change_pct : 0.0;
            const double denom = 100.0 + chg;
            if (denom > 1.0) {
                c.day_pnl = c.mkt_val * chg / denom;
            }
            const double prev_val = c.mkt_val - c.day_pnl;

            total_val         += c.mkt_val;
            total_cost_priced += c.cost;
            total_unrl_pnl    += c.unrl_pnl;
            total_day_pnl     += c.day_pnl;
            total_prev_val    += prev_val;
            priced_count++;
            c.sort_key = c.mkt_val;
        } else {
            // Keep unpriced positions below priced ones while still ordered by cost basis
            c.sort_key = -1.0;
        }
    }

    // Sort descending by market value (priced first, then cost basis desc)
    for (int i = 1; i < count; i++) {
        CalcPos key = calc[i];
        int j = i - 1;
        while (j >= 0) {
            const bool swap = (key.priced && !calc[j].priced)
                || (key.priced == calc[j].priced && (key.priced ? (key.mkt_val > calc[j].mkt_val) : (key.cost > calc[j].cost)));
            if (!swap) break;
            calc[j + 1] = calc[j];
            j--;
        }
        calc[j + 1] = key;
    }

    // Update header badge
    char badge[20];
    if (count > PORT_ROWS) snprintf(badge, sizeof(badge), "TOP %d OF %d", PORT_ROWS, count);
    else                   snprintf(badge, sizeof(badge), "%d %s", count, count == 1 ? "POS" : "POSITIONS");
    ui_set_screen_badge(SCR_PORTFOLIO, badge, COL_LABEL);

    // ---- Summary Card 0: TOTAL VALUE ----
    char buf[32], pbuf[20];
    snprintf(pbuf, sizeof(pbuf), "%d POS", count);
    ui_pill_set(s_sum[0].pill, pbuf, COL_SYMBOL, COL_SURFACE_HI);
    lv_obj_align(s_sum[0].pill.box, LV_ALIGN_TOP_RIGHT, -10, 9);
    if (priced_count > 0) {
        fmt_usd_abs(buf, sizeof(buf), total_val, true);
        ui_label_set_text_safe(s_sum[0].val, buf);
        ui_set_color_safe(s_sum[0].val, COL_WHITE);
    } else {
        ui_label_set_text_safe(s_sum[0].val, "--");
        ui_set_color_safe(s_sum[0].val, COL_DIM);
    }

    // ---- Summary Card 1: UNREALIZED P&L ----
    if (priced_count > 0) {
        const double unrl_pct = (total_cost_priced > 0.0) ? (total_unrl_pnl / total_cost_priced * 100.0) : 0.0;
        const uint32_t fg = (total_unrl_pnl > 0.004) ? COL_UP : (total_unrl_pnl < -0.004) ? COL_DOWN : COL_TEXT;
        const uint32_t bg = (total_unrl_pnl > 0.004) ? COL_UP_BG : (total_unrl_pnl < -0.004) ? COL_DOWN_BG : COL_SURFACE_HI;

        fmt_usd_signed(buf, sizeof(buf), total_unrl_pnl, true);
        ui_label_set_text_safe(s_sum[1].val, buf);
        ui_set_color_safe(s_sum[1].val, fg);

        ui_fmt_change(pbuf, sizeof(pbuf), (float)unrl_pct);
        ui_pill_set(s_sum[1].pill, pbuf, (fg == COL_TEXT) ? COL_LABEL : fg, bg);
        lv_obj_align(s_sum[1].pill.box, LV_ALIGN_TOP_RIGHT, -10, 9);
        ui_set_bg_color_safe(s_sum[1].accent, (fg == COL_TEXT) ? COL_BORDER : fg);
    } else {
        ui_label_set_text_safe(s_sum[1].val, "--");
        ui_set_color_safe(s_sum[1].val, COL_DIM);
        ui_pill_set(s_sum[1].pill, "--", COL_DIM, COL_SURFACE_HI);
        lv_obj_align(s_sum[1].pill.box, LV_ALIGN_TOP_RIGHT, -10, 9);
        ui_set_bg_color_safe(s_sum[1].accent, COL_BORDER);
    }

    // ---- Summary Card 2: TODAY P&L ----
    if (priced_count > 0) {
        const double day_pct = (total_prev_val > 0.0) ? (total_day_pnl / total_prev_val * 100.0) : 0.0;
        const uint32_t fg = (total_day_pnl > 0.004) ? COL_UP : (total_day_pnl < -0.004) ? COL_DOWN : COL_TEXT;
        const uint32_t bg = (total_day_pnl > 0.004) ? COL_UP_BG : (total_day_pnl < -0.004) ? COL_DOWN_BG : COL_SURFACE_HI;

        fmt_usd_signed(buf, sizeof(buf), total_day_pnl, true);
        ui_label_set_text_safe(s_sum[2].val, buf);
        ui_set_color_safe(s_sum[2].val, fg);

        ui_fmt_change(pbuf, sizeof(pbuf), (float)day_pct);
        ui_pill_set(s_sum[2].pill, pbuf, (fg == COL_TEXT) ? COL_LABEL : fg, bg);
        lv_obj_align(s_sum[2].pill.box, LV_ALIGN_TOP_RIGHT, -10, 9);
        ui_set_bg_color_safe(s_sum[2].accent, (fg == COL_TEXT) ? COL_BORDER : fg);
    } else {
        ui_label_set_text_safe(s_sum[2].val, "--");
        ui_set_color_safe(s_sum[2].val, COL_DIM);
        ui_pill_set(s_sum[2].pill, "--", COL_DIM, COL_SURFACE_HI);
        lv_obj_align(s_sum[2].pill.box, LV_ALIGN_TOP_RIGHT, -10, 9);
        ui_set_bg_color_safe(s_sum[2].accent, COL_BORDER);
    }

    // ---- Bottom positions table (up to 5 visible rows) ----
    const int shown = (count > PORT_ROWS) ? PORT_ROWS : count;
    const lv_coord_t pct_right_ofs = -(SCREEN_WIDTH - X_RIGHT);

    for (int i = 0; i < PORT_ROWS; i++) {
        PortRow& r = s_rows[i];
        const bool used = (i < shown);

        set_hidden(r.bg, !used);
        set_hidden(r.sym, !used);
        set_hidden(r.qty_avg, !used);
        set_hidden(r.val, !used);
        set_hidden(r.pnl_usd, !used);
        set_hidden(r.pnl_pct.box, !used);
        if (r.sep) set_hidden(r.sep, !(used && (i + 1 < shown)));

        if (!used) continue;

        const CalcPos& c = calc[i];
        const PortfolioPos& p = cfg.port[c.idx];
        const lv_coord_t y = ROW_Y0 + i * ROW_H;

        ui_label_set_text_safe(r.sym, p.symbol[0] ? p.symbol : "--");

        char qbuf[16], abuf[20], qabuf[40];
        fmt_qty(qbuf, sizeof(qbuf), p.qty);
        ui_fmt_price(abuf, sizeof(abuf), p.avg_cost);
        snprintf(qabuf, sizeof(qabuf), "%s @ $%s", qbuf, abuf);
        ui_label_set_text_safe(r.qty_avg, qabuf);

        if (c.priced) {
            fmt_usd_abs(buf, sizeof(buf), c.mkt_val, true);
            ui_label_set_text_safe(r.val, buf);
            ui_set_color_safe(r.val, COL_TEXT);

            const uint32_t fg = (c.unrl_pnl > 0.004) ? COL_UP : (c.unrl_pnl < -0.004) ? COL_DOWN : COL_VALUE;
            const uint32_t bg = (c.unrl_pnl > 0.004) ? COL_UP_BG : (c.unrl_pnl < -0.004) ? COL_DOWN_BG : COL_SURFACE_HI;

            fmt_usd_signed(buf, sizeof(buf), c.unrl_pnl, true);
            ui_label_set_text_safe(r.pnl_usd, buf);
            ui_set_color_safe(r.pnl_usd, fg);

            ui_fmt_change(pbuf, sizeof(pbuf), (float)c.unrl_pct);
            ui_pill_set(r.pnl_pct, pbuf, (fg == COL_VALUE) ? COL_LABEL : fg, bg);
        } else {
            ui_label_set_text_safe(r.val, "--");
            ui_set_color_safe(r.val, COL_DIM);
            ui_label_set_text_safe(r.pnl_usd, "--");
            ui_set_color_safe(r.pnl_usd, COL_DIM);
            ui_pill_set(r.pnl_pct, "--", COL_DIM, COL_SURFACE_HI);
        }
        lv_obj_align(r.pnl_pct.box, LV_ALIGN_TOP_RIGHT, pct_right_ofs, y + 4);
    }
}
