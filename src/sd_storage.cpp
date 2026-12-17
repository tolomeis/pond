/**
 * @file sd_storage.cpp
 * @brief Versioned binary `.pnd` project Save/Load/List implementation over ESP32 `SD.h`.
 */

#include "sd_storage.h"
#include "daw_actions.h"

#include <SD.h>
#include <SPI.h>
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

static constexpr uint16_t PROJECT_FORMAT_VERSION = 1;

/** @brief Self-validating binary project image (~1.7 KB) written to `/pond/<name>.pnd`. */
struct PondProjectFile {
    char magic[4];              ///< Must equal "Pond"
    uint16_t version;           ///< Format version (`PROJECT_FORMAT_VERSION`)
    uint16_t structSize;        ///< `sizeof(PondProjectFile)` sanity check
    uint16_t bpm;
    uint8_t swingPct;
    uint8_t syncMode;
    uint8_t loopSinglePattern;
    uint8_t currentEditPattern;
    uint8_t currentPlayPattern;
    uint8_t reserved;
    TrackConfig tracks[NUM_TRACKS];
    PatternBank editBank;
};

bool gSdReady = false;
bool gSpiStarted = false;

bool buildProjectPath(const char* name, char* outPath, size_t outSize, char* outClean = nullptr, size_t cleanSize = 0) {
    char clean[MAX_PROJ_NAME];
    if (!sanitizeProjectName(name, clean, sizeof(clean))) {
        return false;
    }
    if (outClean && cleanSize > 0) {
        snprintf(outClean, cleanSize, "%s", clean);
    }
    int n = snprintf(outPath, outSize, "%s/%s.pnd", Pond_SD_DIR, clean);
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

bool saveProject(const DawState& state, const char* name) {
    if (!gSdReady && !initSd()) return false;

    char path[48];
    if (!buildProjectPath(name, path, sizeof(path))) return false;

    // Static buffer keeps the ~1.7 KB struct off Core 1's stack
    static PondProjectFile proj;
    memset(&proj, 0, sizeof(proj));
    proj.magic[0] = 'P';
    proj.magic[1] = 'O';
    proj.magic[2] = 'N';
    proj.magic[3] = 'D';
    proj.version = PROJECT_FORMAT_VERSION;
    proj.structSize = static_cast<uint16_t>(sizeof(PondProjectFile));
    proj.bpm = state.bpm;
    proj.swingPct = state.swingPct;
    proj.syncMode = static_cast<uint8_t>(state.syncMode);
    proj.loopSinglePattern = state.loopSinglePattern ? 1U : 0U;
    proj.currentEditPattern = state.currentEditPattern;
    proj.currentPlayPattern = state.currentPlayPattern;
    for (int t = 0; t < NUM_TRACKS; ++t) {
        proj.tracks[t] = state.tracks[t];
    }
    proj.editBank = state.editBank;

    File f = SD.open(path, FILE_WRITE);
    if (!f) {
        gSdReady = false;
        return false;
    }

    size_t written = f.write(reinterpret_cast<const uint8_t*>(&proj), sizeof(proj));
    f.flush();
    f.close();
    return (written == sizeof(proj));
}

bool loadProject(DawState& state, AudioEngine& audio, const char* name) {
    if (!gSdReady && !initSd()) return false;

    char path[48];
    char cleanName[MAX_PROJ_NAME];
    if (!buildProjectPath(name, path, sizeof(path), cleanName, sizeof(cleanName))) return false;

    File f = SD.open(path, FILE_READ);
    if (!f) return false;

    if (f.size() != sizeof(PondProjectFile)) {
        f.close();
        return false;
    }

    static PondProjectFile proj;
    size_t got = f.read(reinterpret_cast<uint8_t*>(&proj), sizeof(proj));
    f.close();

    if (got != sizeof(proj)) return false;
    if (proj.magic[0] != 'P' || proj.magic[1] != 'O' ||
        proj.magic[2] != 'N' || proj.magic[3] != 'D') {
        return false;
    }
    if (proj.version != PROJECT_FORMAT_VERSION || proj.structSize != sizeof(PondProjectFile)) {
        return false;
    }

    // Stop playback cleanly before swapping patches and bank
    actions::releaseAllNotes(state, audio);
    state.liveRec = false;
    audio.stopTransport();
    audio.allNotesOff();

    // Restore clamped globals into Core 1 DawState
    state.bpm = (proj.bpm < 40) ? 40 : (proj.bpm > 240 ? 240 : proj.bpm);
    state.swingPct = (proj.swingPct < 50) ? 50 : (proj.swingPct > 75 ? 75 : proj.swingPct);
    state.syncMode = (proj.syncMode < SYNC_COUNT)
        ? static_cast<SyncMode>(proj.syncMode)
        : SYNC_OFF;
    state.loopSinglePattern = (proj.loopSinglePattern != 0);
    state.currentEditPattern = (proj.currentEditPattern < NUM_PATTERNS) ? proj.currentEditPattern : 0;
    state.currentPlayPattern = (proj.currentPlayPattern < NUM_PATTERNS) ? proj.currentPlayPattern : 0;
    state.queuedPattern = -1;
    snprintf(state.projectName, sizeof(state.projectName), "%s", cleanName);

    // Restore 8-pattern bank and guarantee at least 1 slot is enabled
    state.editBank = proj.editBank;
    bool anyEnabled = false;
    for (uint8_t i = 0; i < NUM_PATTERNS; ++i) {
        if (state.editBank.slots[i].enabled) {
            anyEnabled = true;
            break;
        }
    }
    if (!anyEnabled) {
        state.editBank.slots[0].enabled = true;
    }

    // Push globals + double-buffered bank to Core 0
    audio.setBpm(state.bpm);
    audio.setSwing(state.swingPct);
    audio.setSyncMode(state.syncMode);
    audio.setLoopSingle(state.loopSinglePattern);
    audio.setQueuedPattern(static_cast<int8_t>(state.currentPlayPattern));
    state.patternDirty = true;
    actions::commitPatternIfDirty(state, audio);

    // Restore all 4 track configs and push engines/patches/levels/mutes/overrides to Core 0
    for (uint8_t t = 0; t < NUM_TRACKS; ++t) {
        TrackConfig tr = proj.tracks[t];
        if (tr.engine >= ENGINE_COUNT) tr.engine = (t == DRUM_TRACK) ? ENGINE_DRUMS : ENGINE_JUNO;
        if (tr.volume < 0.0f) tr.volume = 0.0f;
        if (tr.volume > 1.0f) tr.volume = 1.0f;
        if (tr.filterType >= FLT_COUNT) tr.filterType = FLT_LPF24;
        state.tracks[t] = tr;

        if (t < NUM_MELODIC_TRACKS) {
            audio.setTrackPatch(t, tr.engine, tr.patchIdx);
            if (tr.filterOverride) {
                audio.setSynthParam(t, PARAM_FILTER_TYPE, static_cast<float>(tr.filterType));
                audio.setSynthParam(t, PARAM_CUTOFF, tr.cutoff);
                audio.setSynthParam(t, PARAM_RESONANCE, tr.resonance);
            }
            if (tr.adsrOverride) {
                audio.setSynthParam(t, PARAM_ENV_ATTACK, tr.envAttack);
                audio.setSynthParam(t, PARAM_ENV_DECAY, tr.envDecay);
                audio.setSynthParam(t, PARAM_ENV_SUSTAIN, tr.envSustain);
                audio.setSynthParam(t, PARAM_ENV_RELEASE, tr.envRelease);
            }
        }
        audio.setTrackVolume(t, tr.volume);
        audio.setTrackMute(t, tr.muted);
    }

    state.dirty = true;
    return true;
}

int listProjects(char outNames[][MAX_PROJ_NAME], int maxCount) {
    if (!outNames || maxCount <= 0) return 0;
    if (!gSdReady && !initSd()) return 0;

    File dir = SD.open(Pond_SD_DIR);
    if (!dir || !dir.isDirectory()) {
        if (dir) dir.close();
        return 0;
    }

    int count = 0;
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
    char path[48];
    if (!buildProjectPath(name, path, sizeof(path))) return false;
    return SD.remove(path);
}

} // namespace storage
} // namespace pond
