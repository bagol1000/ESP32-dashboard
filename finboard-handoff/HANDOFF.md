# Finboard: przeniesienie aplikacji na nowy interfejs

Zadanie: obecna aplikacja Finboard ma dostać interfejs z tego katalogu, **bez utraty działających funkcji i bez zmian w API płytki**. Potem w tym samym stylu powstaną kolejne opcje.

## Co jest w katalogu
| Plik | Do czego |
|---|---|
| `STYL.md` | zasady obowiązujące zawsze |
| `ekrany/*.jpg` | wzorzec wyglądu, 46 stanów (skala 2x) |
| `prototyp/` | klikalna całość ze wszystkimi arkuszami |
| `tokens.css` | kolory Dark i Light, odcienie ekranów |
| `glass.css` | komponenty 1:1 z prototypu |
| `animacje.css` | ruch: podgląd, zakładki, listy, arkusze |
| `ikony.json` | ścieżki SVG |

Prototyp wymaga serwera: `npx serve prototyp` (albo `python -m http.server` w tym katalogu), potem otwórz `Aplikacja.dc.html`.

## Czym jest prototyp, a czym nie
- To **wzorzec wyglądu i zachowania, nie kod do wklejenia**. Format `.dc.html` i `support.js` należą do narzędzia projektowego. Nie przenoś ich do aplikacji i nie buduj na nich.
- Układ i style bierz z części `<x-dc>` w `Aplikacja.dc.html`, zachowanie z klasy `Component` pod nią. Zapis `{{x}}` to dane, `<sc-for>` to pętla, `<sc-if>` to warunek.
- Napisz to jako zwykłe komponenty w stosie, którego aplikacja już używa. Nie zmieniaj frameworka.

### W prototypie udawane, w aplikacji musi być prawdziwe
Notowania, połączenie i jego błędy, skanowanie mDNS, OTA i jej postęp, restart, telemetria i źródła danych, sprawdzanie symboli, wyniki spółek, kursy w portfelu, nagłówki, wydarzenia makro, plik `.bin`.
Jeśli płytka nie ma do czegoś endpointu, **nie symuluj tego**. Pokaż element jako niedostępny i dopisz do listy braków.

## Kolejność pracy
Osobna gałąź, małe commity, po każdym etapie aplikacja działa.

1. **Audyt, bez zmian w kodzie.** Spisz: stos, ekrany, wywołania API, stan. Zrób tabelę: funkcja z projektu → jest / jest inaczej / brak w UI / brak w API. Osobno wypisz funkcje obecnej aplikacji, których **nie ma** w projekcie. Zatrzymaj się i pokaż wynik.
2. **Oddzielenie danych od widoku.** Jeśli API jest wołane z komponentów, wydziel klienta i stan.
3. **Fundament.** Fonty, tokeny, światło tła, dolna nawigacja, karta, segment, przełącznik, suwak, stepper, arkusz, toast.
4. **Podgląd płytki.** Jeden komponent LCD 820 × 320 skalowany w dół, zasilany tym samym stanem co płytka (wzór: `Lcd.dc.html` i `Plakat.dc.html`).
5. **Ekrany:** Pulpit → Rynki → Ekrany → Studio → Sprzęt. Po każdym zrzut 390 px w Dark i Light porównany z `ekrany/`.
6. **Sprzątanie.** Usuń stary interfejs dopiero, gdy wszystko z tabeli z punktu 1 ma swoje miejsce.

