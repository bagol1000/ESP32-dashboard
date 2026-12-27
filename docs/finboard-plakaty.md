# Finboard: plakaty Hero i Big Mover Alert

Specyfikacja do odtworzenia przez agenta kodującego w projekcie Arduino. ESP32-S3 (8 MB PSRAM), panel ST7701, obraz 820 × 320 px poziomo, LVGL 8.3.

Zakres:

| Ekran | Kiedy |
|---|---|
| **Watchlist 1×1 (Hero)** | gdy na watchliście jest 1 aktywo |
| **Big Mover Alert** (overlay) | wyzwalany zdalnie |

Ten plik jest samodzielny. Motyw Solari (Watchlist, Calendar, Pomodoro) jest w `finboard-solari.md`. Oba używają tych samych plików `fb_core.h` i `fb_core.c`. **Jeśli są już w projekcie, nie dodawaj ich drugi raz** i wywołaj `fb_init()` tylko raz.

---

## 0. Instrukcja dla agenta

1. Najpierw przeczytaj istniejący projekt. Ustal: gdzie jest inicjalizacja LVGL i `lv_conf.h`, jak ekrany są tworzone i przełączane, skąd biorą się dane, jaki jest muteks LVGL. **Nie zmieniaj** warstwy danych, sieci ani sterownika panelu.
2. Dodaj pliki z sekcji 6 bez zmian w logice rysowania. Kod kompiluje się jako C i C++, a wersja C była uruchomiona z LVGL 8.3.11 na komputerze (RGB565). **Nie był uruchamiany na ESP32**, więc wydajność trzeba zmierzyć.
3. Wygeneruj fonty (sekcja 5), ustaw `lv_conf.h` (sekcja 2).
4. Napisz tylko cienki adapter: istniejące struktury danych → `hero_t`, `alert_t`.
5. Wdrażaj po kolei i po każdym kroku sprawdź na urządzeniu: rdzeń + Hero → Alert.
6. Na koniec przejdź listę z sekcji 7.

Jeśli liczby w opisie i w kodzie się różnią, wiążący jest kod.

---

## 1. Twarde ograniczenia

- Rysujemy tylko w `y = 0..310`. Wiersze `311..319` zawsze czyste `#000000`.
- Żadnych poziomych linii i separatorów cieńszych niż 2 px. Tekst min. 14 px, min. SemiBold.
- Bez przezroczystości: wszystkie kolory są nieprzezroczyste. Mieszanie zachodzi wyłącznie na krawędziach liter.
- Kolory są obcinane do RGB565, więc na panelu różnią się minimalnie od podanych.
- Te ekrany używają płaskich kolorów, więc dithering nie jest potrzebny.
- Nie animuj całego ekranu. **Wyłącz dotychczasowe przejście slide** dla tych ekranów, bo wchodzą twardym cięciem.

---

## 2. Architektura

Jeden bufor RGB565 820 × 311 w PSRAM, podpięty do `lv_canvas`. Całe rysowanie robi własny kod, a LVGL tylko wysyła zmienione prostokąty na panel. Nie ma etykiet ani innych obiektów LVGL.

- `fb_core`: bufor, wypełnienia, tekst z fontów LVGL (z przycinaniem), `fb_dirty()`.
- `fb_poster`: Hero i Alert.

**Pułapka:** nie używaj `lv_canvas_draw_text`, `lv_canvas_draw_rect` itp. do animacji. Każde takie wywołanie unieważnia całą kanwę i zabija płynność. Po zmianie pikseli wołaj tylko `fb_dirty(x, y, w, h)`.

Wymagane w `lv_conf.h`:

```c
#define LV_COLOR_DEPTH 16
#define LV_USE_CANVAS 1
#define LV_FONT_FMT_TXT_LARGE 1   // bez tego cyfry 300 px się psują (glif wyższy niż 255 px)
```

Pamięć:

| Co | Gdzie | Rozmiar |
|---|---|---|
| Bufor ekranu | PSRAM | 510 KB |
| Taśma Hero (przykładowa, 6 aktywów) | PSRAM | ok. 125 KB, tylko gdy ekran aktywny |
| Kolumna Alert | PSRAM | 208 KB, tylko gdy ekran aktywny |
| Wszystkie fonty | flash | ok. 710 KB |

