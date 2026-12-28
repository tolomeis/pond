/**
 * @file main_linux.cpp
 * @brief Pond DAW Linux Desktop entry point (LVGL 9 + SDL2 + AMY + miniaudio).
 *
 * Mirrors `src/main.cpp`'s boot choreography and runs the exact same shared `DawState`,
 * `AudioEngine`, `InputManager`, `GuiManager`, `sd_storage`, and all 7 views natively on Linux.
 */

#include "audio_engine.h"
#include "boot_splash.h"
#include "daw_types.h"
#include "daw_actions.h"
#include "gui_manager.h"
#include "input_manager.h"
#include "midi_manager.h"
#include "platform_hal.h"
#include "sd_storage.h"
#include "settings.h"

#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

namespace pond {
namespace platform {
void linuxSetVerbose(bool v);
bool linuxShouldQuit();
void linuxTickUi();
} // namespace platform
} // namespace pond

namespace {

volatile std::sig_atomic_t gSignalQuit = 0;

void handleSignal(int) {
    gSignalQuit = 1;
}

pond::DawState gDaw;
pond::AudioEngine gAudio;
pond::InputManager gInput;
pond::MidiManager gMidi;
pond::GuiManager gGui;

} // namespace

int main(int argc, char** argv) {
    std::signal(SIGINT, handleSignal);
    std::signal(SIGTERM, handleSignal);

    bool verbose = (getenv("POND_VERBOSE") != nullptr);
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--verbose") == 0) {
            verbose = true;
        }
    }
    pond::platform::linuxSetVerbose(verbose);
    if (verbose) fprintf(stderr, "[Pond] Booting desktop build (LVGL 9 + AMY)...\n");

    // 1. Load the built-in demo
    pond::initDefaultDawState(gDaw);
    pond::settings::load(gDaw);

    // 2. Initialize LVGL 9 + SDL2 display, backing PondCanvas, input, and POSIX project dir
    bool guiOk = gGui.begin();
    gInput.begin();
    gMidi.begin();
    bool sdOk = pond::storage::initSd();
    if (verbose) fprintf(stderr, "[Pond] guiOk=%d sdOk=%d\n", guiOk, sdOk);

    // 3. Render Pond pixel-art boot splash right into the LVGL canvas immediately
    auto& canvas = gGui.canvas();
    pond::drawBootSplash(canvas, -6);

    char bootLine[48];
    snprintf(bootLine, sizeof(bootLine), "AMY  LINUX  LVGL9  SD:%s", sdOk ? "OK" : "--");
    canvas.setTextSize(1);
    canvas.setTextDatum(top_center);
    canvas.setTextColor(TFT_DARKGREY);
    canvas.drawString(bootLine, pond::SCREEN_W / 2, 114);
    canvas.setTextDatum(top_left);
    pond::platform::presentFull(canvas);
    pond::platform::linuxTickUi();

    // 4. Start AMY synth + real-time miniaudio stereo output
    if (verbose) fprintf(stderr, "[Pond] Starting AudioEngine (AMY + miniaudio)...\n");
    pond::actions::ensureFx(gDaw, gAudio); // The demo uses effects
    bool audioOk = gAudio.begin(gDaw);
    if (verbose) {
        fprintf(stderr, "[Pond] audioOk=%d bootStage=%u\n",
                audioOk, static_cast<unsigned>(gAudio.telemetry().bootStage));
    }
    if (!guiOk || !audioOk) {
        char errLine[40];
        snprintf(errLine, sizeof(errLine), "GUI:%s  AUDIO:%s",
                 guiOk ? "OK" : "FAIL", audioOk ? "OK" : "FAIL");
        canvas.setTextDatum(top_center);
        canvas.setTextColor(TFT_RED);
        canvas.drawString(errLine, pond::SCREEN_W / 2, 124);
        canvas.setTextDatum(top_left);
        pond::platform::presentFull(canvas);
        fprintf(stderr, "[Pond] Boot warning: %s\n", errLine);
    }

    // Hold splash briefly (~650 ms, max 1500 ms hard cap) while startup chime plays
    const uint32_t splashStartMs = pond::platform::nowMs();
    while (!gSignalQuit && !pond::platform::linuxShouldQuit()) {
        pond::platform::linuxTickUi();
        const uint32_t elapsed = pond::platform::nowMs() - splashStartMs;
        if (elapsed >= 1500) break;
        if (gAudio.telemetry().bootStage >= 5 && elapsed >= 650) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (verbose) {
        fprintf(stderr, "[Pond] Entering main loop (bootStage=%u renderUs=%lu/%lu)...\n",
                static_cast<unsigned>(gAudio.telemetry().bootStage),
                static_cast<unsigned long>(gAudio.telemetry().renderUs),
                static_cast<unsigned long>(gAudio.telemetry().blockUs));
    }

    // 5. Main UI + input loop (~500 Hz poll -> <2 ms key latency, tiny CPU footprint)
    gDaw.dirty = true;
    while (!gSignalQuit && !pond::platform::linuxShouldQuit()) {
        gInput.update(gDaw, gAudio);
        gMidi.update(gDaw, gAudio);
        pond::settings::update(gDaw, gAudio.telemetry());
        if (pond::platform::linuxShouldQuit()) break;

        if (gGui.renderIfNeeded(gDaw, gAudio.telemetry())) {
            pond::platform::linuxTickUi();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }

    if (verbose) fprintf(stderr, "[Pond] Shutting down audio...\n");
    gAudio.end();
    return 0;
}
