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
const char* const LFO_DEST_LABELS[LFO_DEST_COUNT] = {"CUT", "RES", "VOL", "DLY", "REV", "OSC1", "OSC2"};
const char* const VOICES_LABELS[2] = {"POLY", "MONO"};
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
    {"DEPTH", 0.0f,  0.05f, 0, PF_LFO | PF_MOD,                   FMT_PERCENT,  nullptr},
    {"SHAPE", 0.0f,  1.0f,  LFO_SHAPE_COUNT, PF_LFO,              FMT_ENUM,     LFO_SHAPE_LABELS},
    {"DEST",  0.0f,  1.0f,  LFO_DEST_COUNT,  PF_LFO,              FMT_ENUM,     LFO_DEST_LABELS},
    {"DELAY", 0.0f,  0.05f, 0, PF_FX | PF_MOD,                    FMT_PERCENT,  nullptr},
    {"REVERB",0.0f,  0.05f, 0, PF_FX | PF_MOD,                    FMT_PERCENT,  nullptr},
    {"OSC1",  0.0f,  0.05f, 0, PF_OSC | PF_MELODIC | PF_MOD,      FMT_PERCENT,  nullptr},
    {"OSC2",  0.0f,  0.05f, 0, PF_OSC | PF_MELODIC | PF_MOD,      FMT_PERCENT,  nullptr},
    {"OSC3",  0.0f,  0.05f, 0, PF_OSC | PF_MELODIC | PF_MOD,      FMT_PERCENT,  nullptr},
    {"OSC4",  0.0f,  0.05f, 0, PF_OSC | PF_MELODIC | PF_MOD,      FMT_PERCENT,  nullptr},
    {"OSC5",  0.0f,  0.05f, 0, PF_OSC | PF_MELODIC | PF_MOD,      FMT_PERCENT,  nullptr},
    {"OSC6",  0.0f,  0.05f, 0, PF_OSC | PF_MELODIC | PF_MOD,      FMT_PERCENT,  nullptr},
    {"VOICE", 0.0f,  1.0f,  2, PF_MELODIC,                        FMT_ENUM,     VOICES_LABELS},
    {"DRIVE", 0.0f,  0.05f, 0, PF_FX | PF_MOD,                    FMT_PERCENT,  nullptr},
    {"DUCK",  0.0f,  0.05f, 0, PF_FX | PF_MELODIC | PF_MOD,       FMT_PERCENT,  nullptr},
};
static_assert(sizeof(TRACK_DEFS) / sizeof(TRACK_DEFS[0]) == TRACK_PARAM_COUNT, "one row per track ParamId");

const ParamDef GLOBAL_DEFS[] = {
    {"TIME",  3.0f,  1.0f,  DELAY_TIME_COUNT, PF_FX,              FMT_ENUM,     DELAY_TIME_LABELS},
    {"FDBK",  0.45f, 0.05f, 0, PF_FX,                             FMT_PERCENT,  nullptr},
    {"SIZE",  0.60f, 0.05f, 0, PF_FX,                             FMT_PERCENT,  nullptr},
    {"DUST",  0.0f,  0.05f, 0, PF_FX | PF_MOD,                    FMT_PERCENT,  nullptr},
    {"WOBBLE",0.0f,  0.05f, 0, PF_FX | PF_MOD,                    FMT_PERCENT,  nullptr},
    {"AGE",   0.0f,  0.05f, 0, PF_FX | PF_MOD,                    FMT_PERCENT,  nullptr},
};
static_assert(sizeof(GLOBAL_DEFS) / sizeof(GLOBAL_DEFS[0]) == GLOBAL_PARAM_COUNT, "one row per global ParamId");

const char* const ANALOG_KNOBS[6] = {"SHAPE", "WIDTH", "DETUN", "SUB", "NOISE", "FENV"};
const char* const ADDITIVE_KNOBS[6] = {"BRITE", "EVEN", "PEAK", "DAMP", "MOVE", "SPEED"};
const char* const ANALOG_HINTS[6] = {"sin>tri>saw>pulse", "pulse width", "2nd osc detune", "octave below", "add noise", "filter envelope"};
const char* const ADDITIVE_HINTS[6] = {"high harmonics", "0=hollow 1=full", "boost harmonic", "highs fade out", "ripple amount", "ripple speed"};

