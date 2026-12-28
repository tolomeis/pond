/**
 * @file view_menu.cpp
 * @brief `VIEW_MENU`: General Settings, SD Card Project Save/Load browser, and System Diagnostics.
 *
 * Uses Pond's zero-heap `ui::drawMenuList()` / `ui::handleMenuInput()` widget for the main
 * settings menu, plus lightweight inline overlays:
 *   - `MENU_MODE_SAVE_NAME`: Full QWERTY filename entry (sets `state.textInputActive = true`)
 *   - `MENU_MODE_USER_NAME`: Same editor for the author name written into new songs
 *   - `MENU_MODE_LOAD_PARTS`: What the chosen file contains, and which parts of it to load
 *   - `MENU_MODE_LOAD_LIST`: Scrollable `/pond/*.pnd` SD project browser with safe 2-step delete
 */

#include "view_registry.h"
#include "daw_actions.h"
#include "sd_storage.h"
#include "ui_widgets.h"

#include "platform_hal.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

namespace pond {
namespace views {

namespace {

enum MenuMode : uint8_t {
    MENU_MODE_MAIN = 0,
    MENU_MODE_SAVE_NAME,
    MENU_MODE_USER_NAME,
    MENU_MODE_LOAD_LIST,
    MENU_MODE_LOAD_PARTS,
    MENU_MODE_MIDI,
    MENU_MODE_MIDI_TRACKS
};

struct MenuContext {
    DawState* state;
    AudioEngine* audio;
};

// File-scoped UI state (zero heap allocation, lives cleanly on Core 1)
MenuMode gMode = MENU_MODE_MAIN;
ui::MenuState gMainMenu = {0, 0};
ui::MenuState gMidiMenu = {0, 0};
ui::MenuState gMidiTrackMenu = {0, 0};
uint8_t gMidiEditTrack = 0;

// Save-As filename editor state
char gNameBuf[SONG_AUTHOR_LEN] = {0};
static_assert(sizeof(gNameBuf) >= storage::MAX_PROJ_NAME, "also holds file names");
size_t gNameLen = 0;

// Parts of a song to save or load (`songtext::Part` mask) and the row being edited
uint8_t gParts = 0;
uint8_t gPartRow = 0;
storage::SongInfo gInfo;

// Load browser file list state
char gProjList[storage::MAX_PROJ_LIST][storage::MAX_PROJ_NAME];
int gProjCount = 0;
int gLoadCursor = 0;
int gLoadScroll = 0;
int gDeleteArmedIdx = -1;

void refreshProjectList() {
    gProjCount = storage::listProjects(gProjList, storage::MAX_PROJ_LIST);
    if (gLoadCursor >= gProjCount) gLoadCursor = (gProjCount > 0) ? (gProjCount - 1) : 0;
    if (gLoadScroll > gLoadCursor) gLoadScroll = gLoadCursor;
    gDeleteArmedIdx = -1;
}

// =============================================================================
// Main Settings Menu Item Callbacks (Flash-resident `ui::MenuItem` table)
// =============================================================================

void onOpenSave(void* rawCtx) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    if (!storage::isSdReady() && !storage::initSd()) {
        actions::showToast(*ctx->state, "NO SD CARD", 1000);
        return;
    }
    snprintf(gNameBuf, sizeof(gNameBuf), "%s", ctx->state->projectName);
    gNameLen = strlen(gNameBuf);
    gParts = ctx->state->saveParts;
    gPartRow = 0;
    gMode = MENU_MODE_SAVE_NAME;
    ctx->state->textInputActive = true;
    ctx->state->dirty = true;
}

void onOpenUserName(void* rawCtx) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    snprintf(gNameBuf, sizeof(gNameBuf), "%s", ctx->state->userName);
    gNameLen = strlen(gNameBuf);
    gMode = MENU_MODE_USER_NAME;
    ctx->state->textInputActive = true;
    ctx->state->dirty = true;
}

void onOpenLoad(void* rawCtx) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    if (!storage::isSdReady() && !storage::initSd()) {
        actions::showToast(*ctx->state, "NO SD CARD", 1000);
        return;
    }
    refreshProjectList();
    if (gProjCount == 0) {
        actions::showToast(*ctx->state, "NO SAVED SONGS", 1000);
        return;
    }
    gLoadCursor = 0;
    gLoadScroll = 0;
    gDeleteArmedIdx = -1;
    gMode = MENU_MODE_LOAD_LIST;
    ctx->state->modalOpen = true;
    ctx->state->dirty = true;
}

void onOpenMidi(void* rawCtx) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    gMode = MENU_MODE_MIDI;
    ctx->state->modalOpen = true;
    ctx->state->dirty = true;
}

void onOpenMidiTracks(void* rawCtx) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    gMode = MENU_MODE_MIDI_TRACKS;
    gMidiTrackMenu = {0, 0};
    ctx->state->modalOpen = true;
    ctx->state->dirty = true;
}

// =============================================================================
// MIDI Setup Sub-Page Callbacks (Grove Port A: RX=G1, TX=G2 @ 31250 + USB-C)
// =============================================================================

static const char* const MIDI_IN_LABELS[MIDI_IN_COUNT]   = {"OFF", "ACTIVE", "MULTI", "T1", "T2", "T3", "T4"};
static const char* const MIDI_OUT_LABELS[MIDI_OUT_COUNT] = {"OFF", "SEQ", "LIVE", "BOTH"};
static const char* const MIDI_CLK_LABELS[MIDI_CLK_COUNT] = {"OFF", "SEND"};
static const char* const ROUTE_LABELS[ROUTE_COUNT]       = {"INT", "EXT", "BOTH"};
static const char* const PORT_LABELS[MIDI_PORT_BOTH]     = {"SERIAL", "USB", "BOTH"};

int32_t getMidiUsb(void* rawCtx) {
    return static_cast<MenuContext*>(rawCtx)->state->midi.usbMidi ? 1 : 0;
}
void setMidiUsb(void* rawCtx, int32_t v) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    ctx->state->midi.usbMidi = (v != 0);
    actions::showToast(*ctx->state, ctx->state->midi.usbMidi ? "USB MIDI: ON" : "USB MIDI: OFF", 750);
}

