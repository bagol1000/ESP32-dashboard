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
| 1 | **Watchlist** | Configurable density (`auto` / `1`..`8`, incl. `1×1` hero), style (`grid` / `cards` with accent bar) & mini-chart type (`sparkline` / `candles`): market dot, tinted `%` pill, tabular Medium price | Binance (crypto), Finnhub (US stocks), Yahoo (`.WA` GPW) |
| 2 | **Macro** | VIX with daily change & 3-zone bar, Fear & Greed half-gauge with active-zone highlight & 7D history | Yahoo Finance, alternative.me |
| 3 | **Economic Calendar** | Today (or upcoming week fallback): highlighted next event with live countdown, impact, forecast, previous | ForexFactory weekly feed |
| 4 | **NASDAQ Movers** | Market breadth bar with live NASDAQ-100 (`^NDX`) % move + Top 3 gainers / losers with tinted `%` pills and animated bars | Finnhub (43-stock pool + US watchlist) + Yahoo (`^NDX`) |
| 5 | **NASDAQ Heatmap** | Finviz-style 7×4 color-coded tile grid (top 28 movers) + breadth summary & live NASDAQ-100 (`^NDX`) % pill | Reuses Finnhub NASDAQ pool cache + Yahoo (`^NDX`) |
| 6 | **Candles** | Candles + toggleable volume + EMA(9) + EMA(20) + RSI(14) pill + timeframe span + nice ticks + H/L callouts, Range Bar & OHLC panel, ticker cycle bar | Binance klines (crypto), Yahoo chart (stocks) |

