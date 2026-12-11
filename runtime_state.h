#pragma once
#include <stdint.h>
#include "config.h"
#include "app_config.h"

// Thread-safe bridge between Core 0 (task_api, task_data) and Core 1 (ui_consumer_task).
// Uses its own lightweight mutex and command queue so HTTP status/control requests never
// block on lvgl_mux or stall rendering.

enum ControlAction : uint8_t {
    CTRL_NONE    = 0,
    CTRL_NEXT    = 1,
    CTRL_PREV    = 2,
    CTRL_GOTO    = 3,
    CTRL_PAUSE   = 4,
    CTRL_RESUME  = 5,
    CTRL_PIN     = 6,
    CTRL_UNPIN   = 7,
    CTRL_REFRESH = 8,
    CTRL_STANDBY = 9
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
    uint8_t      brightness_live;    // 0..255
    uint16_t     dwell_remaining_sec;
    char         chart_symbol[WL_SYMBOL_LEN];
    char         header_status[24];
    bool         wifi_connected;
    bool         loading_watchlist;
    bool         loading_movers;
    uint8_t      wl_count;
    WlSlotStatus wl[WL_MAX];
};

void runtime_state_init();
void runtime_state_reset_watchlist(const AppSettings& cfg);

// Remote control channel (Core 0 -> Core 1 / task_data)
bool runtime_send_control(const ControlCmd& cmd);
bool runtime_poll_control(ControlCmd& out);
void runtime_request_refresh();
bool runtime_take_refresh_request();

// Live backlight update without touching NVS (safe from Core 0 or Core 1)
void runtime_apply_live_brightness(uint8_t v, bool clear_standby);
bool runtime_take_standby_cleared();

// Status writers (fast mutex, never contend with lvgl_mux)
void runtime_set_ui_state(ScreenIndex scr, bool auto_rotate, bool paused, int8_t pinned,
                          bool standby, uint16_t dwell_rem, const char* chart_sym,
                          const char* hdr_status, bool wifi_on);
void runtime_set_loading(bool watchlist, bool movers);
void runtime_report_quote(int idx, const char* sym, const AssetData* d, FetchResult fr, unsigned long now_ms);
void runtime_report_candles(int idx, const char* sym, bool ok);

// Snapshot reader (used by GET /api/v1/status & POST /api/v1/control reply)
void runtime_get_status(RuntimeStatus& out);

// Human-readable error token for JSON (NULL when FETCH_OK)
const char* fetch_result_name(FetchResult fr);