int32_t getTrkPorts(void* rawCtx) {
    return static_cast<int32_t>(static_cast<MenuContext*>(rawCtx)->state->midi.trackPorts[gMidiEditTrack]) - 1;
}
void setTrkPorts(void* rawCtx, int32_t v) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    if (v < 0 || v >= MIDI_PORT_BOTH) v = 0;
    ctx->state->midi.trackPorts[gMidiEditTrack] = static_cast<uint8_t>(v + 1);
    if (ctx->audio) ctx->audio->setMidiTrackMap(packMidiTrackMap(ctx->state->midi));
    char msg[24];
    snprintf(msg, sizeof(msg), "T%u PORT: %s", gMidiEditTrack + 1U, PORT_LABELS[v]);
    actions::showToast(*ctx->state, msg, 750);
}

// Per-track MIDI routing callbacks (`MENU_MODE_MIDI_TRACKS`)
int32_t getMidiEditTrk(void* /*rawCtx*/) {
    return static_cast<int32_t>(gMidiEditTrack);
}
void setMidiEditTrk(void* rawCtx, int32_t v) {
    if (v < 0 || v >= NUM_TRACKS) v = 0;
    gMidiEditTrack = static_cast<uint8_t>(v);
    static_cast<MenuContext*>(rawCtx)->state->dirty = true;
}

int32_t getTrkRoute(void* rawCtx) {
    return static_cast<int32_t>(static_cast<MenuContext*>(rawCtx)->state->midi.trackRoute[gMidiEditTrack]);
}
void setTrkRoute(void* rawCtx, int32_t v) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    if (v < 0 || v >= ROUTE_COUNT) v = 0;
    ctx->state->midi.trackRoute[gMidiEditTrack] = static_cast<TrackOutRoute>(v);
    if (ctx->audio) {
        ctx->audio->setMidiTrackMap(packMidiTrackMap(ctx->state->midi));
    }
    char msg[24];
    snprintf(msg, sizeof(msg), "T%u ROUTE: %s", gMidiEditTrack + 1U, ROUTE_LABELS[v]);
    actions::showToast(*ctx->state, msg, 750);
}

int32_t getTrkOutCh(void* rawCtx) {
    return static_cast<int32_t>(static_cast<MenuContext*>(rawCtx)->state->midi.trackOutCh[gMidiEditTrack]) + 1;
}
void setTrkOutCh(void* rawCtx, int32_t v) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    if (v < 1) v = 1;
    if (v > 16) v = 16;
    ctx->state->midi.trackOutCh[gMidiEditTrack] = static_cast<uint8_t>(v - 1);
    if (ctx->audio) {
        ctx->audio->setMidiTrackMap(packMidiTrackMap(ctx->state->midi));
    }
    char msg[24];
    snprintf(msg, sizeof(msg), "T%u OUT: CH %ld", gMidiEditTrack + 1U, static_cast<long>(v));
    actions::showToast(*ctx->state, msg, 700);
}

// 0 = OFF, 1..128 = Standard 1-based GM Program (transmits 0..127 immediately on change)
int32_t getTrkGmProg(void* rawCtx) {
    int16_t p = static_cast<MenuContext*>(rawCtx)->state->midi.trackProgram[gMidiEditTrack];
    return (p < 0) ? 0 : (static_cast<int32_t>(p) + 1);
}
void setTrkGmProg(void* rawCtx, int32_t v) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    if (v <= 0) {
        ctx->state->midi.trackProgram[gMidiEditTrack] = -1;
        actions::showToast(*ctx->state, "GM PROG: OFF", 700);
    } else {
        if (v > 128) v = 128;
        ctx->state->midi.trackProgram[gMidiEditTrack] = static_cast<int16_t>(v - 1);
        ctx->state->midi.pcSendMask |= static_cast<uint8_t>(1U << gMidiEditTrack);
        char msg[24];
        snprintf(msg, sizeof(msg), "T%u GM PROG %ld", gMidiEditTrack + 1U, static_cast<long>(v));
        actions::showToast(*ctx->state, msg, 700);
    }
}

static const ui::MenuItem kMidiTrackItems[] = {
    {"Track",   ui::MENU_ENUM, 0, NUM_TRACKS - 1,  1, TRACK_FULL_NAMES, nullptr, getMidiEditTrk, setMidiEditTrk, nullptr},
    {"Route",   ui::MENU_ENUM, 0, ROUTE_COUNT - 1, 1, ROUTE_LABELS,     nullptr, getTrkRoute,    setTrkRoute,    nullptr},
    {"Port",    ui::MENU_ENUM, 0, MIDI_PORT_BOTH - 1, 1, PORT_LABELS, nullptr, getTrkPorts,    setTrkPorts,    nullptr},
    {"Out Ch",  ui::MENU_INT,  1, 16,              1, nullptr,          "",      getTrkOutCh,    setTrkOutCh,    nullptr},
    {"GM Prog", ui::MENU_INT,  0, 128,             1, nullptr,          "",      getTrkGmProg,   setTrkGmProg,   nullptr},
};
static constexpr uint8_t kMidiTrackCount = sizeof(kMidiTrackItems) / sizeof(kMidiTrackItems[0]);

int32_t getSerialIn(void* rawCtx) {
    return static_cast<int32_t>(static_cast<MenuContext*>(rawCtx)->state->midi.serialIn);
}
int32_t getUsbIn(void* rawCtx) {
    return static_cast<int32_t>(static_cast<MenuContext*>(rawCtx)->state->midi.usbIn);
}
void setPortIn(MenuContext* ctx, MidiInMode& mode, const char* name, int32_t v) {
    if (v < 0 || v >= MIDI_IN_COUNT) v = 0;
    mode = static_cast<MidiInMode>(v);
    if (ctx->audio) ctx->audio->allNotesOff(); // A held note's note-off would go to the new track
    char msg[24];
    snprintf(msg, sizeof(msg), "%s: %s", name, MIDI_IN_LABELS[v]);
    actions::showToast(*ctx->state, msg, 750);
}
void setSerialIn(void* rawCtx, int32_t v) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    setPortIn(ctx, ctx->state->midi.serialIn, "SERIAL IN", v);
}
void setUsbIn(void* rawCtx, int32_t v) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    setPortIn(ctx, ctx->state->midi.usbIn, "USB IN", v);
}

