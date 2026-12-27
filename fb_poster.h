#pragma once
#include "fb_core.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    const char *hhmm, *date, *ticker, *price, *cur, *pct;   // pct bez znaku %, np. "+2.91" albo "-1.35"
    const char *status, *page;                              // "LIVE", "1/6"
    const float *spark; int n;                              // 0..1, od najstarszego
    const char *tape;                                       // "BTC 97,412.50 +1.84%   /   ..."
} hero_t;
void poster_hero(const hero_t *d);
void poster_hero_tick(uint32_t ms, uint32_t slot_ms);       // ms od wejścia na ekran, slot_ms = czas ekranu
typedef struct { const char *ticker, *pct, *price, *hhmm; } alert_t;  // pct np. "-8.4%"
void poster_alert(const alert_t *d);
void poster_alert_tick(uint32_t ms, uint32_t total_ms);
void poster_end(void);                                      // zwolnij bufory pomocnicze przy wyjściu z ekranu
#ifdef __cplusplus
}
#endif
