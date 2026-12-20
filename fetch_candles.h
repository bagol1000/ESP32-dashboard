#pragma once
#include "config.h"

struct AppSettings;

// OHLCV candles for every watchlist entry (index = position in the configured watchlist),
// in the configured interval. Crypto from Binance klines, stocks from the Yahoo chart API.
// Cache is mutex-guarded: the data task writes, the UI task copies.

void        fetch_candles_init();
// Data task only: adopt a new watchlist / interval. Clears the cache, everything becomes due.
void        fetch_candles_configure(const AppSettings& cfg);
// Data task only: mark all series due immediately without clearing cached data.
void        fetch_candles_mark_all_due();
FetchResult fetch_candles(int idx);                       // fetch + cache one series, updates schedule
bool        get_cached_candles(int idx, CandleSeries& out);  // false if idx invalid or never fetched
bool        fetch_candles_is_valid(int idx);                 // fast check without copying CandleSeries
int         candles_next_due(unsigned long now_ms);       // index of a series due for refresh, or -1
