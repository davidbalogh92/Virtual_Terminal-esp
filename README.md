# HOME MADE VT – ISOBUS Virtual Terminal on ESP32-P4

**[English](#english) · [Magyar](#magyar)**

![7" Waveshare](docs/screen_shell.png)

---

## English

A home-made **ISOBUS Virtual Terminal (VT)** for ESP32-P4 touch displays. The goal: tractors without an ISOBUS
terminal can still operate ISOBUS implements (seeder, fertilizer spreader, sprayer, AUX-N joystick) **without any
change to the implement's hardware or software**. It also works with factory ECUs – so far the only factory ECU tested is the **Müller Sprayer 2 JobComputer**.

VT only – no Task Controller, no guidance.

> ⚠️ **Work in progress.** The firmware runs on the bench with real implements. The **enclosure, the in-cab power
> supply and the tractor connector/wiring are still being designed** – the current setup is a test bench, not yet
> ready for permanent installation in a tractor.

#### Please read before you build one

This is a hobby project, shared in the hope that it is useful to others. It is **not a certified ISOBUS (AEF)
product**, and the fact that it works with my implements is no guarantee that it will work with yours.

The display and the firmware alone are not enough for success. Most of my own problems were not in the software but
in the wiring: CAN-H and CAN-L were not on the same pins on the joystick and on the ECU harness, and the bus
termination (120 Ω resistors) was wrong. Before connecting to a real machine, please make sure you know the pinout of
your harness and **measure the bus** (with power off, about 60 Ω between CAN-H and CAN-L).

Building, connecting and using it – especially on factory ECUs and machines – is **at your own risk**. I cannot take
responsibility for damage to anyone else's machine, ECU or equipment, or for any consequences of its use. When in
doubt, test it on a bench first, not on the machine in the field.

The licence below covers the software. The **hardware side – choosing the parts, the power supply, fuses, cables,
connectors and the electrical installation in the vehicle – is done by whoever builds it**, and is their own
responsibility. Faulty wiring or a missing fuse can damage electronics or even cause a fire. If you are not sure
about vehicle electrics, have the installation done or checked by a qualified person. I accept no liability for
damage, fire or injury resulting from building, wiring or installing it.

### Hardware

| Part | Notes |
|---|---|
| **Waveshare ESP32-P4-WIFI6-Touch-LCD-7B** (7", 1024×600) – [docs](https://docs.waveshare.com/ESP32-P4-WIFI6-Touch-LCD-7B) | Main board. ESP32-P4 + ESP32-C6 (Wi-Fi), on-board CAN transceiver, 32 MB flash, 32 MB PSRAM, speaker output. CAN: TX GPIO22, RX GPIO21. |
| **Guition JC8012P4A1** (10.1", 800×1280 IPS) – [AliExpress](https://www.aliexpress.com/item/1005009086626816.html) | Alternative, larger board. ESP32-P4 + ESP32-C6, 16 MB flash, 32 MB PSRAM, speaker. **No on-board CAN** – needs the module below. Landscape (1 machine) or portrait (2 machines stacked). |
| **SN65HVD230 CAN module** (3.3 V) – [AliExpress](https://www.aliexpress.com/item/1005013598807000.html) | Only for the 10" board. It has a 120 Ω termination resistor: keep it only if the display is at the end of the bus (measure ~60 Ω between CAN-H and CAN-L with power off). |
| **14-pin, 0.5 mm FFC cable** (same-side contacts, "type A") + **14-pin 0.5 mm FPC → 2.54 mm adapter board** | Only for the 10" board: connects the EXTEND1 FPC connector to the CAN module. Order the **14-pin** version (a 16-pin cable does not fit). |
| 5 V power supply (≥ 2–3 A) | So far both boards have only been run from a **USB power bank** on the test bench. Tractor: 12/24 V → 5 V DC-DC converter and fuse (being designed together with the enclosure). |

| 10" board (JC8012P4A1) – EXTEND1 is the FPC connector at the top left | 7" board – CAN connector (L, H, GND, 5V) |
|---|---|
| ![JC8012 board](docs/jc8012_board.jpg) ![JC8012 label](docs/jc8012_label.jpg) | ![Waveshare CAN](docs/waveshare7b_can.jpg) |

On the 7" board the CAN termination is the resistor marked **NC / 120R – CAN** next to the connector; measure the bus
(about 60 Ω between CAN-H and CAN-L with power off) before connecting to a terminated harness.

If a link no longer works, search for:
- 10" board: label on the back: **Model JC8012P4A1C_I_W_Y**, SKU 10153001-V3, "P4-10.1 inch Capacitive touch"; search for **"Guition JC8012P4A1"** or **"ESP32-P4 10.1 inch 800x1280 JC8012P4A1"** (ESP32-P4 + ESP32-C6, JD9365 panel,
  GSL3680 touch, ES8311 audio). Make sure it is the **P4** version (not ESP32-S3).
- CAN module: **"SN65HVD230 CAN module"** / **"VP230 CAN transceiver board"** – any 3.3 V SN65HVD230 (or TJA1051T/3)
  module with TX, RX, 3V3, GND and CAN-H / CAN-L pins works. Do not use 5 V-only modules (e.g. TJA1050, MCP2551).
- Cable: **"FFC 14 pin 0.5 mm type A"** and **"FPC 14P 0.5mm to 2.54mm adapter"**.

#### Wiring the 10" (JC8012) board

Follow the silkscreen labels next to the EXTEND1 connector (always check with a multimeter first):

| EXTEND1 label | SN65HVD230 module |
|---|---|
| GPIO46 | TX (CTX / D) |
| GPIO45 | RX (CRX / R) |
| 3V3 | 3V3 |
| GND | GND |

The module's CAN-H / CAN-L go to the ISOBUS bus (250 kbit/s). If TX/RX are swapped nothing breaks – there is just
no communication.

### Screens

| 10" landscape | 10" portrait – two machines |
|---|---|
| ![landscape](docs/screen_jc8012_landscape.png) | ![portrait](docs/screen_jc8012_portrait.png) |

![Settings](docs/screen_settings.png)

- Left (or bottom) bar: settings, connected machines (tap to activate), brightness.
- Portrait mode (10" only): two machines at once, each with its own soft keys; tap a machine to make it active,
  alarms bring the alarming machine to the screen, ⇅ swaps them (remembered).
- Settings are grouped (Terminal, ISOBUS, Wi-Fi, Pools, AUX-N, Sound, SD, Info). Menu language: Hungarian / English.
- AUX-N joystick assignment, alarm sounds, stored object pools (fast start), SD-card log and CAN trace.

### Firmware files

Development builds: **Releases → `fejlesztoi`** (updated on every push).

| File | Use |
|---|---|
| `vt_<version>_rev3_full.bin` | 7" Waveshare, **first flash over USB** at address 0x0 |
| `vt_<version>_rev3_ota.bin` | 7" Waveshare, **update over Wi-Fi** |
| `..._rev1_...` | the same for older rev1.x ESP32-P4 chips |
| `vt_<version>_jc8012_full.bin` / `_ota.bin` | 10" Guition board |

**First flash:** Chrome/Edge → https://espressif.github.io/esptool-js/ → Connect → (first time: Erase Flash) →
address **0x0**, file `..._full.bin` → Program → reset.

**Update over Wi-Fi:** join the terminal's network **ISOBUS-VT-xxxx** (password **12345678**, can be changed),
open **http://192.168.4.1**, upload the `..._ota.bin`. If the new firmware does not start, the previous one is
restored automatically. The same page lists the stored pools and SD logs for download.

### What it can draw

Data/Alarm Mask, Container, Soft Key Mask/Key, Button, Input/Output String, Number, List, Boolean, Rectangle,
Ellipse, Line, Polygon, Picture Graphic, Meter, Bar Graphs, Object Pointer, variables, attributes, macros.
Not yet: Window Mask, Key Group, Animation, Scaled Graphic, flashing. Unsupported objects are shown with a purple
frame and `?type` – the implement still works.

---

## Magyar

Saját **ISOBUS Virtual Terminal (VT)** ESP32-P4-es érintőkijelzőkre. Célja: ha a traktorban nincs ISOBUS terminál,
ez a kijelző kezelje a gépeket (vetőgép, műtrágyaszóró, permetező, AUX-N joystick) **úgy, hogy a gépen se a hardver,
se a szoftver nem változik**. Gyári vezérlővel is működik – eddig gyári vezérlők közül csak a **Müller Sprayer 2 JobComputerrel** volt kipróbálva.

Csak VT – Task Controller és sorvezetés nincs benne.

> ⚠️ **Fejlesztés alatt.** A firmware a tesztpadon valódi gépekkel működik. A **doboz (tokozás), a fülkebeli
> tápellátás és a traktoros csatlakozó / kábelezés még készül** – a mostani összeállítás tesztpad, még nem végleges
> traktoros beépítés.

#### Mielőtt megépíted, kérlek olvasd el

Ez egy hobbi projekt, abban a reményben osztom meg, hogy másnak is hasznos lehet. **Nem minősített (AEF) ISOBUS
termék**, és az, hogy az én gépeimmel működik, nem garancia arra, hogy a tiéddel is fog.

A kijelző és a firmware önmagában nem elég a sikerhez. Nálam a legtöbb gondot nem a szoftver okozta, hanem a
bekötés: a CAN-H és a CAN-L nem ugyanazon a lábon volt a joystickon és a vezérlő kábelkötegén, és a busz lezárása
(a 120 Ω-os ellenállások) sem volt jó. Mielőtt valódi gépre kötöd, győződj meg róla, hogy ismered a kábelköteged
lábkiosztását, és **mérd ki a buszt** (kikapcsolt állapotban CAN-H és CAN-L között kb. 60 Ω legyen).

A megépítés, a bekötés és a használat – különösen gyári vezérlőkre és gépekre – **mindenkinek a saját felelőssége**.
Más gépéért, vezérlőjéért vagy eszközéért, illetve a használatból eredő következményekért felelősséget nem tudok
vállalni. Ha bizonytalan vagy, először tesztpadon próbáld ki, ne kint a gépen.

A lenti licenc a szoftverre vonatkozik. A **hardver oldal – az alkatrészek kiválasztása, a tápellátás, a biztosítékok,
a kábelek, a csatlakozók és a járműbe történő villamos beépítés – annak a dolga és felelőssége, aki megépíti.** A hibás
bekötés vagy a hiányzó biztosíték elektronikai kárt, akár tüzet is okozhat. Ha nem vagy biztos a járművillamosságban,
végeztesd vagy ellenőriztesd a beépítést szakemberrel. A megépítésből, bekötésből vagy beépítésből eredő kárért,
tűzért vagy sérülésért felelősséget nem vállalok.

### Hardver

| Alkatrész | Megjegyzés |
|---|---|
| **Waveshare ESP32-P4-WIFI6-Touch-LCD-7B** (7", 1024×600) – [leírás](https://docs.waveshare.com/ESP32-P4-WIFI6-Touch-LCD-7B) | Alap lap. ESP32-P4 + ESP32-C6 (Wi-Fi), beépített CAN, 32 MB flash, 32 MB PSRAM, hangszóró kimenet. CAN: TX GPIO22, RX GPIO21. |
| **Guition JC8012P4A1** (10,1", 800×1280 IPS) – [AliExpress](https://www.aliexpress.com/item/1005009086626816.html) | Nagyobb változat. ESP32-P4 + ESP32-C6, 16 MB flash, 32 MB PSRAM, hangszóró. **Nincs rajta CAN** – az alábbi modul kell hozzá. Fekvő (1 gép) vagy álló (2 gép egymás alatt) elrendezés. |
| **SN65HVD230 CAN modul** (3,3 V) – [AliExpress](https://www.aliexpress.com/item/1005013598807000.html) | Csak a 10"-oshoz. Van rajta 120 Ω-os lezárás: csak akkor maradjon, ha a kijelző a busz végén van (kikapcsolt állapotban CAN-H és CAN-L között kb. 60 Ω legyen). |
| **14 eres, 0,5 mm-es FFC kábel** (azonos oldali érintkezés, „A” típus) + **14 tűs 0,5 mm FPC → 2,54 mm átalakító panel** | Csak a 10"-oshoz: az EXTEND1 csatlakozót köti a CAN modulhoz. **14 tűset** rendelj (a 16-os nem fér bele). |
| 5 V tápegység (legalább 2–3 A) | Eddig mindkét lap csak **USB power bankról** ment a tesztpadon. Traktorban 12/24 V → 5 V DC-DC átalakító és biztosíték (a tokozással együtt készül). |

| 10" lap (JC8012P4A1) – az EXTEND1 a bal felső FPC csatlakozó | 7" lap – CAN csatlakozó (L, H, GND, 5V) |
|---|---|
| ![JC8012 lap](docs/jc8012_board.jpg) ![JC8012 címke](docs/jc8012_label.jpg) | ![Waveshare CAN](docs/waveshare7b_can.jpg) |

A 7"-os lapon a CAN lezárás a csatlakozó melletti **NC / 120R – CAN** jelölésű ellenállás; lezárt kábelkötegre kötés
előtt mérd ki a buszt (kikapcsolva CAN-H és CAN-L között kb. 60 Ω legyen).

Ha egy link megszűnne, ezekre keress:
- 10"-os lap: a hátoldali címkén: **Model JC8012P4A1C_I_W_Y**, SKU 10153001-V3, „P4-10.1 inch Capacitive touch”; keresés: **„Guition JC8012P4A1”** vagy **„ESP32-P4 10.1 inch 800x1280 JC8012P4A1”** (ESP32-P4 + ESP32-C6, JD9365 panel,
  GSL3680 érintő, ES8311 hang). Figyelj, hogy **P4-es** legyen (ne ESP32-S3).
- CAN modul: **„SN65HVD230 CAN module”** / **„VP230 CAN transceiver board”** – bármelyik 3,3 V-os SN65HVD230 (vagy
  TJA1051T/3) modul jó, amin TX, RX, 3V3, GND és CAN-H / CAN-L kivezetés van. 5 V-os modul (pl. TJA1050, MCP2551) nem jó.
- Kábel: **„FFC 14 pin 0.5 mm type A”** és **„FPC 14P 0.5mm to 2.54mm adapter”**.

#### A 10" (JC8012) lap bekötése

Az EXTEND1 csatlakozó melletti feliratok szerint (bekötés előtt mindig mérd ki multiméterrel):

| EXTEND1 felirat | SN65HVD230 modul |
|---|---|
| GPIO46 | TX (CTX / D) |
| GPIO45 | RX (CRX / R) |
| 3V3 | 3V3 |
| GND | GND |

A modul CAN-H / CAN-L kimenete megy az ISOBUS buszra (250 kbit/s). Ha a TX/RX fel van cserélve, nem megy tönkre
semmi, csak nincs kommunikáció.

### Képernyő

- Bal (vagy alsó) sáv: beállítások, a csatlakozott gépek (érintésre az lesz aktív), fényerő.
- Álló mód (csak a 10"-oson): két gép egyszerre, mindkettő saját softkey-ekkel; érintéssel választható az aktív,
  riasztáskor a riasztó gép kerül elő, a ⇅ gomb felcseréli őket (megjegyzi).
- Csoportosított beállítások (Terminál, ISOBUS, Wi-Fi, Poolok, AUX-N, Hang, SD, Infó). Menü nyelve: magyar / angol.
- AUX-N joystick hozzárendelés, riasztási hangok, mentett object poolok (gyors indulás), SD-kártyás napló és CAN napló.

### Firmware fájlok

Fejlesztői változatok: **Releases → `fejlesztoi`** (minden változtatás után frissül).

| Fájl | Mire |
|---|---|
| `vt_<verzió>_rev3_full.bin` | 7" Waveshare, **első feltöltés kábelen**, 0x0 címre |
| `vt_<verzió>_rev3_ota.bin` | 7" Waveshare, **frissítés Wi-Fin** |
| `..._rev1_...` | ugyanez régebbi, rev1.x ESP32-P4 chipekhez |
| `vt_<verzió>_jc8012_full.bin` / `_ota.bin` | 10" Guition lap |

**Első feltöltés:** Chrome/Edge → https://espressif.github.io/esptool-js/ → Connect → (első alkalommal Erase Flash) →
cím **0x0**, fájl `..._full.bin` → Program → reset.

**Frissítés Wi-Fin:** csatlakozz a terminál **ISOBUS-VT-xxxx** hálózatára (jelszó **12345678**, átírható), nyisd meg
a **http://192.168.4.1** címet, és töltsd fel az `..._ota.bin` fájlt. Ha az új firmware nem indul, a terminál
automatikusan az előzőre áll vissza. Ugyanitt letölthetők a mentett poolok és az SD naplók.

### Mit tud kirajzolni

Data/Alarm Mask, Container, Soft Key Mask/Key, Button, Input/Output String, Number, List, Boolean, Rectangle,
Ellipse, Line, Polygon, Picture Graphic, Meter, Bar Graph-ok, Object Pointer, változók, attribútumok, makrók.
Még nincs: Window Mask, Key Group, Animation, Scaled Graphic, villogás. Amit nem tud, azt lila kerettel és
`?típus` felirattal jelzi – a gép attól még működik.

---

## Development / Fejlesztés

ESP-IDF v5.5, LVGL 9.5, [AgIsoStack++](https://github.com/Open-Agriculture/AgIsoStack-plus-plus) (submodule).
Code comments are in Hungarian; see [CLAUDE.md](CLAUDE.md) for the architecture notes.

```bash
git clone --recursive https://github.com/davidbalogh92/Virtual_Terminal-esp
tools/ci_build.sh rev3      # or rev1 / jc8012 – .bin files in out/
```

**PC preview** (the same rendering code as on the display; renders an .iop pool to an image):

```bash
git clone --depth 1 --branch v9.5.0 https://github.com/lvgl/lvgl.git tools/lvgl
cmake -B tools/pc_preview/build tools/pc_preview -DLVGL_DIR=$PWD/tools/lvgl   # -DVT_PREVIEW_JC8012=ON for 1280x800
cmake --build tools/pc_preview/build -j
./tools/pc_preview/build/vt_preview pool.iop out.bmp --shell [--portrait --second pool2.iop] [--settings --page N] [--english]
```

**Unit tests:** `cmake -B test/build test && cmake --build test/build && ./test/build/vt_tests`

| Path | Purpose |
|---|---|
| `main/vt_server.*` | VT server (AgIsoStack++ `VirtualTerminalServer`), versions, keys, input, AUX-N |
| `main/vt_renderer.*` | VT object tree → LVGL (incremental rebuild) |
| `main/ui_*` | own UI: sidebar, settings, input dialogs, AUX-N screen |
| `main/isobus_task.*` | CAN (TWAI) and the ISOBUS processing task |
| `main/vt_storage.*` | stored pools (FAT, `/vt`) |
| `main/net_esp.c` | Wi-Fi (ESP32-C6), web server, OTA |
| `boards/` | board specific code (Waveshare 7B, Guition JC8012) |
| `tools/pc_preview/` | PC preview and CAN simulators (`aux_sim`, `upload_sim`) |

Fonts: DejaVu (free licence, `main/fonts/LICENSE-DejaVu.txt`).

**Licence / Licenc:** [GNU GPL v3](LICENSE) (see also [NOTICE](NOTICE)) – free to use, modify and share; modified
versions that are distributed must stay open under the same licence. Provided **without any warranty and without
liability** (GPL sections 15–16). Third-party components keep their own licences. /
Szabadon használható, módosítható és továbbadható; a továbbadott módosított változatnak is nyíltnak kell maradnia,
ugyanezzel a licenccel. **Garancia és felelősségvállalás nélkül** (GPL 15–16. pont). A külső könyvtárakra a saját
licencük vonatkozik.

**Készítette / Made by:** Balogh Dávid & Claude
