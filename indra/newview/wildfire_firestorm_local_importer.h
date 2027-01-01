/**
 * @file wildfire_firestorm_local_importer.h
 * @brief Read-only local Firestorm settings & profile file importer for Wildfire.
 *
 * SPDX-License-Identifier: LGPL-2.1-only
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * Wildfire Viewer Source Code
 * Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 */

#ifndef WILDFIRE_FIRESTORM_LOCAL_IMPORTER_H
#define WILDFIRE_FIRESTORM_LOCAL_IMPORTER_H

#include "wildfire_firestorm_settings_filter.h"

#include <cstddef>
#include <string>

namespace wildfire_firestorm_import
{

struct LocalImportOptions
{
    std::string sourceDir;
    bool importGlobalSettings = true;      // settings.xml (filtered)
    bool importGlobalFiles = true;         // colors, key_bindings, quick_preferences, stored_favorites, beams, camera presets, etc.
    bool importPerAccountSettings = true;  // settings_per_account.xml (filtered; includes UseAO, FSCurrentAOState, FSFavoriteGroups, FSInventoryCustomTabs)
    bool importPerAccountFiles = true;     // toolbars, contact sets, blacklist, filters, medialist, volumes, tp history, etc.
    bool importLoginCredentials = false;   // bin_conf.dat (opt-in, default off)
    bool importGraphicsPresets = false;    // presets/graphic (opt-in, default off)

    bool hasAnySelected() const
    {
        return importGlobalSettings || importGlobalFiles ||
               importPerAccountSettings || importPerAccountFiles ||
               importLoginCredentials || importGraphicsPresets;
    }
};

struct LocalImportResult
{
    bool success = false;
    bool anyWritten = false;
    bool requiresRestart = false;
    bool perAccountDirFound = false;
    size_t globalKeysImported = 0;
    size_t globalKeysFiltered = 0;
    size_t perAccountKeysImported = 0;
    size_t perAccountKeysFiltered = 0;
    size_t filesCopied = 0;
    std::string backupDirPath;
    std::string errorMessage;
};

// Detects the default Firestorm AppData directory on this system (e.g. %APPDATA%\Firestorm_x64).
FirestormSourceInfo detectLocalFirestormSource();

// Inspects a user-chosen source folder against Wildfire's active user app directory.
FirestormSourceInfo inspectLocalFirestormSource(const std::string& sourceDir);

// Returns the current logged-in avatar's per-account folder name (e.g. "firstname_lastname" or "firstname_lastname.grid"),
// or empty string if currently logged out.
std::string getCurrentAccountFolderName();

// Executes a strictly read-only import from Firestorm into Wildfire's isolated profile.
// Does not fire live control commit signals; writes merged settings safely to disk and
// configures shutdown guards so Wildfire will not overwrite imported files on exit.
LocalImportResult executeLocalFirestormImport(const LocalImportOptions& options);

// Returns true if a Firestorm viewer process (e.g. Firestorm-bin.exe) is currently running.
bool isFirestormViewerRunning();

// Returns the UTF-8 path to the newest timestamped pre-import backup directory, or empty if none exists.
std::string getLatestPreImportBackupPath();

// Restores the newest pre-import backup under Wildfire's user_settings/pre_import_backups/
// back into Wildfire's profile and disarms shutdown writers so a restart applies the restored files.
LocalImportResult restoreLatestPreImportBackup();

} // namespace wildfire_firestorm_import

#endif // WILDFIRE_FIRESTORM_LOCAL_IMPORTER_H
