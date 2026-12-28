#include <Arduino.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <time.h>
#include "ui_poster.h"
#include "fb_kit.h"
#include "ui_common.h"
#include "ui_overlay.h"
#include "fetch_candles.h"
#include "market_hours.h"

enum PosterMode : uint8_t {
    PMODE_NONE          = 0,
    PMODE_WATCHLIST     = 1,
    PMODE_HERO          = 2,
    PMODE_MACRO         = 3,
    PMODE_CALENDAR      = 4,
    PMODE_MOVERS        = 5,
    PMODE_HEATMAP       = 6,
    PMODE_CANDLES       = 7,
    PMODE_CANDLES_WAIT  = 8,
    PMODE_OVL_MESSAGE   = 9,
    PMODE_OVL_POMODORO  = 10,
    PMODE_OVL_ALERT     = 11,
    PMODE_NIGHT         = 12,
    PMODE_PULSE         = 13,
    PMODE_OVL_MACRO     = 14,
    PMODE_EARNINGS      = 15,
    PMODE_PORTFOLIO     = 16,
    PMODE_NEWS          = 17
};

static lv_obj_t*    s_poster_scr   = NULL;
static lv_timer_t*  s_poster_timer = NULL;
static bool         s_fb_ready     = false;
static bool         s_active       = false;
static PosterMode   s_mode         = PMODE_NONE;
static uint32_t     s_t_enter      = 0;
static uint32_t     s_slot_ms      = 15000;
static bool         s_rot_active   = true;
static bool         s_timer_paused = false;

// Overlay tracking
static uint32_t     s_ovl_total_ms      = 0;
static uint32_t     s_ovl_start_left_ms = 0;
static bool         s_ovl_expired       = false;
static bool         s_resync_needed     = false;
static fb_pomo_t    s_pomo_state        = POMO_FOCUS;
static uint32_t     s_pomo_last_min     = 0;
static char         s_pomo_label[32]    = "FOCUS";
static char         s_pomo_info[40]     = "";

// Static buffers (never on task stack, as required by spec).
static fbw_item_t    s_wl_items[WL_MAX];
static int           s_wl_vis = 0;
static bool          s_wl_had_quote[WL_MAX] = {false};
static unsigned long s_wl_flash_ms[WL_MAX]  = {0};
static float         s_hero_spark[CANDLE_MAX];
static char          s_hero_tape[512];
static char          s_hero_price[16] = "";
static char          s_hero_pct[16]   = "";
static AssetData     s_sort_tmp[ALL_STOCK_MAX];
static fb_stock_t    s_hm_items[28];
static fb_chart_t    s_chart_tmp;
static fb_night_item_t s_night_items[2];
static int           s_night_wl_idx[2] = {-1, -1};
static int           s_night_cnt       = 0;
static fb_pulse_item_t s_pulse_items[PULSE_SLOTS];
static fb_earn_item_t  s_earn_items[6];
static fb_port_t       s_port_tmp;
static fb_news_item_t  s_news_items[4];

static bool is_overlay_mode(PosterMode m) {
    return m == PMODE_OVL_MESSAGE || m == PMODE_OVL_POMODORO ||
           m == PMODE_OVL_ALERT || m == PMODE_OVL_MACRO;
}

static void release_aux_buffers() {
    if (!s_fb_ready) return;
    fb_plakat_end();
    poster_end();
}

// Adaptive tick period per poster mode: all animations are time-based (ms), so slower
// periods keep identical visual tempo while cutting PSRAM flush traffic on ST7701 RGB DMA.
static uint32_t poster_period_for_mode() {
    switch (s_mode) {
        case PMODE_OVL_ALERT:
            return 66;    // 310x240 strip: 15 fps (~2x lower PSRAM load; spec allows 50+ ms)
        case PMODE_OVL_MACRO:
            return 100;   // Macro pre-event alert countdown bar: 10 fps
        case PMODE_OVL_POMODORO:
            if (s_pomo_state == POMO_PAUSED) return 66;   // 820x56 tape (30 px/s -> 2 px/step)
            if (s_pomo_state == POMO_DONE)   return 150;  // 5-block chase steps every 833 ms
            return 100;                                   // FOCUS: digits 1x/s, paper ~1 px/1.8 s
        case PMODE_OVL_MESSAGE:
            return (s_ovl_total_ms == 0) ? 66 : 100;      // PINNED tape 66 ms, timed countdown 100 ms
        case PMODE_HERO:
        case PMODE_MACRO:
            return 66;    // Hero 820x36 tape / Macro VIX + F&G wave: 15 fps
        case PMODE_NIGHT:
            return 500;   // Night clock: colon pulses 1x/s, minimal PSRAM load
        default:
            return 50;    // Watchlist, Calendar, Movers, Heatmap, Candles: 20 fps
    }
}

static void poster_timer_cb(lv_timer_t* /*t*/) {
    if (!s_active || s_timer_paused) return;
    const uint32_t elaps    = lv_tick_elaps(s_t_enter);
    const uint32_t eff_slot = s_rot_active ? s_slot_ms : 0x7FFFFFFFUL;

    switch (s_mode) {
        case PMODE_WATCHLIST:
            fb_watch_tick(elaps, eff_slot);
            break;
        case PMODE_HERO:
            poster_hero_tick(elaps, eff_slot);
            break;
        case PMODE_MACRO:
            fb_macro_tick(elaps, eff_slot);
            break;
        case PMODE_CALENDAR:
            fb_calendar_tick(elaps, eff_slot);
            break;
        case PMODE_MOVERS:
            fb_movers_tick(elaps, eff_slot);
            break;
        case PMODE_HEATMAP:
            fb_heatmap_tick(elaps, eff_slot);
            break;
        case PMODE_CANDLES:
            fb_candles_tick(elaps, eff_slot);
            break;
        case PMODE_CANDLES_WAIT:
            k_footer_tick(elaps);
            break;
        case PMODE_OVL_MESSAGE:
            if (s_ovl_total_ms == 0) {
                fb_message_tick(elaps, 0);
            } else if (elaps >= s_ovl_total_ms) {
                fb_message_tick(elaps, 0);
                s_ovl_expired = true;
            } else {
                fb_message_tick(elaps, s_ovl_total_ms - elaps);
            }
            break;
        case PMODE_OVL_POMODORO:
            if (s_pomo_state == POMO_FOCUS) {
                if (elaps >= s_ovl_start_left_ms) {
                    s_pomo_state        = POMO_DONE;
                    s_ovl_start_left_ms = 0;
                    s_t_enter           = lv_tick_get();
                    fb_plakat_end();
                    fb_pomodoro(s_pomo_label, s_pomo_info, POMO_DONE, 0, s_ovl_total_ms);
                    if (s_poster_timer) {
                        lv_timer_set_period(s_poster_timer, poster_period_for_mode());
                        lv_timer_reset(s_poster_timer);
                    }
                    s_resync_needed = true;
                } else {
                    const uint32_t left_ms  = s_ovl_start_left_ms - elaps;
                    const uint32_t left_min = ((left_ms + 999UL) / 1000UL) / 60UL;
                    fb_pomodoro_tick(elaps, left_ms);
                    if (left_min != s_pomo_last_min) {
                        s_pomo_last_min = left_min;
                        s_resync_needed = true;   // multi-digit 300 px rollover -> quiet GDMA lock
                    }
                }
            } else {
                fb_pomodoro_tick(elaps, s_ovl_start_left_ms);
            }
            break;
        case PMODE_OVL_ALERT:
            poster_alert_tick(elaps, s_ovl_total_ms);
            if (s_ovl_total_ms > 0 && elaps >= s_ovl_total_ms) {
                s_ovl_expired = true;
            }
            break;
        case PMODE_OVL_MACRO:
            if (elaps >= s_ovl_total_ms) {
                fb_macro_alert_tick(elaps, 0);
                s_ovl_expired = true;
            } else {
                fb_macro_alert_tick(elaps, s_ovl_total_ms - elaps);
            }
            break;
        case PMODE_NIGHT:
            fb_night_tick(elaps);
            break;
        case PMODE_PULSE:
            fb_pulse_tick(elaps, eff_slot);
            break;
        case PMODE_EARNINGS:
            fb_earnings_tick(elaps, eff_slot);
            break;
        case PMODE_PORTFOLIO:
            fb_portfolio_tick(elaps, eff_slot);
            break;
        case PMODE_NEWS:
            fb_news_tick(elaps, eff_slot);
            break;
        default:
            break;
    }
}

static void ensure_init() {
    if (s_fb_ready) return;
    ui_poster_apply_theme();
    s_poster_scr = lv_obj_create(NULL);
    lv_obj_clear_flag(s_poster_scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(s_poster_scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_poster_scr, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_poster_scr, 0, 0);
    lv_obj_set_style_pad_all(s_poster_scr, 0, 0);
    fb_init(s_poster_scr);   // called once on first use of poster mode
    s_poster_timer = lv_timer_create(poster_timer_cb, 50, NULL);
    lv_timer_pause(s_poster_timer);
    s_fb_ready = true;
    if (DBG) Serial.printf("[Poster] fb_init done, psram=%dKB\n", ESP.getFreePsram() / 1024);
}

static void activate_poster(PosterMode mode) {
    s_active = true;
    s_mode   = mode;
    if (lv_scr_act() != s_poster_scr) {
        lv_scr_load(s_poster_scr);   // hard cut, no slide
    }
    if (s_poster_timer) {
        lv_timer_set_period(s_poster_timer, poster_period_for_mode());
        lv_timer_reset(s_poster_timer);   // let full-screen Frame 1 flush complete before first tick
        if (!s_timer_paused) lv_timer_resume(s_poster_timer);
    }
}

int ui_poster_watchlist_visible_count() {
    int cnt = (int)g_ui_cfg.wl_count;
    if (cnt < 0) cnt = 0;
    if (cnt > WL_MAX) cnt = WL_MAX;
    const int dens = (int)g_ui_cfg.wl_density;
    return (dens > 0 && dens < cnt) ? dens : cnt;
}

bool ui_poster_is_screen_supported(ScreenIndex idx) {
    // PC Monitor uses its own standalone neon LVGL layout identically in both Standard and Poster styles.
    return idx < SCR_COUNT && idx != SCR_PC_MONITOR;
}

bool ui_poster_is_active() {
    return s_active;
}

bool ui_poster_take_resync_needed() {
    if (!s_resync_needed) return false;
    s_resync_needed = false;
    return true;
}

void ui_poster_leave() {
    if (s_poster_timer) lv_timer_pause(s_poster_timer);
    release_aux_buffers();
    s_active        = false;
    s_mode          = PMODE_NONE;
    s_ovl_expired   = false;
    s_resync_needed = false;
    ui_set_chrome_visible(true);
}

void ui_poster_apply_theme() {
    fb_kit_set_theme(g_ui_cfg.theme, g_ui_cfg.custom_up, g_ui_cfg.custom_down, g_ui_cfg.custom_accent);
}

void ui_poster_reset_timer() {
    if (s_poster_timer) lv_timer_reset(s_poster_timer);
}

void ui_poster_set_timer_paused(bool paused) {
    s_timer_paused = paused;
    if (!s_poster_timer) return;
    if (!s_active || s_timer_paused) lv_timer_pause(s_poster_timer);
    else                             lv_timer_resume(s_poster_timer);
}

void ui_poster_set_rotation_active(bool rot_active, uint32_t slot_ms) {
    s_rot_active = rot_active;
    s_slot_ms    = (slot_ms >= 1000U) ? slot_ms : 1000U;
}

// ---------------------------------------------------------------- helpers

static void fill_clock_date(char* clock_out, size_t csz, char* date_out, size_t dsz) {
    const time_t now = time(NULL);
    if (now >= 1700000000) {
        struct tm t;
        localtime_r(&now, &t);
        if (clock_out && csz) snprintf(clock_out, csz, "%02d:%02d", t.tm_hour, t.tm_min);
        if (date_out && dsz) {
            strftime(date_out, dsz, "%a %d %b", &t);
            for (char* c = date_out; *c; c++) {
                if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 32);
            }
        }
    } else {
        if (clock_out && csz) snprintf(clock_out, csz, "--:--");
        if (date_out && dsz)  date_out[0] = '\0';
    }
}

