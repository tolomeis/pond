/**
 * @file params.cpp
 * @brief The parameter table (lives in Flash) and its clamp/format helpers.
 */

#include "params.h"
#include "daw_types.h"

#include <math.h>
#include <stdio.h>

namespace pond {

namespace {

const char* const LFO_RATE_LABELS[LFO_RATE_COUNT] = {
    "8BAR", "4BAR", "2BAR", "1BAR", "1/2", "1/4", "1/8", "1/8T", "1/16", "1/32"
};
const char* const LFO_SHAPE_LABELS[LFO_SHAPE_COUNT] = {"SIN", "TRI", "SAW", "SQR", "RND"};
const char* const LFO_DEST_LABELS[LFO_DEST_COUNT] = {"CUT", "RES", "VOL", "DLY", "REV"};
const char* const DELAY_TIME_LABELS[DELAY_TIME_COUNT] = {"1/16", "1/8T", "1/8", "1/8D", "1/4"};

// Order must match `ParamId`
const ParamDef TRACK_DEFS[] = {
    {"VOL",   0.85f, 0.05f, 0, PF_LEVEL | PF_MOD,                 FMT_PERCENT,  nullptr},
    {"CUT",   0.65f, 0.05f, 0, PF_FILTER | PF_MELODIC | PF_MOD,   FMT_HZ,       nullptr},
    {"RES",   0.0f,  0.08f, 0, PF_FILTER | PF_MELODIC | PF_MOD,   FMT_Q,        nullptr},
    {"FLT",   static_cast<float>(FLT_LPF24), 1.0f, FLT_COUNT, PF_FILTER | PF_MELODIC, FMT_ENUM, FILTER_SHORT_NAMES},
    {"ATK",   0.08f, 0.06f, 0, PF_ADSR | PF_MELODIC | PF_MOD,     FMT_ATTACK,   nullptr},
    {"DEC",   0.35f, 0.06f, 0, PF_ADSR | PF_MELODIC | PF_MOD,     FMT_ENV_TIME, nullptr},
    {"SUS",   0.70f, 0.06f, 0, PF_ADSR | PF_MELODIC | PF_MOD,     FMT_PERCENT,  nullptr},
    {"REL",   0.25f, 0.06f, 0, PF_ADSR | PF_MELODIC | PF_MOD,     FMT_ENV_TIME, nullptr},
    {"RATE",  3.0f,  1.0f,  LFO_RATE_COUNT,  PF_LFO,              FMT_ENUM,     LFO_RATE_LABELS},
    {"DEPTH", 0.0f,  0.05f, 0, PF_LFO,                            FMT_PERCENT,  nullptr},
    {"SHAPE", 0.0f,  1.0f,  LFO_SHAPE_COUNT, PF_LFO,              FMT_ENUM,     LFO_SHAPE_LABELS},
    {"DEST",  0.0f,  1.0f,  LFO_DEST_COUNT,  PF_LFO,              FMT_ENUM,     LFO_DEST_LABELS},
    {"DELAY", 0.0f,  0.05f, 0, PF_FX | PF_MOD,                    FMT_PERCENT,  nullptr},
    {"REVERB",0.0f,  0.05f, 0, PF_FX | PF_MOD,                    FMT_PERCENT,  nullptr},
};
static_assert(sizeof(TRACK_DEFS) / sizeof(TRACK_DEFS[0]) == TRACK_PARAM_COUNT, "one row per track ParamId");

const ParamDef GLOBAL_DEFS[] = {
    {"TIME",  3.0f,  1.0f,  DELAY_TIME_COUNT, PF_FX,              FMT_ENUM,     DELAY_TIME_LABELS},
    {"FDBK",  0.45f, 0.05f, 0, PF_FX,                             FMT_PERCENT,  nullptr},
    {"SIZE",  0.60f, 0.05f, 0, PF_FX,                             FMT_PERCENT,  nullptr},
};
static_assert(sizeof(GLOBAL_DEFS) / sizeof(GLOBAL_DEFS[0]) == GLOBAL_PARAM_COUNT, "one row per global ParamId");

} // namespace

extern const float LFO_RATE_BEATS[LFO_RATE_COUNT] = {
    32.0f, 16.0f, 8.0f, 4.0f, 2.0f, 1.0f, 0.5f, 1.0f / 3.0f, 0.25f, 0.125f
};
extern const ParamId LFO_DEST_PARAM[LFO_DEST_COUNT] = {
    P_CUTOFF, P_RESONANCE, P_VOLUME, P_DELAY_SEND, P_REVERB_SEND
};
extern const float DELAY_TIME_BEATS[DELAY_TIME_COUNT] = {0.25f, 1.0f / 3.0f, 0.5f, 0.75f, 1.0f};

const ParamDef& paramDef(uint8_t id) {
    return isGlobalParam(id) ? GLOBAL_DEFS[id - P_GLOBAL_FIRST]
                             : TRACK_DEFS[isTrackParam(id) ? id : 0];
}

float clampParam(uint8_t id, float v) {
    const ParamDef& d = paramDef(id);
    if (isnan(v)) return d.def;
    const float hi = d.options ? static_cast<float>(d.options - 1) : 1.0f;
    if (v < 0.0f) v = 0.0f;
    if (v > hi) v = hi;
    return d.options ? floorf(v + 0.5f) : v;
}

float paramNorm(uint8_t id, float v) {
    const ParamDef& d = paramDef(id);
    return (d.options > 1) ? v / static_cast<float>(d.options - 1) : v;
}

void formatParam(uint8_t id, float v, char* out, size_t outLen) {
    const ParamDef& d = paramDef(id);
    switch (d.format) {
        case FMT_HZ: {
            const float hz = cutoffNormToHz(v);
            if (hz >= 1000.0f) snprintf(out, outLen, "%.1fk", static_cast<double>(hz / 1000.0f));
            else snprintf(out, outLen, "%dHz", static_cast<int>(hz + 0.5f));
            break;
        }
        case FMT_Q:
            snprintf(out, outLen, "Q%.1f", static_cast<double>(resonanceNormToQ(v)));
            break;
        case FMT_ATTACK:
        case FMT_ENV_TIME: {
            const uint32_t ms = (d.format == FMT_ATTACK) ? envAttackNormToMs(v) : envTimeNormToMs(v);
            if (ms >= 1000U) snprintf(out, outLen, "%.1fs", static_cast<double>(ms) / 1000.0);
            else snprintf(out, outLen, "%lum", static_cast<unsigned long>(ms));
            break;
        }
        case FMT_ENUM:
            snprintf(out, outLen, "%s", d.labels[static_cast<int>(clampParam(id, v))]);
            break;
        case FMT_PERCENT:
        default:
            snprintf(out, outLen, "%d%%", static_cast<int>(v * 100.0f + 0.5f));
            break;
    }
}

float lfoWave(uint8_t shape, float phase, float randomValue) {
    switch (shape) {
        case LFO_TRIANGLE: return (phase < 0.25f) ? 4.0f * phase
                                : (phase < 0.75f) ? 2.0f - 4.0f * phase
                                                  : 4.0f * phase - 4.0f;
        case LFO_SAW:      return 1.0f - 2.0f * phase; // Falls each cycle: plucky filter hits on the beat
        case LFO_SQUARE:   return (phase < 0.5f) ? 1.0f : -1.0f;
        case LFO_RANDOM:   return randomValue;
        case LFO_SINE:
        default:           return sinf(phase * 6.2831853f);
    }
}

} // namespace pond
