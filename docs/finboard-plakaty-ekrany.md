# Finboard: komplet ekranów plakatowych

Specyfikacja z kodem dla agenta kodującego w projekcie Arduino. ESP32-S3 (8 MB PSRAM), panel ST7701, obraz 820 × 320 px poziomo, LVGL 8.3.

Zakres: **Watchlist 2–8 walorów, Macro, Economic Calendar, NASDAQ Movers, NASDAQ Heatmap, Candles, Pomodoro, Message**.
Watchlist 1×1 (Hero) i Big Mover Alert są w `finboard-plakaty.md`. Oba pliki używają tych samych `fb_core.h` i `fb_core.c`: dodaj je raz i raz wywołaj `fb_init()`.

---

## 0. Instrukcja dla agenta

1. Przeczytaj istniejący projekt: inicjalizacja LVGL i `lv_conf.h`, przełączanie ekranów, źródła danych, zapis ustawień z aplikacji mobilnej, muteks LVGL. **Nie zmieniaj** sieci, warstwy danych ani sterownika panelu.
2. Dodaj pliki z sekcji 7 bez zmian w logice rysowania. Kod kompiluje się jako C i C++, a wersja C była uruchomiona z LVGL 8.3.11 na komputerze (RGB565, kontrola pamięci włączona). **Nie był uruchamiany na ESP32**, więc wydajność trzeba zmierzyć.
3. Wygeneruj fonty (sekcja 6). Ten skrypt zastępuje skrypt z `finboard-plakaty.md`: pliki mają te same nazwy, ale więcej znaków.
4. Napisz adapter: istniejące struktury danych → struktury z `fb_plakaty.h`. Podłącz ustawienia z sekcji 5.
5. Kolejność: `fb_core` + `fb_kit` + Watchlist → Macro → Calendar → Movers i Heatmap → Candles → Pomodoro i Message. Po każdym kroku sprawdź na urządzeniu.
6. Na koniec przejdź listę z sekcji 8.

Gdy liczby w opisie i w kodzie się różnią, wiążący jest kod.

---

## 1. Twarde ograniczenia

- Rysujemy tylko w `y = 0..310`. Wiersze `311..319` zawsze `#000000`.
- Linie i separatory min. 2 px, tekst min. 19 px w tym stylu.
- Bez przezroczystości. Kolory są obcinane do RGB565.
- Wejście na ekran: twarde cięcie. **Wyłącz dla tych ekranów przejście slide.**
- Nic nie błyska całym ekranem. Najszybszy powtarzalny ruch to drżenie cyfr VIX, 6 razy na sekundę, maks. 8 px.
- Teksty: wielkie litery ASCII i minus U+2212. **Wyjątek: Message obsługuje polskie wielkie litery** (Ą Ć Ę Ł Ń Ó Ś Ź Ż). Małe litery zamień na wielkie przed wywołaniem, razem z polskimi (UTF-8). Zwykłe `toupper()` ich nie obsłuży.

---

## 2. Architektura

- `fb_core`: jeden bufor RGB565 820 × 311 w PSRAM pod `lv_canvas`, wypełnienia i tekst.
- `fb_kit`: wspólne klocki. Najważniejszy jest **jeden globalny prostokąt przycinania** (`k_clip`). Animacja działa tak: ustaw przycinanie na mały fragment, narysuj cały kafelek od nowa, odśwież tylko ten fragment.
- Po jednym pliku `.c` na grupę ekranów.

Nie używaj `lv_canvas_draw_*`: każde wywołanie odświeża całą kanwę. Po zmianie pikseli wołaj tylko `fb_dirty()`.

`lv_conf.h`:

```c
#define LV_COLOR_DEPTH 16
#define LV_USE_CANVAS 1
#define LV_FONT_FMT_TXT_LARGE 1   // konieczne dla cyfr 300 px
```

Cykl życia, taki sam dla każdego ekranu:

```c
fb_meta_t m = { "16:42", "TUE 22 DEC", 2, 6, FBS_LIVE };
fb_plakat_end();                       // zwolnij bufor poprzedniego ekranu
fb_macro(&m, &dane);                   // narysuj całość
t_enter = lv_tick_get();
// lv_timer co 33 ms, w wątku LVGL:
fb_macro_tick(lv_tick_elaps(t_enter), 15000);
```

- Działa tick tylko aktywnego ekranu. Prędkości zależą od czasu, nie od liczby klatek.
- Dane są kopiowane przy wywołaniu, więc wskaźniki nie muszą żyć dłużej.
- `fbw_item_t` i `fb_chart_t` mają po kilkaset bajtów. Trzymaj ich tablice jako `static` albo w PSRAM, nie na stosie zadania.
- Zmiana danych na aktywnym ekranie: wywołaj funkcję ekranu ponownie, a zaraz potem tick z niezmienionym `ms`, w tym samym obiegu. Wyjątki z tańszą aktualizacją: `fb_watch_price()` i `fb_calendar_left()`.
- Bufor jest wspólny, więc po zamknięciu overlayu zbuduj poprzedni ekran od nowa.

Pamięć: bufor ekranu 510 KB PSRAM. Bufor pomocniczy: Macro 127 KB, taśmy do ok. 60 KB. Fonty: patrz sekcja 6.

---

## 3. System kolorów

1. **Zielony i czerwony** pokazują tylko kierunek ceny albo nastrój rynku.
2. **Na zielonym czarny tekst, na czerwonym biały.** Kierunek widać też bez rozróżniania barw. Nie odwracaj tej zasady.
3. **Żółty** = czas i uwaga: najbliższe wydarzenie, PAUSED, DONE, VIX ELEVATED, F&G NEUTRAL, EMA9.
4. **Niebieski** = głos urządzenia: Message, pusty kalendarz, ładowanie.
5. **Biały papier** jako tło = tylko Pomodoro.
6. **Czarna stopka** `y = 279..310` łączy się z 9 px czerni.
7. **Upływ czasu ekranu** pokazuje krawędź podziału albo wykres, nigdy osobny pasek.

| Rola | Zielony | Czerwony |
|---|---|---|
| Pole | `#00B565` | `#D8200F` |
| Tekst | `#04140B` | `#FFFFFF` |
| Sylwetka / jej część przebyta | `#00C972` / `#3BF29B` | `#B3180A` / `#8A1006` |
| Mini-świece / część przebyta | `#007A45` / `#3BF29B` | `#8A1006` / `#4A0703` |
| Na czerni (status, liczba) | `#12E07E` | `#FF5A45` |
| Kafelek zamkniętej sesji (tło `#101412`) | `#0B3D27` / `#0F5A38` | `#4A0E08` / `#6E140B` |

Pozostałe: żółty `#FFCF0D` (tekst na nim `#1A1400`), niebieski `#2438E8` (część przebyta `#1626A8`), papier `#F2FFF7`, szary tekst `#A9B8AF`, brak danych `#2B302D`, EMA20 `#8C9BFF`.

---

## 4. Ekrany

### 4.1 Watchlist, 2–8 walorów

| Liczba walorów | Układ | Procent | Ticker | Cena |
|---|---|---|---|---|
| 2 | 2×1 | Anton 182 → 156 → 116 | 64 → 46 → 38 | Anton 38 |
| 3–4 | 2×2 | Anton 116 → 84 → 64 | 46 → 38 → 30 → 24 | Anton 30 |
| 5–6 | 3×2 | Anton 84 (cards: 72) | 38 → 30 | Archivo 19 |
| 7–8 | 4×2 | Anton 72 → 64 | 30 → 24 | Archivo 19 |

Strzałka oznacza dobór po zmierzonej szerokości: pierwszy font, który się mieści. Puste miejsca przy 3, 5 i 7 walorach zostają czarne. 1 walor to `poster_hero()`.

- **Sesja waloru:** pełne koło = OPEN, pół koła = PRE/AFTER, pusty kwadrat = CLOSED. Zamknięty walor ma czarne pole i kolorową liczbę.
- **Świece:** kod łączy do 64 świec w 24 (wąskie kafelki) albo 28. Świeca pełna = wzrost, pusta w środku = spadek.
- **Ruch:** po `fb_watch_price()` blok z ceną odwraca kolory na 350 ms. Nie wywołuj częściej niż co 500 ms na walor.
- **Postęp:** wykresy zapalają się od lewej, krokiem 4 px, przez całą szerokość ekranu.
- **Normalizacja:** `o/h/l/c` to `(cena − min) · 255 / (max − min)`, gdzie min i max są z całego okna. Gdy max = min, wpisz 128.

### 4.2 Macro

- **Lewe pole** (do przekątnej od x = 486 u góry do x = 392 na dole) ma kolor strefy: LOW < 20 zielony, ELEVATED 20–30 żółty, HIGH ≥ 30 czerwony.
- **VIX:** Anton 182 pocięty na 9 pasów po 18 px. Amplituda `0,36 · (VIX/10)²` px, przycięta do 8 px, żeby liczba była czytelna także powyżej 60.
- **Skala VIX:** 0–60 liniowo, aktywna strefa gruba na 16 px, pozostałe 6 px.
- **F&G:** liczba jest naczyniem napełnionym do wartości, poziom lekko faluje. Pod nią skala 0/25/45/55/75/100.
- **Kolory stref F&G:** `#F2321F`, `#FF7A1A`, `#FFCF0D`, `#00C972`, `#3BF29B`.
- **Postęp:** biel rośnie na przekątnej od dołu.
- **Brak danych:** `vix_ok = false` albo `fg_ok = false`, każda strona niezależnie. Brak historii: `-1`.

### 4.3 Economic Calendar

- **Żółty panel** `x = 0..359`: odliczanie (Anton 116 → 84 → 64), nazwa (38 → 30, maks. 2 wiersze), godzina, impact, F i P.
- **Lista:** do 5 pozostałych wydarzeń w kolejności czasu. Minione szare, żółta linia oddziela je od przyszłych. Najbliższego wydarzenia nie wpisuj na listę.
- **Nazwy na liście:** mieści się ok. 26 znaków. Dłuższe kod skraca na granicy słowa, więc dodaj słownik skrótów, np. `CONSUMER CONFIDENCE` → `CONSUMER CONF`.
- **Odliczanie:** `fb_calendar_left(minuty)` co minutę. Kod sam wybiera `42M`, `2H 15M`, `1D 4H`. Wartość 0 to `NOW`: panel robi się czarny z żółtym tekstem.
- **Ruch:** strzałki 45 px/s, poniżej godziny 90 px/s.
- **Postęp:** krawędź panelu (8 px) wypełnia się bielą z góry na dół.
- **Stany puste:** `fb_calendar_empty()` z dwoma wierszami po maks. ok. 14 znaków:

| Stan | Wiersz 1 | Wiersz 2 | `loading` |
|---|---|---|---|
| Brak wydarzeń | `NO UPCOMING` | `US EVENTS` | false |
| Ładowanie | `LOADING` | `CALENDAR` | true |
| Błąd | `CALENDAR` | `UNAVAILABLE` | false |

### 4.4 NASDAQ Movers

- **Granica pól** stoi w miejscu proporcji wzrostów do spadków, ograniczona do 34–66% szerokości. Dokładne liczby są u góry (Anton 116).
- **Wiersze:** szeroka strona (≥ 400 px) ma ticker i cenę obok siebie, wąska jedno pod drugim.
- **Paski siły** są skalowane do największego ruchu z całej szóstki. Wyrastają z granicy w 0,7 s.
- **Ruch:** granica drga o ok. 5 px. **Postęp:** biel rośnie na niej od dołu.

### 4.5 NASDAQ Heatmap

- **28 spółek:** siatka 8×4. Dwie pierwsze i dwie ostatnie mają podwójny kafelek (4 · 2 + 24 = 32 pola).
- **Mniej niż 28:** zwykłe kafelki, 4–7 kolumn zależnie od liczby.
- **Kolejność:** malejąco po zmianie `%`. Sortuje adapter, nie ekran.
- **Progi:** ≤ 0,75, ≤ 1,75, ≤ 3,25, > 3,25. Poniżej 0,05 kafelek neutralny.
- **Ruch i postęp:** ramka 5 px przechodzi przez wszystkie kafelki dokładnie w czasie ekranu.

