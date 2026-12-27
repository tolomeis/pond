/**
 * @file view_registry.cpp
 * @brief Single source of truth Flash-resident registry of all Pond views.
 */

#include "view_registry.h"

namespace pond {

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
        views::playOnDraw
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
        views::seqOnDraw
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
        views::drumOnDraw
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
        views::bankOnDraw
    },
    {
        VIEW_SYNTH,
        "SY",
        "SYNTH",
        {
            ";/. Pick row   ,// Change (hold)",
            "Z-M / Q-P : Play notes   [/]: Octave",
            "ENT:Page  ' :Engine  BS:Reset page",
            "REC+PLAY: records knobs  DEL: Clear"
        },
        false,
        views::synthOnInput,
        views::synthOnDraw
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
        views::mixOnDraw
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
        views::menuOnDraw
    }
};

static const char* const kSongHelp[4] = {
    "1-8 on END: Add row   BS:Delete d:Dup",
    "Arrows: Move          [ ]: Change",
    "Sh+up/down: Move row  ENT: Edit / Mute",
    "q: From here  l: Play mode  s: Bank"
};

const char* const* getHelpLines(const DawState& state) {
    if (state.view == VIEW_BANK && state.bankSongPage) return kSongHelp;
    return getViewDef(state.view).helpLines;
}

const ViewDef& getViewDef(ViewMode view) {
    uint8_t idx = static_cast<uint8_t>(view);
    if (idx >= VIEW_COUNT) idx = 0;
    return kViews[idx];
}

} // namespace pond
