#include <Arduino.h>
#include <WiFi.h>
#include "task_manager.h"
#include "data_manager.h"
#include "fetch_macro.h"
#include "fetch_calendar.h"
#include "fetch_candles.h"
#include "fetch_earnings.h"
#include "fetch_news.h"
#include "app_config.h"
#include "net_config.h"
#include "wifi_prov.h"
#include "ota_manager.h"
#include "ui_common.h"
#include "ui_overlay.h"
#include "runtime_state.h"
#include "secrets.h"

QueueHandle_t g_data_queue = NULL;

static volatile bool s_wifi_ok = false;

// Settings snapshot owned by the data task (reloaded when app_config's generation changes)
static AppSettings s_cfg;
static uint32_t    s_cfg_gen = 0;

// Schedule: millis() at which each job is due again
static unsigned long s_due_quotes   = 0;   // watchlist-only quotes (crypto, non-US stocks)
static unsigned long s_due_stocks   = 0;   // Finnhub burst
static unsigned long s_due_macro    = 0;
static unsigned long s_due_calendar = 0;
static unsigned long s_due_pulse    = 0;
static unsigned long s_due_earnings = 0;
static unsigned long s_due_news     = 0;
static unsigned long s_due_port     = 0;
static unsigned long s_t_finnhub    = 0;   // last Finnhub request

static bool          s_fill_watchlist = false;   // after boot / new settings: load dirty charts & tiles first
static bool          s_wl_dirty[WL_MAX] = {false}; // slots that still need initial quote+candle fetch
static bool          s_fill_movers    = true;    // on boot: fill remaining NASDAQ movers before periodic refreshes
static bool          s_fill_index     = true;    // on boot: fetch NASDAQ-100 benchmark quote once right away
static bool          s_fill_pulse     = true;    // on boot / slot change: fetch 6 Global Pulse quotes
static bool          s_fill_earnings  = false;   // when SCR_EARNINGS enabled or settings changed
static bool          s_fill_news      = false;   // when SCR_NEWS enabled or settings changed
static bool          s_fill_port      = false;   // when SCR_PORTFOLIO enabled or positions changed

static bool is_due(unsigned long now, unsigned long due) { return (long)(now - due) >= 0; }
static bool config_changed() { return app_config_generation() != s_cfg_gen; }

