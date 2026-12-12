/**
 * @file audio_engine.cpp
 * @brief Core 0 real-time audio engine implementation: AMY setup, command dispatch,
 *        sample-accurate 4-track sequencer, PO-SYNC clock generator, and I2S DMA output.
 *
 * Key concepts for reading this file:
 *   1. AMY event model: You never call "playNote()" directly inside AMY. Instead you create
 *      an `amy_event` initialized with `amy_default_event()` (which fills unset fields with
 *      "empty" sentinels), set only the fields you want to change (e.g., `synth`, `midi_note`,
 *      `velocity`), and submit it via `amy_add_event(&e)`. AMY renders those events into PCM
 *      samples the next time `amy_update()` is called.
 *   2. Sample-accurate timing: Instead of `millis()` (which jitters by ±5 ms), the sequencer
 *      counts exact audio frames rendered (`AMY_BLOCK_SIZE = 128` frames = 2.902 ms at 44.1 kHz).
 *      Because every step length is calculated in frames as a `double`, tempo never drifts.
 *   3. Lock-free Core 1 -> Core 0 messaging: Core 1 calls helper methods like `noteOn()` or
 *      `setOutputMode()`, which push an `AudioCmd` struct into FreeRTOS queue `_cmdQueue`.
 *      At the top of every 2.9 ms block, Core 0 drains `_cmdQueue` via `applyCmd()`.
 */

#include "audio_engine.h"

#include <M5Cardputer.h>
#include <AMY-Arduino.h>
#include <string.h>