## Decyzje i pułapki
- **Tryb LCD `Auto`** restartuje płytkę przy każdej zmianie pory, bo zmiana trybu wymaga restartu. Aplikacja o tym uprzedza. Docelowo firmware powinien zmieniać tryb bez restartu.
- **Sceny**: jasność i ekrany od razu, motyw przez `Zastosuj`. Scena zmieniająca motyw ma znacznik „restart".
- **Wykres świecowy**: czas ekranu = sekundy na ticker × liczba tickerów, także przy wspólnym czasie.
- **Suwak jasności**: podgląd bez opóźnienia, do płytki najwyżej ok. 10 żądań/s i zawsze wartość końcowa po puszczeniu.
- **Hasło WiFi, klucze i token** idą po lokalnym HTTP bez szyfrowania. Nie loguj ich i nie dodawaj do eksportu JSON.
- **PWA po HTTPS nie jest pewnym pilotem** dla urządzenia po HTTP: przeglądarki blokują takie żądania, szczególnie na iOS, a tam nie ma też API wibracji. Pod App Store i Google Play potrzebna jest natywna powłoka (np. Capacitor) z natywnym HTTP i haptyką. Trzymaj klienta API za jednym interfejsem.
- `data-app-theme` i `data-screen` ustaw na tym samym elemencie, inaczej tło policzy się ze starego koloru.
- `oklch(from ...)`, `color-mix` i `@property` wymagają nowych przeglądarek. Sprawdź minimalne wersje systemów i daj zwykły kolor jako zapas.
- Płynność Pulpitu sprawdź na słabszym Androidzie. Gdy przycina, najpierw usuń odbicie pod paskiem rotacji (`.refl`), potem poświatę `.halo`.

## Dwa style płytki
- `ui_style`: `standard` albo `poster`. Zmiana działa **od razu, bez restartu**. Motyw i tryb ekranu nadal czekają na `Zastosuj`.
- Tylko w Standard działają: tryb Ciemny/Jasny/Auto, przejście Slide i wygląd wskaźnika Fear & Greed. W Plakatowym są wyszarzone, mają `inert` i krótkie wyjaśnienie. **Zapisane wartości zostają.**
- Tylko w Plakatowym działa „Drżenie wartości VIX".
- Typ wykresu na kafelkach nazywa się w Standard „Linia / Mini-świece", a w Plakatowym „Sylwetka / Świece".
- Podgląd rysuje jeden komponent (`Lcd.dc.html`), który w stylu plakatowym używa `Plakat.dc.html`. Oba style dostają te same dane.
- Układ plakatów pochodzi z projektów użytkownika. Kolory pól są liczone z motywu (funkcja `field`), więc **porównaj je z firmware'em i weź odcienie z niego**.
- Ekrany Earnings, Portfel, News, zegar nocny i alert makro nie miały gotowego plakatu. To propozycje. Jeśli firmware rysuje je inaczej, dopasuj podgląd do firmware'u.

## Wygląd stylu Standard
- `Lcd.dc.html` i `ekrany/LCD-Standard.jpg` pokazują **koncepcję** pełnego zestawu ekranów, a nie odwzorowanie płytki.
- Podgląd ma być zgodny z płytką. Jeśli użytkownik nie zleci przeniesienia tej koncepcji do firmware'u, rysuj w podglądzie to, co firmware faktycznie wyświetla.

## Ruch
Kod jest w `animacje.css`, a wybór animacji w metodach `move` i `track` w `Aplikacja.dc.html`.

| Kiedy | Co się dzieje |
|---|---|
| zmiana stylu | stara płytka zjeżdża w dół, nowa opada z góry z zoomem i poświatą |
| zmiana motywu lub trybu | nowe kolory rozlewają się kołem |
| zmiana ekranu, Standard | Slide w kierunku strzałki |
| zmiana ekranu, Plakatowy albo przejście „Brak" | twarde cięcie, bez animacji |
| Standby i restart | obraz zwija się do linii i z niej rozwija |
| zegar nocny | ekran gaśnie, zegar powoli się wyłania |
| alert | płytka drga, za nią rozchodzi się poświata |
| komunikat, Pomodoro | wjeżdża od dołu, po zakończeniu zjeżdża |
| zakładki | karty wchodzą kolejno, z kierunku zakładki |
| usunięcie z listy | wiersz odjeżdża i zamyka po sobie miejsce |

- **Podgląd nie udaje.** Przejścia między ekranami są takie jak na płytce. Animacje całej płytki i światła to dodatek aplikacji.
- Animuj tylko `transform`, `translate`, `scale`, `rotate`, `opacity` i `clip-path`. Wyjątkiem jest zamykanie usuwanego wiersza.
- Poprzedni stan podglądu to zamrożona kopia na czas animacji, najwyżej 1,4 s. Potem usuń ją z drzewa.
- Przy `prefers-reduced-motion` nie twórz kopii, zmień stan od razu.

