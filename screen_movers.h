#pragma once
#include "lvgl.h"
#include "config.h"

lv_obj_t* screen_movers_create();
void screen_movers_update(const AssetData* all_stocks, int count);
void screen_movers_set_index(const AssetData& idx);
void screen_movers_on_enter();
