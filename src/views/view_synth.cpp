/**
 * @file view_synth.cpp
 * @brief `VIEW_SYNTH`: Per-track sound design. Sub-pages: Pond engines (`OSC`), filter (`FLT`), amp envelope and MONO/POLY (`ENV`),
 *        LFO (`LFO`) and effects (`FX`).
 */

#include "view_registry.h"
#include "daw_actions.h"
#include "native_engines.h"
#include "patch_names.h"
#include "platform_hal.h"
#include "ui_widgets.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace pond {
namespace views {

namespace {

enum CursorRow : uint8_t { ROW_TRACK = 0, ROW_ENGINE, ROW_PATCH, ROW_KNOBS };

struct PageDef {
    const char* tab;
    uint8_t groups; ///< `ParamFlags` groups reset by Backspace
    bool drums;     ///< Available for the drum track
    uint8_t knobCount;
    ParamId knobs[10];
};

const PageDef PAGES[SYNTH_PAGE_COUNT] = {
    {"OSC", PF_OSC,    false, 6, {P_OSC1, P_OSC2, P_OSC3,
                                  P_OSC4, P_OSC5, P_OSC6}},
    {"FLT", PF_FILTER, false, 3, {P_FILTER_TYPE, P_CUTOFF, P_RESONANCE}},
    {"ENV", PF_ADSR,   false, 5, {P_ENV_ATTACK, P_ENV_DECAY,
                                  P_ENV_SUSTAIN, P_ENV_RELEASE, P_VOICES}},
    {"LFO", PF_LFO,    true,  4, {P_LFO_RATE, P_LFO_DEPTH,
                                  P_LFO_SHAPE, P_LFO_DEST}},
    {"FX",  PF_FX,     true, 10, {P_DELAY_SEND, P_REVERB_SEND, P_DRIVE, P_DUCK,
                                  P_DELAY_TIME, P_DELAY_FEEDBACK, P_REVERB_SIZE, P_DUST, P_WOBBLE, P_AGE}},
};

/** @brief True if the selected track has this page: drums only LFO and FX, OSC only Pond's engines. */
bool hasPage(const DawState& state, uint8_t page) {
    if (page >= SYNTH_PAGE_COUNT) return false;
    if (state.activeTrack >= NUM_MELODIC_TRACKS) return PAGES[page].drums;
    return page != SYNTH_PAGE_OSC || isNativeEngine(state.tracks[state.activeTrack].engine);
}

/** @brief Page being shown: falls back to the first one the track has. */
uint8_t currentPageIndex(const DawState& state) {
    uint8_t page = state.synthPage;
    if (!hasPage(state, page)) page = SYNTH_PAGE_OSC;
    while (!hasPage(state, page)) ++page;
    return page;
}

/** @brief True if knob `i` of `page` does nothing on this track. It is not drawn, and the cursor jumps over it. */
bool isHidden(const DawState& state, const PageDef& page, int i) {
    return i >= 0 && state.activeTrack >= NUM_MELODIC_TRACKS && (paramDef(page.knobs[i]).flags & PF_MELODIC);
}

const PageDef& currentPage(const DawState& state) { return PAGES[currentPageIndex(state)]; }

/**
 * @brief One knob. While automation or the LFO moves it, the bar shows where it really is
 *        and a mark shows where the knob was left.
 */
void drawKnobRow(PondCanvas& canvas, const UiPalette& pal, const DawState& state, const AudioTelemetry& tel, uint8_t track,
                 ParamId id, int y, int w, int labelW, bool active, bool focused, uint16_t col, int x = 6, int valueW = 32) {
    char val[12];
    const float v = state.param(track, id);
    const bool live = tel.isLive(track, id);
    const uint8_t engine = state.tracks[track].engine;
    if (active) formatEngineParam(engine, id, v, val, sizeof(val));
    else snprintf(val, sizeof(val), "----");
    ui::drawLabeledParam(canvas, pal, x, y, w, engineParamName(engine, id), val,
                         paramNorm(id, live ? tel.liveValue(track, id) : v), active || live, col, focused, labelW, valueW);
    if (live && active) {
        const int barW = w - labelW - valueW - 2; // As in `drawLabeledParam()`
        canvas.drawFastVLine(x + labelW + static_cast<int>(v * static_cast<float>(barW - 2) + 0.5f), y, 9, pal.text);
    }
}

/**
 * @brief Clock of the OSC graphs. It only runs while sound is playing, so in silence the picture
 *        changes when a knob does and never because of a redraw. Speeds are added up step by step,
 *        so turning a speed knob doesn't make the picture jump either.
 */
struct GraphClock {
    uint32_t lastMs = 0;
    float drift = 0.0f;   // Cycles between the two analog oscillators
    float ripple = 0.0f;  // Position of the additive MOVE wave
    uint32_t grain = 1;   // Noise pattern
};
GraphClock gClock;

void tickGraphClock(const float* osc, bool analog, bool sounding) {
    const uint32_t now = platform::nowMs();
    uint32_t ms = now - gClock.lastMs;
    gClock.lastMs = now;
    if (!sounding) return;
    if (ms > 120) ms = 120; // First frame after a pause
    const float dt = static_cast<float>(ms) * 0.001f;
    if (analog) {
        gClock.drift = fmodf(gClock.drift + dt * osc[2] * osc[2] * 1.5f, 1.0f);
        gClock.grain += ms;
    } else {
        gClock.ripple = fmodf(gClock.ripple + dt * native::moveRate(osc[5]), 1.0f);
    }
}

/** @brief Two cycles of the oscillators, the second one shifted by the detune amount. */
void drawAnalogGraph(PondCanvas& canvas, const UiPalette& pal, int x, int y, int w, int h,
                     const float* osc, uint16_t col) {
    const int mid = y + h / 2;
    canvas.drawFastHLine(x, mid, w, pal.border);
    const float drift = gClock.drift + osc[2] * osc[2] * 0.25f;
    uint32_t grain = gClock.grain * 2654435761U | 1U;
    int prevY = mid;
    for (int i = 0; i < w; ++i) {
        float v = native::analogWave(osc, static_cast<float>(i) * 2.0f / static_cast<float>(w), drift);
        grain ^= grain << 13;
        grain ^= grain >> 17;
        grain ^= grain << 5;
        v += osc[4] * osc[4] * 0.45f * (static_cast<float>(grain >> 16) / 32768.0f - 1.0f);
        if (v > 1.0f) v = 1.0f;
        if (v < -1.0f) v = -1.0f;
        const int py = mid - static_cast<int>(v * static_cast<float>(h / 2 - 1));
        if (i > 0) canvas.drawLine(x + i - 1, prevY, x + i, py, col);
        prevY = py;
    }
}

/** @brief The first 32 harmonics. The dim part of each bar is what DAMP takes away as a note rings. */
void drawAdditiveGraph(PondCanvas& canvas, const UiPalette& pal, int x, int y, int w, int h,
                       const float* osc, uint16_t col) {
    constexpr int BARS = 32;
    float now[native::HARMONICS], later[native::HARMONICS];
    float moving[6];
    memcpy(moving, osc, sizeof(moving));
    moving[3] = 0.0f; // Animate MOVE on the undamped spectrum, then compare with it half a second in
    const float t = gClock.ripple / native::moveRate(osc[5]);
    native::additiveSpectrum(moving, t, native::HARMONICS, now);
    float top = 0.0f;
    for (int i = 0; i < BARS; ++i) if (now[i] > top) top = now[i];
    const float damp = osc[3] * osc[3] * 2.0f;
    for (int i = 0; i < BARS; ++i) later[i] = now[i] * exp2f(-damp * static_cast<float>(i));

    canvas.drawFastHLine(x, y + h - 1, w, pal.border);
    const int pitch = w / BARS;
    auto barHeight = [&](float level) {
        const float db = 1.0f + log10f(level / (top + 1e-6f) + 1e-6f) / 2.4f; // 48 dB range
        return (db > 0.0f) ? static_cast<int>(db * static_cast<float>(h - 3) + 0.5f) : 0;
    };
    for (int i = 0; i < BARS; ++i) {
        const int full = barHeight(now[i]);
        const int kept = barHeight(later[i]);
        const int bx = x + i * pitch;
        if (full > kept) canvas.fillRect(bx, y + h - 1 - full, pitch - 1, full - kept, pal.border);
        if (kept > 0) canvas.fillRect(bx, y + h - 1 - kept, pitch - 1, kept, col);
        if (full > 0) canvas.drawFastHLine(bx, y + h - 1 - full, pitch - 1, (full > kept) ? pal.muted : pal.text);
    }
}

void drawLfoGraph(PondCanvas& canvas, const UiPalette& pal, int x, int y, int w, int h,
                  uint8_t shape, float depth, uint16_t col) {
    static const float RANDOM_STEPS[4] = {0.6f, -0.8f, 0.2f, 0.95f};
    const int mid = y + h / 2;
    canvas.drawFastHLine(x, mid, w, pal.border);
    int prevY = mid;
    for (int i = 0; i < w; ++i) {
        const float cycles = static_cast<float>(i) * 2.0f / static_cast<float>(w); // Two cycles wide
        const float phase = cycles - static_cast<float>(static_cast<int>(cycles));
        const float wave = lfoWave(shape, phase, RANDOM_STEPS[static_cast<int>(cycles * 2.0f) & 3]);
        const int py = mid - static_cast<int>(wave * depth * static_cast<float>(h / 2 - 2));
        if (i > 0) canvas.drawLine(x + i - 1, prevY, x + i, py, depth > 0.0f ? col : pal.muted);
        prevY = py;
    }
}

} // namespace

void synthOnInput(DawState& state, AudioEngine& audio, const InputFrame& in) {
    uint8_t trIdx = (state.activeTrack < NUM_TRACKS) ? state.activeTrack : 0;

    // Up/Down moves the cursor over track, patch and knobs; Left/Right changes what it points at
    const uint8_t lastRow = static_cast<uint8_t>(ROW_KNOBS + currentPage(state).knobCount - 1);
    if (state.synthRow > lastRow) state.synthRow = lastRow; // The track changed to one with fewer knobs
    if (in.navUp && state.synthRow > 0) --state.synthRow;
    if (in.navDown && state.synthRow < lastRow) ++state.synthRow;
    if (isHidden(state, currentPage(state), state.synthRow - ROW_KNOBS)) state.synthRow += in.navUp ? -1 : +1;
    if (in.navUp || in.navDown) state.dirty = true;

    if (state.synthRow >= ROW_KNOBS) {
        if (in.adjust) {
            const ParamId id = currentPage(state).knobs[state.synthRow - ROW_KNOBS];
            actions::nudgeParam(state, audio, trIdx, id, in.adjust, in.shift);
        }
    } else if (in.navLeft || in.navRight) {
        const int dir = in.navRight ? +1 : -1;
        if (state.synthRow == ROW_PATCH) {
            actions::cycleTrackPatch(state, audio, trIdx, dir);
        } else if (state.synthRow == ROW_ENGINE) {
            actions::cycleTrackEngine(state, audio, trIdx, dir);
            return;
        } else {
            actions::releaseAllNotes(state, audio);
            state.activeTrack = static_cast<uint8_t>((trIdx + NUM_TRACKS + dir) % NUM_TRACKS);
            trIdx = state.activeTrack;
            state.dirty = true;
        }
    }

    if (in.enter) {
        uint8_t next = currentPageIndex(state);
        do {
            next = static_cast<uint8_t>((next + 1) % SYNTH_PAGE_COUNT);
        } while (!hasPage(state, next));
        state.synthPage = static_cast<SynthSubPage>(next);
        if (state.synthRow > ROW_KNOBS) state.synthRow = ROW_KNOBS; // Pages differ in length
        state.dirty = true;
        return;
    }

    const PageDef& page = currentPage(state);
    if (in.del) {
        actions::clearMotion(state, trIdx);
    } else if (in.backspace) {
        actions::resetParams(state, audio, trIdx, page.groups);
        char msg[24];
        snprintf(msg, sizeof(msg), "T%u %s RESET", trIdx + 1U, page.tab);
        actions::showToast(state, msg, 800);
        return;
    }

    // Every letter plays the track, so changes can be heard (and recorded) right away
    actions::playKeyboard(state, audio, in);

    if (!in.noMod) return;

    if (in.keyPressed('\'')) actions::cycleTrackEngine(state, audio, trIdx);
    if (in.keyPressed('[')) actions::shiftOctave(state, audio, -1);
    if (in.keyPressed(']')) actions::shiftOctave(state, audio, +1);
}

void synthOnDraw(PondCanvas& canvas, const UiPalette& pal,
                 const DawState& state, const AudioTelemetry& tel) {
    const PageDef& page = currentPage(state);
    const uint8_t trIdx = (state.activeTrack < NUM_TRACKS) ? state.activeTrack : 0;
    const TrackConfig& tr = state.tracks[trIdx];
    const uint16_t tCol = trackColor(pal, trIdx);

    // The knobs as they sound right now, for the graphs
    float now[TRACK_PARAM_COUNT];
    for (uint8_t id = 0; id < TRACK_PARAM_COUNT; ++id) now[id] = tel.isLive(trIdx, id) ? tel.live[trIdx][id] : tr.p[id];

    const uint8_t pageIdx = currentPageIndex(state);
    const bool native = isNativeEngine(tr.engine);

    // Arrow cursor: index of the focused knob (-1 = none), and a marker beside track, engine or patch
    const int8_t focus = static_cast<int8_t>(state.synthRow) - ROW_KNOBS;
    if (state.synthRow < ROW_KNOBS) {
        canvas.fillRect(state.synthRow == ROW_ENGINE ? 83 : 1, state.synthRow == ROW_PATCH ? 35 : 20, 2, 8, pal.text);
    }

    // Row 1 (y = 20..31): Track tabs + Engine + motion marker + Sub-page tabs
    static const char* const TRK_PILLS[NUM_TRACKS] = {"T1", "T2", "T3", "T4"};
    for (uint8_t t = 0; t < NUM_TRACKS; ++t) {
        bool sel = (t == trIdx);
        uint16_t col = trackColor(pal, t);
        int tx = 6 + t * 20;
        canvas.setTextColor(sel ? col : pal.muted);
        canvas.drawString(TRK_PILLS[t], tx, 20);
        if (sel) {
            canvas.drawFastHLine(tx, 29, 12, col);
            canvas.drawFastHLine(tx, 30, 12, col);
        }
    }

    canvas.setTextColor(engineColor(pal, tr.engine));
    canvas.drawString(ENGINE_SHORT_NAMES[tr.engine], 87, 20);
    if (actions::hasMotion(state, trIdx)) {
        canvas.setTextColor(pal.coral);
        canvas.drawString("M", 78, 20);
    }

    for (uint8_t i = 0; i < SYNTH_PAGE_COUNT; ++i) {
        if (!hasPage(state, i)) continue;
        const bool sel = (i == pageIdx);
        const int tx = 130 + i * 23;
        canvas.setTextColor(sel ? pal.text : pal.muted);
        canvas.drawString(PAGES[i].tab, tx, 20);
        if (sel) {
            const int tw = static_cast<int>(strlen(PAGES[i].tab)) * 6;
            canvas.drawFastHLine(tx, 29, tw, pal.cyan);
            canvas.drawFastHLine(tx, 30, tw, pal.cyan);
        }
    }

    // Row 2 (y = 35..43): Active Patch name + subtle EDIT / PTCH state tag
    char patchLbl[32];
    formatPatchLabel(tr.engine, tr.patchIdx, patchLbl, sizeof(patchLbl));
    char patchLine[36];
    snprintf(patchLine, sizeof(patchLine), "< %s >", patchLbl);
    if (strlen(patchLine) > 30) patchLine[30] = '\0';
    canvas.setTextColor(pal.text);
    canvas.drawString(patchLine, 6, 35);

    const bool isFlt = (pageIdx == SYNTH_PAGE_FILTER);
    const bool isEnv = (pageIdx == SYNTH_PAGE_ADSR);
    if ((isFlt || isEnv) && !native) {
        const bool pageEdited = isEnv ? tr.adsrOverride : tr.filterOverride;
        canvas.setTextColor(pageEdited ? pal.amber : pal.muted);
        canvas.setTextDatum(top_right);
        canvas.drawString(pageEdited ? "EDIT" : "PTCH", SCREEN_W - 6, 35);
        canvas.setTextDatum(top_left);
    }

    if ((pageIdx == SYNTH_PAGE_OSC || pageIdx == SYNTH_PAGE_FX) && focus >= 0 && focus < page.knobCount) {
        canvas.setTextColor(pal.muted); // Say in words what the selected knob does
        canvas.setTextDatum(top_right);
        canvas.drawString(engineParamHint(tr.engine, page.knobs[focus]), SCREEN_W - 6, 35);
        canvas.setTextDatum(top_left);
    }

    canvas.drawFastHLine(4, 46, SCREEN_W - 8, pal.border);

    // Workspace (y = 50..117)
    const uint16_t rowCols[6] = {pal.cyan, pal.amber, pal.mint, pal.violet, pal.coral, pal.cyan};
    switch (pageIdx) {
        case SYNTH_PAGE_OSC:
            for (uint8_t i = 0; i < page.knobCount; ++i) {
                // Grey out WIDTH until SHAPE reaches the pulse, and SPEED until something MOVEs
                const bool idle = (tr.engine == ENGINE_ANALOG) ? (i == 1 && now[P_OSC1] <= SHAPE_SAW)
                                                              : (i == 5 && now[P_OSC5] <= 0.0f);
                drawKnobRow(canvas, pal, state, tel, trIdx, page.knobs[i], 50 + i * 11, 128, 34,
                            true, focus == i, idle ? pal.border : rowCols[i]);
            }
            tickGraphClock(&now[P_OSC1], tr.engine == ENGINE_ANALOG, tel.sounding());
            if (tr.engine == ENGINE_ANALOG) drawAnalogGraph(canvas, pal, 140, 51, 94, 65, &now[P_OSC1], tCol);
            else drawAdditiveGraph(canvas, pal, 140, 51, 96, 65, &now[P_OSC1], tCol);
            break;

        case SYNTH_PAGE_ADSR:
            for (uint8_t i = 0; i < page.knobCount; ++i) {
                drawKnobRow(canvas, pal, state, tel, trIdx, page.knobs[i], 51 + i * 14, 128, 34,
                            tr.adsrOverride || page.knobs[i] == P_VOICES, focus == i, rowCols[i]);
            }
            ui::drawAdsrGraph(canvas, pal, 142, 51, 92, 65,
                              now[P_ENV_ATTACK], now[P_ENV_DECAY], now[P_ENV_SUSTAIN], now[P_ENV_RELEASE],
                              tr.adsrOverride, tCol, focus <= 3 ? focus : static_cast<int8_t>(-1)); // Its four points, not VOICE
            break;

        case SYNTH_PAGE_LFO:
            for (uint8_t i = 0; i < page.knobCount; ++i) {
                drawKnobRow(canvas, pal, state, tel, trIdx, page.knobs[i], 53 + i * 16, 136, 34,
                            true, focus == i, now[P_LFO_DEPTH] > 0.0f ? rowCols[i] : pal.border);
            }
            drawLfoGraph(canvas, pal, 150, 51, 84, 65, static_cast<uint8_t>(now[P_LFO_SHAPE]),
                         now[P_LFO_DEPTH], tCol);
            break;

        case SYNTH_PAGE_FX:
            // Left: this track. Right: the settings shared by all tracks
            canvas.setTextColor(pal.muted);
            canvas.drawString("THIS TRACK", 6, 49);
            canvas.drawString("ALL TRACKS", 126, 49);
            canvas.drawFastVLine(119, 50, 68, pal.border);
            for (uint8_t i = 0; i < page.knobCount; ++i) {
                if (isHidden(state, page, i)) continue;
                const bool shared = isGlobalParam(page.knobs[i]);
                const int row = shared ? i - 4 : i;
                const uint16_t col = !shared ? tCol : (page.knobs[i] >= P_DUST ? pal.amber : pal.cyan);
                drawKnobRow(canvas, pal, state, tel, trIdx, page.knobs[i], 59 + row * 10, 108, 40,
                            true, focus == i, col, shared ? 126 : 6, 26);
            }
            break;

        case SYNTH_PAGE_FILTER:
        default: {
            const uint8_t type = static_cast<uint8_t>(now[P_FILTER_TYPE]);
            const bool moving = tel.isLive(trIdx, P_CUTOFF) || tel.isLive(trIdx, P_RESONANCE);
            const bool fltActive = (tr.filterOverride || moving) && (type != FLT_NONE);
            canvas.setTextColor(focus == 0 ? pal.text : pal.muted);
            canvas.drawString("TYPE", 6, 54);
            if (focus == 0) canvas.drawRect(38, 50, 40, 16, pal.text);
            ui::drawBadge(canvas, pal, 40, 52, 36, 12,
                          fltActive ? pal.amber : pal.card,
                          fltActive ? pal.bg : pal.muted,
                          tr.filterOverride ? FILTER_SHORT_NAMES[type] : "PTCH", 6);
            drawKnobRow(canvas, pal, state, tel, trIdx, P_CUTOFF, 75, 130, 22, tr.filterOverride, focus == 1,
                        fltActive ? pal.cyan : pal.border);
            drawKnobRow(canvas, pal, state, tel, trIdx, P_RESONANCE, 96, 130, 22, tr.filterOverride, focus == 2,
                        fltActive ? pal.coral : pal.border);
            ui::drawFilterCurve(canvas, pal, 144, 51, 90, 65, static_cast<FilterType>(type),
                                now[P_CUTOFF], now[P_RESONANCE], fltActive, tCol);
            break;
        }
    }
}

} // namespace views
} // namespace pond
