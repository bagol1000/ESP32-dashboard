#include <Arduino.h>
#include <Preferences.h>
#include <cstring>
#include <cstdio>
#include <cctype>
#include "esp_heap_caps.h"
#include "app_config.h"

extern "C" {
bool example_lvgl_lock(int timeout_ms);
void example_lvgl_unlock(void);
}

const char* const APP_INTERVALS[APP_INTERVAL_COUNT] = {"1m", "5m", "15m", "30m", "1h", "1d"};
const char* const APP_THEMES[THEME_COUNT]           = {"neon", "classic", "colorblind", "custom"};
const char* const APP_TRANSITIONS[TRANS_COUNT]      = {"slide", "none"};
const char* const APP_UI_STYLES[UI_STYLE_COUNT]     = {"standard", "poster"};
const char* const APP_NIGHT_BEHAVIORS[NIGHT_BEHAVIOR_COUNT] = {"off", "dim", "ambient"};
const char* const APP_ALERT_DIRS[ALERT_DIR_COUNT]   = {"above", "below", "move"};
const char* const APP_CAL_ALERT_MODES[CAL_ALERT_MODE_COUNT] = {"highlight", "overlay"};
const char* const APP_WL_STYLES[WL_STYLE_COUNT]         = {"grid", "cards"};
const char* const APP_WL_CHART_TYPES[WL_CHART_COUNT]    = {"sparkline", "candles"};
const char* const APP_SCREEN_NAMES[SCR_COUNT]           = {
    "watchlist", "macro", "calendar", "movers", "heatmap", "chart", "pulse", "earnings", "portfolio", "news", "pc_monitor"
};

static const PulseMeta PULSE_TABLE[] = {
    {"spx",    "S&P 500",    "INDICES", "^GSPC",    "",  2},
    {"ndx",    "NASDAQ 100", "INDICES", "^NDX",     "",  2},
    {"wig20",  "WIG20",      "INDICES", "WIG20.WA", "",  2},
    {"dax",    "DAX",        "INDICES", "^GDAXI",   "",  2},
    {"nikkei", "NIKKEI 225", "INDICES", "^N225",    "",  1},
    {"gold",   "GOLD",       "COMMOD",  "GC=F",     "",  2},
    {"silver", "SILVER",     "COMMOD",  "SI=F",     "",  2},
    {"wti",    "WTI OIL",    "COMMOD",  "CL=F",     "",  2},
    {"copper", "COPPER",     "COMMOD",  "HG=F",     "",  2},
    {"usdpln", "USD/PLN",    "FX",      "PLN=X",    "",  4},
    {"eurpln", "EUR/PLN",    "FX",      "EURPLN=X", "",  4},
    {"dxy",    "DXY",        "FX",      "DX-Y.NYB", "",  2},
    {"us10y",  "US 10Y",     "BONDS",   "^TNX",     "%", 2},
    {"btcd",   "BTC DOM",    "FX",      NULL,       "%", 1},
    {"pl10y",  "PL 10Y",     "BONDS",   NULL,       "%", 2},
    {"de10y",  "DE 10Y",     "BONDS",   NULL,       "%", 2},
};

const PulseMeta* app_config_pulse_meta(const char* id) {
    if (!id || !id[0]) return NULL;
    for (unsigned i = 0; i < sizeof(PULSE_TABLE) / sizeof(PULSE_TABLE[0]); i++) {
        if (strcasecmp(PULSE_TABLE[i].id, id) == 0) return &PULSE_TABLE[i];
    }
    return NULL;
}

static void set_v24_defaults(AppSettings& c) {
    for (int i = 0; i < 7; i++) c.screen_dwell[i] = c.rotation_sec ? c.rotation_sec : 15;
    c.smart_skip_enabled = 0;
    c.smart_skip_flags   = SKIP_FLAG_MOVERS_CLOSED | SKIP_FLAG_HEATMAP_CLOSED | SKIP_FLAG_EMPTY_CALENDAR;
    c.bm_enabled         = 0;
    c.bm_threshold_pct   = 5;
    c.bm_duration_sec    = 20;
    c.bm_interrupt       = 1;
    c.alert_count        = 0;
    memset(c.alerts, 0, sizeof(c.alerts));
    static const char* const def_pulse[PULSE_SLOTS] = {"spx", "ndx", "wig20", "gold", "usdpln", "us10y"};
    for (int i = 0; i < PULSE_SLOTS; i++) {
        strncpy(c.pulse_slots[i], def_pulse[i], sizeof(c.pulse_slots[i]) - 1);
        c.pulse_slots[i][sizeof(c.pulse_slots[i]) - 1] = '\0';
    }
}

static void set_v25_defaults(AppSettings& c) {
    // New v25 screens (earnings, portfolio, news) start disabled until activated in the app
    c.active_mask    &= (uint8_t)0x7F;   // clear bit 7 (SCR_EARNINGS)
    c.active_mask_hi  = 0;               // clear SCR_PORTFOLIO (8) & SCR_NEWS (9)
    const uint8_t d   = c.rotation_sec ? c.rotation_sec : 15;
    for (int i = 0; i < 3; i++) c.screen_dwell_v25[i] = d;
    c.cal_alert_enabled   = 0;
    c.cal_alert_mode      = CAL_ALERT_HIGHLIGHT;
    c.cal_alert_lead_min  = 15;
    c.cal_alert_high_only = 1;
    c.earn_days_before    = 7;
    c.earn_custom_count   = 0;
    memset(c.earn_custom, 0, sizeof(c.earn_custom));
    c.port_count          = 0;
    memset(c.port, 0, sizeof(c.port));
    c.news_cats           = NEWS_CAT_GENERAL | NEWS_CAT_CRYPTO;
    c.news_count          = 4;
}

