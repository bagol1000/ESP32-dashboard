#pragma once
#include "lvgl.h"
#include "config.h"
#include "app_config.h"

lv_obj_t* screen_portfolio_create();
void      screen_portfolio_update(const AppSettings& cfg, const AssetData* prices);
