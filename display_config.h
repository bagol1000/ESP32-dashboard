#pragma once
// Display geometry shared by C (lvgl_port.c) and C++ code.
// The panel is physically 320x820 (portrait). The UI is rendered as landscape
// 820x320 and rotated in lvgl_port.c (flush callback).
// DISPLAY_ROTATION: 90 or 270 - flip it if the image is upside down for your mount.

#define SCREEN_WIDTH      820
#define SCREEN_HEIGHT     320
#define DISPLAY_ROTATION  90

#ifdef __cplusplus
extern "C" {
#endif
// Frames rendered and total render+flush milliseconds since the last call (resets counters).
void lvgl_port_perf_take(unsigned long* frames, unsigned long* busy_ms);
#ifdef __cplusplus
}
#endif
