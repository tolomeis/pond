/**
 * @file view_play.cpp
 * @brief `VIEW_PLAY`: Live polyphonic keyboard / 808 finger-drumming + quantized Live REC.
 */

#include "view_registry.h"
#include "daw_actions.h"
#include "patch_names.h"
#include "ui_widgets.h"

#include <stdio.h>
#include <string.h>

namespace pond {
namespace views {

namespace {

void drawPianoKeys(PondCanvas& canvas, const UiPalette& pal,
                   int x, int y, int w, int h, const DawState& state) {
    static const uint8_t WHITE_OFFSETS[15] = {
        0, 2, 4, 5, 7, 9, 11,  12, 14, 16, 17, 19, 21, 23,  24
    };
    static const int8_t BLACK_AFTER[15] = {
        1, 3, -1, 6, 8, 10, -1,  13, 15, -1, 18, 20, 22, -1,  -1
    };

    int baseMidi = (state.octave + 1) * 12;
    int keyW = w / 15;
    int startX = x + (w - keyW * 15) / 2;
    int blackH = (h * 56) / 100;
    int blackW = (keyW * 62) / 100;

    // Pass 1: Crisp flat OP-1 white keys (hairline outline for both dark & light FIELD themes)
    for (int i = 0; i < 15; ++i) {
        int midi = baseMidi + WHITE_OFFSETS[i];
        bool down = (midi >= 0 && midi < 128 && state.pressedNotes[midi]);
        int kx = startX + i * keyW;
        canvas.fillRect(kx, y, keyW - 1, h, down ? pal.coral : pal.whiteKey);
        if (pal.isLight && !down) {
            canvas.drawRect(kx, y, keyW - 1, h, pal.border);
        }
        if (i == 0 || i == 7 || i == 14) {
            char cLbl[6];
            snprintf(cLbl, sizeof(cLbl), "C%d", state.octave + (i / 7));
            canvas.setTextColor(down ? pal.bg : (pal.isLight ? pal.text : pal.bg));
            canvas.drawString(cLbl, kx + 2, y + h - 9);
        }
    }

    // Pass 2: Flat black keys overlaid cleanly
    for (int i = 0; i < 14; ++i) {
        if (BLACK_AFTER[i] < 0) continue;
        int midi = baseMidi + BLACK_AFTER[i];
        bool down = (midi >= 0 && midi < 128 && state.pressedNotes[midi]);
        int bx = startX + (i + 1) * keyW - (blackW / 2) - 1;
        canvas.fillRect(bx, y, blackW, blackH, down ? pal.cyan : pal.blackKey);
        canvas.drawRect(bx, y, blackW, blackH, pal.bg);
    }
}

void drawDrumPads(PondCanvas& canvas, const UiPalette& pal,
                  int x, int y, int w, int h, const DawState& state) {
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
        uint16_t lCol = (i == 0) ? pal.coral : (i <= 2 ? pal.amber : (i <= 4 ? pal.cyan : pal.violet));

        canvas.fillRect(px, py, padW, padH, hit ? lCol : pal.card);
        canvas.drawRect(px, py, padW, padH, hit ? pal.text : pal.border);
        if (!hit) canvas.drawFastHLine(px + 1, py + 1, padW - 2, lCol);
        canvas.setTextColor(hit ? pal.bg : pal.text);
        canvas.drawString(DRUM_LANE_SHORT[i], px + 5, py + 5);
        canvas.setTextColor(hit ? pal.bg : pal.muted);
        canvas.drawString(PAD_KEYS[i], px + padW - 9, py + padH - 10);
    }
}

} // namespace

void playOnInput(DawState& state, AudioEngine& audio, const InputFrame& in) {
    // Enter toggles Live Record arming (records live notes quantized to nearest 16th step)
    if (in.enter) {
        state.liveRec = !state.liveRec;
        actions::showToast(state, state.liveRec ? "LIVE REC ARMED" : "REC OFF", 900);
    }

    // Fn+Left / Fn+Right also adjust BPM in PLAY
    if (in.left)  actions::adjustBpm(state, audio, -5);
    if (in.right) actions::adjustBpm(state, audio, +5);

    if (in.noMod) {
        // [ / ] shift keyboard octave down/up (C1..C6)
        if (in.keyPressed('[')) {
            if (state.octave > 1) {
                actions::releaseAllNotes(state, audio);
                state.octave--;
                char msg[20];
                snprintf(msg, sizeof(msg), "OCTAVE C%d", state.octave);
                actions::showToast(state, msg);
            }
        }
        if (in.keyPressed(']')) {
            if (state.octave < 6) {
                actions::releaseAllNotes(state, audio);
                state.octave++;
                char msg[20];
                snprintf(msg, sizeof(msg), "OCTAVE C%d", state.octave);
                actions::showToast(state, msg);
            }
        }
        // , / . browse presets; ' cycles synth engine (Juno / DX7 / Piano)
        if (in.keyPressed(',')) actions::cycleTrackPatch(state, audio, state.activeTrack, -1);
        if (in.keyPressed('.')) actions::cycleTrackPatch(state, audio, state.activeTrack, +1);
        if (in.keyPressed('\'')) actions::cycleTrackEngine(state, audio, state.activeTrack);
    }

    // Polyphonic key diffing: scan currently held keys -> emit exact noteOn / noteOff pairs
    bool curNotes[128] = {false};
    if (in.noMod && in.curDown) {
        for (int c = 0; c < 128; ++c) {
            if (!in.curDown[c]) continue;
            int midi = -1;
            int drumLane = -1;
            if (state.activeTrack == DRUM_TRACK) {
                drumLane = actions::mapDrumKeyToLane(static_cast<char>(c));
                if (drumLane >= 0) midi = DRUM_LANE_NOTES[drumLane];
            } else {
                midi = actions::mapMelodicKeyToMidi(static_cast<char>(c), state.octave);
            }

            if (midi > 0 && midi < 128) {
                curNotes[midi] = true;
                if (!state.pressedNotes[midi]) {
                    state.pressedNotes[midi] = 1;
                    state.lastNote = static_cast<int8_t>(midi);
                    audio.noteOn(state.activeTrack, static_cast<uint8_t>(midi), 0.85f);
                    state.dirty = true;

                    // Nearest-step quantized Live Recording (atomic 16-bit read of stepPos)
                    const auto& tel = audio.telemetry();
                    if (state.liveRec && tel.playing) {
                        uint16_t sp = tel.stepPos;
                        uint8_t curStp = static_cast<uint8_t>(sp >> 8);
                        uint8_t frac   = static_cast<uint8_t>(sp & 0xFF);
                        bool roundNext = (frac >= 128);
                        uint8_t stp = roundNext
                            ? static_cast<uint8_t>((curStp + 1) % NUM_STEPS)
                            : curStp;
                        uint8_t recPatIdx = (tel.playingPattern < NUM_PATTERNS) ? tel.playingPattern : 0;
                        // If a hit late on step 15 rounds forward to step 0, mirror Core 0's bar-wrap
                        // pattern rule so the downbeat lands in the incoming bar instead of the outgoing one.
                        if (roundNext && curStp == (NUM_STEPS - 1)) {
                            if (state.queuedPattern >= 0 && state.queuedPattern < NUM_PATTERNS) {
                                recPatIdx = static_cast<uint8_t>(state.queuedPattern);
                            } else if (!state.loopSinglePattern) {
                                for (uint8_t i = 0; i < NUM_PATTERNS; ++i) {
                                    uint8_t cand = static_cast<uint8_t>((recPatIdx + i + 1U) % NUM_PATTERNS);
                                    if (state.editBank.slots[cand].enabled) {
                                        recPatIdx = cand;
                                        break;
                                    }
                                }
                            }
                        }
                        Pattern& recPat = state.editBank.slots[recPatIdx];
                        if (state.activeTrack < NUM_MELODIC_TRACKS) {
                            MelodicStep ms = {
                                static_cast<uint8_t>(midi),
                                2,
                                in.shift ? STEP_ACCENT : STEP_NONE
                            };
                            recPat.melodic[state.activeTrack][stp] = ms;
                            if (roundNext) audio.skipNextStepOnce(state.activeTrack, stp);
                            state.patternDirty = true;
                        } else if (drumLane >= 0) {
                            uint8_t bit = static_cast<uint8_t>(1U << drumLane);
                            recPat.drumMask[stp] |= bit;
                            if (in.shift) recPat.drumAccent[stp] |= bit;
                            if (roundNext) audio.skipNextStepOnce(DRUM_TRACK, stp, bit);
                            state.patternDirty = true;
                        }
                    }
                }
            }
        }
    }

    // Release any keys held on the previous tick that are now released
    for (int n = 0; n < 128; ++n) {
        if (state.pressedNotes[n] && !curNotes[n]) {
            state.pressedNotes[n] = 0;
            audio.noteOff(state.activeTrack, static_cast<uint8_t>(n));
            state.dirty = true;
        }
    }
}

void playOnDraw(PondCanvas& canvas, const UiPalette& pal,
                const DawState& state, const AudioTelemetry& tel) {
    const TrackConfig& tr = state.tracks[state.activeTrack];
    uint16_t tCol = trackColor(pal, state.activeTrack);

    // Open borderless two-column header (y = 20..67), divided by a single 1 px hairline
    canvas.drawFastVLine(141, 21, 45, pal.border);
    canvas.drawFastHLine(4, 69, SCREEN_W - 8, pal.border);

    // Left column: Track identity, engine, octave, last note, patch, and sleek volume slider
    canvas.fillRect(4, 21, 2, 11, tCol);
    canvas.setTextColor(tCol);
    canvas.drawString(TRACK_FULL_NAMES[state.activeTrack], 9, 22);

    char buf[32];
    canvas.setTextColor(engineColor(pal, tr.engine));
    canvas.drawString(ENGINE_SHORT_NAMES[tr.engine], 60, 22);

    snprintf(buf, sizeof(buf), "O%d", state.octave);
    canvas.setTextColor(pal.muted);
    canvas.drawString(buf, 96, 22);

    char noteStr[8];
    formatMidiNote(state.lastNote, noteStr, sizeof(noteStr));
    canvas.setTextColor(pal.amber);
    canvas.setTextDatum(top_right);
    canvas.drawString(noteStr, 136, 22);
    canvas.setTextDatum(top_left);

    formatPatchLabel(tr.engine, tr.patchIdx, buf, sizeof(buf));
    if (strlen(buf) > 21) buf[21] = '\0';
    canvas.setTextColor(pal.text);
    canvas.drawString(buf, 6, 37);

    // Master Vol bar (OP-1 slim slider)
    snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(state.masterVol * 100.0f + 0.5f));
    ui::drawLabeledParam(canvas, pal, 6, 52, 130, "VOL", buf,
                         state.masterVol, true, pal.mint, false, 22, 26);

