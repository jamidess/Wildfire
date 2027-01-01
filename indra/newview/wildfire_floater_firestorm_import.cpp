/**
 * @file wildfire_floater_firestorm_import.cpp
 * @brief Floater UI for safely importing Firestorm AO, Favorite Wearables,
 *        and filtered local settings into Wildfire.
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

#include "wildfire_floater_firestorm_import.h"

#include "llappviewer.h"
#include "llbutton.h"
#include "llcheckboxctrl.h"
#include "lldirpicker.h"
#include "llfloaterpreference.h"
#include "llfloaterreg.h"
#include "llinventorymodel.h"
#include "lllineeditor.h"
#include "llnotificationsutil.h"
#include "lltextbox.h"

#include <sstream>

using namespace wildfire_firestorm_import;

WildfireFloaterFirestormImport::WildfireFloaterFirestormImport(const LLSD& key)
    : LLFloater(key)
{
}

bool WildfireFloaterFirestormImport::postBuild()
{
    mInvStatusText = getChild<LLTextBox>("inv_status_text");
    mImportAOCheck = getChild<LLCheckBoxCtrl>("import_ao_check");
    mImportWearablesCheck = getChild<LLCheckBoxCtrl>("import_wearables_check");

    mSourcePathEdit = getChild<LLLineEditor>("source_path_edit");
    mBrowseSourceBtn = getChild<LLButton>("browse_source_btn");
    mSourceStatusText = getChild<LLTextBox>("source_status_text");

    mImportGlobalSettingsCheck = getChild<LLCheckBoxCtrl>("import_global_settings_check");
    mImportGlobalFilesCheck = getChild<LLCheckBoxCtrl>("import_global_files_check");
    mImportPerAccountSettingsCheck = getChild<LLCheckBoxCtrl>("import_per_account_settings_check");
    mImportPerAccountFilesCheck = getChild<LLCheckBoxCtrl>("import_per_account_files_check");
    mImportLoginCredsCheck = getChild<LLCheckBoxCtrl>("import_login_creds_check");
    mImportGraphicsPresetsCheck = getChild<LLCheckBoxCtrl>("import_graphics_presets_check");

    mProgressText = getChild<LLTextBox>("import_progress_text");
    mImportBtn = getChild<LLButton>("import_btn");
    mRestoreBackupBtn = findChild<LLButton>("restore_backup_btn");
    mCloseBtn = getChild<LLButton>("close_btn");

    mBrowseSourceBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onClickBrowseSource(); });
    mSourcePathEdit->setCommitCallback([this](LLUICtrl*, const LLSD&) { onSourcePathEdited(); });
    mSourcePathEdit->setKeystrokeCallback([this](LLLineEditor*, void*) { onSourcePathEdited(); }, nullptr);

    auto hookCheck = [this](LLCheckBoxCtrl* cb)
    {
        if (cb)
        {
            cb->setCommitCallback([this](LLUICtrl*, const LLSD&) { onCheckboxChanged(); });
        }
    };
    hookCheck(mImportAOCheck);
    hookCheck(mImportWearablesCheck);
    hookCheck(mImportGlobalSettingsCheck);
    hookCheck(mImportGlobalFilesCheck);
    hookCheck(mImportPerAccountSettingsCheck);
    hookCheck(mImportPerAccountFilesCheck);
    hookCheck(mImportLoginCredsCheck);
    hookCheck(mImportGraphicsPresetsCheck);

    mImportBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onClickImport(); });
    if (mRestoreBackupBtn)
    {
        mRestoreBackupBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onClickRestoreBackup(); });
    }
    mCloseBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onClickClose(); });

    return LLFloater::postBuild();
}

void WildfireFloaterFirestormImport::onOpen(const LLSD& /*key*/)
{
    if (!mBusy)
    {
        if (mSourcePathEdit && mSourcePathEdit->getText().empty())
        {
            const FirestormSourceInfo detected = detectLocalFirestormSource();
            if (detected.isValid())
            {
                mSourcePathEdit->setText(fsPathToUtf8(detected.rootDir));
            }
        }
        if (mProgressText)
        {
            mProgressText->setText(std::string());
        }
        refreshState();
    }
}

