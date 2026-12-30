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
#include "native_engines.h"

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

#include <algorithm>

extern "C" { // AMY internals (patches.c, instrument.c) that amy.h does not declare
extern uint16_t* voice_to_base_osc;
int instrument_get_num_voices(int instrument_number, uint16_t* amy_voices);
}

namespace pond {

#ifndef AMY_USE_FIXEDPOINT
#error "FxBus expects AMY's 8.23 fixed-point sample buffers"
#endif

static AudioEngine* sEngine = nullptr; // AMY's bus hook has no user pointer

static constexpr int KICK_LANE = 0; // In `DRUM_LANE_NOTES`
static constexpr uint32_t paramBit(uint8_t id) { return 1UL << id; }
static constexpr uint32_t FILTER_KNOBS = paramBit(P_CUTOFF) | paramBit(P_RESONANCE);
static constexpr uint8_t CC_UNKNOWN = 0xFF;
static uint8_t ccValue(float v) { return static_cast<uint8_t>(v <= 0.0f ? 0 : v >= 1.0f ? 127 : v * 127.0f + 0.5f); }
static_assert(TRACK_PARAM_COUNT <= 32, "_modMask holds one bit per track parameter");

/**
 * @brief Note on AMY (1.2.224) portamento safety:
 *   AMY's `reset_modosc()` does not initialize `mod_synthinfo::last_logfreq`. On multi-voice
 *   synths (`voices > 1`), a freshly allocated voice can have uninitialized `last_logfreq`
 *   (NaN/huge pitch) if portamento is enabled on its first note.
 *   On 1-voice synths (MONO tracks) with TB-303 slides, `playStep()` ONLY glides when the note it
 *   slides from is still sounding, meaning the single voice has already rendered at least one block with
 *   `portamento_alpha == 0` and written a valid finite `last_logfreq`! So we safely enable
 *   real 65 ms AMY pitch glide on 1-voice tracks while using clean legato overlap on poly tracks.
 */
static constexpr uint16_t MONO_SLIDE_PORTAMENTO_MS = 65;

/** @brief One drum: a sample that AMY keeps in flash, and how to play it. */
struct DrumSound {
    uint8_t preset; ///< AMY's number for the sample
    uint8_t note;   ///< Pitch to play it at. 60 = as recorded, lower notes are slower and deeper
    float gain;     ///< The samples were recorded at very different levels
};

/** @brief The sound of each lane, with the values of AMY's own 808 kit (patch 258 in its `patches.h`). */
static const DrumSound DRUM_KIT[NUM_DRUM_LANES] = {
    {0,  60, 4.02f},  // BD
    {12, 45, 5.57f},  // SD
    {3,  60, 5.30f},  // CP
    {9,  60, 12.74f}, // CH
    {10, 60, 7.69f},  // OH
    {16, 61, 3.66f},  // LT
    {8,  60, 5.21f},  // CB
    {11, 62, 11.45f}, // MA
};

/**
 * @brief Default musical balance (base velocity) for each of the 8 drum lanes on Track 4.
 *
 * Multiplied by `0.85` (normal hit) or `1.25` (accented hit) and by Track 4's volume
 * before being sent to the drum kit. Keeps hi-hats and maracas softer than kicks/snares.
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
/** @brief Runs in the I2S interrupt when every queued block has been played and no new one is there: a real gap. */
static bool IRAM_ATTR onSpeakerGap(i2s_chan_handle_t, i2s_event_data_t*, void* telemetry) {
    auto* t = static_cast<AudioTelemetry*>(telemetry);
    t->dropouts = t->dropouts + 1;
    return false; // No task to wake up
}

/**
 * @brief Starts the ES8311 audio chip and the I2S queue that feeds it.
 *
 * Pond writes to the I2S driver itself instead of using `M5Speaker`, which adds silence as soon as its own short
 * queue is empty, even if the hardware still has sound to play. That left 5.8 ms to make each buffer, and a step that
 * starts many notes can take longer. Here the whole hardware queue is the safety margin.
 *
 * Pins on the Cardputer ADV: BCK = 41, WS (LRCLK) = 43, DOUT = 42, no MCLK: the chip uses BCK as its clock, and is
 * set up for 32 of them per frame. It has one DAC for the speaker and the headphones, so left and right are the same.
 */
bool AudioEngine::configureSpeaker() {
    // M5Unified knows how to wake up the chip. `begin()` does that and `end()` leaves it on, freeing the I2S port
    if (!M5Cardputer.Speaker.begin()) return false;
    M5Cardputer.Speaker.end();

    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    channel.dma_desc_num = SPEAKER_BLOCKS;
    channel.dma_frame_num = AMY_BLOCK_SIZE;
    channel.auto_clear = true; // Silence in a gap, instead of the last block again and again
    if (i2s_new_channel(&channel, &_speaker, nullptr) != ESP_OK) return false;

    i2s_std_config_t format = {};
    format.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AMY_SAMPLE_RATE);
    format.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
    format.gpio_cfg.mclk = I2S_GPIO_UNUSED;
    format.gpio_cfg.bclk = GPIO_NUM_41;
    format.gpio_cfg.ws = GPIO_NUM_43;
    format.gpio_cfg.dout = GPIO_NUM_42;
    format.gpio_cfg.din = I2S_GPIO_UNUSED;
    if (i2s_channel_init_std_mode(_speaker, &format) != ESP_OK) return false;

    i2s_event_callbacks_t events = {};
    events.on_send_q_ovf = onSpeakerGap;
    i2s_channel_register_event_callback(_speaker, &events, &_telemetry);
    return true; // `audioTaskLoop()` starts it once there is something to play
}
#endif // !POND_PLATFORM_LINUX

/**
 * @brief Initializes audio engine state and starts the platform audio thread/callback.
 */
