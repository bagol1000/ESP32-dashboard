#include <Arduino.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "screen_heatmap.h"
#include "ui_common.h"
#include "app_config.h"

// NASDAQ Heatmap on 820 x 274 (Finviz-style grid of opaque pre-mixed colour tiles).
// Drawn inside a single LV_EVENT_DRAW_MAIN callback (zero child objects, fast PSRAM-safe redraws,
// no alpha blending, >= 14 px SemiBold/Medium text, 2 px gaps for ST7701 stability).

static const lv_coord_t BAR_H   = 26;   // top summary bar height
static const lv_coord_t PAD_X   = 10;   // outer horizontal margin
static const lv_coord_t PAD_TOP = 4;    // gap between summary bar and grid
static const lv_coord_t PAD_BOT = 6;    // bottom margin inside CONTENT_H
static const lv_coord_t GAP_X   = 4;    // horizontal tile gutter
static const lv_coord_t GAP_Y   = 4;    // vertical tile gutter
static const int        COLS    = 7;    // 7 x 4 = 28 crisp ~111 x 56 px tiles
static const int        ROWS    = 4;
static const int        MAX_VIS = COLS * ROWS;

static AssetData s_items[ALL_STOCK_MAX];
static int       s_count = 0;

static lv_obj_t* s_canvas_obj = NULL;
static lv_obj_t* s_summary    = NULL;
static UiPill    s_idx_pill   = {NULL, NULL};
static lv_obj_t* s_legend     = NULL;

// Returns a pre-mixed opaque RGB hex fill and contrasting text hex for a given % change.
// Respects both active theme (neon / classic / colorblind) and appearance mode (dark / light).
static void heatmap_tile_colors(float pct, uint32_t& bg_hex, uint32_t& fg_hex, uint32_t& sub_hex) {
    const bool light = app_config_boot_light_mode();
    const float ap = fabsf(pct);

    if (ap < 0.15f) {
        bg_hex  = light ? 0xDCE3EC : 0x1E242D;
        fg_hex  = COL_TEXT;
        sub_hex = COL_LABEL;
        return;
    }

    const uint32_t target = (pct > 0.0f) ? COL_UP : COL_DOWN;
    const uint32_t base   = light ? 0xEDF1F7 : 0x12161D;

    // 4 stepped intensity levels (<=0.75%, <=1.75%, <=3.25%, >3.25%) for clean readability
    int mix;   // 0..256 towards target
    if (ap < 0.75f)      mix = light ? 64  : 68;
    else if (ap < 1.75f) mix = light ? 112 : 118;
    else if (ap < 3.25f) mix = light ? 168 : 172;
    else                 mix = light ? 216 : 224;

    const int br = (int)((base   >> 16) & 0xFF);
    const int bg = (int)((base   >>  8) & 0xFF);
    const int bb = (int)( base          & 0xFF);
    const int tr = (int)((target >> 16) & 0xFF);
    const int tg = (int)((target >>  8) & 0xFF);
    const int tb = (int)( target        & 0xFF);

    const uint32_t r = (uint32_t)(br + ((tr - br) * mix) / 256);
    const uint32_t g = (uint32_t)(bg + ((tg - bg) * mix) / 256);
    const uint32_t b = (uint32_t)(bb + ((tb - bb) * mix) / 256);
    bg_hex = (r << 16) | (g << 8) | b;

    // Perceived luminance (0..255) determines ink contrast
    const int lum = (int)((r * 299U + g * 587U + b * 114U) / 1000U);
    if (lum >= 145) {
        fg_hex  = 0x0B0F17;
        sub_hex = 0x1F2937;
    } else {
        fg_hex  = 0xFFFFFF;
        sub_hex = 0xE2E8F0;
    }
}

