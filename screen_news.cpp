#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <time.h>
#include "screen_news.h"
#include "ui_common.h"
#include "ui_std.h"

// Redesigned Standard Market News (finboard-handoff/prototyp/Lcd.dc.html):
// Full-bleed 820 x 306 canvas (above the 5 px progress bar & 9 px pure-black ST7701 guard band).
// Up to 3 or 4 clean headline rows: left Polish age (COL_ACCENT) + right 2-line wrapped headline (COL_TEXT)
// separated by 2 px COL_LINE dividers (omitted on last visible row), plus Polish StdEmptyState.
static const int        MAX_ROWS   = 4;
static const lv_coord_t LIST_X     = 28;
static const lv_coord_t LIST_W     = STD_SCREEN_W - 2 * LIST_X;  // 764 (x = 28..792)
static const lv_coord_t LIST_Y     = 8;
static const lv_coord_t AVAIL_H    = 290;                        // y = 8..298 (<= 305)
static const lv_coord_t AGE_W      = 104;
static const lv_coord_t HEADLINE_X = 122;
static const lv_coord_t HEADLINE_W = LIST_W - HEADLINE_X;        // 642

struct NewsRow {
    StdRow    row;
    lv_obj_t* age;
    lv_obj_t* headline;
};

static NewsRow          s_rows[MAX_ROWS];
static StdEmptyState    s_empty      = {NULL, NULL, NULL};
static lv_coord_t       s_last_row_h = 0;
static const lv_font_t* s_last_font  = NULL;

