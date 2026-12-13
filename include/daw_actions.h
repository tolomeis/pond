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

namespace pond {
namespace actions {

/** @brief Displays a temporary notification banner in the bottom status strip. */
void showToast(DawState& state, const char* msg, uint32_t durationMs = 1100);

/** @brief Sends `noteOff` for every currently held live key in `state.pressedNotes[]`. */
void releaseAllNotes(DawState& state, AudioEngine& audio);

/** @brief Maps a lower-case QWERTY key (`z..m`, `q..p` + accidentals) to MIDI note (1..127), or -1. */
int mapMelodicKeyToMidi(char c, int8_t octave);

/** @brief Maps a lower-case drum pad key (`z,x,c,v,b,n,m,a`) to drum lane 0..7, or -1. */
int mapDrumKeyToLane(char c);

/** @brief Advances or rewinds a melodic track's preset index by `delta` (wrapping cleanly). */
void cycleTrackPatch(DawState& state, AudioEngine& audio, uint8_t track, int delta);

/** @brief Cycles a melodic track's synth engine: `ENGINE_JUNO -> ENGINE_DX7 -> ENGINE_PIANO`. */
void cycleTrackEngine(DawState& state, AudioEngine& audio, uint8_t track);

/** @brief Adjusts global BPM by `delta` (clamped 40..240), updates Core 0, and shows a toast. */
void adjustBpm(DawState& state, AudioEngine& audio, int delta);

/** @brief Adjusts global swing percentage by `delta` (clamped 50..75), updates Core 0, and shows a toast. */
void adjustSwing(DawState& state, AudioEngine& audio, int delta);

/** @brief Adjusts global master volume by `delta` (clamped 0..1), updates Core 0, and shows a toast. */
void adjustMasterVol(DawState& state, AudioEngine& audio, float delta);

/** @brief Toggles Grove G1 PO-SYNC clock output (`SYNC_OFF` <-> `SYNC_PO_G1`) and shows a toast. */
void toggleSyncMode(DawState& state, AudioEngine& audio);

/** @brief Publishes Core 1's modified `state.pattern` to Core 0 via the double-buffered pattern swap. */
void commitPatternIfDirty(DawState& state, AudioEngine& audio);

} // namespace actions
} // namespace pond
