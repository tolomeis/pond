cmake_minimum_required(VERSION 3.16)
project(pond_linux LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Target selector: "desktop" (LVGL 9 + SDL2) or future "cardputer-zero" (LVGL 9 + fbdev/evdev)
set(POND_TARGET "desktop" CACHE STRING "Linux build target: desktop or cardputer-zero")

get_filename_component(POND_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

# -----------------------------------------------------------------------------
# 1. Locate AMY Synthesizer (reuses PlatformIO's local checkout if available)
# -----------------------------------------------------------------------------
set(AMY_DIR "" CACHE PATH "Path to AMY Synthesizer source directory")
if(NOT AMY_DIR)
    set(_pio_amy "${POND_ROOT}/.pio/libdeps/m5stack-cardputer/AMY Synthesizer")
    if(EXISTS "${_pio_amy}/src/amy.c")
        set(AMY_DIR "${_pio_amy}")
        message(STATUS "Pond: Using local AMY Synthesizer at ${AMY_DIR}")
    else()
        include(FetchContent)
        message(STATUS "Pond: Fetching AMY Synthesizer from GitHub...")
        FetchContent_Declare(
            amy_synth
            GIT_REPOSITORY https://github.com/shorepine/amy.git
            GIT_TAG        85903797b086025fb06b146ef9d2815eda24d4dc # 1.2.232, keep in sync with platformio.ini
        )
        FetchContent_MakeAvailable(amy_synth)
        set(AMY_DIR "${amy_synth_SOURCE_DIR}")
    endif()
endif()

set(AMY_SOURCES
    "${AMY_DIR}/src/algorithms.c"
    "${AMY_DIR}/src/amy.c"
    "${AMY_DIR}/src/amy_midi.c"
    "${AMY_DIR}/src/api.c"
    "${AMY_DIR}/src/custom.c"
    "${AMY_DIR}/src/cv_trigger.c"
    "${AMY_DIR}/src/delay.c"
    "${AMY_DIR}/src/envelope.c"
    "${AMY_DIR}/src/examples.c"
    "${AMY_DIR}/src/filters.c"
    "${AMY_DIR}/src/instrument.c"
    "${AMY_DIR}/src/interp_partials.c"
    "${AMY_DIR}/src/libminiaudio-audio.c"
    "${AMY_DIR}/src/log2_exp2.c"
    "${AMY_DIR}/src/midi_mappings.c"
    "${AMY_DIR}/src/note_output.c"
    "${AMY_DIR}/src/oscillators.c"
    "${AMY_DIR}/src/parse.c"
    "${AMY_DIR}/src/patches.c"
    "${AMY_DIR}/src/pcm.c"
    "${AMY_DIR}/src/sequencer.c"
    "${AMY_DIR}/src/transfer.c"
)

add_library(amy STATIC ${AMY_SOURCES})
target_include_directories(amy PUBLIC "${AMY_DIR}/src")
# Match Cardputer ADV's exact AMY configuration (128-sample blocks + true 808 Gamma9001 samples)
target_compile_definitions(amy PUBLIC
    BLOCK_SIZE_BITS=7
    GAMMA9001
    AMY_WAVETABLE
)
target_compile_options(amy PRIVATE -O2 -Wno-unused-parameter -Wno-sign-compare -Wno-missing-declarations)
target_link_libraries(amy PUBLIC m pthread dl)

# -----------------------------------------------------------------------------
# 2. Locate / Fetch LVGL 9.2 + SDL2 (shared shell for Desktop & Cardputer Zero)
# -----------------------------------------------------------------------------
if(POND_TARGET STREQUAL "desktop")
    find_package(SDL2 REQUIRED)
endif()

# Use simple `#include "lv_conf.h"` via include dirs (avoids GCC's `-Dlinux=1` expanding `/linux/` in LV_CONF_PATH!)
set(LV_CONF_PATH "" CACHE STRING "" FORCE)
set(LV_CONF_INCLUDE_SIMPLE ON CACHE BOOL "" FORCE)
set(LV_CONF_BUILD_DISABLE_DEMOS ON CACHE BOOL "" FORCE)
set(LV_CONF_BUILD_DISABLE_EXAMPLES ON CACHE BOOL "" FORCE)
set(LV_CONF_BUILD_DISABLE_THORVG_INTERNAL ON CACHE BOOL "" FORCE)

set(LVGL_DIR "" CACHE PATH "Path to LVGL 9.x source directory (optional)")
if(LVGL_DIR AND EXISTS "${LVGL_DIR}/CMakeLists.txt")
    message(STATUS "Pond: Using local LVGL at ${LVGL_DIR}")
    add_subdirectory("${LVGL_DIR}" "${CMAKE_BINARY_DIR}/lvgl")
else()
    include(FetchContent)
    message(STATUS "Pond: Fetching LVGL v9.2.2 from GitHub...")
    FetchContent_Declare(
        lvgl
        GIT_REPOSITORY https://github.com/lvgl/lvgl.git
        GIT_TAG        v9.2.2
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(lvgl)
endif()

target_include_directories(lvgl PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

if(POND_TARGET STREQUAL "desktop")
    target_include_directories(lvgl PUBLIC ${SDL2_INCLUDE_DIRS})
    if(TARGET SDL2::SDL2)
        target_link_libraries(lvgl PUBLIC SDL2::SDL2)
    else()
        target_link_libraries(lvgl PUBLIC ${SDL2_LIBRARIES})
    endif()
endif()

# -----------------------------------------------------------------------------
# 3. Pond Shared Core + Views + Linux Platform Shell
# -----------------------------------------------------------------------------
set(POND_SHARED_SOURCES
    "${POND_ROOT}/src/audio_engine.cpp"
    "${POND_ROOT}/src/daw_actions.cpp"
    "${POND_ROOT}/src/fx_bus.cpp"
    "${POND_ROOT}/src/gui_manager.cpp"
    "${POND_ROOT}/src/input_manager.cpp"
    "${POND_ROOT}/src/midi_manager.cpp"
    "${POND_ROOT}/src/status_led.cpp"
    "${POND_ROOT}/src/native_engines.cpp"
    "${POND_ROOT}/src/params.cpp"
    "${POND_ROOT}/src/sd_storage.cpp"
    "${POND_ROOT}/src/settings.cpp"
    "${POND_ROOT}/src/song_text.cpp"
    "${POND_ROOT}/src/ui_widgets.cpp"
    "${POND_ROOT}/src/views/view_bank.cpp"
    "${POND_ROOT}/src/views/view_drum.cpp"
    "${POND_ROOT}/src/views/view_menu.cpp"
    "${POND_ROOT}/src/views/view_mix.cpp"
    "${POND_ROOT}/src/views/view_play.cpp"
    "${POND_ROOT}/src/views/view_registry.cpp"
    "${POND_ROOT}/src/views/view_seq.cpp"
    "${POND_ROOT}/src/views/view_synth.cpp"
)

add_executable(pond-desktop
    ${POND_SHARED_SOURCES}
    "${CMAKE_CURRENT_SOURCE_DIR}/src/main_linux.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/platform_linux.cpp"
)

target_include_directories(pond-desktop PRIVATE
    "${POND_ROOT}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_compile_definitions(pond-desktop PRIVATE
    POND_PLATFORM_LINUX=1
    $<$<STREQUAL:${POND_TARGET},cardputer-zero>:POND_TARGET_ZERO=1>
)

target_compile_options(pond-desktop PRIVATE -O2 -Wall -Wextra -Wno-unused-parameter)

target_link_libraries(pond-desktop PRIVATE
    amy
    lvgl
    pthread
    dl
    m
)

# -----------------------------------------------------------------------------
# 4. Pictures for the docs (built only by linux/scripts/make_images.sh)
# -----------------------------------------------------------------------------
add_executable(pond-images EXCLUDE_FROM_ALL
    ${POND_SHARED_SOURCES}
    "${CMAKE_CURRENT_SOURCE_DIR}/src/make_images.cpp"
)
target_include_directories(pond-images PRIVATE
    "${POND_ROOT}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_compile_definitions(pond-images PRIVATE POND_PLATFORM_LINUX=1)
target_compile_options(pond-images PRIVATE -O2)
target_link_libraries(pond-images PRIVATE amy pthread dl m)
