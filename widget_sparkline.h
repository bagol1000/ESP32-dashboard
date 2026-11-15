#pragma once
#include "lvgl.h"
#include "config.h"

// Sparkline of the candle closes. Rendered once into an lv_canvas (PSRAM buffer) when the
// data changes, so every later frame is a plain image blit (cheap with full_refresh).
lv_obj_t* sparkline_create(lv_obj_t* parent, lv_coord_t w, lv_coord_t h);

// Redraws from the series closes; colour = trend (last close >= first close -> UP).
// nullptr / invalid series clears the sparkline.
void sparkline_set_data(lv_obj_t* obj, const CandleSeries* s);
