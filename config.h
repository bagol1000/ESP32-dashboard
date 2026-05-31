#pragma once

// portrait — no SW rotation
#define SCREEN_WIDTH   320
#define SCREEN_HEIGHT  820
#define HEADER_HEIGHT  28
#define DOTS_HEIGHT    12
#define CONTENT_Y      HEADER_HEIGHT
#define CONTENT_H      (SCREEN_HEIGHT - HEADER_HEIGHT - DOTS_HEIGHT)
#define CONTENT_W      SCREEN_WIDTH

// Bloomberg dark palette
#define COL_BG          0x0D1117
#define COL_CARD        0x161B22
#define COL_BORDER      0x30363D
#define COL_TEXT        0xE6EDF3
#define COL_TEXT2       0x8B949E
#define COL_DIM         0x484F58
#define COL_GREEN       0x00FF87
#define COL_RED         0xFF4757
#define COL_ACCENT      0x58A6FF
#define COL_HEADER      0x010409
#define COL_DIV         0x21262D
#define COL_YELLOW      0xFFD93D
#define COL_ORANGE      0xFF6B35

#define FETCH_CRYPTO_MS     60000
#define FETCH_STOCKS_MS     60000
#define FETCH_MACRO_MS      3600000
#define FETCH_CALENDAR_MS   120000
#define FETCH_CHART_MS      60000
#define HTTP_TIMEOUT_MS     10000

#define CHART_TICKER        "AAPL"   // 1m / 5m / 15m
#define CHART_INTERVAL      "5m"
#define CHART_RANGE         "1d"
#define CHART_MAX_POINTS    80       // ~6.5h * 12/h at 5m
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
#define JSON_CHART_SZ       8192

#define TASK_DATA_STACK     16384
#define TASK_WIFI_STACK     4096

// bumped when adding SCR_CHART — forces NVS reset to update active_mask
#define FIRMWARE_NVS_VER    12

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
    MSG_CHART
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
    } payload;
};

struct ChartData {
    char  symbol[12];
    float closes[CHART_MAX_POINTS];
    int   point_count;
    float open;
    float last_price;
    float day_low;
    float day_high;
    float prev_close;
    char  last_update[6];
    bool  valid;
};

static const char CRYPTO_API[CRYPTO_COUNT][12]  = { "BTCUSDT" };
static const char CRYPTO_DISP[CRYPTO_COUNT][8]  = { "BTC" };

static const char USER_WL_STOCKS[USER_WL_STOCK_COUNT][8] = {
    "AMD", "MELI", "META", "AMZN", "TEM", "NVO", "NOW"
};

static const char USER_WL[USER_WL_COUNT][8] = {
    "BTC", "AMD", "MELI", "META", "AMZN", "TEM", "NVO", "NOW"
};

// 50 tickers, fetched every 60s — fits within Finnhub 60 req/min limit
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

#define URL_BINANCE       "https://api.binance.com/api/v3/ticker/24hr"
#define URL_FINNHUB       "https://finnhub.io/api/v1/quote"
#define URL_FINNHUB_CAL   "https://finnhub.io/api/v1/calendar/economic"
#define URL_YAHOO_VIX     "https://query1.finance.yahoo.com/v8/finance/chart/%5EVIX?range=1d&interval=1d"
#define URL_CRYPTO_FNG    "https://api.alternative.me/fng/?limit=1"
#define URL_YAHOO_CHART   "https://query1.finance.yahoo.com/v8/finance/chart/%s?range=%s&interval=%s"
