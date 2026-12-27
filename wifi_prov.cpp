#include <Arduino.h>
#include <WiFi.h>
#include <DNSServer.h>
#include <cstdio>
#include <cstring>
#include "wifi_prov.h"
#include "net_config.h"
#include "config.h"

static DNSServer s_dns;
static bool      s_ap_active = false;
static char      s_ap_ssid[24] = "";

void wifi_prov_ap_ssid(char* out, size_t sz) {
    if (!out || sz == 0) return;
    if (!s_ap_ssid[0]) {
        char mac4[8];
        net_config_mac4(mac4, sizeof(mac4));
        snprintf(s_ap_ssid, sizeof(s_ap_ssid), "Finboard-%s", mac4);
    }
    strncpy(out, s_ap_ssid, sz - 1);
    out[sz - 1] = '\0';
}

void wifi_prov_start_ap() {
    if (s_ap_active) return;
    char ssid[24];
    wifi_prov_ap_ssid(ssid, sizeof(ssid));

    WiFi.mode(WIFI_AP_STA);
    WiFi.softAP(ssid);   // Open setup hotspot at 192.168.4.1
    delay(100);
    s_dns.start(53, "*", WiFi.softAPIP());
    s_ap_active = true;
    if (DBG) Serial.printf("[WiFiProv] SoftAP started: SSID=%s IP=%s\n", ssid, WiFi.softAPIP().toString().c_str());
}

void wifi_prov_stop_ap() {
    if (!s_ap_active) return;
    s_dns.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
    s_ap_active = false;
    if (DBG) Serial.println("[WiFiProv] SoftAP stopped");
}

bool wifi_prov_is_ap_active() {
    return s_ap_active;
}

void wifi_prov_tick() {
    if (s_ap_active) s_dns.processNextRequest();
}

int wifi_prov_scan(WifiNetInfo* out, int max_n) {
    if (!out || max_n <= 0) return 0;
    const int n = WiFi.scanNetworks(false, false, false, 200);
    if (n <= 0) {
        WiFi.scanDelete();
        return 0;
    }

    int count = 0;
    for (int i = 0; i < n; i++) {
        String s = WiFi.SSID(i);
        if (s.length() == 0 || s.length() >= 33) continue;
        const int16_t rssi = (int16_t)WiFi.RSSI(i);
        const bool is_open = (WiFi.encryptionType(i) == WIFI_AUTH_OPEN);

        // Deduplicate by SSID, keeping strongest signal
        int dup = -1;
        for (int j = 0; j < count; j++) {
            if (strcmp(out[j].ssid, s.c_str()) == 0) { dup = j; break; }
        }
        if (dup >= 0) {
            if (rssi > out[dup].rssi) {
                out[dup].rssi = rssi;
                out[dup].open = is_open;
            }
            continue;
        }
        if (count < max_n) {
            strncpy(out[count].ssid, s.c_str(), sizeof(out[count].ssid) - 1);
            out[count].ssid[sizeof(out[count].ssid) - 1] = '\0';
            out[count].rssi = rssi;
            out[count].open = is_open;
            count++;
        }
    }
    WiFi.scanDelete();

    // Sort by strongest RSSI first
    for (int i = 1; i < count; i++) {
        WifiNetInfo key = out[i];
        int j = i - 1;
        while (j >= 0 && out[j].rssi < key.rssi) {
            out[j + 1] = out[j];
            j--;
        }
        out[j + 1] = key;
    }
    return count;
}

static const char PORTAL_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="pl"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Finboard — Konfiguracja Wi-Fi</title>
<style>
body{margin:0;background:#0b0b0f;color:#f6f5fa;font-family:-apple-system,BlinkMacSystemFont,sans-serif;padding:24px;display:flex;justify-content:center}
.card{width:100%;max-width:400px;background:#161820;border:1px solid #262936;border-radius:24px;padding:22px;box-sizing:border-box}
h1{margin:0 0 6px;font-size:24px}p{margin:0 0 18px;color:#a4a2b3;font-size:14px;line-height:1.4}
label{display:block;font-size:13px;color:#b1aebf;margin:12px 0 6px}
input,select,button{width:100%;box-sizing:border-box;height:46px;border-radius:14px;font-size:15px;padding:0 14px;border:1px solid #2b2f3e;background:#0f1117;color:#f6f5fa}
button{margin-top:16px;background:#f6f5fa;color:#0b0a11;font-weight:600;border:0;cursor:pointer}
button.sec{background:#232634;color:#f6f5fa;margin-top:8px}
#st{margin-top:14px;font-size:14px;color:#4fe6bc;min-height:20px}
</style></head><body><div class="card">
<h1>Finboard Wi-Fi</h1>
<p>Wybierz swoją sieć Wi-Fi (2,4 GHz) i wpisz hasło. Po zapisaniu urządzenie uruchomi się ponownie.</p>
<label for="nets">Dostępne sieci</label>
<select id="nets"><option value="">Skanowanie sieci...</option></select>
<label for="ssid">Nazwa sieci (SSID)</label>
<input id="ssid" maxlength="32" placeholder="np. MojeWiFi">
<label for="pass">Hasło Wi-Fi</label>
<input id="pass" type="password" maxlength="64" placeholder="Zostaw puste jeśli sieć otwarta">
<button onclick="save()">Połącz z Wi-Fi</button>
<button class="sec" onclick="scan()">Odśwież listę sieci</button>
<div id="st"></div></div>
<script>
const sel=document.getElementById('nets'),ssid=document.getElementById('ssid'),pass=document.getElementById('pass'),st=document.getElementById('st');
sel.onchange=()=>{if(sel.value)ssid.value=sel.value};
async function scan(){
  st.textContent='Szukam sieci...';
  try{
    const r=await fetch('/api/v1/wifi/scan');const d=await r.json();
    sel.innerHTML='<option value="">— wybierz sieć —</option>';
    (d.networks||[]).forEach(n=>{const o=document.createElement('option');o.value=n.ssid;o.textContent=n.ssid+(n.open?' (otwarta)':'');sel.appendChild(o)});
    st.textContent='Znaleziono '+(d.networks||[]).length+' sieci.';
  }catch(e){st.textContent='Nie udało się zeskanować sieci.'}
}
async function save(){
  if(!ssid.value.trim()){st.textContent='Podaj nazwę sieci.';return;}
  st.textContent='Zapisywanie...';
  try{
    const r=await fetch('/api/v1/wifi/connect',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({ssid:ssid.value.trim(),password:pass.value})});
    const d=await r.json();
    if(r.ok){st.textContent='Zapisano! Finboard uruchamia się ponownie i łączy z '+ssid.value.trim()+'.';}
    else{st.textContent=d.error||'Błąd zapisu.';}
  }catch(e){st.textContent='Błąd połączenia z urządzeniem.';}
}
scan();
</script></body></html>)HTML";

const char* wifi_prov_portal_html() {
    return PORTAL_HTML;
}