int32_t getMidiOutMode(void* rawCtx) {
    return static_cast<int32_t>(static_cast<MenuContext*>(rawCtx)->state->midi.outMode);
}
void setMidiOutMode(void* rawCtx, int32_t v) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    if (v < 0 || v >= MIDI_OUT_COUNT) v = 0;
    ctx->state->midi.outMode = static_cast<MidiOutMode>(v);
    if (ctx->audio) {
        ctx->audio->setMidiOutFlags(midiConfigToOutFlags(ctx->state->midi));
    }
    char msg[24];
    snprintf(msg, sizeof(msg), "MIDI OUT: %s", MIDI_OUT_LABELS[v]);
    actions::showToast(*ctx->state, msg, 750);
}

int32_t getMidiClockMode(void* rawCtx) {
    return static_cast<int32_t>(static_cast<MenuContext*>(rawCtx)->state->midi.clockMode);
}
void setMidiClockMode(void* rawCtx, int32_t v) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    if (v < 0 || v >= MIDI_CLK_COUNT) v = 0;
    ctx->state->midi.clockMode = static_cast<MidiClockMode>(v);
    if (ctx->audio) {
        ctx->audio->setMidiOutFlags(midiConfigToOutFlags(ctx->state->midi));
    }
    char msg[24];
    snprintf(msg, sizeof(msg), "MIDI CLK: %s", MIDI_CLK_LABELS[v]);
    actions::showToast(*ctx->state, msg, 750);
}

int32_t getMidiInRec(void* rawCtx) {
    return static_cast<MenuContext*>(rawCtx)->state->midi.inRec ? 1 : 0;
}
void setMidiInRec(void* rawCtx, int32_t v) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    ctx->state->midi.inRec = (v != 0);
    actions::showToast(*ctx->state, ctx->state->midi.inRec ? "MIDI REC: ON" : "MIDI REC: OFF", 700);
}

int32_t getMidiInCc(void* rawCtx) {
    return static_cast<MenuContext*>(rawCtx)->state->midi.inCc ? 1 : 0;
}
void setMidiInCc(void* rawCtx, int32_t v) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    ctx->state->midi.inCc = (v != 0);
    actions::showToast(*ctx->state, ctx->state->midi.inCc ? "MIDI CC/PC: ON" : "MIDI CC/PC: OFF", 700);
}

int32_t getMidiOutCc(void* rawCtx) {
    return static_cast<MenuContext*>(rawCtx)->state->midi.outCc ? 1 : 0;
}
void setMidiOutCc(void* rawCtx, int32_t v) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    ctx->state->midi.outCc = (v != 0);
    if (ctx->audio) {
        ctx->audio->setMidiOutFlags(midiConfigToOutFlags(ctx->state->midi));
    }
    actions::showToast(*ctx->state, ctx->state->midi.outCc ? "KNOBS OUT: ON" : "KNOBS OUT: OFF", 700);
}

int32_t getMidiSoftThru(void* rawCtx) {
    return static_cast<MenuContext*>(rawCtx)->state->midi.softThru ? 1 : 0;
}
void setMidiSoftThru(void* rawCtx, int32_t v) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    ctx->state->midi.softThru = (v != 0);
    actions::showToast(*ctx->state, ctx->state->midi.softThru ? "SOFT THRU: ON" : "SOFT THRU: OFF", 700);
}

void onMidiTestNote(void* rawCtx) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    ctx->state->midi.testNoteReq = true;
    actions::showToast(*ctx->state, "TX TEST C4 (CH1)", 750);
}

void onMidiPanic(void* rawCtx) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    ctx->state->midi.panicReq = true;
    if (ctx->audio) {
        ctx->audio->allNotesOff();
    }
    actions::showToast(*ctx->state, "MIDI PANIC SENT", 850);
}

static const ui::MenuItem kMidiItems[] = {
    {"Track Routing", ui::MENU_ACTION, 0, 0,                  0, nullptr,         nullptr, nullptr,          nullptr,          onOpenMidiTracks},
    {"Serial In",     ui::MENU_ENUM,   0, MIDI_IN_COUNT - 1,  1, MIDI_IN_LABELS,  nullptr, getSerialIn,      setSerialIn,      nullptr},
    {"USB In",        ui::MENU_ENUM,   0, MIDI_IN_COUNT - 1,  1, MIDI_IN_LABELS,  nullptr, getUsbIn,         setUsbIn,         nullptr},
    {"MIDI Out",      ui::MENU_ENUM,   0, MIDI_OUT_COUNT - 1, 1, MIDI_OUT_LABELS, nullptr, getMidiOutMode,   setMidiOutMode,   nullptr},
    {"USB MIDI",      ui::MENU_TOGGLE, 0, 1,                  1, nullptr,         nullptr, getMidiUsb,       setMidiUsb,       nullptr},
    {"Clock Out",     ui::MENU_ENUM,   0, MIDI_CLK_COUNT - 1, 1, MIDI_CLK_LABELS, nullptr, getMidiClockMode, setMidiClockMode, nullptr},
    {"CC Out",        ui::MENU_TOGGLE, 0, 1,                  1, nullptr,         nullptr, getMidiOutCc,     setMidiOutCc,     nullptr},
    {"In -> Rec",     ui::MENU_TOGGLE, 0, 1,                  1, nullptr,         nullptr, getMidiInRec,     setMidiInRec,     nullptr},
    {"In CC/PC",      ui::MENU_TOGGLE, 0, 1,                  1, nullptr,         nullptr, getMidiInCc,      setMidiInCc,      nullptr},
    {"Soft Thru",     ui::MENU_TOGGLE, 0, 1,                  1, nullptr,         nullptr, getMidiSoftThru,  setMidiSoftThru,  nullptr},
    {"Test Note TX",  ui::MENU_ACTION, 0, 0,                  0, nullptr,         nullptr, nullptr,          nullptr,          onMidiTestNote},
    {"MIDI Panic",    ui::MENU_ACTION, 0, 0,                  0, nullptr,         nullptr, nullptr,          nullptr,          onMidiPanic},
};
static constexpr uint8_t kMidiCount = sizeof(kMidiItems) / sizeof(kMidiItems[0]);
static constexpr uint8_t kMidiVisibleRows = 4;

