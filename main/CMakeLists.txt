idf_component_register(
    SRCS
        "main.c"
        "services/mp_runtime_resources.c"
        "mp_aic.c"
        "mp_ble.c"
        "mp_bridge.c"
        "mp_audio.c"
        "mp_boot.c"
        "mp_boot_paint.c"
        "mp_display.c"
        "mp_drawer_paint.c"
        "mp_font.c"
        "mp_input.c"
        "mp_dump.c"
        "mp_wheel_trace.c"
        "mp_profile_landscape.c"
        "mp_profile_portrait.c"
        "mp_system.c"
        "mp_ui.c"
        "mp_wifi.c"
    EMBED_FILES "assets/boot_art.bin" "assets/deck_font.bin"
    EMBED_TXTFILES "default_macropad.yaml"
    INCLUDE_DIRS "."
    REQUIRES
        macropad_board
        esp_board_manager
        p4_wireless
        esp_wifi
        esp_netif
        esp_event
        nvs_flash
        bt
        esp_hid
        driver
        fatfs
        esp_timer
        esp_driver_uart
        mbedtls
        esp_driver_dma
        esp_driver_ppa
        esp_driver_ledc
        sdmmc
        espressif__esp_tinyusb
        espressif__tinyusb
        macropad_config
        macropad_image
        macropad_hid
        espressif__quickjs-ng
        pocket_runtime
        pocket_guest_quickjs
        pocket_display_esp_dpi
        pocket_runner
)

set(macropad_ui "${CMAKE_CURRENT_LIST_DIR}/../ui/dist")

pocketjs_embed_bundle(
    TARGET ${COMPONENT_LIB}
    DEFLATE
    NAME macropad_landscape
    BUNDLE "${macropad_ui}/macropad-landscape.pkb"
    PROFILE_EXPORT_DIR "${macropad_ui}/landscape-profile"
)

pocketjs_embed_bundle(
    TARGET ${COMPONENT_LIB}
    DEFLATE
    NAME macropad_portrait
    BUNDLE "${macropad_ui}/macropad-portrait.pkb"
    PROFILE_EXPORT_DIR "${macropad_ui}/portrait-profile"
)

# Opt-in hardware acceptance build only; shipping firmware has read-only UART screenshots.
if(MP_HIL_SETTINGS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MP_HIL_SETTINGS=1)
endif()

if(MP_WIRELESS_HIL)
    target_sources(${COMPONENT_LIB} PRIVATE mp_wireless_hil.c mp_wireless_probe.c)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=sdmmc_card_init,--wrap=sdmmc_io_get_cis_data")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MP_WIRELESS_HIL=1)
endif()

if(MP_READER_DIAGNOSTICS)
    target_sources(${COMPONENT_LIB} PRIVATE mp_reader_diag.c)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MP_READER_DIAGNOSTICS=1)
endif()

if(MP_BOARD_HIL)
    target_sources(${COMPONENT_LIB} PRIVATE services/mp_board_hil.c)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MP_BOARD_HIL=1)
endif()

if(MP_HIL_KEY_CAPTURE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MP_HIL_KEY_CAPTURE=1)
endif()
