#pragma once
#include "lvgl.h"
#include "config.h"

// NASDAQ Heatmap screen (Finviz-style tile grid on 820 x 274).
// Uses s_nasdaq_cache for tiles and the live ^NDX benchmark quote for the header badge.
lv_obj_t* screen_heatmap_create();
void      screen_heatmap_update(const AssetData* data, int count);
void      screen_heatmap_set_index(const AssetData& idx);
