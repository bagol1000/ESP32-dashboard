#include <Arduino.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <time.h>
#include "esp_heap_caps.h"
#include "screen_pc_monitor.h"
#include "ui_common.h"
#include "ui_std.h"
#include "ui_theme.h"

// Pixel-accurate LVGL 8.3 port of pc-monitor-820x320.html.
// - Safe area 820 x 311 (y = 0..310); y = 311..319 stays pure #000000.
// - All text positioned by exact BASELINE: y_top = baseline - (font->line_height - font->base_line).
// - All widgets created once in screen_pc_monitor_create() and updated in place.

static const uint32_t PC_BG         = 0x05070BU;
static const uint32_t PC_CARD       = 0x0C111BU;
static const uint32_t PC_UNLIT      = 0x1C2436U;
static const uint32_t PC_TEXT       = 0xF2F6FFU;
static const uint32_t PC_MUTE       = 0x93A0B8U;
static const uint32_t PC_CPU        = 0x00F0FFU;
static const uint32_t PC_CPU_BDR    = 0x085D69U;
static const uint32_t PC_CPU_FILL   = 0x0A353FU;
static const uint32_t PC_GPU        = 0xC84BFFU;
static const uint32_t PC_GPU_BDR    = 0x4C2569U;
static const uint32_t PC_GPU_FILL   = 0x2A1A3FU;
static const uint32_t PC_RAM        = 0x00FF9DU;
static const uint32_t PC_RAM_BDR    = 0x086247U;
static const uint32_t PC_NET_DN     = 0x38BDF8U;
static const uint32_t PC_NET_UP     = 0xFF9F1CU;
static const uint32_t PC_NET_BDR    = 0x1B4B66U;
static const uint32_t PC_COOL       = 0x00FF9DU;
static const uint32_t PC_WARM       = 0xFFB800U;
static const uint32_t PC_WARM_BG    = 0x3D3216U;
static const uint32_t PC_HOT        = 0xFF3B5CU;
static const uint32_t PC_HOT_INK    = 0x14060AU;
static const uint32_t PC_OFF_BG     = 0x2E111AU;

// Sparkline canvas dimensions (placed at card-local x=14..272, y=208..254 -> 258 x 46 px)
static const int SP_X0   = 14;
static const int SP_Y0   = 208;
static const int SP_W    = 258;
static const int SP_H    = 46;
static const int SP_TOP  = 4;     // card-local y=212
static const int SP_BOT  = 42;    // card-local y=250 (span = 38 px = 100% * 0.38)
static const int SP_LX0  = 2;     // card-local x=16
static const int SP_LX1  = 252;   // card-local x=266 (span = 250 px across 60 pts)

enum AlignH : uint8_t { AL_L = 0, AL_C = 1, AL_R = 2 };

struct BaselineLabel {
    lv_obj_t*        lbl;
    const lv_font_t* font;
    AlignH           align;
    lv_coord_t       x;
    lv_coord_t       baseline;
    lv_coord_t       w;
};

struct HeroUnit {
    lv_obj_t*            card;
    lv_obj_t*            name_lbl;
    BaselineLabel        name_bl;
    lv_obj_t*            meter;
    lv_meter_scale_t*    scale;
    lv_meter_indicator_t* ind_bar;
    lv_meter_indicator_t* ind_tip;
    BaselineLabel        load_bl;
    BaselineLabel        pct_bl;
    lv_obj_t*            temp_box;
    BaselineLabel        temp_bl;
    BaselineLabel        deg_bl;
    BaselineLabel        sub_val_bl;
    BaselineLabel        sub_tot_bl;   // GPU "/16" only (NULL for CPU)
    lv_obj_t*            canvas;
    lv_color_t*          cbuf;
    uint32_t             accent;
    uint32_t             fill_col;
    uint32_t             norm_bdr;
    uint8_t              last_bdr_w;
    uint32_t             last_bdr_col;
    int                  last_lit;
};

static lv_obj_t*     s_canvas      = NULL;
static lv_obj_t*     s_hdr_dot     = NULL;
static BaselineLabel s_hdr_rig;
static lv_obj_t*     s_ping_box    = NULL;
static BaselineLabel s_ping_bl;
static BaselineLabel s_clk_bl;

static HeroUnit      s_cpu;
static HeroUnit      s_gpu;

static BaselineLabel s_ram_pct_bl;
static BaselineLabel s_ram_used_bl;
static BaselineLabel s_ram_tot_bl;
static lv_obj_t*     s_ram_segs[16];
static int           s_ram_lit     = -1;

