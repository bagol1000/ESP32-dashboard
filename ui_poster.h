#pragma once
#include <stdint.h>
#include <time.h>
#include "config.h"
#include "app_config.h"
#include "fb_plakaty.h"
#include "fb_poster.h"
#include "screen_calendar.h"
#include "screen_earnings.h"
#include "screen_news.h"

// Poster UI controller: owns a dedicated LVGL screen + single adaptive LVGL timer.
// fb_init() is called lazily once on the first entry into poster mode.
// All functions assume example_lvgl_lock() is already held.

int  ui_poster_watchlist_visible_count();
bool ui_poster_is_screen_supported(ScreenIndex idx);
bool ui_poster_is_active();
bool ui_poster_take_resync_needed();

// Leaves the poster screen: pauses the poster timer, releases auxiliary buffers
// (fb_plakat_end + poster_end), and restores standard chrome.
void ui_poster_leave();

void ui_poster_apply_theme();
void ui_poster_reset_timer();
void ui_poster_set_timer_paused(bool paused);
void ui_poster_set_rotation_active(bool rot_active, uint32_t slot_ms);

// ---- Screens ----

// Watchlist: 2..8 tiles -> fb_watch(); 1 tile -> poster_hero().
void ui_poster_show_watchlist(const AssetData* wl_cache, const bool* series_valid,
                              const AssetData* nasdaq_cache, int nasdaq_count,
                              CandleSeries& scratch, fb_status_t status,
                              uint32_t slot_ms, bool rot_active, bool reset_progress);

// Fast in-place price tick update for 2..8 tile Watchlist (rate-limited >= 500 ms per slot).
// Skips redraw if formatted price & % are unchanged. Sets *flashed=true when fb_watch_price() ran.
// Returns false when a full redraw is required (Hero 1x1 change or first quote for a loading slot).
bool ui_poster_watchlist_price(int idx, const AssetData& quote, unsigned long now_ms,
                               bool* flashed = NULL);

// Returns true if the quote's formatted price/% differs from what Poster Candles currently shows.
bool ui_poster_candles_quote_changed(const AssetData& quote);

void ui_poster_show_macro(const MacroData& m, fb_status_t status,
                          uint32_t slot_ms, bool rot_active, bool reset_progress);

// Returns the number of displayed events (0 when empty/loading/failed).
int  ui_poster_show_calendar(const CalendarEvent* events, int count, CalendarState state,
                             fb_status_t status, uint32_t slot_ms, bool rot_active,
                             bool reset_progress, bool alert_red = false);

void ui_poster_show_movers(const AssetData* nasdaq_cache, int count, const AssetData& ndx_index,
                           fb_status_t status, uint32_t slot_ms, bool rot_active,
                           bool reset_progress);

void ui_poster_show_heatmap(const AssetData* nasdaq_cache, int count, const AssetData& ndx_index,
                            fb_status_t status, uint32_t slot_ms, bool rot_active,
                            bool reset_progress);

void ui_poster_show_candles(int wl_idx, const CandleSeries& s, const AssetData* quote,
                            fb_status_t status, uint32_t dwell_ms, bool stepping_active,
                            bool reset_progress);

void ui_poster_show_pulse(const AssetData* pulse_cache, fb_status_t status,
                          uint32_t slot_ms, bool rot_active, bool reset_progress);

void ui_poster_show_earnings(const EarningsEvent* events, int count, EarnLoadState state,
                             int horizon_days, fb_status_t status, uint32_t slot_ms,
                             bool rot_active, bool reset_progress);

void ui_poster_show_portfolio(const AppSettings& cfg, const AssetData* prices,
                              fb_status_t status, uint32_t slot_ms,
                              bool rot_active, bool reset_progress);

void ui_poster_show_news(const NewsItem* items, int count, int max_show, NewsLoadState state,
                         fb_status_t status, uint32_t slot_ms,
                         bool rot_active, bool reset_progress);

// ---- Overlays ----

void     ui_poster_show_message(const char* text, uint32_t duration_sec);
void     ui_poster_show_pomodoro(const char* label, uint32_t total_sec, uint32_t remaining_sec, bool running);
void     ui_poster_show_alert(const char* symbol, float change_pct, float price,
                              const char* currency, uint32_t duration_sec);
void     ui_poster_show_macro_alert(const char* title, const char* countdown,
                                    const char* detail, uint32_t duration_sec);
bool     ui_poster_overlay_is_active();
bool     ui_poster_overlay_take_expired();
uint32_t ui_poster_overlay_remaining_sec();

// ---- Night Ambient Clock ----
void ui_poster_show_night(const AssetData* wl_cache, bool preview);
bool ui_poster_night_is_active();
bool ui_poster_night_quote_changed(int wl_idx, const AssetData& quote);
