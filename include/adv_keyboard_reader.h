#pragma once

#include <M5Cardputer.h>
#include <utility/Adafruit_TCA8418/Adafruit_TCA8418.h>
#include <utility/Adafruit_TCA8418/Adafruit_TCA8418_registers.h>
#include <algorithm>
#include <memory>

namespace pond {

// High-reliability FIFO-draining TCA8418 KeyboardReader for M5Stack Cardputer ADV.
// Fixes missed keypresses and broken multi-key chords caused by M5Cardputer's
// stock TCA8418KeyboardReader popping only 1 event per update and clearing INT_STAT
// while additional events remain queued in the hardware FIFO.
class AdvTcaKeyboardReader : public KeyboardReader {
public:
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

    void update() override {
        if (!_ready || !_tca) {
            return;
        }

        uint8_t count = _tca->available();
        if (count == 0) {
            return;
        }

        // Drain the entire hardware FIFO (up to 10+ simultaneous events) in one pass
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
                // Re-check in case a key arrived mid-drain
                count = _tca->available();
            }
        }

        // Clear interrupt status only after FIFO is completely drained
        _tca->writeRegister8(TCA8418_REG_INT_STAT, 0x1F);
    }

private:
    void processRawEvent(uint8_t eventRaw) {
        bool pressed = (eventRaw & 0x80) != 0;
        uint8_t code = eventRaw & 0x7F;
        if (code == 0 || code > 80) {
            return; // Ignore empty or non-matrix GPIO events
        }
        code--;
        uint8_t rawRow = code / 10;
        uint8_t rawCol = code % 10;

        // Cardputer ADV physical matrix remap (4x14 keyboard layout)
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
