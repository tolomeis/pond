/**
 * @file song_text.cpp
 * @brief Text song writer and parser (see `song_text.h` and `docs/song-format.md`).
 */

#include "song_text.h"
#include "patch_names.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace pond {
namespace songtext {

namespace {

// These words are the file format: add new ones, never change them
const char* const ENGINE_KEYS[ENGINE_COUNT] = {"juno", "dx7", "piano", "analog", "additive", "drums"};
const char* const TRACK_KEYS[P_OSC1] = {
    "volume", "cutoff", "resonance", "filter", "attack", "decay", "sustain", "release",
    "lfo rate", "lfo depth", "lfo shape", "lfo target", "delay", "reverb"
};
const char* const ANALOG_KEYS[6] = {"shape", "width", "detune", "sub", "noise", "filter env"};
const char* const ADDITIVE_KEYS[6] = {"bright", "even", "peak", "damp", "move", "speed"};
const char* const EFFECT_KEYS[GLOBAL_PARAM_COUNT] = {"delay time", "delay feedback", "reverb size", "dust", "wobble", "age"};
const char* const TRACK_WORDS[NUM_TRACKS] = {"t1", "t2", "t3", "drums"};
const char* const OLD_TRACK_WORDS[NUM_TRACKS] = {"lead", "bass", "keys", "drums"}; // Still read, never written

bool same(const char* a, const char* b) {
    while (*a && *b) {
        if (tolower(static_cast<unsigned char>(*a++)) != tolower(static_cast<unsigned char>(*b++))) return false;
    }
    return *a == *b;
}

/** @brief Track called `word`, or -1. */
int findTrack(const char* word) {
    for (int t = 0; t < NUM_TRACKS; ++t) {
        if (same(TRACK_WORDS[t], word) || same(OLD_TRACK_WORDS[t], word)) return t;
    }
    return -1;
}

/** @brief Text after `prefix` (any case), or null if `s` starts differently. */
char* after(char* s, const char* prefix) {
    for (; *prefix; ++s, ++prefix) {
        if (tolower(static_cast<unsigned char>(*s)) != *prefix) return nullptr;
    }
    return s;
}

char* trim(char* s) {
    while (*s && isspace(static_cast<unsigned char>(*s))) ++s;
    char* end = s + strlen(s);
    while (end > s && isspace(static_cast<unsigned char>(end[-1]))) --end;
    *end = '\0';
    return s;
}

/** @brief File name of a track parameter, or null if this engine has no such knob. */
const char* paramKey(EngineType engine, uint8_t id) {
    if (id < P_OSC1) return TRACK_KEYS[id];
    if (id == P_VOICES) return "voices";
    if (id == P_DRIVE) return "drive";
    if (id == P_DUCK) return "duck";
    if (id > P_OSC6) return nullptr;
    if (engine == ENGINE_ANALOG) return ANALOG_KEYS[id - P_OSC1];
    return (engine == ENGINE_ADDITIVE) ? ADDITIVE_KEYS[id - P_OSC1] : nullptr;
}

uint8_t findParam(EngineType engine, const char* key) {
    for (uint8_t id = 0; id < TRACK_PARAM_COUNT; ++id) {
        const char* k = paramKey(engine, id);
        if (k && same(k, key)) return id;
    }
    return P_NONE;
}

/** @brief Whole number in `[lo, hi]` with nothing after it. */
bool parseInt(const char* s, long lo, long hi, long& out) {
    char* end = nullptr;
    const long v = strtol(s, &end, 10);
    if (end == s || *end != '\0' || v < lo || v > hi) return false;
    out = v;
    return true;
}

/** @brief `65%` or `65` -> 0.65. */
bool parsePercent(const char* s, float& out) {
    char* end = nullptr;
    const float v = strtof(s, &end);
    if (end == s || isnan(v)) return false;
    if (*end == '%') ++end;
    if (*end != '\0') return false;
    out = (v < 0.0f) ? 0.0f : (v > 100.0f ? 1.0f : v * 0.01f);
    return true;
}

bool parseParam(EngineType engine, uint8_t id, const char* s, float& out) {
    const ParamDef& def = paramDef(id);
    if (!def.options) return parsePercent(s, out);
    if (id == P_LFO_DEST) {
        const uint8_t target = findParam(engine, s);
        for (int i = 0; i < LFO_DEST_COUNT; ++i) {
            if (LFO_DEST_PARAM[i] != target) continue;
            if (engine == ENGINE_DRUMS && i < LFO_DEST_FIRST_DRUM) return false;
            out = static_cast<float>(i);
            return true;
        }
        return false;
    }
    for (uint8_t i = 0; i < def.options; ++i) {
        if (!same(def.labels[i], s)) continue;
        out = static_cast<float>(i);
        return true;
    }
    return false;
}

/** @brief Reads `C4`, `F#3` or `Eb2`, and moves `s` past it. 0 if it isn't a note. */
uint8_t parsePitch(const char*& s) {
    static const int8_t OFFSETS[7] = {9, 11, 0, 2, 4, 5, 7}; // A..G
    const char letter = static_cast<char>(toupper(static_cast<unsigned char>(*s)));
    if (letter < 'A' || letter > 'G') return 0;
    int note = OFFSETS[letter - 'A'];
    ++s;
    if (*s == '#') { ++note; ++s; }
    else if (*s == 'b') { --note; ++s; }
    // By hand: `strtol` would take the `+` that joins the notes of a chord as a sign
    const bool below = (*s == '-');
    if (below) ++s;
    if (!isdigit(static_cast<unsigned char>(*s))) return 0;
    const int octave = below ? '0' - *s : *s - '0';
    ++s;
    note += (octave + 1) * 12;
    return (note >= 1 && note <= 127) ? static_cast<uint8_t>(note) : 0;
}

/** @brief A note or a chord (`C4+E4+G4`), then `/1..4` (length in quarters) or `:2..16` (in steps), `!` and `~`. */
bool parseStep(const char* s, MelodicStep& out) {
    MelodicStep st;
    while (true) {
        const uint8_t note = parsePitch(s);
        if (note == 0 || !st.addNote(note)) return false;
        if (*s != '+') break;
        ++s;
    }
    for (; *s; ++s) {
        if (*s == '!') st.flags |= STEP_ACCENT;
        else if (*s == '~') st.flags |= STEP_SLIDE;
        else if (*s == '/' && s[1] >= '1' && s[1] <= '4') st.gate = static_cast<uint8_t>(*++s - '0');
        else if (*s == ':') {
            char* end = nullptr;
            const long steps = strtol(s + 1, &end, 10);
            if (end == s + 1 || steps < 2 || steps > NUM_STEPS) return false;
            st.gate = stepsToGate(static_cast<uint8_t>(steps));
            s = end - 1; // The loop moves past the last digit
        }
        else return false;
    }
    out = st;
    return true;
}

/** @brief Keeps printable bytes, and never cuts a UTF-8 character in half. */
void copyText(char* out, size_t size, const char* in) {
    size_t n = 0;
    while (*in && n + 1 < size) {
        const unsigned char c = static_cast<unsigned char>(*in++);
        if (c >= 0x20 && c != 0x7F) out[n++] = static_cast<char>(c);
    }
    if ((static_cast<unsigned char>(*in) & 0xC0U) == 0x80U) {
        while (n > 0 && (static_cast<unsigned char>(out[n - 1]) & 0xC0U) == 0x80U) --n;
        if (n > 0) --n;
    }
    out[n] = '\0';
}

// ---- Writer -------------------------------------------------------------------

/** @brief Builds one line at a time. */
class Lines {
public:
    Lines(Sink sink, void* ctx) : _sink(sink), _ctx(ctx) {}
    void add(const char* fmt, ...) __attribute__((format(printf, 2, 3))) {
        va_list args;
        va_start(args, fmt);
        const int n = vsnprintf(_buf + _len, sizeof(_buf) - _len, fmt, args);
        va_end(args);
        if (n < 0 || static_cast<size_t>(n) >= sizeof(_buf) - _len) ok = false;
        else _len += static_cast<size_t>(n);
    }
    void end() {
        while (_len > 0 && _buf[_len - 1] == ' ') --_len;
        _buf[_len++] = '\n';
        ok = ok && _sink(_ctx, _buf, _len);
        _len = 0;
    }
    size_t length() const { return _len; }
    bool ok = true;

private:
    Sink _sink;
    void* _ctx;
    size_t _len = 0;
    char _buf[MAX_LINE];
};

/** @brief Percent with at most one decimal: exact enough to restore any knob or motion value. */
void addPercent(Lines& out, float v, const char* suffix) {
    const int tenths = static_cast<int>(v * 1000.0f + 0.5f);
    if (tenths % 10) out.add("%d.%d%s", tenths / 10, tenths % 10, suffix);
    else out.add("%d%s", tenths / 10, suffix);
}

void writeParam(Lines& out, const char* key, EngineType engine, uint8_t id, float v) {
    out.add("%s: ", key);
    if (id == P_LFO_DEST) {
        const char* target = paramKey(engine, LFO_DEST_PARAM[static_cast<int>(clampParam(id, v))]);
        out.add("%s", target ? target : TRACK_KEYS[P_CUTOFF]);
    } else if (paramDef(id).options) {
        out.add("%s", paramDef(id).labels[static_cast<int>(clampParam(id, v))]);
    } else {
        addPercent(out, v, "%");
        char shown[16];
        formatEngineParam(engine, id, v, shown, sizeof(shown));
        const size_t n = strlen(shown);
        const bool isPercent = n > 0 && shown[n - 1] == '%' && !(engine == ENGINE_ANALOG && id == P_OSC2);
        if (!isPercent) { // Say what the knob position means
            while (out.length() < 20) out.add(" ");
            out.add(" # %s", shown);
        }
    }
    out.end();
}

void writeTrack(Lines& out, uint8_t t, const TrackConfig& tr) {
    out.end();
    out.add("[track %u]", t + 1U);
    out.end();
    out.add("engine: %s", ENGINE_KEYS[tr.engine]);
    out.end();
    if (t != DRUM_TRACK) {
        char label[32];
        formatPatchLabel(tr.engine, tr.patchIdx, label, sizeof(label));
        out.add("patch: %u", tr.patchIdx + 1U);
        while (out.length() < 20) out.add(" ");
        out.add(" # %s", label);
        out.end();
    }
    if (tr.muted) {
        out.add("muted: yes");
        out.end();
    }
    const TrackConfig fresh(tr.engine, tr.patchIdx, 0.0f);
    bool lfo = false; // Listed once any of its knobs has been touched, even at depth 0
    for (uint8_t id = 0; id < TRACK_PARAM_COUNT; ++id) {
        if (paramDef(id).flags & PF_LFO) lfo |= tr.p[id] != fresh.p[id];
    }
    for (uint8_t id = 0; id < TRACK_PARAM_COUNT; ++id) {
        const uint8_t flags = paramDef(id).flags;
        const char* key = paramKey(tr.engine, id);
        if (!key) continue;
        if (t == DRUM_TRACK && (flags & PF_MELODIC)) continue;
        // Knobs left alone are not listed: the patch keeps its own filter and envelope
        if ((flags & PF_FILTER) && !tr.filterOverride) continue;
        if ((flags & PF_ADSR) && !tr.adsrOverride) continue;
        if ((flags & PF_LFO) && !lfo) continue;
        if ((flags & PF_FX) && tr.p[id] <= 0.0f) continue;
        writeParam(out, key, tr.engine, id, tr.p[id]);
    }
}

void writeNoteRow(Lines& out, const char* key, const MelodicStep* steps) {
    bool any = false;
    for (int s = 0; s < NUM_STEPS; ++s) any |= !steps[s].empty();
    if (!any) return;
    out.add("%s: ", key);
    for (int s = 0; s < NUM_STEPS; ++s) {
        const MelodicStep& st = steps[s];
        char cell[32] = ".";
        if (!st.empty()) {
            char chord[24] = ""; // C#4+E4+G#4
            for (int i = 0; i < st.count(); ++i) {
                char name[8];
                formatMidiNote(st.notes[i], name, sizeof(name));
                const size_t used = strlen(chord);
                snprintf(chord + used, sizeof(chord) - used, "%s%s", i ? "+" : "", name);
            }
            char gate[4] = "";
            if (st.gate > GATE_FULL_STEP && st.gate <= GATE_MAX) snprintf(gate, sizeof(gate), ":%u", gateToSteps(st.gate));
            else if (st.gate >= 1 && st.gate <= GATE_FULL_STEP && st.gate != 2) snprintf(gate, sizeof(gate), "/%u", st.gate);
            snprintf(cell, sizeof(cell), "%s%s%s%s", chord, gate,
                     (st.flags & STEP_ACCENT) ? "!" : "", (st.flags & STEP_SLIDE) ? "~" : "");
        }
        if (s > 0 && s % 4 == 0) out.add("| ");
        out.add("%-4s ", cell);
    }
    out.end();
}

void writeSong(Lines& out, const PatternBank& bank) {
    if (!bank.rowCount) return;
    out.end();
    out.add("[song]");
    out.end();
    if (!bank.songMode) {
        out.add("enabled: no");
        out.end();
    }
    for (int i = 0; i < bank.rowCount && i < MAX_SONG_ROWS; ++i) {
        const SongRow& row = bank.rows[i];
        out.add("play: %u x%u", row.pattern + 1U, row.repeats);
        if (row.transpose) out.add(" %+d", row.transpose);
        if (row.mutes) out.add(" mute");
        for (int t = 0; t < NUM_TRACKS; ++t) if ((row.mutes >> t) & 1U) out.add(" %s", TRACK_WORDS[t]);
        out.end();
    }
    out.add("end: %s", bank.songStops ? "stop" : "loop");
    out.end();
}

bool hasContent(const Pattern& pat) {
    for (const auto& row : pat.melodic) for (const MelodicStep& st : row) if (!st.empty()) return true;
    for (uint8_t m : pat.drumMask) if (m) return true;
    for (const MotionLane& lane : pat.motion) if (lane.used()) return true;
    return false;
}

void writePattern(Lines& out, uint8_t p, const Pattern& pat, const DawState& state) {
    if (!pat.enabled && !hasContent(pat)) return;
    out.end();
    out.add("[pattern %u]", p + 1U);
    out.end();
    if (!pat.enabled) {
        out.add("play: no");
        out.end();
    }
    for (int t = 0; t < NUM_MELODIC_TRACKS; ++t) writeNoteRow(out, TRACK_WORDS[t], pat.melodic[t]);
    for (int l = 0; l < NUM_DRUM_LANES; ++l) {
        bool any = false;
        for (int s = 0; s < NUM_STEPS; ++s) any |= ((pat.drumMask[s] >> l) & 1U) != 0;
        if (!any) continue;
        out.add("%c%c: ", tolower(DRUM_LANE_SHORT[l][0]), tolower(DRUM_LANE_SHORT[l][1]));
        for (int s = 0; s < NUM_STEPS; ++s) {
            const bool hit = ((pat.drumMask[s] >> l) & 1U) != 0;
            const bool accent = ((pat.drumAccent[s] >> l) & 1U) != 0;
            out.add("%s%c", (s > 0 && s % 4 == 0) ? "|" : "", hit ? (accent ? 'X' : 'x') : '.');
        }
        out.end();
    }
    for (const MotionLane& lane : pat.motion) {
        if (!lane.used() || lane.track >= NUM_TRACKS) continue;
        if (isGlobalParam(lane.param)) {
            out.add("motion all %s: ", EFFECT_KEYS[lane.param - P_GLOBAL_FIRST]);
        } else {
            const char* key = paramKey(state.tracks[lane.track].engine, lane.param);
            if (!key) continue; // Recorded on an engine the track no longer uses
            out.add("motion %u %s: ", lane.track + 1U, key);
        }
        for (int s = 0; s < NUM_STEPS; ++s) {
            if (s > 0 && s % 4 == 0) out.add("| ");
            if (lane.val[s] == MOTION_EMPTY) out.add(".");
            else addPercent(out, static_cast<float>(lane.val[s]) / MOTION_SCALE, "");
            out.add(" ");
        }
        out.end();
    }
}

void writeMidi(Lines& out, const MidiConfig& midi) {
    static const char* const ROUTES[ROUTE_COUNT] = {"internal", "external", "both"};
    static const char* const PORTS[4] = {"serial+usb", "serial", "usb", "serial+usb"};
    out.end();
    out.add("[midi]");
    out.end();
    for (uint8_t t = 0; t < NUM_TRACKS; ++t) {
        out.add("track %u: %s, channel %u, %s", t + 1U, ROUTES[midi.trackRoute[t]],
                (midi.trackOutCh[t] & 0x0FU) + 1U, PORTS[midi.trackPorts[t] & 0x03U]);
        if (midi.trackProgram[t] >= 0) out.add(", program %d", midi.trackProgram[t] + 1);
        out.end();
    }
}

} // namespace

Song::Song() {
    tracks[1].p[P_VOICES] = 1.0f; // One MONO track to begin with, good for basses
    tracks[DRUM_TRACK] = TrackConfig(ENGINE_DRUMS, 0, paramDef(P_VOLUME).def);
    for (int i = 0; i < GLOBAL_PARAM_COUNT; ++i) globals[i] = paramDef(static_cast<uint8_t>(P_GLOBAL_FIRST + i)).def;
}

bool write(const DawState& state, uint8_t parts, Sink sink, void* ctx) {
    Lines out(sink, ctx);
    out.add("pond %d", FORMAT_VERSION);
    out.end();
    if (state.songTitle[0]) { out.add("title: %s", state.songTitle); out.end(); }
    if (state.songAuthor[0]) { out.add("author: %s", state.songAuthor); out.end(); }
    if (state.songLicense[0]) { out.add("license: %s", state.songLicense); out.end(); }
    if (parts & PART_PATTERNS) {
        out.add("bpm: %u", state.bpm);
        out.end();
        out.add("swing: %u%%", state.swingPct);
        out.end();
        if (state.loopSinglePattern) {
            out.add("loop: %u", state.currentPlayPattern + 1U);
            out.end();
        }
    }
    if (parts & PART_SOUNDS) {
        for (uint8_t t = 0; t < NUM_TRACKS; ++t) writeTrack(out, t, state.tracks[t]);
        out.end();
        out.add("[effects]");
        out.end();
        for (int i = 0; i < GLOBAL_PARAM_COUNT; ++i) {
            const uint8_t id = static_cast<uint8_t>(P_GLOBAL_FIRST + i);
            if (id >= P_DUST && state.globals[i] <= 0.0f) continue; // Off. Older readers don't know these
            writeParam(out, EFFECT_KEYS[i], ENGINE_JUNO, id, state.globals[i]);
        }
    }
    if (parts & PART_MIDI) writeMidi(out, state.midi);
    if (parts & PART_PATTERNS) {
        writeSong(out, state.editBank);
        for (uint8_t p = 0; p < NUM_PATTERNS; ++p) writePattern(out, p, state.editBank.slots[p], state);
    }
    return out.ok;
}

// ---- Parser -------------------------------------------------------------------

void Parser::feed(const char* data, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        const char c = data[i];
        if (c == '\n' || c == '\r') {
            finish();
        } else if (_len + 1 < sizeof(_line)) {
            _line[_len++] = c ? c : ' ';
        } else {
            _tooLong = true;
        }
    }
}