## Podgląd na żywo i synchronizacja poniżej 0,5 s
- Sam polling co 1-2 s tego nie zapewni. Płytka powinna zwracać: id ekranu, id nakładki, `elapsed_ms`, `duration_ms`, indeks tickera, czas NTP i numer zmiany stanu.
- Aplikacja między odpowiedziami liczy pasek i odliczanie sama, a przy każdej odpowiedzi koryguje przesunięcie. Zmiana ekranu ma przyjść jako zdarzenie (SSE lub WebSocket). Jeśli firmware tego nie ma, odpytuj raz tuż po wyliczonym końcu ekranu.
- Dopisz do listy braków każde pole, którego API nie zwraca. Nie zgaduj go po stronie aplikacji.

## Smart Skip
- Reguły liczy **płytka**. Aplikacja pokazuje listę pomijanych ekranów z API i nie liczy jej drugi raz.
- Reguły: Movers poza sesją US, Heatmapa poza sesją US, Kalendarz bez nadchodzących wydarzeń, ekran bez świeżych danych. Sesja to 9:30-16:00 w strefie `America/New_York`. Prototyp nie zna świąt ani skróconych sesji, sprawdź, czy zna je firmware.
- Długość cyklu nie obejmuje pomijanych ekranów. Ręczne `<` i `>` pokazują każdy ekran.
- Do potwierdzenia w firmware: co się dzieje, gdy reguły wykluczą wszystkie aktywne ekrany. Prototyp ignoruje wtedy reguły i o tym informuje.
- Dawny przełącznik „Pomiń w ciche dni" z arkusza Kalendarz zniknął. To ta sama rzecz co reguła 3.

## Noc i alerty
- „Podgląd trybu nocnego" przełącza płytkę i podgląd na zegar nocny niezależnie od wybranego zachowania. Kończy go ten sam przycisk albo strzałka na Pulpicie.
- Alert makro na ekranie Kalendarz jest niewidoczny, gdy Kalendarz jest poza rotacją. Aplikacja ostrzega i daje przycisk „Włącz Kalendarz". Drugie ostrzeżenie: alert obejmuje średnie wydarzenia, a Kalendarz pokazuje tylko High.
- Limity: 8 alertów cenowych, 8 pozycji w portfelu, 8 własnych tickerów w Earnings.
- Do ustalenia: czy alerty mają wybudzać ekran w nocy.

## Portfel i News
- Suma jest w dolarach, więc pozycje z GPW wymagają kursu USD/PLN. Sprawdź, czy przelicza je firmware.
- Pozycje idą po lokalnym HTTP bez szyfrowania. Eksport JSON je zawiera, więc uprzedź o tym w aplikacji.
- Kategoria News jest jedna naraz, tak jak w zapytaniu do Finnhub. Nagłówki w prototypie to tekst zastępczy.

## Mapa zrzutów
D = ciemny, L = jasny, S = arkusz, X = stan, P = styl Plakatowy i nowe funkcje. `LCD-*.jpg` pokazują, co ma narysować podgląd.

| Miejsce | Zrzuty |
|---|---|
| Pulpit | D1, L1 (Pomodoro), X1 (komunikat), X2 (Standby), X6 (alert makro), P1, P6 (Plakatowy), S1, S2, S3 |
| Rynki: Watchlist | D2, L2 (błędy), S4, X3 |
| Rynki: Global Pulse | D3, L3, S5 |
| Rynki: Heatmapa | D4, L4 |
| Ekrany | D5, L5 (wspólny czas), P3 (Smart Skip pomija), S6, S7, S10 (Earnings), S11, S12 (Portfel), S13 (News), S14 (Kalendarz), S15 (Macro na plakacie) |
| Studio: Motyw | D6 (czeka na restart), L6 (Auto), P2 (Plakatowy) |
| Studio: Noc & Plan | D7 (zegar), L7, P5 (zegar plakatowy) |
| Studio: Alerty | D8, L8, P4 (test alertu makro), P7 (ostrzeżenie), S8 |
| Sprzęt | D9 (zaawansowane), L9 (OTA), S9, X4 (brak połączenia), X5 (reset) |

Bez zrzutu, tylko w prototypie: arkusze Movers, WiFi, Klucze API, Strefa czasowa, Eksport/Import, Zmiana nazwy, wybór urządzenia.
