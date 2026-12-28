/**
 * @file native_engines.cpp
 * @brief ANALOG and ADDITIVE voices (see `native_engines.h`).
 *
 * AMY renders on both cores: a voice is only touched by the core that renders its oscillator, and
 * `configure()` / note events run on the audio thread while no rendering is in progress.
 */

#include "native_engines.h"
#include "platform_hal.h"

extern "C" {
#include "amy.h"
}

#include <atomic>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace pond {
namespace native {

namespace {

constexpr int BLOCK = AMY_BLOCK_SIZE;
constexpr float TO_FIXED = 8388608.0f; // float -> AMY's 8.23 samples
constexpr float PHASE_TO_FLOAT = 1.0f / 4294967296.0f;
constexpr uint32_t HEAP_RESERVE = 12 * 1024;

constexpr int TABLE = 256;
constexpr int HALF = TABLE / 2;
constexpr int BUILD_PER_BLOCK = 4;                          // Harmonics added to the next table per block
constexpr int FRAME_BLOCKS = HARMONICS / BUILD_PER_BLOCK;   // 12 blocks: a new spectrum every 35 ms

/** @brief Wavetables of one additive voice: it fades `from` -> `to` while `next` is being drawn. */
struct Tables {
    int16_t wave[3][TABLE + 1];
    int16_t level[HARMONICS];
};

struct Voice {
    uint16_t osc = UINT16_MAX;
    uint32_t phase1 = 0, phase2 = 0, phaseSub = 0;
    uint32_t noise = 0x1234567U;
    float shape = 0.0f, width = 0.5f, sub = 0.0f, noiseLevel = 0.0f; // Values reached last block
    Tables* tables = nullptr;
    uint8_t from = 0, to = 0, next = 1;
    uint8_t frame = 0;
    bool jump = false;      ///< First block of a retriggered note: cross-fade to it in one block
    int harmonics = HARMONICS;
    float age = 0.0f;
};

struct Track {
    EngineType engine = ENGINE_JUNO;
    const float* params = nullptr;
    uint8_t voices = 0;
};

constexpr int MAX_VOICES = 4;
Voice gVoices[NUM_MELODIC_TRACKS][MAX_VOICES];
Track gTracks[NUM_MELODIC_TRACKS];
std::atomic<bool> gLowRam{false}; ///< A note stayed silent for lack of RAM
int16_t gSine[TABLE];
float gLog2[HARMONICS];

/** @brief 2^x within 0.3%, much cheaper than `exp2f()` on the ESP32-S3. */
inline float fastExp2(float x) {
    if (x < -30.0f) return 0.0f;
    const int whole = static_cast<int>(floorf(x));
    const float f = x - static_cast<float>(whole);
    union { uint32_t i; float f; } scale;
    scale.i = static_cast<uint32_t>(whole + 127) << 23;
    return scale.f * (1.0f + f * (0.6565f + f * 0.3435f));
}

/** @brief sin(2*pi*x) within 0.1%. */
inline float fastSin(float x) {
    x -= floorf(x);
    x = 2.0f * x - 1.0f; // -1..1, result inverted
    const float y = 4.0f * x * (1.0f - fabsf(x));
    return -(0.225f * (y * fabsf(y) - y) + y);
}

inline float saw(uint32_t phase, float dt, float invDt) {
    const float t = static_cast<float>(phase) * PHASE_TO_FLOAT;
    float v = 2.0f * t - 1.0f;
    if (t < dt) { // PolyBLEP: rounds the jump so high notes don't alias
        const float x = t * invDt;
        v -= x + x - x * x - 1.0f;
    } else if (t > 1.0f - dt) {
        const float x = (t - 1.0f) * invDt;
        v -= x * x + x + x + 1.0f;
    }
    return v;
}

/** @brief How much of each basic wave a SHAPE position contains. */
struct Mix { float sine, tri, saw, pulse; };

/** @brief sine -> triangle -> saw -> pulse, cross-faded. `pulse` subtracts a second saw from the first. */
inline Mix mixOf(float shape) {
    if (shape < SHAPE_TRIANGLE) {
        const float t = shape / SHAPE_TRIANGLE;
        return {1.0f - t, t, 0.0f, 0.0f};
    }
    if (shape < SHAPE_SAW) {
        const float t = (shape - SHAPE_TRIANGLE) / (SHAPE_SAW - SHAPE_TRIANGLE);
        return {0.0f, 1.0f - t, t, 0.0f};
    }
    return {0.0f, 0.0f, 1.0f, (shape - SHAPE_SAW) / (1.0f - SHAPE_SAW)};
}

constexpr float SOFT_GAIN = 1.4f; // Sine and triangle have few harmonics: keep them as loud as the saw

/** @brief Sine + triangle part, in phase with the saw's fundamental. `t` = cycles, 0..1. */
inline float softWave(const Mix& m, float t) {
    float v = 0.0f;
    if (m.sine > 0.0f) v -= m.sine * fastSin(t);
    if (m.tri > 0.0f) {
        float u = t + 0.25f;
        if (u >= 1.0f) u -= 1.0f;
        v += m.tri * (4.0f * fabsf(u - 0.5f) - 1.0f);
    }
    return v * SOFT_GAIN;
}

inline float detuneRatio(float knob) { return 1.0f + knob * knob * 0.03f; } // Up to ~51 cents

inline float widthOf(float knob) { return 0.5f - 0.45f * knob; }

Voice* findVoice(uint16_t osc) {
    if (osc >= AMY_OSCS || !synth[osc] || synth[osc]->bus >= NUM_MELODIC_TRACKS) return nullptr;
    const uint8_t t = static_cast<uint8_t>(synth[osc]->bus);
    for (int i = 0; i < gTracks[t].voices; ++i) if (gVoices[t][i].osc == osc) return &gVoices[t][i];
    return nullptr;
}

/** @brief Adds harmonics `[first, last)` to a table. Sine partials are odd: only half is computed. */
void addHarmonics(int16_t* wave, const int16_t* level, int first, int last) {
    for (int h = first; h < last; ++h) {
        const int32_t a = level[h];
        if (a == 0) continue;
        const uint32_t step = static_cast<uint32_t>(h + 1);
        uint32_t idx = 0;
        for (int i = 0; i <= HALF; ++i) {
            wave[i] = static_cast<int16_t>(wave[i] + ((a * gSine[idx & (TABLE - 1)]) >> 15));
            idx += step;
        }
    }
}

void mirror(int16_t* wave) {
    for (int i = 1; i < HALF; ++i) wave[TABLE - i] = static_cast<int16_t>(-wave[i]);
    wave[TABLE] = wave[0];
}

void startFrame(Voice& v, const float* params, float age) {
    float level[HARMONICS];
    additiveSpectrum(params, age, v.harmonics, level);
    for (int h = 0; h < HARMONICS; ++h) {
        v.tables->level[h] = (h < v.harmonics) ? static_cast<int16_t>(level[h] * 30000.0f) : 0;
    }
    memset(v.tables->wave[v.next], 0, sizeof(v.tables->wave[0]));
}

SAMPLE renderAdditive(Voice& v, const Track& tr, SAMPLE* buf, uint32_t step, float amp, float ampStep) {
    if (!v.tables) return 0;
    const int16_t* a = v.tables->wave[v.from];
    const int16_t* b = v.tables->wave[v.to];
    float mix = v.jump ? 0.0f : static_cast<float>(v.frame) / FRAME_BLOCKS;
    const float mixStep = (v.jump ? 1.0f : 1.0f / FRAME_BLOCKS) / BLOCK;
    constexpr float SCALE = 1.8f * TO_FIXED / 32768.0f; // Matches the loudness of the Juno patches
    constexpr float FRAC = 1.0f / 16777216.0f;
    SAMPLE peak = 0;
    uint32_t phase = v.phase1;
    for (int i = 0; i < BLOCK; ++i) {
        const uint32_t idx = phase >> 24;
        const float frac = static_cast<float>(phase & 0xFFFFFFU) * FRAC;
        const float va = static_cast<float>(a[idx]) + static_cast<float>(a[idx + 1] - a[idx]) * frac;
        const float vb = static_cast<float>(b[idx]) + static_cast<float>(b[idx + 1] - b[idx]) * frac;
        const SAMPLE s = static_cast<SAMPLE>((va + (vb - va) * mix) * amp * SCALE);
        buf[i] = s;
        if (s > peak) peak = s;
        else if (-s > peak) peak = -s;
        phase += step;
        amp += ampStep;
        mix += mixStep;
    }
    v.phase1 = phase;
    v.age += static_cast<float>(BLOCK) / AMY_SAMPLE_RATE;

    if (v.jump) {
        v.jump = false;
        v.next = v.from;
        v.from = v.to;
        v.frame = 0;
        startFrame(v, tr.params, v.age);
        return peak;
    }
    addHarmonics(v.tables->wave[v.next], v.tables->level, v.frame * BUILD_PER_BLOCK, (v.frame + 1) * BUILD_PER_BLOCK);
    if (++v.frame >= FRAME_BLOCKS) {
        mirror(v.tables->wave[v.next]);
        const uint8_t spare = v.from;
        v.from = v.to;
        v.to = v.next;
        v.next = (spare == v.from) ? static_cast<uint8_t>(3 - v.from - v.to) : spare;
        v.frame = 0;
        startFrame(v, tr.params, v.age);
    }
    return peak;
}

SAMPLE renderAnalog(Voice& v, const Track& tr, SAMPLE* buf, float freq, uint32_t step, float amp, float ampStep) {
    const float* p = tr.params;
    constexpr float INV = 1.0f / BLOCK;
    constexpr float FRAC = 1.0f / 16777216.0f;
    Mix mix = mixOf(v.shape);
    const Mix end = mixOf(p[0]);
    const Mix inc = {(end.sine - mix.sine) * INV, (end.tri - mix.tri) * INV,
                     (end.saw - mix.saw) * INV, (end.pulse - mix.pulse) * INV};
    const float subStep = (p[3] - v.sub) * INV;
    const float noiseStep = (p[4] * p[4] - v.noiseLevel) * INV;
    v.width += (widthOf(p[1]) - v.width) * 0.25f;
    const uint32_t offset = static_cast<uint32_t>(v.width * 4294967296.0f);

    const float ratio = detuneRatio(p[2]);
    const uint32_t step2 = static_cast<uint32_t>(static_cast<float>(step) * ratio);
    const float dt = freq / AMY_SAMPLE_RATE;
    const float inv = 1.0f / dt;
    const float dt2 = dt * ratio;
    const float inv2 = 1.0f / dt2;
    const float dtSub = dt * 0.5f;
    const float invSub = inv * 2.0f;
    const bool soft = mix.sine + mix.tri + end.sine + end.tri > 0.001f;
    const bool hard = mix.saw + end.saw > 0.001f;
    const bool pulse = mix.pulse + end.pulse > 0.001f;
    const bool sub = v.sub > 0.001f || p[3] > 0.001f;

    float subLevel = v.sub, noiseLevel = v.noiseLevel;
    uint32_t noise = v.noise;
    SAMPLE peak = 0;
    for (int i = 0; i < BLOCK; ++i) {
        float x = 0.0f;
        if (hard) x += mix.saw * (saw(v.phase1, dt, inv) + saw(v.phase2, dt2, inv2));
        if (soft) x += softWave(mix, static_cast<float>(v.phase1 >> 8) * FRAC) + softWave(mix, static_cast<float>(v.phase2 >> 8) * FRAC);
        // Two saws one pulse width apart subtract into a pulse wave
        if (pulse) x -= mix.pulse * (saw(v.phase1 + offset, dt, inv) + saw(v.phase2 + offset, dt2, inv2));
        if (sub) x += subLevel * 1.4f * (saw(v.phaseSub, dtSub, invSub) - saw(v.phaseSub + 0x80000000U, dtSub, invSub));
        noise ^= noise << 13;
        noise ^= noise >> 17;
        noise ^= noise << 5;
        x += noiseLevel * 1.6f * (static_cast<float>(static_cast<int32_t>(noise)) * (1.0f / 2147483648.0f));

        const SAMPLE s = static_cast<SAMPLE>(x * amp * (0.4f * TO_FIXED));
        buf[i] = s;
        if (s > peak) peak = s;
        else if (-s > peak) peak = -s;
        v.phase1 += step;
        v.phase2 += step2;
        v.phaseSub += step >> 1;
        mix.sine += inc.sine;
        mix.tri += inc.tri;
        mix.saw += inc.saw;
        mix.pulse += inc.pulse;
        subLevel += subStep;
        noiseLevel += noiseStep;
        amp += ampStep;
    }
    v.noise = noise;
    v.shape = p[0];
    v.sub = p[3];
    v.noiseLevel = p[4] * p[4];
    return peak;
}

/**
 * @brief Gets the memory of one additive voice, if there is room for it.
 *
 * Voices get theirs one by one, and try again on their next note: while a song loads, the sounds
 * it replaces can still hold the RAM.
 */
bool prepareTables(Voice& v) {
    if (!v.tables && platform::freeHeapBytes() > sizeof(Tables) + HEAP_RESERVE) {
        v.tables = static_cast<Tables*>(calloc(1, sizeof(Tables)));
    }
    return v.tables != nullptr;
}

// ---- AMY callbacks -----------------------------------------------------------

void onInit() {}
void onDeinit() {}
void onModTrigger(uint16_t) {}
SAMPLE onComputeMod(uint16_t) { return 0; }

void onNoteOn(uint16_t osc, float freq) {
    if (osc >= AMY_OSCS || !synth[osc] || synth[osc]->bus >= NUM_MELODIC_TRACKS) return;
    const uint8_t t = static_cast<uint8_t>(synth[osc]->bus);
    const Track& tr = gTracks[t];
    Voice* v = findVoice(osc);
    for (int i = 0; !v && i < tr.voices; ++i) {
        if (gVoices[t][i].osc == UINT16_MAX) {
            v = &gVoices[t][i];
            v->osc = osc;
        }
    }
    if (!v || !tr.params) return;
    const bool sounding = synth[osc]->status == SYNTH_AUDIBLE && msynth[osc]->last_amp > 0.0f;
    v->age = 0.0f;
    if (tr.engine == ENGINE_ANALOG) {
        if (!sounding) {
            v->phase1 = 0;
            v->phase2 = v->noise; // Free-running second oscillator: every note starts a bit different
            v->phaseSub = 0;
            v->shape = tr.params[0];
            v->width = widthOf(tr.params[1]);
            v->sub = tr.params[3];
            v->noiseLevel = tr.params[4] * tr.params[4];
        }
        return;
    }
    if (!prepareTables(*v)) {
        gLowRam.store(true, std::memory_order_relaxed);
        return;
    }
    int harmonics = static_cast<int>(18000.0f / (freq > 20.0f ? freq : 20.0f));
    v->harmonics = (harmonics < 1) ? 1 : (harmonics > HARMONICS ? HARMONICS : harmonics);
    startFrame(*v, tr.params, 0.0f);
    addHarmonics(v->tables->wave[v->next], v->tables->level, 0, v->harmonics);
    mirror(v->tables->wave[v->next]);
    // Fade from the table heard most, so stealing a sounding voice doesn't click
    v->from = sounding ? v->to : v->next;
    v->to = v->next;
    if (!sounding) {
        v->phase1 = 0;
        v->from = static_cast<uint8_t>((v->to + 1) % 3);
        memcpy(v->tables->wave[v->from], v->tables->wave[v->to], sizeof(v->tables->wave[0]));
    }
    v->jump = true;
}

void onNoteOff(uint16_t osc) {
    // AMY leaves the release of custom oscillators to us: start the envelope's release segment
    if (osc >= AMY_OSCS || !synth[osc]) return;
    synth[osc]->note_on_clock = UINT32_MAX;
    if (synth[osc]->note_off_clock == UINT32_MAX) synth[osc]->note_off_clock = amy_global.total_samples;
}

SAMPLE onRender(SAMPLE* buf, uint16_t osc) {
    const float amp0 = msynth[osc]->last_amp;
    const float amp1 = msynth[osc]->amp;
    msynth[osc]->last_amp = amp1;
    Voice* v = findVoice(osc);
    if (!v || (amp0 <= 0.0f && amp1 <= 0.0f)) return 0;
    const Track& tr = gTracks[synth[osc]->bus];
    if (!tr.params) return 0;

    float freq = freq_of_logfreq(msynth[osc]->logfreq);
    if (freq < 5.0f) freq = 5.0f;
    if (freq > 16000.0f) freq = 16000.0f;
    const uint32_t step = static_cast<uint32_t>(freq * (4294967296.0f / AMY_SAMPLE_RATE));
    const float ampStep = (amp1 - amp0) / BLOCK;
    return (tr.engine == ENGINE_ANALOG) ? renderAnalog(*v, tr, buf, freq, step, amp0, ampStep)
                                        : renderAdditive(*v, tr, buf, step, amp0, ampStep);
}

struct custom_oscillator gOscillator = {
    onInit, onDeinit, onNoteOn, onNoteOff, onModTrigger, onRender, onComputeMod
};

void initLogs() {
    if (gLog2[1] != 0.0f) return;
    for (int h = 0; h < HARMONICS; ++h) gLog2[h] = log2f(static_cast<float>(h + 1));
}

} // namespace

custom_oscillator* oscillator() {
    for (int i = 0; i < TABLE; ++i) {
        gSine[i] = static_cast<int16_t>(lrintf(32767.0f * sinf(6.2831853f * static_cast<float>(i) / TABLE)));
    }
    initLogs();
    return &gOscillator;
}

void configure(uint8_t track, EngineType engine, uint8_t voices, const float* params) {
    if (track >= NUM_MELODIC_TRACKS) return;
    Track& tr = gTracks[track];
    if (voices > MAX_VOICES) voices = MAX_VOICES;

    tr.engine = engine;
    tr.voices = isNativeEngine(engine) ? voices : 0;
    tr.params = params;
    for (int i = 0; i < MAX_VOICES; ++i) {
        const uint32_t seed = 0x9E3779B9U * static_cast<uint32_t>(track * MAX_VOICES + i + 1);
        Voice& v = gVoices[track][i];
        Tables* const tables = v.tables;
        v = Voice{};
        v.noise = seed;
        v.tables = tables;
        if (engine == ENGINE_ADDITIVE && i < voices) {
            prepareTables(v);
        } else {
            free(v.tables);
            v.tables = nullptr;
        }
    }
}

bool takeLowRam() { return gLowRam.exchange(false, std::memory_order_relaxed); }

float analogWave(const float* p, float phase, float drift) {
    auto ramp = [](float x) { return 2.0f * (x - floorf(x)) - 1.0f; };
    const float w = widthOf(p[1]);
    auto unit = [](float x) { return x - floorf(x); };
    const Mix m = mixOf(p[0]);
    float v = m.saw * (ramp(phase) + ramp(phase + drift)) - m.pulse * (ramp(phase + w) + ramp(phase + drift + w));
    v += softWave(m, unit(phase)) + softWave(m, unit(phase + drift));
    v += p[3] * 1.4f * (ramp(phase * 0.5f) - ramp(phase * 0.5f + 0.5f));
    return v * 0.3f;
}

float moveRate(float speed) { return 0.05f * fastExp2(speed * 7.0f); }

void additiveSpectrum(const float* p, float age, int count, float* out) {
    initLogs();
    const float bright = p[0], even = p[1], peak = p[2], damp = p[3], move = p[4], speed = p[5];
    const float tilt = 2.6f - 2.3f * bright;
    const float center = peak * 5.0f; // In octaves above the fundamental
    const float peakGain = (peak > 0.125f ? 1.0f : peak * 8.0f) * 6.0f;
    const float fade = age * damp * damp * 4.0f;
    const float ripple = age * moveRate(speed);
    float sum = 0.0f, power = 0.0f;
    for (int h = 0; h < count; ++h) {
        const float oct = gLog2[h];
        float a = fastExp2(-tilt * oct - fade * static_cast<float>(h));
        if (h & 1) a *= even;
        if (peakGain > 0.0f) {
            const float d = oct - center;
            a *= 1.0f + peakGain * fastExp2(-6.0f * d * d);
        }
        if (move > 0.0f) a *= 1.0f + move * fastSin(oct * 0.65f - ripple);
        out[h] = a;
        sum += a;
        power += a * a;
    }
    // Loudness by power, but never above what fits when all harmonics peak together
    const float byPower = 1.9f * sqrtf(power);
    const float bySum = 0.74f * sum;
    const float norm = 1.0f / ((byPower > bySum ? byPower : bySum) + 1e-6f);
    for (int h = 0; h < count; ++h) out[h] *= norm;
}

} // namespace native
} // namespace pond
