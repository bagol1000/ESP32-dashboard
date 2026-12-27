#pragma once
// Real HTTPS/HTTP OTA firmware update manager with streaming SHA-256 verification
// and ESP-IDF automatic boot rollback protection.
#include <stdint.h>
#include <stddef.h>

enum OtaState : uint8_t {
    OTA_IDLE        = 0,
    OTA_CHECKING    = 1,
    OTA_DOWNLOADING = 2,
    OTA_VERIFYING   = 3,
    OTA_FLASHING    = 4,
    OTA_DONE        = 5,
    OTA_ERROR       = 6
};

struct OtaStatus {
    OtaState state;
    uint8_t  progress;          // 0..100
    bool     ota_capable;       // true when a second OTA app slot exists (partitions.csv)
    bool     available;         // true when latest_ver > current_ver
    char     current_ver[16];
    char     latest_ver[16];
    char     bin_url[192];
    char     sha256[65];
    char     notes[160];
    char     error[96];
};

// Marks current OTA image valid (cancelling bootloader rollback) and probes next OTA partition.
void ota_manager_init();

bool ota_manager_is_active();
bool ota_manager_is_capable();
void ota_manager_get_status(OtaStatus& out);
const char* ota_state_name(OtaState st);

// Fetches manifest JSON from override_url (or saved/default NVS URL) and populates out.
bool ota_manager_check(const char* override_url, OtaStatus& out);

// Starts background OTA download -> SHA-256 verify -> flash -> reboot task.
// Uses override_url / override_sha256 when provided, otherwise values from last check().
bool ota_manager_start(const char* override_url, const char* override_sha256, char* err, size_t err_sz);
