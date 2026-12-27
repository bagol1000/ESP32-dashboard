#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <time.h>
#include "ui_overlay.h"
#include "ui_common.h"

// ST7701-safe overlays on lv_layer_top(): pure LV_OPA_COVER, 2 px borders/accents,
// >= 14 px SemiBold/Medium text, and digit-only font_light_64 for MM / SS with drawn colon dots.

enum OverlayMode : uint8_t {
    OVL_NONE     = 0,
    OVL_MESSAGE  = 1,
    OVL_POMODORO = 2,
    OVL_ALERT    = 3
};

static const lv_coord_t CARD_W  = 660;
static const lv_coord_t CARD_H  = 226;
static const lv_coord_t PROG_W  = 600;
static const lv_coord_t PROG_H  = 6;

static lv_obj_t* s_root      = NULL;
static lv_obj_t* s_card      = NULL;
static lv_obj_t* s_accent    = NULL;
static UiPill    s_badge     = {NULL, NULL};
static lv_obj_t* s_right     = NULL;
static lv_obj_t* s_msg_lbl   = NULL;
static lv_obj_t* s_sub_lbl   = NULL;
static lv_obj_t* s_pomo_box  = NULL;
static lv_obj_t* s_pomo_mm   = NULL;
static lv_obj_t* s_pomo_ss   = NULL;
static lv_obj_t* s_colon_top = NULL;
static lv_obj_t* s_colon_bot = NULL;
static lv_obj_t* s_pomo_sub  = NULL;
static lv_obj_t* s_prog_trk  = NULL;
static lv_obj_t* s_prog_fill = NULL;

// Standard Night Ambient Clock overlay (full-screen pure black on lv_layer_top)
static lv_obj_t* s_night_root   = NULL;
static lv_obj_t* s_night_hdr    = NULL;
static lv_obj_t* s_night_hh     = NULL;
static lv_obj_t* s_night_mm     = NULL;
static lv_obj_t* s_night_row    = NULL;
static lv_obj_t* s_night_box[2] = {NULL, NULL};
static lv_obj_t* s_night_sym[2] = {NULL, NULL};
static lv_obj_t* s_night_prc[2] = {NULL, NULL};
static lv_obj_t* s_night_pct[2] = {NULL, NULL};
static bool      s_night_active = false;

static OverlayMode   s_mode          = OVL_NONE;
static uint32_t      s_total_sec     = 0;
static uint32_t      s_rem_sec       = 0;
static bool          s_running       = false;
static unsigned long s_last_tick_ms  = 0;

static void fmt_mmss(char* buf, size_t sz, uint32_t sec) {
    unsigned long m = sec / 60UL;
    unsigned long s = sec % 60UL;
    snprintf(buf, sz, "%02lu:%02lu", m, s);
}

static void set_card_accent(uint32_t col) {
    if (s_card)   lv_obj_set_style_border_color(s_card, lv_color_hex(col), 0);
    if (s_accent) ui_set_bg_color_safe(s_accent, col);
    if (s_prog_fill) ui_set_bg_color_safe(s_prog_fill, col);
}

