#!/usr/bin/env bash
# Firmware fordítás egy chip revízióra + egyben flashelhető (_full) bin készítése.
#   tools/ci_build.sh rev3   (ESP32-P4 rev3.x – az újabb lapok)
#   tools/ci_build.sh rev1   (ESP32-P4 rev1.x – a régebbi lapok)
#   tools/ci_build.sh jc8012 (Guition JC8012P4A1 10,1", rev3.x, 16 MB flash)
set -euo pipefail

REV="${1:-rev3}"
BUILD_DIR="build_${REV}"
DEFAULTS="sdkconfig.defaults"
BOARD="waveshare_7b"
if [ "${REV}" = "rev1" ]; then
  DEFAULTS="sdkconfig.defaults;config/rev1.defaults"
fi
if [ "${REV}" = "jc8012" ]; then
  DEFAULTS="sdkconfig.defaults;config/jc8012.defaults"
  BOARD="jc8012"
fi

if ! idf.py -B "${BUILD_DIR}" -D SDKCONFIG="${BUILD_DIR}/sdkconfig" -D SDKCONFIG_DEFAULTS="${DEFAULTS}" -D VT_BOARD="${BOARD}" build; then
  # Az összes fordítási hiba kilistázása egyszerre (nem csak az elsőé)
  echo "===== Minden hiba ====="
  ninja -C "${BUILD_DIR}" -k 0 2>&1 | grep -E "error:|undefined reference|FAILED:" || true
  exit 1
fi

VERSION=$(cat "${BUILD_DIR}/project_description.json" | python3 -c "import json,sys; print(json.load(sys.stdin)['project_version'])")
OUT="out"
mkdir -p "${OUT}"

# App bin: ezt kell OTA-val (weboldalon) feltölteni
cp "${BUILD_DIR}/Virtual_Terminal_esp.bin" "${OUT}/vt_${VERSION}_${REV}_ota.bin"

# Teljes bin (bootloader + partíciós tábla + app): első feltöltéshez kábelen, 0x0 címre
(cd "${BUILD_DIR}" && python3 -m esptool --chip esp32p4 merge_bin -o "../${OUT}/vt_${VERSION}_${REV}_full.bin" @flash_args)

# Összeomlás-cím visszafejtés: ha a tools/crash_addresses.txt nem üres, a címekhez tartozó
# függvény/sor kiírása a naplóba (a soros konzol "Backtrace"/regiszter címeiből)
if [ -s tools/crash_addresses.txt ]; then
  echo "===== Összeomlás címek (${REV}) ====="
  riscv32-esp-elf-addr2line -pfiaC -e "${BUILD_DIR}/Virtual_Terminal_esp.elf" $(cat tools/crash_addresses.txt) || true
fi

ls -la "${OUT}"
