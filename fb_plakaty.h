// fb_plakaty.h - wszystkie ekrany plakatowe poza Hero i Big Mover Alert (te są w fb_poster).
#pragma once
#include "fb_core.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef enum { FBS_LIVE, FBS_PRE, FBS_AFTER, FBS_CLOSED, FBS_DELAYED, FBS_ONLINE, FBS_OFFLINE } fb_status_t;
typedef struct { char clock[6], date[12]; uint8_t page, pages; fb_status_t status; } fb_meta_t;   // "16:42", "TUE 22 DEC"
void fb_plakat_end(void);                                  // zwolnij bufory pomocnicze; wołaj przy wyjściu z każdego ekranu

// ---- 1. WATCHLIST 2..8 walorów (1 walor = poster_hero) ----
typedef enum { FBW_OPEN, FBW_EXT, FBW_SHUT } fbw_sess_t;
typedef struct {
    char sym[9], cur[4], price[12], pct[9];                // pct np. "+2.91" albo "-1.35", bez znaku %
    fbw_sess_t sess;
    uint8_t n;                                             // liczba świec 2..64
    uint8_t o[64], h[64], l[64], c[64];                    // 0..255, znormalizowane do min-max okna
} fbw_item_t;
typedef struct { bool cards; bool candles; } fbw_style_t;  // dwa NIEZALEŻNE ustawienia z aplikacji
void fb_watch(const fb_meta_t *m, const fbw_item_t *it, int n, fbw_style_t st);
void fb_watch_price(int i, const char *price, const char *pct);   // tick ceny: odwrócony blok przez 350 ms
void fb_watch_tick(uint32_t ms, uint32_t slot_ms);

// ---- 2. MACRO ----
typedef struct {
    bool vix_ok, fg_ok, vix_jitter;
    float vix; char vix_chg[20];                           // "-1.2 (-6.8%)"
    int fg, fg_yest, fg_7d;                                // 0..100; yest/7d = -1 gdy brak
} fb_macro_t;
void fb_macro(const fb_meta_t *m, const fb_macro_t *d);
void fb_macro_tick(uint32_t ms, uint32_t slot_ms);

// ---- 3. CALENDAR ----
typedef struct { char day[4], time[6], name[48], fcst[10], prev[10]; uint8_t impact; bool past; } fb_event_t;  // day "" = dziś, impact 2/3
void fb_calendar(const fb_meta_t *m, bool week, const fb_event_t *next, int min_left, bool alert_red, const fb_event_t *rows, int n);  // rows: do 5, bez next, rosnąco
void fb_calendar_left(int min_left);                       // co minutę; 0 = NOW
void fb_calendar_empty(const fb_meta_t *m, const char *l1, const char *l2, const char *sub, const char *foot, bool loading);
void fb_calendar_tick(uint32_t ms, uint32_t slot_ms);

// ---- 4. MOVERS, 5. HEATMAP ----
typedef struct { char sym[7], price[10]; float pct; } fb_stock_t;
typedef struct { int up, down; float index; fb_stock_t gain[3], lose[3]; } fb_movers_t;
void fb_movers(const fb_meta_t *m, const fb_movers_t *d);
void fb_movers_tick(uint32_t ms, uint32_t slot_ms);
void fb_heatmap(const fb_meta_t *m, const fb_stock_t *s, int n, int up, int down, float index);  // malejąco po pct, do 28
void fb_heatmap_tick(uint32_t ms, uint32_t slot_ms);

