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

/** @brief Saves the full project (BPM, swing, sync, 4 tracks + filter/ADSR, 8 patterns) to `/pond/<name>.pnd`. */
bool saveProject(const DawState& state, const char* name);

/** @brief Loads `/pond/<name>.pnd` into `state` and pushes all tracks, settings, and patterns to Core 0. */
bool loadProject(DawState& state, AudioEngine& audio, const char* name);

/** @brief Lists up to `maxCount` saved `.pnd` projects in `/pond` (alphabetically, without `.pnd`). */
int listProjects(char outNames[][MAX_PROJ_NAME], int maxCount);

/** @brief Deletes `/pond/<name>.pnd` from the SD card. */
bool deleteProject(const char* name);

} // namespace storage
} // namespace pond
