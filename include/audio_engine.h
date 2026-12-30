/**
 * @file audio_engine.h
 * @brief Core 0 real-time audio engine, AMY synthesizer wrapper, and 4-track sequencer.
 *
 * Pond uses a strict dual-core split on the ESP32-S3:
 *   - Core 1 (Arduino `loop()`): scans the keyboard, edits UI state (`DawState`),
 *     draws the LCD, and enqueues lightweight `AudioCmd` messages into `_cmdQueue`.
 *   - Core 0 (`PondAudio` FreeRTOS task): owns all AMY calls, the block-quantized (2.9 ms)
 *     4-track sequencer, and the ES8311/I2S mono speaker handoff.
 *
 * Because only Core 0 ever mutates AMY state or the sequencer's copy of the pattern,
 * there are NO audio-path mutexes—commands arrive through a non-blocking FreeRTOS queue.
 */

#pragma once

#include "daw_types.h"
#include "drive.h"
#include "fx_bus.h"
#include "lofi.h"
#include "spsc_queue.h"
#ifndef POND_PLATFORM_LINUX
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <driver/i2s_std.h>
#endif
#include <atomic>


namespace pond {

/**
 * @brief Dedicated Core 0 DSP + Sequencer host for Pond.
 *
 * All public methods (except `begin()`) are thread-safe wrappers meant to be called
 * from Core 1. They package parameters into an `AudioCmd` struct and push it onto
 * the FreeRTOS command queue (`_cmdQueue`) without blocking.
 */
class AudioEngine {
public:
    /**
     * @brief Copies initial DAW state, configures audio hardware, and starts the audio engine.
     * @param initialState Snapshot of tracks, pattern, BPM, swing, volume, and output mode.
     * @return true if the audio backend started successfully.
     */
    bool begin(const DawState& initialState);

    /** @brief Cleanly stops the audio stream and AMY engine (used on desktop exit). */
    void end();

    // -------------------------------------------------------------------------
    // Thread-safe Core 1 -> Core 0 command helpers (non-blocking queue sends)
    // -------------------------------------------------------------------------

    /** @brief Enqueues a raw `AudioCmd` onto `_cmdQueue` (non-blocking, timeout = 0). */
    bool sendCmd(const AudioCmd& cmd);

    /** @brief Triggers a live MIDI note on `track` (0..3) with velocity in [0.0, 1.0]. */
    void noteOn(uint8_t track, uint8_t note, float velocity = 0.85f, bool fromMidi = false);

    /** @brief Releases a live MIDI note on `track` (0..3). */
    void noteOff(uint8_t track, uint8_t note, bool fromMidi = false);

    /** @brief Plays the note or chord of a step for a moment, to hear it while editing. */
    void previewStep(uint8_t track, const MelodicStep& step);

    /** @brief Panic: silences every AMY synth channel (1, 2, 3, 10) immediately. */
    void allNotesOff();

    /** @brief Switches a melodic track's synth engine (Juno/DX7/Piano) and preset index. */
    void setTrackPatch(uint8_t track, EngineType engine, uint8_t patchIdx);

    /** @brief Sets hardware speaker master volume (`vol` clamped to [0.0, 1.0]). */
    void setMasterVolume(float vol);

    /** @brief Sets sequencer tempo in BPM (valid range: 40..240). */
    void setBpm(uint16_t bpm);

    /** @brief Sets 16th-note shuffle/swing percentage (50 = straight, up to 75 = heavy swing). */
    void setSwing(uint8_t swingPct);

    /** @brief Explicitly sets sequencer transport state (true = play from step 0, false = stop). */
    void setTransport(bool play);

    /** @brief Stops sequencer playback, resets playhead to step 0, and silences active seq notes. */
    void stopTransport();

    /** @brief Mutes or unmutes a track (silencing any held sequencer note if muted). */
    void setTrackMute(uint8_t track, bool muted);

    /** @brief Sets any track or global parameter (`track` is ignored for globals). `quiet` = never sent as a CC. */
    void setParam(uint8_t track, ParamId id, float value, bool quiet = false);

    /** @brief Returns a melodic track's `PF_FILTER` or `PF_ADSR` group to its factory patch sound. */
    void resetParams(uint8_t track, uint8_t group);

