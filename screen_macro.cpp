#include <Arduino.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "screen_macro.h"
#include "ui_common.h"
#include "ui_std.h"

// Redesigned Standard Macro (finboard-handoff/prototyp/Lcd.dc.html):
// Full-bleed 820 x 306 canvas split into two equal 410 px columns by a 2 px vertical divider.
// Left:  VIX value, Polish regime + daily % change, honest 3-zone scale bar + marker.
// Right: Crypto Fear & Greed semi-circular lv_arc gauge + centered score/regime + real history.

static const lv_coord_t COL_W     = 409;   // left 0..408, 2 px divider 409..410, right 411..819
static const lv_coord_t BAR_X     = 32;
static const lv_coord_t BAR_Y     = 242;
static const lv_coord_t BAR_W     = 344;   // 3 segments x 112 px + 2 gaps x 4 px = 344 px
static const lv_coord_t BAR_H     = 12;
static const lv_coord_t SEG_W     = 112;
static const lv_coord_t SEG_GAP   = 4;
static const lv_coord_t MARKER_W  = 4;
static const lv_coord_t MARKER_H  = 24;
static const float      VIX_MAX   = 60.0f;

static lv_obj_t* s_vix_val      = NULL;
static lv_obj_t* s_vix_regime   = NULL;
static lv_obj_t* s_vix_zones[3] = {NULL, NULL, NULL};
static lv_obj_t* s_vix_marker   = NULL;

static lv_obj_t* s_fg_arc       = NULL;
static lv_obj_t* s_fg_val       = NULL;
static lv_obj_t* s_fg_lbl       = NULL;
static lv_obj_t* s_fg_hist      = NULL;
static int       s_fg_arc_val   = -1;

// Piecewise-linear mapping across three equal visual thirds:
// [0..20] -> [0..1/3], [20..30] -> [1/3..2/3], [30..60] -> [2/3..1]
static float vix_norm(float v) {
    if (v <= 0.0f)   return 0.0f;
    if (v >= VIX_MAX) return 1.0f;
    if (v <= 20.0f)  return (v / 20.0f) * (1.0f / 3.0f);
    if (v <= 30.0f)  return (1.0f / 3.0f) + ((v - 20.0f) / 10.0f) * (1.0f / 3.0f);
    return (2.0f / 3.0f) + ((v - 30.0f) / 30.0f) * (1.0f / 3.0f);
}

static uint32_t vix_zone_color(int z) {
    if (z == 0) return COL_UP;
    if (z == 1) return COL_YELLOW;
    return COL_DOWN;
}

static uint32_t fg_zone_color(int val) {
    if (val <= 24) return COL_DOWN;
    if (val <= 44) return COL_ORANGE;
    if (val <= 54) return COL_YELLOW;
    if (val <= 74) return COL_LIGHTGREEN;
    return COL_UP;
}

static void set_vix_zones(int active_zone) {
    for (int i = 0; i < 3; i++) {
        if (!s_vix_zones[i]) continue;
        const uint32_t base = vix_zone_color(i);
        const uint32_t col  = (i == active_zone) ? base : std_mix_rgb(base, COL_BG, 30);
        ui_set_bg_color_safe(s_vix_zones[i], col);
    }
}

static const char* fg_label_pl(int val) {
    if (val <= 24) return "Ekstremalny strach";
    if (val <= 44) return "Strach";
    if (val <= 54) return "Neutralnie";
    if (val <= 74) return "Chciwo\xC5\x9B\xC4\x87";
    return "Ekstremalna chciwo\xC5\x9B\xC4\x87";
}

