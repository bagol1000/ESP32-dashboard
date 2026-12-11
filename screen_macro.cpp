#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include "screen_macro.h"
#include "ui_common.h"

// Left half: VIX value + level/change pills + piecewise-linear 3-zone bar.
// Right half: Crypto Fear & Greed half-gauge with active-zone highlighting + history row.
static const lv_coord_t HALF   = SCREEN_WIDTH / 2;   // 410
static const lv_coord_t PX     = 26;
static const lv_coord_t BAR_X  = PX;
static const lv_coord_t BAR_Y  = 180;
static const lv_coord_t BAR_W  = HALF - 2 * PX;      // 358
static const lv_coord_t BAR_H  = 10;
static const float      VIX_MAX = 60.0f;

static lv_obj_t* s_vix_val      = NULL;
static UiPill    s_vix_lvl_pill = {NULL, NULL};
static UiPill    s_vix_chg_pill = {NULL, NULL};
static lv_obj_t* s_vix_zones[3] = {NULL, NULL, NULL};
static lv_obj_t* s_vix_marker   = NULL;

static bool       s_vix_valid    = false;
static lv_coord_t s_vix_target_x = BAR_X;

static lv_obj_t*             s_fg_meter  = NULL;
static lv_meter_indicator_t* s_fg_arcs[5] = {NULL, NULL, NULL, NULL, NULL};
static lv_meter_indicator_t* s_fg_needle = NULL;
static lv_obj_t*             s_fg_val    = NULL;
static UiPill                s_fg_pill   = {NULL, NULL};
static lv_obj_t*             s_fg_hist   = NULL;

static bool s_fg_valid   = false;
static int  s_fg_val_cur = 0;

// Piecewise-linear mapping across three equal visual thirds:
// [0..20] -> [0..1/3], [20..30] -> [1/3..2/3], [30..60] -> [2/3..1]
static lv_coord_t vix_x(float v) {
    if (v < 0.0f)    v = 0.0f;
    if (v > VIX_MAX) v = VIX_MAX;
    float t;
    if (v <= 20.0f)      t = (v / 20.0f) * (1.0f / 3.0f);
    else if (v <= 30.0f) t = (1.0f / 3.0f) + ((v - 20.0f) / 10.0f) * (1.0f / 3.0f);
    else                 t = (2.0f / 3.0f) + ((v - 30.0f) / 30.0f) * (1.0f / 3.0f);
    return BAR_X + (lv_coord_t)(t * BAR_W + 0.5f);
}

static uint32_t vix_zone_color(int z) {
    if (z == 0) return COL_UP;
    if (z == 1) return COL_YELLOW;
    return COL_DOWN;
}

static uint32_t fg_zone_color(int z) {
    switch (z) {
        case 0:  return COL_DOWN;
        case 1:  return COL_ORANGE;
        case 2:  return COL_YELLOW;
        case 3:  return COL_LIGHTGREEN;
        default: return COL_UP;
    }
}

static uint32_t fg_zone_pill_bg(int z) {
    switch (z) {
        case 0:  return COL_DOWN_BG;
        case 1:  return COL_ORANGE_BG;
        case 2:  return COL_WARN_BG;
        default: return COL_UP_BG;
    }
}

static void set_vix_zone_highlight(int active_zone) {
    const lv_color_t bg = lv_color_hex(COL_BG);
    for (int i = 0; i < 3; i++) {
        if (!s_vix_zones[i]) continue;
        lv_color_t full = lv_color_hex(vix_zone_color(i));
        lv_color_t col  = (i == active_zone) ? full : lv_color_mix(full, bg, LV_OPA_30);
        if (lv_obj_get_style_bg_color(s_vix_zones[i], 0).full != col.full) {
            lv_obj_set_style_bg_color(s_vix_zones[i], col, 0);
        }
    }
}

