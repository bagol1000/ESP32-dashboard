#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <time.h>
#include "screen_movers.h"
#include "ui_common.h"

static lv_obj_t* s_labels[6][3];
static lv_obj_t* s_badge = NULL;

static AssetData s_sorted[NASDAQ_POOL_COUNT];
static int s_sorted_count = 0;

#define ET_OFFSET_HOURS (-5)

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

lv_obj_t* screen_movers_create() {
    lv_obj_t* scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    lv_obj_t* cont = lv_obj_create(scr);
    lv_obj_set_size(cont, CONTENT_W, CONTENT_H);
    lv_obj_align(cont, LV_ALIGN_TOP_LEFT, 0, CONTENT_Y);
    ui_style_panel(cont);
    lv_obj_set_style_pad_left(cont, 15, 0);
    lv_obj_set_style_pad_top(cont, 8, 0);

    ui_label(cont, "NASDAQ MOVERS", COL_TEXT2, NULL);

    s_badge = ui_label(cont, "---", COL_DIM, NULL);
    lv_obj_align(s_badge, LV_ALIGN_TOP_RIGHT, -15, 0);

    const int ROW_H   = 70;
    const int ROW_W   = 290;
    const int SEC_PAD = 15;

    int y_gainers_title = 30;

    lv_obj_t* gt = ui_label(cont, LV_SYMBOL_UP " GAINERS", COL_GREEN, NULL);
    lv_obj_align(gt, LV_ALIGN_TOP_LEFT, 0, y_gainers_title);

    int y_base = y_gainers_title + 25;

    for (int i = 0; i < 3; i++) {
        int y = y_base + i * ROW_H;

        char rank[4];
        snprintf(rank, sizeof(rank), "#%d", i + 1);

        s_labels[i][0] = ui_label(cont, rank, COL_TEXT, NULL);
        lv_obj_align(s_labels[i][0], LV_ALIGN_TOP_LEFT, 0, y);

        s_labels[i][1] = ui_label(cont, "---", COL_TEXT, NULL);
        lv_obj_set_width(s_labels[i][1], ROW_W);
        lv_obj_set_style_text_align(s_labels[i][1], LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_align(s_labels[i][1], LV_ALIGN_TOP_LEFT, 0, y);

        s_labels[i][2] = ui_label(cont, "---", COL_GREEN, NULL);
        lv_obj_set_width(s_labels[i][2], ROW_W);
        lv_obj_set_style_text_align(s_labels[i][2], LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_align(s_labels[i][2], LV_ALIGN_TOP_LEFT, 0, y + 20);
    }

    int div_y = y_base + 3 * ROW_H + 5;
    lv_obj_t* div = lv_obj_create(cont);
    lv_obj_set_size(div, ROW_W, 1);
    lv_obj_align(div, LV_ALIGN_TOP_LEFT, 0, div_y);
    lv_obj_set_style_bg_color(div, lv_color_hex(COL_DIV), 0);
    lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(div, 0, 0);
    lv_obj_clear_flag(div, LV_OBJ_FLAG_SCROLLABLE);

    int y_losers_title = div_y + SEC_PAD;

    lv_obj_t* lt = ui_label(cont, LV_SYMBOL_DOWN " LOSERS", COL_RED, NULL);
    lv_obj_align(lt, LV_ALIGN_TOP_LEFT, 0, y_losers_title);

    int y_base2 = y_losers_title + 25;

    for (int i = 0; i < 3; i++) {
        int row = i + 3;
        int y = y_base2 + i * ROW_H;

        char rank[4];
        snprintf(rank, sizeof(rank), "#%d", i + 1);

        s_labels[row][0] = ui_label(cont, rank, COL_TEXT, NULL);
        lv_obj_align(s_labels[row][0], LV_ALIGN_TOP_LEFT, 0, y);

        s_labels[row][1] = ui_label(cont, "---", COL_TEXT, NULL);
        lv_obj_set_width(s_labels[row][1], ROW_W);
        lv_obj_set_style_text_align(s_labels[row][1], LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_align(s_labels[row][1], LV_ALIGN_TOP_LEFT, 0, y);

        s_labels[row][2] = ui_label(cont, "---", COL_RED, NULL);
        lv_obj_set_width(s_labels[row][2], ROW_W);
        lv_obj_set_style_text_align(s_labels[row][2], LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_align(s_labels[row][2], LV_ALIGN_TOP_LEFT, 0, y + 20);
    }

    if (DBG) Serial.println("[ScrMovers] Created");
    return scr;
}

void screen_movers_update_badge() {
    if (!s_badge) return;

    time_t now = time(NULL);
    if (now < 1700000000) {
        ui_label_set_text_safe(s_badge, "---");
        return;
    }

    // Convert UTC to ET
    time_t et_time = now + (ET_OFFSET_HOURS * 3600);
    struct tm* t = gmtime(&et_time);
    int minutes = t->tm_hour * 60 + t->tm_min;

    const char* text;
    uint32_t color;

    if (minutes >= 240 && minutes < 570) {
        text = "PRE-MARKET"; color = COL_YELLOW;
    } else if (minutes >= 570 && minutes < 960) {
        text = "MARKET OPEN"; color = COL_GREEN;
    } else if (minutes >= 960 && minutes < 1200) {
        text = "AFTER-HOURS"; color = COL_ORANGE;
    } else {
        text = "CLOSED"; color = COL_RED;
    }

    ui_label_set_text_safe(s_badge, text);
    ui_set_color_safe(s_badge, color);
}

void screen_movers_update(const AssetData* all_stocks, int count) {
    if (!all_stocks || count <= 0) return;

    // Copy valid entries
    s_sorted_count = 0;
    for (int i = 0; i < count && s_sorted_count < NASDAQ_POOL_COUNT; i++) {
        if (all_stocks[i].valid) {
            s_sorted[s_sorted_count] = all_stocks[i];
            s_sorted_count++;
        }
    }

    if (s_sorted_count < 2) return;

    // Sort descending by change_pct
    sort_by_change_desc(s_sorted, s_sorted_count);

    char buf[24];

    // Top 3 gainers (rows 0-2)
    for (int i = 0; i < 3; i++) {
        if (i < s_sorted_count) {
            snprintf(buf, sizeof(buf), "#%d  %s", i + 1, s_sorted[i].symbol);
            ui_label_set_text_safe(s_labels[i][0], buf);

            char pb[20];
            if (s_sorted[i].price >= 1000.0f) {
                ui_fmt_price(pb, sizeof(pb), s_sorted[i].price, 2);
            } else {
                snprintf(pb, sizeof(pb), "$%.2f", s_sorted[i].price);
            }
            ui_label_set_text_safe(s_labels[i][1], pb);

            char cb[12];
            ui_fmt_change(cb, sizeof(cb), s_sorted[i].change_pct);
            ui_label_set_text_safe(s_labels[i][2], cb);
            ui_set_color_safe(s_labels[i][2], COL_GREEN);
        } else {
            ui_label_set_text_safe(s_labels[i][0], "--");
            ui_label_set_text_safe(s_labels[i][1], "---");
            ui_label_set_text_safe(s_labels[i][2], "---");
        }
    }

    // Bottom 3 losers (rows 3-5)
    for (int i = 0; i < 3; i++) {
        int row = i + 3;
        int src = s_sorted_count - 1 - i;

        if (src >= 0 && src < s_sorted_count) {
            snprintf(buf, sizeof(buf), "#%d  %s", i + 1, s_sorted[src].symbol);
            ui_label_set_text_safe(s_labels[row][0], buf);

            char pb[20];
            if (s_sorted[src].price >= 1000.0f) {
                ui_fmt_price(pb, sizeof(pb), s_sorted[src].price, 2);
            } else {
                snprintf(pb, sizeof(pb), "$%.2f", s_sorted[src].price);
            }
            ui_label_set_text_safe(s_labels[row][1], pb);

            char cb[12];
            ui_fmt_change(cb, sizeof(cb), s_sorted[src].change_pct);
            ui_label_set_text_safe(s_labels[row][2], cb);
            ui_set_color_safe(s_labels[row][2], COL_RED);
        } else {
            ui_label_set_text_safe(s_labels[row][0], "--");
            ui_label_set_text_safe(s_labels[row][1], "---");
            ui_label_set_text_safe(s_labels[row][2], "---");
        }
    }
}
