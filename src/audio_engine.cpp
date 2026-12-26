/**
 * @file audio_engine.cpp
 * @brief Core 0 real-time audio engine implementation: AMY setup, command dispatch,
 *        sample-accurate 4-track sequencer, and I2S DMA output.
 *
 * Key concepts for reading this file:
 *   1. AMY event model: You never call "playNote()" directly inside AMY. Instead you create
 *      an `amy_event` initialized with `amy_default_event()` (which fills unset fields with
 *      "empty" sentinels), set only the fields you want to change (e.g., `synth`, `midi_note`,
 *      `velocity`), and submit it via `amy_add_event(&e)`. AMY renders those events into PCM
 *      samples the next time `amy_update()` is called.
 *   2. Drift-free block-quantized timing: Instead of `millis()`, the sequencer counts exact
 *      audio frames rendered (`AMY_BLOCK_SIZE = 128` frames = 2.902 ms at 44.1 kHz). Step
 *      triggers fire on 2.9 ms block boundaries with zero long-term tempo drift.
 *   3. Non-blocking Core 1 -> Core 0 messaging: Core 1 calls helpers like `noteOn()` or
 *      `setSynthParam()`, pushing an `AudioCmd` into FreeRTOS queue `_cmdQueue`.
 *      At the top of every 2.9 ms block, Core 0 drains `_cmdQueue` via `applyCmd()`.
 */

#include "audio_engine.h"
#include "platform_hal.h"

#ifdef POND_PLATFORM_LINUX
extern "C" {
#include "amy.h"
}
// Match AMY's `libminiaudio-audio.c` feature macros (implementation is compiled once there)
#define MA_NO_FLAC
#define MA_NO_MP3
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#define MA_NO_GENERATION
#include "miniaudio.h"
#include <stdio.h>
#else
#include <M5Cardputer.h>
#include <AMY-Arduino.h>
#endif
#include <math.h>
#include <string.h>

