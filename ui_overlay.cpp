#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <cstdlib>
#include <time.h>
#include "ui_overlay.h"
#include "ui_common.h"
#include "ui_std.h"

// Full-bleed Standard overlays on lv_layer_top() matching finboard-handoff/prototyp/Lcd.dc.html.
// Hard ST7701 constraints:
//   - Safe area 820 x 311 (y = 0..310); y = 311..319 remains pure #000000 via s_black_mask.
//   - All fills are LV_OPA_COVER; opacity 0.72 headers are pre-mixed via std_mix_rgb().
//   - All widgets are created once in ui_overlay_init() and updated in place (zero dynamic allocs).

enum OverlayMode : uint8_t {
    OVL_NONE        = 0,
    OVL_MESSAGE     = 1,
    OVL_POMODORO    = 2,
    OVL_ALERT       = 3,
    OVL_MACRO_ALERT = 4,
    OVL_PAIRING     = 5,
    OVL_WIFI_SETUP  = 6,
    OVL_OTA         = 7,
    OVL_RESET       = 8
};

static const lv_coord_t PROG_H = 12;
static const lv_coord_t PROG_Y = STD_SAFE_H - PROG_H; // y = 299..310 (above 9 px black mask)
static const uint32_t   INK_DARK      = 0x0B0D10U;
static const uint32_t   COL_MACRO_RED = 0xD8200FU;
static const uint32_t   COL_NIGHT_BG  = 0x050507U;
static const uint32_t   COL_NIGHT_FG  = 0xC9CEDAU;
static const uint32_t   COL_NIGHT_SUB = 0x8D93A3U;

// Main overlay container (covers 820 x 311 on lv_layer_top)
static lv_obj_t* s_root        = NULL;
static lv_obj_t* s_top_left    = NULL;
static lv_obj_t* s_top_right   = NULL;

// Pane 1: Komunikat
static lv_obj_t* s_pane_msg    = NULL;
static lv_obj_t* s_msg_lbl     = NULL;

// Pane 2: Pomodoro
static lv_obj_t* s_pane_pomo   = NULL;
static lv_obj_t* s_pomo_lbl    = NULL;

// Pane 3: Big Mover / Price Alert
static lv_obj_t* s_pane_alert  = NULL;
static lv_obj_t* s_alert_sym   = NULL;
static lv_obj_t* s_alert_prc   = NULL;
static lv_obj_t* s_alert_pct   = NULL;

// Pane 4: Full-screen US Macro Alert
static lv_obj_t* s_pane_mal    = NULL;
static lv_obj_t* s_mal_cnt     = NULL;
static lv_obj_t* s_mal_title   = NULL;
static lv_obj_t* s_mal_detail  = NULL;

// Pane 5: System / Consumer screens (Pairing PIN, Wi-Fi SoftAP Setup, OTA Progress)
static lv_obj_t* s_pane_sys    = NULL;
static lv_obj_t* s_sys_big     = NULL;
static lv_obj_t* s_sys_sub1    = NULL;
static lv_obj_t* s_sys_sub2    = NULL;

// Shared bottom 12 px progress bar (Komunikat, Pomodoro, Pairing, OTA)
static lv_obj_t* s_prog_trk    = NULL;
static lv_obj_t* s_prog_fill   = NULL;

// Night Ambient Clock overlay (always dark #050507, 820 x 311)
static lv_obj_t* s_night_root   = NULL;
static lv_obj_t* s_night_clk    = NULL;
static lv_obj_t* s_night_ampm   = NULL;
static lv_obj_t* s_night_date   = NULL;
static lv_obj_t* s_night_col    = NULL;
static lv_obj_t* s_night_box[2] = {NULL, NULL};
static lv_obj_t* s_night_sym[2] = {NULL, NULL};
static lv_obj_t* s_night_prc[2] = {NULL, NULL};
static bool      s_night_active = false;

static OverlayMode   s_mode          = OVL_NONE;
static uint32_t      s_total_sec     = 0;
static uint32_t      s_rem_sec       = 0;
static bool          s_running       = false;
static unsigned long s_last_tick_ms  = 0;
static int           s_last_clk_min  = -1;
static bool          s_mal_countdown = false;
static uint32_t      s_mal_sec       = 0;

// ---------------------------------------------------------------- helpers

static void strip_obj(lv_obj_t* o) {
    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
}

static void fmt_mmss(char* buf, size_t sz, uint32_t sec) {
    unsigned long m = sec / 60UL;
    unsigned long s = sec % 60UL;
    if (m > 999UL) m = 999UL;
    snprintf(buf, sz, "%02lu:%02lu", m, s);
}

static bool fmt_clock_hhmm(char* buf, size_t sz, int* out_min = NULL) {
    const time_t now = time(NULL);
    if (now < 1700000000) {
        buf[0] = '\0';
        if (out_min) *out_min = -1;
        return false;
    }
    struct tm t;
    localtime_r(&now, &t);
    std_fmt_time(buf, (int)sz, t.tm_hour, t.tm_min, g_ui_cfg.time_fmt_12h != 0);
    if (out_min) *out_min = t.tm_hour * 60 + t.tm_min;
    return true;
}

static void set_top_bar(const char* left, const char* right, uint32_t col,
                        const lv_font_t* font, lv_coord_t pad_x, lv_coord_t y) {
    lv_obj_set_style_text_font(s_top_left, font, 0);
    lv_obj_set_style_text_font(s_top_right, font, 0);
    ui_set_color_safe(s_top_left, col);
    ui_set_color_safe(s_top_right, col);
    ui_label_set_text_safe(s_top_left, left ? left : "");
    ui_label_set_text_safe(s_top_right, right ? right : "");
    lv_obj_align(s_top_left, LV_ALIGN_TOP_LEFT, pad_x, y);
    lv_obj_align(s_top_right, LV_ALIGN_TOP_RIGHT, -pad_x, y);
}

