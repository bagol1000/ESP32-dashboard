#include <WiFi.h>
#include <HTTPClient.h>
#include "lvgl.h"
#include "user_config.h"
#include "lvgl_port.h"
#include "lcd_bl_pwm_bsp.h"

#include "secrets.h"
#include "config.h"
#include "app_config.h"
#include "data_manager.h"
#include "fetch_macro.h"
#include "fetch_calendar.h"
#include "fetch_candles.h"
#include "task_manager.h"
#include "ui_common.h"
#include "screen_macro.h"
#include "screen_watchlist.h"
#include "screen_calendar.h"
#include "screen_movers.h"
#include "screen_chart.h"

static AssetData     s_wl_cache[USER_WL_COUNT];
static int           s_wl_count = 0;

static AssetData     s_nasdaq_cache[NASDAQ_POOL_COUNT];
static int           s_nasdaq_count = 0;

static MacroData     s_macro;
static CalendarEvent s_cal[MAX_CAL_EVENTS];
static int           s_cal_count = 0;

// Candle screen state
static bool          s_series_valid[USER_WL_COUNT] = {false};
static CandleSeries  s_series_tmp;          // scratch copy (too big for the task stack)
static int           s_chart_idx = -1;      // watchlist index currently on the candle screen
static int           s_chart_shown = 0;     // tickers shown during the current visit
static unsigned long s_chart_switch = 0;    // millis of the last ticker switch

static bool is_user_wl(const char* sym) {
    for (int i = 0; i < USER_WL_COUNT; i++)
        if (strcmp(USER_WL[i], sym) == 0) return true;
    return false;
}

static void cache_asset(AssetData* cache, int* count, int cap, const AssetData& d) {
    for (int i = 0; i < *count; i++) {
        if (strcmp(cache[i].symbol, d.symbol) == 0) { cache[i] = d; return; }
    }
    if (*count < cap) cache[(*count)++] = d;
}

static int valid_series_count() {
    int n = 0;
    for (int i = 0; i < USER_WL_COUNT; i++) n += s_series_valid[i] ? 1 : 0;
    return n;
}

// Next watchlist index (after 'from') with candle data, or -1
static int next_valid_series(int from) {
    for (int k = 1; k <= USER_WL_COUNT; k++) {
        int i = (from + k + USER_WL_COUNT) % USER_WL_COUNT;
        if (s_series_valid[i]) return i;
    }
    return -1;
}

static void chart_set_title() {
    char t[40];
    if (s_chart_idx >= 0)
        snprintf(t, sizeof(t), "CANDLES \xC2\xB7 5M \xC2\xB7 %s %d/%d", USER_WL[s_chart_idx], s_chart_idx + 1, USER_WL_COUNT);
    else
        snprintf(t, sizeof(t), "CANDLES \xC2\xB7 5M");
    ui_set_screen_title(SCR_CHART, t);
}

static void chart_show(int idx) {
    s_chart_idx = idx;
    if (idx >= 0 && get_cached_candles(idx, s_series_tmp)) {
        screen_chart_show(idx, s_series_tmp);
    } else {
        memset(&s_series_tmp, 0, sizeof(s_series_tmp));
        screen_chart_show(idx < 0 ? 0 : idx, s_series_tmp);
    }
    chart_set_title();
}

