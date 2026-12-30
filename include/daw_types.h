#pragma once

/**
 * @file daw_types.h
 * @brief Core data model, cross-core command protocol, and starter groove for Pond DAW.
 *
 * Dual-Core Ownership Model (ESP32-S3):
 * - Core 1 (UI / Input): Owns `DawState`, reads `AudioTelemetry`, and sends `AudioCmd`
 *   messages into a non-blocking FreeRTOS queue.
 * - Core 0 (Dedicated Audio): Owns AMY synth state and its own private copy of `Pattern`
 *   and `TrackConfig` (updated solely via `AudioCmd`), and publishes live metrics back
 *   through `AudioTelemetry`.
 *
 * Because the two cores never write to the same mutable structs simultaneously, we get
 * zero audio mutex contention and zero dropouts even during heavy SPI screen draws.
 */

#include "params.h"

#include <stdint.h>
#include <stddef.h>
#include <math.h>
#include <string.h>

namespace pond {

// Display & sequencer dimensions
static constexpr int SCREEN_W = 240;
static constexpr int SCREEN_H = 135;
static constexpr int NUM_TRACKS = 4;          // T1 to T3 play notes, T4 is the drums
static constexpr int NUM_MELODIC_TRACKS = 3;  // Tracks 0..2 are pitched synths
static constexpr uint8_t DRUM_TRACK = 3;      // Track 3 is the TR-808 drum kit (AMY synth 10)
static constexpr int NUM_DRUM_LANES = 8;      // Track 3 has 8 simultaneous drum lanes
static constexpr int NUM_STEPS = 16;          // 16th-note steps per bar
static constexpr int GROVE_MIDI_RX_PIN = 1;   // Cardputer ADV Grove Port A G1 (White -> Unit MIDI TXD / MIDI IN)
static constexpr int GROVE_MIDI_TX_PIN = 2;   // Cardputer ADV Grove Port A G2 (Yellow -> Unit MIDI RXD / MIDI OUT + SAM2695)
static constexpr uint32_t MIDI_BAUD_RATE = 31250; // Standard MIDI 1.0 UART baud rate
static constexpr uint8_t NUM_PATTERNS = 8;
static constexpr int SONG_TITLE_LEN = 32;     // Text sizes include the final NUL
static constexpr int SONG_AUTHOR_LEN = 24;
static constexpr int SONG_LICENSE_LEN = 24;
/** @brief General MIDI note of each drum lane, for the keyboard, MIDI IN/OUT and song files. */
static constexpr uint8_t DRUM_LANE_NOTES[NUM_DRUM_LANES] = {
    35, // 0: BD (Bass Drum / Kick)
    38, // 1: SD (Snare Drum)
    39, // 2: CP (Hand Clap)
    42, // 3: CH (Closed Hi-Hat)
    46, // 4: OH (Open Hi-Hat)
    45, // 5: LT (Low Tom)
    56, // 6: CB (Cowbell)
    70  // 7: MA (Maraca)
};

/** @brief Lane whose note is exactly `note`, or -1: Pond only loads these eight sounds. */
constexpr int drumLaneForNote(uint8_t note) {
    for (int lane = 0; lane < NUM_DRUM_LANES; ++lane) if (DRUM_LANE_NOTES[lane] == note) return lane;
    return -1;
}

// `static const char* const` stores BOTH the string text and pointer array in Flash (.rodata),
// using 0 bytes of ESP32 SRAM.
static const char* const DRUM_LANE_SHORT[NUM_DRUM_LANES] = {
    "BD", "SD", "CP", "CH", "OH", "LT", "CB", "MA"
};

static const char* const TRACK_SHORT_NAMES[NUM_TRACKS] = {"T1", "T2", "T3", "DR"};
static const char* const TRACK_FULL_NAMES[NUM_TRACKS] = {"TRACK 1", "TRACK 2", "TRACK 3", "DRUMS"};

/** @brief Sub-pages inside `VIEW_SYNTH` (cycled with `v`). */
enum SynthSubPage : uint8_t {
    SYNTH_PAGE_OSC = 0,     ///< ANALOG / ADDITIVE knobs + live waveform or spectrum
    SYNTH_PAGE_FILTER,  ///< Patch browser + Filter Type / Cutoff / Resonance + Filter Curve
    SYNTH_PAGE_ADSR,        ///< Amp ADSR Envelope parameters + live ADSR Graph
    SYNTH_PAGE_LFO,         ///< Tempo-synced LFO: rate, depth, shape, destination
    SYNTH_PAGE_FX,          ///< Delay / reverb sends and shared effect settings
    SYNTH_PAGE_COUNT
};

/** @brief Active top-level UI page (cycled with Tab). */
enum ViewMode : uint8_t {
    VIEW_PLAY = 0,  // Live keyboard / drum pad jamming + Live REC
    VIEW_SEQ,       // 3-track melodic 16-step sequencer
    VIEW_DRUM,      // 8-lane x 16-step TR-808 drum matrix
    VIEW_BANK,      // 8-slot pattern bank (enable/skip, queue, loop-1, copy/paste)
    VIEW_SYNTH,     // Per-track engine/patch selector + Filter Curve & Amp ADSR
    VIEW_MIX,       // 4-channel vertical mixer (Volume, Mute, Solo)
    VIEW_MENU,      // General settings, SD Card Save/Load, and system diagnostics
    VIEW_COUNT
};

/** @brief What the RGB LED shows. */
enum LedMode : uint8_t {
    LED_OFF = 0,
    LED_LEVEL,  ///< Output level, green to red
    LED_BEAT,   ///< Flashes on the beat
    LED_TRACK,  ///< Hits of the selected track
    LED_ALL,    ///< Color of the track that played last
    LED_MIX,    ///< Red = drums, green = T1 + T3, blue = T2
    LED_MODE_COUNT
};

/** @brief The two MIDI connections, also used as bits of a port mask. */
enum MidiPort : uint8_t { MIDI_PORT_SERIAL = 1, MIDI_PORT_USB = 2, MIDI_PORT_BOTH = 3 };
static constexpr int MIDI_PORT_COUNT = 2;

/** @brief What the notes arriving on a MIDI port play. */
enum MidiInMode : uint8_t {
    MIDI_IN_OFF = 0,   ///< Ignore incoming MIDI messages
    MIDI_IN_ACTIVE,    ///< Any incoming channel plays `state.activeTrack`
    MIDI_IN_MULTI,     ///< Ch 1->T1, Ch 2->T2, Ch 3->T3, Ch 10->T4 drums
    MIDI_IN_T1,        ///< Any incoming channel plays this track, whichever one is selected
    MIDI_IN_T2,
    MIDI_IN_T3,
    MIDI_IN_T4,
    MIDI_IN_COUNT
};

/** @brief Outgoing Grove UART MIDI note routing mode (drives Unit MIDI SAM2695 & DIN OUT). */
enum MidiOutMode : uint8_t {
    MIDI_OUT_OFF = 0,  ///< Do not transmit notes over Grove TX
    MIDI_OUT_SEQ,      ///< Transmit sequencer pattern notes on Ch 1/2/3/10
    MIDI_OUT_LIVE,     ///< Transmit live Cardputer keyboard/pad notes on Ch 1/2/3/10
    MIDI_OUT_BOTH,     ///< Transmit both sequencer and live notes on Ch 1/2/3/10
    MIDI_OUT_COUNT
};

/** @brief Outgoing MIDI realtime clock & transport mode (24 PPQN). */
enum MidiClockMode : uint8_t {
    MIDI_CLK_OFF = 0,  ///< Do not transmit MIDI timing clock
    MIDI_CLK_SEND,     ///< Send 24 PPQN Clock (0xF8) + Start (0xFA) / Stop (0xFC)
    MIDI_CLK_COUNT
};

/** @brief Bitmask passed from UI -> AudioEngine controlling what Core 1/Audio emits to `_midiOutQueue`. */
enum MidiOutFlags : uint8_t {
    MIDI_FLAG_NONE      = 0x00,
    MIDI_FLAG_OUT_SEQ   = 0x01,  ///< Emit sequencer Note On / Note Off messages
    MIDI_FLAG_OUT_LIVE  = 0x02,  ///< Emit live keyboard/pad Note On / Note Off messages
    MIDI_FLAG_CLOCK_OUT = 0x04,  ///< Emit 24 PPQN MIDI Clock (0xF8) + Start/Stop
    MIDI_FLAG_CC_OUT    = 0x08   ///< Emit knob turns and automation as CCs
};

/** @brief Compact raw MIDI message transferred wait-free from Audio -> UI for UART/USB TX. */
struct MidiOutMsg {
    uint8_t len = 0;  ///< Number of valid bytes (1, 2, or 3)
    uint8_t b0  = 0;  ///< Status byte (e.g. 0x90, 0x80, 0xB0, 0xF8)
    uint8_t b1  = 0;  ///< First data byte (note / CC / program)
    uint8_t b2  = 0;  ///< Second data byte (velocity / value)
    uint8_t ports = MIDI_PORT_BOTH; ///< `MidiPort` mask of where to send it
};

/** @brief Per-track audio/MIDI output destination (classic groovebox INT / EXT / BOTH routing). */
enum TrackOutRoute : uint8_t {
    ROUTE_INT = 0,     ///< Internal AMY synthesizer only (never transmits MIDI OUT on this track)
    ROUTE_EXT,         ///< External MIDI OUT only (skips AMY -> 0 voices & 0% DSP burned!)
    ROUTE_BOTH,        ///< Layer internal AMY synthesizer + external MIDI OUT together
    ROUTE_COUNT
};

/** @brief Customizable MIDI routing settings and live activity diagnostics (owned by UI core). */
struct MidiConfig {
    MidiInMode serialIn     = MIDI_IN_ACTIVE; ///< Default ACTIVE so plugging a MIDI keyboard works immediately
    MidiInMode usbIn        = MIDI_IN_ACTIVE;
    MidiOutMode outMode     = MIDI_OUT_OFF;  ///< Default OFF so Unit MIDI SAM2695 stays silent until enabled
    MidiClockMode clockMode = MIDI_CLK_OFF;  ///< 24 PPQN clock + Start/Stop output
    bool usbMidi            = true;          ///< Enable class-compliant USB-C MIDI Device (PC/Mac/iPad/phone)
    bool inRec              = true;          ///< Quantized Live REC from MIDI IN when REC is armed
    bool inCc               = true;          ///< Map MIDI CC (Cutoff/Res/ADSR/Vol) & Program Change
    bool outCc              = false;         ///< Send knob turns and automation as CCs
    bool softThru           = false;         ///< Forward incoming MIDI IN messages straight to TX / SAM2695

