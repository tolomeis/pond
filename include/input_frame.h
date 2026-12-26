#pragma once

/**
 * @file input_frame.h
 * @brief Stack-only per-tick keyboard snapshot passed from `InputManager` to active view handlers.
 *
 * Building one `InputFrame` per 1 kHz poll eliminates duplicated modifier checks and
 * one-handed navigation boilerplate (`left || (noMod && ',')`) across every view while
 * keeping persistent SRAM overhead at zero bytes.
 */

#include <stdint.h>

namespace pond {

/**
 * @brief Immutable rising-edge and held-key snapshot for a single `InputManager::update()` tick.
 */
struct InputFrame {
    // Special key rising edges (true only on the first tick a key transitions up -> down)
    bool tab       = false;
    bool space     = false;
    bool enter     = false;
    bool backspace = false;
    bool del       = false;
    bool esc       = false;
    bool left      = false;
    bool right     = false;
    bool up        = false;
    bool down      = false;
    bool f1        = false;
    bool f2        = false;
    bool f3        = false;
    bool f4        = false;
    bool f11       = false;
    bool f12       = false;

    // Live modifier state
    bool shift = false;
    bool fn    = false;
    bool ctrl  = false;
    bool alt   = false;
    bool noMod = false; ///< True when neither Fn, Ctrl, nor Alt is held.

    // Unified navigation edges: combines Fn+Arrows AND one-handed Cardputer `, / ; .`
    bool navLeft  = false;
    bool navRight = false;
    bool navUp    = false;
    bool navDown  = false;
    int8_t adjust = 0; ///< -1/+1 on Left/Right, repeating while held (for sliding values)

    // Borrowed pointers to the 128-entry unshifted ASCII key bitmaps (valid during update() tick)
    const bool* curDown  = nullptr;
    const bool* prevDown = nullptr;

    /** @brief True while physical unshifted ASCII key `c` is currently held down. */
    inline bool keyDown(char c) const {
        unsigned char idx = static_cast<unsigned char>(c);
        return (curDown != nullptr && idx < 128) ? curDown[idx] : false;
    }

    /** @brief True on the rising edge (press tick) of physical unshifted ASCII key `c`. */
    inline bool keyPressed(char c) const {
        unsigned char idx = static_cast<unsigned char>(c);
        return (curDown != nullptr && prevDown != nullptr && idx < 128)
            ? (curDown[idx] && !prevDown[idx])
            : false;
    }

    /** @brief True on the rising edge of `c` when no Fn/Ctrl/Alt modifier is held (`Shift` allowed). */
    inline bool plainPressed(char c) const {
        return noMod && keyPressed(c);
    }
};

} // namespace pond