static void set_v27_defaults(AppSettings& c) {
    strncpy(c.tz_iana,  "Europe/Warsaw", sizeof(c.tz_iana) - 1);
    c.tz_iana[sizeof(c.tz_iana) - 1] = '\0';
    strncpy(c.tz_posix, "CET-1CEST,M3.5.0,M10.5.0/3", sizeof(c.tz_posix) - 1);
    c.tz_posix[sizeof(c.tz_posix) - 1] = '\0';
    c.time_fmt_12h = 0;
    c.device_name[0] = '\0';
}

static void set_v28_defaults(AppSettings& c) {
    c.active_mask_hi &= (uint8_t)~0x04U;   // SCR_PC_MONITOR disabled by default
    c.pc_dwell_sec    = c.rotation_sec ? c.rotation_sec : 15;
    c.pc_name[0]      = '\0';
}

void app_config_apply_tz(const AppSettings& c) {
    const char* tz = c.tz_posix[0] ? c.tz_posix : "CET-1CEST,M3.5.0,M10.5.0/3";
    setenv("TZ", tz, 1);
    tzset();
}

uint16_t app_config_active_mask(const AppSettings& c) {
    return (uint16_t)c.active_mask | ((uint16_t)(c.active_mask_hi & 0x07U) << 8);
}

bool app_config_screen_enabled(const AppSettings& c, ScreenIndex idx) {
    if (idx >= SCR_COUNT) return false;
    return (app_config_active_mask(c) & (uint16_t)(1U << (int)idx)) != 0;
}

void app_config_set_screen_enabled(AppSettings& c, ScreenIndex idx, bool on) {
    if (idx >= SCR_COUNT) return;
    if ((int)idx < 8) {
        const uint8_t bit = (uint8_t)(1U << (int)idx);
        if (on) c.active_mask |= bit;
        else    c.active_mask &= (uint8_t)~bit;
    } else {
        const uint8_t bit = (uint8_t)(1U << ((int)idx - 8));
        if (on) c.active_mask_hi |= bit;
        else    c.active_mask_hi &= (uint8_t)~bit;
    }
}

uint8_t app_config_screen_dwell(const AppSettings& c, ScreenIndex idx) {
    if (idx >= SCR_COUNT) return c.rotation_sec ? c.rotation_sec : 15;
    uint8_t v = ((int)idx < 7) ? c.screen_dwell[(int)idx]
              : ((int)idx < 10) ? c.screen_dwell_v25[(int)idx - 7]
              : c.pc_dwell_sec;
    if (v < 5) v = c.rotation_sec ? c.rotation_sec : 15;
    return v;
}

void app_config_set_screen_dwell(AppSettings& c, ScreenIndex idx, uint8_t sec) {
    if (idx >= SCR_COUNT) return;
    if ((int)idx < 7)       c.screen_dwell[(int)idx] = sec;
    else if ((int)idx < 10) c.screen_dwell_v25[(int)idx - 7] = sec;
    else                    c.pc_dwell_sec = sec;
}

// Base palettes matching Lcd.dc.html (all fills pre-mixed opaque RGB, no alpha blending)
static const UiPalette PAL_DARK = {
    0x07090C,   // bg
    0x151B21,   // surface
    0x1B222A,   // surface_hi
    0x20272E,   // border
    0x20272E,   // div
    0x20272E,   // grid
    0x20272E,   // track
    0xF3F6F8,   // text
    0xE6EBF0,   // value
    0xCFD6DC,   // symbol
    0x93A0AB,   // label
    0x93A0AB,   // dim
    0x4A545E,   // faint
    0xFFFFFF,   // white (pure white progress bar / highest-contrast ink in dark mode)
    0xFFD93D,   // yellow
    0xFF6B35,   // orange
    0x7BED9F,   // lightgreen
    0xF5B041,   // ema (amber gold EMA9 for Candles)
    0x38BDF8,   // ema20 (sky cyan EMA20 for Candles)
    0x2B230B,   // warn_bg
    0x2E150A,   // orange_bg
    0x19E3B1,   // up (overwritten per theme)
    0xFF5C7A,   // down
    0x0A2E25,   // up_bg
    0x31141B,   // down_bg
    0x8FA2FF,   // accent
    0x19E3B1,   // up_raw
    0xFF5C7A,   // down_raw
    0x8FA2FF,   // accent_raw
    0x20272E,   // line
    0x93A0AB,   // mute
    0x151B21,   // card_bg
    0x07090C,   // grid_bg
    0x171D22,   // heat_base
    0x3F454C,   // vol_bar
};

