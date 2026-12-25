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
    // Top inspector strip (y = 19..30)
    char hdr[48];
    if (state.queuedPattern >= 0) {
        snprintf(hdr, sizeof(hdr), "Edit:P%u  Play:P%u  Q:P%u", //
                 state.currentEditPattern + 1U,
                 state.currentPlayPattern + 1U,
                 static_cast<unsigned>(state.queuedPattern + 1));
    } else {
        snprintf(hdr, sizeof(hdr), "Edit:P%u  Play:P%u%s",
                 state.currentEditPattern + 1U,
                 state.currentPlayPattern + 1U,
                 state.clipboardValid ? "  [copy]" : "");
    }
    canvas.setTextColor(pal.cyan);
    canvas.drawString(hdr, 4, 21);

    // Cycle vs Loop-1 mode pill on right
    ui::drawBadge(canvas, pal, 184, 19, 52, 11,
                  state.loopSinglePattern ? pal.amber : pal.mint,
                  pal.bg,
                  state.loopSinglePattern ? "LOOP 1" : "CYCLE",
                  state.loopSinglePattern ? 8 : 11);

    // 2x4 Grid of Pattern Cards (P1..P4 top row, P5..P8 bottom row)
    const int cardW = 55;
    const int cardH = 33;
    const int gapX = 4;
    const int gapY = 3;
    const int startX = 4;
    const int startY = 33;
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

        // Card fill & border priority: Cursor > Queued > Playing > Enabled > Skipped
        uint16_t fillCol = pat.enabled ? pal.card : pal.bg;
        uint16_t borderCol = pal.border;
        if (!pat.enabled) borderCol = pal.card;
        if (isPlaying)    borderCol = pal.mint;
        if (isQueued)     borderCol = pal.amber;
        if (isCursor)     borderCol = pal.text;

        canvas.fillRoundRect(rx, ry, cardW, cardH, 3, fillCol);
        canvas.drawRoundRect(rx, ry, cardW, cardH, 3, borderCol);
        if (isCursor) {
            canvas.drawRect(rx + 1, ry + 1, cardW - 2, cardH - 2,
                            isPlaying ? pal.mint : (isQueued ? pal.amber : pal.cyan));
        }

        // Card header: P# label + live/edit glyphs + ON/-- status pill
        char pLbl[4];
        snprintf(pLbl, sizeof(pLbl), "P%u", i + 1U);
        canvas.setTextColor(pat.enabled ? pal.text : pal.muted);
        canvas.drawString(pLbl, rx + 4, ry + 3);

        if (isPlaying && tel.playing) {
            canvas.fillTriangle(rx + 19, ry + 4, rx + 19, ry + 10, rx + 24, ry + 7, pal.mint);
        } else if (isQueued) {
            canvas.setTextColor(pal.amber);
            canvas.drawString(">", rx + 19, ry + 3);
        } else if (isEdit) {
            canvas.setTextColor(pal.cyan);
            canvas.drawString("E", rx + 19, ry + 3);
        }

        // Edit-dot in corner when both playing/queued AND selected for edit
        if (isEdit && ((isPlaying && tel.playing) || isQueued)) {
            canvas.fillRect(rx + 27, ry + 5, 3, 3, pal.cyan);
        }

        ui::drawBadge(canvas, pal, rx + cardW - 21, ry + 2, 18, 9,
                      pat.enabled ? (isPlaying ? pal.mint : pal.border) : pal.bg,
                      pat.enabled ? (isPlaying ? pal.bg : pal.text) : pal.muted,
                      pat.enabled ? "ON" : "--", 3);

        // Mini 4-track x 16-step groove fingerprint inside each card (48 px wide = 3 px/step)
        const int gx = rx + 4;
        const int gy = ry + 15;
        for (int t = 0; t < NUM_TRACKS; ++t) {
            const int ty = gy + t * 4;
            const uint16_t dotCol = pat.enabled ? trackColor(pal, t) : pal.muted;
            for (int s = 0; s < NUM_STEPS; ++s) {
                bool hasHit = (t < NUM_MELODIC_TRACKS)
                    ? (pat.melodic[t][s].note > 0)
                    : (pat.drumMask[s] != 0);
                if (hasHit) {
                    canvas.fillRect(gx + s * 3, ty, 2, 2, dotCol);
                }
            }
        }

        // Live step playhead sweep on the currently playing card
        if (isPlaying && tel.playing) {
            canvas.drawFastVLine(gx + curStep * 3, gy - 1, 16, pal.text);
        }
    }

    // Compact bottom control hint bar (y = 106..118)
    canvas.setTextColor(pal.muted);
    canvas.drawString("ENT:Ed e:On q:Que l:Lp c/v:Cp/Ps BS:Cl", 4, 108);
}

} // namespace views
} // namespace pond
