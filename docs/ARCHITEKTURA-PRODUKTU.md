# Finboard v6.6 — Architektura produktu i przewodnik deweloperski

Dokumentacja techniczna systemu **Finboard** (firmware **v6.6**, schemat NVS **v27**) oraz aplikacji towarzyszącej (`tiny-hardware-preview`). Wszystkie opisane ścieżki, struktury danych, partycje i mechanizmy odpowiadają bieżącej implementacji w repozytorium.

---

## 1. Przegląd systemu

System składa się z czterech warstw: urządzenia biurkowego na układzie **ESP32-S3** (16 MB Flash, 8 MB OPI PSRAM, wyświetlacz Waveshare ST7701 3.16" 320 × 820 obracany programowo do 820 × 320, bezpieczna strefa robocza `820 × 311` + pas ochronny `9 px` `#000000` dla `LCD_BOUNCE_LINES = 10`), sieci lokalnej LAN, aplikacji towarzyszącej (Web / Capacitor Android & iOS) oraz statycznego serwera aktualizacji OTA.

```mermaid
flowchart LR
    subgraph ESP["ESP32-S3 LCD 3.16 cala (Firmware v6.6)"]
        subgraph C0["Core 0 — Sieć, Dane, API, OTA"]
            TAPI["task_api (prio 3, 8 KB)\nHTTP :80 + mDNS + DNS Captive"]
            TDATA["task_data (prio 2, 16 KB)\nBinance / Finnhub / Yahoo / FF / F&G"]
            TWIFI["task_wifi (prio 1, 4 KB)\nReconnect + 45 s fallback SoftAP"]
            TOTA["ota_worker_task (prio 2, 12 KB)\nHTTPS stream + SHA-256 + Update"]
        end
        subgraph C1["Core 1 — Grafika i Interfejs"]
            LVGL["lvgl_port (prio 5)\nLVGL 8.3.11 + obrót 90/270 + ST7701"]
            UIC["ui_consumer (prio 3, 8 KB)\nKolejka 40 msg + rotacja + SmartSkip + nakładki"]
        end
        NVS[("Flash 16 MB\nNVS: finboard + finboard_net\nDual OTA: app0 / app1")]
        TDATA -->|"g_data_queue"| UIC
        TAPI <-->|"runtime_state / app_config"| UIC
        C0 <--> NVS
        UIC <-->|"example_lvgl_lock"| LVGL
    end

    subgraph LAN["Sieć lokalna LAN (Wi-Fi 2,4 GHz)"]
        HTTP["HTTP JSON /api/v1/*\nNagłówek X-Api-Key"]
        MDNS["mDNS finboard.local\nUsługa _finboard._tcp (TXT: id, ver, paired, name)"]
    end

    APP["Aplikacja Finboard\nWeb SPA / Capacitor Android & iOS"]
    OTA["Serwer OTA (HTTPS)\nGitHub Releases / Cloudflare R2\nmanifest.json + *.bin"]
    MKT["Zewnętrzne API rynkowe\nBinance, Finnhub, Yahoo,\nForexFactory, Alternative.me"]

    TAPI <--> HTTP
    TAPI --- MDNS
    HTTP <--> APP
    MDNS -.->|"Odkrywanie urządzeń"| APP
    TOTA <-->|"Pobieranie manifestu i obrazu"| OTA
    TDATA <-->|"HTTPS TLS"| MKT
```

### Kluczowe zasady współbieżności

- **Izolacja rdzeni:** cały stos sieciowy, TLS, HTTP API i pobieranie OTA pracują na **Core 0**, a rendering LVGL oraz logika ekranów (`ui_consumer_task`) na **Core 1**.
- **Mutex LVGL:** każda operacja spoza taska LVGL (w tym zapisy Flash NVS i `Update.write()` w OTA) musi być osłonięta `example_lvgl_lock()` / `example_lvgl_unlock()`, a po zapisie Flash wywoływane jest `lvgl_port_rgb_restart()`, żeby uniknąć kolizji GDMA/VSYNC z wyłączanymi przerwaniami Flash.
- **Alokatory PSRAM:** bufor odpowiedzi HTTP API (`12 KB`), dokumenty `ArduinoJson` (`ApiPsramAllocator`), kopie robocze `AppSettings`, bufor strumienia OTA (`4 KB`), pula LVGL (`256 KB`) oraz bufory świec/sparkline/plakatów lokowane są w **OPI PSRAM**, zostawiając wewnętrzny SRAM dla mbedTLS i stosów FreeRTOS.

---

## 2. Mapa pamięci Flash 16 MB i kompilacja (`partitions.csv`)

Firmware v6.6 przechodzi ze schematu `huge_app` (brak OTA) na własną tablicę partycji `partitions.csv` z dwoma slotami aplikacyjnymi po **5 MB** (`app0` i `app1`), co zapewnia bezpieczne aktualizacje OTA i automatyczny rollback bootloadera.

| Nazwa | Typ | Podtyp | Offset | Rozmiar (hex) | Rozmiar (dziesiętnie) | Przeznaczenie |
|---|---|---|---:|---:|---:|---|
| `nvs` | `data` | `nvs` | `0x9000` | `0x5000` | 20 KB | Trwałe ustawienia (`finboard` i `finboard_net`) |
| `otadata` | `data` | `ota` | `0xe000` | `0x2000` | 8 KB | Wskaźnik aktywnego slotu OTA i stan weryfikacji |
| `app0` | `app` | `ota_0` | `0x10000` | `0x500000` | 5 MB (5120 KB) | Slot firmware #0 |
| `app1` | `app` | `ota_1` | `0x510000` | `0x500000` | 5 MB (5120 KB) | Slot firmware #1 |
| `spiffs` | `data` | `spiffs` | `0xA10000` | `0x5E0000` | ~5,88 MB (6016 KB) | Zapasowy system plików na zasoby przyszłe |
| `coredump` | `data` | `coredump` | `0xFF0000` | `0x10000` | 64 KB | Zrzut diagnostyczny po ewentualnym crashu |

### Kompilacja i wgrywanie przez `arduino-cli` (Windows PowerShell)

Plik `partitions.csv` leży bezpośrednio w katalogu szkicu (`07_LVGL_V8_Test/`), więc opcja `PartitionScheme=custom` automatycznie go wykrywa i generuje binarny plik tablicy partycji.

```powershell
$CLI = "$env:LOCALAPPDATA\Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
$FQBN = "esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PartitionScheme=custom,PSRAM=opi,FlashMode=qio"
$BUILD = "$env:TEMP\finboard-build"

# 1. Kompilacja
& $CLI compile --fqbn $FQBN --build-path $BUILD .

# 2. Wgranie przez USB (podmień COMx na właściwy port płytki)
& $CLI upload -p COM5 --fqbn $FQBN --input-dir $BUILD
```

> **Ważne — jednorazowa migracja z `huge_app` przez USB:**  
> Płytki wgrane wcześniej schematem `PartitionScheme=huge_app` nie posiadają partycji `otadata` ani drugiego slotu `app1` (`ota_capable: false`). Nie można ich zaktualizować przez Wi-Fi OTA. Pierwsze przejście na schemat `custom` (v6.6) musi odbyć się **jednorazowo przez kabel USB** (`arduino-cli upload` zapisuje wówczas bootloader, nową tablicę partycji, `otadata` i obraz `app0`). Od tego momentu `ota_manager_is_capable()` zwraca `true` i wszystkie kolejne aktualizacje działają bezprzewodowo przez OTA.

---

## 3. Przechowywanie danych — dwa oddzielne namespace'y NVS

Dane trwałe w partycji `nvs` są świadomie rozdzielone na dwa niezależne obszary (`Preferences`):

### 3.1. Namespace `"finboard"` (`app_config.h` / `app_config.cpp`)

Przechowuje pełny stan interfejsu i konfiguracji użytkownika pod dwoma kluczami:
- `fw_ver` (`uint8_t`) — numer wersji schematu struktury (`FIRMWARE_NVS_VER = 27` w `config.h`),
- `cfg` (blob binarny) — struktura `AppSettings`.

Zawartość `AppSettings` (v27):
- **Ekran i wygląd:** `brightness` (`51..255`, poniżej `BRIGHTNESS_MIN_PWM = 51` podświetlenie ST7701 gaśnie), `rotation_sec`, `auto_rotate`, `transition` (`slide` / `none`), `theme` (`neon` / `classic` / `colorblind` / `custom`), `custom_up/down/accent`, `light_mode`, `ui_style` (`standard` / `poster`), `orientation` (`90` / `270`).
- **Ekrany i SmartSkip:** 10 ekranów rozpiętych na `active_mask` (ekrany 0–7) + `active_mask_hi` (bity 0–1 dla `SCR_PORTFOLIO` i `SCR_NEWS`), indywidualne czasy `screen_dwell[7]` + `screen_dwell_v25[3]`, `smart_skip_enabled` + `smart_skip_flags`.
- **Rynki i dane:** Watchlista `wl[WL_MAX]` (`WL_MAX = 8`) + `wl_density` / `wl_style` / `wl_chart_type`, wykres świecowy (`interval`, `chart_dwell_sec`, `chart_flags`: EMA9/EMA20/RSI14/Vol), `pulse_slots[6]`, Portfel `port[PORT_MAX]` (`PORT_MAX = 12` — na ekranie Standard automatycznie dzielony na 2 strony po maks. 6 pozycji dla 7–12 wpisów), `earn_days_before` + `earn_custom[8]`, `news_cats` + `news_count` (3 lub 4).
- **Tryb nocny i alerty:** `night_enabled`, `night_start_min`, `night_end_min`, `night_behavior` (`off` / `dim` / `ambient`), `night_dim_pct` (`5..30%`), `night_syms[2]`, `bm_*` (Big Mover Alert), `alerts[8]` (Price Alerts), `cal_alert_*` (pre-event Macro Alert).
- **Lokalizacja i identyfikacja (nowość v27):** `tz_iana[40]` (np. `"Europe/Warsaw"`), `tz_posix[48]` (np. `"CET-1CEST,M3.5.0,M10.5.0/3"`), `time_fmt_12h` (`0` = 24h, `1` = 12h), `device_name[24]` (puste → `"Finboard"`).

**Bezstratna migracja `v20..v26 → v27`:**  
Przy starcie `app_config_init()` porównuje `fw_ver` i długość bloba `len` z offsetami kolejnych wersji (`offsetof(...)`). Rozszerzenia schematu dokładają nowe pola z wartościami domyślnymi (dla `v25 → v26` dodatkowo przesuwane są `news_cats` i `news_count` zza `port[8]` za rozszerzoną tablicę `port[12]`) i zapisują zmigrowany rekord jako v27 — użytkownik nie traci Watchlisty ani Portfela po aktualizacji OTA.

### 3.2. Namespace `"finboard_net"` (`net_config.h` / `net_config.cpp`)

Przechowuje wyłącznie dane sieciowe, bezpieczeństwa i OTA w osobnych kluczach tekstowych/logicznych:
- `ssid` (`char[33]`) i `pass` (`char[65]`) — dane Wi-Fi z fallbackiem do `WIFI_SSID` / `WIFI_PASSWORD` z `secrets.h`, gdy w NVS nie zapisano jeszcze żadnego SSID.
- `paired` (`bool`) i `token` (`char[33]`, 32 znaki hex) — stan parowania kodem PIN i aktywny token `X-Api-Key`.
- `ota_url` (`char[160]`) — opcjonalne nadpisanie domyślnego `OTA_DEFAULT_MANIFEST_URL` z `config.h`.

### Dlaczego rozdzielono `"finboard"` i `"finboard_net"`?

1. **Odporność na migracje UI:** nawet gdyby w przyszłości doszło do twardego resetu struktury `AppSettings`, urządzenie zachowa zapisane Wi-Fi i parowanie — nie odetnie się od sieci.
2. **Bezpieczeństwo sekretów:** hasło Wi-Fi i token parowania nigdy nie przechodzą przez `config_to_json()` ani nie trafiają do `GET /api/v1/config` czy eksportu kopii zapasowej JSON.
3. **Czysty reset fabryczny:** `POST /api/v1/factory_reset` wywołuje `net_config_factory_reset(true)` (czyści `"finboard_net"`), zmuszając płytkę po restarcie do ponownego uruchomienia kreatora Wi-Fi SoftAP (o ile w obrazie produkcyjnym `secrets.h` ma puste dane Wi-Fi).

---

## 4. Konfiguracja Wi-Fi i tryb SoftAP (`wifi_prov.*`)

Moduł `wifi_prov.h` / `wifi_prov.cpp` zapewnia konfigurację bez użycia kabla i bez kompilowania hasła Wi-Fi:

1. **Nazwa sieci konfiguracyjnej:** `Finboard-XXXX`, gdzie `XXXX` to ostatnie 2 bajty bazowego adresu MAC z eFuse (4 wielkie znaki hex z `net_config_mac4()`, np. `Finboard-9350`).
2. **Start punktu dostępowego (`wifi_prov_start_ap()`):**
   - przełącza radio w `WIFI_AP_STA` (jednocześnie można skanować pobliskie sieci STA),
   - uruchamia otwartą sieć `Finboard-XXXX` pod adresem **`192.168.4.1`**,
   - uruchamia serwer `DNSServer` na porcie `53` kierujący wszystkie domeny (`*`) na `192.168.4.1`,
   - w `api_server.cpp` nieznane ścieżki zwracają `302 Found → http://192.168.4.1/` (automatyczne otwarcie okna **Captive Portal** w Android, iOS i Windows),
   - na ekranie LCD wyświetlana jest czytelna instrukcja `ui_overlay_show_wifi_setup(ap_ssid)`.
3. **Portal WWW (`GET /`):** serwuje z `PROGMEM` lekki, mobilny formularz HTML po polsku (`wifi_prov_portal_html()`), który wywołuje:
   - `GET /api/v1/wifi/scan` — `wifi_prov_scan()` zwraca maks. `WIFI_SCAN_MAX = 15` sieci 2,4 GHz, zdeduplikowanych po SSID (zachowany najsilniejszy RSSI) i posortowanych malejąco według siły sygnału,
   - `POST /api/v1/wifi/connect` — zapisuje `ssid` i `password` w `"finboard_net"` i uruchamia restart po `600 ms`.
4. **Automatyczny fallback po 45 s (`task_wifi` w `task_manager.cpp`):**
   - jeśli przy starcie nie ma żadnych zapisanych danych Wi-Fi (ani w NVS, ani w `secrets.h`), SoftAP startuje natychmiast w `setup()`,
   - jeśli płytka ma zapisane Wi-Fi w NVS (`net_config_has_saved_wifi()`), ale utraci połączenie na **45 sekund** (`45000UL` ms — np. po zmianie routera lub hasła), `task_wifi` sam uruchamia SoftAP `Finboard-XXXX` i pokazuje ekran konfiguracji na LCD,
   - gdy docelowa sieć Wi-Fi znów stanie się osiągalna i płytka odzyska połączenie STA, `task_wifi` automatycznie wyłącza SoftAP (`wifi_prov_stop_ap()`) i zamyka nakładkę.

---

## 5. Parowanie 6-cyfrowym kodem PIN i mDNS (`api_server.cpp`)

### Przepływ parowania PIN

Parowanie wiąże fizyczną obecność przy wyświetlaczu z wydaniem tokenu API:

1. **Inicjacja (`POST /api/v1/pair/start`):**
   - gdy płytka jest niesparowana (`!net_config_is_paired()`), wywołanie jest otwarte; gdy jest już sparowana, wymaga bieżącego nagłówka `X-Api-Key`,
   - firmware losuje kod `000000..999999` (`esp_random() % 1000000UL`), ustawia ważność **120 s** (`s_pair_expires_ms`), zeruje licznik błędnych prób (`s_pair_attempts = 0`) i wyświetla kod `XXX XXX` na fizycznym ekranie LCD (`ui_overlay_show_pairing(s_pair_pin, 120)`),
   - odpowiedź: `200 OK { "ok": true, "expires_in": 120 }`.
2. **Potwierdzenie (`POST /api/v1/pair/confirm` z `{ "pin": "123456" }`):**
   - sesja nieaktywna lub minęło >120 s → `410 Gone` (`"pairing session expired"`),
   - osiągnięto limit **5 błędnych prób** (`s_pair_attempts >= 5`) → sesja jest unieważniana, nakładka znika z LCD, odpowiedź `429 Too Many Requests` (`"too many invalid PIN attempts"`),
   - niezgodny PIN → inkrementacja `s_pair_attempts`, odpowiedź `403 Forbidden` (`"invalid PIN"`),
   - zgodny PIN → `net_config_generate_token()` generuje 16 losowych bajtów z sprzętowego RNG (`esp_fill_random()`) zakodowanych jako **32-znakowy ciąg hex**, zapisuje go w `"finboard_net"` (`paired=true`, `token`), czyści nakładkę LCD i zwraca:
     ```json
     { "ok": true, "paired": true, "token": "a1b2c3d4e5f6..." }
     ```
3. **Autoryzacja kolejnych żądań (`authorized()`):**
   - aplikacja zapisuje otrzymany token osobno dla każdej płytki (`device.apiToken` w `finboardStore.tsx`, wybierany przez `resolveDeviceApiKey()` przed ewentualnym globalnym kluczem z ustawień zaawansowanych) i dołącza go jako nagłówek **`X-Api-Key`**,
   - firmware weryfikuje token w stałym czasie (`net_config_check_token()`),
   - w trybie SoftAP autoryzacja jest pomijana (umożliwia konfigurację Wi-Fi), a dla niesparowanej płytki działa opcjonalny fallback do kompilacyjnego `API_TOKEN` z `secrets.h`.
4. **Usunięcie parowania:** `POST /api/v1/pair/reset` (wymaga bieżącego `X-Api-Key`) czyści `paired`/`token` w `"finboard_net"`.

### Rozgłaszanie mDNS (`_finboard._tcp`)

Po uzyskaniu adresu IP przez Wi-Fi `start_mdns_services()` rejestruje host **`finboard.local`** (port `80`), usługę `_http._tcp` oraz dedykowaną usługę **`_finboard._tcp`** z czterema rekordami TXT:

| Klucz TXT | Wartość | Przykład |
|---|---|---|
| `id` | 4-znakowy sufiks MAC z eFuse (`net_config_mac4`) | `9350` |
| `ver` | `FIRMWARE_VER` | `6.6` |
| `paired` | Stan parowania PIN (`"1"` lub `"0"`) | `1` |
| `name` | Przyjazna nazwa urządzenia (`AppSettings.device_name` lub `"Finboard"`) | `Biurko` |

Dzięki rekordowi `id` aplikacja poprawnie deduplikuje i rozróżnia wiele płytek Finboard w tej samej sieci LAN, nawet przy identycznej domyślnej nazwie mDNS.

---

## 6. Prawdziwe aktualizacje OTA (`ota_manager.*`)

### Jak działa proces aktualizacji

1. **Sprawdzenie wersji (`ota_manager_check()` / `POST /api/v1/ota/check`):**
   - pobiera manifest JSON z adresu przekazanego w żądaniu, zapisanego w `"finboard_net"` (`ota_url`) albo domyślnego `OTA_DEFAULT_MANIFEST_URL` (obsługuje HTTP i HTTPS z przekierowaniami `HTTPC_STRICT_FOLLOW_REDIRECTS`),
   - porównuje `version` z `FIRMWARE_VER` funkcją `cmp_semver()` (`major.minor.patch`) i ustawia `available: true/false`.
2. **Strumieniowanie i zapis (`ota_worker_task()` na Core 0 / `POST /api/v1/ota/start`):**
   - w czasie aktywnego OTA `task_data` i `task_wifi` wstrzymują swoją pracę (`ota_manager_is_active()`), żeby nie konkurować o pamięć TLS ani magistralę Flash,
   - pobieranie odbywa się strumieniowo paczkami po **4096 B** (bufor w PSRAM) prosto do nieaktywnej partycji (`esp_ota_get_next_update_partition()` → `Update.begin(total_len, U_FLASH)`),
   - każdy zapis `Update.write()` jest chroniony `example_lvgl_lock(500)`, a postęp (`0..100%`) jest wyświetlany równocześnie na LCD (`ui_overlay_show_ota()`) i raportowany przez `GET /api/v1/ota/status`.
3. **Weryfikacja SHA-256:**
   - w trakcie pobierania każdy odebrany blok trafia równolegle do kontekstu `mbedtls_sha256_update()`,
   - po zakończeniu strumienia i obliczeniu skrótu `actual_sha`, jeśli manifest zawierał pole `sha256`, następuje porównanie (`strcasecmp`) **przed** wywołaniem `Update.end(true)`,
   - przy niezgodności sumy kontrolnej `fail_ota()` wywołuje `Update.abort()`, ustawia stan `error` i nie przełącza bootloadera na uszkodzony obraz.
4. **Automatyczny rollback ESP-IDF:**
   - `Update.end(true)` oznacza nowy slot jako aktywny do przetestowania, po czym po `1,8 s` następuje `ESP.restart()`,
   - w nowym uruchomieniu `setup()` inicjalizuje sprzęt i `lvgl_port_init()`, a dopiero potem wywołuje `ota_manager_init()`, które wykonuje **`esp_ota_mark_app_valid_cancel_rollback()`**,
   - jeśli nowy firmware zrestartuje się w pętli lub zawiesi przed tym wywołaniem, bootloader ESP32 automatycznie cofnie start do poprzedniej działającej partycji (`app0` ↔ `app1`).

### Format pliku `manifest.json`

```json
{
  "version": "6.7",
  "url": "https://cdn.twojadomena.pl/finboard/v6.7/finboard-v6.7.bin",
  "sha256": "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
  "notes": "Poprawki stabilności i nowe funkcje ekranu Portfel."
}
```

- `version` *(wymagane)* — numer wersji `X.Y` lub `X.Y.Z` (porównywany semantycznie z `FIRMWARE_VER`).
- `url` *(wymagane, max 191 znaków)* — bezpośredni adres HTTPS/HTTP do binarnego pliku aplikacji `.bin` (obsługuje przekierowania 301/302, np. GitHub Releases).
- `sha256` *(zalecane, 64 znaki hex)* — suma kontrolna SHA-256 pliku `.bin`.
- `notes` *(opcjonalne, max 159 znaków)* — krótki opis zmian pokazywany klientowi w aplikacji.

### Publikacja nowej wersji OTA krok po kroku

1. Zwiększ `FIRMWARE_VER` w `api_server.h` (np. `"6.7"`). Jeśli zmieniłeś układ `AppSettings`, podbij również `FIRMWARE_NVS_VER` w `config.h` i dopisz ścieżkę migracji w `app_config.cpp`.
2. Skompiluj firmware ze schematem `PartitionScheme=custom`:
   ```powershell
   $CLI = "$env:LOCALAPPDATA\Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
   $FQBN = "esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PartitionScheme=custom,PSRAM=opi,FlashMode=qio"
   $BUILD = "$env:TEMP\finboard-release"
   & $CLI compile --fqbn $FQBN --build-path $BUILD .
   ```
3. Wylicz sumę SHA-256 wygenerowanego pliku aplikacji (`07_LVGL_V8_Test.ino.bin` — **nie** `.merged.bin`!):
   ```powershell
   (Get-FileHash -Algorithm SHA256 "$BUILD\07_LVGL_V8_Test.ino.bin").Hash.ToLower()
   ```
4. Prześlij plik `.bin` (np. jako `finboard-v6.7.bin`) na **GitHub Releases** lub do bucketu **Cloudflare R2** (z publicznym dostępem HTTPS).
5. Utwórz / zaktualizuj plik `manifest.json` z nowym `version`, adresem `url` pliku `.bin`, wyliczonym `sha256` i krótkim `notes`, po czym opublikuj go pod stałym adresem (np. `https://ota.twojadomena.pl/finboard/manifest.json` albo jako plik w ostatnim wydaniu GitHub Releases / R2).
6. W obrazach produkcyjnych wpisz stały adres manifestu w `OTA_DEFAULT_MANIFEST_URL` w `config.h` (dla testów na pojedynczej płytce możesz też wysłać `POST /api/v1/ota/check` z `{"url": "https://...", "save": true}`, co zapisze URL w `"finboard_net"`).

---

## 7. Strefy czasowe i format 12h / 24h

- **Na ESP32-S3 (`app_config.*`, `07_LVGL_V8_Test.ino`):**
  - `AppSettings` przechowuje parę `tz_iana` (czytelna nazwa, np. `"Europe/Warsaw"`) oraz `tz_posix` (reguła czasu letniego/zimowego dla newlib, np. `"CET-1CEST,M3.5.0,M10.5.0/3"`) i flagę `time_fmt_12h`.
  - Podczas startu `setup()` wywołuje `configTzTime(boot_tz, "pool.ntp.org", "time.nist.gov")`.
  - Po aktualizacji przez `POST /api/v1/config` (`clock: { timezone, tz_posix, format_12h }`) wywoływane jest `app_config_apply_tz()` → **`setenv("TZ", tz, 1)` + `tzset()`**. Zmiana strefy oraz przełączenie 24h ↔ 12h (AM/PM) działają **natychmiast na żywo, bez restartu** (aktualizują Zegar nocny, Kalendarz, harmonogram trybu nocnego i zegar na nakładkach).
- **W aplikacji towarzyszącej (`src/store/timezones.ts`):**
  - `TIMEZONE_LIST` mapuje 14 głównych miast (Warszawa, Londyn, Berlin, Paryż, Praga, Kijów, Nowy Jork, Chicago, Los Angeles, Tokio, Dubaj, Singapur, Sydney, UTC) na dokładne reguły POSIX TZ i polskie etykiety.
  - `IANA_ALIASES` normalizuje popularne strefy pokrewne (np. `Europe/Kyiv`, `Europe/Vienna`, `Europe/Zurich`, `US/Eastern`).
  - `detectPhoneTimezone()` pobiera strefę telefonu z `Intl.DateTimeFormat().resolvedOptions().timeZone`, szuka dopasowania w `TIMEZONE_LIST` / `IANA_ALIASES`, a w razie braku dokładnego miasta dopasowuje po bieżącym offsecie UTC (z bezpiecznym fallbackiem do `Europe/Warsaw`). Przy zapisie aplikacja wysyła jednocześnie `clock.timezone` i `clock.tz_posix`.

---

## 8. Pełna tabela REST API v1 (`/api/v1/*`)

Serwer nasłuchuje na porcie **80** (`http://finboard.local` lub IP płytki). Wszystkie odpowiedzi mają nagłówki CORS (`Access-Control-Allow-Origin: *`, `Access-Control-Allow-Headers: Content-Type, X-Api-Key`, `Access-Control-Allow-Methods: GET, POST, OPTIONS`), a żądania `OPTIONS` zwracają `204 No Content`. Błędy zwracają JSON `{"error": "..."}`.

| Metoda | Ścieżka | Wymaga `X-Api-Key`? | Opis |
|---|---|:---:|---|
| `GET` | `/` | Nie | W trybie SoftAP serwuje mobilny portal HTML konfiguracji Wi-Fi; w trybie STA zwraca to samo co `/api/v1/info`. |
| `GET` | `/api/v1/info` | **Nie** *(publiczny)* | Discovery i metadane: `name`, `device_name`, `firmware`, `api`, `hostname`, `mac_id`, `ip`, `rssi`, `wifi_ssid`, `ap_mode`, `paired`, `ota_capable`, `timezone`, `format_12h`, `uptime_sec`, `heap_kb`, `psram_kb`, `generation`. |
| `GET` | `/api/v1/config` | **Tak** | Pełna aktualna konfiguracja (`AppSettings`) + obiekt `options` z dozwolonymi wartościami i limitami (`watchlist_max: 8`, `portfolio_max: 12`). |
| `POST` | `/api/v1/config` | **Tak** | Częściowa aktualizacja (zmienia tylko wysłane pola), zapis do NVS `"finboard"` i podbicie `generation`. Zwraca pełny config + `"restarting": true`, jeśli zmieniono `theme`, `light_mode` lub `custom_colors`. |
| `GET` | `/api/v1/status` | **Tak** | Stan na żywo: `current_screen`, `screen_index`, `auto_rotate`, `paused`, `pinned`, `standby`, `night_active`, `brightness_live`, `dwell_remaining_sec`, `chart_symbol`, `header_status`, `wifi_connected`, `rssi`, `loading`, `skipped_screens`, `generation`, tablica notowań `watchlist[]` z `status`/`error`/`age_sec`/`candles_ok`. |
| `POST` | `/api/v1/control` | **Tak** | Pilot bez zapisu do NVS: `brightness` (`0..255`) oraz `action`: `next`, `prev`, `goto` (`screen`), `pause`, `resume`, `pin` (`screen?`), `unpin`, `refresh`, `standby` (`on?`), `night_preview` (`on?`), `message` (`text`, `duration_sec`), `pomodoro` (`label`, `total_sec`, `remaining_sec`, `running`), `alert` (`symbol`, `label`, `change_pct`, `price`, `duration_sec`), `clear_overlay`. |
| `POST` | `/api/v1/restart` | **Tak** | Zleca restart ESP32 (`ESP.restart()` po 600 ms). |
| `GET` | `/api/v1/wifi/scan` | **Tak** *(otwarty w SoftAP)* | Skanuje sieci Wi-Fi 2,4 GHz i zwraca `{"networks": [{"ssid", "rssi", "open"}]}` (max 15, deduplikacja, sortowanie wg RSSI). |
| `POST` | `/api/v1/wifi/connect` | **Tak** *(otwarty w SoftAP)* | Przyjmuje `{"ssid", "password"}`, zapisuje w NVS `"finboard_net"` i restartuje urządzenie. |
| `POST` | `/api/v1/pair/start` | **Nie** *(gdy niesparowane)* / **Tak** *(gdy sparowane)* | Generuje 6-cyfrowy kod PIN (TTL 120 s, max 5 prób) i wyświetla go na ekranie LCD. Zwraca `{"ok": true, "expires_in": 120}`. |
| `POST` | `/api/v1/pair/confirm` | **Nie** *(chronione kodem PIN)* | Przyjmuje `{"pin": "123456"}`. Przy poprawnym kodzie zapisuje nowy 32-znakowy token w `"finboard_net"` i zwraca `{"ok": true, "paired": true, "token": "..."}`. Błędy: `403` (zły PIN), `410` (wygasł), `429` (limit 5 prób). |
| `POST` | `/api/v1/pair/reset` | **Tak** | Usuwa parowanie i token z `"finboard_net"`. Zwraca `{"ok": true, "paired": false}`. |
| `GET` | `/api/v1/ota/status` | **Tak** | Zwraca stan OTA: `state` (`idle`/`checking`/`downloading`/`verifying`/`flashing`/`done`/`error`), `progress`, `ota_capable`, `available`, `current_version`, `latest_version`, `notes`, `error`. |
| `POST` | `/api/v1/ota/check` | **Tak** | Sprawdza manifest OTA. Opcjonalne body: `{"url": "https://...", "save": true}` (nadpisuje / zapisuje URL manifestu w `"finboard_net"`). Zwraca `OtaStatus`. |
| `POST` | `/api/v1/ota/start` | **Tak** | Uruchamia pobieranie i instalację OTA w tle. Opcjonalne body: `{"url": "...", "sha256": "..."}` (bez body używa wartości z ostatniego `ota/check`). |
| `POST` | `/api/v1/factory_reset` | **Tak** | Wywołuje `net_config_factory_reset(true)` (czyści Wi-Fi, parowanie PIN i URL OTA w `"finboard_net"`) i restartuje płytkę. |

> **Uwaga o jasności:** firmware operuje skalą sprzętową PWM `51..255` (`BRIGHTNESS_MIN_PWM = 51`), natomiast aplikacja w UI używa skali `0..100%` i przelicza wartości w obie strony w `src/services/finboardApi.ts` (`brightnessToFirmware` / `brightnessFromFirmware`).

---

## 9. Budowanie aplikacji mobilnej (Capacitor — Android & iOS)

Aplikacja towarzysząca (`Arduino/examples/app/tiny-hardware-preview`) jest zbudowana w React + Vite + TanStack i przystosowana do zapakowania w natywną powłokę **Capacitor** z natywnym odkrywaniem mDNS (`_finboard._tcp` w `src/services/nativeDiscovery.ts`).

### 9.1. Instalacja zależności Capacitor i pluginu mDNS

W katalogu aplikacji (`tiny-hardware-preview`):

```powershell
# Rdzeń Capacitora oraz platformy natywne
npm install @capacitor/core @capacitor/android @capacitor/ios
npm install -D @capacitor/cli

# Plugin Zeroconf / Bonjour do wykrywania _finboard._tcp w sieci LAN
npm install @capgo/capacitor-zeroconf
```

Plik `capacitor.config.ts` (`appId: "pl.finboard.app"`, `webDir: "capacitor-dist"`), konfiguracja `vite.capacitor.config.ts` oraz wejście `index.capacitor.html` / `src/capacitor-main.tsx` są już gotowe w repozytorium. Wystarczy dodać platformy natywne:

```powershell
npx cap add android
npx cap add ios
```

### 9.2. Konfiguracja sieci lokalnej (wymagana do HTTP LAN i mDNS)

Komunikacja z płytką ESP32 w domowej sieci Wi-Fi odbywa się po lokalnym HTTP (port 80) oraz multicast DNS, co wymaga jawnych zgód w obu systemach mobilnych:

- **Android (`android/app/src/main/AndroidManifest.xml`):**
  - dodaj `android:usesCleartextTraffic="true"` na elemencie `<application>` (lub ograniczony `networkSecurityConfig` zezwalający na cleartext dla sieci prywatnych / `.local`),
  - dodaj uprawnienia:
    ```xml
    <uses-permission android:name="android.permission.INTERNET" />
    <uses-permission android:name="android.permission.ACCESS_NETWORK_STATE" />
    <uses-permission android:name="android.permission.CHANGE_WIFI_MULTICAST_STATE" />
    ```
- **iOS (`ios/App/App/Info.plist`):**
  - opis zgody na sieć lokalną (wyświetlany użytkownikowi przy pierwszym skanowaniu):
    ```xml
    <key>NSLocalNetworkUsageDescription</key>
    <string>Aplikacja Finboard wyszukuje Twoje urządzenie Finboard w domowej sieci Wi-Fi, aby sterować ekranem i ustawieniami.</string>
    <key>NSBonjourServices</key>
    <array>
      <string>_finboard._tcp</string>
      <string>_http._tcp</string>
    </array>
    <key>NSAppTransportSecurity</key>
    <dict>
      <key>NSAllowsLocalNetworking</key>
      <true/>
    </dict>
    ```

### 9.3. Kompilacja SPA, synchronizacja i otwarcie w IDE

```powershell
# 1. Zbuduj statyczny pakiet mobilny SPA do capacitor-dist/
npm run build:mobile

# 2. Skopiuj zasoby web i zsynchronizuj pluginy natywne
npm run cap:sync

# 3. Otwórz projekt w natywnym środowisku
npm run cap:android    # Android Studio (kompilacja APK / AAB)
npm run cap:ios        # Xcode na macOS (podpisanie i dystrybucja TestFlight / App Store)
```

> **Uwaga:** domyślny `npm run build` dalej buduje wersję webową TanStack Start (`vite build`), a `npm run build:mobile` używa dedykowanego `vite.capacitor.config.ts` (hash-routing SPA w `capacitor-dist/`), dzięki czemu oba tryby nie wchodzą sobie w drogę.

---

## 10. Checklist przed sprzedażą seryjną

Przed wysłaniem pierwszych egzemplarzy do klientów zweryfikuj poniższe punkty:

- [ ] **Własny serwer-proxy notowań rynkowych** — zastąpić bezpośrednie wywołania Finnhub z kluczem API wkompilowanym w `secrets.h` własnym backendem proxy (np. Cloudflare Workers / mały VPS z Redisem). Zyski: brak wycieku klucza API z pamięci Flash urządzenia, brak limitu 60 req/min dzielonego między klientów, wspólny cache dla całej floty oraz możliwość podmiany dostawcy danych bez aktualizacji firmware.
- [ ] **Docelowy serwer OTA i przypięcie certyfikatu** — ustawić stały adres HTTPS (np. Cloudflare R2 + własna domena `https://ota.twojadomena.pl/finboard/manifest.json`) w `OTA_DEFAULT_MANIFEST_URL` (`config.h`). W wersji produkcyjnej rozważyć zastąpienie `sec_client.setInsecure()` w `ota_manager.cpp` przypiętym certyfikatem root CA (np. ISRG Root X1 / DigiCert).
- [ ] **Czysty obraz fabryczny (bez domowego Wi-Fi)** — w produkcyjnym `secrets.h` zostawić puste `WIFI_SSID ""`, `WIFI_PASSWORD ""` oraz wyłączony `API_TOKEN`, aby każda nowa sztuka startowała od razu w trybie konfiguracji `Finboard-XXXX` (`192.168.4.1`).
- [x] **Fizyczny reset fabryczny na płytce (GOTOWE w v6.6)** — po starcie ST7701 `setup()` przełącza `GPIO 0` (`BOOT`, współdzielony wyłącznie z jednorazowym CS 3-wire SPI przy starcie) w tryb `INPUT_PULLUP`. Przytrzymanie przycisku `BOOT` przez **8 s** (od 1,5 s wyświetlany jest ekran odliczania z możliwością anulowania po puszczeniu) wywołuje `net_config_factory_reset(true)` (czyści Wi-Fi, PIN i URL OTA w `"finboard_net"`) i restartuje urządzenie.
- [ ] **Obudowa 3D / produkcyjna (`enclosure/`)** — wykonać pełny wydruk testowy projektu `enclosure/obudowa_stojak.scad` (zgodnie z `enclosure/INSTRUKCJA.md`), zweryfikować pasowanie szkła (`CL`, `ACT_USB_END`), wtyczki USB-C (`USB_OFFSET`), śrub M2×4 oraz odprowadzanie ciepła przy wielogodzinnej pracy z jasnością 100%.
- [ ] **Ujednolicenie aplikacji mobilnej dla klienta końcowego** — przejrzeć `docs/CONSUMER_PRODUCT_TODO.md` (domyślny start w trybie LAN bez Demo po pierwszym sparowaniu, weryfikacja działania mDNS w Android/iOS na fizycznych telefonach).
- [ ] **Testy końcowe egzemplarza (QA przed wysyłką)** — wgranie obrazu z `PartitionScheme=custom`, test pierwszego uruchomienia SoftAP, test parowania PIN, test jednego pełnego cyklu OTA z powrotem, kontrola stabilności `[PERF]` (wolny heap > 50 KB, brak artefaktów na pasie dolnym).