lv_obj_t* screen_macro_create() {
    lv_obj_t* scr = NULL;
    lv_obj_t* safe = std_screen_create(&scr, COL_BG);
    std_screen_mark_fullbleed(SCR_MACRO, true);

    // ---- Left Column: VIX (x = 0..408, y = 0..305) ----
    lv_obj_t* left = std_box(safe, 0, 0, COL_W, STD_CONTENT_H, COL_BG, 0);

    lv_obj_t* vix_title = std_label(left, "VIX", COL_MUTE, STD_FONT_28);
    lv_obj_set_pos(vix_title, 32, 24);

    s_vix_val = std_label(left, STD_EMDASH, COL_TEXT, STD_FONT_108N);
    lv_obj_set_pos(s_vix_val, 32, 60);

    s_vix_regime = std_label(left, "Brak danych", COL_MUTE, STD_FONT_28);
    lv_obj_set_width(s_vix_regime, COL_W - 64);
    lv_label_set_long_mode(s_vix_regime, LV_LABEL_LONG_CLIP);
    lv_obj_set_pos(s_vix_regime, 32, 180);

    // 3 solid segments (0..20, 20..30, 30..60+) + crisp 4 x 24 marker
    for (int i = 0; i < 3; i++) {
        const lv_coord_t sx = BAR_X + i * (SEG_W + SEG_GAP);
        const uint32_t dim_col = std_mix_rgb(vix_zone_color(i), COL_BG, 30);
        s_vix_zones[i] = std_box(left, sx, BAR_Y, SEG_W, BAR_H, dim_col, 3);
    }

    s_vix_marker = std_box(left, BAR_X, BAR_Y - (MARKER_H - BAR_H) / 2,
                           MARKER_W, MARKER_H, COL_TEXT, 2);
    lv_obj_add_flag(s_vix_marker, LV_OBJ_FLAG_HIDDEN);

    // ---- Center 2 px vertical divider (x = 409..410) ----
    std_vline(safe, COL_W, 0, STD_CONTENT_H, COL_LINE);

    // ---- Right Column: Crypto Fear & Greed (x = 411..819, y = 0..305) ----
    lv_obj_t* right = std_box(safe, COL_W + HAIRLINE_H, 0, COL_W, STD_CONTENT_H, COL_BG, 0);

    lv_obj_t* fg_title = std_label(right, "Crypto Fear & Greed", COL_MUTE, STD_FONT_28);
    lv_obj_set_pos(fg_title, 29, 24);   // global x = 440, y = 24

    // Semi-circular 260 x 260 arc gauge centered horizontally in right column (global x = 485, y = 68)
    s_fg_arc = lv_arc_create(right);
    lv_obj_remove_style_all(s_fg_arc);
    lv_obj_set_pos(s_fg_arc, 74, 68);
    lv_obj_set_size(s_fg_arc, 260, 260);
    lv_obj_clear_flag(s_fg_arc, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_arc_set_bg_angles(s_fg_arc, 180, 360);
    lv_arc_set_range(s_fg_arc, 0, 100);
    lv_arc_set_value(s_fg_arc, 0);

    lv_obj_set_style_arc_width(s_fg_arc, 22, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_fg_arc, lv_color_hex(COL_LINE), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(s_fg_arc, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(s_fg_arc, false, LV_PART_MAIN);

    lv_obj_set_style_arc_width(s_fg_arc, 22, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_fg_arc, lv_color_hex(COL_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(s_fg_arc, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(s_fg_arc, false, LV_PART_INDICATOR);

    lv_obj_set_style_opa(s_fg_arc, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_pad_all(s_fg_arc, 0, LV_PART_KNOB);
    s_fg_arc_val = 0;

    // Score centered inside the arch; Polish classification cleanly below the arch ends (y = 198)
    s_fg_val = std_label(right, STD_EMDASH, COL_TEXT, STD_FONT_84N);
    lv_obj_set_width(s_fg_val, COL_W);
    lv_obj_set_style_text_align(s_fg_val, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_fg_val, 0, 118);

    s_fg_lbl = std_label(right, "Brak danych", COL_MUTE, STD_FONT_28);
    lv_obj_set_width(s_fg_lbl, COL_W);
    lv_obj_set_style_text_align(s_fg_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_fg_lbl, 0, 206);

    s_fg_hist = std_label(right, "", COL_MUTE, STD_FONT_24);
    lv_obj_set_width(s_fg_hist, COL_W);
    lv_obj_set_style_text_align(s_fg_hist, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_fg_hist, 0, 260);

    if (DBG) Serial.println("[ScrMacro] Created (Standard Lcd.dc.html)");
    return scr;
}

static void update_vix(float vix, float vix_prev) {
    if (!s_vix_val) return;

    const bool vix_ok = (vix >= 0.1f && isfinite(vix));
    if (!vix_ok) {
        ui_label_set_text_safe(s_vix_val, STD_EMDASH);
        ui_label_set_text_safe(s_vix_regime, "Brak danych");
        set_vix_zones(-1);
        if (s_vix_marker) lv_obj_add_flag(s_vix_marker, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    char vbuf[16];
    std_fmt_price(vbuf, sizeof(vbuf), vix, 1);
    ui_label_set_text_safe(s_vix_val, vbuf);

    int zone;
    const char* regime;
    if (vix < 20.0f)      { zone = 0; regime = "Spokojnie"; }
    else if (vix < 30.0f) { zone = 1; regime = "Nerwowo"; }
    else                  { zone = 2; regime = "Panika"; }

    char rbuf[40];
    if (vix_prev > 0.1f && isfinite(vix_prev)) {
        const float pct = ((vix - vix_prev) / vix_prev) * 100.0f;
        char pbuf[16];
        std_fmt_pct(pbuf, sizeof(pbuf), pct, 1);
        snprintf(rbuf, sizeof(rbuf), "%s, %s", regime, pbuf);
    } else {
        snprintf(rbuf, sizeof(rbuf), "%s", regime);
    }
    ui_label_set_text_safe(s_vix_regime, rbuf);
    set_vix_zones(zone);

    if (s_vix_marker) {
        lv_coord_t mx = BAR_X + (lv_coord_t)(vix_norm(vix) * BAR_W + 0.5f) - (MARKER_W / 2);
        if (mx < BAR_X)                    mx = BAR_X;
        if (mx > BAR_X + BAR_W - MARKER_W) mx = BAR_X + BAR_W - MARKER_W;
        if (lv_obj_get_x(s_vix_marker) != mx) lv_obj_set_x(s_vix_marker, mx);
        lv_obj_clear_flag(s_vix_marker, LV_OBJ_FLAG_HIDDEN);
    }
}

static void update_fg(int val, int yest, int week, const char* label) {
    if (!s_fg_arc || !s_fg_val) return;

    const bool has_data = label && label[0] != '\0' && strcmp(label, "N/A") != 0;
    if (!has_data) {
        if (s_fg_arc_val != 0) {
            lv_arc_set_value(s_fg_arc, 0);
            s_fg_arc_val = 0;
        }
        ui_label_set_text_safe(s_fg_val, STD_EMDASH);
        ui_label_set_text_safe(s_fg_lbl, "Brak danych");
        ui_set_color_safe(s_fg_lbl, COL_MUTE);
        ui_label_set_text_safe(s_fg_hist, "");
        return;
    }

    if (val < 0)   val = 0;
    if (val > 100) val = 100;

    if (s_fg_arc_val != val) {
        lv_arc_set_value(s_fg_arc, val);
        s_fg_arc_val = val;
    }

    const uint32_t col = fg_zone_color(val);
    lv_color_t arc_col = lv_color_hex(col);
    if (lv_obj_get_style_arc_color(s_fg_arc, LV_PART_INDICATOR).full != arc_col.full) {
        lv_obj_set_style_arc_color(s_fg_arc, arc_col, LV_PART_INDICATOR);
    }

    char vbuf[8];
    snprintf(vbuf, sizeof(vbuf), "%d", val);
    ui_label_set_text_safe(s_fg_val, vbuf);
    ui_label_set_text_safe(s_fg_lbl, fg_label_pl(val));
    ui_set_color_safe(s_fg_lbl, col);

    char hbuf[40];
    hbuf[0] = '\0';
    if (yest >= 0 && week >= 0) {
        snprintf(hbuf, sizeof(hbuf), "Wczoraj %d " STD_MDOT " 7D %d", yest, week);
    } else if (yest >= 0) {
        snprintf(hbuf, sizeof(hbuf), "Wczoraj %d", yest);
    } else if (week >= 0) {
        snprintf(hbuf, sizeof(hbuf), "7D %d", week);
    }
    ui_label_set_text_safe(s_fg_hist, hbuf);
}

void screen_macro_update(const MacroData& m) {
    update_vix(m.vix, m.vix_prev);
    update_fg(m.fear_greed, m.fg_yesterday, m.fg_week, m.fg_label);
}

void screen_macro_on_enter() {
    // Static opaque rendering: no enter animation to avoid ST7701 transition jitter.
}