void Parser::finish() {
    _line[_len] = '\0';
    if (_tooLong) ++_song.skipped;
    else if (_len > 0) parseLine(_line);
    _tooLong = false;
    _len = 0;
}

void Parser::parseLine(char* line) {
    if (_song.version == 0) { // The first line says what the file is
        if (memcmp(line, "\xEF\xBB\xBF", 3) == 0) line += 3; // Some editors add this mark
        line = trim(line);
        long v = 0;
        if (strncmp(line, "pond ", 5) == 0 && parseInt(trim(line + 5), 1, 9999, v)) _song.version = static_cast<int>(v);
        else _song.version = -1;
        return;
    }
    if (_song.version < 0) return;

    line = trim(line);
    // Free text may contain '#'; everywhere else it starts a comment, except inside notes like C#4
    char* colon = strchr(line, ':');
    if (*line == '[' || !colon) colon = nullptr;
    if (colon) *colon = '\0';
    const bool freeText = colon && _section == SEC_HEADER &&
                          (same(trim(line), "title") || same(trim(line), "author") || same(trim(line), "license"));
    if (colon) *colon = ':';
    if (!freeText) {
        for (char* c = line; *c; ++c) {
            if (*c == '#' && (c == line || isspace(static_cast<unsigned char>(c[-1])))) {
                *c = '\0';
                break;
            }
        }
        line = trim(line);
    }
    if (*line == '\0') return;

    if (*line == '[') {
        char* close = strchr(line, ']');
        if (close) *close = '\0';
        if (!close || !parseSection(trim(line + 1))) {
            _section = SEC_UNKNOWN;
            ++_song.skipped;
        }
        return;
    }
    if (_section == SEC_UNKNOWN) return; // Counted once, at its heading

    colon = strchr(line, ':');
    if (!colon) {
        ++_song.skipped;
        return;
    }
    *colon = '\0';
    char* key = trim(line);
    char* value = trim(colon + 1);
    bool ok = false;
    switch (_section) {
        case SEC_HEADER:  ok = parseHeader(key, value); break;
        case SEC_TRACK:   ok = parseTrack(key, value); break;
        case SEC_EFFECTS: ok = parseEffects(key, value); break;
        case SEC_MIDI:    ok = parseMidi(key, value); break;
        case SEC_PATTERN: ok = parsePattern(key, value); break;
        case SEC_SONG:    ok = parseSong(key, value); break;
        default: break;
    }
    if (!ok) ++_song.skipped;
}

