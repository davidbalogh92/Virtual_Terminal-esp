cmake_minimum_required(VERSION 3.16)

# ISOBUS Virtual Terminal (VT szerver) ESP32-P4-es kijelzős lapokra
# (Waveshare ESP32-P4-WIFI6-Touch-LCD-7B, Guition JC8012P4A1).
# Build: idf.py build  (ESP-IDF v5.5)
# A lap kiválasztása: -D VT_BOARD=jc8012 (Guition JC8012P4A1, 10,1"), alapból a Waveshare 7B.
# A lapfüggő kód és függőségei a boards/<lap> könyvtárban vannak (vt_board komponens).
set(VT_BOARD "waveshare_7b" CACHE STRING "A cél lap: waveshare_7b | jc8012")
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/boards/${VT_BOARD}")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# A firmware verziója: ezt mutatja a beállítások oldal és a webes OTA oldal is.
set(PROJECT_VER "0.2.0")

project(Virtual_Terminal_esp)