Sprawdź, czy partycja aplikacji mieści dodatkowe 710 KB. Jeśli nie, usuń warianty `fb_anton_156` i `fb_anton_84`, zastąp je w wywołaniach `fit()` w `fb_poster.c` mniejszym fontem, który zostaje, i ustaw jego linię bazową.

Cykl życia:

```c
// setup(), po inicjalizacji LVGL i wyświetlacza
lv_obj_t *scr = lv_obj_create(NULL);
lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
fb_init(scr);                       // raz na cały czas działania
lv_scr_load(scr);                   // bez animacji

// wejście na ekran
poster_hero(&hero);                 // albo poster_alert(&alert_data)
t_enter = lv_tick_get();

// lv_timer co 33 ms (działa w wątku LVGL)
poster_hero_tick(lv_tick_elaps(t_enter), 15000);     // Hero
poster_alert_tick(lv_tick_elaps(t_enter), 20000);    // Alert
```

- W danym momencie działa tick tylko aktywnego ekranu.
- Przy wyjściu z Hero lub Alertu zawołaj `poster_end()`.
- Bufor jest wspólny, więc po zamknięciu overlayu **zbuduj poprzedni ekran od nowa**.
- Dane z innego wątku (Wi-Fi, HTTP) przekazuj pod muteksem LVGL albo przez kolejkę.

---

## 3. Kolory

| Rola | Hero wzrost | Hero spadek | Alert spadek | Alert wzrost |
|---|---|---|---|---|
| Pole | `#00B565` | `#D8200F` | `#D8200F` | `#007A45` |
| Sylwetka wykresu | `#00C972` | `#B3180A` | – | – |
| Sylwetka, część „przebyta” | `#3BF29B` | `#8A1006` | – | – |
| Wielka liczba | `#04140B` | `#FFFFFF` | `#FFFFFF` | `#FFFFFF` |
| Ciemny akcent (strzałki, tło paska czasu) | – | – | `#7D0F05` | `#00462A` |
| Tło kolumny tickera | – | – | `#0A0201` | `#010A05` |

Prawy panel Hero: tło `#000000`, ticker i cena `#F2FFF7`, centy `#9DB3A6`, etykiety `#A9B8AF`, zegar `#FFFFFF`, status i kropka `#12E07E` (spadek: `#FF5A45`).

Na makiecie były tylko Hero wzrost i Alert spadek. Dwa pozostałe warianty są dorobione do tej specyfikacji. Zasada wspólna: na zielonym czarna liczba, na czerwonym biała.

---

## 4. Ekrany

### 4A. Plakat Hero (Watchlist 1×1)

#### 4A.1 Zasada

Procent zmiany jest całym ekranem i czyta się go z drugiego końca pokoju. Kolor pola mówi, czy to wzrost, czy spadek, a sylwetka wykresu w tle jest jednocześnie paskiem postępu do zmiany ekranu.

#### 4A.2 Układ

| Element | Pozycja | Styl |
|---|---|---|
| Pole koloru | 0, 0, 596 × 268 | płaski kolor |
| Sylwetka wykresu | w polu, `y = 262 − v·225` dla v = 0..1 | wypełniona do dołu pola |
| Wielka liczba `+2.91` | x = 20, linia bazowa 271 | Anton 300, odstęp liter −4 px |
| Znak `%` | x = 28, linia bazowa 112 | Anton 82, nad znakiem +/− |
| Prawy panel | 596, 0, 224 × 311 | czarny |
| Zegar / data | x = 612 / 670, linia bazowa 26 | Archivo Bold 19 |
| Ticker | x = 612, linia bazowa 113 | Anton 82 |
| Cena | x = 612, linia bazowa 188 | Anton 50, centy przygaszone |
| Waluta | x = 756, linia bazowa 186 | Archivo Bold 19 |
| `WATCHLIST 1/6` | x = 612, linia bazowa 222 | Archivo Bold 19 |
| Status + kropka | x = 612, linia bazowa 252, kropka 23 px za tekstem, y = 246 | Archivo Bold 19 |
| Taśma notowań | y = 272..307, cała szerokość | Archivo ExtraBold 24 |

#### 4A.3 Dopasowanie do danych (konieczne)

Przy 300 px mieści się `+2.91`, ale `+0.47` już nie, bo zero i siódemka są szersze. Dlatego rozmiar wybiera **zmierzona szerokość**, nie liczba znaków:

