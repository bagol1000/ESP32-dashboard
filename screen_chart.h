#pragma once
#include "lvgl.h"
#include "config.h"

lv_obj_t* screen_chart_create();
void      screen_chart_update(const ChartData& d);