    // Per-track MIDI OUT routing 
    TrackOutRoute trackRoute[NUM_TRACKS] = {ROUTE_BOTH, ROUTE_BOTH, ROUTE_BOTH, ROUTE_BOTH};
    uint8_t trackOutCh[NUM_TRACKS]       = {0, 1, 2, 9};     ///< 0-based MIDI channels (Ch 1, 2, 3, 10)
    uint8_t trackPorts[NUM_TRACKS]       = {MIDI_PORT_BOTH, MIDI_PORT_BOTH, MIDI_PORT_BOTH, MIDI_PORT_BOTH}; ///< `MidiPort` mask
    int16_t trackProgram[NUM_TRACKS]     = {-1, -1, -1, -1}; ///< Optional GM Program (-1=OFF, 0..127)

    // One-shot TX requests serviced by MidiManager::update()
    uint8_t pcSendMask      = 0;             ///< Bit per track queued to transmit its Program Change
    bool testNoteReq        = false;         ///< One-shot request from MIDI Setup to fire a C4 TX test note
    bool panicReq           = false;         ///< One-shot request from MIDI Setup to send CC 123 on all 16 ch
    uint32_t lastRxMs       = 0;             ///< `nowMs()` timestamp of most recent MIDI IN activity
    uint32_t lastTxMs       = 0;             ///< `nowMs()` timestamp of most recent MIDI OUT activity
    char lastMsg[20]        = "---";         ///< Decoded last MIDI event string for MIDI Setup monitor
};

/** @brief Packs all 4 tracks' `(ports, route, ch)` into one lock-free `uint32_t` for `AudioEngine`. */
inline uint32_t packMidiTrackMap(const MidiConfig& m) {
    uint32_t packed = 0;
    for (int t = 0; t < NUM_TRACKS; ++t) {
        uint8_t ch = static_cast<uint8_t>(m.trackOutCh[t] & 0x0FU);
        uint8_t rt = static_cast<uint8_t>(m.trackRoute[t] & 0x03U);
        uint8_t ports = static_cast<uint8_t>(m.trackPorts[t] & 0x03U);
        packed |= static_cast<uint32_t>(ch | (rt << 4) | (ports << 6)) << (t * 8);
    }
    return packed;
}

/** @brief Computes the `AudioEngine` MIDI-OUT bitmask from UI `MidiConfig`. */
inline uint8_t midiConfigToOutFlags(const MidiConfig& m) {
    uint8_t flags = MIDI_FLAG_NONE;
    if (m.outMode == MIDI_OUT_SEQ  || m.outMode == MIDI_OUT_BOTH) flags |= MIDI_FLAG_OUT_SEQ;
    if (m.outMode == MIDI_OUT_LIVE || m.outMode == MIDI_OUT_BOTH) flags |= MIDI_FLAG_OUT_LIVE;
    if (m.clockMode == MIDI_CLK_SEND)                             flags |= MIDI_FLAG_CLOCK_OUT;
    if (m.outCc)                                                  flags |= MIDI_FLAG_CC_OUT;
    return flags;
}

/** @brief Available AMY synthesis engines assignable to tracks. */
enum EngineType : uint8_t {
    ENGINE_JUNO = 0,  // Authentic Roland Juno-6 emulation (AMY patches 0..127)
    ENGINE_DX7,       // 6-operator Yamaha DX7 FM synth (AMY patches 128..255)
    ENGINE_PIANO,     // Curated Piano bank (fast DX7/Juno pianos)
    ENGINE_ANALOG,    // Pond's two-oscillator subtractive synth (`native_engines.h`)
    ENGINE_ADDITIVE,  // Pond's 48-harmonic synth (`native_engines.h`)
    ENGINE_DRUMS,     // Built-in TR-808 GM drum kit (AMY patch 258 on synth 10)
    ENGINE_COUNT
};

/** @brief True for Pond's own engines, whose sound is fully described by the track's knobs. */
inline bool isNativeEngine(EngineType e) { return e == ENGINE_ANALOG || e == ENGINE_ADDITIVE; }

static constexpr uint8_t PIANO_PATCH_COUNT = 3;

/** @brief Number of patches of a melodic engine. */
inline uint8_t enginePatchCount(EngineType e) {
    return (e == ENGINE_PIANO) ? PIANO_PATCH_COUNT : (isNativeEngine(e) ? ENGINE_PRESET_COUNT : 128);
}

/** @brief Bitmask flags for a single melodic sequencer step. */
enum StepFlags : uint8_t {
    STEP_NONE   = 0x00,
    STEP_ACCENT = 0x01,  // Boosts note velocity for punchier emphasis
    STEP_SLIDE  = 0x02   // TB-303 style: ties & glides FROM this step INTO the next step
};

/**
 * How long a step's note lasts, packed in one byte (`MelodicStep::gate`):
 *   - 1 to 4: quarters of the step. 4 lasts until the next step starts, with no gap.
 *   - 5 to 19: 2 to 16 whole steps.
 */
static constexpr uint8_t GATE_FULL_STEP = 4;
static constexpr uint8_t GATE_MAX = GATE_FULL_STEP + NUM_STEPS - 1;

/** @brief Whole steps covered by `gate`: 1 for anything up to a full step, else 2 to 16. */
constexpr uint8_t gateToSteps(uint8_t gate) { return (gate <= GATE_FULL_STEP) ? 1 : static_cast<uint8_t>(gate - GATE_FULL_STEP + 1); }
constexpr uint8_t stepsToGate(uint8_t steps) { return static_cast<uint8_t>(steps + GATE_FULL_STEP - 1); }

static constexpr int MAX_CHORD_NOTES = 4;
static constexpr int VOICES_PER_TRACK = 4; ///< Notes a POLY track plays at once

/** @brief One 16th-note cell in a melodic track (T1..T3): a rest, a note or a chord. */
struct MelodicStep {
    uint8_t notes[MAX_CHORD_NOTES] = {0}; // MIDI pitches (60 = C4), lowest first. 0 = unused, all 0 = rest
    uint8_t gate = 2;                     // Length, see `GATE_FULL_STEP`
    uint8_t flags = STEP_NONE;            // Combination of StepFlags (STEP_ACCENT | STEP_SLIDE)

