#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include "screen_movers.h"
#include "ui_common.h"

// Top market breadth strip + two columns (gainers | losers), 3 rows each
static const lv_coord_t HALF   = SCREEN_WIDTH / 2;         // 410
static const lv_coord_t PX     = 24;
static const lv_coord_t FULL_W = SCREEN_WIDTH - 2 * PX;    // 772
static const lv_coord_t ROW_Y  = 74;
static const lv_coord_t ROW_H  = 66;
static const lv_coord_t BAR_X  = PX + 22 + 10;             // 56, right of 22x22 rank badge
static const lv_coord_t BAR_W  = HALF - BAR_X - PX;        // 330

struct MoverRow {
    lv_obj_t*  sym;
    lv_obj_t*  price;
    UiPill     chg;
    lv_obj_t*  bar;
    lv_coord_t target_w;
};
static MoverRow s_rows[6];   // 0-2 gainers, 3-5 losers

static lv_obj_t* s_br_adv = NULL;
static lv_obj_t* s_br_mid = NULL;
static lv_obj_t* s_br_dec = NULL;
static lv_obj_t* s_br_up  = NULL;
static lv_obj_t* s_br_dn  = NULL;

static AssetData s_sorted[ALL_STOCK_MAX];
static int       s_sorted_count = 0;
static AssetData s_ndx_idx      = {};

static void sort_by_change_desc(AssetData* arr, int n) {
    for (int i = 0; i < n - 1; i++)
        for (int j = 0; j < n - i - 1; j++)
            if (arr[j].change_pct < arr[j + 1].change_pct) {
                AssetData tmp = arr[j]; arr[j] = arr[j + 1]; arr[j + 1] = tmp;
            }
}

static void bar_w_anim_cb(void* var, int32_t v) {
    lv_obj_set_width((lv_obj_t*)var, (lv_coord_t)v);
}