static void set_hidden(lv_obj_t* o, bool hidden) {
    if (!o) return;
    if (hidden) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    else        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static lv_coord_t line_space_for(const lv_font_t* font) {
    // Tighter Inter Tight leading matching Lcd.dc.html line-height: 1.12 so 2 full lines fit cleanly
    return (font == STD_FONT_28) ? -5 : -3;
}

static void layout_rows(lv_coord_t row_h, const lv_font_t* font) {
    if (s_last_row_h == row_h && s_last_font == font) return;
    s_last_row_h = row_h;
    s_last_font  = font;

    const lv_coord_t lsp = line_space_for(font);

    for (int i = 0; i < MAX_ROWS; i++) {
        NewsRow& r = s_rows[i];
        if (!r.row.root) continue;

        const lv_coord_t y = LIST_Y + i * row_h;
        lv_obj_set_pos(r.row.root, LIST_X, y);
        lv_obj_set_size(r.row.root, LIST_W, row_h);

        if (r.row.div) {
            lv_obj_set_pos(r.row.div, 0, row_h - HAIRLINE_H);
            lv_obj_set_size(r.row.div, LIST_W, HAIRLINE_H);
        }

        lv_obj_set_style_text_font(r.age, font, 0);
        lv_obj_align(r.age, LV_ALIGN_LEFT_MID, 0, -1);

        lv_obj_set_style_text_font(r.headline, font, 0);
        lv_obj_set_style_text_line_space(r.headline, lsp, 0);
    }
}

static void fit_headline(lv_obj_t* lbl, const char* text, const lv_font_t* font, lv_coord_t max_h) {
    const lv_coord_t lsp = line_space_for(font);
    lv_point_t sz;
    lv_txt_get_size(&sz, text, font, 0, lsp, HEADLINE_W, LV_TEXT_FLAG_NONE);

    lv_coord_t h = sz.y;
    if (h < font->line_height) h = font->line_height;
    if (h < max_h) h += 1;       // avoid false ellipsis from 1 px rounding
    if (h > max_h) h = max_h;

    lv_obj_set_size(lbl, HEADLINE_W, h);
    lv_obj_align(lbl, LV_ALIGN_LEFT_MID, HEADLINE_X, -1);
}

lv_obj_t* screen_news_create() {
    lv_obj_t* scr = NULL;
    lv_obj_t* safe = std_screen_create(&scr, COL_BG);
    std_screen_mark_fullbleed(SCR_NEWS, true);

    memset(s_rows, 0, sizeof(s_rows));
    s_last_row_h = 0;
    s_last_font  = NULL;

    const lv_coord_t init_h = AVAIL_H / 3;   // 96 px

    for (int i = 0; i < MAX_ROWS; i++) {
        NewsRow& r = s_rows[i];
        r.row = std_row_create(safe, LIST_X, LIST_Y + i * init_h, LIST_W, init_h, true);

        r.age = std_label(r.row.root, "", COL_ACCENT, STD_FONT_32);
        lv_obj_set_width(r.age, AGE_W);
        lv_label_set_long_mode(r.age, LV_LABEL_LONG_CLIP);

        r.headline = std_label(r.row.root, "", COL_TEXT, STD_FONT_32);
        lv_label_set_long_mode(r.headline, LV_LABEL_LONG_DOT);
        lv_obj_set_size(r.headline, HEADLINE_W, init_h - 14);
    }

    layout_rows(init_h, STD_FONT_32);

    s_empty = std_empty_create(safe, STD_SCREEN_W, STD_CONTENT_H,
                               "\xC5\x81" "adowanie wiadomo\xC5\x9B" "ci...");

    const int def_show = (g_ui_cfg.news_count >= 1 && g_ui_cfg.news_count <= MAX_ROWS)
        ? (int)g_ui_cfg.news_count
        : 4;
    screen_news_update(NULL, 0, def_show, NEWS_ST_LOADING);
    if (DBG) Serial.println("[ScrNews] Created (Standard Lcd.dc.html)");
    return scr;
}

void screen_news_update(const NewsItem* items, int count, int max_show, NewsLoadState state) {
    if (!s_empty.root) return;

    int cap = max_show;
    if (cap < 1) cap = 1;
    if (cap > MAX_ROWS) cap = MAX_ROWS;

    const int vis = (state == NEWS_ST_OK && items && count > 0)
        ? ((count < cap) ? count : cap)
        : 0;

    if (vis == 0) {
        for (int i = 0; i < MAX_ROWS; i++) set_hidden(s_rows[i].row.root, true);
        set_hidden(s_empty.root, false);

        if (state == NEWS_ST_LOADING) {
            std_empty_set(s_empty, "\xC5\x81" "adowanie wiadomo\xC5\x9B" "ci...", NULL, COL_MUTE);
        } else if (state == NEWS_ST_FAILED) {
            std_empty_set(s_empty, "B\xC5\x82\xC4\x85" "d pobierania wiadomo\xC5\x9B" "ci", NULL, COL_DOWN);
        } else {
            std_empty_set(s_empty, "Brak wiadomo\xC5\x9B" "ci", NULL, COL_MUTE);
        }
        return;
    }

    set_hidden(s_empty.root, true);

    const lv_font_t* font = (cap <= 3) ? STD_FONT_32 : STD_FONT_28;
    const lv_coord_t row_h = (lv_coord_t)(AVAIL_H / vis);
    // For 3 rows (96 px, STD_FONT_32), row_h - 14 = 82 px fits 2 lines (75 px);
    // for 4 rows (72 px, STD_FONT_28, line_height 35), row_h - 6 = 66 px fits 2 lines (65 px) above the 2 px divider.
    const lv_coord_t max_h = (row_h >= 80) ? (row_h - 14) : (row_h - 6);

    layout_rows(row_h, font);

    const time_t now = time(NULL);

    for (int i = 0; i < MAX_ROWS; i++) {
        NewsRow& r = s_rows[i];
        const bool used = (i < vis);
        set_hidden(r.row.root, !used);
        if (!used) continue;

        if (r.row.div) set_hidden(r.row.div, (i == vis - 1));

        const NewsItem& it = items[i];

        char abuf[16];
        if (it.timestamp == 0 || now < 1700000000) {
            snprintf(abuf, sizeof(abuf), STD_EMDASH);
        } else {
            long diff = (long)now - (long)it.timestamp;
            if (diff < 0) diff = 0;
            if (diff > 99L * 86400L) diff = 99L * 86400L;
            std_fmt_age_pl(abuf, sizeof(abuf), (int)diff);
        }
        ui_label_set_text_safe(r.age, abuf);
        ui_set_color_safe(r.age, COL_ACCENT);

        const char* htxt = it.headline[0] ? it.headline : STD_EMDASH;
        fit_headline(r.headline, htxt, font, max_h);
        ui_label_set_text_safe(r.headline, htxt);
        ui_set_color_safe(r.headline, COL_TEXT);
    }
}
