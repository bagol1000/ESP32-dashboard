#include <WiFi.h>
#include <HTTPClient.h>
#include "lvgl.h"
#include "user_config.h"
#include "lvgl_port.h"
#include "lcd_bl_pwm_bsp.h"

#include "secrets.h"
#include "config.h"
#include "app_config.h"
#include "net_config.h"
#include "wifi_prov.h"
#include "ota_manager.h"
#include "runtime_state.h"
#include "api_server.h"
#include "market_hours.h"
#include "data_manager.h"
#include "fetch_macro.h"
#include "fetch_calendar.h"
#include "fetch_candles.h"
#include "fetch_earnings.h"
#include "fetch_news.h"
#include "task_manager.h"
#include "ui_common.h"
#include "ui_overlay.h"
#include "ui_poster.h"
#include "screen_macro.h"
#include "screen_watchlist.h"
#include "screen_calendar.h"
#include "screen_movers.h"
#include "screen_heatmap.h"
#include "screen_chart.h"
#include "screen_pulse.h"
#include "screen_earnings.h"
#include "screen_portfolio.h"
#include "screen_news.h"
#include "screen_pc_monitor.h"

// ---- UI-task state (only touched by ui_consumer_task, or by setup() before it starts) ----

static uint32_t      s_ui_gen = 0;                 // app_config generation g_ui_cfg was loaded from

static AssetData     s_wl_cache[WL_MAX];           // index = watchlist position
static unsigned long s_wl_quote_ms[WL_MAX];        // millis() of the last quote, 0 = none yet

static AssetData     s_nasdaq_cache[ALL_STOCK_MAX];
static int           s_nasdaq_count = 0;
static unsigned long s_stock_quote_ms = 0;         // millis() of the last Finnhub quote
static AssetData     s_ndx_index;                  // ^NDX benchmark quote for heatmap & movers breadth
static AssetData     s_pulse_cache[PULSE_SLOTS];   // Global Pulse 6 slots
static AssetData     s_port_prices[PORT_MAX];      // Portfolio P&L quotes (merged with watchlist/nasdaq)

static MacroData     s_macro;
static CalendarEvent s_cal[MAX_CAL_EVENTS];
static int           s_cal_count = 0;
static CalendarState s_cal_state = CAL_LOADING;
static int           s_cal_today = 0;              // events shown on the calendar screen
static bool          s_cal_alert_red = false;      // active pre-event red highlight on calendar
static uint32_t      s_macro_alert_last_ts = 0;    // last event timestamp that fired macro overlay

static EarningsEvent s_earn[MAX_EARN_EVENTS];
static int           s_earn_count = 0;
static EarnLoadState s_earn_state = EARN_ST_LOADING;

static NewsItem      s_news[MAX_NEWS_ITEMS];
static int           s_news_count = 0;
static NewsLoadState s_news_state = NEWS_ST_LOADING;

static PcTelemetryState s_pc_tmp;
static uint32_t         s_pc_last_seq = 0;

static bool          s_wifi_on = false;
static char          s_hdr_status_txt[24] = "LOADING";
static fb_status_t   s_poster_status = FBS_OFFLINE;
static int           s_poster_clock_min = -1;
static unsigned long s_poster_nasdaq_ms = 0;       // last poster Movers/Heatmap full redraw (coalesces Finnhub 1.2 s ticks)
static bool          s_poster_nasdaq_pend = false;
static unsigned long s_poster_pulse_ms = 0;        // last poster Pulse full redraw (coalesces 6-slot Yahoo bursts)
static bool          s_poster_pulse_pend = false;
static bool          s_std_wl_dirty = false;       // deferred rebuild of standard Watchlist while in poster mode
static bool          s_std_pulse_dirty = false;    // deferred rebuild of standard Pulse while in poster mode
static unsigned long s_rgb_resync_ms = 0;          // delayed RGB GDMA resync after full-screen poster / NVS flush
static OverlayCmd    s_ovl_cur = {OVL_CMD_NONE, "", "", "", 0, 0, 0, 0.0f, 0.0f, false};
static OverlayCmd    s_pending_alert = {OVL_CMD_NONE, "", "", "", 0, 0, 0, 0.0f, 0.0f, false};
static unsigned long s_bm_cooldown_ms[WL_MAX] = {0};
static unsigned long s_pa_cooldown_ms[PRICE_ALERTS_MAX] = {0};
static const unsigned long ALERT_COOLDOWN_MS = 30UL * 60UL * 1000UL;
static bool          s_remote_paused = false;
static int8_t        s_pinned_scr = -1;
static bool          s_standby = false;
static bool          s_night_preview = false;
static bool          s_night_ambient_shown = false;
static bool          s_night_off_active = false;
static bool          s_night_dim_active = false;
static int           s_night_clock_min = -1;

// Candle screen state: during each visit, shows every loaded watchlist ticker for
// g_ui_cfg.chart_dwell_sec in sequence, then advances to the next screen.
static bool          s_series_valid[WL_MAX] = {false};
static CandleSeries  s_series_tmp;          // scratch copy (too big for the task stack)
static int           s_chart_idx = -1;      // watchlist index currently on the candle screen
static int           s_chart_shown = 0;     // 1..n_valid tickers shown during the current visit
static unsigned long s_chart_switch = 0;    // millis() when the current ticker appeared
static unsigned long s_last_rotate = 0;     // millis() of last screen rotation or night exit

static int wl_index(const char* sym) {
    for (int i = 0; i < g_ui_cfg.wl_count; i++)
        if (strcmp(g_ui_cfg.wl[i].symbol, sym) == 0) return i;
    return -1;
}

static void cache_asset(AssetData* cache, int* count, int cap, const AssetData& d) {
    for (int i = 0; i < *count; i++) {
        if (strcmp(cache[i].symbol, d.symbol) == 0) { cache[i] = d; return; }
    }
    if (*count < cap) cache[(*count)++] = d;
}

static int valid_series_count() {
    int n = 0;
    for (int i = 0; i < g_ui_cfg.wl_count; i++) n += s_series_valid[i] ? 1 : 0;
    return n;
}

// Next watchlist index (after 'from') with candle data, or -1
static int next_valid_series(int from) {
    const int cnt = g_ui_cfg.wl_count;
    for (int k = 1; k <= cnt; k++) {
        int i = (from + k + cnt) % cnt;
        if (s_series_valid[i]) return i;
    }
    return -1;
}

static void chart_set_title() {
    char iv[4];
    int n = 0;
    for (; g_ui_cfg.interval[n] && n < 3; n++) iv[n] = (char)toupper((unsigned char)g_ui_cfg.interval[n]);
    iv[n] = '\0';

    char t[40];
    if (s_chart_idx >= 0 && s_chart_idx < g_ui_cfg.wl_count)
        snprintf(t, sizeof(t), "CANDLES \xC2\xB7 %s \xC2\xB7 %s %d/%d", iv, g_ui_cfg.wl[s_chart_idx].symbol,
                 s_chart_idx + 1, g_ui_cfg.wl_count);
    else
        snprintf(t, sizeof(t), "CANDLES \xC2\xB7 %s", iv);
    ui_set_screen_title(SCR_CHART, t);
}

// A cached series only counts if it belongs to the current watchlist entry and interval
// (after a settings change the queue may still hold notifications for the old ones).
static bool load_series(int idx) {
    if (idx < 0 || idx >= g_ui_cfg.wl_count) return false;
    if (!get_cached_candles(idx, s_series_tmp)) return false;
    return strcmp(s_series_tmp.symbol, g_ui_cfg.wl[idx].symbol) == 0 &&
           strcmp(s_series_tmp.interval, g_ui_cfg.interval) == 0;
}

static void chart_show(int idx) {
    s_chart_idx = idx;
    if (!load_series(idx)) memset(&s_series_tmp, 0, sizeof(s_series_tmp));
    const AssetData* q = (idx >= 0 && idx < g_ui_cfg.wl_count && s_wl_cache[idx].valid)
                         ? &s_wl_cache[idx] : NULL;
    screen_chart_show(idx < 0 ? 0 : idx, s_series_tmp, q);
    chart_set_title();
}

static bool any_overlay_active() {
    return ui_overlay_is_active() || ui_poster_overlay_is_active();
}

static bool current_rot_active() {
    return g_ui_cfg.auto_rotate && !s_remote_paused && s_pinned_scr < 0 &&
           !s_standby && !s_night_ambient_shown && !s_night_off_active && !any_overlay_active();
}

static bool current_chart_stepping() {
    return g_ui_cfg.auto_rotate && !s_remote_paused && !s_standby &&
           !s_night_ambient_shown && !s_night_off_active && !any_overlay_active();
}

static const char* lookup_symbol_currency(const char* sym) {
    if (sym && sym[0]) {
        for (int i = 0; i < g_ui_cfg.wl_count; i++) {
            if (strcasecmp(g_ui_cfg.wl[i].symbol, sym) == 0) {
                const Market m = (Market)g_ui_cfg.wl[i].market;
                return (m == MKT_PL) ? "PLN" : (m == MKT_EU) ? "EUR" : "USD";
            }
        }
    }
    return "USD";
}

static void sync_watchlist_standard() {
    if (s_std_wl_dirty) {
        s_std_wl_dirty = false;
        screen_watchlist_apply_config();
    }
    for (int i = 0; i < g_ui_cfg.wl_count; i++) {
        if (s_wl_cache[i].valid)
            screen_watchlist_update(i, s_wl_cache[i].price, s_wl_cache[i].change_pct);
        if (s_series_valid[i] && load_series(i))
            screen_watchlist_update_series(i, s_series_tmp);
    }
    screen_watchlist_update_markets(time(NULL));
}

static void sync_portfolio_prices_from_caches() {
    for (int i = 0; i < g_ui_cfg.port_count && i < PORT_MAX; i++) {
        const PortfolioPos& p = g_ui_cfg.port[i];
        bool matched = false;
        for (int j = 0; j < g_ui_cfg.wl_count; j++) {
            if (g_ui_cfg.wl[j].kind == p.kind && strcasecmp(g_ui_cfg.wl[j].symbol, p.symbol) == 0) {
                if (s_wl_cache[j].valid) s_port_prices[i] = s_wl_cache[j];
                matched = true;
                break;
            }
        }
        if (!matched && p.kind == KIND_STOCK) {
            for (int j = 0; j < s_nasdaq_count; j++) {
                if (s_nasdaq_cache[j].valid && strcasecmp(s_nasdaq_cache[j].symbol, p.symbol) == 0) {
                    s_port_prices[i] = s_nasdaq_cache[j];
                    break;
                }
            }
        }
    }
}

static bool is_cal_alert_imminent(time_t now, const CalendarEvent** out_ev = NULL, long* out_diff = NULL) {
    if (!g_ui_cfg.cal_alert_enabled || s_cal_state != CAL_OK || now < 1700000000 || s_cal_count <= 0) return false;
    const long lead_sec = (long)g_ui_cfg.cal_alert_lead_min * 60L;
    for (int i = 0; i < s_cal_count; i++) {
        if (g_ui_cfg.cal_alert_high_only && s_cal[i].impact < IMPACT_HIGH) continue;
        const long diff = (long)((time_t)s_cal[i].timestamp - now);
        if (diff >= -300L && diff <= lead_sec) {
            if (out_ev)   *out_ev   = &s_cal[i];
            if (out_diff) *out_diff = diff;
            return true;
        }
    }
    return false;
}

static bool cal_highlight_active() {
    return g_ui_cfg.cal_alert_enabled && g_ui_cfg.cal_alert_mode == CAL_ALERT_HIGHLIGHT &&
           is_cal_alert_imminent(time(NULL));
}

