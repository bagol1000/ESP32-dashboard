#pragma once
#include "lvgl.h"
#include "config.h"
#include "app_config.h"

#define PORT_PAGE_SIZE 6

lv_obj_t* screen_portfolio_create();
void      screen_portfolio_update(const AppSettings& cfg, const AssetData* prices);
void      screen_portfolio_set_page(int page);   // 0 or 1 when port_count > PORT_PAGE_SIZE
void      screen_portfolio_on_enter();           // resets to page 0 when entering screen
