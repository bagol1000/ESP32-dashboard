#pragma once
#include <stdint.h>
#include "display_config.h"   // SCREEN_WIDTH / SCREEN_HEIGHT / DISPLAY_ROTATION

#define HEADER_HEIGHT  30
#define DOTS_HEIGHT    12
#define CONTENT_Y      HEADER_HEIGHT
#define CONTENT_H      (SCREEN_HEIGHT - HEADER_HEIGHT - DOTS_HEIGHT)   // 278
#define CONTENT_W      SCREEN_WIDTH

// ---------------------------------------------------------------------------
// Palette - "Hybrid A+C": pure black, hairlines, neon candles
// ---------------------------------------------------------------------------
#define COL_BG          0x000000
#define COL_DIV         0x141414   // hairline dividers
#define COL_GRID        0x1A1A1A   // chart grid
#define COL_TRACK       0x111111   // empty bar track
#define COL_TEXT        0xF5F5F5   // primary text / big numbers
#define COL_VALUE       0xDDDDDD   // secondary values
#define COL_SYMBOL      0xAAAAAA   // ticker symbols, muted prices
#define COL_LABEL       0x777777   // caps labels
#define COL_DIM         0x555555   // cents, axis, placeholders
#define COL_FAINT       0x333333   // inactive page dots
#define COL_WHITE       0xFFFFFF
#define COL_UP          0x00E07A
#define COL_DOWN        0xFF4757
#define COL_YELLOW      0xFFD93D
#define COL_ORANGE      0xFF6B35
#define COL_LIGHTGREEN  0x7BED9F

// ---------------------------------------------------------------------------
// Fetch timing
// ---------------------------------------------------------------------------
#define FETCH_CRYPTO_MS        60000
#define FETCH_STOCKS_MS        60000
#define FETCH_MACRO_MS         3600000
#define FETCH_CALENDAR_MS      120000
#define FETCH_CANDLES_MS       120000   // each candle series refreshed every 2 min
#define CANDLES_RETRY_MS       20000    // retry delay after a failed candle fetch
#define FINNHUB_SPACING_MS     1100     // >= 1.1 s between Finnhub calls (60 req/min)
#define HTTP_TIMEOUT_MS        10000

// ---------------------------------------------------------------------------
// Candles
// ---------------------------------------------------------------------------
#define CANDLE_MAX             64       // candles per chart (5 min each)
#define CANDLE_INTERVAL        "5m"
#define CHART_TICKER_DWELL_MS  5000     // time each ticker stays on the candle screen

// ---------------------------------------------------------------------------
// Assets
// ---------------------------------------------------------------------------
#define CRYPTO_COUNT        1
#define USER_WL_STOCK_COUNT 7
#define USER_WL_COUNT       (CRYPTO_COUNT + USER_WL_STOCK_COUNT)
#define NASDAQ_POOL_COUNT   50
#define ALL_STOCK_COUNT     NASDAQ_POOL_COUNT
#define MAX_CAL_EVENTS      8
#define DATA_QUEUE_SIZE     32

#define JSON_BINANCE_SZ     512
#define JSON_FINNHUB_SZ     384
#define JSON_MACRO_SZ       1024
#define JSON_CALENDAR_SZ    4096

#define TASK_DATA_STACK     16384
#define TASK_WIFI_STACK     4096

// bumped on screen-layout changes - forces NVS reset to update active_mask
#define FIRMWARE_NVS_VER    13

#define DBG true

enum ScreenIndex {
    SCR_WATCHLIST = 0,
    SCR_MACRO     = 1,
    SCR_CALENDAR  = 2,
    SCR_MOVERS    = 3,
    SCR_CHART     = 4,
    SCR_COUNT     = 5
};

enum AssetType  { ASSET_CRYPTO = 0, ASSET_STOCK = 1 };
enum FetchResult { FETCH_OK = 0, FETCH_NET_ERR, FETCH_API_ERR, FETCH_JSON_ERR, FETCH_TIMEOUT, FETCH_NO_WIFI };

enum DataMsgType {
    MSG_STOCK = 0,
    MSG_CRYPTO,
    MSG_MACRO,
    MSG_CALENDAR,
    MSG_WIFI,
    MSG_CANDLES     // payload.index = watchlist index of the updated candle series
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
    int fear_greed;
    char fg_label[16];
    bool valid;
};

struct CalendarEvent {
    char name[80];
    char time_str[6];
    unsigned long timestamp;
    float actual;
    float estimate;
    float previous;
    bool has_actual;
    ImpactLevel impact;
};

struct DataMessage {
    DataMsgType type;
    union {
        AssetData asset;
        MacroData macro;
        struct { bool connected; char ip[16]; } wifi;
        int index;
    } payload;
};

struct Candle {
    float o, h, l, c, v;
};

struct CandleSeries {
    char     symbol[12];        // display symbol, e.g. "BTC", "AMD"
    Candle   k[CANDLE_MAX];     // oldest first
    int      count;
    uint32_t t_first;           // unix time of first candle open
    uint32_t t_last;            // unix time of last candle open
    char     updated[6];        // "HH:MM" local time of last successful fetch
    bool     valid;
};

static const char CRYPTO_API[CRYPTO_COUNT][12]  = { "BTCUSDT" };
static const char CRYPTO_DISP[CRYPTO_COUNT][8]  = { "BTC" };

static const char USER_WL_STOCKS[USER_WL_STOCK_COUNT][8] = {
    "AMD", "MELI", "META", "AMZN", "TEM", "NVO", "NOW"
};

// Watchlist order = candle series order (index 0..CRYPTO_COUNT-1 are crypto)
static const char USER_WL[USER_WL_COUNT][8] = {
    "BTC", "AMD", "MELI", "META", "AMZN", "TEM", "NVO", "NOW"
};

// 50 tickers, fetched every 60s - fits within Finnhub 60 req/min limit
static const char NASDAQ_POOL[NASDAQ_POOL_COUNT][8] = {
    // User watchlist stocks
    "AMD",  "MELI", "META", "AMZN", "TEM",
    "NVO",  "NOW",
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
#define URL_FINNHUB_CAL    "https://finnhub.io/api/v1/calendar/economic"
#define URL_YAHOO_VIX      "https://query1.finance.yahoo.com/v8/finance/chart/%5EVIX?range=1d&interval=1d"
#define URL_CRYPTO_FNG     "https://api.alternative.me/fng/?limit=1"
#define URL_YAHOO_CHART    "https://query1.finance.yahoo.com/v8/finance/chart/%s?range=1d&interval=%s"
