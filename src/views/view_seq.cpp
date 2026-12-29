/**
 * @file view_seq.cpp
 * @brief `VIEW_SEQ`: the notes of the three melodic tracks, 16 steps each.
 *
 * The selected track is tall, and shows its notes by pitch with a line under each one for its length.
 * Accents are white, and a slide has a white end on its line.
 * The other tracks and the drums are thin strips. From top to bottom the cursor goes through the
 * pattern picker, the three tracks, and then the AUTO page below.
 */

#include "view_registry.h"
#include "daw_actions.h"
#include "patch_names.h"
#include "pattern_picker.h"

#include <algorithm>
#include <stdio.h>

namespace pond {
namespace views {

namespace {

// ---------------------------------------------------------------------------------------------------
// Layout, in pixels
// ---------------------------------------------------------------------------------------------------
constexpr int GRID_X = 28;
constexpr int GRID_Y = 34;
constexpr int STEP_W = 12;      // Distance between two steps
constexpr int CELL_W = 11;      // Drawn part of a step
constexpr int BEAT_GAP = 3;     // Extra space every four steps
constexpr int TALL_ROW_H = 48;  // The selected track
constexpr int THIN_ROW_H = 10;  // Every other row
constexpr int ROW_GAP = 2;
constexpr int NOTE_H = 9;       // The note's name
constexpr int LENGTH_H = 3;     // Line under the name: how long the note lasts

/** @brief The lengths that `k` goes through, as `MelodicStep::gate` values. */
constexpr uint8_t LENGTHS[] = {
    1, 2, 3, GATE_FULL_STEP,
    stepsToGate(2), stepsToGate(3), stepsToGate(4), stepsToGate(6),
    stepsToGate(8), stepsToGate(12), stepsToGate(16)
};
constexpr int LENGTH_COUNT = sizeof(LENGTHS) / sizeof(LENGTHS[0]);

int stepX(int step) {
    return GRID_X + step * STEP_W + (step / 4) * BEAT_GAP;
}

void formatLength(uint8_t gate, char* out, size_t size) {
    if (gate <= GATE_FULL_STEP) snprintf(out, size, "%u%%", gate * 25U);
    else snprintf(out, size, "%u STEPS", gateToSteps(gate));
}

/** @brief The next longer (`dir` = +1) or shorter (-1) length, starting over at the ends. */
uint8_t changeLength(uint8_t gate, int dir) {
    // Songs written by hand may use a length that is not in the list: go to its neighbour
    int i = 0;
    if (dir > 0) {
        while (i < LENGTH_COUNT && LENGTHS[i] <= gate) ++i;
        return LENGTHS[i % LENGTH_COUNT];
    }
    i = LENGTH_COUNT - 1;
    while (i >= 0 && LENGTHS[i] >= gate) --i;
    return LENGTHS[(i + LENGTH_COUNT) % LENGTH_COUNT];
}

// ---------------------------------------------------------------------------------------------------
// Editing
// ---------------------------------------------------------------------------------------------------

void clearStep(MelodicStep& step) {
    step = MelodicStep{};
}

/** @brief Call after any change to the pattern: stay on it, redraw it, and send it to the audio engine. */
void markEdited(DawState& state) {
    stopFollowing(state);
    state.patternDirty = true;
}

/** @brief Up/down between the picker, the tracks and the page below. Returns true if the cursor moved. */
bool moveBetweenRows(DawState& state, const InputFrame& in) {
    if (!in.navUp && !in.navDown) return false;
    state.dirty = true;
    if (state.pickerFocused) {
        if (in.navDown) state.pickerFocused = false;
        return true;
    }
    if (in.navUp && state.seqTrack == 0) {
        state.pickerFocused = true;
        return true;
    }
    if (in.navDown && state.seqTrack == NUM_MELODIC_TRACKS - 1) {
        changePage(state, +1);
        return true;
    }
    state.seqTrack = static_cast<uint8_t>(state.seqTrack + (in.navDown ? 1 : -1));
    state.activeTrack = state.seqTrack;
    return true;
}

/** @brief `[` and `]` move the note by a semitone, or by an octave with Shift. */
void transposeStep(DawState& state, AudioEngine& audio, MelodicStep& step, int semitones) {
    step.note = static_cast<uint8_t>(std::clamp(step.note + semitones, 12, 108));
    state.lastEntryNote = step.note;
    audio.previewNote(state.seqTrack, step.note, 0.70f);
    markEdited(state);
}

/** @brief Accent, slide and length. They only make sense on a step with a note. */
void editNoteDetails(DawState& state, AudioEngine& audio, const InputFrame& in, MelodicStep& step) {
    const int interval = in.shift ? 12 : 1;
    if (in.keyPressed('[')) transposeStep(state, audio, step, -interval);
    if (in.keyPressed(']')) transposeStep(state, audio, step, +interval);
    if (in.keyPressed('a')) {
        step.flags ^= STEP_ACCENT;
        markEdited(state);
        actions::showToast(state, (step.flags & STEP_ACCENT) ? "ACCENT ON" : "ACCENT OFF", 600);
    }
    if (in.keyPressed('l')) {
        step.flags ^= STEP_SLIDE;
        markEdited(state);
        actions::showToast(state, (step.flags & STEP_SLIDE) ? "SLIDE ON" : "SLIDE OFF", 600);
    }
    if (in.keyPressed('k')) {
        step.gate = changeLength(step.gate, in.shift ? -1 : +1);
        markEdited(state);
        char length[12], msg[24];
        formatLength(step.gate, length, sizeof(length));
        snprintf(msg, sizeof(msg), "LENGTH %s", length);
        actions::showToast(state, msg, 600);
    }
}

/** @brief A piano key writes its note, plays it, and moves on to the next step. */
void enterNoteFromKeyboard(DawState& state, AudioEngine& audio, const InputFrame& in, MelodicStep& step) {
    for (int c = 0; c < 128; ++c) {
        if (!in.keyPressed(static_cast<char>(c))) continue;
        const int midi = actions::mapMelodicKeyToMidi(static_cast<char>(c), state.octave);
        if (midi <= 0) continue;
        step.note = static_cast<uint8_t>(midi);
        state.lastEntryNote = step.note;
        state.lastNote = static_cast<int8_t>(midi);
        audio.previewNote(state.seqTrack, step.note, 0.75f);
        markEdited(state);
        state.seqStep = static_cast<uint8_t>((state.seqStep + 1) % NUM_STEPS);
        return;
    }
}

// ---------------------------------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------------------------------

/** @brief Where the note on `step` stops being heard, as an x position. */
int noteEndX(const MelodicStep* steps, int step, bool mono) {
    const uint8_t gate = steps[step].gate;
    if (gate <= GATE_FULL_STEP) return stepX(step) + std::max(1, CELL_W * gate / GATE_FULL_STEP);
    int last = std::min(step + gateToSteps(gate) - 1, NUM_STEPS - 1); // It may ring into the next bar
    if (mono) { // With one voice, the next note cuts it
        for (int s = step + 1; s <= last; ++s) if (steps[s].note > 0) last = s - 1;
    }
    return stepX(last) + CELL_W;
}

/** @brief Maps the pitches of a track to the height of its row, highest note on top. */
struct PitchToY {
    int low = 127, high = 0;
    int top = 0, travel = 0; // Room for a note's top edge to move in

