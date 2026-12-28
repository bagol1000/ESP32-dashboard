#pragma once
// Fonts and typography roles.
// Small text is SemiBold / Bold and at least 14 px: on ST7701 thin (1 px) horizontal
// strokes shimmer, so nothing small is drawn in Regular/Light.
#include "lvgl.h"
#include "config.h"

#ifdef __cplusplus
extern "C" {
#endif
// Standard Redesign Inter Tight fonts (4-bpp RLE compressed, tabular 0-9, Polish diacritics on *_pl)
extern const lv_font_t it_sb_20_num;   // 20 px SB  digits + $%+,-.−—
extern const lv_font_t it_sb_24_pl;    // 24 px SB  ASCII + PL + ·—−
extern const lv_font_t it_sb_28_pl;    // 28 px SB  ASCII + PL + ·—−
extern const lv_font_t it_sb_32_pl;    // 32 px SB  ASCII + PL + ·—−
extern const lv_font_t it_b_36_pl;     // 36 px B   ASCII + PL + ·—−
extern const lv_font_t it_sb_36_num;   // 36 px SB  digits + $%+,-.−—
extern const lv_font_t it_sb_44_num;   // 44 px SB  digits + $%+,-.−—
extern const lv_font_t it_sb_54_caps;  // 54 px SB  A-Z + digits + $%+,-.−—
extern const lv_font_t it_b_64_pl;     // 64 px B   ASCII + PL + ·—− (Komunikat)
extern const lv_font_t it_sb_84_num;   // 84 px SB  digits + $%+,-.−—
extern const lv_font_t it_b_88_caps;   // 88 px B   A-Z + digits + . - (Alert ticker)
extern const lv_font_t it_sb_108_num;  // 108 px SB digits + $%+,-.−— (VIX, Hero 1x1)
extern const lv_font_t it_b_154_num;   // 154 px B  digits + %+,-.−   (Alert %)
extern const lv_font_t it_b_168_num;   // 168 px B  0-9 :             (Night Clock, Macro Alert)
extern const lv_font_t it_sb_196_num;  // 196 px SB 0-9 :             (Pomodoro)
// PC Monitor dedicated Inter Tight tabular fonts (pc-monitor-820x320.html)
extern const lv_font_t pc_sb_18;       // 18 px 600 ASCII + ° ↑ ↓
extern const lv_font_t pc_eb_18;       // 18 px 800 ASCII + ° ↑ ↓
extern const lv_font_t pc_eb_24;       // 24 px 800 ASCII + ° ↑ ↓
extern const lv_font_t pc_eb_28;       // 28 px 800 ASCII + ° ↑ ↓
extern const lv_font_t pc_eb_40;       // 40 px 800 ASCII + ° ↑ ↓
extern const lv_font_t pc_eb_60;       // 60 px 800 0-9 -
#ifdef __cplusplus
}
#endif

// Legacy role aliases mapped to Inter Tight so legacy Montserrat font_*.c are garbage-collected
#define FONT_LABEL   (&it_sb_24_pl)
#define FONT_HEADER  (&it_sb_24_pl)
#define FONT_VALUE   (&it_sb_24_pl)
#define LABEL_LETTER_SPACE 1

// Inter Tight Standard roles
#define STD_FONT_20N   (&it_sb_20_num)
#define STD_FONT_24    (&it_sb_24_pl)
#define STD_FONT_28    (&it_sb_28_pl)
#define STD_FONT_32    (&it_sb_32_pl)
#define STD_FONT_36B   (&it_b_36_pl)
#define STD_FONT_36N   (&it_sb_36_num)
#define STD_FONT_44N   (&it_sb_44_num)
#define STD_FONT_54    (&it_sb_54_caps)
#define STD_FONT_64B   (&it_b_64_pl)
#define STD_FONT_84N   (&it_sb_84_num)
#define STD_FONT_88C   (&it_b_88_caps)
#define STD_FONT_108N  (&it_sb_108_num)
#define STD_FONT_154N  (&it_b_154_num)
#define STD_FONT_168N  (&it_b_168_num)
#define STD_FONT_196N  (&it_sb_196_num)

// Horizontal hairlines are 2 px thick: a 1 px line sits on a single panel column and flickers.
#define HAIRLINE_H   2
