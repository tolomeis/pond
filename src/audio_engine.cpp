#include "audio_engine.h"

#include <M5Cardputer.h>
#include <AMY-Arduino.h>
#include <string.h>

namespace pond {

static const float DRUM_BASE_VEL[NUM_DRUM_LANES] = {
    0.92f, // BD
    0.85f, // SD
    0.76f, // CP
    0.55f, // CH
    0.66f, // OH
    0.78f, // LT
    0.65f, // CB
    0.55f  // MA
};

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
    spk.magnification = 16;
    // Ultra-low-latency 3x128 DMA (~8.7 ms at 44.1 kHz)
    spk.dma_buf_len = AMY_BLOCK_SIZE;
    spk.dma_buf_count = 3;
    M5Cardputer.Speaker.config(spk);
    M5Cardputer.Speaker.begin();
    M5Cardputer.Speaker.setVolume(static_cast<uint8_t>(_masterVol * 255.0f));
    M5Cardputer.Speaker.setAllChannelVolume(255);
    M5Cardputer.Speaker.setChannelVolume(0, 255);
}

bool AudioEngine::begin(const DawState& initialState) {
    for (int t = 0; t < NUM_TRACKS; ++t) {
        _tracks[t] = initialState.tracks[t];
    }
    _pattern = initialState.pattern;
    _bpm = initialState.bpm;
    _swingPct = initialState.swingPct;
    _masterVol = initialState.masterVol;
    _outputMode = initialState.outputMode;

    configureSpeaker(_outputMode == OUT_MONO);

    _telemetry.blockUs = (uint32_t)((1000000ULL * AMY_BLOCK_SIZE) / AMY_SAMPLE_RATE);
    _telemetry.bootStage = 0;

    _cmdQueue = xQueueCreate(96, sizeof(AudioCmd));
    if (!_cmdQueue) {
        return false;
    }

    // Pin dedicated AMY audio + sequencer task exclusively to Core 0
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
    c.paramB = (static_cast<uint16_t>(engine) << 8) | patchIdx;
    sendCmd(c);
}

void AudioEngine::setMelodicStep(uint8_t track, uint8_t step, const MelodicStep& st) {
    AudioCmd c = {};
    c.type = CMD_SET_MELODIC_STEP;
    c.paramA = track;
    c.paramB = (static_cast<uint16_t>(step) << 8) | st.note;
    c.note = st.gate;
    c.synth = st.flags;
    sendCmd(c);
}

void AudioEngine::setDrumStep(uint8_t step, uint8_t hitMask, uint8_t accentMask) {
    AudioCmd c = {};
    c.type = CMD_SET_DRUM_STEP;
    c.paramA = step;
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

void AudioEngine::audioTaskEntry(void* arg) {
    static_cast<AudioEngine*>(arg)->audioTaskLoop();
}

uint8_t AudioEngine::synthChannelForTrack(uint8_t track) const {
    switch (track) {
        case 0: return 1;
        case 1: return 2;
        case 2: return 3;
        case 3: return AMY_MIDI_CHANNEL_DRUMS; // 10
        default: return 1;
    }
}

void AudioEngine::configureSynthTrack(uint8_t track, EngineType engine, uint8_t patchIdx) {
    if (track >= NUM_MELODIC_TRACKS) return;
    _tracks[track].engine = engine;
    _tracks[track].patchIdx = patchIdx;

    uint8_t synthCh = synthChannelForTrack(track);
    releaseSeqNote(track);
    {
        amy_event off = amy_default_event();
        off.synth = synthCh;
        off.velocity = 0.0f;
        amy_add_event(&off);
    }

    if (engine == ENGINE_DRUMS) {
        return;
    }

    // Voice allocation tuned for 4 simultaneous tracks inside 120-osc budget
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
            switch (patchIdx % 4) {
                case 0:
                    e.num_voices = voices;
                    e.patch_number = 128 + 7; // DX7 Piano
                    break;
                case 1:
                    e.num_voices = voices;
                    e.patch_number = 128 + 10; // DX7 E.Piano 1
                    break;
                case 2:
                    e.num_voices = voices;
                    e.patch_number = 7; // Juno Piano
                    break;
                default:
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
    cfg.features.partials = 1;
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

    // Master AMY output gain
    {
        amy_event e = amy_default_event();
        e.volume = 1.6f;
        amy_add_event(&e);
    }

    // Track 3 (Synth 10): Built-in 808 GM Drum Kit
    {
        amy_event e = amy_default_event();
        e.synth = AMY_MIDI_CHANNEL_DRUMS;
        e.patch_number = 258;
        amy_add_event(&e);
    }

    // Tracks 0..2 (Synths 1..3)
    for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        configureSynthTrack(t, _tracks[t].engine, _tracks[t].patchIdx);
    }

    // Crisp 2-note startup chime on T1
    uint32_t now = amy_sysclock();
    {
        amy_event e = amy_default_event();
        e.synth = 1;
        e.time = now + 20;
        e.midi_note = 60;
        e.velocity = 0.40f;
        amy_add_event(&e);

        e = amy_default_event();
        e.synth = 1;
        e.time = now + 95;
        e.midi_note = 67;
        e.velocity = 0.45f;
        amy_add_event(&e);

        e = amy_default_event();
        e.synth = 1;
        e.time = now + 220;
        e.midi_note = 60;
        e.velocity = 0.0f;
        amy_add_event(&e);

        e = amy_default_event();
        e.synth = 1;
        e.time = now + 250;
        e.midi_note = 67;
        e.velocity = 0.0f;
        amy_add_event(&e);
    }

    _telemetry.freeHeapBytes = ESP.getFreeHeap();
    _telemetry.bootStage = 3;
}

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
            _telemetry.trackPulse[tr] = 255;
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
                    uint8_t bit = static_cast<uint8_t>(1U << cmd.paramB);
                    for (int s = 0; s < NUM_STEPS; ++s) {
                        _pattern.drumMask[s] &= ~bit;
                        _pattern.drumAccent[s] &= ~bit;
                    }
                } else {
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
            if (cmd.paramA >= OUT_COUNT) break; // right-to-panic
            OutputMode mode = static_cast<OutputMode>(cmd.paramA);
            bool needsMono = (mode == OUT_MONO); 
            bool wasMono = (_outputMode == OUT_MONO);
            
            if (needsMono != wasMono) { // we only reconfigure if the mono/stereo state changes
                configureSpeaker(needsMono);
            }
            if ((_outputMode == OUT_PO_SYNC) && (mode != OUT_PO_SYNC)){
                _syncPulseRemain = 0; 
            }
            _outputMode = mode;
            break;
        }
        case CMD_TRANSPORT_TOGGLE: {
            _playing = !_playing;
            _telemetry.playing = _playing;
            if (_playing) {
                _currentStep = 0;
                _sampleAccum = 0.0;
                triggerStep(0);
            } else { // pause
                _syncPulseRemain = 0;
                for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
                    releaseSeqNote(t);
                }
            }
            break;
        }
        case CMD_TRANSPORT_STOP: {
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
    }
}

