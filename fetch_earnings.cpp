#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <time.h>
#include <cmath>
#include <cstring>
#include <strings.h>
#include <cstdio>
#include <cctype>
#include "esp_heap_caps.h"
#include "fetch_earnings.h"
#include "secrets.h"

static EarningsEvent*    s_cache = NULL;        // MAX_EARN_EVENTS in PSRAM
static int               s_cache_count = 0;
static bool              s_cache_ok    = false;
static SemaphoreHandle_t s_mux         = NULL;

// Scratch for collecting/sorting across all tracked symbols (allocated in PSRAM)
static EarningsEvent* s_tmp = NULL;
static const int EARN_TMP_CAP = MAX_EARN_EVENTS * 2;

static bool ensure_earn_buffers() {
    if (!s_cache) s_cache = (EarningsEvent*)heap_caps_calloc(MAX_EARN_EVENTS, sizeof(EarningsEvent), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_tmp)   s_tmp   = (EarningsEvent*)heap_caps_calloc(EARN_TMP_CAP, sizeof(EarningsEvent), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return s_cache && s_tmp;
}

void fetch_earnings_init() {
    if (!s_mux) s_mux = xSemaphoreCreateMutex();
    if (ensure_earn_buffers()) memset(s_cache, 0, sizeof(EarningsEvent) * MAX_EARN_EVENTS);
    s_cache_count = 0;
    s_cache_ok    = false;
}

bool get_cached_earnings(EarningsEvent* out, int max_items, int* out_count) {
    if (!out || !out_count || !s_mux || !s_cache || max_items < 0) return false;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    const int n = (s_cache_count < max_items) ? s_cache_count : max_items;
    if (n > 0) memcpy(out, s_cache, n * sizeof(EarningsEvent));
    *out_count = n;
    const bool ok = s_cache_ok;
    xSemaphoreGive(s_mux);
    return ok;
}

// Days since 1970-01-01 for a civil date (Howard Hinnant's exact formula)
static long days_from_civil(int y, int m, int d) {
    y -= m <= 2;
    const long era = (y >= 0 ? y : y - 399) / 400;
    const long yoe = y - era * 400;
    const long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097L + doe - 719468L;
}

// Inverse of days_from_civil: converts epoch days back to civil YYYY-MM-DD (DST-safe)
static void civil_from_days(long z, int& y, int& m, int& d) {
    z += 719468L;
    const long era = (z >= 0 ? z : z - 146096L) / 146097L;
    const long doe = z - era * 146097L;
    const long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y = (int)(yoe + era * 400);
    const long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const long mp  = (5 * doy + 2) / 153;
    d = (int)(doy - (153 * mp + 2) / 5 + 1);
    m = (int)(mp + (mp < 10 ? 3 : -9));
    y += (m <= 2);
}

static void copy_str(char* dst, size_t sz, const char* src) {
    strncpy(dst, src ? src : "", sz - 1);
    dst[sz - 1] = '\0';
}

static void add_unique_symbol(char syms[][WL_SYMBOL_LEN], int& count, int max_count, const char* raw) {
    if (!raw || count >= max_count) return;
    while (*raw && isspace((unsigned char)*raw)) raw++;
    char buf[WL_SYMBOL_LEN];
    size_t n = 0;
    while (*raw && n < sizeof(buf) - 1) {
        if (isspace((unsigned char)*raw)) break;
        buf[n++] = (char)toupper((unsigned char)*raw++);
    }
    buf[n] = '\0';
    if (n == 0) return;

    for (int i = 0; i < count; i++) {
        if (strcasecmp(syms[i], buf) == 0) return;
    }
    memcpy(syms[count++], buf, n + 1);
}

// Sleeps ms in short steps so an abort callback (e.g. config change) cancels promptly
static bool sleep_with_abort(unsigned long ms, bool (*abort_cb)()) {
    const unsigned long start = millis();
    while (millis() - start < ms) {
        if (abort_cb && abort_cb()) return true;
        const unsigned long rem = ms - (millis() - start);
        vTaskDelay(pdMS_TO_TICKS(rem < 50 ? rem : 50));
    }
    return abort_cb && abort_cb();
}

FetchResult fetch_earnings_calendar(const AppSettings& cfg, bool (*abort_cb)()) {
    if (WiFi.status() != WL_CONNECTED) return FETCH_NO_WIFI;

    const time_t now = time(NULL);
    if (now < 1700000000) return FETCH_API_ERR;

    if (!s_mux) s_mux = xSemaphoreCreateMutex();
    if (!ensure_earn_buffers()) return FETCH_NET_ERR;

    // 1. Collect unique US stock symbols: watchlist stocks (Finnhub-backed) + custom list
    static const int MAX_SYMS = WL_MAX + EARN_CUSTOM_MAX;
    char syms[MAX_SYMS][WL_SYMBOL_LEN];
    int sym_count = 0;

    const int wl_n = (cfg.wl_count <= WL_MAX) ? cfg.wl_count : WL_MAX;
    for (int i = 0; i < wl_n; i++) {
        if (cfg.wl[i].kind == KIND_STOCK && !app_config_uses_yahoo_quote(cfg.wl[i])) {
            add_unique_symbol(syms, sym_count, MAX_SYMS, cfg.wl[i].symbol);
        }
    }

    const int cust_n = (cfg.earn_custom_count <= EARN_CUSTOM_MAX) ? cfg.earn_custom_count : EARN_CUSTOM_MAX;
    for (int j = 0; j < cust_n; j++) {
        if (cfg.earn_custom[j][0] != '\0') {
            add_unique_symbol(syms, sym_count, MAX_SYMS, cfg.earn_custom[j]);
        }
    }

    // 2. Local civil date window: [today, today + earn_days_before]
    struct tm lt;
    localtime_r(&now, &lt);
    const int fy = lt.tm_year + 1900;
    const int fm = lt.tm_mon + 1;
    const int fd = lt.tm_mday;
    const long today_day = days_from_civil(fy, fm, fd);

    int horizon = cfg.earn_days_before;
    if (horizon < 1)  horizon = 1;
    if (horizon > 30) horizon = 30;

    int ty = 0, tmo = 0, td = 0;
    civil_from_days(today_day + horizon, ty, tmo, td);

    char from_str[16], to_str[16];
    snprintf(from_str, sizeof(from_str), "%04d-%02d-%02d", fy, fm, fd);
    snprintf(to_str, sizeof(to_str), "%04d-%02d-%02d", ty, tmo, td);

    if (sym_count == 0) {
        xSemaphoreTake(s_mux, portMAX_DELAY);
        s_cache_count = 0;
        s_cache_ok    = true;
        xSemaphoreGive(s_mux);
        if (DBG) Serial.println("[Earnings] 0 tracked US symbols");
        return FETCH_OK;
    }

    JsonDocument filter;
    filter["earningsCalendar"][0]["symbol"]          = true;
    filter["earningsCalendar"][0]["date"]            = true;
    filter["earningsCalendar"][0]["hour"]            = true;
    filter["earningsCalendar"][0]["epsEstimate"]     = true;
    filter["earningsCalendar"][0]["revenueEstimate"] = true;

    static WiFiClientSecure cli;
    cli.setInsecure();

    const int tmp_cap = EARN_TMP_CAP;
    int cnt = 0;
    int ok_calls = 0;
    FetchResult last_err = FETCH_API_ERR;

    for (int i = 0; i < sym_count; i++) {
        if (abort_cb && abort_cb()) return FETCH_API_ERR;
        if (i > 0 && sleep_with_abort(FINNHUB_SPACING_MS, abort_cb)) return FETCH_API_ERR;
        if (WiFi.status() != WL_CONNECTED) return FETCH_NO_WIFI;

        char url[256];
        snprintf(url, sizeof(url), "%s?symbol=%s&from=%s&to=%s&token=%s",
                 URL_FINNHUB_EARN, syms[i], from_str, to_str, FINNHUB_API_KEY);

        HTTPClient http;
        http.setTimeout(HTTP_TIMEOUT_MS);
        http.useHTTP10(true);
        if (!http.begin(cli, url)) {
            last_err = FETCH_NET_ERR;
            continue;
        }
        http.addHeader("User-Agent", "ESP32-Dashboard/1.0");
        const int code = http.GET();
        if (code != 200) {
            if (DBG) Serial.printf("[Earnings] %s HTTP %d\n", syms[i], code);
            http.end();
            cli.stop();
            last_err = (code == -1) ? FETCH_TIMEOUT : FETCH_API_ERR;
            continue;
        }

        JsonDocument doc;
        const DeserializationError err = deserializeJson(doc, http.getStream(),
                                                         DeserializationOption::Filter(filter));
        http.end();
        cli.stop();

        if (err) {
            if (DBG) Serial.printf("[Earnings] %s JSON err: %s\n", syms[i], err.c_str());
            last_err = FETCH_JSON_ERR;
            continue;
        }

        JsonArray arr = doc["earningsCalendar"].as<JsonArray>();
        if (arr.isNull()) {
            last_err = FETCH_JSON_ERR;
            continue;
        }

        ok_calls++;
        for (JsonVariant v : arr) {
            const char* dt = v["date"] | "";
            int ey = 0, em = 0, ed = 0;
            if (sscanf(dt, "%d-%d-%d", &ey, &em, &ed) != 3) continue;
            if (ey < 2000 || ey > 2099 || em < 1 || em > 12 || ed < 1 || ed > 31) continue;

            const long diff = days_from_civil(ey, em, ed) - today_day;
            if (diff < 0 || diff > horizon) continue;

            const char* esym = v["symbol"] | "";
            if (!esym[0]) esym = syms[i];

            char norm_date[16];
            snprintf(norm_date, sizeof(norm_date), "%04d-%02d-%02d", ey, em, ed);

            // Guard against duplicate (symbol, date) entries
            bool dup = false;
            for (int k = 0; k < cnt; k++) {
                if (strcasecmp(s_tmp[k].symbol, esym) == 0 && strcmp(s_tmp[k].date, norm_date) == 0) {
                    dup = true;
                    break;
                }
            }
            if (dup || cnt >= tmp_cap) continue;

            EarningsEvent& e = s_tmp[cnt++];
            memset(&e, 0, sizeof(e));
            copy_str(e.symbol, sizeof(e.symbol), esym);
            copy_str(e.date, sizeof(e.date), norm_date);
            copy_str(e.hour, sizeof(e.hour), v["hour"] | "");
            e.eps_est   = v["epsEstimate"].isNull()     ? NAN  : v["epsEstimate"].as<float>();
            e.rev_est   = v["revenueEstimate"].isNull() ? 0.0f : v["revenueEstimate"].as<float>();
            e.days_away = (int16_t)diff;
        }
    }

    if (ok_calls == 0) return last_err;

    // Sort ascending by days_away, then symbol
    for (int i = 1; i < cnt; i++) {
        EarningsEvent key = s_tmp[i];
        int j = i - 1;
        while (j >= 0 && (s_tmp[j].days_away > key.days_away ||
               (s_tmp[j].days_away == key.days_away && strcasecmp(s_tmp[j].symbol, key.symbol) > 0))) {
            s_tmp[j + 1] = s_tmp[j];
            j--;
        }
        s_tmp[j + 1] = key;
    }

    const int keep = (cnt < MAX_EARN_EVENTS) ? cnt : MAX_EARN_EVENTS;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    if (keep > 0) memcpy(s_cache, s_tmp, keep * sizeof(EarningsEvent));
    s_cache_count = keep;
    s_cache_ok    = true;
    xSemaphoreGive(s_mux);

    if (DBG) Serial.printf("[Earnings] %d events across %d/%d symbols (%s..%s)\n",
                           keep, ok_calls, sym_count, from_str, to_str);
    return FETCH_OK;
}