- Liczba: Anton 300, jeśli ma ≤ 560 px, inaczej Anton 240 (linia bazowa 258, `%` wtedy Anton 64 w x = 24, linia bazowa 104).
- Od ±100% podawaj jedno miejsce po przecinku i sprawdź szerokość na ekranie.
- Ticker: Anton 82, a gdy ma > 192 px, Anton 64. Maks. ok. 6 znaków.
- Cena: maks. `97,412.50`. Gdy waluta nie mieści się obok, przechodzi do niższego wiersza jako `USD 1/6`.

#### 4A.4 Ruch

- **Postęp:** jaśniejszy odcień sylwetki przesuwa się od lewej do prawej przez cały czas ekranu, krokiem 4 px (przy 15 s ok. 10 razy na sekundę). Przerysowywany jest tylko ten pasek, razem z fragmentem liczby na wierzchu.
- **Taśma:** 46 px/s w lewo, zapętlona. Tekst renderowany raz do bufora, potem samo kopiowanie. Zakończ go separatorem `   /   `, żeby pętla nie miała szwu. Tekst musi być szerszy niż jeden element, więc podaj co najmniej 3 pozycje. W trybie 1×1 pokaż np. indeksy.
- **Kropka statusu:** promień 3,5..6,5 px, sinus o okresie ok. 1,6 s.
- **Wejście:** twarde cięcie, bez animacji.
- **Tick ceny:** wywołaj `poster_hero(&d)`, a zaraz potem `poster_hero_tick()` z niezmienionym `ms`, w tym samym obiegu, żeby postęp nie mrugnął. Maks. raz na sekundę, bo to pełne przerysowanie. Tak samo odświeżaj zegar.

W `tape` minus wpisuj jako U+2212 (`\xE2\x88\x92`). W `pct` zwykły `-` zamieni się sam.

---

### 4B. Plakat Big Mover Alert (overlay)

#### 4B.1 Układ

| Element | Pozycja | Styl |
|---|---|---|
| Pole | cały ekran do y = 310 | czerwone (spadek) / zielone (wzrost) |
| `BIG MOVER` | x = 20, linia bazowa 36 | Archivo ExtraBold 26, +1 px, biały |
| Kolumna z tickerem | 0, 50, 310 × 240 | prawie czarna |
| Powtarzany ticker | x = 18, kafle co 112 px | Anton 116; co trzeci biały, reszta w kolorze pola |
| 3 trójkąty | x = 226, y = 78 / 144 / 210, 66 × 44 | jeden biały, dwa ciemne |
| Wielki procent `−8.4%` | x = 328, linia bazowa 200 | Anton 182, −3 px, biały |
| `TSLA` i `377.69 USD` | x = 334 i 434, linia bazowa 276 | Archivo ExtraBold 34 |
| Godzina | do prawej, x = 800, linia bazowa 275 | Archivo ExtraBold 26 |
| Pasek czasu | 0, 297, 820 × 14 | biały na ciemnym akcencie |

#### 4B.2 Dopasowanie do danych

- Procent zawsze z jednym miejscem po przecinku. Anton 182, a gdy > 476 px, Anton 156 (linia bazowa 189).
- Ticker w kolumnie: Anton 116 → 84 → 64, pierwszy, który ma ≤ 204 px. Większy wszedłby na trójkąty.
- Godzina znika, gdy cena kończy się za x = 720.

#### 4B.3 Ruch

- **Kolumna:** 70 px/s, spadek jedzie w dół, wzrost w górę. To przewijany bufor 310 × 336.
- **Trójkąty:** biały przeskakuje co 625 ms w kierunku ruchu ceny. Pełny cykl trwa ok. 1,9 s. **Nie przyspieszaj i nie migaj całym ekranem**: błyski powyżej 3 na sekundę są niebezpieczne dla osób z padaczką fotogenną.
- **Pasek czasu:** kurczy się od prawej do lewej przez cały czas alertu (domyślnie 20 s). Potem zamknij overlay i odbuduj poprzedni ekran.
- **Wejście:** twarde cięcie.

---

## 5. Fonty

Dwie rodziny z Google Fonts, licencja OFL: **Anton** i **Archivo**. Archivo jest zmienne, więc najpierw trzeba wyciąć stałe odmiany. Wymagane: `node`, `python3`.