static void sync_standard_screen(ScreenIndex scr) {
    switch (scr) {
        case SCR_WATCHLIST: sync_watchlist_standard(); break;
        case SCR_MACRO:     screen_macro_update(s_macro); break;
        case SCR_CALENDAR:  s_cal_today = screen_calendar_update(s_cal, s_cal_count, s_cal_state, cal_highlight_active()); break;
        case SCR_MOVERS:
            if (s_nasdaq_count >= 2) screen_movers_update(s_nasdaq_cache, s_nasdaq_count);
            if (s_ndx_index.valid)   screen_movers_set_index(s_ndx_index);
            break;
        case SCR_HEATMAP:
            if (s_nasdaq_count >= 1) screen_heatmap_update(s_nasdaq_cache, s_nasdaq_count);
            if (s_ndx_index.valid)   screen_heatmap_set_index(s_ndx_index);
            break;
        case SCR_CHART:
            chart_show(s_chart_idx >= 0 ? s_chart_idx : next_valid_series(-1));
            break;
        case SCR_PULSE:
            if (s_std_pulse_dirty) {
                s_std_pulse_dirty = false;
                screen_pulse_apply_config();
            }
            for (int i = 0; i < PULSE_SLOTS; i++) {
                if (s_pulse_cache[i].valid) screen_pulse_update(i, s_pulse_cache[i]);
            }
            break;
        case SCR_EARNINGS:
            screen_earnings_update(s_earn, s_earn_count, s_earn_state, g_ui_cfg.earn_days_before);
            break;
        case SCR_PORTFOLIO:
            sync_portfolio_prices_from_caches();
            screen_portfolio_update(g_ui_cfg, s_port_prices);
            break;
        case SCR_NEWS:
            screen_news_update(s_news, s_news_count, g_ui_cfg.news_count, s_news_state);
            break;
        case SCR_PC_MONITOR:
            runtime_get_pc_telemetry(s_pc_tmp);
            s_pc_last_seq = s_pc_tmp.seq;
            screen_pc_monitor_update(s_pc_tmp, g_ui_cfg.pc_name, g_ui_cfg.time_fmt_12h != 0, millis());
            break;
        default: break;
    }
}

static bool update_status(unsigned long now_ms);
static void show_poster_current(unsigned long now_ms, bool reset_progress);
static void leave_poster_to_standard();
static void show_active_overlay(const OverlayCmd& ovl);
static void sync_night_mode(unsigned long now, bool force_redraw);

static uint8_t night_dim_to_pwm(uint8_t pct) {
    // Match the board's calibrated visible range (BRIGHTNESS_MIN_PWM..255); below 51 PWM
    // the ST7701 boost backlight driver cuts off completely and the screen goes black.
    const uint8_t p = (pct < 5) ? 5 : (pct > 30) ? 30 : pct;
    return (uint8_t)(BRIGHTNESS_MIN_PWM + ((uint16_t)p * (255U - BRIGHTNESS_MIN_PWM)) / 100U);
}

static bool is_in_night_window(time_t now_utc) {
    if (!g_ui_cfg.night_enabled || now_utc < 1700000000) return false;
    const uint16_t start = g_ui_cfg.night_start_min;
    const uint16_t end   = g_ui_cfg.night_end_min;
    if (start == end) return false;
    struct tm tm_now;
    localtime_r(&now_utc, &tm_now);
    const uint16_t cm = (uint16_t)(tm_now.tm_hour * 60 + tm_now.tm_min);
    return (start < end) ? (cm >= start && cm < end) : (cm >= start || cm < end);
}

static uint32_t dwell_ms_for(ScreenIndex scr) {
    uint8_t sec = app_config_screen_dwell(g_ui_cfg, scr);
    if (sec < 5) sec = 5;
    return (uint32_t)sec * 1000UL;
}

// Counts upcoming events on the local calendar day (5-min grace) directly from s_cal,
// independent of whether SCR_CALENDAR has been visited or fell back to week mode.
static int cal_upcoming_today_count(time_t now) {
    if (s_cal_state != CAL_OK || now < 1700000000 || s_cal_count <= 0) return 0;
    struct tm today;
    localtime_r(&now, &today);
    int n = 0;
    for (int i = 0; i < s_cal_count; i++) {
        const time_t ts = (time_t)s_cal[i].timestamp;
        if (ts < now - 300) continue;
        struct tm ev_tm;
        localtime_r(&ts, &ev_tm);
        if (ev_tm.tm_year == today.tm_year && ev_tm.tm_yday == today.tm_yday) n++;
    }
    return n;
}

static bool should_smart_skip(ScreenIndex scr) {
    if (!g_ui_cfg.smart_skip_enabled) return false;
    const uint8_t f = g_ui_cfg.smart_skip_flags;
    const time_t now = time(NULL);
    const bool have_time = (now >= 1700000000);

    if (scr == SCR_MOVERS && (f & SKIP_FLAG_MOVERS_CLOSED) && have_time) {
        if (market_session(MKT_US, now) != SES_OPEN) return true;
    }
    if (scr == SCR_HEATMAP && (f & SKIP_FLAG_HEATMAP_CLOSED) && have_time) {
        if (market_session(MKT_US, now) != SES_OPEN) return true;
    }
    if (scr == SCR_CALENDAR && (f & SKIP_FLAG_EMPTY_CALENDAR)) {
        if (s_cal_state != CAL_LOADING && cal_upcoming_today_count(now) == 0) return true;
    }
    if (scr == SCR_PC_MONITOR && !runtime_pc_is_online(millis())) {
        return true;
    }
    if (f & SKIP_FLAG_STALE_DATA) {
        if (scr == SCR_CHART && valid_series_count() == 0) return true;
        if ((scr == SCR_MOVERS || scr == SCR_HEATMAP) && s_nasdaq_count < 2) return true;
        if (scr == SCR_MACRO && !s_macro.valid) return true;
        if (scr == SCR_PULSE) {
            bool any_p = false;
            for (int i = 0; i < PULSE_SLOTS; i++) if (s_pulse_cache[i].valid) { any_p = true; break; }
            if (!any_p) return true;
        }
        if (scr == SCR_EARNINGS && s_earn_state != EARN_ST_LOADING && s_earn_count == 0) return true;
        if (scr == SCR_NEWS && s_news_state != NEWS_ST_LOADING && s_news_count == 0) return true;
    }
    return false;
}

// Computes the active SmartSkip bitmask (never skips every enabled screen).
static uint16_t compute_smart_skip_mask() {
    if (!g_ui_cfg.smart_skip_enabled) return 0;
    uint16_t skip = 0;
    int kept = 0;
    for (int i = 0; i < SCR_COUNT; i++) {
        if (!app_config_is_screen_active((ScreenIndex)i)) continue;
        if (should_smart_skip((ScreenIndex)i)) skip |= (uint16_t)(1U << i);
        else                                   kept++;
    }
    return (kept > 0) ? skip : 0;
}

// Auto-rotation step: honors configurable SmartSkip rules, falling back cleanly if all would skip.
static void auto_navigate_next() {
    g_ui_skip_mask = compute_smart_skip_mask();
    const int start = (int)g_current_scr;
    for (int k = 1; k <= SCR_COUNT; k++) {
        const ScreenIndex cand = (ScreenIndex)((start + k) % SCR_COUNT);
        if (cand == g_current_scr) continue;
        if (!app_config_is_screen_active(cand)) continue;
        if ((g_ui_skip_mask & (1U << (int)cand)) != 0) {
            if (DBG) Serial.printf("[SmartSkip] Skipping %s\n", APP_SCREEN_NAMES[cand]);
            continue;
        }
        ui_navigate_to(cand);
        return;
    }
    ui_navigate_next();
}

static void trigger_or_queue_alert(const OverlayCmd& ovl, bool interrupt_now) {
    if (interrupt_now && !any_overlay_active()) {
        show_active_overlay(ovl);
    } else if (s_pending_alert.type == OVL_CMD_NONE) {
        s_pending_alert = ovl;
    }
}

static void evaluate_auto_alerts(int wl_idx, const AssetData& a, unsigned long now) {
    if (s_standby || s_night_off_active) return;
    if (!a.valid || !(a.price > 0.0f) || !isfinite(a.price) || !isfinite(a.change_pct)) return;

    // 1) User price alerts (above / below / move ±%)
    for (int k = 0; k < g_ui_cfg.alert_count && k < PRICE_ALERTS_MAX; k++) {
        const PriceAlertRule& r = g_ui_cfg.alerts[k];
        if (!r.enabled || !(r.target > 0.0f)) continue;
        if (strcasecmp(r.symbol, a.symbol) != 0) continue;
        if (s_pa_cooldown_ms[k] != 0 && (now - s_pa_cooldown_ms[k] < ALERT_COOLDOWN_MS)) continue;

        bool hit = false;
        if (r.dir == ALERT_DIR_ABOVE)      hit = (a.price >= r.target);
        else if (r.dir == ALERT_DIR_BELOW) hit = (a.price <= r.target);
        else if (r.dir == ALERT_DIR_MOVE)  hit = (fabsf(a.change_pct) >= r.target);

        if (hit) {
            s_pa_cooldown_ms[k] = now ? now : 1UL;
            OverlayCmd ovl;
            memset(&ovl, 0, sizeof(ovl));
            ovl.type         = OVL_CMD_ALERT;
            strncpy(ovl.text, a.symbol, sizeof(ovl.text) - 1);
            strncpy(ovl.label, "Alert cenowy", sizeof(ovl.label) - 1);
            ovl.change_pct   = a.change_pct;
            ovl.price        = a.price;
            ovl.duration_sec = (g_ui_cfg.bm_duration_sec >= 5) ? g_ui_cfg.bm_duration_sec : 20U;
            trigger_or_queue_alert(ovl, true);
            return;
        }
    }

    // 2) Auto Big Mover Alert (daily % threshold)
    if (g_ui_cfg.bm_enabled && wl_idx >= 0 && wl_idx < WL_MAX) {
        if (fabsf(a.change_pct) >= (float)g_ui_cfg.bm_threshold_pct) {
            if (s_bm_cooldown_ms[wl_idx] == 0 || (now - s_bm_cooldown_ms[wl_idx] >= ALERT_COOLDOWN_MS)) {
                s_bm_cooldown_ms[wl_idx] = now ? now : 1UL;
                OverlayCmd ovl;
                memset(&ovl, 0, sizeof(ovl));
                ovl.type         = OVL_CMD_ALERT;
                strncpy(ovl.text, a.symbol, sizeof(ovl.text) - 1);
                strncpy(ovl.label, "Du\xC5\xBCy ruch", sizeof(ovl.label) - 1);
                ovl.change_pct   = a.change_pct;
                ovl.price        = a.price;
                ovl.duration_sec = (g_ui_cfg.bm_duration_sec >= 5) ? g_ui_cfg.bm_duration_sec : 20U;
                trigger_or_queue_alert(ovl, g_ui_cfg.bm_interrupt != 0);
            }
        }
    }
}

static void evaluate_macro_alert() {
    if (s_standby || s_night_off_active) return;
    if (!g_ui_cfg.cal_alert_enabled || g_ui_cfg.cal_alert_mode != CAL_ALERT_OVERLAY) return;
    const CalendarEvent* ev = NULL;
    long diff = 0;
    if (!is_cal_alert_imminent(time(NULL), &ev, &diff) || !ev) return;
    if (ev->timestamp == s_macro_alert_last_ts) return;

    s_macro_alert_last_ts = ev->timestamp;
    OverlayCmd ovl;
    memset(&ovl, 0, sizeof(ovl));
    ovl.type = OVL_CMD_MACRO_ALERT;
    strncpy(ovl.text, ev->name, sizeof(ovl.text) - 1);
    if (diff <= 60) {
        strcpy(ovl.label, "NOW");
    } else {
        int mins = (int)((diff + 30L) / 60L);
        snprintf(ovl.label, sizeof(ovl.label), "IN %dM", mins);
    }
    snprintf(ovl.detail, sizeof(ovl.detail), "F %s  /  P %s",
             ev->forecast[0] ? ev->forecast : "--",
             ev->previous[0] ? ev->previous : "--");
    ovl.duration_sec = (g_ui_cfg.bm_duration_sec >= 5) ? g_ui_cfg.bm_duration_sec : 20U;
    trigger_or_queue_alert(ovl, true);
}

