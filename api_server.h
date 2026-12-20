#pragma once

// Local HTTP/JSON API for a companion app (same WiFi network), announced over mDNS as
// http://finboard.local. All settings live in app_config; this module only translates JSON.
//
//   GET  /api/v1/info      device name, firmware, IP, uptime, free memory
//   GET  /api/v1/config    current settings + the allowed option values
//   POST /api/v1/config    partial update (only the keys that are sent change)
//   GET  /api/v1/status    live screen, rotation/standby state, quotes & fetch errors
//   POST /api/v1/control   live remote (next/prev/goto/pause/resume/pin/unpin/refresh/standby/brightness)
//   POST /api/v1/restart   reboot
//
// Optional protection: define API_TOKEN in secrets.h and send it as the X-Api-Key header.

#define API_PORT        80
#define API_MDNS_NAME   "finboard"
#define FIRMWARE_NAME   "ESP32-S3 Financial Dashboard"
#define FIRMWARE_VER    "6.5"

void api_server_init();   // starts the "api" task (core 0); the server comes up once WiFi is connected