static void update_top_clock(lv_coord_t pad_x, lv_coord_t y, bool force) {
    char clk[16];
    int cur_min = -1;
    fmt_clock_hhmm(clk, sizeof(clk), &cur_min);
    if (!force && cur_min == s_last_clk_min) return;
    s_last_clk_min = cur_min;
    ui_label_set_text_safe(s_top_right, clk);
    lv_obj_align(s_top_right, LV_ALIGN_TOP_RIGHT, -pad_x, y);
}

static void show_only_pane(lv_obj_t* active) {
    lv_obj_t* panes[5] = {s_pane_msg, s_pane_pomo, s_pane_alert, s_pane_mal, s_pane_sys};
    for (int i = 0; i < 5; i++) {
        if (!panes[i]) continue;
        if (panes[i] == active) lv_obj_clear_flag(panes[i], LV_OBJ_FLAG_HIDDEN);
        else                    lv_obj_add_flag(panes[i], LV_OBJ_FLAG_HIDDEN);
    }
}

static void restore_std_chrome_if_idle() {
    if (s_mode == OVL_NONE && !s_night_active) {
        const bool show_prog = (g_ui_cfg.ui_style != UI_STYLE_POSTER) &&
                               std_screen_is_fullbleed(g_current_scr);
        std_chrome_set_prog_visible(show_prog);
    }
}

