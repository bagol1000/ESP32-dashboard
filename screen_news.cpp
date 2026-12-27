#include <Arduino.h>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <time.h>
#include "screen_news.h"
#include "ui_common.h"

// Market News wire inside 820 x CONTENT_H (274):
// Displays min(count, max_show) (3 or 4) elevated headline cards (COL_SURFACE, radius 6)
// with a 4 px left accent bar (COL_EMA on first/breaking item, COL_BORDER on others),
// top meta line (SOURCE pill + CATEGORY tag + right-aligned relative age), and headline.
#define NEWS_MAX_ROWS 4

static const lv_coord_t CARD_X = 16;
static const lv_coord_t CARD_W = SCREEN_WIDTH - 2 * CARD_X;   // 788 (x = 16..804)

struct NewsRow {
    lv_obj_t* box;
    lv_obj_t* accent;
    UiPill    src;
    lv_obj_t* cat;
    lv_obj_t* age;
    lv_obj_t* headline;
};

static NewsRow   s_rows[NEWS_MAX_ROWS];
static int       s_layout_slots = 0;

// Empty / loading / failed centered card
static lv_obj_t* s_empty_wrap   = NULL;
static lv_obj_t* s_empty_accent = NULL;
static UiPill    s_empty_pill   = {NULL, NULL};
static lv_obj_t* s_empty_title  = NULL;
static lv_obj_t* s_empty_sub    = NULL;
static lv_obj_t* s_empty_foot   = NULL;

