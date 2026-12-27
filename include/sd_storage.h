#pragma once

/**
 * @file sd_storage.h
 * @brief FAT32 microSD project persistence for Pond on M5Stack Cardputer ADV.
 *
 * Uses Cardputer ADV's dedicated SD SPI bus (`SCK=40, MISO=39, MOSI=14, CS=12`),
 * completely separate from the ST7789 LCD (`G33-G38`). All Pond projects live cleanly
 * inside `/pond/*.pnd` so cards shared with M5Launcher (bmorcelli) or other firmware
 * are never disturbed.
 */

#include "audio_engine.h"
#include "daw_types.h"
#include "song_text.h"

#include <stddef.h>
#include <stdint.h>

namespace pond {
namespace storage {

static constexpr const char* Pond_SD_DIR = "/pond";
static constexpr size_t MAX_PROJ_NAME    = 20; ///< Up to 19 visible chars + NUL
static constexpr int MAX_PROJ_LIST       = 24; ///< Max files shown in Load browser

/** @brief Mounts (or re-mounts) the microSD card and ensures `/pond` exists. Safe if no card is present. */
bool initSd();

/** @brief Returns true if an SD card is currently mounted and `/pond` is accessible. */
bool isSdReady();

/** @brief Sanitizes a user-typed name into FAT32-safe lowercase `[a-z0-9_-]`. Returns false if empty. */
bool sanitizeProjectName(const char* raw, char* out, size_t outSize);

/** @brief Saves the chosen parts (`songtext::Part` mask) to `/pond/<name>.pnd` and reads the file back to check it. */
bool saveProject(const DawState& state, const char* name, uint8_t parts = songtext::PART_ALL);

enum LoadResult : uint8_t {
    LOAD_OK = 0,
    LOAD_NO_FILE,
    LOAD_OLD_FORMAT, ///< Binary file from Pond 0.x
    LOAD_NOT_SONG,   ///< Not a Pond file, or nothing in it that was asked for
};

/** @brief What a file contains, for the Load screen. */
struct SongInfo {
    char title[SONG_TITLE_LEN];
    char author[SONG_AUTHOR_LEN];
    uint8_t parts;
    uint16_t skipped; ///< Lines this Pond could not understand
};
LoadResult inspectProject(const char* name, SongInfo& info);

/**
 * @brief Loads the chosen parts of `/pond/<name>.pnd`; the rest of the current song stays as it is.
 *
 * Nothing changes unless the result is `LOAD_OK`.
 */
LoadResult loadProject(DawState& state, AudioEngine& audio, const char* name, uint8_t parts = songtext::PART_ALL);

/** @brief Lists up to `maxCount` saved `.pnd` projects in `/pond` (alphabetically, without `.pnd`). */
int listProjects(char outNames[][MAX_PROJ_NAME], int maxCount);

/** @brief Deletes `/pond/<name>.pnd` from the SD card. */
bool deleteProject(const char* name);

} // namespace storage
} // namespace pond
