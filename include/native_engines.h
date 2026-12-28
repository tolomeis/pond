#pragma once

/**
 * @file native_engines.h
 * @brief Pond's own sound generators: ANALOG (two detuned oscillators) and ADDITIVE (48 harmonics).
 *
 * Each voice is a single AMY `CUSTOM` oscillator, so AMY still does notes, glide, envelopes and the
 * filter while a voice costs ~0.7 KB (a six-oscillator Juno voice takes ~4 KB).
 *
 * The `analogWave()` and `additiveSpectrum()` functions define the sound and are also what the
 * SYNTH view draws, so the picture always matches what is heard.
 */

#include "daw_types.h"

struct custom_oscillator;

namespace pond {
namespace native {

static constexpr int HARMONICS = 48;

/** @brief Registers with AMY through `amy_set_custom()`. Call once, before `amy_start()`. */
custom_oscillator* oscillator();

/**
 * @brief Prepares `track` for an engine (audio thread). Frees the memory of the previous one.
 * @param params The track's live `P_OSC1..P_OSC6` values, read once per audio block.
 */
void configure(uint8_t track, EngineType engine, uint8_t voices, const float* params);

/** @brief True once after a note stayed silent because there was no RAM for it. */
bool takeLowRam();

/** @brief Ripples per second for a SPEED knob position. */
float moveRate(float speed);

/** @brief One sample of the analog oscillator pair without band-limiting (for drawing). */
float analogWave(const float* params, float phase, float drift);

/**
 * @brief Level of each harmonic, normalized so their sum never clips.
 * @param age Seconds since the note started (drives DAMP and MOVE).
 */
void additiveSpectrum(const float* params, float age, int count, float* out);

} // namespace native
} // namespace pond
