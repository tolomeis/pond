#pragma once

/**
 * @file status_led.h
 * @brief Drives the Cardputer's RGB LED from the music (mode chosen in MENU -> LED).
 */

#include "daw_types.h"

namespace pond {

struct LedColor { uint8_t r, g, b; };

/** @brief Color for the current mode. Pure function, so it can be checked without the hardware. */
LedColor statusLedColor(const DawState& state, const AudioTelemetry& tel);

/** @brief Refreshes the LED when its color changed, at most 50 times a second. Call from the UI loop. */
void updateStatusLed(const DawState& state, const AudioTelemetry& tel);

} // namespace pond
