/**
 * @file view_seq.cpp
 * @brief `VIEW_SEQ`: the notes and chords of the three melodic tracks, 16 steps each.
 *
 * The selected track is tall, and shows its notes by pitch with a line under each one for its length.
 * Accents are white, and a slide has a white end on its line. A chord is a stack of names with one line.
 * The other tracks and the drums are thin strips. From top to bottom the cursor goes through the
 * pattern picker, the three tracks, and then the AUTO page below.
 */

#include "view_registry.h"
#include "daw_actions.h"
#include "patch_names.h"
#include "pattern_picker.h"
#include "platform_hal.h"

#include <algorithm>
#include <stdio.h>
#include <string.h>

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
constexpr int CHORD_NOTE_H = 8; // Names in a chord are packed tighter, to fit four of them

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

constexpr int LOWEST_NOTE = 12, HIGHEST_NOTE = 108; // C0 to C8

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

/** @brief Call after writing notes: plays them, and remembers them for Enter. */
void notesWritten(DawState& state, AudioEngine& audio, const MelodicStep& step) {
    if (!step.empty()) {
        memcpy(state.lastEntry.notes, step.notes, sizeof(step.notes));
        audio.previewStep(state.seqTrack, step);
    }
    markEdited(state);
}

/** @brief `[` and `]` move the note or the whole chord by a semitone, or by an octave with Shift. */
void transposeStep(DawState& state, AudioEngine& audio, MelodicStep& step, int semitones) {
    const int count = step.count();
    // At the ends of the range the chord stops as a whole, so that it keeps its shape
    semitones = std::max(semitones, LOWEST_NOTE - step.notes[0]);
    semitones = std::min(semitones, HIGHEST_NOTE - step.notes[count - 1]);
    for (int i = 0; i < count; ++i) step.notes[i] = static_cast<uint8_t>(step.notes[i] + semitones);
    notesWritten(state, audio, step);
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

/**
 * @brief Writes the piano keys that were just pressed.
 *
 * A key writes its note and moves on to the next step. Keys pressed together with it join it as a chord.
 * With Shift, a key adds its note to the step under the cursor, or takes it away, and the cursor stays.
 */
void enterNotesFromKeyboard(DawState& state, AudioEngine& audio, const InputFrame& in) {
    constexpr uint32_t TOGETHER_MS = 80; // Fingers never land at the same instant
    MelodicStep* steps = state.activePattern().melodic[state.seqTrack];
    MelodicStep* written = nullptr;

    for (int c = 0; c < 128; ++c) {
        if (!in.keyPressed(static_cast<char>(c))) continue;
        const int midi = actions::mapMelodicKeyToMidi(static_cast<char>(c), state.octave);
        if (midi <= 0) continue;
        const uint8_t note = static_cast<uint8_t>(midi);
        state.lastNote = static_cast<int8_t>(midi);

        if (in.shift) {
            written = &steps[state.seqStep];
            state.chordStep = -1;
            if (written->has(note)) {
                written->removeNote(note);
                if (written->empty()) clearStep(*written);
            } else if (!written->addNote(note)) {
                actions::showToast(state, "4 NOTES MAX", 800);
            }
        } else if (state.chordStep >= 0 && platform::nowMs() - state.chordMs < TOGETHER_MS) {
            written = &steps[state.chordStep];
            written->addNote(note);
        } else {
            written = &steps[state.seqStep];
            written->setNote(note);
            state.chordStep = static_cast<int8_t>(state.seqStep);
            state.chordMs = platform::nowMs();
            state.seqStep = static_cast<uint8_t>((state.seqStep + 1) % NUM_STEPS);
        }
    }
    if (written) notesWritten(state, audio, *written);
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
        for (int s = step + 1; s <= last; ++s) if (!steps[s].empty()) last = s - 1;
    }
    return stepX(last) + CELL_W;
}

/** @brief Maps the pitches of a track to the height of its row, highest note on top. */
struct PitchToY {
    int low = 127, high = 0;
    int top = 0, travel = 0; // Room for a note's top edge to move in