### 4.6 Candles

- **Panel** `x = 0..249` w kolorze kierunku: ticker, waluta, interwał, cena, zmiana, Range Bar, OHLC.
- **Wykres** `x = 250..737`: do 64 świec, wolumen 32 px, EMA jako linie 3 px, plakietki H i L, przerywana linia ceny.
- **Normalizacja:** `o/h/l/c`, `e9`, `e20` i `y[].pos` w skali 0..1000 dla min–max okna. EMA przytnij do 0..1000. `v` w skali 0..255.
- **`last`:** etykieta ceny na osi, maks. 7 znaków, np. `97,413`. Pełna cena jest w panelu.
- **RSI:** ≥ 70 czerwony, ≤ 30 zielony, reszta biała. `-1` ukrywa etykietę.
- **Ruch:** świece dorysowują się od lewej w 0,6 s, potem płynie tylko linia ceny.
- **Postęp:** do 8 klocków w stopce, aktywny wypełnia się przez `slot_ms` (domyślnie 5000). Po tym czasie wywołaj `fb_candles()` z kolejnym walorem.
- W stopce jest `UPD 16:42` zamiast `UPDATED 16:42`, żeby zmieściły się statusy. Przy długim statusie znika numer strony.

### 4.7 Pomodoro

- **Pozostały czas = biały papier**, którego ubywa z prawej. Cyfry (Anton 300) zmieniają kolor dokładnie na jego krawędzi. Każda cyfra ma stałe pole 150 px, więc liczba nie skacze.
- `POMO_PAUSED`: żółta taśma 56 px, 30 px/s. `POMO_DONE`: żółte pole, `DONE!`, 5 klocków zapalanych kolejno.
- Zmiana stanu: wywołaj `fb_plakat_end()` i `fb_pomodoro()` od nowa.
- `label` do ok. 22 znaków, `info` np. `25 MIN SESSION   16:42`.

### 4.8 Message

- Rozmiar tekstu dobiera się sam: Anton 116 → 84 → 64 → 46, 1–3 wiersze.
- Samotny myślnik między spacjami staje się końcem wiersza: `SPOTKANIE DO 15:00 - NIE PRZESZKADZAĆ` to dwa wiersze. Myślnik `—` zamień wcześniej na `-`.
- `total_ms > 0`: kurczący się pasek i `14:32 LEFT`. `total_ms = 0`: `PINNED` i wolna taśma.
- `left_ms` nie może być większe niż `total_ms`.

---

## 5. Ustawienia z aplikacji mobilnej

Styl kafelków i rodzaj wykresu to **dwa niezależne ustawienia**, więc działają wszystkie cztery połączenia, w każdym układzie od 2×1 do 4×2.

| Ustawienie | Wartości | Domyślnie | Pole w kodzie |
|---|---|---|---|
| Styl kafelków | `grid` / `cards` | `grid` | `fbw_style_t.cards` |
| Wykres w kafelku | `line` / `candles` | `line` | `fbw_style_t.candles` |
| Wolumen na Candles | on / off | on | `fb_chart_t.vol` |
| EMA9 i EMA20 | on / off | on | `fb_chart_t.ema` |
| RSI | on / off | on | `fb_chart_t.rsi = -1` ukrywa |

- Jeśli projekt ma już klucze dla tych opcji, użyj ich. Nie twórz drugich.
- Zapisz wybór w NVS, żeby przetrwał restart.
- Po zmianie ustawienia odśwież od razu, gdy Watchlist jest na ekranie: `fb_watch()` i `fb_watch_tick()` z niezmienionym `ms`.
- Nieznana lub brakująca wartość = domyślna.
- W aplikacji przy opcji świec warto dopisać: „Przy 5–8 walorach czytelniejsza jest sylwetka”, bo w małych kafelkach liczba zasłania część świec.

---

## 6. Fonty

**Anton** i **Archivo** z Google Fonts, licencja OFL. Wymagane: `node`, `python3`.

```bash
mkdir -p fonts && npm init -y && npm i lv_font_conv@1.5.3
python3 -m pip install fonttools          # na nowszym Ubuntu w venv
B=https://raw.githubusercontent.com/google/fonts/main/ofl
curl -Lo Anton-Regular.ttf "$B/anton/Anton-Regular.ttf"
curl -Lo Archivo.ttf       "$B/archivo/Archivo%5Bwdth,wght%5D.ttf"
for w in 700 800; do python3 -m fontTools.varLib.instancer Archivo.ttf wdth=100 wght=$w -o Archivo-$w.ttf; done

C="npx lv_font_conv --bpp 4 --no-compress --format lvgl --lv-include lvgl.h"
NUM="0x2B,0x2D,0x2E,0x30-0x39,0x2212"
ASC="0x20-0x5A,0x2212"
PL="0xD3,0x104,0x106,0x118,0x141,0x143,0x15A,0x179,0x17B"
$C --font Anton-Regular.ttf --size 300 -r $NUM,0x21,0x3A,0x44,0x45,0x4E,0x4F -o fonts/fb_anton_300.c
$C --font Anton-Regular.ttf --size 182 -r $NUM,0x25 -o fonts/fb_anton_182.c
$C --font Anton-Regular.ttf --size 156 -r $NUM,0x25 -o fonts/fb_anton_156.c
for s in 116 84 64 46; do $C --font Anton-Regular.ttf --size $s -r $ASC,$PL -o fonts/fb_anton_$s.c; done
$C --font Anton-Regular.ttf --size 72 -r $NUM -o fonts/fb_anton_72.c
$C --font Anton-Regular.ttf --size 50 -r 0x2C,0x2E,0x30-0x39 -o fonts/fb_anton_50.c
for s in 38 30 24; do $C --font Anton-Regular.ttf --size $s -r $ASC -o fonts/fb_anton_$s.c; done
$C --font Archivo-700.ttf --size 19 -r $ASC -o fonts/fb_archivo_19.c
$C --font Archivo-800.ttf --size 24 -r $ASC -o fonts/fb_archivo_24.c
# tylko dla Hero i Big Mover Alert (finboard-plakaty.md)
$C --font Anton-Regular.ttf --size 240 -r $NUM -o fonts/fb_anton_240.c
$C --font Anton-Regular.ttf --size 82 -r 0x25,0x2E,0x30-0x39,0x41-0x5A -o fonts/fb_anton_82.c
for s in 26 34; do $C --font Archivo-800.ttf --size $s -r $ASC -o fonts/fb_archivo_$s.c; done
```

Skopiuj `fonts/*.c` do folderu szkicu. `--bpp 4` i `--no-compress` są obowiązkowe.

Rozmiar we flash: fonty dla tego pliku ok. 780 KB. Razem z czterema dodatkowymi dla Hero i Alertu ok. 980 KB. Sprawdź partycję aplikacji. Największy jest `fb_anton_300` (256 KB).

---

## 7. Kod

`fb_core.h` i `fb_core.c` są identyczne jak w `finboard-plakaty.md`.

### `fb_core.h`

```c
// fb_core.h - wspólny bufor RGB565 + rysowanie. Działa z LVGL 8.3, C i C++.
#pragma once
#include <lvgl.h>
#ifdef __cplusplus
extern "C" {
#endif
#define FB_W 820
#define FB_H 311              // y = 311..319 zostaje czarne, nigdy tam nie rysujemy
#define FB_HEX(h) lv_color_make((uint8_t)((h) >> 16), (uint8_t)((h) >> 8), (uint8_t)(h))

typedef struct { lv_color_t *px; int w, h; } fb_t;   // dowolny bufor: ekran albo pasek pomocniczy
extern fb_t fb;                                      // ekran

void fb_init(lv_obj_t *parent);
fb_t fb_new(int w, int h);                           // bufor w PSRAM
void fb_free(fb_t *t);
void fb_dirty(int x, int y, int w, int h);           // odśwież TYLKO ten prostokąt
void fb_fill(fb_t *t, int x, int y, int w, int h, lv_color_t c);
void fb_disc(fb_t *t, int cx, int cy, float r, lv_color_t c);
int  fb_text_w(const lv_font_t *f, const char *s, int ls);
// base = linia bazowa pisma; clip może być NULL; s256 = skala pionowa (256 = 1.0) względem wiersza my
int  fb_text(fb_t *t, const lv_font_t *f, const char *s, int x, int base, int ls,
             lv_color_t c, const lv_area_t *clip, int my, int s256);
#define FB_TEXT(f, s, x, base, ls, hex)  fb_text(&fb, f, s, x, base, ls, FB_HEX(hex), NULL, 0, 256)
#ifdef __cplusplus
}
#endif
```

### `fb_core.c`

```c
#include "fb_core.h"
#include <math.h>
#include <stdlib.h>
#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#define FB_ALLOC(n) heap_caps_malloc((n), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define FB_FREE(p)  heap_caps_free(p)
#else
#define FB_ALLOC(n) malloc(n)
#define FB_FREE(p)  free(p)
#endif

fb_t fb;
static lv_obj_t *cv;

fb_t fb_new(int w, int h) {
    fb_t t; t.w = w; t.h = h;
    t.px = (lv_color_t *)FB_ALLOC((size_t)w * h * sizeof(lv_color_t));
    LV_ASSERT_MALLOC(t.px);
    return t;
}
void fb_free(fb_t *t) { if (t->px) FB_FREE(t->px); t->px = NULL; }

void fb_init(lv_obj_t *parent) {
    fb = fb_new(FB_W, FB_H);
    fb_fill(&fb, 0, 0, FB_W, FB_H, FB_HEX(0x000000));
    cv = lv_canvas_create(parent);
    lv_canvas_set_buffer(cv, fb.px, FB_W, FB_H, LV_IMG_CF_TRUE_COLOR);
    lv_obj_set_pos(cv, 0, 0);
}
void fb_dirty(int x, int y, int w, int h) {
    lv_area_t a;
    a.x1 = cv->coords.x1 + x; a.y1 = cv->coords.y1 + y; a.x2 = a.x1 + w - 1; a.y2 = a.y1 + h - 1;
    lv_obj_invalidate_area(cv, &a);
}
void fb_fill(fb_t *t, int x, int y, int w, int h, lv_color_t c) {
    int x2 = LV_MIN(x + w, t->w), y2 = LV_MIN(y + h, t->h);
    x = LV_MAX(x, 0); y = LV_MAX(y, 0);
    if (x >= x2) return;
    for (; y < y2; y++) lv_color_fill(t->px + y * t->w + x, c, x2 - x);
}
void fb_disc(fb_t *t, int cx, int cy, float r, lv_color_t c) {
    int R = (int)r + 1;
    for (int y = cy - R; y <= cy + R; y++) for (int x = cx - R; x <= cx + R; x++) {
        if (x < 0 || y < 0 || x >= t->w || y >= t->h) continue;
        float d = r + .5f - sqrtf((float)((x - cx) * (x - cx) + (y - cy) * (y - cy)));
        if (d <= 0) continue;
        lv_color_t *p = t->px + y * t->w + x;
        *p = d >= 1 ? c : lv_color_mix(c, *p, (uint8_t)(d * 255));
    }
}
int fb_text_w(const lv_font_t *f, const char *s, int ls) {
    uint32_t i = 0, ch = _lv_txt_encoded_next(s, &i); int w = 0;
    while (ch) { uint32_t n = _lv_txt_encoded_next(s, &i); w += lv_font_get_glyph_width(f, ch, n) + ls; ch = n; }
    return w;
}
// Wymaga fontów 4 bpp bez kompresji (lv_font_conv --bpp 4 --no-compress).
int fb_text(fb_t *t, const lv_font_t *f, const char *s, int x, int base, int ls,
            lv_color_t c, const lv_area_t *clip, int my, int s256) {
    int cx1 = 0, cy1 = 0, cx2 = t->w - 1, cy2 = t->h - 1;
    if (clip) { cx1 = LV_MAX(cx1, clip->x1); cy1 = LV_MAX(cy1, clip->y1);
                cx2 = LV_MIN(cx2, clip->x2); cy2 = LV_MIN(cy2, clip->y2); }
    uint32_t i = 0, ch = _lv_txt_encoded_next(s, &i);
    while (ch) {
        uint32_t nx = _lv_txt_encoded_next(s, &i);
        lv_font_glyph_dsc_t g;
        if (lv_font_get_glyph_dsc(f, &g, ch, nx)) {
            const uint8_t *bm = lv_font_get_glyph_bitmap(f, ch);
            int gx = x + g.ofs_x, gy = base - g.box_h - g.ofs_y;
            int xa = LV_MAX(gx, cx1), xb = LV_MIN(gx + g.box_w - 1, cx2);
            int ya = cy1, yb = cy2;
            if (s256 == 256) { ya = LV_MAX(ya, gy); yb = LV_MIN(yb, gy + g.box_h - 1); }
            if (bm && g.box_w && xa <= xb && s256 > 0) for (int y = ya; y <= yb; y++) {
                int sy = s256 == 256 ? y : my + (int)floorf((y - my + .5f) * 256.f / s256);
                int r = sy - gy;
                if (r < 0 || r >= g.box_h) continue;
                lv_color_t *d = t->px + y * t->w + xa;
                uint32_t k = (uint32_t)r * g.box_w + (xa - gx);
                for (int xx = xa; xx <= xb; xx++, k++, d++) {
                    uint8_t a = (k & 1) ? (bm[k >> 1] & 15) : (bm[k >> 1] >> 4);
                    if (a == 15) *d = c; else if (a) *d = lv_color_mix(c, *d, (uint8_t)(a * 17));
                }
            }
            x += g.adv_w + ls;
        }
        ch = nx;
    }
    return x;
}
```

