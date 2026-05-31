#include <Arduino.h>
#include <WiFi.h>
#include "task_manager.h"
#include "data_manager.h"
#include "fetch_macro.h"
#include "fetch_calendar.h"
#include "fetch_chart.h"     // NEW: intraday chart
#include "secrets.h"

QueueHandle_t g_data_queue = NULL;

static volatile bool s_wifi_ok = false;

// Fetch timestamps (millis)
static unsigned long s_t_crypto   = 0;
static unsigned long s_t_stock    = 0;
static unsigned long s_t_macro    = 0;
static unsigned long s_t_calendar = 0;
static unsigned long s_t_chart    = 0;

static void task_data(void* p) {
    while (WiFi.status() != WL_CONNECTED) {
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    vTaskDelay(pdMS_TO_TICKS(2000));   // let connection stabilize

    if (DBG) Serial.printf("[TaskData] Started, heap=%dKB\n",
                           ESP.getFreeHeap() / 1024);

    for (;;) {
        unsigned long now = millis();

        // Skip all fetches if WiFi is down
        if (WiFi.status() != WL_CONNECTED) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }

        if (now - s_t_crypto >= FETCH_CRYPTO_MS || s_t_crypto == 0) {
            s_t_crypto = now;
            for (int i = 0; i < CRYPTO_COUNT; i++) {
                AssetData d;
                if (fetch_crypto(CRYPTO_API[i], CRYPTO_DISP[i], d) == FETCH_OK) {
                    DataMessage m;
                    m.type = MSG_CRYPTO;
                    m.payload.asset = d;
                    task_manager_send(m, 50);
                }
                vTaskDelay(pdMS_TO_TICKS(100));
            }
        }

        // ~50 calls × 1.1s ≈ 55s burst — fits under Finnhub 60 req/min
        if (now - s_t_stock >= FETCH_STOCKS_MS || s_t_stock == 0) {
            s_t_stock = now;
            if (DBG) Serial.printf("[TaskData] Fetching %d stocks...\n", NASDAQ_POOL_COUNT);
            for (int i = 0; i < NASDAQ_POOL_COUNT; i++) {
                AssetData d;
                if (fetch_stock(NASDAQ_POOL[i], d) == FETCH_OK) {
                    DataMessage m;
                    m.type = MSG_STOCK;
                    m.payload.asset = d;
                    task_manager_send(m, 50);
                }
                vTaskDelay(pdMS_TO_TICKS(1100));   // 1.1s between calls → max 54/min
            }
            if (DBG) Serial.printf("[TaskData] Stock burst done, heap=%dKB\n",
                                   ESP.getFreeHeap() / 1024);
        }

        if (now - s_t_macro >= FETCH_MACRO_MS || s_t_macro == 0) {
            s_t_macro = now;
            MacroData md;
            if (fetch_macro_data(md) == FETCH_OK) {
                DataMessage m;
                m.type = MSG_MACRO;
                m.payload.macro = md;
                task_manager_send(m, 50);
            }
            vTaskDelay(pdMS_TO_TICKS(500));   // let system breathe
        }

        if (now - s_t_calendar >= FETCH_CALENDAR_MS || s_t_calendar == 0) {
            CalendarEvent ev[MAX_CAL_EVENTS];
            int cnt = 0;
            if (fetch_calendar_events(ev, MAX_CAL_EVENTS, &cnt) == FETCH_OK) {
                s_t_calendar = now;
                DataMessage m;
                m.type = MSG_CALENDAR;
                task_manager_send(m, 50);
            } else {
                s_t_calendar = now - FETCH_CALENDAR_MS + 15000;
            }
            vTaskDelay(pdMS_TO_TICKS(1000));   // large fetch, let WiFi task run
        }

        if (now - s_t_chart >= FETCH_CHART_MS || s_t_chart == 0) {
            ChartData cd;
            memset(&cd, 0, sizeof(cd));
            if (fetch_chart_data(CHART_TICKER, cd) == FETCH_OK) {
                s_t_chart = now;
                DataMessage m;
                m.type = MSG_CHART;
                task_manager_send(m, 50);
            } else {
                s_t_chart = now - FETCH_CHART_MS + 20000;
            }
            vTaskDelay(pdMS_TO_TICKS(500));
        }

        static unsigned long s_diag = 0;
        if (now - s_diag >= 30000) {
            s_diag = now;
            if (DBG) Serial.printf("[TaskData] stack=%d heap=%dKB\n",
                                   uxTaskGetStackHighWaterMark(NULL),
                                   ESP.getFreeHeap() / 1024);
        }

        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

static void task_wifi(void* p) {
    if (DBG) Serial.println("[TaskWiFi] Started");

    for (;;) {
        bool ok = (WiFi.status() == WL_CONNECTED);

        if (ok != s_wifi_ok) {
            s_wifi_ok = ok;

            DataMessage m;
            m.type = MSG_WIFI;
            m.payload.wifi.connected = ok;

            if (ok) {
                IPAddress ip = WiFi.localIP();
                snprintf(m.payload.wifi.ip, 16, "%d.%d.%d.%d",
                         ip[0], ip[1], ip[2], ip[3]);
                if (DBG) Serial.printf("[TaskWiFi] Connected %s\n",
                                       m.payload.wifi.ip);
            } else {
                m.payload.wifi.ip[0] = '\0';
                if (DBG) Serial.println("[TaskWiFi] Disconnected, reconnecting...");
                WiFi.disconnect();
                vTaskDelay(pdMS_TO_TICKS(1000));
                WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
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
