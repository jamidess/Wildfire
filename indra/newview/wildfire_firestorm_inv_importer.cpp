/**
 * @file wildfire_firestorm_inv_importer.cpp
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

#include "llviewerprecompiledheaders.h"

#include "wildfire_firestorm_inv_importer.h"
#include "wildfire_firestorm_settings_filter.h"

#include "aoengine.h"
#include "fsfloaterwearablefavorites.h"
#include "llaisapi.h"
#include "llinventoryfunctions.h"
#include "llinventorymodel.h"
#include "llviewercontrol.h"
#include "llviewerinventory.h"

#include <map>
#include <queue>
#include <set>

namespace wildfire_firestorm_import
{
namespace
{

constexpr const char* kFirestormRootFolderName = "#Firestorm";
constexpr const char* kAOFolderName = "#AO";
constexpr const char* kWearableFavoritesFolderName = "#Wearable Favorites";

constexpr F32 kPollIntervalSeconds = 0.5f;
constexpr U32 kMaxFetchTicks = 60;       // 30 seconds
constexpr U32 kMaxCloneStallTicks = 120; // 60 seconds without progress (reset on every callback)
constexpr U32 kMaxCloneTotalTicks = 1200; // 10 minutes overall safety ceiling

} // namespace

// static
LLUUID WildfireFirestormInvImporter::findDirectChildCategory(const LLUUID& parentID, const std::string& exactName)
{
    if (parentID.isNull())
    {
        return LLUUID::null;
    }

    LLInventoryModel::cat_array_t* cats = nullptr;
    LLInventoryModel::item_array_t* items = nullptr;
    gInventory.getDirectDescendentsOf(parentID, cats, items);
    if (!cats)
    {
        return LLUUID::null;
    }

    for (const auto& cat : *cats)
    {
        if (cat && cat->getName() == exactName)
        {
            return cat->getUUID();
        }
    }
    return LLUUID::null;
}

// static
bool WildfireFirestormInvImporter::ensureSubtreeFetched(const LLUUID& rootCatID)
{
    if (rootCatID.isNull())
    {
        return true;
    }

    bool allComplete = true;
    std::queue<LLUUID> pending;
    std::set<LLUUID> visited;
    pending.push(rootCatID);
    visited.insert(rootCatID);

    while (!pending.empty())
    {
        const LLUUID catID = pending.front();
        pending.pop();

        if (!gInventory.isCategoryComplete(catID))
        {
            gInventory.fetchDescendentsOf(catID);
            allComplete = false;
            continue;
        }

        LLInventoryModel::cat_array_t* cats = nullptr;
        LLInventoryModel::item_array_t* items = nullptr;
        gInventory.getDirectDescendentsOf(catID, cats, items);
        if (cats)
        {
            for (const auto& child : *cats)
            {
                if (child && visited.insert(child->getUUID()).second)
                {
                    pending.push(child->getUUID());
                }
            }
        }
    }

    return allComplete;
}

FirestormInventoryProbe probeFirestormInventory()
{
    FirestormInventoryProbe probe;
    if (!gInventory.isInventoryUsable())
    {
        return probe;
    }
    const LLUUID rootID = gInventory.getRootFolderID();
    if (rootID.isNull())
    {
        return probe;
    }
    probe.inventoryUsable = true;

    LLInventoryModel::cat_array_t* rootCats = nullptr;
    LLInventoryModel::item_array_t* rootItems = nullptr;
    gInventory.getDirectDescendentsOf(rootID, rootCats, rootItems);
    if (!rootCats)
    {
        return probe;
    }

    LLUUID fsRootID;
    for (const auto& cat : *rootCats)
    {
        if (cat && cat->getName() == kFirestormRootFolderName)
        {
            fsRootID = cat->getUUID();
            break;
        }
    }
    if (fsRootID.isNull())
    {
        return probe;
    }
    probe.firestormRootFound = true;

    if (!gInventory.isCategoryComplete(fsRootID))
    {
        gInventory.fetchDescendentsOf(fsRootID);
        return probe;
    }

    LLInventoryModel::cat_array_t* fsCats = nullptr;
    LLInventoryModel::item_array_t* fsItems = nullptr;
    gInventory.getDirectDescendentsOf(fsRootID, fsCats, fsItems);
    if (!fsCats)
    {
        return probe;
    }

    for (const auto& cat : *fsCats)
    {
        if (!cat)
        {
            continue;
        }
        if (cat->getName() == kAOFolderName)
        {
            probe.aoFolderFound = true;
            if (gInventory.isCategoryComplete(cat->getUUID()))
            {
                probe.aoFolderComplete = true;
                LLInventoryModel::cat_array_t* aoCats = nullptr;
                LLInventoryModel::item_array_t* aoItems = nullptr;
                gInventory.getDirectDescendentsOf(cat->getUUID(), aoCats, aoItems);
                if (aoCats)
                {
                    probe.aoSetCount = aoCats->size();
                }
            }
            else
            {
                gInventory.fetchDescendentsOf(cat->getUUID());
            }
        }
        else if (cat->getName() == kWearableFavoritesFolderName)
        {
            probe.wearableFolderFound = true;
        }
    }

    return probe;
}

WildfireFirestormInvImporter::WildfireFirestormInvImporter()
    : LLEventTimer(kPollIntervalSeconds)
{
    mEventTimer.stop();
}

WildfireFirestormInvImporter::~WildfireFirestormInvImporter()
{
    restoreFolderLocks();
    mEventTimer.stop();
}

void WildfireFirestormInvImporter::cleanupSingleton()
{
    // Restore AO / Favorite Wearables folder locks cleanly before shutdown persists per-account settings.
    cancel();
}

bool WildfireFirestormInvImporter::startImport(
    const InventoryImportOptions& options,
    ProgressCallback onProgress,
    CompletionCallback onComplete)
{
    if (mPhase != Phase::Idle)
    {
        return false;
    }

    if (!options.importAO && !options.importWearableFavorites)
    {
        InventoryImportResult emptyResult;
        emptyResult.success = true;
        if (onComplete)
        {
            onComplete(emptyResult);
        }
        return true;
    }

    if (!gInventory.isInventoryUsable() || gInventory.getRootFolderID().isNull())
    {
        InventoryImportResult errResult;
        errResult.success = false;
        errResult.errorMessage = "Inventory is not ready yet. Please log in and wait for inventory to load.";
        if (onComplete)
        {
            onComplete(errResult);
        }
        return false;
    }

    ++mGeneration;
    mOptions = options;
    mResult = InventoryImportResult{};
    mProgressCallback = std::move(onProgress);
    mCompletionCallback = std::move(onComplete);

    mFirestormRootID.setNull();
    mFirestormAOID.setNull();
    mFirestormWearablesID.setNull();
    mWildfireRootID.setNull();
    mWildfireAOID.setNull();
    mWildfireWearablesID.setNull();

    mCreatingWildfireRoot = false;
    mCreatingWildfireAO = false;
    mCreatingWildfireWearables = false;
    mPendingOps = 0;
    mPhaseTicks = 0;
    mCloneTotalTicks = 0;
    mPhase = Phase::FetchingRoot;

    emitProgress("Searching for #Firestorm inventory folder...");
    mEventTimer.start();
    advanceFetchRoot();
    return true;
}

void WildfireFirestormInvImporter::cancel()
{
    if (mPhase == Phase::Idle)
    {
        return;
    }
    ++mGeneration;
    restoreFolderLocks();
    mEventTimer.stop();
    mPhase = Phase::Idle;
    mPendingOps = 0;
    mProgressCallback = nullptr;
    mCompletionCallback = nullptr;
}

bool WildfireFirestormInvImporter::tick()
{
    if (mPhase != Phase::Idle && (LLApp::isExiting() || !gInventory.isInventoryUsable()))
    {
        cancel();
        return false;
    }

    ++mPhaseTicks;

    switch (mPhase)
    {
        case Phase::Idle:
            mEventTimer.stop();
            break;

        case Phase::FetchingRoot:
            if (mPhaseTicks > kMaxFetchTicks)
            {
                mResult.timedOut = true;
                finish(false, "Timed out waiting for inventory root / #Firestorm folder to load.");
                return false;
            }
            advanceFetchRoot();
            break;

        case Phase::EnsuringTargets:
            if (mPhaseTicks > kMaxFetchTicks)
            {
                mResult.timedOut = true;
                finish(false, "Timed out creating #Wildfire destination folders in inventory.");
                return false;
            }
            advanceEnsureTargets();
            break;

        case Phase::FetchingTrees:
            if (mPhaseTicks > kMaxFetchTicks)
            {
                mResult.timedOut = true;
                finish(false, "Timed out waiting for #Firestorm AO / Favorite Wearables subfolders to finish loading.");
                return false;
            }
            advanceFetchTrees();
            break;

        case Phase::Cloning:
            ++mCloneTotalTicks;
            if (mPendingOps == 0)
            {
                finish(true);
            }
            else if (mPhaseTicks > kMaxCloneStallTicks || mCloneTotalTicks > kMaxCloneTotalTicks)
            {
                mResult.timedOut = true;
                const bool stalled = (mPhaseTicks > kMaxCloneStallTicks);
                LL_WARNS("FirestormImport") << "Timed out (" << (stalled ? "60s without progress" : "10min total limit")
                                            << ") waiting for " << mPendingOps
                                            << " inventory link/folder callback(s) (created "
                                            << mResult.aoLinksCreated << " AO link(s), "
                                            << mResult.wearableLinksCreated << " wearable link(s) so far)." << LL_ENDL;
                const std::string msg =
                    std::string(stalled ? "Timed out after 60s without inventory progress (waiting for " : "Timed out waiting for ") +
                    std::to_string(mPendingOps) +
                    " inventory server callback(s)). " +
                    std::to_string(mResult.aoLinksCreated + mResult.wearableLinksCreated) +
                    " link(s) were created so far; re-running Import will safely fill in any remaining items without duplicates.";
                finish(false, msg);
            }
            break;
    }

    // Never return true, or LLEventTimer will self-delete this singleton.
    return false;
}

void WildfireFirestormInvImporter::advanceFetchRoot()
{
    const LLUUID rootID = gInventory.getRootFolderID();
    if (!gInventory.isCategoryComplete(rootID))
    {
        gInventory.fetchDescendentsOf(rootID);
        return;
    }

    mFirestormRootID = findDirectChildCategory(rootID, kFirestormRootFolderName);
    if (mFirestormRootID.isNull())
    {
        mResult.firestormFolderFound = false;
        finish(true);
        return;
    }

    mResult.firestormFolderFound = true;
    if (!gInventory.isCategoryComplete(mFirestormRootID))
    {
        gInventory.fetchDescendentsOf(mFirestormRootID);
        return;
    }

    if (mOptions.importAO)
    {
        mFirestormAOID = findDirectChildCategory(mFirestormRootID, kAOFolderName);
        mResult.aoSourceFound = mFirestormAOID.notNull();
    }
    if (mOptions.importWearableFavorites)
    {
        mFirestormWearablesID = findDirectChildCategory(mFirestormRootID, kWearableFavoritesFolderName);
        mResult.wearableSourceFound = mFirestormWearablesID.notNull();
    }

    if (mFirestormAOID.isNull() && mFirestormWearablesID.isNull())
    {
        finish(true);
        return;
    }

    mPhase = Phase::EnsuringTargets;
    mPhaseTicks = 0;
    emitProgress("Preparing #Wildfire destination folders...");
    advanceEnsureTargets();
}

void WildfireFirestormInvImporter::advanceEnsureTargets()
{
    const LLUUID rootID = gInventory.getRootFolderID();
    const U32 gen = mGeneration;

    if (mWildfireRootID.isNull())
    {
        mWildfireRootID = findDirectChildCategory(rootID, ROOT_FIRESTORM_FOLDER);
        if (mWildfireRootID.isNull())
        {
            if (!mCreatingWildfireRoot)
            {
                mCreatingWildfireRoot = true;
                gInventory.createNewCategory(
                    rootID,
                    LLFolderType::FT_NONE,
                    ROOT_FIRESTORM_FOLDER,
                    [this, gen](const LLUUID& newCatID)
                    {
                        if (mGeneration != gen)
                        {
                            return;
                        }
                        mCreatingWildfireRoot = false;
                        mWildfireRootID = newCatID;
                    });
            }
            return;
        }
    }

    if (!gInventory.isCategoryComplete(mWildfireRootID))
    {
        gInventory.fetchDescendentsOf(mWildfireRootID);
        return;
    }

    bool waitingOnTarget = false;

    if (mFirestormAOID.notNull() && mWildfireAOID.isNull())
    {
        mWildfireAOID = AOEngine::instance().getAOFolder();
        if (mWildfireAOID.isNull())
        {
            mWildfireAOID = findDirectChildCategory(mWildfireRootID, kAOFolderName);
        }
        if (mWildfireAOID.isNull())
        {
            waitingOnTarget = true;
            if (!mCreatingWildfireAO)
            {
                mCreatingWildfireAO = true;
                disableFolderLocks();
                gInventory.createNewCategory(
                    mWildfireRootID,
                    LLFolderType::FT_NONE,
                    kAOFolderName,
                    [this, gen](const LLUUID& newCatID)
                    {
                        if (mGeneration != gen)
                        {
                            return;
                        }
                        mCreatingWildfireAO = false;
                        mWildfireAOID = newCatID;
                    });
            }
        }
    }

    if (mFirestormWearablesID.notNull() && mWildfireWearablesID.isNull())
    {
        mWildfireWearablesID = FSFloaterWearableFavorites::getFavoritesFolder();
        if (mWildfireWearablesID.isNull())
        {
            mWildfireWearablesID = findDirectChildCategory(mWildfireRootID, kWearableFavoritesFolderName);
        }
        if (mWildfireWearablesID.isNull())
        {
            waitingOnTarget = true;
            if (!mCreatingWildfireWearables)
            {
                mCreatingWildfireWearables = true;
                disableFolderLocks();
                FSFloaterWearableFavorites::initCategory(
                    [this, gen](const LLUUID& newCatID)
                    {
                        if (mGeneration != gen)
                        {
                            return;
                        }
                        mCreatingWildfireWearables = false;
                        mWildfireWearablesID = newCatID;
                    });
            }
        }
    }

    if (waitingOnTarget)
    {
        return;
    }

    mPhase = Phase::FetchingTrees;
    mPhaseTicks = 0;
    emitProgress("Loading Firestorm AO and Favorite Wearables inventory folders...");
    advanceFetchTrees();
}

void WildfireFirestormInvImporter::advanceFetchTrees()
{
    bool ready = true;
    if (mFirestormAOID.notNull())
    {
        if (!ensureSubtreeFetched(mFirestormAOID))
        {
            ready = false;
        }
        if (!ensureSubtreeFetched(mWildfireAOID))
        {
            ready = false;
        }
    }
    if (mFirestormWearablesID.notNull())
    {
        if (!ensureSubtreeFetched(mFirestormWearablesID))
        {
            ready = false;
        }
        if (!ensureSubtreeFetched(mWildfireWearablesID))
        {
            ready = false;
        }
    }

    if (!ready)
    {
        return;
    }

    beginCloning();
}

void WildfireFirestormInvImporter::snapshotAOSubtree(
    const LLUUID& srcCatID,
    const LLUUID& existingDstCatID,
    FolderCloneNode& outNode)
{
    outNode.existingDestCategoryID = existingDstCatID;

    std::set<LLUUID> existingLinkedTargets;
    std::map<std::string, LLUUID> existingSubfolders;

    if (existingDstCatID.notNull())
    {
        LLInventoryModel::cat_array_t* dstCats = nullptr;
        LLInventoryModel::item_array_t* dstItems = nullptr;
        gInventory.getDirectDescendentsOf(existingDstCatID, dstCats, dstItems);
        if (dstItems)
        {
            for (const auto& item : *dstItems)
            {
                if (!item)
                {
                    continue;
                }
                const LLUUID targetID = item->getLinkedUUID().notNull() ? item->getLinkedUUID() : item->getUUID();
                existingLinkedTargets.insert(targetID);
            }
        }
        if (dstCats)
        {
            for (const auto& cat : *dstCats)
            {
                if (cat && !cat->getName().empty())
                {
                    existingSubfolders.emplace(cat->getName(), cat->getUUID());
                }
            }
        }
    }

    LLInventoryModel::cat_array_t* cats = nullptr;
    LLInventoryModel::item_array_t* items = nullptr;
    gInventory.getDirectDescendentsOf(srcCatID, cats, items);

    if (items)
    {
        for (const auto& item : *items)
        {
            if (!item)
            {
                continue;
            }
            if (item->getInventoryType() != LLInventoryType::IT_ANIMATION)
            {
                continue;
            }
            if (!LLAssetType::lookupCanLink(item->getType()))
            {
                continue;
            }
            if (item->getActualType() == LLAssetType::AT_LINK && item->getLinkedUUID().isNull())
            {
                ++mResult.brokenLinksSkipped;
                continue;
            }
            const LLUUID targetID = item->getLinkedUUID().notNull() ? item->getLinkedUUID() : item->getUUID();
            if (!existingLinkedTargets.insert(targetID).second)
            {
                continue;
            }
            outNode.sourceItemIDs.push_back(item->getUUID());
        }
    }

    if (cats)
    {
        for (const auto& childCat : *cats)
        {
            if (!childCat || childCat->getName().empty())
            {
                continue;
            }
            LLUUID matchingDstID;
            if (auto it = existingSubfolders.find(childCat->getName()); it != existingSubfolders.end())
            {
                matchingDstID = it->second;
            }

            FolderCloneNode childNode;
            childNode.folderName = childCat->getName();
            childNode.kind = NodeKind::AOSubfolder;
            snapshotAOSubtree(childCat->getUUID(), matchingDstID, childNode);

            // Keep child if we need to create the subfolder or populate missing links/descendants
            if (matchingDstID.isNull() || !childNode.sourceItemIDs.empty() || !childNode.children.empty())
            {
                outNode.children.push_back(std::move(childNode));
            }
        }
    }
}

void WildfireFirestormInvImporter::snapshotAOPlan(std::vector<FolderCloneNode>& outNodes)
{
    if (mFirestormAOID.isNull() || mWildfireAOID.isNull())
    {
        return;
    }

    std::map<std::string, LLUUID> existingSetByBaseName;
    std::set<std::string> seenSourceBaseNames;
    bool targetHasDefault = false;

    LLInventoryModel::cat_array_t* wfCats = nullptr;
    LLInventoryModel::item_array_t* wfItems = nullptr;
    gInventory.getDirectDescendentsOf(mWildfireAOID, wfCats, wfItems);
    if (wfCats)
    {
        for (const auto& cat : *wfCats)
        {
            if (!cat)
            {
                continue;
            }
            const std::string baseName = extractAOSetBaseName(cat->getName());
            if (!baseName.empty())
            {
                existingSetByBaseName.emplace(baseName, cat->getUUID());
            }
            if (hasAOSetDefaultMarker(cat->getName()))
            {
                targetHasDefault = true;
            }
        }
    }

    LLInventoryModel::cat_array_t* fsCats = nullptr;
    LLInventoryModel::item_array_t* fsItems = nullptr;
    gInventory.getDirectDescendentsOf(mFirestormAOID, fsCats, fsItems);
    if (!fsCats)
    {
        return;
    }

    for (const auto& setCat : *fsCats)
    {
        if (!setCat)
        {
            continue;
        }
        const std::string baseName = extractAOSetBaseName(setCat->getName());
        if (baseName.empty() || !seenSourceBaseNames.insert(baseName).second)
        {
            continue;
        }

        if (auto it = existingSetByBaseName.find(baseName); it != existingSetByBaseName.end())
        {
            // Inspect existing AO set folder and repair any missing animation subfolders/links
            // (e.g. from an earlier interrupted/timed-out import) without duplicating existing ones.
            FolderCloneNode repairNode;
            repairNode.folderName = setCat->getName();
            repairNode.kind = NodeKind::AOSetRoot;
            repairNode.isRepair = true;
            snapshotAOSubtree(setCat->getUUID(), it->second, repairNode);
            if (repairNode.sourceItemIDs.empty() && repairNode.children.empty())
            {
                ++mResult.aoSetsSkipped;
            }
            else
            {
                outNodes.push_back(std::move(repairNode));
            }
            continue;
        }

        FolderCloneNode setNode;
        setNode.folderName = formatImportedAOSetFolderName(setCat->getName(), !targetHasDefault);
        setNode.kind = NodeKind::AOSetRoot;
        if (hasAOSetDefaultMarker(setNode.folderName))
        {
            targetHasDefault = true;
        }

        snapshotAOSubtree(setCat->getUUID(), LLUUID::null, setNode);
        outNodes.push_back(std::move(setNode));
    }
}

void WildfireFirestormInvImporter::snapshotWearablesSubtree(
    const LLUUID& srcCatID,
    const LLUUID& existingDstCatID,
    FolderCloneNode& outNode,
    bool isRoot)
{
    outNode.existingDestCategoryID = existingDstCatID;

    std::set<LLUUID> existingLinkedTargets;
    std::map<std::string, LLUUID> existingSubfolders;

    if (existingDstCatID.notNull())
    {
        LLInventoryModel::cat_array_t* dstCats = nullptr;
        LLInventoryModel::item_array_t* dstItems = nullptr;
        gInventory.getDirectDescendentsOf(existingDstCatID, dstCats, dstItems);
        if (dstItems)
        {
            for (const auto& item : *dstItems)
            {
                if (!item)
                {
                    continue;
                }
                const LLUUID targetID = item->getLinkedUUID().notNull() ? item->getLinkedUUID() : item->getUUID();
                existingLinkedTargets.insert(targetID);
            }
        }
        if (dstCats)
        {
            for (const auto& cat : *dstCats)
            {
                if (cat && !cat->getName().empty())
                {
                    existingSubfolders.emplace(cat->getName(), cat->getUUID());
                }
            }
        }
    }

    LLInventoryModel::cat_array_t* srcCats = nullptr;
    LLInventoryModel::item_array_t* srcItems = nullptr;
    gInventory.getDirectDescendentsOf(srcCatID, srcCats, srcItems);

    if (srcItems)
    {
        for (const auto& item : *srcItems)
        {
            if (!item)
            {
                continue;
            }
            if (!LLAssetType::lookupCanLink(item->getType()))
            {
                continue;
            }
            if (item->getActualType() == LLAssetType::AT_LINK && item->getLinkedUUID().isNull())
            {
                ++mResult.brokenLinksSkipped;
                continue;
            }
            const LLUUID targetID = item->getLinkedUUID().notNull() ? item->getLinkedUUID() : item->getUUID();
            if (!existingLinkedTargets.insert(targetID).second)
            {
                ++mResult.wearableLinksSkipped;
                continue;
            }
            outNode.sourceItemIDs.push_back(item->getUUID());
        }
    }

    if (srcCats)
    {
        for (const auto& srcSubCat : *srcCats)
        {
            if (!srcSubCat || srcSubCat->getName().empty())
            {
                continue;
            }
            LLUUID matchingDstID;
            if (auto it = existingSubfolders.find(srcSubCat->getName()); it != existingSubfolders.end())
            {
                matchingDstID = it->second;
            }

            FolderCloneNode childNode;
            childNode.folderName = srcSubCat->getName();
            childNode.kind = NodeKind::WearablesSubfolder;
            snapshotWearablesSubtree(srcSubCat->getUUID(), matchingDstID, childNode, false);

            // Keep child if it creates a new folder or adds any links/nested folders
            if (matchingDstID.isNull() || !childNode.sourceItemIDs.empty() || !childNode.children.empty())
            {
                outNode.children.push_back(std::move(childNode));
            }
        }
    }
    (void)isRoot;
}

void WildfireFirestormInvImporter::snapshotWearablesPlan(FolderCloneNode& outRootNode)
{
    if (mFirestormWearablesID.isNull() || mWildfireWearablesID.isNull())
    {
        return;
    }
    outRootNode.folderName = kWearableFavoritesFolderName;
    outRootNode.kind = NodeKind::WearablesRoot;
    snapshotWearablesSubtree(mFirestormWearablesID, mWildfireWearablesID, outRootNode, true);
}

void WildfireFirestormInvImporter::beginCloning()
{
    std::vector<FolderCloneNode> aoSetNodes;
    if (mFirestormAOID.notNull() && mWildfireAOID.notNull())
    {
        snapshotAOPlan(aoSetNodes);
    }

    FolderCloneNode wearablesRootNode;
    bool hasWearablesWork = false;
    if (mFirestormWearablesID.notNull() && mWildfireWearablesID.notNull())
    {
        snapshotWearablesPlan(wearablesRootNode);
        hasWearablesWork = !wearablesRootNode.sourceItemIDs.empty() || !wearablesRootNode.children.empty();
    }

    if (aoSetNodes.empty() && !hasWearablesWork)
    {
        finish(true);
        return;
    }

    mPhase = Phase::Cloning;
    mPhaseTicks = 0;
    mCloneTotalTicks = 0;
    mPendingOps = 0;
    disableFolderLocks();
    emitProgress("Cloning AO sets and Favorite Wearables into #Wildfire...");

    // Hold a guard op so synchronous callbacks can't prematurely trigger finish()
    ++mPendingOps;

    for (auto& setNode : aoSetNodes)
    {
        dispatchNode(mWildfireAOID, std::make_shared<FolderCloneNode>(std::move(setNode)));
    }
    if (hasWearablesWork)
    {
        dispatchNode(mWildfireRootID, std::make_shared<FolderCloneNode>(std::move(wearablesRootNode)));
    }

    onOperationComplete(); // Release guard op
}

void WildfireFirestormInvImporter::dispatchNode(
    const LLUUID& parentCatID,
    std::shared_ptr<FolderCloneNode> node,
    std::shared_ptr<bool> repairTracked)
{
    if (!node || parentCatID.isNull())
    {
        return;
    }

    const bool isAO = (node->kind == NodeKind::AOSetRoot || node->kind == NodeKind::AOSubfolder);
    if (!repairTracked && node->kind == NodeKind::AOSetRoot && node->isRepair)
    {
        repairTracked = std::make_shared<bool>(false);
    }

    if (node->existingDestCategoryID.notNull())
    {
        const LLUUID dstID = node->existingDestCategoryID;
        if (!node->sourceItemIDs.empty())
        {
            dispatchLinks(dstID, node->sourceItemIDs, isAO, repairTracked);
        }
        for (auto& child : node->children)
        {
            dispatchNode(dstID, std::make_shared<FolderCloneNode>(std::move(child)), repairTracked);
        }
        return;
    }

    const U32 gen = mGeneration;
    ++mPendingOps;
    gInventory.createNewCategory(
        parentCatID,
        LLFolderType::FT_NONE,
        node->folderName,
        [this, gen, node, isAO, repairTracked](const LLUUID& newCatID)
        {
            if (mGeneration != gen)
            {
                return;
            }
            if (newCatID.notNull())
            {
                if (node->kind == NodeKind::AOSetRoot)
                {
                    ++mResult.aoSetsImported;
                }
                else if (node->kind == NodeKind::WearablesSubfolder)
                {
                    ++mResult.wearableFoldersCreated;
                }
                else if (node->kind == NodeKind::AOSubfolder && repairTracked && !*repairTracked)
                {
                    *repairTracked = true;
                    ++mResult.aoSetsRepaired;
                }

                if (!node->sourceItemIDs.empty())
                {
                    dispatchLinks(newCatID, node->sourceItemIDs, isAO, repairTracked);
                }
                for (auto& child : node->children)
                {
                    dispatchNode(newCatID, std::make_shared<FolderCloneNode>(std::move(child)), repairTracked);
                }
            }
            else
            {
                ++mResult.failedOps;
                LL_WARNS("FirestormImport") << "Failed to create inventory folder '" << node->folderName << "'" << LL_ENDL;
            }
            onOperationComplete();
        });
}

void WildfireFirestormInvImporter::dispatchLinks(
    const LLUUID& dstCatID,
    const std::vector<LLUUID>& sourceItemIDs,
    bool isAO,
    std::shared_ptr<bool> repairTracked)
{
    LLInventoryObject::const_object_list_t objArray;
    for (const LLUUID& srcID : sourceItemIDs)
    {
        if (const LLViewerInventoryItem* item = gInventory.getItem(srcID))
        {
            if (LLAssetType::lookupCanLink(item->getType()))
            {
                objArray.push_back(LLConstPointer<LLInventoryObject>(item));
            }
        }
    }

    if (objArray.empty())
    {
        return;
    }

    // Both AIS3 (llaisapi.cpp CREATEINVENTORY loops over _created_items) and legacy UDP invoke
    // the callback ONCE PER CREATED LINK on success; on an AIS3 batch error a single null UUID
    // callback fires instead, so track remainingInBatch to handle both paths accurately.
    const size_t expectedCallbacks = objArray.size();
    const bool isAis3 = AISAPI::isAvailable();
    auto remainingInBatch = std::make_shared<size_t>(expectedCallbacks);
    const U32 gen = mGeneration;
    mPendingOps += expectedCallbacks;

    LLPointer<LLInventoryCallback> cb = new LLBoostFuncInventoryCallback(
        [this, gen, isAO, isAis3, remainingInBatch, repairTracked](const LLUUID& newItemID)
        {
            if (mGeneration != gen || *remainingInBatch == 0u)
            {
                return;
            }
            if (newItemID.notNull())
            {
                --(*remainingInBatch);
                if (isAO)
                {
                    ++mResult.aoLinksCreated;
                    if (repairTracked && !*repairTracked)
                    {
                        *repairTracked = true;
                        ++mResult.aoSetsRepaired;
                    }
                }
                else
                {
                    ++mResult.wearableLinksCreated;
                }
                completePendingOps(1u);
            }
            else if (isAis3)
            {
                // AIS3 batch failure fires one null callback for the whole batch
                const size_t failedCount = *remainingInBatch;
                *remainingInBatch = 0u;
                mResult.failedOps += failedCount;
                LL_WARNS("FirestormImport") << "AIS3 link batch failed (" << failedCount << " link(s) not created)" << LL_ENDL;
                completePendingOps(failedCount);
            }
            else
            {
                --(*remainingInBatch);
                ++mResult.failedOps;
                completePendingOps(1u);
            }
        });

    link_inventory_array(dstCatID, objArray, cb);
}

void WildfireFirestormInvImporter::completePendingOps(size_t count)
{
    if (mPhase == Phase::Cloning && count > 0u)
    {
        // Fynd 3: Reset the 60s inactivity stall timer on every completed folder/link callback
        // so large AO / Favorite Wearable imports that make steady progress never abort at 60s.
        mPhaseTicks = 0u;
    }
    if (count >= mPendingOps)
    {
        mPendingOps = 0u;
    }
    else
    {
        mPendingOps -= count;
    }
    if (mPhase == Phase::Cloning && mPendingOps == 0u)
    {
        finish(mResult.failedOps == 0u,
               mResult.failedOps > 0u
                   ? ("Inventory import finished with " + std::to_string(mResult.failedOps) +
                      " failed operation(s); re-running Import will safely retry missing items.")
                   : std::string());
    }
}

void WildfireFirestormInvImporter::onOperationComplete()
{
    completePendingOps(1u);
}

void WildfireFirestormInvImporter::disableFolderLocks()
{
    if (mLocksDisabled)
    {
        return;
    }
    mSavedLockAO = gSavedPerAccountSettings.getBOOL("LockAOFolders");
    mSavedLockWearables = gSavedPerAccountSettings.getBOOL("LockWearableFavoritesFolders");
    if (mOptions.importAO)
    {
        gSavedPerAccountSettings.setBOOL("LockAOFolders", false);
    }
    if (mOptions.importWearableFavorites)
    {
        gSavedPerAccountSettings.setBOOL("LockWearableFavoritesFolders", false);
    }
    mLocksDisabled = true;
}

void WildfireFirestormInvImporter::restoreFolderLocks()
{
    if (!mLocksDisabled)
    {
        return;
    }
    gSavedPerAccountSettings.setBOOL("LockAOFolders", mSavedLockAO);
    gSavedPerAccountSettings.setBOOL("LockWearableFavoritesFolders", mSavedLockWearables);
    mLocksDisabled = false;
}

void WildfireFirestormInvImporter::emitProgress(const std::string& status)
{
    if (mProgressCallback)
    {
        mProgressCallback(status);
    }
}

void WildfireFirestormInvImporter::finish(bool success, const std::string& errorMessage)
{
    restoreFolderLocks();
    mEventTimer.stop();
    mPhase = Phase::Idle;
    mPendingOps = 0;

    mResult.success = success;
    if (!errorMessage.empty())
    {
        mResult.errorMessage = errorMessage;
    }

    if (mResult.aoSetsImported > 0 || mResult.aoSetsRepaired > 0 || mResult.aoLinksCreated > 0)
    {
        AOEngine::instance().reload(false);
    }

    LL_INFOS("FirestormImport") << "Inventory import finished (success=" << success
                                << ", aoSetsImported=" << mResult.aoSetsImported
                                << ", aoSetsRepaired=" << mResult.aoSetsRepaired
                                << ", aoSetsSkipped=" << mResult.aoSetsSkipped
                                << ", aoLinks=" << mResult.aoLinksCreated
                                << ", wearableFolders=" << mResult.wearableFoldersCreated
                                << ", wearableLinks=" << mResult.wearableLinksCreated
                                << ", wearableSkipped=" << mResult.wearableLinksSkipped
                                << ", brokenSkipped=" << mResult.brokenLinksSkipped
                                << ", failedOps=" << mResult.failedOps << ")" << LL_ENDL;

    CompletionCallback cb = std::move(mCompletionCallback);
    mProgressCallback = nullptr;
    mCompletionCallback = nullptr;

    if (cb)
    {
        cb(mResult);
    }
}

} // namespace wildfire_firestorm_import
