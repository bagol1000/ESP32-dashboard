#pragma once
// Display geometry shared by C (lvgl_port.c) and C++ code.
// The panel is physically 320x820 (portrait). The UI is rendered as landscape
// 820x320 and rotated in lvgl_port.c (flush callback).
// DISPLAY_ROTATION: 90 or 270 - flip it if the image is upside down for your mount.

#define SCREEN_WIDTH      820
#define SCREEN_HEIGHT     320
#define DISPLAY_ROTATION  90

// Pixel clock and bounce-buffer tuning (vendor default: 18 MHz, 10 lines).
// On this board only LCD_BOUNCE_LINES = 10 avoids both sideways jitter (5 or 20 lines) and
// HTTPS/TLS jumps (0 lines). 11.5 MHz (~33.1 Hz) stays comfortably above VCOM flicker
// while giving 336 us per buffer (~1.6x vendor headroom); keeping px 0..8 pure black
// (page indicators raised to y = 307..310) hides the start-of-buffer edge completely.
#define LCD_PCLK_HZ          11500000
#define LCD_BOUNCE_LINES     10
#define LCD_PCLK_ACTIVE_NEG  0

#ifdef __cplusplus
extern "C" {
#endif
// Frames rendered and total render+flush milliseconds since the last call (resets counters).
void lvgl_port_perf_take(unsigned long* frames, unsigned long* busy_ms);
// Resynchronises the RGB GDMA channel at the next VSYNC (recovers from startup/WiFi FIFO slips).
void lvgl_port_rgb_restart(void);
#ifdef __cplusplus
}
#endif
