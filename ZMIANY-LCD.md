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
