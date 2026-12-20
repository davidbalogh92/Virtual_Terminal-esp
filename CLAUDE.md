# Fejlesztési jegyzet (Claude Code-nak és fejlesztőknek)

ISOBUS Virtual Terminal (csak VT, nincs TC) ESP32-P4-es kijelzős lapokra: Waveshare ESP32-P4-WIFI6-Touch-LCD-7B
(alap) és Guition JC8012P4A1 (10,1", `-D VT_BOARD=jc8012`).
ESP-IDF v5.5, LVGL 9.5 (a Waveshare BSP 3.0.1-en keresztül), AgIsoStack++ (submodule, rögzített commit).
A kommunikáció és a kódkommentek magyarul.

## Szálkezelés – ezt ne rontsd el

- `isobus_task.cpp`: a CAN fogadás saját szálon fut (AgIsoStack receive thread), de a feldolgozást
  (`CANHardwareInterface::update()` + `EspVtServer::tick()`) a saját taskunk végzi **a szerver mutex alatt**.
  Ezért indul a hardver interfész `start(false)`-szal (nincs AgIsoStack update szál).
- Az LVGL task (BSP adapter) a `UiShell` időzítőjében és az érintés eseményekben veszi fel ugyanezt a mutex-et,
  mielőtt az objektumfát olvassa vagy `EspVtServer` függvényt hív.
- A szerver felülírt függvényei (CAN oldal) **soha nem hívnak LVGL-t**, csak jelzőket állítanak
  (`needRedraw`, `needSidebarRefresh`, `abortedInputObject`, `identifyRequested`).
- LVGL timer/esemény callbackben ne hívj `board::lvgl_lock()`-ot (már a zár alatt fut).

## Megjelenítés

- `VtRenderer::rebuild()` részleges frissítés: minden kirajzolt VT objektumhoz aláírást (hash) számol a
  megjelenést befolyásoló adataiból (`node_signature`), és csak a megváltozottakat hozza létre újra
  (`RetainedNode` fa). Konténernél (Container, Button, lista) a doboz marad, a gyerekeken folytatódik.
  **Új objektumtípus vagy új attribútum kirajzolásakor a `node_signature`-be is fel kell venni**, különben
  a változás csak a 30 mp-es teljes újraépítéskor látszik. Ellenőrzés: `vt_preview <pool> x.bmp --incremental-test`
  (a részleges és a teljes újraépítés képe pixelre azonos-e). Softkey-ek: egyben frissülnek, ha változtak.
- Amíg az ujj a kijelzőn van (max 1,5 mp), nincs frissítés (a megnyomott gomb ne törlődjön).
- Képek: `lv_draw_buf` ARGB8888, megosztott tulajdon (`ImageBuffer`), gyorsítótárban; a kép objektum törlésekor
  szabadul fel.
- Nem támogatott objektum: lila keret + `?típus`. Új típus támogatásakor a `render()` switch-be kerül.
- Indulóképernyő: `main/assets/splash.rgb565` (1024×600 RGB565, beágyazva), forrása `tools/splash/splash.html`,
  újragenerálás: `python3 tools/splash/make_splash.py`. A verziószámot a `main.cpp` írja rá. Min. 2,5 mp,
  közben indul a Wi-Fi és az ISOBUS; a beállításokban kikapcsolható (`showSplash`).
- Beállítások: csoport csempék (`add_page(ikon, csempe név, cím)`) + oldalanként külön, a legtöbb görgetés nélkül;
  az alsó Mentés/Újraindítás gombok mindig látszanak. Gombokon nincs árnyék (görgetésnél drága).
- Nyelv: a terminál saját felülete `tr("magyar", "English")` (`ui_text.hpp`), induláskor a `uiLanguage`
  beállításból (NVS "uilang"); új felületi szöveget mindig `tr()`-rel írj. A gépeknek küldött nyelv külön beállítás.
  Előnézet: `--english`, `--settings --page N`.
- JC8012 kijelző: a flush a PPA-val (hardveres SRM) forgat/másol a DPI képkocka pufferbe, két LVGL puffer,
  a flush_ready a PPA megszakításából jön; ha a PPA nem indul, szoftveres tartalék.
- Fontok: Tiny TTF (DejaVu Sans / Sans Mono), méret a VT karaktercella alapján, fix szélességnél betűköz
  igazítással. Szimbólumok (LV_SYMBOL_*) a Montserrat fallback-ből jönnek.

## AUX-N (joystick) és hang

- `vt_server_aux.cpp`: saját CAN figyelő (ECU→VT PGN, bármely CF): Maintenance (0x23), Preferred Assignment (0x22),
  hozzárendelés válasz (0x24), tanuló módú állapot (0x26). A kezelő választása `/vt/aux.bin` (`vt_aux.cpp` formátum),
  ha nincs, a gép kedvence. `aux_tick()` 0,5 mp-enként küldi az Auxiliary Assignment Type 2 parancsot, amint a gép
  poolja kész és a beviteli egység jelen van. Tanuló mód = VT státusz busy 0x40. Képernyő: `ui_aux.cpp`
  (eseménykezelőben nem töröl, a teendőt a `tick()` hajtja végre).
- Bemenet engedélyezés: a joystick csak az engedélyezett bemenetei állapotát küldi → a VT minden hozzárendelt
  bemenetre Auxiliary Input Status Type 2 Enable (**0x25**) parancsot küld (`aux_update_input_enables`).
- Ellenőrzés PC-n, virtuális CAN buszon (VT + gép + joystick egy folyamatban):
  `aux_sim <gep.iop> <funkcio_id> <joystick.iop> <bemenet_id>` (tools/pc_preview), pl. az AgIsoStack
  `examples/virtual_terminal/aux_functions` (10000) és `aux_inputs` (3020) poolokkal → „AUX SZIMULÁCIÓ: OK”.
- AgIsoStack javítás (`components/agisostack/agiso_patches.cmake`, a submodule érintetlen): broadcast üzenetre
  nincs NACK a még nem kapcsolódott kliensnek (különben a joystick AUX Maintenance üzenetére jövő NACK miatt
  végtelenül újrakapcsolódik).
- Hang: `audio_esp.c` (ES8311 a BSP-n át, 16 kHz, saját task, sorba tett parancsok, félbeszakítható).
  A szerver `control_audio_signal` felülírása csak sorba tesz. Hangerő: gép parancs × beállítás.

## Pool verziók mentése

- `save_version` (CAN oldal, mutex alatt) csak a `VersionWriteQueue`-ba tesz; a flash-re a `UiShell::tick()` írja
  a mutex-en kívül (`save_replace`: ideiglenes fájl + átnevezés). Amíg nincs kint, a lista/betöltés a sorból megy.
  Ok: a 200-300 kB-os írás másodpercekig tart, közben a VT státusz kimaradna, és a gépek (3 mp) újrakezdenék
  a feltöltést. Szimulációban (`aux_sim`) is ugyanígy ürül a sor.
- `is_ready()` csak a szerver listájában lévő munkakészletre igaz (újracsatlakozáskor a régi objektum kikerül).

## SD-kártya

- `sdlog_esp.c`: saját csatolás (`sd_mount`, nem a BSP-é): 0-s SDMMC slot (CLK 43, CMD 44, D0-D3 39-42), táp
  a chip 4-es LDO-ja; a Wi-Fi init **után** (az 1-es slot a Wi-Fi-é; a sikertelen csatolás csak a saját slotját
  bontja). Formázás (`sdlog_format_start`, külön taskban, FAT32) a beállításokból, dupla érintéssel.
  ESP_LOG → `esp_log_set_vprintf` →
  PSRAM gyűrűpuffer → 2 mp-enként `/sdcard/log/LOGnnnnn_p.TXT`; opcionálisan CAN forgalom (`CANnnnnn_p.TXT`,
  a hardver interfész keret eseményeiből). Rotáció 2 MB, max 60 fájl / min. 64 MB szabad hely.
  Letöltés a weboldalon (`/log?f=`).

## Ellenőrzés minden változtatás után

1. `cmake -B test/build test && cmake --build test/build && ./test/build/vt_tests`
2. PC-s előnézet fordítása és futtatása (lásd README) – a `vt_*`, `ui_*` fájlok PC-n is fordulnak;
   ESP-specifikus kód csak a `*_esp.*`, `boards/`, `net_esp.c`, `isobus_task.cpp`, `main.cpp` fájlokba kerülhet.
3. `tools/ci_build.sh rev3` / `jc8012` (vagy a GitHub Actions build, mindhárom változat).

## Lapok (boards/)

- A lapfüggő kód a `boards/<lap>/vt_board` komponensben van, közös felülete `boards/common/include/vt_board.h`
  (kijelző/LVGL indítás, zár, háttérvilágítás, hangkodek, CAN lábak, forgatás). A gyökér `CMakeLists.txt` a
  `VT_BOARD` változóval választ (`EXTRA_COMPONENT_DIRS`); a lap függőségei a saját `idf_component.yml`-jében vannak.
- Képernyőméret és elrendezés: `board.hpp` / `vt_layout.hpp`, a `VT_BOARD_JC8012` definíció szerint (a jc8012
  `vt_board` komponens PUBLIC definíciója). PC-n: `cmake -DVT_PREVIEW_JC8012=ON` (1280x800 előnézet).
- Guition JC8012P4A1: JD9365 800x1280 álló panel, LVGL 1280x800 fekvőben, a flush forgat (90°/270°, beállítás:
  „Kijelző fejjel lefelé”), GSL3680 érintés (firmware I2C-n), ES8311 (helyi esp_codec_dev), CAN külső
  SN65HVD230-on TX 46 / RX 45 (EXTEND1: 14 tűs 0,5 mm FPC, a 16-os kábel nem fér bele), 16 MB flash (`partitions_jc8012.csv`, `config/jc8012.defaults`).
  Panel változat (V1/V2) és érintés tükrözés NVS-ben, a weboldal `/board` címén állítható.
- Álló, két gépes mód (csak JC8012): `vt_layout::configure(portrait)` induláskor, két panel, két `VtRenderer` (`set_source`), a panelek kiosztása `UiShell::assign_panes()`; a mentett poolok külön (`/vt/allo`, mert a gép a kisebb maszkra méretez, de ugyanazzal a verzió címkével); előnézet: `--portrait --second <pool2>`.

## Lap adatok (Waveshare 7B)

- CAN: TX GPIO22, RX GPIO21 (TJA1051), 250 kbit/s
- Kijelző 1024×600 MIPI-DSI, GT911 érintő (BSP `bsp_display_start_with_config`, tükrözés x/y)
- Wi-Fi: ESP32-C6 SDIO-n (esp_hosted 1.4 + esp_wifi_remote 1.2.5 – a Waveshare példák szerint)
- Flash 32 MB: ota_0/ota_1 7–7 MB, `vtstore` FAT 10 MB (`/vt`)
- Chip revízió: rev3.x (alap) és rev1.x (`config/rev1.defaults`) külön bin

## Ismert hiányok / következő lépések

- Window Mask, Key Group, Animation, Scaled Graphic, villogás
- Ellipszis szeletek, nem konvex sokszög kitöltés
- Magyar ékezetes billentyűzet a szöveg bevitelhez
