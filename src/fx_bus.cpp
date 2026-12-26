/**
 * @file fx_bus.cpp
 * @brief Half-rate mono delay and reverb (see `fx_bus.h`).
 */

#include "fx_bus.h"
#include "platform_hal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace pond {

namespace {

constexpr float FROM_FIXED = 1.0f / 8388608.0f; // 8.23 -> float
constexpr float TO_FIXED = 8388608.0f;
constexpr float TO_MEM = 8192.0f;               // int16 memory holds +/-4.0: AMY buses can exceed 1.0
constexpr float FROM_MEM = 1.0f / 8192.0f;
constexpr uint32_t HEAP_RESERVE = 16 * 1024;    // Never let an effect take the last RAM

// Truncates toward zero, so decaying tails really reach silence
inline int16_t toMem(float v) {
    v *= TO_MEM;
    if (v > 32767.0f) v = 32767.0f;
    if (v < -32767.0f) v = -32767.0f;
    return static_cast<int16_t>(v);
}

inline float flushTiny(float v) { return (fabsf(v) < 1e-6f) ? 0.0f : v; }

bool prepare(std::atomic<int16_t*>& slot, size_t samples) {
    if (slot.load(std::memory_order_relaxed)) return true;
    const size_t bytes = samples * sizeof(int16_t);
    if (platform::freeHeapBytes() < bytes + HEAP_RESERVE) return false;
    auto* mem = static_cast<int16_t*>(calloc(samples, sizeof(int16_t)));
    if (!mem) return false;
    slot.store(mem, std::memory_order_release);
    return true;
}

} // namespace

constexpr int FxBus::COMB_LEN[];
constexpr int FxBus::ALLPASS_LEN[];

bool FxBus::prepareDelay() { return prepare(_delayMem, DELAY_LEN); }
bool FxBus::prepareReverb() { return prepare(_reverbMem, REVERB_LEN); }

void FxBus::setDelay(float timeSamples, float feedback01) {
    float t = timeSamples * 0.5f;
    while (t > static_cast<float>(DELAY_LEN - 2)) t *= 0.5f;
    _delayTarget = (t < 1.0f) ? 1.0f : t;
    _feedback = feedback01 * 0.92f;
}

void FxBus::beginBlock() {
    if (!_delayMem.load(std::memory_order_relaxed) && !_reverbMem.load(std::memory_order_relaxed)) return;
    memset(_delayIn, 0, sizeof(_delayIn));
    memset(_reverbIn, 0, sizeof(_reverbIn));
}

void FxBus::addSend(uint8_t track, const int32_t* buf, int frames, int channels, float delaySend, float reverbSend) {
    if (track >= MAX_TRACKS || frames > MAX_HALF * 2) return;
    const float d0 = _lastDelaySend[track];
    const float r0 = _lastReverbSend[track];
    _lastDelaySend[track] = delaySend;
    _lastReverbSend[track] = reverbSend;
    if (d0 <= 0.0f && r0 <= 0.0f && delaySend <= 0.0f && reverbSend <= 0.0f) return;

    const int n = frames / 2;
    const float dStep = (delaySend - d0) / static_cast<float>(n);
    const float rStep = (reverbSend - r0) / static_cast<float>(n);
    float d = d0, r = r0;
    const float scale = 0.25f * FROM_FIXED * busMonoGain(channels);
    const int32_t* left = buf;
    const int32_t* right = buf + (channels - 1) * frames; // Same block when mono
    for (int i = 0; i < n; ++i) {
        // Averaging each pair of frames (L+R) is both the mono downmix and the half-rate low-pass
        const float x = (static_cast<float>(left[2 * i]) + static_cast<float>(left[2 * i + 1]) +
                         static_cast<float>(right[2 * i]) + static_cast<float>(right[2 * i + 1])) *
                        scale;
        d += dStep; // Ramped, so moving a send never clicks
        r += rStep;
        _delayIn[i] += x * d;
        _reverbIn[i] += x * r;
    }
}