// Loads the settings into g_ui_cfg and brings the UI in line with them. LVGL lock must be held.
static bool ui_apply_config(bool first) {
    const AppSettings old = g_ui_cfg;
    s_ui_gen = app_config_generation();
    app_config_get(g_ui_cfg);

    const bool interval_changed = first || strcmp(old.interval, g_ui_cfg.interval) != 0;
    const bool wl_changed = first ||
        old.wl_count != g_ui_cfg.wl_count ||
        memcmp(old.wl, g_ui_cfg.wl, sizeof(old.wl)) != 0;

    const bool layout_changed = !first && (
        old.wl_density    != g_ui_cfg.wl_density ||
        old.wl_style      != g_ui_cfg.wl_style ||
        old.wl_chart_type != g_ui_cfg.wl_chart_type);

    const bool style_changed       = !first && (old.ui_style != g_ui_cfg.ui_style);
    const bool theme_changed       = !first && (old.theme != g_ui_cfg.theme ||
                                                old.custom_up != g_ui_cfg.custom_up ||
                                                old.custom_down != g_ui_cfg.custom_down ||
                                                old.custom_accent != g_ui_cfg.custom_accent);
    const bool mask_changed        = !first && (app_config_active_mask(old) != app_config_active_mask(g_ui_cfg));
    const bool night_changed       = !first && (
        old.night_enabled   != g_ui_cfg.night_enabled ||
        old.night_start_min != g_ui_cfg.night_start_min ||
        old.night_end_min   != g_ui_cfg.night_end_min ||
        old.night_behavior  != g_ui_cfg.night_behavior ||
        old.night_dim_pct   != g_ui_cfg.night_dim_pct ||
        old.night_sym_count != g_ui_cfg.night_sym_count ||
        memcmp(old.night_syms, g_ui_cfg.night_syms, sizeof(old.night_syms)) != 0);
    const bool rot_sec_changed     = !first && (
        old.rotation_sec != g_ui_cfg.rotation_sec ||
        memcmp(old.screen_dwell, g_ui_cfg.screen_dwell, sizeof(old.screen_dwell)) != 0 ||
        memcmp(old.screen_dwell_v25, g_ui_cfg.screen_dwell_v25, sizeof(old.screen_dwell_v25)) != 0);
    const bool chart_flags_changed = !first && (old.chart_flags != g_ui_cfg.chart_flags);
    const bool macro_changed       = !first && (old.vix_jitter != g_ui_cfg.vix_jitter);
    const bool pulse_changed       = !first && (memcmp(old.pulse_slots, g_ui_cfg.pulse_slots, sizeof(old.pulse_slots)) != 0);
    const bool cal_alert_changed   = !first && (
        old.cal_alert_enabled   != g_ui_cfg.cal_alert_enabled ||
        old.cal_alert_mode      != g_ui_cfg.cal_alert_mode ||
        old.cal_alert_lead_min  != g_ui_cfg.cal_alert_lead_min ||
        old.cal_alert_high_only != g_ui_cfg.cal_alert_high_only);
    const bool earn_changed        = !first && (
        old.earn_days_before  != g_ui_cfg.earn_days_before ||
        old.earn_custom_count != g_ui_cfg.earn_custom_count ||
        memcmp(old.earn_custom, g_ui_cfg.earn_custom, sizeof(old.earn_custom)) != 0);
    const bool port_changed        = !first && (
        old.port_count != g_ui_cfg.port_count ||
        memcmp(old.port, g_ui_cfg.port, sizeof(old.port)) != 0);
    const bool news_changed        = !first && (
        old.news_cats  != g_ui_cfg.news_cats ||
        old.news_count != g_ui_cfg.news_count);
    const bool smart_skip_changed  = !first && (
        old.smart_skip_enabled != g_ui_cfg.smart_skip_enabled ||
        old.smart_skip_flags   != g_ui_cfg.smart_skip_flags);
    const bool alerts_changed      = !first && (
        old.bm_enabled != g_ui_cfg.bm_enabled ||
        old.bm_threshold_pct != g_ui_cfg.bm_threshold_pct ||
        old.alert_count != g_ui_cfg.alert_count ||
        memcmp(old.alerts, g_ui_cfg.alerts, sizeof(old.alerts)) != 0);
    const bool rot_changed         = !first && (old.orientation != g_ui_cfg.orientation);
    const bool clock_changed       = !first && (
        strcmp(old.tz_posix, g_ui_cfg.tz_posix) != 0 ||
        old.time_fmt_12h != g_ui_cfg.time_fmt_12h);
    const bool resumed_rotate      = !first && !old.auto_rotate && g_ui_cfg.auto_rotate;

    if (rot_changed) {
        lvgl_port_set_rotation(g_ui_cfg.orientation);
    }
    if (first || clock_changed) {
        app_config_apply_tz(g_ui_cfg);
    }
    if (clock_changed && g_ui_cfg.ui_style != UI_STYLE_POSTER) {
        s_cal_today = screen_calendar_update(s_cal, s_cal_count, s_cal_state, cal_highlight_active());
        if (s_night_ambient_shown) sync_night_mode(millis(), true);
        if (s_chart_idx >= 0) chart_show(s_chart_idx);
    }
    ui_poster_apply_theme();

    if (first) {
        memset(s_wl_cache, 0, sizeof(s_wl_cache));
        memset(s_wl_quote_ms, 0, sizeof(s_wl_quote_ms));
        memset(s_nasdaq_cache, 0, sizeof(s_nasdaq_cache));
        memset(s_pulse_cache, 0, sizeof(s_pulse_cache));
        memset(s_port_prices, 0, sizeof(s_port_prices));
        memset(s_earn, 0, sizeof(s_earn));
        memset(s_news, 0, sizeof(s_news));
        memset(s_series_valid, 0, sizeof(s_series_valid));
        s_nasdaq_count = 0;
        s_chart_shown = 0;
        s_chart_switch = 0;
        runtime_state_reset_watchlist(g_ui_cfg);
    } else if (wl_changed || interval_changed) {
        // Diff-preserving remap: keep cached quotes, sparklines & NASDAQ pool for unchanged tickers
        AssetData     new_wl_cache[WL_MAX];
        unsigned long new_wl_ms[WL_MAX];
        bool          new_series_valid[WL_MAX];
        memset(new_wl_cache, 0, sizeof(new_wl_cache));
        memset(new_wl_ms, 0, sizeof(new_wl_ms));
        memset(new_series_valid, 0, sizeof(new_series_valid));

        char old_chart_sym[WL_SYMBOL_LEN] = "";
        uint8_t old_chart_kind = 0;
        if (s_chart_idx >= 0 && s_chart_idx < old.wl_count) {
            strncpy(old_chart_sym, old.wl[s_chart_idx].symbol, sizeof(old_chart_sym) - 1);
            old_chart_kind = old.wl[s_chart_idx].kind;
        }
        int new_chart_idx = -1;

        for (int i = 0; i < g_ui_cfg.wl_count; i++) {
            int old_i = -1;
            for (int j = 0; j < old.wl_count; j++) {
                if (old.wl[j].kind == g_ui_cfg.wl[i].kind &&
                    strcmp(old.wl[j].symbol, g_ui_cfg.wl[i].symbol) == 0) {
                    old_i = j;
                    break;
                }
            }
            if (old_i >= 0) {
                new_wl_cache[i]     = s_wl_cache[old_i];
                new_wl_ms[i]        = s_wl_quote_ms[old_i];
                new_series_valid[i] = interval_changed ? false : s_series_valid[old_i];
            }
            if (old_chart_sym[0] && g_ui_cfg.wl[i].kind == old_chart_kind &&
                strcmp(g_ui_cfg.wl[i].symbol, old_chart_sym) == 0) {
                new_chart_idx = i;
            }
        }

        memcpy(s_wl_cache, new_wl_cache, sizeof(s_wl_cache));
        memcpy(s_wl_quote_ms, new_wl_ms, sizeof(s_wl_quote_ms));
        memcpy(s_series_valid, new_series_valid, sizeof(s_series_valid));
        s_chart_shown = (g_current_scr == SCR_CHART) ? 1 : 0;
        s_chart_switch = millis();
        runtime_state_sync_watchlist(g_ui_cfg, interval_changed);

        if (g_ui_cfg.ui_style == UI_STYLE_POSTER && ui_poster_is_screen_supported(SCR_WATCHLIST)) {
            s_std_wl_dirty = true;
            s_chart_idx = interval_changed ? -1 : (new_chart_idx >= 0 ? new_chart_idx : next_valid_series(-1));
        } else {
            s_std_wl_dirty = false;
            screen_watchlist_apply_config();
            sync_watchlist_standard();
            if (interval_changed) chart_show(-1);
            else                  chart_show(new_chart_idx >= 0 ? new_chart_idx : next_valid_series(-1));
        }
    } else {
        if (layout_changed) {
            if (g_ui_cfg.ui_style == UI_STYLE_POSTER && ui_poster_is_screen_supported(SCR_WATCHLIST)) {
                s_std_wl_dirty = true;
            } else {
                s_std_wl_dirty = false;
                screen_watchlist_apply_config();
                sync_watchlist_standard();
            }
        }
        if (chart_flags_changed && g_ui_cfg.ui_style != UI_STYLE_POSTER) {
            chart_show(s_chart_idx);
        }
    }

    if (pulse_changed) {
        for (int i = 0; i < PULSE_SLOTS; i++) {
            if (strcmp(old.pulse_slots[i], g_ui_cfg.pulse_slots[i]) != 0) {
                memset(&s_pulse_cache[i], 0, sizeof(AssetData));
            }
        }
        if (g_ui_cfg.ui_style == UI_STYLE_POSTER) {
            s_std_pulse_dirty = true;
        } else {
            s_std_pulse_dirty = false;
            screen_pulse_apply_config();
            for (int i = 0; i < PULSE_SLOTS; i++) {
                if (s_pulse_cache[i].valid) screen_pulse_update(i, s_pulse_cache[i]);
            }
        }
    }
    if (port_changed) {
        memset(s_port_prices, 0, sizeof(s_port_prices));
        sync_portfolio_prices_from_caches();
        if (g_ui_cfg.ui_style != UI_STYLE_POSTER) {
            screen_portfolio_update(g_ui_cfg, s_port_prices);
        }
    }
    if (cal_alert_changed) {
        s_macro_alert_last_ts = 0;
        if (g_ui_cfg.ui_style != UI_STYLE_POSTER) {
            s_cal_today = screen_calendar_update(s_cal, s_cal_count, s_cal_state, cal_highlight_active());
        }
    }
    if (earn_changed) {
        s_earn_state = EARN_ST_LOADING;
        if (g_ui_cfg.ui_style != UI_STYLE_POSTER) {
            screen_earnings_update(s_earn, s_earn_count, s_earn_state, g_ui_cfg.earn_days_before);
        }
    }
    if (news_changed && g_ui_cfg.ui_style != UI_STYLE_POSTER) {
        screen_news_update(s_news, s_news_count, g_ui_cfg.news_count, s_news_state);
    }
    if (alerts_changed) {
        memset(s_bm_cooldown_ms, 0, sizeof(s_bm_cooldown_ms));
        memset(s_pa_cooldown_ms, 0, sizeof(s_pa_cooldown_ms));
    }

    if (!first) {
        if (old.brightness != g_ui_cfg.brightness) {
            s_standby = false;
            if (!s_night_off_active && !s_night_dim_active) {
                runtime_apply_live_brightness(g_ui_cfg.brightness, true);
            }
        }
        if (s_night_dim_active && old.night_dim_pct != g_ui_cfg.night_dim_pct && !s_standby && !s_night_off_active) {
            runtime_apply_live_brightness(night_dim_to_pwm(g_ui_cfg.night_dim_pct), false);
        }
        g_ui_skip_mask = compute_smart_skip_mask();
        ui_dots_update();
        if (s_pinned_scr >= 0 && !app_config_is_screen_active((ScreenIndex)s_pinned_scr)) s_pinned_scr = -1;
        bool jumped_for_skip = false;
        if (s_pinned_scr < 0 && !app_config_is_screen_active(g_current_scr)) {
            auto_navigate_next();
            jumped_for_skip = true;
        } else if (smart_skip_changed && s_pinned_scr < 0 && !any_overlay_active() &&
                   !s_night_ambient_shown && ((g_ui_skip_mask & (1U << (int)g_current_scr)) != 0)) {
            auto_navigate_next();
            jumped_for_skip = true;
        }
        if (DBG && smart_skip_changed) {
            Serial.printf("[SmartSkip] Config: enabled=%d flags=0x%02X skip_mask=0x%02X\n",
                          (int)g_ui_cfg.smart_skip_enabled, (unsigned)g_ui_cfg.smart_skip_flags,
                          (unsigned)g_ui_skip_mask);
        }

        if (style_changed && s_ovl_cur.type != OVL_CMD_NONE && any_overlay_active()) {
            // Live style switch while an overlay is showing: carry over exact remaining time
            const uint32_t rem = ui_poster_overlay_is_active()
                                 ? ui_poster_overlay_remaining_sec()
                                 : ui_overlay_remaining_sec();
            if (s_ovl_cur.type == OVL_CMD_POMODORO) {
                s_ovl_cur.remaining_sec = rem;
                if (rem == 0) s_ovl_cur.running = false;
            } else if (s_ovl_cur.type == OVL_CMD_ALERT || s_ovl_cur.type == OVL_CMD_MACRO_ALERT) {
                s_ovl_cur.duration_sec = (rem > 0) ? rem : 1UL;
            } else if (s_ovl_cur.type == OVL_CMD_MESSAGE && s_ovl_cur.duration_sec > 0) {
                s_ovl_cur.duration_sec = (rem > 0) ? rem : 1UL;
            }
            if (g_ui_cfg.ui_style == UI_STYLE_STANDARD) leave_poster_to_standard();
            show_active_overlay(s_ovl_cur);
        } else if (s_night_ambient_shown && !any_overlay_active()) {
            sync_night_mode(millis(), style_changed || theme_changed || night_changed || wl_changed);
        } else if (g_ui_cfg.ui_style == UI_STYLE_POSTER && ui_poster_is_screen_supported(g_current_scr)) {
            if (!ui_poster_overlay_is_active() && !jumped_for_skip) {
                if (style_changed || theme_changed || wl_changed || interval_changed || layout_changed ||
                    mask_changed || smart_skip_changed || chart_flags_changed || macro_changed ||
                    pulse_changed || cal_alert_changed || earn_changed || port_changed || news_changed ||
                    !ui_poster_is_active()) {
                    show_poster_current(millis(), style_changed || !ui_poster_is_active());
                } else if (rot_sec_changed || old.chart_dwell_sec != g_ui_cfg.chart_dwell_sec) {
                    const uint32_t sm = (g_current_scr == SCR_CHART)
                                        ? (uint32_t)g_ui_cfg.chart_dwell_sec * 1000UL
                                        : dwell_ms_for(g_current_scr);
                    const bool active_flag = (g_current_scr == SCR_CHART) ? current_chart_stepping() : current_rot_active();
                    ui_poster_set_rotation_active(active_flag, sm);
                }
            }
        } else if (ui_poster_is_active()) {
            leave_poster_to_standard();
        }
        if (night_changed) {
            sync_night_mode(millis(), true);
        }
        if (DBG) Serial.printf("[UI] Settings applied (generation %lu, style=%s)\n",
                               (unsigned long)s_ui_gen,
                               APP_UI_STYLES[g_ui_cfg.ui_style < UI_STYLE_COUNT ? g_ui_cfg.ui_style : 0]);
    }
    return resumed_rotate || style_changed;
}

