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

#include <array>
#include <fstream>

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

    // 1. Seed with all currently non-default persisted settings in Wildfire so
    //    existing Wildfire customizations (D3D12, DLSS, FSR, DXR, Weather, etc.) are preserved.
    struct CopyCurrentFunctor : public LLControlGroup::ApplyFunctor
    {
        LLControlGroup* dest;
        explicit CopyCurrentFunctor(LLControlGroup* g) : dest(g) {}
        void apply(const std::string& name, LLControlVariable* control) override
        {
            if (!control || !control->isPersisted() || control->isDefault())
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
                copy->setValue(control->getValue(), true);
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

        if (!isFirestormSettingAllowed(key, isPerAccount))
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

    std::string backupErr;
    if (!createPreImportBackup(dstXmlPath, &backupErr))
    {
        LL_WARNS("FirestormImport") << "Could not create pre-import backup for "
                                    << fsPathToUtf8(dstXmlPath) << ": " << backupErr << LL_ENDL;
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

    // 1. Global settings.xml (filtered merge)
    if (options.importGlobalSettings && src.hasGlobalSettings)
    {
        const std::string dstGlobalFile = gSavedSettings.getString("ClientSettingsFile");
        const std::filesystem::path dstGlobalPath = dstGlobalFile.empty()
            ? (wfUserSettingsDir / "settings.xml")
            : utf8ToFsPath(dstGlobalFile);

        std::string mergeErr;
        if (mergeFilteredSettingsXml(
                src.globalSettingsFile,
                gSavedSettings,
                dstGlobalPath,
                false,
                result.globalKeysImported,
                result.globalKeysFiltered,
                mergeErr))
        {
            result.anyWritten = true;
        }
        else if (!mergeErr.empty())
        {
            result.errorMessage = mergeErr;
            return result;
        }
    }

    // 2. Global preference files & folders (including stored_favorites.xml)
    bool copiedStoredFavorites = false;
    if (options.importGlobalFiles)
    {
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

        for (std::string_view fname : kGlobalFiles)
        {
            if (copyFileReadOnlyFromSource(
                    src.globalFilesDir / utf8ToFsPath(fname),
                    wfUserSettingsDir / utf8ToFsPath(fname)))
            {
                ++result.filesCopied;
                result.anyWritten = true;
                if (fname == "stored_favorites.xml")
                {
                    copiedStoredFavorites = true;
                }
            }
        }

        // Flat folders (matching FSPanelPreferenceBackup)
        static constexpr std::array<std::string_view, 3> kGlobalFolders = {
            "beams",
            "beamsColors",
            "dictionaries"
        };
        for (std::string_view folder : kGlobalFolders)
        {
            const size_t n = copyDirectoryFilesFlat(
                src.globalFilesDir / utf8ToFsPath(folder),
                wfUserSettingsDir / utf8ToFsPath(folder));
            if (n > 0)
            {
                result.filesCopied += n;
                result.anyWritten = true;
            }
        }

#ifdef OPENSIM
        static constexpr std::array<std::string_view, 3> kWindlightFolders = {
            "windlight/days",
            "windlight/skies",
            "windlight/water"
        };
        for (std::string_view folder : kWindlightFolders)
        {
            const size_t n = copyDirectoryFilesFlat(
                src.globalFilesDir / utf8ToFsPath(folder),
                wfUserSettingsDir / utf8ToFsPath(folder));
            if (n > 0)
            {
                result.filesCopied += n;
                result.anyWritten = true;
            }
        }
#endif

        // Camera presets (safe across OpenGL/D3D12)
        const size_t camCopied = copyDirectoryFilesFlat(
            src.globalFilesDir / PRESETS_DIR / PRESETS_CAMERA,
            wfUserSettingsDir / PRESETS_DIR / PRESETS_CAMERA);
        if (camCopied > 0)
        {
            result.filesCopied += camCopied;
            result.anyWritten = true;
        }
    }

    // 3. Opt-in: Login credentials (bin_conf.dat)
    if (options.importLoginCredentials)
    {
        if (copyFileReadOnlyFromSource(
                src.globalFilesDir / "bin_conf.dat",
                wfUserSettingsDir / "bin_conf.dat"))
        {
            ++result.filesCopied;
            result.anyWritten = true;
        }
    }

    // 4. Opt-in: Graphics presets (presets/graphic)
    if (options.importGraphicsPresets)
    {
        const size_t gfxCopied = copyDirectoryFilesFlat(
            src.globalFilesDir / PRESETS_DIR / PRESETS_GRAPHIC,
            wfUserSettingsDir / PRESETS_DIR / PRESETS_GRAPHIC);
        if (gfxCopied > 0)
        {
            result.filesCopied += gfxCopied;
            result.anyWritten = true;
        }
    }

    // 5. Per-account settings & files (only when logged in)
    const std::string accountFolder = getCurrentAccountFolderName();
    if (!accountFolder.empty() && src.hasPerAccountDir(accountFolder))
    {
        result.perAccountDirFound = true;
        const std::filesystem::path srcAccountDir = src.perAccountDir(accountFolder);
        const std::filesystem::path wfAccountDir = utf8ToFsPath(gDirUtilp->getLindenUserDir());

        if (options.importPerAccountSettings)
        {
            const std::string dstPerAccountFile = gDirUtilp->getExpandedFilename(
                LL_PATH_PER_SL_ACCOUNT,
                LLAppViewer::instance()->getSettingsFilename("Default", "PerAccount"));
            if (!dstPerAccountFile.empty())
            {
                std::string mergeErr;
                if (mergeFilteredSettingsXml(
                        src.perAccountSettingsFile(accountFolder),
                        gSavedPerAccountSettings,
                        utf8ToFsPath(dstPerAccountFile),
                        true,
                        result.perAccountKeysImported,
                        result.perAccountKeysFiltered,
                        mergeErr))
                {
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

            bool copiedToolbars = false;
            bool copiedFilters = false;
            bool copiedMutedGroups = false;
            bool copiedAvatarRender = false;

            for (std::string_view fname : kPerAccountFiles)
            {
                if (copyFileReadOnlyFromSource(
                        srcAccountDir / utf8ToFsPath(fname),
                        wfAccountDir / utf8ToFsPath(fname)))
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
        }
    }

    if (copiedStoredFavorites)
    {
        LLFavoritesOrderStorage::mSaveOnExit = false;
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

} // namespace wildfire_firestorm_import
