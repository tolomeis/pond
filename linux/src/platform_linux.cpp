/**
 * @file platform_linux.cpp
 * @brief Linux Desktop (LVGL 9 + SDL2) implementation of `platform_hal.h`.
 *
 * Architecture:
 *   - LVGL 9 owns the display (`lv_sdl_window_create` at exact integer-scaled desktop size
 *     `SCREEN_W * scale` x `SCREEN_H * scale`, zoom=1) and hosts a single full-screen
 *     `lv_canvas` (`LV_COLOR_FORMAT_RGB565`, `LV_OPA_COVER`).
 *   - Blitting `PondCanvas` (`240x135`) with integer nearest-neighbor scaling + brightness
 *     takes < 0.1 ms, stays razor-sharp on every X11/Wayland compositor, and avoids all
 *     `lv_sdl_window_set_zoom` + OpenGL viewport mismatch bugs.
 *   - SDL2's `SDL_GetKeyboardState()` provides full polyphonic key-hold and physical
 *     unshifted scancodes matching Cardputer ADV's keyboard behavior 1:1.
 */

#ifdef POND_PLATFORM_LINUX

#include "platform_hal.h"
#include "daw_types.h"

#include <SDL2/SDL.h>
#include <lvgl.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace pond {
namespace platform {

namespace {

using SteadyClock = std::chrono::steady_clock;
const SteadyClock::time_point gBootTime = SteadyClock::now();

lv_display_t* gDisp = nullptr;
lv_obj_t* gLvCanvas = nullptr;
int gScale = 3;
uint8_t gBrightness = 255;
PondCanvas* gLastCanvas = nullptr;
std::vector<uint16_t> gScaledFb;
bool gQuitRequested = false;
bool gVerbose = false;

void setVerbose(bool v) { gVerbose = v; }
bool isVerbose() { return gVerbose; }

int parseDesktopZoom() {
    const char* env = getenv("POND_SCALE");
    if (env && env[0] != '\0') {
        int v = atoi(env);
        if (v >= 1 && v <= 8) return v;
    }
    return 3; // Crisp 720x405 window for 240x135 (Cardputer ADV 1:1 pixel ratio)
}

inline uint16_t dimRgb565(uint16_t px, uint8_t bright) {
    if (bright >= 250 || px == 0) return px;
    // Scale brightness smoothly over [110..255] so Cardputer default (200) looks vibrant on desktop
    uint32_t scale = 110U + (static_cast<uint32_t>(bright) * 145U) / 255U;
    uint32_t r = (((px >> 11) & 0x1FU) * scale) >> 8;
    uint32_t g = (((px >> 5)  & 0x3FU) * scale) >> 8;
    uint32_t b = ((px & 0x1FU)         * scale) >> 8;
    return static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

void blitRowsToLvCanvas(const PondCanvas& canvas, int yStart, int yEnd) {
    if (!gLvCanvas || gScaledFb.empty()) return;
    const int srcW = canvas.width();
    const int srcH = canvas.height();
    if (yStart < 0) yStart = 0;
    if (yEnd > srcH) yEnd = srcH;
    if (yStart >= yEnd) return;

    const int s = gScale;
    const int dstW = srcW * s;
    const uint16_t* src = canvas.data();
    uint16_t* dst = gScaledFb.data();

    for (int y = yStart; y < yEnd; ++y) {
        const uint16_t* srcRow = src + y * srcW;
        uint16_t* firstDstRow = dst + (y * s) * dstW;
        for (int x = 0; x < srcW; ++x) {
            uint16_t c = dimRgb565(srcRow[x], gBrightness);
            uint16_t* p = firstDstRow + x * s;
            for (int dx = 0; dx < s; ++dx) {
                p[dx] = c;
            }
        }
        const size_t rowBytes = static_cast<size_t>(dstW) * sizeof(uint16_t);
        for (int dy = 1; dy < s; ++dy) {
            memcpy(firstDstRow + dy * dstW, firstDstRow, rowBytes);
        }
    }
}

} // namespace

/** @brief Enables verbose diagnostic logging on Linux. */
void linuxSetVerbose(bool v) { setVerbose(v); }

/** @brief Returns true once the user closes the SDL window (used by `main_linux.cpp`). */
bool linuxShouldQuit() {
    return gQuitRequested || (gDisp != nullptr && lv_display_get_next(nullptr) == nullptr);
}

/** @brief Pumps LVGL's timer/event handler (which also drains SDL2 events). */
void linuxTickUi() {
    if (gDisp == nullptr) return;
    lv_timer_handler();
    if (lv_display_get_next(nullptr) == nullptr) {
        gQuitRequested = true;
    }
}

uint32_t nowMs() {
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        SteadyClock::now() - gBootTime);
    return static_cast<uint32_t>(elapsed.count());
}

uint32_t nowUs() {
    auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
        SteadyClock::now() - gBootTime);
    return static_cast<uint32_t>(elapsed.count());
}

