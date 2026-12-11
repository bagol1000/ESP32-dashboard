# TODO — co dalej

Stan na 2026-11-20 (firmware 6.1, gałąź `ui-redesign`).

## 0. Porządki w repo

- [ ] Zacommitować bieżącą pracę z `ui-redesign` (29 zmienionych plików + nowe: `api_server.*`,
      `market_hours.*`, nowe fonty, `tests/host/market.test.mjs`) — najlepiej w kilku logicznych commitach.
- [ ] Ujednolicić ArduinoJson 7: `StaticJsonDocument` → `JsonDocument` (6 miejsc w starszych fetcherach).

## 1. Integracja z aplikacją na telefon

Obecne API (`/api/v1/info`, `/config`, `/restart`) wystarcza do zmiany ustawień urządzenia, które już
jest w sieci domowej. Do pełnej aplikacji brakuje (kolejność = priorytet):

- [ ] **Provisioning WiFi** — SSID/hasło i klucz Finnhub są zaszyte w `secrets.h`.
      Tryb konfiguracji przy braku sieci: SoftAP + portal albo BLE (`WiFiProv`). Dane zapisane w NVS,
      `secrets.h` tylko jako wartości domyślne. Klucz Finnhub ustawiany z aplikacji.
- [ ] **Endpoint z danymi** — `GET /api/v1/status` (lub `/data`): bieżący ekran, WiFi, ceny z watchlisty,
      czas ostatniego quote'a, stan ładowania per symbol, **błędne symbole** (dziś niepoprawny ticker
      jest akceptowany i po prostu nigdy się nie ładuje).
- [ ] **Unikalne wykrywanie urządzeń** — nazwa mDNS `finboard-XXXX` (z MAC) zamiast stałej `finboard`,
      własny typ usługi `_finboard._tcp` z TXT (`fw`, `api`). W aplikacji iOS: `NSBonjourServices`
      + `NSLocalNetworkUsageDescription`.
- [ ] **Sterowanie na żywo** — `POST /api/v1/control` (następny/poprzedni ekran, pauza rotacji,
      jasność bez zapisu do NVS). Dziś każda zmiana jasności = zapis do flasha (problem przy suwaku).
- [ ] **OTA** — zmiana schematu partycji z „Huge APP (No OTA)” na wariant z OTA (16 MB flash wystarczy),
      endpoint do wgrania firmware z aplikacji.
- [ ] **Push zamiast odpytywania** — WebSocket lub SSE (zmiana configu, nowe ceny). Do tego czasu
      aplikacja może pollować `generation` z `/info`.
- [ ] **Bezpieczeństwo** — parowanie (np. kod/PIN pokazany na ekranie → token zapisany w NVS)
      zamiast tokenu wkompilowanego w `secrets.h`; rozważyć HTTPS.

Przy każdej zmianie API: aktualizacja tabeli w `README.md` i sekcji API w `CLAUDE.md`.
Zmiany niekompatybilne → `/api/v2`. Nowe pola w `AppSettings` → podbić `FIRMWARE_NVS_VER`.

## 2. Funkcje

Szczegółowa lista pomysłów na dalsze unowocześnienie UI (Heatmapa NASDAQ, Global Pulse, Boot Splash, panel WWW pod `finboard.local`, styl kartowy Watchlisty, EMA20/RSI14, tryb nocny): **`docs/UI_IDEAS.md`**.

- [ ] Newsy finansowe (Finnhub `/news?category=general`) — nowy ekran.
- [ ] Surowce: Gold, Silver.
- [ ] Indeksy: S&P 500, NASDAQ.
- [ ] Strefa czasowa jako ustawienie (dziś zaszyte `Europe/Warsaw` w `setup()`).

## 3. Obudowa

- [ ] Wyrenderować i wydrukować testowo `enclosure/obudowa_stojak.scad` (instrukcja: `enclosure/INSTRUKCJA.md`),
      sprawdzić pasowanie płytki, USB-C i przycisków.