    /**
     * @brief Frees the RAM of all melodic sounds and effects, before loading a song.
     *
     * Without it, the old and the new sounds are in memory together for a moment, and with big ones there
     * is not enough room. Call `setTrackPatch()` on every track right after.
     */
    void unloadSong();

    /** @brief Allocates the memory of the effects that are about to be used. See `takeFxLowRam()`. */
    void prepareFx(bool delay, bool reverb);

    /** @brief True once after `prepareFx()` found too little RAM. */
    bool takeFxLowRam() { return _fxLowRam.exchange(false, std::memory_order_relaxed); }

    /** @brief True once after a sound was too big for the free RAM. AMY then leaves some of its voices silent. */
    bool takeSoundLowRam() { return _soundLowRam.exchange(false, std::memory_order_relaxed); }

    /** @brief Sets the active 8-slot pattern bank (double-buffered between cores). */
    void setPatternBank(const PatternBank* pat);

    /** @brief Queues a pattern index (0..7, or -1 to cancel) to switch to at the next bar. */
    void setQueuedPattern(int8_t pat);

    /** @brief Returns the currently pending queued pattern on Core 0 (-1 if none). */
    int8_t queuedPattern() const { return _queuedPattern.load(std::memory_order_relaxed); }

    /** @brief Jumps to an arrangement row at the next bar, or starts there if stopped (-1 to cancel). */
    void setQueuedRow(int8_t row) { _queuedRow.store(row, std::memory_order_release); }
    int8_t queuedRow() const { return _queuedRow.load(std::memory_order_relaxed); }

    /** @brief Keeps the playhead on its row after rows were added (+1) or removed (-1) above it. */
    void shiftSongRow(int8_t delta) { _songRowShift.fetch_add(delta, std::memory_order_acq_rel); }

    /** @brief Sets single-pattern loop lock (true = repeat current slot, false = cycle enabled slots). */
    void setLoopSingle(bool loop);

    /** @brief Skips the next step for a melodic track (we need this to suppress flams during Live REC). */
    void skipNextStepOnce(uint8_t track, uint8_t step, uint8_t drumLaneMask = 0);

    /** @brief Updates MIDI-OUT transmission flags (`MidiOutFlags` bitmask) atomically. */
    void setMidiOutFlags(uint8_t flags);

    /** @brief Updates per-track MIDI route (`INT`/`EXT`/`BOTH`) & channel (`0..15`) atomically. */
    void setMidiTrackMap(uint32_t packedMap);

    /** @brief Pops one queued MIDI-OUT message emitted by the audio/sequencer core (wait-free). */
    bool popMidiOut(MidiOutMsg& out);


    /**
     * @brief Read-only access to live Core 0 -> Core 1 telemetry (VU peaks, playhead, CPU load).
     *
     * Core 0 writes fields continuously and Core 1 reads them for the GUI; fields are
     * `volatile` scalar values where an occasional 1-frame stale read is harmless.
     */
    const AudioTelemetry& telemetry() const { return _telemetry; }

private:
#ifndef POND_PLATFORM_LINUX
    /** @brief Static FreeRTOS task trampoline that casts `arg` back to `AudioEngine*`. */
    static void audioTaskEntry(void* arg);

    /** @brief Infinite Core 0 audio loop: drain commands -> step sequencer -> render AMY -> push I2S. */
    void audioTaskLoop();

    /** @brief Starts the Cardputer ADV's ES8311 audio chip and the hardware queue that feeds it. */
    bool configureSpeaker();
#else
    /** @brief Pulls stereo int16 PCM blocks for the Linux `miniaudio` callback thread. */
    void renderStereoFrames(int16_t* outStereo, uint32_t frameCount);

    /** @brief Static `miniaudio` data callback trampoline. */
    static void linuxAudioCallback(void* pDevice, void* pOutput, const void* pInput, uint32_t frameCount);
#endif

    /** @brief Shared per-block DSP step: drains commands, ticks sequencer, renders 1 AMY block, updates telemetry. */
    int16_t* renderOneBlock();

    /** @brief Initializes AMY inside the Core 0 task, loads the 808 kit + 3 synth tracks, and plays the boot chime. */
    void initAmy();

    /** @brief Executes a single dequeued `AudioCmd` on Core 0. */
    void applyCmd(const AudioCmd& cmd);