bool AudioEngine::begin(const DawState& initialState) {
    // Snapshot initial UI state into the audio engine's private working copy
    for (int t = 0; t < NUM_TRACKS; ++t) {
        _tracks[t] = initialState.tracks[t];
        syncEffective(static_cast<uint8_t>(t));
    }
    memcpy(_globals, initialState.globals, sizeof(_globals));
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
    memset(_ccSent, CC_UNKNOWN, sizeof(_ccSent));
    _midiOutFlags.store(midiConfigToOutFlags(initialState.midi), std::memory_order_relaxed);
    _midiTrackMap.store(packMidiTrackMap(initialState.midi), std::memory_order_relaxed);
    _appliedMidiFlags = _midiOutFlags.load(std::memory_order_relaxed);
    _appliedMidiMap = _midiTrackMap.load(std::memory_order_relaxed);
    _telemetry.blockUs = (uint32_t)((1000000ULL * AMY_BLOCK_SIZE) / AMY_SAMPLE_RATE);
    _telemetry.bootStage = 0;

#ifndef POND_PLATFORM_LINUX
    // Grove Port A (G1/G2) is left untouched here so it stays dedicated to UART MIDI.
    if (!configureSpeaker()) return false;
    _initialized = true;

    // Pin dedicated AMY audio + sequencer task exclusively to Core 1:
    //   - Stack: 20480 bytes (20 KB) — AMY's init & patch parser need generous stack headroom
    //   - Priority: 2 — above idle (0) and Arduino loop (1), keeping audio stutter-free
    //   - Core ID: 1 — AMY's multicore helper render task is hard-pinned to Core 0
    //     (`AMY_RENDER_TASK_COREID` in amy.h), so PondAudio must live on the other core.
    //     The UI loop and hardware ISRs all sit on Core 0 (`-DARDUINO_RUNNING_CORE=0`).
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

void AudioEngine::previewStep(uint8_t track, const MelodicStep& step) {
    AudioCmd c = {};
    c.type = CMD_PREVIEW_STEP;
    c.paramA = track;
    memcpy(c.chord, step.notes, sizeof(c.chord));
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

uint8_t AudioEngine::midiPortsForTrack(uint8_t track) const {
    if (track >= NUM_TRACKS) return 0;
    return static_cast<uint8_t>((_midiTrackMap.load(std::memory_order_relaxed) >> (track * 8 + 6)) & 0x03U);
}

TrackOutRoute AudioEngine::midiRouteForTrack(uint8_t track) const {
    if (track >= NUM_TRACKS) return ROUTE_INT;
    uint32_t packed = _midiTrackMap.load(std::memory_order_relaxed);
    uint8_t rt = static_cast<uint8_t>((packed >> (track * 8 + 4)) & 0x03U);
    return (rt < ROUTE_COUNT) ? static_cast<TrackOutRoute>(rt) : ROUTE_INT;
}

void AudioEngine::pushMidiOut(uint8_t len, uint8_t b0, uint8_t b1, uint8_t b2, uint8_t ports) {
    MidiOutMsg msg;
    msg.len = len;
    msg.b0 = b0;
    msg.b1 = b1;
    msg.b2 = b2;
    msg.ports = ports;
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
            pushMidiOut(3, static_cast<uint8_t>(0xB0U | (was & 0x0FU)), 123, 0, was >> 6); // CC 123 All Notes Off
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
    memset(_ccSent, CC_UNKNOWN, sizeof(_ccSent));
}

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

void AudioEngine::setParam(uint8_t track, ParamId id, float value, bool quiet) {
    AudioCmd c = {};
    c.type = CMD_SET_PARAM;
    c.synth = quiet ? 1 : 0;
    c.paramA = track;
    c.paramB = static_cast<uint16_t>(id);
    c.value = value;
    sendCmd(c);
}

void AudioEngine::resetParams(uint8_t track, uint8_t group) {
    AudioCmd c = {};
    c.type = CMD_RESET_PARAMS;
    c.paramA = track;
    c.paramB = group;
    sendCmd(c);
}

void AudioEngine::unloadSong() {
    AudioCmd c = {};
    c.type = CMD_UNLOAD_SONG;
    sendCmd(c);
}

void AudioEngine::prepareFx(bool delay, bool reverb) {
    if (!_initialized) { // At startup, before the audio thread exists
        allocateFx(delay, reverb);
        return;
    }
    AudioCmd c = {};
    c.type = CMD_PREPARE_FX;
    c.paramA = delay ? 1 : 0;
    c.paramB = reverb ? 1 : 0;
    sendCmd(c);
}

void AudioEngine::allocateFx(bool delay, bool reverb) {
    const bool delayOk = !delay || _fx.prepareDelay();
    const bool reverbOk = !reverb || _fx.prepareReverb();
    if (!delayOk || !reverbOk) _fxLowRam.store(true, std::memory_order_relaxed);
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
 *   Track 0 (T1)    -> Synth 1
 *   Track 1 (T2)    -> Synth 2
 *   Track 2 (T3)    -> Synth 3
 *   Track 3 (drums) -> Synth 10 (`AMY_MIDI_CHANNEL_DRUMS`, standard General MIDI drums channel)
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
    return (track >= NUM_MELODIC_TRACKS || _tracks[track].isMono()) ? 1 : VOICES_PER_TRACK;
}

void AudioEngine::setMono(uint8_t track, bool mono) {
    if (track >= NUM_MELODIC_TRACKS || _tracks[track].isMono() == mono) return;
    TrackConfig knobs = _tracks[track];
    knobs.p[P_VOICES] = mono ? 1.0f : 0.0f;
    _tracks[track].p[P_VOICES] = knobs.p[P_VOICES];
    // While a song loads there is no synth yet: `setTrackPatch()` will create it with the right voices
    if (!instrument_number_exists(synthChannelForTrack(track), nullptr)) return;

    // AMY can't change the voices of a synth: load the patch again, then put the knobs back where they were
    configureSynthTrack(track, knobs.engine, knobs.patchIdx);
    if (_pendingFilterSnapshot[track]) snapshotFactoryFilter(track); // Before our filter covers the patch's own
    _tracks[track] = knobs;
    syncEffective(track);
    applyParamGroups(track, PF_FILTER | PF_ADSR | PF_OSC);
}

float AudioEngine::masterGain() const {
    const float v = _masterVol < 0.0f ? 0.0f : (_masterVol > 1.0f ? 1.0f : _masterVol);
    return v * sqrtf(v) * 1.4f;
}

void AudioEngine::applyMasterVolume() {
    // The perceptual curve of `masterGain()` is applied in AMY's high-precision summing bus BEFORE
    // soft-clipping and smoothly sample-ramped across the block by AMY (zero clicks):
    //   0.40 -> 0.35 (clean default headroom)
    //   0.75 -> 0.91 (full punchy mix)
    //   1.00 -> 1.40 (loud max output, gently engages AMY soft-clipper on big peaks)
    for (uint8_t bus = 0; bus < NUM_TRACKS; ++bus) {
        amy_event e = amy_default_event();
        e.bus = bus;
        e.volume = masterGain() * busMonoGain(AMY_NCHANS);
        amy_add_event(&e);
    }
}

void AudioEngine::setBusEq(uint8_t bus, float lowDb, float midDb, float highDb) {
    amy_event e = amy_default_event();
    e.bus = bus;
    e.eq_l = lowDb;
    e.eq_m = midDb;
    e.eq_h = highDb;
    amy_add_event(&e);
}

/**
 * @brief Loads an engine + preset onto a melodic track's AMY synth channel (1, 2, or 3).
 *
 * AMY built-in patch number ranges:
 *   - 0..127   : Juno-6 analog polyphonic patches (`ENGINE_JUNO`)
 *   - 128..255 : Yamaha DX7 6-operator FM patches (`ENGINE_DX7`)
 * The drums are not a patch: `setupDrumKit()` creates them once, on Synth 10.
 *
 * Sets `SYNTH_FLAGS_NO_NOTE_WARNINGS` so unmatched note-offs never write blocking UART logs from Core 0,
 * The mixer fader is applied to the track's bus in `busHook()`, so it is unaffected by patch swaps.
 */
void AudioEngine::configureSynthTrack(uint8_t track, EngineType engine, uint8_t patchIdx) {
    if (track >= NUM_MELODIC_TRACKS) return;
    _tracks[track].engine = engine;
    _tracks[track].patchIdx = patchIdx;
    _tracks[track].loadPatchDefaults();
    _factoryFilter[track].valid = false;
    _factoryAdsr[track].valid = false;
    // Forget filter/envelope modulation so `tickModulation()` re-applies it to the new patch
    for (uint8_t id = 0; id < TRACK_PARAM_COUNT; ++id) {
        if (paramDef(id).flags & (PF_FILTER | PF_ADSR | PF_OSC)) _modMask[track] &= ~paramBit(id);
    }
    syncEffective(track);
    _pendingFilterSnapshot[track] = true;
    _monoLastNote[track] = -1;
    _seqSlideFromPrev[track] = false;
    _trackPortamento[track] = 0;

    // Silence any sounding sequencer or live note on this synth before swapping its patch
    uint8_t synthCh = synthChannelForTrack(track);
    releaseSeqNotes(track);
    releasePreviewNote(track);
    if (instrument_number_exists(synthCh, nullptr)) {
        amy_event off = amy_default_event();
        off.synth = synthCh;
        off.velocity = 0.0f; // velocity=0 with no midi_note = all-notes-off on this synth
        amy_add_event(&off);
    }

    if (engine == ENGINE_DRUMS) {
        return;
    }

    uint8_t voices = voicesForTrack(track);

    // Juno patches bring their own bus EQ, the others don't: start flat so nothing lingers
    setBusEq(track, 0.0f, 0.0f, 0.0f);

    amy_event e = amy_default_event();
    e.synth = synthCh;
    e.bus = track; // One AMY bus per track, for the FX sends
    e.synth_flags = SYNTH_FLAGS_NO_NOTE_WARNINGS;
    native::configure(track, engine, voices, &_eff[track][P_OSC1]);
    if (isNativeEngine(engine)) {
        e.num_voices = voices;
        e.oscs_per_voice = 1;
        amy_add_event(&e);

        amy_event osc = amy_default_event();
        osc.synth = synthCh;
        osc.osc = 0;
        osc.bus = track;
        osc.wave = CUSTOM;
        osc.freq_coefs[COEF_CONST] = 440.0f;
        osc.freq_coefs[COEF_NOTE] = 1.0f;
        osc.freq_coefs[COEF_BEND] = 1.0f;
        osc.amp_coefs[COEF_CONST] = 1.0f;
        osc.amp_coefs[COEF_VEL] = 1.0f;
        osc.amp_coefs[COEF_EG0] = 1.0f;
        amy_add_event(&osc);
        amy_execute_deltas(); // The filter is written straight to the oscillators, so they must exist
        _pendingFilterSnapshot[track] = false;
        applyParamGroups(track, PF_FILTER | PF_ADSR);
        return;
    }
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
            // Curated Piano bank: fast FM/Juno pianos
            switch (patchIdx % PIANO_PATCH_COUNT) {
                case 0:
                    e.num_voices = voices;
                    e.patch_number = 128 + 7; // DX7 Piano (fast 6-op FM)
                    break;
                case 1:
                    e.num_voices = voices;
                    e.patch_number = 128 + 10; // DX7 E.Piano 1 (Rhodes-like FM)
                    break;
                default:
                    e.num_voices = voices;
                    e.patch_number = 7; // Juno Piano (warm analog)
                    break;
            }
            break;
        default:
            e.num_voices = voices;
            e.patch_number = 0;
            break;
    }
    const uint32_t failuresBefore = amy_get_oom_count();
    amy_add_event(&e);
    // A patch is hundreds of small changes, waiting in a pool that never shrinks once it has grown.
    // Applying them now, instead of at the next block, keeps three patches from being in there together.
    amy_execute_deltas();
    if (amy_get_oom_count() != failuresBefore) _soundLowRam.store(true, std::memory_order_relaxed);
}

/**
 * The kit is one AMY synth with a single voice of eight oscillators, one per drum.
 * AMY has a ready-made kit (patch 258), but it creates 38 oscillators, about 660 bytes each.
 */
void AudioEngine::setupDrumKit() {
    amy_event kit = amy_default_event();
    kit.synth = AMY_MIDI_CHANNEL_DRUMS;
    kit.num_voices = 1;
    kit.oscs_per_voice = NUM_DRUM_LANES;
    kit.synth_flags = SYNTH_FLAGS_IGNORE_NOTE_OFFS | SYNTH_FLAGS_NO_NOTE_WARNINGS; // Samples play to their end
    kit.bus = DRUM_TRACK;
    amy_add_event(&kit);

    for (int lane = 0; lane < NUM_DRUM_LANES; ++lane) {
        amy_event sound = amy_default_event();
        sound.synth = AMY_MIDI_CHANNEL_DRUMS;
        sound.osc = static_cast<uint16_t>(lane);
        sound.bus = DRUM_TRACK;
        sound.wave = PCM;
        sound.preset = DRUM_KIT[lane].preset;
        amy_add_event(&sound);
    }
    setBusEq(DRUM_TRACK, 7.0f, -3.0f, -3.0f); // Punchy low end
}

void AudioEngine::playDrum(int lane, float velocity) {
    if (lane < 0 || lane >= NUM_DRUM_LANES) return;
    amy_event hit = amy_default_event();
    hit.synth = AMY_MIDI_CHANNEL_DRUMS;
    hit.osc = static_cast<uint16_t>(lane); // Without it, AMY would play all eight at once
    hit.midi_note = DRUM_KIT[lane].note;
    hit.velocity = std::min(velocity, 1.0f) * DRUM_KIT[lane].gain;
    amy_add_event(&hit);
}

void AudioEngine::playLiveNote(uint8_t track, uint8_t note, float velocity) {
    if (track == DRUM_TRACK) {
        const int lane = drumLaneForNote(note);
        if (lane == KICK_LANE) _beatsSinceKick = 0.0f;
        playDrum(lane, velocity);
        return;
    }
    amy_event e = amy_default_event();
    e.synth = synthChannelForTrack(track);
    e.midi_note = note;
    e.velocity = velocity; // The track's mix level is applied in `busHook()`
    amy_add_event(&e);
}

/**
 * @brief Initializes the AMY synthesizer engine inside the Core 0 task.
 *
 * Memory & CPU tuning for ESP32-S3FN8 (320 KB internal DRAM, no PSRAM):
 *   - `cfg.audio = AMY_AUDIO_IS_NONE`: we pull PCM blocks manually via `amy_update()` and feed
 *     them to the speaker's queue, so AMY does not spawn its own I2S driver or extra tasks.
 *   - `reverb = 0`, `chorus = 0`, `echo = 0`: AMY's stereo reverb takes ~110 KB and its echo
 *     ~260 KB, so `FxBus` provides small mono versions through the bus postprocess hook instead.
 *   - `multicore = 1`, `multithread = 0`: `amy_update()` (called from this Core 1 task) wakes AMY's
 *     helper render task on Core 0, renders the upper half of the oscs here, and waits for the helper's
 *     lower half. AMY alternates new voices between the halves. No extra locking is needed: every
 *     `amy_add_event()` happens in this task outside `amy_update()`, while the helper is idle.
 *   - One bus per track (needed for the FX sends), `max_oscs = 224`: fits every engine combination on all 4 tracks.
 */
void AudioEngine::initAmy() {
    _telemetry.bootStage = 1;
    _telemetry.live = _eff;
    _telemetry.liveMask = _modMask;
    _telemetry.liveGlobals = _effGlobals;

    amy_config_t cfg = amy_default_config();
    cfg.audio = AMY_AUDIO_IS_NONE;
    cfg.features.startup_bleep = 0;
    cfg.features.default_synths = 0;
    cfg.features.audio_in = 0;
    cfg.features.reverb = 0;
    cfg.features.chorus = 0;
    cfg.features.echo = 0;
    cfg.features.custom = 1; // Pond's own engines
    static bool customSet = false;
    if (!customSet) amy_set_custom(native::oscillator());
    customSet = true;
    cfg.features.partials = 0; // Only the grand piano patch (256) used them; it needs too much RAM
#ifndef POND_PLATFORM_LINUX
    // Split osc rendering across both cores (this task on Core 1 + AMY's helper on Core 0)
    cfg.platform.multicore = 1;
#else
    // Desktop / Linux renders single-threaded inside the real-time miniaudio callback
    cfg.platform.multicore = 0;
#endif
    cfg.platform.multithread = 0;
    // Generous on purpose: AMY needs each voice's oscs to be consecutive, and patch changes
    // fragment the table.
    cfg.max_buses = NUM_TRACKS;
    sEngine = this;
    cfg.amy_external_bus_postprocess_hook = &AudioEngine::busHook;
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

    setupDrumKit();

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

void AudioEngine::sendNoteOff(uint8_t track, int8_t note, uint8_t midiFlag) {
    // With one voice, AMY releases it on ANY note-off, whatever its pitch. A late note-off for an old note
    // would cut the new one, so it is only sent if that note is still the one sounding.
    const bool mono = voicesForTrack(track) == 1;
    if (!mono || _monoLastNote[track] == note) {
        amy_event off = amy_default_event();
        off.synth = synthChannelForTrack(track);
        off.midi_note = static_cast<uint8_t>(note);
        off.velocity = 0.0f;
        amy_add_event(&off);
        if (mono) _monoLastNote[track] = -1;
    }
    sendMidiNoteOff(track, note, midiFlag);
}

void AudioEngine::sendMidiNoteOff(uint8_t track, int8_t note, uint8_t midiFlag) {
    if ((_midiOutFlags.load(std::memory_order_relaxed) & midiFlag) && midiRouteForTrack(track) != ROUTE_INT) {
        pushMidiOut(3, static_cast<uint8_t>(0x80U | midiChannelForTrack(track)), static_cast<uint8_t>(note & 0x7F), 0,
                    midiPortsForTrack(track));
    }
}

void AudioEngine::releaseHeldNote(uint8_t track, HeldNote& held) {
    if (held.note < 0) return;
    sendNoteOff(track, held.note, MIDI_FLAG_OUT_SEQ);
    held = HeldNote{};
}

void AudioEngine::releaseSeqNotes(uint8_t track) {
    if (track >= NUM_MELODIC_TRACKS) return;
    for (HeldNote& held : _heldNotes[track]) releaseHeldNote(track, held);
}

AudioEngine::HeldNote& AudioEngine::makeRoomForNote(uint8_t track, int8_t note) {
    // A 100% note ends exactly where the next one starts, but its countdown may be a block or two late
    constexpr int32_t ENDING_NOW = 2 * AMY_BLOCK_SIZE;
    const bool mono = voicesForTrack(track) == 1;
    HeldNote* room = nullptr;
    for (HeldNote& held : _heldNotes[track]) {
        if (held.fromLastStep) continue; // Another note of the same chord, just started
        if (mono || held.note == note || held.samplesLeft <= ENDING_NOW) releaseHeldNote(track, held);
        if (!room || held.samplesLeft < room->samplesLeft) room = &held; // Free slots have 0 left
    }
    if (!room) room = &_heldNotes[track][0]; // Can't happen: a chord has no more notes than there are slots
    releaseHeldNote(track, *room); // All slots busy: drop the note closest to its end
    return *room;
}

void AudioEngine::releasePreviewNote(uint8_t track) {
    if (track >= NUM_MELODIC_TRACKS) return;
    for (uint8_t& note : _previewNotes[track]) {
        if (note != 0) sendNoteOff(track, static_cast<int8_t>(note), MIDI_FLAG_OUT_LIVE);
        note = 0;
    }
    _previewRemain[track] = 0;
}

void AudioEngine::advancePreviewGates(uint32_t samplesRendered) {
    for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        if (_previewRemain[t] > 0) {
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
                if (tr < NUM_MELODIC_TRACKS) setPortamento(tr, 0);

                playLiveNote(tr, cmd.note, cmd.value);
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
                            static_cast<uint8_t>(cmd.note & 0x7F), static_cast<uint8_t>(v7), midiPortsForTrack(tr));
            }
            _telemetry.trackPulse[tr] = 255; // Flash track activity LED on GUI
            break;
        }
        case CMD_NOTE_OFF: {
            uint8_t tr = (cmd.paramA < NUM_TRACKS) ? cmd.paramA : 0;
            const TrackOutRoute route = midiRouteForTrack(tr);
            if (route != ROUTE_EXT) {
                // On 1-voice synths (MONO tracks), ignore stale key releases that don't match the sounding note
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
                            static_cast<uint8_t>(cmd.note & 0x7F), 0, midiPortsForTrack(tr));
            }
            break;
        }
        case CMD_PREVIEW_STEP: {
            const uint8_t tr = cmd.paramA;
            if (tr >= NUM_MELODIC_TRACKS || _tracks[tr].muted) break;
            constexpr float VELOCITY = 0.75f;
            constexpr int32_t LENGTH = AMY_SAMPLE_RATE * 180 / 1000; // 180 ms
            // Release the notes of the previous one right away, so that typing fast never piles up voices
            releasePreviewNote(tr);
            setPortamento(tr, 0);

            const TrackOutRoute route = midiRouteForTrack(tr);
            const bool midiOut = route != ROUTE_INT &&
                (_midiOutFlags.load(std::memory_order_relaxed) & MIDI_FLAG_OUT_LIVE);
            const bool mono = voicesForTrack(tr) == 1;
            for (int i = 0; i < (mono ? 1 : MAX_CHORD_NOTES) && cmd.chord[i] != 0; ++i) {
                const uint8_t note = cmd.chord[i];
                if (route != ROUTE_EXT) {
                    playLiveNote(tr, note, VELOCITY);
                    if (mono) _monoLastNote[tr] = static_cast<int8_t>(note);
                }
                if (midiOut) {
                    pushMidiOut(3, static_cast<uint8_t>(0x90U | midiChannelForTrack(tr)), note,
                                ccValue(VELOCITY), midiPortsForTrack(tr));
                }
                _previewNotes[tr][i] = note;
            }
            _previewRemain[tr] = LENGTH;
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
                for (HeldNote& held : _heldNotes[t]) held = HeldNote{};
                _monoLastNote[t] = -1;
                _seqSlideFromPrev[t] = false;
                memset(_previewNotes[t], 0, sizeof(_previewNotes[t]));
                _previewRemain[t] = 0;
            }
            _fx.clear();
            if (_midiOutFlags.load(std::memory_order_relaxed) & (MIDI_FLAG_OUT_SEQ | MIDI_FLAG_OUT_LIVE)) {
                for (uint8_t t = 0; t < NUM_TRACKS; ++t) {
                    if (midiRouteForTrack(t) != ROUTE_INT) {
                        uint8_t ch = midiChannelForTrack(t);
                        pushMidiOut(3, static_cast<uint8_t>(0xB0U | ch), 123, 0, midiPortsForTrack(t)); // CC 123 All Notes Off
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
            if (tr < NUM_TRACKS) memset(_ccSent[tr], CC_UNKNOWN, sizeof(_ccSent[tr]));
            break;
        }
        case CMD_UNLOAD_SONG: {
            for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
                releaseSeqNotes(t);
                releasePreviewNote(t);
                _pendingFilterSnapshot[t] = false; // Its patch is about to disappear
                native::configure(t, ENGINE_JUNO, 0, nullptr); // Not one of our engines: frees their tables
                amy_event remove = amy_default_event();
                remove.synth = synthChannelForTrack(t);
                remove.num_voices = 0; // AMY's way to delete a synth
                amy_add_event(&remove);
            }
            amy_execute_deltas(); // Events wait until the next block. We need the RAM now
            _fx.releaseMemory();
            break;
        }
        case CMD_PREPARE_FX:
            allocateFx(cmd.paramA != 0, cmd.paramB != 0);
            break;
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
                for (float& phase : _lfoPhase) phase = 0.0f; // LFOs start on the downbeat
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
                    releaseSeqNotes(t);
                }
            }
            break;
        }
        case CMD_TRANSPORT_STOP:
            hardStop();
            break;
        case CMD_SET_TRACK_MUTE: {
            if (cmd.paramA < NUM_TRACKS) {
                _tracks[cmd.paramA].muted = (cmd.paramB != 0);
                // Immediately silence a melodic track if muted mid-note
                if (cmd.paramA < NUM_MELODIC_TRACKS && _tracks[cmd.paramA].muted) {
                    releaseSeqNotes(cmd.paramA);
                    releasePreviewNote(cmd.paramA);
                }
            }
            break;
        }
        case CMD_SET_PARAM:
            setParamValue(cmd.paramA, static_cast<uint8_t>(cmd.paramB), cmd.value);
            if (cmd.synth && cmd.paramA < NUM_TRACKS) {
                for (int i = 0; i < CC_PARAM_COUNT; ++i) {
                    if (CC_PARAMS[i].param == cmd.paramB) _ccSent[cmd.paramA][i] = ccValue(cmd.value);
                }
            }
            break;
        case CMD_RESET_PARAMS: {
            const uint8_t t = cmd.paramA;
            const uint8_t group = static_cast<uint8_t>(cmd.paramB & (PF_FILTER | PF_ADSR));
            if (t >= NUM_MELODIC_TRACKS) break;
            _tracks[t].resetParams(group);
            syncEffective(t);
            applyParamGroups(t, group);
            break;
        }
    }
}

