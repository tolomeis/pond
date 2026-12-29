#pragma once

/**
 * @file patch_names.h
 * @brief Flash-resident lookup tables and formatting helpers for AMY presets & MIDI notes.
 *
 * All string arrays use `static const char* const` so both the strings and the pointer
 * tables stay in Flash (`.rodata`) without consuming ESP32-S3 SRAM.
 */

#include "daw_types.h"
#include <stdio.h>

namespace pond {

static const char* const ENGINE_SHORT_NAMES[ENGINE_COUNT] = {
    "JUNO", "DX7", "PIANO", "ANALOG", "ADDIT", "808DR"
};

/** @brief Up to four letters, for tight places. */
static const char* const ENGINE_TAGS[ENGINE_COUNT] = {"JUNO", "DX7", "PNO", "ANLG", "ADDT", "DRUM"};

// Authentic AMY Juno-6 patch names (AMY patch numbers 0..39; 40..127 fall back to numbered label)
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

// Authentic AMY DX7 FM patch names (AMY patch numbers 128..159; 160..255 fall back to numbered label)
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

/**
 * @brief Formats a human-readable preset label (e.g. "J33 Lead I" or "D11 E.Piano 1").
 * @param engine   Active EngineType on the track.
 * @param patchIdx 0-based patch index within that engine.
 * @param out      Destination character buffer.
 * @param outLen   Size of `out` in bytes (always null-terminated).
 */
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
            static const char* const PIANO_NAMES[PIANO_PATCH_COUNT] = {
                "P01 DX7 Piano",
                "P02 DX7 E.Piano",
                "P03 Juno Piano"
            };
            snprintf(out, outLen, "%s", PIANO_NAMES[patchIdx % PIANO_PATCH_COUNT]);
            break;
        }
        case ENGINE_ANALOG:
        case ENGINE_ADDITIVE:
            snprintf(out, outLen, "%c%02u %s", engine == ENGINE_ANALOG ? 'A' : 'H',
                     patchIdx % ENGINE_PRESET_COUNT + 1, enginePresetName(engine, patchIdx));
            break;
        case ENGINE_DRUMS:
            snprintf(out, outLen, "TR-808 Drum Kit");
            break;
        default:
            snprintf(out, outLen, "Init Patch");
            break;
    }
}

/**
 * @brief Formats a MIDI note number as standard pitch notation (e.g. 60 -> "C4", 61 -> "C#4").
 *        Values <= 0 (rest) or > 127 format as "---".
 */
static inline void formatMidiNote(int note, char* out, size_t outLen) {
    static const char* const NAMES[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    if (note <= 0 || note > 127) {
        snprintf(out, outLen, "---");
        return;
    }
    int oct = (note / 12) - 1; // MIDI octave convention: note 12 = C0, note 60 = C4
    snprintf(out, outLen, "%s%d", NAMES[note % 12], oct);
}

/**
 * @brief Formats a MIDI note into 2 characters to fit inside narrow 11px SEQ grid cells.
 *        Uppercase = natural note ("C4"), lowercase = sharp ("c4" means C#4).
 */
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