    PitchToY(const MelodicStep* steps, int rowY) : top(rowY + 1), travel(TALL_ROW_H - NOTE_H - LENGTH_H - 3) {
        for (int s = 0; s < NUM_STEPS; ++s) {
            if (steps[s].note == 0) continue;
            low = std::min<int>(low, steps[s].note);
            high = std::max<int>(high, steps[s].note);
        }
        // Up to an octave, a semitone is always as tall. This keeps small melodies from looking like big jumps
        const int missing = 12 - (high - low);
        if (missing > 0) {
            low -= missing / 2;
            high += missing - missing / 2;
        }
    }
    int operator()(int note) const { return top + (high - note) * travel / (high - low); }
};

/** @brief Color bar and short name at the left of a row. */
void drawRowLabel(PondCanvas& canvas, const UiPalette& pal, const char* name, int y, int h,
                  uint16_t color, bool selected) {
    canvas.fillRect(4, y + 1, 2, h - 2, color);
    canvas.setTextColor(selected ? pal.text : pal.muted);
    canvas.drawString(name, 9, y + (h - 8) / 2 + 1);
}

/** @brief The selected track: every note at its pitch, with its name and length. */
void drawTallTrack(PondCanvas& canvas, const UiPalette& pal, const DawState& state, int track, int y, int playStep) {
    const MelodicStep* steps = state.activePattern().melodic[track];
    const uint16_t color = state.tracks[track].muted ? pal.border : trackColor(pal, track);
    const bool mono = AudioEngine::voiceCount(static_cast<uint8_t>(track), state.tracks[track].engine) == 1;
    const PitchToY pitchToY(steps, y);

    // Background: the first step of each beat, the cursor and the playhead
    for (int s = 0; s < NUM_STEPS; ++s) {
        const int x = stepX(s);
        const bool cursor = !state.pickerFocused && s == state.seqStep;
        if (s % 4 == 0 || cursor) canvas.fillRect(x, y, CELL_W, TALL_ROW_H, pal.card);
        if (steps[s].note == 0) canvas.fillRect(x + 4, y + TALL_ROW_H / 2, 3, 1, pal.muted);
        if (cursor) canvas.drawRect(x - 1, y - 1, CELL_W + 2, TALL_ROW_H + 2, pal.text);
        if (s == playStep) canvas.fillRect(x, y + TALL_ROW_H - 2, CELL_W, 2, pal.mint);
    }

    // Lengths go first, so that a long note never hides the name of another one
    for (int s = 0; s < NUM_STEPS; ++s) {
        if (steps[s].note == 0) continue;
        const int lineY = pitchToY(steps[s].note) + NOTE_H;
        const int endX = noteEndX(steps, s, mono);
        canvas.fillRect(stepX(s), lineY, endX - stepX(s), LENGTH_H, color);
        if (steps[s].flags & STEP_SLIDE) canvas.fillRect(std::max(stepX(s), endX - 4), lineY, 4, LENGTH_H, pal.text);
    }

    for (int s = 0; s < NUM_STEPS; ++s) {
        if (steps[s].note == 0) continue;
        const int x = stepX(s), noteY = pitchToY(steps[s].note);
        const bool accent = (steps[s].flags & STEP_ACCENT) != 0;
        const bool shaded = (s % 4 == 0) || (!state.pickerFocused && s == state.seqStep);
        char name[4];
        formatMidiShort(steps[s].note, name, sizeof(name));
        canvas.fillRect(x, noteY, CELL_W, NOTE_H, shaded ? pal.card : pal.bg); // Hides lines that pass behind
        canvas.setTextColor(accent ? pal.text : color);
        canvas.drawString(name, x, noteY);
    }
}

/** @brief A track that is not selected: only where its notes are and how long they last. */
void drawThinTrack(PondCanvas& canvas, const UiPalette& pal, const DawState& state, int track, int y, int playStep) {
    const MelodicStep* steps = state.activePattern().melodic[track];
    const uint16_t color = state.tracks[track].muted ? pal.border : trackColor(pal, track);
    const bool mono = AudioEngine::voiceCount(static_cast<uint8_t>(track), state.tracks[track].engine) == 1;
    for (int s = 0; s < NUM_STEPS; ++s) {
        canvas.fillRect(stepX(s) + 4, y + 4, 3, 1, (s % 4 == 0) ? pal.muted : pal.border);
        if (s == playStep) canvas.fillRect(stepX(s), y + THIN_ROW_H - 1, CELL_W, 1, pal.mint);
    }
    for (int s = 0; s < NUM_STEPS; ++s) {
        if (steps[s].note > 0) canvas.fillRect(stepX(s), y + 2, noteEndX(steps, s, mono) - stepX(s), 5, color);
    }
}

void drawDrums(PondCanvas& canvas, const UiPalette& pal, const DawState& state, int y, int playStep) {
    const uint16_t color = state.tracks[DRUM_TRACK].muted ? pal.border : trackColor(pal, DRUM_TRACK);
    for (int s = 0; s < NUM_STEPS; ++s) {
        const int x = stepX(s);
        if (state.activePattern().drumMask[s] != 0) canvas.fillRect(x, y + 2, CELL_W, 5, color);
        else canvas.fillRect(x + 4, y + 4, 3, 1, (s % 4 == 0) ? pal.muted : pal.border);
        if (s == playStep) canvas.fillRect(x, y + THIN_ROW_H - 1, CELL_W, 1, pal.mint);
    }
}

/** @brief Top right: everything about the step under the cursor. */
void drawStepInfo(PondCanvas& canvas, const UiPalette& pal, const DawState& state) {
    const MelodicStep& step = state.activePattern().melodic[state.seqTrack][state.seqStep];
    char info[40];
    if (step.note == 0) {
        snprintf(info, sizeof(info), "S%u  --", state.seqStep + 1U);
    } else {
        char name[8], length[12];
        formatMidiNote(step.note, name, sizeof(name));
        formatLength(step.gate, length, sizeof(length));
        snprintf(info, sizeof(info), "S%u %s %s%s%s", state.seqStep + 1U, name, length,
                 (step.flags & STEP_ACCENT) ? " ACC" : "", (step.flags & STEP_SLIDE) ? " SLD" : "");
    }
    canvas.setTextDatum(top_right);
    canvas.setTextColor(trackColor(pal, state.seqTrack));
    canvas.drawString(info, SCREEN_W - 6, 20);
    canvas.setTextDatum(top_left);
}

} // namespace

void seqOnInput(DawState& state, AudioEngine& audio, const InputFrame& in) {
    if (moveBetweenRows(state, in)) return;
    if (state.pickerFocused) {
        pickPattern(state, in);
        return;
    }
    if (in.navLeft || in.navRight) {
        stopFollowing(state);
        state.seqStep = static_cast<uint8_t>((state.seqStep + (in.navRight ? 1 : NUM_STEPS - 1)) % NUM_STEPS);
    }

    MelodicStep* steps = state.activePattern().melodic[state.seqTrack];
    MelodicStep& step = steps[state.seqStep];

    if (in.enter) { // Off, or on again with the last note written
        if (step.note > 0) {
            clearStep(step);
        } else {
            step.note = state.lastEntryNote;
            audio.previewNote(state.seqTrack, step.note, 0.75f);
        }
        markEdited(state);
    }
    if (in.backspace) {
        clearStep(step);
        markEdited(state);
    }
    if (in.del) { // Fn+Backspace: the whole track
        for (int s = 0; s < NUM_STEPS; ++s) clearStep(steps[s]);
        markEdited(state);
        char msg[24];
        snprintf(msg, sizeof(msg), "CLEARED T%u", state.seqTrack + 1U);
        actions::showToast(state, msg);
    }

    if (!in.noMod) return;
    if (step.note > 0) editNoteDetails(state, audio, in, step);
    enterNoteFromKeyboard(state, audio, in, step);
}

void seqOnDraw(PondCanvas& canvas, const UiPalette& pal,
               const DawState& state, const AudioTelemetry& tel) {
    drawPatternPicker(canvas, pal, state, state.pickerFocused);
    if (!state.pickerFocused) drawStepInfo(canvas, pal, state);
    canvas.drawFastHLine(4, 30, SCREEN_W - 8, pal.border);

    const int playStep = playingStep(state, tel);
    int y = GRID_Y;
    for (int t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        const bool selected = (t == state.seqTrack);
        const int h = selected ? TALL_ROW_H : THIN_ROW_H;
        const uint16_t color = state.tracks[t].muted ? pal.border : trackColor(pal, t);
        drawRowLabel(canvas, pal, TRACK_SHORT_NAMES[t], y, h, color, selected);
        if (selected) drawTallTrack(canvas, pal, state, t, y, playStep);
        else drawThinTrack(canvas, pal, state, t, y, playStep);
        y += h + ROW_GAP;
    }
    drawRowLabel(canvas, pal, "DR", y, THIN_ROW_H, trackColor(pal, DRUM_TRACK), false);
    drawDrums(canvas, pal, state, y, playStep);
}

} // namespace views
} // namespace pond
