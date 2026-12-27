cmake_minimum_required(VERSION 3.16)
project(pond_linux LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Target selector: "desktop" (LVGL 9 + SDL2) or future "cardputer-zero" (LVGL 9 + fbdev/evdev)
set(POND_TARGET "desktop" CACHE STRING "Linux build target: desktop or cardputer-zero")

include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/pond_core.cmake") # AMY and the shared sources

# -----------------------------------------------------------------------------
# 1. Locate / Fetch LVGL 9.2 + SDL2 (shared shell for Desktop & Cardputer Zero)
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
# 2. Pond Shared Core + Views + Linux Platform Shell
# -----------------------------------------------------------------------------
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
# 3. Pictures for the docs (built only by linux/scripts/make_images.sh)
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
