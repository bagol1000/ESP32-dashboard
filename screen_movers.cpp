#include <Arduino.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "screen_movers.h"
#include "ui_common.h"
#include "ui_std.h"

// Redesigned Standard NASDAQ Movers (finboard-handoff/prototyp/Lcd.dc.html):
// Full-bleed 820 x 306 safe canvas (above the 5 px bottom progress bar & 9 px pure-black guard band).
// Top breadth bar ("{adv} rośnie" | split bar | "{dec} spada") + 2-column Top 3 Gainers / Top 3 Losers.
// Zero dynamic LVGL object creation/deletion in update(), zero alpha blending, >= 2 px dividers.

static const lv_coord_t BAR_X      = 176;
static const lv_coord_t BAR_Y      = 26;
static const lv_coord_t BAR_W      = 468;   // 176..644
static const lv_coord_t BAR_H      = 16;
static const lv_coord_t BAR_GAP    = 4;

static const lv_coord_t COL_LEFT_X = 28;    // 28..384 (w = 356)
static const lv_coord_t COL_RGT_X  = 436;   // 436..792 (w = 356)
static const lv_coord_t COL_DIV_X  = 409;   // 2 px divider at 409..410
static const lv_coord_t COL_DIV_Y  = 68;
static const lv_coord_t COL_DIV_H  = 224;   // 68..291

static const lv_coord_t ROW_Y0     = 76;
static const lv_coord_t ROW_STEP   = 74;    // 76, 150, 224

static const lv_coord_t SYM_W      = 108;   // col_x .. col_x + 108 (steps to 32/28 px for wide 5-char tickers)
static const lv_coord_t PRICE_X    = 110;
static const lv_coord_t PRICE_W    = 94;    // right-aligned at col_x + 204 (fits $452,10 in 24 px, $1 234,56 in 20 px)
static const lv_coord_t PCT_X_OFS  = 208;   // col_x + 208 .. col_x + 356
static const lv_coord_t PCT_W      = 148;

struct MoverRow {
    lv_obj_t* sym;
    lv_obj_t* price;
    lv_obj_t* chg;
};

static MoverRow      s_rows[6];             // 0..2 gainers, 3..5 losers
static lv_obj_t*     s_br_adv     = NULL;
static lv_obj_t*     s_br_dec     = NULL;
static lv_obj_t*     s_br_neutral = NULL;
static lv_obj_t*     s_br_up      = NULL;
static lv_obj_t*     s_br_dn      = NULL;
static StdEmptyState s_empty      = {NULL, NULL, NULL};

static AssetData     s_sorted[ALL_STOCK_MAX];
static int           s_sorted_count = 0;

static void sort_by_change_desc(AssetData* arr, int n) {
    for (int i = 0; i < n - 1; i++) {
        for (int j = 0; j < n - i - 1; j++) {
            if (arr[j].change_pct < arr[j + 1].change_pct) {
                AssetData tmp = arr[j];
                arr[j] = arr[j + 1];
                arr[j + 1] = tmp;
            }
        }
    }
}

static void create_column(lv_obj_t* parent, lv_coord_t col_x, int first_row) {
    // Baseline-align STD_FONT_24 price with STD_FONT_36B ticker and %
    const lv_coord_t price_y_ofs =
        (lv_coord_t)((STD_FONT_36B->line_height - STD_FONT_36B->base_line) -
                     (STD_FONT_24->line_height  - STD_FONT_24->base_line));

    for (int r = 0; r < 3; r++) {
        MoverRow& row = s_rows[first_row + r];
        const lv_coord_t row_y = ROW_Y0 + r * ROW_STEP;

        row.sym = std_label(parent, "", COL_TEXT, STD_FONT_36B);
        lv_obj_set_pos(row.sym, col_x, row_y);
        lv_obj_set_width(row.sym, SYM_W);
        lv_label_set_long_mode(row.sym, LV_LABEL_LONG_CLIP);

        row.price = std_label(parent, "", COL_MUTE, STD_FONT_24);
        lv_obj_set_pos(row.price, col_x + PRICE_X, row_y + price_y_ofs);
        lv_obj_set_width(row.price, PRICE_W);
        lv_label_set_long_mode(row.price, LV_LABEL_LONG_CLIP);
        lv_obj_set_style_text_align(row.price, LV_TEXT_ALIGN_RIGHT, 0);

        row.chg = std_label(parent, "", COL_MUTE, STD_FONT_36B);
        lv_obj_set_pos(row.chg, col_x + PCT_X_OFS, row_y);
        lv_obj_set_width(row.chg, PCT_W);
        lv_label_set_long_mode(row.chg, LV_LABEL_LONG_CLIP);
        lv_obj_set_style_text_align(row.chg, LV_TEXT_ALIGN_RIGHT, 0);
    }
}