```bash
mkdir -p fonts && npm init -y && npm i lv_font_conv@1.5.3
python3 -m pip install fonttools          # na nowszym Ubuntu w venv
B=https://raw.githubusercontent.com/google/fonts/main/ofl
curl -Lo Anton-Regular.ttf "$B/anton/Anton-Regular.ttf"
curl -Lo Archivo.ttf       "$B/archivo/Archivo%5Bwdth,wght%5D.ttf"
for w in 700 800; do python3 -m fontTools.varLib.instancer Archivo.ttf wdth=100 wght=$w -o Archivo-$w.ttf; done

C="npx lv_font_conv --bpp 4 --no-compress --format lvgl --lv-include lvgl.h"
NUM="0x2B,0x2E,0x30-0x39,0x2212"
$C --font Anton-Regular.ttf --size 300 -r $NUM -o fonts/fb_anton_300.c
$C --font Anton-Regular.ttf --size 240 -r $NUM -o fonts/fb_anton_240.c
$C --font Anton-Regular.ttf --size 182 -r $NUM,0x25 -o fonts/fb_anton_182.c
$C --font Anton-Regular.ttf --size 156 -r $NUM,0x25 -o fonts/fb_anton_156.c
$C --font Anton-Regular.ttf --size 116 -r 0x2E,0x30-0x39,0x41-0x5A -o fonts/fb_anton_116.c
$C --font Anton-Regular.ttf --size 84 -r 0x2E,0x30-0x39,0x41-0x5A -o fonts/fb_anton_84.c
$C --font Anton-Regular.ttf --size 82 -r 0x25,0x2E,0x30-0x39,0x41-0x5A -o fonts/fb_anton_82.c
$C --font Anton-Regular.ttf --size 64 -r 0x25,0x2E,0x30-0x39,0x41-0x5A -o fonts/fb_anton_64.c
$C --font Anton-Regular.ttf --size 50 -r 0x2C,0x2E,0x30-0x39 -o fonts/fb_anton_50.c
$C --font Archivo-700.ttf --size 19 -r 0x20-0x5A,0x2212 -o fonts/fb_archivo_19.c
$C --font Archivo-800.ttf --size 24 -r 0x20-0x5A,0x2212 -o fonts/fb_archivo_24.c
$C --font Archivo-800.ttf --size 26 -r 0x20-0x5A,0x2212 -o fonts/fb_archivo_26.c
$C --font Archivo-800.ttf --size 34 -r 0x20-0x5A,0x2212 -o fonts/fb_archivo_34.c
```

Skopiuj `fonts/*.c` do folderu szkicu. Wymagane są `--bpp 4` i `--no-compress`, inne ustawienia dadzą śmieci na ekranie. Archivo zawiera wielkie litery ASCII, cyfry, interpunkcję i minus U+2212, a Anton tylko znaki potrzebne w danym rozmiarze (patrz `-r`). **Nie ma małych liter ani polskich znaków**, więc teksty zamieniaj na wielkie litery.

---

Jeśli wdrażasz też `finboard-plakaty-ekrany.md`, użyj skryptu fontów z tamtego pliku. Zawiera wszystkie fonty stąd, z większą liczbą znaków.

---

## 6. Kod referencyjny

Cztery pliki. Kompilują się jako C i jako C++.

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

### `fb_poster.h`

```c
#pragma once
#include "fb_core.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    const char *hhmm, *date, *ticker, *price, *cur, *pct;   // pct bez znaku %, np. "+2.91" albo "-1.35"
    const char *status, *page;                              // "LIVE", "1/6"
    const float *spark; int n;                              // 0..1, od najstarszego
    const char *tape;                                       // "BTC 97,412.50 +1.84%   /   ..."
} hero_t;
void poster_hero(const hero_t *d);
void poster_hero_tick(uint32_t ms, uint32_t slot_ms);       // ms od wejścia na ekran, slot_ms = czas ekranu
typedef struct { const char *ticker, *pct, *price, *hhmm; } alert_t;  // pct np. "-8.4%"
void poster_alert(const alert_t *d);
void poster_alert_tick(uint32_t ms, uint32_t total_ms);
void poster_end(void);                                      // zwolnij bufory pomocnicze przy wyjściu z ekranu
#ifdef __cplusplus
}
#endif
```

### `fb_poster.c`

