#pragma once

/**
 * @file boot_splash.h
 * @brief Lossless 65-byte Flash-resident pixel-art boot splash generated from `boot.png`.
 *
 * `boot.png` (240x135) is an exact 26x10 grid of 8x8 pixel blocks using 4 colors
 * (origin x=16, y=27). Packing it as 2 bits/cell in Flash `.rodata` takes:
 *   - 65 bytes of Flash (vs. 129,600 bytes raw RGBA or ~16 KB PNG + decoder)
 *   - 0 bytes of SRAM (not even temporary decoder heap at boot)
 *   - 100% pixel-exact fidelity to `boot.png`
 */

#include "pond_canvas.h"
#include <stdint.h>

namespace pond {

static constexpr int BOOT_SPLASH_ORIGIN_X = 16;
static constexpr int BOOT_SPLASH_ORIGIN_Y = 27;
static constexpr int BOOT_SPLASH_COLS     = 26;
static constexpr int BOOT_SPLASH_ROWS     = 10;
static constexpr int BOOT_SPLASH_SCALE    = 8;

// RGB565 palette matching `boot.png` exactly:
//   0 = Transparent (skipped over black background)
//   1 = TARDIS Blue  RGB( 45,  52, 143) -> 0x29B1
//   2 = Pure White   RGB(255, 255, 255) -> 0xFFFF
//   3 = Deep Shadow  RGB( 42,  42,  58) -> 0x2947
static constexpr uint16_t BOOT_SPLASH_PAL[4] = {
    0x0000, 0x29B1, 0xFFFF, 0x2947
};

// 26 * 10 = 260 cells packed 2 bits/cell (MSB-first) -> 65 bytes in Flash (.rodata)
static constexpr uint8_t BOOT_SPLASH_2BPP[65] = {
    0x55, 0x50, 0x00, 0x00, 0x00, 0x05, 0x46, 0xA9, 0x40, 0x00, 0x00, 0x00, 0x67,
    0x65, 0x65, 0x55, 0x55, 0x51, 0x56, 0x76, 0x56, 0x5A, 0x96, 0x69, 0x5A, 0x67,
    0x6A, 0x96, 0x56, 0x69, 0x66, 0x5A, 0x76, 0x55, 0x67, 0x66, 0x56, 0x65, 0x67,
    0x67, 0xF6, 0x56, 0x67, 0x66, 0x56, 0x76, 0x70, 0x5A, 0x96, 0x76, 0x5A, 0xA7,
    0x57, 0x01, 0x55, 0x57, 0x55, 0x55, 0x73, 0xF0, 0x0F, 0xFF, 0xF3, 0xFF, 0xFF,
};

/** @brief Renders Pond's pixel-art splash directly to the display/canvas with zero heap usage. */
template <typename DisplayT>
inline void drawBootSplash(DisplayT& display, int yOffset = 0) {
    display.startWrite();
    display.fillScreen(TFT_BLACK);
    for (int gy = 0; gy < BOOT_SPLASH_ROWS; ++gy) {
        const int py = BOOT_SPLASH_ORIGIN_Y + yOffset + gy * BOOT_SPLASH_SCALE;
        for (int gx = 0; gx < BOOT_SPLASH_COLS; ++gx) {
            const int idx = gy * BOOT_SPLASH_COLS + gx;
            const uint8_t c = (BOOT_SPLASH_2BPP[idx >> 2] >> (6 - 2 * (idx & 3))) & 0x03;
            if (c == 0) continue; // Transparent -> already black
            display.fillRect(BOOT_SPLASH_ORIGIN_X + gx * BOOT_SPLASH_SCALE,
                             py,
                             BOOT_SPLASH_SCALE,
                             BOOT_SPLASH_SCALE,
                             BOOT_SPLASH_PAL[c]);
        }
    }
    display.endWrite();
}

} // namespace pond
