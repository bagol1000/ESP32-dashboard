#include <Arduino.h>
#include <Preferences.h>
#include <cstring>
#include <cstdio>
#include <cctype>
#include "app_config.h"

const char* const APP_INTERVALS[APP_INTERVAL_COUNT] = {"1m", "5m", "15m", "30m", "1h", "1d"};
const char* const APP_THEMES[THEME_COUNT]           = {"neon", "classic", "colorblind", "custom"};
const char* const APP_TRANSITIONS[TRANS_COUNT]      = {"slide", "none"};
const char* const APP_WL_STYLES[WL_STYLE_COUNT]         = {"grid", "cards"};
const char* const APP_WL_CHART_TYPES[WL_CHART_COUNT]    = {"sparkline", "candles"};
const char* const APP_SCREEN_NAMES[SCR_COUNT]           = {"watchlist", "macro", "calendar", "movers", "heatmap", "chart"};

// Base palettes (all fills pre-mixed opaque RGB, no alpha blending)
static const UiPalette PAL_DARK = {
    0x000000,   // bg
    0x0D1014,   // surface
    0x161B22,   // surface_hi
    0x222831,   // border
    0x262626,   // div
    0x1C1C1C,   // grid
    0x1A1A1A,   // track
    0xF5F5F5,   // text
    0xE6E6E6,   // value
    0xCFCFCF,   // symbol
    0xA6A6A6,   // label
    0x8C8C8C,   // dim
    0x4A4A4A,   // faint
    0xFFFFFF,   // white
    0xFFD93D,   // yellow
    0xFF6B35,   // orange
    0x7BED9F,   // lightgreen
    0xF5B041,   // ema
    0x38BDF8,   // ema20 (cool cyan)
    0x2B230B,   // warn_bg
    0x2E150A,   // orange_bg
    0x00E07A,   // up (overwritten per theme)
    0xFF4757,   // down
    0x052918,   // up_bg
    0x2E0D12,   // down_bg
};

static const UiPalette PAL_LIGHT = {
    0xF7F8FA,   // bg (cool alabaster white)
    0xEAEFF5,   // surface (elevated panel)
    0xDFE6F0,   // surface_hi (highlighted row / neutral pill)
    0xC8D1DE,   // border
    0xCFD6E1,   // div (2 px hairlines)
    0xE3E8F0,   // grid
    0xDCE2EC,   // track
    0x11161E,   // text (near-black charcoal)
    0x222B38,   // value
    0x364152,   // symbol
    0x556275,   // label
    0x758296,   // dim
    0xBFC8D6,   // faint
    0x0B0F17,   // white (highest-contrast ink / needles / markers / active dot)
    0xB57400,   // yellow (deep legible amber)
    0xD9480F,   // orange (rich deep orange)
    0x249652,   // lightgreen (mid green for F&G greed zone)
    0xD97706,   // ema (warm amber)
    0x0284C7,   // ema20 (deep sky cyan)
    0xFEF3C7,   // warn_bg (soft pastel amber pill)
    0xFFEDD5,   // orange_bg (soft pastel orange pill)
    0x00994F,   // up (overwritten per theme)
    0xD92337,   // down
    0xDDF7E8,   // up_bg
    0xFDE2E6,   // down_bg
};

// up / down colours (and pre-mixed pill backgrounds) per built-in theme, [dark=0, light=1]
static const uint32_t THEME_UP[2][3] = {
    {0x00E07A, 0x26A69A, 0x3D9BFF},   // dark
    {0x00994F, 0x147D72, 0x1A6BDB},   // light
};
static const uint32_t THEME_DOWN[2][3] = {
    {0xFF4757, 0xEF5350, 0xFF9F1C},   // dark
    {0xD92337, 0xC63330, 0xC46500},   // light
};
static const uint32_t THEME_UP_BG[2][3] = {
    {0x052918, 0x08221F, 0x0B1E33},   // dark
    {0xDDF7E8, 0xDCF2EE, 0xDCEBFF},   // light
};
static const uint32_t THEME_DOWN_BG[2][3] = {
    {0x2E0D12, 0x2C1110, 0x2E1D05},   // dark
    {0xFDE2E6, 0xFBE3E2, 0xFEF0D6},   // light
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
    c.active_mask     = (1 << SCR_COUNT) - 1;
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
    c.active_mask &= (uint8_t)((1 << SCR_COUNT) - 1);
    if (c.active_mask == 0) return fail(err, sz, "at least one screen must stay enabled");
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

static void save(const AppSettings& c) {
    s_prefs.begin("finboard", false);
    s_prefs.putUChar("fw_ver", FIRMWARE_NVS_VER);
    s_prefs.putBytes("cfg", &c, sizeof(c));
    s_prefs.end();
}

void app_config_init() {
    if (!s_mux) s_mux = xSemaphoreCreateMutex();
    set_defaults(s_cfg);

    AppSettings stored;
    s_prefs.begin("finboard", true);
    const uint8_t ver = s_prefs.getUChar("fw_ver", 0);
    const size_t  len = s_prefs.getBytes("cfg", &stored, sizeof(stored));
    s_prefs.end();

    if (ver == FIRMWARE_NVS_VER && len == sizeof(stored) && validate(stored, NULL, 0)) {
        s_cfg = stored;
        if (DBG) Serial.printf("[Config] Loaded: bright=%d rot=%ds interval=%s wl=%d mode=%s\n",
                               s_cfg.brightness, s_cfg.rotation_sec, s_cfg.interval, s_cfg.wl_count,
                               s_cfg.light_mode ? "light" : "dark");
    } else {
        save(s_cfg);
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
        g_pal.up      = s_boot_custom_up;
        g_pal.down    = s_boot_custom_down;
        g_pal.ema     = s_boot_custom_accent;
        g_pal.up_bg   = mix_rgb(s_boot_custom_up, g_pal.bg, pill_mix);
        g_pal.down_bg = mix_rgb(s_boot_custom_down, g_pal.bg, pill_mix);
    } else {
        g_pal.up      = THEME_UP[s_boot_light_mode][s_boot_theme];
        g_pal.down    = THEME_DOWN[s_boot_light_mode][s_boot_theme];
        g_pal.up_bg   = THEME_UP_BG[s_boot_light_mode][s_boot_theme];
        g_pal.down_bg = THEME_DOWN_BG[s_boot_light_mode][s_boot_theme];
    }
}

void app_config_get(AppSettings& out) {
    if (!s_mux) { out = s_cfg; return; }
    xSemaphoreTake(s_mux, portMAX_DELAY);
    out = s_cfg;
    xSemaphoreGive(s_mux);
}

uint32_t app_config_generation() { return s_generation; }

bool app_config_set(const AppSettings& in, char* err, size_t err_sz) {
    AppSettings c = in;
    if (!validate(c, err, err_sz)) return false;

    xSemaphoreTake(s_mux, portMAX_DELAY);
    const bool changed = memcmp(&c, &s_cfg, sizeof(c)) != 0;
    if (changed) {
        s_cfg = c;
        save(c);
        s_generation++;
    }
    xSemaphoreGive(s_mux);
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
    if (idx >= SCR_COUNT) return false;
    return (s_cfg.active_mask & (1 << idx)) != 0;
}
