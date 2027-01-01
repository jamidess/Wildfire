// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_core_world_tex_commit.cpp
 * @brief World texture commit, staging mirror/queue, warm BCn metadata, eviction clock, and world media (M3d).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_core_shared_internal.h"

namespace firedodo_d3d12_cutover
{
    void clearWorldTextureMipRestoreLocked() noexcept
    {
        releaseActiveWorldTextureMipRestoreLocked();
        sWorldTextureMipRestores = {};
    }

    bool worldTextureMipRestoreOwnsSlotLocked(const FiredodoD3D12NativeCutoverState& st,
        const WorldTextureMipRestoreDemand& demand) noexcept
    {
        const auto& owner = demand.owner;
        return demand.key != 0u && !demand.abandoned && owner.slot < kDirectNativeWorldTexSlotCount &&
            st.directPresentWorldTexKey[owner.slot] == demand.key &&
            st.directPresentWorldTexSlotGeneration[owner.slot] == owner.generation &&
            st.directPresentWorldTexFirstResidentMip[owner.slot] != 0u;
    }

    void removeWorldTextureMipRestoreLocked(U32 slot) noexcept
    {
        for (auto& demand : sWorldTextureMipRestores)
        {
            if (demand.key == 0u || demand.owner.slot != slot || demand.abandoned) continue;
            if (&demand == sActiveWorldTextureMipRestore)
            {
                if (demand.fetching || demand.encoding)
                {
                    demand.abandoned = true;
                    continue;
                }
                releaseActiveWorldTextureMipRestoreLocked();
            }
            demand = {};
        }
    }

    void activateWorldTextureMipRestoreLocked(WorldTextureMipRestoreDemand& demand,
        WorldTraceClock::time_point offerDeadline) noexcept
    {
        demand.owner.restoreSerial = ++sWorldTextureMipRestoreSerial;
        demand.offerDeadline = offerDeadline;
        demand.expires = {};
        sActiveWorldTextureMipRestore = &demand;
        sWorldTextureMipRestoreKey.store(demand.key, std::memory_order_relaxed);
    }

    WorldTextureMipRestoreDemand* activeWorldTextureMipRestoreLocked(U64 key) noexcept
    {
        auto* demand = sActiveWorldTextureMipRestore;
        return demand && demand->key == key ? demand : nullptr;
    }

    S32 findWorldTextureMipSourceDiscard(U32 fullWidth, U32 fullHeight, S32 maxDiscard,
        U32 targetWidth, U32 targetHeight, U32 sourceExtent, bool exact) noexcept
    {
        for (S32 discard = std::min(maxDiscard, 31); discard >= 0; --discard)
        {
            const U32 width = fullWidth >> discard;
            const U32 height = fullHeight >> discard;
            if (width == 0u || height == 0u || width > kDirectNativeWorldTexDim || height > kDirectNativeWorldTexDim)
                continue;
            const U32 gpuWidth = worldTextureTargetDimension(width);
            const U32 gpuHeight = worldTextureTargetDimension(height);
            const U32 extent = std::max(width, height);
            const bool matches = exact ? gpuWidth == targetWidth && gpuHeight == targetHeight && extent == sourceExtent
                : gpuWidth >= targetWidth && gpuHeight >= targetHeight && extent >= sourceExtent;
            if (matches) return discard;
        }
        return -1;
    }

    bool beginWorldTextureMipRestoreEncodeLocked(FiredodoD3D12NativeCutoverState& st,
        U64 key, U32 width, U32 height, WorldTextureSlotOwner& owner) noexcept
    {
        auto* active = activeWorldTextureMipRestoreLocked(key);
        if (!active || active->forbidden || !worldTextureMipRestoreOwnsSlotLocked(st, *active)) return false;
        auto& demand = *active;
        const auto now = WorldTraceClock::now();
        if (demand.encoding || now < demand.nextAttempt || now >= demand.expires ||
            worldTextureTargetDimension(width) < demand.width || worldTextureTargetDimension(height) < demand.height ||
            std::max(width, height) < demand.sourceExtent ||
            width > kDirectNativeWorldTexDim || height > kDirectNativeWorldTexDim ||
            st.directPresentWorldTexDirty[demand.owner.slot]) return false;
        demand.encoding = true;
        owner = demand.owner;
        return true;
    }

    void endWorldTextureMipRestoreEncodeLocked(const WorldTextureSlotOwner& owner) noexcept
    {
        auto* demand = sActiveWorldTextureMipRestore;
        if (!demand || demand->owner != owner) return;
        demand->encoding = false;
        demand->nextAttempt = WorldTraceClock::now() + std::chrono::seconds(1);
    }

    bool skipStaleWorldTextureOwnerLocked(
        const FiredodoD3D12NativeCutoverState& st, U64 textureKey, const WorldTextureSlotOwner& owner) noexcept
    {
        if (owner.slot == kDirectNativeWorldTexSlotCount ||
            (owner.slot < kDirectNativeWorldTexSlotCount &&
             st.directPresentWorldTexKey[owner.slot] == textureKey &&
             st.directPresentWorldTexSlotGeneration[owner.slot] == owner.generation))
        {
            return false;
        }
        ++sWorldTextureStaleOwnerResultsSkippedTotal;
        return true;
    }

    bool skipLowerExtentWorldTextureResultLocked(
        FiredodoD3D12NativeCutoverState& st,
        const EncodedWorldTexturePayload& payload,
        U32* outSrvSlot) noexcept
    {
        // Repeat the admission extent check after encode, under the same mutex
        // as commit: another encoder may have accepted a higher extent meanwhile.
        const auto it = st.directPresentWorldTexKeyToSlotIdx.find(
            static_cast<std::uintptr_t>(payload.textureKey));
        if (it != st.directPresentWorldTexKeyToSlotIdx.end())
        {
            const U32 wi = it->second;
            if (wi < kDirectNativeWorldTexSlotCount &&
                st.directPresentWorldTexKey[wi] == payload.textureKey &&
                st.directPresentWorldTexSrcExtent[wi] > payload.cappedSrcExtent)
            {
                if (outSrvSlot) *outSrvSlot = firedodoWorldTexPoolIdxToSrvSlot(wi);
                ++sWorldLowerExtentResultsSkippedTotal;
                return true;
            }
        }
        return false;
    }

    bool requireWorldTextureFullChannelsLocked(
        FiredodoD3D12NativeCutoverState& st, U32 wi) noexcept
    {
        if (wi >= kDirectNativeWorldTexSlotCount) return true;
        const U64 key = st.directPresentWorldTexKey[wi];
        auto* resource = st.directPresentWorldTexD3D12[wi];
        const bool resIsBc5 = (resource != nullptr) && (resource->GetDesc().Format == DXGI_FORMAT_BC5_UNORM);
        const bool stagedIsBc5 = (st.directPresentWorldTexFormat[wi] == DXGI_FORMAT_BC5_UNORM);
        if (key != 0u && (resIsBc5 || stagedIsBc5 || worldTexRoleOf(key) == WorldTexRole::NormalOnly))
        {
            requireWorldBc5TrialColorLocked(st, key);
        }
        // While an RGB payload is pending, the bindable resource can still be BC5.
        return !resIsBc5;
    }


