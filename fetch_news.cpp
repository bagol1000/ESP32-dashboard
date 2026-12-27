#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <cstring>
#include <strings.h>
#include <cstdio>
#include "esp_heap_caps.h"
#include "fetch_news.h"
#include "secrets.h"

static NewsItem*         s_cache = NULL;        // MAX_NEWS_ITEMS in PSRAM
static int               s_cache_count = 0;
static bool              s_cache_ok    = false;
static SemaphoreHandle_t s_mux         = NULL;

// Scratch for merging up to 2 categories (allocated in PSRAM)
static NewsItem* s_tmp = NULL;
static const int NEWS_TMP_CAP = MAX_NEWS_ITEMS * 2;

static const size_t NEWS_DEDUP_PREFIX = 36;

static bool ensure_news_buffers() {
    if (!s_cache) s_cache = (NewsItem*)heap_caps_calloc(MAX_NEWS_ITEMS, sizeof(NewsItem), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_tmp)   s_tmp   = (NewsItem*)heap_caps_calloc(NEWS_TMP_CAP, sizeof(NewsItem), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return s_cache && s_tmp;
}

void fetch_news_init() {
    if (!s_mux) s_mux = xSemaphoreCreateMutex();
    if (ensure_news_buffers()) memset(s_cache, 0, sizeof(NewsItem) * MAX_NEWS_ITEMS);
    s_cache_count = 0;
    s_cache_ok    = false;
}

bool get_cached_news(NewsItem* out, int max_items, int* out_count) {
    if (!out || !out_count || !s_mux || !s_cache || max_items < 0) return false;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    const int n = (s_cache_count < max_items) ? s_cache_count : max_items;
    if (n > 0) memcpy(out, s_cache, n * sizeof(NewsItem));
    *out_count = n;
    const bool ok = s_cache_ok;
    xSemaphoreGive(s_mux);
    return ok;
}

static void append_char(char* dst, size_t dst_sz, size_t& out, bool& pending_space, char ch) {
    if (ch == ' ') {
        if (out > 0) pending_space = true;
        return;
    }
    if (pending_space) {
        if (out + 1 < dst_sz) dst[out++] = ' ';
        pending_space = false;
    }
    if (out + 1 < dst_sz) dst[out++] = ch;
}

static void append_str(char* dst, size_t dst_sz, size_t& out, bool& pending_space, const char* s) {
    while (*s) append_char(dst, dst_sz, out, pending_space, *s++);
}

// Replaces smart quotes/dashes/common UTF-8 punctuation with ASCII, strips control/non-ASCII chars,
// and collapses/trims whitespace cleanly for LVGL ASCII fonts.
static void sanitize_ascii(char* dst, size_t dst_sz, const char* src) {
    if (!dst || dst_sz == 0) return;
    if (!src) { dst[0] = '\0'; return; }

    size_t out = 0;
    bool pending_space = false;
    const unsigned char* p = (const unsigned char*)src;

    while (*p && out + 1 < dst_sz) {
        const unsigned char c = *p;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v') {
            append_char(dst, dst_sz, out, pending_space, ' ');
            p++;
        } else if (c >= 0x20 && c < 0x7F) {
            append_char(dst, dst_sz, out, pending_space, (char)c);
            p++;
        } else if (c < 0x20 || c == 0x7F) {
            p++;
        } else if (c == 0xC2 && p[1] != 0) {
            const unsigned char c1 = p[1];
            if (c1 == 0xA0)                    append_char(dst, dst_sz, out, pending_space, ' ');   // NBSP
            else if (c1 == 0xAB || c1 == 0xBB) append_char(dst, dst_sz, out, pending_space, '"');   // guillemets
            else if (c1 == 0xA3)               append_str(dst, dst_sz, out, pending_space, "GBP");  // pound
            else if (c1 == 0xB7)               append_char(dst, dst_sz, out, pending_space, '-');   // middle dot
            p += 2;
        } else if (c == 0xE2 && p[1] != 0 && p[2] != 0) {
            const unsigned char c1 = p[1], c2 = p[2];
            if (c1 == 0x80) {
                if (c2 >= 0x80 && c2 <= 0x8B)      append_char(dst, dst_sz, out, pending_space, ' ');
                else if (c2 >= 0x90 && c2 <= 0x95) append_char(dst, dst_sz, out, pending_space, '-');   // dashes
                else if (c2 >= 0x98 && c2 <= 0x9B) append_char(dst, dst_sz, out, pending_space, '\'');  // single quotes
                else if (c2 >= 0x9C && c2 <= 0x9F) append_char(dst, dst_sz, out, pending_space, '"');   // double quotes
                else if (c2 == 0xA2)               append_char(dst, dst_sz, out, pending_space, '-');   // bullet
                else if (c2 == 0xA6)               append_str(dst, dst_sz, out, pending_space, "...");  // ellipsis
                else if (c2 == 0xB2)               append_char(dst, dst_sz, out, pending_space, '\'');  // prime
                else if (c2 == 0xB3)               append_char(dst, dst_sz, out, pending_space, '"');   // double prime
            } else if (c1 == 0x82 && c2 == 0xAC) {
                append_str(dst, dst_sz, out, pending_space, "EUR");
            } else if (c1 == 0x88 && c2 == 0x92) {
                append_char(dst, dst_sz, out, pending_space, '-');   // minus sign
            }
            p += 3;
        } else {
            // Skip any other multi-byte UTF-8 sequence without leaving continuation bytes behind
            int skip = 1;
            if ((c & 0xE0) == 0xC0)      skip = 2;
            else if ((c & 0xF0) == 0xE0) skip = 3;
            else if ((c & 0xF8) == 0xF0) skip = 4;
            for (int k = 0; k < skip && *p; k++) p++;
        }
    }
    dst[out] = '\0';
}

