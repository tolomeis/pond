#pragma once

/**
 * @file pattern_picker.h
 * @brief The `< LIVE P1 >` line on top of the pages that edit a pattern: SEQ, DRUM and AUTO.
 *
 * All of them show `DawState::currentEditPattern`. With LIVE on (`followPlaying`), that one follows the
 * pattern that is playing, see `actions::syncPlayingPattern()`. The first edit turns LIVE off, so the
 * pattern can't change under the user's hands.
 */

#include "daw_types.h"
#include "input_frame.h"
#include "pond_canvas.h"
#include "ui_theme.h"

namespace pond {
namespace views {

/** @brief Call before editing the pattern on screen: stay on it from now on. */
void stopFollowing(DawState& state);

/** @brief Keys while the cursor is on the picker: left/right goes through LIVE, P1 to P8. Digits jump to a pattern. */
void pickPattern(DawState& state, const InputFrame& in);

/** @brief Draws the picker in the page's top left corner. */
void drawPatternPicker(PondCanvas& canvas, const UiPalette& pal, const DawState& state, bool focused);

/** @brief Step to mark as playing on the pattern on screen, or -1 if another pattern is playing, or none. */
int playingStep(const DawState& state, const AudioTelemetry& tel);

} // namespace views
} // namespace pond
