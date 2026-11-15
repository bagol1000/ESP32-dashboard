# Landscape UI Redesign Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.
> Executed inline by the authoring agent (user granted full autonomy); full code lives in the task commits.

**Goal:** Landscape 820×320 dashboard in the approved "Hybrid A+C" style with candlestick charts and sparklines.

**Architecture:** Keep the FreeRTOS data tasks → queue → UI consumer design. LVGL renders a logical
820×320 frame into one PSRAM buffer; our flush callback rotates it into the back panel framebuffer and
swaps on VSYNC. Screens are rebuilt on a shared theme; two custom-draw widgets (candles, sparkline).

**Tech Stack:** Arduino-ESP32 3.3.8, LVGL 8.3.11, ArduinoJson 6, lv_font_conv (Node), arduino-cli 1.4.1.

Spec: `docs/superpowers/specs/2026-11-15-landscape-ui-redesign-design.md`

Build command used for every "compile" step (bash):

```bash
CLI="C:/Users/Admin/AppData/Local/Programs/Arduino IDE/resources/app/lib/backend/resources/arduino-cli.exe"
"$CLI" --config-file "C:/Users/Admin/.arduinoIDE/arduino-cli.yaml" compile \
  -b "esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashMode=qio,FlashSize=16M,PartitionScheme=huge_app,PSRAM=opi" \
  --build-path "<scratchpad>/build" "<sketch dir>"
```
Expected: `Sketch uses … bytes` and exit code 0.

---

## File map

| File | Responsibility |
|---|---|
| `tools/gen_fonts.sh` | Reproducible font generation (downloads Montserrat TTF + runs lv_font_conv) |
| `font_reg_{12,14,16,20}.c`, `font_light_{20,24,44,64}.c` | Generated LVGL fonts |
| `ui_theme.h` | Font externs, layout constants, style helpers (caps label, value, price with cents) |
| `config.h` | Palette, layout, data structs (`Candle`, `CandleSeries`), timings, enums |
| `lvgl_port.c` (untracked) | Landscape rotation flush, PSRAM draw buffer, perf monitor |
| `fetch_candles.{h,cpp}` | Yahoo + Binance 5-min candles, mutex-guarded cache |
| `task_manager.cpp` | Scheduling incl. `pace_finnhub()` interleaving candle fetches |
| `widget_candles.{h,cpp}` | Candlestick + volume + axis custom-draw object |
| `widget_sparkline.{h,cpp}` | Polyline custom-draw object |
| `ui_common.{h,cpp}` | Header, page dots, navigation (fade), label helpers |
| `screen_{watchlist,macro,calendar,movers,chart}.cpp/.h` | The five screens |
| `07_LVGL_V8_Test.ino` | Setup, UI consumer (data routing, rotation, ticker cycling, perf log) |
| `tests/host/*.mjs` | Node checks of rotation mapping + scaling math |

---

### Task 1: Generate fonts
**Files:** Create `tools/gen_fonts.sh`, `font_*.c` (8)
- [ ] Download Montserrat Regular/Light TTF (Google Fonts GitHub, OFL) into an isolated scratch dir.
- [ ] Run `npx lv_font_conv@1.5.2` per table in spec (bpp 4, `--no-compress`, `--format lvgl`,
      `--lv-include lvgl.h`, light fonts restricted to `--symbols " 0123456789.,%+-$"`).
- [ ] Verify each file defines `const lv_font_t font_xxx` and has the expected `line_height`.
- [ ] Commit `tools/gen_fonts.sh` + fonts.

### Task 2: Theme + config
**Files:** Modify `config.h`; Create `ui_theme.h`
- [ ] Palette per spec (`COL_BG 0x000000`, `COL_DIV 0x141414`, `COL_GRID 0x1A1A1A`, `COL_TEXT 0xF5F5F5`,
      `COL_VALUE 0xDDDDDD`, `COL_LABEL 0x777777`, `COL_DIM 0x555555`, `COL_FAINT 0x333333`,
      `COL_UP 0x00E07A`, `COL_DOWN 0xFF4757`, `COL_YELLOW`, `COL_ORANGE`, `COL_LIGHTGREEN 0x7BED9F`).
- [ ] Layout: `SCREEN_WIDTH 820`, `SCREEN_HEIGHT 320`, `HEADER_HEIGHT 30`, `DOTS_HEIGHT 12`, `CONTENT_H 278`,
      `DISPLAY_ROTATION 90`.
- [ ] Data: `CANDLE_MAX 64`, `struct Candle`, `struct CandleSeries`, `FETCH_CANDLES_MS 120000`,
      `CHART_TICKER_DWELL_MS 5000`, `MSG_CANDLES` (replaces `MSG_CHART`), `DataMessage.payload.index`,
      remove ChartData/CHART_*; `FIRMWARE_NVS_VER 13`; Binance klines + Yahoo URL templates.
- [ ] `ui_theme.h`: font externs; `ui_caps_label()`, `ui_value_label()`, `ui_price_pair` (integer + cents labels)
      with `ui_price_pair_set(pair, price)`; `ui_hline()/ui_vline()`.
- [ ] Commit.

### Task 3: Host math checks (TDD for the pure parts)
**Files:** Create `tests/host/rotation.test.mjs`, `tests/host/scale.test.mjs`
- [ ] Rotation: for ROT 90 and 270, the mapping is a bijection 820×320 → 320×820 and corners map as
      spec (90: (0,0)→(319,0); (819,319)→(0,819). 270: (0,0)→(0,819); (819,319)→(319,0)).
