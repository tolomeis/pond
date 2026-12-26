#pragma once

/**
 * @file fx_bus.h
 * @brief Shared delay + reverb sends, small enough for the ESP32-S3's internal SRAM.
 *
 * AMY's own echo and reverb take ~260 KB and ~110 KB. These run mono, at half the sample rate, with
 * 16-bit memory: ~20 KB and ~9 KB, allocated only when a track first uses them.
 *
 * Threads: `prepare*()` are called by the UI, everything else by the audio thread.
 */

#include <atomic>
#include <stddef.h>
#include <stdint.h>

namespace pond {

class FxBus {
public:
    /** @brief Allocates the delay/reverb memory if needed. False when RAM is too low. */
    bool prepareDelay();
    bool prepareReverb();

    /** @brief `timeSamples` is in full-rate samples; times beyond the buffer are halved until they fit. */
    void setDelay(float timeSamples, float feedback01);
    void setReverb(float size01) { _reverbSize = size01; }

    /** @brief Clears the send input. Call once per block before `addSend()`. */
    void beginBlock();

    /**
     * @brief Mixes one track into the sends.
     * @param stereo `left[frames]` followed by `right[frames]`, 8.23 fixed point (AMY bus layout).
     */
    void addSend(uint8_t track, const int32_t* stereo, int frames, float delaySend, float reverbSend);

    /** @brief Runs the effects and adds their output to `stereo`. */
    void render(int32_t* stereo, int frames);

    /** @brief Silences all tails (panic, project load). */
    void clear();

private:
    static constexpr int MAX_HALF = 128;          ///< Half-rate frames per block (AMY blocks are <= 256)
    static constexpr int MAX_TRACKS = 4;
    static constexpr int DELAY_LEN = 10240;       ///< 464 ms at 22.05 kHz
    static constexpr int COMBS = 6;
    static constexpr int ALLPASSES = 2;
    static constexpr int COMB_LEN[COMBS] = {558, 594, 638, 678, 711, 745};
    static constexpr int ALLPASS_LEN[ALLPASSES] = {278, 220};
    static constexpr int REVERB_LEN = 558 + 594 + 638 + 678 + 711 + 745 + 278 + 220;

    void renderDelay(int16_t* mem, int n);
    void renderReverb(int16_t* mem, int n);

    std::atomic<int16_t*> _delayMem{nullptr};
    std::atomic<int16_t*> _reverbMem{nullptr};

    float _delayIn[MAX_HALF] = {};
    float _reverbIn[MAX_HALF] = {};
    float _wet[MAX_HALF] = {};
    float _lastDelaySend[MAX_TRACKS] = {};
    float _lastReverbSend[MAX_TRACKS] = {};
    float _lastWet = 0.0f;

    int _delayPos = 0;
    float _delayTime = 5000.0f;       ///< Current read distance; glides to the target like tape
    float _delayTarget = 5000.0f;
    float _feedback = 0.0f;
    float _delayLp = 0.0f;
    int _delayQuiet = DELAY_LEN;      ///< Consecutive silent samples written; idle once the buffer is empty

    float _reverbSize = 0.6f;
    int _combPos[COMBS] = {};
    float _combLp[COMBS] = {};
    int _allpassPos[ALLPASSES] = {};
    int _reverbQuiet = REVERB_LEN;
};

} // namespace pond
