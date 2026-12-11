#include "input_manager.h"
#include "adv_keyboard_reader.h"
#include "patch_names.h"

#include <M5Cardputer.h>
#include <ctype.h>
#include <memory>
#include <stdio.h>
#include <string.h>

namespace pond {

void InputManager::begin() {
    memset(_prevCharDown, 0, sizeof(_prevCharDown));

    // Inject full-FIFO draining TCA8418 reader on Cardputer ADV (fixes dropped keys & chords)
    if (M5.getBoard() == m5::board_t::board_M5CardputerADV) {
        M5Cardputer.Keyboard.begin(std::make_unique<AdvTcaKeyboardReader>());
    } else {
        M5Cardputer.Keyboard.begin();
    }
}

void InputManager::showToast(DawState& state, const char* msg, uint32_t durationMs) {
    snprintf(state.toastText, sizeof(state.toastText), "%s", msg);
    state.toastUntilMs = millis() + durationMs;
    state.dirty = true;
}

void InputManager::releaseAllNotes(DawState& state, AudioEngine& audio) {
    for (int n = 0; n < 128; ++n) {
        if (state.pressedNotes[n]) {
            state.pressedNotes[n] = 0;
            audio.noteOff(state.activeTrack, static_cast<uint8_t>(n));
            state.dirty = true;
        }
    }
}

int InputManager::mapMelodicKeyToMidi(char c, int8_t octave) const {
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

int InputManager::mapDrumKeyToLane(char c) const {
    switch (c) {
        case 'z': return 0; // BD
        case 'x': return 1; // SD
        case 'c': return 2; // CP
        case 'v': return 3; // CH
        case 'b': return 4; // OH
        case 'n': return 5; // LT
        case 'm': return 6; // CB
        case 'a': return 7; // MA
        default:  return -1;
    }
}

void InputManager::cycleTrackPatch(DawState& state, AudioEngine& audio, uint8_t track, int delta) {
    if (track >= NUM_MELODIC_TRACKS) return;
    TrackConfig& tr = state.tracks[track];
    uint8_t maxP = (tr.engine == ENGINE_PIANO) ? 4 : 128;
    int next = (static_cast<int>(tr.patchIdx) + delta + maxP) % maxP;
    tr.patchIdx = static_cast<uint8_t>(next);
    releaseAllNotes(state, audio);
    audio.setTrackPatch(track, tr.engine, tr.patchIdx);

    char lbl[32];
    formatPatchLabel(tr.engine, tr.patchIdx, lbl, sizeof(lbl));
    showToast(state, lbl);
}

void InputManager::cycleTrackEngine(DawState& state, AudioEngine& audio, uint8_t track) {
    if (track >= NUM_MELODIC_TRACKS) return;
    TrackConfig& tr = state.tracks[track];
    EngineType next = static_cast<EngineType>((tr.engine + 1) % 3); // JUNO -> DX7 -> PIANO
    tr.engine = next;
    tr.patchIdx = 0;
    releaseAllNotes(state, audio);
    audio.setTrackPatch(track, tr.engine, tr.patchIdx);

    char msg[32];
    snprintf(msg, sizeof(msg), "T%u ENG: %s", track + 1, ENGINE_SHORT_NAMES[next]);
    showToast(state, msg);
}

void InputManager::update(DawState& state, AudioEngine& audio) {
    M5Cardputer.update();
    M5Cardputer.Keyboard.updateKeyList();
    M5Cardputer.Keyboard.updateKeysState();

    // Hardware G0 button toggles groove transport
    if (M5Cardputer.BtnA.wasPressed()) {
        state.playing = !state.playing;
        audio.toggleTransport();
        showToast(state, state.playing ? "PLAY" : "STOPPED", 800);
    }

    const auto& ks = M5Cardputer.Keyboard.keysState();

    auto rising = [](bool cur, bool& prev) -> bool {
        bool edge = cur && !prev;
        prev = cur;
        return edge;
    };

    const bool tabEdge   = rising(ks.tab, _prevTab);
    const bool spaceEdge = rising(ks.space, _prevSpace);
    const bool enterEdge = rising(ks.enter, _prevEnter);
    const bool bsEdge    = rising(ks.backspace, _prevBs);
    const bool delEdge   = rising(ks.del, _prevDel);
    const bool escEdge   = rising(ks.esc, _prevEsc);
    const bool leftEdge  = rising(ks.left, _prevLeft);
    const bool rightEdge = rising(ks.right, _prevRight);
    const bool upEdge    = rising(ks.up, _prevUp);
    const bool downEdge  = rising(ks.down, _prevDown);
    const bool f1Edge    = rising(ks.f1, _prevF1);
    const bool f2Edge    = rising(ks.f2, _prevF2);
    const bool f3Edge    = rising(ks.f3, _prevF3);
    const bool f4Edge    = rising(ks.f4, _prevF4);
    const bool f11Edge   = rising(ks.f11, _prevF11);
    const bool f12Edge   = rising(ks.f12, _prevF12);

    bool curCharDown[128] = {false};
    for (char raw : ks.word) {
        unsigned char c = static_cast<unsigned char>(tolower(static_cast<unsigned char>(raw)));
        if (c < 128) curCharDown[c] = true;
    }

    auto charJustPressed = [&](char ch) -> bool {
        unsigned char idx = static_cast<unsigned char>(ch);
        return curCharDown[idx] && !_prevCharDown[idx];
    };

    // Context Help Overlay toggle with ` (backtick)
    if (!ks.fn && charJustPressed('`')) {
        state.showHelp = !state.showHelp;
        state.dirty = true;
        memcpy(_prevCharDown, curCharDown, sizeof(_prevCharDown));
        return;
    }

    if (state.showHelp) {
        if (escEdge || tabEdge || enterEdge || spaceEdge) {
            state.showHelp = false;
            state.dirty = true;
        }
        memcpy(_prevCharDown, curCharDown, sizeof(_prevCharDown));
        return;
    }

    // --- GLOBAL CONTROLS ---
    if (tabEdge) {
        releaseAllNotes(state, audio);
        state.view = static_cast<ViewMode>((state.view + 1) % VIEW_COUNT);
        char msg[24];
        snprintf(msg, sizeof(msg), "VIEW: %s", VIEW_NAMES[state.view]);
        showToast(state, msg, 750);
    }

    if (spaceEdge) {
        state.playing = !state.playing;
        audio.toggleTransport();
        showToast(state, state.playing ? "PLAY" : "STOPPED", 750);
    }

    if (escEdge) {
        releaseAllNotes(state, audio);
        state.playing = false;
        state.liveRec = false;
        audio.stopTransport();
        audio.allNotesOff();
        showToast(state, "PANIC: ALL OFF");
    }

    // Fn + 1..4: Global Track Select (T1 LEAD / T2 BASS / T3 KEYS / T4 808)
    auto selectTrack = [&](uint8_t tr) {
        releaseAllNotes(state, audio);
        state.activeTrack = tr;
        if (tr < NUM_MELODIC_TRACKS) state.seqTrack = tr;
        state.mixTrack = tr;
        char msg[24];
        snprintf(msg, sizeof(msg), "ACTIVE: %s", TRACK_FULL_NAMES[tr]);
        showToast(state, msg, 850);
    };
    if (f1Edge) selectTrack(0);
    if (f2Edge) selectTrack(1);
    if (f3Edge) selectTrack(2);
    if (f4Edge) selectTrack(3);

    // Fn + - (F11) / Fn + = (F12): Global BPM -5 / +5
    if (f11Edge) {
        if (state.bpm > 45) state.bpm -= 5;
        audio.setBpm(state.bpm);
        char msg[20];
        snprintf(msg, sizeof(msg), "BPM %u", state.bpm);
        showToast(state, msg);
    }
    if (f12Edge) {
        if (state.bpm < 235) state.bpm += 5;
        audio.setBpm(state.bpm);
        char msg[20];
        snprintf(msg, sizeof(msg), "BPM %u", state.bpm);
        showToast(state, msg);
    }

    // Plain - / =: Global Master Volume
    if (!ks.fn && !ks.ctrl && !ks.alt) {
        if (charJustPressed('-')) {
            state.masterVol -= 0.05f;
            if (state.masterVol < 0.0f) state.masterVol = 0.0f;
            audio.setMasterVolume(state.masterVol);
            char msg[20];
            snprintf(msg, sizeof(msg), "VOL %d%%", (int)(state.masterVol * 100.0f + 0.5f));
            showToast(state, msg);
        }
        if (charJustPressed('=')) {
            state.masterVol += 0.05f;
            if (state.masterVol > 1.0f) state.masterVol = 1.0f;
            audio.setMasterVolume(state.masterVol);
            char msg[20];
            snprintf(msg, sizeof(msg), "VOL %d%%", (int)(state.masterVol * 100.0f + 0.5f));
            showToast(state, msg);
        }
    }

    // --- PER-VIEW INTERACTION ---
    const bool noMod = (!ks.fn && !ks.ctrl && !ks.alt);

    if (state.view == VIEW_PLAY) {
        // Enter toggles Live Record into active track
        if (enterEdge) {
            state.liveRec = !state.liveRec;
            showToast(state, state.liveRec ? "LIVE REC ARMED" : "REC OFF", 900);
        }

        // Fn+Left / Fn+Right also adjust BPM in PLAY
        if (leftEdge) {
            if (state.bpm > 45) state.bpm -= 5;
            audio.setBpm(state.bpm);
            char msg[20]; snprintf(msg, sizeof(msg), "BPM %u", state.bpm);
            showToast(state, msg);
        }
        if (rightEdge) {
            if (state.bpm < 235) state.bpm += 5;
            audio.setBpm(state.bpm);
            char msg[20]; snprintf(msg, sizeof(msg), "BPM %u", state.bpm);
            showToast(state, msg);
        }

        if (noMod) {
            if (charJustPressed('[')) {
                if (state.octave > 1) {
                    releaseAllNotes(state, audio);
                    state.octave--;
                    char msg[20]; snprintf(msg, sizeof(msg), "OCTAVE C%d", state.octave);
                    showToast(state, msg);
                }
            }
            if (charJustPressed(']')) {
                if (state.octave < 6) {
                    releaseAllNotes(state, audio);
                    state.octave++;
                    char msg[20]; snprintf(msg, sizeof(msg), "OCTAVE C%d", state.octave);
                    showToast(state, msg);
                }
            }
            if (charJustPressed(',')) cycleTrackPatch(state, audio, state.activeTrack, -1);
            if (charJustPressed('.')) cycleTrackPatch(state, audio, state.activeTrack, +1);
            if (charJustPressed('\'')) cycleTrackEngine(state, audio, state.activeTrack);
        }

        // Polyphonic playing (+ optional quantized Live REC)
        bool curNotes[128] = {false};
        if (noMod) {
            for (int c = 0; c < 128; ++c) {
                if (!curCharDown[c]) continue;
                int midi = -1;
                int drumLane = -1;
                if (state.activeTrack == 3) {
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

                        // Quantized Live Recording into active track at current step
                        if (state.liveRec && state.playing) {
                            uint8_t stp = audio.telemetry().currentStep;
                            if (state.activeTrack < NUM_MELODIC_TRACKS) {
                                MelodicStep ms = {
                                    static_cast<uint8_t>(midi),
                                    2,
                                    ks.shift ? STEP_ACCENT : STEP_NONE
                                };
                                state.pattern.melodic[state.activeTrack][stp] = ms;
                                audio.setMelodicStep(state.activeTrack, stp, ms);
                            } else if (drumLane >= 0) {
                                uint8_t bit = static_cast<uint8_t>(1U << drumLane);
                                state.pattern.drumMask[stp] |= bit;
                                if (ks.shift) state.pattern.drumAccent[stp] |= bit;
                                audio.setDrumStep(stp, state.pattern.drumMask[stp], state.pattern.drumAccent[stp]);
                            }
                        }
                    }
                }
            }
        }
        for (int n = 0; n < 128; ++n) {
            if (state.pressedNotes[n] && !curNotes[n]) {
                state.pressedNotes[n] = 0;
                audio.noteOff(state.activeTrack, static_cast<uint8_t>(n));
                state.dirty = true;
            }
        }
    } else if (state.view == VIEW_SEQ) {
        // Cursor move (plain , / ; . OR Fn+Arrows)
        if (leftEdge || (noMod && charJustPressed(','))) {
            state.seqStep = (state.seqStep + NUM_STEPS - 1) % NUM_STEPS;
            state.dirty = true;
        }
        if (rightEdge || (noMod && charJustPressed('/'))) {
            state.seqStep = (state.seqStep + 1) % NUM_STEPS;
            state.dirty = true;
        }
        if (upEdge || (noMod && charJustPressed(';'))) {
            state.seqTrack = (state.seqTrack + NUM_MELODIC_TRACKS - 1) % NUM_MELODIC_TRACKS;
            state.activeTrack = state.seqTrack;
            state.dirty = true;
        }
        if (downEdge || (noMod && charJustPressed('.'))) {
            state.seqTrack = (state.seqTrack + 1) % NUM_MELODIC_TRACKS;
            state.activeTrack = state.seqTrack;
            state.dirty = true;
        }

        MelodicStep& cur = state.pattern.melodic[state.seqTrack][state.seqStep];

        if (enterEdge) {
            if (cur.note > 0) {
                cur.note = 0;
                cur.flags = STEP_NONE;
            } else {
                cur.note = state.lastEntryNote;
                audio.noteOn(state.seqTrack, cur.note, 0.75f);
            }
            audio.setMelodicStep(state.seqTrack, state.seqStep, cur);
            state.dirty = true;
        }

        if (bsEdge) {
            cur.note = 0;
            cur.flags = STEP_NONE;
            audio.setMelodicStep(state.seqTrack, state.seqStep, cur);
            state.dirty = true;
        }

        if (delEdge) {
            for (int i = 0; i < NUM_STEPS; ++i) {
                state.pattern.melodic[state.seqTrack][i] = {0, 2, STEP_NONE};
            }
            audio.clearTrack(state.seqTrack);
            char msg[24]; snprintf(msg, sizeof(msg), "CLEARED T%u", state.seqTrack + 1);
            showToast(state, msg);
        }

        if (noMod) {
            // Transpose step note (-/+ semitone, Shift for octave)
            if (charJustPressed('[') && cur.note > 1) {
                int stepAmt = ks.shift ? 12 : 1;
                int nn = static_cast<int>(cur.note) - stepAmt;
                cur.note = static_cast<uint8_t>(nn < 12 ? 12 : nn);
                state.lastEntryNote = cur.note;
                audio.setMelodicStep(state.seqTrack, state.seqStep, cur);
                audio.noteOn(state.seqTrack, cur.note, 0.70f);
                state.dirty = true;
            }
            if (charJustPressed(']') && cur.note > 0) {
                int stepAmt = ks.shift ? 12 : 1;
                int nn = static_cast<int>(cur.note) + stepAmt;
                cur.note = static_cast<uint8_t>(nn > 108 ? 108 : nn);
                state.lastEntryNote = cur.note;
                audio.setMelodicStep(state.seqTrack, state.seqStep, cur);
                audio.noteOn(state.seqTrack, cur.note, 0.70f);
                state.dirty = true;
            }

            // Step modifiers: a=Accent, l=Slide, k=Gate
            if (charJustPressed('a') && cur.note > 0) {
                cur.flags ^= STEP_ACCENT;
                audio.setMelodicStep(state.seqTrack, state.seqStep, cur);
                showToast(state, (cur.flags & STEP_ACCENT) ? "ACCENT ON" : "ACCENT OFF", 600);
            }
            if (charJustPressed('l') && cur.note > 0) {
                cur.flags ^= STEP_SLIDE;
                audio.setMelodicStep(state.seqTrack, state.seqStep, cur);
                showToast(state, (cur.flags & STEP_SLIDE) ? "SLIDE ON" : "SLIDE OFF", 600);
            }
            if (charJustPressed('k') && cur.note > 0) {
                cur.gate = (cur.gate % 4) + 1;
                audio.setMelodicStep(state.seqTrack, state.seqStep, cur);
                char msg[20]; snprintf(msg, sizeof(msg), "GATE %u%%", cur.gate * 25U);
                showToast(state, msg, 600);
            }

            // Step-entry via piano keyboard -> writes note, auditions, and advances cursor!
            for (int c = 0; c < 128; ++c) {
                if (!charJustPressed(static_cast<char>(c))) continue;
                int midi = mapMelodicKeyToMidi(static_cast<char>(c), state.octave);
                if (midi > 0) {
                    cur.note = static_cast<uint8_t>(midi);
                    state.lastEntryNote = cur.note;
                    state.lastNote = static_cast<int8_t>(midi);
                    audio.setMelodicStep(state.seqTrack, state.seqStep, cur);
                    audio.noteOn(state.seqTrack, cur.note, 0.75f);
                    state.seqStep = (state.seqStep + 1) % NUM_STEPS;
                    state.dirty = true;
                    break;
                }
            }
        }
    } else if (state.view == VIEW_DRUM) {
        if (leftEdge || (noMod && charJustPressed(','))) {
            state.drumStep = (state.drumStep + NUM_STEPS - 1) % NUM_STEPS;
            state.dirty = true;
        }
        if (rightEdge || (noMod && charJustPressed('/'))) {
            state.drumStep = (state.drumStep + 1) % NUM_STEPS;
            state.dirty = true;
        }
        if (upEdge || (noMod && charJustPressed(';'))) {
            state.drumLane = (state.drumLane + NUM_DRUM_LANES - 1) % NUM_DRUM_LANES;
            state.dirty = true;
        }
        if (downEdge || (noMod && charJustPressed('.'))) {
            state.drumLane = (state.drumLane + 1) % NUM_DRUM_LANES;
            state.dirty = true;
        }

        uint8_t bit = static_cast<uint8_t>(1U << state.drumLane);

        if (enterEdge || (noMod && charJustPressed('z'))) {
            state.pattern.drumMask[state.drumStep] ^= bit;
            bool nowOn = (state.pattern.drumMask[state.drumStep] & bit) != 0;
            if (!nowOn) {
                state.pattern.drumAccent[state.drumStep] &= ~bit;
            } else {
                audio.noteOn(3, DRUM_LANE_NOTES[state.drumLane], 0.85f);
            }
            audio.setDrumStep(state.drumStep, state.pattern.drumMask[state.drumStep], state.pattern.drumAccent[state.drumStep]);
            state.dirty = true;
        }

        if (noMod && charJustPressed('a')) {
            state.pattern.drumMask[state.drumStep] |= bit;
            state.pattern.drumAccent[state.drumStep] ^= bit;
            audio.setDrumStep(state.drumStep, state.pattern.drumMask[state.drumStep], state.pattern.drumAccent[state.drumStep]);
            bool acc = (state.pattern.drumAccent[state.drumStep] & bit) != 0;
            showToast(state, acc ? "DRUM ACCENT ON" : "DRUM ACCENT OFF", 600);
        }

        if (bsEdge) {
            state.pattern.drumMask[state.drumStep] &= ~bit;
            state.pattern.drumAccent[state.drumStep] &= ~bit;
            audio.setDrumStep(state.drumStep, state.pattern.drumMask[state.drumStep], state.pattern.drumAccent[state.drumStep]);
            state.dirty = true;
        }

        if (delEdge) {
            for (int s = 0; s < NUM_STEPS; ++s) {
                state.pattern.drumMask[s] &= ~bit;
                state.pattern.drumAccent[s] &= ~bit;
            }
            audio.clearTrack(3, state.drumLane);
            char msg[24]; snprintf(msg, sizeof(msg), "CLEARED %s", DRUM_LANE_SHORT[state.drumLane]);
            showToast(state, msg);
        }

        // Number keys 1..8 select + audition drum lanes directly
        if (noMod) {
            for (int l = 0; l < NUM_DRUM_LANES; ++l) {
                if (charJustPressed(static_cast<char>('1' + l))) {
                    state.drumLane = static_cast<uint8_t>(l);
                    audio.noteOn(3, DRUM_LANE_NOTES[l], 0.85f);
                    state.dirty = true;
                }
            }
        }
    } else if (state.view == VIEW_SYNTH) {
        if (upEdge || (noMod && charJustPressed(';'))) {
            state.activeTrack = (state.activeTrack + NUM_MELODIC_TRACKS - 1) % NUM_MELODIC_TRACKS;
            state.dirty = true;
        }
        if (downEdge || (noMod && charJustPressed('.'))) {
            state.activeTrack = (state.activeTrack + 1) % NUM_MELODIC_TRACKS;
            state.dirty = true;
        }
        if (leftEdge || (noMod && charJustPressed(','))) {
            cycleTrackPatch(state, audio, state.activeTrack, -1);
        }
        if (rightEdge || (noMod && charJustPressed('/'))) {
            cycleTrackPatch(state, audio, state.activeTrack, +1);
        }
        if (noMod) {
            if (charJustPressed('\'')) cycleTrackEngine(state, audio, state.activeTrack);
            if (charJustPressed('[')) {
                if (state.swingPct > 50) state.swingPct = (state.swingPct >= 52) ? (state.swingPct - 2) : 50;
                audio.setSwing(state.swingPct);
                char msg[20]; snprintf(msg, sizeof(msg), "SWING %u%%", state.swingPct);
                showToast(state, msg);
            }
            if (charJustPressed(']')) {
                if (state.swingPct < 75) state.swingPct = (state.swingPct <= 73) ? (state.swingPct + 2) : 75;
                audio.setSwing(state.swingPct);
                char msg[20]; snprintf(msg, sizeof(msg), "SWING %u%%", state.swingPct);
                showToast(state, msg);
            }
            if (charJustPressed('o')) {
                cycleOutputMode(state, audio);
            }
        }
    } else if (state.view == VIEW_MIX) {
        if (leftEdge || (noMod && charJustPressed(','))) {
            state.mixTrack = (state.mixTrack + NUM_TRACKS - 1) % NUM_TRACKS;
            state.dirty = true;
        }
        if (rightEdge || (noMod && charJustPressed('/'))) {
            state.mixTrack = (state.mixTrack + 1) % NUM_TRACKS;
            state.dirty = true;
        }
        if (upEdge || (noMod && charJustPressed(';'))) {
            float& v = state.tracks[state.mixTrack].volume;
            v = (v + 0.05f > 1.0f) ? 1.0f : (v + 0.05f);
            audio.setTrackVolume(state.mixTrack, v);
            char msg[24]; snprintf(msg, sizeof(msg), "T%u VOL %d%%", state.mixTrack + 1, (int)(v * 100.0f + 0.5f));
            showToast(state, msg);
        }
        if (downEdge || (noMod && charJustPressed('.'))) {
            float& v = state.tracks[state.mixTrack].volume;
            v = (v - 0.05f < 0.0f) ? 0.0f : (v - 0.05f);
            audio.setTrackVolume(state.mixTrack, v);
            char msg[24]; snprintf(msg, sizeof(msg), "T%u VOL %d%%", state.mixTrack + 1, (int)(v * 100.0f + 0.5f));
            showToast(state, msg);
        }
        if (noMod) {
            for (int t = 0; t < NUM_TRACKS; ++t) {
                if (charJustPressed(static_cast<char>('1' + t))) {
                    state.tracks[t].muted = !state.tracks[t].muted;
                    audio.setTrackMute(t, state.tracks[t].muted);
                    char msg[24]; snprintf(msg, sizeof(msg), "T%d %s", t + 1, state.tracks[t].muted ? "MUTED" : "ON");
                    showToast(state, msg, 750);
                }
            }
            if (charJustPressed('s')) {
                // Solo toggle on selected mix track
                bool othersMuted = true;
                for (int t = 0; t < NUM_TRACKS; ++t) {
                    if (t != state.mixTrack && !state.tracks[t].muted) othersMuted = false;
                }
                for (int t = 0; t < NUM_TRACKS; ++t) {
                    bool m = othersMuted ? false : (t != state.mixTrack);
                    state.tracks[t].muted = m;
                    audio.setTrackMute(t, m);
                }
                showToast(state, othersMuted ? "SOLO OFF" : "SOLO ACTIVE", 800);
            }
            if (charJustPressed('o')) {
                cycleOutputMode(state, audio);
            }
            if (charJustPressed('[')) {
                if (state.swingPct > 50) state.swingPct = (state.swingPct >= 52) ? (state.swingPct - 2) : 50;
                audio.setSwing(state.swingPct);
                char msg[20]; snprintf(msg, sizeof(msg), "SWING %u%%", state.swingPct);
                showToast(state, msg);
            }
            if (charJustPressed(']')) {
                if (state.swingPct < 75) state.swingPct = (state.swingPct <= 73) ? (state.swingPct + 2) : 75;
                audio.setSwing(state.swingPct);
                char msg[20]; snprintf(msg, sizeof(msg), "SWING %u%%", state.swingPct);
                showToast(state, msg);
            }
        }
    }

    memcpy(_prevCharDown, curCharDown, sizeof(_prevCharDown));
}

void InputManager::cycleOutputMode(DawState& state, AudioEngine& audio){
    state.outputMode = static_cast<OutputMode>((state.outputMode + 1) % OUT_COUNT); // dirty but works
    audio.setOutputMode(state.outputMode);
    switch (state.outputMode){
        case OUT_MONO:
            showToast(state, "OUT: MONO");
            break;
        case OUT_STEREO:
            showToast(state, "OUT: STEREO");
            break;
        case OUT_PO_SYNC:
            showToast(state, "OUT: PO-SYNC MODE");
            break;
        default:
            break;
    }
}

} // namespace pond