static void set_fg_arc_highlight(int active_zone) {
    if (!s_fg_meter) return;
    const lv_color_t bg = lv_color_hex(COL_BG);
    bool changed = false;
    for (int i = 0; i < 5; i++) {
        if (!s_fg_arcs[i]) continue;
        lv_color_t full = lv_color_hex(fg_zone_color(i));
        lv_color_t col  = (i == active_zone) ? full : lv_color_mix(full, bg, LV_OPA_30);
        if (s_fg_arcs[i]->type_data.arc.color.full != col.full) {
            s_fg_arcs[i]->type_data.arc.color = col;
            changed = true;
        }
    }
    if (changed) lv_obj_invalidate(s_fg_meter);
}

static void vix_marker_anim_cb(void* var, int32_t v) {
    lv_obj_set_x((lv_obj_t*)var, (lv_coord_t)v);
}

static void fg_needle_anim_cb(void* var, int32_t v) {
    if (s_fg_meter) lv_meter_set_indicator_value(s_fg_meter, (lv_meter_indicator_t*)var, v);
}

static void animate_vix_marker(lv_coord_t from_x, lv_coord_t to_x) {
    if (!s_vix_marker) return;
    lv_anim_del(s_vix_marker, vix_marker_anim_cb);
    if (from_x == to_x) {
        lv_obj_set_x(s_vix_marker, to_x);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_vix_marker);
    lv_anim_set_exec_cb(&a, vix_marker_anim_cb);
    lv_anim_set_values(&a, from_x, to_x);
    lv_anim_set_time(&a, 350);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

static void animate_fg_needle(int from_val, int to_val) {
    if (!s_fg_meter || !s_fg_needle) return;
    lv_anim_del(s_fg_needle, fg_needle_anim_cb);
    if (from_val == to_val) {
        lv_meter_set_indicator_value(s_fg_meter, s_fg_needle, to_val);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_fg_needle);
    lv_anim_set_exec_cb(&a, fg_needle_anim_cb);
    lv_anim_set_values(&a, from_val, to_val);
    lv_anim_set_time(&a, 400);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

static lv_obj_t* make_vix_zone(lv_obj_t* p, float from, float to, uint32_t col) {
    lv_coord_t x1 = vix_x(from) + (from > 0.0f ? 2 : 0);
    lv_coord_t x2 = vix_x(to)   - (to < VIX_MAX ? 2 : 0);
    lv_obj_t* r = ui_panel(p, x1, BAR_Y, x2 - x1, BAR_H);
    lv_color_t dimmed = lv_color_mix(lv_color_hex(col), lv_color_hex(COL_BG), LV_OPA_30);
    lv_obj_set_style_bg_color(r, dimmed, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(r, 3, 0);
    return r;
}

static void make_scale_label(lv_obj_t* p, const char* text, float v, bool right_align) {
    lv_obj_t* l = ui_label(p, text, COL_LABEL, FONT_LABEL);
    lv_obj_update_layout(l);
    lv_coord_t w = lv_obj_get_width(l);
    lv_coord_t x;
    if (right_align)     x = vix_x(v) - w;
    else if (v > 0.0f)   x = vix_x(v) - w / 2;
    else                 x = vix_x(v);
    lv_obj_set_pos(l, x, BAR_Y + 20);
}

static void fmt_signed_delta(char* buf, size_t sz, int d) {
    if (d > 0)      snprintf(buf, sz, "+%d", d);
    else if (d < 0) snprintf(buf, sz, "%d", d);
    else            snprintf(buf, sz, "0");
}

lv_obj_t* screen_macro_create() {
    lv_obj_t* scr;
    lv_obj_t* cont = ui_screen_create(&scr);

    // ---- Left half: VIX (x = 0..410) ----
    lv_obj_t* t = ui_caps_label(cont, "VIX \xC2\xB7 S&P 500 VOLATILITY", COL_LABEL);
    lv_obj_set_pos(t, PX, 16);

    s_vix_val = ui_label(cont, "--", COL_TEXT, &font_light_64);
    lv_obj_set_pos(s_vix_val, PX, 44);

    // Flex row for level badge pill + daily change pill
    lv_obj_t* pills = ui_panel(cont, PX, 118, BAR_W, 28);
    lv_obj_add_flag(pills, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_flex_flow(pills, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(pills, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(pills, 10, 0);

    s_vix_lvl_pill = ui_pill_create(pills, "No data", COL_DIM, COL_SURFACE_HI, &font_med_16, 10, 3);
    s_vix_chg_pill = ui_pill_create(pills, "", COL_DIM, COL_SURFACE_HI, &font_med_16, 10, 3);
    lv_obj_add_flag(s_vix_chg_pill.box, LV_OBJ_FLAG_HIDDEN);

    s_vix_zones[0] = make_vix_zone(cont, 0.0f, 20.0f, COL_UP);
    s_vix_zones[1] = make_vix_zone(cont, 20.0f, 30.0f, COL_YELLOW);
    s_vix_zones[2] = make_vix_zone(cont, 30.0f, VIX_MAX, COL_DOWN);
    make_scale_label(cont, "0",   0.0f, false);
    make_scale_label(cont, "20", 20.0f, false);
    make_scale_label(cont, "30", 30.0f, false);
    make_scale_label(cont, "60+", VIX_MAX, true);

    s_vix_marker = ui_panel(cont, BAR_X, BAR_Y - 6, 4, 22);
    lv_obj_set_style_bg_color(s_vix_marker, lv_color_hex(COL_WHITE), 0);
    lv_obj_set_style_bg_opa(s_vix_marker, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_vix_marker, 2, 0);
    lv_obj_add_flag(s_vix_marker, LV_OBJ_FLAG_HIDDEN);

    ui_vline(cont, HALF, 14, CONTENT_H - 28, COL_DIV);

    // ---- Right half: Fear & Greed (x = 410..820) ----
    t = ui_caps_label(cont, "FEAR & GREED \xC2\xB7 CRYPTO", COL_LABEL);
    lv_obj_set_pos(t, HALF + PX, 16);

    const lv_coord_t cx = HALF + HALF / 2;   // 615
    const lv_coord_t cy = 142;
    const lv_coord_t r  = 98;                // top at y = 44, box ends at y = 240 < 276
    s_fg_meter = lv_meter_create(cont);
    lv_obj_remove_style_all(s_fg_meter);
    lv_obj_set_size(s_fg_meter, 2 * r, 2 * r);
    lv_obj_set_pos(s_fg_meter, cx - r, cy - r);
    lv_obj_clear_flag(s_fg_meter, LV_OBJ_FLAG_CLICKABLE);
    // Needle pivot dot
    lv_obj_set_style_size(s_fg_meter, 10, LV_PART_INDICATOR);
    lv_obj_set_style_radius(s_fg_meter, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_fg_meter, lv_color_hex(COL_WHITE), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_fg_meter, LV_OPA_COVER, LV_PART_INDICATOR);

    lv_meter_scale_t* sc = lv_meter_add_scale(s_fg_meter);
    lv_meter_set_scale_ticks(s_fg_meter, sc, 0, 0, 0, lv_color_hex(COL_BG));
    lv_meter_set_scale_range(s_fg_meter, sc, 0, 100, 180, 180);

    static const int arc_ranges[5][2] = {
        {0, 24}, {26, 44}, {46, 54}, {56, 74}, {76, 100}
    };
    const lv_color_t bg = lv_color_hex(COL_BG);
    for (int i = 0; i < 5; i++) {
        lv_color_t dimmed = lv_color_mix(lv_color_hex(fg_zone_color(i)), bg, LV_OPA_30);
        s_fg_arcs[i] = lv_meter_add_arc(s_fg_meter, sc, 11, dimmed, 0);
        lv_meter_set_indicator_start_value(s_fg_meter, s_fg_arcs[i], arc_ranges[i][0]);
        lv_meter_set_indicator_end_value(s_fg_meter, s_fg_arcs[i], arc_ranges[i][1]);
    }
    s_fg_needle = lv_meter_add_needle_line(s_fg_meter, sc, 3, lv_color_hex(COL_WHITE), -20);
    lv_meter_set_indicator_value(s_fg_meter, s_fg_needle, 0);
    lv_obj_add_flag(s_fg_meter, LV_OBJ_FLAG_HIDDEN);

    s_fg_val = ui_label(cont, "--", COL_TEXT, &font_light_44);
    lv_obj_set_width(s_fg_val, HALF);
    lv_obj_set_style_text_align(s_fg_val, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_fg_val, HALF, 154);

    // Centered wrapper for the classification pill so width changes stay perfectly centered
    lv_obj_t* fg_pill_wrap = ui_panel(cont, HALF, 202, HALF, 26);
    lv_obj_add_flag(fg_pill_wrap, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_flex_flow(fg_pill_wrap, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(fg_pill_wrap, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    s_fg_pill = ui_pill_create(fg_pill_wrap, "No data", COL_DIM, COL_SURFACE_HI, &font_med_16, 10, 3);

    s_fg_hist = ui_caps_label(cont, "", COL_LABEL);
    lv_obj_set_width(s_fg_hist, HALF);
    lv_obj_set_style_text_align(s_fg_hist, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_fg_hist, HALF, 238);

    if (DBG) Serial.println("[ScrMacro] Created");
    return scr;
}

static void update_vix(float vix, float vix_prev) {
    if (!s_vix_val) return;

    if (vix < 0.1f) {
        s_vix_valid = false;
        ui_label_set_text_safe(s_vix_val, "--");
        ui_pill_set(s_vix_lvl_pill, "No data", COL_DIM, COL_SURFACE_HI);
        lv_obj_add_flag(s_vix_chg_pill.box, LV_OBJ_FLAG_HIDDEN);
        set_vix_zone_highlight(-1);
        lv_anim_del(s_vix_marker, vix_marker_anim_cb);
        lv_obj_add_flag(s_vix_marker, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    char buf[28];
    snprintf(buf, sizeof(buf), "%.1f", vix);
    ui_label_set_text_safe(s_vix_val, buf);

    int zone;
    const char* lvl;
    uint32_t col, bg;
    if (vix < 20.0f)      { zone = 0; lvl = "Low";      col = COL_UP;     bg = COL_UP_BG; }
    else if (vix < 30.0f) { zone = 1; lvl = "Elevated"; col = COL_YELLOW; bg = COL_WARN_BG; }
    else                  { zone = 2; lvl = "High";     col = COL_DOWN;   bg = COL_DOWN_BG; }
    ui_pill_set(s_vix_lvl_pill, lvl, col, bg);
    set_vix_zone_highlight(zone);

    if (vix_prev > 0.1f) {
        float diff = vix - vix_prev;
        float pct  = (diff / vix_prev) * 100.0f;
        // For VIX, lower is calmer (COL_UP) and higher is stress (COL_DOWN)
        uint32_t c_fg, c_bg;
        if (diff <= -0.05f) {
            c_fg = COL_UP;   c_bg = COL_UP_BG;
            snprintf(buf, sizeof(buf), "%.1f (%.1f%%)", diff, pct);
        } else if (diff >= 0.05f) {
            c_fg = COL_DOWN; c_bg = COL_DOWN_BG;
            snprintf(buf, sizeof(buf), "+%.1f (+%.1f%%)", diff, pct);
        } else {
            c_fg = COL_LABEL; c_bg = COL_SURFACE_HI;
            snprintf(buf, sizeof(buf), "0.0 (0.0%%)");
        }
        ui_pill_set(s_vix_chg_pill, buf, c_fg, c_bg);
        lv_obj_clear_flag(s_vix_chg_pill.box, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_vix_chg_pill.box, LV_OBJ_FLAG_HIDDEN);
    }

    lv_coord_t tx = vix_x(vix) - 2;
    if (tx < BAR_X)              tx = BAR_X;
    if (tx > BAR_X + BAR_W - 4)  tx = BAR_X + BAR_W - 4;

    const bool was_valid = s_vix_valid;
    const bool moved     = !was_valid || (s_vix_target_x != tx);
    s_vix_target_x = tx;
    s_vix_valid    = true;
    lv_obj_clear_flag(s_vix_marker, LV_OBJ_FLAG_HIDDEN);
    if (moved) {
        lv_coord_t from_x = was_valid ? lv_obj_get_x(s_vix_marker) : BAR_X;
        animate_vix_marker(from_x, s_vix_target_x);
    }
}

static void update_fg(int val, int yest, int week, const char* label) {
    if (!s_fg_meter || !s_fg_needle) return;

    const bool has_data = label && label[0] != '\0' && strcmp(label, "N/A") != 0;
    if (!has_data) {
        s_fg_valid = false;
        ui_label_set_text_safe(s_fg_val, "--");
        ui_pill_set(s_fg_pill, "No data", COL_DIM, COL_SURFACE_HI);
        ui_label_set_text_safe(s_fg_hist, "");
        set_fg_arc_highlight(-1);
        lv_anim_del(s_fg_needle, fg_needle_anim_cb);
        lv_obj_add_flag(s_fg_meter, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    if (val < 0)   val = 0;
    if (val > 100) val = 100;

    int zone;
    if (val < 25)      zone = 0;
    else if (val < 45) zone = 1;
    else if (val < 55) zone = 2;
    else if (val < 75) zone = 3;
    else               zone = 4;

    lv_obj_clear_flag(s_fg_meter, LV_OBJ_FLAG_HIDDEN);
    set_fg_arc_highlight(zone);

    const bool was_valid = s_fg_valid;
    const int  prev_val  = s_fg_val_cur;
    s_fg_val_cur = val;
    s_fg_valid   = true;
    if (!was_valid || prev_val != val) {
        animate_fg_needle(was_valid ? prev_val : 0, val);
    }

    char buf[44];
    snprintf(buf, sizeof(buf), "%d", val);
    ui_label_set_text_safe(s_fg_val, buf);
    ui_pill_set(s_fg_pill, label, fg_zone_color(zone), fg_zone_pill_bg(zone));

    // Bottom comparison row: "YEST 48 (-2)  *  7D 52 (-6)" (using middle dot)
    buf[0] = '\0';
    char dy[8], dw[8];
    if (yest >= 0 && week >= 0) {
        fmt_signed_delta(dy, sizeof(dy), val - yest);
        fmt_signed_delta(dw, sizeof(dw), val - week);
        snprintf(buf, sizeof(buf), "YEST %d (%s)  \xC2\xB7  7D %d (%s)", yest, dy, week, dw);
    } else if (yest >= 0) {
        fmt_signed_delta(dy, sizeof(dy), val - yest);
        snprintf(buf, sizeof(buf), "YEST %d (%s)", yest, dy);
    } else if (week >= 0) {
        fmt_signed_delta(dw, sizeof(dw), val - week);
        snprintf(buf, sizeof(buf), "7D %d (%s)", week, dw);
    }
    ui_label_set_text_safe(s_fg_hist, buf);
}

void screen_macro_update(const MacroData& m) {
    update_vix(m.vix, m.vix_prev);
    update_fg(m.fear_greed, m.fg_yesterday, m.fg_week, m.fg_label);
}

void screen_macro_on_enter() {
    if (s_vix_valid && s_vix_marker) {
        lv_obj_set_x(s_vix_marker, BAR_X);
        animate_vix_marker(BAR_X, s_vix_target_x);
    }
    if (s_fg_valid && s_fg_meter && s_fg_needle) {
        lv_meter_set_indicator_value(s_fg_meter, s_fg_needle, 0);
        animate_fg_needle(0, s_fg_val_cur);
    }
}
