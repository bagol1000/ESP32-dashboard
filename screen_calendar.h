#pragma once
#include "lvgl.h"
#include "config.h"

lv_obj_t* screen_calendar_create();
void screen_calendar_update(const CalendarEvent* events, int count);
