#pragma once
#include "lvgl.h"
#include "config.h"

lv_obj_t* screen_macro_create();
void screen_macro_update_vix(float vix);
void screen_macro_update_fg(int value, const char* label);
