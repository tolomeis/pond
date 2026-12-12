/**
 * @file input_manager.cpp
 * @brief Core 1 keyboard polling, polyphonic piano/drum input, Live REC, and per-view editing.
 *
 * Design pattern used throughout this file:
 *   - Every edit updates TWO places:
 *       1. `state` (Core 1's `DawState`) + `state.dirty = true` so the LCD repaints immediately.
 *       2. `audio.*(...)` which pushes an `AudioCmd` to Core 0 so the real-time synth/sequencer
 *          receives the exact same change on the very next 2.9 ms audio block.
 *   - Notice `const bool noMod = (!ks.fn && !ks.ctrl && !ks.alt);`:
 *     On Cardputer, `Fn + key` produces special symbols (arrows, F1..F12, Backtick, Esc), so
 *     guarding plain character shortcuts with `noMod` prevents `Fn + ;` (Up arrow) from ALSO
 *     triggering plain `;` on the same tick.
 */

#include "input_manager.h"
#include "adv_keyboard_reader.h"
#include "patch_names.h"

#include <M5Cardputer.h>
#include <ctype.h>
#include <memory>
#include <stdio.h>
#include <string.h>

namespace pond {

/**
 * @brief Initializes the Cardputer keyboard driver.
 *
 * Note: `main.cpp` calls `M5Cardputer.begin(cfg, false)` (`enableKeyboard = false`) so the
 * stock `TCA8418KeyboardReader` is never attached; here we inject our custom
 * `AdvTcaKeyboardReader` (via `std::make_unique`) that drains the full hardware FIFO per poll.
 */
void InputManager::begin() {
    memset(_prevCharDown, 0, sizeof(_prevCharDown));

    // Inject full-FIFO draining TCA8418 reader on Cardputer ADV (fixes dropped keys & chords)
    if (M5.getBoard() == m5::board_t::board_M5CardputerADV) {
        M5Cardputer.Keyboard.begin(std::make_unique<AdvTcaKeyboardReader>());
    } else {
        M5Cardputer.Keyboard.begin();
    }
}

/**
 * @brief Shows a short status toast message in the bottom strip for `durationMs` milliseconds.
 */
void InputManager::showToast(DawState& state, const char* msg, uint32_t durationMs) {
    snprintf(state.toastText, sizeof(state.toastText), "%s", msg);
    state.toastUntilMs = millis() + durationMs;
    state.dirty = true;
}

/**
 * @brief Sends `noteOff` for all currently held live keys (e.g., when switching tracks/octaves/views).
 *
 * Prevents "stuck notes" if the user changes octave or switches views while still holding a key.
 */
void InputManager::releaseAllNotes(DawState& state, AudioEngine& audio) {
    for (int n = 0; n < 128; ++n) {
        if (state.pressedNotes[n]) {
            state.pressedNotes[n] = 0;
            audio.noteOff(state.activeTrack, static_cast<uint8_t>(n));
            state.dirty = true;
        }
    }
}

/**
 * @brief Maps a lower-case Cardputer QWERTY key to a 2.5-octave chromatic MIDI note number.
 *
 * Standard tracker / Ableton two-row piano layout:
 *   - Lower row (`Z X C V B N M` = white keys, `S D G H J` = black keys): C..B at `octave`
 *   - Upper row (`Q W E R T Y U I O P` = white keys, `2 3 5 6 7 9 0` = black keys): C..E above
 *
 * MIDI formula: `midi = (octave + 1) * 12 + semitoneOffset` (so `octave = 4, offset = 0` -> `60 = C4`).
 * @return MIDI note number in [1, 127], or -1 if `c` is not a piano key.
 */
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

/**
 * @brief Maps bottom-row finger-drumming keys (`z..m` + `a`) to the 8 drum kit lanes (0..7).
 * @return Lane index 0..7, or -1 if `c` is not a drum pad key.
 */
int InputManager::mapDrumKeyToLane(char c) const {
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

/**
 * @brief Steps a melodic track's preset forward (`delta = +1`) or backward (`delta = -1`).
 *
 * Notice `(patchIdx + delta + maxP) % maxP`: adding `maxP` before `%` ensures negative
 * `delta` wraps around cleanly to `maxP - 1` (in C++, `-1 % 128` is `-1`, not `127`!).
 */
void InputManager::cycleTrackPatch(DawState& state, AudioEngine& audio, uint8_t track, int delta) {
    if (track >= NUM_MELODIC_TRACKS) return;
    TrackConfig& tr = state.tracks[track];
    uint8_t maxP = (tr.engine == ENGINE_PIANO) ? 4 : 128;
    int next = (static_cast<int>(tr.patchIdx) + delta + maxP) % maxP;
    tr.patchIdx = static_cast<uint8_t>(next);
    resetTrackFilter(tr);
    releaseAllNotes(state, audio);
    audio.setTrackPatch(track, tr.engine, tr.patchIdx);

    char lbl[32];
    formatPatchLabel(tr.engine, tr.patchIdx, lbl, sizeof(lbl));
    showToast(state, lbl);
}

/**
 * @brief Cycles a melodic track through the 3 melodic synth engines: Juno -> DX7 -> Piano.
 *
 * Resets `patchIdx` to 0 so the new engine always starts on a valid preset.
 */
void InputManager::cycleTrackEngine(DawState& state, AudioEngine& audio, uint8_t track) {
    if (track >= NUM_MELODIC_TRACKS) return;
    TrackConfig& tr = state.tracks[track];
    EngineType next = static_cast<EngineType>((tr.engine + 1) % 3); // JUNO -> DX7 -> PIANO
    tr.engine = next;
    tr.patchIdx = 0;
    resetTrackFilter(tr);
    releaseAllNotes(state, audio);
    audio.setTrackPatch(track, tr.engine, tr.patchIdx);

    char msg[32];
    snprintf(msg, sizeof(msg), "T%u ENG: %s", track + 1, ENGINE_SHORT_NAMES[next]);
    showToast(state, msg);
}

/**
 * @brief Polls keyboard + G0 button once and dispatches global + active-view commands.
 *
 * Called every ~1 ms from Core 1's `loop()`.
 * Why we call `updateKeyList()` and `updateKeysState()` manually here:
 *   `M5Cardputer.update()` only updates `Keyboard` if `M5Cardputer.begin()` enabled it.
 *   Because we injected `AdvTcaKeyboardReader` ourselves, calling those two methods explicitly
 *   drains the TCA8418 I2C FIFO and rebuilds `keysState()` on every tick.
 */
void InputManager::update(DawState& state, AudioEngine& audio) {
    M5Cardputer.update();
    M5Cardputer.Keyboard.updateKeyList();
    M5Cardputer.Keyboard.updateKeysState();

    // Hardware G0 button (top-left of Cardputer) toggles Play / Stop from any view
    if (M5Cardputer.BtnA.wasPressed()) {
        state.playing = !state.playing;
        audio.toggleTransport();
        showToast(state, state.playing ? "PLAY" : "STOPPED", 800);
    }

    const auto& ks = M5Cardputer.Keyboard.keysState();

    // C++ lambda for rising-edge detection: returns true ONLY on the first poll a key goes
    // from released (false) to pressed (true), and updates `prev` in place.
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

    // Flatten currently held printable keys into a fast 128-byte ASCII lookup table (lowercased
    // so Shift + key still maps to the same physical key slot).
    bool curCharDown[128] = {false};
    for (char raw : ks.word) {
        unsigned char c = static_cast<unsigned char>(tolower(static_cast<unsigned char>(raw)));
        if (c < 128) curCharDown[c] = true;
    }

    // Rising-edge helper for ASCII character keys (`[&]` captures `curCharDown` and `this` by reference)
    auto charJustPressed = [&](char ch) -> bool {
        unsigned char idx = static_cast<unsigned char>(ch);
        return curCharDown[idx] && !_prevCharDown[idx];
    };

    // Context Help Overlay toggle with ` (backtick).
    // Remember to copy `curCharDown -> _prevCharDown` before any early `return` so the edge
    // detector stays synchronized on the next tick!
    if (!ks.fn && charJustPressed('`')) {
        state.showHelp = !state.showHelp;
        state.dirty = true;
        memcpy(_prevCharDown, curCharDown, sizeof(_prevCharDown));
        return;
    }

    // While help overlay is open, swallow normal DAW keys; any confirm/nav key closes it
    if (state.showHelp) {
        if (escEdge || tabEdge || enterEdge || spaceEdge) {
            state.showHelp = false;
            state.dirty = true;
        }
        memcpy(_prevCharDown, curCharDown, sizeof(_prevCharDown));
        return;
    }

    // =========================================================================
    // GLOBAL CONTROLS (active in all 5 views)
    // =========================================================================

    // Tab cycles through views: PLAY -> SEQ -> DRUM -> SYNTH -> MIX -> PLAY
    if (tabEdge) {
        releaseAllNotes(state, audio);
        state.view = static_cast<ViewMode>((state.view + 1) % VIEW_COUNT);
        char msg[24];
        snprintf(msg, sizeof(msg), "VIEW: %s", VIEW_NAMES[state.view]);
        showToast(state, msg, 750);
    }

    // Space toggles sequencer transport Play / Stop
    if (spaceEdge) {
        state.playing = !state.playing;
        audio.toggleTransport();
        showToast(state, state.playing ? "PLAY" : "STOPPED", 750);
    }

    // Esc (Fn + `) = Panic: stop sequencer, disarm REC, silence all 4 AMY synths
    if (escEdge) {
        releaseAllNotes(state, audio);
        state.playing = false;
        state.liveRec = false;
        audio.stopTransport();
        audio.allNotesOff();
        showToast(state, "PANIC: ALL OFF");
    }

    // Fn + 1..4 (F1..F4): Global Track Select (T1 LEAD / T2 BASS / T3 KEYS / T4 808)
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

    // Plain - / =: Global Master Volume (-5% / +5%)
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

    // =========================================================================
    // PER-VIEW INTERACTION
    // =========================================================================
    const bool noMod = (!ks.fn && !ks.ctrl && !ks.alt);

    if (state.view == VIEW_PLAY) {
        // ---------------------------------------------------------------------
        // VIEW_PLAY: Live polyphonic keyboard / 808 finger-drumming + Live REC
        // ---------------------------------------------------------------------

        // Enter toggles Live Record arming (records live notes quantized onto current playhead step)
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
            // [ / ] shift keyboard octave down/up (C1..C6)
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
            // , / . browse presets; ' cycles synth engine (Juno / DX7 / Piano)
            if (charJustPressed(',')) cycleTrackPatch(state, audio, state.activeTrack, -1);
            if (charJustPressed('.')) cycleTrackPatch(state, audio, state.activeTrack, +1);
            if (charJustPressed('\'')) cycleTrackEngine(state, audio, state.activeTrack);
        }

        // Polyphonic key diffing:
        //   1. Scan every held key and build `curNotes[128]`. Any note newly pressed emits `noteOn`.
        //   2. Compare against `state.pressedNotes[128]`. Any note no longer held emits `noteOff`.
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

                        // Quantized Live Recording into active track at current sequencer step
                        if (state.liveRec && state.playing) {
                            uint8_t stp = audio.telemetry().currentStep;
                            if (state.activeTrack < NUM_MELODIC_TRACKS) {
                                MelodicStep ms = {
                                    static_cast<uint8_t>(midi),
                                    2, // Default 50% gate length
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
        // Release any keys that were held on the previous poll but are now up
        for (int n = 0; n < 128; ++n) {
            if (state.pressedNotes[n] && !curNotes[n]) {
                state.pressedNotes[n] = 0;
                audio.noteOff(state.activeTrack, static_cast<uint8_t>(n));
                state.dirty = true;
            }
        }
    } else if (state.view == VIEW_SEQ) {
        // ---------------------------------------------------------------------
        // VIEW_SEQ: 3-track x 16-step melodic sequencer editor
        // ---------------------------------------------------------------------

        // Cursor navigation: supports both one-handed plain `, / ; .` AND `Fn + Arrows`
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

        // Reference (`&`) directly to the step cell under the cursor so edits mutate it in place
        MelodicStep& cur = state.pattern.melodic[state.seqTrack][state.seqStep];

        // Enter toggles step on/off (re-inserts `lastEntryNote` when toggling back on)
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

        // Backspace clears the single cell under the cursor to a rest
        if (bsEdge) {
            cur.note = 0;
            cur.flags = STEP_NONE;
            audio.setMelodicStep(state.seqTrack, state.seqStep, cur);
            state.dirty = true;
        }

        // Fn+Backspace (Del) wipes all 16 steps of the selected melodic track
        if (delEdge) {
            for (int i = 0; i < NUM_STEPS; ++i) {
                state.pattern.melodic[state.seqTrack][i] = {0, 2, STEP_NONE};
            }
            audio.clearTrack(state.seqTrack);
            char msg[24]; snprintf(msg, sizeof(msg), "CLEARED T%u", state.seqTrack + 1);
            showToast(state, msg);
        }

        if (noMod) {
            // [ / ] transpose note under cursor (-/+ 1 semitone; hold Shift for +/- 1 octave)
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

            // Step modifiers: a=Accent (XOR bit 0), l=Slide (XOR bit 1), k=Gate (cycles 1->2->3->4->1)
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

            // Step-entry via piano keyboard -> writes note, auditions it, and auto-advances cursor!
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
        // ---------------------------------------------------------------------
        // VIEW_DRUM: 8-lane x 16-step TR-808 drum matrix editor
        // ---------------------------------------------------------------------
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

        // Single-bit mask selecting the active drum lane inside `drumMask[step]` / `drumAccent[step]`
        uint8_t bit = static_cast<uint8_t>(1U << state.drumLane);

        // Enter or Z toggles a drum hit at (drumLane, drumStep) via bitwise XOR (`^=`)
        if (enterEdge || (noMod && charJustPressed('z'))) {
            state.pattern.drumMask[state.drumStep] ^= bit;
            bool nowOn = (state.pattern.drumMask[state.drumStep] & bit) != 0;
            if (!nowOn) {
                state.pattern.drumAccent[state.drumStep] &= ~bit; // Clear accent if hit removed
            } else {
                audio.noteOn(3, DRUM_LANE_NOTES[state.drumLane], 0.85f); // Audition hit
            }
            audio.setDrumStep(state.drumStep, state.pattern.drumMask[state.drumStep], state.pattern.drumAccent[state.drumStep]);
            state.dirty = true;
        }

        // 'a' ensures the hit is enabled and toggles its accent flag
        if (noMod && charJustPressed('a')) {
            state.pattern.drumMask[state.drumStep] |= bit;
            state.pattern.drumAccent[state.drumStep] ^= bit;
            audio.setDrumStep(state.drumStep, state.pattern.drumMask[state.drumStep], state.pattern.drumAccent[state.drumStep]);
            bool acc = (state.pattern.drumAccent[state.drumStep] & bit) != 0;
            showToast(state, acc ? "DRUM ACCENT ON" : "DRUM ACCENT OFF", 600);
        }

        // Backspace clears this single drum cell
        if (bsEdge) {
            state.pattern.drumMask[state.drumStep] &= ~bit;
            state.pattern.drumAccent[state.drumStep] &= ~bit;
            audio.setDrumStep(state.drumStep, state.pattern.drumMask[state.drumStep], state.pattern.drumAccent[state.drumStep]);
            state.dirty = true;
        }

        // Del clears the entire active drum lane across all 16 steps
        if (delEdge) {
            for (int s = 0; s < NUM_STEPS; ++s) {
                state.pattern.drumMask[s] &= ~bit;
                state.pattern.drumAccent[s] &= ~bit;
            }
            audio.clearTrack(3, state.drumLane);
            char msg[24]; snprintf(msg, sizeof(msg), "CLEARED %s", DRUM_LANE_SHORT[state.drumLane]);
            showToast(state, msg);
        }

        // Number keys 1..8 jump directly to a drum lane and audition its 808 sound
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
        // ---------------------------------------------------------------------
        // VIEW_SYNTH: Synth engine/preset browser + live filter + Swing & Output Mode
        // ---------------------------------------------------------------------
        // Clamp target to melodic tracks (0..2) so SYNTH controls always match the expanded card
        uint8_t trIdx = (state.activeTrack < NUM_MELODIC_TRACKS) ? state.activeTrack : 0;

        if (upEdge || (noMod && charJustPressed(';'))) {
            state.activeTrack = (trIdx + NUM_MELODIC_TRACKS - 1) % NUM_MELODIC_TRACKS;
            state.dirty = true;
        }
        if (downEdge || (noMod && charJustPressed('.'))) {
            state.activeTrack = (trIdx + 1) % NUM_MELODIC_TRACKS;
            state.dirty = true;
        }
        if (leftEdge || (noMod && charJustPressed(','))) {
            state.activeTrack = trIdx;
            cycleTrackPatch(state, audio, trIdx, -1);
        }
        if (rightEdge || (noMod && charJustPressed('/'))) {
            state.activeTrack = trIdx;
            cycleTrackPatch(state, audio, trIdx, +1);
        }
        if (noMod) {
            TrackConfig& tr = state.tracks[trIdx];
            if (charJustPressed('\'')) {
                state.activeTrack = trIdx;
                cycleTrackEngine(state, audio, trIdx);
            }
            // q / w: Filter Cutoff Down / Up (Shift for fine 2% steps, normal 5% sweeps)
            if (charJustPressed('q') || charJustPressed('w')) {
                state.activeTrack = trIdx;
                float step = ks.shift ? 0.02f : 0.05f;
                tr.cutoff += charJustPressed('w') ? step : -step;
                if (tr.cutoff < 0.0f) tr.cutoff = 0.0f;
                if (tr.cutoff > 1.0f) tr.cutoff = 1.0f;
                audio.setSynthParam(trIdx, PARAM_CUTOFF, tr.cutoff);
                float hz = cutoffNormToHz(tr.cutoff);
                char msg[24];
                if (hz >= 1000.0f) {
                    snprintf(msg, sizeof(msg), "T%u CUT %.1fkHz", trIdx + 1, hz / 1000.0f);
                } else {
                    snprintf(msg, sizeof(msg), "T%u CUT %dHz", trIdx + 1, static_cast<int>(hz + 0.5f));
                }
                showToast(state, msg, 700);
            }
            // a / s: Filter Resonance Down / Up (normalized 0..1 -> AMY Q 0.7..10.0)
            if (charJustPressed('a') || charJustPressed('s')) {
                state.activeTrack = trIdx;
                float step = ks.shift ? 0.03f : 0.08f;
                tr.resonance += charJustPressed('s') ? step : -step;
                if (tr.resonance < 0.0f) tr.resonance = 0.0f;
                if (tr.resonance > 1.0f) tr.resonance = 1.0f;
                audio.setSynthParam(trIdx, PARAM_RESONANCE, tr.resonance);
                char msg[24];
                snprintf(msg, sizeof(msg), "T%u RES Q%.1f", trIdx + 1, resonanceNormToQ(tr.resonance));
                showToast(state, msg, 700);
            }
            // x: Cycle Filter Type (OFF -> LP12 -> BPF -> HPF -> LP24 -> NTCH -> PHSR)
            if (charJustPressed('x')) {
                state.activeTrack = trIdx;
                tr.filterType = static_cast<FilterType>((tr.filterType + 1) % FLT_COUNT);
                audio.setSynthParam(trIdx, PARAM_FILTER_TYPE, static_cast<float>(tr.filterType));
                char msg[24];
                snprintf(msg, sizeof(msg), "T%u FLT: %s", trIdx + 1, FILTER_SHORT_NAMES[tr.filterType]);
                showToast(state, msg, 800);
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
            // 'o' cycles output routing: Mono -> Stereo -> PO-SYNC
            if (charJustPressed('o')) {
                cycleOutputMode(state, audio);
            }
        }
    } else if (state.view == VIEW_MIX) {
        // ---------------------------------------------------------------------
        // VIEW_MIX: 4-channel mixer (volume faders, mute, solo, swing, output mode)
        // ---------------------------------------------------------------------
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
            // 1..4 toggle mute on tracks T1..T4 directly
            for (int t = 0; t < NUM_TRACKS; ++t) {
                if (charJustPressed(static_cast<char>('1' + t))) {
                    state.tracks[t].muted = !state.tracks[t].muted;
                    audio.setTrackMute(t, state.tracks[t].muted);
                    char msg[24]; snprintf(msg, sizeof(msg), "T%d %s", t + 1, state.tracks[t].muted ? "MUTED" : "ON");
                    showToast(state, msg, 750);
                }
            }
            if (charJustPressed('s')) {
                // Solo toggle on selected mix track:
                // If all other tracks are already muted, unmute everything (Solo Off);
                // otherwise mute every track except `mixTrack` (Solo On).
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

    // Save current ASCII key bitmap for the next tick's rising-edge comparison
    memcpy(_prevCharDown, curCharDown, sizeof(_prevCharDown));
}

/**
 * @brief Advances `state.outputMode` cyclically (`OUT_MONO -> OUT_STEREO -> OUT_PO_SYNC -> OUT_MONO`),
 *        notifies Core 0 `AudioEngine`, and displays a confirmation toast.
 *
 * Uses the classic enum-wrap idiom `static_cast<OutputMode>((mode + 1) % OUT_COUNT)` so adding
 * future output modes to `OutputMode` before `OUT_COUNT` automatically includes them in the cycle.
 */
void InputManager::cycleOutputMode(DawState& state, AudioEngine& audio){
    state.outputMode = static_cast<OutputMode>((state.outputMode + 1) % OUT_COUNT);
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
