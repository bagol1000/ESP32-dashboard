#pragma once
#include <stdint.h>
#include "display_config.h"   // SCREEN_WIDTH / SCREEN_HEIGHT / DISPLAY_ROTATION

#define HEADER_HEIGHT  32
#define DOTS_HEIGHT    14
#define CONTENT_Y      HEADER_HEIGHT
#define CONTENT_H      (SCREEN_HEIGHT - HEADER_HEIGHT - DOTS_HEIGHT)   // 274
#define CONTENT_W      SCREEN_WIDTH

// Redesigned Standard UI safe canvas: y = 0..310 (y = 311..319 MUST remain pure #000000 on ST7701)
#define STD_SCREEN_W   SCREEN_WIDTH
#define STD_SAFE_H     311
#define STD_PROG_H     5
#define STD_PROG_Y     (STD_SAFE_H - STD_PROG_H)   // 306
#define STD_CONTENT_H  STD_PROG_Y                  // 306

// ---------------------------------------------------------------------------
// Palette - Standard redesign (Lcd.dc.html) + legacy fields for unmigrated screens.
// All fills are pre-mixed opaque RGB (LV_OPA_COVER, no alpha blending).
// Active palette is populated at boot by app_config_init().
//
// UI_LIGHT_MODE:
//   -1 = controlled via API / NVS (default: dark; ready for companion app)
//    0 = force dark mode from code (overrides saved NVS)
//    1 = force light mode from code (overrides saved NVS)
// ---------------------------------------------------------------------------
#define UI_LIGHT_MODE   -1

struct UiPalette {
    uint32_t bg;
    uint32_t surface;       // subtle elevated panel / card background
    uint32_t surface_hi;    // highlighted row / active badge background
    uint32_t border;        // crisp subtle border
    uint32_t div;           // hairline dividers (drawn 2 px thick, see ui_hline)
    uint32_t grid;          // chart grid
    uint32_t track;         // empty bar track
    uint32_t text;          // primary text / big numbers
    uint32_t value;         // secondary values
    uint32_t symbol;        // ticker symbols, muted prices
    uint32_t label;         // caps labels
    uint32_t dim;           // cents, axis, placeholders
    uint32_t faint;         // inactive page dots, closed-market dots
    uint32_t white;         // highest-contrast ink/markers (white in dark, near-black in light)
    uint32_t yellow;
    uint32_t orange;
    uint32_t lightgreen;
    uint32_t ema;           // EMA9 overlay on candlestick chart (matches theme accent)
    uint32_t ema20;         // EMA20 overlay on candlestick chart
    uint32_t warn_bg;       // pre-mixed yellow pill background
    uint32_t orange_bg;     // pre-mixed orange pill background
    uint32_t up;            // theme-dependent positive colour (darkened in light mode)
    uint32_t down;          // theme-dependent negative colour (darkened in light mode)
    uint32_t up_bg;         // pre-mixed positive pill background
    uint32_t down_bg;       // pre-mixed negative pill background
    // Standard redesign tokens (Lcd.dc.html)
    uint32_t accent;        // theme-dependent accent (darkened in light mode)
    uint32_t up_raw;        // raw theme up (Heatmap mix, Alert bg)
    uint32_t down_raw;      // raw theme down (Heatmap mix, Alert bg)
    uint32_t accent_raw;    // raw theme accent (Komunikat bg)
    uint32_t line;          // 2 px dividers & gridlines (#20272E dark / #D3DADF light)
    uint32_t mute;          // muted secondary text (#93A0AB dark / #55616B light)
    uint32_t card_bg;       // Watchlist cards surface (#151B21 dark / #FFFFFF light)
    uint32_t grid_bg;       // Watchlist cards outer backdrop (#07090C dark / #DDE3E7 light)
    uint32_t heat_base;     // Heatmap neutral OKLab mix base (#171D22 dark / #E9EDF0 light)
    uint32_t vol_bar;       // pre-mixed Candles volume bar (#3F454C dark / #B5BBC0 light)
};
extern UiPalette g_pal;

