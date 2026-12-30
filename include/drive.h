#pragma once

/**
 * @file drive.h
 * @brief Soft distortion, shared by the per-track `DRIVE` knob and the `AGE` knob of the whole mix.
 */

#include <stdint.h>

namespace pond {

/** @brief Rounds off peaks: almost straight for small `x`, flat at +/-1 from `x` = +/-1. */
inline float softClip(float x) {
    if (x >= 1.0f) return 1.0f;
    if (x <= -1.0f) return -1.0f;
    return 1.5f * x - 0.5f * x * x * x;
}

/**
 * @brief Volume that undoes the loudness added by `softClip(x * gain)`.
 *
 * Exact for a sound at `TYPICAL`, a normal average level when peaks reach 1. Louder ones get quieter and quieter ones louder,
 * so more drive also means a more even sound.
 */
inline float driveMakeup(float gain) {
    constexpr float TYPICAL = 0.25f;
    return TYPICAL / softClip(TYPICAL * gain);
}

/** @brief The `DRIVE` knob of one track. Costs nothing at 0. */
class TrackDrive {
public:
    /**
     * @param buf  8.23 fixed point AMY bus: `channels` consecutive blocks of `frames` samples.
     * @param peak How high this track's peaks normally reach. AMY's buses go well beyond 1.0.
     */
    void process(int32_t* buf, int frames, int channels, float amount, float peak);

private:
    float _amount = 0.0f; ///< Follows the knob over a few blocks, so moving it never clicks
};

} // namespace pond
