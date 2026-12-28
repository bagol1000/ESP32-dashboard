#include <Arduino.h>
#include <cmath>
#include <cstring>
#include <cstdio>
#include "runtime_state.h"
#include "lcd_bl_pwm_bsp.h"

static SemaphoreHandle_t s_mux = NULL;
static QueueHandle_t     s_cmd_q = NULL;
static RuntimeStatus     s_st;
static OverlayCmd        s_ovl_cmd;
static bool              s_ovl_pending = false;
static volatile bool     s_refresh_req = false;
static volatile bool     s_standby_cleared = false;
static PcTelemetryState  s_pc;

static void pc_reset_sample(PcTelemetrySample& p) {
    memset(&p, 0, sizeof(p));
    p.cpu_load      = NAN;
    p.cpu_temp      = NAN;
    p.cpu_ghz       = NAN;
    p.gpu_load      = NAN;
    p.gpu_temp      = NAN;
    p.vram_used_gb  = NAN;
    p.vram_total_gb = NAN;
    p.ram_used_gb   = NAN;
    p.ram_total_gb  = NAN;
    p.ram_pct       = NAN;
    p.net_down_mbs  = NAN;
    p.net_up_mbs    = NAN;
    p.ping_ms       = NAN;
}

static void push_ring(float* buf, uint8_t& count, uint8_t cap, float val) {
    if (count < cap) {
        buf[count++] = val;
    } else {
        memmove(buf, buf + 1, (size_t)(cap - 1) * sizeof(float));
        buf[cap - 1] = val;
    }
}

void runtime_state_init() {
    if (!s_mux) s_mux = xSemaphoreCreateMutex();
    if (!s_cmd_q) s_cmd_q = xQueueCreate(8, sizeof(ControlCmd));
    memset(&s_st, 0, sizeof(s_st));
    memset(&s_ovl_cmd, 0, sizeof(s_ovl_cmd));
    memset(&s_pc, 0, sizeof(s_pc));
    pc_reset_sample(s_pc.cur);
    s_ovl_pending        = false;
    s_st.pinned_screen   = -1;
    s_st.brightness_live = app_config_get_brightness();
    s_st.auto_rotate     = app_config_get_auto_rotate();
    snprintf(s_st.header_status, sizeof(s_st.header_status), "LOADING");
}

void runtime_state_reset_watchlist(const AppSettings& cfg) {
    if (!s_mux) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_st.wl_count = cfg.wl_count <= WL_MAX ? cfg.wl_count : WL_MAX;
    memset(s_st.wl, 0, sizeof(s_st.wl));
    for (int i = 0; i < s_st.wl_count; i++) {
        strncpy(s_st.wl[i].symbol, cfg.wl[i].symbol, WL_SYMBOL_LEN - 1);
        s_st.wl[i].kind   = cfg.wl[i].kind;
        s_st.wl[i].market = cfg.wl[i].market;
    }
    xSemaphoreGive(s_mux);
}

void runtime_state_sync_watchlist(const AppSettings& cfg, bool interval_changed) {
    if (!s_mux) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    WlSlotStatus prev[WL_MAX];
    const uint8_t prev_cnt = s_st.wl_count <= WL_MAX ? s_st.wl_count : WL_MAX;
    memcpy(prev, s_st.wl, sizeof(prev));

    s_st.wl_count = cfg.wl_count <= WL_MAX ? cfg.wl_count : WL_MAX;
    memset(s_st.wl, 0, sizeof(s_st.wl));
    for (int i = 0; i < s_st.wl_count; i++) {
        int old_i = -1;
        for (int j = 0; j < prev_cnt; j++) {
            if (prev[j].kind == cfg.wl[i].kind &&
                strcmp(prev[j].symbol, cfg.wl[i].symbol) == 0) {
                old_i = j;
                break;
            }
        }
        if (old_i >= 0) {
            s_st.wl[i] = prev[old_i];
            if (interval_changed) s_st.wl[i].candles_ok = false;
        } else {
            strncpy(s_st.wl[i].symbol, cfg.wl[i].symbol, WL_SYMBOL_LEN - 1);
            s_st.wl[i].kind   = cfg.wl[i].kind;
            s_st.wl[i].market = cfg.wl[i].market;
        }
    }
    xSemaphoreGive(s_mux);
}

bool runtime_send_control(const ControlCmd& cmd) {
    if (!s_cmd_q) return false;
    return xQueueSend(s_cmd_q, &cmd, 0) == pdTRUE;
}

bool runtime_poll_control(ControlCmd& out) {
    if (!s_cmd_q) return false;
    return xQueueReceive(s_cmd_q, &out, 0) == pdTRUE;
}

void runtime_send_overlay(const OverlayCmd& cmd) {
    if (!s_mux) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_ovl_cmd     = cmd;
    s_ovl_pending = true;
    xSemaphoreGive(s_mux);
}

bool runtime_take_overlay(OverlayCmd& out) {
    if (!s_mux) return false;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    if (!s_ovl_pending) {
        xSemaphoreGive(s_mux);
        return false;
    }
    out           = s_ovl_cmd;
    s_ovl_pending = false;
    xSemaphoreGive(s_mux);
    return true;
}

void runtime_request_refresh() {
    s_refresh_req = true;
}

bool runtime_take_refresh_request() {
    if (!s_refresh_req) return false;
    s_refresh_req = false;
    return true;
}

void runtime_apply_live_brightness(uint8_t v, bool clear_standby) {
    setUpduty(0xFF - v);
    if (!s_mux) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_st.brightness_live = v;
    if (clear_standby && v > 0 && s_st.standby) {
        s_st.standby = false;
        s_standby_cleared = true;
    }
    xSemaphoreGive(s_mux);
}

