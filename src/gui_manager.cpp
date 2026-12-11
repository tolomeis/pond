#include "gui_manager.h"
#include "patch_names.h"

#include <stdio.h>

namespace pond {

bool GuiManager::begin() {
    M5Cardputer.Display.setRotation(1);
    M5Cardputer.Display.setBrightness(200);

    // 8-bit sprite uses 32.4 KB and pushes 2x faster over SPI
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
        case 0: return _colCyan;
        case 1: return _colAmber;
        case 2: return _colViolet;
        case 3: return _colCoral;
        default: return _colCyan;
    }
}

bool GuiManager::renderIfNeeded(DawState& state, const AudioTelemetry& telemetry) {
    if (!_spriteReady) return false;

    uint32_t now = millis();
    bool toastActive = (state.toastUntilMs > now && state.toastText[0] != '\0');
    bool stepChanged = (telemetry.playing && telemetry.currentStep != _lastStep);
    bool playChanged = (telemetry.playing != _lastPlaying);
    bool toastChanged = (toastActive != _lastToastActive);

    // Lightweight ~12 FPS refresh only while meters/pulses are actively moving
    bool metersMoving = (telemetry.peakL > 0.02f || telemetry.peakR > 0.02f);
    for (int t = 0; t < NUM_TRACKS; ++t) {
        if (telemetry.trackPulse[t] > 0) metersMoving = true;
    }
    bool animDue = metersMoving && (now - _lastAnimDrawMs >= 80);

    if (!state.dirty && !stepChanged && !playChanged && !toastChanged && !animDue) {
        return false;
    }

    state.dirty = false;
    _lastStep = telemetry.currentStep;
    _lastPlaying = telemetry.playing;
    _lastToastActive = toastActive;
    _lastAnimDrawMs = now;

    _canvas.fillSprite(_colBg);
    _canvas.setTextSize(1);
    _canvas.setTextDatum(top_left);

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
    _canvas.pushSprite(&M5Cardputer.Display, 0, 0);
    return true;
}

void GuiManager::drawTopBar(const DawState& state, const AudioTelemetry& telemetry) {
    _canvas.fillRect(0, 0, SCREEN_W, 17, _colCard);
    _canvas.drawFastHLine(0, 17, SCREEN_W, _colBorder);

    // Brand / REC indicator pill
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

    // Transport glyph
    int tx = 138;
    if (telemetry.playing) {
        _canvas.fillTriangle(tx, 4, tx, 12, tx + 6, 8, _colMint);
    } else {
        _canvas.fillRect(tx, 5, 6, 6, _colMuted);
    }

    // BPM
    char buf[16];
    snprintf(buf, sizeof(buf), "%3u", state.bpm);
    _canvas.setTextColor(telemetry.playing ? _colAmber : _colText);
    _canvas.drawString(buf, 147, 5);

    // Compact VU bar
    drawVuMini(169, 4, 34, 9, telemetry.peakL, telemetry.peakR);

    // Core 0 Audio DSP load %
    uint32_t loadPct = 0;
    if (telemetry.blockUs > 0) {
        loadPct = (telemetry.renderUs * 100U) / telemetry.blockUs;
        if (loadPct > 99) loadPct = 99;
    }
    snprintf(buf, sizeof(buf), "%2lu%%", static_cast<unsigned long>(loadPct));
    _canvas.setTextColor(loadPct > 75 ? _colCoral : _colMuted);
    _canvas.drawString(buf, 208, 5);

    // Mono / Stereo / PO-SYNC 1-char tag
    const uint16_t modeColors[OUT_COUNT] = {_colMint, _colCyan, _colAmber};
    uint8_t idx = static_cast<uint8_t>(state.outputMode);
    _canvas.setTextColor(modeColors[idx]);
    _canvas.drawString(MODE_TAGS[idx], 231, 5);
    
}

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

    for (int i = 0; i < 15; ++i) {
        int midi = baseMidi + WHITE_OFFSETS[i];
        bool down = (midi >= 0 && midi < 128 && state.pressedNotes[midi]);
        int kx = startX + i * keyW;
        _canvas.fillRoundRect(kx, y, keyW - 1, h, 2, down ? _colCoral : _colWhiteKey);
        if (i == 0 || i == 7 || i == 14) {
            char cLbl[4];
            snprintf(cLbl, sizeof(cLbl), "C%d", state.octave + (i / 7));
            _canvas.setTextColor(_colBg);
            _canvas.drawString(cLbl, kx + 2, y + h - 9);
        }
    }

    for (int i = 0; i < 14; ++i) {
        if (BLACK_AFTER[i] < 0) continue;
        int midi = baseMidi + BLACK_AFTER[i];
        bool down = (midi >= 0 && midi < 128 && state.pressedNotes[midi]);
        int bx = startX + (i + 1) * keyW - (blackW / 2) - 1;
        _canvas.fillRoundRect(bx, y, blackW, blackH, 2, down ? _colCyan : _colBlackKey);
        _canvas.drawRoundRect(bx, y, blackW, blackH, 2, _colBg);
    }
}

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

