/**
 * @file view_play.cpp
 * @brief `VIEW_PLAY`: Live polyphonic keyboard / 808 finger-drumming + quantized Live REC.
 */

#include "view_registry.h"
#include "daw_actions.h"
#include "patch_names.h"
#include "ui_widgets.h"

#include <stdio.h>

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
    int blackH = (h * 58) / 100;
    int blackW = (keyW * 64) / 100;

    // Pass 1: White keys (C..B across 2 octaves + high C)
    for (int i = 0; i < 15; ++i) {
        int midi = baseMidi + WHITE_OFFSETS[i];
        bool down = (midi >= 0 && midi < 128 && state.pressedNotes[midi]);
        int kx = startX + i * keyW;
        canvas.fillRoundRect(kx, y, keyW - 1, h, 2, down ? pal.coral : pal.whiteKey);
        if (i == 0 || i == 7 || i == 14) {
            char cLbl[4];
            snprintf(cLbl, sizeof(cLbl), "C%d", state.octave + (i / 7));
            canvas.setTextColor(pal.bg);
            canvas.drawString(cLbl, kx + 2, y + h - 9);
        }
    }

    // Pass 2: Black keys overlaid on top
    for (int i = 0; i < 14; ++i) {
        if (BLACK_AFTER[i] < 0) continue;
        int midi = baseMidi + BLACK_AFTER[i];
        bool down = (midi >= 0 && midi < 128 && state.pressedNotes[midi]);
        int bx = startX + (i + 1) * keyW - (blackW / 2) - 1;
        canvas.fillRoundRect(bx, y, blackW, blackH, 2, down ? pal.cyan : pal.blackKey);
        canvas.drawRoundRect(bx, y, blackW, blackH, 2, pal.bg);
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

        canvas.fillRoundRect(px, py, padW, padH, 3, hit ? pal.coral : pal.card);
        canvas.drawRoundRect(px, py, padW, padH, 3, hit ? pal.amber : pal.border);
        canvas.setTextColor(hit ? pal.bg : pal.text);
        canvas.drawString(DRUM_LANE_SHORT[i], px + 5, py + 4);
        canvas.setTextColor(hit ? pal.bg : pal.muted);
        canvas.drawString(PAD_KEYS[i], px + padW - 9, py + padH - 9);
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

    // Left Card: Active Track, Engine, Patch, Octave, Last Note, Master Vol
    int cx = 3, cy = 20, cw = 136, ch = 50;
    ui::drawCard(canvas, pal, cx, cy, cw, ch, tCol, 4);

    ui::drawBadge(canvas, pal, cx + 4, cy + 4, 46, 12, tCol, pal.bg,
                  TRACK_FULL_NAMES[state.activeTrack], 2);

    char buf[32];
    snprintf(buf, sizeof(buf), "O%d", state.octave);
    canvas.setTextColor(pal.muted);
    canvas.drawString(buf, cx + 54, cy + 6);

    canvas.setTextColor(engineColor(pal, tr.engine));
    canvas.drawString(ENGINE_SHORT_NAMES[tr.engine], cx + 70, cy + 6);

    char noteStr[8];
    formatMidiNote(state.lastNote, noteStr, sizeof(noteStr));
    ui::drawBadge(canvas, pal, cx + cw - 30, cy + 4, 26, 12, pal.bg, pal.amber, noteStr, 3);

    formatPatchLabel(tr.engine, tr.patchIdx, buf, sizeof(buf));
    canvas.setTextColor(pal.text);
    canvas.drawString(buf, cx + 5, cy + 21);

    // Master Vol bar
    canvas.setTextColor(pal.muted);
    canvas.drawString("VOL", cx + 5, cy + 37);
    int vx = cx + 27, vy = cy + 38, vw = 76, vh = 6;
    canvas.fillRoundRect(vx, vy, vw, vh, 2, pal.bg);
    int vFill = static_cast<int>(state.masterVol * (vw - 2));
    if (vFill > 0) canvas.fillRoundRect(vx + 1, vy + 1, vFill, vh - 2, 1, pal.mint);
    snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(state.masterVol * 100.0f + 0.5f));
    canvas.setTextColor(pal.text);
    canvas.drawString(buf, vx + vw + 4, cy + 37);

    // Right Card: Live REC status, Swing readout, and Mini 16-Step activity preview
    int rx = 143, ry = 20, rw = 94, rh = 50;
    ui::drawCard(canvas, pal, rx, ry, rw, rh, state.liveRec ? pal.coral : pal.border, 4);

    ui::drawBadge(canvas, pal, rx + 4, ry + 4, 44, 12,
                  state.liveRec ? pal.coral : pal.bg,
                  state.liveRec ? pal.bg : pal.muted,
                  state.liveRec ? "REC ON" : "ENT:RC", 3);

    snprintf(buf, sizeof(buf), "SW%u", state.swingPct);
    canvas.setTextColor(pal.amber);
    canvas.drawString(buf, rx + 53, ry + 6);

    const Pattern& previewPat = (tel.playing && tel.playingPattern < NUM_PATTERNS)
        ? state.editBank.slots[tel.playingPattern]
        : state.activePattern();

    for (int s = 0; s < NUM_STEPS; ++s) {
        int col = s % 8;
        int row = s / 8;
        int px = rx + 5 + col * 10 + (col >= 4 ? 3 : 0);
        int py = ry + 21 + row * 12;
        bool hasHit = (state.activeTrack < NUM_MELODIC_TRACKS)
            ? (previewPat.melodic[state.activeTrack][s].note > 0)
            : (previewPat.drumMask[s] != 0);
        bool isHead = (tel.playing && telemetryStep(tel) == s);
        canvas.fillRect(px, py, 8, 9, hasHit ? tCol : pal.bg);
        canvas.drawRect(px, py, 8, 9, isHead ? pal.text : pal.border);
    }

    // Bottom Playable Surface: Drum pads for Track 4, Piano keyboard for Tracks 1..3
    if (state.activeTrack == DRUM_TRACK) {
        drawDrumPads(canvas, pal, 3, 74, 234, 44, state);
    } else {
        drawPianoKeys(canvas, pal, 3, 74, 234, 44, state);
    }
}

} // namespace views
} // namespace pond
