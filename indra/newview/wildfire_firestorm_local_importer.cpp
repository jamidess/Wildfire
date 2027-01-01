/**
 * @file wildfire_firestorm_local_importer.cpp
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

#include "llviewerprecompiledheaders.h"

#include "wildfire_firestorm_local_importer.h"

#include "alfloaterregiontracker.h"
#include "exogroupmutelist.h"
#include "fsavatarrenderpersistence.h"
#include "llappviewer.h"
#include "llcontrol.h"
#include "lldir.h"
#include "llfavoritesbar.h"
#include "llpanelmaininventory.h"
#include "llpresetsmanager.h"
#include "llsdserialize.h"
#include "lltoolbarview.h"
#include "llviewercontrol.h"
#include "llviewernetwork.h"
#include "llvoiceclient.h"
#include "omnifilterengine.h"

#include <array>
#include <fstream>
#ifdef _WIN32
#include <tlhelp32.h>
#endif

namespace wildfire_firestorm_import
{
namespace
{

std::filesystem::path getWildfireUserAppDir()
{
    if (!gDirUtilp)
    {
        return {};
    }
    return utf8ToFsPath(gDirUtilp->getOSUserAppDir());
}

std::filesystem::path getRoamingAppDataDir()
{
    if (!gDirUtilp)
    {
        return {};
    }
    const std::string osUserDir = gDirUtilp->getOSUserDir();
    if (!osUserDir.empty())
    {
        return utf8ToFsPath(osUserDir);
    }
    const auto wfDir = getWildfireUserAppDir();
    return wfDir.parent_path();
}

bool mergeFilteredSettingsXml(
    const std::filesystem::path& srcXmlPath,
    LLControlGroup& targetGroup,
    const std::filesystem::path& dstXmlPath,
    bool isPerAccount,
    bool allowCredentialKeys,
    size_t& importedOut,
    size_t& filteredOut,
    std::string& errorOut)
{
    importedOut = 0;
    filteredOut = 0;

    std::error_code ec;
    if (!std::filesystem::is_regular_file(srcXmlPath, ec) || ec)
    {
        return false;
    }

    std::ifstream infile(srcXmlPath, std::ios::binary);
    if (!infile.is_open())
    {
        errorOut = "Could not open source settings file: " + fsPathToUtf8(srcXmlPath);
        return false;
    }

    LLSD srcSettings;
    if (LLSDParser::PARSE_FAILURE == LLSDSerialize::fromXML(srcSettings, infile) || !srcSettings.isMap())
    {
        errorOut = "Could not parse Firestorm settings XML: " + fsPathToUtf8(srcXmlPath);
        return false;
    }
    infile.close();

    // Build an isolated temporary LLControlGroup with zero live listeners so we
    // never fire UI/renderer/skin commit callbacks on the running viewer before restart.
    LLControlGroup mergedGroup(isPerAccount ? "WildfireImportMergedPerAccount" : "WildfireImportMergedGlobal");

    // 1. Seed with all currently non-default SAVED settings in Wildfire so
    //    existing Wildfire customizations (D3D12, DLSS, FSR, DXR, Weather, etc.) are preserved.
    //    IMPORTANT: Use shouldSave(true) + getSaveValue() and block UserLoginInfo* so temporary
    //    command-line overrides such as --login plaintext passwords are NEVER persisted to settings.xml!
    struct CopyCurrentFunctor : public LLControlGroup::ApplyFunctor
    {
        LLControlGroup* dest;
        explicit CopyCurrentFunctor(LLControlGroup* g) : dest(g) {}
        void apply(const std::string& name, LLControlVariable* control) override
        {
            if (!control || !control->shouldSave(true) || startsWith(name, "UserLoginInfo"))
            {
                return;
            }
            LLControlVariable* copy = dest->declareControl(
                name,
                control->type(),
                control->getDefault(),
                control->getComment(),
                SANITY_TYPE_NONE,
                LLSD(),
                std::string(),
                LLControlVariable::PERSIST_NONDFT,
                control->isBackupable(),
                control->isHiddenFromSettingsEditor());
            if (copy)
            {
                copy->setValue(control->getSaveValue(), true);
            }
        }
    } copyCurrent(&mergedGroup);
    targetGroup.applyToAll(&copyCurrent);

    // 2. Apply filtered Firestorm values onto mergedGroup.
    for (LLSD::map_const_iterator it = srcSettings.beginMap(); it != srcSettings.endMap(); ++it)
    {
        const std::string& key = it->first;
        const LLSD& entry = it->second;

        if (!entry.isMap() || !entry.has("Value"))
        {
            ++filteredOut;
            continue;
        }

        LLControlVariablePtr wfCtrl = targetGroup.getControl(key);
        if (!wfCtrl || !wfCtrl->isPersisted() || !wfCtrl->isBackupable())
        {
            ++filteredOut;
            continue;
        }

        if (!isFirestormSettingAllowed(key, isPerAccount, allowCredentialKeys))
        {
            ++filteredOut;
            continue;
        }

        if (entry.has("Type"))
        {
            const eControlType srcType = LLControlGroup::typeStringToEnum(entry["Type"].asString());
            if (srcType == TYPE_COUNT || !wfCtrl->isType(srcType))
            {
                ++filteredOut;
                continue;
            }
        }

        LLControlVariablePtr dstCtrl = mergedGroup.getControl(key);
        if (!dstCtrl)
        {
            dstCtrl = mergedGroup.declareControl(
                key,
                wfCtrl->type(),
                wfCtrl->getDefault(),
                wfCtrl->getComment(),
                SANITY_TYPE_NONE,
                LLSD(),
                std::string(),
                LLControlVariable::PERSIST_NONDFT,
                wfCtrl->isBackupable(),
                wfCtrl->isHiddenFromSettingsEditor());
        }
        if (dstCtrl)
        {
            dstCtrl->setValue(entry["Value"], true);
            ++importedOut;
        }
    }

    if (importedOut == 0)
    {
        return false;
    }

    const auto dstParent = dstXmlPath.parent_path();
    if (!dstParent.empty())
    {
        std::filesystem::create_directories(dstParent, ec);
    }

    mergedGroup.saveToFile(fsPathToUtf8(dstXmlPath), true);
    LL_INFOS("FirestormImport") << "Merged " << importedOut << " Firestorm "
                                << (isPerAccount ? "per-account" : "global")
                                << " settings (" << filteredOut << " filtered) into "
                                << fsPathToUtf8(dstXmlPath) << LL_ENDL;
    return true;
}

} // namespace

FirestormSourceInfo detectLocalFirestormSource()
{
    const auto sources = detectDefaultFirestormSources(getRoamingAppDataDir(), getWildfireUserAppDir());
    if (!sources.empty())
    {
        return sources.front();
    }
    return {};
}

FirestormSourceInfo inspectLocalFirestormSource(const std::string& sourceDir)
{
    return inspectFirestormSource(utf8ToFsPath(sourceDir), getWildfireUserAppDir());
}

std::string getCurrentAccountFolderName()
{
    if (!gDirUtilp)
    {
        return {};
    }
    const std::string lindenDir = gDirUtilp->getLindenUserDir();
    if (lindenDir.empty())
    {
        return {};
    }
    return gDirUtilp->getBaseFileName(lindenDir, false);
}

LocalImportResult executeLocalFirestormImport(const LocalImportOptions& options)
{
    LocalImportResult result;

    if (!options.hasAnySelected())
    {
        result.success = true;
        return result;
    }

    const FirestormSourceInfo src = inspectLocalFirestormSource(options.sourceDir);
    if (!src.isValid())
    {
        result.errorMessage = "Selected folder does not contain a valid Firestorm profile or backup (or points to Wildfire).";
        return result;
    }

    const std::filesystem::path wfUserSettingsDir =
        utf8ToFsPath(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, ""));

    static constexpr std::array<std::string_view, 8> kGlobalFiles = {
        "colors.xml",
        "ignorable_dialogs.xml",
        "grids.user.xml",
        "autoreplace.xml",
        "quick_preferences.xml",
        "stored_favorites.xml",
        "key_bindings.xml",
        "omnifilter.xml"
    };
    static constexpr std::array<std::string_view, 3> kGlobalFolders = {
        "beams",
        "beamsColors",
        "dictionaries"
    };
#ifdef OPENSIM
    static constexpr std::array<std::string_view, 3> kWindlightFolders = {
        "windlight/days",
        "windlight/skies",
        "windlight/water"
    };
#endif
    static constexpr std::array<std::string_view, 11> kPerAccountFiles = {
        "asset_blacklist.xml",
        "settings_friends_groups.xml",
        "filters.xml",
        "medialist.xml",
        "toolbars.xml",
        "volume_settings.xml",
        "teleport_history.txt",
        "tracked_regions.json",
        "muted_groups.xml",
        "avatar_render_settings.xml",
        "region_group_titles.xml"
    };

    const std::string dstGlobalFile = gSavedSettings.getString("ClientSettingsFile");
    const std::filesystem::path dstGlobalPath = dstGlobalFile.empty()
        ? (wfUserSettingsDir / "settings.xml")
        : utf8ToFsPath(dstGlobalFile);

    const std::string accountFolder = getCurrentAccountFolderName();
    const bool hasPerAccountMatch = !accountFolder.empty() && src.hasPerAccountDir(accountFolder);
    const std::filesystem::path wfAccountDir = hasPerAccountMatch
        ? utf8ToFsPath(gDirUtilp->getLindenUserDir())
        : std::filesystem::path{};
    const std::string dstPerAccountFile = hasPerAccountMatch
        ? gDirUtilp->getExpandedFilename(
              LL_PATH_PER_SL_ACCOUNT,
              LLAppViewer::instance()->getSettingsFilename("Default", "PerAccount"))
        : std::string{};

    // 0. Create a complete, timestamped, fail-closed pre-import backup of EVERY existing Wildfire file/folder
    //    that this import may overwrite so repeated imports never clobber an earlier backup and failures never leave
    //    unbacked partial writes.
    std::string backupErr;
    const std::filesystem::path backupDir = createTimestampedPreImportBackupDir(wfUserSettingsDir, &backupErr);
    if (backupDir.empty())
    {
        result.errorMessage = "Could not create pre-import backup directory: " + backupErr;
        return result;
    }
    const std::filesystem::path backupGlobalDir = backupDir / "global";
    const std::filesystem::path backupAccountDir = backupDir / "account" / utf8ToFsPath(accountFolder);

    auto failBackup = [&](const std::string& label, const std::string& err) -> LocalImportResult {
        result.errorMessage = "Aborted import because pre-import backup failed for " + label + ": " + err;
        LL_WARNS("FirestormImport") << result.errorMessage << LL_ENDL;
        return result;
    };

    if (options.importGlobalSettings && src.hasGlobalSettings)
    {
        if (!backupExistingFileIntoDir(dstGlobalPath, backupGlobalDir / dstGlobalPath.filename(), &backupErr))
        {
            return failBackup(fsPathToUtf8(dstGlobalPath), backupErr);
        }
    }
    if (options.importGlobalFiles)
    {
        for (std::string_view fname : kGlobalFiles)
        {
            const auto rel = utf8ToFsPath(fname);
            if (!backupExistingFileIntoDir(wfUserSettingsDir / rel, backupGlobalDir / rel, &backupErr))
            {
                return failBackup(std::string(fname), backupErr);
            }
        }
        for (std::string_view folder : kGlobalFolders)
        {
            const auto rel = utf8ToFsPath(folder);
            if (!backupExistingFlatDirIntoDir(wfUserSettingsDir / rel, backupGlobalDir / rel, &backupErr))
            {
                return failBackup(std::string(folder), backupErr);
            }
        }
#ifdef OPENSIM
        for (std::string_view folder : kWindlightFolders)
        {
            const auto rel = utf8ToFsPath(folder);
            if (!backupExistingFlatDirIntoDir(wfUserSettingsDir / rel, backupGlobalDir / rel, &backupErr))
            {
                return failBackup(std::string(folder), backupErr);
            }
        }
#endif
        const auto camRel = std::filesystem::path(PRESETS_DIR) / PRESETS_CAMERA;
        if (!backupExistingFlatDirIntoDir(wfUserSettingsDir / camRel, backupGlobalDir / camRel, &backupErr))
        {
            return failBackup("camera presets", backupErr);
        }
    }
    if (options.importLoginCredentials)
    {
        if (!backupExistingFileIntoDir(wfUserSettingsDir / "bin_conf.dat", backupGlobalDir / "bin_conf.dat", &backupErr))
        {
            return failBackup("bin_conf.dat", backupErr);
        }
    }
    if (options.importGraphicsPresets)
    {
        const auto gfxRel = std::filesystem::path(PRESETS_DIR) / PRESETS_GRAPHIC;
        if (!backupExistingFlatDirIntoDir(wfUserSettingsDir / gfxRel, backupGlobalDir / gfxRel, &backupErr))
        {
            return failBackup("graphic presets", backupErr);
        }
    }
    if (hasPerAccountMatch)
    {
        if (options.importPerAccountSettings && !dstPerAccountFile.empty())
        {
            const auto dstPerAccountPath = utf8ToFsPath(dstPerAccountFile);
            if (!backupExistingFileIntoDir(dstPerAccountPath, backupAccountDir / dstPerAccountPath.filename(), &backupErr))
            {
                return failBackup(dstPerAccountFile, backupErr);
            }
        }
        if (options.importPerAccountFiles)
        {
            for (std::string_view fname : kPerAccountFiles)
            {
                const auto rel = utf8ToFsPath(fname);
                if (!backupExistingFileIntoDir(wfAccountDir / rel, backupAccountDir / rel, &backupErr))
                {
                    return failBackup(std::string(fname), backupErr);
                }
            }
        }
    }
    result.backupDirPath = fsPathToUtf8(backupDir);
    LL_INFOS("FirestormImport") << "Created dated pre-import backup in " << result.backupDirPath << LL_ENDL;

    // Fynd 18: Track every newly-created file (absent from Wildfire before import, such as
    // bin_conf.dat) in a manifest inside the backup folder so Restore Backup cleanly removes them.
    std::vector<std::string> createdEntries;
    struct CreatedManifestGuard
    {
        const std::filesystem::path& backupDir;
        const std::vector<std::string>& entries;
        ~CreatedManifestGuard()
        {
            std::string manifestErr;
            if (!recordCreatedFilesManifest(backupDir, entries, &manifestErr))
            {
                LL_WARNS("FirestormImport") << "Failed to write created-files manifest: " << manifestErr << LL_ENDL;
            }
        }
    } createdManifestGuard{backupDir, createdEntries};

    // 1. Global settings.xml (filtered merge)
    if (options.importGlobalSettings && src.hasGlobalSettings)
    {
        std::error_code preGlobalEc;
        const bool globalSettingsExisted = std::filesystem::exists(dstGlobalPath, preGlobalEc) && !preGlobalEc;
        std::string mergeErr;
        if (mergeFilteredSettingsXml(
                src.globalSettingsFile,
                gSavedSettings,
                dstGlobalPath,
                false,
                options.importLoginCredentials,
                result.globalKeysImported,
                result.globalKeysFiltered,
                mergeErr))
        {
            if (!globalSettingsExisted)
            {
                std::error_code relEc;
                const auto relGlobal = std::filesystem::relative(dstGlobalPath, wfUserSettingsDir, relEc);
                if (!relEc && isSafeRelativeManifestPath(relGlobal))
                {
                    createdEntries.push_back("global/" + normalizeManifestPathSlashes(fsPathToUtf8(relGlobal)));
                }
            }
            result.anyWritten = true;
        }
        else if (!mergeErr.empty())
        {
            result.errorMessage = mergeErr;
            return result;
        }
    }

    // 2. Global preference files & folders (including stored_favorites.xml & omnifilter.xml)
    bool copiedStoredFavorites = false;
    bool copiedOmnifilter = false;
    if (options.importGlobalFiles)
    {
        for (std::string_view fname : kGlobalFiles)
        {
            if (copyFileReadOnlyFromSourceTrackingCreated(
                    src.globalFilesDir / utf8ToFsPath(fname),
                    wfUserSettingsDir / utf8ToFsPath(fname),
                    "global/" + std::string(fname),
                    createdEntries))
            {
                ++result.filesCopied;
                result.anyWritten = true;
                if (fname == "stored_favorites.xml")
                {
                    copiedStoredFavorites = true;
                }
                else if (fname == "omnifilter.xml")
                {
                    copiedOmnifilter = true;
                }
            }
        }

        // Flat folders (matching FSPanelPreferenceBackup)
        for (std::string_view folder : kGlobalFolders)
        {
            const size_t n = copyDirectoryFilesFlatTrackingCreated(
                src.globalFilesDir / utf8ToFsPath(folder),
                wfUserSettingsDir / utf8ToFsPath(folder),
                "global/" + std::string(folder),
                createdEntries);
            if (n > 0)
            {
                result.filesCopied += n;
                result.anyWritten = true;
            }
        }

#ifdef OPENSIM
        for (std::string_view folder : kWindlightFolders)
        {
            const size_t n = copyDirectoryFilesFlatTrackingCreated(
                src.globalFilesDir / utf8ToFsPath(folder),
                wfUserSettingsDir / utf8ToFsPath(folder),
                "global/" + std::string(folder),
                createdEntries);
            if (n > 0)
            {
                result.filesCopied += n;
                result.anyWritten = true;
            }
        }
#endif

        // Camera presets (safe across OpenGL/D3D12)
        const std::string camManifestPrefix =
            "global/" + std::string(PRESETS_DIR) + "/" + std::string(PRESETS_CAMERA);
        const size_t camCopied = copyDirectoryFilesFlatTrackingCreated(
            src.globalFilesDir / PRESETS_DIR / PRESETS_CAMERA,
            wfUserSettingsDir / PRESETS_DIR / PRESETS_CAMERA,
            camManifestPrefix,
            createdEntries);
        if (camCopied > 0)
        {
            result.filesCopied += camCopied;
            result.anyWritten = true;
        }
    }

    // 3. Opt-in: Login credentials (bin_conf.dat)
    if (options.importLoginCredentials)
    {
        if (copyFileReadOnlyFromSourceTrackingCreated(
                src.globalFilesDir / "bin_conf.dat",
                wfUserSettingsDir / "bin_conf.dat",
                "global/bin_conf.dat",
                createdEntries))
        {
            ++result.filesCopied;
            result.anyWritten = true;
        }
    }

    // 4. Opt-in: Graphics presets (presets/graphic)
    if (options.importGraphicsPresets)
    {
        const std::string gfxManifestPrefix =
            "global/" + std::string(PRESETS_DIR) + "/" + std::string(PRESETS_GRAPHIC);
        const size_t gfxCopied = copyDirectoryFilesFlatTrackingCreated(
            src.globalFilesDir / PRESETS_DIR / PRESETS_GRAPHIC,
            wfUserSettingsDir / PRESETS_DIR / PRESETS_GRAPHIC,
            gfxManifestPrefix,
            createdEntries);
        if (gfxCopied > 0)
        {
            result.filesCopied += gfxCopied;
            result.anyWritten = true;
        }
    }

    // 5. Per-account settings & files (only when logged in)
    if (hasPerAccountMatch)
    {
        result.perAccountDirFound = true;
        const std::filesystem::path srcAccountDir = src.perAccountDir(accountFolder);

        if (options.importPerAccountSettings)
        {
            if (!dstPerAccountFile.empty())
            {
                const auto dstPerAccountPath = utf8ToFsPath(dstPerAccountFile);
                std::error_code preAcctEc;
                const bool acctSettingsExisted = std::filesystem::exists(dstPerAccountPath, preAcctEc) && !preAcctEc;
                std::string mergeErr;
                if (mergeFilteredSettingsXml(
                        src.perAccountSettingsFile(accountFolder),
                        gSavedPerAccountSettings,
                        dstPerAccountPath,
                        true,
                        options.importLoginCredentials,
                        result.perAccountKeysImported,
                        result.perAccountKeysFiltered,
                        mergeErr))
                {
                    if (!acctSettingsExisted)
                    {
                        std::error_code relEc;
                        const auto relAcct = std::filesystem::relative(dstPerAccountPath, wfAccountDir, relEc);
                        if (!relEc && isSafeRelativeManifestPath(relAcct))
                        {
                            createdEntries.push_back(
                                "account/" + accountFolder + "/" + normalizeManifestPathSlashes(fsPathToUtf8(relAcct)));
                        }
                    }
                    result.anyWritten = true;
                }
                else if (!mergeErr.empty())
                {
                    result.errorMessage = mergeErr;
                    return result;
                }
            }
        }

        if (options.importPerAccountFiles)
        {
            bool copiedToolbars = false;
            bool copiedFilters = false;
            bool copiedMutedGroups = false;
            bool copiedAvatarRender = false;
            bool copiedVolumeSettings = false;
            bool copiedTrackedRegions = false;

            for (std::string_view fname : kPerAccountFiles)
            {
                if (copyFileReadOnlyFromSourceTrackingCreated(
                        srcAccountDir / utf8ToFsPath(fname),
                        wfAccountDir / utf8ToFsPath(fname),
                        "account/" + accountFolder + "/" + std::string(fname),
                        createdEntries))
                {
                    ++result.filesCopied;
                    result.anyWritten = true;
                    if (fname == "toolbars.xml")
                    {
                        copiedToolbars = true;
                    }
                    else if (fname == "filters.xml")
                    {
                        copiedFilters = true;
                    }
                    else if (fname == "muted_groups.xml")
                    {
                        copiedMutedGroups = true;
                    }
                    else if (fname == "avatar_render_settings.xml")
                    {
                        copiedAvatarRender = true;
                    }
                    else if (fname == "volume_settings.xml")
                    {
                        copiedVolumeSettings = true;
                    }
                    else if (fname == "tracked_regions.json")
                    {
                        copiedTrackedRegions = true;
                    }
                }
            }

            // Reload or disarm shutdown writers so copied files survive viewer exit.
            if (copiedToolbars && gToolBarView)
            {
                gToolBarView->clearToolbars();
                gToolBarView->loadToolbars(false);
            }
#ifdef OPENSIM
            if (copiedMutedGroups && LLGridManager::instance().isInOpenSim())
            {
                exoGroupMuteList::instance().loadMuteList();
            }
#endif
            if (copiedAvatarRender)
            {
                FSAvatarRenderPersistence::instance().init();
            }
            if (copiedFilters)
            {
                LLPanelMainInventory::sSaveFilters = false;
            }
            if (copiedVolumeSettings)
            {
                LLSpeakerVolumeStorage::sSaveOnExit = false;
            }
            if (copiedTrackedRegions)
            {
                ALFloaterRegionTracker::sSaveOnExit = false;
            }
        }
    }

    if (copiedStoredFavorites)
    {
        LLFavoritesOrderStorage::mSaveOnExit = false;
    }
    if (copiedOmnifilter)
    {
        OmnifilterEngine::sSaveOnExit = false;
    }

    if (result.anyWritten)
    {
        // Prevent the exiting viewer from overwriting the newly imported settings files.
        LLAppViewer::instance()->setSaveSettingsOnExit(false);
        result.requiresRestart = true;
    }

    result.success = true;
    return result;
}

bool isFirestormViewerRunning()
{
#ifdef _WIN32
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    bool found = false;
    if (Process32FirstW(snap, &entry))
    {
        do
        {
            const std::string exeLower = toLowerAscii(fsPathToUtf8(std::filesystem::path(entry.szExeFile)));
            if (startsWith(exeLower, "firestorm"))
            {
                found = true;
                break;
            }
        } while (Process32NextW(snap, &entry));
    }
    CloseHandle(snap);
    return found;
#else
    return false;
#endif
}

std::string getLatestPreImportBackupPath()
{
    if (!gDirUtilp)
    {
        return {};
    }
    const std::filesystem::path wfSettingsDir =
        utf8ToFsPath(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, ""));
    const std::filesystem::path dirToScan =
        wfSettingsDir.empty() ? (getWildfireUserAppDir() / "user_settings") : wfSettingsDir;
    const std::filesystem::path latest = findLatestPreImportBackupDir(dirToScan);
    return fsPathToUtf8(latest);
}

LocalImportResult restoreLatestPreImportBackup()
{
    LocalImportResult result;
    if (!gDirUtilp)
    {
        result.errorMessage = "Directory utilities are unavailable.";
        return result;
    }

    const std::filesystem::path wfAppDir = getWildfireUserAppDir();
    const std::filesystem::path wfUserSettingsDir =
        utf8ToFsPath(gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, ""));
    if (wfAppDir.empty() || wfUserSettingsDir.empty())
    {
        result.errorMessage = "Wildfire user settings directory is unavailable.";
        return result;
    }

    const std::filesystem::path latestBackup = findLatestPreImportBackupDir(wfUserSettingsDir);
    if (latestBackup.empty())
    {
        result.errorMessage = "No pre-import backup was found under user_settings/pre_import_backups.";
        return result;
    }

    result.backupDirPath = fsPathToUtf8(latestBackup);
    size_t restoredFiles = 0;
    size_t removedFiles = 0;
    std::string restoreErr;

    // Fynd 18: First delete any newly-created files (such as imported bin_conf.dat) that did not exist
    // in Wildfire prior to the import, then restore all backed-up overwritten files.
    if (!removeCreatedFilesFromManifest(latestBackup, wfUserSettingsDir, wfAppDir, removedFiles, &restoreErr))
    {
        result.errorMessage = "Failed to remove newly-imported files during restore: " + restoreErr;
        return result;
    }

    const std::filesystem::path globalBackupDir = latestBackup / "global";
    if (!restoreDirectoryTree(globalBackupDir, wfUserSettingsDir, restoredFiles, &restoreErr))
    {
        result.errorMessage = "Failed to restore global settings backup: " + restoreErr;
        return result;
    }

    const std::filesystem::path accountBackupRoot = latestBackup / "account";
    std::error_code ec;
    if (std::filesystem::is_directory(accountBackupRoot, ec) && !ec)
    {
        for (const auto& entry : std::filesystem::directory_iterator(accountBackupRoot, ec))
        {
            if (ec)
            {
                result.errorMessage = "Failed to enumerate account backup directory: " + ec.message();
                return result;
            }
            if (!entry.is_directory(ec) || ec)
            {
                continue;
            }
            const auto accountSubdirName = entry.path().filename();
            if (accountSubdirName.empty())
            {
                continue;
            }
            result.perAccountDirFound = true;
            if (!restoreDirectoryTree(entry.path(), wfAppDir / accountSubdirName, restoredFiles, &restoreErr))
            {
                result.errorMessage = "Failed to restore per-account settings backup: " + restoreErr;
                return result;
            }
        }
    }

    result.filesCopied = restoredFiles + removedFiles;
    result.anyWritten = (restoredFiles > 0 || removedFiles > 0);

    if (result.anyWritten)
    {
        if (gToolBarView)
        {
            gToolBarView->clearToolbars();
            gToolBarView->loadToolbars(false);
        }
        FSAvatarRenderPersistence::instance().init();
        LLFavoritesOrderStorage::mSaveOnExit = false;
        OmnifilterEngine::sSaveOnExit = false;
        LLPanelMainInventory::sSaveFilters = false;
        LLSpeakerVolumeStorage::sSaveOnExit = false;
        ALFloaterRegionTracker::sSaveOnExit = false;
        LLAppViewer::instance()->setSaveSettingsOnExit(false);
        result.requiresRestart = true;
    }

    result.success = true;
    return result;
}

} // namespace wildfire_firestorm_import
