# Notatki z sesji — finboard (2026-12-08 / 2026-12-09)

Stan na koniec sesji (gałąź `ui-redesign`, firmware `6.1`, `FIRMWARE_NVS_VER = 15`).

---

## 1. Co zrobiono w tej sesji

### A. Poprawka paskowych artefaktów po zimnym starcie (`SWITCH OFF → ON`)
- **Objaw:** po wgraniu z USB (ciepły reset) oraz po naciśnięciu `RST` obraz był czysty; po wyłączeniu przełącznikiem `SWITCH` (nawet na kilka godzin) i ponownym włączeniu (ciągle na USB-C) wracały migające paski przy krawędzi, które znikały natychmiast po `RST`.
- **Zmiany:**
  - `lvgl_port.c` + `display_config.h`:
    - Przeniesiono zerowanie `s_fb[0]`/`s_fb[1]`, `esp_cache_msync()` i alokację `s_lv_buf` **przed** `esp_lcd_panel_init()` (żeby nie blokować 336 µs przerwań bounce-buffera tuż po starcie DMA).
    - Wzmocniono zimny reset ST7701: impuls `GPIO 16` (`HIGH 20 ms → LOW 50 ms → HIGH 150 ms`) przed `esp_lcd_panel_reset()`, dodano `SWRESET` (`0x01`, 150 ms) na początku `lcd_init_cmds[]`, wydłużono delay po `0x11` (Sleep Out) ze 120 ms do 200 ms, obniżono bit-bang 3-wire SPI z 500 kHz do 100 kHz.
    - Dodano `lvgl_port_rgb_restart()` (`esp_lcd_rgb_panel_restart()` — resynchronizacja GDMA na VSYNC), wywoływane 50 ms po starcie RGB.
  - `07_LVGL_V8_Test.ino`:
    - `lcd_bl_pwm_bsp_init(LCD_PWM_MODE_255)` (podświetlenie OFF) przeniesione na sam początek `setup()`.
    - Po zbudowaniu UI i wyrenderowaniu pierwszej klatki (`delay(60)`) wywoływane jest `lvgl_port_rgb_restart()`, `delay(40)` i dopiero wtedy włączane podświetlenie.
    - Dodatkowy `lvgl_port_rgb_restart()` przy przejściu WiFi `OFFLINE → ONLINE`.

### B. Tryb jasny (`light_mode`)
- **Architektura:** osobne ustawienie niezależne od `theme` (`neon` / `classic` / `colorblind`).
- **Zmiany:**
  - `config.h`: `struct UiPalette g_pal`, makra `COL_*` mapowane na `g_pal.*`, przełącznik z kodu `#define UI_LIGHT_MODE` (`-1` = NVS/API, `0` = wymuś ciemny, `1` = wymuś jasny), `FIRMWARE_NVS_VER` podbite z `14` na `15`.
  - `app_config.h` / `app_config.cpp`: pełne palety `PAL_DARK` i `PAL_LIGHT` (tło `#F7F8FA`, tekst `#11161E`, dopasowane ciemniejsze/nasycone warianty `up`/`down` i pastelowe pigułki `up_bg`/`down_bg` osobno dla każdego z 3 motywów), pole `light_mode` w `AppSettings` i `app_config_boot_light_mode()`.
  - `api_server.cpp`: `"light_mode": true/false` w `GET`/`POST /api/v1/config` (zmiana zapisuje do NVS i ustawia `"restarting": true`).
  - `widget_sparkline.cpp`: środek kropki końcowej na sparkline ustawiony na czystą biel `0xFFFFFF` w obu trybach.
  - `README.md` i `CLAUDE.md`: zaktualizowana dokumentacja.

### C. Weryfikacja przed zakończeniem
- Testy hosta: `node tests/host/math.test.mjs` (12/12 PASS), `node tests/host/market.test.mjs` (10/10 PASS).
- Kompilacja `arduino-cli` (`esp32s3` QIO/OPI/16M/huge_app): OK (`1 442 767 B` Flash / 45%, `80 892 B` RAM / 24%).

---

## 2. Bieżący stan do przetestowania na płytce

