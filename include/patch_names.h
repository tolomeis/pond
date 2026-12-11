#pragma once

#include "daw_types.h"
#include <stdio.h>

namespace pond {

static const char* const ENGINE_SHORT_NAMES[ENGINE_COUNT] = {
    "JUNO", "DX7", "PIANO", "808DR"
};

static const char* const VIEW_NAMES[VIEW_COUNT] = {
    "PLAY", "SEQ", "DRUM", "SYNTH", "MIX"
};

static const char* const VIEW_SHORT_TABS[VIEW_COUNT] = {
    "PL", "SQ", "DR", "SY", "MX"
};

// Authentic AMY Juno-6 patch names (0..39)
static const char* const JUNO_PRESET_NAMES[] = {
    "Brass Set 1", "Brass Swell", "Trumpet",     "Flutes",
    "Mov Strings", "Brass+Str",   "Choir",       "Piano I",
    "Organ I",     "Organ II",    "Combo Organ", "Calliope",
    "Donald Plk",  "Celeste",     "E.Piano I",   "E.Piano II",
    "Clock Chime", "Steel Drums", "Xylophone",   "Brass III",
    "Fanfare",     "String III",  "Pizzicato",   "High Strings",
    "Bass Clarn",  "Eng Horn",    "Brass Ens",   "Guitar",
    "Koto",        "Dark Pluck",  "Funky I",     "Synth Bass 1",
    "Lead I",      "Lead II",     "Lead III",    "Funky II",
    "Synth Bass 2","Funky III",   "Thud Wah",    "Going Up"
};

static const char* const DX7_PRESET_NAMES[] = {
    "Brass 1",     "Brass 2",     "Brass 3",     "Strings 1",
    "Strings 2",   "Strings 3",   "Orchestra",   "Piano 1",
    "Piano 2",     "Piano 3",     "E.Piano 1",   "Guitar 1",
    "Guitar 2",    "Syn-Lead 1",  "Bass 1",      "Bass 2",
    "E.Organ 1",   "Pipes 1",     "Harpsich 1",  "Clav 1",
    "Vibe 1",      "Marimba",     "Koto",        "Flute 1",
    "Orch-Chime",  "Tub Bells",   "Steel Drum",  "Timpani",
    "Refs Whistle","Voice 1",     "Train",       "Take Off"
};

static inline void formatPatchLabel(EngineType engine, uint8_t patchIdx, char* out, size_t outLen) {
    switch (engine) {
        case ENGINE_JUNO: {
            constexpr size_t count = sizeof(JUNO_PRESET_NAMES) / sizeof(JUNO_PRESET_NAMES[0]);
            if (patchIdx < count) {
                snprintf(out, outLen, "J%02u %s", patchIdx + 1, JUNO_PRESET_NAMES[patchIdx]);
            } else {
                snprintf(out, outLen, "J%03u Juno", patchIdx + 1);
            }
            break;
        }
        case ENGINE_DX7: {
            constexpr size_t count = sizeof(DX7_PRESET_NAMES) / sizeof(DX7_PRESET_NAMES[0]);
            if (patchIdx < count) {
                snprintf(out, outLen, "D%02u %s", patchIdx + 1, DX7_PRESET_NAMES[patchIdx]);
            } else {
                snprintf(out, outLen, "D%03u DX7", patchIdx + 1);
            }
            break;
        }
        case ENGINE_PIANO: {
            static const char* const PIANO_NAMES[4] = {
                "P01 DX7 Piano",
                "P02 DX7 E.Piano",
                "P03 Juno Piano",
                "P04 Grand (2v)"
            };
            snprintf(out, outLen, "%s", PIANO_NAMES[patchIdx % 4]);
            break;
        }
        case ENGINE_DRUMS:
            snprintf(out, outLen, "TR-808 Drum Kit");
            break;
        default:
            snprintf(out, outLen, "Init Patch");
            break;
    }
}

static inline void formatMidiNote(int note, char* out, size_t outLen) {
    static const char* const NAMES[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    if (note <= 0 || note > 127) {
        snprintf(out, outLen, "---");
        return;
    }
    int oct = (note / 12) - 1;
    snprintf(out, outLen, "%s%d", NAMES[note % 12], oct);
}

static inline void formatMidiShort(int note, char* out, size_t outLen) {
    static const char* const NAMES[12] = {
        "C", "c", "D", "d", "E", "F", "f", "G", "g", "A", "a", "B"
    };
    if (note <= 0 || note > 127) {
        snprintf(out, outLen, "..");
        return;
    }
    int oct = (note / 12) - 1;
    if (oct < 0) oct = 0;
    if (oct > 9) oct = 9;
    snprintf(out, outLen, "%s%d", NAMES[note % 12], oct);
}

} // namespace pond