    WorldTexEvictionRank classifyWorldTexSlotEvictionRank(
        const FiredodoD3D12NativeCutoverState& st,
        U32 wi,
        U64 curViewerFrame,
        const D3D12SceneTextureKeyPacket* optPacket,
        bool allowEmergencyTier) noexcept
    {
        WorldTexEvictionRank out{};
        if (wi >= kDirectNativeWorldTexSlotCount ||
            st.directPresentWorldTexKey[wi] == 0u ||
            isPinnedWorldTexKey(st.directPresentWorldTexKey[wi]))
        {
            return out;
        }
        const U64 lru = st.directPresentWorldTexLru[wi];
        const U64 lastUsed = st.directPresentWorldTexLastUsedFrame[wi];
        if (curViewerFrame > 0u && lastUsed + 8u >= curViewerFrame)
        {
            return out;
        }

        if (st.worldTexTrackedSubmissions == 0u)
        {
            if (curViewerFrame > lastUsed + 300u)
            {
                out = {2u, lastUsed, lru};
            }
            else if (allowEmergencyTier && (curViewerFrame == 0u || curViewerFrame > lastUsed + 8u))
            {
                out = {3u, lastUsed, lru};
            }
            return out;
        }

        const U64 lastSub = st.worldTexLastSubmittedFrame[wi];
        const U64 uploadedFrame = st.worldTexUploadedFrame[wi];
        const U64 texKey = st.directPresentWorldTexKey[wi];
        const bool packetExpected = optPacket != nullptr &&
            optPacket->matchesWorldSlotKey(firedodoWorldTexPoolIdxToSrvSlot(wi), texKey);
        if (packetExpected)
        {
            return out;
        }
        if (!isWorldTextureBudgetCapForTestActive() &&
            isWorldTexSlotHudProtected(st, wi, curViewerFrame, allowEmergencyTier ? 600u : 7200u))
        {
            return out;
        }
        // Paket B (Gap G9): protect freshly re-uploaded textures from immediate re-eviction thrash.
        if (!isWorldTextureBudgetCapForTestActive() &&
            sWorldTexEvictionRescueTracker.isProtectedFromEviction(texKey, curViewerFrame, allowEmergencyTier))
        {
            return out;
        }
        const U32 slotMaxDim = std::max<U32>(
            st.directPresentWorldTexWidth[wi],
            st.directPresentWorldTexHeight[wi]);
        // Protect <=1024px visible alpha/mask textures for 180 frames during normal sweeps.
        // For 2048px textures or under emergency VRAM pressure, protect only actively on-screen
        // textures (12 frames) so off-screen 2K textures cannot starve the budget sweeper into WDDM paging.
        const std::uint32_t alphaProtectWindow =
            (allowEmergencyTier || (lastSub != 0u && slotMaxDim > 1024u)) ? 12u : 180u;
        if (firedodoIsD3D12TextureWantedByVisibleAlphaOrMask(
                texKey, static_cast<std::uint32_t>(curViewerFrame), alphaProtectWindow))
        {
            sFas19Telemetry.visibleAlphaMaskEvictionProtectedHitsTotal.fetch_add(
                1u, std::memory_order_relaxed);
            return out;
        }
        const std::uint8_t persistOwnerMask =
            st.directPresentWorldTexPersistentOwnerMaskAtomic[wi].load(std::memory_order_relaxed);
        const bool ownerProtActive = !isWorldTextureBudgetCapForTestActive();
        const bool isSelfAvatarOwned =
            ownerProtActive && ((persistOwnerMask & kWorldTexOwnerBitSelfAvatar) != 0u);
        const bool isOtherAvatarOrAnimeshOwned =
            ownerProtActive && ((persistOwnerMask & kWorldTexOwnerBitOtherAvatar) != 0u);
        if (lastSub == 0u)
        {
            const U64 lastActiveFrame = std::max(uploadedFrame, lastUsed);
            const U64 inactiveAge = (curViewerFrame > lastActiveFrame) ? (curViewerFrame - lastActiveFrame) : 0u;
            if (isSelfAvatarOwned && inactiveAge <= 1800u)
            {
                return out;
            }
            if (isOtherAvatarOrAnimeshOwned)
            {
                if (inactiveAge > 600u)
                {
                    out = {2u, lastActiveFrame, lru};
                }
                else if (allowEmergencyTier && (curViewerFrame == 0u || inactiveAge > 180u))
                {
                    out = {3u, lastActiveFrame, lru};
                }
                return out;
            }
            if (inactiveAge > 600u)
            {
                out = {0u, lastActiveFrame, lru};
            }
            else if (inactiveAge > 300u)
            {
                out = {1u, lastActiveFrame, lru};
            }
            else if (allowEmergencyTier && (curViewerFrame == 0u || inactiveAge > 60u))
            {
                out = {3u, lastActiveFrame, lru};
            }
            return out;
        }

        const U64 lastDrawFrame = lastSub - 1u;
        const U64 trueDrawAge = (curViewerFrame > lastDrawFrame) ? (curViewerFrame - lastDrawFrame) : 0u;
        const U64 lastActiveFrame = std::max(lastDrawFrame, lastUsed);
        const U64 inactiveAge = (curViewerFrame > lastActiveFrame) ? (curViewerFrame - lastActiveFrame) : 0u;
        if (isSelfAvatarOwned && inactiveAge <= 1800u)
        {
            return out;
        }
        if (isOtherAvatarOrAnimeshOwned)
        {
            // Keep animesh & nearby avatar textures behind all off-screen World scenery (Tier 0/1):
            // 600-frame (~30s) normal-sweep grace, then Tier 2 so gigabytes of off-screen scenery
            // are always reclaimed before animesh/avatars lose textures during camera zooms.
            if (trueDrawAge > 600u && inactiveAge > 600u)
            {
                out = {2u, lastActiveFrame, lru};
            }
            else if (allowEmergencyTier && trueDrawAge > 180u && inactiveAge > 180u)
            {
                out = {3u, lastActiveFrame, lru};
            }
            return out;
        }
        if (trueDrawAge > 600u && inactiveAge > 600u)
        {
            out = {0u, lastActiveFrame, lru};
        }
        else if (trueDrawAge > 240u && inactiveAge > 240u)
        {
            out = {1u, lastActiveFrame, lru};
        }
        else if (trueDrawAge > 600u)
        {
            out = {2u, lastDrawFrame, lru};
        }
        else if (allowEmergencyTier && trueDrawAge > 8u && inactiveAge > 8u)
        {
            out = {3u, lastActiveFrame, lru};
        }
        return out;
    }

    bool isWorldTexSlotEvictableByTrueDrawAge(
        const FiredodoD3D12NativeCutoverState& st,
        U32 wi,
        U64 curViewerFrame,
        const D3D12SceneTextureKeyPacket* optPacket) noexcept
    {
        return !st.directPresentWorldTexDirty[wi] &&
            classifyWorldTexSlotEvictionRank(st, wi, curViewerFrame, optPacket, false).eligible(false);
    }

    U32 selectEvictableWorldTexSlotClockLocked(
        FiredodoD3D12NativeCutoverState& st,
        U64 curViewerFrame,
        const D3D12SceneTextureKeyPacket* optPacket,
        bool allowEmergencyTier,
        const bool* optExcludeMask) noexcept
    {
        if (!optExcludeMask)
        {
            const U32 freeWi = popFreeWorldTexSlotLocked(st);
            if (freeWi < kDirectNativeWorldTexSlotCount)
            {
                sWorldTexHasAllocatableSlotAtomic.store(true, std::memory_order_relaxed);
                return freeWi;
            }
        }
        while (st.nextFreeWorldTexSlotHint < kDirectNativeWorldTexSlotCount)
        {
            const U32 cand = st.nextFreeWorldTexSlotHint++;
            if (st.directPresentWorldTexKey[cand] == 0u && (!optExcludeMask || !optExcludeMask[cand]))
            {
                sWorldTexHasAllocatableSlotAtomic.store(true, std::memory_order_relaxed);
                return cand;
            }
        }

        constexpr U32 kClockWindow = 512u;
        U32 bestIdx = kDirectNativeWorldTexSlotCount;
        WorldTexEvictionRank bestRank{};
        U32 cursor = (st.worldTexEvictCursor < kDirectNativeWorldTexSlotCount) ? st.worldTexEvictCursor : 0u;
        U32 scanned = 0u;
        while (scanned < kDirectNativeWorldTexSlotCount)
        {
            const U32 i = cursor;
            cursor = (cursor + 1u < kDirectNativeWorldTexSlotCount) ? (cursor + 1u) : 0u;
            ++scanned;
            if (optExcludeMask && optExcludeMask[i])
            {
                if (scanned == kClockWindow && bestIdx < kDirectNativeWorldTexSlotCount) break;
                continue;
            }
            if (st.directPresentWorldTexKey[i] == 0u)
            {
                st.worldTexEvictCursor = cursor;
                sWorldTexHasAllocatableSlotAtomic.store(true, std::memory_order_relaxed);
                return i;
            }
            if (!st.directPresentWorldTexDirty[i])
            {
                const WorldTexEvictionRank rank = classifyWorldTexSlotEvictionRank(
                    st, i, curViewerFrame, optPacket, allowEmergencyTier);
                if (rank.eligible(allowEmergencyTier))
                {
                    if (rank.tier == 0u && curViewerFrame > rank.primaryFrame + 1800u)
                    {
                        st.worldTexEvictCursor = cursor;
                        sWorldTexHasAllocatableSlotAtomic.store(true, std::memory_order_relaxed);
                        return i;
                    }
                    if (bestIdx >= kDirectNativeWorldTexSlotCount || rank < bestRank)
                    {
                        bestIdx = i;
                        bestRank = rank;
                    }
                }
            }
            if (scanned == kClockWindow && bestIdx < kDirectNativeWorldTexSlotCount)
            {
                break;
            }
        }
        st.worldTexEvictCursor = cursor;
        sWorldTexHasAllocatableSlotAtomic.store(
            bestIdx < kDirectNativeWorldTexSlotCount, std::memory_order_relaxed);
        return bestIdx;
    }

