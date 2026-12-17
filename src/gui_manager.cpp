/**
 * @file gui_manager.cpp
 * @brief Core 1 off-screen 8-bit sprite shell: dirty-flag scheduler, top bar, bottom strip,
 *        context-aware help overlay, and `ViewDef` center-stage dispatch.
 */

#include "gui_manager.h"
#include "ui_widgets.h"
#include "view_registry.h"

#include <stdio.h>
#include <string.h>

namespace pond {

bool GuiManager::begin() {
    M5Cardputer.Display.setRotation(1); // Landscape 240x135
    M5Cardputer.Display.setBrightness(200);

    // 8-bit sprite saves 32.4 KB SRAM vs 16-bit (M5GFX expands RGB332 -> RGB565 on SPI push)
    _canvas.setColorDepth(8);
    _spriteReady = (_canvas.createSprite(SCREEN_W, SCREEN_H) != nullptr);
    initDefaultPalette(_pal, _canvas);

    return _spriteReady;
}

bool GuiManager::renderIfNeeded(DawState& state, const AudioTelemetry& telemetry) {
    if (!_spriteReady) return false;

    uint32_t now = millis();
    uint8_t curStep = telemetryStep(telemetry);
    bool toastActive = (state.toastUntilMs > now && state.toastText[0] != '\0');
    bool stepChanged = (telemetry.playing && curStep != _lastStep);
    bool playChanged = (telemetry.playing != _lastPlaying);
    bool toastChanged = (toastActive != _lastToastActive);

    // Lightweight ~12 FPS refresh while meters/pulses are actively moving (plus 1 final clear frame)
    bool metersMoving = (telemetry.peakL > 0.02f || telemetry.peakR > 0.02f || telemetry.syncPulseHigh);
    for (int t = 0; t < NUM_TRACKS; ++t) {
        if (telemetry.trackPulse[t] > 0) metersMoving = true;
    }
    bool metersFinished = (!metersMoving && _lastMetersActive);
    bool animDue = (metersMoving || metersFinished) && (now - _lastAnimDrawMs >= 80);

    const ViewDef& vdef = getViewDef(state.view);

    bool needFull = state.dirty || stepChanged || playChanged;
    if (animDue && !state.showHelp && vdef.animCenter) {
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
        } else if (vdef.onDraw) {
            vdef.onDraw(_canvas, _pal, state, telemetry);
        }
        drawBottomStrip(state, telemetry);
        _canvas.pushSprite(&M5Cardputer.Display, 0, 0);
    } else {
        // Fast partial-strip update: push only the 18 px Top Bar + 15 px Bottom Strip (~4x less SPI)
        drawTopBar(state, telemetry);
        drawBottomStrip(state, telemetry);

        M5Cardputer.Display.startWrite();
        M5Cardputer.Display.setClipRect(0, 0, SCREEN_W, 18);
        _canvas.pushSprite(&M5Cardputer.Display, 0, 0);
        M5Cardputer.Display.setClipRect(0, 120, SCREEN_W, SCREEN_H - 120);
        _canvas.pushSprite(&M5Cardputer.Display, 0, 0);
        M5Cardputer.Display.clearClipRect();
        M5Cardputer.Display.endWrite();
    }
    return true;
}

