# Landscape UI Redesign — Design Spec

Date: 2026-11-15 · Branch: `ui-redesign` · Status: approved by user (visual companion mockups)

## Goal

Make the dashboard nicer, calmer and more readable, add candlestick charts, keep it smooth.
All 5 screens move to **landscape 820×320**.

## Approved decisions

| Topic | Decision |
|---|---|
| Orientation | Landscape 820×320 on all screens (panel is physically 320×820 portrait) |
| Style | "Hybrid A+C": Terminal layout (header bar, OHLC panel, price axis, volume, last-price tag, filled neon candles `#00E07A`/`#FF4757`) + Minimal look (pure black, Montserrat Light big digits with dimmed cents, letter-spaced grey caps labels, hairline `#141414` dividers) |
| Candles | Chart screen cycles through all 8 watchlist tickers (BTC + 7 stocks), 5-minute candles, up to 64 per chart |
| Sparklines | Each watchlist tile shows a sparkline of the same intraday 5-min closes |
| Language | English labels (Montserrat ASCII + `·` only, no Polish glyphs) |
| Approach | Evolve current code; keep tasks/queue/fetch architecture; rewrite screens; no LVGL 9 migration |

## Palette (config.h)

```
BG #000000   DIV #141414   GRID #1A1A1A   TEXT #F5F5F5   VALUE #DDDDDD
LABEL #777777   DIM #555555   FAINT #333333
UP #00E07A   DOWN #FF4757   YELLOW #FFD93D   ORANGE #FF6B35   LIGHTGREEN #7BED9F
```

## Fonts (generated with lv_font_conv, bpp 4, compiled into the sketch)

| Name | Source | Size | Glyphs | Use |
|---|---|---|---|---|
| `font_reg_12` | Montserrat Regular | 12 | 0x20–0x7E, 0xB7 | caps labels (letter-space 2), axis, time labels |
| `font_reg_14` | Montserrat Regular | 14 | same | header, table rows |
| `font_reg_16` | Montserrat Regular | 16 | same | values, change % |
| `font_reg_20` | Montserrat Regular | 20 | same | movers symbols |
| `font_light_20` | Montserrat Light | 20 | ` 0-9.,%+-$` | cents, movers % |
| `font_light_24` | Montserrat Light | 24 | ` 0-9.,%+-$` | watchlist tile prices |
| `font_light_44` | Montserrat Light | 44 | ` 0-9.,%+-$` | chart price, Fear&Greed value |
| `font_light_64` | Montserrat Light | 64 | ` 0-9.,%+-$` | VIX value |

The old `my_font.c` (Arial 60, `font_ticker_60`) is removed from the build (moved to `backup/`).
Fonts are OFL-licensed (Montserrat); TTFs are not committed, only the generated `.c` files.

## Display / rendering (lvgl_port.c)

LVGL 8.3 cannot combine `sw_rotate` with `full_refresh` (`lv_refr.c`: "cannot rotate a full refreshed display"),
so rotation is done in our own flush callback:

- LVGL display: `hor_res=820`, `ver_res=320`, `full_refresh=1`, **one** full-size draw buffer
  (820×320×2 B = 525 KB) allocated in PSRAM.
- Panel keeps `num_fbs=2` (portrait 320×820 each, PSRAM).
- `flush_cb` (called once per frame with the full area): rotate the landscape buffer into the
  *back* panel framebuffer using 32×32 tiles (cache-friendly), then
  `esp_lcd_panel_draw_bitmap(panel, 0, 0, 320, 820, back_fb)` which switches scan-out to it at frame
  boundary, wait for `on_bounce_frame_finish`, toggle back/front, `lv_disp_flush_ready`.
  The wait uses an ISR frame counter read *after* the swap call (a racing frame end costs one extra frame, never an early return), with a 200 ms timeout + warning.
- Rotation direction is a compile-time switch `DISPLAY_ROTATION` (90 or 270) in `config.h`:
  - 90: `px = 319 - y`, `py = x`
  - 270: `px = y`, `py = 819 - x`