namespace pond {

/**
 * @brief Note on AMY (1.2.224) portamento safety:
 *   AMY's `reset_modosc()` does not initialize `mod_synthinfo::last_logfreq`. On multi-voice
 *   synths (`voices > 1`), a freshly allocated voice can have uninitialized `last_logfreq`
 *   (NaN/huge pitch) if portamento is enabled on its first note.
 *   On 1-voice synths (`T2 BASS`, `voices == 1`) with TB-303 slides, `glideIn` ONLY fires when
 *   `prevNote >= 0`—meaning the single voice has already rendered at least one block with
 *   `portamento_alpha == 0` and written a valid finite `last_logfreq`! So we safely enable
 *   real 65 ms AMY pitch glide on 1-voice tracks while using clean legato overlap on poly tracks.
 */
static constexpr uint16_t MONO_SLIDE_PORTAMENTO_MS = 65;

/**
 * @brief Default musical balance (base velocity) for each of the 8 drum lanes on Track 4.
 *
 * Multiplied by `0.85` (normal hit) or `1.25` (accented hit) and by Track 4's volume
 * before being sent to AMY's 808 GM drum kit. Keeps hi-hats and maracas softer than kicks/snares.
 */
static const float DRUM_BASE_VEL[NUM_DRUM_LANES] = {
    0.92f, // BD - Bass Drum (Kick)
    0.85f, // SD - Snare Drum
    0.76f, // CP - Hand Clap
    0.55f, // CH - Closed Hi-Hat
    0.66f, // OH - Open Hi-Hat
    0.78f, // LT - Low Tom
    0.65f, // CB - Cowbell
    0.55f  // MA - Maracas / Shaker
};

#ifndef POND_PLATFORM_LINUX
/**
 * @brief Configures the Cardputer ADV's ES8311 mono DAC & I2S1 DMA stream.
 *
 * Hardware pinout on M5Stack Cardputer ADV (`board_M5CardputerADV = 25`):
 *   - I2S1 BCK = GPIO 41, WS (LRCLK) = GPIO 43, DOUT = GPIO 42 (MCLK unused).
 *   - ES8311 (I2C addr 0x18) is a single-DAC mono codec feeding both the speaker amp and 3.5 mm jack,
 *     so we always stream lean 1-channel mono DMA (256 bytes/block).
 *   - `task_pinned_core = 0`: M5Speaker's mixer/DMA feeder task must NOT share Core 1 with `PondAudio`.
 *     At equal priority (2) FreeRTOS never preempts the AMY render loop for it, so once the sequencer
 *     loads the audio core the DMA ring runs dry (noise, then stall). On Core 0 it only yields to
 *     AMY's helper render task (which sleeps after its half of each block), and its priority 2 still
 *     outranks Arduino `loop()` (priority 1), so UI work can never starve audio output.
 */
void AudioEngine::configureSpeaker() {
    if (M5Cardputer.Speaker.isRunning()) {
        M5Cardputer.Speaker.end();
    }
    auto spk = M5Cardputer.Speaker.config();
    spk.pin_bck = 41;
    spk.pin_ws = 43;
    spk.pin_data_out = 42;
    spk.pin_mck = I2S_PIN_NO_CHANGE;
    spk.i2s_port = I2S_NUM_1;
    spk.sample_rate = AMY_SAMPLE_RATE;
    spk.stereo = false;         // ES8311 has a single mono DAC
    spk.magnification = 8;      // Exact ~1.0x unity pass-through in mono at setVolume(255) (16 would double & clip!)
    spk.task_pinned_core = 0;   // Keep M5Speaker's mixer OFF the PondAudio core (see above)
    spk.dma_buf_len = AMY_BLOCK_SIZE;
    spk.dma_buf_count = 3;
    M5Cardputer.Speaker.config(spk);
    M5Cardputer.Speaker.begin();
    //M5Cardputer.Speaker.setVolume(static_cast<uint8_t>(_masterVol * 255.0f));
    // Leave M5Speaker at unity (255); Master Volume drives AMY's pre-clipper bus gain (`e.volume`)
    // so lowering volume gives real headroom before soft-clipping and smoothly ramps without clicks.
    M5Cardputer.Speaker.setVolume(255);
    M5Cardputer.Speaker.setAllChannelVolume(255);
    M5Cardputer.Speaker.setChannelVolume(0, 255);
}
#endif // !POND_PLATFORM_LINUX

/**
 * @brief Initializes audio engine state and starts the platform audio thread/callback.
 */
bool AudioEngine::begin(const DawState& initialState) {
    // Snapshot initial UI state into the audio engine's private working copy
    for (int t = 0; t < NUM_TRACKS; ++t) {
        _tracks[t] = initialState.tracks[t];
    }
    _patternBankPtr.store(&initialState.patterns[initialState.patternIdx], std::memory_order_release);
    _queuedPattern.store(initialState.queuedPattern, std::memory_order_release);
    _loopSingle.store(initialState.loopSinglePattern, std::memory_order_release);
    _currentPlayPattern = initialState.currentPlayPattern;
    _telemetry.playingPattern = _currentPlayPattern;

    _bpm = initialState.bpm;
    _swingPct = initialState.swingPct;
    _masterVol = initialState.masterVol;

    _cmdQueue.clear();
    _midiOutQueue.clear();
    _midiOutFlags.store(midiConfigToOutFlags(initialState.midi), std::memory_order_relaxed);
    _midiTrackMap.store(packMidiTrackMap(initialState.midi), std::memory_order_relaxed);
    _appliedMidiFlags = _midiOutFlags.load(std::memory_order_relaxed);
    _appliedMidiMap = _midiTrackMap.load(std::memory_order_relaxed);
    _telemetry.blockUs = (uint32_t)((1000000ULL * AMY_BLOCK_SIZE) / AMY_SAMPLE_RATE);
    _telemetry.bootStage = 0;

#ifndef POND_PLATFORM_LINUX
    // Grove Port A (G1/G2) is left untouched here so it stays dedicated to UART MIDI.
    configureSpeaker();
    _initialized = true;

    // Pin dedicated AMY audio + sequencer task exclusively to Core 1:
    //   - Stack: 20480 bytes (20 KB) — AMY's init & patch parser need generous stack headroom
    //   - Priority: 2 — above idle (0) and Arduino loop (1), keeping audio stutter-free
    //   - Core ID: 1 — AMY's multicore helper render task is hard-pinned to Core 0
    //     (`AMY_RENDER_TASK_COREID` in amy.h), so PondAudio must live on the other core.
    //     The UI loop, M5Speaker task and hardware ISRs all sit on Core 0 (`-DARDUINO_RUNNING_CORE=0`).
    BaseType_t ok = xTaskCreatePinnedToCore(
        audioTaskEntry,
        "PondAudio",
        20480,
        this,
        2,
        &_taskHandle,
        1
    );
    if (ok != pdPASS) {
        _initialized = false;
        return false;
    }
    return true;
#else
    _linuxLeftoverOffset = 0;
    _linuxLeftoverCount = 0;
    initAmy();

    auto* dev = new ma_device{};
    ma_device_config devCfg = ma_device_config_init(ma_device_type_playback);
    devCfg.playback.format   = ma_format_s16;
    devCfg.playback.channels = 2; // Full stereo on Linux Desktop & Cardputer Zero
    devCfg.sampleRate        = AMY_SAMPLE_RATE;
    devCfg.periodSizeInFrames = AMY_BLOCK_SIZE;
    devCfg.periods           = 3;
    devCfg.dataCallback      = reinterpret_cast<ma_device_data_proc>(&AudioEngine::linuxAudioCallback);
    devCfg.pUserData         = this;

    if (ma_device_init(nullptr, &devCfg, dev) != MA_SUCCESS) {
        fprintf(stderr, "[Pond] miniaudio: failed to initialize playback device\n");
        delete dev;
        return false;
    }
    _maDevice = dev;
    _initialized = true;

    if (ma_device_start(dev) != MA_SUCCESS) {
        fprintf(stderr, "[Pond] miniaudio: failed to start playback device\n");
        ma_device_uninit(dev);
        delete dev;
        _maDevice = nullptr;
        _initialized = false;
        return false;
    }
    return true;
#endif
}

void AudioEngine::end() {
#ifdef POND_PLATFORM_LINUX
    if (_maDevice) {
        auto* dev = static_cast<ma_device*>(_maDevice);
        ma_device_uninit(dev);
        delete dev;
        _maDevice = nullptr;
    }
    if (_initialized) {
        amy_stop();
        _initialized = false;
    }
#endif
}

void AudioEngine::setPatternBank(const PatternBank* pat) {
    _patternBankPtr.store(pat, std::memory_order_release);
}

void AudioEngine::setQueuedPattern(int8_t queuedPat) {
    _queuedPattern.store(queuedPat, std::memory_order_release);
}

void AudioEngine::setLoopSingle(bool loop) {
    _loopSingle.store(loop, std::memory_order_release);
}

// =============================================================================
// Core 1 -> Core 0 thread-safe command enqueue helpers
// =============================================================================

/**
 * @brief Pushes an `AudioCmd` into `_cmdQueue` with 0-tick timeout (never blocks Core 1).
 * @return true if enqueued, false if the queue was full or not yet initialized.
 */
bool AudioEngine::sendCmd(const AudioCmd& cmd) {
    if (!_initialized) return false;
    return _cmdQueue.push(cmd);
}

void AudioEngine::noteOn(uint8_t track, uint8_t note, float velocity, bool fromMidi) {
    AudioCmd c = {};
    c.type = CMD_NOTE_ON;
    c.synth = fromMidi ? 1 : 0; // Suppresses MIDI-OUT echo loop when note originated from MIDI IN
    c.paramA = track;
    c.note = note;
    c.value = velocity;
    sendCmd(c);
}

void AudioEngine::noteOff(uint8_t track, uint8_t note, bool fromMidi) {
    AudioCmd c = {};
    c.type = CMD_NOTE_OFF;
    c.synth = fromMidi ? 1 : 0;
    c.paramA = track;
    c.note = note;
    sendCmd(c);
}

void AudioEngine::previewNote(uint8_t track, uint8_t note, float velocity, uint16_t durationMs) {
    AudioCmd c = {};
    c.type = CMD_PREVIEW_NOTE;
    c.paramA = track;
    c.note = note;
    c.paramB = durationMs;
    c.value = velocity;
    sendCmd(c);
}

void AudioEngine::allNotesOff() {
    AudioCmd c = {};
    c.type = CMD_ALL_NOTES_OFF;
    sendCmd(c);
}

void AudioEngine::setTrackPatch(uint8_t track, EngineType engine, uint8_t patchIdx) {
    AudioCmd c = {};
    c.type = CMD_SET_TRACK_PATCH;
    c.paramA = track;
    // Bit-pack two uint8_t values into uint16_t paramB: [high byte = engine | low byte = patchIdx]
    c.paramB = (static_cast<uint16_t>(engine) << 8) | patchIdx;
    sendCmd(c);
}

void AudioEngine::skipNextStepOnce(uint8_t track, uint8_t step, uint8_t drumLaneMask){
    AudioCmd c = {};
    c.type = CMD_SKIP_STEP_ONCE;
    c.paramA = track;
    c.paramB = step;
    c.note = drumLaneMask;
    sendCmd(c);

}

void AudioEngine::setMidiOutFlags(uint8_t flags) {
    _midiOutFlags.store(flags, std::memory_order_relaxed);
}

void AudioEngine::setMidiTrackMap(uint32_t packedMap) {
    _midiTrackMap.store(packedMap, std::memory_order_relaxed);
}

bool AudioEngine::popMidiOut(MidiOutMsg& out) {
    return _midiOutQueue.pop(out);
}

uint8_t AudioEngine::midiChannelForTrack(uint8_t track) const {
    if (track >= NUM_TRACKS) return 0;
    uint32_t packed = _midiTrackMap.load(std::memory_order_relaxed);
    return static_cast<uint8_t>((packed >> (track * 8)) & 0x0FU);
}

TrackOutRoute AudioEngine::midiRouteForTrack(uint8_t track) const {
    if (track >= NUM_TRACKS) return ROUTE_INT;
    uint32_t packed = _midiTrackMap.load(std::memory_order_relaxed);
    uint8_t rt = static_cast<uint8_t>((packed >> (track * 8 + 4)) & 0x03U);
    return (rt < ROUTE_COUNT) ? static_cast<TrackOutRoute>(rt) : ROUTE_INT;
}

void AudioEngine::pushMidiOut(uint8_t len, uint8_t b0, uint8_t b1, uint8_t b2) {
    MidiOutMsg msg = {len, b0, b1, b2};
    _midiOutQueue.push(msg); // Wait-free; silently drops if UI hasn't drained yet
}

void AudioEngine::releaseReroutedTracks() {
    const uint8_t flags = _midiOutFlags.load(std::memory_order_relaxed);
    const uint32_t map = _midiTrackMap.load(std::memory_order_relaxed);
    if (flags == _appliedMidiFlags && map == _appliedMidiMap) return;

    // A held note's note-off would follow the NEW route and never reach where its note-on went
    constexpr uint8_t NOTE_FLAGS = MIDI_FLAG_OUT_SEQ | MIDI_FLAG_OUT_LIVE;
    const bool notesOutDisabled = (_appliedMidiFlags & ~flags & NOTE_FLAGS) != 0;
    for (uint8_t t = 0; t < NUM_TRACKS; ++t) {
        const uint8_t was = static_cast<uint8_t>(_appliedMidiMap >> (t * 8));
        const uint8_t now = static_cast<uint8_t>(map >> (t * 8));
        if (was == now && !notesOutDisabled) continue;
        if ((_appliedMidiFlags & NOTE_FLAGS) && ((was >> 4) & 0x03U) != ROUTE_INT) {
            pushMidiOut(3, static_cast<uint8_t>(0xB0U | (was & 0x0FU)), 123, 0); // CC 123 All Notes Off
        }
        if (was != now) {
            amy_event off = amy_default_event();
            off.synth = synthChannelForTrack(t);
            off.velocity = 0.0f;
            amy_add_event(&off);
        }
    }
    _appliedMidiFlags = flags;
    _appliedMidiMap = map;
}

// void AudioEngine::setMelodicStep(uint8_t track, uint8_t step, const MelodicStep& st, bool skipOnce) {
//     AudioCmd c = {};
//     c.type = CMD_SET_MELODIC_STEP;
//     // Bit 7 of paramA carries the 1-shot Live REC flam-suppression flag
//     c.paramA = static_cast<uint8_t>((track & 0x7F) | (skipOnce ? 0x80 : 0x00));
//     // Bit-pack [high byte = step (0..15) | low byte = MIDI note (0 = rest)]
//     c.paramB = (static_cast<uint16_t>(step) << 8) | st.note;
//     c.note = st.gate;   // Reuses `note` byte to carry gate length (1..4)
//     c.synth = st.flags; // Reuses `synth` byte to carry StepFlags (STEP_ACCENT / STEP_SLIDE)
//     sendCmd(c);
// }

// void AudioEngine::setDrumStep(uint8_t step, uint8_t hitMask, uint8_t accentMask, uint8_t skipLaneMask) {
//     AudioCmd c = {};
//     c.type = CMD_SET_DRUM_STEP;
//     c.paramA = step;
//     c.note = skipLaneMask; // 1-shot Live REC flam-suppression lane mask
//     // Bit-pack [high byte = 8-lane accent bitmask | low byte = 8-lane hit bitmask]
//     c.paramB = (static_cast<uint16_t>(accentMask) << 8) | hitMask;
//     sendCmd(c);
// }

// void AudioEngine::clearTrack(uint8_t track, uint8_t drumLane) {
//     AudioCmd c = {};
//     c.type = CMD_CLEAR_TRACK;
//     c.paramA = track;
//     c.paramB = drumLane;
//     sendCmd(c);
// }

void AudioEngine::setMasterVolume(float vol) {
    AudioCmd c = {};
    c.type = CMD_SET_VOLUME;
    c.value = vol;
    sendCmd(c);
}

void AudioEngine::setBpm(uint16_t bpm) {
    AudioCmd c = {};
    c.type = CMD_SET_BPM;
    c.paramB = bpm;
    sendCmd(c);
}

void AudioEngine::setSwing(uint8_t swingPct) {
    AudioCmd c = {};
    c.type = CMD_SET_SWING;
    c.paramB = swingPct;
    sendCmd(c);
}

void AudioEngine::setTransport(bool play) {
    AudioCmd c = {};
    c.type = CMD_TRANSPORT_SET;
    c.paramA = play ? 1 : 0;
    sendCmd(c);
}

void AudioEngine::stopTransport() {
    AudioCmd c = {};
    c.type = CMD_TRANSPORT_STOP;
    sendCmd(c);
}

void AudioEngine::setTrackMute(uint8_t track, bool muted) {
    AudioCmd c = {};
    c.type = CMD_SET_TRACK_MUTE;
    c.paramA = track;
    c.paramB = muted ? 1 : 0;
    sendCmd(c);
}

void AudioEngine::setTrackVolume(uint8_t track, float vol) {
    AudioCmd c = {};
    c.type = CMD_SET_TRACK_VOL;
    c.paramA = track;
    c.value = vol;
    sendCmd(c);
}

void AudioEngine::setSynthParam(uint8_t track, SynthParam param, float value) {
    AudioCmd c = {};
    c.type = CMD_SET_SYNTH_PARAM;
    c.paramA = track;
    c.paramB = static_cast<uint16_t>(param);
    c.value = value;
    sendCmd(c);
}

// =============================================================================
// Core 0 internal methods (ONLY ever executed inside the `PondAudio` task)
// =============================================================================

#ifndef POND_PLATFORM_LINUX
/**
 * @brief FreeRTOS C-style task entry trampoline.
 *
 * FreeRTOS `xTaskCreatePinnedToCore` expects a plain function pointer `void (*)(void*)`,
 * not a C++ member function. Passing `this` as `arg` lets us jump straight into
 * `audioTaskLoop()` on the `AudioEngine` instance.
 */
void AudioEngine::audioTaskEntry(void* arg) {
    static_cast<AudioEngine*>(arg)->audioTaskLoop();
}
#endif

/**
 * @brief Maps Pond's 0-based track index to AMY's 1-based MIDI/synth channel.
 *
 *   Track 0 (LEAD)  -> Synth 1
 *   Track 1 (BASS)  -> Synth 2
 *   Track 2 (KEYS)  -> Synth 3
 *   Track 3 (DRUMS) -> Synth 10 (`AMY_MIDI_CHANNEL_DRUMS`, standard General MIDI drums channel)
 */
uint8_t AudioEngine::synthChannelForTrack(uint8_t track) const {
    switch (track) {
        case 0: return 1;
        case 1: return 2;
        case 2: return 3;
        case 3: return AMY_MIDI_CHANNEL_DRUMS; // 10
        default: return 1;
    }
}

uint8_t AudioEngine::voicesForTrack(uint8_t track) const {
    if (track >= NUM_MELODIC_TRACKS) return 1;
    const TrackConfig& tr = _tracks[track];
    if (tr.engine == ENGINE_PIANO && (tr.patchIdx % 4) == 3) {
        // Patch 256 (partial grand) uses 25 oscs/voice: T0=2v, T1=1v, T2=1v -> max 4*25 + 38 drums = 138 oscs
        return (track == 0) ? 2 : 1;
    }
    return (track == 1) ? 1 : ((track == 2) ? 2 : 4);
}

void AudioEngine::applyTrackLevel(uint8_t track) {
    if (track >= NUM_TRACKS) return;
    amy_event e = amy_default_event();
    e.synth = synthChannelForTrack(track);
    e.synth_level = _tracks[track].volume;
    amy_add_event(&e);
}

void AudioEngine::applyMasterVolume() {
    // Perceptual curve (vol^1.5 * 1.4) applied in AMY's high-precision summing bus BEFORE
    // soft-clipping and smoothly sample-ramped across the block by AMY (zero clicks):
    //   0.40 -> 0.35 (clean default headroom)
    //   0.75 -> 0.91 (full punchy mix)
    //   1.00 -> 1.40 (loud max output, gently engages AMY soft-clipper on big peaks)
    float v = _masterVol < 0.0f ? 0.0f : (_masterVol > 1.0f ? 1.0f : _masterVol);
    amy_event e = amy_default_event();
    e.volume = v * sqrtf(v) * 1.4f;
    amy_add_event(&e);
}

/**
 * @brief Loads an engine + preset onto a melodic track's AMY synth channel (1, 2, or 3).
 *
 * AMY built-in patch number ranges:
 *   - 0..127   : Juno-6 analog polyphonic patches (`ENGINE_JUNO`)
 *   - 128..255 : Yamaha DX7 6-operator FM patches (`ENGINE_DX7`)
 *   - 256      : AMY additive `INTERP_PARTIALS` grand piano (25 oscs/voice; capped so all 3 tracks fit in `max_oscs`)
 *   - 258      : General MIDI 808 drum kit (loaded permanently on Synth 10)
 *
 * Sets `SYNTH_FLAGS_NO_NOTE_WARNINGS` so unmatched note-offs never write blocking UART logs from Core 0,
 * and restores `synth_level` so the mixer fader stays accurate across patch swaps.
 */
void AudioEngine::configureSynthTrack(uint8_t track, EngineType engine, uint8_t patchIdx) {
    if (track >= NUM_MELODIC_TRACKS) return;
    _tracks[track].engine = engine;
    _tracks[track].patchIdx = patchIdx;
    resetTrackFilter(_tracks[track]);
    resetTrackAdsr(_tracks[track]);
    _factoryFilter[track].valid = false;
    _factoryAdsr[track].valid = false;
    _pendingFilterSnapshot[track] = true;
    _monoLastNote[track] = -1;
    _seqSlideFromPrev[track] = false;
    _trackPortamento[track] = 0;

    // Silence any sounding sequencer or live note on this synth before swapping its patch
    uint8_t synthCh = synthChannelForTrack(track);
    releaseSeqNote(track);
    releasePreviewNote(track);
    {
        amy_event off = amy_default_event();
        off.synth = synthCh;
        off.velocity = 0.0f; // velocity=0 with no midi_note = all-notes-off on this synth
        amy_add_event(&off);
    }

    if (engine == ENGINE_DRUMS) {
        return;
    }

    uint8_t voices = voicesForTrack(track);

    amy_event e = amy_default_event();
    e.synth = synthCh;
    e.synth_flags = SYNTH_FLAGS_NO_NOTE_WARNINGS;
    e.synth_level = _tracks[track].volume;
    switch (engine) {
        case ENGINE_JUNO:
            e.num_voices = voices;
            e.patch_number = patchIdx % 128;
            break;
        case ENGINE_DX7:
            e.num_voices = voices;
            e.patch_number = 128 + (patchIdx % 128);
            break;
        case ENGINE_PIANO:
            // Curated 4-preset Piano bank: 3 fast FM/Juno pianos + 1 partial grand
            switch (patchIdx % 4) {
                case 0:
                    e.num_voices = voices;
                    e.patch_number = 128 + 7; // DX7 Piano (fast 6-op FM)
                    break;
                case 1:
                    e.num_voices = voices;
                    e.patch_number = 128 + 10; // DX7 E.Piano 1 (Rhodes-like FM)
                    break;
                case 2:
                    e.num_voices = voices;
                    e.patch_number = 7; // Juno Piano (warm analog)
                    break;
                default:
                    e.num_voices = voices;
                    e.patch_number = 256; // AMY partial grand (T0=2v, T1/T2=1v -> at most 138 oscs)
                    break;
            }
            break;
        default:
            e.num_voices = voices;
            e.patch_number = 0;
            break;
    }
    amy_add_event(&e);
}

/**
 * @brief Initializes the AMY synthesizer engine inside the Core 0 task.
 *
 * Memory & CPU tuning for ESP32-S3FN8 (320 KB internal DRAM, no PSRAM):
 *   - `cfg.audio = AMY_AUDIO_IS_NONE`: we pull PCM blocks manually via `amy_update()` and feed
 *     them to `M5Cardputer.Speaker`, so AMY does not spawn its own I2S driver or extra tasks.
 *   - `reverb = 0`, `chorus = 0`, `echo = 0`: stereo reverb alone consumes ~110 KB of DRAM,
 *     which would OOM the ESP32-S3 alongside the LCD sprite and FreeRTOS stacks.
 *   - `multicore = 1`, `multithread = 0`: `amy_update()` (called from this Core 1 task) wakes AMY's
 *     helper render task on Core 0, renders the upper half of the oscs here, and waits for the helper's
 *     lower half. AMY alternates new voices between the halves. No extra locking is needed: every
 *     `amy_add_event()` happens in this task outside `amy_update()`, while the helper is idle.
 *   - `max_buses = 2`, `max_oscs = 224`: fits every engine combination on all 4 tracks.
 */
void AudioEngine::initAmy() {
    _telemetry.bootStage = 1;

    amy_config_t cfg = amy_default_config();
    cfg.audio = AMY_AUDIO_IS_NONE;
    cfg.features.startup_bleep = 0;
    cfg.features.default_synths = 0;
    cfg.features.audio_in = 0;
    cfg.features.reverb = 0;
    cfg.features.chorus = 0;
    cfg.features.echo = 0;
    cfg.features.custom = 0;
    cfg.features.partials = 1; // Needed for patch 256 (2v Grand)
#ifndef POND_PLATFORM_LINUX
    // Split osc rendering across both cores (this task on Core 1 + AMY's helper on Core 0)
    cfg.platform.multicore = 1;
#else
    // Desktop / Linux renders single-threaded inside the real-time miniaudio callback
    cfg.platform.multicore = 0;
#endif
    cfg.platform.multithread = 0;
    // Worst case is 38 drums + 4 partial-grand voices * 25 = 138. AMY needs each voice's
    // oscs to be consecutive, so patch changes fragment the table: smaller caps drop grand voices.
    // Oscs are allocated on use; an unused slot only costs ~10 bytes.
    cfg.max_buses = 2;
    cfg.max_oscs = 224;
    cfg.max_voices = 16;
    cfg.max_synths = 16;
    cfg.max_memory_patches = 4;
    cfg.max_sequencer_tags = 16;
    cfg.midi = AMY_MIDI_IS_NONE;

    amy_start(cfg);
    _telemetry.bootStage = 2;

    // Apply initial Master Volume via AMY's pre-clipper bus gain
    applyMasterVolume();

    // Track 3 (Synth 10): Built-in 808 GM Drum Kit (always loaded)
    {
        amy_event e = amy_default_event();
        e.synth = AMY_MIDI_CHANNEL_DRUMS;
        e.patch_number = 258;
        // Patch 258 defines `if3` (NOTES_VIA_MIDI | IGNORE_NOTE_OFFS). AMY *replaces* the synth
        // flags with this event's value after loading, so we must restate the kit's own flags:
        // without NOTES_VIA_MIDI every drum note fires all of the kit's PCM oscs at once
        // (wall of noise -> render overload -> AMY failsafe resets every synth -> silence).
        e.synth_flags = SYNTH_FLAGS_NOTES_VIA_MIDI | SYNTH_FLAGS_IGNORE_NOTE_OFFS |
                        SYNTH_FLAGS_NO_NOTE_WARNINGS;
        e.synth_level = _tracks[DRUM_TRACK].volume;
        amy_add_event(&e);
    }

    // Tracks 0..2 (Synths 1..3): Load initial engines & patches from DawState
    for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        configureSynthTrack(t, _tracks[t].engine, _tracks[t].patchIdx);
    }

