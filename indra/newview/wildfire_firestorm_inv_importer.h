/**
 * @file wildfire_firestorm_inv_importer.h
 * @brief Async, read-only inventory importer that clones Firestorm's
 *        #Firestorm/#AO and #Firestorm/#Wearable Favorites into #Wildfire.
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

#ifndef WILDFIRE_FIRESTORM_INV_IMPORTER_H
#define WILDFIRE_FIRESTORM_INV_IMPORTER_H

#include "lleventtimer.h"
#include "llsingleton.h"
#include "lluuid.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace wildfire_firestorm_import
{

struct InventoryImportOptions
{
    bool importAO = true;
    bool importWearableFavorites = true;
};

struct InventoryImportResult
{
    bool success = false;
    bool timedOut = false;
    bool firestormFolderFound = false;
    bool aoSourceFound = false;
    bool wearableSourceFound = false;

    size_t aoSetsImported = 0;
    size_t aoSetsRepaired = 0;
    size_t aoSetsSkipped = 0;
    size_t aoLinksCreated = 0;

    size_t wearableFoldersCreated = 0;
    size_t wearableLinksCreated = 0;
    size_t wearableLinksSkipped = 0;

    size_t brokenLinksSkipped = 0;
    size_t failedOps = 0;
    std::string errorMessage;
};

// Lightweight read-only inspection of already-loaded inventory state for UI hints.
struct FirestormInventoryProbe
{
    bool inventoryUsable = false;
    bool firestormRootFound = false;
    bool aoFolderFound = false;
    bool aoFolderComplete = false;
    size_t aoSetCount = 0;
    bool wearableFolderFound = false;
};

FirestormInventoryProbe probeFirestormInventory();

class WildfireFirestormInvImporter
    : public LLSingleton<WildfireFirestormInvImporter>,
      public LLEventTimer
{
    LLSINGLETON(WildfireFirestormInvImporter);
    ~WildfireFirestormInvImporter() override;

public:
    using ProgressCallback = std::function<void(const std::string& status)>;
    using CompletionCallback = std::function<void(const InventoryImportResult& result)>;

    bool isRunning() const { return mPhase != Phase::Idle; }

    bool startImport(
        const InventoryImportOptions& options,
        ProgressCallback onProgress,
        CompletionCallback onComplete);

    void cancel();

    void cleanupSingleton() override;
    bool tick() override;

private:
    enum class Phase
    {
        Idle = 0,
        FetchingRoot,
        EnsuringTargets,
        FetchingTrees,
        Cloning
    };

    enum class NodeKind
    {
        AOSetRoot = 0,
        AOSubfolder,
        WearablesRoot,
        WearablesSubfolder
    };

    struct FolderCloneNode
    {
        std::string folderName;
        LLUUID existingDestCategoryID;
        NodeKind kind = NodeKind::WearablesSubfolder;
        bool isRepair = false;
        std::vector<LLUUID> sourceItemIDs;
        std::vector<FolderCloneNode> children;
    };

    void advanceFetchRoot();
    void advanceEnsureTargets();
    void advanceFetchTrees();
    void beginCloning();
    void snapshotAOPlan(std::vector<FolderCloneNode>& outNodes);
    void snapshotWearablesPlan(FolderCloneNode& outRootNode);
    void snapshotAOSubtree(
        const LLUUID& srcCatID,
        const LLUUID& existingDstCatID,
        FolderCloneNode& outNode);
    void snapshotWearablesSubtree(
        const LLUUID& srcCatID,
        const LLUUID& existingDstCatID,
        FolderCloneNode& outNode,
        bool isRoot);
    void dispatchNode(
        const LLUUID& parentCatID,
        std::shared_ptr<FolderCloneNode> node,
        std::shared_ptr<bool> repairTracked = nullptr);
    void dispatchLinks(
        const LLUUID& dstCatID,
        const std::vector<LLUUID>& sourceItemIDs,
        bool isAO,
        std::shared_ptr<bool> repairTracked = nullptr);
    void completePendingOps(size_t count);
    void onOperationComplete();

    void disableFolderLocks();
    void restoreFolderLocks();
    void emitProgress(const std::string& status);
    void finish(bool success, const std::string& errorMessage = std::string());

    static LLUUID findDirectChildCategory(const LLUUID& parentID, const std::string& exactName);
    static bool ensureSubtreeFetched(const LLUUID& rootCatID);

    Phase mPhase = Phase::Idle;
    InventoryImportOptions mOptions{};
    InventoryImportResult mResult{};
    ProgressCallback mProgressCallback;
    CompletionCallback mCompletionCallback;

    LLUUID mFirestormRootID;
    LLUUID mFirestormAOID;
    LLUUID mFirestormWearablesID;

    LLUUID mWildfireRootID;
    LLUUID mWildfireAOID;
    LLUUID mWildfireWearablesID;

    bool mCreatingWildfireRoot = false;
    bool mCreatingWildfireAO = false;
    bool mCreatingWildfireWearables = false;

    bool mLocksDisabled = false;
    bool mSavedLockAO = true;
    bool mSavedLockWearables = true;

    size_t mPendingOps = 0;
    U32 mPhaseTicks = 0;
    U32 mCloneTotalTicks = 0;
    U32 mGeneration = 0; // Invalidates callbacks from cancelled/stale runs
};

} // namespace wildfire_firestorm_import

#endif // WILDFIRE_FIRESTORM_INV_IMPORTER_H
