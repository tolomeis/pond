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

static const char* const SYNC_NAMES[SYNC_COUNT] = {"OFF", "G1"};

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
    if (in.keyPressed('o')) actions::toggleSyncMode(state, audio);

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

void synthOnDraw(M5Canvas& canvas, const UiPalette& pal,
                 const DawState& state, const AudioTelemetry& tel) {
    const uint8_t trIdx = (state.activeTrack < NUM_MELODIC_TRACKS) ? state.activeTrack : 0;
    const TrackConfig& tr = state.tracks[trIdx];
    const uint16_t tCol = trackColor(pal, trIdx);

    // Main Synth Editor Card (y = 20..98)
    ui::drawCard(canvas, pal, 4, 20, 232, 78, tCol, 3);

    // Row 1: Melodic Track Selector Pills (T1 T2 T3) + Engine Badge + Sub-page Pills (FLT | ENV)
    static const char* const TRK_PILLS[NUM_MELODIC_TRACKS] = {"T1", "T2", "T3"};
    for (uint8_t t = 0; t < NUM_MELODIC_TRACKS; ++t) {
        bool sel = (t == trIdx);
        uint16_t col = trackColor(pal, t);
        ui::drawBadge(canvas, pal, 8 + t * 22, 23, 20, 12,
                      sel ? col : pal.bg, sel ? pal.bg : pal.muted, TRK_PILLS[t], 4);
    }

    ui::drawBadge(canvas, pal, 76, 23, 32, 12, engineColor(pal, tr.engine), pal.bg,
                  ENGINE_SHORT_NAMES[tr.engine], 4);

    canvas.setTextColor(pal.muted);
    canvas.drawString("v:Pg", 148, 25);

    const bool isFlt = (state.synthPage == SYNTH_PAGE_FILTER);
    const bool isEnv = (state.synthPage == SYNTH_PAGE_ADSR);
    ui::drawBadge(canvas, pal, 176, 23, 26, 12,
                  isFlt ? pal.cyan : pal.bg, isFlt ? pal.bg : pal.muted, "FLT", 4);
    ui::drawBadge(canvas, pal, 204, 23, 26, 12,
                  isEnv ? pal.amber : pal.bg, isEnv ? pal.bg : pal.muted, "ENV", 4);

    // Row 2: Active Patch Browser Strip + Override Badge
    char patchLbl[32];
    formatPatchLabel(tr.engine, tr.patchIdx, patchLbl, sizeof(patchLbl));
    char patchLine[36];
    snprintf(patchLine, sizeof(patchLine), "< %s >", patchLbl);
    if (strlen(patchLine) > 29) patchLine[29] = '\0';
    canvas.setTextColor(pal.text);
    canvas.drawString(patchLine, 8, 38);

    const bool pageEdited = isEnv ? tr.adsrOverride : tr.filterOverride;
    canvas.setTextColor(pageEdited ? pal.amber : pal.muted);
    canvas.drawString(pageEdited ? "EDIT" : "PTCH", 204, 38);

    canvas.drawFastHLine(8, 49, 224, pal.border);

    // Main Sub-Page Workspace (y = 52..95)
    if (isFlt) {
        const uint8_t ftIdx = (tr.filterType < FLT_COUNT) ? static_cast<uint8_t>(tr.filterType) : 0;
        const bool fltActive = tr.filterOverride && (tr.filterType != FLT_NONE);

        // Filter Type badge + concise key hint
        ui::drawBadge(canvas, pal, 8, 53, 34, 12,
                      fltActive ? pal.amber : pal.bg,
                      fltActive ? pal.bg : pal.muted,
                      tr.filterOverride ? FILTER_SHORT_NAMES[ftIdx] : "PTCH", 5);
        canvas.setTextColor(pal.muted);
        canvas.drawString("x:Typ BS:Rst", 46, 55);

        // Cutoff bar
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
        ui::drawLabeledParam(canvas, pal, 8, 69, 138, "C", cutVal,
                             tr.cutoff, tr.filterOverride,
                             fltActive ? pal.cyan : pal.border, false, 12, 34);

        // Resonance bar
        char resVal[10];
        if (tr.filterOverride) {
            snprintf(resVal, sizeof(resVal), "Q%.1f", resonanceNormToQ(tr.resonance));
        } else {
            snprintf(resVal, sizeof(resVal), "----");
        }
        ui::drawLabeledParam(canvas, pal, 8, 83, 138, "R", resVal,
                             tr.resonance, tr.filterOverride,
                             fltActive ? pal.coral : pal.border, false, 12, 34);

        // Live Filter Frequency-Response Curve widget
        ui::drawFilterCurve(canvas, pal, 150, 53, 81, 41,
                            tr.filterType, tr.cutoff, tr.resonance, fltActive, tCol);
    } else {
        // AMP ADSR Sub-Page: 4 labeled parameter bars (left) + Live ADSR Graph (right)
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

        ui::drawLabeledParam(canvas, pal, 8, 52, 126, "A", aVal,
                             tr.envAttack, tr.adsrOverride, pal.cyan,
                             state.adsrStage == 0, 11, 30);
        ui::drawLabeledParam(canvas, pal, 8, 63, 126, "D", dVal,
                             tr.envDecay, tr.adsrOverride, pal.amber,
                             state.adsrStage == 1, 11, 30);
        ui::drawLabeledParam(canvas, pal, 8, 74, 126, "S", sVal,
                             tr.envSustain, tr.adsrOverride, pal.mint,
                             state.adsrStage == 2, 11, 30);
        ui::drawLabeledParam(canvas, pal, 8, 85, 126, "R", rVal,
                             tr.envRelease, tr.adsrOverride, pal.violet,
                             state.adsrStage == 3, 11, 30);

        ui::drawAdsrGraph(canvas, pal, 138, 52, 93, 42,
                          tr.envAttack, tr.envDecay, tr.envSustain, tr.envRelease,
                          tr.adsrOverride, tCol, static_cast<int8_t>(state.adsrStage));
    }

    // Bottom System / Audio Telemetry Strip (y = 100..118)
    ui::drawCard(canvas, pal, 4, 100, 232, 18, pal.border, 3);
    uint8_t sIdx = (state.syncMode < SYNC_COUNT) ? static_cast<uint8_t>(state.syncMode) : 0;
    char sys[56];
    snprintf(sys, sizeof(sys), "SWG:%u%% SYN:%s DSP:%lu/%luu RAM:%luK",
             state.swingPct,
             SYNC_NAMES[sIdx],
             static_cast<unsigned long>(tel.renderUs),
             static_cast<unsigned long>(tel.blockUs),
             static_cast<unsigned long>(tel.freeHeapBytes / 1024U));
    canvas.setTextColor(pal.cyan);
    canvas.drawString(sys, 8, 105);
}

} // namespace views
} // namespace pond
