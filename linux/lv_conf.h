/**
 * @file lv_conf.h
 * @brief Minimal LVGL 9.x configuration for Pond Linux (Desktop SDL2 & future Cardputer Zero).
 */

#if 1 /* Enable content */

#ifndef LV_CONF_H
#define LV_CONF_H

/*====================
   COLOR SETTINGS
 *====================*/

/* 16-bit RGB565 matches PondCanvas natively with zero pixel conversion. */
#define LV_COLOR_DEPTH 16

/*=========================
   STDLIB WRAPPER SETTINGS
 *=========================*/

#define LV_USE_STDLIB_MALLOC    LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING    LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF   LV_STDLIB_CLIB

#define LV_STDINT_INCLUDE       <stdint.h>
#define LV_STDDEF_INCLUDE       <stddef.h>
#define LV_STDBOOL_INCLUDE      <stdbool.h>
#define LV_INTTYPES_INCLUDE     <inttypes.h>
#define LV_LIMITS_INCLUDE       <limits.h>
#define LV_STDARG_INCLUDE       <stdarg.h>

/*====================
   HAL SETTINGS
 *====================*/

#define LV_DEF_REFR_PERIOD  16      /* ~60 Hz display refresh ceiling */
#define LV_DPI_DEF          130

/*=================
 * OPERATING SYSTEM
 *=================*/
#define LV_USE_OS   LV_OS_NONE

/*========================
 * RENDERING CONFIGURATION
 *========================*/
#define LV_DRAW_BUF_STRIDE_ALIGN    1
#define LV_DRAW_BUF_ALIGN           4
#define LV_DRAW_LAYER_SIMPLE_BUF_SIZE (24 * 1024)

#define LV_USE_DRAW_SW 1
#if LV_USE_DRAW_SW == 1
    #define LV_DRAW_SW_SUPPORT_RGB565       1
    #define LV_DRAW_SW_SUPPORT_RGB565A8     0
    #define LV_DRAW_SW_SUPPORT_RGB888       1
    #define LV_DRAW_SW_SUPPORT_XRGB8888     1
    #define LV_DRAW_SW_SUPPORT_ARGB8888     1
    #define LV_DRAW_SW_SUPPORT_L8           0
    #define LV_DRAW_SW_SUPPORT_AL88         0
    #define LV_DRAW_SW_SUPPORT_A8           0
    #define LV_DRAW_SW_SUPPORT_I1           0
    #define LV_DRAW_SW_DRAW_UNIT_CNT        1
    #define LV_DRAW_SW_COMPLEX              1
    #define LV_DRAW_SW_SHADOW_CACHE_SIZE    0
    #define LV_DRAW_SW_CIRCLE_CACHE_SIZE    4
#endif

/*=============
 * FEATURE CONFIGURATION
 *=============*/
#define LV_USE_LOG 0
#define LV_USE_ASSERT_NULL          1
#define LV_USE_ASSERT_MALLOC        1
#define LV_USE_ASSERT_STYLE         0
#define LV_USE_ASSERT_MEM_INTEGRITY 0
#define LV_USE_ASSERT_OBJ           0

/*==================
 *   FONT USAGE
 *==================*/
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_DEFAULT &lv_font_montserrat_14

/*==================
 *  WIDGETS & LAYOUTS
 *==================*/
#define LV_USE_CANVAS 1
#define LV_USE_IMAGE  1
#define LV_USE_LABEL  1
#define LV_USE_ARC    1
#define LV_USE_BAR    1
#define LV_USE_BUTTON 1
#define LV_USE_SLIDER 1
#define LV_USE_FLEX   1
#define LV_USE_GRID   1
#define LV_USE_THEME_DEFAULT 1
#define LV_USE_THEME_SIMPLE  1

/*==================
 *  DRIVERS
 *==================*/
#ifdef POND_TARGET_ZERO
    #define LV_USE_SDL          0
    #define LV_USE_LINUX_FBDEV  1
    #define LV_USE_EVDEV        1
#else
    #define LV_USE_SDL              1
    #define LV_SDL_INCLUDE_PATH     <SDL2/SDL.h>
    #define LV_SDL_RENDER_MODE      LV_DISPLAY_RENDER_MODE_FULL
    #define LV_SDL_BUF_COUNT        1
    #define LV_SDL_ACCELERATED      0   /* Software SDL renderer: avoids X11/OpenGL viewport bugs */
    #define LV_SDL_FULLSCREEN       0
    #define LV_SDL_DIRECT_EXIT      0   /* Let Pond shut down miniaudio/AMY cleanly on window close */
    #define LV_SDL_MOUSEWHEEL_MODE  LV_SDL_MOUSEWHEEL_MODE_ENCODER
#endif

/*==================
 *  EXAMPLES / DEMOS
 *==================*/
#define LV_BUILD_EXAMPLES 0

#endif /* LV_CONF_H */
#endif /* Enable content */