### `fb_plakaty.h`

```c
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
    bool vix_ok, fg_ok;
    float vix; char vix_chg[20];                           // "-1.2 (-6.8%)"
    int fg, fg_yest, fg_7d;                                // 0..100; yest/7d = -1 gdy brak
} fb_macro_t;
void fb_macro(const fb_meta_t *m, const fb_macro_t *d);
void fb_macro_tick(uint32_t ms, uint32_t slot_ms);

// ---- 3. CALENDAR ----
typedef struct { char day[4], time[6], name[48], fcst[10], prev[10]; uint8_t impact; bool past; } fb_event_t;  // day "" = dziś, impact 2/3
void fb_calendar(const fb_meta_t *m, bool week, const fb_event_t *next, int min_left, const fb_event_t *rows, int n);  // rows: do 5, bez next, rosnąco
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
#ifdef __cplusplus
}
#endif
```

### `fb_kit.h`

```c
// fb_kit.h - wspólne klocki plakatów. Wszystko respektuje jeden prostokąt przycinania (k_clip).
#pragma once
#include "fb_plakaty.h"
#ifdef __cplusplus
extern "C" {
#endif
#define K_YEL  0xFFCF0D
#define K_BLU  0x2438E8
#define K_GRY  0xA9B8AF
#define K_WHT  0xFFFFFF
#define K_BLK  0x000000
#define K_BOT  279            // stopka: y = 279..310
typedef struct { uint32_t field, shape, prog, cbase, cprog, ink, live; } k_pal_t;
extern const k_pal_t K_UP, K_DN;                           // zielony: czarny tekst, czerwony: biały tekst
LV_FONT_DECLARE(fb_anton_300) LV_FONT_DECLARE(fb_anton_182) LV_FONT_DECLARE(fb_anton_156) LV_FONT_DECLARE(fb_anton_116)
LV_FONT_DECLARE(fb_anton_84) LV_FONT_DECLARE(fb_anton_72) LV_FONT_DECLARE(fb_anton_64) LV_FONT_DECLARE(fb_anton_50) LV_FONT_DECLARE(fb_anton_46)
LV_FONT_DECLARE(fb_anton_38) LV_FONT_DECLARE(fb_anton_30) LV_FONT_DECLARE(fb_anton_24) LV_FONT_DECLARE(fb_archivo_19) LV_FONT_DECLARE(fb_archivo_24)

void k_clip(int x, int y, int w, int h);                   // ustaw przycinanie
void k_noclip(void);
void k_fill(int x, int y, int w, int h, uint32_t c);
int  k_txt(const lv_font_t *f, const char *s, int x, int base, int ls, uint32_t c);      // do lewej, zwraca koniec
void k_txr(const lv_font_t *f, const char *s, int xr, int base, int ls, uint32_t c);     // do prawej
void k_txc(const lv_font_t *f, const char *s, int xc, int base, int ls, uint32_t c);     // wyśrodkowany
int  k_cap(const lv_font_t *f);                            // wysokość wersalika w px
const lv_font_t *k_fit(const char *s, int ls, int max, const lv_font_t *const *f, int n);   // pierwszy font, który się mieści
const char *k_num(char *o, size_t cap, const char *s);     // '-' -> U+2212
void k_tri(int cx, int y, int hw, int h, bool down, uint32_t c);
void k_impact(int x, int base, int n, uint32_t on, uint32_t off);
void k_footer(const fb_meta_t *m, const char *title);      // title == NULL: tylko tło, zegar i status
void k_dot(int x, int y, uint32_t ms, uint32_t c, uint32_t bg);   // pulsująca kropka
void k_footer_tick(uint32_t ms);
const char *k_status(fb_status_t s, uint32_t *c);
void k_tape(const lv_font_t *f, const char *s, int y, int h, int base, uint32_t fg, uint32_t bg);  // przygotuj taśmę
void k_tape_tick(uint32_t ms, int px_s);
extern fb_t k_strip;                                       // bufor pomocniczy (taśma albo cyfry VIX)
#ifdef __cplusplus
}
#endif
```

### `fb_kit.c`

```c
#include "fb_kit.h"
#include <string.h>
#include <stdio.h>
#include <math.h>
const k_pal_t K_UP = { 0x00B565, 0x00C972, 0x3BF29B, 0x007A45, 0x3BF29B, 0x04140B, 0x12E07E };
const k_pal_t K_DN = { 0xD8200F, 0xB3180A, 0x8A1006, 0x8A1006, 0x4A0703, 0xFFFFFF, 0xFF5A45 };
fb_t k_strip;
static lv_area_t C = { 0, 0, FB_W - 1, FB_H - 1 };
void fb_plakat_end(void) { fb_free(&k_strip); }

void k_clip(int x, int y, int w, int h) {
    C.x1 = LV_MAX(x, 0); C.y1 = LV_MAX(y, 0); C.x2 = LV_MIN(x + w, FB_W) - 1; C.y2 = LV_MIN(y + h, FB_H) - 1;
}
void k_noclip(void) { k_clip(0, 0, FB_W, FB_H); }
void k_fill(int x, int y, int w, int h, uint32_t c) {
    int x2 = LV_MIN(x + w - 1, C.x2), y2 = LV_MIN(y + h - 1, C.y2); x = LV_MAX(x, C.x1); y = LV_MAX(y, C.y1);
    if (x <= x2 && y <= y2) fb_fill(&fb, x, y, x2 - x + 1, y2 - y + 1, FB_HEX(c));
}
int k_txt(const lv_font_t *f, const char *s, int x, int base, int ls, uint32_t c) { return fb_text(&fb, f, s, x, base, ls, FB_HEX(c), &C, 0, 256); }
void k_txr(const lv_font_t *f, const char *s, int xr, int base, int ls, uint32_t c) { k_txt(f, s, xr - fb_text_w(f, s, ls), base, ls, c); }
void k_txc(const lv_font_t *f, const char *s, int xc, int base, int ls, uint32_t c) { k_txt(f, s, xc - fb_text_w(f, s, ls) / 2, base, ls, c); }
int k_cap(const lv_font_t *f) { lv_font_glyph_dsc_t g; return lv_font_get_glyph_dsc(f, &g, '1', 0) ? g.box_h + g.ofs_y : f->line_height; }
const lv_font_t *k_fit(const char *s, int ls, int max, const lv_font_t *const *f, int n) {
    for (int i = 0; i < n - 1; i++) if (fb_text_w(f[i], s, ls) <= max) return f[i];
    return f[n - 1];
}
const char *k_num(char *o, size_t cap, const char *s) {
    size_t k = 0; for (; *s && k + 4 < cap; s++) { if (*s == '-') { memcpy(o + k, "\xE2\x88\x92", 3); k += 3; } else o[k++] = *s; }
    o[k] = 0; return o;
}
void k_tri(int cx, int y, int hw, int h, bool down, uint32_t c) {
    for (int r = 0; r < h; r++) { int w = (down ? h - r : r + 1) * hw / h; k_fill(cx - w, y + r, 2 * w, 1, c); }
}
void k_impact(int x, int base, int n, uint32_t on, uint32_t off) { for (int k = 0; k < 3; k++) k_fill(x + k * 8, base - 6 - k * 5, 6, 6 + k * 5, k < n ? on : off); }

static uint32_t f_col; static int f_x, f_q;
const char *k_status(fb_status_t s, uint32_t *c) {
    static const struct { const char *t; uint32_t c; } S[] = { {"LIVE",0x12E07E}, {"PRE-MARKET",K_YEL}, {"AFTER-HOURS",K_YEL}, {"MARKET CLOSED",0x8A948E}, {"DELAYED",K_YEL}, {"ONLINE",0x12E07E}, {"OFFLINE",0xFF5A45} };
    if (c) *c = S[s].c;
    return S[s].t;
}
void k_dot(int x, int y, uint32_t ms, uint32_t c, uint32_t bg) {
    int q = (int)lroundf((4.6f + sinf(ms * .004f) * 1.4f) * 4);
    if (q == f_q) return;
    f_q = q; fb_fill(&fb, x - 7, y - 7, 15, 15, FB_HEX(bg)); fb_disc(&fb, x, y, q / 4.f, FB_HEX(c)); fb_dirty(x - 7, y - 7, 15, 15);
}
void k_footer(const fb_meta_t *m, const char *title) {
    const char *s = k_status(m->status, &f_col); char b[32];
    k_fill(0, K_BOT, FB_W, FB_H - K_BOT, K_BLK);
    k_txt(&fb_archivo_19, m->clock, 14, 302, 0, K_WHT);
    k_txr(&fb_archivo_19, s, 806, 302, 0, f_col); f_x = 806 - fb_text_w(&fb_archivo_19, s, 0) - 15; f_q = -1;
    if (!title) return;
    k_txt(&fb_archivo_19, m->date, 72, 302, 0, K_GRY);
    snprintf(b, sizeof b, "%s %d/%d", title, m->page, m->pages); k_txc(&fb_archivo_19, b, 410, 302, 0, K_GRY);
}
void k_footer_tick(uint32_t ms) { k_dot(f_x, 295, ms, f_col, K_BLK); }

static int t_y, t_h; static uint32_t t_o;
void k_tape(const lv_font_t *f, const char *s, int y, int h, int base, uint32_t fg, uint32_t bg) {
    int w = LV_MAX(fb_text_w(f, s, 0), 1);
    fb_free(&k_strip); k_strip = fb_new(w, h); t_y = y; t_h = h; t_o = 0xFFFFFFFF;
    fb_fill(&k_strip, 0, 0, w, h, FB_HEX(bg)); fb_text(&k_strip, f, s, 0, base - y, 0, FB_HEX(fg), NULL, 0, 256);
}
void k_tape_tick(uint32_t ms, int px_s) {
    uint32_t o0 = (uint32_t)((uint64_t)ms * px_s / 1000) % (uint32_t)k_strip.w;
    if (o0 == t_o) return;
    t_o = o0;
    for (int y = 0; y < t_h; y++) { lv_color_t *d = fb.px + (t_y + y) * FB_W, *s = k_strip.px + y * k_strip.w;
        for (int x = 0, o = (int)o0; x < FB_W; ) { int n = LV_MIN(FB_W - x, k_strip.w - o); memcpy(d + x, s + o, (size_t)n * sizeof(lv_color_t)); x += n; o = 0; } }
    fb_dirty(0, t_y, FB_W, t_h);
}
```

