#pragma once
#include "lvgl.h"
#include "config.h"
#include "app_config.h"

// Candlestick chart: nice-number price grid + right price axis, vertical time grid,
// wicks/bodies, optional EMA(9)/EMA(20) overlays, visible high/low callouts, last-price
// line and tag, optional volume separator/bars and time labels. Everything is drawn in
// one LV_EVENT_DRAW_MAIN handler (no child objects), so a redraw stays cheap.
lv_obj_t* candles_create(lv_obj_t* parent, lv_coord_t w, lv_coord_t h);

// Copies the series into widget-owned storage and redraws. nullptr or !valid -> "WAITING FOR DATA".
void candles_set_data(lv_obj_t* obj, const CandleSeries* s);

// Updates chart indicator/overlay flags (CHART_FLAG_* bitmask) and redraws if changed.
void candles_set_flags(lv_obj_t* obj, uint8_t flags);

// Sets the trend direction for the last-price line and axis tag:
// > 0 = up (COL_UP), < 0 = down (COL_DOWN), 0 = auto (last close vs first candle open).
void candles_set_trend(lv_obj_t* obj, int dir);
