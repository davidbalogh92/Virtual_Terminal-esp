# ISOBUS Virtual Terminal – ESP32-P4 7" kijelzőre

Saját ISOBUS **Virtual Terminal (VT)** a **Waveshare ESP32-P4-WIFI6-Touch-LCD-7B** lapra.
Célja: ha a traktorban nincs ISOBUS terminál, ez a kijelző kezelje a gépeket (vetőgép, műtrágyaszóró,
permetező, AgIsoAux joystick) **úgy, hogy a gépen se a hardver, se a szoftver nem változik**.

Csak VT – Task Controller és sorvezetés nincs benne.

> **Állapot:** első verzió (0.1.0). A megjelenítő PC-n tesztelve van valódi poolokkal,
> a CAN / kijelző / Wi-Fi rész a lapon még tesztelésre vár.

![Képernyő](docs/screen_shell.png)

## Képernyő

| Bal sáv (112 px) | Data Mask (600 × 600) | Softkey-ek (2 × 6) |
|---|---|---|
| ⚙ beállítások legfelül, alatta a csatlakozott gépek ikonjai (érintésre az a gép lesz aktív), legalul gyors fényerő | a gép képernyője | 1–6. gomb a jobb szélső oszlopban fentről lefelé, 7–12. a belsőben. Ha egy maszkon 12-nél több gomb van, az utolsó helyen lapozó gomb jelenik meg. |

A terminál ezt jelenti a gépeknek: data mask 600 × 600, softkey 92 × 92, 12 fizikai softkey, VT verzió (beállítható, alapból 4).

## Melyik .bin kell?

A GitHub **Actions** fül → legutóbbi „Firmware build” → **Artifacts** (vagy verziócímkénél a **Releases**):

| Fájl | Mire |
|---|---|
| `vt_<verzió>_rev3_full.bin` | **első feltöltés kábelen**, 0x0 címre (bootloader + partíciók + program) |
| `vt_<verzió>_rev3_ota.bin` | **frissítés Wi-Fin** (OTA weboldal) |
| `..._rev1_...` | ugyanez régebbi, rev1.x ESP32-P4 chipes lapokhoz |

**rev3 vagy rev1?** Az újabb lapokon rev3.x chip van. Ha a rev3 bin után a soros konzolon chip revízió hiba jelenik
meg (vagy nem indul), a rev1 változat kell. A beállítások oldalon a „Chip” sor mutatja a revíziót.

## Első feltöltés (kábelen, böngészőből)

1. USB-C kábel a lapra (amelyik csatlakozón soros port jelenik meg a gépen), Chrome vagy Edge böngésző.
2. https://espressif.github.io/esptool-js/ → **Connect** → válaszd a soros portot.
3. Első alkalommal **Erase Flash** (törli a régi tartalmat).
4. Flash Address: **0x0**, fájl: `vt_..._full.bin` → **Program**.
5. Reset gomb. A kijelzőn megjelenik az „ISOBUS Virtual Terminal – Várakozás ISOBUS gépre” képernyő.

## Frissítés Wi-Fin (OTA)

1. A terminál alapból saját hálózatot nyit: **ISOBUS-VT-xxxx**, jelszó: **12345678** (a beállításokban átírható).
2. Telefonról/laptopról csatlakozz, nyisd meg: **http://192.168.4.1**
3. Válaszd ki az `..._ota.bin` fájlt → Feltöltés. A terminál újraindul.

Ha az új firmware nem indul el rendesen, a következő indításnál automatikusan az előző verzió fut (OTA visszaállás).

Ugyanezen az oldalon **letölthetők a mentett és a gépek által feltöltött object poolok** (`dump/` mappa) –
ezekkel a PC-s előnézet traktor nélkül is megmutatja, hogyan néz ki egy gép felülete.

## Bekötés

- **CAN**: a lap CAN csatlakozója (H / L) → ISOBUS busz. A busz mindkét végén kell **120 Ω lezárás**;
  ha a kijelző a busz végén van (traktor nélküli kábelezésnél általában igen), és a lapon nincs bekapcsolt lezárás,
  tegyél egy 120 Ω-os ellenállást a H és L közé.
