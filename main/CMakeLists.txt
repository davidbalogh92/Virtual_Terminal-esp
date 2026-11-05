idf_component_register(
  SRCS
    main.cpp
    app_settings_esp.cpp
    board_esp.cpp
    board_bsp.c
    font_data_esp.cpp
    isobus_task.cpp
    net_esp.c
    ui_input.cpp
    ui_shell.cpp
    vt_fonts.cpp
    vt_renderer.cpp
    vt_server.cpp
    vt_storage.cpp
    vt_text.cpp
  INCLUDE_DIRS "."
  EMBED_FILES
    fonts/DejaVuSans.ttf
    fonts/DejaVuSans-Bold.ttf
    fonts/DejaVuSansMono.ttf
    fonts/DejaVuSansMono-Bold.ttf
  REQUIRES agisostack
  PRIV_REQUIRES
    app_update
    esp_event
    esp_http_server
    esp_netif
    esp_timer
    esp_wifi
    esp_driver_sdmmc
    fatfs
    nvs_flash
    wear_levelling)

# Figyelmeztetések maradnak, de nem állítják meg a fordítást
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error)