### `fb_watch.c`

```c
// 1. WATCHLIST: 2x1, 2x2, 3x2, 4x2; grid albo cards; sylwetka albo świece
#include "fb_kit.h"
#include <string.h>
static fbw_item_t it[8]; static fbw_style_t st; static int N, cols, rows, prog; static int16_t top[8][410];
static uint32_t flash[8]; static bool fl_on[8]; static uint32_t now_ms;
typedef struct { int x, y, w, h; } box_t;
static box_t box(int i) {
    box_t b; int c = i % cols, r = i / cols, g = st.cards ? 8 : 0;
    if (g) { int W = FB_W - g; b.x = g + c * W / cols; b.w = W / cols - g; b.h = (K_BOT - g * rows) / rows; b.y = g + r * (b.h + g); }
    else { b.x = c * FB_W / cols; b.w = (c + 1) * FB_W / cols - b.x; b.y = r * K_BOT / rows; b.h = (r + 1) * K_BOT / rows - b.y; }
    return b;
}
// szerokość pola wykresu: w dużych kafelkach świece nie wchodzą pod cenę
static int chart_w(const box_t *b) { return st.candles && b->w >= 380 && b->h < 200 ? b->w - 130 : b->w; }
static void agg(const fbw_item_t *t, int k, int m, int *o, int *h, int *l, int *c) {   // połącz n świec w m
    int a = k * t->n / m, z = LV_MAX(a + 1, (k + 1) * t->n / m);
    *o = t->o[a]; *c = t->c[z - 1]; *h = 0; *l = 255;
    for (int i = a; i < z; i++) { *h = LV_MAX(*h, t->h[i]); *l = LV_MIN(*l, t->l[i]); }
}
static void tile(int i) {
    const fbw_item_t *t = &it[i]; box_t b = box(i); char pc[16]; k_num(pc, sizeof pc, t->pct);
    bool up = t->pct[0] != '-', shut = t->sess == FBW_SHUT; const k_pal_t *p = up ? &K_UP : &K_DN;
    uint32_t ink = shut ? p->live : p->ink, sub = shut ? 0xC9D3CD : ink, fld = shut ? 0x101412 : p->field;
    uint32_t c0 = shut ? (up ? 0x0B3D27 : 0x4A0E08) : st.candles ? p->cbase : p->shape, c1 = shut ? (up ? 0x0F5A38 : 0x6E140B) : st.candles ? p->cprog : p->prog;
    bool tall = b.h >= 200, big = !tall && b.w >= 380, wide = !tall && !big && b.w > 240;
    int y0 = b.y + b.h, H = b.h * (tall || big ? 70 : 64) / 100 - 6, cw = chart_w(&b);
    k_fill(b.x, b.y, b.w, b.h, fld);
    if (!st.candles) for (int x = 0; x < b.w; x++) k_fill(b.x + x, top[i][x], 1, y0 - top[i][x], b.x + x < prog ? c1 : c0);
    else {
        int m = LV_MIN(t->n, b.w < 300 ? 24 : 28), s = LV_MAX(cw / m, 5), bw = s - 2;
        for (int k = 0; k < m; k++) {
            int o, h, l, c; agg(t, k, m, &o, &h, &l, &c);
            int x = b.x + k * s, yh = y0 - 4 - h * H / 255, yl = y0 - 4 - l * H / 255, ya = y0 - 4 - LV_MAX(o, c) * H / 255, bh = LV_MAX(LV_ABS(o - c) * H / 255, 3);
            for (int q = 0; q < bw; q++) { uint32_t col = x + q < prog ? c1 : c0;      // wzrost pełny, spadek pusty w środku
                if (q == bw / 2 - 1 || q == bw / 2) k_fill(x + q, yh, 1, yl - yh, col);
                k_fill(x + q, ya, 1, bh, col);
                if (c < o && bh > 6 && bw > 5 && q > 1 && q < bw - 2) k_fill(x + q, ya + 2, 1, bh - 4, fld); }
        }
    }
    int pad = b.w < 300 ? 12 : 16, X = b.x + pad, R = b.x + b.w - pad, mx = R - 8, my, px, pb, pw; const lv_font_t *pf, *f;
    static const lv_font_t *const S_T[] = { &fb_anton_30, &fb_anton_24 }, *const S_W[] = { &fb_anton_38, &fb_anton_30 }, *const S_B[] = { &fb_anton_46, &fb_anton_38, &fb_anton_30, &fb_anton_24 },
        *const S_H[] = { &fb_anton_64, &fb_anton_46, &fb_anton_38 }, *const P_B[] = { &fb_anton_116, &fb_anton_84, &fb_anton_64 }, *const P_H[] = { &fb_anton_182, &fb_anton_156, &fb_anton_116 }, *const P_N[] = { &fb_anton_72, &fb_anton_64 };
    if (tall) {
        f = k_fit(pc, -3, b.w - 78, P_H, 3); int yb = b.y + b.h - 22, e = k_txt(f, pc, X, yb, -3, ink); k_txt(&fb_anton_46, "%", e + 4, yb - k_cap(f) + 39, 0, ink);
        k_txt(k_fit(t->sym, 0, R - X - fb_text_w(&fb_anton_38, t->price, 0) - 14, S_H, 3), t->sym, X, b.y + 66, 0, ink);
        pf = &fb_anton_38; pb = b.y + 47; k_txr(&fb_archivo_19, t->cur, R - 22, b.y + 74, 0, sub); my = b.y + 67;
    } else if (big) {
        const lv_font_t *sf = k_fit(t->sym, 0, 104, S_B, 4); int side = LV_MAX(fb_text_w(sf, t->sym, 0), fb_text_w(&fb_anton_30, t->price, 0));
        f = k_fit(pc, -2, R - X - side - 40, P_B, 3); int yb = b.y + b.h - 19, e = k_txt(f, pc, X, yb, -2, ink); k_txt(&fb_anton_30, "%", e + 3, yb - k_cap(f) + 26, 0, ink);
        k_txr(sf, t->sym, R, b.y + 52, 0, ink);
        pf = &fb_anton_30; pb = b.y + 90; k_txr(&fb_archivo_19, t->cur, R - 22, b.y + 117, 0, sub); my = b.y + 110;
    } else {
        f = wide ? (st.cards ? &fb_anton_72 : &fb_anton_84) : st.cards ? &fb_anton_64 : k_fit(pc, -2, b.w - 46, P_N, 2);
        int yb = b.y + b.h - (st.cards ? 9 : 11), e = k_txt(f, pc, X - 2, yb, -2, ink); k_txt(&fb_anton_24, "%", e, yb - k_cap(f) + 21, 0, ink);
        k_txt(k_fit(t->sym, 0, b.w - 92, wide ? S_W : S_T, 2), t->sym, X, b.y + (wide ? 41 : 36), 0, ink);
        pf = &fb_archivo_19; pb = b.y + (wide ? (st.cards ? 49 : 52) : st.cards ? 57 : 59); k_txr(&fb_archivo_19, t->cur, R - 22, b.y + 27, 0, sub); my = b.y + 20;
    }
    pw = fb_text_w(pf, t->price, 0); px = tall || big || wide ? R - pw : X;
    if (fl_on[i]) { int hh = k_cap(pf); k_fill(px - 6, pb - hh - 4, pw + 12, hh + 8, ink); }
    k_txt(pf, t->price, px, pb, 0, fl_on[i] ? fld : ink);
    // sesja: pełne koło = otwarta, pół = pre/after, pusty kwadrat = zamknięta
    for (int dy = -7; dy <= 7; dy++) for (int dx = -7; dx <= 7; dx++) { int r2 = dx * dx + dy * dy; bool on;
        if (t->sess == FBW_OPEN) on = r2 <= 44; else if (t->sess == FBW_EXT) on = r2 <= 44 && (r2 >= 20 || dx < 0); else on = LV_ABS(dx) >= 4 || LV_ABS(dy) >= 4;
        if (on) k_fill(mx + dx, my + dy, 1, 1, ink); }
}
void fb_watch(const fb_meta_t *m, const fbw_item_t *items, int n, fbw_style_t style) {
    N = LV_MIN(n, 8); st = style; cols = N <= 4 ? 2 : N <= 6 ? 3 : 4; rows = N <= 2 ? 1 : 2; prog = 0;
    memcpy(it, items, sizeof(fbw_item_t) * N); memset(fl_on, 0, sizeof fl_on);
    k_noclip(); k_fill(0, 0, FB_W, FB_H, K_BLK);
    for (int i = 0; i < N; i++) { box_t b = box(i); int H = b.h * (b.h >= 200 || b.w >= 380 ? 70 : 64) / 100 - 6;
        for (int x = 0; x < b.w; x++) { int u = x * (it[i].n - 1) * 256 / (b.w - 1), k = LV_MIN(u >> 8, it[i].n - 2), f = u - k * 256;   // sylwetka z cen zamknięcia
            int v = it[i].c[k] * (256 - f) + it[i].c[k + 1] * f; top[i][x] = (int16_t)(b.y + b.h - 6 - v / 256 * H * 94 / 25500); }
        tile(i); }
    k_footer(m, "WATCHLIST"); fb_dirty(0, 0, FB_W, FB_H);
}
static void redraw(int i, int x, int y, int w, int h) { k_clip(x, y, w, h); tile(i); k_noclip(); fb_dirty(x, y, w, h); }
void fb_watch_price(int i, const char *price, const char *pct) {
    if (i < 0 || i >= N) return;
    lv_snprintf(it[i].price, sizeof it[i].price, "%s", price); lv_snprintf(it[i].pct, sizeof it[i].pct, "%s", pct);
    fl_on[i] = true; flash[i] = now_ms + 350; box_t b = box(i); redraw(i, b.x, b.y, b.w, b.h);
}
void fb_watch_tick(uint32_t ms, uint32_t slot) {
    now_ms = ms;
    for (int i = 0; i < N; i++) if (fl_on[i] && ms >= flash[i]) { fl_on[i] = false; box_t b = box(i); redraw(i, b.x, b.y, b.w, LV_MIN(b.h, 100)); }
    int p = LV_MIN((int)((uint64_t)ms * FB_W / slot) & ~3, FB_W);
    if (p > prog) { int a = prog; prog = p;
        for (int i = 0; i < N; i++) { box_t b = box(i); int x1 = LV_MAX(a, b.x), x2 = LV_MIN(p, b.x + b.w); if (x1 < x2) redraw(i, x1, b.y, x2 - x1, b.h); } }
    k_footer_tick(ms);
}
```

### `fb_macro.c`

