#pragma once

/**
 * @file view_registry.h
 * @brief Flash-resident `ViewDef` dispatch table for all Pond UI pages.
 *
 * Adding a new view (e.g., Settings, Song Arranger, FX, Store) takes 3 steps:
 *   1. Add an entry to `enum ViewMode` in `include/daw_types.h` (before `VIEW_COUNT`).
 *   2. Create `src/views/view_<name>.cpp` implementing:
 *        void <name>OnInput(DawState& state, AudioEngine& audio, const InputFrame& in);
 *        void <name>OnDraw(PondCanvas& canvas, const UiPalette& pal,
 *                          const DawState& state, const AudioTelemetry& tel);
 *   3. Declare them below and add ONE row to `kViews[]` in `src/views/view_registry.cpp`
 *      with its tab label, full name, 4 help lines, and `animCenter` flag.
 *
 * Everything else (Tab cycling, Top Bar tabs, Context Help overlay, dirty-redraw
 * scheduling, and input routing) picks up the new view automatically with 0 bytes of SRAM!
 */

#include "audio_engine.h"
#include "daw_types.h"
#include "input_frame.h"
#include "pond_canvas.h"
#include "ui_theme.h"

namespace pond {

/**
 * @brief Compile-time descriptor for one top-level Pond UI page (stored in Flash `.rodata`).
 */
struct ViewDef {
    ViewMode id;
    const char* shortTab;     ///< 2-char top-bar tab label (e.g. "PL", "SQ", "DR", "SY", "MX")
    const char* fullName;     ///< Full page name for view-switch toasts & Help header
    const char* helpLines[4]; ///< 4 compact hotkey help lines shown in the `` ` `` Help overlay
    bool animCenter;          ///< True if center workspace shows live ~12 FPS meters/telemetry
    void (*onInput)(DawState& state, AudioEngine& audio, const InputFrame& in);
    void (*onDraw)(PondCanvas& canvas, const UiPalette& pal,
                   const DawState& state, const AudioTelemetry& tel);
};

/** @brief Returns the Flash-resident `ViewDef` descriptor for `view` (clamped safely). */
const ViewDef& getViewDef(ViewMode view);

/** @brief The 4 help lines of the page on screen. */
const char* const* getHelpLines(const DawState& state);

namespace views {

// Individual view entry points implemented under `src/views/view_*.cpp`
void playOnInput(DawState& state, AudioEngine& audio, const InputFrame& in);
void playOnDraw(PondCanvas& canvas, const UiPalette& pal,
                const DawState& state, const AudioTelemetry& tel);

void seqOnInput(DawState& state, AudioEngine& audio, const InputFrame& in);
void seqOnDraw(PondCanvas& canvas, const UiPalette& pal,
               const DawState& state, const AudioTelemetry& tel);

void drumOnInput(DawState& state, AudioEngine& audio, const InputFrame& in);
void drumOnDraw(PondCanvas& canvas, const UiPalette& pal,
                const DawState& state, const AudioTelemetry& tel);

void bankOnInput(DawState& state, AudioEngine& audio, const InputFrame& in);
void bankOnDraw(PondCanvas& canvas, const UiPalette& pal,
                const DawState& state, const AudioTelemetry& tel);

void synthOnInput(DawState& state, AudioEngine& audio, const InputFrame& in);
void synthOnDraw(PondCanvas& canvas, const UiPalette& pal,
                 const DawState& state, const AudioTelemetry& tel);

void mixOnInput(DawState& state, AudioEngine& audio, const InputFrame& in);
void mixOnDraw(PondCanvas& canvas, const UiPalette& pal,
               const DawState& state, const AudioTelemetry& tel);

void menuOnInput(DawState& state, AudioEngine& audio, const InputFrame& in);
void menuOnDraw(PondCanvas& canvas, const UiPalette& pal,
                const DawState& state, const AudioTelemetry& tel);

} // namespace views
} // namespace pond
