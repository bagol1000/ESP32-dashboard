#include <Arduino.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "screen_portfolio.h"
#include "ui_common.h"
#include "ui_std.h"

// Redesigned Standard Portfolio (finboard-handoff/prototyp/Lcd.dc.html):
// Full-bleed 820 x 306 canvas split into:
//   - Left summary column (x = 0..329, w = 330): "Portfel", total value, unrealized $ & %, today $
//   - Vertical 2 px COL_LINE divider at x = 330
//   - Right positions list (x = 356..794, w = 438): all PORT_MAX (8) positions with adaptive font/height
static const lv_coord_t SPLIT_X    = 330;
static const lv_coord_t LEFT_X     = 26;
static const lv_coord_t LEFT_W     = 284;   // x = 26..310
static const lv_coord_t LIST_X     = 356;
static const lv_coord_t LIST_W     = 438;   // x = 356..794
static const lv_coord_t LIST_Y     = 8;
static const lv_coord_t AVAIL_H    = 290;   // y = 8..298 (<= 305)

// Right-list columns across 438 px:
//   Symbol left (x = 0..152) | Market value right-aligned at w - 122 = 316 | P&L % right-aligned at 438
static const lv_coord_t W_SYM      = 152;
static const lv_coord_t X_VAL      = 156;
static const lv_coord_t W_VAL      = (LIST_W - 122) - X_VAL;  // 160 (right edge at 316 = LIST_W - 122)
static const lv_coord_t W_PCT      = 118;                     // right-aligned to LIST_W = 438

struct PortRow {
    StdRow    row;
    lv_obj_t* sym;
    lv_obj_t* val;
    lv_obj_t* pct;
};

static lv_obj_t*        s_main        = NULL;
static lv_obj_t*        s_total_val   = NULL;
static lv_obj_t*        s_unrl_usd    = NULL;
static lv_obj_t*        s_unrl_pct    = NULL;
static lv_obj_t*        s_day_lbl     = NULL;
static lv_obj_t*        s_day_val     = NULL;
static const lv_font_t* s_total_font  = NULL;

static PortRow          s_rows[PORT_MAX];
static int              s_last_count  = 0;
static StdEmptyState    s_empty       = {NULL, NULL, NULL};