// ---- 6. CANDLES ----
typedef struct {
    char sym[9], cur[4], tf[5], span[5];                   // "5M", "5H"
    char price[12], pct[10], chg[12];                      // "184.26", "+2.91%", "+5.21"
    char ohlc[4][12], updated[6];
    int rsi;                                               // -1 = ukryj
    bool vol, ema;                                         // opcje z aplikacji
    uint8_t n, idx, count;                                 // świece 2..64, numer waloru od 0, ile walorów (do 8)
    uint16_t o[64], h[64], l[64], c[64], e9[64], e20[64];  // 0..1000 w zakresie min-max okna
    uint8_t v[64];                                         // 0..255
    char hi[12], lo[12], last[9];                          // etykiety H, L i ceny na osi (last maks. 7 znaków)
    struct { uint16_t pos; char s[9]; } y[3];              // etykiety osi ceny, pos 0..1000
    struct { uint8_t i; char s[6]; } x[3];                 // etykiety osi czasu, i = numer świecy
} fb_chart_t;
void fb_candles(const fb_meta_t *m, const fb_chart_t *d);
void fb_candles_tick(uint32_t ms, uint32_t slot_ms);       // slot_ms = czas jednego waloru, domyślnie 5000

// ---- 7. OVERLAYE ----
typedef enum { POMO_FOCUS, POMO_PAUSED, POMO_DONE } fb_pomo_t;
void fb_pomodoro(const char *label, const char *info, fb_pomo_t st, uint32_t left_ms, uint32_t total_ms);
void fb_pomodoro_tick(uint32_t ms, uint32_t left_ms);      // ms = czas od wejścia, left_ms = pozostały czas sesji
void fb_message(const char *utf8, const char *clock, const char *date, uint32_t total_ms);      // total_ms = 0 -> PINNED
void fb_message_tick(uint32_t ms, uint32_t left_ms);

// ---- 8. NIGHT AMBIENT CLOCK ----
typedef struct { char sym[9], price[12], pct[10]; bool up, ok; } fb_night_item_t;
void fb_night(const char *hh, const char *mm, const char *date, const char *window,
              bool preview, const fb_night_item_t *items, int n);
void fb_night_tick(uint32_t ms);

// ---- 9. GLOBAL PULSE (3x2) ----
typedef struct { char cat[10], name[14], val[14], pct[10]; bool up, ok; } fb_pulse_item_t;
void fb_pulse(const fb_meta_t *m, const fb_pulse_item_t *items, int n, bool cards);
void fb_pulse_tick(uint32_t ms, uint32_t slot_ms);

// ---- 10. MACRO DATA PRE-EVENT ALERT OVERLAY ----
void fb_macro_alert(const char *title, const char *countdown, const char *detail, uint32_t total_ms);
void fb_macro_alert_tick(uint32_t ms, uint32_t left_ms);

// ---- 11. EARNINGS CALENDAR ----
typedef struct {
    char sym[10], date_lbl[12], sess[5], eps[12], rev[12], cd[10];
    int  days_away;
} fb_earn_item_t;
void fb_earnings(const fb_meta_t *m, const fb_earn_item_t *items, int n, int horizon_days);
void fb_earnings_empty(const fb_meta_t *m, const char *l1, const char *l2, const char *sub, const char *foot, bool loading);
void fb_earnings_tick(uint32_t ms, uint32_t slot_ms);

// ---- 12. PORTFOLIO P&L ----
typedef struct {
    char sym[10], val[14], pnl_abs[14], pnl_pct[10];
    bool up, ok;
} fb_port_row_t;
typedef struct {
    char total_val[16], total_pnl[16], total_pct[12], day_pnl[16], day_pct[12];
    bool total_up, day_up, has_data;
    int  count;
    fb_port_row_t rows[6];
} fb_port_t;
void fb_portfolio(const fb_meta_t *m, const fb_port_t *d);
void fb_portfolio_empty(const fb_meta_t *m, const char *l1, const char *l2, const char *sub);
void fb_portfolio_tick(uint32_t ms, uint32_t slot_ms);

// ---- 13. MARKET NEWS ----
typedef struct {
    char headline[92], source[20], age[10], cat[10];
} fb_news_item_t;
void fb_news(const fb_meta_t *m, const fb_news_item_t *items, int n);
void fb_news_empty(const fb_meta_t *m, const char *l1, const char *l2, const char *sub, bool loading);
void fb_news_tick(uint32_t ms, uint32_t slot_ms);
#ifdef __cplusplus
}
#endif