int32_t getThemeVal(void* rawCtx) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    return static_cast<int32_t>(ctx->state->uiTheme);
}

void setThemeVal(void* rawCtx, int32_t v) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    if (v < 0 || v >= THEME_COUNT) v = 0;
    ctx->state->uiTheme = static_cast<uint8_t>(v);
    char msg[24];
    snprintf(msg, sizeof(msg), "THEME: %s", THEME_NAMES[v]);
    actions::showToast(*ctx->state, msg, 750);
}

static const char* const LED_LABELS[LED_MODE_COUNT] = {"OFF", "LEVEL", "BEAT", "TRACK", "ALL TRK", "RGB MIX"};

int32_t getLedMode(void* rawCtx) {
    return static_cast<int32_t>(static_cast<MenuContext*>(rawCtx)->state->ledMode);
}

void setLedMode(void* rawCtx, int32_t v) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    if (v < 0 || v >= LED_MODE_COUNT) v = 0;
    ctx->state->ledMode = static_cast<uint8_t>(v);
    char msg[24];
    snprintf(msg, sizeof(msg), "LED: %s", LED_LABELS[v]);
    actions::showToast(*ctx->state, msg, 750);
}

int32_t getSwingVal(void* rawCtx) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    return static_cast<int32_t>(ctx->state->swingPct);
}

void setSwingVal(void* rawCtx, int32_t v) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    if (v < 50) v = 50;
    if (v > 75) v = 75;
    ctx->state->swingPct = static_cast<uint8_t>(v);
    ctx->audio->setSwing(ctx->state->swingPct);
    char msg[20];
    snprintf(msg, sizeof(msg), "SWING %u%%", ctx->state->swingPct);
    actions::showToast(*ctx->state, msg, 700);
}

int32_t getBrightPct(void* rawCtx) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    int pct = (static_cast<int>(ctx->state->lcdBrightness) * 100 + 127) / 255;
    if (pct < 20) pct = 20;
    if (pct > 100) pct = 100;
    return pct;
}

void setBrightPct(void* rawCtx, int32_t v) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    if (v < 20) v = 20;
    if (v > 100) v = 100;
    ctx->state->lcdBrightness = static_cast<uint8_t>((v * 255) / 100);
    platform::setDisplayBrightness(ctx->state->lcdBrightness);
    ctx->state->dirty = true;
}

/** @brief Song details that must not carry over from the previous song. */
void startNewSong(DawState& st, const char* title) {
    snprintf(st.songTitle, sizeof(st.songTitle), "%s", title);
    snprintf(st.songAuthor, sizeof(st.songAuthor), "%s", st.userName);
    st.songLicense[0] = '\0';
}

void onNewBlankSong(void* rawCtx) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    DawState& st = *ctx->state;
    for (uint8_t p = 0; p < NUM_PATTERNS; ++p) {
        st.editBank.slots[p] = Pattern{};
    }
    st.editBank.slots[0].enabled = true;
    clearArrangement(st);
    st.currentEditPattern = 0;
    st.currentPlayPattern = 0;
    st.queuedPattern = -1;
    st.loopSinglePattern = false;
    st.bpm = 120;
    st.swingPct = 50;
    for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        st.tracks[t].loadPatchDefaults();
    }
    for (TrackConfig& tr : st.tracks) {
        tr.resetParams(PF_LFO | PF_FX);
        tr.muted = false;
    }
    st.resetGlobals();
    snprintf(st.projectName, sizeof(st.projectName), "untitled");
    startNewSong(st, "");
    actions::pushFullState(st, *ctx->audio);
    actions::showToast(st, "NEW BLANK SONG", 900);
}

void onReloadDemo(void* rawCtx) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    DawState& st = *ctx->state;
    for (uint8_t p = 0; p < NUM_PATTERNS; ++p) {
        st.editBank.slots[p] = Pattern{};
    }
    st.currentEditPattern = 0;
    st.currentPlayPattern = 0;
    st.queuedPattern = -1;
    st.loopSinglePattern = false;
    initDefaultDawState(st);
    snprintf(st.projectName, sizeof(st.projectName), "timevortex");
    startNewSong(st, "Time Vortex");
    actions::pushFullState(st, *ctx->audio);
    actions::showToast(st, "DEMO LOADED", 900);
}

void onMountSd(void* rawCtx) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    bool ok = storage::initSd();
    actions::showToast(*ctx->state, ok ? "SD MOUNTED OK" : "NO SD CARD", 1000);
}

static const ui::MenuItem kMenuItems[] = {
    {"Save Project",  ui::MENU_ACTION, 0,   0,  0, nullptr,     nullptr, nullptr,        nullptr,        onOpenSave},
    {"Load Project",  ui::MENU_ACTION, 0,   0,  0, nullptr,     nullptr, nullptr,        nullptr,        onOpenLoad},
    {"MIDI Setup",    ui::MENU_ACTION, 0,   0,  0, nullptr,     nullptr, nullptr,        nullptr,        onOpenMidi},
    {"Theme",         ui::MENU_ENUM,   0,   THEME_COUNT - 1, 1, THEME_NAMES, nullptr, getThemeVal, setThemeVal, nullptr},
    {"Swing",         ui::MENU_INT,   50,  75,  2, nullptr,     "%",     getSwingVal,    setSwingVal,    nullptr},
    {"Brightness",    ui::MENU_FLOAT, 20, 100, 10, nullptr,     "%",     getBrightPct,   setBrightPct,   nullptr},
    {"LED",           ui::MENU_ENUM,   0,   LED_MODE_COUNT - 1, 1, LED_LABELS, nullptr, getLedMode, setLedMode, nullptr},
    {"Your Name",     ui::MENU_ACTION, 0,   0,  0, nullptr,     nullptr, nullptr,        nullptr,        onOpenUserName},
    {"New Blank",     ui::MENU_ACTION, 0,   0,  0, nullptr,     nullptr, nullptr,        nullptr,        onNewBlankSong},
    {"Load Demo",     ui::MENU_ACTION, 0,   0,  0, nullptr,     nullptr, nullptr,        nullptr,        onReloadDemo},
    {"Mount SD Card", ui::MENU_ACTION, 0,   0,  0, nullptr,     nullptr, nullptr,        nullptr,        onMountSd},
};
static constexpr uint8_t kMenuCount = sizeof(kMenuItems) / sizeof(kMenuItems[0]);
static constexpr uint8_t kMainVisibleRows = 5;
static constexpr int kLoadVisibleRows = 4;

