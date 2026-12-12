/**
 * @file gui_manager.cpp
 * @brief Core 1 off-screen 8-bit sprite rendering for all 5 POND views, top bar, bottom strip,
 *        and context-sensitive help overlay.
 *
 * All drawing happens into `_canvas` (an in-RAM 240x135 8-bit buffer) first, and is then
 * flushed to the ST7789V2 LCD in a single flicker-free SPI transfer (`pushSprite`).
 */

#include "gui_manager.h"
#include "patch_names.h"

#include <stdio.h>
#include <string.h>

namespace pond {

/**
 * @brief Initializes the LCD display, allocates the 8-bit off-screen sprite, and builds the palette.
 *
 * Notice the RGB channel values (0, 36, 73, 109, 146, 182, 255):
 *   In 8-bit RGB332, Red/Green have 3 bits (8 levels: multiples of ~36.4) and Blue has 2 bits
 *   (4 levels: 0, 85, 170, 255). Picking values that land directly on RGB332 quantization steps
 *   gives crisp, predictable contrast with zero muddy dithering!
 */
bool GuiManager::begin() {
    M5Cardputer.Display.setRotation(1); // Landscape 240x135
    M5Cardputer.Display.setBrightness(200);

    // 8-bit sprite saves 32.4 KB SRAM vs 16-bit (M5GFX expands RGB332 -> RGB565 on SPI push)
    _canvas.setColorDepth(8);
    _spriteReady = (_canvas.createSprite(SCREEN_W, SCREEN_H) != nullptr);

    _colBg       = _canvas.color565(0, 0, 0);
    _colCard     = _canvas.color565(36, 36, 85);
    _colBorder   = _canvas.color565(73, 109, 170);
    _colText     = _canvas.color565(255, 255, 255);
    _colMuted    = _canvas.color565(146, 146, 170);
    _colCyan     = _canvas.color565(0, 255, 255);
    _colCoral    = _canvas.color565(255, 73, 85);
    _colAmber    = _canvas.color565(255, 182, 0);
    _colMint     = _canvas.color565(36, 255, 170);
    _colViolet   = _canvas.color565(182, 109, 255);
    _colWhiteKey = _canvas.color565(255, 255, 255);
    _colBlackKey = _canvas.color565(36, 36, 85);

    return _spriteReady;
}

uint16_t GuiManager::engineColor(EngineType engine) const {
    switch (engine) {
        case ENGINE_JUNO:  return _colCyan;
        case ENGINE_DX7:   return _colAmber;
        case ENGINE_PIANO: return _colMint;
        case ENGINE_DRUMS: return _colCoral;
        default:           return _colCyan;
    }
}

uint16_t GuiManager::trackColor(uint8_t track) const {
    switch (track) {
        case 0: return _colCyan;   // T1 LEAD
        case 1: return _colAmber;  // T2 BASS
        case 2: return _colViolet; // T3 KEYS
        case 3: return _colCoral;  // T4 808 DRUMS
        default: return _colCyan;
    }
}

/**
 * @brief Event-driven dirty-flag frame scheduler.
 *
 * A full 240x135 SPI push takes ~5-7 ms on Core 1. Rather than redrawing blindly at 30 FPS
 * (which would starve keyboard scanning), we only redraw when at least one trigger fires:
 *   1. `state.dirty`  — user pressed a key, edited a step, changed view, or triggered a toast.
 *   2. `stepChanged`  — sequencer advanced to a new 16th-note step (playhead moved).
 *   3. `playChanged`  — transport started or stopped.
 *   4. `toastChanged` — a toast banner just appeared or expired.
 *   5. `animDue`      — VU meters or track LEDs are non-zero AND >= 80 ms (~12 FPS) elapsed.
 */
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