bool Parser::parseSection(char* name) {
    long n = 0;
    if (same(name, "effects")) {
        _section = SEC_EFFECTS;
        _song.parts |= PART_SOUNDS;
        return true;
    }
    if (same(name, "midi")) {
        _section = SEC_MIDI;
        _song.parts |= PART_MIDI;
        return true;
    }
    if (same(name, "song")) {
        _section = SEC_SONG;
        _song.parts |= PART_PATTERNS;
        if (_bank) _bank->songMode = true;
        return true;
    }
    const char* number = after(name, "track ");
    if (number && parseInt(number, 1, NUM_TRACKS, n)) {
        _section = SEC_TRACK;
        _index = static_cast<uint8_t>(n - 1);
        _song.parts |= PART_SOUNDS;
        return true;
    }
    number = after(name, "pattern ");
    if (number && parseInt(number, 1, NUM_PATTERNS, n)) {
        _section = SEC_PATTERN;
        _index = static_cast<uint8_t>(n - 1);
        _song.parts |= PART_PATTERNS;
        if (_bank) {
            _bank->slots[_index] = Pattern{};
            _bank->slots[_index].enabled = true;
        }
        return true;
    }
    return false;
}

bool Parser::parseHeader(char* key, char* value) {
    long n = 0;
    if (same(key, "title")) copyText(_song.title, sizeof(_song.title), value);
    else if (same(key, "author")) copyText(_song.author, sizeof(_song.author), value);
    else if (same(key, "license")) copyText(_song.license, sizeof(_song.license), value);
    else if (same(key, "bpm") && parseInt(value, 40, 240, n)) _song.bpm = static_cast<uint16_t>(n);
    else if (same(key, "loop") && parseInt(value, 1, NUM_PATTERNS, n)) _song.loopPattern = static_cast<int8_t>(n - 1);
    else if (same(key, "swing")) {
        float v = 0.0f;
        if (!parsePercent(value, v) || v < 0.495f || v > 0.755f) return false;
        _song.swing = static_cast<uint8_t>(v * 100.0f + 0.5f);
    } else return false;
    return true;
}

