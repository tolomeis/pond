/**
 * @file settings.cpp
 * @brief Automatic settings persistence (see `settings.h`).
 */

#include "settings.h"
#include "platform_hal.h"
#include "song_text.h"
#include "ui_theme.h"

#include <stdio.h>
#include <string.h>

namespace pond {
namespace settings {

namespace {

constexpr uint8_t MAGIC = 0xB0;
constexpr uint32_t CHECK_MS = 500;
constexpr uint32_t SETTLE_MS = 1500; // Wait for the user to stop changing things

/** @brief Saved bytes. Only append: older, shorter saves keep the defaults of newer fields. */
struct Saved {
    uint8_t magic;
    uint8_t theme, brightness, ledMode, volume;
    uint8_t usbMidi, serialIn, usbIn, outMode, clockMode, inRec, inCc, softThru;
    uint8_t route[NUM_TRACKS], channel[NUM_TRACKS], ports[NUM_TRACKS];
    uint8_t program[NUM_TRACKS]; // 0 = off, 1..128
    char userName[SONG_AUTHOR_LEN];
    uint8_t saveParts;
    uint8_t outCc;
};

Saved gSaved; // What flash holds

Saved pack(const DawState& s) {
    Saved d;
    memset(&d, 0, sizeof(d));
    d.magic = MAGIC;
    d.theme = s.uiTheme;
    d.brightness = s.lcdBrightness;
    d.ledMode = s.ledMode;
    d.volume = static_cast<uint8_t>(s.masterVol * 100.0f + 0.5f);
    const MidiConfig& m = s.midi;
    d.usbMidi = m.usbMidi;
    d.serialIn = m.serialIn;
    d.usbIn = m.usbIn;
    d.outMode = m.outMode;
    d.clockMode = m.clockMode;
    d.inRec = m.inRec;
    d.inCc = m.inCc;
    d.softThru = m.softThru;
    for (int t = 0; t < NUM_TRACKS; ++t) {
        d.route[t] = m.trackRoute[t];
        d.channel[t] = m.trackOutCh[t];
        d.ports[t] = m.trackPorts[t];
        d.program[t] = static_cast<uint8_t>(m.trackProgram[t] + 1);
    }
    snprintf(d.userName, sizeof(d.userName), "%s", s.userName);
    d.saveParts = s.saveParts;
    d.outCc = m.outCc;
    return d;
}

void unpack(const Saved& d, DawState& s) {
    if (d.theme < THEME_COUNT) s.uiTheme = d.theme;
    if (d.brightness >= 40) s.lcdBrightness = d.brightness;
    if (d.ledMode < LED_MODE_COUNT) s.ledMode = d.ledMode;
    if (d.volume <= 100) s.masterVol = static_cast<float>(d.volume) * 0.01f;
    MidiConfig& m = s.midi;
    m.usbMidi = d.usbMidi != 0;
    if (d.serialIn < MIDI_IN_COUNT) m.serialIn = static_cast<MidiInMode>(d.serialIn);
    if (d.usbIn < MIDI_IN_COUNT) m.usbIn = static_cast<MidiInMode>(d.usbIn);
    if (d.outMode < MIDI_OUT_COUNT) m.outMode = static_cast<MidiOutMode>(d.outMode);
    if (d.clockMode < MIDI_CLK_COUNT) m.clockMode = static_cast<MidiClockMode>(d.clockMode);
    m.inRec = d.inRec != 0;
    m.inCc = d.inCc != 0;
    m.softThru = d.softThru != 0;
    m.outCc = d.outCc != 0;
    for (int t = 0; t < NUM_TRACKS; ++t) {
        if (d.route[t] < ROUTE_COUNT) m.trackRoute[t] = static_cast<TrackOutRoute>(d.route[t]);
        m.trackOutCh[t] = d.channel[t] & 0x0FU;
        if (d.ports[t] >= 1 && d.ports[t] <= MIDI_PORT_BOTH) m.trackPorts[t] = d.ports[t];
        if (d.program[t] <= 128) m.trackProgram[t] = static_cast<int16_t>(d.program[t] - 1);
    }
    memcpy(s.userName, d.userName, sizeof(s.userName));
    s.userName[sizeof(s.userName) - 1] = '\0';
    if (d.saveParts & songtext::PART_ALL) s.saveParts = d.saveParts & songtext::PART_ALL;
}

} // namespace

void load(DawState& state) {
    Saved d = pack(state);
    const size_t n = platform::readSettings(&d, sizeof(d));
    if (n > 0 && d.magic == MAGIC) unpack(d, state);
    snprintf(state.songAuthor, sizeof(state.songAuthor), "%s", state.userName);
    gSaved = pack(state);
}

void update(const DawState& state, const AudioTelemetry& tel) {
    static uint32_t lastCheck = 0, changedAt = 0;
    static Saved pending = gSaved;
    const uint32_t now = platform::nowMs();
    if (now - lastCheck < CHECK_MS) return;
    lastCheck = now;

    const Saved cur = pack(state);
    if (memcmp(&cur, &gSaved, sizeof(cur)) == 0) return;
    if (memcmp(&cur, &pending, sizeof(cur)) != 0) {
        pending = cur;
        changedAt = now;
        return;
    }
    if (static_cast<int32_t>(now - changedAt) < static_cast<int32_t>(SETTLE_MS) || tel.playing || tel.peakL > 0.01f || tel.peakR > 0.01f) return;
    if (platform::writeSettings(&cur, sizeof(cur))) gSaved = cur;
    else changedAt = now + 30000U; // Try again much later
}

} // namespace settings
} // namespace pond
