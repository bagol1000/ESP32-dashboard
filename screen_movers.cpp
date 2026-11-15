#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <time.h>
#include "screen_movers.h"
#include "ui_common.h"

// Two columns (gainers | losers), 3 rows each, bar length ~ |change %|
static const lv_coord_t HALF  = SCREEN_WIDTH / 2;
static const lv_coord_t PX    = 24;
static const lv_coord_t ROW_Y = 46;
static const lv_coord_t ROW_H = 74;
static const lv_coord_t BAR_X = 48;                       // relative to column
static const lv_coord_t BAR_W = HALF - BAR_X - PX;        // 338

struct MoverRow {
    lv_obj_t* sym;
    lv_obj_t* price;
    lv_obj_t* chg;
    lv_obj_t* bar;
};
static MoverRow s_rows[6];   // 0-2 gainers, 3-5 losers

static AssetData s_sorted[NASDAQ_POOL_COUNT];
static int s_sorted_count = 0;

#define ET_OFFSET_HOURS (-5)

static void sort_by_change_desc(AssetData* arr, int n) {
    for (int i = 0; i < n - 1; i++)
        for (int j = 0; j < n - i - 1; j++)
            if (arr[j].change_pct < arr[j + 1].change_pct) {
                AssetData tmp = arr[j]; arr[j] = arr[j + 1]; arr[j + 1] = tmp;
            }
}

static void make_column(lv_obj_t* cont, lv_coord_t x0, const char* title, uint32_t col, int first_row) {
    lv_obj_t* t = ui_caps_label(cont, title, col);
    lv_obj_set_pos(t, x0 + PX, 16);

    for (int i = 0; i < 3; i++) {
        MoverRow& r = s_rows[first_row + i];
        lv_coord_t y = ROW_Y + i * ROW_H;

        char rank[4];
        snprintf(rank, sizeof(rank), "%d", i + 1);
        lv_obj_t* rk = ui_label(cont, rank, COL_DIM, &font_reg_14);
        lv_obj_set_pos(rk, x0 + PX, y + 4);

        r.sym = ui_label(cont, "--", COL_TEXT, &font_reg_20);
        lv_obj_set_pos(r.sym, x0 + BAR_X, y);

        r.price = ui_label(cont, "", COL_SYMBOL, &font_reg_14);
        lv_obj_set_pos(r.price, x0 + BAR_X + 86, y + 5);

        r.chg = ui_label(cont, "", col, &font_light_20);
        lv_obj_set_width(r.chg, 120);
        lv_obj_set_style_text_align(r.chg, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(r.chg, x0 + HALF - PX - 120, y + 1);

        lv_obj_t* track = ui_panel(cont, x0 + BAR_X, y + 32, BAR_W, 4);
        lv_obj_set_style_bg_color(track, lv_color_hex(COL_TRACK), 0);
        lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);

        r.bar = ui_panel(cont, x0 + BAR_X, y + 32, 0, 4);
        lv_obj_set_style_bg_color(r.bar, lv_color_hex(col), 0);
        lv_obj_set_style_bg_opa(r.bar, LV_OPA_70, 0);
    }
}

lv_obj_t* screen_movers_create() {
    lv_obj_t* scr;
    lv_obj_t* cont = ui_screen_create(&scr);
    make_column(cont, 0, "GAINERS", COL_UP, 0);
    ui_vline(cont, HALF, 16, CONTENT_H - 32, COL_DIV);
    make_column(cont, HALF, "LOSERS", COL_DOWN, 3);
    if (DBG) Serial.println("[ScrMovers] Created");
    return scr;
}

void screen_movers_update_badge() {
    time_t now = time(NULL);
    if (now < 1700000000) {
        ui_set_screen_badge(SCR_MOVERS, "", COL_LABEL);
        return;
    }
    time_t et_time = now + (ET_OFFSET_HOURS * 3600);
    struct tm t;
    gmtime_r(&et_time, &t);
    int minutes = t.tm_hour * 60 + t.tm_min;
    bool weekend = (t.tm_wday == 0 || t.tm_wday == 6);

    const char* text; uint32_t color;
    if (weekend)                                 { text = "CLOSED";      color = COL_DOWN; }
    else if (minutes >= 240 && minutes < 570)    { text = "PRE-MARKET";  color = COL_YELLOW; }
    else if (minutes >= 570 && minutes < 960)    { text = "MARKET OPEN"; color = COL_UP; }
    else if (minutes >= 960 && minutes < 1200)   { text = "AFTER-HOURS"; color = COL_ORANGE; }
    else                                         { text = "CLOSED";      color = COL_DOWN; }
    ui_set_screen_badge(SCR_MOVERS, text, color);
}

static void set_row(MoverRow& r, const AssetData* a, float max_abs) {
    if (!a) {
        ui_label_set_text_safe(r.sym, "--");
        ui_label_set_text_safe(r.price, "");
        ui_label_set_text_safe(r.chg, "");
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
    ui_label_set_text_safe(r.chg, buf);
    lv_coord_t w = max_abs > 0.0f ? (lv_coord_t)(fabsf(a->change_pct) / max_abs * BAR_W) : 0;
    if (w < 2 && a->change_pct != 0.0f) w = 2;
    if (lv_obj_get_width(r.bar) != w) lv_obj_set_width(r.bar, w);
}

void screen_movers_update(const AssetData* all_stocks, int count) {
    if (!all_stocks || count <= 0) return;

    s_sorted_count = 0;
    for (int i = 0; i < count && s_sorted_count < NASDAQ_POOL_COUNT; i++)
        if (all_stocks[i].valid) s_sorted[s_sorted_count++] = all_stocks[i];
    if (s_sorted_count < 2) return;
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
