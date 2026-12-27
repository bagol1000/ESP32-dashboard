# Odstępstwa od `finboard-handoff/prototyp/Lcd.dc.html` (do synchronizacji podglądu w aplikacji)

Ten dokument rejestruje każde świadome odstępstwo firmware'u stylu **Standard** (ESP32-S3 / LVGL 8.3 / panel ST7701) od prototypu HTML `Lcd.dc.html`, tak aby można było później zrównać podgląd w aplikacji towarzyszącej (`tiny-hardware-preview`).

---

## 1. Wspólna baza (Etap 2)

1. **Strefa robocza `820 × 311` (`y = 0..310`) + czarny pas `y = 311..319` (`9 px`):**
   - W `Lcd.dc.html` ekrany mają pełne `320 px` wysokości, a paski postępu siedzą przy `bottom: 0` (`y = 315..319` i `y = 308..319`).
   - Na ST7701 (`LCD_BOUNCE_LINES = 10`) wiersze `311..319` muszą pozostać czystym `#000000` (stała maska na `lv_layer_top()`), inaczej krawędź bounce-buffera migocze (zwłaszcza w trybie jasnym i na pełnoekranowych alertach).
   - Dolny pasek postępu rotacji (`5 px`) leży na `y = 306..310`; obszar kafelków/tabel to `820 × 306` (`y = 0..305`) lub `820 × 311` pod overlayem paska.
2. **Fonty `Inter Tight` (skonsolidowany zestaw 15 fontów, 4-bpp RLE, tabular `0–9`, polskie znaki):**
   - 35 rozmiarów CSS z `Lcd.dc.html` skonsolidowano do 15 fontów `it_*.c` (`20, 24, 28, 32, 36B, 36N, 44N, 54, 64B, 84N, 88C, 108N, 154N, 168N, 196N`) — łącznie `183.4 KB` `.rodata` z włączonym `LV_USE_FONT_COMPRESSED 1` w `lv_conf.h` (fonty Plakatowe `fb_anton_*`/`fb_archivo_*` pozostały nieskompresowane).
   - Data na zegarze nocnym używa wagi `SemiBold (600)` zamiast `500` (czytelność na ST7701); Komunikat używa `64 px Bold` zamiast `74/88 px` (mieści się w budżecie Flash i lepiej zawija 40-znakowe komunikaty).
3. **Brak przezroczystości (`LV_OPA_COVER` wszędzie):**
   - Wszystkie elementy z `opacity` (`0.72` nagłówki nakładek, `0.4` słupki wolumenu Świec, `rgba(255,255,255,0.4)` kwadracik impact na alertowym Kalendarzu) są pre-miksowane do nieprzezroczystych kolorów RGB (`std_mix_rgb()`).
   - Przyciemnianie jasności realizuje sprzętowy PWM (`lcd_bl_pwm_bsp`), nie warstwa `opacity` w LVGL.
4. **Kolory motywów i trybu jasnego:**
   - Wbudowane 3 motywy (`neon`, `classic`, `colorblind`) używają dokładnych kolorów z `Lcd.dc.html` / `Aplikacja.dc.html` (`PALS`), a tryb jasny ich dokładnych odpowiedników po przyciemnieniu w OKLab (`62%` ku czerni).
   - Dla motywu `custom` w trybie jasnym kolory są przyciemniane proporcjonalnie w `app_config_init()`, a dla Heatmapy dostępna jest pełna funkcja `std_oklab_mix()`.

---

## 2. Watchlist (Etap 3)

1. **Wysokość obszaru kafelków `306 px` (zamiast `320 px`):**
   - Kafelki kończą się na `y = 305`, pod nimi leży `5 px` pasek postępu (`y = 306..310`) i `9 px` czarny pas ochronny ST7701 (`y = 311..319`).
2. **Skonsolidowane rozmiary fontów:**
   - `3×2`: symbol/`%` `28 px` (zamiast `27 px`), cena `44 px` (zamiast `42 px`);
   - `2×2`: symbol/`%` `32 px` (zamiast `30 px`), cena `44 px` (zamiast `48 px`);
   - `4×2`: symbol/`%` `24 px` (zamiast `23 px`), cena `36 px` (zamiast `35 px`);
   - `2×1`: symbol/`%` `36 px` Bold (zamiast `38 px`), cena `84 px`;
   - `1×1` Hero: symbol/`%` `54 px`, cena `108 px` (zamiast `124 px`).
3. **Błysk ceny (zachowana funkcja firmware):** przy zmianie ceny na żywo liczba ceny podświetla się na `900 ms` w kolorze `up`/`down`.
4. **Brak kropek sesji i waluty na kafelku:** zgodnie z `Lcd.dc.html`, a funkcja `screen_watchlist_update_markets()` pozostawiona dla zgodności interfejsu.

---

## 3. Pozostałe ekrany rotacji (Etap 4)

Wszystkie 9 ekranów używają pełnej szerokości `820 × 306` (`y = 0..305`) nad `5 px` paskiem postępu (`y = 306..310`) i czarnym pasem `y = 311..319`, bez starego paska nagłówka i kropek.

1. **Macro (`screen_macro.cpp`):**
   - **VIX:** firmware nie pobiera 40-punktowej serii historycznej VIX — zamiast sztucznego wykresu liniowego wyświetlany jest uczciwy 3-strefowy pasek reżimu (`Spokojnie < 20` / `Nerwowo 20–30` / `Panika ≥ 30`) ze znacznikiem pozycji (z nieliniową skalą `vixScalePos()` z `ui_math.h`).
   - **Crypto Fear & Greed:** firmware udostępnia `value`, `yesterday` i `week_ago` (bez 7 pojedynczych słupków dziennych) — zamiast 7 sztucznych słupków z `Lcd.dc.html` w dolnej linii wyświetlana jest etykieta `Wczoraj X · 7D Y`.
   - Rozmiar VIX to `108 px` (zamiast `104 px`), etykiety nagłówków `24 px` (zamiast `26 px`), łuk F&G `260×260` (pełny półokrąg 180°–360° ze skonsolidowanym fontem `84 px`).
