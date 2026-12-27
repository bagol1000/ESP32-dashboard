#pragma once
#include <stdint.h>
#include "lvgl.h"
#include "config.h"

enum NewsLoadState : uint8_t {
    NEWS_ST_LOADING = 0,
    NEWS_ST_OK      = 1,
    NEWS_ST_FAILED  = 2
};

lv_obj_t* screen_news_create();
void      screen_news_update(const NewsItem* items, int count, int max_show, NewsLoadState state);