Screens slide every 15 s (shown by a 2 px header progress bar and capsule page indicators; the candle screen
cycles through every loaded watchlist ticker for `chart.dwell_sec` each before advancing to the next screen). The calendar shows US events with medium or high impact ("2 stars or
more") for the current local day, highlighting the next event with a live countdown; on quiet days without
events today it automatically falls back to upcoming US events later in the week (`US · THIS WEEK`), and
only skips after 6 s when nothing remains for the week.

**Header status** (right side) follows the market of what is on screen:

| Status | Meaning |
|---|---|
| `LIVE` (pulsing dot) | the market is in its regular session and quotes keep arriving |
| `DELAYED` | market open, but no quote for 4 minutes |
| `PRE-MARKET` / `AFTER-HOURS` | US extended hours (04:00-09:30 / 16:00-20:00 New York time) |
| `MARKET CLOSED` | outside trading hours, weekend or exchange holiday |
| `ONLINE` | screens without a trading session (macro, calendar) |
| `OFFLINE` | no WiFi |

Sessions: **US** 09:30-16:00 New York time, **GPW** 09:00-17:05 Warsaw time, crypto 24/7 - each with its
own daylight-saving rules and full-day holidays (`market_hours.cpp`). On the watchlist every tile also
has its own dot (green = open, yellow = pre/after, grey = closed).

Style: pure black background with subtle elevated dark surfaces, pre-mixed opaque tinted pills (no alpha
blending), big tabular numbers with dimmed cents, caps labels, neon green `#00E07A` / red `#FF4757`
(two more themes selectable).

### Display notes

On this panel a horizontal line that is 1 px thick, and thin horizontal strokes of small text, visibly
shimmer. So: dividers and chart grid lines are 2 px, nothing uses fine dash patterns or LVGL alpha blending,
candles sit on a whole-pixel grid, and small text is at least 14 px SemiBold / Medium. In `lvgl_port.c`,
rotation uses a 16×16 internal-SRAM scratch tile transpose (eliminating PSRAM cache thrashing during flush),
pipelined VSYNC swaps, a 16 ms LVGL refresh period, and a 14 MHz pixel clock for bounce-buffer headroom.

## Architecture

```
Core 0:  task_data   - watchlist quotes 60 s, Finnhub burst (1.1 s spacing), candles every 2 min
                       (fetched inside the Finnhub gaps), macro 1 h, calendar 1 h
         task_wifi   - monitors WiFi, reconnects
         task_api    - HTTP/JSON settings API (see below)
Core 1:  LVGL port   - lv_timer_handler(); only changed areas are redrawn (direct mode) and rotated into the back
                       panel framebuffer and swaps on VSYNC (double buffered, no flicker)
         ui_consumer - drains the data queue, updates widgets, rotates screens, logs [PERF]
```

Key files: `app_config.*` (runtime settings in NVS), `api_server.*` (HTTP API), `market_hours.*`
(sessions), `widget_candles.*` (custom-draw candlestick chart), `widget_sparkline.*`, `fetch_candles.*`
(OHLCV fetch + mutex-guarded cache), `fetch_calendar.*`, `ui_common.*` (header, navigation, helpers),
`ui_theme.h` (fonts), `display_config.h` (resolution + rotation).

## Companion-app API

Everything a user may want to change is a runtime setting (stored in NVS) behind a small HTTP/JSON API
on the local network: `http://finboard.local` (mDNS) or the IP printed on the serial port.

| Method | Path | |
|---|---|---|
| GET | `/api/v1/info` | name, firmware, IP, uptime (`uptime_sec`), free memory (`heap_kb`, `psram_kb`), `generation` |
| GET | `/api/v1/config` | current settings + allowed values (`options`) |
| POST | `/api/v1/config` | partial update - only the keys you send change |
| GET | `/api/v1/status` | live screen, rotation/pin/standby state, live brightness, watchlist quotes, loading & per-symbol errors |
| POST | `/api/v1/control` | live remote (`next`, `prev`, `goto`, `pause`, `resume`, `pin`, `unpin`, `refresh`, `standby`), overlays (`message`, `pomodoro`, `alert`, `clear_overlay`) & live `brightness` preview (no NVS wear) |
| POST | `/api/v1/restart` | reboot |

```json
{
  "brightness": 255, "rotation_sec": 15, "auto_rotate": true,
  "theme": "neon", "light_mode": false, "ui_style": "standard", "transition": "slide", "orientation": 90,
  "custom_colors": {"up": "#00E07A", "down": "#FF4757", "accent": "#F5B041"},
  "screens": {"watchlist": true, "macro": true, "calendar": true, "movers": true, "heatmap": true, "chart": true},
  "watchlist_layout": {"density": 0, "style": "grid", "chart_type": "sparkline"},
  "chart": {"interval": "5m", "dwell_sec": 5, "ema9": true, "ema20": true, "rsi14": true, "volume": true},
  "watchlist": [
    {"symbol": "BTC", "type": "crypto"},
    {"symbol": "AMD", "type": "stock"},
    {"symbol": "PKN.WA", "type": "stock"}
  ]
}
```

- `watchlist`: 1-8 entries. `crypto` = Binance base asset (quoted in USDT); `stock` = US ticker, `.WA` Warsaw stock,
  friendly index/futures/commodity alias (`US100`, `US500`, `US30`, `US2000`, `NDX`, `SPX`, `DJI`, `DAX`, `WIG20`, `VIX`,
  `GOLD`, `SILVER`, `OIL`, `BRENT`, `NATGAS`, `COPPER`, `PLATINUM`), or raw Yahoo symbol (`^NDX`, `^GSPC`, `NQ=F`, `GC=F`, …).
  A plain string (`"NVDA"`) means a non-crypto symbol.
  Adding/removing/reordering symbols preserves cached quotes and candles for unchanged entries.
- `watchlist_layout`: `density` = `0` (auto) or `1`/`2`/`4`/`6`/`8`; `style` = `"grid"` or `"cards"`; `chart_type` = `"sparkline"` or `"candles"`.
- `chart.interval`: `1m` `5m` `15m` `30m` `1h` `1d`; `ema9`, `ema20`, `rsi14`, `volume`: booleans.
- `theme`: `neon` `classic` `colorblind` `custom` (with `custom_colors`: `up`, `down`, `accent` as `#RRGGBB`),
  `light_mode`: `false` (dark) / `true` (light) — the device restarts to apply a new theme, custom palette or mode.
- `ui_style`: `"standard"` (default) / `"poster"` — switches live without rebooting; in poster mode, light mode, themes and `slide` transitions are disabled while preserving their saved values.
- `orientation`: `90` / `270` — flips the display 180° live without rebooting.
- `transition`: `slide` `none`. `brightness`: `51..255` (app scales `0%..100%` onto `20%..100%` PWM; `standby` turns backlight off to `0`).
- Changes apply within a second or two; a new watchlist or interval refetches the data.
- Errors come back as `400 {"error": "..."}`. CORS is open, so a browser app can call it.
- Optional protection: add `#define API_TOKEN "something"` to `secrets.h`, then every request needs
  the header `X-Api-Key: something`. Without it anyone on the WiFi can change the settings.

```
curl http://finboard.local/api/v1/config
curl -X POST http://finboard.local/api/v1/config -H "Content-Type: application/json" -d "{\"chart\":{\"interval\":\"15m\"},\"rotation_sec\":20}"
```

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

### Compile-time options (`config.h`, `display_config.h`)

- `DISPLAY_ROTATION` 90 / 270 — flip if the image is upside down for your mounting.
- `UI_LIGHT_MODE` (`config.h`) — `-1` to follow NVS/API (default dark), `0` to force dark mode, `1` to force light mode from code.
- `FETCH_CANDLES_MS`, `CANDLE_MAX` — candle refresh / depth. Defaults for the runtime settings
  (watchlist, interval, ...) are in `app_config.cpp` (`set_defaults`).

### Fonts

`font_*.c` are generated from Montserrat (SIL OFL) by `tools/gen_fonts.py` (Python + Pillow):

```
python -I tools/gen_fonts.py <folder with Montserrat-Regular.ttf and Montserrat-Light.ttf>
```

The folder must hold Montserrat-Regular, -Light, -Medium and -SemiBold. `font_light_*` and `font_reg_*`
contain only ` 0123456789.,%+-$` — don't use them for letters.

### Tests

`node tests/host/math.test.mjs` checks the rotation mapping, price→pixel scaling and the candle grid;
`node tests/host/market.test.mjs` checks trading sessions, DST and holidays against the tz database.

## Serial log

Every 10 s: `[PERF] fps=… avg_frame=…ms | … heap=…KB psram=…KB`. Candle fetches log
`[Candles] BTC 64 candles, last=…`.

## License

Personal / educational project. Not affiliated with any data provider. Montserrat font: SIL Open Font License 1.1.
