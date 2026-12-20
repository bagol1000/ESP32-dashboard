#include <WiFi.h>
#include <HTTPClient.h>
#include "lvgl.h"
#include "user_config.h"
#include "lvgl_port.h"
#include "lcd_bl_pwm_bsp.h"

#include "secrets.h"
#include "config.h"
#include "app_config.h"
#include "runtime_state.h"
#include "api_server.h"
#include "market_hours.h"
#include "data_manager.h"
#include "fetch_macro.h"
#include "fetch_calendar.h"
#include "fetch_candles.h"
#include "task_manager.h"
#include "ui_common.h"
#include "ui_overlay.h"
#include "screen_macro.h"
#include "screen_watchlist.h"
#include "screen_calendar.h"
#include "screen_movers.h"
#include "screen_heatmap.h"
#include "screen_chart.h"

// ---- UI-task state (only touched by ui_consumer_task, or by setup() before it starts) ----

static uint32_t      s_ui_gen = 0;                 // app_config generation g_ui_cfg was loaded from

static AssetData     s_wl_cache[WL_MAX];           // index = watchlist position
static unsigned long s_wl_quote_ms[WL_MAX];        // millis() of the last quote, 0 = none yet

static AssetData     s_nasdaq_cache[ALL_STOCK_MAX];
static int           s_nasdaq_count = 0;
static unsigned long s_stock_quote_ms = 0;         // millis() of the last Finnhub quote
static AssetData     s_ndx_index;                  // ^NDX benchmark quote for heatmap & movers breadth

static MacroData     s_macro;
static CalendarEvent s_cal[MAX_CAL_EVENTS];
static int           s_cal_count = 0;
static CalendarState s_cal_state = CAL_LOADING;
static int           s_cal_today = 0;              // events shown on the calendar screen

static bool          s_wifi_on = false;
static char          s_hdr_status_txt[24] = "LOADING";
static bool          s_remote_paused = false;
static int8_t        s_pinned_scr = -1;
static bool          s_standby = false;

// Candle screen state: during each visit, shows every loaded watchlist ticker for
// g_ui_cfg.chart_dwell_sec in sequence, then advances to the next screen.
static bool          s_series_valid[WL_MAX] = {false};
static CandleSeries  s_series_tmp;          // scratch copy (too big for the task stack)
static int           s_chart_idx = -1;      // watchlist index currently on the candle screen
static int           s_chart_shown = 0;     // 1..n_valid tickers shown during the current visit
static unsigned long s_chart_switch = 0;    // millis() when the current ticker appeared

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
    screen_chart_show(idx < 0 ? 0 : idx, s_series_tmp);
    chart_set_title();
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

    const bool chart_flags_changed = !first && (old.chart_flags != g_ui_cfg.chart_flags);
    const bool rot_changed         = !first && (old.orientation != g_ui_cfg.orientation);
    const bool resumed_rotate      = !first && !old.auto_rotate && g_ui_cfg.auto_rotate;

    if (rot_changed) {
        lvgl_port_set_rotation(g_ui_cfg.orientation);
    }

    if (first) {
        memset(s_wl_cache, 0, sizeof(s_wl_cache));
        memset(s_wl_quote_ms, 0, sizeof(s_wl_quote_ms));
        memset(s_nasdaq_cache, 0, sizeof(s_nasdaq_cache));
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

        screen_watchlist_apply_config();
        for (int i = 0; i < g_ui_cfg.wl_count; i++) {
            if (s_wl_cache[i].valid)
                screen_watchlist_update(i, s_wl_cache[i].price, s_wl_cache[i].change_pct);
            if (s_series_valid[i] && load_series(i))
                screen_watchlist_update_series(i, s_series_tmp);
        }
        if (interval_changed) chart_show(-1);
        else                  chart_show(new_chart_idx >= 0 ? new_chart_idx : next_valid_series(-1));
    } else {
        if (layout_changed) {
            screen_watchlist_apply_config();
            for (int i = 0; i < g_ui_cfg.wl_count; i++) {
                if (s_wl_cache[i].valid)
                    screen_watchlist_update(i, s_wl_cache[i].price, s_wl_cache[i].change_pct);
                if (s_series_valid[i] && load_series(i))
                    screen_watchlist_update_series(i, s_series_tmp);
            }
        }
        if (chart_flags_changed) {
            chart_show(s_chart_idx);
        }
    }

    if (!first) {
        if (old.brightness != g_ui_cfg.brightness) {
            s_standby = false;
            runtime_apply_live_brightness(g_ui_cfg.brightness, true);
        }
        ui_dots_update();
        if (s_pinned_scr >= 0 && !app_config_is_screen_active((ScreenIndex)s_pinned_scr)) s_pinned_scr = -1;
        if (s_pinned_scr < 0 && !app_config_is_screen_active(g_current_scr)) ui_navigate_next();
        if (DBG) Serial.printf("[UI] Settings applied (generation %lu)\n", (unsigned long)s_ui_gen);
    }
    return resumed_rotate;
}

