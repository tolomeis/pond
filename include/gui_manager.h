/**
 * @file gui_manager.h
 * @brief Core 1 off-screen 8-bit sprite renderer and dirty-flag UI shell for Pond.
 *
 * Screen layout on the M5Stack Cardputer ADV (240x135 ST7789V2 LCD):
 *   - Top bar      (y =   0..17,  18 px): Pond/REC pill, view tabs, transport, BPM, VU, DSP %
 *   - Main canvas  (y =  18..119, 102 px): Dispatched to active `ViewDef::onDraw` or Help overlay
 *   - Bottom strip (y = 120..134, 15 px): Persistent 4-track mute/activity bar, or temporary toast banner
 *
 * Performance architecture:
 *   - Uses an 8-bit (`RGB332`) `M5Canvas` sprite (`240 * 135 * 1 = 32.4 KB` SRAM) instead of
 *     16-bit (`64.8 KB`), saving 32.4 KB of precious ESP32-S3 internal DRAM.
 *   - Event-driven dirty-flag + partial-strip SPI pushing: meter/toast-only updates push only
 *     the 18 px top bar and 15 px bottom strip (33 rows instead of 135 = 4x less SPI work).
 */

#pragma once

#include "daw_types.h"
#include "pond_canvas.h"
#include "ui_theme.h"

namespace pond {

/**
 * @brief Renders Pond's persistent chrome (top bar, bottom strip, help overlay) and
 *        dispatches the center workspace to the active view's `ViewDef::onDraw`.
 */
class GuiManager {
public:
    /** @brief Configures LCD rotation/brightness, allocates the 8-bit sprite, and initializes `UiPalette`. */
    bool begin();

    /**
     * @brief Redraws and pushes a frame over SPI ONLY when state, playhead, toast, or meters changed.
     * @return true if a frame was rendered and pushed to the LCD; false if skipped (no changes).
     */
    bool renderIfNeeded(DawState& state, const AudioTelemetry& telemetry);

    /** @brief Direct read/write access to the backing canvas (used by Linux LVGL shell). */
    PondCanvas& canvas() { return _canvas; }

private:
    void drawTopBar(const DawState& state, const AudioTelemetry& telemetry);
    void drawPageDots(const DawState& state);
    void drawBottomStrip(const DawState& state, const AudioTelemetry& telemetry);
    void drawHelpOverlay(const DawState& state);

    // IMPORTANT — Static Initialization Order Fiasco guard:
    // `gGui` is a global object in `main.cpp`. Do NOT construct `_canvas(&M5Cardputer.Display)`
    // in the member initializer list; pass `&M5Cardputer.Display` explicitly in `pushSprite()`.
    PondCanvas _canvas;
    UiPalette _pal;
    bool _spriteReady = false;

    // Dirty-tracking cache from the last pushed frame
    uint8_t _lastStep = 255;       ///< Last rendered sequencer step (255 = force initial draw).
    uint8_t _lastTheme = 255;      ///< Last applied UI theme index (triggers live palette reload).
    bool _lastPlaying = false;     ///< Last rendered play/stop state.
    bool _lastToastActive = false; ///< Whether a toast banner was visible on the last frame.
    bool _lastMetersActive = false;///< Ensures one clean zero-out frame when VU/LEDs finish decaying.
    uint32_t _lastAnimDrawMs = 0;  ///< Timestamp of the last meter/LED animation frame (~12 FPS cap).
};

} // namespace pond