    bool empty() const { return notes[0] == 0; }

    int count() const {
        int n = 0;
        while (n < MAX_CHORD_NOTES && notes[n] != 0) ++n;
        return n;
    }

    bool has(uint8_t note) const {
        for (int i = 0; i < count(); ++i) if (notes[i] == note) return true;
        return false;
    }

    /** @brief Makes this a single note. Length and flags stay. */
    void setNote(uint8_t note) {
        memset(notes, 0, sizeof(notes));
        notes[0] = note;
    }

    /** @brief Adds a note to the chord, in order. False if it is full. */
    bool addNote(uint8_t note) {
        if (has(note)) return true;
        int i = count();
        if (i == MAX_CHORD_NOTES) return false;
        for (; i > 0 && notes[i - 1] > note; --i) notes[i] = notes[i - 1];
        notes[i] = note;
        return true;
    }

    void removeNote(uint8_t note) {
        int kept = 0;
        for (int i = 0; i < MAX_CHORD_NOTES; ++i) if (notes[i] != note) notes[kept++] = notes[i];
        while (kept < MAX_CHORD_NOTES) notes[kept++] = 0;
    }
};

static constexpr int MAX_MOTION_LANES = 4;      // Recorded knob movements per pattern
static constexpr uint8_t MOTION_EMPTY = 0xFF;   // Step without a recorded value
static constexpr float MOTION_SCALE = 254.0f;   // Stored 0..254 = parameter 0..1

/** @brief One recorded knob movement: a value per step for one parameter of one track (or of all, then `track` is 0). */
struct MotionLane {
    uint8_t track = 0;
    uint8_t param = P_NONE;         // `ParamId`, or P_NONE when the lane is free
    uint8_t val[NUM_STEPS];         // MOTION_EMPTY = parameter stays at its knob value
    MotionLane() { memset(val, MOTION_EMPTY, sizeof(val)); }
    bool used() const { return param != P_NONE; }
    /** @brief True if this lane moves knob `id` of track `t`. For knobs shared by all tracks, `t` doesn't matter. */
    bool moves(uint8_t t, uint8_t id) const { return param == id && (track == t || isGlobalParam(id)); }
};

/**
 * @brief Complete 16-step pattern across all 4 tracks.
 *
 * Drum steps are stored compactly as 8-bit bitmasks (1 bit per drum lane `0..7`),
 * so all 8 simultaneous drum lanes for a step fit in a single byte.
 */
struct Pattern {
    MelodicStep melodic[NUM_MELODIC_TRACKS][NUM_STEPS];
    uint8_t drumMask[NUM_STEPS] = {0};    // Bit `l` set => drum lane `l` hits on this step
    uint8_t drumAccent[NUM_STEPS] = {0};  // Bit `l` set => drum lane `l` is accented
    MotionLane motion[MAX_MOTION_LANES];  // Recorded knob movements
    bool enabled = false;                 // True = this pattern is enabled for playback (otherwise skipped)
};

/**
 * @brief AMY per-voice filter topologies (numeric values match `FILTER_*` in `amy.h`).
 *
 * Uses a `FLT_` prefix to avoid C preprocessor collisions with `amy.h`'s `#define FILTER_*` macros.
 */
enum FilterType : uint8_t {
    FLT_NONE   = 0,  ///< Bypass / no filter
    FLT_LPF    = 1,  ///< 12 dB/oct 2-pole low-pass filter
    FLT_BPF    = 2,  ///< Band-pass filter
    FLT_HPF    = 3,  ///< High-pass filter
    FLT_LPF24  = 4,  ///< 24 dB/oct 4-pole resonant low-pass (classic Juno / Moog style)
    FLT_NOTCH  = 5,  ///< Notch / band-reject filter
    FLT_PHASER = 6,  ///< All-pass phaser filter
    FLT_COUNT
};

static const char* const FILTER_SHORT_NAMES[FLT_COUNT] = {
    "OFF", "LP12", "BPF", "HPF", "LP24", "NTCH", "PHSR"
};

/** @brief Per-track sound and mix configuration. All knob values live in `p[]`, indexed by `ParamId`. */
struct TrackConfig {
    EngineType engine = ENGINE_JUNO;
    uint8_t patchIdx = 0;               // 0..127 (Juno/DX7), 0..3 (Piano), 0 (Drums)
    bool muted = false;                 // True silences both sequenced and live notes on this track
    bool filterOverride = false;        // False = untouched factory patch filter; true = user filter active
    bool adsrOverride = false;          // False = untouched factory patch ADSR; true = user ADSR active
    float p[TRACK_PARAM_COUNT];

