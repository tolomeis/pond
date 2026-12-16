/**
 * @file render_screenshots.cpp
 * @brief Host-side native screenshot generator for POND DAW.
 *
 * Compiles POND's real `gui_manager.cpp`, `ui_widgets.cpp`, `view_*.cpp`, and `boot_splash.h`
 * natively on Linux and dumps pixel-identical 240x135 PPM frames for every screen!
 */

#include "M5Cardputer.h"
#include "audio_engine.h"
#include "boot_splash.h"
#include "daw_actions.h"
#include "daw_types.h"
#include "gui_manager.h"
#include "sd_storage.h"
#include "view_registry.h"

#include <cstdio>
#include <cstring>

uint32_t gMockMillis = 1000;
MockCardputer M5Cardputer;

// =============================================================================
// Minimal link stubs for non-GUI Core 0 / Action / SD symbols referenced by views
// =============================================================================
namespace pond {

void AudioEngine::noteOn(uint8_t, uint8_t, float) {}
void AudioEngine::noteOff(uint8_t, uint8_t) {}
void AudioEngine::allNotesOff() {}
void AudioEngine::setTrackPatch(uint8_t, EngineType, uint8_t) {}
void AudioEngine::setMasterVolume(float) {}
void AudioEngine::setBpm(uint16_t) {}
void AudioEngine::setSwing(uint8_t) {}
void AudioEngine::setSyncMode(SyncMode) {}
void AudioEngine::setTransport(bool) {}
void AudioEngine::stopTransport() {}
void AudioEngine::setTrackMute(uint8_t, bool) {}
void AudioEngine::setTrackVolume(uint8_t, float) {}
void AudioEngine::setSynthParam(uint8_t, SynthParam, float) {}
void AudioEngine::setPatternBank(const PatternBank*) {}
void AudioEngine::setQueuedPattern(int8_t) {}
void AudioEngine::setLoopSingle(bool) {}
void AudioEngine::skipNextStepOnce(uint8_t, uint8_t, uint8_t) {}

namespace actions {
void showToast(DawState& s, const char* msg, uint32_t dur) {
    snprintf(s.toastText, sizeof(s.toastText), "%s", msg);
    s.toastUntilMs = millis() + dur;
    s.dirty = true;
}
void releaseAllNotes(DawState&, AudioEngine&) {}
int mapMelodicKeyToMidi(char, int8_t) { return -1; }
int mapDrumKeyToLane(char) { return -1; }
void cycleTrackPatch(DawState&, AudioEngine&, uint8_t, int) {}
void cycleTrackEngine(DawState&, AudioEngine&, uint8_t) {}
void adjustBpm(DawState&, AudioEngine&, int) {}
void adjustSwing(DawState&, AudioEngine&, int) {}
void adjustMasterVol(DawState&, AudioEngine&, float) {}
void toggleSyncMode(DawState&, AudioEngine&) {}
void commitPatternIfDirty(DawState&, AudioEngine&) {}
void selectEditPattern(DawState&, uint8_t) {}
void togglePatternEnabled(DawState&, uint8_t) {}
void queuePattern(DawState&, AudioEngine&, uint8_t) {}
void toggleLoopSingle(DawState&, AudioEngine&) {}
void copyPattern(DawState&, uint8_t) {}
void pastePattern(DawState&, uint8_t) {}
void clearPattern(DawState&, uint8_t) {}
void syncPlayingPattern(DawState&, const AudioEngine&) {}
} // namespace actions

namespace storage {
bool initSd() { return true; }
bool isSdReady() { return true; }
bool sanitizeProjectName(const char* raw, char* out, size_t n) {
    snprintf(out, n, "%s", raw ? raw : "");
    return out[0] != '\0';
}
bool saveProject(const DawState&, const char*) { return true; }
bool loadProject(DawState&, AudioEngine&, const char*) { return true; }
int listProjects(char outNames[][MAX_PROJ_NAME], int maxCount) {
    static const char* const DEMO_FILES[] = {
        "blade_runner", "superstition", "synthwave_84", "timevortex"
    };
    int n = 4 < maxCount ? 4 : maxCount;
    for (int i = 0; i < n; ++i) snprintf(outNames[i], MAX_PROJ_NAME, "%s", DEMO_FILES[i]);
    return n;
}
bool deleteProject(const char*) { return true; }
} // namespace storage

} // namespace pond

static void renderShot(pond::GuiManager& gui, pond::DawState& state,
                       const pond::AudioTelemetry& tel, const char* outPpm) {
    gMockMillis += 200;
    state.dirty = true;
    gui.renderIfNeeded(state, tel);
    M5Cardputer.Display.savePpm(outPpm);
    printf("Rendered %s\n", outPpm);
}