static void set_hidden(lv_obj_t* o, bool hidden) {
    if (!o) return;
    if (hidden) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    else        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static uint32_t pnl_color(double v) {
    if (v > 0.004)  return COL_UP;
    if (v < -0.004) return COL_DOWN;
    return COL_MUTE;
}

static void layout_rows(int n) {
    if (n < 1) n = 1;
    if (n > PORT_MAX) n = PORT_MAX;
    if (s_last_count == n) return;
    s_last_count = n;

    const lv_font_t* font;
    lv_coord_t row_h = (lv_coord_t)(AVAIL_H / n);
    if (n <= 4) {
        font = STD_FONT_32;
        if (row_h > 72) row_h = 72;
    } else if (n <= 6) {
        font = STD_FONT_28;
    } else {
        font = STD_FONT_24;
    }

    for (int i = 0; i < PORT_MAX; i++) {
        PortRow& r = s_rows[i];
        if (!r.row.root) continue;

        const lv_coord_t y = LIST_Y + i * row_h;
        lv_obj_set_pos(r.row.root, LIST_X, y);
        lv_obj_set_size(r.row.root, LIST_W, row_h);

        if (r.row.div) {
            lv_obj_set_pos(r.row.div, 0, row_h - HAIRLINE_H);
            lv_obj_set_size(r.row.div, LIST_W, HAIRLINE_H);
        }

        lv_obj_set_style_text_font(r.sym, font, 0);
        lv_obj_set_style_text_font(r.val, font, 0);
        lv_obj_set_style_text_font(r.pct, font, 0);

        lv_obj_align(r.sym, LV_ALIGN_LEFT_MID,  0,     -1);
        lv_obj_align(r.val, LV_ALIGN_LEFT_MID,  X_VAL, -1);
        lv_obj_align(r.pct, LV_ALIGN_RIGHT_MID, 0,     -1);
    }
}

lv_obj_t* screen_portfolio_create() {
    lv_obj_t* scr = NULL;
    lv_obj_t* safe = std_screen_create(&scr, COL_BG);
    std_screen_mark_fullbleed(SCR_PORTFOLIO, true);

    memset(s_rows, 0, sizeof(s_rows));
    s_last_count = 0;

    s_main = std_box(safe, 0, 0, STD_SCREEN_W, STD_CONTENT_H, COL_BG, 0);

    // Vertical 2 px split divider between summary and positions
    std_vline(s_main, SPLIT_X, 0, STD_CONTENT_H, COL_LINE);

    // ---- Left Summary Column ----
    lv_obj_t* title = std_label(s_main, "Portfel", COL_MUTE, STD_FONT_24);
    lv_obj_set_pos(title, LEFT_X, 20);

    s_total_font = STD_FONT_54;
    s_total_val = std_label(s_main, STD_EMDASH, COL_TEXT, s_total_font);
    lv_obj_set_width(s_total_val, LEFT_W);
    lv_label_set_long_mode(s_total_val, LV_LABEL_LONG_CLIP);
    lv_obj_set_pos(s_total_val, LEFT_X, 52);

    s_unrl_usd = std_label(s_main, STD_EMDASH, COL_MUTE, STD_FONT_32);
    lv_obj_set_width(s_unrl_usd, LEFT_W);
    lv_label_set_long_mode(s_unrl_usd, LV_LABEL_LONG_CLIP);
    lv_obj_set_pos(s_unrl_usd, LEFT_X, 122);

    s_unrl_pct = std_label(s_main, STD_EMDASH, COL_MUTE, STD_FONT_32);
    lv_obj_set_width(s_unrl_pct, LEFT_W);
    lv_label_set_long_mode(s_unrl_pct, LV_LABEL_LONG_CLIP);
    lv_obj_set_pos(s_unrl_pct, LEFT_X, 160);

    s_day_lbl = std_label(s_main, "Dzi\xC5\x9B ", COL_MUTE, STD_FONT_28);
    lv_obj_set_pos(s_day_lbl, LEFT_X, 256);
    lv_obj_update_layout(s_day_lbl);

    s_day_val = std_label(s_main, STD_EMDASH, COL_MUTE, STD_FONT_28);
    lv_obj_align_to(s_day_val, s_day_lbl, LV_ALIGN_OUT_RIGHT_MID, 0, 0);

    // ---- Right Positions List (pre-created for all PORT_MAX = 8 positions) ----
    const lv_coord_t init_h = 72;
    for (int i = 0; i < PORT_MAX; i++) {
        PortRow& r = s_rows[i];
        r.row = std_row_create(s_main, LIST_X, LIST_Y + i * init_h, LIST_W, init_h, true);

        r.sym = std_label(r.row.root, "", COL_TEXT, STD_FONT_32);
        lv_obj_set_width(r.sym, W_SYM);
        lv_label_set_long_mode(r.sym, LV_LABEL_LONG_DOT);

        r.val = std_label(r.row.root, "", COL_MUTE, STD_FONT_32);
        lv_obj_set_width(r.val, W_VAL);
        lv_obj_set_style_text_align(r.val, LV_TEXT_ALIGN_RIGHT, 0);
        lv_label_set_long_mode(r.val, LV_LABEL_LONG_CLIP);

        r.pct = std_label(r.row.root, "", COL_MUTE, STD_FONT_32);
        lv_obj_set_width(r.pct, W_PCT);
        lv_obj_set_style_text_align(r.pct, LV_TEXT_ALIGN_RIGHT, 0);
        lv_label_set_long_mode(r.pct, LV_LABEL_LONG_CLIP);
    }

    layout_rows(4);

    // ---- Empty state ----
    s_empty = std_empty_create(safe, STD_SCREEN_W, STD_CONTENT_H,
                               "Portfel jest pusty",
                               "Dodaj pozycje w aplikacji Finboard");

    screen_portfolio_update(g_ui_cfg, NULL);
    if (DBG) Serial.println("[ScrPort] Created (Standard Lcd.dc.html)");
    return scr;
}

void screen_portfolio_update(const AppSettings& cfg, const AssetData* prices) {
    if (!s_main || !s_empty.root) return;

    int count = (int)cfg.port_count;
    if (count > PORT_MAX) count = PORT_MAX;

    if (count <= 0) {
        set_hidden(s_main, true);
        set_hidden(s_empty.root, false);
        return;
    }

    set_hidden(s_empty.root, true);
    set_hidden(s_main, false);

    struct CalcPos {
        int    idx;
        bool   priced;
        double mkt_val;
        double cost;
        double unrl_pnl;
        double unrl_pct;
        double day_pnl;
    };

    CalcPos calc[PORT_MAX];
    double total_val         = 0.0;
    double total_cost_priced = 0.0;
    double total_unrl_pnl    = 0.0;
    double total_day_pnl     = 0.0;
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

            total_val         += c.mkt_val;
            total_cost_priced += c.cost;
            total_unrl_pnl    += c.unrl_pnl;
            total_day_pnl     += c.day_pnl;
            priced_count++;
        }
    }

    // Sort descending by market value (priced first, then unpriced by cost basis desc)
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

    // ---- Update Left Summary ----
    char buf[32];
    if (priced_count > 0) {
        const lv_font_t* want_font = (total_val >= 1000000.0) ? STD_FONT_44N : STD_FONT_54;
        if (s_total_font != want_font) {
            s_total_font = want_font;
            lv_obj_set_style_text_font(s_total_val, want_font, 0);
        }
        std_fmt_usd(buf, sizeof(buf), (float)total_val, false, 0);
        ui_label_set_text_safe(s_total_val, buf);
        ui_set_color_safe(s_total_val, COL_TEXT);

        const uint32_t unrl_col = pnl_color(total_unrl_pnl);
        std_fmt_usd(buf, sizeof(buf), (float)total_unrl_pnl, true, 0);
        ui_label_set_text_safe(s_unrl_usd, buf);
        ui_set_color_safe(s_unrl_usd, unrl_col);

        if (total_cost_priced > 0.0) {
            const double unrl_pct = total_unrl_pnl / total_cost_priced * 100.0;
            std_fmt_pct(buf, sizeof(buf), (float)unrl_pct, 2);
            ui_label_set_text_safe(s_unrl_pct, buf);
            ui_set_color_safe(s_unrl_pct, unrl_col);
        } else {
            ui_label_set_text_safe(s_unrl_pct, STD_EMDASH);
            ui_set_color_safe(s_unrl_pct, COL_MUTE);
        }

        const int day_dec = (fabs(total_day_pnl) >= 100000.0) ? 0 : 2;
        std_fmt_usd(buf, sizeof(buf), (float)total_day_pnl, true, day_dec);
        ui_label_set_text_safe(s_day_val, buf);
        ui_set_color_safe(s_day_val, pnl_color(total_day_pnl));
    } else {
        if (s_total_font != STD_FONT_54) {
            s_total_font = STD_FONT_54;
            lv_obj_set_style_text_font(s_total_val, STD_FONT_54, 0);
        }
        ui_label_set_text_safe(s_total_val, STD_EMDASH);
        ui_set_color_safe(s_total_val, COL_MUTE);

        ui_label_set_text_safe(s_unrl_usd, STD_EMDASH);
        ui_set_color_safe(s_unrl_usd, COL_MUTE);

        ui_label_set_text_safe(s_unrl_pct, STD_EMDASH);
        ui_set_color_safe(s_unrl_pct, COL_MUTE);

        ui_label_set_text_safe(s_day_val, STD_EMDASH);
        ui_set_color_safe(s_day_val, COL_MUTE);
    }

    // ---- Update Right Positions List (all PORT_MAX = 8 supported) ----
    layout_rows(count);

    for (int i = 0; i < PORT_MAX; i++) {
        PortRow& r = s_rows[i];
        const bool used = (i < count);
        set_hidden(r.row.root, !used);
        if (!used) continue;

        if (r.row.div) set_hidden(r.row.div, (i == count - 1));

        const CalcPos& c = calc[i];
        const PortfolioPos& p = cfg.port[c.idx];

        ui_label_set_text_safe(r.sym, p.symbol[0] ? p.symbol : STD_EMDASH);
        ui_set_color_safe(r.sym, COL_TEXT);

        if (c.priced) {
            std_fmt_usd(buf, sizeof(buf), (float)c.mkt_val, false, 0);
            ui_label_set_text_safe(r.val, buf);
            ui_set_color_safe(r.val, COL_MUTE);

            if (c.cost > 0.0) {
                std_fmt_pct(buf, sizeof(buf), (float)c.unrl_pct, 1);
                ui_label_set_text_safe(r.pct, buf);
                ui_set_color_safe(r.pct, pnl_color(c.unrl_pnl));
            } else {
                ui_label_set_text_safe(r.pct, STD_EMDASH);
                ui_set_color_safe(r.pct, COL_MUTE);
            }
        } else {
            ui_label_set_text_safe(r.val, STD_EMDASH);
            ui_set_color_safe(r.val, COL_MUTE);
            ui_label_set_text_safe(r.pct, STD_EMDASH);
            ui_set_color_safe(r.pct, COL_MUTE);
        }
    }
}
