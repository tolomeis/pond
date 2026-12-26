/**
 * @file input_manager.h
 * @brief Core 1 keyboard scanner, edge detector, global shortcut handler, and `ViewDef` dispatcher.
 *
 * `InputManager` runs at up to 1 kHz inside Core 1's `loop()`. It owns:
 *   - Injecting `AdvTcaKeyboardReader` on Cardputer ADV for reliable FIFO/chord scanning.
 *   - Building a stack-only `InputFrame` with rising-edge flags and unified navigation edges.
 *   - Handling Help overlay toggling and global DAW controls (`Tab`, `Space`, `Esc`, `Fn+1..4`,
 *     `-/=`, `Fn+-/=`).
 *   - Dispatching active-view controls via `getViewDef(state.view).onInput(...)` and committing
 *     any dirty pattern edits to Core 0 via the double-buffered pattern swap.
 */

#pragma once

#include "audio_engine.h"
#include "daw_types.h"

namespace pond {

/**
 * @brief Polls Cardputer ADV keyboard + hardware G0 button and routes events to the active view.
 */
class InputManager {
public:
    /** @brief Clears edge-detection state and attaches `AdvTcaKeyboardReader` on Cardputer ADV. */
    void begin();

    /**
     * @brief Polls hardware inputs once, applies global controls, and dispatches the active view.
     * @param state Mutable Core 1 UI/pattern state (marks `state.dirty = true` on visual changes).
     * @param audio Core 0 command interface used to send notes, edits, and transport commands.
     */
    void update(DawState& state, AudioEngine& audio);

private:
    // Previous-tick key states used for rising-edge detection (`now && !prev`).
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
    int8_t _heldDir = 0;        ///< Left/Right currently held (-1/+1), 0 = none.
    uint32_t _nextRepeatMs = 0; ///< When the held direction repeats next.
    bool _prevCharDown[128] = {false}; ///< ASCII table (0..127) of keys held on the previous tick.
};

} // namespace pond