static void compute_status(unsigned long now_ms, const char** out_txt, uint32_t* out_col,
                           bool* out_pulse, fb_status_t* out_fb) {
    if (!s_wifi_on) {
        *out_txt = "OFFLINE"; *out_col = COL_DOWN; *out_pulse = false; *out_fb = FBS_OFFLINE;
        return;
    }
    if (g_current_scr == SCR_MACRO || g_current_scr == SCR_CALENDAR || g_current_scr == SCR_PULSE ||
        g_current_scr == SCR_EARNINGS || g_current_scr == SCR_PORTFOLIO || g_current_scr == SCR_NEWS) {
        *out_txt = "ONLINE"; *out_col = COL_LABEL; *out_pulse = false; *out_fb = FBS_ONLINE;
        return;
    }

    const time_t t = time(NULL);
    MarketSession ses = SES_CLOSED;
    unsigned long last_quote = 0;       // newest quote among the assets the status is about
    bool needs_clock = true;            // false when only crypto is involved

    if (g_current_scr == SCR_CHART) {
        const int i = (s_chart_idx >= 0 && s_chart_idx < g_ui_cfg.wl_count) ? s_chart_idx : 0;
        const Market m = (Market)g_ui_cfg.wl[i].market;
        ses = market_session(m, t);
        last_quote = s_wl_quote_ms[i];
        needs_clock = m != MKT_CRYPTO;
    } else if (g_current_scr == SCR_WATCHLIST) {
        // stocks decide (crypto never closes; its tile has its own dot): best session wins
        static const uint8_t rank[4] = {0, 2, 3, 1};   // CLOSED < AFTER < PRE < OPEN
        bool any_stock = false;
        for (int i = 0; i < g_ui_cfg.wl_count; i++) {
            if (g_ui_cfg.wl[i].kind != KIND_STOCK) continue;
            const MarketSession s = market_session((Market)g_ui_cfg.wl[i].market, t);
            if (!any_stock || rank[s] > rank[ses]) ses = s;
            if (s == SES_OPEN && s_wl_quote_ms[i] > last_quote) last_quote = s_wl_quote_ms[i];
            any_stock = true;
        }
        if (!any_stock) {
            ses = SES_OPEN;
            needs_clock = false;
            for (int i = 0; i < g_ui_cfg.wl_count; i++)
                if (s_wl_quote_ms[i] > last_quote) last_quote = s_wl_quote_ms[i];
        }
    } else {   // SCR_MOVERS, SCR_HEATMAP: US stocks
        ses = market_session(MKT_US, t);
        last_quote = s_stock_quote_ms;
    }

    if (needs_clock && t < 1700000000) {
        *out_txt = "SYNCING"; *out_col = COL_LABEL; *out_pulse = false; *out_fb = FBS_ONLINE;
        return;
    }

    switch (ses) {
        case SES_OPEN:
            if (last_quote != 0 && now_ms - last_quote < QUOTE_STALE_MS) {
                *out_txt = "LIVE"; *out_col = COL_UP; *out_pulse = true; *out_fb = FBS_LIVE;
            } else if (last_quote == 0) {
                *out_txt = "LOADING"; *out_col = COL_LABEL; *out_pulse = false; *out_fb = FBS_ONLINE;
            } else {
                *out_txt = "DELAYED"; *out_col = COL_YELLOW; *out_pulse = false; *out_fb = FBS_DELAYED;
            }
            break;
        case SES_PRE:
            *out_txt = "PRE-MARKET"; *out_col = COL_YELLOW; *out_pulse = false; *out_fb = FBS_PRE;
            break;
        case SES_AFTER:
            *out_txt = "AFTER-HOURS"; *out_col = COL_ORANGE; *out_pulse = false; *out_fb = FBS_AFTER;
            break;
        default:
            *out_txt = "MARKET CLOSED"; *out_col = COL_DIM; *out_pulse = false; *out_fb = FBS_CLOSED;
            break;
    }
}

// Header/footer status for the screen that is showing. Returns true if poster fb_status_t changed.
static bool update_status(unsigned long now_ms) {
    const char* txt = "ONLINE";
    uint32_t    col = COL_LABEL;
    bool        pulse = false;
    fb_status_t fb_st = FBS_ONLINE;
    compute_status(now_ms, &txt, &col, &pulse, &fb_st);

    strncpy(s_hdr_status_txt, txt, sizeof(s_hdr_status_txt) - 1);
    s_hdr_status_txt[sizeof(s_hdr_status_txt) - 1] = '\0';
    if (!ui_poster_is_active()) {
        ui_header_set_status(txt, col, pulse);
    }
    const bool changed = (fb_st != s_poster_status);
    s_poster_status = fb_st;
    return changed;
}

static void schedule_rgb_resync(unsigned long delay_ms = 450) {
    const unsigned long target = millis() + delay_ms;
    if (s_rgb_resync_ms == 0 || (long)(target - s_rgb_resync_ms) > 0) {
        s_rgb_resync_ms = target;
    }
}

// Quietly locks LVGL across ~2 VSYNC frames (30.2 ms each at 11.5 MHz) so ST7701 bounce-buffer
// GDMA restarts cleanly at py=0 with zero competing Core-1 PSRAM flushes (mirrors setup()).
static void rgb_resync_clean() {
    if (!example_lvgl_lock(-1)) return;
    vTaskDelay(pdMS_TO_TICKS(45));
    lvgl_port_rgb_restart();
    vTaskDelay(pdMS_TO_TICKS(65));
    // Reset overdue poster timer so LVGL gets an extra quiet period after GDMA re-locks
    ui_poster_reset_timer();
    example_lvgl_unlock();
}

