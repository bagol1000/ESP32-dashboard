#pragma once
#include <stdint.h>
#include "config.h"
#include "app_config.h"
#include "pc_monitor_data.h"

// Thread-safe bridge between Core 0 (task_api, task_data) and Core 1 (ui_consumer_task).
// Uses its own lightweight mutex and command queue so HTTP status/control requests never
// block on lvgl_mux or stall rendering.

enum ControlAction : uint8_t {
    CTRL_NONE          = 0,
    CTRL_NEXT          = 1,
    CTRL_PREV          = 2,
    CTRL_GOTO          = 3,
    CTRL_PAUSE         = 4,
    CTRL_RESUME        = 5,
    CTRL_PIN           = 6,
    CTRL_UNPIN         = 7,
    CTRL_REFRESH       = 8,
    CTRL_STANDBY       = 9,
    CTRL_CLEAR_OVERLAY = 10,
    CTRL_NIGHT_PREVIEW = 11
};

enum OverlayCmdType : uint8_t {
    OVL_CMD_NONE        = 0,
    OVL_CMD_MESSAGE     = 1,
    OVL_CMD_POMODORO    = 2,
    OVL_CMD_ALERT       = 3,
    OVL_CMD_CLEAR       = 4,
    OVL_CMD_MACRO_ALERT = 5
};

struct OverlayCmd {
    OverlayCmdType type;
    char           text[64];
    char           label[24];
    char           detail[40];    // e.g. "F 2.9%  P 3.0%" for OVL_CMD_MACRO_ALERT
    uint32_t       total_sec;
    uint32_t       remaining_sec;
    uint32_t       duration_sec;
    float          change_pct;
    float          price;
    bool           running;
};

struct ControlCmd {
    ControlAction action;
    int8_t        screen;   // -1 if unspecified, else 0..SCR_COUNT-1
    int8_t        flag;     // -1 = toggle, 0 = off, 1 = on (CTRL_STANDBY)
};

struct WlSlotStatus {
    char          symbol[WL_SYMBOL_LEN];
    uint8_t       kind;
    uint8_t       market;
    float         price;
    float         change_pct;
    bool          has_quote;
    bool          candles_ok;
    uint8_t       last_err;    // FetchResult (FETCH_OK = 0 when last attempt succeeded)
    unsigned long quote_ms;    // millis() of last successful quote, 0 = none
};

struct RuntimeStatus {
    uint8_t      current_screen;
    bool         auto_rotate;
    bool         paused;
    int8_t       pinned_screen;      // -1 when unpinned
    bool         standby;
    bool         night_active;
    uint8_t      brightness_live;    // 0..255
    uint16_t     dwell_remaining_sec;
    char         chart_symbol[WL_SYMBOL_LEN];
    char         header_status[24];
    bool         wifi_connected;
    bool         loading_watchlist;
    bool         loading_movers;
    uint16_t     skipped_mask;       // bitmask of screens currently skipped by SmartSkip
    uint8_t      wl_count;
    WlSlotStatus wl[WL_MAX];
};

void runtime_state_init();
void runtime_state_reset_watchlist(const AppSettings& cfg);
// Remaps existing watchlist statuses by (symbol, kind) without wiping unchanged symbols.
void runtime_state_sync_watchlist(const AppSettings& cfg, bool interval_changed);

// Remote control channel (Core 0 -> Core 1 / task_data)
bool runtime_send_control(const ControlCmd& cmd);
bool runtime_poll_control(ControlCmd& out);
void runtime_send_overlay(const OverlayCmd& cmd);
bool runtime_take_overlay(OverlayCmd& out);
void runtime_request_refresh();
bool runtime_take_refresh_request();

// Live backlight update without touching NVS (safe from Core 0 or Core 1)
void runtime_apply_live_brightness(uint8_t v, bool clear_standby);
bool runtime_take_standby_cleared();

// Status writers (fast mutex, never contend with lvgl_mux)
void runtime_set_ui_state(ScreenIndex scr, bool auto_rotate, bool paused, int8_t pinned,
                          bool standby, bool night_active, uint16_t dwell_rem, const char* chart_sym,
                          const char* hdr_status, bool wifi_on, uint16_t skipped_mask);
void runtime_set_loading(bool watchlist, bool movers);
void runtime_report_quote(int idx, const char* sym, const AssetData* d, FetchResult fr, unsigned long now_ms);
void runtime_report_candles(int idx, const char* sym, bool ok);

// Snapshot reader (used by GET /api/v1/status & POST /api/v1/control reply)
void runtime_get_status(RuntimeStatus& out);

// Live PC Monitor telemetry bridge (POST /api/v1/pc -> ui_consumer_task / GET /api/v1/pc)
uint32_t runtime_set_pc_telemetry(const PcTelemetrySample& sample, unsigned long now_ms);
void     runtime_get_pc_telemetry(PcTelemetryState& out);
uint32_t runtime_pc_telemetry_seq();
bool     runtime_pc_is_online(unsigned long now_ms);

// Human-readable error token for JSON (NULL when FETCH_OK)
const char* fetch_result_name(FetchResult fr);