    // Crisp 2-note startup chime (C4 -> G4) scheduled in AMY's future event clock (ms)
    uint32_t now = amy_sysclock();
    {
        amy_event e = amy_default_event();
        e.synth = 1;
        e.time = now + 20;
        e.midi_note = 60; // C4
        e.velocity = 0.40f;
        amy_add_event(&e);

        e = amy_default_event();
        e.synth = 1;
        e.time = now + 95;
        e.midi_note = 67; // G4
        e.velocity = 0.45f;
        amy_add_event(&e);

        e = amy_default_event();
        e.synth = 1;
        e.time = now + 220;
        e.midi_note = 60;
        e.velocity = 0.0f; // Note-off C4
        amy_add_event(&e);

        e = amy_default_event();
        e.synth = 1;
        e.time = now + 250;
        e.midi_note = 67;
        e.velocity = 0.0f; // Note-off G4
        amy_add_event(&e);
    }

    _telemetry.freeHeapBytes = platform::freeHeapBytes();
    _telemetry.bootStage = 3;
}

/**
 * @brief Releases the currently sounding sequencer note (if any) on melodic track `track` (0..2).
 *
 * Called when a note's gate timer expires, before a non-slide step triggers a new note,
 * when a track is muted/cleared, or when transport stops.
 */