```c
#include "fb_poster.h"
#include <string.h>
#include <stdio.h>
#include <math.h>
LV_FONT_DECLARE(fb_anton_300) LV_FONT_DECLARE(fb_anton_240) LV_FONT_DECLARE(fb_anton_182) LV_FONT_DECLARE(fb_anton_156)
LV_FONT_DECLARE(fb_anton_116) LV_FONT_DECLARE(fb_anton_84) LV_FONT_DECLARE(fb_anton_82) LV_FONT_DECLARE(fb_anton_64) LV_FONT_DECLARE(fb_anton_50)
LV_FONT_DECLARE(fb_archivo_19) LV_FONT_DECLARE(fb_archivo_24) LV_FONT_DECLARE(fb_archivo_26) LV_FONT_DECLARE(fb_archivo_34)

static fb_t strip;                                          // taśma (Hero) albo kolumna tickera (Alert)
void poster_end(void) { fb_free(&strip); }

static void minus(char *o, size_t cap, const char *s) {     // '-' -> U+2212
    size_t k = 0; for (; *s && k + 4 < cap; s++) { if (*s == '-') { memcpy(o + k, "\xE2\x88\x92", 3); k += 3; } else o[k++] = *s; } o[k] = 0;
}
static const lv_font_t *fit(const char *s, int ls, int max, const lv_font_t *a, const lv_font_t *b) { return fb_text_w(a, s, ls) <= max ? a : b; }

// ---------- HERO ----------
#define FIELD_W 596
#define FIELD_H 268
typedef struct { uint32_t field, shape, prog, ink, live; } pal_t;
static const pal_t UP = { 0x00B565, 0x00C972, 0x3BF29B, 0x04140B, 0x12E07E },
                   DN = { 0xD8200F, 0xB3180A, 0x8A1006, 0xFFFFFF, 0xFF5A45 };
static const pal_t *pal; static const lv_font_t *h_font; static char h_pct[24];
static int16_t h_top[FIELD_W]; static int h_prog, h_base, h_dot, h_disc; static uint32_t tape_x;

static void hero_cols(int x1, int x2) {                     // przerysuj kolumny pola razem z liczbą na wierzchu
    lv_color_t f = FB_HEX(pal->field), s = FB_HEX(pal->shape), p = FB_HEX(pal->prog);
    for (int y = 0; y < FIELD_H; y++) { lv_color_t *d = fb.px + y * FB_W;
        for (int x = x1; x < x2; x++) d[x] = y < h_top[x] ? f : x < h_prog ? p : s; }
    lv_area_t c; c.x1 = x1; c.x2 = x2 - 1; c.y1 = 0; c.y2 = FIELD_H - 1;
    fb_text(&fb, h_font, h_pct, 20, h_base, -4, FB_HEX(pal->ink), &c, 0, 256);
    bool big = h_font == &fb_anton_300;
    fb_text(&fb, big ? &fb_anton_82 : &fb_anton_64, "%", big ? 28 : 24, big ? 112 : 104, 0, FB_HEX(pal->ink), &c, 0, 256);
    fb_dirty(x1, 0, x2 - x1, FIELD_H);
}
void poster_hero(const hero_t *d) {
    char b[24]; poster_end();
    pal = d->pct[0] == '-' ? &DN : &UP; minus(h_pct, sizeof h_pct, d->pct);
    h_font = fit(h_pct, -4, 560, &fb_anton_300, &fb_anton_240);
    h_base = h_font == &fb_anton_300 ? 271 : 258; h_prog = 0;
    for (int x = 0; x < FIELD_W; x++) {                     // górna krawędź sylwetki
        float u = d->n > 1 ? (float)x / (FIELD_W - 1) * (d->n - 1) : 0; int i = LV_MIN((int)u, LV_MAX(d->n - 2, 0));
        float v = d->n > 1 ? d->spark[i] + (d->spark[i + 1] - d->spark[i]) * (u - i) : 0;
        h_top[x] = (int16_t)(262 - v * 225);
    }
    hero_cols(0, FIELD_W);
    fb_fill(&fb, FIELD_W, 0, FB_W - FIELD_W, FB_H, FB_HEX(0x000000));
    fb_fill(&fb, 0, FIELD_H, FB_W, FB_H - FIELD_H, FB_HEX(0x000000));
    FB_TEXT(&fb_archivo_19, d->hhmm, 612, 26, 0, 0xFFFFFF);
    FB_TEXT(&fb_archivo_19, d->date, 670, 26, 0, 0xA9B8AF);
    FB_TEXT(fit(d->ticker, 0, 192, &fb_anton_82, &fb_anton_64), d->ticker, 612, 113, 0, 0xF2FFF7);
    const char *dot = strrchr(d->price, '.'); size_t k = dot ? (size_t)(dot - d->price) : strlen(d->price);
    memcpy(b, d->price, k); b[k] = 0;
    int x = FB_TEXT(&fb_anton_50, b, 612, 188, 0, 0xF2FFF7);
    if (dot) x = FB_TEXT(&fb_anton_50, dot, x, 188, 0, 0x9DB3A6);
    int cw = fb_text_w(&fb_archivo_19, d->cur, 0); bool wide = x + 12 + cw > 808;
    if (!wide) FB_TEXT(&fb_archivo_19, d->cur, LV_MAX(x + 12, 756), 186, 0, 0xA9B8AF);
    snprintf(b, sizeof b, "%s %s", wide ? d->cur : "WATCHLIST", d->page);
    FB_TEXT(&fb_archivo_19, b, 612, 222, 0, 0xA9B8AF);
    h_dot = FB_TEXT(&fb_archivo_19, d->status, 612, 252, 0, pal->live) + 23; h_disc = -1;
    int w = fb_text_w(&fb_archivo_24, d->tape, 0);          // taśma: jeden raz do bufora, potem tylko kopiowanie
    strip = fb_new(w, 36); fb_fill(&strip, 0, 0, w, 36, FB_HEX(0x000000)); tape_x = 0;
    fb_text(&strip, &fb_archivo_24, d->tape, 0, 28, 0, FB_HEX(0xF2FFF7), NULL, 0, 256);
    fb_dirty(0, 0, FB_W, FB_H);
}
void poster_hero_tick(uint32_t ms, uint32_t slot) {
    int p = LV_MIN((int)((uint64_t)ms * FIELD_W / slot) & ~3, FIELD_W);
    if (p > h_prog) { int a = h_prog; h_prog = p; hero_cols(a, p); }     // postęp = 4 px kolumny co ok. 100 ms
    tape_x = (ms * 46 / 1000) % (uint32_t)strip.w;
    for (int y = 0; y < 36; y++) {
        lv_color_t *d = fb.px + (272 + y) * FB_W, *s = strip.px + y * strip.w;
        for (int x = 0, o = (int)tape_x; x < FB_W; ) { int n = LV_MIN(FB_W - x, strip.w - o);
            memcpy(d + x, s + o, (size_t)n * sizeof(lv_color_t)); x += n; o = 0; }
    }
    fb_dirty(0, 272, FB_W, 36);
    int q = (int)lroundf((5 + sinf(ms * .004f) * 1.5f) * 4);
    if (q != h_disc) { h_disc = q; fb_fill(&fb, h_dot - 8, 238, 17, 17, FB_HEX(0x000000)); fb_disc(&fb, h_dot, 246, q / 4.f, FB_HEX(pal->live)); fb_dirty(h_dot - 8, 238, 17, 17); }
}

// ---------- BIG MOVER ALERT ----------
#define COL_W 310
#define COL_H 240
#define TILE  112
typedef struct { uint32_t field, dark, col; } apal_t;
static const apal_t A_DN = { 0xD8200F, 0x7D0F05, 0x0A0201 }, A_UP = { 0x007A45, 0x00462A, 0x010A05 };
static const apal_t *ap; static bool a_up; static int a_bar;
void poster_alert(const alert_t *d) {
    char b[24]; poster_end();
    a_up = d->pct[0] != '-'; ap = a_up ? &A_UP : &A_DN; minus(b, sizeof b, d->pct); a_bar = FB_W;
    fb_fill(&fb, 0, 0, FB_W, FB_H, FB_HEX(ap->field));
    FB_TEXT(&fb_archivo_26, "BIG MOVER", 20, 36, 1, 0xFFFFFF);
    const lv_font_t *f = fit(b, -3, 476, &fb_anton_182, &fb_anton_156);
    FB_TEXT(f, b, 328, f == &fb_anton_182 ? 200 : 189, -3, 0xFFFFFF);
    int x = FB_TEXT(&fb_archivo_34, d->ticker, 334, 276, 0, 0xFFFFFF);
    x = FB_TEXT(&fb_archivo_34, d->price, LV_MAX(x + 8, 434), 276, 0, 0xFFFFFF);
    if (x < 720) FB_TEXT(&fb_archivo_26, d->hhmm, 800 - fb_text_w(&fb_archivo_26, d->hhmm, 0), 275, 0, 0xFFFFFF);
    fb_fill(&fb, 0, 297, FB_W, 14, FB_HEX(0xFFFFFF));
    // kolumna: 3 kafle po 112 px (biały, kolor, kolor), potem samo przewijanie bufora
    strip = fb_new(COL_W, 3 * TILE); fb_fill(&strip, 0, 0, COL_W, 3 * TILE, FB_HEX(ap->col));
    f = fit(d->ticker, 0, 204, &fb_anton_116, fit(d->ticker, 0, 204, &fb_anton_84, &fb_anton_64));
    int tb = f == &fb_anton_116 ? 106 : f == &fb_anton_84 ? 92 : 83;   // linia bazowa w kaflu
    for (int i = 0; i < 3; i++) fb_text(&strip, f, d->ticker, 18, i * TILE + tb, 0, FB_HEX(i == 0 ? 0xFFFFFF : ap->field), NULL, 0, 256);
    fb_dirty(0, 0, FB_W, FB_H);
}
void poster_alert_tick(uint32_t ms, uint32_t total) {
    int H = 3 * TILE, o = (int)(ms * 70 / 1000 % (uint32_t)H); if (!a_up) o = (H - o) % H;     // spadek: w dół, wzrost: w górę
    for (int y = 0; y < COL_H; y++) memcpy(fb.px + (50 + y) * FB_W, strip.px + ((y + o) % H) * COL_W, COL_W * sizeof(lv_color_t));
    int on = (int)(ms / 625 % 3); if (a_up) on = 2 - on;
    for (int i = 0; i < 3; i++) for (int r = 0; r < 44; r++) { int in = (a_up ? 43 - r : r) * 33 / 44;
        fb_fill(&fb, 226 + in, 78 + i * 66 + r, 66 - 2 * in, 1, FB_HEX(i == on ? 0xFFFFFF : ap->dark)); }
    fb_dirty(0, 50, COL_W, COL_H);
    int w = ms >= total ? 0 : (int)((uint64_t)FB_W * (total - ms) / total);
    if (w < a_bar) { fb_fill(&fb, w, 297, a_bar - w, 14, FB_HEX(ap->dark)); fb_dirty(w, 297, a_bar - w, 14); a_bar = w; }
}
```