```c
// 2. MACRO: pole w kolorze strefy VIX, liczba F&G jako naczynie, przekątna jako zegar
#include "fb_kit.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
static fb_macro_t d; static uint32_t fld, ink, fgc, dotc; static int prog, amp, last_k, lvl, fx; static int8_t off[9]; static const lv_font_t *fnt; static char num[8];
#define EX(y)  (486 - (y) * 94 / 311)          // krawędź przekątnej w wierszu y
#define SX(v)  (14 + (int)(LV_MIN((v), 60.f) * 6.1f))
#define GX(v)  (468 + (v) * 338 / 100)
#define NUM_Y  78
#define SL_H   18                               // 9 pasów po 18 px
#define VW     400                              // cyfry VIX nigdy nie sięgają przekątnej
#define G_TOP  90
#define G_BOT  246
static void edge(int y1, int y2, uint32_t c) { for (int y = y1; y < y2; y++) k_fill(EX(y) - 5, y, 10, 1, c); }
static void slice(int i) {
    lv_color_t f = FB_HEX(fld);
    for (int r = 0; r < SL_H; r++) { lv_color_t *o = fb.px + (NUM_Y + i * SL_H + r) * FB_W, *s = k_strip.px + (i * SL_H + r) * VW;
        for (int x = 0; x < VW; x++) { int q = x - off[i]; o[x] = q < 0 || q >= VW ? f : s[q]; } }
    fb_dirty(0, NUM_Y + i * SL_H, VW, SL_H);
}
static void glass(int y1, int y2, uint32_t ms) {                     // liczba F&G: poniżej fali kolor, powyżej grafit
    int w = fb_text_w(fnt, num, 0);
    for (int x = 0; x < w; x += 6) { int lv = lvl + (int)lroundf(sinf(x * .05f + ms * .0024f) * 3.5f);
        k_clip(fx + x, y1, 6, y2 - y1); k_fill(fx + x, y1, 6, y2 - y1, K_BLK);
        int a = LV_CLAMP(y1, lv, y2);
        if (a > y1) { k_clip(fx + x, y1, 6, a - y1); k_txt(fnt, num, fx, G_BOT, 0, 0x343B37); }
        if (a < y2) { k_clip(fx + x, a, 6, y2 - a); k_txt(fnt, num, fx, G_BOT, 0, fgc); } }
    k_noclip(); fb_dirty(fx, y1, w, y2 - y1);
}
void fb_macro(const fb_meta_t *m, const fb_macro_t *in) {
    static const char *const G1[] = { "EXTREME", "FEAR", "NEUTRAL", "GREED", "EXTREME" }, *const G2[] = { "FEAR", "", "", "", "GREED" };
    static const uint32_t GC[] = { 0xF2321F, 0xFF7A1A, K_YEL, 0x00C972, 0x3BF29B };
    static const lv_font_t *const LF[] = { &fb_anton_46, &fb_anton_38, &fb_anton_30 }, *const NF[] = { &fb_anton_182, &fb_anton_156, &fb_anton_116 };
    char b[40], t[40]; d = *in; prog = 0; last_k = -1; memset(off, 0, sizeof off);
    int z = d.vix < 20 ? 0 : d.vix < 30 ? 1 : 2;
    fld = !d.vix_ok ? 0x2B302D : z == 0 ? K_UP.field : z == 1 ? K_YEL : K_DN.field; ink = !d.vix_ok || z == 2 ? K_WHT : z == 1 ? 0x1A1400 : K_UP.ink;
    amp = !d.vix_ok ? 0 : LV_MIN((int)(d.vix * d.vix * 36 / 100), 320);       // 1/100 px; razem z szarpnięciem maks. 8 px
    k_noclip(); k_fill(0, 0, FB_W, FB_H, K_BLK);
    for (int y = 0; y < FB_H; y++) k_fill(0, y, EX(y) - 5, 1, fld);
    k_txt(&fb_archivo_19, m->clock, 14, 26, 0, ink); k_txt(&fb_archivo_19, m->date, 72, 26, 0, ink);
    snprintf(b, sizeof b, "VIX  %s", !d.vix_ok ? "NO DATA" : z == 0 ? "LOW" : z == 1 ? "ELEVATED" : "HIGH"); k_txt(&fb_anton_38, b, 14, 68, 0, ink);
    if (d.vix_ok) k_txr(&fb_archivo_24, k_num(t, sizeof t, d.vix_chg), 434, 66, 0, ink);
    fb_free(&k_strip); k_strip = fb_new(VW, SL_H * 9); fb_fill(&k_strip, 0, 0, VW, SL_H * 9, FB_HEX(fld));
    snprintf(b, sizeof b, "%.1f", (double)d.vix); if (!d.vix_ok) snprintf(b, sizeof b, "--");
    fb_text(&k_strip, &fb_anton_182, b, 14, SL_H * 9 - 2, 0, FB_HEX(ink), NULL, 0, 256);
    for (int i = 0; i < 9; i++) slice(i);
    static const int V[] = { 0, 20, 30, 60 };
    for (int i = 0; i < 3; i++) { int h = d.vix_ok && i == z ? 16 : 6, x = SX((float)V[i]) + (i ? 2 : 0); k_fill(x, 284 - h, SX((float)V[i + 1]) - x - (i < 2 ? 2 : 0), h, ink); }
    if (d.vix_ok) k_tri(SX(d.vix), 251, 10, 14, true, ink);
    k_txt(&fb_archivo_19, "0", 14, 304, 0, ink); k_txc(&fb_archivo_19, "20", SX(20.f), 304, 0, ink); k_txc(&fb_archivo_19, "30", SX(30.f), 304, 0, ink); k_txr(&fb_archivo_19, "60+", 380, 304, 0, ink);
    // prawa strona
    int g = !d.fg_ok ? -1 : d.fg < 25 ? 0 : d.fg < 45 ? 1 : d.fg < 55 ? 2 : d.fg < 75 ? 3 : 4; fgc = g < 0 ? 0x8A948E : GC[g];
    snprintf(b, sizeof b, "MACRO %d/%d   %s", m->page, m->pages, k_status(m->status, &dotc)); k_txr(&fb_archivo_19, b, 790, 26, 0, K_GRY);
    k_txr(&fb_anton_38, "CRYPTO FEAR & GREED", 806, 68, 0, K_WHT);
    snprintf(num, sizeof num, d.fg_ok ? "%d" : "--", d.fg); fnt = k_fit(num, 0, 200, NF, 3); fx = 468;
    lvl = d.fg_ok ? G_BOT - (G_BOT - G_TOP) * d.fg / 100 : G_BOT + 9; glass(G_TOP - 4, G_BOT + 4, 0);
    const char *l1 = g < 0 ? "NO" : G1[g], *l2 = g < 0 ? "DATA" : G2[g]; const lv_font_t *lf = k_fit(l1, 0, 138, LF, 3); int cap = k_cap(lf);
    k_txr(lf, l1, 806, 88 + cap, 0, fgc); if (*l2) k_txr(lf, l2, 806, 100 + 2 * cap, 0, fgc);
    for (int i = 0; i < 2; i++) { int v = i ? d.fg_7d : d.fg_yest; const char *n = i ? "7D" : "YEST";
        if (!d.fg_ok || v < 0) snprintf(b, sizeof b, "%s --", n); else snprintf(b, sizeof b, "%s %d (%+d)", n, v, d.fg - v);
        k_txr(&fb_archivo_19, k_num(t, sizeof t, d.fg_ok && v >= 0 ? b : ""), 806, 224 + i * 24, 0, 0xD7DED9); if (!d.fg_ok || v < 0) k_txr(&fb_archivo_19, b, 806, 224 + i * 24, 0, K_GRY); }
    static const int Q[] = { 0, 25, 45, 55, 75, 100 };
    for (int i = 0; i < 5; i++) { bool on = i == g; int h = on ? 16 : 6, x = GX(Q[i]) + (i ? 2 : 0); k_fill(x, 284 - h, GX(Q[i + 1]) - x - (i < 4 ? 2 : 0), h, on ? fgc : 0x4A524D); }
    for (int i = 0; i < 6; i++) { snprintf(b, sizeof b, "%d", Q[i]); if (!i) k_txt(&fb_archivo_19, b, 468, 304, 0, K_GRY); else if (i == 5) k_txr(&fb_archivo_19, b, 806, 304, 0, K_GRY); else k_txc(&fb_archivo_19, b, GX(Q[i]), 304, 0, K_GRY); }
    if (d.fg_ok) k_tri(GX(d.fg), 252, 9, 13, true, K_WHT);
    k_dot(803, 19, 100000 + 7, dotc, K_BLK); fb_dirty(0, 0, FB_W, FB_H);
}
void fb_macro_tick(uint32_t ms, uint32_t slot) {
    int k = (int)(ms * 6 / 1000);                                     // drżenie 6 razy na sekundę
    if (amp && k != last_k) { last_k = k; for (int i = 0; i < 9; i++) { float e = sinf(i * 2.7f + k * 1.7f) * sinf(k * .9f + i), a = amp / 100.f;
        int o = LV_CLAMP(-8, (int)lroundf(e * a + (i % 4 == k % 4 ? (e < 0 ? -1.5f : 1.5f) * a : 0)), 8); if (o != off[i]) { off[i] = (int8_t)o; slice(i); } } }
    if (d.fg_ok) glass(LV_MAX(lvl - 5, G_TOP - 4), LV_MIN(lvl + 6, G_BOT + 4), ms);
    int p = LV_MIN((int)((uint64_t)ms * FB_H / slot), FB_H);
    if (p > prog) { edge(FB_H - p, FB_H - prog, K_WHT); fb_dirty(EX(FB_H - prog) - 6, FB_H - p, 12 + (p - prog), p - prog); prog = p; }
    k_dot(803, 19, ms, dotc, K_BLK);
}
```

### `fb_calendar.c`