double AudioEngine::stepDurationSamples(uint8_t step) const {
    const double base = (15.0 * static_cast<double>(AMY_SAMPLE_RATE)) / static_cast<double>(_bpm);
    const double ratio = ((step & 1) == 0)
        ? (static_cast<double>(_swingPct) / 50.0)
        : (static_cast<double>(100 - _swingPct) / 50.0);
    return base * ratio;
}

void AudioEngine::triggerStep(uint8_t step) {
    _telemetry.currentStep = step;
    const double stepSamples = stepDurationSamples(step);

    // Melodic Tracks 0..2
    for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        if (_tracks[t].muted) continue;

        const MelodicStep& st = _pattern.melodic[t][step];
        if (st.note == 0) continue;

        bool accent = (st.flags & STEP_ACCENT) != 0;
        bool slide  = (st.flags & STEP_SLIDE) != 0;
        int8_t prevNote = _seqActiveNote[t];

        // Non-slide releases prior note cleanly before new attack
        if (!slide && prevNote >= 0) {
            releaseSeqNote(t);
        }

        amy_event e = amy_default_event();
        e.synth = synthChannelForTrack(t);
        e.midi_note = st.note;
        float baseVel = accent ? 0.92f : 0.62f;
        e.velocity = baseVel * _tracks[t].volume;
        amy_add_event(&e);

        // Slide overlaps briefly then releases previous note for legato feel
        if (slide && prevNote >= 0 && prevNote != static_cast<int8_t>(st.note)) {
            amy_event off = amy_default_event();
            off.synth = synthChannelForTrack(t);
            off.midi_note = static_cast<uint8_t>(prevNote);
            off.velocity = 0.0f;
            amy_add_event(&off);
        }

        _seqActiveNote[t] = static_cast<int8_t>(st.note);
        float gateFrac = slide ? 1.05f : (0.24f * static_cast<float>(st.gate < 1 ? 1 : (st.gate > 4 ? 4 : st.gate)));
        _seqGateRemain[t] = static_cast<int32_t>(stepSamples * gateFrac);
        _telemetry.trackPulse[t] = accent ? 255 : 200;
    }

    // Drum Track 3 (808 GM Kit on Synth 10)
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

    if ((_outputMode == OUT_PO_SYNC) && ((step%2) == 0 )) {
        _syncPulseRemain = 110; // 110 samples = 2.5 ms at 44.1 kHz
    }
    if (_outputMode != OUT_PO_SYNC) {
        _syncPulseRemain = 0;
    }
}

