#pragma once
#include "lvgl.h"
#include "config.h"

lv_obj_t* screen_chart_create();

// Shows one candle series (idx = watchlist index, used for the pair label).
// When quote is valid, the headline price, % pill, absolute delta and chart trend
// match the daily/24h Watchlist quote; otherwise they fall back to the candle window.
// s.valid == false -> placeholders + "WAITING FOR DATA".
void screen_chart_show(int idx, const CandleSeries& s, const AssetData* quote = NULL);

// Refreshes the headline price and daily/24h change when a live quote arrives
// for the ticker currently shown on the Candles screen.
void screen_chart_update_quote(int idx, const AssetData& quote);
