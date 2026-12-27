# Finboard — Stan prac i plan kontynuacji

**Ostatnia aktualizacja:** 2026-12-27  
**Cel nadrzędny (2 części):**
1. **Część 1 (UKOŃCZONA W KODZIE — do testu na fizycznej płytce):** Nowy wygląd i animacje aplikacji mobilnej (`tiny-hardware-preview`) wg systemu projektowego **„Poświata”** (`finboard-handoff/`).
2. **Część 2 (NASTĘPNE ZADANIE):** Zrównanie ekranów stylu **Standard** na samej płytce (ESP32-S3 / LVGL w `07_LVGL_V8_Test`) z nowym wyglądem z `finboard-handoff/prototyp/Lcd.dc.html` i `ekrany/LCD-Standard.jpg`.

---

## Stan repozytoriów i gałęzi

### 1. Aplikacja towarzysząca (`tiny-hardware-preview`)
- **Ścieżka:** `Arduino/examples/app/tiny-hardware-preview`
- **Gałąź:** `ui-poswiata` (czyste drzewo robocze)
- **Ostatni commit:** `b296bbc` (`chore(ui): Stage 5 cleanup`)
- **Historia commitów na `ui-poswiata`:**
  - `5c7cad8` — baseline przed zmianą UI
  - `fb7edce` — Etap 2: fundament „Poświata” (fonty, tokeny, światło ambientowe, nawigacja, kontrolki, arkusze)
  - `0c6ddd0` — Etap 3: Digital Twin LCD (Standard wg `Lcd.dc.html`, Plakatowy wg firmware, 9 choreografii przejść, gesty swipe / przytrzymanie)
  - `d0f62e4` — Etap 4: zakładka Pulpit + arkusze (`Urządzenia`, `Nowa scena`, `Komunikat`, `Pomodoro`)
  - `65bddda` — Etap 4: zakładka Rynki (`Watchlist`, `Global Pulse`, `Heatmapa`, `Dodaj walor`)
  - `1af398a` — Etap 4: zakładka Ekrany + 7 arkuszy konfiguracji (w tym edycja Portfela i `Smart Skip`)
  - `2c1884d` — Etap 4: zakładka Studio (`Motyw`, `Noc & Plan`, `Alerty` z ostrzeżeniami konfliktów)
  - `70298b6` — Etap 4: zakładka Sprzęt (ściśle wg zatwierdzonej Opcji A)
  - `1e97405` — poprawki po niezależnym audycie QA (izolacja `--tint` na liście ekranów, zawijanie tytułów, `prefers-reduced-transparency` na pigułce synchronizacji, responsywny kompaktowy Digital Twin, poświata podzakładek `/rynki` i `/studio`)
  - `b296bbc` — Etap 5: sprzątanie nieużywanych komponentów starego UI i martwych klas CSS
- **Weryfikacja techniczna:** `npx tsc --noEmit` (0 błędów), `npx vitest run` (64/64 testy OK), `npm run build` (client + SSR + Nitro OK).
- **Uruchomienie lokalnie:**
  ```powershell
  cd "..\app\tiny-hardware-preview"
  npm run dev
  ```

### 2. Firmware płytki ESP32-S3 (`07_LVGL_V8_Test`)
- **Ścieżka:** `Arduino/examples/07_LVGL_V8_Test`
- **Gałąź:** `poster-style`
- **Status:** Nietknięty podczas prac nad aplikacją. Poprzednie optymalizacje (zwolnienie ~32 KB wewnętrznego SRAM przez przeniesienie buforów do PSRAM, priorytet `task_api = 3`, lekka synchronizacja `/api/v1/status`, `night_active`, biały dwukropek w zegarze nocnym Plakatowym) działają stabilnie na sprzęcie.

---

## Podsumowanie wykonanej przebudowy aplikacji („Poświata”)

### Co działa
- **Fundament i motywy (Dark & Light):**
  - Fonty `Albert Sans` (UI), `Inter Tight` (liczby `tabular-nums`, LCD Standard) oraz `Anton` / `Archivo` (LCD Plakatowy).
  - Jeden kolor dominujący `--tint` na ekran, 6-punktowe światło ambientowe `.bgl` reagujące na jasność LCD i aktywny ekran/podzakładkę.
  - Karty `28px` bez `backdrop-filter`; rozmycie szkła wyłącznie na warstwach pływających (`.nav`, `.sheet`, `.pend`, `.toast`, `.twg`, `.rs`, `.syn`).
  - Komplet 46 ikon z `finboard-handoff/ikony.json`, arkusze `36px` ze skalowaniem i rozmyciem tła `.main`, pełna obsługa `prefers-reduced-motion` i `prefers-reduced-transparency`.
