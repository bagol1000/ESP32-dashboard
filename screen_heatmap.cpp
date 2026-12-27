#include <Arduino.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "screen_heatmap.h"
#include "ui_common.h"
#include "ui_std.h"

// Redesigned Standard NASDAQ Heatmap (finboard-handoff/prototyp/Lcd.dc.html):
// Full-bleed 820 x 306 safe canvas drawn inside a SINGLE LV_EVENT_DRAW_MAIN callback (zero child tile widgets).
// Exact 8x4 ranked layout (28 tiles: 2 wide top-left gainers + 24 normal + 2 wide bottom-right losers).
// OKLab tile fill colors & contrasting inks are precomputed once in screen_heatmap_update().

static const int        MAX_TILES = 28;
static const lv_coord_t MARGIN    = 2;    // outer margin -> x = 2..818, y = 2..304
static const lv_coord_t GAP       = 3;    // 3 px opaque gutter between tiles

struct HeatTile {
    char     symbol[12];
    char     pct_str[12];
    float    change_pct;
    uint32_t bg;
    uint32_t ink;
};

struct RankedSlot {
    uint8_t row;
    uint8_t col;
    uint8_t span;
};

// Exact 8x4 ranked layout matching Lcd.dc.html:
// Row 0: [0: 0..1][1: 2..3][2][3][4][5]
// Row 1: [6][7][8][9][10][11][12][13]
// Row 2: [14][15][16][17][18][19][20][21]
// Row 3: [22][23][24][25][26: 4..5][27: 6..7]
static const RankedSlot RANKED_SLOTS[MAX_TILES] = {
    {0, 0, 2}, {0, 2, 2}, {0, 4, 1}, {0, 5, 1}, {0, 6, 1}, {0, 7, 1},
    {1, 0, 1}, {1, 1, 1}, {1, 2, 1}, {1, 3, 1}, {1, 4, 1}, {1, 5, 1}, {1, 6, 1}, {1, 7, 1},
    {2, 0, 1}, {2, 1, 1}, {2, 2, 1}, {2, 3, 1}, {2, 4, 1}, {2, 5, 1}, {2, 6, 1}, {2, 7, 1},
    {3, 0, 1}, {3, 1, 1}, {3, 2, 1}, {3, 3, 1}, {3, 4, 2}, {3, 6, 2}
};

static HeatTile  s_tiles[MAX_TILES];
static int       s_count = 0;
static AssetData s_pool[ALL_STOCK_MAX];
static lv_obj_t* s_canvas_obj = NULL;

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

static void draw_tile(lv_draw_ctx_t* ctx, lv_draw_rect_dsc_t& rd, const HeatTile& tile,
                      lv_coord_t tx, lv_coord_t ty, lv_coord_t tw, lv_coord_t th, bool wide) {
    rd.bg_color = lv_color_hex(tile.bg);
    lv_area_t box = {tx, ty, (lv_coord_t)(tx + tw - 1), (lv_coord_t)(ty + th - 1)};
    lv_draw_rect(ctx, &rd, &box);

    // Vertically center the visual cap-height bounds of ticker + % (accounting for Polish diacritic headroom).
    const lv_font_t* f_sym = wide ? STD_FONT_36B : STD_FONT_24;
    const lv_font_t* f_pct = wide ? STD_FONT_28  : STD_FONT_20N;

    const lv_coord_t sym_vis_top = wide ? 10 : 5;
    const lv_coord_t sym_vis_h   = wide ? 26 : 18;
    const lv_coord_t pct_vis_top = wide ?  8 : 2;
    const lv_coord_t pct_vis_h   = wide ? 20 : 15;
    const lv_coord_t vgap        = 5;

    const lv_coord_t total_vis_h = sym_vis_h + vgap + pct_vis_h;
    const lv_coord_t vis_y0      = ty + (th - total_vis_h) / 2;
    const lv_coord_t y_sym       = vis_y0 - sym_vis_top;
    const lv_coord_t y_pct       = vis_y0 + sym_vis_h + vgap - pct_vis_top;

    draw_text_centered(ctx, tile.symbol,  tx + 2, y_sym, tx + tw - 3, f_sym, tile.ink);
    draw_text_centered(ctx, tile.pct_str, tx + 2, y_pct, tx + tw - 3, f_pct, tile.ink);
}

static void compute_tracks(lv_coord_t origin, lv_coord_t total_span, int count, lv_coord_t gap,
                           lv_coord_t* pos_out, lv_coord_t* size_out) {
    const lv_coord_t usable = total_span - (count - 1) * gap;
    const lv_coord_t base   = usable / count;
    const lv_coord_t rem    = usable % count;
    lv_coord_t cur = origin;
    for (int i = 0; i < count; i++) {
        const lv_coord_t sz = base + (i < rem ? 1 : 0);
        pos_out[i]  = cur;
        size_out[i] = sz;
        cur += sz + gap;
    }
}

