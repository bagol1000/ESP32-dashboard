#pragma once
#include "config.h"

// 5-minute OHLCV candles for every watchlist entry (index = position in USER_WL).
// BTC from Binance klines, stocks from Yahoo Finance chart API.
// Cache is mutex-guarded: the data task writes, the UI task copies.

void        fetch_candles_init();
FetchResult fetch_candles(int idx);                       // fetch + cache one series, updates schedule
bool        get_cached_candles(int idx, CandleSeries& out);  // false if idx invalid or never fetched
int         candles_next_due(unsigned long now_ms);       // index of a series due for refresh, or -1