struct EnginePreset {
    const char* name;
    uint8_t osc[6];       // Percent
    uint8_t filterType;
    uint8_t cutoff, resonance;
    uint8_t adsr[4];
};

const EnginePreset ANALOG_PRESETS[ENGINE_PRESET_COUNT] = {
    //              SHAPE WID DET SUB NOI FENV            CUT RES   A   D   S   R
    {"Fat Saw",    {  65,  0, 45, 25,  0, 25}, FLT_LPF24, 58, 12, {  4, 40, 75, 28}},
    {"Acid Bass",  {  65,  0,  0,  0,  0, 60}, FLT_LPF24, 28, 62, {  0, 28, 40, 12}},
    {"PWM Pad",    {100, 25, 55, 20,  0, 10}, FLT_LPF24, 52,  8, { 55, 55, 85, 55}},
    {"Square Lead",{100,  0, 30,  0,  0, 20}, FLT_LPF24, 66, 15, {  3, 35, 80, 22}},
    {"Sub Bass",   { 30,  0, 10, 85,  0, 30}, FLT_LPF24, 26, 10, {  2, 35, 80, 15}},
    {"Pluck",      { 85, 30, 35,  0,  4, 65}, FLT_LPF24, 24, 30, {  0, 32,  0, 30}},
    {"Brass",      { 70,  0, 40,  0,  0, 45}, FLT_LPF24, 36, 10, { 18, 45, 75, 25}},
    {"Wind",       {  65,  0, 60,  0, 90,  0}, FLT_BPF,   55, 45, { 65, 60, 80, 65}},
};
const EnginePreset ADDITIVE_PRESETS[ENGINE_PRESET_COUNT] = {
    //              BRI EVE PEK DMP MOV SPD              CUT RES   A   D   S   R
    {"Glass Keys", { 45,100,  0, 55,  0, 30}, FLT_NONE,  90,  0, {  0, 60, 30, 45}},
    {"Drift Pad",  { 50,100, 35,  0, 85, 25}, FLT_NONE,  90,  0, { 60, 50, 85, 62}},
    {"Organ",      { 25, 70, 40,  0, 10, 55}, FLT_NONE,  90,  0, {  4, 30,100, 10}},
    {"Hollow Reed",{ 60,  5, 25, 10, 15, 60}, FLT_NONE,  90,  0, { 15, 40, 85, 20}},
    {"Vox",        { 40, 90, 55,  0, 30, 35}, FLT_NONE,  90,  0, { 30, 45, 85, 35}},
    {"Bell",       { 80, 25, 60, 45, 20, 50}, FLT_NONE,  90,  0, {  0, 72,  0, 65}},
    {"Harmonic Bs",{ 55, 90, 20, 65,  0, 30}, FLT_NONE,  90,  0, {  0, 45, 55, 15}},
    {"Shimmer",    { 85, 60, 75, 20,100, 65}, FLT_NONE,  90,  0, { 35, 55, 70, 60}},
};

const EnginePreset* findPreset(uint8_t engine, uint8_t patch) {
    if (engine == ENGINE_ANALOG) return &ANALOG_PRESETS[patch % ENGINE_PRESET_COUNT];
    if (engine == ENGINE_ADDITIVE) return &ADDITIVE_PRESETS[patch % ENGINE_PRESET_COUNT];
    return nullptr;
}

} // namespace

const char* engineParamName(uint8_t engine, uint8_t id) {
    if (id >= P_OSC1 && id <= P_OSC6) {
        if (engine == ENGINE_ANALOG) return ANALOG_KNOBS[id - P_OSC1];
        if (engine == ENGINE_ADDITIVE) return ADDITIVE_KNOBS[id - P_OSC1];
    }
    return paramDef(id).name;
}

const char* engineParamHint(uint8_t engine, uint8_t id) {
    switch (id) {
        case P_DELAY_SEND:     return "send to delay";
        case P_REVERB_SEND:    return "send to reverb";
        case P_DRIVE:          return "distortion";
        case P_DUCK:           return "dips on every kick";
        case P_DELAY_TIME:     return "delay time";
        case P_DELAY_FEEDBACK: return "delay repeats";
        case P_REVERB_SIZE:    return "reverb room";
        case P_DUST:           return "hiss and clicks";
        case P_WOBBLE:         return "pitch drifts";
        case P_AGE:            return "tape>broken radio";
        default: break;
    }
    if (id < P_OSC1 || id > P_OSC6) return "";
    if (engine == ENGINE_ANALOG) return ANALOG_HINTS[id - P_OSC1];
    return (engine == ENGINE_ADDITIVE) ? ADDITIVE_HINTS[id - P_OSC1] : "";
}

