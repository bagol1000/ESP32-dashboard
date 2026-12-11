#pragma once
#include "lvgl.h"
#include "config.h"

// NASDAQ Heatmap screen (Finviz-style tile grid on 820 x 274).
// Uses the existing s_nasdaq_cache (43-stock pool + US watchlist stocks) — zero extra HTTP calls.
lv_obj_t* screen_heatmap_create();
void      screen_heatmap_update(const AssetData* data, int count);