static void set_hdr_status(const char* txt, uint32_t col, bool pulse) {
    strncpy(s_hdr_status_txt, txt, sizeof(s_hdr_status_txt) - 1);
    s_hdr_status_txt[sizeof(s_hdr_status_txt) - 1] = '\0';
    ui_header_set_status(txt, col, pulse);
}

// Header status for the screen that is showing: LIVE only while the relevant market trades
// and quotes keep arriving.
static void update_status(unsigned long now_ms) {
    if (!s_wifi_on) { set_hdr_status("OFFLINE", COL_DOWN, false); return; }
    if (g_current_scr == SCR_MACRO || g_current_scr == SCR_CALENDAR) {   // hourly data, no session
        set_hdr_status("ONLINE", COL_LABEL, false);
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

    if (needs_clock && t < 1700000000) { set_hdr_status("SYNCING", COL_LABEL, false); return; }

    switch (ses) {
        case SES_OPEN:
            if (last_quote != 0 && now_ms - last_quote < QUOTE_STALE_MS)
                set_hdr_status("LIVE", COL_UP, true);
            else if (last_quote == 0)
                set_hdr_status("LOADING", COL_LABEL, false);
            else
                set_hdr_status("DELAYED", COL_YELLOW, false);
            break;
        case SES_PRE:   set_hdr_status("PRE-MARKET", COL_YELLOW, false);  break;
        case SES_AFTER: set_hdr_status("AFTER-HOURS", COL_ORANGE, false); break;
        default:        set_hdr_status("MARKET CLOSED", COL_DIM, false);  break;
    }
}

static void ui_consumer_task(void* p) {
    if (DBG) Serial.println("[UIConsumer] Started");

    unsigned long s_last_clock  = 0;
    unsigned long s_last_rotate = 0;
    unsigned long s_total_recv  = 0;
    unsigned long s_last_minute = 0;
    ScreenIndex   s_prev_scr    = g_current_scr;
    bool          s_enter_anim  = false;   // trigger per-screen entry animation right after slide

    // Pending flags persist across iterations so queue draining never stalls while
    // widget updates are briefly deferred during a screen transition animation.
    bool got_stock = false, got_index = false, got_macro = false, got_cal = false;
    bool got_wl[WL_MAX] = {false};
    bool got_series[WL_MAX] = {false};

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
                        if (!was_on && s_wifi_on) lvgl_port_rgb_restart();
                        break;
                    }
                    case MSG_CANDLES:
                        if (msg.payload.index >= 0 && msg.payload.index < WL_MAX)
                            got_series[msg.payload.index] = true;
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
            example_lvgl_unlock();
        }

        if (example_lvgl_lock(-1)) {
            unsigned long now = millis();

            // ---- remote control commands from POST /api/v1/control ----
            bool ctrl_handled = false;
            if (runtime_take_standby_cleared()) {
                s_standby = false;
                s_last_rotate = now;
                s_chart_switch = now;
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
                        break;
                    case CTRL_STANDBY: {
                        s_standby = (cmd.flag < 0) ? !s_standby : (cmd.flag != 0);
                        runtime_apply_live_brightness(s_standby ? 0 : g_ui_cfg.brightness, false);
                        if (!s_standby) { s_last_rotate = now; s_chart_switch = now; }
                        break;
                    }
                    default: break;
                }
            }

            // ---- overlay commands (Message / Pomodoro / Alert / Clear) ----
            OverlayCmd ovl;
            if (runtime_take_overlay(ovl)) {
                ctrl_handled = true;
                switch (ovl.type) {
                    case OVL_CMD_MESSAGE:
                        ui_overlay_show_message(ovl.text, ovl.duration_sec);
                        break;
                    case OVL_CMD_POMODORO:
                        ui_overlay_show_pomodoro(ovl.label, ovl.total_sec, ovl.remaining_sec, ovl.running);
                        break;
                    case OVL_CMD_ALERT:
                        ui_overlay_show_alert(ovl.text, ovl.change_pct, ovl.price, ovl.duration_sec);
                        break;
                    case OVL_CMD_CLEAR:
                        ui_overlay_clear();
                        s_last_rotate = now;
                        s_chart_switch = now;
                        break;
                    default: break;
                }
            }
            ui_overlay_tick(now);

            for (int i = 0; i < g_ui_cfg.wl_count; i++) {
                if (got_wl[i]) {
                    got_wl[i] = false;
                    if (s_wl_cache[i].valid)
                        screen_watchlist_update(i, s_wl_cache[i].price, s_wl_cache[i].change_pct);
                }
            }
            screen_watchlist_tick(now);

            if (got_stock) {
                got_stock = false;
                if (s_nasdaq_count >= 2) screen_movers_update(s_nasdaq_cache, s_nasdaq_count);
                if (s_nasdaq_count >= 1) screen_heatmap_update(s_nasdaq_cache, s_nasdaq_count);
            }

            if (got_index) {
                got_index = false;
                screen_heatmap_set_index(s_ndx_index);
                screen_movers_set_index(s_ndx_index);
            }

            for (int i = 0; i < g_ui_cfg.wl_count; i++) {
                if (!got_series[i]) continue;
                got_series[i] = false;
                if (load_series(i)) {
                    s_series_valid[i] = true;
                    screen_watchlist_update_series(i, s_series_tmp);
                    if (i == s_chart_idx || s_chart_idx < 0) chart_show(i);
                }
            }

            if (got_macro) {
                got_macro = false;
                screen_macro_update(s_macro);
            }

            // Calendar: on new data, and once a minute so "next"/past markers, countdowns and day change stay current
            const bool minute_tick = (now - s_last_minute >= 60000 || s_last_minute == 0);
            if (minute_tick) s_last_minute = now;
            if (got_cal) {
                const bool ok = get_cached_calendar(s_cal, MAX_CAL_EVENTS, &s_cal_count);
                s_cal_state = ok ? CAL_OK : CAL_FAILED;
            }
            if (got_cal || minute_tick) {
                got_cal = false;
                s_cal_today = screen_calendar_update(s_cal, s_cal_count, s_cal_state);
            }
            if (minute_tick) screen_watchlist_update_markets(time(NULL));

            // ---- screen enter & candle ticker cycling ----
            // Each visit to SCR_CHART displays every valid watchlist ticker for chart_dwell_sec
            // (e.g. 8 tickers x 5 s = 40 s), then transitions cleanly to the next screen.
            const bool scr_changed = g_current_scr != s_prev_scr;
            if (scr_changed) {
                if (g_current_scr == SCR_CHART) {
                    if (s_chart_idx < 0 || s_chart_idx >= g_ui_cfg.wl_count || !s_series_valid[s_chart_idx]) {
                        int nx = next_valid_series(-1);
                        if (nx >= 0) chart_show(nx);
                    }
                    s_chart_shown  = 1;
                    s_chart_switch = now;
                    s_last_rotate  = now;
                } else if (s_prev_scr == SCR_CHART) {
                    // Preload next ticker silently so the next visit starts on the following symbol
                    int nx = next_valid_series(s_chart_idx);
                    if (nx >= 0) chart_show(nx);
                }
                s_enter_anim = true;
                s_prev_scr = g_current_scr;
            }
            if (s_enter_anim) {
                s_enter_anim = false;
                if (g_current_scr == SCR_MACRO)       screen_macro_on_enter();
                else if (g_current_scr == SCR_MOVERS) screen_movers_on_enter();
            }

            const bool rot_active = g_ui_cfg.auto_rotate && !s_remote_paused && s_pinned_scr < 0 &&
                                    !s_standby && !ui_overlay_is_active();
            // On Candles, ticker stepping also runs while SCR_CHART is pinned (stops only on pause/standby/overlay)
            const bool chart_stepping = g_ui_cfg.auto_rotate && !s_remote_paused &&
                                        !s_standby && !ui_overlay_is_active();

            const unsigned long dwell_ms = (unsigned long)g_ui_cfg.chart_dwell_sec * 1000UL;
            const int           n_valid  = valid_series_count();

            // Initialize timer if SCR_CHART was the boot screen
            if (g_current_scr == SCR_CHART && s_chart_switch == 0) {
                s_chart_shown  = 1;
                s_chart_switch = now;
            }

            // Compute current screen dwell target (shared by progress bar and auto-rotation)
            unsigned long rot_ms = (unsigned long)g_ui_cfg.rotation_sec * 1000UL;
            if (g_current_scr == SCR_CALENDAR && s_cal_today == 0 && rot_ms > 6000UL) rot_ms = 6000UL;
            if (g_current_scr == SCR_CHART) {
                if (n_valid == 0 && rot_ms > 6000UL) rot_ms = 6000UL;
                else if (n_valid >= 2)               rot_ms = (unsigned long)n_valid * dwell_ms;
                else if (n_valid == 1 && dwell_ms > rot_ms) rot_ms = dwell_ms;
            }

            // ---- header: clock + status + progress bar (1x/s, and right away when the screen changes) ----
            if (now - s_last_clock >= 1000 || scr_changed || ctrl_handled) {
                if (now - s_last_clock >= 1000) {
                    s_last_clock = now;
                    ui_header_update_clock();
                    ui_header_status_tick();
                }
                update_status(now);
                uint16_t rem_sec = 0;
                if (g_current_scr == SCR_CHART && n_valid >= 2 && rot_active && rot_ms > 0) {
                    unsigned long cur_el = now - s_chart_switch;
                    if (cur_el > dwell_ms) cur_el = dwell_ms;
                    unsigned long shown_done = (s_chart_shown > 0) ? (unsigned long)(s_chart_shown - 1) : 0UL;
                    unsigned long el = shown_done * dwell_ms + cur_el;
                    if (el > rot_ms) el = rot_ms;
                    uint8_t pct = (uint8_t)(el * 100UL / rot_ms);
                    rem_sec = (el >= rot_ms) ? 0 : (uint16_t)((rot_ms - el + 999UL) / 1000UL);
                    ui_header_set_progress(pct);
                } else if (rot_active && s_last_rotate > 0 && rot_ms > 0) {
                    unsigned long el = now - s_last_rotate;
                    uint8_t pct = (el >= rot_ms) ? 100 : (uint8_t)(el * 100UL / rot_ms);
                    rem_sec = (el >= rot_ms) ? 0 : (uint16_t)((rot_ms - el + 999UL) / 1000UL);
                    ui_header_set_progress(pct);
                } else {
                    ui_header_set_progress(0);
                }
                const char* chart_sym = (s_chart_idx >= 0 && s_chart_idx < g_ui_cfg.wl_count)
                                        ? g_ui_cfg.wl[s_chart_idx].symbol : "";
                runtime_set_ui_state(g_current_scr, g_ui_cfg.auto_rotate != 0,
                                     s_remote_paused || !g_ui_cfg.auto_rotate,
                                     s_pinned_scr, s_standby, rem_sec, chart_sym,
                                     s_hdr_status_txt, s_wifi_on);
            }

            // ---- auto rotation & candle ticker stepping ----
            if (s_last_rotate == 0) {
                s_last_rotate = now;
            } else if (g_current_scr == SCR_CHART && n_valid >= 2) {
                if (chart_stepping && (now - s_chart_switch >= dwell_ms)) {
                    if (s_chart_shown < n_valid) {
                        int nx = next_valid_series(s_chart_idx);
                        if (nx >= 0) chart_show(nx);
                        s_chart_shown++;
                        s_chart_switch = now;
                    } else if (rot_active) {
                        // All loaded watchlist tickers have had their full dwell_ms -> leave SCR_CHART
                        s_last_rotate = now;
                        const ScreenIndex before = g_current_scr;
                        ui_navigate_next();
                        if (before == SCR_CHART && g_current_scr == SCR_CHART) {
                            // Only SCR_CHART is enabled: loop back to the next ticker
                            int nx = next_valid_series(s_chart_idx);
                            if (nx >= 0) chart_show(nx);
                            s_chart_shown  = 1;
                            s_chart_switch = now;
                        }
                    } else {
                        // Pinned on SCR_CHART (not paused): loop through tickers continuously
                        int nx = next_valid_series(s_chart_idx);
                        if (nx >= 0) chart_show(nx);
                        s_chart_shown  = 1;
                        s_chart_switch = now;
                    }
                }
            } else if (rot_active && (now - s_last_rotate >= rot_ms)) {
                s_last_rotate = now;
                ui_navigate_next();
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

    // WiFi must start before LCD DMA to avoid DMA conflict
    Serial.printf("[Setup] WiFi: %s\n", WIFI_SSID);
    Serial.flush();
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    // configTzTime with POSIX string handles DST automatically (configTime(0,0,...) does not)
    configTzTime("CET-1CEST,M3.5.0,M10.5.0/3", "pool.ntp.org", "time.nist.gov");
    Serial.println("[Setup] WiFi.begin() OK, TZ=Europe/Warsaw");
    Serial.flush();

    for (int i = 0; i < 10 && WiFi.status() != WL_CONNECTED; i++) {
        delay(500);
        Serial.print(".");
    }
    if (WiFi.status() == WL_CONNECTED) Serial.printf(" OK  IP: %s\n", WiFi.localIP().toString().c_str());
    else                               Serial.println(" connecting in background...");

    app_config_init();           // settings + theme colours: must run before any UI is built
    runtime_state_init();
    data_manager_init();
    fetch_macro_init();
    fetch_calendar_init();
    fetch_candles_init();
    memset(&s_macro, 0, sizeof(s_macro));
    memset(&s_ndx_index, 0, sizeof(s_ndx_index));
    s_macro.fg_yesterday = -1;
    s_macro.fg_week = -1;
    memset(s_cal, 0, sizeof(s_cal));

    Serial.println("[Setup] Starting LVGL...");
    Serial.flush();
    {
        AppSettings boot_cfg;
        app_config_get(boot_cfg);
        lvgl_port_set_rotation(boot_cfg.orientation);
    }
    lvgl_port_init();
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

        ui_set_screen_title(SCR_WATCHLIST, "WATCHLIST");
        ui_set_screen_title(SCR_MACRO,     "MACRO");
        ui_set_screen_title(SCR_CALENDAR,  "ECONOMIC CALENDAR");
        ui_set_screen_title(SCR_MOVERS,    "NASDAQ MOVERS");
        ui_set_screen_title(SCR_HEATMAP,   "NASDAQ HEATMAP");
        ui_set_screen_badge(SCR_CALENDAR,  "US \xC2\xB7 MED + HIGH", COL_YELLOW);
        chart_show(-1);   // placeholders + "WAITING FOR DATA"

        // start on the first enabled screen
        ScreenIndex first_scr = SCR_WATCHLIST;
        for (int i = 0; i < SCR_COUNT; i++)
            if (app_config_is_screen_active((ScreenIndex)i)) { first_scr = (ScreenIndex)i; break; }
        ui_show_screen(first_scr);
        update_status(millis());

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