static const UiPalette PAL_LIGHT = {
    0xF5F7F8,   // bg
    0xFFFFFF,   // surface
    0xE9EDF0,   // surface_hi
    0xD3DADF,   // border
    0xD3DADF,   // div
    0xD3DADF,   // grid
    0xD3DADF,   // track
    0x0F1417,   // text
    0x1E252B,   // value
    0x364152,   // symbol
    0x55616B,   // label
    0x55616B,   // dim
    0xBFC8D6,   // faint
    0x1E293B,   // white (dark slate progress bar / highest-contrast ink in light mode)
    0xB57400,   // yellow
    0xD9480F,   // orange
    0x249652,   // lightgreen
    0xB57400,   // ema (deep amber EMA9 in light mode)
    0x0284C7,   // ema20 (deep sky cyan EMA20 in light mode)
    0xFEF3C7,   // warn_bg
    0xFFEDD5,   // orange_bg
    0x08775B,   // up (overwritten per theme)
    0x862C3D,   // down
    0xD9ECE8,   // up_bg
    0xF7D5DC,   // down_bg
    0x485386,   // accent
    0x19E3B1,   // up_raw
    0xFF5C7A,   // down_raw
    0x8FA2FF,   // accent_raw
    0xD3DADF,   // line
    0x55616B,   // mute
    0xFFFFFF,   // card_bg
    0xDDE3E7,   // grid_bg
    0xE9EDF0,   // heat_base
    0xB5BBC0,   // vol_bar
};

// Built-in theme triplets matching Lcd.dc.html / Aplikacja.dc.html PALS:
//   0 = neon, 1 = classic, 2 = colorblind
// [dark=0 (raw), light=1 (OKLab 62% toward #000000)]
static const uint32_t THEME_UP[2][3] = {
    {0x19E3B1, 0x35C46A, 0x4DA6FF},   // dark
    {0x08775B, 0x176634, 0x245586},   // light
};
static const uint32_t THEME_DOWN[2][3] = {
    {0xFF5C7A, 0xF0524F, 0xFF9F2E},   // dark
    {0x862C3D, 0x7E2725, 0x865113},   // light
};
static const uint32_t THEME_ACCENT[2][3] = {
    {0x8FA2FF, 0xF2B84B, 0xE4E8EC},   // dark
    {0x485386, 0x7F5F23, 0x77797C},   // light
};
static const uint32_t THEME_UP_BG[2][3] = {
    {0x0A2E25, 0x0E2918, 0x0F2236},   // dark
    {0xD9ECE8, 0xDDF2E5, 0xDCEBFF},   // light
};
static const uint32_t THEME_DOWN_BG[2][3] = {
    {0x31141B, 0x2E1313, 0x30200B},   // dark
    {0xF7D5DC, 0xFBE3E2, 0xFEF0D6},   // light
};

// Pre-mixes fg over bg by ratio (0..256) to produce opaque tinted pill fills for custom palettes.
static uint32_t mix_rgb(uint32_t fg, uint32_t bg, int alpha_256) {
    const int fr = (int)((fg >> 16) & 0xFF), fg_ = (int)((fg >> 8) & 0xFF), fb = (int)(fg & 0xFF);
    const int br = (int)((bg >> 16) & 0xFF), bg_ = (int)((bg >> 8) & 0xFF), bb = (int)(bg & 0xFF);
    const uint32_t r = (uint32_t)(br + ((fr - br) * alpha_256) / 256);
    const uint32_t g = (uint32_t)(bg_ + ((fg_ - bg_) * alpha_256) / 256);
    const uint32_t b = (uint32_t)(bb + ((fb - bb) * alpha_256) / 256);
    return (r << 16) | (g << 8) | b;
}

UiPalette g_pal = PAL_DARK;

static AppSettings        s_cfg;
static volatile uint32_t  s_generation = 1;
static uint8_t            s_boot_theme = 0;
static uint8_t            s_boot_light_mode = 0;
static uint32_t           s_boot_custom_up = 0x00E07A;
static uint32_t           s_boot_custom_down = 0xFF4757;
static uint32_t           s_boot_custom_accent = 0xF5B041;
static SemaphoreHandle_t  s_mux = NULL;
static Preferences        s_prefs;

static void set_defaults(AppSettings& c) {
    memset(&c, 0, sizeof(c));
    c.brightness      = 255;
    c.rotation_sec    = 15;
    c.auto_rotate     = 1;
    c.active_mask     = 0x7F;              // screens 0..6 enabled by default; v25 screens opt-in
    c.theme           = 0;
    c.light_mode      = (UI_LIGHT_MODE == 1) ? 1 : 0;
    c.transition      = TRANS_SLIDE;
    c.chart_dwell_sec = 5;
    strcpy(c.interval, "5m");
    c.wl_density      = 0;                 // auto
    c.wl_style        = WL_STYLE_GRID;
    c.wl_chart_type   = WL_CHART_SPARKLINE;
    c.chart_flags     = CHART_FLAGS_ALL;
    c.orientation     = DISPLAY_ROTATION;
    c.custom_up       = 0x00E07A;
    c.custom_down     = 0xFF4757;
    c.custom_accent   = 0xF5B041;
    c.ui_style        = UI_STYLE_STANDARD;
    c.night_enabled   = 0;
    c.night_start_min = 22 * 60 + 30;
    c.night_end_min   = 7 * 60;
    c.night_behavior  = NIGHT_AMBIENT;
    c.night_dim_pct   = 15;
    c.night_sym_count = 2;
    strcpy(c.night_syms[0], "BTC");
    strcpy(c.night_syms[1], "NVDA");
    c.vix_jitter      = 1;
    set_v24_defaults(c);
    set_v25_defaults(c);
    set_v27_defaults(c);
    set_v28_defaults(c);

    static const char* const stocks[] = {"NVDA", "GOOG", "META", "AMZN", "TEM", "US100", "CDR.WA"};
    app_config_make_entry("BTC", true, c.wl[0]);
    c.wl_count = 1;
    for (unsigned i = 0; i < sizeof(stocks) / sizeof(stocks[0]) && c.wl_count < WL_MAX; i++)
        app_config_make_entry(stocks[i], false, c.wl[c.wl_count++]);
}

