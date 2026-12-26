/**
 * @file view_menu.cpp
 * @brief `VIEW_MENU`: General Settings, SD Card Project Save/Load browser, and System Diagnostics.
 *
 * Uses Pond's zero-heap `ui::drawMenuList()` / `ui::handleMenuInput()` widget for the main
 * settings menu, plus two lightweight inline overlays:
 *   - `MENU_MODE_SAVE_NAME`: Full QWERTY filename entry (sets `state.textInputActive = true`)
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
    MENU_MODE_LOAD_LIST
};

struct MenuContext {
    DawState* state;
    AudioEngine* audio;
};

// File-scoped UI state (zero heap allocation, lives cleanly on Core 1)
MenuMode gMode = MENU_MODE_MAIN;
ui::MenuState gMainMenu = {0, 0};

// Save-As filename editor state
char gNameBuf[storage::MAX_PROJ_NAME] = {0};
size_t gNameLen = 0;

// Load browser file list state
char gProjList[storage::MAX_PROJ_LIST][storage::MAX_PROJ_NAME];
int gProjCount = 0;
int gLoadCursor = 0;
int gLoadScroll = 0;
int gDeleteArmedIdx = -1;

// Helper to push an entire newly reset/demo DawState to Core 0
void pushFullStateToAudio(DawState& state, AudioEngine& audio) {
    actions::releaseAllNotes(state, audio);
    state.liveRec = false;
    audio.stopTransport();
    audio.allNotesOff();

    audio.setBpm(state.bpm);
    audio.setSwing(state.swingPct);
    audio.setLoopSingle(state.loopSinglePattern);
    audio.setQueuedPattern(static_cast<int8_t>(state.currentPlayPattern));

    state.patternDirty = true;
    actions::commitPatternIfDirty(state, audio);

    for (uint8_t t = 0; t < NUM_TRACKS; ++t) {
        if (t < NUM_MELODIC_TRACKS) {
            audio.setTrackPatch(t, state.tracks[t].engine, state.tracks[t].patchIdx);
        }
        audio.setTrackVolume(t, state.tracks[t].volume);
        audio.setTrackMute(t, state.tracks[t].muted);
    }
}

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
    gMode = MENU_MODE_SAVE_NAME;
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

void onNewBlankSong(void* rawCtx) {
    auto* ctx = static_cast<MenuContext*>(rawCtx);
    DawState& st = *ctx->state;
    for (uint8_t p = 0; p < NUM_PATTERNS; ++p) {
        st.editBank.slots[p] = Pattern{};
    }
    st.editBank.slots[0].enabled = true;
    st.currentEditPattern = 0;
    st.currentPlayPattern = 0;
    st.queuedPattern = -1;
    st.loopSinglePattern = false;
    st.bpm = 120;
    st.swingPct = 50;
    for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        resetTrackFilter(st.tracks[t]);
        resetTrackAdsr(st.tracks[t]);
        st.tracks[t].muted = false;
    }
    st.tracks[DRUM_TRACK].muted = false;
    snprintf(st.projectName, sizeof(st.projectName), "untitled");
    pushFullStateToAudio(st, *ctx->audio);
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
    pushFullStateToAudio(st, *ctx->audio);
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
    {"Theme",         ui::MENU_ENUM,   0,   THEME_COUNT - 1, 1, THEME_NAMES, nullptr, getThemeVal, setThemeVal, nullptr},
    {"Swing",         ui::MENU_INT,   50,  75,  2, nullptr,     "%",     getSwingVal,    setSwingVal,    nullptr},
    {"Brightness",    ui::MENU_FLOAT, 20, 100, 10, nullptr,     "%",     getBrightPct,   setBrightPct,   nullptr},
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

void handleSaveNameInput(DawState& state, const InputFrame& in) {
    if (in.esc) {
        gMode = MENU_MODE_MAIN;
        state.textInputActive = false;
        actions::showToast(state, "SAVE CANCELLED", 700);
        return;
    }

    if (in.backspace && gNameLen > 0) {
        gNameBuf[--gNameLen] = '\0';
        state.dirty = true;
    }

    if (in.enter) {
        char clean[storage::MAX_PROJ_NAME];
        if (!storage::sanitizeProjectName(gNameBuf, clean, sizeof(clean))) {
            actions::showToast(state, "ENTER A NAME", 800);
            return;
        }
        bool ok = storage::saveProject(state, clean);
        gMode = MENU_MODE_MAIN;
        state.textInputActive = false;
        if (ok) {
            snprintf(state.projectName, sizeof(state.projectName), "%s", clean);
            char msg[32];
            snprintf(msg, sizeof(msg), "SAVED: %s", clean);
            actions::showToast(state, msg, 1100);
        } else {
            actions::showToast(state, "SD SAVE FAILED", 1200);
        }
        return;
    }

    // Space inserts underscore; plain printable chars [a-z0-9_-] append to filename
    if (in.space && gNameLen + 1 < storage::MAX_PROJ_NAME) {
        gNameBuf[gNameLen++] = '_';
        gNameBuf[gNameLen] = '\0';
        state.dirty = true;
    }

    if (in.noMod) {
        for (int c = 32; c < 127; ++c) {
            if (!in.keyPressed(static_cast<char>(c))) continue;
            char ch = static_cast<char>(c);
            if (in.shift && ch == '-') ch = '_';
            if ((isalnum(static_cast<unsigned char>(ch)) || ch == '-' || ch == '_') &&
                gNameLen + 1 < storage::MAX_PROJ_NAME) {
                gNameBuf[gNameLen++] = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
                gNameBuf[gNameLen] = '\0';
                state.dirty = true;
                break;
            }
        }
    }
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
        const char* target = gProjList[gLoadCursor];
        bool ok = storage::loadProject(state, audio, target);
        gMode = MENU_MODE_MAIN;
        state.modalOpen = false;
        gDeleteArmedIdx = -1;
        if (ok) {
            char msg[32];
            snprintf(msg, sizeof(msg), "LOADED: %s", target);
            actions::showToast(state, msg, 1100);
        } else {
            actions::showToast(state, "LOAD FAILED", 1100);
        }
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

} // namespace

void menuOnInput(DawState& state, AudioEngine& audio, const InputFrame& in) {
    if (gMode == MENU_MODE_SAVE_NAME) {
        handleSaveNameInput(state, in);
        return;
    }
    if (gMode == MENU_MODE_LOAD_LIST) {
        handleLoadListInput(state, audio, in);
        return;
    }

    MenuContext ctx = {&state, &audio};
    if (ui::handleMenuInput(gMainMenu, kMenuItems, kMenuCount, kMainVisibleRows, in, &ctx)) {
        state.dirty = true;
    }
}

void menuOnDraw(PondCanvas& canvas, const UiPalette& pal,
                const DawState& state, const AudioTelemetry& tel) {
    if (gMode == MENU_MODE_SAVE_NAME) {
        canvas.fillRect(6, 22, 2, 10, pal.cyan);
        canvas.setTextColor(pal.text);
        canvas.drawString("SAVE PROJECT", 12, 23);
        canvas.setTextColor(pal.muted);
        canvas.setTextDatum(top_right);
        canvas.drawString("/pond/", SCREEN_W - 8, 23);
        canvas.setTextDatum(top_left);

        // Clean flat filename input field
        canvas.fillRect(8, 42, 224, 22, pal.card);
        canvas.drawFastHLine(8, 63, 224, pal.amber);
        char line[32];
        snprintf(line, sizeof(line), "%s_", gNameBuf);
        canvas.setTextColor(pal.text);
        canvas.drawString(line, 14, 49);
        canvas.setTextColor(pal.muted);
        canvas.setTextDatum(top_right);
        canvas.drawString(".pnd", 226, 49);
        canvas.setTextDatum(top_left);

        canvas.setTextColor(pal.mint);
        canvas.drawString("ENT Save", 10, 76);
        canvas.setTextColor(pal.coral);
        canvas.drawString("ESC Cancel", 80, 76);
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
    } else {
        // Main scrollable Settings & File Menu (y = 20..97)
        MenuContext ctx = {const_cast<DawState*>(&state), nullptr};
        ui::drawMenuList(canvas, pal, 4, 20, 232, 78,
                         kMenuItems, kMenuCount, gMainMenu, &ctx, pal.cyan, 15);
    }

    // Minimal frameless System Diagnostics footer (separated by 1 px hairline)
    canvas.drawFastHLine(4, 102, SCREEN_W - 8, pal.border);
    char sys[56];
    snprintf(sys, sizeof(sys), "DSP:%lu/%luu RAM:%luK SD:%s",
             static_cast<unsigned long>(tel.renderUs),
             static_cast<unsigned long>(tel.blockUs),
             static_cast<unsigned long>(tel.freeHeapBytes / 1024U),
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
