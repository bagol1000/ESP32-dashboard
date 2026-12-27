#pragma once
// Wi-Fi provisioning (SoftAP captive portal for first-boot setup) + LAN Wi-Fi scanning.
#include <stddef.h>
#include <stdint.h>

#define WIFI_SCAN_MAX 15

struct WifiNetInfo {
    char    ssid[33];
    int16_t rssi;
    bool    open;
};

void wifi_prov_start_ap();
void wifi_prov_stop_ap();
bool wifi_prov_is_ap_active();
void wifi_prov_ap_ssid(char* out, size_t sz);
void wifi_prov_tick();   // services DNS captive portal when SoftAP is active

// Scans nearby 2.4 GHz networks (deduplicated by strongest RSSI, sorted descending).
int  wifi_prov_scan(WifiNetInfo* out, int max_n);

// Returns a lightweight mobile-friendly Polish HTML setup page for 192.168.4.1.
const char* wifi_prov_portal_html();
