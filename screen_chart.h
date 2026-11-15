#pragma once
#include "lvgl.h"
#include "config.h"

lv_obj_t* screen_chart_create();

// Shows one candle series (idx = watchlist index, used for the pair label).
// s.valid == false -> placeholders + "WAITING FOR DATA".
void screen_chart_show(int idx, const CandleSeries& s);