#define COL_BG          (g_pal.bg)
#define COL_SURFACE     (g_pal.surface)
#define COL_SURFACE_HI  (g_pal.surface_hi)
#define COL_BORDER      (g_pal.border)
#define COL_DIV         (g_pal.div)
#define COL_GRID        (g_pal.grid)
#define COL_TRACK       (g_pal.track)
#define COL_TEXT        (g_pal.text)
#define COL_VALUE       (g_pal.value)
#define COL_SYMBOL      (g_pal.symbol)
#define COL_LABEL       (g_pal.label)
#define COL_DIM         (g_pal.dim)
#define COL_FAINT       (g_pal.faint)
#define COL_WHITE       (g_pal.white)
#define COL_YELLOW      (g_pal.yellow)
#define COL_ORANGE      (g_pal.orange)
#define COL_LIGHTGREEN  (g_pal.lightgreen)
#define COL_EMA         (g_pal.ema)
#define COL_EMA20       (g_pal.ema20)
#define COL_WARN_BG     (g_pal.warn_bg)
#define COL_ORANGE_BG   (g_pal.orange_bg)
#define COL_UP          (g_pal.up)
#define COL_DOWN        (g_pal.down)
#define COL_UP_BG       (g_pal.up_bg)
#define COL_DOWN_BG     (g_pal.down_bg)
#define COL_ACCENT      (g_pal.accent)
#define COL_UP_RAW      (g_pal.up_raw)
#define COL_DOWN_RAW    (g_pal.down_raw)
#define COL_ACCENT_RAW  (g_pal.accent_raw)
#define COL_LINE        (g_pal.line)
#define COL_MUTE        (g_pal.mute)
#define COL_CARD_BG     (g_pal.card_bg)
#define COL_GRID_BG     (g_pal.grid_bg)
#define COL_HEAT_BASE   (g_pal.heat_base)
#define COL_VOL_BAR     (g_pal.vol_bar)

// ---------------------------------------------------------------------------
// Fetch timing
// ---------------------------------------------------------------------------
#define FETCH_CRYPTO_MS        60000
#define FETCH_STOCKS_MS        60000
#define FETCH_MACRO_MS         3600000
#define FETCH_CALENDAR_MS      3600000  // weekly feed, refreshed hourly (the host rate-limits)
#define CALENDAR_RETRY_MS      300000   // retry delay after a failed calendar fetch
#define FETCH_EARNINGS_MS      7200000  // Finnhub earnings calendar refreshed every 2 h
#define EARNINGS_RETRY_MS      300000   // retry delay after failed earnings fetch
#define FETCH_NEWS_MS          900000   // Finnhub market news refreshed every 15 min
#define NEWS_RETRY_MS          180000   // retry delay after failed news fetch
#define QUOTE_STALE_MS         240000   // no quote for this long while the market is open -> "DELAYED"
#define FETCH_CANDLES_MS       120000   // each candle series refreshed every 2 min
#define CANDLES_RETRY_MS       20000    // retry delay after a failed candle fetch
#define FINNHUB_SPACING_MS     1100     // >= 1.1 s between Finnhub calls (60 req/min)
#define HTTP_TIMEOUT_MS        10000

// ---------------------------------------------------------------------------
// Candles
// ---------------------------------------------------------------------------
#define CANDLE_MAX             64       // candles per chart

// ---------------------------------------------------------------------------
// Assets
// ---------------------------------------------------------------------------
#define WL_MAX              8        // watchlist slots (4 x 2 tiles)
#define WL_SYMBOL_LEN       12
#define NASDAQ_POOL_COUNT   43
#define ALL_STOCK_MAX       (NASDAQ_POOL_COUNT + WL_MAX)   // movers pool + watchlist stocks
#define MAX_CAL_EVENTS      24       // US medium/high events kept for the current week
#define MAX_EARN_EVENTS     16       // upcoming earnings reports kept across watchlist + custom
#define MAX_NEWS_ITEMS      6        // latest market news headlines kept in cache
#define EARN_CUSTOM_MAX     8        // extra user-configured earnings symbols
#define PORT_MAX            12       // portfolio P&L positions (up to 2 pages x 6 rows on Standard LCD)
#define DATA_QUEUE_SIZE     40

#define TASK_DATA_STACK     16384
#define TASK_WIFI_STACK     4096

// bumped on screen-layout or AppSettings changes - v20..v27 -> v28 migrates cleanly
#define FIRMWARE_NVS_VER    28

// Default OTA manifest JSON URL (can be overridden in NVS or per /api/v1/ota/check call)
#define OTA_DEFAULT_MANIFEST_URL ""

#define DBG true

enum ScreenIndex {
    SCR_WATCHLIST = 0,
    SCR_MACRO     = 1,
    SCR_CALENDAR  = 2,
    SCR_MOVERS    = 3,
    SCR_HEATMAP   = 4,
    SCR_CHART     = 5,
    SCR_PULSE     = 6,
    SCR_EARNINGS  = 7,
    SCR_PORTFOLIO  = 8,
    SCR_NEWS       = 9,
    SCR_PC_MONITOR = 10,
    SCR_COUNT      = 11
};

#define PULSE_SLOTS         6
#define PRICE_ALERTS_MAX    8

enum AssetType  { ASSET_CRYPTO = 0, ASSET_STOCK = 1 };
enum FetchResult { FETCH_OK = 0, FETCH_NET_ERR, FETCH_API_ERR, FETCH_JSON_ERR, FETCH_TIMEOUT, FETCH_NO_WIFI };

