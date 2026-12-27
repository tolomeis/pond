/**
 * @file view_bank.cpp
 * @brief `VIEW_BANK`: 8-slot Pattern Bank manager (enable/skip, queue next bar, copy/paste) and the song arrangement.
 */

#include "view_registry.h"
#include "daw_actions.h"
#include "ui_widgets.h"

#include <stdio.h>

namespace pond {
namespace views {

namespace {

constexpr uint8_t SONG_FIELDS = 3 + NUM_TRACKS;
constexpr int SONG_VISIBLE = 6;

/** @brief CYCLE, LOOP 1 or SONG at the top right. */
void drawPlayMode(PondCanvas& canvas, const UiPalette& pal, const DawState& state) {
    canvas.setTextColor(state.editBank.playsSong() ? pal.cyan : (state.loopSinglePattern ? pal.amber : pal.mint));
    canvas.setTextDatum(top_right);
    canvas.drawString(actions::playModeName(state), SCREEN_W - 6, 20);
    canvas.setTextDatum(top_left);
}

/** @brief Adds `delta` to the value under the cursor. */
void nudgeSongField(DawState& state, SongRow& row, int delta) {
    auto step = [&](int v, int lo, int hi) {
        v += delta;
        return (v < lo) ? lo : (v > hi ? hi : v);
    };
    if (state.songField == 0) row.pattern = static_cast<uint8_t>((row.pattern + NUM_PATTERNS + delta) % NUM_PATTERNS);
    else if (state.songField == 1) row.repeats = static_cast<uint8_t>(step(row.repeats, 1, MAX_SONG_REPEATS));
    else if (state.songField == 2) row.transpose = static_cast<int8_t>(step(row.transpose, -MAX_SONG_TRANSPOSE, MAX_SONG_TRANSPOSE));
    else row.mutes ^= static_cast<uint8_t>(1U << (state.songField - 3));
    state.patternDirty = true;
    state.dirty = true;
}

void songOnInput(DawState& state, AudioEngine& audio, const InputFrame& in) {
    PatternBank& bank = state.editBank;
    if (state.songCursor > bank.rowCount) state.songCursor = bank.rowCount;
    const bool onEnd = state.songCursor == bank.rowCount;

    if (in.navUp || in.navDown) {
        const int delta = in.navUp ? -1 : +1;
        const int to = state.songCursor + delta;
        if (in.shift ? actions::moveSongRow(state, state.songCursor, delta) : (to >= 0 && to <= bank.rowCount)) {
            state.songCursor = static_cast<uint8_t>(to);
        }
        state.dirty = true;
        return;
    }

    const int nudge = (in.plainPressed(']') ? 1 : 0) - (in.plainPressed('[') ? 1 : 0);
    if (onEnd) {
        if (in.navLeft || in.navRight || nudge) {
            bank.songStops = !bank.songStops;
            state.patternDirty = true;
            state.dirty = true;
        }
    } else {
        if (in.navLeft && state.songField > 0) --state.songField;
        if (in.navRight && state.songField + 1 < SONG_FIELDS) ++state.songField;
        if (in.navLeft || in.navRight) state.dirty = true;
        if (nudge) nudgeSongField(state, bank.rows[state.songCursor], nudge);
    }

    if (in.enter) {
        if (onEnd) {
            SongRow row;
            row.pattern = bank.rowCount ? bank.rows[bank.rowCount - 1].pattern : state.currentEditPattern;
            if (actions::insertSongRow(state, audio, bank.rowCount, row)) state.songCursor = bank.rowCount;
        } else if (state.songField >= 3) {
            nudgeSongField(state, bank.rows[state.songCursor], 1);
        } else {
            actions::selectEditPattern(state, bank.rows[state.songCursor].pattern);
        }
        return;
    }
    if ((in.backspace || in.del) && !onEnd) {
        actions::deleteSongRow(state, audio, state.songCursor);
        return;
    }
    if (!in.noMod) return;

    // Digits type into the song: patterns on END add rows, on a row they set its pattern or repeats
    for (uint8_t i = 0; i < 9; ++i) {
        if (!in.keyPressed(static_cast<char>('1' + i))) continue;
        if (!onEnd && state.songField == 1) {
            bank.rows[state.songCursor].repeats = static_cast<uint8_t>(i + 1);
        } else if (i >= NUM_PATTERNS) {
            continue;
        } else if (onEnd) {
            SongRow row;
            row.pattern = i;
            if (actions::insertSongRow(state, audio, bank.rowCount, row)) state.songCursor = bank.rowCount;
        } else {
            bank.rows[state.songCursor].pattern = i;
        }
        state.patternDirty = true;
        state.dirty = true;
    }
    if (in.keyPressed('d') && !onEnd &&
        actions::insertSongRow(state, audio, static_cast<uint8_t>(state.songCursor + 1), bank.rows[state.songCursor])) {
        ++state.songCursor;
    }
    if (in.keyPressed('q')) actions::queueSongRow(state, audio, state.songCursor);
}

void songOnDraw(PondCanvas& canvas, const UiPalette& pal, const DawState& state, const AudioTelemetry& tel) {
    const PatternBank& bank = state.editBank;
    const int cursor = (state.songCursor > bank.rowCount) ? bank.rowCount : state.songCursor;
    const bool inSong = bank.playsSong();

    int bars = 0;
    for (int i = 0; i < bank.rowCount; ++i) bars += bank.rows[i].repeats;
    const int secs = (bars * 240 + state.bpm / 2) / (state.bpm ? state.bpm : 120);
    char buf[40];
    snprintf(buf, sizeof(buf), "SONG  %d BAR%s  %d:%02d", bars, bars == 1 ? "" : "S", secs / 60, secs % 60);
    canvas.setTextColor(pal.text);
    canvas.drawString(buf, 4, 20);
    drawPlayMode(canvas, pal, state);

    if (bank.rowCount == 0) {
        canvas.drawFastHLine(4, 30, SCREEN_W - 8, pal.border);
        canvas.setTextColor(pal.text);
        canvas.drawString("Type 1-8 to add patterns in order.", 10, 52);
        canvas.setTextColor(pal.muted);
        canvas.drawString("Example: 1 1 2 3 3 4", 10, 68);
        canvas.drawString("s : back to the patterns", 10, 92);
        return;
    }

    // Whole song at a glance: one block per row, as wide as it is long
    static constexpr int BAR_X = 4, BAR_W = SCREEN_W - 8, BAR_Y = 31;
    int before = 0;
    for (int i = 0; i < bank.rowCount; ++i) {
        const SongRow& row = bank.rows[i];
        const int x0 = BAR_X + before * BAR_W / bars;
        const int x1 = BAR_X + (before + row.repeats) * BAR_W / bars;
        const uint16_t col = (i == cursor) ? pal.text : ((row.pattern & 1U) ? pal.muted : pal.cyan);
        canvas.fillRect(x0, BAR_Y, (x1 - x0 > 2) ? x1 - x0 - 1 : 1, 5, col);
        if (inSong && i == tel.songRow) {
            const int done = (before + tel.songRepeat) * NUM_STEPS + telemetryStep(tel);
            canvas.fillRect(BAR_X + done * BAR_W / (bars * NUM_STEPS), BAR_Y - 1, 2, 8, pal.amber);
        }
        before += row.repeats;
    }

    int top = cursor - SONG_VISIBLE / 2;
    if (top > bank.rowCount + 1 - SONG_VISIBLE) top = bank.rowCount + 1 - SONG_VISIBLE;
    if (top < 0) top = 0;
    static constexpr int FIELD_X[SONG_FIELDS] = {40, 70, 104, 142, 160, 178, 196};
    for (int line = 0; line < SONG_VISIBLE && top + line <= bank.rowCount; ++line) {
        const int i = top + line;
        const int y = 44 + line * 13;
        const bool sel = (i == cursor);
        if (sel) canvas.fillRect(4, y - 3, SCREEN_W - 8, 13, pal.card);
        if (i == bank.rowCount) {
            canvas.setTextColor(sel ? pal.text : pal.muted);
            canvas.drawString("END", 16, y);
            canvas.setTextColor(sel ? pal.amber : pal.muted);
            canvas.drawString(bank.songStops ? "STOP" : "LOOP", 40, y);
            if (sel) {
                canvas.setTextColor(pal.muted);
                canvas.drawString("1-8: add row", 104, y);
            }
            break;
        }
        const SongRow& row = bank.rows[i];
        const bool playing = inSong && tel.playing && i == tel.songRow;
        if (playing) canvas.fillTriangle(7, y, 7, y + 6, 11, y + 3, pal.mint);
        snprintf(buf, sizeof(buf), "%2d", i + 1);
        canvas.setTextColor(playing ? pal.mint : pal.muted);
        canvas.drawString(buf, 16, y);

        char cells[3][8];
        snprintf(cells[0], sizeof(cells[0]), "P%u", row.pattern + 1U);
        snprintf(cells[1], sizeof(cells[1]), "x%u", row.repeats);
        if (row.transpose) snprintf(cells[2], sizeof(cells[2]), "%+d", row.transpose);
        else snprintf(cells[2], sizeof(cells[2]), "--");
        for (int f = 0; f < SONG_FIELDS; ++f) {
            const int x = FIELD_X[f];
            const bool here = sel && f == state.songField;
            if (f < 3) {
                const bool idle = (f == 1 && row.repeats == 1) || (f == 2 && !row.transpose);
                if (here) canvas.fillRect(x - 3, y - 2, 24, 11, pal.amber);
                canvas.setTextColor(here ? pal.bg : (idle ? pal.muted : pal.text));
                canvas.drawString(cells[f], x, y);
            } else { // Filled = the track plays, empty = silenced in this row
                const int t = f - 3;
                if (here) canvas.drawRect(x - 3, y - 2, 15, 11, pal.amber);
                if ((row.mutes >> t) & 1U) canvas.drawRect(x, y + 1, 9, 5, pal.border);
                else canvas.fillRect(x, y + 1, 9, 5, trackColor(pal, t));
            }
        }
        if (playing) {
            snprintf(buf, sizeof(buf), "%u/%u", tel.songRepeat + 1U, row.repeats);
            canvas.setTextColor(pal.mint);
            canvas.setTextDatum(top_right);
            canvas.drawString(buf, SCREEN_W - 8, y);
            canvas.setTextDatum(top_left);
        }
    }
}

} // namespace

void bankOnInput(DawState& state, AudioEngine& audio, const InputFrame& in) {
    if (in.plainPressed('s')) {
        state.bankSongPage = !state.bankSongPage;
        state.dirty = true;
        return;
    }
    if (in.plainPressed('l')) actions::cyclePlayMode(state, audio);
    if (state.bankSongPage) {
        songOnInput(state, audio, in);
        return;
    }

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
    if (in.keyPressed('c')) actions::copyPattern(state, state.bankCursor);
    if (in.keyPressed('v')) actions::pastePattern(state, state.bankCursor);
}

void bankOnDraw(PondCanvas& canvas, const UiPalette& pal,
                const DawState& state, const AudioTelemetry& tel) {
    if (state.bankSongPage) {
        songOnDraw(canvas, pal, state, tel);
        return;
    }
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
    canvas.setTextColor(pal.muted);
    canvas.drawString("s:Song", 144, 20);

    drawPlayMode(canvas, pal, state);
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
