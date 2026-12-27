#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <cstring>
#include "fetch_macro.h"

static MacroData s_cache;

void fetch_macro_init() {
    s_cache.vix          = 0.0f;
    s_cache.vix_prev     = 0.0f;
    s_cache.fear_greed   = 0;
    s_cache.fg_yesterday = -1;
    s_cache.fg_week      = -1;
    strcpy(s_cache.fg_label, "N/A");
    s_cache.valid        = false;
}

static FetchResult fetch_vix(float* out_vix, float* out_prev) {
    static WiFiClientSecure cli;
    cli.setInsecure();

    HTTPClient http;
    http.setTimeout(HTTP_TIMEOUT_MS);
    http.useHTTP10(true);   // raw stream without chunked transfer encoding

    if (!http.begin(cli, URL_YAHOO_VIX)) return FETCH_NET_ERR;
    http.addHeader("User-Agent", "ESP32-Dashboard/1.0");
    int code = http.GET();
    if (code != 200) {
        if (DBG) Serial.printf("[Macro] Yahoo VIX HTTP %d\n", code);
        http.end();
        cli.stop();
        return (code == -1) ? FETCH_TIMEOUT : FETCH_API_ERR;
    }

    JsonDocument filter;
    filter["chart"]["result"][0]["meta"]["regularMarketPrice"] = true;
    filter["chart"]["result"][0]["meta"]["chartPreviousClose"] = true;

    JsonDocument doc;
    auto err = deserializeJson(doc, http.getStream(),
                               DeserializationOption::Filter(filter));
    http.end();
    cli.stop();

    if (err) {
        if (DBG) Serial.printf("[Macro] Yahoo VIX JSON err: %s\n", err.c_str());
        return FETCH_JSON_ERR;
    }

    JsonVariant meta  = doc["chart"]["result"][0]["meta"];
    JsonVariant price = meta["regularMarketPrice"];
    if (price.isNull()) return FETCH_JSON_ERR;

    *out_vix = price.as<float>();
    JsonVariant prev = meta["chartPreviousClose"];
    *out_prev = prev.isNull() ? 0.0f : prev.as<float>();

    if (DBG) Serial.printf("[Macro] VIX: %.2f (prev %.2f)\n", *out_vix, *out_prev);
    return FETCH_OK;
}

static FetchResult fetch_fg(int* out_val, int* out_yest, int* out_week, char* out_label) {
    static WiFiClientSecure cli;
    cli.setInsecure();

    HTTPClient http;
    http.setTimeout(HTTP_TIMEOUT_MS);
    http.useHTTP10(true);   // raw stream without chunked transfer encoding

    if (!http.begin(cli, URL_CRYPTO_FNG)) return FETCH_NET_ERR;
    int code = http.GET();
    if (code != 200) {
        if (DBG) Serial.printf("[Macro] Crypto F&G HTTP %d\n", code);
        http.end();
        cli.stop();
        return (code == -1) ? FETCH_TIMEOUT : FETCH_API_ERR;
    }

    JsonDocument filter;
    filter["data"][0]["value"] = true;
    filter["data"][0]["value_classification"] = true;

    JsonDocument doc;
    auto err = deserializeJson(doc, http.getStream(),
                               DeserializationOption::Filter(filter));
    http.end();
    cli.stop();

    if (err) {
        if (DBG) Serial.printf("[Macro] Crypto F&G JSON err: %s\n", err.c_str());
        return FETCH_JSON_ERR;
    }

    JsonArray data = doc["data"].as<JsonArray>();
    if (data.isNull() || data.size() == 0) return FETCH_JSON_ERR;

    const char* val_str        = data[0]["value"];
    const char* classification = data[0]["value_classification"];
    if (!val_str) return FETCH_JSON_ERR;

    *out_val  = atoi(val_str);
    *out_yest = -1;
    *out_week = -1;

    if (data.size() >= 2) {
        const char* yest_str = data[1]["value"];
        if (yest_str) *out_yest = atoi(yest_str);
    }
    if (data.size() >= 3) {
        const char* week_str = data[data.size() - 1]["value"];
        if (week_str) *out_week = atoi(week_str);
    }

    if (classification) {
        strncpy(out_label, classification, 15);
        out_label[15] = '\0';
    } else {
        strcpy(out_label, "N/A");
    }

    if (DBG) Serial.printf("[Macro] Crypto F&G: %d (%s) yest=%d 7d=%d\n",
                           *out_val, out_label, *out_yest, *out_week);
    return FETCH_OK;
}

FetchResult fetch_macro_data(MacroData& out) {
    if (WiFi.status() != WL_CONNECTED) return FETCH_NO_WIFI;

    bool any_ok = false;

    float vix = 0.0f, vix_prev = 0.0f;
    if (fetch_vix(&vix, &vix_prev) == FETCH_OK) {
        out.vix      = vix;
        out.vix_prev = vix_prev;
        any_ok = true;
    } else {
        out.vix      = s_cache.vix;
        out.vix_prev = s_cache.vix_prev;
    }

    int fg = 0, fg_yest = -1, fg_week = -1;
    char label[16];
    if (fetch_fg(&fg, &fg_yest, &fg_week, label) == FETCH_OK) {
        out.fear_greed   = fg;
        out.fg_yesterday = fg_yest;
        out.fg_week      = fg_week;
        strncpy(out.fg_label, label, 15);
        out.fg_label[15] = '\0';
        any_ok = true;
    } else {
        out.fear_greed   = s_cache.fear_greed;
        out.fg_yesterday = s_cache.fg_yesterday;
        out.fg_week      = s_cache.fg_week;
        strncpy(out.fg_label, s_cache.fg_label, 15);
        out.fg_label[15] = '\0';
    }

    out.valid = any_ok;
    if (any_ok) s_cache = out;   // update cache on success

    return any_ok ? FETCH_OK : FETCH_API_ERR;
}