    struct WorldTexStagingState
    {
        std::mutex mutex;
        std::deque<PendingWorldTexStagingItem> pendingQueue;
        std::unordered_map<U64, WorldTexStagedMirrorInfo> stagedMirror;
    };

    static WorldTexStagingState& worldTexStagingState() noexcept
    {
        // Intentionally heap-allocated so late viewer texture destructors during CRT
        // execute_onexit_table never race against static mutex/map teardown.
        static WorldTexStagingState* const sState = new WorldTexStagingState();
        return *sState;
    }

    static std::atomic<U32> sWorldTexStagedMirrorCount{0u};

    static std::uint8_t inferComponentsFromDxgiFormat(U32 dxgiFmt, bool hasAlphaContent = false) noexcept
    {
        switch (static_cast<DXGI_FORMAT>(dxgiFmt))
        {
        case DXGI_FORMAT_BC3_UNORM:
        case DXGI_FORMAT_BC3_UNORM_SRGB:
            return 4u;
        case DXGI_FORMAT_BC7_UNORM:
        case DXGI_FORMAT_BC7_UNORM_SRGB:
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        case DXGI_FORMAT_B8G8R8A8_UNORM:
        case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
            return hasAlphaContent ? 4u : 3u;
        case DXGI_FORMAT_BC1_UNORM:
        case DXGI_FORMAT_BC1_UNORM_SRGB:
            return 3u;
        case DXGI_FORMAT_BC5_UNORM:
        case DXGI_FORMAT_BC5_SNORM:
            return 0u;
        default:
            return 0u;
        }
    }

    struct DiskBcnWarmCommitInfoEntry
    {
        U32 fullWidth = 0u;
        U32 fullHeight = 0u;
        U32 loadedWidth = 0u;
        U32 loadedHeight = 0u;
        std::uint8_t components = 0u;
        bool isAlphaMask = false;
    };

    struct WarmCommitInfoState
    {
        std::mutex mutex;
        std::unordered_map<DiskBcnUuidKey16, DiskBcnWarmCommitInfoEntry, DiskBcnUuidKey16Hash> byUuid;
    };

    static WarmCommitInfoState& warmCommitInfoState() noexcept
    {
        static WarmCommitInfoState* const sState = new WarmCommitInfoState();
        return *sState;
    }

    static void invalidateDiskBcnWarmHoldForKey(U64 textureKey) noexcept;
    static void clearAllDiskBcnWarmHolds() noexcept;

    void recordDiskBcnWarmCommitInfo(
        const U8 assetUuidBytes[16],
        U32 fullW,
        U32 fullH,
        U32 loadedW,
        U32 loadedH,
        U32 dxgiFmt,
        bool hasAlphaMaskPixels,
        bool hasSemiAlpha) noexcept
    {
        if (!assetUuidBytes || loadedW == 0u || loadedH == 0u) return;
        U64 lo = 0u, hi = 0u;
        std::memcpy(&lo, assetUuidBytes, 8u);
        std::memcpy(&hi, assetUuidBytes + 8u, 8u);
        if ((lo | hi) == 0u) return;
        try
        {
            const std::uint8_t inferredComps = inferComponentsFromDxgiFormat(
                dxgiFmt, hasSemiAlpha || hasAlphaMaskPixels);
            DiskBcnUuidKey16 key{};
            std::memcpy(key.bytes.data(), assetUuidBytes, 16u);
            auto& warmSt = warmCommitInfoState();
            std::lock_guard<std::mutex> lock(warmSt.mutex);
            auto& entry = warmSt.byUuid[key];
            // Never substitute loadedW/loadedH when fullW/fullH == 0: doing so clobbers
            // LLViewerFetchedTexture::mFullWidth with sub-mip dimensions and locks discard=0.
            if (fullW > 0u && fullH > 0u)
            {
                const U32 effFullW = std::max(fullW, loadedW);
                const U32 effFullH = std::max(fullH, loadedH);
                if (effFullW > entry.fullWidth) entry.fullWidth = effFullW;
                if (effFullH > entry.fullHeight) entry.fullHeight = effFullH;
            }
            if (std::max(loadedW, loadedH) >= std::max(entry.loadedWidth, entry.loadedHeight))
            {
                entry.loadedWidth = loadedW;
                entry.loadedHeight = loadedH;
                if (inferredComps != 0u)
                {
                    entry.components = inferredComps;
                }
                entry.isAlphaMask = hasAlphaMaskPixels;
            }
            else
            {
                if (entry.components == 0u && inferredComps != 0u)
                {
                    entry.components = inferredComps;
                }
                if (hasAlphaMaskPixels)
                {
                    entry.isAlphaMask = true;
                }
            }
        }
        catch (...)
        {
        }
    }

    void forgetDiskBcnWarmCommitInfo(const U8 assetUuidBytes[16]) noexcept
    {
        DiskBcnUuidKey16 key{};
        std::memcpy(key.bytes.data(), assetUuidBytes, 16u);
        auto& warmSt = warmCommitInfoState();
        std::lock_guard<std::mutex> lock(warmSt.mutex);
        warmSt.byUuid.erase(key);
    }

    bool queryDiskBcnWarmCommitInfoInternal(
        const U8 assetUuidBytes[16],
        U32* outFullW,
        U32* outFullH,
        U32* outLoadedW,
        U32* outLoadedH,
        std::uint8_t* outComponents,
        bool* outIsAlphaMask) noexcept
    {
        if (!assetUuidBytes) return false;
        DiskBcnUuidKey16 key{};
        std::memcpy(key.bytes.data(), assetUuidBytes, 16u);
        auto& warmSt = warmCommitInfoState();
        std::lock_guard<std::mutex> lock(warmSt.mutex);
        const auto it = warmSt.byUuid.find(key);
        if (it == warmSt.byUuid.end() ||
            it->second.loadedWidth == 0u ||
            it->second.loadedHeight == 0u)
        {
            return false;
        }
        if (outFullW) *outFullW = it->second.fullWidth;
        if (outFullH) *outFullH = it->second.fullHeight;
        if (outLoadedW) *outLoadedW = it->second.loadedWidth;
        if (outLoadedH) *outLoadedH = it->second.loadedHeight;
        if (outComponents) *outComponents = it->second.components;
        if (outIsAlphaMask) *outIsAlphaMask = it->second.isAlphaMask;
        return true;
    }

    bool queryWorldTexStagedMirror(U64 textureKey, WorldTexStagedMirrorInfo& outInfo) noexcept
    {
        if (textureKey == 0u || sWorldTexStagedMirrorCount.load(std::memory_order_acquire) == 0u)
        {
            return false;
        }
        auto& stagingSt = worldTexStagingState();
        std::lock_guard<std::mutex> lock(stagingSt.mutex);
        const auto it = stagingSt.stagedMirror.find(textureKey);
        if (it == stagingSt.stagedMirror.end() || !it->second.stagedOrResident)
        {
            return false;
        }
        outInfo = it->second;
        return true;
    }

    void updateWorldTexStagedMirrorOnCommit(
        U64 evictedKey,
        U64 newKey,
        U32 targetW,
        U32 targetH,
        U32 srcExtent,
        DXGI_FORMAT fmt,
        bool preserveWarmFlag,
        bool isAlphaMask,
        bool hasSemiAlpha) noexcept
    {
        const bool evictedDistinct = (evictedKey != 0u && evictedKey != newKey);
        try
        {
            auto& stagingSt = worldTexStagingState();
            std::lock_guard<std::mutex> lock(stagingSt.mutex);
            if (evictedDistinct)
            {
                stagingSt.stagedMirror.erase(evictedKey);
            }
            if (newKey != 0u)
            {
                auto& m = stagingSt.stagedMirror[newKey];
                const U32 maxTargetDim = std::max(targetW, targetH);
                const U32 effW = (srcExtent > 0u && srcExtent < maxTargetDim) ? std::min(targetW, srcExtent) : targetW;
                const U32 effH = (srcExtent > 0u && srcExtent < maxTargetDim) ? std::min(targetH, srcExtent) : targetH;
                m.maxDim = maxTargetDim;
                m.srcExtent = srcExtent;
                m.width = static_cast<U16>(std::min<U32>(effW, 65535u));
                m.height = static_cast<U16>(std::min<U32>(effH, 65535u));
                m.format = static_cast<U16>(fmt);
                m.stagedOrResident = true;
                m.isAlphaMask = isAlphaMask;
                m.hasSemiAlpha = hasSemiAlpha || isAlphaMask;
                if (!preserveWarmFlag)
                {
                    m.fromWarmCache = false;
                }
            }
            sWorldTexStagedMirrorCount.store(
                static_cast<U32>(stagingSt.stagedMirror.size()), std::memory_order_release);
        }
        catch (...)
        {
        }
        if (evictedDistinct)
        {
            invalidateDiskBcnWarmHoldForKey(evictedKey);
        }
    }

