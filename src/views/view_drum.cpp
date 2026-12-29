/**
 * @file view_drum.cpp
 * @brief `VIEW_DRUM`: 8-lane x 16-step TR-808 drum matrix editor.
 */

#include "view_registry.h"
#include "daw_actions.h"
#include "pattern_picker.h"

#include <stdio.h>

namespace pond {
namespace views {

void drumOnInput(DawState& state, AudioEngine& audio, const InputFrame& in) {
    // The cursor goes from the pattern picker through the eight drums, and on to the page below
    if (state.pickerFocused) {
        if (in.navDown) {
            state.pickerFocused = false;
            state.dirty = true;
        } else {
            pickPattern(state, in);
        }
        return;
    }
    if (in.navUp) {
        if (state.drumLane == 0) state.pickerFocused = true;
        else --state.drumLane;
        state.dirty = true;
        return;
    }
    if (in.navDown) {
        if (state.drumLane + 1 < NUM_DRUM_LANES) ++state.drumLane;
        else changePage(state, +1);
        state.dirty = true;
        return;
    }
    if (in.navLeft || in.navRight) {
        stopFollowing(state);
        state.drumStep = static_cast<uint8_t>((state.drumStep + (in.navRight ? 1 : NUM_STEPS - 1)) % NUM_STEPS);
    }

    uint8_t bit = static_cast<uint8_t>(1U << state.drumLane);

    if (in.enter || in.backspace || in.del || in.plainPressed('z') || in.plainPressed('a')) stopFollowing(state);

    // Enter or Z toggles a drum hit at (drumLane, drumStep)
    if (in.enter || in.plainPressed('z')) {
        state.activePattern().drumMask[state.drumStep] ^= bit;
        bool nowOn = (state.activePattern().drumMask[state.drumStep] & bit) != 0;
        if (!nowOn) {
            state.activePattern().drumAccent[state.drumStep] &= ~bit;
        } else {
            audio.noteOn(DRUM_TRACK, DRUM_LANE_NOTES[state.drumLane], 0.85f);
        }
        state.patternDirty = true;
        state.dirty = true;
    }

    // 'a' ensures the hit is enabled and toggles its accent flag
    if (in.plainPressed('a')) {
        state.activePattern().drumMask[state.drumStep] |= bit;
        state.activePattern().drumAccent[state.drumStep] ^= bit;
        state.patternDirty = true;
        bool acc = (state.activePattern().drumAccent[state.drumStep] & bit) != 0;
        actions::showToast(state, acc ? "DRUM ACCENT ON" : "DRUM ACCENT OFF", 600);
    }

    // Backspace clears this single drum cell
    if (in.backspace) {
        state.activePattern().drumMask[state.drumStep] &= ~bit;
        state.activePattern().drumAccent[state.drumStep] &= ~bit;
        state.patternDirty = true;
        state.dirty = true;
    }

    // Del clears the entire active drum lane across all 16 steps
    if (in.del) {
        for (int s = 0; s < NUM_STEPS; ++s) {
            state.activePattern().drumMask[s] &= ~bit;
            state.activePattern().drumAccent[s] &= ~bit;
        }
        state.patternDirty = true;
        char msg[24];
        snprintf(msg, sizeof(msg), "CLEARED %s", DRUM_LANE_SHORT[state.drumLane]);
        actions::showToast(state, msg);
    }

    // Number keys 1..8 jump directly to a drum lane and audition its 808 sound
    if (in.noMod) {
        for (int l = 0; l < NUM_DRUM_LANES; ++l) {
            if (in.keyPressed(static_cast<char>('1' + l))) {
                state.drumLane = static_cast<uint8_t>(l);
                audio.noteOn(DRUM_TRACK, DRUM_LANE_NOTES[l], 0.85f);
                state.dirty = true;
            }
        }
    }
}

void drumOnDraw(PondCanvas& canvas, const UiPalette& pal,
                const DawState& state, const AudioTelemetry& tel) {
    // Clean top inspector (no redundant key hints)
    char hdr[48];
    uint8_t bit = static_cast<uint8_t>(1U << state.drumLane);
    bool curHit = (state.activePattern().drumMask[state.drumStep] & bit) != 0;
    bool curAcc = (state.activePattern().drumAccent[state.drumStep] & bit) != 0;
    drawPatternPicker(canvas, pal, state, state.pickerFocused);
    if (!state.pickerFocused) {
        snprintf(hdr, sizeof(hdr), "%s  STEP %u  %s", DRUM_LANE_SHORT[state.drumLane], state.drumStep + 1U,
                 curHit ? (curAcc ? "ACCENT" : "HIT") : "--");
        canvas.setTextDatum(top_right);
        canvas.setTextColor(pal.coral);
        canvas.drawString(hdr, SCREEN_W - 6, 20);
        canvas.setTextDatum(top_left);
    }
    canvas.drawFastHLine(4, 29, SCREEN_W - 8, pal.border);

    int gridX = 24;
    int gridY = 32;
    int cellW = 12;
    int rowH = 11;

    // Subtle top beat markers for beats 1 / 5 / 9 / 13 + playhead column tick
    const int hs = playingStep(state, tel);
    if (hs >= 0) {
        int hx = gridX + hs * cellW + (hs / 4) * 3;
        canvas.fillRect(hx, gridY - 2, cellW - 2, 2, pal.mint);
    }

    for (int l = 0; l < NUM_DRUM_LANES; ++l) {
        int ry = gridY + l * rowH;
        uint8_t lBit = static_cast<uint8_t>(1U << l);
        bool selLane = (!state.pickerFocused && l == state.drumLane);

        uint16_t lCol = (l == 0) ? pal.coral
                      : (l <= 2) ? pal.amber
                      : (l <= 4) ? pal.cyan
                      :            pal.violet;

        if (selLane) {
            canvas.fillRect(3, ry + 1, 2, rowH - 3, lCol);
            canvas.setTextColor(pal.text);
        } else {
            canvas.setTextColor(pal.muted);
        }
        canvas.drawString(DRUM_LANE_SHORT[l], 8, ry + 1);

        for (int s = 0; s < NUM_STEPS; ++s) {
            int px = gridX + s * cellW + (s / 4) * 3;
            bool hit = (state.activePattern().drumMask[s] & lBit) != 0;
            bool acc = (state.activePattern().drumAccent[s] & lBit) != 0;
            bool isCursor = (!state.pickerFocused && l == state.drumLane && s == state.drumStep);
            bool isHead = (hs == s);

            if (hit) {
                canvas.fillRect(px + 1, ry + 1, cellW - 4, rowH - 4, acc ? pal.text : lCol);
                if (acc) {
                    canvas.fillRect(px + 3, ry + 3, cellW - 8, rowH - 8, lCol);
                }
            } else {
                // Ultra-clean dot matrix instead of 128 wire-mesh boxes
                uint16_t dotCol = isHead ? pal.mint : ((s % 4 == 0) ? pal.muted : pal.border);
                int dotW = (s % 4 == 0) ? 3 : 2;
                canvas.fillRect(px + (cellW - 2 - dotW) / 2, ry + 4, dotW, 2, dotCol);
            }

            if (isCursor) {
                canvas.drawRect(px, ry, cellW - 2, rowH - 2, pal.text);
            } else if (isHead && hit) {
                canvas.drawRect(px, ry, cellW - 2, rowH - 2, pal.mint);
            }
        }
    }
}

} // namespace views
} // namespace pond
