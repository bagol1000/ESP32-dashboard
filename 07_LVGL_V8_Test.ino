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
#include "fetch_chart.h"
#include "task_manager.h"
#include "ui_common.h"
#include "screen_macro.h"
#include "screen_watchlist.h"
#include "screen_calendar.h"
#include "screen_movers.h"
#include "screen_chart.h"

#ifdef __cplusplus
extern "C" {
#endif
  bool example_lvgl_lock(int timeout_ms);
  void example_lvgl_unlock(void);
#ifdef __cplusplus
}
#endif

static AssetData     s_wl_cache[USER_WL_COUNT];
static int           s_wl_count = 0;

static AssetData     s_nasdaq_cache[NASDAQ_POOL_COUNT];
static int           s_nasdaq_count = 0;

static MacroData     s_macro;
static CalendarEvent s_cal[MAX_CAL_EVENTS];
static int           s_cal_count = 0;

static ChartData     s_chart;

static bool is_user_wl(const char* sym) {
    for (int i = 0; i < USER_WL_COUNT; i++) {
        if (strcmp(USER_WL[i], sym) == 0) return true;
    }
    return false;
}

static void cache_wl_asset(const AssetData& d) {
    for (int i = 0; i < s_wl_count; i++) {
        if (strcmp(s_wl_cache[i].symbol, d.symbol) == 0) {
            s_wl_cache[i] = d;
            return;
        }
    }
    if (s_wl_count < USER_WL_COUNT) {
        s_wl_cache[s_wl_count] = d;
        s_wl_count++;
    }
}

static void cache_nasdaq_asset(const AssetData& d) {
    for (int i = 0; i < s_nasdaq_count; i++) {
        if (strcmp(s_nasdaq_cache[i].symbol, d.symbol) == 0) {
            s_nasdaq_cache[i] = d;
            return;
        }
    }
    if (s_nasdaq_count < NASDAQ_POOL_COUNT) {
        s_nasdaq_cache[s_nasdaq_count] = d;
        s_nasdaq_count++;
    }
}

static bool is_nasdaq_pool(const char* sym) {
    for (int i = 0; i < NASDAQ_POOL_COUNT; i++) {
        if (strcmp(NASDAQ_POOL[i], sym) == 0) return true;
    }
    return false;
}

