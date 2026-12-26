/**
 * @file daw_actions.cpp
 * @brief Implementation of shared Core 1 DAW state mutations and key-to-MIDI mappers.
 */

#include "daw_actions.h"
#include "patch_names.h"
#include "platform_hal.h"

#include <stdio.h>

namespace pond {
namespace actions {

void showToast(DawState& state, const char* msg, uint32_t durationMs) {
    snprintf(state.toastText, sizeof(state.toastText), "%s", msg);
    state.toastUntilMs = platform::nowMs() + durationMs;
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

int mapMidiNoteToDrumLane(uint8_t midiNote) {
    for (int l = 0; l < NUM_DRUM_LANES; ++l) {
        if (DRUM_LANE_NOTES[l] == midiNote) return l;
    }
    // Common GM drum kit aliases so standard MIDI controllers/pads map naturally
    switch (midiNote) {
        case 36: return 0; // GM Bass Drum 1 -> BD
        case 40: return 1; // GM Electric Snare -> SD
        case 44: return 3; // GM Pedal Hi-Hat -> CH
        case 41:
        case 43: return 5; // GM Floor Tom -> LT
        default: return -1;
    }
}

void recordLiveNote(DawState& state, AudioEngine& audio, uint8_t track,
                    uint8_t midiNote, bool accent, int drumLaneOverride) {
    const auto& tel = audio.telemetry();
    if (!state.liveRec || !tel.playing || track >= NUM_TRACKS) return;

    uint16_t sp = tel.stepPos;
    uint8_t curStp = static_cast<uint8_t>(sp >> 8);
    uint8_t frac   = static_cast<uint8_t>(sp & 0xFF);
    bool roundNext = (frac >= 128);
    uint8_t stp = roundNext
        ? static_cast<uint8_t>((curStp + 1) % NUM_STEPS)
        : curStp;

    uint8_t recPatIdx = (tel.playingPattern < NUM_PATTERNS) ? tel.playingPattern : 0;
    // If a hit late on step 15 rounds forward to step 0, mirror AudioEngine's bar-wrap
    // pattern rule so the downbeat lands in the incoming bar instead of the outgoing one.
    if (roundNext && curStp == (NUM_STEPS - 1)) {
        if (state.queuedPattern >= 0 && state.queuedPattern < NUM_PATTERNS) {
            recPatIdx = static_cast<uint8_t>(state.queuedPattern);
        } else if (!state.loopSinglePattern) {
            for (uint8_t i = 0; i < NUM_PATTERNS; ++i) {
                uint8_t cand = static_cast<uint8_t>((recPatIdx + i + 1U) % NUM_PATTERNS);
                if (state.editBank.slots[cand].enabled) {
                    recPatIdx = cand;
                    break;
                }
            }
        }
    }

    Pattern& recPat = state.editBank.slots[recPatIdx];
    if (track < NUM_MELODIC_TRACKS) {
        MelodicStep ms = {
            midiNote,
            2,
            accent ? STEP_ACCENT : STEP_NONE
        };
        recPat.melodic[track][stp] = ms;
        if (roundNext) audio.skipNextStepOnce(track, stp);
        state.patternDirty = true;
    } else {
        int lane = (drumLaneOverride >= 0) ? drumLaneOverride : mapMidiNoteToDrumLane(midiNote);
        if (lane >= 0 && lane < NUM_DRUM_LANES) {
            uint8_t bit = static_cast<uint8_t>(1U << lane);
            recPat.drumMask[stp] |= bit;
            if (accent) recPat.drumAccent[stp] |= bit;
            if (roundNext) audio.skipNextStepOnce(DRUM_TRACK, stp, bit);
            state.patternDirty = true;
        }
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

void commitPatternIfDirty(DawState& state, AudioEngine& audio) {
    if (!state.patternDirty) return;
    uint8_t next = static_cast<uint8_t>((state.patternIdx + 1U) % DawState::AUDIO_BANK_SLOTS);
    state.patterns[next] = state.editBank; // Copy full 8-slot bank into the next rotating ring slot
    audio.setPatternBank(&state.patterns[next]);
    state.patternIdx = next;
    state.patternDirty = false;
}

void selectEditPattern(DawState& state, uint8_t idx) {
    if (idx >= NUM_PATTERNS) return;
    state.currentEditPattern = idx;
    char msg[24];
    snprintf(msg, sizeof(msg), "EDIT: P%u", idx + 1U);
    showToast(state, msg, 750);
}

void togglePatternEnabled(DawState& state, uint8_t idx) {
    if (idx >= NUM_PATTERNS) return;
    Pattern& slot = state.editBank.slots[idx];

    if (slot.enabled) {
        // Count active slots so we never leave the bank with zero enabled patterns
        uint8_t activeCount = 0;
        for (uint8_t i = 0; i < NUM_PATTERNS; ++i) {
            if (state.editBank.slots[i].enabled) ++activeCount;
        }
        if (activeCount <= 1) {
            showToast(state, "NEED 1 ACTIVE", 900);
            return;
        }
    }

    slot.enabled = !slot.enabled;
    state.patternDirty = true;
    char msg[24];
    snprintf(msg, sizeof(msg), "P%u %s", idx + 1U, slot.enabled ? "ENABLED" : "SKIPPED");
    showToast(state, msg, 750);
}

void queuePattern(DawState& state, AudioEngine& audio, uint8_t idx) {
    if (idx >= NUM_PATTERNS) return;
    if (state.queuedPattern == static_cast<int8_t>(idx)) {
        // Pressing queue on the already-queued slot cancels the pending jump
        state.queuedPattern = -1;
        audio.setQueuedPattern(-1);
        showToast(state, "QUEUE CANCELLED", 700);
        return;
    }

    state.queuedPattern = static_cast<int8_t>(idx);
    audio.setQueuedPattern(state.queuedPattern);
    char msg[24];
    snprintf(msg, sizeof(msg), "QUEUED -> P%u", idx + 1U);
    showToast(state, msg, 800);
}

void toggleLoopSingle(DawState& state, AudioEngine& audio) {
    state.loopSinglePattern = !state.loopSinglePattern;
    audio.setLoopSingle(state.loopSinglePattern);
    showToast(state, state.loopSinglePattern ? "MODE: LOOP 1" : "MODE: CYCLE", 800);
}

void copyPattern(DawState& state, uint8_t idx) {
    if (idx >= NUM_PATTERNS) return;
    state.clipboard = state.editBank.slots[idx];
    state.clipboardValid = true;
    char msg[24];
    snprintf(msg, sizeof(msg), "COPIED P%u", idx + 1U);
    showToast(state, msg, 750);
}

void pastePattern(DawState& state, uint8_t idx) {
    if (idx >= NUM_PATTERNS) return;
    if (!state.clipboardValid) {
        showToast(state, "CLIPBOARD EMPTY", 800);
        return;
    }
    bool keepEnabled = state.editBank.slots[idx].enabled;
    state.editBank.slots[idx] = state.clipboard;
    state.editBank.slots[idx].enabled = keepEnabled;
    state.patternDirty = true;
    char msg[24];
    snprintf(msg, sizeof(msg), "PASTED -> P%u", idx + 1U);
    showToast(state, msg, 800);
}

void clearPattern(DawState& state, uint8_t idx) {
    if (idx >= NUM_PATTERNS) return;
    Pattern& p = state.editBank.slots[idx];
    for (int t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        for (int s = 0; s < NUM_STEPS; ++s) {
            p.melodic[t][s] = {0, 2, STEP_NONE};
        }
    }
    for (int s = 0; s < NUM_STEPS; ++s) {
        p.drumMask[s] = 0;
        p.drumAccent[s] = 0;
    }
    state.patternDirty = true;
    char msg[24];
    snprintf(msg, sizeof(msg), "CLEARED P%u", idx + 1U);
    showToast(state, msg, 800);
}

void syncPlayingPattern(DawState& state, const AudioEngine& audio) {
    uint8_t live = audio.telemetry().playingPattern;
    if (live >= NUM_PATTERNS) live = 0;
    if (live != state.currentPlayPattern) {
        state.currentPlayPattern = live;
        state.dirty = true;
    }

    // Core 0's atomic `_queuedPattern` is the single source of truth (clears cleanly even if re-queueing same slot)
    int8_t q = audio.queuedPattern();
    if (q != state.queuedPattern) {
        state.queuedPattern = q;
        state.dirty = true;
    }
}

} // namespace actions
} // namespace pond
