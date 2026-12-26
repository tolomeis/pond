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

    if (in.keyPressed('[')) actions::adjustSwing(state, audio, -2);
    if (in.keyPressed(']')) actions::adjustSwing(state, audio, +2);
}

void mixOnDraw(PondCanvas& canvas, const UiPalette& pal,
               const DawState& state, const AudioTelemetry& tel) {
    // Open OP-1 4-channel mixer: flat strips separated by thin vertical hairlines (no loud boxes)
    const int colW = SCREEN_W / NUM_TRACKS; // 60 px per channel

    for (int t = 0; t < NUM_TRACKS; ++t) {
        int sx = t * colW;
        bool muted = state.tracks[t].muted;
        bool sel = (t == state.mixTrack);
        uint16_t col = trackColor(pal, t);

        if (t > 0) {
            canvas.drawFastVLine(sx, 22, 94, pal.border);
        }

        // Sleek top indicator bar: bright & full-width on selected channel, muted thin bar otherwise
        if (sel) {
            canvas.fillRect(sx + 6, 20, colW - 12, 2, muted ? pal.muted : col);
        } else {
            canvas.drawFastHLine(sx + 14, 20, colW - 28, muted ? pal.border : col);
        }

        // Centered track label
        canvas.setTextDatum(top_center);
        canvas.setTextColor(muted ? pal.muted : (sel ? pal.text : col));
        canvas.drawString(TRACK_FULL_NAMES[t], sx + colW / 2, 26);

        // Tall OP-1 vertical fader + slim live activity meter beside it
        int fy = 38, fh = 64;
        ui::drawVerticalFader(canvas, pal, sx + 17, fy, 11, fh,
                              state.tracks[t].volume, muted ? pal.border : col);
        ui::drawVerticalFader(canvas, pal, sx + 36, fy, 5, fh,
                              static_cast<float>(tel.trackPulse[t]) / 255.0f, pal.mint);

        // Crisp numeric volume / MUTE readout at bottom (no box/brackets)
        char mLbl[10];
        if (muted) {
            snprintf(mLbl, sizeof(mLbl), "MUTE");
            canvas.setTextColor(pal.coral);
        } else {
            snprintf(mLbl, sizeof(mLbl), "%d%%",
                     static_cast<int>(state.tracks[t].volume * 100.0f + 0.5f));
            canvas.setTextColor(sel ? pal.text : pal.muted);
        }
        canvas.drawString(mLbl, sx + colW / 2, 108);
        canvas.setTextDatum(top_left);
    }
}

} // namespace views
} // namespace pond