bool Parser::parseTrack(char* key, char* value) {
    TrackConfig& tr = _song.tracks[_index];
    if (same(key, "engine")) {
        for (uint8_t e = 0; e < ENGINE_COUNT; ++e) {
            if (!same(ENGINE_KEYS[e], value)) continue;
            if ((e == ENGINE_DRUMS) != (_index == DRUM_TRACK)) return false;
            tr.engine = static_cast<EngineType>(e);
            tr.patchIdx = 0;
            if (_index != DRUM_TRACK) tr.loadPatchDefaults();
            return true;
        }
        _section = SEC_UNKNOWN; // An engine this Pond doesn't have: its knobs mean nothing here
        return false;
    }
    if (same(key, "patch")) {
        long n = 0;
        if (_index == DRUM_TRACK || !parseInt(value, 1, enginePatchCount(tr.engine), n)) return false;
        tr.patchIdx = static_cast<uint8_t>(n - 1);
        tr.loadPatchDefaults();
        return true;
    }
    if (same(key, "muted")) {
        tr.muted = same(value, "yes");
        return tr.muted || same(value, "no");
    }
    const uint8_t id = findParam(tr.engine, key);
    if (id == P_NONE) return false;
    const uint8_t flags = paramDef(id).flags;
    if (_index == DRUM_TRACK && (flags & PF_MELODIC)) return false;
    float v = 0.0f;
    if (!parseParam(tr.engine, id, value, v)) return false;
    tr.p[id] = clampParam(id, v);
    if (flags & PF_FILTER) tr.filterOverride = true;
    if (flags & PF_ADSR) tr.adsrOverride = true;
    return true;
}