static void set_bottom_progress(bool show_track, uint32_t track_col, uint32_t fill_col,
                                uint32_t num, uint32_t den) {
    if (!s_prog_trk || !s_prog_fill) return;
    if (den == 0) {
        lv_obj_add_flag(s_prog_trk, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_prog_fill, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (show_track) {
        ui_set_bg_color_safe(s_prog_trk, track_col);
        lv_obj_clear_flag(s_prog_trk, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_prog_trk, LV_OBJ_FLAG_HIDDEN);
    }
    uint32_t clamped = (num > den) ? den : num;
    lv_coord_t w = (lv_coord_t)((uint64_t)STD_SCREEN_W * clamped / den);
    ui_set_bg_color_safe(s_prog_fill, fill_col);
    if (w > 0) {
        lv_obj_clear_flag(s_prog_fill, LV_OBJ_FLAG_HIDDEN);
        if (lv_obj_get_width(s_prog_fill) != w) lv_obj_set_width(s_prog_fill, w);
    } else {
        lv_obj_add_flag(s_prog_fill, LV_OBJ_FLAG_HIDDEN);
    }
}

static bool is_caps88_safe(const char* s) {
    if (!s || !s[0]) return false;
    size_t len = 0;
    for (const char* p = s; *p; p++, len++) {
        const char c = *p;
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                        c == ' ' || c == '-' || c == '.';
        if (!ok) return false;
    }
    return len <= 6;
}

static bool is_caps54_safe(const char* s) {
    if (!s || !s[0]) return false;
    size_t len = 0;
    for (const char* p = s; *p; p++, len++) {
        const char c = *p;
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                        c == ' ' || c == '$' || c == '%' || c == '+' ||
                        c == ',' || c == '-' || c == '.';
        if (!ok) return false;
    }
    return len <= 9;
}

// Convert ASCII decimal dot to Polish comma and ASCII leading minus to Unicode minus
static void normalize_pl_value(const char* src, char* dst, size_t sz) {
    if (!dst || sz == 0) return;
    dst[0] = '\0';
    if (!src) return;
    while (*src == ' ') src++;
    size_t di = 0;
    for (size_t i = 0; src[i] && di + 4 < sz; i++) {
        const char c = src[i];
        if (c == '-' && (i == 0 || src[i - 1] == ' ')) {
            memcpy(dst + di, STD_MINUS, 3);
            di += 3;
        } else if (c == '.' && i > 0 && src[i - 1] >= '0' && src[i - 1] <= '9' &&
                   src[i + 1] >= '0' && src[i + 1] <= '9') {
            dst[di++] = ',';
        } else {
            dst[di++] = c;
        }
    }
    while (di > 0 && dst[di - 1] == ' ') di--;
    dst[di] = '\0';
}

// Format firmware's "F 3.50%  /  P 3.75%" detail into clean Polish ("prognoza 3,50%")
static void format_macro_detail_pl(const char* detail, char* out, size_t sz) {
    if (!out || sz == 0) return;
    out[0] = '\0';
    if (!detail || !detail[0]) return;

    if (detail[0] == 'F' && detail[1] == ' ') {
        const char* f_start = detail + 2;
        const char* slash = strstr(f_start, "/");
        char f_raw[32] = "";
        char p_raw[32] = "";
        if (slash) {
            size_t flen = (size_t)(slash - f_start);
            if (flen >= sizeof(f_raw)) flen = sizeof(f_raw) - 1;
            memcpy(f_raw, f_start, flen);
            f_raw[flen] = '\0';
            const char* p_ptr = slash + 1;
            while (*p_ptr == ' ') p_ptr++;
            if (p_ptr[0] == 'P' && p_ptr[1] == ' ') p_ptr += 2;
            strncpy(p_raw, p_ptr, sizeof(p_raw) - 1);
        } else {
            strncpy(f_raw, f_start, sizeof(f_raw) - 1);
        }
        char f_pl[40], p_pl[40];
        normalize_pl_value(f_raw, f_pl, sizeof(f_pl));
        normalize_pl_value(p_raw, p_pl, sizeof(p_pl));
        const bool has_f = f_pl[0] && strcmp(f_pl, "--") != 0 && strcmp(f_pl, STD_EMDASH) != 0;
        const bool has_p = p_pl[0] && strcmp(p_pl, "--") != 0 && strcmp(p_pl, STD_EMDASH) != 0;
        if (has_f)      snprintf(out, sz, "prognoza %s", f_pl);
        else if (has_p) snprintf(out, sz, "poprz. %s", p_pl);
        return;
    }

    normalize_pl_value(detail, out, sz);
}

static void update_pomodoro_view() {
    char tb[16];
    fmt_mmss(tb, sizeof(tb), s_rem_sec);
    const unsigned long m = s_rem_sec / 60UL;
    const lv_font_t* f = (m >= 100UL) ? STD_FONT_168N : STD_FONT_196N;
    if (lv_obj_get_style_text_font(s_pomo_lbl, 0) != f) {
        lv_obj_set_style_text_font(s_pomo_lbl, f, 0);
    }
    const bool done = (s_rem_sec == 0);
    ui_set_color_safe(s_pomo_lbl, done ? COL_UP : COL_TEXT);
    ui_label_set_text_safe(s_pomo_lbl, tb);

    const uint32_t elapsed = (s_total_sec > s_rem_sec) ? (s_total_sec - s_rem_sec) : s_total_sec;
    set_bottom_progress(true, COL_LINE, done ? COL_UP : COL_ACCENT, elapsed, s_total_sec);
}

static void update_macro_countdown_label() {
    char tb[16];
    fmt_mmss(tb, sizeof(tb), s_mal_sec);
    ui_label_set_text_safe(s_mal_cnt, tb);
}

// ---------------------------------------------------------------- init

void ui_overlay_init() {
    if (s_root) return;
    lv_obj_t* top = lv_layer_top();

    // Full-bleed safe-area root (820 x 311, leaving y = 311..319 pure black via s_black_mask)
    s_root = std_box(top, 0, 0, STD_SCREEN_W, STD_SAFE_H, COL_BG, 0);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);

    s_top_left  = std_label(s_root, "", COL_TEXT, STD_FONT_28);
    s_top_right = std_label(s_root, "", COL_TEXT, STD_FONT_28);

    // ---- Pane 1: Komunikat (full-bleed COL_ACCENT_RAW, #0B0D10 ink) ----
    s_pane_msg = lv_obj_create(s_root);
    strip_obj(s_pane_msg);
    lv_obj_set_pos(s_pane_msg, 32, 58);
    lv_obj_set_size(s_pane_msg, STD_SCREEN_W - 64, PROG_Y - 64);
    lv_obj_set_flex_flow(s_pane_msg, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_pane_msg, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    s_msg_lbl = std_label(s_pane_msg, "", INK_DARK, STD_FONT_64B);
    lv_obj_set_width(s_msg_lbl, STD_SCREEN_W - 64);
    lv_label_set_long_mode(s_msg_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_msg_lbl, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_style_text_letter_space(s_msg_lbl, -2, 0);
    lv_obj_set_style_text_line_space(s_msg_lbl, -4, 0);

    // ---- Pane 2: Pomodoro (full-bleed COL_BG, huge 196 px MM:SS) ----
    s_pane_pomo = lv_obj_create(s_root);
    strip_obj(s_pane_pomo);
    lv_obj_set_pos(s_pane_pomo, 24, 54);
    lv_obj_set_size(s_pane_pomo, STD_SCREEN_W - 48, PROG_Y - 56);
    lv_obj_set_flex_flow(s_pane_pomo, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_pane_pomo, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    s_pomo_lbl = std_label(s_pane_pomo, "25:00", COL_TEXT, STD_FONT_196N);
    lv_obj_set_style_text_letter_space(s_pomo_lbl, -5, 0);

    // ---- Pane 3: Big Mover / Price Alert (full-bleed UP/DOWN_RAW, #0B0D10 ink) ----
    s_pane_alert = lv_obj_create(s_root);
    strip_obj(s_pane_alert);
    lv_obj_set_pos(s_pane_alert, 32, 62);
    lv_obj_set_size(s_pane_alert, STD_SCREEN_W - 64, STD_SAFE_H - 76);

    lv_obj_t* al_left = lv_obj_create(s_pane_alert);
    strip_obj(al_left);
    lv_obj_set_pos(al_left, 0, 0);
    lv_obj_set_size(al_left, 360, STD_SAFE_H - 76);
    lv_obj_set_flex_flow(al_left, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(al_left, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(al_left, 4, 0);

    s_alert_sym = std_label(al_left, "", INK_DARK, STD_FONT_88C);
    lv_obj_set_style_text_letter_space(s_alert_sym, -2, 0);
    s_alert_prc = std_label(al_left, "", INK_DARK, STD_FONT_44N);

    s_alert_pct = std_label(s_pane_alert, "", INK_DARK, STD_FONT_154N);
    lv_obj_set_style_text_letter_space(s_alert_pct, -5, 0);
    lv_obj_align(s_alert_pct, LV_ALIGN_RIGHT_MID, 0, 0);

    // ---- Pane 4: Full-screen US Macro Alert (#D8200F, #FFFFFF ink) ----
    s_pane_mal = lv_obj_create(s_root);
    strip_obj(s_pane_mal);
    lv_obj_set_pos(s_pane_mal, 40, 58);
    lv_obj_set_size(s_pane_mal, STD_SCREEN_W - 80, STD_SAFE_H - 76);

    s_mal_cnt = std_label(s_pane_mal, "00:00", 0xFFFFFF, STD_FONT_168N);
    lv_obj_set_style_text_letter_space(s_mal_cnt, -5, 0);
    lv_obj_set_pos(s_mal_cnt, -2, 10);

    s_mal_title = std_label(s_pane_mal, "", 0xFFFFFF, STD_FONT_36B);
    lv_label_set_long_mode(s_mal_title, LV_LABEL_LONG_DOT);
    lv_obj_set_width(s_mal_title, 440);
    lv_obj_align(s_mal_title, LV_ALIGN_BOTTOM_LEFT, 0, -4);

    s_mal_detail = std_label(s_pane_mal, "", 0xFFFFFF, STD_FONT_28);
    lv_obj_align(s_mal_detail, LV_ALIGN_BOTTOM_RIGHT, 0, -6);

    // ---- Pane 5: System / Consumer screens (Pairing PIN, Wi-Fi Setup, OTA Progress) ----
    s_pane_sys = lv_obj_create(s_root);
    strip_obj(s_pane_sys);
    lv_obj_set_pos(s_pane_sys, 40, 62);
    lv_obj_set_size(s_pane_sys, STD_SCREEN_W - 80, PROG_Y - 70);
    lv_obj_set_flex_flow(s_pane_sys, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_pane_sys, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(s_pane_sys, 10, 0);

    s_sys_big = std_label(s_pane_sys, "", COL_TEXT, STD_FONT_108N);
    lv_obj_set_style_text_letter_space(s_sys_big, -2, 0);

    s_sys_sub1 = std_label(s_pane_sys, "", COL_TEXT, STD_FONT_32);
    lv_obj_set_width(s_sys_sub1, STD_SCREEN_W - 80);

    s_sys_sub2 = std_label(s_pane_sys, "", COL_MUTE, STD_FONT_28);
    lv_obj_set_width(s_sys_sub2, STD_SCREEN_W - 80);

    // ---- Shared bottom 12 px progress bar (y = 299..310) ----
    s_prog_trk  = std_box(s_root, 0, PROG_Y, STD_SCREEN_W, PROG_H, COL_LINE, 0);
    s_prog_fill = std_box(s_root, 0, PROG_Y, 0, PROG_H, COL_ACCENT, 0);
    lv_obj_add_flag(s_prog_trk, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_prog_fill, LV_OBJ_FLAG_HIDDEN);

    // ---- Standard Night Ambient Clock (always dark #050507, 820 x 311) ----
    s_night_root = std_box(top, 0, 0, STD_SCREEN_W, STD_SAFE_H, COL_NIGHT_BG, 0);
    lv_obj_add_flag(s_night_root, LV_OBJ_FLAG_HIDDEN);

    s_night_clk = std_label(s_night_root, "00:00", COL_NIGHT_FG, STD_FONT_168N);
    lv_obj_set_style_text_letter_space(s_night_clk, -5, 0);
    lv_obj_set_pos(s_night_clk, 44, 42);

    s_night_ampm = std_label(s_night_root, "", COL_NIGHT_SUB, STD_FONT_32);
    lv_obj_add_flag(s_night_ampm, LV_OBJ_FLAG_HIDDEN);

    s_night_date = std_label(s_night_root, "", COL_NIGHT_SUB, STD_FONT_32);
    lv_obj_set_pos(s_night_date, 48, 224);

    s_night_col = lv_obj_create(s_night_root);
    strip_obj(s_night_col);
    lv_obj_set_pos(s_night_col, 460, 0);
    lv_obj_set_size(s_night_col, STD_SCREEN_W - 460 - 44, STD_SAFE_H);
    lv_obj_set_flex_flow(s_night_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_night_col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_row(s_night_col, 22, 0);

    for (int i = 0; i < 2; i++) {
        s_night_box[i] = lv_obj_create(s_night_col);
        strip_obj(s_night_box[i]);
        lv_obj_set_size(s_night_box[i], LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(s_night_box[i], LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(s_night_box[i], LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
        lv_obj_set_style_pad_row(s_night_box[i], 2, 0);

        s_night_sym[i] = std_label(s_night_box[i], "", COL_NIGHT_SUB, STD_FONT_28);
        s_night_prc[i] = std_label(s_night_box[i], "", COL_NIGHT_FG,  STD_FONT_44N);
    }
}

// ---------------------------------------------------------------- show_*

void ui_overlay_show_message(const char* text, uint32_t duration_sec) {
    if (!s_root) ui_overlay_init();
    s_mode          = OVL_MESSAGE;
    s_total_sec     = duration_sec;
    s_rem_sec       = duration_sec;
    s_running       = (duration_sec > 0);
    s_last_tick_ms  = millis();
    s_last_clk_min  = -1;
    s_mal_countdown = false;

    const uint32_t bg  = COL_ACCENT_RAW;
    const uint32_t top = std_mix_rgb(INK_DARK, bg, 72);
    ui_set_bg_color_safe(s_root, bg);
    show_only_pane(s_pane_msg);

    char rbuf[28];
    if (duration_sec > 0) {
        char mm[12];
        fmt_mmss(mm, sizeof(mm), duration_sec);
        snprintf(rbuf, sizeof(rbuf), "jeszcze %s", mm);
    } else {
        strcpy(rbuf, "na sta\xC5\x82" "e");
    }
    set_top_bar("Komunikat", rbuf, top, STD_FONT_28, 32, 22);

    const char* body = (text && text[0]) ? text : " ";
    lv_point_t msz;
    lv_txt_get_size(&msz, body, STD_FONT_64B, -2, -4, STD_SCREEN_W - 64, LV_TEXT_FLAG_NONE);
    const bool use_small = (msz.y > (PROG_Y - 64));
    const lv_font_t* mf = use_small ? STD_FONT_36B : STD_FONT_64B;
    lv_obj_set_style_text_font(s_msg_lbl, mf, 0);
    lv_obj_set_style_text_letter_space(s_msg_lbl, use_small ? -1 : -2, 0);
    lv_obj_set_style_text_line_space(s_msg_lbl, use_small ? 2 : -4, 0);
    ui_set_color_safe(s_msg_lbl, INK_DARK);
    ui_label_set_text_safe(s_msg_lbl, body);

    set_bottom_progress(false, bg, INK_DARK, s_rem_sec, s_total_sec);

    std_chrome_set_prog_visible(false);
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
}

void ui_overlay_show_pomodoro(const char* label, uint32_t total_sec, uint32_t remaining_sec, bool running) {
    if (!s_root) ui_overlay_init();
    if (total_sec == 0) total_sec = 1500;
    if (remaining_sec > total_sec) remaining_sec = total_sec;

    s_mode          = OVL_POMODORO;
    s_total_sec     = total_sec;
    s_rem_sec       = remaining_sec;
    s_running       = running && (remaining_sec > 0);
    s_last_tick_ms  = millis();
    s_last_clk_min  = -1;
    s_mal_countdown = false;

    const uint32_t bg  = COL_BG;
    const uint32_t top = std_mix_rgb(COL_TEXT, bg, 72);
    ui_set_bg_color_safe(s_root, bg);
    show_only_pane(s_pane_pomo);

    const bool done = (remaining_sec == 0);
    char lbuf[48];
    if (done) {
        strcpy(lbuf, "Pomodoro, koniec!");
    } else if (!running) {
        strcpy(lbuf, "Pomodoro, pauza");
    } else if (!label || !label[0] || strcasecmp(label, "FOCUS") == 0) {
        strcpy(lbuf, "Pomodoro, skupienie");
    } else {
        snprintf(lbuf, sizeof(lbuf), "Pomodoro, %s", label);
    }

    char clk[16];
    fmt_clock_hhmm(clk, sizeof(clk), &s_last_clk_min);
    set_top_bar(lbuf, clk, top, STD_FONT_28, 32, 22);

    update_pomodoro_view();

    std_chrome_set_prog_visible(false);
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
}

void ui_overlay_show_alert(const char* symbol, float change_pct, float price, uint32_t duration_sec,
                           const char* kind) {
    if (!s_root) ui_overlay_init();
    if (duration_sec == 0) duration_sec = 15;

    s_mode          = OVL_ALERT;
    s_total_sec     = duration_sec;
    s_rem_sec       = duration_sec;
    s_running       = true;
    s_last_tick_ms  = millis();
    s_last_clk_min  = -1;
    s_mal_countdown = false;

    const bool up = !(change_pct < 0.0f);
    const uint32_t bg  = up ? COL_UP_RAW : COL_DOWN_RAW;
    const uint32_t top = std_mix_rgb(INK_DARK, bg, 72);
    ui_set_bg_color_safe(s_root, bg);
    show_only_pane(s_pane_alert);

    const char* hdr = (kind && kind[0]) ? kind : "Du\xC5\xBCy ruch";
    char clk[16];
    fmt_clock_hhmm(clk, sizeof(clk), &s_last_clk_min);
    set_top_bar(hdr, clk, top, STD_FONT_28, 32, 22);

    const char* sym = (symbol && symbol[0]) ? symbol : "ALERT";
    char cbuf[20];
    std_fmt_pct(cbuf, sizeof(cbuf), isfinite(change_pct) ? change_pct : 0.0f, 1);

    const lv_font_t* sf = is_caps88_safe(sym) ? STD_FONT_88C :
                          is_caps54_safe(sym) ? STD_FONT_54  : STD_FONT_36B;
    const lv_font_t* pf = (isfinite(change_pct) && fabsf(change_pct) >= 100.0f)
                          ? STD_FONT_108N : STD_FONT_154N;

    // Guarantee symbol and huge % never overlap inside 756 px inner width
    const lv_coord_t pane_w = STD_SCREEN_W - 64;
    auto fits_alert = [&](const lv_font_t* f_s, const lv_font_t* f_p) {
        const lv_coord_t sw = lv_txt_get_width(sym,  strlen(sym),  f_s, -2, LV_TEXT_FLAG_NONE);
        const lv_coord_t pw = lv_txt_get_width(cbuf, strlen(cbuf), f_p, -5, LV_TEXT_FLAG_NONE);
        return (sw + pw + 24) <= pane_w;
    };
    if (!fits_alert(sf, pf) && sf == STD_FONT_88C && is_caps54_safe(sym)) sf = STD_FONT_54;
    if (!fits_alert(sf, pf) && pf == STD_FONT_154N)                       pf = STD_FONT_108N;
    if (!fits_alert(sf, pf))                                              sf = STD_FONT_36B;

    lv_obj_set_style_text_font(s_alert_sym, sf, 0);
    ui_label_set_text_safe(s_alert_sym, sym);

    if (price > 0.0f && isfinite(price)) {
        char pbuf[24];
        std_fmt_price(pbuf, sizeof(pbuf), price);
        ui_label_set_text_safe(s_alert_prc, pbuf);
        lv_obj_clear_flag(s_alert_prc, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_alert_prc, LV_OBJ_FLAG_HIDDEN);
    }

    lv_obj_set_style_text_font(s_alert_pct, pf, 0);
    ui_label_set_text_safe(s_alert_pct, cbuf);
    lv_obj_align(s_alert_pct, LV_ALIGN_RIGHT_MID, 0, 0);

    set_bottom_progress(false, bg, INK_DARK, 0, 0);

    std_chrome_set_prog_visible(false);
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
}

void ui_overlay_show_macro_alert(const char* title, const char* countdown, const char* detail, uint32_t duration_sec) {
    if (!s_root) ui_overlay_init();
    if (duration_sec == 0) duration_sec = 20;

    s_mode          = OVL_MACRO_ALERT;
    s_total_sec     = duration_sec;
    s_rem_sec       = duration_sec;
    s_running       = true;
    s_last_tick_ms  = millis();
    s_last_clk_min  = -1;
    s_mal_countdown = false;
    s_mal_sec       = 0;

    ui_set_bg_color_safe(s_root, COL_MACRO_RED);
    show_only_pane(s_pane_mal);

    char clk[16];
    fmt_clock_hhmm(clk, sizeof(clk), &s_last_clk_min);
    set_top_bar("Dane makro z USA", clk, 0xFFFFFF, STD_FONT_32, 40, 22);

    // Parse countdown ("IN 15M", "15:00", "NOW") into MM:SS for STD_FONT_168N (digits + ':')
    bool numeric_ok = false;
    if (countdown && countdown[0]) {
        int mm = 0, ss = 0;
        if (strcasecmp(countdown, "NOW") == 0) {
            s_mal_sec = 0;
            numeric_ok = true;
        } else if (sscanf(countdown, "IN %dM", &mm) == 1 || sscanf(countdown, "in %dm", &mm) == 1) {
            s_mal_sec = (mm > 0) ? (uint32_t)mm * 60UL : 0UL;
            s_mal_countdown = (s_mal_sec > 0);
            numeric_ok = true;
        } else if (sscanf(countdown, "%d:%d", &mm, &ss) == 2 && mm >= 0 && ss >= 0 && ss < 60) {
            s_mal_sec = (uint32_t)mm * 60UL + (uint32_t)ss;
            s_mal_countdown = (s_mal_sec > 0);
            numeric_ok = true;
        }
    } else {
        s_mal_sec = 0;
        numeric_ok = true;
    }

    if (numeric_ok) {
        lv_obj_set_style_text_font(s_mal_cnt, STD_FONT_168N, 0);
        lv_obj_set_style_text_letter_space(s_mal_cnt, -5, 0);
        lv_obj_set_pos(s_mal_cnt, -2, 10);
        update_macro_countdown_label();
    } else {
        lv_obj_set_style_text_font(s_mal_cnt, STD_FONT_64B, 0);
        lv_obj_set_style_text_letter_space(s_mal_cnt, -1, 0);
        lv_obj_set_pos(s_mal_cnt, 0, 66);
        ui_label_set_text_safe(s_mal_cnt, countdown);
    }

    char dpl[64];
    format_macro_detail_pl(detail, dpl, sizeof(dpl));
    ui_label_set_text_safe(s_mal_detail, dpl);
    lv_obj_align(s_mal_detail, LV_ALIGN_BOTTOM_RIGHT, 0, -6);

    const lv_coord_t det_w = dpl[0] ? 270 : 0;
    lv_obj_set_width(s_mal_title, (STD_SCREEN_W - 80) - det_w - (det_w ? 16 : 0));
    ui_label_set_text_safe(s_mal_title, (title && title[0]) ? title : "Publikacja makro USA");
    lv_obj_align(s_mal_title, LV_ALIGN_BOTTOM_LEFT, 0, -4);

    set_bottom_progress(false, COL_MACRO_RED, 0xFFFFFF, 0, 0);

    std_chrome_set_prog_visible(false);
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
}

void ui_overlay_show_pairing(const char* pin6, uint32_t duration_sec) {
    if (!s_root) ui_overlay_init();
    if (duration_sec == 0) duration_sec = 120;

    s_mode          = OVL_PAIRING;
    s_total_sec     = duration_sec;
    s_rem_sec       = duration_sec;
    s_running       = true;
    s_last_tick_ms  = millis();
    s_last_clk_min  = -1;
    s_mal_countdown = false;

    ui_set_bg_color_safe(s_root, COL_BG);
    show_only_pane(s_pane_sys);

    char mm[12], rbuf[28];
    fmt_mmss(mm, sizeof(mm), duration_sec);
    snprintf(rbuf, sizeof(rbuf), "jeszcze %s", mm);
    set_top_bar("Parowanie aplikacji", rbuf, COL_MUTE, STD_FONT_28, 40, 22);

    // Format 6-digit PIN as "123 456" in crisp 108 px tabular font
    char pfmt[16] = "000 000";
    if (pin6 && strlen(pin6) == 6) {
        snprintf(pfmt, sizeof(pfmt), "%.3s %.3s", pin6, pin6 + 3);
    } else if (pin6 && pin6[0]) {
        strncpy(pfmt, pin6, sizeof(pfmt) - 1);
    }

    lv_obj_set_style_text_font(s_sys_big, STD_FONT_108N, 0);
    ui_set_color_safe(s_sys_big, COL_TEXT);
    ui_label_set_text_safe(s_sys_big, pfmt);
    lv_obj_clear_flag(s_sys_big, LV_OBJ_FLAG_HIDDEN);

    ui_set_color_safe(s_sys_sub1, COL_MUTE);
    ui_label_set_text_safe(s_sys_sub1, "Wpisz kod PIN w aplikacji Finboard");
    lv_obj_clear_flag(s_sys_sub1, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_sys_sub2, LV_OBJ_FLAG_HIDDEN);

    set_bottom_progress(true, COL_LINE, COL_ACCENT, s_rem_sec, s_total_sec);
    std_chrome_set_prog_visible(false);
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
}

void ui_overlay_show_wifi_setup(const char* ap_ssid) {
    if (!s_root) ui_overlay_init();

    s_mode          = OVL_WIFI_SETUP;
    s_total_sec     = 0;
    s_rem_sec       = 0;
    s_running       = false;
    s_last_tick_ms  = millis();
    s_last_clk_min  = -1;
    s_mal_countdown = false;

    ui_set_bg_color_safe(s_root, COL_BG);
    show_only_pane(s_pane_sys);

    set_top_bar("Konfiguracja Wi-Fi", "192.168.4.1", COL_ACCENT, STD_FONT_28, 40, 22);

    lv_obj_add_flag(s_sys_big, LV_OBJ_FLAG_HIDDEN);

    char l1[72];
    snprintf(l1, sizeof(l1), "1. Po\xC5\x82\xC4\x85" "cz telefon z sieci\xC4\x85: %s",
             (ap_ssid && ap_ssid[0]) ? ap_ssid : "Finboard-Setup");
    ui_set_color_safe(s_sys_sub1, COL_TEXT);
    ui_label_set_text_safe(s_sys_sub1, l1);
    lv_obj_clear_flag(s_sys_sub1, LV_OBJ_FLAG_HIDDEN);

    ui_set_color_safe(s_sys_sub2, COL_MUTE);
    ui_label_set_text_safe(s_sys_sub2, "2. Otw\xC3\xB3rz 192.168.4.1 i wybierz domowe Wi-Fi");
    lv_obj_clear_flag(s_sys_sub2, LV_OBJ_FLAG_HIDDEN);

    set_bottom_progress(false, COL_BG, COL_ACCENT, 0, 0);
    std_chrome_set_prog_visible(false);
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
}

void ui_overlay_show_ota(const char* phase_text, uint8_t pct) {
    if (!s_root) ui_overlay_init();
    if (pct > 100) pct = 100;

    s_mode          = OVL_OTA;
    s_total_sec     = 0;
    s_rem_sec       = 0;
    s_running       = false;
    s_last_tick_ms  = millis();
    s_last_clk_min  = -1;
    s_mal_countdown = false;

    ui_set_bg_color_safe(s_root, COL_BG);
    show_only_pane(s_pane_sys);

    set_top_bar("Aktualizacja oprogramowania", "Nie od\xC5\x82\xC4\x85" "czaj zasilania", COL_MUTE, STD_FONT_28, 40, 22);

    char pbuf[12];
    snprintf(pbuf, sizeof(pbuf), "%u%%", (unsigned)pct);
    lv_obj_set_style_text_font(s_sys_big, STD_FONT_84N, 0);
    ui_set_color_safe(s_sys_big, COL_TEXT);
    ui_label_set_text_safe(s_sys_big, pbuf);
    lv_obj_clear_flag(s_sys_big, LV_OBJ_FLAG_HIDDEN);

    ui_set_color_safe(s_sys_sub1, COL_UP);
    ui_label_set_text_safe(s_sys_sub1, (phase_text && phase_text[0]) ? phase_text : "Pobieranie...");
    lv_obj_clear_flag(s_sys_sub1, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_sys_sub2, LV_OBJ_FLAG_HIDDEN);

    set_bottom_progress(true, COL_LINE, COL_UP, pct, 100);
    std_chrome_set_prog_visible(false);
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
}

void ui_overlay_show_factory_reset(uint8_t remain_sec, uint8_t pct) {
    if (!s_root) ui_overlay_init();
    if (pct > 100) pct = 100;

    s_mode          = OVL_RESET;
    s_total_sec     = 0;
    s_rem_sec       = 0;
    s_running       = false;
    s_last_tick_ms  = millis();
    s_last_clk_min  = -1;
    s_mal_countdown = false;

    ui_set_bg_color_safe(s_root, COL_BG);
    show_only_pane(s_pane_sys);

    set_top_bar("Reset fabryczny",
                remain_sec > 0 ? "Pu\xC5\x9B\xC4\x87 przycisk, aby anulowa\xC4\x87" : "Restart urz\xC4\x85" "dzenia...",
                COL_MUTE, STD_FONT_28, 40, 22);

    char tbuf[16];
    if (remain_sec > 0) snprintf(tbuf, sizeof(tbuf), "%u s", (unsigned)remain_sec);
    else                strcpy(tbuf, "OK");
    lv_obj_set_style_text_font(s_sys_big, STD_FONT_84N, 0);
    ui_set_color_safe(s_sys_big, COL_DOWN);
    ui_label_set_text_safe(s_sys_big, tbuf);
    lv_obj_clear_flag(s_sys_big, LV_OBJ_FLAG_HIDDEN);

    ui_set_color_safe(s_sys_sub1, COL_TEXT);
    ui_label_set_text_safe(s_sys_sub1,
        remain_sec > 0
            ? "Trzymaj BOOT — wyczy\xC5\x9B" "ci Wi-Fi i kod PIN"
            : "Czyszczenie Wi-Fi i parowania PIN...");
    lv_obj_clear_flag(s_sys_sub1, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_sys_sub2, LV_OBJ_FLAG_HIDDEN);

    set_bottom_progress(true, COL_LINE, COL_DOWN, pct, 100);
    std_chrome_set_prog_visible(false);
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_root);
}

void ui_overlay_clear() {
    s_mode          = OVL_NONE;
    s_running       = false;
    s_rem_sec       = 0;
    s_mal_countdown = false;
    if (s_root) lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    restore_std_chrome_if_idle();
}

bool ui_overlay_is_active() {
    return s_mode != OVL_NONE;
}

uint32_t ui_overlay_remaining_sec() {
    return (s_mode == OVL_NONE) ? 0UL : s_rem_sec;
}

void ui_overlay_tick(unsigned long now_ms) {
    if (s_mode == OVL_NONE) return;
    if (now_ms - s_last_tick_ms < 1000UL) return;

    unsigned long elapsed = (now_ms - s_last_tick_ms) / 1000UL;
    s_last_tick_ms += elapsed * 1000UL;

    // Keep top-right HH:MM clock fresh even while Pomodoro is paused
    if (s_mode == OVL_POMODORO || s_mode == OVL_ALERT) {
        update_top_clock(32, 22, false);
    } else if (s_mode == OVL_PAIRING) {
        if (s_rem_sec == 0) {
            ui_overlay_clear();
        } else {
            char mm[12], rbuf[28];
            fmt_mmss(mm, sizeof(mm), s_rem_sec);
            snprintf(rbuf, sizeof(rbuf), "jeszcze %s", mm);
            ui_label_set_text_safe(s_top_right, rbuf);
            lv_obj_align(s_top_right, LV_ALIGN_TOP_RIGHT, -40, 22);
            set_bottom_progress(true, COL_LINE, COL_ACCENT, s_rem_sec, s_total_sec);
        }
    } else if (s_mode == OVL_MACRO_ALERT) {
        update_top_clock(40, 22, false);
    }

    if (!s_running) return;

    if (elapsed >= s_rem_sec) s_rem_sec = 0;
    else                      s_rem_sec -= (uint32_t)elapsed;

    if (s_mode == OVL_POMODORO) {
        update_pomodoro_view();
        if (s_rem_sec == 0) {
            s_running = false;
            ui_label_set_text_safe(s_top_left, "Pomodoro, koniec!");
            lv_obj_align(s_top_left, LV_ALIGN_TOP_LEFT, 32, 22);
        }
    } else if (s_mode == OVL_MESSAGE) {
        if (s_rem_sec == 0) {
            ui_overlay_clear();
        } else {
            char mm[12], rbuf[28];
            fmt_mmss(mm, sizeof(mm), s_rem_sec);
            snprintf(rbuf, sizeof(rbuf), "jeszcze %s", mm);
            ui_label_set_text_safe(s_top_right, rbuf);
            lv_obj_align(s_top_right, LV_ALIGN_TOP_RIGHT, -32, 22);
            set_bottom_progress(false, COL_ACCENT_RAW, INK_DARK, s_rem_sec, s_total_sec);
        }
    } else if (s_mode == OVL_PAIRING) {
        if (s_rem_sec == 0) {
            ui_overlay_clear();
        } else {
            char mm[12], rbuf[28];
            fmt_mmss(mm, sizeof(mm), s_rem_sec);
            snprintf(rbuf, sizeof(rbuf), "jeszcze %s", mm);
            ui_label_set_text_safe(s_top_right, rbuf);
            lv_obj_align(s_top_right, LV_ALIGN_TOP_RIGHT, -40, 22);
            set_bottom_progress(true, COL_LINE, COL_ACCENT, s_rem_sec, s_total_sec);
        }
    } else if (s_mode == OVL_MACRO_ALERT) {
        if (s_rem_sec == 0) {
            ui_overlay_clear();
        } else if (s_mal_countdown) {
            if (elapsed >= s_mal_sec) s_mal_sec = 0;
            else                      s_mal_sec -= (uint32_t)elapsed;
            update_macro_countdown_label();
        }
    } else {
        // OVL_ALERT
        if (s_rem_sec == 0) {
            ui_overlay_clear();
        }
    }
}

// ---------------------------------------------------------------- Night Clock

void ui_overlay_show_night(const AssetData* wl_cache, bool preview) {
    (void)preview;
    if (!s_night_root) ui_overlay_init();

    const time_t now = time(NULL);
    if (now >= 1700000000) {
        struct tm t;
        localtime_r(&now, &t);
        char clk[12], dpl[48];
        const bool is12 = (g_ui_cfg.time_fmt_12h != 0);
        if (is12) {
            int h12 = t.tm_hour % 12;
            if (h12 == 0) h12 = 12;
            snprintf(clk, sizeof(clk), "%d:%02d", h12, t.tm_min);
        } else {
            snprintf(clk, sizeof(clk), "%02d:%02d", t.tm_hour, t.tm_min);
        }
        std_fmt_date_pl(dpl, sizeof(dpl), t);

        if (lv_obj_get_style_text_font(s_night_clk, 0) != STD_FONT_168N) {
            lv_obj_set_style_text_font(s_night_clk, STD_FONT_168N, 0);
            lv_obj_set_style_text_letter_space(s_night_clk, -5, 0);
            lv_obj_set_pos(s_night_clk, 44, 42);
        }
        ui_label_set_text_safe(s_night_clk, clk);
        if (s_night_ampm) {
            if (is12) {
                ui_label_set_text_safe(s_night_ampm, (t.tm_hour >= 12) ? "PM" : "AM");
                lv_obj_clear_flag(s_night_ampm, LV_OBJ_FLAG_HIDDEN);
                lv_obj_update_layout(s_night_clk);
                lv_obj_align_to(s_night_ampm, s_night_clk, LV_ALIGN_OUT_RIGHT_BOTTOM, 10, -24);
            } else {
                lv_obj_add_flag(s_night_ampm, LV_OBJ_FLAG_HIDDEN);
            }
        }
        ui_label_set_text_safe(s_night_date, dpl);
    } else {
        if (lv_obj_get_style_text_font(s_night_clk, 0) != STD_FONT_64B) {
            lv_obj_set_style_text_font(s_night_clk, STD_FONT_64B, 0);
            lv_obj_set_style_text_letter_space(s_night_clk, 0, 0);
            lv_obj_set_pos(s_night_clk, 44, 96);
        }
        if (s_night_ampm) lv_obj_add_flag(s_night_ampm, LV_OBJ_FLAG_HIDDEN);
        ui_label_set_text_safe(s_night_clk, "--:--");
        ui_label_set_text_safe(s_night_date, "");
    }

    int slots[2] = {-1, -1};
    int n = 0;
    for (int k = 0; k < g_ui_cfg.night_sym_count && k < 2 && n < 2; k++) {
        if (!g_ui_cfg.night_syms[k][0]) continue;
        for (int i = 0; i < g_ui_cfg.wl_count; i++) {
            if (strcasecmp(g_ui_cfg.wl[i].symbol, g_ui_cfg.night_syms[k]) == 0) {
                if (n == 0 || slots[0] != i) slots[n++] = i;
                break;
            }
        }
    }
    if (n == 0 && g_ui_cfg.wl_count > 0) slots[n++] = 0;

    for (int k = 0; k < 2; k++) {
        if (k < n) {
            const int idx = slots[k];
            lv_obj_clear_flag(s_night_box[k], LV_OBJ_FLAG_HIDDEN);
            ui_label_set_text_safe(s_night_sym[k], g_ui_cfg.wl[idx].symbol);
            const bool has_q = wl_cache && wl_cache[idx].valid &&
                               wl_cache[idx].price > 0.0f && isfinite(wl_cache[idx].price);
            if (has_q) {
                char pbuf[24];
                std_fmt_price(pbuf, sizeof(pbuf), wl_cache[idx].price);
                ui_label_set_text_safe(s_night_prc[k], pbuf);
            } else {
                ui_label_set_text_safe(s_night_prc[k], STD_EMDASH);
            }
        } else {
            lv_obj_add_flag(s_night_box[k], LV_OBJ_FLAG_HIDDEN);
        }
    }

    s_night_active = true;
    std_chrome_set_prog_visible(false);
    lv_obj_clear_flag(s_night_root, LV_OBJ_FLAG_HIDDEN);
    if (s_mode == OVL_NONE) lv_obj_move_foreground(s_night_root);
}

void ui_overlay_clear_night() {
    s_night_active = false;
    if (s_night_root) lv_obj_add_flag(s_night_root, LV_OBJ_FLAG_HIDDEN);
    restore_std_chrome_if_idle();
}

bool ui_overlay_night_is_active() {
    return s_night_active;
}