### Przykładowe dane

```c
static const float spark[8] = { .10f, .20f, .27f, .40f, .50f, .68f, .82f, .95f };
static const hero_t hero = { "16:42", "TUE 22 DEC", "NVDA", "184.26", "USD", "+2.91", "LIVE", "1/6", spark, 8,
  "BTC 97,412.50 +1.84%   /   TSLA 412.77 \xE2\x88\x92" "2.48%   /   CDR 268.40 +3.12%   /   " };

static const alert_t alert_data = { "TSLA", "-8.4%", "377.69 USD", "16:42" };
```

Przekazane napisy i tablica `spark` są czytane tylko w chwili wywołania, kod nie zapamiętuje wskaźników.

---

## 7. Odbiór

Udział odświeżanego ekranu zmierzony na komputerze, przy ticku co 33 ms:

| Scena | Średnio | Maks. w jednej klatce |
|---|---|---|
| Hero | 15% | 17% |
| Alert | 31% | 31% |

Jeśli Alert nie trzyma ok. 30 kl./s, zmniejsz częstotliwość ticku do 50 ms. Prędkości zależą od czasu, nie od liczby klatek, więc animacja zachowa tempo.

Lista kontrolna:

- [ ] Wiersze `311..319` są czarne na każdym ekranie i w trakcie każdej animacji.
- [ ] Kolory się zgadzają. Jeśli są całkiem błędne, sprawdź `LV_COLOR_16_SWAP`.
- [ ] Wielka cyfra `0` w Hero jest cała (jeśli nie: `LV_FONT_FMT_TXT_LARGE`).
- [ ] Hero wyświetla poprawnie: `+2.91`, `+0.47`, `-1.35`, `-12.48`, `BTCUSD` z ceną `97,412.50`.
- [ ] Alert wyświetla poprawnie: `TSLA -8.4%`, `GOOGL +12.6%`, `BTCUSD` z ceną `97,412.50 USD`.
- [ ] Taśma notowań przewija się bez szwu.
- [ ] Po zamknięciu Alertu poprzedni ekran wraca w całości.
- [ ] Wolna pamięć PSRAM nie maleje po 50 przełączeniach Hero ↔ Alert.
