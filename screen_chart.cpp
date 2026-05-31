#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include "screen_chart.h"
#include "ui_common.h"

static lv_obj_t* s_ticker  = NULL;
static lv_obj_t* s_price   = NULL;
static lv_obj_t* s_change  = NULL;
static lv_obj_t* s_open    = NULL;
static lv_obj_t* s_range   = NULL;
static lv_obj_t* s_updated = NULL;
static lv_obj_t* s_chart   = NULL;
static lv_chart_series_t* s_series = NULL;

lv_obj_t* screen_chart_create() {
    lv_obj_t* scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    lv_obj_t* cont = lv_obj_create(scr);
    lv_obj_set_size(cont, CONTENT_W, CONTENT_H);
    lv_obj_align(cont, LV_ALIGN_TOP_LEFT, 0, CONTENT_Y);
    ui_style_panel(cont);
    lv_obj_set_style_pad_left(cont, 15, 0);
    lv_obj_set_style_pad_right(cont, 15, 0);
    lv_obj_set_style_pad_top(cont, 8, 0);

    ui_label(cont, "INTRADAY", COL_TEXT2, NULL);

    s_ticker = ui_label(cont, CHART_TICKER, COL_ACCENT, &font_ticker_60);
    lv_obj_align(s_ticker, LV_ALIGN_TOP_LEFT, 0, 18);

    s_price = ui_label(cont, "--", COL_TEXT, &font_ticker_60);
    lv_obj_align(s_price, LV_ALIGN_TOP_LEFT, 0, 90);

    s_change = ui_label(cont, "+0.00%", COL_DIM, NULL);
    lv_obj_align(s_change, LV_ALIGN_TOP_LEFT, 0, 160);

    s_open = ui_label(cont, "Open: --", COL_TEXT2, NULL);
    lv_obj_align(s_open, LV_ALIGN_TOP_LEFT, 0, 188);

    s_range = ui_label(cont, "Day: -- / --", COL_TEXT2, NULL);
    lv_obj_align(s_range, LV_ALIGN_TOP_LEFT, 0, 210);

    s_chart = lv_chart_create(cont);
    lv_obj_set_size(s_chart, 285, 420);
    lv_obj_align(s_chart, LV_ALIGN_TOP_LEFT, 0, 240);
    lv_chart_set_type(s_chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(s_chart, CHART_MAX_POINTS);
    lv_chart_set_div_line_count(s_chart, 4, 6);
    lv_chart_set_update_mode(s_chart, LV_CHART_UPDATE_MODE_SHIFT);

    lv_obj_set_style_bg_color(s_chart, lv_color_hex(COL_CARD), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_chart,  LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(s_chart, lv_color_hex(COL_BORDER), LV_PART_MAIN);
    lv_obj_set_style_border_width(s_chart, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(s_chart, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_chart, 6, LV_PART_MAIN);

    lv_obj_set_style_line_color(s_chart, lv_color_hex(COL_DIV), LV_PART_MAIN);
    lv_obj_set_style_line_width(s_chart, 1, LV_PART_MAIN);
    lv_obj_set_style_size(s_chart, 0, LV_PART_INDICATOR);

    s_series = lv_chart_add_series(s_chart, lv_color_hex(COL_GREEN),
                                   LV_CHART_AXIS_PRIMARY_Y);

    lv_chart_set_range(s_chart, LV_CHART_AXIS_PRIMARY_Y, 0, 100);
    for (int i = 0; i < CHART_MAX_POINTS; i++) {
        lv_chart_set_next_value(s_chart, s_series, LV_CHART_POINT_NONE);
    }

    s_updated = ui_label(cont, "no data", COL_DIM, NULL);
    lv_obj_align(s_updated, LV_ALIGN_TOP_LEFT, 0, 670);

    if (DBG) Serial.println("[ScrChart] Created");
    return scr;
}

void screen_chart_update(const ChartData& d) {
    if (!s_chart || !s_series) return;
    if (!d.valid || d.point_count < 2) {
        ui_label_set_text_safe(s_updated, "no data");
        return;
    }

    ui_label_set_text_safe(s_ticker, d.symbol);

    char buf[24];
    if (d.last_price >= 1000.0f) {
        ui_fmt_price(buf, sizeof(buf), d.last_price, 2);
    } else {
        snprintf(buf, sizeof(buf), "$%.2f", d.last_price);
    }
    ui_label_set_text_safe(s_price, buf);

    float pct = 0.0f;
    if (d.open > 0.0f) pct = (d.last_price - d.open) / d.open * 100.0f;
    snprintf(buf, sizeof(buf), "%+.2f%% vs open", pct);
    ui_label_set_text_safe(s_change, buf);
    ui_set_change_color(s_change, pct);

    uint32_t line_col = (pct >= 0.0f) ? COL_GREEN : COL_RED;
    lv_chart_set_series_color(s_chart, s_series, lv_color_hex(line_col));

    snprintf(buf, sizeof(buf), "Open: $%.2f", d.open);
    ui_label_set_text_safe(s_open, buf);

    snprintf(buf, sizeof(buf), "Day: $%.2f - $%.2f", d.day_low, d.day_high);
    ui_label_set_text_safe(s_range, buf);

    float lo = d.closes[0], hi = d.closes[0];
    for (int i = 1; i < d.point_count; i++) {
        if (d.closes[i] < lo) lo = d.closes[i];
        if (d.closes[i] > hi) hi = d.closes[i];
    }
    if (hi - lo < 0.01f) { hi = lo + 0.5f; lo -= 0.5f; }
    float pad = (hi - lo) * 0.08f;
    int y_lo = (int)floorf(lo - pad);
    int y_hi = (int)ceilf(hi + pad);
    if (y_hi <= y_lo) y_hi = y_lo + 1;
    lv_chart_set_range(s_chart, LV_CHART_AXIS_PRIMARY_Y, y_lo, y_hi);

    // set_value_by_id, not _next — avoids shifting existing data on each call
    lv_chart_set_update_mode(s_chart, LV_CHART_UPDATE_MODE_CIRCULAR);
    for (int i = 0; i < CHART_MAX_POINTS; i++) {
        if (i < d.point_count) {
            lv_chart_set_value_by_id(s_chart, s_series, i,
                                     (lv_coord_t)roundf(d.closes[i]));
        } else {
            lv_chart_set_value_by_id(s_chart, s_series, i, LV_CHART_POINT_NONE);
        }
    }
    lv_chart_refresh(s_chart);

    char stamp[40];
    snprintf(stamp, sizeof(stamp), "Updated %s   %d pts",
             d.last_update[0] ? d.last_update : "--:--",
             d.point_count);
    ui_label_set_text_safe(s_updated, stamp);
}
