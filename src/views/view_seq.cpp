/**
 * @file view_seq.cpp
 * @brief `VIEW_SEQ`: 3-track x 16-step melodic sequencer editor with step-entry piano input.
 */

#include "view_registry.h"
#include "daw_actions.h"
#include "patch_names.h"

#include <stdio.h>

namespace pond {
namespace views {

void seqOnInput(DawState& state, AudioEngine& audio, const InputFrame& in) {
    // Cursor navigation (unified one-handed `, / ; .` + Fn+Arrows)
    if (in.navLeft) {
        state.seqStep = (state.seqStep + NUM_STEPS - 1) % NUM_STEPS;
        state.dirty = true;
    }
    if (in.navRight) {
        state.seqStep = (state.seqStep + 1) % NUM_STEPS;
        state.dirty = true;
    }
    if (in.navUp) {
        state.seqTrack = (state.seqTrack + NUM_MELODIC_TRACKS - 1) % NUM_MELODIC_TRACKS;
        state.activeTrack = state.seqTrack;
        state.dirty = true;
    }
    if (in.navDown) {
        state.seqTrack = (state.seqTrack + 1) % NUM_MELODIC_TRACKS;
        state.activeTrack = state.seqTrack;
        state.dirty = true;
    }

    MelodicStep& cur = state.activePattern().melodic[state.seqTrack][state.seqStep];

    // Enter toggles step on/off (re-inserts `lastEntryNote` when toggling back on)
    if (in.enter) {
        if (cur.note > 0) {
            cur.note = 0;
            cur.flags = STEP_NONE;
        } else {
            cur.note = state.lastEntryNote;
            audio.previewNote(state.seqTrack, cur.note, 0.75f);
        }
        state.patternDirty = true;
        state.dirty = true;
    }

    // Backspace clears the single cell under the cursor to a rest
    if (in.backspace) {
        cur.note = 0;
        cur.flags = STEP_NONE;
        state.patternDirty = true;
        state.dirty = true;
    }

    // Fn+Backspace (Del) wipes all 16 steps of the selected melodic track
    if (in.del) {
        for (int i = 0; i < NUM_STEPS; ++i) {
            state.activePattern().melodic[state.seqTrack][i] = {0, 2, STEP_NONE};
        }
        state.patternDirty = true;
        char msg[24];
        snprintf(msg, sizeof(msg), "CLEARED T%u", state.seqTrack + 1);
        actions::showToast(state, msg);
    }

    if (in.noMod) {
        // [ / ] transpose note under cursor (-/+ 1 semitone; Shift for +/- 1 octave)
        if (in.keyPressed('[') && cur.note > 1) {
            int stepAmt = in.shift ? 12 : 1;
            int nn = static_cast<int>(cur.note) - stepAmt;
            cur.note = static_cast<uint8_t>(nn < 12 ? 12 : nn);
            state.lastEntryNote = cur.note;
            state.patternDirty = true;
            audio.previewNote(state.seqTrack, cur.note, 0.70f);
            state.dirty = true;
        }
        if (in.keyPressed(']') && cur.note > 0) {
            int stepAmt = in.shift ? 12 : 1;
            int nn = static_cast<int>(cur.note) + stepAmt;
            cur.note = static_cast<uint8_t>(nn > 108 ? 108 : nn);
            state.lastEntryNote = cur.note;
            state.patternDirty = true;
            audio.previewNote(state.seqTrack, cur.note, 0.70f);
            state.dirty = true;
        }

        // Step modifiers: a=Accent, l=Slide, k=Gate (25/50/75/100%)
        if (in.keyPressed('a') && cur.note > 0) {
            cur.flags ^= STEP_ACCENT;
            state.patternDirty = true;
            actions::showToast(state, (cur.flags & STEP_ACCENT) ? "ACCENT ON" : "ACCENT OFF", 600);
        }
        if (in.keyPressed('l') && cur.note > 0) {
            cur.flags ^= STEP_SLIDE;
            state.patternDirty = true;
            actions::showToast(state, (cur.flags & STEP_SLIDE) ? "SLIDE ON" : "SLIDE OFF", 600);
        }
        if (in.keyPressed('k') && cur.note > 0) {
            cur.gate = (cur.gate % 4) + 1;
            state.patternDirty = true;
            char msg[20];
            snprintf(msg, sizeof(msg), "GATE %u%%", cur.gate * 25U);
            actions::showToast(state, msg, 600);
        }

        // Step-entry via piano keyboard -> writes note, auditions it, and auto-advances cursor
        for (int c = 0; c < 128; ++c) {
            if (!in.keyPressed(static_cast<char>(c))) continue;
            int midi = actions::mapMelodicKeyToMidi(static_cast<char>(c), state.octave);
            if (midi > 0) {
                cur.note = static_cast<uint8_t>(midi);
                state.lastEntryNote = cur.note;
                state.lastNote = static_cast<int8_t>(midi);
                state.patternDirty = true;
                audio.previewNote(state.seqTrack, cur.note, 0.75f);
                state.seqStep = (state.seqStep + 1) % NUM_STEPS;
                state.dirty = true;
                break;
            }
        }
    }
}

void seqOnDraw(PondCanvas& canvas, const UiPalette& pal,
               const DawState& state, const AudioTelemetry& tel) {
    // Clean top step inspector (no redundant key-hint clutter)
    const MelodicStep& cur = state.activePattern().melodic[state.seqTrack][state.seqStep];
    char nStr[8], info[48];
    formatMidiNote(cur.note, nStr, sizeof(nStr));
    snprintf(info, sizeof(info), "P%u  T%u  S%02u  %-3s  G:%u%%  %s%s",
             state.currentEditPattern + 1U,
             state.seqTrack + 1,
             state.seqStep + 1,
             nStr,
             cur.gate * 25U,
             (cur.flags & STEP_ACCENT) ? "ACC " : "",
             (cur.flags & STEP_SLIDE)  ? "SLD"  : "");

    canvas.setTextColor(trackColor(pal, state.seqTrack));
    canvas.drawString(info, 4, 20);
    canvas.drawFastHLine(4, 30, SCREEN_W - 8, pal.border);

    // 3 Melodic Tracks x 16 Steps (minimalist: no wire-mesh borders on empty cells)
    int gridX = 28;
    int gridY = 34;
    int cellW = 12;
    int cellH = 22;

    for (int t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        int ry = gridY + t * (cellH + 3);
        uint16_t tCol = trackColor(pal, t);
        bool muted = state.tracks[t].muted;
        bool selRow = (t == state.seqTrack);

        canvas.fillRect(4, ry + 3, 2, cellH - 6, muted ? pal.border : tCol);
        canvas.setTextColor(muted ? pal.border : (selRow ? pal.text : pal.muted));
        canvas.drawString(TRACK_SHORT_NAMES[t], 9, ry + 7);

        for (int s = 0; s < NUM_STEPS; ++s) {
            int px = gridX + s * cellW + (s / 4) * 3;
            const MelodicStep& ms = state.activePattern().melodic[t][s];
            bool on = ms.note > 0;
            bool isCursor = (t == state.seqTrack && s == state.seqStep);
            bool isHead = (tel.playing && telemetryStep(tel) == s);

            if (on) {
                canvas.fillRect(px, ry, cellW - 1, cellH, muted ? pal.border : tCol);
                if (ms.flags & STEP_ACCENT) {
                    canvas.fillRect(px + 2, ry + 2, 3, 2, pal.text);
                }
                if (ms.flags & STEP_SLIDE) {
                    canvas.drawFastHLine(px + 2, ry + cellH - 3, cellW - 5, pal.text);
                }
                char sn[4];
                formatMidiShort(ms.note, sn, sizeof(sn));
                canvas.setTextColor(pal.bg);
                canvas.drawString(sn, px + 1, ry + 7);
            } else {
                // Clean recessed tick instead of loud empty box
                canvas.fillRect(px, ry, cellW - 1, cellH, (s % 4 == 0) ? pal.card : pal.bg);
                canvas.drawFastHLine(px + 3, ry + cellH / 2, 5,
                                     (s % 4 == 0) ? pal.muted : pal.border);
            }

            if (isCursor) {
                canvas.drawRect(px, ry, cellW - 1, cellH, pal.text);
                canvas.drawFastHLine(px + 1, ry + 1, cellW - 3, pal.amber);
            } else if (isHead) {
                canvas.drawFastHLine(px, ry, cellW - 1, pal.mint);
                canvas.drawFastHLine(px, ry + cellH - 1, cellW - 1, pal.mint);
            }
        }
    }

    // Minimal 808 Drum reference strip at bottom of SEQ view
    int dy = 110;
    canvas.fillRect(4, dy, 2, 8, pal.coral);
    canvas.setTextColor(pal.muted);
    canvas.drawString("DR", 9, dy);
    for (int s = 0; s < NUM_STEPS; ++s) {
        int px = gridX + s * cellW + (s / 4) * 3;
        bool hit = state.activePattern().drumMask[s] != 0;
        bool isHead = (tel.playing && telemetryStep(tel) == s);
        if (hit) {
            canvas.fillRect(px, dy + 1, cellW - 1, 6, pal.coral);
        } else {
            canvas.fillRect(px + 4, dy + 3, 3, 2, (s % 4 == 0) ? pal.muted : pal.border);
        }
        if (isHead) {
            canvas.drawFastHLine(px, dy, cellW - 1, pal.text);
        }
    }
}

} // namespace views
} // namespace pond