    /** @brief Configures AMY synth channel (1..3) with voice count and patch number for a melodic track. */
    void configureSynthTrack(uint8_t track, EngineType engine, uint8_t patchIdx);

    /** @brief Captures osc 0's factory filter and amp ADSR state right after a patch settles in `amy_update()`. */
    void snapshotFactoryFilter(uint8_t track);

    /** @brief Restores osc 0's snapshotted factory filter state immediately (0 ms dropout, no patch reload). */
    void restoreFactoryFilter(uint8_t track);

    /** @brief Sends `_tracks[track]`'s live filter type, cutoff Hz, and Q resonance to AMY osc 0. */
    void applyTrackFilter(uint8_t track);

    /** @brief Restores osc 0's snapshotted factory amp envelope (`eg0`, or `eg1` on DX7 `ALGO` patches). */
    void restoreFactoryAdsr(uint8_t track);

    /** @brief Sends `_tracks[track]`'s live ADSR breakpoints to AMY osc 0 (`eg0` on Juno/Piano, `eg1` on DX7). */
    void applyTrackAdsr(uint8_t track);

    /** @brief Stores a knob value and applies it unless motion or the LFO currently drives that parameter. */
    void setParamValue(uint8_t track, uint8_t id, float value);

    /** @brief Knob value of `id`, or the factory patch's value while the filter is not overridden. */
    float baseValue(uint8_t track, uint8_t id) const;

    /** @brief Copies `baseValue()` into `_eff` for every parameter nothing is modulating. */
    void syncEffective(uint8_t track);

    /** @brief Sends the AMY state behind the given `ParamFlags` groups from `_eff`. */
    void applyParamGroups(uint8_t track, uint8_t groups);

    /** @brief Moves the knobs shared by all tracks along their automation. */
    void tickGlobalMotion();

    /** @brief Moves motion lanes and LFOs forward (one track per block, i.e. ~86 updates/s each). */
    void tickModulation();

    /** @brief Value of a motion lane at the playhead, gliding between neighbouring recorded steps. */
    bool motionValue(const MotionLane& lane, float& out) const;

    /** @brief Sets the 3-band EQ of one track's AMY bus. */
    static void setBusEq(uint8_t bus, float lowDb, float midDb, float highDb);

    /**
     * @brief Writes osc 0's filter on every voice of a track (`freqHz` 0 = leave cutoff alone).
     *
     * Goes straight to AMY's oscillator state: LFOs do this constantly, and an `amy_event` costs up to
     * ~500 us on the ESP32-S3. Safe because only this thread applies events and starts rendering.
     */
    void writeFilter(uint8_t track, uint8_t type, float freqHz, float q, float envOctaves = 0.0f);

    /** @brief AMY per-bus hook: applies the track level, collects the FX sends and mixes the wet signal into the last bus. */
    static void busHook(uint16_t bus, int32_t* buf, uint16_t len);

    /** @brief Maps `_masterVol` (0..1) through a perceptual curve into AMY's pre-clipper bus volume. */
    void applyMasterVolume();

    /** @brief Switches a track between MONO and POLY, keeping its sound. */
    void setMono(uint8_t track, bool mono);

    /** @brief Voices of melodic `track`: 1 = MONO, a new note cuts the old one. */
    uint8_t voicesForTrack(uint8_t track) const;

    /** @brief Maps Pond track index (0..3) to AMY synth/MIDI channel (1, 2, 3, 10). */
    uint8_t synthChannelForTrack(uint8_t track) const;

    /** @brief Maps Pond track index (0..3) to its configured 0-based MIDI OUT channel (0..15). */
    uint8_t midiChannelForTrack(uint8_t track) const;

    /** @brief Maps Pond track index (0..3) to the `MidiPort` mask its notes are sent to. */
    uint8_t midiPortsForTrack(uint8_t track) const;

    /** @brief Returns the configured `TrackOutRoute` (`ROUTE_INT`, `ROUTE_EXT`, `ROUTE_BOTH`) for `track`. */
    TrackOutRoute midiRouteForTrack(uint8_t track) const;

    /** @brief Silences (AMY + external) every track whose MIDI route/channel or OUT flags just changed. */
    void releaseReroutedTracks();