```c
// 3. ECONOMIC CALENDAR: żółty panel najbliższego wydarzenia + lista
#include "fb_kit.h"
#include <stdio.h>
#include <string.h>
static fb_event_t nx; static bool wk, empty_scr, loading; static int left, prog, nrow, npast;
#define YI 0x1A1400
static void lines2(const char *s, const lv_font_t *f, int max, char *a, char *b, size_t cap) {   // podział na 2 wiersze po słowach
    size_t cut = strlen(s); snprintf(a, cap, "%s", s); b[0] = 0;
    while (fb_text_w(f, a, 0) > max) { while (cut && s[cut - 1] != ' ') cut--; if (!cut) return; cut--; snprintf(a, cap, "%.*s", (int)cut, s); snprintf(b, cap, "%s", s + cut + 1); }
}
static void panel(void) {
    static const lv_font_t *const CF[] = { &fb_anton_116, &fb_anton_84, &fb_anton_64 }, *const NF[] = { &fb_anton_38, &fb_anton_30 };
    char cd[16], a[48], b[48], t[40], u[40]; bool now = left <= 0; uint32_t bg = now ? 0x000000 : K_YEL, ink = now ? K_YEL : YI;
    if (now) snprintf(cd, sizeof cd, "NOW"); else if (left < 60) snprintf(cd, sizeof cd, "%dM", left);
    else if (left < 1440) snprintf(cd, sizeof cd, "%dH %dM", left / 60, left % 60); else snprintf(cd, sizeof cd, "%dD %dH", left / 1440, left % 1440 / 60);
    k_fill(0, 0, 360, K_BOT, bg); if (now) { k_fill(0, 0, 360, 6, K_YEL); k_fill(0, K_BOT - 6, 360, 6, K_YEL); }
    k_txt(&fb_archivo_19, wk ? "US / THIS WEEK" : "US / MED + HIGH", 14, 28, 0, ink);
    if (!now) k_txt(&fb_anton_38, "IN", 14, 76, 0, ink);
    const lv_font_t *nf = k_fit(nx.name, 0, 332, NF, 2), *f; lines2(nx.name, nf, 332, a, b, sizeof a);
    int two = b[0] != 0; f = k_fit(cd, -1, 332, CF + two, 3 - two);          // nazwa w 2 wierszach: mniejsze odliczanie
    int y = 86 + k_cap(f); k_txt(f, cd, 14, y, -1, ink); f = nf;
    y += (b[0] ? 10 : 20) + k_cap(f); k_txt(f, a, 14, y, 0, ink); if (b[0]) k_txt(f, b, 14, y + k_cap(f) + 8, 0, ink);
    snprintf(t, sizeof t, "%s%s%s", nx.day, nx.day[0] ? " " : "", nx.time); int e = k_txt(&fb_archivo_19, t, 14, 268, 0, ink); k_impact(e + 10, 268, nx.impact, ink, now ? 0x4A3C00 : 0xD9A900);
    snprintf(t, sizeof t, "F %s   P %s", nx.fcst, nx.prev); k_txr(&fb_archivo_19, k_num(u, sizeof u, t[2] == '-' && t[3] == '-' ? "" : t), 344, 268, 0, ink); if (t[2] == '-' && t[3] == '-') k_txr(&fb_archivo_19, t, 344, 268, 0, ink);
}
static void val(const char *pre, const char *v, int x, int base, uint32_t c) {      // "--" zostaje, "-1.8M" dostaje prawdziwy minus
    char t[20], u[28]; snprintf(t, sizeof t, "%s %s", pre, v); k_txt(&fb_archivo_19, strcmp(v, "--") ? k_num(u, sizeof u, t) : t, x, base, 0, c);
}
void fb_calendar(const fb_meta_t *m, bool week, const fb_event_t *next, int min_left, const fb_event_t *r, int n) {
    nx = *next; wk = week; left = min_left; prog = 0; empty_scr = false; nrow = LV_MIN(n, 5); npast = 0;
    k_noclip(); k_fill(0, 0, FB_W, FB_H, K_BLK); panel(); k_fill(360, 0, 8, K_BOT, 0x4A3C00);
    for (int i = 0; i < nrow; i++) { const fb_event_t *e = &r[i]; int y0 = i * K_BOT / nrow, mid = y0 + K_BOT / nrow / 2; char a[48], b[48];
        uint32_t c = e->past ? 0x7F8882 : K_WHT, c2 = e->past ? 0x7F8882 : K_GRY; npast += e->past;
        if (i && !(r[i - 1].past && !e->past)) k_fill(382, y0 - 1, 438, 2, 0x262B28);
        if (e->day[0]) { k_txt(&fb_archivo_19, e->day, 382, mid - 7, 0, c2); k_txt(&fb_anton_30, e->time, 382, mid + 21, 0, c); } else k_txt(&fb_anton_30, e->time, 382, mid + 13, 0, c);
        k_impact(464, mid + 9, e->impact, e->past ? c : K_YEL, 0x2B302D);
        lines2(e->name, &fb_archivo_19, 312, a, b, sizeof a); k_txt(&fb_archivo_19, a, 496, mid - 4, 0, c);
        val("F", e->fcst, 496, mid + 20, c2); val("P", e->prev, 620, mid + 20, c2); }
    if (!nrow) k_txc(&fb_archivo_24, "NO OTHER EVENTS", 594, 148, 0, K_GRY);
    if (npast) { int y = npast * K_BOT / LV_MAX(nrow, 1); y = LV_MIN(y, K_BOT - 2); k_fill(368, y - 2, 452, 4, K_YEL); }
    k_footer(m, "CALENDAR"); fb_dirty(0, 0, FB_W, FB_H);
}
void fb_calendar_left(int min_left) { if (empty_scr) return; left = min_left; k_noclip(); panel(); fb_dirty(0, 0, 360, K_BOT); }
static char e1[24], e2[24]; static fb_meta_t em;
static void efield(void) {
    k_fill(0, 0, prog, 252, 0x1626A8); k_fill(prog, 0, FB_W - prog, 252, K_BLU);
    k_txt(&fb_archivo_19, wk ? "US / THIS WEEK" : "US / MED + HIGH", 14, 26, 0, K_WHT); char b[20]; snprintf(b, sizeof b, "CALENDAR %d/%d", em.page, em.pages); k_txr(&fb_archivo_19, b, 806, 26, 0, K_WHT);
    k_txt(&fb_anton_116, e1, 12, 138, -1, K_WHT); k_txt(&fb_anton_116, e2, 12, 247, -1, K_WHT);
}
void fb_calendar_empty(const fb_meta_t *m, const char *l1, const char *l2, const char *sub, const char *foot, bool load) {
    char t[120]; em = *m; empty_scr = true; loading = load; prog = 0; wk = false; snprintf(e1, sizeof e1, "%s", l1); snprintf(e2, sizeof e2, "%s", l2);
    k_noclip(); efield(); snprintf(t, sizeof t, "%s   /   ", sub);
    if (!load) k_tape(&fb_archivo_24, t, 252, 27, 274, 0x0A1050, K_WHT);
    k_footer(m, NULL); k_txt(&fb_archivo_19, m->date, 72, 302, 0, K_GRY); k_txc(&fb_archivo_19, foot, 410, 302, 0, K_WHT); fb_dirty(0, 0, FB_W, FB_H);
}
void fb_calendar_tick(uint32_t ms, uint32_t slot) {
    if (empty_scr) {
        int p = LV_MIN((int)((uint64_t)ms * FB_W / slot) & ~3, FB_W);
        if (p > prog) { int a = prog; prog = p; k_clip(a, 0, p - a, 252); efield(); k_noclip(); fb_dirty(a, 0, p - a, 252); }
        if (!loading) k_tape_tick(ms, 46);
        else { int o = (int)(ms * 160 / 1000 % 80); k_fill(0, 252, FB_W, 27, K_WHT); for (int r = 0; r < 27; r++) for (int x = o - 80; x < FB_W + 20; x += 80) k_fill(x - r * 20 / 27, 252 + r, 40, 1, K_BLU); fb_dirty(0, 252, FB_W, 27); }
    } else {
        if (left > 0) { int o = (int)(ms * (left < 60 ? 90 : 45) / 1000 % 36);           // strzałki, poniżej godziny 2x szybciej
            k_clip(66, 44, 282, 32); k_fill(66, 44, 282, 32, K_YEL);
            for (int r = 0; r < 32; r++) { int k = (r < 16 ? r : 31 - r) * 14 / 16; for (int x = 66 - 36 + o; x < 360; x += 36) k_fill(x + k, 44 + r, 12, 1, YI); }
            k_noclip(); fb_dirty(66, 44, 282, 32); }
        int p = LV_MIN((int)((uint64_t)ms * K_BOT / slot), K_BOT);
        if (p > prog) { k_fill(360, prog, 8, p - prog, K_WHT); fb_dirty(360, prog, 8, p - prog); prog = p; }
    }
    k_footer_tick(ms);
}
```

### `fb_nasdaq.c`

```c
// 4. MOVERS (plakat = pasek szerokości rynku) i 5. HEATMAP 8x4
#include "fb_kit.h"
#include <stdio.h>
#include <math.h>
static fb_movers_t mv; static int E, e_now, prog, grow; static float mx;
static const char *pc(char *o, size_t n, float v, const char *fmt) { char t[24]; snprintf(t, sizeof t, fmt, (double)v); return k_num(o, n, t); }
static int len(int s, int i) { return (int)((s ? FB_W - E - 8 : E - 8) * (fabsf(s ? mv.lose[i].pct : mv.gain[i].pct) / mx)); }
static void mbody(void) {
    char b[24]; int tot = mv.up + mv.down;
    k_fill(0, 0, e_now, K_BOT, K_UP.field); k_fill(e_now, 0, FB_W - e_now, K_BOT, K_DN.field);
    snprintf(b, sizeof b, "%d", mv.up); int x = k_txt(&fb_anton_116, b, 12, 116, -2, K_UP.ink) + 12;
    k_txt(&fb_anton_38, "ADVANCING", x, 88, 0, K_UP.ink); snprintf(b, sizeof b, "OF %d STOCKS", tot); k_txt(&fb_archivo_19, b, x, 116, 0, K_UP.ink);
    snprintf(b, sizeof b, "%d", mv.down); int w = fb_text_w(&fb_anton_116, b, -2); k_txr(&fb_anton_116, b, 808, 116, -2, K_WHT);
    k_txr(&fb_anton_30, "DECLINING", 798 - w, 88, 0, K_WHT); snprintf(b, sizeof b, "OF %d", tot); k_txr(&fb_archivo_19, b, 798 - w, 116, 0, K_WHT);
    for (int i = 0; i < 3; i++) { int y = 134 + i * 48, l = LV_MIN(len(0, i), grow), r = LV_MIN(len(1, i), grow); char q[24]; const fb_stock_t *g = &mv.gain[i], *s = &mv.lose[i];
        if (l) k_fill(E - l, y + 2, e_now - E + l, 44, K_UP.prog);
        if (r) k_fill(e_now, y + 2, E + r - e_now, 44, K_DN.prog);
        snprintf(b, sizeof b, "%d", i + 1); k_txt(&fb_anton_30, b, 14, y + 37, 0, K_UP.ink); k_txr(&fb_anton_30, b, 806, y + 37, 0, K_WHT);
        k_txr(&fb_anton_38, pc(q, sizeof q, g->pct, "%+.2f%%"), E - 18, y + 40, 0, K_UP.ink);
        // szeroka strona: ticker i cena obok siebie; wąska: jedno pod drugim
        if (E >= 400) { k_txt(&fb_anton_38, g->sym, 42, y + 40, 0, K_UP.ink); k_txt(&fb_archivo_19, g->price, 164, y + 38, 0, K_UP.ink); }
        else { k_txt(&fb_anton_24, g->sym, 38, y + 25, 0, K_UP.ink); k_txt(&fb_archivo_19, g->price, 38, y + 43, 0, K_UP.ink); }
        if (FB_W - E >= 400) { k_txr(&fb_anton_38, s->sym, 778, y + 40, 0, K_WHT); k_txr(&fb_archivo_19, s->price, 656, y + 38, 0, K_WHT); }
        else { k_txr(&fb_anton_24, s->sym, 782, y + 25, 0, K_WHT); k_txr(&fb_archivo_19, s->price, 782, y + 43, 0, K_WHT); }
        k_txt(&fb_anton_38, pc(q, sizeof q, s->pct, "%+.2f%%"), E + 18, y + 40, 0, K_WHT); }
    k_fill(e_now - 4, 0, 8, K_BOT - prog, K_BLK); k_fill(e_now - 4, K_BOT - prog, 8, prog, K_WHT);
}
void fb_movers(const fb_meta_t *m, const fb_movers_t *in) {
    char b[32], q[32]; mv = *in; int tot = LV_MAX(mv.up + mv.down, 1); E = LV_CLAMP(FB_W * 34 / 100, FB_W * mv.up / tot, FB_W * 66 / 100); e_now = E; prog = grow = 0; mx = .01f;
    for (int i = 0; i < 3; i++) { mx = LV_MAX(mx, fabsf(mv.gain[i].pct)); mx = LV_MAX(mx, fabsf(mv.lose[i].pct)); }
    k_noclip(); mbody(); k_footer(m, NULL); k_txt(&fb_archivo_19, m->date, 72, 302, 0, K_GRY);
    snprintf(b, sizeof b, "NASDAQ %+.2f%%", (double)mv.index); k_txc(&fb_anton_24, k_num(q, sizeof q, b), 390, 304, 0, mv.index < 0 ? K_DN.live : K_UP.live);
    snprintf(b, sizeof b, "MOVERS %d/%d", m->page, m->pages); if (fb_text_w(&fb_archivo_19, k_status(m->status, NULL), 0) < 120) k_txr(&fb_archivo_19, b, 640, 302, 0, K_GRY);
    fb_dirty(0, 0, FB_W, FB_H);
}
void fb_movers_tick(uint32_t ms, uint32_t slot) {
    if (grow < FB_W) { float k = LV_MIN(ms / 700.f, 1.f); int a = grow; grow = ms >= 700 ? FB_W : (int)((1 - powf(1 - k, 3)) * LV_MAX(E, FB_W - E));      // paski wyrastają z granicy
        for (int i = 0; i < 3; i++) for (int s = 0; s < 2; s++) { int l0 = LV_MIN(len(s, i), a), l1 = LV_MIN(len(s, i), grow); if (l1 > l0) { int x = s ? E + l0 : E - l1, y = 134 + i * 48; k_clip(x, y, l1 - l0, 48); mbody(); k_noclip(); fb_dirty(x, y, l1 - l0, 48); } } }
    int e = E + (int)lroundf(sinf(ms * .0013f) * 3 + sinf(ms * .0029f) * 2), p = LV_MIN((int)((uint64_t)ms * K_BOT / slot), K_BOT);
    if (e != e_now) { int lo = LV_MIN(e, e_now) - 4, w = LV_ABS(e - e_now) + 8; e_now = e; prog = LV_MAX(p, prog); k_clip(lo, 0, w, K_BOT); mbody(); k_noclip(); fb_dirty(lo, 0, w, K_BOT); }
    else if (p > prog) { k_fill(e - 4, K_BOT - p, 8, p - prog, K_WHT); fb_dirty(e - 4, K_BOT - p, 8, p - prog); prog = p; }
    k_footer_tick(ms);
}
// ---------- HEATMAP ----------
static fb_stock_t hs[28]; static struct { int16_t x, y, w, h; } hb[28]; static int hn, cur;
static void color(float v, uint32_t *f, uint32_t *i) {
    static const uint32_t G[4][2] = { {0x0B3D27,K_WHT}, {0x007A45,K_WHT}, {0x00B565,0x04140B}, {0x3BF29B,0x04140B} }, R[4] = { 0x4A0E08, 0x8A1006, 0xC01B0C, 0xEE2A16 };
    float a = fabsf(v); int k = a <= .75f ? 0 : a <= 1.75f ? 1 : a <= 3.25f ? 2 : 3;
    if (a < .05f) { *f = 0x2B302D; *i = K_WHT; } else if (v > 0) { *f = G[k][0]; *i = G[k][1]; } else { *f = R[k]; *i = K_WHT; }
}
static void htile(int n) {
    static const lv_font_t *const F[] = { &fb_anton_46, &fb_anton_38, &fb_anton_30 }; uint32_t f, k; char q[24]; int x = hb[n].x, y = hb[n].y, w = hb[n].w, h = hb[n].h;
    color(hs[n].pct, &f, &k); k_fill(x, y, w, h, f); pc(q, sizeof q, hs[n].pct, "%+.2f%%");
    if (w > 180) { int pw = fb_text_w(&fb_anton_24, q, 0); k_txt(k_fit(hs[n].sym, 0, w - 30 - pw, F, 3), hs[n].sym, x + 10, y + h - 14, 0, k); k_txr(&fb_anton_24, q, x + w - 10, y + h - 14, 0, k); }
    else { k_txt(&fb_anton_30, hs[n].sym, x + 8, y + 35, 0, k); k_txt(&fb_archivo_19, q, x + 8, y + h - 10, 0, k); }
    if (n == cur) { k_fill(x, y, w, 5, k); k_fill(x, y + h - 5, w, 5, k); k_fill(x, y, 5, h, k); k_fill(x + w - 5, y, 5, h, k); }
}
void fb_heatmap(const fb_meta_t *m, const fb_stock_t *s, int n, int up, int down, float index) {
    char b[40], q[40]; hn = LV_MIN(n, 28); cur = -1;
    int cols = hn == 28 ? 8 : hn > 24 ? 7 : hn > 20 ? 6 : hn > 16 ? 5 : 4, rows = hn == 28 ? 4 : (hn + cols - 1) / cols, c = 0, r = 0; if (rows < 1) rows = 1;
    k_noclip(); k_fill(0, 0, FB_W, FB_H, K_BLK);
    for (int i = 0; i < hn; i++) { int sp = hn == 28 && (i < 2 || i > 25) ? 2 : 1; hs[i] = s[i];     // 28 spółek: po dwie skrajne mają podwójny kafelek
        hb[i].x = (int16_t)(c * FB_W / cols); hb[i].w = (int16_t)((c + sp) * FB_W / cols - hb[i].x); hb[i].y = (int16_t)(r * K_BOT / rows); hb[i].h = (int16_t)((r + 1) * K_BOT / rows - hb[i].y);
        htile(i); c += sp; if (c >= cols) { c = 0; r++; } }
    k_footer(m, NULL); snprintf(b, sizeof b, "NASDAQ %+.2f%%", (double)index); k_txt(&fb_anton_24, k_num(q, sizeof q, b), 80, 304, 0, index < 0 ? K_DN.live : K_UP.live);
    snprintf(b, sizeof b, "%d UP / %d DOWN / %d TOTAL", up, down, up + down); k_txc(&fb_archivo_19, b, 398, 302, 0, K_WHT);
    int sx = 806 - fb_text_w(&fb_archivo_19, k_status(m->status, NULL), 0) - 32; snprintf(b, sizeof b, "TOP %d  %d/%d", hn, m->page, m->pages); if (sx - fb_text_w(&fb_archivo_19, b, 0) > 540) k_txr(&fb_archivo_19, b, sx, 302, 0, K_GRY);
    fb_dirty(0, 0, FB_W, FB_H);
}
void fb_heatmap_tick(uint32_t ms, uint32_t slot) {
    int c = hn ? LV_MIN((int)((uint64_t)ms * hn / slot), hn - 1) : -1;
    if (c != cur) { int o = cur; cur = c; if (o >= 0) { htile(o); fb_dirty(hb[o].x, hb[o].y, hb[o].w, hb[o].h); } if (c >= 0) { htile(c); fb_dirty(hb[c].x, hb[c].y, hb[c].w, hb[c].h); } }
    k_footer_tick(ms);
}
```

