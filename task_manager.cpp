#include <Arduino.h>
#include <WiFi.h>
#include "task_manager.h"
#include "data_manager.h"
#include "fetch_macro.h"
#include "fetch_calendar.h"
#include "fetch_candles.h"
#include "secrets.h"

QueueHandle_t g_data_queue = NULL;

static volatile bool s_wifi_ok = false;

// Fetch timestamps (millis)
static unsigned long s_t_crypto   = 0;
static unsigned long s_t_stock    = 0;
static unsigned long s_t_macro    = 0;
static unsigned long s_t_calendar = 0;
static unsigned long s_t_finnhub  = 0;   // last Finnhub request

// Fetches one due candle series (if any) and notifies the UI. Returns true if it fetched.
static bool run_due_candles() {
    int idx = candles_next_due(millis());
    if (idx < 0) return false;
    if (fetch_candles(idx) == FETCH_OK) {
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

static void task_data(void* p) {
    while (WiFi.status() != WL_CONNECTED) {
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    vTaskDelay(pdMS_TO_TICKS(2000));   // let connection stabilize

    if (DBG) Serial.printf("[TaskData] Started, heap=%dKB\n", ESP.getFreeHeap() / 1024);

    for (;;) {
        unsigned long now = millis();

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
            // BTC candles first so the candle screen has data quickly after boot
            if (candles_next_due(millis()) == 0) run_due_candles();
        }

        // ~50 calls x 1.1 s = 55 s burst; due candle series are fetched inside the gaps
        if (now - s_t_stock >= FETCH_STOCKS_MS || s_t_stock == 0) {
            s_t_stock = now;
            if (DBG) Serial.printf("[TaskData] Fetching %d stocks...\n", NASDAQ_POOL_COUNT);
            for (int i = 0; i < NASDAQ_POOL_COUNT; i++) {
                pace_finnhub();
                AssetData d;
                FetchResult fr = fetch_stock(NASDAQ_POOL[i], d);
                s_t_finnhub = millis();   // spacing counts from the end of the request
                if (fr == FETCH_OK) {
                    DataMessage m;
                    m.type = MSG_STOCK;
                    m.payload.asset = d;
                    task_manager_send(m, 50);
                }
            }
            // next burst is timed from the end of this one, so bursts never run back-to-back
            s_t_stock = millis();
            // catch up on every candle series that became due during the burst
            for (int n = 0; n < USER_WL_COUNT && run_due_candles(); n++) {}
            if (DBG) Serial.printf("[TaskData] Stock burst done, heap=%dKB\n", ESP.getFreeHeap() / 1024);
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
            vTaskDelay(pdMS_TO_TICKS(500));
        }

        if (now - s_t_calendar >= FETCH_CALENDAR_MS || s_t_calendar == 0) {
            CalendarEvent ev[MAX_CAL_EVENTS];
            int cnt = 0;
            pace_finnhub();   // calendar is a Finnhub endpoint too
            FetchResult cr = fetch_calendar_events(ev, MAX_CAL_EVENTS, &cnt);
            s_t_finnhub = millis();
            if (cr == FETCH_OK) {
                s_t_calendar = now;
                DataMessage m;
                m.type = MSG_CALENDAR;
                task_manager_send(m, 50);
            } else {
                s_t_calendar = now - FETCH_CALENDAR_MS + 15000;
            }
            vTaskDelay(pdMS_TO_TICKS(500));
        }

        // Candle series that became due outside the stock burst
        run_due_candles();

        static unsigned long s_diag = 0;
        if (now - s_diag >= 30000) {
            s_diag = now;
            if (DBG) Serial.printf("[TaskData] stack=%d heap=%dKB psram=%dKB\n",
                                   uxTaskGetStackHighWaterMark(NULL),
                                   ESP.getFreeHeap() / 1024, ESP.getFreePsram() / 1024);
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
                snprintf(m.payload.wifi.ip, 16, "%d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
                if (DBG) Serial.printf("[TaskWiFi] Connected %s\n", m.payload.wifi.ip);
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