void formatEngineParam(uint8_t engine, uint8_t id, float v, char* out, size_t outLen) {
    if (id == P_LFO_DEST && v >= LFO_DEST_FIRST_OSC) {
        snprintf(out, outLen, "%s", engineParamName(engine, LFO_DEST_PARAM[static_cast<int>(clampParam(id, v))]));
    } else if (engine == ENGINE_ANALOG && id == P_OSC1) {
        // Pure waves by name, blends as "from>to"
        const bool sine = v < 0.01f, tri = fabsf(v - SHAPE_TRIANGLE) < 0.01f, sawtooth = fabsf(v - SHAPE_SAW) < 0.01f;
        snprintf(out, outLen, "%s", sine ? "SINE" : tri ? "TRI" : sawtooth ? "SAW" : v > 0.99f ? "PULSE"
                                    : v < SHAPE_TRIANGLE ? "SI>TR" : v < SHAPE_SAW ? "TR>SA" : "SA>PU");
    } else if (engine == ENGINE_ANALOG && id == P_OSC2) {
        snprintf(out, outLen, "%d%%", static_cast<int>(50.5f - 45.0f * v)); // Real pulse width
    } else if (engine == ENGINE_ANALOG && id == P_OSC3) {
        snprintf(out, outLen, "%dct", static_cast<int>(v * v * 51.0f + 0.5f));
    } else if (engine == ENGINE_ADDITIVE && id == P_OSC3) {
        if (v <= 0.0f) snprintf(out, outLen, "OFF");
        else snprintf(out, outLen, "H%d", static_cast<int>(exp2f(v * 5.0f) + 0.5f)); // Harmonic it sits on
    } else if (engine == ENGINE_ADDITIVE && id == P_OSC6) {
        snprintf(out, outLen, "%.1fHz", static_cast<double>(0.05f * exp2f(v * 7.0f)));
    } else {
        formatParam(id, v, out, outLen);
    }
}

bool enginePresetValue(uint8_t engine, uint8_t patch, uint8_t id, float& out) {
    const EnginePreset* p = findPreset(engine, patch);
    if (!p) return false;
    if (id >= P_OSC1 && id <= P_OSC6) out = p->osc[id - P_OSC1] * 0.01f;
    else if (id == P_FILTER_TYPE) out = p->filterType;
    else if (id == P_CUTOFF) out = p->cutoff * 0.01f;
    else if (id == P_RESONANCE) out = p->resonance * 0.01f;
    else if (id >= P_ENV_ATTACK && id <= P_ENV_RELEASE) out = p->adsr[id - P_ENV_ATTACK] * 0.01f;
    else return false;
    return true;
}

const char* enginePresetName(uint8_t engine, uint8_t patch) {
    const EnginePreset* p = findPreset(engine, patch);
    return p ? p->name : "";
}

extern const float LFO_RATE_BEATS[LFO_RATE_COUNT] = {
    32.0f, 16.0f, 8.0f, 4.0f, 2.0f, 1.0f, 0.5f, 1.0f / 3.0f, 0.25f, 0.125f
};
extern const ParamId LFO_DEST_PARAM[LFO_DEST_COUNT] = {
    P_CUTOFF, P_RESONANCE, P_VOLUME, P_DELAY_SEND, P_REVERB_SEND, P_OSC1, P_OSC2
};
extern const float DELAY_TIME_BEATS[DELAY_TIME_COUNT] = {0.25f, 1.0f / 3.0f, 0.5f, 0.75f, 1.0f};

// The usual General MIDI 2 meanings. 94 is the delay send on Roland GS gear.
const CcParam CC_PARAMS[CC_PARAM_COUNT] = {
    {7, P_VOLUME},       {74, P_CUTOFF},     {71, P_RESONANCE},
    {73, P_ENV_ATTACK},  {75, P_ENV_DECAY},  {72, P_ENV_RELEASE},
    {77, P_LFO_DEPTH},   {91, P_REVERB_SEND}, {94, P_DELAY_SEND},
};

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