    PitchToY(const MelodicStep* steps, int rowY) : top(rowY + 1), travel(TALL_ROW_H - NOTE_H - LENGTH_H - 3) {
        for (int s = 0; s < NUM_STEPS; ++s) {
            if (steps[s].empty()) continue;
            low = std::min<int>(low, steps[s].notes[0]);
            high = std::max<int>(high, steps[s].notes[steps[s].count() - 1]);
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

/** @brief Where the names of a step's notes go: at their pitch, but never on top of each other. */
void placeChord(const MelodicStep& step, const PitchToY& pitchToY, int* noteY) {
    const int count = step.count();
    for (int i = 0; i < count; ++i) noteY[i] = pitchToY(step.notes[i]);
    // Going up from the lowest note, push each name off the one below...
    for (int i = 1; i < count; ++i) noteY[i] = std::min(noteY[i], noteY[i - 1] - CHORD_NOTE_H);
    // ...and if that went past the top of the row, push them all down again
    if (count > 0) noteY[count - 1] = std::max(noteY[count - 1], pitchToY.top);
    for (int i = count - 2; i >= 0; --i) noteY[i] = std::max(noteY[i], noteY[i + 1] + CHORD_NOTE_H);
}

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
    const bool mono = state.tracks[track].isMono();
    const PitchToY pitchToY(steps, y);

    // Background: the first step of each beat, the cursor and the playhead
    for (int s = 0; s < NUM_STEPS; ++s) {
        const int x = stepX(s);
        const bool cursor = !state.pickerFocused && s == state.seqStep;
        if (s % 4 == 0 || cursor) canvas.fillRect(x, y, CELL_W, TALL_ROW_H, pal.card);
        if (steps[s].empty()) canvas.fillRect(x + 4, y + TALL_ROW_H / 2, 3, 1, pal.muted);
        if (cursor) canvas.drawRect(x - 1, y - 1, CELL_W + 2, TALL_ROW_H + 2, pal.text);
        if (s == playStep) canvas.fillRect(x, y + TALL_ROW_H - 2, CELL_W, 2, pal.mint);
    }

    // Lengths go first, so that a long note never hides the name of another one
    for (int s = 0; s < NUM_STEPS; ++s) {
        if (steps[s].empty()) continue;
        int noteY[MAX_CHORD_NOTES];
        placeChord(steps[s], pitchToY, noteY);
        const int lineY = noteY[0] + NOTE_H; // The notes of a chord last as long as each other: one line for all
        const int endX = noteEndX(steps, s, mono);
        canvas.fillRect(stepX(s), lineY, endX - stepX(s), LENGTH_H, color);
        if (steps[s].flags & STEP_SLIDE) canvas.fillRect(std::max(stepX(s), endX - 4), lineY, 4, LENGTH_H, pal.text);
    }

    for (int s = 0; s < NUM_STEPS; ++s) {
        const int x = stepX(s);
        const bool accent = (steps[s].flags & STEP_ACCENT) != 0;
        const bool shaded = (s % 4 == 0) || (!state.pickerFocused && s == state.seqStep);
        int noteY[MAX_CHORD_NOTES];
        placeChord(steps[s], pitchToY, noteY);
        for (int i = steps[s].count() - 1; i >= 0; --i) {
            const bool silent = mono && i > 0; // A MONO track only plays the lowest note of a chord
            char name[4];
            formatMidiShort(steps[s].notes[i], name, sizeof(name));
            canvas.fillRect(x, noteY[i], CELL_W, NOTE_H, shaded ? pal.card : pal.bg); // Hides lines that pass behind
            canvas.setTextColor(silent ? pal.muted : accent ? pal.text : color);
            canvas.drawString(name, x, noteY[i]);
        }
    }
}

/** @brief A track that is not selected: only where its notes are and how long they last. */
void drawThinTrack(PondCanvas& canvas, const UiPalette& pal, const DawState& state, int track, int y, int playStep) {
    const MelodicStep* steps = state.activePattern().melodic[track];
    const uint16_t color = state.tracks[track].muted ? pal.border : trackColor(pal, track);
    const bool mono = state.tracks[track].isMono();
    for (int s = 0; s < NUM_STEPS; ++s) {
        canvas.fillRect(stepX(s) + 4, y + 4, 3, 1, (s % 4 == 0) ? pal.muted : pal.border);
        if (s == playStep) canvas.fillRect(stepX(s), y + THIN_ROW_H - 1, CELL_W, 1, pal.mint);
    }
    for (int s = 0; s < NUM_STEPS; ++s) {
        if (!steps[s].empty()) canvas.fillRect(stepX(s), y + 2, noteEndX(steps, s, mono) - stepX(s), 5, color);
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

/** @brief The name of a note or chord: "C4", "Cm7", or "3 NOTES" if it isn't one of the usual chords. */
void formatNotes(const MelodicStep& step, char* out, size_t size) {
    static const char* const NOTE_NAMES[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    // Bit n = the chord has a note n semitones above its root
    struct ChordShape { uint16_t semitones; const char* name; };
    static constexpr ChordShape SHAPES[] = {
        {0x091, ""},   {0x089, "m"},    {0x049, "dim"},  {0x111, "aug"},  {0x085, "sus2"}, {0x0A1, "sus4"},
        {0x081, "5"},  {0x491, "7"},    {0x891, "maj7"}, {0x489, "m7"},   {0x889, "mM7"},  {0x449, "m7b5"},
        {0x249, "dim7"}, {0x291, "6"},  {0x289, "m6"},   {0x095, "add9"}, {0x08D, "madd9"}
    };
    const int count = step.count();
    if (count == 1) {
        formatMidiNote(step.notes[0], out, size);
        return;
    }
    // The root is most often the lowest note. If that gives no chord, it may be an inversion
    for (int r = 0; r < count; ++r) {
        uint16_t semitones = 0;
        for (int i = 0; i < count; ++i) semitones |= static_cast<uint16_t>(1U << ((step.notes[i] - step.notes[r] + 120) % 12));
        for (const ChordShape& shape : SHAPES) {
            if (shape.semitones != semitones) continue;
            snprintf(out, size, "%s%s", NOTE_NAMES[step.notes[r] % 12], shape.name);
            return;
        }
    }
    snprintf(out, size, "%d NOTES", count);
}

/** @brief Top right: everything about the step under the cursor. */
void drawStepInfo(PondCanvas& canvas, const UiPalette& pal, const DawState& state) {
    const MelodicStep& step = state.activePattern().melodic[state.seqTrack][state.seqStep];
    char info[40];
    if (step.empty()) {
        snprintf(info, sizeof(info), "S%u  --", state.seqStep + 1U);
    } else {
        char name[12], length[12];
        formatNotes(step, name, sizeof(name));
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

    if (in.enter) { // Off, or on again with the last note or chord written
        if (step.empty()) {
            memcpy(step.notes, state.lastEntry.notes, sizeof(step.notes));
            notesWritten(state, audio, step);
        } else {
            clearStep(step);
            markEdited(state);
        }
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
    if (!step.empty()) editNoteDetails(state, audio, in, step);
    enterNotesFromKeyboard(state, audio, in);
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
