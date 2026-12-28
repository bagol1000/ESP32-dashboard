#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <ArduinoJson.h>
#include <cmath>
#include <cstring>
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "api_server.h"
#include "app_config.h"
#include "net_config.h"
#include "wifi_prov.h"
#include "ota_manager.h"
#include "runtime_state.h"
#include "ui_common.h"
#include "ui_overlay.h"
#include "secrets.h"

static WebServer s_server(API_PORT);
static bool      s_restart_pending = false;

// Ephemeral 6-digit PIN pairing session (shown exclusively on physical LCD for 120 s)
static char          s_pair_pin[8]     = "";
static unsigned long s_pair_expires_ms = 0;
static uint8_t       s_pair_attempts   = 0;

// Route API JSON documents, scratch config, and HTTP response serialization into PSRAM
// (~5 MB free) so /api/v1/config (~8 KB JSON) never competes with mbedTLS internal SRAM.
struct ApiPsramAllocator : ArduinoJson::Allocator {
    void* allocate(size_t size) override {
        void* p = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        return p ? p : malloc(size);
    }
    void deallocate(void* ptr) override { free(ptr); }
    void* reallocate(void* ptr, size_t new_size) override {
        void* p = heap_caps_realloc(ptr, new_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        return p ? p : realloc(ptr, new_size);
    }
};
static ApiPsramAllocator s_api_alloc;
static const size_t      API_JSON_CAP = 12288;
static char*             s_api_buf    = NULL;
static AppSettings*      s_api_cfg    = NULL;

// ---------------------------------------------------------------- helpers

static void add_cors() {
    s_server.sendHeader("Access-Control-Allow-Origin", "*");
    s_server.sendHeader("Access-Control-Allow-Headers", "Content-Type, X-Api-Key");
    s_server.sendHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
}

static void send_json(int code, JsonDocument& doc) {
    if (!s_api_buf) s_api_buf = (char*)heap_caps_malloc(API_JSON_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    add_cors();
    if (s_api_buf) {
        const size_t len = serializeJson(doc, s_api_buf, API_JSON_CAP - 1);
        s_api_buf[len] = '\0';
        s_server.setContentLength(len);
        s_server.send(code, "application/json", "");
        s_server.sendContent(s_api_buf, len);
    } else {
        String out;
        serializeJson(doc, out);
        s_server.send(code, "application/json", out);
    }
}

static void send_error(int code, const char* msg) {
    JsonDocument doc(&s_api_alloc);
    doc["error"] = msg;
    send_json(code, doc);
}

static bool authorized() {
    if (wifi_prov_is_ap_active()) return true;
    String key = s_server.header("X-Api-Key");
    if (net_config_is_paired()) {
        if (net_config_check_token(key.c_str())) return true;
        send_error(401, "missing or wrong X-Api-Key");
        return false;
    }
#ifdef API_TOKEN
    if (key != API_TOKEN) {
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

static void fmt_hhmm(uint16_t mins, char* buf, size_t sz) {
    const uint16_t m = (mins < 1440) ? mins : 0;
    snprintf(buf, sz, "%02u:%02u", (unsigned)(m / 60), (unsigned)(m % 60));
}

static bool parse_hhmm(const char* s, uint16_t& out) {
    if (!s || strlen(s) != 5 || s[2] != ':') return false;
    if (s[0] < '0' || s[0] > '9' || s[1] < '0' || s[1] > '9' ||
        s[3] < '0' || s[3] > '9' || s[4] < '0' || s[4] > '9') return false;
    const int hh = (s[0] - '0') * 10 + (s[1] - '0');
    const int mm = (s[3] - '0') * 10 + (s[4] - '0');
    if (hh < 0 || hh > 23 || mm < 0 || mm > 59) return false;
    out = (uint16_t)(hh * 60 + mm);
    return true;
}

// ---------------------------------------------------------------- JSON <-> settings

static void config_to_json(const AppSettings& c, JsonDocument& doc) {
    doc["brightness"]   = c.brightness;
    doc["rotation_sec"] = c.rotation_sec;
    doc["auto_rotate"]  = c.auto_rotate != 0;
    doc["theme"]        = APP_THEMES[c.theme < THEME_COUNT ? c.theme : 0];
    doc["light_mode"]   = c.light_mode != 0;
    doc["ui_style"]     = APP_UI_STYLES[c.ui_style < UI_STYLE_COUNT ? c.ui_style : UI_STYLE_STANDARD];
    doc["transition"]   = APP_TRANSITIONS[c.transition < TRANS_COUNT ? c.transition : 0];
    doc["orientation"]  = c.orientation;

    JsonObject cc = doc["custom_colors"].to<JsonObject>();
    char hex[8];
    fmt_hex_rgb(c.custom_up, hex, sizeof(hex));     cc["up"]     = hex;
    fmt_hex_rgb(c.custom_down, hex, sizeof(hex));   cc["down"]   = hex;
    fmt_hex_rgb(c.custom_accent, hex, sizeof(hex)); cc["accent"] = hex;

    JsonObject screens = doc["screens"].to<JsonObject>();
    for (int i = 0; i < SCR_COUNT; i++) screens[APP_SCREEN_NAMES[i]] = app_config_screen_enabled(c, (ScreenIndex)i);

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

    JsonObject nm = doc["night_mode"].to<JsonObject>();
    char tbuf[8];
    nm["enabled"]   = c.night_enabled != 0;
    fmt_hhmm(c.night_start_min, tbuf, sizeof(tbuf)); nm["start"] = tbuf;
    fmt_hhmm(c.night_end_min,   tbuf, sizeof(tbuf)); nm["end"]   = tbuf;
    nm["behavior"]  = APP_NIGHT_BEHAVIORS[c.night_behavior < NIGHT_BEHAVIOR_COUNT ? c.night_behavior : NIGHT_AMBIENT];
    nm["dim_level"] = c.night_dim_pct;
    JsonArray nsyms = nm["ambient_symbols"].to<JsonArray>();
    for (int i = 0; i < c.night_sym_count && i < 2; i++) {
        if (c.night_syms[i][0]) nsyms.add(c.night_syms[i]);
    }

    JsonObject mac = doc["macro"].to<JsonObject>();
    mac["vix_jitter"] = c.vix_jitter != 0;

    JsonObject sd = doc["screen_dwell"].to<JsonObject>();
    for (int i = 0; i < SCR_COUNT; i++) sd[APP_SCREEN_NAMES[i]] = app_config_screen_dwell(c, (ScreenIndex)i);

    JsonObject sk = doc["smart_skip"].to<JsonObject>();
    sk["enabled"]                 = c.smart_skip_enabled != 0;
    sk["movers_outside_session"]  = (c.smart_skip_flags & SKIP_FLAG_MOVERS_CLOSED) != 0;
    sk["heatmap_outside_session"] = (c.smart_skip_flags & SKIP_FLAG_HEATMAP_CLOSED) != 0;
    sk["empty_calendar"]          = (c.smart_skip_flags & SKIP_FLAG_EMPTY_CALENDAR) != 0;
    sk["skip_stale"]              = (c.smart_skip_flags & SKIP_FLAG_STALE_DATA) != 0;

    JsonObject bm = doc["big_mover"].to<JsonObject>();
    bm["enabled"]            = c.bm_enabled != 0;
    bm["threshold_pct"]      = c.bm_threshold_pct;
    bm["duration_sec"]       = c.bm_duration_sec;
    bm["interrupt_rotation"] = c.bm_interrupt != 0;

    JsonArray pa = doc["price_alerts"].to<JsonArray>();
    for (int i = 0; i < c.alert_count && i < PRICE_ALERTS_MAX; i++) {
        JsonObject e = pa.add<JsonObject>();
        e["symbol"]    = c.alerts[i].symbol;
        e["direction"] = APP_ALERT_DIRS[c.alerts[i].dir < ALERT_DIR_COUNT ? c.alerts[i].dir : 0];
        e["target"]    = c.alerts[i].target;
        e["enabled"]   = c.alerts[i].enabled != 0;
    }

    JsonArray ps = doc["pulse_slots"].to<JsonArray>();
    for (int i = 0; i < PULSE_SLOTS; i++) ps.add(c.pulse_slots[i]);

    JsonObject ca = doc["macro_alert"].to<JsonObject>();
    ca["enabled"]   = c.cal_alert_enabled != 0;
    ca["mode"]      = APP_CAL_ALERT_MODES[c.cal_alert_mode < CAL_ALERT_MODE_COUNT ? c.cal_alert_mode : 0];
    ca["lead_min"]  = c.cal_alert_lead_min;
    ca["high_only"] = c.cal_alert_high_only != 0;

    JsonObject ea = doc["earnings"].to<JsonObject>();
    ea["days_before"] = c.earn_days_before;
    JsonArray ec = ea["custom_symbols"].to<JsonArray>();
    for (int i = 0; i < c.earn_custom_count && i < EARN_CUSTOM_MAX; i++) {
        if (c.earn_custom[i][0]) ec.add(c.earn_custom[i]);
    }

    JsonArray pf = doc["portfolio"].to<JsonArray>();
    for (int i = 0; i < c.port_count && i < PORT_MAX; i++) {
        JsonObject e = pf.add<JsonObject>();
        e["symbol"]   = c.port[i].symbol;
        e["type"]     = c.port[i].kind == KIND_CRYPTO ? "crypto" : "stock";
        e["qty"]      = c.port[i].qty;
        e["avg_cost"] = c.port[i].avg_cost;
    }

    JsonObject nw = doc["news"].to<JsonObject>();
    JsonArray nc = nw["categories"].to<JsonArray>();
    if (c.news_cats & NEWS_CAT_GENERAL) nc.add("General");
    if (c.news_cats & NEWS_CAT_CRYPTO)  nc.add("Crypto");
    if (c.news_cats & NEWS_CAT_FOREX)   nc.add("Forex");
    if (c.news_cats & NEWS_CAT_MERGER)  nc.add("Merger");
    nw["count"] = c.news_count;

    JsonObject clk = doc["clock"].to<JsonObject>();
    clk["timezone"]   = c.tz_iana[0] ? c.tz_iana : "Europe/Warsaw";
    clk["tz_posix"]   = c.tz_posix[0] ? c.tz_posix : "CET-1CEST,M3.5.0,M10.5.0/3";
    clk["format_12h"] = c.time_fmt_12h != 0;
    doc["device_name"] = c.device_name;

    JsonObject pcm = doc["pc_monitor"].to<JsonObject>();
    pcm["name"] = c.pc_name;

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
    a = opt["ui_styles"].to<JsonArray>();
    for (int i = 0; i < UI_STYLE_COUNT; i++) a.add(APP_UI_STYLES[i]);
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
    opt["portfolio_max"] = PORT_MAX;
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
    if (!doc["ui_style"].isNull()) {
        const int i = index_of(APP_UI_STYLES, UI_STYLE_COUNT, doc["ui_style"] | "");
        c.ui_style = (i >= 0) ? (uint8_t)i : UI_STYLE_STANDARD;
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
            app_config_set_screen_enabled(c, (ScreenIndex)i, kv.value().as<bool>());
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
    if (!doc["night_mode"].isNull()) {
        JsonObject nm = doc["night_mode"];
        if (nm.isNull()) return "night_mode must be an object";
        if (!nm["enabled"].isNull()) {
            if (!nm["enabled"].is<bool>()) return "night_mode.enabled must be true or false";
            c.night_enabled = nm["enabled"].as<bool>() ? 1 : 0;
        }
        if (!nm["start"].isNull()) {
            if (!parse_hhmm(nm["start"] | "", c.night_start_min)) return "night_mode.start must be HH:MM";
        }
        if (!nm["end"].isNull()) {
            if (!parse_hhmm(nm["end"] | "", c.night_end_min)) return "night_mode.end must be HH:MM";
        }
        if (!nm["behavior"].isNull()) {
            const int i = index_of(APP_NIGHT_BEHAVIORS, NIGHT_BEHAVIOR_COUNT, nm["behavior"] | "");
            if (i < 0) return "unknown night_mode.behavior";
            c.night_behavior = (uint8_t)i;
        }
        if (!nm["dim_level"].isNull()) {
            const int v = nm["dim_level"] | -1;
            if (v < 5 || v > 30) return "night_mode.dim_level must be 5..30";
            c.night_dim_pct = (uint8_t)v;
        }
        if (!nm["ambient_symbols"].isNull()) {
            JsonArray arr = nm["ambient_symbols"];
            if (arr.isNull()) return "night_mode.ambient_symbols must be an array";
            int n = 0;
            for (JsonVariant v : arr) {
                if (n >= 2) break;
                const char* s = v | "";
                if (!s[0]) continue;
                strncpy(c.night_syms[n], s, WL_SYMBOL_LEN - 1);
                c.night_syms[n][WL_SYMBOL_LEN - 1] = '\0';
                n++;
            }
            c.night_sym_count = (uint8_t)n;
            for (int i = n; i < 2; i++) c.night_syms[i][0] = '\0';
        }
    }
    if (!doc["macro"].isNull()) {
        JsonObject mac = doc["macro"];
        if (mac.isNull()) return "macro must be an object";
        if (!mac["vix_jitter"].isNull()) {
            if (!mac["vix_jitter"].is<bool>()) return "macro.vix_jitter must be true or false";
            c.vix_jitter = mac["vix_jitter"].as<bool>() ? 1 : 0;
        }
    }
    if (!doc["screen_dwell"].isNull()) {
        JsonObject sd = doc["screen_dwell"];
        if (sd.isNull()) return "screen_dwell must be an object";
        for (JsonPair kv : sd) {
            const int i = index_of(APP_SCREEN_NAMES, SCR_COUNT, kv.key().c_str());
            if (i < 0) continue;
            const int v = kv.value() | -1;
            if (v < 5 || v > 120) return "screen_dwell values must be 5..120";
            app_config_set_screen_dwell(c, (ScreenIndex)i, (uint8_t)v);
        }
    }
    if (!doc["smart_skip"].isNull()) {
        JsonObject sk = doc["smart_skip"];
        if (sk.isNull()) return "smart_skip must be an object";
        if (!sk["enabled"].isNull()) {
            if (!sk["enabled"].is<bool>()) return "smart_skip.enabled must be true or false";
            c.smart_skip_enabled = sk["enabled"].as<bool>() ? 1 : 0;
        }
        auto parse_skip = [&](const char* key, uint8_t bit) -> const char* {
            if (sk[key].isNull()) return NULL;
            if (!sk[key].is<bool>()) return "smart_skip rule flags must be true or false";
            if (sk[key].as<bool>()) c.smart_skip_flags |= bit;
            else                    c.smart_skip_flags &= (uint8_t)~bit;
            return NULL;
        };
        const char* se = NULL;
        if ((se = parse_skip("movers_outside_session",  SKIP_FLAG_MOVERS_CLOSED)))  return se;
        if ((se = parse_skip("heatmap_outside_session", SKIP_FLAG_HEATMAP_CLOSED))) return se;
        if ((se = parse_skip("empty_calendar",          SKIP_FLAG_EMPTY_CALENDAR))) return se;
        if ((se = parse_skip("skip_stale",              SKIP_FLAG_STALE_DATA)))     return se;
    }
    if (!doc["big_mover"].isNull()) {
        JsonObject bm = doc["big_mover"];
        if (bm.isNull()) return "big_mover must be an object";
        if (!bm["enabled"].isNull()) {
            if (!bm["enabled"].is<bool>()) return "big_mover.enabled must be true or false";
            c.bm_enabled = bm["enabled"].as<bool>() ? 1 : 0;
        }
        if (!bm["threshold_pct"].isNull()) {
            const int v = bm["threshold_pct"] | -1;
            if (v < 2 || v > 50) return "big_mover.threshold_pct must be 2..50";
            c.bm_threshold_pct = (uint8_t)v;
        }
        if (!bm["duration_sec"].isNull()) {
            const int v = bm["duration_sec"] | -1;
            if (v < 5 || v > 60) return "big_mover.duration_sec must be 5..60";
            c.bm_duration_sec = (uint8_t)v;
        }
        if (!bm["interrupt_rotation"].isNull()) {
            if (!bm["interrupt_rotation"].is<bool>()) return "big_mover.interrupt_rotation must be true or false";
            c.bm_interrupt = bm["interrupt_rotation"].as<bool>() ? 1 : 0;
        }
    }
    if (!doc["price_alerts"].isNull()) {
        JsonArray pa = doc["price_alerts"];
        if (pa.isNull()) return "price_alerts must be an array";
        int n = 0;
        for (JsonVariant v : pa) {
            if (n >= PRICE_ALERTS_MAX) break;
            if (!v.is<JsonObject>()) return "price_alerts entries must be objects";
            const char* sym = v["symbol"] | "";
            if (!sym[0]) return "price_alerts.symbol required";
            const int dir = index_of(APP_ALERT_DIRS, ALERT_DIR_COUNT, v["direction"] | "");
            if (dir < 0) return "unknown price_alerts.direction";
            const float tgt = v["target"] | 0.0f;
            if (!(tgt > 0.0f)) return "price_alerts.target must be > 0";
            PriceAlertRule& r = c.alerts[n];
            memset(&r, 0, sizeof(r));
            strncpy(r.symbol, sym, WL_SYMBOL_LEN - 1);
            r.dir     = (uint8_t)dir;
            r.target  = tgt;
            r.enabled = v["enabled"].isNull() ? 1 : (v["enabled"].as<bool>() ? 1 : 0);
            n++;
        }
        c.alert_count = (uint8_t)n;
        for (int i = n; i < PRICE_ALERTS_MAX; i++) memset(&c.alerts[i], 0, sizeof(PriceAlertRule));
    }
    if (!doc["pulse_slots"].isNull()) {
        JsonArray ps = doc["pulse_slots"];
        if (ps.isNull() || ps.size() < 1) return "pulse_slots must be an array";
        int n = 0;
        for (JsonVariant v : ps) {
            if (n >= PULSE_SLOTS) break;
            const char* id = v | "";
            if (!app_config_pulse_meta(id)) return "unknown pulse_slots instrument id";
            strncpy(c.pulse_slots[n], id, sizeof(c.pulse_slots[n]) - 1);
            c.pulse_slots[n][sizeof(c.pulse_slots[n]) - 1] = '\0';
            n++;
        }
    }
    if (!doc["macro_alert"].isNull()) {
        JsonObject ca = doc["macro_alert"];
        if (ca.isNull()) return "macro_alert must be an object";
        if (!ca["enabled"].isNull()) {
            if (!ca["enabled"].is<bool>()) return "macro_alert.enabled must be true or false";
            c.cal_alert_enabled = ca["enabled"].as<bool>() ? 1 : 0;
        }
        if (!ca["mode"].isNull()) {
            const int i = index_of(APP_CAL_ALERT_MODES, CAL_ALERT_MODE_COUNT, ca["mode"] | "");
            if (i < 0) return "unknown macro_alert.mode";
            c.cal_alert_mode = (uint8_t)i;
        }
        if (!ca["lead_min"].isNull()) {
            const int v = ca["lead_min"] | -1;
            if (v < 5 || v > 60) return "macro_alert.lead_min must be 5..60";
            c.cal_alert_lead_min = (uint8_t)v;
        }
        if (!ca["high_only"].isNull()) {
            if (!ca["high_only"].is<bool>()) return "macro_alert.high_only must be true or false";
            c.cal_alert_high_only = ca["high_only"].as<bool>() ? 1 : 0;
        }
    }
    if (!doc["earnings"].isNull()) {
        JsonObject ea = doc["earnings"];
        if (ea.isNull()) return "earnings must be an object";
        if (!ea["days_before"].isNull()) {
            const int v = ea["days_before"] | -1;
            if (v < 1 || v > 30) return "earnings.days_before must be 1..30";
            c.earn_days_before = (uint8_t)v;
        }
        if (!ea["custom_symbols"].isNull()) {
            JsonArray arr = ea["custom_symbols"];
            if (arr.isNull()) return "earnings.custom_symbols must be an array";
            int n = 0;
            for (JsonVariant v : arr) {
                if (n >= EARN_CUSTOM_MAX) break;
                const char* sym = v | "";
                if (!sym[0]) continue;
                strncpy(c.earn_custom[n], sym, WL_SYMBOL_LEN - 1);
                c.earn_custom[n][WL_SYMBOL_LEN - 1] = '\0';
                n++;
            }
            c.earn_custom_count = (uint8_t)n;
            for (int i = n; i < EARN_CUSTOM_MAX; i++) c.earn_custom[i][0] = '\0';
        }
    }
    if (!doc["portfolio"].isNull()) {
        JsonArray pf = doc["portfolio"];
        if (pf.isNull()) return "portfolio must be an array";
        int n = 0;
        for (JsonVariant v : pf) {
            if (n >= PORT_MAX) break;
            if (!v.is<JsonObject>()) return "portfolio entries must be objects";
            const char* sym = v["symbol"] | "";
            if (!sym[0]) return "portfolio.symbol required";
            const char* type = v["type"] | "stock";
            const bool is_c = strcmp(type, "crypto") == 0;
            if (!is_c && strcmp(type, "stock") != 0) return "portfolio.type must be stock or crypto";
            const float qty = v["qty"] | 0.0f;
            const float cost = v["avg_cost"] | 0.0f;
            if (!(qty > 0.0f) || !(cost > 0.0f)) return "portfolio qty and avg_cost must be > 0";
            PortfolioPos& p = c.port[n];
            memset(&p, 0, sizeof(p));
            strncpy(p.symbol, sym, WL_SYMBOL_LEN - 1);
            p.kind     = is_c ? KIND_CRYPTO : KIND_STOCK;
            p.qty      = qty;
            p.avg_cost = cost;
            n++;
        }
        c.port_count = (uint8_t)n;
        for (int i = n; i < PORT_MAX; i++) memset(&c.port[i], 0, sizeof(PortfolioPos));
    }
    if (!doc["news"].isNull()) {
        JsonObject nw = doc["news"];
        if (nw.isNull()) return "news must be an object";
        if (!nw["categories"].isNull()) {
            JsonArray arr = nw["categories"];
            if (arr.isNull()) return "news.categories must be an array";
            uint8_t mask = 0;
            for (JsonVariant v : arr) {
                const char* cat = v | "";
                if (strcasecmp(cat, "general") == 0 || strcasecmp(cat, "tech") == 0) mask |= NEWS_CAT_GENERAL;
                else if (strcasecmp(cat, "crypto") == 0) mask |= NEWS_CAT_CRYPTO;
                else if (strcasecmp(cat, "forex") == 0)  mask |= NEWS_CAT_FOREX;
                else if (strcasecmp(cat, "merger") == 0) mask |= NEWS_CAT_MERGER;
            }
            c.news_cats = mask ? mask : NEWS_CAT_GENERAL;
        }
        if (!nw["count"].isNull()) {
            const int v = nw["count"] | -1;
            if (v < 3 || v > 4) return "news.count must be 3 or 4";
            c.news_count = (uint8_t)v;
        }
    }
    if (!doc["clock"].isNull()) {
        JsonObject clk = doc["clock"];
        if (clk.isNull()) return "clock must be an object";
        if (!clk["timezone"].isNull()) {
            const char* tz = clk["timezone"] | "";
            if (tz[0]) {
                strncpy(c.tz_iana, tz, sizeof(c.tz_iana) - 1);
                c.tz_iana[sizeof(c.tz_iana) - 1] = '\0';
            }
        }
        if (!clk["tz_posix"].isNull()) {
            const char* pos = clk["tz_posix"] | "";
            if (pos[0]) {
                strncpy(c.tz_posix, pos, sizeof(c.tz_posix) - 1);
                c.tz_posix[sizeof(c.tz_posix) - 1] = '\0';
            }
        }
        if (!clk["format_12h"].isNull()) {
            if (!clk["format_12h"].is<bool>()) return "clock.format_12h must be boolean";
            c.time_fmt_12h = clk["format_12h"].as<bool>() ? 1 : 0;
        }
    }
    if (!doc["device_name"].isNull()) {
        const char* dn = doc["device_name"] | "";
        strncpy(c.device_name, dn, sizeof(c.device_name) - 1);
        c.device_name[sizeof(c.device_name) - 1] = '\0';
    }
    if (!doc["pc_monitor"].isNull()) {
        JsonObject pcm = doc["pc_monitor"];
        if (pcm.isNull()) return "pc_monitor must be an object";
        if (!pcm["name"].isNull()) {
            const char* pn = pcm["name"] | "";
            strncpy(c.pc_name, pn, sizeof(c.pc_name) - 1);
            c.pc_name[sizeof(c.pc_name) - 1] = '\0';
        }
    }
    return NULL;
}

// ---------------------------------------------------------------- handlers

static void handle_info() {
    // Public discovery endpoint (no secrets exposed) so companion app can probe pairing & OTA capability
    AppSettings cur;
    app_config_get(cur);
    char mac4[8], ssid[NET_SSID_MAX];
    net_config_mac4(mac4, sizeof(mac4));
    net_config_get_wifi(ssid, sizeof(ssid), NULL, 0);

    JsonDocument doc(&s_api_alloc);
    doc["name"]         = FIRMWARE_NAME;
    doc["device_name"]  = cur.device_name[0] ? cur.device_name : "Finboard";
    doc["firmware"]     = FIRMWARE_VER;
    doc["api"]          = 1;
    doc["hostname"]     = API_MDNS_NAME ".local";
    doc["mac_id"]       = mac4;
    doc["ip"]           = wifi_prov_is_ap_active() ? WiFi.softAPIP().toString() : WiFi.localIP().toString();
    doc["rssi"]         = WiFi.RSSI();
    doc["wifi_ssid"]    = ssid;
    doc["ap_mode"]      = wifi_prov_is_ap_active();
    doc["paired"]       = net_config_is_paired();
    doc["ota_capable"]  = ota_manager_is_capable();
    doc["timezone"]     = cur.tz_iana;
    doc["format_12h"]   = cur.time_fmt_12h != 0;
    doc["uptime_sec"]   = (uint32_t)(millis() / 1000UL);
    doc["heap_kb"]      = ESP.getFreeHeap() / 1024;
    doc["psram_kb"]     = ESP.getFreePsram() / 1024;
    doc["generation"]   = app_config_generation();
    send_json(200, doc);
}

static void handle_get_config() {
    if (!authorized()) return;
    if (!s_api_cfg) s_api_cfg = (AppSettings*)heap_caps_calloc(1, sizeof(AppSettings), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_api_cfg) { send_error(503, "out of memory"); return; }
    app_config_get(*s_api_cfg);
    JsonDocument doc(&s_api_alloc);
    config_to_json(*s_api_cfg, doc);
    send_json(200, doc);
}

static void handle_post_config() {
    if (!authorized()) return;
    if (!s_server.hasArg("plain")) { send_error(400, "missing JSON body"); return; }
    if (!s_api_cfg) s_api_cfg = (AppSettings*)heap_caps_calloc(1, sizeof(AppSettings), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_api_cfg) { send_error(503, "out of memory"); return; }

    JsonDocument in(&s_api_alloc);
    if (deserializeJson(in, s_server.arg("plain"))) { send_error(400, "invalid JSON"); return; }

    app_config_get(*s_api_cfg);
    const char* problem = json_to_config(in, *s_api_cfg);
    if (problem) { send_error(400, problem); return; }

    char err[64];
    if (!app_config_set(*s_api_cfg, err, sizeof(err))) { send_error(400, err); return; }

    app_config_get(*s_api_cfg);
    JsonDocument out(&s_api_alloc);
    config_to_json(*s_api_cfg, out);
    // colours are baked into the widgets when the UI is built, so a new theme/mode/custom palette needs a reboot
    const bool restart = app_config_needs_reboot(*s_api_cfg);
    out["restarting"] = restart;
    send_json(200, out);
    if (restart) s_restart_pending = true;
}

static void handle_status() {
    if (!authorized()) return;
    RuntimeStatus st;
    runtime_get_status(st);
    const unsigned long now = millis();

    JsonDocument doc(&s_api_alloc);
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
    doc["night_active"]        = st.night_active;
    doc["brightness_live"]     = st.brightness_live;
    doc["dwell_remaining_sec"] = st.dwell_remaining_sec;
    doc["chart_symbol"]        = st.chart_symbol;
    doc["header_status"]       = st.header_status;
    doc["wifi_connected"]      = st.wifi_connected;
    doc["rssi"]                = WiFi.RSSI();
    doc["pc_online"]           = runtime_pc_is_online(now);
    doc["generation"]          = app_config_generation();

    JsonObject loading = doc["loading"].to<JsonObject>();
    loading["watchlist"] = st.loading_watchlist;
    loading["movers"]    = st.loading_movers;

    JsonArray skipped = doc["skipped_screens"].to<JsonArray>();
    for (int i = 0; i < SCR_COUNT; i++) {
        if ((st.skipped_mask & (1U << i)) != 0) skipped.add(APP_SCREEN_NAMES[i]);
    }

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

    JsonDocument in(&s_api_alloc);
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
        } else if (strcmp(act, "night_preview") == 0) {
            cmd.action = CTRL_NIGHT_PREVIEW;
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
            const char* lbl = in["label"] | "";
            if (lbl[0]) strncpy(ovl.label, lbl, sizeof(ovl.label) - 1);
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

    JsonDocument out(&s_api_alloc);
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
    JsonDocument doc(&s_api_alloc);
    doc["restarting"] = true;
    send_json(200, doc);
    s_restart_pending = true;
}

// ---- Consumer Wi-Fi provisioning & scan ----

static void handle_portal_root() {
    if (wifi_prov_is_ap_active()) {
        s_server.send_P(200, "text/html; charset=utf-8", wifi_prov_portal_html());
    } else {
        handle_info();
    }
}

static void handle_wifi_scan() {
    if (!authorized()) return;
    WifiNetInfo nets[WIFI_SCAN_MAX];
    const int n = wifi_prov_scan(nets, WIFI_SCAN_MAX);
    JsonDocument doc(&s_api_alloc);
    JsonArray arr = doc["networks"].to<JsonArray>();
    for (int i = 0; i < n; i++) {
        JsonObject o = arr.add<JsonObject>();
        o["ssid"] = nets[i].ssid;
        o["rssi"] = nets[i].rssi;
        o["open"] = nets[i].open;
    }
    send_json(200, doc);
}

static void handle_wifi_connect() {
    if (!authorized()) return;
    if (!s_server.hasArg("plain")) { send_error(400, "missing JSON body"); return; }
    JsonDocument in(&s_api_alloc);
    if (deserializeJson(in, s_server.arg("plain"))) { send_error(400, "invalid JSON"); return; }
    const char* ssid = in["ssid"] | "";
    const char* pass = in["password"] | "";
    if (!ssid[0] || strlen(ssid) >= NET_SSID_MAX) { send_error(400, "invalid ssid"); return; }
    if (strlen(pass) >= NET_PASS_MAX) { send_error(400, "password too long"); return; }

    if (!net_config_set_wifi(ssid, pass, true)) {
        send_error(500, "failed to save wifi credentials");
        return;
    }
    JsonDocument out(&s_api_alloc);
    out["ok"]         = true;
    out["ssid"]       = ssid;
    out["restarting"] = true;
    send_json(200, out);
    s_restart_pending = true;
}

// ---- Consumer 6-digit PIN Pairing ----

static void handle_pair_start() {
    // Allow unauthenticated start only when not yet paired; paired boards require current key to add another client
    if (net_config_is_paired() && !authorized()) return;

    const uint32_t code = esp_random() % 1000000UL;
    snprintf(s_pair_pin, sizeof(s_pair_pin), "%06lu", (unsigned long)code);
    s_pair_expires_ms = millis() + 120000UL;
    s_pair_attempts   = 0;

    if (example_lvgl_lock(500)) {
        ui_overlay_show_pairing(s_pair_pin, 120);
        example_lvgl_unlock();
    }

    JsonDocument out(&s_api_alloc);
    out["ok"]         = true;
    out["expires_in"] = 120;
    send_json(200, out);
}

static void handle_pair_confirm() {
    if (!s_server.hasArg("plain")) { send_error(400, "missing JSON body"); return; }
    if (!s_pair_pin[0] || (long)(millis() - s_pair_expires_ms) >= 0) {
        s_pair_pin[0] = '\0';
        send_error(410, "pairing session expired");
        return;
    }
    if (s_pair_attempts >= 5) {
        s_pair_pin[0] = '\0';
        if (example_lvgl_lock(300)) { ui_overlay_clear(); example_lvgl_unlock(); }
        send_error(429, "too many invalid PIN attempts");
        return;
    }

    JsonDocument in(&s_api_alloc);
    if (deserializeJson(in, s_server.arg("plain"))) { send_error(400, "invalid JSON"); return; }
    const char* pin = in["pin"] | "";
    if (strlen(pin) != 6 || strcmp(pin, s_pair_pin) != 0) {
        s_pair_attempts++;
        send_error(403, "invalid PIN");
        return;
    }

    char token[NET_TOKEN_MAX];
    net_config_generate_token(token, sizeof(token));
    if (!net_config_set_pairing(true, token, true)) {
        send_error(500, "failed to store pairing token");
        return;
    }
    s_pair_pin[0] = '\0';
    if (example_lvgl_lock(500)) {
        ui_overlay_clear();
        example_lvgl_unlock();
    }

    JsonDocument out(&s_api_alloc);
    out["ok"]     = true;
    out["paired"] = true;
    out["token"]  = token;
    send_json(200, out);
}

static void handle_pair_reset() {
    if (!authorized()) return;
    s_pair_pin[0] = '\0';
    net_config_set_pairing(false, "", true);
    if (example_lvgl_lock(300)) { ui_overlay_clear(); example_lvgl_unlock(); }
    JsonDocument out(&s_api_alloc);
    out["ok"]     = true;
    out["paired"] = false;
    send_json(200, out);
}

// ---- Consumer 1-Click OTA ----

static void ota_status_to_json(const OtaStatus& st, JsonDocument& doc) {
    doc["state"]           = ota_state_name(st.state);
    doc["progress"]        = st.progress;
    doc["ota_capable"]     = st.ota_capable;
    doc["available"]       = st.available;
    doc["current_version"] = st.current_ver;
    doc["latest_version"]  = st.latest_ver[0] ? st.latest_ver : st.current_ver;
    doc["notes"]           = st.notes;
    doc["error"]           = st.error;
}

static void handle_ota_status() {
    if (!authorized()) return;
    OtaStatus st;
    ota_manager_get_status(st);
    JsonDocument doc(&s_api_alloc);
    ota_status_to_json(st, doc);
    send_json(200, doc);
}

static void handle_ota_check() {
    if (!authorized()) return;
    char url[NET_OTA_URL_MAX] = "";
    if (s_server.hasArg("plain") && s_server.arg("plain").length() > 0) {
        JsonDocument in(&s_api_alloc);
        if (!deserializeJson(in, s_server.arg("plain"))) {
            const char* u = in["url"] | "";
            if (u[0]) {
                strncpy(url, u, sizeof(url) - 1);
                if (in["save"] | false) net_config_set_ota_url(url, true);
            }
        }
    }
    OtaStatus st;
    ota_manager_check(url[0] ? url : NULL, st);
    JsonDocument doc(&s_api_alloc);
    ota_status_to_json(st, doc);
    send_json(200, doc);
}

static void handle_ota_start() {
    if (!authorized()) return;
    char url[192] = "";
    char sha[65]  = "";
    if (s_server.hasArg("plain") && s_server.arg("plain").length() > 0) {
        JsonDocument in(&s_api_alloc);
        if (!deserializeJson(in, s_server.arg("plain"))) {
            const char* u = in["url"] | "";
            const char* s = in["sha256"] | "";
            if (u[0]) strncpy(url, u, sizeof(url) - 1);
            if (s[0]) strncpy(sha, s, sizeof(sha) - 1);
        }
    }
    char err[96] = "";
    if (!ota_manager_start(url[0] ? url : NULL, sha[0] ? sha : NULL, err, sizeof(err))) {
        send_error(400, err[0] ? err : "cannot start OTA");
        return;
    }
    JsonDocument doc(&s_api_alloc);
    doc["ok"]    = true;
    doc["state"] = "downloading";
    send_json(200, doc);
}

static float opt_float(JsonVariant v) {
    if (v.isNull()) return NAN;
    if (v.is<float>() || v.is<double>() || v.is<int>() || v.is<long>()) {
        const float f = v.as<float>();
        return isfinite(f) ? f : NAN;
    }
    return NAN;
}

static void put_opt_float(JsonObject obj, const char* key, float v) {
    if (isfinite(v)) obj[key] = v;
    else             obj[key] = nullptr;
}

static void handle_post_pc() {
    if (!authorized()) return;
    if (!s_server.hasArg("plain")) { send_error(400, "missing JSON body"); return; }

    JsonDocument in(&s_api_alloc);
    if (deserializeJson(in, s_server.arg("plain"))) { send_error(400, "invalid JSON"); return; }
    if (!in.is<JsonObject>()) { send_error(400, "body must be a JSON object"); return; }

    PcTelemetrySample s;
    memset(&s, 0, sizeof(s));
    const char* pn = in["pc_name"] | (in["name"] | "");
    const char* cn = in["cpu_name"] | "";
    const char* gn = in["gpu_name"] | "";
    strncpy(s.pc_name,  pn, sizeof(s.pc_name) - 1);
    strncpy(s.cpu_name, cn, sizeof(s.cpu_name) - 1);
    strncpy(s.gpu_name, gn, sizeof(s.gpu_name) - 1);

    s.cpu_load      = opt_float(in["cpu_load"]);
    s.cpu_temp      = opt_float(in["cpu_temp"]);
    s.cpu_ghz       = opt_float(in["cpu_ghz"]);
    s.gpu_load      = opt_float(in["gpu_load"]);
    s.gpu_temp      = opt_float(in["gpu_temp"]);
    s.vram_used_gb  = opt_float(in["vram_used_gb"]);
    s.vram_total_gb = opt_float(in["vram_total_gb"]);
    s.ram_used_gb   = opt_float(in["ram_used_gb"]);
    s.ram_total_gb  = opt_float(in["ram_total_gb"]);
    s.ram_pct       = opt_float(in["ram_pct"]);
    s.net_down_mbs  = opt_float(in["net_down_mbs"]);
    s.net_up_mbs    = opt_float(in["net_up_mbs"]);
    s.ping_ms       = opt_float(in["ping_ms"]);

    const uint32_t seq = runtime_set_pc_telemetry(s, millis());
    JsonDocument doc(&s_api_alloc);
    doc["ok"]  = true;
    doc["seq"] = seq;
    send_json(200, doc);
}

static void handle_get_pc() {
    if (!authorized()) return;
    PcTelemetryState* st = (PcTelemetryState*)heap_caps_malloc(sizeof(PcTelemetryState),
                                                               MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!st) { send_error(503, "out of memory"); return; }
    runtime_get_pc_telemetry(*st);
    const unsigned long now = millis();
    const bool online = st->has_data && ((now - st->last_rx_ms) < PC_OFFLINE_MS);

    JsonDocument doc(&s_api_alloc);
    doc["online"]   = online;
    doc["has_data"] = st->has_data;
    doc["age_ms"]   = st->has_data ? (uint32_t)(now - st->last_rx_ms) : 0U;
    doc["seq"]      = st->seq;
    doc["pc_name"]  = st->cur.pc_name;
    doc["cpu_name"] = st->cur.cpu_name;
    doc["gpu_name"] = st->cur.gpu_name;

    JsonObject root = doc.as<JsonObject>();
    put_opt_float(root, "cpu_load",      st->cur.cpu_load);
    put_opt_float(root, "cpu_temp",      st->cur.cpu_temp);
    put_opt_float(root, "cpu_ghz",       st->cur.cpu_ghz);
    put_opt_float(root, "gpu_load",      st->cur.gpu_load);
    put_opt_float(root, "gpu_temp",      st->cur.gpu_temp);
    put_opt_float(root, "vram_used_gb",  st->cur.vram_used_gb);
    put_opt_float(root, "vram_total_gb", st->cur.vram_total_gb);
    put_opt_float(root, "ram_used_gb",   st->cur.ram_used_gb);
    put_opt_float(root, "ram_total_gb",  st->cur.ram_total_gb);
    put_opt_float(root, "ram_pct",       st->cur.ram_pct);
    put_opt_float(root, "net_down_mbs",  st->cur.net_down_mbs);
    put_opt_float(root, "net_up_mbs",    st->cur.net_up_mbs);
    put_opt_float(root, "ping_ms",       st->cur.ping_ms);

    JsonArray ch = doc["cpu_hist"].to<JsonArray>();
    for (int i = 0; i < st->cpu_hist_n && i < PC_HIST_LEN; i++) {
        if (isfinite(st->cpu_hist[i])) ch.add(st->cpu_hist[i]); else ch.add(nullptr);
    }
    JsonArray gh = doc["gpu_hist"].to<JsonArray>();
    for (int i = 0; i < st->gpu_hist_n && i < PC_HIST_LEN; i++) {
        if (isfinite(st->gpu_hist[i])) gh.add(st->gpu_hist[i]); else gh.add(nullptr);
    }
    JsonArray dh = doc["net_dn_hist"].to<JsonArray>();
    for (int i = 0; i < st->net_hist_n && i < PC_NET_BARS; i++) {
        if (isfinite(st->net_dn_hist[i])) dh.add(st->net_dn_hist[i]); else dh.add(nullptr);
    }
    JsonArray uh = doc["net_up_hist"].to<JsonArray>();
    for (int i = 0; i < st->net_hist_n && i < PC_NET_BARS; i++) {
        if (isfinite(st->net_up_hist[i])) uh.add(st->net_up_hist[i]); else uh.add(nullptr);
    }

    free(st);
    send_json(200, doc);
}

static void handle_factory_reset() {
    if (!authorized()) return;
    net_config_factory_reset(true);
    JsonDocument doc(&s_api_alloc);
    doc["ok"]         = true;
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
    if (wifi_prov_is_ap_active()) {
        // Redirect captive-portal probes (Android/iOS/Windows) straight to setup page
        s_server.sendHeader("Location", "http://192.168.4.1/", true);
        s_server.send(302, "text/plain", "");
        return;
    }
    send_error(404, "not found");
}

// ---------------------------------------------------------------- task

static void start_mdns_services() {
    char mac4[8];
    net_config_mac4(mac4, sizeof(mac4));
    AppSettings cur;
    app_config_get(cur);

    if (MDNS.begin(API_MDNS_NAME)) {
        MDNS.addService("http", "tcp", API_PORT);
        MDNS.addService("finboard", "tcp", API_PORT);
        MDNS.addServiceTxt("finboard", "tcp", "id", (const char*)mac4);
        MDNS.addServiceTxt("finboard", "tcp", "ver", (const char*)FIRMWARE_VER);
        MDNS.addServiceTxt("finboard", "tcp", "paired", net_config_is_paired() ? "1" : "0");
        MDNS.addServiceTxt("finboard", "tcp", "name", cur.device_name[0] ? (const char*)cur.device_name : "Finboard");
        if (DBG) Serial.printf("[API] mDNS: http://%s.local  (_finboard._tcp id=%s)\n", API_MDNS_NAME, mac4);
    } else if (DBG) {
        Serial.println("[API] mDNS start failed");
    }
}

static void task_api(void* p) {
    (void)p;
    // Wait until either STA Wi-Fi connects or SoftAP provisioning starts
    while (WiFi.status() != WL_CONNECTED && !wifi_prov_is_ap_active()) {
        vTaskDelay(pdMS_TO_TICKS(300));
    }

    bool mdns_started = false;
    if (WiFi.status() == WL_CONNECTED) {
        start_mdns_services();
        mdns_started = true;
    }

    static const char* headers[] = {"X-Api-Key"};
    s_server.collectHeaders(headers, 1);
    s_server.on("/",                      HTTP_GET,  handle_portal_root);
    s_server.on("/api/v1/info",           HTTP_GET,  handle_info);
    s_server.on("/api/v1/config",         HTTP_GET,  handle_get_config);
    s_server.on("/api/v1/config",         HTTP_POST, handle_post_config);
    s_server.on("/api/v1/status",         HTTP_GET,  handle_status);
    s_server.on("/api/v1/control",        HTTP_POST, handle_control);
    s_server.on("/api/v1/restart",        HTTP_POST, handle_restart);
    s_server.on("/api/v1/wifi/scan",      HTTP_GET,  handle_wifi_scan);
    s_server.on("/api/v1/wifi/connect",   HTTP_POST, handle_wifi_connect);
    s_server.on("/api/v1/pair/start",     HTTP_POST, handle_pair_start);
    s_server.on("/api/v1/pair/confirm",   HTTP_POST, handle_pair_confirm);
    s_server.on("/api/v1/pair/reset",     HTTP_POST, handle_pair_reset);
    s_server.on("/api/v1/ota/status",     HTTP_GET,  handle_ota_status);
    s_server.on("/api/v1/ota/check",      HTTP_POST, handle_ota_check);
    s_server.on("/api/v1/ota/start",      HTTP_POST, handle_ota_start);
    s_server.on("/api/v1/pc",             HTTP_POST, handle_post_pc);
    s_server.on("/api/v1/pc",             HTTP_GET,  handle_get_pc);
    s_server.on("/api/v1/factory_reset",  HTTP_POST, handle_factory_reset);
    s_server.onNotFound(handle_not_found);
    s_server.begin();
    if (DBG) {
        Serial.printf("[API] HTTP listening on %s\n",
                      wifi_prov_is_ap_active() ? WiFi.softAPIP().toString().c_str()
                                               : WiFi.localIP().toString().c_str());
    }

    for (;;) {
        if (!mdns_started && WiFi.status() == WL_CONNECTED) {
            start_mdns_services();
            mdns_started = true;
        }
        wifi_prov_tick();
        s_server.handleClient();
        if (s_restart_pending) {
            vTaskDelay(pdMS_TO_TICKS(600));   // let the response leave
            ESP.restart();
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void api_server_init() {
    // Priority 3 (above task_data prio 2) so short HTTP replies never stall behind TLS handshakes
    xTaskCreatePinnedToCore(task_api, "api", 8192, NULL, 3, NULL, 0);
}
