#include <Arduino.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "screen_pulse.h"
#include "ui_common.h"
#include "ui_std.h"
#include "app_config.h"

// Redesigned Standard Global Pulse screen (finboard-handoff/prototyp/Lcd.dc.html):
// Locked 3x2 flat grid on the 820 x 306 safe canvas (above the 5 px progress bar & 9 px black mask).
// Each tile (~270 x 150) has COL_BG fill, radius 0, 2 px COL_LINE gridlines, NO accent bars/pills:
//   - Top row (y = 14): short instrument name (left, 28 px) + right-aligned Polish % change (28 px)
//   - Middle (y = 50):  Polish-formatted value (44 px tabular, respecting decimals & unit)
//   - Bottom (y = 112): subtle Polish category tag (24 px muted) — honest real data, no fake sparklines.
static const lv_coord_t PAD_X = 18;
static const lv_coord_t TOP_Y = 14;
static const lv_coord_t VAL_Y = 50;
static const lv_coord_t CAT_Y = 112;

struct PulseTile {
    lv_obj_t*        box;
    lv_obj_t*        name;
    lv_obj_t*        chg;
    lv_obj_t*        val;
    lv_obj_t*        cat;
    lv_coord_t       inner_w;
    const lv_font_t* val_font;
};

static PulseTile s_tiles[PULSE_SLOTS];

static const char* map_category_pl(const char* cat) {
    if (!cat || !cat[0]) return "RYNEK";
    if (strcmp(cat, "INDICES") == 0) return "INDEKS";
    if (strcmp(cat, "COMMOD")  == 0) return "SUROWIEC";
    if (strcmp(cat, "FX")      == 0) return "WALUTA";
    if (strcmp(cat, "BONDS")   == 0) return "OBLIGACJE";
    return cat;
}

static void fmt_pulse_value(char* buf, size_t sz, float v, uint8_t decimals, const char* unit) {
    if (!(v > 0.0f) || !isfinite(v)) {
        snprintf(buf, sz, STD_EMDASH);
        return;
    }
    char num[24];
    std_fmt_price(num, sizeof(num), v, (int)decimals);
    const char* u = (unit && unit[0]) ? unit : "";
    snprintf(buf, sz, "%s%s", num, u);
}

static void set_val_font(PulseTile& t, const char* txt) {
    const lv_font_t* want = STD_FONT_44N;
    if (txt && txt[0] &&
        lv_txt_get_width(txt, (uint32_t)strlen(txt), STD_FONT_44N, 0, LV_TEXT_FLAG_NONE) > t.inner_w) {
        want = STD_FONT_36N;
    }
    if (t.val_font != want) {
        lv_obj_set_style_text_font(t.val, want, 0);
        t.val_font = want;
    }
}

static void fit_pulse_header(PulseTile& t, const char* name_txt, const char* chg_txt) {
    if (!t.name || !t.chg) return;
    const char* nt = name_txt ? name_txt : "";
    const char* ct = chg_txt  ? chg_txt  : "";
    const lv_coord_t nw28 = lv_txt_get_width(nt, strlen(nt), STD_FONT_28, 0, LV_TEXT_FLAG_NONE);
    const lv_coord_t cw28 = lv_txt_get_width(ct, strlen(ct), STD_FONT_28, 0, LV_TEXT_FLAG_NONE);
    const lv_font_t* f = (nw28 + cw28 + 8 <= t.inner_w) ? STD_FONT_28 : STD_FONT_24;
    if (lv_obj_get_style_text_font(t.name, 0) != f) lv_obj_set_style_text_font(t.name, f, 0);
    if (lv_obj_get_style_text_font(t.chg,  0) != f) lv_obj_set_style_text_font(t.chg,  f, 0);
    const lv_coord_t cw = lv_txt_get_width(ct, strlen(ct), f, 0, LV_TEXT_FLAG_NONE);
    lv_coord_t max_nw = t.inner_w - cw - 6;
    if (max_nw < 48) max_nw = 48;
    lv_obj_set_width(t.name, max_nw);
}