void AudioEngine::releaseSeqNote(uint8_t track) {
    if (track >= NUM_MELODIC_TRACKS) return;
    if (_seqActiveNote[track] >= 0) {
        // On 1-voice tracks (T2 BASS), AMY releases its single voice on ANY note-off regardless
        // of pitch. Only emit note-off if this sequencer note is still the active pitch!
        bool safeToRelease = (voicesForTrack(track) > 1) || (_monoLastNote[track] == _seqActiveNote[track]);
        if (safeToRelease) {
            amy_event off = amy_default_event();
            off.synth = synthChannelForTrack(track);
            off.midi_note = static_cast<uint8_t>(_seqActiveNote[track]);
            off.velocity = 0.0f;
            amy_add_event(&off);
            if (voicesForTrack(track) == 1) {
                _monoLastNote[track] = -1;
            }
        }
        if ((_midiOutFlags.load(std::memory_order_relaxed) & MIDI_FLAG_OUT_SEQ) &&
            midiRouteForTrack(track) != ROUTE_INT) {
            uint8_t ch = midiChannelForTrack(track);
            pushMidiOut(3, static_cast<uint8_t>(0x80U | ch),
                        static_cast<uint8_t>(_seqActiveNote[track] & 0x7F), 0);
        }
        _seqActiveNote[track] = -1;
        _seqGateRemain[track] = 0;
        _seqSlideFromPrev[track] = false;
    }
}

void AudioEngine::releasePreviewNote(uint8_t track) {
    if (track >= NUM_MELODIC_TRACKS) return;
    if (_previewNote[track] >= 0) {
        bool safeToRelease = (voicesForTrack(track) > 1) || (_monoLastNote[track] == _previewNote[track]);
        if (safeToRelease) {
            amy_event off = amy_default_event();
            off.synth = synthChannelForTrack(track);
            off.midi_note = static_cast<uint8_t>(_previewNote[track]);
            off.velocity = 0.0f;
            amy_add_event(&off);
            if (voicesForTrack(track) == 1) {
                _monoLastNote[track] = -1;
            }
        }
        if ((_midiOutFlags.load(std::memory_order_relaxed) & MIDI_FLAG_OUT_LIVE) &&
            midiRouteForTrack(track) != ROUTE_INT) {
            pushMidiOut(3, static_cast<uint8_t>(0x80U | midiChannelForTrack(track)),
                        static_cast<uint8_t>(_previewNote[track] & 0x7F), 0);
        }
        _previewNote[track] = -1;
        _previewRemain[track] = 0;
    }
}

void AudioEngine::advancePreviewGates(uint32_t samplesRendered) {
    for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        if (_previewNote[t] >= 0 && _previewRemain[t] > 0) {
            _previewRemain[t] -= static_cast<int32_t>(samplesRendered);
            if (_previewRemain[t] <= 0) {
                releasePreviewNote(t);
            }
        }
    }
}

/**
 * @brief Executes one command received from Core 1 via `_cmdQueue`.
 *
 * Runs at the very top of every 2.9 ms audio block on Core 0, so live keypresses and
 * parameter tweaks take effect on the very next rendered block.
 */
