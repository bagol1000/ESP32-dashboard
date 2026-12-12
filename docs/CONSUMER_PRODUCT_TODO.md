# Plan zmian pod produkt konsumencki (sprzedaż)

Lista rzeczy do uproszczenia i wdrożenia przed wypuszczeniem `finboard` jako gotowego produktu dla klientów końcowych (audyt z 2026-12-12).

---

## 1. Co usunąć z głównego widoku aplikacji (lub schować pod „Zaawansowane”)

- [ ] **Przełącznik `Demo (Symulacja)` / `Na żywo (LAN)`** (`ConnectionCard.tsx`)
  - Kupujący fizyczne urządzenie nie powinien widzieć trybu Demo ani ręcznie klikać „Połącz i pobierz stan” — aplikacja powinna łączyć się automatycznie z jego urządzeniem (tryb Demo tylko na stronie sprzedażowej / przed pierwszym sparowaniem).
- [ ] **Klucze API (`Finnhub API Key`, `Wymagaj nagłówka X-Api-Key`)** (`NetworkCard.tsx`)
  - Konsument nie zakłada konta na Finnhub i nie konfiguruje nagłówków HTTP.
  - Docelowo dane rynkowe idą przez własny serwer/proxy (cache'ujący notowania dla wszystkich klientów), a bezpieczeństwo w LAN zapewnia parowanie 6-cyfrowym kodem PIN z ekranu.
- [ ] **Diagnostyka inżynierska** (`DiagnosticsCard.tsx`)
  - Usunąć z głównego ekranu: *Wolny Heap (KB)*, *Wolny PSRAM (MB)*, *11,5 MHz · ST7701*, *FPS*, *req/min*, *WiFi RSSI (dBm)* oraz nazwy dostawców (`Binance`, `Finnhub`, `Yahoo Finance`, `ForexFactory`, `Alternative.me`).
  - Zostawić proste statusy: **Sygnał WiFi** (*Świetny / Dobry / Słaby*) i **Status notowań** (*Aktualne*). Szczegóły techniczne schować w sekcji „Informacje techniczne”.
- [ ] **Wgrywanie `.bin`, etapy `SHA / Flash` i `Eksport / Import JSON`** (`UpdateCard.tsx`)
  - Zostawić jeden prosty przycisk **„Aktualizuj oprogramowanie”** z krokami *Pobieranie → Instalacja → Gotowe*.
  - Eksport/Import JSON i wgrywanie `.bin` schować w ukrytym menu „Zaawansowane” lub usunąć w wersji produkcyjnej.
- [ ] **Ukryć funkcje-makiety, które jeszcze nie działają na sprzęcie**
  - W wersji sprzedażowej każdy widoczny przełącznik w aplikacji musi realnie działać na ESP32 (obecnie do wdrożenia lub ukrycia: *Global Pulse*, *Market News*, *Tryb nocny / Ambient Clock*, *Alerty cenowe* poza testowym, *OTA*).

---

## 2. Nazwy i komunikaty do uproszczenia

| Obecnie | Docelowo dla klienta |
|---|---|
| `Sprzęt` / `Sprzęt i system` | **Urządzenie** lub **Ustawienia** |
| `Płytka` (w całej aplikacji) | **Urządzenie** (lub docelowa nazwa marki) |
| `90° · USB-C z prawej` / `270° · USB-C z lewej` | **Kabel po prawej** / **Kabel po lewej** *(bez stopni)* |
| `Aktualizacja OTA` | **Aktualizacja oprogramowania** |
| `Wersja firmware` | **Wersja systemu** |
| `Nazwa sieci WiFi (SSID)` | **Sieć WiFi** |
| `Nazwa w sieci lokalnej (mDNS)` | ukryć *(automatyczne wykrywanie)* |
| `WiFi RSSI (-55 dBm)` | **Sygnał WiFi** *(kreski + opis słowny)* |
| `Standby` | **Uśpij ekran** / **Wygaszacz** |
| `Slide` / `Brak` | **Przesuwanie** / **Natychmiastowe** |
| `Watchlist` / `Movers` / `Heatmap` / `Macro` | ujednolicić język — spójnie po polsku (*Obserwowane*, *Liderzy dnia*, *Mapa rynku*, *Makro*) albo spójnie po angielsku |

---

## 3. Kluczowe elementy infrastruktury produktowej (przed sprzedażą)

- [ ] **Pierwsza konfiguracja WiFi z telefonu (SoftAP / BLE)** — zamiast zaszytego `secrets.h`.
- [ ] **Prawdziwe OTA** — zmiana partycji ESP32 z `No OTA` na schemat z OTA + bezpieczny serwer z aktualizacjami.
- [ ] **Własne API / proxy danych rynkowych** — brak klucza Finnhub we flashu klienta, obejście limitów per urządzenie, odporność na zmiany zewnętrznych API.
- [ ] **Unikalne wykrywanie urządzeń w LAN** — `finboard-XXXX` z MAC + usługa `_finboard._tcp` oraz parowanie PIN-em.
- [ ] **Obudowa 3D / produkcyjna** — finalne testy wydruku, pasowanie USB-C i przycisków (`enclosure/obudowa_stojak.scad`).
