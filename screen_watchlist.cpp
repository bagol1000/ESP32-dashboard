#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include "screen_watchlist.h"
#include "ui_common.h"

static lv_obj_t* s_rows[USER_WL_COUNT][3];

lv_obj_t* screen_watchlist_create() {
    lv_obj_t* scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    lv_obj_t* cont = lv_obj_create(scr);
    lv_obj_set_size(cont, CONTENT_W, CONTENT_H);
    lv_obj_align(cont, LV_ALIGN_TOP_LEFT, 0, CONTENT_Y);
    ui_style_panel(cont);
    lv_obj_set_style_pad_left(cont, 15, 0);
    lv_obj_set_style_pad_top(cont, 8, 0);

    ui_label(cont, "WATCHLIST", COL_TEXT2, NULL);
    lv_obj_t* sub = ui_label(cont, "CRYPTO + STOCKS", COL_ACCENT, NULL);
    lv_obj_align(sub, LV_ALIGN_TOP_LEFT, 0, 14);

    const int ROW_H   = 90;
    const int START_Y = 40;
    const int ROW_W   = 290;  // 320 - 2*15 padding

    for (int i = 0; i < USER_WL_COUNT; i++) {
        int y = START_Y + i * ROW_H;

        s_rows[i][0] = ui_label(cont, USER_WL[i], COL_ACCENT, NULL);
        lv_obj_align(s_rows[i][0], LV_ALIGN_TOP_LEFT, 0, y);

        s_rows[i][1] = ui_label(cont, "---", COL_TEXT, NULL);
        lv_obj_set_width(s_rows[i][1], ROW_W);
        lv_obj_set_style_text_align(s_rows[i][1], LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_align(s_rows[i][1], LV_ALIGN_TOP_LEFT, 0, y);

        s_rows[i][2] = ui_label(cont, "---", COL_DIM, NULL);
        lv_obj_set_width(s_rows[i][2], ROW_W);
        lv_obj_set_style_text_align(s_rows[i][2], LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_align(s_rows[i][2], LV_ALIGN_TOP_LEFT, 0, y + 20);

        if (i < USER_WL_COUNT - 1) {
            lv_obj_t* ln = lv_obj_create(cont);
            lv_obj_set_size(ln, ROW_W, 1);
            lv_obj_align(ln, LV_ALIGN_TOP_LEFT, 0, y + ROW_H - 5);
            lv_obj_set_style_bg_color(ln, lv_color_hex(COL_DIV), 0);
            lv_obj_set_style_bg_opa(ln, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(ln, 0, 0);
            lv_obj_clear_flag(ln, LV_OBJ_FLAG_SCROLLABLE);
        }
    }

    if (DBG) Serial.println("[ScrWL] Created");
    return scr;
}

void screen_watchlist_update(const char* symbol, float price, float change_pct) {
    if (!symbol) return;

    for (int i = 0; i < USER_WL_COUNT; i++) {
        if (strcmp(USER_WL[i], symbol) == 0) {
            char pb[20];
            if (price >= 1000.0f) {
                ui_fmt_price(pb, sizeof(pb), price, 2);
            } else {
                snprintf(pb, sizeof(pb), "$%.2f", price);
            }
            ui_label_set_text_safe(s_rows[i][1], pb);

            char cb[12];
            ui_fmt_change(cb, sizeof(cb), change_pct);
            ui_label_set_text_safe(s_rows[i][2], cb);
            ui_set_change_color(s_rows[i][2], change_pct);
            return;
        }
    }
}