static void draw_text_centered(lv_draw_ctx_t* ctx, const char* txt, lv_coord_t x1, lv_coord_t y1,
                               lv_coord_t x2, const lv_font_t* font, uint32_t hex) {
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font  = font;
    d.color = lv_color_hex(hex);
    d.align = LV_TEXT_ALIGN_CENTER;
    d.flag  = LV_TEXT_FLAG_EXPAND;
    lv_area_t a = {x1, y1, x2, (lv_coord_t)(y1 + font->line_height)};
    lv_draw_label(ctx, &d, &a, txt, NULL);
}

static void heatmap_draw_cb(lv_event_t* e) {
    lv_obj_t* obj = lv_event_get_target(e);
    lv_draw_ctx_t* ctx = lv_event_get_draw_ctx(e);
    if (!ctx) return;

    lv_area_t c;
    lv_obj_get_coords(obj, &c);
    const lv_coord_t x0 = c.x1;
    const lv_coord_t y0 = c.y1;
    const lv_coord_t W  = lv_area_get_width(&c);
    const lv_coord_t H  = lv_area_get_height(&c);

    if (s_count == 0) {
        draw_text_centered(ctx, "WAITING FOR MARKET DATA", x0, y0 + H / 2 - 10, x0 + W - 1,
                           FONT_LABEL, COL_LABEL);
        return;
    }

    const int n = s_count < MAX_VIS ? s_count : MAX_VIS;

    // Adaptive rows/cols when fewer stocks have loaded so tiles stay clean and balanced
    int cols = COLS, rows = ROWS;
    if (n <= 6)       { cols = 3; rows = 2; }
    else if (n <= 12) { cols = 4; rows = 3; }
    else if (n <= 20) { cols = 5; rows = 4; }

    const lv_coord_t cell_w = (W - (cols - 1) * GAP_X) / cols;
    const lv_coord_t cell_h = (H - (rows - 1) * GAP_Y) / rows;
    const lv_coord_t rem_x  = W - (cell_w * cols + (cols - 1) * GAP_X);

    const lv_font_t* f_sym = (cols <= 4) ? &font_med_18 : FONT_LABEL;
    const lv_font_t* f_pct = (cols <= 5) ? &font_med_18 : &font_med_16;
    const lv_coord_t total_text_h = f_sym->line_height + 4 + f_pct->line_height;

    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    rd.bg_opa       = LV_OPA_COVER;
    rd.border_width = 0;
    rd.radius       = 4;

    char pbuf[16];
    for (int i = 0; i < n; i++) {
        const int col = i % cols;
        const int row = i / cols;
        if (row >= rows) break;

        const lv_coord_t tx = x0 + col * (cell_w + GAP_X) + (col < rem_x ? col : rem_x);
        const lv_coord_t tw = cell_w + (col < rem_x ? 1 : 0);
        const lv_coord_t ty = y0 + row * (cell_h + GAP_Y);
        const lv_coord_t th = (row == rows - 1) ? (y0 + H - ty) : cell_h;

        uint32_t bg_hex, fg_hex, sub_hex;
        heatmap_tile_colors(s_items[i].change_pct, bg_hex, fg_hex, sub_hex);

        rd.bg_color = lv_color_hex(bg_hex);
        lv_area_t box = {tx, ty, (lv_coord_t)(tx + tw - 1), (lv_coord_t)(ty + th - 1)};
        lv_draw_rect(ctx, &rd, &box);

        const lv_coord_t ty_text = ty + (th - total_text_h) / 2;
        draw_text_centered(ctx, s_items[i].symbol, tx + 2, ty_text, tx + tw - 3, f_sym, fg_hex);

        ui_fmt_change(pbuf, sizeof(pbuf), s_items[i].change_pct);
        draw_text_centered(ctx, pbuf, tx + 2, ty_text + f_sym->line_height + 4, tx + tw - 3, f_pct, sub_hex);
    }
}

