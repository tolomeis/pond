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

static const ViewPage kSynthPages[] = {
    {
        "AUTO",
        {
            ";/. Lane      ,// Step or pattern",
            "0-9: Draw     [ ]: Change  (Sh: fine)",
            "ENT: Add lane, step on/off  BS: Clear",
            "DEL: Remove lane      Ct+up: SYNTH"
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
            ", / ; .   : Move Step / Track cursor",
            "Z-M / Q-P : Write note + next step",
            "ENT / BS  : Toggle / Clear step",
            "[/] a l k : Pitch / Acc / Sld / Gate"
        },
        false,
        views::seqOnInput,
        views::seqOnDraw,
        nullptr,
        0
    },
    {
        VIEW_DRUM,
        "DR",
        "DRUM",
        {
            ", / ; .   : Move Step / Drum lane",
            "ENT / Z   : Toggle drum hit",
            "a / 1-8   : Accent / Audition lane",
            "BS / DEL  : Clear cell / Clear lane"
        },
        false,
        views::drumOnInput,
        views::drumOnDraw,
        nullptr,
        0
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
            "REC+PLAY: records knobs  Ct+down: AUTO"
        },
        false,
        views::synthOnInput,
        views::synthOnDraw,
        kSynthPages,
        1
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
    const int to = state.viewPage[state.view] + delta;
    if (to < 0 || to > getViewDef(state.view).belowCount) return false;
    state.viewPage[state.view] = static_cast<uint8_t>(to);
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