lv_obj_t* screen_movers_create() {
    lv_obj_t* scr = NULL;
    lv_obj_t* safe = std_screen_create(&scr, COL_BG);
    std_screen_mark_fullbleed(SCR_MOVERS, true);

    memset(s_rows, 0, sizeof(s_rows));

    // Top Breadth Bar (y = 18..50, x = 28..792)
    s_br_adv = std_label(safe, "0 ro\xC5\x9Bnie", COL_UP, STD_FONT_28);
    lv_obj_set_pos(s_br_adv, 28, 18);

    s_br_dec = std_label(safe, "0 spada", COL_DOWN, STD_FONT_28);
    lv_obj_set_pos(s_br_dec, 652, 18);
    lv_obj_set_width(s_br_dec, 140);
    lv_obj_set_style_text_align(s_br_dec, LV_TEXT_ALIGN_RIGHT, 0);

    // Split bar (x = 176..644, w = 468, h = 16, y = 26)
    s_br_neutral = std_box(safe, BAR_X, BAR_Y, BAR_W, BAR_H, COL_LINE, 0);

    s_br_up = std_box(safe, BAR_X, BAR_Y, 0, BAR_H, COL_UP, 0);
    lv_obj_add_flag(s_br_up, LV_OBJ_FLAG_HIDDEN);

    s_br_dn = std_box(safe, BAR_X + BAR_W, BAR_Y, 0, BAR_H, COL_DOWN, 0);
    lv_obj_add_flag(s_br_dn, LV_OBJ_FLAG_HIDDEN);

    // Bottom 2-Column Movers Grid (y = 66..296)
    std_vline(safe, COL_DIV_X, COL_DIV_Y, COL_DIV_H, COL_LINE);
    create_column(safe, COL_LEFT_X, 0);
    create_column(safe, COL_RGT_X,  3);

    // Loading / empty state overlay shown until valid stocks arrive
    s_empty = std_empty_create(safe, STD_SCREEN_W, STD_CONTENT_H,
                               "\xC5\x81" "adowanie notowa\xC5\x84 NASDAQ...");

    if (DBG) Serial.println("[ScrMovers] Created (Standard Lcd.dc.html)");
    return scr;
}

