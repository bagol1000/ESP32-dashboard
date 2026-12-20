#pragma once
#include "lvgl.h"
#include "config.h"

// Sparkline of the candle closes. Rendered once into an lv_canvas (PSRAM buffer) when the
// data changes, so every later redraw of the tile is a plain image blit.
lv_obj_t* sparkline_create(lv_obj_t* parent, lv_coord_t w, lv_coord_t h);

// Sets the opaque background colour used when clearing and blending the gradient area fill.
void sparkline_set_bg(lv_obj_t* cv, uint32_t bg_hex);

// Selects rendering mode: 0 = sparkline (WL_CHART_SPARKLINE), 1 = mini candlesticks (WL_CHART_CANDLES).
void sparkline_set_chart_type(lv_obj_t* cv, uint8_t chart_type);

// Reallocates the PSRAM canvas buffer when size changes (skips realloc if unchanged) and clears to bg.
void sparkline_resize(lv_obj_t* cv, lv_coord_t w, lv_coord_t h);

// Redraws from the series (sparkline or mini candles depending on chart_type).
// trend_dir > 0 -> COL_UP, trend_dir < 0 -> COL_DOWN, trend_dir == 0 -> auto (last >= first -> UP).
// nullptr / invalid series clears the canvas.
void sparkline_set_data(lv_obj_t* cv, const CandleSeries* s, int trend_dir = 0);
