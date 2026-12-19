# Lap: Guition JC8012P4A1 (10,1", JD9365 MIPI-DSI 800x1280, GSL3680 érintés, ES8311)
idf_component_register(
  SRCS vt_board.c gsl3680.c
  INCLUDE_DIRS "../../common/include"
  REQUIRES esp_codec_dev
  PRIV_REQUIRES esp_lcd esp_driver_ppa esp_driver_gpio esp_driver_i2c esp_driver_i2s esp_driver_ledc esp_timer esp_mm nvs_flash)

# A main és a többi komponens ebből tudja, melyik lapra fordítunk (képernyőméret, elrendezés)
target_compile_definitions(${COMPONENT_LIB} PUBLIC VT_BOARD_JC8012=1)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error)
