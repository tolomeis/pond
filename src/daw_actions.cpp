/**
 * @file daw_actions.cpp
 * @brief Implementation of shared Core 1 DAW state mutations and key-to-MIDI mappers.
 */

#include "daw_actions.h"
#include "patch_names.h"

#include <Arduino.h>
#include <stdio.h>

namespace pond {
namespace actions {

void showToast(DawState& state, const char* msg, uint32_t durationMs) {
    snprintf(state.toastText, sizeof(state.toastText), "%s", msg);
    state.toastUntilMs = millis() + durationMs;
    state.dirty = true;
}

void releaseAllNotes(DawState& state, AudioEngine& audio) {
    for (int n = 0; n < 128; ++n) {
        if (state.pressedNotes[n]) {
            state.pressedNotes[n] = 0;
            audio.noteOff(state.activeTrack, static_cast<uint8_t>(n));
            state.dirty = true;
        }
    }
}

int mapMelodicKeyToMidi(char c, int8_t octave) {
    int offset = -1;
    switch (c) {
        // Lower chromatic octave (C..B)
        case 'z': offset = 0;  break;
        case 's': offset = 1;  break;
        case 'x': offset = 2;  break;
        case 'd': offset = 3;  break;
        case 'c': offset = 4;  break;
        case 'v': offset = 5;  break;
        case 'g': offset = 6;  break;
        case 'b': offset = 7;  break;
        case 'h': offset = 8;  break;
        case 'n': offset = 9;  break;
        case 'j': offset = 10; break;
        case 'm': offset = 11; break;

        // Upper chromatic octave (C+1..E+2)
        case 'q': offset = 12; break;
        case '2': offset = 13; break;
        case 'w': offset = 14; break;
        case '3': offset = 15; break;
        case 'e': offset = 16; break;
        case 'r': offset = 17; break;
        case '5': offset = 18; break;
        case 't': offset = 19; break;
        case '6': offset = 20; break;
        case 'y': offset = 21; break;
        case '7': offset = 22; break;
        case 'u': offset = 23; break;
        case 'i': offset = 24; break;
        case '9': offset = 25; break;
        case 'o': offset = 26; break;
        case '0': offset = 27; break;
        case 'p': offset = 28; break;
        default:  return -1;
    }

    int midi = (octave + 1) * 12 + offset; // octave=4 -> C4=60
    if (midi < 1 || midi > 127) return -1;
    return midi;
}

int mapDrumKeyToLane(char c) {
    switch (c) {
        case 'z': return 0; // BD (Kick)
        case 'x': return 1; // SD (Snare)
        case 'c': return 2; // CP (Clap)
        case 'v': return 3; // CH (Closed Hat)
        case 'b': return 4; // OH (Open Hat)
        case 'n': return 5; // LT (Low Tom)
        case 'm': return 6; // CB (Cowbell)
        case 'a': return 7; // MA (Maracas)
        default:  return -1;
    }
}

void cycleTrackPatch(DawState& state, AudioEngine& audio, uint8_t track, int delta) {
    if (track >= NUM_MELODIC_TRACKS) return;
    TrackConfig& tr = state.tracks[track];
    uint8_t maxP = (tr.engine == ENGINE_PIANO) ? 4 : 128;
    int next = (static_cast<int>(tr.patchIdx) + delta + maxP) % maxP;
    tr.patchIdx = static_cast<uint8_t>(next);
    resetTrackFilter(tr);
    resetTrackAdsr(tr);
    releaseAllNotes(state, audio);
    audio.setTrackPatch(track, tr.engine, tr.patchIdx);

    char lbl[32];
    formatPatchLabel(tr.engine, tr.patchIdx, lbl, sizeof(lbl));
    showToast(state, lbl);
}

void cycleTrackEngine(DawState& state, AudioEngine& audio, uint8_t track) {
    if (track >= NUM_MELODIC_TRACKS) return;
    TrackConfig& tr = state.tracks[track];
    EngineType next = static_cast<EngineType>((tr.engine + 1) % 3); // JUNO -> DX7 -> PIANO
    tr.engine = next;
    tr.patchIdx = 0;
    resetTrackFilter(tr);
    resetTrackAdsr(tr);
    releaseAllNotes(state, audio);
    audio.setTrackPatch(track, tr.engine, tr.patchIdx);

    char msg[32];
    snprintf(msg, sizeof(msg), "T%u ENG: %s", track + 1, ENGINE_SHORT_NAMES[next]);
    showToast(state, msg);
}

void adjustBpm(DawState& state, AudioEngine& audio, int delta) {
    int next = static_cast<int>(state.bpm) + delta;
    if (next < 40) next = 40;
    if (next > 240) next = 240;
    state.bpm = static_cast<uint16_t>(next);
    audio.setBpm(state.bpm);
    char msg[20];
    snprintf(msg, sizeof(msg), "BPM %u", state.bpm);
    showToast(state, msg);
}

void adjustSwing(DawState& state, AudioEngine& audio, int delta) {
    int next = static_cast<int>(state.swingPct) + delta;
    if (next < 50) next = 50;
    if (next > 75) next = 75;
    state.swingPct = static_cast<uint8_t>(next);
    audio.setSwing(state.swingPct);
    char msg[20];
    snprintf(msg, sizeof(msg), "SWING %u%%", state.swingPct);
    showToast(state, msg);
}

void adjustMasterVol(DawState& state, AudioEngine& audio, float delta) {
    state.masterVol += delta;
    if (state.masterVol < 0.0f) state.masterVol = 0.0f;
    if (state.masterVol > 1.0f) state.masterVol = 1.0f;
    audio.setMasterVolume(state.masterVol);
    char msg[20];
    snprintf(msg, sizeof(msg), "VOL %d%%", static_cast<int>(state.masterVol * 100.0f + 0.5f));
    showToast(state, msg);
}

void toggleSyncMode(DawState& state, AudioEngine& audio) {
    state.syncMode = static_cast<SyncMode>((state.syncMode + 1) % SYNC_COUNT);
    audio.setSyncMode(state.syncMode);
    showToast(state, (state.syncMode == SYNC_PO_G1) ? "SYNC: PO G1 ON" : "SYNC: OFF");
}

void commitPatternIfDirty(DawState& state, AudioEngine& audio) {
    if (!state.patternDirty) return;
    uint8_t next = 1 - state.audioPatternIdx;
    state.audioPatterns[next] = state.pattern;
    audio.setPattern(&state.audioPatterns[next]);
    state.audioPatternIdx = next;
    state.patternDirty = false;
}

} // namespace actions
} // namespace pond
