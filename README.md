# ESP32-S3 Financial Dashboard

A real-time financial dashboard running on an ESP32-S3 with a 3.16" LCD, shown in **landscape (820 × 320)**.
Displays stock and crypto prices with sparklines, 5-minute **candlestick charts**, macro indicators,
an economic calendar and NASDAQ movers — all fetched live over WiFi.

## Hardware

| Component | Spec |
|---|---|
| MCU | ESP32-S3 (16 MB flash, 8 MB OPI PSRAM) |
| Display | Waveshare ST7701 3.16" RGB, physically 320 × 820 portrait |
| UI | LVGL v8.3, rendered as 820 × 320 landscape and rotated in software |

## Screens

| # | Screen | Content | Data source |
|---|---|---|---|
| 1 | **Watchlist** | 4×2 tiles: price, change %, intraday sparkline | Binance (BTC), Finnhub (stocks), candles below |
| 2 | **Macro** | VIX with zone bar, crypto Fear & Greed half gauge | Yahoo Finance, alternative.me |
| 3 | **Economic Calendar** | Time / event / prev / est / act table | Finnhub |
| 4 | **NASDAQ Movers** | Top 3 gainers / losers with bars | Finnhub (50-stock pool) |
| 5 | **Candles** | 5-min candles + volume, OHLC panel; cycles through all 8 watchlist tickers (5 s each) | Binance klines (BTC), Yahoo chart (stocks) |

Screens fade every 15 s (the candle screen stays until every ticker was shown). The calendar is skipped
quickly when there are no events.

Style: pure black background, Montserrat Light numbers with dimmed cents, letter-spaced caps labels,
hairline dividers, neon green `#00E07A` / red `#FF4757`.

## Architecture

```
Core 0:  task_data   — prices 60 s, stocks burst (Finnhub, 1.1 s spacing), candles every 2 min
                       (fetched inside the Finnhub gaps), macro 1 h, calendar 2 min
         task_wifi   — monitors WiFi, reconnects
Core 1:  LVGL port   — lv_timer_handler(); flush rotates 820x320 -> 320x820 into the back
                       panel framebuffer and swaps on VSYNC (double buffered, no flicker)
         ui_consumer — drains the data queue, updates widgets, rotates screens, logs [PERF]
```

Key files: `widget_candles.*` (custom-draw candlestick chart), `widget_sparkline.*` (canvas sparkline),
`fetch_candles.*` (OHLCV fetch + mutex-guarded cache), `ui_common.*` (header, navigation, helpers),
`ui_theme.h` (fonts), `display_config.h` (resolution + rotation).

## Setup

1. Copy `secrets.h.example` → `secrets.h` and fill in WiFi + `FINNHUB_API_KEY` (free at finnhub.io).
2. Board-specific files from the Waveshare package must be present: `user_config.h`, `lvgl_port.h`,
   `lvgl_port.c` (landscape version — the original is in `backup/`), `lcd_bl_pwm_bsp.*`, `src/`.
3. LVGL 8.3.11 + ArduinoJson 7 in the Arduino libraries folder. In `libraries/lv_conf.h` the LVGL
   memory pool must be in PSRAM:
   ```c
   #define LV_MEM_SIZE (256U * 1024U)
   #define LV_MEM_POOL_INCLUDE <esp32-hal-psram.h>
   #define LV_MEM_POOL_ALLOC   ps_malloc
   ```
4. Arduino IDE → Tools: **ESP32S3 Dev Module**, USB CDC On Boot **Enabled**, Flash Mode **QIO 80MHz**,
   Flash Size **16MB**, Partition Scheme **Huge APP (3MB No OTA/1MB SPIFFS)**, PSRAM **OPI PSRAM**.
   Upload.

### Options (`config.h`, `display_config.h`)

- `DISPLAY_ROTATION` 90 / 270 — flip if the image is upside down for your mounting.
- `USER_WL` / `USER_WL_STOCKS` — watchlist tickers (also the candle screen tickers).
- `CHART_TICKER_DWELL_MS`, `FETCH_CANDLES_MS`, `CANDLE_MAX` — candle screen timing / depth.

### Fonts

`font_*.c` are generated from Montserrat (SIL OFL) by `tools/gen_fonts.py` (Python + Pillow):

```
python -I tools/gen_fonts.py <folder with Montserrat-Regular.ttf and Montserrat-Light.ttf>
```

`font_light_*` contain only ` 0123456789.,%+-$` — don't use them for letters.

### Tests

`node tests/host/math.test.mjs` checks the rotation mapping and price→pixel scaling used on the device.

## Serial log

Every 10 s: `[PERF] fps=… avg_frame=…ms | … heap=…KB psram=…KB`. Candle fetches log
`[Candles] BTC 64 candles, last=…`.

## License

Personal / educational project. Not affiliated with any data provider. Montserrat font: SIL Open Font License 1.1.