void WildfireFloaterFirestormImport::refreshState()
{
    const std::string accountFolder = getCurrentAccountFolderName();
    mLoggedIn = !accountFolder.empty() && gInventory.isInventoryUsable();

    if (mLoggedIn)
    {
        const FirestormInventoryProbe probe = probeFirestormInventory();
        if (probe.firestormRootFound)
        {
            std::ostringstream oss;
            oss << "Detected #Firestorm inventory folder";
            if (probe.aoFolderFound && probe.aoFolderComplete)
            {
                oss << " (" << probe.aoSetCount << " AO set(s)";
                if (probe.wearableFolderFound)
                {
                    oss << ", Favorite Wearables found";
                }
                oss << ")";
            }
            else if (probe.aoFolderFound || probe.wearableFolderFound)
            {
                oss << " (AO / Favorite Wearables available)";
            }
            else
            {
                oss << " (contents will load on import)";
            }
            mInvStatusText->setText(oss.str());
        }
        else
        {
            mInvStatusText->setText(std::string("No #Firestorm inventory folder detected yet (will check again on import)."));
        }
    }
    else
    {
        mInvStatusText->setText(std::string("Log in first to import AO sets, Favorite Wearables, and per-account settings."));
    }

    mImportAOCheck->setEnabled(mLoggedIn && !mBusy);
    mImportWearablesCheck->setEnabled(mLoggedIn && !mBusy);

    updateSourceStatus();
    updateActionEnabled();
}

void WildfireFloaterFirestormImport::updateSourceStatus()
{
    const std::string pathText = mSourcePathEdit ? mSourcePathEdit->getText() : std::string();
    const FirestormSourceInfo info = inspectLocalFirestormSource(pathText);
    const std::string accountFolder = getCurrentAccountFolderName();

    mValidLocalSource = info.isValid();
    mHasPerAccountLocalSource = mValidLocalSource && !accountFolder.empty() && info.hasPerAccountDir(accountFolder);

    if (mValidLocalSource)
    {
        std::ostringstream oss;
        if (info.layout == FirestormSourceLayout::AppDataProfile)
        {
            oss << "Detected Firestorm AppData profile";
        }
        else
        {
            oss << "Detected Firestorm backup directory";
        }
        if (!accountFolder.empty())
        {
            oss << (mHasPerAccountLocalSource
                        ? " (matching account found)"
                        : " (no matching account folder found)");
        }
        if (isFirestormViewerRunning())
        {
            oss << " — Warning: Firestorm is running; close it first for clean settings.";
        }
        mSourceStatusText->setText(oss.str());
    }
    else if (pathText.empty())
    {
        mSourceStatusText->setText(std::string("No Firestorm folder found automatically — click Browse... or import inventory only."));
    }
    else
    {
        mSourceStatusText->setText(std::string("Not a valid Firestorm profile or backup folder (Wildfire folders are rejected)."));
    }

    const bool localGlobalEnabled = mValidLocalSource && !mBusy;
    const bool localPerAccountEnabled = mHasPerAccountLocalSource && !mBusy;

    mImportGlobalSettingsCheck->setEnabled(localGlobalEnabled);
    mImportGlobalFilesCheck->setEnabled(localGlobalEnabled);
    mImportLoginCredsCheck->setEnabled(localGlobalEnabled);
    mImportGraphicsPresetsCheck->setEnabled(localGlobalEnabled);

    mImportPerAccountSettingsCheck->setEnabled(localPerAccountEnabled);
    mImportPerAccountFilesCheck->setEnabled(localPerAccountEnabled);
}