- W `config.h` (linia 21) jest aktualnie ustawione **`#define UI_LIGHT_MODE 1`** (wymuszony tryb jasny na czas testów).
- **Do sprawdzenia jutro na sprzęcie:**
  1. **Stabilność po zimnym starcie:** wgrać firmware, przetestować `SWITCH OFF → ON` (krótko i po dłuższej przerwie) — czy migające paski przy krawędzi zniknęły na dobre.
     - *Jeśli jeszcze wystąpią:* sprawdzić kolejność `0x29` (DISPON) względem `esp_lcd_panel_init()` w `lvgl_port.c` oraz zachowanie dolnego paska `y = 311..319` (`px 0..8`) w trybie jasnym (czy jasny pas na `px 0..8` nie migocze).
  2. **Wygląd trybu jasnego:** ocenić kontrast, czytelność tekstu, pigułek, świec, sparkline'ów i Fear & Greed na fizycznym panelu ST7701 (ewentualnie dostroić odcienie w `PAL_LIGHT` w `app_config.cpp`).
  3. **Po testach:** przywrócić `#define UI_LIGHT_MODE -1` w `config.h`, żeby tryb jasny był domyślnie sterowany z NVS/API (`POST /api/v1/config {"light_mode": true/false}`).
  4. **Porządki w git:** zacommitować zaległe zmiany z `ui-redesign` (patrz `docs/TODO.md`).

---

## 3. Sesja 2026-12-10 / 2026-12-11 — Aplikacja mobilna (Lovable)

- **Co zrobiono:**
  - Zaplanowano i wygenerowano w **Lovable** (w 8 etapach + Etap 1.5 upgrade wizualny) mobilną aplikację towarzyszącą dla `finboard` w stylu **Dark Fintech + Apple Liquid Glass** (5 zakładek: `Pulpit`, `Rynki`, `Ekrany`, `Studio`, `Sprzęt`).
  - Zakres UI obejmuje m.in.: żywy podgląd ekranu 820×320, pilota (Poprzedni/Następny/Pauza/Przypnij/Odśwież/Standby), jasność na żywo, Sceny 1-tap, Komunikat na ekran i Pomodoro, Watchlistę z gęstością siatki **`1/2/4/6/8`** (`1×1`..`4×2`) i stylem Siatka/Karty, Global Pulse, Heatmapę NASDAQ, kolejność i czas per ekran, konfigurację Świec/Kalendarza/Macro/Movers/News, motywy + kreator palety ST7701 + orientację 90°/270°, tryb nocny (`Ambient Clock`), alerty cenowe/Big Mover, multi-device, diagnostykę, OTA, Export/Import JSON oraz adapter `finboardApi.ts` (`Demo` / `Na żywo`).
  - Nie wprowadzano zmian w kodzie firmware ESP32.
- **Do zrobienia na kolejnej sesji (płytka + integracja aplikacji):**
  1. **Pobranie projektu z Lovable lokalnie** — umieścić go **obok** folderu `07_LVGL_V8_Test/` (nie wewnątrz szkicu Arduino, żeby `arduino-cli` nie skanował `src/`/`node_modules/`).
  2. **Poprawka adaptera `finboardApi.ts`:** realny `/api/v1/info` w `api_server.cpp` zwraca `uptime_sec`, `heap_kb`, `psram_kb` (już w KB) i `hostname` zamiast `uptime`/`heap`/`psram` w bajtach (`light_mode: true/false` jest zgodne).
  3. **Serwowanie aplikacji bez blokady Mixed Content (HTTPS→HTTP):** rozważyć wgranie zbudowanego frontendu (gzip) na ESP32 (SPIFFS/LittleFS) pod `http://finboard.local/` jako PWA na telefon.
  4. **Rozbudowa firmware płytki pod nowe funkcje z aplikacji:** m.in. gęstość Watchlisty (`1/2/4/6/8`), `POST /api/v1/control` (pilot + jasność bez zapisu NVS), `GET /api/v1/status`, indywidualne czasy per ekran, tryb nocny / Ambient Clock, alerty oraz nowe ekrany (Heatmapa NASDAQ, Global Pulse, Market News) + wciąż aktualne testy sprzętowe z sekcji 2 powyżej (`UI_LIGHT_MODE 1` w `config.h`).

---

## 4. Sesja 2026-12-12 — Kroki 2, 1 i 3 (Firmware v6.2 + Integracja Companion App + UI Pro)

