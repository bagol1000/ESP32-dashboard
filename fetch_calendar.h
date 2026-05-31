#pragma once
#include "config.h"

void        fetch_calendar_init();
FetchResult fetch_calendar_events(CalendarEvent* out, int max_items, int* out_count);
void        get_cached_calendar(CalendarEvent* out, int max_items, int* out_count);
