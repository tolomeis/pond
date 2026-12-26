#pragma once

/**
 * @file ui_theme.h
 * @brief Flash-resident multi-theme palette system for Pond UI (RGB332-aligned for crisp 8-bit & 16-bit display).
 *
 * Every palette entry is tuned to land cleanly on 8-bit RGB332 quantization steps
 * (R/G in {0,36,73,109,146,182,219,255}; B in {0,85,170,255}) so all themes look
 * razor-sharp on both Cardputer ADV's 8-bit sprite and Linux Desktop's 16-bit LVGL canvas.
 */

#include "daw_types.h"
#include "pond_canvas.h"

namespace pond {

/** @brief Built-in visual themes selectable live in `MENU`. */
enum UiThemeId : uint8_t {
    THEME_OP1 = 0,  ///< OP-1 OLED minimal: pure black, charcoal hairlines, restrained TE accents
    THEME_FIELD,    ///< OP-1 Field / Braun light mode: crisp paper canvas, ink text, vermilion/cobalt
    THEME_AMBER,    ///< Vintage hardware warm OLED: pure black, amber/gold monochrome
    THEME_SAGE,     ///< Pocket synth forest-mint minimal: deep black, sage-mint highlights
    THEME_NEON,     ///< Classic Pond v0.2 dark-navy neon palette
    THEME_COUNT
};

static const char* const THEME_NAMES[THEME_COUNT] = {
    "OP-1", "FIELD", "AMBER", "SAGE", "NEON"
};

/**
 * @brief Semantic color palette shared across chrome, widgets, and all 7 views.
 */
struct UiPalette {
    uint16_t bg       = 0; ///< Main canvas background
    uint16_t card     = 0; ///< Subtle recessed surface / selected-row tint
    uint16_t border   = 0; ///< 1 px hairline divider / quiet outline
    uint16_t text     = 0; ///< Primary high-contrast foreground text
    uint16_t muted    = 0; ///< Secondary labels & inactive icons
    uint16_t cyan     = 0; ///< Primary accent & T1 LEAD
    uint16_t coral    = 0; ///< Alert / REC / Mute / T4 808
    uint16_t amber    = 0; ///< Highlight / BPM / Queue / T2 BASS
    uint16_t mint     = 0; ///< Active / Play / Good / VU normal
    uint16_t violet   = 0; ///< Secondary accent & T3 KEYS
    uint16_t whiteKey = 0; ///< Piano white key fill
    uint16_t blackKey = 0; ///< Piano black key fill
    bool     isLight  = false; ///< True for light-background themes (used for subtle key/cursor contrast)
};

/** @brief Populates `pal` for `themeId` using `canvas.color565()` (0 bytes static SRAM). */
inline void initThemePalette(UiPalette& pal, PondCanvas& canvas, UiThemeId themeId) {
    pal.isLight = false;
    switch (themeId) {
        case THEME_OP1:
        default:
            // Teenage Engineering OP-1 inspired OLED minimal (pure black + neutral charcoal + TE 4-knob accents)
            pal.bg       = canvas.color565(0, 0, 0);
            pal.card     = canvas.color565(36, 36, 0);     // Subtle dark charcoal recess (neutral in RGB332)
            pal.border   = canvas.color565(73, 73, 85);    // Clean neutral slate hairline
            pal.text     = canvas.color565(255, 255, 255); // Crisp white
            pal.muted    = canvas.color565(146, 146, 170); // Cool silver-gray
            pal.cyan     = canvas.color565(73, 182, 255);  // OP-1 sky blue
            pal.coral    = canvas.color565(255, 109, 85);  // OP-1 vermilion orange
            pal.amber    = canvas.color565(255, 182, 85);  // OP-1 warm ochre
            pal.mint     = canvas.color565(73, 219, 170);  // OP-1 sage mint
            pal.violet   = canvas.color565(182, 146, 255); // Soft lavender
            pal.whiteKey = canvas.color565(255, 255, 255);
            pal.blackKey = canvas.color565(73, 73, 85);
            break;

        case THEME_FIELD:
            // OP-1 Field / Braun Dieter Rams light mode (high legibility outdoors)
            pal.isLight  = true;
            pal.bg       = canvas.color565(219, 219, 255); // Crisp off-white aluminum
            pal.card     = canvas.color565(182, 182, 170); // Subtle warm light-gray recess
            pal.border   = canvas.color565(146, 146, 170); // Quiet graphite hairline
            pal.text     = canvas.color565(0, 0, 0);       // Pure ink black
            pal.muted    = canvas.color565(109, 109, 85);  // Warm dark gray
            pal.cyan     = canvas.color565(0, 109, 255);   // Crisp cobalt blue
            pal.coral    = canvas.color565(255, 73, 0);    // Punchy Braun/TE orange-red
            pal.amber    = canvas.color565(219, 109, 0);   // Deep ochre
            pal.mint     = canvas.color565(0, 146, 85);    // Deep forest teal
            pal.violet   = canvas.color565(146, 73, 170);  // Deep plum
            pal.whiteKey = canvas.color565(255, 255, 255);
            pal.blackKey = canvas.color565(36, 36, 0);
            break;

        case THEME_AMBER:
            // Vintage warm OLED / tape-machine monochrome
            pal.bg       = canvas.color565(0, 0, 0);
            pal.card     = canvas.color565(36, 36, 0);
            pal.border   = canvas.color565(109, 73, 0);    // Warm bronze hairline
            pal.text     = canvas.color565(255, 219, 170); // Warm cream-white
            pal.muted    = canvas.color565(146, 109, 85);  // Muted warm sand
            pal.cyan     = canvas.color565(255, 182, 0);   // Primary amber gold
            pal.coral    = canvas.color565(255, 73, 0);    // Warm ember red-orange
            pal.amber    = canvas.color565(255, 219, 85);  // Bright butter-amber
            pal.mint     = canvas.color565(219, 182, 85);  // Soft champagne
            pal.violet   = canvas.color565(219, 109, 0);   // Deep copper
            pal.whiteKey = canvas.color565(255, 219, 170);
            pal.blackKey = canvas.color565(73, 36, 0);
            break;

        case THEME_SAGE:
            // Minimalist pocket-synth forest & mint
            pal.bg       = canvas.color565(0, 0, 0);
            pal.card     = canvas.color565(0, 36, 0);
            pal.border   = canvas.color565(36, 109, 85);   // Deep pine hairline
            pal.text     = canvas.color565(219, 255, 170); // Soft pale mint-white
            pal.muted    = canvas.color565(109, 146, 85);  // Muted moss gray
            pal.cyan     = canvas.color565(73, 219, 170);  // Crisp seafoam
            pal.coral    = canvas.color565(255, 109, 85);  // Warm terracotta alert
            pal.amber    = canvas.color565(182, 255, 85);  // Bright lime highlight
            pal.mint     = canvas.color565(109, 255, 170); // Fresh mint
            pal.violet   = canvas.color565(109, 182, 170); // Dusty teal
            pal.whiteKey = canvas.color565(219, 255, 170);
            pal.blackKey = canvas.color565(36, 73, 0);
            break;

        case THEME_NEON:
            // Classic Pond v0.2 dark-navy neon palette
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
            break;
    }
}

/** @brief Populates Pond's default OP-1 theme palette. */
inline void initDefaultPalette(UiPalette& pal, PondCanvas& canvas) {
    initThemePalette(pal, canvas, THEME_OP1);
}

/** @brief Returns the accent color assigned to a synth engine. */
inline uint16_t engineColor(const UiPalette& pal, EngineType engine) {
    switch (engine) {
        case ENGINE_JUNO:  return pal.cyan;
        case ENGINE_DX7:   return pal.amber;
        case ENGINE_PIANO: return pal.mint;
        case ENGINE_ANALOG:   return pal.amber;
        case ENGINE_ADDITIVE: return pal.violet;
        case ENGINE_DRUMS: return pal.coral;
        default:           return pal.cyan;
    }
}

/** @brief Returns the accent color assigned to a track (T1..T4). */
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
