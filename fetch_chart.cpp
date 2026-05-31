#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <time.h>
#include <cstring>
#include <cmath>
#include "fetch_chart.h"

static ChartData s_cache;

void fetch_chart_init() {
    memset(&s_cache, 0, sizeof(s_cache));
    s_cache.valid = false;
}

void get_cached_chart(ChartData& out) {
    out = s_cache;
}

FetchResult fetch_chart_data(const char* ticker, ChartData& out) {
    if (!ticker) return FETCH_API_ERR;
    if (WiFi.status() != WL_CONNECTED) return FETCH_NO_WIFI;

    char url[192];
    snprintf(url, sizeof(url), URL_YAHOO_CHART, ticker, CHART_RANGE, CHART_INTERVAL);

    static WiFiClientSecure cli;
    cli.setInsecure();

    HTTPClient http;
    http.setTimeout(HTTP_TIMEOUT_MS);
    if (!http.begin(cli, url)) return FETCH_NET_ERR;
    http.addHeader("User-Agent", "ESP32-Dashboard/1.0");

    int code = http.GET();
    if (code != 200) {
        if (DBG) Serial.printf("[Chart] HTTP %d for %s\n", code, ticker);
        http.end();
        return (code == -1) ? FETCH_TIMEOUT : FETCH_API_ERR;
    }

    StaticJsonDocument<256> filter;
    filter["chart"]["result"][0]["meta"]["regularMarketPrice"]   = true;
    filter["chart"]["result"][0]["meta"]["regularMarketDayHigh"] = true;
    filter["chart"]["result"][0]["meta"]["regularMarketDayLow"]  = true;
    filter["chart"]["result"][0]["meta"]["chartPreviousClose"]   = true;
    filter["chart"]["result"][0]["indicators"]["quote"][0]["close"] = true;

    DynamicJsonDocument doc(JSON_CHART_SZ);
    auto err = deserializeJson(doc, http.getStream(),
                               DeserializationOption::Filter(filter));
    http.end();
    if (err) {
        if (DBG) Serial.printf("[Chart] JSON err: %s\n", err.c_str());
        return FETCH_JSON_ERR;
    }

    JsonVariant res0 = doc["chart"]["result"][0];
    if (res0.isNull()) return FETCH_JSON_ERR;

    JsonVariant meta = res0["meta"];
    if (meta.isNull()) return FETCH_JSON_ERR;

    out.last_price = meta["regularMarketPrice"]   | 0.0f;
    out.day_high   = meta["regularMarketDayHigh"] | 0.0f;
    out.day_low    = meta["regularMarketDayLow"]  | 0.0f;
    out.prev_close = meta["chartPreviousClose"]   | 0.0f;

    JsonArray closes = res0["indicators"]["quote"][0]["close"].as<JsonArray>();
    out.point_count = 0;
    out.open = 0.0f;
    bool seen_open = false;

    for (JsonVariant v : closes) {
        if (out.point_count >= CHART_MAX_POINTS) break;
        if (v.isNull()) continue;   // out-of-hours gap
        float c = v.as<float>();
        if (!isfinite(c) || c <= 0.0f) continue;
        if (!seen_open) { out.open = c; seen_open = true; }
        out.closes[out.point_count++] = c;
    }

    if (out.point_count < 2) {
        if (DBG) Serial.printf("[Chart] %s: too few points (%d)\n",
                               ticker, out.point_count);
        return FETCH_API_ERR;
    }

    strncpy(out.symbol, ticker, sizeof(out.symbol) - 1);
    out.symbol[sizeof(out.symbol) - 1] = '\0';
    out.valid = true;

    time_t now = time(NULL);
    if (now > 1700000000) {
        struct tm* lt = localtime(&now);
        if (lt) {
            snprintf(out.last_update, sizeof(out.last_update),
                     "%02d:%02d", lt->tm_hour, lt->tm_min);
        }
    } else {
        strcpy(out.last_update, "--:--");
    }

    s_cache = out;

    if (DBG) Serial.printf("[Chart] %s pts=%d last=%.2f open=%.2f range=%.2f-%.2f\n",
                           ticker, out.point_count, out.last_price,
                           out.open, out.day_low, out.day_high);
    return FETCH_OK;
}