// =============================================================================
// Sub-mode Input Handlers
// =============================================================================

constexpr uint8_t PART_ROWS = 3;
const char* const PART_NAMES[PART_ROWS] = {"Sounds", "Patterns", "MIDI"};
const char* const PART_HINTS[PART_ROWS] = {"engines, knobs, effects", "notes, song, tempo", "where tracks send notes"};

/** @brief Turns part `row` on or off, if `available` has it. */
void togglePart(DawState& state, uint8_t row, uint8_t available) {
    const uint8_t bit = static_cast<uint8_t>(1U << row);
    if (!(available & bit)) return;
    gParts ^= bit;
    state.dirty = true;
}

/** @brief Edits `gNameBuf`. File names are lowercase without spaces, people's names are free. */
void handleTyping(DawState& state, const InputFrame& in, size_t maxLen, bool fileName) {
    if (in.backspace && gNameLen > 0) {
        gNameBuf[--gNameLen] = '\0';
        state.dirty = true;
    }
    char ch = (in.space && (fileName || gNameLen > 0)) ? (fileName ? '_' : ' ') : '\0';
    for (int c = 33; in.noMod && !ch && c < 127; ++c) {
        if (!in.keyPressed(static_cast<char>(c))) continue;
        char k = static_cast<char>(c);
        if (in.shift && k == '-') k = '_';
        if (in.shift && !fileName) k = static_cast<char>(toupper(static_cast<unsigned char>(k)));
        if (isalnum(static_cast<unsigned char>(k)) || k == '-' || k == '_') ch = k;
    }
    if (ch && gNameLen + 1 < maxLen) {
        gNameBuf[gNameLen++] = ch;
        gNameBuf[gNameLen] = '\0';
        state.dirty = true;
    }
}

void handleUserNameInput(DawState& state, const InputFrame& in) {
    if (in.esc || in.enter) {
        gMode = MENU_MODE_MAIN;
        state.textInputActive = false;
        state.dirty = true;
        if (!in.enter) return;
        while (gNameLen > 0 && gNameBuf[gNameLen - 1] == ' ') gNameBuf[--gNameLen] = '\0';
        // The open song is yours too, unless someone else's name is on it
        if (strcmp(state.songAuthor, state.userName) == 0) {
            snprintf(state.songAuthor, sizeof(state.songAuthor), "%s", gNameBuf);
        }
        snprintf(state.userName, sizeof(state.userName), "%s", gNameBuf);
        actions::showToast(state, gNameLen ? "NAME SET" : "NO NAME", 800);
        return;
    }
    handleTyping(state, in, SONG_AUTHOR_LEN, false);
}

void handleSaveNameInput(DawState& state, const InputFrame& in) {
    if (in.esc) {
        gMode = MENU_MODE_MAIN;
        state.textInputActive = false;
        actions::showToast(state, "SAVE CANCELLED", 700);
        return;
    }

    if (in.enter) {
        char clean[storage::MAX_PROJ_NAME];
        if (!storage::sanitizeProjectName(gNameBuf, clean, sizeof(clean))) {
            actions::showToast(state, "ENTER A NAME", 800);
            return;
        }
        if (!gParts) {
            actions::showToast(state, "CHOOSE WHAT TO SAVE", 900);
            return;
        }
        // Saving under a new name makes it a new song, titled like its file
        char oldTitle[SONG_TITLE_LEN];
        memcpy(oldTitle, state.songTitle, sizeof(oldTitle));
        if (!state.songTitle[0] || strcmp(clean, state.projectName) != 0) {
            snprintf(state.songTitle, sizeof(state.songTitle), "%s", clean);
        }
        const bool ok = storage::saveProject(state, clean, gParts);
        gMode = MENU_MODE_MAIN;
        state.textInputActive = false;
        if (ok) {
            state.saveParts = gParts;
            char msg[32];
            snprintf(msg, sizeof(msg), "SAVED: %s", clean);
            actions::showToast(state, msg, 1100);
        } else {
            actions::showToast(state, "SD SAVE FAILED", 1200);
        }
        // A file with only sounds is not the song: the next save must not suggest replacing it
        if (ok && (gParts & songtext::PART_PATTERNS)) snprintf(state.projectName, sizeof(state.projectName), "%s", clean);
        else memcpy(state.songTitle, oldTitle, sizeof(state.songTitle));
        return;
    }

    if (in.navUp && gPartRow > 0) --gPartRow;
    if (in.navDown && gPartRow < PART_ROWS) ++gPartRow;
    if (in.navUp || in.navDown) state.dirty = true;
    if (gPartRow > 0) {
        if (in.navLeft || in.navRight || in.space) togglePart(state, static_cast<uint8_t>(gPartRow - 1), songtext::PART_ALL);
        return;
    }
    handleTyping(state, in, storage::MAX_PROJ_NAME, true);
}

const char* loadErrorText(storage::LoadResult result) {
    switch (result) {
        case storage::LOAD_OLD_FORMAT: return "OLD POND FORMAT";
        case storage::LOAD_NOT_SONG:   return "NOT A POND SONG";
        default:                       return "LOAD FAILED";
    }
}

