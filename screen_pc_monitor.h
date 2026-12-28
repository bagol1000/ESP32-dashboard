#pragma once
#include "lvgl.h"
#include "pc_monitor_data.h"

// Standalone neon PC Monitor screen (820 x 320, safe area 820 x 311, guard strip y 311..319 #000000).
// Looks identical in Standard and Poster UI styles; updates existing LVGL objects in place.

lv_obj_t* screen_pc_monitor_create();
void      screen_pc_monitor_update(const PcTelemetryState& st, const char* cfg_pc_name,
                                   bool fmt_12h, unsigned long now_ms);
