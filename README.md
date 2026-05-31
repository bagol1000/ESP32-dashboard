# ESP32-S3 Financial Dashboard

A real-time financial dashboard running on an ESP32-S3 with a 3.16" portrait LCD. Displays stock quotes, crypto prices, macro indicators, an economic calendar, and intraday charts — all fetched live over WiFi.

## Hardware

| Component | Spec |
|---|---|
| MCU | ESP32-S3 |
| Display | Waveshare ST7701 3.16" RGB |
| Resolution | 320 × 820 px (portrait) |
| UI library | LVGL v8 |

## Screens

| # | Screen | Data source |
|---|---|---|
| 1 | **Watchlist** | BTC (Binance) + user-selected stocks (Finnhub) |
| 2 | **Macro** | VIX (Yahoo Finance) + Crypto Fear & Greed (alternative.me) |
| 3 | **Economic Calendar** | US high-impact events (Finnhub) |
| 4 | **NASDAQ Movers** | Top 3 gainers / losers from a 50-stock pool (Finnhub) |
| 5 | **Intraday Chart** | 5-min OHLC line chart (Yahoo Finance) |

Screens rotate automatically every 15 seconds (configurable). The calendar screen is skipped if no events are scheduled for the current day.

## Architecture

```
Core 0:  task_data   — fetches prices, macro, calendar, chart every 60s / 1h / 2min / 60s
         task_wifi   — monitors WiFi, reconnects, reports status
Core 1:  LVGL port   — calls lv_timer_handler() at priority 5
         ui_consumer — drains data queue, updates widgets under LVGL lock
```

Data flows from network tasks → FreeRTOS queue → UI consumer → LVGL widgets. The LVGL lock (`example_lvgl_lock` / `example_lvgl_unlock`) guards all widget access.

## APIs used

All free, no paid tier required:

- [Binance](https://api.binance.com) — crypto prices (no key needed)
- [Finnhub](https://finnhub.io) — stock quotes + economic calendar (free key, 60 req/min)
- [Yahoo Finance](https://finance.yahoo.com) — VIX + intraday chart (unofficial, no key)
- [alternative.me](https://alternative.me/crypto/fear-and-greed-index/) — Crypto Fear & Greed Index

## Setup

1. Copy `secrets.h.example` → `secrets.h` and fill in your credentials:

```cpp
#define WIFI_SSID       "your_network"
#define WIFI_PASSWORD   "your_password"
#define FINNHUB_API_KEY "your_key"      // free at finnhub.io
```

2. In `config.h`, adjust the watchlist and chart ticker:

```cpp
#define CHART_TICKER "AAPL"   // intraday chart symbol

static const char USER_WL[USER_WL_COUNT][8] = {
    "BTC", "AMD", "MELI", "META", "AMZN", "TEM", "NVO", "NOW"
};
```

3. Compile and flash with Arduino IDE (ESP32 board package required, LVGL v8, ArduinoJson).

> **Note:** `user_config.h`, `lvgl_port.*`, `lcd_bl_pwm_bsp.*`, and `src/` are board-specific files not included in this repo. They ship with the Waveshare ESP32-S3-LCD-3.16 example package.

## Planned

- **Mobile app** — companion app (Android/iOS) for managing which stocks, crypto, and indices appear on the board. The device will pull its watchlist configuration from the app, removing the need to recompile firmware to change what is displayed.
- Sparkline mini-charts per asset (24h history)
- Commodities: Gold, Silver
- Indices: S&P 500, NASDAQ Composite

## License

Personal / educational project. Not affiliated with any data provider.
