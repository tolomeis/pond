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
            "q / l     : Queue next bar / Loop-1",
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
            ";/. ,// ' : Track / Patch / Engine",
            "v / ENT   : Toggle FLT <-> ADSR view",
            "FLT: q/w Cut a/s Res x:Type Sh+x:Rst",
            "ENV: q/w A e/r D a/s S d/f R BS:Rst"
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
            "o / [/]   : PO-Sync G1 / Swing"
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
            "Save      : Type name + ENT (ESC:Bk)",
            "Load      : ENT Load / 2xDEL Delete"
        },
        true,
        views::menuOnInput,
        views::menuOnDraw
    }
};

const ViewDef& getViewDef(ViewMode view) {
    uint8_t idx = static_cast<uint8_t>(view);
    if (idx >= VIEW_COUNT) idx = 0;
    return kViews[idx];
}

} // namespace pond