int app_config_interval_index(const char* interval) {
    if (!interval) return -1;
    for (int i = 0; i < APP_INTERVAL_COUNT; i++)
        if (strcmp(interval, APP_INTERVALS[i]) == 0) return i;
    return -1;
}

struct YahooAlias {
    const char* alias;
    const char* yahoo;
};

static const YahooAlias YAHOO_ALIASES[] = {
    // Futures indices (CME / CBOT)
    {"US100",    "NQ=F"},
    {"US500",    "ES=F"},
    {"US30",     "YM=F"},
    {"US2000",   "RTY=F"},
    // Cash / spot indices
    {"NDX",      "^NDX"},
    {"SPX",      "^GSPC"},
    {"DJI",      "^DJI"},
    {"RUT",      "^RUT"},
    {"VIX",      "^VIX"},
    {"DAX",      "^GDAXI"},
    {"WIG20",    "WIG20.WA"},
    // Commodities (COMEX / NYMEX futures)
    {"GOLD",     "GC=F"},
    {"SILVER",   "SI=F"},
    {"OIL",      "CL=F"},
    {"WTI",      "CL=F"},
    {"BRENT",    "BZ=F"},
    {"NATGAS",   "NG=F"},
    {"COPPER",   "HG=F"},
    {"PLATINUM", "PL=F"},
};

static const char* lookup_yahoo_alias(const char* sym) {
    if (!sym) return NULL;
    for (unsigned i = 0; i < sizeof(YAHOO_ALIASES) / sizeof(YAHOO_ALIASES[0]); i++) {
        if (strcmp(sym, YAHOO_ALIASES[i].alias) == 0) return YAHOO_ALIASES[i].yahoo;
    }
    return NULL;
}

bool app_config_uses_yahoo_quote(const WlEntry& e) {
    if (e.kind == KIND_CRYPTO) return false;
    if (e.market != MKT_US) return true;
    if (lookup_yahoo_alias(e.symbol) != NULL) return true;
    if (e.symbol[0] == '^') return true;
    if (strchr(e.symbol, '=') != NULL) return true;
    if (strchr(e.symbol, '.') != NULL) return true;
    return false;
}

void app_config_yahoo_url_symbol(const char* display_sym, char* out, size_t out_sz) {
    if (!out || out_sz == 0) return;
    out[0] = '\0';
    if (!display_sym) return;
    const char* raw = lookup_yahoo_alias(display_sym);
    if (!raw) raw = display_sym;

    size_t pos = 0;
    for (size_t i = 0; raw[i] && pos + 1 < out_sz; i++) {
        if (raw[i] == '^') {
            if (pos + 3 >= out_sz) break;
            out[pos++] = '%';
            out[pos++] = '5';
            out[pos++] = 'E';
        } else {
            out[pos++] = raw[i];
        }
    }
    out[pos] = '\0';
}