uint32_t freeHeapBytes() {
    // Report available system RAM (clamped to uint32_t) for MENU diagnostics
    FILE* f = fopen("/proc/meminfo", "r");
    if (!f) return 0;
    char line[128];
    uint64_t availKb = 0;
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "MemAvailable: %llu kB",
                   reinterpret_cast<unsigned long long*>(&availKb)) == 1) {
            break;
        }
    }
    fclose(f);
    uint64_t bytes = availKb * 1024ULL;
    if (bytes > 0xFFFFFFFFULL) bytes = 0xFFFFFFFFULL;
    return static_cast<uint32_t>(bytes);
}

void initDisplay(uint8_t brightness) {
    if (gDisp != nullptr) {
        setDisplayBrightness(brightness);
        return;
    }

    gScale = parseDesktopZoom();
    gBrightness = brightness;
    const int winW = SCREEN_W * gScale;
    const int winH = SCREEN_H * gScale;

    lv_init();
    lv_tick_set_cb(nowMs);

    // Create LVGL SDL window directly at the final scaled pixel dimensions (zoom = 1)
    gDisp = lv_sdl_window_create(winW, winH);
    if (!gDisp) {
        fprintf(stderr, "[Pond] LVGL: failed to create SDL window\n");
        gQuitRequested = true;
        return;
    }

    lv_sdl_window_set_title(gDisp, "Pond DAW (Desktop / LVGL 9)");
    lv_sdl_window_set_resizeable(gDisp, false);

    if (isVerbose()) {
        auto* ren = static_cast<SDL_Renderer*>(lv_sdl_window_get_renderer(gDisp));
        SDL_RendererInfo info = {};
        if (ren) SDL_GetRendererInfo(ren, &info);
        int rw = 0, rh = 0;
        if (ren) SDL_GetRendererOutputSize(ren, &rw, &rh);
        fprintf(stderr, "[Pond] SDL video=%s renderer=%s output=%dx%d scale=%d\n",
                SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "null",
                info.name ? info.name : "null", rw, rh, gScale);
    }

    // Pure black LVGL root screen with zero padding/borders
    lv_obj_t* scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(scr, 0, 0);
    lv_obj_set_style_border_width(scr, 0, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    // Allocate scaled RGB565 backing buffer and attach it directly to the LVGL canvas
    gScaledFb.assign(static_cast<size_t>(winW * winH), 0x0000U);

    gLvCanvas = lv_canvas_create(scr);
    lv_obj_set_pos(gLvCanvas, 0, 0);
    lv_obj_set_size(gLvCanvas, winW, winH);
    lv_obj_set_style_pad_all(gLvCanvas, 0, 0);
    lv_obj_set_style_border_width(gLvCanvas, 0, 0);
    lv_obj_set_style_opa(gLvCanvas, LV_OPA_COVER, 0);
    lv_canvas_set_buffer(gLvCanvas, gScaledFb.data(), winW, winH, LV_COLOR_FORMAT_RGB565);

    lv_refr_now(gDisp);
}

void setDisplayBrightness(uint8_t brightness) {
    gBrightness = brightness;
    if (gLastCanvas) {
        presentFull(*gLastCanvas);
    }
}

void setLed(uint8_t, uint8_t, uint8_t) {}

void presentFull(PondCanvas& canvas) {
    if (!gLvCanvas) return;
    gLastCanvas = &canvas;
    blitRowsToLvCanvas(canvas, 0, canvas.height());
    lv_obj_invalidate(gLvCanvas);
    lv_refr_now(gDisp);
    if (isVerbose()) {
        static uint32_t fullCount = 0;
        if (++fullCount <= 5) {
            int nonZero = 0;
            for (uint16_t px : gScaledFb) if (px != 0) ++nonZero;
            fprintf(stderr, "[Pond] presentFull #%u: nonZeroPx=%d/%zu\n",
                    fullCount, nonZero, gScaledFb.size());
        }
    }
}

void presentStrips(PondCanvas& canvas, int topH, int bottomY) {
    if (!gLvCanvas) return;
    gLastCanvas = &canvas;
    blitRowsToLvCanvas(canvas, 0, topH);
    blitRowsToLvCanvas(canvas, bottomY, canvas.height());

    const int dstW = SCREEN_W * gScale;
    lv_area_t topArea = {0, 0, dstW - 1, topH * gScale - 1};
    lv_obj_invalidate_area(gLvCanvas, &topArea);

    lv_area_t botArea = {0, bottomY * gScale, dstW - 1, SCREEN_H * gScale - 1};
    lv_obj_invalidate_area(gLvCanvas, &botArea);
    lv_refr_now(gDisp);
}

namespace {
bool settingsPath(char* out, size_t size) {
    const char* file = getenv("POND_SETTINGS_FILE");
    const char* config = getenv("XDG_CONFIG_HOME");
    const char* home = getenv("HOME");
    int n = -1;
    if (file && file[0]) {
        n = snprintf(out, size, "%s", file);
    } else if (config && config[0]) {
        n = snprintf(out, size, "%s/pond.settings", config);
    } else if (home && home[0]) {
        n = snprintf(out, size, "%s/.config/pond.settings", home);
    }
    return n > 0 && static_cast<size_t>(n) < size;
}
} // namespace

size_t readSettings(void* out, size_t size) {
    char path[600];
    FILE* f = settingsPath(path, sizeof(path)) ? fopen(path, "rb") : nullptr;
    if (!f) return 0;
    const size_t n = fread(out, 1, size, f);
    fclose(f);
    return n;
}

bool writeSettings(const void* data, size_t size) {
    char path[600];
    FILE* f = settingsPath(path, sizeof(path)) ? fopen(path, "wb") : nullptr;
    if (!f) return false;
    const bool ok = fwrite(data, 1, size, f) == size;
    return fclose(f) == 0 && ok;
}

void initInput() {
    // SDL2 keyboard state is initialized automatically by `lv_sdl_window_create()`
}

void pollInput(RawInputState& out) {
    out = RawInputState{};

    // Pump LVGL + SDL2 event queue first so `SDL_GetKeyboardState()` is fresh
    linuxTickUi();
    if (linuxShouldQuit()) return;

    int numKeys = 0;
    const Uint8* ks = SDL_GetKeyboardState(&numKeys);
    if (!ks || numKeys <= 0) return;

    auto down = [&](SDL_Scancode sc) -> bool {
        return (static_cast<int>(sc) < numKeys) && (ks[sc] != 0);
    };

    // Special / navigation / function keys (work natively on PC keyboard without Fn!)
    out.tab       = down(SDL_SCANCODE_TAB);
    out.space     = down(SDL_SCANCODE_SPACE);
    out.enter     = down(SDL_SCANCODE_RETURN) || down(SDL_SCANCODE_KP_ENTER);
    out.backspace = down(SDL_SCANCODE_BACKSPACE);
    out.del       = down(SDL_SCANCODE_DELETE);
    out.esc       = down(SDL_SCANCODE_ESCAPE);
    out.left      = down(SDL_SCANCODE_LEFT);
    out.right     = down(SDL_SCANCODE_RIGHT);
    out.up        = down(SDL_SCANCODE_UP);
    out.down      = down(SDL_SCANCODE_DOWN);

    out.shift     = down(SDL_SCANCODE_LSHIFT) || down(SDL_SCANCODE_RSHIFT);
    out.ctrl      = down(SDL_SCANCODE_LCTRL)  || down(SDL_SCANCODE_RCTRL);
    out.alt       = down(SDL_SCANCODE_LALT)   || down(SDL_SCANCODE_RALT);
    out.fn        = false; // PC keyboards have dedicated arrows, F1-F4, F11-F12, Esc, Del

    // Track select: F1..F4 (also Alt+1..4 for compact keyboards without function row)
    out.f1        = down(SDL_SCANCODE_F1) || (out.alt && down(SDL_SCANCODE_1));
    out.f2        = down(SDL_SCANCODE_F2) || (out.alt && down(SDL_SCANCODE_2));
    out.f3        = down(SDL_SCANCODE_F3) || (out.alt && down(SDL_SCANCODE_3));
    out.f4        = down(SDL_SCANCODE_F4) || (out.alt && down(SDL_SCANCODE_4));

    // BPM -5 / +5: F11 / F12 (also Alt+- / Alt+= as handy desktop alias)
    out.f11       = down(SDL_SCANCODE_F11) || (out.alt && down(SDL_SCANCODE_MINUS));
    out.f12       = down(SDL_SCANCODE_F12) || (out.alt && down(SDL_SCANCODE_EQUALS));

    // Physical unshifted ASCII keys (a..z, 0..9, punctuation) — exact match for Cardputer `value_first`
    for (int i = 0; i < 26; ++i) {
        if (down(static_cast<SDL_Scancode>(SDL_SCANCODE_A + i))) {
            out.charDown['a' + i] = true;
        }
    }
    if (down(SDL_SCANCODE_0)) out.charDown['0'] = true;
    for (int i = 0; i < 9; ++i) {
        if (down(static_cast<SDL_Scancode>(SDL_SCANCODE_1 + i))) {
            out.charDown['1' + i] = true;
        }
    }

    if (down(SDL_SCANCODE_GRAVE))        out.charDown['`']  = true;
    if (down(SDL_SCANCODE_MINUS))        out.charDown['-']  = true;
    if (down(SDL_SCANCODE_EQUALS))       out.charDown['=']  = true;
    if (down(SDL_SCANCODE_LEFTBRACKET))  out.charDown['[']  = true;
    if (down(SDL_SCANCODE_RIGHTBRACKET)) out.charDown[']']  = true;
    if (down(SDL_SCANCODE_BACKSLASH))    out.charDown['\\'] = true;
    if (down(SDL_SCANCODE_SEMICOLON))    out.charDown[';']  = true;
    if (down(SDL_SCANCODE_APOSTROPHE))   out.charDown['\''] = true;
    if (down(SDL_SCANCODE_COMMA))        out.charDown[',']  = true;
    if (down(SDL_SCANCODE_PERIOD))       out.charDown['.']  = true;
    if (down(SDL_SCANCODE_SLASH))        out.charDown['/']  = true;
}

} // namespace platform
} // namespace pond

#endif // POND_PLATFORM_LINUX
