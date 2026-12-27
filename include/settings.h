#pragma once

/**
 * @file settings.h
 * @brief Pond's own settings (display, LED, volume, MIDI, user name), kept apart from songs.
 *
 * They live in the Cardputer's internal flash, so no SD card is needed. Flash writes stall both
 * cores for a moment: changes are saved a little later, and only while nothing is sounding.
 */

#include "daw_types.h"

namespace pond {
namespace settings {

/** @brief Restores saved settings into `state`. Call at boot, before anything reads them. */
void load(DawState& state);

/** @brief Saves changed settings when it is safe to. Call from the UI loop. */
void update(const DawState& state, const AudioTelemetry& tel);

} // namespace settings
} // namespace pond
