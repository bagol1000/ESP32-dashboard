#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <time.h>
#include <cmath>
#include <cstring>
#include "fetch_candles.h"

static CandleSeries      s_cache[USER_WL_COUNT];
static unsigned long     s_due[USER_WL_COUNT];      // millis() when the series is due again
static SemaphoreHandle_t s_mux = NULL;

// Scratch for parsing (only the data task fetches, so static is safe)
#define CANDLE_TMP_MAX 120
static Candle   s_tmp[CANDLE_TMP_MAX];
static uint32_t s_tmp_t[CANDLE_TMP_MAX];

void fetch_candles_init() {
    if (!s_mux) s_mux = xSemaphoreCreateMutex();
    memset(s_cache, 0, sizeof(s_cache));
    for (int i = 0; i < USER_WL_COUNT; i++) {
        strncpy(s_cache[i].symbol, USER_WL[i], sizeof(s_cache[i].symbol) - 1);
        s_due[i] = 0;   // everything due right after boot
    }
}

bool get_cached_candles(int idx, CandleSeries& out) {
    if (idx < 0 || idx >= USER_WL_COUNT || !s_mux) return false;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    out = s_cache[idx];
    xSemaphoreGive(s_mux);
    return out.valid;
}

int candles_next_due(unsigned long now) {
    int best = -1;
    long best_late = -1;
    for (int i = 0; i < USER_WL_COUNT; i++) {
        long late = (long)(now - s_due[i]);
        if (late >= 0 && late > best_late) { best_late = late; best = i; }
    }
    return best;
}

// Copies the last CANDLE_MAX parsed candles (s_tmp) into the cache.
static void commit_series(int idx, int n) {
    CandleSeries cs;
    memset(&cs, 0, sizeof(cs));
    strncpy(cs.symbol, USER_WL[idx], sizeof(cs.symbol) - 1);
    int start = n > CANDLE_MAX ? n - CANDLE_MAX : 0;
    cs.count = n - start;
    for (int i = 0; i < cs.count; i++) {
        cs.k[i] = s_tmp[start + i];
        cs.t[i] = s_tmp_t[start + i];
    }
    cs.valid = cs.count >= 2;

    time_t now = time(NULL);
    if (now > 1700000000) {
        struct tm lt;
        localtime_r(&now, &lt);
        snprintf(cs.updated, sizeof(cs.updated), "%02d:%02d", lt.tm_hour, lt.tm_min);
    } else {
        strcpy(cs.updated, "--:--");
    }

    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_cache[idx] = cs;
    xSemaphoreGive(s_mux);
}

static bool http_get(HTTPClient& http, WiFiClientSecure& cli, const char* url, bool yahoo) {
    cli.setInsecure();
    http.setTimeout(HTTP_TIMEOUT_MS);
    http.useHTTP10(true);   // getStream() is the raw socket: avoid chunked encoding + keep-alive leftovers
    if (!http.begin(cli, url)) return false;
    if (yahoo) http.addHeader("User-Agent", "ESP32-Dashboard/1.0");
    int code = http.GET();
    if (code != 200) {
        if (DBG) Serial.printf("[Candles] HTTP %d for %s\n", code, url);
        http.end();
        return false;
    }
    return true;
}

// Binance: [[openTime, "o", "h", "l", "c", "v", closeTime, ...], ...]
static FetchResult fetch_binance(int idx) {
    char url[160];
    snprintf(url, sizeof(url), URL_BINANCE_KLINES, CRYPTO_API[idx], CANDLE_INTERVAL, CANDLE_MAX);

    static WiFiClientSecure cli;
    HTTPClient http;
    if (!http_get(http, cli, url, false)) return FETCH_API_ERR;

    JsonDocument doc;   // ArduinoJson 7: grows on the heap (large blocks land in PSRAM)
    DeserializationError err = deserializeJson(doc, http.getStream());
    http.end();
    if (err) {
        if (DBG) Serial.printf("[Candles] %s JSON err: %s\n", USER_WL[idx], err.c_str());
        return FETCH_JSON_ERR;
    }

    int n = 0;
    for (JsonArray row : doc.as<JsonArray>()) {
        if (n >= CANDLE_TMP_MAX) break;
        if (row.size() < 6) continue;
        Candle k;
        k.o = atof(row[1] | "0");
        k.h = atof(row[2] | "0");
        k.l = atof(row[3] | "0");
        k.c = atof(row[4] | "0");
        k.v = atof(row[5] | "0");
        if (k.o <= 0 || k.h <= 0 || k.l <= 0 || k.c <= 0) continue;
        s_tmp[n] = k;
        s_tmp_t[n] = (uint32_t)(row[0].as<uint64_t>() / 1000ULL);
        n++;
    }
    if (n < 2) return FETCH_API_ERR;
    commit_series(idx, n);
    return FETCH_OK;
}

