// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_slice_cache.cpp
 * @brief SceneGBufferRecorder slice-cache management, arena maintenance, dyn-pack flush, skinning helpers, and object replay (M4g).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_scene_gbuffer_recorder_internal.h"
#ifndef FIREDODO_SWAP_RIGGED_BIND_VERTEX64_DEFINED
#define FIREDODO_SWAP_RIGGED_BIND_VERTEX64_DEFINED
#endif
#include "firedodo_d3d12_nextgen_state_internal.h"
#include "firedodo_d3d12_avatar_impostor_policy_internal.h"
#include "firedodo_d3d12_avatar_generated_lod_internal.h"
#include "firedodo_d3d12_hybrid_impostor_policy_internal.h"
#include "firedodo_d3d12_animated_avatar_proxy_manager.h"
#include "firedodo_d3d12_rigged_async_pack_internal.h"
#include "firedodo_d3d12_buffer_factory_internal.h"
#include "firedodo_d3d12_shadow_opt_internal.h"
#include "firedodo_d3d12_cpu_c6_opt_internal.h"
#include "firedodo_d3d12_compact_rigged_vb_internal.h"
#include "firedodo_d3d12_dxr_arena_moves_internal.h"
#include "firedodo_d3d12_reserved_compact_internal.h"
#include "firedodo_d3d12_residency_guard_internal.h"
#include "firedodo_render_bridge.h"
#include "llvoavatarself.h"

extern bool firedodoRenderPacketsAreDrained() noexcept;

namespace firedodo_d3d12_scene
{
    bool hasActiveStagedFirstBake(U64 uuidLo, U64 uuidHi, U32 frameNum) noexcept;

    namespace
    {
        struct ColdBindUploads
        {
            U32 frame{};
            bool reserve{};
            U32 vertices{};
            U64 bytes{};

            bool fitsRemoteUpload(U32 frameNum, U64 nextVerts, U64 nextBytes) const noexcept
            {
                if (frame != frameNum || !reserve) return true;
                const U32 remainingVerts = kMaxBakeBurstBindUploadVertsPerFrame -
                    std::min(vertices, kMaxBakeBurstBindUploadVertsPerFrame);
                const U64 remainingBytes = kMaxBakeBurstBindUploadBytesPerFrame -
                    std::min(bytes, kMaxBakeBurstBindUploadBytesPerFrame);
                return nextVerts <= kMaxRiggedBindUploadVertsPerFrame - remainingVerts &&
                       nextBytes <= kMaxRiggedBindUploadBytesPerFrame - remainingBytes;
            }

            bool fitsColdUpload(U32 currentVerts, U64 currentBytes, U32 wantVerts, U64 wantBytes) const noexcept
            {
                if (U64(currentVerts) + wantVerts > kMaxRiggedBindUploadVertsPerFrame ||
                    currentBytes + wantBytes > kMaxRiggedBindUploadBytesPerFrame) return false;
                // A fresh share can fit one indivisible slice larger than the normal share.
                return vertices == 0u || (U64(vertices) + wantVerts <= kMaxBakeBurstBindUploadVertsPerFrame &&
                                          bytes + wantBytes <= kMaxBakeBurstBindUploadBytesPerFrame);
            }
            void charge(U32 count, U64 size) noexcept
            {
                vertices += count;
                bytes += size;
            }
        };
        thread_local ColdBindUploads sColdBindUploads;
    }

    static void reportColdBindWait(U32 frame, U32 owner, U32 currentVerts, U64 currentBytes,
                                   U32 wantVerts, U64 wantBytes)
    {
        const bool atFrameLimit = U64(currentVerts) + wantVerts > kMaxRiggedBindUploadVertsPerFrame ||
            currentBytes + wantBytes > kMaxRiggedBindUploadBytesPerFrame;
        static thread_local std::array<U32, 2> lastReport{};
        auto& last = lastReport[atFrameLimit ? 1u : 0u];
        if (last != 0u && frame - last < 60u) return;
        last = frame;
        LL_INFOS("Firedodo") << "D3D12ColdBindWait frame=" << frame << " outfit=" << owner
            << " limit=" << (atFrameLimit ? "frame" : "cold-share") << " reserved=" << sColdBindUploads.reserve
            << " stagedVerts=" << currentVerts << " stagedBytes=" << currentBytes
            << " coldVerts=" << sColdBindUploads.vertices << " coldBytes=" << sColdBindUploads.bytes
            << " requestedVerts=" << wantVerts << " requestedBytes=" << wantBytes << LL_ENDL;
    }

    void noteColdBakeUploadDemand(U32 frame, bool pending) noexcept
    {
        // Leave alternate frames available to indivisible remote commit batches. Self
        // keeps its priority in either frame. An admission query never spends the share.
        sColdBindUploads = {frame, pending && (frame & 1u) == 0u};
    }

    // Round 37: test hooks for the arena pressure fixture (rigged_helpers_internal.h).
    U32 riggedArenaCapDivisor() noexcept
    {
        static const U32 sDivisor = []() noexcept -> U32 {
            const char* raw = std::getenv("FIREDODO_D3D12_RIGGED_ARENA_CAP_DIVISOR");
            if (!raw || !*raw) return 1u;
            const unsigned long parsed = std::strtoul(raw, nullptr, 10);
            return (parsed >= 2ul && parsed <= 1000ul) ? static_cast<U32>(parsed) : 1u;
        }();
        return sDivisor;
    }

    namespace
    {
        bool riggedArenaHighVramCapActive() noexcept
        {
            if (riggedArenaCapDivisor() > 1u)
            {
                return false;
            }
            // Paket C: Monotonically latch once dedicated VRAM is known (>= 11.5 GiB => 12 GB+ GPUs)
            // so the arena ceiling never shrinks mid-session below already-resident vertices.
            static std::atomic<std::uint8_t> sMode{0u}; // 0=unknown, 1=base(10M), 2=high(16M)
            const std::uint8_t cur = sMode.load(std::memory_order_acquire);
            if (cur != 0u)
            {
                return cur == 2u;
            }
            const FiredodoRenderBridge* bridge = FiredodoRenderBridge::getExistingInstance();
            const U64 dedicatedBytes = bridge ? bridge->getDedicatedVRAMBytes() : 0u;
            if (dedicatedBytes == 0u)
            {
                return false;
            }
            constexpr U64 kHighVramThresholdBytes = 11776ull * 1024ull * 1024ull; // 11.5 GiB (12 GB+ GPUs)
            const std::uint8_t next = (dedicatedBytes >= kHighVramThresholdBytes) ? 2u : 1u;
            std::uint8_t expected = 0u;
            (void)sMode.compare_exchange_strong(expected, next, std::memory_order_acq_rel);
            return sMode.load(std::memory_order_acquire) == 2u;
        }
    } // namespace

    U32 riggedArenaEffectiveVertCap() noexcept
    {
        return riggedArenaHighVramCapActive() ? 16000000u : kMaxRiggedBindArenaVerts;
    }

    U32 riggedArenaEffectiveIndexCap() noexcept
    {
        return riggedArenaHighVramCapActive() ? 76000000u : kMaxRiggedBindArenaIndices;
    }

    U32 riggedArenaEffectiveSkinnedCap() noexcept
    {
        return riggedArenaHighVramCapActive() ? 16000000u : kMaxGpuSkinnedOutputVerts;
    }

    // Round 38: the caps for the arena buffer sizes in firedodo_d3d12_arenas.cpp.
    void riggedArenaMaxCounts(U32& bindVerts, U32& bindIndices, U32& skinnedVerts) noexcept
    {
        bindVerts = riggedArenaEffectiveVertCap();
        bindIndices = riggedArenaEffectiveIndexCap();
        skinnedVerts = riggedArenaEffectiveSkinnedCap();
    }

    namespace
    {
        // Round 37: FIREDODO_D3D12_FORCE_GEOMETRY_HEADROOM_MB=<MB> (0-65536, tests only) treats the
        // local VRAM budget as tight with that much headroom left. UINT64_MAX = not forced.
        U64 forcedGeometryHeadroomBytes() noexcept
        {
            static const U64 sForced = []() noexcept -> U64 {
                const char* raw = std::getenv("FIREDODO_D3D12_FORCE_GEOMETRY_HEADROOM_MB");
                if (!raw || !*raw) return ~0ull;
                char* end = nullptr;
                const unsigned long parsed = std::strtoul(raw, &end, 10);
                return (end != raw && parsed <= 65536ul) ? static_cast<U64>(parsed) * 1024ull * 1024ull : ~0ull;
            }();
            return sForced;
        }

        // Round 37: FIREDODO_D3D12_FORCE_RIGGED_BIND_COPY_FRAME=<frame> (1-100000, tests only) makes one
        // optional bind copy due from that frame on, whatever the fragmentation, the camera, the
        // 300-frame interval and the dead minimum, so a short fixture runs the copy under its VRAM
        // rule. 0 = not forced.
        U32 forcedRiggedBindCopyFrame() noexcept
        {
            static const U32 sFrame = []() noexcept -> U32 {
                const char* raw = std::getenv("FIREDODO_D3D12_FORCE_RIGGED_BIND_COPY_FRAME");
                if (!raw || !*raw) return 0u;
                const unsigned long parsed = std::strtoul(raw, nullptr, 10);
                return parsed <= 100000ul ? static_cast<U32>(parsed) : 0u;
            }();
            return sFrame;
        }
        static thread_local bool sForcedRiggedBindCopyTried = false;

        // Round 39: FIREDODO_D3D12_FORCE_RIGGED_BIND_COPY_EVERY=<frames> (1-100000, tests only, with the
        // frame above) forces the copy again that many frames after each forced copy, so a short
        // fixture copies into the buffers the previous copy left (buffer factory spares). 0 = once.
        U32 forcedRiggedBindCopyEveryFrames() noexcept
        {
            static const U32 sEvery = []() noexcept -> U32 {
                const char* raw = std::getenv("FIREDODO_D3D12_FORCE_RIGGED_BIND_COPY_EVERY");
                if (!raw || !*raw) return 0u;
                const unsigned long parsed = std::strtoul(raw, nullptr, 10);
                return parsed <= 100000ul ? static_cast<U32>(parsed) : 0u;
            }();
            return sEvery;
        }
        static thread_local U32 sForcedRiggedBindCopyNextFrame = 0u;

        // Round 37: setting FiredodoRiggedBindCopyUnderPressure (on by default), or
        // FIREDODO_D3D12_RIGGED_BIND_COPY_UNDER_PRESSURE=0 at start: whether the optional bind copy may
        // run while the VRAM budget is tight. Off is the rule before Round 37, for a comparison in the
        // club: every copy blocks the scene for 20-80 ms and resets the skinned output.
        bool riggedBindCopyUnderPressureEnabled() noexcept
        {
            static const bool sOffFromEnvironment = []() noexcept {
                const char* value = std::getenv("FIREDODO_D3D12_RIGGED_BIND_COPY_UNDER_PRESSURE");
                return value && value[0] == '0' && value[1] == '\0';
            }();
            if (sOffFromEnvironment)
            {
                return false;
            }
            try
            {
                static LLCachedControl<bool> sSetting(gSavedSettings, "FiredodoRiggedBindCopyUnderPressure", true);
                return sSetting();
            }
            catch (...)
            {
                return true;
            }
        }
    }

    void invalidateHeldAvatarOutputs();
    extern void firedodoStep2bFastReplayClearReverseIndex() noexcept;
    extern void firedodoStep2bFastReplayRebuildReverseIndex(
        const std::unordered_map<U64, Step2bFastReplayCacheEntry>& fastCache) noexcept;
    extern U32 firedodoStep2bFastReplayEraseBySgs(
        std::unordered_map<U64, Step2bFastReplayCacheEntry>& fastCache,
        const std::unordered_set<const LLSpatialGroup*>& invSgs) noexcept;
    extern U32 firedodoStep2bFastReplayEraseByVbos(
        std::unordered_map<U64, Step2bFastReplayCacheEntry>& fastCache,
        const std::vector<PendingInvalidatedVboSerial>& invVbos) noexcept;
    bool retainsStagedFirstBakeBinds(const FrameAvatarDecisionEntry& dec, U32 frame) noexcept; // crowd_prepass.cpp
    bool isWithinCrowd3DRankLimit(const FrameAvatarDecisionEntry& dec) noexcept; // crowd_prepass.cpp

    // Round 24: rigged-slice protection under arena pressure. In the R23 Warehouse 21 run the
    // pressure path evicted slices of owners drawn in 3D a few frames earlier that were behind
    // the camera (its fallback pass waits 4 frames), and slices of staged first bakes. Owners
    // came back without attachments (heads, hands, hair) or without any rigged mesh, and staged
    // bakes re-staged in a loop (1458 publish-rig-evicted). A slice is now kept when its owner
    // is visible and either
    //  - holds a staged first bake (retainsStagedFirstBakeBinds) and the slice belongs to it, or
    //  - is drawn in 3D (not as an impostor), the slice was drawn in 3D within
    //    kOffFrustumNear3DRetentionFrames and the owner is within the crowd 3D rank limit
    //    (quota + 8) or kRigRetentionNearMeters, also while it is out of view.
    // Owners shown as impostors are evicted first as before. An upload that finds nothing
    // evictable waits for a later frame (D3D12RigEvictGuard waits=).
    constexpr float kRigRetentionNearMeters = 20.0f;

    struct RigSliceOwnerState
    {
        bool visible = false;          // not invisible, cloud-unready or a jelly doll
        bool shownAsImpostor = false;  // impostor billboard, or suppressed while in view
        bool withinRankLimit = false;  // crowd rank < 3D quota + 8
        float distanceMeters = 1.0e6f; // nearer of the camera and rank distance
        bool stagedBake = false;       // retainsStagedFirstBakeBinds
    };

    bool keepsRigSliceUnderPressure(const RigSliceOwnerState& owner, U32 framesSinceLive3D, bool ownerBakeSlice) noexcept
    {
        if (!owner.visible) return false;
        if (owner.stagedBake && ownerBakeSlice) return true;
        return !owner.shownAsImpostor && framesSinceLive3D <= kOffFrustumNear3DRetentionFrames &&
            (owner.withinRankLimit || owner.distanceMeters <= kRigRetentionNearMeters);
    }

    // Round 25: R24 kept every slice a near 3D owner had drawn within 600 frames, also copies its
    // current look no longer uses (an older LOD, or geometry rebuilt since). In the R24 club run
    // the cache grew from 2810 to 8548 slices with 29 owners in 3D, eviction found almost nothing
    // to free (94968 failed allocations in 600 frames) and the arena was compacted 19 times in
    // one minute (100-875 ms each). A slice last drawn in 3D at least kReplacedRigSliceFrames
    // before its owner's newest 3D draw is such a copy: it gets no near protection and is evicted
    // first. A staged first bake keeps its own bake slices as before.
    constexpr U32 kReplacedRigSliceFrames = 60u;

    bool isReplacedRigSlice(U32 sliceLive3DFrame, U32 ownerNewestLive3DFrame) noexcept
    {
        return sliceLive3DFrame != 0u && ownerNewestLive3DFrame >= sliceLive3DFrame &&
            ownerNewestLive3DFrame - sliceLive3DFrame >= kReplacedRigSliceFrames;
    }

    RigSliceOwnerState rigSliceOwnerState(const FrameAvatarDecisionEntry& owner, U32 frame) noexcept
    {
        RigSliceOwnerState state;
        state.visible = !owner.isInvisible && !owner.isCloudUnready && !owner.isJellyDoll;
        state.shownAsImpostor = owner.emitImpostorBillboard || (owner.suppress3DInMainView && !owner.culledOffFrustum);
        state.withinRankLimit = isWithinCrowd3DRankLimit(owner);
        // Round 45: include distance to the user's own avatar (selfDistSq) so zooming the camera
        // 40 m away into another cluster does not evict immediate neighbors standing beside you.
        float minDistSq = std::min(owner.distSq, owner.rankDistSq);
        if (owner.hasSelfAnchor && owner.selfDistSq >= 0.0f)
        {
            minDistSq = std::min(minDistSq, owner.selfDistSq);
        }
        state.distanceMeters = std::sqrt(std::max(0.0f, minDistSq));
        state.stagedBake = retainsStagedFirstBakeBinds(owner, frame);
        return state;
    }

    // Round 24: the per-frame sweep (avatar_harvest.cpp) keeps the slices of such an owner for
    // the off-frustum window instead of 16 frames while it is not drawn, e.g. during a short
    // 3d->none->3d gap (16-63 frames in the R23 run).
    bool rigSliceOwnerKeepsNear3D(const FrameAvatarDecisionEntry& owner, U32 frame) noexcept
    {
        // Round 147: Off-frustum suppressed avatars with a ready Animated Proxy do not need
        // 600-3600 frame full-3D rigged slice pinning; Seamless Proxy Hold covers promotion.
        if (owner.hasReadyAnimatedProxy && owner.suppress3DInMainView)
        {
            return false;
        }
        return keepsRigSliceUnderPressure(rigSliceOwnerState(owner, frame), 0u, false);
    }

    // Round 25: hard rigged-bind compaction gate. A hard compaction stops the frame while every
    // live slice is copied and remapped. In the R24 club run it ran 19 times in one minute, 30-64
    // frames apart and 100-875 ms each (6.2 s in all), while the arena stayed 78-91 % live: each
    // run only reclaimed what eviction had freed since the previous one. A hard compaction now
    // needs a short arena in which it reclaims at least 5 % of that arena's capacity, and while
    // that arena is still at least 85 % live it waits kTightRiggedArenaCompactBackoffFrames after
    // the last compaction instead of 30 frames. An upload for the own avatar keeps the old rule.
    constexpr U32 kHardRiggedCompactMinReclaimDivisor = 20u;
    constexpr U32 kTightRiggedArenaLivePercent = 85u;
    constexpr U64 kTightRiggedArenaCompactBackoffFrames = 300u;

    bool hardRiggedCompactReclaimsEnough(U32 dead, U32 cap) noexcept
    {
        return cap > 0u && dead >= cap / kHardRiggedCompactMinReclaimDivisor;
    }

    bool hardRiggedCompactBackoffActive(U32 live, U32 cap, U64 framesSinceCompact) noexcept
    {
        return framesSinceCompact < kTightRiggedArenaCompactBackoffFrames &&
            static_cast<U64>(live) * 100u >= static_cast<U64>(cap) * kTightRiggedArenaLivePercent;
    }

    // Round 26: every hard compaction, one for the own avatar included, also waits
    // kMinHardRiggedCompactIntervalFrames after the last one. In the R25 club run hard
    // compactions still ran 30-110 frames apart (6.6 s in all, the lag spikes when walking up to
    // farther avatars): the arena stayed just under 85 % live, so the backoff did not apply, and
    // an upload for the own avatar skipped the gate altogether.
    constexpr U64 kMinHardRiggedCompactIntervalFrames = 120u;

    bool hardRiggedCompactIntervalElapsed(U64 framesSinceCompact) noexcept
    {
        return framesSinceCompact >= kMinHardRiggedCompactIntervalFrames;
    }

    // Round 24: recent rigged-data events per owner, read as the reason of a 3D avatar dropout
    // (D3D12AvatarPartDropout, mirrors_outlines.cpp).
    namespace
    {
        struct RigOwnerEvents
        {
            U32 sliceRetiredFrame = 0u;
            U32 arenaFullFrame = 0u;
            U32 uploadCapFrame = 0u;
            // Round 29: generated LOD events (firedodo_d3d12_avatar_part_dropout_internal.h).
            U32 levelSwitchFrame = 0u;
            U32 genWaitFrame = 0u;
        };
        constexpr U32 kRigOwnerEventWindowFrames = 30u;
        static thread_local std::unordered_map<U32, RigOwnerEvents> sRigOwnerEvents;
        static thread_local U32 sRigOwnerEventsPruneFrame = 0u;
        static thread_local U32 sRigArenaDisruptionFrame = 0u;

        RigOwnerEvents& rigOwnerEvents(U32 owner, U32 frame)
        {
            if (sRigOwnerEventsPruneFrame == 0u || frame - sRigOwnerEventsPruneFrame >= 600u)
            {
                sRigOwnerEventsPruneFrame = frame;
                for (auto it = sRigOwnerEvents.begin(); it != sRigOwnerEvents.end();)
                {
                    const U32 last = std::max({it->second.sliceRetiredFrame, it->second.arenaFullFrame,
                                               it->second.uploadCapFrame, it->second.levelSwitchFrame,
                                               it->second.genWaitFrame});
                    it = frame - last > 120u ? sRigOwnerEvents.erase(it) : std::next(it);
                }
            }
            return sRigOwnerEvents[owner];
        }

        struct RigEvictGuardStats
        {
            U32 calls = 0u;
            U32 evicted = 0u;
            U32 pass3Evicted = 0u;
            U32 keptNear = 0u;
            U32 keptStaged = 0u;
            U32 replaced = 0u; // Round 25: slices R24 would have kept that are replaced copies
            U32 waits = 0u;
            U32 allocFails = 0u;
            U32 lastLogFrame = 0u;
        };
        static thread_local RigEvictGuardStats sRigEvictGuard;

        // Round 25: hard compaction gate decisions since the last D3D12RiggedCompactGate line
        // (frames in which a requested hard compaction was denied, see the gate above).
        struct HardCompactGateStats
        {
            U32 runs = 0u;               // hard bind compactions run
            U32 selfRequests = 0u;       // requests for the own avatar (pre-R25 rule)
            U32 deniedSmallReclaim = 0u; // the short arena had less than 5 % dead
            U32 deniedBackoff = 0u;      // the short arena was still at least 85 % live
            U32 deniedInterval = 0u;     // Round 26: within 120 frames of the last compaction
            U32 outputResets = 0u;       // skinned-output-only resets (every owner reskins)
            // Round 26: failed bind allocations of the own avatar (each can request a compaction)
            // and the largest requested span.
            U32 selfBindFails = 0u;
            U32 selfMaxWantVerts = 0u;
            U32 selfMaxWantIndices = 0u;
            // Round 37: optional bind copies run, frames in which one was due but its new buffers
            // did not fit in the VRAM headroom, and frames with a tight VRAM budget.
            U32 optionalRuns = 0u;
            U32 copyDeniedBudget = 0u;
            U32 tightFrames = 0u;
            // Round 38: frames in which a due bind copy waited for the buffer factory's worker,
            // copies that created their buffers here after waiting too long, and the own avatar's
            // bind allocations served from its reserve at the top of the arena.
            U32 awaitBuffers = 0u;
            U32 awaitFallbacks = 0u;
            U32 selfReserveAllocs = 0u;
            U32 lastLogFrame = 0u;
        };
        static thread_local HardCompactGateStats sHardCompactGate;

        // Round 26: a bind allocation of the own avatar failed after eviction.
        void noteSelfRiggedBindFail(U32 wantVerts, U32 wantIndices) noexcept
        {
            ++sHardCompactGate.selfBindFails;
            sHardCompactGate.selfMaxWantVerts = std::max(sHardCompactGate.selfMaxWantVerts, wantVerts);
            sHardCompactGate.selfMaxWantIndices = std::max(sHardCompactGate.selfMaxWantIndices, wantIndices);
        }
        // Round 25: a failed bind allocation for the own avatar requested the compaction.
        static thread_local bool sSelfRiggedBindDemand = false;
    }

    void noteRigOwnerSliceRetired(U32 owner, U32 frame)
    {
        if (owner != 0u) rigOwnerEvents(owner, frame).sliceRetiredFrame = frame;
    }

    void noteRigOwnerUploadWait(U32 owner, U32 frame, bool arenaFull)
    {
        if (arenaFull) ++sRigEvictGuard.allocFails;
        if (owner == 0u) return;
        auto& events = rigOwnerEvents(owner, frame);
        (arenaFull ? events.arenaFullFrame : events.uploadCapFrame) = frame;
    }

    void noteRigArenaDisruption(U32 frame) noexcept
    {
        sRigArenaDisruptionFrame = frame;
    }

    // 0 = no rigged-data event within the window, 1 = compaction or skinned-output repack,
    // 2 = a slice of the owner was retired, 3 = an upload found no arena space,
    // 4 = an upload waited for the per-frame upload cap.
    U32 rigOwnerDropoutCause(U32 owner, U32 frame) noexcept
    {
        const auto recent = [frame](U32 at) noexcept {
            return at != 0u && frame >= at && frame - at <= kRigOwnerEventWindowFrames;
        };
        if (recent(sRigArenaDisruptionFrame)) return 1u;
        const auto it = sRigOwnerEvents.find(owner);
        if (it == sRigOwnerEvents.end()) return 0u;
        if (recent(it->second.sliceRetiredFrame)) return 2u;
        if (recent(it->second.arenaFullFrame)) return 3u;
        if (recent(it->second.uploadCapFrame)) return 4u;
        return 0u;
    }

    // Round 29: a generated LOD level switch repacked a slice of the owner (drawinfo_batch.cpp).
    void noteRigOwnerLevelSwitch(U32 owner, U32 frame)
    {
        if (owner != 0u) rigOwnerEvents(owner, frame).levelSwitchFrame = frame;
    }

    // Round 29: a slice of the owner waited for its generated levels (drawinfo_batch.cpp).
    void noteRigOwnerGenWait(U32 owner, U32 frame)
    {
        if (owner != 0u) rigOwnerEvents(owner, frame).genWaitFrame = frame;
    }

    // Round 29: the last frames of the owner's generated LOD events, 0 = none recorded.
    void rigOwnerGeneratedLodEventFrames(U32 owner, U32& levelSwitchFrame, U32& genWaitFrame) noexcept
    {
        const auto it = sRigOwnerEvents.find(owner);
        levelSwitchFrame = it != sRigOwnerEvents.end() ? it->second.levelSwitchFrame : 0u;
        genWaitFrame = it != sRigOwnerEvents.end() ? it->second.genWaitFrame : 0u;
    }

    namespace
    {
        static thread_local U32 sPendingBatchCommitEvictVerts = 0u;
        static thread_local U32 sPendingBatchCommitEvictIndices = 0u;
        static thread_local U32 sPendingBatchCommitEvictSkinned = 0u;

        static thread_local bool sGeometryBudgetTight = false;
        // Round 37: measured local VRAM headroom for the bind copy below (UINT64_MAX = unknown).
        static thread_local U64 sGeometryHeadroomBytes = ~0ull;

        // Round 37: the new buffers of a live bind copy, sized as buildStaticArenaCompactPlan sizes
        // them, and whether the copy may run: always while the VRAM budget is not tight, under
        // pressure when those buffers fit in the headroom and the setting
        // FiredodoRiggedBindCopyUnderPressure allows it.
        // Round 38: the new vertex and index buffer of a bind copy of liveVerts / liveIndices, as
        // buildStaticArenaCompactPlan sizes them (1.5x, floors, clamped to the arena caps).
        void riggedBindCopyBufferBytes(U32 liveVerts, U32 liveIndices, U64& outVbBytes, U64& outIbBytes) noexcept
        {
            const U64 vbMax = static_cast<U64>(kMaxRiggedBindArenaVerts) * sizeof(GpuRiggedBindVertex64);
            const U64 ibMax = static_cast<U64>(kMaxRiggedBindArenaIndices) * sizeof(U32);
            const U64 vbNeed = static_cast<U64>(liveVerts) * sizeof(GpuRiggedBindVertex64);
            const U64 ibNeed = static_cast<U64>(liveIndices) * sizeof(U32);
            outVbBytes = firedodo_static_vbo_eviction::clampCompactArenaCapacityBytes(
                firedodo_static_vbo_eviction::computeCompactArenaCapacityBytes(vbNeed, 48ull * 1024ull * 1024ull), vbMax, vbNeed);
            outIbBytes = firedodo_static_vbo_eviction::clampCompactArenaCapacityBytes(
                firedodo_static_vbo_eviction::computeCompactArenaCapacityBytes(ibNeed, 16ull * 1024ull * 1024ull), ibMax, ibNeed);
        }

        U64 riggedBindCopyNewBytes(U32 liveVerts, U32 liveIndices) noexcept
        {
            U64 vbBytes = 0u;
            U64 ibBytes = 0u;
            riggedBindCopyBufferBytes(liveVerts, liveIndices, vbBytes, ibBytes);
            return vbBytes + ibBytes;
        }

        // Round 39: the largest buffer a bind copy uses for requestBytes (riggedBindCopyBufferBytes)
        // and the plan's capacity. The gate's request() and its spares serve up to twice the
        // requested size, so the gate and the copy accept that much. Before, the copy accepted only
        // twice the plan's capacity, which has no floor when the old arena was below it: in the
        // fixtures a 28.8 MB spare served the 16 MB index request, the copy refused it, and both new
        // buffers were made on the scene thread at every compaction.
        U64 riggedBindCopyTakeMaxBytes(U64 requestBytes, U64 planCapBytes) noexcept
        {
            return std::min<U64>(std::max<U64>(requestBytes, planCapBytes) * 2u, 0xFFFF0000ull);
        }

        // Round 39: the bytes of riggedBindCopyBufferBytes that the buffer factory already holds,
        // as the slot's ready buffer or a spare the gate's request would take. They are allocated,
        // so not new memory for the budget rule (riggedBindCopyFitsBudget).
        U64 riggedBindCopyHeldBytes(U32 liveVerts, U32 liveIndices) noexcept
        {
            namespace bf = firedodo_d3d12_buffer_factory;
            U64 vbBytes = 0u;
            U64 ibBytes = 0u;
            riggedBindCopyBufferBytes(liveVerts, liveIndices, vbBytes, ibBytes);
            const bool vbHeld = bf::heldOnCurrentDevice(
                bf::Slot::RiggedCompactVertex, vbBytes, riggedBindCopyTakeMaxBytes(vbBytes, 0u), D3D12_RESOURCE_FLAG_NONE);
            const bool ibHeld = bf::heldOnCurrentDevice(
                bf::Slot::RiggedCompactIndex, ibBytes, riggedBindCopyTakeMaxBytes(ibBytes, 0u), D3D12_RESOURCE_FLAG_NONE);
            return (vbHeld ? vbBytes : 0u) + (ibHeld ? ibBytes : 0u);
        }

        bool riggedBindCopyFitsBudget(bool budgetTight, U64 headroomBytes, U64 newBytes, bool underPressure) noexcept
        {
            return !budgetTight || (underPressure && newBytes <= headroomBytes);
        }

        // Round 38: a due bind copy takes its two new buffers from the buffer factory's worker
        // instead of creating them on this thread (createMs 152-541 ms in the R37 club). It asks
        // for them and waits until both are ready; after kRigCompactAwaitFallbackFrames frames of
        // waiting it creates them here as before. A wait that saw no due copy for
        // kRigCompactAwaitRestartFrames frames starts over.
        constexpr U32 kRigCompactAwaitFallbackFrames = 300u;
        constexpr U32 kRigCompactAwaitRestartFrames = 60u;
        static thread_local U32 sRigCompactAwaitSince = 0u;
        static thread_local U32 sRigCompactAwaitLast = 0u;
        static thread_local U32 sRigCompactAwaitEvalFrame = 0u;
        static thread_local bool sRigCompactAwaitEvalValid = false;
        static thread_local bool sRigCompactAwaitEvalResult = false;

        bool rigCompactAwaitFallbackDue(U32 waitSinceFrame, U32 frameNum) noexcept
        {
            return frameNum - waitSinceFrame >= kRigCompactAwaitFallbackFrames;
        }

        // true = the bind copy of liveVerts / liveIndices may run now: its buffers are ready, it
        // needs none, or it waited long enough. Evaluated once per frame.
        bool rigCompactBuffersReadyOrDue(U32 liveVerts, U32 liveIndices, U32 frameNum) noexcept
        {
            namespace bf = firedodo_d3d12_buffer_factory;
            if (sRigCompactAwaitEvalValid && sRigCompactAwaitEvalFrame == frameNum)
            {
                return sRigCompactAwaitEvalResult;
            }
            const auto result = [frameNum](bool r) noexcept {
                sRigCompactAwaitEvalValid = true;
                sRigCompactAwaitEvalFrame = frameNum;
                sRigCompactAwaitEvalResult = r;
                return r;
            };
            if (liveVerts == 0u && liveIndices == 0u)
            {
                return result(true);
            }
            // Round 69: Reserved tiled rigged arenas compact in-place via a <= 32 MiB chunk scratch
            // buffer and never need a 610 + 152 MiB committed BufferFactory pair pre-allocated.
            if (firedodo_d3d12_reserved_compact::reservedCompactChunkedEnabled() &&
                firedodo_d3d12_reserved_arena::sReservedArenaTelemetry.activeArenas.load(std::memory_order_relaxed) >= 2u)
            {
                sRigCompactAwaitSince = 0u;
                return result(true);
            }
            U64 vbBytes = 0u;
            U64 ibBytes = 0u;
            riggedBindCopyBufferBytes(liveVerts, liveIndices, vbBytes, ibBytes);
            const U64 vbNeed = static_cast<U64>(liveVerts) * firedodo_d3d12_compact_rigged_vb::activeRiggedBindStrideBytes();
            const U64 ibNeed = static_cast<U64>(liveIndices) * sizeof(U32);
            const U64 vbMax = riggedBindCopyTakeMaxBytes(vbBytes, 0u);
            const U64 ibMax = riggedBindCopyTakeMaxBytes(ibBytes, 0u);
            const bool vbReady = bf::readyOnCurrentDevice(
                bf::Slot::RiggedCompactVertex, vbNeed, vbMax, D3D12_RESOURCE_FLAG_NONE);
            const bool ibReady = bf::readyOnCurrentDevice(
                bf::Slot::RiggedCompactIndex, ibNeed, ibMax, D3D12_RESOURCE_FLAG_NONE);
            if (vbReady && ibReady)
            {
                sRigCompactAwaitSince = 0u;
                return result(true);
            }
            if (!vbReady)
            {
                bf::requestOnCurrentDevice(bf::Slot::RiggedCompactVertex, vbBytes, D3D12_RESOURCE_FLAG_NONE, vbMax);
            }
            if (!ibReady)
            {
                bf::requestOnCurrentDevice(bf::Slot::RiggedCompactIndex, ibBytes, D3D12_RESOURCE_FLAG_NONE, ibMax);
            }
            if (sRigCompactAwaitSince == 0u || frameNum - sRigCompactAwaitLast > kRigCompactAwaitRestartFrames)
            {
                sRigCompactAwaitSince = frameNum != 0u ? frameNum : 1u;
            }
            sRigCompactAwaitLast = frameNum;
            if (rigCompactAwaitFallbackDue(sRigCompactAwaitSince, frameNum))
            {
                ++sHardCompactGate.awaitFallbacks;
                sRigCompactAwaitSince = 0u;
                return result(true);
            }
            ++sHardCompactGate.awaitBuffers;
            return result(false);
        }
        struct ArenaAvailMetrics
        {
            U64 totalAvail = 0u;
            U64 maxContig = 0u;
            bool shortOf(const ArenaAvailMetrics& required) const noexcept
            {
                return totalAvail < required.totalAvail || maxContig < required.maxContig;
            }

            void require(U64 total, U64 contiguous) noexcept
            {
                totalAvail = std::max(totalAvail, total);
                maxContig = std::max(maxContig, contiguous);
            }
        };

        static thread_local ArenaAvailMetrics sBindVertDemand, sBindIndexDemand, sSkinnedDemand;

        // Round 38: maxCap is the end of the spans the allocation may use (riggedBindSpanLimit);
        // a free span that reaches past it counts up to it.
        ArenaAvailMetrics computeArenaAvail(
            const std::vector<RetiredRiggedArenaSpan>& spans,
            U32 bumpTotal,
            U32 maxCap, U32 frameNum) noexcept
        {
            const U64 bump = (bumpTotal < maxCap) ? static_cast<U64>(maxCap - bumpTotal) : 0u;
            ArenaAvailMetrics m{bump, bump};
            for (const RetiredRiggedArenaSpan& sp : spans)
            {
                if (frameNum >= sp.retiredFrame + kRetiredArenaSpanSafeDelayFrames && sp.offset < maxCap)
                {
                    const U64 cnt = std::min<U64>(sp.count, static_cast<U64>(maxCap - sp.offset));
                    m.totalAvail += cnt;
                    if (cnt > m.maxContig)
                    {
                        m.maxContig = cnt;
                    }
                }
            }
            return m;
        }

        // A bucket number survives erase, clear and rehash between frames. Advancing
        // before invoking visit allows it to erase the current entry.
        template<typename Map, typename Visitor>
        void pruneCacheBuckets(Map& cache, std::size_t& bucket, Visitor visit)
        {
            if (cache.empty()) return;
            const auto buckets = cache.bucket_count();
            const auto bucketLimit = std::min<std::size_t>(512u, (buckets + 63u) / 64u);
            unsigned erased = 0u;
            for (std::size_t i = 0u; i < bucketLimit; ++i)
            {
                if (bucket >= buckets) bucket = 0u;
                auto it = cache.begin(bucket);
                const auto end = cache.end(bucket);
                while (it != end)
                {
                    auto current = it++;
                    if (visit(*current) && ++erased >= 64u)
                    {
                        if (it == end) ++bucket;
                        return;
                    }
                }
                ++bucket;
            }
        }

        // Round 38: the own avatar's reserve. Others' bind allocations end at or below the
        // arena cap minus the reserve; the own avatar's may use the whole arena.
        U32 riggedBindSpanLimit(U32 maxCap, U32 reserve, bool self) noexcept
        {
            return self ? maxCap : maxCap - std::min(maxCap, reserve);
        }

        // Round 38: the allocated span ends at or below spanEndLimit (riggedBindSpanLimit).
        bool allocRetiredRiggedArenaSpanLowestOffsetOrBump(
            std::vector<RetiredRiggedArenaSpan>& spans,
            U32& bumpTotal,
            U32 maxCap,
            U32 wantCount,
            U32& outOffset,
            U32& deadCounter,
            U32 frameNum,
            U32 spanEndLimit = 0xFFFFFFFFu) noexcept
        {
            const U64 limit = std::min<U64>(maxCap, spanEndLimit);
            if (wantCount == 0u || wantCount > limit)
            {
                return false;
            }
            std::size_t bestIdx = spans.size();
            U32 bestOffset = 0xFFFFFFFFu;
            for (std::size_t si = 0u; si < spans.size(); ++si)
            {
                const RetiredRiggedArenaSpan& sp = spans[si];
                if (frameNum >= sp.retiredFrame + kRetiredArenaSpanSafeDelayFrames &&
                    sp.count >= wantCount &&
                    sp.offset < bestOffset &&
                    static_cast<U64>(sp.offset) + wantCount <= limit)
                {
                    bestIdx = si;
                    bestOffset = sp.offset;
                    if (bestOffset == 0u)
                    {
                        break;
                    }
                }
            }
            if (bestIdx < spans.size())
            {
                RetiredRiggedArenaSpan& sp = spans[bestIdx];
                outOffset = sp.offset;
                deadCounter = (deadCounter >= wantCount) ? (deadCounter - wantCount) : 0u;
                if (sp.count > wantCount)
                {
                    sp.offset += wantCount;
                    sp.count -= wantCount;
                }
                else
                {
                    spans[bestIdx] = spans.back();
                    spans.pop_back();
                }
                return true;
            }
            if (static_cast<U64>(bumpTotal) + static_cast<U64>(wantCount) > limit)
            {
                return false;
            }
            outOffset = bumpTotal;
            bumpTotal += wantCount;
            return true;
        }

        // Round 28: allocRetiredRiggedArenaSpanLowestOffsetOrBump would succeed now (no allocation).
        bool riggedArenaSpanAvailable(
            const std::vector<RetiredRiggedArenaSpan>& spans,
            U32 bumpTotal,
            U32 maxCap,
            U32 wantCount,
            U32 frameNum,
            U32 spanEndLimit = 0xFFFFFFFFu) noexcept
        {
            const U64 limit = std::min<U64>(maxCap, spanEndLimit);
            if (wantCount == 0u || wantCount > limit)
            {
                return false;
            }
            for (const RetiredRiggedArenaSpan& sp : spans)
            {
                if (frameNum >= sp.retiredFrame + kRetiredArenaSpanSafeDelayFrames && sp.count >= wantCount &&
                    static_cast<U64>(sp.offset) + wantCount <= limit)
                {
                    return true;
                }
            }
            return static_cast<U64>(bumpTotal) + static_cast<U64>(wantCount) <= limit;
        }
    } // namespace

    // Round 28: a generated level switch retires the slice's spans before it allocates new ones, so
    // it may only start when the bind vertex, bind index and skinned output spans are all free now.
    // Round 38: others' slices only below the own avatar's reserve (riggedBindSpanLimit).
    bool SceneGBufferRecorder::canPlaceRiggedSliceWithoutEviction(U32 wantVerts, U32 wantIndices, bool self) noexcept
    {
        const U32 effBindVertCap = riggedArenaEffectiveVertCap();
        const U32 effBindIdxCap = riggedArenaEffectiveIndexCap();
        const U32 effSkinnedCap = riggedArenaEffectiveSkinnedCap();
        return riggedArenaSpanAvailable(sRiggedBindFreeVertSpans, sRiggedBindArenaTotalVerts,
                                        effBindVertCap, wantVerts, frameNum,
                                        riggedBindSpanLimit(effBindVertCap, kSelfRiggedBindReserveVerts, self)) &&
            riggedArenaSpanAvailable(sRiggedBindFreeIdxSpans, sRiggedBindArenaTotalIndices,
                                     effBindIdxCap, wantIndices, frameNum,
                                     riggedBindSpanLimit(effBindIdxCap, kSelfRiggedBindReserveIndices, self)) &&
            riggedArenaSpanAvailable(sSkinnedOutputFreeSpans, sSkinnedOutputArenaTotalVerts,
                                     effSkinnedCap, wantVerts, frameNum);
    }

    // Round 50: verify bind-vertex / bind-index / skinned-output arena capacity BEFORE running
    // synchronous packRiggedSliceToBuffers on the main thread. When the 10M bind arena is saturated
    // (~94% live verts in 88-avatar clubs), skipping doomed sync packs avoids burning 25-37 ms/frame
    // packing vertices only to immediately fail ensureSliceInRiggedBindArena and discard them.
    bool SceneGBufferRecorder::canPlaceRiggedSliceForSyncPack(
        const D3D12CachedRiggedSlice* protectedSlice,
        U32 wantVerts,
        U32 wantIndices,
        bool isSelf,
        U32 syncOwnerId) noexcept
    {
        if (wantVerts < 3u || wantIndices < 3u)
        {
            return false;
        }
        const U32 effBindVertCap = riggedArenaEffectiveVertCap();
        const U32 effBindIdxCap = riggedArenaEffectiveIndexCap();
        const U32 effSkinnedCap = riggedArenaEffectiveSkinnedCap();
        const U32 vertLimit = riggedBindSpanLimit(effBindVertCap, kSelfRiggedBindReserveVerts, isSelf);
        const U32 idxLimit = riggedBindSpanLimit(effBindIdxCap, kSelfRiggedBindReserveIndices, isSelf);
        bool hasVert = riggedArenaSpanAvailable(
            sRiggedBindFreeVertSpans, sRiggedBindArenaTotalVerts, effBindVertCap, wantVerts, frameNum, vertLimit);
        if (!hasVert)
        {
            evictIdleRiggedSlicesForArenaSpace(
                protectedSlice,
                RiggedBindPressure::BindVertexArena,
                std::max<U32>(wantVerts * 4u, 262144u),
                0u,
                0u);
            hasVert = riggedArenaSpanAvailable(
                sRiggedBindFreeVertSpans, sRiggedBindArenaTotalVerts, effBindVertCap, wantVerts, frameNum, vertLimit);
            if (!hasVert)
            {
                sRiggedEvictNoProgressFrame = frameNum;
                sRiggedEvictNoProgressEpoch = sRiggedSliceEraseEpoch;
                if (sRiggedBindArenaDeadVerts >= 64000u)
                {
                    sBindVertDemand.require(wantVerts, wantVerts);
                    sPendingRiggedBindArenaCompaction = true;
                    if (isSelf) sSelfRiggedBindDemand = true;
                }
                if (isSelf) noteSelfRiggedBindFail(wantVerts, 0u);
                noteRigOwnerUploadWait(syncOwnerId, frameNum, true);
                return false;
            }
        }
        bool hasIdx = riggedArenaSpanAvailable(
            sRiggedBindFreeIdxSpans, sRiggedBindArenaTotalIndices, effBindIdxCap, wantIndices, frameNum, idxLimit);
        if (!hasIdx)
        {
            evictIdleRiggedSlicesForArenaSpace(
                protectedSlice,
                RiggedBindPressure::BindIndexArena,
                0u,
                std::max<U32>(wantIndices * 4u, 1048576u),
                0u);
            hasIdx = riggedArenaSpanAvailable(
                sRiggedBindFreeIdxSpans, sRiggedBindArenaTotalIndices, effBindIdxCap, wantIndices, frameNum, idxLimit);
            if (!hasIdx)
            {
                sRiggedEvictNoProgressFrame = frameNum;
                sRiggedEvictNoProgressEpoch = sRiggedSliceEraseEpoch;
                if (sRiggedBindArenaDeadIndices >= 256000u)
                {
                    sBindIndexDemand.require(wantIndices, wantIndices);
                    sPendingRiggedBindArenaCompaction = true;
                    if (isSelf) sSelfRiggedBindDemand = true;
                }
                if (isSelf) noteSelfRiggedBindFail(0u, wantIndices);
                noteRigOwnerUploadWait(syncOwnerId, frameNum, true);
                return false;
            }
        }
        const bool hasSkin = riggedArenaSpanAvailable(
            sSkinnedOutputFreeSpans, sSkinnedOutputArenaTotalVerts, effSkinnedCap, wantVerts, frameNum);
        if (!hasSkin &&
            sRiggedEvictNoProgressFrame == frameNum &&
            sRiggedEvictNoProgressEpoch == sRiggedSliceEraseEpoch)
        {
            if (sSkinnedOutputArenaDeadVerts >= 64000u)
            {
                sSkinnedDemand.require(wantVerts, wantVerts);
                sPendingRiggedBindArenaCompaction = true;
            }
            noteRigOwnerUploadWait(syncOwnerId, frameNum, true);
            return false;
        }
        return true;
    }

    void SceneGBufferRecorder::bumpRiggedSliceEraseEpoch() noexcept
    {
        if (++sRiggedSliceEraseEpoch == 0u)
        {
            sRiggedSliceEraseEpoch = 1u;
        }
    }

    void SceneGBufferRecorder::invalidateDrawableStampForObjKey64(std::uint64_t objKey64) noexcept
    {
        if (objKey64 == 0u) return;
        const std::size_t idx =
            static_cast<std::size_t>((objKey64 * 11400714819323198485ULL) >> 50u) & 16383u;
        if (sDrawableStampCache[idx].objKey64 == objKey64)
        {
            sDrawableStampCache[idx].generation = 0u;
        }
    }

    void SceneGBufferRecorder::releaseRiggedSliceHeapBytes(D3D12CachedRiggedSlice& r) noexcept
    {
        if (r.accountedHeapBytes > 0u)
        {
            sLiveRiggedSliceHeapBytes = (sLiveRiggedSliceHeapBytes >= r.accountedHeapBytes)
                ? (sLiveRiggedSliceHeapBytes - r.accountedHeapBytes)
                : 0u;
            r.accountedHeapBytes = 0u;
        }
        if (r.accountedStagingHeapBytes > 0u)
        {
            sLiveRiggedCpuStagingBytes = (sLiveRiggedCpuStagingBytes >= r.accountedStagingHeapBytes)
                ? (sLiveRiggedCpuStagingBytes - r.accountedStagingHeapBytes)
                : 0u;
            r.accountedStagingHeapBytes = 0u;
        }
    }

    void SceneGBufferRecorder::invalidateRiggedObjectFacesForVbo(std::uint64_t vboSerial)
    {
        auto it = sVboSerialToRiggedObjKeys.find(vboSerial);
        if (it == sVboSerialToRiggedObjKeys.end())
        {
            return;
        }
        for (std::uint64_t objectKey : it->second)
        {
            sCachedRiggedObjectFaces.erase(objectKey);
        }
        sVboSerialToRiggedObjKeys.erase(it);
    }

    std::uint64_t SceneGBufferRecorder::lookupMemoizedGltfMatHash(const LLGLTFMaterial* gm) noexcept
    {
        if (!gm) return 0u;
        if (const std::uint64_t* cachedHash = sFrameGltfMatHashMemo.findPtr(gm))
        {
            return *cachedHash;
        }
        const std::uint64_t computed = computeLiveGltfMatContentHash(gm);
        sFrameGltfMatHashMemo.set(gm, computed);
        return computed;
    }

    void SceneGBufferRecorder::retireInvalidatedRiggedVboSerials(const std::vector<PendingInvalidatedVboSerial>& invList) noexcept
    {
        if (invList.empty() || sVboSerialToRiggedSliceKeys.empty() || sRiggedSliceCache.empty())
        {
            return;
        }
        bool retiredAny = false;
        for (const PendingInvalidatedVboSerial& inv : invList)
        {
            auto itVr = sVboSerialToRiggedSliceKeys.find(inv.vboSerial);
            if (itVr == sVboSerialToRiggedSliceKeys.end())
            {
                continue;
            }
            std::vector<std::uint64_t>& keysVec = itVr->second;
            std::size_t keepWrite = 0u;
            for (std::uint64_t sKey : keysVec)
            {
                auto itDead = sRiggedSliceCache.find(sKey);
                if (itDead == sRiggedSliceCache.end())
                {
                    continue;
                }
                D3D12CachedRiggedSlice& slice = itDead->second;
                if (inv.newEpochOrZero == 0u || slice.vboEpoch != inv.newEpochOrZero)
                {
                    if (bindMissHistory && slice.riggedArenaGeneration != 0u && slice.emittedIndexCount >= 3u)
                    {
                        bindMissHistory->remember(
                            sKey, slice.vboSerial, slice.bindDiagnosticOwner, slice.vboEpoch, frameNum,
                            {RiggedBindMiss::GeometryChanged, RiggedBindPressure::None});
                    }
                    slice.lastImpostorBindBakeFrame = 0u;
                    if (slice.riggedArenaGeneration == sRiggedBindArenaGeneration && slice.emittedIndexCount >= 3u)
                    {
                        if (slice.vCount > 0u)
                        {
                            sRiggedBindArenaDeadVerts = std::min<U32>(
                                sRiggedBindArenaTotalVerts,
                                sRiggedBindArenaDeadVerts + slice.vCount);
                            sRiggedBindFreeVertSpans.push_back(RetiredRiggedArenaSpan{
                                slice.riggedArenaBaseVert,
                                slice.vCount,
                                slice.lastUsedFrame});
                        }
                        sRiggedBindArenaDeadIndices = std::min<U32>(
                            sRiggedBindArenaTotalIndices,
                            sRiggedBindArenaDeadIndices + slice.emittedIndexCount);
                        sRiggedBindFreeIdxSpans.push_back(RetiredRiggedArenaSpan{
                            slice.riggedArenaFirstIdx,
                            slice.emittedIndexCount,
                            slice.lastUsedFrame});
                        if (slice.riggedShadowIdxCount >= 3u)
                        {
                            sRiggedBindArenaDeadIndices = std::min<U32>(
                                sRiggedBindArenaTotalIndices,
                                sRiggedBindArenaDeadIndices + slice.riggedShadowIdxCount);
                            sRiggedBindFreeIdxSpans.push_back(RetiredRiggedArenaSpan{
                                slice.riggedShadowFirstIdx,
                                slice.riggedShadowIdxCount,
                                slice.lastUsedFrame});
                            slice.riggedShadowFirstIdx = 0u;
                            slice.riggedShadowIdxCount = 0u;
                            slice.riggedShadowLodTried = false;
                        }
                        slice.riggedArenaGeneration = 0u;
                        slice.emittedIndexCount = 0u;
                    }
                    if (slice.skinnedArenaGeneration == sRiggedBindArenaGeneration && slice.persistentSkinnedVertCount > 0u)
                    {
                        sSkinnedOutputArenaDeadVerts = std::min<U32>(
                            sSkinnedOutputArenaTotalVerts,
                            sSkinnedOutputArenaDeadVerts + slice.persistentSkinnedVertCount);
                        sSkinnedOutputFreeSpans.push_back(RetiredRiggedArenaSpan{
                            slice.persistentSkinnedBaseVert,
                            slice.persistentSkinnedVertCount,
                            slice.lastUsedFrame});
                        slice.skinnedArenaGeneration = 0u;
                        slice.persistentSkinnedVertCount = 0u;
                        slice.lastGpuSkinnedFrame = 0u;
                        slice.usePreviousSkinnedPosition = false;
                    }
                    releaseRiggedSliceHeapBytes(slice);
                    sRiggedSliceCache.erase(itDead);
                    bumpRiggedSliceEraseEpoch();
                    retiredAny = true;
                }
                else
                {
                    keysVec[keepWrite++] = sKey;
                }
            }
            if (inv.newEpochOrZero == 0u || keepWrite == 0u)
            {
                sVboSerialToRiggedSliceKeys.erase(itVr);
            }
            else
            {
                keysVec.resize(keepWrite);
            }
        }
        if (retiredAny)
        {
            trimTrailingFreeRiggedArenaSpansImpl(
                sRiggedBindFreeVertSpans, sRiggedBindArenaTotalVerts, sRiggedBindArenaDeadVerts, frameNum);
            trimTrailingFreeRiggedArenaSpansImpl(
                sRiggedBindFreeIdxSpans, sRiggedBindArenaTotalIndices, sRiggedBindArenaDeadIndices, frameNum);
            trimTrailingFreeRiggedArenaSpansImpl(
                sSkinnedOutputFreeSpans, sSkinnedOutputArenaTotalVerts, sSkinnedOutputArenaDeadVerts, frameNum);
        }
    }

    bool SceneGBufferRecorder::allocStaticArenaRawSpan(
        const D3D12NativeSceneVertex* srcVerts,
        U32 wantVerts,
        const U32* srcIndices,
        U32 wantIndices,
        S32& outBaseVert,
        U32& outFirstIdx)
    {
        if (!srcVerts || !srcIndices || wantVerts < 3u || wantIndices < 3u)
        {
            return false;
        }
        const U32 prevTotalVerts = sStaticArenaTotalVerts;
        const U32 prevTotalIndices = sStaticArenaTotalIndices;
        U32 allocBaseVert = 0u;
        // Paket E: O(1) 12-bucket segregated free-span reuse (reuses matching holes across the
        // entire retired pool without scanning small-hole buckets or bump-bloating VRAM).
        const U32 maxVertSpanCandidate = std::max<U32>(
            (wantVerts <= (0xFFFFFFFFu / 4u)) ? (wantVerts * 4u) : 0xFFFFFFFFu,
            2048u);
        if (!sStaticArenaRetiredVertSpans.allocOrBump(
                sStaticArenaTotalVerts,
                kMaxStaticArenaVerts,
                wantVerts,
                allocBaseVert,
                sStaticArenaDeadVerts,
                frameNum,
                sGeometryBudgetTight ? 0u : maxVertSpanCandidate) ||
            allocBaseVert > static_cast<U32>(std::numeric_limits<S32>::max()))
        {
            return false;
        }
        U32 allocFirstIdx = 0u;
        const U32 maxIdxSpanCandidate = std::max<U32>(
            (wantIndices <= (0xFFFFFFFFu / 4u)) ? (wantIndices * 4u) : 0xFFFFFFFFu,
            6144u);
        if (!sStaticArenaRetiredIdxSpans.allocOrBump(
                sStaticArenaTotalIndices,
                kMaxStaticArenaIndices,
                wantIndices,
                allocFirstIdx,
                sStaticArenaDeadIndices,
                frameNum,
                sGeometryBudgetTight ? 0u : maxIdxSpanCandidate))
        {
            if (allocBaseVert == prevTotalVerts && sStaticArenaTotalVerts == prevTotalVerts + wantVerts)
            {
                sStaticArenaTotalVerts = prevTotalVerts;
            }
            else
            {
                sStaticArenaDeadVerts = std::min<U32>(sStaticArenaTotalVerts, sStaticArenaDeadVerts + wantVerts);
                sStaticArenaRetiredVertSpans.pushRaw(RetiredRiggedArenaSpan{allocBaseVert, wantVerts, 0u});
            }
            return false;
        }
        if (allocBaseVert < prevTotalVerts || allocFirstIdx < prevTotalIndices)
        {
            sRetainedSceneDiag.staticArenaSpanReusesTotal.fetch_add(1u, std::memory_order_relaxed);
        }
        const U32 srcDeltaVertOff = static_cast<U32>(sStaticArenaDeltaVerts.size());
        const U32 srcDeltaIdxOff = static_cast<U32>(sStaticArenaDeltaIndices.size());
        sStaticArenaDeltaVerts.insert(sStaticArenaDeltaVerts.end(), srcVerts, srcVerts + wantVerts);
        sStaticArenaDeltaIndices.insert(sStaticArenaDeltaIndices.end(), srcIndices, srcIndices + wantIndices);
        appendCoalescedRiggedCopySpanImpl(sStaticArenaCopyVertSpans, allocBaseVert, srcDeltaVertOff, wantVerts);
        appendCoalescedRiggedCopySpanImpl(sStaticArenaCopyIdxSpans, allocFirstIdx, srcDeltaIdxOff, wantIndices);
        outBaseVert = static_cast<S32>(allocBaseVert);
        outFirstIdx = allocFirstIdx;
        if (auto* observer = firedodo_dxr_arena_lifetime::sArenaLifetimeObserver)
        {
            observer->record(observer->owner, {sStaticArenaGeneration, frameNum, outBaseVert,
                outFirstIdx, wantVerts, wantIndices, false, allocBaseVert < prevTotalVerts,
                allocFirstIdx < prevTotalIndices});
        }
        return true;
    }

    bool SceneGBufferRecorder::allocStaticArenaIndexOnlySpan(
        const U32* srcIndices,
        U32 wantIndices,
        U32& outFirstIdx)
    {
        outFirstIdx = 0u;
        if (!srcIndices || wantIndices < 3u)
        {
            return false;
        }
        const U32 prevTotalIndices = sStaticArenaTotalIndices;
        U32 allocFirstIdx = 0u;
        const U32 maxIdxSpanCandidate = std::max<U32>(
            (wantIndices <= (0xFFFFFFFFu / 4u)) ? (wantIndices * 4u) : 0xFFFFFFFFu,
            6144u);
        if (!sStaticArenaRetiredIdxSpans.allocOrBump(
                sStaticArenaTotalIndices,
                kMaxStaticArenaIndices,
                wantIndices,
                allocFirstIdx,
                sStaticArenaDeadIndices,
                frameNum,
                sGeometryBudgetTight ? 0u : maxIdxSpanCandidate))
        {
            return false;
        }
        if (allocFirstIdx < prevTotalIndices)
        {
            sRetainedSceneDiag.staticArenaSpanReusesTotal.fetch_add(1u, std::memory_order_relaxed);
        }
        const U32 srcDeltaIdxOff = static_cast<U32>(sStaticArenaDeltaIndices.size());
        sStaticArenaDeltaIndices.insert(sStaticArenaDeltaIndices.end(), srcIndices, srcIndices + wantIndices);
        appendCoalescedRiggedCopySpanImpl(sStaticArenaCopyIdxSpans, allocFirstIdx, srcDeltaIdxOff, wantIndices);
        outFirstIdx = allocFirstIdx;
        return true;
    }

    void SceneGBufferRecorder::tryAttachRiggedShadowLodSpan(D3D12CachedRiggedSlice& rSlice, U32 idxLimit) noexcept
    {
        if (!firedodo_d3d12_shadow_opt::skinnedShadowLodEnabled() ||
            rSlice.riggedShadowIdxCount >= 3u ||
            rSlice.riggedShadowLodTried ||
            rSlice.riggedArenaGeneration != sRiggedBindArenaGeneration ||
            rSlice.genLodLevel != 0u ||
            rSlice.genLodKey == 0u ||
            !rSlice.subBatches.empty() ||
            rSlice.emittedIndexCount < 180u ||
            rSlice.vCount < 3u ||
            sBakeRedirect.active)
        {
            return;
        }
        namespace genlod = firedodo_d3d12_avatar_generated_lod;
        const U32 sourceTris = rSlice.emittedIndexCount / 3u;
        auto lookup = genlod::lookupSlice(rSlice.genLodKey, 2u, sourceTris, frameNum);
        if (lookup.state == genlod::EntryState::Missing || lookup.state == genlod::EntryState::Pending)
        {
            return;
        }
        rSlice.riggedShadowLodTried = true;
        if (lookup.state != genlod::EntryState::Ready)
        {
            return;
        }
        const bool hasL1 = (lookup.levelTriangles[1] > 0u && lookup.levelTriangles[1] < sourceTris);
        const bool hasL2 = (lookup.levelTriangles[2] > 0u && lookup.levelTriangles[2] < sourceTris);
        const bool hasL3 = (lookup.levelTriangles[3] > 0u && lookup.levelTriangles[3] < sourceTris);
        const std::uint8_t chosenLod = firedodo_d3d12_shadow_opt::chooseRiggedShadowLodLevel(0u, hasL1, hasL2, hasL3);
        if (chosenLod == 0u)
        {
            return;
        }
        if (chosenLod != 2u)
        {
            lookup = genlod::lookupSlice(rSlice.genLodKey, chosenLod, sourceTris, frameNum);
            if (lookup.state != genlod::EntryState::Ready)
            {
                return;
            }
        }
        static thread_local std::vector<U32> sRiggedShadowRemapScratch;
        if (!firedodo_d3d12_shadow_opt::remapCoarserRiggedLodIndicesToSourceSpace(
                rSlice.vCount,
                rSlice.emittedIndexCount,
                lookup.view.keptCount,
                lookup.view.kept16,
                lookup.view.kept32,
                lookup.view.indexCount,
                lookup.view.indices16,
                lookup.view.indices32,
                sRiggedShadowRemapScratch) ||
            sRiggedShadowRemapScratch.size() < 3u)
        {
            return;
        }
        const U32 wantShadowIdx = static_cast<U32>(sRiggedShadowRemapScratch.size());
        const U32 effBindIdxCap = riggedArenaEffectiveIndexCap();
        const U32 effLimit = (idxLimit > 0u) ? idxLimit : effBindIdxCap;
        U32 allocShadowFirstIdx = 0u;
        if (!allocRetiredRiggedArenaSpanLowestOffsetOrBump(
                sRiggedBindFreeIdxSpans,
                sRiggedBindArenaTotalIndices,
                effBindIdxCap,
                wantShadowIdx,
                allocShadowFirstIdx,
                sRiggedBindArenaDeadIndices,
                frameNum,
                effLimit))
        {
            return;
        }
        const U32 srcDeltaIdxOff = static_cast<U32>(sRiggedBindArenaDeltaIndices.size());
        sRiggedBindArenaDeltaIndices.insert(
            sRiggedBindArenaDeltaIndices.end(),
            sRiggedShadowRemapScratch.begin(),
            sRiggedShadowRemapScratch.end());
        appendCoalescedRiggedCopySpanImpl(sRiggedBindCopyIdxSpans, allocShadowFirstIdx, srcDeltaIdxOff, wantShadowIdx);
        rSlice.riggedShadowFirstIdx = allocShadowFirstIdx;
        rSlice.riggedShadowIdxCount = wantShadowIdx;
        firedodo_d3d12_shadow_opt::sShadowOptTelemetry.riggedShadowLodSlicesBuilt.fetch_add(1u, std::memory_order_relaxed);
        firedodo_d3d12_shadow_opt::sShadowOptTelemetry.riggedShadowLodMainTris.fetch_add(sourceTris, std::memory_order_relaxed);
        firedodo_d3d12_shadow_opt::sShadowOptTelemetry.riggedShadowLodShadowTris.fetch_add(wantShadowIdx / 3u, std::memory_order_relaxed);
    }

    void SceneGBufferRecorder::populateRiggedDrawMetadata(
        D3D12NativeMeshDrawItem& draw,
        const LLVOAvatar* av,
        U32 fallbackAvId,
        bool setRiggedMatFlag) noexcept
    {
        const U32 avId = (av && !av->isDead()) ? static_cast<U32>(av->getLocalID()) : fallbackAvId;
        draw.riggedAvatarId = avId;
        if (setRiggedMatFlag)
        {
            draw.materialFlags |= 128u;
        }
        if (draw.pipelineKind == 2u)
        {
            draw.riggedSubmeshOrder = ++sAvatarRiggedSubmeshCounter[avId];
            if (av && !av->isDead())
            {
                static thread_local U32 sLastRigMetaFrame = 0xFFFFFFFFu;
                static thread_local const LLVOAvatar* sLastRigMetaAv = nullptr;
                static thread_local LLVector3 sLastRigMetaPos;
                static thread_local bool sLastRigMetaPosValid = false;
                if (sLastRigMetaFrame != frameNum || sLastRigMetaAv != av)
                {
                    sLastRigMetaFrame = frameNum;
                    sLastRigMetaAv = av;
                    LLVector3 avRootWorld = av->getRenderPosition();
                    if (!std::isfinite(avRootWorld.mV[0]) ||
                        !std::isfinite(avRootWorld.mV[1]) ||
                        !std::isfinite(avRootWorld.mV[2]))
                    {
                        avRootWorld = av->getPositionAgent();
                    }
                    sLastRigMetaPosValid =
                        std::isfinite(avRootWorld.mV[0]) &&
                        std::isfinite(avRootWorld.mV[1]) &&
                        std::isfinite(avRootWorld.mV[2]);
                    sLastRigMetaPos = avRootWorld;
                }
                if (sLastRigMetaPosValid)
                {
                    draw.riggedSortAnchorCamRel[0] = sLastRigMetaPos.mV[0] - camOriginArr[0];
                    draw.riggedSortAnchorCamRel[1] = sLastRigMetaPos.mV[1] - camOriginArr[1];
                    draw.riggedSortAnchorCamRel[2] = sLastRigMetaPos.mV[2] - camOriginArr[2];
                    draw.hasRiggedSortAnchor = true;
                }
            }
        }
    }

    bool SceneGBufferRecorder::canAdmitSliceToStaticArena(const StaticVboSlice& s) noexcept
    {
        // BUG-08: Escalating settle cooldown prevents repeatedly-mutating flexi/wind/animated VBOs
        // from re-entering the Static Arena every 3 frames (2.5-4.3 MB/frame staticDeltaKB + BLAS churn),
        // while keeping 1-2 mutation initial LOD settles at the fast 3-frame threshold.
        const U32 vboSettleFrames = (s.vboMutationCount <= 2u) ? 3u
            : ((s.vboMutationCount <= 5u) ? 30u : 180u);
        const U32 uvSettleFrames = (s.uvXformChangeCount <= 2u) ? 3u
            : ((s.uvXformChangeCount <= 5u) ? 30u : 180u);
        const bool vboReady = (s.vboMutationCount == 0u) ||
            (frameNum >= s.lastMutatedFrame && (frameNum - s.lastMutatedFrame) >= vboSettleFrames);
        const bool uvReady = (s.uvXformChangeCount == 0u) ||
            (frameNum >= s.lastUvChangeFrame && (frameNum - s.lastUvChangeFrame) >= uvSettleFrames);
        return vboReady && uvReady;
    }

    bool SceneGBufferRecorder::markVbRangeHidden(const LLVertexBuffer* vb, U32 vStart, U32 vEnd)
    {
        if (!vb || vEnd < vStart) return false;
        firedodoPinVboPreventColdCpuEvictionWithReason(vb, LLVertexBuffer::COLD_PIN_HIDDEN_VERTS);
        const S32* prevHeadPtr = hiddenVbIntervalHeads.findPtr(vb);
        const S32 prevHead = prevHeadPtr ? *prevHeadPtr : -1;
        for (S32 idx = prevHead; idx >= 0; idx = hiddenVbIntervalNodes[static_cast<std::size_t>(idx)].nextIdx)
        {
            const auto& iv = hiddenVbIntervalNodes[static_cast<std::size_t>(idx)];
            if (iv.vStart == vStart && iv.vEnd == vEnd)
            {
                return true;
            }
        }
        const S32 newIdx = static_cast<S32>(hiddenVbIntervalNodes.size());
        hiddenVbIntervalNodes.push_back(RenderedVbIntervalNode{vStart, vEnd, 0u, prevHead});
        hiddenVbIntervalHeads.set(vb, newIdx);
        return true;
    }

    bool SceneGBufferRecorder::isVertexHidden(const LLVertexBuffer* vb, U32 vIdx)
    {
        const S32* headPtr = hiddenVbIntervalHeads.findPtr(vb);
        for (S32 idx = headPtr ? *headPtr : -1; idx >= 0; idx = hiddenVbIntervalNodes[static_cast<std::size_t>(idx)].nextIdx)
        {
            const auto& iv = hiddenVbIntervalNodes[static_cast<std::size_t>(idx)];
            if (vIdx >= iv.vStart && vIdx <= iv.vEnd)
            {
                return true;
            }
        }
        return false;
    }

    float SceneGBufferRecorder::computeDrawInfoCamDistSqAndRadius(
        const LLDrawInfo* info,
        const std::array<float, 3>& camOrigin,
        float& outWorldRadius,
        const FastDrawInfoSliceDesc** outFastDesc)
    {
        outWorldRadius = 1.0f;
        if (outFastDesc)
        {
            *outFastDesc = nullptr;
        }
        if (!info)
        {
            return 0.0f;
        }
        static thread_local const LLDrawInfo* sLastDistInfo = nullptr;
        static thread_local U32 sLastDistFrame = 0u;
        static thread_local float sLastDistSq = 0.0f;
        static thread_local float sLastWorldRadius = 1.0f;
        if (info == sLastDistInfo && frameNum == sLastDistFrame && outFastDesc == nullptr)
        {
            outWorldRadius = sLastWorldRadius;
            return sLastDistSq;
        }
        const LLVertexBuffer* curVbPtr = info->mVertexBuffer.get();
        const U32 trimmedICount = (static_cast<U32>(info->mCount) / 3u) * 3u;
        const FastDrawInfoSliceDesc* fastDesc = findFastDrawInfoDescLockFree(info);
        if (outFastDesc)
        {
            *outFastDesc = fastDesc;
        }
        if (fastDesc != nullptr &&
            fastDesc->vb == curVbPtr &&
            fastDesc->vStart == info->mStart &&
            fastDesc->vEnd == info->mEnd &&
            fastDesc->iCount == trimmedICount &&
            fastDesc->iOffset == info->mOffset)
        {
            const F32* mm = info->mModelMatrix ? &info->mModelMatrix->mMatrix[0][0] : nullptr;
            const RenderedPbrWorldBox wb = computeWorldBoxFromLocalExtents(
                fastDesc->localMinE, fastDesc->localMaxE, mm);
            float distSq = 0.0f;
            if (info->mFullbright && mm == nullptr && !texResolverPtr->activeDrawIsParticle)
            {
                const float qx = (std::floor((0.5f * (wb.minW[0] + wb.maxW[0])) * (1.0f / 16.0f)) + 0.5f) * 16.0f;
                const float qy = (std::floor((0.5f * (wb.minW[1] + wb.maxW[1])) * (1.0f / 16.0f)) + 0.5f) * 16.0f;
                const float qz = (std::floor((0.5f * (wb.minW[2] + wb.maxW[2])) * (1.0f / 16.0f)) + 0.5f) * 16.0f;
                const float dx = camOrigin[0] - qx;
                const float dy = camOrigin[1] - qy;
                const float dz = camOrigin[2] - qz;
                distSq = dx * dx + dy * dy + dz * dz;
            }
            else
            {
                const float cx = std::clamp(camOrigin[0], wb.minW[0], wb.maxW[0]);
                const float cy = std::clamp(camOrigin[1], wb.minW[1], wb.maxW[1]);
                const float cz = std::clamp(camOrigin[2], wb.minW[2], wb.maxW[2]);
                const float dx = camOrigin[0] - cx;
                const float dy = camOrigin[1] - cy;
                const float dz = camOrigin[2] - cz;
                distSq = dx * dx + dy * dy + dz * dz;
            }
            if (mm == nullptr && fastDesc->worldRadius > 0.0f)
            {
                outWorldRadius = fastDesc->worldRadius;
            }
            else
            {
                const float hx = 0.5f * std::max(0.0f, wb.maxW[0] - wb.minW[0]);
                const float hy = 0.5f * std::max(0.0f, wb.maxW[1] - wb.minW[1]);
                const float hz = 0.5f * std::max(0.0f, wb.maxW[2] - wb.minW[2]);
                outWorldRadius = std::max(0.15f, std::sqrt(hx * hx + hy * hy + hz * hz));
            }
            sLastDistInfo = info;
            sLastDistFrame = frameNum;
            sLastDistSq = distSq;
            sLastWorldRadius = outWorldRadius;
            return distSq;
        }

        uint64_t curVboSerial = 0u;
        uint32_t curVboEpoch = 0u;
        queryVboSerialAndEpochCached(curVbPtr, curVboSerial, curVboEpoch);

        const std::uint64_t h = hashDrawInfoPtr64(info);
        const std::size_t shardIdx = static_cast<std::size_t>(h & (kDrawInfoCacheShardCount - 1u));
        const std::size_t setIdx = static_cast<std::size_t>((h >> 6u) & (kDrawInfoBoundsSetsPerShard - 1u));
        auto& shard = drawInfoCacheShards()[shardIdx];
        {
            std::lock_guard<std::mutex> lock(shard.mutex);
            auto* existing = findDrawInfoBoundsInSetLocked(shard.boundsSets[setIdx], info);
            const bool vboUnmappedFallbackOk =
                (curVbPtr == nullptr || !curVbPtr->hasDataType(LLVertexBuffer::TYPE_VERTEX) || !curVbPtr->getMappedData());
            if (existing &&
                existing->hasLocalBounds &&
                existing->vb == curVbPtr &&
                existing->vboSerial == curVboSerial &&
                (existing->vboEpoch == curVboEpoch || vboUnmappedFallbackOk) &&
                existing->vStart == info->mStart &&
                existing->vEnd == info->mEnd &&
                existing->iCount == info->mCount &&
                existing->iOffset == info->mOffset)
            {
                existing->lastUsedFrame = frameNum;
                bool worldBoxRecomputed = false;
                if (!existing->hasWorldBox || existing->lastValidatedFrame != frameNum)
                {
                    const F32* mm = info->mModelMatrix ? &info->mModelMatrix->mMatrix[0][0] : nullptr;
                    updateDrawInfoEntryWorldTransform(*existing, mm, frameNum, worldBoxRecomputed);
                }
                outWorldRadius = std::max(0.15f, existing->worldRadius);
                if (!texResolverPtr->activeDrawIsParticle && !worldBoxRecomputed && existing->lastDistFrame != 0u &&
                    (frameNum == existing->lastDistFrame ||
                     (frameNum <= existing->lastDistFrame + 4u &&
                      std::fabs(camOrigin[0] - existing->lastDistCamOrigin[0]) <= 0.15f &&
                      std::fabs(camOrigin[1] - existing->lastDistCamOrigin[1]) <= 0.15f &&
                      std::fabs(camOrigin[2] - existing->lastDistCamOrigin[2]) <= 0.15f)))
                {
                    const float cachedSq = existing->cachedDistSq;
                    sLastDistInfo = info;
                    sLastDistFrame = frameNum;
                    sLastDistSq = cachedSq;
                    sLastWorldRadius = outWorldRadius;
                    return cachedSq;
                }
                float distSq = 0.0f;
                if (info->mFullbright && info->mModelMatrix == nullptr && !texResolverPtr->activeDrawIsParticle)
                {
                    const float qx = (std::floor((0.5f * (existing->worldMinE[0] + existing->worldMaxE[0])) * (1.0f / 16.0f)) + 0.5f) * 16.0f;
                    const float qy = (std::floor((0.5f * (existing->worldMinE[1] + existing->worldMaxE[1])) * (1.0f / 16.0f)) + 0.5f) * 16.0f;
                    const float qz = (std::floor((0.5f * (existing->worldMinE[2] + existing->worldMaxE[2])) * (1.0f / 16.0f)) + 0.5f) * 16.0f;
                    const float dx = camOrigin[0] - qx;
                    const float dy = camOrigin[1] - qy;
                    const float dz = camOrigin[2] - qz;
                    distSq = dx * dx + dy * dy + dz * dz;
                }
                else
                {
                    const float cx = std::clamp(camOrigin[0], existing->worldMinE[0], existing->worldMaxE[0]);
                    const float cy = std::clamp(camOrigin[1], existing->worldMinE[1], existing->worldMaxE[1]);
                    const float cz = std::clamp(camOrigin[2], existing->worldMinE[2], existing->worldMaxE[2]);
                    const float dx = camOrigin[0] - cx;
                    const float dy = camOrigin[1] - cy;
                    const float dz = camOrigin[2] - cz;
                    distSq = dx * dx + dy * dy + dz * dz;
                }
                existing->lastDistFrame = frameNum;
                existing->cachedDistSq = distSq;
                existing->lastDistCamOrigin = {camOrigin[0], camOrigin[1], camOrigin[2]};
                sLastDistInfo = info;
                sLastDistFrame = frameNum;
                sLastDistSq = distSq;
                sLastWorldRadius = outWorldRadius;
                return distSq;
            }
        }

        // Safe non-culling fallback when VBO CPU positions are unavailable:
        // NEVER treat info->mModelMatrix (which for static SL world objects is &region->mRenderMatrix at sea-level z=0!)
        // or 1e12f as object center, or skyboxes at z=2004m get falsely distance-culled!
        auto resolveSafeFallbackDistSq = [&]() -> float {
            if (info->mFiredodoOwnerID.notNull())
            {
                if (LLViewerObject* ownerObj = gObjectList.findObject(info->mFiredodoOwnerID); ownerObj && !ownerObj->isDead())
                {
                    if (LLDrawable* dr = ownerObj->mDrawable.get(); dr && !dr->isDead())
                    {
                        const LLVector4a* dExt = dr->getSpatialExtents();
                        if (dExt)
                        {
                            const F32* bMin = dExt[0].getF32ptr();
                            const F32* bMax = dExt[1].getF32ptr();
                            if (bMin && bMax &&
                                std::isfinite(bMin[0]) && std::isfinite(bMin[1]) && std::isfinite(bMin[2]) &&
                                std::isfinite(bMax[0]) && std::isfinite(bMax[1]) && std::isfinite(bMax[2]) &&
                                bMin[0] <= bMax[0] && bMin[1] <= bMax[1] && bMin[2] <= bMax[2])
                            {
                                const float hx = 0.5f * (bMax[0] - bMin[0]);
                                const float hy = 0.5f * (bMax[1] - bMin[1]);
                                const float hz = 0.5f * (bMax[2] - bMin[2]);
                                outWorldRadius = std::max(0.15f, std::sqrt(hx * hx + hy * hy + hz * hz));
                                const float cx = std::clamp(camOrigin[0], bMin[0], bMax[0]);
                                const float cy = std::clamp(camOrigin[1], bMin[1], bMax[1]);
                                const float cz = std::clamp(camOrigin[2], bMin[2], bMax[2]);
                                const float dx = camOrigin[0] - cx;
                                const float dy = camOrigin[1] - cy;
                                const float dz = camOrigin[2] - cz;
                                return dx * dx + dy * dy + dz * dz;
                            }
                        }
                        if (LLSpatialGroup* sg = dr->getSpatialGroup(); sg && !sg->isDead())
                        {
                            const LLVector4a* sgExt = sg->getExtents();
                            if (sgExt)
                            {
                                const F32* bMin = sgExt[0].getF32ptr();
                                const F32* bMax = sgExt[1].getF32ptr();
                                if (bMin && bMax &&
                                    std::isfinite(bMin[0]) && std::isfinite(bMin[1]) && std::isfinite(bMin[2]) &&
                                    std::isfinite(bMax[0]) && std::isfinite(bMax[1]) && std::isfinite(bMax[2]) &&
                                    bMin[0] <= bMax[0] && bMin[1] <= bMax[1] && bMin[2] <= bMax[2])
                                {
                                    const float hx = 0.5f * (bMax[0] - bMin[0]);
                                    const float hy = 0.5f * (bMax[1] - bMin[1]);
                                    const float hz = 0.5f * (bMax[2] - bMin[2]);
                                    outWorldRadius = std::max(0.5f, std::sqrt(hx * hx + hy * hy + hz * hz));
                                    const float cx = std::clamp(camOrigin[0], bMin[0], bMax[0]);
                                    const float cy = std::clamp(camOrigin[1], bMin[1], bMax[1]);
                                    const float cz = std::clamp(camOrigin[2], bMin[2], bMax[2]);
                                    const float dx = camOrigin[0] - cx;
                                    const float dy = camOrigin[1] - cy;
                                    const float dz = camOrigin[2] - cz;
                                    return dx * dx + dy * dy + dz * dz;
                                }
                            }
                        }
                    }
                    const LLVector3 objPos = ownerObj->getRenderPosition();
                    if (std::isfinite(objPos.mV[0]) && std::isfinite(objPos.mV[1]) && std::isfinite(objPos.mV[2]))
                    {
                        const LLVector3 sc = ownerObj->getScale();
                        const float rad = std::max(0.5f, 0.5f * sc.length());
                        outWorldRadius = std::isfinite(rad) ? rad : 2.0f;
                        const float rawDist = (LLVector3(camOrigin.data()) - objPos).length();
                        const float effDist = std::max(0.0f, rawDist - outWorldRadius);
                        return std::isfinite(effDist) ? (effDist * effDist) : 0.0f;
                    }
                }
            }
            outWorldRadius = std::max(outWorldRadius, 4.0f);
            return 0.0f;
        };

        if (!info->mVertexBuffer.notNull())
        {
            return resolveSafeFallbackDistSq();
        }
        LLVertexBuffer* vb = info->mVertexBuffer.get();
        if (!vb->hasDataType(LLVertexBuffer::TYPE_VERTEX) || !vb->getMappedData())
        {
            return resolveSafeFallbackDistSq();
        }
        const U32 numVertsTotal = vb->getNumVerts();
        const U32 vStart = info->mStart;
        const U32 vEnd = info->mEnd;
        if (vStart >= numVertsTotal || vEnd >= numVertsTotal || vEnd < vStart)
        {
            return resolveSafeFallbackDistSq();
        }
        const LLVector4a* posBase = reinterpret_cast<const LLVector4a*>(
            vb->getMappedData() + vb->getOffset(LLVertexBuffer::TYPE_VERTEX));
        if (!posBase)
        {
            return resolveSafeFallbackDistSq();
        }
        const U32 span = (vEnd - vStart) + 1u;
        float lMinX = 1e30f, lMinY = 1e30f, lMinZ = 1e30f;
        float lMaxX = -1e30f, lMaxY = -1e30f, lMaxZ = -1e30f;
        bool anyValid = false;
        auto sampleLocalVertex = [&](U32 vi) {
            const F32* p = posBase[vi].getF32ptr();
            if (!p || !std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2]))
            {
                return;
            }
            lMinX = std::min(lMinX, p[0]);
            lMinY = std::min(lMinY, p[1]);
            lMinZ = std::min(lMinZ, p[2]);
            lMaxX = std::max(lMaxX, p[0]);
            lMaxY = std::max(lMaxY, p[1]);
            lMaxZ = std::max(lMaxZ, p[2]);
            anyValid = true;
        };
        const U32 step = (span <= 256u) ? 1u : std::max<U32>(1u, span / 64u);
        for (U32 vi = vStart; vi <= vEnd; vi += step)
        {
            sampleLocalVertex(vi);
        }
        if (step > 1u)
        {
            sampleLocalVertex(vEnd);
        }
        if (!anyValid)
        {
            return resolveSafeFallbackDistSq();
        }
        FiredodoDrawInfoExtentsEntry newExt{};
        newExt.key = info;
        newExt.vb = vb;
        newExt.vboSerial = curVboSerial;
        newExt.vboEpoch = curVboEpoch;
        newExt.vStart = info->mStart;
        newExt.vEnd = info->mEnd;
        newExt.iCount = info->mCount;
        newExt.iOffset = info->mOffset;
        newExt.hasLocalBounds = true;
        newExt.minE = {lMinX, lMinY, lMinZ};
        newExt.maxE = {lMaxX, lMaxY, lMaxZ};
        const F32* mm = info->mModelMatrix ? &info->mModelMatrix->mMatrix[0][0] : nullptr;
        bool dummyRecomp = false;
        updateDrawInfoEntryWorldTransform(newExt, mm, frameNum, dummyRecomp);
        outWorldRadius = std::max(0.15f, newExt.worldRadius);
        float distSq = 0.0f;
        if (info->mFullbright && mm == nullptr && !texResolverPtr->activeDrawIsParticle)
        {
            const float qx = (std::floor((0.5f * (newExt.worldMinE[0] + newExt.worldMaxE[0])) * (1.0f / 16.0f)) + 0.5f) * 16.0f;
            const float qy = (std::floor((0.5f * (newExt.worldMinE[1] + newExt.worldMaxE[1])) * (1.0f / 16.0f)) + 0.5f) * 16.0f;
            const float qz = (std::floor((0.5f * (newExt.worldMinE[2] + newExt.worldMaxE[2])) * (1.0f / 16.0f)) + 0.5f) * 16.0f;
            const float dx = camOrigin[0] - qx;
            const float dy = camOrigin[1] - qy;
            const float dz = camOrigin[2] - qz;
            distSq = dx * dx + dy * dy + dz * dz;
        }
        else
        {
            const float cx = std::clamp(camOrigin[0], newExt.worldMinE[0], newExt.worldMaxE[0]);
            const float cy = std::clamp(camOrigin[1], newExt.worldMinE[1], newExt.worldMaxE[1]);
            const float cz = std::clamp(camOrigin[2], newExt.worldMinE[2], newExt.worldMaxE[2]);
            const float dx = camOrigin[0] - cx;
            const float dy = camOrigin[1] - cy;
            const float dz = camOrigin[2] - cz;
            distSq = dx * dx + dy * dy + dz * dz;
        }
        if (lMinX >= -1e6f && lMinY >= -1e6f && lMinZ >= -1e6f &&
            lMaxX <= 1e6f && lMaxY <= 1e6f && lMaxZ <= 1e6f &&
            (lMaxX > lMinX || lMaxY > lMinY || lMaxZ > lMinZ))
        {
            newExt.lastUsedFrame = frameNum;
            newExt.lastDistFrame = frameNum;
            newExt.cachedDistSq = distSq;
            newExt.lastDistCamOrigin = {camOrigin[0], camOrigin[1], camOrigin[2]};
            std::lock_guard<std::mutex> lock(shard.mutex);
            auto& slot = allocateDrawInfoBoundsSlotLocked(shard.boundsSets[setIdx], info);
            slot = newExt;
        }
        sLastDistInfo = info;
        sLastDistFrame = frameNum;
        sLastDistSq = distSq;
        sLastWorldRadius = outWorldRadius;
        return distSq;
    }

    float SceneGBufferRecorder::computeDrawInfoCamDistSq(const LLDrawInfo* info, const std::array<float, 3>& camOrigin)
    {
        float dummyRad = 1.0f;
        return computeDrawInfoCamDistSqAndRadius(info, camOrigin, dummyRad, nullptr);
    }

    bool SceneGBufferRecorder::staticArenaDescIsLive(const FastDrawInfoSliceDesc* desc) noexcept
    {
        if (!desc) return false;
        const auto it = staticVboSliceCache.find(desc->sliceCacheKey);
        if (it == staticVboSliceCache.end()) return false;
        const StaticVboSlice& slice = it->second;
        return slice.arenaGeneration == desc->arenaGeneration &&
            slice.dxrRangeRevision == desc->dxrRangeRevision &&
            slice.vboSerial == desc->vboSerial && slice.vboEpoch == desc->vboEpoch &&
            slice.arenaBaseVert == desc->arenaBaseVert &&
            slice.arenaFirstIdx == desc->arenaFirstIdx &&
            slice.vStart == desc->vStart && slice.vEnd == desc->vEnd &&
            slice.iOffset == desc->iOffset && slice.iCount == desc->iCount &&
            slice.emittedIndexCount == desc->emittedIndexCount;
    }

    void SceneGBufferRecorder::noteRiggedBindArenaSliceDead(
        D3D12CachedRiggedSlice& deadSlice, U32 retiredAtFrame, bool deferSpanCleanup) noexcept
    {
        deadSlice.lastImpostorBindBakeFrame = 0u;
        if (deadSlice.riggedArenaGeneration == sRiggedBindArenaGeneration && deadSlice.emittedIndexCount >= 3u)
        {
            if (deadSlice.vCount > 0u)
            {
                sRiggedBindArenaDeadVerts = std::min<U32>(
                    sRiggedBindArenaTotalVerts,
                    sRiggedBindArenaDeadVerts + deadSlice.vCount);
                sRiggedBindFreeVertSpans.push_back(RetiredRiggedArenaSpan{
                    deadSlice.riggedArenaBaseVert,
                    deadSlice.vCount,
                    retiredAtFrame});
            }
            sRiggedBindArenaDeadIndices = std::min<U32>(
                sRiggedBindArenaTotalIndices,
                sRiggedBindArenaDeadIndices + deadSlice.emittedIndexCount);
            sRiggedBindFreeIdxSpans.push_back(RetiredRiggedArenaSpan{
                deadSlice.riggedArenaFirstIdx,
                deadSlice.emittedIndexCount,
                retiredAtFrame});
            if (deadSlice.riggedShadowIdxCount >= 3u)
            {
                sRiggedBindArenaDeadIndices = std::min<U32>(
                    sRiggedBindArenaTotalIndices,
                    sRiggedBindArenaDeadIndices + deadSlice.riggedShadowIdxCount);
                sRiggedBindFreeIdxSpans.push_back(RetiredRiggedArenaSpan{
                    deadSlice.riggedShadowFirstIdx,
                    deadSlice.riggedShadowIdxCount,
                    retiredAtFrame});
                deadSlice.riggedShadowFirstIdx = 0u;
                deadSlice.riggedShadowIdxCount = 0u;
                deadSlice.riggedShadowLodTried = false;
            }
            deadSlice.riggedArenaGeneration = 0u;
            deadSlice.emittedIndexCount = 0u;
            if (!deferSpanCleanup)
            {
                trimTrailingFreeRiggedArenaSpansImpl(
                    sRiggedBindFreeVertSpans, sRiggedBindArenaTotalVerts, sRiggedBindArenaDeadVerts, frameNum);
                trimTrailingFreeRiggedArenaSpansImpl(
                    sRiggedBindFreeIdxSpans, sRiggedBindArenaTotalIndices, sRiggedBindArenaDeadIndices, frameNum);
            }
        }
        if (deadSlice.skinnedArenaGeneration == sRiggedBindArenaGeneration &&
            deadSlice.persistentSkinnedVertCount > 0u)
        {
            sSkinnedOutputArenaDeadVerts = std::min<U32>(
                sSkinnedOutputArenaTotalVerts,
                sSkinnedOutputArenaDeadVerts + deadSlice.persistentSkinnedVertCount);
            sSkinnedOutputFreeSpans.push_back(RetiredRiggedArenaSpan{
                deadSlice.persistentSkinnedBaseVert,
                deadSlice.persistentSkinnedVertCount,
                retiredAtFrame});
            deadSlice.skinnedArenaGeneration = 0u;
            deadSlice.persistentSkinnedVertCount = 0u;
            deadSlice.lastGpuSkinnedFrame = 0u;
            deadSlice.usePreviousSkinnedPosition = false;
            if (!deferSpanCleanup)
            {
                trimTrailingFreeRiggedArenaSpansImpl(
                    sSkinnedOutputFreeSpans, sSkinnedOutputArenaTotalVerts, sSkinnedOutputArenaDeadVerts, frameNum);
            }
        }
    }

    bool SceneGBufferRecorder::releaseSlicePersistentSkinnedSlot(D3D12CachedRiggedSlice& rSlice, U32 retiredAtFrame) noexcept
    {
        if (rSlice.skinnedArenaGeneration == sRiggedBindArenaGeneration &&
            rSlice.persistentSkinnedVertCount > 0u)
        {
            sSkinnedOutputArenaDeadVerts = std::min<U32>(
                sSkinnedOutputArenaTotalVerts,
                sSkinnedOutputArenaDeadVerts + rSlice.persistentSkinnedVertCount);
            sSkinnedOutputFreeSpans.push_back(RetiredRiggedArenaSpan{
                rSlice.persistentSkinnedBaseVert,
                rSlice.persistentSkinnedVertCount,
                retiredAtFrame});
            rSlice.skinnedArenaGeneration = 0u;
            rSlice.persistentSkinnedVertCount = 0u;
            rSlice.lastGpuSkinnedFrame = 0u;
            rSlice.lastGpuSkinnedPoseHash = 0u;
            rSlice.usePreviousSkinnedPosition = false;
            return true;
        }
        return false;
    }

    bool SceneGBufferRecorder::hasRecentImpostorBindBake(const D3D12CachedRiggedSlice& slice) noexcept
    {
        return kImpostorBindRetentionBytes > 0u &&
            slice.lastImpostorBindBakeFrame != 0u &&
            frameNum - slice.lastImpostorBindBakeFrame <= kImpostorBindRetentionFrames &&
            slice.riggedArenaGeneration == sRiggedBindArenaGeneration && slice.emittedIndexCount >= 3u;
    }

    void SceneGBufferRecorder::rememberBindRetirement(
        U64 key, const D3D12CachedRiggedSlice& slice, RiggedBindMiss reason,
        RiggedBindPressure pressure) noexcept
    {
        if (bindMissHistory && slice.riggedArenaGeneration != 0u && slice.emittedIndexCount >= 3u)
        {
            bindMissHistory->remember(
                key, slice.vboSerial, slice.bindDiagnosticOwner, slice.vboEpoch, frameNum, {reason, pressure});
        }
    }

    RiggedBindMiss SceneGBufferRecorder::unleasedBindReason(const D3D12CachedRiggedSlice& slice) noexcept
    {
        if (slice.lastImpostorBindBakeFrame != 0u)
        {
            return frameNum - slice.lastImpostorBindBakeFrame > kImpostorBindRetentionFrames
                ? RiggedBindMiss::Expired : RiggedBindMiss::Other;
        }
        return slice.bindTextureWaitObserved ? RiggedBindMiss::TextureWaiting : RiggedBindMiss::Other;
    }

    void SceneGBufferRecorder::evictIdleRiggedSlicesForArenaSpace(
        const D3D12CachedRiggedSlice* protectedSlice,
        RiggedBindPressure pressure,
        U32 targetFreeBindVerts,
        U32 targetFreeBindIndices,
        U32 targetFreeSkinnedVerts) noexcept
    {
        static thread_local std::uint64_t sRiggedEvictNoProgressArenaGen = 0u;
        const U32 noProgressWindowFrames = gHeadlessClient ? 1u : 8u;
        if (sRiggedEvictNoProgressFrame != 0u &&
            frameNum >= sRiggedEvictNoProgressFrame &&
            (frameNum - sRiggedEvictNoProgressFrame) < noProgressWindowFrames &&
            sRiggedEvictNoProgressEpoch == sRiggedSliceEraseEpoch &&
            sRiggedEvictNoProgressArenaGen == sRiggedBindArenaGeneration)
        {
            return;
        }
        if (targetFreeBindVerts == 0u && targetFreeBindIndices == 0u && targetFreeSkinnedVerts == 0u &&
            (sPendingBatchCommitEvictVerts > 0u || sPendingBatchCommitEvictIndices > 0u || sPendingBatchCommitEvictSkinned > 0u))
        {
            targetFreeBindVerts = sPendingBatchCommitEvictVerts;
            targetFreeBindIndices = sPendingBatchCommitEvictIndices;
            targetFreeSkinnedVerts = sPendingBatchCommitEvictSkinned;
            sPendingBatchCommitEvictVerts = 0u;
            sPendingBatchCommitEvictIndices = 0u;
            sPendingBatchCommitEvictSkinned = 0u;
        }
        constexpr U64 kIdleEvictThresholdFrames = 180u;
        const bool hasSurgicalTarget =
            (targetFreeBindVerts > 0u) || (targetFreeBindIndices > 0u) || (targetFreeSkinnedVerts > 0u);
        U64 freedBindVerts = 0u;
        U64 freedBindIndices = 0u;
        U64 freedSkinnedVerts = 0u;
        auto targetsSatisfied = [&]() noexcept -> bool {
            return freedBindVerts >= targetFreeBindVerts &&
                   freedBindIndices >= targetFreeBindIndices &&
                   freedSkinnedVerts >= targetFreeSkinnedVerts;
        };
        // Round 24: slices the last pass kept for a near 3D owner / a staged first bake.
        // Round 25: and slices it released from that protection as replaced copies.
        U32 passKeptNear = 0u;
        U32 passKeptStaged = 0u;
        U32 passReplaced = 0u;
        // Round 25: newest 3D draw frame of each owner over its cached slices (isReplacedRigSlice).
        static thread_local std::unordered_map<U32, U32> sOwnerNewestLive3D;
        sOwnerNewestLive3D.clear();
        for (const auto& entry : sRiggedSliceCache)
        {
            const auto& cached = entry.second;
            if (!cached.isSelfOwner && cached.ownerAvatarLocalId != 0u && cached.lastLive3DFrame != 0u)
            {
                U32& newest = sOwnerNewestLive3D[cached.ownerAvatarLocalId];
                newest = std::max(newest, cached.lastLive3DFrame);
            }
        }
        const auto ownerNewestLive3D = [](U32 owner) noexcept -> U32 {
            const auto it = sOwnerNewestLive3D.find(owner);
            return it != sOwnerNewestLive3D.end() ? it->second : 0u;
        };
        auto runEvictPass = [&](bool allowRecentOrShortIdleFallback, bool allowAnyOffFrustumFallback = false) noexcept -> U32 {
            struct EvictCand
            {
                U64 key = 0u;
                float rankDistSq = 1.0e12f;
                U32 lastUsedFrame = 0u;
                bool isOffFrustumNear3D = false;
                bool isCompletedImpostor = false;
                bool isReplaced = false; // Round 25
                bool matureNow = false;  // Round 49: immediately allocatable spans first
            };
            static thread_local std::vector<EvictCand> sEvictCands;
            sEvictCands.clear();
            passKeptNear = 0u;
            passKeptStaged = 0u;
            passReplaced = 0u;
            for (auto itIdle = sRiggedSliceCache.begin(); itIdle != sRiggedSliceCache.end(); ++itIdle)
            {
                auto& slice = itIdle->second;
                if (&slice == protectedSlice)
                {
                    continue;
                }
                float ownerDistSq = 1.0e12f;
                bool isOffFrustumNear3D = false;
                bool isCompletedImpostor = false;
                const FrameAvatarDecisionEntry* keepOwner = nullptr; // Round 24
                const bool skinnedResident = slice.riggedArenaGeneration == sRiggedBindArenaGeneration &&
                    slice.skinnedArenaGeneration == sRiggedBindArenaGeneration && slice.emittedIndexCount >= 3u &&
                    slice.vCount >= 3u && slice.persistentSkinnedVertCount >= slice.vCount &&
                    slice.lastGpuSkinnedFrame != 0u && slice.lastLive3DFrame != 0u;
                // Emergency eviction used to discard self after 60 frames. Keep the actual
                // resident skinning result through a transient missing draw or rig rebuild.
                if (skinnedResident && slice.isSelfOwner && isAgentAvatarValid() &&
                    slice.ownerAvatarLocalId == gAgentAvatarp->getLocalID() &&
                    frameNum - slice.lastLive3DFrame <= kIdleEvictThresholdFrames)
                {
                    continue;
                }
                if (!slice.isSelfOwner && slice.ownerAvatarLocalId != 0u)
                {
                    const auto ownIdx = sRoFrameAttachmentOwners.findByAvatarLocalId(slice.ownerAvatarLocalId);
                    if (ownIdx > 0u && ownIdx < sRoFrameAvatarDecisions.size())
                    {
                        const FrameAvatarDecisionEntry& ownDec = sRoFrameAvatarDecisions[ownIdx];
                        // A slice recently used by a visible 3D owner, or a staged slice
                        // from the same incomplete outfit, can span several retry frames.
                        const bool recentMain = skinnedResident && frameNum - slice.lastLive3DFrame <= 16u &&
                            !ownDec.emitImpostorBillboard && !ownDec.suppress3DInMainView &&
                            !ownDec.isJellyDoll && !ownDec.isCloudUnready;
                        const U32 coldProtectFrames =
                            hasActiveStagedFirstBake(ownDec.uuidLo, ownDec.uuidHi, frameNum) ? 60u : 16u;
                        const bool recentCold = hasRecentImpostorBindBake(slice) &&
                            frameNum - slice.lastImpostorBindBakeFrame <= coldProtectFrames && !ownDec.hasActiveCompleteImpostor &&
                            slice.impostorBindOwnerUuidLo == ownDec.uuidLo && slice.impostorBindOwnerUuidHi == ownDec.uuidHi;
                        if (!ownDec.isInvisible && !ownDec.culledOffFrustum && (recentMain || recentCold))
                        {
                            continue;
                        }
                        ownerDistSq = allowAnyOffFrustumFallback ? ownDec.distSq : ownDec.rankDistSq;
                        const bool settledAnimatedProxy =
                            ownDec.hasReadyAnimatedProxy && ownDec.suppress3DInMainView;
                        isCompletedImpostor = (ownDec.hasActiveCompleteImpostor || ownDec.hasReadyAnimatedProxy) &&
                            (ownDec.emitImpostorBillboard || ownDec.suppress3DInMainView) &&
                            !sLive3DAvatarLocalIds.contains(slice.ownerAvatarLocalId);
                        isOffFrustumNear3D =
                            ownDec.culledOffFrustum &&
                            !settledAnimatedProxy &&
                            !ownDec.isInvisible &&
                            !ownDec.isCloudUnready &&
                            !ownDec.isJellyDoll &&
                            (!ownDec.suppress3DInMainView || ownDec.rankDistSq <= (16.0f * 16.0f));
                        keepOwner = &ownDec;
                    }
                }
                const U64 pass2MinIdle = static_cast<U64>(
                    firedodo_step2a_cache::pass2RiggedEvictIdleThreshold(kRetiredArenaSpanSafeDelayFrames));
                const U64 off3DThreshold = allowRecentOrShortIdleFallback
                    ? pass2MinIdle
                    : (isOffFrustumNear3D
                           ? static_cast<U64>(kOffFrustumNear3DRetentionFrames)
                           : kIdleEvictThresholdFrames);
                const U64 idleLimit = slice.isSelfOwner
                    ? (allowRecentOrShortIdleFallback ? 60u : 1800u)
                    : (allowRecentOrShortIdleFallback
                           ? pass2MinIdle
                           : (isOffFrustumNear3D
                                  ? static_cast<U64>(kOffFrustumNear3DRetentionFrames)
                                  : kIdleEvictThresholdFrames));
                const bool recentBakeProtected = !allowRecentOrShortIdleFallback && hasRecentImpostorBindBake(slice);
                const bool off3DIdle =
                    !slice.isSelfOwner &&
                    !recentBakeProtected &&
                    (slice.ownerAvatarLocalId != 0u && !sLive3DAvatarLocalIds.contains(slice.ownerAvatarLocalId)) &&
                    (frameNum > slice.lastLive3DFrame + off3DThreshold);
                const bool ageIdle =
                    !recentBakeProtected &&
                    (slice.lastUsedFrame + idleLimit < frameNum);
                bool isReplaced = false; // Round 25
                if ((off3DIdle || ageIdle) && keepOwner != nullptr)
                {
                    // Round 24: both passes keep the slices of near 3D owners (also out of view)
                    // and of staged first bakes (see keepsRigSliceUnderPressure). Round 25: not
                    // copies the owner's current look has replaced (isReplacedRigSlice).
                    // Round 143/144: Release settled (and Pass 2/3 off-frustum >10 m) ready proxy 3D slices.
                    RigSliceOwnerState rigOwner = rigSliceOwnerState(*keepOwner, frameNum);
                    if (keepOwner->hasReadyAnimatedProxy && keepOwner->suppress3DInMainView)
                    {
                        rigOwner.shownAsImpostor = true;
                    }
                    else if (keepOwner->hasReadyAnimatedProxy && allowRecentOrShortIdleFallback &&
                             keepOwner->culledOffFrustum && keepOwner->distSq > (10.0f * 10.0f))
                    {
                        rigOwner.shownAsImpostor = true;
                    }
                    const bool ownerBakeSlice = hasRecentImpostorBindBake(slice) &&
                        slice.impostorBindOwnerUuidLo == keepOwner->uuidLo && slice.impostorBindOwnerUuidHi == keepOwner->uuidHi;
                    const U32 sinceLive3D = slice.lastLive3DFrame != 0u && frameNum >= slice.lastLive3DFrame
                        ? frameNum - slice.lastLive3DFrame : 0xFFFFFFFFu;
                    const bool keepsStagedBakeSlice = rigOwner.stagedBake && ownerBakeSlice;
                    isReplaced = !keepsStagedBakeSlice &&
                        isReplacedRigSlice(slice.lastLive3DFrame, ownerNewestLive3D(slice.ownerAvatarLocalId));
                    if (keepsRigSliceUnderPressure(rigOwner, sinceLive3D, ownerBakeSlice))
                    {
                        // Round 45: in emergency Pass 2 (Pass 1 found insufficient space for an acute
                        // visible 3D upload), release far off-frustum owners (>20 m from camera AND
                        // >14 m from own avatar) from the withinRankLimit lock so snapping the camera
                        // back from a distant crowd frees arena space in 1 frame instead of deadlocking
                        // for ~18 s (D3D12RigEvictGuard waits=565, allocFails=14761 in R44).
                        constexpr float kSelfAnchorProtectSq = 14.0f * 14.0f;
                        constexpr float kCamNearProtectSq = kRigRetentionNearMeters * kRigRetentionNearMeters;
                        const bool keepSelfAnchor =
                            keepOwner->hasSelfAnchor && keepOwner->selfDistSq <= kSelfAnchorProtectSq;
                        const bool emergencyReleaseFarOffFrustum =
                            allowRecentOrShortIdleFallback &&
                            !keepsStagedBakeSlice &&
                            keepOwner->culledOffFrustum &&
                            keepOwner->distSq > kCamNearProtectSq &&
                            !keepSelfAnchor;
                        // R122: Pass 3 (only reached when Pass 1 + Pass 2 still could not satisfy an
                        // acute visible 3D allocation): release remaining off-frustum slices outside
                        // the immediate 4.5 m camera core (sorted farthest from camera first),
                        // including off-frustum self-anchor neighbors when zoomed away.
                        const bool emergencyReleaseAnyOffFrustum =
                            firedodo_d3d12_avatar_impostor::shouldEmergencyReleaseAnyOffFrustumRigSlice(
                                allowAnyOffFrustumFallback,
                                keepsStagedBakeSlice,
                                keepOwner->culledOffFrustum,
                                keepOwner->distSq);
                        if (!isReplaced && !emergencyReleaseFarOffFrustum)
                        {
                            if (!emergencyReleaseAnyOffFrustum)
                            {
                                ++(keepsStagedBakeSlice ? passKeptStaged : passKeptNear);
                                continue;
                            }
                        }
                        if (isReplaced) ++passReplaced;
                    }
                }
                if (off3DIdle || ageIdle)
                {
                    const bool matureNow = firedodo_step2a_cache::isRetiredRiggedSpanMatureNow(
                        frameNum, slice.lastUsedFrame, kRetiredArenaSpanSafeDelayFrames);
                    sEvictCands.push_back(EvictCand{
                        itIdle->first,
                        ownerDistSq,
                        static_cast<U32>(slice.lastUsedFrame),
                        isOffFrustumNear3D,
                        isCompletedImpostor,
                        isReplaced,
                        matureNow});
                }
            }
            if (sEvictCands.size() > 1u)
            {
                std::sort(sEvictCands.begin(), sEvictCands.end(), [](const EvictCand& a, const EvictCand& b) noexcept {
                    if (a.isReplaced != b.isReplaced) return a.isReplaced; // Round 25: replaced copies first
                    if (a.matureNow != b.matureNow) return a.matureNow;    // Round 49: mature-now spans first
                    if (a.isOffFrustumNear3D != b.isOffFrustumNear3D) return !a.isOffFrustumNear3D;
                    if (a.isCompletedImpostor != b.isCompletedImpostor) return a.isCompletedImpostor;
                    if (a.rankDistSq != b.rankDistSq) return a.rankDistSq > b.rankDistSq;
                    if (a.lastUsedFrame != b.lastUsedFrame) return a.lastUsedFrame < b.lastUsedFrame;
                    return a.key < b.key;
                });
            }
            U32 evicted = 0u;
            for (const EvictCand& cand : sEvictCands)
            {
                auto itIdle = sRiggedSliceCache.find(cand.key);
                if (itIdle == sRiggedSliceCache.end())
                {
                    continue;
                }
                auto& slice = itIdle->second;
                if (!hasSurgicalTarget || cand.matureNow)
                {
                    if (slice.riggedArenaGeneration == sRiggedBindArenaGeneration && slice.emittedIndexCount >= 3u)
                    {
                        freedBindVerts += slice.vCount;
                        freedBindIndices += slice.emittedIndexCount;
                    }
                    if (slice.skinnedArenaGeneration == sRiggedBindArenaGeneration && slice.persistentSkinnedVertCount > 0u)
                    {
                        freedSkinnedVerts += slice.persistentSkinnedVertCount;
                    }
                }
                rememberBindRetirement(itIdle->first, slice, RiggedBindMiss::Pressure, pressure);
                if (!slice.isSelfOwner) noteRigOwnerSliceRetired(slice.ownerAvatarLocalId, frameNum);
                noteRiggedBindArenaSliceDead(slice, slice.lastUsedFrame, true);
                releaseRiggedSliceHeapBytes(slice);
                sRiggedSliceCache.erase(itIdle);
                bumpRiggedSliceEraseEpoch();
                ++evicted;
                if (hasSurgicalTarget && targetsSatisfied())
                {
                    break;
                }
            }
            return evicted;
        };
        const U32 firstPassEvicted = runEvictPass(false, false);
        U32 secondPassEvicted = 0u;
        if (firstPassEvicted == 0u || (hasSurgicalTarget && !targetsSatisfied()))
        {
            secondPassEvicted = runEvictPass(true, false);
        }
        U32 thirdPassEvicted = 0u;
        if ((firstPassEvicted + secondPassEvicted) == 0u || (hasSurgicalTarget && !targetsSatisfied()))
        {
            thirdPassEvicted = runEvictPass(true, true);
        }
        if (firstPassEvicted == 0u && secondPassEvicted == 0u && thirdPassEvicted == 0u)
        {
            sRiggedEvictNoProgressFrame = frameNum;
            sRiggedEvictNoProgressEpoch = sRiggedSliceEraseEpoch;
            sRiggedEvictNoProgressArenaGen = sRiggedBindArenaGeneration;
        }
        else
        {
            sRiggedEvictNoProgressFrame = 0u;
        }
        // Round 24: guarded eviction since the last line. kept* counts slices the last pass of a
        // call would have evicted; waits counts calls that freed nothing while slices were kept;
        // allocFails counts uploads that still found no arena space (they retry next frame).
        // Round 25: replaced counts slices the last pass released from that protection as
        // replaced copies; liveVertsPct is the live share of the bind vertex arena now.
        sRigEvictGuard.calls += 1u;
        sRigEvictGuard.evicted += firstPassEvicted + secondPassEvicted + thirdPassEvicted;
        sRigEvictGuard.pass3Evicted += thirdPassEvicted;
        sRigEvictGuard.keptNear += passKeptNear;
        sRigEvictGuard.keptStaged += passKeptStaged;
        sRigEvictGuard.replaced += passReplaced;
        if (firstPassEvicted == 0u && secondPassEvicted == 0u && thirdPassEvicted == 0u && passKeptNear + passKeptStaged > 0u)
        {
            sRigEvictGuard.waits += 1u;
        }
        if (sRigEvictGuard.lastLogFrame == 0u || frameNum - sRigEvictGuard.lastLogFrame >= 600u)
        {
            const U32 liveBindVertsNow = sRiggedBindArenaTotalVerts - std::min(sRiggedBindArenaTotalVerts, sRiggedBindArenaDeadVerts);
            const U32 effBindVertCap = riggedArenaEffectiveVertCap();
            LL_INFOS("Firedodo") << "D3D12RigEvictGuard frame=" << frameNum << " calls=" << sRigEvictGuard.calls
                << " evicted=" << sRigEvictGuard.evicted << " pass3=" << sRigEvictGuard.pass3Evicted
                << " keptNear=" << sRigEvictGuard.keptNear
                << " keptStaged=" << sRigEvictGuard.keptStaged << " replaced=" << sRigEvictGuard.replaced
                << " waits=" << sRigEvictGuard.waits << " allocFails=" << sRigEvictGuard.allocFails
                << " liveVertsPct=" << (static_cast<U64>(liveBindVertsNow) * 100u / effBindVertCap) << LL_ENDL;
            sRigEvictGuard = {};
            sRigEvictGuard.lastLogFrame = frameNum;
        }
        coalesceRetiredRiggedArenaSpansImpl(sRiggedBindFreeVertSpans, frameNum);
        coalesceRetiredRiggedArenaSpansImpl(sRiggedBindFreeIdxSpans, frameNum);
        coalesceRetiredRiggedArenaSpansImpl(sSkinnedOutputFreeSpans, frameNum);
        trimTrailingFreeRiggedArenaSpansImpl(
            sRiggedBindFreeVertSpans,
            sRiggedBindArenaTotalVerts,
            sRiggedBindArenaDeadVerts,
            frameNum);
        trimTrailingFreeRiggedArenaSpansImpl(
            sRiggedBindFreeIdxSpans,
            sRiggedBindArenaTotalIndices,
            sRiggedBindArenaDeadIndices,
            frameNum);
        trimTrailingFreeRiggedArenaSpansImpl(
            sSkinnedOutputFreeSpans,
            sSkinnedOutputArenaTotalVerts,
            sSkinnedOutputArenaDeadVerts,
            frameNum);
    }

    bool SceneGBufferRecorder::ensureSlicePersistentSkinnedSlot(D3D12CachedRiggedSlice& rSlice, U32 wantVerts) noexcept
    {
        const U32 effSkinnedCap = riggedArenaEffectiveSkinnedCap();
        if (wantVerts == 0u || wantVerts > effSkinnedCap)
        {
            return false;
        }
        if (rSlice.skinnedArenaGeneration == sRiggedBindArenaGeneration &&
            rSlice.persistentSkinnedVertCount == wantVerts)
        {
            return true;
        }
        if (rSlice.skinnedArenaGeneration == sRiggedBindArenaGeneration &&
            rSlice.persistentSkinnedVertCount > 0u)
        {
            sSkinnedOutputArenaDeadVerts = std::min<U32>(
                sSkinnedOutputArenaTotalVerts,
                sSkinnedOutputArenaDeadVerts + rSlice.persistentSkinnedVertCount);
            sSkinnedOutputFreeSpans.push_back(RetiredRiggedArenaSpan{
                rSlice.persistentSkinnedBaseVert,
                rSlice.persistentSkinnedVertCount,
                frameNum});
            rSlice.skinnedArenaGeneration = 0u;
            rSlice.persistentSkinnedVertCount = 0u;
        }
        U32 allocBase = 0u;
        if (!allocRetiredRiggedArenaSpanLowestOffsetOrBump(
                sSkinnedOutputFreeSpans,
                sSkinnedOutputArenaTotalVerts,
                effSkinnedCap,
                wantVerts,
                allocBase,
                sSkinnedOutputArenaDeadVerts,
                frameNum))
        {
            // First release ONLY persistent skinned-output slots from non-self slices whose
            // owner is not an active visible 3D avatar (preserving their RiggedBindArena data).
            static thread_local U32 sSkinnedSlotReleaseNoProgressFrame = 0u;
            static thread_local U64 sSkinnedSlotReleaseNoProgressEpoch = 0u;
            if (sSkinnedSlotReleaseNoProgressFrame != frameNum ||
                sSkinnedSlotReleaseNoProgressEpoch != sRiggedSliceEraseEpoch)
            {
                U32 releasedSkinnedSlots = 0u;
                for (auto& kv : sRiggedSliceCache)
                {
                    D3D12CachedRiggedSlice& sl = kv.second;
                    if (&sl == &rSlice || sl.isSelfOwner ||
                        sl.skinnedArenaGeneration != sRiggedBindArenaGeneration ||
                        sl.persistentSkinnedVertCount == 0u ||
                        sl.lastUsedFrame == frameNum ||
                        sl.lastGpuSkinnedFrame == frameNum)
                    {
                        continue;
                    }
                    bool ownerIsLiveVisible3D = false;
                    if (sl.ownerAvatarLocalId != 0u)
                    {
                        const auto ownIdx = sRoFrameAttachmentOwners.findByAvatarLocalId(sl.ownerAvatarLocalId);
                        if (ownIdx > 0u && ownIdx < sRoFrameAvatarDecisions.size())
                        {
                            const FrameAvatarDecisionEntry& ownDec = sRoFrameAvatarDecisions[ownIdx];
                            ownerIsLiveVisible3D =
                                !ownDec.isInvisible && !ownDec.culledOffFrustum &&
                                !ownDec.suppress3DInMainView && !ownDec.emitImpostorBillboard &&
                                !ownDec.isJellyDoll && !ownDec.isCloudUnready;
                        }
                        else
                        {
                            ownerIsLiveVisible3D = sLive3DAvatarLocalIds.contains(sl.ownerAvatarLocalId);
                        }
                    }
                    if (ownerIsLiveVisible3D)
                    {
                        continue;
                    }
                    const U32 retiredAt = static_cast<U32>(
                        std::max<U64>(sl.lastUsedFrame, sl.lastGpuSkinnedFrame));
                    if (releaseSlicePersistentSkinnedSlot(sl, retiredAt))
                    {
                        ++releasedSkinnedSlots;
                    }
                }
                if (releasedSkinnedSlots > 0u)
                {
                    coalesceRetiredRiggedArenaSpansImpl(sSkinnedOutputFreeSpans, frameNum);
                    trimTrailingFreeRiggedArenaSpansImpl(
                        sSkinnedOutputFreeSpans,
                        sSkinnedOutputArenaTotalVerts,
                        sSkinnedOutputArenaDeadVerts,
                        frameNum);
                    sSkinnedSlotReleaseNoProgressFrame = 0u;
                }
                else
                {
                    sSkinnedSlotReleaseNoProgressFrame = frameNum;
                    sSkinnedSlotReleaseNoProgressEpoch = sRiggedSliceEraseEpoch;
                }
            }
            if (!allocRetiredRiggedArenaSpanLowestOffsetOrBump(
                    sSkinnedOutputFreeSpans,
                    sSkinnedOutputArenaTotalVerts,
                    effSkinnedCap,
                    wantVerts,
                    allocBase,
                    sSkinnedOutputArenaDeadVerts,
                    frameNum))
            {
                evictIdleRiggedSlicesForArenaSpace(
                    &rSlice,
                    RiggedBindPressure::SkinnedOutputArena,
                    0u,
                    0u,
                    std::max<U32>(wantVerts * 4u, 262144u));
                if (!allocRetiredRiggedArenaSpanLowestOffsetOrBump(
                        sSkinnedOutputFreeSpans,
                        sSkinnedOutputArenaTotalVerts,
                        effSkinnedCap,
                        wantVerts,
                        allocBase,
                        sSkinnedOutputArenaDeadVerts,
                        frameNum))
                {
                    // Round 49: latch same-frame no-progress after a full eviction sweep still failed
                    // so subsequent failing slices on this frame do not repeat multi-ms cache scans.
                    sRiggedEvictNoProgressFrame = frameNum;
                    sRiggedEvictNoProgressEpoch = sRiggedSliceEraseEpoch;
                    if (sSkinnedOutputArenaDeadVerts >= 64000u)
                    {
                        sSkinnedDemand.require(wantVerts, wantVerts);
                        sPendingRiggedBindArenaCompaction = true;
                    }
                    if (!rSlice.isSelfOwner) noteRigOwnerUploadWait(rSlice.ownerAvatarLocalId, frameNum, true);
                    return false;
                }
            }
        }
        rSlice.persistentSkinnedBaseVert = allocBase;
        rSlice.persistentSkinnedVertCount = wantVerts;
        rSlice.skinnedArenaGeneration = sRiggedBindArenaGeneration;
        rSlice.lastGpuSkinnedFrame = 0u;
        rSlice.lastGpuSkinnedPoseHash = 0u;
        rSlice.usePreviousSkinnedPosition = false;
        return true;
    }

    bool SceneGBufferRecorder::canAdmitRiggedSliceUpload(
        const LLVOAvatar* avatar,
        U32 wantVerts,
        U32 wantIndices) noexcept
    {
        if (wantVerts < 3u || wantIndices < 3u)
        {
            return false;
        }
        constexpr U32 kHardAtomicBindUploadVertsCap = 2097152u;
        constexpr U64 kHardAtomicBindUploadBytesCap = 128ull * 1024ull * 1024ull;
        const U64 sliceUploadBytes =
            static_cast<U64>(wantVerts) * sizeof(GpuRiggedBindVertex64) +
            static_cast<U64>(wantIndices) * sizeof(U32);
        const U32 avUploadId = (avatar && !avatar->isDead()) ? static_cast<U32>(avatar->getLocalID()) : 0u;
        const bool isSelfAv = (avatar && avatar->isSelf());
        const bool isAsyncCommitAdmitted =
            !sBakeRedirect.active &&
            avUploadId != 0u &&
            firedodo_rigged_async_pack::RiggedAsyncPacker::instance().isCommitAdmittedForFrame(avUploadId, frameNum);
        if (isSelfAv || isAsyncCommitAdmitted || riggedBindProbe != nullptr)
        {
            return (sFrameRiggedBindUploadVerts + wantVerts <= kHardAtomicBindUploadVertsCap) &&
                   (sFrameRiggedBindUploadBytes + sliceUploadBytes <= kHardAtomicBindUploadBytesCap);
        }
        if (!sBakeRedirect.active &&
            !sColdBindUploads.fitsRemoteUpload(frameNum, U64(sFrameRiggedBindUploadVerts) + wantVerts,
                                               sFrameRiggedBindUploadBytes + sliceUploadBytes))
        {
            return false;
        }
        const bool headlessSyncBurstAllowed =
            gHeadlessClient &&
            !sBakeRedirect.active &&
            (sRiggedArrivalBurstFrames <= 64u) &&
            (firedodo_rigged_async_pack::queryAsyncRiggedPackEnvOverride() ==
             firedodo_rigged_async_pack::AsyncPackEnvOverride::Default) &&
            (avUploadId != 0u && sFrameAdmittedUploadAvatarIds.contains(avUploadId));
        if (headlessSyncBurstAllowed)
        {
            return (sFrameRiggedBindUploadVerts + wantVerts <= kMaxRiggedBindUploadVertsPerFrame) &&
                   (sFrameRiggedBindUploadBytes + sliceUploadBytes <= kMaxRiggedBindUploadBytesPerFrame);
        }
        // Round 77: Interactive camera-angle rebakes on already-visible impostors (including
        // provisional-first dressed avatars) use the per-owner bake burst allowance instead of
        // starving on the tiny cold first-bake staging allowance. Strictly inert in headless W21.
        if (!gHeadlessClient && sBakeRedirect.active && avUploadId != 0u)
        {
            const auto* angleOutfit = activeHarvestAvatarDecIdx > 0u &&
                activeHarvestAvatarDecIdx < sRoFrameAvatarDecisions.size() &&
                sRoFrameAvatarDecisions[activeHarvestAvatarDecIdx].isBakingImpostorThisFrame
                ? &sRoFrameAvatarDecisions[activeHarvestAvatarDecIdx] : nullptr;
            const bool isInteractiveAngleBakeBurst =
                angleOutfit != nullptr &&
                angleOutfit->hasValidGpuImpostor &&
                angleOutfit->bakeReasonCameraAngleOnly;
            if (isInteractiveAngleBakeBurst)
            {
                if (!sColdBindUploads.fitsRemoteUpload(frameNum, U64(sFrameRiggedBindUploadVerts) + wantVerts,
                                                       sFrameRiggedBindUploadBytes + sliceUploadBytes))
                {
                    return false;
                }
                const U32 bakeOwner = angleOutfit->avLocalId ? angleOutfit->avLocalId : avUploadId;
                if (sFrameBakeBurstAvatarId == 0u) sFrameBakeBurstAvatarId = bakeOwner;
                if (sFrameBakeBurstAvatarId == bakeOwner)
                {
                    const bool fitsFrame = sFrameRiggedBindUploadVerts + wantVerts <= kMaxRiggedBindUploadVertsPerFrame &&
                        sFrameRiggedBindUploadBytes + sliceUploadBytes <= kMaxRiggedBindUploadBytesPerFrame;
                    return fitsFrame && (sFrameRiggedBindUploadVerts == 0u ||
                        (sFrameRiggedBindUploadVerts + wantVerts <= kMaxBakeBurstBindUploadVertsPerFrame &&
                         sFrameRiggedBindUploadBytes + sliceUploadBytes <= kMaxBakeBurstBindUploadBytesPerFrame));
                }
            }
        }
        // A selected cold bake spends from the actual, shared staging allowance.
        if (sBakeRedirect.active && avUploadId != 0u)
        {
            const auto* outfit = activeHarvestAvatarDecIdx > 0u &&
                activeHarvestAvatarDecIdx < sRoFrameAvatarDecisions.size() &&
                sRoFrameAvatarDecisions[activeHarvestAvatarDecIdx].isBakingImpostorThisFrame
                ? &sRoFrameAvatarDecisions[activeHarvestAvatarDecIdx] : nullptr;
            if (outfit && !outfit->hasActiveCompleteImpostor)
            {
                const bool fits = sColdBindUploads.fitsColdUpload(sFrameRiggedBindUploadVerts, sFrameRiggedBindUploadBytes,
                                                                 wantVerts, sliceUploadBytes);
                if (!fits) reportColdBindWait(frameNum, outfit->avLocalId, sFrameRiggedBindUploadVerts,
                                              sFrameRiggedBindUploadBytes, wantVerts, sliceUploadBytes);
                return fits;
            }
            if (!sColdBindUploads.fitsRemoteUpload(frameNum, U64(sFrameRiggedBindUploadVerts) + wantVerts,
                                                   sFrameRiggedBindUploadBytes + sliceUploadBytes)) return false;
            const U32 bakeOwner = outfit && outfit->avLocalId ? outfit->avLocalId : avUploadId;
            if (sFrameBakeBurstAvatarId == 0u) sFrameBakeBurstAvatarId = bakeOwner;
            if (sFrameBakeBurstAvatarId == bakeOwner)
            {
                const bool fitsFrame = sFrameRiggedBindUploadVerts + wantVerts <= kMaxRiggedBindUploadVertsPerFrame &&
                    sFrameRiggedBindUploadBytes + sliceUploadBytes <= kMaxRiggedBindUploadBytesPerFrame;
                return fitsFrame && (sFrameRiggedBindUploadVerts == 0u ||
                    (sFrameRiggedBindUploadVerts + wantVerts <= kMaxBakeBurstBindUploadVertsPerFrame &&
                     sFrameRiggedBindUploadBytes + sliceUploadBytes <= kMaxBakeBurstBindUploadBytesPerFrame));
            }
        }
        // Unblock a single large live slice on an otherwise empty live upload frame.
        // R111: Separate impostor-bake uploads from live 3D avatar upload budget so background
        // impostor bakes (up to 12 MiB/frame) cannot starve already-visible nearby 3D avatars
        // against the 3-4 MiB live steady/hybrid caps and cause clothing/body-part blinks.
        const U32 liveUploadVerts = (!sBakeRedirect.active &&
            sFrameRiggedBindUploadVerts >= sFrameBakeRiggedBindUploadVerts)
            ? (sFrameRiggedBindUploadVerts - sFrameBakeRiggedBindUploadVerts)
            : sFrameRiggedBindUploadVerts;
        const U64 liveUploadBytes = (!sBakeRedirect.active &&
            sFrameRiggedBindUploadBytes >= sFrameBakeRiggedBindUploadBytes)
            ? (sFrameRiggedBindUploadBytes - sFrameBakeRiggedBindUploadBytes)
            : sFrameRiggedBindUploadBytes;
        const bool fitsFrameCeiling =
            (sFrameRiggedBindUploadVerts + wantVerts <= kMaxRiggedBindUploadVertsPerFrame) &&
            (sFrameRiggedBindUploadBytes + sliceUploadBytes <= kMaxRiggedBindUploadBytesPerFrame);
        if (!fitsFrameCeiling)
        {
            return false;
        }
        if (liveUploadVerts == 0u &&
            wantVerts <= kMaxRiggedBindUploadVertsPerFrame &&
            sliceUploadBytes <= kMaxRiggedBindUploadBytesPerFrame)
        {
            return true;
        }
        const std::uint16_t sliceOwnerIdx = (avatar && !avatar->isDead())
            ? sRoFrameAttachmentOwners.findByAvatar(avatar)
            : 0u;
        const bool isCameraCoreZoomSlice =
            !sBakeRedirect.active &&
            (sliceOwnerIdx > 0u && sliceOwnerIdx < sRoFrameAvatarDecisions.size()) &&
            firedodo_d3d12_avatar_impostor::isCameraCoreZoom3DAvatar(
                sRoFrameAvatarDecisions[sliceOwnerIdx].culledOffFrustum,
                sRoFrameAvatarDecisions[sliceOwnerIdx].distSq);
        const bool isNearSelfSlice =
            !sBakeRedirect.active &&
            (sliceOwnerIdx > 0u && sliceOwnerIdx < sRoFrameAvatarDecisions.size()) &&
            ((sRoFrameAvatarDecisions[sliceOwnerIdx].hasSelfAnchor &&
              sRoFrameAvatarDecisions[sliceOwnerIdx].selfDistSq <=
                  firedodo_d3d12_avatar_impostor::kSelfProximityRankPriorityDistSq) ||
             (sRoFrameAvatarDecisions[sliceOwnerIdx].distSq <=
              firedodo_d3d12_avatar_impostor::kSelfProximityRankPriorityDistSq));
        if (!sBakeRedirect.active && isRiggedCameraJumpBurstActive())
        {
            if (!gHeadlessClient)
            {
                // Paket D: Keep interactive camera-jump upload bursts inside the pre-warmed 32 MB
                // riggedDeltaUpload ring so snap-backs do not trigger 40-65 ms UploadResourceCreate stalls.
                constexpr U32 kInteractiveJumpBurstVerts = 393216u;
                constexpr U64 kInteractiveJumpBurstBytes = 24ull * 1024ull * 1024ull;
                return fitsFrameCeiling &&
                       (sFrameRiggedBindUploadVerts + wantVerts <= kInteractiveJumpBurstVerts) &&
                       (sFrameRiggedBindUploadBytes + sliceUploadBytes <= kInteractiveJumpBurstBytes);
            }
            return fitsFrameCeiling;
        }
        if (isNearSelfSlice)
        {
            const bool hybridActiveNow =
                firedodo_d3d12_hybrid_impostor::sHybridTelemetry.active.load(std::memory_order_relaxed) != 0u;
            const U32 nearVertCap = (hybridActiveNow && !isCameraCoreZoomSlice)
                ? firedodo_d3d12_hybrid_impostor::kHybridNearRiggedUploadVertsPerFrame
                : kMaxBakeBurstBindUploadVertsPerFrame;
            const U64 nearByteCap = (hybridActiveNow && !isCameraCoreZoomSlice)
                ? firedodo_d3d12_hybrid_impostor::kHybridNearRiggedUploadBytesPerFrame
                : kMaxBakeBurstBindUploadBytesPerFrame;
            return (liveUploadVerts + wantVerts <= nearVertCap) &&
                   (liveUploadBytes + sliceUploadBytes <= nearByteCap);
        }
        return (liveUploadVerts + wantVerts <= kSteadyRiggedBindUploadVertsPerFrame) &&
               (liveUploadBytes + sliceUploadBytes <= kSteadyRiggedBindUploadBytesPerFrame);
    }

    bool SceneGBufferRecorder::canAdmitRiggedBatchCommit(
        const LLVOAvatar* avatar,
        U32 totalBatchVerts,
        U32 totalBatchIndices,
        U32 extraPlannedVerts,
        U32 extraPlannedIndices,
        U64 extraPlannedBytes) noexcept
    {
        if (totalBatchVerts < 3u || totalBatchIndices < 3u)
        {
            return false;
        }
        constexpr U32 kHardAtomicBindUploadVertsCap = 2097152u;
        constexpr U64 kHardAtomicBindUploadBytesCap = 128ull * 1024ull * 1024ull;
        const U64 totalBatchBytes =
            static_cast<U64>(totalBatchVerts) * sizeof(GpuRiggedBindVertex64) +
            static_cast<U64>(totalBatchIndices) * sizeof(U32);
        const U64 usedVerts = static_cast<U64>(sFrameRiggedBindUploadVerts) + static_cast<U64>(extraPlannedVerts);
        const U64 usedBytes = sFrameRiggedBindUploadBytes + extraPlannedBytes;
        const std::uint16_t batchOwnerIdx = (avatar && !avatar->isDead())
            ? sRoFrameAttachmentOwners.findByAvatar(avatar)
            : 0u;
        const bool isCameraCoreZoomBatch =
            (batchOwnerIdx > 0u && batchOwnerIdx < sRoFrameAvatarDecisions.size()) &&
            firedodo_d3d12_avatar_impostor::isCameraCoreZoom3DAvatar(
                sRoFrameAvatarDecisions[batchOwnerIdx].culledOffFrustum,
                sRoFrameAvatarDecisions[batchOwnerIdx].distSq);
        if (!(avatar && avatar->isSelf()) && !riggedBindProbe &&
            !(isCameraCoreZoomBatch && usedVerts == 0u) &&
            !sColdBindUploads.fitsRemoteUpload(frameNum, usedVerts + totalBatchVerts, usedBytes + totalBatchBytes))
        {
            return false;
        }
        if (usedVerts + static_cast<U64>(totalBatchVerts) > kHardAtomicBindUploadVertsCap ||
            usedBytes + totalBatchBytes > kHardAtomicBindUploadBytesCap)
        {
            return false;
        }
        // Bug 3D pre-check: verify RiggedBindArena (verts + indices) and SkinnedOutputArena
        // headroom BEFORE admitting a ready async batch so partial-commit exhaustion cannot occur.
        // Round 11: Also track largest mature contiguous span so a fragmented arena with only tiny
        // holes does not falsely admit a batch and stall it for 90 frames, and cap batch-commit
        // eviction sweeps to 1 surgical pass/frame (eliminates sched=4.4ms spikes).
        const U64 reqBindVerts = static_cast<U64>(totalBatchVerts) + static_cast<U64>(extraPlannedVerts);
        const U64 reqBindIndices = static_cast<U64>(totalBatchIndices) + static_cast<U64>(extraPlannedIndices);
        const U64 minContigVerts = std::min<U64>(totalBatchVerts, 16384u);
        const U64 minContigIndices = std::min<U64>(totalBatchIndices, 65536u);
        const U32 effBindVertCap = riggedArenaEffectiveVertCap();
        const U32 effBindIdxCap = riggedArenaEffectiveIndexCap();
        const U32 effSkinnedCap = riggedArenaEffectiveSkinnedCap();
        ArenaAvailMetrics availBindVerts = computeArenaAvail(
            sRiggedBindFreeVertSpans, sRiggedBindArenaTotalVerts, effBindVertCap, frameNum);
        ArenaAvailMetrics availBindIndices = computeArenaAvail(
            sRiggedBindFreeIdxSpans, sRiggedBindArenaTotalIndices, effBindIdxCap, frameNum);
        ArenaAvailMetrics availSkinnedVerts = computeArenaAvail(
            sSkinnedOutputFreeSpans, sSkinnedOutputArenaTotalVerts, effSkinnedCap, frameNum);
        auto arenaDeficient = [&]() noexcept -> bool {
            return availBindVerts.totalAvail < reqBindVerts ||
                   availBindVerts.maxContig < minContigVerts ||
                   availBindIndices.totalAvail < reqBindIndices ||
                   availBindIndices.maxContig < minContigIndices ||
                   availSkinnedVerts.totalAvail < reqBindVerts ||
                   availSkinnedVerts.maxContig < minContigVerts;
        };
        if (arenaDeficient())
        {
            // Reclaim idle/retained impostor bind slices before rejecting admission so an arena
            // filled with retained impostor slices can never deadlock a ready async batch.
            static thread_local U32 sLastBatchCommitEvictFrame = 0u;
            if (sLastBatchCommitEvictFrame != frameNum &&
                !(sRiggedEvictNoProgressFrame == frameNum &&
                  sRiggedEvictNoProgressEpoch == sRiggedSliceEraseEpoch))
            {
                sLastBatchCommitEvictFrame = frameNum;
                const RiggedBindPressure pressure =
                    (availBindVerts.totalAvail < reqBindVerts || availBindVerts.maxContig < minContigVerts)
                        ? RiggedBindPressure::BindVertexArena
                        : ((availBindIndices.totalAvail < reqBindIndices || availBindIndices.maxContig < minContigIndices)
                               ? RiggedBindPressure::BindIndexArena
                               : RiggedBindPressure::SkinnedOutputArena);
                sPendingBatchCommitEvictVerts = static_cast<U32>(std::min<U64>(reqBindVerts, 0xFFFFFFFFull));
                sPendingBatchCommitEvictIndices = static_cast<U32>(std::min<U64>(reqBindIndices, 0xFFFFFFFFull));
                sPendingBatchCommitEvictSkinned = static_cast<U32>(std::min<U64>(reqBindVerts, 0xFFFFFFFFull));
                evictIdleRiggedSlicesForArenaSpace(nullptr, pressure);
                sPendingBatchCommitEvictVerts = 0u;
                sPendingBatchCommitEvictIndices = 0u;
                sPendingBatchCommitEvictSkinned = 0u;
                availBindVerts = computeArenaAvail(
                    sRiggedBindFreeVertSpans, sRiggedBindArenaTotalVerts, effBindVertCap, frameNum);
                availBindIndices = computeArenaAvail(
                    sRiggedBindFreeIdxSpans, sRiggedBindArenaTotalIndices, effBindIdxCap, frameNum);
                availSkinnedVerts = computeArenaAvail(
                    sSkinnedOutputFreeSpans, sSkinnedOutputArenaTotalVerts, effSkinnedCap, frameNum);
                if (arenaDeficient())
                {
                    sRiggedEvictNoProgressFrame = frameNum;
                    sRiggedEvictNoProgressEpoch = sRiggedSliceEraseEpoch;
                }
            }
            if (arenaDeficient())
            {
                if (sRiggedBindArenaDeadVerts >= 64000u ||
                    sRiggedBindArenaDeadIndices >= 256000u ||
                    sSkinnedOutputArenaDeadVerts >= 64000u ||
                    availBindVerts.maxContig < minContigVerts ||
                    availBindIndices.maxContig < minContigIndices)
                {
                    sBindVertDemand.require(reqBindVerts, minContigVerts);
                    sBindIndexDemand.require(reqBindIndices, minContigIndices);
                    sSkinnedDemand.require(reqBindVerts, minContigVerts);
                    sPendingRiggedBindArenaCompaction = true;
                }
                return false;
            }
        }
        if (usedVerts == 0u)
        {
            // Never permanently starve a single large avatar batch when nothing else uploaded yet this frame.
            return true;
        }
        const bool isNearSelfBatch =
            (batchOwnerIdx > 0u && batchOwnerIdx < sRoFrameAvatarDecisions.size()) &&
            ((sRoFrameAvatarDecisions[batchOwnerIdx].hasSelfAnchor &&
              sRoFrameAvatarDecisions[batchOwnerIdx].selfDistSq <=
                  firedodo_d3d12_avatar_impostor::kSelfProximityRankPriorityDistSq) ||
             (sRoFrameAvatarDecisions[batchOwnerIdx].distSq <=
              firedodo_d3d12_avatar_impostor::kSelfProximityRankPriorityDistSq));
        if (extraPlannedVerts > 0u || extraPlannedBytes > 0u)
        {
            if (inInitialWarmupWindow || (sRiggedArrivalBurstFrames <= 64u) || isRiggedCameraJumpBurstActive())
            {
                // Paket D: Always include the incoming batch's vertices/bytes in the burst cap
                // (prevents 45+49 = 94 MB single-frame bursts that blow past the 32 MB warm upload
                // ring and trigger 40-65 ms UploadResourceCreate stalls on the render thread).
                const U64 burstVertCap = gHeadlessClient
                    ? static_cast<U64>(kMaxRiggedBindUploadVertsPerFrame)
                    : 393216ull;
                const U64 burstByteCap = gHeadlessClient
                    ? kMaxRiggedBindUploadBytesPerFrame
                    : (24ull * 1024ull * 1024ull);
                return (usedVerts + static_cast<U64>(totalBatchVerts) <= burstVertCap) &&
                       (usedBytes + totalBatchBytes <= burstByteCap);
            }
            if (isNearSelfBatch)
            {
                return (usedVerts + static_cast<U64>(totalBatchVerts) <= kMaxBakeBurstBindUploadVertsPerFrame) &&
                       (usedBytes + totalBatchBytes <= kMaxBakeBurstBindUploadBytesPerFrame);
            }
            return (usedVerts + static_cast<U64>(totalBatchVerts) <= kSteadyRiggedBindUploadVertsPerFrame) &&
                   (usedBytes + totalBatchBytes <= kSteadyRiggedBindUploadBytesPerFrame);
        }
        // Paket K: Once any rigged upload has occurred this frame in interactive mode, pace a second
        // non-self avatar batch inside the 24 MiB / 393k vert warm upload window so two heavy avatars
        // never stack into an 84 MB single-frame spike (even when extraPlannedVerts == 0).
        if (!gHeadlessClient && !(avatar && avatar->isSelf()) && !riggedBindProbe && usedVerts > 0u)
        {
            constexpr U64 kSecondBatchWarmVertCap = 393216ull;
            constexpr U64 kSecondBatchWarmByteCap = 24ull * 1024ull * 1024ull;
            if ((usedVerts + static_cast<U64>(totalBatchVerts) > kSecondBatchWarmVertCap) ||
                (usedBytes + totalBatchBytes > kSecondBatchWarmByteCap))
            {
                return false;
            }
        }
        return canAdmitRiggedSliceUpload(avatar, totalBatchVerts, totalBatchIndices);
    }

    void SceneGBufferRecorder::stageAsyncPackedRiggedSliceToDelta(
        D3D12CachedRiggedSlice& rSlice,
        const firedodo_rigged_async_pack::PackedRiggedSliceResult& packed,
        U32& outPreStagedVerts,
        U32& outPreStagedIndices,
        U32& outPreStagedVertOff,
        U32& outPreStagedIdxOff) noexcept
    {
        rSlice.bindVerts.clear();
        rSlice.localIndices.clear();
        const U32 packedVerts = static_cast<U32>(packed.bindVerts.size());
        const U32 packedIndices = static_cast<U32>(packed.indices.size());
        if (packedVerts < 3u || packedIndices < 3u)
        {
            outPreStagedVerts = 0u;
            outPreStagedIndices = 0u;
            outPreStagedVertOff = 0u;
            outPreStagedIdxOff = 0u;
            rSlice.emittedIndexCount = 0u;
            return;
        }
        outPreStagedVertOff = static_cast<U32>(sRiggedBindArenaDeltaVerts.size());
        const std::size_t needVerts = static_cast<std::size_t>(outPreStagedVertOff) + packedVerts;
        if (sRiggedBindArenaDeltaVerts.capacity() < needVerts)
        {
            sRiggedBindArenaDeltaVerts.reserve(
                std::max<std::size_t>({needVerts, sRiggedBindArenaDeltaVerts.capacity() * 2u, 65536u}));
        }
        sRiggedBindArenaDeltaVerts.resize(needVerts);
        std::memcpy(
            sRiggedBindArenaDeltaVerts.data() + outPreStagedVertOff,
            packed.bindVerts.data(),
            static_cast<std::size_t>(packedVerts) * sizeof(GpuRiggedBindVertex64));
        outPreStagedVerts = packedVerts;

        outPreStagedIdxOff = static_cast<U32>(sRiggedBindArenaDeltaIndices.size());
        const std::size_t needIdx = static_cast<std::size_t>(outPreStagedIdxOff) + packedIndices;
        if (sRiggedBindArenaDeltaIndices.capacity() < needIdx)
        {
            sRiggedBindArenaDeltaIndices.reserve(
                std::max<std::size_t>({needIdx, sRiggedBindArenaDeltaIndices.capacity() * 2u, 131072u}));
        }
        sRiggedBindArenaDeltaIndices.resize(needIdx);
        std::memcpy(
            sRiggedBindArenaDeltaIndices.data() + outPreStagedIdxOff,
            packed.indices.data(),
            static_cast<std::size_t>(packedIndices) * sizeof(U32));
        outPreStagedIndices = packedIndices;
        rSlice.emittedIndexCount = packedIndices;
    }

    bool SceneGBufferRecorder::ensureSliceInRiggedBindArena(
        D3D12CachedRiggedSlice& rSlice,
        U64 key,
        const LLVOAvatar* avatar,
        U32 preStagedVerts,
        U32 preStagedIndices,
        U32 preStagedVertOff,
        U32 preStagedIdxOff)
    {
        const bool isPreStaged = (preStagedVerts > 0u);
        auto rollbackPreStagedToSlice = [&]() {
            if (!isPreStaged) return;
            if (sLiveRiggedCpuStagingBytes < kMaxRetainedRiggedCpuStagingHeapBytes)
            {
                rSlice.bindVerts.assign(
                    sRiggedBindArenaDeltaVerts.begin() + preStagedVertOff,
                    sRiggedBindArenaDeltaVerts.begin() + preStagedVertOff + preStagedVerts);
                rSlice.localIndices.assign(
                    sRiggedBindArenaDeltaIndices.begin() + preStagedIdxOff,
                    sRiggedBindArenaDeltaIndices.begin() + preStagedIdxOff + preStagedIndices);
            }
            else
            {
                std::vector<GpuRiggedBindVertex64>().swap(rSlice.bindVerts);
                std::vector<U32>().swap(rSlice.localIndices);
            }
            sRiggedBindArenaDeltaVerts.resize(preStagedVertOff);
            sRiggedBindArenaDeltaIndices.resize(preStagedIdxOff);
            syncRiggedSliceHeapBytes(rSlice);
        };
        if (!isPreStaged &&
            rSlice.riggedArenaGeneration == sRiggedBindArenaGeneration &&
            rSlice.emittedIndexCount >= 3u)
        {
            return true;
        }
        const U32 wantVerts = isPreStaged ? preStagedVerts : static_cast<U32>(rSlice.bindVerts.size());
        const U32 wantIndices = isPreStaged ? preStagedIndices : static_cast<U32>(rSlice.localIndices.size());
        if (wantVerts < 3u || wantIndices < 3u)
        {
            if (isPreStaged)
            {
                sRiggedBindArenaDeltaVerts.resize(preStagedVertOff);
                sRiggedBindArenaDeltaIndices.resize(preStagedIdxOff);
            }
            return false;
        }
        const U64 sliceUploadBytes =
            static_cast<U64>(wantVerts) * sizeof(GpuRiggedBindVertex64) +
            static_cast<U64>(wantIndices) * sizeof(U32);
        // Round 24: owner of this upload, for the reason of a later 3D dropout.
        const U32 waitOwner = rSlice.ownerAvatarLocalId != 0u ? rSlice.ownerAvatarLocalId :
            (avatar != nullptr ? static_cast<U32>(avatar->getLocalID()) : 0u);
        if (!canAdmitRiggedSliceUpload(avatar, wantVerts, wantIndices))
        {
            if (sBakeRedirect.active)
            {
                sBakeRedirect.abortedByUploadCap = true;
                ++frameDeferredBakeSlices;
            }
            noteRigOwnerUploadWait(waitOwner, frameNum, false);
            rollbackPreStagedToSlice();
            return false;
        }

        // Round 38: others allocate below the own avatar's reserve at the top of the arena.
        const U32 effBindVertCap = riggedArenaEffectiveVertCap();
        const U32 effBindIdxCap = riggedArenaEffectiveIndexCap();
        const U32 othersVertLimit = riggedBindSpanLimit(effBindVertCap, kSelfRiggedBindReserveVerts, false);
        const U32 othersIdxLimit = riggedBindSpanLimit(effBindIdxCap, kSelfRiggedBindReserveIndices, false);
        const U32 vertLimit = rSlice.isSelfOwner ? effBindVertCap : othersVertLimit;
        const U32 idxLimit = rSlice.isSelfOwner ? effBindIdxCap : othersIdxLimit;
        U32 allocBaseVert = 0u;
        bool gotVertSpan = allocRetiredRiggedArenaSpanLowestOffsetOrBump(
            sRiggedBindFreeVertSpans,
            sRiggedBindArenaTotalVerts,
            effBindVertCap,
            wantVerts,
            allocBaseVert,
            sRiggedBindArenaDeadVerts,
            frameNum,
            vertLimit);
        if (!gotVertSpan)
        {
            evictIdleRiggedSlicesForArenaSpace(
                &rSlice,
                RiggedBindPressure::BindVertexArena,
                std::max<U32>(wantVerts * 4u, 262144u),
                0u,
                0u);
            gotVertSpan = allocRetiredRiggedArenaSpanLowestOffsetOrBump(
                sRiggedBindFreeVertSpans,
                sRiggedBindArenaTotalVerts,
                effBindVertCap,
                wantVerts,
                allocBaseVert,
                sRiggedBindArenaDeadVerts,
                frameNum,
                vertLimit);
            if (!gotVertSpan)
            {
                sRiggedEvictNoProgressFrame = frameNum;
                sRiggedEvictNoProgressEpoch = sRiggedSliceEraseEpoch;
                if (sRiggedBindArenaDeadVerts >= 64000u)
                {
                    sBindVertDemand.require(wantVerts, wantVerts);
                    sPendingRiggedBindArenaCompaction = true;
                    if (rSlice.isSelfOwner) sSelfRiggedBindDemand = true; // Round 25
                }
                if (rSlice.isSelfOwner) noteSelfRiggedBindFail(wantVerts, 0u); // Round 26
                noteRigOwnerUploadWait(waitOwner, frameNum, true);
                rollbackPreStagedToSlice();
                return false;
            }
        }

        U32 allocFirstIdx = 0u;
        bool gotIdxSpan = allocRetiredRiggedArenaSpanLowestOffsetOrBump(
            sRiggedBindFreeIdxSpans,
            sRiggedBindArenaTotalIndices,
            effBindIdxCap,
            wantIndices,
            allocFirstIdx,
            sRiggedBindArenaDeadIndices,
            frameNum,
            idxLimit);
        if (!gotIdxSpan)
        {
            evictIdleRiggedSlicesForArenaSpace(
                &rSlice,
                RiggedBindPressure::BindIndexArena,
                0u,
                std::max<U32>(wantIndices * 4u, 1048576u),
                0u);
            gotIdxSpan = allocRetiredRiggedArenaSpanLowestOffsetOrBump(
                sRiggedBindFreeIdxSpans,
                sRiggedBindArenaTotalIndices,
                effBindIdxCap,
                wantIndices,
                allocFirstIdx,
                sRiggedBindArenaDeadIndices,
                frameNum,
                idxLimit);
            if (!gotIdxSpan)
            {
                sRiggedEvictNoProgressFrame = frameNum;
                sRiggedEvictNoProgressEpoch = sRiggedSliceEraseEpoch;
                sRiggedBindFreeVertSpans.push_back(RetiredRiggedArenaSpan{allocBaseVert, wantVerts, 0u});
                sRiggedBindArenaDeadVerts = std::min<U32>(sRiggedBindArenaTotalVerts, sRiggedBindArenaDeadVerts + wantVerts);
                if (sRiggedBindArenaDeadIndices >= 256000u)
                {
                    sBindIndexDemand.require(wantIndices, wantIndices);
                    sPendingRiggedBindArenaCompaction = true;
                    if (rSlice.isSelfOwner) sSelfRiggedBindDemand = true; // Round 25
                }
                if (rSlice.isSelfOwner) noteSelfRiggedBindFail(0u, wantIndices); // Round 26
                noteRigOwnerUploadWait(waitOwner, frameNum, true);
                rollbackPreStagedToSlice();
                return false;
            }
        }

        if (rSlice.isSelfOwner &&
            (static_cast<U64>(allocBaseVert) + wantVerts > othersVertLimit ||
             static_cast<U64>(allocFirstIdx) + wantIndices > othersIdxLimit))
        {
            ++sHardCompactGate.selfReserveAllocs; // Round 38
        }
        const U32 srcDeltaVertOff = isPreStaged ? preStagedVertOff : static_cast<U32>(sRiggedBindArenaDeltaVerts.size());
        const U32 srcDeltaIdxOff = isPreStaged ? preStagedIdxOff : static_cast<U32>(sRiggedBindArenaDeltaIndices.size());
        rSlice.riggedArenaBaseVert = allocBaseVert;
        rSlice.riggedArenaFirstIdx = allocFirstIdx;
        rSlice.emittedIndexCount = wantIndices;
        if (!isPreStaged)
        {
            const std::size_t needDeltaVerts =
                static_cast<std::size_t>(srcDeltaVertOff) + static_cast<std::size_t>(wantVerts);
            if (sRiggedBindArenaDeltaVerts.capacity() < needDeltaVerts)
            {
                sRiggedBindArenaDeltaVerts.reserve(
                    std::max<std::size_t>({needDeltaVerts, sRiggedBindArenaDeltaVerts.capacity() * 2u, 65536u}));
            }
            const std::size_t needDeltaIndices =
                static_cast<std::size_t>(srcDeltaIdxOff) + static_cast<std::size_t>(wantIndices);
            if (sRiggedBindArenaDeltaIndices.capacity() < needDeltaIndices)
            {
                sRiggedBindArenaDeltaIndices.reserve(
                    std::max<std::size_t>({needDeltaIndices, sRiggedBindArenaDeltaIndices.capacity() * 2u, 131072u}));
            }
            sRiggedBindArenaDeltaVerts.insert(
                sRiggedBindArenaDeltaVerts.end(),
                rSlice.bindVerts.begin(),
                rSlice.bindVerts.end());
            sRiggedBindArenaDeltaIndices.insert(
                sRiggedBindArenaDeltaIndices.end(),
                rSlice.localIndices.begin(),
                rSlice.localIndices.end());
        }
        appendCoalescedRiggedCopySpanImpl(sRiggedBindCopyVertSpans, allocBaseVert, srcDeltaVertOff, wantVerts);
        appendCoalescedRiggedCopySpanImpl(sRiggedBindCopyIdxSpans, allocFirstIdx, srcDeltaIdxOff, wantIndices);
        sFrameRiggedBindUploadVerts += wantVerts;
        sFrameRiggedBindUploadBytes += sliceUploadBytes;
        if (sBakeRedirect.active)
        {
            sFrameBakeRiggedBindUploadVerts += wantVerts;
            sFrameBakeRiggedBindUploadBytes += sliceUploadBytes;
        }
        if (sBakeRedirect.active && activeHarvestAvatarDecIdx > 0u &&
            activeHarvestAvatarDecIdx < sRoFrameAvatarDecisions.size())
        {
            const auto& outfit = sRoFrameAvatarDecisions[activeHarvestAvatarDecIdx];
            if (outfit.isBakingImpostorThisFrame && !outfit.hasActiveCompleteImpostor)
            {
                // Charge once, after both ranges have been obtained, including animesh parts.
                sColdBindUploads.charge(wantVerts, sliceUploadBytes);
            }
        }
        if (avatar && !avatar->isDead())
        {
            const U32 avUploadId = static_cast<U32>(avatar->getLocalID());
            if (avUploadId != 0u)
            {
                sFrameAdmittedUploadAvatarIds.insert(avUploadId);
            }
        }
        if (bindMissHistory)
        {
            rSlice.bindDiagnosticOwner = avatar ? avatar->getID() : LLUUID::null;
            rSlice.bindTextureWaitObserved = false;
            const auto miss = bindMissHistory->consume(key, rSlice.vboSerial, rSlice.bindDiagnosticOwner, rSlice.vboEpoch);
            if (sBakeRedirect.active)
            {
                auto& total = bakeBindMisses[static_cast<std::size_t>(miss.reason)];
                ++total.slices;
                total.bytes += sliceUploadBytes;
                if (miss.pressure != RiggedBindPressure::None)
                {
                    auto& pressure = bakeBindPressure[static_cast<std::size_t>(miss.pressure) - 1u];
                    ++pressure.slices;
                    pressure.bytes += sliceUploadBytes;
                }
            }
            if (riggedBindProbe && riggedBindProbe->record)
            {
                riggedBindProbe->record(riggedBindProbe->owner,
                    {miss.reason, frameNum, rSlice.ownerAvatarLocalId, key, sliceUploadBytes, sBakeRedirect.active, miss.pressure});
            }
        }
        rSlice.riggedArenaGeneration = sRiggedBindArenaGeneration;
        rSlice.riggedShadowFirstIdx = 0u;
        rSlice.riggedShadowIdxCount = 0u;
        rSlice.riggedShadowLodTried = false;
        tryAttachRiggedShadowLodSpan(rSlice, idxLimit);
        rSlice.bindVerts.clear();
        if (rSlice.bindVerts.capacity() <= 65536u &&
            sBuildSliceBindVertsScratch.capacity() < rSlice.bindVerts.capacity())
        {
            std::swap(rSlice.bindVerts, sBuildSliceBindVertsScratch);
        }
        std::vector<GpuRiggedBindVertex64>().swap(rSlice.bindVerts);
        std::vector<D3D12NativeSceneVertex>().swap(rSlice.skinnedVerts);
        std::vector<D3D12PreunpackedRiggedWeight>().swap(rSlice.unpackedWeights);
        rSlice.localIndices.clear();
        if (rSlice.localIndices.capacity() <= 262144u &&
            sBuildSliceLocalIndicesScratch.capacity() < rSlice.localIndices.capacity())
        {
            std::swap(rSlice.localIndices, sBuildSliceLocalIndicesScratch);
        }
        std::vector<U32>().swap(rSlice.localIndices);
        syncRiggedSliceHeapBytes(rSlice);
        return true;
    }

    std::uint64_t SceneGBufferRecorder::makeSkinPaletteHistoryKey(
        const LLVOAvatar* avatarPtr,
        U64 skinKey,
        U64 skinHash,
        U32 jointCount) noexcept
    {
        std::uint64_t histKey = 14695981039346656037ULL;
        histKey = (histKey ^ static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(avatarPtr))) * 1099511628211ULL;
        histKey = (histKey ^ skinKey) * 1099511628211ULL;
        histKey = (histKey ^ skinHash) * 1099511628211ULL;
        histKey = (histKey ^ static_cast<std::uint64_t>(jointCount)) * 1099511628211ULL;
        return (histKey != 0u) ? histKey : 1ULL;
    }

    void SceneGBufferRecorder::seedSkinPaletteHistoryBoundsMainThread(
        FrameAvatarSkinPaletteEntry& entry,
        const LLVOAvatar* avatarPtr)
    {
        if (frameCameraTeleportCut32m || !avatarPtr || entry.paletteJointCount == 0u)
        {
            return;
        }
        const std::uint64_t histKey = makeSkinPaletteHistoryKey(
            avatarPtr, entry.skinKey, entry.skinHash, entry.paletteJointCount);
        entry.historyKey = histKey;
        const auto itHist = sPersistentBonePaletteHistory.find(histKey);
        if (itHist != sPersistentBonePaletteHistory.end() &&
            itHist->second.hasLastJointWorldBBox &&
            itHist->second.lastBboxJointCount == entry.paletteJointCount &&
            itHist->second.lastBboxExactPoseHash != 0u)
        {
            entry.cachedHistExactPoseHash = itHist->second.lastBboxExactPoseHash;
            entry.cachedHistPoseHash = itHist->second.lastBboxPoseHash;
            entry.cachedHistJointCount = itHist->second.lastBboxJointCount;
            entry.cachedHistPelvisWorld = itHist->second.lastPelvisWorld;
            entry.cachedHistRootWorld = itHist->second.lastRootWorld;
            entry.cachedHistJointWorldMin = itHist->second.lastJointWorldMin;
            entry.cachedHistJointWorldMax = itHist->second.lastJointWorldMax;
            entry.hasCachedHistPelvisWorld = itHist->second.hasLastPelvisWorld;
            entry.hasCachedHistRootWorld = itHist->second.hasLastRootWorld;
            entry.hasCachedHistJointWorldBBox = true;
        }
    }

    bool SceneGBufferRecorder::tryReuseUnchangedThrottledSkinPaletteMainThread(
        FrameAvatarSkinPaletteEntry& entry,
        LLVOAvatar* avatarPtr)
    {
        if (frameCameraTeleportCut32m ||
            !avatarPtr ||
            !entry.hasCachedHistJointWorldBBox ||
            entry.cachedHistPoseHash == 0u ||
            entry.cachedHistExactPoseHash == 0u ||
            entry.paletteJointCount == 0u ||
            entry.paletteJointCount != entry.cachedHistJointCount)
        {
            return false;
        }
        resolveAvatarPelvisAndRootWorld(
            avatarPtr,
            entry.pelvisWorld,
            entry.hasPelvisWorld,
            entry.rootWorld,
            entry.hasRootWorld);
        if (entry.hasPelvisWorld != entry.hasCachedHistPelvisWorld ||
            entry.hasRootWorld != entry.hasCachedHistRootWorld)
        {
            return false;
        }
        if (entry.hasPelvisWorld &&
            (std::fabs(entry.pelvisWorld[0] - entry.cachedHistPelvisWorld[0]) > 1e-4f ||
             std::fabs(entry.pelvisWorld[1] - entry.cachedHistPelvisWorld[1]) > 1e-4f ||
             std::fabs(entry.pelvisWorld[2] - entry.cachedHistPelvisWorld[2]) > 1e-4f))
        {
            return false;
        }
        if (entry.hasRootWorld &&
            (std::fabs(entry.rootWorld[0] - entry.cachedHistRootWorld[0]) > 1e-4f ||
             std::fabs(entry.rootWorld[1] - entry.cachedHistRootWorld[1]) > 1e-4f ||
             std::fabs(entry.rootWorld[2] - entry.cachedHistRootWorld[2]) > 1e-4f))
        {
            return false;
        }
        entry.palettePoseHash = entry.cachedHistPoseHash;
        entry.exactPoseHash = entry.cachedHistExactPoseHash;
        entry.jointWorldMin = entry.cachedHistJointWorldMin;
        entry.jointWorldMax = entry.cachedHistJointWorldMax;
        entry.hasJointWorldBBox = true;
        finalizeSkinPaletteHistoryMainThread(entry);
        return true;
    }

    void SceneGBufferRecorder::computeSkinPalettePoseAndBoundsWorkerSafe(
        FrameAvatarSkinPaletteEntry& entry,
        LLVOAvatar* avatarPtr) noexcept
    {
        if (!avatarPtr || !entry.skinInfoPtr || !entry.palettePtr || entry.paletteJointCount == 0u)
        {
            return;
        }
        const LLMeshSkinInfo* skinInfoPtr = entry.skinInfoPtr;
        if (entry.historyKey == 0u)
        {
            entry.historyKey = makeSkinPaletteHistoryKey(
                avatarPtr, entry.skinKey, entry.skinHash, entry.paletteJointCount);
        }

        computeBonePalettePoseAndExactHashes(
            entry.palettePtr,
            entry.paletteJointCount,
            entry.palettePoseHash,
            entry.exactPoseHash,
            entry.jointQuantHashes32.data(),
            static_cast<U32>(entry.jointQuantHashes32.size()),
            &entry.jointQuantHashCount);

        resolveAvatarPelvisAndRootWorld(
            avatarPtr,
            entry.pelvisWorld,
            entry.hasPelvisWorld,
            entry.rootWorld,
            entry.hasRootWorld);

        const bool canReuseCachedHistBounds =
            entry.hasCachedHistJointWorldBBox &&
            entry.exactPoseHash == entry.cachedHistExactPoseHash &&
            entry.paletteJointCount == entry.cachedHistJointCount &&
            entry.hasPelvisWorld == entry.hasCachedHistPelvisWorld &&
            entry.hasRootWorld == entry.hasCachedHistRootWorld &&
            (!entry.hasPelvisWorld ||
             (std::fabs(entry.pelvisWorld[0] - entry.cachedHistPelvisWorld[0]) <= 1e-4f &&
              std::fabs(entry.pelvisWorld[1] - entry.cachedHistPelvisWorld[1]) <= 1e-4f &&
              std::fabs(entry.pelvisWorld[2] - entry.cachedHistPelvisWorld[2]) <= 1e-4f)) &&
            (!entry.hasRootWorld ||
             (std::fabs(entry.rootWorld[0] - entry.cachedHistRootWorld[0]) <= 1e-4f &&
              std::fabs(entry.rootWorld[1] - entry.cachedHistRootWorld[1]) <= 1e-4f &&
              std::fabs(entry.rootWorld[2] - entry.cachedHistRootWorld[2]) <= 1e-4f));
        if (canReuseCachedHistBounds)
        {
            entry.jointWorldMin = entry.cachedHistJointWorldMin;
            entry.jointWorldMax = entry.cachedHistJointWorldMax;
            entry.hasJointWorldBBox = true;
            return;
        }

        {
            const LLVector3 avPos = avatarPtr->getPositionAgent();
            const std::array<float, 3> refAnchor = entry.hasPelvisWorld
                ? entry.pelvisWorld
                : (entry.hasRootWorld
                       ? entry.rootWorld
                       : std::array<float, 3>{avPos.mV[0], avPos.mV[1], avPos.mV[2]});
            if (std::isfinite(refAnchor[0]) && std::isfinite(refAnchor[1]) && std::isfinite(refAnchor[2]))
            {
                float jMinX = 1e30f, jMinY = 1e30f, jMinZ = 1e30f;
                float jMaxX = -1e30f, jMaxY = -1e30f, jMaxZ = -1e30f;
                auto addJointPt = [&](float px, float py, float pz, float maxDistSq) noexcept {
                    if (!std::isfinite(px) || !std::isfinite(py) || !std::isfinite(pz)) return;
                    const float dx = px - refAnchor[0];
                    const float dy = py - refAnchor[1];
                    const float dz = pz - refAnchor[2];
                    if ((dx * dx + dy * dy + dz * dz) <= maxDistSq)
                    {
                        jMinX = std::min(jMinX, px);
                        jMinY = std::min(jMinY, py);
                        jMinZ = std::min(jMinZ, pz);
                        jMaxX = std::max(jMaxX, px);
                        jMaxY = std::max(jMaxY, py);
                        jMaxZ = std::max(jMaxZ, pz);
                    }
                };
                if (entry.hasPelvisWorld)
                {
                    addJointPt(entry.pelvisWorld[0], entry.pelvisWorld[1], entry.pelvisWorld[2], 12.0f * 12.0f);
                }
                if (entry.hasRootWorld)
                {
                    addJointPt(entry.rootWorld[0], entry.rootWorld[1], entry.rootWorld[2], 12.0f * 12.0f);
                }
                for (U32 bi = 0u; bi < entry.paletteJointCount; ++bi)
                {
                    const F32* pm = entry.palettePtr[bi].getF32ptr();
                    addJointPt(pm[12], pm[13], pm[14], 8.0f * 8.0f);
                }
                if (skinInfoPtr->mJointNumsInitialized)
                {
                    const std::size_t skelCount = avatarPtr->getSkeletonJointCount();
                    for (S32 jNum : skinInfoPtr->mJointNums)
                    {
                        if (jNum >= 0 && static_cast<std::size_t>(jNum) < skelCount)
                        {
                            if (LLJoint* skJoint = avatarPtr->getSkeletonJoint(jNum))
                            {
                                const auto& jm = skJoint->getWorldMatrix().mMatrix;
                                addJointPt(jm[3][0], jm[3][1], jm[3][2], 12.0f * 12.0f);
                            }
                        }
                    }
                }
                if (jMinX <= jMaxX && jMinY <= jMaxY && jMinZ <= jMaxZ)
                {
                    entry.jointWorldMin = {jMinX, jMinY, jMinZ};
                    entry.jointWorldMax = {jMaxX, jMaxY, jMaxZ};
                    entry.hasJointWorldBBox = true;
                }
            }
        }
    }

    void SceneGBufferRecorder::finalizeSkinPaletteHistoryMainThread(
        FrameAvatarSkinPaletteEntry& entry)
    {
        if (!frameCameraTeleportCut32m && entry.historyKey != 0u)
        {
            auto itHist = sPersistentBonePaletteHistory.find(entry.historyKey);
            if (itHist != sPersistentBonePaletteHistory.end() &&
                itHist->second.lastFrameNum < frameNum)
            {
                if ((frameNum - itHist->second.lastFrameNum) <= 2u && entry.hasRootWorld)
                {
                    const float adx = entry.rootWorld[0] - itHist->second.lastAnchorWorldPos[0];
                    const float ady = entry.rootWorld[1] - itHist->second.lastAnchorWorldPos[1];
                    const float adz = entry.rootWorld[2] - itHist->second.lastAnchorWorldPos[2];
                    const float jumpSq = adx * adx + ady * ady + adz * adz;
                    if (std::isfinite(jumpSq) && jumpSq > 1e-6f && jumpSq <= (4.0f * 4.0f))
                    {
                        entry.anchorJumpDelta = {adx, ady, adz};
                        entry.hasAnchorJumpDelta = true;
                    }
                }
                if (itHist->second.lastPoseHash == entry.palettePoseHash &&
                    itHist->second.lastExactPoseHash == entry.exactPoseHash &&
                    (frameNum - itHist->second.lastFrameNum) <= 8u)
                {
                    itHist->second.lastFrameNum = frameNum;
                }
            }
            if (entry.hasJointWorldBBox)
            {
                auto& histBoundsSlot = (itHist != sPersistentBonePaletteHistory.end())
                    ? itHist->second
                    : sPersistentBonePaletteHistory[entry.historyKey];
                histBoundsSlot.lastBboxJointCount = entry.paletteJointCount;
                histBoundsSlot.lastBboxExactPoseHash = entry.exactPoseHash;
                histBoundsSlot.lastBboxPoseHash = entry.palettePoseHash;
                histBoundsSlot.lastPelvisWorld = entry.pelvisWorld;
                histBoundsSlot.lastRootWorld = entry.rootWorld;
                histBoundsSlot.lastJointWorldMin = entry.jointWorldMin;
                histBoundsSlot.lastJointWorldMax = entry.jointWorldMax;
                histBoundsSlot.hasLastPelvisWorld = entry.hasPelvisWorld;
                histBoundsSlot.hasLastRootWorld = entry.hasRootWorld;
                histBoundsSlot.hasLastJointWorldBBox = true;
            }
        }
    }

    FrameAvatarSkinPaletteEntry* SceneGBufferRecorder::resolveFrameAvatarSkinPalette(
        LLVOAvatar* avatarPtr,
        const LLMeshSkinInfo* skinInfoPtr)
    {
        if (!avatarPtr || avatarPtr->isDead() || !skinInfoPtr)
        {
            return nullptr;
        }
        bool existed = false;
        FrameAvatarSkinPaletteEntry* entry = sFrameAvatarSkinPaletteCache.findOrInsert(avatarPtr, skinInfoPtr, existed);
        if (!entry)
        {
            return nullptr;
        }
        if (existed)
        {
            return (entry->palettePtr != nullptr && entry->paletteJointCount > 0u) ? entry : nullptr;
        }
        const auto& palette = avatarPtr->updateSkinInfoCanonicalMatrixPalette(skinInfoPtr);
        if (palette.empty())
        {
            entry->palettePtr = nullptr;
            entry->paletteJointCount = 0u;
            return nullptr;
        }
        entry->palettePtr = palette.data();
        entry->paletteJointCount = static_cast<U32>(palette.size());
        entry->skinHash = skinInfoPtr->mHash;
        seedSkinPaletteHistoryBoundsMainThread(*entry, avatarPtr);
        computeSkinPalettePoseAndBoundsWorkerSafe(*entry, avatarPtr);
        finalizeSkinPaletteHistoryMainThread(*entry);
        return entry;
    }

    U32 SceneGBufferRecorder::emitOrReuseBonePalette(
        FrameAvatarSkinPaletteEntry* cachedPalEntry,
        const LLMatrix4a* skinPalettePtr,
        U32 paletteJointCount,
        const LLVOAvatar* avatarPtr,
        const LLMeshSkinInfo* skinInfoPtr,
        U64 skinHash,
        U32 fallbackObjId,
        std::uint64_t palettePoseHash,
        bool& outHasValidPrev)
    {
        if (cachedPalEntry && cachedPalEntry->emittedToGpu)
        {
            outHasValidPrev = cachedPalEntry->hasValidPrevPal;
            return cachedPalEntry->emittedPaletteRowOffset;
        }

        std::uint64_t histKey = cachedPalEntry ? cachedPalEntry->historyKey : 0u;
        if (histKey == 0u)
        {
            histKey = 14695981039346656037ULL;
            const std::uint64_t avId = avatarPtr
                ? static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(avatarPtr))
                : static_cast<std::uint64_t>(fallbackObjId);
            histKey = (histKey ^ avId) * 1099511628211ULL;
            histKey = (histKey ^ static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(skinInfoPtr))) * 1099511628211ULL;
            histKey = (histKey ^ skinHash) * 1099511628211ULL;
            histKey = (histKey ^ static_cast<std::uint64_t>(paletteJointCount)) * 1099511628211ULL;
            if (histKey == 0u) histKey = 1ULL;
        }
        std::uint64_t exactPoseHash = (cachedPalEntry && cachedPalEntry->exactPoseHash != 0u)
            ? cachedPalEntry->exactPoseHash
            : 0u;
        if (exactPoseHash == 0u)
        {
            std::uint64_t unusedPoseHash = 0u;
            computeBonePalettePoseAndExactHashes(skinPalettePtr, paletteJointCount, unusedPoseHash, exactPoseHash);
        }

        const U32 rowOffsetFloat4 = static_cast<U32>(sCurrBonePaletteFloat4.size() / 4u);
        const std::size_t floatCount = static_cast<std::size_t>(paletteJointCount) * 12u;
        const std::size_t currStart = sCurrBonePaletteFloat4.size();
        sCurrBonePaletteFloat4.resize(currStart + floatCount);
        float* dstCurr = sCurrBonePaletteFloat4.data() + currStart;

        auto itHist = sPersistentBonePaletteHistory.find(histKey);
        const bool exactHistoryRowsMatch =
            !frameCameraTeleportCut32m &&
            itHist != sPersistentBonePaletteHistory.end() &&
            itHist->second.jointCount == paletteJointCount &&
            itHist->second.lastExactPoseHash == exactPoseHash &&
            itHist->second.lastArenaGeneration == sRiggedBindArenaGeneration &&
            itHist->second.rowsFloat4.size() == floatCount;

        if (exactHistoryRowsMatch)
        {
            std::memcpy(dstCurr, itHist->second.rowsFloat4.data(), floatCount * sizeof(float));
        }
        else if (cachedPalEntry &&
                 cachedPalEntry->hasPrepackedRows &&
                 cachedPalEntry->prepackedRowsFloatCount == floatCount &&
                 static_cast<std::size_t>(cachedPalEntry->prepackedRowsOffset) + floatCount <= sFramePrepackedBoneRows.size())
        {
            std::memcpy(
                dstCurr,
                sFramePrepackedBoneRows.data() + cachedPalEntry->prepackedRowsOffset,
                floatCount * sizeof(float));
        }
        else
        {
            for (U32 ji = 0u; ji < paletteJointCount; ++ji)
            {
                const F32* m = skinPalettePtr[ji].getF32ptr();
                float* r = dstCurr + static_cast<std::size_t>(ji) * 12u;
                const bool finiteMat =
                    std::isfinite(m[0]) && std::isfinite(m[1]) && std::isfinite(m[2]) &&
                    std::isfinite(m[4]) && std::isfinite(m[5]) && std::isfinite(m[6]) &&
                    std::isfinite(m[8]) && std::isfinite(m[9]) && std::isfinite(m[10]) &&
                    std::isfinite(m[12]) && std::isfinite(m[13]) && std::isfinite(m[14]);
                if (finiteMat)
                {
                    r[0] = m[0];  r[1] = m[4];  r[2] = m[8];   r[3] = m[12];
                    r[4] = m[1];  r[5] = m[5];  r[6] = m[9];   r[7] = m[13];
                    r[8] = m[2];  r[9] = m[6];  r[10] = m[10]; r[11] = m[14];
                }
                else
                {
                    r[0] = 1.0f; r[1] = 0.0f; r[2] = 0.0f; r[3] = 0.0f;
                    r[4] = 0.0f; r[5] = 1.0f; r[6] = 0.0f; r[7] = 0.0f;
                    r[8] = 0.0f; r[9] = 0.0f; r[10] = 1.0f; r[11] = 0.0f;
                }
            }
        }
        dstCurr = sCurrBonePaletteFloat4.data() + currStart;

        std::array<float, 3> curAnchorPos{dstCurr[3], dstCurr[7], dstCurr[11]};
        if (avatarPtr)
        {
            const LLVector3 avPos = avatarPtr->getPositionAgent();
            if (std::isfinite(avPos.mV[0]) && std::isfinite(avPos.mV[1]) && std::isfinite(avPos.mV[2]))
            {
                curAnchorPos = {avPos.mV[0], avPos.mV[1], avPos.mV[2]};
            }
        }

        bool usedPrevHistory = false;
        bool prevEqualsCurr = true;
        if (!frameCameraTeleportCut32m &&
            itHist != sPersistentBonePaletteHistory.end() &&
            itHist->second.jointCount == paletteJointCount &&
            itHist->second.rowsFloat4.size() == floatCount &&
            (itHist->second.lastFrameNum <= frameNum) &&
            (frameNum - itHist->second.lastFrameNum) <= 2u)
        {
            const float adx = curAnchorPos[0] - itHist->second.lastAnchorWorldPos[0];
            const float ady = curAnchorPos[1] - itHist->second.lastAnchorWorldPos[1];
            const float adz = curAnchorPos[2] - itHist->second.lastAnchorWorldPos[2];
            const float anchorJumpSq = adx * adx + ady * ady + adz * adz;
            if (std::isfinite(anchorJumpSq) && anchorJumpSq <= (16.0f * 16.0f))
            {
                prevEqualsCurr =
                    ((exactHistoryRowsMatch || itHist->second.lastPoseHash == palettePoseHash) &&
                     anchorJumpSq <= 1e-8f);
                if (!prevEqualsCurr)
                {
                    if (!sFrameHasAnyValidPrevBonePalette)
                    {
                        if (currStart > 0u)
                        {
                            sPrevBonePaletteFloat4.assign(
                                sCurrBonePaletteFloat4.begin(),
                                sCurrBonePaletteFloat4.begin() + static_cast<std::ptrdiff_t>(currStart));
                        }
                        sFrameHasAnyValidPrevBonePalette = true;
                    }
                    sPrevBonePaletteFloat4.insert(
                        sPrevBonePaletteFloat4.end(),
                        itHist->second.rowsFloat4.begin(),
                        itHist->second.rowsFloat4.end());
                    usedPrevHistory = true;
                }
            }
        }
        if (!usedPrevHistory && sFrameHasAnyValidPrevBonePalette)
        {
            sPrevBonePaletteFloat4.insert(
                sPrevBonePaletteFloat4.end(),
                sCurrBonePaletteFloat4.begin() + static_cast<std::ptrdiff_t>(currStart),
                sCurrBonePaletteFloat4.end());
        }

        auto& histSlot = (itHist != sPersistentBonePaletteHistory.end())
            ? itHist->second
            : sPersistentBonePaletteHistory[histKey];
        histSlot.lastFrameNum = frameNum;
        histSlot.jointCount = paletteJointCount;
        histSlot.lastPoseHash = palettePoseHash;
        histSlot.lastExactPoseHash = exactPoseHash;
        histSlot.lastArenaGeneration = sRiggedBindArenaGeneration;
        histSlot.lastAnchorWorldPos = curAnchorPos;
        if (!exactHistoryRowsMatch)
        {
            histSlot.rowsFloat4.assign(
                sCurrBonePaletteFloat4.begin() + static_cast<std::ptrdiff_t>(currStart),
                sCurrBonePaletteFloat4.end());
        }

        outHasValidPrev = usedPrevHistory && !prevEqualsCurr;
        if (cachedPalEntry)
        {
            cachedPalEntry->emittedToGpu = true;
            cachedPalEntry->emittedPaletteRowOffset = rowOffsetFloat4;
            cachedPalEntry->hasValidPrevPal = outHasValidPrev;
        }
        return rowOffsetFloat4;
    }

    U32 SceneGBufferRecorder::dispatchOrReuseGpuSkinnedSlice(
        D3D12CachedRiggedSlice& rSlice,
        U32 sliceVertCount,
        bool allowPoseRefreshThisFrame,
        bool allowPrevVelocityPalette,
        std::uint64_t skinPaletteHash,
        std::uint64_t fullPalettePoseHash,
        FrameAvatarSkinPaletteEntry* cachedAvatarPaletteEntry,
        const LLMatrix4a* skinPalettePtr,
        U32 skinPaletteCount,
        const LLVOAvatar* resolvedAvatar,
        const LLMeshSkinInfo* skinInfoPtr,
        U64 curSkinHash,
        U32 localObjId)
    {
        if (rSlice.lastEmittedFrame == frameNum &&
            rSlice.riggedArenaGeneration == sRiggedBindArenaGeneration &&
            rSlice.skinnedArenaGeneration == sRiggedBindArenaGeneration)
        {
            return rSlice.emittedSkinnedBaseVert;
        }
        const U32 outSkinnedBaseVert = rSlice.persistentSkinnedBaseVert;
        const bool firstSkinForSlot = (rSlice.lastGpuSkinnedFrame == 0u);
        const bool needGpuSkinDispatch =
            firstSkinForSlot ||
            (allowPoseRefreshThisFrame && (skinPaletteHash != rSlice.lastGpuSkinnedPoseHash));

        const bool isSelfSlice = (resolvedAvatar != nullptr && resolvedAvatar->isSelf());
        if (isSelfSlice && sFrameSelfRiggedFirstPoseHash == 0u)
        {
            sFrameSelfRiggedFirstPoseHash = skinPaletteHash;
        }
        if (needGpuSkinDispatch)
        {
            bool hasValidPrevPal = false;
            const U32 paletteRowOffset = emitOrReuseBonePalette(
                cachedAvatarPaletteEntry,
                skinPalettePtr,
                skinPaletteCount,
                resolvedAvatar,
                skinInfoPtr,
                curSkinHash,
                localObjId,
                fullPalettePoseHash != 0u ? fullPalettePoseHash : skinPaletteHash,
                hasValidPrevPal);
            const bool usePrevPalette = (!firstSkinForSlot && allowPrevVelocityPalette && hasValidPrevPal);
            GpuSkinJob32 job{};
            job.bindBaseVert = rSlice.riggedArenaBaseVert;
            job.vertexCount = sliceVertCount;
            job.outSkinnedBaseVert = outSkinnedBaseVert;
            job.currPaletteRowOffset = paletteRowOffset;
            job.prevPaletteRowOffset = paletteRowOffset;
            job.maxPaletteJoints = skinPaletteCount;
            job.flags = usePrevPalette ? kFiredodoSkinJobFlagUsePrevPalette : 0u;
            job.pad1 = 0u;
            sFrameGpuSkinJobs.push_back(job);
            sFrameGpuSkinVertsDispatched += sliceVertCount;
            if (isSelfSlice)
            {
                ++sFrameSelfRiggedSlicesDispatched;
                sFrameSelfRiggedVertsDispatched += sliceVertCount;
            }
            rSlice.lastGpuSkinnedPoseHash = skinPaletteHash;
            rSlice.lastGpuSkinnedFrame = frameNum;
            rSlice.usePreviousSkinnedPosition = usePrevPalette;
        }
        else
        {
            // The retained current pose already represents both frames. The
            // previous-position SRV still holds the last dispatched pose pair.
            if (rSlice.usePreviousSkinnedPosition)
            {
                rSlice.usePreviousSkinnedPosition = false;
                sFas18Telemetry.skinSettleJobsSkippedTotal.fetch_add(1u, std::memory_order_relaxed);
            }
            ++sFrameGpuSkinPoseCacheHits;
            if (isSelfSlice)
            {
                ++sFrameSelfRiggedPoseHits;
            }
            if (!rSlice.jointBindBoxes.empty())
            {
                ++sFrameRiggedWeightedPoseHits;
            }
        }

        rSlice.lastEmittedFrame = frameNum;
        rSlice.emittedSkinnedBaseVert = outSkinnedBaseVert;
        return outSkinnedBaseVert;
    }

    std::uint64_t SceneGBufferRecorder::hashFloat32Bits(std::uint64_t h, float val) noexcept
    {
        std::uint32_t bits = 0u;
        std::memcpy(&bits, &val, sizeof(std::uint32_t));
        return (h ^ static_cast<std::uint64_t>(bits)) * 1099511628211ULL;
    }

    std::uint64_t SceneGBufferRecorder::computeFastDrawMatStateHashWithCache(
        const LLDrawInfo* di,
        DirectMatHashSlot* cacheSlots,
        std::size_t cacheMask) noexcept
    {
        std::uint64_t h = 14695981039346656037ULL;
        const U32 trialBits =
            (pbrRoleUvTrial ? 1u : 0u) |
            (pbrEmissiveRgbTrial ? 2u : 0u) |
            (pbrAuthoredMaskTrial ? 4u : 0u) |
            (pbrOpaqueModelOrigin ? 8u : 0u);
        h = (h ^ static_cast<std::uint64_t>(trialBits)) * 1099511628211ULL;
        if (di->mGLTFMaterial.notNull())
        {
            const LLGLTFMaterial* gm = di->mGLTFMaterial.get();
            const bool gmFailed = firedodoIsFailedFetchedGltfMaterial(gm);
            if (gmFailed)
            {
                h = (h ^ 0xFA11ED403ULL) * 1099511628211ULL;
                h = (h ^ static_cast<std::uint64_t>(di->mShiny)) * 1099511628211ULL;
                h = hashFloat32Bits(h, di->mSpecColor.mV[0]);
                h = hashFloat32Bits(h, di->mSpecColor.mV[1]);
                h = hashFloat32Bits(h, di->mSpecColor.mV[2]);
                h = hashFloat32Bits(h, di->mSpecColor.mV[3]);
                h = hashFloat32Bits(h, di->mEnvIntensity);
                return h;
            }
            const U32 fetchStateBits =
                (di->mGLTFMaterial->isFetching() ? 16u : 0u) |
                (di->mGLTFMaterial->isLoaded() ? 32u : 0u);
            const U32 effectiveTrialBits = trialBits | fetchStateBits;
            DirectMatHashSlot* slotPtr = nullptr;
            if (cacheSlots != nullptr)
            {
                const std::size_t slotIdx =
                    ((reinterpret_cast<std::uintptr_t>(gm) >> 4u) ^ (reinterpret_cast<std::uintptr_t>(gm) >> 15u)) & cacheMask;
                slotPtr = &cacheSlots[slotIdx];
                if (slotPtr->ptr == gm && slotPtr->frame == frameNum && slotPtr->trialBits == effectiveTrialBits)
                {
                    return slotPtr->hash;
                }
            }
            h = (h ^ static_cast<std::uint64_t>(fetchStateBits)) * 1099511628211ULL;
            h = hashFloat32Bits(h, gm->mBaseColor.mV[0]);
            h = hashFloat32Bits(h, gm->mBaseColor.mV[1]);
            h = hashFloat32Bits(h, gm->mBaseColor.mV[2]);
            h = hashFloat32Bits(h, gm->mBaseColor.mV[3]);
            h = hashFloat32Bits(h, gm->mEmissiveColor.mV[0]);
            h = hashFloat32Bits(h, gm->mEmissiveColor.mV[1]);
            h = hashFloat32Bits(h, gm->mEmissiveColor.mV[2]);
            h = hashFloat32Bits(h, gm->mRoughnessFactor);
            h = hashFloat32Bits(h, gm->mMetallicFactor);
            h = hashFloat32Bits(h, gm->mAlphaCutoff);
            h = (h ^ static_cast<std::uint64_t>(gm->mAlphaMode)) * 1099511628211ULL;
            h = (h ^ static_cast<std::uint64_t>(gm->mDoubleSided ? 1u : 0u)) * 1099511628211ULL;
            const bool ormMissing =
                di->mGLTFMaterial->mMetallicRoughnessTexture.notNull() &&
                di->mGLTFMaterial->mMetallicRoughnessTexture->isMissingAsset();
            h = (h ^ static_cast<std::uint64_t>(ormMissing ? 1u : 0u)) * 1099511628211ULL;
            for (const auto& tid : gm->mTextureId)
            {
                std::uint64_t u0 = 0u, u1 = 0u;
                std::memcpy(&u0, tid.mData + 0, 8u);
                std::memcpy(&u1, tid.mData + 8, 8u);
                h = (h ^ u0) * 1099511628211ULL;
                h = (h ^ u1) * 1099511628211ULL;
            }
            for (const auto& tf : gm->mTextureTransform)
            {
                h = hashFloat32Bits(h, tf.mScale.mV[0]);
                h = hashFloat32Bits(h, tf.mScale.mV[1]);
                h = hashFloat32Bits(h, tf.mOffset.mV[0]);
                h = hashFloat32Bits(h, tf.mOffset.mV[1]);
                h = hashFloat32Bits(h, tf.mRotation);
            }
            if (slotPtr != nullptr)
            {
                slotPtr->ptr = gm;
                slotPtr->frame = frameNum;
                slotPtr->trialBits = effectiveTrialBits;
                slotPtr->hash = h;
            }
            return h;
        }
        else if (di->mMaterial.notNull())
        {
            const LLMaterial* lm = di->mMaterial.get();
            DirectMatHashSlot* slotPtr = nullptr;
            if (cacheSlots != nullptr)
            {
                const std::size_t slotIdx =
                    ((reinterpret_cast<std::uintptr_t>(lm) >> 4u) ^ (reinterpret_cast<std::uintptr_t>(lm) >> 15u)) & cacheMask;
                slotPtr = &cacheSlots[slotIdx];
                if (slotPtr->ptr == lm && slotPtr->frame == frameNum && slotPtr->trialBits == trialBits)
                {
                    return slotPtr->hash;
                }
            }
            const LLColor4U& spCol = lm->getSpecularLightColor();
            const std::uint64_t pack =
                static_cast<std::uint64_t>(lm->getDiffuseAlphaMode()) |
                (static_cast<std::uint64_t>(lm->getAlphaMaskCutoff()) << 8u) |
                (static_cast<std::uint64_t>(lm->getSpecularLightExponent()) << 16u) |
                (static_cast<std::uint64_t>(lm->getEnvironmentIntensity()) << 24u) |
                (static_cast<std::uint64_t>(spCol.mV[0]) << 32u) |
                (static_cast<std::uint64_t>(spCol.mV[1]) << 40u) |
                (static_cast<std::uint64_t>(spCol.mV[2]) << 48u);
            h = (h ^ pack) * 1099511628211ULL;
            if (slotPtr != nullptr)
            {
                slotPtr->ptr = lm;
                slotPtr->frame = frameNum;
                slotPtr->trialBits = trialBits;
                slotPtr->hash = h;
            }
            return h;
        }
        else
        {
            h = hashFloat32Bits(h, di->mSpecColor.mV[0]);
            h = hashFloat32Bits(h, di->mSpecColor.mV[1]);
            h = hashFloat32Bits(h, di->mSpecColor.mV[2]);
            h = hashFloat32Bits(h, di->mSpecColor.mV[3]);
            h = hashFloat32Bits(h, di->mEnvIntensity);
        }
        return h;
    }

    std::uint64_t SceneGBufferRecorder::computeFastDrawMatStateHash(const LLDrawInfo* di) noexcept
    {
        static std::array<DirectMatHashSlot, 2048u> sMainMatHashCache{};
        return computeFastDrawMatStateHashWithCache(di, sMainMatHashCache.data(), sMainMatHashCache.size() - 1u);
    }

    void SceneGBufferRecorder::markVbRangeGlow(const LLVertexBuffer* vb, U32 vStart, U32 vEnd)
    {
        if (!vb || vEnd < vStart) return;
        const S32* prevHeadPtr = glowVbIntervalHeads.findPtr(vb);
        const S32 prevHead = prevHeadPtr ? *prevHeadPtr : -1;
        for (S32 idx = prevHead; idx >= 0; idx = glowVbIntervalNodes[static_cast<std::size_t>(idx)].nextIdx)
        {
            const auto& iv = glowVbIntervalNodes[static_cast<std::size_t>(idx)];
            if (iv.vStart == vStart && iv.vEnd == vEnd)
            {
                return;
            }
        }
        const S32 newIdx = static_cast<S32>(glowVbIntervalNodes.size());
        glowVbIntervalNodes.push_back(RenderedVbIntervalNode{vStart, vEnd, 0u, prevHead});
        glowVbIntervalHeads.set(vb, newIdx);
    }

    bool SceneGBufferRecorder::doesVbRangeHaveGlow(const LLVertexBuffer* vb, U32 vStart, U32 vEnd)
    {
        if (!vb) return false;
        const S32* headPtr = glowVbIntervalHeads.findPtr(vb);
        for (S32 idx = headPtr ? *headPtr : -1; idx >= 0; idx = glowVbIntervalNodes[static_cast<std::size_t>(idx)].nextIdx)
        {
            const auto& iv = glowVbIntervalNodes[static_cast<std::size_t>(idx)];
            if (vStart <= iv.vEnd && vEnd >= iv.vStart)
            {
                return true;
            }
        }
        return false;
    }


    void SceneGBufferRecorder::clearDrawableStampCache() noexcept
    {
        ++sDrawableStampCacheGen;
        if (sDrawableStampCacheGen == 0u)
        {
            sDrawableStampCache.fill(CachedDrawableStampEntry{});
            sDrawableStampCacheGen = 1u;
        }
    }

    U64 SceneGBufferRecorder::computeStaticSliceVecBytes(const StaticVboSlice& s) noexcept
    {
        return static_cast<U64>(s.localVerts.capacity()) * sizeof(D3D12NativeSceneVertex) +
               static_cast<U64>(s.localIndices.capacity()) * sizeof(U32) +
               static_cast<U64>(s.subBatches.capacity()) * sizeof(D3D12CachedStaticSubBatch);
    }

    void SceneGBufferRecorder::syncStaticSliceHeapBytes(StaticVboSlice& s) noexcept
    {
        const U64 newBytes = computeStaticSliceVecBytes(s);
        if (newBytes >= s.accountedHeapBytes)
        {
            sLiveStaticSliceHeapBytes += (newBytes - s.accountedHeapBytes);
        }
        else
        {
            const U64 diff = s.accountedHeapBytes - newBytes;
            sLiveStaticSliceHeapBytes = (sLiveStaticSliceHeapBytes >= diff) ? (sLiveStaticSliceHeapBytes - diff) : 0u;
        }
        s.accountedHeapBytes = newBytes;
    }

    void SceneGBufferRecorder::releaseStaticSliceHeapBytes(StaticVboSlice& s) noexcept
    {
        if (s.accountedHeapBytes > 0u)
        {
            sLiveStaticSliceHeapBytes = (sLiveStaticSliceHeapBytes >= s.accountedHeapBytes)
                ? (sLiveStaticSliceHeapBytes - s.accountedHeapBytes)
                : 0u;
            s.accountedHeapBytes = 0u;
        }
    }

    void SceneGBufferRecorder::clearMultiLodCachesAndRegistry() noexcept
    {
        sCachedLodSpanMap.clear();
        sCachedVolFaceMultiLodMap.clear();
        sSliceKeyToMultiLodMap.clear();
        firedodo_d3d12_gpu_scene::clearPersistentVolumeLodRegistry();
        sLastMultiLodArenaGen = sStaticArenaGeneration;
    }

    void SceneGBufferRecorder::retireStaticArenaRawSpan(S32 baseVert, U32 vertCount, U32 firstIdx, U32 idxCount, U32 retiredAtFrame) noexcept
    {
        bool retiredAny = false;
        if (vertCount > 0u && baseVert >= 0)
        {
            retiredAny = true;
            sStaticArenaDeadVerts = std::min<U32>(sStaticArenaTotalVerts, sStaticArenaDeadVerts + vertCount);
            const std::size_t vbBucket = StaticArenaBucketedFreeSpans::bucketForCount(vertCount);
            const bool vbCoalesced = firedodo_d3d12_cpu_c6::pushOrCoalesceRetiredSpan(
                sStaticArenaRetiredVertSpans.bucketVec(vbBucket),
                static_cast<U32>(baseVert),
                vertCount,
                retiredAtFrame);
            sStaticArenaRetiredVertSpans.notePushOrCoalesceResult(vbBucket, vbCoalesced);
            if (vbCoalesced)
            {
                firedodo_d3d12_cpu_c6::sCpuC6Telemetry.retiredSpanTailCoalesces.fetch_add(
                    1u, std::memory_order_relaxed);
            }
        }
        if (idxCount > 0u)
        {
            retiredAny = true;
            sStaticArenaDeadIndices = std::min<U32>(sStaticArenaTotalIndices, sStaticArenaDeadIndices + idxCount);
            const std::size_t ibBucket = StaticArenaBucketedFreeSpans::bucketForCount(idxCount);
            const bool ibCoalesced = firedodo_d3d12_cpu_c6::pushOrCoalesceRetiredSpan(
                sStaticArenaRetiredIdxSpans.bucketVec(ibBucket),
                firstIdx,
                idxCount,
                retiredAtFrame);
            sStaticArenaRetiredIdxSpans.notePushOrCoalesceResult(ibBucket, ibCoalesced);
            if (ibCoalesced)
            {
                firedodo_d3d12_cpu_c6::sCpuC6Telemetry.retiredSpanTailCoalesces.fetch_add(
                    1u, std::memory_order_relaxed);
            }
        }
        if (retiredAny)
        {
            if (++sStaticArenaRetireSerial == 0u)
            {
                ++sStaticArenaRetireSerial;
            }
        }
        if (auto* observer = firedodo_dxr_arena_lifetime::sArenaLifetimeObserver)
        {
            observer->record(observer->owner, {sStaticArenaGeneration, retiredAtFrame, baseVert,
                firstIdx, vertCount, idxCount, true, false, false});
        }
    }

    void SceneGBufferRecorder::retainSliceBuffersIfQueuedThisFrame(StaticVboSlice& s)
    {
        if (s.queuedDynPackFrame == frameNum)
        {
            if (!s.localVerts.empty())
            {
                sRetainedDynPackVertVecs.push_back(std::move(s.localVerts));
            }
            if (!s.localIndices.empty())
            {
                sRetainedDynPackIdxVecs.push_back(std::move(s.localIndices));
            }
            s.queuedDynPackFrame = 0u;
        }
    }

    void SceneGBufferRecorder::queueDirectDynamicPackJob(
        StaticVboSlice& ownerSlice,
        const D3D12NativeSceneVertex* srcVerts,
        U32 vertCount,
        U32 dstBaseVert,
        const U32* srcIndices,
        U32 idxCount,
        U32 dstFirstIdx)
    {
        ownerSlice.queuedDynPackFrame = frameNum;
        PendingDynamicPackJob job{};
        job.kind = DynPackJobKind::DirectPtrCopy;
        job.srcVerts = srcVerts;
        job.vertCount = vertCount;
        job.dstBaseVert = dstBaseVert;
        job.srcIndices = srcIndices;
        job.idxCount = idxCount;
        job.dstFirstIdx = dstFirstIdx;
        sPendingDynPackJobs.push_back(job);
    }

    void SceneGBufferRecorder::flushPendingDynamicPackJobs()
    {
        if (sPendingDynPackJobs.empty() &&
            mergedVerts.size() == plannedDynVerts &&
            mergedIndices.size() == plannedDynIndices)
        {
            sRetainedDynPackVertVecs.clear();
            sRetainedDynPackIdxVecs.clear();
            return;
        }
        mergedVerts.resize(plannedDynVerts);
        mergedIndices.resize(plannedDynIndices);
        D3D12NativeSceneVertex* const dstVertsBase = mergedVerts.data();
        U32* const dstIndicesBase = mergedIndices.data();
        const D3D12NativeSceneVertex* const stagingVertsBase = sUncachedDynStagingVerts.data();
        const U32* const stagingIndicesBase = sUncachedDynStagingIndices.data();
        const PendingDynamicPackJob* const jobsPtr = sPendingDynPackJobs.data();
        const std::size_t jobCount = sPendingDynPackJobs.size();

        auto executeSingleDynPackJob = [&](const PendingDynamicPackJob& job) noexcept {
            if (job.kind == DynPackJobKind::DirectPtrCopy)
            {
                if (job.srcVerts && job.vertCount > 0u)
                {
                    std::memcpy(
                        dstVertsBase + job.dstBaseVert,
                        job.srcVerts,
                        static_cast<std::size_t>(job.vertCount) * sizeof(D3D12NativeSceneVertex));
                }
                if (job.srcIndices && job.idxCount > 0u)
                {
                    std::memcpy(
                        dstIndicesBase + job.dstFirstIdx,
                        job.srcIndices,
                        static_cast<std::size_t>(job.idxCount) * sizeof(U32));
                }
            }
            else if (job.kind == DynPackJobKind::StagingOffsetCopy)
            {
                if (job.vertCount > 0u)
                {
                    std::memcpy(
                        dstVertsBase + job.dstBaseVert,
                        stagingVertsBase + job.stagingVertOffset,
                        static_cast<std::size_t>(job.vertCount) * sizeof(D3D12NativeSceneVertex));
                }
                if (job.idxCount > 0u)
                {
                    std::memcpy(
                        dstIndicesBase + job.dstFirstIdx,
                        stagingIndicesBase + job.stagingIdxOffset,
                        static_cast<std::size_t>(job.idxCount) * sizeof(U32));
                }
            }
            else if (job.kind == DynPackJobKind::ClassicAvatarJoint && job.avatarSlice)
            {
                D3D12CachedRiggedSlice& rSlice = *job.avatarSlice;
                if (job.avatarNeedReskin)
                {
                    const U32 numVerts = job.vertCount;
                    const U32 numJoints = job.avatarNumJoints;
                    std::array<LLMatrix4a, 66> localJointMats{};
                    if (numJoints > 0u && job.avatarRefMesh && job.avatarWeights)
                    {
                        std::array<LLVector3, 64> jointPivots{};
                        bool lastPivotUploaded = false;
                        U32 pivotCount = 0u;
                        for (U32 ji = 0u; ji < numJoints; ++ji)
                        {
                            const LLJointRenderData* jrd = job.avatarRefMesh->mJointRenderData[ji];
                            const LLSkinJoint* sj = jrd ? jrd->mSkinJoint : nullptr;
                            if (sj)
                            {
                                if (!lastPivotUploaded && pivotCount < numJoints)
                                {
                                    jointPivots[pivotCount++] = sj->mRootToParentJointSkinOffset;
                                }
                                if (pivotCount < numJoints)
                                {
                                    jointPivots[pivotCount++] = sj->mRootToJointSkinOffset;
                                }
                                lastPivotUploaded = true;
                            }
                            else
                            {
                                lastPivotUploaded = false;
                            }
                        }
                        for (U32 ji = 0u; ji < numJoints; ++ji)
                        {
                            const LLJointRenderData* jrd = job.avatarRefMesh->mJointRenderData[ji];
                            if (!jrd || !jrd->mWorldMatrix)
                            {
                                localJointMats[ji].setIdentity();
                                continue;
                            }
                            LLMatrix4 worldMat(*jrd->mWorldMatrix);
                            if (ji < pivotCount)
                            {
                                const LLVector3 pivot = jointPivots[ji] * worldMat.getMat3();
                                worldMat.translate(pivot);
                            }
                            localJointMats[ji].loadu(worldMat);
                        }
                        localJointMats[numJoints] = localJointMats[numJoints - 1u];
                    }

                    float minWx = 1e30f, minWy = 1e30f, minWz = 1e30f;
                    float maxWx = -1e30f, maxWy = -1e30f, maxWz = -1e30f;
                    for (U32 vi = 0u; vi < numVerts; ++vi)
                    {
                        const F32* cp = job.avatarCoords[vi].getF32ptr();
                        const F32* np = job.avatarNorms ? job.avatarNorms[vi].getF32ptr() : nullptr;
                        float vx = cp[0];
                        float vy = cp[1];
                        float vz = cp[2];
                        float nx = (np && std::isfinite(np[0])) ? np[0] : 0.0f;
                        float ny = (np && std::isfinite(np[1])) ? np[1] : 0.0f;
                        float nz = (np && std::isfinite(np[2])) ? np[2] : 1.0f;

                        if (numJoints > 0u && job.avatarWeights)
                        {
                            const D3D12PreunpackedRiggedWeight& uw = rSlice.unpackedWeights[vi];
                            LLVector4a inPos;
                            inPos.set(vx, vy, vz, 1.0f);
                            LLVector4a outPos;
                            LLVector4a inNorm;
                            inNorm.set(nx, ny, nz, 0.0f);
                            LLVector4a outNorm;
                            if (uw.activeCount <= 1u)
                            {
                                const LLMatrix4a& singleMat = localJointMats[uw.idx[0]];
                                singleMat.affineTransform(inPos, outPos);
                                singleMat.rotate(inNorm, outNorm);
                            }
                            else
                            {
                                LLMatrix4a blendMat;
                                blendMat.setMul(localJointMats[uw.idx[0]], uw.weight[0]);
                                LLMatrix4a nextMat;
                                nextMat.setMul(localJointMats[uw.idx[1]], uw.weight[1]);
                                blendMat.add(nextMat);
                                blendMat.affineTransform(inPos, outPos);
                                blendMat.rotate(inNorm, outNorm);
                            }
                            const F32* op = outPos.getF32ptr();
                            if (std::isfinite(op[0]) && std::isfinite(op[1]) && std::isfinite(op[2]))
                            {
                                vx = op[0];
                                vy = op[1];
                                vz = op[2];
                            }
                            const F32* on = outNorm.getF32ptr();
                            const float nLenSq = on[0] * on[0] + on[1] * on[1] + on[2] * on[2];
                            if (nLenSq > 1e-10f && std::isfinite(nLenSq))
                            {
                                const float invNLen = 1.0f / std::sqrt(nLenSq);
                                nx = on[0] * invNLen;
                                ny = on[1] * invNLen;
                                nz = on[2] * invNLen;
                            }
                        }
                        else
                        {
                            const LLVector3 wPos = LLVector3(vx, vy, vz) * job.avatarPartWorldMat;
                            vx = wPos.mV[0];
                            vy = wPos.mV[1];
                            vz = wPos.mV[2];
                        }

                        if (std::isfinite(vx) && std::isfinite(vy) && std::isfinite(vz))
                        {
                            minWx = std::min(minWx, vx);
                            minWy = std::min(minWy, vy);
                            minWz = std::min(minWz, vz);
                            maxWx = std::max(maxWx, vx);
                            maxWy = std::max(maxWy, vy);
                            maxWz = std::max(maxWz, vz);
                        }
                        else
                        {
                            vx = 0.0f;
                            vy = 0.0f;
                            vz = 0.0f;
                        }

                        D3D12NativeSceneVertex& sv = rSlice.skinnedVerts[vi];
                        sv.position[0] = vx;
                        sv.position[1] = vy;
                        sv.position[2] = vz;
                        sv.normal[0] = nx;
                        sv.normal[1] = ny;
                        sv.normal[2] = nz;
                    }
                    rSlice.hasValidBounds = false;
                    const bool finiteGeomBox =
                        (minWx <= maxWx && minWy <= maxWy && minWz <= maxWz) &&
                        std::isfinite(minWx) && std::isfinite(minWy) && std::isfinite(minWz) &&
                        std::isfinite(maxWx) && std::isfinite(maxWy) && std::isfinite(maxWz);
                    const float geomMaxExt = finiteGeomBox
                        ? (0.5f * std::max({maxWx - minWx, maxWy - minWy, maxWz - minWz}))
                        : 0.0f;
                    if (finiteGeomBox && std::isfinite(geomMaxExt) && geomMaxExt > 1e-5f)
                    {
                        if (job.hasAvatarRootWorld || job.hasAvatarPelvisWorld)
                        {
                            const auto& anchorW = job.hasAvatarRootWorld ? job.avatarRootWorld : job.avatarPelvisWorld;
                            const float gcx = 0.5f * (minWx + maxWx);
                            const float gcy = 0.5f * (minWy + maxWy);
                            const float gcz = 0.5f * (minWz + maxWz);
                            const float odx = anchorW[0] - gcx;
                            const float ody = anchorW[1] - gcy;
                            const float odz = anchorW[2] - gcz;
                            const float offSq = odx * odx + ody * ody + odz * odz;
                            if (std::isfinite(offSq) && offSq > (32.0f * 32.0f))
                            {
                                for (U32 vi = 0u; vi < numVerts; ++vi)
                                {
                                    rSlice.skinnedVerts[vi].position[0] += odx;
                                    rSlice.skinnedVerts[vi].position[1] += ody;
                                    rSlice.skinnedVerts[vi].position[2] += odz;
                                }
                                minWx += odx;
                                maxWx += odx;
                                minWy += ody;
                                maxWy += ody;
                                minWz += odz;
                                maxWz += odz;
                            }
                        }
                        const float refCx = 0.5f * (minWx + maxWx);
                        const float refCy = 0.5f * (minWy + maxWy);
                        const float refCz = 0.5f * (minWz + maxWz);
                        if (numJoints > 0u && job.avatarRefMesh && job.avatarWeights)
                        {
                            for (U32 ji = 0u; ji < numJoints; ++ji)
                            {
                                const LLJointRenderData* jrd = job.avatarRefMesh->mJointRenderData[ji];
                                if (jrd && jrd->mWorldMatrix)
                                {
                                    const auto& wm = jrd->mWorldMatrix->mMatrix;
                                    unionRiggedEnvelopePoint(
                                        wm[3][0], wm[3][1], wm[3][2],
                                        refCx, refCy, refCz,
                                        12.0f * 12.0f, 0.0f, 0.0f,
                                        minWx, minWy, minWz, maxWx, maxWy, maxWz);
                                }
                                const F32* ljm = localJointMats[ji].getF32ptr();
                                unionRiggedEnvelopePoint(
                                    ljm[12], ljm[13], ljm[14],
                                    refCx, refCy, refCz,
                                    8.0f * 8.0f, 0.0f, 0.0f,
                                    minWx, minWy, minWz, maxWx, maxWy, maxWz);
                            }
                        }
                        unionRiggedEnvelopePoint(
                            job.avatarPartWorldMat.mMatrix[3][0],
                            job.avatarPartWorldMat.mMatrix[3][1],
                            job.avatarPartWorldMat.mMatrix[3][2],
                            refCx, refCy, refCz,
                            12.0f * 12.0f, 0.0f, 0.0f,
                            minWx, minWy, minWz, maxWx, maxWy, maxWz);
                        if (job.hasAvatarPelvisWorld)
                        {
                            unionRiggedEnvelopePoint(
                                job.avatarPelvisWorld[0], job.avatarPelvisWorld[1], job.avatarPelvisWorld[2],
                                refCx, refCy, refCz,
                                12.0f * 12.0f, 0.20f, 0.25f,
                                minWx, minWy, minWz, maxWx, maxWy, maxWz);
                        }
                        if (job.hasAvatarRootWorld)
                        {
                            unionRiggedEnvelopePoint(
                                job.avatarRootWorld[0], job.avatarRootWorld[1], job.avatarRootWorld[2],
                                refCx, refCy, refCz,
                                12.0f * 12.0f, 0.20f, 0.25f,
                                minWx, minWy, minWz, maxWx, maxWy, maxWz);
                        }
                        rSlice.hasValidBounds = finalizeConservativeRiggedAabb(
                            minWx, minWy, minWz,
                            maxWx, maxWy, maxWz,
                            rSlice.worldCenter,
                            rSlice.worldHalfExtents);
                    }
                }
                if (job.vertCount > 0u && rSlice.skinnedVerts.size() >= job.vertCount)
                {
                    std::memcpy(
                        dstVertsBase + job.dstBaseVert,
                        rSlice.skinnedVerts.data(),
                        static_cast<std::size_t>(job.vertCount) * sizeof(D3D12NativeSceneVertex));
                }
                if (job.idxCount > 0u && rSlice.localIndices.size() >= job.idxCount)
                {
                    std::memcpy(
                        dstIndicesBase + job.dstFirstIdx,
                        rSlice.localIndices.data(),
                        static_cast<std::size_t>(job.idxCount) * sizeof(U32));
                }
            }
        };

        if (jobCount >= 4u)
        {
            auto& pool = FiredodoD3D12MultiCorePool::instance();
            sD3D12MultiCoreWorkerCount = pool.workerCount();
            pool.parallelFor(
                jobCount,
                [&](std::size_t ji) {
                    executeSingleDynPackJob(jobsPtr[ji]);
                });
        }
        else
        {
            for (std::size_t ji = 0u; ji < jobCount; ++ji)
            {
                executeSingleDynPackJob(jobsPtr[ji]);
            }
        }

        for (std::size_t ji = 0u; ji < jobCount; ++ji)
        {
            const auto& job = jobsPtr[ji];
            if (job.kind == DynPackJobKind::ClassicAvatarJoint &&
                job.avatarNeedReskin &&
                job.avatarSlice &&
                job.avatarDrawIdx < mergedDraws.size())
            {
                auto& d = mergedDraws[job.avatarDrawIdx];
                d.hasLocalCenter = job.avatarSlice->hasValidBounds;
                d.localCenter = job.avatarSlice->worldCenter;
                d.worldHalfExtents = job.avatarSlice->worldHalfExtents;
                sanitizeAndPadSceneDrawCullBounds(d, false);
            }
        }

        sPendingDynPackJobs.clear();
        sUncachedDynStagingVerts.clear();
        sUncachedDynStagingIndices.clear();
        sRetainedDynPackVertVecs.clear();
        sRetainedDynPackIdxVecs.clear();
        if (sUncachedDynStagingVerts.capacity() > 262144u)
        {
            std::vector<D3D12NativeSceneVertex>().swap(sUncachedDynStagingVerts);
        }
        if (sUncachedDynStagingIndices.capacity() > 786432u)
        {
            std::vector<U32>().swap(sUncachedDynStagingIndices);
        }
    }

    void SceneGBufferRecorder::markObjRendered(const LLViewerObject* obj)
    {
        markObjKey64Rendered(makeObjKey64(obj));
    }

    bool SceneGBufferRecorder::isObjRendered(const LLViewerObject* obj)
    {
        return isObjKey64Rendered(makeObjKey64(obj));
    }

    void SceneGBufferRecorder::noteStaticArenaSliceDead(StaticVboSlice& deadSlice) noexcept
    {
        if (deadSlice.arenaGeneration == sStaticArenaGeneration)
        {
            retireStaticArenaRawSpan(
                deadSlice.arenaBaseVert,
                deadSlice.vCount,
                deadSlice.arenaFirstIdx,
                deadSlice.emittedIndexCount,
                frameNum);
            if (deadSlice.arenaShadowIdxCount >= 3u)
            {
                retireStaticArenaRawSpan(
                    -1,
                    0u,
                    deadSlice.arenaShadowFirstIdx,
                    deadSlice.arenaShadowIdxCount,
                    frameNum);
                deadSlice.arenaShadowFirstIdx = 0u;
                deadSlice.arenaShadowIdxCount = 0u;
            }
            deadSlice.arenaGeneration = 0u;
        }
    }

    void SceneGBufferRecorder::onEvictingStaticSlice(const StaticVboSlice& deadSlice, bool rebuildColdEvictedVbo) noexcept
    {
        if (deadSlice.volumeObjKey64 != 0u)
        {
            firedodo_d3d12_gpu_scene::unownPersistentVolumeLod(deadSlice.volumeObjKey64);
            firedodo_d3d12_gpu_scene::markPersistentVolumeLodDirty(deadSlice.volumeObjKey64);
        }
        if (rebuildColdEvictedVbo && deadSlice.vboSerial != 0u)
        {
            (void)firedodo_static_vbo_eviction::globalCoordinator()
                .requestCanonicalRebuildForVboSerialIfColdEvicted(deadSlice.vboSerial);
        }
    }

    bool SceneGBufferRecorder::ensureSliceInStaticArena(StaticVboSlice& slice)
    {
        if (slice.arenaGeneration == sStaticArenaGeneration)
        {
            return true;
        }
        if (slice.localVerts.size() < 3u || slice.localIndices.size() < 3u)
        {
            return false;
        }
        const U32 wantVerts = static_cast<U32>(slice.localVerts.size());
        const U32 wantIndices = static_cast<U32>(slice.localIndices.size());
        const bool trackSlowArena = !gHeadlessClient;
        const auto tEnsureStart = trackSlowArena ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        double slowAllocMs = 0.0;
        double slowPruneMs = 0.0;
        double slowShadowIbMs = 0.0;
        double slowShWeldMs = 0.0;
        double slowShVcMs = 0.0;
        double slowShAlMs = 0.0;
        bool slowRetryFail = false;

        S32 allocBaseVert = 0;
        U32 allocFirstIdx = 0u;
        const bool firstAllocOk = allocStaticArenaRawSpan(
                slice.localVerts.data(),
                wantVerts,
                slice.localIndices.data(),
                wantIndices,
                allocBaseVert,
                allocFirstIdx);
        if (trackSlowArena)
        {
            slowAllocMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tEnsureStart).count();
        }
        if (!firstAllocOk)
        {
            slowRetryFail = true;
            const auto tPruneStart = trackSlowArena ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            // Round 148: Guard the full staticVboSliceCache emergency prune scan to at most once
            // per frame so tight-arena bursts cannot trigger O(N^2) hash-map walks (4-5.6 ms
            // arenaMs in D3D12Step2aResolutionSlow when 100-200 slices fail in the same frame).
            static thread_local U32 sLastStaticEmergencyPruneFrame = 0xFFFFFFFFu;
            if (sLastStaticEmergencyPruneFrame != frameNum &&
                sStaticArenaDeadVerts < kStaticArenaCompactMinDeadVerts &&
                sStaticArenaDeadIndices < kStaticArenaCompactMinDeadIndices)
            {
                sLastStaticEmergencyPruneFrame = frameNum;
                static thread_local std::vector<std::uint64_t> sEmergencyEvictedVboSerials;
                sEmergencyEvictedVboSerials.clear();
                for (auto itPrune = staticVboSliceCache.begin(); itPrune != staticVboSliceCache.end();)
                {
                    if (&itPrune->second != &slice &&
                        itPrune->second.lastUsedFrame + 300u < frameNum)
                    {
                        if (itPrune->second.vboSerial != 0u)
                        {
                            sEmergencyEvictedVboSerials.push_back(itPrune->second.vboSerial);
                        }
                        noteStaticArenaSliceDead(itPrune->second);
                        onEvictingStaticSlice(itPrune->second, true);
                        sSliceKeyToMultiLodMap.erase(itPrune->first);
                        retainSliceBuffersIfQueuedThisFrame(itPrune->second);
                        releaseStaticSliceHeapBytes(itPrune->second);
                        itPrune = staticVboSliceCache.erase(itPrune);
                    }
                    else
                    {
                        ++itPrune;
                    }
                }
                if (!sEmergencyEvictedVboSerials.empty() && !sRetainedSpatialGroupCache.empty())
                {
                    std::lock_guard<std::mutex> rgLock(sRetainedSpatialGroupMutex);
                    for (std::uint64_t evSer : sEmergencyEvictedVboSerials)
                    {
                        auto itRetV = sVboSerialToRetainedSgs.find(evSer);
                        if (itRetV == sVboSerialToRetainedSgs.end()) continue;
                        for (const LLSpatialGroup* invSg : itRetV->second)
                        {
                            sRetainedGroupRejectCooldown.erase(invSg);
                            sRetainedGroupTexMatCache.erase(invSg);
                            sRetainedSpatialGroupCache.erase(invSg);
                        }
                    }
                }
            }
            if (trackSlowArena)
            {
                slowPruneMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tPruneStart).count();
            }
            if (!allocStaticArenaRawSpan(
                    slice.localVerts.data(),
                    wantVerts,
                    slice.localIndices.data(),
                    wantIndices,
                    allocBaseVert,
                    allocFirstIdx))
            {
                if (sStaticArenaDeadVerts >= 64000u || sStaticArenaDeadIndices >= 256000u)
                {
                    if (staticArenaDrawsEmittedThisFrame == 0u &&
                        firedodo_static_vbo_eviction::globalCoordinator().trackedColdEvictedCount() == 0u &&
                        wantVerts <= kMaxStaticArenaVerts &&
                        wantIndices <= kMaxStaticArenaIndices)
                    {
                        sStaticArenaTotalVerts = 0u;
                        sStaticArenaTotalIndices = 0u;
                        sStaticArenaDeadVerts = 0u;
                        sStaticArenaDeadIndices = 0u;
                        sPendingStaticArenaCompaction = false;
                        sStaticArenaDeltaVerts.clear();
                        sStaticArenaDeltaIndices.clear();
                        sStaticArenaRetiredVertSpans.clear();
                        sStaticArenaRetiredIdxSpans.clear();
                        if (++sStaticArenaRetireSerial == 0u)
                        {
                            ++sStaticArenaRetireSerial;
                        }
                        sStaticArenaCopyVertSpans.clear();
                        sStaticArenaCopyIdxSpans.clear();
                        ++sStaticArenaGeneration;
                        if (sStaticArenaGeneration == 0u)
                        {
                            ++sStaticArenaGeneration;
                        }
                        clearMultiLodCachesAndRegistry();
                        {
                            std::lock_guard<std::mutex> rgLock(sRetainedSpatialGroupMutex);
                            sRetainedSpatialGroupCache.clear();
                            sRetainedGroupTexMatCache.clear();
                            sRetainedSceneDiag.retainedGroupCacheEntries.store(0u, std::memory_order_relaxed);
                        }
                        clearAllDrawInfoCacheShards();
                        sStep2bFastReplayCache.clear();
                        firedodoStep2bFastReplayClearReverseIndex();
                        sLastArenaCompactFrame = frameNum;
                        if (!allocStaticArenaRawSpan(
                                slice.localVerts.data(),
                                wantVerts,
                                slice.localIndices.data(),
                                wantIndices,
                                allocBaseVert,
                                allocFirstIdx))
                        {
                            return false;
                        }
                    }
                    else
                    {
                        sPendingStaticArenaCompaction = true;
                        return false;
                    }
                }
                else
                {
                    return false;
                }
            }
        }
        slice.arenaBaseVert = allocBaseVert;
        slice.arenaFirstIdx = allocFirstIdx;
        slice.arenaShadowFirstIdx = 0u;
        slice.arenaShadowIdxCount = 0u;
        slice.arenaGeneration = sStaticArenaGeneration;
        // Paket C (ARCH C4 + Gap G11): build a position-only shadow IB via meshopt_generateShadowIndexBuffer
        // for single-subbatch static meshes when welding removes >= 15% of seam-split vertices.
        // Round 53: pace synchronous shadow-IB builds per frame so static burst frames do not stall Step2a arenaMs.
        if (firedodo_d3d12_shadow_opt::staticShadowIndexBufferEnabled() &&
            slice.subBatches.empty() &&
            wantVerts >= firedodo_d3d12_shadow_opt::kMinStaticShadowIbVertices &&
            wantIndices >= firedodo_d3d12_shadow_opt::kMinStaticShadowIbIndices)
        {
            static thread_local firedodo_d3d12_cpu_c6::StaticShadowIbFrameBudgetTracker sStaticShadowIbBudget;
            // Paket D: Defer synchronous meshopt_generateShadowIndexBuffer during camera motion
            // so walking/turning Step 2a bursts avoid main-thread arenaMs spikes (slices render
            // identically via the normal static arena IB with zero visual difference).
            if (isCameraMovingForBudget ||
                !sStaticShadowIbBudget.tryConsume(
                    frameNum,
                    wantIndices,
                    firedodo_d3d12_cpu_c6::staticShadowIbFrameIndexBudget()))
            {
                firedodo_d3d12_shadow_opt::sShadowOptTelemetry.staticShadowIbBudgetDeferred.fetch_add(
                    1u, std::memory_order_relaxed);
            }
            else
            {
                const auto tShIbStart = trackSlowArena ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
                static thread_local std::vector<U32> sStaticShadowIbScratch;
                const auto shRes = firedodo_d3d12_shadow_opt::buildPositionOnlyShadowIndexBuffer(
                    slice.localVerts.data(),
                    wantVerts,
                    sizeof(D3D12NativeSceneVertex),
                    slice.localIndices.data(),
                    wantIndices,
                    sStaticShadowIbScratch,
                    trackSlowArena ? &slowShWeldMs : nullptr,
                    trackSlowArena ? &slowShVcMs : nullptr);
                U32 allocShadowFirstIdx = 0u;
                const auto tShAlStart = trackSlowArena ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
                const bool shAllocOk =
                    shRes.beneficial &&
                    sStaticShadowIbScratch.size() == wantIndices &&
                    allocStaticArenaIndexOnlySpan(sStaticShadowIbScratch.data(), wantIndices, allocShadowFirstIdx);
                if (trackSlowArena)
                {
                    slowShAlMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tShAlStart).count();
                }
                if (shAllocOk)
                {
                    slice.arenaShadowFirstIdx = allocShadowFirstIdx;
                    slice.arenaShadowIdxCount = wantIndices;
                    firedodo_d3d12_shadow_opt::sShadowOptTelemetry.staticShadowIbSlicesBuilt.fetch_add(1u, std::memory_order_relaxed);
                    firedodo_d3d12_shadow_opt::sShadowOptTelemetry.staticShadowIbVertsBefore.fetch_add(shRes.uniqueMainVerts, std::memory_order_relaxed);
                    firedodo_d3d12_shadow_opt::sShadowOptTelemetry.staticShadowIbVertsAfter.fetch_add(shRes.uniqueShadowVerts, std::memory_order_relaxed);
                }
                if (trackSlowArena)
                {
                    slowShadowIbMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tShIbStart).count();
                }
            }
        }
        // A rewrite or reuse gets a new identity even if both offsets stay the same.
        sDxrRangeRevision = firedodo_dxr_static::nextContentRevision(sDxrRangeRevision, true);
        slice.dxrRangeRevision = sDxrRangeRevision;
        retainSliceBuffersIfQueuedThisFrame(slice);
        std::vector<D3D12NativeSceneVertex>().swap(slice.localVerts);
        std::vector<U32>().swap(slice.localIndices);
        syncStaticSliceHeapBytes(slice);
        if (trackSlowArena)
        {
            const double ensureTotMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tEnsureStart).count();
            static thread_local U32 sLastSlowArenaLogFrame = 0u;
            if ((ensureTotMs >= 2.0 || wantVerts >= 100000u || wantIndices >= 500000u) &&
                (sLastSlowArenaLogFrame == 0u || frameNum < sLastSlowArenaLogFrame || frameNum - sLastSlowArenaLogFrame >= 30u))
            {
                sLastSlowArenaLogFrame = frameNum;
                LL_WARNS("Firedodo")
                    << "[D3D12StaticArenaSlow] frame=" << frameNum
                    << " totMs=" << ensureTotMs
                    << " allocMs=" << slowAllocMs
                    << " pruneMs=" << slowPruneMs
                    << " shIbMs=" << slowShadowIbMs
                    << "(w=" << slowShWeldMs << ",vc=" << slowShVcMs << ",al=" << slowShAlMs << ")"
                    << " retryFail=" << (slowRetryFail ? 1 : 0)
                    << " v=" << wantVerts
                    << " i=" << wantIndices
                    << " vboSer=" << slice.vboSerial
                    << " vboEp=" << slice.vboEpoch
                    << " mut=" << slice.vboMutationCount
                    << " uvChg=" << slice.uvXformChangeCount
                    << " ownerAv=" << slice.ownerAvatarLocalId
                    << " hasSub=" << (slice.subBatches.empty() ? 0 : 1)
                    << " totalV=" << sStaticArenaTotalVerts
                    << " deadV=" << sStaticArenaDeadVerts
                    << " totalI=" << sStaticArenaTotalIndices
                    << " deadI=" << sStaticArenaDeadIndices
                    << " mov=" << (isCameraMovingForBudget ? 1 : 0)
                    << " cacheN=" << staticVboSliceCache.size()
                    << " deltaV=" << sStaticArenaDeltaVerts.size()
                    << " deltaI=" << sStaticArenaDeltaIndices.size()
                    << LL_ENDL;
            }
        }
        return true;
    }

    std::array<float, 3> SceneGBufferRecorder::resolveCachedSliceHalfExtents(D3D12CachedStaticVboSlice& slice, const F32* modelMat)
    {
        const bool matMatches = (modelMat == nullptr)
            ? (!slice.hasCachedModelMat)
            : (slice.hasCachedModelMat &&
               ((slice.lastValidatedFrame == frameNum && slice.lastModelMatPtr == modelMat) ||
                std::memcmp(modelMat, slice.cachedModelMat.data(), 12u * sizeof(float)) == 0));
        if (slice.hasCachedWorldBox && matMatches)
        {
            slice.lastValidatedFrame = frameNum;
            slice.lastModelMatPtr = modelMat;
            return slice.cachedWorldHalfExtents;
        }
        const RenderedPbrWorldBox box = computeWorldBoxFromLocalExtents(slice.localMinE, slice.localMaxE, modelMat);
        slice.cachedWorldHalfExtents = {
            0.5f * std::fabs(box.maxW[0] - box.minW[0]),
            0.5f * std::fabs(box.maxW[1] - box.minW[1]),
            0.5f * std::fabs(box.maxW[2] - box.minW[2])};
        slice.hasCachedWorldBox = true;
        slice.lastValidatedFrame = frameNum;
        slice.lastModelMatPtr = modelMat;
        if (modelMat != nullptr)
        {
            std::memcpy(slice.cachedModelMat.data(), modelMat, 16u * sizeof(float));
            slice.hasCachedModelMat = true;
        }
        else
        {
            slice.hasCachedModelMat = false;
        }
        for (auto& sb : slice.subBatches)
        {
            sb.hasCachedWorldBox = false;
        }
        return slice.cachedWorldHalfExtents;
    }

    std::array<float, 3> SceneGBufferRecorder::resolveCachedSubBatchHalfExtents(D3D12CachedStaticSubBatch& sb, const F32* modelMat)
    {
        if (!sb.hasCachedWorldBox)
        {
            const RenderedPbrWorldBox box = computeWorldBoxFromLocalExtents(sb.subMinE, sb.subMaxE, modelMat);
            sb.cachedWorldHalfExtents = {
                0.5f * std::fabs(box.maxW[0] - box.minW[0]),
                0.5f * std::fabs(box.maxW[1] - box.minW[1]),
                0.5f * std::fabs(box.maxW[2] - box.minW[2])};
            sb.hasCachedWorldBox = true;
        }
        return sb.cachedWorldHalfExtents;
    }

    bool SceneGBufferRecorder::replayCachedObjectSlices(
        U32 targetObjId,
        std::uint64_t targetObjKey64,
        const LLMatrix4* currentModelMat,
        const std::vector<std::uint64_t>* prefoundSliceKeys,
        const LLUUID* expectedObjUuid,
        bool isAttachmentReplay,
        bool isDynamicMovingReplay)
    {
        if (targetObjId == 0u || targetObjKey64 == 0u || mergedDraws.size() >= kMaxDirectNativeSceneDraws)
        {
            return false;
        }
        const std::vector<std::uint64_t>* sliceKeysPtr = prefoundSliceKeys;
        if (!sliceKeysPtr)
        {
            auto itKeys = lastObjectSliceKeys.find(targetObjKey64);
            if (itKeys == lastObjectSliceKeys.end())
            {
                return false;
            }
            if (expectedObjUuid && itKeys->second.objectId != *expectedObjUuid)
            {
                return false;
            }
            if (!expectedObjUuid && itKeys->second.objectId.notNull())
            {
                LLViewerObject* liveCheck = gObjectList.findObject(itKeys->second.objectId);
                if (!liveCheck || liveCheck->isDead() || makeObjKey64(liveCheck) != targetObjKey64)
                {
                    return false;
                }
            }
            sliceKeysPtr = &itKeys->second.sliceKeys;
        }
        if (sliceKeysPtr->empty())
        {
            return false;
        }
        bool anySliceReplayed = false;
        bool anySliceAccounted = false;
        for (std::uint64_t sliceKey : *sliceKeysPtr)
        {
            auto itSlice = staticVboSliceCache.find(sliceKey);
            if (itSlice == staticVboSliceCache.end())
            {
                continue;
            }
            StaticVboSlice& cachedSlice = itSlice->second;
            if (cachedSlice.cachedBaseColor[3] < 0.004f &&
                !(cachedSlice.cachedPipelineKind == 1u && (cachedSlice.cachedMaterialFlags & kPbrAuthoredMask) != 0u))
            {
                anySliceAccounted = true;
                continue;
            }
            cachedSlice.lastUsedFrame = frameNum;
            const bool sliceRequiresAlpha =
                (cachedSlice.cachedPipelineKind == 1u || cachedSlice.cachedPipelineKind == 2u);
            const bool pollUpgradeThisFrame = (((frameNum + static_cast<U32>(sliceKey)) & 15u) == 0u);
            auto needsReplayTexSlotUpgrade = [&](U32 slot, LLViewerTexture* texObj,
                                                                       bool isPbr, bool requiresAlpha,
                                                                       bool isNormalRole) noexcept -> bool {
                (void)requiresAlpha;
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(slot);
                if (wi >= kDirectNativeWorldTexSlotCount) return true;
                if (!texObj || isSelectedWorldMedia(texObj)) return true;
                const U64 expectedKey = (texObj->getNativeCopyTextureResource() != 0u)
                    ? texObj->getNativeCopyTextureResource()
                    : static_cast<U64>(reinterpret_cast<std::uintptr_t>(texObj));
                auto& stRep = nativeCutoverState();
                if (stRep.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) != expectedKey)
                {
                    return true;
                }
                (void)stRep.directPresentWorldTexIsFullyTransparentAtomic[wi].load(std::memory_order_acquire);
                if (!isNormalRole &&
                    stRep.directPresentWorldTexFormat[wi] == static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM))
                {
                    return true;
                }
                const U32 srcExt = stRep.directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_acquire);
                harvestedTextureKeys.note(slot, expectedKey);
                const bool fastWarmupPoll = (srcExt <= 128u) && (((frameNum + static_cast<U32>(sliceKey)) & 1u) == 0u);
                if (!pollUpgradeThisFrame && !fastWarmupPoll) return false;
                const U32 maxDim = isPbr
                    ? nativePbrTextureEffectiveGoalDim(texObj, std::min<U32>(texResolverPtr->activeDrawScreenGoalDim, nativePbrTextureGoalDim(false)))
                    : std::min<U32>(texResolverPtr->activeDrawScreenGoalDim, 1024u);
                const U32 fullExt = texObj
                    ? static_cast<U32>(std::max<S32>(texObj->getFullWidth(), texObj->getFullHeight()))
                    : 0u;
                const U32 targetExt = (fullExt > 0u) ? std::min<U32>(maxDim, fullExt) : maxDim;
                return srcExt < targetExt;
            };
            auto refreshReplayTexture = [&](const D3D12CachedWorldTexture& cached, U32& slot,
                                            U32 fallback, bool isGltfNormal = false,
                                            bool requiresAlpha = false) -> bool {
                if (auto* live = cached.handle.get())
                {
                    const U32 replayGoalDim = cachedSlice.isPbrSurface
                        ? nativePbrTextureEffectiveGoalDim(live, std::min<U32>(texResolverPtr->activeDrawScreenGoalDim, nativePbrTextureGoalDim(false)))
                        : std::min<U32>(texResolverPtr->activeDrawScreenGoalDim, 1024u);
                    refreshWorldTextureStats(
                        live,
                        static_cast<float>(replayGoalDim) * static_cast<float>(replayGoalDim),
                        slot,
                        isGltfNormal);
                    if (!needsReplayTexSlotUpgrade(slot, live, cachedSlice.isPbrSurface, requiresAlpha, isGltfNormal)) return false;
                    const LLPointer<LLViewerTexture> retained = live;
                    slot = resolveWorldTextureSrvSlot(retained.get(), fallback, false,
                        replayGoalDim, isGltfNormal, requiresAlpha);
                    return true;
                }
                // Geometry can outlive the texture object. A matching GPU slot
                // still works, but only a live object can request a reload.
                if (slot < kDirectNativeWorldTexBaseSlot) return false;
                if (cachedWorldTextureSlotMatchesKey(slot, cached.key, isGltfNormal))
                {
                    return false;
                }
                slot = fallback;
                return true;
            };
            (void)refreshReplayTexture(cachedSlice.cachedPrimaryTex, cachedSlice.cachedTexSlot, 2u, false, sliceRequiresAlpha);
            U32 sliceReplayPipelineKind = cachedSlice.basePipelineKind;
            float sliceReplayAlphaCutoff = cachedSlice.baseAlphaCutoff;
            if (firedodoIsWorldTexSrvSlot(cachedSlice.cachedTexSlot))
            {
                cachedSlice.cachedIsFullyTransparent = texSlotIsFullyTransparent(cachedSlice.cachedTexSlot);
                cachedSlice.cachedIsAlphaMasked = texSlotIsMasked(cachedSlice.cachedTexSlot);
                if (!cachedSlice.isPbrSurface && sliceReplayPipelineKind == 0u)
                {
                    if (cachedSlice.canAutoPromoteMask && cachedSlice.cachedIsAlphaMasked)
                    {
                        // R109: drawinfo_batch sets canAutoPromoteMask = false for non-BoM avatar attachments
                        // (so hair/jewelry fall through to canPromoteBlinnAlpha -> 2u) and true for world
                        // foliage + BoM baked body cutouts (which stay crisp 1u ALPHA_MASK in opaque pass).
                        sliceReplayPipelineKind = 1u;
                        sliceReplayAlphaCutoff = std::clamp(cachedSlice.autoMaskCutoff, 0.02f, 0.99f);
                    }
                    else if (cachedSlice.canPromoteBlinnAlpha &&
                             texSlotHasAlphaChannel(cachedSlice.cachedTexSlot, cachedSlice.cachedPrimaryTex.handle.get()))
                    {
                        sliceReplayPipelineKind = 2u;
                        sliceReplayAlphaCutoff = 0.01f;
                    }
                }
                if (cachedSlice.canDemoteOpaqueBc1Alpha &&
                    alphaDrawIsSolid(sliceReplayPipelineKind, sliceReplayAlphaCutoff,
                        cachedSlice.cachedTexSlot, cachedSlice.cachedPrimaryTex.handle.get()))
                {
                    sliceReplayPipelineKind = 0u;
                    sliceReplayAlphaCutoff = 0.0f;
                }
            }
            cachedSlice.cachedPipelineKind = sliceReplayPipelineKind;
            cachedSlice.cachedAlphaCutoff = sliceReplayAlphaCutoff;
            if (refreshReplayTexture(cachedSlice.cachedNormalTex, cachedSlice.cachedNormalTexSlot, 0u, true))
            {
                cachedSlice.cachedMaterialFlags &= ~1u;
                if (cachedSlice.cachedNormalTexSlot != 0u) cachedSlice.cachedMaterialFlags |= 1u;
            }
            if (refreshReplayTexture(cachedSlice.cachedOrmTex, cachedSlice.cachedOrmTexSlot, 0u))
            {
                cachedSlice.cachedMaterialFlags &= ~(2u | 8u);
                if (cachedSlice.cachedOrmTexSlot != 0u) cachedSlice.cachedMaterialFlags |= (cachedSlice.isPbrSurface ? 2u : 8u);
            }
            if (refreshReplayTexture(cachedSlice.cachedEmissiveTex, cachedSlice.cachedEmissiveTexSlot, 0u))
            {
                cachedSlice.cachedMaterialFlags &= ~4u;
                if (cachedSlice.cachedEmissiveTexSlot != 0u) cachedSlice.cachedMaterialFlags |= 4u;
            }
            // Object-only replay has no live face material to confirm sidedness after an edit.
            const U32 replayMaterialFlags = cachedSlice.cachedMaterialFlags & ~kPbrSingleSidedBlend;
            if (cachedSlice.arenaGeneration != sStaticArenaGeneration &&
                (cachedSlice.localVerts.size() < 3u || cachedSlice.localIndices.size() < 3u))
            {
                continue;
            }
            const U32 vCount = cachedSlice.vCount;
            const U32 iCount = cachedSlice.emittedIndexCount;
            if (vCount < 3u || iCount < 3u ||
                mergedDraws.size() >= kMaxDirectNativeSceneDraws ||
                staticDrawsEmitted >= kMaxDirectNativeStaticDraws ||
                (cachedSlice.arenaGeneration != sStaticArenaGeneration && plannedDynVerts + vCount > kMaxDirectNativeSceneVertices) ||
                (cachedSlice.arenaGeneration != sStaticArenaGeneration && plannedDynIndices + iCount > kMaxDirectNativeSceneIndices) ||
                staticVertsEmitted + vCount > kMaxDirectNativeStaticVertices ||
                staticIndicesEmitted + iCount > kMaxDirectNativeStaticIndices)
            {
                continue;
            }
            if (!isAttachmentReplay && cachedSlice.hasCachedModelMat && currentModelMat)
            {
                const F32* curMm = &currentModelMat->mMatrix[0][0];
                if (std::fabs(curMm[12] - cachedSlice.cachedModelMat[12]) > 32.0f ||
                    std::fabs(curMm[13] - cachedSlice.cachedModelMat[13]) > 32.0f)
                {
                    continue;
                }
            }
            const F32* mm = cachedSlice.hasCachedModelMat
                ? (currentModelMat ? &currentModelMat->mMatrix[0][0] : cachedSlice.cachedModelMat.data())
                : (currentModelMat ? &currentModelMat->mMatrix[0][0] : nullptr);
            const auto& refOrigin = cachedSlice.refOrigin;
            const std::array<float, 3> sliceHalfExtents = resolveCachedSliceHalfExtents(cachedSlice, mm);
            const U64 sliceWorldTransformHash =
                computeStaticWorldTransformHashFromSliceMm(mm, cachedSlice.usesModelOrigin, refOrigin);
            const bool replayDynamicCaster =
                isAttachmentReplay ||
                isDynamicMovingReplay ||
                (mm != nullptr && sFrameMovingMatPtrs.contains(mm)) ||
                ((replayMaterialFlags & kPbrAuthoredTextureAnimation) != 0u);
            std::array<float, 16> sliceWorldMatCamRel;
            if (mm)
            {
                sliceWorldMatCamRel = {
                    mm[0], mm[4], mm[8], cachedSlice.usesModelOrigin ? mm[12] - camOriginArr[0]
                        : mm[0] * refOrigin[0] + mm[4] * refOrigin[1] + mm[8] * refOrigin[2] + (mm[12] - camOriginArr[0]),
                    mm[1], mm[5], mm[9], cachedSlice.usesModelOrigin ? mm[13] - camOriginArr[1]
                        : mm[1] * refOrigin[0] + mm[5] * refOrigin[1] + mm[9] * refOrigin[2] + (mm[13] - camOriginArr[1]),
                    mm[2], mm[6], mm[10], cachedSlice.usesModelOrigin ? mm[14] - camOriginArr[2]
                        : mm[2] * refOrigin[0] + mm[6] * refOrigin[1] + mm[10] * refOrigin[2] + (mm[14] - camOriginArr[2]),
                    0.0f,  0.0f,  0.0f,   1.0f};
            }
            else
            {
                sliceWorldMatCamRel = {
                    1.0f, 0.0f, 0.0f, refOrigin[0] - camOriginArr[0],
                    0.0f, 1.0f, 0.0f, refOrigin[1] - camOriginArr[1],
                    0.0f, 0.0f, 1.0f, refOrigin[2] - camOriginArr[2],
                    0.0f, 0.0f, 0.0f, 1.0f};
            }
            std::array<float, 3> replayExactWorldTrans = refOrigin;
            if (mm && !cachedSlice.usesModelOrigin)
            {
                replayExactWorldTrans = {
                    mm[0] * refOrigin[0] + mm[4] * refOrigin[1] + mm[8] * refOrigin[2] + mm[12],
                    mm[1] * refOrigin[0] + mm[5] * refOrigin[1] + mm[9] * refOrigin[2] + mm[13],
                    mm[2] * refOrigin[0] + mm[6] * refOrigin[1] + mm[10] * refOrigin[2] + mm[14]};
            }
            else if (mm)
            {
                replayExactWorldTrans = {mm[12], mm[13], mm[14]};
            }

            bool isStaticRegReplay = !isAttachmentReplay && (currentModelMat == nullptr);
            if (!isAttachmentReplay && currentModelMat != nullptr)
            {
                const F32* curMmCheck = &currentModelMat->mMatrix[0][0];
                for (const F32* regMatPtr : sStaticRegionRenderMatPtrs)
                {
                    if (regMatPtr == curMmCheck)
                    {
                        isStaticRegReplay = true;
                        break;
                    }
                }
            }
            const bool inStaticArena =
                canAdmitSliceToStaticArena(cachedSlice) &&
                ensureSliceInStaticArena(cachedSlice);
            if (!cachedSlice.subBatches.empty())
            {
                bool anyReplaySubBatch = false;
                U32 outBaseVertCached = 0u;
                for (auto& sb : cachedSlice.subBatches)
                {
                    if (sb.indexCount < 3u ||
                        static_cast<std::size_t>(sb.firstIndexInSlice) + static_cast<std::size_t>(sb.indexCount) > cachedSlice.emittedIndexCount ||
                        mergedDraws.size() >= kMaxDirectNativeSceneDraws ||
                        staticDrawsEmitted >= kMaxDirectNativeStaticDraws ||
                        (!inStaticArena && !anyReplaySubBatch && plannedDynVerts + vCount > kMaxDirectNativeSceneVertices) ||
                        (!inStaticArena && plannedDynIndices + sb.indexCount > kMaxDirectNativeSceneIndices) ||
                        staticIndicesEmitted + sb.indexCount > kMaxDirectNativeStaticIndices)
                    {
                        continue;
                    }
                    (void)refreshReplayTexture(sb.cachedTex, sb.cachedTexSlot, 2u, false, sliceRequiresAlpha);
                    if (firedodoIsWorldTexSrvSlot(sb.cachedTexSlot))
                    {
                        sb.cachedIsFullyTransparent = texSlotIsFullyTransparent(sb.cachedTexSlot);
                        sb.cachedIsAlphaMasked = texSlotIsMasked(sb.cachedTexSlot);
                    }
                    const U32 sbSlot = (sb.cachedTexSlot != 2u || sb.cachedTex.key != 0u)
                        ? sb.cachedTexSlot
                        : cachedSlice.cachedTexSlot;
                    U32 sbPipelineKind = cachedSlice.basePipelineKind;
                    float sbAlphaCutoff = cachedSlice.baseAlphaCutoff;
                    if (!cachedSlice.isPbrSurface && sbPipelineKind == 0u && firedodoIsWorldTexSrvSlot(sbSlot))
                    {
                        const bool sbMasked = sb.cachedIsAlphaMasked || texSlotIsMasked(sbSlot);
                        if (cachedSlice.canAutoPromoteMask && sbMasked)
                        {
                            sbPipelineKind = 1u;
                            sbAlphaCutoff = std::clamp(cachedSlice.autoMaskCutoff, 0.02f, 0.99f);
                        }
                        else if (cachedSlice.canPromoteBlinnAlpha &&
                                 texSlotHasAlphaChannel(sbSlot, sb.cachedTex.handle.get()))
                        {
                            sbPipelineKind = 2u;
                            sbAlphaCutoff = 0.01f;
                        }
                    }
                    if (cachedSlice.canDemoteOpaqueBc1Alpha && firedodoIsWorldTexSrvSlot(sbSlot))
                    {
                        LLViewerTexture* sbOpaqueTex = sb.cachedTex.handle.get()
                            ? sb.cachedTex.handle.get()
                            : cachedSlice.cachedPrimaryTex.handle.get();
                        if (alphaDrawIsSolid(sbPipelineKind, sbAlphaCutoff, sbSlot, sbOpaqueTex))
                        {
                            sbPipelineKind = 0u;
                            sbAlphaCutoff = 0.0f;
                        }
                    }
                    if (!cachedSlice.isPbrSurface &&
                        sbPipelineKind != 0u &&
                        (isBuiltInInvisibleTexture(sb.cachedTex.handle.get()) ||
                         sb.cachedIsFullyTransparent ||
                         texSlotIsFullyTransparent(sbSlot)))
                    {
                        anySliceAccounted = true;
                        continue;
                    }
                    if (sbPipelineKind == 1u || sbPipelineKind == 2u ||
                        cachedSlice.canAutoPromoteMask || cachedSlice.canPromoteBlinnAlpha)
                    {
                        LLViewerTexture* sbTexPtr = sb.cachedTex.handle.get()
                            ? sb.cachedTex.handle.get()
                            : cachedSlice.cachedPrimaryTex.handle.get();
                        const U64 sbTexKey = (sb.cachedTex.key != 0u) ? sb.cachedTex.key : cachedSlice.cachedPrimaryTex.key;
                        markAndBoostVisibleAlphaOrMaskTex(sbTexPtr, sbTexKey, sbSlot);
                    }
                    if ((sbPipelineKind == 1u || sbPipelineKind == 2u) && sbSlot == 2u &&
                        (sb.cachedTex.key != 0u || cachedSlice.cachedPrimaryTex.key != 0u))
                    {
                        anySliceAccounted = true;
                        continue;
                    }
                    U32 sbFirstIdx = 0u;
                    S32 sbBaseVert = 0;
                    if (inStaticArena)
                    {
                        if (!anyReplaySubBatch)
                        {
                            staticVertsEmitted += vCount;
                            anyReplaySubBatch = true;
                        }
                        sbBaseVert = cachedSlice.arenaBaseVert;
                        sbFirstIdx = cachedSlice.arenaFirstIdx + sb.firstIndexInSlice;
                    }
                    else
                    {
                        const bool firstDynSub = !anyReplaySubBatch;
                        if (firstDynSub)
                        {
                            outBaseVertCached = static_cast<U32>(plannedDynVerts);
                            plannedDynVerts += vCount;
                            staticVertsEmitted += vCount;
                            anyReplaySubBatch = true;
                        }
                        sbBaseVert = static_cast<S32>(outBaseVertCached);
                        sbFirstIdx = static_cast<U32>(plannedDynIndices);
                        plannedDynIndices += sb.indexCount;
                        queueDirectDynamicPackJob(
                            cachedSlice,
                            firstDynSub ? cachedSlice.localVerts.data() : nullptr,
                            firstDynSub ? vCount : 0u,
                            firstDynSub ? outBaseVertCached : 0u,
                            cachedSlice.localIndices.data() + sb.firstIndexInSlice,
                            sb.indexCount,
                            sbFirstIdx);
                    }

                    D3D12NativeMeshDrawItem draw{};
                    draw.drawId = targetObjId;
                    draw.firstIndex = sbFirstIdx;
                    draw.indexCount = sb.indexCount;
                    draw.baseVertex = sbBaseVert;
                    draw.opaqueDoubleSidedOrMirrored =
                        firedodo_d3d12_shadow_opt::isOpaqueDrawDoubleSidedOrMirrored(
                            cachedSlice.doubleSidedMaterialOrTree,
                            firedodo_d3d12_shadow_opt::hasPositiveModelMatrixDet(sliceWorldMatCamRel.data()),
                            false);
                    draw.dxrSliceSourceVbo = cachedSlice.vboSerial;
                    draw.dxrSliceRevision = inStaticArena ? cachedSlice.dxrRangeRevision : 0u;
                    draw.dxrSliceVertexCount = cachedSlice.vCount;
                    draw.textureSlot = sbSlot;
                    draw.normalTextureSlot = cachedSlice.cachedNormalTexSlot;
                    draw.ormTextureSlot = cachedSlice.cachedOrmTexSlot;
                    draw.emissiveTextureSlot = cachedSlice.cachedEmissiveTexSlot;
                    touchWorldTexSlotFrame(draw.textureSlot);
                    draw.materialFlags = replayMaterialFlags;
                    draw.pipelineKind = sbPipelineKind;
                    draw.isWater = (sbPipelineKind == 3u);
                    draw.useStaticArena = inStaticArena;
                    draw.isDynamicShadowCaster = replayDynamicCaster;
                    draw.staticWorldTransformHash = inStaticArena ? sliceWorldTransformHash : 0u;
                    draw.hasLocalCenter = true;
                    draw.localCenter = sb.localCenterOffset;
                    draw.worldHalfExtents = resolveCachedSubBatchHalfExtents(
                        sb,
                        currentModelMat ? &currentModelMat->mMatrix[0][0] : nullptr);
                    draw.worldMatrixCamRel = sliceWorldMatCamRel;
                    draw.baseColor = cachedSlice.cachedBaseColor;
                    draw.materialParams = cachedSlice.cachedMaterialParams;
                    draw.pbrEmissiveRgb = cachedSlice.cachedPbrEmissiveRgb;
                    draw.texCoordScaleBias = {
                        cachedSlice.cachedNormScaleU,
                        cachedSlice.cachedNormScaleV,
                        sbAlphaCutoff,
                        (draw.pipelineKind == 2u) ? 1.0f : 0.0f};
                    firedodo_d3d12_fur_shell_class::resolveStaticCachedFurShell(
                        cachedSlice.cachedGeomFurShell,
                        cachedSlice.cachedGeomFurShellTier,
                        draw.pipelineKind,
                        (draw.materialFlags & 32u) != 0u,
                        draw.materialParams[0],
                        draw.materialParams[1],
                        draw.materialParams[2],
                        draw.isWater,
                        draw.isTerrain,
                        draw.isParticle,
                        false,
                        (draw.materialFlags & kMatFlagPlanarMirrorReceiver) != 0u,
                        (draw.materialFlags & kMatFlagUnlitFullbright) != 0u,
                        draw.isFurShell,
                        draw.furShellTier);
                    draw.furShellCollapse = draw.isFurShell ? cachedSlice.cachedFurShellCollapse : nullptr;
                    draw.furShellMultiTexSubDraw = (draw.furShellCollapse != nullptr);
                    const std::uint64_t replayBaseId = isStaticRegReplay
                        ? 0u
                        : computeStaticVboSliceKey(
                              nullptr,
                              cachedSlice.vboSerial != 0u
                                  ? cachedSlice.vboSerial
                                  : static_cast<uint64_t>(reinterpret_cast<std::uintptr_t>(cachedSlice.mappedVertsPtr)),
                              0u,
                              cachedSlice.vStart,
                              cachedSlice.vCount,
                              cachedSlice.iOffset,
                              cachedSlice.iCount,
                              0u);
                    sPendingExactWorldTrans = replayExactWorldTrans;
                    sPendingExactWorldTransValid = true;
                    sPendingMultiLodSliceKey = 0u;
                    sPendingVolObjKey64 = (!isAttachmentReplay && !isDynamicMovingReplay) ? targetObjKey64 : 0u;
                    pushMergedDraw(draw, replayBaseId != 0u ? makeDrawVelocityKey(replayBaseId, 0u, sb.textureListIndex + 1u) : 0u);
                    if (draw.useStaticArena)
                    {
                        ++staticArenaDrawsEmittedThisFrame;
                    }
                    if (draw.pipelineKind == 3u)
                    {
                        ++waterDrawsEmitted;
                    }
                    staticIndicesEmitted += sb.indexCount;
                    ++staticDrawsEmitted;
                    anySliceReplayed = true;
                    anySliceAccounted = true;
                }
                if (anyReplaySubBatch)
                {
                    touchWorldTexSlotFrame(cachedSlice.cachedNormalTexSlot);
                    touchWorldTexSlotFrame(cachedSlice.cachedOrmTexSlot);
                    touchWorldTexSlotFrame(cachedSlice.cachedEmissiveTexSlot);
                }
                continue;
            }

            if (!cachedSlice.isPbrSurface &&
                cachedSlice.cachedPipelineKind != 0u &&
                (isBuiltInInvisibleTexture(cachedSlice.cachedPrimaryTex.handle.get()) ||
                 cachedSlice.cachedIsFullyTransparent ||
                 texSlotIsFullyTransparent(cachedSlice.cachedTexSlot)))
            {
                anySliceAccounted = true;
                continue;
            }

            if (cachedSlice.cachedPipelineKind == 1u || cachedSlice.cachedPipelineKind == 2u ||
                cachedSlice.canAutoPromoteMask || cachedSlice.canPromoteBlinnAlpha)
            {
                markAndBoostVisibleAlphaOrMaskTex(
                    cachedSlice.cachedPrimaryTex.handle.get(),
                    cachedSlice.cachedPrimaryTex.key,
                    cachedSlice.cachedTexSlot);
            }
            if (cachedSlice.cachedPipelineKind == 2u &&
                cachedSlice.cachedTexSlot == 2u &&
                cachedSlice.cachedPrimaryTex.key != 0u)
            {
                anySliceAccounted = true;
                continue;
            }

            S32 outBaseVertCached = 0;
            U32 outFirstIdxCached = 0u;
            if (inStaticArena)
            {
                outBaseVertCached = cachedSlice.arenaBaseVert;
                outFirstIdxCached = cachedSlice.arenaFirstIdx;
            }
            else
            {
                outBaseVertCached = static_cast<S32>(plannedDynVerts);
                outFirstIdxCached = static_cast<U32>(plannedDynIndices);
                plannedDynVerts += vCount;
                plannedDynIndices += iCount;
                queueDirectDynamicPackJob(
                    cachedSlice,
                    cachedSlice.localVerts.data(),
                    vCount,
                    static_cast<U32>(outBaseVertCached),
                    cachedSlice.localIndices.data(),
                    iCount,
                    outFirstIdxCached);
            }

            D3D12NativeMeshDrawItem draw{};
            draw.drawId = targetObjId;
            draw.firstIndex = outFirstIdxCached;
            draw.indexCount = iCount;
            draw.baseVertex = outBaseVertCached;
            draw.opaqueDoubleSidedOrMirrored =
                firedodo_d3d12_shadow_opt::isOpaqueDrawDoubleSidedOrMirrored(
                    cachedSlice.doubleSidedMaterialOrTree,
                    firedodo_d3d12_shadow_opt::hasPositiveModelMatrixDet(sliceWorldMatCamRel.data()),
                    false);
            if (inStaticArena && cachedSlice.cachedPipelineKind == 0u && cachedSlice.arenaShadowIdxCount >= 3u)
            {
                draw.shadowFirstIndex = cachedSlice.arenaShadowFirstIdx;
                draw.shadowIndexCount = cachedSlice.arenaShadowIdxCount;
            }
            draw.dxrSliceSourceVbo = cachedSlice.vboSerial;
            draw.dxrSliceRevision = inStaticArena ? cachedSlice.dxrRangeRevision : 0u;
            draw.dxrSliceVertexCount = cachedSlice.vCount;
            draw.textureSlot = cachedSlice.cachedTexSlot;
            draw.normalTextureSlot = cachedSlice.cachedNormalTexSlot;
            draw.ormTextureSlot = cachedSlice.cachedOrmTexSlot;
            draw.emissiveTextureSlot = cachedSlice.cachedEmissiveTexSlot;
            touchWorldTexSlotFrame(draw.textureSlot);
            touchWorldTexSlotFrame(draw.normalTextureSlot);
            touchWorldTexSlotFrame(draw.ormTextureSlot);
            touchWorldTexSlotFrame(draw.emissiveTextureSlot);
            draw.materialFlags = replayMaterialFlags;
            draw.pipelineKind = cachedSlice.cachedPipelineKind;
            draw.isWater = (cachedSlice.cachedPipelineKind == 3u);
            draw.useStaticArena = inStaticArena;
            draw.isDynamicShadowCaster = replayDynamicCaster;
            draw.staticWorldTransformHash = inStaticArena ? sliceWorldTransformHash : 0u;
            draw.hasLocalCenter = true;
            draw.localCenter = cachedSlice.localCenterOffset;
            draw.worldHalfExtents = sliceHalfExtents;
            draw.worldMatrixCamRel = sliceWorldMatCamRel;
            draw.baseColor = cachedSlice.cachedBaseColor;
            draw.materialParams = cachedSlice.cachedMaterialParams;
            draw.pbrEmissiveRgb = cachedSlice.cachedPbrEmissiveRgb;
            draw.texCoordScaleBias = {
                cachedSlice.cachedNormScaleU,
                cachedSlice.cachedNormScaleV,
                cachedSlice.cachedAlphaCutoff,
                (draw.pipelineKind == 2u) ? 1.0f : 0.0f};
            firedodo_d3d12_fur_shell_class::resolveStaticCachedFurShell(
                cachedSlice.cachedGeomFurShell,
                cachedSlice.cachedGeomFurShellTier,
                draw.pipelineKind,
                (draw.materialFlags & 32u) != 0u,
                draw.materialParams[0],
                draw.materialParams[1],
                draw.materialParams[2],
                draw.isWater,
                draw.isTerrain,
                draw.isParticle,
                false,
                (draw.materialFlags & kMatFlagPlanarMirrorReceiver) != 0u,
                (draw.materialFlags & kMatFlagUnlitFullbright) != 0u,
                draw.isFurShell,
                draw.furShellTier);
            draw.furShellCollapse = draw.isFurShell ? cachedSlice.cachedFurShellCollapse : nullptr;
            const std::uint64_t replayBaseId = isStaticRegReplay
                ? 0u
                : computeStaticVboSliceKey(
                      nullptr,
                      cachedSlice.vboSerial != 0u
                          ? cachedSlice.vboSerial
                          : static_cast<uint64_t>(reinterpret_cast<std::uintptr_t>(cachedSlice.mappedVertsPtr)),
                      0u,
                      cachedSlice.vStart,
                      cachedSlice.vCount,
                      cachedSlice.iOffset,
                      cachedSlice.iCount,
                      0u);
            sPendingExactWorldTrans = replayExactWorldTrans;
            sPendingExactWorldTransValid = true;
            sPendingMultiLodSliceKey = sliceKey;
            sPendingVolObjKey64 = (!isAttachmentReplay && !isDynamicMovingReplay) ? targetObjKey64 : 0u;
            pushMergedDraw(draw, replayBaseId != 0u ? makeDrawVelocityKey(replayBaseId, 0u, 0u) : 0u);
            if (draw.useStaticArena)
            {
                ++staticArenaDrawsEmittedThisFrame;
            }
            if (draw.pipelineKind == 3u)
            {
                ++waterDrawsEmitted;
            }
            staticVertsEmitted += vCount;
            staticIndicesEmitted += iCount;
            ++staticDrawsEmitted;
            anySliceReplayed = true;
            anySliceAccounted = true;
        }
        const bool replayHandled = anySliceReplayed || anySliceAccounted;
        if (replayHandled)
        {
            markObjKey64Rendered(targetObjKey64);
        }
        return replayHandled;
    }

    void SceneGBufferRecorder::maintainArenasAndResetOnRegionChange()
    {
    firedodo_gpu::BudgetSnapshot budget{};
    const auto* bridge = FiredodoRenderBridge::getExistingInstance();
    const bool measured = bridge && bridge->getGpuBudgetSnapshot(budget) &&
        budget.local.known && budget.local.result >= 0 && budget.local.budgetBytes != 0u &&
        budget.ageSeconds <= firedodo_gpu::TexturePressureController::maxAgeSeconds;
    sGeometryBudgetTight = measured && budget.local.headroom() <
        std::min<U64>(budget.local.budgetBytes / 12u, 960ull * 1024u * 1024u);
    sGeometryHeadroomBytes = measured ? budget.local.headroom() : ~0ull;
    if (const U64 forcedHeadroom = forcedGeometryHeadroomBytes(); forcedHeadroom != ~0ull)
    {
        sGeometryBudgetTight = true; // Round 37: test hook
        sGeometryHeadroomBytes = forcedHeadroom;
    }
    LLViewerRegion* curAgentRegion = gAgent.getRegion();
    const U64 curRegionHandle = curAgentRegion ? curAgentRegion->getHandle() : 0u;
    regionChangedOrUnloaded =
        (sLastActiveRegionHandle != 0u && curRegionHandle != sLastActiveRegionHandle);
    sLastActiveRegionHandle = curRegionHandle;
    preCheckCamDx = sHasLastVelocityCamOrigin ? (sLastVelocityCamOrigin[0] - camOriginArr[0]) : 0.0f;
    preCheckCamDy = sHasLastVelocityCamOrigin ? (sLastVelocityCamOrigin[1] - camOriginArr[1]) : 0.0f;
    preCheckCamDz = sHasLastVelocityCamOrigin ? (sLastVelocityCamOrigin[2] - camOriginArr[2]) : 0.0f;
    const float preCheckCamJumpSq =
        preCheckCamDx * preCheckCamDx + preCheckCamDy * preCheckCamDy + preCheckCamDz * preCheckCamDz;
    frameCameraTeleportCut32m =
        regionChangedOrUnloaded ||
        !sHasLastVelocityCamOrigin ||
        !std::isfinite(preCheckCamJumpSq) ||
        preCheckCamJumpSq > (32.0f * 32.0f);
    const std::uint64_t curSliceCacheEpoch = nativeCutoverState().staticVboSliceCacheEpoch.load(std::memory_order_acquire);
    if (sLastSliceCacheEpoch != curSliceCacheEpoch || regionChangedOrUnloaded)
    {
        sRetainedGroupRejectCooldown.clear();
        sLastFrameInvalidatedSpatialGroups.clear();
        {
            std::lock_guard<std::mutex> rgLock(sRetainedSpatialGroupMutex);
            sRetainedSpatialGroupCache.clear();
            sVboSerialToRetainedSgs.clear();
            sInvalidatedSpatialGroupsSinceLastFrame.clear();
            sPendingRetiredStaticSliceKeys.clear();
            sPendingInvalidatedVboSerials.clear();
            sRetainedSceneDiag.retainedGroupCacheEntries.store(0u, std::memory_order_relaxed);
        }
        sStep2bFastReplayCache.clear();
        firedodoStep2bFastReplayClearReverseIndex();
        clearMultiLodCachesAndRegistry();
        std::remove_reference_t<decltype(staticVboSliceCache)>().swap(staticVboSliceCache);
        staticVboSliceCache.reserve(4096u);
        std::remove_reference_t<decltype(sVboSerialToSliceKeys)>().swap(sVboSerialToSliceKeys);
        sVboSerialToSliceKeys.reserve(4096u);
        sLiveStaticSliceHeapBytes = 0u;
        std::remove_reference_t<decltype(sStaticSliceLineage)>().swap(sStaticSliceLineage);
        sStaticSliceLineage.reserve(4096u);
        std::remove_reference_t<decltype(sRiggedSliceCache)>().swap(sRiggedSliceCache);
        sRiggedSliceCache.reserve(1024u);
        sClassicPartLastSliceKey.clear();
        if (sRiggedBindMissHistory) sRiggedBindMissHistory->clear();
        sRiggedOwnerSliceKeys.clear();
        std::remove_reference_t<decltype(sVboSerialToRiggedSliceKeys)>().swap(sVboSerialToRiggedSliceKeys);
        sVboSerialToRiggedSliceKeys.reserve(1024u);
        sRetainedImpostorBindBytesAtSweep = 0u;
        sRetainedImpostorBindSlicesAtSweep = 0u;
        bumpRiggedSliceEraseEpoch();
        sLiveRiggedSliceHeapBytes = 0u;
        sLiveRiggedCpuStagingBytes = 0u;
        sCachedRiggedObjectFaces.clear();
        sFastRiggedMapDraws.clear();
        sVboSerialToRiggedObjKeys.clear();
        clearDrawableStampCache();
        std::remove_reference_t<decltype(sPersistentBonePaletteHistory)>().swap(sPersistentBonePaletteHistory);
        sPersistentBonePaletteHistory.reserve(128u);
        sPrevDrawWorldMatricesByKey.clear();
        sHasLastVelocityCamOrigin = false;
        std::remove_reference_t<decltype(lastObjectSliceKeys)>().swap(lastObjectSliceKeys);
        lastObjectSliceKeys.reserve(4096u);
        clearAllDrawInfoCacheShards();
        SceneWorldTexResolver::resetPersistentTexCacheAndWarmup(curSceneElapsedSec);
        sRoWorldTexKeyToSlot.initialized = false;
        sCrowdImpostorTracker.resetAll();
        sSuppressedAvatarSnapshot.clear();
        for (auto& flagAtom : sImpostorSlotIncompleteMeshesOrSlices)
        {
            flagAtom.store(0u, std::memory_order_relaxed);
        }
        std::vector<CachedManualProbeEntry>().swap(sCachedManualProbeObjects);
        sLastManualProbeScanFrame = 0u;
        sLastManualProbeObjCount = -1;
        sLastManualProbeDeadCount = 0u;
        std::vector<CachedStep2bCandidate>().swap(sCachedStep2bCandidates);
        sLastStep2bScanFrame = 0u;
        sLastStep2bObjCount = -1;
        sLastStep2bDeadCount = 0u;
        sLastStep2bNewCount = 0u;
        std::vector<CachedStep2bFoliageEntry>().swap(sStep2bTreeGrassCandidates);
        sLastTreeGrassScanFrame = 0u;
        sLastTreeGrassObjCount = -1;
        firedodoSceneClearCachedProbeScenes();
        sLastWinningMirrorLocalId = 0u;
        sAvatarLastLiveRiggedFrame.clear();
        sStaticGpuSlackFrames = 0u;
        sRiggedGpuSlackFrames = 0u;
        sLastStaticShrinkAttemptedCapBytes = 0u;
        sLastStaticShrinkAttemptedLiveBytes = 0u;
        sLastRiggedShrinkAttemptedCapBytes = 0u;
        sLastRiggedShrinkAttemptedLiveBytes = 0u;
        sRiggedArrivalBurstFrames = 0u;
        // Leak #3 guard: on device-loss / full arena epoch reset, trigger canonical LLSpatialGroup
        // REBUILD_ALL | GEOM_DIRTY for every cold-evicted VBO so LLVolumeFace restores it cleanly.
        (void)firedodo_static_vbo_eviction::globalCoordinator().requestCanonicalRebuildAllColdEvictedForDeviceLoss();
        sStaticArenaTotalVerts = 0u;
        sStaticArenaTotalIndices = 0u;
        sStaticArenaDeadVerts = 0u;
        sStaticArenaDeadIndices = 0u;
        sStaticArenaRetiredVertSpans.clear();
        sStaticArenaRetiredIdxSpans.clear();
        if (++sStaticArenaRetireSerial == 0u)
        {
            ++sStaticArenaRetireSerial;
        }
        sPendingStaticArenaCompaction = false;
        ++sStaticArenaGeneration;
        if (sStaticArenaGeneration == 0u)
        {
            ++sStaticArenaGeneration;
        }
        clearMultiLodCachesAndRegistry();
        sRiggedBindArenaTotalVerts = 0u;
        sRiggedBindArenaTotalIndices = 0u;
        sRiggedBindArenaDeadVerts = 0u;
        sRiggedBindArenaDeadIndices = 0u;
        sRiggedBindFreeVertSpans.clear();
        sRiggedBindFreeIdxSpans.clear();
        sSkinnedOutputArenaTotalVerts = 0u;
        sSkinnedOutputArenaDeadVerts = 0u;
        sSkinnedOutputFreeSpans.clear();
        sPendingRiggedBindArenaCompaction = false;
        sSelfRiggedBindDemand = false; // Round 25
        sBindVertDemand = {};
        sBindIndexDemand = {};
        sSkinnedDemand = {};
        ++sRiggedBindArenaGeneration;
        if (sRiggedBindArenaGeneration == 0u)
        {
            ++sRiggedBindArenaGeneration;
        }
        firedodo_rigged_async_pack::RiggedAsyncPacker::instance().cancelAllAndAdvanceEpoch();
        firedodoRequestStaticArenaGpuShrink(0u, 0u);
        firedodoRequestRiggedArenaGpuShrink(0u, 0u, 0u);
        sLastStaticGpuShrinkReqFrame = frameNum;
        sLastRiggedGpuShrinkReqFrame = frameNum;
        sLastSliceCacheEpoch = curSliceCacheEpoch;
        noteRigArenaDisruption(frameNum); // Round 24: dropout reason
        sLastArenaCompactFrame = frameNum;
        sLastRiggedArenaCompactFrame = frameNum;
    }
    else
    {
        {
            // Drain any async-encoded world textures completed during the previous frame's GPU wait
            // before Step-2a builds sRoWorldTexKeyToSlot (single relaxed atomic check when empty).
            firedodoDrainPendingWorldTexStagingForScene();

            std::unordered_set<const LLSpatialGroup*> invalidatedSgs;
            std::vector<std::uint64_t> retiredSliceKeys;
            std::vector<PendingInvalidatedVboSerial> invalidatedVbos;
            sLastFrameInvalidatedSpatialGroups.clear();
            {
                std::lock_guard<std::mutex> rgLock(sRetainedSpatialGroupMutex);
                if (!sInvalidatedSpatialGroupsSinceLastFrame.empty())
                {
                    invalidatedSgs.swap(sInvalidatedSpatialGroupsSinceLastFrame);
                }
                if (!sPendingRetiredStaticSliceKeys.empty())
                {
                    retiredSliceKeys.swap(sPendingRetiredStaticSliceKeys);
                }
                if (!sPendingInvalidatedVboSerials.empty())
                {
                    invalidatedVbos.swap(sPendingInvalidatedVboSerials);
                }
            }
            if (!invalidatedSgs.empty())
            {
                sLastFrameInvalidatedSpatialGroups.reserve(invalidatedSgs.size());
                for (const LLSpatialGroup* invSg : invalidatedSgs)
                {
                    sLastFrameInvalidatedSpatialGroups.push_back(invSg);
                }
            }
            if (!invalidatedSgs.empty() && !sRetainedGroupRejectCooldown.empty())
            {
                for (const LLSpatialGroup* invSg : invalidatedSgs)
                {
                    sRetainedGroupRejectCooldown.erase(invSg);
                }
            }
            if ((!invalidatedSgs.empty() || !invalidatedVbos.empty()) && !sRetainedSpatialGroupCache.empty())
            {
                std::lock_guard<std::mutex> rgLock(sRetainedSpatialGroupMutex);
                U32 invRetCount = 0u;
                for (const LLSpatialGroup* invSg : invalidatedSgs)
                {
                    if (sRetainedSpatialGroupCache.erase(invSg) > 0u)
                    {
                        ++invRetCount;
                    }
                }
                for (const PendingInvalidatedVboSerial& inv : invalidatedVbos)
                {
                    auto itRetV = sVboSerialToRetainedSgs.find(inv.vboSerial);
                    if (itRetV == sVboSerialToRetainedSgs.end())
                    {
                        continue;
                    }
                    for (const LLSpatialGroup* invSg : itRetV->second)
                    {
                        sRetainedGroupRejectCooldown.erase(invSg);
                        auto itRC = sRetainedSpatialGroupCache.find(invSg);
                        if (itRC == sRetainedSpatialGroupCache.end())
                        {
                            continue;
                        }
                        bool matchesEpoch = true;
                        if (inv.newEpochOrZero != 0u)
                        {
                            matchesEpoch = false;
                            for (const RetainedSpatialGroupDrawEntry& rdCheck : itRC->second.draws)
                            {
                                if (rdCheck.vboSerial == inv.vboSerial && rdCheck.vboEpoch != inv.newEpochOrZero)
                                {
                                    matchesEpoch = true;
                                    break;
                                }
                            }
                            if (!matchesEpoch)
                            {
                                for (const RetainedInvisibleVbMark& ivmCheck : itRC->second.invisibleVbMarks)
                                {
                                    if (ivmCheck.vboSerial == inv.vboSerial && ivmCheck.vboEpoch != inv.newEpochOrZero)
                                    {
                                        matchesEpoch = true;
                                        break;
                                    }
                                }
                            }
                        }
                        if (matchesEpoch)
                        {
                            sRetainedSpatialGroupCache.erase(itRC);
                            ++invRetCount;
                        }
                    }
                    if (inv.newEpochOrZero == 0u)
                    {
                        sVboSerialToRetainedSgs.erase(itRetV);
                    }
                }
                if (invRetCount > 0u)
                {
                    sRetainedSceneDiag.retainedInvalidationsTotal.fetch_add(invRetCount, std::memory_order_relaxed);
                    sRetainedSceneDiag.retainedGroupCacheEntries.store(
                        static_cast<std::uint32_t>(sRetainedSpatialGroupCache.size()),
                        std::memory_order_relaxed);
                }
            }
            if (!invalidatedSgs.empty() && !sStep2bFastReplayCache.empty())
            {
                (void)firedodoStep2bFastReplayEraseBySgs(sStep2bFastReplayCache, invalidatedSgs);
            }
            if (!invalidatedVbos.empty() && !sStep2bFastReplayCache.empty())
            {
                if (firedodoStep2bFastReplayEraseByVbos(sStep2bFastReplayCache, invalidatedVbos) > 0u)
                {
                    firedodo_step2a_cache::noteLateVboInvalidation();
                }
            }
            if (!invalidatedSgs.empty() && !sCachedStep2bCandidates.empty())
            {
                for (CachedStep2bCandidate& ce : sCachedStep2bCandidates)
                {
                    if (ce.cachedMetaValid && invalidatedSgs.find(ce.cachedSg) != invalidatedSgs.end())
                    {
                        ce.cachedMetaValid = false;
                    }
                }
            }
            if (!invalidatedVbos.empty() && !sVboSerialToSliceKeys.empty() && !staticVboSliceCache.empty())
            {
                for (const PendingInvalidatedVboSerial& inv : invalidatedVbos)
                {
                    auto itVs = sVboSerialToSliceKeys.find(inv.vboSerial);
                    if (itVs == sVboSerialToSliceKeys.end())
                    {
                        continue;
                    }
                    std::vector<std::uint64_t>& keysVec = itVs->second;
                    std::size_t keepWrite = 0u;
                    for (std::uint64_t sKey : keysVec)
                    {
                        auto itDead = staticVboSliceCache.find(sKey);
                        if (itDead == staticVboSliceCache.end())
                        {
                            continue;
                        }
                        if (inv.newEpochOrZero == 0u || itDead->second.vboEpoch != inv.newEpochOrZero)
                        {
                            if (itDead->second.arenaGeneration == sStaticArenaGeneration)
                            {
                                retireStaticArenaRawSpan(
                                    itDead->second.arenaBaseVert,
                                    itDead->second.vCount,
                                    itDead->second.arenaFirstIdx,
                                    itDead->second.emittedIndexCount,
                                    frameNum);
                                if (itDead->second.arenaShadowIdxCount >= 3u)
                                {
                                    retireStaticArenaRawSpan(
                                        -1,
                                        0u,
                                        itDead->second.arenaShadowFirstIdx,
                                        itDead->second.arenaShadowIdxCount,
                                        frameNum);
                                    itDead->second.arenaShadowFirstIdx = 0u;
                                    itDead->second.arenaShadowIdxCount = 0u;
                                }
                            }
                            if (itDead->second.volumeObjKey64 != 0u)
                            {
                                firedodo_d3d12_gpu_scene::unownPersistentVolumeLod(itDead->second.volumeObjKey64);
                                firedodo_d3d12_gpu_scene::markPersistentVolumeLodDirty(itDead->second.volumeObjKey64);
                            }
                            sSliceKeyToMultiLodMap.erase(itDead->first);
                            releaseStaticSliceHeapBytes(itDead->second);
                            staticVboSliceCache.erase(itDead);
                        }
                        else
                        {
                            keysVec[keepWrite++] = sKey;
                        }
                    }
                    if (inv.newEpochOrZero == 0u || keepWrite == 0u)
                    {
                        sVboSerialToSliceKeys.erase(itVs);
                    }
                    else
                    {
                        keysVec.resize(keepWrite);
                    }
                }
            }
            if (!invalidatedVbos.empty() && !sVboSerialToRiggedObjKeys.empty())
            {
                for (const PendingInvalidatedVboSerial& inv : invalidatedVbos)
                {
                    invalidateRiggedObjectFacesForVbo(inv.vboSerial);
                }
            }
            if (!invalidatedVbos.empty())
            {
                retireInvalidatedRiggedVboSerials(invalidatedVbos);
            }
            if (!retiredSliceKeys.empty() && !staticVboSliceCache.empty())
            {
                for (std::uint64_t rKey : retiredSliceKeys)
                {
                    auto itDead = staticVboSliceCache.find(rKey);
                    if (itDead != staticVboSliceCache.end())
                    {
                        if (itDead->second.arenaGeneration == sStaticArenaGeneration)
                        {
                            retireStaticArenaRawSpan(
                                itDead->second.arenaBaseVert,
                                itDead->second.vCount,
                                itDead->second.arenaFirstIdx,
                                itDead->second.emittedIndexCount,
                                frameNum);
                            if (itDead->second.arenaShadowIdxCount >= 3u)
                            {
                                retireStaticArenaRawSpan(
                                    -1,
                                    0u,
                                    itDead->second.arenaShadowFirstIdx,
                                    itDead->second.arenaShadowIdxCount,
                                    frameNum);
                                itDead->second.arenaShadowFirstIdx = 0u;
                                itDead->second.arenaShadowIdxCount = 0u;
                            }
                        }
                        if (itDead->second.volumeObjKey64 != 0u)
                        {
                            firedodo_d3d12_gpu_scene::unownPersistentVolumeLod(itDead->second.volumeObjKey64);
                            firedodo_d3d12_gpu_scene::markPersistentVolumeLodDirty(itDead->second.volumeObjKey64);
                        }
                        sSliceKeyToMultiLodMap.erase(itDead->first);
                        releaseStaticSliceHeapBytes(itDead->second);
                        staticVboSliceCache.erase(itDead);
                    }
                }
            }
        }
        {
            auto& stTrimCheck = nativeCutoverState();
            bool staticDeltasEmpty = false;
            {
                std::lock_guard<std::mutex> trimLock(stTrimCheck.mutex);
                staticDeltasEmpty =
                    stTrimCheck.staticArenaDeltaVertices.empty() &&
                    stTrimCheck.staticArenaDeltaIndices.empty();
            }
            if (staticDeltasEmpty &&
                sStaticArenaDeltaVerts.empty() &&
                sStaticArenaDeltaIndices.empty())
            {
                const U32 prevStaticTotalVertsBeforeTrim = sStaticArenaTotalVerts;
                const U32 prevStaticTotalIdxBeforeTrim = sStaticArenaTotalIndices;
                sStaticArenaRetiredVertSpans.trimTrailing(
                    sStaticArenaTotalVerts,
                    sStaticArenaDeadVerts,
                    frameNum);
                sStaticArenaRetiredIdxSpans.trimTrailing(
                    sStaticArenaTotalIndices,
                    sStaticArenaDeadIndices,
                    frameNum);
                if (sStaticArenaTotalVerts < prevStaticTotalVertsBeforeTrim ||
                    sStaticArenaTotalIndices < prevStaticTotalIdxBeforeTrim)
                {
                    sRetainedSceneDiag.staticArenaSpanReusesTotal.fetch_add(1u, std::memory_order_relaxed);
                }
            }
        }
        // Register pure static PARTITION_VOLUME non-bridge VBOs from retained spatial groups
        // with their owning LLSpatialGroup* and mark GPU-arena resident only at 100% vertex coverage.
        // Always inspect live sg->getDataBegin()..getDataEnd() and live ref-counted sg->mDrawMap
        // (never dereference unvalidated raw pointers cached inside retEntry).
        if (((frameNum & 3u) == 0u) && firedodo_static_vbo_eviction::isColdCpuVboEvictionEnabled())
        {
            std::lock_guard<std::mutex> rgLock(sRetainedSpatialGroupMutex);
            const std::size_t totalRetainedGroups = sRetainedSpatialGroupCache.size();
            static thread_local std::size_t sColdVboSweepCursor = 0u;
            if (sColdVboSweepCursor >= totalRetainedGroups)
            {
                sColdVboSweepCursor = 0u;
            }
            constexpr std::size_t kMaxColdVboSweepGroupsPerSlice = 32u;
            const std::size_t sliceStart = sColdVboSweepCursor;
            const std::size_t sliceEnd = std::min(totalRetainedGroups, sliceStart + kMaxColdVboSweepGroupsPerSlice);
            sColdVboSweepCursor = (sliceEnd >= totalRetainedGroups) ? 0u : sliceEnd;

            std::vector<const LLVertexBuffer*> seenGroupVbs;
            std::vector<firedodo_static_vbo_eviction::VertexRange> covRanges;
            std::size_t rgIdx = 0u;
            for (const auto& rgPair : sRetainedSpatialGroupCache)
            {
                if (rgIdx < sliceStart)
                {
                    ++rgIdx;
                    continue;
                }
                if (rgIdx >= sliceEnd)
                {
                    break;
                }
                ++rgIdx;
                LLSpatialGroup* sg = const_cast<LLSpatialGroup*>(rgPair.first);
                const RetainedSpatialGroupCacheEntry& retEntry = rgPair.second;
                if (!sg || sg->isDead() || sg->isHUDGroup() ||
                    sg->hasState(LLSpatialGroup::GEOM_DIRTY | LLSpatialGroup::MESH_DIRTY |
                                 LLSpatialGroup::NEW_DRAWINFO) ||
                    sg->mDrawMap.empty() ||
                    retEntry.arenaGeneration != sStaticArenaGeneration)
                {
                    continue;
                }
                LLSpatialPartition* part = sg->getSpatialPartition();
                if (!part || part->mPartitionType != LLViewerRegion::PARTITION_VOLUME || part->asBridge() != nullptr)
                {
                    continue;
                }
                uint32_t groupPinReason = LLVertexBuffer::COLD_PIN_NONE;
                for (LLSpatialGroup::element_iter it = sg->getDataBegin(); it != sg->getDataEnd(); ++it)
                {
                    if (!(*it) || !(*it)->hasDrawable())
                    {
                        continue;
                    }
                    LLDrawable* d = static_cast<LLDrawable*>((*it)->getDrawable());
                    if (!d || d->isDead())
                    {
                        groupPinReason |= LLVertexBuffer::COLD_PIN_DYNAMIC;
                        continue;
                    }
                    if (d->isSpatialBridge())
                    {
                        groupPinReason |= LLVertexBuffer::COLD_PIN_BRIDGE;
                        continue;
                    }
                    if (d->isActive() || d->isState(LLDrawable::ANIMATED_CHILD | LLDrawable::REBUILD_ALL))
                    {
                        groupPinReason |= LLVertexBuffer::COLD_PIN_DYNAMIC;
                        continue;
                    }
                    if (d->isState(LLDrawable::RIGGED))
                    {
                        groupPinReason |= LLVertexBuffer::COLD_PIN_RIGGED;
                        continue;
                    }
                    LLViewerObject* vobj = d->getVObj();
                    if (!vobj || vobj->isDead() || vobj->isAttachment() || vobj->isHUDAttachment() ||
                        vobj->getPCode() != LL_PCODE_VOLUME ||
                        vobj->mReflectionProbe.notNull() || vobj->isReflectionProbe())
                    {
                        groupPinReason |= LLVertexBuffer::COLD_PIN_DYNAMIC;
                        continue;
                    }
                    if (vobj->isSelected())
                    {
                        groupPinReason |= LLVertexBuffer::COLD_PIN_SELECTED;
                        continue;
                    }
                    if (LLVOVolume* vov = d->getVOVolume())
                    {
                        if (vov->isRiggedMesh() || vov->isAnimatedObject())
                        {
                            groupPinReason |= LLVertexBuffer::COLD_PIN_RIGGED;
                            continue;
                        }
                        if (vov->mTextureAnimp != nullptr)
                        {
                            groupPinReason |= LLVertexBuffer::COLD_PIN_TEXMAT;
                            continue;
                        }
                    }
                }
                seenGroupVbs.clear();
                for (const auto& dmPair : sg->mDrawMap)
                {
                    const U32 pType = dmPair.first;
                    const bool isInvisiblePass =
                        (pType == LLRenderPass::PASS_INVISIBLE ||
                         pType == LLRenderPass::PASS_INVISIBLE_RIGGED ||
                         pType == LLRenderPass::PASS_INVISI_SHINY ||
                         pType == LLRenderPass::PASS_INVISI_SHINY_RIGGED ||
                         pType == LLRenderPass::PASS_ALPHA_INVISIBLE ||
                         pType == LLRenderPass::PASS_ALPHA_INVISIBLE_RIGGED);
                    for (const auto& diPtr : dmPair.second)
                    {
                        const LLDrawInfo* di = diPtr.get();
                        if (!di || !di->mVertexBuffer.notNull())
                        {
                            continue;
                        }
                        const LLVertexBuffer* vb = di->mVertexBuffer.get();
                        if (isInvisiblePass)
                        {
                            firedodoPinVboPreventColdCpuEvictionWithReason(
                                vb, LLVertexBuffer::COLD_PIN_WATER_EXCLUSION);
                            continue;
                        }
                        if (di->mSkinInfo.notNull() || di->mAvatar.notNull())
                        {
                            firedodoPinVboPreventColdCpuEvictionWithReason(
                                vb, LLVertexBuffer::COLD_PIN_RIGGED);
                            continue;
                        }
                        if (di->mTextureMatrix != nullptr)
                        {
                            firedodoPinVboPreventColdCpuEvictionWithReason(
                                vb, LLVertexBuffer::COLD_PIN_TEXMAT);
                            continue;
                        }
                        if (groupPinReason != LLVertexBuffer::COLD_PIN_NONE)
                        {
                            firedodoPinVboPreventColdCpuEvictionWithReason(vb, groupPinReason);
                            continue;
                        }
                        if (sColdVboHasHiddenVertsFn != nullptr && sColdVboHasHiddenVertsFn(vb))
                        {
                            firedodoPinVboPreventColdCpuEvictionWithReason(
                                vb, LLVertexBuffer::COLD_PIN_HIDDEN_VERTS);
                            continue;
                        }
                        if (std::find(seenGroupVbs.begin(), seenGroupVbs.end(), vb) != seenGroupVbs.end())
                        {
                            continue;
                        }
                        seenGroupVbs.push_back(vb);
                        if (vb->getColdEvictPinReasonMask() != 0u || vb->isColdCpuEvicted())
                        {
                            continue;
                        }
                        uint64_t vboSerial = 0u;
                        uint32_t vboEpoch = 0u;
                        firedodoQueryVertexBufferSerialAndEpoch(vb, vboSerial, vboEpoch);
                        if (vboSerial == 0u)
                        {
                            continue;
                        }
                        const auto itKeys = sVboSerialToSliceKeys.find(vboSerial);
                        if (itKeys == sVboSerialToSliceKeys.end() || itKeys->second.empty())
                        {
                            continue;
                        }
                        covRanges.clear();
                        bool allSlicesClean = true;
                        for (std::uint64_t sk : itKeys->second)
                        {
                            const auto itSl = staticVboSliceCache.find(sk);
                            if (itSl == staticVboSliceCache.end())
                            {
                                continue;
                            }
                            const StaticVboSlice& sl = itSl->second;
                            if (sl.vboSerial != vboSerial || sl.vboEpoch != vboEpoch)
                            {
                                continue;
                            }
                            if (sl.arenaGeneration != sStaticArenaGeneration ||
                                !sl.localVerts.empty() ||
                                !sl.localIndices.empty())
                            {
                                allSlicesClean = false;
                                break;
                            }
                            covRanges.push_back(
                                firedodo_static_vbo_eviction::VertexRange{sl.vStart, sl.vEnd});
                        }
                        if (allSlicesClean && !covRanges.empty())
                        {
                            const bool fullCover =
                                firedodo_static_vbo_eviction::globalCoordinator().registerStaticVolumeVbo(
                                    vb,
                                    sg,
                                    vboSerial,
                                    vboEpoch,
                                    sStaticArenaGeneration,
                                    vb->getNumVerts(),
                                    covRanges.data(),
                                    covRanges.size(),
                                    frameNum);
                            if (fullCover && vb->getColdEvictPinReasonMask() == 0u)
                            {
                                firedodoNoteVboGpuArenaResident(vb, frameNum);
                            }
                        }
                    }
                }
            }
        }
        // Leak #2 fix: GPU-to-GPU StaticArena span compaction via CopyBufferRegion so cold-evicted
        // CPU VBOs never need CPU re-upload; falls back to canonical LLSpatialGroup rebuild on reset.
        auto runStaticArenaGpuCompactionOrFallback = [&](bool requestGpuShrinkOnFallback) noexcept -> bool {
            const U32 liveStaticVertsBeforeCompact =
                (sStaticArenaTotalVerts > sStaticArenaDeadVerts) ? (sStaticArenaTotalVerts - sStaticArenaDeadVerts) : 0u;
            const U32 liveStaticIdxBeforeCompact =
                (sStaticArenaTotalIndices > sStaticArenaDeadIndices) ? (sStaticArenaTotalIndices - sStaticArenaDeadIndices) : 0u;
            const std::uint64_t oldGen = sStaticArenaGeneration;
            std::uint64_t newGen = oldGen + 1u;
            if (newGen == 0u)
            {
                ++newGen;
            }

            std::vector<firedodo_static_vbo_eviction::StaticArenaLiveSliceInput> liveInputs;
            try
            {
                liveInputs.reserve(staticVboSliceCache.size());
                for (const auto& kv : staticVboSliceCache)
                {
                    const StaticVboSlice& sl = kv.second;
                    if (sl.arenaGeneration == oldGen &&
                        sl.arenaBaseVert >= 0 &&
                        sl.vCount >= 3u &&
                        sl.emittedIndexCount >= 3u)
                    {
                        liveInputs.push_back(firedodo_static_vbo_eviction::StaticArenaLiveSliceInput{
                            kv.first,
                            static_cast<std::uint32_t>(sl.arenaBaseVert),
                            sl.vCount,
                            sl.arenaFirstIdx,
                            sl.emittedIndexCount});
                    }
                }
            }
            catch (...)
            {
                liveInputs.clear();
            }

            bool gpuCompacted = false;
            firedodo_static_vbo_eviction::StaticArenaCompactPlan plan{};
            U64 gpuBytesFreed = 0u;
            if (!liveInputs.empty())
            {
                firedodoFlushRenderThread();
                auto& st = nativeCutoverState();
                std::lock_guard<std::mutex> stLock(st.mutex);
                if (st.directPresentDevice &&
                    st.directPresentQueue &&
                    st.directPresentFence &&
                    !st.directPresentSubmissionUnfenced &&
                    st.directPresentStaticVertexDefault &&
                    st.directPresentStaticIndexDefault &&
                    st.staticArenaGeneration == oldGen &&
                    st.staticArenaUploadedGen == oldGen &&
                    st.staticArenaDeltaVertices.empty() &&
                    st.staticArenaDeltaIndices.empty())
                {
                    plan = firedodo_static_vbo_eviction::buildStaticArenaCompactPlan(
                        liveInputs.data(),
                        liveInputs.size(),
                        st.staticArenaGpuUploadedVerts,
                        st.staticArenaGpuUploadedIndices,
                        static_cast<std::uint32_t>(sizeof(D3D12NativeSceneVertex)),
                        static_cast<std::uint32_t>(sizeof(U32)),
                        kMaxStaticArenaVerts,
                        kMaxStaticArenaIndices);
                    if (plan.valid && plan.compactedVerts > 0u && plan.compactedIndices > 0u)
                    {
                        bool queueReserved = false;
                        try
                        {
                            st.deferredReleaseQueue.reserve(st.deferredReleaseQueue.size() + 6u);
                            queueReserved = true;
                        }
                        catch (...)
                        {
                            queueReserved = false;
                        }
                        if (queueReserved)
                        {
                            ID3D12Resource* const oldVb = st.directPresentStaticVertexDefault;
                            ID3D12Resource* const oldIb = st.directPresentStaticIndexDefault;
                            const U32 oldVbCap = st.directPresentStaticVertexCapBytes;
                            const U32 oldIbCap = st.directPresentStaticIndexCapBytes;
                            auto& ngCompact = nextGenState();
                            const bool compactIntoReservedStatic =
                                ngCompact.reservedStaticVb.active() &&
                                ngCompact.reservedStaticIb.active() &&
                                oldVb == ngCompact.reservedStaticVb.resource() &&
                                oldIb == ngCompact.reservedStaticIb.resource();
                            const bool hasValidPosVbForCompact =
                                ngCompact.directPresentStaticPosVertexDefault != nullptr &&
                                ngCompact.directPresentStaticPosVertexCapBytes > 0u &&
                                (!compactIntoReservedStatic ||
                                 (ngCompact.reservedStaticPosVb.active() &&
                                  ngCompact.directPresentStaticPosVertexDefault == ngCompact.reservedStaticPosVb.resource()));

                            bool staticCompactHandled = false;
                            bool staticCompactSucceeded = false;
                            U32 finalNewVbCap = 0u;
                            U32 finalNewIbCap = 0u;

                            // Round 112 (Punkt 3A): Chunked in-place compaction on reserved tiled static arenas
                            // using a single bounded <= 32 MiB transient scratch buffer instead of allocating a
                            // full 1.5x committed copy-out/copy-back triple (0.4-1.5 GiB spike).
                            if (compactIntoReservedStatic &&
                                firedodo_d3d12_reserved_compact::reservedCompactChunkedEnabled() &&
                                st.directPresentFenceValue < UINT64_MAX - 2u)
                            {
                                constexpr U64 kStaticVertStrideU64 = static_cast<U64>(sizeof(D3D12NativeSceneVertex));
                                constexpr U64 kStaticIdxStrideU64 = static_cast<U64>(sizeof(U32));
                                constexpr U64 kStaticPosStrideU64 = 12ull;

                                bool spansWithinCap = true;
                                for (const auto& sp : plan.vertCopies)
                                {
                                    const U64 srcEnd = (static_cast<U64>(sp.srcElementOffset) + sp.elementCount) * kStaticVertStrideU64;
                                    const U64 dstEnd = (static_cast<U64>(sp.dstElementOffset) + sp.elementCount) * kStaticVertStrideU64;
                                    if (srcEnd > static_cast<U64>(oldVbCap) || dstEnd > static_cast<U64>(oldVbCap))
                                    {
                                        spansWithinCap = false;
                                        break;
                                    }
                                }
                                if (spansWithinCap)
                                {
                                    for (const auto& sp : plan.idxCopies)
                                    {
                                        const U64 srcEnd = (static_cast<U64>(sp.srcElementOffset) + sp.elementCount) * kStaticIdxStrideU64;
                                        const U64 dstEnd = (static_cast<U64>(sp.dstElementOffset) + sp.elementCount) * kStaticIdxStrideU64;
                                        if (srcEnd > static_cast<U64>(oldIbCap) || dstEnd > static_cast<U64>(oldIbCap))
                                        {
                                            spansWithinCap = false;
                                            break;
                                        }
                                    }
                                }

                                firedodo_d3d12_reserved_compact::ChunkedInPlacePlan vbChunkPlan{};
                                firedodo_d3d12_reserved_compact::ChunkedInPlacePlan ibChunkPlan{};
                                firedodo_d3d12_reserved_compact::ChunkedInPlacePlan posVbChunkPlan{};
                                bool canCompactPosVb = false;
                                if (spansWithinCap)
                                {
                                    vbChunkPlan = firedodo_d3d12_reserved_compact::buildChunkedInPlaceCopyPlan(
                                        plan.vertCopies.data(), plan.vertCopies.size(), kStaticVertStrideU64);
                                    ibChunkPlan = firedodo_d3d12_reserved_compact::buildChunkedInPlaceCopyPlan(
                                        plan.idxCopies.data(), plan.idxCopies.size(), kStaticIdxStrideU64);
                                    if (hasValidPosVbForCompact && !ngCompact.reservedStaticPosVbInCommon)
                                    {
                                        const U64 oldPosCap64 = ngCompact.directPresentStaticPosVertexCapBytes;
                                        bool posWithinCap = true;
                                        for (const auto& sp : plan.vertCopies)
                                        {
                                            const U64 srcEnd = (static_cast<U64>(sp.srcElementOffset) + sp.elementCount) * kStaticPosStrideU64;
                                            const U64 dstEnd = (static_cast<U64>(sp.dstElementOffset) + sp.elementCount) * kStaticPosStrideU64;
                                            if (srcEnd > oldPosCap64 || dstEnd > oldPosCap64)
                                            {
                                                posWithinCap = false;
                                                break;
                                            }
                                        }
                                        if (posWithinCap)
                                        {
                                            posVbChunkPlan = firedodo_d3d12_reserved_compact::buildChunkedInPlaceCopyPlan(
                                                plan.vertCopies.data(), plan.vertCopies.size(), kStaticPosStrideU64);
                                            canCompactPosVb = posVbChunkPlan.valid;
                                        }
                                    }
                                }

                                if (spansWithinCap && vbChunkPlan.valid && ibChunkPlan.valid)
                                {
                                    const firedodo_d3d12_reserved_compact::ChunkedInPlacePlan emptyPosPlan{};
                                    const U64 chunkScratchBytes =
                                        firedodo_d3d12_reserved_compact::computeChunkScratchBytes(
                                            vbChunkPlan, ibChunkPlan, canCompactPosVb ? posVbChunkPlan : emptyPosPlan);
                                    ID3D12Resource* chunkScratch = nullptr;
                                    ID3D12CommandAllocator* cmdAlloc = nullptr;
                                    ID3D12GraphicsCommandList* cmdList = nullptr;
                                    auto releaseChunkLocal = [&]() noexcept {
                                        if (cmdList) { cmdList->Release(); cmdList = nullptr; }
                                        if (cmdAlloc) { cmdAlloc->Release(); cmdAlloc = nullptr; }
                                        if (chunkScratch) { chunkScratch->Release(); chunkScratch = nullptr; }
                                    };
                                    bool scratchOk = true;
                                    if (chunkScratchBytes > 0u)
                                    {
                                        D3D12_HEAP_PROPERTIES hp{};
                                        hp.Type = D3D12_HEAP_TYPE_DEFAULT;
                                        hp.CreationNodeMask = 1u;
                                        hp.VisibleNodeMask = 1u;
                                        D3D12_RESOURCE_DESC rd{};
                                        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                                        rd.Width = chunkScratchBytes;
                                        rd.Height = 1u;
                                        rd.DepthOrArraySize = 1u;
                                        rd.MipLevels = 1u;
                                        rd.Format = DXGI_FORMAT_UNKNOWN;
                                        rd.SampleDesc.Count = 1u;
                                        rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                                        scratchOk = firedodo_d3d12_residency_guard::createCommittedBufferWithResidencyGuard(
                                            st.directPresentDevice,
                                            hp,
                                            rd,
                                            D3D12_RESOURCE_STATE_COMMON,
                                            true /* allowOverbudgetFallback */,
                                            &chunkScratch);
                                        if (scratchOk && chunkScratch)
                                        {
                                            (void)chunkScratch->SetName(L"Firedodo_StaticCompactChunkScratch32M");
                                        }
                                    }
                                    if (scratchOk &&
                                        SUCCEEDED(st.directPresentDevice->CreateCommandAllocator(
                                            D3D12_COMMAND_LIST_TYPE_DIRECT,
                                            __uuidof(ID3D12CommandAllocator),
                                            reinterpret_cast<void**>(&cmdAlloc))) && cmdAlloc &&
                                        SUCCEEDED(st.directPresentDevice->CreateCommandList(
                                            0u, D3D12_COMMAND_LIST_TYPE_DIRECT, cmdAlloc, nullptr,
                                            __uuidof(ID3D12GraphicsCommandList),
                                            reinterpret_cast<void**>(&cmdList))) && cmdList)
                                    {
                                        (void)cmdAlloc->SetName(L"Firedodo_StaticCompactChunkCmdAlloc");
                                        (void)cmdList->SetName(L"Firedodo_StaticCompactChunkCmdList");
                                        constexpr D3D12_RESOURCE_STATES kStaticVbSteadyState =
                                            D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER |
                                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                                        constexpr D3D12_RESOURCE_STATES kStaticIbSteadyState =
                                            D3D12_RESOURCE_STATE_INDEX_BUFFER |
                                            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                                        U64 totalCopiedBytes = 0u;
                                        D3D12_RESOURCE_STATES scratchState = D3D12_RESOURCE_STATE_COMMON;
                                        firedodo_d3d12_reserved_compact::recordChunkedInPlaceCompaction(
                                            cmdList,
                                            oldVb,
                                            kStaticVbSteadyState,
                                            chunkScratch,
                                            scratchState,
                                            vbChunkPlan,
                                            totalCopiedBytes);
                                        firedodo_d3d12_reserved_compact::recordChunkedInPlaceCompaction(
                                            cmdList,
                                            oldIb,
                                            kStaticIbSteadyState,
                                            chunkScratch,
                                            scratchState,
                                            ibChunkPlan,
                                            totalCopiedBytes);
                                        if (canCompactPosVb)
                                        {
                                            firedodo_d3d12_reserved_compact::recordChunkedInPlaceCompaction(
                                                cmdList,
                                                ngCompact.directPresentStaticPosVertexDefault,
                                                kStaticVbSteadyState,
                                                chunkScratch,
                                                scratchState,
                                                posVbChunkPlan,
                                                totalCopiedBytes);
                                        }
                                        if (SUCCEEDED(cmdList->Close()))
                                        {
                                            staticCompactHandled = true;
                                            ID3D12CommandList* lists[1] = {cmdList};
                                            st.directPresentQueue->ExecuteCommandLists(1u, lists);
                                            const U64 retireFence = ++st.directPresentFenceValue;
                                            if (FAILED(st.directPresentQueue->Signal(st.directPresentFence, retireFence)))
                                            {
                                                st.directPresentSubmissionUnfenced = true;
                                                st.deferredReleaseQueue.push_back({cmdList, retireFence, 0u});
                                                st.deferredReleaseQueue.push_back({cmdAlloc, retireFence, 0u});
                                                if (chunkScratch)
                                                {
                                                    st.deferredReleaseQueue.push_back({chunkScratch, retireFence, chunkScratchBytes});
                                                }
                                                cmdList = nullptr;
                                                cmdAlloc = nullptr;
                                                chunkScratch = nullptr;
                                            }
                                            else
                                            {
                                                // Never recycle reserved-arena compaction scratch into BufferFactory spares.
                                                U64 retiredExtra = 2u;
                                                if (chunkScratch)
                                                {
                                                    st.deferredReleaseQueue.push_back({chunkScratch, retireFence, chunkScratchBytes});
                                                    ++retiredExtra;
                                                }
                                                st.deferredReleaseQueue.push_back({cmdList, retireFence, 0u});
                                                st.deferredReleaseQueue.push_back({cmdAlloc, retireFence, 0u});
                                                cmdList = nullptr;
                                                cmdAlloc = nullptr;
                                                chunkScratch = nullptr;

                                                std::vector<std::pair<ID3D12Heap*, U64>> unmappedHeaps;
                                                auto collectHeap = [&](ID3D12Heap* h, U64 b) noexcept {
                                                    try { unmappedHeaps.push_back({h, b}); } catch (...) { if (h) h->Release(); }
                                                };
                                                const U64 compactedVbBytes = static_cast<U64>(plan.compactedVerts) * kStaticVertStrideU64;
                                                const U64 compactedIbBytes = static_cast<U64>(plan.compactedIndices) * kStaticIdxStrideU64;
                                                const U64 compactedPosBytes = static_cast<U64>(plan.compactedVerts) * kStaticPosStrideU64;
                                                const U64 trimVbKeep = firedodo_d3d12_reserved_compact::computeReservedTrimKeepBytes(
                                                    compactedVbBytes,
                                                    firedodo_d3d12_reserved_compact::kReservedTrimVbHeadroomBytes,
                                                    static_cast<U64>(kMaxStaticArenaVerts) * kStaticVertStrideU64);
                                                const U64 trimIbKeep = firedodo_d3d12_reserved_compact::computeReservedTrimKeepBytes(
                                                    compactedIbBytes,
                                                    firedodo_d3d12_reserved_compact::kReservedTrimIbHeadroomBytes,
                                                    static_cast<U64>(kMaxStaticArenaIndices) * kStaticIdxStrideU64);
                                                (void)ngCompact.reservedStaticVb.trimTailHeaps(st.directPresentQueue, trimVbKeep, collectHeap);
                                                (void)ngCompact.reservedStaticIb.trimTailHeaps(st.directPresentQueue, trimIbKeep, collectHeap);
                                                if (ngCompact.reservedStaticPosVb.active())
                                                {
                                                    if (canCompactPosVb)
                                                    {
                                                        const U64 trimPosKeep = firedodo_d3d12_reserved_compact::computeReservedTrimKeepBytes(
                                                            compactedPosBytes,
                                                            firedodo_d3d12_reserved_compact::kReservedTrimPosVbHeadroomBytes,
                                                            static_cast<U64>(kMaxStaticArenaVerts) * kStaticPosStrideU64);
                                                        (void)ngCompact.reservedStaticPosVb.trimTailHeaps(st.directPresentQueue, trimPosKeep, collectHeap);
                                                        ngCompact.directPresentStaticPosVertexCapBytes =
                                                            static_cast<U32>(ngCompact.reservedStaticPosVb.committedBytes());
                                                    }
                                                    else
                                                    {
                                                        ngCompact.directPresentStaticPosVertexCapBytes = 0u;
                                                    }
                                                }
                                                if (!unmappedHeaps.empty())
                                                {
                                                    U64 trimWaitFence = retireFence;
                                                    const U64 trimFence = ++st.directPresentFenceValue;
                                                    if (SUCCEEDED(st.directPresentQueue->Signal(st.directPresentFence, trimFence)))
                                                    {
                                                        trimWaitFence = trimFence;
                                                    }
                                                    for (const auto& [h, b] : unmappedHeaps)
                                                    {
                                                        try
                                                        {
                                                            st.deferredReleaseQueue.push_back({h, trimWaitFence, b});
                                                            ++retiredExtra;
                                                        }
                                                        catch (...)
                                                        {
                                                            if (h) h->Release();
                                                        }
                                                    }
                                                }
                                                sFas19Telemetry.deferredFenceRetirementsQueuedTotal.fetch_add(
                                                    retiredExtra, std::memory_order_relaxed);
                                                finalNewVbCap = static_cast<U32>(ngCompact.reservedStaticVb.committedBytes());
                                                finalNewIbCap = static_cast<U32>(ngCompact.reservedStaticIb.committedBytes());
                                                st.directPresentStaticVertexCapBytes = finalNewVbCap;
                                                st.directPresentStaticIndexCapBytes = finalNewIbCap;
                                                firedodo_d3d12_reserved_arena::noteStaticCompactionInPlaceOp();
                                                firedodo_d3d12_reserved_compact::sReservedCompactTelemetry.chunkedRuns.fetch_add(
                                                    1u, std::memory_order_relaxed);
                                                firedodo_d3d12_reserved_compact::sReservedCompactTelemetry.staticChunkedRuns.fetch_add(
                                                    1u, std::memory_order_relaxed);
                                                firedodo_d3d12_reserved_compact::sReservedCompactTelemetry.chunkedBatchesTotal.fetch_add(
                                                    static_cast<U64>(
                                                        vbChunkPlan.batches.size() +
                                                        ibChunkPlan.batches.size() +
                                                        (canCompactPosVb ? posVbChunkPlan.batches.size() : 0u)),
                                                    std::memory_order_relaxed);
                                                firedodo_d3d12_reserved_compact::sReservedCompactTelemetry.skippedUnmovedBytesTotal.fetch_add(
                                                    vbChunkPlan.skippedUnmovedBytes +
                                                    ibChunkPlan.skippedUnmovedBytes +
                                                    (canCompactPosVb ? posVbChunkPlan.skippedUnmovedBytes : 0u),
                                                    std::memory_order_relaxed);
                                                firedodo_d3d12_reserved_compact::sReservedCompactTelemetry.movedBytesTotal.fetch_add(
                                                    vbChunkPlan.movedBytes +
                                                    ibChunkPlan.movedBytes +
                                                    (canCompactPosVb ? posVbChunkPlan.movedBytes : 0u),
                                                    std::memory_order_relaxed);
                                                firedodo_d3d12_reserved_compact::sReservedCompactTelemetry.scratchBytesAllocatedTotal.fetch_add(
                                                    chunkScratchBytes, std::memory_order_relaxed);
                                                staticCompactSucceeded = true;
                                            }
                                        }
                                    }
                                    releaseChunkLocal();
                                }
                            }

                            if (!staticCompactHandled)
                            {
                                firedodo_static_vbo_eviction::StaticArenaGpuCompactDeviceContext dCtx{};
                                dCtx.device = st.directPresentDevice;
                                dCtx.queue = st.directPresentQueue;
                                dCtx.fence = st.directPresentFence;
                                dCtx.ioFenceValue = &st.directPresentFenceValue;
                                dCtx.oldVb = oldVb;
                                dCtx.oldVbCapBytes = oldVbCap;
                                dCtx.oldIb = oldIb;
                                dCtx.oldIbCapBytes = oldIbCap;
                                dCtx.vertexStrideBytes = static_cast<std::uint32_t>(sizeof(D3D12NativeSceneVertex));
                                dCtx.indexStrideBytes = static_cast<std::uint32_t>(sizeof(U32));
                                dCtx.copyBackInPlace = compactIntoReservedStatic;
                                if (hasValidPosVbForCompact)
                                {
                                    dCtx.oldPosVb = ngCompact.directPresentStaticPosVertexDefault;
                                    dCtx.oldPosVbCapBytes = ngCompact.directPresentStaticPosVertexCapBytes;
                                    dCtx.posVertexStrideBytes = 12u;
                                }
                                const auto gpuRes =
                                    firedodo_static_vbo_eviction::executeStaticArenaGpuCompaction(dCtx, plan);
                                if (gpuRes.submissionUnfenced)
                                {
                                    st.directPresentSubmissionUnfenced = true;
                                    if (gpuRes.transientCmdList) st.deferredReleaseQueue.push_back({gpuRes.transientCmdList, gpuRes.retireFenceValue, 0u});
                                    if (gpuRes.transientCmdAlloc) st.deferredReleaseQueue.push_back({gpuRes.transientCmdAlloc, gpuRes.retireFenceValue, 0u});
                                    if (gpuRes.newVb) st.deferredReleaseQueue.push_back({gpuRes.newVb, gpuRes.retireFenceValue, gpuRes.newVbCapBytes});
                                    if (gpuRes.newIb) st.deferredReleaseQueue.push_back({gpuRes.newIb, gpuRes.retireFenceValue, gpuRes.newIbCapBytes});
                                    if (gpuRes.newPosVb) st.deferredReleaseQueue.push_back({gpuRes.newPosVb, gpuRes.retireFenceValue, gpuRes.newPosVbCapBytes});
                                }
                                else if (gpuRes.succeeded)
                                {
                                    finalNewVbCap = gpuRes.newVbCapBytes;
                                    finalNewIbCap = gpuRes.newIbCapBytes;
                                    if (compactIntoReservedStatic)
                                    {
                                        // Round 57/58 + Round 112 (Punkt 3B): keep reserved tiled static VB/IB/PosVB in place,
                                        // release temporary copy-out scratch directly (never hoard into BufferFactory spares),
                                        // and immediately unmap + defer-release unused tail heaps.
                                        st.deferredReleaseQueue.push_back({gpuRes.newVb, gpuRes.retireFenceValue, gpuRes.newVbCapBytes});
                                        st.deferredReleaseQueue.push_back({gpuRes.newIb, gpuRes.retireFenceValue, gpuRes.newIbCapBytes});
                                        if (gpuRes.newPosVb)
                                        {
                                            st.deferredReleaseQueue.push_back({gpuRes.newPosVb, gpuRes.retireFenceValue, gpuRes.newPosVbCapBytes});
                                        }
                                        st.deferredReleaseQueue.push_back({gpuRes.transientCmdList, gpuRes.retireFenceValue, 0u});
                                        st.deferredReleaseQueue.push_back({gpuRes.transientCmdAlloc, gpuRes.retireFenceValue, 0u});
                                        U64 retiredExtra = gpuRes.newPosVb ? 5u : 4u;
                                        std::vector<std::pair<ID3D12Heap*, U64>> unmappedHeaps;
                                        auto collectHeap = [&](ID3D12Heap* h, U64 b) noexcept {
                                            try { unmappedHeaps.push_back({h, b}); } catch (...) { if (h) h->Release(); }
                                        };
                                        const U64 compactedVbBytes = static_cast<U64>(plan.compactedVerts) * sizeof(D3D12NativeSceneVertex);
                                        const U64 compactedIbBytes = static_cast<U64>(plan.compactedIndices) * sizeof(U32);
                                        const U64 compactedPosBytes = static_cast<U64>(plan.compactedVerts) * 12ull;
                                        const U64 trimVbKeep = firedodo_d3d12_reserved_compact::computeReservedTrimKeepBytes(
                                            compactedVbBytes,
                                            firedodo_d3d12_reserved_compact::kReservedTrimVbHeadroomBytes,
                                            static_cast<U64>(kMaxStaticArenaVerts) * sizeof(D3D12NativeSceneVertex));
                                        const U64 trimIbKeep = firedodo_d3d12_reserved_compact::computeReservedTrimKeepBytes(
                                            compactedIbBytes,
                                            firedodo_d3d12_reserved_compact::kReservedTrimIbHeadroomBytes,
                                            static_cast<U64>(kMaxStaticArenaIndices) * sizeof(U32));
                                        (void)ngCompact.reservedStaticVb.trimTailHeaps(st.directPresentQueue, trimVbKeep, collectHeap);
                                        (void)ngCompact.reservedStaticIb.trimTailHeaps(st.directPresentQueue, trimIbKeep, collectHeap);
                                        if (ngCompact.reservedStaticPosVb.active())
                                        {
                                            if (gpuRes.newPosVb)
                                            {
                                                const U64 trimPosKeep = firedodo_d3d12_reserved_compact::computeReservedTrimKeepBytes(
                                                    compactedPosBytes,
                                                    firedodo_d3d12_reserved_compact::kReservedTrimPosVbHeadroomBytes,
                                                    static_cast<U64>(kMaxStaticArenaVerts) * 12ull);
                                                (void)ngCompact.reservedStaticPosVb.trimTailHeaps(st.directPresentQueue, trimPosKeep, collectHeap);
                                                ngCompact.directPresentStaticPosVertexCapBytes = static_cast<U32>(ngCompact.reservedStaticPosVb.committedBytes());
                                            }
                                            else
                                            {
                                                ngCompact.directPresentStaticPosVertexCapBytes = 0u;
                                            }
                                        }
                                        if (!unmappedHeaps.empty())
                                        {
                                            U64 trimWaitFence = gpuRes.retireFenceValue;
                                            const U64 trimFence = ++st.directPresentFenceValue;
                                            if (SUCCEEDED(st.directPresentQueue->Signal(st.directPresentFence, trimFence)))
                                            {
                                                trimWaitFence = trimFence;
                                            }
                                            for (const auto& [h, b] : unmappedHeaps)
                                            {
                                                try
                                                {
                                                    st.deferredReleaseQueue.push_back({h, trimWaitFence, b});
                                                    ++retiredExtra;
                                                }
                                                catch (...)
                                                {
                                                    if (h) h->Release();
                                                }
                                            }
                                        }
                                        sFas19Telemetry.deferredFenceRetirementsQueuedTotal.fetch_add(retiredExtra, std::memory_order_relaxed);
                                        finalNewVbCap = static_cast<U32>(ngCompact.reservedStaticVb.committedBytes());
                                        finalNewIbCap = static_cast<U32>(ngCompact.reservedStaticIb.committedBytes());
                                        st.directPresentStaticVertexCapBytes = finalNewVbCap;
                                        st.directPresentStaticIndexCapBytes = finalNewIbCap;
                                        firedodo_d3d12_reserved_arena::noteStaticCompactionInPlaceOp();
                                    }
                                    else
                                    {
                                        // Round 39: the old buffers become buffer factory spares.
                                        st.deferredReleaseQueue.push_back(arenaBufferRetireEntry(oldVb, gpuRes.retireFenceValue, oldVbCap));
                                        st.deferredReleaseQueue.push_back(arenaBufferRetireEntry(oldIb, gpuRes.retireFenceValue, oldIbCap));
                                        U64 retiredExtra = 4u;
                                        if (ngCompact.directPresentStaticPosVertexDefault)
                                        {
                                            st.deferredReleaseQueue.push_back({ngCompact.directPresentStaticPosVertexDefault, gpuRes.retireFenceValue, ngCompact.directPresentStaticPosVertexCapBytes});
                                            ++retiredExtra;
                                        }
                                        st.deferredReleaseQueue.push_back({gpuRes.transientCmdList, gpuRes.retireFenceValue, 0u});
                                        st.deferredReleaseQueue.push_back({gpuRes.transientCmdAlloc, gpuRes.retireFenceValue, 0u});
                                        sFas19Telemetry.deferredFenceRetirementsQueuedTotal.fetch_add(retiredExtra, std::memory_order_relaxed);
                                        st.directPresentStaticVertexDefault = gpuRes.newVb;
                                        st.directPresentStaticVertexCapBytes = gpuRes.newVbCapBytes;
                                        st.directPresentStaticIndexDefault = gpuRes.newIb;
                                        st.directPresentStaticIndexCapBytes = gpuRes.newIbCapBytes;
                                        ngCompact.directPresentStaticPosVertexDefault = gpuRes.newPosVb;
                                        ngCompact.directPresentStaticPosVertexCapBytes = gpuRes.newPosVbCapBytes;
                                    }
                                    st.staticArenaForceShrinkOrReset = false;
                                    (void)firedodoConsumeStaticArenaGpuShrinkRequest(nullptr, nullptr);
                                    staticCompactSucceeded = true;
                                }
                            }

                            if (staticCompactSucceeded)
                            {
                                st.staticArenaGeneration = newGen;
                                st.staticArenaUploadedGen = newGen;
                                st.staticArenaTotalVerts = plan.compactedVerts;
                                st.staticArenaTotalIndices = plan.compactedIndices;
                                st.staticArenaGpuUploadedVerts = plan.compactedVerts;
                                st.staticArenaGpuUploadedIndices = plan.compactedIndices;
                                st.staticArenaContentRevision =
                                    firedodo_dxr_static::nextContentRevision(st.staticArenaContentRevision, true);
                                st.staticArenaDeltaVertices.clear();
                                st.staticArenaDeltaIndices.clear();
                                st.staticArenaForceShrinkOrReset = false;
                                (void)firedodoConsumeStaticArenaGpuShrinkRequest(nullptr, nullptr);
                                firedodoPublishDirectNativeStaticArenaCopySpans(
                                    newGen, true, 0u, nullptr, 0u, 0u, nullptr, 0u);
                                const U64 oldCap = static_cast<U64>(oldVbCap) + static_cast<U64>(oldIbCap);
                                const U64 newCap = static_cast<U64>(finalNewVbCap) + static_cast<U64>(finalNewIbCap);
                                if (oldCap > newCap)
                                {
                                    gpuBytesFreed = oldCap - newCap;
                                    sFas19Telemetry.staticArenaGpuShrinksTotal.fetch_add(1u, std::memory_order_relaxed);
                                    sFas19Telemetry.staticArenaGpuBytesFreedTotal.fetch_add(gpuBytesFreed, std::memory_order_relaxed);
                                }
                                sFas19Telemetry.staticArenaGpuCapBytesLastFrame.store(newCap, std::memory_order_relaxed);
                                gpuCompacted = true;
                            }
                        }
                    }
                }
            }

            if (gpuCompacted)
            {
                // Paket D1 (ARCH C3): capture pre-compaction -> post-compaction spans so
                // sRetainedSpatialGroupCache and sStep2bFastReplayCache can be remapped in-place
                // to newGen instead of wiping all retained spatial groups on compaction.
                static thread_local std::unordered_map<
                    std::uint64_t, firedodo_d3d12_arena_indirection::StaticSliceRemapSpan>
                    sCompactionRemapMap;
                sCompactionRemapMap.clear();
                sCompactionRemapMap.reserve(plan.sliceRemaps.size());

                // The ray tracing caches follow the same moves instead of building every BLAS again.
                std::shared_ptr<firedodo_dxr_static::ArenaMoves> dxrArenaMoves;
                try
                {
                    dxrArenaMoves = std::make_shared<firedodo_dxr_static::ArenaMoves>(
                        oldGen, newGen, plan.sliceRemaps.size());
                }
                catch (...)
                {
                    dxrArenaMoves.reset();
                }

                for (const auto& remap : plan.sliceRemaps)
                {
                    auto itSl = staticVboSliceCache.find(remap.sliceKey);
                    if (itSl != staticVboSliceCache.end())
                    {
                        const S32 prevBaseVert = itSl->second.arenaBaseVert;
                        const U32 prevFirstIdx = itSl->second.arenaFirstIdx;
                        const U32 prevIdxCount = itSl->second.emittedIndexCount;
                        const U64 prevDxrRangeRevision = itSl->second.dxrRangeRevision;
                        itSl->second.arenaBaseVert = static_cast<S32>(remap.newBaseVert);
                        itSl->second.arenaFirstIdx = remap.newFirstIdx;
                        itSl->second.arenaShadowFirstIdx = 0u;
                        itSl->second.arenaShadowIdxCount = 0u;
                        itSl->second.arenaGeneration = newGen;
                        sDxrRangeRevision = firedodo_dxr_static::nextContentRevision(sDxrRangeRevision, true);
                        itSl->second.dxrRangeRevision = sDxrRangeRevision;
                        sCompactionRemapMap.emplace(
                            remap.sliceKey,
                            firedodo_d3d12_arena_indirection::StaticSliceRemapSpan{
                                prevBaseVert,
                                prevFirstIdx,
                                prevIdxCount,
                                static_cast<S32>(remap.newBaseVert),
                                remap.newFirstIdx,
                                sDxrRangeRevision});
                        if (dxrArenaMoves)
                        {
                            dxrArenaMoves->add(
                                prevDxrRangeRevision,
                                firedodo_dxr_static::ArenaMove{
                                    prevBaseVert,
                                    prevFirstIdx,
                                    prevIdxCount,
                                    static_cast<S32>(remap.newBaseVert),
                                    remap.newFirstIdx,
                                    sDxrRangeRevision});
                        }
                    }
                }
                firedodo_dxr_static::arenaMoveJournal().publish(std::move(dxrArenaMoves));
                sStaticArenaTotalVerts = plan.compactedVerts;
                sStaticArenaTotalIndices = plan.compactedIndices;
                sStaticArenaDeadVerts = 0u;
                sStaticArenaDeadIndices = 0u;
                sStaticArenaRetiredVertSpans.clear();
                sStaticArenaRetiredIdxSpans.clear();
                if (++sStaticArenaRetireSerial == 0u)
                {
                    ++sStaticArenaRetireSerial;
                }
                const U64 postCompactRetiredSig = firedodo_step2a_cache::makeStaticArenaRetiredSig(
                    sStaticArenaDeadVerts,
                    sStaticArenaDeadIndices,
                    sStaticArenaRetiredVertSpans.size(),
                    sStaticArenaRetiredIdxSpans.size());
                sPendingStaticArenaCompaction = false;
                sStaticArenaGeneration = newGen;
                clearMultiLodCachesAndRegistry();
                std::uint64_t retainedRemapped = 0u;
                std::uint64_t retainedPruned = 0u;
                {
                    std::lock_guard<std::mutex> rgLock(sRetainedSpatialGroupMutex);
                    for (auto itRg = sRetainedSpatialGroupCache.begin(); itRg != sRetainedSpatialGroupCache.end();)
                    {
                        RetainedSpatialGroupCacheEntry& entry = itRg->second;
                        bool entryOk = (entry.arenaGeneration == oldGen) && !sCompactionRemapMap.empty();
                        if (entryOk)
                        {
                            for (RetainedSpatialGroupTemplateDraw& td : entry.templateDraws)
                            {
                                if (!td.drawTemplate.useStaticArena)
                                {
                                    continue;
                                }
                                const auto itRm = (td.sliceCacheKey != 0u)
                                    ? sCompactionRemapMap.find(td.sliceCacheKey)
                                    : sCompactionRemapMap.end();
                                if (itRm == sCompactionRemapMap.end() ||
                                    !firedodo_d3d12_arena_indirection::remapStaticDrawSpan(
                                        itRm->second,
                                        td.drawTemplate.baseVertex,
                                        td.drawTemplate.firstIndex,
                                        td.drawTemplate.indexCount,
                                        td.drawTemplate.shadowFirstIndex,
                                        td.drawTemplate.shadowIndexCount,
                                        td.drawTemplate.dxrSliceRevision))
                                {
                                    entryOk = false;
                                    break;
                                }
                            }
                        }
                        if (entryOk)
                        {
                            entry.arenaGeneration = newGen;
                            entry.epochSnap.arenaGeneration = newGen;
                            entry.validatedStaticArenaRetireSerial = sStaticArenaRetireSerial;
                            entry.validatedStaticArenaRetiredSig = postCompactRetiredSig;
                            auto itSide = sRetainedGroupTexMatCache.find(itRg->first);
                            if (itSide != sRetainedGroupTexMatCache.end())
                            {
                                itSide->second.arenaGeneration = newGen;
                            }
                            ++retainedRemapped;
                            ++itRg;
                        }
                        else
                        {
                            sRetainedGroupTexMatCache.erase(itRg->first);
                            itRg = sRetainedSpatialGroupCache.erase(itRg);
                            ++retainedPruned;
                        }
                    }
                    sRetainedSceneDiag.retainedGroupCacheEntries.store(
                        static_cast<std::uint32_t>(sRetainedSpatialGroupCache.size()),
                        std::memory_order_relaxed);
                }
                clearAllDrawInfoCacheShards();
                std::uint64_t step2bRemapped = 0u;
                std::uint64_t step2bPruned = 0u;
                for (auto itS2b = sStep2bFastReplayCache.begin(); itS2b != sStep2bFastReplayCache.end();)
                {
                    Step2bFastReplayCacheEntry& fe = itS2b->second;
                    bool feOk = (fe.arenaGeneration == oldGen) && !sCompactionRemapMap.empty() && !fe.slices.empty();
                    if (feOk)
                    {
                        for (Step2bCachedReplaySlice& sl : fe.slices)
                        {
                            const auto itRm = (sl.sliceKey != 0u)
                                ? sCompactionRemapMap.find(sl.sliceKey)
                                : sCompactionRemapMap.end();
                            if (itRm == sCompactionRemapMap.end() ||
                                !firedodo_d3d12_arena_indirection::remapStaticSliceOwnership(
                                    itRm->second, sl.arenaBaseVert, sl.arenaFirstIdx))
                            {
                                feOk = false;
                                break;
                            }
                        }
                    }
                    if (feOk)
                    {
                        for (Step2bCachedReplayDraw& cd : fe.draws)
                        {
                            if (!cd.drawTemplate.useStaticArena)
                            {
                                continue;
                            }
                            const auto itRm = (cd.sliceCacheKey != 0u)
                                ? sCompactionRemapMap.find(cd.sliceCacheKey)
                                : sCompactionRemapMap.end();
                            if (itRm == sCompactionRemapMap.end() ||
                                !firedodo_d3d12_arena_indirection::remapStaticDrawSpan(
                                    itRm->second,
                                    cd.drawTemplate.baseVertex,
                                    cd.drawTemplate.firstIndex,
                                    cd.drawTemplate.indexCount,
                                    cd.drawTemplate.shadowFirstIndex,
                                    cd.drawTemplate.shadowIndexCount,
                                    cd.drawTemplate.dxrSliceRevision))
                            {
                                feOk = false;
                                break;
                            }
                        }
                    }
                    if (feOk)
                    {
                        fe.arenaGeneration = newGen;
                        ++step2bRemapped;
                        ++itS2b;
                    }
                    else
                    {
                        itS2b = sStep2bFastReplayCache.erase(itS2b);
                        ++step2bPruned;
                    }
                }
                if (sStep2bFastReplayCache.empty())
                {
                    firedodoStep2bFastReplayClearReverseIndex();
                }
                else if (step2bPruned > 0u)
                {
                    firedodoStep2bFastReplayRebuildReverseIndex(sStep2bFastReplayCache);
                }
                firedodo_d3d12_arena_indirection::noteStaticCompactionRemap(
                    retainedRemapped, retainedPruned, step2bRemapped, step2bPruned);
                (void)firedodo_static_vbo_eviction::globalCoordinator().noteArenaGenerationCompacted(oldGen, newGen);
                firedodo_static_vbo_eviction::noteGpuCompactionStats(
                    true, plan.vertCopies.size(), plan.idxCopies.size(), gpuBytesFreed);
                sFas18Telemetry.staticArenaCompactionsTotal.fetch_add(1u, std::memory_order_relaxed);
                sLastArenaCompactFrame = frameNum;
                return true;
            }

            // Safe fallback (e.g. empty arena or device-loss): reset arena generation and
            // canonically rebuild any cold-evicted VBOs from LLVolumeFace instead of zero-filling.
            sStaticArenaTotalVerts = 0u;
            sStaticArenaTotalIndices = 0u;
            sStaticArenaDeadVerts = 0u;
            sStaticArenaDeadIndices = 0u;
            sStaticArenaRetiredVertSpans.clear();
            sStaticArenaRetiredIdxSpans.clear();
            if (++sStaticArenaRetireSerial == 0u)
            {
                ++sStaticArenaRetireSerial;
            }
            sPendingStaticArenaCompaction = false;
            sStaticArenaGeneration = newGen;
            clearMultiLodCachesAndRegistry();
            {
                std::lock_guard<std::mutex> rgLock(sRetainedSpatialGroupMutex);
                sRetainedSpatialGroupCache.clear();
                sRetainedGroupTexMatCache.clear();
                sRetainedSceneDiag.retainedGroupCacheEntries.store(0u, std::memory_order_relaxed);
            }
            clearAllDrawInfoCacheShards();
            sStep2bFastReplayCache.clear();
            firedodoStep2bFastReplayClearReverseIndex();
            (void)firedodo_static_vbo_eviction::globalCoordinator().requestCanonicalRebuildAllColdEvictedForDeviceLoss();
            firedodo_static_vbo_eviction::noteGpuCompactionStats(false, 0u, 0u, 0u);
            if (requestGpuShrinkOnFallback)
            {
                firedodoRequestStaticArenaGpuShrink(liveStaticVertsBeforeCompact, liveStaticIdxBeforeCompact);
            }
            sFas18Telemetry.staticArenaCompactionsTotal.fetch_add(1u, std::memory_order_relaxed);
            sLastArenaCompactFrame = frameNum;
            return false;
        };
        const bool nonOomStaticCompactDue =
            !isCameraMovingForBudget &&
            ((sStaticArenaDeadVerts > 4000000u &&
              static_cast<U64>(sStaticArenaDeadVerts) * 2u >= static_cast<U64>(sStaticArenaTotalVerts)) ||
             (sStaticArenaDeadIndices > 16000000u &&
              static_cast<U64>(sStaticArenaDeadIndices) * 2u >= static_cast<U64>(sStaticArenaTotalIndices)) ||
             ((sStaticArenaTotalVerts > kStaticArenaHighWaterVerts ||
               sStaticArenaTotalIndices > kStaticArenaHighWaterIndices) &&
              (sStaticArenaDeadVerts >= kStaticArenaCompactMinDeadVerts ||
               sStaticArenaDeadIndices >= kStaticArenaCompactMinDeadIndices)));
        if (sPendingStaticArenaCompaction || nonOomStaticCompactDue)
        {
            const bool wasHardStaticOom = sPendingStaticArenaCompaction;
            const U32 staticBeforeVerts = sStaticArenaTotalVerts;
            const U32 staticBeforeDead = sStaticArenaDeadVerts;
            const auto tStaticCompactStart = std::chrono::steady_clock::now();
            const bool staticGpuCompacted = runStaticArenaGpuCompactionOrFallback(true);
            const double staticCompactMs =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tStaticCompactStart).count();
            if (!gHeadlessClient && staticCompactMs >= 5.0)
            {
                LL_WARNS("Firedodo")
                    << "[D3D12StaticArenaCompact] frame=" << frameNum
                    << " oom=" << (wasHardStaticOom ? 1 : 0)
                    << " gpu=" << (staticGpuCompacted ? 1 : 0)
                    << " verts=" << staticBeforeVerts << "(dead=" << staticBeforeDead << ")->" << sStaticArenaTotalVerts
                    << " ms=" << staticCompactMs
                    << LL_ENDL;
            }
            sLastStaticGpuShrinkReqFrame = frameNum;
            sStaticGpuSlackFrames = 0u;
            sLastStaticShrinkAttemptedCapBytes = 0u;
            sLastStaticShrinkAttemptedLiveBytes = 0u;
        }
        trimTrailingFreeRiggedArenaSpansImpl(
            sRiggedBindFreeVertSpans,
            sRiggedBindArenaTotalVerts,
            sRiggedBindArenaDeadVerts,
            frameNum);
        trimTrailingFreeRiggedArenaSpansImpl(
            sRiggedBindFreeIdxSpans,
            sRiggedBindArenaTotalIndices,
            sRiggedBindArenaDeadIndices,
            frameNum);
        trimTrailingFreeRiggedArenaSpansImpl(
            sSkinnedOutputFreeSpans,
            sSkinnedOutputArenaTotalVerts,
            sSkinnedOutputArenaDeadVerts,
            frameNum);
        const U32 effBindVertCap = riggedArenaEffectiveVertCap();
        const U32 effBindIdxCap = riggedArenaEffectiveIndexCap();
        const U32 effSkinnedCap = riggedArenaEffectiveSkinnedCap();
        bool hardBindRequest = false;
        bool hardBindRequestForSelf = false; // Round 26: D3D12RiggedArenaCompact self=
        bool hardSkinnedRequest = false;
        const U64 framesSinceCompact = frameNum - sLastRiggedArenaCompactFrame;
        if (sPendingRiggedBindArenaCompaction && framesSinceCompact >= 30u)
        {
            // Eviction and the retirement fence delay can satisfy a previously failed
            // allocation during cooldown. Recheck both total space and the largest hole.
            // Round 38: limit = the end of the spans the demand may use (riggedBindSpanLimit: the
            // whole arena when the own avatar asked, below its reserve for others).
            const auto stillShort = [&](const auto& spans, U32 total, U32 dead, U32 limit, const auto& demand) {
                const U32 live = total - std::min(total, dead);
                const U32 freeAfterRepack = limit - std::min(limit, live);
                return demand.totalAvail > 0u && demand.totalAvail <= freeAfterRepack &&
                    computeArenaAvail(spans, total, limit, frameNum).shortOf(demand);
            };
            const bool bindVertsShort = stillShort(sRiggedBindFreeVertSpans, sRiggedBindArenaTotalVerts,
                sRiggedBindArenaDeadVerts,
                riggedBindSpanLimit(effBindVertCap, kSelfRiggedBindReserveVerts, sSelfRiggedBindDemand),
                sBindVertDemand);
            const bool bindIndicesShort = stillShort(sRiggedBindFreeIdxSpans, sRiggedBindArenaTotalIndices,
                sRiggedBindArenaDeadIndices,
                riggedBindSpanLimit(effBindIdxCap, kSelfRiggedBindReserveIndices, sSelfRiggedBindDemand),
                sBindIndexDemand);
            // Round 38: the own avatar no longer keeps the pre-R25 rule (compact at 64,000 dead
            // vertices). In the R37 club that rule ran hard copies at the cap that freed 0-73 MB
            // and took 152-541 ms to create their buffers, and others took the freed space first.
            // The own avatar now allocates from a reserve at the top of the arena that others
            // cannot use (riggedBindSpanLimit), and its demand passes the same gate as others'.
            if (sSelfRiggedBindDemand) ++sHardCompactGate.selfRequests;
            if (bindVertsShort || bindIndicesShort)
            {
                // Round 25: hardRiggedCompactReclaimsEnough / hardRiggedCompactBackoffActive.
                const U32 liveBindVerts = sRiggedBindArenaTotalVerts - std::min(sRiggedBindArenaTotalVerts, sRiggedBindArenaDeadVerts);
                const U32 liveBindIndices = sRiggedBindArenaTotalIndices - std::min(sRiggedBindArenaTotalIndices, sRiggedBindArenaDeadIndices);
                const bool vertsReclaim = bindVertsShort &&
                    hardRiggedCompactReclaimsEnough(sRiggedBindArenaDeadVerts, effBindVertCap);
                const bool indicesReclaim = bindIndicesShort &&
                    hardRiggedCompactReclaimsEnough(sRiggedBindArenaDeadIndices, effBindIdxCap);
                hardBindRequest =
                    (vertsReclaim && !hardRiggedCompactBackoffActive(liveBindVerts, effBindVertCap, framesSinceCompact)) ||
                    (indicesReclaim && !hardRiggedCompactBackoffActive(liveBindIndices, effBindIdxCap, framesSinceCompact));
                if (!hardBindRequest)
                {
                    ++(vertsReclaim || indicesReclaim ? sHardCompactGate.deniedBackoff : sHardCompactGate.deniedSmallReclaim);
                }
            }
            hardBindRequestForSelf = hardBindRequest && sSelfRiggedBindDemand;
            // Round 26: hardRiggedCompactIntervalElapsed, also for the own avatar.
            if (hardBindRequest && !hardRiggedCompactIntervalElapsed(framesSinceCompact))
            {
                hardBindRequest = false;
                hardBindRequestForSelf = false;
                ++sHardCompactGate.deniedInterval;
            }
            // Round 38: the copy waits for its new buffers from the worker.
            if (hardBindRequest &&
                !rigCompactBuffersReadyOrDue(
                    sRiggedBindArenaTotalVerts - std::min(sRiggedBindArenaTotalVerts, sRiggedBindArenaDeadVerts),
                    sRiggedBindArenaTotalIndices - std::min(sRiggedBindArenaTotalIndices, sRiggedBindArenaDeadIndices),
                    frameNum))
            {
                hardBindRequest = false;
                hardBindRequestForSelf = false;
            }
            hardSkinnedRequest = stillShort(sSkinnedOutputFreeSpans, sSkinnedOutputArenaTotalVerts,
                sSkinnedOutputArenaDeadVerts, effSkinnedCap, sSkinnedDemand);
            // An unserved allocation that is still needed will request space again.
            sPendingRiggedBindArenaCompaction = false;
            sSelfRiggedBindDemand = false;
            sBindVertDemand = {};
            sBindIndexDemand = {};
            sSkinnedDemand = {};
        }
        const bool highSkinnedOutputFragmentation = hardSkinnedRequest ||
            (sSkinnedOutputArenaTotalVerts >= (effSkinnedCap * 4u) / 5u &&
             static_cast<U64>(sSkinnedOutputArenaDeadVerts) * 2u >= sSkinnedOutputArenaTotalVerts);
        const bool highRiggedBindFragmentation =
            (sRiggedBindArenaTotalVerts >= (effBindVertCap * 3u) / 4u &&
             static_cast<U64>(sRiggedBindArenaDeadVerts) * 2u >= sRiggedBindArenaTotalVerts) ||
            (sRiggedBindArenaTotalIndices >= (effBindIdxCap * 3u) / 4u &&
             static_cast<U64>(sRiggedBindArenaDeadIndices) * 2u >= sRiggedBindArenaTotalIndices);
        // Hard requests originate after allocation and idle eviction both failed. Only
        // a bind failure needs the GPU copy. An exhausted skin-output buffer can reskin.
        const bool hardRequest = hardBindRequest || hardSkinnedRequest;
        // Round 37: the optional bind copy used to wait for a VRAM budget that is not tight. In
        // the R35 club the budget was tight for the whole session (12.0-12.7 of 12.3-13.1 GB used),
        // so the bind arena stayed near its 10M-vertex cap, with up to 80 % of its vertices dead,
        // for 13 minutes; the one copy that ran freed 570 MB in 78 ms. The copy shrinks the arena,
        // so under pressure it now runs when its new buffers fit in the headroom (the old ones are
        // released at the copy's fence) and the setting FiredodoRiggedBindCopyUnderPressure is on.
        const U32 liveBindVertsForCopy =
            sRiggedBindArenaTotalVerts - std::min(sRiggedBindArenaTotalVerts, sRiggedBindArenaDeadVerts);
        const U32 liveBindIndicesForCopy =
            sRiggedBindArenaTotalIndices - std::min(sRiggedBindArenaTotalIndices, sRiggedBindArenaDeadIndices);
        const U64 bindCopyNewBytes = riggedBindCopyNewBytes(liveBindVertsForCopy, liveBindIndicesForCopy);
        const bool bindCopyUnderPressure = riggedBindCopyUnderPressureEnabled();
        // Round 38: buffers the worker already made for the copy are in the measured usage.
        // Round 39: so are the spares the copy would take (riggedBindCopyHeldBytes).
        const U64 bindCopyHeldBytes = riggedBindCopyHeldBytes(liveBindVertsForCopy, liveBindIndicesForCopy);
        const bool reservedChunkedBindCopyActive =
            firedodo_d3d12_reserved_compact::reservedCompactChunkedEnabled() &&
            firedodo_d3d12_reserved_arena::sReservedArenaTelemetry.activeArenas.load(std::memory_order_relaxed) >= 2u;
        const bool bindCopyFitsBudget =
            (reservedChunkedBindCopyActive &&
             riggedBindCopyFitsBudget(
                 sGeometryBudgetTight, sGeometryHeadroomBytes,
                 firedodo_d3d12_reserved_compact::kDefaultChunkScratchBytes, bindCopyUnderPressure)) ||
            riggedBindCopyFitsBudget(
            sGeometryBudgetTight, sGeometryHeadroomBytes,
            bindCopyNewBytes - std::min(bindCopyNewBytes, bindCopyHeldBytes), bindCopyUnderPressure);
        // Round 37: the test hook forcedRiggedBindCopyFrame (one forced attempt; Round 39: again every
        // forcedRiggedBindCopyEveryFrames frames when that is set).
        const bool forcedBindCopy = forcedRiggedBindCopyFrame() != 0u && !sForcedRiggedBindCopyTried &&
            frameNum >= std::max(forcedRiggedBindCopyFrame(), sForcedRiggedBindCopyNextFrame);
        const bool optionalBindCopyDue = !hardRequest &&
            ((framesSinceCompact >= 300u && highRiggedBindFragmentation && !isCameraMovingForBudget) || forcedBindCopy);
        if (optionalBindCopyDue && !bindCopyFitsBudget) ++sHardCompactGate.copyDeniedBudget;
        const bool optionalBindCopy = optionalBindCopyDue && bindCopyFitsBudget &&
            firedodoRenderPacketsAreDrained() &&
            rigCompactBuffersReadyOrDue(liveBindVertsForCopy, liveBindIndicesForCopy, frameNum); // Round 38
        const bool forcedBindCopyNow = forcedBindCopy && optionalBindCopy;
        if (forcedBindCopyNow)
        {
            sForcedRiggedBindCopyTried = forcedRiggedBindCopyEveryFrames() == 0u;
            sForcedRiggedBindCopyNextFrame = frameNum + forcedRiggedBindCopyEveryFrames(); // Round 39
        }
        const bool optionalCompaction = optionalBindCopy ||
            (highSkinnedOutputFragmentation && !isCameraMovingForBudget);
        if (hardRequest || (optionalCompaction && (framesSinceCompact >= 300u || forcedBindCopyNow)))
        {
            const U32 liveBindVertsBeforeCompact =
                (sRiggedBindArenaTotalVerts > sRiggedBindArenaDeadVerts) ? (sRiggedBindArenaTotalVerts - sRiggedBindArenaDeadVerts) : 0u;
            const U32 liveRiggedIdxBeforeCompact =
                (sRiggedBindArenaTotalIndices > sRiggedBindArenaDeadIndices) ? (sRiggedBindArenaTotalIndices - sRiggedBindArenaDeadIndices) : 0u;
            const U32 liveSkinnedVertsBeforeCompact =
                (sSkinnedOutputArenaTotalVerts > sSkinnedOutputArenaDeadVerts) ? (sSkinnedOutputArenaTotalVerts - sSkinnedOutputArenaDeadVerts) : 0u;
            bool compactedLiveRiggedBindOnGpu = false;
            if (liveBindVertsBeforeCompact == 0u &&
                liveRiggedIdxBeforeCompact == 0u &&
                liveSkinnedVertsBeforeCompact == 0u)
            {
                sRiggedBindArenaTotalVerts = 0u;
                sRiggedBindArenaTotalIndices = 0u;
                sRiggedBindArenaDeadVerts = 0u;
                sRiggedBindArenaDeadIndices = 0u;
                sRiggedBindFreeVertSpans.clear();
                sRiggedBindFreeIdxSpans.clear();
                sSkinnedOutputArenaTotalVerts = 0u;
                sSkinnedOutputArenaDeadVerts = 0u;
                sSkinnedOutputFreeSpans.clear();
                ++sRiggedBindArenaGeneration;
                if (sRiggedBindArenaGeneration == 0u)
                {
                    ++sRiggedBindArenaGeneration;
                }
                sFastRiggedMapDraws.clear();
                sCachedRiggedObjectFaces.clear();
                sVboSerialToRiggedObjKeys.clear();
                firedodo_rigged_async_pack::RiggedAsyncPacker::instance().cancelAllAndAdvanceEpoch();
                sFas18Telemetry.riggedArenaCompactionsTotal.fetch_add(1u, std::memory_order_relaxed);
            }
            else if ((hardBindRequest || optionalBindCopy) &&
                     (sRiggedBindArenaDeadVerts >= 64000u || sRiggedBindArenaDeadIndices >= 256000u ||
                      forcedBindCopyNow)) // Round 37: test hook
            {
                // Round 11: Lossless live GPU compaction for RiggedBindArena (mirrors StaticArena GPU
                // compaction using exact NON_PIXEL_SHADER_RESOURCE / INDEX_BUFFER steady-state barriers).
                // Eliminates permanent 1030 MB RiggedBindArena fragmentation walls in busy clubs where
                // self + nearby 3D avatars keep liveBindVertsBeforeCompact > 0.
                const auto tRigCompactStart = std::chrono::steady_clock::now();
                // Round 26: phase times of the compaction (D3D12RiggedArenaCompact).
                auto tRigPhase = tRigCompactStart;
                const auto rigPhaseMs = [&tRigPhase]() noexcept {
                    const auto now = std::chrono::steady_clock::now();
                    const double ms = std::chrono::duration<double, std::milli>(now - tRigPhase).count();
                    tRigPhase = now;
                    return ms;
                };
                double rigCollectMs = 0.0;
                double rigFlushMs = 0.0;
                double rigLockMs = 0.0;
                double rigCreateMs = 0.0;
                double rigSubmitMs = 0.0;
                double rigRemapMs = 0.0;
                double rigEpochMs = 0.0;
                const std::uint64_t oldGen = sRiggedBindArenaGeneration;
                std::uint64_t newGen = oldGen + 1u;
                if (newGen == 0u)
                {
                    ++newGen;
                }
                std::vector<firedodo_static_vbo_eviction::StaticArenaLiveSliceInput> liveRigInputs;
                std::vector<firedodo_d3d12_avatar_proxy::ProxyCompactionSpan> proxyCompactionSpans;
                std::size_t proxyRemapStartIdx = 0u;
                try
                {
                    firedodo_d3d12_avatar_proxy::AnimatedAvatarProxyManager::instance()
                        .collectUploadedLodSpansForCompactionMainThread(oldGen, proxyCompactionSpans);
                    liveRigInputs.reserve(sRiggedSliceCache.size() + proxyCompactionSpans.size());
                    for (const auto& kv : sRiggedSliceCache)
                    {
                        const D3D12CachedRiggedSlice& sl = kv.second;
                        if (sl.riggedArenaGeneration == oldGen &&
                            sl.vCount >= 3u &&
                            sl.emittedIndexCount >= 3u)
                        {
                            liveRigInputs.push_back(firedodo_static_vbo_eviction::StaticArenaLiveSliceInput{
                                kv.first,
                                sl.riggedArenaBaseVert,
                                sl.vCount,
                                sl.riggedArenaFirstIdx,
                                sl.emittedIndexCount});
                        }
                    }
                    // Round 134: Include live uploaded Animated Proxy LOD spans right after
                    // sRiggedSliceCache so GPU compaction preserves them with 0 re-uploads and 0 blinks!
                    proxyRemapStartIdx = liveRigInputs.size();
                    for (const auto& ps : proxyCompactionSpans)
                    {
                        liveRigInputs.push_back(firedodo_static_vbo_eviction::StaticArenaLiveSliceInput{
                            0u,
                            ps.oldBaseVert,
                            ps.vertCount,
                            ps.oldFirstIdx,
                            ps.idxCount});
                    }
                }
                catch (...)
                {
                    liveRigInputs.clear();
                    proxyCompactionSpans.clear();
                    proxyRemapStartIdx = 0u;
                }
                rigCollectMs = rigPhaseMs();

                firedodo_static_vbo_eviction::StaticArenaCompactPlan rigPlan{};
                U64 gpuBytesFreed = 0u;
                const U32 beforeTotalVerts = sRiggedBindArenaTotalVerts;
                const U32 beforeDeadVerts = sRiggedBindArenaDeadVerts;
                if (!liveRigInputs.empty())
                {
                    firedodoFlushRenderThread();
                    rigFlushMs = rigPhaseMs();
                    auto& st = nativeCutoverState();
                    auto& ng = firedodo_d3d12_cutover::nextGenState();
                    std::lock_guard<std::mutex> stLock(st.mutex);
                    std::lock_guard<std::mutex> pktLock(ng.packetMutex);
                    rigLockMs = rigPhaseMs();
                    if (st.directPresentDevice &&
                        st.directPresentQueue &&
                        st.directPresentFence &&
                        !st.directPresentSubmissionUnfenced &&
                        st.directPresentDevice->GetDeviceRemovedReason() == S_OK &&
                        st.directPresentFence->GetCompletedValue() != UINT64_MAX &&
                        st.directPresentFenceValue < UINT64_MAX - 2u &&
                        ng.riggedBindVertexDefault &&
                        ng.riggedIndexDefault &&
                        ng.gpuUploadedRiggedGen == oldGen &&
                        ng.stagedDeltaBindVerts.empty() &&
                        ng.stagedDeltaRiggedIndices.empty() &&
                        ng.stagedBindVertSpans.empty() &&
                        ng.stagedRiggedIdxSpans.empty())
                    {
                        // Defensive guard: never allow an out-of-range proxy span to abort GPU compaction.
                        if (!proxyCompactionSpans.empty() &&
                            proxyRemapStartIdx + proxyCompactionSpans.size() == liveRigInputs.size())
                        {
                            std::size_t writeIdx = 0u;
                            for (std::size_t pi = 0u; pi < proxyCompactionSpans.size(); ++pi)
                            {
                                const auto& ps = proxyCompactionSpans[pi];
                                const U64 vEnd = static_cast<U64>(ps.oldBaseVert) + static_cast<U64>(ps.vertCount);
                                const U64 iEnd = static_cast<U64>(ps.oldFirstIdx) + static_cast<U64>(ps.idxCount);
                                if (vEnd <= static_cast<U64>(ng.gpuUploadedBindVerts) &&
                                    iEnd <= static_cast<U64>(ng.gpuUploadedRiggedIndices))
                                {
                                    if (writeIdx != pi)
                                    {
                                        proxyCompactionSpans[writeIdx] = ps;
                                        liveRigInputs[proxyRemapStartIdx + writeIdx] = liveRigInputs[proxyRemapStartIdx + pi];
                                    }
                                    ++writeIdx;
                                }
                            }
                            if (writeIdx != proxyCompactionSpans.size())
                            {
                                proxyCompactionSpans.resize(writeIdx);
                                liveRigInputs.resize(proxyRemapStartIdx + writeIdx);
                            }
                        }
                        const U32 gpuBindStrideU32 = firedodo_d3d12_compact_rigged_vb::activeRiggedBindStrideBytes();
                        const U64 gpuBindStrideU64 = static_cast<U64>(gpuBindStrideU32);
                        rigPlan = firedodo_static_vbo_eviction::buildStaticArenaCompactPlan(
                            liveRigInputs.data(),
                            liveRigInputs.size(),
                            ng.gpuUploadedBindVerts,
                            ng.gpuUploadedRiggedIndices,
                            gpuBindStrideU32,
                            static_cast<std::uint32_t>(sizeof(U32)),
                            effBindVertCap,
                            effBindIdxCap);
                        // Round 38: the new buffers the worker made (rigCompactBuffersReadyOrDue) when
                        // they hold the compacted data; the plan then uses their sizes.
                        // Round 39: each buffer on its own, the slot's ready buffer or a spare, up to
                        // the size the gate requested (riggedBindCopyTakeMaxBytes); only a missing
                        // one is made below. Before, a refused index buffer also left the vertex
                        // buffer the worker had made unused.
                        const bool compactIntoReservedEarly =
                            ng.reservedRiggedBindVb.active() && ng.reservedRiggedIb.active();
                        firedodo_d3d12_reserved_compact::ChunkedInPlacePlan vbChunkPlan{};
                        firedodo_d3d12_reserved_compact::ChunkedInPlacePlan ibChunkPlan{};
                        if (compactIntoReservedEarly &&
                            firedodo_d3d12_reserved_compact::reservedCompactChunkedEnabled() &&
                            rigPlan.valid && rigPlan.compactedVerts > 0u && rigPlan.compactedIndices > 0u)
                        {
                            vbChunkPlan = firedodo_d3d12_reserved_compact::buildChunkedInPlaceCopyPlan(
                                rigPlan.vertCopies.data(), rigPlan.vertCopies.size(), gpuBindStrideU64);
                            ibChunkPlan = firedodo_d3d12_reserved_compact::buildChunkedInPlaceCopyPlan(
                                rigPlan.idxCopies.data(), rigPlan.idxCopies.size(), sizeof(U32));
                        }
                        const bool useChunkedReserved =
                            compactIntoReservedEarly && vbChunkPlan.valid && ibChunkPlan.valid;
                        namespace bf = firedodo_d3d12_buffer_factory;
                        ID3D12Resource* takenBindVb = nullptr;
                        ID3D12Resource* takenRiggedIb = nullptr;
                        if (!useChunkedReserved && rigPlan.valid && rigPlan.compactedVerts > 0u && rigPlan.compactedIndices > 0u)
                        {
                            const U64 vbWant = static_cast<U64>(rigPlan.compactedVerts) * gpuBindStrideU64;
                            const U64 ibWant = static_cast<U64>(rigPlan.compactedIndices) * sizeof(U32);
                            U64 vbRequested = 0u;
                            U64 ibRequested = 0u;
                            riggedBindCopyBufferBytes(rigPlan.compactedVerts, rigPlan.compactedIndices, vbRequested, ibRequested);
                            U64 vbGot = 0u;
                            U64 ibGot = 0u;
                            takenBindVb = bf::take(st.directPresentDevice, bf::Slot::RiggedCompactVertex, vbWant,
                                riggedBindCopyTakeMaxBytes(vbRequested, rigPlan.newVbCapBytes), D3D12_RESOURCE_FLAG_NONE, vbGot);
                            takenRiggedIb = bf::take(st.directPresentDevice, bf::Slot::RiggedCompactIndex, ibWant,
                                riggedBindCopyTakeMaxBytes(ibRequested, rigPlan.newIbCapBytes), D3D12_RESOURCE_FLAG_NONE, ibGot);
                            if (takenBindVb) rigPlan.newVbCapBytes = static_cast<std::uint32_t>(vbGot);
                            if (takenRiggedIb) rigPlan.newIbCapBytes = static_cast<std::uint32_t>(ibGot);
                        }
                        bool spansWithinCaps = rigPlan.valid &&
                                               rigPlan.compactedVerts > 0u &&
                                               rigPlan.compactedIndices > 0u &&
                                               (useChunkedReserved || (rigPlan.newVbCapBytes > 0u && rigPlan.newIbCapBytes > 0u));
                        if (spansWithinCaps)
                        {
                            const U64 vbDstLimit = useChunkedReserved
                                ? ng.riggedBindVertexCapBytes
                                : static_cast<U64>(rigPlan.newVbCapBytes);
                            for (const auto& sp : rigPlan.vertCopies)
                            {
                                const U64 srcEnd = (static_cast<U64>(sp.srcElementOffset) + sp.elementCount) * gpuBindStrideU64;
                                const U64 dstEnd = (static_cast<U64>(sp.dstElementOffset) + sp.elementCount) * gpuBindStrideU64;
                                if (srcEnd > ng.riggedBindVertexCapBytes || dstEnd > vbDstLimit)
                                {
                                    spansWithinCaps = false;
                                    break;
                                }
                            }
                        }
                        if (spansWithinCaps)
                        {
                            const U64 ibDstLimit = useChunkedReserved
                                ? ng.riggedIndexCapBytes
                                : static_cast<U64>(rigPlan.newIbCapBytes);
                            for (const auto& sp : rigPlan.idxCopies)
                            {
                                const U64 srcEnd = (static_cast<U64>(sp.srcElementOffset) + sp.elementCount) * sizeof(U32);
                                const U64 dstEnd = (static_cast<U64>(sp.dstElementOffset) + sp.elementCount) * sizeof(U32);
                                if (srcEnd > ng.riggedIndexCapBytes || dstEnd > ibDstLimit)
                                {
                                    spansWithinCaps = false;
                                    break;
                                }
                            }
                        }
                        bool queueReserved = false;
                        if (spansWithinCaps)
                        {
                            try
                            {
                                st.deferredReleaseQueue.reserve(st.deferredReleaseQueue.size() + 4u);
                                queueReserved = true;
                            }
                            catch (...)
                            {
                                queueReserved = false;
                            }
                        }
                        if (spansWithinCaps && queueReserved && useChunkedReserved)
                        {
                            // Round 69 (ARCH C2): Chunked in-place compaction on reserved tiled arenas using
                            // a single bounded <= 32 MiB transient scratch buffer (eliminates 763 MiB committed
                            // allocation spikes and WDDM PCIe demotions observed in R68 club ETW capture).
                            const U64 chunkScratchBytes =
                                firedodo_d3d12_reserved_compact::computeChunkScratchBytes(vbChunkPlan, ibChunkPlan);
                            ID3D12Resource* chunkScratch = nullptr;
                            ID3D12CommandAllocator* cmdAlloc = nullptr;
                            ID3D12GraphicsCommandList* cmdList = nullptr;
                            auto releaseChunkLocal = [&]() noexcept {
                                if (cmdList) { cmdList->Release(); cmdList = nullptr; }
                                if (cmdAlloc) { cmdAlloc->Release(); cmdAlloc = nullptr; }
                                if (chunkScratch) { chunkScratch->Release(); chunkScratch = nullptr; }
                            };
                            bool scratchOk = true;
                            if (chunkScratchBytes > 0u)
                            {
                                D3D12_HEAP_PROPERTIES hp{};
                                hp.Type = D3D12_HEAP_TYPE_DEFAULT;
                                hp.CreationNodeMask = 1u;
                                hp.VisibleNodeMask = 1u;
                                D3D12_RESOURCE_DESC rd{};
                                rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                                rd.Width = chunkScratchBytes;
                                rd.Height = 1u;
                                rd.DepthOrArraySize = 1u;
                                rd.MipLevels = 1u;
                                rd.Format = DXGI_FORMAT_UNKNOWN;
                                rd.SampleDesc.Count = 1u;
                                rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                                scratchOk = firedodo_d3d12_residency_guard::createCommittedBufferWithResidencyGuard(
                                    st.directPresentDevice,
                                    hp,
                                    rd,
                                    D3D12_RESOURCE_STATE_COMMON,
                                    true /* allowOverbudgetFallback */,
                                    &chunkScratch);
                                if (scratchOk && chunkScratch)
                                {
                                    (void)chunkScratch->SetName(L"Firedodo_RiggedCompactChunkScratch32M");
                                }
                            }
                            if (scratchOk &&
                                SUCCEEDED(st.directPresentDevice->CreateCommandAllocator(
                                    D3D12_COMMAND_LIST_TYPE_DIRECT,
                                    __uuidof(ID3D12CommandAllocator),
                                    reinterpret_cast<void**>(&cmdAlloc))) && cmdAlloc &&
                                SUCCEEDED(st.directPresentDevice->CreateCommandList(
                                    0u, D3D12_COMMAND_LIST_TYPE_DIRECT, cmdAlloc, nullptr,
                                    __uuidof(ID3D12GraphicsCommandList),
                                    reinterpret_cast<void**>(&cmdList))) && cmdList)
                            {
                                rigCreateMs = rigPhaseMs();
                                ID3D12Resource* const oldBindVb = ng.riggedBindVertexDefault;
                                ID3D12Resource* const oldRiggedIb = ng.riggedIndexDefault;
                                const U64 oldBindCap = ng.riggedBindVertexCapBytes;
                                const U64 oldRiggedIbCap = ng.riggedIndexCapBytes;
                                const U64 compactedVbBytes =
                                    static_cast<U64>(rigPlan.compactedVerts) * gpuBindStrideU64;
                                const U64 compactedIbBytes =
                                    static_cast<U64>(rigPlan.compactedIndices) * sizeof(U32);

                                firedodo_d3d12_cutover::pollRiggedCompactGpuTimestampsLocked(st);
                                U32 tsSlot = FiredodoD3D12NativeCutoverState::kRiggedCompactTsSlots;
                                if (firedodo_d3d12_cutover::ensureRiggedCompactGpuTimestampRingLocked(st))
                                {
                                    for (U32 probe = 0u; probe < FiredodoD3D12NativeCutoverState::kRiggedCompactTsSlots; ++probe)
                                    {
                                        const U32 candSlot =
                                            (st.riggedCompactTsNextSlot + probe) % FiredodoD3D12NativeCutoverState::kRiggedCompactTsSlots;
                                        if (!st.riggedCompactTsSlots[candSlot].pending)
                                        {
                                            tsSlot = candSlot;
                                            break;
                                        }
                                    }
                                }
                                if (tsSlot < FiredodoD3D12NativeCutoverState::kRiggedCompactTsSlots)
                                {
                                    cmdList->EndQuery(
                                        st.riggedCompactTsQueryHeap,
                                        D3D12_QUERY_TYPE_TIMESTAMP,
                                        tsSlot * 2u);
                                }
                                U64 totalCopiedBytes = 0u;
                                D3D12_RESOURCE_STATES scratchState = D3D12_RESOURCE_STATE_COMMON;
                                firedodo_d3d12_reserved_compact::recordChunkedInPlaceCompaction(
                                    cmdList,
                                    oldBindVb,
                                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                                    chunkScratch,
                                    scratchState,
                                    vbChunkPlan,
                                    totalCopiedBytes);
                                firedodo_d3d12_reserved_compact::recordChunkedInPlaceCompaction(
                                    cmdList,
                                    oldRiggedIb,
                                    D3D12_RESOURCE_STATE_INDEX_BUFFER,
                                    chunkScratch,
                                    scratchState,
                                    ibChunkPlan,
                                    totalCopiedBytes);
                                if (tsSlot < FiredodoD3D12NativeCutoverState::kRiggedCompactTsSlots)
                                {
                                    cmdList->EndQuery(
                                        st.riggedCompactTsQueryHeap,
                                        D3D12_QUERY_TYPE_TIMESTAMP,
                                        tsSlot * 2u + 1u);
                                    cmdList->ResolveQueryData(
                                        st.riggedCompactTsQueryHeap,
                                        D3D12_QUERY_TYPE_TIMESTAMP,
                                        tsSlot * 2u,
                                        2u,
                                        st.riggedCompactTsReadback,
                                        static_cast<U64>(tsSlot) * 2u * sizeof(U64));
                                }
                                if (SUCCEEDED(cmdList->Close()))
                                {
                                    ID3D12CommandList* lists[1] = {cmdList};
                                    st.directPresentQueue->ExecuteCommandLists(1u, lists);
                                    const U64 retireFence = ++st.directPresentFenceValue;
                                    if (FAILED(st.directPresentQueue->Signal(st.directPresentFence, retireFence)))
                                    {
                                        st.directPresentSubmissionUnfenced = true;
                                        st.deferredReleaseQueue.push_back({cmdList, retireFence, 0u});
                                        st.deferredReleaseQueue.push_back({cmdAlloc, retireFence, 0u});
                                        if (chunkScratch) st.deferredReleaseQueue.push_back({chunkScratch, retireFence, chunkScratchBytes});
                                        cmdList = nullptr; cmdAlloc = nullptr; chunkScratch = nullptr;
                                    }
                                    else
                                    {
                                        rigSubmitMs = rigPhaseMs();
                                        const U64 trimVbKeep = firedodo_d3d12_reserved_compact::computeReservedTrimKeepBytes(
                                            compactedVbBytes,
                                            firedodo_d3d12_reserved_compact::kReservedTrimVbHeadroomBytes,
                                            static_cast<U64>(effBindVertCap) * gpuBindStrideU64);
                                        const U64 trimIbKeep = firedodo_d3d12_reserved_compact::computeReservedTrimKeepBytes(
                                            compactedIbBytes,
                                            firedodo_d3d12_reserved_compact::kReservedTrimIbHeadroomBytes,
                                            static_cast<U64>(effBindIdxCap) * sizeof(U32));
                                        U64 retiredExtra = 2u;
                                        if (chunkScratch)
                                        {
                                            st.deferredReleaseQueue.push_back({chunkScratch, retireFence, chunkScratchBytes});
                                            ++retiredExtra;
                                        }
                                        st.deferredReleaseQueue.push_back({cmdList, retireFence, 0u});
                                        st.deferredReleaseQueue.push_back({cmdAlloc, retireFence, 0u});

                                        U64 effectiveWaitFence = retireFence;
                                        std::vector<std::pair<ID3D12Heap*, U64>> unmappedHeaps;
                                        auto collectHeap = [&](ID3D12Heap* h, U64 b) noexcept {
                                            try { unmappedHeaps.push_back({h, b}); } catch (...) { if (h) h->Release(); }
                                        };
                                        (void)ng.reservedRiggedBindVb.trimTailHeaps(st.directPresentQueue, trimVbKeep, collectHeap);
                                        (void)ng.reservedRiggedIb.trimTailHeaps(st.directPresentQueue, trimIbKeep, collectHeap);
                                        if (!unmappedHeaps.empty())
                                        {
                                            const U64 trimFence = ++st.directPresentFenceValue;
                                            if (SUCCEEDED(st.directPresentQueue->Signal(st.directPresentFence, trimFence)))
                                            {
                                                effectiveWaitFence = trimFence;
                                            }
                                            for (const auto& [h, b] : unmappedHeaps)
                                            {
                                                try
                                                {
                                                    st.deferredReleaseQueue.push_back({h, effectiveWaitFence, b});
                                                    ++retiredExtra;
                                                }
                                                catch (...)
                                                {
                                                    if (h) h->Release();
                                                }
                                            }
                                        }
                                        sFas19Telemetry.deferredFenceRetirementsQueuedTotal.fetch_add(retiredExtra, std::memory_order_relaxed);
                                        ng.riggedBindVertexCapBytes = ng.reservedRiggedBindVb.committedBytes();
                                        ng.riggedIndexCapBytes = ng.reservedRiggedIb.committedBytes();
                                        rigPlan.newVbCapBytes = static_cast<std::uint32_t>(std::min<U64>(ng.riggedBindVertexCapBytes, 0xFFFF0000ull));
                                        rigPlan.newIbCapBytes = static_cast<std::uint32_t>(std::min<U64>(ng.riggedIndexCapBytes, 0xFFFF0000ull));
                                        firedodo_d3d12_reserved_arena::noteCompactionInPlaceOp();
                                        firedodo_d3d12_reserved_compact::sReservedCompactTelemetry.chunkedRuns.fetch_add(1u, std::memory_order_relaxed);
                                        firedodo_d3d12_reserved_compact::sReservedCompactTelemetry.chunkedBatchesTotal.fetch_add(
                                            static_cast<U64>(vbChunkPlan.batches.size() + ibChunkPlan.batches.size()),
                                            std::memory_order_relaxed);
                                        firedodo_d3d12_reserved_compact::sReservedCompactTelemetry.skippedUnmovedBytesTotal.fetch_add(
                                            vbChunkPlan.skippedUnmovedBytes + ibChunkPlan.skippedUnmovedBytes,
                                            std::memory_order_relaxed);
                                        firedodo_d3d12_reserved_compact::sReservedCompactTelemetry.movedBytesTotal.fetch_add(
                                            vbChunkPlan.movedBytes + ibChunkPlan.movedBytes,
                                            std::memory_order_relaxed);
                                        firedodo_d3d12_reserved_compact::sReservedCompactTelemetry.scratchBytesAllocatedTotal.fetch_add(
                                            chunkScratchBytes, std::memory_order_relaxed);

                                        if (tsSlot < FiredodoD3D12NativeCutoverState::kRiggedCompactTsSlots)
                                        {
                                            st.riggedCompactTsSlots[tsSlot] = {
                                                true,
                                                hardBindRequest,
                                                frameNum,
                                                static_cast<U32>(vbChunkPlan.ops.size()),
                                                static_cast<U32>(ibChunkPlan.ops.size()),
                                                retireFence,
                                                totalCopiedBytes,
                                                ng.riggedBindVertexCapBytes + ng.riggedIndexCapBytes};
                                            st.riggedCompactTsNextSlot =
                                                (tsSlot + 1u) % FiredodoD3D12NativeCutoverState::kRiggedCompactTsSlots;
                                        }
                                        if (ng.sceneComputeQueue)
                                        {
                                            (void)ng.sceneComputeQueue->Wait(st.directPresentFence, effectiveWaitFence);
                                        }
                                        ng.gpuUploadedRiggedGen = newGen;
                                        ng.gpuUploadedBindVerts = rigPlan.compactedVerts;
                                        ng.gpuUploadedRiggedIndices = rigPlan.compactedIndices;
                                        ng.stagedRiggedGen = newGen;
                                        ng.stagedTotalBindVerts = rigPlan.compactedVerts;
                                        ng.stagedTotalRiggedIndices = rigPlan.compactedIndices;
                                        ng.gpuResidentSkinnedGen = newGen;
                                        ng.gpuResidentSkinnedVerts = 0u;
                                        ng.diagRiggedBindCapBytes.store(ng.riggedBindVertexCapBytes, std::memory_order_relaxed);
                                        const U64 oldCap = oldBindCap + oldRiggedIbCap;
                                        const U64 newCap = ng.riggedBindVertexCapBytes + ng.riggedIndexCapBytes;
                                        if (oldCap > newCap)
                                        {
                                            gpuBytesFreed = oldCap - newCap;
                                            sFas19Telemetry.riggedArenaGpuShrinksTotal.fetch_add(1u, std::memory_order_relaxed);
                                            sFas19Telemetry.riggedArenaGpuBytesFreedTotal.fetch_add(gpuBytesFreed, std::memory_order_relaxed);
                                        }
                                        sFas19Telemetry.riggedArenaGpuCapBytesLastFrame.store(
                                            ng.riggedBindVertexCapBytes + ng.riggedIndexCapBytes +
                                                ng.skinnedCurrVertexCapBytes + ng.skinnedPrevPosCapBytes,
                                            std::memory_order_relaxed);
                                        cmdList = nullptr; cmdAlloc = nullptr; chunkScratch = nullptr;
                                        compactedLiveRiggedBindOnGpu = true;
                                    }
                                }
                            }
                            releaseChunkLocal();
                        }
                        else if (spansWithinCaps && queueReserved)
                        {
                            auto createRigDefaultBuf = [](ID3D12Device* dev, U64 capBytes, ID3D12Resource*& outRes) noexcept -> bool {
                                outRes = nullptr;
                                D3D12_HEAP_PROPERTIES hp{};
                                hp.Type = D3D12_HEAP_TYPE_DEFAULT;
                                hp.CreationNodeMask = 1u;
                                hp.VisibleNodeMask = 1u;
                                D3D12_RESOURCE_DESC rd{};
                                rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                                rd.Width = capBytes;
                                rd.Height = 1u;
                                rd.DepthOrArraySize = 1u;
                                rd.MipLevels = 1u;
                                rd.Format = DXGI_FORMAT_UNKNOWN;
                                rd.SampleDesc.Count = 1u;
                                rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                                HRESULT hr = dev->CreateCommittedResource(
                                    &hp, D3D12_HEAP_FLAG_CREATE_NOT_ZEROED, &rd, D3D12_RESOURCE_STATE_COMMON,
                                    nullptr, __uuidof(ID3D12Resource), reinterpret_cast<void**>(&outRes));
                                if (FAILED(hr) || !outRes)
                                {
                                    if (outRes) { outRes->Release(); outRes = nullptr; }
                                    hr = dev->CreateCommittedResource(
                                        &hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COMMON,
                                        nullptr, __uuidof(ID3D12Resource), reinterpret_cast<void**>(&outRes));
                                }
                                if (SUCCEEDED(hr) && outRes != nullptr)
                                {
                                    (void)outRes->SetName(L"Firedodo_RiggedCompactionArenaBuf");
                                    return true;
                                }
                                return false;
                            };
                            ID3D12Resource* newBindVb = takenBindVb;
                            ID3D12Resource* newRiggedIb = takenRiggedIb;
                            takenBindVb = nullptr;
                            takenRiggedIb = nullptr;
                            ID3D12CommandAllocator* cmdAlloc = nullptr;
                            ID3D12GraphicsCommandList* cmdList = nullptr;
                            auto releaseLocal = [&]() noexcept {
                                if (cmdList) { cmdList->Release(); cmdList = nullptr; }
                                if (cmdAlloc) { cmdAlloc->Release(); cmdAlloc = nullptr; }
                                if (newRiggedIb) { newRiggedIb->Release(); newRiggedIb = nullptr; }
                                if (newBindVb) { newBindVb->Release(); newBindVb = nullptr; }
                            };
                            // Round 38: a buffer the worker did not make is created here (sync).
                            const auto makeRigBuf = [&](ID3D12Resource*& res, U64 capBytes, bf::Slot slot) noexcept -> bool {
                                if (res) return true;
                                const auto t0 = std::chrono::steady_clock::now();
                                if (!createRigDefaultBuf(st.directPresentDevice, capBytes, res)) return false;
                                bf::noteSyncCreate(slot, capBytes,
                                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
                                return true;
                            };
                            if (makeRigBuf(newBindVb, rigPlan.newVbCapBytes, bf::Slot::RiggedCompactVertex) &&
                                makeRigBuf(newRiggedIb, rigPlan.newIbCapBytes, bf::Slot::RiggedCompactIndex) &&
                                SUCCEEDED(st.directPresentDevice->CreateCommandAllocator(
                                    D3D12_COMMAND_LIST_TYPE_DIRECT,
                                    __uuidof(ID3D12CommandAllocator),
                                    reinterpret_cast<void**>(&cmdAlloc))) && cmdAlloc &&
                                SUCCEEDED(st.directPresentDevice->CreateCommandList(
                                    0u, D3D12_COMMAND_LIST_TYPE_DIRECT, cmdAlloc, nullptr,
                                    __uuidof(ID3D12GraphicsCommandList),
                                    reinterpret_cast<void**>(&cmdList))) && cmdList)
                            {
                                rigCreateMs = rigPhaseMs(); // includes the build of the copy plan
                                auto makeBarrier = [](ID3D12Resource* r, D3D12_RESOURCE_STATES bef, D3D12_RESOURCE_STATES aft) noexcept {
                                    D3D12_RESOURCE_BARRIER b{};
                                    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                                    b.Transition.pResource = r;
                                    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                                    b.Transition.StateBefore = bef;
                                    b.Transition.StateAfter = aft;
                                    return b;
                                };
                                ID3D12Resource* const oldBindVb = ng.riggedBindVertexDefault;
                                ID3D12Resource* const oldRiggedIb = ng.riggedIndexDefault;
                                const U64 oldBindCap = ng.riggedBindVertexCapBytes;
                                const U64 oldRiggedIbCap = ng.riggedIndexCapBytes;
                                const D3D12_RESOURCE_BARRIER preB[4] = {
                                    makeBarrier(oldBindVb, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE),
                                    makeBarrier(oldRiggedIb, D3D12_RESOURCE_STATE_INDEX_BUFFER, D3D12_RESOURCE_STATE_COPY_SOURCE),
                                    makeBarrier(newBindVb, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST),
                                    makeBarrier(newRiggedIb, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST),
                                };
                                cmdList->ResourceBarrier(4u, preB);
                                firedodo_d3d12_cutover::pollRiggedCompactGpuTimestampsLocked(st);
                                U32 tsSlot = FiredodoD3D12NativeCutoverState::kRiggedCompactTsSlots;
                                if (firedodo_d3d12_cutover::ensureRiggedCompactGpuTimestampRingLocked(st))
                                {
                                    for (U32 probe = 0u; probe < FiredodoD3D12NativeCutoverState::kRiggedCompactTsSlots; ++probe)
                                    {
                                        const U32 candSlot =
                                            (st.riggedCompactTsNextSlot + probe) % FiredodoD3D12NativeCutoverState::kRiggedCompactTsSlots;
                                        if (!st.riggedCompactTsSlots[candSlot].pending)
                                        {
                                            tsSlot = candSlot;
                                            break;
                                        }
                                    }
                                }
                                if (tsSlot < FiredodoD3D12NativeCutoverState::kRiggedCompactTsSlots)
                                {
                                    cmdList->EndQuery(
                                        st.riggedCompactTsQueryHeap,
                                        D3D12_QUERY_TYPE_TIMESTAMP,
                                        tsSlot * 2u);
                                }
                                U64 totalCopiedBytes = 0u;
                                for (const auto& sp : rigPlan.vertCopies)
                                {
                                    const U64 bytes = static_cast<U64>(sp.elementCount) * gpuBindStrideU64;
                                    totalCopiedBytes += bytes;
                                    cmdList->CopyBufferRegion(
                                        newBindVb,
                                        static_cast<U64>(sp.dstElementOffset) * gpuBindStrideU64,
                                        oldBindVb,
                                        static_cast<U64>(sp.srcElementOffset) * gpuBindStrideU64,
                                        bytes);
                                }
                                for (const auto& sp : rigPlan.idxCopies)
                                {
                                    const U64 bytes = static_cast<U64>(sp.elementCount) * sizeof(U32);
                                    totalCopiedBytes += bytes;
                                    cmdList->CopyBufferRegion(
                                        newRiggedIb,
                                        static_cast<U64>(sp.dstElementOffset) * sizeof(U32),
                                        oldRiggedIb,
                                        static_cast<U64>(sp.srcElementOffset) * sizeof(U32),
                                        bytes);
                                }
                                const bool compactIntoReserved =
                                    ng.reservedRiggedBindVb.active() && ng.reservedRiggedIb.active();
                                const U64 compactedVbBytes =
                                    static_cast<U64>(rigPlan.compactedVerts) * gpuBindStrideU64;
                                const U64 compactedIbBytes =
                                    static_cast<U64>(rigPlan.compactedIndices) * sizeof(U32);
                                if (compactIntoReserved)
                                {
                                    const D3D12_RESOURCE_BARRIER copyBackPreB[4] = {
                                        makeBarrier(newBindVb, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE),
                                        makeBarrier(newRiggedIb, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE),
                                        makeBarrier(oldBindVb, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST),
                                        makeBarrier(oldRiggedIb, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST),
                                    };
                                    cmdList->ResourceBarrier(4u, copyBackPreB);
                                    cmdList->CopyBufferRegion(oldBindVb, 0u, newBindVb, 0u, compactedVbBytes);
                                    cmdList->CopyBufferRegion(oldRiggedIb, 0u, newRiggedIb, 0u, compactedIbBytes);
                                    totalCopiedBytes += compactedVbBytes + compactedIbBytes;
                                }
                                if (tsSlot < FiredodoD3D12NativeCutoverState::kRiggedCompactTsSlots)
                                {
                                    cmdList->EndQuery(
                                        st.riggedCompactTsQueryHeap,
                                        D3D12_QUERY_TYPE_TIMESTAMP,
                                        tsSlot * 2u + 1u);
                                }
                                const D3D12_RESOURCE_BARRIER postB[2] = {
                                    makeBarrier(compactIntoReserved ? oldBindVb : newBindVb, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
                                    makeBarrier(compactIntoReserved ? oldRiggedIb : newRiggedIb, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_INDEX_BUFFER),
                                };
                                cmdList->ResourceBarrier(2u, postB);
                                if (tsSlot < FiredodoD3D12NativeCutoverState::kRiggedCompactTsSlots)
                                {
                                    cmdList->ResolveQueryData(
                                        st.riggedCompactTsQueryHeap,
                                        D3D12_QUERY_TYPE_TIMESTAMP,
                                        tsSlot * 2u,
                                        2u,
                                        st.riggedCompactTsReadback,
                                        static_cast<U64>(tsSlot) * 2u * sizeof(U64));
                                }
                                if (SUCCEEDED(cmdList->Close()))
                                {
                                    ID3D12CommandList* lists[1] = {cmdList};
                                    st.directPresentQueue->ExecuteCommandLists(1u, lists);
                                    const U64 retireFence = ++st.directPresentFenceValue;
                                    if (FAILED(st.directPresentQueue->Signal(st.directPresentFence, retireFence)))
                                    {
                                        st.directPresentSubmissionUnfenced = true;
                                        st.deferredReleaseQueue.push_back({cmdList, retireFence, 0u});
                                        st.deferredReleaseQueue.push_back({cmdAlloc, retireFence, 0u});
                                        st.deferredReleaseQueue.push_back({newBindVb, retireFence, rigPlan.newVbCapBytes});
                                        st.deferredReleaseQueue.push_back({newRiggedIb, retireFence, rigPlan.newIbCapBytes});
                                        cmdList = nullptr; cmdAlloc = nullptr; newBindVb = nullptr; newRiggedIb = nullptr;
                                    }
                                    else
                                    {
                                        rigSubmitMs = rigPhaseMs();
                                        if (tsSlot < FiredodoD3D12NativeCutoverState::kRiggedCompactTsSlots)
                                        {
                                            st.riggedCompactTsSlots[tsSlot] = {
                                                true,
                                                hardBindRequest,
                                                frameNum,
                                                static_cast<U32>(rigPlan.vertCopies.size()),
                                                static_cast<U32>(rigPlan.idxCopies.size()),
                                                retireFence,
                                                totalCopiedBytes,
                                                static_cast<U64>(rigPlan.newVbCapBytes) + static_cast<U64>(rigPlan.newIbCapBytes)};
                                            st.riggedCompactTsNextSlot =
                                                (tsSlot + 1u) % FiredodoD3D12NativeCutoverState::kRiggedCompactTsSlots;
                                        }
                                        U64 effectiveWaitFence = retireFence;
                                        if (compactIntoReserved)
                                        {
                                            // Paket D2 (ARCH C2) + Round 112 (Punkt 3B): keep reserved tiled arenas in place,
                                            // release temporary copy-out scratch directly (never hoard into BufferFactory spares),
                                            // and immediately unmap + defer-release unused tail heaps with bounded headroom.
                                            st.deferredReleaseQueue.push_back({newBindVb, retireFence, rigPlan.newVbCapBytes});
                                            st.deferredReleaseQueue.push_back({newRiggedIb, retireFence, rigPlan.newIbCapBytes});
                                            st.deferredReleaseQueue.push_back({cmdList, retireFence, 0u});
                                            st.deferredReleaseQueue.push_back({cmdAlloc, retireFence, 0u});
                                            U64 retiredExtra = 4u;
                                            std::vector<std::pair<ID3D12Heap*, U64>> unmappedHeaps;
                                            auto collectHeap = [&](ID3D12Heap* h, U64 b) noexcept {
                                                try { unmappedHeaps.push_back({h, b}); } catch (...) { if (h) h->Release(); }
                                            };
                                            const U64 trimVbKeep = firedodo_d3d12_reserved_compact::computeReservedTrimKeepBytes(
                                                compactedVbBytes,
                                                firedodo_d3d12_reserved_compact::kReservedTrimVbHeadroomBytes,
                                                static_cast<U64>(effBindVertCap) * gpuBindStrideU64);
                                            const U64 trimIbKeep = firedodo_d3d12_reserved_compact::computeReservedTrimKeepBytes(
                                                compactedIbBytes,
                                                firedodo_d3d12_reserved_compact::kReservedTrimIbHeadroomBytes,
                                                static_cast<U64>(effBindIdxCap) * sizeof(U32));
                                            (void)ng.reservedRiggedBindVb.trimTailHeaps(st.directPresentQueue, trimVbKeep, collectHeap);
                                            (void)ng.reservedRiggedIb.trimTailHeaps(st.directPresentQueue, trimIbKeep, collectHeap);
                                            if (!unmappedHeaps.empty())
                                            {
                                                const U64 trimFence = ++st.directPresentFenceValue;
                                                if (SUCCEEDED(st.directPresentQueue->Signal(st.directPresentFence, trimFence)))
                                                {
                                                    effectiveWaitFence = trimFence;
                                                }
                                                for (const auto& [h, b] : unmappedHeaps)
                                                {
                                                    try
                                                    {
                                                        st.deferredReleaseQueue.push_back({h, effectiveWaitFence, b});
                                                        ++retiredExtra;
                                                    }
                                                    catch (...)
                                                    {
                                                        if (h) h->Release();
                                                    }
                                                }
                                            }
                                            sFas19Telemetry.deferredFenceRetirementsQueuedTotal.fetch_add(retiredExtra, std::memory_order_relaxed);
                                            ng.riggedBindVertexCapBytes = ng.reservedRiggedBindVb.committedBytes();
                                            ng.riggedIndexCapBytes = ng.reservedRiggedIb.committedBytes();
                                            firedodo_d3d12_reserved_arena::noteCompactionInPlaceOp();
                                        }
                                        else
                                        {
                                            // Round 39: the old pair becomes the buffer factory's spares
                                            // once the copy is done; the next compaction copies into it.
                                            st.deferredReleaseQueue.push_back(arenaBufferRetireEntry(oldBindVb, retireFence, oldBindCap));
                                            st.deferredReleaseQueue.push_back(arenaBufferRetireEntry(oldRiggedIb, retireFence, oldRiggedIbCap));
                                            st.deferredReleaseQueue.push_back({cmdList, retireFence, 0u});
                                            st.deferredReleaseQueue.push_back({cmdAlloc, retireFence, 0u});
                                            sFas19Telemetry.deferredFenceRetirementsQueuedTotal.fetch_add(4u, std::memory_order_relaxed);
                                            ng.riggedBindVertexDefault = newBindVb;
                                            ng.riggedBindVertexCapBytes = rigPlan.newVbCapBytes;
                                            ng.riggedIndexDefault = newRiggedIb;
                                            ng.riggedIndexCapBytes = rigPlan.newIbCapBytes;
                                        }
                                        if (ng.sceneComputeQueue)
                                        {
                                            (void)ng.sceneComputeQueue->Wait(st.directPresentFence, effectiveWaitFence);
                                        }
                                        ng.gpuUploadedRiggedGen = newGen;
                                        ng.gpuUploadedBindVerts = rigPlan.compactedVerts;
                                        ng.gpuUploadedRiggedIndices = rigPlan.compactedIndices;
                                        ng.stagedRiggedGen = newGen;
                                        ng.stagedTotalBindVerts = rigPlan.compactedVerts;
                                        ng.stagedTotalRiggedIndices = rigPlan.compactedIndices;
                                        ng.gpuResidentSkinnedGen = newGen;
                                        ng.gpuResidentSkinnedVerts = 0u;
                                        ng.diagRiggedBindCapBytes.store(ng.riggedBindVertexCapBytes, std::memory_order_relaxed);
                                        const U64 oldCap = oldBindCap + oldRiggedIbCap;
                                        const U64 newCap = ng.riggedBindVertexCapBytes + ng.riggedIndexCapBytes;
                                        if (oldCap > newCap)
                                        {
                                            gpuBytesFreed = oldCap - newCap;
                                            sFas19Telemetry.riggedArenaGpuShrinksTotal.fetch_add(1u, std::memory_order_relaxed);
                                            sFas19Telemetry.riggedArenaGpuBytesFreedTotal.fetch_add(gpuBytesFreed, std::memory_order_relaxed);
                                        }
                                        sFas19Telemetry.riggedArenaGpuCapBytesLastFrame.store(
                                            ng.riggedBindVertexCapBytes + ng.riggedIndexCapBytes +
                                                ng.skinnedCurrVertexCapBytes + ng.skinnedPrevPosCapBytes,
                                            std::memory_order_relaxed);
                                        cmdList = nullptr; cmdAlloc = nullptr; newBindVb = nullptr; newRiggedIb = nullptr;
                                        compactedLiveRiggedBindOnGpu = true;
                                    }
                                }
                            }
                            releaseLocal();
                        }
                        // Round 38: taken buffers the copy did not use (spans outside the caps or
                        // no room in the release queue).
                        if (takenBindVb) { takenBindVb->Release(); takenBindVb = nullptr; }
                        if (takenRiggedIb) { takenRiggedIb->Release(); takenRiggedIb = nullptr; }
                    }
                }
                if (compactedLiveRiggedBindOnGpu)
                {
                    const std::size_t sliceRemapLimit = std::min(proxyRemapStartIdx, rigPlan.sliceRemaps.size());
                    for (std::size_t ri = 0u; ri < sliceRemapLimit; ++ri)
                    {
                        const auto& remap = rigPlan.sliceRemaps[ri];
                        auto itSl = sRiggedSliceCache.find(remap.sliceKey);
                        if (itSl != sRiggedSliceCache.end())
                        {
                            itSl->second.riggedArenaBaseVert = remap.newBaseVert;
                            itSl->second.riggedArenaFirstIdx = remap.newFirstIdx;
                            itSl->second.riggedShadowFirstIdx = 0u;
                            itSl->second.riggedShadowIdxCount = 0u;
                            itSl->second.riggedShadowLodTried = false;
                            itSl->second.riggedArenaGeneration = newGen;
                        }
                    }
                    // Round 134: Remap compacted Animated Proxy LOD spans to newGen in-place (zero blinks!).
                    if (!proxyCompactionSpans.empty() &&
                        proxyRemapStartIdx + proxyCompactionSpans.size() <= rigPlan.sliceRemaps.size())
                    {
                        std::vector<firedodo_d3d12_avatar_proxy::ProxyCompactionRemap> proxyRemaps;
                        proxyRemaps.reserve(proxyCompactionSpans.size());
                        for (std::size_t pi = 0u; pi < proxyCompactionSpans.size(); ++pi)
                        {
                            const auto& ps = proxyCompactionSpans[pi];
                            const auto& rm = rigPlan.sliceRemaps[proxyRemapStartIdx + pi];
                            proxyRemaps.push_back(firedodo_d3d12_avatar_proxy::ProxyCompactionRemap{
                                ps.avatarLocalId,
                                ps.tierIdx,
                                rm.newBaseVert,
                                rm.newFirstIdx});
                        }
                        firedodo_d3d12_avatar_proxy::AnimatedAvatarProxyManager::instance()
                            .applyCompactedLodSpansMainThread(newGen, proxyRemaps);
                    }
                    else
                    {
                        firedodo_d3d12_avatar_proxy::AnimatedAvatarProxyManager::instance()
                            .invalidateGpuArenaUploadsMainThread(newGen);
                    }
                    for (auto& kv : sRiggedSliceCache)
                    {
                        if (kv.second.riggedArenaGeneration != newGen)
                        {
                            kv.second.riggedArenaGeneration = 0u;
                            kv.second.riggedArenaBaseVert = 0u;
                            kv.second.riggedArenaFirstIdx = 0u;
                            kv.second.riggedShadowFirstIdx = 0u;
                            kv.second.riggedShadowIdxCount = 0u;
                            kv.second.riggedShadowLodTried = false;
                        }
                        kv.second.skinnedArenaGeneration = 0u;
                        kv.second.persistentSkinnedVertCount = 0u;
                        kv.second.lastGpuSkinnedFrame = 0u;
                        kv.second.lastGpuSkinnedPoseHash = 0u;
                    }
                    sRiggedBindArenaTotalVerts = rigPlan.compactedVerts;
                    sRiggedBindArenaTotalIndices = rigPlan.compactedIndices;
                    sRiggedBindArenaDeadVerts = 0u;
                    sRiggedBindArenaDeadIndices = 0u;
                    sRiggedBindFreeVertSpans.clear();
                    sRiggedBindFreeIdxSpans.clear();
                    sSkinnedOutputArenaTotalVerts = 0u;
                    sSkinnedOutputArenaDeadVerts = 0u;
                    sSkinnedOutputFreeSpans.clear();
                    sRiggedBindArenaGeneration = newGen;
                    sFastRiggedMapDraws.clear();
                    sCachedRiggedObjectFaces.clear();
                    sVboSerialToRiggedObjKeys.clear();
                    rigRemapMs = rigPhaseMs();
                    firedodo_rigged_async_pack::RiggedAsyncPacker::instance().cancelAllAndAdvanceEpoch();
                    rigEpochMs = rigPhaseMs();
                    sFas18Telemetry.riggedArenaCompactionsTotal.fetch_add(1u, std::memory_order_relaxed);
                    const double rigCompactMs =
                        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tRigCompactStart).count();
                    constexpr double kBytesPerMB = 1024.0 * 1024.0;
                    // Round 26: phase times (collect live slices, render-thread flush, scene locks,
                    // copy plan and new buffers, copy submission, slice remap, async packer
                    // epoch), the own-avatar request and the measured local VRAM (-1 = unknown).
                    LL_INFOS("Firedodo")
                        << "[D3D12RiggedArenaCompact] frame=" << frameNum
                        << " hard=" << hardBindRequest
                        << " self=" << hardBindRequestForSelf
                        << " tightBudget=" << sGeometryBudgetTight
                        << " liveSlices=" << rigPlan.sliceRemaps.size()
                        << " verts=" << beforeTotalVerts << "(dead=" << beforeDeadVerts << ")->" << rigPlan.compactedVerts
                        << " idx=" << rigPlan.compactedIndices
                        << " freedMB=" << (static_cast<double>(gpuBytesFreed) / kBytesPerMB)
                        << " ms=" << rigCompactMs
                        << " collectMs=" << rigCollectMs << " flushMs=" << rigFlushMs << " lockMs=" << rigLockMs
                        << " createMs=" << rigCreateMs << " submitMs=" << rigSubmitMs << " remapMs=" << rigRemapMs
                        << " epochMs=" << rigEpochMs
                        << " newCapMB=" << (static_cast<double>(static_cast<U64>(rigPlan.newVbCapBytes) +
                                                                static_cast<U64>(rigPlan.newIbCapBytes)) / kBytesPerMB)
                        << " vramUsageMB=" << (measured ? static_cast<double>(budget.local.usageBytes) / kBytesPerMB : -1.0)
                        << " vramBudgetMB=" << (measured ? static_cast<double>(budget.local.budgetBytes) / kBytesPerMB : -1.0)
                        << LL_ENDL;
                    noteRigArenaDisruption(frameNum); // Round 24: dropout reason
                    if (hardBindRequest) ++sHardCompactGate.runs; // Round 25
                    else ++sHardCompactGate.optionalRuns; // Round 37
                }
                else if (highSkinnedOutputFragmentation)
                {
                    // This output-only reset can reassign an address without changing the bind generation.
                    invalidateHeldAvatarOutputs();
                    firedodo_d3d12_avatar_proxy::AnimatedAvatarProxyManager::instance()
                        .invalidateSkinnedOutputSlotsMainThread();
                    noteRigArenaDisruption(frameNum); // Round 24: dropout reason
                    ++sHardCompactGate.outputResets; // Round 25
                    for (auto& kv : sRiggedSliceCache)
                    {
                        kv.second.skinnedArenaGeneration = 0u;
                        kv.second.persistentSkinnedVertCount = 0u;
                        kv.second.lastGpuSkinnedFrame = 0u;
                        kv.second.lastGpuSkinnedPoseHash = 0u;
                    }
                    sSkinnedOutputArenaTotalVerts = 0u;
                    sSkinnedOutputArenaDeadVerts = 0u;
                    sSkinnedOutputFreeSpans.clear();
                    sFas18Telemetry.riggedArenaCompactionsTotal.fetch_add(1u, std::memory_order_relaxed);
                }
            }
            else if (highSkinnedOutputFragmentation)
            {
                invalidateHeldAvatarOutputs();
                firedodo_d3d12_avatar_proxy::AnimatedAvatarProxyManager::instance()
                    .invalidateSkinnedOutputSlotsMainThread();
                noteRigArenaDisruption(frameNum); // Round 24: dropout reason
                ++sHardCompactGate.outputResets; // Round 25
                // Lossless live SkinnedOutputArena repack: bind-pose verts/indices stay intact (zero CPU re-upload),
                // and GPU compute re-skins active slices into tight contiguous spans on demand.
                for (auto& kv : sRiggedSliceCache)
                {
                    kv.second.skinnedArenaGeneration = 0u;
                    kv.second.persistentSkinnedVertCount = 0u;
                    kv.second.lastGpuSkinnedFrame = 0u;
                    kv.second.lastGpuSkinnedPoseHash = 0u;
                }
                sSkinnedOutputArenaTotalVerts = 0u;
                sSkinnedOutputArenaDeadVerts = 0u;
                sSkinnedOutputFreeSpans.clear();
                sFas18Telemetry.riggedArenaCompactionsTotal.fetch_add(1u, std::memory_order_relaxed);
            }
            // Request lossless CopyBufferRegion GPU shrink to current trimmed arena high-water mark (0 dropped avatar frames!).
            if (!compactedLiveRiggedBindOnGpu)
            {
                firedodoRequestRiggedArenaGpuShrink(
                    sRiggedBindArenaTotalVerts,
                    sRiggedBindArenaTotalIndices,
                    sSkinnedOutputArenaTotalVerts);
            }
            sLastRiggedGpuShrinkReqFrame = frameNum;
            sRiggedGpuSlackFrames = 0u;
            sLastRiggedArenaCompactFrame = frameNum;
        }
        // Round 25: hard compaction gate since the last line (runs, own-avatar requests, denied
        // frames by reason, skinned-output-only resets) and the bind arena now.
        // Round 26: and frames denied by the minimum interval, the own avatar's failed bind
        // allocations with the largest requested span.
        // Round 37: and the setting FiredodoRiggedBindCopyUnderPressure, optional bind copies run or
        // denied for VRAM, the tight-budget frames, and the skinned output arena (live share, dead and
        // total vertices, largest free span).
        // Round 38: and frames a due copy waited for the worker's buffers, copies that created
        // them here after waiting, and the own avatar's allocations from its reserve.
        if (sGeometryBudgetTight) ++sHardCompactGate.tightFrames;
        if ((sHardCompactGate.runs | sHardCompactGate.selfRequests | sHardCompactGate.deniedSmallReclaim |
             sHardCompactGate.deniedBackoff | sHardCompactGate.deniedInterval | sHardCompactGate.outputResets |
             sHardCompactGate.selfBindFails | sHardCompactGate.optionalRuns | sHardCompactGate.copyDeniedBudget |
             sHardCompactGate.awaitBuffers | sHardCompactGate.awaitFallbacks | sHardCompactGate.selfReserveAllocs) != 0u &&
            (sHardCompactGate.lastLogFrame == 0u || frameNum - sHardCompactGate.lastLogFrame >= 600u))
        {
            const U32 liveBindVertsNow = sRiggedBindArenaTotalVerts - std::min(sRiggedBindArenaTotalVerts, sRiggedBindArenaDeadVerts);
            const U32 liveBindIndicesNow = sRiggedBindArenaTotalIndices - std::min(sRiggedBindArenaTotalIndices, sRiggedBindArenaDeadIndices);
            const U32 liveSkinnedVertsNow =
                sSkinnedOutputArenaTotalVerts - std::min(sSkinnedOutputArenaTotalVerts, sSkinnedOutputArenaDeadVerts);
            const ArenaAvailMetrics bindVertAvailNow = computeArenaAvail(
                sRiggedBindFreeVertSpans, sRiggedBindArenaTotalVerts, effBindVertCap, frameNum);
            const ArenaAvailMetrics skinnedAvailNow = computeArenaAvail(
                sSkinnedOutputFreeSpans, sSkinnedOutputArenaTotalVerts, effSkinnedCap, frameNum);
            LL_INFOS("Firedodo") << "D3D12RiggedCompactGate frame=" << frameNum
                << " frames=" << (sHardCompactGate.lastLogFrame != 0u ? frameNum - sHardCompactGate.lastLogFrame : 0u)
                << " tightFrames=" << sHardCompactGate.tightFrames
                << " headroomMB=" << (sGeometryHeadroomBytes != ~0ull ? static_cast<S64>(sGeometryHeadroomBytes >> 20u) : -1)
                << " copyUnderPressure=" << bindCopyUnderPressure
                << " optionalRuns=" << sHardCompactGate.optionalRuns
                << " copyDeniedBudget=" << sHardCompactGate.copyDeniedBudget
                << " copyNewMB=" << (bindCopyNewBytes >> 20u)
                << " awaitBuffers=" << sHardCompactGate.awaitBuffers
                << " awaitFallbacks=" << sHardCompactGate.awaitFallbacks
                << " copyHeldMB=" << (bindCopyHeldBytes >> 20u)
                << " selfReserveAllocs=" << sHardCompactGate.selfReserveAllocs
                << " runs=" << sHardCompactGate.runs
                << " selfRequests=" << sHardCompactGate.selfRequests
                << " deniedSmallReclaim=" << sHardCompactGate.deniedSmallReclaim
                << " deniedBackoff=" << sHardCompactGate.deniedBackoff
                << " deniedInterval=" << sHardCompactGate.deniedInterval
                << " outputResets=" << sHardCompactGate.outputResets
                << " selfBindFails=" << sHardCompactGate.selfBindFails
                << " selfMaxWantVerts=" << sHardCompactGate.selfMaxWantVerts
                << " selfMaxWantIndices=" << sHardCompactGate.selfMaxWantIndices
                << " liveVertsPct=" << (static_cast<U64>(liveBindVertsNow) * 100u / effBindVertCap)
                << " deadVerts=" << sRiggedBindArenaDeadVerts
                << " liveIndicesPct=" << (static_cast<U64>(liveBindIndicesNow) * 100u / effBindIdxCap)
                << " deadIndices=" << sRiggedBindArenaDeadIndices
                << " bindMaxFreeVerts=" << bindVertAvailNow.maxContig
                << " skinnedLivePct=" << (static_cast<U64>(liveSkinnedVertsNow) * 100u / effSkinnedCap)
                << " skinnedDeadVerts=" << sSkinnedOutputArenaDeadVerts
                << " skinnedTotalVerts=" << sSkinnedOutputArenaTotalVerts
                << " skinnedMaxFreeVerts=" << skinnedAvailNow.maxContig << LL_ENDL;
            sHardCompactGate = {};
            sHardCompactGate.lastLogFrame = frameNum;
        }

        // Fas 19 (P0.1): Sustained GPU slack shrink detector with 1.5x+96 MiB margin & plateau guard
        // so an arena at its minimum 16 MiB-aligned target never repeats 180-frame wipes.
        auto shouldRunSlackShrink = [&](
            U64 curGpuCapBytes,
            U64 curLiveBytes,
            U32& slackFrames,
            U32& lastReqFrame,
            U64& lastAttemptedCapBytes,
            U64& lastAttemptedLiveBytes,
            const auto& deferShrink) noexcept -> bool
        {
            constexpr U64 kGpuArenaMinSlackCapBytes = 192ULL * 1024ULL * 1024ULL;
            constexpr U64 kGpuArenaMinSlackBytes = 128ULL * 1024ULL * 1024ULL;
            constexpr U64 kGpuArenaMinSlackHeadroomBytes = 96ULL * 1024ULL * 1024ULL;
            constexpr U64 kGpuArenaRetriggerDeltaBytes = 32ULL * 1024ULL * 1024ULL;
            constexpr U32 kGpuArenaMinSlackFrames = 60u;
            if (curGpuCapBytes != lastAttemptedCapBytes)
            {
                lastAttemptedCapBytes = 0u;
                lastAttemptedLiveBytes = 0u;
            }
            if (curGpuCapBytes < kGpuArenaMinSlackCapBytes ||
                curLiveBytes * 2ULL >= curGpuCapBytes ||
                (curGpuCapBytes - curLiveBytes) < kGpuArenaMinSlackBytes ||
                curGpuCapBytes < (curLiveBytes * 3ULL / 2ULL) + kGpuArenaMinSlackHeadroomBytes)
            {
                slackFrames = 0u;
                return false;
            }
            ++slackFrames;
            if (slackFrames < kGpuArenaMinSlackFrames || frameNum < lastReqFrame + 180u)
            {
                return false;
            }
            const bool samePlateau = lastAttemptedCapBytes != 0u &&
                curGpuCapBytes == lastAttemptedCapBytes &&
                (curLiveBytes + kGpuArenaRetriggerDeltaBytes) >= lastAttemptedLiveBytes;
            if (!samePlateau && deferShrink(curLiveBytes))
            {
                // Keep a due candidate ready for the next frame's budget sample.
                slackFrames = kGpuArenaMinSlackFrames;
                return false;
            }
            slackFrames = 0u;
            lastReqFrame = frameNum;
            if (samePlateau)
            {
                return false;
            }
            lastAttemptedCapBytes = curGpuCapBytes;
            lastAttemptedLiveBytes = curLiveBytes;
            return true;
        };

        const U32 curLiveStaticVerts =
            (sStaticArenaTotalVerts > sStaticArenaDeadVerts) ? (sStaticArenaTotalVerts - sStaticArenaDeadVerts) : 0u;
        const U32 curLiveStaticIndices =
            (sStaticArenaTotalIndices > sStaticArenaDeadIndices) ? (sStaticArenaTotalIndices - sStaticArenaDeadIndices) : 0u;
        const U64 curLiveStaticBytes =
            static_cast<U64>(curLiveStaticVerts) * sizeof(D3D12NativeSceneVertex) +
            static_cast<U64>(curLiveStaticIndices) * sizeof(U32);
        const U64 curGpuStaticCapBytes = sFas19Telemetry.staticArenaGpuCapBytesLastFrame.load(std::memory_order_relaxed);
        if (shouldRunSlackShrink(
                curGpuStaticCapBytes,
                curLiveStaticBytes,
                sStaticGpuSlackFrames,
                sLastStaticGpuShrinkReqFrame,
                sLastStaticShrinkAttemptedCapBytes,
                sLastStaticShrinkAttemptedLiveBytes,
                [&](U64) noexcept { return isCameraMovingForBudget; }))
        {
            bool compactedOnGpu = false;
            if (sStaticArenaDeadVerts > 0u || sStaticArenaDeadIndices > 0u)
            {
                compactedOnGpu = runStaticArenaGpuCompactionOrFallback(false);
            }
            if (!compactedOnGpu)
            {
                firedodoRequestStaticArenaGpuShrink(curLiveStaticVerts, curLiveStaticIndices);
            }
        }

        const U32 curLiveBindVerts =
            (sRiggedBindArenaTotalVerts > sRiggedBindArenaDeadVerts) ? (sRiggedBindArenaTotalVerts - sRiggedBindArenaDeadVerts) : 0u;
        const U32 curLiveRiggedIndices =
            (sRiggedBindArenaTotalIndices > sRiggedBindArenaDeadIndices) ? (sRiggedBindArenaTotalIndices - sRiggedBindArenaDeadIndices) : 0u;
        const U32 curLiveSkinnedVerts =
            (sSkinnedOutputArenaTotalVerts > sSkinnedOutputArenaDeadVerts) ? (sSkinnedOutputArenaTotalVerts - sSkinnedOutputArenaDeadVerts) : 0u;
        const U64 curLiveRiggedBytes =
            static_cast<U64>(curLiveBindVerts) * sizeof(GpuRiggedBindVertex64) +
            static_cast<U64>(curLiveRiggedIndices) * sizeof(U32) +
            static_cast<U64>(curLiveSkinnedVerts) * (sizeof(D3D12NativeSceneVertex) + sizeof(float) * 4u);
        const U64 curGpuRiggedCapBytes = sFas19Telemetry.riggedArenaGpuCapBytesLastFrame.load(std::memory_order_relaxed);
        if (shouldRunSlackShrink(
                curGpuRiggedCapBytes,
                curLiveRiggedBytes,
                sRiggedGpuSlackFrames,
                sLastRiggedGpuShrinkReqFrame,
                sLastRiggedShrinkAttemptedCapBytes,
                sLastRiggedShrinkAttemptedLiveBytes,
                [&](U64 liveBytes) noexcept
                {
                    return isCameraMovingForBudget ||
                        (liveBytes != 0u &&
                         firedodo_d3d12_cutover::firedodoShouldDeferRiggedArenaSlackShrink(
                             &FiredodoRenderBridge::getInstance()));
                }))
        {
            coalesceRetiredRiggedArenaSpansImpl(sRiggedBindFreeVertSpans, frameNum);
            coalesceRetiredRiggedArenaSpansImpl(sRiggedBindFreeIdxSpans, frameNum);
            coalesceRetiredRiggedArenaSpansImpl(sSkinnedOutputFreeSpans, frameNum);
            trimTrailingFreeRiggedArenaSpansImpl(sRiggedBindFreeVertSpans, sRiggedBindArenaTotalVerts, sRiggedBindArenaDeadVerts, frameNum);
            trimTrailingFreeRiggedArenaSpansImpl(sRiggedBindFreeIdxSpans, sRiggedBindArenaTotalIndices, sRiggedBindArenaDeadIndices, frameNum);
            trimTrailingFreeRiggedArenaSpansImpl(sSkinnedOutputFreeSpans, sSkinnedOutputArenaTotalVerts, sSkinnedOutputArenaDeadVerts, frameNum);
            if (curLiveBindVerts == 0u && curLiveRiggedIndices == 0u && curLiveSkinnedVerts == 0u &&
                (sRiggedBindArenaDeadVerts > 0u || sRiggedBindArenaDeadIndices > 0u || sSkinnedOutputArenaDeadVerts > 0u))
            {
                sRiggedBindArenaTotalVerts = 0u;
                sRiggedBindArenaTotalIndices = 0u;
                sRiggedBindArenaDeadVerts = 0u;
                sRiggedBindArenaDeadIndices = 0u;
                sRiggedBindFreeVertSpans.clear();
                sRiggedBindFreeIdxSpans.clear();
                sSkinnedOutputArenaTotalVerts = 0u;
                sSkinnedOutputArenaDeadVerts = 0u;
                sSkinnedOutputFreeSpans.clear();
                ++sRiggedBindArenaGeneration;
                if (sRiggedBindArenaGeneration == 0u) ++sRiggedBindArenaGeneration;
                firedodo_rigged_async_pack::RiggedAsyncPacker::instance().cancelAllAndAdvanceEpoch();
                sFas18Telemetry.riggedArenaCompactionsTotal.fetch_add(1u, std::memory_order_relaxed);
                sLastRiggedArenaCompactFrame = frameNum;
            }
            firedodoRequestRiggedArenaGpuShrink(
                sRiggedBindArenaTotalVerts,
                sRiggedBindArenaTotalIndices,
                sSkinnedOutputArenaTotalVerts);
        }
    }
    }

    void SceneGBufferRecorder::pruneStaticAndRiggedSliceCaches()
    {
    const auto asyncRiggedPackEnv = firedodo_rigged_async_pack::queryAsyncRiggedPackEnvOverride();
    asyncRiggedPackAllowedForRemote =
        firedodo_rigged_async_pack::shouldUseAsyncRiggedPack(
            gHeadlessClient,
            false,
            gSnapshot || gCubeSnapshot || riggedBindProbe != nullptr || riggedImpostorProbe != nullptr,
            asyncRiggedPackEnv);
    static thread_local bool sStaticSlicesEvictedSinceObjPrune = false;
    static thread_local U32 sLastObjSliceKeysPruneFrame = 0u;
    static thread_local S32 sLastObjSliceKeysPruneDeadCount = -1;
    const U32 prunePhase = frameNum & 63u;
    if (frameNum != sLastSliceCachePruneFrame)
    {
        sLastSliceCachePruneFrame = frameNum;
        const U64 arenaSliceMaxAgeFrames = sGeometryBudgetTight ? 180u :
            (staticVboSliceCache.size() > 24576u ? 300u : 600u);
        const U64 dynamicSliceMaxAgeFrames = sGeometryBudgetTight ? 180u :
            (staticVboSliceCache.size() > 8192u ? 300u : 600u);
        static thread_local std::size_t staticBucket = 0u;
        static thread_local std::vector<std::uint64_t> sPrunedStaticSliceVboSerials;
        sPrunedStaticSliceVboSerials.clear();
        pruneCacheBuckets(staticVboSliceCache, staticBucket, [&](auto& entry) {
            auto& slice = entry.second;
            const U64 maxAge = slice.arenaGeneration == sStaticArenaGeneration
                ? arenaSliceMaxAgeFrames : dynamicSliceMaxAgeFrames;
            if (slice.lastUsedFrame + maxAge >= frameNum) return false;
            if (slice.vboSerial != 0u) sPrunedStaticSliceVboSerials.push_back(slice.vboSerial);
            noteStaticArenaSliceDead(slice);
            onEvictingStaticSlice(slice, false);
            sSliceKeyToMultiLodMap.erase(entry.first);
            retainSliceBuffersIfQueuedThisFrame(slice);
            releaseStaticSliceHeapBytes(slice);
            staticVboSliceCache.erase(entry.first);
            sStaticSlicesEvictedSinceObjPrune = true;
            return true;
        });
        if (!sPrunedStaticSliceVboSerials.empty() && !sRetainedSpatialGroupCache.empty())
        {
            std::lock_guard<std::mutex> rgLock(sRetainedSpatialGroupMutex);
            for (std::uint64_t evSer : sPrunedStaticSliceVboSerials)
            {
                auto itRetV = sVboSerialToRetainedSgs.find(evSer);
                if (itRetV == sVboSerialToRetainedSgs.end()) continue;
                for (const LLSpatialGroup* invSg : itRetV->second)
                {
                    sRetainedGroupRejectCooldown.erase(invSg);
                    sRetainedGroupTexMatCache.erase(invSg);
                    sRetainedSpatialGroupCache.erase(invSg);
                }
            }
        }
        if (sStaticSliceLineage.size() > staticVboSliceCache.size() * 2u + 1024u)
        {
            static thread_local std::size_t lineageBucket = 0u;
            pruneCacheBuckets(sStaticSliceLineage, lineageBucket, [&](const auto& entry) {
                if (staticVboSliceCache.contains(entry.second.lastSliceKey)) return false;
                sStaticSliceLineage.erase(entry.first);
                return true;
            });
        }
        const U64 riggedArenaMaxAgeFrames = sGeometryBudgetTight ? 30u :
            (sRiggedSliceCache.size() > 1024u ? 60u : 120u);
        const U64 riggedDynamicMaxAgeFrames = (sRiggedSliceCache.size() > 1024u) ? 30u : 90u;
        static thread_local std::size_t riggedBucket = 0u;
        pruneCacheBuckets(sRiggedSliceCache, riggedBucket, [&](auto& entry) {
            U64 rMaxAge = (entry.second.riggedArenaGeneration == sRiggedBindArenaGeneration &&
                           entry.second.emittedIndexCount >= 3u)
                ? riggedArenaMaxAgeFrames
                : riggedDynamicMaxAgeFrames;
            if (entry.second.isSelfOwner)
            {
                rMaxAge = std::max<U64>(rMaxAge, 1800u);
            }
            const bool off3DExpired =
                !entry.second.isSelfOwner &&
                (entry.second.ownerAvatarLocalId != 0u && !sLive3DAvatarLocalIds.contains(entry.second.ownerAvatarLocalId)) &&
                (frameNum > entry.second.lastLive3DFrame + 16u);
            // The current avatar decisions are built later in the scene. The
            // crowd sweep also checks the current owner and the retention budget.
            const bool keepBakeBind = off3DExpired && hasRecentImpostorBindBake(entry.second);
            if (!keepBakeBind && (off3DExpired || entry.second.lastUsedFrame + rMaxAge < frameNum))
            {
                rememberBindRetirement(entry.first, entry.second,
                    off3DExpired ? unleasedBindReason(entry.second) : RiggedBindMiss::Expired);
                noteRiggedBindArenaSliceDead(entry.second, entry.second.lastUsedFrame, true);
                releaseRiggedSliceHeapBytes(entry.second);
                sRiggedSliceCache.erase(entry.first);
                bumpRiggedSliceEraseEpoch();
                return true;
            }
            return false;
        });
    }
    if (prunePhase == 20u)
    {
        if (sClassicPartLastSliceKey.size() > sRiggedSliceCache.size() + 256u)
        {
            for (auto itCp = sClassicPartLastSliceKey.begin(); itCp != sClassicPartLastSliceKey.end();)
            {
                if (sRiggedSliceCache.find(itCp->second.lastSliceKey) == sRiggedSliceCache.end())
                {
                    itCp = sClassicPartLastSliceKey.erase(itCp);
                }
                else
                {
                    ++itCp;
                }
            }
        }
        if (sVboSerialToRiggedSliceKeys.size() > sRiggedSliceCache.size() + 256u)
        {
            for (auto itSer = sVboSerialToRiggedSliceKeys.begin(); itSer != sVboSerialToRiggedSliceKeys.end();)
            {
                auto& sKeys = itSer->second;
                std::size_t writeIdx = 0u;
                for (std::uint64_t k : sKeys)
                {
                    if (sRiggedSliceCache.find(k) != sRiggedSliceCache.end())
                    {
                        sKeys[writeIdx++] = k;
                    }
                }
                if (writeIdx == 0u)
                {
                    itSer = sVboSerialToRiggedSliceKeys.erase(itSer);
                }
                else
                {
                    sKeys.resize(writeIdx);
                    ++itSer;
                }
            }
        }
        coalesceRetiredRiggedArenaSpansImpl(sRiggedBindFreeVertSpans, frameNum);
        coalesceRetiredRiggedArenaSpansImpl(sRiggedBindFreeIdxSpans, frameNum);
        coalesceRetiredRiggedArenaSpansImpl(sSkinnedOutputFreeSpans, frameNum);
        trimTrailingFreeRiggedArenaSpansImpl(
            sRiggedBindFreeVertSpans,
            sRiggedBindArenaTotalVerts,
            sRiggedBindArenaDeadVerts,
            frameNum);
        trimTrailingFreeRiggedArenaSpansImpl(
            sRiggedBindFreeIdxSpans,
            sRiggedBindArenaTotalIndices,
            sRiggedBindArenaDeadIndices,
            frameNum);
        trimTrailingFreeRiggedArenaSpansImpl(
            sSkinnedOutputFreeSpans,
            sSkinnedOutputArenaTotalVerts,
            sSkinnedOutputArenaDeadVerts,
            frameNum);
        for (auto itPal = sPersistentBonePaletteHistory.begin(); itPal != sPersistentBonePaletteHistory.end();)
        {
            if (itPal->second.lastFrameNum + 120u < frameNum)
            {
                itPal = sPersistentBonePaletteHistory.erase(itPal);
            }
            else
            {
                ++itPal;
            }
        }
        for (auto itRigObj = sCachedRiggedObjectFaces.begin(); itRigObj != sCachedRiggedObjectFaces.end();)
        {
            if (itRigObj->second.lastUsedFrame + 120u < frameNum)
            {
                itRigObj = sCachedRiggedObjectFaces.erase(itRigObj);
            }
            else
            {
                ++itRigObj;
            }
        }
        if (sCachedRiggedObjectFaces.empty() || sVboSerialToRiggedObjKeys.size() > 2048u)
        {
            sVboSerialToRiggedObjKeys.clear();
            for (const auto& kvRigObj : sCachedRiggedObjectFaces)
            {
                for (const CachedRiggedLiveFaceStamp& fs : kvRigObj.second.liveFaceStamps)
                {
                    if (fs.expectedVbSerial != 0u)
                    {
                        auto& vec = sVboSerialToRiggedObjKeys[fs.expectedVbSerial];
                        if (std::find(vec.begin(), vec.end(), kvRigObj.first) == vec.end())
                        {
                            vec.push_back(kvRigObj.first);
                        }
                    }
                }
            }
        }
    }
    if (prunePhase == 40u && (!isCameraMovingForBudget || lastObjectSliceKeys.size() > 24576u))
    {
        const S32 curDeadObjCount = static_cast<S32>(gObjectList.mNumDeadObjects);
        const bool needObjSliceKeySweep =
            sStaticSlicesEvictedSinceObjPrune ||
            curDeadObjCount != sLastObjSliceKeysPruneDeadCount ||
            frameNum < sLastObjSliceKeysPruneFrame ||
            (frameNum - sLastObjSliceKeysPruneFrame) >= 256u;
        if (needObjSliceKeySweep)
        {
            sStaticSlicesEvictedSinceObjPrune = false;
            sLastObjSliceKeysPruneFrame = frameNum;
            sLastObjSliceKeysPruneDeadCount = curDeadObjCount;
            for (auto itObj = lastObjectSliceKeys.begin(); itObj != lastObjectSliceKeys.end();)
            {
                LLViewerObject* liveObj = itObj->second.objectId.notNull()
                    ? gObjectList.findObject(itObj->second.objectId)
                    : nullptr;
                bool anyLive = (liveObj != nullptr && !liveObj->isDead());
                if (anyLive)
                {
                    anyLive = false;
                    for (std::uint64_t k : itObj->second.sliceKeys)
                    {
                        if (staticVboSliceCache.find(k) != staticVboSliceCache.end())
                        {
                            anyLive = true;
                            break;
                        }
                    }
                }
                if (!anyLive)
                {
                    invalidateDrawableStampForObjKey64(itObj->first);
                    itObj = lastObjectSliceKeys.erase(itObj);
                }
                else
                {
                    ++itObj;
                }
            }
        }
    }
    }
} // namespace firedodo_d3d12_scene