void AudioEngine::setParamValue(uint8_t track, uint8_t id, float value) {
    if (isGlobalParam(id)) {
        _globals[id - P_GLOBAL_FIRST] = clampParam(id, value);
        return;
    }
    if (!isTrackParam(id) || track >= NUM_TRACKS) return;
    if (id == P_VOICES) {
        setMono(track, value > 0.5f);
        return;
    }
    const uint8_t flags = paramDef(id).flags;
    if ((flags & PF_MELODIC) && track >= NUM_MELODIC_TRACKS) return;

    if ((flags & (PF_FILTER | PF_ADSR)) && _pendingFilterSnapshot[track]) {
        // Capture the factory filter/ADSR BEFORE a saved project or quick tweak touches osc 0
        amy_execute_deltas();
        snapshotFactoryFilter(track);
    }
    TrackConfig& tr = _tracks[track];
    tr.p[id] = clampParam(id, value);
    if (flags & PF_FILTER) tr.filterOverride = true;
    if (flags & PF_ADSR) tr.adsrOverride = true;
    syncEffective(track);
    if (!(_modMask[track] & paramBit(id))) applyParamGroups(track, flags);
}

float AudioEngine::baseValue(uint8_t track, uint8_t id) const {
    const TrackConfig& tr = _tracks[track];
    if (track < NUM_MELODIC_TRACKS && !tr.filterOverride && _factoryFilter[track].valid &&
        _factoryFilter[track].filterType != FILTER_NONE) {
        const FactoryFilter& ff = _factoryFilter[track];
        if (id == P_CUTOFF && ff.hasFreq) return cutoffHzToNorm(ff.freqHz);
        if (id == P_RESONANCE) return clampParam(id, (ff.resonance - 0.7f) / 9.3f);
    }
    return tr.p[id];
}