void WildfireFloaterFirestormImport::updateActionEnabled()
{
    if (!mImportBtn)
    {
        return;
    }

    if (mBusy)
    {
        mImportBtn->setEnabled(false);
        if (mRestoreBackupBtn)
        {
            mRestoreBackupBtn->setEnabled(false);
        }
        return;
    }

    if (mRestoreBackupBtn)
    {
        mRestoreBackupBtn->setEnabled(!getLatestPreImportBackupPath().empty());
    }

    const bool anyInv = mLoggedIn &&
        ((mImportAOCheck && mImportAOCheck->get()) ||
         (mImportWearablesCheck && mImportWearablesCheck->get()));

    const bool anyLocalGlobal = mValidLocalSource &&
        ((mImportGlobalSettingsCheck && mImportGlobalSettingsCheck->get()) ||
         (mImportGlobalFilesCheck && mImportGlobalFilesCheck->get()) ||
         (mImportLoginCredsCheck && mImportLoginCredsCheck->get()) ||
         (mImportGraphicsPresetsCheck && mImportGraphicsPresetsCheck->get()));

    const bool anyLocalPerAccount = mHasPerAccountLocalSource &&
        ((mImportPerAccountSettingsCheck && mImportPerAccountSettingsCheck->get()) ||
         (mImportPerAccountFilesCheck && mImportPerAccountFilesCheck->get()));

    mImportBtn->setEnabled(anyInv || anyLocalGlobal || anyLocalPerAccount);
}

void WildfireFloaterFirestormImport::setControlsBusy(bool busy)
{
    mBusy = busy;
    mSourcePathEdit->setEnabled(!busy);
    mBrowseSourceBtn->setEnabled(!busy);
    mCloseBtn->setEnabled(!busy);
    refreshState();
}

void WildfireFloaterFirestormImport::onClickBrowseSource()
{
    const std::string initialDir = mSourcePathEdit ? mSourcePathEdit->getText() : std::string();
    LLHandle<LLFloater> handle = getHandle();
    (new LLDirPickerThread(
        [handle](const std::vector<std::string>& filenames, std::string /*proposedName*/)
        {
            if (auto* self = dynamic_cast<WildfireFloaterFirestormImport*>(handle.get()))
            {
                self->onSourceDirPicked(filenames);
            }
        },
        initialDir))->getFile();
}

void WildfireFloaterFirestormImport::onSourceDirPicked(const std::vector<std::string>& filenames)
{
    if (filenames.empty() || filenames[0].empty())
    {
        return;
    }
    if (mSourcePathEdit)
    {
        mSourcePathEdit->setText(filenames[0]);
    }
    updateSourceStatus();
    updateActionEnabled();
}

void WildfireFloaterFirestormImport::onSourcePathEdited()
{
    updateSourceStatus();
    updateActionEnabled();
}

void WildfireFloaterFirestormImport::onCheckboxChanged()
{
    updateActionEnabled();
}

void WildfireFloaterFirestormImport::onClickClose()
{
    if (!mBusy)
    {
        closeFloater();
    }
}

void WildfireFloaterFirestormImport::onClickRestoreBackup()
{
    if (mBusy)
    {
        return;
    }
    const std::string latestBackup = getLatestPreImportBackupPath();
    if (latestBackup.empty())
    {
        if (mProgressText)
        {
            mProgressText->setText(std::string("No pre-import backup found to restore."));
        }
        updateActionEnabled();
        return;
    }

    LLSD args;
    args["BACKUP_PATH"] = latestBackup;
    LLHandle<LLFloater> handle = getHandle();
    LLNotificationsUtil::add(
        "WildfireFirestormRestoreBackupConfirm",
        args,
        LLSD(),
        [handle](const LLSD& notification, const LLSD& response)
        {
            if (auto* self = dynamic_cast<WildfireFloaterFirestormImport*>(handle.get()))
            {
                self->onRestoreBackupConfirmed(notification, response);
            }
        });
}

void WildfireFloaterFirestormImport::onRestoreBackupConfirmed(const LLSD& notification, const LLSD& response)
{
    const S32 option = LLNotificationsUtil::getSelectedOption(notification, response);
    if (option != 0 || mBusy)
    {
        return;
    }

    setControlsBusy(true);
    if (mProgressText)
    {
        mProgressText->setText(std::string("Restoring latest pre-import backup..."));
    }
    const LocalImportResult res = restoreLatestPreImportBackup();
    setControlsBusy(false);

    if (!res.success)
    {
        if (mProgressText)
        {
            mProgressText->setText(res.errorMessage);
        }
        LLSD args;
        args["ERROR"] = res.errorMessage;
        LLNotificationsUtil::add("WildfireFirestormImportFailed", args);
        return;
    }

    std::ostringstream summary;
    summary << "Restored " << res.filesCopied << " file(s) from:\n" << res.backupDirPath;
    if (mProgressText)
    {
        mProgressText->setText(std::string("Pre-import backup restored."));
    }

    LLSD args;
    args["SUMMARY"] = summary.str();
    if (res.requiresRestart)
    {
        if (auto* prefFloater = LLFloaterReg::findTypedInstance<LLFloaterPreference>("preferences"))
        {
            prefFloater->closeFloater();
        }
        closeFloater();
        LLNotificationsUtil::add(
            "WildfireFirestormRestoreRestartRequired",
            args,
            LLSD(),
            boost::bind(&WildfireFloaterFirestormImport::onQuitConfirmed, _1, _2));
    }
    else
    {
        LLNotificationsUtil::add("WildfireFirestormImportDone", args);
    }
}

