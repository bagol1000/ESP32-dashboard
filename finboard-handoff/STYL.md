# Styl „Poświata": stałe zasady

Czytaj przed każdą zmianą w interfejsie. Nowe opcje mają wyglądać tak, jakby były w aplikacji od początku.

## Zasada główna
Aplikacja jest oświetlona przez ekran Finboarda. Jeden kolor (`--tint`) wynika z tego, co świeci na LCD, i barwi całość.

## Kolor
- **Jeden kolor dominujący na ekran: `--tint`.** Używa go światło tła, suwak, włączony przełącznik, kropka LIVE, pasek postępu i kafelek ikony.
- Nie nadawaj własnych kolorów ikonom, kartom, scenom ani zakładkom.
- Wybór zaznacza pełna pigułka `--on` / `--onf`, nie `--tint`.
- Drugi kolor jest dozwolony tylko wtedy, gdy coś znaczy:
  - `--up` / `--down`: wzrost i spadek, tylko tekst liczby. Zawsze ze znakiem + lub −. Mini-wykresy na listach są neutralne.
  - `--am`: motyw czeka na restart, alert ±%, dane spóźnione.
  - `--rd`: błąd i akcja niszcząca.
- Nowy ekran LCD dostaje własny odcień: `oklch(~0.8 ~0.118 H)`, H odległe od istniejących.
- Podgląd LCD pokazuje prawdziwe kolory motywu płytki. Nie dopasowuj ich do aplikacji.

## Szkło
- `backdrop-filter` mają tylko warstwy pływające: dolna nawigacja, przypięty podgląd, pasek rotacji, arkusz, toast, pasek restartu, uchwyt suwaka i wąski pas pod górną krawędzią.
- Zwykła karta (`.g`) jest półprzezroczysta **bez** rozmycia. Rozmycie na przewijanej liście kosztuje płynność i nic nie daje na gładkim tle.
- Listy z liczbami i formularze stoją na karcie albo arkuszu, nigdy na osobnym szkle.
- Zachowaj wariant `prefers-reduced-transparency`.

## Typografia
- Interfejs: **Albert Sans** 300, 400, 500, 600.
- Ceny z animacją cyfr oraz LCD: **Inter Tight**, `tabular-nums`. Albert Sans nie ma cyfr o równej szerokości i ceny się rozjeżdżają.
- Tytuł zakładki 30 px/600, nagłówek karty 18/600, wiersz 16/500, opis 14/400, najmniejszy tekst 12.
- Duże liczby (jasność, metryki) lekkie: 34-40 px/400, letter-spacing -0.04em.

## Wymiary
- Projekt 390 px, marginesy 16, odstęp kart 12, padding karty 16.
- Promienie: karta 28, arkusz 36, segment 22, pole 18, przyciski jak pigułki.
- Pole dotyku min. 44 × 44 px.
- Kontrast tekstu min. 4,5:1, też na szkle. Na arkuszu tekst drugorzędny to `--ms`, nie `--mu`.

## Którego elementu użyć
| Potrzeba | Element (klasa w prototypie) |
|---|---|
| 2-6 wykluczających się opcji | segment `.seg` |
| kilka opcji naraz | chipy `.chip` |
| włącz/wyłącz | wiersz z przełącznikiem `.row` + `.sw` |
| wartość ciągła | suwak `.sld` ze szklaną soczewką |
| mała liczba całkowita | stepper `.stp` |
| ustawienia konkretnego ekranu lub formularz | arkusz `.sheet`, nie nowa podstrona |
| opcja zależna od innej | rozwija się pod nią (`.exp`) |
| akcja niszcząca | arkusz z potwierdzeniem |
| wybór wyglądu płytki | dwie karty z miniaturą prawdziwego LCD |
| opcja nieaktywna w tym trybie | zostaje na miejscu: krycie 38%, `inert`, kłódka i jedno zdanie dlaczego |
| ustawienia ekranu płytki | arkusz zaczyna się od podglądu tego ekranu |
| ustawienia, które się wykluczają | bursztynowa ramka z przyciskiem, który to naprawia |

Nie dodawaj szóstej zakładki. Nowa opcja trafia do jednej z pięciu:
- **Pulpit**: to, co zmieniasz teraz
- **Rynki**: jakie dane i jak ułożone
- **Ekrany**: co się obraca i jak długo
- **Studio**: wygląd, noc, alerty
- **Sprzęt**: połączenie i system; rzeczy techniczne do „Zaawansowane"

## Zachowanie
- Zmiana działa od razu i kończy się dyskretnym „✓ Zsynchronizowano" **po potwierdzeniu z płytki**.
- Zmiana wymagająca restartu nie wysyła się sama: podgląd pokazuje ją od razu, a pasek „Niezapisany motyw" daje `Cofnij` i `Zastosuj`.
- Podpis podglądu mówi prawdę: „Na żywo" tylko wtedy, gdy płytka to teraz pokazuje; inaczej „Podgląd", „Offline" albo „Restart".
- Ruch: sprężysty, 0,3-0,55 s (krzywe w `glass.css`). Zachowaj `prefers-reduced-motion`.

## Teksty
Po polsku, krótko, na „ty". Przycisk mówi, co się stanie („Wyślij na płytkę"). Błąd mówi, co zrobić. Bez emoji.

## Gotowe, gdy
- [ ] działa w Dark i Light
- [ ] ma stany: ładowanie, błąd, pusty, offline
- [ ] na ekranie jest tylko jeden kolor bez znaczenia
- [ ] 390 px i 360 px bez uciętych tekstów
- [ ] obok zrzutu z `ekrany/` wygląda jak ta sama aplikacja