static void build_meta(ScreenIndex scr, fb_status_t status, fb_meta_t& m) {
    memset(&m, 0, sizeof(m));
    fill_clock_date(m.clock, sizeof(m.clock), m.date, sizeof(m.date));

    uint8_t pages = 0;
    uint8_t page  = 1;
    const uint16_t eff_mask = (uint16_t)((app_config_active_mask(g_ui_cfg) & (uint16_t)~g_ui_skip_mask) | (1U << (int)scr));
    for (int i = 0; i < SCR_COUNT; i++) {
        if ((eff_mask & (1U << i)) == 0) continue;
        pages++;
        if (i == (int)scr) page = pages;
    }
    if (pages == 0) pages = 1;
    if (page > pages) page = pages;

    m.page   = page;
    m.pages  = pages;
    m.status = status;
}

static void sanitize_symbol(const char* src, char* dst, size_t sz, bool strict_anton82 = false) {
    if (!dst || sz == 0) return;
    size_t k = 0;
    if (src) {
        if (src[0] == '^') src++;   // '^' (0x5E) is outside poster ASCII 0x20..0x5A range
        for (; *src && k + 1 < sz; src++) {
            unsigned char ch = (unsigned char)toupper((unsigned char)*src);
            if (strict_anton82) {
                const bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '.';
                if (ok) dst[k++] = (char)ch;
            } else if (ch >= 0x20 && ch <= 0x5A) {
                dst[k++] = (char)ch;
            }
        }
    }
    dst[k] = '\0';
}

static void upper_ascii(const char* src, char* dst, size_t sz) {
    if (!dst || sz == 0) return;
    size_t k = 0;
    if (src) {
        for (; *src && k + 1 < sz; src++) {
            unsigned char ch = (unsigned char)toupper((unsigned char)*src);
            if (ch >= 0x20 && ch <= 0x5A) dst[k++] = (char)ch;
            else if (ch == 0x5F)          dst[k++] = ' ';
        }
    }
    dst[k] = '\0';
}

// UTF-8 uppercase with Polish diacritics (Ą Ć Ę Ł Ń Ó Ś Ź Ż) and em/en-dash -> '-' for fb_message().
static void upper_pl_utf8(const char* src, char* dst, size_t sz) {
    if (!dst || sz == 0) return;
    size_t k = 0;
    if (src) {
        const unsigned char* p = (const unsigned char*)src;
        while (*p && k + 1 < sz) {
            if (*p < 0x80) {
                unsigned char ch = *p++;
                if (ch >= 'a' && ch <= 'z') ch = (unsigned char)(ch - 32);
                if (ch == '\n' || ch == '\r' || ch == '\t') ch = ' ';
                if (ch >= 0x20 && ch <= 0x5A) dst[k++] = (char)ch;
                else if (ch == 0x5F)          dst[k++] = ' ';
            } else if ((p[0] == 0xC3 || p[0] == 0xC4 || p[0] == 0xC5) && p[1] != 0) {
                unsigned char b0 = p[0], b1 = p[1];
                p += 2;
                // Polish lowercase -> uppercase
                if      (b0 == 0xC4 && b1 == 0x85) { b1 = 0x84; } // ą -> Ą
                else if (b0 == 0xC4 && b1 == 0x87) { b1 = 0x86; } // ć -> Ć
                else if (b0 == 0xC4 && b1 == 0x99) { b1 = 0x98; } // ę -> Ę
                else if (b0 == 0xC5 && b1 == 0x82) { b1 = 0x81; } // ł -> Ł
                else if (b0 == 0xC5 && b1 == 0x84) { b1 = 0x83; } // ń -> Ń
                else if (b0 == 0xC3 && b1 == 0xB3) { b1 = 0x93; } // ó -> Ó
                else if (b0 == 0xC5 && b1 == 0x9B) { b1 = 0x9A; } // ś -> Ś
                else if (b0 == 0xC5 && b1 == 0xBA) { b1 = 0xB9; } // ź -> Ź
                else if (b0 == 0xC5 && b1 == 0xBC) { b1 = 0xBB; } // ż -> Ż

                const bool is_pl_upper =
                    (b0 == 0xC3 && b1 == 0x93) ||
                    (b0 == 0xC4 && (b1 == 0x84 || b1 == 0x86 || b1 == 0x98)) ||
                    (b0 == 0xC5 && (b1 == 0x81 || b1 == 0x83 || b1 == 0x9A || b1 == 0xB9 || b1 == 0xBB));
                if (is_pl_upper && k + 2 < sz) {
                    dst[k++] = (char)b0;
                    dst[k++] = (char)b1;
                }
            } else if (p[0] == 0xE2 && p[1] != 0 && p[2] != 0) {
                if (p[1] == 0x80 && (p[2] == 0x93 || p[2] == 0x94)) {
                    // en-dash / em-dash -> ASCII '-' (line-break trigger when surrounded by spaces)
                    dst[k++] = '-';
                } else if (p[1] == 0x88 && p[2] == 0x92 && k + 3 < sz) {
                    // U+2212 minus
                    dst[k++] = (char)p[0]; dst[k++] = (char)p[1]; dst[k++] = (char)p[2];
                }
                p += 3;
            } else {
                // Skip unsupported multi-byte sequence
                p++;
                while ((*p & 0xC0) == 0x80) p++;
            }
        }
    }
    dst[k] = '\0';
}

static const char* poster_currency(Market m) {
    switch (m) {
        case MKT_PL: return "PLN";
        case MKT_EU: return "EUR";
        default:     return "USD";
    }
}

static void fmt_axis_short(char* buf, size_t sz, float v) {
    const float av = fabsf(v);
    if (av >= 1000.0f) {
        const long iv  = lroundf(v);
        const long aiv = labs(iv);
        if (aiv >= 1000000L) snprintf(buf, sz, "%.1fM", (double)(v / 1000000.0f));
        else                 snprintf(buf, sz, "%s%ld,%03ld", iv < 0 ? "-" : "", aiv / 1000, aiv % 1000);
    } else if (av < 1.0f) {
        snprintf(buf, sz, "%.4f", (double)v);
    } else {
        snprintf(buf, sz, "%.2f", (double)v);
    }
}

static float nice_step_poster(float span, int target) {
    if (span <= 0.0f || target < 1) return 1.0f;
    const float raw  = span / (float)target;
    const float mag  = powf(10.0f, floorf(log10f(raw)));
    const float norm = raw / mag;
    const float step = (norm <= 1.5f) ? 1.0f : (norm <= 3.0f) ? 2.0f : (norm <= 7.0f) ? 5.0f : 10.0f;
    return step * mag;
}

static void fmt_span_poster(char* buf, size_t sz, unsigned long span_sec) {
    if (span_sec < 3600UL) {
        unsigned long m = (span_sec + 30UL) / 60UL;
        if (m < 1UL) m = 1UL;
        snprintf(buf, sz, "%luM", m);
    } else if (span_sec < 86400UL) {
        unsigned long h = (span_sec + 1800UL) / 3600UL;
        snprintf(buf, sz, "%luH", h);
    } else {
        unsigned long d = (span_sec + 43200UL) / 86400UL;
        snprintf(buf, sz, "%luD", d);
    }
}

static int compute_rsi14_poster(const Candle* k, int count) {
    if (!k || count < 15) return -1;
    float gain = 0.0f, loss = 0.0f;
    for (int i = 1; i <= 14; i++) {
        const float d = k[i].c - k[i - 1].c;
        if (d > 0.0f) gain += d;
        else if (d < 0.0f) loss -= d;
    }
    float avg_gain = gain / 14.0f;
    float avg_loss = loss / 14.0f;
    for (int i = 15; i < count; i++) {
        const float d = k[i].c - k[i - 1].c;
        const float g = (d > 0.0f) ? d : 0.0f;
        const float l = (d < 0.0f) ? -d : 0.0f;
        avg_gain = (avg_gain * 13.0f + g) / 14.0f;
        avg_loss = (avg_loss * 13.0f + l) / 14.0f;
    }
    if (avg_gain == 0.0f && avg_loss == 0.0f) return 50;
    if (avg_loss == 0.0f) return 100;
    return (int)lroundf(100.0f - (100.0f / (1.0f + avg_gain / avg_loss)));
}

static float daily_abs_diff_poster(float price, float pct) {
    if (!isfinite(price) || !isfinite(pct) || price <= 0.0f) return 0.0f;
    const float denom = 100.0f + pct;
    if (denom <= 1e-3f) return 0.0f;
    return price * pct / denom;
}

// ---------------------------------------------------------------- 1. WATCHLIST (2..8 + 1x1 HERO)

static void fill_candles_norm(const CandleSeries* s, fbw_item_t& it) {
    if (!s || !s->valid || s->count < 2) {
        it.n = 2;
        it.o[0] = it.h[0] = it.l[0] = it.c[0] = 128;
        it.o[1] = it.h[1] = it.l[1] = it.c[1] = 128;
        return;
    }
    const int n = (s->count > 64) ? 64 : s->count;
    it.n = (uint8_t)n;

    float lo = s->k[0].l;
    float hi = s->k[0].h;
    for (int i = 0; i < n; i++) {
        if (s->k[i].l < lo) lo = s->k[i].l;
        if (s->k[i].h > hi) hi = s->k[i].h;
    }
    const float span = hi - lo;
    if (!(span > 1e-9f) || !isfinite(span)) {
        for (int i = 0; i < n; i++) it.o[i] = it.h[i] = it.l[i] = it.c[i] = 128;
        return;
    }

    auto norm = [&](float v) -> uint8_t {
        float r = (v - lo) * 255.0f / span;
        if (r < 0.0f) r = 0.0f;
        if (r > 255.0f) r = 255.0f;
        return (uint8_t)lroundf(r);
    };
    for (int i = 0; i < n; i++) {
        it.o[i] = norm(s->k[i].o);
        it.h[i] = norm(s->k[i].h);
        it.l[i] = norm(s->k[i].l);
        it.c[i] = norm(s->k[i].c);
    }
}

