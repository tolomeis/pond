#pragma once

/**
 * @file ui_theme.h
 * @brief Shared RGB332-friendly color palette and semantic color helpers for Pond UI.
 *
 * Separating the palette from `GuiManager` lets every widget and view module draw
 * directly onto `M5Canvas` with zero virtual calls, zero heap allocations, and easy
 * future color-theme switching (Milestone 7).
 */

#include "daw_types.h"
#include "pond_canvas.h"

namespace pond {

/**
 * @brief Pre-computed RGB565 palette entries aligned to 8-bit RGB332 quantization steps.
 *
 * Channel levels (0, 36, 73, 109, 146, 182, 255 for R/G; 0, 85, 170, 255 for B) land
 * directly on 8-bit RGB332 buckets so `M5Canvas` renders crisp contrast with zero dithering.
 */
struct UiPalette {
    uint16_t bg       = 0;
    uint16_t card     = 0;
    uint16_t border   = 0;
    uint16_t text     = 0;
    uint16_t muted    = 0;
    uint16_t cyan     = 0;
    uint16_t coral    = 0;
    uint16_t amber    = 0;
    uint16_t mint     = 0;
    uint16_t violet   = 0;
    uint16_t whiteKey = 0;
    uint16_t blackKey = 0;
};

/** @brief Populates Pond's default dark neon palette using `canvas.color565()`. */
inline void initDefaultPalette(UiPalette& pal, PondCanvas& canvas) {
    pal.bg       = canvas.color565(0, 0, 0);
    pal.card     = canvas.color565(36, 36, 85);
    pal.border   = canvas.color565(73, 109, 170);
    pal.text     = canvas.color565(255, 255, 255);
    pal.muted    = canvas.color565(146, 146, 170);
    pal.cyan     = canvas.color565(0, 255, 255);
    pal.coral    = canvas.color565(255, 73, 85);
    pal.amber    = canvas.color565(255, 182, 0);
    pal.mint     = canvas.color565(36, 255, 170);
    pal.violet   = canvas.color565(182, 109, 255);
    pal.whiteKey = canvas.color565(255, 255, 255);
    pal.blackKey = canvas.color565(36, 36, 85);
}

/** @brief Returns the accent color assigned to a synth engine (Cyan/Amber/Mint/Coral). */
inline uint16_t engineColor(const UiPalette& pal, EngineType engine) {
    switch (engine) {
        case ENGINE_JUNO:  return pal.cyan;
        case ENGINE_DX7:   return pal.amber;
        case ENGINE_PIANO: return pal.mint;
        case ENGINE_DRUMS: return pal.coral;
        default:           return pal.cyan;
    }
}

/** @brief Returns the accent color assigned to a track (T1 Cyan, T2 Amber, T3 Violet, T4 Coral). */
inline uint16_t trackColor(const UiPalette& pal, uint8_t track) {
    switch (track) {
        case 0:  return pal.cyan;   // T1 LEAD
        case 1:  return pal.amber;  // T2 BASS
        case 2:  return pal.violet; // T3 KEYS
        case 3:  return pal.coral;  // T4 808 DRUMS
        default: return pal.cyan;
    }
}

} // namespace pond