// Yahoo: chart.result[0].timestamp[] + indicators.quote[0].{open,high,low,close,volume}[]
static FetchResult fetch_yahoo(int idx) {
    char url[192];
    snprintf(url, sizeof(url), URL_YAHOO_CHART, USER_WL[idx], CANDLE_INTERVAL);

    static WiFiClientSecure cli;
    HTTPClient http;
    if (!http_get(http, cli, url, true)) return FETCH_API_ERR;

    JsonDocument filter;
    JsonObject r = filter["chart"]["result"].add<JsonObject>();
    r["timestamp"] = true;
    JsonObject q = r["indicators"]["quote"].add<JsonObject>();
    q["open"] = true; q["high"] = true; q["low"] = true; q["close"] = true; q["volume"] = true;

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
    http.end();
    if (err) {
        if (DBG) Serial.printf("[Candles] %s JSON err: %s\n", USER_WL[idx], err.c_str());
        return FETCH_JSON_ERR;
    }

    JsonVariant res = doc["chart"]["result"][0];
    JsonArray ts = res["timestamp"];
    JsonVariant qq = res["indicators"]["quote"][0];
    JsonArray ao = qq["open"], ah = qq["high"], al = qq["low"], ac = qq["close"], av = qq["volume"];
    if (ts.isNull() || ao.isNull() || ah.isNull() || al.isNull() || ac.isNull()) return FETCH_JSON_ERR;

    const int rows = ts.size();
    int n = 0;
    // keep only the newest CANDLE_TMP_MAX rows
    for (int i = rows > CANDLE_TMP_MAX ? rows - CANDLE_TMP_MAX : 0; i < rows; i++) {
        if (ao[i].isNull() || ah[i].isNull() || al[i].isNull() || ac[i].isNull()) continue;  // gaps
        Candle k;
        k.o = ao[i].as<float>();
        k.h = ah[i].as<float>();
        k.l = al[i].as<float>();
        k.c = ac[i].as<float>();
        k.v = av.isNull() || av[i].isNull() ? 0.0f : av[i].as<float>();
        if (!(k.o > 0 && k.h > 0 && k.l > 0 && k.c > 0) || !isfinite(k.c)) continue;
        s_tmp[n] = k;
        s_tmp_t[n] = ts[i].as<uint32_t>();
        n++;
    }
    if (n < 2) {
        if (DBG) Serial.printf("[Candles] %s: too few candles (%d)\n", USER_WL[idx], n);
        return FETCH_API_ERR;
    }
    commit_series(idx, n);
    return FETCH_OK;
}

FetchResult fetch_candles(int idx) {
    if (idx < 0 || idx >= USER_WL_COUNT) return FETCH_API_ERR;
    if (WiFi.status() != WL_CONNECTED) return FETCH_NO_WIFI;

    FetchResult r = (idx < CRYPTO_COUNT) ? fetch_binance(idx) : fetch_yahoo(idx);
    unsigned long now = millis();
    s_due[idx] = now + ((r == FETCH_OK) ? FETCH_CANDLES_MS : CANDLES_RETRY_MS);

    if (DBG) {
        if (r == FETCH_OK) {
            CandleSeries cs;
            get_cached_candles(idx, cs);
            Serial.printf("[Candles] %s %d candles, last=%.2f, heap=%dKB\n",
                          USER_WL[idx], cs.count, cs.k[cs.count - 1].c, ESP.getFreeHeap() / 1024);
        } else {
            Serial.printf("[Candles] %s failed (%d)\n", USER_WL[idx], (int)r);
        }
    }
    return r;
}