    /** @brief MONO: one voice, so a new note cuts the old one and slides glide. Belongs to the track, not to the patch. */
    bool isMono() const { return p[P_VOICES] > 0.5f; }

    TrackConfig() { resetParams(0xFF); }
    TrackConfig(EngineType e, uint8_t patch, float volume) : engine(e), patchIdx(patch) {
        resetParams(0xFF);
        p[P_VOLUME] = volume;
        if (e == ENGINE_DRUMS) p[P_LFO_DEST] = static_cast<float>(LFO_DEST_FIRST_DRUM);
    }

    /** @brief Resets everything that belongs to the patch. Call after changing `engine` or `patchIdx`. */
    void loadPatchDefaults() {
        resetParams(PF_OSC | PF_FILTER | PF_ADSR);
        // The LFO can't stay on a knob the new engine doesn't have
        if (!isNativeEngine(engine) && p[P_LFO_DEST] >= LFO_DEST_FIRST_OSC) p[P_LFO_DEST] = paramDef(P_LFO_DEST).def;
    }

    /** @brief Restores defaults (or the preset's values) for every parameter in the given `ParamFlags` groups. */
    void resetParams(uint8_t groups) {
        for (uint8_t id = 0; id < TRACK_PARAM_COUNT; ++id) {
            if (!(paramDef(id).flags & groups)) continue;
            if (!enginePresetValue(engine, patchIdx, id, p[id])) p[id] = paramDef(id).def;
        }
        // Native engines have no factory patch in AMY: their filter and envelope are always the knobs
        if (groups & PF_FILTER) filterOverride = isNativeEngine(engine);
        if (groups & PF_ADSR) adsrOverride = isNativeEngine(engine);
        if ((groups & PF_LFO) && engine == ENGINE_DRUMS) p[P_LFO_DEST] = static_cast<float>(LFO_DEST_FIRST_DRUM);
    }
};

/** @brief Converts normalized cutoff knob `[0.0, 1.0]` to logarithmic Hz (`80 .. 12000 Hz`). */
inline float cutoffNormToHz(float norm) {
    float c = (norm < 0.0f) ? 0.0f : (norm > 1.0f ? 1.0f : norm);
    return 80.0f * powf(150.0f, c);
}

/** @brief Inverse of `cutoffNormToHz()`, clamped to the knob range. */
inline float cutoffHzToNorm(float hz) {
    if (!(hz > 80.0f)) return 0.0f;
    const float n = logf(hz / 80.0f) / logf(150.0f);
    return (n > 1.0f) ? 1.0f : n;
}

/** @brief Converts normalized resonance knob `[0.0, 1.0]` to safe AMY Q (`0.7 .. 10.0`). */
inline float resonanceNormToQ(float norm) {
    float r = (norm < 0.0f) ? 0.0f : (norm > 1.0f ? 1.0f : norm);
    return 0.7f + r * 9.3f;
}

/** @brief Converts normalized Attack `[0.0, 1.0]` to musical milliseconds (`0 .. 2000 ms`). */
inline uint32_t envAttackNormToMs(float norm) {
    float n = (norm < 0.0f) ? 0.0f : (norm > 1.0f ? 1.0f : norm);
    if (n <= 0.01f) return 0U;
    return static_cast<uint32_t>(2000.0f * n * n + 0.5f);
}

/** @brief Converts normalized Decay/Release `[0.0, 1.0]` to musical milliseconds (`10 .. 4000 ms`). */
inline uint32_t envTimeNormToMs(float norm) {
    float n = (norm < 0.0f) ? 0.0f : (norm > 1.0f ? 1.0f : norm);
    return static_cast<uint32_t>(10.0f + 3990.0f * n * n + 0.5f);
}

/** @brief Cross-core command opcodes sent from Core 1 (UI) to Core 0 (Audio). */
enum AudioCmdType : uint8_t {
    CMD_NOTE_ON = 0,
    CMD_NOTE_OFF,
    CMD_PREVIEW_STEP,
    CMD_ALL_NOTES_OFF,
    CMD_SET_TRACK_PATCH,
    CMD_SKIP_STEP_ONCE, // we need to skip the next step for live recording
    CMD_SET_VOLUME,
    CMD_SET_BPM,
    CMD_SET_SWING,
    CMD_TRANSPORT_SET,
    CMD_TRANSPORT_STOP,
    CMD_SET_TRACK_MUTE,
    CMD_SET_PARAM,    // paramA = track (ignored for globals), paramB = ParamId, value
    CMD_UNLOAD_SONG,  // Frees the sounds and effects of the old song
    CMD_PREPARE_FX,   // paramA = delay needed, paramB = reverb needed
    CMD_RESET_PARAMS, // paramA = track, paramB = PF_FILTER / PF_ADSR group back to factory patch
};
/**
 * @brief Fixed-size, trivially-copyable message passed over FreeRTOS `xQueueSend`.
 *
 * Keeping this struct small and pointer-free lets Core 1 fire commands safely without
 * dynamic memory allocation or locking. Some commands pack two uint8_t values into
 * the 16-bit `paramB` field `(hi << 8) | lo` to keep the struct compact.
 */
struct AudioCmd {
    AudioCmdType type;
    uint8_t synth;      // Secondary byte: e.g. StepFlags for melodic steps
    uint8_t note;       // MIDI note (0..127) or step gate
    uint8_t paramA;     // Primary index: track (0..3), step (0..15), or OutputMode
    uint16_t paramB;    // Packed 16-bit payload: (engine<<8)|patch, (step<<8)|note, bpm, swing
    union {
        float value;                    // Continuous float parameter: velocity or volume (0.0..1.0)
        uint8_t chord[MAX_CHORD_NOTES]; // Only `CMD_PREVIEW_STEP`
    };
};

/**
 * @brief Lock-free live telemetry published by Core 0 and polled by Core 1's GUI.
 *
 * Marked `volatile` so the compiler always re-reads fresh values written by the other
 * CPU core rather than caching them in a register across loop iterations.
 */
struct AudioTelemetry {
    volatile float peakL;                  // Left VU peak (0.0..1.0), decays smoothly
    volatile float peakR;                  // Right VU peak (0.0..1.0), decays smoothly
    volatile uint32_t renderUs;            // Average time to produce one audio block (microseconds)
    volatile uint32_t dropouts;            // Times the speaker ran out of audio since boot
    volatile uint32_t blockUs;             // Real-time budget per audio block (~2902 us at 128s)
    volatile uint16_t stepPos;             // Atomic packed (currentStep << 8) | stepFrac (0..255)
    volatile bool playing;                 // Single source of truth for sequencer transport state
    volatile uint8_t trackPulse[NUM_TRACKS]; // Per-track activity LED brightness (0..255)
    volatile uint32_t freeHeapBytes;       // Snapshot of remaining internal SRAM after AMY boot
    volatile uint8_t bootStage;            // Core 0 startup milestone (0..5)
    volatile uint8_t playingPattern;        // Pattern index currently playing (0..NUM_PATTERNS-1)
    volatile uint8_t songRow;               // Arrangement row playing, or where the song will start
    volatile uint8_t songRepeat;            // Repeats of that row already played

