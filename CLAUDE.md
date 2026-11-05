# Fejlesztési jegyzet (Claude Code-nak és fejlesztőknek)

ISOBUS Virtual Terminal (csak VT, nincs TC) a Waveshare ESP32-P4-WIFI6-Touch-LCD-7B lapra.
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

- `VtRenderer::rebuild()` a teljes maszkot és softkey sort újraépíti (max ~12/s). Egyszerű és robusztus;
  ha lassú lenne, akkor jöhet az inkrementális frissítés.
- Képek: `lv_draw_buf` ARGB8888, megosztott tulajdon (`ImageBuffer`), gyorsítótárban; a kép objektum törlésekor
  szabadul fel.
- Nem támogatott objektum: lila keret + `?típus`. Új típus támogatásakor a `render()` switch-be kerül.
- Fontok: Tiny TTF (DejaVu Sans / Sans Mono), méret a VT karaktercella alapján, fix szélességnél betűköz
  igazítással. Szimbólumok (LV_SYMBOL_*) a Montserrat fallback-ből jönnek.

## Ellenőrzés minden változtatás után

1. `cmake -B test/build test && cmake --build test/build && ./test/build/vt_tests`
2. PC-s előnézet fordítása és futtatása (lásd README) – a `vt_*`, `ui_*` fájlok PC-n is fordulnak;
   ESP-specifikus kód csak a `*_esp.*`, `board_bsp.c`, `net_esp.c`, `isobus_task.cpp`, `main.cpp` fájlokba kerülhet.
3. `tools/ci_build.sh rev3` (vagy a GitHub Actions build).

## Lap adatok

- CAN: TX GPIO22, RX GPIO21 (TJA1051), 250 kbit/s
- Kijelző 1024×600 MIPI-DSI, GT911 érintő (BSP `bsp_display_start_with_config`, tükrözés x/y)
- Wi-Fi: ESP32-C6 SDIO-n (esp_hosted 1.4 + esp_wifi_remote 1.2.5 – a Waveshare példák szerint)
- Flash 32 MB: ota_0/ota_1 7–7 MB, `vtstore` FAT 10 MB (`/vt`)
- Chip revízió: rev3.x (alap) és rev1.x (`config/rev1.defaults`) külön bin

## Ismert hiányok / következő lépések

- **Indulóképernyő (kért, következő verzió):** „HOME MADE VT” felirat, alatta „Powered by Duct Tape & Zip Ties”,
  saját rajz: kijelző szigszalag csíkokkal a sarkokon, fekete gyorskötöző, általános kék-sárga kenőspray flakon
  (márkalogó nélkül), kicsiben a verziószám. 2–3 mp, amíg a CAN/Wi-Fi indul; a beállításokban kikapcsolható.

- AUX-N hozzárendelés (az AgIsoStack szerver ezt még nem kezeli – saját megvalósítás kell)
- Window Mask, Key Group, Animation, Scaled Graphic, villogás, hangjelzés
- Ellipszis szeletek, nem konvex sokszög kitöltés
- Magyar ékezetes billentyűzet a szöveg bevitelhez