// Adopt the current settings: only refetch newly added symbols (or all when interval changes).
static void load_config(bool first) {
    const AppSettings prev = s_cfg;
    s_cfg_gen = app_config_generation();
    app_config_get(s_cfg);

    const bool interval_changed = first || strcmp(prev.interval, s_cfg.interval) != 0;
    const bool wl_changed = first ||
        prev.wl_count != s_cfg.wl_count ||
        memcmp(prev.wl, s_cfg.wl, sizeof(prev.wl)) != 0;
    const bool pulse_changed = first ||
        memcmp(prev.pulse_slots, s_cfg.pulse_slots, sizeof(prev.pulse_slots)) != 0;
    if (pulse_changed) {
        s_fill_pulse = true;
        s_due_pulse  = millis();
    }

    const bool earn_on = app_config_screen_enabled(s_cfg, SCR_EARNINGS);
    const bool earn_changed = first || wl_changed ||
        (!app_config_screen_enabled(prev, SCR_EARNINGS) && earn_on) ||
        prev.earn_days_before != s_cfg.earn_days_before ||
        prev.earn_custom_count != s_cfg.earn_custom_count ||
        memcmp(prev.earn_custom, s_cfg.earn_custom, sizeof(prev.earn_custom)) != 0;
    if (earn_on && earn_changed) {
        s_fill_earnings = true;
        s_due_earnings  = millis();
    }

    const bool news_on = app_config_screen_enabled(s_cfg, SCR_NEWS);
    const bool news_changed = first ||
        (!app_config_screen_enabled(prev, SCR_NEWS) && news_on) ||
        prev.news_cats != s_cfg.news_cats ||
        prev.news_count != s_cfg.news_count;
    if (news_on && news_changed) {
        s_fill_news = true;
        s_due_news  = millis();
    }

    const bool port_on = app_config_screen_enabled(s_cfg, SCR_PORTFOLIO);
    const bool port_changed = first ||
        (!app_config_screen_enabled(prev, SCR_PORTFOLIO) && port_on) ||
        prev.port_count != s_cfg.port_count ||
        memcmp(prev.port, s_cfg.port, sizeof(prev.port)) != 0;
    if (port_on && port_changed && s_cfg.port_count > 0) {
        s_fill_port = true;
        s_due_port  = millis();
    }

    if (interval_changed || wl_changed) {
        fetch_candles_configure(s_cfg);
        runtime_state_sync_watchlist(s_cfg, interval_changed);

        bool any_dirty = false;
        memset(s_wl_dirty, 0, sizeof(s_wl_dirty));
        for (int i = 0; i < s_cfg.wl_count; i++) {
            if (first || interval_changed) {
                s_wl_dirty[i] = true;
                any_dirty = true;
            } else {
                bool existed = false;
                for (int j = 0; j < prev.wl_count; j++) {
                    if (prev.wl[j].kind == s_cfg.wl[i].kind &&
                        strcmp(prev.wl[j].symbol, s_cfg.wl[i].symbol) == 0) {
                        existed = true;
                        break;
                    }
                }
                if (!existed) {
                    s_wl_dirty[i] = true;
                    any_dirty = true;
                }
            }
        }

        if (any_dirty) {
            const unsigned long now = millis();
            if (first) {
                s_due_quotes = now;
                s_due_stocks = now;
            }
            s_fill_watchlist = true;
            runtime_set_loading(s_fill_watchlist, s_fill_movers);
        }
        if (DBG) Serial.printf("[TaskData] Config applied: %d symbols, interval %s (dirty=%d)\n",
                               s_cfg.wl_count, s_cfg.interval, any_dirty ? 1 : 0);
    }
}

static int find_wl_us_stock(const char* sym) {
    for (int i = 0; i < s_cfg.wl_count; i++) {
        if (s_cfg.wl[i].kind == KIND_STOCK && !app_config_uses_yahoo_quote(s_cfg.wl[i]) &&
            strcmp(s_cfg.wl[i].symbol, sym) == 0)
            return i;
    }
    return -1;
}

static void send_asset(DataMsgType type, const AssetData& d) {
    DataMessage m;
    m.type = type;
    m.payload.asset = d;
    task_manager_send(m, 50);
}

