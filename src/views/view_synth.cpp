/**
 * @file view_synth.cpp
 * @brief `VIEW_SYNTH`: Per-track sound design editor with Filter + Response Curve (`FLT`)
 *        and Amp ADSR Envelope + Live Graph (`ENV`) sub-pages, ready for future `MOD` tab.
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

void formatEnvMs(uint32_t ms, char* out, size_t outLen) {
    if (ms >= 1000U) {
        snprintf(out, outLen, "%.1fs", static_cast<float>(ms) / 1000.0f);
    } else {
        snprintf(out, outLen, "%lum", static_cast<unsigned long>(ms));
    }
}

float clamp01(float v) {
    return (v < 0.0f) ? 0.0f : (v > 1.0f ? 1.0f : v);
}

void tweakAdsrStage(DawState& state, AudioEngine& audio, uint8_t trIdx,
                    uint8_t stage, float delta) {
    TrackConfig& tr = state.tracks[trIdx];
    state.activeTrack = trIdx;
    state.adsrStage = stage;
    tr.adsrOverride = true;

    char msg[24] = {0};
    char tBuf[10] = {0};
    switch (stage) {
        case 0:
            tr.envAttack = clamp01(tr.envAttack + delta);
            audio.setSynthParam(trIdx, PARAM_ENV_ATTACK, tr.envAttack);
            formatEnvMs(envAttackNormToMs(tr.envAttack), tBuf, sizeof(tBuf));
            snprintf(msg, sizeof(msg), "T%u ATK %s", trIdx + 1, tBuf);
            break;
        case 1:
            tr.envDecay = clamp01(tr.envDecay + delta);
            audio.setSynthParam(trIdx, PARAM_ENV_DECAY, tr.envDecay);
            formatEnvMs(envTimeNormToMs(tr.envDecay), tBuf, sizeof(tBuf));
            snprintf(msg, sizeof(msg), "T%u DEC %s", trIdx + 1, tBuf);
            break;
        case 2:
            tr.envSustain = clamp01(tr.envSustain + delta);
            audio.setSynthParam(trIdx, PARAM_ENV_SUSTAIN, tr.envSustain);
            snprintf(msg, sizeof(msg), "T%u SUS %d%%", trIdx + 1,
                     static_cast<int>(tr.envSustain * 100.0f + 0.5f));
            break;
        case 3:
            tr.envRelease = clamp01(tr.envRelease + delta);
            audio.setSynthParam(trIdx, PARAM_ENV_RELEASE, tr.envRelease);
            formatEnvMs(envTimeNormToMs(tr.envRelease), tBuf, sizeof(tBuf));
            snprintf(msg, sizeof(msg), "T%u REL %s", trIdx + 1, tBuf);
            break;
        default:
            break;
    }
    actions::showToast(state, msg, 700);
}

} // namespace

void synthOnInput(DawState& state, AudioEngine& audio, const InputFrame& in) {
    // Clamp target to melodic tracks (0..2) so SYNTH controls always match the displayed track
    uint8_t trIdx = (state.activeTrack < NUM_MELODIC_TRACKS) ? state.activeTrack : 0;

    // Up/Down selects melodic track T1..T3; Left/Right browses presets
    if (in.navUp) {
        state.activeTrack = (trIdx + NUM_MELODIC_TRACKS - 1) % NUM_MELODIC_TRACKS;
        state.dirty = true;
    }
    if (in.navDown) {
        state.activeTrack = (trIdx + 1) % NUM_MELODIC_TRACKS;
        state.dirty = true;
    }
    if (in.navLeft) {
        state.activeTrack = trIdx;
        actions::cycleTrackPatch(state, audio, trIdx, -1);
    }
    if (in.navRight) {
        state.activeTrack = trIdx;
        actions::cycleTrackPatch(state, audio, trIdx, +1);
    }

    // 'v' or Enter switches between SYNTH sub-pages (FLT <-> ENV, future: MOD)
    if (in.enter || in.plainPressed('v')) {
        state.synthPage = static_cast<SynthSubPage>((state.synthPage + 1) % SYNTH_PAGE_COUNT);
        actions::showToast(state,
                           (state.synthPage == SYNTH_PAGE_ADSR) ? "SYNTH: AMP ADSR" : "SYNTH: FILTER",
                           700);
    }

    // Backspace resets the active sub-page (Filter or ADSR) back to factory patch snapshot
    if (in.backspace) {
        TrackConfig& tr = state.tracks[trIdx];
        state.activeTrack = trIdx;
        if (state.synthPage == SYNTH_PAGE_ADSR) {
            resetTrackAdsr(tr);
            audio.setSynthParam(trIdx, PARAM_ADSR_RESET, 0.0f);
            actions::showToast(state, "ADSR: FACTORY", 800);
        } else {
            resetTrackFilter(tr);
            audio.setSynthParam(trIdx, PARAM_FILTER_RESET, 0.0f);
            actions::showToast(state, "FILTER: FACTORY", 800);
        }
    }

    if (!in.noMod) return;

    TrackConfig& tr = state.tracks[trIdx];

    if (in.keyPressed('\'')) {
        state.activeTrack = trIdx;
        actions::cycleTrackEngine(state, audio, trIdx);
    }
    if (in.keyPressed('[')) actions::adjustSwing(state, audio, -2);
    if (in.keyPressed(']')) actions::adjustSwing(state, audio, +2);

    if (state.synthPage == SYNTH_PAGE_FILTER) {
        // q / w: Filter Cutoff Down / Up (Shift for fine 2% steps, normal 5% sweeps)
        if (in.keyPressed('q') || in.keyPressed('w')) {
            state.activeTrack = trIdx;
            float step = in.shift ? 0.02f : 0.05f;
            tr.cutoff = clamp01(tr.cutoff + (in.keyPressed('w') ? step : -step));
            tr.filterOverride = true;
            audio.setSynthParam(trIdx, PARAM_CUTOFF, tr.cutoff);
            float hz = cutoffNormToHz(tr.cutoff);
            char msg[24];
            if (hz >= 1000.0f) {
                snprintf(msg, sizeof(msg), "T%u CUT %.1fkHz", trIdx + 1, hz / 1000.0f);
            } else {
                snprintf(msg, sizeof(msg), "T%u CUT %dHz", trIdx + 1, static_cast<int>(hz + 0.5f));
            }
            actions::showToast(state, msg, 700);
        }

        // a / s: Filter Resonance Down / Up
        if (in.keyPressed('a') || in.keyPressed('s')) {
            state.activeTrack = trIdx;
            float step = in.shift ? 0.03f : 0.08f;
            tr.resonance = clamp01(tr.resonance + (in.keyPressed('s') ? step : -step));
            tr.filterOverride = true;
            audio.setSynthParam(trIdx, PARAM_RESONANCE, tr.resonance);
            char msg[24];
            snprintf(msg, sizeof(msg), "T%u RES Q%.1f", trIdx + 1, resonanceNormToQ(tr.resonance));
            actions::showToast(state, msg, 700);
        }

        // x: Cycle Filter Type (Shift+x restores snapshotted factory filter with 0 ms dropout)
        if (in.keyPressed('x')) {
            state.activeTrack = trIdx;
            if (in.shift) {
                resetTrackFilter(tr);
                audio.setSynthParam(trIdx, PARAM_FILTER_RESET, 0.0f);
                actions::showToast(state, "FILTER: FACTORY", 800);
            } else {
                tr.filterType = static_cast<FilterType>((tr.filterType + 1) % FLT_COUNT);
                tr.filterOverride = true;
                audio.setSynthParam(trIdx, PARAM_FILTER_TYPE, static_cast<float>(tr.filterType));
                char msg[24];
                snprintf(msg, sizeof(msg), "T%u FLT: %s", trIdx + 1, FILTER_SHORT_NAMES[tr.filterType]);
                actions::showToast(state, msg, 800);
            }
        }
    } else if (state.synthPage == SYNTH_PAGE_ADSR) {
        // Ergonomic 2x2 QWERTY layout: q/w=Attack, e/r=Decay, a/s=Sustain, d/f=Release
        const float step = in.shift ? 0.02f : 0.06f;
        if (in.keyPressed('q')) tweakAdsrStage(state, audio, trIdx, 0, -step);
        if (in.keyPressed('w')) tweakAdsrStage(state, audio, trIdx, 0, +step);
        if (in.keyPressed('e')) tweakAdsrStage(state, audio, trIdx, 1, -step);
        if (in.keyPressed('r')) tweakAdsrStage(state, audio, trIdx, 1, +step);
        if (in.keyPressed('a')) tweakAdsrStage(state, audio, trIdx, 2, -step);
        if (in.keyPressed('s')) tweakAdsrStage(state, audio, trIdx, 2, +step);
        if (in.keyPressed('d')) tweakAdsrStage(state, audio, trIdx, 3, -step);
        if (in.keyPressed('f')) tweakAdsrStage(state, audio, trIdx, 3, +step);

        // Shift+x also resets ADSR (mirrors Filter sub-page reset shortcut)
        if (in.shift && in.keyPressed('x')) {
            state.activeTrack = trIdx;
            resetTrackAdsr(tr);
            audio.setSynthParam(trIdx, PARAM_ADSR_RESET, 0.0f);
            actions::showToast(state, "ADSR: FACTORY", 800);
        }
    }
}

void synthOnDraw(PondCanvas& canvas, const UiPalette& pal,
                 const DawState& state, const AudioTelemetry& /*tel*/) {
    const uint8_t trIdx = (state.activeTrack < NUM_MELODIC_TRACKS) ? state.activeTrack : 0;
    const TrackConfig& tr = state.tracks[trIdx];
    const uint16_t tCol = trackColor(pal, trIdx);

    // Row 1 (y = 20..31): Clean underlined Track tabs (T1 T2 T3) + Engine + Sub-page tabs (FLT | ENV)
    static const char* const TRK_PILLS[NUM_MELODIC_TRACKS] = {"T1", "T2", "T3"};
    for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        bool sel = (t == trIdx);
        uint16_t col = trackColor(pal, t);
        int tx = 6 + t * 22;
        canvas.setTextColor(sel ? col : pal.muted);
        canvas.drawString(TRK_PILLS[t], tx, 20);
        if (sel) {
            canvas.drawFastHLine(tx, 29, 12, col);
            canvas.drawFastHLine(tx, 30, 12, col);
        }
    }

    canvas.setTextColor(engineColor(pal, tr.engine));
    canvas.drawString(ENGINE_SHORT_NAMES[tr.engine], 78, 20);

    const bool isFlt = (state.synthPage == SYNTH_PAGE_FILTER);
    const bool isEnv = (state.synthPage == SYNTH_PAGE_ADSR);

    canvas.setTextColor(isFlt ? pal.text : pal.muted);
    canvas.drawString("FLT", 184, 20);
    if (isFlt) {
        canvas.drawFastHLine(184, 29, 18, pal.cyan);
        canvas.drawFastHLine(184, 30, 18, pal.cyan);
    }

    canvas.setTextColor(isEnv ? pal.text : pal.muted);
    canvas.drawString("ENV", 212, 20);
    if (isEnv) {
        canvas.drawFastHLine(212, 29, 18, pal.amber);
        canvas.drawFastHLine(212, 30, 18, pal.amber);
    }

    // Row 2 (y = 35..43): Active Patch name + subtle EDIT / PTCH state tag
    char patchLbl[32];
    formatPatchLabel(tr.engine, tr.patchIdx, patchLbl, sizeof(patchLbl));
    char patchLine[36];
    snprintf(patchLine, sizeof(patchLine), "< %s >", patchLbl);
    if (strlen(patchLine) > 30) patchLine[30] = '\0';
    canvas.setTextColor(pal.text);
    canvas.drawString(patchLine, 6, 35);

    const bool pageEdited = isEnv ? tr.adsrOverride : tr.filterOverride;
    canvas.setTextColor(pageEdited ? pal.amber : pal.muted);
    canvas.setTextDatum(top_right);
    canvas.drawString(pageEdited ? "EDIT" : "PTCH", SCREEN_W - 6, 35);
    canvas.setTextDatum(top_left);

    canvas.drawFastHLine(4, 46, SCREEN_W - 8, pal.border);

    // Spacious frameless OP-1 workspace (y = 50..117 — 24 px taller without bottom hint box!)
    if (isFlt) {
        const uint8_t ftIdx = (tr.filterType < FLT_COUNT) ? static_cast<uint8_t>(tr.filterType) : 0;
        const bool fltActive = tr.filterOverride && (tr.filterType != FLT_NONE);

        // Filter Mode readout (left-aligned, clean underline)
        canvas.setTextColor(pal.muted);
        canvas.drawString("TYPE", 6, 54);
        ui::drawBadge(canvas, pal, 40, 52, 36, 12,
                      fltActive ? pal.amber : pal.card,
                      fltActive ? pal.bg : pal.muted,
                      tr.filterOverride ? FILTER_SHORT_NAMES[ftIdx] : "PTCH", 6);

        // Cutoff slider
        char cutVal[10];
        if (tr.filterOverride) {
            float hz = cutoffNormToHz(tr.cutoff);
            if (hz >= 1000.0f) {
                snprintf(cutVal, sizeof(cutVal), "%.1fk", hz / 1000.0f);
            } else {
                snprintf(cutVal, sizeof(cutVal), "%dH", static_cast<int>(hz + 0.5f));
            }
        } else {
            snprintf(cutVal, sizeof(cutVal), "----");
        }
        ui::drawLabeledParam(canvas, pal, 6, 75, 130, "CUT", cutVal,
                             tr.cutoff, tr.filterOverride,
                             fltActive ? pal.cyan : pal.border, false, 22, 32);

        // Resonance slider
        char resVal[10];
        if (tr.filterOverride) {
            snprintf(resVal, sizeof(resVal), "Q%.1f", resonanceNormToQ(tr.resonance));
        } else {
            snprintf(resVal, sizeof(resVal), "----");
        }
        ui::drawLabeledParam(canvas, pal, 6, 96, 130, "RES", resVal,
                             tr.resonance, tr.filterOverride,
                             fltActive ? pal.coral : pal.border, false, 22, 32);

        // Tall OP-1 Filter Frequency-Response Curve
        ui::drawFilterCurve(canvas, pal, 144, 51, 90, 65,
                            tr.filterType, tr.cutoff, tr.resonance, fltActive, tCol);
    } else {
        // AMP ADSR Sub-Page: spacious A / D / S / R sliders (left) + Tall ADSR Graph (right)
        char aVal[10], dVal[10], sVal[10], rVal[10];
        if (tr.adsrOverride) {
            formatEnvMs(envAttackNormToMs(tr.envAttack), aVal, sizeof(aVal));
            formatEnvMs(envTimeNormToMs(tr.envDecay), dVal, sizeof(dVal));
            snprintf(sVal, sizeof(sVal), "%d%%", static_cast<int>(tr.envSustain * 100.0f + 0.5f));
            formatEnvMs(envTimeNormToMs(tr.envRelease), rVal, sizeof(rVal));
        } else {
            snprintf(aVal, sizeof(aVal), "----");
            snprintf(dVal, sizeof(dVal), "----");
            snprintf(sVal, sizeof(sVal), "----");
            snprintf(rVal, sizeof(rVal), "----");
        }

        ui::drawLabeledParam(canvas, pal, 6, 53, 124, "A", aVal,
                             tr.envAttack, tr.adsrOverride, pal.cyan,
                             state.adsrStage == 0, 12, 30);
        ui::drawLabeledParam(canvas, pal, 6, 69, 124, "D", dVal,
                             tr.envDecay, tr.adsrOverride, pal.amber,
                             state.adsrStage == 1, 12, 30);
        ui::drawLabeledParam(canvas, pal, 6, 85, 124, "S", sVal,
                             tr.envSustain, tr.adsrOverride, pal.mint,
                             state.adsrStage == 2, 12, 30);
        ui::drawLabeledParam(canvas, pal, 6, 101, 124, "R", rVal,
                             tr.envRelease, tr.adsrOverride, pal.violet,
                             state.adsrStage == 3, 12, 30);

        ui::drawAdsrGraph(canvas, pal, 138, 51, 96, 65,
                          tr.envAttack, tr.envDecay, tr.envSustain, tr.envRelease,
                          tr.adsrOverride, tCol, static_cast<int8_t>(state.adsrStage));
    }
}

} // namespace views
} // namespace pond
