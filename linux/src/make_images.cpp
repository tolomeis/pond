/**
 * @file make_images.cpp
 * @brief Draws the pictures of the README and the manual by playing the real app from a script.
 *
 * Everything on screen comes from Pond's own code and key handlers, on a virtual clock and without
 * opening a window or an audio device. Run it with `linux/scripts/make_images.sh`.
 *
 * Output: `<dir>/<name>.ppm` for each picture, and `<dir>/tour.raw`: the tour's frames, each a
 * 48-byte caption followed by 240x135 RGB pixels.
 */

#include <atomic>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>

#define private public // Steps the engine by hand: `begin()` would open the sound card
#include "audio_engine.h"
#include "gui_manager.h"
#include "input_manager.h"
#undef private

#include "boot_splash.h"
#include "daw_actions.h"
#include "platform_hal.h"
#include "sd_storage.h"

using namespace pond;

namespace {

DawState gState;
DawState gStart; // Time Vortex as loaded, for the tour
AudioEngine gAudio;
InputManager gInput;
GuiManager gGui;
platform::RawInputState gRaw;
std::string gDir;
FILE* gTour = nullptr;
char gCaption[48] = "";
double gNow = 1000.0;
constexpr double BLOCK_MS = 1000.0 * 128 / 44100; // One audio block
constexpr int FRAME_MS = 80;

/** @brief The splash as the device shows it: drawn straight on the display, in full color. */
struct Splash {
    uint16_t px[SCREEN_W * SCREEN_H];
    void startWrite() {}
    void endWrite() {}
    void fillScreen(uint16_t c) { fillRect(0, 0, SCREEN_W, SCREEN_H, c); }
    void fillRect(int x, int y, int w, int h, uint16_t c) {
        for (int j = y; j < y + h; ++j) for (int i = x; i < x + w; ++i) px[j * SCREEN_W + i] = c;
    }
} gSplash;

void writePixels(FILE* f, const uint16_t* px = gGui._canvas.data()) {
    for (int i = 0; i < SCREEN_W * SCREEN_H; ++i) {
        const uint8_t rgb[3] = {static_cast<uint8_t>((px[i] >> 11) * 255 / 31),
                                static_cast<uint8_t>(((px[i] >> 5) & 63) * 255 / 63),
                                static_cast<uint8_t>((px[i] & 31) * 255 / 31)};
        fwrite(rgb, 1, 3, f);
    }
}

void redraw() {
    // The PC is far faster than the Cardputer: show the load and RAM measured on a real one
    gAudio._telemetry.renderUs = gAudio._telemetry.blockUs * 42 / 100;
    gState.dirty = true;
    gGui.renderIfNeeded(gState, gAudio.telemetry());
}

void save(const char* name, const uint16_t* px) {
    FILE* f = fopen((gDir + "/" + name + ".ppm").c_str(), "wb");
    if (!f) exit(1);
    fprintf(f, "P6 %d %d 255\n", SCREEN_W, SCREEN_H);
    writePixels(f, px);
    fclose(f);
}

/** @brief Saves the screen as `name`, without the message of the last key press. */
void shot(const char* name) {
    gState.toastUntilMs = 0;
    redraw();
    save(name, gGui._canvas.data());
}

void frame(const uint16_t* px = gGui._canvas.data()) {
    fwrite(gCaption, 1, sizeof(gCaption), gTour);
    writePixels(gTour, px);
}

void run(int ms, bool film = false) {
    static double nextFrame = 0.0;
    if (nextFrame < gNow) nextFrame = gNow;
    for (const double end = gNow + ms; gNow < end;) {
        gInput.update(gState, gAudio);
        gAudio.renderOneBlock();
        gNow += BLOCK_MS;
        if (film && gNow >= nextFrame) {
            nextFrame += FRAME_MS;
            redraw();
            frame();
        }
    }
}

/** @brief Holds what is set in `gRaw` for `ms`, then lets go. */
void press(int ms = 30, bool film = false) {
    run(ms, film);
    gRaw = platform::RawInputState{};
    run(20, film);
}
void key(char c, int ms = 30, bool film = false) { gRaw.charDown[static_cast<int>(c)] = true; press(ms, film); }
void enter(bool film = false) { gRaw.enter = true; press(30, film); }
void up() { gRaw.up = true; press(); }
void down() { gRaw.down = true; press(); }
void view(ViewMode v) {
    gRaw.ctrl = true;
    key(static_cast<char>('1' + v));
}
void caption(const char* text) { snprintf(gCaption, sizeof(gCaption), "%s", text); }

/** @brief Loads a sound on `track` the way the menu does, and keeps playing. */
void sound(uint8_t track, EngineType engine, uint8_t patch) {
    TrackConfig& tr = gState.tracks[track];
    tr.engine = engine;
    tr.patchIdx = patch;
    tr.loadPatchDefaults();
    gAudio.setTrackPatch(track, engine, patch);
    for (uint8_t id = P_OSC1; id <= P_OSC6; ++id) gAudio.setParam(track, static_cast<ParamId>(id), tr.p[id]);
}
void set(uint8_t track, ParamId id, float v) { actions::setParam(gState, gAudio, track, id, v); }

/** @brief Opens SYNTH on `page` with the cursor on knob `knob`. */
void synth(uint8_t track, SynthSubPage page, uint8_t knob) {
    if (gState.view != VIEW_SYNTH) view(VIEW_SYNTH);
    gState.activeTrack = track;
    gState.synthPage = page;
    gState.synthRow = static_cast<uint8_t>(3 + knob);
}

void slide(uint8_t track, ParamId id, float from, float to, int ms) {
    for (int t = 0; t <= ms; t += FRAME_MS) {
        set(track, id, from + (to - from) * static_cast<float>(t) / static_cast<float>(ms));
        run(FRAME_MS, true);
    }
}

/** @brief Moves the MENU cursor to `row` (it stays where it was between visits). */
void menuItem(int row) {
    static int cursor = 0;
    view(VIEW_MENU);
    for (; cursor > row; --cursor) up();
    for (; cursor < row; ++cursor) down();
}

void pictures() {
    drawBootSplash(gSplash, -6);
    save("splash", gSplash.px);

    gRaw.space = true;
    press();
    gAudio.setQueuedPattern(2);
    run(2600);
    gRaw.charDown['q'] = gRaw.charDown['e'] = gRaw.charDown['t'] = true;
    run(120);
    shot("play");
    gRaw = platform::RawInputState{};
    run(100);

    gState.currentEditPattern = 2;
    view(VIEW_SEQ);
    gState.seqStep = 4;
    shot("seq");
    view(VIEW_DRUM);
    gState.drumLane = 1;
    gState.drumStep = 4;
    shot("drum");
    view(VIEW_BANK);
    gState.bankCursor = 2;
    shot("bank");

    key('s');
    for (char c : std::string("11233456")) key(c);
    PatternBank& bank = gState.editBank;
    bank.rows[1].mutes = 0x01;
    bank.rows[2].repeats = 2;
    bank.rows[4].transpose = 5;
    bank.rows[4].repeats = 4;
    bank.rows[7].mutes = 0x08;
    gState.patternDirty = true;
    gState.songCursor = 4;
    gState.songField = 2;
    gAudio.setQueuedRow(2);
    run(2600);
    shot("song");
    key('s');
    key('l');

    sound(0, ENGINE_ANALOG, 0);
    run(200);
    synth(0, SYNTH_PAGE_OSC, 0);
    run(300);
    shot("synth_analog");
    synth(0, SYNTH_PAGE_FILTER, 0);
    shot("synth_filter");
    synth(0, SYNTH_PAGE_ADSR, 1);
    shot("synth_env");
    set(0, P_LFO_DEPTH, 0.45f);
    set(0, P_LFO_RATE, 5);
    synth(0, SYNTH_PAGE_LFO, 1);
    run(200);
    shot("synth_lfo");
    set(0, P_DELAY_SEND, 0.35f);
    set(0, P_REVERB_SEND, 0.25f);
    synth(0, SYNTH_PAGE_FX, 0);
    shot("synth_fx");

    // Draw a filter sweep the way a user would
    view(VIEW_SEQ);
    gState.seqTrack = 1;
    gRaw.ctrl = gRaw.down = true;
    press();
    down();
    enter();
    for (char c : std::string("1234567898765432")) key(c);
    down();
    gState.activeTrack = 0;
    gState.autoKnob = P_DELAY_SEND;
    enter();
    for (char c : std::string("0000000000135973")) key(c);
    up();
    gState.autoStep = 8;
    shot("automation");
    gRaw.ctrl = gRaw.up = true;
    press();
    sound(2, ENGINE_ADDITIVE, 1);
    run(200);
    synth(2, SYNTH_PAGE_OSC, 2);
    run(300);
    shot("synth_additive");

    view(VIEW_MIX);
    run(100);
    shot("mix");

    menuItem(0);
    shot("menu");
    enter();
    down();
    down();
    shot("save");
    gState.midi.trackRoute[0] = ROUTE_EXT;
    snprintf(gState.songAuthor, sizeof(gState.songAuthor), "pond");
    gRaw.esc = true;
    press();
    storage::saveProject(gState, "timevortex");
    menuItem(1);
    enter();
    enter();
    shot("load");
    gRaw.esc = true;
    press();
    gRaw.esc = true;
    press();
    menuItem(2);
    enter();
    shot("midi");
    gRaw.backspace = true;
    press();

    view(VIEW_SYNTH);
    key('`');
    shot("help");
    key('`');

    view(VIEW_SEQ);
    static const char* const THEMES[THEME_COUNT] = {"theme_op1", "theme_field", "theme_amber", "theme_sage", "theme_neon"};
    for (uint8_t t = 0; t < THEME_COUNT; ++t) {
        gState.uiTheme = t;
        shot(THEMES[t]);
    }
    gState.uiTheme = THEME_OP1;
}

void tour() {
    gRaw.esc = true;
    press();
    gState = gStart;
    actions::pushFullState(gState, gAudio);
    run(300);

    caption("Pond, a pocket groovebox");
    for (int i = 0; i < 14; ++i) frame(gSplash.px);

    caption("PLAY: jam over the beat");
    gState.activeTrack = 0;
    view(VIEW_PLAY);
    gAudio.setQueuedPattern(2);
    gRaw.space = true;
    press();
    for (char c : std::string("qety")) {
        key(c, 330, true);
        run(130, true);
    }

    caption("SEQ: type notes and chords into the steps");
    gState.currentEditPattern = 2;
    view(VIEW_SEQ);
    gState.seqTrack = 2;
    gState.seqStep = 0;
    for (const char* chord : {"zdb", "m", "xvn", "m", "zdbj", "b"}) {
        for (const char* c = chord; *c; ++c) gRaw.charDown[static_cast<int>(*c)] = true;
        press(60, true);
        run(270, true);
    }

    caption("DRUM: eight 808 voices");
    view(VIEW_DRUM);
    gState.drumLane = 7;
    gState.drumStep = 0;
    for (int i = 0; i < 6; ++i) {
        gRaw.enter = true;
        press(60, true);
        run(100, true);
        gRaw.right = true;
        press(60, true);
        gRaw.right = true;
        press(60, true);
    }

    caption("ANALOG: sine, triangle, saw, pulse");
    sound(0, ENGINE_ANALOG, 0);
    synth(0, SYNTH_PAGE_OSC, 0);
    run(200, true);
    slide(0, P_OSC1, 0.0f, 1.0f, 3600);
    gState.synthRow = 4;
    slide(0, P_OSC2, 0.0f, 0.8f, 1400);

    caption("ADDITIVE: draw with harmonics");
    sound(2, ENGINE_ADDITIVE, 1);
    synth(2, SYNTH_PAGE_OSC, 0);
    slide(2, P_OSC1, 0.1f, 0.9f, 1800);
    gState.synthRow = 4;
    slide(2, P_OSC2, 1.0f, 0.1f, 1200);
    gState.synthRow = 5;
    slide(2, P_OSC3, 0.0f, 0.9f, 1200);

    caption("FILTER: seven types");
    synth(0, SYNTH_PAGE_FILTER, 0);
    set(0, P_RESONANCE, 0.6f);
    slide(0, P_CUTOFF, 0.25f, 0.85f, 1800);

    caption("LFO: in time with the song");
    synth(0, SYNTH_PAGE_LFO, 1);
    set(0, P_LFO_RATE, 5);
    slide(0, P_LFO_DEPTH, 0.0f, 0.8f, 1400);
    gState.synthRow = 5;
    for (int s = 1; s <= 3; ++s) {
        set(0, P_LFO_SHAPE, static_cast<float>(s));
        run(500, true);
    }

    caption("FX: delay and reverb");
    synth(0, SYNTH_PAGE_FX, 0);
    slide(0, P_DELAY_SEND, 0.0f, 0.5f, 900);
    gState.synthRow = 4;
    slide(0, P_REVERB_SEND, 0.0f, 0.4f, 900);

    caption("BANK: eight patterns");
    view(VIEW_BANK);
    run(1200, true);
    caption("SONG: type the order, transpose, mute");
    key('s', 60, true);
    for (char c : std::string("112334")) {
        key(c, 60, true);
        run(240, true);
    }
    gState.songCursor = 4;
    gState.songField = 2;
    for (int i = 0; i < 5; ++i) key(']', 60, true);
    run(300, true);
    gState.songField = 6;
    enter(true);
    gAudio.setQueuedRow(3);
    run(2600, true);

    caption("MIX: levels, mute, solo");
    view(VIEW_MIX);
    run(1600, true);

    caption("Songs are text files you can share");
    storage::saveProject(gState, "timevortex");
    menuItem(1);
    enter();
    enter();
    gState.toastUntilMs = 0;
    run(1800, true);
    gRaw.esc = true;
    press();
    gRaw.esc = true;
    press();

    caption("Five themes");
    gState.view = VIEW_SEQ;
    for (uint8_t t = 1; t <= THEME_COUNT; ++t) {
        gState.uiTheme = t % THEME_COUNT;
        run(800, true);
    }
}

} // namespace