bool Parser::parseEffects(char* key, char* value) {
    for (int i = 0; i < GLOBAL_PARAM_COUNT; ++i) {
        if (!same(EFFECT_KEYS[i], key)) continue;
        const uint8_t id = static_cast<uint8_t>(P_GLOBAL_FIRST + i);
        float v = 0.0f;
        if (!parseParam(ENGINE_JUNO, id, value, v)) return false;
        _song.globals[i] = clampParam(id, v);
        return true;
    }
    return false;
}

bool Parser::parseMidi(char* key, char* value) {
    long t = 0;
    const char* number = after(key, "track ");
    if (!number || !parseInt(number, 1, NUM_TRACKS, t)) return false;
    --t;
    MidiConfig& m = _song.midi;
    bool ok = true;
    for (char* item = value; item;) {
        char* comma = strchr(item, ',');
        if (comma) *comma = '\0';
        char* s = trim(item);
        long n = 0;
        if (same(s, "internal")) m.trackRoute[t] = ROUTE_INT;
        else if (same(s, "external")) m.trackRoute[t] = ROUTE_EXT;
        else if (same(s, "both")) m.trackRoute[t] = ROUTE_BOTH;
        else if (same(s, "serial")) m.trackPorts[t] = MIDI_PORT_SERIAL;
        else if (same(s, "usb")) m.trackPorts[t] = MIDI_PORT_USB;
        else if (same(s, "serial+usb")) m.trackPorts[t] = MIDI_PORT_BOTH;
        else if (after(s, "channel ") && parseInt(s + 8, 1, 16, n)) m.trackOutCh[t] = static_cast<uint8_t>(n - 1);
        else if (after(s, "program ") && parseInt(s + 8, 1, 128, n)) m.trackProgram[t] = static_cast<int16_t>(n - 1);
        else ok = false;
        item = comma ? comma + 1 : nullptr;
    }
    return ok;
}