    void eraseWorldTexStagedMirrorKey(U64 evictedKey) noexcept
    {
        if (evictedKey == 0u) return;
        {
            auto& stagingSt = worldTexStagingState();
            std::lock_guard<std::mutex> lock(stagingSt.mutex);
            stagingSt.stagedMirror.erase(evictedKey);
            sWorldTexStagedMirrorCount.store(
                static_cast<U32>(stagingSt.stagedMirror.size()), std::memory_order_release);
        }
        invalidateDiskBcnWarmHoldForKey(evictedKey);
    }

    void clearWorldTexStagedMirrorAndPendingQueue() noexcept
    {
        {
            auto& stagingSt = worldTexStagingState();
            std::lock_guard<std::mutex> lock(stagingSt.mutex);
            stagingSt.pendingQueue.clear();
            stagingSt.stagedMirror.clear();
            sWorldTexStagedMirrorCount.store(0u, std::memory_order_release);
            sPendingWorldTexStagingCount.store(0u, std::memory_order_relaxed);
            sPendingWorldTexStagingBytes.store(0u, std::memory_order_relaxed);
            sDirtyWorldTexUploadCountAtomic.store(0u, std::memory_order_relaxed);
            sDirtyWorldTexUploadBytesAtomic.store(0u, std::memory_order_relaxed);
        }
        clearAllDiskBcnWarmHolds();
    }

    void refreshDirtyWorldTexBacklogAtomicsLocked(const FiredodoD3D12NativeCutoverState& st) noexcept
    {
        U32 dirtyCount = 0u;
        std::size_t dirtyBytes = 0u;
        for (std::size_t wordIdx = 0u; wordIdx < st.dirtyWorldTexSlotBits.size(); ++wordIdx)
        {
            U64 w = st.dirtyWorldTexSlotBits[wordIdx];
            while (w != 0u)
            {
                unsigned long bit = 0ul;
                _BitScanForward64(&bit, w);
                w &= (w - 1ull);
                const U32 wi = static_cast<U32>(wordIdx * 64u + bit);
                if (wi < kDirectNativeWorldTexSlotCount && st.directPresentWorldTexDirty[wi])
                {
                    ++dirtyCount;
                    dirtyBytes += st.directPresentWorldTexCpuStaging[wi].size();
                }
            }
        }
        sDirtyWorldTexUploadCountAtomic.store(dirtyCount, std::memory_order_relaxed);
        sDirtyWorldTexUploadBytesAtomic.store(dirtyBytes, std::memory_order_relaxed);
    }

    bool firedodoIsWorldTexStagingNearCapacity() noexcept
    {
        // Keep a bounded warm-read cushion (512 items / 96 MiB = ~5-10 frames of drain ahead)
        // so disk reader workers never saturate the 8192-item / 512 MiB staging ceiling,
        // never starve live network-decoded textures, and never contend heavily on sWorldTexStagingMutex.
        return sPendingWorldTexStagingCount.load(std::memory_order_relaxed) >= 512u ||
               sPendingWorldTexStagingBytes.load(std::memory_order_relaxed) >= (96ull * 1024ull * 1024ull);
    }

    bool enqueuePendingWorldTexStaging(PendingWorldTexStagingItem&& item) noexcept
    {
        const U64 textureKey = item.payload.textureKey;
        if (textureKey == 0u || item.payload.encodedBytes.empty() ||
            (!item.payload.preservesLegacyEmissiveRgb && worldTexRequiresLegacyEmissiveRgb(textureKey)))
        {
            return false;
        }
        if (item.payload.chosenFormat == DXGI_FORMAT_BC5_UNORM && !worldBc5TrialWantsNormal(textureKey))
        {
            return false;
        }

        const U32 newMaxDim = std::max(item.payload.targetW, item.payload.targetH);
        const U32 newSrcExt = item.previewOnly ? 0u : item.payload.cappedSrcExtent;
        const U32 newEffW = (newSrcExt > 0u && newSrcExt < newMaxDim)
            ? std::min(item.payload.targetW, newSrcExt)
            : item.payload.targetW;
        const U32 newEffH = (newSrcExt > 0u && newSrcExt < newMaxDim)
            ? std::min(item.payload.targetH, newSrcExt)
            : item.payload.targetH;
        const U16 newFormat16 = static_cast<U16>(item.payload.chosenFormat);
        const bool newIsBc5 = (item.payload.chosenFormat == DXGI_FORMAT_BC5_UNORM);
        const bool itemHasAlphaMask = item.payload.hasAlphaMaskPixels;
        const bool itemHasSemiAlpha =
            item.payload.hasSemiTransparentPixels ||
            item.payload.hasAlphaMaskPixels ||
            item.payload.isFullyTransparentTex ||
            item.payload.chosenFormat == DXGI_FORMAT_BC3_UNORM ||
            item.payload.chosenFormat == DXGI_FORMAT_BC3_UNORM_SRGB;
        const bool itemIsWarm = item.isWarmDiskCacheCommit;
        const U16 itemWarmFw = static_cast<U16>(std::min<U32>(item.warmFullW, 65535u));
        const U16 itemWarmFh = static_cast<U16>(std::min<U32>(item.warmFullH, 65535u));
        const std::size_t itemBytes = item.payload.encodedBytes.size();

        try
        {
            auto& stagingSt = worldTexStagingState();
            std::lock_guard<std::mutex> lock(stagingSt.mutex);
            if (!item.owner.restoreMip)
            {
                const auto itMirror = stagingSt.stagedMirror.find(textureKey);
                if (itMirror != stagingSt.stagedMirror.end() && itMirror->second.stagedOrResident)
                {
                    const bool curIsBc5 = (itMirror->second.format == static_cast<U16>(DXGI_FORMAT_BC5_UNORM));
                    if (item.previewOnly)
                    {
                        return true;
                    }
                    if (curIsBc5 == newIsBc5 &&
                        (itMirror->second.srcExtent > newSrcExt ||
                         (itemIsWarm && itMirror->second.srcExtent > 0u &&
                          itMirror->second.srcExtent >= newSrcExt &&
                          itMirror->second.maxDim >= newMaxDim)))
                    {
                        ++sWorldLowerExtentResultsSkippedTotal;
                        return true;
                    }
                }
            }

            std::size_t curQueuedBytes = sPendingWorldTexStagingBytes.load(std::memory_order_relaxed);
            bool replacedExisting = false;
            for (auto& existing : stagingSt.pendingQueue)
            {
                if (existing.payload.textureKey == textureKey &&
                    existing.owner.restoreMip == item.owner.restoreMip)
                {
                    const bool exIsBc5 = (existing.payload.chosenFormat == DXGI_FORMAT_BC5_UNORM);
                    const U32 exSrcExt = existing.previewOnly ? 0u : existing.payload.cappedSrcExtent;
                    const bool repairsEmissiveRgb = item.payload.preservesLegacyEmissiveRgb &&
                        !existing.payload.preservesLegacyEmissiveRgb;
                    if (!repairsEmissiveRgb && item.previewOnly && !existing.previewOnly)
                    {
                        return true;
                    }
                    if (!repairsEmissiveRgb && exIsBc5 == newIsBc5 && !item.owner.restoreMip &&
                        (exSrcExt > newSrcExt || (itemIsWarm && exSrcExt >= newSrcExt)))
                    {
                        return true;
                    }
                    const std::size_t oldBytes = existing.payload.encodedBytes.size();
                    curQueuedBytes = (curQueuedBytes >= oldBytes) ? (curQueuedBytes - oldBytes) : 0u;
                    curQueuedBytes += itemBytes;
                    existing = std::move(item);
                    replacedExisting = true;
                    break;
                }
            }

            if (!replacedExisting)
            {
                constexpr std::size_t kMaxPendingStagingItems = 8192u;
                constexpr std::size_t kMaxPendingStagingBytes = 512ull * 1024ull * 1024ull;
                if (stagingSt.pendingQueue.size() >= kMaxPendingStagingItems ||
                    (curQueuedBytes + itemBytes) > kMaxPendingStagingBytes)
                {
                    return false;
                }
                curQueuedBytes += itemBytes;
                if (item.owner.restoreMip || worldTexWantsBc7MaterialQuality(textureKey))
                {
                    stagingSt.pendingQueue.push_front(std::move(item));
                }
                else
                {
                    stagingSt.pendingQueue.push_back(std::move(item));
                }
            }

            auto& mirror = stagingSt.stagedMirror[textureKey];
            mirror.maxDim = newMaxDim;
            mirror.srcExtent = newSrcExt;
            mirror.width = static_cast<U16>(std::min<U32>(newEffW, 65535u));
            mirror.height = static_cast<U16>(std::min<U32>(newEffH, 65535u));
            mirror.format = newFormat16;
            mirror.stagedOrResident = true;
            mirror.isAlphaMask = itemHasAlphaMask;
            mirror.hasSemiAlpha = itemHasSemiAlpha;
            if (itemIsWarm)
            {
                mirror.fromWarmCache = true;
                if (itemWarmFw > mirror.warmFullW) mirror.warmFullW = itemWarmFw;
                if (itemWarmFh > mirror.warmFullH) mirror.warmFullH = itemWarmFh;
            }
            sWorldTexStagedMirrorCount.store(
                static_cast<U32>(stagingSt.stagedMirror.size()), std::memory_order_release);

            sPendingWorldTexStagingCount.store(
                static_cast<U32>(stagingSt.pendingQueue.size()), std::memory_order_relaxed);
            sPendingWorldTexStagingBytes.store(curQueuedBytes, std::memory_order_relaxed);
        }
        catch (...)
        {
            return false;
        }
        return true;
    }

