/**
 * @file gui_manager.cpp
 * @brief Minimal OP-1 inspired off-screen sprite shell: live theme switcher, flat hairline
 *        top bar & bottom strip, help overlay, and `ViewDef` center-stage dispatch.
 */

#include "gui_manager.h"
#include "platform_hal.h"
#include "ui_widgets.h"
#include "view_registry.h"

#include <stdio.h>
#include <string.h>

namespace pond {

bool GuiManager::begin() {
    platform::initDisplay(200);

    // 8-bit sprite saves 32.4 KB SRAM vs 16-bit (M5GFX expands RGB332 -> RGB565 on SPI push)
    _canvas.setColorDepth(8);
    _spriteReady = (_canvas.createSprite(SCREEN_W, SCREEN_H) != nullptr);
    initDefaultPalette(_pal, _canvas);
    _lastTheme = static_cast<uint8_t>(THEME_OP1);

    return _spriteReady;
}

bool GuiManager::renderIfNeeded(DawState& state, const AudioTelemetry& telemetry) {
    if (!_spriteReady) return false;

    // Live theme switch: rebuild palette immediately when user changes `state.uiTheme` in MENU
    uint8_t curTheme = (state.uiTheme < THEME_COUNT) ? state.uiTheme : 0;
    if (curTheme != _lastTheme) {
        initThemePalette(_pal, _canvas, static_cast<UiThemeId>(curTheme));
        _lastTheme = curTheme;
        state.dirty = true;
    }

    uint32_t now = platform::nowMs();
    uint8_t curStep = telemetryStep(telemetry);
    bool toastActive = (state.toastUntilMs > now && state.toastText[0] != '\0');
    bool stepChanged = (telemetry.playing && curStep != _lastStep);
    bool playChanged = (telemetry.playing != _lastPlaying);
    bool toastChanged = (toastActive != _lastToastActive);

    // Lightweight ~12 FPS refresh while meters/pulses/MIDI LEDs are actively moving (plus 1 clear frame)
    const bool midiRxActive = (state.midi.lastRxMs != 0 && (now - state.midi.lastRxMs) < 150U);
    const bool midiTxActive = (state.midi.lastTxMs != 0 && (now - state.midi.lastTxMs) < 150U);
    bool metersMoving = (telemetry.peakL > 0.02f || telemetry.peakR > 0.02f || midiRxActive || midiTxActive);
    for (int t = 0; t < NUM_TRACKS; ++t) {
        if (telemetry.trackPulse[t] > 0) metersMoving = true;
    }
    bool metersFinished = (!metersMoving && _lastMetersActive);
    bool animDue = (metersMoving || metersFinished) && (now - _lastAnimDrawMs >= 80);

    const ViewDef& vdef = getViewDef(state.view);

    bool needFull = state.dirty || stepChanged || playChanged;
    const ViewPage* page = activeSubPage(state);
    // The OSC graphs move along with the sound, and knobs with their automation and LFO
    const uint8_t track = (state.activeTrack < NUM_TRACKS) ? state.activeTrack : 0;
    const bool synthMoves = state.view == VIEW_SYNTH && !page &&
                            (state.synthPage == SYNTH_PAGE_OSC || (telemetry.liveMask && telemetry.liveMask[track]));
    if (animDue && !state.showHelp && (vdef.animCenter || synthMoves)) {
        needFull = true;
    }

    if (!needFull && !toastChanged && !animDue) {
        return false;
    }

    // Snapshot dirty-tracking state before drawing
    state.dirty = false;
    _lastStep = curStep;
    _lastPlaying = telemetry.playing;
    _lastToastActive = toastActive;
    _lastMetersActive = metersMoving;
    _lastAnimDrawMs = now;

    _canvas.setTextSize(1);
    _canvas.setTextDatum(top_left);

    if (needFull) {
        _canvas.fillSprite(_pal.bg);
        drawTopBar(state, telemetry);
        if (state.showHelp) {
            drawHelpOverlay(state);
        } else {
            (page ? page->onDraw : vdef.onDraw)(_canvas, _pal, state, telemetry);
            drawPageDots(state);
        }
        drawBottomStrip(state, telemetry);
        platform::presentFull(_canvas);
    } else {
        // Fast partial-strip update: push only the 17 px Top Bar + 14 px Bottom Strip (~4x less SPI)
        drawTopBar(state, telemetry);
        drawBottomStrip(state, telemetry);
        platform::presentStrips(_canvas, 17, 121);
    }
    return true;
}

/** @brief The top bar's dots, turned vertical: one per page of this view, the current one stretched. */
void GuiManager::drawPageDots(const DawState& state) {
    const ViewDef& vdef = getViewDef(state.view);
    if (vdef.belowCount == 0) return;
    int y = 69 - (vdef.belowCount * 6 + 12) / 2;
    for (int i = 0; i <= vdef.belowCount; ++i) {
        const bool active = (i == state.viewPage[state.view]);
        const int h = active ? 12 : 2;
        _canvas.fillRect(SCREEN_W - 3, y, 2, h, active ? _pal.cyan : _pal.muted);
        y += h + 4;
    }
}

void GuiManager::drawTopBar(const DawState& state, const AudioTelemetry& telemetry) {
    _canvas.fillRect(0, 0, SCREEN_W, 16, _pal.bg);
    _canvas.drawFastHLine(0, 16, SCREEN_W, _pal.border);

    // Brand / Live REC armed indicator (minimal text normally; high-contrast coral block when REC*)
    if (state.liveRec) {
        _canvas.fillRect(2, 2, 32, 12, _pal.coral);
        _canvas.setTextColor(_pal.bg);
        _canvas.drawString("REC*", 5, 4);
    } else {
        _canvas.fillRect(2, 3, 2, 10, _pal.cyan);
        _canvas.setTextColor(_pal.text);
        _canvas.drawString("POND", 7, 4);
    }

    // Minimal OP-1 dot pager + underlined active view label
    int tabX = 38;
    for (int i = 0; i < VIEW_COUNT; ++i) {
        bool active = (static_cast<int>(state.view) == i);
        if (active) {
            const char* lbl = pageName(state);
            int len = static_cast<int>(strlen(lbl));
            int lblW = len * 6;
            _canvas.setTextColor(_pal.text);
            _canvas.drawString(lbl, tabX + 1, 4);
            _canvas.drawFastHLine(tabX, 14, lblW + 1, _pal.cyan);
            tabX += lblW + 5;
        } else {
            _canvas.fillRect(tabX + 1, 7, 2, 2, _pal.muted);
            tabX += 6;
        }
    }

    // Sharp live Pattern badge (`P1`..`P8`, or solid amber `>2` when queued)
    char pBuf[6];
    if (state.queuedPattern >= 0) {
        snprintf(pBuf, sizeof(pBuf), ">%u", static_cast<unsigned>(state.queuedPattern + 1));
        _canvas.fillRect(117, 2, 17, 12, _pal.amber);
        _canvas.setTextColor(_pal.bg);
        _canvas.drawString(pBuf, 120, 4);
    } else {
        snprintf(pBuf, sizeof(pBuf), "P%u", static_cast<unsigned>(state.currentPlayPattern + 1U));
        uint16_t pBorder = state.loopSinglePattern ? _pal.amber : (telemetry.playing ? _pal.mint : _pal.border);
        _canvas.drawRect(117, 2, 17, 12, pBorder);
        _canvas.setTextColor(telemetry.playing ? _pal.mint : _pal.text);
        _canvas.drawString(pBuf, 120, 4);
    }

    // Transport glyph: Mint play triangle or quiet stop square
    int tx = 139;
    if (telemetry.playing) {
        _canvas.fillTriangle(tx, 4, tx, 11, tx + 5, 7, _pal.mint);
    } else {
        _canvas.fillRect(tx, 5, 5, 5, _pal.muted);
    }

    // BPM readout
    char buf[16];
    snprintf(buf, sizeof(buf), "%3u", state.bpm);
    _canvas.setTextColor(telemetry.playing ? _pal.amber : _pal.text);
    _canvas.drawString(buf, 147, 4);

    // Borderless LED-tick VU bar
    ui::drawVuMini(_canvas, _pal, 169, 4, 32, 8, telemetry.peakL, telemetry.peakR);

    // Core 0 Audio DSP load %
    uint32_t loadPct = 0;
    if (telemetry.blockUs > 0) {
        loadPct = (telemetry.renderUs * 100U) / telemetry.blockUs;
        if (loadPct > 99) loadPct = 99;
    }
    snprintf(buf, sizeof(buf), "%2lu%%", static_cast<unsigned long>(loadPct));
    _canvas.setTextColor(loadPct > 75 ? _pal.coral : _pal.muted);
    _canvas.drawString(buf, 206, 4);

    // Grove MIDI activity badge ('M': Mint on RX, Amber on TX, Cyan when active, muted when all off)
    const uint32_t now = platform::nowMs();
    const bool rxActive = (state.midi.lastRxMs != 0 && (now - state.midi.lastRxMs) < 150U);
    const bool txActive = (state.midi.lastTxMs != 0 && (now - state.midi.lastTxMs) < 150U);
    const bool midiEnabled = (state.midi.serialIn != MIDI_IN_OFF) ||
                             (state.midi.usbMidi && state.midi.usbIn != MIDI_IN_OFF) ||
                             (state.midi.outMode != MIDI_OUT_OFF) ||
                             (state.midi.clockMode != MIDI_CLK_OFF) ||
                             state.midi.softThru;
    uint16_t midiCol = rxActive ? _pal.mint
                     : txActive ? _pal.amber
                     : midiEnabled ? _pal.cyan
                     : _pal.border;
    _canvas.setTextColor(midiCol);
    _canvas.drawString("M", 230, 4);
}

void GuiManager::drawHelpOverlay(const DawState& state) {
    // Clean full-bleed dark/light help sheet (no chunky outer box)
    _canvas.fillRect(0, 17, SCREEN_W, 104, _pal.bg);

    char title[40];
    snprintf(title, sizeof(title), "%s KEYS", pageName(state));
    _canvas.fillRect(4, 21, 2, 10, _pal.cyan);
    _canvas.setTextColor(_pal.text);
    _canvas.drawString(title, 10, 22);
    _canvas.setTextColor(_pal.muted);
    _canvas.setTextDatum(top_right);
    _canvas.drawString("` close", SCREEN_W - 6, 22);
    _canvas.setTextDatum(top_left);

    _canvas.drawFastHLine(4, 33, SCREEN_W - 8, _pal.border);

    _canvas.setTextColor(_pal.text);
    int y = 38;
    const int dy = 12;
    for (int i = 0; i < 4; ++i) {
        const char* line = getHelpLines(state)[i];
        if (line && line[0] != '\0') {
            _canvas.drawString(line, 6, y);
        }
        y += dy;
    }

    _canvas.drawFastHLine(4, 90, SCREEN_W - 8, _pal.border);
    _canvas.setTextColor(_pal.muted);
    _canvas.drawString("TAB,Sh+TAB,Ct+1-7:View Fn+1-4:Trk", 6, 95);
    _canvas.drawString("SPC:Play -/=:Vol Fn+-/=:BPM ESC:Panic", 6, 107);
}

void GuiManager::drawBottomStrip(const DawState& state, const AudioTelemetry& telemetry) {
    _canvas.fillRect(0, 122, SCREEN_W, 13, _pal.bg);
    _canvas.drawFastHLine(0, 121, SCREEN_W, _pal.border);

    // High-contrast temporary toast banner (overrides track strip until toastUntilMs expires)
    if (state.toastUntilMs > platform::nowMs() && state.toastText[0] != '\0') {
        _canvas.fillRect(0, 122, SCREEN_W, 13, _pal.cyan);
        _canvas.setTextColor(_pal.bg);
        _canvas.setTextDatum(middle_center);
        _canvas.drawString(state.toastText, SCREEN_W / 2, 128);
        _canvas.setTextDatum(top_left);
        return;
    }

    // Minimalist 4-track status rail: top accent bar when active, live pulse dot, muted strikethrough
    int x = 4;
    for (int t = 0; t < NUM_TRACKS; ++t) {
        bool muted = state.tracks[t].muted;
        bool active = (state.activeTrack == t);
        bool pulsing = telemetry.trackPulse[t] > 30;
        uint16_t tCol = trackColor(_pal, t);

        if (active) {
            _canvas.drawFastHLine(x, 121, 44, tCol);
            _canvas.drawFastHLine(x, 122, 44, tCol);
        }

        // Crisp 3x3 activity LED square
        uint16_t dotCol = muted ? _pal.border : (pulsing ? tCol : (active ? tCol : _pal.border));
        _canvas.fillRect(x + 2, 127, 3, 3, dotCol);

        char lbl[8];
        snprintf(lbl, sizeof(lbl), "%d:%s", t + 1, TRACK_SHORT_NAMES[t]);
        _canvas.setTextColor(muted ? _pal.border : (active ? _pal.text : _pal.muted));
        _canvas.drawString(lbl, x + 9, 125);
        if (muted) {
            _canvas.drawFastHLine(x + 8, 128, 26, _pal.coral);
        }
        x += 50;
    }

    _canvas.setTextColor(_pal.muted);
    _canvas.setTextDatum(top_right);
    _canvas.drawString("`:?", SCREEN_W - 4, 125);
    _canvas.setTextDatum(top_left);
}

} // namespace pond