static BaselineLabel s_net_dn_bl;
static BaselineLabel s_net_up_bl;
static lv_obj_t*     s_net_dn_bars[PC_NET_BARS];
static lv_obj_t*     s_net_up_bars[PC_NET_BARS];

static uint32_t      s_last_seq    = 0xFFFFFFFFU;
static int           s_last_online = -1;
static int           s_last_min    = -1;
static bool          s_last_12h    = false;
static char          s_last_cfg_name[PC_NAME_LEN] = "";

// ---------------------------------------------------------------- baseline label helper

static lv_coord_t baseline_top(const lv_font_t* font, lv_coord_t baseline) {
    return baseline - (font->line_height - font->base_line);
}

static BaselineLabel make_bl(lv_obj_t* parent, const char* text, uint32_t color,
                             const lv_font_t* font, AlignH align,
                             lv_coord_t x, lv_coord_t baseline, lv_coord_t box_w = 0) {
    BaselineLabel b;
    b.font     = font;
    b.align    = align;
    b.x        = x;
    b.baseline = baseline;
    b.w        = box_w;
    b.lbl      = std_label(parent, text, color, font);

    const lv_coord_t y = baseline_top(font, baseline);
    if (align == AL_L) {
        if (box_w > 0) {
            lv_obj_set_width(b.lbl, box_w);
            lv_label_set_long_mode(b.lbl, LV_LABEL_LONG_DOT);
        }
        lv_obj_set_style_text_align(b.lbl, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_pos(b.lbl, x, y);
    } else if (align == AL_C) {
        const lv_coord_t w = (box_w > 0) ? box_w : 120;
        b.w = w;
        lv_obj_set_width(b.lbl, w);
        lv_obj_set_style_text_align(b.lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(b.lbl, x - w / 2, y);
    } else {
        const lv_coord_t w = (box_w > 0) ? box_w : 160;
        b.w = w;
        lv_obj_set_width(b.lbl, w);
        lv_label_set_long_mode(b.lbl, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(b.lbl, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(b.lbl, x - w, y);
    }
    return b;
}

static void bl_set(BaselineLabel& b, const char* text, uint32_t color) {
    ui_set_color_safe(b.lbl, color);
    ui_label_set_text_safe(b.lbl, text);
}

static lv_obj_t* make_card(lv_obj_t* parent, lv_coord_t x, lv_coord_t y,
                           lv_coord_t w, lv_coord_t h, uint32_t bdr_col, lv_coord_t bdr_w = 1) {
    lv_obj_t* c = std_box(parent, x, y, w, h, PC_CARD, 12);
    lv_obj_set_style_border_width(c, bdr_w, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(bdr_col), 0);
    lv_obj_set_style_border_opa(c, LV_OPA_COVER, 0);
    return c;
}

// ---------------------------------------------------------------- sparkline canvas renderer

static inline void put_px(lv_color_t* buf, int x, int y, lv_color_t c) {
    if (x >= 0 && x < SP_W && y >= 0 && y < SP_H) buf[y * SP_W + x] = c;
}

static void draw_line_2px(lv_color_t* buf, int x0, int y0, int x1, int y1, lv_color_t c) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        put_px(buf, x0, y0, c);
        put_px(buf, x0, y0 + 1, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void draw_disc(lv_color_t* buf, int cx, int cy, int r, lv_color_t c) {
    const int rr = r * r;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy <= rr) put_px(buf, cx + dx, cy + dy, c);
        }
    }
}

static void render_sparkline(HeroUnit& u, const float* hist, uint8_t n, bool online) {
    if (!u.canvas || !u.cbuf) return;

    const lv_color_t bg_c   = lv_color_hex(PC_CARD);
    const lv_color_t grid_c = lv_color_hex(PC_UNLIT);
    const lv_color_t fill_c = lv_color_hex(u.fill_col);
    const lv_color_t line_c = lv_color_hex(u.accent);
    const lv_color_t dot_c  = lv_color_hex(PC_TEXT);

    // Clear canvas to card background
    for (int i = 0; i < SP_W * SP_H; i++) u.cbuf[i] = bg_c;

    // Guide lines at y = 212 (SP_TOP) and y = 250 (SP_BOT), x = 16..270 (2..256)
    for (int x = SP_LX0; x <= SP_W - 2; x++) {
        put_px(u.cbuf, x, SP_TOP, grid_c);
        put_px(u.cbuf, x, SP_BOT, grid_c);
    }

    if (!online || n == 0) {
        lv_obj_invalidate(u.canvas);
        return;
    }

    // Map samples onto the right-aligned 60-slot grid (oldest on left, newest at SP_LX1 = x 266)
    int px[PC_HIST_LEN];
    int py[PC_HIST_LEN];
    int valid_n = 0;
    const int offset = (int)PC_HIST_LEN - (int)n;
    for (int i = 0; i < (int)n && i < PC_HIST_LEN; i++) {
        float v = hist[i];
        if (!isfinite(v)) continue;
        if (v < 0.0f) v = 0.0f;
        if (v > 100.0f) v = 100.0f;
        const int slot = offset + i;
        px[valid_n] = SP_LX0 + (int)lroundf((float)slot * (float)(SP_LX1 - SP_LX0) / (float)(PC_HIST_LEN - 1));
        py[valid_n] = SP_BOT - (int)lroundf(v * 0.38f);
        if (py[valid_n] < SP_TOP) py[valid_n] = SP_TOP;
        if (py[valid_n] > SP_BOT) py[valid_n] = SP_BOT;
        valid_n++;
    }

    if (valid_n >= 2) {
        // Flat polygon fill under polyline down to SP_BOT
        for (int i = 0; i < valid_n - 1; i++) {
            const int x0 = px[i], y0 = py[i];
            const int x1 = px[i + 1], y1 = py[i + 1];
            const int span = x1 - x0;
            if (span <= 0) continue;
            for (int x = x0; x <= x1; x++) {
                const int yt = y0 + ((y1 - y0) * (x - x0)) / span;
                for (int y = yt; y < SP_BOT; y++) put_px(u.cbuf, x, y, fill_c);
            }
        }
        // Re-draw bottom guide line clean over fill edge
        for (int x = SP_LX0; x <= SP_W - 2; x++) put_px(u.cbuf, x, SP_BOT, grid_c);
        // 2 px neon polyline
        for (int i = 0; i < valid_n - 1; i++) {
            draw_line_2px(u.cbuf, px[i], py[i], px[i + 1], py[i + 1], line_c);
        }
    }
    if (valid_n >= 1) {
        draw_disc(u.cbuf, px[valid_n - 1], py[valid_n - 1], 4, dot_c);
    }

    lv_obj_invalidate(u.canvas);
}

// ---------------------------------------------------------------- hero unit builder (CPU / GPU)

static void create_hero_unit(HeroUnit& u, lv_coord_t x0, lv_coord_t y0,
                             const char* title, const char* sub_label, bool has_total,
                             uint32_t accent, uint32_t fill_col, uint32_t norm_bdr) {
    memset(&u, 0, sizeof(u));
    u.accent       = accent;
    u.fill_col     = fill_col;
    u.norm_bdr     = norm_bdr;
    u.last_bdr_w   = 1;
    u.last_bdr_col = norm_bdr;
    u.last_lit     = -1;

    // Decorative card box sits behind content on s_canvas so changing border 1->2 px never shifts children
    u.card = make_card(s_canvas, x0, y0, 286, 267, norm_bdr, 1);

    // Card header labels (exact screen baselines from spec)
    make_bl(s_canvas, title, accent, &pc_eb_24, AL_L, x0 + 16, 70);
    u.name_bl  = make_bl(s_canvas, "--", PC_MUTE, &pc_sb_18, AL_R, x0 + 270, 68, 175);
    u.name_lbl = u.name_bl.lbl;

    // Sparkline canvas (drawn behind gauge bottom / below card metrics)
    u.cbuf = (lv_color_t*)heap_caps_malloc((size_t)SP_W * SP_H * sizeof(lv_color_t),
                                           MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!u.cbuf) u.cbuf = (lv_color_t*)malloc((size_t)SP_W * SP_H * sizeof(lv_color_t));
    if (u.cbuf) {
        u.canvas = lv_canvas_create(s_canvas);
        lv_canvas_set_buffer(u.canvas, u.cbuf, SP_W, SP_H, LV_IMG_CF_TRUE_COLOR);
        lv_obj_set_pos(u.canvas, x0 + SP_X0, y0 + SP_Y0);
        lv_obj_clear_flag(u.canvas, LV_OBJ_FLAG_SCROLLABLE);
    }

    // Gauge: lv_meter, 46 ticks over 270 deg, rotation 135, outer radius 76 (diameter 152)
    // Center at card-local (92, 130) -> top-left (x0 + 16, y0 + 54)
    u.meter = lv_meter_create(s_canvas);
    lv_obj_set_pos(u.meter, x0 + 16, y0 + 54);
    lv_obj_set_size(u.meter, 152, 152);
    lv_obj_set_style_bg_opa(u.meter, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(u.meter, 0, 0);
    lv_obj_set_style_pad_all(u.meter, 0, 0);
    lv_obj_remove_style(u.meter, NULL, LV_PART_INDICATOR);
    lv_obj_clear_flag(u.meter, LV_OBJ_FLAG_SCROLLABLE);

    u.scale = lv_meter_add_scale(u.meter);
    lv_meter_set_scale_range(u.meter, u.scale, 0, 45, 270, 135);
    lv_meter_set_scale_ticks(u.meter, u.scale, 46, 4, 14, lv_color_hex(PC_UNLIT));
    u.ind_bar = lv_meter_add_scale_lines(u.meter, u.scale, lv_color_hex(accent), lv_color_hex(accent), false, 0);
    u.ind_tip = lv_meter_add_scale_lines(u.meter, u.scale, lv_color_hex(PC_TEXT), lv_color_hex(PC_TEXT), false, 0);
    lv_meter_set_indicator_start_value(u.meter, u.ind_bar, 0);
    lv_meter_set_indicator_end_value(u.meter, u.ind_bar, -1);
    lv_meter_set_indicator_start_value(u.meter, u.ind_tip, 0);
    lv_meter_set_indicator_end_value(u.meter, u.ind_tip, -1);

    // Center hero load % (center x = x0 + 92, baseline = 188 / 218)
    u.load_bl = make_bl(s_canvas, "--", PC_TEXT, &pc_eb_60, AL_C, x0 + 92, 188, 120);
    u.pct_bl  = make_bl(s_canvas, "%",  PC_MUTE, &pc_sb_18, AL_C, x0 + 92, 218, 60);

    // Temperature plate: 92 x 60, radius 8, border 2 at card-local (178, 54)
    u.temp_box = std_box(s_canvas, x0 + 178, y0 + 54, 92, 60, PC_CARD, 8);
    lv_obj_set_style_border_width(u.temp_box, 2, 0);
    lv_obj_set_style_border_color(u.temp_box, lv_color_hex(PC_UNLIT), 0);
    lv_obj_set_style_border_opa(u.temp_box, LV_OPA_COVER, 0);

    u.temp_bl = make_bl(s_canvas, "--", PC_MUTE, &pc_eb_40, AL_L, x0 + 185, 134, 86);
    u.deg_bl  = make_bl(s_canvas, "\xC2\xB0" "C", PC_MUTE, &pc_eb_18, AL_R, x0 + 263, 119, 36);

    // Sub-metric (GHz or VRAM GB)
    make_bl(s_canvas, sub_label, PC_MUTE, &pc_sb_18, AL_L, x0 + 178, 177);
    u.sub_val_bl = make_bl(s_canvas, "--", PC_TEXT, &pc_eb_28, AL_L, x0 + 178, 210, 96);
    if (has_total) {
        u.sub_tot_bl = make_bl(s_canvas, "", PC_MUTE, &pc_sb_18, AL_R, x0 + 272, 209, 54);
    } else {
        u.sub_tot_bl.lbl = NULL;
    }

    render_sparkline(u, NULL, 0, false);
}

static bool update_hero_unit(HeroUnit& u, const char* hw_name, float load, float temp,
                             const float* hist, uint8_t hist_n, bool online) {
    // Hardware short label
    if (online && hw_name && hw_name[0]) {
        bl_set(u.name_bl, hw_name, PC_MUTE);
    } else {
        bl_set(u.name_bl, "--", PC_MUTE);
    }

    // Load gauge & 60 px hero number
    int lit = 0;
    if (online && isfinite(load)) {
        float cl = load;
        if (cl < 0.0f) cl = 0.0f;
        if (cl > 100.0f) cl = 100.0f;
        int pct_i = (int)lroundf(cl);
        char lbuf[8];
        snprintf(lbuf, sizeof(lbuf), "%d", pct_i);
        bl_set(u.load_bl, lbuf, PC_TEXT);
        bl_set(u.pct_bl, "%", PC_MUTE);

        lit = (int)lroundf(cl / 100.0f * 46.0f);
        if (lit < 1) lit = 1;
        if (lit > 46) lit = 46;
    } else {
        bl_set(u.load_bl, "--", PC_MUTE);
        bl_set(u.pct_bl, "%", PC_UNLIT);
        lit = 0;
    }

    if (lit != u.last_lit) {
        u.last_lit = lit;
        if (lit <= 0) {
            lv_meter_set_indicator_start_value(u.meter, u.ind_bar, 0);
            lv_meter_set_indicator_end_value(u.meter, u.ind_bar, -1);
            lv_meter_set_indicator_start_value(u.meter, u.ind_tip, 0);
            lv_meter_set_indicator_end_value(u.meter, u.ind_tip, -1);
        } else {
            if (lit >= 2) {
                lv_meter_set_indicator_start_value(u.meter, u.ind_bar, 0);
                lv_meter_set_indicator_end_value(u.meter, u.ind_bar, lit - 2);
            } else {
                lv_meter_set_indicator_start_value(u.meter, u.ind_bar, 0);
                lv_meter_set_indicator_end_value(u.meter, u.ind_bar, -1);
            }
            lv_meter_set_indicator_start_value(u.meter, u.ind_tip, lit - 1);
            lv_meter_set_indicator_end_value(u.meter, u.ind_tip, lit - 1);
        }
    }

    // Temperature plate & thermal thresholds
    bool is_hot = false;
    uint32_t plate_bg  = PC_CARD;
    uint32_t plate_bdr = PC_UNLIT;
    uint32_t plate_ink = PC_MUTE;
    bool     hide_unit = false;
    char     tbuf[10]  = "--";

    if (online && isfinite(temp)) {
        int ti = (int)lroundf(temp);
        if (ti < -20) ti = -20;
        if (ti > 199) ti = 199;
        snprintf(tbuf, sizeof(tbuf), "%d", ti);
        if (ti >= 80) {
            is_hot    = true;
            plate_bg  = PC_HOT;
            plate_bdr = PC_HOT;
            plate_ink = PC_HOT_INK;
        } else if (ti >= 65) {
            plate_bg  = PC_WARM_BG;
            plate_bdr = PC_WARM;
            plate_ink = PC_WARM;
        } else {
            plate_bg  = PC_CARD;
            plate_bdr = PC_COOL;
            plate_ink = PC_COOL;
        }
        if (ti >= 100) hide_unit = true;
    }

    ui_set_bg_color_safe(u.temp_box, plate_bg);
    lv_obj_set_style_border_color(u.temp_box, lv_color_hex(plate_bdr), 0);

    // Center 3-digit temps (>= 100) inside the 92 px plate, left-align 2-digit temps at spec x
    const lv_coord_t ty = baseline_top(u.temp_bl.font, u.temp_bl.baseline);
    if (hide_unit) {
        lv_obj_set_width(u.temp_bl.lbl, 92);
        lv_obj_set_style_text_align(u.temp_bl.lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(u.temp_bl.lbl, u.temp_bl.x - 7, ty);
        lv_obj_add_flag(u.deg_bl.lbl, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_set_width(u.temp_bl.lbl, 86);
        lv_obj_set_style_text_align(u.temp_bl.lbl, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_pos(u.temp_bl.lbl, u.temp_bl.x, ty);
        lv_obj_clear_flag(u.deg_bl.lbl, LV_OBJ_FLAG_HIDDEN);
        bl_set(u.deg_bl, "\xC2\xB0" "C", plate_ink);
    }
    bl_set(u.temp_bl, tbuf, plate_ink);

    // Card border becomes 2 px #FF3B5C when >= 80 °C
    const uint8_t  want_bw  = is_hot ? 2 : 1;
    const uint32_t want_col = is_hot ? PC_HOT : u.norm_bdr;
    if (want_bw != u.last_bdr_w || want_col != u.last_bdr_col) {
        u.last_bdr_w   = want_bw;
        u.last_bdr_col = want_col;
        lv_obj_set_style_border_width(u.card, want_bw, 0);
        lv_obj_set_style_border_color(u.card, lv_color_hex(want_col), 0);
    }

    render_sparkline(u, hist, hist_n, online);
    return is_hot;
}

// ---------------------------------------------------------------- public API

lv_obj_t* screen_pc_monitor_create() {
    lv_obj_t* scr = NULL;
    s_canvas = std_screen_create(&scr, PC_BG);
    std_screen_mark_fullbleed(SCR_PC_MONITOR, true);

    // ---- Header (y 0..32) ----
    s_hdr_dot = std_box(s_canvas, 16, 13, 10, 10, PC_HOT, 5);
    make_bl(s_canvas, "PC MONITOR", PC_TEXT, &pc_eb_18, AL_L, 36, 24);
    s_hdr_rig = make_bl(s_canvas, "WORKSTATION", PC_MUTE, &pc_sb_18, AL_L, 158, 24, 420);

    s_ping_box = std_box(s_canvas, 594, 6, 122, 24, PC_OFF_BG, 12);
    lv_obj_set_style_border_width(s_ping_box, 1, 0);
    lv_obj_set_style_border_color(s_ping_box, lv_color_hex(PC_HOT), 0);
    lv_obj_set_style_border_opa(s_ping_box, LV_OPA_COVER, 0);
    s_ping_bl = make_bl(s_canvas, "PC OFFLINE", PC_HOT, &pc_sb_18, AL_C, 655, 24, 122);

    s_clk_bl = make_bl(s_canvas, "--:--", PC_TEXT, &pc_eb_24, AL_R, 804, 24, 110);

    // ---- CPU & GPU hero cards ----
    create_hero_unit(s_cpu,   8, 36, "CPU", "GHz",     false, PC_CPU, PC_CPU_FILL, PC_CPU_BDR);
    create_hero_unit(s_gpu, 302, 36, "GPU", "VRAM GB", true,  PC_GPU, PC_GPU_FILL, PC_GPU_BDR);

    // ---- RAM card (x 596, y 36, w 216, h 127) ----
    make_card(s_canvas, 596, 36, 216, 127, PC_RAM_BDR, 1);
    make_bl(s_canvas, "RAM", PC_RAM, &pc_eb_24, AL_L, 610, 70);
    s_ram_pct_bl  = make_bl(s_canvas, "--",     PC_TEXT, &pc_eb_24, AL_R, 798, 70, 90);
    s_ram_used_bl = make_bl(s_canvas, "--",     PC_TEXT, &pc_eb_40, AL_L, 610, 118, 118);
    s_ram_tot_bl  = make_bl(s_canvas, "/ -- GB", PC_MUTE, &pc_sb_18, AL_R, 798, 117, 94);

    for (int i = 0; i < 16; i++) {
        s_ram_segs[i] = std_box(s_canvas, 610 + i * 12, 135, 8, 14, PC_UNLIT, 1);
    }

    // ---- NET card (x 596, y 171, w 216, h 132) ----
    make_card(s_canvas, 596, 171, 216, 132, PC_NET_BDR, 1);
    make_bl(s_canvas, "NET",  PC_NET_DN, &pc_eb_24, AL_L, 610, 205);
    make_bl(s_canvas, "MB/s", PC_MUTE,   &pc_sb_18, AL_R, 798, 203, 70);

    make_bl(s_canvas, "\xE2\x86\x93", PC_NET_DN, &pc_eb_28, AL_L, 610, 245);
    s_net_dn_bl = make_bl(s_canvas, "--", PC_TEXT, &pc_eb_28, AL_R, 722, 245, 92);

    make_bl(s_canvas, "\xE2\x86\x91", PC_NET_UP, &pc_eb_28, AL_L, 610, 285);
    s_net_up_bl = make_bl(s_canvas, "--", PC_TEXT, &pc_eb_28, AL_R, 722, 285, 92);

    for (int i = 0; i < PC_NET_BARS; i++) {
        s_net_dn_bars[i] = std_box(s_canvas, 740 + i * 6, 246, 4, 2, PC_UNLIT, 0);
        s_net_up_bars[i] = std_box(s_canvas, 740 + i * 6, 286, 4, 2, PC_UNLIT, 0);
    }

    return scr;
}

static void update_net_bars(lv_obj_t** bars, const float* hist, uint8_t n,
                            lv_coord_t bottom_y, float min_scale, uint32_t col, bool online) {
    float peak = min_scale;
    if (online) {
        for (int i = 0; i < (int)n && i < PC_NET_BARS; i++) {
            if (isfinite(hist[i]) && hist[i] > peak) peak = hist[i];
        }
    }
    const int offset = (int)PC_NET_BARS - (int)n;
    for (int slot = 0; slot < PC_NET_BARS; slot++) {
        int h = 2;
        uint32_t c = PC_UNLIT;
        if (online && slot >= offset) {
            float v = hist[slot - offset];
            if (isfinite(v) && v >= 0.0f) {
                h = 2 + (int)lroundf((v / peak) * 26.0f);
                if (h < 2) h = 2;
                if (h > 28) h = 28;
                c = col;
            }
        }
        lv_obj_set_pos(bars[slot], 740 + slot * 6, bottom_y - h);
        lv_obj_set_size(bars[slot], 4, h);
        ui_set_bg_color_safe(bars[slot], c);
    }
}

void screen_pc_monitor_update(const PcTelemetryState& st, const char* cfg_pc_name,
                              bool fmt_12h, unsigned long now_ms) {
    if (!s_canvas) return;

    // Update header clock independently when minute or 12h/24h changes
    const time_t now_t = time(NULL);
    int cur_min = -1;
    if (now_t >= 1700000000) {
        struct tm tm_now;
        localtime_r(&now_t, &tm_now);
        cur_min = tm_now.tm_hour * 60 + tm_now.tm_min;
        if (cur_min != s_last_min || fmt_12h != s_last_12h) {
            s_last_min = cur_min;
            s_last_12h = fmt_12h;
            char cbuf[12];
            if (fmt_12h) {
                int h12 = tm_now.tm_hour % 12;
                if (h12 == 0) h12 = 12;
                snprintf(cbuf, sizeof(cbuf), "%d:%02d", h12, tm_now.tm_min);
            } else {
                snprintf(cbuf, sizeof(cbuf), "%02d:%02d", tm_now.tm_hour, tm_now.tm_min);
            }
            bl_set(s_clk_bl, cbuf, PC_TEXT);
        }
    } else if (s_last_min != -2) {
        s_last_min = -2;
        bl_set(s_clk_bl, "--:--", PC_MUTE);
    }

    const bool online = st.has_data && ((now_ms - st.last_rx_ms) < PC_OFFLINE_MS);
    const char* eff_cfg = (cfg_pc_name && cfg_pc_name[0]) ? cfg_pc_name : "";
    const bool cfg_changed = (strcmp(eff_cfg, s_last_cfg_name) != 0);

    if (st.seq == s_last_seq && (int)online == s_last_online && !cfg_changed) return;
    s_last_seq    = st.seq;
    s_last_online = (int)online;
    strncpy(s_last_cfg_name, eff_cfg, sizeof(s_last_cfg_name) - 1);
    s_last_cfg_name[sizeof(s_last_cfg_name) - 1] = '\0';

    // Rig name: user-configured name takes precedence, then agent-reported hostname, then "WORKSTATION"
    const char* rig = eff_cfg[0] ? eff_cfg
                    : (st.cur.pc_name[0] ? st.cur.pc_name : "WORKSTATION");
    bl_set(s_hdr_rig, rig, PC_MUTE);

    // CPU & GPU hero units
    const bool cpu_hot = update_hero_unit(s_cpu, st.cur.cpu_name, st.cur.cpu_load, st.cur.cpu_temp,
                                          st.cpu_hist, st.cpu_hist_n, online);
    const bool gpu_hot = update_hero_unit(s_gpu, st.cur.gpu_name, st.cur.gpu_load, st.cur.gpu_temp,
                                          st.gpu_hist, st.gpu_hist_n, online);

    // CPU GHz
    if (online && isfinite(st.cur.cpu_ghz) && st.cur.cpu_ghz >= 0.0f) {
        char gbuf[12];
        snprintf(gbuf, sizeof(gbuf), "%.2f", st.cur.cpu_ghz);
        bl_set(s_cpu.sub_val_bl, gbuf, PC_TEXT);
    } else {
        bl_set(s_cpu.sub_val_bl, "--", PC_MUTE);
    }

    // GPU VRAM
    if (online && isfinite(st.cur.vram_used_gb) && st.cur.vram_used_gb >= 0.0f) {
        char vbuf[12];
        snprintf(vbuf, sizeof(vbuf), "%.1f", st.cur.vram_used_gb);
        bl_set(s_gpu.sub_val_bl, vbuf, PC_TEXT);
    } else {
        bl_set(s_gpu.sub_val_bl, "--", PC_MUTE);
    }
    if (online && isfinite(st.cur.vram_total_gb) && st.cur.vram_total_gb > 0.0f) {
        char vtbuf[12];
        snprintf(vtbuf, sizeof(vtbuf), "/%d", (int)lroundf(st.cur.vram_total_gb));
        bl_set(s_gpu.sub_tot_bl, vtbuf, PC_MUTE);
    } else {
        bl_set(s_gpu.sub_tot_bl, "", PC_MUTE);
    }

    // Header dot & PING / PC OFFLINE pill
    if (!online) {
        ui_set_bg_color_safe(s_hdr_dot, PC_HOT);
        ui_set_bg_color_safe(s_ping_box, PC_OFF_BG);
        lv_obj_set_style_border_color(s_ping_box, lv_color_hex(PC_HOT), 0);
        bl_set(s_ping_bl, "PC OFFLINE", PC_HOT);
    } else {
        ui_set_bg_color_safe(s_hdr_dot, (cpu_hot || gpu_hot) ? PC_HOT : PC_COOL);
        ui_set_bg_color_safe(s_ping_box, PC_CARD);
        lv_obj_set_style_border_color(s_ping_box, lv_color_hex(PC_UNLIT), 0);
        if (isfinite(st.cur.ping_ms) && st.cur.ping_ms >= 0.0f) {
            char pbuf[20];
            snprintf(pbuf, sizeof(pbuf), "PING %d ms", (int)lroundf(st.cur.ping_ms));
            bl_set(s_ping_bl, pbuf, PC_MUTE);
        } else {
            bl_set(s_ping_bl, "PING --", PC_MUTE);
        }
    }

    // RAM card
    float rpct = st.cur.ram_pct;
    if (!isfinite(rpct) && isfinite(st.cur.ram_used_gb) && isfinite(st.cur.ram_total_gb) && st.cur.ram_total_gb > 0.0f) {
        rpct = (st.cur.ram_used_gb / st.cur.ram_total_gb) * 100.0f;
    }
    int ram_lit = 0;
    if (online && isfinite(rpct)) {
        if (rpct < 0.0f) rpct = 0.0f;
        if (rpct > 100.0f) rpct = 100.0f;
        char rpbuf[10];
        snprintf(rpbuf, sizeof(rpbuf), "%d%%", (int)lroundf(rpct));
        bl_set(s_ram_pct_bl, rpbuf, PC_TEXT);
        ram_lit = (int)lroundf(rpct / 100.0f * 16.0f);
        if (ram_lit < 0) ram_lit = 0;
        if (ram_lit > 16) ram_lit = 16;
    } else {
        bl_set(s_ram_pct_bl, "--", PC_MUTE);
        ram_lit = 0;
    }

    if (online && isfinite(st.cur.ram_used_gb) && st.cur.ram_used_gb >= 0.0f) {
        char rubuf[12];
        snprintf(rubuf, sizeof(rubuf), "%.1f", st.cur.ram_used_gb);
        bl_set(s_ram_used_bl, rubuf, PC_TEXT);
    } else {
        bl_set(s_ram_used_bl, "--", PC_MUTE);
    }
    if (online && isfinite(st.cur.ram_total_gb) && st.cur.ram_total_gb > 0.0f) {
        char rtbuf[16];
        snprintf(rtbuf, sizeof(rtbuf), "/ %d GB", (int)lroundf(st.cur.ram_total_gb));
        bl_set(s_ram_tot_bl, rtbuf, PC_MUTE);
    } else {
        bl_set(s_ram_tot_bl, "/ -- GB", PC_MUTE);
    }

    if (ram_lit != s_ram_lit) {
        s_ram_lit = ram_lit;
        for (int i = 0; i < 16; i++) {
            ui_set_bg_color_safe(s_ram_segs[i], (i < ram_lit) ? PC_RAM : PC_UNLIT);
        }
    }

    // NET card
    if (online && isfinite(st.cur.net_down_mbs) && st.cur.net_down_mbs >= 0.0f) {
        char dnbuf[12];
        snprintf(dnbuf, sizeof(dnbuf), "%.1f", st.cur.net_down_mbs);
        bl_set(s_net_dn_bl, dnbuf, PC_TEXT);
    } else {
        bl_set(s_net_dn_bl, "--", PC_MUTE);
    }
    if (online && isfinite(st.cur.net_up_mbs) && st.cur.net_up_mbs >= 0.0f) {
        char upbuf[12];
        snprintf(upbuf, sizeof(upbuf), "%.1f", st.cur.net_up_mbs);
        bl_set(s_net_up_bl, upbuf, PC_TEXT);
    } else {
        bl_set(s_net_up_bl, "--", PC_MUTE);
    }

    update_net_bars(s_net_dn_bars, st.net_dn_hist, st.net_hist_n, 248, 100.0f, PC_NET_DN, online);
    update_net_bars(s_net_up_bars, st.net_up_hist, st.net_hist_n, 288,  30.0f, PC_NET_UP, online);
}
