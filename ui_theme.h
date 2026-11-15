#pragma once
// Fonts and typography roles for the "Hybrid A+C" theme.
#include "lvgl.h"
#include "config.h"

#ifdef __cplusplus
extern "C" {
#endif
extern const lv_font_t font_reg_12;    // caps labels, axis, time labels
extern const lv_font_t font_reg_14;    // header, table rows
extern const lv_font_t font_reg_16;    // values, change %
extern const lv_font_t font_reg_20;    // movers symbols
extern const lv_font_t font_light_20;  // cents, movers %   (digits + $.,%+- only)
extern const lv_font_t font_light_24;  // watchlist prices  (digits + $.,%+- only)
extern const lv_font_t font_light_44;  // chart price, F&G  (digits + $.,%+- only)
extern const lv_font_t font_light_64;  // VIX               (digits + $.,%+- only)
#ifdef __cplusplus
}
#endif

#define FONT_LABEL   (&font_reg_12)
#define FONT_HEADER  (&font_reg_14)
#define FONT_VALUE   (&font_reg_16)
#define LABEL_LETTER_SPACE 2