void AudioEngine::syncEffective(uint8_t track) {
    for (uint8_t id = 0; id < TRACK_PARAM_COUNT; ++id) {
        if (!(_modMask[track] & paramBit(id))) _eff[track][id] = baseValue(track, id);
    }
}

void AudioEngine::applyParamGroups(uint8_t track, uint8_t groups) {
    if (track >= NUM_MELODIC_TRACKS) return;
    if ((groups & PF_OSC) && _tracks[track].engine == ENGINE_ANALOG) groups |= PF_FILTER; // FENV
    if (groups & PF_FILTER) {
        if (_tracks[track].filterOverride || (_modMask[track] & FILTER_KNOBS)) applyTrackFilter(track);
        else restoreFactoryFilter(track);
    }
    if (groups & PF_ADSR) {
        bool modulated = false;
        for (uint8_t id = P_ENV_ATTACK; id <= P_ENV_RELEASE; ++id) modulated |= (_modMask[track] & paramBit(id)) != 0;
        if (_tracks[track].adsrOverride || modulated) applyTrackAdsr(track);
        else restoreFactoryAdsr(track);
    }
}

bool AudioEngine::motionValue(const MotionLane& lane, float& out) const {
    const uint8_t cur = lane.val[_currentStep];
    if (cur == MOTION_EMPTY) return false;
    out = static_cast<float>(cur);
    const uint8_t next = lane.val[(_currentStep + 1) % NUM_STEPS];
    if (next != MOTION_EMPTY && _currentStep + 1 < NUM_STEPS) {
        const float frac = static_cast<float>(_sampleAccum / stepDurationSamples(_currentStep));
        out += (static_cast<float>(next) - out) * (frac > 1.0f ? 1.0f : frac);
    }
    out /= MOTION_SCALE;
    return true;
}

