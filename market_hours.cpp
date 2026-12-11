#include <string.h>
#include "market_hours.h"

// ---- civil calendar helpers (proleptic Gregorian, days since 1970-01-01) ----

static long days_from_civil(int y, int m, int d) {
    y -= m <= 2;
    const long era = (y >= 0 ? y : y - 399) / 400;
    const long yoe = y - era * 400;
    const long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097L + doe - 719468L;
}

static void civil_from_days(long z, int* y, int* m, int* d) {
    z += 719468L;
    const long era = (z >= 0 ? z : z - 146096L) / 146097L;
    const long doe = z - era * 146097L;
    const long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const long mp  = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yoe + era * 400 + (*m <= 2 ? 1 : 0));
}

// 0 = Sunday ... 6 = Saturday
static int weekday(long days) {
    return (int)(((days % 7) + 11) % 7);
}

static int days_in_month(int y, int m) {
    static const int dim[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m == 2 && (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0))) return 29;
    return dim[m - 1];
}

// Day of month of the n-th (1-based) given weekday of a month
static int nth_dow(int y, int m, int dow, int n) {
    const int first = weekday(days_from_civil(y, m, 1));
    return 1 + (dow - first + 7) % 7 + 7 * (n - 1);
}

static int last_dow(int y, int m, int dow) {
    const int dim = days_in_month(y, m);
    const int wd = weekday(days_from_civil(y, m, dim));
    return dim - (wd - dow + 7) % 7;
}

// Easter Sunday (anonymous Gregorian algorithm), as days since epoch
static long easter_days(int y) {
    const int a = y % 19, b = y / 100, c = y % 100;
    const int d = b / 4, e = b % 4, f = (b + 8) / 25, g = (b - f + 1) / 3;
    const int h = (19 * a + b - d - g + 15) % 30;
    const int i = c / 4, k = c % 4;
    const int l = (32 + 2 * e + 2 * i - h - k) % 7;
    const int mm = (a + 11 * h + 22 * l) / 451;
    const int month = (h + l - 7 * mm + 114) / 31;
    const int day = (h + l - 7 * mm + 114) % 31 + 1;
    return days_from_civil(y, month, day);
}

static int year_of(int64_t utc) {
    int y, m, d;
    civil_from_days((long)(utc / 86400), &y, &m, &d);
    return y;
}

// ---- daylight saving ----

// US: second Sunday of March 02:00 EST (07:00 UTC) -> first Sunday of November 02:00 EDT (06:00 UTC)
static bool us_dst(int64_t utc) {
    const int y = year_of(utc);
    const int64_t start = (int64_t)days_from_civil(y, 3, nth_dow(y, 3, 0, 2)) * 86400 + 7 * 3600;
    const int64_t end   = (int64_t)days_from_civil(y, 11, nth_dow(y, 11, 0, 1)) * 86400 + 6 * 3600;
    return utc >= start && utc < end;
}

// EU: last Sunday of March 01:00 UTC -> last Sunday of October 01:00 UTC
static bool eu_dst(int64_t utc) {
    const int y = year_of(utc);
    const int64_t start = (int64_t)days_from_civil(y, 3, last_dow(y, 3, 0)) * 86400 + 3600;
    const int64_t end   = (int64_t)days_from_civil(y, 10, last_dow(y, 10, 0)) * 86400 + 3600;
    return utc >= start && utc < end;
}

// ---- holidays (local exchange date) ----

// Fixed-date US holiday with the NYSE observation rule: Sunday -> Monday,
// Saturday -> Friday (New Year's Day on a Saturday is not observed at all).
static bool us_fixed(long today, int y, int m, int d, bool sat_to_fri) {
    const long h = days_from_civil(y, m, d);
    const int wd = weekday(h);
    if (wd == 6) return sat_to_fri && today == h - 1;
    if (wd == 0) return today == h + 1;
    return today == h;
}

static bool us_holiday(long today, int y, int m, int d) {
    if (us_fixed(today, y, 1, 1, false)) return true;                       // New Year's Day
    if (us_fixed(today, y, 6, 19, true)) return true;                       // Juneteenth
    if (us_fixed(today, y, 7, 4, true)) return true;                        // Independence Day
    if (us_fixed(today, y, 12, 25, true)) return true;                      // Christmas
    if (m == 1 && d == nth_dow(y, 1, 1, 3)) return true;                    // Martin Luther King Jr.
    if (m == 2 && d == nth_dow(y, 2, 1, 3)) return true;                    // Presidents' Day
    if (m == 5 && d == last_dow(y, 5, 1)) return true;                      // Memorial Day
    if (m == 9 && d == nth_dow(y, 9, 1, 1)) return true;                    // Labor Day
    if (m == 11 && d == nth_dow(y, 11, 4, 4)) return true;                  // Thanksgiving
    if (today == easter_days(y) - 2) return true;                           // Good Friday
    return false;
}

static bool pl_holiday(long today, int y, int m, int d) {
    static const uint8_t fixed[][2] = {
        {1, 1}, {1, 6}, {5, 1}, {5, 3}, {8, 15}, {11, 1}, {11, 11}, {12, 24}, {12, 25}, {12, 26}, {12, 31}
    };
    for (unsigned i = 0; i < sizeof(fixed) / sizeof(fixed[0]); i++)
        if (m == fixed[i][0] && d == fixed[i][1]) return true;
    const long e = easter_days(y);
    return today == e - 2 || today == e + 1 || today == e + 60;   // Good Friday, Easter Monday, Corpus Christi
}

// ---- public API ----

Market market_of_symbol(const char* symbol, bool is_crypto) {
    if (is_crypto) return MKT_CRYPTO;
    if (symbol) {
        const size_t n = strlen(symbol);
        if (n > 3 && strcmp(symbol + n - 3, ".WA") == 0) return MKT_PL;
    }
    return MKT_US;
}

MarketSession market_session(Market m, time_t utc_t) {
    if (m == MKT_CRYPTO) return SES_OPEN;
    const int64_t utc = (int64_t)utc_t;
    if (utc < 1700000000LL) return SES_CLOSED;   // clock not synced yet

    int off_h;
    if (m == MKT_US) off_h = us_dst(utc) ? -4 : -5;
    else             off_h = eu_dst(utc) ? 2 : 1;

    const int64_t local = utc + (int64_t)off_h * 3600;
    const long days = (long)(local / 86400);
    const int minutes = (int)((local - (int64_t)days * 86400) / 60);
    const int wd = weekday(days);
    if (wd == 0 || wd == 6) return SES_CLOSED;

    int y, mo, d;
    civil_from_days(days, &y, &mo, &d);

    if (m == MKT_US) {
        if (us_holiday(days, y, mo, d)) return SES_CLOSED;
        if (minutes >= 240 && minutes < 570)  return SES_PRE;
        if (minutes >= 570 && minutes < 960)  return SES_OPEN;
        if (minutes >= 960 && minutes < 1200) return SES_AFTER;
        return SES_CLOSED;
    }
    if (pl_holiday(days, y, mo, d)) return SES_CLOSED;
    return (minutes >= 540 && minutes < 1025) ? SES_OPEN : SES_CLOSED;   // 09:00 - 17:05
}

const char* market_name(Market m) {
    return m == MKT_CRYPTO ? "CRYPTO" : m == MKT_PL ? "PL" : "US";
}

const char* market_currency(Market m) {
    return m == MKT_CRYPTO ? "USDT" : m == MKT_PL ? "PLN" : "USD";
}
