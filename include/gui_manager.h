#pragma once

#include "daw_types.h"
#include <M5Cardputer.h>

namespace pond {

class GuiManager {
public:
    bool begin();
    // Event-driven dirty-flag render: returns true when a frame was pushed to LCD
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

    void drawPianoKeys(int x, int y, int w, int h, const DawState& state);
    void drawDrumPads(int x, int y, int w, int h, const DawState& state);
    void drawVuMini(int x, int y, int w, int h, float levelL, float levelR);

    uint16_t engineColor(EngineType engine) const;
    uint16_t trackColor(uint8_t track) const;

    // Avoid static init order fiasco with M5Cardputer.Display reference
    M5Canvas _canvas;
    bool _spriteReady = false;

    // Dirty-tracking cache
    uint8_t _lastStep = 255;
    bool _lastPlaying = false;
    bool _lastToastActive = false;
    uint32_t _lastAnimDrawMs = 0;

    // Color palette (8-bit RGB332-tuned for crisp contrast)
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

    // Mode colors, texts and symbols
    static constexpr const char* MODE_TAGS[OUT_COUNT] = {"M", "S", "P"};
    static constexpr const char* MODE_NAMES[OUT_COUNT] = {"MONO", "STER", "SYNC"};
};

} // namespace pond
