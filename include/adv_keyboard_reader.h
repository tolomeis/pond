#pragma once

/**
 * @file adv_keyboard_reader.h
 * @brief Custom FIFO-draining TCA8418 keyboard driver for the M5Stack Cardputer ADV.
 *
 * Why this exists:
 * The Cardputer ADV replaced the original Cardputer's GPIO matrix with a TCA8418 I2C
 * keypad controller that buffers up to 10 key events in a hardware FIFO. M5Cardputer's
 * stock `TCA8418KeyboardReader` only pops 1 event per `update()` and clears `INT_STAT`
 * immediately, which drops simultaneous chord presses and can leave the INT pin stuck LOW.
 *
 * By injecting this custom `KeyboardReader` via `M5Cardputer.Keyboard.begin(std::make_unique<...>())`,
 * we poll `available()` directly at 1 kHz on Core 1 and drain every queued press/release
 * event in a single pass—giving reliable 4+ key polyphonic chords with zero library patches.
 */

#include <M5Cardputer.h>
#include <utility/Adafruit_TCA8418/Adafruit_TCA8418.h>
#include <utility/Adafruit_TCA8418/Adafruit_TCA8418_registers.h>
#include <algorithm>
#include <memory>

namespace pond {

class AdvTcaKeyboardReader : public KeyboardReader {
public:
    /** @brief Initializes the TCA8418 chip as a 7x8 keypad matrix and flushes stale boot events. */
    void begin() override {
        _tca = std::make_unique<Adafruit_TCA8418>();
        _ready = _tca->begin();
        if (!_ready) {
            return;
        }
        _tca->matrix(7, 8);
        _tca->flush();
        _key_list.clear();
    }

    /**
     * @brief Drains all pending press/release events from the TCA8418 hardware FIFO.
     *
     * Called once per millisecond from Core 1's `InputManager::update()`. When no keys
     * changed, `available()` is a single tiny I2C register read (~50 us) and returns early.
     */
    void update() override {
        if (!_ready || !_tca) {
            return;
        }

        uint8_t count = _tca->available();
        if (count == 0) {
            return;
        }

        // Drain the entire hardware FIFO (up to 16 events guard against I2C bus noise)
        uint8_t guard = 0;
        while (count > 0 && guard < 16) {
            uint8_t raw = _tca->getEvent();
            if (raw == 0) {
                break;
            }
            processRawEvent(raw);
            guard++;
            count--;
            if (count == 0) {
                // Re-check in case another key hit arrived while we were draining
                count = _tca->available();
            }
        }

        // Clear TCA8418 interrupt flags ONLY after the FIFO is completely empty
        _tca->writeRegister8(TCA8418_REG_INT_STAT, 0x1F);
    }

private:
    /**
     * @brief Decodes one raw TCA8418 FIFO byte and updates `_key_list`.
     *
     * TCA8418 key event encoding:
     * - Bit 7 (0x80): 1 = key pressed, 0 = key released
     * - Bits 6..0 (0x7F): 1-based key index (1..80 for matrix keys; >80 are GPIO events)
     *   Subtracting 1 yields `rawRow = code / 10` and `rawCol = code % 10`, which are then
     *   remapped into the standard 4-row x 14-column Cardputer keyboard coordinate space.
     */
    void processRawEvent(uint8_t eventRaw) {
        bool pressed = (eventRaw & 0x80) != 0;
        uint8_t code = eventRaw & 0x7F;
        if (code == 0 || code > 80) {
            return; // Ignore empty reads or non-matrix GPIO events
        }
        code--;
        uint8_t rawRow = code / 10;
        uint8_t rawCol = code % 10;

        // Remap physical TCA8418 wiring to logical Cardputer (col 0..13, row 0..3)
        Point2D_t pt;
        pt.x = rawRow * 2 + (rawCol > 3 ? 1 : 0);
        pt.y = (rawCol + 4) % 4;

        auto it = std::find(_key_list.begin(), _key_list.end(), pt);
        if (pressed) {
            if (it == _key_list.end()) {
                _key_list.push_back(pt);
            }
        } else {
            if (it != _key_list.end()) {
                _key_list.erase(it);
            }
        }
    }

    std::unique_ptr<Adafruit_TCA8418> _tca;
    bool _ready = false;
};

} // namespace pond
