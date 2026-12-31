idf_component_register(SRCS "mp_bus.c" "mp_card.c" "mp_sd.c" "mp_touch.c" "mp_panel.c"
    "mp_backlight.c" "mp_button.c" "mp_camera.c" "mp_uart.c" "mp_codec.c"
    INCLUDE_DIRS "include" REQUIRES esp_event sdmmc esp_lcd
    PRIV_REQUIRES esp_board_manager espressif__esp_video espressif__esp_codec_dev espressif__button espressif__esp_lcd_touch
    esp_driver_gpio esp_driver_i2c esp_driver_spi esp_driver_sdmmc esp_driver_sdspi esp_driver_uart esp_driver_ledc fatfs)
if(MP_BOARD_HIL)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MP_BOARD_HIL=1)
endif()
