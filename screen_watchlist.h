#pragma once
#include <time.h>
#include "lvgl.h"
#include "config.h"

lv_obj_t* screen_watchlist_create();
void screen_watchlist_apply_config();                                   // adaptive grid + relabel from g_ui_cfg
void screen_watchlist_update(int idx, float price, float change_pct);   // idx = watchlist position
void screen_watchlist_update_series(int idx, const CandleSeries& s);    // sparkline
void screen_watchlist_update_markets(time_t now);                       // per-tile market dots
void screen_watchlist_tick(unsigned long now_ms);                       // price-flash expiration