2. **Kalendarz (`screen_calendar.cpp`):**
   - 4 wiersze po `74 px` w `y = 6..302`; prognozy z API są normalizowane na polski zapis (przecinek dziesiętny i uniksowy minus `−`).
   - Przy aktywnym alercie makro (cały wiersz w kolorze `#D8200F`, tekst `#FFFFFF`): nieaktywny kwadracik impact używa pre-miksowanego nieprzezroczystego `#E8796F` (zamiast `rgba(255,255,255,0.4)`), a dzielniki bezpośrednio nad i pod wierszem alertu są chowane.
   - Zachowano istniejącą logikę okna przesuwnego (1 minione + 3 nadchodzące), tryb tygodnia (fallback `Pn 14:30`) i komunikaty pustego stanu z aktualną sesją US po polsku.
3. **Movers (`screen_movers.cpp`):**
   - Zachowano Top 3 zyskujące / Top 3 tracące z bieżącego bufora NASDAQ (`src >= 3`), bez przełącznika liczby wierszy i bez sztucznego paska gdy brak danych.
   - Etykieta `^NDX` (`screen_movers_update_index()`) pozostaje no-op (brak w `Lcd.dc.html`).
   - Wiersze używają `36 px Bold` (symbol i `%`) oraz `24 px` (cena `$`, wyrównana do linii bazowej).
4. **Heatmapa (`screen_heatmap.cpp`):**
   - Domyślny układ 8×4 dla 28 spółek NASDAQ (4 szerokie kafelki `span 2` na indeksach `0, 1, 26, 27` z fontami `36B`/`28`, 24 kafelki `1×1` z fontami `24`/`20N`), z kolorami liczonymi w `std_oklab_mix()` na bazie `COL_HEAT_BASE` i `COL_UP_RAW`/`COL_DOWN_RAW`.
   - Podczas częściowego ładowania (`< 28` spółek) wyświetlane są jednorodne siatki pośrednie (`3×2`, `4×3`, `5×4`, `7×4`), żeby ekran nie był pusty przed pełnym pobraniem.
   - Widok grupowania sektorowego (`isHeatG` z `Lcd.dc.html`) pominięty — firmware nie ma ustawienia ani mapy sektorów dla Heatmapy.
   - Renderowanie odbywa się jednym własnym callbackiem `LV_EVENT_DRAW_MAIN` (zero osobnych obiektów LVGL na 28 kafelków — niższy RAM i szybszy rysunek).
5. **Świece (`screen_chart.cpp`, `widget_candles.cpp`):**
   - Lewy obszar `600 × 306`: 3 poziome linie siatki `2 px` na `y = 66, 134, 202`, świece w `y = 18..224`, wolumen u dołu do `y = 302` w nieprzezroczystym `COL_VOL_BAR` (pre-miks `40% COL_MUTE` na `COL_BG`), linie `EMA 9` (`COL_ACCENT`) i `EMA 20` (`COL_MUTE`) grubości `3 px` (zamiast `4 px` dla większej przejrzystości).
   - Prawy panel `218 × 306` (`x = 602..819`): dynamiczny dobór fontu ceny (`54` / `44` / `36 px`), żeby długie ceny (np. `97 420` lub `0,0042`) nigdy nie wychodziły poza panel; dolna linia `RSI 64 · 5m` (z bieżącym interwałem z ustawień).
6. **Global Pulse (`screen_pulse.cpp`):**
   - Stała płaska siatka `3×2` (jak w `Lcd.dc.html`, bez trybu kart).
   - Firmware pobiera wyłącznie bieżące notowania slotów Pulse (brak 40-punktowej serii historycznej) — zamiast zmyślonej linii sparkline dolna strefa kafelka pokazuje polską etykietę kategorii z `PulseMeta` (`INDEKS` / `SUROWIEC` / `WALUTA` / `OBLIGACJE`).
7. **Earnings (`screen_earnings.cpp`):**
   - Do 5 wierszy w `306 px` (`32 px` SemiBold), polskie dni względne (`dziś` / `jutro` w `COL_ACCENT`, `za N dni`), sesja (`BMO`/`AMC`), formaty EPS i REV po polsku oraz polski stan pusty (`Bez raportów przez N dni`).
8. **Portfel (`screen_portfolio.cpp`):**
   - Lewa kolumna `330 px` (`Portfel`, łączna wartość `$`, łączny P/L `$` i `%`, dolna linia `Dziś +$...`), prawa kolumna `438 px` obsługuje do **8 pozycji** (zgodnie z limitem firmware) z adaptacyjną wysokością wiersza i fontem (`1–4` poz.: `32 px` / `72 px`; `5–6` poz.: `28 px` / `49 px`; `7–8` poz.: `24 px` / `36 px`).
   - Zachowano istniejącą matematykę i sortowanie firmware'u (bez zmyślania przeliczeń FX).
9. **News (`screen_news.cpp`):**
   - 3 lub 4 wiersze (`32 px` lub `28 px`), po lewej polski czas (`4 min`, `1 h`, `teraz`) w `COL_ACCENT`, po prawej nagłówek zawijany do 2 linii (`LV_LABEL_LONG_DOT`, zwężony odstęp między liniami `text_line_space = -5/-3`, żeby 4 wiersze po 2 linie pewnie mieściły się w `306 px`).