    // Where automation and the LFO are moving the knobs right now. Point into the engine
    const float (*live)[TRACK_PARAM_COUNT];
    const uint32_t* liveMask;               // Per track: bit `id` set while that knob is being moved
    const float* liveGlobals;               // The same for the knobs shared by all tracks
    volatile uint32_t liveGlobalMask;       // Bit `id - P_GLOBAL_FIRST`

    /** @brief Playing, or something can be heard. Animations stop otherwise, so nothing may depend on their clock. */
    bool sounding() const {
        if (playing || peakL > 0.005f || peakR > 0.005f) return true;
        for (int t = 0; t < NUM_TRACKS; ++t) if (trackPulse[t] > 0) return true;
        return false;
    }

    /** @brief True while automation or the LFO is heard moving a knob. In silence, show the knob itself. */
    bool isLive(uint8_t track, uint8_t id) const {
        if (isGlobalParam(id)) return sounding() && ((liveGlobalMask >> (id - P_GLOBAL_FIRST)) & 1U);
        return sounding() && liveMask && id < TRACK_PARAM_COUNT && ((liveMask[track] >> id) & 1U);
    }

    /** @brief Where a knob for which `isLive()` is true is now. */
    float liveValue(uint8_t track, uint8_t id) const {
        return isGlobalParam(id) ? liveGlobals[id - P_GLOBAL_FIRST] : live[track][id];
    }
};

/** @brief Packs `(step, frac)` into a single 16-bit word for atomic cross-core reads. */
inline uint16_t packStepPos(uint8_t step, uint8_t frac) {
    return static_cast<uint16_t>((static_cast<uint16_t>(step) << 8) | frac);
}

/** @brief Atomically extracts the current step (0..15) from `AudioTelemetry::stepPos`. */
inline uint8_t telemetryStep(const AudioTelemetry& t) {
    return static_cast<uint8_t>(t.stepPos >> 8);
}

/** @brief Atomically extracts intra-step progress (0..255) from `AudioTelemetry::stepPos`. */
inline uint8_t telemetryStepFrac(const AudioTelemetry& t) {
    return static_cast<uint8_t>(t.stepPos & 0xFF);
}


static constexpr int MAX_SONG_ROWS = 32;
static constexpr int MAX_SONG_REPEATS = 16;
static constexpr int MAX_SONG_TRANSPOSE = 24;

/** @brief One line of the arrangement. */
struct SongRow {
    uint8_t pattern = 0;
    uint8_t repeats = 1;
    int8_t transpose = 0; // Semitones, melodic tracks only
    uint8_t mutes = 0;    // Bit per track silenced here, on top of the mixer's mutes
};

/** @brief Fixed 8-slot pattern bank (wrapped in a struct so it can be copied with `=` and indexed safely). */
struct PatternBank {
    Pattern slots[NUM_PATTERNS];
    // The arrangement lives next to its patterns, so the audio thread always sees a matching pair
    SongRow rows[MAX_SONG_ROWS];
    uint8_t rowCount = 0;
    bool songMode = false;  // True = play `rows` in order instead of cycling through the patterns
    bool songStops = false; // True = stop after the last row instead of starting over

