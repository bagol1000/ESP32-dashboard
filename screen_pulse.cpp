#include <Arduino.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "screen_pulse.h"
#include "ui_common.h"
#include "app_config.h"

struct PulseCard {
    lv_obj_t* box;
    lv_obj_t* accent;
    lv_obj_t* cat;
    lv_obj_t* name;
    lv_obj_t* val;
    UiPill    chg;
};

static PulseCard s_cards[PULSE_SLOTS];

static void fmt_pulse_value(char* buf, size_t sz, float v, uint8_t decimals, const char* unit) {
    if (!(v > 0.0f) || !isfinite(v)) {
        snprintf(buf, sz, "--");
        return;
    }
    const char* u = unit ? unit : "";
    if (decimals == 4) {
        snprintf(buf, sz, "%.4f%s", (double)v, u);
    } else if (decimals == 1) {
        if (v >= 1000.0f) {
            long whole = (long)floorf(v);
            int frac = (int)lroundf((v - (float)whole) * 10.0f);
            if (frac >= 10) { whole++; frac = 0; }
            char w[16];
            ui_fmt_thousands(w, sizeof(w), whole);
            snprintf(buf, sz, "%s.%d%s", w, frac, u);
        } else {
            snprintf(buf, sz, "%.1f%s", (double)v, u);
        }
    } else {
        if (v >= 1000.0f) {
            long whole = (long)floorf(v);
            int frac = (int)lroundf((v - (float)whole) * 100.0f);
            if (frac >= 100) { whole++; frac = 0; }
            char w[16];
            ui_fmt_thousands(w, sizeof(w), whole);
            snprintf(buf, sz, "%s.%02d%s", w, frac, u);
        } else {
            snprintf(buf, sz, "%.2f%s", (double)v, u);
        }
    }
}

lv_obj_t* screen_pulse_create() {
    lv_obj_t* scr;
    lv_obj_t* cont = ui_screen_create(&scr);
    memset(s_cards, 0, sizeof(s_cards));

    const int cols = 3, rows = 2;
    const lv_coord_t outer_x = 8, outer_y = 6, gap_x = 8, gap_y = 8;
    const lv_coord_t base_w  = (SCREEN_WIDTH - 2 * outer_x - (cols - 1) * gap_x) / cols;
    const lv_coord_t base_h  = (CONTENT_H    - 2 * outer_y - (rows - 1) * gap_y) / rows;

    for (int i = 0; i < PULSE_SLOTS; i++) {
        const int col = i % cols;
        const int row = i / cols;
        const lv_coord_t x = outer_x + col * (base_w + gap_x);
        const lv_coord_t y = outer_y + row * (base_h + gap_y);
        const lv_coord_t w = (col == cols - 1) ? (SCREEN_WIDTH - outer_x - x) : base_w;
        const lv_coord_t h = (row == rows - 1) ? (CONTENT_H    - outer_y - y) : base_h;

        PulseCard& c = s_cards[i];
        c.box = ui_panel(cont, x, y, w, h);
        lv_obj_set_style_bg_color(c.box, lv_color_hex(COL_SURFACE), 0);
        lv_obj_set_style_bg_opa(c.box, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(c.box, 8, 0);
        lv_obj_set_style_clip_corner(c.box, true, 0);

        c.accent = ui_panel(c.box, 0, 0, w, HAIRLINE_H);
        lv_obj_set_style_bg_color(c.accent, lv_color_hex(COL_BORDER), 0);
        lv_obj_set_style_bg_opa(c.accent, LV_OPA_COVER, 0);

        c.cat = ui_caps_label(c.box, "", COL_DIM);
        lv_obj_set_pos(c.cat, 14, 13);

        c.chg = ui_pill_create(c.box, "--", COL_DIM, COL_SURFACE_HI, &font_med_16, 7, 2);
        lv_obj_align(c.chg.box, LV_ALIGN_TOP_RIGHT, -12, 10);

        c.name = ui_label(c.box, "--", COL_SYMBOL, &font_med_18);
        lv_obj_set_pos(c.name, 14, 42);

        c.val = ui_label(c.box, "--", COL_TEXT, &font_reg_28);
        lv_obj_set_pos(c.val, 14, 74);
    }

    screen_pulse_apply_config();
    if (DBG) Serial.println("[ScrPulse] Created");
    return scr;
}

void screen_pulse_apply_config() {
    for (int i = 0; i < PULSE_SLOTS; i++) {
        PulseCard& c = s_cards[i];
        if (!c.box) continue;
        const PulseMeta* m = app_config_pulse_meta(g_ui_cfg.pulse_slots[i]);
        ui_label_set_text_safe(c.cat,  m ? m->category : "MARKET");
        ui_label_set_text_safe(c.name, m ? m->name     : g_ui_cfg.pulse_slots[i]);
        ui_label_set_text_safe(c.val,  "--");
        ui_pill_set(c.chg, "--", COL_DIM, COL_SURFACE_HI);
        lv_obj_align(c.chg.box, LV_ALIGN_TOP_RIGHT, -12, 10);
        ui_set_bg_color_safe(c.accent, COL_BORDER);
    }
}

void screen_pulse_update(int slot, const AssetData& d) {
    if (slot < 0 || slot >= PULSE_SLOTS) return;
    PulseCard& c = s_cards[slot];
    if (!c.box) return;

    const PulseMeta* m = app_config_pulse_meta(g_ui_cfg.pulse_slots[slot]);
    if (m) {
        ui_label_set_text_safe(c.cat,  m->category);
        ui_label_set_text_safe(c.name, m->name);
    }

    if (d.valid && d.price > 0.0f && isfinite(d.price)) {
        char vbuf[24], cbuf[16];
        fmt_pulse_value(vbuf, sizeof(vbuf), d.price, m ? m->decimals : 2, m ? m->unit : "");
        ui_label_set_text_safe(c.val, vbuf);

        const float pct = isfinite(d.change_pct) ? d.change_pct : 0.0f;
        ui_fmt_change(cbuf, sizeof(cbuf), pct);
        const uint32_t fg = (pct > 0.0f) ? COL_UP : (pct < 0.0f) ? COL_DOWN : COL_LABEL;
        ui_pill_set(c.chg, cbuf, fg, ui_change_bg_color(pct));
        lv_obj_align(c.chg.box, LV_ALIGN_TOP_RIGHT, -12, 10);
        ui_set_bg_color_safe(c.accent, (pct > 0.0f) ? COL_UP : (pct < 0.0f) ? COL_DOWN : COL_BORDER);
    } else {
        ui_label_set_text_safe(c.val, "--");
        ui_pill_set(c.chg, "--", COL_DIM, COL_SURFACE_HI);
        lv_obj_align(c.chg.box, LV_ALIGN_TOP_RIGHT, -12, 10);
        ui_set_bg_color_safe(c.accent, COL_BORDER);
    }
}