static void fetch_pulse_slots() {
    for (int i = 0; i < PULSE_SLOTS && !config_changed(); i++) {
        if (WiFi.status() != WL_CONNECTED) return;
        const PulseMeta* pm = app_config_pulse_meta(s_cfg.pulse_slots[i]);
        if (!pm || !pm->yahoo) continue;
        AssetData d;
        memset(&d, 0, sizeof(d));
        if (fetch_yahoo_quote(pm->yahoo, d) == FETCH_OK) {
            DataMessage m;
            m.type = MSG_PULSE;
            m.payload.pulse.slot  = (uint8_t)i;
            m.payload.pulse.asset = d;
            task_manager_send(m, 50);
            if (strcmp(pm->yahoo, "^NDX") == 0) send_asset(MSG_INDEX, d);
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

static void fetch_portfolio_extra_quotes() {
    for (int i = 0; i < s_cfg.port_count && i < PORT_MAX && !config_changed(); i++) {
        if (WiFi.status() != WL_CONNECTED) return;
        const PortfolioPos& p = s_cfg.port[i];
        // Skip symbols already covered by the watchlist (UI reuses s_wl_cache directly)
        bool on_wl = false;
        for (int j = 0; j < s_cfg.wl_count; j++) {
            if (s_cfg.wl[j].kind == p.kind && strcasecmp(s_cfg.wl[j].symbol, p.symbol) == 0) {
                on_wl = true;
                break;
            }
        }
        if (on_wl) continue;

        WlEntry e;
        memset(&e, 0, sizeof(e));
        strncpy(e.symbol, p.symbol, WL_SYMBOL_LEN - 1);
        e.kind   = p.kind;
        e.market = p.market;

        AssetData d;
        memset(&d, 0, sizeof(d));
        FetchResult fr;
        if (p.kind == KIND_CRYPTO) {
            char pair[WL_SYMBOL_LEN + 5];
            snprintf(pair, sizeof(pair), "%sUSDT", p.symbol);
            fr = fetch_crypto(pair, p.symbol, d);
        } else if (app_config_uses_yahoo_quote(e)) {
            fr = fetch_yahoo_quote(p.symbol, d);
        } else {
            const unsigned long elapsed = millis() - s_t_finnhub;
            if (elapsed < FINNHUB_SPACING_MS) vTaskDelay(pdMS_TO_TICKS(FINNHUB_SPACING_MS - elapsed));
            fr = fetch_stock(p.symbol, d);
            s_t_finnhub = millis();
        }
        if (fr == FETCH_OK) {
            DataMessage m;
            m.type = MSG_PORTFOLIO;
            m.payload.pulse.slot  = (uint8_t)i;
            m.payload.pulse.asset = d;
            task_manager_send(m, 50);
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

// Fetches one due candle series (if any) and notifies the UI. Returns true if it fetched.
static bool run_due_candles() {
    int idx = candles_next_due(millis());
    if (idx < 0) return false;
    const bool ok = (fetch_candles(idx) == FETCH_OK);
    if (idx < s_cfg.wl_count) runtime_report_candles(idx, s_cfg.wl[idx].symbol, ok || fetch_candles_is_valid(idx));
    if (ok) {
        DataMessage m;
        m.type = MSG_CANDLES;
        m.payload.index = idx;
        task_manager_send(m, 50);
    }
    return true;
}

// Finnhub allows 60 req/min: keep >= FINNHUB_SPACING_MS between calls. Instead of idling,
// use the wait for at most one due candle fetch (Yahoo/Binance are not rate limited here).
static void pace_finnhub() {
    if (millis() - s_t_finnhub < FINNHUB_SPACING_MS) run_due_candles();
    unsigned long elapsed = millis() - s_t_finnhub;
    if (elapsed < FINNHUB_SPACING_MS) vTaskDelay(pdMS_TO_TICKS(FINNHUB_SPACING_MS - elapsed));
    s_t_finnhub = millis();
}

// Symbols for one Finnhub burst: optionally US watchlist stocks first, then the movers pool (no duplicates).
static char s_burst[ALL_STOCK_MAX][WL_SYMBOL_LEN];

static int build_burst(bool include_wl) {
    int n = 0;
    if (include_wl) {
        for (int i = 0; i < s_cfg.wl_count; i++)
            if (s_cfg.wl[i].kind == KIND_STOCK && !app_config_uses_yahoo_quote(s_cfg.wl[i]))
                strcpy(s_burst[n++], s_cfg.wl[i].symbol);
    }
    for (int i = 0; i < NASDAQ_POOL_COUNT; i++) {
        bool dup = false;
        for (int j = 0; j < s_cfg.wl_count && !dup; j++)
            dup = (s_cfg.wl[j].kind == KIND_STOCK && !app_config_uses_yahoo_quote(s_cfg.wl[j]) &&
                   strcmp(s_cfg.wl[j].symbol, NASDAQ_POOL[i]) == 0);
        if (!dup) strcpy(s_burst[n++], NASDAQ_POOL[i]);
    }
    return n;
}

// Right after boot (or a settings change) fill all watchlist charts and quotes one by one,
// then retry any candle series that failed transiently before moving on to other screens.
static void fill_watchlist() {
    bool candle_ok[WL_MAX] = {false};

    for (int i = 0; i < s_cfg.wl_count && !config_changed(); i++) {
        if (!s_wl_dirty[i]) { candle_ok[i] = true; continue; }
        if (WiFi.status() != WL_CONNECTED) return;   // stays pending, retried when WiFi is back
        const WlEntry& e = s_cfg.wl[i];

        if (fetch_candles(i) == FETCH_OK) {
            candle_ok[i] = true;
            runtime_report_candles(i, e.symbol, true);
            DataMessage m;
            m.type = MSG_CANDLES;
            m.payload.index = i;
            task_manager_send(m, 50);
        } else {
            runtime_report_candles(i, e.symbol, false);
        }

        AssetData d;
        memset(&d, 0, sizeof(d));
        if (e.kind == KIND_CRYPTO) {
            char pair[WL_SYMBOL_LEN + 5];
            snprintf(pair, sizeof(pair), "%sUSDT", e.symbol);
            const FetchResult fr = fetch_crypto(pair, e.symbol, d);
            runtime_report_quote(i, e.symbol, &d, fr, millis());
            if (fr == FETCH_OK) send_asset(MSG_CRYPTO, d);
        } else if (app_config_uses_yahoo_quote(e)) {
            vTaskDelay(pdMS_TO_TICKS(250));   // pace after Yahoo candles request above
            FetchResult fr = fetch_yahoo_quote(e.symbol, d);
            if (fr != FETCH_OK && WiFi.status() == WL_CONNECTED && !config_changed()) {
                vTaskDelay(pdMS_TO_TICKS(350));
                fr = fetch_yahoo_quote(e.symbol, d);
            }
            runtime_report_quote(i, e.symbol, &d, fr, millis());
            if (fr == FETCH_OK) send_asset(MSG_CRYPTO, d);
        } else {
            // Finnhub: keep the 60 req/min spacing (the chart fetch above usually covers it)
            const unsigned long elapsed = millis() - s_t_finnhub;
            if (elapsed < FINNHUB_SPACING_MS) vTaskDelay(pdMS_TO_TICKS(FINNHUB_SPACING_MS - elapsed));
            const FetchResult fr = fetch_stock(e.symbol, d);
            s_t_finnhub = millis();
            runtime_report_quote(i, e.symbol, &d, fr, millis());
            if (fr == FETCH_OK) send_asset(MSG_STOCK, d);
        }
        s_wl_dirty[i] = false;
    }

    // Immediate single retry pass for any chart series that failed during initial load
    for (int i = 0; i < s_cfg.wl_count && !config_changed(); i++) {
        if (candle_ok[i]) continue;
        if (WiFi.status() != WL_CONNECTED) return;
        vTaskDelay(pdMS_TO_TICKS(200));
        if (fetch_candles(i) == FETCH_OK) {
            runtime_report_candles(i, s_cfg.wl[i].symbol, true);
            DataMessage m;
            m.type = MSG_CANDLES;
            m.payload.index = i;
            task_manager_send(m, 50);
        }
    }

    if (config_changed()) return;   // new settings arrived meanwhile: start over with them
    s_fill_watchlist = false;
    runtime_set_loading(s_fill_watchlist, s_fill_movers);
    s_due_quotes = millis() + FETCH_CRYPTO_MS;
    if (DBG) Serial.printf("[TaskData] Watchlist & charts filled, heap=%dKB\n", ESP.getFreeHeap() / 1024);
}

static void task_data(void* p) {
    while (WiFi.status() != WL_CONNECTED) {
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    vTaskDelay(pdMS_TO_TICKS(2000));   // let connection stabilize

    if (DBG) Serial.printf("[TaskData] Started, heap=%dKB\n", ESP.getFreeHeap() / 1024);
    load_config(true);

    for (;;) {
        if (config_changed()) load_config(false);
        if (runtime_take_refresh_request()) {
            const unsigned long now = millis();
            s_due_quotes = now;
            s_due_stocks = now;
            s_due_pulse  = now;
            s_fill_pulse = true;
            if (app_config_screen_enabled(s_cfg, SCR_EARNINGS))  { s_fill_earnings = true; s_due_earnings = now; }
            if (app_config_screen_enabled(s_cfg, SCR_NEWS))      { s_fill_news = true;     s_due_news = now; }
            if (app_config_screen_enabled(s_cfg, SCR_PORTFOLIO)) { s_fill_port = true;     s_due_port = now; }
            fetch_candles_mark_all_due();
            for (int i = 0; i < s_cfg.wl_count; i++) s_wl_dirty[i] = true;
            s_fill_watchlist = true;
            runtime_set_loading(s_fill_watchlist, s_fill_movers);
            if (DBG) Serial.println("[TaskData] Manual refresh requested");
        }

        if (ota_manager_is_active() || wifi_prov_is_ap_active()) {
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        if (WiFi.status() != WL_CONNECTED) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }

        // Phase 1: load all watchlist charts and quotes first
        if (s_fill_watchlist) {
            fill_watchlist();
            continue;
        }

        // Phase 2: load NASDAQ-100 index, Macro & Calendar right away (~2-3 s total) before the Finnhub burst
        if (s_fill_index) {
            s_fill_index = false;
            AssetData idx_d;
            memset(&idx_d, 0, sizeof(idx_d));
            if (fetch_yahoo_quote("^NDX", idx_d) == FETCH_OK) send_asset(MSG_INDEX, idx_d);
            vTaskDelay(pdMS_TO_TICKS(150));
        }

        if (is_due(millis(), s_due_macro)) {
            s_due_macro = millis() + FETCH_MACRO_MS;
            MacroData md;
            if (fetch_macro_data(md) == FETCH_OK) {
                DataMessage m;
                m.type = MSG_MACRO;
                m.payload.macro = md;
                task_manager_send(m, 50);
            }
            vTaskDelay(pdMS_TO_TICKS(250));
        }

        if (is_due(millis(), s_due_calendar)) {
            const bool ok = fetch_calendar_events() == FETCH_OK;
            s_due_calendar = millis() + (ok ? FETCH_CALENDAR_MS : CALENDAR_RETRY_MS);
            DataMessage m;
            m.type = MSG_CALENDAR;   // also sent on failure: the screen then says so
            task_manager_send(m, 50);
            vTaskDelay(pdMS_TO_TICKS(250));
        }

        if ((s_fill_pulse || is_due(millis(), s_due_pulse)) && !config_changed()) {
            s_fill_pulse = false;
            fetch_pulse_slots();
            s_due_pulse = millis() + FETCH_STOCKS_MS;
        }

        if (app_config_screen_enabled(s_cfg, SCR_PORTFOLIO) && s_cfg.port_count > 0 &&
            (s_fill_port || is_due(millis(), s_due_port)) && !config_changed()) {
            s_fill_port = false;
            fetch_portfolio_extra_quotes();
            s_due_port = millis() + FETCH_STOCKS_MS;
        }

        // Phase 3 (on boot): fill the remaining NASDAQ movers pool without re-fetching
        // already-loaded US watchlist stocks, then enter steady-state periodic updates.
        if (s_fill_movers && !config_changed()) {
            const int n = build_burst(false);
            if (DBG) Serial.printf("[TaskData] Initial movers fill (%d stocks)...\n", n);
            for (int i = 0; i < n && !config_changed(); i++) {
                pace_finnhub();
                AssetData d;
                FetchResult fr = fetch_stock(s_burst[i], d);
                s_t_finnhub = millis();
                if (fr == FETCH_OK) send_asset(MSG_STOCK, d);
            }
            if (!config_changed()) {
                s_fill_movers = false;
                runtime_set_loading(s_fill_watchlist, s_fill_movers);
                s_due_stocks = millis() + FETCH_STOCKS_MS;
                s_due_quotes = millis() + FETCH_CRYPTO_MS;
                if (DBG) Serial.printf("[TaskData] Initial load complete, heap=%dKB\n", ESP.getFreeHeap() / 1024);
            }
            continue;
        }

        // ---- Steady-state periodic refreshes (only after all core screens have loaded) ----

        if (app_config_screen_enabled(s_cfg, SCR_NEWS) &&
            (s_fill_news || is_due(millis(), s_due_news)) && !config_changed()) {
            s_fill_news = false;
            pace_finnhub();
            const bool ok = (fetch_market_news(s_cfg) == FETCH_OK);
            s_t_finnhub = millis();
            s_due_news = millis() + (ok ? FETCH_NEWS_MS : NEWS_RETRY_MS);
            DataMessage m;
            m.type = MSG_NEWS;
            task_manager_send(m, 50);
            vTaskDelay(pdMS_TO_TICKS(150));
        }

        if (app_config_screen_enabled(s_cfg, SCR_EARNINGS) &&
            (s_fill_earnings || is_due(millis(), s_due_earnings)) && !config_changed()) {
            s_fill_earnings = false;
            const bool ok = (fetch_earnings_calendar(s_cfg, config_changed) == FETCH_OK);
            s_t_finnhub = millis();
            s_due_earnings = millis() + (ok ? FETCH_EARNINGS_MS : EARNINGS_RETRY_MS);
            DataMessage m;
            m.type = MSG_EARNINGS;
            task_manager_send(m, 50);
            vTaskDelay(pdMS_TO_TICKS(150));
        }

        // Watchlist quotes that do not come from Finnhub: crypto (Binance), non-US stocks (Yahoo)
        if (is_due(millis(), s_due_quotes)) {
            s_due_quotes = millis() + FETCH_CRYPTO_MS;
            for (int i = 0; i < s_cfg.wl_count && !config_changed(); i++) {
                const WlEntry& e = s_cfg.wl[i];
                AssetData d;
                FetchResult fr;
                if (e.kind == KIND_CRYPTO) {
                    char pair[WL_SYMBOL_LEN + 5];
                    snprintf(pair, sizeof(pair), "%sUSDT", e.symbol);
                    fr = fetch_crypto(pair, e.symbol, d);
                } else if (app_config_uses_yahoo_quote(e)) {
                    fr = fetch_yahoo_quote(e.symbol, d);
                } else {
                    continue;
                }
                runtime_report_quote(i, e.symbol, &d, fr, millis());
                if (fr == FETCH_OK) send_asset(MSG_CRYPTO, d);
                vTaskDelay(pdMS_TO_TICKS(100));
            }
            if (!config_changed()) {
                AssetData idx_d;
                memset(&idx_d, 0, sizeof(idx_d));
                if (fetch_yahoo_quote("^NDX", idx_d) == FETCH_OK) send_asset(MSG_INDEX, idx_d);
            }
            if (candles_next_due(millis()) == 0) run_due_candles();
        }

        // ~50 calls x 1.1 s = 55 s burst; due candle series are fetched inside the gaps
        if (is_due(millis(), s_due_stocks) && !config_changed()) {
            const int n = build_burst(true);
            if (DBG) Serial.printf("[TaskData] Refreshing %d stocks...\n", n);
            for (int i = 0; i < n && !config_changed(); i++) {
                pace_finnhub();
                AssetData d;
                memset(&d, 0, sizeof(d));
                FetchResult fr = fetch_stock(s_burst[i], d);
                s_t_finnhub = millis();   // spacing counts from the end of the request
                const int wli = find_wl_us_stock(s_burst[i]);
                if (wli >= 0) runtime_report_quote(wli, s_burst[i], &d, fr, s_t_finnhub);
                if (fr == FETCH_OK) send_asset(MSG_STOCK, d);
            }
            // next burst is timed from the end of this one, so bursts never run back-to-back
            s_due_stocks = millis() + FETCH_STOCKS_MS;
            // catch up on every candle series that became due during the burst
            for (int k = 0; k < WL_MAX && !config_changed() && run_due_candles(); k++) {}
            if (DBG) Serial.printf("[TaskData] Stock burst done, heap=%dKB\n", ESP.getFreeHeap() / 1024);
        }

        // Candle series that became due outside the stock burst
        if (!config_changed()) run_due_candles();

        static unsigned long s_diag = 0;
        if (millis() - s_diag >= 30000) {
            s_diag = millis();
            if (DBG) Serial.printf("[TaskData] stack=%d heap=%dKB psram=%dKB\n",
                                   uxTaskGetStackHighWaterMark(NULL),
                                   ESP.getFreeHeap() / 1024, ESP.getFreePsram() / 1024);
        }

        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

static void task_wifi(void* p) {
    if (DBG) Serial.println("[TaskWiFi] Started");
    unsigned long disconn_since = 0;

    for (;;) {
        if (ota_manager_is_active()) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        bool ok = (WiFi.status() == WL_CONNECTED);

        if (ok) {
            disconn_since = 0;
            if (wifi_prov_is_ap_active()) {
                wifi_prov_stop_ap();
                if (example_lvgl_lock(300)) {
                    ui_overlay_clear();
                    example_lvgl_unlock();
                }
            }
        } else if (!wifi_prov_is_ap_active()) {
            if (disconn_since == 0) disconn_since = millis();
            // After 45 s offline with saved NVS Wi-Fi (wrong password / moved router), fall back to SoftAP
            if (net_config_has_saved_wifi() && (millis() - disconn_since >= 45000UL)) {
                wifi_prov_start_ap();
                char ap[24];
                wifi_prov_ap_ssid(ap, sizeof(ap));
                if (example_lvgl_lock(300)) {
                    ui_overlay_show_wifi_setup(ap);
                    example_lvgl_unlock();
                }
            }
        }

        if (ok != s_wifi_ok) {
            s_wifi_ok = ok;

            DataMessage m;
            m.type = MSG_WIFI;
            m.payload.wifi.connected = ok;

            if (ok) {
                IPAddress ip = WiFi.localIP();
                snprintf(m.payload.wifi.ip, 16, "%d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
                if (DBG) Serial.printf("[TaskWiFi] Connected %s\n", m.payload.wifi.ip);
            } else {
                m.payload.wifi.ip[0] = '\0';
                if (!wifi_prov_is_ap_active()) {
                    char ssid[NET_SSID_MAX], pass[NET_PASS_MAX];
                    if (net_config_get_wifi(ssid, sizeof(ssid), pass, sizeof(pass))) {
                        if (DBG) Serial.printf("[TaskWiFi] Disconnected, reconnecting to %s...\n", ssid);
                        WiFi.disconnect();
                        vTaskDelay(pdMS_TO_TICKS(1000));
                        WiFi.begin(ssid, pass);
                    }
                }
            }

            task_manager_send(m, 50);
        }

        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

void task_manager_init() {
    g_data_queue = xQueueCreate(DATA_QUEUE_SIZE, sizeof(DataMessage));
    if (!g_data_queue) {
        Serial.println("[TaskMgr] Queue creation FAILED!");
        return;
    }

    xTaskCreatePinnedToCore(task_data, "data", TASK_DATA_STACK, NULL, 2, NULL, 0);
    xTaskCreatePinnedToCore(task_wifi, "wifi", TASK_WIFI_STACK, NULL, 1, NULL, 0);

    s_wifi_ok = (WiFi.status() == WL_CONNECTED);
    if (DBG) Serial.println("[TaskMgr] Init OK");
}

bool task_manager_send(const DataMessage& msg, int timeout_ms) {
    if (!g_data_queue) return false;
    return xQueueSend(g_data_queue, &msg, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}