void GuiManager::drawTopBar(const DawState& state, const AudioTelemetry& telemetry) {
    _canvas.fillRect(0, 0, SCREEN_W, 17, _pal.card);
    _canvas.drawFastHLine(0, 17, SCREEN_W, _pal.border);

    // Brand / Live REC armed indicator pill
    if (state.liveRec) {
        _canvas.fillRoundRect(2, 2, 34, 13, 3, _pal.coral);
        _canvas.setTextColor(_pal.bg);
        _canvas.drawString("REC*", 5, 5);
    } else {
        _canvas.fillRoundRect(2, 2, 34, 13, 3, _pal.cyan);
        _canvas.setTextColor(_pal.bg);
        _canvas.drawString("Pond", 6, 5);
    }

    // Pocket-style dot pager + highlighted active view pill (scales cleanly to 7-8 views)
    int tabX = 38;
    for (int i = 0; i < VIEW_COUNT; ++i) {
        const ViewDef& vd = getViewDef(static_cast<ViewMode>(i));
        bool active = (static_cast<int>(state.view) == i);
        if (active) {
            const char* lbl = vd.fullName;
            int len = static_cast<int>(strlen(lbl));
            int pillW = len * 6 + 4;
            if (pillW < 22) pillW = 22;
            if (pillW > 34) pillW = 34;
            _canvas.fillRoundRect(tabX, 2, pillW, 13, 3, _pal.border);
            _canvas.drawFastHLine(tabX + 2, 14, pillW - 4, _pal.cyan);
            _canvas.setTextColor(_pal.text);
            _canvas.drawString(lbl, tabX + (pillW - len * 6) / 2, 5);
            tabX += pillW + 2;
        } else {
            // Subtle tactile pill-dot for inactive views (6 px pitch)
            _canvas.fillRoundRect(tabX + 1, 7, 3, 4, 1, _pal.muted);
            tabX += 6;
        }
    }

    // Compact live Pattern Bank pill (`P1`..`P8`, or amber `>2` when a next-bar jump is queued)
    char pBuf[6];
    if (state.queuedPattern >= 0) {
        snprintf(pBuf, sizeof(pBuf), ">%u", static_cast<unsigned>(state.queuedPattern + 1));
        _canvas.fillRoundRect(116, 2, 19, 13, 2, _pal.amber);
        _canvas.setTextColor(_pal.bg);
        _canvas.drawString(pBuf, 119, 5);
    } else {
        snprintf(pBuf, sizeof(pBuf), "P%u", static_cast<unsigned>(state.currentPlayPattern + 1U));
        _canvas.fillRoundRect(116, 2, 19, 13, 2, _pal.bg);
        _canvas.drawRoundRect(116, 2, 19, 13, 2,
                              state.loopSinglePattern ? _pal.amber : (telemetry.playing ? _pal.mint : _pal.border));
        _canvas.setTextColor(telemetry.playing ? _pal.mint : _pal.text);
        _canvas.drawString(pBuf, 119, 5);
    }

    // Transport glyph: Mint play triangle or Muted stop square
    int tx = 139;
    if (telemetry.playing) {
        _canvas.fillTriangle(tx, 4, tx, 12, tx + 6, 8, _pal.mint);
    } else {
        _canvas.fillRect(tx, 5, 6, 6, _pal.muted);
    }

    // BPM readout
    char buf[16];
    snprintf(buf, sizeof(buf), "%3u", state.bpm);
    _canvas.setTextColor(telemetry.playing ? _pal.amber : _pal.text);
    _canvas.drawString(buf, 147, 5);

    // Compact dual-channel VU bar
    ui::drawVuMini(_canvas, _pal, 169, 4, 34, 9, telemetry.peakL, telemetry.peakR);

    // Core 0 Audio DSP load %
    uint32_t loadPct = 0;
    if (telemetry.blockUs > 0) {
        loadPct = (telemetry.renderUs * 100U) / telemetry.blockUs;
        if (loadPct > 99) loadPct = 99;
    }
    snprintf(buf, sizeof(buf), "%2lu%%", static_cast<unsigned long>(loadPct));
    _canvas.setTextColor(loadPct > 75 ? _pal.coral : _pal.muted);
    _canvas.drawString(buf, 208, 5);

    // Mono ('M' Mint) or Grove G1 PO-SYNC ('P' Amber, flashes White on pulse)
    uint8_t idx = (state.syncMode < SYNC_COUNT) ? static_cast<uint8_t>(state.syncMode) : 0;
    uint16_t badgeCol = (state.syncMode == SYNC_PO_G1)
        ? (telemetry.syncPulseHigh ? _pal.text : _pal.amber)
        : _pal.mint;
    _canvas.setTextColor(badgeCol);
    _canvas.drawString(SYNC_TAGS[idx], 231, 5);
}

void GuiManager::drawHelpOverlay(const DawState& state) {
    const ViewDef& vdef = getViewDef(state.view);

    ui::drawCard(_canvas, _pal, 4, 20, 232, 99, _pal.cyan, 4);

    char title[36];
    snprintf(title, sizeof(title), "HELP: %s VIEW (` to close)", vdef.fullName);
    _canvas.setTextColor(_pal.cyan);
    _canvas.drawString(title, 10, 24);
    _canvas.drawFastHLine(8, 34, 224, _pal.border);

    _canvas.setTextColor(_pal.text);
    int y = 38;
    const int dy = 11;
    for (int i = 0; i < 4; ++i) {
        if (vdef.helpLines[i] && vdef.helpLines[i][0] != '\0') {
            _canvas.drawString(vdef.helpLines[i], 10, y);
        }
        y += dy;
    }

    _canvas.drawFastHLine(8, 86, 224, _pal.border);
    _canvas.setTextColor(_pal.muted);
    _canvas.drawString("GLB: TAB:View SPC:Play Fn+1-4:Trk", 10, 91);
    _canvas.drawString("-/=:Vol Fn+-/=:BPM ESC:Panic", 10, 103);
}

void GuiManager::drawBottomStrip(const DawState& state, const AudioTelemetry& telemetry) {
    _canvas.fillRect(0, 121, SCREEN_W, 14, _pal.card);
    _canvas.drawFastHLine(0, 120, SCREEN_W, _pal.border);

    // High-contrast temporary toast banner (overrides track strip until toastUntilMs expires)
    if (state.toastUntilMs > millis() && state.toastText[0] != '\0') {
        _canvas.fillRect(0, 121, SCREEN_W, 14, _pal.cyan);
        _canvas.setTextColor(_pal.bg);
        _canvas.setTextDatum(middle_center);
        _canvas.drawString(state.toastText, SCREEN_W / 2, 128);
        _canvas.setTextDatum(top_left);
        return;
    }

    // Persistent 4-track mute & trigger activity strip
    int x = 3;
    for (int t = 0; t < NUM_TRACKS; ++t) {
        bool muted = state.tracks[t].muted;
        bool active = (state.activeTrack == t);
        bool pulsing = telemetry.trackPulse[t] > 30;
        uint16_t tCol = trackColor(_pal, t);

        _canvas.fillRoundRect(x, 123, 44, 10, 2, active ? _pal.border : _pal.bg);
        _canvas.fillCircle(x + 5, 128, 2, muted ? _pal.border : (pulsing ? tCol : _pal.muted));

        char lbl[8];
        snprintf(lbl, sizeof(lbl), "%d:%s", t + 1, TRACK_SHORT_NAMES[t]);
        _canvas.setTextColor(muted ? _pal.border : (active ? _pal.text : _pal.muted));
        _canvas.drawString(lbl, x + 10, 124);
        if (muted) {
            _canvas.drawFastHLine(x + 9, 128, 28, _pal.coral);
        }
        x += 47;
    }

    _canvas.setTextColor(_pal.amber);
    _canvas.drawString("`:HLP", 196, 124);
}

} // namespace pond
