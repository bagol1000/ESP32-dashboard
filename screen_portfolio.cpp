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
//     Always sums ALL 1..PORT_MAX (12) positions.
//   - Vertical 2 px COL_LINE divider at x = 330
//   - Right positions list (x = 356..794, w = 438):
//     * 1..6 positions: single page (32 px font for 1-4 rows, 28 px font for 5-6 rows).
//     * 7..12 positions: 2 pages of up to 6 rows in crisp 28 px font (46 px row height)
//       with subtle 2-bar page indicator at y = 292..297, auto-switched at half dwell time.
static const lv_coord_t SPLIT_X      = 330;
static const lv_coord_t LEFT_X       = 26;
static const lv_coord_t LEFT_W       = 284;   // x = 26..310
static const lv_coord_t LIST_X       = 356;
static const lv_coord_t LIST_W       = 438;   // x = 356..794
static const lv_coord_t LIST_Y       = 8;
static const lv_coord_t AVAIL_H_1PG  = 290;   // y = 8..298 (single page)
static const lv_coord_t AVAIL_H_2PG  = 276;   // y = 8..284 (leaves room for page indicator at y = 292)

// Right-list columns across 438 px:
//   Symbol left (x = 0..136) | Market value right-aligned at 290 | P&L % right-aligned at 438
static const lv_coord_t W_SYM        = 136;
static const lv_coord_t X_VAL        = 140;
static const lv_coord_t W_VAL        = (LIST_W - 148) - X_VAL;  // 150 (right edge at 290)
static const lv_coord_t W_PCT        = 144;                     // fits "+142,5%" in STD_FONT_32

struct PortRow {
    StdRow    row;
    lv_obj_t* sym;
    lv_obj_t* val;
    lv_obj_t* pct;
};

struct CalcPos {
    char   symbol[WL_SYMBOL_LEN];
    bool   priced;
    double mkt_val;
    double cost;
    double unrl_pnl;
    double unrl_pct;
    double day_pnl;
};

static lv_obj_t*        s_main        = NULL;
static lv_obj_t*        s_total_val   = NULL;
static lv_obj_t*        s_unrl_usd    = NULL;
static lv_obj_t*        s_unrl_pct    = NULL;
static lv_obj_t*        s_day_lbl     = NULL;
static lv_obj_t*        s_day_val     = NULL;
static const lv_font_t* s_total_font  = NULL;

static PortRow          s_rows[PORT_PAGE_SIZE];
static lv_obj_t*        s_page_bar[2] = {NULL, NULL};
static int              s_last_vis    = 0;
static bool             s_last_paged  = false;
static StdEmptyState    s_empty       = {NULL, NULL, NULL};

static CalcPos          s_sorted[PORT_MAX];
static int              s_count       = 0;
static int              s_page        = 0;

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

