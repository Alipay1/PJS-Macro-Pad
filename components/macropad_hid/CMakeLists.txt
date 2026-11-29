idf_component_register(
    SRCS "mp_hid.c" "mp_usb_audio.c"
    INCLUDE_DIRS "include"
    REQUIRES macropad_config espressif__esp_tinyusb espressif__tinyusb
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
if(MP_HIL_KEY_CAPTURE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MP_HIL_KEY_CAPTURE=1)
endif()
