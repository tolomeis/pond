/**
 * @file sd_storage.cpp
 * @brief Text `.pnd` project Save/Load/List implementation (ESP32 `SD.h` & Linux POSIX).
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

static constexpr size_t MAX_FILE_BYTES = 64 * 1024; // A full song is ~6 KB; don't chew on huge files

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

/** @brief Output file plus a checksum of what went into it. */
struct FileSink {
    ProjFile file;
    uint32_t crc = 0;
    static bool write(void* ctx, const char* text, size_t len) {
        auto* self = static_cast<FileSink*>(ctx);
        self->crc = crc32(self->crc, reinterpret_cast<const uint8_t*>(text), len);
        return self->file.write(text, len) == len;
    }
};

bool writeProject(const DawState& state, const char* path, uint8_t parts) {
    FileSink sink;
    if (!sink.file.open(path, true)) {
#ifndef POND_PLATFORM_LINUX
        gSdReady = false; // Card probably removed: remount on the next attempt
#endif
        return false;
    }
    const bool written = songtext::write(state, parts, FileSink::write, &sink);
    const bool synced = sink.file.sync();
    if (!sink.file.close() || !synced || !written) return false;

    // SD cards can fail silently: read it back before replacing the previous version
    ProjFile check;
    if (!check.open(path, false)) return false;
    uint8_t buf[128];
    uint32_t crc = 0;
    for (size_t n; (n = check.read(buf, sizeof(buf))) > 0;) crc = crc32(crc, buf, n);
    return crc == sink.crc;
}

/** @brief Reads a file into `song`, and its patterns into `bank` if given. */
LoadResult readProject(const char* path, songtext::Song& song, PatternBank* bank) {
    ProjFile f;
    if (!f.open(path, false)) return LOAD_NO_FILE;
    songtext::Parser parser(song, bank);
    char buf[128];
    size_t total = 0;
    for (size_t n; (n = f.read(buf, sizeof(buf))) > 0;) {
        if (total == 0 && n >= 6 && memcmp(buf, "POND", 4) == 0 && buf[5] == 0) return LOAD_OLD_FORMAT;
        total += n;
        if (total > MAX_FILE_BYTES) return LOAD_NOT_SONG;
        parser.feed(buf, n);
    }
    parser.finish();
    return (song.version > 0 && song.parts) ? LOAD_OK : LOAD_NOT_SONG;
}

} // namespace

bool saveProject(const DawState& state, const char* name, uint8_t parts) {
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
    if (!writeProject(state, tmpPath, parts) || rename(tmpPath, path) != 0) {
        unlink(tmpPath);
        return false;
    }
    return true;
#else
    if (!writeProject(state, tmpPath, parts)) {
        SD.remove(tmpPath);
        return false;
    }
    // FAT rename can't replace an existing file; if power dies in between, the song survives as `.pnd.tmp`
    if (SD.exists(path) && !SD.remove(path)) return false;
    return SD.rename(tmpPath, path);
#endif
}

LoadResult inspectProject(const char* name, SongInfo& info) {
    memset(&info, 0, sizeof(info));
    if (!gSdReady && !initSd()) return LOAD_NO_FILE;
#ifdef POND_PLATFORM_LINUX
    char path[600];
#else
    char path[48];
#endif
    if (!buildProjectPath(name, path, sizeof(path))) return LOAD_NO_FILE;
    songtext::Song song;
    const LoadResult result = readProject(path, song, nullptr);
    memcpy(info.title, song.title, sizeof(info.title));
    memcpy(info.author, song.author, sizeof(info.author));
    info.parts = song.parts;
    info.skipped = song.skipped;
    return result;
}

LoadResult loadProject(DawState& state, AudioEngine& audio, const char* name, uint8_t parts) {
    if (!gSdReady && !initSd()) return LOAD_NO_FILE;
#ifdef POND_PLATFORM_LINUX
    char path[600];
#else
    char path[48];
#endif
    char cleanName[MAX_PROJ_NAME];
    if (!buildProjectPath(name, path, sizeof(path), cleanName, sizeof(cleanName))) return LOAD_NO_FILE;

    songtext::Song song;
    // Parse into the ring slot the audio thread is not using, sparing a 2 KB buffer
    PatternBank& bank = state.patterns[(state.patternIdx + 1U) % DawState::AUDIO_BANK_SLOTS];
    bank = PatternBank{};
    const LoadResult result = readProject(path, song, &bank);
    if (result != LOAD_OK) return result;
    parts &= song.parts;
    if (!parts) return LOAD_NOT_SONG;

    if (parts & songtext::PART_PATTERNS) {
        state.editBank = bank;
        int first = -1;
        for (int p = NUM_PATTERNS - 1; p >= 0; --p) if (bank.slots[p].enabled) first = p;
        if (first < 0) {
            first = 0;
            state.editBank.slots[0].enabled = true;
        }
        if (!(parts & songtext::PART_SOUNDS)) {
            // The current sounds stay: drop recorded moves of knobs that another engine had there
            for (Pattern& pat : state.editBank.slots) {
                for (MotionLane& lane : pat.motion) {
                    if (lane.used() && (paramDef(lane.param).flags & PF_OSC) &&
                        song.tracks[lane.track].engine != state.tracks[lane.track].engine) lane = MotionLane{};
                }
            }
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
        snprintf(state.projectName, sizeof(state.projectName), "%s", cleanName);
    }
    if (parts & songtext::PART_SOUNDS) {
        for (int t = 0; t < NUM_TRACKS; ++t) state.tracks[t] = song.tracks[t];
        memcpy(state.globals, song.globals, sizeof(state.globals));
    }
    if (parts & songtext::PART_MIDI) {
        for (int t = 0; t < NUM_TRACKS; ++t) {
            state.midi.trackRoute[t] = song.midi.trackRoute[t];
            state.midi.trackOutCh[t] = song.midi.trackOutCh[t];
            state.midi.trackPorts[t] = song.midi.trackPorts[t];
            state.midi.trackProgram[t] = song.midi.trackProgram[t];
            if (song.midi.trackProgram[t] >= 0) state.midi.pcSendMask |= static_cast<uint8_t>(1U << t);
        }
        audio.setMidiTrackMap(packMidiTrackMap(state.midi));
    }

    actions::pushFullState(state, audio);
    return LOAD_OK;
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
