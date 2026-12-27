#pragma once
#include <stdint.h>
#include "lvgl.h"
#include "config.h"

enum EarnLoadState : uint8_t {
    EARN_ST_LOADING = 0,
    EARN_ST_OK      = 1,
    EARN_ST_FAILED  = 2
};

lv_obj_t* screen_earnings_create();
void      screen_earnings_update(const EarningsEvent* items, int count, EarnLoadState state, int horizon_days);