void FxBus::renderDelay(int16_t* mem, int n) {
    bool silent = true;
    for (int i = 0; i < n && silent; ++i) silent = (_delayIn[i] == 0.0f);
    if (silent && _delayQuiet >= DELAY_LEN) {
        _delayTime = _delayTarget;
        return;
    }

    for (int i = 0; i < n; ++i) {
        const float diff = _delayTarget - _delayTime;
        _delayTime = (fabsf(diff) < 0.01f) ? _delayTarget : _delayTime + diff * 0.0008f;

        const int whole = static_cast<int>(_delayTime);
        const float frac = _delayTime - static_cast<float>(whole);
        int a = _delayPos - whole;
        if (a < 0) a += DELAY_LEN;
        const int b = (a == 0) ? DELAY_LEN - 1 : a - 1;
        const float y = (static_cast<float>(mem[a]) * (1.0f - frac) + static_cast<float>(mem[b]) * frac) * FROM_MEM;

        _delayLp += (y - _delayLp) * 0.55f; // Repeats get darker
        const int16_t w = toMem(_delayIn[i] + _delayLp * _feedback);
        mem[_delayPos] = w;
        _delayQuiet = (w == 0) ? _delayQuiet + 1 : 0;
        if (++_delayPos >= DELAY_LEN) _delayPos = 0;
        _wet[i] += y;
    }
    _delayLp = flushTiny(_delayLp);
    if (_delayQuiet > DELAY_LEN) _delayQuiet = DELAY_LEN;
}

void FxBus::renderReverb(int16_t* mem, int n) {
    bool silent = true;
    for (int i = 0; i < n && silent; ++i) silent = (_reverbIn[i] == 0.0f);
    if (silent && _reverbQuiet >= REVERB_LEN) return;

    const float feedback = 0.70f + 0.27f * _reverbSize;
    float out[MAX_HALF] = {};
    bool wroteSignal = false;

    int16_t* line = mem;
    for (int c = 0; c < COMBS; ++c) {
        const int len = COMB_LEN[c];
        int pos = _combPos[c];
        float lp = _combLp[c];
        for (int i = 0; i < n; ++i) {
            const float y = static_cast<float>(line[pos]) * FROM_MEM;
            lp += (y - lp) * 0.7f;
            const int16_t w = toMem(_reverbIn[i] * 0.35f + lp * feedback);
            line[pos] = w;
            wroteSignal |= (w != 0);
            if (++pos >= len) pos = 0;
            out[i] += y;
        }
        _combPos[c] = pos;
        _combLp[c] = flushTiny(lp);
        line += len;
    }
    for (int a = 0; a < ALLPASSES; ++a) {
        const int len = ALLPASS_LEN[a];
        int pos = _allpassPos[a];
        for (int i = 0; i < n; ++i) {
            const float y = static_cast<float>(line[pos]) * FROM_MEM;
            const float v = out[i] + y * 0.5f;
            const int16_t w = toMem(v);
            line[pos] = w;
            wroteSignal |= (w != 0);
            out[i] = y - v * 0.5f;
            if (++pos >= len) pos = 0;
        }
        _allpassPos[a] = pos;
        line += len;
    }
    for (int i = 0; i < n; ++i) _wet[i] += out[i] * 0.5f;
    _reverbQuiet = wroteSignal ? 0 : ((_reverbQuiet < REVERB_LEN) ? _reverbQuiet + n : REVERB_LEN);
}

void FxBus::render(int32_t* buf, int frames, int channels) {
    if (frames > MAX_HALF * 2) return;
    const int n = frames / 2;
    memset(_wet, 0, sizeof(_wet));
    int16_t* delayMem = _delayMem.load(std::memory_order_acquire);
    int16_t* reverbMem = _reverbMem.load(std::memory_order_acquire);
    if (delayMem) renderDelay(delayMem, n);
    if (reverbMem) renderReverb(reverbMem, n);
    if (!delayMem && !reverbMem) return;

    // Back to full rate with linear interpolation, same signal on every channel
    const float scale = TO_FIXED / busMonoGain(channels);
    float prev = _lastWet;
    for (int i = 0; i < n; ++i) {
        const float cur = _wet[i];
        const int32_t mid = static_cast<int32_t>((prev + cur) * (0.5f * scale));
        const int32_t end = static_cast<int32_t>(cur * scale);
        for (int32_t* out = buf; out < buf + channels * frames; out += frames) {
            out[2 * i] += mid;
            out[2 * i + 1] += end;
        }
        prev = cur;
    }
    _lastWet = prev;
}

void FxBus::clear() {
    if (int16_t* mem = _delayMem.load(std::memory_order_acquire)) memset(mem, 0, DELAY_LEN * sizeof(int16_t));
    if (int16_t* mem = _reverbMem.load(std::memory_order_acquire)) memset(mem, 0, REVERB_LEN * sizeof(int16_t));
    memset(_combLp, 0, sizeof(_combLp));
    _delayLp = 0.0f;
    _delayQuiet = DELAY_LEN;
    _reverbQuiet = REVERB_LEN;
}

} // namespace pond