void AudioEngine::applyCmd(const AudioCmd& cmd) {
    switch (cmd.type) {
        case CMD_NOTE_ON: {
            uint8_t tr = (cmd.paramA < NUM_TRACKS) ? cmd.paramA : 0;
            if (_tracks[tr].muted) break;

            const TrackOutRoute route = midiRouteForTrack(tr);
            if (route != ROUTE_EXT) {
                // Live notes use clean non-gliding attack unless a sequencer slide sets portamento
                if (tr < NUM_MELODIC_TRACKS && _trackPortamento[tr] != 0) {
                    amy_event p = amy_default_event();
                    p.synth = synthChannelForTrack(tr);
                    p.portamento_ms = 0;
                    amy_add_event(&p);
                    _trackPortamento[tr] = 0;
                }

                amy_event e = amy_default_event();
                e.synth = synthChannelForTrack(tr);
                e.midi_note = cmd.note;
                e.velocity = cmd.value; // Track mix level is handled via AMY `synth_level`
                amy_add_event(&e);
                if (tr < NUM_MELODIC_TRACKS && voicesForTrack(tr) == 1) {
                    _monoLastNote[tr] = static_cast<int8_t>(cmd.note);
                }
            }
            if (cmd.synth == 0 && route != ROUTE_INT &&
                (_midiOutFlags.load(std::memory_order_relaxed) & MIDI_FLAG_OUT_LIVE)) {
                uint8_t ch = midiChannelForTrack(tr);
                int v7 = static_cast<int>(cmd.value * 127.0f + 0.5f);
                if (v7 < 1) v7 = 1;
                if (v7 > 127) v7 = 127;
                pushMidiOut(3, static_cast<uint8_t>(0x90U | ch),
                            static_cast<uint8_t>(cmd.note & 0x7F), static_cast<uint8_t>(v7));
            }
            _telemetry.trackPulse[tr] = 255; // Flash track activity LED on GUI
            break;
        }
        case CMD_NOTE_OFF: {
            uint8_t tr = (cmd.paramA < NUM_TRACKS) ? cmd.paramA : 0;
            const TrackOutRoute route = midiRouteForTrack(tr);
            if (route != ROUTE_EXT) {
                // On 1-voice synths (T2 BASS), ignore stale key releases that don't match the sounding note
                bool sendOff = true;
                if (tr < NUM_MELODIC_TRACKS && voicesForTrack(tr) == 1) {
                    if (_monoLastNote[tr] != static_cast<int8_t>(cmd.note)) {
                        sendOff = false;
                    } else {
                        _monoLastNote[tr] = -1;
                    }
                }
                if (sendOff) {
                    amy_event e = amy_default_event();
                    e.synth = synthChannelForTrack(tr);
                    e.midi_note = cmd.note;
                    e.velocity = 0.0f;
                    amy_add_event(&e);
                }
            }
            if (cmd.synth == 0 && route != ROUTE_INT &&
                (_midiOutFlags.load(std::memory_order_relaxed) & MIDI_FLAG_OUT_LIVE)) {
                uint8_t ch = midiChannelForTrack(tr);
                pushMidiOut(3, static_cast<uint8_t>(0x80U | ch),
                            static_cast<uint8_t>(cmd.note & 0x7F), 0);
            }
            break;
        }
        case CMD_PREVIEW_NOTE: {
            uint8_t tr = (cmd.paramA < NUM_TRACKS) ? cmd.paramA : 0;
            if (_tracks[tr].muted) break;

            if (tr < NUM_MELODIC_TRACKS) {
                // Release any previous audition note immediately so rapid step-entry/transpose never stacks voices
                releasePreviewNote(tr);
                if (_trackPortamento[tr] != 0) {
                    amy_event p = amy_default_event();
                    p.synth = synthChannelForTrack(tr);
                    p.portamento_ms = 0;
                    amy_add_event(&p);
                    _trackPortamento[tr] = 0;
                }
            }

            const TrackOutRoute route = midiRouteForTrack(tr);
            if (route != ROUTE_EXT) {
                amy_event e = amy_default_event();
                e.synth = synthChannelForTrack(tr);
                e.midi_note = cmd.note;
                e.velocity = cmd.value;
                amy_add_event(&e);
            }
            if (route != ROUTE_INT &&
                (_midiOutFlags.load(std::memory_order_relaxed) & MIDI_FLAG_OUT_LIVE)) {
                int v7 = static_cast<int>(cmd.value * 127.0f + 0.5f);
                if (v7 < 1) v7 = 1;
                if (v7 > 127) v7 = 127;
                pushMidiOut(3, static_cast<uint8_t>(0x90U | midiChannelForTrack(tr)),
                            static_cast<uint8_t>(cmd.note & 0x7F), static_cast<uint8_t>(v7));
            }

            if (tr < NUM_MELODIC_TRACKS) {
                uint16_t durMs = (cmd.paramB >= 20) ? cmd.paramB : 180;
                _previewNote[tr] = static_cast<int8_t>(cmd.note);
                _previewRemain[tr] = static_cast<int32_t>(
                    (static_cast<uint64_t>(durMs) * AMY_SAMPLE_RATE) / 1000ULL
                );
                if (route != ROUTE_EXT && voicesForTrack(tr) == 1) {
                    _monoLastNote[tr] = static_cast<int8_t>(cmd.note);
                }
            }
            _telemetry.trackPulse[tr] = 255;
            break;
        }
        case CMD_ALL_NOTES_OFF: {
            for (uint8_t s : {1, 2, 3, 10}) {
                amy_event e = amy_default_event();
                e.synth = s;
                e.velocity = 0.0f;
                amy_add_event(&e);
            }
            for (int t = 0; t < NUM_MELODIC_TRACKS; ++t) {
                _seqActiveNote[t] = -1;
                _monoLastNote[t] = -1;
                _seqGateRemain[t] = 0;
                _seqSlideFromPrev[t] = false;
                _previewNote[t] = -1;
                _previewRemain[t] = 0;
            }
            if (_midiOutFlags.load(std::memory_order_relaxed) & (MIDI_FLAG_OUT_SEQ | MIDI_FLAG_OUT_LIVE)) {
                for (uint8_t t = 0; t < NUM_TRACKS; ++t) {
                    if (midiRouteForTrack(t) != ROUTE_INT) {
                        uint8_t ch = midiChannelForTrack(t);
                        pushMidiOut(3, static_cast<uint8_t>(0xB0U | ch), 123, 0); // CC 123 All Notes Off
                    }
                }
            }
            break;
        }
        case CMD_SET_TRACK_PATCH: {
            uint8_t tr = cmd.paramA;
            EngineType eng = static_cast<EngineType>((cmd.paramB >> 8) & 0xFF);
            uint8_t patch = static_cast<uint8_t>(cmd.paramB & 0xFF);
            configureSynthTrack(tr, eng, patch);
            break;
        }
        // case CMD_SET_MELODIC_STEP: {
        //     uint8_t tr = static_cast<uint8_t>(cmd.paramA & 0x7F);
        //     bool skipOnce = (cmd.paramA & 0x80) != 0;
        //     uint8_t step = static_cast<uint8_t>((cmd.paramB >> 8) & 0xFF);
        //     uint8_t note = static_cast<uint8_t>(cmd.paramB & 0xFF);
        //     if (tr < NUM_MELODIC_TRACKS && step < NUM_STEPS) {
        //         _pattern.melodic[tr][step].note = note;
        //         _pattern.melodic[tr][step].gate = cmd.note;
        //         _pattern.melodic[tr][step].flags = cmd.synth;
        //         if (skipOnce) {
        //             _recSkipMelodic[tr] |= static_cast<uint16_t>(1U << step);
        //         }
        //     }
        //     break;
        // }
        // case CMD_SET_DRUM_STEP: {
        //     uint8_t step = cmd.paramA;
        //     if (step < NUM_STEPS) {
        //         _pattern.drumMask[step] = static_cast<uint8_t>(cmd.paramB & 0xFF);
        //         _pattern.drumAccent[step] = static_cast<uint8_t>((cmd.paramB >> 8) & 0xFF);
        //         if (cmd.note != 0) {
        //             _recSkipDrum[step] |= cmd.note;
        //         }
        //     }
        //     break;
        // }
        // case CMD_CLEAR_TRACK: {
        //     uint8_t tr = cmd.paramA;
        //     if (tr < NUM_MELODIC_TRACKS) {
        //         releaseSeqNote(tr);
        //         _recSkipMelodic[tr] = 0;
        //         for (int s = 0; s < NUM_STEPS; ++s) {
        //             _pattern.melodic[tr][s] = {0, 2, STEP_NONE};
        //         }
        //     } else if (tr == DRUM_TRACK) {
        //         if (cmd.paramB < NUM_DRUM_LANES) {
        //             // Clear only one drum lane across all 16 steps using bitwise AND-NOT
        //             uint8_t bit = static_cast<uint8_t>(1U << cmd.paramB);
        //             for (int s = 0; s < NUM_STEPS; ++s) {
        //                 _pattern.drumMask[s] &= ~bit;
        //                 _pattern.drumAccent[s] &= ~bit;
        //                 _recSkipDrum[s] &= ~bit;
        //             }
        //         } else {
        //             // `drumLane == 0xFF`: wipe all 8 drum lanes on every step
        //             for (int s = 0; s < NUM_STEPS; ++s) {
        //                 _pattern.drumMask[s] = 0;
        //                 _pattern.drumAccent[s] = 0;
        //                 _recSkipDrum[s] = 0;
        //             }
        //         }
        //     }
        //     break;
        // }
        case CMD_SKIP_STEP_ONCE: {
            uint8_t tr = cmd.paramA;
            uint8_t step = static_cast<uint8_t>(cmd.paramB);
            if (step >= NUM_STEPS) break;
            if (tr < NUM_MELODIC_TRACKS) {
                _recSkipMelodic[tr] |= static_cast<uint16_t>(1U << step);
            } else if (tr == DRUM_TRACK) {
                _recSkipDrum[step] |= cmd.note;
            }
            break;
        }
        case CMD_SET_VOLUME: {
            _masterVol = cmd.value < 0.0f ? 0.0f : (cmd.value > 1.0f ? 1.0f : cmd.value);
            applyMasterVolume();
            break;
        }
        case CMD_SET_BPM: {
            if (cmd.paramB >= 40 && cmd.paramB <= 240) {
                _bpm = cmd.paramB;
            }
            break;
        }
        case CMD_SET_SWING: {
            if (cmd.paramB >= 50 && cmd.paramB <= 75) {
                _swingPct = static_cast<uint8_t>(cmd.paramB);
            }
            break;
        }
        case CMD_TRANSPORT_SET: {
            // Explicit play/stop prevents UI <-> audio transport desync even if a command is dropped
            bool wantPlay = (cmd.paramA != 0);
            if (wantPlay == _playing) break;
            _playing = wantPlay;
            _telemetry.playing = _playing;
            memset(_recSkipMelodic, 0, sizeof(_recSkipMelodic));
            memset(_recSkipDrum, 0, sizeof(_recSkipDrum));
            if (_playing) {
                _currentStep = 0;
                _sampleAccum = 0.0;
                _midiClockAccum = 0.0;
                _telemetry.stepPos = packStepPos(0, 0);
                for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
                    _seqSlideFromPrev[t] = false;
                }
                if (_midiOutFlags.load(std::memory_order_relaxed) & MIDI_FLAG_CLOCK_OUT) {
                    pushMidiOut(1, 0xFA); // MIDI Start
                    pushMidiOut(1, 0xF8); // Downbeat clock tick 0
                }
                advancePattern(false, false);
                triggerStep(0);
            } else {
                _telemetry.stepPos = packStepPos(_currentStep, 0);
                if (_midiOutFlags.load(std::memory_order_relaxed) & MIDI_FLAG_CLOCK_OUT) {
                    pushMidiOut(1, 0xFC); // MIDI Stop
                }
                for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
                    releaseSeqNote(t);
                }
            }
            break;
        }
        case CMD_TRANSPORT_STOP: {
            // Hard stop: always stops playback, rewinds playhead to step 0, and silences all seq notes
            bool wasPlaying = _playing;
            _playing = false;
            _telemetry.playing = false;
            _currentStep = 0;
            _sampleAccum = 0.0;
            _midiClockAccum = 0.0;
            _telemetry.stepPos = packStepPos(0, 0);
            memset(_recSkipMelodic, 0, sizeof(_recSkipMelodic));
            memset(_recSkipDrum, 0, sizeof(_recSkipDrum));
            if (wasPlaying && (_midiOutFlags.load(std::memory_order_relaxed) & MIDI_FLAG_CLOCK_OUT)) {
                pushMidiOut(1, 0xFC); // MIDI Stop
            }
            for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
                releaseSeqNote(t);
            }
            break;
        }
        case CMD_SET_TRACK_MUTE: {
            if (cmd.paramA < NUM_TRACKS) {
                _tracks[cmd.paramA].muted = (cmd.paramB != 0);
                // Immediately silence a melodic track if muted mid-note
                if (cmd.paramA < NUM_MELODIC_TRACKS && _tracks[cmd.paramA].muted) {
                    releaseSeqNote(cmd.paramA);
                    releasePreviewNote(cmd.paramA);
                }
            }
            break;
        }
        case CMD_SET_TRACK_VOL: {
            if (cmd.paramA < NUM_TRACKS) {
                float v = cmd.value < 0.0f ? 0.0f : (cmd.value > 1.0f ? 1.0f : cmd.value);
                _tracks[cmd.paramA].volume = v;
                applyTrackLevel(cmd.paramA);
            }
            break;
        }
        case CMD_SET_SYNTH_PARAM: {
            if (cmd.paramA >= NUM_MELODIC_TRACKS) break;
            if (_pendingFilterSnapshot[cmd.paramA]) {
                // Flush pending patch-load deltas so factory filter/ADSR are captured BEFORE
                // any saved project or immediate user overrides touch osc 0.
                amy_execute_deltas();
                snapshotFactoryFilter(cmd.paramA);
            }
            TrackConfig& tr = _tracks[cmd.paramA];
            float clamped = cmd.value < 0.0f ? 0.0f : (cmd.value > 1.0f ? 1.0f : cmd.value);
            switch (static_cast<SynthParam>(cmd.paramB)) {
                case PARAM_CUTOFF:
                    tr.cutoff = clamped;
                    tr.filterOverride = true;
                    applyTrackFilter(cmd.paramA);
                    break;
                case PARAM_RESONANCE:
                    tr.resonance = clamped;
                    tr.filterOverride = true;
                    applyTrackFilter(cmd.paramA);
                    break;
                case PARAM_FILTER_TYPE: {
                    uint8_t ft = static_cast<uint8_t>(cmd.value + 0.5f);
                    if (ft < FLT_COUNT) {
                        tr.filterType = static_cast<FilterType>(ft);
                        tr.filterOverride = true;
                        applyTrackFilter(cmd.paramA);
                    }
                    break;
                }
                case PARAM_FILTER_RESET:
                    resetTrackFilter(tr);
                    restoreFactoryFilter(cmd.paramA);
                    break;
                case PARAM_ENV_ATTACK:
                    tr.envAttack = clamped;
                    tr.adsrOverride = true;
                    applyTrackAdsr(cmd.paramA);
                    break;
                case PARAM_ENV_DECAY:
                    tr.envDecay = clamped;
                    tr.adsrOverride = true;
                    applyTrackAdsr(cmd.paramA);
                    break;
                case PARAM_ENV_SUSTAIN:
                    tr.envSustain = clamped;
                    tr.adsrOverride = true;
                    applyTrackAdsr(cmd.paramA);
                    break;
                case PARAM_ENV_RELEASE:
                    tr.envRelease = clamped;
                    tr.adsrOverride = true;
                    applyTrackAdsr(cmd.paramA);
                    break;
                case PARAM_ADSR_RESET:
                    resetTrackAdsr(tr);
                    restoreFactoryAdsr(cmd.paramA);
                    break;
                default:
                    break;
            }
            break;
        }
    }
}