void handleLoadPartsInput(DawState& state, AudioEngine& audio, const InputFrame& in) {
    if (in.esc || in.backspace) {
        gMode = MENU_MODE_LOAD_LIST;
        state.dirty = true;
        return;
    }
    if (in.navUp && gPartRow > 0) --gPartRow;
    if (in.navDown && gPartRow + 1 < PART_ROWS) ++gPartRow;
    if (in.navUp || in.navDown) state.dirty = true;
    if (in.navLeft || in.navRight) togglePart(state, gPartRow, gInfo.parts);
    if (!in.enter) return;
    if (!gParts) {
        actions::showToast(state, "CHOOSE WHAT TO LOAD", 900);
        return;
    }
    const storage::LoadResult result = storage::loadProject(state, audio, gProjList[gLoadCursor], gParts);
    gMode = MENU_MODE_MAIN;
    state.modalOpen = false;
    char msg[32];
    if (result == storage::LOAD_OK) snprintf(msg, sizeof(msg), "LOADED: %s", gProjList[gLoadCursor]);
    actions::showToast(state, result == storage::LOAD_OK ? msg : loadErrorText(result), 1100);
}

void handleLoadListInput(DawState& state, AudioEngine& audio, const InputFrame& in) {
    if (in.esc || in.navLeft) {
        gMode = MENU_MODE_MAIN;
        state.modalOpen = false;
        gDeleteArmedIdx = -1;
        state.dirty = true;
        return;
    }

    if (gProjCount == 0) {
        gMode = MENU_MODE_MAIN;
        state.modalOpen = false;
        state.dirty = true;
        return;
    }

    if (in.navUp) {
        gLoadCursor = (gLoadCursor + gProjCount - 1) % gProjCount;
        gDeleteArmedIdx = -1;
        state.dirty = true;
    }
    if (in.navDown) {
        gLoadCursor = (gLoadCursor + 1) % gProjCount;
        gDeleteArmedIdx = -1;
        state.dirty = true;
    }

    if (gLoadCursor < gLoadScroll) {
        gLoadScroll = gLoadCursor;
    } else if (gLoadCursor >= gLoadScroll + kLoadVisibleRows) {
        gLoadScroll = gLoadCursor - kLoadVisibleRows + 1;
    }

    if (in.enter) {
        gDeleteArmedIdx = -1;
        const storage::LoadResult result = storage::inspectProject(gProjList[gLoadCursor], gInfo);
        if (result != storage::LOAD_OK) {
            actions::showToast(state, loadErrorText(result), 1300);
            return;
        }
        // MIDI starts off: routing meant for someone else's synths would just mute tracks here
        gParts = gInfo.parts & static_cast<uint8_t>(~songtext::PART_MIDI);
        if (!gParts) gParts = gInfo.parts;
        gPartRow = 0;
        while (!((gInfo.parts >> gPartRow) & 1U)) ++gPartRow; // First part the file has
        gMode = MENU_MODE_LOAD_PARTS;
        state.dirty = true;
        return;
    }

    // Two-press safe delete with Backspace or Del
    if (in.del || in.backspace) {
        if (gDeleteArmedIdx == gLoadCursor) {
            const char* target = gProjList[gLoadCursor];
            bool ok = storage::deleteProject(target);
            refreshProjectList();
            actions::showToast(state, ok ? "FILE DELETED" : "DELETE FAILED", 900);
            if (gProjCount == 0) {
                gMode = MENU_MODE_MAIN;
                state.modalOpen = false;
            }
        } else {
            gDeleteArmedIdx = gLoadCursor;
            actions::showToast(state, "PRESS DEL AGAIN TO RM", 1200);
        }
    }
}

/** @brief The built-in font is ASCII only: other characters become '?'. */
void printable(const char* in, char* out, size_t size) {
    size_t n = 0;
    for (; *in && n + 1 < size; ++in) {
        const unsigned char c = static_cast<unsigned char>(*in);
        if ((c & 0xC0U) == 0x80U) continue; // Rest of a character already shown
        out[n++] = (c < 0x80U) ? static_cast<char>(c) : '?';
    }
    out[n] = '\0';
}

void drawParts(PondCanvas& canvas, const UiPalette& pal, int y, uint8_t available, int cursor) {
    for (int i = 0; i < PART_ROWS; ++i) {
        const int ry = y + i * 14;
        const bool has = ((available >> i) & 1U) != 0;
        const bool on = has && ((gParts >> i) & 1U);
        if (i == cursor) {
            canvas.fillRect(4, ry - 3, SCREEN_W - 8, 13, pal.card);
            canvas.fillRect(4, ry - 3, 2, 13, pal.cyan);
        }
        canvas.drawRect(12, ry, 7, 7, has ? pal.text : pal.border);
        if (on) canvas.fillRect(14, ry + 2, 3, 3, pal.mint);
        canvas.setTextColor(!has ? pal.border : (on ? pal.text : pal.muted));
        canvas.drawString(PART_NAMES[i], 26, ry);
        canvas.setTextColor(has ? pal.muted : pal.border);
        canvas.drawString(has ? PART_HINTS[i] : "not in this file", 84, ry);
    }
}

} // namespace

void menuOnInput(DawState& state, AudioEngine& audio, const InputFrame& in) {
    if (gMode == MENU_MODE_SAVE_NAME) {
        handleSaveNameInput(state, in);
        return;
    }
    if (gMode == MENU_MODE_USER_NAME) {
        handleUserNameInput(state, in);
        return;
    }
    if (gMode == MENU_MODE_LOAD_PARTS) {
        handleLoadPartsInput(state, audio, in);
        return;
    }
    if (gMode == MENU_MODE_LOAD_LIST) {
        handleLoadListInput(state, audio, in);
        return;
    }
    if (gMode == MENU_MODE_MIDI) {
        if (in.esc || in.backspace) {
            gMode = MENU_MODE_MAIN;
            state.modalOpen = false;
            state.dirty = true;
            return;
        }
        MenuContext ctx = {&state, &audio};
        if (ui::handleMenuInput(gMidiMenu, kMidiItems, kMidiCount, kMidiVisibleRows, in, &ctx)) {
            state.dirty = true;
        }
        return;
    }
    if (gMode == MENU_MODE_MIDI_TRACKS) {
        if (in.esc || in.backspace) {
            gMode = MENU_MODE_MIDI;
            state.dirty = true;
            return;
        }
        // Quick 1..4 track jump while inside Track Routing
        if (in.noMod) {
            for (uint8_t t = 0; t < NUM_TRACKS; ++t) {
                if (in.keyPressed(static_cast<char>('1' + t))) {
                    gMidiEditTrack = t;
                    state.dirty = true;
                }
            }
        }
        MenuContext ctx = {&state, &audio};
        if (ui::handleMenuInput(gMidiTrackMenu, kMidiTrackItems, kMidiTrackCount, 4, in, &ctx)) {
            state.dirty = true;
        }
        return;
    }

    MenuContext ctx = {&state, &audio};
    if (ui::handleMenuInput(gMainMenu, kMenuItems, kMenuCount, kMainVisibleRows, in, &ctx)) {
        state.dirty = true;
    }
}

