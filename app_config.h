#pragma once
#include <stddef.h>
#include "config.h"
#include "market_hours.h"

// Runtime settings: everything a companion app may change (see api_server.h).
// Stored in NVS, guarded by a mutex. Every successful app_config_set() bumps the
// generation counter; the data task and the UI task poll it and reload their own copy.

enum AssetKind : uint8_t { KIND_CRYPTO = 0, KIND_STOCK = 1 };

enum UiTransition : uint8_t { TRANS_SLIDE = 0, TRANS_NONE = 1, TRANS_COUNT = 2 };
enum UiStyle      : uint8_t { UI_STYLE_STANDARD = 0, UI_STYLE_POSTER = 1, UI_STYLE_COUNT = 2 };
enum NightBehavior: uint8_t { NIGHT_OFF = 0, NIGHT_DIM = 1, NIGHT_AMBIENT = 2, NIGHT_BEHAVIOR_COUNT = 3 };
enum WlTileStyle  : uint8_t { WL_STYLE_GRID = 0, WL_STYLE_CARDS = 1, WL_STYLE_COUNT = 2 };
enum WlChartType  : uint8_t { WL_CHART_SPARKLINE = 0, WL_CHART_CANDLES = 1, WL_CHART_COUNT = 2 };

#define BRIGHTNESS_MIN_PWM 51    // ~20% PWM (below this ST7701 backlight is barely visible)

#define CHART_FLAG_EMA9    0x01
#define CHART_FLAG_EMA20   0x02
#define CHART_FLAG_RSI14   0x04
#define CHART_FLAG_VOLUME  0x08
#define CHART_FLAGS_ALL    (CHART_FLAG_EMA9 | CHART_FLAG_EMA20 | CHART_FLAG_RSI14 | CHART_FLAG_VOLUME)

#define SKIP_FLAG_MOVERS_CLOSED   0x01
#define SKIP_FLAG_HEATMAP_CLOSED  0x02
#define SKIP_FLAG_EMPTY_CALENDAR  0x04
#define SKIP_FLAG_STALE_DATA      0x08
#define SKIP_FLAGS_ALL            (SKIP_FLAG_MOVERS_CLOSED | SKIP_FLAG_HEATMAP_CLOSED | SKIP_FLAG_EMPTY_CALENDAR | SKIP_FLAG_STALE_DATA)

enum AlertDir : uint8_t { ALERT_DIR_ABOVE = 0, ALERT_DIR_BELOW = 1, ALERT_DIR_MOVE = 2, ALERT_DIR_COUNT = 3 };
enum CalAlertMode : uint8_t { CAL_ALERT_HIGHLIGHT = 0, CAL_ALERT_OVERLAY = 1, CAL_ALERT_MODE_COUNT = 2 };

#define NEWS_CAT_GENERAL  0x01
#define NEWS_CAT_CRYPTO   0x02
#define NEWS_CAT_FOREX    0x04
#define NEWS_CAT_MERGER   0x08
#define NEWS_CATS_ALL     (NEWS_CAT_GENERAL | NEWS_CAT_CRYPTO | NEWS_CAT_FOREX | NEWS_CAT_MERGER)

struct PriceAlertRule {
    char    symbol[WL_SYMBOL_LEN];
    uint8_t dir;       // AlertDir
    uint8_t enabled;   // 0/1
    float   target;    // price level or % move threshold (> 0)
};

struct PortfolioPos {
    char    symbol[WL_SYMBOL_LEN];
    uint8_t kind;      // AssetKind (KIND_CRYPTO / KIND_STOCK)
    uint8_t market;    // Market
    float   qty;       // > 0
    float   avg_cost;  // average entry price (> 0)
};

#define THEME_COUNT        4
#define THEME_CUSTOM       3
#define APP_INTERVAL_COUNT 6
extern const char* const APP_INTERVALS[APP_INTERVAL_COUNT];     // "1m" "5m" "15m" "30m" "1h" "1d"
extern const char* const APP_THEMES[THEME_COUNT];               // "neon" "classic" "colorblind" "custom"
extern const char* const APP_TRANSITIONS[TRANS_COUNT];          // "slide" "none"
extern const char* const APP_UI_STYLES[UI_STYLE_COUNT];         // "standard" "poster"
extern const char* const APP_NIGHT_BEHAVIORS[NIGHT_BEHAVIOR_COUNT]; // "off" "dim" "ambient"
extern const char* const APP_ALERT_DIRS[ALERT_DIR_COUNT];       // "above" "below" "move"
extern const char* const APP_CAL_ALERT_MODES[CAL_ALERT_MODE_COUNT]; // "highlight" "overlay"
extern const char* const APP_WL_STYLES[WL_STYLE_COUNT];         // "grid" "cards"
extern const char* const APP_WL_CHART_TYPES[WL_CHART_COUNT];    // "sparkline" "candles"
extern const char* const APP_SCREEN_NAMES[SCR_COUNT];           // "watchlist" ... "news"