void AudioEngine::sendMovedCcs(uint8_t track, const float* target, uint32_t mask) {
    if (!(_midiOutFlags.load(std::memory_order_relaxed) & MIDI_FLAG_CC_OUT) || midiRouteForTrack(track) == ROUTE_INT) return;
    for (int i = 0; i < CC_PARAM_COUNT; ++i) {
        const uint8_t id = CC_PARAMS[i].param;
        if (track >= NUM_MELODIC_TRACKS && (paramDef(id).flags & PF_MELODIC)) continue;
        const bool automated = (mask & paramBit(id)) != 0;
        const uint8_t v = ccValue(automated ? target[id] : baseValue(track, id));
        uint8_t& sent = _ccSent[track][i];
        if (v == sent) continue;
        if (sent == CC_UNKNOWN && !automated) { // A new sound: only movements are sent, not where its knobs start
            sent = v;
            continue;
        }
        if (_midiOutQueue.size() > 64) return; // Leave room for notes; retried on the next tick
        pushMidiOut(3, static_cast<uint8_t>(0xB0U | midiChannelForTrack(track)), CC_PARAMS[i].cc, v, midiPortsForTrack(track));
        sent = v;
    }
}

float AudioEngine::kickDip() const {
    constexpr float DIP_BEATS = 0.75f;
    if (_beatsSinceKick >= DIP_BEATS) return 0.0f;
    const float left = 1.0f - _beatsSinceKick / DIP_BEATS;
    return left * left;
}

void AudioEngine::tickGlobalMotion() {
    uint32_t mask = 0;
    float target[GLOBAL_PARAM_COUNT];
    memcpy(target, _globals, sizeof(target));
    const PatternBank* bank = _patternBankPtr.load(std::memory_order_acquire);
    if (_playing && bank) {
        for (const MotionLane& lane : bank->slots[_currentPlayPattern].motion) {
            if (!isGlobalParam(lane.param)) continue;
            const int i = lane.param - P_GLOBAL_FIRST;
            if (motionValue(lane, target[i])) mask |= 1UL << i;
        }
    }
    memcpy(_effGlobals, target, sizeof(target));
    _telemetry.liveGlobalMask = mask;
}

void AudioEngine::applyLofi(int16_t* samples) {
    const auto knob = [this](uint8_t id) { return _effGlobals[id - P_GLOBAL_FIRST]; };
    Lofi::Amounts amounts;
    // The needle is on the record only while the song plays, and the kick pushes the noise down like a compressor
    amounts.dust = _playing ? knob(P_DUST) * (1.0f - 0.6f * kickDip()) : 0.0f;
    amounts.wobble = knob(P_WOBBLE);
    amounts.age = knob(P_AGE);
    _lofi.process(samples, AMY_BLOCK_SIZE, AMY_NCHANS, amounts, masterGain());
}