static void on_heatmap_draw(lv_event_t* e) {
    lv_obj_t* obj = lv_event_get_target(e);
    lv_draw_ctx_t* ctx = lv_event_get_draw_ctx(e);
    if (!ctx) return;

    lv_area_t c;
    lv_obj_get_coords(obj, &c);
    const lv_coord_t x0 = c.x1;
    const lv_coord_t y0 = c.y1;
    const lv_coord_t W  = lv_area_get_width(&c);
    const lv_coord_t H  = lv_area_get_height(&c);

    if (s_count <= 0) {
        const lv_coord_t ty = y0 + (H - STD_FONT_32->line_height) / 2;
        draw_text_centered(ctx, "\xC5\x81" "adowanie heatmapy NASDAQ...",
                           x0, ty, x0 + W - 1, STD_FONT_32, COL_MUTE);
        return;
    }

    const lv_coord_t gx0 = x0 + MARGIN;
    const lv_coord_t gy0 = y0 + MARGIN;
    const lv_coord_t gw  = W - 2 * MARGIN;   // 816 -> 2..818
    const lv_coord_t gh  = H - 2 * MARGIN;   // 302 -> 2..304

    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    rd.bg_opa       = LV_OPA_COVER;
    rd.border_width = 0;
    rd.radius       = 0;

    if (s_count >= MAX_TILES) {
        lv_coord_t col_x[8], col_w[8];
        lv_coord_t row_y[4], row_h[4];
        compute_tracks(gx0, gw, 8, GAP, col_x, col_w);
        compute_tracks(gy0, gh, 4, GAP, row_y, row_h);

        for (int i = 0; i < MAX_TILES; i++) {
            const RankedSlot& sl = RANKED_SLOTS[i];
            const lv_coord_t tx = col_x[sl.col];
            const lv_coord_t tw = (sl.span == 2)
                ? (lv_coord_t)((col_x[sl.col + 1] + col_w[sl.col + 1]) - tx)
                : col_w[sl.col];
            const lv_coord_t ty = row_y[sl.row];
            const lv_coord_t th = row_h[sl.row];
            draw_tile(ctx, rd, s_tiles[i], tx, ty, tw, th, sl.span == 2);
        }
        return;
    }

    // Partial boot load (0 < s_count < 28): clean uniform grid
    int cols, rows;
    if (s_count <= 6)       { cols = 3; rows = 2; }
    else if (s_count <= 12) { cols = 4; rows = 3; }
    else if (s_count <= 20) { cols = 5; rows = 4; }
    else                    { cols = 7; rows = 4; }

    lv_coord_t col_x[7], col_w[7];
    lv_coord_t row_y[4], row_h[4];
    compute_tracks(gx0, gw, cols, GAP, col_x, col_w);
    compute_tracks(gy0, gh, rows, GAP, row_y, row_h);

    const bool use_wide_font = (cols <= 4);
    for (int i = 0; i < s_count; i++) {
        const int col = i % cols;
        const int row = i / cols;
        if (row >= rows) break;
        draw_tile(ctx, rd, s_tiles[i], col_x[col], row_y[row], col_w[col], row_h[row], use_wide_font);
    }
}

lv_obj_t* screen_heatmap_create() {
    lv_obj_t* scr = NULL;
    lv_obj_t* safe = std_screen_create(&scr, COL_BG);
    std_screen_mark_fullbleed(SCR_HEATMAP, true);

    s_canvas_obj = lv_obj_create(safe);
    lv_obj_remove_style_all(s_canvas_obj);
    lv_obj_clear_flag(s_canvas_obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(s_canvas_obj, 0, 0);
    lv_obj_set_size(s_canvas_obj, STD_SCREEN_W, STD_CONTENT_H);
    lv_obj_add_event_cb(s_canvas_obj, on_heatmap_draw, LV_EVENT_DRAW_MAIN, NULL);

    if (DBG) Serial.println("[ScrHeatmap] Created (Standard Lcd.dc.html 8x4)");
    return scr;
}

void screen_heatmap_set_index(const AssetData& idx) {
    // Standard Lcd.dc.html Heatmap is full-bleed 8x4 tiles without a header index badge.
    (void)idx;
}

void screen_heatmap_update(const AssetData* data, int count) {
    if (!data || count <= 0) return;

    int n = 0;
    for (int i = 0; i < count && n < ALL_STOCK_MAX; i++) {
        if (!data[i].valid || !isfinite(data[i].change_pct)) continue;
        s_pool[n++] = data[i];
    }

    if (n == 0) {
        s_count = 0;
        if (s_canvas_obj) lv_obj_invalidate(s_canvas_obj);
        return;
    }

    const int vis = (n < MAX_TILES) ? n : MAX_TILES;

    // 1. Select up to 28 stocks with largest |change_pct|
    for (int i = 0; i < vis; i++) {
        int best = i;
        for (int j = i + 1; j < n; j++) {
            if (fabsf(s_pool[j].change_pct) > fabsf(s_pool[best].change_pct)) best = j;
        }
        if (best != i) {
            AssetData tmp = s_pool[i];
            s_pool[i] = s_pool[best];
            s_pool[best] = tmp;
        }
    }

    // 2. Sort selected stocks descending by signed change_pct (green -> red)
    for (int i = 0; i < vis - 1; i++) {
        int best = i;
        for (int j = i + 1; j < vis; j++) {
            if (s_pool[j].change_pct > s_pool[best].change_pct) best = j;
        }
        if (best != i) {
            AssetData tmp = s_pool[i];
            s_pool[i] = s_pool[best];
            s_pool[best] = tmp;
        }
    }

    // 3. Precompute OKLab fill, contrasting ink, and Polish 1-decimal % once per update
    for (int i = 0; i < vis; i++) {
        HeatTile& tile = s_tiles[i];
        strncpy(tile.symbol, s_pool[i].symbol, sizeof(tile.symbol) - 1);
        tile.symbol[sizeof(tile.symbol) - 1] = '\0';

        const float pct = s_pool[i].change_pct;
        tile.change_pct = pct;

        const float t = fminf(0.66f, 0.12f + fabsf(pct) / 3.0f * 0.54f);
        tile.bg  = std_oklab_mix(COL_HEAT_BASE, (pct >= 0.0f) ? COL_UP_RAW : COL_DOWN_RAW, t);
        tile.ink = std_ink_for_bg(tile.bg);
        std_fmt_pct(tile.pct_str, sizeof(tile.pct_str), pct, 1);
    }

    s_count = vis;
    if (s_canvas_obj) lv_obj_invalidate(s_canvas_obj);
}