bool Parser::parseSong(char* key, char* value) {
    if (same(key, "enabled")) {
        if (_bank) _bank->songMode = !same(value, "no");
        return same(value, "yes") || same(value, "no");
    }
    if (same(key, "end")) {
        if (_bank) _bank->songStops = same(value, "stop");
        return same(value, "stop") || same(value, "loop");
    }
    if (!same(key, "play")) return false;

    // "3 x4 +5 mute t1 drums": the pattern, then anything else in any order
    char* save = nullptr;
    char* tok = strtok_r(value, " \t", &save);
    long n = 0;
    if (!tok || !parseInt(tok, 1, NUM_PATTERNS, n)) return false;
    SongRow row;
    row.pattern = static_cast<uint8_t>(n - 1);
    bool ok = true, muting = false;
    while ((tok = strtok_r(nullptr, " \t", &save)) != nullptr) {
        const int track = muting ? findTrack(tok) : -1;
        if (track >= 0) row.mutes |= static_cast<uint8_t>(1U << track);
        else if (same(tok, "mute")) muting = true;
        else if ((*tok == 'x' || *tok == 'X') && parseInt(tok + 1, 1, MAX_SONG_REPEATS, n)) row.repeats = static_cast<uint8_t>(n);
        else if ((*tok == '+' || *tok == '-') && parseInt(tok, -MAX_SONG_TRANSPOSE, MAX_SONG_TRANSPOSE, n)) row.transpose = static_cast<int8_t>(n);
        else ok = false;
    }
    if (_bank) {
        if (_bank->rowCount >= MAX_SONG_ROWS) return false;
        _bank->rows[_bank->rowCount++] = row;
    }
    return ok;
}

