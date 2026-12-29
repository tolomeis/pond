#pragma once

/**
 * @file song_text.h
 * @brief Pond's human-readable song format (see `docs/song-format.md`): writer and parser.
 *
 * Works one line at a time with no heap and no file access, so the same code serves the
 * Cardputer, Linux and a future web build.
 */

#include "daw_types.h"

#include <stddef.h>
#include <stdint.h>

namespace pond {
namespace songtext {

static constexpr int FORMAT_VERSION = 3; ///< 1 and 2 were binary
static constexpr size_t MAX_LINE = 400;  ///< Fits 16 chords of four notes

/** @brief What a file contains, or what to save/load. */
enum Part : uint8_t {
    PART_SOUNDS   = 0x01, ///< Engines, knobs, volumes, effects
    PART_PATTERNS = 0x02, ///< Patterns, tempo, swing, title, author
    PART_MIDI     = 0x04, ///< Each track's MIDI output
    PART_ALL      = 0x07
};

/** @brief Everything a file can hold except its patterns. Starts out as a default song. */
struct Song {
    Song();
    TrackConfig tracks[NUM_TRACKS];
    float globals[GLOBAL_PARAM_COUNT];
    uint16_t bpm = 120;
    uint8_t swing = 50;
    int8_t loopPattern = -1;  ///< Pattern to loop alone, or -1
    MidiConfig midi;          ///< Only the per-track output fields are used
    char title[SONG_TITLE_LEN] = {0};
    char author[SONG_AUTHOR_LEN] = {0};
    char license[SONG_LICENSE_LEN] = {0};
    uint8_t parts = 0;        ///< `Part` mask found in the file
    uint16_t skipped = 0;     ///< Lines that made no sense (typos, or features of a newer Pond)
    int version = 0;          ///< 0 = not a Pond text file
};

/** @brief Receives the text piece by piece. Returns false on a write error. */
using Sink = bool (*)(void* ctx, const char* text, size_t len);

/** @brief Writes `parts` of the current song. */
bool write(const DawState& state, uint8_t parts, Sink sink, void* ctx);

/** @brief Feed it a file in pieces of any size, then call `finish()`. Never fails: bad lines are counted. */
class Parser {
public:
    /** @param bank Where patterns go, or null to only look at what the file contains. */
    Parser(Song& song, PatternBank* bank) : _song(song), _bank(bank) {}
    void feed(const char* data, size_t len);
    void finish();

private:
    enum Section : uint8_t { SEC_HEADER, SEC_TRACK, SEC_EFFECTS, SEC_MIDI, SEC_PATTERN, SEC_SONG, SEC_UNKNOWN };
    void parseLine(char* line);
    bool parseSection(char* name);
    bool parseHeader(char* key, char* value);
    bool parseTrack(char* key, char* value);
    bool parseEffects(char* key, char* value);
    bool parseMidi(char* key, char* value);
    bool parsePattern(char* key, char* value);
    bool parseSong(char* key, char* value);

    Song& _song;
    PatternBank* _bank;
    Section _section = SEC_HEADER;
    uint8_t _index = 0;      ///< Track or pattern of the current section
    bool _tooLong = false;
    size_t _len = 0;
    char _line[MAX_LINE];
};

/** @brief Puts parsed patterns, arrangement, tempo and title into `state`, ready to edit. */
void applyPatterns(DawState& state, const Song& song, const PatternBank& bank, const char* fileName);

/** @brief Puts parsed engines, knobs and effects into `state`. */
void applySounds(DawState& state, const Song& song);

} // namespace songtext
} // namespace pond
