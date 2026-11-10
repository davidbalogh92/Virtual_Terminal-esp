idf_component_register(
  SRCS
    main.cpp
    app_settings_esp.cpp
    board_esp.cpp
    board_bsp.c
    font_data_esp.cpp
    heap_diag_esp.c
    isobus_task.cpp
    net_esp.c
    ui_aux.cpp
    ui_input.cpp
    ui_shell.cpp
    vt_fonts.cpp
    vt_renderer.cpp
    vt_server.cpp
    vt_server_aux.cpp
    vt_aux.cpp
    audio_esp.c
    sdlog_esp.c
    vt_storage.cpp
    vt_text.cpp
  INCLUDE_DIRS "."
  EMBED_FILES
    fonts/DejaVuSans.ttf
    fonts/DejaVuSans-Bold.ttf
    fonts/DejaVuSansMono.ttf
    fonts/DejaVuSansMono-Bold.ttf
    assets/splash.rgb565
  REQUIRES agisostack
  PRIV_REQUIRES
    app_update
    esp_event
    esp_http_server
    esp_netif
    esp_timer
    esp_wifi
    esp_driver_sdmmc
    sdmmc
    fatfs
    nvs_flash
    wear_levelling)

# Figyelmeztetések maradnak, de nem állítják meg a fordítást.
# (Az IDF -Werror=all kapcsolója miatt a -Wno-error önmagában nem elég.)
target_compile_options(${COMPONENT_LIB} PRIVATE
  -Wno-error
  -Wno-format-truncation
  -Wno-stringop-truncation
  -Wno-error=format
  -Wno-error=maybe-uninitialized
  -Wno-error=uninitialized
  -Wno-error=missing-field-initializers
  -Wno-error=unused-but-set-variable
  -Wno-error=address
  -Wno-error=restrict
  -Wno-error=switch
  -Wno-error=parentheses
  -Wno-error=sign-compare)

# FreeRTOS mutexek létrehozásának átirányítása a PSRAM-ba (heap_diag_esp.c)
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=xQueueCreateMutex" "-Wl,--wrap=vQueueDelete")
