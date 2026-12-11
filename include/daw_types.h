#pragma once

#include <stdint.h>
#include <stddef.h>

namespace pond {

static constexpr int SCREEN_W = 240;
static constexpr int SCREEN_H = 135;
static constexpr int NUM_TRACKS = 4;
static constexpr int NUM_MELODIC_TRACKS = 3;
static constexpr int NUM_DRUM_LANES = 8;
static constexpr int NUM_STEPS = 16;

// Drum lane MIDI notes for AMY built-in GM 808 drum kit (patch 258 on synth 10)
static constexpr uint8_t DRUM_LANE_NOTES[NUM_DRUM_LANES] = {
    35, // 0: BD (Kick)
    38, // 1: SD (Snare)
    39, // 2: CP (Clap)
    42, // 3: CH (Closed Hat)
    46, // 4: OH (Open Hat)
    45, // 5: LT (Low Tom)
    56, // 6: CB (Cowbell)
    70  // 7: MA (Maraca)
};

static const char* const DRUM_LANE_SHORT[NUM_DRUM_LANES] = {
    "BD", "SD", "CP", "CH", "OH", "LT", "CB", "MA"
};

static const char* const TRACK_SHORT_NAMES[NUM_TRACKS] = {
    "LD", "BS", "KY", "DR"
};

static const char* const TRACK_FULL_NAMES[NUM_TRACKS] = {
    "T1 LEAD", "T2 BASS", "T3 KEYS", "T4 808"
};

enum ViewMode : uint8_t {
    VIEW_PLAY = 0,
    VIEW_SEQ,
    VIEW_DRUM,
    VIEW_SYNTH,
    VIEW_MIX,
    VIEW_COUNT
};

enum OutputMode: uint8_t {
    OUT_MONO = 0,
    OUT_STEREO,
    OUT_PO_SYNC, // Pocket-operator sync output
    OUT_COUNT
};

enum EngineType : uint8_t {
    ENGINE_JUNO = 0,
    ENGINE_DX7,
    ENGINE_PIANO,
    ENGINE_DRUMS,
    ENGINE_COUNT
};

enum StepFlags : uint8_t {
    STEP_NONE   = 0x00,
    STEP_ACCENT = 0x01,
    STEP_SLIDE  = 0x02
};

struct MelodicStep {
    uint8_t note = 0;   // 0 = rest, 1..127 = MIDI note
    uint8_t gate = 2;   // 1..4 (25%, 50%, 75%, 100% step duration)
    uint8_t flags = 0;  // StepFlags bitmask
};

struct Pattern {
    MelodicStep melodic[NUM_MELODIC_TRACKS][NUM_STEPS];
    uint8_t drumMask[NUM_STEPS] = {0};
    uint8_t drumAccent[NUM_STEPS] = {0};
};

struct TrackConfig {
    EngineType engine = ENGINE_JUNO;
    uint8_t patchIdx = 0;
    float volume = 0.85f;
    bool muted = false;
};

enum AudioCmdType : uint8_t {
    CMD_NOTE_ON = 0,
    CMD_NOTE_OFF,
    CMD_ALL_NOTES_OFF,
    CMD_SET_TRACK_PATCH,
    CMD_SET_MELODIC_STEP,
    CMD_SET_DRUM_STEP,
    CMD_CLEAR_TRACK,
    CMD_SET_VOLUME,
    CMD_SET_BPM,
    CMD_SET_SWING,
    CMD_SET_OUTPUT_MODE,
    CMD_TRANSPORT_TOGGLE,
    CMD_TRANSPORT_STOP,
    CMD_SET_TRACK_MUTE,
    CMD_SET_TRACK_VOL
};

struct AudioCmd {
    AudioCmdType type;
    uint8_t synth;      // track index (0..3) or flags
    uint8_t note;       // MIDI note 0..127 or gate
    uint8_t paramA;     // track / step / bool
    uint16_t paramB;    // packed payload / bpm / swing
    float value;        // velocity / volume
};

// Lock-free telemetry snapshot written by Core 0 and read by Core 1
struct AudioTelemetry {
    volatile float peakL;
    volatile float peakR;
    volatile uint32_t renderUs;
    volatile uint32_t blockUs;
    volatile uint8_t currentStep;
    volatile bool playing;
    volatile uint8_t trackPulse[NUM_TRACKS];
    volatile uint32_t freeHeapBytes;
    volatile uint8_t bootStage;
};

// DAW UI & Sequencer state owned by Core 1
struct DawState {
    ViewMode view = VIEW_PLAY;
    uint8_t activeTrack = 0;      // 0:LEAD, 1:BASS, 2:KEYS, 3:808
    int8_t octave = 4;            // C4 base (1..6)
    uint16_t bpm = 120;           // 40..240
    uint8_t swingPct = 50;        // 50..75 (50 = straight)
    float masterVol = 0.80f;      // 0.0..1.0
    OutputMode outputMode = OUT_MONO; // Default mono mode
    bool playing = false;
    bool liveRec = false;         // Armed live recording into active track
    bool showHelp = false;        // Context-aware help overlay (` key)