static void build_hero_tape(const AssetData* wl_cache, const AssetData* nasdaq_cache, int nasdaq_count) {
    s_hero_tape[0] = '\0';
    size_t pos = 0;
    int added = 0;

    auto append_asset = [&](const char* sym_raw, float price, float pct) {
        if (added >= 8 || pos + 48 >= sizeof(s_hero_tape)) return;
        char sym[12], pbuf[16];
        sanitize_symbol(sym_raw, sym, sizeof(sym));
        if (!sym[0]) return;
        ui_fmt_price(pbuf, sizeof(pbuf), price);
        const bool neg = (pct < 0.0f);
        const char* sgn = neg ? "\xE2\x88\x92" : "+";
        int w = snprintf(s_hero_tape + pos, sizeof(s_hero_tape) - pos,
                         "%s %s %s%.2f%%   /   ", sym, pbuf, sgn, (double)fabsf(pct));
        if (w > 0 && (size_t)w < sizeof(s_hero_tape) - pos) {
            pos += (size_t)w;
            added++;
        }
    };

    // 1) Remaining watchlist items (indices 1..wl_count-1)
    for (int i = 1; i < g_ui_cfg.wl_count && added < 6; i++) {
        if (wl_cache && wl_cache[i].valid && wl_cache[i].price > 0.0f && isfinite(wl_cache[i].price)) {
            append_asset(g_ui_cfg.wl[i].symbol, wl_cache[i].price,
                         isfinite(wl_cache[i].change_pct) ? wl_cache[i].change_pct : 0.0f);
        }
    }

    // 2) Pad up to at least 4 tape items from NASDAQ movers pool if needed
    if (added < 4 && nasdaq_cache && nasdaq_count > 0) {
        for (int i = 0; i < nasdaq_count && added < 6; i++) {
            const AssetData& a = nasdaq_cache[i];
            if (!a.valid || !(a.price > 0.0f) || !isfinite(a.price)) continue;
            if (g_ui_cfg.wl_count > 0 && strcmp(a.symbol, g_ui_cfg.wl[0].symbol) == 0) continue;
            bool dup = false;
            for (int j = 1; j < g_ui_cfg.wl_count; j++) {
                if (strcmp(a.symbol, g_ui_cfg.wl[j].symbol) == 0) { dup = true; break; }
            }
            if (dup) continue;
            append_asset(a.symbol, a.price, isfinite(a.change_pct) ? a.change_pct : 0.0f);
        }
    }

    // 3) Fallback before first quotes arrive
    if (added == 0) {
        snprintf(s_hero_tape, sizeof(s_hero_tape),
                 "FINBOARD LIVE   /   WATCHLIST   /   MARKETS   /   ");
    }
}

static void show_hero_1x1(const AssetData* wl_cache, const bool* series_valid,
                          const AssetData* nasdaq_cache, int nasdaq_count,
                          CandleSeries& scratch, fb_status_t status,
                          uint32_t slot_ms, bool rot_active, bool reset_progress) {
    ensure_init();
    if (s_mode != PMODE_HERO) {
        release_aux_buffers();
    }

    const WlEntry& e = g_ui_cfg.wl[0];
    fb_meta_t meta;
    build_meta(SCR_WATCHLIST, status, meta);

    char ticker[12], price[16], pct[16], page[12];
    sanitize_symbol(e.symbol, ticker, sizeof(ticker), true);
    if (!ticker[0]) strcpy(ticker, "ASSET");

    const bool has_q = wl_cache && wl_cache[0].valid &&
                       wl_cache[0].price > 0.0f && isfinite(wl_cache[0].price);
    s_wl_had_quote[0] = has_q;
    if (has_q) {
        ui_fmt_price(price, sizeof(price), wl_cache[0].price);
        const float p = isfinite(wl_cache[0].change_pct) ? wl_cache[0].change_pct : 0.0f;
        if (fabsf(p) >= 100.0f) snprintf(pct, sizeof(pct), "%+.1f", (double)p);
        else                    snprintf(pct, sizeof(pct), "%+.2f", (double)p);
    } else {
        price[0] = '\0';        // fb_anton_50 has only digits/comma/dot (no '-')
        strcpy(pct, "+0.00");
    }
    snprintf(s_hero_price, sizeof(s_hero_price), "%s", price);
    snprintf(s_hero_pct,   sizeof(s_hero_pct),   "%s", pct);
    snprintf(page, sizeof(page), "%d/%d", meta.page, meta.pages);

    int spark_n = 2;
    s_hero_spark[0] = 0.5f;
    s_hero_spark[1] = 0.5f;
    if (series_valid && series_valid[0] && get_cached_candles(0, scratch) &&
        scratch.valid && scratch.count >= 2 &&
        strcmp(scratch.symbol, e.symbol) == 0 &&
        strcmp(scratch.interval, g_ui_cfg.interval) == 0) {
        const int n = (scratch.count > CANDLE_MAX) ? CANDLE_MAX : scratch.count;
        float lo = scratch.k[0].c, hi = scratch.k[0].c;
        for (int i = 1; i < n; i++) {
            if (scratch.k[i].c < lo) lo = scratch.k[i].c;
            if (scratch.k[i].c > hi) hi = scratch.k[i].c;
        }
        const float span = hi - lo;
        spark_n = n;
        for (int i = 0; i < n; i++) {
            if (span > 1e-9f && isfinite(span)) {
                float v = (scratch.k[i].c - lo) / span;
                if (v < 0.0f) v = 0.0f;
                if (v > 1.0f) v = 1.0f;
                s_hero_spark[i] = v;
            } else {
                s_hero_spark[i] = 0.5f;
            }
        }
    }

    build_hero_tape(wl_cache, nasdaq_cache, nasdaq_count);

    hero_t h;
    h.hhmm   = meta.clock;
    h.date   = meta.date;
    h.ticker = ticker;
    h.price  = price;
    h.cur    = poster_currency((Market)e.market);
    h.pct    = pct;
    h.status = k_status(status, NULL);
    h.page   = page;
    h.spark  = s_hero_spark;
    h.n      = spark_n;
    h.tape   = s_hero_tape;

    s_wl_vis     = 1;
    s_slot_ms    = (slot_ms >= 1000U) ? slot_ms : 1000U;
    s_rot_active = rot_active;

    const bool entering = (!s_active || s_mode != PMODE_HERO || reset_progress);
    ui_set_chrome_visible(false);
    poster_hero(&h);

    if (entering) {
        s_t_enter = lv_tick_get();
        memset(s_wl_flash_ms, 0, sizeof(s_wl_flash_ms));
    } else {
        const uint32_t elaps = lv_tick_elaps(s_t_enter);
        poster_hero_tick(elaps, s_rot_active ? s_slot_ms : 0x7FFFFFFFUL);
    }

    activate_poster(PMODE_HERO);
}

void ui_poster_show_watchlist(const AssetData* wl_cache, const bool* series_valid,
                              const AssetData* nasdaq_cache, int nasdaq_count,
                              CandleSeries& scratch, fb_status_t status,
                              uint32_t slot_ms, bool rot_active, bool reset_progress) {
    const int vis = ui_poster_watchlist_visible_count();
    if (vis <= 0 || g_ui_cfg.wl_count == 0) return;

    if (vis == 1) {
        show_hero_1x1(wl_cache, series_valid, nasdaq_cache, nasdaq_count,
                      scratch, status, slot_ms, rot_active, reset_progress);
        return;
    }

    ensure_init();
    if (s_mode != PMODE_WATCHLIST) {
        release_aux_buffers();
    }

    const time_t now_utc = time(NULL);
    for (int i = 0; i < vis; i++) {
        fbw_item_t& it = s_wl_items[i];
        memset(&it, 0, sizeof(it));
        const WlEntry& e = g_ui_cfg.wl[i];
        sanitize_symbol(e.symbol, it.sym, sizeof(it.sym));
        snprintf(it.cur, sizeof(it.cur), "%s", poster_currency((Market)e.market));

        const bool has_q = wl_cache && wl_cache[i].valid &&
                           wl_cache[i].price > 0.0f && isfinite(wl_cache[i].price);
        s_wl_had_quote[i] = has_q;
        if (has_q) {
            ui_fmt_price(it.price, sizeof(it.price), wl_cache[i].price);
            const float pct = isfinite(wl_cache[i].change_pct) ? wl_cache[i].change_pct : 0.0f;
            snprintf(it.pct, sizeof(it.pct), "%+.2f", (double)pct);
            const MarketSession ms = market_session((Market)e.market, now_utc);
            it.sess = (ms == SES_OPEN) ? FBW_OPEN : (ms == SES_CLOSED) ? FBW_SHUT : FBW_EXT;
        } else {
            strcpy(it.price, "--");
            strcpy(it.pct, "--");
            it.sess = FBW_SHUT;
        }

        bool has_s = false;
        if (series_valid && series_valid[i] && get_cached_candles(i, scratch)) {
            if (strcmp(scratch.symbol, e.symbol) == 0 &&
                strcmp(scratch.interval, g_ui_cfg.interval) == 0) {
                has_s = true;
            }
        }
        fill_candles_norm(has_s ? &scratch : NULL, it);
    }
    s_wl_vis = vis;

    fb_meta_t meta;
    build_meta(SCR_WATCHLIST, status, meta);

    fbw_style_t style;
    style.cards   = (g_ui_cfg.wl_style == WL_STYLE_CARDS);
    style.candles = (g_ui_cfg.wl_chart_type == WL_CHART_CANDLES);

    s_slot_ms    = (slot_ms >= 1000U) ? slot_ms : 1000U;
    s_rot_active = rot_active;

    const bool entering = (!s_active || s_mode != PMODE_WATCHLIST || reset_progress);
    ui_set_chrome_visible(false);
    fb_watch(&meta, s_wl_items, vis, style);

    if (entering) {
        s_t_enter = lv_tick_get();
        memset(s_wl_flash_ms, 0, sizeof(s_wl_flash_ms));
    } else {
        const uint32_t elaps = lv_tick_elaps(s_t_enter);
        fb_watch_tick(elaps, s_rot_active ? s_slot_ms : 0x7FFFFFFFUL);
    }

    activate_poster(PMODE_WATCHLIST);
}

