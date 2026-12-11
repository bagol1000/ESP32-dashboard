#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <ArduinoJson.h>
#include <cstring>
#include "api_server.h"
#include "app_config.h"
#include "secrets.h"

static WebServer s_server(API_PORT);
static bool      s_restart_pending = false;

// ---------------------------------------------------------------- helpers

static void add_cors() {
    s_server.sendHeader("Access-Control-Allow-Origin", "*");
    s_server.sendHeader("Access-Control-Allow-Headers", "Content-Type, X-Api-Key");
    s_server.sendHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
}

static void send_json(int code, JsonDocument& doc) {
    String out;
    serializeJson(doc, out);
    add_cors();
    s_server.send(code, "application/json", out);
}

static void send_error(int code, const char* msg) {
    JsonDocument doc;
    doc["error"] = msg;
    send_json(code, doc);
}

static bool authorized() {
#ifdef API_TOKEN
    if (s_server.header("X-Api-Key") != API_TOKEN) {
        send_error(401, "missing or wrong X-Api-Key");
        return false;
    }
#endif
    return true;
}

static int index_of(const char* const* list, int n, const char* value) {
    if (!value) return -1;
    for (int i = 0; i < n; i++)
        if (strcmp(list[i], value) == 0) return i;
    return -1;
}

// ---------------------------------------------------------------- JSON <-> settings

static void config_to_json(const AppSettings& c, JsonDocument& doc) {
    doc["brightness"]   = c.brightness;
    doc["rotation_sec"] = c.rotation_sec;
    doc["auto_rotate"]  = c.auto_rotate != 0;
    doc["theme"]        = APP_THEMES[c.theme];
    doc["light_mode"]   = c.light_mode != 0;
    doc["transition"]   = APP_TRANSITIONS[c.transition];

    JsonObject screens = doc["screens"].to<JsonObject>();
    for (int i = 0; i < SCR_COUNT; i++) screens[APP_SCREEN_NAMES[i]] = (c.active_mask & (1 << i)) != 0;

    JsonObject chart = doc["chart"].to<JsonObject>();
    chart["interval"]  = c.interval;
    chart["dwell_sec"] = c.chart_dwell_sec;

    JsonArray wl = doc["watchlist"].to<JsonArray>();
    for (int i = 0; i < c.wl_count; i++) {
        JsonObject e = wl.add<JsonObject>();
        e["symbol"] = c.wl[i].symbol;
        e["type"]   = c.wl[i].kind == KIND_CRYPTO ? "crypto" : "stock";
        e["market"] = market_name((Market)c.wl[i].market);
    }

    JsonObject opt = doc["options"].to<JsonObject>();
    JsonArray a = opt["intervals"].to<JsonArray>();
    for (int i = 0; i < APP_INTERVAL_COUNT; i++) a.add(APP_INTERVALS[i]);
    a = opt["themes"].to<JsonArray>();
    for (int i = 0; i < THEME_COUNT; i++) a.add(APP_THEMES[i]);
    a = opt["transitions"].to<JsonArray>();
    for (int i = 0; i < TRANS_COUNT; i++) a.add(APP_TRANSITIONS[i]);
    opt["watchlist_max"] = WL_MAX;
}

// Applies the keys present in 'doc' on top of 'c'. Returns NULL on success or an error text.
static const char* json_to_config(JsonDocument& doc, AppSettings& c) {
    if (!doc.is<JsonObject>()) return "body must be a JSON object";

    if (!doc["brightness"].isNull()) {
        const int v = doc["brightness"] | -1;
        if (v < 0 || v > 255) return "brightness must be 0..255";
        c.brightness = (uint8_t)v;
    }
    if (!doc["rotation_sec"].isNull()) {
        const int v = doc["rotation_sec"] | -1;
        if (v < 5 || v > 120) return "rotation_sec must be 5..120";
        c.rotation_sec = (uint8_t)v;
    }
    if (!doc["auto_rotate"].isNull()) {
        if (!doc["auto_rotate"].is<bool>()) return "auto_rotate must be true or false";
        c.auto_rotate = doc["auto_rotate"].as<bool>() ? 1 : 0;
    }
    if (!doc["theme"].isNull()) {
        const int i = index_of(APP_THEMES, THEME_COUNT, doc["theme"] | "");
        if (i < 0) return "unknown theme";
        c.theme = (uint8_t)i;
    }
    if (!doc["light_mode"].isNull()) {
        if (!doc["light_mode"].is<bool>()) return "light_mode must be true or false";
        c.light_mode = doc["light_mode"].as<bool>() ? 1 : 0;
    }
    if (!doc["transition"].isNull()) {
        const int i = index_of(APP_TRANSITIONS, TRANS_COUNT, doc["transition"] | "");
        if (i < 0) return "unknown transition";
        c.transition = (uint8_t)i;
    }
    if (!doc["screens"].isNull()) {
        JsonObject s = doc["screens"];
        if (s.isNull()) return "screens must be an object";
        for (JsonPair kv : s) {
            const int i = index_of(APP_SCREEN_NAMES, SCR_COUNT, kv.key().c_str());
            if (i < 0) return "unknown screen name";
            if (!kv.value().is<bool>()) return "screen values must be true or false";
            if (kv.value().as<bool>()) c.active_mask |= (uint8_t)(1 << i);
            else                       c.active_mask &= (uint8_t)~(1 << i);
        }
    }
    if (!doc["chart"].isNull()) {
        JsonObject ch = doc["chart"];
        if (ch.isNull()) return "chart must be an object";
        if (!ch["interval"].isNull()) {
            const char* iv = ch["interval"] | "";
            if (app_config_interval_index(iv) < 0) return "unknown chart.interval";
            strncpy(c.interval, iv, sizeof(c.interval) - 1);
            c.interval[sizeof(c.interval) - 1] = '\0';
        }
        if (!ch["dwell_sec"].isNull()) {
            const int v = ch["dwell_sec"] | -1;
            if (v < 2 || v > 60) return "chart.dwell_sec must be 2..60";
            c.chart_dwell_sec = (uint8_t)v;
        }
    }
    if (!doc["watchlist"].isNull()) {
        JsonArray wl = doc["watchlist"];
        if (wl.isNull() || wl.size() < 1 || wl.size() > WL_MAX) return "watchlist must be an array of 1..8 entries";
        int n = 0;
        for (JsonVariant v : wl) {
            // "AMD" (stock) or {"symbol":"BTC","type":"crypto"} / {"symbol":"PKN.WA","type":"stock"}
            const char* sym = v.is<const char*>() ? v.as<const char*>() : (v["symbol"] | (const char*)NULL);
            const char* type = v.is<JsonObject>() ? (v["type"] | "stock") : "stock";
            const bool crypto = strcmp(type, "crypto") == 0;
            if (!crypto && strcmp(type, "stock") != 0) return "watchlist type must be \"stock\" or \"crypto\"";
            if (!app_config_make_entry(sym, crypto, c.wl[n])) return "invalid watchlist symbol";
            n++;
        }
        c.wl_count = (uint8_t)n;
    }
    return NULL;
}

