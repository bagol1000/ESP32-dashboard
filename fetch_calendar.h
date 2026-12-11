#pragma once
#include "config.h"

// Economic calendar: US events with medium or high impact ("2 stars or more") for the
// current week, from the free ForexFactory weekly feed (forecast + previous, no actuals).
// Cache is mutex-guarded: the data task writes, the UI task copies.

void        fetch_calendar_init();
FetchResult fetch_calendar_events();      // refreshes the cache (data task)

// Copies the cached week (sorted by time). Returns false until the first successful fetch.
bool        get_cached_calendar(CalendarEvent* out, int max_items, int* out_count);