    bool playsSong() const { return songMode && rowCount > 0; }
};

/** @brief Moves `(row, repeat)` to the song's next bar. Returns false when the song ends there. */
inline bool nextSongBar(const PatternBank& bank, uint8_t& row, uint8_t& repeat) {
    if (row < bank.rowCount && ++repeat < bank.rows[row].repeats) return true;
    repeat = 0;
    if (++row < bank.rowCount) return true;
    row = 0;
    return !bank.songStops;
}

/** @brief `note` moved by `semitones`, staying in the MIDI range by whole octaves. */
inline uint8_t transposeNote(uint8_t note, int semitones) {
    int n = note + semitones;
    while (n < 1) n += 12;
    while (n > 127) n -= 12;
    return static_cast<uint8_t>(n);
}


/** @brief Full UI, cursor, and editing state owned exclusively by Core 1. */
struct DawState {
    ViewMode view = VIEW_PLAY;
    uint8_t activeTrack = 0;            // 0..2: melodic, 3: drums
    int8_t octave = 4;                  // Keyboard base octave (1..6; 4 => C4 = MIDI 60)
    uint16_t bpm = 120;                 // Tempo in beats per minute (40..240)
    uint8_t swingPct = 50;              // Even/odd 16th-note swing ratio (50=straight..75=heavy)
    float masterVol = 0.40f;            // Master output volume (0.0..1.0, drives AMY pre-clipper bus gain)
    bool liveRec = false;               // Armed quantized live recording in PLAY view
    bool showHelp = false;              // True when the context-aware (` key) Help overlay is open
    bool textInputActive = false;       // True while typing a filename in MENU (suspends global hotkeys)
    bool modalOpen = false;             // True while MENU Load browser is open (lets Esc close modal without Panic)
    uint8_t lcdBrightness = 200;        // LCD backlight brightness (40..255)
    uint8_t uiTheme = 0;                // Active UiThemeId (0=OP-1, 1=FIELD, 2=AMBER, 3=SAGE, 4=NEON)
    uint8_t ledMode = LED_ALL;          // Active LedMode of the RGB LED
    MidiConfig midi;                    // Grove UART MIDI routing, clock, CC, and live activity monitor
    char songTitle[SONG_TITLE_LEN] = {0}; // Shown to others; the file name is `projectName`
    char songAuthor[SONG_AUTHOR_LEN] = {0};         // Kept from a loaded song, so remixes credit it
    char songLicense[SONG_LICENSE_LEN] = {0};
    char userName[SONG_AUTHOR_LEN] = {0};           // Author of new songs (a setting)
    uint8_t saveParts = 0x03;                       // `songtext::Part` mask last used to save (sounds + patterns)
    char projectName[20] = "untitled"; // Active project stem (saved as `/pond/<name>.pnd`)

