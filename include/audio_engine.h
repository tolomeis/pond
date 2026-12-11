#pragma once

#include "daw_types.h"
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

namespace pond {

class AudioEngine {
public:
    bool begin(const DawState& initialState);

    // Thread-safe command enqueue (called from Core 1)
    bool sendCmd(const AudioCmd& cmd);
    void noteOn(uint8_t track, uint8_t note, float velocity = 0.85f);
    void noteOff(uint8_t track, uint8_t note);
    void allNotesOff();
    void setTrackPatch(uint8_t track, EngineType engine, uint8_t patchIdx);
    void setMelodicStep(uint8_t track, uint8_t step, const MelodicStep& st);
    void setDrumStep(uint8_t step, uint8_t hitMask, uint8_t accentMask);
    void clearTrack(uint8_t track, uint8_t drumLane = 0xFF);
    void setMasterVolume(float vol);
    void setBpm(uint16_t bpm);
    void setSwing(uint8_t swingPct);
    void setOutputMode(OutputMode mode);
    void toggleTransport();
    void stopTransport();
    void setTrackMute(uint8_t track, bool muted);
    void setTrackVolume(uint8_t track, float vol);

    const AudioTelemetry& telemetry() const { return _telemetry; }

private:
    static void audioTaskEntry(void* arg);
    void audioTaskLoop();

    void configureSpeaker(bool mono); // actual hw control layer, we still need this 
    void initAmy();
    void applyCmd(const AudioCmd& cmd);
    void configureSynthTrack(uint8_t track, EngineType engine, uint8_t patchIdx);
    uint8_t synthChannelForTrack(uint8_t track) const;

    void advanceSequencer(uint32_t samplesRendered);
    void triggerStep(uint8_t step);
    void releaseSeqNote(uint8_t track);
    double stepDurationSamples(uint8_t step) const;

    QueueHandle_t _cmdQueue = nullptr;
    TaskHandle_t _taskHandle = nullptr;
    AudioTelemetry _telemetry = {};

    // Core 0 owned playback state (lock-free, updated via AudioCmd queue)
    TrackConfig _tracks[NUM_TRACKS];
    Pattern _pattern;
    uint16_t _bpm = 120;
    uint8_t _swingPct = 50;
    float _masterVol = 0.80f;
    OutputMode _outputMode = OUT_MONO;
    bool _playing = false;
    int32_t _syncPulseRemain = 0; // PO_SYNC pulse countdown in samples

    uint8_t _currentStep = 0;
    double _sampleAccum = 0.0;
    int8_t _seqActiveNote[NUM_MELODIC_TRACKS] = {-1, -1, -1};
    int32_t _seqGateRemain[NUM_MELODIC_TRACKS] = {0, 0, 0};

    // Triple-buffered PCM ring for zero-race handoff to M5Speaker
    static constexpr size_t RING_SLOTS = 3;
    static constexpr size_t MAX_BLOCK_SAMPLES = 256 * 2;
    int16_t _audioRing[RING_SLOTS][MAX_BLOCK_SAMPLES] = {};
    size_t _ringWriteIdx = 0;
};

} // namespace pond
