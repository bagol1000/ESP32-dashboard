#pragma once
#include <stddef.h>
#include "config.h"
#include "market_hours.h"

// Runtime settings: everything a companion app may change (see api_server.h).
// Stored in NVS, guarded by a mutex. Every successful app_config_set() bumps the
// generation counter; the data task and the UI task poll it and reload their own copy.

enum AssetKind : uint8_t { KIND_CRYPTO = 0, KIND_STOCK = 1 };

enum UiTransition : uint8_t { TRANS_SLIDE = 0, TRANS_NONE = 1, TRANS_COUNT = 2 };
enum WlTileStyle  : uint8_t { WL_STYLE_GRID = 0, WL_STYLE_CARDS = 1, WL_STYLE_COUNT = 2 };
enum WlChartType  : uint8_t { WL_CHART_SPARKLINE = 0, WL_CHART_CANDLES = 1, WL_CHART_COUNT = 2 };

#define BRIGHTNESS_MIN_PWM 51    // ~20% PWM (below this ST7701 backlight is barely visible)

#define CHART_FLAG_EMA9    0x01
#define CHART_FLAG_EMA20   0x02
#define CHART_FLAG_RSI14   0x04
#define CHART_FLAG_VOLUME  0x08
#define CHART_FLAGS_ALL    (CHART_FLAG_EMA9 | CHART_FLAG_EMA20 | CHART_FLAG_RSI14 | CHART_FLAG_VOLUME)

#define THEME_COUNT        4
#define THEME_CUSTOM       3
#define APP_INTERVAL_COUNT 6
extern const char* const APP_INTERVALS[APP_INTERVAL_COUNT];     // "1m" "5m" "15m" "30m" "1h" "1d"
extern const char* const APP_THEMES[THEME_COUNT];               // "neon" "classic" "colorblind" "custom"
extern const char* const APP_TRANSITIONS[TRANS_COUNT];          // "slide" "none"
extern const char* const APP_WL_STYLES[WL_STYLE_COUNT];         // "grid" "cards"
extern const char* const APP_WL_CHART_TYPES[WL_CHART_COUNT];    // "sparkline" "candles"
extern const char* const APP_SCREEN_NAMES[SCR_COUNT];           // "watchlist" "macro" ...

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
};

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
