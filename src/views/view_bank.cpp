/**
 * @file view_bank.cpp
 * @brief `VIEW_BANK`: 8-slot Pattern Bank manager (enable/skip, queue next bar, loop-1, copy/paste).
 */

#include "view_registry.h"
#include "daw_actions.h"
#include "ui_widgets.h"

#include <stdio.h>

namespace pond {
namespace views {

void bankOnInput(DawState& state, AudioEngine& audio, const InputFrame& in) {
    // 2x4 grid cursor navigation (P1..P4 on top row, P5..P8 on bottom row)
    uint8_t col = state.bankCursor % 4;
    uint8_t row = state.bankCursor / 4;

    if (in.navLeft) {
        col = (col + 3) % 4;
        state.bankCursor = static_cast<uint8_t>(row * 4 + col);
        state.dirty = true;
    }
    if (in.navRight) {
        col = (col + 1) % 4;
        state.bankCursor = static_cast<uint8_t>(row * 4 + col);
        state.dirty = true;
    }
    if (in.navUp || in.navDown) {
        row = 1 - row;
        state.bankCursor = static_cast<uint8_t>(row * 4 + col);
        state.dirty = true;
    }

    // Enter selects the highlighted slot for editing in SEQ / DRUM
    if (in.enter) {
        actions::selectEditPattern(state, state.bankCursor);
    }

    // Backspace or Del clears all steps in the highlighted slot (preserves enabled state)
    if (in.backspace || in.del) {
        actions::clearPattern(state, state.bankCursor);
    }

    if (!in.noMod) return;

    // 1..8 jump cursor directly to P1..P8
    for (uint8_t i = 0; i < NUM_PATTERNS; ++i) {
        if (in.keyPressed(static_cast<char>('1' + i))) {
            state.bankCursor = i;
            state.dirty = true;
        }
    }

    if (in.keyPressed('e')) actions::togglePatternEnabled(state, state.bankCursor);
    if (in.keyPressed('q')) actions::queuePattern(state, audio, state.bankCursor);
    if (in.keyPressed('l')) actions::toggleLoopSingle(state, audio);
    if (in.keyPressed('c')) actions::copyPattern(state, state.bankCursor);
    if (in.keyPressed('v')) actions::pastePattern(state, state.bankCursor);
}

void bankOnDraw(PondCanvas& canvas, const UiPalette& pal,
                const DawState& state, const AudioTelemetry& tel) {
    // Clean top inspector strip (y = 19..30)
    char hdr[48];
    if (state.queuedPattern >= 0) {
        snprintf(hdr, sizeof(hdr), "ED:P%u  PL:P%u  Q:P%u",
                 state.currentEditPattern + 1U,
                 state.currentPlayPattern + 1U,
                 static_cast<unsigned>(state.queuedPattern + 1));
    } else {
        snprintf(hdr, sizeof(hdr), "ED:P%u  PL:P%u%s",
                 state.currentEditPattern + 1U,
                 state.currentPlayPattern + 1U,
                 state.clipboardValid ? "  [CPY]" : "");
    }
    canvas.setTextColor(pal.text);
    canvas.drawString(hdr, 4, 20);

    // Cycle vs Loop-1 flat mode tag on right
    const char* modeLbl = state.loopSinglePattern ? "LOOP 1" : "CYCLE";
    uint16_t modeCol = state.loopSinglePattern ? pal.amber : pal.mint;
    canvas.setTextColor(modeCol);
    canvas.setTextDatum(top_right);
    canvas.drawString(modeLbl, SCREEN_W - 6, 20);
    canvas.setTextDatum(top_left);
    canvas.drawFastHLine(4, 30, SCREEN_W - 8, pal.border);

    // Generous 2x4 Grid of Pattern Cards (uses space freed from removing bottom hint bar!)
    const int cardW = 55;
    const int cardH = 39;
    const int gapX = 4;
    const int gapY = 5;
    const int startX = 4;
    const int startY = 34;
    const uint8_t curStep = telemetryStep(tel);

    for (uint8_t i = 0; i < NUM_PATTERNS; ++i) {
        const int col = i % 4;
        const int row = i / 4;
        const int rx = startX + col * (cardW + gapX);
        const int ry = startY + row * (cardH + gapY);

        const Pattern& pat = state.editBank.slots[i];
        const bool isCursor  = (i == state.bankCursor);
        const bool isEdit    = (i == state.currentEditPattern);
        const bool isPlaying = (i == state.currentPlayPattern);
        const bool isQueued  = (state.queuedPattern == static_cast<int8_t>(i));

        // Flat minimal card: clean canvas interior, hairline outline, 2 px top accent bar
        uint16_t fillCol = pal.bg;
        uint16_t accentBar = pal.border;
        if (pat.enabled) accentBar = pal.muted;
        if (isEdit)      accentBar = pal.cyan;
        if (isPlaying)   accentBar = pal.mint;
        if (isQueued)    accentBar = pal.amber;

        canvas.fillRect(rx, ry, cardW, cardH, fillCol);
        canvas.drawRect(rx, ry, cardW, cardH, isCursor ? pal.text : pal.border);
        if (pat.enabled || isPlaying || isQueued || isEdit) {
            canvas.fillRect(rx + 1, ry + 1, cardW - 2, 2, accentBar);
        }

        // Card header: P# + live/edit/queue glyph + subtle ON/-- tag
        char pLbl[4];
        snprintf(pLbl, sizeof(pLbl), "P%u", i + 1U);
        canvas.setTextColor(pat.enabled ? pal.text : pal.muted);
        canvas.drawString(pLbl, rx + 4, ry + 5);

        if (isPlaying && tel.playing) {
            canvas.fillTriangle(rx + 19, ry + 6, rx + 19, ry + 12, rx + 24, ry + 9, pal.mint);
        } else if (isQueued) {
            canvas.setTextColor(pal.amber);
            canvas.drawString(">", rx + 19, ry + 5);
        } else if (isEdit) {
            canvas.setTextColor(pal.cyan);
            canvas.drawString("E", rx + 19, ry + 5);
        }

        if (isEdit && ((isPlaying && tel.playing) || isQueued)) {
            canvas.fillRect(rx + 27, ry + 7, 2, 2, pal.cyan);
        }

        canvas.setTextColor(pat.enabled ? (isPlaying ? pal.mint : pal.muted) : pal.border);
        canvas.setTextDatum(top_right);
        canvas.drawString(pat.enabled ? "ON" : "--", rx + cardW - 4, ry + 5);
        canvas.setTextDatum(top_left);

        // Mini 4-track x 16-step groove fingerprint (48 px wide = 3 px/step, generous vertical pitch)
        const int gx = rx + 4;
        const int gy = ry + 18;
        for (int t = 0; t < NUM_TRACKS; ++t) {
            const int ty = gy + t * 5;
            const uint16_t dotCol = pat.enabled ? trackColor(pal, t) : pal.border;
            for (int s = 0; s < NUM_STEPS; ++s) {
                bool hasHit = (t < NUM_MELODIC_TRACKS)
                    ? (pat.melodic[t][s].note > 0)
                    : (pat.drumMask[s] != 0);
                if (hasHit) {
                    canvas.fillRect(gx + s * 3, ty, 2, 3, dotCol);
                } else if (s % 4 == 0 && pat.enabled) {
                    canvas.drawPixel(gx + s * 3, ty + 1, pal.border);
                }
            }
        }

        // Live step playhead sweep on the currently playing card
        if (isPlaying && tel.playing) {
            canvas.drawFastVLine(gx + curStep * 3, gy - 1, 20, pal.text);
        }
    }
}

} // namespace views
} // namespace pond
