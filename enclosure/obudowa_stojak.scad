// =============================================================================
// Obudowa + stojak na biurko dla Waveshare ESP32-S3-LCD-3.16
// Wymiary wg rysunku "Outline Dimensions" (plytka_wymiary.png), jednostki: mm
//
// Części (wybierz PART i wyeksportuj każdą osobno do STL: F6 -> File > Export > STL):
//   "shell"  - przednia ramka/obudowa (drukuj frontem do stołu, tak jak jest w pliku)
//   "cover"  - tylna pokrywa przykręcana 4 śrubami M2 do mosiężnych tulejek płytki
//   "cradle" - podstawka na biurko, płytka stoi poziomo pochylona o TILT stopni
//   "all"    - wszystkie części obok siebie (podgląd)
//
// Układ współrzędnych: patrzymy od TYŁU płytki (jak prawy widok na rysunku):
//   y = 0  -> krawędź z USB-C,  x = max -> krawędź z przyciskami RST/BOOT/SWITCH,
//   z = 0  -> przednia powierzchnia obudowy (strona ekranu).
// =============================================================================

PART = "all";          // "shell" | "cover" | "cradle" | "all"
$fn  = 48;

// ---------------- płytka (rysunek Waveshare) ----------------
PCB_W   = 33.35;   PCB_L   = 78.85;     // płytka PCB
GLASS_W = 31.20;   GLASS_L = 76.60;     // szkło wyświetlacza (zakładamy wyśrodkowane na PCB)
ACT_W   = 26.40;   ACT_L   = 67.65;     // widoczny obszar (świecące piksele)
ACT_SIDE    = 2.40;                     // brzeg szkła -> obraz, dłuższe boki
ACT_USB_END = GLASS_L - ACT_L - 2.60;   // brzeg szkła -> obraz od strony USB/taśmy (6.35)
HOLE_DX = 27.35;   HOLE_DY = 72.75;   HOLE_EDGE = 3.00;   // otwory/tulejki montażowe

// warstwy od frontu szkła w głąb (9.30 razem): moduł LCD | PCB | tulejki z tyłu
D_LCD = 3.90;   D_PCB = 2.40;   D_NUT = 3.00;

// USB-C (krawędź y = 0) - gniazdo jest na środku krawędzi płytki (sprawdzone na płytce).
// Gdyby wycięcie trzeba było przesunąć: dodatnia wartość = w stronę krawędzi bez przycisków.
USB_OFFSET = 0.0;
USB_W = 13.0;      // otwór na wtyk z obudową kabla
USB_H = 7.5;

// przyciski na krawędzi x = max: [odległość środka od krawędzi USB, długość wycięcia]
BUTTONS = [ [36.5, 5.0],    // RST
            [25.7, 5.0],    // BOOT
            [11.8, 8.0] ];  // SWITCH (zasilanie z baterii)

// ---------------- obudowa ----------------
CL      = 0.25;    // luz wokół płytki (na stronę) - zwiększ do 0.35 jeśli za ciasno
WALL    = 2.0;     // ścianki boczne
FRONT   = 1.6;     // grubość frontu
FIT     = 0.10;    // luz w głębokości
COVER_T = 2.0;     // grubość pokrywy
R       = 3.0;     // promień zaokrąglenia narożników
WIN_MARGIN = 0.4;  // okno większe od obrazu o tyle na stronę
CHAMFER    = 1.0;  // fazka okna od frontu

SCREW_D = 2.4;     // otwór na śrubę M2 (M2.5 -> 2.9)
HEAD_D  = 4.2;     // gniazdo łba (M2.5 -> 5.0)
HEAD_H  = 0.8;     // zostaje 1.2 mm pod łbem -> śruby M2 x 4 (wkręcają się ~2.8 mm w tulejkę 3 mm)

// ---------------- stojak ----------------
TILT    = 15;      // pochylenie do tyłu [stopnie]
C_LEN   = 64;      // długość podstawki (krótsza od urządzenia - USB z boku zostaje wolne)
C_DEP   = 48;      // głębokość podstawki
FLOOR   = 5.0;     // wysokość dna gniazda nad stołem
LIP_H   = 7.5;     // wysokość przedniej wargi (nie zasłania obrazu)
Y_FRONT = 10;      // odległość gniazda od przodu podstawki
BACK_H  = 24;      // wysokość oparcia z tyłu
SLOT_CL = 0.5;     // luz w gnieździe

// ---------------- wartości wyliczane ----------------
IN_W  = PCB_W + 2*CL;     IN_L  = PCB_L + 2*CL;
OUT_W = IN_W + 2*WALL;    OUT_L = IN_L + 2*WALL;
H     = FRONT + D_LCD + D_PCB + D_NUT + FIT;     // wysokość obudowy (do pokrywy)
T_DEV = H + COVER_T;                             // grubość złożonego urządzenia

PX = WALL + CL;            PY = WALL + CL;                  // narożnik PCB
GX = PX + (PCB_W - GLASS_W)/2;   GY = PY + (PCB_L - GLASS_L)/2;   // narożnik szkła
AX = GX + ACT_SIDE;              AY = GY + ACT_USB_END;           // narożnik obrazu
Z_PCB_BACK = FRONT + D_LCD + D_PCB;                         // tył PCB
Z_USB      = Z_PCB_BACK + 1.6;                              // środek gniazda USB-C
USB_X      = PX + PCB_W/2 - USB_OFFSET;                     // środek USB w osi x

