#pragma once
// Fonts and typography roles.
// Small text is SemiBold / Medium and at least 14 px: on this panel thin (1 px) horizontal
// strokes shimmer and grey text gets hard to read, so nothing small is drawn in Regular/Light.
#include "lvgl.h"
#include "config.h"

#ifdef __cplusplus
extern "C" {
#endif
extern const lv_font_t font_semi_14;   // caps labels, axis, time labels, status
extern const lv_font_t font_med_16;    // header clock, table rows, change %
extern const lv_font_t font_med_18;    // values, messages
extern const lv_font_t font_med_22;    // movers symbols, headlines
extern const lv_font_t font_med_26;    // prominent empty-state / status titles
extern const lv_font_t font_reg_22;    // cents, movers %   (Medium, digits + $.,%+- only)
extern const lv_font_t font_reg_28;    // watchlist prices  (Medium, digits + $.,%+- only)
extern const lv_font_t font_light_44;  // chart price, F&G  (Medium, digits + $.,%+- only)
extern const lv_font_t font_light_64;  // VIX, pomodoro     (Medium, digits + $.,%+- only)
#ifdef __cplusplus
}
#endif

#define FONT_LABEL   (&font_semi_14)
#define FONT_HEADER  (&font_med_16)
#define FONT_VALUE   (&font_med_18)
#define LABEL_LETTER_SPACE 1

// Horizontal hairlines are 2 px thick: a 1 px line sits on a single panel column and flickers.
#define HAIRLINE_H   2