bool ui_poster_watchlist_price(int idx, const AssetData& quote, unsigned long now_ms, bool* flashed) {
    if (flashed) *flashed = false;
    if (!s_active) return false;
    if (s_mode == PMODE_HERO) {
        // Hero full redraw rate-limited to max 1x/s per spec 4A.4; skip if value unchanged
        if (idx != 0) return true;
        if (!quote.valid || !(quote.price > 0.0f) || !isfinite(quote.price)) return true;
        char pbuf[16], cbuf[16];
        ui_fmt_price(pbuf, sizeof(pbuf), quote.price);
        const float p = isfinite(quote.change_pct) ? quote.change_pct : 0.0f;
        if (fabsf(p) >= 100.0f) snprintf(cbuf, sizeof(cbuf), "%+.1f", (double)p);
        else                    snprintf(cbuf, sizeof(cbuf), "%+.2f", (double)p);
        if (s_wl_had_quote[0] && strcmp(pbuf, s_hero_price) == 0 && strcmp(cbuf, s_hero_pct) == 0) {
            return true;
        }
        if (s_wl_flash_ms[0] != 0 && (now_ms - s_wl_flash_ms[0] < 1000UL)) return true;
        s_wl_flash_ms[0] = now_ms;
        return false;   // trigger full Hero redraw preserving progress
    }
    if (s_mode != PMODE_WATCHLIST) return false;
    if (idx < 0 || idx >= s_wl_vis) return true;
    if (!quote.valid || !(quote.price > 0.0f) || !isfinite(quote.price)) return false;

    if (!s_wl_had_quote[idx]) return false;

    char pbuf[12], cbuf[9];
    ui_fmt_price(pbuf, sizeof(pbuf), quote.price);
    const float pct = isfinite(quote.change_pct) ? quote.change_pct : 0.0f;
    snprintf(cbuf, sizeof(cbuf), "%+.2f", (double)pct);

    // Skip identical ticks to avoid needless tile flash & PSRAM flush on unchanged polls
    if (strcmp(pbuf, s_wl_items[idx].price) == 0 && strcmp(cbuf, s_wl_items[idx].pct) == 0) {
        return true;
    }

    // Spec 4.1: do not call fb_watch_price more than once per 500 ms per asset
    if (s_wl_flash_ms[idx] != 0 && (now_ms - s_wl_flash_ms[idx] < 500UL)) return true;

    snprintf(s_wl_items[idx].price, sizeof(s_wl_items[idx].price), "%s", pbuf);
    snprintf(s_wl_items[idx].pct,   sizeof(s_wl_items[idx].pct),   "%s", cbuf);
    s_wl_flash_ms[idx] = now_ms;
    fb_watch_price(idx, pbuf, cbuf);
    if (flashed) *flashed = true;
    return true;
}

bool ui_poster_candles_quote_changed(const AssetData& quote) {
    if (!s_active || s_mode != PMODE_CANDLES) return false;
    if (!quote.valid || !(quote.price > 0.0f) || !isfinite(quote.price)) return false;
    char pbuf[16], cbuf[16];
    ui_fmt_price(pbuf, sizeof(pbuf), quote.price);
    const float pct = isfinite(quote.change_pct) ? quote.change_pct : 0.0f;
    snprintf(cbuf, sizeof(cbuf), "%+.2f%%", (double)pct);
    return strcmp(pbuf, s_chart_tmp.price) != 0 || strcmp(cbuf, s_chart_tmp.pct) != 0;
}

// ---------------------------------------------------------------- 2. MACRO

void ui_poster_show_macro(const MacroData& m, fb_status_t status,
                          uint32_t slot_ms, bool rot_active, bool reset_progress) {
    ensure_init();
    if (s_mode != PMODE_MACRO) {
        release_aux_buffers();
    }

    fb_macro_t d;
    memset(&d, 0, sizeof(d));
    d.vix_ok     = (m.vix > 0.1f && isfinite(m.vix));
    d.vix_jitter = (g_ui_cfg.vix_jitter != 0);
    d.vix        = d.vix_ok ? m.vix : 0.0f;
    if (d.vix_ok && m.vix_prev > 0.1f && isfinite(m.vix_prev)) {
        const float diff = m.vix - m.vix_prev;
        const float pct  = (diff / m.vix_prev) * 100.0f;
        if (diff <= -0.05f)      snprintf(d.vix_chg, sizeof(d.vix_chg), "%.1f (%.1f%%)", (double)diff, (double)pct);
        else if (diff >= 0.05f)  snprintf(d.vix_chg, sizeof(d.vix_chg), "+%.1f (+%.1f%%)", (double)diff, (double)pct);
        else                     strcpy(d.vix_chg, "0.0 (0.0%)");
    } else {
        d.vix_chg[0] = '\0';
    }

    d.fg_ok = (m.fg_label[0] != '\0' && strcmp(m.fg_label, "N/A") != 0);
    int fg = m.fear_greed;
    if (fg < 0)   fg = 0;
    if (fg > 100) fg = 100;
    d.fg      = fg;
    d.fg_yest = m.fg_yesterday;
    d.fg_7d   = m.fg_week;

    fb_meta_t meta;
    build_meta(SCR_MACRO, status, meta);

    s_slot_ms    = (slot_ms >= 1000U) ? slot_ms : 1000U;
    s_rot_active = rot_active;

    const bool entering = (!s_active || s_mode != PMODE_MACRO || reset_progress);
    ui_set_chrome_visible(false);
    fb_macro(&meta, &d);

    if (entering) {
        s_t_enter = lv_tick_get();
    } else {
        const uint32_t elaps = lv_tick_elaps(s_t_enter);
        fb_macro_tick(elaps, s_rot_active ? s_slot_ms : 0x7FFFFFFFUL);
    }

    activate_poster(PMODE_MACRO);
}

// ---------------------------------------------------------------- 3. CALENDAR

static bool cal_same_local_day(time_t a, const struct tm& day) {
    struct tm t;
    localtime_r(&a, &t);
    return t.tm_year == day.tm_year && t.tm_yday == day.tm_yday;
}

static void cal_abbrev_name(const char* src, char* dst, size_t sz) {
    char tmp[64];
    upper_ascii(src, tmp, sizeof(tmp));

    static const struct { const char* from; const char* to; } ABBR[] = {
        { "CONSUMER CONFIDENCE",  "CONSUMER CONF"  },
        { "MANUFACTURING",        "MFG"            },
        { "UNEMPLOYMENT",         "UNEMP"          },
        { "NON-FARM EMPLOYMENT",  "NON-FARM EMP"   },
        { "EMPLOYMENT CHANGE",    "EMP CHANGE"     },
        { "INDUSTRIAL PRODUCTION","IND PRODUCTION" },
        { "BUILDING PERMITS",     "BLDG PERMITS"   },
        { "FEDERAL FUNDS RATE",   "FED FUNDS RATE" },
        { "PRELIMINARY",          "PRELIM"         },
        { "FINAL",                "FIN"            }
    };
    char out[64];
    strncpy(out, tmp, sizeof(out) - 1);
    out[sizeof(out) - 1] = '\0';

    for (unsigned i = 0; i < sizeof(ABBR) / sizeof(ABBR[0]); i++) {
        char* pos = strstr(out, ABBR[i].from);
        if (!pos) continue;
        char buf[64];
        size_t pre = (size_t)(pos - out);
        snprintf(buf, sizeof(buf), "%.*s%s%s", (int)pre, out, ABBR[i].to, pos + strlen(ABBR[i].from));
        strncpy(out, buf, sizeof(out) - 1);
        out[sizeof(out) - 1] = '\0';
    }
    snprintf(dst, sz, "%s", out);
}