void WildfireFloaterFirestormImport::onClickImport()
{
    if (mBusy || WildfireFirestormInvImporter::instance().isRunning())
    {
        return;
    }

    InventoryImportOptions invOpts;
    invOpts.importAO = mLoggedIn && mImportAOCheck->get();
    invOpts.importWearableFavorites = mLoggedIn && mImportWearablesCheck->get();
    const bool runInventory = invOpts.importAO || invOpts.importWearableFavorites;

    LocalImportOptions localOpts;
    localOpts.sourceDir = mSourcePathEdit ? mSourcePathEdit->getText() : std::string();
    localOpts.importGlobalSettings = mValidLocalSource && mImportGlobalSettingsCheck->get();
    localOpts.importGlobalFiles = mValidLocalSource && mImportGlobalFilesCheck->get();
    localOpts.importPerAccountSettings = mHasPerAccountLocalSource && mImportPerAccountSettingsCheck->get();
    localOpts.importPerAccountFiles = mHasPerAccountLocalSource && mImportPerAccountFilesCheck->get();
    localOpts.importLoginCredentials = mValidLocalSource && mImportLoginCredsCheck->get();
    localOpts.importGraphicsPresets = mValidLocalSource && mImportGraphicsPresetsCheck->get();
    const bool runLocal = localOpts.hasAnySelected();

    if (!runInventory && !runLocal)
    {
        return;
    }

    setControlsBusy(true);

    if (runInventory)
    {
        mPendingLocalAfterInv = runLocal;
        mPendingLocalOptions = localOpts;
        mProgressText->setText(std::string("Starting Firestorm inventory import..."));

        LLHandle<LLFloater> handle = getHandle();
        const bool started = WildfireFirestormInvImporter::instance().startImport(
            invOpts,
            [handle](const std::string& status)
            {
                if (auto* self = dynamic_cast<WildfireFloaterFirestormImport*>(handle.get()))
                {
                    self->onInventoryProgress(status);
                }
            },
            [handle](const InventoryImportResult& res)
            {
                if (auto* self = dynamic_cast<WildfireFloaterFirestormImport*>(handle.get()))
                {
                    self->onInventoryComplete(res);
                }
            });

        if (!started)
        {
            setControlsBusy(false);
        }
        return;
    }

    // Local-only import (no inventory selected)
    mProgressText->setText(std::string("Importing filtered local Firestorm settings..."));
    const LocalImportResult localResult = executeLocalFirestormImport(localOpts);
    InventoryImportResult unusedInv{};
    finishCombinedImport(false, unusedInv, true, localResult);
}

void WildfireFloaterFirestormImport::onInventoryProgress(const std::string& status)
{
    if (mProgressText)
    {
        mProgressText->setText(status);
    }
}

void WildfireFloaterFirestormImport::onInventoryComplete(const InventoryImportResult& invResult)
{
    if (!invResult.success)
    {
        setControlsBusy(false);
        mProgressText->setText(invResult.errorMessage);
        LLSD args;
        args["ERROR"] = invResult.errorMessage;
        LLNotificationsUtil::add("WildfireFirestormImportFailed", args);
        return;
    }

    LocalImportResult localResult{};
    bool ranLocal = false;
    if (mPendingLocalAfterInv)
    {
        ranLocal = true;
        mProgressText->setText(std::string("Inventory import complete. Importing filtered local Firestorm settings..."));
        localResult = executeLocalFirestormImport(mPendingLocalOptions);
    }
    mPendingLocalAfterInv = false;

    finishCombinedImport(true, invResult, ranLocal, localResult);
}