struct WlEntry {
    char    symbol[WL_SYMBOL_LEN];   // "BTC" (crypto base asset), "AMD", "PKN.WA"
    uint8_t kind;                    // AssetKind
    uint8_t market;                  // Market, derived from kind + symbol
};

struct AppSettings {
    uint8_t  brightness;        // BRIGHTNESS_MIN_PWM..255
    uint8_t  rotation_sec;      // 5..120, time per screen
    uint8_t  auto_rotate;       // 0/1
    uint8_t  active_mask;       // bit per ScreenIndex, never 0
    uint8_t  theme;             // index into APP_THEMES (applied at boot)
    uint8_t  light_mode;        // 0 = dark, 1 = light (applied at boot)
    uint8_t  transition;        // UiTransition (slide / none)
    uint8_t  chart_dwell_sec;   // 2..60, time per ticker on the candle screen
    char     interval[4];       // candle interval, one of APP_INTERVALS
    uint8_t  wl_density;        // 0 = auto, or 1 / 2 / 4 / 6 / 8
    uint8_t  wl_style;          // WlTileStyle (grid / cards)
    uint8_t  wl_chart_type;     // WlChartType (sparkline / candles)
    uint8_t  chart_flags;       // CHART_FLAG_* bitmask (ema9, ema20, rsi14, volume)
    uint16_t orientation;       // 90 or 270 degrees (live software rotation)
    uint32_t custom_up;         // 0xRRGGBB when theme == THEME_CUSTOM
    uint32_t custom_down;       // 0xRRGGBB when theme == THEME_CUSTOM
    uint32_t custom_accent;     // 0xRRGGBB (EMA9 / indicator) when theme == THEME_CUSTOM
    uint8_t  wl_count;          // 1..WL_MAX
    WlEntry  wl[WL_MAX];
    uint8_t  ui_style;          // UiStyle: UI_STYLE_STANDARD (default) or UI_STYLE_POSTER
    uint8_t  night_enabled;     // 0/1
    uint16_t night_start_min;   // 0..1439 (e.g. 22:30 = 1350)
    uint16_t night_end_min;     // 0..1439 (e.g. 07:00 = 420)
    uint8_t  night_behavior;    // NightBehavior: off / dim / ambient
    uint8_t  night_dim_pct;     // 5..30 (%)
    uint8_t  night_sym_count;   // 0..2
    char     night_syms[2][WL_SYMBOL_LEN]; // up to 2 pinned ambient symbols
    uint8_t  vix_jitter;        // 0/1: subtle VIX jitter animation in poster Macro screen
    // ---- v24: per-screen dwell, configurable SmartSkip, auto alerts, Global Pulse ----
    uint8_t        screen_dwell[7];             // 5..120 s for screens 0..6 (fixed size for v24 NVS layout!)
    uint8_t        smart_skip_enabled;          // 0/1 master SmartSkip toggle
    uint8_t        smart_skip_flags;            // SKIP_FLAG_* bitmask
    uint8_t        bm_enabled;                  // 0/1 auto Big Mover Alert
    uint8_t        bm_threshold_pct;            // 3..25 (%)
    uint8_t        bm_duration_sec;             // 5..60 (s)
    uint8_t        bm_interrupt;                // 0/1 interrupt current screen immediately
    uint8_t        alert_count;                 // 0..PRICE_ALERTS_MAX
    PriceAlertRule alerts[PRICE_ALERTS_MAX];
    char           pulse_slots[PULSE_SLOTS][10]; // Global Pulse IDs ("spx","ndx","wig20","gold","usdpln","us10y")
    // ---- v25: Pre-event macro alert, Earnings, Portfolio P&L, Market News ----
    uint8_t        active_mask_hi;              // bits 0..2 for SCR_PORTFOLIO (8), SCR_NEWS (9), SCR_PC_MONITOR (10)
    uint8_t        screen_dwell_v25[3];         // 5..120 s for SCR_EARNINGS (7), SCR_PORTFOLIO (8), SCR_NEWS (9)
    uint8_t        cal_alert_enabled;           // 0/1 pre-event macro data alert
    uint8_t        cal_alert_mode;              // CalAlertMode: highlight (0) or overlay (1)
    uint8_t        cal_alert_lead_min;          // 5..60 min before event (default 15)
    uint8_t        cal_alert_high_only;         // 0/1 (default 1 = High 3* only)
    uint8_t        earn_days_before;            // 1..30 days horizon (default 7)
    uint8_t        earn_custom_count;           // 0..EARN_CUSTOM_MAX
    char           earn_custom[EARN_CUSTOM_MAX][WL_SYMBOL_LEN];
    uint8_t        port_count;                  // 0..PORT_MAX
    PortfolioPos   port[PORT_MAX];
    uint8_t        news_cats;                   // NEWS_CAT_* bitmask (default GENERAL | CRYPTO)
    uint8_t        news_count;                  // 3 or 4 headlines (default 4)
    // ---- v27: Timezone, 12h/24h clock format, user-friendly device name ----
    char           tz_iana[40];                 // e.g. "Europe/Warsaw"
    char           tz_posix[48];                // e.g. "CET-1CEST,M3.5.0,M10.5.0/3"
    uint8_t        time_fmt_12h;                // 0 = 24h, 1 = 12h (AM/PM)
    char           device_name[24];             // friendly display name ("" -> "Finboard")
    // ---- v28: PC Monitor screen (opt-in, default disabled) ----
    uint8_t        pc_dwell_sec;                // 5..120 s dwell time for SCR_PC_MONITOR
    char           pc_name[24];                 // optional rig display name ("" -> agent name / WORKSTATION)
};