/**
 * @brief Calculates the exact duration of one 16th-note step in audio frames (samples).
 *
 * Derivation:
 *   - 1 beat (quarter note) = `60 / BPM` seconds.
 *   - 1 step (16th note)    = `(60 / 4) / BPM = 15 / BPM` seconds.
 *   - In samples at 44100 Hz: `base = (15.0 * 44100.0) / BPM` (e.g., 5512.5 frames at 120 BPM).
 *
 * Swing math:
 *   Pairs of 16th notes (even step + odd step) always total `2 * base` frames so the bar
 *   length stays locked to BPM. `_swingPct` (50..75%) steals time from odd steps and gives
 *   it to even steps:
 *     - At 50%: even = 1.00 * base, odd = 1.00 * base (straight 16ths)
 *     - At 66%: even = 1.32 * base, odd = 0.68 * base (~2:1 triplet shuffle)
 */
double AudioEngine::stepDurationSamples(uint8_t step) const {
    const double base = (15.0 * static_cast<double>(AMY_SAMPLE_RATE)) / static_cast<double>(_bpm);
    const double ratio = ((step & 1) == 0)
        ? (static_cast<double>(_swingPct) / 50.0)
        : (static_cast<double>(100 - _swingPct) / 50.0);
    return base * ratio;
}

void AudioEngine::advancePattern(bool advance, bool loop) {
    const PatternBank* patBank = _patternBankPtr.load(std::memory_order_acquire);
    if (!patBank) return;

    // Atomically read and clear the queued pattern in one step (no race window if Core 1 writes in between!)
    const int8_t queuedPattern = _queuedPattern.exchange(-1, std::memory_order_acq_rel);
    if (queuedPattern >= 0 && queuedPattern < NUM_PATTERNS) {
        // Explicit >= 0 check: 0 is a valid pattern (P1), while -1 means "nothing queued"
        _currentPlayPattern = static_cast<uint8_t>(queuedPattern);
    } else if (loop) {
        return;
    } else if (advance) {
        for (uint8_t i = 0; i < NUM_PATTERNS; ++i) {
            uint8_t nextPIdx = static_cast<uint8_t>((_currentPlayPattern + i + 1) % NUM_PATTERNS);
            //! this also means that when all patterns are disabled, we will keep playing the current pattern forever.
            //! we can live with that
            if (patBank->slots[nextPIdx].enabled) {
                _currentPlayPattern = nextPIdx;
                break;
            }
        }
    }
    _telemetry.playingPattern = _currentPlayPattern;
}

/**
 * @brief Triggers all melodic notes and drum hits scheduled on `step` (0..15).
 */
void AudioEngine::triggerStep(uint8_t step) {
    _telemetry.stepPos = packStepPos(step, 0);
    const double stepSamples = stepDurationSamples(step);

    //! at start of this function, _currentPlayPattern should already be set.
    const PatternBank* patBank = _patternBankPtr.load(std::memory_order_acquire);
    if (!patBank) return;
    const Pattern* pat = &patBank->slots[_currentPlayPattern];
    // -------------------------------------------------------------------------
    // Melodic Tracks 0..2 (LEAD, BASS, KEYS) — TB-303 slide convention
    // -------------------------------------------------------------------------
    // `STEP_SLIDE` on step N ties & glides FROM step N INTO step N+1:
    //   - `slideOut` = this step holds 105% gate and flags `_seqSlideFromPrev[t] = true`.
    //   - `glideIn`  = previous step had `STEP_SLIDE` AND is still sounding (`prevNote >= 0`).
    for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        uint16_t stepBit = static_cast<uint16_t>(1U << step);
        if (_recSkipMelodic[t] & stepBit) {
            // Live REC rounded forward: note already sounded live a few ms ago — skip duplicate attack once
            _recSkipMelodic[t] &= ~stepBit;
            _seqSlideFromPrev[t] = false;
            continue;
        }
        if (_tracks[t].muted) {
            _seqSlideFromPrev[t] = false;
            continue;
        }

        const MelodicStep& st = pat->melodic[t][step];
        if (st.note == 0) {
            _seqSlideFromPrev[t] = false;
            continue; // Rest step (let any prior note finish its own gate naturally)
        }

        bool accent   = (st.flags & STEP_ACCENT) != 0;
        bool slideOut = (st.flags & STEP_SLIDE) != 0;
        int8_t prevNote = _seqActiveNote[t];
        bool glideIn  = _seqSlideFromPrev[t] && (prevNote >= 0);
        uint8_t voices = voicesForTrack(t);
        uint8_t synthCh = synthChannelForTrack(t);
        const TrackOutRoute route = midiRouteForTrack(t);

        // Non-gliding step: release previous note BEFORE attacking the new one (clean separation)
        if (!glideIn && prevNote >= 0) {
            releaseSeqNote(t);
        }

        if (route != ROUTE_EXT) {
            // Safe AMY portamento glide: only enabled on 1-voice tracks when gliding from an
            // already-sounding note (guarantees AMY's `last_logfreq` was initialized by the prior note!).
            uint16_t wantPortamento = (glideIn && voices == 1) ? MONO_SLIDE_PORTAMENTO_MS : 0;
            if (_trackPortamento[t] != wantPortamento) {
                amy_event p = amy_default_event();
                p.synth = synthCh;
                p.portamento_ms = wantPortamento;
                amy_add_event(&p);
                _trackPortamento[t] = wantPortamento;
            }

            // Trigger the new note on AMY (track mix level is handled independently by `synth_level`)
            amy_event e = amy_default_event();
            e.synth = synthCh;
            e.midi_note = st.note;
            e.velocity = accent ? 0.92f : 0.62f;
            amy_add_event(&e);

            if (voices == 1) {
                _monoLastNote[t] = static_cast<int8_t>(st.note);
            }

            // Legato overlap on POLYPHONIC tracks (voices > 1): fire new note FIRST, then release prev.
            // On 1-voice tracks (T2 BASS), AMY steals the single voice automatically; sending a
            // trailing note-off for `prevNote` would kill the newly triggered gliding bass note!
            if (glideIn && voices > 1 && prevNote >= 0 && prevNote != static_cast<int8_t>(st.note)) {
                amy_event off = amy_default_event();
                off.synth = synthCh;
                off.midi_note = static_cast<uint8_t>(prevNote);
                off.velocity = 0.0f;
                amy_add_event(&off);
            }
        }

        const bool midiOutSeq = (route != ROUTE_INT) &&
            ((_midiOutFlags.load(std::memory_order_relaxed) & MIDI_FLAG_OUT_SEQ) != 0);
        if (midiOutSeq) {
            uint8_t mch = midiChannelForTrack(t);
            pushMidiOut(3, static_cast<uint8_t>(0x90U | mch),
                        static_cast<uint8_t>(st.note & 0x7F),
                        accent ? 117 : 80);
            if (glideIn && prevNote >= 0 && prevNote != static_cast<int8_t>(st.note)) {
                pushMidiOut(3, static_cast<uint8_t>(0x80U | mch),
                            static_cast<uint8_t>(prevNote & 0x7F), 0);
            }
        }

        // Schedule note-off countdown in samples:
        //   - `slideOut`: 105% of step length so this note is still active when the next step arrives
        //   - Gate 1..4: 24%, 48%, 72%, or 96% of step length
        _seqActiveNote[t] = static_cast<int8_t>(st.note);
        _seqSlideFromPrev[t] = slideOut;
        float gateFrac = slideOut ? 1.05f : (0.24f * static_cast<float>(st.gate < 1 ? 1 : (st.gate > 4 ? 4 : st.gate)));
        _seqGateRemain[t] = static_cast<int32_t>(stepSamples * gateFrac);
        _telemetry.trackPulse[t] = accent ? 255 : 200;
    }

    // -------------------------------------------------------------------------
    // Drum Track 3 (808 GM Kit on AMY Synth 10)
    // -------------------------------------------------------------------------
    uint8_t drumSkipMask = _recSkipDrum[step];
    _recSkipDrum[step] = 0;
    if (!_tracks[DRUM_TRACK].muted) {
        uint8_t hits = static_cast<uint8_t>(pat->drumMask[step] & ~drumSkipMask);
        uint8_t accs = pat->drumAccent[step];
        if (hits != 0) {
            const TrackOutRoute drRoute = midiRouteForTrack(DRUM_TRACK);
            const bool drMidiOut = (drRoute != ROUTE_INT) &&
                ((_midiOutFlags.load(std::memory_order_relaxed) & MIDI_FLAG_OUT_SEQ) != 0);
            const uint8_t drCh = midiChannelForTrack(DRUM_TRACK);
            bool anyAccent = false;
            for (int lane = 0; lane < NUM_DRUM_LANES; ++lane) {
                uint8_t bit = static_cast<uint8_t>(1U << lane);
                if (hits & bit) {
                    bool isAcc = (accs & bit) != 0;
                    if (isAcc) anyAccent = true;
                    float v = DRUM_BASE_VEL[lane] * (isAcc ? 1.25f : 0.85f);
                    if (v > 1.0f) v = 1.0f;
                    if (drRoute != ROUTE_EXT) {
                        amy_event e = amy_default_event();
                        e.synth = AMY_MIDI_CHANNEL_DRUMS;
                        e.midi_note = DRUM_LANE_NOTES[lane];
                        e.velocity = v;
                        amy_add_event(&e);
                    }
                    if (drMidiOut) {
                        int v7 = static_cast<int>(v * 127.0f + 0.5f);
                        if (v7 < 1) v7 = 1;
                        if (v7 > 127) v7 = 127;
                        pushMidiOut(3, static_cast<uint8_t>(0x90U | drCh),
                                    static_cast<uint8_t>(DRUM_LANE_NOTES[lane] & 0x7F),
                                    static_cast<uint8_t>(v7));
                    }
                }
            }
            _telemetry.trackPulse[DRUM_TRACK] = anyAccent ? 255 : 195;
        }
    }
}