    // Per-view cursor positions
    uint8_t seqTrack = 0;               // Selected melodic row (0..2) in SEQ view
    uint8_t seqStep = 0;                // Selected step column (0..15) in SEQ view
    uint8_t drumLane = 0;               // Selected drum row (0..7) in DRUM view
    uint8_t drumStep = 0;               // Selected step column (0..15) in DRUM view
    uint8_t mixTrack = 0;               // Selected channel strip (0..3) in MIX view
    uint8_t bankCursor = 0;             // Selected pattern slot (0..7) in BANK view
    uint8_t viewPage[VIEW_COUNT] = {0}; // Page shown in each view: 0 = the view itself, 1.. = pages below it
    uint8_t songCursor = 0;             // Selected arrangement row (rowCount = the END line)
    uint8_t songField = 0;              // Selected column: 0 pattern, 1 repeats, 2 transpose, 3.. track mutes
    SynthSubPage synthPage = SYNTH_PAGE_FILTER; // Active sub-page inside SYNTH (Osc / Filter / ADSR / LFO / FX)
    uint8_t synthRow = 2;               // SYNTH arrow cursor: 0 = track, 1 = engine, 2 = patch, 3.. = knobs of the page
    uint8_t autoRow = 0;                // AUTO page cursor: 0 = pattern, 1.. = automation lane
    uint8_t autoStep = 0;
    uint8_t autoKnob = P_CUTOFF;        // Knob offered on an empty lane
    MelodicStep lastEntry{{60}};            // Last note or chord written in SEQ: Enter writes it again
    int8_t chordStep = -1;              // Step that keys pressed together with the first one are added to
    uint32_t chordMs = 0;               // When its first key was pressed