bool app_config_make_entry(const char* symbol, bool crypto, WlEntry& out) {
    if (!symbol) return false;
    while (*symbol == ' ') symbol++;
    size_t n = strlen(symbol);
    while (n > 0 && symbol[n - 1] == ' ') n--;
    // crypto symbols get "USDT" appended for Binance, so the base asset must stay short
    const size_t max_len = crypto ? 7 : WL_SYMBOL_LEN - 1;
    if (n == 0 || n > max_len) return false;

    memset(&out, 0, sizeof(out));
    for (size_t i = 0; i < n; i++) {
        const char ch = (char)toupper((unsigned char)symbol[i]);
        const bool alnum = (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9');
        const bool ok_extra = !crypto && (
            (i == 0 && ch == '^') ||
            (i > 0 && (ch == '.' || ch == '-' || ch == '='))
        );
        if (!alnum && !ok_extra) return false;
        out.symbol[i] = ch;
    }
    if (!crypto && out.symbol[0] == '^' && n < 2) return false;
    out.kind   = crypto ? KIND_CRYPTO : KIND_STOCK;
    out.market = (uint8_t)market_of_symbol(out.symbol, crypto);
    return true;
}

static bool fail(char* err, size_t sz, const char* msg) {
    if (err && sz) snprintf(err, sz, "%s", msg);
    return false;
}

// Normalises 'c' in place; false (with reason) if it cannot be accepted.
static bool validate(AppSettings& c, char* err, size_t sz) {
    if (c.brightness < BRIGHTNESS_MIN_PWM) c.brightness = BRIGHTNESS_MIN_PWM;
    if (c.rotation_sec < 5 || c.rotation_sec > 120) return fail(err, sz, "rotation_sec must be 5..120");
    if (c.chart_dwell_sec < 2 || c.chart_dwell_sec > 60) return fail(err, sz, "chart.dwell_sec must be 2..60");
    c.auto_rotate = c.auto_rotate ? 1 : 0;
    c.active_mask_hi &= 0x03U;
    if (app_config_active_mask(c) == 0) return fail(err, sz, "at least one screen must stay enabled");
    if (c.theme >= THEME_COUNT) return fail(err, sz, "unknown theme");
    c.light_mode = c.light_mode ? 1 : 0;
    if (c.transition >= TRANS_COUNT) return fail(err, sz, "unknown transition");
    c.interval[sizeof(c.interval) - 1] = '\0';
    if (app_config_interval_index(c.interval) < 0) return fail(err, sz, "unknown chart.interval");
    if (c.wl_density != 0 && c.wl_density != 1 && c.wl_density != 2 &&
        c.wl_density != 4 && c.wl_density != 6 && c.wl_density != 8)
        return fail(err, sz, "watchlist_layout.density must be 0, 1, 2, 4, 6 or 8");
    if (c.wl_style >= WL_STYLE_COUNT) return fail(err, sz, "unknown watchlist_layout.style");
    if (c.wl_chart_type >= WL_CHART_COUNT) return fail(err, sz, "unknown watchlist_layout.chart_type");
    c.chart_flags &= CHART_FLAGS_ALL;
    if (c.orientation != 90 && c.orientation != 270) return fail(err, sz, "orientation must be 90 or 270");
    if (c.ui_style >= UI_STYLE_COUNT) c.ui_style = UI_STYLE_STANDARD;
    c.night_enabled = c.night_enabled ? 1 : 0;
    if (c.night_start_min >= 1440) c.night_start_min = 22 * 60 + 30;
    if (c.night_end_min >= 1440)   c.night_end_min   = 7 * 60;
    if (c.night_behavior >= NIGHT_BEHAVIOR_COUNT) c.night_behavior = NIGHT_AMBIENT;
    if (c.night_dim_pct < 5)  c.night_dim_pct = 5;
    if (c.night_dim_pct > 30) c.night_dim_pct = 30;
    if (c.night_sym_count > 2) c.night_sym_count = 2;
    for (int i = 0; i < 2; i++) {
        c.night_syms[i][WL_SYMBOL_LEN - 1] = '\0';
        for (char* p = c.night_syms[i]; *p; p++) *p = (char)toupper((unsigned char)*p);
    }
    for (int i = c.night_sym_count; i < 2; i++) c.night_syms[i][0] = '\0';
    c.vix_jitter = c.vix_jitter ? 1 : 0;

    for (int i = 0; i < SCR_COUNT; i++) {
        uint8_t v = ((i < 7) ? c.screen_dwell[i] : (i < 10 ? c.screen_dwell_v25[i - 7] : c.pc_dwell_sec));
        if (v == 0) v = c.rotation_sec;
        else if (v < 5) v = 5;
        else if (v > 120) v = 120;
        app_config_set_screen_dwell(c, (ScreenIndex)i, v);
    }
    c.cal_alert_enabled   = c.cal_alert_enabled ? 1 : 0;
    if (c.cal_alert_mode >= CAL_ALERT_MODE_COUNT) c.cal_alert_mode = CAL_ALERT_HIGHLIGHT;
    if (c.cal_alert_lead_min < 5)  c.cal_alert_lead_min = 5;
    if (c.cal_alert_lead_min > 60) c.cal_alert_lead_min = 60;
    c.cal_alert_high_only = c.cal_alert_high_only ? 1 : 0;

    if (c.earn_days_before < 1)  c.earn_days_before = 1;
    if (c.earn_days_before > 30) c.earn_days_before = 30;
    if (c.earn_custom_count > EARN_CUSTOM_MAX) c.earn_custom_count = EARN_CUSTOM_MAX;
    {
        int out_n = 0;
        for (int i = 0; i < c.earn_custom_count; i++) {
            WlEntry tmp;
            c.earn_custom[i][WL_SYMBOL_LEN - 1] = '\0';
            if (!app_config_make_entry(c.earn_custom[i], false, tmp)) continue;
            bool dup = false;
            for (int j = 0; j < out_n; j++) if (strcmp(c.earn_custom[j], tmp.symbol) == 0) { dup = true; break; }
            if (dup) continue;
            strncpy(c.earn_custom[out_n], tmp.symbol, WL_SYMBOL_LEN - 1);
            c.earn_custom[out_n][WL_SYMBOL_LEN - 1] = '\0';
            out_n++;
        }
        c.earn_custom_count = (uint8_t)out_n;
        for (int i = out_n; i < EARN_CUSTOM_MAX; i++) c.earn_custom[i][0] = '\0';
    }

    if (c.port_count > PORT_MAX) c.port_count = PORT_MAX;
    {
        int out_n = 0;
        for (int i = 0; i < c.port_count; i++) {
            WlEntry tmp;
            c.port[i].symbol[WL_SYMBOL_LEN - 1] = '\0';
            const bool is_c = (c.port[i].kind == KIND_CRYPTO);
            if (!app_config_make_entry(c.port[i].symbol, is_c, tmp)) continue;
            if (!(c.port[i].qty > 0.0f) || !(c.port[i].avg_cost > 0.0f)) continue;
            PortfolioPos p;
            memset(&p, 0, sizeof(p));
            strncpy(p.symbol, tmp.symbol, WL_SYMBOL_LEN - 1);
            p.kind     = tmp.kind;
            p.market   = tmp.market;
            p.qty      = c.port[i].qty;
            p.avg_cost = c.port[i].avg_cost;
            c.port[out_n++] = p;
        }
        c.port_count = (uint8_t)out_n;
        for (int i = out_n; i < PORT_MAX; i++) memset(&c.port[i], 0, sizeof(PortfolioPos));
    }

    c.news_cats &= NEWS_CATS_ALL;
    if (c.news_cats == 0) c.news_cats = NEWS_CAT_GENERAL;
    if (c.news_count < 3) c.news_count = 3;
    if (c.news_count > 4) c.news_count = 4;
    c.tz_iana[sizeof(c.tz_iana) - 1]       = '\0';
    c.tz_posix[sizeof(c.tz_posix) - 1]     = '\0';
    c.device_name[sizeof(c.device_name) - 1] = '\0';
    c.pc_name[sizeof(c.pc_name) - 1]       = '\0';
    if (!c.tz_iana[0])  strncpy(c.tz_iana,  "Europe/Warsaw", sizeof(c.tz_iana) - 1);
    if (!c.tz_posix[0]) strncpy(c.tz_posix, "CET-1CEST,M3.5.0,M10.5.0/3", sizeof(c.tz_posix) - 1);
    c.time_fmt_12h = c.time_fmt_12h ? 1 : 0;
    c.smart_skip_enabled = c.smart_skip_enabled ? 1 : 0;
    c.smart_skip_flags  &= SKIP_FLAGS_ALL;
    c.bm_enabled         = c.bm_enabled ? 1 : 0;
    if (c.bm_threshold_pct < 2)  c.bm_threshold_pct = 2;
    if (c.bm_threshold_pct > 50) c.bm_threshold_pct = 50;
    if (c.bm_duration_sec < 5)   c.bm_duration_sec  = 5;
    if (c.bm_duration_sec > 60)  c.bm_duration_sec  = 60;
    c.bm_interrupt       = c.bm_interrupt ? 1 : 0;
    if (c.alert_count > PRICE_ALERTS_MAX) c.alert_count = PRICE_ALERTS_MAX;
    for (int i = 0; i < c.alert_count; i++) {
        c.alerts[i].symbol[WL_SYMBOL_LEN - 1] = '\0';
        for (char* p = c.alerts[i].symbol; *p; p++) *p = (char)toupper((unsigned char)*p);
        if (c.alerts[i].dir >= ALERT_DIR_COUNT) c.alerts[i].dir = ALERT_DIR_ABOVE;
        c.alerts[i].enabled = c.alerts[i].enabled ? 1 : 0;
        if (!(c.alerts[i].target > 0.0f)) c.alerts[i].enabled = 0;
    }
    for (int i = c.alert_count; i < PRICE_ALERTS_MAX; i++) memset(&c.alerts[i], 0, sizeof(PriceAlertRule));
    static const char* const def_pulse[PULSE_SLOTS] = {"spx", "ndx", "wig20", "gold", "usdpln", "us10y"};
    for (int i = 0; i < PULSE_SLOTS; i++) {
        c.pulse_slots[i][sizeof(c.pulse_slots[i]) - 1] = '\0';
        for (char* p = c.pulse_slots[i]; *p; p++) *p = (char)tolower((unsigned char)*p);
        if (!app_config_pulse_meta(c.pulse_slots[i])) {
            strncpy(c.pulse_slots[i], def_pulse[i], sizeof(c.pulse_slots[i]) - 1);
            c.pulse_slots[i][sizeof(c.pulse_slots[i]) - 1] = '\0';
        }
    }
    c.custom_up     &= 0xFFFFFFU;
    c.custom_down   &= 0xFFFFFFU;
    c.custom_accent &= 0xFFFFFFU;
    if (c.wl_count < 1 || c.wl_count > WL_MAX) return fail(err, sz, "watchlist must have 1..8 entries");

    for (int i = 0; i < c.wl_count; i++) {
        WlEntry e;
        c.wl[i].symbol[WL_SYMBOL_LEN - 1] = '\0';
        if (!app_config_make_entry(c.wl[i].symbol, c.wl[i].kind == KIND_CRYPTO, e))
            return fail(err, sz, "invalid watchlist symbol");
        for (int j = 0; j < i; j++)
            if (strcmp(c.wl[j].symbol, e.symbol) == 0) return fail(err, sz, "duplicate watchlist symbol");
        c.wl[i] = e;
    }
    for (int i = c.wl_count; i < WL_MAX; i++) memset(&c.wl[i], 0, sizeof(WlEntry));
    return true;
}

static void save(const AppSettings& c, bool with_lvgl_lock) {
    // Pause LVGL across NVS flash writes: esp_flash_write disables non-IRAM interrupts (including
    // the RGB bounce-buffer ISR), so holding lvgl_mux prevents mid-flush collisions and lets
    // lvgl_port_rgb_restart() re-lock GDMA cleanly at VSYNC before LVGL resumes.
    const bool locked = with_lvgl_lock && example_lvgl_lock(-1);
    if (locked) vTaskDelay(pdMS_TO_TICKS(35));
    s_prefs.begin("finboard", false);
    if (s_prefs.getUChar("fw_ver", 0) != FIRMWARE_NVS_VER) {
        s_prefs.putUChar("fw_ver", FIRMWARE_NVS_VER);
    }
    s_prefs.putBytes("cfg", &c, sizeof(c));
    s_prefs.end();
    if (locked) {
        vTaskDelay(pdMS_TO_TICKS(35));
        lvgl_port_rgb_restart();
        vTaskDelay(pdMS_TO_TICKS(65));
        example_lvgl_unlock();
    } else {
        lvgl_port_rgb_restart();
    }
}

void app_config_init() {
    if (!s_mux) s_mux = xSemaphoreCreateMutex();
    set_defaults(s_cfg);

    AppSettings stored;
    memset(&stored, 0, sizeof(stored));
    s_prefs.begin("finboard", true);
    const uint8_t ver = s_prefs.getUChar("fw_ver", 0);
    const size_t  len = s_prefs.getBytes("cfg", &stored, sizeof(stored));
    s_prefs.end();

    const size_t v20_size     = offsetof(AppSettings, ui_style);
    const size_t v21_size     = offsetof(AppSettings, night_enabled);
    const size_t v22_size     = offsetof(AppSettings, vix_jitter);
    const size_t v23_size     = offsetof(AppSettings, screen_dwell);
    const size_t v24_size     = offsetof(AppSettings, active_mask_hi);
    const size_t v25_news_ofs = offsetof(AppSettings, port) + 8 * sizeof(PortfolioPos);
    const size_t v25_min_size = v25_news_ofs + 2;
    const size_t v26_size     = offsetof(AppSettings, tz_iana);
    const size_t v27_size     = offsetof(AppSettings, pc_dwell_sec);
    if (ver == FIRMWARE_NVS_VER && len == sizeof(stored) && validate(stored, NULL, 0)) {
        s_cfg = stored;
        if (DBG) Serial.printf("[Config] Loaded: bright=%d rot=%ds interval=%s wl=%d mode=%s style=%s night=%d tz=%s\n",
                               s_cfg.brightness, s_cfg.rotation_sec, s_cfg.interval, s_cfg.wl_count,
                               s_cfg.light_mode ? "light" : "dark",
                               APP_UI_STYLES[s_cfg.ui_style < UI_STYLE_COUNT ? s_cfg.ui_style : 0],
                               (int)s_cfg.night_enabled, s_cfg.tz_iana);
    } else if ((ver == 20 && len >= v20_size && len <= sizeof(stored)) ||
               (ver == 21 && len >= v21_size && len <= sizeof(stored)) ||
               (ver == 22 && len >= v22_size && len <= sizeof(stored)) ||
               (ver == 23 && len >= v23_size && len <= sizeof(stored)) ||
               (ver == 24 && len >= v24_size && len <= sizeof(stored)) ||
               (ver == 25 && len >= v25_min_size && len <= sizeof(stored)) ||
               (ver == 26 && len >= v26_size && len <= sizeof(stored)) ||
               (ver == 27 && len >= v27_size && len <= sizeof(stored))) {
        if (ver == 27) {
            set_v28_defaults(stored);
        } else if (ver == 26) {
            set_v27_defaults(stored);
            set_v28_defaults(stored);
        } else if (ver == 25) {
            // Preserve v25 news_cats/news_count stored right after port[8], then zero new slots port[8..11]
            const uint8_t* raw = (const uint8_t*)&stored;
            const uint8_t old_news_cats  = raw[v25_news_ofs];
            const uint8_t old_news_count = raw[v25_news_ofs + 1];
            for (int i = 8; i < PORT_MAX; i++) memset(&stored.port[i], 0, sizeof(PortfolioPos));
            stored.news_cats  = old_news_cats;
            stored.news_count = old_news_count;
            set_v27_defaults(stored);
            set_v28_defaults(stored);
        } else {
            if (ver == 20) stored.ui_style = UI_STYLE_STANDARD;
            if (ver <= 21) {
                stored.night_enabled   = 0;
                stored.night_start_min = 22 * 60 + 30;
                stored.night_end_min   = 7 * 60;
                stored.night_behavior  = NIGHT_AMBIENT;
                stored.night_dim_pct   = 15;
                stored.night_sym_count = 2;
                strcpy(stored.night_syms[0], "BTC");
                strcpy(stored.night_syms[1], "NVDA");
            }
            if (ver <= 22) stored.vix_jitter = 1;
            if (ver <= 23) {
                set_v24_defaults(stored);
                stored.active_mask |= (uint8_t)(1U << SCR_PULSE);
            }
            set_v25_defaults(stored);
            set_v27_defaults(stored);
            set_v28_defaults(stored);
        }
        if (validate(stored, NULL, 0)) {
            s_cfg = stored;
            save(s_cfg, false);
            if (DBG) Serial.printf("[Config] Migrated NVS v%d -> v%d\n", (int)ver, FIRMWARE_NVS_VER);
        } else {
            save(s_cfg, false);
            if (DBG) Serial.printf("[Config] NVS reset to defaults (v%d)\n", FIRMWARE_NVS_VER);
        }
    } else {
        save(s_cfg, false);
        if (DBG) Serial.printf("[Config] NVS reset to defaults (v%d)\n", FIRMWARE_NVS_VER);
    }

#if UI_LIGHT_MODE == 0 || UI_LIGHT_MODE == 1
    s_cfg.light_mode = UI_LIGHT_MODE;
#endif

    s_boot_theme         = s_cfg.theme;
    s_boot_light_mode    = s_cfg.light_mode ? 1 : 0;
    s_boot_custom_up     = s_cfg.custom_up;
    s_boot_custom_down   = s_cfg.custom_down;
    s_boot_custom_accent = s_cfg.custom_accent;

    g_pal = s_boot_light_mode ? PAL_LIGHT : PAL_DARK;
    if (s_boot_theme == THEME_CUSTOM) {
        const int pill_mix = s_boot_light_mode ? 38 : 44;
        g_pal.up_raw     = s_boot_custom_up;
        g_pal.down_raw   = s_boot_custom_down;
        g_pal.accent_raw = s_boot_custom_accent;
        // In light mode darken custom colours ~62% toward black to preserve contrast on #F5F7F8
        g_pal.up      = s_boot_light_mode ? mix_rgb(s_boot_custom_up, 0x000000, 148) : s_boot_custom_up;
        g_pal.down    = s_boot_light_mode ? mix_rgb(s_boot_custom_down, 0x000000, 148) : s_boot_custom_down;
        g_pal.accent  = s_boot_light_mode ? mix_rgb(s_boot_custom_accent, 0x000000, 148) : s_boot_custom_accent;
        g_pal.up_bg   = mix_rgb(g_pal.up, g_pal.bg, pill_mix);
        g_pal.down_bg = mix_rgb(g_pal.down, g_pal.bg, pill_mix);
    } else {
        g_pal.up_raw     = THEME_UP[0][s_boot_theme];
        g_pal.down_raw   = THEME_DOWN[0][s_boot_theme];
        g_pal.accent_raw = THEME_ACCENT[0][s_boot_theme];
        g_pal.up         = THEME_UP[s_boot_light_mode][s_boot_theme];
        g_pal.down       = THEME_DOWN[s_boot_light_mode][s_boot_theme];
        g_pal.accent     = THEME_ACCENT[s_boot_light_mode][s_boot_theme];
        g_pal.up_bg      = THEME_UP_BG[s_boot_light_mode][s_boot_theme];
        g_pal.down_bg    = THEME_DOWN_BG[s_boot_light_mode][s_boot_theme];
    }
}

void app_config_get(AppSettings& out) {
    if (!s_mux) { out = s_cfg; return; }
    xSemaphoreTake(s_mux, portMAX_DELAY);
    out = s_cfg;
    xSemaphoreGive(s_mux);
}

uint32_t app_config_generation() { return s_generation; }

static AppSettings* s_set_tmp = NULL;

bool app_config_set(const AppSettings& in, char* err, size_t err_sz) {
    // Validate in PSRAM so callers (e.g. task_api) never keep two copies of AppSettings on stack
    if (!s_set_tmp) s_set_tmp = (AppSettings*)heap_caps_calloc(1, sizeof(AppSettings), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    AppSettings* cp = s_set_tmp;
    AppSettings  stack_fallback;
    if (!cp) cp = &stack_fallback;
    *cp = in;
    if (!validate(*cp, err, err_sz)) return false;

    xSemaphoreTake(s_mux, portMAX_DELAY);
    const bool changed = memcmp(cp, &s_cfg, sizeof(*cp)) != 0;
    if (changed) {
        s_cfg = *cp;
    }
    xSemaphoreGive(s_mux);

    if (changed) {
        // Release s_mux before save() takes lvgl_mux to preserve strict lock ordering.
        save(*cp, true);
        s_generation++;
    }
    if (DBG && changed) Serial.printf("[Config] Updated (generation %lu)\n", (unsigned long)s_generation);
    return true;
}

uint8_t app_config_get_brightness()   { return s_cfg.brightness; }
uint8_t app_config_get_rotation_sec() { return s_cfg.rotation_sec; }
bool    app_config_get_auto_rotate()  { return s_cfg.auto_rotate != 0; }
uint8_t app_config_boot_theme()       { return s_boot_theme; }
bool    app_config_boot_light_mode()  { return s_boot_light_mode != 0; }

bool app_config_needs_reboot(const AppSettings& c) {
    if (c.theme != s_boot_theme) return true;
    if ((c.light_mode != 0) != (s_boot_light_mode != 0)) return true;
    if (c.theme == THEME_CUSTOM) {
        if (c.custom_up != s_boot_custom_up ||
            c.custom_down != s_boot_custom_down ||
            c.custom_accent != s_boot_custom_accent) return true;
    }
    return false;
}

bool app_config_is_screen_active(ScreenIndex idx) {
    return app_config_screen_enabled(s_cfg, idx);
}