- **Krok 2 (Porządki i baza):**
  - Przywrócono `#define UI_LIGHT_MODE -1` w `config.h`, dokończono migrację ArduinoJson 7 (`StaticJsonDocument` → `JsonDocument` w `data_manager.cpp`), uzupełniono `.gitignore`, zacommitowano bazę `ui-redesign` w 4 logicznych commitach.
- **Krok 1 (Firmware API v6.2 + integracja `app/tiny-hardware-preview/`):**
  - Nowy moduł `runtime_state.h/.cpp` (dedykowany mutex statusu + kolejka komend pilota Core 0 → Core 1 bez kontencji z `lvgl_mux`).
  - Nowe endpointy w `api_server.cpp`: `POST /api/v1/control` (`next`/`prev`/`goto`/`pause`/`resume`/`pin`/`unpin`/`refresh`/`standby` + `brightness` na żywo bez zapisu do NVS) oraz `GET /api/v1/status` (bieżący ekran, `paused`/`pinned`/`standby`, jasność na żywo, notowania, `age_sec`, ładowanie i błędy per symbol).
  - Nawigacja `ui_navigate_prev()` i `ui_navigate_to()` w `ui_common.cpp`, manualny refresh bez czyszczenia cache świec (`fetch_candles_mark_all_due()`).
  - Rozszerzenie `AppSettings` (`FIRMWARE_NVS_VER = 16`): `SCR_HEATMAP`, `wl_density` (`0/1/2/4/6/8`), `wl_style` (`grid`/`cards`), `chart_flags` (`ema9`/`ema20`/`rsi14`/`volume`).
  - Zaktualizowano `app/tiny-hardware-preview/` (`finboardApi.ts`, `deviceConfig.ts`, `finboardStore.tsx`, `ConnectionCard.tsx`, `DiagnosticsCard.tsx`, `HardwarePreview.tsx`, `WatchlistTab.tsx`, `finboard.test.ts`): naprawiono parser `/api/v1/info` (`uptime_sec`/`heap_kb`/`psram_kb`/`hostname`), podpięto żywego pilota, suwak jasności przez `/control` (preview ~120 ms) + `/config` (zapis ~1200 ms), 3 s polling `/api/v1/status` oraz wyłączenie symulowanego demo-heartbeat w trybie Live.
- **Krok 3 (Nowe ekrany i UI Pro):**
  - **Heatmapa NASDAQ** (`screen_heatmap.h/.cpp`, `SCR_HEATMAP`): siatka 7×4 (top 28 spółek z istniejącego `s_nasdaq_cache`, zero dodatkowych zapytań HTTP, custom-draw bez obiektów-dzieci, pre-miksowane kolory z automatycznym kontrastem tekstu dla dark/light).
  - **Watchlista v2** (`screen_watchlist.cpp`, `widget_sparkline.h/.cpp`): gęstość `auto/1/2/4/6/8` (w tym układ hero `1×1` z `font_light_44`) oraz styl kartowy `cards` (`COL_SURFACE`, 2 px górny pasek akcentu, `sparkline_set_bg()`), przełączane na żywo bez czyszczenia cache notowań.
  - **Wykres świecowy „Pro”** (`widget_candles.h/.cpp`, `screen_chart.cpp`): **EMA(20)** (`COL_EMA20` cyjan), pigułka **RSI(14)** (wygładzanie Wildera), przełącznik wolumenu oraz etykieta zakresu czasu okna (`5M · 5H`) + lustrzane testy w `tests/host/math.test.mjs`.
- **Weryfikacja:**
  - `node tests/host/math.test.mjs`: `15/15 PASS`, `node tests/host/market.test.mjs`: `10/10 PASS`.
  - Kompilacja `arduino-cli` (`esp32s3` QIO/OPI/16M/huge_app): OK (`1 455 819 B` Flash / 46%, `82 620 B` RAM / 25%).
