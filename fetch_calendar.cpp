#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <time.h>
#include "fetch_calendar.h"
#include "secrets.h"

// timegm() is a GNU extension not available in Arduino/newlib — local implementation
static time_t utc_timegm(struct tm *t) {
    static const int mdays[] = {0,31,59,90,120,151,181,212,243,273,304,334};
    int y = t->tm_year + 1900;
    int m = t->tm_mon;
    long days = (y - 1970) * 365L + (y - 1969) / 4 - (y - 1901) / 100 + (y - 1601) / 400;
    days += mdays[m];
    if (m > 1 && (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0))) days++;
    days += t->tm_mday - 1;
    return days * 86400L + t->tm_hour * 3600L + t->tm_min * 60L + t->tm_sec;
}

static CalendarEvent s_cache[MAX_CAL_EVENTS];
static int           s_cache_count = 0;

void fetch_calendar_init() {
    memset(s_cache, 0, sizeof(s_cache));
    s_cache_count = 0;
    if (DBG) Serial.println("[Calendar] Init");
}

void get_cached_calendar(CalendarEvent* out, int max_items, int* out_count) {
    int n = (s_cache_count < max_items) ? s_cache_count : max_items;
    memcpy(out, s_cache, n * sizeof(CalendarEvent));
    *out_count = n;
}

FetchResult fetch_calendar_events(CalendarEvent* out, int max_items, int* out_count) {
    if (!out || !out_count) return FETCH_API_ERR;
    *out_count = 0;

    if (WiFi.status() != WL_CONNECTED) return FETCH_NO_WIFI;

    time_t now = time(NULL);
    if (now < 1700000000) {   // NTP not yet synced
        if (DBG) Serial.println("[Calendar] NTP not synced, skip");
        return FETCH_API_ERR;
    }

    struct tm* ti = localtime(&now);
    char d_from[16], d_to[16];
    strftime(d_from, sizeof(d_from), "%Y-%m-%d", ti);

    time_t tmrw = now + 86400;
    ti = localtime(&tmrw);
    strftime(d_to, sizeof(d_to), "%Y-%m-%d", ti);

    char url[256];
    snprintf(url, sizeof(url), "%s?from=%s&to=%s&token=%s",
             URL_FINNHUB_CAL, d_from, d_to, FINNHUB_API_KEY);

    if (DBG) Serial.printf("[Calendar] Fetching %s to %s\n", d_from, d_to);

    static WiFiClientSecure cli;
    cli.setInsecure();

    HTTPClient http;
    http.setTimeout(HTTP_TIMEOUT_MS);

    if (!http.begin(cli, url)) return FETCH_NET_ERR;
    int code = http.GET();
    if (code != 200) { http.end(); return FETCH_API_ERR; }

    String payload = http.getString();
    http.end();

    DynamicJsonDocument doc(JSON_CALENDAR_SZ);
    if (deserializeJson(doc, payload)) return FETCH_JSON_ERR;
    if (!doc.containsKey("economicCalendar")) return FETCH_JSON_ERR;

    JsonArray arr = doc["economicCalendar"].as<JsonArray>();
    int cnt = 0;

    for (JsonObject ev : arr) {
        if (cnt >= max_items) break;

        const char* country = ev["country"];
        const char* impact  = ev["impact"];
        if (!country || strcmp(country, "US") != 0) continue;
        if (!impact  || strcmp(impact, "high") != 0) continue;

        const char* name    = ev["event"];
        const char* timestr = ev["time"];
        if (!name || !timestr) continue;

        strncpy(out[cnt].name, name, 79);
        out[cnt].name[79] = '\0';

        out[cnt].time_str[0] = '\0';

        // Finnhub sends UTC; use utc_timegm (not mktime) to avoid local TZ offset
        int y, mo, d, h, mi, s;
        if (sscanf(timestr, "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &s) == 6) {
            struct tm tm_ev = {0};
            tm_ev.tm_year = y - 1900;
            tm_ev.tm_mon  = mo - 1;
            tm_ev.tm_mday = d;
            tm_ev.tm_hour = h;
            tm_ev.tm_min  = mi;
            tm_ev.tm_sec  = s;
            out[cnt].timestamp = (unsigned long)utc_timegm(&tm_ev);
            // Format HH:MM w czasie lokalnym (Warszawa wg ustawionego TZ)
            time_t t_loc = (time_t)out[cnt].timestamp;
            struct tm* lt = localtime(&t_loc);
            if (lt) {
                snprintf(out[cnt].time_str, sizeof(out[cnt].time_str),
                         "%02d:%02d", lt->tm_hour, lt->tm_min);
            } else {
                strcpy(out[cnt].time_str, "--:--");
            }
        } else {
            out[cnt].timestamp = 0;
            strcpy(out[cnt].time_str, "--:--");
        }

        if (ev.containsKey("actual") && !ev["actual"].isNull()) {
            out[cnt].actual     = ev["actual"].as<float>();
            out[cnt].has_actual = true;
        } else {
            out[cnt].actual     = 0;
            out[cnt].has_actual = false;
        }

        out[cnt].estimate = (ev.containsKey("estimate") && !ev["estimate"].isNull())
                            ? ev["estimate"].as<float>() : 0;
        out[cnt].previous = (ev.containsKey("previous") && !ev["previous"].isNull())
                            ? ev["previous"].as<float>() : 0;

        out[cnt].impact = IMPACT_HIGH;
        cnt++;
    }

    *out_count = cnt;

    if (cnt == 0) {
        strcpy(out[0].name, "No US high-impact events");
        strcpy(out[0].time_str, "--:--");
        out[0].timestamp  = 0;
        out[0].has_actual = false;
        out[0].actual     = 0;
        out[0].estimate   = 0;
        out[0].previous   = 0;
        out[0].impact     = IMPACT_HIGH;
        *out_count = 1;
    }

    memcpy(s_cache, out, (*out_count) * sizeof(CalendarEvent));
    s_cache_count = *out_count;

    if (DBG) Serial.printf("[Calendar] %d US high-impact events\n", *out_count);
    return FETCH_OK;
}
