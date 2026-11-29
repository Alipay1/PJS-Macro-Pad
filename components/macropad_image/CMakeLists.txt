idf_component_register(
    SRCS "mp_image.c" "stb_image_impl.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "."
    REQUIRES macropad_config
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