static void animate_bar(lv_obj_t* bar, lv_coord_t from_w, lv_coord_t to_w) {
    if (!bar) return;
    lv_anim_del(bar, bar_w_anim_cb);
    if (from_w == to_w) {
        lv_obj_set_width(bar, to_w);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, bar);
    lv_anim_set_exec_cb(&a, bar_w_anim_cb);
    lv_anim_set_values(&a, from_w, to_w);
    lv_anim_set_time(&a, 320);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

static void make_breadth_strip(lv_obj_t* cont) {
    s_br_adv = ui_caps_label(cont, "ADVANCING --", COL_UP);
    lv_obj_set_pos(s_br_adv, PX, 6);

    s_br_mid = ui_caps_label(cont, "BREADTH", COL_DIM);
    lv_obj_set_width(s_br_mid, 340);
    lv_obj_set_style_text_align(s_br_mid, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_br_mid, (SCREEN_WIDTH - 340) / 2, 6);

    s_br_dec = ui_caps_label(cont, "-- DECLINING", COL_DOWN);
    lv_obj_set_width(s_br_dec, 220);
    lv_obj_set_style_text_align(s_br_dec, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(s_br_dec, SCREEN_WIDTH - PX - 220, 6);

    lv_obj_t* track = ui_panel(cont, PX, 26, FULL_W, 6);
    lv_obj_set_style_bg_color(track, lv_color_hex(COL_TRACK), 0);
    lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(track, 3, 0);

    s_br_up = ui_panel(cont, PX, 26, 0, 6);
    lv_obj_set_style_bg_color(s_br_up, lv_color_hex(COL_UP), 0);
    lv_obj_set_style_bg_opa(s_br_up, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_br_up, 3, 0);

    s_br_dn = ui_panel(cont, PX + FULL_W, 26, 0, 6);
    lv_obj_set_style_bg_color(s_br_dn, lv_color_hex(COL_DOWN), 0);
    lv_obj_set_style_bg_opa(s_br_dn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_br_dn, 3, 0);

    ui_hline(cont, PX, 40, FULL_W, COL_DIV);
}

static void make_column(lv_obj_t* cont, lv_coord_t x0, const char* title,
                        uint32_t col, uint32_t bg, int first_row) {
    lv_obj_t* t = ui_caps_label(cont, title, col);
    lv_obj_set_pos(t, x0 + PX, 48);

    const lv_coord_t right_ofs = -(SCREEN_WIDTH - (x0 + HALF - PX));

    for (int i = 0; i < 3; i++) {
        MoverRow& r = s_rows[first_row + i];
        r.target_w = 0;
        const lv_coord_t y = ROW_Y + i * ROW_H;

        // 22x22 rounded rank badge
        lv_obj_t* badge = ui_panel(cont, x0 + PX, y + 3, 22, 22);
        lv_obj_set_style_bg_color(badge, lv_color_hex(COL_SURFACE_HI), 0);
        lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(badge, 5, 0);
        char rank[4];
        snprintf(rank, sizeof(rank), "%d", i + 1);
        lv_obj_t* rk = ui_label(badge, rank, COL_LABEL, FONT_LABEL);
        lv_obj_center(rk);

        r.sym = ui_label(cont, "--", COL_TEXT, &font_med_22);
        lv_obj_set_pos(r.sym, x0 + BAR_X, y);

        // +98 px past symbol start so 5-char tickers (e.g. CMCSA) never collide with price
        r.price = ui_label(cont, "", COL_SYMBOL, &font_med_16);
        lv_obj_set_pos(r.price, x0 + BAR_X + 98, y + 5);

        r.chg = ui_pill_create(cont, "", col, bg, &font_med_16, 7, 2);
        lv_obj_align(r.chg.box, LV_ALIGN_TOP_RIGHT, right_ofs, y + 3);
        lv_obj_add_flag(r.chg.box, LV_OBJ_FLAG_HIDDEN);

        lv_obj_t* track = ui_panel(cont, x0 + BAR_X, y + 36, BAR_W, 8);
        lv_obj_set_style_bg_color(track, lv_color_hex(COL_TRACK), 0);
        lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(track, 4, 0);

        r.bar = ui_panel(cont, x0 + BAR_X, y + 36, 0, 8);
        lv_obj_set_style_bg_color(r.bar, lv_color_hex(col), 0);
        lv_obj_set_style_bg_opa(r.bar, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(r.bar, 4, 0);
    }
}

lv_obj_t* screen_movers_create() {
    lv_obj_t* scr;
    lv_obj_t* cont = ui_screen_create(&scr);

    make_breadth_strip(cont);
    make_column(cont, 0,    "GAINERS", COL_UP,   COL_UP_BG,   0);
    ui_vline(cont, HALF, 48, CONTENT_H - 54, COL_DIV);
    make_column(cont, HALF, "LOSERS",  COL_DOWN, COL_DOWN_BG, 3);

    if (DBG) Serial.println("[ScrMovers] Created");
    return scr;
}

static void update_breadth_mid(int total) {
    if (!s_br_mid) return;
    char buf[44];
    if (s_ndx_idx.valid && isfinite(s_ndx_idx.change_pct)) {
        char cb[12];
        ui_fmt_change(cb, sizeof(cb), s_ndx_idx.change_pct);
        if (total > 0) snprintf(buf, sizeof(buf), "NASDAQ %s  \xC2\xB7  %d STOCKS", cb, total);
        else           snprintf(buf, sizeof(buf), "NASDAQ %s", cb);
        ui_set_change_color(s_br_mid, s_ndx_idx.change_pct);
    } else if (total > 0) {
        snprintf(buf, sizeof(buf), "BREADTH \xC2\xB7 %d STOCKS", total);
        ui_set_color_safe(s_br_mid, COL_DIM);
    } else {
        snprintf(buf, sizeof(buf), "BREADTH");
        ui_set_color_safe(s_br_mid, COL_DIM);
    }
    ui_label_set_text_safe(s_br_mid, buf);
}

void screen_movers_set_index(const AssetData& idx) {
    if (!idx.valid || !isfinite(idx.change_pct)) return;
    s_ndx_idx = idx;
    update_breadth_mid(s_sorted_count);
}

static void update_breadth(int adv, int dec, int total) {
    if (!s_br_adv || !s_br_up || !s_br_dn || total <= 0) return;

    char buf[32];
    snprintf(buf, sizeof(buf), "ADVANCING %d", adv);
    ui_label_set_text_safe(s_br_adv, buf);
    update_breadth_mid(total);
    snprintf(buf, sizeof(buf), "%d DECLINING", dec);
    ui_label_set_text_safe(s_br_dec, buf);

    lv_coord_t up_w = (lv_coord_t)((long)adv * FULL_W / total);
    lv_coord_t dn_w = (lv_coord_t)((long)dec * FULL_W / total);
    if (up_w + dn_w > FULL_W) dn_w = FULL_W - up_w;
    // Leave a crisp 2 px gap between advancing and declining when both sides are present
    if (up_w > 2 && dn_w > 2 && up_w + dn_w >= FULL_W - 1) {
        up_w -= 1;
        dn_w -= 1;
    }

    if (lv_obj_get_width(s_br_up) != up_w) lv_obj_set_width(s_br_up, up_w);
    const lv_coord_t dn_x = PX + FULL_W - dn_w;
    if (lv_obj_get_x(s_br_dn) != dn_x)     lv_obj_set_x(s_br_dn, dn_x);
    if (lv_obj_get_width(s_br_dn) != dn_w) lv_obj_set_width(s_br_dn, dn_w);
}

static void set_row(MoverRow& r, const AssetData* a, float max_abs) {
    if (!a) {
        ui_label_set_text_safe(r.sym, "--");
        ui_label_set_text_safe(r.price, "");
        lv_obj_add_flag(r.chg.box, LV_OBJ_FLAG_HIDDEN);
        r.target_w = 0;
        lv_anim_del(r.bar, bar_w_anim_cb);
        lv_obj_set_width(r.bar, 0);
        return;
    }

    char buf[24];
    ui_label_set_text_safe(r.sym, a->symbol);

    char pb[20];
    ui_fmt_price(pb, sizeof(pb), a->price);
    snprintf(buf, sizeof(buf), "$%s", pb);
    ui_label_set_text_safe(r.price, buf);

    ui_fmt_change(buf, sizeof(buf), a->change_pct);
    const uint32_t fg = (a->change_pct > 0.0f) ? COL_UP : (a->change_pct < 0.0f) ? COL_DOWN : COL_LABEL;
    const uint32_t bg = ui_change_bg_color(a->change_pct);
    ui_pill_set(r.chg, buf, fg, bg);
    lv_obj_clear_flag(r.chg.box, LV_OBJ_FLAG_HIDDEN);

    ui_set_bg_color_safe(r.bar, fg);
    lv_coord_t w = max_abs > 0.0f ? (lv_coord_t)(fabsf(a->change_pct) / max_abs * BAR_W + 0.5f) : 0;
    if (w < 6 && a->change_pct != 0.0f) w = 6;
    if (w > BAR_W) w = BAR_W;

    if (r.target_w != w) {
        const lv_coord_t cur_w = lv_obj_get_width(r.bar);
        r.target_w = w;
        animate_bar(r.bar, cur_w, w);
    }
}

void screen_movers_update(const AssetData* all_stocks, int count) {
    if (!all_stocks || count <= 0) return;

    s_sorted_count = 0;
    int adv = 0, dec = 0;
    for (int i = 0; i < count && s_sorted_count < ALL_STOCK_MAX; i++) {
        if (!all_stocks[i].valid) continue;
        s_sorted[s_sorted_count++] = all_stocks[i];
        if (all_stocks[i].change_pct > 0.0f)      adv++;
        else if (all_stocks[i].change_pct < 0.0f) dec++;
    }
    if (s_sorted_count < 2) return;

    update_breadth(adv, dec, s_sorted_count);
    sort_by_change_desc(s_sorted, s_sorted_count);

    const AssetData* shown[6] = {NULL};
    for (int i = 0; i < 3; i++) {
        if (i < s_sorted_count) shown[i] = &s_sorted[i];
        int src = s_sorted_count - 1 - i;
        if (src >= 3 && src < s_sorted_count) shown[3 + i] = &s_sorted[src];   // never repeat a gainer
    }

    float max_abs = 0.0f;
    for (int i = 0; i < 6; i++)
        if (shown[i] && fabsf(shown[i]->change_pct) > max_abs) max_abs = fabsf(shown[i]->change_pct);

    for (int i = 0; i < 6; i++) set_row(s_rows[i], shown[i], max_abs);
}

void screen_movers_on_enter() {
    for (int i = 0; i < 6; i++) {
        if (s_rows[i].bar && s_rows[i].target_w > 0) {
            lv_obj_set_width(s_rows[i].bar, 0);
            animate_bar(s_rows[i].bar, 0, s_rows[i].target_w);
        }
    }
}