    /** @brief Sends the CCs of `track` whose knob or automation moved. `target` holds the automated values in `mask`. */
    void sendMovedCcs(uint8_t track, const float* target, uint32_t mask);

    /** @brief Enqueues a raw 1..3-byte MIDI message into `_midiOutQueue` (non-blocking). */
    void pushMidiOut(uint8_t len, uint8_t b0, uint8_t b1 = 0, uint8_t b2 = 0, uint8_t ports = MIDI_PORT_BOTH);

    /** @brief Advances the drift-free sequencer clock and melodic note gates by `samplesRendered` frames. */
    void advanceSequencer(uint32_t samplesRendered);

    /** @brief Fires all melodic notes and drum hits scheduled for `step` (0..15). */
    void triggerStep(uint8_t step);

    /** @brief Advances to the next pattern in the bank, if enabled. */
    void advancePattern(bool advance, bool loop);
    /** @brief Picks the arrangement's next bar. Returns false when the song is over. */
    bool advanceSong(const PatternBank& bank, bool advance);
    /** @brief Stops the sequencer, rewinds to the start and releases its notes. */
    void hardStop();
    /** @brief A sequencer note that is sounding, and how long until it must be released. */
    struct HeldNote {
        int8_t note = -1; ///< MIDI note, or -1 when the slot is free
        int32_t samplesLeft = 0;
        bool fromLastStep = false; ///< Started by the last step that had notes: a slide starts from these
    };

    /** @brief Creates the drum track's eight sounds in AMY. */
    void setupDrumKit();

    /** @brief How far a kick pushes the other tracks down right now: 1 when it hits, back to 0 in 3/4 of a beat. */
    float kickDip() const;

    /** @brief Runs the old record player over the finished block. */
    void applyLofi(int16_t* samples);

    /** @brief The gain that `applyMasterVolume()` asks AMY for. */
    float masterGain() const;

    /** @brief Hits one drum. `velocity` is 0..1, more is cut to 1. */
    void playDrum(int lane, float velocity);

    /** @brief Starts a note from the keyboard or MIDI IN. On the drum track, notes without a sound are ignored. */
    void playLiveNote(uint8_t track, uint8_t note, float velocity);

    /** @brief Audio frames that a note starting on `step` lasts, given its `MelodicStep::gate`. */
    double noteDurationSamples(uint8_t step, uint8_t gate) const;

    /** @brief Sends note-off to AMY, and to MIDI OUT if `midiFlag` (`MIDI_FLAG_OUT_SEQ` or `_LIVE`) is on. */
    void sendNoteOff(uint8_t track, int8_t note, uint8_t midiFlag);

    /** @brief Releases one sequencer note and frees its slot. */
    void releaseHeldNote(uint8_t track, HeldNote& held);

    /** @brief Releases every sequencer note of `track`. */
    void releaseSeqNotes(uint8_t track);

    /** @brief Returns a free slot for `note`. Releases the same note, or the one closest to its end if all are busy. */
    HeldNote& makeRoomForNote(uint8_t track, int8_t note);

    /** @brief Plays the note or chord of a sequencer step. */
    void playStep(uint8_t track, uint8_t step, const MelodicStep& notes);

    /** @brief Sends one sequencer note-on to AMY and to MIDI OUT. */
    void startSeqNote(uint8_t track, uint8_t note, bool accent);

    /** @brief The MIDI OUT half of `sendNoteOff()`. */
    void sendMidiNoteOff(uint8_t track, int8_t note, uint8_t midiFlag);

    /** @brief Sets how long AMY takes to glide to the next note. 0 = no glide. */
    void setPortamento(uint8_t track, uint16_t ms);

    /** @brief Sends note-off to AMY for whichever SEQ audition preview note is held on melodic `track`. */
    void releasePreviewNote(uint8_t track);

    /** @brief Ticks per-track SEQ audition preview gate timers (runs even when transport is stopped). */
    void advancePreviewGates(uint32_t samplesRendered);

    /** @brief Computes exact length of `step` in audio frames (samples), applying `_bpm` and `_swingPct`. */
    double stepDurationSamples(uint8_t step) const;