int main() {
    pond::GuiManager gui;
    gui.begin();

    // 0. Boot Splash Screen
    M5Cardputer.Display.setColorDepth(16);
    pond::drawBootSplash(M5Cardputer.Display, -6);
    M5Cardputer.Display.setTextSize(1);
    M5Cardputer.Display.setTextDatum(top_center);
    M5Cardputer.Display.setTextColor(TFT_DARKGREY);
    M5Cardputer.Display.drawString("AMY  B25  POWERON  SD:OK  266K", 120, 114);
    M5Cardputer.Display.setTextDatum(top_left);
    M5Cardputer.Display.savePpm("tools/screenshot/out/00_splash.ppm");
    printf("Rendered tools/screenshot/out/00_splash.ppm\n");

    // Populate a rich, realistic multi-pattern session for showcasing every screen
    pond::DawState state;
    pond::initDefaultDawState(state);
    snprintf(state.projectName, sizeof(state.projectName), "superstition");

    // Populate P2, P3, P4 with variations so BANK looks vibrant & authentic
    state.editBank.slots[1] = state.editBank.slots[0];
    state.editBank.slots[1].enabled = true;
    state.editBank.slots[1].melodic[0][12] = {74, 4, pond::STEP_ACCENT};
    state.editBank.slots[1].drumMask[14] |= 0b00100010;

    state.editBank.slots[2] = state.editBank.slots[0];
    state.editBank.slots[2].enabled = true;
    state.editBank.slots[2].melodic[0][0] = {76, 4, pond::STEP_ACCENT};
    state.editBank.slots[2].melodic[0][4] = {74, 3, pond::STEP_NONE};

    state.editBank.slots[3] = state.editBank.slots[0];
    state.editBank.slots[3].enabled = false; // Skipped fill slot

    state.tracks[0].filterOverride = true;
    state.tracks[0].filterType = pond::FLT_LPF24;
    state.tracks[0].cutoff = 0.56f;
    state.tracks[0].resonance = 0.45f;
    state.tracks[0].adsrOverride = true;
    state.tracks[0].envAttack = 0.14f;
    state.tracks[0].envDecay = 0.42f;
    state.tracks[0].envSustain = 0.62f;
    state.tracks[0].envRelease = 0.36f;

    state.tracks[2].engine = pond::ENGINE_DX7;
    state.tracks[2].patchIdx = 10; // DX7 E.Piano

    pond::AudioTelemetry tel = {};
    tel.playing = true;
    tel.stepPos = pond::packStepPos(4, 64);
    tel.peakL = 0.68f;
    tel.peakR = 0.62f;
    tel.renderUs = 435;
    tel.blockUs = 2902;
    tel.freeHeapBytes = 114 * 1024;
    tel.bootStage = 5;
    tel.playingPattern = 0;
    tel.trackPulse[0] = 220;
    tel.trackPulse[1] = 245;
    tel.trackPulse[2] = 140;
    tel.trackPulse[3] = 255;

    // 1. PLAY View (holding an E-minor chord on the keyboard!)
    state.view = pond::VIEW_PLAY;
    state.activeTrack = 0;
    state.lastNote = 71;
    state.pressedNotes[64] = 1; // E4
    state.pressedNotes[67] = 1; // G4
    state.pressedNotes[71] = 1; // B4
    renderShot(gui, state, tel, "tools/screenshot/out/01_play.ppm");
    state.pressedNotes[64] = state.pressedNotes[67] = state.pressedNotes[71] = 0;

    // 2. SEQ View
    state.view = pond::VIEW_SEQ;
    state.seqTrack = 1;
    state.seqStep = 10;
    renderShot(gui, state, tel, "tools/screenshot/out/02_seq.ppm");

    // 3. DRUM View
    state.view = pond::VIEW_DRUM;
    state.drumLane = 1;
    state.drumStep = 4;
    renderShot(gui, state, tel, "tools/screenshot/out/03_drum.ppm");

    // 4. BANK View (P1 playing, P2 queued, P3 selected for edit!)
    state.view = pond::VIEW_BANK;
    state.currentPlayPattern = 0;
    state.currentEditPattern = 2;
    state.queuedPattern = 1;
    state.bankCursor = 2;
    renderShot(gui, state, tel, "tools/screenshot/out/04_bank.ppm");
    state.queuedPattern = -1;
    state.currentEditPattern = 0;

    // 5. SYNTH — Filter Curve sub-page
    state.view = pond::VIEW_SYNTH;
    state.activeTrack = 0;
    state.synthPage = pond::SYNTH_PAGE_FILTER;
    renderShot(gui, state, tel, "tools/screenshot/out/05_synth_flt.ppm");

    // 6. SYNTH — Amp ADSR Graph sub-page
    state.synthPage = pond::SYNTH_PAGE_ADSR;
    state.adsrStage = 1;
    renderShot(gui, state, tel, "tools/screenshot/out/06_synth_env.ppm");

    // 7. MIX View
    state.view = pond::VIEW_MIX;
    state.mixTrack = 1;
    renderShot(gui, state, tel, "tools/screenshot/out/07_mix.ppm");

    // 8. MENU View (Settings + Diagnostics)
    state.view = pond::VIEW_MENU;
    state.syncMode = pond::SYNC_PO_G1;
    renderShot(gui, state, tel, "tools/screenshot/out/08_menu.ppm");

    // 9. HELP Overlay (on BANK view)
    state.view = pond::VIEW_BANK;
    state.showHelp = true;
    renderShot(gui, state, tel, "tools/screenshot/out/09_help.ppm");

    return 0;
}
