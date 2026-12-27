/**
 * @file status_led.cpp
 * @brief RGB LED modes (see `status_led.h`).
 */

#include "status_led.h"
#include "platform_hal.h"

namespace pond {

namespace {

constexpr uint32_t REFRESH_MS = 20;
constexpr float MAX_LEVEL = 72.0f; // Of 255: the LED is harsh in the dark at full power

// Same hues as the track colors on screen, but saturated: pastels look white on an LED
const LedColor TRACK_COLORS[NUM_TRACKS] = {
    {0, 150, 255}, {255, 120, 0}, {150, 0, 255}, {255, 20, 10}
};

/** @brief Scales a color. Squared, because the eye sees half power as almost full brightness. */
LedColor scaled(const LedColor& c, float level) {
    if (level < 0.0f) level = 0.0f;
    if (level > 1.0f) level = 1.0f;
    const float k = level * level * MAX_LEVEL / 255.0f;
    return {static_cast<uint8_t>(static_cast<float>(c.r) * k + 0.5f),
            static_cast<uint8_t>(static_cast<float>(c.g) * k + 0.5f),
            static_cast<uint8_t>(static_cast<float>(c.b) * k + 0.5f)};
}

float pulse(const AudioTelemetry& tel, uint8_t track) {
    return static_cast<float>(tel.trackPulse[track]) / 255.0f;
}

} // namespace

LedColor statusLedColor(const DawState& state, const AudioTelemetry& tel) {
    switch (state.ledMode) {
        case LED_LEVEL: { // VU meter: green -> yellow -> red
            float v = tel.peakL > tel.peakR ? tel.peakL : tel.peakR;
            if (v > 1.0f) v = 1.0f;
            const LedColor hue = {static_cast<uint8_t>(v < 0.5f ? 510.0f * v : 255.0f),
                                  static_cast<uint8_t>(v < 0.5f ? 255.0f : 510.0f * (1.0f - v)), 0};
            return scaled(hue, v < 0.02f ? 0.0f : 0.25f + 0.75f * v);
        }
        case LED_BEAT: { // Flash on every beat, in coral on the first one of the bar
            if (!tel.playing) return {0, 0, 0};
            const uint16_t pos = tel.stepPos;
            const uint8_t step = static_cast<uint8_t>(pos >> 8);
            const float t = (static_cast<float>(step % 4) + static_cast<float>(pos & 0xFF) / 256.0f) / 2.0f;
            return scaled(step < 4 ? LedColor{255, 40, 10} : LedColor{0, 200, 160}, 1.0f - t);
        }
        case LED_TRACK: { // The selected track's hits
            const uint8_t t = state.activeTrack < NUM_TRACKS ? state.activeTrack : 0;
            return scaled(TRACK_COLORS[t], pulse(tel, t));
        }
        case LED_ALL: { // Color of whichever track played last
            uint8_t best = 0;
            for (uint8_t t = 1; t < NUM_TRACKS; ++t) if (tel.trackPulse[t] > tel.trackPulse[best]) best = t;
            return scaled(TRACK_COLORS[best], pulse(tel, best));
        }
        case LED_MIX: { // One color channel each: red = drums, green = lead + keys, blue = bass
            const float green = pulse(tel, 0) > pulse(tel, 2) ? pulse(tel, 0) : pulse(tel, 2);
            return {scaled({255, 0, 0}, pulse(tel, DRUM_TRACK)).r, scaled({0, 255, 0}, green).g,
                    scaled({0, 0, 255}, pulse(tel, 1)).b};
        }
        default:
            return {0, 0, 0};
    }
}

void updateStatusLed(const DawState& state, const AudioTelemetry& tel) {
    static uint32_t lastMs = 0;
    static LedColor shown = {1, 1, 1}; // Not black, so the LED is switched off at boot
    const uint32_t now = platform::nowMs();
    if (now - lastMs < REFRESH_MS) return;
    lastMs = now;
    const LedColor c = statusLedColor(state, tel);
    if (c.r == shown.r && c.g == shown.g && c.b == shown.b) return;
    shown = c;
    platform::setLed(c.r, c.g, c.b);
}

} // namespace pond