void AudioEngine::tickModulation() {
    tickGlobalMotion();
    for (uint8_t t = 0; t < NUM_TRACKS; ++t) {
        const float beats = LFO_RATE_BEATS[static_cast<int>(_tracks[t].p[P_LFO_RATE])];
        _lfoPhase[t] += static_cast<float>(AMY_BLOCK_SIZE) * static_cast<float>(_bpm) /
                        (60.0f * static_cast<float>(AMY_SAMPLE_RATE) * beats);
        if (_lfoPhase[t] >= 1.0f) {
            _lfoPhase[t] -= floorf(_lfoPhase[t]);
            _randomState = _randomState * 1664525U + 1013904223U;
            _lfoRandom[t] = static_cast<float>(_randomState >> 16) / 32767.5f - 1.0f;
        }
    }

    const uint8_t t = _modTrack;
    _modTrack = static_cast<uint8_t>((_modTrack + 1) % NUM_TRACKS);
    if (t < NUM_MELODIC_TRACKS && _pendingFilterSnapshot[t]) return; // Patch still settling

    float target[TRACK_PARAM_COUNT];
    uint32_t mask = 0;
    const PatternBank* bank = _patternBankPtr.load(std::memory_order_acquire);
    if (_playing && bank) {
        for (const MotionLane& lane : bank->slots[_currentPlayPattern].motion) {
            if (lane.track != t || !isTrackParam(lane.param)) continue;
            if (motionValue(lane, target[lane.param])) mask |= paramBit(lane.param);
        }
    }
    sendMovedCcs(t, target, mask); // Before the LFO, which would flood a serial cable
    const float depth = (mask & paramBit(P_LFO_DEPTH)) ? target[P_LFO_DEPTH] : _tracks[t].p[P_LFO_DEPTH];
    if (depth > 0.0f) {
        const uint8_t id = LFO_DEST_PARAM[static_cast<int>(_tracks[t].p[P_LFO_DEST])];
        if (t < NUM_MELODIC_TRACKS || !(paramDef(id).flags & PF_MELODIC)) {
            const float base = (mask & paramBit(id)) ? target[id] : baseValue(t, id);
            const float wave = lfoWave(static_cast<uint8_t>(_tracks[t].p[P_LFO_SHAPE]), _lfoPhase[t], _lfoRandom[t]);
            target[id] = clampParam(id, base + wave * depth * 0.5f);
            mask |= paramBit(id);
        }
    }

    const uint32_t changed = mask ^ _modMask[t]; // Parameters that just became, or stopped being, modulated
    if (!mask && !changed) return;
    _modMask[t] = mask;
    uint8_t groups = 0;
    for (uint8_t id = 0; id < TRACK_PARAM_COUNT; ++id) {
        const uint32_t bit = paramBit(id);
        if (mask & bit) {
            if ((changed & bit) || fabsf(target[id] - _eff[t][id]) > 0.0015f) {
                _eff[t][id] = target[id];
                groups |= paramDef(id).flags;
            }
        } else if (changed & bit) {
            _eff[t][id] = baseValue(t, id);
            groups |= paramDef(id).flags;
        }
    }
    applyParamGroups(t, groups);
}