static void set_hidden(lv_obj_t* o, bool hidden) {
    if (!o) return;
    if (hidden) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    else        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void str_upper_copy(char* dst, size_t sz, const char* src, const char* fallback) {
    if (!sz) return;
    const char* s = (src && src[0]) ? src : fallback;
    size_t i = 0;
    for (; s[i] && i + 1 < sz; i++) {
        dst[i] = (char)toupper((unsigned char)s[i]);
    }
    dst[i] = '\0';
}

static uint32_t category_color(const char* cat) {
    if (!cat || !cat[0]) return COL_LABEL;
    if (strcasecmp(cat, "crypto") == 0) return COL_EMA20;
    if (strcasecmp(cat, "forex")  == 0) return COL_YELLOW;
    if (strcasecmp(cat, "merger") == 0) return COL_ORANGE;
    return COL_LABEL;
}

static void fmt_rel_age(char* buf, size_t sz, uint32_t ts, time_t now) {
    if (ts == 0 || now < 1700000000) {
        buf[0] = '\0';
        return;
    }
    long diff = (long)now - (long)ts;
    if (diff < 0) diff = 0;
    if (diff < 60) {
        snprintf(buf, sz, "JUST NOW");
    } else if (diff < 3600) {
        snprintf(buf, sz, "%ldM AGO", diff / 60);
    } else if (diff < 86400) {
        snprintf(buf, sz, "%ldH AGO", diff / 3600);
    } else {
        long days = diff / 86400;
        if (days > 99) days = 99;
        snprintf(buf, sz, "%ldD AGO", days);
    }
}

static void apply_row_layout(int slots) {
    if (slots != 3) slots = 4;
    if (s_layout_slots == slots) return;
    s_layout_slots = slots;

    const bool compact = (slots == 4);
    const lv_coord_t pad_y = compact ? 6 : 8;
    const lv_coord_t gap_y = compact ? 6 : 8;
    const lv_coord_t row_h = (CONTENT_H - 2 * pad_y - (slots - 1) * gap_y) / slots; // 61 (4 rows) or 80 (3 rows)

    for (int i = 0; i < NEWS_MAX_ROWS; i++) {
        NewsRow& r = s_rows[i];
        if (!r.box) continue;

        const lv_coord_t y = pad_y + i * (row_h + gap_y);
        lv_obj_set_pos(r.box, CARD_X, y);
        lv_obj_set_size(r.box, CARD_W, row_h);
        lv_obj_set_size(r.accent, 4, row_h);

        lv_obj_set_style_pad_ver(r.src.box, compact ? 1 : 2, 0);
        lv_obj_set_pos(r.src.box, 16, compact ? 6 : 8);
        lv_obj_align(r.age, LV_ALIGN_TOP_RIGHT, -14, compact ? 8 : 11);

        lv_obj_set_style_text_font(r.headline, compact ? &font_med_16 : &font_med_18, 0);
        lv_obj_set_style_text_line_space(r.headline, compact ? 0 : 2, 0);
        lv_obj_set_pos(r.headline, 16, compact ? 32 : 34);
        lv_obj_set_size(r.headline, CARD_W - 30, compact ? 24 : 42);
    }
}

static void create_empty_view(lv_obj_t* cont) {
    s_empty_wrap = ui_panel(cont, 0, 0, SCREEN_WIDTH, CONTENT_H);

    const lv_coord_t cw = 548;
    const lv_coord_t ch = 184;
    const lv_coord_t cx = (SCREEN_WIDTH - cw) / 2;
    const lv_coord_t cy = (CONTENT_H - ch) / 2;

    lv_obj_t* card = ui_panel(s_empty_wrap, cx, cy, cw, ch);
    lv_obj_set_style_bg_color(card, lv_color_hex(COL_SURFACE), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(COL_BORDER), 0);
    lv_obj_set_style_border_width(card, 2, 0);
    lv_obj_set_style_radius(card, 12, 0);
    lv_obj_set_style_clip_corner(card, true, 0);

    s_empty_accent = ui_panel(card, 0, 0, cw, 4);
    lv_obj_set_style_bg_color(s_empty_accent, lv_color_hex(COL_EMA), 0);
    lv_obj_set_style_bg_opa(s_empty_accent, LV_OPA_COVER, 0);

    lv_obj_t* top_row = ui_panel(card, 16, 18, cw - 32, 28);
    lv_obj_set_flex_flow(top_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    s_empty_pill = ui_pill_create(top_row, "MARKET NEWS \xC2\xB7 SYNCING", COL_YELLOW, COL_WARN_BG, FONT_LABEL, 10, 3);

    s_empty_title = ui_label(card, "LOADING HEADLINES", COL_WHITE, &font_med_26);
    lv_obj_set_width(s_empty_title, cw - 32);
    lv_obj_set_style_text_align(s_empty_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_letter_space(s_empty_title, 1, 0);
    lv_obj_set_pos(s_empty_title, 16, 56);

    s_empty_sub = ui_label(card, "Fetching Finnhub market news wire", COL_VALUE, &font_med_16);
    lv_obj_set_width(s_empty_sub, cw - 36);
    lv_obj_set_style_text_align(s_empty_sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_empty_sub, 18, 96);

    ui_hline(card, 36, 128, cw - 72, COL_DIV);

    s_empty_foot = ui_caps_label(card, "GENERAL, CRYPTO, FOREX & MERGER WIRE", COL_LABEL);
    lv_obj_set_width(s_empty_foot, cw - 32);
    lv_obj_set_style_text_align(s_empty_foot, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_empty_foot, 16, 144);
}

lv_obj_t* screen_news_create() {
    lv_obj_t* scr;
    lv_obj_t* cont = ui_screen_create(&scr);
    memset(s_rows, 0, sizeof(s_rows));
    s_layout_slots = 0;

    for (int i = 0; i < NEWS_MAX_ROWS; i++) {
        NewsRow& r = s_rows[i];

        r.box = ui_panel(cont, CARD_X, 6, CARD_W, 61);
        lv_obj_set_style_bg_color(r.box, lv_color_hex(COL_SURFACE), 0);
        lv_obj_set_style_bg_opa(r.box, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(r.box, 6, 0);
        lv_obj_set_style_clip_corner(r.box, true, 0);

        r.accent = ui_panel(r.box, 0, 0, 4, 61);
        lv_obj_set_style_bg_color(r.accent, lv_color_hex(i == 0 ? COL_EMA : COL_BORDER), 0);
        lv_obj_set_style_bg_opa(r.accent, LV_OPA_COVER, 0);

        r.src = ui_pill_create(r.box, "WIRE", i == 0 ? COL_EMA : COL_SYMBOL,
                               i == 0 ? COL_WARN_BG : COL_SURFACE_HI, FONT_LABEL, 7, 1);
        lv_obj_set_pos(r.src.box, 16, 6);

        r.cat = ui_caps_label(r.box, "", COL_LABEL);
        lv_obj_align_to(r.cat, r.src.box, LV_ALIGN_OUT_RIGHT_MID, 10, 0);

        r.age = ui_caps_label(r.box, "", COL_DIM);
        lv_obj_align(r.age, LV_ALIGN_TOP_RIGHT, -14, 8);

        r.headline = ui_label(r.box, "", i == 0 ? COL_WHITE : COL_TEXT, &font_med_16);
        lv_label_set_long_mode(r.headline, LV_LABEL_LONG_DOT);
        lv_obj_set_pos(r.headline, 16, 32);
        lv_obj_set_size(r.headline, CARD_W - 30, 24);
    }

    create_empty_view(cont);

    const int def_show = (g_ui_cfg.news_count == 3) ? 3 : 4;
    apply_row_layout(def_show);
    screen_news_update(NULL, 0, def_show, NEWS_ST_LOADING);
    if (DBG) Serial.println("[ScrNews] Created");
    return scr;
}

static void update_empty_card(NewsLoadState state) {
    const char* pill_txt  = "MARKET NEWS \xC2\xB7 NO ITEMS";
    const char* title_txt = "NO NEWS HEADLINES";
    const char* sub_txt   = "No stories match your selected categories";
    const char* foot_txt  = "ADJUST NEWS CATEGORIES IN THE FINBOARD APP";
    uint32_t    acc_col   = COL_LABEL;
    uint32_t    pill_bg   = COL_SURFACE_HI;

    if (state == NEWS_ST_LOADING) {
        pill_txt  = "MARKET NEWS \xC2\xB7 SYNCING";
        title_txt = "LOADING HEADLINES";
        sub_txt   = "Fetching Finnhub market news wire";
        foot_txt  = "GENERAL, CRYPTO, FOREX & MERGER WIRE";
        acc_col   = COL_YELLOW;
        pill_bg   = COL_WARN_BG;
    } else if (state == NEWS_ST_FAILED) {
        pill_txt  = "MARKET NEWS \xC2\xB7 FEED OFFLINE";
        title_txt = "NEWS UNAVAILABLE";
        sub_txt   = "Finnhub news feed temporarily unreachable";
        foot_txt  = "AUTO RETRY IN 3 MIN \xC2\xB7 CHECK NETWORK / API KEY";
        acc_col   = COL_DOWN;
        pill_bg   = COL_DOWN_BG;
    }

    ui_set_bg_color_safe(s_empty_accent, acc_col);
    ui_pill_set(s_empty_pill, pill_txt, acc_col, pill_bg);
    ui_label_set_text_safe(s_empty_title, title_txt);
    ui_label_set_text_safe(s_empty_sub, sub_txt);
    ui_label_set_text_safe(s_empty_foot, foot_txt);
}

void screen_news_update(const NewsItem* items, int count, int max_show, NewsLoadState state) {
    if (!s_empty_wrap) return;

    int cap = max_show;
    if (cap <= 0) cap = 4;
    if (cap > NEWS_MAX_ROWS) cap = NEWS_MAX_ROWS;

    const int n = (state == NEWS_ST_OK && items && count > 0)
        ? ((count < cap) ? count : cap)
        : 0;
    const bool is_empty = (n == 0);

    set_hidden(s_empty_wrap, !is_empty);

    if (is_empty) {
        update_empty_card(state);
        if (state == NEWS_ST_LOADING) ui_set_screen_badge(SCR_NEWS, "SYNCING", COL_YELLOW);
        else if (state == NEWS_ST_FAILED) ui_set_screen_badge(SCR_NEWS, "OFFLINE", COL_DOWN);
        else ui_set_screen_badge(SCR_NEWS, "", COL_LABEL);

        for (int i = 0; i < NEWS_MAX_ROWS; i++) set_hidden(s_rows[i].box, true);
        return;
    }

    // Use spacious 3-row layout when showing <= 3 items, compact 4-row layout for 4 items
    apply_row_layout((cap <= 3) ? 3 : 4);
    ui_set_screen_badge(SCR_NEWS, "MARKET WIRE", COL_EMA);

    const time_t now = time(NULL);
    const bool compact = (s_layout_slots == 4);

    for (int i = 0; i < NEWS_MAX_ROWS; i++) {
        NewsRow& r = s_rows[i];
        const bool used = (i < n);
        set_hidden(r.box, !used);
        if (!used) continue;

        const NewsItem& it = items[i];
        const bool first = (i == 0);

        ui_set_bg_color_safe(r.accent, first ? COL_EMA : COL_BORDER);

        char sbuf[24], cbuf[16], abuf[16];
        str_upper_copy(sbuf, sizeof(sbuf), it.source, "WIRE");
        ui_pill_set(r.src, sbuf, first ? COL_EMA : COL_SYMBOL, first ? COL_WARN_BG : COL_SURFACE_HI);
        lv_obj_update_layout(r.src.box);

        str_upper_copy(cbuf, sizeof(cbuf), it.category, "");
        ui_label_set_text_safe(r.cat, cbuf);
        ui_set_color_safe(r.cat, category_color(it.category));
        lv_obj_align_to(r.cat, r.src.box, LV_ALIGN_OUT_RIGHT_MID, 10, 0);

        fmt_rel_age(abuf, sizeof(abuf), it.timestamp, now);
        ui_label_set_text_safe(r.age, abuf);
        lv_obj_align(r.age, LV_ALIGN_TOP_RIGHT, -14, compact ? 8 : 11);

        ui_label_set_text_safe(r.headline, it.headline[0] ? it.headline : "--");
        ui_set_color_safe(r.headline, first ? COL_WHITE : COL_TEXT);
    }
}