    // Right column: REC status dot, Swing, and clean 2x8 mini step strip
    if (state.liveRec) {
        canvas.fillCircle(150, 26, 3, pal.coral);
        canvas.setTextColor(pal.coral);
        canvas.drawString("REC", 157, 22);
    } else {
        canvas.drawPixel(150, 26, pal.muted);
        canvas.setTextColor(pal.muted);
        canvas.drawString("LIVE", 157, 22);
    }

    snprintf(buf, sizeof(buf), "SW%u", state.swingPct);
    canvas.setTextColor(pal.muted);
    canvas.setTextDatum(top_right);
    canvas.drawString(buf, 235, 22);
    canvas.setTextDatum(top_left);

    const Pattern& previewPat = (tel.playing && tel.playingPattern < NUM_PATTERNS)
        ? state.editBank.slots[tel.playingPattern]
        : state.activePattern();

    for (int s = 0; s < NUM_STEPS; ++s) {
        int col = s % 8;
        int row = s / 8;
        int px = 147 + col * 11 + (col >= 4 ? 3 : 0);
        int py = 37 + row * 14;
        bool hasHit = (state.activeTrack < NUM_MELODIC_TRACKS)
            ? (previewPat.melodic[state.activeTrack][s].note > 0)
            : (previewPat.drumMask[s] != 0);
        bool isHead = (tel.playing && telemetryStep(tel) == s);

        if (hasHit) {
            canvas.fillRect(px, py, 8, 9, tCol);
        } else {
            // Minimal dot tick for empty steps (brighter on beats 1/5/9/13)
            canvas.fillRect(px + 3, py + 4, 2, 2, (s % 4 == 0) ? pal.muted : pal.border);
        }
        if (isHead) {
            canvas.drawRect(px - 1, py - 1, 10, 11, pal.text);
        }
    }

    // Bottom Playable Surface: Drum pads for Track 4, Piano keyboard for Tracks 1..3
    if (state.activeTrack == DRUM_TRACK) {
        drawDrumPads(canvas, pal, 4, 73, 232, 45, state);
    } else {
        drawPianoKeys(canvas, pal, 4, 73, 232, 45, state);
    }
}

} // namespace views
} // namespace pond