- **Podgląd płytki (Digital Twin):**
  - **Styl Standard** (`src/components/StandardLcdScreens.tsx`): odtworzony 1:1 wg `finboard-handoff/prototyp/Lcd.dc.html` (wszystkie 10 ekranów + zegar nocny, boot, Komunikat, Pomodoro, Duży ruch; tryb ciemny/jasny LCD; prawdziwe dane z `finboardStore` / `/api/v1/status`).
  - **Styl Plakatowy** (`src/components/PosterPreview.tsx`): zachowany wierny firmware'owi (w tym nocny zegar z białym dwukropkiem i brak animacji slajdu).
  - **Obudowa i ruch** (`src/components/HardwarePreview.tsx`): metaliczna ramka z przesuwanym kablem USB-C (`90°`/`270°`), poświatą `.halo`, odbiciem `.refl` i wszystkimi 9 animacjami z `animacje.css` (`slide`, `up`/`down`, `alert`, `night`, `off`/`on`, `style`, `wipe`, `fade`).
- **Wszystkie 5 zakładek i arkusze** z zachowaną bez zmian komunikacją z płytką (`finboardApi.ts`, `deviceConfig.ts`, `finboardStore.tsx`):
  - **Pulpit (`/`):** przełącznik urządzeń, `LIVE`/`OFF`, 4-kreskowe WiFi z realnego RSSI, przełącznik motywu aplikacji, Standby, pasek rotacji, 5-przyciskowy pilot, świetlny suwak jasności + 4 presety, karuzela scen + `Nowa scena`, karty i arkusze `Komunikat` oraz `Pomodoro`.
  - **Rynki (`/rynki`):** `Watchlist` (siatka `1..8`, karty/siatka, sparkline/OHLC, drag&drop + klawiatura, rezerwa, monochromatyczne sparkline'y, pełny katalog 39 walorów + własny symbol), `Global Pulse` (dokładnie 16 instrumentów obsługiwanych przez firmware), `Heatmapa`.
  - **Ekrany (`/ekrany`):** metryki i proporcjonalny pasek cyklu, jednakowy czas, kolejność 10 ekranów z drag&drop i rozwijanym czasem, `Smart Skip`, tester przejść (zablokowany w Plakatowym) oraz 7 arkuszy konfiguracji (w tym multi-select kategorii w `Market News`).
  - **Studio (`/studio`):** `Motyw` (Standard/Plakatowy z mini-LCD, blokada trybu jasnego w Plakatowym, 4 motywy + kreator palety z kontrastem WCAG, obrót 180° USB-C), `Noc & Plan` (oś 24h, 3 tryby nocne), `Alerty` (Duży ruch, Przed danymi makro, Alerty cenowe, test alertu).
  - **Sprzęt (`/sprzet`):** Demo / Płytka w sieci z obsługą błędów, Zapisane płytki (dodawanie ręczne + zmiana nazwy), `X-Api-Key`, Zaawansowane: realna diagnostyka (`WiFi RSSI`, `Czas pracy`, `Heap`, `PSRAM`), pełny eksport/import JSON, Restart i Reset fabryczny.

### Co zostało dodane (względem poprzedniej aplikacji / projektu)
- **Gesty na dużym podglądzie płytki (Pulpit):** przesunięcie w lewo/prawo zmienia ekran (`prev`/`next`), przytrzymanie `> 450 ms` przypina/odpina ekran (`togglePin`).
- **Edycja istniejących pozycji Portfela P&L:** dodano akcję `updatePortfolioPosition` w `finboardStore.tsx` (wraz z testem jednostkowym) i formularz edycji w arkuszu Portfela.
- **Włącznik `Global Pulse w rotacji`** bezpośrednio w zakładce `Rynki > Global Pulse`.
- **`Podgląd trybu nocnego` dla wszystkich 3 zachowań** (`ambient`, `dim`, `off`), zgodnie z obsługą `night_preview` w firmware.
- **Ostrzeżenia o konfliktach z 1-tap naprawą** (`PoswiataConflictNotice`) w `Studio > Alerty` (np. wyłączony Kalendarz lub pomijanie Kalendarza w Smart Skip przy podświetleniu makro).

### Co zostało usunięte i dlaczego
- **Z projektu `finboard-handoff` (brak obsługi w aplikacji i API firmware — zatwierdzona Opcja A):**
  - Symulowane **OTA i wgrywanie pliku `.bin`**, **skaner radarowy mDNS**, pole **PIN/token** w „Dodaj płytkę”, formularze **WiFi (SSID/hasło/mDNS)**, **strefy czasowej / 12h–24h**, **klucza Finnhub API** oraz fikcyjne kafelki **Matryca LCD (FPS)** i **5 źródeł danych** — firmware nie ma na to endpointów HTTP.
  - Opcja testu **Makro** w `Studio > Alerty > Sprawdź na płytce` — firmware nie ma zdalnego polecenia `OVL_CMD_MACRO_ALERT`.
  - Przełącznik `Spółki z watchlisty` (`eauto`) w `Earnings Calendar` — firmware zawsze automatycznie dołącza spółki z watchlisty.
  - 4 dodatkowe instrumenty Global Pulse spoza `PULSE_TABLE` w firmware (zostało dokładnie 16 wspieranych).
  - Nieprawdziwe dopiski z prototypu o konwersji PLN→USD w Portfelu i synchronizacji SSE/WS `< 0,5 s`.
- **Ze starego interfejsu (Etap 5 — sprzątanie):**
  - Usunięto nieużywane pliki: `AmbientBackdrop.tsx`, `GlassSheet.tsx`, `KineticControls.tsx`, `PoswiataShowcase.tsx`, `screenSummary.ts` oraz martwe klasy `@utility` z `styles.css`.

### Czego NIE sprawdzono (do wykonania jutro)
- **Test na fizycznej płytce ESP32 w sieci LAN:** w momencie testu `http://finboard.local/api/v1/info` oraz `http://192.168.0.37/api/v1/info` nie odpowiadały (płytka była wyłączona lub pod innym IP).

---

## Plan na jutro (krok po kroku)

### Krok 1: Weryfikacja nowej aplikacji na prawdziwej płytce (Etap 6)
Po włączeniu płytki ESP32 i uruchomieniu `npm run dev` w `tiny-hardware-preview`:
1. **Sprzęt:** przełączyć na `Płytka w sieci`, wpisać adres płytki (np. `http://finboard.local` lub IP) i kliknąć `Połącz i pobierz stan` → sprawdzić realną diagnostykę (`RSSI`, `Czas pracy`, `Heap`, `PSRAM`), eksport/import JSON i zachowanie po odłączeniu płytki (błąd połączenia).
2. **Pulpit:** sprawdzić gesty swipe / przytrzymanie na podglądzie, przyciski pilota (`Poprzedni`, `Pauza`, `Przypnij`, `Następny`, `Odśwież`), suwak jasności na żywo, Standby, wysłanie `Komunikatu` i `Pomodoro`, sceny oraz przełączenie trybu jasnego/ciemnego aplikacji.
3. **Rynki:** zmiana liczby spółek (`1..8`), kafelki (`Siatka`/`Karty`), `Sparkline`/`OHLC`, kolejność drag&drop, dodanie/usunięcie waloru, `Global Pulse w rotacji` i podmiana slotów, ustawienia Heatmapy.
4. **Ekrany:** kolejność ekranów, włączanie/wyłączanie, zmiana czasu ekranu, `Smart Skip`, arkusze (`Świece`, `Macro`, `Kalendarz`, `Movers`, `Earnings`, `Portfel` z edycją pozycji, `News` multi-select).
5. **Studio:** przełączenie `Standard ↔ Plakatowy` na żywo, zmiana motywu/trybu + pasek `Niezapisany motyw → Zastosuj` (restart NVS), obrót `90°/270°` na żywo, `Podgląd trybu nocnego` dla wszystkich 3 trybów, `Alerty` + `Wyślij testowy alert`.
6. Po pomyślnym teście: scalić gałąź `ui-poswiata` do `main` w repozytorium aplikacji.

### Krok 2: Nowe ekrany stylu Standard na samej płytce (LVGL)
Osobne zadanie w `07_LVGL_V8_Test` (firmware):
- Zrównać wygląd ekranów **Standard** w LVGL z `finboard-handoff/prototyp/Lcd.dc.html` oraz planszą `finboard-handoff/ekrany/LCD-Standard.jpg` (bez ruszania stylu Plakatowego, sieci i stabilności SRAM/PSRAM).