void menuOnDraw(PondCanvas& canvas, const UiPalette& pal,
                const DawState& state, const AudioTelemetry& tel) {
    if (gMode == MENU_MODE_SAVE_NAME || gMode == MENU_MODE_USER_NAME) {
        const bool save = (gMode == MENU_MODE_SAVE_NAME);
        canvas.fillRect(4, 20, 2, 10, pal.cyan);
        canvas.setTextColor(pal.text);
        canvas.drawString(save ? "SAVE SONG" : "YOUR NAME", 10, 21);
        canvas.setTextColor(pal.muted);
        canvas.setTextDatum(top_right);
        canvas.drawString(save ? "ENT:Save ESC:Bk" : "ENT:OK ESC:Bk", SCREEN_W - 6, 21);
        canvas.setTextDatum(top_left);

        canvas.fillRect(8, 36, 224, 19, pal.card);
        const bool typing = !save || gPartRow == 0;
        canvas.drawFastHLine(8, 54, 224, typing ? pal.amber : pal.border);
        char line[32];
        snprintf(line, sizeof(line), "%s%s", gNameBuf, typing ? "_" : "");
        canvas.setTextColor(pal.text);
        canvas.drawString(line, 14, 42);
        if (save) {
            canvas.setTextColor(pal.muted);
            canvas.setTextDatum(top_right);
            canvas.drawString(".pnd", 226, 42);
            canvas.setTextDatum(top_left);
            drawParts(canvas, pal, 64, songtext::PART_ALL, static_cast<int>(gPartRow) - 1);
        } else {
            canvas.setTextColor(pal.muted);
            canvas.drawString("Saved as the author of your songs.", 14, 66);
        }
        return;
    } else if (gMode == MENU_MODE_LOAD_PARTS) {
        canvas.fillRect(4, 20, 2, 10, pal.cyan);
        canvas.setTextColor(pal.text);
        canvas.drawString("LOAD", 10, 21);
        canvas.setTextColor(pal.muted);
        canvas.setTextDatum(top_right);
        canvas.drawString("ENT:Load ESC:Bk", SCREEN_W - 6, 21);
        canvas.setTextDatum(top_left);
        canvas.drawFastHLine(4, 32, SCREEN_W - 8, pal.border);

        char line[44];
        printable(gInfo.title[0] ? gInfo.title : gProjList[gLoadCursor], line, sizeof(line));
        canvas.setTextColor(pal.text);
        canvas.drawString(line, 10, 38);
        char by[SONG_AUTHOR_LEN];
        printable(gInfo.author, by, sizeof(by));
        snprintf(line, sizeof(line), "by %s", by[0] ? by : "unknown");
        canvas.setTextColor(pal.muted);
        canvas.drawString(line, 10, 50);
        drawParts(canvas, pal, 66, gInfo.parts, gPartRow);
        if (gInfo.skipped) {
            snprintf(line, sizeof(line), "%u line%s not understood", gInfo.skipped, gInfo.skipped == 1 ? "" : "s");
            canvas.setTextColor(pal.amber);
            canvas.drawString(line, 10, 110);
        }
        return;
    } else if (gMode == MENU_MODE_LOAD_LIST) {
        char hdr[36];
        snprintf(hdr, sizeof(hdr), "LOAD /pond/ (%d)", gProjCount);
        canvas.fillRect(4, 20, 2, 10, pal.cyan);
        canvas.setTextColor(pal.text);
        canvas.drawString(hdr, 10, 21);
        canvas.drawFastHLine(4, 32, SCREEN_W - 8, pal.border);

        const int listX = 4, listY = 35, listW = 232, rowH = 16;
        const bool hasScroll = (gProjCount > kLoadVisibleRows);
        const int contentW = hasScroll ? (listW - 5) : listW;

        for (int r = 0; r < kLoadVisibleRows; ++r) {
            int idx = gLoadScroll + r;
            if (idx >= gProjCount) break;
            const int ry = listY + r * rowH;
            const bool sel = (idx == gLoadCursor);
            const bool armedDel = (idx == gDeleteArmedIdx);
            const bool isCur = (strcmp(gProjList[idx], state.projectName) == 0);

            if (armedDel) {
                canvas.fillRect(listX, ry, contentW, rowH - 1, pal.coral);
            } else if (sel) {
                canvas.fillRect(listX, ry, contentW, rowH - 1, pal.card);
                canvas.fillRect(listX, ry, 2, rowH - 1, pal.cyan);
            }

            char rowLbl[32];
            snprintf(rowLbl, sizeof(rowLbl), "%s%s.pnd", isCur ? "* " : "  ", gProjList[idx]);
            canvas.setTextColor(armedDel ? pal.bg : (sel ? pal.text : pal.muted));
            canvas.drawString(rowLbl, listX + 6, ry + 4);

            if (sel) {
                canvas.setTextColor(armedDel ? pal.bg : pal.amber);
                canvas.setTextDatum(top_right);
                canvas.drawString(armedDel ? "DEL?" : ">", listX + contentW - 5, ry + 4);
                canvas.setTextDatum(top_left);
            }
        }

        if (hasScroll) {
            int sbX = listX + listW - 2;
            int sbH = kLoadVisibleRows * rowH - 1;
            canvas.drawFastVLine(sbX, listY, sbH, pal.border);
            int thumbH = (sbH * kLoadVisibleRows) / gProjCount;
            if (thumbH < 8) thumbH = 8;
            int maxTop = gProjCount - kLoadVisibleRows;
            int thumbY = listY + ((sbH - thumbH) * gLoadScroll) / (maxTop > 0 ? maxTop : 1);
            canvas.fillRect(sbX - 1, thumbY, 2, thumbH, pal.cyan);
        }
    } else if (gMode == MENU_MODE_MIDI) {
        canvas.fillRect(4, 20, 2, 10, pal.mint);
        canvas.setTextColor(pal.text);
        canvas.drawString("MIDI SETUP", 10, 21);
        canvas.setTextColor(pal.muted);
        canvas.setTextDatum(top_right);
        canvas.drawString("G1/G2  ESC:Bk", SCREEN_W - 6, 21);
        canvas.setTextDatum(top_left);
        canvas.drawFastHLine(4, 32, SCREEN_W - 8, pal.border);

        MenuContext ctx = {const_cast<DawState*>(&state), nullptr};
        ui::drawMenuList(canvas, pal, 4, 34, 232, 65,
                         kMidiItems, kMidiCount, gMidiMenu, &ctx, pal.mint, 16);

        // Live MIDI Activity & Last-Message Monitor footer (y = 102..118)
        canvas.drawFastHLine(4, 102, SCREEN_W - 8, pal.border);
        const uint32_t now = platform::nowMs();
        const bool rxOn = (state.midi.lastRxMs != 0 && (now - state.midi.lastRxMs) < 150U);
        const bool txOn = (state.midi.lastTxMs != 0 && (now - state.midi.lastTxMs) < 150U);

        canvas.fillRect(6, 109, 4, 4, rxOn ? pal.mint : pal.border);
        canvas.setTextColor(rxOn ? pal.mint : pal.muted);
        canvas.drawString("RX", 13, 107);

        canvas.fillRect(32, 109, 4, 4, txOn ? pal.amber : pal.border);
        canvas.setTextColor(txOn ? pal.amber : pal.muted);
        canvas.drawString("TX", 39, 107);

        canvas.setTextColor((rxOn || txOn) ? pal.text : pal.muted);
        canvas.setTextDatum(top_right);
        canvas.drawString(state.midi.lastMsg, SCREEN_W - 6, 107);
        canvas.setTextDatum(top_left);
        return;
    } else if (gMode == MENU_MODE_MIDI_TRACKS) {
        canvas.fillRect(4, 20, 2, 10, trackColor(pal, gMidiEditTrack));
        canvas.setTextColor(pal.text);
        canvas.drawString("TRACK MIDI OUT", 10, 21);
        canvas.setTextColor(pal.muted);
        canvas.setTextDatum(top_right);
        canvas.drawString("1-4:Trk ESC:Bk", SCREEN_W - 6, 21);
        canvas.setTextDatum(top_left);
        canvas.drawFastHLine(4, 32, SCREEN_W - 8, pal.border);

        MenuContext ctx = {const_cast<DawState*>(&state), nullptr};
        ui::drawMenuList(canvas, pal, 4, 34, 232, 65,
                         kMidiTrackItems, kMidiTrackCount, gMidiTrackMenu, &ctx,
                         trackColor(pal, gMidiEditTrack), 16);

        // Compact 4-track routing overview footer (I=INT, E=EXT, B=BOTH + Channel + S=serial, U=USB)
        canvas.drawFastHLine(4, 102, SCREEN_W - 8, pal.border);
        static const char ROUTE_CH[ROUTE_COUNT] = {'I', 'E', 'B'};
        for (uint8_t t = 0; t < NUM_TRACKS; ++t) {
            int fx = 4 + t * 59;
            TrackOutRoute rt = state.midi.trackRoute[t];
            uint8_t ch = static_cast<uint8_t>((state.midi.trackOutCh[t] & 0x0FU) + 1U);
            uint16_t col = (t == gMidiEditTrack) ? pal.text
                         : (rt == ROUTE_EXT ? pal.amber
                         : (rt == ROUTE_BOTH ? pal.mint : pal.muted));
            static const char* const PORT_TAG[4] = {"", "S", "U", "SU"};
            char cell[16];
            snprintf(cell, sizeof(cell), "%u%c C%u%s", t + 1U, ROUTE_CH[rt], ch,
                     (rt == ROUTE_INT) ? "" : PORT_TAG[state.midi.trackPorts[t] & 0x03U]);
            canvas.setTextColor(col);
            canvas.drawString(cell, fx, 107);
        }
        return;
    } else {
        // Main scrollable Settings & File Menu (y = 20..97)
        MenuContext ctx = {const_cast<DawState*>(&state), nullptr};
        ui::drawMenuList(canvas, pal, 4, 20, 232, 78,
                         kMenuItems, kMenuCount, gMainMenu, &ctx, pal.cyan, 15);
    }

    // Minimal frameless System Diagnostics footer (separated by 1 px hairline)
    canvas.drawFastHLine(4, 102, SCREEN_W - 8, pal.border);
    char sys[56];
    snprintf(sys, sizeof(sys), "DSP:%lu%% X:%lu RAM:%luK SD:%s",
             static_cast<unsigned long>(tel.blockUs ? tel.renderUs * 100U / tel.blockUs : 0U),
             static_cast<unsigned long>(tel.dropouts),
             static_cast<unsigned long>(platform::freeHeapBytes() / 1024U),
             storage::isSdReady() ? "OK" : "--");
    canvas.setTextColor(storage::isSdReady() ? pal.muted : pal.amber);
    canvas.drawString(sys, 6, 108);

    char pTag[12];
    snprintf(pTag, sizeof(pTag), "%.8s", state.projectName);
    canvas.setTextColor(pal.cyan);
    canvas.setTextDatum(top_right);
    canvas.drawString(pTag, 234, 108);
    canvas.setTextDatum(top_left);
}

} // namespace views
} // namespace pond
