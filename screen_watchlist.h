#pragma once
#include "lvgl.h"
#include "config.h"

lv_obj_t* screen_watchlist_create();
void screen_watchlist_update(const char* symbol, float price, float change_pct);
void screen_watchlist_update_series(int idx, const CandleSeries& s);   // sparkline
