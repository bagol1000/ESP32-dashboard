// fb_kit.h - wspólne klocki plakatów. Wszystko respektuje jeden prostokąt przycinania (k_clip).
#pragma once
#include "fb_plakaty.h"
#ifdef __cplusplus
extern "C" {
#endif
#define K_BLU  0x2438E8
#define K_GRY  0xA9B8AF
#define K_WHT  0xFFFFFF
#define K_BLK  0x000000
#define K_BOT  279            // stopka: y = 279..310
typedef struct {
    uint32_t field, shape, prog, cbase, cprog, ink, live;
    uint32_t shut0, shut1, candle, vol;
    uint32_t alert_field, alert_dark, alert_col;
    uint32_t hm_bg[4], hm_ink[4];
} k_pal_t;
typedef struct { uint32_t field, ink, dim, dark, fg_warn; } k_acc_t;
extern k_pal_t K_UP, K_DN;                                 // aktywna paleta motywu (domyślnie neon)
extern k_acc_t K_ACC;
#define K_YEL  (K_ACC.field)
void fb_kit_set_theme(uint8_t theme, uint32_t custom_up, uint32_t custom_down, uint32_t custom_accent);
LV_FONT_DECLARE(fb_anton_300) LV_FONT_DECLARE(fb_anton_182) LV_FONT_DECLARE(fb_anton_156) LV_FONT_DECLARE(fb_anton_116)
LV_FONT_DECLARE(fb_anton_84) LV_FONT_DECLARE(fb_anton_72) LV_FONT_DECLARE(fb_anton_64) LV_FONT_DECLARE(fb_anton_50) LV_FONT_DECLARE(fb_anton_46)
LV_FONT_DECLARE(fb_anton_38) LV_FONT_DECLARE(fb_anton_30) LV_FONT_DECLARE(fb_anton_24) LV_FONT_DECLARE(fb_archivo_19) LV_FONT_DECLARE(fb_archivo_24)

void k_clip(int x, int y, int w, int h);                   // ustaw przycinanie
void k_noclip(void);
void k_fill(int x, int y, int w, int h, uint32_t c);
int  k_txt(const lv_font_t *f, const char *s, int x, int base, int ls, uint32_t c);      // do lewej, zwraca koniec
void k_txr(const lv_font_t *f, const char *s, int xr, int base, int ls, uint32_t c);     // do prawej
void k_txc(const lv_font_t *f, const char *s, int xc, int base, int ls, uint32_t c);     // wyśrodkowany
int  k_cap(const lv_font_t *f);                            // wysokość wersalika w px
const lv_font_t *k_fit(const char *s, int ls, int max, const lv_font_t *const *f, int n);   // pierwszy font, który się mieści
const char *k_num(char *o, size_t cap, const char *s);     // '-' -> U+2212
void k_tri(int cx, int y, int hw, int h, bool down, uint32_t c);
void k_impact(int x, int base, int n, uint32_t on, uint32_t off);
void k_footer(const fb_meta_t *m, const char *title);      // title == NULL: tylko tło, zegar i status
void k_dot(int x, int y, uint32_t ms, uint32_t c, uint32_t bg);   // pulsująca kropka
void k_footer_tick(uint32_t ms);
const char *k_status(fb_status_t s, uint32_t *c);
void k_tape(const lv_font_t *f, const char *s, int y, int h, int base, uint32_t fg, uint32_t bg);  // przygotuj taśmę
void k_tape_tick(uint32_t ms, int px_s);
extern fb_t k_strip;                                       // bufor pomocniczy (taśma albo cyfry VIX)
#ifdef __cplusplus
}
#endif