void GuiManager::drawPlayView(const DawState& state, const AudioTelemetry& telemetry) {
    const TrackConfig& tr = state.tracks[state.activeTrack];
    uint16_t tCol = trackColor(state.activeTrack);

    // Left Card: Active Track, Engine, Patch, Octave, Note, Vol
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

    // Right Card (reclaimed from scope): Groove Transport + Live REC + Mini 16-Step Strip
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

    // 16-step mini activity preview for active track (2 rows of 8)
    for (int s = 0; s < NUM_STEPS; ++s) {
        int col = s % 8;
        int row = s / 8;
        int px = rx + 5 + col * 10 + (col >= 4 ? 3 : 0);
        int py = ry + 21 + row * 12;
        bool hasHit = (state.activeTrack < NUM_MELODIC_TRACKS)
            ? (state.pattern.melodic[state.activeTrack][s].note > 0)
            : (state.pattern.drumMask[s] != 0);
        bool isHead = (telemetry.playing && telemetry.currentStep == s);
        uint16_t fill = hasHit ? tCol : _colBg;
        _canvas.fillRect(px, py, 8, 9, fill);
        _canvas.drawRect(px, py, 8, 9, isHead ? _colText : _colBorder);
    }

    // Bottom Playable Surface
    if (state.activeTrack == 3) {
        drawDrumPads(3, 74, 234, 44, state);
    } else {
        drawPianoKeys(3, 74, 234, 44, state);
    }
}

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
            bool isHead = (telemetry.playing && telemetry.currentStep == s);

            uint16_t bg = (s % 4 == 0) ? _colCard : _colBg;
            if (on) bg = muted ? _colBorder : tCol;

            _canvas.fillRoundRect(px, ry, cellW - 1, cellH, 2, bg);

            // Accent / Slide micro-markers
            if (on && (ms.flags & STEP_ACCENT)) {
                _canvas.fillRect(px + 2, ry + 2, 3, 3, _colText);
            }
            if (on && (ms.flags & STEP_SLIDE)) {
                _canvas.drawFastHLine(px + 2, ry + cellH - 3, cellW - 5, _colText);
            }

            // Show short note name inside active cell
            if (on) {
                char sn[4];
                formatMidiShort(ms.note, sn, sizeof(sn));
                _canvas.setTextColor(_colBg);
                _canvas.drawString(sn, px + 1, ry + 7);
            }

            // Playhead & Cursor outlines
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

    // Compact 808 Drum reference strip at bottom of SEQ view
    int dy = 109;
    _canvas.setTextColor(_colCoral);
    _canvas.drawString("DR", 6, dy + 1);
    for (int s = 0; s < NUM_STEPS; ++s) {
        int px = gridX + s * cellW + (s / 4) * 3;
        bool hit = state.pattern.drumMask[s] != 0;
        bool isHead = (telemetry.playing && telemetry.currentStep == s);
        _canvas.fillRect(px, dy, cellW - 1, 8, hit ? _colCoral : _colCard);
        if (isHead) _canvas.drawRect(px, dy, cellW - 1, 8, _colText);
    }
}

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

    static const uint16_t LANE_COLS[NUM_DRUM_LANES] = {
        0, 0, 0, 0, 0, 0, 0, 0
    };
    (void)LANE_COLS;

    for (int l = 0; l < NUM_DRUM_LANES; ++l) {
        int ry = gridY + l * rowH;
        uint8_t lBit = static_cast<uint8_t>(1U << l);
        bool selLane = (l == state.drumLane);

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
            bool isHead = (telemetry.playing && telemetry.currentStep == s);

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

void GuiManager::drawSynthView(const DawState& state, const AudioTelemetry& telemetry) {
    // 3 Melodic Track Patch Selectors
    for (int t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        int ry = 21 + t * 26;
        bool sel = (state.activeTrack == t);
        const TrackConfig& tr = state.tracks[t];
        uint16_t tCol = trackColor(t);

        _canvas.fillRoundRect(4, ry, 232, 23, 3, _colCard);
        _canvas.drawRoundRect(4, ry, 232, 23, 3, sel ? tCol : _colBorder);

        _canvas.fillRoundRect(8, ry + 4, 46, 15, 2, sel ? tCol : _colBorder);
        _canvas.setTextColor(_colBg);
        _canvas.drawString(TRACK_FULL_NAMES[t], 10, ry + 8);

        _canvas.fillRoundRect(58, ry + 4, 34, 15, 2, engineColor(tr.engine));
        _canvas.setTextColor(_colBg);
        _canvas.drawString(ENGINE_SHORT_NAMES[tr.engine], 61, ry + 8);

        char lbl[32];
        formatPatchLabel(tr.engine, tr.patchIdx, lbl, sizeof(lbl));
        _canvas.setTextColor(sel ? _colText : _colMuted);
        _canvas.drawString(lbl, 97, ry + 8);
    }

    // Bottom System / Audio Config Strip
    _canvas.fillRoundRect(4, 100, 232, 18, 3, _colCard);
    _canvas.drawRoundRect(4, 100, 232, 18, 3, _colBorder);
    char sys[56];
    snprintf(sys, sizeof(sys), "SWG:%u%% OUT:%s DSP:%lu/%luu RAM:%luK",
             state.swingPct,
             MODE_NAMES[static_cast<uint8_t>(state.outputMode)],
             static_cast<unsigned long>(telemetry.renderUs),
             static_cast<unsigned long>(telemetry.blockUs),
             static_cast<unsigned long>(telemetry.freeHeapBytes / 1024U));
    _canvas.setTextColor(_colCyan);
    _canvas.drawString(sys, 8, 105);
}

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

        // Vertical Fader
        int fx = sx + 12, fy = sy + 18, fh = 55;
        _canvas.fillRoundRect(fx, fy, 11, fh, 2, _colBg);
        int fillH = static_cast<int>(state.tracks[t].volume * (fh - 2));
        if (fillH > 0) {
            _canvas.fillRoundRect(fx + 1, fy + fh - 1 - fillH, 9, fillH, 1, muted ? _colBorder : col);
        }

        // Live activity bar
        int mx = sx + 30;
        _canvas.fillRoundRect(mx, fy, 8, fh, 2, _colBg);
        int mH = (telemetry.trackPulse[t] * (fh - 2)) / 255;
        if (mH > 0) {
            _canvas.fillRoundRect(mx + 1, fy + fh - 1 - mH, 6, mH, 1, _colMint);
        }

        // Mute badge
        _canvas.fillRoundRect(sx + 6, sy + sh - 18, stripW - 12, 13, 2, muted ? _colCoral : _colBg);
        _canvas.setTextColor(muted ? _colBg : _colText);
        char mLbl[10];
        snprintf(mLbl, sizeof(mLbl), muted ? "[%d]MUT" : "[%d]%2d%%",
                 t + 1, (int)(state.tracks[t].volume * 99.0f));
        _canvas.drawString(mLbl, sx + 8, sy + sh - 15);
    }
}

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
            _canvas.drawString("; / .     : Select track (T1-T3)", 10, y); y += dy;
            _canvas.drawString(", / /  '  : Patch / Engine cycle", 10, y); y += dy;
            _canvas.drawString("[ / ]     : Groove Swing (50-75%)", 10, y); y += dy;
            _canvas.drawString("o         : Mono / Stereo / PO-SYNC", 10, y); y += dy;
            break;
        case VIEW_MIX:
            _canvas.drawString(", / /     : Select channel strip", 10, y); y += dy;
            _canvas.drawString("; / .     : Channel Volume Up/Down", 10, y); y += dy;
            _canvas.drawString("1-4 / s   : Mute track / Solo", 10, y); y += dy;
            _canvas.drawString("o / [/]   : Mono-Stereo / Swing", 10, y); y += dy;
            break;
        default: break;
    }

    _canvas.drawFastHLine(8, 86, 224, _colBorder);
    _canvas.setTextColor(_colMuted);
    _canvas.drawString("GLB: TAB:View SPC:Play Fn+1-4:Trk", 10, 91);
    _canvas.drawString("-/=:Vol Fn+-/=:BPM ESC:Panic", 10, 103);
}

void GuiManager::drawBottomStrip(const DawState& state, const AudioTelemetry& telemetry) {
    _canvas.fillRect(0, 121, SCREEN_W, 14, _colCard);
    _canvas.drawFastHLine(0, 120, SCREEN_W, _colBorder);

    if (state.toastUntilMs > millis() && state.toastText[0] != '\0') {
        _canvas.fillRect(0, 121, SCREEN_W, 14, _colCyan);
        _canvas.setTextColor(_colBg);
        _canvas.setTextDatum(middle_center);
        _canvas.drawString(state.toastText, SCREEN_W / 2, 128);
        _canvas.setTextDatum(top_left);
        return;
    }

    // MiniAcid-style persistent track mute / activity strip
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
            _canvas.drawFastHLine(x + 9, 128, 28, _colCoral);
        }
        x += 47;
    }

    // Help hint on right
    _canvas.setTextColor(_colAmber);
    _canvas.drawString("`:HLP", 196, 124);
}

} // namespace pond
