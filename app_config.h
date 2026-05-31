#pragma once
#include "config.h"

#define DEFAULT_BRIGHTNESS   255
#define DEFAULT_ROTATION_SEC 15
#define DEFAULT_AUTO_ROTATE  true
#define DEFAULT_ACTIVE_MASK  0x1F

void    app_config_init();
uint8_t app_config_get_brightness();
uint8_t app_config_get_rotation_sec();
bool    app_config_get_auto_rotate();
bool    app_config_is_screen_active(ScreenIndex idx);
void    app_config_set_brightness(uint8_t v);
void    app_config_set_rotation_sec(uint8_t v);