    bool needFull = state.dirty || stepChanged || playChanged;
    // MIX and SYNTH show live activity bars / DSP telemetry inside the center workspace
    if (animDue && !state.showHelp && (state.view == VIEW_MIX || state.view == VIEW_SYNTH)) {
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
        _canvas.fillSprite(_colBg);
        drawTopBar(state, telemetry);
        if (state.showHelp) {
            drawHelpOverlay(state);
        } else {
            switch (state.view) {
                case VIEW_PLAY:  drawPlayView(state, telemetry);  break;
                case VIEW_SEQ:   drawSeqView(state, telemetry);   break;
                case VIEW_DRUM:  drawDrumView(state, telemetry);  break;
                case VIEW_SYNTH: drawSynthView(state, telemetry); break;
                case VIEW_MIX:   drawMixView(state, telemetry);   break;
                default: break;
            }
        }
        drawBottomStrip(state, telemetry);
        // Explicitly pass `&M5Cardputer.Display` (avoids static init order fiasco in `_canvas`)
        _canvas.pushSprite(&M5Cardputer.Display, 0, 0);
    } else {
        // Fast partial-strip update: only redraw & push the 18 px Top Bar + 15 px Bottom Strip
        // (33 rows instead of 135 = ~4x less SPI traffic during meter animations and toast changes!)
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

/**
 * @brief Draws the 18 px top status bar (`y = 0..17`).
 *
 * Left-to-right layout:
 *   `[POND/REC*] [PL SQ DR SY MX] [Play/Stop] [BPM] [VU L/R] [DSP%] [M/S/P]`
 */
void GuiManager::drawTopBar(const DawState& state, const AudioTelemetry& telemetry) {
    _canvas.fillRect(0, 0, SCREEN_W, 17, _colCard);
    _canvas.drawFastHLine(0, 17, SCREEN_W, _colBorder);

    // Brand / Live REC armed indicator pill
    if (state.liveRec) {
        _canvas.fillRoundRect(2, 2, 34, 13, 3, _colCoral);
        _canvas.setTextColor(_colBg);
        _canvas.drawString("REC*", 5, 5);
    } else {
        _canvas.fillRoundRect(2, 2, 34, 13, 3, _colCyan);
        _canvas.setTextColor(_colBg);
        _canvas.drawString("POND", 6, 5);
    }

    // 5 compact view tabs: PL SQ DR SY MX
    int tabX = 39;
    for (int i = 0; i < VIEW_COUNT; ++i) {
        bool active = (static_cast<int>(state.view) == i);
        if (active) {
            _canvas.fillRoundRect(tabX, 2, 18, 13, 2, _colBorder);
            _canvas.drawFastHLine(tabX + 2, 14, 14, _colCyan);
            _canvas.setTextColor(_colText);
        } else {
            _canvas.setTextColor(_colMuted);
        }
        _canvas.drawString(VIEW_SHORT_TABS[i], tabX + 3, 5);
        tabX += 19;
    }

    // Transport glyph: Mint play triangle or Muted stop square
    int tx = 138;
    if (telemetry.playing) {
        _canvas.fillTriangle(tx, 4, tx, 12, tx + 6, 8, _colMint);
    } else {
        _canvas.fillRect(tx, 5, 6, 6, _colMuted);
    }

    // BPM readout
    char buf[16];
    snprintf(buf, sizeof(buf), "%3u", state.bpm);
    _canvas.setTextColor(telemetry.playing ? _colAmber : _colText);
    _canvas.drawString(buf, 147, 5);

    // Compact dual-channel VU bar (in PO-SYNC mode, top bar = L sync pulse, bottom bar = R mono audio)
    drawVuMini(169, 4, 34, 9, telemetry.peakL, telemetry.peakR);

    // Core 0 Audio DSP load % (`renderUs / blockUs * 100`, turns Coral above 75%)
    uint32_t loadPct = 0;
    if (telemetry.blockUs > 0) {
        loadPct = (telemetry.renderUs * 100U) / telemetry.blockUs;
        if (loadPct > 99) loadPct = 99;
    }
    snprintf(buf, sizeof(buf), "%2lu%%", static_cast<unsigned long>(loadPct));
    _canvas.setTextColor(loadPct > 75 ? _colCoral : _colMuted);
    _canvas.drawString(buf, 208, 5);

    // Mono ('M' Mint) or Grove G1 PO-SYNC ('P' Amber, flashes White on pulse)
    uint8_t idx = (state.syncMode < SYNC_COUNT) ? static_cast<uint8_t>(state.syncMode) : 0;
    uint16_t badgeCol = (state.syncMode == SYNC_PO_G1)
        ? (telemetry.syncPulseHigh ? _colText : _colAmber)
        : _colMint;
    _canvas.setTextColor(badgeCol);
    _canvas.drawString(SYNC_TAGS[idx], 231, 5);
    
}

/**
 * @brief Draws a segmented dual-bar (Left top, Right bottom) VU meter inside `(x, y, w, h)`.
 *
 * Colors transition from Mint (0..58%) -> Amber (58..82%) -> Coral (>82% near clipping).
 */
void GuiManager::drawVuMini(int x, int y, int w, int h, float levelL, float levelR) {
    _canvas.fillRect(x, y, w, h, _colBg);
    _canvas.drawRect(x, y, w, h, _colBorder);

    auto drawBar = [&](int by, int bh, float lvl) {
        if (lvl > 1.0f) lvl = 1.0f;
        int fillW = static_cast<int>(lvl * (w - 2));
        for (int px = 0; px < fillW; px += 2) {
            float frac = static_cast<float>(px) / static_cast<float>(w - 2);
            uint16_t col = (frac > 0.82f) ? _colCoral : (frac > 0.58f ? _colAmber : _colMint);
            _canvas.drawFastVLine(x + 1 + px, by, bh, col);
        }
    };
    drawBar(y + 1, 3, levelL);
    drawBar(y + 5, 3, levelR);
}

/**
 * @brief Draws a 2-octave (+ top C) visual piano keyboard highlighting all currently held notes.
 *
 * White keys are drawn first, then black keys are overlaid on top at the gaps between white keys
 * (`BLACK_AFTER[i] == -1` skips E-F and B-C where real pianos have no black key).
 */
void GuiManager::drawPianoKeys(int x, int y, int w, int h, const DawState& state) {
    static const uint8_t WHITE_OFFSETS[15] = {
        0, 2, 4, 5, 7, 9, 11,  12, 14, 16, 17, 19, 21, 23,  24
    };
    static const int8_t BLACK_AFTER[15] = {
        1, 3, -1, 6, 8, 10, -1,  13, 15, -1, 18, 20, 22, -1,  -1
    };

    int baseMidi = (state.octave + 1) * 12;
    int keyW = w / 15;
    int startX = x + (w - keyW * 15) / 2;
    int blackH = (h * 58) / 100;
    int blackW = (keyW * 64) / 100;

    // Pass 1: White keys (C, D, E, F, G, A, B across 2 octaves + high C)
    for (int i = 0; i < 15; ++i) {
        int midi = baseMidi + WHITE_OFFSETS[i];
        bool down = (midi >= 0 && midi < 128 && state.pressedNotes[midi]);
        int kx = startX + i * keyW;
        _canvas.fillRoundRect(kx, y, keyW - 1, h, 2, down ? _colCoral : _colWhiteKey);
        // Label octave anchor C keys (C4, C5, C6...)
        if (i == 0 || i == 7 || i == 14) {
            char cLbl[4];
            snprintf(cLbl, sizeof(cLbl), "C%d", state.octave + (i / 7));
            _canvas.setTextColor(_colBg);
            _canvas.drawString(cLbl, kx + 2, y + h - 9);
        }
    }

    // Pass 2: Black keys (sharps/flats) overlaid on top
    for (int i = 0; i < 14; ++i) {
        if (BLACK_AFTER[i] < 0) continue;
        int midi = baseMidi + BLACK_AFTER[i];
        bool down = (midi >= 0 && midi < 128 && state.pressedNotes[midi]);
        int bx = startX + (i + 1) * keyW - (blackW / 2) - 1;
        _canvas.fillRoundRect(bx, y, blackW, blackH, 2, down ? _colCyan : _colBlackKey);
        _canvas.drawRoundRect(bx, y, blackW, blackH, 2, _colBg);
    }
}

/**
 * @brief Draws 8 MPC-style 808 drum pads (4x2 grid) with keycap hints (`Z..M`, `A`).
 */
void GuiManager::drawDrumPads(int x, int y, int w, int h, const DawState& state) {
    static const char* const PAD_KEYS[NUM_DRUM_LANES] = {"Z", "X", "C", "V", "B", "N", "M", "A"};
    int cols = 4, rows = 2, gap = 3;
    int padW = (w - gap * (cols - 1)) / cols;
    int padH = (h - gap * (rows - 1)) / rows;

    for (int i = 0; i < NUM_DRUM_LANES; ++i) {
        int col = i % cols;
        int row = i / cols;
        int px = x + col * (padW + gap);
        int py = y + row * (padH + gap);
        bool hit = state.pressedNotes[DRUM_LANE_NOTES[i]] != 0;

        _canvas.fillRoundRect(px, py, padW, padH, 3, hit ? _colCoral : _colCard);
        _canvas.drawRoundRect(px, py, padW, padH, 3, hit ? _colAmber : _colBorder);
        _canvas.setTextColor(hit ? _colBg : _colText);
        _canvas.drawString(DRUM_LANE_SHORT[i], px + 5, py + 4);
        _canvas.setTextColor(hit ? _colBg : _colMuted);
        _canvas.drawString(PAD_KEYS[i], px + padW - 9, py + padH - 9);
    }
}

/**
 * @brief Draws `VIEW_PLAY`: Active Track/Patch card (left), Live REC + mini 16-step strip (right),
 *        and playable Piano Keyboard or 808 Drum Pads (bottom).
 */
void GuiManager::drawPlayView(const DawState& state, const AudioTelemetry& telemetry) {
    const TrackConfig& tr = state.tracks[state.activeTrack];
    uint16_t tCol = trackColor(state.activeTrack);

    // Left Card: Active Track, Engine, Patch, Octave, Last Note, Master Vol
    int cx = 3, cy = 20, cw = 136, ch = 50;
    _canvas.fillRoundRect(cx, cy, cw, ch, 4, _colCard);
    _canvas.drawRoundRect(cx, cy, cw, ch, 4, tCol);

    _canvas.fillRoundRect(cx + 4, cy + 4, 46, 12, 2, tCol);
    _canvas.setTextColor(_colBg);
    _canvas.drawString(TRACK_FULL_NAMES[state.activeTrack], cx + 6, cy + 6);

    char buf[32];
    snprintf(buf, sizeof(buf), "O%d", state.octave);
    _canvas.setTextColor(_colMuted);
    _canvas.drawString(buf, cx + 54, cy + 6);

    // Engine mini tag
    _canvas.setTextColor(engineColor(tr.engine));
    _canvas.drawString(ENGINE_SHORT_NAMES[tr.engine], cx + 70, cy + 6);

    // Last note pill
    char noteStr[8];
    formatMidiNote(state.lastNote, noteStr, sizeof(noteStr));
    _canvas.fillRoundRect(cx + cw - 30, cy + 4, 26, 12, 2, _colBg);
    _canvas.setTextColor(_colAmber);
    _canvas.drawString(noteStr, cx + cw - 27, cy + 6);

    // Patch name
    formatPatchLabel(tr.engine, tr.patchIdx, buf, sizeof(buf));
    _canvas.setTextColor(_colText);
    _canvas.drawString(buf, cx + 5, cy + 21);

    // Master Vol bar
    _canvas.setTextColor(_colMuted);
    _canvas.drawString("VOL", cx + 5, cy + 37);
    int vx = cx + 27, vy = cy + 38, vw = 76, vh = 6;
    _canvas.fillRoundRect(vx, vy, vw, vh, 2, _colBg);
    int vFill = static_cast<int>(state.masterVol * (vw - 2));
    if (vFill > 0) _canvas.fillRoundRect(vx + 1, vy + 1, vFill, vh - 2, 1, _colMint);
    snprintf(buf, sizeof(buf), "%d%%", (int)(state.masterVol * 100.0f + 0.5f));
    _canvas.setTextColor(_colText);
    _canvas.drawString(buf, vx + vw + 4, cy + 37);

    // Right Card: Live REC status, Swing readout, and Mini 16-Step activity preview
    int rx = 143, ry = 20, rw = 94, rh = 50;
    _canvas.fillRoundRect(rx, ry, rw, rh, 4, _colCard);
    _canvas.drawRoundRect(rx, ry, rw, rh, 4, state.liveRec ? _colCoral : _colBorder);

    // Live REC status button
    _canvas.fillRoundRect(rx + 4, ry + 4, 44, 12, 2, state.liveRec ? _colCoral : _colBg);
    _canvas.setTextColor(state.liveRec ? _colBg : _colMuted);
    _canvas.drawString(state.liveRec ? "REC ON" : "ENT:RC", rx + 7, ry + 6);

    // Swing readout
    snprintf(buf, sizeof(buf), "SW%u", state.swingPct);
    _canvas.setTextColor(_colAmber);
    _canvas.drawString(buf, rx + 53, ry + 6);

    // 16-step mini activity preview for active track (2 rows of 8 steps, grouped in 4s)
    for (int s = 0; s < NUM_STEPS; ++s) {
        int col = s % 8;
        int row = s / 8;
        int px = rx + 5 + col * 10 + (col >= 4 ? 3 : 0);
        int py = ry + 21 + row * 12;
        bool hasHit = (state.activeTrack < NUM_MELODIC_TRACKS)
            ? (state.pattern.melodic[state.activeTrack][s].note > 0)
            : (state.pattern.drumMask[s] != 0);
        bool isHead = (telemetry.playing && telemetryStep(telemetry) == s);
        uint16_t fill = hasHit ? tCol : _colBg;
        _canvas.fillRect(px, py, 8, 9, fill);
        _canvas.drawRect(px, py, 8, 9, isHead ? _colText : _colBorder);
    }

    // Bottom Playable Surface: Drum pads for Track 4, Piano keyboard for Tracks 1..3
    if (state.activeTrack == DRUM_TRACK) {
        drawDrumPads(3, 74, 234, 44, state);
    } else {
        drawPianoKeys(3, 74, 234, 44, state);
    }
}

/**
 * @brief Draws `VIEW_SEQ`: Step inspector header + 3 melodic tracks x 16 steps + compact drum bar.
 *
 * Notice `(s / 4) * 3` adds a 3 px visual beat separator after every 4 steps (quarter-note groups).
 * Accent is drawn as a white top-left dot; Slide is drawn as a white bottom underline.
 */
void GuiManager::drawSeqView(const DawState& state, const AudioTelemetry& telemetry) {
    // Top step inspector strip
    const MelodicStep& cur = state.pattern.melodic[state.seqTrack][state.seqStep];
    char nStr[8], info[48];
    formatMidiNote(cur.note, nStr, sizeof(nStr));
    snprintf(info, sizeof(info), "T%u S%02u %-3s G:%u%% %s%s",
             state.seqTrack + 1,
             state.seqStep + 1,
             nStr,
             cur.gate * 25U,
             (cur.flags & STEP_ACCENT) ? "ACC " : "",
             (cur.flags & STEP_SLIDE)  ? "SLD"  : "");

    _canvas.fillRect(0, 18, SCREEN_W, 13, _colBg);
    _canvas.setTextColor(trackColor(state.seqTrack));
    _canvas.drawString(info, 4, 21);
    _canvas.setTextColor(_colMuted);
    _canvas.drawString("Keys=Note", 180, 21);

    // 3 Melodic Tracks x 16 Steps
    int gridX = 28;
    int gridY = 33;
    int cellW = 12;
    int cellH = 22;

    for (int t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        int ry = gridY + t * (cellH + 3);
        uint16_t tCol = trackColor(t);
        bool muted = state.tracks[t].muted;

        _canvas.fillRoundRect(2, ry + 2, 23, cellH - 4, 2, muted ? _colBorder : tCol);
        _canvas.setTextColor(_colBg);
        _canvas.drawString(TRACK_SHORT_NAMES[t], 7, ry + 7);

        for (int s = 0; s < NUM_STEPS; ++s) {
            int px = gridX + s * cellW + (s / 4) * 3;
            const MelodicStep& ms = state.pattern.melodic[t][s];
            bool on = ms.note > 0;
            bool isCursor = (t == state.seqTrack && s == state.seqStep);
            bool isHead = (telemetry.playing && telemetryStep(telemetry) == s);

            uint16_t bg = (s % 4 == 0) ? _colCard : _colBg; // Subtle highlight on beats 1, 5, 9, 13
            if (on) bg = muted ? _colBorder : tCol;

            _canvas.fillRoundRect(px, ry, cellW - 1, cellH, 2, bg);

            // Accent (top-left square) and Slide (bottom underline) micro-markers
            if (on && (ms.flags & STEP_ACCENT)) {
                _canvas.fillRect(px + 2, ry + 2, 3, 3, _colText);
            }
            if (on && (ms.flags & STEP_SLIDE)) {
                _canvas.drawFastHLine(px + 2, ry + cellH - 3, cellW - 5, _colText);
            }

            // Show short 2-char note name ("C", "F#", ...) inside active cell
            if (on) {
                char sn[4];
                formatMidiShort(ms.note, sn, sizeof(sn));
                _canvas.setTextColor(_colBg);
                _canvas.drawString(sn, px + 1, ry + 7);
            }

            // Playhead (Mint) & Edit Cursor (White + Amber double border) outlines
            if (isCursor) {
                _canvas.drawRoundRect(px, ry, cellW - 1, cellH, 2, _colText);
                _canvas.drawRect(px + 1, ry + 1, cellW - 3, cellH - 2, _colAmber);
            } else if (isHead) {
                _canvas.drawRoundRect(px, ry, cellW - 1, cellH, 2, _colMint);
            } else {
                _canvas.drawRoundRect(px, ry, cellW - 1, cellH, 2, _colBorder);
            }
        }
    }

    // Compact 808 Drum reference strip at bottom of SEQ view (read-only overview)
    int dy = 109;
    _canvas.setTextColor(_colCoral);
    _canvas.drawString("DR", 6, dy + 1);
    for (int s = 0; s < NUM_STEPS; ++s) {
        int px = gridX + s * cellW + (s / 4) * 3;
        bool hit = state.pattern.drumMask[s] != 0;
        bool isHead = (telemetry.playing && telemetryStep(telemetry) == s);
        _canvas.fillRect(px, dy, cellW - 1, 8, hit ? _colCoral : _colCard);
        if (isHead) _canvas.drawRect(px, dy, cellW - 1, 8, _colText);
    }
}

/**
 * @brief Draws `VIEW_DRUM`: 8-lane x 16-step TR-808 drum matrix.
 *
 * Normal hits render in their lane's group color (Kick=Coral, Snare/Clap=Amber,
 * Hats=Cyan, Tom/Cowbell/Maracas=Violet); Accented hits pop in bright white (`_colText`).
 */
void GuiManager::drawDrumView(const DawState& state, const AudioTelemetry& telemetry) {
    // Top inspector header
    char hdr[48];
    uint8_t bit = static_cast<uint8_t>(1U << state.drumLane);
    bool curHit = (state.pattern.drumMask[state.drumStep] & bit) != 0;
    bool curAcc = (state.pattern.drumAccent[state.drumStep] & bit) != 0;
    snprintf(hdr, sizeof(hdr), "808 %s S%02u %s",
             DRUM_LANE_SHORT[state.drumLane],
             state.drumStep + 1,
             curHit ? (curAcc ? "ACCENT" : "HIT") : "---");
    _canvas.setTextColor(_colCoral);
    _canvas.drawString(hdr, 4, 20);
    _canvas.setTextColor(_colMuted);
    _canvas.drawString("ENT:Hit a:Acc 1-8:Pad", 112, 20);

    // 8 Lanes x 16 Steps matrix
    int gridX = 24;
    int gridY = 30;
    int cellW = 12;
    int rowH = 11;

    for (int l = 0; l < NUM_DRUM_LANES; ++l) {
        int ry = gridY + l * rowH;
        uint8_t lBit = static_cast<uint8_t>(1U << l);
        bool selLane = (l == state.drumLane);

        // Color-code drum families: BD=Coral, SD/CP=Amber, CH/OH=Cyan, LT/CB/MA=Violet
        uint16_t lCol = (l == 0) ? _colCoral
                      : (l <= 2) ? _colAmber
                      : (l <= 4) ? _colCyan
                      :            _colViolet;

        if (selLane) {
            _canvas.fillRect(2, ry, 20, rowH - 1, lCol);
            _canvas.setTextColor(_colBg);
        } else {
            _canvas.setTextColor(lCol);
        }
        _canvas.drawString(DRUM_LANE_SHORT[l], 5, ry + 1);

        for (int s = 0; s < NUM_STEPS; ++s) {
            int px = gridX + s * cellW + (s / 4) * 3;
            bool hit = (state.pattern.drumMask[s] & lBit) != 0;
            bool acc = (state.pattern.drumAccent[s] & lBit) != 0;
            bool isCursor = (l == state.drumLane && s == state.drumStep);
            bool isHead = (telemetry.playing && telemetryStep(telemetry) == s);

            uint16_t fill = (s % 4 == 0) ? _colCard : _colBg;
            if (hit) fill = acc ? _colText : lCol;

            _canvas.fillRect(px, ry, cellW - 2, rowH - 2, fill);

            if (isCursor) {
                _canvas.drawRect(px, ry, cellW - 2, rowH - 2, _colAmber);
            } else if (isHead) {
                _canvas.drawRect(px, ry, cellW - 2, rowH - 2, _colMint);
            } else {
                _canvas.drawRect(px, ry, cellW - 2, rowH - 2, _colBorder);
            }
        }
    }
}

/**
 * @brief Draws `VIEW_SYNTH`: 3 melodic track engine/patch cards (with the selected track expanded
 *        to show live Filter Type, Cutoff, and Resonance bars) + bottom system telemetry bar.
 *
 * Bottom strip shows Swing %, Output Mode (`MONO`/`STER`/`SYNC`), Core 0 DSP render time vs.
 * block budget (`renderUs / blockUs`), and free internal SRAM in KB.
 */
void GuiManager::drawSynthView(const DawState& state, const AudioTelemetry& telemetry) {
    // Expand the selected melodic track (defaulting to T1 if T4 808 is active globally)
    int selTrack = (state.activeTrack < NUM_MELODIC_TRACKS) ? state.activeTrack : 0;
    int ry = 20;

    for (int t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        bool sel = (t == selTrack);
        int cardH = sel ? 38 : 18;
        const TrackConfig& tr = state.tracks[t];
        uint16_t tCol = trackColor(t);

        _canvas.fillRoundRect(4, ry, 232, cardH, 3, _colCard);
        _canvas.drawRoundRect(4, ry, 232, cardH, 3, sel ? tCol : _colBorder);

        // Row 1: Track badge, Engine badge, Patch label, (compact filter tag on unselected rows)
        _canvas.fillRoundRect(8, ry + 3, 46, 12, 2, sel ? tCol : _colBorder);
        _canvas.setTextColor(_colBg);
        _canvas.drawString(TRACK_FULL_NAMES[t], 10, ry + 5);

        _canvas.fillRoundRect(57, ry + 3, 30, 12, 2, engineColor(tr.engine));
        _canvas.setTextColor(_colBg);
        _canvas.drawString(ENGINE_SHORT_NAMES[tr.engine], 60, ry + 5);

        char lbl[32];
        formatPatchLabel(tr.engine, tr.patchIdx, lbl, sizeof(lbl));
        if (!sel && strlen(lbl) > 17) lbl[17] = '\0'; // Keep clear of right-side filter badge
        _canvas.setTextColor(sel ? _colText : _colMuted);
        _canvas.drawString(lbl, 91, ry + 5);

        uint8_t ftIdx = (tr.filterType < FLT_COUNT) ? static_cast<uint8_t>(tr.filterType) : 0;
        if (!sel) {
            // Compact filter badge on collapsed tracks ("PTCH" until overridden)
            if (!tr.filterOverride) {
                _canvas.setTextColor(_colBorder);
                _canvas.drawString("PTCH", 206, ry + 5);
            } else {
                _canvas.setTextColor(tr.filterType == FLT_NONE ? _colBorder : _colAmber);
                _canvas.drawString(FILTER_SHORT_NAMES[ftIdx], 206, ry + 5);
            }
        } else {
            // Row 2 (selected track): Honest Filter Type pill + Cutoff & Resonance bars
            // While `filterOverride == false`, show "PTCH" + neutral bars so we never claim
            // cutoff/Q numbers that the loaded factory Juno/DX7 patch isn't actually using.
            bool fltActive = tr.filterOverride && (tr.filterType != FLT_NONE);

            // Filter Type pill ([PTCH] muted until user overrides, then [LP24]/[HPF]/...)
            _canvas.fillRoundRect(8, ry + 20, 30, 13, 2, fltActive ? _colAmber : _colBg);
            _canvas.setTextColor(fltActive ? _colBg : _colMuted);
            _canvas.drawString(tr.filterOverride ? FILTER_SHORT_NAMES[ftIdx] : "PTCH", 11, ry + 23);

            // Cutoff bar (C) + Hz/kHz readout
            _canvas.setTextColor(fltActive ? _colCyan : _colMuted);
            _canvas.drawString("C", 42, ry + 23);
            _canvas.fillRect(50, ry + 22, 52, 9, _colBg);
            _canvas.drawRect(50, ry + 22, 52, 9, _colBorder);
            if (tr.filterOverride) {
                int cutW = static_cast<int>(tr.cutoff * 50.0f);
                if (cutW > 0) {
                    _canvas.fillRect(51, ry + 23, cutW, 7, fltActive ? _colCyan : _colBorder);
                }
                float hz = cutoffNormToHz(tr.cutoff);
                char vBuf[10];
                if (hz >= 1000.0f) {
                    snprintf(vBuf, sizeof(vBuf), "%.1fk", hz / 1000.0f);
                } else {
                    snprintf(vBuf, sizeof(vBuf), "%dH", static_cast<int>(hz + 0.5f));
                }
                _canvas.setTextColor(fltActive ? _colText : _colMuted);
                _canvas.drawString(vBuf, 105, ry + 23);
            } else {
                _canvas.setTextColor(_colMuted);
                _canvas.drawString("----", 105, ry + 23);
            }

            // Resonance bar (R) + Q readout
            _canvas.setTextColor(fltActive ? _colCoral : _colMuted);
            _canvas.drawString("R", 142, ry + 23);
            _canvas.fillRect(150, ry + 22, 48, 9, _colBg);
            _canvas.drawRect(150, ry + 22, 48, 9, _colBorder);
            if (tr.filterOverride) {
                int resW = static_cast<int>(tr.resonance * 46.0f);
                if (resW > 0) {
                    _canvas.fillRect(151, ry + 23, resW, 7, fltActive ? _colCoral : _colBorder);
                }
                char vBuf[10];
                snprintf(vBuf, sizeof(vBuf), "Q%.1f", resonanceNormToQ(tr.resonance));
                _canvas.setTextColor(fltActive ? _colText : _colMuted);
                _canvas.drawString(vBuf, 201, ry + 23);
            } else {
                _canvas.setTextColor(_colMuted);
                _canvas.drawString("----", 201, ry + 23);
            }
        }

        ry += cardH + 2;
    }

    // Bottom System / Audio Config Strip
    _canvas.fillRoundRect(4, 100, 232, 18, 3, _colCard);
    _canvas.drawRoundRect(4, 100, 232, 18, 3, _colBorder);
    uint8_t sIdx = (state.syncMode < SYNC_COUNT) ? static_cast<uint8_t>(state.syncMode) : 0;
    char sys[56];
    snprintf(sys, sizeof(sys), "SWG:%u%% SYN:%s DSP:%lu/%luu RAM:%luK",
             state.swingPct,
             SYNC_NAMES[sIdx],
             static_cast<unsigned long>(telemetry.renderUs),
             static_cast<unsigned long>(telemetry.blockUs),
             static_cast<unsigned long>(telemetry.freeHeapBytes / 1024U));
    _canvas.setTextColor(_colCyan);
    _canvas.drawString(sys, 8, 105);
}

/**
 * @brief Draws `VIEW_MIX`: 4 vertical channel strips with volume fader, live activity bar, and mute badge.
 */
void GuiManager::drawMixView(const DawState& state, const AudioTelemetry& telemetry) {
    int stripW = 55, gap = 4, startX = 4;

    for (int t = 0; t < NUM_TRACKS; ++t) {
        int sx = startX + t * (stripW + gap);
        int sy = 20, sh = 98;
        bool muted = state.tracks[t].muted;
        bool sel = (t == state.mixTrack);
        uint16_t col = trackColor(t);

        _canvas.fillRoundRect(sx, sy, stripW, sh, 4, _colCard);
        _canvas.drawRoundRect(sx, sy, stripW, sh, 4, sel ? _colText : (muted ? _colBorder : col));

        _canvas.setTextColor(muted ? _colMuted : col);
        _canvas.drawString(TRACK_FULL_NAMES[t], sx + 5, sy + 5);

        // Vertical Volume Fader (grows upward from bottom of fader slot)
        int fx = sx + 12, fy = sy + 18, fh = 55;
        _canvas.fillRoundRect(fx, fy, 11, fh, 2, _colBg);
        int fillH = static_cast<int>(state.tracks[t].volume * (fh - 2));
        if (fillH > 0) {
            _canvas.fillRoundRect(fx + 1, fy + fh - 1 - fillH, 9, fillH, 1, muted ? _colBorder : col);
        }

        // Live per-track trigger pulse activity bar
        int mx = sx + 30;
        _canvas.fillRoundRect(mx, fy, 8, fh, 2, _colBg);
        int mH = (telemetry.trackPulse[t] * (fh - 2)) / 255;
        if (mH > 0) {
            _canvas.fillRoundRect(mx + 1, fy + fh - 1 - mH, 6, mH, 1, _colMint);
        }

        // Mute / volume % badge at bottom of strip
        _canvas.fillRoundRect(sx + 6, sy + sh - 18, stripW - 12, 13, 2, muted ? _colCoral : _colBg);
        _canvas.setTextColor(muted ? _colBg : _colText);
        char mLbl[10];
        snprintf(mLbl, sizeof(mLbl), muted ? "[%d]MUT" : "[%d]%2d%%",
                 t + 1, (int)(state.tracks[t].volume * 99.0f));
        _canvas.drawString(mLbl, sx + 8, sy + sh - 15);
    }
}

/**
 * @brief Draws the context-sensitive hotkey cheat-sheet overlay (toggled with backtick `` ` ``).
 */
void GuiManager::drawHelpOverlay(const DawState& state) {
    _canvas.fillRoundRect(4, 20, 232, 99, 4, _colCard);
    _canvas.drawRoundRect(4, 20, 232, 99, 4, _colCyan);

    char title[32];
    snprintf(title, sizeof(title), "HELP: %s VIEW (` to close)", VIEW_NAMES[state.view]);
    _canvas.setTextColor(_colCyan);
    _canvas.drawString(title, 10, 24);
    _canvas.drawFastHLine(8, 34, 224, _colBorder);

    _canvas.setTextColor(_colText);
    int y = 38;
    const int dy = 11;
    switch (state.view) {
        case VIEW_PLAY:
            _canvas.drawString("Z-M / Q-P : Play notes (or 808 pads)", 10, y); y += dy;
            _canvas.drawString("ENTER     : Toggle LIVE REC arm", 10, y); y += dy;
            _canvas.drawString(", / .     : Prev / Next Patch", 10, y); y += dy;
            _canvas.drawString("'  [/]    : Engine / Octave", 10, y); y += dy;
            break;
        case VIEW_SEQ:
            _canvas.drawString(", / ; .   : Move Step / Track cursor", 10, y); y += dy;
            _canvas.drawString("Z-M / Q-P : Write note + next step", 10, y); y += dy;
            _canvas.drawString("ENT / BS  : Toggle / Clear step", 10, y); y += dy;
            _canvas.drawString("[/] a l k : Pitch / Acc / Sld / Gate", 10, y); y += dy;
            break;
        case VIEW_DRUM:
            _canvas.drawString(", / ; .   : Move Step / Drum lane", 10, y); y += dy;
            _canvas.drawString("ENT / Z   : Toggle drum hit", 10, y); y += dy;
            _canvas.drawString("a / 1-8   : Accent / Audition lane", 10, y); y += dy;
            _canvas.drawString("BS / DEL  : Clear cell / Clear lane", 10, y); y += dy;
            break;
        case VIEW_SYNTH:
            _canvas.drawString(";/. ,// ' : Track / Patch / Engine", 10, y); y += dy;
            _canvas.drawString("q/w  a/s  : Filter Cutoff / Res", 10, y); y += dy;
            _canvas.drawString("x / Sh+x  : Filter Type / Reset", 10, y); y += dy;
            _canvas.drawString("[/]  o    : Swing / PO-Sync G1", 10, y); y += dy;
            break;
        case VIEW_MIX:
            _canvas.drawString(", / /     : Select channel strip", 10, y); y += dy;
            _canvas.drawString("; / .     : Channel Volume Up/Down", 10, y); y += dy;
            _canvas.drawString("1-4 / s   : Mute track / Solo", 10, y); y += dy;
            _canvas.drawString("o / [/]   : PO-Sync G1 / Swing", 10, y); y += dy;
            break;
        default: break;
    }

    _canvas.drawFastHLine(8, 86, 224, _colBorder);
    _canvas.setTextColor(_colMuted);
    _canvas.drawString("GLB: TAB:View SPC:Play Fn+1-4:Trk", 10, 91);
    _canvas.drawString("-/=:Vol Fn+-/=:BPM ESC:Panic", 10, 103);
}

/**
 * @brief Draws the 15 px bottom strip (`y = 120..134`).
 *
 * Normally shows a persistent 4-track status bar with live trigger dots and mute strikethroughs
 * (inspired by MiniAcid). Whenever a toast is active (`state.toastUntilMs > millis()`), the
 * full strip temporarily flips to a high-contrast Cyan notification banner.
 */
void GuiManager::drawBottomStrip(const DawState& state, const AudioTelemetry& telemetry) {
    _canvas.fillRect(0, 121, SCREEN_W, 14, _colCard);
    _canvas.drawFastHLine(0, 120, SCREEN_W, _colBorder);

    // High-contrast temporary toast banner (overrides track strip until toastUntilMs expires)
    if (state.toastUntilMs > millis() && state.toastText[0] != '\0') {
        _canvas.fillRect(0, 121, SCREEN_W, 14, _colCyan);
        _canvas.setTextColor(_colBg);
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
        uint16_t tCol = trackColor(t);

        _canvas.fillRoundRect(x, 123, 44, 10, 2, active ? _colBorder : _colBg);
        _canvas.fillCircle(x + 5, 128, 2, muted ? _colBorder : (pulsing ? tCol : _colMuted));

        char lbl[8];
        snprintf(lbl, sizeof(lbl), "%d:%s", t + 1, TRACK_SHORT_NAMES[t]);
        _canvas.setTextColor(muted ? _colBorder : (active ? _colText : _colMuted));
        _canvas.drawString(lbl, x + 10, 124);
        if (muted) {
            _canvas.drawFastHLine(x + 9, 128, 28, _colCoral); // Red strikethrough on muted tracks
        }
        x += 47;
    }

    // Help hint on right edge
    _canvas.setTextColor(_colAmber);
    _canvas.drawString("`:HLP", 196, 124);
}

} // namespace pond
