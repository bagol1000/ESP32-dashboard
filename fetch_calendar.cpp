#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <time.h>
#include <cstring>
#include <cstdio>
#include "esp_heap_caps.h"
#include "fetch_calendar.h"

static CalendarEvent*    s_cache = NULL;   // MAX_CAL_EVENTS in PSRAM
static int               s_cache_count = 0;
static bool              s_cache_ok = false;
static SemaphoreHandle_t s_mux = NULL;

// Scratch for parsing (only the data task fetches, allocated in PSRAM)
static CalendarEvent* s_tmp = NULL;

static bool ensure_cal_buffers() {
    if (!s_cache) s_cache = (CalendarEvent*)heap_caps_calloc(MAX_CAL_EVENTS, sizeof(CalendarEvent), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_tmp)   s_tmp   = (CalendarEvent*)heap_caps_calloc(MAX_CAL_EVENTS, sizeof(CalendarEvent), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return s_cache && s_tmp;
}

void fetch_calendar_init() {
    if (!s_mux) s_mux = xSemaphoreCreateMutex();
    if (ensure_cal_buffers()) memset(s_cache, 0, sizeof(CalendarEvent) * MAX_CAL_EVENTS);
    s_cache_count = 0;
    s_cache_ok = false;
}

bool get_cached_calendar(CalendarEvent* out, int max_items, int* out_count) {
    if (!out || !out_count || !s_mux || !s_cache) return false;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    const int n = (s_cache_count < max_items) ? s_cache_count : max_items;
    memcpy(out, s_cache, n * sizeof(CalendarEvent));
    *out_count = n;
    const bool ok = s_cache_ok;
    xSemaphoreGive(s_mux);
    return ok;
}

// Days since 1970-01-01 for a civil date (timegm() is not available in newlib)
static long days_from_civil(int y, int m, int d) {
    y -= m <= 2;
    const long era = (y >= 0 ? y : y - 399) / 400;
    const long yoe = y - era * 400;
    const long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097L + doe - 719468L;
}

// "2026-11-17T08:30:00-05:00" -> unix time (UTC); 0 if malformed
static uint32_t parse_iso(const char* s) {
    int y, mo, d, h, mi, sec, oh = 0, om = 0;
    char sign = '+';
    const int n = sscanf(s, "%d-%d-%dT%d:%d:%d%c%d:%d", &y, &mo, &d, &h, &mi, &sec, &sign, &oh, &om);
    if (n < 6) return 0;
    long long t = (long long)days_from_civil(y, mo, d) * 86400LL + h * 3600L + mi * 60L + sec;
    if (n >= 9) {
        const long off = oh * 3600L + om * 60L;
        t -= (sign == '-') ? -off : off;
    }
    return t > 0 ? (uint32_t)t : 0;
}

static void copy_str(char* dst, size_t sz, const char* src) {
    strncpy(dst, src ? src : "", sz - 1);
    dst[sz - 1] = '\0';
}

FetchResult fetch_calendar_events() {
    if (WiFi.status() != WL_CONNECTED) return FETCH_NO_WIFI;
    if (!ensure_cal_buffers()) return FETCH_NET_ERR;

    static WiFiClientSecure cli;
    cli.setInsecure();

    HTTPClient http;
    http.setTimeout(HTTP_TIMEOUT_MS);
    http.useHTTP10(true);   // getStream() is the raw socket: no chunked encoding
    if (!http.begin(cli, URL_FF_CALENDAR)) return FETCH_NET_ERR;
    http.addHeader("User-Agent", "ESP32-Dashboard/1.0");
    int code = http.GET();
    if (code != 200) {
        if (DBG) Serial.printf("[Calendar] HTTP %d\n", code);
        http.end();
        cli.stop();
        return (code == -1) ? FETCH_TIMEOUT : FETCH_API_ERR;
    }

    // The feed is one big array (~120 events / 17 KB). Parse it object by object so only a
    // single event is ever held in memory.
    Stream& st = http.getStream();
    st.setTimeout(HTTP_TIMEOUT_MS);
    if (!st.find("[")) {
        http.end();
        cli.stop();
        return FETCH_JSON_ERR;
    }

    const time_t now = time(NULL);
    int cnt = 0, total = 0;
    bool parse_ok = true;
    do {
        JsonDocument ev;
        DeserializationError err = deserializeJson(ev, st);
        if (err) {
            // an empty array ("[]") ends here too; anything else is a broken response
            if (total > 0 || err != DeserializationError::InvalidInput) parse_ok = false;
            if (DBG && !parse_ok) Serial.printf("[Calendar] JSON err after %d events: %s\n", total, err.c_str());
            break;
        }
        total++;

        const char* country = ev["country"] | "";
        const char* impact  = ev["impact"] | "";
        if (strcmp(country, "USD") != 0) continue;
        const bool high = strcmp(impact, "High") == 0;
        if (!high && strcmp(impact, "Medium") != 0) continue;   // 2 stars or more

        const uint32_t ts = parse_iso(ev["date"] | "");
        if (ts == 0) continue;
        // drop what is long over so a busy week cannot push out the coming days
        if (now > 1700000000 && (time_t)ts < now - 2 * 86400) continue;
        if (cnt >= MAX_CAL_EVENTS) continue;

        CalendarEvent& e = s_tmp[cnt++];
        memset(&e, 0, sizeof(e));
        copy_str(e.name, sizeof(e.name), ev["title"] | "");
        copy_str(e.forecast, sizeof(e.forecast), ev["forecast"] | "");
        copy_str(e.previous, sizeof(e.previous), ev["previous"] | "");
        e.timestamp = ts;
        e.impact = high ? IMPACT_HIGH : IMPACT_MED;
    } while (st.findUntil(",", "]"));
    http.end();
    cli.stop();

    if (!parse_ok || total == 0) return FETCH_JSON_ERR;

    // the feed is sorted by time already; a tiny insertion sort guards against surprises
    for (int i = 1; i < cnt; i++) {
        CalendarEvent key = s_tmp[i];
        int j = i - 1;
        while (j >= 0 && s_tmp[j].timestamp > key.timestamp) { s_tmp[j + 1] = s_tmp[j]; j--; }
        s_tmp[j + 1] = key;
    }

    xSemaphoreTake(s_mux, portMAX_DELAY);
    memcpy(s_cache, s_tmp, cnt * sizeof(CalendarEvent));
    s_cache_count = cnt;
    s_cache_ok = true;
    xSemaphoreGive(s_mux);

    if (DBG) Serial.printf("[Calendar] %d US medium/high events this week (of %d)\n", cnt, total);
    return FETCH_OK;
}
