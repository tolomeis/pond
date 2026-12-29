/**
 * @file view_registry.cpp
 * @brief Single source of truth Flash-resident registry of all Pond views.
 */

#include "view_registry.h"

namespace pond {

static const ViewPage kBankPages[] = {
    {
        "SONG",
        {
            "1-8 on END: Add row   BS:Delete d:Dup",
            "Arrows: Move          [ ]: Change",
            "Sh+up/down: Move row  ENT: Edit / Mute",
            "q: From here  l: Play mode  s: Bank"
        },
        views::songOnInput,
        views::songOnDraw
    }
};

// Automation belongs to the pattern, like its notes and drum hits
static const ViewPage kPatternPages[] = {
    {
        "AUTO",
        {
            ";/. Lane      ,// Step or pattern",
            "0-9: Draw     [ ]: Change  (Sh: fine)",
            "ENT: Add lane, step on/off  BS: Clear",
            "DEL: Remove lane      Ct+up: Back"
        },
        views::automationOnInput,
        views::automationOnDraw
    }
};

static const ViewDef kViews[VIEW_COUNT] = {
    {
        VIEW_PLAY,
        "PL",
        "PLAY",
        {
            "Z-M / Q-P : Play notes (or 808 pads)",
            "ENTER     : Toggle LIVE REC arm",
            ", / .     : Prev / Next Patch",
            "'  [/]    : Engine / Octave"
        },
        false,
        views::playOnInput,
        views::playOnDraw,
        nullptr,
        0
    },
    {
        VIEW_SEQ,
        "SQ",
        "SEQ",
        {
            "Arrows: Step, track. Top row: pattern",
            "Z-M/Q-P: Note, chord   Sh: Add to step",
            "[ ]: Pitch  a: Accent  l: Slide",
            "k: Length  ENT/BS: On/Off  Ct+dn: AUTO"
        },
        false,
        views::seqOnInput,
        views::seqOnDraw,
        kPatternPages,
        1
    },
    {
        VIEW_DRUM,
        "DR",
        "DRUM",
        {
            "Arrows: Step, drum. Top row: pattern",
            "ENT / Z   : Toggle drum hit",
            "a / 1-8   : Accent / Audition lane",
            "BS / DEL: Clear hit / row Ct+down:AUTO"
        },
        false,
        views::drumOnInput,
        views::drumOnDraw,
        kPatternPages,
        1
    },
    {
        VIEW_BANK,
        "BK",
        "BANK",
        {
            ", / ; .   : Select slot P1-P8 (or 1-8)",
            "ENT / e   : Edit slot / Enable-Skip",
            "q / l / s : Queue / Play mode / Song",
            "c / v / BS: Copy / Paste / Clear slot"
        },
        false,
        views::bankOnInput,
        views::bankOnDraw,
        kBankPages,
        1
    },
    {
        VIEW_SYNTH,
        "SY",
        "SYNTH",
        {
            ";/. Pick row   ,// Change (hold)",
            "Z-M / Q-P : Play notes   [/]: Octave",
            "ENT:Page  ' :Engine  BS:Reset page",
            "REC+PLAY: records knob movements"
        },
        false,
        views::synthOnInput,
        views::synthOnDraw,
        nullptr,
        0
    },
    {
        VIEW_MIX,
        "MX",
        "MIX",
        {
            ", / /     : Select channel strip",
            "; / .     : Channel Volume Up/Down",
            "1-4 / s   : Mute track / Solo",
            "[/]       : Adjust Swing"
        },
        true,
        views::mixOnInput,
        views::mixOnDraw,
        nullptr,
        0
    },
    {
        VIEW_MENU,
        "MN",
        "MENU",
        {
            "; / .     : Scroll Menu / File list",
            ", / / ENT : Adjust setting / Open",
            "Save / Load: ;/. row  ,// on-off",
            "Load list : ENT Open / 2xDEL Delete"
        },
        true,
        views::menuOnInput,
        views::menuOnDraw,
        nullptr,
        0
    }
};

const ViewPage* activeSubPage(const DawState& state) {
    const ViewDef& def = getViewDef(state.view);
    const uint8_t page = state.viewPage[def.id];
    return (page > 0 && page <= def.belowCount) ? &def.below[page - 1] : nullptr;
}

const char* pageName(const DawState& state) {
    const ViewPage* page = activeSubPage(state);
    return page ? page->name : getViewDef(state.view).fullName;
}

bool changePage(DawState& state, int delta) {
    const ViewDef& def = getViewDef(state.view);
    const int to = state.viewPage[def.id] + delta;
    if (to < 0 || to > def.belowCount) return false;
    state.viewPage[def.id] = static_cast<uint8_t>(to);
    if (to > 0 && (state.view == VIEW_SEQ || state.view == VIEW_DRUM)) { // AUTO adds lanes for the active track
        state.activeTrack = (state.view == VIEW_DRUM) ? DRUM_TRACK : state.seqTrack;
        state.autoRow = 0;
    }
    state.dirty = true;
    return true;
}

const char* const* getHelpLines(const DawState& state) {
    const ViewPage* page = activeSubPage(state);
    return page ? page->helpLines : getViewDef(state.view).helpLines;
}

const ViewDef& getViewDef(ViewMode view) {
    uint8_t idx = static_cast<uint8_t>(view);
    if (idx >= VIEW_COUNT) idx = 0;
    return kViews[idx];
}

} // namespace pond
