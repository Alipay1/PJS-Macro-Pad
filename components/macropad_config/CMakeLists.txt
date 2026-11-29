set(srcs "mp_yaml.c" "mp_layout.c" "mp_keynames.c" "mp_keyboard.c" "mp_config.c" "mp_config_store.c" "mp_profiles_store.c")

idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "include"
    REQUIRES macropad_board
    PRIV_REQUIRES esp_partition esp_rom
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