- Still double-buffered, so the previously fixed flicker does not return.
- `disp_drv.monitor_cb` accumulates render+flush time; every 10 s the UI prints
  `[PERF] fps=… avg_ms=…` to Serial.
- Expected cost ≈ 20–40 ms per full frame. Content changes only every ≥1 s except during
  screen transitions, so this is fine.
- Screen transitions: `LV_SCR_LOAD_ANIM_FADE_ON`, 250 ms.

`lvgl_port.c` is gitignored (board-specific); the original is preserved in `backup/lvgl_port.c.orig`.

## LVGL memory (global lv_conf.h in Arduino libraries folder)

`LV_MEM_CUSTOM 1` with `ps_malloc / free / ps_realloc` (`esp32-hal-psram.h`), so LVGL objects live in
PSRAM and internal RAM stays free for WiFi/TLS. Original preserved in `backup/lv_conf.h.orig`.
No other lv_conf changes are required (fonts are custom; Montserrat 14 stays as default).

## Layout (all screens)

- Header 30 px on `lv_layer_top()`: `HH:MM` (font_reg_14, TEXT) · date `15 Nov 2026` (DIM) ·
  right-aligned screen title in caps-label style (e.g. `WATCHLIST · 1/5`, chart: `CANDLES · 5M · BTC 2/8`)
  · optional badge (calendar `US · HIGH`, movers market state) · LIVE/OFFLINE dot + text.
  Bottom border 1 px DIV.
- Content area: y = 30 … 308 (278 px).
- Page dots 12 px at bottom: 4×4 px, active `#FFFFFF`, others FAINT.

### 1 Watchlist
4×2 grid of tiles (205×139). Tile: symbol (caps label, `#AAAAAA`) + change % right (UP/DOWN, font_reg_14);
price (font_light_24 integer part + font_light_20 dimmed `.cents`); sparkline 176×50 below.
Hairline dividers between tiles. Sparkline colour = trend of the series (last ≥ first → UP).

### 2 Macro
Two halves split by a hairline. Left: `VIX · S&P 500 VOLATILITY` label, value font_light_64, level text
(Low / Elevated / High, coloured), segmented bar 0–80 with zones 0–20 UP, 20–30 YELLOW, 30–80 DOWN
and a white 2 px marker. Right: `FEAR & GREED · CRYPTO` label, `lv_meter` half-gauge (180°) with five
coloured arcs and white needle, value font_light_44, classification text coloured.

### 3 Calendar
Table: columns TIME 70 · EVENT flex · PREV 90 · EST 90 · ACT 90 (right aligned), caps-label header row,
up to 6 rows × 36 px (font_reg_14). ACT coloured UP if ≥ estimate else DOWN; LIVE dot before time when
event is within ±5 min. Header badge `US · HIGH` in DOWN colour. (MAX_CAL_EVENTS stays 8 for data;
6 rows shown.)

### 4 Movers
Two columns (GAINERS / LOSERS caps label in UP/DOWN). Each of 3 rows: rank (DIM), symbol font_reg_20,
price (`#AAAAAA` font_reg_14), change % font_light_20 right aligned coloured, and a 4 px bar under the
row whose length is |change| / max(|change| of the 6 shown) — background `#111111`.
Header badge = market state (PRE-MARKET / MARKET OPEN / AFTER-HOURS / CLOSED), existing logic.

