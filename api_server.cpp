#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <ArduinoJson.h>
#include <cstring>
#include "api_server.h"
#include "app_config.h"
#include "runtime_state.h"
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

static bool parse_hex_rgb(const char* s, uint32_t& out) {
    if (!s || s[0] != '#' || strlen(s) != 7) return false;
    uint32_t v = 0;
    for (int i = 1; i <= 6; i++) {
        char c = s[i];
        int d = (c >= '0' && c <= '9') ? (c - '0')
              : (c >= 'a' && c <= 'f') ? (c - 'a' + 10)
              : (c >= 'A' && c <= 'F') ? (c - 'A' + 10) : -1;
        if (d < 0) return false;
        v = (v << 4) | (uint32_t)d;
    }
    out = v;
    return true;
}

static void fmt_hex_rgb(uint32_t rgb, char* buf, size_t sz) {
    snprintf(buf, sz, "#%06lX", (unsigned long)(rgb & 0xFFFFFFU));
}

// ---------------------------------------------------------------- JSON <-> settings

static void config_to_json(const AppSettings& c, JsonDocument& doc) {
    doc["brightness"]   = c.brightness;
    doc["rotation_sec"] = c.rotation_sec;
    doc["auto_rotate"]  = c.auto_rotate != 0;
    doc["theme"]        = APP_THEMES[c.theme < THEME_COUNT ? c.theme : 0];
    doc["light_mode"]   = c.light_mode != 0;
    doc["transition"]   = APP_TRANSITIONS[c.transition < TRANS_COUNT ? c.transition : 0];
    doc["orientation"]  = c.orientation;

    JsonObject cc = doc["custom_colors"].to<JsonObject>();
    char hex[8];
    fmt_hex_rgb(c.custom_up, hex, sizeof(hex));     cc["up"]     = hex;
    fmt_hex_rgb(c.custom_down, hex, sizeof(hex));   cc["down"]   = hex;
    fmt_hex_rgb(c.custom_accent, hex, sizeof(hex)); cc["accent"] = hex;

    JsonObject screens = doc["screens"].to<JsonObject>();
    for (int i = 0; i < SCR_COUNT; i++) screens[APP_SCREEN_NAMES[i]] = (c.active_mask & (1 << i)) != 0;

    JsonObject chart = doc["chart"].to<JsonObject>();
    chart["interval"]  = c.interval;
    chart["dwell_sec"] = c.chart_dwell_sec;
    chart["ema9"]      = (c.chart_flags & CHART_FLAG_EMA9) != 0;
    chart["ema20"]     = (c.chart_flags & CHART_FLAG_EMA20) != 0;
    chart["rsi14"]     = (c.chart_flags & CHART_FLAG_RSI14) != 0;
    chart["volume"]    = (c.chart_flags & CHART_FLAG_VOLUME) != 0;

    JsonObject wll = doc["watchlist_layout"].to<JsonObject>();
    wll["density"]    = c.wl_density;
    wll["style"]      = APP_WL_STYLES[c.wl_style < WL_STYLE_COUNT ? c.wl_style : 0];
    wll["chart_type"] = APP_WL_CHART_TYPES[c.wl_chart_type < WL_CHART_COUNT ? c.wl_chart_type : 0];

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
    a = opt["watchlist_densities"].to<JsonArray>();
    static const uint8_t densities[] = {0, 1, 2, 4, 6, 8};
    for (unsigned i = 0; i < sizeof(densities); i++) a.add(densities[i]);
    a = opt["watchlist_styles"].to<JsonArray>();
    for (int i = 0; i < WL_STYLE_COUNT; i++) a.add(APP_WL_STYLES[i]);
    a = opt["watchlist_chart_types"].to<JsonArray>();
    for (int i = 0; i < WL_CHART_COUNT; i++) a.add(APP_WL_CHART_TYPES[i]);
    a = opt["orientations"].to<JsonArray>();
    a.add(90);
    a.add(270);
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
    if (!doc["orientation"].isNull()) {
        const int rot = doc["orientation"] | -1;
        if (rot != 90 && rot != 270) return "orientation must be 90 or 270";
        c.orientation = (uint16_t)rot;
    }
    if (!doc["custom_colors"].isNull()) {
        JsonObject cc = doc["custom_colors"];
        if (cc.isNull()) return "custom_colors must be an object";
        if (!cc["up"].isNull() && !parse_hex_rgb(cc["up"] | "", c.custom_up))
            return "custom_colors.up must be #RRGGBB";
        if (!cc["down"].isNull() && !parse_hex_rgb(cc["down"] | "", c.custom_down))
            return "custom_colors.down must be #RRGGBB";
        if (!cc["accent"].isNull() && !parse_hex_rgb(cc["accent"] | "", c.custom_accent))
            return "custom_colors.accent must be #RRGGBB";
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
        auto parse_flag = [&](const char* key, uint8_t bit) -> const char* {
            if (ch[key].isNull()) return NULL;
            if (!ch[key].is<bool>()) return "chart indicator flags must be true or false";
            if (ch[key].as<bool>()) c.chart_flags |= bit;
            else                    c.chart_flags &= (uint8_t)~bit;
            return NULL;
        };
        const char* fe = NULL;
        if ((fe = parse_flag("ema9",   CHART_FLAG_EMA9)))   return fe;
        if ((fe = parse_flag("ema20",  CHART_FLAG_EMA20)))  return fe;
        if ((fe = parse_flag("rsi14",  CHART_FLAG_RSI14)))  return fe;
        if ((fe = parse_flag("volume", CHART_FLAG_VOLUME))) return fe;
    }
    if (!doc["watchlist_layout"].isNull()) {
        JsonObject wll = doc["watchlist_layout"];
        if (wll.isNull()) return "watchlist_layout must be an object";
        if (!wll["density"].isNull()) {
            const int d = wll["density"] | -1;
            if (d != 0 && d != 1 && d != 2 && d != 4 && d != 6 && d != 8)
                return "watchlist_layout.density must be 0, 1, 2, 4, 6 or 8";
            c.wl_density = (uint8_t)d;
        }
        if (!wll["style"].isNull()) {
            const int i = index_of(APP_WL_STYLES, WL_STYLE_COUNT, wll["style"] | "");
            if (i < 0) return "unknown watchlist_layout.style";
            c.wl_style = (uint8_t)i;
        }
        if (!wll["chart_type"].isNull()) {
            const int i = index_of(APP_WL_CHART_TYPES, WL_CHART_COUNT, wll["chart_type"] | "");
            if (i < 0) return "unknown watchlist_layout.chart_type";
            c.wl_chart_type = (uint8_t)i;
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
    // colours are baked into the widgets when the UI is built, so a new theme/mode/custom palette needs a reboot
    const bool restart = app_config_needs_reboot(c);
    out["restarting"] = restart;
    send_json(200, out);
    if (restart) s_restart_pending = true;
}

static void handle_status() {
    if (!authorized()) return;
    RuntimeStatus st;
    runtime_get_status(st);
    const unsigned long now = millis();

    JsonDocument doc;
    const uint8_t scr = st.current_screen < SCR_COUNT ? st.current_screen : 0;
    doc["current_screen"]      = APP_SCREEN_NAMES[scr];
    doc["screen_index"]        = scr;
    doc["auto_rotate"]         = st.auto_rotate;
    doc["paused"]              = st.paused;
    if (st.pinned_screen >= 0 && st.pinned_screen < SCR_COUNT)
        doc["pinned"]          = APP_SCREEN_NAMES[st.pinned_screen];
    else
        doc["pinned"]          = nullptr;
    doc["standby"]             = st.standby;
    doc["brightness_live"]     = st.brightness_live;
    doc["dwell_remaining_sec"] = st.dwell_remaining_sec;
    doc["chart_symbol"]        = st.chart_symbol;
    doc["header_status"]       = st.header_status;
    doc["wifi_connected"]      = st.wifi_connected;
    doc["rssi"]                = WiFi.RSSI();
    doc["generation"]          = app_config_generation();

    JsonObject loading = doc["loading"].to<JsonObject>();
    loading["watchlist"] = st.loading_watchlist;
    loading["movers"]    = st.loading_movers;

    JsonArray wl = doc["watchlist"].to<JsonArray>();
    for (int i = 0; i < st.wl_count && i < WL_MAX; i++) {
        const WlSlotStatus& s = st.wl[i];
        JsonObject e = wl.add<JsonObject>();
        e["symbol"]     = s.symbol;
        e["type"]       = s.kind == KIND_CRYPTO ? "crypto" : "stock";
        e["market"]     = market_name((Market)s.market);
        e["price"]      = s.has_quote ? s.price : 0.0f;
        e["change_pct"] = s.has_quote ? s.change_pct : 0.0f;
        const char* err_name = fetch_result_name((FetchResult)s.last_err);
        if (s.has_quote)      e["status"] = "ok";
        else if (err_name)    e["status"] = "error";
        else                  e["status"] = "loading";
        if (err_name)         e["error"]  = err_name;
        else                  e["error"]  = nullptr;
        if (s.has_quote && s.quote_ms > 0)
            e["age_sec"] = (uint32_t)((now - s.quote_ms) / 1000UL);
        else
            e["age_sec"] = nullptr;
        e["candles_ok"] = s.candles_ok;
    }

    send_json(200, doc);
}

static void handle_control() {
    if (!authorized()) return;
    if (!s_server.hasArg("plain")) { send_error(400, "missing JSON body"); return; }

    JsonDocument in;
    if (deserializeJson(in, s_server.arg("plain"))) { send_error(400, "invalid JSON"); return; }
    if (!in.is<JsonObject>()) { send_error(400, "body must be a JSON object"); return; }

    bool did_any = false;

    if (!in["brightness"].isNull()) {
        if (!in["brightness"].is<int>()) { send_error(400, "brightness must be 0..255"); return; }
        const int v = in["brightness"].as<int>();
        if (v < 0 || v > 255) { send_error(400, "brightness must be 0..255"); return; }
        runtime_apply_live_brightness((uint8_t)v, true);
        did_any = true;
    }

    if (!in["action"].isNull()) {
        const char* act = in["action"] | "";
        ControlCmd cmd = {CTRL_NONE, -1, -1};

        if (strcmp(act, "next") == 0)         cmd.action = CTRL_NEXT;
        else if (strcmp(act, "prev") == 0)    cmd.action = CTRL_PREV;
        else if (strcmp(act, "pause") == 0)   cmd.action = CTRL_PAUSE;
        else if (strcmp(act, "resume") == 0)  cmd.action = CTRL_RESUME;
        else if (strcmp(act, "unpin") == 0)   cmd.action = CTRL_UNPIN;
        else if (strcmp(act, "refresh") == 0) cmd.action = CTRL_REFRESH;
        else if (strcmp(act, "goto") == 0) {
            const int idx = index_of(APP_SCREEN_NAMES, SCR_COUNT, in["screen"] | "");
            if (idx < 0) { send_error(400, "goto requires valid screen name"); return; }
            cmd.action = CTRL_GOTO;
            cmd.screen = (int8_t)idx;
        } else if (strcmp(act, "pin") == 0) {
            cmd.action = CTRL_PIN;
            if (!in["screen"].isNull()) {
                const int idx = index_of(APP_SCREEN_NAMES, SCR_COUNT, in["screen"] | "");
                if (idx < 0) { send_error(400, "unknown screen name"); return; }
                cmd.screen = (int8_t)idx;
            }
        } else if (strcmp(act, "standby") == 0) {
            cmd.action = CTRL_STANDBY;
            if (!in["on"].isNull()) {
                if (!in["on"].is<bool>()) { send_error(400, "on must be true or false"); return; }
                cmd.flag = in["on"].as<bool>() ? 1 : 0;
            }
        } else if (strcmp(act, "message") == 0) {
            const char* txt = in["text"] | "";
            if (!txt[0]) { send_error(400, "message requires non-empty text"); return; }
            OverlayCmd ovl;
            memset(&ovl, 0, sizeof(ovl));
            ovl.type = OVL_CMD_MESSAGE;
            strncpy(ovl.text, txt, sizeof(ovl.text) - 1);
            const long dur = in["duration_sec"] | 0L;
            ovl.duration_sec = (dur > 0) ? (uint32_t)dur : 0UL;
            runtime_send_overlay(ovl);
            did_any = true;
            cmd.action = CTRL_NONE;
        } else if (strcmp(act, "pomodoro") == 0) {
            OverlayCmd ovl;
            memset(&ovl, 0, sizeof(ovl));
            ovl.type = OVL_CMD_POMODORO;
            const char* lbl = in["label"] | "FOCUS";
            strncpy(ovl.label, lbl, sizeof(ovl.label) - 1);
            const long tot = in["total_sec"] | 1500L;
            const long rem = in["remaining_sec"].isNull() ? tot : (in["remaining_sec"] | tot);
            ovl.total_sec     = (tot > 0) ? (uint32_t)tot : 1500UL;
            ovl.remaining_sec = (rem >= 0) ? (uint32_t)rem : 0UL;
            ovl.running       = in["running"].isNull() ? true : in["running"].as<bool>();
            runtime_send_overlay(ovl);
            did_any = true;
            cmd.action = CTRL_NONE;
        } else if (strcmp(act, "alert") == 0) {
            OverlayCmd ovl;
            memset(&ovl, 0, sizeof(ovl));
            ovl.type = OVL_CMD_ALERT;
            const char* sym = in["symbol"] | "ALERT";
            strncpy(ovl.text, sym, sizeof(ovl.text) - 1);
            ovl.change_pct   = in["change_pct"] | 0.0f;
            ovl.price        = in["price"] | 0.0f;
            const long dur   = in["duration_sec"] | 15L;
            ovl.duration_sec = (dur > 0) ? (uint32_t)dur : 15UL;
            runtime_send_overlay(ovl);
            did_any = true;
            cmd.action = CTRL_NONE;
        } else if (strcmp(act, "clear_overlay") == 0) {
            OverlayCmd ovl;
            memset(&ovl, 0, sizeof(ovl));
            ovl.type = OVL_CMD_CLEAR;
            runtime_send_overlay(ovl);
            did_any = true;
            cmd.action = CTRL_NONE;
        } else {
            send_error(400, "unknown action");
            return;
        }

        if (cmd.action == CTRL_REFRESH) {
            runtime_request_refresh();
            did_any = true;
        } else if (cmd.action != CTRL_NONE) {
            runtime_send_control(cmd);
            did_any = true;
        }
    }

    if (!did_any) { send_error(400, "specify action and/or brightness"); return; }

    // Brief yield so ui_consumer_task can reflect fast state changes when idle
    vTaskDelay(pdMS_TO_TICKS(20));

    RuntimeStatus st;
    runtime_get_status(st);
    const uint8_t scr = st.current_screen < SCR_COUNT ? st.current_screen : 0;

    JsonDocument out;
    out["ok"]              = true;
    out["current_screen"]  = APP_SCREEN_NAMES[scr];
    out["paused"]          = st.paused;
    if (st.pinned_screen >= 0 && st.pinned_screen < SCR_COUNT)
        out["pinned"]      = APP_SCREEN_NAMES[st.pinned_screen];
    else
        out["pinned"]      = nullptr;
    out["standby"]         = st.standby;
    out["brightness_live"] = st.brightness_live;
    send_json(200, out);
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
    s_server.on("/api/v1/status",  HTTP_GET,  handle_status);
    s_server.on("/api/v1/control", HTTP_POST, handle_control);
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