static void merge_news_item(NewsItem* buf, int& cnt, int max_cnt, const NewsItem& item) {
    for (int i = 0; i < cnt; i++) {
        if (strncasecmp(buf[i].headline, item.headline, NEWS_DEDUP_PREFIX) == 0) {
            if (item.timestamp > buf[i].timestamp) buf[i] = item;
            return;
        }
    }
    if (cnt < max_cnt) buf[cnt++] = item;
}

// Streams a single Finnhub news category array (~60 KB) object-by-object, reading only the first
// MAX_NEWS_ITEMS valid headlines before closing the socket immediately.
static FetchResult fetch_news_category(const char* cat_name, NewsItem* buf, int& cnt, int max_cnt) {
    if (WiFi.status() != WL_CONNECTED) return FETCH_NO_WIFI;

    static WiFiClientSecure cli;
    cli.setInsecure();

    char url[192];
    snprintf(url, sizeof(url), "%s?category=%s&token=%s",
             URL_FINNHUB_NEWS, cat_name, FINNHUB_API_KEY);

    HTTPClient http;
    http.setTimeout(HTTP_TIMEOUT_MS);
    http.useHTTP10(true);   // getStream() is the raw socket: no chunked encoding
    if (!http.begin(cli, url)) return FETCH_NET_ERR;
    http.addHeader("User-Agent", "ESP32-Dashboard/1.0");
    const int code = http.GET();
    if (code != 200) {
        if (DBG) Serial.printf("[News] %s HTTP %d\n", cat_name, code);
        http.end();
        cli.stop();
        return (code == -1) ? FETCH_TIMEOUT : FETCH_API_ERR;
    }

    Stream& st = http.getStream();
    st.setTimeout(HTTP_TIMEOUT_MS);
    if (!st.find("[")) {
        http.end();
        cli.stop();
        return FETCH_JSON_ERR;
    }

    JsonDocument filter;
    filter["headline"] = true;
    filter["source"]   = true;
    filter["datetime"] = true;
    filter["category"] = true;

    int got = 0, total = 0;
    bool parse_ok = true;
    do {
        JsonDocument ev;
        const DeserializationError err = deserializeJson(ev, st,
                                                         DeserializationOption::Filter(filter));
        if (err) {
            // An empty array ("[]") hits InvalidInput at total == 0; anything else is broken JSON
            if (total > 0 || err != DeserializationError::InvalidInput) parse_ok = false;
            if (DBG && !parse_ok) Serial.printf("[News] %s JSON err after %d items: %s\n",
                                                cat_name, total, err.c_str());
            break;
        }
        total++;

        NewsItem item;
        memset(&item, 0, sizeof(item));
        sanitize_ascii(item.headline, sizeof(item.headline), ev["headline"] | "");
        if (item.headline[0] == '\0') {
            if (total >= MAX_NEWS_ITEMS * 3) break;
            continue;
        }

        sanitize_ascii(item.source, sizeof(item.source), ev["source"] | "");
        const char* raw_cat = ev["category"] | "";
        sanitize_ascii(item.category, sizeof(item.category), raw_cat[0] ? raw_cat : cat_name);
        if (item.category[0] == '\0') sanitize_ascii(item.category, sizeof(item.category), cat_name);
        item.timestamp = ev["datetime"] | (uint32_t)0;

        merge_news_item(buf, cnt, max_cnt, item);
        got++;
        if (got >= MAX_NEWS_ITEMS) break;   // stop early; do not drain the rest of the ~60 KB payload
    } while (st.findUntil(",", "]"));

    http.end();
    cli.stop();

    if (!parse_ok && got == 0) return FETCH_JSON_ERR;
    return FETCH_OK;
}