namespace pond {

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

/**
 * @brief Configures (or reconfigures) the Cardputer ADV's ES8311 DAC & I2S1 DMA stream.
 *
 * Hardware pinout on M5Stack Cardputer ADV (`board_M5CardputerADV = 25`):
 *   - I2S1 BCK = GPIO 41, WS (LRCLK) = GPIO 43, DOUT = GPIO 42 (MCLK unused).
 *   - M5Cardputer.Speaker automatically manages the ES8311 I2C codec (addr 0x18).
 *
 * Notice `dma_buf_len = AMY_BLOCK_SIZE (128)` and `dma_buf_count = 3`:
 *   3 * 128 / 44100 Hz = ~8.7 ms total audio latency (5x faster than M5Speaker's 8x256 default).
 *
 * Switching between mono and stereo requires `end()` + `begin()` on `M5Speaker`, which briefly
 * resets the DMA peripheral. Switching between `OUT_STEREO` and `OUT_PO_SYNC` does NOT call
 * this function because both use 2-channel stereo I2S—making that switch completely click-free!
 */
void AudioEngine::configureSpeaker(bool mono) {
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
    spk.stereo = !mono;
    spk.magnification = 16; // M5Speaker internal mixer gain scaling (default 16 = unity)
    // Ultra-low-latency 3x128 DMA (~8.7 ms at 44.1 kHz)
    spk.dma_buf_len = AMY_BLOCK_SIZE;
    spk.dma_buf_count = 3;
    M5Cardputer.Speaker.config(spk);
    M5Cardputer.Speaker.begin();
    M5Cardputer.Speaker.setVolume(static_cast<uint8_t>(_masterVol * 255.0f));
    M5Cardputer.Speaker.setAllChannelVolume(255);
    M5Cardputer.Speaker.setChannelVolume(0, 255);
}

/**
 * @brief Initializes Core 0 audio engine state and starts the pinned `PondAudio` FreeRTOS task.
 *
 * Must be called once during `setup()` (on Core 1) after `M5Cardputer.begin()` and after
 * `DawState` has been populated with the default tracks and demo pattern.
 */
bool AudioEngine::begin(const DawState& initialState) {
    // Snapshot initial UI state into Core 0's private working copy
    for (int t = 0; t < NUM_TRACKS; ++t) {
        _tracks[t] = initialState.tracks[t];
    }
    _pattern = initialState.pattern;
    _bpm = initialState.bpm;
    _swingPct = initialState.swingPct;
    _masterVol = initialState.masterVol;
    _outputMode = initialState.outputMode;

    // Start I2S in mono (for OUT_MONO) or stereo (for OUT_STEREO and OUT_PO_SYNC)
    configureSpeaker(_outputMode == OUT_MONO);

    // Budget per audio block in microseconds: (128 / 44100) * 1e6 = 2902 us.
    // The GUI compares `_telemetry.renderUs` against this to display CPU load %.
    _telemetry.blockUs = (uint32_t)((1000000ULL * AMY_BLOCK_SIZE) / AMY_SAMPLE_RATE);
    _telemetry.bootStage = 0;

    // Create a 96-entry lock-free FIFO queue for Core 1 -> Core 0 commands.
    // 96 slots easily absorbs bursts like clearing/loading a full 16-step pattern or chords.
    _cmdQueue = xQueueCreate(96, sizeof(AudioCmd));
    if (!_cmdQueue) {
        return false;
    }

    // Pin dedicated AMY audio + sequencer task exclusively to Core 0:
    //   - Stack: 20480 bytes (20 KB) — AMY's init & patch parser need generous stack headroom
    //   - Priority: 2 — above idle (0) and Arduino loop (1), keeping audio stutter-free
    //   - Core ID: 0 — leaves Core 1 completely free for LCD SPI DMA and 1 kHz keyboard polling
    BaseType_t ok = xTaskCreatePinnedToCore(
        audioTaskEntry,
        "PondAudio",
        20480,
        this,
        2,
        &_taskHandle,
        0
    );
    return ok == pdPASS;
}

// =============================================================================
// Core 1 -> Core 0 thread-safe command enqueue helpers
// =============================================================================

/**
 * @brief Pushes an `AudioCmd` into `_cmdQueue` with 0-tick timeout (never blocks Core 1).
 * @return true if enqueued, false if the queue was full or not yet initialized.
 */
bool AudioEngine::sendCmd(const AudioCmd& cmd) {
    if (!_cmdQueue) return false;
    return xQueueSend(_cmdQueue, &cmd, 0) == pdTRUE;
}

void AudioEngine::noteOn(uint8_t track, uint8_t note, float velocity) {
    AudioCmd c = {};
    c.type = CMD_NOTE_ON;
    c.paramA = track;
    c.note = note;
    c.value = velocity;
    sendCmd(c);
}

void AudioEngine::noteOff(uint8_t track, uint8_t note) {
    AudioCmd c = {};
    c.type = CMD_NOTE_OFF;
    c.paramA = track;
    c.note = note;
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

void AudioEngine::setMelodicStep(uint8_t track, uint8_t step, const MelodicStep& st) {
    AudioCmd c = {};
    c.type = CMD_SET_MELODIC_STEP;
    c.paramA = track;
    // Bit-pack [high byte = step (0..15) | low byte = MIDI note (0 = rest)]
    c.paramB = (static_cast<uint16_t>(step) << 8) | st.note;
    c.note = st.gate;   // Reuses `note` byte to carry gate length (1..4)
    c.synth = st.flags; // Reuses `synth` byte to carry StepFlags (STEP_ACCENT / STEP_SLIDE)
    sendCmd(c);
}

void AudioEngine::setDrumStep(uint8_t step, uint8_t hitMask, uint8_t accentMask) {
    AudioCmd c = {};
    c.type = CMD_SET_DRUM_STEP;
    c.paramA = step;
    // Bit-pack [high byte = 8-lane accent bitmask | low byte = 8-lane hit bitmask]
    c.paramB = (static_cast<uint16_t>(accentMask) << 8) | hitMask;
    sendCmd(c);
}

void AudioEngine::clearTrack(uint8_t track, uint8_t drumLane) {
    AudioCmd c = {};
    c.type = CMD_CLEAR_TRACK;
    c.paramA = track;
    c.paramB = drumLane;
    sendCmd(c);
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

void AudioEngine::setOutputMode(OutputMode mode) {
    AudioCmd c = {};
    c.type = CMD_SET_OUTPUT_MODE;
    c.paramA = static_cast<uint8_t>(mode);
    sendCmd(c);
}

void AudioEngine::toggleTransport() {
    AudioCmd c = {};
    c.type = CMD_TRANSPORT_TOGGLE;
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

/**
 * @brief Maps POND's 0-based track index to AMY's 1-based MIDI/synth channel.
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

/**
 * @brief Loads an engine + preset onto a melodic track's AMY synth channel (1, 2, or 3).
 *
 * AMY built-in patch number ranges:
 *   - 0..127   : Juno-6 analog polyphonic patches (`ENGINE_JUNO`)
 *   - 128..255 : Yamaha DX7 6-operator FM patches (`ENGINE_DX7`)
 *   - 256      : AMY additive `INTERP_PARTIALS` grand piano (CPU/osc heavy: ~21 oscs/voice)
 *   - 258      : General MIDI 808 drum kit (loaded permanently on Synth 10)
 *
 * Voice counts per track are budgeted so all 4 tracks fit cleanly inside `max_oscs = 120`:
 *   - Track 0 (LEAD) : 4 voices (chords & melodies)
 *   - Track 1 (BASS) : 1 voice  (monophonic bassline — crisp note stealing & low osc use)
 *   - Track 2 (KEYS) : 2 voices (duophonic accompaniment / intervals)
 */
void AudioEngine::configureSynthTrack(uint8_t track, EngineType engine, uint8_t patchIdx) {
    if (track >= NUM_MELODIC_TRACKS) return;
    _tracks[track].engine = engine;
    _tracks[track].patchIdx = patchIdx;
    resetTrackFilter(_tracks[track]);

    // Silence any sounding sequencer or live note on this synth before swapping its patch
    uint8_t synthCh = synthChannelForTrack(track);
    releaseSeqNote(track);
    {
        amy_event off = amy_default_event();
        off.synth = synthCh;
        off.velocity = 0.0f; // velocity=0 with no midi_note = all-notes-off on this synth
        amy_add_event(&off);
    }

    if (engine == ENGINE_DRUMS) {
        return;
    }

    // Voice allocation tuned for 4 simultaneous tracks inside 120-osc budget:
    //   track 0 (LEAD) = 4v, track 1 (BASS) = 1v, track 2 (KEYS) = 2v
    uint8_t voices = (track == 1) ? 1 : ((track == 2) ? 2 : 4);

    amy_event e = amy_default_event();
    e.synth = synthCh;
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
            // Curated 4-preset Piano bank: 3 fast FM/Juno pianos + 1 heavy partial grand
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
                    // Cap AMY patch 256 at 2 voices max because each voice spawns ~21 partial oscs
                    e.num_voices = (voices > 2) ? 2 : voices;
                    e.patch_number = 256; // AMY partial grand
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
 *   - `multicore = 0`, `multithread = 0`: keeps 100% of AMY rendering inside this Core 0 task
 *     so Core 1 has 0% DSP load and never drops keypresses.
 *   - `max_buses = 2`, `max_oscs = 120`: fits all 4 tracks simultaneously with ~98 KB free heap.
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
    // Dedicated single-core audio rendering inside this Core 0 task (0% DSP load on Core 1 UI)
    cfg.platform.multicore = 0;
    cfg.platform.multithread = 0;
    // 32 drums + 8 bass + 16 keys + 44 lead = 100 oscs max -> 120 gives clean headroom
    cfg.max_buses = 2;
    cfg.max_oscs = 120;
    cfg.max_voices = 16;
    cfg.max_synths = 16;
    cfg.max_memory_patches = 4;
    cfg.max_sequencer_tags = 16;
    cfg.midi = AMY_MIDI_IS_NONE;

    amy_start(cfg);
    _telemetry.bootStage = 2;

    // Master AMY output gain (1.6x gives punchy headroom without clipping 4 tracks)
    {
        amy_event e = amy_default_event();
        e.volume = 1.6f;
        amy_add_event(&e);
    }

    // Track 3 (Synth 10): Built-in 808 GM Drum Kit (always loaded)
    {
        amy_event e = amy_default_event();
        e.synth = AMY_MIDI_CHANNEL_DRUMS;
        e.patch_number = 258;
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

    _telemetry.freeHeapBytes = ESP.getFreeHeap();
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
        amy_event off = amy_default_event();
        off.synth = synthChannelForTrack(track);
        off.midi_note = static_cast<uint8_t>(_seqActiveNote[track]);
        off.velocity = 0.0f;
        amy_add_event(&off);
        _seqActiveNote[track] = -1;
        _seqGateRemain[track] = 0;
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
            uint8_t synthCh = synthChannelForTrack(tr);
            if (tr < NUM_MELODIC_TRACKS && _tracks[tr].engine == ENGINE_DRUMS) {
                synthCh = AMY_MIDI_CHANNEL_DRUMS;
            }
            if (_tracks[tr].muted) break;

            amy_event e = amy_default_event();
            e.synth = synthCh;
            e.midi_note = cmd.note;
            e.velocity = cmd.value * _tracks[tr].volume;
            amy_add_event(&e);
            _telemetry.trackPulse[tr] = 255; // Flash track activity LED on GUI
            break;
        }
        case CMD_NOTE_OFF: {
            uint8_t tr = (cmd.paramA < NUM_TRACKS) ? cmd.paramA : 0;
            uint8_t synthCh = synthChannelForTrack(tr);
            if (tr < NUM_MELODIC_TRACKS && _tracks[tr].engine == ENGINE_DRUMS) {
                synthCh = AMY_MIDI_CHANNEL_DRUMS;
            }
            amy_event e = amy_default_event();
            e.synth = synthCh;
            e.midi_note = cmd.note;
            e.velocity = 0.0f;
            amy_add_event(&e);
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
                _seqGateRemain[t] = 0;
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
        case CMD_SET_MELODIC_STEP: {
            uint8_t tr = cmd.paramA;
            uint8_t step = static_cast<uint8_t>((cmd.paramB >> 8) & 0xFF);
            uint8_t note = static_cast<uint8_t>(cmd.paramB & 0xFF);
            if (tr < NUM_MELODIC_TRACKS && step < NUM_STEPS) {
                _pattern.melodic[tr][step].note = note;
                _pattern.melodic[tr][step].gate = cmd.note;
                _pattern.melodic[tr][step].flags = cmd.synth;
            }
            break;
        }
        case CMD_SET_DRUM_STEP: {
            uint8_t step = cmd.paramA;
            if (step < NUM_STEPS) {
                _pattern.drumMask[step] = static_cast<uint8_t>(cmd.paramB & 0xFF);
                _pattern.drumAccent[step] = static_cast<uint8_t>((cmd.paramB >> 8) & 0xFF);
            }
            break;
        }
        case CMD_CLEAR_TRACK: {
            uint8_t tr = cmd.paramA;
            if (tr < NUM_MELODIC_TRACKS) {
                releaseSeqNote(tr);
                for (int s = 0; s < NUM_STEPS; ++s) {
                    _pattern.melodic[tr][s] = {0, 2, STEP_NONE};
                }
            } else if (tr == 3) {
                if (cmd.paramB < NUM_DRUM_LANES) {
                    // Clear only one drum lane across all 16 steps using bitwise AND-NOT
                    uint8_t bit = static_cast<uint8_t>(1U << cmd.paramB);
                    for (int s = 0; s < NUM_STEPS; ++s) {
                        _pattern.drumMask[s] &= ~bit;
                        _pattern.drumAccent[s] &= ~bit;
                    }
                } else {
                    // `drumLane == 0xFF`: wipe all 8 drum lanes on every step
                    for (int s = 0; s < NUM_STEPS; ++s) {
                        _pattern.drumMask[s] = 0;
                        _pattern.drumAccent[s] = 0;
                    }
                }
            }
            break;
        }
        case CMD_SET_VOLUME: {
            _masterVol = cmd.value < 0.0f ? 0.0f : (cmd.value > 1.0f ? 1.0f : cmd.value);
            M5Cardputer.Speaker.setVolume(static_cast<uint8_t>(_masterVol * 255.0f));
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
        case CMD_SET_OUTPUT_MODE: {
            // Bounds-check before casting raw uint8_t to OutputMode enum
            if (cmd.paramA >= OUT_COUNT) break;
            OutputMode mode = static_cast<OutputMode>(cmd.paramA);

            // Both OUT_STEREO and OUT_PO_SYNC use 2-channel stereo I2S DMA.
            // Only reconfigure the ES8311/I2S hardware when crossing the mono <-> stereo boundary,
            // so toggling Stereo <-> PO-SYNC happens cleanly without an audio dropout/click.
            bool needsMono = (mode == OUT_MONO);
            bool wasMono = (_outputMode == OUT_MONO);
            if (needsMono != wasMono) {
                configureSpeaker(needsMono);
            }

            // If leaving PO-SYNC mid-pulse, immediately drop the clock pulse to 0 so
            // no leftover DC spike leaks into normal audio channels.
            if ((_outputMode == OUT_PO_SYNC) && (mode != OUT_PO_SYNC)) {
                _syncPulseRemain = 0;
            }
            _outputMode = mode;
            break;
        }
        case CMD_TRANSPORT_TOGGLE: {
            // Flip transport state (Space bar):
            //   - Stopped -> Playing: rewind to step 0 and fire step 0 immediately (zero latency).
            //   - Playing -> Stopped/Paused: halt sequencer, cut any PO-SYNC pulse, and release
            //     held melodic notes so nothing hangs. (Note: pressing Space again restarts at step 0;
            //     if you later want true "pause & resume from current step", remove `_currentStep = 0`
            //     from the `if (_playing)` branch and only reset it in `CMD_TRANSPORT_STOP`!)
            _playing = !_playing;
            _telemetry.playing = _playing;
            if (_playing) {
                _currentStep = 0;
                _sampleAccum = 0.0;
                triggerStep(0);
            } else {
                // Transport was just stopped/paused: silence pulse and any ringing sequencer notes
                _syncPulseRemain = 0;
                for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
                    releaseSeqNote(t);
                }
            }
            break;
        }
        case CMD_TRANSPORT_STOP: {
            // Hard stop: always stops playback, rewinds playhead to step 0, and silences all seq notes
            _playing = false;
            _telemetry.playing = false;
            _currentStep = 0;
            _sampleAccum = 0.0;
            _syncPulseRemain = 0;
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
                }
            }
            break;
        }
        case CMD_SET_TRACK_VOL: {
            if (cmd.paramA < NUM_TRACKS) {
                _tracks[cmd.paramA].volume = cmd.value;
            }
            break;
        }
        case CMD_SET_SYNTH_PARAM: {
            if (cmd.paramA >= NUM_MELODIC_TRACKS) break;
            TrackConfig& tr = _tracks[cmd.paramA];
            float clamped = cmd.value < 0.0f ? 0.0f : (cmd.value > 1.0f ? 1.0f : cmd.value);
            switch (static_cast<SynthParam>(cmd.paramB)) {
                case PARAM_CUTOFF:
                    tr.cutoff = clamped;
                    applyTrackFilter(cmd.paramA);
                    break;
                case PARAM_RESONANCE:
                    tr.resonance = clamped;
                    applyTrackFilter(cmd.paramA);
                    break;
                case PARAM_FILTER_TYPE: {
                    uint8_t ft = static_cast<uint8_t>(cmd.value + 0.5f);
                    if (ft < FLT_COUNT) {
                        tr.filterType = static_cast<FilterType>(ft);
                        applyTrackFilter(cmd.paramA);
                    }
                    break;
                }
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

/**
 * @brief Triggers all melodic notes, drum hits, and PO-SYNC clock pulses scheduled on `step` (0..15).
 */
void AudioEngine::triggerStep(uint8_t step) {
    _telemetry.currentStep = step;
    const double stepSamples = stepDurationSamples(step);

    // -------------------------------------------------------------------------
    // Melodic Tracks 0..2 (LEAD, BASS, KEYS)
    // -------------------------------------------------------------------------
    for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        if (_tracks[t].muted) continue;

        const MelodicStep& st = _pattern.melodic[t][step];
        if (st.note == 0) continue; // Rest step (let any prior note finish its own gate naturally)

        bool accent = (st.flags & STEP_ACCENT) != 0;
        bool slide  = (st.flags & STEP_SLIDE) != 0;
        int8_t prevNote = _seqActiveNote[t];

        // Normal step: release the previous note BEFORE attacking the new one (clean separation)
        if (!slide && prevNote >= 0) {
            releaseSeqNote(t);
        }

        // Trigger the new note on AMY
        amy_event e = amy_default_event();
        e.synth = synthChannelForTrack(t);
        e.midi_note = st.note;
        float baseVel = accent ? 0.92f : 0.62f;
        e.velocity = baseVel * _tracks[t].volume;
        amy_add_event(&e);

        // Slide/Legato step: fire the new note FIRST, then release the previous note so they
        // briefly overlap (preventing envelope re-trigger gaps on legato patches)
        if (slide && prevNote >= 0 && prevNote != static_cast<int8_t>(st.note)) {
            amy_event off = amy_default_event();
            off.synth = synthChannelForTrack(t);
            off.midi_note = static_cast<uint8_t>(prevNote);
            off.velocity = 0.0f;
            amy_add_event(&off);
        }

        // Schedule note-off countdown in samples:
        //   - Slide: 105% of step length (overlaps slightly into the next step)
        //   - Gate 1..4: 24%, 48%, 72%, or 96% of step length
        _seqActiveNote[t] = static_cast<int8_t>(st.note);
        float gateFrac = slide ? 1.05f : (0.24f * static_cast<float>(st.gate < 1 ? 1 : (st.gate > 4 ? 4 : st.gate)));
        _seqGateRemain[t] = static_cast<int32_t>(stepSamples * gateFrac);
        _telemetry.trackPulse[t] = accent ? 255 : 200;
    }

    // -------------------------------------------------------------------------
    // Drum Track 3 (808 GM Kit on AMY Synth 10)
    // -------------------------------------------------------------------------
    if (!_tracks[3].muted) {
        uint8_t hits = _pattern.drumMask[step];
        uint8_t accs = _pattern.drumAccent[step];
        if (hits != 0) {
            bool anyAccent = false;
            for (int lane = 0; lane < NUM_DRUM_LANES; ++lane) {
                uint8_t bit = static_cast<uint8_t>(1U << lane);
                if (hits & bit) {
                    bool isAcc = (accs & bit) != 0;
                    if (isAcc) anyAccent = true;
                    amy_event e = amy_default_event();
                    e.synth = AMY_MIDI_CHANNEL_DRUMS;
                    e.midi_note = DRUM_LANE_NOTES[lane];
                    float v = DRUM_BASE_VEL[lane] * (isAcc ? 1.25f : 0.85f) * _tracks[3].volume;
                    if (v > 1.0f) v = 1.0f;
                    e.velocity = v;
                    amy_add_event(&e);
                }
            }
            _telemetry.trackPulse[3] = anyAccent ? 255 : 195;
        }
    }

    // -------------------------------------------------------------------------
    // PO-SYNC Click Track (Pocket Operator / Korg Volca 2 PPQN standard)
    // -------------------------------------------------------------------------
    // 2 Pulses Per Quarter Note = 1 pulse every 2 sixteenth-note steps (even steps: 0, 2, 4, ..., 14).
    // 110 samples / 44100 Hz = 2.49 ms pulse width (right in the PO/Volca 2.5 ms sweet spot).
    // Note: because even steps follow the swing clock, the sync output stays musically locked!
    if ((_outputMode == OUT_PO_SYNC) && ((step%2) == 0 )) {
        _syncPulseRemain = 110; // 110 samples = 2.5 ms at 44.1 kHz
    }
    if (_outputMode != OUT_PO_SYNC) {
        _syncPulseRemain = 0;
    }
}

/**
 * @brief Advances the sequencer clock and melodic note gates by `samplesRendered` audio frames.
 *
 * Called once per AMY block (`samplesRendered = AMY_BLOCK_SIZE = 128`).
 * Using a `while` loop handles arbitrarily high BPMs without ever dropping a step, and
 * subtracting `curLen` (instead of resetting `_sampleAccum = 0`) preserves fractional
 * sample remainder so long sessions stay sample-accurate with zero tempo drift.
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

    // 2. Advance fractional step accumulator and trigger next step(s) when threshold is reached
    _sampleAccum += static_cast<double>(samplesRendered);
    double curLen = stepDurationSamples(_currentStep);
    while (_sampleAccum >= curLen) {
        _sampleAccum -= curLen;
        _currentStep = (_currentStep + 1) % NUM_STEPS;
        triggerStep(_currentStep);
        curLen = stepDurationSamples(_currentStep);
    }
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

/**
 * @brief Main Core 0 infinite audio loop.
 *
 * Every iteration processes one 128-frame (2.902 ms) audio block through 6 stages:
 *   1. Drain all pending Core 1 `AudioCmd` messages.
 *   2. Pace to `M5Speaker`'s 2-slot software queue (yielding 1 FreeRTOS tick when ahead).
 *   3. Advance the 4-track sequencer & gate timers by 128 frames.
 *   4. Render 128 stereo frames of audio with `amy_update()` and measure DSP time (`renderUs`).
 *   5. Route PCM into the triple-buffered ring (`OUT_MONO`, `OUT_STEREO`, or `OUT_PO_SYNC`)
 *      and compute smoothed peak VU levels + track pulse LED decay.
 *   6. Hand the ring slot pointer off to `M5Cardputer.Speaker.playRaw()` for I2S DMA playback.
 */
void AudioEngine::audioTaskLoop() {
    initAmy();

    const size_t stereoSamples = AMY_BLOCK_SIZE * AMY_NCHANS; // 128 frames * 2 channels = 256 int16 samples
    uint8_t consecutiveBlocks = 0;

    while (true) {
        // 1. Drain all queued commands from Core 1 immediately
        AudioCmd cmd;
        while (xQueueReceive(_cmdQueue, &cmd, 0) == pdTRUE) {
            applyCmd(cmd);
        }

        // 2. Pace to M5Speaker's 2-slot queue (at 128 samples = ~2.9 ms/block!)
        // If 2 buffers are already queued for DMA, sleep 1 ms (1 tick) so Core 0's
        // IDLE0 task can reset the ESP32 task watchdog timer (TWDT) and avoid starvation.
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

        // 3. Advance sample-accurate 4-track sequencer (with swing & gates)
        advanceSequencer(AMY_BLOCK_SIZE);

        // 4. Render one 128-sample stereo AMY block on dedicated Core 0.
        // `amy_update()` returns a pointer to AMY's internal interleaved L/R int16 buffer.
        uint32_t t0 = micros();
        int16_t* rendered = amy_update();
        uint32_t dt = micros() - t0;

        // Peak-hold with smooth exponential decay for readable DSP CPU load on GUI:
        // spikes jump up instantly, then decay smoothly (~15/16 per block).
        uint32_t prevUs = _telemetry.renderUs;
        _telemetry.renderUs = (dt > prevUs) ? dt : ((prevUs * 15U + dt) / 16U);
        if (_telemetry.bootStage < 4) _telemetry.bootStage = 4;

        if (!rendered) {
            vTaskDelay(1);
            continue;
        }

        // 5. Copy/mix AMY's stereo buffer into our triple-buffered ring & measure peak VU
        int16_t* dst = _audioRing[_ringWriteIdx];
        int32_t maxL = 0;
        int32_t maxR = 0;
        size_t outCount = 0;

        switch (_outputMode){
            case OUT_MONO:
                // Sum stereo L+R down to 1 mono channel: (l + r) >> 1 divides by 2 with no overflow
                // (promoted to int32_t first so -32768 + -32768 = -65536 never wraps).
                for (size_t i = 0; i < AMY_BLOCK_SIZE; ++i) {
                    int32_t l = rendered[i * 2];
                    int32_t r = rendered[i * 2 + 1];
                    int32_t m = (l + r) >> 1;
                    dst[i] = static_cast<int16_t>(m);
                    int32_t al = l < 0 ? -l : l;
                    int32_t ar = r < 0 ? -r : r;
                    if (al > maxL) maxL = al;
                    if (ar > maxR) maxR = ar;
                }
                outCount = AMY_BLOCK_SIZE; // 128 int16 samples (256 bytes)
                break;
            case OUT_STEREO:
                // Pass AMY's interleaved stereo buffer [L0, R0, L1, R1, ...] straight through
                for (size_t i = 0; i < stereoSamples; ++i) {
                    int16_t s = rendered[i];
                    dst[i] = s;
                    // Promote to int32_t before negating so INT16_MIN (-32768) safely becomes +32768
                    int32_t a = s < 0 ? -static_cast<int32_t>(s) : static_cast<int32_t>(s);
                    if ((i & 1) == 0) {
                        if (a > maxL) maxL = a;
                    } else {
                        if (a > maxR) maxR = a;
                    }
                }
                outCount = stereoSamples; // 256 int16 samples (512 bytes)
                break;
            case OUT_PO_SYNC:
                // Pocket Operator / Volca sync split over a standard 3.5 mm stereo TRS cable:
                //   - Left  channel (Tip,  even index): +28000 (~85% full scale) 2.5 ms clock pulse
                //   - Right channel (Ring, odd  index): mono-summed audio mix
                for (size_t i = 0; i < AMY_BLOCK_SIZE; ++i) {
                    // Sum stereo AMY output to mono for the Right channel
                    int32_t l = rendered[i * 2];
                    int32_t r = rendered[i * 2 + 1];
                    int32_t m = (l + r) >> 1;
                    dst[i * 2 + 1] = static_cast<int16_t>(m); // Right channel = mono audio

                    // Emit DC-coupled positive pulse on Left channel while countdown > 0
                    int16_t p = 0;
                    if (_syncPulseRemain > 0) {
                        p = 28000;
                        _syncPulseRemain--;
                    }
                    dst[i * 2] =  p; // Left channel = 2 PPQN sync trigger pulse

                    // Safe! `m` is already int32_t in [-32768, 32767], so `-m` never overflows.
                    // Left VU flashes full-scale on each sync pulse; Right VU shows mono audio level.
                    int32_t ar = m < 0 ? -m : m;
                    int32_t al = p > 0 ? 32767 : 0;
                    if (al > maxL) maxL = al;
                    if (ar > maxR) maxR = ar;
                }   
                outCount = stereoSamples; // 256 int16 samples (512 bytes)
                break;
            default:
                break;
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

        // 6. Queue block to M5Speaker (mono = 256 bytes, stereo/PO-SYNC = 512 bytes).
        // Arguments: (data, length, sampleRate, isStereo, repeat=1, channel=0, stopCurrent=false)
        M5Cardputer.Speaker.playRaw(
            dst,
            outCount,
            AMY_SAMPLE_RATE,
            (_outputMode != OUT_MONO),
            1,
            0,
            false
        );

        // Record post-first-block free heap once audio pipeline is fully warmed up
        if (_telemetry.bootStage < 5) {
            _telemetry.freeHeapBytes = ESP.getFreeHeap();
            _telemetry.bootStage = 5;
        }

        // Advance to next ring buffer slot (0 -> 1 -> 2 -> 0)
        _ringWriteIdx = (_ringWriteIdx + 1) % RING_SLOTS;
    }
}

} // namespace pond
