#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include "fetch_macro.h"

static MacroData s_cache;

void fetch_macro_init() {
    s_cache.vix        = 0.0f;
    s_cache.fear_greed = 0;
    strcpy(s_cache.fg_label, "N/A");
    s_cache.valid      = false;
}

static FetchResult fetch_vix(float* out) {
    static WiFiClientSecure cli;
    cli.setInsecure();

    HTTPClient http;
    http.setTimeout(HTTP_TIMEOUT_MS);

    if (!http.begin(cli, URL_YAHOO_VIX)) return FETCH_NET_ERR;
    http.addHeader("User-Agent", "ESP32-Dashboard/1.0");
    int code = http.GET();
    if (code != 200) {
        if (DBG) Serial.printf("[Macro] Yahoo VIX HTTP %d\n", code);
        http.end();
        return FETCH_API_ERR;
    }

    StaticJsonDocument<64> filter;
    filter["chart"]["result"][0]["meta"]["regularMarketPrice"] = true;

    StaticJsonDocument<JSON_MACRO_SZ> doc;
    auto err = deserializeJson(doc, http.getStream(),
                               DeserializationOption::Filter(filter));
    http.end();

    if (err) {
        if (DBG) Serial.printf("[Macro] Yahoo VIX JSON err: %s\n", err.c_str());
        return FETCH_JSON_ERR;
    }

    JsonVariant price = doc["chart"]["result"][0]["meta"]["regularMarketPrice"];
    if (price.isNull()) return FETCH_JSON_ERR;

    *out = price.as<float>();
    if (DBG) Serial.printf("[Macro] VIX: %.2f\n", *out);
    return FETCH_OK;
}

static FetchResult fetch_fg(int* out_val, char* out_label) {
    static WiFiClientSecure cli;
    cli.setInsecure();

    HTTPClient http;
    http.setTimeout(HTTP_TIMEOUT_MS);

    if (!http.begin(cli, URL_CRYPTO_FNG)) return FETCH_NET_ERR;
    int code = http.GET();
    if (code != 200) {
        if (DBG) Serial.printf("[Macro] Crypto F&G HTTP %d\n", code);
        http.end();
        return FETCH_API_ERR;
    }

    StaticJsonDocument<384> doc;
    auto err = deserializeJson(doc, http.getStream());
    http.end();

    if (err) {
        if (DBG) Serial.printf("[Macro] Crypto F&G JSON err: %s\n", err.c_str());
        return FETCH_JSON_ERR;
    }

    if (!doc.containsKey("data")) return FETCH_JSON_ERR;
    JsonArray data = doc["data"].as<JsonArray>();
    if (data.size() == 0) return FETCH_JSON_ERR;

    const char* val_str = data[0]["value"];
    const char* classification = data[0]["value_classification"];

    if (!val_str) return FETCH_JSON_ERR;

    *out_val = atoi(val_str);
    if (classification) {
        strncpy(out_label, classification, 15);
        out_label[15] = '\0';
    } else {
        strcpy(out_label, "N/A");
    }

    if (DBG) Serial.printf("[Macro] Crypto F&G: %d (%s)\n", *out_val, out_label);
    return FETCH_OK;
}

FetchResult fetch_macro_data(MacroData& out) {
    if (WiFi.status() != WL_CONNECTED) return FETCH_NO_WIFI;

    bool any_ok = false;

    float vix = 0.0f;
    if (fetch_vix(&vix) == FETCH_OK) {
        out.vix = vix;
        any_ok = true;
    } else {
        out.vix = s_cache.vix;
    }

    int fg = 0;
    char label[16];
    if (fetch_fg(&fg, label) == FETCH_OK) {
        out.fear_greed = fg;
        strncpy(out.fg_label, label, 15);
        out.fg_label[15] = '\0';
        any_ok = true;
    } else {
        out.fear_greed = s_cache.fear_greed;
        strncpy(out.fg_label, s_cache.fg_label, 15);
        out.fg_label[15] = '\0';
    }

    out.valid = any_ok;
    if (any_ok) s_cache = out;   // update cache on success

    return any_ok ? FETCH_OK : FETCH_API_ERR;
}
