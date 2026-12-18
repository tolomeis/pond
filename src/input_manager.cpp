/**
 * @file input_manager.cpp
 * @brief Core 1 TCA8418 keyboard polling, `InputFrame` builder, global shortcuts, and view dispatch.
 */

#include "input_manager.h"
#include "adv_keyboard_reader.h"
#include "daw_actions.h"
#include "input_frame.h"
#include "view_registry.h"

#include <M5Cardputer.h>
#include <ctype.h>
#include <memory>
#include <stdio.h>
#include <string.h>

namespace pond {

void InputManager::begin() {
    memset(_prevCharDown, 0, sizeof(_prevCharDown));

    // Inject full-FIFO draining TCA8418 reader on Cardputer ADV (fixes dropped keys & chords)
    if (M5.getBoard() == m5::board_t::board_M5CardputerADV) {
        M5Cardputer.Keyboard.begin(std::make_unique<AdvTcaKeyboardReader>());
    } else {
        M5Cardputer.Keyboard.begin();
    }
}

void InputManager::update(DawState& state, AudioEngine& audio) {
    M5Cardputer.update();
    actions::syncPlayingPattern(state, audio);
    M5Cardputer.Keyboard.updateKeyList();
    M5Cardputer.Keyboard.updateKeysState();

    // Hardware G0 button (top-left of Cardputer) toggles Play / Stop explicitly from telemetry
    if (M5Cardputer.BtnA.wasPressed()) {
        bool wantPlay = !audio.telemetry().playing;
        audio.setTransport(wantPlay);
        actions::showToast(state, wantPlay ? "PLAY" : "STOPPED", 800);
    }

    const auto& ks = M5Cardputer.Keyboard.keysState();

    auto rising = [](bool cur, bool& prev) -> bool {
        bool edge = cur && !prev;
        prev = cur;
        return edge;
    };

    // Build unshifted physical key bitmap from `keyList()` using `value_first` so Shift
    // combos never mutate characters (`[` -> `{`, `2` -> `@`) and non-printables stay filtered out.
    bool curCharDown[128] = {false};
    for (const auto& pt : M5Cardputer.Keyboard.keyList()) {
        bool printable = (pt.y == 0 && pt.x >= 0 && pt.x <= 12) ||
                         (pt.y == 1 && pt.x >= 1 && pt.x <= 13) ||
                         (pt.y == 2 && pt.x >= 2 && pt.x <= 12) ||
                         (pt.y == 3 && pt.x >= 3 && pt.x <= 12);
        if (!printable) continue;
        unsigned char c = static_cast<unsigned char>(
            tolower(static_cast<unsigned char>(M5Cardputer.Keyboard.getKeyValue(pt).value_first))
        );
        if (c < 128) curCharDown[c] = true;
    }

    // Assemble stack-only InputFrame snapshot for this tick
    InputFrame in;
    in.tab       = rising(ks.tab, _prevTab);
    in.space     = rising(ks.space, _prevSpace);
    in.enter     = rising(ks.enter, _prevEnter);
    in.backspace = rising(ks.backspace, _prevBs);
    in.del       = rising(ks.del, _prevDel);
    in.esc       = rising(ks.esc, _prevEsc);
    in.left      = rising(ks.left, _prevLeft);
    in.right     = rising(ks.right, _prevRight);
    in.up        = rising(ks.up, _prevUp);
    in.down      = rising(ks.down, _prevDown);
    in.f1        = rising(ks.f1, _prevF1);
    in.f2        = rising(ks.f2, _prevF2);
    in.f3        = rising(ks.f3, _prevF3);
    in.f4        = rising(ks.f4, _prevF4);
    in.f11       = rising(ks.f11, _prevF11);
    in.f12       = rising(ks.f12, _prevF12);

    in.shift = ks.shift;
    in.fn    = ks.fn;
    in.ctrl  = ks.ctrl;
    in.alt   = ks.alt;
    in.noMod = (!ks.fn && !ks.ctrl && !ks.alt);

    in.curDown  = curCharDown;
    in.prevDown = _prevCharDown;

    in.navLeft  = in.left  || in.plainPressed(',');
    in.navRight = in.right || in.plainPressed('/');
    in.navUp    = in.up    || in.plainPressed(';');
    in.navDown  = in.down  || in.plainPressed('.');

    // When a view is actively capturing typed text (e.g. MENU Save-As filename),
    // bypass all global hotkeys (`Tab`, `Space`, `Esc`, `-`, `=`, `` ` ``) and route straight to the view.
    if (state.textInputActive) {
        const ViewDef& vdef = getViewDef(state.view);
        if (vdef.onInput) {
            vdef.onInput(state, audio, in);
        }
        actions::commitPatternIfDirty(state, audio);
        memcpy(_prevCharDown, curCharDown, sizeof(_prevCharDown));
        return;
    }

    // Context Help Overlay toggle with ` (backtick)
    if (!in.fn && in.keyPressed('`')) {
        state.showHelp = !state.showHelp;
        state.dirty = true;
        memcpy(_prevCharDown, curCharDown, sizeof(_prevCharDown));
        return;
    }

    // While help overlay is open, swallow normal DAW keys; any confirm/nav key closes it
    if (state.showHelp) {
        if (in.esc || in.tab || in.enter || in.space) {
            state.showHelp = false;
            state.dirty = true;
        }
        memcpy(_prevCharDown, curCharDown, sizeof(_prevCharDown));
        return;
    }

    // =========================================================================
    // GLOBAL CONTROLS (active across all views)
    // =========================================================================

    if (in.tab) {
        actions::releaseAllNotes(state, audio);
        state.view = static_cast<ViewMode>((state.view + 1) % VIEW_COUNT);
        char msg[24];
        snprintf(msg, sizeof(msg), "VIEW: %s", getViewDef(state.view).fullName);
        actions::showToast(state, msg, 750);
    }

    if (in.space) {
        bool wantPlay = !audio.telemetry().playing;
        audio.setTransport(wantPlay);
        actions::showToast(state, wantPlay ? "PLAY" : "STOPPED", 750);
    }

    if (in.esc && !(state.view == VIEW_MENU && state.modalOpen)) {
        actions::releaseAllNotes(state, audio);
        state.liveRec = false;
        audio.stopTransport();
        audio.allNotesOff();
        actions::showToast(state, "PANIC: ALL OFF");
    }

    // Fn + 1..4 (F1..F4): Global Track Select (T1..T4)
    auto selectTrack = [&](uint8_t tr) {
        actions::releaseAllNotes(state, audio);
        state.activeTrack = tr;
        if (tr < NUM_MELODIC_TRACKS) state.seqTrack = tr;
        state.mixTrack = tr;
        char msg[24];
        snprintf(msg, sizeof(msg), "ACTIVE: %s", TRACK_FULL_NAMES[tr]);
        actions::showToast(state, msg, 850);
    };
    if (in.f1) selectTrack(0);
    if (in.f2) selectTrack(1);
    if (in.f3) selectTrack(2);
    if (in.f4) selectTrack(DRUM_TRACK);

    // Fn + - / = (F11 / F12): Global BPM -5 / +5
    if (in.f11) actions::adjustBpm(state, audio, -5);
    if (in.f12) actions::adjustBpm(state, audio, +5);

    // Plain - / =: Global Master Volume (-5% / +5%)
    if (in.plainPressed('-')) actions::adjustMasterVol(state, audio, -0.05f);
    if (in.plainPressed('=')) actions::adjustMasterVol(state, audio, +0.05f);

    // =========================================================================
    // ACTIVE VIEW DISPATCH (via Flash-resident `ViewDef` table)
    // =========================================================================
    const ViewDef& vdef = getViewDef(state.view);
    if (vdef.onInput) {
        vdef.onInput(state, audio, in);
    }

    // Publish any pattern edits atomically to Core 0 via double-buffered swap
    actions::commitPatternIfDirty(state, audio);

    // Save current ASCII key bitmap for the next tick's rising-edge comparison
    memcpy(_prevCharDown, curCharDown, sizeof(_prevCharDown));
}

} // namespace pond
