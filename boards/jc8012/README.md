# Guition JC8012P4A1 (10,1") lap

- `vt_board/`: kijelző (JD9365, 2 sávos MIPI-DSI, LVGL szoftveres forgatással fekvő 1280x800-ra),
  GSL3680 érintés, háttérvilágítás, ES8311 hang, CAN lábak (külső SN65HVD230: TX GPIO46, RX GPIO45,
  az EXTEND1 FPC bővítő 4. és 3. tűje).
- `esp_codec_dev/`: az Espressif esp_codec_dev 1.3.4 (Apache-2.0) helyi másolata (a ZL38063 nélkül).
- A panel kezdő parancsai (`jd9365_init.h`) és az érintés firmware (`gsl3680_fw.h`) a gyártó adatai,
  a forrásuk a fájlok elején.

Fordítás: `tools/ci_build.sh jc8012` (16 MB flash, `partitions_jc8012.csv`, `config/jc8012.defaults`).
