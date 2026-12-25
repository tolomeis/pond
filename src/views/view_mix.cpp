/**
 * @file view_mix.cpp
 * @brief `VIEW_MIX`: 4-channel vertical mixer (volume faders, live activity bars, mute, solo).
 */

#include "view_registry.h"
#include "daw_actions.h"
#include "ui_widgets.h"

#include <stdio.h>

namespace pond {
namespace views {

void mixOnInput(DawState& state, AudioEngine& audio, const InputFrame& in) {
    if (in.navLeft) {
        state.mixTrack = (state.mixTrack + NUM_TRACKS - 1) % NUM_TRACKS;
        state.dirty = true;
    }
    if (in.navRight) {
        state.mixTrack = (state.mixTrack + 1) % NUM_TRACKS;
        state.dirty = true;
    }
    if (in.navUp) {
        float& v = state.tracks[state.mixTrack].volume;
        v = (v + 0.05f > 1.0f) ? 1.0f : (v + 0.05f);
        audio.setTrackVolume(state.mixTrack, v);
        char msg[24];
        snprintf(msg, sizeof(msg), "T%u VOL %d%%", state.mixTrack + 1,
                 static_cast<int>(v * 100.0f + 0.5f));
        actions::showToast(state, msg);
    }
    if (in.navDown) {
        float& v = state.tracks[state.mixTrack].volume;
        v = (v - 0.05f < 0.0f) ? 0.0f : (v - 0.05f);
        audio.setTrackVolume(state.mixTrack, v);
        char msg[24];
        snprintf(msg, sizeof(msg), "T%u VOL %d%%", state.mixTrack + 1,
                 static_cast<int>(v * 100.0f + 0.5f));
        actions::showToast(state, msg);
    }

    if (!in.noMod) return;

    // 1..4 toggle mute on tracks T1..T4 directly
    for (int t = 0; t < NUM_TRACKS; ++t) {
        if (in.keyPressed(static_cast<char>('1' + t))) {
            state.tracks[t].muted = !state.tracks[t].muted;
            audio.setTrackMute(t, state.tracks[t].muted);
            char msg[24];
            snprintf(msg, sizeof(msg), "T%d %s", t + 1, state.tracks[t].muted ? "MUTED" : "ON");
            actions::showToast(state, msg, 750);
        }
    }

    // Solo toggle on selected mix track
    if (in.keyPressed('s')) {
        bool othersMuted = true;
        for (int t = 0; t < NUM_TRACKS; ++t) {
            if (t != state.mixTrack && !state.tracks[t].muted) othersMuted = false;
        }
        for (int t = 0; t < NUM_TRACKS; ++t) {
            bool m = othersMuted ? false : (t != state.mixTrack);
            state.tracks[t].muted = m;
            audio.setTrackMute(t, m);
        }
        actions::showToast(state, othersMuted ? "SOLO OFF" : "SOLO ACTIVE", 800);
    }

    if (in.keyPressed('o')) actions::toggleSyncMode(state, audio);
    if (in.keyPressed('[')) actions::adjustSwing(state, audio, -2);
    if (in.keyPressed(']')) actions::adjustSwing(state, audio, +2);
}

void mixOnDraw(PondCanvas& canvas, const UiPalette& pal,
               const DawState& state, const AudioTelemetry& tel) {
    int stripW = 55, gap = 4, startX = 4;

    for (int t = 0; t < NUM_TRACKS; ++t) {
        int sx = startX + t * (stripW + gap);
        int sy = 20, sh = 98;
        bool muted = state.tracks[t].muted;
        bool sel = (t == state.mixTrack);
        uint16_t col = trackColor(pal, t);

        ui::drawCard(canvas, pal, sx, sy, stripW, sh,
                     sel ? pal.text : (muted ? pal.border : col), 4);

        canvas.setTextColor(muted ? pal.muted : col);
        canvas.drawString(TRACK_FULL_NAMES[t], sx + 5, sy + 5);

        // Vertical Volume Fader + Live per-track trigger pulse bar
        int fy = sy + 18, fh = 55;
        ui::drawVerticalFader(canvas, pal, sx + 12, fy, 11, fh,
                              state.tracks[t].volume, muted ? pal.border : col);
        ui::drawVerticalFader(canvas, pal, sx + 30, fy, 8, fh,
                              static_cast<float>(tel.trackPulse[t]) / 255.0f, pal.mint);

        // Mute / volume % badge at bottom of strip
        char mLbl[10];
        snprintf(mLbl, sizeof(mLbl), muted ? "[%d]MUT" : "[%d]%2d%%",
                 t + 1, static_cast<int>(state.tracks[t].volume * 99.0f));
        ui::drawBadge(canvas, pal, sx + 6, sy + sh - 18, stripW - 12, 13,
                      muted ? pal.coral : pal.bg, muted ? pal.bg : pal.text, mLbl, 2);
    }
}

} // namespace views
} // namespace pond