### 5 Candles
Left panel 236 px: `BTC / USDT` (stocks: `AAPL / USD`) caps label, price font_light_44 + dimmed cents
font_light_20, change vs first candle open (font_reg_16, coloured) + absolute change (DIM),
OPEN/HIGH/LOW/CLOSE 2×2 grid (caps label + font_reg_16 value). Hairline divider.
Right: candle widget 560×236 (price area 196, volume 36) + time labels row.
Candle widget draws (one custom `LV_EVENT_DRAW_MAIN` handler, no child objects):
dashed grid (5 rows, GRID), price axis labels right (48 px gutter, DIM, font_reg_12), wicks 1 px,
filled bodies (min 1 px tall, width 62 % of slot), dashed last-price line + filled tag with price
(black text), volume bars at 30 % opacity, 4 time labels from candle timestamps.
Ticker cycling: while the chart screen is active the ticker advances every `CHART_TICKER_DWELL_MS`
(5000 ms) over tickers with valid data; the screen stays until each valid ticker was shown once
(min = rotation interval), then auto-rotation continues. No valid data → centred `WAITING FOR DATA`.

## Data

- New `struct Candle { float o, h, l, c, v; }` and
  `struct CandleSeries { char symbol[12]; Candle k[CANDLE_MAX]; uint32_t t[CANDLE_MAX]; int count;
  bool valid; char updated[6]; }`, `CANDLE_MAX = 64`.
- `fetch_candles.{h,cpp}` replaces `fetch_chart.{h,cpp}`. Cache: `CandleSeries s_series[USER_WL_COUNT]`
  guarded by a FreeRTOS mutex; `get_cached_candles(idx, out)` copies under the mutex.
  - Stocks: Yahoo `v8/finance/chart/{T}?range=1d&interval=5m` with filter on
    `timestamp` and `indicators.quote[0].{open,high,low,close,volume}`; null entries skipped;
    last 64 candles kept.
  - BTC: Binance `api/v3/klines?symbol=BTCUSDT&interval=5m&limit=64`
    (`[openTime, "o","h","l","c","v", ...]`).
- Scheduling in `task_data`: each series refreshed every `FETCH_CANDLES_MS` = 120 s.
  The Finnhub burst's 1.1 s spacing is used productively: a `pace_finnhub()` helper performs at most
  one due candle fetch while waiting, then sleeps only the remainder of the 1.1 s.
  Outside the burst, due candle fetches run in the main loop.
- New message `MSG_CANDLES` with `payload.index`; UI copies the series from the cache.
- Watchlist price/change keep coming from Finnhub `/quote` and Binance `/ticker/24hr`
  (unchanged); sparkline uses the cached candle closes.
- Removed: `CHART_TICKER`, `CHART_INTERVAL`, `CHART_RANGE`, `ChartData`, `MSG_CHART`, `JSON_CHART_SZ`.
- `FIRMWARE_NVS_VER` bumped to 13.

## Error / empty states

- Missing price: `--`, colour DIM. Missing series: sparkline hidden, chart skips the ticker.
- WiFi down: header `OFFLINE` in DOWN colour (existing), last data stays visible.
- JSON/HTTP errors: logged with `DBG`, retried at the normal schedule (stocks) / after 20 s (candles).

## Files

New: `ui_theme.h`, `widget_candles.{h,cpp}`, `widget_sparkline.{h,cpp}`, `fetch_candles.{h,cpp}`,
`font_*.c` (8 files), `tools/gen_fonts.sh`.
Rewritten: `ui_common.{h,cpp}`, `screen_*.cpp`, `config.h`, `task_manager.cpp`, `07_LVGL_V8_Test.ino`.
Modified (untracked): `lvgl_port.c`, global `lv_conf.h`.
Removed from build: `fetch_chart.{h,cpp}`, `my_font.c` (→ `backup/`).

## Verification

- `arduino-cli compile` with the board settings from Waveshare (ESP32S3 Dev Module, USB CDC On Boot
  Enabled, QIO 80 MHz, 16 MB, Huge APP, OPI PSRAM) must succeed with no warnings in new code.
- Host-side check of the rotation index mapping and candle scaling math with a small Node script
  mirroring the C formulas (no host C compiler available).
- On device (user): Serial log shows `[PERF]` fps, free heap > 50 KB internal, all screens render,
  candles appear for BTC within ~10 s of WiFi connect and for stocks within ~2 min.

## Out of scope

Touch input (board has none), Polish glyphs, new data sources, mobile companion app, LVGL 9.