void AudioEngine::busHook(uint16_t bus, int32_t* buf, uint16_t len) {
    AudioEngine* self = sEngine;
    if (!self || bus >= NUM_TRACKS) return;
    if (bus == 0) self->_fx.beginBlock();

    // Before the level, like a pedal before a mixer. Measured on real songs: the 808 is about five times louder
    const float usualPeak = (bus == DRUM_TRACK) ? 6.0f : 1.25f;
    self->_drive[bus].process(buf, len, AMY_NCHANS, self->_eff[bus][P_DRIVE], usualPeak);

    // Track level, eased over a few blocks and ramped per sample so faders and LFOs never click
    float& gain = self->_busGain[bus];
    const float target = self->_eff[bus][P_VOLUME] * (1.0f - self->_eff[bus][P_DUCK] * self->kickDip());
    const float start = gain;
    gain = (fabsf(target - start) < 0.0005f) ? target : start + (target - start) * 0.4f;
    constexpr float Q30 = 1073741824.0f;
    const int32_t step = static_cast<int32_t>((gain - start) * Q30 / static_cast<float>(len));
    for (int c = 0; c < AMY_NCHANS; ++c) {
        int32_t g = static_cast<int32_t>(start * Q30);
        for (int32_t* p = buf + c * len, * const end = p + len; p < end; ++p) {
            *p = static_cast<int32_t>((static_cast<int64_t>(*p) * g) >> 30);
            g += step;
        }
    }

    self->_fx.addSend(static_cast<uint8_t>(bus), buf, len, AMY_NCHANS, self->_eff[bus][P_DELAY_SEND], self->_eff[bus][P_REVERB_SEND]);
    if (bus == NUM_TRACKS - 1) {
        const float beats = DELAY_TIME_BEATS[static_cast<int>(self->_effGlobals[P_DELAY_TIME - P_GLOBAL_FIRST])];
        self->_fx.setDelay(beats * 60.0f * static_cast<float>(AMY_SAMPLE_RATE) / static_cast<float>(self->_bpm),
                           self->_effGlobals[P_DELAY_FEEDBACK - P_GLOBAL_FIRST]);
        self->_fx.setReverb(self->_effGlobals[P_REVERB_SIZE - P_GLOBAL_FIRST]);
        self->_fx.render(buf, len, AMY_NCHANS);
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

double AudioEngine::noteDurationSamples(uint8_t step, uint8_t gate) const {
    if (gate <= GATE_FULL_STEP) return stepDurationSamples(step) * (gate < 1 ? 1 : gate) / GATE_FULL_STEP;
    double total = 0.0;
    for (int i = 0; i < gateToSteps(gate); ++i) total += stepDurationSamples(static_cast<uint8_t>(step + i)); // Swing: steps differ
    return total;
}

void AudioEngine::hardStop() {
    const bool wasPlaying = _playing;
    _playing = false;
    _telemetry.playing = false;
    _currentStep = 0;
    _sampleAccum = 0.0;
    _midiClockAccum = 0.0;
    _telemetry.stepPos = packStepPos(0, 0);
    _songRow = _songRepeat = 0;
    _telemetry.songRow = _telemetry.songRepeat = 0;
    memset(_recSkipMelodic, 0, sizeof(_recSkipMelodic));
    memset(_recSkipDrum, 0, sizeof(_recSkipDrum));
    if (wasPlaying && (_midiOutFlags.load(std::memory_order_relaxed) & MIDI_FLAG_CLOCK_OUT)) {
        pushMidiOut(1, 0xFC); // MIDI Stop
    }
    for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        releaseSeqNotes(t);
    }
}

bool AudioEngine::advanceSong(const PatternBank& bank, bool advance) {
    const int8_t queued = _queuedRow.exchange(-1, std::memory_order_acq_rel);
    if (queued >= 0 && queued < bank.rowCount) {
        _songRow = static_cast<uint8_t>(queued);
        _songRepeat = 0;
    } else if (!_inSong || !advance) {
        _songRepeat = 0; // Song mode was just switched on, or Play was pressed: begin the row again
    } else if (!nextSongBar(bank, _songRow, _songRepeat)) {
        return false;
    }
    if (_songRow >= bank.rowCount) _songRow = 0;
    const SongRow& row = bank.rows[_songRow];
    _inSong = true;
    _currentPlayPattern = row.pattern % NUM_PATTERNS;
    _barTranspose = row.transpose;
    _barMutes = row.mutes;
    _telemetry.songRow = _songRow;
    _telemetry.songRepeat = _songRepeat;
    _telemetry.playingPattern = _currentPlayPattern;
    return true;
}

void AudioEngine::advancePattern(bool advance, bool loop) {
    const PatternBank* patBank = _patternBankPtr.load(std::memory_order_acquire);
    if (!patBank) return;

    // Atomically read and clear the queued pattern in one step (no race window if Core 1 writes in between!)
    const int8_t queuedPattern = _queuedPattern.exchange(-1, std::memory_order_acq_rel);
    if (patBank->playsSong()) {
        if (!advanceSong(*patBank, advance)) hardStop();
        return;
    }
    _inSong = false;
    _barTranspose = 0;
    _barMutes = 0;
    _queuedRow.store(-1, std::memory_order_relaxed);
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

void AudioEngine::setPortamento(uint8_t track, uint16_t ms) {
    if (_trackPortamento[track] == ms) return;
    amy_event e = amy_default_event();
    e.synth = synthChannelForTrack(track);
    e.portamento_ms = ms;
    amy_add_event(&e);
    _trackPortamento[track] = ms;
}

void AudioEngine::startSeqNote(uint8_t track, uint8_t note, bool accent) {
    if (track >= NUM_MELODIC_TRACKS) return;
    const TrackOutRoute route = midiRouteForTrack(track);
    if (route != ROUTE_EXT) { // The mix level is applied later, in `busHook()`
        amy_event e = amy_default_event();
        e.synth = synthChannelForTrack(track);
        e.midi_note = note;
        e.velocity = accent ? 0.92f : 0.62f;
        amy_add_event(&e);
        if (voicesForTrack(track) == 1) _monoLastNote[track] = static_cast<int8_t>(note);
    }
    if (route != ROUTE_INT && (_midiOutFlags.load(std::memory_order_relaxed) & MIDI_FLAG_OUT_SEQ)) {
        pushMidiOut(3, static_cast<uint8_t>(0x90U | midiChannelForTrack(track)), note, accent ? 117 : 80,
                    midiPortsForTrack(track));
    }
}

/**
 * Slides work like on a TB-303: `STEP_SLIDE` ties a step to the next one that has notes.
 *   - A step that slides lasts at least 105% of its length, so its notes still sound when the next step starts.
 *   - The next step starts first, and only then are the old notes released. On a MONO track, AMY glides
 *     the pitch of its only voice. On a POLY track the two overlap, without a gap.
 */
void AudioEngine::playStep(uint8_t track, uint8_t step, const MelodicStep& notes) {
    const bool mono = voicesForTrack(track) == 1;
    const bool accent = (notes.flags & STEP_ACCENT) != 0;
    const bool slideOut = (notes.flags & STEP_SLIDE) != 0;

    // 1. The notes we slide from, if any still sound. Their slots are free from now on
    int8_t slideFrom[MAX_HELD_NOTES];
    int slideFromCount = 0;
    for (HeldNote& held : _heldNotes[track]) {
        if (_seqSlideFromPrev[track] && held.fromLastStep && held.note >= 0) {
            slideFrom[slideFromCount++] = held.note;
            held = HeldNote{};
        }
        held.fromLastStep = false;
    }
    setPortamento(track, (mono && slideFromCount > 0) ? MONO_SLIDE_PORTAMENTO_MS : 0);

    // 2. The new notes. With one voice, only the lowest of a chord is heard
    double duration = noteDurationSamples(step, notes.gate);
    if (slideOut) duration = std::max(duration, stepDurationSamples(step) * 1.05);
    const int count = mono ? 1 : notes.count();
    int8_t started[MAX_CHORD_NOTES];
    for (int i = 0; i < count; ++i) {
        started[i] = static_cast<int8_t>(transposeNote(notes.notes[i], _barTranspose));
        // A note that slides into itself is struck again. AMY reuses its voice, but MIDI gear needs to see it end
        if (std::find(slideFrom, slideFrom + slideFromCount, started[i]) != slideFrom + slideFromCount) {
            sendMidiNoteOff(track, started[i], MIDI_FLAG_OUT_SEQ);
        }
        HeldNote& slot = makeRoomForNote(track, started[i]);
        startSeqNote(track, static_cast<uint8_t>(started[i]), accent);
        slot.note = started[i];
        slot.samplesLeft = static_cast<int32_t>(duration);
        slot.fromLastStep = true;
    }

    // 3. The end of the old notes. Those that are also in the new chord go on: a note-off would cut them
    for (int i = 0; i < slideFromCount; ++i) {
        if (std::find(started, started + count, slideFrom[i]) == started + count) {
            sendNoteOff(track, slideFrom[i], MIDI_FLAG_OUT_SEQ);
        }
    }
    _seqSlideFromPrev[track] = slideOut;
    _telemetry.trackPulse[track] = accent ? 255 : 200;
}

/**
 * @brief Triggers all melodic notes and drum hits scheduled on `step` (0..15).
 */
void AudioEngine::triggerStep(uint8_t step) {
    _telemetry.stepPos = packStepPos(step, 0);

    //! at start of this function, _currentPlayPattern should already be set.
    const PatternBank* patBank = _patternBankPtr.load(std::memory_order_acquire);
    if (!patBank) return;
    const Pattern* pat = &patBank->slots[_currentPlayPattern];
    // -------------------------------------------------------------------------
    // Melodic tracks 0..2
    // -------------------------------------------------------------------------
    for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        uint16_t stepBit = static_cast<uint16_t>(1U << step);
        if (_recSkipMelodic[t] & stepBit) {
            // Live REC rounded forward: note already sounded live a few ms ago — skip duplicate attack once
            _recSkipMelodic[t] &= ~stepBit;
            _seqSlideFromPrev[t] = false;
            continue;
        }
        if (_tracks[t].muted || ((_barMutes >> t) & 1U)) {
            releaseSeqNotes(t); // A long note must not ring into a bar where the song mutes its track
            _seqSlideFromPrev[t] = false;
            continue;
        }
        const MelodicStep& notes = pat->melodic[t][step];
        if (!notes.empty()) playStep(t, step, notes); // On a rest, notes already sounding end by themselves
    }

    // -------------------------------------------------------------------------
    // Drum Track 3 (808 GM Kit on AMY Synth 10)
    // -------------------------------------------------------------------------
    uint8_t drumSkipMask = _recSkipDrum[step];
    _recSkipDrum[step] = 0;
    if (!_tracks[DRUM_TRACK].muted && !((_barMutes >> DRUM_TRACK) & 1U)) {
        uint8_t hits = static_cast<uint8_t>(pat->drumMask[step] & ~drumSkipMask);
        uint8_t accs = pat->drumAccent[step];
        if (hits != 0) {
            const TrackOutRoute drRoute = midiRouteForTrack(DRUM_TRACK);
            const bool drMidiOut = (drRoute != ROUTE_INT) &&
                ((_midiOutFlags.load(std::memory_order_relaxed) & MIDI_FLAG_OUT_SEQ) != 0);
            const uint8_t drCh = midiChannelForTrack(DRUM_TRACK);
            bool anyAccent = false;
            if (hits & (1U << KICK_LANE)) _beatsSinceKick = 0.0f; // Also when the drums are on another instrument
            for (int lane = 0; lane < NUM_DRUM_LANES; ++lane) {
                uint8_t bit = static_cast<uint8_t>(1U << lane);
                if (hits & bit) {
                    bool isAcc = (accs & bit) != 0;
                    if (isAcc) anyAccent = true;
                    float v = DRUM_BASE_VEL[lane] * (isAcc ? 1.25f : 0.85f);
                    if (v > 1.0f) v = 1.0f;
                    if (drRoute != ROUTE_EXT) {
                        playDrum(lane, v);
                    }
                    if (drMidiOut) {
                        int v7 = static_cast<int>(v * 127.0f + 0.5f);
                        if (v7 < 1) v7 = 1;
                        if (v7 > 127) v7 = 127;
                        pushMidiOut(3, static_cast<uint8_t>(0x90U | drCh),
                                    static_cast<uint8_t>(DRUM_LANE_NOTES[lane] & 0x7F),
                                    static_cast<uint8_t>(v7), midiPortsForTrack(DRUM_TRACK));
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
    if (const int8_t shift = _songRowShift.exchange(0, std::memory_order_acq_rel)) {
        const int row = _songRow + shift;
        _songRow = static_cast<uint8_t>(row < 0 ? 0 : (row >= MAX_SONG_ROWS ? MAX_SONG_ROWS - 1 : row));
        _telemetry.songRow = _songRow;
    }
    if (!_playing) return;

    // 1. Count down the sounding notes and release those that end
    for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        for (HeldNote& held : _heldNotes[t]) {
            if (held.note < 0) continue;
            held.samplesLeft -= static_cast<int32_t>(samplesRendered);
            if (held.samplesLeft <= 0) releaseHeldNote(t, held);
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
        if (!_playing) return; // The song ended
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
    syncEffective(track);
}

void AudioEngine::restoreFactoryFilter(uint8_t track) {
    if (track >= NUM_MELODIC_TRACKS) return;
    const FactoryFilter& ff = _factoryFilter[track];
    if (ff.valid) writeFilter(track, ff.filterType, ff.hasFreq ? ff.freqHz : 0.0f, ff.resonance);
}

void AudioEngine::writeFilter(uint8_t track, uint8_t type, float freqHz, float q, float envOctaves) {
    uint16_t voices[MAX_VOICES_PER_INSTRUMENT];
    const int count = instrument_get_num_voices(synthChannelForTrack(track), voices);
    for (int i = 0; i < count; ++i) {
        const uint16_t base = voice_to_base_osc[voices[i]];
        if (base == UINT16_MAX || synth[base] == nullptr) continue;
        synthinfo& osc = *synth[base];
        if (osc.filter_type != type) {
            reset_filter(base); // State of one filter type would ring in another
            osc.filter_type = type;
        }
        if (freqHz > 0.0f) osc.filter_logfreq_coefs[COEF_CONST] = logfreq_of_freq(freqHz);
        osc.resonance = q;
        if (isNativeEngine(_tracks[track].engine)) osc.filter_logfreq_coefs[COEF_EG1] = envOctaves;
    }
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

    const uint32_t atkMs = envAttackNormToMs(_eff[track][P_ENV_ATTACK]);
    const uint32_t decMs = envTimeNormToMs(_eff[track][P_ENV_DECAY]);
    const float susLvl   = _eff[track][P_ENV_SUSTAIN];
    const uint32_t relMs = envTimeNormToMs(_eff[track][P_ENV_RELEASE]);

    // Fallback check covers DX7 patches (including Piano presets 0 & 1) if edited before snapshot completes.
    const bool isDx7Fallback = (tr.engine == ENGINE_DX7) ||
                               (tr.engine == ENGINE_PIANO && (tr.patchIdx % PIANO_PATCH_COUNT) <= 1);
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

        if (tr.engine == ENGINE_ANALOG) {
            // Filter envelope: opens with the attack and always falls back, for plucks and acid lines
            e.eg_type[1] = ENVELOPE_NORMAL;
            e.bp_is_set[1] = 1;
            e.eg1_times[0] = atkMs; e.eg1_values[0] = 1.0f;
            e.eg1_times[1] = decMs; e.eg1_values[1] = 0.0f;
            e.eg1_times[2] = relMs; e.eg1_values[2] = 0.0f;
        }
    }

    amy_add_event(&e);
}


/**
 * @brief Pushes a melodic track's live filter settings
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
    // Modulating an untouched patch keeps its own filter type; patches without one get the default
    const FactoryFilter& ff = _factoryFilter[track];
    const bool keepFactoryType = !tr.filterOverride && ff.valid && ff.filterType != FILTER_NONE;

    writeFilter(track, keepFactoryType ? ff.filterType : static_cast<uint8_t>(tr.p[P_FILTER_TYPE]),
                cutoffNormToHz(_eff[track][P_CUTOFF]),
                resonanceNormToQ(_eff[track][P_RESONANCE]), // Safe Q >= 0.7 (AMY divides by resonance!)
                tr.engine == ENGINE_ANALOG ? _eff[track][P_OSC6] * 6.0f : 0.0f);
}

int16_t* AudioEngine::renderOneBlock() {
    const uint32_t t0 = platform::nowUs();

    // 1. Silence rerouted tracks, then drain all queued commands from the UI thread immediately
    releaseReroutedTracks();
    AudioCmd cmd;
    while (_cmdQueue.pop(cmd)) {
        applyCmd(cmd);
    }

    // 2. Advance block-quantized 4-track sequencer (with swing and gates)
    //    and SEQ audition preview auto-release timers (active even when transport is stopped)
    _beatsSinceKick += static_cast<float>(AMY_BLOCK_SIZE) * static_cast<float>(_bpm) / (60.0f * AMY_SAMPLE_RATE);
    advancePreviewGates(AMY_BLOCK_SIZE);
    advanceSequencer(AMY_BLOCK_SIZE);
    tickModulation();

    // 3. Render one 128-sample AMY block.
    //    On ESP32 `amy_update()` runs AMY's dual-core render helper; on Linux `amy_update()`
    //    spins waiting on AMY's internal miniaudio thread, so we call `amy_simple_fill_buffer()`
    //    directly from our own real-time miniaudio callback!
#ifdef POND_PLATFORM_LINUX
    int16_t* rendered = amy_simple_fill_buffer();
#else
    int16_t* rendered = amy_update();
    // In mono AMY swaps each pair of samples for its own I2S driver. Swap them back before anything else touches them
    if (rendered) for (size_t i = 0; i < AMY_BLOCK_SIZE; i += 2) std::swap(rendered[i], rendered[i + 1]);
#endif
    if (rendered) applyLofi(rendered);

    // Snapshot any newly-loaded patch's factory osc 0 filter now that its deltas have settled
    for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        if (_pendingFilterSnapshot[t]) {
            snapshotFactoryFilter(t);
        }
    }

    // Average DSP load, including commands, sequencer and modulation. Single blocks may exceed the budget
    // when a step starts several notes; the speaker's queue absorbs that (see `_telemetry.dropouts`).
    _renderUsAvg += (static_cast<float>(platform::nowUs() - t0) - _renderUsAvg) * (1.0f / 64.0f);
    _telemetry.renderUs = static_cast<uint32_t>(_renderUsAvg);
    if (_telemetry.bootStage < 4) _telemetry.bootStage = 4;

    if (!rendered) {
        return nullptr;
    }

    // 4. Measure L/R peak levels & decay per-track activity LEDs
    int32_t maxL = 0;
    int32_t maxR = 0;
    for (size_t i = 0; i < AMY_BLOCK_SIZE; ++i) {
        int32_t l = rendered[i * AMY_NCHANS];
        int32_t r = rendered[i * AMY_NCHANS + AMY_NCHANS - 1];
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
 * @brief Main ESP32 audio loop: makes blocks and puts them in the speaker's queue.
 */
void AudioEngine::audioTaskLoop() {
    static_assert(AMY_NCHANS == 1, "patch_amy.py did not run");
    initAmy();

    int16_t frames[AMY_BLOCK_SIZE * 2]; // The same sample for left and right
    int blocksWithoutPause = 0;
    if (_speaker) i2s_channel_enable(_speaker);

    while (true) {
        const int16_t* rendered = renderOneBlock();
        for (size_t i = 0; i < AMY_BLOCK_SIZE; ++i) frames[2 * i] = frames[2 * i + 1] = rendered ? rendered[i] : 0;

        // Waits here until the queue has room, which is what keeps this loop in time
        const uint32_t before = platform::nowUs();
        size_t written = 0;
        if (!_speaker || i2s_channel_write(_speaker, frames, sizeof(frames), &written, 100) != ESP_OK) vTaskDelay(1);

        // Overloaded for longer than the queue can hide: let the idle task run, or the watchdog resets the device
        blocksWithoutPause = (platform::nowUs() - before > 100) ? 0 : blocksWithoutPause + 1;
        if (blocksWithoutPause >= 4 * SPEAKER_BLOCKS) {
            blocksWithoutPause = 0;
            vTaskDelay(1);
        }
    }
}
#else
void AudioEngine::renderStereoFrames(int16_t* outStereo, uint32_t frameCount) {
    static_assert(AMY_NCHANS == 2, "this is the Cardputer's mono AMY; see cmake/pond_core.cmake");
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