static void ui_consumer_task(void* p) {
    if (DBG) Serial.println("[UIConsumer] Started");

    unsigned long s_last_clock  = 0;
    unsigned long s_last_rotate = 0;
    unsigned long s_total_recv  = 0;
    unsigned long s_last_badge  = 0;

    for (;;) {
        bool got_stock = false, got_macro = false, got_cal = false, got_wifi = false;
        bool got_chart = false;
        bool wifi_on = false;

        if (g_data_queue) {
            DataMessage msg;
            while (xQueueReceive(g_data_queue, &msg, 0) == pdTRUE) {
                s_total_recv++;
                switch (msg.type) {
                    case MSG_STOCK:
                        cache_nasdaq_asset(msg.payload.asset);
                        if (is_user_wl(msg.payload.asset.symbol)) {
                            cache_wl_asset(msg.payload.asset);
                        }
                        got_stock = true;
                        break;
                    case MSG_CRYPTO:
                        cache_wl_asset(msg.payload.asset);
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
                    case MSG_CHART:
                        get_cached_chart(s_chart);
                        got_chart = true;
                        break;
                    default: break;
                }
            }
        }

        if (example_lvgl_lock(-1)) {
            if (got_stock) {
                for (int i = 0; i < s_wl_count; i++) {
                    if (s_wl_cache[i].valid) {
                        screen_watchlist_update(s_wl_cache[i].symbol,
                                                s_wl_cache[i].price,
                                                s_wl_cache[i].change_pct);
                    }
                }
                if (s_nasdaq_count >= 2) {
                    screen_movers_update(s_nasdaq_cache, s_nasdaq_count);
                }
            }

            if (got_macro) {
                screen_macro_update_vix(s_macro.vix);
                screen_macro_update_fg(s_macro.fear_greed, s_macro.fg_label);
            }

            if (got_cal) {
                screen_calendar_update(s_cal, s_cal_count);
            }

            if (got_chart) {
                screen_chart_update(s_chart);
            }

            if (got_wifi) {
                ui_header_set_wifi(wifi_on);
            }

            unsigned long now = millis();
            if (now - s_last_clock >= 1000) {
                s_last_clock = now;
                ui_header_update_clock();
                ui_header_update_date();
            }

            if (now - s_last_badge >= 60000 || s_last_badge == 0) {
                s_last_badge = now;
                screen_movers_update_badge();
            }

            ui_anim_tick();
            if (s_last_rotate == 0) { s_last_rotate = now; }
            else {
                unsigned long rot_ms = (unsigned long)app_config_get_rotation_sec() * 1000UL;

                // placeholder events have timestamp==0; real events always have timestamp>0
                bool cal_empty = (s_cal_count == 0) ||
                                 (s_cal_count == 1 && s_cal[0].timestamp == 0);
                if (g_current_scr == SCR_CALENDAR && cal_empty) {
                    rot_ms = 5000UL;
                }

                if (app_config_get_auto_rotate() && (now - s_last_rotate >= rot_ms)) {
                    s_last_rotate = now;
                    ui_navigate_next();
                }
            }

            static unsigned long s_diag = 0;
            if (now - s_diag >= 10000) {
                s_diag = now;
                Serial.printf("[UI] recv=%lu wl=%d nasdaq=%d scr=%d heap=%dKB stack=%d\n",
                              s_total_recv, s_wl_count, s_nasdaq_count,
                              (int)g_current_scr,
                              ESP.getFreeHeap() / 1024,
                              uxTaskGetStackHighWaterMark(NULL));
            }

            example_lvgl_unlock();
        }

        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

void setup() {
    Serial.begin(115200);
    delay(500);
    Serial.println("\n=== ESP32-S3 Financial Dashboard v5.0 ===\n");
    Serial.printf("[Setup] Heap: %dKB  PSRAM: %dKB\n",
                  ESP.getFreeHeap() / 1024, ESP.getFreePsram() / 1024);

    // WiFi must start before LCD DMA to avoid DMA conflict
    Serial.printf("[Setup] WiFi: %s\n", WIFI_SSID);
    Serial.flush();
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    // configTzTime with POSIX string handles DST automatically (configTime(0,0,...) does not)
    configTzTime("CET-1CEST,M3.5.0,M10.5.0/3",
                 "pool.ntp.org", "time.nist.gov");
    Serial.println("[Setup] WiFi.begin() OK, TZ=Europe/Warsaw");
    Serial.flush();

    for (int i = 0; i < 10 && WiFi.status() != WL_CONNECTED; i++) {
        delay(500);
        Serial.print(".");
    }
    if (WiFi.status() == WL_CONNECTED) {
        Serial.printf(" OK  IP: %s\n", WiFi.localIP().toString().c_str());
    } else {
        Serial.println(" connecting in background...");
    }
    Serial.printf("[Setup] After WiFi, heap=%dKB\n", ESP.getFreeHeap() / 1024);

    app_config_init();
    data_manager_init();
    fetch_macro_init();
    fetch_calendar_init();
    fetch_chart_init();
    memset(s_wl_cache, 0, sizeof(s_wl_cache));
    memset(s_nasdaq_cache, 0, sizeof(s_nasdaq_cache));
    memset(&s_macro, 0, sizeof(s_macro));
    memset(s_cal, 0, sizeof(s_cal));
    memset(&s_chart, 0, sizeof(s_chart));

    Serial.println("[Setup] Starting LVGL...");
    Serial.flush();
    lvgl_port_init();
    lcd_bl_pwm_bsp_init(LCD_PWM_MODE_255);
    Serial.printf("[Setup] LVGL started, heap=%dKB\n", ESP.getFreeHeap() / 1024);

    if (example_lvgl_lock(-1)) {
        Serial.println("[Setup] Lock OK, creating UI...");

        ui_init();

        lv_obj_t* scr0 = screen_watchlist_create();
        lv_obj_t* scr1 = screen_macro_create();
        lv_obj_t* scr2 = screen_calendar_create();
        lv_obj_t* scr3 = screen_movers_create();
        lv_obj_t* scr4 = screen_chart_create();

        ui_register_screen(SCR_WATCHLIST, scr0);
        ui_register_screen(SCR_MACRO,    scr1);
        ui_register_screen(SCR_CALENDAR, scr2);
        ui_register_screen(SCR_MOVERS,   scr3);
        ui_register_screen(SCR_CHART,    scr4);

        lv_scr_load(scr0);
        g_current_scr = SCR_WATCHLIST;
        ui_dots_update();

        ui_header_set_wifi(WiFi.status() == WL_CONNECTED);

        Serial.printf("[Setup] UI done, heap=%dKB\n", ESP.getFreeHeap() / 1024);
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
