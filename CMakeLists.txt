cmake_minimum_required(VERSION 3.16)

set(pocketjs_components "${CMAKE_CURRENT_LIST_DIR}/components/pocketjs")
set(EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/../components/gc4023"
    "${CMAKE_CURRENT_LIST_DIR}/../components/p4_wireless"
)

# The PocketJS guest UI links the archive in
# components/pocketjs/pocket_runtime/lib/esp32p4/libpocket_idf_runtime.a.
# Rebuild it with the pinned Rust toolchain as described in
# components/pocketjs/README.md; the native services build without it when
# this option is OFF.
option(MACROPAD_ENABLE_POCKETJS "Link the PocketJS guest UI" ON)
option(MP_BOARD_HIL "Enable allowlisted UART board resource tests" OFF)
option(MP_HIL_KEY_CAPTURE "Expose HID reports to a CLI receiver, not the OS keyboard" OFF)
if(MP_HIL_KEY_CAPTURE AND NOT MP_BOARD_HIL)
    message(FATAL_ERROR "MP_HIL_KEY_CAPTURE requires MP_BOARD_HIL")
endif()
option(MP_HIL_SETTINGS "Enable UART settings actions" OFF)
option(MP_WIRELESS_HIL "Enable local UART radio startup tests and one-shot faults" OFF)
option(MP_READER_DIAGNOSTICS "Trace SD/MSC and sample FAT32 metadata on UART" OFF)
if(MACROPAD_ENABLE_POCKETJS)
    list(APPEND EXTRA_COMPONENT_DIRS
        "${pocketjs_components}/pocket_runtime"
        "${pocketjs_components}/pocket_guest_quickjs"
        "${pocketjs_components}/pocket_display_esp_dpi"
        "${pocketjs_components}/pocket_runner"
    )
endif()

set(SDKCONFIG_DEFAULTS "sdkconfig.defaults;components/gen_bmgr_codes/board_manager.defaults")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(pjs_macro_pad)

# ESP-IDF's ffconf.h hardcodes exFAT rather than exposing a Kconfig option.
# Generate from the active SDK and force-include it for FatFs and its users:
# FF_FS_EXFAT changes types and struct layouts in ff.h, not just library code.
if(NOT (CONFIG_FATFS_LFN_HEAP OR CONFIG_FATFS_LFN_STACK))
    message(FATAL_ERROR "exFAT requires FatFs long filename support")
endif()
idf_component_get_property(fatfs_dir fatfs COMPONENT_DIR)
idf_component_get_property(fatfs_lib fatfs COMPONENT_LIB)
set(fatfs_sdk_conf "${fatfs_dir}/src/ffconf.h")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${fatfs_sdk_conf}")
file(READ "${fatfs_sdk_conf}" fatfs_conf)
set(fatfs_exfat_define "\n#define[ \t]+FF_FS_EXFAT[ \t]+[01][ \t]*\n")
if(NOT fatfs_conf MATCHES "${fatfs_exfat_define}")
    message(FATAL_ERROR "Cannot configure exFAT: unexpected FF_FS_EXFAT in ${fatfs_sdk_conf}")
endif()
string(REGEX REPLACE "${fatfs_exfat_define}" "\n#define FF_FS_EXFAT 1\n" fatfs_conf "${fatfs_conf}")
# The exFAT directory code also evaluates FF_USE_LABEL as a C expression.
# Make the SDK's undefined Kconfig value explicit when labels are disabled.
string(APPEND fatfs_conf "\n#ifndef CONFIG_FATFS_USE_LABEL\n#undef FF_USE_LABEL\n#define FF_USE_LABEL 0\n#endif\n")
set(fatfs_exfat_conf "${CMAKE_CURRENT_BINARY_DIR}/ffconf_exfat.h")
# ff.h normally includes ffconf.h inside extern "C".
file(GENERATE OUTPUT "${fatfs_exfat_conf}" CONTENT
    "#ifdef __cplusplus\nextern \"C\" {\n#endif\n${fatfs_conf}\n#ifdef __cplusplus\n}\n#endif\n"
)
target_compile_options(${fatfs_lib} PUBLIC
    "$<$<COMPILE_LANGUAGE:C,CXX>:SHELL:-include \"${fatfs_exfat_conf}\">"
)

# The codec delivers 240 frames per DMA completion, not one USB packet at a
# time. Keep 16 ms of mono PCM (three 5 ms bursts plus headroom) in the IN
# FIFO. Only the software buffer grows; the FS/HS packet limits stay 98/14.
idf_component_get_property(tusb espressif__tinyusb COMPONENT_LIB)
target_compile_definitions(${tusb} PUBLIC
    CFG_TUD_AUDIO=1
    CFG_TUD_AUDIO_ENABLE_EP_IN=1
    CFG_TUD_AUDIO_EP_IN_FLOW_CONTROL=1
    CFG_TUD_AUDIO_FUNC_1_EP_IN_SZ_MAX=98
    CFG_TUD_AUDIO_FUNC_1_EP_IN_SW_BUF_SZ=1536
)

if(MP_READER_DIAGNOSTICS)
    # The shipping sdkconfig compiles out DEBUG. Include it only in the
    # storage components; the application selects individual tags at runtime.
    foreach(component IN ITEMS esp_driver_sdspi fatfs espressif__esp_tinyusb)
        idf_component_get_property(lib ${component} COMPONENT_LIB)
        target_compile_definitions(${lib} PRIVATE LOG_LOCAL_LEVEL=ESP_LOG_DEBUG)
    endforeach()
    idf_component_get_property(sd sdmmc COMPONENT_LIB)
    target_compile_definitions(${sd} PRIVATE LOG_LOCAL_LEVEL=ESP_LOG_VERBOSE)
    # Trace SCSI command/status without dumping every USB endpoint/IRQ.
    if(CONFIG_TINYUSB_DEBUG_LEVEL LESS 1)
        message(FATAL_ERROR "MP_READER_DIAGNOSTICS requires CONFIG_TINYUSB_DEBUG_LEVEL >= 1")
    endif()
    target_compile_definitions(${tusb} PRIVATE CFG_TUD_MSC_LOG_LEVEL=1)
endif()
