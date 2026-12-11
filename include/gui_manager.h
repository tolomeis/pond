/**
 * @file gui_manager.h
 * @brief Core 1 off-screen 8-bit sprite renderer and dirty-flag UI engine for POND.
 *
 * Screen layout on the M5Stack Cardputer ADV (240x135 ST7789V2 LCD):
 *   - Top bar      (y =   0..17,  18 px): POND/REC pill, 5 view tabs, transport, BPM, VU, DSP %, output tag
 *   - Main canvas  (y =  18..119, 102 px): Active view (`PLAY`, `SEQ`, `DRUM`, `SYNTH`, `MIX`) or Help overlay
 *   - Bottom strip (y = 120..134, 15 px): Persistent 4-track mute/activity bar, or temporary toast banner
 *
 * Performance architecture:
 *   - Uses an 8-bit (`RGB332`) `M5Canvas` sprite (`240 * 135 * 1 = 32.4 KB` SRAM) instead of
 *     16-bit (`64.8 KB`), halving both RAM usage and SPI transfer time.
 *   - Event-driven dirty-flag rendering: `renderIfNeeded()` skips SPI transfers completely when
 *     nothing changed on screen, keeping Core 1 free for sub-millisecond keyboard scanning.
 */

#pragma once

#include "daw_types.h"
#include <M5Cardputer.h>

namespace pond {

/**
 * @brief Renders POND's 5 views and overlays onto an off-screen 8-bit `M5Canvas`.
 */
class GuiManager {
public:
    /** @brief Configures LCD rotation/brightness, allocates the 8-bit sprite, and initializes the color palette. */
    bool begin();

    /**
     * @brief Redraws and pushes a frame over SPI ONLY when state, playhead, toast, or meters changed.
     * @return true if a frame was rendered and pushed to the LCD; false if skipped (no changes).
     */
    bool renderIfNeeded(DawState& state, const AudioTelemetry& telemetry);

private:
    void drawTopBar(const DawState& state, const AudioTelemetry& telemetry);
    void drawBottomStrip(const DawState& state, const AudioTelemetry& telemetry);
    void drawPlayView(const DawState& state, const AudioTelemetry& telemetry);
    void drawSeqView(const DawState& state, const AudioTelemetry& telemetry);
    void drawDrumView(const DawState& state, const AudioTelemetry& telemetry);
    void drawSynthView(const DawState& state, const AudioTelemetry& telemetry);
    void drawMixView(const DawState& state, const AudioTelemetry& telemetry);
    void drawHelpOverlay(const DawState& state);

    /** @brief Draws the 2-octave playable piano keyboard at the bottom of `VIEW_PLAY`. */
    void drawPianoKeys(int x, int y, int w, int h, const DawState& state);

    /** @brief Draws the 4x2 touch-style 808 drum pad grid when Track 4 is active in `VIEW_PLAY`. */
    void drawDrumPads(int x, int y, int w, int h, const DawState& state);

    /** @brief Draws the compact dual-bar (L/R) peak VU meter in the top status bar. */
    void drawVuMini(int x, int y, int w, int h, float levelL, float levelR);

    /** @brief Returns the accent color assigned to a synth engine (Cyan/Amber/Mint/Coral). */
    uint16_t engineColor(EngineType engine) const;

    /** @brief Returns the accent color assigned to a track (T1 Cyan, T2 Amber, T3 Violet, T4 Coral). */
    uint16_t trackColor(uint8_t track) const;

    // IMPORTANT — Static Initialization Order Fiasco guard:
    // `gGui` is a global object in `main.cpp`. Do NOT construct `_canvas(&M5Cardputer.Display)`
    // in the member initializer list, because `M5Cardputer.Display` is a reference whose target
    // isn't initialized yet before `main()`! Instead we default-construct `_canvas` and pass
    // `&M5Cardputer.Display` explicitly in `_canvas.pushSprite(&M5Cardputer.Display, 0, 0)`.
    M5Canvas _canvas;
    bool _spriteReady = false;

    // Dirty-tracking cache from the last pushed frame
    uint8_t _lastStep = 255;       ///< Last rendered sequencer step (255 = force initial draw).
    bool _lastPlaying = false;     ///< Last rendered play/stop state.
    bool _lastToastActive = false; ///< Whether a toast banner was visible on the last frame.
    uint32_t _lastAnimDrawMs = 0;  ///< Timestamp of the last meter/LED animation frame (capped at ~12 FPS).

    // Color palette (RGB565 values chosen to quantize cleanly into 8-bit RGB332)
    uint16_t _colBg = 0;
    uint16_t _colCard = 0;
    uint16_t _colBorder = 0;
    uint16_t _colText = 0;
    uint16_t _colMuted = 0;
    uint16_t _colCyan = 0;
    uint16_t _colCoral = 0;
    uint16_t _colAmber = 0;
    uint16_t _colMint = 0;
    uint16_t _colViolet = 0;
    uint16_t _colWhiteKey = 0;
    uint16_t _colBlackKey = 0;

    // Compile-time lookup tables indexed directly by `OutputMode` (OUT_MONO, OUT_STEREO, OUT_PO_SYNC).
    // `static constexpr` places these arrays in flash ROM (0 bytes RAM per GuiManager instance).
    static constexpr const char* MODE_TAGS[OUT_COUNT]  = {"M", "S", "P"};          ///< 1-char top-bar badges.
    static constexpr const char* MODE_NAMES[OUT_COUNT] = {"MONO", "STER", "SYNC"}; ///< 4-char SYNTH status labels.
};

} // namespace pond
