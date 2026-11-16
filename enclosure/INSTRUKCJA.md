# Obudowa + stojak na biurko – instrukcja

Plik projektu: `enclosure/obudowa_stojak.scad` (OpenSCAD, parametryczny).
Wymiary wzięte z rysunku `plytka_wymiary.png` (folder szkicu).

**Status (2026-11-16):** projekt nie był jeszcze renderowany ani drukowany – najpierw zrób wydruk testowy.

## Z czego się składa

1. **Obudowa przednia (`shell`)**
   - Okno na obraz z fazką; rama zakrywa krawędzie szkła.
   - Płytka wsuwa się od tyłu i opiera na półkach wzdłuż dłuższych boków.
   - Wycięcie na USB-C (wyśrodkowane) oraz wycięcia na przyciski RST/BOOT i przełącznik.
2. **Tylna pokrywa (`cover`)**
   - Przykręcana 4 śrubami **M2×4** do mosiężnych tulejek z tyłu płytki.
   - Szczeliny wentylacyjne i przedłużenie wycięcia na wtyk USB.
3. **Podstawka (`cradle`)**
   - Urządzenie stoi poziomo, pochylone 15° do tyłu.
   - Przednia warga nie zasłania obrazu; USB po boku zostaje wolne.
   - Od spodu gniazda na gumowe nóżki 8 mm (opcjonalne).

Złożone urządzenie: ok. **37,8 × 83,3 × 13 mm**.

## Jak wygenerować pliki STL

1. Zainstaluj **OpenSCAD** (openscad.org) i otwórz `obudowa_stojak.scad`.
2. Na górze pliku zmień `PART = "all";` na `"shell"`.
3. Wciśnij **F6** (Render), potem **File → Export → Export as STL**.
4. Powtórz dla `"cover"` i `"cradle"`.

## Ustawienia druku

| | |
|---|---|
| Materiał | PETG albo PLA Matte, czarny |
| Warstwa | 0,16–0,2 mm |
| Ścianki | 3 obrysy, wypełnienie 20–30% |
| Podpory | niepotrzebne |
| Orientacja | obudowa frontem do stołu, pokrywa zewnętrzną stroną do stołu, podstawka spodem do stołu (pliki są już tak ustawione) |

Potrzebne: 4 śruby M2×4, opcjonalnie 4 gumowe nóżki 8 mm.

## Wydruk testowy i poprawki

Najpierw wydrukuj samą **obudowę przednią** i przymierz płytkę. Poprawki robisz zmieniając jedną liczbę na górze pliku:

| Problem | Parametr |
|---|---|
| Za ciasno | `CL = 0.25` → `0.35` |
| Okno przesunięte względem obrazu | `ACT_USB_END` (domyślnie 6,35) |
| Wycięcie USB przesunięte | `USB_OFFSET` (dodatnie = w stronę krawędzi bez przycisków, ujemne = w stronę przycisków) |
| Inny kąt pochylenia | `TILT = 15` |

## Założenia do sprawdzenia na płytce

1. **Tulejki z tyłu** – założone gwinty **M2**, wysokość ok. 3 mm. Jeśli pasuje tylko M2,5: `SCREW_D = 2.9`, `HEAD_D = 5.0`.
2. **Szkło wyśrodkowane względem płytki** (ok. 1,1 mm marginesu z każdej strony).
3. **Szeroki pasek nad obrazem jest od strony USB** (taśma wyświetlacza zawija się przy krawędzi z USB-C, więc tam okno ma większy margines).
4. **USB-C** – na środku krawędzi (potwierdzone przez użytkownika, `USB_OFFSET = 0`).

W podstawce ustaw urządzenie **przyciskami do góry**, żeby były dostępne. Jeśli obraz będzie wtedy do góry nogami, zmień `DISPLAY_ROTATION` w `display_config.h` na drugą wartość (90 ↔ 270) i wgraj firmware ponownie.
