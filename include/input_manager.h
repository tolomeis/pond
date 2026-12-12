/**
 * @file input_manager.h
 * @brief Core 1 keyboard scanner, edge detector, and context-sensitive DAW control dispatcher.
 *
 * `InputManager` runs at up to 1 kHz inside Core 1's `loop()`. It owns:
 *   - Injecting `AdvTcaKeyboardReader` on Cardputer ADV for reliable chord/FIFO scanning.
 *   - Rising-edge detection for special keys (`Tab`, `Space`, `Enter`, `Esc`, arrows, `Fn+F1..F12`)
 *     and ASCII keys (`_prevCharDown[128]`), so holding a key triggers a command once instead of
 *     repeating 1000 times per second.
 *   - Polyphonic note diffing in `VIEW_PLAY` (comparing currently held keys against
 *     `DawState::pressedNotes[128]` to emit exact `noteOn` / `noteOff` pairs).
 *   - Per-view editing logic (`VIEW_PLAY`, `VIEW_SEQ`, `VIEW_DRUM`, `VIEW_SYNTH`, `VIEW_MIX`)
 *     that mutates `DawState` (for Core 1's GUI) and mirrors each change to Core 0 via `AudioEngine`.
 */

#pragma once

#include "daw_types.h"
#include "audio_engine.h"

namespace pond {

/**
 * @brief Polls Cardputer ADV keyboard + hardware G0 button and translates events into DAW actions.
 */
class InputManager {
public:
    /** @brief Clears edge-detection state and attaches `AdvTcaKeyboardReader` on Cardputer ADV. */
    void begin();

    /**
     * @brief Polls hardware inputs once and applies global + active-view controls.
     * @param state Mutable Core 1 UI/pattern state (marks `state.dirty = true` on visual changes).
     * @param audio Core 0 command interface used to send notes, edits, and transport commands.
     */
    void update(DawState& state, AudioEngine& audio);

private:
    /** @brief Sends `noteOff` for every currently held live key in `state.pressedNotes[]`. */
    void releaseAllNotes(DawState& state, AudioEngine& audio);

    /** @brief Displays a temporary notification banner in the bottom status strip. */
    void showToast(DawState& state, const char* msg, uint32_t durationMs = 1100);

    /** @brief Maps a lower-case QWERTY key (`z..m`, `q..p` + accidentals) to a MIDI note (1..127), or -1. */
    int mapMelodicKeyToMidi(char c, int8_t octave) const;

    /** @brief Maps a lower-case drum pad key (`z,x,c,v,b,n,m,a`) to drum lane 0..7, or -1. */
    int mapDrumKeyToLane(char c) const;

    /** @brief Advances or rewinds a melodic track's preset index by `delta` (wrapping cleanly). */
    void cycleTrackPatch(DawState& state, AudioEngine& audio, uint8_t track, int delta);

    /** @brief Cycles a melodic track's synth engine: `ENGINE_JUNO -> ENGINE_DX7 -> ENGINE_PIANO`. */
    void cycleTrackEngine(DawState& state, AudioEngine& audio, uint8_t track);

    /** @brief Toggles Grove G1 PO-SYNC clock output (`SYNC_OFF` <-> `SYNC_PO_G1`) and shows a toast. */
    void toggleSyncMode(DawState& state, AudioEngine& audio);

    /** @brief Adjusts global BPM by `delta` (clamped 40..240), updates Core 0, and shows a toast. */
    void adjustBpm(DawState& state, AudioEngine& audio, int delta);

    /** @brief Adjusts global swing percentage by `delta` (clamped 50..75), updates Core 0, and shows a toast. */
    void adjustSwing(DawState& state, AudioEngine& audio, int delta);

    /** @brief Adjusts global master volume by `delta` (clamped 0..1), updates Core 0, and shows a toast. */
    void adjustMasterVol(DawState& state, AudioEngine& audio, float delta);

    // Previous-tick key states used for rising-edge detection (`now && !prev`).
    // Without these, a single key press held for 80 ms would fire ~80 times at 1 kHz polling!
    bool _prevTab = false;
    bool _prevSpace = false;
    bool _prevEnter = false;
    bool _prevBs = false;
    bool _prevDel = false;
    bool _prevEsc = false;
    bool _prevLeft = false;
    bool _prevRight = false;
    bool _prevUp = false;
    bool _prevDown = false;
    bool _prevF1 = false;
    bool _prevF2 = false;
    bool _prevF3 = false;
    bool _prevF4 = false;
    bool _prevF11 = false;
    bool _prevF12 = false;
    bool _prevCharDown[128] = {false}; ///< ASCII table (0..127) of character keys held on the previous tick.
};

} // namespace pond