void AudioEngine::advanceSequencer(uint32_t samplesRendered) {
    if (!_playing) return;

    // Step gate countdown for melodic tracks
    for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        if (_seqActiveNote[t] >= 0 && _seqGateRemain[t] > 0) {
            _seqGateRemain[t] -= static_cast<int32_t>(samplesRendered);
            if (_seqGateRemain[t] <= 0) {
                releaseSeqNote(t);
            }
        }
    }

    _sampleAccum += static_cast<double>(samplesRendered);
    double curLen = stepDurationSamples(_currentStep);
    while (_sampleAccum >= curLen) {
        _sampleAccum -= curLen;
        _currentStep = (_currentStep + 1) % NUM_STEPS;
        triggerStep(_currentStep);
        curLen = stepDurationSamples(_currentStep);
    }
}

void AudioEngine::audioTaskLoop() {
    initAmy();

    const size_t stereoSamples = AMY_BLOCK_SIZE * AMY_NCHANS;
    uint8_t consecutiveBlocks = 0;

    while (true) {
        // 1. Drain all queued commands from Core 1 immediately
        AudioCmd cmd;
        while (xQueueReceive(_cmdQueue, &cmd, 0) == pdTRUE) {
            applyCmd(cmd);
        }

        // 2. Pace to M5Speaker's 2-slot queue (at 128 samples = ~2.9 ms/block!)
        if (M5Cardputer.Speaker.isPlaying(0) >= 2) {
            consecutiveBlocks = 0;
            vTaskDelay(1);
            continue;
        }

        if (++consecutiveBlocks >= 8) {
            consecutiveBlocks = 0;
            vTaskDelay(1);
        }

        // 3. Advance sample-accurate 4-track sequencer (with swing & gates)
        advanceSequencer(AMY_BLOCK_SIZE);

        // 4. Render one 128-sample AMY block on dedicated Core 0
        uint32_t t0 = micros();
        int16_t* rendered = amy_update();
        uint32_t dt = micros() - t0;
        uint32_t prevUs = _telemetry.renderUs;
        _telemetry.renderUs = (dt > prevUs) ? dt : ((prevUs * 15U + dt) / 16U);
        if (_telemetry.bootStage < 4) _telemetry.bootStage = 4;

        if (!rendered) {
            vTaskDelay(1);
            continue;
        }

        // 5. Copy/mix to triple-buffered ring & compute stereo/mono peak VU
        int16_t* dst = _audioRing[_ringWriteIdx];
        int32_t maxL = 0;
        int32_t maxR = 0;
        size_t outCount = 0;

        switch (_outputMode){
            case OUT_MONO:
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
                outCount = AMY_BLOCK_SIZE;
                break;
            case OUT_STEREO:
                for (size_t i = 0; i < stereoSamples; ++i) {
                    int16_t s = rendered[i];
                    dst[i] = s;
                    int32_t a = s < 0 ? -static_cast<int32_t>(s) : static_cast<int32_t>(s);
                    if ((i & 1) == 0) {
                        if (a > maxL) maxL = a;
                    } else {
                        if (a > maxR) maxR = a;
                    }
                }
                outCount = stereoSamples;
                break;
            case OUT_PO_SYNC:
                for (size_t i = 0; i < AMY_BLOCK_SIZE; ++i) {
                    // compute mono signal
                    int32_t l = rendered[i * 2];
                    int32_t r = rendered[i * 2 + 1];
                    int32_t m = (l + r) >> 1;
                    dst[i * 2 + 1] = static_cast<int16_t>(m); // right channel is mono audio
                    // compute sync pulse on left channel
                    int16_t p = 0;
                    if (_syncPulseRemain > 0) {
                        p = 28000;
                        _syncPulseRemain--;
                    }
                    dst[i * 2] =  p; 
                    int32_t ar = m < 0 ? -m : m; //? can i do this?
                    int32_t al = p > 0 ? 32767 : 0;
                    if (al > maxL) maxL = al;
                    if (ar > maxR) maxR = ar;
                }   
                outCount = stereoSamples; 
                break;
            default:
                break;
        }


        float newL = static_cast<float>(maxL) / 32768.0f;
        float newR = static_cast<float>(maxR) / 32768.0f;
        _telemetry.peakL = (newL > _telemetry.peakL) ? newL : (_telemetry.peakL * 0.90f);
        _telemetry.peakR = (newR > _telemetry.peakR) ? newR : (_telemetry.peakR * 0.90f);

        for (int t = 0; t < NUM_TRACKS; ++t) {
            uint8_t cur = _telemetry.trackPulse[t];
            _telemetry.trackPulse[t] = (cur > 10) ? (cur - 10) : 0;
        }

        // 6. Queue block to M5Speaker (mono = 256 bytes, stereo = 512 bytes)
        M5Cardputer.Speaker.playRaw(
            dst,
            outCount,
            AMY_SAMPLE_RATE,
            (_outputMode != OUT_MONO),
            1,
            0,
            false
        );

        if (_telemetry.bootStage < 5) {
            _telemetry.freeHeapBytes = ESP.getFreeHeap();
            _telemetry.bootStage = 5;
        }

        _ringWriteIdx = (_ringWriteIdx + 1) % RING_SLOTS;
    }
}

} // namespace pond
