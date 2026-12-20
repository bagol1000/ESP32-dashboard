#pragma once
#include <stdint.h>
#include <time.h>

// Trading sessions per market, computed from UTC with each exchange's own DST rules and
// full-day holidays (no half days). Pure C++ (no Arduino/LVGL) - mirrored 1:1 in
// tests/host/math.test.mjs, keep both in sync.

enum Market : uint8_t {
    MKT_CRYPTO  = 0,  // 24/7
    MKT_US      = 1,  // NYSE / Nasdaq, America/New_York
    MKT_PL      = 2,  // GPW (Warsaw), Europe/Warsaw - Yahoo symbols ending with ".WA"
    MKT_FUTURES = 3,  // CME / COMEX / NYMEX Globex (Sun 18:00 ET - Fri 17:00 ET)
    MKT_EU      = 4   // XETRA / European indices (09:00-17:30 CET/CEST)
};

enum MarketSession : uint8_t {
    SES_CLOSED = 0,
    SES_PRE,          // US 04:00-09:30
    SES_OPEN,         // US 09:30-16:00, PL 09:00-17:05, EU 09:00-17:30, futures 24/5, crypto always
    SES_AFTER         // US 16:00-20:00
};

Market        market_of_symbol(const char* symbol, bool is_crypto);
MarketSession market_session(Market m, time_t utc);
const char*   market_name(Market m);       // "CRYPTO" / "US" / "PL" / "FUTURES" / "EU"
const char*   market_currency(Market m);   // "USDT" / "USD" / "PLN" / "EUR"