static void cal_fill_event(const CalendarEvent& src, bool week_mode, time_t now, fb_event_t& dst) {
    static const char* const DAY_ABBR[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
    memset(&dst, 0, sizeof(dst));
    const time_t ts = (time_t)src.timestamp;
    struct tm lt;
    localtime_r(&ts, &lt);
    if (week_mode) {
        const int wday = (lt.tm_wday >= 0 && lt.tm_wday < 7) ? lt.tm_wday : 0;
        snprintf(dst.day, sizeof(dst.day), "%s", DAY_ABBR[wday]);
    } else {
        dst.day[0] = '\0';
    }
    snprintf(dst.time, sizeof(dst.time), "%02d:%02d", lt.tm_hour, lt.tm_min);
    cal_abbrev_name(src.name, dst.name, sizeof(dst.name));
    if (src.forecast[0]) upper_ascii(src.forecast, dst.fcst, sizeof(dst.fcst));
    else                 strcpy(dst.fcst, "--");
    if (src.previous[0]) upper_ascii(src.previous, dst.prev, sizeof(dst.prev));
    else                 strcpy(dst.prev, "--");
    dst.impact = (src.impact >= IMPACT_HIGH) ? 3 : 2;
    dst.past   = (ts < now - 300);
}

int ui_poster_show_calendar(const CalendarEvent* events, int count, CalendarState state,
                            fb_status_t status, uint32_t slot_ms, bool rot_active,
                            bool reset_progress, bool alert_red) {
    ensure_init();
    if (s_mode != PMODE_CALENDAR) {
        release_aux_buffers();
    }

    const time_t now = time(NULL);
    const bool have_time = (now > 1700000000);

    int shown[MAX_CAL_EVENTS];
    int n = 0;
    bool week_mode = false;
    int next_idx = -1;

    if (state == CAL_OK && have_time && events && count > 0) {
        struct tm day;
        localtime_r(&now, &day);
        for (int i = 0; i < count && n < MAX_CAL_EVENTS; i++) {
            if (cal_same_local_day((time_t)events[i].timestamp, day)) shown[n++] = i;
        }
        for (int i = 0; i < n; i++) {
            if ((time_t)events[shown[i]].timestamp >= now - 300) { next_idx = i; break; }
        }
        if (next_idx < 0) {
            n = 0;
            for (int i = 0; i < count && n < 6; i++) {
                if ((time_t)events[i].timestamp >= now - 300) shown[n++] = i;
            }
            if (n > 0) {
                week_mode = true;
                next_idx = 0;
            }
        }
    }

    fb_meta_t meta;
    build_meta(SCR_CALENDAR, status, meta);

    const bool is_empty = (state == CAL_LOADING || state == CAL_FAILED || !have_time || next_idx < 0);
    uint32_t eff_slot_ms = (slot_ms >= 1000U) ? slot_ms : 1000U;
    if (is_empty && eff_slot_ms > 6000U) eff_slot_ms = 6000U;

    s_slot_ms    = eff_slot_ms;
    s_rot_active = rot_active;

    const bool entering = (!s_active || s_mode != PMODE_CALENDAR || reset_progress);
    ui_set_chrome_visible(false);

    if (is_empty) {
        const char* l1 = "NO UPCOMING";
        const char* l2 = "US EVENTS";
        const char* sub = "NO MEDIUM OR HIGH IMPACT US RELEASES LEFT THIS WEEK";
        const char* foot = "US MARKETS CLOSED";
        bool is_loading = false;

        if (state == CAL_LOADING || (state == CAL_OK && !have_time)) {
            l1 = "LOADING";
            l2 = "CALENDAR";
            sub = "FETCHING FOREXFACTORY SCHEDULE";
            foot = have_time ? "US MED + HIGH IMPACT" : "SYNCING CLOCK";
            is_loading = true;
        } else if (state == CAL_FAILED) {
            l1 = "CALENDAR";
            l2 = "UNAVAILABLE";
            sub = "FOREXFACTORY FEED TEMPORARILY UNREACHABLE";
            foot = "AUTO RETRY IN 5 MIN";
            is_loading = false;
        } else if (have_time) {
            switch (market_session(MKT_US, now)) {
                case SES_OPEN:  foot = "NYSE LIVE SESSION";        break;
                case SES_PRE:   foot = "US PRE-MARKET / 09:30 NY"; break;
                case SES_AFTER: foot = "US AFTER-HOURS";           break;
                default:        foot = "US MARKETS CLOSED";        break;
            }
        }
        fb_calendar_empty(&meta, l1, l2, sub, foot, is_loading);
    } else {
        static fb_event_t s_cal_next;
        static fb_event_t s_cal_rows[5];

        cal_fill_event(events[shown[next_idx]], week_mode, now, s_cal_next);
        const long diff_sec = (long)((time_t)events[shown[next_idx]].timestamp - now);
        const int min_left  = (diff_sec <= 60) ? 0 : (int)((diff_sec + 30) / 60);

        int others[MAX_CAL_EVENTS];
        int o_cnt = 0;
        int o_past = 0;
        for (int i = 0; i < n; i++) {
            if (i == next_idx) continue;
            others[o_cnt++] = shown[i];
            if (i < next_idx) o_past++;
        }
        int start = 0;
        if (o_cnt > 5) {
            start = (o_past > 1) ? (o_past - 1) : 0;
            if (start > o_cnt - 5) start = o_cnt - 5;
        }
        const int r_cnt = (o_cnt - start > 5) ? 5 : (o_cnt - start);
        for (int i = 0; i < r_cnt; i++) {
            cal_fill_event(events[others[start + i]], week_mode, now, s_cal_rows[i]);
        }

        fb_calendar(&meta, week_mode, &s_cal_next, min_left, alert_red, s_cal_rows, r_cnt);
    }

    if (entering) {
        s_t_enter = lv_tick_get();
    } else {
        const uint32_t elaps = lv_tick_elaps(s_t_enter);
        fb_calendar_tick(elaps, s_rot_active ? s_slot_ms : 0x7FFFFFFFUL);
    }

    activate_poster(PMODE_CALENDAR);
    return is_empty ? 0 : n;
}

// ---------------------------------------------------------------- 4. MOVERS & 5. HEATMAP

static void fill_stock_row(const AssetData* a, fb_stock_t& dst) {
    memset(&dst, 0, sizeof(dst));
    if (!a || !a->valid) {
        strcpy(dst.sym, "--");
        dst.price[0] = '\0';
        dst.pct = 0.0f;
        return;
    }
    sanitize_symbol(a->symbol, dst.sym, sizeof(dst.sym));
    char pb[16];
    ui_fmt_price(pb, sizeof(pb), a->price);
    if (strlen(pb) + 1 < sizeof(dst.price)) snprintf(dst.price, sizeof(dst.price), "$%s", pb);
    else                                    snprintf(dst.price, sizeof(dst.price), "%s", pb);
    dst.pct = isfinite(a->change_pct) ? a->change_pct : 0.0f;
}

void ui_poster_show_movers(const AssetData* nasdaq_cache, int count, const AssetData& ndx_index,
                           fb_status_t status, uint32_t slot_ms, bool rot_active,
                           bool reset_progress) {
    ensure_init();
    if (s_mode != PMODE_MOVERS) {
        release_aux_buffers();
    }

    int n = 0;
    int adv = 0, dec = 0;
    if (nasdaq_cache && count > 0) {
        for (int i = 0; i < count && n < ALL_STOCK_MAX; i++) {
            if (!nasdaq_cache[i].valid || !isfinite(nasdaq_cache[i].change_pct)) continue;
            s_sort_tmp[n++] = nasdaq_cache[i];
            if (nasdaq_cache[i].change_pct > 0.0f)      adv++;
            else if (nasdaq_cache[i].change_pct < 0.0f) dec++;
        }
    }

    // Sort descending by change_pct
    for (int i = 0; i < n - 1; i++) {
        int best = i;
        for (int j = i + 1; j < n; j++) {
            if (s_sort_tmp[j].change_pct > s_sort_tmp[best].change_pct) best = j;
        }
        if (best != i) { AssetData t = s_sort_tmp[i]; s_sort_tmp[i] = s_sort_tmp[best]; s_sort_tmp[best] = t; }
    }

    fb_movers_t mv;
    memset(&mv, 0, sizeof(mv));
    mv.up    = adv;
    mv.down  = dec;
    mv.index = (ndx_index.valid && isfinite(ndx_index.change_pct)) ? ndx_index.change_pct : 0.0f;

    for (int i = 0; i < 3; i++) {
        fill_stock_row((i < n) ? &s_sort_tmp[i] : NULL, mv.gain[i]);
        const int src = n - 1 - i;
        fill_stock_row((src >= 3 && src < n) ? &s_sort_tmp[src] : NULL, mv.lose[i]);
    }

    fb_meta_t meta;
    build_meta(SCR_MOVERS, status, meta);

    s_slot_ms    = (slot_ms >= 1000U) ? slot_ms : 1000U;
    s_rot_active = rot_active;

    const bool entering = (!s_active || s_mode != PMODE_MOVERS || reset_progress);
    ui_set_chrome_visible(false);
    fb_movers(&meta, &mv);

    if (entering) {
        s_t_enter = lv_tick_get();
    } else {
        const uint32_t elaps = lv_tick_elaps(s_t_enter);
        fb_movers_tick(elaps, s_rot_active ? s_slot_ms : 0x7FFFFFFFUL);
    }

    activate_poster(PMODE_MOVERS);
}

void ui_poster_show_heatmap(const AssetData* nasdaq_cache, int count, const AssetData& ndx_index,
                            fb_status_t status, uint32_t slot_ms, bool rot_active,
                            bool reset_progress) {
    ensure_init();
    if (s_mode != PMODE_HEATMAP) {
        release_aux_buffers();
    }

    int n = 0;
    int adv = 0, dec = 0;
    if (nasdaq_cache && count > 0) {
        for (int i = 0; i < count && n < ALL_STOCK_MAX; i++) {
            if (!nasdaq_cache[i].valid || !isfinite(nasdaq_cache[i].change_pct)) continue;
            s_sort_tmp[n++] = nasdaq_cache[i];
            if (nasdaq_cache[i].change_pct > 0.05f)       adv++;
            else if (nasdaq_cache[i].change_pct < -0.05f) dec++;
        }
    }

    // Pick top 28 by absolute move, then sort those 28 descending by change_pct (spec 4.5)
    for (int i = 0; i < n - 1; i++) {
        int best = i;
        for (int j = i + 1; j < n; j++) {
            if (fabsf(s_sort_tmp[j].change_pct) > fabsf(s_sort_tmp[best].change_pct)) best = j;
        }
        if (best != i) { AssetData t = s_sort_tmp[i]; s_sort_tmp[i] = s_sort_tmp[best]; s_sort_tmp[best] = t; }
    }
    const int vis = (n < 28) ? n : 28;
    for (int i = 0; i < vis - 1; i++) {
        int best = i;
        for (int j = i + 1; j < vis; j++) {
            if (s_sort_tmp[j].change_pct > s_sort_tmp[best].change_pct) best = j;
        }
        if (best != i) { AssetData t = s_sort_tmp[i]; s_sort_tmp[i] = s_sort_tmp[best]; s_sort_tmp[best] = t; }
    }

    for (int i = 0; i < vis; i++) {
        fill_stock_row(&s_sort_tmp[i], s_hm_items[i]);
    }

    const float idx_pct = (ndx_index.valid && isfinite(ndx_index.change_pct)) ? ndx_index.change_pct : 0.0f;

    fb_meta_t meta;
    build_meta(SCR_HEATMAP, status, meta);

    s_slot_ms    = (slot_ms >= 1000U) ? slot_ms : 1000U;
    s_rot_active = rot_active;

    const bool entering = (!s_active || s_mode != PMODE_HEATMAP || reset_progress);
    ui_set_chrome_visible(false);
    fb_heatmap(&meta, s_hm_items, vis, adv, dec, idx_pct);

    if (entering) {
        s_t_enter = lv_tick_get();
    } else {
        const uint32_t elaps = lv_tick_elaps(s_t_enter);
        fb_heatmap_tick(elaps, s_rot_active ? s_slot_ms : 0x7FFFFFFFUL);
    }

    activate_poster(PMODE_HEATMAP);
}

// ---------------------------------------------------------------- 6. CANDLES

void ui_poster_show_candles(int wl_idx, const CandleSeries& s, const AssetData* quote,
                            fb_status_t status, uint32_t dwell_ms, bool stepping_active,
                            bool reset_progress) {
    ensure_init();
    if (s_mode != PMODE_CANDLES && s_mode != PMODE_CANDLES_WAIT) {
        release_aux_buffers();
    }

    fb_meta_t meta;
    build_meta(SCR_CHART, status, meta);

    s_slot_ms    = (dwell_ms >= 1000U) ? dwell_ms : 5000U;
    s_rot_active = stepping_active;

    ui_set_chrome_visible(false);

    if (!s.valid || s.count < 2) {
        // Poster-native loading screen (blue = device voice, spec section 3)
        k_noclip();
        k_fill(0, 0, FB_W, K_BOT, K_BLU);
        k_txt(&fb_archivo_19, "CANDLES", 14, 26, 0, K_WHT);
        char pb[20];
        snprintf(pb, sizeof(pb), "CANDLES %d/%d", meta.page, meta.pages);
        k_txr(&fb_archivo_19, pb, 806, 26, 0, K_WHT);
        k_txt(&fb_anton_116, "LOADING", 14, 148, -1, K_WHT);
        k_txt(&fb_anton_116, "CANDLES", 14, 254, -1, K_WHT);
        k_footer(&meta, "CANDLES");
        fb_dirty(0, 0, FB_W, FB_H);
        if (!s_active || s_mode != PMODE_CANDLES_WAIT || reset_progress) s_t_enter = lv_tick_get();
        activate_poster(PMODE_CANDLES_WAIT);
        return;
    }

    fb_chart_t& d = s_chart_tmp;
    memset(&d, 0, sizeof(d));

    const int safe_idx = (wl_idx >= 0 && wl_idx < g_ui_cfg.wl_count) ? wl_idx : 0;
    const WlEntry& e = g_ui_cfg.wl[safe_idx];
    sanitize_symbol(e.symbol, d.sym, sizeof(d.sym));
    snprintf(d.cur, sizeof(d.cur), "%s", poster_currency((Market)e.market));
    upper_ascii(s.interval, d.tf, sizeof(d.tf));

    const int n = (s.count > 64) ? 64 : s.count;
    d.n     = (uint8_t)n;
    d.idx   = (uint8_t)safe_idx;
    d.count = (uint8_t)((g_ui_cfg.wl_count <= 8) ? g_ui_cfg.wl_count : 8);

    if (s.t[0] > 1700000000UL && s.t[n - 1] > s.t[0]) {
        fmt_span_poster(d.span, sizeof(d.span), (unsigned long)(s.t[n - 1] - s.t[0]));
    } else {
        strcpy(d.span, "--");
    }

    const Candle& first = s.k[0];
    const Candle& last  = s.k[n - 1];
    float lo = s.k[0].l, hi = s.k[0].h, vmax = 0.0f;
    for (int i = 0; i < n; i++) {
        if (s.k[i].l < lo) lo = s.k[i].l;
        if (s.k[i].h > hi) hi = s.k[i].h;
        if (s.k[i].v > vmax) vmax = s.k[i].v;
    }

    // Headline price / % / delta: match Watchlist live daily quote when available
    float disp_price = last.c;
    float pct        = 0.0f;
    float diff       = 0.0f;
    if (quote && quote->valid && quote->price > 0.0f && isfinite(quote->price)) {
        disp_price = quote->price;
        pct        = isfinite(quote->change_pct) ? quote->change_pct : 0.0f;
        diff       = daily_abs_diff_poster(disp_price, pct);
    } else {
        diff = last.c - first.o;
        pct  = (first.o > 0.0f) ? (diff / first.o * 100.0f) : 0.0f;
    }

    ui_fmt_price(d.price, sizeof(d.price), disp_price);
    snprintf(d.pct, sizeof(d.pct), "%+.2f%%", (double)pct);
    char abuf[16];
    ui_fmt_price(abuf, sizeof(abuf), fabsf(diff));
    snprintf(d.chg, sizeof(d.chg), "%s%s", diff >= 0.0f ? "+" : "-", abuf);

    ui_fmt_price(d.ohlc[0], sizeof(d.ohlc[0]), first.o);
    ui_fmt_price(d.ohlc[1], sizeof(d.ohlc[1]), hi);
    ui_fmt_price(d.ohlc[2], sizeof(d.ohlc[2]), lo);
    ui_fmt_price(d.ohlc[3], sizeof(d.ohlc[3]), last.c);
    snprintf(d.updated, sizeof(d.updated), "%s", s.updated[0] ? s.updated : "--:--");

    d.vol = (g_ui_cfg.chart_flags & CHART_FLAG_VOLUME) != 0;
    d.ema = (g_ui_cfg.chart_flags & (CHART_FLAG_EMA9 | CHART_FLAG_EMA20)) != 0;
    d.rsi = ((g_ui_cfg.chart_flags & CHART_FLAG_RSI14) != 0) ? compute_rsi14_poster(s.k, n) : -1;

    const float span = hi - lo;
    auto norm1000 = [&](float v) -> uint16_t {
        if (!(span > 1e-9f) || !isfinite(span)) return 500;
        float r = (v - lo) * 1000.0f / span;
        if (r < 0.0f) r = 0.0f;
        if (r > 1000.0f) r = 1000.0f;
        return (uint16_t)lroundf(r);
    };

    float e9 = s.k[0].c, e20 = s.k[0].c;
    const float a9  = 2.0f / 10.0f;
    const float a20 = 2.0f / 21.0f;
    for (int i = 0; i < n; i++) {
        if (i > 0) {
            e9  = s.k[i].c * a9  + e9  * (1.0f - a9);
            e20 = s.k[i].c * a20 + e20 * (1.0f - a20);
        }
        d.o[i]   = norm1000(s.k[i].o);
        d.h[i]   = norm1000(s.k[i].h);
        d.l[i]   = norm1000(s.k[i].l);
        d.c[i]   = norm1000(s.k[i].c);
        d.e9[i]  = norm1000(e9);
        d.e20[i] = norm1000(e20);
        if (vmax > 0.0f && isfinite(s.k[i].v)) {
            float vr = s.k[i].v * 255.0f / vmax;
            if (vr < 0.0f) vr = 0.0f;
            if (vr > 255.0f) vr = 255.0f;
            d.v[i] = (uint8_t)lroundf(vr);
        } else {
            d.v[i] = 0;
        }
    }

    fmt_axis_short(d.hi,   sizeof(d.hi),   hi);
    fmt_axis_short(d.lo,   sizeof(d.lo),   lo);
    fmt_axis_short(d.last, sizeof(d.last), last.c);

    // 3 Y-axis labels using nice_step
    if (span > 1e-9f && isfinite(span)) {
        const float step = nice_step_poster(span, 4);
        const float first_tick = ceilf((lo + span * 0.12f) / step) * step;
        int yc = 0;
        for (int k = 0; k < 8 && yc < 3; k++) {
            float tk = first_tick + (float)k * step;
            if (tk > hi - span * 0.08f) break;
            if (fabsf(tk) < step * 1e-4f) tk = 0.0f;
            d.y[yc].pos = norm1000(tk);
            fmt_axis_short(d.y[yc].s, sizeof(d.y[yc].s), tk);
            yc++;
        }
    }

    // 3 X-axis time labels
    if (s.t[0] > 1700000000UL) {
        const bool multi_day = (s.t[n - 1] > s.t[0] + 3UL * 86400UL);
        const int xidx[3] = { n / 6, n / 2, (5 * n) / 6 };
        for (int k = 0; k < 3; k++) {
            int idx = xidx[k];
            if (idx < 0) idx = 0;
            if (idx >= n) idx = n - 1;
            d.x[k].i = (uint8_t)idx;
            const time_t ts = (time_t)s.t[idx];
            struct tm lt;
            localtime_r(&ts, &lt);
            if (multi_day) snprintf(d.x[k].s, sizeof(d.x[k].s), "%02d/%02d", lt.tm_mday, lt.tm_mon + 1);
            else           snprintf(d.x[k].s, sizeof(d.x[k].s), "%02d:%02d", lt.tm_hour, lt.tm_min);
        }
    }

    const bool entering = (!s_active || s_mode != PMODE_CANDLES || reset_progress);
    fb_candles(&meta, &d);

    if (entering) {
        s_t_enter = lv_tick_get();
    } else {
        const uint32_t elaps = lv_tick_elaps(s_t_enter);
        fb_candles_tick(elaps, s_rot_active ? s_slot_ms : 0x7FFFFFFFUL);
    }

    activate_poster(PMODE_CANDLES);
}

// ---------------------------------------------------------------- 7. OVERLAYS

void ui_poster_show_message(const char* text, uint32_t duration_sec) {
    ensure_init();
    release_aux_buffers();

    char up_msg[160];
    upper_pl_utf8((text && text[0]) ? text : "MESSAGE", up_msg, sizeof(up_msg));
    if (!up_msg[0]) strcpy(up_msg, "MESSAGE");

    char clock[6], date[12];
    fill_clock_date(clock, sizeof(clock), date, sizeof(date));

    s_ovl_total_ms      = duration_sec * 1000UL;
    s_ovl_start_left_ms = s_ovl_total_ms;
    s_ovl_expired       = false;
    s_t_enter           = lv_tick_get();

    ui_set_chrome_visible(false);
    fb_message(up_msg, clock, date, s_ovl_total_ms);
    activate_poster(PMODE_OVL_MESSAGE);
}

void ui_poster_show_pomodoro(const char* label, uint32_t total_sec, uint32_t remaining_sec, bool running) {
    ensure_init();
    release_aux_buffers();

    if (total_sec == 0) total_sec = 1500;
    if (remaining_sec > total_sec) remaining_sec = total_sec;

    char up_lbl[24];
    upper_ascii((label && label[0]) ? label : "FOCUS", up_lbl, sizeof(up_lbl));
    if (!up_lbl[0]) strcpy(up_lbl, "FOCUS");
    snprintf(s_pomo_label, sizeof(s_pomo_label), "%s", up_lbl);

    char clock[6], date[12];
    fill_clock_date(clock, sizeof(clock), date, sizeof(date));
    snprintf(s_pomo_info, sizeof(s_pomo_info), "%lu MIN SESSION   %s",
             (unsigned long)((total_sec + 30UL) / 60UL), clock);

    s_pomo_state        = (remaining_sec == 0) ? POMO_DONE : (running ? POMO_FOCUS : POMO_PAUSED);
    s_ovl_total_ms      = total_sec * 1000UL;
    s_ovl_start_left_ms = remaining_sec * 1000UL;
    s_pomo_last_min     = ((s_ovl_start_left_ms + 999UL) / 1000UL) / 60UL;
    s_ovl_expired       = false;
    s_t_enter           = lv_tick_get();

    ui_set_chrome_visible(false);
    fb_pomodoro(s_pomo_label, s_pomo_info, s_pomo_state, s_ovl_start_left_ms, s_ovl_total_ms);
    activate_poster(PMODE_OVL_POMODORO);
}

void ui_poster_show_alert(const char* symbol, float change_pct, float price,
                          const char* currency, uint32_t duration_sec) {
    ensure_init();
    release_aux_buffers();

    if (duration_sec == 0) duration_sec = 20;

    char ticker[12], pct[16], pbuf[24], clock[6], date[12];
    sanitize_symbol((symbol && symbol[0]) ? symbol : "ALERT", ticker, sizeof(ticker), true);
    if (!ticker[0]) strcpy(ticker, "ALERT");

    const float p = isfinite(change_pct) ? change_pct : 0.0f;
    snprintf(pct, sizeof(pct), "%+.1f%%", (double)p);

    if (price > 0.0f && isfinite(price)) {
        char num[16];
        ui_fmt_price(num, sizeof(num), price);
        snprintf(pbuf, sizeof(pbuf), "%s %s", num, (currency && currency[0]) ? currency : "USD");
    } else {
        pbuf[0] = '\0';
    }
    fill_clock_date(clock, sizeof(clock), date, sizeof(date));

    alert_t ad;
    ad.ticker = ticker;
    ad.pct    = pct;
    ad.price  = pbuf;
    ad.hhmm   = clock;

    s_ovl_total_ms      = duration_sec * 1000UL;
    s_ovl_start_left_ms = s_ovl_total_ms;
    s_ovl_expired       = false;
    s_t_enter           = lv_tick_get();

    ui_set_chrome_visible(false);
    poster_alert(&ad);
    activate_poster(PMODE_OVL_ALERT);
}

bool ui_poster_overlay_is_active() {
    return s_active && is_overlay_mode(s_mode);
}

bool ui_poster_overlay_take_expired() {
    if (!s_ovl_expired) return false;
    s_ovl_expired = false;
    return true;
}

uint32_t ui_poster_overlay_remaining_sec() {
    if (!ui_poster_overlay_is_active()) return 0;
    const uint32_t elaps = lv_tick_elaps(s_t_enter);
    if (s_mode == PMODE_OVL_MESSAGE) {
        if (s_ovl_total_ms == 0) return 0;
        return (elaps >= s_ovl_total_ms) ? 0 : (s_ovl_total_ms - elaps + 999UL) / 1000UL;
    }
    if (s_mode == PMODE_OVL_POMODORO) {
        if (s_pomo_state == POMO_DONE) return 0;
        if (s_pomo_state == POMO_PAUSED) return (s_ovl_start_left_ms + 999UL) / 1000UL;
        return (elaps >= s_ovl_start_left_ms) ? 0 : (s_ovl_start_left_ms - elaps + 999UL) / 1000UL;
    }
    if (s_mode == PMODE_OVL_ALERT || s_mode == PMODE_OVL_MACRO) {
        return (elaps >= s_ovl_total_ms) ? 0 : (s_ovl_total_ms - elaps + 999UL) / 1000UL;
    }
    return 0;
}

void ui_poster_show_macro_alert(const char* title, const char* countdown,
                                const char* detail, uint32_t duration_sec) {
    ensure_init();
    release_aux_buffers();
    if (duration_sec == 0) duration_sec = 20;

    char up_t[64], up_cd[24], up_det[48];
    upper_ascii((title && title[0]) ? title : "US MACRO RELEASE", up_t, sizeof(up_t));
    upper_ascii((countdown && countdown[0]) ? countdown : "NOW", up_cd, sizeof(up_cd));
    upper_ascii(detail ? detail : "", up_det, sizeof(up_det));

    s_ovl_total_ms      = duration_sec * 1000UL;
    s_ovl_start_left_ms = s_ovl_total_ms;
    s_ovl_expired       = false;
    s_t_enter           = lv_tick_get();

    ui_set_chrome_visible(false);
    fb_macro_alert(up_t, up_cd, up_det, s_ovl_total_ms);
    activate_poster(PMODE_OVL_MACRO);
}

// ---------------------------------------------------------------- 8. NIGHT AMBIENT CLOCK

static int resolve_night_slots(int out_idx[2]) {
    int n = 0;
    for (int k = 0; k < g_ui_cfg.night_sym_count && k < 2 && n < 2; k++) {
        if (!g_ui_cfg.night_syms[k][0]) continue;
        for (int i = 0; i < g_ui_cfg.wl_count; i++) {
            if (strcasecmp(g_ui_cfg.wl[i].symbol, g_ui_cfg.night_syms[k]) == 0) {
                bool dup = (n == 1 && out_idx[0] == i);
                if (!dup) out_idx[n++] = i;
                break;
            }
        }
    }
    if (n == 0 && g_ui_cfg.wl_count > 0) {
        out_idx[n++] = 0;
    }
    return n;
}

void ui_poster_show_night(const AssetData* wl_cache, bool preview) {
    ensure_init();
    if (s_mode != PMODE_NIGHT) {
        release_aux_buffers();
    }

    char clock[6], date[12], hh[3] = "--", mm[3] = "--", win[20];
    fill_clock_date(clock, sizeof(clock), date, sizeof(date));
    if (strlen(clock) >= 5) {
        hh[0] = clock[0]; hh[1] = clock[1]; hh[2] = '\0';
        mm[0] = clock[3]; mm[1] = clock[4]; mm[2] = '\0';
    }
    snprintf(win, sizeof(win), "%02u:%02u - %02u:%02u",
             (unsigned)(g_ui_cfg.night_start_min / 60), (unsigned)(g_ui_cfg.night_start_min % 60),
             (unsigned)(g_ui_cfg.night_end_min / 60),   (unsigned)(g_ui_cfg.night_end_min % 60));

    s_night_wl_idx[0] = s_night_wl_idx[1] = -1;
    s_night_cnt = resolve_night_slots(s_night_wl_idx);

    for (int k = 0; k < s_night_cnt; k++) {
        const int idx = s_night_wl_idx[k];
        fb_night_item_t& dst = s_night_items[k];
        memset(&dst, 0, sizeof(dst));
        sanitize_symbol(g_ui_cfg.wl[idx].symbol, dst.sym, sizeof(dst.sym));
        const bool has_q = wl_cache && wl_cache[idx].valid &&
                           wl_cache[idx].price > 0.0f && isfinite(wl_cache[idx].price);
        dst.ok = has_q;
        if (has_q) {
            ui_fmt_price(dst.price, sizeof(dst.price), wl_cache[idx].price);
            const float pct = isfinite(wl_cache[idx].change_pct) ? wl_cache[idx].change_pct : 0.0f;
            dst.up = (pct >= 0.0f);
            snprintf(dst.pct, sizeof(dst.pct), "%+.2f%%", (double)pct);
        } else {
            strcpy(dst.price, "--");
            strcpy(dst.pct, "--");
            dst.up = true;
        }
    }

    const bool entering = (!s_active || s_mode != PMODE_NIGHT);
    ui_set_chrome_visible(false);
    fb_night(hh, mm, date, win, preview, s_night_items, s_night_cnt);
    if (entering) s_t_enter = lv_tick_get();
    activate_poster(PMODE_NIGHT);
}

bool ui_poster_night_is_active() {
    return s_active && s_mode == PMODE_NIGHT;
}

bool ui_poster_night_quote_changed(int wl_idx, const AssetData& quote) {
    if (!ui_poster_night_is_active()) return false;
    int slot = -1;
    for (int k = 0; k < s_night_cnt; k++) {
        if (s_night_wl_idx[k] == wl_idx) { slot = k; break; }
    }
    if (slot < 0) return false;
    if (!quote.valid || !(quote.price > 0.0f) || !isfinite(quote.price)) return false;
    if (!s_night_items[slot].ok) return true;
    char pbuf[12], cbuf[10];
    ui_fmt_price(pbuf, sizeof(pbuf), quote.price);
    const float pct = isfinite(quote.change_pct) ? quote.change_pct : 0.0f;
    snprintf(cbuf, sizeof(cbuf), "%+.2f%%", (double)pct);
    return strcmp(pbuf, s_night_items[slot].price) != 0 || strcmp(cbuf, s_night_items[slot].pct) != 0;
}

// ---------------------------------------------------------------- 9. GLOBAL PULSE

static void fmt_pulse_poster_val(char* buf, size_t sz, float v, uint8_t decimals, const char* unit) {
    if (!(v > 0.0f) || !isfinite(v)) { snprintf(buf, sz, "--"); return; }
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
        char num[16];
        ui_fmt_price(num, sizeof(num), v);
        snprintf(buf, sz, "%s%s", num, u);
    }
}