HOLES = [ [PX + HOLE_EDGE,           PY + HOLE_EDGE],
          [PX + HOLE_EDGE + HOLE_DX, PY + HOLE_EDGE],
          [PX + HOLE_EDGE,           PY + HOLE_EDGE + HOLE_DY],
          [PX + HOLE_EDGE + HOLE_DX, PY + HOLE_EDGE + HOLE_DY] ];

echo(str("Wymiary urządzenia: ", OUT_W, " x ", OUT_L, " x ", T_DEV, " mm"));

module rbox(w, l, h, r) {
    linear_extrude(h) offset(r) offset(-r) square([w, l]);
}

// ---------------- przednia obudowa ----------------
module shell() {
    difference() {
        rbox(OUT_W, OUT_L, H, R);

        // komora PCB (od tyłu modułu LCD do krawędzi)
        translate([PX - CL, PY - CL, FRONT + D_LCD]) cube([IN_W, IN_L, H]);

        // komora szkła/LCD - na całej długości (taśma LCD zawija się przy krótkich bokach);
        // wzdłuż dłuższych boków zostają półki ~1 mm, na których opiera się PCB
        translate([GX - CL, PY - CL, FRONT]) cube([GLASS_W + 2*CL, IN_L, H]);

        // okno na obraz z fazką od frontu
        hull() {
            translate([AX - WIN_MARGIN - CHAMFER, AY - WIN_MARGIN - CHAMFER, -0.01])
                cube([ACT_W + 2*(WIN_MARGIN + CHAMFER), ACT_L + 2*(WIN_MARGIN + CHAMFER), 0.01]);
            translate([AX - WIN_MARGIN, AY - WIN_MARGIN, CHAMFER])
                cube([ACT_W + 2*WIN_MARGIN, ACT_L + 2*WIN_MARGIN, 0.01]);
        }
        translate([AX - WIN_MARGIN, AY - WIN_MARGIN, CHAMFER - 0.01])
            cube([ACT_W + 2*WIN_MARGIN, ACT_L + 2*WIN_MARGIN, FRONT]);

        // wycięcie na USB-C (otwarte od tyłu - płytkę wkłada się od tyłu)
        translate([USB_X - USB_W/2, -1, Z_USB - USB_H/2])
            cube([USB_W, WALL + CL + 2, H]);

        // wycięcia na przyciski / przełącznik (przyciski wystają poza PCB)
        for (b = BUTTONS)
            translate([OUT_W - WALL - CL - 1, PY + b[0] - b[1]/2, Z_PCB_BACK - 0.8])
                cube([WALL + CL + 2, b[1], H]);
    }
}

// ---------------- tylna pokrywa (w pozycji złożonej, wewnętrzna strona na z = 0) ----------------
module cover_assembled() {
    difference() {
        rbox(OUT_W, OUT_L, COVER_T, R);

        // otwory na śruby M2 + gniazda łbów od zewnątrz
        for (h = HOLES) {
            translate([h[0], h[1], -1]) cylinder(d = SCREW_D, h = COVER_T + 2);
            translate([h[0], h[1], COVER_T - HEAD_H]) cylinder(d = HEAD_D, h = HEAD_H + 1);
        }

        // przedłużenie wycięcia USB (gniazdo/wtyk sięga do pokrywy)
        translate([USB_X - USB_W/2, -1, -1]) cube([USB_W, WALL + CL + 7, COVER_T + 2]);

        // szczeliny wentylacyjne
        for (i = [0 : 6])
            translate([OUT_W/2 - 9, OUT_L/2 - 14 + i*4.5, -1])
                linear_extrude(COVER_T + 2) offset(0.8) square([18, 0.01]);
    }
}

// pokrywa do druku: zewnętrzną stroną do stołu
module cover() {
    translate([OUT_W, 0, COVER_T]) rotate([0, 180, 0]) cover_assembled();
}

// ---------------- podstawka ----------------
module cradle() {
    T_S = T_DEV + SLOT_CL;
    tf  = tan(TILT);
    yb  = Y_FRONT + T_S;                    // tylna ściana gniazda przy dnie
    difference() {
        union() {
            cube([C_LEN, C_DEP, FLOOR]);                       // podstawa
            cube([C_LEN, Y_FRONT + 3, LIP_H]);                 // przednia warga
            // oparcie za gniazdem (profil YZ wyciągnięty wzdłuż X)
            rotate([90, 0, 90]) linear_extrude(C_LEN)
                polygon([ [yb - 2, 0], [C_DEP, 0], [C_DEP, 6],
                          [yb + (BACK_H - FLOOR)*tf + 6, BACK_H],
                          [yb + (BACK_H - FLOOR)*tf - 2, BACK_H] ]);
        }
        // pochylone gniazdo
        translate([-1, Y_FRONT, FLOOR]) rotate([-TILT, 0, 0])
            cube([C_LEN + 2, T_S, 60]);
        // gniazda na gumowe nóżki (8 mm)
        for (x = [8, C_LEN - 8], y = [8, C_DEP - 8])
            translate([x, y, -0.01]) cylinder(d = 8.5, h = 1.0);
    }
}

// ---------------- wybór części ----------------
if (PART == "shell")  shell();
if (PART == "cover")  cover();
if (PART == "cradle") cradle();
if (PART == "all") {
    shell();
    translate([OUT_W + 10, 0, 0]) cover();
    translate([2*OUT_W + 20, 0, 0]) cradle();
}