// Apply configured POSIX timezone immediately via setenv("TZ") + tzset().
void app_config_apply_tz(const AppSettings& c);

// Helpers for the 10-screen active mask & dwell arrays (spanning v24 + v25 layout cleanly).
uint16_t app_config_active_mask(const AppSettings& c);
bool     app_config_screen_enabled(const AppSettings& c, ScreenIndex idx);
void     app_config_set_screen_enabled(AppSettings& c, ScreenIndex idx, bool on);
uint8_t  app_config_screen_dwell(const AppSettings& c, ScreenIndex idx);
void     app_config_set_screen_dwell(AppSettings& c, ScreenIndex idx, uint8_t sec);

struct PulseMeta {
    const char* id;
    const char* name;
    const char* category;   // "INDICES", "COMMOD", "FX", "BONDS"
    const char* yahoo;      // Yahoo Finance symbol (NULL if unsupported)
    const char* unit;       // "" or "%"
    uint8_t     decimals;   // 1, 2, or 4
};
const PulseMeta* app_config_pulse_meta(const char* id);

void     app_config_init();
void     app_config_get(AppSettings& out);            // thread-safe copy
uint32_t app_config_generation();                     // changes after every successful set

// Validates + normalises (upper-case symbols, markets) and persists. On failure nothing changes
// and err (if given) holds a short English reason.
bool     app_config_set(const AppSettings& in, char* err, size_t err_sz);

// Builds one watchlist entry from user input; false if the symbol is not acceptable.
bool     app_config_make_entry(const char* symbol, bool crypto, WlEntry& out);
int      app_config_interval_index(const char* interval);   // -1 if unknown

// True when a non-crypto entry should fetch quotes via Yahoo Finance instead of Finnhub
// (indices, futures, commodities, GPW / EU tickers, raw ^... or ...=F/...=X symbols).
bool     app_config_uses_yahoo_quote(const WlEntry& e);
// Resolves friendly aliases (US100 -> NQ=F, GOLD -> GC=F, NDX -> %5ENDX, ...) and URL-encodes '^'.
void     app_config_yahoo_url_symbol(const char* display_sym, char* out, size_t out_sz);

// Convenience getters (single-byte reads)
uint8_t  app_config_get_brightness();
uint8_t  app_config_get_rotation_sec();
bool     app_config_get_auto_rotate();
bool     app_config_is_screen_active(ScreenIndex idx);
uint8_t  app_config_boot_theme();                     // theme the UI was built with
bool     app_config_boot_light_mode();                // appearance mode the UI was built with
bool     app_config_needs_reboot(const AppSettings& c); // true if boot-baked look changed