void ui_poster_show_pulse(const AssetData* pulse_cache, fb_status_t status,
                          uint32_t slot_ms, bool rot_active, bool reset_progress) {
    ensure_init();
    if (s_mode != PMODE_PULSE) {
        release_aux_buffers();
    }

    for (int i = 0; i < PULSE_SLOTS; i++) {
        fb_pulse_item_t& dst = s_pulse_items[i];
        memset(&dst, 0, sizeof(dst));
        const PulseMeta* pm = app_config_pulse_meta(g_ui_cfg.pulse_slots[i]);
        upper_ascii(pm ? pm->category : "MARKET", dst.cat, sizeof(dst.cat));
        upper_ascii(pm ? pm->name : g_ui_cfg.pulse_slots[i], dst.name, sizeof(dst.name));

        const bool has_q = pulse_cache && pulse_cache[i].valid &&
                           pulse_cache[i].price > 0.0f && isfinite(pulse_cache[i].price);
        dst.ok = has_q;
        if (has_q) {
            fmt_pulse_poster_val(dst.val, sizeof(dst.val), pulse_cache[i].price,
                                 pm ? pm->decimals : 2, pm ? pm->unit : "");
            const float pct = isfinite(pulse_cache[i].change_pct) ? pulse_cache[i].change_pct : 0.0f;
            dst.up = (pct >= 0.0f);
            snprintf(dst.pct, sizeof(dst.pct), "%+.2f%%", (double)pct);
        } else {
            strcpy(dst.val, "--");
            strcpy(dst.pct, "--");
            dst.up = true;
        }
    }

    fb_meta_t meta;
    build_meta(SCR_PULSE, status, meta);

    s_slot_ms    = (slot_ms >= 1000U) ? slot_ms : 1000U;
    s_rot_active = rot_active;

    const bool entering = (!s_active || s_mode != PMODE_PULSE || reset_progress);
    ui_set_chrome_visible(false);
    fb_pulse(&meta, s_pulse_items, PULSE_SLOTS, g_ui_cfg.wl_style == WL_STYLE_CARDS);

    if (entering) {
        s_t_enter = lv_tick_get();
    } else {
        const uint32_t elaps = lv_tick_elaps(s_t_enter);
        fb_pulse_tick(elaps, s_rot_active ? s_slot_ms : 0x7FFFFFFFUL);
    }

    activate_poster(PMODE_PULSE);
}