static void show_poster_current(unsigned long now_ms, bool reset_progress) {
    update_status(now_ms);
    const time_t t = time(NULL);
    if (t >= 1700000000) {
        struct tm tm_now;
        localtime_r(&t, &tm_now);
        s_poster_clock_min = tm_now.tm_hour * 60 + tm_now.tm_min;
    } else {
        s_poster_clock_min = -1;
    }

    const uint32_t slot_ms = dwell_ms_for(g_current_scr);
    const bool rot_active  = current_rot_active();
    switch (g_current_scr) {
        case SCR_WATCHLIST:
            ui_poster_show_watchlist(s_wl_cache, s_series_valid, s_nasdaq_cache, s_nasdaq_count,
                                     s_series_tmp, s_poster_status, slot_ms, rot_active, reset_progress);
            break;
        case SCR_MACRO:
            ui_poster_show_macro(s_macro, s_poster_status, slot_ms, rot_active, reset_progress);
            break;
        case SCR_CALENDAR:
            s_cal_today = ui_poster_show_calendar(s_cal, s_cal_count, s_cal_state,
                                                  s_poster_status, slot_ms, rot_active, reset_progress,
                                                  cal_highlight_active());
            break;
        case SCR_MOVERS:
            ui_poster_show_movers(s_nasdaq_cache, s_nasdaq_count, s_ndx_index,
                                  s_poster_status, slot_ms, rot_active, reset_progress);
            s_poster_nasdaq_ms   = now_ms;
            s_poster_nasdaq_pend = false;
            break;
        case SCR_HEATMAP:
            ui_poster_show_heatmap(s_nasdaq_cache, s_nasdaq_count, s_ndx_index,
                                   s_poster_status, slot_ms, rot_active, reset_progress);
            s_poster_nasdaq_ms   = now_ms;
            s_poster_nasdaq_pend = false;
            break;
        case SCR_CHART: {
            if (s_chart_idx < 0 || s_chart_idx >= g_ui_cfg.wl_count || !s_series_valid[s_chart_idx]) {
                int nx = next_valid_series(-1);
                if (nx >= 0) s_chart_idx = nx;
            }
            if (!load_series(s_chart_idx)) memset(&s_series_tmp, 0, sizeof(s_series_tmp));
            const AssetData* q = (s_chart_idx >= 0 && s_chart_idx < g_ui_cfg.wl_count && s_wl_cache[s_chart_idx].valid)
                                 ? &s_wl_cache[s_chart_idx] : NULL;
            const uint32_t dwell_ms = (uint32_t)g_ui_cfg.chart_dwell_sec * 1000UL;
            ui_poster_show_candles(s_chart_idx < 0 ? 0 : s_chart_idx, s_series_tmp, q,
                                   s_poster_status, dwell_ms, current_chart_stepping(), reset_progress);
            break;
        }
        case SCR_PULSE:
            ui_poster_show_pulse(s_pulse_cache, s_poster_status, slot_ms, rot_active, reset_progress);
            s_poster_pulse_ms   = now_ms;
            s_poster_pulse_pend = false;
            break;
        case SCR_EARNINGS:
            ui_poster_show_earnings(s_earn, s_earn_count, s_earn_state, g_ui_cfg.earn_days_before,
                                    s_poster_status, slot_ms, rot_active, reset_progress);
            break;
        case SCR_PORTFOLIO:
            sync_portfolio_prices_from_caches();
            ui_poster_show_portfolio(g_ui_cfg, s_port_prices, s_poster_status, slot_ms, rot_active, reset_progress);
            break;
        case SCR_NEWS:
            ui_poster_show_news(s_news, s_news_count, g_ui_cfg.news_count, s_news_state,
                                s_poster_status, slot_ms, rot_active, reset_progress);
            break;
        default:
            return;
    }
    ui_poster_set_timer_paused(s_standby);
    // Movers (700 ms bar grow) & Candles (600 ms reveal) finish intro before quiet VSYNC lock
    const unsigned long resync_delay = (g_current_scr == SCR_MOVERS || g_current_scr == SCR_CHART) ? 850UL : 450UL;
    schedule_rgb_resync(resync_delay);
}

static void leave_poster_to_standard() {
    if (!ui_poster_is_active()) return;
    ui_poster_leave();
    sync_standard_screen(g_current_scr);
    ui_show_screen(g_current_scr);
    ui_header_update_clock();
    update_status(millis());
    schedule_rgb_resync();
}

static void show_active_overlay(const OverlayCmd& ovl) {
    s_ovl_cur = ovl;
    if (s_night_ambient_shown) {
        ui_overlay_clear_night();
        s_night_ambient_shown = false;
        s_night_clock_min = -1;
        ui_set_chrome_visible(g_ui_cfg.ui_style != UI_STYLE_POSTER);
    }
    if (g_ui_cfg.ui_style == UI_STYLE_POSTER) {
        ui_overlay_clear();
        switch (ovl.type) {
            case OVL_CMD_MESSAGE:
                ui_poster_show_message(ovl.text, ovl.duration_sec);
                break;
            case OVL_CMD_POMODORO:
                ui_poster_show_pomodoro(ovl.label, ovl.total_sec, ovl.remaining_sec, ovl.running);
                break;
            case OVL_CMD_ALERT:
                ui_poster_show_alert(ovl.text, ovl.change_pct, ovl.price,
                                     lookup_symbol_currency(ovl.text), ovl.duration_sec);
                break;
            case OVL_CMD_MACRO_ALERT:
                ui_poster_show_macro_alert(ovl.text, ovl.label, ovl.detail, ovl.duration_sec);
                break;
            default:
                break;
        }
        ui_poster_set_timer_paused(s_standby);
        schedule_rgb_resync();
    } else {
        if (ui_poster_is_active()) leave_poster_to_standard();
        switch (ovl.type) {
            case OVL_CMD_MESSAGE:
                ui_overlay_show_message(ovl.text, ovl.duration_sec);
                break;
            case OVL_CMD_POMODORO:
                ui_overlay_show_pomodoro(ovl.label, ovl.total_sec, ovl.remaining_sec, ovl.running);
                break;
            case OVL_CMD_ALERT:
                ui_overlay_show_alert(ovl.text, ovl.change_pct, ovl.price, ovl.duration_sec, ovl.label);
                break;
            case OVL_CMD_MACRO_ALERT:
                ui_overlay_show_macro_alert(ovl.text, ovl.label, ovl.detail, ovl.duration_sec);
                break;
            default:
                break;
        }
        schedule_rgb_resync();
    }
}

static void sync_night_mode(unsigned long now, bool force_redraw) {
    const time_t t = time(NULL);
    const bool in_win   = !s_standby && is_in_night_window(t);
    const bool ovl_busy = any_overlay_active();

    const bool want_ambient = !s_standby && !ovl_busy &&
        (s_night_preview || (in_win && g_ui_cfg.night_behavior == NIGHT_AMBIENT));
    const bool want_off = !s_standby && !s_night_preview &&
        (in_win && g_ui_cfg.night_behavior == NIGHT_OFF);
    const bool want_dim = !s_standby && !s_night_preview &&
        (in_win && (g_ui_cfg.night_behavior == NIGHT_DIM || g_ui_cfg.night_behavior == NIGHT_AMBIENT));

    if (want_off != s_night_off_active) {
        s_night_off_active = want_off;
        if (want_off) {
            runtime_apply_live_brightness(0, false);
            ui_poster_set_timer_paused(true);
        } else if (!s_standby) {
            runtime_apply_live_brightness(want_dim ? night_dim_to_pwm(g_ui_cfg.night_dim_pct) : g_ui_cfg.brightness, false);
            ui_poster_set_timer_paused(false);
            schedule_rgb_resync(250);
        }
    } else if (want_dim != s_night_dim_active && !s_standby && !s_night_off_active) {
        s_night_dim_active = want_dim;
        runtime_apply_live_brightness(want_dim ? night_dim_to_pwm(g_ui_cfg.night_dim_pct) : g_ui_cfg.brightness, false);
    } else {
        s_night_dim_active = want_dim;
    }

    int cur_min = -1;
    if (t >= 1700000000) {
        struct tm tm_now;
        localtime_r(&t, &tm_now);
        cur_min = tm_now.tm_hour * 60 + tm_now.tm_min;
    }

    if (want_ambient) {
        const bool wrong_style = (g_ui_cfg.ui_style == UI_STYLE_POSTER)
                                 ? !ui_poster_night_is_active()
                                 : !ui_overlay_night_is_active();
        if (!s_night_ambient_shown || force_redraw || wrong_style || cur_min != s_night_clock_min) {
            const bool was_shown = s_night_ambient_shown;
            s_night_ambient_shown = true;
            s_night_clock_min = cur_min;
            if (g_ui_cfg.ui_style == UI_STYLE_POSTER) {
                ui_overlay_clear_night();
                ui_poster_show_night(s_wl_cache, s_night_preview);
                ui_poster_set_timer_paused(s_standby || s_night_off_active);
                schedule_rgb_resync(450);
            } else {
                if (ui_poster_is_active()) ui_poster_leave();
                ui_set_chrome_visible(false);
                ui_overlay_show_night(s_wl_cache, s_night_preview);
                if (!was_shown || force_redraw || wrong_style) schedule_rgb_resync(450);
            }
        }
    } else if (s_night_ambient_shown) {
        s_night_ambient_shown = false;
        s_night_clock_min = -1;
        ui_overlay_clear_night();
        if (!ovl_busy) {
            if (g_ui_cfg.ui_style == UI_STYLE_POSTER) {
                show_poster_current(now, true);
                schedule_rgb_resync(750);
            } else {
                ui_set_chrome_visible(true);
                sync_standard_screen(g_current_scr);
                ui_show_screen(g_current_scr);
                ui_header_update_clock();
                update_status(now);
                schedule_rgb_resync(550);
            }
        }
        s_last_rotate  = now;
        s_chart_switch = now;
    }
}