/**
 * @brief Advances the sequencer clock and melodic note gates by one block (`128` frames).
 *
 * Publishes `(currentStep, stepFrac)` atomically via `packStepPos()` so Core 1's Live REC
 * can never suffer a torn read across a step boundary.
 */
void AudioEngine::advanceSequencer(uint32_t samplesRendered) {
    if (!_playing) return;

    // 1. Count down melodic note gates and send note-off as soon as a gate expires
    for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        if (_seqActiveNote[t] >= 0 && _seqGateRemain[t] > 0) {
            _seqGateRemain[t] -= static_cast<int32_t>(samplesRendered);
            if (_seqGateRemain[t] <= 0) {
                releaseSeqNote(t);
            }
        }
    }

    // 2. Advance fractional 24 PPQN MIDI Timing Clock (0xF8) if enabled
    if (_midiOutFlags.load(std::memory_order_relaxed) & MIDI_FLAG_CLOCK_OUT) {
        const double samplesPerClock = (static_cast<double>(AMY_SAMPLE_RATE) * 60.0) /
                                       (static_cast<double>(_bpm) * 24.0);
        _midiClockAccum += static_cast<double>(samplesRendered);
        while (_midiClockAccum >= samplesPerClock) {
            _midiClockAccum -= samplesPerClock;
            pushMidiOut(1, 0xF8);
        }
    }

    // 3. Advance fractional step accumulator and trigger next step(s) when threshold is reached
    _sampleAccum += static_cast<double>(samplesRendered);
    double curLen = stepDurationSamples(_currentStep);
    while (_sampleAccum >= curLen) {
        _sampleAccum -= curLen;
        _currentStep = (_currentStep + 1) % NUM_STEPS;
        if (!_currentStep) advancePattern(true, _loopSingle.load(std::memory_order_relaxed)); // advance at bar wrap (step 0)
        triggerStep(_currentStep);
        curLen = stepDurationSamples(_currentStep);
    }

    // 3. Publish atomic `(currentStep << 8) | stepFrac` for tear-free nearest-step Live REC
    int frac = static_cast<int>((_sampleAccum * 255.0) / curLen);
    if (frac < 0) frac = 0;
    if (frac > 255) frac = 255;
    _telemetry.stepPos = packStepPos(_currentStep, static_cast<uint8_t>(frac));
}

void AudioEngine::snapshotFactoryFilter(uint8_t track) {
    if (track >= NUM_MELODIC_TRACKS) return;
    amy_event osc0 = amy_default_event();
    yield_synth_events(synthChannelForTrack(track), &osc0, false, reinterpret_cast<void*>(1));

    // Note: AMY's `AMY_IS_SET()` macro uses C11 `_Generic`, so in C++ we test the exact
    // unset sentinels directly (`UINT8_MAX` for uint8_t, `isnan()` for float).
    FactoryFilter& ff = _factoryFilter[track];
    ff.filterType = (osc0.filter_type != UINT8_MAX) ? osc0.filter_type : FILTER_NONE;
    ff.hasFreq    = !isnan(osc0.filter_freq_coefs[0]);
    ff.freqHz     = ff.hasFreq ? osc0.filter_freq_coefs[0] : 0.0f;
    ff.resonance  = !isnan(osc0.resonance) ? osc0.resonance : 0.7f;
    ff.valid      = true;

    // Also snapshot osc 0's factory amp envelope.
    // IMPORTANT: On DX7 `ALGO` patches, osc 0's `eg0` is the DX7 *pitch* envelope
    // (`logfreq_coefs[COEF_EG0] = 1.0`), whereas `eg1` is completely unused. Detect this
    // directly from osc 0 so user ADSR routes to `eg1` on DX7 and never bends pitch!
    FactoryAdsr& fa = _factoryAdsr[track];
    fa.useEg1    = (osc0.wave == ALGO) ||
                   (!isnan(osc0.freq_coefs[COEF_EG0]) && osc0.freq_coefs[COEF_EG0] != 0.0f);
    fa.ampEg0    = !isnan(osc0.amp_coefs[COEF_EG0]) ? osc0.amp_coefs[COEF_EG0] : 1.0f;
    fa.ampEg1    = !isnan(osc0.amp_coefs[COEF_EG1]) ? osc0.amp_coefs[COEF_EG1] : 0.0f;
    fa.hasEgType = (osc0.eg_type[0] != UINT8_MAX);
    fa.egType    = fa.hasEgType ? osc0.eg_type[0] : ENVELOPE_NORMAL;
    fa.bpCount   = 0;
    const uint8_t maxScan = (MAX_BPS < FactoryAdsr::MAX_SNAP_BPS) ? MAX_BPS : FactoryAdsr::MAX_SNAP_BPS;
    for (uint8_t i = 0; i < maxScan; ++i) {
        bool hasT = (osc0.eg0_times[i] != UINT32_MAX);
        bool hasV = !isnan(osc0.eg0_values[i]);
        if (!hasT && !hasV) break;
        fa.bpTimesMs[i] = hasT ? osc0.eg0_times[i] : 0U;
        fa.bpValues[i]  = hasV ? osc0.eg0_values[i] : 0.0f;
        fa.bpCount      = static_cast<uint8_t>(i + 1);
    }
    fa.valid = true;

    _pendingFilterSnapshot[track] = false;
}

void AudioEngine::restoreFactoryFilter(uint8_t track) {
    if (track >= NUM_MELODIC_TRACKS) return;
    const FactoryFilter& ff = _factoryFilter[track];
    if (!ff.valid) return;

    // Restores osc 0's exact factory filter settings in ~10 us (zero patch reload, zero dropout!)
    amy_event e = amy_default_event();
    e.synth = synthChannelForTrack(track);
    e.osc = 0;
    e.filter_type = ff.filterType;
    if (ff.hasFreq) {
        e.filter_freq_coefs[0] = ff.freqHz;
    }
    e.resonance = ff.resonance;
    amy_add_event(&e);
}

void AudioEngine::restoreFactoryAdsr(uint8_t track) {
    if (track >= NUM_MELODIC_TRACKS) return;
    const FactoryAdsr& fa = _factoryAdsr[track];
    if (!fa.valid) return;

    // Restores osc 0's exact factory amp envelope in ~10 us (zero patch reload, zero dropout!)
    amy_event e = amy_default_event();
    e.synth = synthChannelForTrack(track);
    e.osc = 0;
    if (fa.useEg1) {
        // DX7 patches never touch `eg0` during ADSR edits; simply disengage our `eg1` amp override.
        e.amp_coefs[COEF_EG1] = fa.ampEg1;
    } else {
        e.amp_coefs[COEF_EG0] = fa.ampEg0;
        if (fa.hasEgType) {
            e.eg_type[0] = fa.egType;
        }
        if (fa.bpCount > 0) {
            e.bp_is_set[0] = 1;
            for (uint8_t i = 0; i < fa.bpCount; ++i) {
                e.eg0_times[i]  = fa.bpTimesMs[i];
                e.eg0_values[i] = fa.bpValues[i];
            }
        }
    }
    amy_add_event(&e);
}

void AudioEngine::applyTrackAdsr(uint8_t track) {
    if (track >= NUM_MELODIC_TRACKS) return;
    const TrackConfig& tr = _tracks[track];

    const uint32_t atkMs = envAttackNormToMs(tr.envAttack);
    const uint32_t decMs = envTimeNormToMs(tr.envDecay);
    const float susLvl   = tr.envSustain;
    const uint32_t relMs = envTimeNormToMs(tr.envRelease);

    // Fallback check covers DX7 patches (including Piano presets 0 & 1) if edited before snapshot completes.
    const bool isDx7Fallback = (tr.engine == ENGINE_DX7) ||
                               (tr.engine == ENGINE_PIANO && (tr.patchIdx % 4) <= 1);
    const bool useEg1 = _factoryAdsr[track].valid ? _factoryAdsr[track].useEg1 : isDx7Fallback;

    amy_event e = amy_default_event();
    e.synth = synthChannelForTrack(track);
    e.osc = 0;

    if (useEg1) {
        // Route DX7 Amp ADSR through `eg1` so osc 0's `eg0` pitch envelope stays 100% intact.
        e.amp_coefs[COEF_EG1] = 1.0f;
        e.eg_type[1] = ENVELOPE_NORMAL;
        e.bp_is_set[1] = 1;
        e.eg1_times[0] = atkMs; e.eg1_values[0] = 1.0f;    // Attack -> Peak
        e.eg1_times[1] = decMs; e.eg1_values[1] = susLvl;  // Decay -> Sustain
        e.eg1_times[2] = relMs; e.eg1_values[2] = 0.0f;    // Release -> 0 on note-off
    } else {
        // Match the patch's existing breakpoint count so AMY's last defined breakpoint
        // is ALWAYS our Release segment (AMY never shrinks existing breakpoint arrays).
        uint8_t n = (_factoryAdsr[track].valid && _factoryAdsr[track].bpCount > 3)
            ? _factoryAdsr[track].bpCount
            : 3;
        if (n > MAX_BPS) n = MAX_BPS;

        e.amp_coefs[COEF_EG0] = 1.0f; // Ensure eg0 actively shapes amplitude on Juno and Piano
        e.eg_type[0] = ENVELOPE_NORMAL;
        e.bp_is_set[0] = 1;

        e.eg0_times[0] = atkMs; e.eg0_values[0] = 1.0f;    // Attack -> Peak
        e.eg0_times[1] = decMs; e.eg0_values[1] = susLvl;  // Decay -> Sustain
        for (uint8_t i = 2; i < n - 1; ++i) {
            e.eg0_times[i] = 0; e.eg0_values[i] = susLvl;  // Hold sustain across any extra slots
        }
        e.eg0_times[n - 1] = relMs; e.eg0_values[n - 1] = 0.0f; // Final slot = Release -> 0 on note-off
    }

    amy_add_event(&e);
}