- [ ] Scale: `price_to_y(v, lo, hi, top, h)` maps hi→top, lo→top+h-1; nice axis steps for ranges.
- [ ] Run `node tests/host/*.test.mjs` → all PASS; mirror exact formulas in C (Tasks 4, 6).
- [ ] Commit.

### Task 4: Landscape rotation in lvgl_port.c
**Files:** Modify `lvgl_port.c` (untracked; original in `backup/`)
- [ ] LVGL `hor_res=SCREEN_WIDTH`, `ver_res=SCREEN_HEIGHT`, `full_refresh=1`, one draw buffer
      `heap_caps_malloc(820*320*2, MALLOC_CAP_SPIRAM)`.
- [ ] `flush_cb`: tile-rotate (32×32) into `s_back_fb`, drain semaphore, `esp_lcd_panel_draw_bitmap(0,0,320,820,s_back_fb)`,
      wait `s_flush_done`, swap fb pointers, `lv_disp_flush_ready`.
- [ ] `monitor_cb` → `lvgl_port_get_perf(&frames, &ms)` accessor (declare in `ui_theme.h` extern "C",
      `lvgl_port.h` untouched).
- [ ] Compile → PASS.

### Task 5: lv_conf.h → PSRAM allocator
**Files:** Modify `C:\Users\Admin\OneDrive\Dokumenty\Arduino\libraries\lv_conf.h`
- [ ] `LV_MEM_CUSTOM 1`, `LV_MEM_CUSTOM_INCLUDE <esp32-hal-psram.h>`, alloc `ps_malloc`, free `free`,
      realloc `ps_realloc`. Compile → PASS.

### Task 6: Candle widget + sparkline widget
**Files:** Create `widget_candles.{h,cpp}`, `widget_sparkline.{h,cpp}`
- [ ] `lv_obj_t* candles_create(lv_obj_t* parent, lv_coord_t w, lv_coord_t h)`;
      `void candles_set_data(lv_obj_t* obj, const CandleSeries* s)` (copies into widget-owned storage, invalidates).
      Draw in `LV_EVENT_DRAW_MAIN`: grid, axis labels, wicks, bodies, volume, last-price line + tag, time labels,
      `WAITING FOR DATA` when empty.
- [ ] `lv_obj_t* sparkline_create(lv_obj_t* parent, lv_coord_t w, lv_coord_t h)`;
      `void sparkline_set_data(lv_obj_t* obj, const CandleSeries* s)` (closes → up to 64 points, trend colour).
- [ ] Compile → PASS. Commit.

### Task 7: Candle fetching + scheduling
**Files:** Create `fetch_candles.{h,cpp}`; Delete `fetch_chart.{h,cpp}`; Modify `task_manager.cpp`
- [ ] API: `void fetch_candles_init(); FetchResult fetch_candles(int idx); bool get_cached_candles(int idx, CandleSeries& out);
      int candles_next_due(unsigned long now);` (returns index due or -1).
- [ ] Yahoo parse (filtered, nulls skipped, keep last 64), Binance klines parse (strings → float).
- [ ] `pace_finnhub()` in task_manager; candles also polled in main loop; send `MSG_CANDLES{index}` on success;
      failed series retried after 20 s.
- [ ] Compile → PASS. Commit.

### Task 8: UI common (header, dots, navigation)
**Files:** Rewrite `ui_common.{h,cpp}`
- [ ] Header per spec with `ui_header_set_title(const char*)`, `ui_header_set_badge(const char*, uint32_t col)`.
- [ ] Dots 4×4; `ui_navigate_next()` with `LV_SCR_LOAD_ANIM_FADE_ON` 250 ms; `ui_navigate_to(ScreenIndex)`;
      title updated on navigation via per-screen title table.
- [ ] Keep `ui_label_set_text_safe`, `ui_set_color_safe`, formatting helpers.
- [ ] Commit (with screens, Task 9, since headers change together).

### Task 9: Screens
**Files:** Rewrite `screen_watchlist.cpp/.h`, `screen_macro.cpp`, `screen_calendar.cpp`, `screen_movers.cpp`, `screen_chart.cpp/.h`
- [ ] Watchlist 4×2 tiles + `screen_watchlist_update_series(idx, const CandleSeries&)`.
- [ ] Macro halves (bar + meter half gauge).
- [ ] Calendar table (6 rows).
- [ ] Movers columns with bars; badge → header badge when movers screen is active.
- [ ] Chart: left panel + candle widget; `screen_chart_show(const CandleSeries&, int pos, int total)`.
- [ ] Compile → PASS. Commit.

### Task 10: Main sketch wiring
**Files:** Modify `07_LVGL_V8_Test.ino`; move `my_font.c` → `backup/`
- [ ] Route `MSG_CANDLES` → cache copy → watchlist sparkline + chart (if showing that ticker).
- [ ] Chart ticker cycling + extended dwell; per-screen header title/badge; `[PERF]` log every 10 s.
- [ ] Compile → PASS, check flash/RAM usage vs baseline. Commit.

### Task 11: Docs + final review
- [ ] README: landscape, new screens, rotation switch, fonts regeneration, board settings.
- [ ] Self code review of the diff (correctness: locking, buffer sizes, null data). Final compile. Commit.