lv_obj_t* screen_pulse_create() {
    lv_obj_t* scr = NULL;
    lv_obj_t* safe = std_screen_create(&scr, COL_BG);
    std_screen_mark_fullbleed(SCR_PULSE, true);

    // Outer container filled with COL_LINE forms crisp 2 px outer frame & interior gridlines
    lv_obj_t* cont = std_box(safe, 0, 0, STD_SCREEN_W, STD_CONTENT_H, COL_LINE, 0);
    memset(s_tiles, 0, sizeof(s_tiles));

    const int        cols   = 3;
    const int        rows   = 2;
    const lv_coord_t pad    = HAIRLINE_H;
    const lv_coord_t gap    = HAIRLINE_H;
    const lv_coord_t base_w = (STD_SCREEN_W  - 2 * pad - (cols - 1) * gap) / cols;
    const lv_coord_t base_h = (STD_CONTENT_H - 2 * pad - (rows - 1) * gap) / rows;

    for (int i = 0; i < PULSE_SLOTS; i++) {
        const int col = i % cols;
        const int row = i / cols;
        const lv_coord_t x = pad + col * (base_w + gap);
        const lv_coord_t y = pad + row * (base_h + gap);
        const lv_coord_t w = (col == cols - 1) ? (STD_SCREEN_W  - pad - x) : base_w;
        const lv_coord_t h = (row == rows - 1) ? (STD_CONTENT_H - pad - y) : base_h;

        PulseTile& t = s_tiles[i];
        t.box      = std_box(cont, x, y, w, h, COL_BG, 0);
        t.inner_w  = w - 2 * PAD_X;
        t.val_font = STD_FONT_44N;

        t.name = std_label(t.box, STD_EMDASH, COL_TEXT, STD_FONT_28);
        lv_label_set_long_mode(t.name, LV_LABEL_LONG_DOT);
        lv_obj_set_pos(t.name, PAD_X, TOP_Y);

        t.chg = std_label(t.box, STD_EMDASH, COL_MUTE, STD_FONT_28);
        lv_obj_align(t.chg, LV_ALIGN_TOP_RIGHT, -PAD_X, TOP_Y);

        t.val = std_label(t.box, STD_EMDASH, COL_TEXT, STD_FONT_44N);
        lv_obj_set_pos(t.val, PAD_X, VAL_Y);

        t.cat = std_label(t.box, "", COL_MUTE, STD_FONT_24);
        lv_obj_set_pos(t.cat, PAD_X, CAT_Y);
    }

    screen_pulse_apply_config();
    if (DBG) Serial.println("[ScrPulse] Created (Standard Lcd.dc.html)");
    return scr;
}

void screen_pulse_apply_config() {
    for (int i = 0; i < PULSE_SLOTS; i++) {
        PulseTile& t = s_tiles[i];
        if (!t.box) continue;

        const PulseMeta* m = app_config_pulse_meta(g_ui_cfg.pulse_slots[i]);
        const char* nm = m ? m->name : g_ui_cfg.pulse_slots[i];
        fit_pulse_header(t, nm, STD_EMDASH);
        ui_label_set_text_safe(t.name, nm);
        ui_label_set_text_safe(t.cat,  map_category_pl(m ? m->category : NULL));

        set_val_font(t, STD_EMDASH);
        ui_label_set_text_safe(t.val, STD_EMDASH);

        ui_label_set_text_safe(t.chg, STD_EMDASH);
        ui_set_color_safe(t.chg, COL_MUTE);
        lv_obj_align(t.chg, LV_ALIGN_TOP_RIGHT, -PAD_X, TOP_Y);
    }
}

void screen_pulse_update(int slot, const AssetData& d) {
    if (slot < 0 || slot >= PULSE_SLOTS) return;
    PulseTile& t = s_tiles[slot];
    if (!t.box) return;

    const PulseMeta* m = app_config_pulse_meta(g_ui_cfg.pulse_slots[slot]);
    const char* nm = m ? m->name : g_ui_cfg.pulse_slots[slot];
    if (m) {
        ui_label_set_text_safe(t.name, m->name);
        ui_label_set_text_safe(t.cat,  map_category_pl(m->category));
    }

    if (d.valid && d.price > 0.0f && isfinite(d.price)) {
        char vbuf[28];
        fmt_pulse_value(vbuf, sizeof(vbuf), d.price, m ? m->decimals : 2, m ? m->unit : "");
        set_val_font(t, vbuf);
        ui_label_set_text_safe(t.val, vbuf);

        const float pct = isfinite(d.change_pct) ? d.change_pct : 0.0f;
        char cbuf[20];
        std_fmt_pct(cbuf, sizeof(cbuf), pct, 2);
        fit_pulse_header(t, nm, cbuf);
        ui_label_set_text_safe(t.chg, cbuf);
        ui_set_color_safe(t.chg, std_change_color(pct));
        lv_obj_align(t.chg, LV_ALIGN_TOP_RIGHT, -PAD_X, TOP_Y);
    } else {
        set_val_font(t, STD_EMDASH);
        ui_label_set_text_safe(t.val, STD_EMDASH);

        fit_pulse_header(t, nm, STD_EMDASH);
        ui_label_set_text_safe(t.chg, STD_EMDASH);
        ui_set_color_safe(t.chg, COL_MUTE);
        lv_obj_align(t.chg, LV_ALIGN_TOP_RIGHT, -PAD_X, TOP_Y);
    }
}
