#pragma once

/**
 * @file ui_widgets.h
 * @brief Lightweight, zero-heap reusable UI widgets for Pond's 240x135 8-bit `M5Canvas`.
 *
 * Design rules for ESP32-S3:
 *   - No heap allocation, no `std::function`, no virtual dispatch.
 *   - All static descriptors (`MenuItem` arrays, labels) can live in Flash (`.rodata`).
 *   - Shared across existing views (`PLAY`, `SEQ`, `DRUM`, `SYNTH`, `MIX`) as well as
 *     upcoming ADSR/Filter/Modulation editors, Settings, SD Browser, and Store pages.
 */

#include "daw_types.h"
#include "input_frame.h"
#include "pond_canvas.h"
#include "ui_theme.h"
#include <stdint.h>

namespace pond {
namespace ui {

// =============================================================================
// Basic Layout & Control Primitives
// =============================================================================

/** @brief Draws a rounded panel card filled with `pal.card` and outlined with `borderCol`. */
void drawCard(PondCanvas& canvas, const UiPalette& pal,
              int x, int y, int w, int h, uint16_t borderCol, int radius = 3);

/** @brief Draws a compact rounded pill badge with left-padded text. */
void drawBadge(PondCanvas& canvas, const UiPalette& pal,
               int x, int y, int w, int h, uint16_t fillCol, uint16_t textCol,
               const char* label, int textPadX = 3);

/** @brief Draws a horizontal normalized `[0.0, 1.0]` parameter bar with optional focus outline. */
void drawParamBar(PondCanvas& canvas, const UiPalette& pal,
                  int x, int y, int w, int h, float value01,
                  bool active, uint16_t fillCol, bool focused = false);

/**
 * @brief Draws a compact 1-line labeled parameter row: `[Label] [====Bar====] [ValueText]`.
 *
 * Designed for 11-12 px rows in `SYNTH` (Cutoff, Resonance, A/D/S/R, LFO) and future FX editors.
 */
void drawLabeledParam(PondCanvas& canvas, const UiPalette& pal,
                      int x, int y, int w,
                      const char* label, const char* valueText,
                      float value01, bool active, uint16_t fillCol,
                      bool focused = false, int labelW = 14, int valW = 34);

/** @brief Draws a vertical fader or meter bar growing upward from the bottom of `(x, y, w, h)`. */
void drawVerticalFader(PondCanvas& canvas, const UiPalette& pal,
                       int x, int y, int w, int h, float value01, uint16_t fillCol);

/** @brief Draws the segmented dual-channel (L/R) peak VU meter inside `(x, y, w, h)`. */
void drawVuMini(PondCanvas& canvas, const UiPalette& pal,
                int x, int y, int w, int h, float levelL, float levelR);

// =============================================================================
// Synth Sound-Design Visualizers (ADSR Envelope & Filter Response)
// =============================================================================

/**
 * @brief Draws a live graphical ADSR envelope preview inside `(x, y, w, h)`.
 *
 * Reusable for Amp ADSR, Filter Env ADSR, and future Modulation envelopes.
 * @param attack01      Normalized Attack time `[0.0, 1.0]`.
 * @param decay01       Normalized Decay time `[0.0, 1.0]`.
 * @param sustain01     Normalized Sustain level `[0.0, 1.0]`.
 * @param release01     Normalized Release time `[0.0, 1.0]`.
 * @param active        False draws a muted factory ("PTCH") silhouette; true draws live curve.
 * @param accentCol     Primary line/accent color (e.g., track color or `pal.cyan`).
 * @param selectedStage Highlights one stage (`0=A`, `1=D`, `2=S`, `3=R`), or `-1` for none.
 */
void drawAdsrGraph(PondCanvas& canvas, const UiPalette& pal,
                   int x, int y, int w, int h,
                   float attack01, float decay01, float sustain01, float release01,
                   bool active, uint16_t accentCol, int8_t selectedStage = -1);

/**
 * @brief Draws a compact frequency-response curve preview for a track's filter inside `(x, y, w, h)`.
 *
 * Visualizes `LP12`, `LP24` (with steeper rolloff & resonance peak), `HPF`, `BPF`, `NTCH`,
 * `PHSR`, and `OFF` without floating-point `powf` per pixel.
 */
void drawFilterCurve(PondCanvas& canvas, const UiPalette& pal,
                     int x, int y, int w, int h,
                     FilterType type, float cutoff01, float resonance01,
                     bool active, uint16_t accentCol);

// =============================================================================
// Reusable Scrollable Menu / List Widget (Settings, SD Browser, GPIO, Store)
// =============================================================================

enum MenuItemType : uint8_t {
    MENU_TOGGLE = 0, ///< Boolean ON/OFF toggle (`Enter` or Left/Right flips)
    MENU_ENUM,       ///< Discrete option list (`Left`/`Right`/`Enter` cycles)
    MENU_INT,        ///< Integer range `[minVal, maxVal]` (`Left`/`Right` adjusts by `step`)
    MENU_FLOAT,      ///< Normalized `[0.0, 1.0]` bar (`Left`/`Right` adjusts by `step / 100.0f`)
    MENU_ACTION      ///< One-shot action triggered on `Enter` (e.g., Save, Load, Reset)
};

/**
 * @brief Flash-resident menu row descriptor (0 bytes SRAM when declared `static const`).
 *
 * Uses plain function pointers with an opaque `void* ctx` so callers can pass `DawState` /
 * `AudioEngine` bundles with zero heap allocation or `std::function` overhead.
 */
struct MenuItem {
    const char* label;                    ///< Left-aligned row label
    MenuItemType type;                    ///< Control kind
    int32_t minVal;                       ///< Min value (for INT) or 0
    int32_t maxVal;                       ///< Max value (for INT) or enum count - 1
    int32_t step;                         ///< Step size (INT delta, or % step for FLOAT)
    const char* const* enumLabels;        ///< Option strings for `MENU_ENUM` (else nullptr)
    const char* unitSuffix;               ///< Optional suffix for `MENU_INT` (e.g. "%", "ms")
    int32_t (*getInt)(void* ctx);         ///< Reads current value (INT/ENUM/TOGGLE, or 0..100 for FLOAT)
    void (*setInt)(void* ctx, int32_t v); ///< Writes updated value
    void (*onAction)(void* ctx);          ///< Called on `Enter` for `MENU_ACTION`
};

/** @brief Tiny 2-byte scroll/selection state stored per menu page. */
struct MenuState {
    uint8_t cursor    = 0;
    uint8_t scrollTop = 0;
};

/**
 * @brief Renders a scrollable list of `MenuItem` rows inside `(x, y, w, h)`.
 * @return Number of visible rows that fit inside `h` (pass the same value to `handleMenuInput`).
 */
uint8_t drawMenuList(PondCanvas& canvas, const UiPalette& pal,
                     int x, int y, int w, int h,
                     const MenuItem* items, uint8_t count,
                     const MenuState& st, void* ctx,
                     uint16_t accentCol, int rowH = 15);

/**
 * @brief Processes navigation (`navUp`/`navDown`), value edits (`navLeft`/`navRight`), and `enter`.
 * @return true if cursor or any item value changed (caller should mark `state.dirty = true`).
 */
bool handleMenuInput(MenuState& st, const MenuItem* items, uint8_t count,
                     uint8_t visibleRows, const InputFrame& in, void* ctx);

} // namespace ui
} // namespace pond