static void layout_rows(int vis_n, bool paged) {
    if (vis_n < 1) vis_n = 1;
    if (vis_n > PORT_PAGE_SIZE) vis_n = PORT_PAGE_SIZE;
    if (s_last_vis == vis_n && s_last_paged == paged) return;
    s_last_vis   = vis_n;
    s_last_paged = paged;

    const lv_font_t* font;
    lv_coord_t row_h;
    if (paged) {
        // Keep uniform 6-row rhythm across both pages so page 2 never jumps visually
        font  = STD_FONT_28;
        row_h = AVAIL_H_2PG / PORT_PAGE_SIZE; // 46 px
    } else if (vis_n <= 4) {
        font  = STD_FONT_32;
        row_h = AVAIL_H_1PG / vis_n;
        if (row_h > 72) row_h = 72;
    } else {
        font  = STD_FONT_28;
        row_h = AVAIL_H_1PG / vis_n;          // 58 px (5 rows) or 48 px (6 rows)
    }

    for (int i = 0; i < PORT_PAGE_SIZE; i++) {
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

static void render_current_page() {
    if (!s_main || s_count <= 0) return;

    const bool paged = (s_count > PORT_PAGE_SIZE);
    const int  page  = paged ? (s_page & 1) : 0;
    const int  start = page * PORT_PAGE_SIZE;
    int vis_n = s_count - start;
    if (vis_n < 0) vis_n = 0;
    if (vis_n > PORT_PAGE_SIZE) vis_n = PORT_PAGE_SIZE;

    layout_rows(vis_n > 0 ? vis_n : 1, paged);

    char buf[32];
    for (int i = 0; i < PORT_PAGE_SIZE; i++) {
        PortRow& r = s_rows[i];
        const bool used = (i < vis_n);
        set_hidden(r.row.root, !used);
        if (!used) continue;

        if (r.row.div) set_hidden(r.row.div, (i == vis_n - 1));

        const CalcPos& c = s_sorted[start + i];
        ui_label_set_text_safe(r.sym, c.symbol[0] ? c.symbol : STD_EMDASH);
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

    for (int p = 0; p < 2; p++) {
        if (!s_page_bar[p]) continue;
        set_hidden(s_page_bar[p], !paged);
        if (paged) {
            ui_set_bg_color_safe(s_page_bar[p], (p == page) ? COL_ACCENT : COL_LINE);
        }
    }
}

lv_obj_t* screen_portfolio_create() {
    lv_obj_t* scr = NULL;
    lv_obj_t* safe = std_screen_create(&scr, COL_BG);
    std_screen_mark_fullbleed(SCR_PORTFOLIO, true);

    memset(s_rows, 0, sizeof(s_rows));
    memset(s_sorted, 0, sizeof(s_sorted));
    s_last_vis   = 0;
    s_last_paged = false;
    s_count      = 0;
    s_page       = 0;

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

    // ---- Right Positions List (pre-created for PORT_PAGE_SIZE = 6 rows per page) ----
    const lv_coord_t init_h = 72;
    for (int i = 0; i < PORT_PAGE_SIZE; i++) {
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

    // Subtle 2-page indicator centered below the right list (y = 292..297, visible when > 6 positions)
    const lv_coord_t ind_w = 24;
    const lv_coord_t ind_gap = 8;
    const lv_coord_t ind_x0 = LIST_X + (LIST_W - (2 * ind_w + ind_gap)) / 2;
    for (int p = 0; p < 2; p++) {
        s_page_bar[p] = std_box(s_main, ind_x0 + p * (ind_w + ind_gap), 292, ind_w, 5, COL_LINE, 2);
        lv_obj_add_flag(s_page_bar[p], LV_OBJ_FLAG_HIDDEN);
    }

    layout_rows(4, false);

    // ---- Empty state ----
    s_empty = std_empty_create(safe, STD_SCREEN_W, STD_CONTENT_H,
                               "Portfel jest pusty",
                               "Dodaj pozycje w aplikacji Finboard");

    screen_portfolio_update(g_ui_cfg, NULL);
    if (DBG) Serial.println("[ScrPort] Created (Standard 12-pos paginated)");
    return scr;
}

void screen_portfolio_update(const AppSettings& cfg, const AssetData* prices) {
    if (!s_main || !s_empty.root) return;

    int count = (int)cfg.port_count;
    if (count > PORT_MAX) count = PORT_MAX;
    s_count = count;

    if (count <= 0) {
        s_page = 0;
        set_hidden(s_main, true);
        set_hidden(s_empty.root, false);
        return;
    }

    set_hidden(s_empty.root, true);
    set_hidden(s_main, false);

    double total_val         = 0.0;
    double total_cost_priced = 0.0;
    double total_unrl_pnl    = 0.0;
    double total_day_pnl     = 0.0;
    int    priced_count      = 0;

    for (int i = 0; i < count; i++) {
        const PortfolioPos& p = cfg.port[i];
        CalcPos& c = s_sorted[i];
        memset(&c, 0, sizeof(c));
        strncpy(c.symbol, p.symbol, WL_SYMBOL_LEN - 1);
        c.cost = (double)p.qty * (double)p.avg_cost;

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
        CalcPos key = s_sorted[i];
        int j = i - 1;
        while (j >= 0) {
            const bool swap = (key.priced && !s_sorted[j].priced)
                || (key.priced == s_sorted[j].priced && (key.priced ? (key.mkt_val > s_sorted[j].mkt_val) : (key.cost > s_sorted[j].cost)));
            if (!swap) break;
            s_sorted[j + 1] = s_sorted[j];
            j--;
        }
        s_sorted[j + 1] = key;
    }

    // ---- Update Left Summary (always sums all 1..12 positions) ----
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

    if (count <= PORT_PAGE_SIZE) s_page = 0;
    render_current_page();
}

void screen_portfolio_set_page(int page) {
    const int clamped = (s_count > PORT_PAGE_SIZE) ? (page & 1) : 0;
    if (s_page == clamped) return;
    s_page = clamped;
    render_current_page();
}

void screen_portfolio_on_enter() {
    s_page = 0;
    render_current_page();
}
