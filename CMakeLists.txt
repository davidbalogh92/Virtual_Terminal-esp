cmake_minimum_required(VERSION 3.16)

# ISOBUS Virtual Terminal (VT szerver) a Waveshare ESP32-P4-WIFI6-Touch-LCD-7B lapra.
# Build: idf.py build  (ESP-IDF v5.5)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# A firmware verziója: ezt mutatja a beállítások oldal és a webes OTA oldal is.
set(PROJECT_VER "0.1.0")

project(Virtual_Terminal_esp)
