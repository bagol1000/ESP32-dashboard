#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include "screen_watchlist.h"
#include "ui_common.h"
#include "widget_sparkline.h"

// 4 x 2 tiles: symbol + change %, big light price with dimmed cents, sparkline
static const lv_coord_t TILE_W = SCREEN_WIDTH / 4;   // 205
static const lv_coord_t TILE_H = CONTENT_H / 2;      // 139
static const lv_coord_t PAD    = 14;

struct Tile {
    lv_obj_t* change;
    UiPrice   price;
    lv_obj_t* spark;
};
static Tile s_tiles[USER_WL_COUNT];

lv_obj_t* screen_watchlist_create() {
    lv_obj_t* scr;
    lv_obj_t* cont = ui_screen_create(&scr);

    for (int i = 0; i < USER_WL_COUNT; i++) {
        lv_obj_t* t = ui_panel(cont, (i % 4) * TILE_W, (i / 4) * TILE_H, TILE_W, TILE_H);

        ui_caps_label(t, USER_WL[i], COL_SYMBOL);
        lv_obj_set_pos(lv_obj_get_child(t, 0), PAD, 12);

        s_tiles[i].change = ui_label(t, "--", COL_DIM, &font_reg_14);
        lv_obj_align(s_tiles[i].change, LV_ALIGN_TOP_RIGHT, -PAD, 11);

        s_tiles[i].price = ui_price_create(t, &font_light_24, &font_reg_14, PAD, 34);

        s_tiles[i].spark = sparkline_create(t, TILE_W - 2 * PAD, 56);
        lv_obj_set_pos(s_tiles[i].spark, PAD, 72);
    }

    // hairline grid between tiles
    for (int c = 1; c < 4; c++) ui_vline(cont, c * TILE_W, 0, CONTENT_H, COL_DIV);
    ui_hline(cont, 0, TILE_H, SCREEN_WIDTH, COL_DIV);

    if (DBG) Serial.println("[ScrWL] Created");
    return scr;
}

static int wl_index(const char* symbol) {
    for (int i = 0; i < USER_WL_COUNT; i++)
        if (strcmp(USER_WL[i], symbol) == 0) return i;
    return -1;
}

void screen_watchlist_update(const char* symbol, float price, float change_pct) {
    if (!symbol) return;
    int i = wl_index(symbol);
    if (i < 0) return;

    ui_price_set(s_tiles[i].price, price);
    char cb[12];
    ui_fmt_change(cb, sizeof(cb), change_pct);
    ui_label_set_text_safe(s_tiles[i].change, cb);
    ui_set_change_color(s_tiles[i].change, change_pct);
    lv_obj_align(s_tiles[i].change, LV_ALIGN_TOP_RIGHT, -PAD, 11);
}

void screen_watchlist_update_series(int idx, const CandleSeries& s) {
    if (idx < 0 || idx >= USER_WL_COUNT) return;
    sparkline_set_data(s_tiles[idx].spark, &s);
}
