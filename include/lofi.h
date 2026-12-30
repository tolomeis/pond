#pragma once

/**
 * @file lofi.h
 * @brief The old record player at the end of the mix: `DUST`, `WOBBLE` and `AGE`.
 *
 * It works on the finished 16-bit sound, after AMY. AMY could make some noise, but it has nothing that bends or
 * crushes the whole mix. With all three knobs at 0 the sound passes through untouched and costs nothing.
 *
 *   music -> WOBBLE (delay that slowly changes = pitch drift)
 *         -> AGE    (soft distortion, fewer samples and bits, narrow tone)
 *         -> DUST   (hiss and clicks added on top)
 */

#include <stdint.h>

namespace pond {

class Lofi {
public:
    /** @brief The three knobs, 0..1. */
    struct Amounts {
        float dust = 0.0f, wobble = 0.0f, age = 0.0f;
    };

    /**
     * @param samples `frames` interleaved frames of `channels` (1 or 2) samples.
     * @param volume  Gain already applied to `samples` by the master volume. The effect works as if it were 1, so
     *                turning the volume down doesn't change the character of the sound.
     */
    void process(int16_t* samples, int frames, int channels, const Amounts& knobs, float volume);

private:
#ifdef POND_PLATFORM_LINUX
    static constexpr int MAX_CHANNELS = 2;
#else
    static constexpr int MAX_CHANNELS = 1;      ///< The Cardputer is mono, so it saves half the memory
#endif
    static constexpr int LINE = 512;            ///< 11.6 ms of sound per channel. Power of two
    static constexpr float MAX_DELAY = 500.0f;  ///< Longest WOBBLE delay, in samples

    /** @brief Everything the AGE knob stands for. Slow to calculate, so only done when the knob moves. */
    struct AgeSetting {
        float knob = -1.0f;                ///< Position these were calculated for
        float gain = 1.0f, makeup = 1.0f;  ///< Soft distortion
        float holdStep = 1.0f;             ///< Part of a new sample taken for each old one
        float grid = 0.0f, perGrid = 0.0f; ///< Distance between two levels, and 1 / distance. 0 = all levels
        float low = 1.0f, high = 0.0f;     ///< Low-pass and high-pass speed
        void update(float knob);
    };

    // One pass over the block for each knob. `volume` as in `process()`
    void wobble(int16_t* samples, int frames, int channels);
    void age(int16_t* samples, int frames, int channels, float volume);
    void dust(int16_t* samples, int frames, int channels, float volume);

    /** @brief Delay for the current moment, and moves the waves behind it `frames` ahead. */
    float nextDelay(int frames);

    Amounts _now; ///< Follow the knobs over a few blocks, so moving one never clicks

    int16_t _line[MAX_CHANNELS][LINE] = {};
    int _linePos = 0;
    float _delay = 0.0f;
    float _wowPhase = 0.0f, _driftPhase = 0.0f, _flutterPhase = 0.0f;

    AgeSetting _age;
    float _holdPhase = 0.0f;               ///< Reaches 1 when the crusher takes its next sample
    float _held[MAX_CHANNELS] = {};
    float _low1[MAX_CHANNELS] = {}, _low2[MAX_CHANNELS] = {}; ///< Two low-pass stages
    float _bass[MAX_CHANNELS] = {};        ///< What the high-pass takes away

    uint32_t _random = 0x6C6F6669U;
    float _hiss = 0.0f;
    float _click = 0.0f, _clickDecay = 0.5f;
};

} // namespace pond
