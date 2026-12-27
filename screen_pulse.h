#pragma once
#include "lvgl.h"
#include "config.h"

// Standard UI 3x2 Global Pulse screen (indices, FX, commodities, bonds).
lv_obj_t* screen_pulse_create();
void      screen_pulse_apply_config();
void      screen_pulse_update(int slot, const AssetData& d);