bool Parser::parsePattern(char* key, char* value) {
    Pattern scratch;
    Pattern& pat = _bank ? _bank->slots[_index] : scratch;

    if (same(key, "play")) {
        pat.enabled = !same(value, "no");
        return same(value, "yes") || same(value, "no");
    }
    for (int l = 0; l < NUM_DRUM_LANES; ++l) {
        if (!same(DRUM_LANE_SHORT[l], key)) continue;
        const uint8_t bit = static_cast<uint8_t>(1U << l);
        int s = 0;
        for (const char* c = value; *c; ++c) {
            if (*c == '|' || *c == ' ' || *c == '\t') continue;
            if (s >= NUM_STEPS || (*c != '.' && *c != 'x' && *c != 'X')) return false;
            if (*c != '.') pat.drumMask[s] |= bit;
            if (*c == 'X') pat.drumAccent[s] |= bit;
            ++s;
        }
        return true;
    }

    int melodic = findTrack(key);
    if (melodic == DRUM_TRACK) return false; // Drums have a line for each sound
    MotionLane* lane = nullptr;
    MotionLane parsed;
    if (melodic < 0) {
        // "motion <track> <knob>", or "motion all <effect>". Each engine has its own knob names, so the name alone identifies it
        char* target = after(key, "motion ");
        if (!target) return false;
        int t = 0;
        uint8_t id = P_NONE;
        if (const char* effect = after(target, "all ")) { // A knob shared by all tracks
            for (int i = 0; i < GLOBAL_PARAM_COUNT; ++i) if (same(EFFECT_KEYS[i], effect)) id = static_cast<uint8_t>(P_GLOBAL_FIRST + i);
        } else {
            t = target[0] - '1';
            if (t < 0 || t >= NUM_TRACKS || target[1] != ' ') return false;
            id = findParam(ENGINE_ANALOG, target + 2);
            if (id == P_NONE) id = findParam(ENGINE_ADDITIVE, target + 2);
        }
        if (id == P_NONE || !(paramDef(id).flags & PF_MOD)) return false;
        if (t == DRUM_TRACK && (paramDef(id).flags & PF_MELODIC)) return false;
        parsed.track = static_cast<uint8_t>(t);
        parsed.param = id;
        for (MotionLane& l : pat.motion) if (!lane && !l.used()) lane = &l;
        if (!lane) return false;
    }

    int s = 0;
    bool ok = true;
    for (char* save = nullptr, *tok = strtok_r(value, " \t|", &save); tok; tok = strtok_r(nullptr, " \t|", &save), ++s) {
        if (s >= NUM_STEPS) return false;
        if (strcmp(tok, ".") == 0) continue;
        if (melodic >= 0) {
            if (!parseStep(tok, pat.melodic[melodic][s])) ok = false; // One bad note stays a rest
        } else {
            float v = 0.0f;
            if (parsePercent(tok, v)) parsed.val[s] = static_cast<uint8_t>(v * MOTION_SCALE + 0.5f);
            else ok = false;
        }
    }
    if (lane) *lane = parsed;
    return ok;
}

