/**
 * @file sd_storage.cpp
 * @brief Versioned binary `.pnd` project Save/Load/List implementation (ESP32 `SD.h` & Linux POSIX).
 */

#include "sd_storage.h"
#include "daw_actions.h"

#ifdef POND_PLATFORM_LINUX
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#else
#include <SD.h>
#include <SPI.h>
#endif
#include <ctype.h>
#include <stdio.h>
#include <string.h>

namespace pond {
namespace storage {

namespace {

// Cardputer ADV dedicated microSD SPI pins (separate from ST7789 LCD on G33..G38)
static constexpr int SD_SPI_SCK_PIN  = 40;
static constexpr int SD_SPI_MISO_PIN = 39;
static constexpr int SD_SPI_MOSI_PIN = 14;
static constexpr int SD_SPI_CS_PIN   = 12;

// `.pnd` layout: "POND", u16 version, then chunks of [4-byte tag][u16 length][payload], little endian.
// Readers skip unknown tags and unknown parameter ids, and default anything missing, so features can
// add data without breaking old songs. The last chunk is a CRC-32 of everything before it.
static constexpr uint16_t FORMAT_VERSION = 2; // Version 1 (raw struct dump) is no longer readable
static constexpr size_t MAX_CHUNK = 320;

bool gSdReady = false;
#ifndef POND_PLATFORM_LINUX
bool gSpiStarted = false;
#else
char gBaseDir[512] = {0};

bool ensureDirRecursive(const char* path) {
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s", path);
    size_t len = strlen(tmp);
    if (len == 0) return false;
    if (tmp[len - 1] == '/') tmp[len - 1] = '\0';
    for (char* p = tmp + 1; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    if (mkdir(tmp, 0755) == 0 || errno == EEXIST) {
        struct stat st;
        return (stat(tmp, &st) == 0 && S_ISDIR(st.st_mode));
    }
    return false;
}

const char* linuxProjectsDir() {
    if (gBaseDir[0] != '\0') return gBaseDir;
    const char* envDir = getenv("POND_PROJECTS_DIR");
    if (envDir && envDir[0] != '\0') {
        snprintf(gBaseDir, sizeof(gBaseDir), "%s", envDir);
        return gBaseDir;
    }
    const char* xdg = getenv("XDG_DATA_HOME");
    if (xdg && xdg[0] != '\0') {
        snprintf(gBaseDir, sizeof(gBaseDir), "%s/pond", xdg);
        return gBaseDir;
    }
    const char* home = getenv("HOME");
    if (home && home[0] != '\0') {
        snprintf(gBaseDir, sizeof(gBaseDir), "%s/.local/share/pond", home);
        return gBaseDir;
    }
    snprintf(gBaseDir, sizeof(gBaseDir), "./pond_projects");
    return gBaseDir;
}
#endif

bool buildProjectPath(const char* name, char* outPath, size_t outSize, char* outClean = nullptr, size_t cleanSize = 0) {
    char clean[MAX_PROJ_NAME];
    if (!sanitizeProjectName(name, clean, sizeof(clean))) {
        return false;
    }
    if (outClean && cleanSize > 0) {
        snprintf(outClean, cleanSize, "%s", clean);
    }
#ifdef POND_PLATFORM_LINUX
    int n = snprintf(outPath, outSize, "%s/%s.pnd", linuxProjectsDir(), clean);
#else
    int n = snprintf(outPath, outSize, "%s/%s.pnd", Pond_SD_DIR, clean);
#endif
    return (n > 0 && static_cast<size_t>(n) < outSize);
}

bool hasPndExtension(const char* fname, size_t len) {
    if (len <= 4) return false;
    return (tolower(static_cast<unsigned char>(fname[len - 4])) == '.') &&
           (tolower(static_cast<unsigned char>(fname[len - 3])) == 'p') &&
           (tolower(static_cast<unsigned char>(fname[len - 2])) == 'n') &&
           (tolower(static_cast<unsigned char>(fname[len - 1])) == 'd');
}

} // namespace

bool initSd() {
#ifdef POND_PLATFORM_LINUX
    gSdReady = ensureDirRecursive(linuxProjectsDir());
    return gSdReady;
#else
    if (gSdReady) {
        SD.end();
        gSdReady = false;
    }

    if (!gSpiStarted) {
        SPI.begin(SD_SPI_SCK_PIN, SD_SPI_MISO_PIN, SD_SPI_MOSI_PIN, SD_SPI_CS_PIN);
        gSpiStarted = true;
    }

    if (!SD.begin(SD_SPI_CS_PIN, SPI, 25000000)) {
        gSdReady = false;
        return false;
    }

    if (SD.cardType() == CARD_NONE) {
        SD.end();
        gSdReady = false;
        return false;
    }

    if (!SD.exists(Pond_SD_DIR)) {
        if (!SD.mkdir(Pond_SD_DIR)) {
            gSdReady = false;
            return false;
        }
    }

    gSdReady = true;
    return true;
#endif
}

bool isSdReady() {
    return gSdReady;
}

bool sanitizeProjectName(const char* raw, char* out, size_t outSize) {
    if (!raw || !out || outSize < 2) return false;
    size_t j = 0;
    for (size_t i = 0; raw[i] != '\0' && j + 1 < outSize && j + 1 < MAX_PROJ_NAME; ++i) {
        unsigned char c = static_cast<unsigned char>(raw[i]);
        if (isalnum(c) || c == '_' || c == '-') {
            out[j++] = static_cast<char>(tolower(c));
        } else if (c == ' ') {
            out[j++] = '_';
        }
    }
    out[j] = '\0';
    return (j > 0);
}

namespace {

/** @brief Minimal file wrapper over ESP32 `SD.h` and POSIX stdio. */
class ProjFile {
public:
    ~ProjFile() { close(); }
#ifdef POND_PLATFORM_LINUX
    bool open(const char* path, bool write) { _f = fopen(path, write ? "wb" : "rb"); return _f != nullptr; }
    size_t read(void* out, size_t n) { return fread(out, 1, n, _f); }
    size_t write(const void* data, size_t n) { return fwrite(data, 1, n, _f); }
    bool rewind() { return fseek(_f, 0, SEEK_SET) == 0; }
    bool sync() { return fflush(_f) == 0 && fsync(fileno(_f)) == 0; }
    bool close() {
        const bool ok = !_f || fclose(_f) == 0;
        _f = nullptr;
        return ok;
    }
private:
    FILE* _f = nullptr;
#else
    bool open(const char* path, bool write) { _f = SD.open(path, write ? FILE_WRITE : FILE_READ); return static_cast<bool>(_f); }
    size_t read(void* out, size_t n) { return _f.read(static_cast<uint8_t*>(out), n); }
    size_t write(const void* data, size_t n) { return _f.write(static_cast<const uint8_t*>(data), n); }
    bool rewind() { return _f.seek(0); }
    bool sync() { _f.flush(); return true; }
    bool close() { if (_f) _f.close(); return true; }
private:
    File _f;
#endif
};

uint32_t crc32(uint32_t crc, const uint8_t* data, size_t n) {
    crc = ~crc;
    while (n--) {
        crc ^= *data++;
        for (int i = 0; i < 8; ++i) crc = (crc >> 1) ^ ((crc & 1U) ? 0xEDB88320U : 0U);
    }
    return ~crc;
}

/** @brief Builds one chunk at a time in a stack buffer and appends it to the file. */
class ChunkWriter {
public:
    explicit ChunkWriter(ProjFile& f) : _f(f) {}
    void raw(const void* data, size_t n) {
        _crc = crc32(_crc, static_cast<const uint8_t*>(data), n);
        ok = ok && _f.write(data, n) == n;
    }
    void begin(const char* tag) { memcpy(_buf, tag, 4); _len = 6; }
    void u8(uint8_t v) {
        if (_len < sizeof(_buf)) _buf[_len++] = v;
        else ok = false;
    }
    void u16(uint16_t v) { u8(static_cast<uint8_t>(v)); u8(static_cast<uint8_t>(v >> 8)); }
    void param(uint8_t id, float v) {
        u8(id);
        u16(paramDef(id).options ? static_cast<uint16_t>(v) : static_cast<uint16_t>(v * 65535.0f + 0.5f));
    }
    void end() {
        const size_t n = _len - 6;
        _buf[4] = static_cast<uint8_t>(n);
        _buf[5] = static_cast<uint8_t>(n >> 8);
        raw(_buf, _len);
    }
    uint32_t crc() const { return _crc; }
    bool ok = true;

private:
    ProjFile& _f;
    uint32_t _crc = 0;
    size_t _len = 0;
    uint8_t _buf[MAX_CHUNK + 6];
};

/** @brief Reads a chunk payload; missing trailing fields yield the given default. */
struct ChunkReader {
    const uint8_t* data;
    size_t len;
    size_t pos = 0;
    uint8_t u8(uint8_t def = 0) { return (pos < len) ? data[pos++] : def; }
    uint16_t u16(uint16_t def = 0) {
        if (pos + 2 > len) { pos = len; return def; }
        const uint16_t v = static_cast<uint16_t>(data[pos] | (data[pos + 1] << 8));
        pos += 2;
        return v;
    }
    bool more() const { return pos < len; }
};

/** @brief Song settings parsed off-line, so a bad file never leaves a half-loaded song. */
struct LoadedSong {
    TrackConfig tracks[NUM_TRACKS];
    float globals[GLOBAL_PARAM_COUNT];
    uint16_t bpm = 120;
    uint8_t swing = 50;
    uint8_t loopSingle = 0;
    uint8_t editPattern = 0;
    uint8_t playPattern = 0;
};

float decodeParam(uint8_t id, uint16_t raw) {
    return clampParam(id, paramDef(id).options ? static_cast<float>(raw) : static_cast<float>(raw) / 65535.0f);
}

void sanitizeStep(MelodicStep& st) {
    if (st.note > 127) st.note = 0;
    if (st.gate < 1 || st.gate > 4) st.gate = 2;
    st.flags &= (STEP_ACCENT | STEP_SLIDE);
}

void parseTrack(ChunkReader r, LoadedSong& song) {
    const uint8_t t = r.u8(0xFF);
    if (t >= NUM_TRACKS) return;
    TrackConfig tr = song.tracks[t];
    const uint8_t engine = r.u8();
    if (t != DRUM_TRACK && engine < ENGINE_DRUMS) tr.engine = static_cast<EngineType>(engine);
    tr.patchIdx = r.u8();
    const uint8_t flags = r.u8();
    tr.muted = (flags & 1U) != 0;
    tr.filterOverride = (flags & 2U) != 0;
    tr.adsrOverride = (flags & 4U) != 0;
    while (r.more()) {
        const uint8_t id = r.u8();
        const uint16_t raw = r.u16();
        if (isTrackParam(id)) tr.p[id] = decodeParam(id, raw);
    }
    song.tracks[t] = tr;
}

void parsePattern(ChunkReader r, PatternBank& bank) {
    const uint8_t idx = r.u8(0xFF);
    if (idx >= NUM_PATTERNS) return;
    Pattern pat;
    pat.enabled = r.u8() != 0;
    const uint8_t steps = r.u8();
    const uint8_t melodic = r.u8();
    for (uint8_t t = 0; t < melodic; ++t) {
        for (uint8_t s = 0; s < steps; ++s) {
            MelodicStep st;
            st.note = r.u8();
            st.gate = r.u8();
            st.flags = r.u8();
            sanitizeStep(st);
            if (t < NUM_MELODIC_TRACKS && s < NUM_STEPS) pat.melodic[t][s] = st;
        }
    }
    for (uint8_t s = 0; s < steps; ++s) {
        const uint8_t mask = r.u8();
        const uint8_t accent = r.u8();
        if (s < NUM_STEPS) {
            pat.drumMask[s] = mask;
            pat.drumAccent[s] = accent;
        }
    }
    const uint8_t lanes = r.u8();
    for (uint8_t l = 0; l < lanes; ++l) {
        MotionLane lane;
        lane.track = r.u8();
        lane.param = r.u8();
        for (uint8_t s = 0; s < steps; ++s) {
            const uint8_t v = r.u8(MOTION_EMPTY);
            if (s < NUM_STEPS) lane.val[s] = v;
        }
        const bool known = lane.track < NUM_TRACKS && isTrackParam(lane.param) && (paramDef(lane.param).flags & PF_MOD);
        if (known && l < MAX_MOTION_LANES) pat.motion[l] = lane;
    }
    bank.slots[idx] = pat;
}

bool readChunks(ProjFile& f, LoadedSong& song, PatternBank& bank) {
    uint8_t buf[MAX_CHUNK];
    uint32_t crc = 0;
    if (!f.rewind() || f.read(buf, 6) != 6) return false;
    crc = crc32(crc, buf, 6);
    while (true) {
        uint8_t head[6];
        if (f.read(head, 6) != 6) return false; // Truncated: no CRC chunk found
        size_t left = static_cast<size_t>(head[4] | (head[5] << 8));
        if (memcmp(head, "CRC ", 4) == 0) {
            if (left != 4 || f.read(buf, 4) != 4) return false;
            const uint32_t want = static_cast<uint32_t>(buf[0]) | (static_cast<uint32_t>(buf[1]) << 8) |
                                  (static_cast<uint32_t>(buf[2]) << 16) | (static_cast<uint32_t>(buf[3]) << 24);
            return want == crc;
        }
        crc = crc32(crc, head, 6);
        const bool tooBig = left > sizeof(buf); // Only a newer Pond writes these: checksum and skip
        const size_t len = left;
        while (left > 0) {
            const size_t n = (left < sizeof(buf)) ? left : sizeof(buf);
            if (f.read(buf, n) != n) return false;
            crc = crc32(crc, buf, n);
            left -= n;
        }
        if (tooBig) continue;

        ChunkReader r{buf, len};
        if (memcmp(head, "SONG", 4) == 0) {
            song.bpm = r.u16(120);
            song.swing = r.u8(50);
            song.loopSingle = r.u8();
            song.editPattern = r.u8();
            song.playPattern = r.u8();
        } else if (memcmp(head, "TRAK", 4) == 0) {
            parseTrack(r, song);
        } else if (memcmp(head, "GLOB", 4) == 0) {
            while (r.more()) {
                const uint8_t id = r.u8();
                const uint16_t raw = r.u16();
                if (isGlobalParam(id)) song.globals[id - P_GLOBAL_FIRST] = decodeParam(id, raw);
            }
        } else if (memcmp(head, "PATT", 4) == 0) {
            parsePattern(r, bank);
        }
    }
}

bool writeProject(const DawState& state, const char* path) {
    ProjFile f;
    if (!f.open(path, true)) {
#ifndef POND_PLATFORM_LINUX
        gSdReady = false; // Card probably removed: remount on the next attempt
#endif
        return false;
    }
    ChunkWriter w(f);
    const uint8_t header[6] = {'P', 'O', 'N', 'D', FORMAT_VERSION & 0xFF, FORMAT_VERSION >> 8};
    w.raw(header, sizeof(header));

    w.begin("SONG");
    w.u16(state.bpm);
    w.u8(state.swingPct);
    w.u8(state.loopSinglePattern ? 1 : 0);
    w.u8(state.currentEditPattern);
    w.u8(state.currentPlayPattern);
    w.end();

    w.begin("GLOB");
    for (int i = 0; i < GLOBAL_PARAM_COUNT; ++i) {
        w.param(static_cast<uint8_t>(P_GLOBAL_FIRST + i), state.globals[i]);
    }
    w.end();

    for (uint8_t t = 0; t < NUM_TRACKS; ++t) {
        const TrackConfig& tr = state.tracks[t];
        w.begin("TRAK");
        w.u8(t);
        w.u8(tr.engine);
        w.u8(tr.patchIdx);
        w.u8(static_cast<uint8_t>((tr.muted ? 1 : 0) | (tr.filterOverride ? 2 : 0) | (tr.adsrOverride ? 4 : 0)));
        for (uint8_t id = 0; id < TRACK_PARAM_COUNT; ++id) w.param(id, tr.p[id]);
        w.end();
    }

    for (uint8_t p = 0; p < NUM_PATTERNS; ++p) {
        const Pattern& pat = state.editBank.slots[p];
        w.begin("PATT");
        w.u8(p);
        w.u8(pat.enabled ? 1 : 0);
        w.u8(NUM_STEPS);
        w.u8(NUM_MELODIC_TRACKS);
        for (const auto& track : pat.melodic) {
            for (const MelodicStep& st : track) {
                w.u8(st.note);
                w.u8(st.gate);
                w.u8(st.flags);
            }
        }
        for (int s = 0; s < NUM_STEPS; ++s) {
            w.u8(pat.drumMask[s]);
            w.u8(pat.drumAccent[s]);
        }
        uint8_t lanes = 0;
        for (const MotionLane& lane : pat.motion) lanes += lane.used() ? 1 : 0;
        w.u8(lanes);
        for (const MotionLane& lane : pat.motion) {
            if (!lane.used()) continue;
            w.u8(lane.track);
            w.u8(lane.param);
            for (uint8_t v : lane.val) w.u8(v);
        }
        w.end();
    }

    const uint32_t crc = w.crc();
    w.begin("CRC ");
    w.u16(static_cast<uint16_t>(crc));
    w.u16(static_cast<uint16_t>(crc >> 16));
    w.end();
    const bool synced = f.sync();
    return f.close() && synced && w.ok;
}

} // namespace

bool saveProject(const DawState& state, const char* name) {
    if (!gSdReady && !initSd()) return false;

#ifdef POND_PLATFORM_LINUX
    char path[600];
#else
    char path[48];
#endif
    if (!buildProjectPath(name, path, sizeof(path))) return false;

    // Write a sibling temp file first so a failed save never destroys the previous version
    char tmpPath[sizeof(path) + 8];
    snprintf(tmpPath, sizeof(tmpPath), "%s.tmp", path);
#ifdef POND_PLATFORM_LINUX
    if (!writeProject(state, tmpPath) || rename(tmpPath, path) != 0) {
        unlink(tmpPath);
        return false;
    }
    return true;
#else
    if (!writeProject(state, tmpPath)) {
        SD.remove(tmpPath);
        return false;
    }
    // FAT rename can't replace an existing file; if power dies in between, the song survives as `.pnd.tmp`
    if (SD.exists(path) && !SD.remove(path)) return false;
    return SD.rename(tmpPath, path);
#endif
}

bool loadProject(DawState& state, AudioEngine& audio, const char* name) {
    if (!gSdReady && !initSd()) return false;

#ifdef POND_PLATFORM_LINUX
    char path[600];
#else
    char path[48];
#endif
    char cleanName[MAX_PROJ_NAME];
    if (!buildProjectPath(name, path, sizeof(path), cleanName, sizeof(cleanName))) return false;

    ProjFile f;
    uint8_t header[6];
    if (!f.open(path, false) || f.read(header, 6) != 6 || memcmp(header, "POND", 4) != 0) return false;
    const uint16_t version = static_cast<uint16_t>(header[4] | (header[5] << 8));

    LoadedSong song;
    song.tracks[DRUM_TRACK] = TrackConfig(ENGINE_DRUMS, 0, paramDef(P_VOLUME).def);
    for (int i = 0; i < GLOBAL_PARAM_COUNT; ++i) {
        song.globals[i] = paramDef(static_cast<uint8_t>(P_GLOBAL_FIRST + i)).def;
    }
    // Parse into the ring slot the audio thread is not using, sparing a 2 KB buffer
    PatternBank& bank = state.patterns[(state.patternIdx + 1U) % DawState::AUDIO_BANK_SLOTS];
    bank = PatternBank{};
    const bool ok = version >= FORMAT_VERSION && readChunks(f, song, bank);
    f.close();
    if (!ok) return false;

    state.editBank = bank;
    bool anyEnabled = false;
    for (const Pattern& pat : state.editBank.slots) anyEnabled |= pat.enabled;
    if (!anyEnabled) state.editBank.slots[0].enabled = true;

    for (int t = 0; t < NUM_TRACKS; ++t) state.tracks[t] = song.tracks[t];
    memcpy(state.globals, song.globals, sizeof(state.globals));
    state.bpm = (song.bpm < 40) ? 40 : (song.bpm > 240 ? 240 : song.bpm);
    state.swingPct = (song.swing < 50) ? 50 : (song.swing > 75 ? 75 : song.swing);
    state.loopSinglePattern = (song.loopSingle != 0);
    state.currentEditPattern = (song.editPattern < NUM_PATTERNS) ? song.editPattern : 0;
    state.currentPlayPattern = (song.playPattern < NUM_PATTERNS) ? song.playPattern : 0;
    state.queuedPattern = -1;
    snprintf(state.projectName, sizeof(state.projectName), "%s", cleanName);

    actions::pushFullState(state, audio);
    return true;
}

int listProjects(char outNames[][MAX_PROJ_NAME], int maxCount) {
    if (!outNames || maxCount <= 0) return 0;
    if (!gSdReady && !initSd()) return 0;

    int count = 0;
#ifdef POND_PLATFORM_LINUX
    DIR* dir = opendir(linuxProjectsDir());
    if (!dir) return 0;
    struct dirent* ent = nullptr;
    while (count < maxCount && (ent = readdir(dir)) != nullptr) {
        const char* base = ent->d_name;
        if (!base || base[0] == '.') continue;
        size_t len = strlen(base);
        if (!hasPndExtension(base, len)) continue;
        char full[600];
        snprintf(full, sizeof(full), "%s/%s", linuxProjectsDir(), base);
        struct stat st;
        if (stat(full, &st) == 0 && S_ISREG(st.st_mode)) {
            size_t stemLen = len - 4;
            if (stemLen >= MAX_PROJ_NAME) stemLen = MAX_PROJ_NAME - 1;
            memcpy(outNames[count], base, stemLen);
            outNames[count][stemLen] = '\0';
            ++count;
        }
    }
    closedir(dir);
#else
    File dir = SD.open(Pond_SD_DIR);
    if (!dir || !dir.isDirectory()) {
        if (dir) dir.close();
        return 0;
    }

    while (count < maxCount) {
        File entry = dir.openNextFile();
        if (!entry) break;
        if (!entry.isDirectory()) {
            const char* rawName = entry.name();
            if (rawName) {
                // Strip any leading "/pond/" path returned by some ESP32-Arduino core versions
                const char* slash = strrchr(rawName, '/');
                const char* base = slash ? (slash + 1) : rawName;
                size_t len = strlen(base);
                // Skip macOS/hidden dotfiles (e.g. "._song.pnd") and non-.pnd files
                if (base[0] != '.' && hasPndExtension(base, len)) {
                    size_t stemLen = len - 4;
                    if (stemLen >= MAX_PROJ_NAME) stemLen = MAX_PROJ_NAME - 1;
                    memcpy(outNames[count], base, stemLen);
                    outNames[count][stemLen] = '\0';
                    ++count;
                }
            }
        }
        entry.close();
    }
    dir.close();
#endif

    // Simple insertion sort so the file browser is always cleanly alphabetical
    for (int i = 1; i < count; ++i) {
        char tmp[MAX_PROJ_NAME];
        memcpy(tmp, outNames[i], MAX_PROJ_NAME);
        int j = i - 1;
        while (j >= 0 && strcmp(outNames[j], tmp) > 0) {
            memcpy(outNames[j + 1], outNames[j], MAX_PROJ_NAME);
            --j;
        }
        memcpy(outNames[j + 1], tmp, MAX_PROJ_NAME);
    }

    return count;
}

bool deleteProject(const char* name) {
    if (!gSdReady && !initSd()) return false;
#ifdef POND_PLATFORM_LINUX
    char path[600];
    if (!buildProjectPath(name, path, sizeof(path))) return false;
    return (unlink(path) == 0);
#else
    char path[48];
    if (!buildProjectPath(name, path, sizeof(path))) return false;
    return SD.remove(path);
#endif
}

} // namespace storage
} // namespace pond