FetchResult fetch_market_news(const AppSettings& cfg) {
    if (WiFi.status() != WL_CONNECTED) return FETCH_NO_WIFI;
    if (!s_mux) s_mux = xSemaphoreCreateMutex();
    if (!ensure_news_buffers()) return FETCH_NET_ERR;

    // Pick up to 2 enabled categories from the bitmask
    const char* cats[2];
    int cat_count = 0;
    const uint8_t mask = cfg.news_cats ? cfg.news_cats : NEWS_CAT_GENERAL;
    if ((mask & NEWS_CAT_GENERAL) && cat_count < 2) cats[cat_count++] = "general";
    if ((mask & NEWS_CAT_CRYPTO)  && cat_count < 2) cats[cat_count++] = "crypto";
    if ((mask & NEWS_CAT_FOREX)   && cat_count < 2) cats[cat_count++] = "forex";
    if ((mask & NEWS_CAT_MERGER)  && cat_count < 2) cats[cat_count++] = "merger";
    if (cat_count == 0) cats[cat_count++] = "general";

    const int tmp_cap = NEWS_TMP_CAP;
    int cnt = 0;
    int ok_calls = 0;
    FetchResult last_err = FETCH_API_ERR;

    for (int i = 0; i < cat_count; i++) {
        if (i > 0) vTaskDelay(pdMS_TO_TICKS(FINNHUB_SPACING_MS));
        if (WiFi.status() != WL_CONNECTED) return FETCH_NO_WIFI;

        const FetchResult fr = fetch_news_category(cats[i], s_tmp, cnt, tmp_cap);
        if (fr == FETCH_OK) ok_calls++;
        else                last_err = fr;
    }

    if (ok_calls == 0) return last_err;

    // Sort newest-first (timestamp descending)
    for (int i = 1; i < cnt; i++) {
        NewsItem key = s_tmp[i];
        int j = i - 1;
        while (j >= 0 && s_tmp[j].timestamp < key.timestamp) {
            s_tmp[j + 1] = s_tmp[j];
            j--;
        }
        s_tmp[j + 1] = key;
    }

    const int keep = (cnt < MAX_NEWS_ITEMS) ? cnt : MAX_NEWS_ITEMS;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    if (keep > 0) memcpy(s_cache, s_tmp, keep * sizeof(NewsItem));
    s_cache_count = keep;
    s_cache_ok    = true;
    xSemaphoreGive(s_mux);

    if (DBG) Serial.printf("[News] %d headlines cached (%d/%d categories)\n",
                           keep, ok_calls, cat_count);
    return FETCH_OK;
}
