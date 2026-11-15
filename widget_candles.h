#pragma once
#include "lvgl.h"
#include "config.h"

// Candlestick chart: price grid + right price axis, wicks/bodies, last-price line and tag,
// volume bars and time labels. Everything is drawn in one LV_EVENT_DRAW_MAIN handler
// (no child objects), so a full-frame redraw stays cheap.
lv_obj_t* candles_create(lv_obj_t* parent, lv_coord_t w, lv_coord_t h);

// Copies the series into widget-owned storage and redraws. nullptr or !valid -> "WAITING FOR DATA".
void candles_set_data(lv_obj_t* obj, const CandleSeries* s);