- **Táp**: 5 V a USB-C-n – járműben 12/24 V → 5 V autós konverterrel (legalább 2–3 A).
- CAN lábak: TX = GPIO22, RX = GPIO21, 250 kbit/s (ISOBUS).

## Beállítások (⚙)

- Jelentett VT verzió (3–6), nyelv (a gépeknek küldött nyelvkód), terminál száma (VT1–VT4, címe 0x26–0x29)
- Wi-Fi mód: kikapcsolva / saját hálózat / csatlakozás meglévő hálózathoz (pl. telefon hotspot)
- Mentett object poolok listája és törlése
- Hibakeresés: feltöltött poolok mentése, CAN állapot, buszterhelés, memória
- A változások a **Mentés és újraindítás** gombbal lépnek életbe (a fényerő azonnal)

## Mit tud és mit nem (0.1.0)

Megjelenít: Data/Alarm Mask, Container, Soft Key Mask + Key, Button (reteszelő is), Output/Input String,
Output/Input Number, Input/Output List, Input Boolean, Rectangle, Ellipse, Line, Polygon, Picture Graphic,
Meter, Linear és Arched Bar Graph, Object Pointer, változók, font/vonal/kitöltés attribútumok, makrók
(az AgIsoStack++ hajtja végre). Szám, lista és szöveg bevitel érintős párbeszédablakkal.
Mentett pool verziók (Store/Load Version) a flash-en, így a gépek nem töltik fel minden indításkor a poolt.

Még nincs: AUX-N hozzárendelés felület, Window Mask, Key Group, Animation, Scaled Graphic, villogó attribútumok,
hangjelzés. Amit nem tud kirajzolni, azt egy lila kerettel és `?típusszám` felirattal jelzi – a gép attól még működik.

## Fejlesztés

```bash
git clone --recursive https://github.com/davidbalogh92/Virtual_Terminal-esp
idf.py build            # ESP-IDF v5.5, cél: esp32p4
tools/ci_build.sh rev3  # .bin fájlok az out/ mappába
```

**PC-s előnézet** (ugyanaz a megjelenítő kód, ami a kijelzőn fut; egy .iop poolból képet készít):

```bash
git clone --depth 1 --branch v9.5.0 https://github.com/lvgl/lvgl.git tools/lvgl
cmake -B tools/pc_preview/build tools/pc_preview -DLVGL_DIR=$PWD/tools/lvgl
cmake --build tools/pc_preview/build -j
./tools/pc_preview/build/vt_preview pool.iop kep.bmp            # csak a VT terület
./tools/pc_preview/build/vt_preview pool.iop kep.bmp --shell    # teljes képernyő
./tools/pc_preview/build/vt_preview pool.iop kep.bmp 1001       # másik maszk (ID)
```

**Unit tesztek:** `cmake -B test/build test && cmake --build test/build && ./test/build/vt_tests`

### Felépítés

| Fájl | Feladat |
|---|---|
| `main/vt_server.*` | VT szerver (AgIsoStack++ `VirtualTerminalServer`): verziók, gombok, bevitel |
| `main/vt_renderer.*` | VT objektumfa → LVGL |
| `main/ui_shell.*`, `main/ui_input.*` | saját felület: oldalsáv, beállítások, beviteli ablakok |
| `main/isobus_task.*` | CAN (TWAI) indítás, ISOBUS feldolgozó task |
| `main/vt_storage.*` | mentett poolok (FAT, `/vt`) |
| `main/vt_text.*`, `main/vt_fonts.*` | kódlapok (Latin-1/2, UTF-16), számformázás, TTF fontok |
| `main/net_esp.c` | Wi-Fi (ESP32-C6), webszerver, OTA |
| `components/agisostack/` | AgIsoStack++ (git submodule, rögzített verzió) |
| `tools/pc_preview/` | PC-s előnézet |

Fontok: DejaVu (szabad licenc, `main/fonts/LICENSE-DejaVu.txt`) – teljes magyar ékezet készlet.
