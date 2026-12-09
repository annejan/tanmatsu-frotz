# Frotz 2.55 (the submodule in frotz/, unchanged): the Z-machine core in
# src/common, with a front end for the badge in port/: the text screen, the
# keyboard, the list of stories, and the SD log and crash record shared
# with the other Tanmatsu ports.

set(FROTZ ${CMAKE_CURRENT_LIST_DIR}/frotz/src)
if(NOT EXISTS ${FROTZ}/common/frotz.h)
    message(FATAL_ERROR "Frotz is missing. Run: git submodule update --init")
endif()

file(GLOB core_srcs ${FROTZ}/common/*.c ${FROTZ}/blorb/blorblib.c)
set(port_srcs
    port/crashlog.c
    port/picker.c
    port/sdlog.c
    port/tm_blorb.c
    port/tm_font3.c
    port/tm_pictures.c
    port/tm_sound.c
    port/tm_v6.c
    port/audio_out.c
    port/stb_vorbis.c
    port/terminal_font.c
    port/tm_input.c
    port/tm_os.c
    port/tm_screen.c
)

idf_component_register(
    SRCS ${port_srcs} ${core_srcs}
    INCLUDE_DIRS port
    PRIV_INCLUDE_DIRS ${FROTZ}/common ${FROTZ}/blorb port/gen
    REQUIRES badge-bsp pax-gfx
    PRIV_REQUIRES esp_system nvs_flash bootloader_support esp_driver_i2s
)

# Unicode characters (zchar is 16 bits).
target_compile_definitions(${COMPONENT_LIB} PRIVATE USE_UTF8)
target_compile_options(${COMPONENT_LIB} PRIVATE
    -include ${CMAKE_CURRENT_LIST_DIR}/port/frotz_prefix.h -O2
    # Names and lines are cut to fit on purpose.
    -Wno-format-truncation)
# Frotz's own code: its warnings are upstream's business.
set_property(SOURCE ${core_srcs} APPEND PROPERTY COMPILE_OPTIONS -w)
# stb_vorbis is a copy of someone else's file: no warnings.
set_property(SOURCE port/stb_vorbis.c APPEND PROPERTY COMPILE_OPTIONS -w)

if(NOT FROTZ_RELEASE)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler")
endif()
