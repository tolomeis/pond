/**
 * @file main.cpp
 * @brief Pond DAW entry point (`setup()` and `loop()` on Core 1) and dual-core boot choreography.
 *
 * High-level architecture overview:
 *   - **Global singletons** (file-scoped inside an anonymous `namespace {}` so they aren't exposed
 *     to other `.cpp` files):
 *       - `gDaw`   (`DawState`)     : Core 1 UI state + pattern mirror.
 *       - `gAudio` (`AudioEngine`)  : Core 0 real-time AMY synth + 4-track sequencer + I2S DMA.
 *       - `gInput` (`InputManager`) : Core 1 TCA8418 keyboard scanner & DAW command dispatcher.
 *       - `gGui`   (`GuiManager`)   : Core 1 8-bit `M5Canvas` sprite renderer.
 *
 *   - **Boot order in `setup()`** (every step order matters on ESP32-S3):
 *       1. `M5Cardputer.begin(cfg, false)` initializes Display, ES8311 audio codec, I2C, and G0 button,
 *          while skipping the stock keyboard reader (`false`).
 *       2. `initDefaultDawState(gDaw)` populates the 4 tracks and the pre-loaded demo.
 *       3. `gGui.begin()` allocates the 32.4 KB 8-bit sprite while heap is contiguous.
 *       4. `gInput.begin()` attaches our custom FIFO-draining `AdvTcaKeyboardReader`.
 *       5. `gAudio.begin(gDaw)` configures I2S1 DMA (4x128 frames) and spawns the Core 0 `PondAudio` task,
 *          which boots AMY, loads the 808 + 3 synth tracks, and plays the startup chime.
 *       6. Core 1 waits up to 1.5 s until `bootStage >= 5` (first audio block rendered) before
 *          drawing the main DAW interface.
 */

#include <M5Cardputer.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// for sd
#include <SPI.h>
#include <SD.h>

#include "daw_types.h"
#include "daw_actions.h"
#include "audio_engine.h"
#include "input_manager.h"
#include "midi_manager.h"
#include "gui_manager.h"
#include "status_led.h"
#include "boot_splash.h"
#include "sd_storage.h"
#include "settings.h"

namespace {

// Static DAW subsystems (note: `gGui._canvas` is default-constructed to avoid static init order bugs)
pond::DawState gDaw;
pond::AudioEngine gAudio;
pond::InputManager gInput;
pond::MidiManager gMidi;
pond::GuiManager gGui;

/**
 * @brief Converts ESP-IDF's hardware reset reason enum into a compact diagnostic tag for the boot screen.
 *
 * Extremely helpful when debugging on battery/standalone hardware without a serial monitor attached!
 */
const char* resetReasonStr(esp_reset_reason_t r) {
    switch (r) {
        case ESP_RST_POWERON:  return "POWERON";
        case ESP_RST_SW:       return "SW";
        case ESP_RST_PANIC:    return "PANIC";
        case ESP_RST_INT_WDT:  return "INT_WDT";
        case ESP_RST_TASK_WDT: return "TASK_WDT";
        case ESP_RST_WDT:      return "WDT";
        case ESP_RST_BROWNOUT: return "BROWNOUT";
        case ESP_RST_USB:      return "USB";
        default:               return "OTHER";
    }
}

} // namespace

/**
 * @brief Arduino Core 1 initialization routine (runs once at boot).
 */
void setup() {
    Serial.begin(115200);

    auto cfg = M5.config();
    cfg.internal_spk = true;
    cfg.serial_baudrate = 115200;
    // Pass `false` for `enableKeyboard` so InputManager installs our FIFO-draining ADV reader cleanly
    M5Cardputer.begin(cfg, false);

    // Load default 4 tracks (Juno Lead, Juno Bass, DX7 Keys, 808 Drums) + demo groove
    pond::initDefaultDawState(gDaw);
    pond::settings::load(gDaw);

    // Pixel-art splash screen (65-byte Flash bitmap, 0 bytes RAM) shown immediately at power-on
    M5Cardputer.Display.setRotation(1);
    M5Cardputer.Display.setBrightness(gDaw.lcdBrightness);
    pond::drawBootSplash(M5Cardputer.Display, -6);
    const uint32_t splashStartMs = millis();

    // Start GUI sprite first (32.4 KB contiguous SRAM), then keyboard, SD card, and Core 0 audio task
    bool guiOk = gGui.begin();
    gInput.begin();
    gMidi.begin();
    bool sdOk = pond::storage::initSd();

    char bootLine[48];
    snprintf(bootLine, sizeof(bootLine), "AMY  B%d  %s  SD:%s  %luK",
             static_cast<int>(M5.getBoard()),
             resetReasonStr(esp_reset_reason()),
             sdOk ? "OK" : "--",
             static_cast<unsigned long>(ESP.getFreeHeap() / 1024U));
    M5Cardputer.Display.setTextSize(1);
    M5Cardputer.Display.setTextDatum(top_center);
    M5Cardputer.Display.setTextColor(TFT_DARKGREY);
    M5Cardputer.Display.drawString(bootLine, pond::SCREEN_W / 2, 114);

    pond::actions::ensureFx(gDaw, gAudio); // The demo uses effects
    bool audioOk = gAudio.begin(gDaw);
    if (!guiOk || !audioOk) {
        char errLine[40];
        snprintf(errLine, sizeof(errLine), "GUI:%s  CORE0 AMY:%s",
                 guiOk ? "OK" : "FAIL", audioOk ? "OK" : "FAIL");
        M5Cardputer.Display.setTextColor(TFT_RED);
        M5Cardputer.Display.drawString(errLine, pond::SCREEN_W / 2, 124);
    }
    M5Cardputer.Display.setTextDatum(top_left);

    // Wait until Core 0 finishes AMY boot (bootStage >= 5) and hold splash briefly (~1000 ms total)
    uint32_t tStart = millis();
    while (millis() - tStart < 1500) {
        if (gAudio.telemetry().bootStage >= 5 && (millis() - splashStartMs >= 1000)) {
            break;
        }
        delay(15);
    }

    // Trigger the very first full-screen GUI draw on the opening iteration of `loop()`
    gDaw.dirty = true;
}

/**
 * @brief Arduino Core 1 main loop (~1 kHz keyboard polling + event-driven LCD refresh).
 *
 * Core 0 runs independently in `PondAudio` (`src/audio_engine.cpp`), handling 100% of AMY
 * synthesis, sequencer timing, and I2S DMA playback.
 */
void loop() {
    // 1. Poll TCA8418 keyboard FIFO & Grove UART MIDI, enqueueing AudioCmds / draining MIDI OUT
    gInput.update(gDaw, gAudio);
    gMidi.update(gDaw, gAudio);

    // 2. Redraw & push 8-bit sprite to LCD only when UI state, playhead, or meters changed
    if (gGui.renderIfNeeded(gDaw, gAudio.telemetry())) {
        // Re-poll keyboard & MIDI immediately after an SPI LCD push (~5-7 ms) so display blits
        // never add jitter or delay to live note-ons, fast chords, or MIDI clock
        gInput.update(gDaw, gAudio);
        gMidi.update(gDaw, gAudio);
    }

    pond::updateStatusLed(gDaw, gAudio.telemetry());
    pond::settings::update(gDaw, gAudio.telemetry());

    // Yield 1 FreeRTOS tick (~1 ms) to keep Core 1 IDLE watchdog happy -> ~1 kHz effective poll rate
    vTaskDelay(1);
}