static void update_progress(uint32_t rem, uint32_t total) {
    if (!s_prog_trk || !s_prog_fill) return;
    if (total == 0) {
        lv_obj_add_flag(s_prog_trk, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_prog_fill, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_clear_flag(s_prog_trk, LV_OBJ_FLAG_HIDDEN);
    uint32_t clamped = rem > total ? total : rem;
    lv_coord_t w = (lv_coord_t)((uint64_t)PROG_W * clamped / total);
    if (w > 0) {
        lv_obj_clear_flag(s_prog_fill, LV_OBJ_FLAG_HIDDEN);
        if (lv_obj_get_width(s_prog_fill) != w) lv_obj_set_width(s_prog_fill, w);
    } else {
        lv_obj_add_flag(s_prog_fill, LV_OBJ_FLAG_HIDDEN);
    }
}

static void update_pomodoro_digits() {
    char mb[8], sb[8];
    unsigned long m = s_rem_sec / 60UL;
    unsigned long s = s_rem_sec % 60UL;
    if (m > 999UL) m = 999UL;
    snprintf(mb, sizeof(mb), "%02lu", m);
    snprintf(sb, sizeof(sb), "%02lu", s);
    ui_label_set_text_safe(s_pomo_mm, mb);
    ui_label_set_text_safe(s_pomo_ss, sb);
    update_progress(s_rem_sec, s_total_sec);
}

void ui_overlay_init() {
    if (s_root) return;
    lv_obj_t* top = lv_layer_top();

    // Opaque content-area cover (leaves header 0..31 and bottom dots/9px strip 306..319 visible)
    s_root = ui_panel(top, 0, CONTENT_Y, CONTENT_W, CONTENT_H);
    lv_obj_set_style_bg_color(s_root, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);

    s_card = ui_panel(s_root, (CONTENT_W - CARD_W) / 2, (CONTENT_H - CARD_H) / 2, CARD_W, CARD_H);
    lv_obj_set_style_bg_color(s_card, lv_color_hex(COL_SURFACE), 0);
    lv_obj_set_style_bg_opa(s_card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_card, 12, 0);
    lv_obj_set_style_border_width(s_card, HAIRLINE_H, 0);
    lv_obj_set_style_border_color(s_card, lv_color_hex(COL_EMA), 0);
    lv_obj_set_style_clip_corner(s_card, true, 0);

    s_accent = ui_panel(s_card, 0, 0, CARD_W, HAIRLINE_H);
    lv_obj_set_style_bg_color(s_accent, lv_color_hex(COL_EMA), 0);
    lv_obj_set_style_bg_opa(s_accent, LV_OPA_COVER, 0);

    s_badge = ui_pill_create(s_card, "MESSAGE", COL_EMA, COL_SURFACE_HI, FONT_LABEL, 9, 2);
    lv_obj_set_pos(s_badge.box, 28, 20);

    s_right = ui_caps_label(s_card, "", COL_LABEL);
    lv_obj_align(s_right, LV_ALIGN_TOP_RIGHT, -28, 24);

    // Message / Alert center text
    s_msg_lbl = ui_label(s_card, "", COL_TEXT, &font_med_22);
    lv_obj_set_width(s_msg_lbl, CARD_W - 64);
    lv_label_set_long_mode(s_msg_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_msg_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_msg_lbl, LV_ALIGN_CENTER, 0, -6);

    s_sub_lbl = ui_label(s_card, "", COL_LABEL, &font_med_18);
    lv_obj_set_width(s_sub_lbl, CARD_W - 64);
    lv_obj_set_style_text_align(s_sub_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_sub_lbl, LV_ALIGN_CENTER, 0, 38);

    // Pomodoro center timer: [MM] [:] [SS] with drawn dots (font_light_64 has digits only)
    s_pomo_box = ui_panel(s_card, 0, 0, 320, 74);
    lv_obj_align(s_pomo_box, LV_ALIGN_CENTER, 0, -10);

    s_pomo_mm = ui_label(s_pomo_box, "25", COL_TEXT, &font_light_64);
    lv_obj_align(s_pomo_mm, LV_ALIGN_RIGHT_MID, -178, 0);

    s_colon_top = ui_panel(s_pomo_box, 156, 22, 7, 7);
    lv_obj_set_style_bg_color(s_colon_top, lv_color_hex(COL_LABEL), 0);
    lv_obj_set_style_bg_opa(s_colon_top, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_colon_top, 2, 0);

    s_colon_bot = ui_panel(s_pomo_box, 156, 45, 7, 7);
    lv_obj_set_style_bg_color(s_colon_bot, lv_color_hex(COL_LABEL), 0);
    lv_obj_set_style_bg_opa(s_colon_bot, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_colon_bot, 2, 0);

    s_pomo_ss = ui_label(s_pomo_box, "00", COL_TEXT, &font_light_64);
    lv_obj_align(s_pomo_ss, LV_ALIGN_LEFT_MID, 178, 0);

    s_pomo_sub = ui_caps_label(s_card, "", COL_LABEL);
    lv_obj_align(s_pomo_sub, LV_ALIGN_CENTER, 0, 46);

    // Bottom progress bar inside card
    s_prog_trk = ui_panel(s_card, (CARD_W - PROG_W) / 2, CARD_H - 26, PROG_W, PROG_H);
    lv_obj_set_style_bg_color(s_prog_trk, lv_color_hex(COL_TRACK), 0);
    lv_obj_set_style_bg_opa(s_prog_trk, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_prog_trk, 3, 0);

    s_prog_fill = ui_panel(s_card, (CARD_W - PROG_W) / 2, CARD_H - 26, PROG_W, PROG_H);
    lv_obj_set_style_bg_color(s_prog_fill, lv_color_hex(COL_EMA), 0);
    lv_obj_set_style_bg_opa(s_prog_fill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_prog_fill, 3, 0);

    // ---- Standard Night Ambient Clock (pure black, minimal) ----
    s_night_root = ui_panel(top, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
    lv_obj_set_style_bg_color(s_night_root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_night_root, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_night_root, LV_OBJ_FLAG_HIDDEN);

    s_night_hdr = ui_caps_label(s_night_root, "NIGHT", 0x6E7681);
    lv_obj_align(s_night_hdr, LV_ALIGN_TOP_MID, 0, 26);

    lv_obj_t* clk = ui_panel(s_night_root, 0, 0, 320, 80);
    lv_obj_align(clk, LV_ALIGN_CENTER, 0, -24);

    s_night_hh = ui_label(clk, "--", 0xE6EDF3, &font_light_64);
    lv_obj_align(s_night_hh, LV_ALIGN_RIGHT_MID, -178, 0);

    lv_obj_t* cd1 = ui_panel(clk, 156, 25, 7, 7);
    lv_obj_set_style_bg_color(cd1, lv_color_hex(0x6E7681), 0);
    lv_obj_set_style_bg_opa(cd1, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(cd1, 2, 0);

    lv_obj_t* cd2 = ui_panel(clk, 156, 48, 7, 7);
    lv_obj_set_style_bg_color(cd2, lv_color_hex(0x6E7681), 0);
    lv_obj_set_style_bg_opa(cd2, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(cd2, 2, 0);

    s_night_mm = ui_label(clk, "--", 0xE6EDF3, &font_light_64);
    lv_obj_align(s_night_mm, LV_ALIGN_LEFT_MID, 178, 0);

    s_night_row = ui_panel(s_night_root, 0, 224, SCREEN_WIDTH, 40);
    lv_obj_set_flex_flow(s_night_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_night_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_night_row, 44, 0);

    for (int i = 0; i < 2; i++) {
        s_night_box[i] = ui_panel(s_night_row, 0, 0, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(s_night_box[i], LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(s_night_box[i], LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(s_night_box[i], 10, 0);
        s_night_sym[i] = ui_label(s_night_box[i], "", 0x8B949E, &font_med_18);
        s_night_prc[i] = ui_label(s_night_box[i], "", 0xE6EDF3, &font_med_18);
        s_night_pct[i] = ui_label(s_night_box[i], "", COL_UP,   &font_med_18);
    }
}

static void show_center_mode(bool pomo) {
    if (pomo) {
        lv_obj_add_flag(s_msg_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_sub_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_pomo_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_pomo_sub, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(s_msg_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(s_sub_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_pomo_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_pomo_sub, LV_OBJ_FLAG_HIDDEN);
    }
}

void ui_overlay_show_message(const char* text, uint32_t duration_sec) {
    if (!s_root) ui_overlay_init();
    s_mode         = OVL_MESSAGE;
    s_total_sec    = duration_sec;
    s_rem_sec      = duration_sec;
    s_running      = (duration_sec > 0);
    s_last_tick_ms = millis();

    show_center_mode(false);
    set_card_accent(COL_EMA);
    ui_pill_set(s_badge, "MESSAGE", COL_EMA, COL_WARN_BG);
    ui_label_set_text_safe(s_msg_lbl, (text && text[0]) ? text : " ");
    ui_label_set_text_safe(s_sub_lbl, "");

    if (duration_sec > 0) {
        char tb[24], mm[12];
        fmt_mmss(mm, sizeof(mm), duration_sec);
        snprintf(tb, sizeof(tb), "%s LEFT", mm);
        ui_label_set_text_safe(s_right, tb);
    } else {
        ui_label_set_text_safe(s_right, "PINNED");
    }
    lv_obj_align(s_right, LV_ALIGN_TOP_RIGHT, -28, 24);
    update_progress(s_rem_sec, s_total_sec);

    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_HIDDEN);
}

void ui_overlay_show_pomodoro(const char* label, uint32_t total_sec, uint32_t remaining_sec, bool running) {
    if (!s_root) ui_overlay_init();
    if (total_sec == 0) total_sec = 1500;
    if (remaining_sec > total_sec) remaining_sec = total_sec;

    s_mode         = OVL_POMODORO;
    s_total_sec    = total_sec;
    s_rem_sec      = remaining_sec;
    s_running      = running && (remaining_sec > 0);
    s_last_tick_ms = millis();

    show_center_mode(true);

    const bool done = (remaining_sec == 0);
    const uint32_t accent = done ? COL_UP : running ? COL_EMA : COL_LABEL;
    const uint32_t pill_bg = done ? COL_UP_BG : running ? COL_WARN_BG : COL_SURFACE_HI;
    set_card_accent(accent);

    char bbuf[40];
    if (label && label[0]) snprintf(bbuf, sizeof(bbuf), "POMODORO \xC2\xB7 %s", label);
    else                   snprintf(bbuf, sizeof(bbuf), "POMODORO");
    ui_pill_set(s_badge, bbuf, accent, pill_bg);

    ui_label_set_text_safe(s_right, done ? "DONE!" : running ? "FOCUS" : "PAUSED");
    lv_obj_align(s_right, LV_ALIGN_TOP_RIGHT, -28, 24);

    char sub[32];
    snprintf(sub, sizeof(sub), "%lu MIN SESSION", (unsigned long)((total_sec + 30UL) / 60UL));
    ui_label_set_text_safe(s_pomo_sub, sub);
    lv_obj_align(s_pomo_sub, LV_ALIGN_CENTER, 0, 46);

    update_pomodoro_digits();
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_HIDDEN);
}

void ui_overlay_show_alert(const char* symbol, float change_pct, float price, uint32_t duration_sec) {
    if (!s_root) ui_overlay_init();
    if (duration_sec == 0) duration_sec = 15;

    s_mode         = OVL_ALERT;
    s_total_sec    = duration_sec;
    s_rem_sec      = duration_sec;
    s_running      = true;
    s_last_tick_ms = millis();

    show_center_mode(false);
    const bool up = change_pct >= 0.0f;
    const uint32_t col = up ? COL_UP : COL_DOWN;
    const uint32_t bg  = up ? COL_UP_BG : COL_DOWN_BG;
    set_card_accent(col);
    ui_pill_set(s_badge, "BIG MOVER ALERT", col, bg);

    char cbuf[16], pbuf[20], main_txt[48], sub_txt[48];
    ui_fmt_change(cbuf, sizeof(cbuf), change_pct);
    snprintf(main_txt, sizeof(main_txt), "%s   %s", (symbol && symbol[0]) ? symbol : "ALERT", cbuf);
    ui_label_set_text_safe(s_msg_lbl, main_txt);

    if (price > 0.0f && isfinite(price)) {
        ui_fmt_price(pbuf, sizeof(pbuf), price);
        snprintf(sub_txt, sizeof(sub_txt), "PRICE  %s", pbuf);
    } else {
        sub_txt[0] = '\0';
    }
    ui_label_set_text_safe(s_sub_lbl, sub_txt);

    char tb[16];
    snprintf(tb, sizeof(tb), "%luS", (unsigned long)duration_sec);
    ui_label_set_text_safe(s_right, tb);
    lv_obj_align(s_right, LV_ALIGN_TOP_RIGHT, -28, 24);

    update_progress(s_rem_sec, s_total_sec);
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_HIDDEN);
}

void ui_overlay_show_macro_alert(const char* title, const char* countdown, const char* detail, uint32_t duration_sec) {
    if (!s_root) ui_overlay_init();
    if (duration_sec == 0) duration_sec = 20;

    s_mode         = OVL_ALERT;
    s_total_sec    = duration_sec;
    s_rem_sec      = duration_sec;
    s_running      = true;
    s_last_tick_ms = millis();

    show_center_mode(false);
    set_card_accent(COL_DOWN);
    ui_pill_set(s_badge, "MACRO DATA ALERT", COL_DOWN, COL_DOWN_BG);

    char main_txt[64];
    snprintf(main_txt, sizeof(main_txt), "%s   %s",
             (countdown && countdown[0]) ? countdown : "SOON",
             (title && title[0]) ? title : "US MACRO RELEASE");
    ui_label_set_text_safe(s_msg_lbl, main_txt);
    ui_label_set_text_safe(s_sub_lbl, (detail && detail[0]) ? detail : "HIGH IMPACT US RELEASE");

    char tb[16];
    snprintf(tb, sizeof(tb), "%luS", (unsigned long)duration_sec);
    ui_label_set_text_safe(s_right, tb);
    lv_obj_align(s_right, LV_ALIGN_TOP_RIGHT, -28, 24);

    update_progress(s_rem_sec, s_total_sec);
    lv_obj_clear_flag(s_root, LV_OBJ_FLAG_HIDDEN);
}

void ui_overlay_clear() {
    s_mode    = OVL_NONE;
    s_running = false;
    s_rem_sec = 0;
    if (s_root) lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
}

bool ui_overlay_is_active() {
    return s_mode != OVL_NONE;
}

uint32_t ui_overlay_remaining_sec() {
    return (s_mode == OVL_NONE) ? 0UL : s_rem_sec;
}

void ui_overlay_tick(unsigned long now_ms) {
    if (s_mode == OVL_NONE || !s_running) return;
    if (now_ms - s_last_tick_ms < 1000UL) return;

    unsigned long elapsed = (now_ms - s_last_tick_ms) / 1000UL;
    s_last_tick_ms += elapsed * 1000UL;

    if (elapsed >= s_rem_sec) s_rem_sec = 0;
    else                      s_rem_sec -= (uint32_t)elapsed;

    if (s_mode == OVL_POMODORO) {
        update_pomodoro_digits();
        if (s_rem_sec == 0) {
            s_running = false;
            set_card_accent(COL_UP);
            ui_pill_set(s_badge, "POMODORO \xC2\xB7 DONE", COL_UP, COL_UP_BG);
            ui_label_set_text_safe(s_right, "DONE!");
            lv_obj_align(s_right, LV_ALIGN_TOP_RIGHT, -28, 24);
        }
    } else {
        if (s_rem_sec == 0) {
            ui_overlay_clear();
        } else {
            char tb[24];
            if (s_mode == OVL_ALERT) {
                snprintf(tb, sizeof(tb), "%luS", (unsigned long)s_rem_sec);
            } else {
                char mm[12];
                fmt_mmss(mm, sizeof(mm), s_rem_sec);
                snprintf(tb, sizeof(tb), "%s LEFT", mm);
            }
            ui_label_set_text_safe(s_right, tb);
            lv_obj_align(s_right, LV_ALIGN_TOP_RIGHT, -28, 24);
            update_progress(s_rem_sec, s_total_sec);
        }
    }
}

void ui_overlay_show_night(const AssetData* wl_cache, bool preview) {
    if (!s_night_root) ui_overlay_init();

    const time_t now = time(NULL);
    char hh[4] = "--", mm[4] = "--", hdr[48];
    if (now >= 1700000000) {
        struct tm t;
        localtime_r(&now, &t);
        snprintf(hh, sizeof(hh), "%02d", t.tm_hour);
        snprintf(mm, sizeof(mm), "%02d", t.tm_min);
        char dbuf[16];
        strftime(dbuf, sizeof(dbuf), "%a %d %b", &t);
        for (char* c = dbuf; *c; c++) if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 32);
        snprintf(hdr, sizeof(hdr), "%s  \xC2\xB7  %s", preview ? "NIGHT PREVIEW" : "NIGHT", dbuf);
    } else {
        snprintf(hdr, sizeof(hdr), "%s", preview ? "NIGHT PREVIEW" : "NIGHT");
    }
    ui_label_set_text_safe(s_night_hdr, hdr);
    lv_obj_align(s_night_hdr, LV_ALIGN_TOP_MID, 0, 26);
    ui_label_set_text_safe(s_night_hh, hh);
    ui_label_set_text_safe(s_night_mm, mm);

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
                char pbuf[16], cbuf[16];
                ui_fmt_price(pbuf, sizeof(pbuf), wl_cache[idx].price);
                const float pct = isfinite(wl_cache[idx].change_pct) ? wl_cache[idx].change_pct : 0.0f;
                ui_fmt_change(cbuf, sizeof(cbuf), pct);
                ui_label_set_text_safe(s_night_prc[k], pbuf);
                ui_label_set_text_safe(s_night_pct[k], cbuf);
                ui_set_change_color(s_night_pct[k], pct);
            } else {
                ui_label_set_text_safe(s_night_prc[k], "--");
                ui_label_set_text_safe(s_night_pct[k], "");
            }
        } else {
            lv_obj_add_flag(s_night_box[k], LV_OBJ_FLAG_HIDDEN);
        }
    }

    s_night_active = true;
    lv_obj_clear_flag(s_night_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_night_root);
}

void ui_overlay_clear_night() {
    s_night_active = false;
    if (s_night_root) lv_obj_add_flag(s_night_root, LV_OBJ_FLAG_HIDDEN);
}

bool ui_overlay_night_is_active() {
    return s_night_active;
}
