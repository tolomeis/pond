/**
 * @file drive.cpp
 * @brief Per-track distortion (see `drive.h`).
 */

#include "drive.h"

#include <math.h>

namespace pond {

namespace {

constexpr float FROM_FIXED = 1.0f / 8388608.0f; // 8.23 -> float
constexpr float TO_FIXED = 8388608.0f;

/** @brief What a knob position means. Every field changes smoothly, so a block can ramp from one to the next. */
struct Setting {
    float gain, makeup, wet;
    explicit Setting(float amount)
        : gain(1.0f + 23.0f * amount * amount),       // Up to 24x: from warm to fuzz
          makeup(driveMakeup(gain)),
          wet(amount < 0.1f ? amount * 10.0f : 1.0f) {} // The first steps blend it in
};

} // namespace

void TrackDrive::process(int32_t* buf, int frames, int channels, float amount, float peak) {
    if (amount <= 0.0f && _amount <= 0.0f) return;
    const Setting from(_amount);
    _amount = (fabsf(amount - _amount) < 0.002f) ? amount : _amount + (amount - _amount) * 0.3f;
    const Setting to(_amount);

    const float toUnit = FROM_FIXED / peak;
    const float toFixed = TO_FIXED * peak;
    const float per = 1.0f / static_cast<float>(frames);
    const float gainStep = (to.gain - from.gain) * per;
    const float makeupStep = (to.makeup - from.makeup) * per;
    const float wetStep = (to.wet - from.wet) * per;
    for (int c = 0; c < channels; ++c) {
        float gain = from.gain, makeup = from.makeup, wet = from.wet;
        for (int32_t *p = buf + c * frames, *end = p + frames; p < end; ++p) {
            const float x = static_cast<float>(*p) * toUnit;
            *p = static_cast<int32_t>((x + (softClip(x * gain) * makeup - x) * wet) * toFixed);
            gain += gainStep;
            makeup += makeupStep;
            wet += wetStep;
        }
    }
}

} // namespace pond
