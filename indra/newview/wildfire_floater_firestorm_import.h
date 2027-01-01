/**
 * @file wildfire_floater_firestorm_import.h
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

#ifndef WILDFIRE_FLOATER_FIRESTORM_IMPORT_H
#define WILDFIRE_FLOATER_FIRESTORM_IMPORT_H

#include "llfloater.h"
#include "wildfire_firestorm_inv_importer.h"
#include "wildfire_firestorm_local_importer.h"

#include <string>
#include <vector>

class LLButton;
class LLCheckBoxCtrl;
class LLLineEditor;
class LLTextBox;

class WildfireFloaterFirestormImport : public LLFloater
{
public:
    WildfireFloaterFirestormImport(const LLSD& key);
    ~WildfireFloaterFirestormImport() override = default;

    bool postBuild() override;
    void onOpen(const LLSD& key) override;

private:
    void refreshState();
    void updateSourceStatus();
    void updateActionEnabled();
    void setControlsBusy(bool busy);

    void onClickBrowseSource();
    void onSourcePathEdited();
    void onSourceDirPicked(const std::vector<std::string>& filenames);
    void onCheckboxChanged();
    void onClickImport();
    void onClickRestoreBackup();
    void onRestoreBackupConfirmed(const LLSD& notification, const LLSD& response);
    void onClickClose();

    void onInventoryProgress(const std::string& status);
    void onInventoryComplete(const wildfire_firestorm_import::InventoryImportResult& invResult);
    void finishCombinedImport(
        bool ranInventory,
        const wildfire_firestorm_import::InventoryImportResult& invResult,
        bool ranLocal,
        const wildfire_firestorm_import::LocalImportResult& localResult);

    static void onQuitConfirmed(const LLSD& notification, const LLSD& response);

    LLTextBox* mInvStatusText = nullptr;
    LLCheckBoxCtrl* mImportAOCheck = nullptr;
    LLCheckBoxCtrl* mImportWearablesCheck = nullptr;

    LLLineEditor* mSourcePathEdit = nullptr;
    LLButton* mBrowseSourceBtn = nullptr;
    LLTextBox* mSourceStatusText = nullptr;

    LLCheckBoxCtrl* mImportGlobalSettingsCheck = nullptr;
    LLCheckBoxCtrl* mImportGlobalFilesCheck = nullptr;
    LLCheckBoxCtrl* mImportPerAccountSettingsCheck = nullptr;
    LLCheckBoxCtrl* mImportPerAccountFilesCheck = nullptr;
    LLCheckBoxCtrl* mImportLoginCredsCheck = nullptr;
    LLCheckBoxCtrl* mImportGraphicsPresetsCheck = nullptr;

    LLTextBox* mProgressText = nullptr;
    LLButton* mImportBtn = nullptr;
    LLButton* mRestoreBackupBtn = nullptr;
    LLButton* mCloseBtn = nullptr;

    bool mBusy = false;
    bool mLoggedIn = false;
    bool mValidLocalSource = false;
    bool mHasPerAccountLocalSource = false;

    bool mPendingLocalAfterInv = false;
    wildfire_firestorm_import::LocalImportOptions mPendingLocalOptions{};
};

#endif // WILDFIRE_FLOATER_FIRESTORM_IMPORT_H
