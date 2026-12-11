#include <M5Cardputer.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "daw_types.h"
#include "audio_engine.h"
#include "input_manager.h"
#include "gui_manager.h"

namespace {

pond::DawState gDaw;
pond::AudioEngine gAudio;
pond::InputManager gInput;
pond::GuiManager gGui;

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

void setup() {
    Serial.begin(115200);

    auto cfg = M5.config();
    cfg.internal_spk = true;
    cfg.serial_baudrate = 115200;
    // Pass false for default keyboard so InputManager installs our FIFO-draining ADV reader cleanly
    M5Cardputer.begin(cfg, false);

    pond::initDefaultDawState(gDaw);

    M5Cardputer.Display.setRotation(1);
    M5Cardputer.Display.fillScreen(TFT_BLACK);
    M5Cardputer.Display.setTextColor(TFT_CYAN);
    M5Cardputer.Display.setTextSize(2);
    M5Cardputer.Display.setCursor(10, 8);
    M5Cardputer.Display.println("POND DAW");
    M5Cardputer.Display.setTextSize(1);
    M5Cardputer.Display.setTextColor(TFT_LIGHTGREY);
    M5Cardputer.Display.println("  AMY Synth - Cardputer ADV");
    M5Cardputer.Display.printf("  Board:%d Rst:%s Heap:%luK\n",
                               static_cast<int>(M5.getBoard()),
                               resetReasonStr(esp_reset_reason()),
                               static_cast<unsigned long>(ESP.getFreeHeap() / 1024U));

    bool guiOk = gGui.begin();
    gInput.begin();
    bool audioOk = gAudio.begin(gDaw);
    M5Cardputer.Display.printf("  GUI:%s  Core0 AMY:%s  128s MONO\n",
                               guiOk ? "OK" : "FAIL",
                               audioOk ? "OK" : "FAIL");

    // Wait briefly until Core 0 finishes AMY boot
    uint32_t tStart = millis();
    while (millis() - tStart < 1500) {
        if (gAudio.telemetry().bootStage >= 5) {
            delay(80);
            break;
        }
        delay(15);
    }

    gDaw.dirty = true;
}

void loop() {
    // Core 1: 1 kHz FIFO-draining TCA8418 Keyboard + dirty-flag LCD updates
    // Core 0: 100% dedicated AMY 128-sample synth + 4-track sequencer + M5Speaker I2S DMA
    gInput.update(gDaw, gAudio);

    if (gGui.renderIfNeeded(gDaw, gAudio.telemetry())) {
        // Re-poll keyboard right after SPI blit so display frames never delay note-ons
        gInput.update(gDaw, gAudio);
    }

    vTaskDelay(1);
}
