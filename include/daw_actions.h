#pragma once

/**
 * @file daw_actions.h
 * @brief Shared Core 1 DAW state mutations and keyboard-to-music helpers callable from any view.
 *
 * Centralizing common actions here keeps individual view handlers concise and ensures
 * Core 1 UI state (`DawState`) and Core 0 audio state (`AudioEngine`) always stay in sync.
 */

#include "daw_types.h"
#include "audio_engine.h"
#include "input_frame.h"

namespace pond {
namespace actions {

/** @brief Displays a temporary notification banner in the bottom status strip. */
void showToast(DawState& state, const char* msg, uint32_t durationMs = 1100);

/** @brief Sends `noteOff` for every currently held live key in `state.pressedNotes[]`. */
void releaseAllNotes(DawState& state, AudioEngine& audio);

/** @brief Moves the keyboard octave (C1..C6). */
void shiftOctave(DawState& state, AudioEngine& audio, int delta);

/** @brief Plays (and live-records) the selected track with the letter keys, as a piano or drum pads. */
void playKeyboard(DawState& state, AudioEngine& audio, const InputFrame& in);

/** @brief Maps a lower-case QWERTY key (`z..m`, `q..p` + accidentals) to MIDI note (1..127), or -1. */
int mapMelodicKeyToMidi(char c, int8_t octave);

/** @brief Maps a lower-case drum pad key (`z,x,c,v,b,n,m,a`) to drum lane 0..7, or -1. */
int mapDrumKeyToLane(char c);

/** @brief Maps a GM MIDI note (35/36=BD, 38/40=SD, 39=CP, 42/44=CH, 46=OH, 45=LT, 56=CB, 70=MA) to lane 0..7, or -1. */
int mapMidiNoteToDrumLane(uint8_t midiNote);

/**
 * @brief Quantizes a live-played note to the nearest 16th step (including bar-wrap) and writes it
 *        into `state.editBank` when `state.liveRec` and playback are active.
 *
 * Shared between `VIEW_PLAY` QWERTY/pad input and external MIDI IN live recording.
 */
void recordLiveNote(DawState& state, AudioEngine& audio, uint8_t track,
                    uint8_t midiNote, bool accent, int drumLaneOverride = -1);

/** @brief Allocates delay/reverb memory if any knob, LFO or motion lane can feed that effect. */
void ensureFx(DawState& state, AudioEngine& audio);

/**
 * @brief Sets any track/global parameter from any source (keys, MIDI CC, later GPIO knobs).
 *
 * Clamps, updates `state`, tells the audio engine, allocates effect memory when first needed, and
 * motion-records the change while REC is armed and the transport runs.
 */
void setParam(DawState& state, AudioEngine& audio, uint8_t track, ParamId id, float value, bool fromMidi = false);

/** @brief Moves a parameter one key press up/down (`fine` = smaller step) and shows its value. */
void nudgeParam(DawState& state, AudioEngine& audio, uint8_t track, ParamId id, int dir, bool fine);

/** @brief Resets the `ParamFlags` group(s) of a track to defaults / factory patch. */
void resetParams(DawState& state, AudioEngine& audio, uint8_t track, uint8_t groups);

/** @brief Keeps writing motion-recorded knobs into the pattern as the playhead moves. Call every UI tick. */
void tickMotionRec(DawState& state, const AudioEngine& audio);

/** @brief True when `track` has recorded motion in the pattern being edited. */
bool hasMotion(const DawState& state, uint8_t track);

/** @brief True if `param` of `track` can be automated: the track has that knob, and it can move while playing. */
bool canAutomate(const DawState& state, uint8_t track, uint8_t param);

/** @brief Uses the free lane `lane` of `pattern` for a knob, starting from its current position on every step. */
void addMotion(DawState& state, AudioEngine& audio, uint8_t pattern, uint8_t lane, uint8_t track, uint8_t param);

/** @brief Sets one step of a lane (`0..MOTION_SCALE`, or `MOTION_EMPTY`). */
void setMotionStep(DawState& state, uint8_t pattern, uint8_t lane, uint8_t step, uint8_t val);

/** @brief Frees a lane: the knob goes back to its own position. */
void removeMotion(DawState& state, uint8_t pattern, uint8_t lane);

/** @brief Deletes `track`'s recorded motion from the pattern being edited. */
void clearMotion(DawState& state, uint8_t track);

/** @brief Stops playback and sends the whole song in `state` to the audio engine (load, new, demo). */
void pushFullState(DawState& state, AudioEngine& audio);

/** @brief Advances or rewinds a melodic track's preset index by `delta` (wrapping cleanly). */
void cycleTrackPatch(DawState& state, AudioEngine& audio, uint8_t track, int delta);

/** @brief Steps a melodic track through JUNO, DX7, PIANO, ANALOG and ADDITIVE. */
void cycleTrackEngine(DawState& state, AudioEngine& audio, uint8_t track, int delta = +1);

/** @brief Adjusts global BPM by `delta` (clamped 40..240), updates Core 0, and shows a toast. */
void adjustBpm(DawState& state, AudioEngine& audio, int delta);

/** @brief Adjusts global swing percentage by `delta` (clamped 50..75), updates Core 0, and shows a toast. */
void adjustSwing(DawState& state, AudioEngine& audio, int delta);

/** @brief Adjusts global master volume by `delta` (clamped 0..1), updates Core 0, and shows a toast. */
void adjustMasterVol(DawState& state, AudioEngine& audio, float delta);

/** @brief Publishes Core 1's modified `state.editBank` to Core 0 via the double-buffered swap. */
void commitPatternIfDirty(DawState& state, AudioEngine& audio);

/** @brief Selects which pattern slot (0..NUM_PATTERNS-1) Core 1 is viewing/editing in SEQ/DRUM. */
void selectEditPattern(DawState& state, uint8_t idx);

/** @brief Toggles a pattern slot's enabled flag (refuses to disable the last remaining active slot). */
void togglePatternEnabled(DawState& state, uint8_t idx);

/** @brief Queues a pattern slot for next bar boundary (or cancels if already queued). */
void queuePattern(DawState& state, AudioEngine& audio, uint8_t idx);

/** @brief What the sequencer plays: every enabled pattern in turn, one pattern, or the arrangement. */
const char* playModeName(const DawState& state);

/** @brief Steps through CYCLE, LOOP 1 and SONG (SONG only once the arrangement has a row). */
void cyclePlayMode(DawState& state, AudioEngine& audio);

/** @brief Copies `row` into the arrangement at `idx`. The first row ever added switches to SONG. */
bool insertSongRow(DawState& state, AudioEngine& audio, uint8_t idx, SongRow row);
void deleteSongRow(DawState& state, AudioEngine& audio, uint8_t idx);

/** @brief Swaps row `idx` with the one above (-1) or below (+1). Returns false at the ends. */
bool moveSongRow(DawState& state, uint8_t idx, int delta);

/** @brief Plays the arrangement from row `idx`: at the next bar, or on the next Play. */
void queueSongRow(DawState& state, AudioEngine& audio, uint8_t idx);

/** @brief Copies pattern slot `idx` into `state.clipboard`. */
void copyPattern(DawState& state, uint8_t idx);

/** @brief Pastes `state.clipboard` into pattern slot `idx` (preserving its enabled flag). */
void pastePattern(DawState& state, uint8_t idx);

/** @brief Clears all melodic and drum steps in pattern slot `idx` (preserving its enabled flag). */
void clearPattern(DawState& state, uint8_t idx);

/** @brief Syncs `state.currentPlayPattern` and `state.queuedPattern` from Core 0. */
void syncPlayingPattern(DawState& state, const AudioEngine& audio);

} // namespace actions
} // namespace pond
