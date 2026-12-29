/**
 * @file input_manager.cpp
 * @brief Core 1 TCA8418 keyboard polling, `InputFrame` builder, global shortcuts, and view dispatch.
 */

#include "input_manager.h"
#include "daw_actions.h"
#include "input_frame.h"
#include "native_engines.h"
#include "platform_hal.h"
#include "view_registry.h"

#include <stdio.h>
#include <string.h>

namespace pond {

void InputManager::begin() {
    memset(_prevCharDown, 0, sizeof(_prevCharDown));
    platform::initInput();
}

void InputManager::update(DawState& state, AudioEngine& audio) {
    platform::RawInputState raw;
    platform::pollInput(raw);
    actions::syncPlayingPattern(state, audio);
    actions::tickMotionRec(state, audio);
    if (audio.takeFxLowRam()) actions::showToast(state, "NOT ENOUGH RAM FOR FX", 1500);
    if (audio.takeSoundLowRam()) actions::showToast(state, "NOT ENOUGH RAM FOR SOUND", 1500);
    if (native::takeLowRam()) actions::showToast(state, "NOT ENOUGH RAM FOR ADDIT", 1500);

    // Hardware G0 button (top-left of Cardputer) toggles Play / Stop explicitly from telemetry
    if (raw.transportBtnPressed) {
        bool wantPlay = !audio.telemetry().playing;
        audio.setTransport(wantPlay);
        actions::showToast(state, wantPlay ? "PLAY" : "STOPPED", 800);
    }

    auto rising = [](bool cur, bool& prev) -> bool {
        bool edge = cur && !prev;
        prev = cur;
        return edge;
    };

    // Assemble stack-only InputFrame snapshot for this tick
    InputFrame in;
    in.tab       = rising(raw.tab, _prevTab);
    in.space     = rising(raw.space, _prevSpace);
    in.enter     = rising(raw.enter, _prevEnter);
    in.backspace = rising(raw.backspace, _prevBs);
    in.del       = rising(raw.del, _prevDel);
    in.esc       = rising(raw.esc, _prevEsc);
    in.left      = rising(raw.left, _prevLeft);
    in.right     = rising(raw.right, _prevRight);
    in.up        = rising(raw.up, _prevUp);
    in.down      = rising(raw.down, _prevDown);
    in.f1        = rising(raw.f1, _prevF1);
    in.f2        = rising(raw.f2, _prevF2);
    in.f3        = rising(raw.f3, _prevF3);
    in.f4        = rising(raw.f4, _prevF4);
    in.f11       = rising(raw.f11, _prevF11);
    in.f12       = rising(raw.f12, _prevF12);

    in.shift = raw.shift;
    in.fn    = raw.fn;
    in.ctrl  = raw.ctrl;
    in.alt   = raw.alt;
    in.noMod = (!raw.fn && !raw.ctrl && !raw.alt);

    in.curDown  = raw.charDown;
    in.prevDown = _prevCharDown;

    in.navLeft  = in.left  || in.plainPressed(',');
    in.navRight = in.right || in.plainPressed('/');
    in.navUp    = in.up    || in.plainPressed(';');
    in.navDown  = in.down  || in.plainPressed('.');

    // Held Left/Right auto-repeats into `adjust`
    const bool leftHeld  = raw.left  || (in.noMod && in.keyDown(','));
    const bool rightHeld = raw.right || (in.noMod && in.keyDown('/'));
    const int8_t dir = static_cast<int8_t>((rightHeld ? 1 : 0) - (leftHeld ? 1 : 0));
    const uint32_t nowMs = platform::nowMs();
    if (dir != _heldDir) {
        _heldDir = dir;
        _nextRepeatMs = nowMs + 350;
        in.adjust = dir;
    } else if (dir != 0 && static_cast<int32_t>(nowMs - _nextRepeatMs) >= 0) {
        _nextRepeatMs = nowMs + 60;
        in.adjust = dir;
    }

    // When a view is actively capturing typed text (e.g. MENU Save-As filename),
    // bypass all global hotkeys (`Tab`, `Space`, `Esc`, `-`, `=`, `` ` ``) and route straight to the view.
    if (state.textInputActive) {
        const ViewDef& vdef = getViewDef(state.view);
        if (vdef.onInput) {
            vdef.onInput(state, audio, in);
        }
        actions::commitPatternIfDirty(state, audio);
        memcpy(_prevCharDown, raw.charDown, sizeof(_prevCharDown));
        return;
    }

    // Context Help Overlay toggle with ` (backtick)
    if (!in.fn && in.keyPressed('`')) {
        state.showHelp = !state.showHelp;
        state.dirty = true;
        memcpy(_prevCharDown, raw.charDown, sizeof(_prevCharDown));
        return;
    }

    // While help overlay is open, swallow normal DAW keys; any confirm/nav key closes it
    if (state.showHelp) {
        if (in.esc || in.tab || in.enter || in.space) {
            state.showHelp = false;
            state.dirty = true;
        }
        memcpy(_prevCharDown, raw.charDown, sizeof(_prevCharDown));
        return;
    }

    // =========================================================================
    // GLOBAL CONTROLS (active across all views)
    // =========================================================================

    // Tab / Shift+Tab: next / previous view. Ctrl+1..7: straight to a view
    int newView = -1;
    if (in.tab) newView = (state.view + (in.shift ? VIEW_COUNT - 1 : 1)) % VIEW_COUNT;
    if (in.ctrl && !in.fn && !in.alt) {
        for (int v = 0; v < VIEW_COUNT; ++v) if (in.keyPressed(static_cast<char>('1' + v))) newView = v;
    }
    if (newView >= 0 && newView != state.view) {
        actions::releaseAllNotes(state, audio);
        state.view = static_cast<ViewMode>(newView);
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
    // Ctrl+Up / Ctrl+Down: the pages above and below in this view
    const bool pageUp = in.ctrl && (in.up || in.keyPressed(';'));
    const bool pageDown = in.ctrl && (in.down || in.keyPressed('.'));
    const ViewPage* page = activeSubPage(state);
    if (pageUp || pageDown) {
        actions::releaseAllNotes(state, audio);
        changePage(state, pageDown ? +1 : -1);
    } else if (page) {
        page->onInput(state, audio, in);
    } else {
        getViewDef(state.view).onInput(state, audio, in);
    }

    // Publish any pattern edits atomically to Core 0 via double-buffered swap
    actions::commitPatternIfDirty(state, audio);

    // Save current ASCII key bitmap for the next tick's rising-edge comparison
    memcpy(_prevCharDown, raw.charDown, sizeof(_prevCharDown));
}

} // namespace pond