    // Sequencer & mixer cursors
    uint8_t seqTrack = 0;         // 0..2 in SEQ view
    uint8_t seqStep = 0;          // 0..15 in SEQ view
    uint8_t drumLane = 0;         // 0..7 in DRUM view
    uint8_t drumStep = 0;         // 0..15 in DRUM view
    uint8_t mixTrack = 0;         // 0..3 in MIX view
    uint8_t lastEntryNote = 60;   // Default toggle note for SEQ Enter

    TrackConfig tracks[NUM_TRACKS];
    Pattern pattern;

    uint8_t pressedNotes[128] = {0};
    int8_t lastNote = -1;
    char toastText[32] = {0};
    uint32_t toastUntilMs = 0;
    bool dirty = true;
};

// Populate starter tracks and the "Time Vortex" Radiophonic demo groove (Doctor Who homage)
inline void initDefaultDawState(DawState& s) {
    s.bpm = 130;
    s.swingPct = 64; // Galloping Radiophonic triplet pulse

    s.tracks[0] = {ENGINE_JUNO,  32, 0.82f, false}; // T1 LEAD: Juno Lead I (sci-fi vibrato lead)
    s.tracks[1] = {ENGINE_JUNO,  31, 0.86f, false}; // T2 BASS: Juno Synth Bass I (galloping E-minor)
    s.tracks[2] = {ENGINE_JUNO,  16, 0.68f, false}; // T3 KEYS: Juno Clock Chimes (time-vortex shimmer)
    s.tracks[3] = {ENGINE_DRUMS, 0,  0.88f, false}; // T4 808:  TR-808 Drum Kit

    // Clear pattern first
    for (int t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        for (int i = 0; i < NUM_STEPS; ++i) {
            s.pattern.melodic[t][i] = {0, 2, STEP_NONE};
        }
    }
    for (int i = 0; i < NUM_STEPS; ++i) {
        s.pattern.drumMask[i] = 0;
        s.pattern.drumAccent[i] = 0;
    }

    // T1 LEAD: Eerie Radiophonic sci-fi melody in E minor (B4 -> C5 -> B4 -> A4 -> G4 -> E4)
    s.pattern.melodic[0][0]  = {71, 4, STEP_ACCENT | STEP_SLIDE}; // B4
    s.pattern.melodic[0][3]  = {72, 2, STEP_SLIDE};               // C5
    s.pattern.melodic[0][4]  = {71, 4, STEP_ACCENT};              // B4
    s.pattern.melodic[0][8]  = {69, 3, STEP_SLIDE};               // A4
    s.pattern.melodic[0][10] = {67, 2, STEP_SLIDE};               // G4
    s.pattern.melodic[0][12] = {64, 4, STEP_ACCENT};              // E4

    // T2 BASS: Iconic galloping E-minor Radiophonic ostinato (E2-E2-E2 ... G2-E2-D2)
    static const uint8_t BASS_NOTES[NUM_STEPS] = {
        40, 0,  40, 40,
        40, 0,  40, 40,
        40, 0,  40, 43,
        40, 0,  38, 40
    };
    for (int i = 0; i < NUM_STEPS; ++i) {
        if (BASS_NOTES[i] > 0) {
            s.pattern.melodic[1][i].note = BASS_NOTES[i];
            s.pattern.melodic[1][i].gate = (i % 4 == 0) ? 3 : 2;
            uint8_t fl = STEP_NONE;
            if (i % 4 == 0) fl |= STEP_ACCENT;
            if (i == 11 || i == 15) fl |= STEP_SLIDE;
            s.pattern.melodic[1][i].flags = fl;
        }
    }

    // T3 KEYS: Shimmering Time-Vortex clock chimes
    s.pattern.melodic[2][2]  = {76, 2, STEP_NONE};   // E5
    s.pattern.melodic[2][6]  = {71, 2, STEP_NONE};   // B4
    s.pattern.melodic[2][10] = {79, 2, STEP_ACCENT}; // G5
    s.pattern.melodic[2][14] = {78, 2, STEP_NONE};   // F#5

    // T4 808 Drums: Galloping electronic pulse (bit0=BD,1=SD,2=CP,3=CH,4=OH,5=LT,6=CB,7=MA)
    static const uint8_t DRUMS[NUM_STEPS] = {
        0b00001001, 0b00000000, 0b00001000, 0b00001000,
        0b00001110, 0b00000000, 0b00001000, 0b00001001,
        0b00001001, 0b00000000, 0b00001000, 0b00001000,
        0b00001110, 0b00000000, 0b00010000, 0b00001000
    };
    for (int i = 0; i < NUM_STEPS; ++i) {
        s.pattern.drumMask[i] = DRUMS[i];
        if (i == 0 || i == 4 || i == 8 || i == 12) {
            s.pattern.drumAccent[i] = DRUMS[i] & 0b00000111;
        }
    }
}

} // namespace pond
