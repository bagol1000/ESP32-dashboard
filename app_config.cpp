#include <Arduino.h>
#include <Preferences.h>
#include "app_config.h"

static uint8_t g_brightness   = DEFAULT_BRIGHTNESS;
static uint8_t g_rotation_sec = DEFAULT_ROTATION_SEC;
static bool    g_auto_rotate  = DEFAULT_AUTO_ROTATE;
static uint8_t g_active_mask  = DEFAULT_ACTIVE_MASK;
static Preferences g_prefs;

void app_config_init() {
    g_prefs.begin("finboard", true);
    uint8_t ver = g_prefs.getUChar("fw_ver", 0);
    g_prefs.end();

    if (ver != FIRMWARE_NVS_VER) {
        g_prefs.begin("finboard", false);
        g_prefs.putUChar("bright",   g_brightness);
        g_prefs.putUChar("rot_sec",  g_rotation_sec);
        g_prefs.putBool("auto_rot",  g_auto_rotate);
        g_prefs.putUChar("act_scr",  g_active_mask);
        g_prefs.putUChar("fw_ver",   FIRMWARE_NVS_VER);
        g_prefs.end();
        if (DBG) Serial.printf("[Config] NVS reset v%d\n", FIRMWARE_NVS_VER);
    } else {
        g_prefs.begin("finboard", true);
        g_brightness   = g_prefs.getUChar("bright",  DEFAULT_BRIGHTNESS);
        g_rotation_sec = g_prefs.getUChar("rot_sec", DEFAULT_ROTATION_SEC);
        g_auto_rotate  = g_prefs.getBool("auto_rot", DEFAULT_AUTO_ROTATE);
        g_active_mask  = g_prefs.getUChar("act_scr", DEFAULT_ACTIVE_MASK);
        g_prefs.end();
        if (g_rotation_sec < 5 || g_rotation_sec > 120) g_rotation_sec = DEFAULT_ROTATION_SEC;
        if (DBG) Serial.printf("[Config] Loaded: bright=%d rot=%ds\n", g_brightness, g_rotation_sec);
    }
}

uint8_t app_config_get_brightness()    { return g_brightness; }
uint8_t app_config_get_rotation_sec()  { return g_rotation_sec; }
bool    app_config_get_auto_rotate()   { return g_auto_rotate; }

bool app_config_is_screen_active(ScreenIndex idx) {
    if (idx >= SCR_COUNT) return false;
    return (g_active_mask & (1 << idx)) != 0;
}

void app_config_set_brightness(uint8_t v) {
    g_brightness = v;
    g_prefs.begin("finboard", false);
    g_prefs.putUChar("bright", v);
    g_prefs.end();
}

void app_config_set_rotation_sec(uint8_t v) {
    if (v < 5) v = 5; if (v > 120) v = 120;
    g_rotation_sec = v;
    g_prefs.begin("finboard", false);
    g_prefs.putUChar("rot_sec", v);
    g_prefs.end();
}
