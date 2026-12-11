#pragma once
#include "lvgl.h"
#include "config.h"

lv_obj_t* screen_macro_create();
void screen_macro_update(const MacroData& m);
void screen_macro_on_enter();