// ---------------------------------------------------------------- 10. EARNINGS CALENDAR

static void fmt_rev_short_poster(char* buf, size_t sz, float rev) {
    if (!(rev > 0.0f) || !isfinite(rev)) { strcpy(buf, "--"); return; }
    if (rev >= 1e9f)      snprintf(buf, sz, "$%.1fB", (double)(rev / 1e9f));
    else if (rev >= 1e6f) snprintf(buf, sz, "$%.0fM", (double)(rev / 1e6f));
    else                  snprintf(buf, sz, "$%.0fK", (double)(rev / 1e3f));
}

static void fmt_earn_date_poster(const char* ymd, char* out, size_t sz) {
    static const char* const MON[12] = {"JAN","FEB","MAR","APR","MAY","JUN","JUL","AUG","SEP","OCT","NOV","DEC"};
    int y = 0, m = 0, d = 0;
    if (ymd && sscanf(ymd, "%d-%d-%d", &y, &m, &d) == 3 && m >= 1 && m <= 12) {
        snprintf(out, sz, "%02d %s", d, MON[m - 1]);
    } else {
        snprintf(out, sz, "%s", ymd ? ymd : "--");
    }
}

void ui_poster_show_earnings(const EarningsEvent* events, int count, EarnLoadState state,
                             int horizon_days, fb_status_t status, uint32_t slot_ms,
                             bool rot_active, bool reset_progress) {
    ensure_init();
    if (s_mode != PMODE_EARNINGS) release_aux_buffers();

    fb_meta_t meta;
    build_meta(SCR_EARNINGS, status, meta);

    s_slot_ms    = (slot_ms >= 1000U) ? slot_ms : 1000U;
    s_rot_active = rot_active;

    const bool entering = (!s_active || s_mode != PMODE_EARNINGS || reset_progress);
    ui_set_chrome_visible(false);

    if (state != EARN_ST_OK || !events || count <= 0) {
        const bool is_load = (state == EARN_ST_LOADING);
        char sub[80], foot[40];
        if (is_load) {
            snprintf(sub, sizeof(sub), "FETCHING FINNHUB EARNINGS SCHEDULE");
            snprintf(foot, sizeof(foot), "NEXT %d DAYS WINDOW", horizon_days);
            fb_earnings_empty(&meta, "LOADING", "EARNINGS", sub, foot, true);
        } else if (state == EARN_ST_FAILED) {
            snprintf(sub, sizeof(sub), "FINNHUB EARNINGS FEED TEMPORARILY UNAVAILABLE");
            snprintf(foot, sizeof(foot), "AUTO RETRY IN 5 MIN");
            fb_earnings_empty(&meta, "EARNINGS", "OFFLINE", sub, foot, false);
        } else {
            snprintf(sub, sizeof(sub), "NO REPORTS FOR WATCHLIST + CUSTOM SYMBOLS IN NEXT %d DAYS", horizon_days);
            snprintf(foot, sizeof(foot), "WINDOW: %d DAYS", horizon_days);
            fb_earnings_empty(&meta, "NO UPCOMING", "EARNINGS", sub, foot, false);
        }
    } else {
        const int n = (count > 6) ? 6 : count;
        for (int i = 0; i < n; i++) {
            fb_earn_item_t& dst = s_earn_items[i];
            memset(&dst, 0, sizeof(dst));
            sanitize_symbol(events[i].symbol, dst.sym, sizeof(dst.sym));
            fmt_earn_date_poster(events[i].date, dst.date_lbl, sizeof(dst.date_lbl));
            if (events[i].hour[0]) upper_ascii(events[i].hour, dst.sess, sizeof(dst.sess));
            else                   strcpy(dst.sess, "--");
            if (isfinite(events[i].eps_est)) snprintf(dst.eps, sizeof(dst.eps), "$%.2f", (double)events[i].eps_est);
            else                             strcpy(dst.eps, "--");
            fmt_rev_short_poster(dst.rev, sizeof(dst.rev), events[i].rev_est);
            dst.days_away = events[i].days_away;
            if (events[i].days_away <= 0)      strcpy(dst.cd, "TODAY");
            else if (events[i].days_away == 1) strcpy(dst.cd, "TOMORROW");
            else                               snprintf(dst.cd, sizeof(dst.cd), "IN %dD", (int)events[i].days_away);
        }
        fb_earnings(&meta, s_earn_items, n, horizon_days);
    }

    if (entering) {
        s_t_enter = lv_tick_get();
    } else {
        const uint32_t elaps = lv_tick_elaps(s_t_enter);
        fb_earnings_tick(elaps, s_rot_active ? s_slot_ms : 0x7FFFFFFFUL);
    }
    activate_poster(PMODE_EARNINGS);
}

