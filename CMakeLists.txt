# ----------------------------------------------------------------------------
# General settings/includes
# ----------------------------------------------------------------------------
cmake_minimum_required(VERSION 3.16)
if (NOT FREERTOS_KERNEL_PATH AND NOT DEFINED ENV{FREERTOS_KERNEL_PATH})
        message(FATAL_ERROR "Missing FreeRTOS kernel source path. Set by declaring environment variable FREERTOS_KERNEL_PATH or add -DFREERTOS_KERNEL_PATH=<path> to the cmake call")
endif()

if (NOT PICO_BOARD)
        message("No board set, defaulting to pico2_w")
        set(PICO_BOARD pico2_w)
endif()

include(pico_sdk_import.cmake)
include(pico_extras_import_optional.cmake)
include(FreeRTOS_Kernel_import.cmake)
include(cmake/html_pages_library.cmake)
include(cmake/sounds_library.cmake)

add_compile_options(-Wall)

project(musicbox C CXX ASM)

pico_sdk_init()

set(CMAKE_BUILD_TYPE "MinSizeRel")

if (NOT PICO_CYW43_SUPPORTED)
        message(FATAL_ERROR "Pico w not supported by your sdk. Make sure to have PICO_CYW43_SUPPORTED set by your sdk installation")
endif()


# ----------------------------------------------------------------------------
# Sounds
# ----------------------------------------------------------------------------
set(MUSIC_FILE ${CMAKE_CURRENT_SOURCE_DIR}/sounds/river_flows_in_you_single.mp3 CACHE FILEPATH "mp3 file embedded as music")
message("Embedding music file: ${MUSIC_FILE}")
add_sounds_library(NAME musicbox-sounds SOURCES
        music=${MUSIC_FILE}
)


# ----------------------------------------------------------------------------
# Executable
# ----------------------------------------------------------------------------
add_executable(musicbox
        src/main.cpp
        src/log_storage.cpp
)
set_property(TARGET musicbox PROPERTY CXX_STANDARD 23)
target_include_directories(musicbox PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/external/minimp3
)
target_link_libraries(musicbox
        pico_stdlib
        pico_mbedtls
        hardware_flash
        hardware_pwm
        hardware_dma
        pico_cyw43_arch_lwip_sys_freertos
        pico_btstack_cyw43
        pico_btstack_classic
        pico_btstack_sbc_decoder
        FreeRTOS-Kernel-Heap4 # FreeRTOS kernel and dynamic heap
        musicbox-sounds
)
pico_add_extra_outputs(musicbox)
pico_enable_stdio_usb(musicbox 1)
pico_enable_stdio_uart(musicbox 0)

