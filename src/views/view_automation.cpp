/**
 * @file view_automation.cpp
 * @brief `AUTO`, the page below SYNTH: the knob movements of a pattern, one lane per knob and one bar per step.
 */

#include "view_registry.h"
#include "daw_actions.h"
#include "ui_widgets.h"

#include <stdio.h>
#include <string.h>

namespace pond {
namespace views {

namespace {

/** @brief Pattern on screen: the one playing while following, else the one being edited. */
uint8_t shownPattern(const DawState& state, bool playing) {
    return (state.autoLive && playing) ? state.currentPlayPattern : state.currentEditPattern;
}

/** @brief Stays on the pattern on screen, so that it can't change under the user's hands. */
void holdPattern(DawState& state, uint8_t pattern) {
    state.currentEditPattern = pattern;
    state.autoLive = false;
    state.dirty = true;
}

bool isUsed(const Pattern& pat, uint8_t track, uint8_t param) {
    for (const MotionLane& lane : pat.motion) if (lane.track == track && lane.param == param) return true;
    return false;
}

/** @brief The next knob in direction `dir` that can still get a lane, starting with `from` itself if `dir` is 0. */
uint8_t findKnob(const DawState& state, const Pattern& pat, uint8_t from, int dir) {
    int id = from;
    for (int i = 0; i < TRACK_PARAM_COUNT; ++i) {
        if (dir != 0 || i > 0) id = (id + (dir < 0 ? -1 : 1) + TRACK_PARAM_COUNT) % TRACK_PARAM_COUNT;
        const uint8_t param = static_cast<uint8_t>(id);
        if (actions::canAutomate(state, state.activeTrack, param) && !isUsed(pat, state.activeTrack, param)) return param;
    }
    return P_NONE;
}

uint8_t knobAsStep(const DawState& state, const MotionLane& lane) {
    return static_cast<uint8_t>(state.tracks[lane.track].p[lane.param] * MOTION_SCALE + 0.5f);
}

void laneName(const DawState& state, uint8_t track, uint8_t param, char* out, size_t len) {
    snprintf(out, len, "T%u %s", track + 1U, engineParamName(state.tracks[track].engine, param));
}

} // namespace

void automationOnInput(DawState& state, AudioEngine& audio, const InputFrame& in) {
    if (in.navUp && state.autoRow == 0) {
        changePage(state, -1);
        return;
    }
    if (in.navUp) --state.autoRow;
    if (in.navDown && state.autoRow < MAX_MOTION_LANES) ++state.autoRow;
    if (in.navUp || in.navDown) state.dirty = true;

    const bool playing = audio.telemetry().playing;
    const uint8_t pattern = shownPattern(state, playing);
    int digit = -1;
    for (int i = 0; i <= 9; ++i) if (in.plainPressed(static_cast<char>('0' + i))) digit = i;

    if (state.autoRow == 0) { // Pattern: LIVE, then P1 to P8
        if (in.navLeft || in.navRight) {
            const int now = state.autoLive ? 0 : state.currentEditPattern + 1;
            const int next = (now + (in.navRight ? 1 : NUM_PATTERNS)) % (NUM_PATTERNS + 1);
            if (next > 0) holdPattern(state, static_cast<uint8_t>(next - 1));
            state.autoLive = (next == 0);
            state.dirty = true;
        }
        if (digit >= 1 && digit <= NUM_PATTERNS) holdPattern(state, static_cast<uint8_t>(digit - 1));
        return;
    }

    const uint8_t slot = static_cast<uint8_t>(state.autoRow - 1);
    const MotionLane& lane = state.editBank.slots[pattern].motion[slot];

    if (!lane.used()) {
        const int dir = (in.navRight ? 1 : 0) - (in.navLeft ? 1 : 0);
        const uint8_t knob = findKnob(state, state.editBank.slots[pattern], state.autoKnob, dir);
        if (dir != 0 && knob != P_NONE) {
            state.autoKnob = knob;
            state.dirty = true;
        }
        if (in.enter && knob != P_NONE) {
            holdPattern(state, pattern);
            state.autoStep = 0;
            actions::addMotion(state, audio, pattern, slot, state.activeTrack, knob);
        }
        return;
    }

    if (in.del) {
        holdPattern(state, pattern);
        actions::removeMotion(state, pattern, slot);
        actions::showToast(state, "LANE REMOVED", 900);
        return;
    }

    if (in.adjust) {
        holdPattern(state, pattern);
        state.autoStep = static_cast<uint8_t>((state.autoStep + NUM_STEPS + in.adjust) % NUM_STEPS);
    }

    const uint8_t old = lane.val[state.autoStep];
    int val = -1;
    if (in.enter) val = (old == MOTION_EMPTY) ? knobAsStep(state, lane) : MOTION_EMPTY;
    if (in.backspace) val = MOTION_EMPTY;
    if (digit >= 0) val = static_cast<int>(static_cast<float>(digit) * MOTION_SCALE / 9.0f + 0.5f); // 0 = empty, 9 = full
    const int nudge = (in.plainPressed(']') ? 1 : 0) - (in.plainPressed('[') ? 1 : 0);
    if (nudge) {
        const float from = ((old == MOTION_EMPTY) ? knobAsStep(state, lane) : old) * 100.0f / MOTION_SCALE;
        int percent = static_cast<int>(from + 0.5f) + nudge * (in.shift ? 1 : 5);
        percent = (percent < 0) ? 0 : (percent > 100 ? 100 : percent);
        val = static_cast<int>(static_cast<float>(percent) * MOTION_SCALE / 100.0f + 0.5f);
    }
    if (val < 0) return;
    holdPattern(state, pattern);
    actions::setMotionStep(state, pattern, slot, state.autoStep, static_cast<uint8_t>(val));
    if (digit >= 0) state.autoStep = static_cast<uint8_t>((state.autoStep + 1) % NUM_STEPS); // Type a curve
}

void automationOnDraw(PondCanvas& canvas, const UiPalette& pal, const DawState& state, const AudioTelemetry& tel) {
    const uint8_t pattern = shownPattern(state, tel.playing);
    const Pattern& pat = state.editBank.slots[pattern];
    const int playStep = (tel.playing && state.currentPlayPattern == pattern) ? telemetryStep(tel) : -1;
    char buf[40];

    // Row 1: pattern, and what is under the cursor
    if (state.autoRow == 0) canvas.fillRect(1, 20, 2, 8, pal.text);
    snprintf(buf, sizeof(buf), state.autoLive ? "< LIVE P%u >" : "< P%u >", pattern + 1U);
    canvas.setTextColor(state.autoLive ? pal.mint : pal.text);
    canvas.drawString(buf, 6, 20);
    canvas.drawFastHLine(4, 31, SCREEN_W - 8, pal.border);

    // Left: the four lanes, each with a small picture of its curve
    constexpr int LIST_Y = 36, LIST_DY = 21;
    for (int i = 0; i < MAX_MOTION_LANES; ++i) {
        const MotionLane& lane = pat.motion[i];
        const int y = LIST_Y + i * LIST_DY;
        const bool sel = (state.autoRow == i + 1);
        if (sel) {
            canvas.fillRect(4, y - 2, 58, 20, pal.card);
            canvas.fillRect(1, y - 2, 2, 20, pal.text);
        }
        if (!lane.used()) {
            canvas.setTextColor(sel ? pal.text : pal.border);
            canvas.drawString("+", 7, y + 4);
            continue;
        }
        const uint16_t col = trackColor(pal, lane.track);
        laneName(state, lane.track, lane.param, buf, sizeof(buf));
        canvas.setTextColor(sel ? pal.text : col);
        canvas.drawString(buf, 7, y);
        for (int s = 0; s < NUM_STEPS; ++s) {
            if (lane.val[s] == MOTION_EMPTY) continue;
            const int h = 1 + lane.val[s] * 6 / static_cast<int>(MOTION_SCALE);
            canvas.fillRect(7 + s * 3, y + 16 - h, 2, h, col);
        }
    }

    // Right: the selected lane in full. On the pattern row, the first one there is
    int slot = state.autoRow - 1;
    if (slot < 0) {
        slot = 0;
        while (slot < MAX_MOTION_LANES - 1 && !pat.motion[slot].used()) ++slot;
    }
    const MotionLane& lane = pat.motion[slot];
    constexpr int GRAPH_X = 68, GRAPH_Y = 36, GRAPH_H = 79;

    if (!lane.used()) {
        if (state.autoRow == 0) {
            canvas.setTextColor(pal.muted);
            canvas.drawString("No automation in", 84, 58);
            canvas.drawString("this pattern", 84, 70);
            return;
        }
        const uint8_t knob = findKnob(state, pat, state.autoKnob, 0);
        canvas.setTextColor(pal.muted);
        canvas.drawString("Automate", 84, 48);
        canvas.drawString("ENT:Add  Fn+1-4:Track", 84, 88);
        if (knob == P_NONE) return;
        char name[16];
        laneName(state, state.activeTrack, knob, name, sizeof(name));
        snprintf(buf, sizeof(buf), "< %s >", name);
        canvas.setTextColor(trackColor(pal, state.activeTrack));
        canvas.drawString(buf, 84, 64);
        return;
    }

    const uint16_t col = trackColor(pal, lane.track);
    const uint8_t engine = state.tracks[lane.track].engine;
    const bool editing = state.autoRow > 0;
    const int at = editing ? state.autoStep : playStep;
    if (at >= 0) {
        char val[12] = "--";
        if (lane.val[at] != MOTION_EMPTY) {
            formatEngineParam(engine, lane.param, lane.val[at] / static_cast<float>(MOTION_SCALE), val, sizeof(val));
        }
        snprintf(buf, sizeof(buf), "STEP %d  %s", at + 1, val);
        canvas.setTextDatum(top_right);
        canvas.setTextColor(editing ? pal.text : pal.muted);
        canvas.drawString(buf, SCREEN_W - 6, 20);
        canvas.setTextDatum(top_left);
    }

    const int bottom = GRAPH_Y + GRAPH_H;
    const int knobY = bottom - 2 - knobAsStep(state, lane) * (GRAPH_H - 4) / static_cast<int>(MOTION_SCALE);
    for (int s = 0; s < NUM_STEPS; ++s) {
        const int x = GRAPH_X + s * 10 + (s / 4) * 2; // A little air between beats
        const bool here = editing && s == state.autoStep;
        if (here) canvas.fillRect(x - 1, GRAPH_Y - 2, 10, GRAPH_H + 2, pal.card);
        canvas.drawFastHLine(x, bottom, 8, pal.border);
        if (lane.val[s] == MOTION_EMPTY) {
            canvas.fillRect(x, knobY, 8, 1, here ? pal.text : pal.muted); // The knob's own position
        } else {
            const int h = 2 + lane.val[s] * (GRAPH_H - 4) / static_cast<int>(MOTION_SCALE);
            canvas.fillRect(x, bottom - h, 8, h, col);
            if (here || s == playStep) canvas.fillRect(x, bottom - h, 8, 2, pal.text);
        }
        if (s == playStep) canvas.fillRect(x, bottom, 8, 2, pal.mint);
    }
}

} // namespace views
} // namespace pond
