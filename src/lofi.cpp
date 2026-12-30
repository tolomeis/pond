/**
 * @file lofi.cpp
 * @brief Dust, wobble and age on the whole mix (see `lofi.h`).
 */

#include "lofi.h"
#include "drive.h"

#include <math.h>

namespace pond {

namespace {

constexpr float SAMPLE_RATE = 44100.0f;
constexpr float TWO_PI_F = 6.2831853f;

/** @brief Part of the way a one-pole filter moves per sample, for a corner at `hz`. */
float onePole(float hz) { return 1.0f - expf(-TWO_PI_F * hz / SAMPLE_RATE); }

/** @brief 0 until `x` reaches `from`, then rises to 1 at `x` = 1. */
float above(float x, float from) { return (x <= from) ? 0.0f : (x - from) / (1.0f - from); }

/** @brief Moves `now` towards `knob`. True while either is above 0, so there is something to do. */
bool follow(float& now, float knob) {
    now = (fabsf(knob - now) < 0.002f) ? knob : now + (knob - now) * 0.15f;
    return now > 0.0f;
}

/** @brief The number after `r` in an endless, evenly spread random series (xorshift). */
inline uint32_t nextRandom(uint32_t r) {
    r ^= r << 13;
    r ^= r >> 17;
    return r ^ (r << 5);
}

void advance(float& phase, float hz, int frames) {
    phase += hz * static_cast<float>(frames) / SAMPLE_RATE;
    if (phase >= 1.0f) phase -= 1.0f;
}

} // namespace

float Lofi::nextDelay(int frames) {
    // Reading the sound with a changing delay bends its pitch. Two slow waves that never line up feel like a warped
    // record (0.55 Hz is one turn at 33 rpm), a small fast one like a tired tape motor. About +/-50 cents at 100%.
    advance(_wowPhase, 0.55f, frames);
    advance(_driftPhase, 1.31f, frames);
    advance(_flutterPhase, 6.3f, frames);
    const float slow = 0.5f + 0.3f * sinf(TWO_PI_F * _wowPhase) + 0.19f * sinf(TWO_PI_F * _driftPhase);
    const float fast = 0.01f * sinf(TWO_PI_F * _flutterPhase);
    return _now.wobble * MAX_DELAY * (slow + fast);
}

void Lofi::AgeSetting::update(float position) {
    if (position == knob) return;
    knob = position;
    // A cassette in the first half of the knob, then an old sampler, then a broken radio
    gain = 1.0f + 3.0f * knob;
    makeup = driveMakeup(gain);
    holdStep = 1.0f / (1.0f + 4.5f * above(knob, 0.4f));     // 44.1 kHz down to 8 kHz
    const float crush = above(knob, 0.3f);
    grid = crush * crush * (1.0f / 64.0f);                   // 16 bits down to 7
    if (grid < 1.0f / 32768.0f) grid = 0.0f;                 // Finer than 16 bits: nothing to do
    perGrid = (grid > 0.0f) ? 1.0f / grid : 0.0f;
    low = onePole(60000.0f * powf(2600.0f / 60000.0f, knob)); // Treble left: all of it down to 2.6 kHz
    high = onePole(320.0f * knob * knob);                    // Bass removed below this
}

void Lofi::process(int16_t* samples, int frames, int channels, const Amounts& knobs, float volume) {
    const bool dusty = follow(_now.dust, knobs.dust);
    const bool wobbly = follow(_now.wobble, knobs.wobble) || _delay > 0.0f; // Off only once the delay is back to 0
    const bool old = follow(_now.age, knobs.age);
    if (volume <= 0.0f || channels > MAX_CHANNELS) return;
    if (wobbly) wobble(samples, frames, channels);
    if (old) age(samples, frames, channels, volume);
    if (dusty) dust(samples, frames, channels, volume);
}

void Lofi::wobble(int16_t* samples, int frames, int channels) {
    // The delay moves in a straight line within the block
    const float start = _delay;
    _delay = (_now.wobble > 0.0f) ? nextDelay(frames) : 0.0f;
    const float step = (_delay - start) / static_cast<float>(frames);

    for (int c = 0; c < channels; ++c) {
        int16_t* const line = _line[c];
        int pos = _linePos;
        float delay = start;
        for (int16_t *p = samples + c, *end = samples + frames * channels; p < end; p += channels) {
            line[pos] = *p;
            delay += step;
            const int whole = static_cast<int>(delay);
            const float part = delay - static_cast<float>(whole);
            const float a = static_cast<float>(line[(pos - whole) & (LINE - 1)]);
            const float b = static_cast<float>(line[(pos - whole - 1) & (LINE - 1)]);
            *p = static_cast<int16_t>(a + (b - a) * part);
            pos = (pos + 1) & (LINE - 1);
        }
    }
    _linePos = (_linePos + frames) & (LINE - 1);
}

void Lofi::age(int16_t* samples, int frames, int channels, float volume) {
    _age.update(_now.age);
    const AgeSetting s = _age; // A copy on the stack lets the compiler keep it in registers
    const float toSample = 32767.0f * volume;
    const float toUnit = 1.0f / toSample; // Sound -> -1..1 as if the volume were 1
    const float clean = 1.0f - s.knob;
    const float dirty = s.knob * s.makeup;
    constexpr int OFFSET = 1 << 17; // Makes the number positive, so that the quick conversion to int rounds the right way

    const float startPhase = _holdPhase;
    for (int c = 0; c < channels; ++c) {
        float phase = startPhase;
        float held = _held[c], low1 = _low1[c], low2 = _low2[c], bass = _bass[c];
        for (int16_t *p = samples + c, *end = samples + frames * channels; p < end; p += channels) {
            phase += s.holdStep;
            if (phase >= 1.0f) { // Take a new sample. Until the next one, this one is repeated
                phase -= 1.0f;
                const float x = static_cast<float>(*p) * toUnit;
                held = x * clean + softClip(x * s.gain) * dirty;
                if (s.grid > 0.0f) {
                    held = static_cast<float>(static_cast<int>(held * s.perGrid + (OFFSET + 0.5f)) - OFFSET) * s.grid;
                }
            }
            low1 += (held - low1) * s.low;
            low2 += (low1 - low2) * s.low;
            bass += (low2 - bass) * s.high;
            const float y = (low2 - bass) * toSample;
            *p = static_cast<int16_t>(y > 32767.0f ? 32767.0f : (y < -32767.0f ? -32767.0f : y));
        }
        _held[c] = held;
        _low1[c] = low1;
        _low2[c] = low2;
        _bass[c] = bass;
        _holdPhase = phase;
    }
}

void Lofi::dust(int16_t* samples, int frames, int channels, float volume) {
    // More dust is both louder and busier
    const float level = 0.3f * _now.dust * _now.dust * 32767.0f * volume;
    const float hissLevel = 0.035f * level * (1.0f / 2147483648.0f);
    const float clicksPerSecond = 3.0f + 27.0f * _now.dust;
    const uint32_t clickChance = static_cast<uint32_t>(clicksPerSecond * (16777216.0f / SAMPLE_RATE)); // Of 2^24

    uint32_t random = _random;
    float hiss = _hiss, click = _click;
    for (int16_t *p = samples, *end = samples + frames * channels; p < end; p += channels) {
        random = nextRandom(random);
        hiss += (static_cast<float>(static_cast<int32_t>(random)) - hiss) * 0.4f;
        if ((random & 0xFFFFFFU) < clickChance) {
            // Many small ticks and a few big pops, each one a bit duller or sharper than the others
            random = nextRandom(random);
            const float size = static_cast<float>(random & 0xFFFFU) * (1.0f / 65536.0f);
            const float height = 0.1f + 0.9f * size * size * size * size;
            click = (random & 0x10000U) ? height : -height;
            _clickDecay = 0.5f + 0.45f * static_cast<float>(random >> 24) * (1.0f / 256.0f);
        }
        const float noise = hiss * hissLevel + click * level;
        click *= _clickDecay;
        for (int c = 0; c < channels; ++c) { // The same on every channel
            const float x = static_cast<float>(p[c]) + noise;
            p[c] = static_cast<int16_t>(x > 32767.0f ? 32767.0f : (x < -32767.0f ? -32767.0f : x));
        }
    }
    _random = random;
    _hiss = hiss;
    _click = (fabsf(click) < 1e-4f) ? 0.0f : click;
}

} // namespace pond