static void ui_consumer_task(void* p) {
    if (DBG) Serial.println("[UIConsumer] Started");

    unsigned long s_last_clock  = 0;
    unsigned long s_total_recv  = 0;
    unsigned long s_last_minute = 0;
    ScreenIndex   s_prev_scr    = g_current_scr;
    bool          s_enter_anim  = false;   // trigger per-screen entry animation right after slide
    bool          s_prev_ovl    = false;

    // Pending flags persist across iterations so queue draining never stalls while
    // widget updates are briefly deferred during a screen transition animation.
    bool got_stock = false, got_index = false, got_macro = false, got_cal = false;
    bool got_earn = false, got_news = false, got_port = false;
    bool got_wl[WL_MAX] = {false};
    bool got_series[WL_MAX] = {false};
    bool got_pulse[PULSE_SLOTS] = {false};

    for (;;) {
        if (g_data_queue) {
            DataMessage msg;
            while (xQueueReceive(g_data_queue, &msg, 0) == pdTRUE) {
                s_total_recv++;
                switch (msg.type) {
                    case MSG_STOCK:
                    case MSG_CRYPTO: {
                        const AssetData& a = msg.payload.asset;
                        if (msg.type == MSG_STOCK) {
                            cache_asset(s_nasdaq_cache, &s_nasdaq_count, ALL_STOCK_MAX, a);
                            s_stock_quote_ms = millis();
                            got_stock = true;
                        }
                        const int i = wl_index(a.symbol);
                        // a Finnhub quote must not land on a crypto/Yahoo tile with the same ticker, and vice versa
                        const bool uses_finnhub = (i >= 0 && g_ui_cfg.wl[i].kind == KIND_STOCK &&
                                                   !app_config_uses_yahoo_quote(g_ui_cfg.wl[i]));
                        const bool kind_ok = i >= 0 && ((msg.type == MSG_STOCK) == uses_finnhub);
                        if (kind_ok) {
                            s_wl_cache[i] = a;
                            s_wl_quote_ms[i] = millis();
                            got_wl[i] = true;
                        }
                        break;
                    }
                    case MSG_INDEX:
                        s_ndx_index = msg.payload.asset;
                        got_index = true;
                        break;
                    case MSG_MACRO:
                        s_macro = msg.payload.macro;
                        got_macro = true;
                        break;
                    case MSG_CALENDAR:
                        got_cal = true;
                        break;
                    case MSG_WIFI: {
                        const bool was_on = s_wifi_on;
                        s_wifi_on = msg.payload.wifi.connected;
                        if (!was_on && s_wifi_on) schedule_rgb_resync(250);
                        break;
                    }
                    case MSG_CANDLES:
                        if (msg.payload.index >= 0 && msg.payload.index < WL_MAX)
                            got_series[msg.payload.index] = true;
                        break;
                    case MSG_PULSE:
                        if (msg.payload.pulse.slot < PULSE_SLOTS) {
                            s_pulse_cache[msg.payload.pulse.slot] = msg.payload.pulse.asset;
                            got_pulse[msg.payload.pulse.slot] = true;
                        }
                        break;
                    case MSG_EARNINGS:
                        got_earn = true;
                        break;
                    case MSG_NEWS:
                        got_news = true;
                        break;
                    case MSG_PORTFOLIO:
                        if (msg.payload.pulse.slot < PORT_MAX) {
                            s_port_prices[msg.payload.pulse.slot] = msg.payload.pulse.asset;
                            got_port = true;
                        }
                        break;
                    default: break;
                }
            }
        }

        // Let screen transitions finish smoothly without competing for lvgl_mux.
        ui_anim_tick();
        if (ui_anim_is_busy()) {
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        // Settings first, so the updates below are matched against the current watchlist
        if (app_config_generation() != s_ui_gen && example_lvgl_lock(-1)) {
            if (ui_apply_config(false)) s_last_rotate = millis();
            schedule_rgb_resync(550);
            example_lvgl_unlock();
        }
        if (s_rgb_resync_ms != 0 && (long)(millis() - s_rgb_resync_ms) >= 0) {
            s_rgb_resync_ms = 0;
            rgb_resync_clean();
        }

        if (example_lvgl_lock(-1)) {
            unsigned long now = millis();

            // ---- remote control commands from POST /api/v1/control ----
            bool ctrl_handled = false;
            bool poster_wl_dirty = false;
            bool poster_wl_reset = false;
            if (runtime_take_standby_cleared()) {
                s_standby = false;
                s_last_rotate = now;
                s_chart_switch = now;
                ui_poster_set_timer_paused(false);
                if (ui_poster_is_active()) poster_wl_reset = true;
                else                       schedule_rgb_resync(250);
                ctrl_handled = true;
            }
            ControlCmd cmd;
            while (runtime_poll_control(cmd)) {
                ctrl_handled = true;
                switch (cmd.action) {
                    case CTRL_NEXT:
                        s_pinned_scr = -1;
                        ui_navigate_next();
                        s_last_rotate = now;
                        break;
                    case CTRL_PREV:
                        s_pinned_scr = -1;
                        ui_navigate_prev();
                        s_last_rotate = now;
                        break;
                    case CTRL_GOTO:
                        if (cmd.screen >= 0 && cmd.screen < SCR_COUNT) {
                            ui_navigate_to((ScreenIndex)cmd.screen);
                            s_last_rotate = now;
                        }
                        break;
                    case CTRL_PAUSE:
                        s_remote_paused = true;
                        break;
                    case CTRL_RESUME:
                        s_remote_paused = false;
                        s_last_rotate = now;
                        s_chart_switch = now;
                        if (ui_poster_is_active()) poster_wl_reset = true;
                        break;
                    case CTRL_PIN:
                        s_pinned_scr = (cmd.screen >= 0 && cmd.screen < SCR_COUNT)
                                       ? cmd.screen : (int8_t)g_current_scr;
                        if (s_pinned_scr != (int8_t)g_current_scr) {
                            ui_navigate_to((ScreenIndex)s_pinned_scr);
                            s_last_rotate = now;
                        }
                        break;
                    case CTRL_UNPIN:
                        s_pinned_scr = -1;
                        s_last_rotate = now;
                        if (ui_poster_is_active()) poster_wl_reset = true;
                        break;
                    case CTRL_STANDBY: {
                        s_standby = (cmd.flag < 0) ? !s_standby : (cmd.flag != 0);
                        runtime_apply_live_brightness(s_standby ? 0 : g_ui_cfg.brightness, false);
                        ui_poster_set_timer_paused(s_standby);
                        if (!s_standby) {
                            s_last_rotate = now;
                            s_chart_switch = now;
                            if (ui_poster_is_active()) poster_wl_reset = true;
                            else                       schedule_rgb_resync(250);
                        }
                        sync_night_mode(now, true);
                        break;
                    }
                    case CTRL_NIGHT_PREVIEW: {
                        s_night_preview = (cmd.flag < 0) ? !s_night_preview : (cmd.flag != 0);
                        sync_night_mode(now, true);
                        break;
                    }
                    default: break;
                }
            }

            // ---- overlay commands (Message / Pomodoro / Alert / Clear) ----
            OverlayCmd ovl;
            if (runtime_take_overlay(ovl)) {
                ctrl_handled = true;
                if (ovl.type == OVL_CMD_CLEAR) {
                    s_ovl_cur.type = OVL_CMD_NONE;
                    ui_overlay_clear();
                    if (ui_poster_overlay_is_active()) {
                        show_poster_current(now, true);
                    } else {
                        schedule_rgb_resync();
                    }
                    sync_night_mode(now, true);
                    s_last_rotate = now;
                    s_chart_switch = now;
                } else if (ovl.type == OVL_CMD_MESSAGE || ovl.type == OVL_CMD_POMODORO ||
                           ovl.type == OVL_CMD_ALERT || ovl.type == OVL_CMD_MACRO_ALERT) {
                    show_active_overlay(ovl);
                }
            }
            if (!ui_poster_overlay_is_active()) {
                ui_overlay_tick(now);
            }
            const bool std_ovl_now = ui_overlay_is_active();
            if (s_prev_ovl && !std_ovl_now) {
                s_ovl_cur.type = OVL_CMD_NONE;
                s_last_rotate = now;
                s_chart_switch = now;
                schedule_rgb_resync();
                sync_night_mode(now, true);
            }
            s_prev_ovl = std_ovl_now;

            if (ui_poster_overlay_take_expired()) {
                s_ovl_cur.type = OVL_CMD_NONE;
                show_poster_current(now, true);
                sync_night_mode(now, true);
                s_last_rotate = now;
                s_chart_switch = now;
            }
            if (ui_poster_take_resync_needed()) {
                schedule_rgb_resync();
            }

            const bool poster_scr_live = ui_poster_is_active() && !ui_poster_overlay_is_active() && !ui_poster_night_is_active();

            int poster_wl_flashed = 0;
            bool night_wl_dirty = false;
            bool any_wl_got = false;
            for (int i = 0; i < g_ui_cfg.wl_count; i++) {
                if (got_wl[i]) {
                    got_wl[i] = false;
                    any_wl_got = true;
                    if (s_wl_cache[i].valid) {
                        if (s_night_ambient_shown) {
                            if (g_ui_cfg.ui_style == UI_STYLE_POSTER) {
                                if (ui_poster_night_quote_changed(i, s_wl_cache[i])) night_wl_dirty = true;
                            } else {
                                night_wl_dirty = true;
                            }
                        }
                        if (poster_scr_live && g_current_scr == SCR_WATCHLIST) {
                            bool fl = false;
                            if (!ui_poster_watchlist_price(i, s_wl_cache[i], now, &fl)) poster_wl_dirty = true;
                            if (fl) poster_wl_flashed++;
                        } else if (!ui_poster_is_active()) {
                            screen_watchlist_update(i, s_wl_cache[i].price, s_wl_cache[i].change_pct);
                        }
                        if (i == s_chart_idx) {
                            if (poster_scr_live && g_current_scr == SCR_CHART) {
                                if (ui_poster_candles_quote_changed(s_wl_cache[i])) poster_wl_dirty = true;
                            } else if (!ui_poster_is_active()) {
                                screen_chart_update_quote(i, s_wl_cache[i]);
                            }
                        }
                        evaluate_auto_alerts(i, s_wl_cache[i], now);
                    }
                }
            }
            if (night_wl_dirty) {
                sync_night_mode(now, true);
            }
            if (poster_wl_flashed >= 2) {
                schedule_rgb_resync(600);
            }
            if (!ui_poster_is_active()) {
                screen_watchlist_tick(now);
            }

            if (got_stock) {
                got_stock = false;
                if (poster_scr_live && (g_current_scr == SCR_MOVERS || g_current_scr == SCR_HEATMAP)) {
                    // Coalesce Finnhub 1.2 s stock ticks so Movers/Heatmap don't full-redraw 30x in a row
                    if (s_nasdaq_count < 6 || (now - s_poster_nasdaq_ms >= 5000UL)) poster_wl_dirty = true;
                    else                                                            s_poster_nasdaq_pend = true;
                } else if (!ui_poster_is_active()) {
                    if (s_nasdaq_count >= 2) screen_movers_update(s_nasdaq_cache, s_nasdaq_count);
                    if (s_nasdaq_count >= 1) screen_heatmap_update(s_nasdaq_cache, s_nasdaq_count);
                }
            }

            if (got_index) {
                got_index = false;
                if (poster_scr_live && (g_current_scr == SCR_MOVERS || g_current_scr == SCR_HEATMAP)) {
                    if (s_nasdaq_count < 6 || (now - s_poster_nasdaq_ms >= 5000UL)) poster_wl_dirty = true;
                    else                                                            s_poster_nasdaq_pend = true;
                } else if (!ui_poster_is_active()) {
                    screen_heatmap_set_index(s_ndx_index);
                    screen_movers_set_index(s_ndx_index);
                }
            }
            if (s_poster_nasdaq_pend && poster_scr_live &&
                (g_current_scr == SCR_MOVERS || g_current_scr == SCR_HEATMAP) &&
                (now - s_poster_nasdaq_ms >= 5000UL)) {
                s_poster_nasdaq_pend = false;
                poster_wl_dirty = true;
            }

            bool any_series_loaded = false;
            for (int i = 0; i < g_ui_cfg.wl_count; i++) {
                if (!got_series[i]) continue;
                got_series[i] = false;
                if (load_series(i)) {
                    any_series_loaded = true;
                    s_series_valid[i] = true;
                    if (poster_scr_live && g_current_scr == SCR_WATCHLIST) {
                        poster_wl_dirty = true;
                    } else if (!ui_poster_is_active()) {
                        screen_watchlist_update_series(i, s_series_tmp);
                    }
                    if (i == s_chart_idx || s_chart_idx < 0) {
                        if (poster_scr_live && g_current_scr == SCR_CHART) {
                            s_chart_idx = i;
                            poster_wl_dirty = true;
                        } else if (!ui_poster_is_active()) {
                            chart_show(i);
                        } else {
                            s_chart_idx = i;
                        }
                    }
                }
            }
            // Core 0 just completed a large PSRAM candle JSON parse; ensure GDMA stays locked
            if (any_series_loaded) {
                schedule_rgb_resync(450);
            }

            if (got_macro) {
                got_macro = false;
                if (poster_scr_live && g_current_scr == SCR_MACRO) {
                    poster_wl_dirty = true;
                } else if (!ui_poster_is_active()) {
                    screen_macro_update(s_macro);
                }
            }

            bool any_pulse_got = false;
            int pulse_valid_cnt = 0;
            for (int i = 0; i < PULSE_SLOTS; i++) {
                if (s_pulse_cache[i].valid) pulse_valid_cnt++;
                if (!got_pulse[i]) continue;
                got_pulse[i] = false;
                any_pulse_got = true;
                if (!ui_poster_is_active()) {
                    screen_pulse_update(i, s_pulse_cache[i]);
                }
            }
            if (any_pulse_got && poster_scr_live && g_current_scr == SCR_PULSE) {
                if (pulse_valid_cnt < 4 || (now - s_poster_pulse_ms >= 3000UL)) poster_wl_dirty = true;
                else                                                            s_poster_pulse_pend = true;
            }
            if (s_poster_pulse_pend && poster_scr_live && g_current_scr == SCR_PULSE &&
                (now - s_poster_pulse_ms >= 3000UL)) {
                s_poster_pulse_pend = false;
                poster_wl_dirty = true;
            }

            if (got_earn) {
                got_earn = false;
                const bool ok = get_cached_earnings(s_earn, MAX_EARN_EVENTS, &s_earn_count);
                s_earn_state = ok ? EARN_ST_OK : EARN_ST_FAILED;
                if (poster_scr_live && g_current_scr == SCR_EARNINGS) {
                    poster_wl_dirty = true;
                } else if (!ui_poster_is_active()) {
                    screen_earnings_update(s_earn, s_earn_count, s_earn_state, g_ui_cfg.earn_days_before);
                }
            }

            if (got_news) {
                got_news = false;
                const bool ok = get_cached_news(s_news, MAX_NEWS_ITEMS, &s_news_count);
                s_news_state = ok ? NEWS_ST_OK : NEWS_ST_FAILED;
                if (poster_scr_live && g_current_scr == SCR_NEWS) {
                    poster_wl_dirty = true;
                } else if (!ui_poster_is_active()) {
                    screen_news_update(s_news, s_news_count, g_ui_cfg.news_count, s_news_state);
                }
            }

            if (got_port || (any_wl_got && g_ui_cfg.port_count > 0)) {
                got_port = false;
                sync_portfolio_prices_from_caches();
                if (poster_scr_live && g_current_scr == SCR_PORTFOLIO) {
                    poster_wl_dirty = true;
                } else if (!ui_poster_is_active() && g_current_scr == SCR_PORTFOLIO) {
                    screen_portfolio_update(g_ui_cfg, s_port_prices);
                }
            }

            // Calendar: on new data, and once a minute so "next"/past markers, countdowns and day change stay current.
            // In poster mode with synced NTP, the wall-clock minute check below already triggers a single clean redraw at :00.
            const bool minute_tick = (now - s_last_minute >= 60000 || s_last_minute == 0);
            if (minute_tick) s_last_minute = now;
            if (got_cal) {
                const bool ok = get_cached_calendar(s_cal, MAX_CAL_EVENTS, &s_cal_count);
                s_cal_state = ok ? CAL_OK : CAL_FAILED;
            }
            if (got_cal || minute_tick) {
                const bool cal_new = got_cal;
                got_cal = false;
                if (poster_scr_live && g_current_scr == SCR_CALENDAR) {
                    if (cal_new || s_poster_clock_min < 0) poster_wl_dirty = true;
                } else if (!ui_poster_is_active()) {
                    s_cal_today = screen_calendar_update(s_cal, s_cal_count, s_cal_state, cal_highlight_active());
                }
            }
            if (minute_tick) {
                if (poster_scr_live && g_current_scr == SCR_WATCHLIST) {
                    if (s_poster_clock_min < 0) poster_wl_dirty = true;
                } else if (!ui_poster_is_active()) {
                    screen_watchlist_update_markets(time(NULL));
                }
            }

            // ---- screen enter & candle ticker cycling ----
            // Each visit to SCR_CHART displays every valid watchlist ticker for chart_dwell_sec
            // (e.g. 8 tickers x 5 s = 40 s), then transitions cleanly to the next screen.
            const bool scr_changed = g_current_scr != s_prev_scr;
            if (scr_changed) {
                if (g_current_scr == SCR_CHART) {
                    if (s_chart_idx < 0 || s_chart_idx >= g_ui_cfg.wl_count || !s_series_valid[s_chart_idx]) {
                        int nx = next_valid_series(-1);
                        if (nx >= 0) {
                            if (g_ui_cfg.ui_style == UI_STYLE_POSTER) s_chart_idx = nx;
                            else                                      chart_show(nx);
                        }
                    }
                    s_chart_shown  = 1;
                    s_chart_switch = now;
                    s_last_rotate  = now;
                } else if (s_prev_scr == SCR_CHART) {
                    // Advance next ticker silently so the next visit starts on the following symbol
                    int nx = next_valid_series(s_chart_idx);
                    if (nx >= 0) {
                        if (g_ui_cfg.ui_style == UI_STYLE_POSTER) s_chart_idx = nx;
                        else                                      chart_show(nx);
                    }
                }

                if (g_ui_cfg.ui_style == UI_STYLE_POSTER && ui_poster_is_screen_supported(g_current_scr)) {
                    if (!ui_poster_overlay_is_active() && !ui_poster_night_is_active()) {
                        show_poster_current(now, true);
                        poster_wl_dirty = false;
                        poster_wl_reset = false;
                        s_last_rotate = now;
                    }
                } else if (!s_night_ambient_shown) {
                    if (ui_poster_is_active()) leave_poster_to_standard();
                    sync_standard_screen(g_current_scr);
                    schedule_rgb_resync(500);
                    s_enter_anim = true;
                }
                s_prev_scr = g_current_scr;
            }
            if (s_enter_anim) {
                s_enter_anim = false;
                if (!ui_poster_is_active()) {
                    if (g_current_scr == SCR_MACRO) {
                        screen_macro_on_enter();
                        schedule_rgb_resync(650);
                    } else if (g_current_scr == SCR_MOVERS) {
                        screen_movers_on_enter();
                        schedule_rgb_resync(650);
                    } else if (g_current_scr == SCR_PORTFOLIO) {
                        screen_portfolio_on_enter();
                    }
                }
            }

            const bool rot_active = current_rot_active();
            // On Candles, ticker stepping also runs while SCR_CHART is pinned (stops only on pause/standby/overlay)
            const bool chart_stepping = current_chart_stepping();

            const unsigned long dwell_ms = (unsigned long)g_ui_cfg.chart_dwell_sec * 1000UL;
            const int           n_valid  = valid_series_count();

            // Initialize timer if SCR_CHART was the boot screen
            if (g_current_scr == SCR_CHART && s_chart_switch == 0) {
                s_chart_shown  = 1;
                s_chart_switch = now;
            }

            // Compute current screen dwell target (shared by progress bar and auto-rotation)
            unsigned long rot_ms = dwell_ms_for(g_current_scr);
            if (g_current_scr == SCR_CALENDAR && s_cal_today == 0 && rot_ms > 6000UL) rot_ms = 6000UL;
            if (g_current_scr == SCR_CHART) {
                if (n_valid == 0 && rot_ms > 6000UL) rot_ms = 6000UL;
                else if (n_valid >= 2)               rot_ms = (unsigned long)n_valid * dwell_ms;
                else if (n_valid == 1 && dwell_ms > rot_ms) rot_ms = dwell_ms;
            }

            // ---- header/footer: clock + status + progress bar (1x/s, and right away when the screen changes) ----
            if (now - s_last_clock >= 1000 || scr_changed || ctrl_handled) {
                const bool sec_tick = (now - s_last_clock >= 1000);
                if (sec_tick) s_last_clock = now;
                const bool status_changed = update_status(now);

                uint16_t rem_sec = 0;
                uint8_t  pct = 0;
                if (g_current_scr == SCR_CHART && n_valid >= 2 && rot_active && rot_ms > 0) {
                    unsigned long cur_el = now - s_chart_switch;
                    if (cur_el > dwell_ms) cur_el = dwell_ms;
                    unsigned long shown_done = (s_chart_shown > 0) ? (unsigned long)(s_chart_shown - 1) : 0UL;
                    unsigned long el = shown_done * dwell_ms + cur_el;
                    if (el > rot_ms) el = rot_ms;
                    pct = (uint8_t)(el * 100UL / rot_ms);
                    rem_sec = (el >= rot_ms) ? 0 : (uint16_t)((rot_ms - el + 999UL) / 1000UL);
                } else if (rot_active && s_last_rotate > 0 && rot_ms > 0) {
                    unsigned long el = now - s_last_rotate;
                    pct = (el >= rot_ms) ? 100 : (uint8_t)(el * 100UL / rot_ms);
                    rem_sec = (el >= rot_ms) ? 0 : (uint16_t)((rot_ms - el + 999UL) / 1000UL);
                }

                if (ui_poster_is_active()) {
                    if (!ui_poster_overlay_is_active() && !ui_poster_night_is_active()) {
                        if (g_current_scr == SCR_CHART)
                            ui_poster_set_rotation_active(chart_stepping, (uint32_t)dwell_ms);
                        else
                            ui_poster_set_rotation_active(rot_active, (uint32_t)rot_ms);
                        if (status_changed) poster_wl_dirty = true;
                        const time_t t = time(NULL);
                        if (t >= 1700000000) {
                            struct tm tm_now;
                            localtime_r(&t, &tm_now);
                            const int cm = tm_now.tm_hour * 60 + tm_now.tm_min;
                            if (cm != s_poster_clock_min) poster_wl_dirty = true;
                        }
                    }
                } else {
                    if (sec_tick) {
                        ui_header_update_clock();
                        ui_header_status_tick();
                    }
                    ui_header_set_progress(pct);
                    if (g_current_scr == SCR_PC_MONITOR && !any_overlay_active() &&
                        !s_night_ambient_shown && !s_standby) {
                        runtime_get_pc_telemetry(s_pc_tmp);
                        s_pc_last_seq = s_pc_tmp.seq;
                        screen_pc_monitor_update(s_pc_tmp, g_ui_cfg.pc_name, g_ui_cfg.time_fmt_12h != 0, now);
                    }
                    if (g_current_scr == SCR_PORTFOLIO && g_ui_cfg.port_count > PORT_PAGE_SIZE &&
                        !any_overlay_active() && !s_night_ambient_shown && !s_standby) {
                        const unsigned long half_ms = (rot_ms >= 4000UL) ? (rot_ms / 2UL) : 5000UL;
                        int want_page = 0;
                        if (rot_active) {
                            want_page = ((now - s_last_rotate) >= half_ms) ? 1 : 0;
                        } else if (!s_remote_paused) {
                            want_page = (int)(((now - s_last_rotate) / half_ms) % 2UL);
                        }
                        screen_portfolio_set_page(want_page);
                    }
                }

                sync_night_mode(now, false);
                evaluate_macro_alert();

                const bool cal_red_now = cal_highlight_active();
                if (cal_red_now != s_cal_alert_red) {
                    s_cal_alert_red = cal_red_now;
                    if (poster_scr_live && g_current_scr == SCR_CALENDAR) poster_wl_dirty = true;
                    else if (!ui_poster_is_active())
                        s_cal_today = screen_calendar_update(s_cal, s_cal_count, s_cal_state, cal_red_now);
                }

                const uint16_t new_skip = compute_smart_skip_mask();
                if (new_skip != g_ui_skip_mask) {
                    g_ui_skip_mask = new_skip;
                    ui_dots_update();
                    if (poster_scr_live) poster_wl_dirty = true;
                }

                const char* chart_sym = (s_chart_idx >= 0 && s_chart_idx < g_ui_cfg.wl_count)
                                        ? g_ui_cfg.wl[s_chart_idx].symbol : "";
                runtime_set_ui_state(g_current_scr, g_ui_cfg.auto_rotate != 0,
                                     s_remote_paused || !g_ui_cfg.auto_rotate,
                                     s_pinned_scr, s_standby, s_night_ambient_shown, rem_sec, chart_sym,
                                     s_hdr_status_txt, s_wifi_on, g_ui_skip_mask);
            }

            if ((poster_wl_dirty || poster_wl_reset) && ui_poster_is_active() &&
                !ui_poster_overlay_is_active() && !ui_poster_night_is_active()) {
                show_poster_current(now, poster_wl_reset);
            }

            // ---- auto rotation & candle ticker stepping ----
            auto step_chart_ticker = [&]() {
                int nx = next_valid_series(s_chart_idx);
                if (nx >= 0) {
                    if (ui_poster_is_active() && !ui_poster_overlay_is_active()) {
                        s_chart_idx = nx;
                        show_poster_current(now, true);
                    } else {
                        chart_show(nx);
                        schedule_rgb_resync(450);
                    }
                }
            };

            if (s_last_rotate == 0) {
                s_last_rotate = now;
            } else if (g_current_scr == SCR_CHART && n_valid >= 2) {
                if (chart_stepping && (now - s_chart_switch >= dwell_ms)) {
                    if (s_chart_shown < n_valid) {
                        step_chart_ticker();
                        s_chart_shown++;
                        s_chart_switch = now;
                    } else if (rot_active) {
                        // All loaded watchlist tickers have had their full dwell_ms -> leave SCR_CHART
                        s_last_rotate = now;
                        if (s_pending_alert.type != OVL_CMD_NONE && !any_overlay_active()) {
                            OverlayCmd pend = s_pending_alert;
                            s_pending_alert.type = OVL_CMD_NONE;
                            show_active_overlay(pend);
                        } else {
                            const ScreenIndex before = g_current_scr;
                            auto_navigate_next();
                            if (before == SCR_CHART && g_current_scr == SCR_CHART) {
                                // Only SCR_CHART is enabled: loop back to the next ticker
                                step_chart_ticker();
                                s_chart_shown  = 1;
                                s_chart_switch = now;
                            }
                        }
                    } else {
                        // Pinned on SCR_CHART (not paused): loop through tickers continuously
                        step_chart_ticker();
                        s_chart_shown  = 1;
                        s_chart_switch = now;
                    }
                }
            } else if (rot_active && (now - s_last_rotate >= rot_ms)) {
                s_last_rotate = now;
                if (s_pending_alert.type != OVL_CMD_NONE && !any_overlay_active()) {
                    OverlayCmd pend = s_pending_alert;
                    s_pending_alert.type = OVL_CMD_NONE;
                    show_active_overlay(pend);
                } else {
                    const ScreenIndex before = g_current_scr;
                    auto_navigate_next();
                    if (before == g_current_scr && ui_poster_is_active() && !ui_poster_overlay_is_active()) {
                        // Single enabled screen in poster mode: restart progress cycle cleanly
                        show_poster_current(now, true);
                    }
                }
            }

            // Fast live update when PC Monitor telemetry arrives (~1 Hz)
            if (g_current_scr == SCR_PC_MONITOR && !ui_poster_is_active() &&
                !any_overlay_active() && !s_night_ambient_shown && !s_standby) {
                const uint32_t pseq = runtime_pc_telemetry_seq();
                if (pseq != s_pc_last_seq) {
                    runtime_get_pc_telemetry(s_pc_tmp);
                    s_pc_last_seq = s_pc_tmp.seq;
                    screen_pc_monitor_update(s_pc_tmp, g_ui_cfg.pc_name, g_ui_cfg.time_fmt_12h != 0, now);
                }
            }

            // ---- physical BOOT button (GPIO 0) 8-second factory reset ----
            static unsigned long s_boot_down_ms = 0;
            static bool          s_boot_ovl     = false;
            static const unsigned long BOOT_SHOW_MS  = 1500UL;
            static const unsigned long BOOT_RESET_MS = 8000UL;
            if (!ota_manager_is_active()) {
                if (digitalRead(0) == LOW) {
                    if (s_boot_down_ms == 0) s_boot_down_ms = now;
                    const unsigned long held = now - s_boot_down_ms;
                    if (held >= BOOT_SHOW_MS) {
                        if (!s_boot_ovl && (s_standby || s_night_off_active)) {
                            setUpduty(0xFF - app_config_get_brightness());
                        }
                        if (held >= BOOT_RESET_MS) {
                            ui_overlay_show_factory_reset(0, 100);
                            s_boot_ovl = true;
                            example_lvgl_unlock();
                            Serial.println("[BOOT] 8 s hold -> factory reset Wi-Fi & PIN");
                            vTaskDelay(pdMS_TO_TICKS(250));
                            net_config_factory_reset(true);
                            vTaskDelay(pdMS_TO_TICKS(300));
                            ESP.restart();
                            continue;
                        }
                        const uint8_t rem = (uint8_t)((BOOT_RESET_MS - held + 999UL) / 1000UL);
                        const uint8_t pct = (uint8_t)(((held - BOOT_SHOW_MS) * 100UL) / (BOOT_RESET_MS - BOOT_SHOW_MS));
                        ui_overlay_show_factory_reset(rem, pct);
                        s_boot_ovl = true;
                    }
                } else {
                    if (s_boot_ovl) {
                        s_boot_ovl = false;
                        ui_overlay_clear();
                        if (s_standby || s_night_off_active) setUpduty(LCD_PWM_MODE_255);
                    }
                    s_boot_down_ms = 0;
                }
            }

            static unsigned long s_diag = 0;
            if (now - s_diag >= 10000) {
                unsigned long frames = 0, busy = 0;
                lvgl_port_perf_take(&frames, &busy);
                float secs = s_diag ? (now - s_diag) / 1000.0f : 10.0f;
                s_diag = now;
                Serial.printf("[PERF] fps=%.1f avg_frame=%lums | recv=%lu scr=%d heap=%dKB psram=%dKB stack=%d\n",
                              frames / secs, frames ? busy / frames : 0UL, s_total_recv, (int)g_current_scr,
                              ESP.getFreeHeap() / 1024, ESP.getFreePsram() / 1024,
                              uxTaskGetStackHighWaterMark(NULL));
            }

            example_lvgl_unlock();
        }

        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void setup() {
    // Keep backlight off during cold WiFi + ST7701 bring-up (avoids boost-driver inrush)
    lcd_bl_pwm_bsp_init(LCD_PWM_MODE_255);
    Serial.begin(115200);
    delay(500);
    Serial.println("\n=== " FIRMWARE_NAME " v" FIRMWARE_VER " (landscape) ===\n");
    Serial.printf("[Setup] Heap: %dKB  PSRAM: %dKB\n", ESP.getFreeHeap() / 1024, ESP.getFreePsram() / 1024);

    // Load saved settings & network credentials before WiFi/TZ bring-up
    app_config_init();
    net_config_init();

    AppSettings boot_cfg;
    app_config_get(boot_cfg);
    const char* boot_tz = boot_cfg.tz_posix[0] ? boot_cfg.tz_posix : "CET-1CEST,M3.5.0,M10.5.0/3";

    // WiFi must start before LCD DMA to avoid DMA conflict
    char wifi_ssid[NET_SSID_MAX], wifi_pass[NET_PASS_MAX];
    const bool have_wifi = net_config_get_wifi(wifi_ssid, sizeof(wifi_ssid), wifi_pass, sizeof(wifi_pass));
    if (have_wifi) {
        Serial.printf("[Setup] WiFi: %s\n", wifi_ssid);
        Serial.flush();
        WiFi.mode(WIFI_STA);
        WiFi.begin(wifi_ssid, wifi_pass);
        configTzTime(boot_tz, "pool.ntp.org", "time.nist.gov");
        Serial.printf("[Setup] WiFi.begin() OK, TZ=%s\n", boot_cfg.tz_iana);
        Serial.flush();

        for (int i = 0; i < 10 && WiFi.status() != WL_CONNECTED; i++) {
            delay(500);
            Serial.print(".");
        }
        if (WiFi.status() == WL_CONNECTED) Serial.printf(" OK  IP: %s\n", WiFi.localIP().toString().c_str());
        else                               Serial.println(" connecting in background...");
    } else {
        Serial.println("[Setup] No WiFi credentials -> starting SoftAP setup mode");
        wifi_prov_start_ap();
    }

    runtime_state_init();
    data_manager_init();
    fetch_macro_init();
    fetch_calendar_init();
    fetch_candles_init();
    fetch_earnings_init();
    fetch_news_init();
    memset(&s_macro, 0, sizeof(s_macro));
    memset(&s_ndx_index, 0, sizeof(s_ndx_index));
    s_macro.fg_yesterday = -1;
    s_macro.fg_week = -1;
    memset(s_cal, 0, sizeof(s_cal));

    Serial.println("[Setup] Starting LVGL...");
    Serial.flush();
    lvgl_port_set_rotation(boot_cfg.orientation);
    lvgl_port_init();
    // Release GPIO 0 from one-time ST7701 3-wire SPI CS output to INPUT_PULLUP so the
    // physical BOOT button can trigger an 8 s factory reset safely (pull-up keeps CS HIGH).
    pinMode(0, INPUT_PULLUP);
    ota_manager_init();          // confirm OTA image valid (cancels bootloader rollback)
    Serial.printf("[Setup] LVGL started, heap=%dKB psram=%dKB\n", ESP.getFreeHeap() / 1024, ESP.getFreePsram() / 1024);

    s_wifi_on = (WiFi.status() == WL_CONNECTED);

    if (example_lvgl_lock(-1)) {
        ui_apply_config(true);   // fills g_ui_cfg, which the screens read while they are built
        ui_init();
        ui_overlay_init();

        ui_register_screen(SCR_WATCHLIST, screen_watchlist_create());
        ui_register_screen(SCR_MACRO,     screen_macro_create());
        ui_register_screen(SCR_CALENDAR,  screen_calendar_create());
        ui_register_screen(SCR_MOVERS,    screen_movers_create());
        ui_register_screen(SCR_HEATMAP,   screen_heatmap_create());
        ui_register_screen(SCR_CHART,     screen_chart_create());
        ui_register_screen(SCR_PULSE,     screen_pulse_create());
        ui_register_screen(SCR_EARNINGS,  screen_earnings_create());
        ui_register_screen(SCR_PORTFOLIO,  screen_portfolio_create());
        ui_register_screen(SCR_NEWS,       screen_news_create());
        ui_register_screen(SCR_PC_MONITOR, screen_pc_monitor_create());

        ui_set_screen_title(SCR_WATCHLIST,  "WATCHLIST");
        ui_set_screen_title(SCR_MACRO,      "MACRO");
        ui_set_screen_title(SCR_CALENDAR,   "ECONOMIC CALENDAR");
        ui_set_screen_title(SCR_MOVERS,     "NASDAQ MOVERS");
        ui_set_screen_title(SCR_HEATMAP,    "NASDAQ HEATMAP");
        ui_set_screen_title(SCR_PULSE,      "GLOBAL PULSE");
        ui_set_screen_title(SCR_EARNINGS,   "EARNINGS CALENDAR");
        ui_set_screen_title(SCR_PORTFOLIO,  "PORTFOLIO P&L");
        ui_set_screen_title(SCR_NEWS,       "MARKET NEWS");
        ui_set_screen_title(SCR_PC_MONITOR, "PC MONITOR");
        ui_set_screen_badge(SCR_CALENDAR,  "US \xC2\xB7 MED + HIGH", COL_YELLOW);
        chart_show(-1);   // placeholders + "WAITING FOR DATA"

        // start on the first enabled screen
        ScreenIndex first_scr = SCR_WATCHLIST;
        for (int i = 0; i < SCR_COUNT; i++)
            if (app_config_is_screen_active((ScreenIndex)i)) { first_scr = (ScreenIndex)i; break; }
        ui_show_screen(first_scr);
        update_status(millis());
        if (g_ui_cfg.ui_style == UI_STYLE_POSTER && ui_poster_is_screen_supported(first_scr)) {
            show_poster_current(millis(), true);
        }

        if (wifi_prov_is_ap_active()) {
            char ap[24];
            wifi_prov_ap_ssid(ap, sizeof(ap));
            ui_overlay_show_wifi_setup(ap);
        }

        Serial.printf("[Setup] UI done, heap=%dKB psram=%dKB\n", ESP.getFreeHeap() / 1024, ESP.getFreePsram() / 1024);
        example_lvgl_unlock();
    } else {
        Serial.println("[Setup] ERROR: LVGL lock failed!");
    }

    // Let LVGL flush the first frame, resync RGB GDMA at VSYNC after all setup PSRAM allocs,
    // then enable the backlight.
    delay(60);
    lvgl_port_rgb_restart();
    delay(40);
    setUpduty(0xFF - app_config_get_brightness());

    task_manager_init();
    api_server_init();
    Serial.println("[Setup] Data + API tasks started on Core 0");

    // Priority 3 (below LVGL's priority 5 on Core 1) so data updates never preempt animations
    xTaskCreatePinnedToCore(ui_consumer_task, "ui_cons", 8192, NULL, 3, NULL, 1);
    Serial.println("[Setup] UI consumer task started on Core 1");
    Serial.printf("[Setup] Complete! heap=%dKB\n", ESP.getFreeHeap() / 1024);
    Serial.flush();
}

void loop() {
    delay(1000);
}
