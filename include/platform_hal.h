#pragma once

/**
 * @file platform_hal.h
 * @brief Minimal Hardware Abstraction Layer (HAL) decoupling Pond's core/UI from ESP32 vs Linux.
 *
 * Implementations:
 *   - `src/platform_esp32.cpp`       : M5Stack Cardputer ADV (M5GFX, TCA8418, FreeRTOS/ESP-IDF)
 *   - `linux/src/platform_linux.cpp` : Linux Desktop & Cardputer Zero (LVGL 9 + SDL2/fbdev, std::chrono)
 */

#include "pond_canvas.h"
#include <stddef.h>
#include <stdint.h>

namespace pond {
namespace platform {

/** @brief Raw physical key & hardware button snapshot polled once per UI tick. */
struct RawInputState {
    bool tab       = false;
    bool space     = false;
    bool enter     = false;
    bool backspace = false;
    bool del       = false;
    bool esc       = false;
    bool left      = false;
    bool right     = false;
    bool up        = false;
    bool down      = false;
    bool f1        = false;
    bool f2        = false;
    bool f3        = false;
    bool f4        = false;
    bool f11       = false;
    bool f12       = false;

    bool shift     = false;
    bool fn        = false;
    bool ctrl      = false;
    bool alt       = false;

    bool transportBtnPressed = false; ///< Hardware G0 button rising edge (ESP32); false on desktop
    bool charDown[128]       = {false}; ///< Physical unshifted ASCII key bitmap (0..127)
};

// Monotonic clocks
uint32_t nowMs();
uint32_t nowUs();

// System diagnostics
uint32_t freeHeapBytes();

// Display lifecycle & presentation
void initDisplay(uint8_t brightness);
void setDisplayBrightness(uint8_t brightness);
/** @brief Sets the RGB LED (0..255 each). Does nothing where there is none. */
void setLed(uint8_t r, uint8_t g, uint8_t b);
void presentFull(PondCanvas& canvas);
void presentStrips(PondCanvas& canvas, int topH, int bottomY);

// Pond's settings: one small block of bytes, stored apart from songs
/** @brief Reads up to `size` bytes; returns how many there were (0 = none saved). */
size_t readSettings(void* out, size_t size);
bool writeSettings(const void* data, size_t size);

// Input driver
void initInput();
void pollInput(RawInputState& out);

} // namespace platform
} // namespace pond