static void ui_consumer_task(void* p) {
    if (DBG) Serial.println("[UIConsumer] Started");

    unsigned long s_last_clock  = 0;
    unsigned long s_last_rotate = 0;
    unsigned long s_total_recv  = 0;
    unsigned long s_last_badge  = 0;
    ScreenIndex   s_prev_scr    = g_current_scr;

    for (;;) {
        bool got_stock = false, got_macro = false, got_cal = false, got_wifi = false;
        bool wifi_on = false;
        bool got_series[USER_WL_COUNT] = {false};

        if (g_data_queue) {
            DataMessage msg;
            while (xQueueReceive(g_data_queue, &msg, 0) == pdTRUE) {
                s_total_recv++;
                switch (msg.type) {
                    case MSG_STOCK:
                        cache_asset(s_nasdaq_cache, &s_nasdaq_count, NASDAQ_POOL_COUNT, msg.payload.asset);
                        if (is_user_wl(msg.payload.asset.symbol))
                            cache_asset(s_wl_cache, &s_wl_count, USER_WL_COUNT, msg.payload.asset);
                        got_stock = true;
                        break;
                    case MSG_CRYPTO:
                        cache_asset(s_wl_cache, &s_wl_count, USER_WL_COUNT, msg.payload.asset);
                        got_stock = true;
                        break;
                    case MSG_MACRO:
                        s_macro = msg.payload.macro;
                        got_macro = true;
                        break;
                    case MSG_CALENDAR:
                        get_cached_calendar(s_cal, MAX_CAL_EVENTS, &s_cal_count);
                        got_cal = true;
                        break;
                    case MSG_WIFI:
                        got_wifi = true;
                        wifi_on = msg.payload.wifi.connected;
                        break;
                    case MSG_CANDLES:
                        if (msg.payload.index >= 0 && msg.payload.index < USER_WL_COUNT)
                            got_series[msg.payload.index] = true;
                        break;
                    default: break;
                }
            }
        }

        if (example_lvgl_lock(-1)) {
            unsigned long now = millis();

            if (got_stock) {
                for (int i = 0; i < s_wl_count; i++)
                    if (s_wl_cache[i].valid)
                        screen_watchlist_update(s_wl_cache[i].symbol, s_wl_cache[i].price, s_wl_cache[i].change_pct);
                if (s_nasdaq_count >= 2) screen_movers_update(s_nasdaq_cache, s_nasdaq_count);
            }

            for (int i = 0; i < USER_WL_COUNT; i++) {
                if (!got_series[i]) continue;
                if (get_cached_candles(i, s_series_tmp)) {
                    s_series_valid[i] = true;
                    screen_watchlist_update_series(i, s_series_tmp);
                    if (i == s_chart_idx || s_chart_idx < 0) chart_show(i);
                }
            }

            if (got_macro) {
                screen_macro_update_vix(s_macro.vix);
                screen_macro_update_fg(s_macro.fear_greed, s_macro.fg_label);
            }
            if (got_cal)  screen_calendar_update(s_cal, s_cal_count);
            if (got_wifi) ui_header_set_wifi(wifi_on);

            if (now - s_last_clock >= 1000) {
                s_last_clock = now;
                ui_header_update_clock();
            }
            if (now - s_last_badge >= 60000 || s_last_badge == 0) {
                s_last_badge = now;
                screen_movers_update_badge();
            }

            // ---- candle screen: cycle through tickers while it is visible ----
            if (g_current_scr != s_prev_scr) {
                if (g_current_scr == SCR_CHART) {          // entered: start the dwell timer
                    s_chart_shown = 1;
                    s_chart_switch = now;
                } else if (s_prev_scr == SCR_CHART) {      // left: preload next ticker for the next visit
                    int nx = next_valid_series(s_chart_idx);
                    if (nx >= 0) chart_show(nx);
                }
                s_prev_scr = g_current_scr;
            }
            const int n_valid = valid_series_count();
            if (g_current_scr == SCR_CHART && n_valid > 1 && s_chart_shown < n_valid &&
                now - s_chart_switch >= CHART_TICKER_DWELL_MS) {
                int nx = next_valid_series(s_chart_idx);
                if (nx >= 0) chart_show(nx);
                s_chart_shown++;
                s_chart_switch = now;
            }

            // ---- auto rotation ----
            ui_anim_tick();
            if (s_last_rotate == 0) {
                s_last_rotate = now;
            } else {
                unsigned long rot_ms = (unsigned long)app_config_get_rotation_sec() * 1000UL;
                bool cal_empty = (s_cal_count == 0) || (s_cal_count == 1 && s_cal[0].timestamp == 0);
                if (g_current_scr == SCR_CALENDAR && cal_empty) rot_ms = 5000UL;
                if (g_current_scr == SCR_CHART && n_valid > 1) {
                    unsigned long need = (unsigned long)n_valid * CHART_TICKER_DWELL_MS;
                    if (need > rot_ms) rot_ms = need;
                }
                if (app_config_get_auto_rotate() && (now - s_last_rotate >= rot_ms)) {
                    s_last_rotate = now;
                    ui_navigate_next();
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
    Serial.begin(115200);
    delay(500);
    Serial.println("\n=== ESP32-S3 Financial Dashboard v6.0 (landscape) ===\n");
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

    app_config_init();
    data_manager_init();
    fetch_macro_init();
    fetch_calendar_init();
    fetch_candles_init();
    memset(s_wl_cache, 0, sizeof(s_wl_cache));
    memset(s_nasdaq_cache, 0, sizeof(s_nasdaq_cache));
    memset(&s_macro, 0, sizeof(s_macro));
    memset(s_cal, 0, sizeof(s_cal));

    Serial.println("[Setup] Starting LVGL...");
    Serial.flush();
    lvgl_port_init();
    lcd_bl_pwm_bsp_init(LCD_PWM_MODE_255);
    Serial.printf("[Setup] LVGL started, heap=%dKB psram=%dKB\n", ESP.getFreeHeap() / 1024, ESP.getFreePsram() / 1024);

    if (example_lvgl_lock(-1)) {
        ui_init();

        ui_register_screen(SCR_WATCHLIST, screen_watchlist_create());
        ui_register_screen(SCR_MACRO,     screen_macro_create());
        ui_register_screen(SCR_CALENDAR,  screen_calendar_create());
        ui_register_screen(SCR_MOVERS,    screen_movers_create());
        ui_register_screen(SCR_CHART,     screen_chart_create());

        ui_set_screen_title(SCR_WATCHLIST, "WATCHLIST");
        ui_set_screen_title(SCR_MACRO,     "MACRO");
        ui_set_screen_title(SCR_CALENDAR,  "ECONOMIC CALENDAR");
        ui_set_screen_title(SCR_MOVERS,    "NASDAQ MOVERS");
        ui_set_screen_badge(SCR_CALENDAR,  "US \xC2\xB7 HIGH", COL_DOWN);
        chart_show(-1);   // placeholders + "WAITING FOR DATA"

        ui_show_screen(SCR_WATCHLIST);
        ui_header_set_wifi(WiFi.status() == WL_CONNECTED);

        Serial.printf("[Setup] UI done, heap=%dKB psram=%dKB\n", ESP.getFreeHeap() / 1024, ESP.getFreePsram() / 1024);
        example_lvgl_unlock();
    } else {
        Serial.println("[Setup] ERROR: LVGL lock failed!");
    }

    setUpduty(0xFF - app_config_get_brightness());

    task_manager_init();
    Serial.println("[Setup] Data tasks started on Core 0");

    xTaskCreatePinnedToCore(ui_consumer_task, "ui_cons", 8192, NULL, 5, NULL, 1);
    Serial.println("[Setup] UI consumer task started on Core 1");
    Serial.printf("[Setup] Complete! heap=%dKB\n", ESP.getFreeHeap() / 1024);
    Serial.flush();
}

void loop() {
    delay(1000);
}