void applyPatterns(DawState& state, const Song& song, const PatternBank& bank, const char* fileName) {
    state.editBank = bank;
    int first = -1;
    for (int p = NUM_PATTERNS - 1; p >= 0; --p) if (bank.slots[p].enabled) first = p;
    if (first < 0) {
        first = 0;
        state.editBank.slots[0].enabled = true;
    }
    state.bpm = song.bpm;
    state.swingPct = song.swing;
    const bool arranged = bank.playsSong();
    state.loopSinglePattern = !arranged && song.loopPattern >= 0;
    state.currentPlayPattern = arranged ? bank.rows[0].pattern
                             : static_cast<uint8_t>(state.loopSinglePattern ? song.loopPattern : first);
    state.songCursor = state.songField = 0;
    state.currentEditPattern = state.currentPlayPattern;
    state.queuedPattern = -1;
    memcpy(state.songTitle, song.title, sizeof(state.songTitle));
    memcpy(state.songAuthor, song.author, sizeof(state.songAuthor));
    memcpy(state.songLicense, song.license, sizeof(state.songLicense));
    snprintf(state.projectName, sizeof(state.projectName), "%s", fileName);
}

void applySounds(DawState& state, const Song& song) {
    for (int t = 0; t < NUM_TRACKS; ++t) state.tracks[t] = song.tracks[t];
    memcpy(state.globals, song.globals, sizeof(state.globals));
}

} // namespace songtext
} // namespace pond