- **Poprawki po pierwszych testach na płytce (v6.3, `FIRMWARE_NVS_VER = 17`):**
  - **Obrót 90° ↔ 270° na żywo:** `lvgl_port_set_rotation()` w `lvgl_port.c`, pole `orientation` w `AppSettings` i API (bez restartu!).
  - **Studio → Motyw:** dodano obsługę `theme = "custom"` + `custom_colors` (`up`/`down`/`accent` z pre-miksem pigułek), naprawiono zegar trybu `auto` (realny czas zamiast stałego `"22:41"`), zabezpieczono `lookPending` przed nadpisaniem przez polling `/status`, a `applyLook` czeka na odpowiedź i restart.
  - **Jasność 0..100% → 20..100% PWM (`51..255`):** `BRIGHTNESS_MIN_PWM = 51` (poniżej 20% podświetlenie ST7701 było nieczytelne); `Standby` nadal całkowicie wygasza ekran (`0`).
  - **Komunikat na ekran, Pomodoro i Alert:** nowy `ui_overlay.h/.cpp` na `lv_layer_top()` + akcje `message`/`pomodoro`/`alert`/`clear_overlay` w `POST /api/v1/control` i podpięcie w `finboardStore.tsx`.
  - **Usunięto `fade`:** w firmware i aplikacji zostały tylko przejścia `slide` i `none`.
  - **Przyrostowe odświeżanie Watchlisty:** dodanie/usunięcie/zmiana kolejności spółki przy tym samym interwale zachowuje cache notowań, świec i pulę NASDAQ/Heatmapy — pobiera tylko nowo dodany symbol.
  - **Uwaga dot. kompilacji:** `app/tiny-hardware-preview/node_modules/` wewnątrz folderu szkicu spowalniał skanowanie `arduino-cli` / Arduino IDE — przeniesiono folder aplikacji piętro wyżej do `..\app\tiny-hardware-preview\` (obok `07_LVGL_V8_Test\`).
- **Końcowe poprawki po testach na sprzęcie (aplikacja `..\app\tiny-hardware-preview\`):**
  - `OrientationCard.tsx`: zamieniono kierunek schematu USB-C (`90°` = prawa, `270°` = lewa), zgodnie z fizyczną płytką.
  - `finboardStore.tsx`: dodano trwałe zapisywanie ustawień aplikacji w `localStorage` (`finboard.state.v1`) oraz automatyczne ponowne łączenie z płytką po odświeżeniu strony w trybie Live.
  - `TopBar.tsx` + `styles.css` + `AppShell.tsx`: usunięto tekst `-XX dBm` z górnego paska (zostały same kreski WiFi) i dodano przycisk przełączający samą aplikację między trybem ciemnym i jasnym (niezależnie od trybu LCD płytki, zapisywany w `localStorage`).
  - `docs/CONSUMER_PRODUCT_TODO.md`: zapisano kompletny audyt i listę uproszczeń/zadań pod wersję komercyjną produktu.
- **Stan na koniec sesji (2026-12-12, 02:45):**
  - **Firmware ESP32 (`07_LVGL_V8_Test`, gałąź `ui-redesign`):** `v6.3`, `FIRMWARE_NVS_VER = 17`, przetestowany na sprzęcie, kompilacja `arduino-cli` OK (`1 463 611 B` Flash / 46%, `82 884 B` RAM / 25%), testy hosta Node `15/15` + `10/10` PASS.
  - **Aplikacja towarzysząca (`..\app\tiny-hardware-preview`, gałąź `main`, commit `8d74acd`):** przetestowana na żywo z płytką v6.3, `tsc --noEmit` 0 błędów, `vitest run` `61/61` PASS.
  - **Uruchamianie na kolejnej sesji:** `npm --prefix ..\app\tiny-hardware-preview run dev -- --host` (z folderu `07_LVGL_V8_Test`).
  - **Dalsze kroki do wyboru:** kolejne ekrany/funkcje w firmware (np. *Tryb nocny / Ambient Clock*, *Global Pulse*, *Market News*, *Boot Splash*) albo fundamenty pod produkt komercyjny z `docs/CONSUMER_PRODUCT_TODO.md` (provisioning WiFi SoftAP/BLE, partycja OTA, własne proxy danych).

---

## 5. Sesja 2026-12-20 — Firmware v6.5 + Companion App (Mini-świece Watchlist, Indeksy/Futures/Surowce, Kalendarz, PSRAM Fix)

- **Czcionki (`tools/gen_fonts.py`, `ui_theme.h`, `font_*.c`):**
  - Zregenerowano czcionki cen (`font_reg_22`, `font_reg_28`, `font_light_44`, `font_light_64`) w kroju **Montserrat Medium** (zamiast Regular/Light) dla pełniejszych, wyraźniejszych cyfr na ST7701.
  - Dodano pełnoalfabetową czcionkę `font_med_26.c` (`26 px` Medium) dla wyrazistych nagłówków.
- **Mini-wykresy świecowe na kafelkach Watchlist (firmware + companion app):**
  - Nowe ustawienie `wl_chart_type` (`WL_CHART_SPARKLINE` / `WL_CHART_CANDLES`, API `watchlist_layout.chart_type`: `"sparkline"` / `"candles"`) w `app_config.*`, `api_server.*`, `screen_watchlist.cpp`, `07_LVGL_V8_Test.ino`.
  - `widget_sparkline.cpp`: tryb mini-świec OHLC rysowany bezpośrednio w buforze PSRAM `lv_canvas` (nieparzyste korpusy `3..9 px`, min. `2 px` wysokości dla doji, odstęp min. `2 px`, przerywana linia odniesienia `2 px`, siatka na wysokich kafelkach) + test geometrii w `tests/host/math.test.mjs`.
  - Aplikacja (`..\app\tiny-hardware-preview`): przełącznik *Typ wykresu na kafelkach* (`Linia` / `Świece`) w `WatchlistTab.tsx` + podgląd SVG `MiniCandles` w `HardwarePreview.tsx`.
- **Przeprojektowany pusty stan ekranu Kalendarza Ekonomicznego (`screen_calendar.cpp`):**
  - Ukrywanie pustych nagłówków tabeli, tło z siatką `2 px`, przyciemnioną sylwetką 22 świec giełdowych i linią trendu, centralna karta statusu z paskiem akcentu, mini-emblematem 3 świec, tytułem `26 px` (`font_med_26`) i stopką z aktualnym stanem sesji US z `market_hours.cpp`.
- **Indeksy (kasowe i futures) oraz surowce + domyślna Watchlista (`v6.5`, `FIRMWARE_NVS_VER = 20`):**
  - Nowe rynki `MKT_FUTURES` (CME Globex 24/5: nd 18:00 ET → pt 17:00 ET, przerwa 17:00–18:00 ET) i `MKT_EU` (XETRA 09:00–17:30 CET/CEST) w `market_hours.*` + lustrzane testy w `tests/host/market.test.mjs`.
  - Aliasy Yahoo (`US100`→`NQ=F`, `US500`→`ES=F`, `US30`→`YM=F`, `US2000`→`RTY=F`, `NDX`→`^NDX`, `SPX`→`^GSPC`, `DJI`→`^DJI`, `RUT`→`^RUT`, `DAX`→`^GDAXI`, `WIG20`→`WIG20.WA`, `VIX`→`^VIX`, `GOLD`→`GC=F`, `SILVER`→`SI=F`, `OIL`/`WTI`→`CL=F`, `BRENT`→`BZ=F`, `NATGAS`→`NG=F`, `COPPER`→`HG=F`, `PLATINUM`→`PL=F`) oraz bezpośrednie wsparcie surowych symboli Yahoo (`^...`, `...=F`, `...=X`) z kodowaniem `^` → `%5E` i routingiem omijającym Finnhub/Movers.
  - Nowa domyślna Watchlista w `app_config.cpp`: `BTC, NVDA, GOOG, META, AMZN, TEM, US100, CDR.WA`.
  - Aplikacja: rozszerzony `tickerCatalog.ts`, filtry *Indeksy* i *Surowce* w `AddTickerSheet.tsx`, walidacja `^`/`=` w `finboardApi.ts`.
- **NASDAQ-100 (`^NDX`) w Market Breadth (`screen_heatmap.*`, `screen_movers.*`, `task_manager.cpp`):**
  - `task_data` pobiera benchmark `^NDX` przez Yahoo (`MSG_INDEX`) przy starcie i co 60 s; zastąpiono `AVG %` w Heatmapie pigułką `NASDAQ +X.XX%` oraz dodano wynik `NASDAQ +X.XX%` do paska Breadth w Movers.
- **Naprawa rotacji `CANDLES` + kluczowa poprawka PSRAM dla ładowania świec Yahoo (`fetch_candles.cpp`):**
  - Zdiagnozowano na żywej płytce (`/api/v1/info` + `/api/v1/status`): podczas aktywnego połączenia TLS zostawało ~33–39 KB wewnętrznego SRAM, przez co `JsonDocument` (domyślnie alokujący w wewnętrznym SRAM) sypał `NoMemory` na odpowiedziach Yahoo 8–14 KB.
  - Przeniesiono bufor HTTP (64 KB) oraz alokator `JsonDocument` (`PsramAllocator`) do PSRAM i zamykanie TLS (`http.end(); cli.stop()`) przed parsowaniem + odstęp `250 ms` dla Yahoo.
  - Przepisano maszynę stanów ekranu `CANDLES` w `07_LVGL_V8_Test.ino` tak, by każdy załadowany walor miał pełne `chart_dwell_sec` (z poprawnym paskiem postępu, pauzą, standby i przypięciem).
- **Stan na koniec sesji (2026-12-20, 02:10):**
  - **Firmware ESP32 (`07_LVGL_V8_Test`, gałąź `ui-redesign`):** `v6.5`, `FIRMWARE_NVS_VER = 20`, przetestowany na fizycznej płytce (wszystkie 8 wykresów ładują się poprawnie), kompilacja `arduino-cli` OK (`1 485 703 B` Flash / 47%, `83 012 B` RAM / 25%), testy hosta `16/16` + `12/12` PASS.
  - **Aplikacja towarzysząca (`..\app\tiny-hardware-preview`, gałąź `main`):** `tsc --noEmit` 0 błędów, `vitest run` `63/63` PASS.

---

## 6. Sesja 2026-12-20 (popołudnie) — Naprawa świec `US100` / futures CME na Yahoo (`fetch_candles.cpp`)

- **Problem:** na ekranie `CANDLES` rotacja przeskakiwała z slotu `6/8 (TEM)` od razu na `8/8 (CDR.WA)` z pominięciem `7/8 (US100)`.
- **Diagnoza na żywej płytce (`/api/v1/status` + Yahoo Finance):**
  - Quote `US100` (`NQ=F`) działał poprawnie (`28118.25`, `+1.63%`), ale `candles_ok: false`.
  - Dla kontraktów futures CME (`isCMEFuture: true`) w niedzielę (przed otwarciem Globex 18:00 ET) i przy zmianie sesji Yahoo dla `range=1d&interval=5m` zwraca pustą odpowiedź bez `timestamp` i z `indicators.quote: [{}]` (1140 B), podczas gdy `range=2d&interval=5m` zwraca pełne 204 świece (11,4 KB).
- **Zmiany w `fetch_candles.cpp`:**
  - Dodano automatyczny fallback zakresu Yahoo (`1d → 2d → 5d` dla `1m`/`5m`, start od `2d → 5d` dla `MKT_FUTURES` na `5m`, oraz fallbacki dla `15m`/`30m`/`1h`/`1d`), uruchamiany gdy sesja jest pusta lub zwraca `< 20` świec (weekend / początek sesji).
  - Zwiększono bufor HTTP w PSRAM (`HTTP_BODY_CAP`) z 64 KB do **512 KB** (z ~6,1 MB wolnego PSRAM), żeby 23-godzinne serie futures (zwłaszcza `1m` i `5d`, do ~260 KB) nie ulegały obcięciu.
  - Zmieniono pętlę parsowania świec Yahoo na skanowanie od końca (`rows - 1` w dół) przy zbieraniu `CANDLE_MAX`, dzięki czemu końcowe puste (`null`) wiersze nie wypierają poprawnych świec.
- **Weryfikacja:**
  - Testy hosta Node: `math.test.mjs` `16/16 PASS`, `market.test.mjs` `12/12 PASS`.
  - Kompilacja `arduino-cli` (`esp32s3` QIO/OPI/16M/huge_app): OK (`1 486 203 B` Flash / 47%, `83 012 B` RAM / 25%).
  - **Do wgrania na płytkę** przy kolejnym podłączeniu USB (i potwierdzeniu `"candles_ok": true` dla `US100` w `/api/v1/status`).
- **Plan na kolejną sesję:** dopracowywanie aplikacji towarzyszącej (`..\app\tiny-hardware-preview\`, uruchamianie: `npm --prefix ..\app\tiny-hardware-preview run dev -- --host`).