### `fb_candles.c`

```c
// 6. CANDLES: kolorowy panel danych + wykres na czerni
#include "fb_kit.h"
#include <stdio.h>
static fb_chart_t d; static int shown, dash, bar; static const k_pal_t *pal;
#define CX0 250
#define CX1 738
#define Y(v) (212 - (int)(v) * 150 / 1000)
#define X(i) (266 + (int)(i) * 474 / LV_MAX(d.n, 1))
static void line(const uint16_t *e, uint32_t c, int x1, int x2) {    // 3 px, rysowana kolumnami
    int last = X(shown - 1) + 3;
    for (int x = LV_MAX(x1, X(0) + 3); x < LV_MIN(x2, last); x++) { int k = LV_MIN((x - 269) * d.n / 474, d.n - 2); k = LV_MAX(k, 0); if (X(k + 1) + 3 <= x) k++; if (k > d.n - 2) k = d.n - 2;
        int a = X(k) + 3, w = LV_MAX(X(k + 1) - X(k), 1), y0 = Y(e[k]) + (Y(e[k + 1]) - Y(e[k])) * (x - a) / w, y1 = Y(e[k]) + (Y(e[k + 1]) - Y(e[k])) * (x + 1 - a) / w;
        k_fill(x, LV_MIN(y0, y1) - 1, 1, LV_ABS(y1 - y0) + 3, c); }
}
static int tagw(const char *s) { return fb_text_w(&fb_archivo_19, s, 0) + 12; }
static int tagx(const char *s, int i) { return LV_CLAMP(CX0 + 6, X(i) + 3 - tagw(s) / 2, 734 - tagw(s)); }
static void tag(const char *s, int i, int v, bool above) {
    int w = tagw(s), x = tagx(s, i), y = above ? Y(v) - 24 : Y(v) + 6;
    k_fill(x, y, w, 20, K_WHT); k_txt(&fb_archivo_19, s, x + 6, y + 16, 0, K_BLK);
}
static int hi, lo; static char th[16], tl[16];
static void chart(int x, int y, int w, int h) {
    k_clip(x, y, w, h); k_fill(x, y, w, h, K_BLK);
    int bw = LV_MAX(474 / LV_MAX(d.n, 1) - 1, 3);
    for (int i = 0; i < shown; i++) { int cx = X(i); if (cx + bw < x || cx > x + w) continue;
        bool up = d.c[i] >= d.o[i]; int a = Y(LV_MAX(d.o[i], d.c[i])), b = Y(LV_MIN(d.o[i], d.c[i])), v = d.v[i] * 32 / 255; uint32_t c = up ? 0x00C972 : 0xF2321F;
        if (d.vol) k_fill(cx, 254 - v, bw, v, up ? 0x0B4A2E : 0x5E130A);
        k_fill(cx + bw / 2 - 1, Y(d.h[i]), 2, Y(d.l[i]) - Y(d.h[i]), c); k_fill(cx, a, bw, LV_MAX(b - a, 3), c); }
    if (d.ema && shown > 1) { line(d.e20, 0x8C9BFF, x, x + w); line(d.e9, K_YEL, x, x + w); }
    int py = Y(d.c[d.n - 1]); for (int q = CX0 + 2 + dash; q < CX1; q += 12) k_fill(q, py - 1, 6, 2, K_WHT);
    if (shown == d.n) { tag(th, hi, d.h[hi], true); tag(tl, lo, d.l[lo], false); }
    k_noclip(); fb_dirty(x, y, w, h);
}
static void blocks(int fill) {
    for (int i = 0; i < d.count && i < 8; i++) { int x = 356 + i * 26; k_fill(x, 288, 22, 14, i < d.idx ? K_GRY : 0x3A413D); if (i == d.idx) k_fill(x, 288, fill, 14, K_WHT); }
}
void fb_candles(const fb_meta_t *m, const fb_chart_t *in) {
    static const lv_font_t *const TF[] = { &fb_anton_64, &fb_anton_46, &fb_anton_38 }, *const PF[] = { &fb_anton_64, &fb_anton_50 }; static const char *const L[] = { "OPEN", "HIGH", "LOW", "CLOSE" };
    char b[24]; d = *in; if (d.n > 64) d.n = 64; if (d.n < 2) return; pal = d.pct[0] == '-' ? &K_DN : &K_UP; shown = 0; dash = 0; bar = -1; hi = lo = 0;
    for (int i = 0; i < d.n; i++) { if (d.h[i] > d.h[hi]) hi = i; if (d.l[i] < d.l[lo]) lo = i; }
    snprintf(th, sizeof th, "H %s", d.hi); snprintf(tl, sizeof tl, "L %s", d.lo); uint32_t k = pal->ink;
    k_noclip(); k_fill(0, 0, FB_W, FB_H, K_BLK); k_fill(0, 0, CX0, K_BOT, pal->field);
    snprintf(b, sizeof b, "/ %s", d.cur); int cw = LV_MAX(fb_text_w(&fb_archivo_19, b, 0), 66); k_txr(&fb_archivo_19, b, 236, 32, 0, k); snprintf(b, sizeof b, "%s / %s", d.tf, d.span); k_txr(&fb_archivo_19, b, 236, 58, 0, k);
    k_txt(k_fit(d.sym, 0, 214 - cw, TF, 3), d.sym, 14, 63, 0, k);
    k_txt(k_fit(d.price, 0, 224, PF, 2), d.price, 14, 128, 0, k); k_txt(&fb_anton_38, k_num(b, sizeof b, d.pct), 14, 170, 0, k); k_txr(&fb_archivo_19, k_num(b, sizeof b, d.chg), 236, 168, 0, k);
    k_fill(14, 180, 222, 4, k); k_fill(14 + d.c[d.n - 1] * 222 / 1000 - 4, 175, 8, 14, k);       // Range Bar
    for (int i = 0; i < 4; i++) { k_txt(&fb_archivo_19, L[i], 14, 210 + i * 21, 0, k); k_txr(&fb_archivo_19, d.ohlc[i], 236, 210 + i * 21, 0, k); }
    if (d.ema) { k_txt(&fb_archivo_19, "EMA9", 266, 26, 0, K_YEL); k_txt(&fb_archivo_19, "EMA20", 330, 26, 0, 0x8C9BFF); }
    if (d.vol) k_txt(&fb_archivo_19, "VOL", d.ema ? 410 : 266, 26, 0, K_GRY);
    if (d.rsi >= 0) { snprintf(b, sizeof b, "RSI %d", d.rsi); k_txr(&fb_anton_24, b, 736, 28, 0, d.rsi >= 70 ? K_DN.live : d.rsi <= 30 ? K_UP.live : K_WHT); }
    int py = Y(d.c[d.n - 1]);
    for (int i = 0; i < 3; i++) if (d.y[i].s[0] && LV_ABS(Y(d.y[i].pos) - py) > 24) k_txr(&fb_archivo_19, d.y[i].s, 812, Y(d.y[i].pos) + 7, 0, K_GRY);   // etykieta pod plakietką ceny znika
    for (int i = 0; i < 3; i++) if (d.x[i].s[0]) k_txc(&fb_archivo_19, d.x[i].s, X(d.x[i].i) + 3, 275, 0, K_GRY);
    k_fill(CX1, py - 15, FB_W - CX1, 30, pal->field); k_txr(&fb_anton_24, d.last, 814, py + 9, 0, k);
    k_footer(m, NULL); k_txt(&fb_archivo_19, m->date, 72, 302, 0, K_GRY); snprintf(b, sizeof b, "UPD %s", d.updated); k_txt(&fb_archivo_19, b, 200, 302, 0, K_GRY);
    int sx = 806 - fb_text_w(&fb_archivo_19, k_status(m->status, NULL), 0) - 32; snprintf(b, sizeof b, "CANDLES %d/%d", m->page, m->pages); if (sx - fb_text_w(&fb_archivo_19, b, 0) > 570) k_txr(&fb_archivo_19, b, sx, 302, 0, K_GRY);
    blocks(0); fb_dirty(0, 0, FB_W, FB_H);
}
void fb_candles_tick(uint32_t ms, uint32_t slot) {
    if (d.n < 2) return;
    int n = LV_MIN((int)(ms * d.n / 600) + 1, d.n);                    // świece dorysowują się od lewej w 0,6 s
    if (n > shown) { int a = shown ? X(shown - 1) - 1 : CX0; shown = n; chart(a, 34, LV_MIN(X(n - 1) + 28, CX1) - a, 224);
        if (n == d.n) { chart(tagx(th, hi), 34, tagw(th), 224); chart(tagx(tl, lo), 34, tagw(tl), 224); } }     // na końcu dochodzą plakietki H i L
    int o = (int)(ms * 12 / 1000 % 12); if (o != dash) { dash = o; chart(CX0, Y(d.c[d.n - 1]) - 1, CX1 - CX0, 2); }
    int f = LV_MIN((int)((uint64_t)ms * 22 / slot), 22); if (f != bar) { bar = f; blocks(f); fb_dirty(356, 288, 208, 14); }
    k_footer_tick(ms);
}
```

