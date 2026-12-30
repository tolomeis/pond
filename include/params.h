#pragma once

/**
 * @file params.h
 * @brief Single table describing every sound parameter: name, default, step, range, and formatting.
 *
 * UI pages, MIDI CC, motion recording, the LFO, project files and the audio engine all address
 * parameters by `ParamId`, so adding one means: append an id here, add its row in `params.cpp`,
 * and (only if it drives AMY directly) handle its group in `AudioEngine::applyParamGroups()`.
 *
 * Values are floats: `0..1` for continuous parameters, the option index for enum ones.
 */

#include <stddef.h>
#include <stdint.h>

namespace pond {

/** @brief Parameter ids. They are stored in project files: only append, never renumber. */
enum ParamId : uint8_t {
    P_VOLUME = 0,
    P_CUTOFF,
    P_RESONANCE,
    P_FILTER_TYPE,
    P_ENV_ATTACK,
    P_ENV_DECAY,
    P_ENV_SUSTAIN,
    P_ENV_RELEASE,
    P_LFO_RATE,
    P_LFO_DEPTH,
    P_LFO_SHAPE,
    P_LFO_DEST,
    P_DELAY_SEND,
    P_REVERB_SEND,
    P_OSC1, ///< ANALOG / ADDITIVE engine knobs; see `engineParamName()` for what each one is
    P_OSC2,
    P_OSC3,
    P_OSC4,
    P_OSC5,
    P_OSC6,
    P_VOICES, ///< 0 = POLY, 1 = MONO, see `TrackConfig::isMono()`
    P_DRIVE,  ///< Distortion of the track
    P_DUCK,   ///< Sidechain: how far every kick pushes the track down
    TRACK_PARAM_COUNT,

    // Shared by all tracks (stored in `DawState::globals[]`)
    P_GLOBAL_FIRST = 64,
    P_DELAY_TIME = P_GLOBAL_FIRST,
    P_DELAY_FEEDBACK,
    P_REVERB_SIZE,
    P_DUST,   ///< Old record on the whole mix, see `lofi.h`: hiss and clicks,
    P_WOBBLE, ///< pitch drift,
    P_AGE,    ///< and distortion, crushing and narrow tone
    P_GLOBAL_END,

    P_NONE = 0xFF
};
static constexpr int GLOBAL_PARAM_COUNT = P_GLOBAL_END - P_GLOBAL_FIRST;

enum ParamFlags : uint8_t {
    PF_NONE    = 0x00,
    PF_LEVEL   = 0x01, ///< Applied to the track's bus in `AudioEngine::busHook()`
    PF_FILTER  = 0x02, ///< Part of the user filter override
    PF_ADSR    = 0x04, ///< Part of the user envelope override
    PF_LFO     = 0x08,
    PF_FX      = 0x10,
    PF_MELODIC = 0x20, ///< Has no effect on the drum track
    PF_MOD     = 0x40, ///< Can be motion-recorded
    PF_OSC     = 0x80  ///< Knobs of the ANALOG / ADDITIVE engines
};

enum ParamFormat : uint8_t { FMT_PERCENT = 0, FMT_HZ, FMT_Q, FMT_ATTACK, FMT_ENV_TIME, FMT_ENUM };

struct ParamDef {
    const char* name;
    float def;
    float step;                ///< Change per key press (Shift = finer)
    uint8_t options;           ///< Number of enum options, 0 = continuous
    uint8_t flags;
    ParamFormat format;
    const char* const* labels; ///< Enum option names
};

/** @brief A MIDI controller number and the knob it stands for, both for incoming and outgoing CCs. */
struct CcParam {
    uint8_t cc;
    ParamId param;
};
static constexpr int CC_PARAM_COUNT = 9;
extern const CcParam CC_PARAMS[CC_PARAM_COUNT];

inline bool isTrackParam(uint8_t id) { return id < TRACK_PARAM_COUNT; }
inline bool isGlobalParam(uint8_t id) { return id >= P_GLOBAL_FIRST && id < P_GLOBAL_END; }

/** @brief Descriptor for `id` (which must be a valid track or global parameter). */
const ParamDef& paramDef(uint8_t id);

/** @brief Clamps/rounds `v` into range; NaN becomes the default. */
float clampParam(uint8_t id, float v);

/** @brief Value scaled to `0..1` for bars and sliders. */
float paramNorm(uint8_t id, float v);

/** @brief Writes a short readable value such as `1.2k`, `45%` or `1/8D`. */
void formatParam(uint8_t id, float v, char* out, size_t outLen);

// ---- ANALOG / ADDITIVE engines (`engine` is an `EngineType`) -------------------

/** @brief Name of a parameter as shown for `engine`; OSC knobs have engine-specific names. */
const char* engineParamName(uint8_t engine, uint8_t id);

/** @brief ANALOG `P_OSC1` positions of the pure triangle and saw (0 = sine, 1 = pulse; blends in between). */
static constexpr float SHAPE_TRIANGLE = 0.3f;
static constexpr float SHAPE_SAW = 0.65f;

/** @brief What an OSC or FX knob does, in at most 18 characters ("" for other knobs). */
const char* engineParamHint(uint8_t engine, uint8_t id);

/** @brief Like `formatParam()`, but aware of engine-specific knobs and LFO destinations. */
void formatEngineParam(uint8_t engine, uint8_t id, float v, char* out, size_t outLen);

/** @brief Value of `id` in one of the engine's presets. False if the preset does not define it. */
bool enginePresetValue(uint8_t engine, uint8_t patch, uint8_t id, float& out);

const char* enginePresetName(uint8_t engine, uint8_t patch);
static constexpr int ENGINE_PRESET_COUNT = 8;

// ---- Option tables -----------------------------------------------------------

enum LfoShape : uint8_t { LFO_SINE = 0, LFO_TRIANGLE, LFO_SAW, LFO_SQUARE, LFO_RANDOM, LFO_SHAPE_COUNT };

static constexpr int LFO_RATE_COUNT = 10;
extern const float LFO_RATE_BEATS[LFO_RATE_COUNT];     ///< Length of one LFO cycle in beats

static constexpr int LFO_DEST_COUNT = 7;
extern const ParamId LFO_DEST_PARAM[LFO_DEST_COUNT];   ///< Parameter moved by each destination
static constexpr int LFO_DEST_FIRST_DRUM = 2;          ///< First destination that works on drums
static constexpr int LFO_DEST_FIRST_OSC = 5;           ///< First destination that needs an engine with OSC knobs

static constexpr int DELAY_TIME_COUNT = 5;
extern const float DELAY_TIME_BEATS[DELAY_TIME_COUNT];

/** @brief LFO output `-1..1` at `phase` `0..1` (`randomValue` is returned for `LFO_RANDOM`). */
float lfoWave(uint8_t shape, float phase, float randomValue);

} // namespace pond