// ---------------------------------------------------------------- handlers

static void handle_info() {
    if (!authorized()) return;
    JsonDocument doc;
    doc["name"]       = FIRMWARE_NAME;
    doc["firmware"]   = FIRMWARE_VER;
    doc["api"]        = 1;
    doc["hostname"]   = API_MDNS_NAME ".local";
    doc["ip"]         = WiFi.localIP().toString();
    doc["rssi"]       = WiFi.RSSI();
    doc["uptime_sec"] = (uint32_t)(millis() / 1000UL);
    doc["heap_kb"]    = ESP.getFreeHeap() / 1024;
    doc["psram_kb"]   = ESP.getFreePsram() / 1024;
    doc["generation"] = app_config_generation();
    send_json(200, doc);
}

static void handle_get_config() {
    if (!authorized()) return;
    AppSettings c;
    app_config_get(c);
    JsonDocument doc;
    config_to_json(c, doc);
    send_json(200, doc);
}

static void handle_post_config() {
    if (!authorized()) return;
    if (!s_server.hasArg("plain")) { send_error(400, "missing JSON body"); return; }

    JsonDocument in;
    if (deserializeJson(in, s_server.arg("plain"))) { send_error(400, "invalid JSON"); return; }

    AppSettings c;
    app_config_get(c);
    const char* problem = json_to_config(in, c);
    if (problem) { send_error(400, problem); return; }

    char err[64];
    if (!app_config_set(c, err, sizeof(err))) { send_error(400, err); return; }

    app_config_get(c);
    JsonDocument out;
    config_to_json(c, out);
    // colours are baked into the widgets when the UI is built, so a new theme/mode needs a reboot
    const bool restart = (c.theme != app_config_boot_theme()) ||
                         ((c.light_mode != 0) != app_config_boot_light_mode());
    out["restarting"] = restart;
    send_json(200, out);
    if (restart) s_restart_pending = true;
}

static void handle_restart() {
    if (!authorized()) return;
    JsonDocument doc;
    doc["restarting"] = true;
    send_json(200, doc);
    s_restart_pending = true;
}

static void handle_not_found() {
    if (s_server.method() == HTTP_OPTIONS) {   // CORS preflight
        add_cors();
        s_server.send(204);
        return;
    }
    send_error(404, "not found");
}

// ---------------------------------------------------------------- task

static void task_api(void* p) {
    while (WiFi.status() != WL_CONNECTED) vTaskDelay(pdMS_TO_TICKS(500));

    if (MDNS.begin(API_MDNS_NAME)) MDNS.addService("http", "tcp", API_PORT);
    else if (DBG) Serial.println("[API] mDNS start failed");

    static const char* headers[] = {"X-Api-Key"};
    s_server.collectHeaders(headers, 1);
    s_server.on("/api/v1/info",    HTTP_GET,  handle_info);
    s_server.on("/api/v1/config",  HTTP_GET,  handle_get_config);
    s_server.on("/api/v1/config",  HTTP_POST, handle_post_config);
    s_server.on("/api/v1/restart", HTTP_POST, handle_restart);
    s_server.onNotFound(handle_not_found);
    s_server.begin();
    if (DBG) Serial.printf("[API] http://%s.local  (http://%s)\n", API_MDNS_NAME, WiFi.localIP().toString().c_str());

    for (;;) {
        s_server.handleClient();
        if (s_restart_pending) {
            vTaskDelay(pdMS_TO_TICKS(500));   // let the response leave
            ESP.restart();
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void api_server_init() {
    xTaskCreatePinnedToCore(task_api, "api", 8192, NULL, 1, NULL, 0);
}
