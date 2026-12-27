#pragma once
#include "lvgl.h"
#include "config.h"

enum CalendarState { CAL_LOADING = 0, CAL_OK, CAL_FAILED };

lv_obj_t* screen_calendar_create();

// events = cached week (sorted by time); shows today's events (local date), or
// falls back to upcoming events this week when today has none.
// Returns the number of displayed events (0 if none). Call again every minute so
// the "next" highlight, countdown, past dimming and day change stay current.
int screen_calendar_update(const CalendarEvent* events, int count, CalendarState state, bool alert_red = false);