static void update_breadth(int adv, int dec) {
    if (!s_br_adv || !s_br_dec || !s_br_neutral || !s_br_up || !s_br_dn) return;

    char buf[24];
    snprintf(buf, sizeof(buf), "%d ro\xC5\x9Bnie", adv);
    ui_label_set_text_safe(s_br_adv, buf);

    snprintf(buf, sizeof(buf), "%d spada", dec);
    ui_label_set_text_safe(s_br_dec, buf);

    const int active = adv + dec;
    if (active <= 0) {
        lv_obj_clear_flag(s_br_neutral, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_br_up, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_br_dn, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    lv_obj_add_flag(s_br_neutral, LV_OBJ_FLAG_HIDDEN);

    if (adv > 0 && dec > 0) {
        const lv_coord_t usable_w = BAR_W - BAR_GAP;
        lv_coord_t up_w = (lv_coord_t)lroundf((float)adv * (float)usable_w / (float)active);
        if (up_w < 4) up_w = 4;
        if (up_w > usable_w - 4) up_w = usable_w - 4;
        const lv_coord_t dn_w = usable_w - up_w;
        const lv_coord_t dn_x = BAR_X + up_w + BAR_GAP;

        if (lv_obj_get_x(s_br_up) != BAR_X)    lv_obj_set_x(s_br_up, BAR_X);
        if (lv_obj_get_width(s_br_up) != up_w) lv_obj_set_width(s_br_up, up_w);
        lv_obj_clear_flag(s_br_up, LV_OBJ_FLAG_HIDDEN);

        if (lv_obj_get_x(s_br_dn) != dn_x)     lv_obj_set_x(s_br_dn, dn_x);
        if (lv_obj_get_width(s_br_dn) != dn_w) lv_obj_set_width(s_br_dn, dn_w);
        lv_obj_clear_flag(s_br_dn, LV_OBJ_FLAG_HIDDEN);
    } else if (adv > 0) {
        if (lv_obj_get_x(s_br_up) != BAR_X)     lv_obj_set_x(s_br_up, BAR_X);
        if (lv_obj_get_width(s_br_up) != BAR_W) lv_obj_set_width(s_br_up, BAR_W);
        lv_obj_clear_flag(s_br_up, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_br_dn, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_br_up, LV_OBJ_FLAG_HIDDEN);
        if (lv_obj_get_x(s_br_dn) != BAR_X)     lv_obj_set_x(s_br_dn, BAR_X);
        if (lv_obj_get_width(s_br_dn) != BAR_W) lv_obj_set_width(s_br_dn, BAR_W);
        lv_obj_clear_flag(s_br_dn, LV_OBJ_FLAG_HIDDEN);
    }
}

static void update_row(MoverRow& r, const AssetData* a) {
    if (!r.sym || !r.price || !r.chg) return;

    if (!a) {
        ui_label_set_text_safe(r.sym, "");
        ui_label_set_text_safe(r.price, "");
        ui_label_set_text_safe(r.chg, "");
        return;
    }

    const size_t slen = strlen(a->symbol);
    const lv_font_t* sf = STD_FONT_36B;
    if (lv_txt_get_width(a->symbol, (uint32_t)slen, STD_FONT_36B, 0, LV_TEXT_FLAG_NONE) > SYM_W) {
        sf = (lv_txt_get_width(a->symbol, (uint32_t)slen, STD_FONT_32, 0, LV_TEXT_FLAG_NONE) <= SYM_W)
             ? STD_FONT_32 : STD_FONT_28;
    }
    if (lv_obj_get_style_text_font(r.sym, 0) != sf) lv_obj_set_style_text_font(r.sym, sf, 0);
    ui_label_set_text_safe(r.sym, a->symbol);

    char pbuf[24];
    if (a->price > 0.0f && isfinite(a->price)) {
        std_fmt_usd(pbuf, sizeof(pbuf), a->price, false, 2);
    } else {
        pbuf[0] = '\0';
    }
    const lv_font_t* pf = (pbuf[0] && lv_txt_get_width(pbuf, (uint32_t)strlen(pbuf), STD_FONT_24, 0, LV_TEXT_FLAG_NONE) > PRICE_W)
                          ? STD_FONT_20N : STD_FONT_24;
    if (lv_obj_get_style_text_font(r.price, 0) != pf) lv_obj_set_style_text_font(r.price, pf, 0);
    ui_label_set_text_safe(r.price, pbuf);

    char cbuf[16];
    std_fmt_pct(cbuf, sizeof(cbuf), a->change_pct, 2);
    const float ap = fabsf(a->change_pct);
    const lv_font_t* cf = (ap >= 100.0f) ? STD_FONT_28 : (ap >= 10.0f) ? STD_FONT_32 : STD_FONT_36B;
    if (lv_obj_get_style_text_font(r.chg, 0) != cf) lv_obj_set_style_text_font(r.chg, cf, 0);
    ui_label_set_text_safe(r.chg, cbuf);
    ui_set_color_safe(r.chg, std_change_color(a->change_pct));
}

void screen_movers_update(const AssetData* all_stocks, int count) {
    if (!all_stocks || count <= 0) return;

    s_sorted_count = 0;
    int adv = 0, dec = 0;
    for (int i = 0; i < count && s_sorted_count < ALL_STOCK_MAX; i++) {
        if (!all_stocks[i].valid || !isfinite(all_stocks[i].change_pct)) continue;
        s_sorted[s_sorted_count++] = all_stocks[i];
        if (all_stocks[i].change_pct > 0.0f)      adv++;
        else if (all_stocks[i].change_pct < 0.0f) dec++;
    }

    if (s_sorted_count == 0) {
        if (s_empty.root) lv_obj_clear_flag(s_empty.root, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    if (s_empty.root) lv_obj_add_flag(s_empty.root, LV_OBJ_FLAG_HIDDEN);

    update_breadth(adv, dec);
    sort_by_change_desc(s_sorted, s_sorted_count);

    const AssetData* shown[6] = {NULL};
    for (int i = 0; i < 3; i++) {
        if (i < s_sorted_count) shown[i] = &s_sorted[i];
        const int src = s_sorted_count - 1 - i;
        if (src >= 3 && src < s_sorted_count) shown[3 + i] = &s_sorted[src]; // never repeat a gainer
    }

    for (int i = 0; i < 6; i++) {
        update_row(s_rows[i], shown[i]);
    }
}

void screen_movers_set_index(const AssetData& idx) {
    // Standard Lcd.dc.html Movers shows breadth + top 3 gainers/losers without an index badge.
    (void)idx;
}

void screen_movers_on_enter() {
    // Static layout with instant breadth bar; kept for public API parity.
}