bool runtime_take_standby_cleared() {
    if (!s_standby_cleared) return false;
    s_standby_cleared = false;
    return true;
}

void runtime_set_ui_state(ScreenIndex scr, bool auto_rotate, bool paused, int8_t pinned,
                          bool standby, bool night_active, uint16_t dwell_rem, const char* chart_sym,
                          const char* hdr_status, bool wifi_on, uint16_t skipped_mask) {
    if (!s_mux) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_st.current_screen      = (uint8_t)scr;
    s_st.auto_rotate         = auto_rotate;
    s_st.paused              = paused;
    s_st.pinned_screen       = pinned;
    s_st.standby             = standby;
    s_st.night_active        = night_active;
    s_st.dwell_remaining_sec = dwell_rem;
    s_st.wifi_connected      = wifi_on;
    s_st.skipped_mask        = skipped_mask;
    if (chart_sym) {
        strncpy(s_st.chart_symbol, chart_sym, WL_SYMBOL_LEN - 1);
        s_st.chart_symbol[WL_SYMBOL_LEN - 1] = '\0';
    } else {
        s_st.chart_symbol[0] = '\0';
    }
    if (hdr_status) {
        strncpy(s_st.header_status, hdr_status, sizeof(s_st.header_status) - 1);
        s_st.header_status[sizeof(s_st.header_status) - 1] = '\0';
    }
    xSemaphoreGive(s_mux);
}

void runtime_set_loading(bool watchlist, bool movers) {
    if (!s_mux) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_st.loading_watchlist = watchlist;
    s_st.loading_movers    = movers;
    xSemaphoreGive(s_mux);
}

void runtime_report_quote(int idx, const char* sym, const AssetData* d, FetchResult fr, unsigned long now_ms) {
    if (!s_mux || idx < 0 || idx >= WL_MAX) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    if (idx < s_st.wl_count && (!sym || strcmp(s_st.wl[idx].symbol, sym) == 0)) {
        WlSlotStatus& slot = s_st.wl[idx];
        slot.last_err = (uint8_t)fr;
        if (fr == FETCH_OK && d && d->valid) {
            slot.price      = d->price;
            slot.change_pct = d->change_pct;
            slot.has_quote  = true;
            slot.quote_ms   = now_ms;
        }
    }
    xSemaphoreGive(s_mux);
}

void runtime_report_candles(int idx, const char* sym, bool ok) {
    if (!s_mux || idx < 0 || idx >= WL_MAX) return;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    if (idx < s_st.wl_count && (!sym || strcmp(s_st.wl[idx].symbol, sym) == 0)) {
        s_st.wl[idx].candles_ok = ok;
    }
    xSemaphoreGive(s_mux);
}

void runtime_get_status(RuntimeStatus& out) {
    if (!s_mux) { memset(&out, 0, sizeof(out)); out.pinned_screen = -1; return; }
    xSemaphoreTake(s_mux, portMAX_DELAY);
    out = s_st;
    xSemaphoreGive(s_mux);
}

uint32_t runtime_set_pc_telemetry(const PcTelemetrySample& sample, unsigned long now_ms) {
    if (!s_mux) return 0;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    // Reset stale sparklines if PC was offline for > 15 s
    if (s_pc.has_data && (now_ms - s_pc.last_rx_ms) > 15000UL) {
        s_pc.cpu_hist_n = 0;
        s_pc.gpu_hist_n = 0;
        s_pc.net_hist_n = 0;
    }
    s_pc.cur        = sample;
    s_pc.has_data   = true;
    s_pc.last_rx_ms = now_ms;
    s_pc.seq++;
    push_ring(s_pc.cpu_hist, s_pc.cpu_hist_n, PC_HIST_LEN, sample.cpu_load);
    push_ring(s_pc.gpu_hist, s_pc.gpu_hist_n, PC_HIST_LEN, sample.gpu_load);
    uint8_t dn_n = s_pc.net_hist_n;
    uint8_t up_n = s_pc.net_hist_n;
    push_ring(s_pc.net_dn_hist, dn_n, PC_NET_BARS, sample.net_down_mbs);
    push_ring(s_pc.net_up_hist, up_n, PC_NET_BARS, sample.net_up_mbs);
    s_pc.net_hist_n = dn_n;
    const uint32_t seq = s_pc.seq;
    xSemaphoreGive(s_mux);
    return seq;
}

void runtime_get_pc_telemetry(PcTelemetryState& out) {
    if (!s_mux) {
        memset(&out, 0, sizeof(out));
        pc_reset_sample(out.cur);
        return;
    }
    xSemaphoreTake(s_mux, portMAX_DELAY);
    out = s_pc;
    xSemaphoreGive(s_mux);
}

uint32_t runtime_pc_telemetry_seq() {
    if (!s_mux) return 0;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    const uint32_t seq = s_pc.seq;
    xSemaphoreGive(s_mux);
    return seq;
}

bool runtime_pc_is_online(unsigned long now_ms) {
    if (!s_mux) return false;
    xSemaphoreTake(s_mux, portMAX_DELAY);
    const bool on = s_pc.has_data && ((now_ms - s_pc.last_rx_ms) < PC_OFFLINE_MS);
    xSemaphoreGive(s_mux);
    return on;
}

const char* fetch_result_name(FetchResult fr) {
    switch (fr) {
        case FETCH_OK:      return NULL;
        case FETCH_NET_ERR: return "net_err";
        case FETCH_API_ERR: return "api_err";
        case FETCH_JSON_ERR:return "json_err";
        case FETCH_TIMEOUT: return "timeout";
        case FETCH_NO_WIFI: return "no_wifi";
        default:            return "unknown";
    }
}