void WildfireFloaterFirestormImport::finishCombinedImport(
    bool ranInventory,
    const InventoryImportResult& invResult,
    bool ranLocal,
    const LocalImportResult& localResult)
{
    setControlsBusy(false);

    if (ranLocal && !localResult.success)
    {
        mProgressText->setText(localResult.errorMessage);
        LLSD args;
        args["ERROR"] = localResult.errorMessage;
        LLNotificationsUtil::add("WildfireFirestormImportFailed", args);
        return;
    }

    std::ostringstream summary;
    if (ranInventory)
    {
        if (!invResult.firestormFolderFound)
        {
            summary << "Inventory: No #Firestorm folder was found in your inventory.\n";
        }
        else
        {
            summary << "Inventory (#Firestorm -> #Wildfire):\n";
            if (invResult.aoSourceFound)
            {
                summary << "  - AO: " << invResult.aoSetsImported << " set(s) imported ("
                        << invResult.aoLinksCreated << " animation link(s))";
                if (invResult.aoSetsRepaired > 0)
                {
                    summary << ", " << invResult.aoSetsRepaired << " partial set(s) repaired";
                }
                if (invResult.aoSetsSkipped > 0)
                {
                    summary << ", " << invResult.aoSetsSkipped << " complete set(s) skipped";
                }
                summary << "\n";
            }
            if (invResult.wearableSourceFound)
            {
                summary << "  - Favorite Wearables: " << invResult.wearableLinksCreated << " item link(s) imported";
                if (invResult.wearableFoldersCreated > 0)
                {
                    summary << ", " << invResult.wearableFoldersCreated << " folder(s) created";
                }
                if (invResult.wearableLinksSkipped > 0)
                {
                    summary << ", " << invResult.wearableLinksSkipped << " duplicate(s) skipped";
                }
                summary << "\n";
            }
            if (invResult.brokenLinksSkipped > 0)
            {
                summary << "  - Skipped " << invResult.brokenLinksSkipped << " broken link(s)\n";
            }
            if (invResult.timedOut)
            {
                summary << "  - Note: Some server callbacks timed out; remaining links may still arrive.\n";
            }
        }
    }

    if (ranLocal)
    {
        summary << "Local Settings (read-only from Firestorm):\n";
        summary << "  - Global settings imported: " << localResult.globalKeysImported
                << " (" << localResult.globalKeysFiltered << " protected/filtered)\n";
        if (localResult.perAccountDirFound)
        {
            summary << "  - Per-account settings imported: " << localResult.perAccountKeysImported
                    << " (" << localResult.perAccountKeysFiltered << " protected/filtered)\n";
        }
        summary << "  - Profile/UI files copied: " << localResult.filesCopied << "\n";
        if (!localResult.backupDirPath.empty())
        {
            summary << "  - Pre-import backup saved to: " << localResult.backupDirPath << "\n";
        }
    }

    const std::string summaryStr = summary.str();
    mProgressText->setText(std::string("Import finished."));

    LLSD args;
    args["SUMMARY"] = summaryStr;

    if (ranLocal && localResult.requiresRestart)
    {
        // Close Preferences floater cleanly so it cannot overwrite settings on close.
        if (auto* prefFloater = LLFloaterReg::findTypedInstance<LLFloaterPreference>("preferences"))
        {
            prefFloater->closeFloater();
        }
        closeFloater();
        LLNotificationsUtil::add(
            "WildfireFirestormImportRestartRequired",
            args,
            LLSD(),
            boost::bind(&WildfireFloaterFirestormImport::onQuitConfirmed, _1, _2));
    }
    else
    {
        LLNotificationsUtil::add("WildfireFirestormImportDone", args);
    }
}

// static
void WildfireFloaterFirestormImport::onQuitConfirmed(const LLSD& /*notification*/, const LLSD& /*response*/)
{
    LLAppViewer::instance()->setSaveSettingsOnExit(false);
    LL_INFOS("FirestormImport") << "Quitting viewer to apply imported Firestorm settings." << LL_ENDL;
    LLAppViewer::instance()->requestQuit();
}
