/**
 * @file pattern_picker.cpp
 * @brief The `< LIVE P1 >` line shared by SEQ, DRUM and AUTO.
 */

#include "pattern_picker.h"

#include <stdio.h>

namespace pond {
namespace views {

void stopFollowing(DawState& state) {
    state.followPlaying = false;
    state.dirty = true;
}

void pickPattern(DawState& state, const InputFrame& in) {
    // Choice 0 is LIVE, 1 to 8 are the patterns
    constexpr int CHOICES = NUM_PATTERNS + 1;
    const int current = state.followPlaying ? 0 : state.currentEditPattern + 1;
    int choice = current;
    if (in.navRight) choice = (current + 1) % CHOICES;
    if (in.navLeft) choice = (current + CHOICES - 1) % CHOICES;
    for (int p = 1; p <= NUM_PATTERNS; ++p) {
        if (in.plainPressed(static_cast<char>('0' + p))) choice = p;
    }
    if (choice == current) return;

    state.followPlaying = (choice == 0);
    if (choice > 0) state.currentEditPattern = static_cast<uint8_t>(choice - 1);
    state.dirty = true;
}

void drawPatternPicker(PondCanvas& canvas, const UiPalette& pal, const DawState& state, bool focused) {
    char label[16];
    snprintf(label, sizeof(label), state.followPlaying ? "< LIVE P%u >" : "< P%u >", state.currentEditPattern + 1U);
    if (focused) canvas.fillRect(1, 20, 2, 8, pal.text);
    canvas.setTextColor(state.followPlaying ? pal.mint : (focused ? pal.text : pal.muted));
    canvas.drawString(label, 6, 20);
}

int playingStep(const DawState& state, const AudioTelemetry& tel) {
    return (tel.playing && tel.playingPattern == state.currentEditPattern) ? telemetryStep(tel) : -1;
}

} // namespace views
} // namespace pond