    /** @brief Snapshot of a track's factory osc 0 filter settings for zero-dropout `Shift+x` reset. */
    struct FactoryFilter {
        uint8_t filterType = 0;
        float freqHz = 0.0f;
        float resonance = 0.7f;
        bool hasFreq = false;
        bool valid = false;
    };

    /** @brief Snapshot of a track's factory osc 0 amp envelope for zero-dropout ADSR reset. */
    struct FactoryAdsr {
        static constexpr uint8_t MAX_SNAP_BPS = 8;
        bool useEg1 = false;   ///< True on DX7 `ALGO` patches where `eg0` is the pitch envelope (`eg1` is free for amp ADSR).
        float ampEg0 = 1.0f;
        float ampEg1 = 0.0f;
        uint8_t egType = 0;
        bool hasEgType = false;
        uint8_t bpCount = 0;
        uint32_t bpTimesMs[MAX_SNAP_BPS] = {0};
        float bpValues[MAX_SNAP_BPS] = {0.0f};
        bool valid = false;
    };

    SpscQueue<AudioCmd, 128> _cmdQueue;      ///< Wait-free SPSC queue carrying `AudioCmd` from UI -> Audio.
    SpscQueue<MidiOutMsg, 128> _midiOutQueue;///< Wait-free SPSC queue carrying `MidiOutMsg` from Audio -> UI.
    std::atomic<uint8_t> _midiOutFlags{0};   ///< Active `MidiOutFlags` bitmask (seq notes, live notes, clock).
    std::atomic<uint32_t> _midiTrackMap{0};  ///< Bit-packed per-track `(ports<<6)|(route<<4)|ch` (8 bits per track).
    uint8_t _appliedMidiFlags = 0;           ///< Audio-thread copy of `_midiOutFlags` as of the last block.
    uint8_t _ccSent[NUM_TRACKS][CC_PARAM_COUNT]; ///< Last value the other gear knows per knob, or 0xFF.
    uint32_t _appliedMidiMap = 0;            ///< Audio-thread copy of `_midiTrackMap` as of the last block.
    bool _initialized = false;               ///< True once `begin()` has initialized the engine.
#ifndef POND_PLATFORM_LINUX
    TaskHandle_t _taskHandle = nullptr;    ///< Handle to the pinned `PondAudio` FreeRTOS task.
#else
    void* _maDevice = nullptr;             ///< Heap-allocated `ma_device*` for Linux audio playback.
#endif
    AudioTelemetry _telemetry = {};        ///< Shared volatile telemetry written by Audio, read by UI.

    // Core 0 owned playback state (mutated exclusively inside PondAudio task)
    TrackConfig _tracks[NUM_TRACKS];       ///< Core 0 mirror of each track's engine, patch, mute, and volume.
    FactoryFilter _factoryFilter[NUM_MELODIC_TRACKS];           ///< Factory osc 0 filter state per melodic track.
    FactoryAdsr _factoryAdsr[NUM_MELODIC_TRACKS];               ///< Factory osc 0 amp envelope per melodic track.
    bool _pendingFilterSnapshot[NUM_MELODIC_TRACKS] = {false, false, false}; ///< Capture after next `amy_update()`.
    std::atomic<const PatternBank*> _patternBankPtr{nullptr}; ///< pointer to shared pattern bank (double-buffered between cores)
    std::atomic<int8_t> _queuedPattern{-1};                   ///< next pattern in queue (-1 if none; no `const` so exchange/store work)
    std::atomic<bool> _loopSingle{false};                     ///< true = repeat current pattern, false = cycle enabled slots
    uint8_t _currentPlayPattern = 0;                          ///< Index of the pattern currently playing (0..NUM_PATTERNS-1).
    std::atomic<int8_t> _queuedRow{-1};    ///< Arrangement row to jump to at the next bar (-1 if none)
    std::atomic<int8_t> _songRowShift{0};  ///< Rows added or removed above the playhead, not yet applied
    uint8_t _songRow = 0;                  ///< Arrangement row playing now
    uint8_t _songRepeat = 0;               ///< Repeats of that row already played
    bool _inSong = false;                  ///< The current bar came from the arrangement
    int8_t _barTranspose = 0;              ///< Transpose and mutes of the current bar
    uint8_t _barMutes = 0;

