#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include "data_manager.h"
#include "app_config.h"
#include "secrets.h"

void data_manager_init() {
    if (DBG) Serial.println("[DataMgr] Init");
}

FetchResult fetch_crypto(const char* api_sym, const char* disp_sym, AssetData& out) {
    if (WiFi.status() != WL_CONNECTED) return FETCH_NO_WIFI;

    static WiFiClientSecure cli;
    cli.setInsecure();

    HTTPClient http;
    http.setTimeout(HTTP_TIMEOUT_MS);

    char url[128];
    snprintf(url, sizeof(url), "%s?symbol=%s", URL_BINANCE, api_sym);

    if (!http.begin(cli, url)) return FETCH_NET_ERR;
    int code = http.GET();
    if (code != 200) {
        http.end();
        cli.stop();
        return (code == -1) ? FETCH_TIMEOUT : FETCH_API_ERR;
    }

    JsonDocument filter;
    filter["lastPrice"] = true;
    filter["priceChangePercent"] = true;

    JsonDocument doc;
    auto err = deserializeJson(doc, http.getStream(),
                               DeserializationOption::Filter(filter));
    http.end();
    cli.stop();

    if (err) {
        if (DBG) Serial.printf("[DataMgr] Crypto JSON err: %s\n", err.c_str());
        return FETCH_JSON_ERR;
    }

    if (doc["lastPrice"].isNull() || doc["priceChangePercent"].isNull())
        return FETCH_JSON_ERR;

    strncpy(out.symbol, disp_sym, 11);
    out.symbol[11] = '\0';
    out.price      = doc["lastPrice"].as<float>();
    out.change_pct = doc["priceChangePercent"].as<float>();
    out.valid      = true;

    if (DBG) Serial.printf("[DataMgr] %s $%.2f %+.2f%%\n",
                           disp_sym, out.price, out.change_pct);
    return FETCH_OK;
}

FetchResult fetch_stock(const char* symbol, AssetData& out) {
    if (WiFi.status() != WL_CONNECTED) return FETCH_NO_WIFI;

    static WiFiClientSecure cli;
    cli.setInsecure();

    HTTPClient http;
    http.setTimeout(HTTP_TIMEOUT_MS);

    char url[192];
    snprintf(url, sizeof(url), "%s?symbol=%s&token=%s",
             URL_FINNHUB, symbol, FINNHUB_API_KEY);

    if (!http.begin(cli, url)) return FETCH_NET_ERR;
    int code = http.GET();
    if (code != 200) {
        http.end();
        cli.stop();
        return (code == -1) ? FETCH_TIMEOUT : FETCH_API_ERR;
    }

    JsonDocument doc;
    auto err = deserializeJson(doc, http.getStream());
    http.end();
    cli.stop();

    if (err) {
        if (DBG) Serial.printf("[DataMgr] Stock JSON err: %s\n", err.c_str());
        return FETCH_JSON_ERR;
    }

    // "c" = current price, "pc" = previous close
    float cur = doc["c"]  | 0.0f;
    float pc  = doc["pc"] | 0.0f;
    if (cur <= 0.0f) return FETCH_API_ERR;

    strncpy(out.symbol, symbol, 11);
    out.symbol[11] = '\0';
    out.price      = cur;
    out.change_pct = (pc > 0.0f) ? ((cur - pc) / pc * 100.0f) : 0.0f;
    out.valid      = true;

    if (DBG) Serial.printf("[DataMgr] %s $%.2f %+.2f%%\n",
                           symbol, cur, out.change_pct);
    return FETCH_OK;
}

// Quote for symbols Finnhub's free tier does not cover (e.g. GPW: "PKN.WA").
// Daily chart meta: regularMarketPrice + chartPreviousClose (= previous session close).
FetchResult fetch_yahoo_quote(const char* symbol, AssetData& out) {
    if (WiFi.status() != WL_CONNECTED) return FETCH_NO_WIFI;

    static WiFiClientSecure cli;
    cli.setInsecure();

    HTTPClient http;
    http.setTimeout(HTTP_TIMEOUT_MS);
    http.useHTTP10(true);   // getStream() is the raw socket: no chunked encoding

    char enc[24];
    app_config_yahoo_url_symbol(symbol, enc, sizeof(enc));

    char url[192];
    snprintf(url, sizeof(url), URL_YAHOO_CHART, enc, "1d", "1d");

    if (!http.begin(cli, url)) return FETCH_NET_ERR;
    http.addHeader("User-Agent", "ESP32-Dashboard/1.0");
    int code = http.GET();
    if (code != 200) {
        if (DBG) Serial.printf("[DataMgr] Yahoo quote %s HTTP %d\n", symbol, code);
        http.end();
        cli.stop();
        return (code == -1) ? FETCH_TIMEOUT : FETCH_API_ERR;
    }

    JsonDocument filter;
    JsonObject meta = filter["chart"]["result"].add<JsonObject>()["meta"].to<JsonObject>();
    meta["regularMarketPrice"] = true;
    meta["chartPreviousClose"] = true;

    JsonDocument doc;
    auto err = deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
    http.end();
    cli.stop();
    if (err) {
        if (DBG) Serial.printf("[DataMgr] Yahoo quote JSON err: %s\n", err.c_str());
        return FETCH_JSON_ERR;
    }

    JsonVariant m = doc["chart"]["result"][0]["meta"];
    float cur = m["regularMarketPrice"] | 0.0f;
    float pc  = m["chartPreviousClose"] | 0.0f;
    if (cur <= 0.0f) return FETCH_API_ERR;

    strncpy(out.symbol, symbol, sizeof(out.symbol) - 1);
    out.symbol[sizeof(out.symbol) - 1] = '\0';
    out.price      = cur;
    out.change_pct = (pc > 0.0f) ? ((cur - pc) / pc * 100.0f) : 0.0f;
    out.valid      = true;

    if (DBG) Serial.printf("[DataMgr] %s %.2f %+.2f%%\n", symbol, cur, out.change_pct);
    return FETCH_OK;
}