### `fb_overlays.c`

```c
// 7A. POMODORO (czas = znikający papier) i 7B. MESSAGE
#include "fb_kit.h"
#include <stdio.h>
#include <string.h>
static char lab[32], inf[40], dig[6]; static fb_pomo_t ps; static uint32_t total; static int px, blk;
#define PAPER 0xF2FFF7
#define TAPE_Y 134
#define TAPE_H 56
static int cellw(int i) { return i == 2 ? fb_text_w(&fb_anton_300, ":", 0) : 150; }     // cyfry mają stałą szerokość, więc nic nie skacze
static int cellx(int i) { int x = (FB_W - 600 - cellw(2)) / 2; for (int k = 0; k < i; k++) x += cellw(k); return x; }
static void face(uint32_t bg, uint32_t ink) {
    k_fill(0, 0, FB_W, FB_H, bg); k_txt(&fb_archivo_24, lab, 14, 28, 0, ink); k_txr(&fb_archivo_24, inf, 806, 28, 0, ink);
    if (ps == POMO_DONE) { k_txc(&fb_anton_300, "DONE!", 410, 298, 0, ink); return; }
    for (int i = 0; i < 5; i++) { char c[2] = { dig[i], 0 }; k_txc(&fb_anton_300, c, cellx(i) + cellw(i) / 2, 298, 0, ink); }
}
static void pdraw(int x, int y, int w, int h) {                       // dwa kolory, granica dokładnie na krawędzi papieru
    int m = LV_CLAMP(x, px, x + w);
    if (m > x) { k_clip(x, y, m - x, h); face(ps == POMO_DONE ? K_YEL : PAPER, 0x0A0A0A); }
    if (m < x + w) { k_clip(m, y, x + w - m, h); face(K_BLK, PAPER); }
    k_noclip(); fb_dirty(x, y, w, h);
}
static void setdig(uint32_t left) { uint32_t s = (left + 999) / 1000; snprintf(dig, sizeof dig, "%02u:%02u", (unsigned)(s / 60 % 100), (unsigned)(s % 60)); }
void fb_pomodoro(const char *label, const char *info, fb_pomo_t st, uint32_t left, uint32_t tot) {
    snprintf(lab, sizeof lab, "%s", label); snprintf(inf, sizeof inf, "%s", info); ps = st; total = LV_MAX(tot, 1); blk = -1; setdig(left);
    px = st == POMO_DONE ? FB_W : (int)((uint64_t)FB_W * left / total); pdraw(0, 0, FB_W, FB_H);
    if (st == POMO_PAUSED) { k_tape(&fb_anton_46, "PAUSED   /   ", TAPE_Y, TAPE_H, TAPE_Y + 48, 0x1A1400, K_YEL); k_tape_tick(0, 30); }
}
void fb_pomodoro_tick(uint32_t ms, uint32_t left) {
    if (ps == POMO_PAUSED) { k_tape_tick(ms, 30); return; }
    if (ps == POMO_DONE) { int k = (int)(ms / 833 % 5); if (k != blk) { blk = k; for (int i = 0; i < 5; i++) k_fill(190 + i * 46, 11, 36, 18, i == k ? 0x0A0A0A : 0xD9A900); fb_dirty(190, 11, 220, 18); } return; }
    char old[6]; memcpy(old, dig, sizeof old); setdig(left);
    for (int i = 0; i < 5; i++) if (old[i] != dig[i]) pdraw(cellx(i), 36, cellw(i), 268);
    int x = (int)((uint64_t)FB_W * left / total); if (x < px) { int a = px; px = x; pdraw(x, 0, a - x, FB_H); }
}
// ---------- MESSAGE ----------
static bool pinned; static uint32_t mtot; static int bx; static char mleft[16];
static void bar(int x, int w) {                                        // biały pasek, napis odwraca kolor na jego krawędzi
    int m = LV_CLAMP(x, bx, x + w);
    if (m > x) { k_clip(x, 275, m - x, 36); k_fill(0, 275, FB_W, 36, K_WHT); k_txt(&fb_anton_24, mleft, 14, 303, 0, 0x0A1050); }
    if (m < x + w) { k_clip(m, 275, x + w - m, 36); k_fill(0, 275, FB_W, 36, K_BLK); k_txt(&fb_anton_24, mleft, 14, 303, 0, K_WHT); }
    k_noclip(); fb_dirty(x, 275, w, 36);
}
static void setleft(uint32_t l) { uint32_t s = (l + 999) / 1000; snprintf(mleft, sizeof mleft, "%02u:%02u LEFT", (unsigned)(s / 60), (unsigned)(s % 60)); }
static int wrap(const char *s, const lv_font_t *f, char out[3][160]) {   // zwraca liczbę wierszy albo 9, gdy się nie mieści
    int n = 0; out[0][0] = 0;
    while (*s) { while (*s == ' ') s++; const char *e = s; while (*e && *e != ' ') e++; if (e == s) break;
        char t[160]; int l = (int)(e - s);
        if (l == 1 && *s == '-' && out[n][0] && n < 2) { out[++n][0] = 0; s = e; continue; }      // samotny myślnik = koniec wiersza
        if (out[n][0]) snprintf(t, sizeof t, "%s %.*s", out[n], l, s); else snprintf(t, sizeof t, "%.*s", l, s);
        if (fb_text_w(f, t, -1) <= 792) memcpy(out[n], t, sizeof t);
        else { if (!out[n][0] || n == 2) return 9; n++; snprintf(out[n], 160, "%.*s", l, s); if (fb_text_w(f, out[n], -1) > 792) return 9; }
        s = e; }
    return n + 1;
}
void fb_message(const char *s, const char *clock, const char *date, uint32_t tot) {
    static const lv_font_t *const F[] = { &fb_anton_116, &fb_anton_84, &fb_anton_64, &fb_anton_46 }; char L[3][160]; int i, n = 0, cap = 0, gap = 0;
    for (i = 0; i < 4; i++) { n = wrap(s, F[i], L); cap = k_cap(F[i]); gap = cap * 22 / 100; if (n <= 3 && n * cap + (n - 1) * gap <= 224) break; }
    if (i == 4) { i = 3; n = LV_MIN(n, 3); }                            // awaryjnie najmniejszy font; tekst maks. 64 znaki zawsze się mieści
    if (n > 1) gap = LV_MIN(cap * 32 / 100, LV_MAX(gap, (224 - n * cap) / (n - 1)));       // miejsce na ogonki i kreski
    k_noclip(); k_fill(0, 0, FB_W, 275, K_BLU); k_txt(&fb_archivo_24, "MESSAGE", 14, 28, 0, K_WHT); k_txr(&fb_archivo_24, clock, 806, 28, 0, K_WHT); k_txr(&fb_archivo_24, date, 722, 28, 0, 0xAEB8FF);
    int y = 48 + (224 - n * cap - (n - 1) * gap) / 2 + cap; for (int k = 0; k < n; k++, y += cap + gap) k_txt(F[i], L[k], 14, y, -1, K_WHT);
    pinned = tot == 0; mtot = LV_MAX(tot, 1);
    if (pinned) { k_tape(&fb_anton_24, "PINNED   /   ", 275, 36, 303, 0x0A1050, K_WHT); k_tape_tick(0, 24); } else { bx = FB_W; setleft(tot); bar(0, FB_W); }
    fb_dirty(0, 0, FB_W, FB_H);
}
void fb_message_tick(uint32_t ms, uint32_t left) {
    if (pinned) { k_tape_tick(ms, 24); return; }
    int x = (int)((uint64_t)FB_W * left / mtot), a = bx; char o[16]; memcpy(o, mleft, sizeof o); setleft(left); bx = x;
    if (strcmp(o, mleft)) bar(0, 160);
    if (x < a) bar(x, a - x);
}
```


---

## 8. Odbiór

Udział odświeżanego ekranu, zmierzony w LVGL na komputerze przy ticku co 33 ms:

| Ekran | Średnio | Maks. w jednej klatce |
|---|---|---|
| Watchlist 4×2 / 2×2 | 1% / 2% | 14% / 26% (zmiana ceny) |
| Macro | 7% | 29% (6 razy na sekundę) |
| Calendar | 5% | 5% |
| Calendar, stan pusty i ładowanie | 13% | 14% |
| Movers | 1% | 11% (wejście) |
| Heatmap | 1% | 12% (skok ramki) |
| Candles | 3% | 26% (wejście) |
| Pomodoro / PAUSED | 1% / 21% | 51% (zmiana czterech cyfr) / 21% |
| Message / PINNED | <1% / 12% | 11% / 15% |

Lista kontrolna:

- [ ] Wiersze `311..319` są czarne na każdym ekranie, także w trakcie animacji.
- [ ] Wszystkie cztery połączenia `grid/cards` × `line/candles`. Zmiana w aplikacji działa od razu i po restarcie.
- [ ] Watchlist z 2, 3, 5, 7 i 8 walorami, z cenami `197,412.50` i `0.3842`, ze zmianą `-14.06` i `+101.84`.
- [ ] Zmiana znaku procentu zmienia kolor całego kafelka.
- [ ] Macro: VIX 9.8, 16.4, 28.7, 61.3; F&G 0, 50, 100; brak danych po każdej stronie osobno.
- [ ] Calendar: 0, 1 i 5 pozostałych wydarzeń, tryb tygodniowy, nazwa na 2 wiersze, przejście `1M` → `NOW`.
- [ ] Movers przy proporcji 40 : 3 i 3 : 40.
- [ ] Heatmap z 28, 17 i 5 spółkami.
- [ ] Candles z 64 i 20 świecami, bez wolumenu, bez EMA, bez RSI, status `MARKET CLOSED`.
- [ ] Pomodoro: zmiana minuty, pauza i powrót, DONE.
- [ ] Message: `ŻÓŁĆ GĘŚLĄ JAŹŃ`, jedno krótkie słowo, 64 znaki.
- [ ] Wolny PSRAM nie maleje po 50 pełnych obiegach ekranów i overlayów.
