#pragma once
#include <stdint.h>

// Live PC telemetry snapshot pushed by the Windows/desktop companion agent via POST /api/v1/pc.
// Any missing/unavailable sensor is represented by NAN (rendered as "--", never 0 or fabricated).

#define PC_HIST_LEN      60
#define PC_NET_BARS      10
#define PC_OFFLINE_MS    5000UL
#define PC_NAME_LEN      24

struct PcTelemetrySample {
    char  pc_name[PC_NAME_LEN];   // optional rig name from agent
    char  cpu_name[PC_NAME_LEN];  // e.g. "R7 7800X3D"
    char  gpu_name[PC_NAME_LEN];  // e.g. "RTX 4080"
    float cpu_load;               // 0..100 or NAN
    float cpu_temp;               // °C or NAN
    float cpu_ghz;                // GHz or NAN
    float gpu_load;               // 0..100 or NAN
    float gpu_temp;               // °C or NAN
    float vram_used_gb;           // GB or NAN
    float vram_total_gb;          // GB or NAN
    float ram_used_gb;            // GB or NAN
    float ram_total_gb;           // GB or NAN
    float ram_pct;                // 0..100 or NAN (derived if used+total given)
    float net_down_mbs;           // MB/s or NAN
    float net_up_mbs;             // MB/s or NAN
    float ping_ms;                // ms or NAN
};

struct PcTelemetryState {
    bool              has_data;
    unsigned long     last_rx_ms;
    uint32_t          seq;
    PcTelemetrySample cur;
    // Chronological ring buffers (index 0 = oldest, count-1 = newest)
    float             cpu_hist[PC_HIST_LEN];
    uint8_t           cpu_hist_n;
    float             gpu_hist[PC_HIST_LEN];
    uint8_t           gpu_hist_n;
    float             net_dn_hist[PC_NET_BARS];
    float             net_up_hist[PC_NET_BARS];
    uint8_t           net_hist_n;
};