/**
 * @brief Pushes a melodic track's live filter settings (`filterType`, `cutoff`, `resonance`)
 *        to AMY oscillator offset `0` across all voices of that synth channel.
 *
 * Why `e.osc = 0`?
 *   In AMY's built-in Juno and DX7 patches, osc offset 0 is the master output/mixer stage of
 *   each voice. Setting `e.osc = 0` ensures we filter ONLY the voice output—not LFOs or FM
 *   modulators—while preserving Juno's built-in key-tracking and filter envelope coefficients.
 */
void AudioEngine::applyTrackFilter(uint8_t track) {
    if (track >= NUM_MELODIC_TRACKS) return;
    const TrackConfig& tr = _tracks[track];

    amy_event e = amy_default_event();
    e.synth = synthChannelForTrack(track);
    e.osc = 0;
    e.filter_type = static_cast<uint8_t>(tr.filterType);
    e.filter_freq_coefs[0] = cutoffNormToHz(tr.cutoff);
    e.resonance = resonanceNormToQ(tr.resonance); // Safe Q >= 0.7 (AMY divides by resonance!)
    amy_add_event(&e);
}

int16_t* AudioEngine::renderOneBlock() {
    // 1. Silence rerouted tracks, then drain all queued commands from the UI thread immediately
    releaseReroutedTracks();
    AudioCmd cmd;
    while (_cmdQueue.pop(cmd)) {
        applyCmd(cmd);
    }

    // 2. Advance block-quantized 4-track sequencer (with swing and gates)
    //    and SEQ audition preview auto-release timers (active even when transport is stopped)
    advancePreviewGates(AMY_BLOCK_SIZE);
    advanceSequencer(AMY_BLOCK_SIZE);

    // 3. Render one 128-sample stereo AMY block and measure DSP time (`renderUs`).
    //    On ESP32 `amy_update()` runs AMY's dual-core render helper; on Linux `amy_update()`
    //    spins waiting on AMY's internal miniaudio thread, so we call `amy_simple_fill_buffer()`
    //    directly from our own real-time miniaudio callback!
    uint32_t t0 = platform::nowUs();
#ifdef POND_PLATFORM_LINUX
    int16_t* rendered = amy_simple_fill_buffer();
#else
    int16_t* rendered = amy_update();
#endif
    uint32_t dt = platform::nowUs() - t0;

    // Snapshot any newly-loaded patch's factory osc 0 filter now that its deltas have settled
    for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        if (_pendingFilterSnapshot[t]) {
            snapshotFactoryFilter(t);
        }
    }

    // Peak-hold with smooth exponential decay for readable DSP CPU load on GUI:
    // spikes jump up instantly, then decay smoothly (~15/16 per block).
    uint32_t prevUs = _telemetry.renderUs;
    _telemetry.renderUs = (dt > prevUs) ? dt : ((prevUs * 15U + dt) / 16U);
    if (_telemetry.bootStage < 4) _telemetry.bootStage = 4;

    if (!rendered) {
        return nullptr;
    }

    // 4. Measure L/R peak levels & decay per-track activity LEDs
    int32_t maxL = 0;
    int32_t maxR = 0;
    for (size_t i = 0; i < AMY_BLOCK_SIZE; ++i) {
        int32_t l = rendered[i * 2];
        int32_t r = rendered[i * 2 + 1];
        int32_t al = l < 0 ? -l : l;
        int32_t ar = r < 0 ? -r : r;
        if (al > maxL) maxL = al;
        if (ar > maxR) maxR = ar;
    }

    // Convert peak amplitude to [0.0, 1.0] with fast attack + 0.90x exponential release
    float newL = static_cast<float>(maxL) / 32768.0f;
    float newR = static_cast<float>(maxR) / 32768.0f;
    _telemetry.peakL = (newL > _telemetry.peakL) ? newL : (_telemetry.peakL * 0.90f);
    _telemetry.peakR = (newR > _telemetry.peakR) ? newR : (_telemetry.peakR * 0.90f);

    // Decay per-track GUI activity LEDs (~74 ms fade from 255 -> 0 at 2.9 ms/block)
    for (int t = 0; t < NUM_TRACKS; ++t) {
        uint8_t cur = _telemetry.trackPulse[t];
        _telemetry.trackPulse[t] = (cur > 10) ? (cur - 10) : 0;
    }

    if (_telemetry.bootStage < 5) {
        _telemetry.freeHeapBytes = platform::freeHeapBytes();
        _telemetry.bootStage = 5;
    }

    return rendered;
}

#ifndef POND_PLATFORM_LINUX
/**
 * @brief Main ESP32 audio loop: paces to `M5Speaker`'s 2-slot queue and pushes mono PCM.
 */
void AudioEngine::audioTaskLoop() {
    initAmy();

    uint8_t consecutiveBlocks = 0;

    while (true) {
        // Pace to M5Speaker's 2-slot queue (at 128 samples = ~2.9 ms/block!)
        // If 2 buffers are already queued for DMA, sleep 1 ms (1 tick) so IDLE can reset TWDT.
        if (M5Cardputer.Speaker.isPlaying(0) >= 2) {
            consecutiveBlocks = 0;
            vTaskDelay(1);
            continue;
        }

        // Safety watchdog yield if we ever render 8 blocks back-to-back without sleeping
        if (++consecutiveBlocks >= 8) {
            consecutiveBlocks = 0;
            vTaskDelay(1);
        }

        int16_t* rendered = renderOneBlock();
        if (!rendered) {
            vTaskDelay(1);
            continue;
        }

        // Downmix AMY stereo L+R -> mono for ES8311 single-DAC hardware
        int16_t* dst = _audioRing[_ringWriteIdx];
        for (size_t i = 0; i < AMY_BLOCK_SIZE; ++i) {
            int32_t m = (static_cast<int32_t>(rendered[i * 2]) +
                         static_cast<int32_t>(rendered[i * 2 + 1])) >> 1;
            dst[i] = static_cast<int16_t>(m);
        }

        // Queue mono block to M5Speaker (128 int16 samples = 256 bytes)
        M5Cardputer.Speaker.playRaw(
            dst,
            AMY_BLOCK_SIZE,
            AMY_SAMPLE_RATE,
            false,
            1,
            0,
            false
        );

        // Advance to next ring buffer slot (0 -> 1 -> 2 -> 0)
        _ringWriteIdx = (_ringWriteIdx + 1) % RING_SLOTS;
    }
}
#else
void AudioEngine::renderStereoFrames(int16_t* outStereo, uint32_t frameCount) {
    uint32_t produced = 0;

    // 1. Flush any leftover stereo frames from the previous 128-frame AMY block
    if (_linuxLeftoverCount > 0) {
        uint32_t take = (_linuxLeftoverCount < frameCount)
            ? static_cast<uint32_t>(_linuxLeftoverCount)
            : frameCount;
        memcpy(outStereo,
               _linuxLeftover + _linuxLeftoverOffset * 2U,
               static_cast<size_t>(take) * 2U * sizeof(int16_t));
        _linuxLeftoverOffset += take;
        _linuxLeftoverCount -= take;
        produced += take;
    }

    // 2. Render fresh AMY_BLOCK_SIZE (128-frame) stereo blocks until request is filled
    while (produced < frameCount) {
        int16_t* rendered = renderOneBlock();
        uint32_t remain = frameCount - produced;
        if (!rendered) {
            memset(outStereo + produced * 2U, 0, static_cast<size_t>(remain) * 2U * sizeof(int16_t));
            return;
        }

        if (remain >= AMY_BLOCK_SIZE) {
            memcpy(outStereo + produced * 2U,
                   rendered,
                   static_cast<size_t>(AMY_BLOCK_SIZE) * 2U * sizeof(int16_t));
            produced += AMY_BLOCK_SIZE;
        } else {
            memcpy(outStereo + produced * 2U,
                   rendered,
                   static_cast<size_t>(remain) * 2U * sizeof(int16_t));
            size_t leftover = AMY_BLOCK_SIZE - remain;
            memcpy(_linuxLeftover,
                   rendered + remain * 2U,
                   leftover * 2U * sizeof(int16_t));
            _linuxLeftoverOffset = 0;
            _linuxLeftoverCount = leftover;
            produced += remain;
        }
    }
}

void AudioEngine::linuxAudioCallback(void* pDevice, void* pOutput, const void* /*pInput*/, uint32_t frameCount) {
    auto* dev = static_cast<ma_device*>(pDevice);
    auto* self = static_cast<AudioEngine*>(dev->pUserData);
    auto* out = static_cast<int16_t*>(pOutput);
    if (!self || !out) return;
    self->renderStereoFrames(out, frameCount);
}
#endif

} // namespace pond