// ---------------------------------------------------------------- 11. PORTFOLIO P&L

static void fmt_usd_poster(char* buf, size_t sz, float v, bool signed_val) {
    if (!isfinite(v)) { strcpy(buf, "--"); return; }
    const bool neg = (v < 0.0f);
    const float av = fabsf(v);
    char num[16];
    if (av >= 10000.0f) {
        ui_fmt_thousands(num, sizeof(num), lroundf(av));
    } else {
        ui_fmt_price(num, sizeof(num), av);
    }
    if (signed_val) snprintf(buf, sz, "%s$%s", neg ? "-" : "+", num);
    else            snprintf(buf, sz, "%s$%s", neg ? "-" : "", num);
}

void ui_poster_show_portfolio(const AppSettings& cfg, const AssetData* prices,
                              fb_status_t status, uint32_t slot_ms,
                              bool rot_active, bool reset_progress) {
    ensure_init();
    if (s_mode != PMODE_PORTFOLIO) release_aux_buffers();

    fb_meta_t meta;
    build_meta(SCR_PORTFOLIO, status, meta);

    s_slot_ms    = (slot_ms >= 1000U) ? slot_ms : 1000U;
    s_rot_active = rot_active;

    const bool entering = (!s_active || s_mode != PMODE_PORTFOLIO || reset_progress);
    ui_set_chrome_visible(false);

    if (cfg.port_count == 0) {
        fb_portfolio_empty(&meta, "PORTFOLIO", "EMPTY", "ADD POSITIONS IN FINBOARD APP");
    } else {
        struct PortCalc { int idx; float val, cost, pnl, pct, day_pnl; bool ok; };
        PortCalc calc[PORT_MAX];
        int cn = 0;
        float tot_val = 0.0f, tot_cost = 0.0f, tot_day = 0.0f;
        bool any_ok = false;

        for (int i = 0; i < cfg.port_count && i < PORT_MAX; i++) {
            const PortfolioPos& p = cfg.port[i];
            const bool ok = prices && prices[i].valid && prices[i].price > 0.0f && isfinite(prices[i].price);
            PortCalc c;
            c.idx = i;
            c.ok  = ok;
            c.cost = p.qty * p.avg_cost;
            if (ok) {
                any_ok = true;
                c.val = p.qty * prices[i].price;
                c.pnl = c.val - c.cost;
                c.pct = (c.cost > 0.0f) ? (c.pnl / c.cost * 100.0f) : 0.0f;
                const float chg = isfinite(prices[i].change_pct) ? prices[i].change_pct : 0.0f;
                const float denom = 100.0f + chg;
                c.day_pnl = (denom > 1e-3f) ? (c.val * chg / denom) : 0.0f;
                tot_val  += c.val;
                tot_cost += c.cost;
                tot_day  += c.day_pnl;
            } else {
                c.val = c.cost;
                c.pnl = 0.0f;
                c.pct = 0.0f;
                c.day_pnl = 0.0f;
            }
            calc[cn++] = c;
        }

        for (int i = 0; i < cn - 1; i++) {
            int best = i;
            for (int j = i + 1; j < cn; j++) if (calc[j].val > calc[best].val) best = j;
            if (best != i) { PortCalc t = calc[i]; calc[i] = calc[best]; calc[best] = t; }
        }

        fb_port_t& d = s_port_tmp;
        memset(&d, 0, sizeof(d));
        d.has_data = any_ok;
        const float tot_pnl = tot_val - tot_cost;
        const float tot_pct = (tot_cost > 0.0f) ? (tot_pnl / tot_cost * 100.0f) : 0.0f;
        const float prev_val = tot_val - tot_day;
        const float day_pct = (prev_val > 0.0f) ? (tot_day / prev_val * 100.0f) : 0.0f;
        d.total_up = (tot_pnl >= 0.0f);
        d.day_up   = (tot_day >= 0.0f);

        if (any_ok) {
            fmt_usd_poster(d.total_val, sizeof(d.total_val), tot_val, false);
            fmt_usd_poster(d.total_pnl, sizeof(d.total_pnl), tot_pnl, true);
            snprintf(d.total_pct, sizeof(d.total_pct), "%+.2f%%", (double)tot_pct);
            fmt_usd_poster(d.day_pnl, sizeof(d.day_pnl), tot_day, true);
            snprintf(d.day_pct, sizeof(d.day_pct), "%+.2f%%", (double)day_pct);
        } else {
            strcpy(d.total_val, "LOADING");
            strcpy(d.total_pnl, "--");
            strcpy(d.total_pct, "--");
            strcpy(d.day_pnl, "--");
            strcpy(d.day_pct, "");
        }

        d.count = (cn > 6) ? 6 : cn;
        for (int i = 0; i < d.count; i++) {
            const PortCalc& c = calc[i];
            fb_port_row_t& r = d.rows[i];
            sanitize_symbol(cfg.port[c.idx].symbol, r.sym, sizeof(r.sym));
            r.ok = c.ok;
            r.up = (c.pnl >= 0.0f);
            if (c.ok) {
                fmt_usd_poster(r.val, sizeof(r.val), c.val, false);
                fmt_usd_poster(r.pnl_abs, sizeof(r.pnl_abs), c.pnl, true);
                snprintf(r.pnl_pct, sizeof(r.pnl_pct), "%+.1f%%", (double)c.pct);
            } else {
                strcpy(r.val, "--");
                strcpy(r.pnl_abs, "--");
                strcpy(r.pnl_pct, "--");
            }
        }
        fb_portfolio(&meta, &d);
    }

    if (entering) {
        s_t_enter = lv_tick_get();
    } else {
        const uint32_t elaps = lv_tick_elaps(s_t_enter);
        fb_portfolio_tick(elaps, s_rot_active ? s_slot_ms : 0x7FFFFFFFUL);
    }
    activate_poster(PMODE_PORTFOLIO);
}

// ---------------------------------------------------------------- 12. MARKET NEWS

static void fmt_news_age_poster(uint32_t ts, time_t now, char* out, size_t sz) {
    if (ts == 0 || now < 1700000000 || (time_t)ts >= now) { strcpy(out, "NOW"); return; }
    const unsigned long diff = (unsigned long)(now - (time_t)ts);
    if (diff < 60UL)        strcpy(out, "NOW");
    else if (diff < 3600UL) snprintf(out, sz, "%luM", diff / 60UL);
    else if (diff < 86400UL) snprintf(out, sz, "%luH", diff / 3600UL);
    else                    snprintf(out, sz, "%luD", diff / 86400UL);
}

void ui_poster_show_news(const NewsItem* items, int count, int max_show, NewsLoadState state,
                         fb_status_t status, uint32_t slot_ms,
                         bool rot_active, bool reset_progress) {
    ensure_init();
    if (s_mode != PMODE_NEWS) release_aux_buffers();

    fb_meta_t meta;
    build_meta(SCR_NEWS, status, meta);

    s_slot_ms    = (slot_ms >= 1000U) ? slot_ms : 1000U;
    s_rot_active = rot_active;

    const bool entering = (!s_active || s_mode != PMODE_NEWS || reset_progress);
    ui_set_chrome_visible(false);

    if (state != NEWS_ST_OK || !items || count <= 0) {
        if (state == NEWS_ST_LOADING) {
            fb_news_empty(&meta, "LOADING", "NEWS", "FETCHING FINNHUB MARKET HEADLINES", true);
        } else if (state == NEWS_ST_FAILED) {
            fb_news_empty(&meta, "NEWS", "OFFLINE", "FINNHUB NEWS FEED TEMPORARILY UNAVAILABLE", false);
        } else {
            fb_news_empty(&meta, "NO", "HEADLINES", "NO RECENT ARTICLES FOR SELECTED CATEGORIES", false);
        }
    } else {
        int lim = (max_show >= 3 && max_show <= 4) ? max_show : 4;
        const int n = (count < lim) ? count : lim;
        const time_t now = time(NULL);
        for (int i = 0; i < n; i++) {
            fb_news_item_t& dst = s_news_items[i];
            memset(&dst, 0, sizeof(dst));
            upper_ascii(items[i].headline, dst.headline, sizeof(dst.headline));
            upper_ascii(items[i].source, dst.source, sizeof(dst.source));
            upper_ascii(items[i].category, dst.cat, sizeof(dst.cat));
            fmt_news_age_poster(items[i].timestamp, now, dst.age, sizeof(dst.age));
        }
        fb_news(&meta, s_news_items, n);
    }

    if (entering) {
        s_t_enter = lv_tick_get();
    } else {
        const uint32_t elaps = lv_tick_elaps(s_t_enter);
        fb_news_tick(elaps, s_rot_active ? s_slot_ms : 0x7FFFFFFFUL);
    }
    activate_poster(PMODE_NEWS);
}