enum DataMsgType {
    MSG_STOCK = 0,  // Finnhub quote: movers pool + watchlist
    MSG_CRYPTO,     // watchlist-only quote (crypto, Yahoo stocks/indices/futures)
    MSG_INDEX,      // benchmark index quote (^NDX) for heatmap / movers breadth
    MSG_MACRO,
    MSG_CALENDAR,
    MSG_WIFI,
    MSG_CANDLES,    // payload.index = watchlist index of the updated candle series
    MSG_PULSE,      // payload.pulse = Global Pulse slot index + quote
    MSG_EARNINGS,   // earnings calendar cache updated
    MSG_NEWS,       // market news cache updated
    MSG_PORTFOLIO   // payload.pulse = portfolio slot index + quote
};

enum ImpactLevel { IMPACT_LOW = 0, IMPACT_MED, IMPACT_HIGH };

struct AssetData {
    char symbol[12];
    float price;
    float change_pct;
    bool valid;
};

struct MacroData {
    float vix;
    float vix_prev;       // previous close for daily change (0 if unavailable)
    int   fear_greed;
    int   fg_yesterday;   // -1 if unavailable
    int   fg_week;        // -1 if unavailable
    char  fg_label[16];
    bool  valid;
};

struct CalendarEvent {
    char     name[44];
    uint32_t timestamp;       // unix time (UTC)
    char     forecast[10];    // as published, e.g. "0.4%", "199K"; "" when not given
    char     previous[10];
    uint8_t  impact;          // ImpactLevel
};

struct EarningsEvent {
    char     symbol[WL_SYMBOL_LEN];
    char     date[11];        // "YYYY-MM-DD"
    char     hour[4];         // "bmo", "amc", "dmh", or ""
    float    eps_est;         // NAN if unavailable
    float    rev_est;         // in USD (0 if unavailable)
    int16_t  days_away;       // 0 = today, 1 = tomorrow, ...
};

struct NewsItem {
    char     headline[88];
    char     source[20];
    char     category[12];
    uint32_t timestamp;       // unix time (UTC)
};

struct DataMessage {
    DataMsgType type;
    union {
        AssetData asset;
        MacroData macro;
        struct { bool connected; char ip[16]; } wifi;
        struct { uint8_t slot; AssetData asset; } pulse;
        int index;
    } payload;
};

struct Candle {
    float o, h, l, c, v;
};

struct CandleSeries {
    char     symbol[WL_SYMBOL_LEN];  // watchlist symbol, e.g. "BTC", "AMD", "PKN.WA"
    char     interval[4];       // interval the series was fetched with ("5m", "1h", ...)
    Candle   k[CANDLE_MAX];     // oldest first
    int      count;
    uint32_t t[CANDLE_MAX];     // unix time of each candle open (gaps make spacing uneven)
    char     updated[6];        // "HH:MM" local time of last successful fetch
    bool     valid;
};

// Movers pool, fetched every 60 s together with the watchlist stocks (Finnhub: 60 req/min).
// Symbols that are also on the watchlist are fetched only once.
static const char NASDAQ_POOL[NASDAQ_POOL_COUNT][8] = {
    // Major tech
    "AAPL", "MSFT", "NVDA", "GOOG", "TSLA",
    "AVGO", "NFLX", "ADBE", "CRM",  "ORCL",
    "CSCO", "QCOM", "TXN",  "AMAT", "MU",
    "INTC", "MRVL",
    // Blue chips / diversified
    "LLY",  "UNH",  "JNJ",  "V",    "MA",
    "JPM",  "WMT",  "PG",   "HD",   "KO",
    "MRK",  "ABBV", "BAC",  "DIS",  "XOM",
    "CVX",  "PFE",  "COST", "PEP",  "TMO",
    "ABT",  "CMCSA","NEE",  "GS",   "MS",
    "CAT"
};

#define URL_BINANCE        "https://api.binance.com/api/v3/ticker/24hr"
#define URL_BINANCE_KLINES "https://api.binance.com/api/v3/klines?symbol=%s&interval=%s&limit=%d"
#define URL_FINNHUB        "https://finnhub.io/api/v1/quote"
#define URL_FINNHUB_EARN   "https://finnhub.io/api/v1/calendar/earnings"
#define URL_FINNHUB_NEWS   "https://finnhub.io/api/v1/news"
#define URL_FF_CALENDAR    "https://nfs.faireconomy.media/ff_calendar_thisweek.json"
#define URL_YAHOO_VIX      "https://query1.finance.yahoo.com/v8/finance/chart/%5EVIX?range=1d&interval=1d"
#define URL_CRYPTO_FNG     "https://api.alternative.me/fng/?limit=7"
#define URL_YAHOO_CHART    "https://query1.finance.yahoo.com/v8/finance/chart/%s?range=%s&interval=%s"