    // Modulation: `_eff` is what is really sounding (knob value, replaced by motion, moved by the LFO)
    float _eff[NUM_TRACKS][TRACK_PARAM_COUNT] = {};
    float _globals[GLOBAL_PARAM_COUNT] = {};    ///< Where the shared knobs were left
    float _effGlobals[GLOBAL_PARAM_COUNT] = {}; ///< Where they really are, moved by automation
    uint32_t _modMask[NUM_TRACKS] = {0};   ///< Bit `id` set while motion or the LFO drives that parameter.
    float _lfoPhase[NUM_TRACKS] = {0};
    float _lfoRandom[NUM_TRACKS] = {0};
    uint32_t _randomState = 0x2F6E2B1U;
    uint8_t _modTrack = 0;                 ///< Track handled by the next `tickModulation()`.
    float _busGain[NUM_TRACKS] = {0};      ///< Track level reached at the end of the last block.
    /** @brief `prepareFx()` on the audio thread. */
    void allocateFx(bool delay, bool reverb);
    std::atomic<bool> _fxLowRam{false};
    std::atomic<bool> _soundLowRam{false};
    FxBus _fx;
    TrackDrive _drive[NUM_TRACKS];
    Lofi _lofi;
    float _beatsSinceKick = 1000.0f;       ///< For `kickDip()`
    float _renderUsAvg = 0.0f;

    uint16_t _bpm = 120;                   ///< Current sequencer tempo in beats per minute.
    uint8_t _swingPct = 50;                ///< Swing ratio (50 = straight 50/50, 66 = triplet swing).
    float _masterVol = 0.40f;              ///< Master output volume [0.0, 1.0] (drives AMY pre-clipper bus gain).
    volatile bool _playing = false;        ///< True while the 16-step sequencer transport is running.

    uint8_t _currentStep = 0;              ///< Currently playing sequencer step (0..15).
    double _sampleAccum = 0.0;             ///< Fractional audio-frame accumulator for drift-free step timing.
    double _midiClockAccum = 0.0;          ///< Fractional audio-frame accumulator for drift-free 24 PPQN clock.
    static constexpr uint8_t MAX_HELD_NOTES = VOICES_PER_TRACK;
    HeldNote _heldNotes[NUM_MELODIC_TRACKS][MAX_HELD_NOTES];   ///< Sequencer notes sounding now. Long ones may overlap.
    int8_t _monoLastNote[NUM_MELODIC_TRACKS]  = {-1, -1, -1};  ///< Last note-on pitch (protects 1-voice synths from stale note-offs).
    uint8_t _previewNotes[NUM_MELODIC_TRACKS][MAX_CHORD_NOTES] = {}; ///< Notes heard while editing in SEQ (0 = none).
    int32_t _previewRemain[NUM_MELODIC_TRACKS] = {0, 0, 0};    ///< Samples left until `_previewNotes[t]` are released.
    bool _seqSlideFromPrev[NUM_MELODIC_TRACKS] = {false, false, false}; ///< The last step that had notes slides into the next one.
    uint16_t _trackPortamento[NUM_MELODIC_TRACKS] = {0, 0, 0}; ///< Cached AMY `portamento_ms` per melodic track.

    // 1-shot Live REC flam-suppression masks (set when a live hit rounds forward to the next step)
    uint16_t _recSkipMelodic[NUM_MELODIC_TRACKS] = {0, 0, 0};  ///< Bit `step` skips melodic track `t` once.
    uint8_t _recSkipDrum[NUM_STEPS] = {0};                     ///< Bit `lane` skips drum lane on `step` once.

    static constexpr size_t MAX_BLOCK_SAMPLES = 256; ///< Frame capacity (128 frames used at BLOCK_SIZE_BITS=7).
#ifndef POND_PLATFORM_LINUX
    /** Blocks waiting in the speaker's queue. More hide longer slow moments, but keys are heard later: 6 are 17 ms. */
    static constexpr int SPEAKER_BLOCKS = 6;
    i2s_chan_handle_t _speaker = nullptr;
#else
    // Stereo leftover buffer when Linux audio daemon asks for non-multiple-of-128 frame counts
    int16_t _linuxLeftover[MAX_BLOCK_SAMPLES * 2] = {};
    size_t _linuxLeftoverOffset = 0;
    size_t _linuxLeftoverCount  = 0;
#endif
};

} // namespace pond