namespace pond {
namespace platform {
uint32_t nowMs() { return static_cast<uint32_t>(gNow); }
uint32_t nowUs() { return static_cast<uint32_t>(gNow * 1000.0); }
uint32_t freeHeapBytes() { return 62U * 1024U; }
void initDisplay(uint8_t) {}
void setDisplayBrightness(uint8_t) {}
void presentFull(PondCanvas&) {}
void presentStrips(PondCanvas&, int, int) {}
void initInput() {}
void pollInput(RawInputState& out) { out = gRaw; }
void setLed(uint8_t, uint8_t, uint8_t) {}
size_t readSettings(void*, size_t) { return 0; }
bool writeSettings(const void*, size_t) { return true; }
} // namespace platform
} // namespace pond

int main(int argc, char** argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: %s <output folder>\n", argv[0]);
        return 2;
    }
    gDir = argv[1];
    setenv("POND_PROJECTS_DIR", (gDir + "/songs").c_str(), 1); // Never touch the user's songs
    gTour = fopen((gDir + "/tour.raw").c_str(), "wb");
    if (!gTour) return 1;

    initDefaultDawState(gState);
    gGui.begin();
    gInput.begin();
    for (uint8_t t = 0; t < NUM_TRACKS; ++t) {
        gAudio._tracks[t] = gState.tracks[t];
        gAudio.syncEffective(t);
    }
    memcpy(gAudio._globals, gState.globals, sizeof(gState.globals));
    gAudio._patternBankPtr = &gState.patterns[gState.patternIdx];
    gAudio._bpm = gState.bpm;
    gAudio._swingPct = gState.swingPct;
    gAudio._masterVol = gState.masterVol;
    gAudio._telemetry.blockUs = 2902;
    storage::initSd();
    gAudio._initialized = true;
    gAudio.initAmy();
    if (storage::loadProject(gState, gAudio, "timevortex") != storage::LOAD_OK) return 1;
    gStart = gState;
    run(300);

    pictures();
    tour();
    fclose(gTour);
    return 0;
}
