#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <time.h>
#include <cmath>
#include <cstring>
#include "esp_heap_caps.h"
#include "fetch_candles.h"
#include "app_config.h"

// Route ArduinoJson 7 allocations into PSRAM (~6 MB free) so large Yahoo/Binance candle
// responses never contend with internal SRAM (~39 KB free during mbedTLS handshakes).
struct PsramAllocator : ArduinoJson::Allocator {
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
static PsramAllocator s_psram_alloc;

static const size_t HTTP_BODY_CAP = 524288;  // 512 KB PSRAM scratch buffer (covers 5d 1m CME futures)
static char*        s_http_buf    = NULL;
static unsigned long s_last_yahoo_ms = 0;

static CandleSeries*     s_cache = NULL;            // WL_MAX entries in PSRAM (~12.5 KB)
static unsigned long     s_due[WL_MAX];             // millis() when the series is due again
static SemaphoreHandle_t s_mux = NULL;

// Watchlist + interval the cache is built for (written by the data task in fetch_candles_configure)
static WlEntry s_wl[WL_MAX];
static int     s_wl_count = 0;
static char    s_interval[4] = "5m";

// Scratch for parsing (only the data task fetches, so static is safe)
#define CANDLE_TMP_MAX 120
static Candle*   s_tmp   = NULL;
static uint32_t* s_tmp_t = NULL;

static bool ensure_candle_buffers() {
    if (!s_cache) s_cache = (CandleSeries*)heap_caps_calloc(WL_MAX, sizeof(CandleSeries), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_tmp)   s_tmp   = (Candle*)heap_caps_calloc(CANDLE_TMP_MAX, sizeof(Candle), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_tmp_t) s_tmp_t = (uint32_t*)heap_caps_calloc(CANDLE_TMP_MAX, sizeof(uint32_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return s_cache && s_tmp && s_tmp_t;
}

void fetch_candles_init() {
    if (!s_mux) s_mux = xSemaphoreCreateMutex();
    if (!s_http_buf) s_http_buf = (char*)heap_caps_malloc(HTTP_BODY_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (ensure_candle_buffers()) memset(s_cache, 0, sizeof(CandleSeries) * WL_MAX);
}

void fetch_candles_configure(const AppSettings& cfg) {
    if (!s_mux || !ensure_candle_buffers()) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);

    const size_t cache_bytes = sizeof(CandleSeries) * WL_MAX;
    const unsigned long now = millis();
    const bool same_interval = (s_wl_count > 0 && strcmp(s_interval, cfg.interval) == 0);
    CandleSeries* prev_cache = same_interval ? (CandleSeries*)ps_malloc(cache_bytes) : NULL;

    if (prev_cache) {
        WlEntry       prev_wl[WL_MAX];
        unsigned long prev_due[WL_MAX];
        const int     prev_cnt = s_wl_count;
        memcpy(prev_cache, s_cache, cache_bytes);
        memcpy(prev_wl, s_wl, sizeof(s_wl));
        memcpy(prev_due, s_due, sizeof(s_due));

        memset(s_cache, 0, cache_bytes);
        s_wl_count = cfg.wl_count;
        memcpy(s_wl, cfg.wl, sizeof(s_wl));

        for (int i = 0; i < WL_MAX; i++) {
            s_due[i] = now;
            if (i >= cfg.wl_count) continue;
            int old_i = -1;
            for (int j = 0; j < prev_cnt; j++) {
                if (prev_wl[j].kind == cfg.wl[i].kind &&
                    strcmp(prev_wl[j].symbol, cfg.wl[i].symbol) == 0) {
                    old_i = j;
                    break;
                }
            }
            if (old_i >= 0 && prev_cache[old_i].valid) {
                s_cache[i] = prev_cache[old_i];
                s_due[i]   = prev_due[old_i];
            } else {
                strncpy(s_cache[i].symbol, s_wl[i].symbol, sizeof(s_cache[i].symbol) - 1);
                s_due[i] = now;
            }
        }
        free(prev_cache);
    } else {
        memset(s_cache, 0, cache_bytes);
        s_wl_count = cfg.wl_count;
        memcpy(s_wl, cfg.wl, sizeof(s_wl));
        strncpy(s_interval, cfg.interval, sizeof(s_interval) - 1);
        s_interval[sizeof(s_interval) - 1] = '\0';
        for (int i = 0; i < WL_MAX; i++) {
            strncpy(s_cache[i].symbol, s_wl[i].symbol, sizeof(s_cache[i].symbol) - 1);
            s_due[i] = now;   // everything due right away
        }
    }

    xSemaphoreGive(s_mux);
}

void fetch_candles_mark_all_due() {
    const unsigned long now = millis();
    for (int i = 0; i < WL_MAX; i++) s_due[i] = now;
}

bool get_cached_candles(int idx, CandleSeries& out) {
    if (idx < 0 || idx >= WL_MAX || !s_mux || !s_cache) return false;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    out = s_cache[idx];
    xSemaphoreGive(s_mux);
    return out.valid;
}

bool fetch_candles_is_valid(int idx) {
    if (idx < 0 || idx >= WL_MAX || !s_mux || !s_cache) return false;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    const bool ok = s_cache[idx].valid;
    xSemaphoreGive(s_mux);
    return ok;
}

int candles_next_due(unsigned long now) {
    int best = -1;
    long best_late = -1;
    for (int i = 0; i < s_wl_count; i++) {
        long late = (long)(now - s_due[i]);
        if (late >= 0 && late > best_late) { best_late = late; best = i; }
    }
    return best;
}

// Copies the last CANDLE_MAX parsed candles (s_tmp) into the cache.
static void commit_series(int idx, int n) {
    CandleSeries cs;
    memset(&cs, 0, sizeof(cs));
    strncpy(cs.symbol, s_wl[idx].symbol, sizeof(cs.symbol) - 1);
    strncpy(cs.interval, s_interval, sizeof(cs.interval) - 1);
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
    if (yahoo && s_last_yahoo_ms != 0) {
        unsigned long el = millis() - s_last_yahoo_ms;
        if (el < 250) vTaskDelay(pdMS_TO_TICKS(250 - el));
    }
    cli.setInsecure();
    http.setTimeout(HTTP_TIMEOUT_MS);
    http.useHTTP10(true);   // raw socket without chunked transfer encoding
    if (!http.begin(cli, url)) return false;
    if (yahoo) http.addHeader("User-Agent", "ESP32-Dashboard/1.0");
    int code = http.GET();
    if (yahoo) s_last_yahoo_ms = millis();
    if (code != 200) {
        if (DBG) Serial.printf("[Candles] HTTP %d for %s\n", code, url);
        http.end();
        cli.stop();
        return false;
    }
    return true;
}

// Reads the full HTTP body into PSRAM so mbedTLS (~41 KB internal SRAM) can be closed before JSON parsing.
static size_t read_body_to_psram(HTTPClient& http, WiFiClientSecure& cli) {
    if (!s_http_buf) return 0;
    WiFiClient* st = http.getStreamPtr();
    if (!st) return 0;

    const int content_len = http.getSize();   // -1 when unknown (HTTP/1.0 without Content-Length)
    size_t total = 0;
    unsigned long last_rx = millis();

    while (total + 1 < HTTP_BODY_CAP) {
        if (content_len > 0 && (int)total >= content_len) break;
        int avail = st->available();
        if (avail > 0) {
            size_t want = (size_t)avail;
            if (want > HTTP_BODY_CAP - 1 - total) want = HTTP_BODY_CAP - 1 - total;
            if (content_len > 0 && (size_t)content_len - total < want) want = (size_t)content_len - total;
            int got = st->readBytes(s_http_buf + total, want);
            if (got > 0) {
                total += (size_t)got;
                last_rx = millis();
                continue;
            }
        }
        if (!http.connected() && !cli.connected() && st->available() <= 0) break;
        if (millis() - last_rx >= HTTP_TIMEOUT_MS) break;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    s_http_buf[total] = '\0';
    return total;
}

// Binance: [[openTime, "o", "h", "l", "c", "v", closeTime, ...], ...]
static FetchResult fetch_binance(int idx) {
    char pair[WL_SYMBOL_LEN + 5];
    snprintf(pair, sizeof(pair), "%sUSDT", s_wl[idx].symbol);
    char url[160];
    snprintf(url, sizeof(url), URL_BINANCE_KLINES, pair, s_interval, CANDLE_MAX);

    static WiFiClientSecure cli;
    HTTPClient http;
    if (!http_get(http, cli, url, false)) return FETCH_API_ERR;

    const size_t body_len = read_body_to_psram(http, cli);
    http.end();
    cli.stop();
    if (body_len < 4) return FETCH_NET_ERR;

    JsonDocument doc(&s_psram_alloc);
    DeserializationError err = deserializeJson(doc, s_http_buf, body_len);
    if (err) {
        if (DBG) Serial.printf("[Candles] %s JSON err: %s (len=%u)\n",
                               s_wl[idx].symbol, err.c_str(), (unsigned)body_len);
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

// Candidate Yahoo ranges per interval: try shortest first, fall back to wider ranges when a
// session is empty (e.g. CME futures on weekends) or just opened (< MIN_PREFERRED_CANDLES).
static const int MIN_PREFERRED_CANDLES = 20;

static int yahoo_ranges(int idx, const char* out[3]) {
    if (strcmp(s_interval, "1m") == 0) {
        out[0] = "1d"; out[1] = "2d"; out[2] = "5d";
        return 3;
    }
    if (strcmp(s_interval, "5m") == 0) {
        if (s_wl[idx].market == MKT_FUTURES) {
            out[0] = "2d"; out[1] = "5d";
            return 2;
        }
        out[0] = "1d"; out[1] = "2d"; out[2] = "5d";
        return 3;
    }
    if (strcmp(s_interval, "15m") == 0 || strcmp(s_interval, "30m") == 0) {
        out[0] = "5d"; out[1] = "1mo";
        return 2;
    }
    if (strcmp(s_interval, "1h") == 0) {
        out[0] = "1mo"; out[1] = "3mo";
        return 2;
    }
    out[0] = "6mo"; out[1] = "1y";   // 1d
    return 2;
}

// Fetches one Yahoo chart range into s_tmp (newest CANDLE_MAX valid candles, oldest-first).
static FetchResult fetch_yahoo_range(int idx, const char* enc, const char* range, int& out_n) {
    out_n = 0;

    char url[192];
    snprintf(url, sizeof(url), URL_YAHOO_CHART, enc, range, s_interval);

    static WiFiClientSecure cli;
    HTTPClient http;
    if (!http_get(http, cli, url, true)) return FETCH_API_ERR;

    const size_t body_len = read_body_to_psram(http, cli);
    http.end();
    cli.stop();
    if (body_len < 16) {
        if (DBG) Serial.printf("[Candles] %s (%s) empty body (%u B)\n", s_wl[idx].symbol, range, (unsigned)body_len);
        return FETCH_NET_ERR;
    }

    JsonDocument filter(&s_psram_alloc);
    JsonObject r = filter["chart"]["result"].add<JsonObject>();
    r["timestamp"] = true;
    JsonObject q = r["indicators"]["quote"].add<JsonObject>();
    q["open"] = true; q["high"] = true; q["low"] = true; q["close"] = true; q["volume"] = true;

    JsonDocument doc(&s_psram_alloc);
    DeserializationError err = deserializeJson(doc, s_http_buf, body_len, DeserializationOption::Filter(filter));
    if (err) {
        if (DBG) Serial.printf("[Candles] %s (%s) JSON err: %s (len=%u)\n",
                               s_wl[idx].symbol, range, err.c_str(), (unsigned)body_len);
        return FETCH_JSON_ERR;
    }

    JsonVariant res = doc["chart"]["result"][0];
    JsonArray ts = res["timestamp"];
    JsonVariant qq = res["indicators"]["quote"][0];
    JsonArray ao = qq["open"], ah = qq["high"], al = qq["low"], ac = qq["close"], av = qq["volume"];
    if (ts.isNull() || ao.isNull() || ah.isNull() || al.isNull() || ac.isNull()) return FETCH_API_ERR;

    // Scan backwards so trailing null rows (e.g. halted/after-hours gaps) never crowd out valid candles
    const int rows = ts.size();
    int n = 0;
    for (int i = rows - 1; i >= 0 && n < CANDLE_MAX; i--) {
        if (ao[i].isNull() || ah[i].isNull() || al[i].isNull() || ac[i].isNull()) continue;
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
    for (int i = 0; i < n / 2; i++) {
        Candle tc = s_tmp[i];     s_tmp[i] = s_tmp[n - 1 - i];     s_tmp[n - 1 - i] = tc;
        uint32_t tt = s_tmp_t[i]; s_tmp_t[i] = s_tmp_t[n - 1 - i]; s_tmp_t[n - 1 - i] = tt;
    }

    out_n = n;
    return (n >= 2) ? FETCH_OK : FETCH_API_ERR;
}

// Yahoo: chart.result[0].timestamp[] + indicators.quote[0].{open,high,low,close,volume}[]
static FetchResult fetch_yahoo(int idx) {
    char enc[24];
    app_config_yahoo_url_symbol(s_wl[idx].symbol, enc, sizeof(enc));

    const char* ranges[3];
    const int range_cnt = yahoo_ranges(idx, ranges);

    int best_n = 0;
    FetchResult last_err = FETCH_API_ERR;

    for (int r = 0; r < range_cnt; r++) {
        if (WiFi.status() != WL_CONNECTED) return best_n >= 2 ? FETCH_OK : FETCH_NO_WIFI;

        int n = 0;
        FetchResult fr = fetch_yahoo_range(idx, enc, ranges[r], n);
        if (fr == FETCH_OK && n >= 2) {
            if (n > best_n) {
                commit_series(idx, n);
                best_n = n;
            }
            if (best_n >= MIN_PREFERRED_CANDLES) return FETCH_OK;
        } else {
            last_err = fr;
        }
        if (r + 1 < range_cnt && DBG) {
            Serial.printf("[Candles] %s range=%s -> %d candles, fallback to %s\n",
                          s_wl[idx].symbol, ranges[r], n, ranges[r + 1]);
        }
    }

    if (best_n >= 2) return FETCH_OK;
    if (DBG && last_err == FETCH_API_ERR)
        Serial.printf("[Candles] %s: too few candles (%d)\n", s_wl[idx].symbol, best_n);
    return last_err;
}

FetchResult fetch_candles(int idx) {
    if (idx < 0 || idx >= s_wl_count || !ensure_candle_buffers()) return FETCH_API_ERR;
    if (WiFi.status() != WL_CONNECTED) return FETCH_NO_WIFI;

    FetchResult r = (s_wl[idx].kind == KIND_CRYPTO) ? fetch_binance(idx) : fetch_yahoo(idx);
    unsigned long now = millis();
    s_due[idx] = now + ((r == FETCH_OK) ? FETCH_CANDLES_MS : CANDLES_RETRY_MS);

    if (DBG) {
        if (r == FETCH_OK) {
            CandleSeries cs;
            get_cached_candles(idx, cs);
            Serial.printf("[Candles] %s %d candles, last=%.2f, heap=%dKB\n",
                          s_wl[idx].symbol, cs.count, cs.k[cs.count - 1].c, ESP.getFreeHeap() / 1024);
        } else {
            Serial.printf("[Candles] %s failed (%d)\n", s_wl[idx].symbol, (int)r);
        }
    }
    return r;
}