    bool commitDirectNativeWorldTextureLocked(
        FiredodoD3D12NativeCutoverState& st,
        EncodedWorldTexturePayload& payload,
        U32& outSrvSlot,
        bool previewOnly) noexcept
    {
        const U64 textureKey = payload.textureKey;
        if (textureKey == 0u || payload.encodedBytes.empty() || gpuBcnMediaOwnsKeyLocked(st, textureKey) ||
            (!payload.preservesLegacyEmissiveRgb && worldTexRequiresLegacyEmissiveRgb(textureKey)))
        {
            return false;
        }
        // A worker may have begun encoding before a color consumer appeared.
        if (payload.chosenFormat == DXGI_FORMAT_BC5_UNORM && !worldBc5TrialWantsNormal(textureKey))
        {
            traceWorldTextureGpu(textureKey, "bc5StaleResultRejected", static_cast<S32>(payload.cappedSrcExtent), 0);
            eraseWorldTexStagedMirrorKey(textureKey);
            return false;
        }
        U32 chosenIdx = kDirectNativeWorldTexSlotCount;
        auto itExisting = st.directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(textureKey));
        if (itExisting != st.directPresentWorldTexKeyToSlotIdx.end() &&
            itExisting->second < kDirectNativeWorldTexSlotCount &&
            st.directPresentWorldTexKey[itExisting->second] == textureKey)
        {
            chosenIdx = itExisting->second;
            if (previewOnly)
            {
                // A real upload may have reached this key while the preview was encoding.
                st.directPresentWorldTexLru[chosenIdx] = ++st.directPresentWorldTexLruClock;
                st.directPresentWorldTexLastUsedFrame[chosenIdx] = static_cast<U64>(LLFrameTimer::getFrameCount());
                outSrvSlot = firedodoWorldTexPoolIdxToSrvSlot(chosenIdx);
                return true;
            }
        }
        const U64 curTexFrame = static_cast<U64>(LLFrameTimer::getFrameCount());
        if (chosenIdx >= kDirectNativeWorldTexSlotCount)
        {
            if (!st.freeWorldTexSlots.empty() || st.nextFreeWorldTexSlotHint < kDirectNativeWorldTexSlotCount)
            {
                chosenIdx = popFreeWorldTexSlotLocked(st);
                if (chosenIdx >= kDirectNativeWorldTexSlotCount)
                {
                    while (st.nextFreeWorldTexSlotHint < kDirectNativeWorldTexSlotCount &&
                           st.directPresentWorldTexKey[st.nextFreeWorldTexSlotHint] != 0u)
                    {
                        ++st.nextFreeWorldTexSlotHint;
                    }
                    if (st.nextFreeWorldTexSlotHint < kDirectNativeWorldTexSlotCount)
                    {
                        chosenIdx = st.nextFreeWorldTexSlotHint++;
                    }
                }
            }
        }
        if (chosenIdx >= kDirectNativeWorldTexSlotCount)
        {
            if (previewOnly)
            {
                eraseWorldTexStagedMirrorKey(textureKey);
                return false;
            }
            chosenIdx = selectEvictableWorldTexSlotClockLocked(
                st, curTexFrame, &st.sceneTextureKeyPacket, true, nullptr);
            if (chosenIdx >= kDirectNativeWorldTexSlotCount)
            {
                // All slots were recently drawn — never evict a live frame's texture!
                eraseWorldTexStagedMirrorKey(textureKey);
                return false;
            }
        }

        const U64 evictedKey = st.directPresentWorldTexKey[chosenIdx];
        const bool replacesBc5 = evictedKey == textureKey &&
            st.directPresentWorldTexFormat[chosenIdx] == DXGI_FORMAT_BC5_UNORM;
        if (evictedKey != textureKey)
        {
            st.directPresentWorldTexKeyAtomic[chosenIdx].store(0u, std::memory_order_release);
            if (st.hasWorldMediaSlots) st.worldMediaSlots.reset(chosenIdx);
        }
        st.directPresentWorldTexCpuStaging[chosenIdx].swap(payload.encodedBytes);
        std::vector<std::uint8_t>().swap(payload.encodedBytes);