    /** @brief Where the last live note was recorded: notes played together must land on the same step. */
    struct RecordedChord {
        uint8_t track = 0xFF, pattern = 0, step = 0;
        uint32_t ms = 0;
    } recChord;

    TrackConfig tracks[NUM_TRACKS];
    float globals[GLOBAL_PARAM_COUNT];   // Shared FX settings, indexed by `ParamId - P_GLOBAL_FIRST`

    // Knobs being motion-recorded: the last value keeps being written for one full loop
    struct MotionLatch { uint8_t track = 0; uint8_t param = P_NONE; uint8_t stepsLeft = 0; };
    MotionLatch motionLatch[MAX_MOTION_LANES];
    uint8_t motionPattern = 0;
    uint8_t motionStep = 0;

    DawState() { resetGlobals(); }
    void resetGlobals() {
        for (int i = 0; i < GLOBAL_PARAM_COUNT; ++i) {
            globals[i] = paramDef(static_cast<uint8_t>(P_GLOBAL_FIRST + i)).def;
        }
    }
    float param(uint8_t track, uint8_t id) const {
        return isGlobalParam(id) ? globals[id - P_GLOBAL_FIRST] : tracks[track].p[id];
    }
    // Core 1 always edits `editBank`, then `commitPatternIfDirty()` copies it into the next
    // slot of the 3-slot rotating `patterns[]` ring and atomically swaps Core 0's pointer.
    static constexpr uint8_t AUDIO_BANK_SLOTS = 3;
    PatternBank editBank;                // Core 1 working copy of the 8-pattern bank
    PatternBank patterns[AUDIO_BANK_SLOTS]; // Triple-buffered pattern bank read by Core 0
    uint8_t patternIdx = 0;              // Buffer index (0..2) currently live on Core 0
    // uint8_t patternEnabledMask = 0x00;  // Bit `p` set => pattern `p` is enabled for playback (0..7) //!  we use bool inside Pattern. Better? Worse? who knows

    uint8_t currentEditPattern = 0;     // Pattern shown and edited in SEQ, DRUM and AUTO
    bool followPlaying = true;          // LIVE: `currentEditPattern` follows the pattern that is playing
    bool pickerFocused = false;         // SEQ / DRUM cursor is on the pattern picker, above the first row
    uint8_t currentPlayPattern = 0;
    int8_t queuedPattern = -1;           // Pattern queued for next bar boundary (0..7, or -1 if none)

    bool loopSinglePattern = false;      // True = loop only the current pattern, false = loop all enabled patterns
    Pattern& activePattern()             { return editBank.slots[currentEditPattern]; }
    const Pattern& activePattern() const { return editBank.slots[currentEditPattern]; }
    Pattern clipboard;
    bool clipboardValid = false;       // True if the clipboard has a valid pattern to paste
    bool patternDirty = false;          // True if Core 1 has modified the back buffer and wants Core 0 to swap buffers

    uint8_t pressedNotes[128] = {0};    // 1 while a MIDI note is physically held on keyboard
    int8_t lastNote = -1;               // Most recently triggered MIDI note (-1 = none yet)
    char toastText[32] = {0};           // Temporary status banner message in bottom strip
    uint32_t toastUntilMs = 0;          // `millis()` timestamp when toast banner expires
    bool dirty = true;                  // Dirty flag: tells GuiManager a screen redraw is needed
};

inline void clearArrangement(DawState& s) {
    for (SongRow& row : s.editBank.rows) row = SongRow{};
    s.editBank.rowCount = 0;
    s.editBank.songMode = s.editBank.songStops = false;
    s.songCursor = s.songField = 0;
}

/** @brief Loads the built-in demo (`src/demo_song.cpp`). */
void initDefaultDawState(DawState& s);

} // namespace pond
