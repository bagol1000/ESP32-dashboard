# Pomysły na dalsze unowocześnienie UI — finboard

Zapisane po sesji modernizacji UI i stabilizacji matrycy (2026-12-05).
Wszystkie poniższe propozycje respektują ograniczenia panelu ST7701 (`820×320`, `LV_OPA_COVER` / pre-miksowane kolory, poziome linie 2 px, czcionki >= 14 px SemiBold/Medium, pas `px 0..8` na dole jako czysta czerń, `LCD_BOUNCE_LINES = 10`, `LCD_PCLK_HZ = 11.5 MHz`).

---

## 1. Nowe ekrany „wow” pod proporcje 820×320

- [x] **Heatmapa NASDAQ (styl Finviz)**
  - **Zero dodatkowych zapytań HTTP** — korzysta w całości z już pobieranej puli 43 spółek w `s_nasdaq_cache`.
  - Siatka kafelków kolorowanych pre-miksowanymi odcieniami od głębokiej zieleni przez neutralny grafit po czerwień (proporcjonalnie do `change_pct`), z tickerem i `%` w środku.
- [ ] **Ekran „Global Pulse” (indeksy, surowce, waluty)**
  - 6 kart (3×2) ze sparkline'ami: np. S&P 500 (`^GSPC`), NASDAQ 100 (`^NDX`), WIG20 (`WIG20.WA`), Złoto (`GC=F`), USD/PLN (`PLN=X`), US 10Y (`^TNX`) — przez istniejący parser Yahoo.
- [ ] **Ekran „Market News”**
  - 3–4 najświeższe nagłówki z Finnhub (`/news?category=general`, istniejący klucz API) z kolorową pigułką źródła (`REUTERS`, `CNBC`) i czasem (`14M AGO`).
- [ ] **Ekran startowy (Boot Splash Screen)**
  - Zamiast pustych `--` przez pierwsze 10–15 s po włączeniu: minimalistyczny ekran `FINBOARD` ze statusem WiFi i paskiem postępu (`WIFI OK · CHARTS 5/8 · MACRO · CALENDAR`), płynnie przechodzący do Watchlisty po zakończeniu fazy inicjalnej.

---

## 2. Nowoczesne detale na istniejących ekranach

- [x] **Styl kartowy na Watchliście (Cards + Accent Strip)** (dodatkowo gęstość siatki `auto/1/2/4/6/8` z trybem hero `1×1`)
  - Zamiast samej siatki linii podziału: zaokrąglone karty na `COL_SURFACE` (`#0D1014`) z 6 px odstępami i 2 px kolorowym paskiem akcentu (`COL_UP`/`COL_DOWN`) na górnej krawędzi karty.
- [ ] **Nowoczesny wskaźnik Fear & Greed (styl Apple Watch / kokpit)**
  - Zastąpienie kanciastego `lv_meter` ze wskazówką przez gładki łuk (`lv_arc` / custom-draw) z białą kropką/znacznikiem osadzonym bezpośrednio na łuku — środek półkola pozostaje czysty dla jeszcze bardziej czytelnej liczby i statusu.
- [x] **Wykres świecowy „Pro” (0 dodatkowych zapytań HTTP)**
  - Druga średnia **EMA(20)** w chłodnym cyjanie obok bursztynowej **EMA(9)** (lub **VWAP**).
  - Kompaktowa pigułka **RSI(14)** w lewym panelu (zielona `<30`, czerwona `>70`), liczona lokalnie z obecnych 64 świec.
  - Etykieta zakresu czasowego okna (np. `5M · 5H`).
- [ ] **Odliczanie do otwarcia giełdy w nagłówku**
  - Poza godzinami sesji zamiast suchego `MARKET CLOSED`: np. `NYSE IN 3H 42M` (na bazie istniejącej logiki sesji, DST i świąt w `market_hours.cpp`).

---

## 3. Funkcje „gotowego urządzenia” (UX i sterowanie)

- [ ] **Wbudowany panel WWW pod `http://finboard.local`**
  - Serwowany bezpośrednio z Flasha przez `api_server.cpp` (~1,7 MB wolnego Flasha).
  - Ciemny, responsywny interfejs na telefon/desktop: edycja watchlisty, suwak jasności na żywo (bez zapisu do NVS przy każdym ruchu), przyciski **Poprzedni / Następny ekran / Pauza**, wybór motywu, interwału i aktywnych ekranów, podgląd bieżących notowań.
- [ ] **Tryb nocny (Night / Ambient Mode)**
  - Harmonogram przyciemniania (np. `23:00–07:00`) + opcjonalny minimalistyczny widok dużego zegara z 2–3 kluczowymi cenami na dole.
- [ ] **Wizualne alerty ruchu (Big Mover Banner)**
  - Wyróżnienie/baner alertowy, gdy ticker z watchlisty przekroczy próg zmiany (np. `±5%`) lub zadaną cenę.

---

## Sugerowana kolejność na kolejną sesję (największy efekt „wow”)

1. **Heatmapa NASDAQ** (zero nowych API, maksymalny efekt wizualny na 820×320).
2. **Kartowy styl Watchlisty + nowy łuk Fear & Greed + EMA(20) & RSI(14) na wykresie świecowym**.
3. **Boot Splash + wbudowany panel WWW pod `finboard.local` ze sterowaniem na żywo**.