        if (evictedKey != textureKey)
        {
            if (st.directPresentWorldTexFirstResidentMip[chosenIdx] != 0u)
                removeWorldTextureMipRestoreLocked(chosenIdx);
            bumpWorldTexSlotGenerationLocked(st, chosenIdx, evictedKey);
            st.directPresentWorldTexSubmittedExtent[chosenIdx] = 0u;
            st.directPresentWorldTexFirstResidentMip[chosenIdx] = 0u;
            st.worldTexLastSubmittedFrame[chosenIdx] = 0u;
            st.worldTexLastHudSubmittedFrame[chosenIdx] = 0u;
            st.worldTexUploadedFrame[chosenIdx] = curTexFrame;
        }
        else if (st.worldTexUploadedFrame[chosenIdx] == 0u)
        {
            st.worldTexUploadedFrame[chosenIdx] = curTexFrame;
        }
        if (evictedKey != 0u && evictedKey != textureKey)
        {
            st.directPresentWorldTexKeyToSlotIdx.erase(static_cast<std::uintptr_t>(evictedKey));
            ++st.worldSlotReplacementsTotal;
            clearWorldTexDemandTrackingSlot(st, chosenIdx);
        }
        st.directPresentWorldTexKey[chosenIdx] = textureKey;
        st.directPresentWorldTexKeyToSlotIdx[static_cast<std::uintptr_t>(textureKey)] = chosenIdx;
        markWorldTexSlotOccupiedLocked(st, chosenIdx);
        // A synthesized preview must yield even to decoded raw of the same size.
        const U32 sourceExtent = previewOnly ? 0u : payload.cappedSrcExtent;
        st.directPresentWorldTexSrcExtent[chosenIdx] = sourceExtent;
        st.directPresentWorldTexSrcExtentAtomic[chosenIdx].store(sourceExtent, std::memory_order_release);
        st.directPresentWorldTexWidth[chosenIdx] = static_cast<std::uint16_t>(payload.targetW);
        st.directPresentWorldTexHeight[chosenIdx] = static_cast<std::uint16_t>(payload.targetH);
        st.directPresentWorldTexFormat[chosenIdx] = static_cast<std::uint16_t>(payload.chosenFormat);
        st.directPresentWorldTexMipCount[chosenIdx] = static_cast<std::uint8_t>(payload.mipCount);
        if (st.directPresentWorldTexD3D12[chosenIdx] == nullptr)
        {
            st.directPresentWorldTexGpuBytes[chosenIdx] = payload.totalGpuBytes;
        }
        st.directPresentWorldTexHasAlpha[chosenIdx] = payload.hasAlphaMaskPixels;
        st.directPresentWorldTexHasAlphaAtomic[chosenIdx].store(payload.hasAlphaMaskPixels, std::memory_order_release);
        gpuMipFeedbackTable().hasSemiAlpha[chosenIdx].store(
            (payload.hasSemiTransparentPixels || payload.hasAlphaMaskPixels ||
             payload.chosenFormat == DXGI_FORMAT_BC3_UNORM ||
             payload.chosenFormat == DXGI_FORMAT_BC3_UNORM_SRGB)
                ? 1u : 0u,
            std::memory_order_release);
        st.directPresentWorldTexIsFullyTransparentAtomic[chosenIdx].store(payload.isFullyTransparentTex, std::memory_order_release);
        st.directPresentWorldTexLru[chosenIdx] = ++st.directPresentWorldTexLruClock;
        st.directPresentWorldTexLastUsedFrame[chosenIdx] = curTexFrame;
        markWorldTexSlotDirtyLocked(st, chosenIdx);
        st.directPresentWorldTexKeyAtomic[chosenIdx].store(textureKey, std::memory_order_release);
        st.worldTexCommitSerialAtomic.fetch_add(1u, std::memory_order_release);
        recordWorldTexDirtyResidencySlot(chosenIdx);
        bumpWorldTexResidencyMutationEpoch();
        const bool commitHasSemiAlpha =
            payload.hasSemiTransparentPixels ||
            payload.hasAlphaMaskPixels ||
            payload.isFullyTransparentTex ||
            payload.chosenFormat == DXGI_FORMAT_BC3_UNORM ||
            payload.chosenFormat == DXGI_FORMAT_BC3_UNORM_SRGB;
        updateWorldTexStagedMirrorOnCommit(
            evictedKey, textureKey, payload.targetW, payload.targetH, sourceExtent, payload.chosenFormat, true, payload.hasAlphaMaskPixels, commitHasSemiAlpha);
        outSrvSlot = firedodoWorldTexPoolIdxToSrvSlot(chosenIdx);
        traceWorldTextureGpu(textureKey, "encodedStaged", static_cast<S32>(payload.cappedSrcExtent),
            static_cast<S32>(outSrvSlot));
        if (payload.chosenFormat == DXGI_FORMAT_BC5_UNORM || replacesBc5)
        {
            traceWorldTextureGpu(textureKey, payload.chosenFormat == DXGI_FORMAT_BC5_UNORM ? "bc5Staged" : "bc5FullChannelsStaged",
                static_cast<S32>(payload.cappedSrcExtent), static_cast<S32>(outSrvSlot));
        }
        return true;
    }


    struct WorldTexAssetMetaState
    {
        std::mutex mutex;
        std::unordered_map<U64, TaggedWorldTexAssetMeta> byKey;
    };

    static WorldTexAssetMetaState& worldTexAssetMetaState() noexcept
    {
        // Intentionally heap-allocated so late LLViewerFetchedTexture::~LLViewerFetchedTexture()
        // -> destroyRawImage() -> storeWorldTexAssetMeta() during CRT execute_onexit_table never
        // dereferences an already-destroyed static unordered_map / mutex.
        static WorldTexAssetMetaState* const sState = new WorldTexAssetMetaState();
        return *sState;
    }

    void storeWorldTexAssetMeta(
        U64 textureKey,
        const U8 assetUuidBytes[16],
        U16 fullWidth,
        U16 fullHeight,
        bool isImmutableGridAsset) noexcept
    {
        if (textureKey == 0u) return;
        try
        {
            auto& metaSt = worldTexAssetMetaState();
            std::lock_guard<std::mutex> lock(metaSt.mutex);
            if (!isImmutableGridAsset || isZeroAssetUuid16(assetUuidBytes))
            {
                if (!isImmutableGridAsset &&
                    !isZeroAssetUuid16(assetUuidBytes) &&
                    fullWidth == 0u &&
                    fullHeight == 0u)
                {
                    if (metaSt.byKey.size() > 32768u)
                    {
                        metaSt.byKey.clear();
                    }
                    TaggedWorldTexAssetMeta previewMeta{};
                    std::memcpy(previewMeta.assetUuid.data(), assetUuidBytes, 16u);
                    previewMeta.isCoarsePreview = true;
                    metaSt.byKey[textureKey] = previewMeta;
                    return;
                }
                metaSt.byKey.erase(textureKey);
                return;
            }
            if (metaSt.byKey.size() > 32768u)
            {
                metaSt.byKey.clear();
            }
            TaggedWorldTexAssetMeta meta{};
            std::memcpy(meta.assetUuid.data(), assetUuidBytes, 16u);
            meta.fullWidth = fullWidth;
            meta.fullHeight = fullHeight;
            meta.isImmutable = true;
            metaSt.byKey[textureKey] = meta;
        }
        catch (...)
        {
        }
    }

    bool lookupWorldTexAssetMeta(U64 textureKey, TaggedWorldTexAssetMeta& outMeta) noexcept
    {
        if (textureKey == 0u) return false;
        auto& metaSt = worldTexAssetMetaState();
        std::lock_guard<std::mutex> lock(metaSt.mutex);
        const auto it = metaSt.byKey.find(textureKey);
        if (it == metaSt.byKey.end() || !it->second.isImmutable)
        {
            return false;
        }
        outMeta = it->second;
        return true;
    }

    bool isWorldTexTaggedCoarsePreview(U64 textureKey, U32 width, U32 height) noexcept
    {
        const U32 maxDim = std::max(width, height);
        if (textureKey == 0u || maxDim == 0u || maxDim > 64u)
        {
            return false;
        }
        auto& metaSt = worldTexAssetMetaState();
        std::lock_guard<std::mutex> lock(metaSt.mutex);
        // The texture says what is a stand-in (LLViewerFetchedTexture::destroyRawImage). The size does not: 64 x 64 of a
        // 512 texture is all that a face far away needs.
        const auto it = metaSt.byKey.find(textureKey);
        return it != metaSt.byKey.end() && it->second.isCoarsePreview;
    }

    bool queryDiskBcnWarmCommitInfoWithResidencyInternal(
        const U8 assetUuidBytes[16],
        U64 textureKey,
        U32* outFullW,
        U32* outFullH,
        U32* outLoadedW,
        U32* outLoadedH,
        std::uint8_t* outComponents,
        bool* outIsAlphaMask) noexcept
    {
        if (isZeroAssetUuid16(assetUuidBytes)) return false;
        if (textureKey == 0u)
        {
            return queryDiskBcnWarmCommitInfoInternal(
                assetUuidBytes, outFullW, outFullH, outLoadedW, outLoadedH, outComponents, outIsAlphaMask);
        }

        U32 resWidth = 0u;
        U32 resHeight = 0u;
        U32 resSrcExtent = 0u;
        U16 resFormat = 0u;
        U32 mirrorWarmFw = 0u;
        U32 mirrorWarmFh = 0u;
        bool isResidentOrStaged = false;
        bool resIsAlphaMask = false;
        bool resHasSemiAlpha = false;
        bool hasResAlphaMaskState = false;

        WorldTexStagedMirrorInfo mirrorInfo{};
        if (queryWorldTexStagedMirror(textureKey, mirrorInfo) && mirrorInfo.stagedOrResident)
        {
            resSrcExtent = mirrorInfo.srcExtent;
            resWidth = mirrorInfo.width ? static_cast<U32>(mirrorInfo.width) : mirrorInfo.maxDim;
            resHeight = mirrorInfo.height ? static_cast<U32>(mirrorInfo.height) : mirrorInfo.maxDim;
            resFormat = mirrorInfo.format;
            mirrorWarmFw = mirrorInfo.warmFullW;
            mirrorWarmFh = mirrorInfo.warmFullH;
            resIsAlphaMask = mirrorInfo.isAlphaMask;
            resHasSemiAlpha = mirrorInfo.hasSemiAlpha || mirrorInfo.isAlphaMask;
            hasResAlphaMaskState = true;
            isResidentOrStaged = (resSrcExtent > 0u && resWidth > 0u && resHeight > 0u);
        }
        else
        {
            auto& st = nativeCutoverState();
            std::unique_lock<std::mutex> tryLock(st.mutex, std::try_to_lock);
            if (tryLock.owns_lock())
            {
                const auto it = st.directPresentWorldTexKeyToSlotIdx.find(
                    static_cast<std::uintptr_t>(textureKey));
                if (it != st.directPresentWorldTexKeyToSlotIdx.end())
                {
                    const U32 wi = it->second;
                    if (wi < kDirectNativeWorldTexSlotCount &&
                        st.directPresentWorldTexKey[wi] == textureKey)
                    {
                        resSrcExtent = st.directPresentWorldTexSrcExtent[wi];
                        const U32 tw = st.directPresentWorldTexWidth[wi];
                        const U32 th = st.directPresentWorldTexHeight[wi];
                        const U32 maxTw = std::max(tw, th);
                        resWidth = (resSrcExtent > 0u && resSrcExtent < maxTw) ? std::min(tw, resSrcExtent) : tw;
                        resHeight = (resSrcExtent > 0u && resSrcExtent < maxTw) ? std::min(th, resSrcExtent) : th;
                        resFormat = st.directPresentWorldTexFormat[wi];
                        resIsAlphaMask = st.directPresentWorldTexHasAlpha[wi];
                        resHasSemiAlpha =
                            (gpuMipFeedbackTable().hasSemiAlpha[wi].load(std::memory_order_acquire) != 0u) ||
                            resIsAlphaMask ||
                            st.directPresentWorldTexIsFullyTransparentAtomic[wi].load(std::memory_order_acquire);
                        hasResAlphaMaskState = true;
                        isResidentOrStaged = (resSrcExtent > 0u && resWidth > 0u && resHeight > 0u);
                    }
                }
            }
        }

        if (!isResidentOrStaged)
        {
            return false;
        }
        if (resFormat == static_cast<U16>(DXGI_FORMAT_BC5_UNORM) && !worldBc5TrialWantsNormal(textureKey))
        {
            return false;
        }

        U32 warmFullW = 0u;
        U32 warmFullH = 0u;
        std::uint8_t warmComps = inferComponentsFromDxgiFormat(
            static_cast<U32>(resFormat), resHasSemiAlpha || resIsAlphaMask);
        {
            DiskBcnUuidKey16 ukey{};
            std::memcpy(ukey.bytes.data(), assetUuidBytes, 16u);
            auto& warmSt = warmCommitInfoState();
            std::lock_guard<std::mutex> lock(warmSt.mutex);
            const auto it = warmSt.byUuid.find(ukey);
            if (it != warmSt.byUuid.end() &&
                it->second.loadedWidth > 0u &&
                it->second.loadedHeight > 0u)
            {
                warmFullW = it->second.fullWidth;
                warmFullH = it->second.fullHeight;
                if (warmComps == 0u && resFormat != static_cast<U16>(DXGI_FORMAT_BC5_UNORM))
                {
                    warmComps = it->second.components;
                }
                if (!hasResAlphaMaskState || it->second.isAlphaMask)
                {
                    resIsAlphaMask = resIsAlphaMask || it->second.isAlphaMask;
                }
            }
        }
        if ((warmFullW == 0u || warmFullH == 0u) && mirrorWarmFw > 0u && mirrorWarmFh > 0u)
        {
            warmFullW = mirrorWarmFw;
            warmFullH = mirrorWarmFh;
        }
        if (warmFullW == 0u || warmFullH == 0u)
        {
            TaggedWorldTexAssetMeta meta{};
            if (lookupWorldTexAssetMeta(textureKey, meta) && meta.fullWidth > 0u && meta.fullHeight > 0u)
            {
                warmFullW = meta.fullWidth;
                warmFullH = meta.fullHeight;
            }
        }

        if (outFullW) *outFullW = warmFullW;
        if (outFullH) *outFullH = warmFullH;
        if (outLoadedW) *outLoadedW = resWidth;
        if (outLoadedH) *outLoadedH = resHeight;
        if (outComponents) *outComponents = warmComps;
        if (outIsAlphaMask) *outIsAlphaMask = resIsAlphaMask;
        return true;
    }

    static void invalidateDiskBcnWarmHoldForKey(U64 textureKey) noexcept
    {
        if (textureKey == 0u) return;
        FiredodoD3D12DiskBcnCache::instance().invalidateWarmHold(textureKey);
    }

    static void clearAllDiskBcnWarmHolds() noexcept
    {
        FiredodoD3D12DiskBcnCache::instance().clearRuntimeHolds();
    }

    void drainPendingWorldTexStagingLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 maxItems,
        U64 maxBytes,
        double maxWallMs,
        bool callerHoldsRegistryLock) noexcept
    {
        if (sPendingWorldTexStagingCount.load(std::memory_order_relaxed) == 0u || maxItems == 0u)
        {
            return;
        }
        if (maxItems != UINT32_MAX || maxBytes != UINT64_MAX)
        {
            const auto room = []() noexcept {
                return firedodo_d3d12_texture_flow::roomInSlots(
                    sDirtyWorldTexUploadBytesAtomic.load(std::memory_order_relaxed));
            };
            U64 left = room();
            if (left == 0u)
            {
                // Counted when somebody last looked. A slot can have been emptied since then without an upload.
                std::optional<WorldTexRegistryLockGuard> regLock;
                if (!callerHoldsRegistryLock) regLock.emplace(st);
                refreshDirtyWorldTexBacklogAtomicsLocked(st);
                left = room();
                if (left == 0u) return;
            }
            maxBytes = std::min(maxBytes, left);
        }
        const auto tDrainStart = (maxWallMs > 0.0)
            ? std::chrono::steady_clock::now()
            : std::chrono::steady_clock::time_point{};
        std::deque<PendingWorldTexStagingItem> localBatch;
        {
            auto& stagingSt = worldTexStagingState();
            std::lock_guard<std::mutex> lock(stagingSt.mutex);
            if (stagingSt.pendingQueue.empty())
            {
                sPendingWorldTexStagingCount.store(0u, std::memory_order_relaxed);
                sPendingWorldTexStagingBytes.store(0u, std::memory_order_relaxed);
                return;
            }
            if (maxItems == UINT32_MAX && maxBytes == UINT64_MAX)
            {
                localBatch.swap(stagingSt.pendingQueue);
                sPendingWorldTexStagingCount.store(0u, std::memory_order_relaxed);
                sPendingWorldTexStagingBytes.store(0u, std::memory_order_relaxed);
            }
            else
            {
                U32 poppedCount = 0u;
                U64 poppedBytes = 0u;
                while (!stagingSt.pendingQueue.empty() && poppedCount < maxItems)
                {
                    const U64 itemBytes = stagingSt.pendingQueue.front().payload.encodedBytes.size();
                    if (poppedCount > 0u && poppedBytes + itemBytes > maxBytes)
                    {
                        break;
                    }
                    poppedBytes += itemBytes;
                    ++poppedCount;
                    localBatch.push_back(std::move(stagingSt.pendingQueue.front()));
                    stagingSt.pendingQueue.pop_front();
                }
                const std::size_t prevBytes = sPendingWorldTexStagingBytes.load(std::memory_order_relaxed);
                sPendingWorldTexStagingBytes.store(
                    (prevBytes >= poppedBytes) ? (prevBytes - static_cast<std::size_t>(poppedBytes)) : 0u,
                    std::memory_order_relaxed);
                sPendingWorldTexStagingCount.store(
                    static_cast<U32>(stagingSt.pendingQueue.size()),
                    std::memory_order_relaxed);
            }
        }

        const U64 curEpoch = sAsyncWorldTexGlobalEpoch.load(std::memory_order_acquire);
        std::size_t idx = 0u;
        for (; idx < localBatch.size(); ++idx)
        {
            if (maxWallMs > 0.0 && idx > 0u &&
                std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - tDrainStart).count() >= maxWallMs)
            {
                break;
            }
            auto& item = localBatch[idx];
            const U64 textureKey = item.payload.textureKey;
            if (textureKey == 0u || item.payload.encodedBytes.empty())
            {
                continue;
            }
            std::optional<WorldTexRegistryLockGuard> itemRegLock;
            if (!callerHoldsRegistryLock)
            {
                itemRegLock.emplace(st);
            }
            if (item.enqueueEpoch != 0u && item.enqueueEpoch != curEpoch)
            {
                if (item.owner.restoreMip)
                {
                    endWorldTextureMipRestoreEncodeLocked(item.owner);
                }
                eraseWorldTexStagedMirrorKey(textureKey);
                continue;
            }
            if (item.owner.restoreMip)
            {
                endWorldTextureMipRestoreEncodeLocked(item.owner);
            }
            if (skipStaleWorldTextureOwnerLocked(st, textureKey, item.owner))
            {
                if (st.directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(textureKey)) ==
                    st.directPresentWorldTexKeyToSlotIdx.end())
                {
                    eraseWorldTexStagedMirrorKey(textureKey);
                }
                else if (item.isWarmDiskCacheCommit)
                {
                    invalidateDiskBcnWarmHoldForKey(textureKey);
                }
                continue;
            }
            if (!item.owner.restoreMip && skipLowerExtentWorldTextureResultLocked(st, item.payload))
            {
                if (item.isWarmDiskCacheCommit)
                {
                    invalidateDiskBcnWarmHoldForKey(textureKey);
                }
                continue;
            }
            U32 outSrvSlot = 0u;
            const U32 cappedExt = item.payload.cappedSrcExtent;
            const U32 committedW = item.payload.targetW;
            const U32 committedH = item.payload.targetH;
            if (commitDirectNativeWorldTextureLocked(st, item.payload, outSrvSlot, item.previewOnly))
            {
                if (item.isWarmDiskCacheCommit)
                {
                    recordDiskBcnWarmCommitInfo(
                        item.warmAssetUuid.data(),
                        item.warmFullW,
                        item.warmFullH,
                        committedW,
                        committedH,
                        static_cast<U32>(item.payload.chosenFormat),
                        item.payload.hasAlphaMaskPixels,
                        item.payload.hasSemiTransparentPixels ||
                        item.payload.hasAlphaMaskPixels ||
                        item.payload.isFullyTransparentTex);
                    FiredodoD3D12DiskBcnCache::instance().satisfyWarmHoldOnCommit(
                        textureKey, item.warmFullW, item.warmFullH, committedW, committedH);
                    traceWorldTextureGpu(textureKey, "bcnDiskCacheWarmStaged",
                        static_cast<S32>(cappedExt), static_cast<S32>(outSrvSlot));
                }
            }
            else if (item.isWarmDiskCacheCommit)
            {
                invalidateDiskBcnWarmHoldForKey(textureKey);
            }
        }
        if (idx < localBatch.size())
        {
            auto& stagingSt = worldTexStagingState();
            std::lock_guard<std::mutex> lock(stagingSt.mutex);
            std::size_t restoredBytes = 0u;
            for (std::size_t ri = localBatch.size(); ri > idx; --ri)
            {
                restoredBytes += localBatch[ri - 1u].payload.encodedBytes.size();
                stagingSt.pendingQueue.push_front(std::move(localBatch[ri - 1u]));
            }
            sPendingWorldTexStagingBytes.fetch_add(restoredBytes, std::memory_order_relaxed);
            sPendingWorldTexStagingCount.store(
                static_cast<U32>(stagingSt.pendingQueue.size()),
                std::memory_order_relaxed);
        }
        if (callerHoldsRegistryLock)
        {
            refreshDirtyWorldTexBacklogAtomicsLocked(st);
        }
        else
        {
            WorldTexRegistryLockGuard regLock(st);
            refreshDirtyWorldTexBacklogAtomicsLocked(st);
        }
    }

    static bool prepareWorldMediaBgra(U64 key, U32 width, U32 height, U32 sourcePitch,
        std::span<const U8> source, EncodedWorldTexturePayload& destination) noexcept
    {
        constexpr U32 maxMediaExtent = 1024u;
        if (!key || !width || !height || width > maxMediaExtent || height > maxMediaExtent ||
            sourcePitch < width * 4u || source.size() < static_cast<U64>(height - 1u) * sourcePitch + width * 4u)
            return false;

        const auto layout = computeD3D12WorldTexUploadLayout(width, height, DXGI_FORMAT_R8G8B8A8_UNORM, 1u);
        EncodedWorldTexturePayload result;
        result.textureKey = key;
        result.cappedSrcExtent = std::max(width, height);
        result.targetW = width;
        result.targetH = height;
        result.chosenFormat = layout.format;
        result.totalGpuBytes = layout.totalGpuBytes;
        try { result.encodedBytes.resize(layout.totalUploadBytes); }
        catch (const std::bad_alloc&) { return false; }

        // World UVs already address the bottom-up GL source row order. CEF used an opaque GL_RGB backing.
        for (U32 y = 0; y < height; ++y)
        {
            const auto* input = source.data() + static_cast<std::size_t>(y) * sourcePitch;
            auto* row = result.encodedBytes.data() + static_cast<std::size_t>(y) * layout.mips[0].rowPitch;
            for (U32 x = 0; x < width; ++x)
            {
                const U32 i = x * 4u;
                row[i] = input[i + 2u];
                row[i + 1u] = input[i + 1u];
                row[i + 2u] = input[i];
                row[i + 3u] = 255u;
            }
        }
        destination = std::move(result);
        return true;
    }

    bool worldMediaOwnsSlot(const FiredodoD3D12NativeCutoverState& st, U32 wi) noexcept
    {
        const auto& media = st.worldMedia;
        return wi < kDirectNativeWorldTexSlotCount && wi == media.slot && media.key != 0u &&
            st.directPresentWorldTexKey[wi] == media.key &&
            st.directPresentWorldTexSlotGeneration[wi] == media.generation;
    }

    void clearWorldMediaLocked(FiredodoD3D12NativeCutoverState& st) noexcept
    {
        const U32 wi = st.worldMedia.slot;
        if (worldMediaOwnsSlot(st, wi))
        {
            clearWorldTexSlotDirtyLocked(st, wi);
            std::vector<U8>().swap(st.directPresentWorldTexCpuStaging[wi]);
            recordWorldTexDirtyResidencySlot(wi);
        }
        st.worldMedia = {};
        bumpWorldTexResidencyMutationEpoch();
    }

    bool stageWorldMediaFrame(U64 owner, U32 epoch, U32 revision, U32 width, U32 height,
        std::span<const U8> bgra, U32& srvSlot, U64& bindingKey) noexcept
    {
        if (!owner || !epoch || !revision || !width || !height || width > 1024u || height > 1024u ||
            bgra.size() != static_cast<std::size_t>(width) * height * 4u) return false;
        auto& st = nativeCutoverState();
        WorldTexRegistryLockGuard lock(st);
        if (st.directPresentSubmissionUnfenced) return false;
        auto& media = st.worldMedia;
        if (media.owner == owner && epoch < media.epoch) return false;
        if (media.owner != owner || media.epoch != epoch)
        {
            clearWorldMediaLocked(st);
            media.owner = owner;
            media.epoch = epoch;
            media.key = firedodo_native::ViewerTextureInbox::allocateResourceToken();
        }

        if (revision < media.stagedRevision) return false;
        const bool ownsSlot = worldMediaOwnsSlot(st, media.slot);
        if (!ownsSlot || revision > media.stagedRevision)
        {
            EncodedWorldTexturePayload payload;
            U32 stagedSlot = 0u;
            if (prepareWorldMediaBgra(media.key, width, height, width * 4u, bgra, payload) &&
                commitDirectNativeWorldTextureLocked(st, payload, stagedSlot))
            {
                if (!ownsSlot)
                {
                    media.submittedRevision = 0u;
                    media.drawnRevision = 0u;
                    media.drawnFence = 0u;
                }
                media.slot = firedodoWorldTexSrvSlotToPoolIdx(stagedSlot);
                media.generation = st.directPresentWorldTexSlotGeneration[media.slot];
                media.stagedRevision = revision;
                st.worldMediaSlots.set(media.slot);
                st.hasWorldMediaSlots = true;
                recordWorldTexDirtyResidencySlot(media.slot);
                bumpWorldTexResidencyMutationEpoch();
            }
        }
        if (!worldMediaOwnsSlot(st, media.slot)) return false;
        st.directPresentWorldTexLastUsedFrame[media.slot] = LLFrameTimer::getFrameCount();
        srvSlot = firedodoWorldTexPoolIdxToSrvSlot(media.slot);
        bindingKey = media.key;
        return true;
    }

    static U32 worldMediaDrawnRevision(const FiredodoD3D12NativeCutoverState& st, U32 boundSrv,
        bool uploadedInList) noexcept
    {
        const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(boundSrv);
        return worldMediaOwnsSlot(st, wi)
            ? (uploadedInList ? st.worldMedia.stagedRevision : st.worldMedia.submittedRevision) : 0u;
    }

    void publishWorldMediaSubmissionLocked(FiredodoD3D12NativeCutoverState& st,
        bool uploaded, U32 drawnRevision, U64 fence) noexcept
    {
        auto& media = st.worldMedia;
        if (!worldMediaOwnsSlot(st, media.slot)) return;
        if (uploaded) media.submittedRevision = media.stagedRevision;
        if (drawnRevision != 0u && drawnRevision == media.submittedRevision && drawnRevision > media.drawnRevision)
        {
            const bool first = media.drawnRevision == 0u;
            media.drawnRevision = drawnRevision;
            media.drawnFence = fence;
            if (first)
                LL_INFOS("Firedodo") << "D3D12WorldMediaFrame epoch=" << media.epoch << " revision=" << drawnRevision
                    << " nativeDraw=1 slot=" << firedodoWorldTexPoolIdxToSrvSlot(media.slot) << " fence=" << fence << LL_ENDL;
        }
    }

    bool stageDirectNativeWorldTextureLocked(
        FiredodoD3D12NativeCutoverState& st,
        U64 textureKey,
        U32 srcWidth,
        U32 srcHeight,
        const std::uint8_t* srcRgbaPixels,
        U32& outSrvSlot,
        bool flipY,
        U32 srcComponents,
        bool isAlphaOnlyFormat) noexcept
    {
        EncodedWorldTexturePayload payload;
        if (!encodeDirectNativeWorldTexturePayload(
                textureKey,
                srcWidth,
                srcHeight,
                srcRgbaPixels,
                flipY,
                srcComponents,
                isAlphaOnlyFormat,
                payload))
        {
            return false;
        }
        return commitDirectNativeWorldTextureLocked(st, payload, outSrvSlot);
    }
} // namespace firedodo_d3d12_cutover
