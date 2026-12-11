#pragma once

#include "daw_types.h"
#include "audio_engine.h"

namespace pond {

class InputManager {
public:
    void begin();
    void update(DawState& state, AudioEngine& audio);

private:
    void releaseAllNotes(DawState& state, AudioEngine& audio);
    void showToast(DawState& state, const char* msg, uint32_t durationMs = 1100);
    int mapMelodicKeyToMidi(char c, int8_t octave) const;
    int mapDrumKeyToLane(char c) const;
    void cycleTrackPatch(DawState& state, AudioEngine& audio, uint8_t track, int delta);
    void cycleTrackEngine(DawState& state, AudioEngine& audio, uint8_t track);
    void cycleOutputMode(DawState& state, AudioEngine& audio);
    
    bool _prevTab = false;
    bool _prevSpace = false;
    bool _prevEnter = false;
    bool _prevBs = false;
    bool _prevDel = false;
    bool _prevEsc = false;
    bool _prevLeft = false;
    bool _prevRight = false;
    bool _prevUp = false;
    bool _prevDown = false;
    bool _prevF1 = false;
    bool _prevF2 = false;
    bool _prevF3 = false;
    bool _prevF4 = false;
    bool _prevF11 = false;
    bool _prevF12 = false;
    bool _prevCharDown[128] = {false};
};

} // namespace pond
