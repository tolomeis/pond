/**
 * @file view_synth.cpp
 * @brief `VIEW_SYNTH`: Per-track sound design. Sub-pages: filter (`FLT`), amp envelope (`ENV`),
 *        LFO (`LFO`) and delay/reverb sends (`FX`).
 */

#include "view_registry.h"
#include "daw_actions.h"
#include "patch_names.h"
#include "ui_widgets.h"

#include <stdio.h>
#include <string.h>

namespace pond {
namespace views {

namespace {

/** @brief Keys that move one parameter. Without a `dec` key, `inc` cycles through its options. */
struct KnobKeys {
    ParamId id;
    char dec;
    char inc;
};

enum CursorRow : uint8_t { ROW_TRACK = 0, ROW_PATCH, ROW_KNOBS };

struct PageDef {
    const char* tab;
    uint8_t groups; ///< `ParamFlags` groups reset by Backspace
    bool drums;     ///< Also available for the drum track
    uint8_t knobCount;
    KnobKeys knobs[5];
};

const PageDef PAGES[SYNTH_PAGE_COUNT] = {
    {"FLT", PF_FILTER, false, 3, {{P_FILTER_TYPE, 0, 'x'}, {P_CUTOFF, 'q', 'w'}, {P_RESONANCE, 'a', 's'}}},
    {"ENV", PF_ADSR,   false, 4, {{P_ENV_ATTACK, 'q', 'w'}, {P_ENV_DECAY, 'e', 'r'},
                                  {P_ENV_SUSTAIN, 'a', 's'}, {P_ENV_RELEASE, 'd', 'f'}}},
    {"LFO", PF_LFO,    true,  4, {{P_LFO_RATE, 'q', 'w'}, {P_LFO_DEPTH, 'a', 's'},
                                  {P_LFO_SHAPE, 0, 'x'}, {P_LFO_DEST, 0, 'z'}}},
    {"FX",  PF_FX,     true,  5, {{P_DELAY_SEND, 'q', 'w'}, {P_REVERB_SEND, 'a', 's'},
                                  {P_DELAY_TIME, 'e', 'r'}, {P_DELAY_FEEDBACK, 'd', 'f'}, {P_REVERB_SIZE, 't', 'y'}}},
};

const PageDef& currentPage(const DawState& state) {
    return PAGES[state.synthPage < SYNTH_PAGE_COUNT ? state.synthPage : 0];
}

/** @brief Track shown by the current page (drums have no filter or envelope page). */
uint8_t shownTrack(const DawState& state) {
    const uint8_t count = currentPage(state).drums ? NUM_TRACKS : NUM_MELODIC_TRACKS;
    return (state.activeTrack < count) ? state.activeTrack : 0;
}

void drawKnobRow(PondCanvas& canvas, const UiPalette& pal, const DawState& state, uint8_t track,
                 ParamId id, int y, int w, int labelW, bool active, bool focused, uint16_t col) {
    char val[12];
    const float v = state.param(track, id);
    if (active) formatParam(id, v, val, sizeof(val));
    else snprintf(val, sizeof(val), "----");
    ui::drawLabeledParam(canvas, pal, 6, y, w, paramDef(id).name, val,
                         paramNorm(id, v), active, col, focused, labelW, 32);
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
    uint8_t trIdx = shownTrack(state);
    uint8_t trackCount = currentPage(state).drums ? NUM_TRACKS : NUM_MELODIC_TRACKS;

    // Up/Down moves the cursor over track, patch and knobs; Left/Right changes what it points at
    const uint8_t lastRow = static_cast<uint8_t>(ROW_KNOBS + currentPage(state).knobCount - 1);
    if (in.navUp && state.synthRow > 0) --state.synthRow;
    if (in.navDown && state.synthRow < lastRow) ++state.synthRow;
    if (in.navUp || in.navDown) state.dirty = true;

    if (state.synthRow >= ROW_KNOBS) {
        if (in.adjust) {
            const ParamId id = currentPage(state).knobs[state.synthRow - ROW_KNOBS].id;
            actions::nudgeParam(state, audio, trIdx, id, in.adjust, in.shift);
        }
    } else if (in.navLeft || in.navRight) {
        const int dir = in.navRight ? +1 : -1;
        if (state.synthRow == ROW_PATCH) {
            actions::cycleTrackPatch(state, audio, trIdx, dir);
        } else {
            actions::releaseAllNotes(state, audio);
            state.activeTrack = static_cast<uint8_t>((trIdx + trackCount + dir) % trackCount);
            trIdx = state.activeTrack;
            state.dirty = true;
        }
    }

    if (in.enter || in.plainPressed('v')) {
        state.synthPage = static_cast<SynthSubPage>((state.synthPage + 1) % SYNTH_PAGE_COUNT);
        if (state.synthRow > ROW_KNOBS) state.synthRow = ROW_KNOBS; // Pages differ in length
        state.dirty = true;
        return;
    }

    const PageDef& page = currentPage(state);
    if (in.del) {
        actions::clearMotion(state, trIdx);
    } else if (in.backspace || (in.noMod && in.shift && in.keyPressed('x') && (page.groups & (PF_FILTER | PF_ADSR)))) {
        actions::resetParams(state, audio, trIdx, page.groups);
        char msg[24];
        snprintf(msg, sizeof(msg), "T%u %s RESET", trIdx + 1U, page.tab);
        actions::showToast(state, msg, 800);
        return;
    }

    if (!in.noMod) return;

    if (in.keyPressed('\'')) actions::cycleTrackEngine(state, audio, trIdx);
    if (in.keyPressed('[')) actions::adjustSwing(state, audio, -2);
    if (in.keyPressed(']')) actions::adjustSwing(state, audio, +2);

    for (uint8_t i = 0; i < page.knobCount; ++i) {
        const KnobKeys& k = page.knobs[i];
        const bool inc = in.keyPressed(k.inc);
        const bool dec = k.dec && in.keyPressed(k.dec);
        if (!inc && !dec) continue;
        state.synthRow = static_cast<uint8_t>(ROW_KNOBS + i); // Cursor follows direct keys
        if (!k.dec && state.param(trIdx, k.id) >= static_cast<float>(paramDef(k.id).options - 1)) {
            // Cycling past the last option wraps to the first (nudge skips ones drums can't use)
            state.tracks[trIdx].p[k.id] = -1.0f;
        }
        actions::nudgeParam(state, audio, trIdx, k.id, inc ? +1 : -1, in.shift);
    }
}

void synthOnDraw(PondCanvas& canvas, const UiPalette& pal,
                 const DawState& state, const AudioTelemetry& /*tel*/) {
    const PageDef& page = currentPage(state);
    const uint8_t trIdx = shownTrack(state);
    const TrackConfig& tr = state.tracks[trIdx];
    const uint16_t tCol = trackColor(pal, trIdx);

    // Arrow cursor: index of the focused knob (-1 = none), and a marker beside the track/patch rows
    const int8_t focus = static_cast<int8_t>(state.synthRow) - ROW_KNOBS;
    if (state.synthRow < ROW_KNOBS) {
        canvas.fillRect(1, state.synthRow == ROW_TRACK ? 20 : 35, 2, 8, pal.text);
    }

    // Row 1 (y = 20..31): Track tabs + Engine + motion marker + Sub-page tabs
    static const char* const TRK_PILLS[NUM_TRACKS] = {"T1", "T2", "T3", "T4"};
    for (uint8_t t = 0; t < (page.drums ? NUM_TRACKS : NUM_MELODIC_TRACKS); ++t) {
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
    canvas.drawString(ENGINE_SHORT_NAMES[tr.engine], 90, 20);
    if (actions::hasMotion(state, trIdx)) {
        canvas.setTextColor(pal.coral);
        canvas.drawString("M", 128, 20);
    }

    for (uint8_t i = 0; i < SYNTH_PAGE_COUNT; ++i) {
        const bool sel = (i == state.synthPage);
        const int tx = 142 + i * 25;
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

    const bool isFlt = (state.synthPage == SYNTH_PAGE_FILTER);
    const bool isEnv = (state.synthPage == SYNTH_PAGE_ADSR);
    if (isFlt || isEnv) {
        const bool pageEdited = isEnv ? tr.adsrOverride : tr.filterOverride;
        canvas.setTextColor(pageEdited ? pal.amber : pal.muted);
        canvas.setTextDatum(top_right);
        canvas.drawString(pageEdited ? "EDIT" : "PTCH", SCREEN_W - 6, 35);
        canvas.setTextDatum(top_left);
    }

    canvas.drawFastHLine(4, 46, SCREEN_W - 8, pal.border);

    // Workspace (y = 50..117)
    const uint16_t rowCols[5] = {pal.cyan, pal.amber, pal.mint, pal.violet, pal.coral};
    switch (state.synthPage) {
        case SYNTH_PAGE_ADSR:
            for (uint8_t i = 0; i < page.knobCount; ++i) {
                drawKnobRow(canvas, pal, state, trIdx, page.knobs[i].id, 53 + i * 16, 128, 22,
                            tr.adsrOverride, focus == i, rowCols[i]);
            }
            ui::drawAdsrGraph(canvas, pal, 142, 51, 92, 65,
                              tr.p[P_ENV_ATTACK], tr.p[P_ENV_DECAY], tr.p[P_ENV_SUSTAIN], tr.p[P_ENV_RELEASE],
                              tr.adsrOverride, tCol, (focus >= 0) ? focus : static_cast<int8_t>(-1));
            break;

        case SYNTH_PAGE_LFO:
            for (uint8_t i = 0; i < page.knobCount; ++i) {
                drawKnobRow(canvas, pal, state, trIdx, page.knobs[i].id, 53 + i * 16, 136, 34,
                            true, focus == i, tr.p[P_LFO_DEPTH] > 0.0f ? rowCols[i] : pal.border);
            }
            drawLfoGraph(canvas, pal, 150, 51, 84, 65, static_cast<uint8_t>(tr.p[P_LFO_SHAPE]),
                         tr.p[P_LFO_DEPTH], tCol);
            break;

        case SYNTH_PAGE_FX:
            // Two sends for this track, then the settings shared by all tracks
            for (uint8_t i = 0; i < page.knobCount; ++i) {
                drawKnobRow(canvas, pal, state, trIdx, page.knobs[i].id, (i < 2 ? 50 : 54) + i * 13, 150, 40,
                            true, focus == i, i < 2 ? tCol : rowCols[i]);
            }
            canvas.drawFastHLine(4, 76, SCREEN_W - 8, pal.border);
            canvas.setTextColor(pal.muted);
            canvas.drawString("THIS TRACK", 170, 56);
            canvas.drawString("ALL TRACKS", 170, 92);
            break;

        case SYNTH_PAGE_FILTER:
        default: {
            const uint8_t type = static_cast<uint8_t>(tr.p[P_FILTER_TYPE]);
            const bool fltActive = tr.filterOverride && (type != FLT_NONE);
            canvas.setTextColor(focus == 0 ? pal.text : pal.muted);
            canvas.drawString("TYPE", 6, 54);
            if (focus == 0) canvas.drawRect(38, 50, 40, 16, pal.text);
            ui::drawBadge(canvas, pal, 40, 52, 36, 12,
                          fltActive ? pal.amber : pal.card,
                          fltActive ? pal.bg : pal.muted,
                          tr.filterOverride ? FILTER_SHORT_NAMES[type] : "PTCH", 6);
            drawKnobRow(canvas, pal, state, trIdx, P_CUTOFF, 75, 130, 22, tr.filterOverride, focus == 1,
                        fltActive ? pal.cyan : pal.border);
            drawKnobRow(canvas, pal, state, trIdx, P_RESONANCE, 96, 130, 22, tr.filterOverride, focus == 2,
                        fltActive ? pal.coral : pal.border);
            ui::drawFilterCurve(canvas, pal, 144, 51, 90, 65, static_cast<FilterType>(type),
                                tr.p[P_CUTOFF], tr.p[P_RESONANCE], fltActive, tCol);
            break;
        }
    }
}

} // namespace views
} // namespace pond
