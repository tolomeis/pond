/**
 * @file platform_esp32.cpp
 * @brief ESP32-S3 (M5Stack Cardputer ADV) implementation of `platform_hal.h`.
 */

#ifndef POND_PLATFORM_LINUX

#include "platform_hal.h"
#include "adv_keyboard_reader.h"
#include "daw_types.h"

#include <Arduino.h>
#include <M5Cardputer.h>
#include <Preferences.h>
#include <ctype.h>
#include <memory>
#include <string.h>

namespace pond {
namespace platform {

uint32_t nowMs() {
    return millis();
}

uint32_t nowUs() {
    return micros();
}

uint32_t freeHeapBytes() {
    return ESP.getFreeHeap();
}

void initDisplay(uint8_t brightness) {
    M5Cardputer.Display.setRotation(1); // Landscape 240x135
    M5Cardputer.Display.setBrightness(brightness);
}

void setDisplayBrightness(uint8_t brightness) {
    M5Cardputer.Display.setBrightness(brightness);
}

void setLed(uint8_t r, uint8_t g, uint8_t b) {
    constexpr uint8_t RGB_LED_PIN = 21; // WS2812 on the StampS3 module
    rgbLedWrite(RGB_LED_PIN, r, g, b);
}

void presentFull(PondCanvas& canvas) {
    canvas.pushSprite(&M5Cardputer.Display, 0, 0);
}

void presentStrips(PondCanvas& canvas, int topH, int bottomY) {
    M5Cardputer.Display.startWrite();
    M5Cardputer.Display.setClipRect(0, 0, SCREEN_W, topH);
    canvas.pushSprite(&M5Cardputer.Display, 0, 0);
    M5Cardputer.Display.setClipRect(0, bottomY, SCREEN_W, SCREEN_H - bottomY);
    canvas.pushSprite(&M5Cardputer.Display, 0, 0);
    M5Cardputer.Display.clearClipRect();
    M5Cardputer.Display.endWrite();
}

size_t readSettings(void* out, size_t size) {
    Preferences prefs;
    if (!prefs.begin("pond", true)) return 0; // Nothing saved yet
    const size_t stored = prefs.getBytesLength("settings");
    size_t n = 0;
    if (stored > 0 && stored <= 256) {
        uint8_t buf[256];
        n = prefs.getBytes("settings", buf, stored);
        if (n > size) n = size;
        memcpy(out, buf, n);
    }
    prefs.end();
    return n;
}

bool writeSettings(const void* data, size_t size) {
    Preferences prefs;
    if (!prefs.begin("pond", false)) return false;
    const bool ok = prefs.putBytes("settings", data, size) == size;
    prefs.end();
    return ok;
}

void initInput() {
    // Inject full-FIFO draining TCA8418 reader on Cardputer ADV (fixes dropped keys & chords)
    if (M5.getBoard() == m5::board_t::board_M5CardputerADV) {
        M5Cardputer.Keyboard.begin(std::make_unique<AdvTcaKeyboardReader>());
    } else {
        M5Cardputer.Keyboard.begin();
    }
}

void pollInput(RawInputState& out) {
    out = RawInputState{};

    M5Cardputer.update();
    M5Cardputer.Keyboard.updateKeyList();
    M5Cardputer.Keyboard.updateKeysState();

    out.transportBtnPressed = M5Cardputer.BtnA.wasPressed();

    const auto& ks = M5Cardputer.Keyboard.keysState();
    out.tab       = ks.tab;
    out.space     = ks.space;
    out.enter     = ks.enter;
    out.backspace = ks.backspace;
    out.del       = ks.del;
    out.esc       = ks.esc;
    out.left      = ks.left;
    out.right     = ks.right;
    out.up        = ks.up;
    out.down      = ks.down;
    out.f1        = ks.f1;
    out.f2        = ks.f2;
    out.f3        = ks.f3;
    out.f4        = ks.f4;
    out.f11       = ks.f11;
    out.f12       = ks.f12;

    out.shift     = ks.shift;
    out.fn        = ks.fn;
    out.ctrl      = ks.ctrl;
    out.alt       = ks.alt;

    // Build unshifted physical key bitmap from `keyList()` using `value_first` so Shift
    // combos never mutate characters (`[` -> `{`, `2` -> `@`) and non-printables stay filtered out.
    for (const auto& pt : M5Cardputer.Keyboard.keyList()) {
        bool printable = (pt.y == 0 && pt.x >= 0 && pt.x <= 12) ||
                         (pt.y == 1 && pt.x >= 1 && pt.x <= 13) ||
                         (pt.y == 2 && pt.x >= 2 && pt.x <= 12) ||
                         (pt.y == 3 && pt.x >= 3 && pt.x <= 12);
        if (!printable) continue;
        unsigned char c = static_cast<unsigned char>(
            tolower(static_cast<unsigned char>(M5Cardputer.Keyboard.getKeyValue(pt).value_first))
        );
        if (c < 128) out.charDown[c] = true;
    }
}

} // namespace platform
} // namespace pond

#endif // !POND_PLATFORM_LINUX
