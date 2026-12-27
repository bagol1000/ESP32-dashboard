#pragma once
#include "config.h"
#include "app_config.h"

// Earnings calendar: upcoming corporate earnings reports for US watchlist stocks and
// user-configured custom symbols, fetched from Finnhub (/api/v1/calendar/earnings).
// Cache is mutex-guarded: the data task writes, the UI task copies.

enum EarningsState { EARN_LOADING = 0, EARN_OK, EARN_FAILED };

void        fetch_earnings_init();
FetchResult fetch_earnings_calendar(const AppSettings& cfg, bool (*abort_cb)() = NULL);

// Copies the cached upcoming earnings (sorted ascending by days_away, then symbol).
// Returns false until the first successful fetch.
bool        get_cached_earnings(EarningsEvent* out, int max_items, int* out_count);