lv_obj_t* screen_heatmap_create() {
    lv_obj_t* scr;
    lv_obj_t* cont = ui_screen_create(&scr);

    // Top summary bar (y = 0..25): breadth counts + NASDAQ-100 index move pill + scale note
    s_summary = ui_caps_label(cont, "LOADING NASDAQ POOL...", COL_LABEL);
    lv_obj_set_pos(s_summary, PAD_X, 5);

    s_idx_pill = ui_pill_create(cont, "NASDAQ --", COL_DIM, COL_SURFACE_HI, FONT_LABEL, 7, 1);
    lv_obj_align(s_idx_pill.box, LV_ALIGN_TOP_MID, 20, 3);

    s_legend = ui_caps_label(cont, "TOP 28 BY MOVE", COL_DIM);
    lv_obj_align(s_legend, LV_ALIGN_TOP_RIGHT, -PAD_X, 5);

    // Custom-drawn heatmap canvas container
    const lv_coord_t gy = BAR_H + PAD_TOP;
    const lv_coord_t gh = CONTENT_H - gy - PAD_BOT;
    s_canvas_obj = lv_obj_create(cont);
    lv_obj_remove_style_all(s_canvas_obj);
    lv_obj_clear_flag(s_canvas_obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(s_canvas_obj, PAD_X, gy);
    lv_obj_set_size(s_canvas_obj, CONTENT_W - 2 * PAD_X, gh);
    lv_obj_add_event_cb(s_canvas_obj, heatmap_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    if (DBG) Serial.println("[ScrHeatmap] Created");
    return scr;
}

void screen_heatmap_set_index(const AssetData& idx) {
    if (!s_idx_pill.box || !idx.valid || !isfinite(idx.change_pct)) return;
    char cbuf[12], buf[28];
    ui_fmt_change(cbuf, sizeof(cbuf), idx.change_pct);
    snprintf(buf, sizeof(buf), "NASDAQ %s", cbuf);
    const uint32_t fg = (idx.change_pct > 0.0f) ? COL_UP : (idx.change_pct < 0.0f) ? COL_DOWN : COL_LABEL;
    ui_pill_set(s_idx_pill, buf, fg, ui_change_bg_color(idx.change_pct));
    lv_obj_align(s_idx_pill.box, LV_ALIGN_TOP_MID, 20, 3);
}

void screen_heatmap_update(const AssetData* data, int count) {
    if (!s_canvas_obj || !data || count <= 0) return;

    int n = 0;
    int adv = 0, dec = 0, flat = 0;

    for (int i = 0; i < count && n < ALL_STOCK_MAX; i++) {
        if (!data[i].valid || !isfinite(data[i].change_pct)) continue;
        s_items[n++] = data[i];
        if (data[i].change_pct > 0.05f)       adv++;
        else if (data[i].change_pct < -0.05f) dec++;
        else                                  flat++;
    }
    s_count = n;

    // Sort by absolute move descending so the most active movers always fill the 28-tile grid,
    // then group gainers first (desc) and losers after (asc) for a classic heatmap gradient.
    for (int i = 0; i < n - 1; i++) {
        int best = i;
        for (int j = i + 1; j < n; j++) {
            if (fabsf(s_items[j].change_pct) > fabsf(s_items[best].change_pct)) best = j;
        }
        if (best != i) { AssetData t = s_items[i]; s_items[i] = s_items[best]; s_items[best] = t; }
    }

    const int vis = n < MAX_VIS ? n : MAX_VIS;
    for (int i = 0; i < vis - 1; i++) {
        int best = i;
        for (int j = i + 1; j < vis; j++) {
            if (s_items[j].change_pct > s_items[best].change_pct) best = j;
        }
        if (best != i) { AssetData t = s_items[i]; s_items[i] = s_items[best]; s_items[best] = t; }
    }

    char buf[48];
    snprintf(buf, sizeof(buf), "%d UP  \xC2\xB7  %d DOWN  \xC2\xB7  %d TOTAL", adv, dec, n);
    ui_label_set_text_safe(s_summary, buf);

    snprintf(buf, sizeof(buf), "TOP %d BY MOVE", vis);
    ui_label_set_text_safe(s_legend, buf);
    lv_obj_align(s_legend, LV_ALIGN_TOP_RIGHT, -PAD_X, 5);

    lv_obj_invalidate(s_canvas_obj);
}
