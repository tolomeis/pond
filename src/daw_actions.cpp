/**
 * @file daw_actions.cpp
 * @brief Implementation of shared Core 1 DAW state mutations and key-to-MIDI mappers.
 */

#include "daw_actions.h"
#include "patch_names.h"
#include "platform_hal.h"

#include <stdio.h>
#include <string.h>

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
    const int lane = drumLaneForNote(midiNote);
    if (lane >= 0) return lane;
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

void shiftOctave(DawState& state, AudioEngine& audio, int delta) {
    const int next = state.octave + delta;
    if (next < 1 || next > 6) return;
    releaseAllNotes(state, audio);
    state.octave = static_cast<int8_t>(next);
    char msg[20];
    snprintf(msg, sizeof(msg), "OCTAVE C%d", state.octave);
    showToast(state, msg);
}

void playKeyboard(DawState& state, AudioEngine& audio, const InputFrame& in) {
    // Polyphonic key diffing: scan currently held keys -> emit exact noteOn / noteOff pairs
    bool curNotes[128] = {false};
    if (in.noMod && in.curDown) {
        for (int c = 0; c < 128; ++c) {
            if (!in.curDown[c]) continue;
            int midi = -1;
            int drumLane = -1;
            if (state.activeTrack == DRUM_TRACK) {
                drumLane = mapDrumKeyToLane(static_cast<char>(c));
                if (drumLane >= 0) midi = DRUM_LANE_NOTES[drumLane];
            } else {
                midi = mapMelodicKeyToMidi(static_cast<char>(c), state.octave);
            }

            if (midi > 0 && midi < 128) {
                curNotes[midi] = true;
                if (!state.pressedNotes[midi]) {
                    state.pressedNotes[midi] = 1;
                    state.lastNote = static_cast<int8_t>(midi);
                    audio.noteOn(state.activeTrack, static_cast<uint8_t>(midi), 0.85f);
                    state.dirty = true;

                    recordLiveNote(state, audio, state.activeTrack,
                                            static_cast<uint8_t>(midi), in.shift, drumLane);
                }
            }
        }
    }

    // Release any keys held on the previous tick that are now released
    for (int n = 0; n < 128; ++n) {
        if (state.pressedNotes[n] && !curNotes[n]) {
            state.pressedNotes[n] = 0;
            audio.noteOff(state.activeTrack, static_cast<uint8_t>(n));
            state.dirty = true;
        }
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
    const bool nextBar = roundNext && curStp == (NUM_STEPS - 1);
    if (state.editBank.playsSong()) {
        uint8_t row = tel.songRow, repeat = tel.songRepeat;
        if (nextBar) {
            const int8_t queued = audio.queuedRow();
            if (queued >= 0) row = static_cast<uint8_t>(queued);
            else nextSongBar(state.editBank, row, repeat);
        }
        if (row < state.editBank.rowCount) {
            recPatIdx = state.editBank.rows[row].pattern;
            // Written so that this row plays back the pitch that was just played
            if (track < NUM_MELODIC_TRACKS) midiNote = transposeNote(midiNote, -state.editBank.rows[row].transpose);
        }
    } else if (nextBar) {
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
        // Fingers never land together: notes this close to the first one belong to its chord
        constexpr uint32_t CHORD_WINDOW_MS = 50;
        const uint32_t now = platform::nowMs();
        DawState::RecordedChord& chord = state.recChord;
        const bool sameChord = chord.track == track && now - chord.ms < CHORD_WINDOW_MS;
        if (sameChord && !state.tracks[track].isMono()) {
            state.editBank.slots[chord.pattern].melodic[track][chord.step].addNote(midiNote);
            state.patternDirty = true;
            return;
        }
        chord = {track, recPatIdx, stp, now};

        MelodicStep& step = recPat.melodic[track][stp];
        step = MelodicStep{};
        step.setNote(midiNote);
        if (accent) step.flags = STEP_ACCENT;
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

namespace {

void writeMotion(DawState& state, uint8_t pattern, uint8_t step, uint8_t track, uint8_t param) {
    for (MotionLane& lane : state.editBank.slots[pattern].motion) {
        if (lane.moves(track, param)) {
            lane.val[step] = static_cast<uint8_t>(state.param(track, param) * MOTION_SCALE + 0.5f);
            state.patternDirty = true;
            return;
        }
    }
}

void recordMotion(DawState& state, const AudioEngine& audio, uint8_t track, uint8_t param) {
    const auto& tel = audio.telemetry();
    if (!state.liveRec || !tel.playing || !(paramDef(param).flags & PF_MOD)) return;
    const uint8_t pattern = (tel.playingPattern < NUM_PATTERNS) ? tel.playingPattern : 0;
    const uint8_t step = telemetryStep(tel);

    // Reuse this knob's lane, or claim a free one
    MotionLane* lane = nullptr;
    for (MotionLane& l : state.editBank.slots[pattern].motion) {
        if (l.moves(track, param)) { lane = &l; break; }
        if (!l.used() && !lane) lane = &l;
    }
    if (!lane) {
        showToast(state, "MOTION FULL (4/PATTERN)", 1200);
        return;
    }
    lane->track = track;
    lane->param = param;

    if (pattern != state.motionPattern) {
        for (auto& latch : state.motionLatch) latch = {};
        state.motionPattern = pattern;
    }
    DawState::MotionLatch* slot = nullptr;
    bool anyActive = false;
    for (auto& latch : state.motionLatch) {
        anyActive |= (latch.param != P_NONE);
        if (latch.param == param && latch.track == track) { slot = &latch; break; }
        if (latch.param == P_NONE && !slot) slot = &latch;
    }
    if (!anyActive) state.motionStep = step;
    if (slot) {
        slot->track = track;
        slot->param = param;
        slot->stepsLeft = NUM_STEPS - 1; // Hold the knob's position for the rest of the loop
    }
    writeMotion(state, pattern, step, track, param);
}

} // namespace

void ensureFx(DawState& state, AudioEngine& audio) {
    auto feeds = [&](ParamId send) {
        auto lfoFeeds = [&](const TrackConfig& tr) { return LFO_DEST_PARAM[static_cast<int>(tr.p[P_LFO_DEST])] == send; };
        for (const TrackConfig& tr : state.tracks) {
            if (tr.p[send] > 0.0f || (tr.p[P_LFO_DEPTH] > 0.0f && lfoFeeds(tr))) return true;
        }
        for (const Pattern& pat : state.editBank.slots) {
            for (const MotionLane& lane : pat.motion) {
                if (lane.param == send || (lane.param == P_LFO_DEPTH && lfoFeeds(state.tracks[lane.track]))) return true;
            }
        }
        return false;
    };
    audio.prepareFx(feeds(P_DELAY_SEND), feeds(P_REVERB_SEND));
}

void setParam(DawState& state, AudioEngine& audio, uint8_t track, ParamId id, float value, bool fromMidi) {
    value = clampParam(id, value);
    if (isGlobalParam(id)) {
        state.globals[id - P_GLOBAL_FIRST] = value;
        audio.setParam(0, id, value);
        state.dirty = true;
        recordMotion(state, audio, 0, id);
        return;
    }
    if (!isTrackParam(id) || track >= NUM_TRACKS) return;
    const uint8_t flags = paramDef(id).flags;
    if ((flags & PF_MELODIC) && track >= NUM_MELODIC_TRACKS) return;

    TrackConfig& tr = state.tracks[track];
    tr.p[id] = value;
    if (flags & PF_FILTER) tr.filterOverride = true;
    if (flags & PF_ADSR) tr.adsrOverride = true;
    state.dirty = true;
    recordMotion(state, audio, track, id);
    if (flags & (PF_FX | PF_LFO)) ensureFx(state, audio);
    audio.setParam(track, id, value, fromMidi);
}

void nudgeParam(DawState& state, AudioEngine& audio, uint8_t track, ParamId id, int dir, bool fine) {
    const ParamDef& def = paramDef(id);
    float v = state.param(track, id) + static_cast<float>(dir) * def.step * ((fine && !def.options) ? 0.3f : 1.0f);
    // Only offer LFO destinations this track has; they wrap around
    if (id == P_LFO_DEST) {
        const float last = static_cast<float>((isNativeEngine(state.tracks[track].engine) ? LFO_DEST_COUNT : LFO_DEST_FIRST_OSC) - 1);
        const float first = (track == DRUM_TRACK) ? static_cast<float>(LFO_DEST_FIRST_DRUM) : 0.0f;
        if (v > last) v = first;
        if (v < first) v = (dir > 0) ? first : last;
    }
    setParam(state, audio, track, id, v);

    char val[12], msg[32];
    const uint8_t engine = state.tracks[track].engine;
    formatEngineParam(engine, id, state.param(track, id), val, sizeof(val));
    if (isGlobalParam(id)) snprintf(msg, sizeof(msg), "FX %s %s", def.name, val);
    else snprintf(msg, sizeof(msg), "T%u %s %s", track + 1U, engineParamName(engine, id), val);
    if (state.toastUntilMs <= platform::nowMs() || strncmp(state.toastText, "NOT ENOUGH", 10) != 0) {
        showToast(state, msg, 700);
    }
}

void resetParams(DawState& state, AudioEngine& audio, uint8_t track, uint8_t groups) {
    if (track >= NUM_TRACKS) return;
    TrackConfig& tr = state.tracks[track];
    tr.resetParams(groups);
    if (track < NUM_MELODIC_TRACKS && (groups & (PF_FILTER | PF_ADSR))) audio.resetParams(track, groups);
    for (uint8_t id = 0; id < TRACK_PARAM_COUNT; ++id) {
        const uint8_t flags = paramDef(id).flags;
        if ((flags & groups) && !(flags & (PF_FILTER | PF_ADSR))) {
            audio.setParam(track, static_cast<ParamId>(id), tr.p[id]);
        }
    }
    state.dirty = true;
}

void tickMotionRec(DawState& state, const AudioEngine& audio) {
    bool anyActive = false;
    for (const auto& latch : state.motionLatch) anyActive |= (latch.param != P_NONE);
    if (!anyActive) return;

    const auto& tel = audio.telemetry();
    if (!state.liveRec || !tel.playing || tel.playingPattern != state.motionPattern) {
        for (auto& latch : state.motionLatch) latch = {};
        return;
    }
    const uint8_t now = telemetryStep(tel);
    while (state.motionStep != now) {
        state.motionStep = static_cast<uint8_t>((state.motionStep + 1U) % NUM_STEPS);
        for (auto& latch : state.motionLatch) {
            if (latch.param == P_NONE) continue;
            writeMotion(state, state.motionPattern, state.motionStep, latch.track, latch.param);
            if (--latch.stepsLeft == 0) latch = {};
        }
    }
}

bool hasMotion(const DawState& state, uint8_t track) {
    for (const MotionLane& lane : state.activePattern().motion) {
        if (isTrackParam(lane.param) && lane.track == track) return true;
    }
    return false;
}

bool canAutomate(const DawState& state, uint8_t track, uint8_t param) {
    if (isGlobalParam(param)) return (paramDef(param).flags & PF_MOD) != 0;
    if (!isTrackParam(param) || track >= NUM_TRACKS) return false;
    const uint8_t flags = paramDef(param).flags;
    return (flags & PF_MOD) && !((flags & PF_MELODIC) && track >= NUM_MELODIC_TRACKS) &&
           !((flags & PF_OSC) && !isNativeEngine(state.tracks[track].engine));
}

void addMotion(DawState& state, AudioEngine& audio, uint8_t pattern, uint8_t lane, uint8_t track, uint8_t param) {
    MotionLane& l = state.editBank.slots[pattern].motion[lane];
    l.track = isGlobalParam(param) ? 0 : track;
    l.param = param;
    memset(l.val, static_cast<int>(state.param(track, param) * MOTION_SCALE + 0.5f), sizeof(l.val));
    if (paramDef(param).flags & (PF_FX | PF_LFO)) ensureFx(state, audio);
    state.patternDirty = true;
    state.dirty = true;
}

void setMotionStep(DawState& state, uint8_t pattern, uint8_t lane, uint8_t step, uint8_t val) {
    state.editBank.slots[pattern].motion[lane].val[step] = val;
    state.patternDirty = true;
    state.dirty = true;
}

void removeMotion(DawState& state, uint8_t pattern, uint8_t lane) {
    for (auto& latch : state.motionLatch) latch = {};
    state.editBank.slots[pattern].motion[lane] = MotionLane{};
    state.patternDirty = true;
    state.dirty = true;
}

void clearMotion(DawState& state, uint8_t track) {
    for (auto& latch : state.motionLatch) latch = {};
    const bool had = hasMotion(state, track);
    for (MotionLane& lane : state.activePattern().motion) {
        if (isTrackParam(lane.param) && lane.track == track) lane = MotionLane{};
    }
    if (had) state.patternDirty = true;
    showToast(state, had ? "MOTION CLEARED" : "NO MOTION HERE", 900);
}

void pushFullState(DawState& state, AudioEngine& audio) {
    // One burst must fit the audio command queue (128) with room for what is already waiting
    constexpr int DRUM_PARAMS = 10; // Generous: most knobs are not for the drums, and are skipped below
    static_assert(NUM_MELODIC_TRACKS * (TRACK_PARAM_COUNT + 2) + DRUM_PARAMS + 2 + GLOBAL_PARAM_COUNT + 8 <= 112,
                  "enlarge _cmdQueue");

    releaseAllNotes(state, audio);
    state.liveRec = false;
    for (auto& latch : state.motionLatch) latch = {};
    audio.stopTransport();
    audio.allNotesOff();

    audio.setBpm(state.bpm);
    audio.setSwing(state.swingPct);
    audio.setLoopSingle(state.loopSinglePattern);
    audio.setQueuedPattern(state.editBank.playsSong() ? -1 : static_cast<int8_t>(state.currentPlayPattern));
    audio.setQueuedRow(-1);
    state.patternDirty = true;
    commitPatternIfDirty(state, audio);

    audio.unloadSong();
    ensureFx(state, audio); // Before the sounds: the delay needs one big piece of RAM
    for (int i = 0; i < GLOBAL_PARAM_COUNT; ++i) {
        audio.setParam(0, static_cast<ParamId>(P_GLOBAL_FIRST + i), state.globals[i]);
    }
    for (uint8_t t = 0; t < NUM_TRACKS; ++t) {
        const TrackConfig& tr = state.tracks[t];
        if (t < NUM_MELODIC_TRACKS) {
            audio.setParam(t, P_VOICES, tr.p[P_VOICES]); // First: the patch is loaded once per voice
            audio.setTrackPatch(t, tr.engine, tr.patchIdx);
        }
        for (uint8_t id = 0; id < TRACK_PARAM_COUNT; ++id) {
            if (id == P_VOICES) continue;
            const uint8_t flags = paramDef(id).flags;
            if ((flags & PF_MELODIC) && t >= NUM_MELODIC_TRACKS) continue;
            if ((flags & PF_FILTER) && !tr.filterOverride) continue; // Keep the factory patch sound
            if ((flags & PF_ADSR) && !tr.adsrOverride) continue;
            if ((flags & PF_OSC) && !isNativeEngine(tr.engine)) continue;
            audio.setParam(t, static_cast<ParamId>(id), tr.p[id], true);
        }
        audio.setTrackMute(t, tr.muted);
    }
    state.dirty = true;
}

void cycleTrackPatch(DawState& state, AudioEngine& audio, uint8_t track, int delta) {
    if (track >= NUM_MELODIC_TRACKS) return;
    TrackConfig& tr = state.tracks[track];
    const uint8_t maxP = enginePatchCount(tr.engine);
    int next = (static_cast<int>(tr.patchIdx) + delta + maxP) % maxP;
    tr.patchIdx = static_cast<uint8_t>(next);
    tr.loadPatchDefaults();
    releaseAllNotes(state, audio);
    audio.setTrackPatch(track, tr.engine, tr.patchIdx);

    char lbl[32];
    formatPatchLabel(tr.engine, tr.patchIdx, lbl, sizeof(lbl));
    showToast(state, lbl);
}

void cycleTrackEngine(DawState& state, AudioEngine& audio, uint8_t track, int delta) {
    if (track >= NUM_MELODIC_TRACKS) return;
    TrackConfig& tr = state.tracks[track];
    const EngineType next = static_cast<EngineType>((tr.engine + ENGINE_DRUMS + delta) % ENGINE_DRUMS);
    tr.engine = next;
    tr.patchIdx = 0;
    tr.loadPatchDefaults();
    releaseAllNotes(state, audio);
    audio.setTrackPatch(track, tr.engine, tr.patchIdx);
    // Land on the page that shapes the new engine
    if (isNativeEngine(next)) state.synthPage = SYNTH_PAGE_OSC;
    else if (state.synthPage == SYNTH_PAGE_OSC) state.synthPage = SYNTH_PAGE_FILTER;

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
    state.followPlaying = false;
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
    if (state.editBank.playsSong()) {
        showToast(state, "SONG PLAYS: L TO SWITCH", 1100);
        return;
    }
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

const char* playModeName(const DawState& state) {
    if (state.editBank.playsSong()) return "SONG";
    return state.loopSinglePattern ? "LOOP 1" : "CYCLE";
}

void cyclePlayMode(DawState& state, AudioEngine& audio) {
    PatternBank& bank = state.editBank;
    if (bank.playsSong()) {
        bank.songMode = false;
        state.loopSinglePattern = false;
    } else if (!state.loopSinglePattern) {
        state.loopSinglePattern = true;
    } else {
        state.loopSinglePattern = false;
        bank.songMode = bank.rowCount > 0;
    }
    state.patternDirty = true;
    audio.setLoopSingle(state.loopSinglePattern);
    char msg[24];
    snprintf(msg, sizeof(msg), "PLAYS: %s", playModeName(state));
    showToast(state, msg, 800);
}

bool insertSongRow(DawState& state, AudioEngine& audio, uint8_t idx, SongRow row) {
    PatternBank& bank = state.editBank;
    if (bank.rowCount >= MAX_SONG_ROWS) {
        showToast(state, "SONG FULL (32 ROWS)", 1000);
        return false;
    }
    if (idx > bank.rowCount) idx = bank.rowCount;
    for (int i = bank.rowCount; i > idx; --i) bank.rows[i] = bank.rows[i - 1];
    bank.rows[idx] = row;
    if (bank.rowCount++ == 0) {
        bank.songMode = true;
        state.loopSinglePattern = false;
        audio.setLoopSingle(false);
    } else if (audio.telemetry().playing && idx <= audio.telemetry().songRow && idx + 1 < bank.rowCount) {
        audio.shiftSongRow(+1);
    }
    state.patternDirty = true;
    state.dirty = true;
    return true;
}

void deleteSongRow(DawState& state, AudioEngine& audio, uint8_t idx) {
    PatternBank& bank = state.editBank;
    if (idx >= bank.rowCount) return;
    for (int i = idx; i + 1 < bank.rowCount; ++i) bank.rows[i] = bank.rows[i + 1];
    bank.rows[--bank.rowCount] = SongRow{};
    if (bank.rowCount == 0) bank.songMode = false;
    if (audio.telemetry().playing && idx < audio.telemetry().songRow) audio.shiftSongRow(-1);
    state.patternDirty = true;
    state.dirty = true;
}

bool moveSongRow(DawState& state, uint8_t idx, int delta) {
    PatternBank& bank = state.editBank;
    const int to = idx + delta;
    if (idx >= bank.rowCount || to < 0 || to >= bank.rowCount) return false;
    const SongRow row = bank.rows[idx];
    bank.rows[idx] = bank.rows[to];
    bank.rows[to] = row;
    state.patternDirty = true;
    state.dirty = true;
    return true;
}

void queueSongRow(DawState& state, AudioEngine& audio, uint8_t idx) {
    PatternBank& bank = state.editBank;
    if (idx >= bank.rowCount) return;
    if (!bank.songMode) {
        bank.songMode = true;
        state.loopSinglePattern = false;
        audio.setLoopSingle(false);
        state.patternDirty = true;
        commitPatternIfDirty(state, audio); // The engine drops queued rows outside song mode
    }
    const bool cancel = audio.queuedRow() == static_cast<int8_t>(idx);
    audio.setQueuedRow(cancel ? -1 : static_cast<int8_t>(idx));
    char msg[24];
    snprintf(msg, sizeof(msg), cancel ? "QUEUE CANCELLED" : "FROM ROW %u", idx + 1U);
    showToast(state, msg, 800);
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
    const bool keepEnabled = state.editBank.slots[idx].enabled;
    state.editBank.slots[idx] = Pattern{};
    state.editBank.slots[idx].enabled = keepEnabled;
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
    if (state.followPlaying && audio.telemetry().playing && state.currentEditPattern != live) {
        state.currentEditPattern = live;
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
