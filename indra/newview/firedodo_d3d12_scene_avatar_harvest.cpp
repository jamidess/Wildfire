// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_avatar_harvest.cpp
 * @brief Step 2B system avatar mesh harvest and crowd avatar impostor/3D loop (M4f).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_scene_gbuffer_recorder_internal.h"
#include "firedodo_d3d12_avatar_impostor_policy_internal.h"
#include "firedodo_d3d12_avatar_outfit_hold_policy_internal.h"
#include "firedodo_d3d12_hybrid_impostor_policy_internal.h"
#include "firedodo_d3d12_animated_avatar_proxy_manager.h"
#include "firedodo_d3d12_rigged_async_pack_internal.h"
#include "llframetimer.h"
#include <cstring>
#include <mutex>
#include <sstream>
#include <string>

namespace firedodo_d3d12_scene
{
    bool hasPreviousMainAvatarMesh(const FrameAvatarDecisionEntry& dec, U32 frame);
    const std::vector<std::uint16_t>& reservedImpostorBakeOrder() noexcept;
    U32 loadFirstBakeWork(const FrameAvatarDecisionEntry& dec, U32 frame, U64 outfit,
                          U64 generation, bool& preparing, bool& readyToGather);
    void saveFirstBakeWork(const FrameAvatarDecisionEntry& dec, U32 frame, U32 start,
                           U32 next, bool preparing, bool readyToGather, const char* phase, U32 worked);
    bool hasFirstBakeWorkLease(const FrameAvatarDecisionEntry& dec, U32 frame) noexcept;
    bool holdsStagedFirstBakeSeat(const FrameAvatarDecisionEntry& dec, U32 frame) noexcept; // crowd_prepass.cpp
    void resetAvatarProxyCrossfadeState(U64 uuidLo, U64 uuidHi, std::uint8_t cov255) noexcept; // crowd_prepass.cpp
    bool retainsStagedFirstBakeBinds(const FrameAvatarDecisionEntry& dec, U32 frame) noexcept; // crowd_prepass.cpp
    bool rigSliceOwnerKeepsNear3D(const FrameAvatarDecisionEntry& owner, U32 frame) noexcept; // slice_cache.cpp
    bool isReplacedRigSlice(U32 sliceLive3DFrame, U32 ownerNewestLive3DFrame) noexcept; // slice_cache.cpp
    void noteRigOwnerSliceRetired(U32 owner, U32 frame); // slice_cache.cpp
    void noteStartedImpostorBake(const FrameAvatarDecisionEntry& dec) noexcept;
    void noteFirstImpostorBakeGate(const FrameAvatarDecisionEntry& dec, U32 frame,
                                  const char* gate, U32 draws, U32 slot, U32 epoch,
                                  U32 blockedObject, S32 blockedFace, S32 drawableFaces, S32 authoredFaces,
                                  const char* detail = nullptr);
    void noteAvatarRepresentationReason(U32 decisionIndex, U32 frame, const char* reason);

    namespace
    {
        // Round 33: a Step2aCpuScope that can also stop before its scope ends, for the parts of
        // bodyTime that share variables with the code after them.
        struct BodyStageTimer
        {
            double* elapsed;
            ClubClock::time_point start;
            explicit BodyStageTimer(double* output) noexcept
                : elapsed(output), start(output ? ClubClock::now() : ClubClock::time_point{})
            {
            }
            BodyStageTimer(const BodyStageTimer&) = delete;
            BodyStageTimer& operator=(const BodyStageTimer&) = delete;
            void stop() noexcept
            {
                if (elapsed)
                {
                    *elapsed += std::chrono::duration<double, std::milli>(ClubClock::now() - start).count();
                    elapsed = nullptr;
                }
            }
            ~BodyStageTimer()
            {
                stop();
            }
        };

        // Round 33: FIREDODO_D3D12_VERIFY_BODY_HASH_MEMO=1 recomputes every reused morph hash of a
        // classic body part. A mismatch would mean that a morph wrote the vertex arrays without
        // moving the mesh's vertex write epoch; it is logged (the first 32) and the recomputed hash
        // is used. A summary line follows every 4096 checks. Off by default; the fixtures and the
        // smoke runs turn it on.
        bool verifyBodyHashMemoEnabled() noexcept
        {
            static const bool sEnabled = [] {
                const char* env = std::getenv("FIREDODO_D3D12_VERIFY_BODY_HASH_MEMO");
                return env && env[0] == '1' && env[1] == '\0';
            }();
            return sEnabled;
        }

        std::uint64_t checkReusedBodyMorphHash(std::uint64_t reused, std::uint64_t recomputed, S32 meshId, U32 numVerts)
        {
            static std::atomic<U64> sChecks{0u};
            static std::atomic<U64> sMismatches{0u};
            if (recomputed == 0u) recomputed = 1ULL;
            const U64 checks = sChecks.fetch_add(1u, std::memory_order_relaxed) + 1u;
            if (recomputed != reused)
            {
                const U64 mismatches = sMismatches.fetch_add(1u, std::memory_order_relaxed) + 1u;
                if (mismatches <= 32u)
                {
                    LL_WARNS("Firedodo") << "[D3D12BodyHashMemo] mismatch meshId=" << meshId << " verts=" << numVerts
                                         << " checks=" << checks << " mismatches=" << mismatches << LL_ENDL;
                }
            }
            if ((checks % 4096u) == 0u)
            {
                LL_INFOS("Firedodo") << "[D3D12BodyHashMemo] checks=" << checks
                                     << " mismatches=" << sMismatches.load(std::memory_order_relaxed) << LL_ENDL;
            }
            return recomputed;
        }

        bool isFaceIntentionallyHidden(const LLViewerObject* obj, const LLFace* face, S32 fi) noexcept
        {
            const LLTextureEntry* te = face ? face->getTextureEntry() : nullptr;
            if (!te && obj != nullptr)
            {
                const S32 rawTeOffset = face ? face->getTEOffset() : fi;
                const U8 teIdx = (rawTeOffset >= 0 && rawTeOffset < static_cast<S32>(obj->getNumTEs()))
                    ? static_cast<U8>(rawTeOffset)
                    : static_cast<U8>(fi);
                te = obj->getTE(teIdx);
            }
            const LLGLTFMaterial* gm = te
                ? sanitizeLiveGltfMat(te->getGLTFRenderMaterial() ? te->getGLTFRenderMaterial() : te->getGLTFMaterial())
                : nullptr;
            if (gm != nullptr)
            {
                const bool pbrIsMask = (gm->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_MASK);
                const bool pbrIsBlend = (gm->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND);
                if (pbrIsBlend && gm->mBaseColor.mV[3] < 0.004f)
                {
                    return true;
                }
                if (pbrIsMask && gm->mBaseColor.mV[3] < std::clamp(gm->mAlphaCutoff, 0.01f, 0.99f))
                {
                    return true;
                }
                if ((pbrIsMask || pbrIsBlend) &&
                    isBuiltInInvisibleTexId(gm->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR]))
                {
                    return true;
                }
                return false;
            }
            if (te ? te->getColor().mV[3] < 0.004f : face && face->getFaceColor().mV[3] < 0.004f)
            {
                return true;
            }
            const LLMaterial* legacyMat = te ? te->getMaterialParams().get() : nullptr;
            const bool usesAlpha = !legacyMat || legacyMat->getDiffuseAlphaMode() != LLMaterial::DIFFUSE_ALPHA_MODE_NONE;
            if (const LLViewerTexture* primTex = face ? face->getTexture() : nullptr)
            {
                if (primTex->getID() == IMG_INVISIBLE ||
                    (usesAlpha && isBuiltInInvisibleTexId(primTex->getID())))
                {
                    return true;
                }
            }
            if (te != nullptr &&
                (te->getID() == IMG_INVISIBLE ||
                 (usesAlpha && isBuiltInInvisibleTexId(te->getID()))))
            {
                return true;
            }
            return false;
        }

        bool expectsAttachmentFace(const LLVOVolume& object, const LLFace* face, S32 index)
        {
            const auto* volume = object.getVolume();
            if (!volume || index >= volume->getNumVolumeFaces() || index >= object.getNumTEs()) return false;
            const auto& surface = volume->peekVolumeFace(index);
            return surface.mNumVertices >= 3 && surface.mNumIndices >= 3 && !isFaceIntentionallyHidden(&object, face, index);
        }

        // Round 21: first-bake geometry focus. A few avatars whose first impostor
        // waits on attachment face VBOs get bounded priority in LLPipeline's drawable
        // and spatial-group rebuild queues, so one outfit completes instead of every
        // waiting outfit trickling through the shared 1.5 ms rebuild budget.
        struct FirstBakeFocusEntry
        {
            LLUUID id;
            U32 since = 0u;
            U32 lastSeen = 0u;
        };
        constexpr std::size_t kFirstBakeFocusSlots = 2u;
        constexpr U32 kFirstBakeFocusIdleFrames = 90u;
        constexpr U32 kFirstBakeFocusMaxDwellFrames = 1200u;
        constexpr U32 kFirstBakeFocusRetryCooldownFrames = 1800u;
        constexpr U32 kFirstBakeFocusStaleTimerFrames = 120u;
        std::mutex sFirstBakeFocusMutex;
        std::array<FirstBakeFocusEntry, kFirstBakeFocusSlots> sFirstBakeFocus{};
        std::unordered_map<LLUUID, U32> sFirstBakeFocusCooldown;
        std::atomic<U32> sFirstBakeFocusTimerFrame{0u};
        std::atomic<U32> sFirstBakeFocusCount{0u};

        // Round 22: off by default. The R21 live A/B showed no gain (face-vbo stops 424 vs 423,
        // 1 vs 7 first tiles within 60 s): the blocked faces lose their VBOs, they do not wait
        // in the build queue. FIREDODO_D3D12_FIRST_BAKE_FOCUS=1 re-enables it for A/B runs.
        bool firstBakeFocusEnabled() noexcept
        {
            static const bool sEnabled = [] {
                const char* env = std::getenv("FIREDODO_D3D12_FIRST_BAKE_FOCUS");
                return env && env[0] == '1' && env[1] == '\0';
            }();
            return sEnabled;
        }

        bool isFirstBakeFocusAdmitGate(const char* gate) noexcept
        {
            return gate && (!std::strcmp(gate, "face-vbo") || !std::strcmp(gate, "mesh-asset"));
        }

        // Gates that still mean the outfit is moving through geometry or rig upload.
        // Texture and simulator waits do not refresh the lease, so they expire.
        bool isFirstBakeFocusProgressGate(const char* gate) noexcept
        {
            static constexpr const char* kProgressGates[] = {
                "face-vbo", "mesh-asset", "cpu-time-slice", "preparing-outfit", "staged-ready",
                "awaiting-gpu", "body-awaits-outfit", "geometry-incomplete", "restage-evicted",
                "bind-upload-cap", "rig-not-ready"};
            if (!gate) return false;
            for (const char* progress : kProgressGates)
                if (!std::strcmp(gate, progress)) return true;
            return false;
        }

        void logFirstBakeFocus(const char* action, const FirstBakeFocusEntry& entry, U32 frame, const char* why)
        {
            LL_INFOS("Firedodo") << "D3D12FirstBakeFocus frame=" << frame << " action=" << action
                << " uuid=" << entry.id << " heldFrames=" << (frame - entry.since)
                << " reason=" << (why ? why : "none") << LL_ENDL;
        }

        // The callers below hold sFirstBakeFocusMutex.
        void publishFirstBakeFocusCountLocked() noexcept
        {
            U32 count = 0u;
            for (const auto& entry : sFirstBakeFocus)
                if (entry.id.notNull()) ++count;
            sFirstBakeFocusCount.store(count, std::memory_order_relaxed);
        }

        void expireFirstBakeFocusLocked(U32 frame)
        {
            for (auto& entry : sFirstBakeFocus)
            {
                if (entry.id.isNull()) continue;
                if (frame - entry.lastSeen > kFirstBakeFocusIdleFrames)
                {
                    logFirstBakeFocus("release", entry, frame, "idle");
                    entry = FirstBakeFocusEntry{};
                }
                else if (frame - entry.since > kFirstBakeFocusMaxDwellFrames)
                {
                    sFirstBakeFocusCooldown[entry.id] = frame;
                    logFirstBakeFocus("release", entry, frame, "max-dwell");
                    entry = FirstBakeFocusEntry{};
                }
            }
        }

        void releaseFirstBakeFocusLocked(const LLUUID& id, U32 frame, const char* why)
        {
            for (auto& entry : sFirstBakeFocus)
            {
                if (entry.id.notNull() && entry.id == id)
                {
                    logFirstBakeFocus("release", entry, frame, why);
                    entry = FirstBakeFocusEntry{};
                }
            }
        }

        void noteFirstBakeFocus(const LLUUID& id, U32 frame, const char* gate)
        {
            if (id.isNull() || !firstBakeFocusEnabled()) return;
            std::lock_guard<std::mutex> lock(sFirstBakeFocusMutex);
            sFirstBakeFocusTimerFrame.store(static_cast<U32>(LLFrameTimer::getFrameCount()),
                                            std::memory_order_relaxed);
            expireFirstBakeFocusLocked(frame);
            FirstBakeFocusEntry* freeEntry = nullptr;
            bool present = false;
            for (auto& entry : sFirstBakeFocus)
            {
                if (entry.id.notNull() && entry.id == id)
                {
                    if (isFirstBakeFocusProgressGate(gate)) entry.lastSeen = frame;
                    present = true;
                    break;
                }
                if (!freeEntry && entry.id.isNull()) freeEntry = &entry;
            }
            if (!present && freeEntry && isFirstBakeFocusAdmitGate(gate))
            {
                bool coolingDown = false;
                if (const auto cd = sFirstBakeFocusCooldown.find(id); cd != sFirstBakeFocusCooldown.end())
                {
                    coolingDown = frame - cd->second < kFirstBakeFocusRetryCooldownFrames;
                    if (!coolingDown) sFirstBakeFocusCooldown.erase(cd);
                }
                if (!coolingDown)
                {
                    *freeEntry = FirstBakeFocusEntry{id, frame, frame};
                    logFirstBakeFocus("admit", *freeEntry, frame, gate);
                }
            }
            if (sFirstBakeFocusCooldown.size() > 256u)
            {
                std::erase_if(sFirstBakeFocusCooldown, [frame](const auto& item) {
                    return frame - item.second >= kFirstBakeFocusRetryCooldownFrames;
                });
            }
            publishFirstBakeFocusCountLocked();
        }

        bool isFirstBakeFocusAvatarId(const LLUUID& id)
        {
            if (id.isNull() || sFirstBakeFocusCount.load(std::memory_order_relaxed) == 0u) return false;
            std::lock_guard<std::mutex> lock(sFirstBakeFocusMutex);
            for (const auto& entry : sFirstBakeFocus)
                if (entry.id.notNull() && entry.id == id) return true;
            return false;
        }

        std::size_t copyFirstBakeFocusAvatars(LLUUID* out, std::size_t cap) noexcept
        {
            if (!out || !cap || sFirstBakeFocusCount.load(std::memory_order_relaxed) == 0u) return 0u;
            const U32 now = static_cast<U32>(LLFrameTimer::getFrameCount());
            if (now - sFirstBakeFocusTimerFrame.load(std::memory_order_relaxed) > kFirstBakeFocusStaleTimerFrames)
                return 0u;
            std::lock_guard<std::mutex> lock(sFirstBakeFocusMutex);
            std::size_t count = 0u;
            for (const auto& entry : sFirstBakeFocus)
                if (entry.id.notNull() && count < cap) out[count++] = entry.id;
            return count;
        }

        bool requestColdOutfitFaceRebuild(LLVOVolume& object, U32 frame)
        {
            LLDrawable* drawable = object.mDrawable.get();
            if (!drawable || drawable->isDead()) return false;
            LLSpatialGroup* group = drawable->getSpatialGroup();
            if (group && (group->isDead() || !group->getSpatialPartition()))
            {
                group = nullptr;
            }
            if (drawable->isState(LLDrawable::IN_REBUILD_Q) &&
                (!group || group->hasState(LLSpatialGroup::IN_BUILD_Q1)))
            {
                return false;
            }
            // Keep repairs on the normal build queues, batched up to 8 objects/frame with
            // 180-frame per-object cooldown and deduplicated spatial-group dirtying so cold
            // linksets rebuild promptly without flooding LLPipeline's build queue.
            constexpr U32 kMaxColdFaceRepairsPerFrame = 8u;
            constexpr U32 kColdFaceRepairObjectCooldownFrames = 180u;
            // Round 21: focus avatars (at most kFirstBakeFocusSlots) get their own quota.
            constexpr U32 kMaxFocusColdFaceRepairsPerFrame = 32u;
            constexpr U32 kFocusColdFaceRepairObjectCooldownFrames = 60u;
            static thread_local U32 sRepairFrame = 0u;
            static thread_local U32 sRepairsThisFrame = 0u;
            static thread_local U32 sFocusRepairsThisFrame = 0u;
            static thread_local std::unordered_set<const LLSpatialGroup*> sRepairedGroupsThisFrame;
            static thread_local std::unordered_map<U64, U32> sRecentObjectRepairs;
            if (sRepairFrame != frame)
            {
                sRepairFrame = frame;
                sRepairsThisFrame = 0u;
                sFocusRepairsThisFrame = 0u;
                sRepairedGroupsThisFrame.clear();
            }
            const LLVOAvatar* ownerAvatar = object.getAvatar();
            const bool focusOwner = ownerAvatar && isFirstBakeFocusAvatarId(ownerAvatar->getID());
            U32& repairsUsed = focusOwner ? sFocusRepairsThisFrame : sRepairsThisFrame;
            if (repairsUsed >= (focusOwner ? kMaxFocusColdFaceRepairsPerFrame : kMaxColdFaceRepairsPerFrame))
                return false;
            const U32 objectCooldownFrames =
                focusOwner ? kFocusColdFaceRepairObjectCooldownFrames : kColdFaceRepairObjectCooldownFrames;
            const LLUUID& objId = object.getID();
            U64 idLo = 0u, idHi = 0u;
            std::memcpy(&idLo, objId.mData, 8u);
            std::memcpy(&idHi, objId.mData + 8u, 8u);
            const U64 objKey = (idLo ^ (idHi * 0x9e3779b97f4a7c15ULL))
                ? (idLo ^ (idHi * 0x9e3779b97f4a7c15ULL))
                : static_cast<U64>(reinterpret_cast<std::uintptr_t>(&object));
            if (auto it = sRecentObjectRepairs.find(objKey);
                it != sRecentObjectRepairs.end() && frame - it->second < objectCooldownFrames)
            {
                return false;
            }
            if (sRecentObjectRepairs.size() >= 1024u)
            {
                std::erase_if(sRecentObjectRepairs, [&](const auto& kv) {
                    return frame - kv.second >= kColdFaceRepairObjectCooldownFrames;
                });
                if (sRecentObjectRepairs.size() >= 1024u)
                {
                    sRecentObjectRepairs.clear();
                }
            }
            sRecentObjectRepairs[objKey] = frame;
            ++repairsUsed;
            if (!drawable->isState(LLDrawable::IN_REBUILD_Q))
            {
                gPipeline.markRebuild(drawable, LLDrawable::REBUILD_VOLUME);
            }
            if (group != nullptr &&
                !group->hasState(LLSpatialGroup::IN_BUILD_Q1) &&
                sRepairedGroupsThisFrame.insert(group).second)
            {
                group->setState(LLSpatialGroup::GEOM_DIRTY);
                gPipeline.markRebuild(group);
            }
            return true;
        }

        bool missingAnnouncedWorldAttachment(const LLVOAvatar& avatar)
        {
            for (const auto& [id, pointId] : avatar.mSimAttachments)
            {
                if (id.isNull()) continue;
                const auto point = avatar.mAttachmentPoints.find(pointId);
                if (point == avatar.mAttachmentPoints.end() || !point->second || point->second->getIsHUDAttachment())
                    continue;
                const auto& roots = point->second->mAttachedObjects;
                if (std::none_of(roots.begin(), roots.end(), [&](const auto& root) {
                        return root.notNull() && !root->isDead() &&
                            (root->getID() == id || root->getAttachmentItemID() == id);
                    })) return true;
            }
            return false;
        }
    } // namespace

    // Round 26: a face of an attachment that rebuildGeom leaves without a vertex buffer on
    // purpose: fully transparent without glow (it lands in no draw pool), or with the invisible
    // texture. Such a face is not missing geometry. Used by the near repair check, the appearance
    // inspection, the cold rigged pack check (crowd_prepass.cpp) and resumeD3D12Avatar3D.
    bool isAttachmentFaceIntentionallyHidden(const LLViewerObject* obj, const LLFace* face, S32 faceIndex) noexcept
    {
        if (!isFaceIntentionallyHidden(obj, face, faceIndex)) return false;
        const LLTextureEntry* te = face ? face->getTextureEntry() : nullptr;
        if (!te && obj != nullptr)
        {
            const S32 teIndex = face ? face->getTEOffset() : faceIndex;
            if (teIndex >= 0 && teIndex < static_cast<S32>(obj->getNumTEs())) te = obj->getTE(static_cast<U8>(teIndex));
        }
        return te == nullptr || te->getGlow() <= 0.f;
    }

    double firstBakeLateArrivalSceneSec() noexcept; // crowd_prepass.cpp

    namespace
    {
        // Round 22: clubs release remote clouds progressively, so a resident teleporting in
        // can count as loaded before the simulator's attachment list (AvatarAppearance
        // AttachmentBlock) or any attachment object has arrived. The first bake then captured
        // the bare system body ("Linden body" tiles with 3-7 draws, all for residents that
        // appeared ~100 s after the agent entered the region in the R21 Warehouse 21 run).
        // Hold such a late arrival's first bake while it has neither a list nor any world
        // attachment, up to a settle time after which it is treated as genuinely bare.
        // Avatars already present when the agent arrived are not held: their outfits stream
        // in with them, and the offline fixtures model exactly that. What counts as late
        // (>= 20 s and >= 900 frames in the region) is tracked in crowd_prepass.cpp.
        constexpr double kFirstBakeBareOutfitSettleSec = 30.0;

        bool firstBakeAttachmentDataUnsettled(const LLVOAvatar& avatar, double firstSeenSec, double nowSec)
        {
            if (avatar.isSelf() || avatar.isControlAvatar() || !avatar.mSimAttachments.empty()) return false;
            const double lateArrivalSec = firstBakeLateArrivalSceneSec();
            if (firstSeenSec <= 0.0 || lateArrivalSec <= 0.0 || firstSeenSec < lateArrivalSec)
            {
                return false;
            }
            bool anyWorldAttachment = false;
            for (const auto& [pointId, point] : avatar.mAttachmentPoints)
            {
                if (!point || point->getIsHUDAttachment()) continue;
                anyWorldAttachment = std::any_of(
                    point->mAttachedObjects.begin(), point->mAttachedObjects.end(), [](const auto& root) {
                        return root.notNull() && !root->isDead() && !root->isHUDAttachment();
                    });
                if (anyWorldAttachment) break;
            }
            return !anyWorldAttachment && nowSec - firstSeenSec < kFirstBakeBareOutfitSettleSec;
        }

        // Round 22 diagnostics for the face-vbo gate. R21 granted ~350 group rebuilds per
        // 2 s to its focus avatars, yet one object kept face 0 without a vertex buffer for
        // ~37 s and the blocker returned to objects that had already passed. Log, per
        // blocked object at most every 120 frames, the face/drawable/group state and whether
        // the object had a complete face set earlier (a lost VBO rather than one never built).
        struct FirstBakeFaceVboWatch
        {
            U32 firstBlockedFrame = 0u;
            U32 lastReadyFrame = 0u;
            U32 lastLogFrame = 0u;
            U32 blockedCount = 0u;
            U32 readyAfterBlockCount = 0u;
            S32 lastLod = -1;
        };
        thread_local std::unordered_map<U32, FirstBakeFaceVboWatch> sFirstBakeFaceVboWatch;

        void noteFirstBakeFaceVboReady(U32 objLocalId, U32 frame)
        {
            // Only objects that were blocked before are tracked, so this stays a cheap lookup.
            if (objLocalId == 0u || sFirstBakeFaceVboWatch.empty()) return;
            const auto it = sFirstBakeFaceVboWatch.find(objLocalId);
            if (it == sFirstBakeFaceVboWatch.end()) return;
            if (it->second.lastReadyFrame != frame) ++it->second.readyAfterBlockCount;
            it->second.lastReadyFrame = frame;
        }

        void noteFirstBakeFaceVboBlocked(U32 avLocalId, const LLVOVolume& vov, LLDrawable* drawable,
                                         const LLFace* face, S32 faceIndex, S32 drawableFaces,
                                         S32 authoredFaces, bool repairRequested, U32 frame)
        {
            const U32 objLocalId = static_cast<U32>(vov.getLocalID());
            if (objLocalId == 0u) return;
            if (sFirstBakeFaceVboWatch.size() >= 8192u) sFirstBakeFaceVboWatch.clear();
            auto& watch = sFirstBakeFaceVboWatch[objLocalId];
            if (watch.firstBlockedFrame == 0u) watch.firstBlockedFrame = frame;
            ++watch.blockedCount;
            const S32 lod = vov.getLOD();
            const S32 prevLod = watch.lastLod;
            watch.lastLod = lod;
            if (watch.lastLogFrame != 0u && frame - watch.lastLogFrame < 120u && prevLod == lod) return;
            watch.lastLogFrame = frame;

            const LLVolume* volume = vov.getVolume();
            const bool drawableLive = drawable != nullptr && !drawable->isDead();
            LLSpatialGroup* group = drawableLive ? drawable->getSpatialGroup() : nullptr;
            if (group && (group->isDead() || !group->getSpatialPartition())) group = nullptr;
            const F64 nowSec = LLFrameTimer::getElapsedSeconds();
            const F64 groupAgeSec = group ? nowSec - static_cast<F64>(group->mLastUpdateTime) : -1.0;
            LL_INFOS("Firedodo") << "D3D12FirstBakeFaceVbo frame=" << frame << " avatar=" << avLocalId
                << " object=" << objLocalId << " face=" << faceIndex
                << " drawableFaces=" << drawableFaces << " authoredFaces=" << authoredFaces
                << " hasFace=" << (face != nullptr)
                << " vb=" << (face && face->getVertexBuffer() ? 1 : 0)
                << " geom=" << (face ? static_cast<S32>(face->getGeomCount()) : -1)
                << " idx=" << (face ? static_cast<S32>(face->getIndicesCount()) : -1)
                << " lod=" << lod << " prevLod=" << prevLod
                << " detail=" << (volume ? volume->getDetail() : -1.f)
                << " mesh=" << vov.isMesh()
                << " meshLoaded=" << (volume && volume->isMeshAssetLoaded())
                << " rigged=" << vov.isRiggedMesh()
                << " rebuildVol=" << (drawableLive && drawable->isState(LLDrawable::REBUILD_VOLUME))
                << " rebuildGeom=" << (drawableLive && drawable->isState(LLDrawable::REBUILD_GEOMETRY))
                << " inRebuildQ=" << (drawableLive && drawable->isState(LLDrawable::IN_REBUILD_Q))
                << " group=" << (group != nullptr)
                << " groupDirty=" << (group && group->hasState(LLSpatialGroup::GEOM_DIRTY))
                << " groupMeshDirty=" << (group && group->hasState(LLSpatialGroup::MESH_DIRTY))
                << " inBuildQ1=" << (group && group->hasState(LLSpatialGroup::IN_BUILD_Q1))
                << " groupAgeSec=" << groupAgeSec
                << " groupBytes=" << (group ? group->mGeometryBytes : 0u)
                << " repairRequested=" << repairRequested
                << " blockedFrames=" << (frame - watch.firstBlockedFrame)
                << " blockedCount=" << watch.blockedCount
                << " readyAfterBlock=" << watch.readyAfterBlockCount
                << " readyAgo=" << (watch.lastReadyFrame ? static_cast<S32>(frame - watch.lastReadyFrame) : -1)
                << LL_ENDL;
        }

        thread_local U32 sFirstBakeUnitBudgetForTesting = 0u;
        thread_local const char* sFirstBakeIncompleteSubReason = nullptr;
        thread_local bool sFirstBakeStagingOnly = false;

        // Round 25: the first texture the current bake waited on (not resident, or below the
        // bake's minimum extent), reported with D3D12AvatarFirstBake gate=required-color.
        struct BakeTextureWait
        {
            LLUUID id;
            const char* site = nullptr;
            U32 slot = 0u;
            U32 residentExtent = 0u; // uploaded source extent of a world slot (0 = not resident)
            U32 waits = 0u;
            S32 discard = -1;
            S32 desired = -1;
            S32 raw = -1;
            S32 width = 0;
            S32 height = 0;
            S32 boost = -1;
            F32 vsize = 0.0f;
            bool fetched = false;
            bool fetching = false;
            bool missing = false;
            bool captured = false;
        };
        thread_local BakeTextureWait sBakeTextureWait;

        struct StagedUuidKeyHash
        {
            std::size_t operator()(const firedodo_step2a_cache::AvatarUuidKey& k) const noexcept
            {
                std::uint64_t h = k.lo ^ (k.hi * 0x9e3779b97f4a7c15ULL);
                h ^= h >> 33u;
                h *= 0xff51afd7ed558ccdULL;
                h ^= h >> 33u;
                return static_cast<std::size_t>(h);
            }
        };

        struct StagedVbRangeKey
        {
            U64 vboSerial = 0u;
            U32 vboEpoch = 0u;
            U32 vStart = 0u;
            U32 vEnd = 0u;
            bool operator==(const StagedVbRangeKey& o) const noexcept
            {
                return vboSerial == o.vboSerial && vboEpoch == o.vboEpoch &&
                       vStart == o.vStart && vEnd == o.vEnd;
            }
        };

        struct StagedVbRangeKeyHash
        {
            std::size_t operator()(const StagedVbRangeKey& k) const noexcept
            {
                std::uint64_t h = k.vboSerial ^ (static_cast<U64>(k.vboEpoch) * 0x9e3779b97f4a7c15ULL);
                h = (h ^ (static_cast<U64>(k.vStart) | (static_cast<U64>(k.vEnd) << 32u))) * 0xff51afd7ed558ccdULL;
                h ^= h >> 33u;
                return static_cast<std::size_t>(h);
            }
        };

        struct StagedFirstBakeDraw
        {
            D3D12NativeMeshDrawItem draw{};
            std::array<U64, 4> textureKeys{};
        };

        struct StagedFirstBakeUnit
        {
            U64 stamp = 0u;
            std::array<float, 3> stagedCamOrigin{0.0f, 0.0f, 0.0f};
            std::vector<StagedFirstBakeDraw> draws;
            std::vector<PbrRoleUvPair> pbrRoleUvPairs;
            std::vector<D3D12NativeSceneVertex> dynVerts;
            std::vector<U32> dynIndices;
            std::vector<StagedVbRangeKey> emittedVbRanges;
            bool hasNonGpuSkinnedDraw = false;
            bool valid = false;
            U32 verifiedFrame = 0u;
        };

        struct StagedFirstBakeAvatar
        {
            U64 regionHandle = 0u;
            U64 rigGeneration = 0u;
            U64 staticGeneration = 0u;
            U32 avLocalId = 0u;
            U32 lastTouchFrame = 0u;
            U32 nextAttCursor = 0u;
            std::unordered_map<U64, StagedFirstBakeUnit> groupUnits;
            std::unordered_map<U64, StagedFirstBakeUnit> attUnits;
        };

        constexpr std::size_t kMaxStagedFirstBakeAvatars = 64u;
        thread_local std::unordered_map<
            firedodo_step2a_cache::AvatarUuidKey,
            StagedFirstBakeAvatar,
            StagedUuidKeyHash> sStagedFirstBakes;

        inline U64 mixStageU64(U64 h, U64 v) noexcept
        {
            return (h ^ v) * 1099511628211ULL;
        }

        inline U64 mixStageUuid(U64 h, const LLUUID& id) noexcept
        {
            U64 lo = 0u, hi = 0u;
            std::memcpy(&lo, id.mData, 8u);
            std::memcpy(&hi, id.mData + 8u, 8u);
            return mixStageU64(mixStageU64(h, lo), hi);
        }

        inline U64 mixStageFloat(U64 h, float v) noexcept
        {
            U32 bits = 0u;
            std::memcpy(&bits, &v, sizeof(bits));
            return mixStageU64(h, bits);
        }

        inline U64 mixStageQuant(U64 h, float v, float scale = 1000.0f) noexcept
        {
            const S32 q = std::isfinite(v) ? static_cast<S32>(std::lround(v * scale)) : 0;
            return mixStageU64(h, static_cast<U32>(q));
        }

        inline U64 mixStageColor4(U64 h, const LLColor4& c) noexcept
        {
            h = mixStageFloat(h, c.mV[0]);
            h = mixStageFloat(h, c.mV[1]);
            h = mixStageFloat(h, c.mV[2]);
            return mixStageFloat(h, c.mV[3]);
        }

        inline U64 mixStageGltf(U64 h, const LLGLTFMaterial* rawGm) noexcept
        {
            h = mixStageU64(h, reinterpret_cast<std::uintptr_t>(rawGm));
            const LLGLTFMaterial* gm = sanitizeLiveGltfMat(rawGm);
            if (!gm) return h;
            h = mixStageU64(h, static_cast<U32>(gm->mAlphaMode));
            h = mixStageFloat(h, gm->mAlphaCutoff);
            h = mixStageColor4(h, gm->mBaseColor);
            h = mixStageFloat(h, gm->mEmissiveColor.mV[0]);
            h = mixStageFloat(h, gm->mEmissiveColor.mV[1]);
            h = mixStageFloat(h, gm->mEmissiveColor.mV[2]);
            h = mixStageFloat(h, gm->mMetallicFactor);
            h = mixStageFloat(h, gm->mRoughnessFactor);
            for (U32 ti = 0u; ti < 4u; ++ti)
            {
                h = mixStageUuid(h, gm->mTextureId[ti]);
            }
            if (const auto* fgm = dynamic_cast<const LLFetchedGLTFMaterial*>(gm))
            {
                h = mixStageUuid(h, fgm->mBaseColorTexture.notNull() ? fgm->mBaseColorTexture->getID() : LLUUID::null);
                h = mixStageUuid(h, fgm->mNormalTexture.notNull() ? fgm->mNormalTexture->getID() : LLUUID::null);
                h = mixStageUuid(h, fgm->mMetallicRoughnessTexture.notNull() ? fgm->mMetallicRoughnessTexture->getID() : LLUUID::null);
                h = mixStageUuid(h, fgm->mEmissiveTexture.notNull() ? fgm->mEmissiveTexture->getID() : LLUUID::null);
            }
            return h;
        }

        StagedFirstBakeAvatar& acquireStagedFirstBakeAvatar(
            const FrameAvatarDecisionEntry& dec,
            U64 regionHandle,
            U64 rigGen,
            U64 staticGen,
            U32 frameNum)
        {
            const firedodo_step2a_cache::AvatarUuidKey key{dec.uuidLo, dec.uuidHi};
            auto it = sStagedFirstBakes.find(key);
            if (it == sStagedFirstBakes.end())
            {
                if (sStagedFirstBakes.size() >= kMaxStagedFirstBakeAvatars)
                {
                    auto oldest = sStagedFirstBakes.begin();
                    for (auto cur = sStagedFirstBakes.begin(); cur != sStagedFirstBakes.end(); ++cur)
                    {
                        if (cur->second.lastTouchFrame < oldest->second.lastTouchFrame)
                        {
                            oldest = cur;
                        }
                    }
                    sStagedFirstBakes.erase(oldest);
                }
                it = sStagedFirstBakes.emplace(key, StagedFirstBakeAvatar{}).first;
            }
            auto& st = it->second;
            if (st.regionHandle != regionHandle ||
                st.rigGeneration != rigGen ||
                st.staticGeneration != staticGen ||
                st.avLocalId != dec.avLocalId ||
                (st.lastTouchFrame != 0u && frameNum - st.lastTouchFrame > 240u))
            {
                st.groupUnits.clear();
                st.attUnits.clear();
                st.nextAttCursor = 0u;
            }
            st.regionHandle = regionHandle;
            st.rigGeneration = rigGen;
            st.staticGeneration = staticGen;
            st.avLocalId = dec.avLocalId;
            st.lastTouchFrame = frameNum;
            return st;
        }

        const LLMeshSkinInfo* resolveLiveSkinInfoForAttachment(
            const LLViewerObject* obj,
            const LLMeshSkinInfo* expectedSkinInfo) noexcept
        {
            if (!obj || obj->isDead()) return nullptr;
            const LLMeshSkinInfo* firstFound = nullptr;
            if (obj->getPCode() == LL_PCODE_VOLUME)
            {
                if (const LLMeshSkinInfo* vSkin = static_cast<const LLVOVolume*>(obj)->getSkinInfo())
                {
                    if (vSkin == expectedSkinInfo || !expectedSkinInfo) return vSkin;
                    firstFound = vSkin;
                }
            }
            if (const LLDrawable* dr = obj->mDrawable.get(); dr && !dr->isDead())
            {
                for (const LLFace* f : dr->getFaces())
                {
                    if (!f || f->mSkinInfo.isNull()) continue;
                    const LLMeshSkinInfo* fSkin = f->mSkinInfo.get();
                    if (fSkin == expectedSkinInfo || !expectedSkinInfo) return fSkin;
                    if (!firstFound) firstFound = fSkin;
                }
            }
            return firstFound;
        }

        // Round 23: an attachment the simulator announced in AvatarAppearance can stay
        // undelivered for minutes in a crowded region (an object update that never arrives).
        // The bake then never published: in the R22 Warehouse 21 run 18 residents kept their
        // loading marker for ~3.5 min on gate=announced-world-object. Keep waiting while
        // deliveries progress, but bake what is present once neither the number of missing
        // items nor the region has changed for 20 s and 300 frames. A later delivery changes
        // the appearance hash, which schedules a rebake. Both limits must pass: the first
        // frames after a region change can stall for many seconds (PSO compilation), and the
        // offline fixtures (a few hundred frames) require undelivered announcements to keep
        // their loading marker.
        // Round 24: 300 frames instead of 900. At 20-24 FPS in the R23 Warehouse 21 run the
        // frame limit decided (33.7-43.9 s, 903-988 frames); now 20 s decides there.
        constexpr double kAnnouncedAttachmentWaitSec = 20.0;
        constexpr U32 kAnnouncedAttachmentWaitFrames = 300u;

        struct AnnouncedAttachmentWait
        {
            U64 regionHandle = 0u;
            U32 missing = 0u;
            U32 sinceFrame = 0u;
            U32 lastFrame = 0u;
            double sinceSec = 0.0;
            bool logged = false;
        };
        thread_local std::unordered_map<
            firedodo_step2a_cache::AvatarUuidKey,
            AnnouncedAttachmentWait,
            StagedUuidKeyHash> sAnnouncedAttachmentWaits;

        // The delivery rule of missingAnnouncedWorldAttachment, counting every missing item and
        // optionally listing the first six as item@point for the timeout log.
        U32 countMissingAnnouncedWorldAttachments(const LLVOAvatar& avatar, std::string* outItems)
        {
            U32 missing = 0u;
            for (const auto& [id, pointId] : avatar.mSimAttachments)
            {
                if (id.isNull()) continue;
                const auto point = avatar.mAttachmentPoints.find(pointId);
                if (point == avatar.mAttachmentPoints.end() || !point->second || point->second->getIsHUDAttachment())
                    continue;
                const auto& roots = point->second->mAttachedObjects;
                if (std::any_of(roots.begin(), roots.end(), [&](const auto& root) {
                        return root.notNull() && !root->isDead() &&
                            (root->getID() == id || root->getAttachmentItemID() == id);
                    })) continue;
                if (outItems && missing < 6u)
                {
                    if (!outItems->empty()) outItems->push_back(',');
                    outItems->append(id.asString()).append("@").append(std::to_string(pointId));
                }
                ++missing;
            }
            return missing;
        }

        // True once the bake may proceed without the announced attachments that are still missing.
        bool announcedAttachmentWaitExpired(const LLVOAvatar& avatar, const FrameAvatarDecisionEntry& dec,
                                            U32 frame, double nowSec)
        {
            const firedodo_step2a_cache::AvatarUuidKey key{dec.uuidLo, dec.uuidHi};
            const U32 missing = countMissingAnnouncedWorldAttachments(avatar, nullptr);
            if (missing == 0u)
            {
                sAnnouncedAttachmentWaits.erase(key);
                return false;
            }
            if (sAnnouncedAttachmentWaits.size() >= 1024u)
            {
                std::erase_if(sAnnouncedAttachmentWaits, [frame](const auto& kv) { return frame - kv.second.lastFrame > 3600u; });
                if (sAnnouncedAttachmentWaits.size() >= 1024u) sAnnouncedAttachmentWaits.clear();
            }
            const U64 region = avatar.getRegion() ? avatar.getRegion()->getHandle() : 0u;
            auto& wait = sAnnouncedAttachmentWaits[key];
            // A delivery or a new announcement is progress and restarts the wait, as does a region
            // change or a long gap without bake attempts (the resident left and came back).
            if (wait.lastFrame == 0u || wait.missing != missing || wait.regionHandle != region ||
                frame - wait.lastFrame > 3600u)
            {
                wait = AnnouncedAttachmentWait{region, missing, frame, frame, nowSec, false};
            }
            wait.lastFrame = frame;
            const bool expired = frame - wait.sinceFrame >= kAnnouncedAttachmentWaitFrames &&
                nowSec - wait.sinceSec >= kAnnouncedAttachmentWaitSec;
            if (expired && !wait.logged)
            {
                wait.logged = true;
                std::string items;
                countMissingAnnouncedWorldAttachments(avatar, &items);
                LL_INFOS("Firedodo") << "D3D12FirstBakeAnnouncedTimeout frame=" << frame << " avatar=" << dec.avLocalId
                    << " distance=" << dec.distMeters << " missing=" << missing
                    << " announced=" << avatar.mSimAttachments.size()
                    << " waitedSec=" << (nowSec - wait.sinceSec) << " waitedFrames=" << (frame - wait.sinceFrame)
                    << " hasTile=" << dec.hasActiveCompleteImpostor << " items=" << items << LL_ENDL;
            }
            return expired;
        }
    }

    bool isFirstBakeStagingOnly() noexcept
    {
        return sFirstBakeStagingOnly;
    }

    void noteFirstBakeIncompleteSubReason(const char* reason) noexcept
    {
        if (!sFirstBakeIncompleteSubReason && reason)
        {
            sFirstBakeIncompleteSubReason = reason;
        }
    }

    // Round 25: a bake draw waits on this texture. Callers only report while a bake redirect is
    // active; the first texture of the bake is kept, later ones are only counted.
    void noteBakeTextureWait(LLViewerTexture* tex, U32 slot, const char* site) noexcept
    {
        if (tex == nullptr) return;
        // Round 26: the fetch side of the bake minimum (kBakeTextureMinExtent, drawinfo_batch.cpp):
        // every texture a bake waits on asks for at least 128 x 128 texels, however small the
        // avatar is on screen (the R25 waits had settled at 64 x 64).
        constexpr F32 kBakeTextureMinVsize = 128.0f * 128.0f;
        const S8 texType = tex->getType();
        if ((texType == LLViewerTexture::FETCHED_TEXTURE || texType == LLViewerTexture::LOD_TEXTURE) &&
            tex->getMaxVirtualSize() < kBakeTextureMinVsize)
        {
            tex->addTextureStats(kBakeTextureMinVsize);
        }
        BakeTextureWait& wait = sBakeTextureWait;
        ++wait.waits;
        if (wait.captured) return;
        wait.captured = true;
        wait.id = tex->getID();
        wait.site = site;
        wait.slot = slot;
        if (firedodoIsWorldTexSrvSlot(slot))
        {
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(slot);
            if (wi < kDirectNativeWorldTexSlotCount)
            {
                wait.residentExtent =
                    nativeCutoverState().directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_relaxed);
            }
        }
        wait.discard = tex->getDiscardLevel();
        wait.width = tex->getFullWidth();
        wait.height = tex->getFullHeight();
        wait.boost = tex->getBoostLevel();
        wait.missing = tex->isMissingAsset();
        const S8 type = tex->getType();
        wait.fetched = type == LLViewerTexture::FETCHED_TEXTURE || type == LLViewerTexture::LOD_TEXTURE;
        if (wait.fetched)
        {
            // Fetched and LOD textures keep the base getMaxVirtualSize() getter (no media faces).
            LLViewerFetchedTexture* fetched = static_cast<LLViewerFetchedTexture*>(tex);
            wait.desired = fetched->getDesiredDiscardLevel();
            wait.raw = fetched->getRawImageLevel();
            wait.fetching = fetched->isFetching();
            wait.vsize = fetched->getMaxVirtualSize();
        }
    }

    // Round 25: detail of a D3D12AvatarFirstBake gate=required-color line.
    static std::string describeBakeTextureWait(const char* subReason)
    {
        const BakeTextureWait& wait = sBakeTextureWait;
        std::ostringstream out;
        out << (subReason ? subReason : "none");
        if (!wait.captured)
        {
            out << " tex=unknown";
            return out.str();
        }
        out << " tex=" << wait.id << " site=" << (wait.site ? wait.site : "unknown") << " waits=" << wait.waits
            << " slot=" << wait.slot << " resident=" << wait.residentExtent << " size=" << wait.width << "x"
            << wait.height << " discard=" << wait.discard;
        if (wait.fetched)
        {
            out << " desired=" << wait.desired << " raw=" << wait.raw << " fetching=" << (wait.fetching ? 1 : 0)
                << " vsize=" << wait.vsize;
        }
        out << " boost=" << wait.boost << " missing=" << (wait.missing ? 1 : 0);
        return out.str();
    }

    void clearFirstBakeStagedPacket(U64 uuidLo, U64 uuidHi) noexcept
    {
        sStagedFirstBakes.erase({uuidLo, uuidHi});
    }

    bool hasActiveStagedFirstBake(U64 uuidLo, U64 uuidHi, U32 frameNum) noexcept
    {
        const auto it = sStagedFirstBakes.find({uuidLo, uuidHi});
        if (it == sStagedFirstBakes.end()) return false;
        const auto& st = it->second;
        return (!st.groupUnits.empty() || !st.attUnits.empty()) &&
               st.lastTouchFrame != 0u &&
               frameNum >= st.lastTouchFrame &&
               (frameNum - st.lastTouchFrame) <= 240u;
    }

    void invalidateFirstBakeStagedPackets() noexcept
    {
        sStagedFirstBakes.clear();
    }

    void setFirstBakeUnitBudgetForTesting(U32 maxUnitsPerTurn) noexcept
    {
        sFirstBakeUnitBudgetForTesting = maxUnitsPerTurn;
    }

    bool hasUnboundPendingWorldAttachment(const LLVOAvatar& avatar)
    {
        for (const auto& pending : avatar.mPendingAttachment)
        {
            if (pending.isNull() || pending->isDead() || pending->isHUDAttachment()) continue;
            const S32 pointId = ATTACHMENT_ID_FROM_STATE(pending->getAttachmentState()) & ~ATTACHMENT_ADD;
            const auto point = avatar.mAttachmentPoints.find(pointId);
            if (point == avatar.mAttachmentPoints.end() || !point->second) return true;
            if (point->second->getIsHUDAttachment()) continue;

            // A reference can outlive joint binding in the pending list. A
            // replacement object for the same inventory item is still pending.
            const auto& roots = point->second->mAttachedObjects;
            if (std::none_of(roots.begin(), roots.end(), [&](const auto& root) {
                    return root.notNull() && !root->isDead() && root->getID() == pending->getID();
                })) return true;
        }
        return false;
    }

    // Round 28b: the outfit data rule of the generated-LOD outfit hold (cutover_scene.cpp). Not
    // complete while an announced world attachment is missing, a received one is not bound to its
    // joint yet, the simulator's attachment list has not arrived (no list and no world attachment
    // yet; see firstBakeAttachmentDataUnsettled), or an attached mesh is still loading
    // (hasPendingAttachedMeshes, within its arrival window).
    firedodo_d3d12_avatar_outfit_hold::OutfitData worldOutfitData(LLVOAvatar& avatar)
    {
        using firedodo_d3d12_avatar_outfit_hold::OutfitData;
        if (missingAnnouncedWorldAttachment(avatar)) return OutfitData::Announced;
        if (hasUnboundPendingWorldAttachment(avatar)) return OutfitData::Unbound;
        if (avatar.mSimAttachments.empty())
        {
            const bool anyWorldAttachment = std::any_of(
                avatar.mAttachmentPoints.begin(), avatar.mAttachmentPoints.end(), [](const auto& entry) {
                    const auto* point = entry.second;
                    return point && !point->getIsHUDAttachment() &&
                        std::any_of(point->mAttachedObjects.begin(), point->mAttachedObjects.end(), [](const auto& root) {
                            return root.notNull() && !root->isDead() && !root->isHUDAttachment();
                        });
                });
            if (!anyWorldAttachment && avatar.mLastUpdateReceivedCOFVersion == -1) return OutfitData::NoList;
        }
        return avatar.hasPendingAttachedMeshes() ? OutfitData::PendingMeshes : OutfitData::Complete;
    }


    bool isColdAvatarRiggedArenaNearFull() noexcept
    {
        // Committed GPU buffer capacity remains high after residents are evicted.
        // Count occupied vertices and indices, independently for each arena.
        const auto& arena = sceneGBufferTlsState();
        const auto mostlyOccupied = [](U32 total, U32 dead, U32 limit) {
            return total - std::min(total, dead) >= (limit / 100u) * 85u;
        };
        return mostlyOccupied(arena.sRiggedBindArenaTotalVerts, arena.sRiggedBindArenaDeadVerts, riggedArenaEffectiveVertCap()) ||
            mostlyOccupied(arena.sRiggedBindArenaTotalIndices, arena.sRiggedBindArenaDeadIndices, riggedArenaEffectiveIndexCap()) ||
            mostlyOccupied(arena.sSkinnedOutputArenaTotalVerts, arena.sSkinnedOutputArenaDeadVerts, riggedArenaEffectiveSkinnedCap());
    }

    // A cold crowd slot may have no geometry yet. Respect intentional alpha
    // and hidden attachment branches before putting a loading marker in it.
    bool hasVisibleAvatarLoadingSurface(const LLVOAvatar& avatar)
    {
        using namespace LLAvatarAppearanceDefines;
        static LLCachedControl<bool> friendsOnly(gSavedSettings, "RenderAvatarFriendsOnly", false);
        const auto* avatarDrawable = avatar.mDrawable.get();
        if (avatar.isOrphaned() || avatar.isUIAvatar() || (friendsOnly() && !avatar.isBuddy()) || !avatarDrawable ||
            avatarDrawable->isDead() || avatarDrawable->isState(LLDrawable::FORCE_INVISIBLE)) return false;
        const auto* group = avatarDrawable->getSpatialGroup();
        if (LLPipeline::sUseOcclusion && group && group->isOcclusionState(LLSpatialGroup::OCCLUDED)) return false;
        for (auto part : {TEX_HEAD_BAKED, TEX_UPPER_BAKED, TEX_LOWER_BAKED, TEX_EYES_BAKED})
            if (avatar.isTextureVisible(part)) return true;

        const auto hidesBranch = [](const LLViewerObject& object) {
            const auto* drawable = object.mDrawable.get();
            return object.isDead() || object.isHUDAttachment() ||
                (drawable && (drawable->isDead() || drawable->isState(LLDrawable::FORCE_INVISIBLE)));
        };
        const auto showsFace = [](const LLViewerObject& obj, S32 i) {
            const auto* d = obj.mDrawable.get();
            return !isFaceIntentionallyHidden(&obj, d && i < d->getNumFaces() ? d->getFace(i) : nullptr, i);
        };
        // Most mesh bodies hide all of their system bakes. Recheck one real
        // face and its current parent chain, without retaining viewer objects.
        struct Witness { LLUUID object; S32 face = 0; };
        static thread_local std::array<Witness, 256> witnesses{};
        auto& witness = witnesses[avatar.getLocalID() % witnesses.size()];
        if (witness.object.notNull())
        {
            const auto* obj = gObjectList.findObject(witness.object);
            if (obj && witness.face < obj->getNumTEs())
            {
                const auto* parent = obj;
                while (parent && parent != &avatar && !hidesBranch(*parent))
                    parent = static_cast<const LLViewerObject*>(parent->getParent());
                if (parent == &avatar && showsFace(*obj, witness.face)) return true;
            }
        }
        static thread_local std::vector<const LLViewerObject*> pending;
        pending.clear();
        for (const auto& [id, point] : avatar.mAttachmentPoints)
            if (point && !point->getIsHUDAttachment())
                for (const auto& root : point->mAttachedObjects) pending.push_back(root.get());
        while (!pending.empty())
        {
            const auto* obj = pending.back();
            pending.pop_back();
            if (!obj || hidesBranch(*obj)) continue;
            for (S32 i = 0; i < obj->getNumTEs(); ++i)
                if (showsFace(*obj, i))
                {
                    witness = {obj->getID(), i};
                    return true;
                }
            for (const auto& child : obj->getChildren()) pending.push_back(child.get());
        }
        // A mesh body can be the entire visible outfit. The unknown surface
        // is eligible only until the reported world attachment actually arrives.
        return missingAnnouncedWorldAttachment(avatar);
    }

    void SceneGBufferRecorder::runAvatarMeshAndCrowdLoop()
    {
        auto& texResolver = *texResolverPtr;
        auto& crowdTls = firedodo_d3d12_scene::sceneCrowdPrepassTlsState();
        auto& sAttachmentBranches = crowdTls.attachmentBranches;
        auto& sFrameAvatarAttachmentRanges = crowdTls.frameAvatarAttachmentRanges;
        auto& sFrameActiveAvatarAttachmentPoints = crowdTls.frameActiveAvatarAttachmentPoints;
        auto& sOwnerTableGeneration = crowdTls.ownerTableGeneration;
        (void)texResolver;
        (void)sAttachmentBranches;
        (void)sOwnerTableGeneration;
    // 2B. Harvest real Second Life System Avatar body meshes (LLVOAvatar -> LLAvatarJoint -> LLAvatarJointMesh -> LLPolyMesh)
    //     plus any unrendered rigged LLVolumeFace attachments on live LLVOAvatar instances BEFORE scanning gObjectList
    //     so the user's own avatar (isSelf()) and nearby avatars get first priority for texture upload and rigged skinning budgets.
    struct D3D12AvatarJointVisAccessor : public LLAvatarJoint
    {
        bool isJointVisible() const noexcept { return mVisible; }
    };
    auto isAvatarJointNodeVisible = [](const LLAvatarJoint* j) -> bool {
        return j && static_cast<const D3D12AvatarJointVisAccessor*>(j)->isJointVisible();
    };
    static const LLUUID kDefaultWhiteAlphaUuid("5748decc-f629-461c-9a36-a35a221fe21f");
    static thread_local LLUUID sCachedDefaultAlphaId = kDefaultWhiteAlphaUuid;
    static thread_local U64 sCachedDefaultAlphaFrame = 0u;
    if (sCachedDefaultAlphaFrame == 0u || (frameNum - sCachedDefaultAlphaFrame) >= 64u)
    {
        sCachedDefaultAlphaId = gSavedSettings.controlExists("UIImgDefaultAlphaUUID")
            ? LLUUID(gSavedSettings.getString("UIImgDefaultAlphaUUID"))
            : kDefaultWhiteAlphaUuid;
        sCachedDefaultAlphaFrame = frameNum;
    }
    const LLUUID defaultAlphaId = sCachedDefaultAlphaId;
    auto selectAvatarPartTexture = [&](LLVOAvatar* avatarp, S32 meshId) -> LLViewerTexture* {
        if (!avatarp || avatarp->getNumTEs() <= 0) return nullptr;
        if (avatarp->isSelf() && !sBakeRedirect.active && !retainMouselookHiddenSelfDraws)
        {
            if (hideSelfAvatarInMainView)
            {
                return nullptr;
            }
            if (hideSelfHeadInMainView &&
                (meshId == 0 || meshId == 1 || meshId == 2 || meshId == 5 || meshId == 6))
            {
                return nullptr;
            }
        }
        const U8 numTes = avatarp->getNumTEs();
        auto getAvTex = [&](U8 teIdx) -> LLViewerTexture* {
            return (teIdx < numTes) ? avatarp->getTEImage(teIdx) : nullptr;
        };
        auto tryTe = [&](U8 teIdx) -> LLViewerTexture* {
            LLViewerTexture* img = getAvTex(teIdx);
            if (img && img->getID().notNull() &&
                img->getID() != IMG_DEFAULT &&
                img->getID() != IMG_DEFAULT_AVATAR &&
                img->getID() != IMG_INVISIBLE &&
                img->getID() != IMG_WHITE)
            {
                if (avatarp->isSelf())
                {
                    noteAndBoostSelfAvatarTex(img);
                }
                return img;
            }
            return nullptr;
        };
        auto isTeInvisible = [&](U8 bakedTeIdx) -> bool {
            LLViewerTexture* img = getAvTex(bakedTeIdx);
            if (!img || img->getID() == IMG_INVISIBLE)
            {
                return true;
            }
            const auto et = static_cast<LLAvatarAppearanceDefines::ETextureIndex>(bakedTeIdx);
            return !avatarp->isTextureVisible(et);
        };
        auto hasActiveAlphaMask = [&](U8 alphaTeIdx) -> bool {
            const auto et = static_cast<LLAvatarAppearanceDefines::ETextureIndex>(alphaTeIdx);
            if (avatarp->isSelf())
            {
                const LLVOAvatarSelf* selfAv = static_cast<const LLVOAvatarSelf*>(avatarp);
                const U32 alphaWearableCount = avatarp->getWearableData()
                    ? avatarp->getWearableData()->getWearableCount(LLWearableType::WT_ALPHA)
                    : 0u;
                for (U32 wi = 0u; wi < alphaWearableCount && wi < 5u; ++wi)
                {
                    if (!avatarp->isTextureDefined(et, wi))
                    {
                        continue;
                    }
                    if (selfAv)
                    {
                        const LLUUID localId = selfAv->getLocalTextureID(et, wi);
                        if (localId.isNull() ||
                            localId == IMG_DEFAULT ||
                            localId == IMG_DEFAULT_AVATAR ||
                            localId == IMG_WHITE ||
                            localId == kDefaultWhiteAlphaUuid ||
                            (defaultAlphaId.notNull() && localId == defaultAlphaId))
                        {
                            continue;
                        }
                    }
                    return true;
                }
            }
            LLViewerTexture* img = getAvTex(alphaTeIdx);
            return img && img->getID().notNull() &&
                   img->getID() != IMG_DEFAULT &&
                   img->getID() != IMG_DEFAULT_AVATAR &&
                   img->getID() != IMG_WHITE &&
                   img->getID() != kDefaultWhiteAlphaUuid &&
                   (defaultAlphaId.isNull() || img->getID() != defaultAlphaId);
        };
        // RC-CLOUD-2 (#355): Hide system body meshes ONLY via stock LLVOAvatar per-bake isTextureVisible /
        // IMG_INVISIBLE / alpha-mask / WT_SKIRT rules (NEVER suppress classic/BOM heads, torsos, legs, hair,
        // or skirts merely because any rigged attachment exists).
        switch (meshId)
        {
            case 0: // MESH_ID_HAIR -> TEX_HAIR_BAKED (20), TEX_HAIR_ALPHA (25), TEX_HAIR (4)
                if (isTeInvisible(20u)) return nullptr;
                if (LLViewerTexture* t = tryTe(20u)) return t;
                if (hasActiveAlphaMask(25u)) return nullptr;
                if (LLViewerTexture* t = tryTe(4u)) return t;
                break;
            case 1: // MESH_ID_HEAD -> TEX_HEAD_BAKED (8), TEX_HEAD_ALPHA (23), TEX_HEAD_BODYPAINT (0)
            case 2: // MESH_ID_EYELASH -> TEX_HEAD_BAKED (8), TEX_HEAD_ALPHA (23), TEX_HEAD_BODYPAINT (0)
                if (isTeInvisible(8u)) return nullptr;
                if (LLViewerTexture* t = tryTe(8u)) return t;
                if (hasActiveAlphaMask(23u)) return nullptr;
                if (LLViewerTexture* t = tryTe(0u)) return t;
                break;
            case 3: // MESH_ID_UPPER_BODY -> TEX_UPPER_BAKED (9), TEX_UPPER_ALPHA (22), TEX_UPPER_SHIRT (1), TEX_UPPER_BODYPAINT (5)
                if (isTeInvisible(9u)) return nullptr;
                if (LLViewerTexture* t = tryTe(9u)) return t;
                if (hasActiveAlphaMask(22u)) return nullptr;
                if (LLViewerTexture* t = tryTe(1u)) return t;
                if (LLViewerTexture* t = tryTe(5u)) return t;
                break;
            case 4: // MESH_ID_LOWER_BODY -> TEX_LOWER_BAKED (10), TEX_LOWER_ALPHA (21), TEX_LOWER_PANTS (2), TEX_LOWER_BODYPAINT (6)
                if (isTeInvisible(10u)) return nullptr;
                if (LLViewerTexture* t = tryTe(10u)) return t;
                if (hasActiveAlphaMask(21u)) return nullptr;
                if (LLViewerTexture* t = tryTe(2u)) return t;
                if (LLViewerTexture* t = tryTe(6u)) return t;
                break;
            case 5: // MESH_ID_EYEBALL_LEFT -> TEX_EYES_BAKED (11), TEX_EYES_ALPHA (24), TEX_EYES_IRIS (3)
            case 6: // MESH_ID_EYEBALL_RIGHT -> TEX_EYES_BAKED (11), TEX_EYES_ALPHA (24), TEX_EYES_IRIS (3)
                if (isTeInvisible(11u)) return nullptr;
                if (LLViewerTexture* t = tryTe(11u)) return t;
                if (hasActiveAlphaMask(24u)) return nullptr;
                if (LLViewerTexture* t = tryTe(3u)) return t;
                break;
            case 7: // MESH_ID_SKIRT -> TEX_SKIRT_BAKED (19), TEX_SKIRT (18)
                if (!avatarp->isWearingWearableType(LLWearableType::WT_SKIRT) || isTeInvisible(19u)) return nullptr;
                if (LLViewerTexture* t = tryTe(19u)) return t;
                if (LLViewerTexture* t = tryTe(18u)) return t;
                break;
            default:
                break;
        }
        return nullptr;
    };

    struct D3D12AvatarAppearanceAccessor : public LLAvatarAppearance
    {
        static const avatar_joint_list_t& getMeshLod(const LLAvatarAppearance& app) noexcept
        {
            return app.*(&D3D12AvatarAppearanceAccessor::mMeshLOD);
        }
    };

    auto appendAvatarMeshJoint = [&](
        LLAvatarJoint* avJoint,
        LLVOAvatar* avatarp,
        U32 avatarLocalId,
        U32 avThrottleFrames,
        float avDistSq = 0.0f,
        bool isJellyDoll = false,
        const std::array<float, 4>& jellyColor = {1.0f, 1.0f, 1.0f, 1.0f}) -> bool {
        if (!avJoint || !avatarp || avJoint->mMeshParts.empty()) return false;
        if (!isJellyDoll)
        {
            for (LLJoint* curJ = avJoint; curJ != nullptr; curJ = curJ->getParent())
            {
                if (!isAvatarJointNodeVisible(static_cast<const LLAvatarJoint*>(curJ)))
                {
                    return false;
                }
                if (curJ == avatarp->mRoot)
                {
                    break;
                }
            }
        }
        bool addedAny = false;
        {
            bool anyValidPart = false;
            for (LLAvatarJointMesh* p : avJoint->mMeshParts)
            {
                if (p && p->getValid())
                {
                    anyValidPart = true;
                    break;
                }
            }
            const F32 effectivePixelArea = isJellyDoll
                ? 4096.0f
                : std::max(10000.0f, avatarp->getPixelArea());
            for (LLAvatarJointMesh* part : avJoint->mMeshParts)
            {
                if (!part) continue;
                if (!isJellyDoll && !isAvatarJointNodeVisible(part)) continue;
                if (anyValidPart ? !part->getValid()
                                 : (effectivePixelArea < part->getLOD() && !LLAvatarJoint::sDisableLOD))
                {
                    continue;
                }

                // Check if this classic system avatar body part is visible and has a valid texture BEFORE unpacking 64 joint matrices!
                const S32 meshId = part->getMeshID();
                const bool hidePartInMainView =
                    avatarp->isSelf() && !sBakeRedirect.active &&
                    (hideSelfAvatarInMainView ||
                     (hideSelfHeadInMainView &&
                      (meshId == 0 || meshId == 1 || meshId == 2 || meshId == 5 || meshId == 6)));
                if (isJellyDoll)
                {
                    const bool allowJellySkirt =
                        (meshId == 7 && avatarp->isWearingWearableType(LLWearableType::WT_SKIRT));
                    if (meshId != 1 && meshId != 3 && meshId != 4 && meshId != 5 && meshId != 6 && !allowJellySkirt)
                    {
                        continue;
                    }
                }
                else if (meshId < 0 || meshId > 7 ||
                         (meshId == 7 && !avatarp->isWearingWearableType(LLWearableType::WT_SKIRT)))
                {
                    continue;
                }
                F32 pR = 1.0f, pG = 1.0f, pB = 1.0f, pA = 1.0f;
                U32 partTexSlot = isJellyDoll ? 0u : 1u;
                if (!isJellyDoll)
                {
                    Step2aCpuScope bodyTexScope(bodyStageProfile ? &bodyStageProfile->bodyTexMs : nullptr);
                    pR = 0.88f;
                    pG = 0.76f;
                    pB = 0.68f;
                    pA = 1.0f;
                    part->getColor(&pR, &pG, &pB, &pA);
                    if (pA < 0.01f)
                    {
                        // System body part is hidden by an alpha wearable / mesh body alpha mask
                        continue;
                    }
                    const bool isSelfClassicAv = (avatarp->isSelf() != false);
                    const bool isPriorityClassicAvTex = !sBakeRedirect.active && (isSelfClassicAv || (avDistSq <= 16.0f));
                    const U32 classicAvGoalDim = firedodo_d3d12_cutover::firedodoComputeFastReplayAvatarGoalDim(
                        isSelfClassicAv, sBakeRedirect.active, avDistSq);
                    const std::uint8_t classicAvOwnerBit = sBakeRedirect.active
                        ? firedodo_d3d12_cutover::kWorldTexOwnerBitImpostorBake
                        : (isSelfClassicAv
                               ? firedodo_d3d12_cutover::kWorldTexOwnerBitSelfAvatar
                               : firedodo_d3d12_cutover::kWorldTexOwnerBitOtherAvatar);
                    constexpr U32 kAvPartHiddenSentinel = 0xFFFFFFFEu;
                    struct CachedClassicAvPartTexEntry
                    {
                        const LLVOAvatar* av = nullptr;
                        LLUUID avId;
                        U32 avLocalId = 0u;
                        U32 lastFrame = 0u;
                        U8 numTes = 0u;
                        std::array<U32, 8> slots{0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
                        std::array<U64, 8> keys{};
                    };
                    static thread_local std::array<CachedClassicAvPartTexEntry, 256u> sClassicAvPartTexCache{};
                    const std::size_t avTexCacheIdx =
                        static_cast<std::size_t>(((reinterpret_cast<std::uintptr_t>(avatarp) >> 6u) ^ avatarLocalId) & 255u);
                    CachedClassicAvPartTexEntry& avTexCache = sClassicAvPartTexCache[avTexCacheIdx];
                    const U8 curNumTes = avatarp->getNumTEs();
                    const U32 maxPartTexAge = (avatarp->isSelf() || sBakeRedirect.active) ? 0u : 7u;
                    if (avTexCache.av != avatarp ||
                        avTexCache.avLocalId != avatarLocalId ||
                        avTexCache.numTes != curNumTes ||
                        avTexCache.avId != avatarp->getID() ||
                        frameNum < avTexCache.lastFrame ||
                        (frameNum - avTexCache.lastFrame) > maxPartTexAge)
                    {
                        avTexCache.av = avatarp;
                        avTexCache.avId = avatarp->getID();
                        avTexCache.avLocalId = avatarLocalId;
                        avTexCache.lastFrame = frameNum;
                        avTexCache.numTes = curNumTes;
                        avTexCache.slots.fill(0xFFFFFFFFu);
                        avTexCache.keys.fill(0u);
                    }
                    partTexSlot = avTexCache.slots[static_cast<std::size_t>(meshId)];
                    const U64 cachedPartKey = avTexCache.keys[static_cast<std::size_t>(meshId)];
                    if (partTexSlot == 0xFFFFFFFFu ||
                        (partTexSlot != kAvPartHiddenSentinel &&
                         !cachedWorldTextureSlotMatchesKey(partTexSlot, cachedPartKey)))
                    {
                        LLViewerTexture* partTex = selectAvatarPartTexture(avatarp, meshId);
                        if (!partTex)
                        {
                            partTexSlot = kAvPartHiddenSentinel;
                            avTexCache.keys[static_cast<std::size_t>(meshId)] = 0u;
                        }
                        else
                        {
                            const U64 partTexKey = worldTextureKeyForTex(partTex);
                            if (isPriorityClassicAvTex && partTexKey != 0u)
                            {
                                // Keep close/self baked avatar skin in 8-bit BC7 instead of 4-bpp RGB565 BC1
                                // to avoid green/pink contour banding on smooth skin gradients (notably under FSR RCAS).
                                firedodo_d3d12_cutover::noteWorldTexBc7MaterialQuality(partTexKey);
                            }
                            const U32 savedClassicGoal = texResolverPtr->activeDrawScreenGoalDim;
                            const std::uint8_t savedClassicOwner = texResolverPtr->activeDrawOwnerBit;
                            texResolverPtr->activeDrawScreenGoalDim = classicAvGoalDim;
                            texResolverPtr->activeDrawOwnerBit = classicAvOwnerBit;
                            partTexSlot = resolveWorldTextureSrvSlot(partTex, 0u, isPriorityClassicAvTex, classicAvGoalDim, false, true);
                            texResolverPtr->activeDrawOwnerBit = savedClassicOwner;
                            texResolverPtr->activeDrawScreenGoalDim = savedClassicGoal;
                            avTexCache.keys[static_cast<std::size_t>(meshId)] = partTexKey;
                        }
                        avTexCache.slots[static_cast<std::size_t>(meshId)] = partTexSlot;
                    }
                    else if (firedodoIsWorldTexSrvSlot(partTexSlot))
                    {
                        touchWorldTexSlotFrame(partTexSlot);
                        firedodo_d3d12_cutover::noteWorldTexSrvSlotDemand(
                            nativeCutoverState(), partTexSlot, classicAvOwnerBit, classicAvGoalDim);
                        if (cachedPartKey != 0u)
                        {
                            harvestedTextureKeys.note(partTexSlot, cachedPartKey);
                        }
                    }
                    if (partTexSlot == kAvPartHiddenSentinel)
                    {
                        continue;
                    }
                    if (!firedodoIsWorldTexSrvSlot(partTexSlot))
                    {
                        if (sBakeRedirect.active)
                        {
                            sBakeRedirect.hasUnreadyTextures = true;
                            sBakeRedirect.hasIncompleteBake = true;
                            noteBakeTextureWait(selectAvatarPartTexture(avatarp, meshId), partTexSlot, "system-part");
                        }
                        // Skip drawing this system avatar mesh part until its baked texture is uploaded
                        // so unbaked/alpha-masked classic system body parts never poke through mesh bodies/clothing.
                        continue;
                    }
                }

                LLPolyMesh* mesh = part->getMesh();
                if (!mesh) continue;
                const U32 numVerts = mesh->getNumVertices();
                const U32 numFaces = mesh->getNumFaces();
                if (numVerts < 3u || numVerts > 16384u || numFaces < 1u) continue;

                const LLVector4a* coords = mesh->getCoords();
                const LLVector4a* norms = mesh->getNormals();
                const LLVector2* uvs = mesh->getTexCoords();
                const LLPolyFace* faces = mesh->getFaces();
                const F32* weights = mesh->hasWeights() ? mesh->getWeights() : nullptr;
                if (!coords || !faces) continue;

                LLPolyMesh* refMesh = mesh->getReferenceMesh();
                const U32 numJoints = refMesh
                    ? std::min<U32>(static_cast<U32>(refMesh->mJointRenderData.size()), 64u)
                    : 0u;

                const LLMatrix4 partWorldMat = part->getWorldMatrix();
                const bool partIsTransparent =
                    !isJellyDoll &&
                    (meshId == 0 || meshId == 2 || part->isTransparent() || pA < 0.99f);
                const std::array<std::uint8_t, 4> partRgba = isJellyDoll
                    ? std::array<std::uint8_t, 4>{255u, 255u, 255u, 255u}
                    : std::array<std::uint8_t, 4>{
                          static_cast<std::uint8_t>(std::clamp(pR * 255.0f, 40.0f, 255.0f)),
                          static_cast<std::uint8_t>(std::clamp(pG * 255.0f, 40.0f, 255.0f)),
                          static_cast<std::uint8_t>(std::clamp(pB * 255.0f, 40.0f, 255.0f)),
                          static_cast<std::uint8_t>(std::clamp(pA * 255.0f, 0.0f, 255.0f))};

                const std::uint64_t partColorPack =
                    static_cast<std::uint64_t>(partRgba[0]) |
                    (static_cast<std::uint64_t>(partRgba[1]) << 8u) |
                    (static_cast<std::uint64_t>(partRgba[2]) << 16u) |
                    (static_cast<std::uint64_t>(partRgba[3]) << 24u) |
                    (static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(uvs)) << 32u);

                std::uint64_t avatarPartKey = 14695981039346656037ULL;
                avatarPartKey = (avatarPartKey ^ static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(avatarp))) * 1099511628211ULL;
                avatarPartKey = (avatarPartKey ^ static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(part))) * 1099511628211ULL;
                avatarPartKey = (avatarPartKey ^ static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(mesh))) * 1099511628211ULL;
                avatarPartKey = (avatarPartKey ^ static_cast<std::uint64_t>(static_cast<U32>(meshId))) * 1099511628211ULL;
                if (isJellyDoll)
                {
                    avatarPartKey = (avatarPartKey ^ 0x4A454C4C59ULL) * 1099511628211ULL;
                }
                if (avatarPartKey == 0u) avatarPartKey = 1ULL;

                auto hashVec4aStream3 = [](std::uint64_t h, const LLVector4a* arr, U32 count) noexcept -> std::uint64_t {
                    if (!arr || count == 0u) return h;
                    for (U32 vi = 0u; vi < count; ++vi)
                    {
                        const F32* p = arr[vi].getF32ptr();
                        std::uint32_t bx = 0u, by = 0u, bz = 0u;
                        std::memcpy(&bx, p + 0, sizeof(bx));
                        std::memcpy(&by, p + 1, sizeof(by));
                        std::memcpy(&bz, p + 2, sizeof(bz));
                        if (bx == 0x80000000u) bx = 0u;
                        if (by == 0x80000000u) by = 0u;
                        if (bz == 0x80000000u) bz = 0u;
                        const std::uint64_t xy = static_cast<std::uint64_t>(bx) | (static_cast<std::uint64_t>(by) << 32u);
                        h = (h ^ xy) * 1099511628211ULL;
                        h = (h ^ static_cast<std::uint64_t>(bz)) * 1099511628211ULL;
                    }
                    return h;
                };
                BodyStageTimer bodyHashTimer(bodyStageProfile ? &bodyStageProfile->bodyMorphHashMs : nullptr);
                if (bodyStageProfile) ++bodyStageProfile->bodyParts;
                // Round 33: this part's entry, found or added here instead of after the hash.
                ClassicPartState& partState = sClassicPartLastSliceKey[avatarPartKey];
                std::uint64_t morphPoseHash = 14695981039346656037ULL;
                morphPoseHash = (morphPoseHash ^ static_cast<std::uint64_t>(numVerts)) * 1099511628211ULL;
                morphPoseHash = (morphPoseHash ^ static_cast<std::uint64_t>(numFaces)) * 1099511628211ULL;
                morphPoseHash = (morphPoseHash ^ static_cast<std::uint64_t>(numJoints)) * 1099511628211ULL;
                morphPoseHash = (morphPoseHash ^ partColorPack) * 1099511628211ULL;
                morphPoseHash = (morphPoseHash ^ static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(faces))) * 1099511628211ULL;
                morphPoseHash = (morphPoseHash ^ (weights ? 1ULL : 0ULL)) * 1099511628211ULL;
                // Round 33: the coordinates and normals change only through the morph targets, which
                // take them through the LLPolyMesh writable accessors and so move the mesh's vertex
                // write epoch. While the epoch, the arrays and the prefix above are the ones of the
                // last hash, the arrays still hold what that hash read, so it is reused.
                const std::uint64_t morphHashPrefix = morphPoseHash;
                const U64 morphVertexEpoch = mesh->getVertexWriteEpoch();
                const bool reuseMorphHash =
                    morphVertexEpoch != 0u &&
                    partState.hashEpoch == morphVertexEpoch &&
                    partState.hashCoords == coords &&
                    partState.hashNorms == norms &&
                    partState.hashPrefix == morphHashPrefix;
                if (reuseMorphHash)
                {
                    morphPoseHash = partState.morphHash;
                    if (bodyStageProfile) ++bodyStageProfile->bodyHashReuses;
                    if (verifyBodyHashMemoEnabled())
                    {
                        morphPoseHash = checkReusedBodyMorphHash(
                            morphPoseHash,
                            hashVec4aStream3(hashVec4aStream3(morphHashPrefix, coords, numVerts), norms, numVerts),
                            meshId, numVerts);
                        partState.morphHash = morphPoseHash;
                    }
                }
                else
                {
                    morphPoseHash = hashVec4aStream3(morphPoseHash, coords, numVerts);
                    morphPoseHash = hashVec4aStream3(morphPoseHash, norms, numVerts);
                    if (morphPoseHash == 0u) morphPoseHash = 1ULL;
                    partState.hashPrefix = morphHashPrefix;
                    partState.hashEpoch = morphVertexEpoch;
                    partState.hashCoords = coords;
                    partState.hashNorms = norms;
                    partState.morphHash = morphPoseHash;
                    if (bodyStageProfile) bodyStageProfile->bodyHashVerts += numVerts;
                }
                bodyHashTimer.stop();

                BodyStageTimer bodySliceTimer(bodyStageProfile ? &bodyStageProfile->bodySliceMs : nullptr);
                std::uint64_t polySliceKey = avatarPartKey;
                polySliceKey = (polySliceKey ^ morphPoseHash) * 1099511628211ULL;
                if (polySliceKey == 0u) polySliceKey = 1ULL;

                // Round 33: lastSliceKey 0 is a new entry, which the earlier find() did not find
                // (slice keys are never 0).
                // R111: Keep rendering the already-resident classic morph slice for 1-2 frames if
                // this frame's rigged upload cap cannot admit the updated morph yet, instead of
                // erasing it and blinking the classic head/torso out of view.
                bool holdPrevClassicMorphSlice = false;
                if (partState.lastSliceKey != 0u && partState.lastSliceKey != polySliceKey)
                {
                    auto itOldSlice = sRiggedSliceCache.find(partState.lastSliceKey);
                    const bool oldSliceLiveInArena =
                        !sBakeRedirect.active &&
                        !(avatarp && avatarp->isSelf()) &&
                        itOldSlice != sRiggedSliceCache.end() &&
                        itOldSlice->second.riggedArenaGeneration == sRiggedBindArenaGeneration &&
                        itOldSlice->second.emittedIndexCount >= 3u &&
                        itOldSlice->second.vCount == numVerts &&
                        itOldSlice->second.iCount == numFaces * 3u;
                    if (oldSliceLiveInArena &&
                        !canAdmitRiggedSliceUpload(avatarp, numVerts, numFaces * 3u))
                    {
                        polySliceKey = partState.lastSliceKey;
                        holdPrevClassicMorphSlice = true;
                    }
                    else if (itOldSlice != sRiggedSliceCache.end() && itOldSlice->second.lastUsedFrame != frameNum)
                    {
                        noteRiggedBindArenaSliceDead(itOldSlice->second, static_cast<U32>(itOldSlice->second.lastUsedFrame));
                        releaseRiggedSliceHeapBytes(itOldSlice->second);
                        sRiggedSliceCache.erase(itOldSlice);
                        bumpRiggedSliceEraseEpoch();
                    }
                }
                partState.lastSliceKey = polySliceKey;

                D3D12CachedRiggedSlice& rSlice = sRiggedSliceCache[polySliceKey];
                rSlice.isClassicPolyMesh = true;
                rSlice.lastUsedFrame = frameNum;
                if (!sBakeRedirect.active)
                {
                    rSlice.lastLive3DFrame = frameNum;
                }
                if (avatarp && avatarp->isSelf())
                {
                    rSlice.isSelfOwner = true;
                }
                noteRiggedSliceOwner(avatarLocalId, polySliceKey, rSlice);

                const bool rPolyMetaValid =
                    holdPrevClassicMorphSlice ||
                    ((rSlice.mappedVertsPtr == coords) &&
                     (rSlice.mappedIdxPtr == faces) &&
                     (rSlice.vCount == numVerts) &&
                     (rSlice.iCount == numFaces * 3u) &&
                     (rSlice.contentHash == morphPoseHash) &&
                     (rSlice.uvXformHash == partColorPack));
                const bool rAlreadyInRiggedArena =
                    rPolyMetaValid &&
                    (rSlice.riggedArenaGeneration == sRiggedBindArenaGeneration) &&
                    (rSlice.emittedIndexCount >= 3u);

                auto populateClassicLocalIndices = [&]() {
                    rSlice.localIndices.clear();
                    rSlice.localIndices.reserve(numFaces * 3u);
                    for (U32 fi = 0u; fi < numFaces; ++fi)
                    {
                        const S32 i0 = faces[fi][0];
                        const S32 i1 = faces[fi][1];
                        const S32 i2 = faces[fi][2];
                        if (i0 >= 0 && i1 >= 0 && i2 >= 0 &&
                            static_cast<U32>(i0) < numVerts &&
                            static_cast<U32>(i1) < numVerts &&
                            static_cast<U32>(i2) < numVerts)
                        {
                            rSlice.localIndices.push_back(static_cast<U32>(i0));
                            rSlice.localIndices.push_back(static_cast<U32>(i1));
                            rSlice.localIndices.push_back(static_cast<U32>(i2));
                        }
                    }
                    rSlice.localIndices.shrink_to_fit();
                };

                auto buildClassicJointMats = [&](
                    std::array<LLMatrix4a, 64>& outJointMats,
                    U32& outPaletteCount) noexcept {
                    if (numJoints > 0u && refMesh && weights)
                    {
                        outPaletteCount = numJoints;
                        std::array<LLVector3, 64> jointPivots{};
                        bool lastPivotUploaded = false;
                        U32 pivotCount = 0u;
                        for (U32 ji = 0u; ji < numJoints; ++ji)
                        {
                            const LLJointRenderData* jrd = refMesh->mJointRenderData[ji];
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
                            const LLJointRenderData* jrd = refMesh->mJointRenderData[ji];
                            if (!jrd || !jrd->mWorldMatrix)
                            {
                                outJointMats[ji].setIdentity();
                                continue;
                            }
                            LLMatrix4 worldMat(*jrd->mWorldMatrix);
                            if (ji < pivotCount)
                            {
                                const LLVector3 pivot = jointPivots[ji] * worldMat.getMat3();
                                worldMat.translate(pivot);
                            }
                            outJointMats[ji].loadu(worldMat);
                        }
                    }
                    else
                    {
                        outPaletteCount = 1u;
                        outJointMats[0].loadu(partWorldMat);
                    }
                };

                auto computeClassicPoseHash = [&]() noexcept -> std::uint64_t {
                    if (numJoints > 0u && refMesh && weights)
                    {
                        static thread_local const LLVOAvatar* sLastJrdPoseAv = nullptr;
                        static thread_local U32 sLastJrdPoseFrame = 0u;
                        static thread_local const void* sLastJrdDataPtr = nullptr;
                        static thread_local U32 sLastJrdCount = 0u;
                        static thread_local std::uint64_t sLastJrdPoseHash = 0u;
                        const void* curJrdPtr = refMesh->mJointRenderData.data();
                        if (sLastJrdPoseAv != avatarp ||
                            sLastJrdPoseFrame != frameNum ||
                            sLastJrdDataPtr != curJrdPtr ||
                            sLastJrdCount != numJoints)
                        {
                            std::uint64_t jh = 14695981039346656037ULL;
                            for (U32 ji = 0u; ji < numJoints; ++ji)
                            {
                                const LLJointRenderData* jrd = refMesh->mJointRenderData[ji];
                                if (jrd && jrd->mWorldMatrix)
                                {
                                    jh = hashQuantizedBoneMatrix3x4(jh, &jrd->mWorldMatrix->mMatrix[0][0]);
                                }
                            }
                            sLastJrdPoseAv = avatarp;
                            sLastJrdPoseFrame = frameNum;
                            sLastJrdDataPtr = curJrdPtr;
                            sLastJrdCount = numJoints;
                            sLastJrdPoseHash = (jh != 0u) ? jh : 1ULL;
                        }
                        return sLastJrdPoseHash;
                    }
                    const std::uint64_t pmHash = hashQuantizedBoneMatrix3x4(
                        14695981039346656037ULL, &partWorldMat.mMatrix[0][0]);
                    return (pmHash != 0u) ? pmHash : 1ULL;
                };

                // System avatar baked textures encode alpha wearables (alpha masks hiding classic body regions
                // underneath mesh bodies/clothing) in their alpha channel, so enable alpha cutout (0.35f) on
                // opaque/masked parts and alpha blend (0.01f) on transparent parts (hair, eyelashes, transparent joints).
                const float alphaCutoff = isJellyDoll
                    ? 0.0f
                    : ((meshId == 0 || meshId == 2 || part->isTransparent()) ? 0.01f : 0.35f);

                bool canGpuSkinThisSlice = false;
                if (!sBakeRedirect.active)
                {
                    if (!rAlreadyInRiggedArena &&
                        !(rPolyMetaValid && rSlice.bindVerts.size() == numVerts && rSlice.localIndices.size() >= 3u))
                    {
                        rSlice.mappedVertsPtr = coords;
                        rSlice.mappedIdxPtr = faces;
                        rSlice.vStart = 0u;
                        rSlice.vCount = numVerts;
                        rSlice.iOffset = 0u;
                        rSlice.iCount = numFaces * 3u;
                        rSlice.contentHash = morphPoseHash;
                        rSlice.uvXformHash = partColorPack;
                        rSlice.hasValidBounds = false;
                        rSlice.bindVerts.resize(numVerts);
                        rSlice.bindVerts.shrink_to_fit();

                        const std::uint32_t partColorPackedU32 = static_cast<std::uint32_t>(partColorPack & 0xFFFFFFFFULL);
                        std::array<std::array<float, 3>, 64> jbMin{};
                        std::array<std::array<float, 3>, 64> jbMax{};
                        std::array<U8, 64> jbUsed{};
                        float lMinX = 1e30f, lMinY = 1e30f, lMinZ = 1e30f;
                        float lMaxX = -1e30f, lMaxY = -1e30f, lMaxZ = -1e30f;
                        const bool hasWeightedJoints = (numJoints > 0u && refMesh != nullptr && weights != nullptr);

                        for (U32 vi = 0u; vi < numVerts; ++vi)
                        {
                            const F32* cp = coords[vi].getF32ptr();
                            const F32* np = norms ? norms[vi].getF32ptr() : nullptr;
                            const float px = std::isfinite(cp[0]) ? cp[0] : 0.0f;
                            const float py = std::isfinite(cp[1]) ? cp[1] : 0.0f;
                            const float pz = std::isfinite(cp[2]) ? cp[2] : 0.0f;
                            const float nx = (np && std::isfinite(np[0])) ? np[0] : 0.0f;
                            const float ny = (np && std::isfinite(np[1])) ? np[1] : 0.0f;
                            const float nz = (np && std::isfinite(np[2])) ? np[2] : 1.0f;
                            const float u = (uvs && std::isfinite(uvs[vi].mV[0])) ? uvs[vi].mV[0] : 0.0f;
                            const float v = (uvs && std::isfinite(uvs[vi].mV[1])) ? uvs[vi].mV[1] : 0.0f;

                            lMinX = std::min(lMinX, px);
                            lMinY = std::min(lMinY, py);
                            lMinZ = std::min(lMinZ, pz);
                            lMaxX = std::max(lMaxX, px);
                            lMaxY = std::max(lMaxY, py);
                            lMaxZ = std::max(lMaxZ, pz);

                            GpuRiggedBindVertex64& bv = rSlice.bindVerts[vi];
                            bv.pos[0] = px;
                            bv.pos[1] = py;
                            bv.pos[2] = pz;
                            bv.colorPacked = partColorPackedU32;
                            bv.norm[0] = nx;
                            bv.norm[1] = ny;
                            bv.norm[2] = nz;
                            bv.uv[0] = u;
                            bv.uv[1] = v;
                            bv.pad[0] = 0u;
                            bv.pad[1] = 0u;

                            auto expandJointBox = [&](U32 jIdx) noexcept {
                                if (!jbUsed[jIdx])
                                {
                                    jbUsed[jIdx] = 1u;
                                    jbMin[jIdx] = {px, py, pz};
                                    jbMax[jIdx] = {px, py, pz};
                                }
                                else
                                {
                                    jbMin[jIdx][0] = std::min(jbMin[jIdx][0], px);
                                    jbMin[jIdx][1] = std::min(jbMin[jIdx][1], py);
                                    jbMin[jIdx][2] = std::min(jbMin[jIdx][2], pz);
                                    jbMax[jIdx][0] = std::max(jbMax[jIdx][0], px);
                                    jbMax[jIdx][1] = std::max(jbMax[jIdx][1], py);
                                    jbMax[jIdx][2] = std::max(jbMax[jIdx][2], pz);
                                }
                            };

                            if (hasWeightedJoints)
                            {
                                const float rawW = std::isfinite(weights[vi]) ? weights[vi] : 0.0f;
                                const float wClamped = std::clamp(rawW, 0.0f, static_cast<float>(numJoints - 1u));
                                const U32 jFloor = static_cast<U32>(std::floor(wClamped));
                                const U32 jNext = std::min<U32>(jFloor + 1u, numJoints - 1u);
                                const float frac = std::clamp(wClamped - static_cast<float>(jFloor), 0.0f, 1.0f);
                                const float w0 = 1.0f - frac;
                                const float w1 = frac;
                                bv.jointsPacked = jFloor | (jNext << 8u);
                                bv.weights[0] = w0;
                                bv.weights[1] = w1;
                                bv.weights[2] = 0.0f;
                                bv.weights[3] = 0.0f;
                                if (w0 > 0.0f) expandJointBox(jFloor);
                                if (w1 > 0.0f && jNext != jFloor) expandJointBox(jNext);
                            }
                            else
                            {
                                bv.jointsPacked = 0u;
                                bv.weights[0] = 1.0f;
                                bv.weights[1] = 0.0f;
                                bv.weights[2] = 0.0f;
                                bv.weights[3] = 0.0f;
                                expandJointBox(0u);
                            }
                        }

                        rSlice.localBindMin = (lMinX <= lMaxX) ? std::array<float, 3>{lMinX, lMinY, lMinZ} : std::array<float, 3>{0.0f, 0.0f, 0.0f};
                        rSlice.localBindMax = (lMinX <= lMaxX) ? std::array<float, 3>{lMaxX, lMaxY, lMaxZ} : std::array<float, 3>{0.0f, 0.0f, 0.0f};
                        rSlice.jointBindBoxes.clear();
                        const U32 boxLimit = hasWeightedJoints ? numJoints : 1u;
                        for (U32 ji = 0u; ji < boxLimit; ++ji)
                        {
                            if (jbUsed[ji])
                            {
                                rSlice.jointBindBoxes.push_back(D3D12RiggedJointBindAabb{
                                    static_cast<std::uint8_t>(ji), jbMin[ji], jbMax[ji]});
                            }
                        }
                        rSlice.jointBindBoxes.shrink_to_fit();
                        populateClassicLocalIndices();
                        syncRiggedSliceHeapBytes(rSlice);
                    }

                    const U32 checkIdxCount = rAlreadyInRiggedArena
                        ? rSlice.emittedIndexCount
                        : static_cast<U32>(rSlice.localIndices.size());
                    if (checkIdxCount < 3u)
                    {
                        break;
                    }

                    const bool inRiggedArena = ensureSliceInRiggedBindArena(rSlice, polySliceKey, avatarp);
                    const bool hasPersistentSkinnedSlot =
                        inRiggedArena && ensureSlicePersistentSkinnedSlot(rSlice, numVerts);
                    canGpuSkinThisSlice = inRiggedArena && hasPersistentSkinnedSlot;
                }
                bodySliceTimer.stop();

                if (canGpuSkinThisSlice)
                {
                    BodyStageTimer bodySkinTimer(bodyStageProfile ? &bodyStageProfile->bodySkinMs : nullptr);
                    // Round 28c + Round 51: classic system body parts clamp skin cadence to <= 2 frames
                    // (avoiding 0.55 s head/body lag on distant half-loaded Linden bodies) and force
                    // all body parts of the same avatar onto a shared pose refresh frame whenever any
                    // part is freshly admitted (lastGpuSkinnedFrame == 0).
                    struct ClassicBodyPoseSyncSlot
                    {
                        const LLVOAvatar* av = nullptr;
                        U32 syncUntilFrame = 0u;
                    };
                    static thread_local std::array<ClassicBodyPoseSyncSlot, 64u> sClassicBodySyncSlots{};
                    ClassicBodyPoseSyncSlot& syncSlot = sClassicBodySyncSlots[avatarLocalId & 63u];
                    const bool forcedBodyPartSync =
                        (syncSlot.av == avatarp) && (frameNum <= syncSlot.syncUntilFrame);
                    if (rSlice.lastGpuSkinnedFrame == 0u)
                    {
                        syncSlot.av = avatarp;
                        syncSlot.syncUntilFrame = frameNum + 1u;
                    }
                    const U32 avatarStagger = firedodo_d3d12_avatar_skin_cadence::avatarStagger(
                        reinterpret_cast<std::uintptr_t>(avatarp), avatarLocalId);
                    const U32 effCadence =
                        firedodo_d3d12_hybrid_impostor::effectiveClassicBodySkinCadence(avThrottleFrames);
                    const bool cadenceRefreshNow =
                        firedodo_d3d12_avatar_skin_cadence::refreshesThisFrame(effCadence, frameNum, avatarStagger);
                    const bool allowPoseRefreshThisFrame = cadenceRefreshNow || forcedBodyPartSync;
                    if (forcedBodyPartSync && !cadenceRefreshNow)
                    {
                        firedodo_d3d12_hybrid_impostor::sHybridTelemetry.classicBodySyncCount.fetch_add(
                            1u, std::memory_order_relaxed);
                    }
                    const bool allowPrevVelocityPalette = (effCadence <= 1u);
                    const bool canSkipThrottledPaletteResolve =
                        !allowPoseRefreshThisFrame &&
                        rPolyMetaValid &&
                        rSlice.hasValidBounds &&
                        rSlice.lastGpuSkinnedFrame != 0u &&
                        rSlice.riggedArenaGeneration == sRiggedBindArenaGeneration &&
                        rSlice.skinnedArenaGeneration == sRiggedBindArenaGeneration;

                    std::uint64_t skinPaletteHash = rSlice.skinPaletteHash;
                    if (canSkipThrottledPaletteResolve)
                    {
                        sP23ThrottledPaletteUpdatesSkippedTotal.fetch_add(1u, std::memory_order_relaxed);
                    }
                    else
                    {
                        skinPaletteHash = computeClassicPoseHash();
                    }

                    const bool needBoundsUpdate =
                        !canSkipThrottledPaletteResolve &&
                        (!rSlice.hasValidBounds ||
                         !rPolyMetaValid ||
                         (allowPoseRefreshThisFrame && rSlice.skinPaletteHash != skinPaletteHash));
                    const bool needJointMatsForGpuSkin =
                        (rSlice.lastGpuSkinnedFrame == 0u) ||
                        (allowPoseRefreshThisFrame && (skinPaletteHash != rSlice.lastGpuSkinnedPoseHash));

                    std::array<LLMatrix4a, 64> localJointMats{};
                    U32 activePaletteCount = (numJoints > 0u && refMesh && weights) ? numJoints : 1u;
                    if (needBoundsUpdate || needJointMatsForGpuSkin)
                    {
                        buildClassicJointMats(localJointMats, activePaletteCount);
                    }

                    if (needBoundsUpdate)
                    {
                        rSlice.hasValidBounds = false;
                        float minWx = 1e30f, minWy = 1e30f, minWz = 1e30f;
                        float maxWx = -1e30f, maxWy = -1e30f, maxWz = -1e30f;
                        auto accumBindBox = [&](
                            const std::array<float, 3>& bMin,
                            const std::array<float, 3>& bMax,
                            const F32* m) noexcept {
                            const float cx = 0.5f * (bMin[0] + bMax[0]);
                            const float cy = 0.5f * (bMin[1] + bMax[1]);
                            const float cz = 0.5f * (bMin[2] + bMax[2]);
                            const float hx = 0.5f * std::max(0.0f, bMax[0] - bMin[0]);
                            const float hy = 0.5f * std::max(0.0f, bMax[1] - bMin[1]);
                            const float hz = 0.5f * std::max(0.0f, bMax[2] - bMin[2]);
                            const float wcx = cx * m[0] + cy * m[4] + cz * m[8] + m[12];
                            const float wcy = cx * m[1] + cy * m[5] + cz * m[9] + m[13];
                            const float wcz = cx * m[2] + cy * m[6] + cz * m[10] + m[14];
                            const float whx = hx * std::fabs(m[0]) + hy * std::fabs(m[4]) + hz * std::fabs(m[8]);
                            const float why = hx * std::fabs(m[1]) + hy * std::fabs(m[5]) + hz * std::fabs(m[9]);
                            const float whz = hx * std::fabs(m[2]) + hy * std::fabs(m[6]) + hz * std::fabs(m[10]);
                            if (std::isfinite(wcx) && std::isfinite(wcy) && std::isfinite(wcz) &&
                                std::isfinite(whx) && std::isfinite(why) && std::isfinite(whz))
                            {
                                minWx = std::min(minWx, wcx - whx);
                                minWy = std::min(minWy, wcy - why);
                                minWz = std::min(minWz, wcz - whz);
                                maxWx = std::max(maxWx, wcx + whx);
                                maxWy = std::max(maxWy, wcy + why);
                                maxWz = std::max(maxWz, wcz + whz);
                            }
                        };
                        if (!rSlice.jointBindBoxes.empty())
                        {
                            for (const auto& jb : rSlice.jointBindBoxes)
                            {
                                const U32 jIdx = std::min<U32>(jb.jointIdx, activePaletteCount - 1u);
                                accumBindBox(jb.minP, jb.maxP, localJointMats[jIdx].getF32ptr());
                            }
                        }
                        else
                        {
                            accumBindBox(rSlice.localBindMin, rSlice.localBindMax, localJointMats[0].getF32ptr());
                        }
                        std::array<float, 3> pelvisW{};
                        std::array<float, 3> rootW{};
                        bool hasPelvisW = false;
                        bool hasRootW = false;
                        resolveAvatarPelvisAndRootWorld(avatarp, pelvisW, hasPelvisW, rootW, hasRootW);
                        const bool finiteGeomBox =
                            (minWx <= maxWx && minWy <= maxWy && minWz <= maxWz) &&
                            std::isfinite(minWx) && std::isfinite(minWy) && std::isfinite(minWz) &&
                            std::isfinite(maxWx) && std::isfinite(maxWy) && std::isfinite(maxWz);
                        const float geomMaxExt = finiteGeomBox
                            ? (0.5f * std::max({maxWx - minWx, maxWy - minWy, maxWz - minWz}))
                            : 0.0f;
                        if (finiteGeomBox && std::isfinite(geomMaxExt) && geomMaxExt > 1e-5f)
                        {
                            rSlice.geomMaxHalfExtent = geomMaxExt;
                            const float refCx = 0.5f * (minWx + maxWx);
                            const float refCy = 0.5f * (minWy + maxWy);
                            const float refCz = 0.5f * (minWz + maxWz);
                            if (numJoints > 0u && refMesh && weights)
                            {
                                for (U32 ji = 0u; ji < numJoints; ++ji)
                                {
                                    const LLJointRenderData* jrd = refMesh->mJointRenderData[ji];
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
                                partWorldMat.mMatrix[3][0],
                                partWorldMat.mMatrix[3][1],
                                partWorldMat.mMatrix[3][2],
                                refCx, refCy, refCz,
                                12.0f * 12.0f, 0.0f, 0.0f,
                                minWx, minWy, minWz, maxWx, maxWy, maxWz);
                            if (hasPelvisW)
                            {
                                unionRiggedEnvelopePoint(
                                    pelvisW[0], pelvisW[1], pelvisW[2],
                                    refCx, refCy, refCz,
                                    12.0f * 12.0f, 0.20f, 0.25f,
                                    minWx, minWy, minWz, maxWx, maxWy, maxWz);
                            }
                            if (hasRootW)
                            {
                                unionRiggedEnvelopePoint(
                                    rootW[0], rootW[1], rootW[2],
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
                        rSlice.skinPaletteHash = skinPaletteHash;
                        rSlice.lastSkinFrame = frameNum;
                    }

                    const U32 outSkinnedBaseVert = dispatchOrReuseGpuSkinnedSlice(
                        rSlice,
                        numVerts,
                        allowPoseRefreshThisFrame,
                        allowPrevVelocityPalette,
                        skinPaletteHash,
                        skinPaletteHash,
                        nullptr,
                        localJointMats.data(),
                        activePaletteCount,
                        avatarp,
                        nullptr,
                        avatarPartKey,
                        avatarLocalId);
                    bodySkinTimer.stop();

                    Step2aCpuScope bodyEmitScope(bodyStageProfile ? &bodyStageProfile->bodyEmitMs : nullptr);
                    D3D12NativeMeshDrawItem draw{};
                    draw.drawId = avatarLocalId;
                    draw.firstIndex = rSlice.riggedArenaFirstIdx;
                    draw.indexCount = rSlice.emittedIndexCount;
                    draw.baseVertex = static_cast<S32>(outSkinnedBaseVert);
                    draw.textureSlot = partTexSlot;
                    draw.pipelineKind = isJellyDoll ? 0u : (partIsTransparent ? 2u : 1u);
                    draw.hasLocalCenter = rSlice.hasValidBounds;
                    draw.localCenter = rSlice.worldCenter;
                    draw.worldHalfExtents = rSlice.worldHalfExtents;
                    draw.worldMatrixCamRel = {
                        1.0f, 0.0f, 0.0f, -camOriginArr[0],
                        0.0f, 1.0f, 0.0f, -camOriginArr[1],
                        0.0f, 0.0f, 1.0f, -camOriginArr[2],
                        0.0f, 0.0f, 0.0f,  1.0f};
                    draw.baseColor = isJellyDoll ? jellyColor : std::array<float, 4>{1.0f, 1.0f, 1.0f, 1.0f};
                    draw.materialParams = std::array<float, 4>{1.0f, 0.0f, 0.0f, 0.0f};
                    draw.texCoordScaleBias = {
                        1.0f,
                        1.0f,
                        alphaCutoff,
                        partIsTransparent ? 1.0f : 0.0f};
                    populateRiggedDrawMetadata(draw, avatarp, avatarLocalId, partIsTransparent);
                    draw.materialFlags |= kFiredodoGpuSkinnedArenaFlag;
                    draw.dxrSliceVertexCount = numVerts;
                    draw.dxrSliceRevision = (rSlice.lastGpuSkinnedPoseHash != 0u) ? rSlice.lastGpuSkinnedPoseHash : 1ull;
                    draw.dxrSliceSourceVbo = polySliceKey;
                    draw.usePreviousSkinnedPosition = rSlice.usePreviousSkinnedPosition;
                    if (hidePartInMainView || activeHarvestHideInMainCameraView)
                    {
                        draw.hideInMainCameraView = true;
                    }
                    if (isJellyDoll)
                    {
                        draw.materialFlags |= (kMatFlagImpostorSolidJellyDoll | kMatFlagUnlitFullbright);
                    }
                    pushMergedDraw(draw, 0u);
                    ++riggedArenaDrawsEmittedThisFrame;
                    addedAny = true;
                    // Only emit the single highest-resolution active LOD mesh for this joint
                    break;
                }

                // CPU fallback strictly for sBakeRedirect.active impostor bakes or when SkinnedOutputArena is unavailable.
                // Round 11: Never allow non-self main-view classic Linden bodies to sneak through CPU
                // skinning when RiggedBindArena cannot admit their rigged mesh attachments (prevents
                // naked Linden bodies under arena pressure).
                const bool isSelfPolyAv = (avatarp != nullptr && avatarp->isSelf());
                if (!isSelfPolyAv && !isJellyDoll && !sBakeRedirect.active)
                {
                    break;
                }
                if (!sBakeRedirect.suppressMainScene &&
                    (plannedDynVerts + numVerts > kMaxDirectNativeSceneVertices ||
                     plannedDynIndices + (numFaces * 3u) > kMaxDirectNativeSceneIndices))
                {
                    if (sBakeRedirect.active)
                    {
                        sBakeRedirect.hasIncompleteBake = true;
                    }
                    break;
                }

                const bool rCpuFallbackValid =
                    rPolyMetaValid &&
                    (rSlice.skinnedVerts.size() == numVerts) &&
                    (rSlice.unpackedWeights.size() == ((numJoints > 0u && weights != nullptr) ? numVerts : 0u)) &&
                    (rSlice.localIndices.size() >= 3u);

                if (!rCpuFallbackValid)
                {
                    rSlice.mappedVertsPtr = coords;
                    rSlice.mappedIdxPtr = faces;
                    rSlice.vStart = 0u;
                    rSlice.vCount = numVerts;
                    rSlice.iOffset = 0u;
                    rSlice.iCount = numFaces * 3u;
                    rSlice.contentHash = morphPoseHash;
                    rSlice.uvXformHash = partColorPack;
                    rSlice.hasValidBounds = false;
                    rSlice.skinnedVerts.resize(numVerts);
                    rSlice.skinnedVerts.shrink_to_fit();
                    for (U32 vi = 0u; vi < numVerts; ++vi)
                    {
                        D3D12NativeSceneVertex& sv = rSlice.skinnedVerts[vi];
                        sv.uv[0] = uvs ? uvs[vi].mV[0] : 0.0f;
                        sv.uv[1] = uvs ? uvs[vi].mV[1] : 0.0f;
                        sv.color[0] = partRgba[0];
                        sv.color[1] = partRgba[1];
                        sv.color[2] = partRgba[2];
                        sv.color[3] = partRgba[3];
                    }
                    if (numJoints > 0u && weights != nullptr)
                    {
                        rSlice.unpackedWeights.resize(numVerts);
                        rSlice.unpackedWeights.shrink_to_fit();
                        for (U32 vi = 0u; vi < numVerts; ++vi)
                        {
                            const float wVal = std::max(0.0f, weights[vi]);
                            const S32 jFloor = llclamp(static_cast<S32>(wVal), 0, static_cast<S32>(numJoints - 1u));
                            const S32 jNext = std::min<S32>(jFloor + 1, static_cast<S32>(numJoints - 1u));
                            const float frac = std::clamp(wVal - static_cast<float>(jFloor), 0.0f, 1.0f);
                            D3D12PreunpackedRiggedWeight& uw = rSlice.unpackedWeights[vi];
                            if (frac <= 1e-4f || frac >= 0.9999f || jFloor == jNext)
                            {
                                uw.idx[0] = static_cast<std::uint8_t>((frac >= 0.9999f) ? jNext : jFloor);
                                uw.idx[1] = 0u;
                                uw.weight[0] = 1.0f;
                                uw.weight[1] = 0.0f;
                                uw.activeCount = 1u;
                            }
                            else
                            {
                                uw.idx[0] = static_cast<std::uint8_t>(jFloor);
                                uw.idx[1] = static_cast<std::uint8_t>(jNext);
                                uw.weight[0] = 1.0f - frac;
                                uw.weight[1] = frac;
                                uw.activeCount = 2u;
                            }
                        }
                    }
                    else
                    {
                        rSlice.unpackedWeights.clear();
                    }
                    populateClassicLocalIndices();
                    syncRiggedSliceHeapBytes(rSlice);
                }

                if (rSlice.localIndices.size() < 3u)
                {
                    break;
                }

                // Round 28c: the same refresh frames as the GPU path and the avatar's rigged parts.
                const bool throttledSkipPoseHash =
                    !sBakeRedirect.active &&
                    rCpuFallbackValid &&
                    rSlice.hasValidBounds &&
                    !firedodo_d3d12_avatar_skin_cadence::refreshesThisFrame(
                        avThrottleFrames, frameNum,
                        firedodo_d3d12_avatar_skin_cadence::avatarStagger(
                            reinterpret_cast<std::uintptr_t>(avatarp), avatarLocalId));

                std::uint64_t partPoseHash = rSlice.skinPaletteHash;
                if (!throttledSkipPoseHash)
                {
                    partPoseHash = computeClassicPoseHash();
                }

                bool needReskin = !throttledSkipPoseHash && (!rCpuFallbackValid || !rSlice.hasValidBounds || (rSlice.skinPaletteHash != partPoseHash));
                if (needReskin)
                {
                    rSlice.skinPaletteHash = partPoseHash;
                    rSlice.lastSkinFrame = frameNum;
                }

                const U32 idxCount = static_cast<U32>(rSlice.localIndices.size());
                if (sBakeRedirect.active)
                {
                    if (needReskin || rSlice.skinnedVerts.size() < numVerts || !rSlice.hasValidBounds)
                    {
                        std::array<LLMatrix4a, 64> localJointMats{};
                        U32 activePaletteCount = 1u;
                        buildClassicJointMats(localJointMats, activePaletteCount);
                        if (rSlice.skinnedVerts.size() < numVerts)
                        {
                            rSlice.skinnedVerts.resize(numVerts);
                        }
                        D3D12NativeSceneVertex* const skinnedVertsPtr = rSlice.skinnedVerts.data();
                        const D3D12PreunpackedRiggedWeight* const unpackedWeightsPtr = rSlice.unpackedWeights.data();
                        const std::size_t unpackedWeightsCount = rSlice.unpackedWeights.size();
                        auto skinAvatarVertex = [&](U32 vi,
                                                    float& cMinX, float& cMinY, float& cMinZ,
                                                    float& cMaxX, float& cMaxY, float& cMaxZ) noexcept {
                            const F32* cp = coords[vi].getF32ptr();
                            const F32* np = norms ? norms[vi].getF32ptr() : nullptr;
                            float vx = cp[0], vy = cp[1], vz = cp[2];
                            float nx = (np && std::isfinite(np[0])) ? np[0] : 0.0f;
                            float ny = (np && std::isfinite(np[1])) ? np[1] : 0.0f;
                            float nz = (np && std::isfinite(np[2])) ? np[2] : 1.0f;
                            if (numJoints > 0u && weights && vi < unpackedWeightsCount)
                            {
                                const D3D12PreunpackedRiggedWeight& uw = unpackedWeightsPtr[vi];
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
                                const LLVector3 wPos = LLVector3(vx, vy, vz) * partWorldMat;
                                vx = wPos.mV[0];
                                vy = wPos.mV[1];
                                vz = wPos.mV[2];
                            }
                            if (std::isfinite(vx) && std::isfinite(vy) && std::isfinite(vz))
                            {
                                cMinX = std::min(cMinX, vx);
                                cMinY = std::min(cMinY, vy);
                                cMinZ = std::min(cMinZ, vz);
                                cMaxX = std::max(cMaxX, vx);
                                cMaxY = std::max(cMaxY, vy);
                                cMaxZ = std::max(cMaxZ, vz);
                            }
                            else
                            {
                                vx = 0.0f;
                                vy = 0.0f;
                                vz = 0.0f;
                            }
                            D3D12NativeSceneVertex& sv = skinnedVertsPtr[vi];
                            sv.position[0] = vx;
                            sv.position[1] = vy;
                            sv.position[2] = vz;
                            sv.normal[0] = nx;
                            sv.normal[1] = ny;
                            sv.normal[2] = nz;
                        };
                        float minWx = 1e30f, minWy = 1e30f, minWz = 1e30f;
                        float maxWx = -1e30f, maxWy = -1e30f, maxWz = -1e30f;
                        constexpr U32 kAvatarSkinChunkSize = 512u;
                        if (numVerts >= 1024u)
                        {
                            const std::size_t chunkCount =
                                (static_cast<std::size_t>(numVerts) + kAvatarSkinChunkSize - 1u) /
                                kAvatarSkinChunkSize;
                            static thread_local std::vector<std::array<float, 6>> sSkinChunkBounds;
                            sSkinChunkBounds.assign(
                                chunkCount,
                                std::array<float, 6>{1e30f, 1e30f, 1e30f, -1e30f, -1e30f, -1e30f});
                            std::array<float, 6>* const boundsPtr = sSkinChunkBounds.data();
                            FiredodoD3D12MultiCorePool::instance().parallelFor(
                                chunkCount,
                                [&, boundsPtr](std::size_t ci) {
                                    const U32 vBegin = static_cast<U32>(ci * kAvatarSkinChunkSize);
                                    const U32 vEnd = std::min<U32>(numVerts, vBegin + kAvatarSkinChunkSize);
                                    float bMinX = 1e30f, bMinY = 1e30f, bMinZ = 1e30f;
                                    float bMaxX = -1e30f, bMaxY = -1e30f, bMaxZ = -1e30f;
                                    for (U32 vi = vBegin; vi < vEnd; ++vi)
                                    {
                                        skinAvatarVertex(vi, bMinX, bMinY, bMinZ, bMaxX, bMaxY, bMaxZ);
                                    }
                                    boundsPtr[ci] = {bMinX, bMinY, bMinZ, bMaxX, bMaxY, bMaxZ};
                                });
                            for (std::size_t ci = 0u; ci < chunkCount; ++ci)
                            {
                                const auto& cb = sSkinChunkBounds[ci];
                                minWx = std::min(minWx, cb[0]);
                                minWy = std::min(minWy, cb[1]);
                                minWz = std::min(minWz, cb[2]);
                                maxWx = std::max(maxWx, cb[3]);
                                maxWy = std::max(maxWy, cb[4]);
                                maxWz = std::max(maxWz, cb[5]);
                            }
                        }
                        else
                        {
                            for (U32 vi = 0u; vi < numVerts; ++vi)
                            {
                                skinAvatarVertex(vi, minWx, minWy, minWz, maxWx, maxWy, maxWz);
                            }
                        }
                        if (minWx <= maxWx && minWy <= maxWy && minWz <= maxWz)
                        {
                            const LLVector3 avRenderPos = avatarp->getRenderPosition();
                            if (std::isfinite(avRenderPos.mV[0]) &&
                                std::isfinite(avRenderPos.mV[1]) &&
                                std::isfinite(avRenderPos.mV[2]))
                            {
                                const float gcx = 0.5f * (minWx + maxWx);
                                const float gcy = 0.5f * (minWy + maxWy);
                                const float gcz = 0.5f * (minWz + maxWz);
                                const float odx = avRenderPos.mV[0] - gcx;
                                const float ody = avRenderPos.mV[1] - gcy;
                                const float odz = avRenderPos.mV[2] - gcz;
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
                            rSlice.hasValidBounds = finalizeConservativeRiggedAabb(
                                minWx, minWy, minWz, maxWx, maxWy, maxWz,
                                rSlice.worldCenter, rSlice.worldHalfExtents);
                        }
                        needReskin = false;
                    }
                    const U32 bakeBaseV = static_cast<U32>(impostorBakeVerts.size());
                    const U32 bakeFirstI = static_cast<U32>(impostorBakeIndices.size());
                    impostorBakeVerts.insert(
                        impostorBakeVerts.end(),
                        rSlice.skinnedVerts.begin(),
                        rSlice.skinnedVerts.begin() + numVerts);
                    impostorBakeIndices.insert(
                        impostorBakeIndices.end(),
                        rSlice.localIndices.begin(),
                        rSlice.localIndices.end());
                    sBakeRedirect.hasDynOverride = true;
                    sBakeRedirect.overrideBaseVert = static_cast<S32>(bakeBaseV);
                    sBakeRedirect.overrideFirstIdx = bakeFirstI;
                }

                U32 baseVert = 0u;
                U32 firstIdx = 0u;
                if (!sBakeRedirect.suppressMainScene)
                {
                    if (!needReskin && rSlice.lastDynamicSceneSerial == dynamicSceneSerial)
                    {
                        baseVert = rSlice.emittedBaseVert;
                        firstIdx = rSlice.emittedFirstIdx;
                    }
                    else
                    {
                        baseVert = static_cast<U32>(plannedDynVerts);
                        firstIdx = static_cast<U32>(plannedDynIndices);
                        plannedDynVerts += numVerts;
                        plannedDynIndices += idxCount;
                        rSlice.lastDynamicSceneSerial = dynamicSceneSerial;
                        rSlice.emittedBaseVert = baseVert;
                        rSlice.emittedFirstIdx = firstIdx;

                        PendingDynamicPackJob avJob{};
                        avJob.kind = DynPackJobKind::ClassicAvatarJoint;
                        avJob.avatarSlice = &rSlice;
                        avJob.avatarCoords = coords;
                        avJob.avatarNorms = norms;
                        avJob.avatarWeights = weights;
                        avJob.avatarRefMesh = refMesh;
                        avJob.avatarPartWorldMat = partWorldMat;
                        avJob.avatarNumJoints = numJoints;
                        avJob.vertCount = numVerts;
                        avJob.idxCount = idxCount;
                        avJob.dstBaseVert = baseVert;
                        avJob.dstFirstIdx = firstIdx;
                        avJob.avatarDrawIdx = static_cast<U32>(mergedDraws.size());
                        avJob.avatarNeedReskin = needReskin;
                        if (needReskin)
                        {
                            resolveAvatarPelvisAndRootWorld(
                                avatarp,
                                avJob.avatarPelvisWorld,
                                avJob.hasAvatarPelvisWorld,
                                avJob.avatarRootWorld,
                                avJob.hasAvatarRootWorld);
                        }
                        sPendingDynPackJobs.push_back(avJob);
                    }
                }

                D3D12NativeMeshDrawItem draw{};
                draw.drawId = avatarLocalId;
                draw.firstIndex = firstIdx;
                draw.indexCount = idxCount;
                draw.baseVertex = static_cast<S32>(baseVert);
                draw.textureSlot = partTexSlot;
                draw.pipelineKind = isJellyDoll ? 0u : (partIsTransparent ? 2u : 1u);
                if (hidePartInMainView || activeHarvestHideInMainCameraView)
                {
                    draw.hideInMainCameraView = true;
                }
                draw.hasLocalCenter = rSlice.hasValidBounds;
                draw.localCenter = rSlice.worldCenter;
                draw.worldHalfExtents = rSlice.worldHalfExtents;
                draw.worldMatrixCamRel = {
                    1.0f, 0.0f, 0.0f, -camOriginArr[0],
                    0.0f, 1.0f, 0.0f, -camOriginArr[1],
                    0.0f, 0.0f, 1.0f, -camOriginArr[2],
                    0.0f, 0.0f, 0.0f,  1.0f};
                draw.baseColor = isJellyDoll ? jellyColor : std::array<float, 4>{1.0f, 1.0f, 1.0f, 1.0f};
                draw.materialParams = std::array<float, 4>{1.0f, 0.0f, 0.0f, 0.0f};
                draw.texCoordScaleBias = {
                    1.0f,
                    1.0f,
                    alphaCutoff,
                    partIsTransparent ? 1.0f : 0.0f};
                populateRiggedDrawMetadata(draw, avatarp, avatarLocalId, partIsTransparent);
                if (isJellyDoll)
                {
                    draw.materialFlags |= (kMatFlagImpostorSolidJellyDoll | kMatFlagUnlitFullbright);
                }
                pushMergedDraw(draw, 0u);
                sBakeRedirect.hasDynOverride = false;
                addedAny = true;
                // Only emit the single highest-resolution active LOD mesh for this joint
                break;
            }
        }
        return addedAny;
    };

    auto appendAvatarJointTree = [&](
        auto& self,
        LLJoint* joint,
        LLVOAvatar* avatarp,
        U32 avatarLocalId,
        U32 avThrottleFrames,
        float avDistSq = 0.0f,
        bool isJellyDoll = false,
        const std::array<float, 4>& jellyColor = {1.0f, 1.0f, 1.0f, 1.0f}) -> bool {
        if (!joint || !avatarp) return false;
        LLAvatarJoint* avJoint = static_cast<LLAvatarJoint*>(joint);
        if (!isJellyDoll && !isAvatarJointNodeVisible(avJoint))
        {
            return false;
        }
        bool addedAny = false;
        if (!avJoint->mMeshParts.empty())
        {
            addedAny = appendAvatarMeshJoint(
                avJoint, avatarp, avatarLocalId, avThrottleFrames, avDistSq, isJellyDoll, jellyColor);
        }
        for (LLJoint* child : joint->mChildren)
        {
            if (self(self, child, avatarp, avatarLocalId, avThrottleFrames, avDistSq, isJellyDoll, jellyColor))
            {
                addedAny = true;
            }
        }
        return addedAny;
    };

    if (sAvatarAttachmentKeys.size() > 256u)
    {
        sAvatarAttachmentKeys.clear();
    }

    sPendingStep2bAvatarAttachments.clear();
    const std::span<LLViewerJointAttachment* const> frameAttachmentPoints(sFrameActiveAvatarAttachmentPoints);

    auto stampAllAvatarAttachmentsRendered = [&](LLVOAvatar* av, const AvatarAttachmentRange& attachments, std::uint64_t avDirtyEpoch) {
        if (!av) return;
        CachedAvatarAttachmentKeys& stEntry = sAvatarAttachmentKeys[av];
        const LLViewerRegion* avRegion = av->getRegion();
        const U32 ttlFrames = 64u + (static_cast<U32>(av->getLocalID()) & 31u);
        if (stEntry.avId == av->getID() &&
            stEntry.avRegion == avRegion &&
            stEntry.childrenRevision == avDirtyEpoch &&
            stEntry.lastAttKeysRootCount == attachments.rootCount &&
            stEntry.lastAttKeysFrame != 0u &&
            frameNum >= stEntry.lastAttKeysFrame &&
            (frameNum - stEntry.lastAttKeysFrame) < ttlFrames)
        {
            for (std::uint64_t k : stEntry.cachedAttObjKeys64)
            {
                markObjKey64Rendered(k);
            }
            return;
        }
        stEntry.avId = av->getID();
        stEntry.avRegion = avRegion;
        stEntry.childrenRevision = avDirtyEpoch;
        stEntry.lastAttKeysRootCount = attachments.rootCount;
        stEntry.cachedAttObjKeys64.clear();
        static thread_local std::vector<LLViewerObject*> sStampAttStack;
        for (const auto* attPt : frameAttachmentPoints.subspan(attachments.firstPoint, attachments.pointCount))
        {
            for (const LLPointer<LLViewerObject>& attRoot : attPt->mAttachedObjects)
            {
                if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment()) continue;
                sStampAttStack.clear();
                sStampAttStack.push_back(attRoot.get());
                while (!sStampAttStack.empty())
                {
                    LLViewerObject* curObj = sStampAttStack.back();
                    sStampAttStack.pop_back();
                    const std::uint64_t k = makeObjKey64(curObj);
                    if (k != 0u)
                    {
                        stEntry.cachedAttObjKeys64.push_back(k);
                        markObjKey64Rendered(k);
                    }
                    for (const LLPointer<LLViewerObject>& childObj : curObj->getChildren())
                    {
                        if (childObj.notNull() && !childObj->isDead() && !childObj->isHUDAttachment())
                        {
                            sStampAttStack.push_back(childObj.get());
                        }
                    }
                }
            }
        }
        stEntry.lastAttKeysFrame = frameNum;
    };

    // Round 32: the attachment walk of an avatar reads, prim after prim, the object, its drawable and
    // faces, the texture entries, the rigged replay record with its face stamps and the cached slices,
    // and each read waits for the one before it. This pass goes over the avatar's attachment prims
    // first, one level of that chain at a time, so the cache misses of all its prims overlap. It only
    // reads and prefetches, so the walk does the same work as before on warm cache lines.
    // Round 35: the pass warms the prims a chunk at a time, in the order of the walk. The first chunk
    // is warmed before the walk, and the walk warms the next chunk when it is half way through the
    // warmed prims. R32 warmed only the first 128 prims, so most prims of an avatar with hundreds of
    // them were read cold, and warming all of them at once evicts the first prims before the walk
    // reaches them. Small chunks keep the warmed lines in the first level cache until the walk reads
    // them: in the staged fixture, chunks of 8 to 16 prims measured best, 64 prims about 0.1 ms and
    // 128 prims about 0.4 ms slower per frame.
    static thread_local std::vector<const LLViewerObject*> sWarmWalkOrder;
    static thread_local std::vector<const LLViewerObject*> sWarmWalkStack;
    constexpr std::size_t kWarmChunkPrims = 16u;
    constexpr std::size_t kMaxWarmWalkPrims = 16384u;
    // Round 35: the prims that the walk below harvests, in its order: per point and root, the root and
    // then its linked prims depth first, the children popped from a stack in reverse, without dead
    // and HUD prims and their subtrees. Reads only.
    auto collectAvatarAttachmentWalkOrder = [&](const AvatarAttachmentRange& attachments, bool skipHiddenSelfPoints) {
        sWarmWalkOrder.clear();
        for (const auto* attPt : frameAttachmentPoints.subspan(attachments.firstPoint, attachments.pointCount))
        {
            if (skipHiddenSelfPoints && !attPt->getVisibleInFirstPerson())
            {
                continue;
            }
            for (const LLPointer<LLViewerObject>& attRoot : attPt->mAttachedObjects)
            {
                if (attRoot.notNull())
                {
                    _mm_prefetch(reinterpret_cast<const char*>(attRoot.get()), _MM_HINT_T0);
                    _mm_prefetch(reinterpret_cast<const char*>(&attRoot->getChildren()), _MM_HINT_T0);
                }
            }
            for (const LLPointer<LLViewerObject>& attRoot : attPt->mAttachedObjects)
            {
                if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment())
                {
                    continue;
                }
                if constexpr (kCacheAttachmentOwnerHierarchy)
                {
                    if (attRoot->getChildren().empty())
                    {
                        if (sWarmWalkOrder.size() < kMaxWarmWalkPrims)
                        {
                            sWarmWalkOrder.push_back(attRoot.get());
                        }
                        continue;
                    }
                    auto foundBr = sAttachmentBranches.find(attRoot.get());
                    if (foundBr != sAttachmentBranches.end() && foundBr->second.rootId == attRoot->getID())
                    {
                        const auto& brNodes = foundBr->second.nodes;
                        for (std::size_t ni = 0u; ni < brNodes.size() && sWarmWalkOrder.size() < kMaxWarmWalkPrims;)
                        {
                            const LLViewerObject* brObj = brNodes[ni].object;
                            if (brObj->isDead() || brObj->isHUDAttachment())
                            {
                                ni = brNodes[ni].end;
                                continue;
                            }
                            sWarmWalkOrder.push_back(brObj);
                            ++ni;
                        }
                        continue;
                    }
                }
                sWarmWalkStack.clear();
                sWarmWalkStack.push_back(attRoot.get());
                while (!sWarmWalkStack.empty() && sWarmWalkOrder.size() < kMaxWarmWalkPrims)
                {
                    const LLViewerObject* cur = sWarmWalkStack.back();
                    sWarmWalkStack.pop_back();
                    sWarmWalkOrder.push_back(cur);
                    const auto& children = cur->getChildren();
                    for (const LLPointer<LLViewerObject>& child : children)
                    {
                        if (child.notNull())
                        {
                            _mm_prefetch(reinterpret_cast<const char*>(child.get()), _MM_HINT_T0);
                            _mm_prefetch(reinterpret_cast<const char*>(&child->getChildren()), _MM_HINT_T0);
                        }
                    }
                    for (const LLPointer<LLViewerObject>& child : children)
                    {
                        if (child.notNull() && !child->isDead() && !child->isHUDAttachment())
                        {
                            sWarmWalkStack.push_back(child.get());
                        }
                    }
                }
            }
        }
    };
    // Warms the prims sWarmWalkOrder[begin, end).
    auto prefetchAvatarAttachmentWalk = [&](std::size_t begin, std::size_t end) {
        static thread_local std::vector<const LLViewerObject*> sWarmUnrendered;
        static thread_local std::vector<const LLDrawable*> sWarmDrawables;
        static thread_local std::vector<const CachedRiggedObjReplayRecord*> sWarmRecs;
        static thread_local std::vector<const LLFace*> sWarmFaces;
        static thread_local std::vector<const LLTextureEntry*> sWarmTes;
        const auto prefetchBytes = [](const void* p, std::size_t bytes) noexcept {
            const char* c = static_cast<const char*>(p);
            for (std::size_t off = 0u; off < bytes; off += 64u)
            {
                _mm_prefetch(c + off, _MM_HINT_T0);
            }
        };
        const std::span<const LLViewerObject* const> warmObjs(sWarmWalkOrder.data() + begin, end - begin);
        // Round 48: skip prims already rendered by Step 2bAv rigged maps (~93% of club attachments)
        // before chasing mDrawable, LLVolume, sCachedRiggedObjectFaces, LLFace, and LLTextureEntry.
        sWarmUnrendered.clear();
        for (const LLViewerObject* obj : warmObjs)
        {
            if (isObjKey64Rendered(makeObjKey64(obj)))
            {
                continue;
            }
            sWarmUnrendered.push_back(obj);
            _mm_prefetch(reinterpret_cast<const char*>(&obj->mDrawable), _MM_HINT_T0);
            _mm_prefetch(reinterpret_cast<const char*>(&obj->getID()), _MM_HINT_T0);
        }
        if (sWarmUnrendered.empty())
        {
            return;
        }
        // Drawables, volumes and replay records of the prims.
        sWarmDrawables.clear();
        sWarmRecs.clear();
        const bool haveReplayRecords = !sCachedRiggedObjectFaces.empty();
        for (const LLViewerObject* obj : sWarmUnrendered)
        {
            if (const LLDrawable* drw = obj->mDrawable.get())
            {
                prefetchBytes(drw, 128u);
                sWarmDrawables.push_back(drw);
            }
            if (const LLVolume* vol = obj->getVolume())
            {
                prefetchBytes(vol, 64u);
                prefetchBytes(&vol->getParams(), 64u);
            }
            if (haveReplayRecords)
            {
                const auto itRec = sCachedRiggedObjectFaces.find(makeObjKey64(obj));
                if (itRec != sCachedRiggedObjectFaces.end())
                {
                    sWarmRecs.push_back(&itRec->second);
                }
            }
        }
        // Face lists, face stamps and face templates.
        for (const LLDrawable* drw : sWarmDrawables)
        {
            if (!drw->isDead())
            {
                const auto& faces = drw->getFaces();
                prefetchBytes(faces.data(), faces.size() * sizeof(LLFace*));
            }
        }
        for (const CachedRiggedObjReplayRecord* rec : sWarmRecs)
        {
            prefetchBytes(rec->liveFaceStamps.data(), rec->liveFaceStamps.size() * sizeof(CachedRiggedLiveFaceStamp));
            prefetchBytes(rec->faces.data(), rec->faces.size() * sizeof(CachedRiggedObjFaceDesc));
        }
        // The faces and the cached slices of their templates.
        sWarmFaces.clear();
        for (const LLDrawable* drw : sWarmDrawables)
        {
            if (drw->isDead())
            {
                continue;
            }
            for (const LLFace* face : drw->getFaces())
            {
                if (face != nullptr)
                {
                    prefetchBytes(face, std::min<std::size_t>(sizeof(LLFace), 512u));
                    sWarmFaces.push_back(face);
                }
            }
        }
        for (const CachedRiggedObjReplayRecord* rec : sWarmRecs)
        {
            for (const CachedRiggedObjFaceDesc& fd : rec->faces)
            {
                const CachedRiggedSubDrawTemplate& tpl = fd.primarySubTemplate;
                if (tpl.cachedSlicePtr != nullptr && tpl.cachedSliceEraseEpoch == sRiggedSliceEraseEpoch)
                {
                    prefetchBytes(tpl.cachedSlicePtr, 320u);
                }
            }
        }
        // Texture entries and skin of the faces, then the materials of the entries.
        sWarmTes.clear();
        for (const LLFace* face : sWarmFaces)
        {
            if (const LLTextureEntry* te = face->getTextureEntry())
            {
                prefetchBytes(te, std::min<std::size_t>(sizeof(LLTextureEntry), 256u));
                sWarmTes.push_back(te);
            }
            if (face->mSkinInfo.notNull())
            {
                _mm_prefetch(reinterpret_cast<const char*>(&face->mSkinInfo->mHash), _MM_HINT_T0);
            }
        }
        for (const LLTextureEntry* te : sWarmTes)
        {
            if (const LLGLTFMaterial* gm = te->getGLTFRenderMaterial())
            {
                prefetchBytes(gm, 256u);
            }
        }
    };

    auto emitJellyOrFallbackHumanoid = [&](
        LLVOAvatar* avp,
        U32 avLocId,
        U32 throttleF,
        float dSq,
        const std::array<float, 4>& col) {
        if (!avp || avp->mRoot == nullptr) return;
        const auto& meshLodJoints = D3D12AvatarAppearanceAccessor::getMeshLod(*avp);
        if (!meshLodJoints.empty())
        {
            for (LLAvatarJoint* meshJoint : meshLodJoints)
            {
                appendAvatarMeshJoint(meshJoint, avp, avLocId, throttleF, dSq, true, col);
            }
        }
        else
        {
            appendAvatarJointTree(
                appendAvatarJointTree, avp->mRoot, avp, avLocId, throttleF, dSq, true, col);
        }
    };

    // Deterministic SL-Faithful Crowd Avatar Loop (1-view 512x512 camera-perspective impostors, 0 Bayer dither holes):
    // - Cached impostor avatars emit 1 GPU Impostor Billboard in O(1) and skip 3D harvesting.
    // - Up to 8 avatars/frame bake into the D3D12 GPU Impostor Atlas (including unrigged spatial-bridge attachments).
    // - AOA_NORMAL avatars NEVER fall back to JellyDoll silhouettes; only explicit AOA_JELLYDOLL / RLV silhouettes do.
    static thread_local std::uint64_t sPrevLive3DAvatarSetHash = 0u;
    static thread_local bool sHasCachedRiggedWatermarks = false;
    static thread_local U32 sCachedProtectedSelfRigged = 0u;
    static thread_local U32 sCachedLiveBindVerts = 0u;
    static thread_local U32 sCachedLiveBindIndices = 0u;
    static thread_local U32 sCachedLiveSkinnedVerts = 0u;
    sLive3DAvatarLocalIds.clear();
    std::uint64_t curLive3DAvatarSetHash = 14695981039346656037ULL;
    curLive3DAvatarCount = 0u;
    frameNormalImpostors = 0u;
    U32 frameJellyImpostors = 0u;
    U32 frameJelly3DEmits = 0u;
    U32 frameRlvSilhouetteJellyDolls = 0u;
    clubAvatarLoop = {};
    attStageProfile = nullptr;
    bodyStageProfile = nullptr;
    constexpr auto kMaxCrowdTexPrewarmBudget = std::chrono::microseconds(1000);
    ClubClock::duration frameCrowdTexPrewarmSpent{};
    const auto& prewarmCutoverSt = nativeCutoverState();
    const U32 prewarmWorldTexCommitSerial = prewarmCutoverSt.worldTexCommitSerialAtomic.load(std::memory_order_acquire);
    const bool skipCrowdTexPrewarm = isCameraMovingForBudget || (sActive3DCrowdCountThisFrame >= 48u);
    auto prewarmAvatarTexturesForCrowd = [&](LLVOAvatar* avp, bool isSelfAvatar, bool isImpostorTarget, U32 cloudGoalDim) {
        if (!avp || avp->isDead()) return;
        const U32 effCloudGoalDim = isImpostorTarget
            ? std::min<U32>(cloudGoalDim, firedodo_d3d12_cutover::kImpostorBakeMaxTexDim)
            : cloudGoalDim;
        const auto tAvPrewarmStart = ClubClock::now();
        auto prewarmBudgetExhausted = [&]() noexcept -> bool {
            return !isSelfAvatar &&
                   ((frameCrowdTexPrewarmSpent + (ClubClock::now() - tAvPrewarmStart)) >= kMaxCrowdTexPrewarmBudget);
        };
        auto prewarmTex = [&](LLViewerTexture* t, bool isNormalRole) {
            if (!t) return;
            const LLUUID& id = t->getID();
            if (id.isNull() ||
                id == IMG_DEFAULT ||
                id == IMG_DEFAULT_AVATAR ||
                id == IMG_INVISIBLE ||
                id == IMG_WHITE)
            {
                return;
            }
            const U64 texKey = worldTextureKeyForTex(t);
            if (texKey != 0u &&
                texResolver.shouldSkipCrowdPrewarmTexKey(
                    texKey, isNormalRole, isSelfAvatar, effCloudGoalDim, prewarmWorldTexCommitSerial))
            {
                return;
            }
            const U32 savedPrewarmGoal = texResolverPtr->activeDrawScreenGoalDim;
            const std::uint8_t savedPrewarmOwner = texResolverPtr->activeDrawOwnerBit;
            texResolverPtr->activeDrawScreenGoalDim = effCloudGoalDim;
            texResolverPtr->activeDrawOwnerBit = isSelfAvatar
                ? firedodo_d3d12_cutover::kWorldTexOwnerBitSelfAvatar
                : (isImpostorTarget
                       ? firedodo_d3d12_cutover::kWorldTexOwnerBitImpostorBake
                       : firedodo_d3d12_cutover::kWorldTexOwnerBitOtherAvatar);
            resolveWorldTextureSrvSlot(t, 0u, isSelfAvatar, effCloudGoalDim, isNormalRole, true);
            texResolverPtr->activeDrawOwnerBit = savedPrewarmOwner;
            texResolverPtr->activeDrawScreenGoalDim = savedPrewarmGoal;
        };
        for (S32 meshId = 0; meshId <= 7 && !prewarmBudgetExhausted(); ++meshId)
        {
            prewarmTex(selectAvatarPartTexture(avp, meshId), false);
        }
        for (U32 bi = 0u;
             bi < static_cast<U32>(LLAvatarAppearanceDefines::BAKED_NUM_INDICES) && !prewarmBudgetExhausted();
             ++bi)
        {
            prewarmTex(avp->getBakedTexture(static_cast<U8>(bi)), false);
        }
        auto isNonDefaultTexUuid = [](const LLUUID& u) noexcept -> bool {
            return u.notNull() &&
                   u != IMG_DEFAULT &&
                   u != IMG_DEFAULT_AVATAR &&
                   u != IMG_INVISIBLE &&
                   u != IMG_WHITE;
        };
        auto prewarmAttObjTex = [&](const LLViewerObject* obj) {
            if (!obj || obj->isDead() || obj->isHUDAttachment() || prewarmBudgetExhausted()) return;
            const U8 nTe = obj->getNumTEs();
            for (U8 ti = 0u; ti < nTe; ++ti)
            {
                if ((ti & 3u) == 0u && prewarmBudgetExhausted()) return;
                const LLTextureEntry* te = obj->getTE(ti);
                if (!te) continue;
                const LLGLTFMaterial* rawGltfMat = te->getGLTFRenderMaterial();
                if (rawGltfMat != nullptr)
                {
                    const bool hasAnyGltfTex =
                        isNonDefaultTexUuid(rawGltfMat->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR]) ||
                        isNonDefaultTexUuid(rawGltfMat->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL]) ||
                        isNonDefaultTexUuid(rawGltfMat->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS]) ||
                        isNonDefaultTexUuid(rawGltfMat->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE]);
                    if (!hasAnyGltfTex || prewarmBudgetExhausted())
                    {
                        continue;
                    }
                    if (const auto* fgm = dynamic_cast<const LLFetchedGLTFMaterial*>(rawGltfMat))
                    {
                        auto resolveGltfRoleTex = [&](U32 roleIdx, const LLPointer<LLViewerFetchedTexture>& matSlot) -> LLViewerTexture* {
                            if (matSlot.notNull())
                            {
                                return matSlot.get();
                            }
                            const LLUUID& roleId = fgm->mTextureId[roleIdx];
                            if (roleId.notNull() &&
                                LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::isBakedImageId(roleId))
                            {
                                return avp->getBakedTexture(
                                    LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::assetIdToBakedTextureIndex(roleId));
                            }
                            return nullptr;
                        };
                        prewarmTex(resolveGltfRoleTex(LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR, fgm->mBaseColorTexture), false);
                        prewarmTex(resolveGltfRoleTex(LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL, fgm->mNormalTexture), true);
                        prewarmTex(resolveGltfRoleTex(LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS, fgm->mMetallicRoughnessTexture), false);
                        prewarmTex(resolveGltfRoleTex(LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE, fgm->mEmissiveTexture), false);
                    }
                }
                else
                {
                    prewarmTex(obj->getTEImage(ti), false);
                }
            }
        };
        static thread_local std::vector<const LLViewerObject*> sPrewarmAttStack;
        for (const auto& attPair : avp->mAttachmentPoints)
        {
            if (prewarmBudgetExhausted()) break;
            if (!attPair.second || attPair.second->getIsHUDAttachment()) continue;
            for (const LLPointer<LLViewerObject>& attRoot : attPair.second->mAttachedObjects)
            {
                if (prewarmBudgetExhausted()) break;
                if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment()) continue;
                if constexpr (kCacheAttachmentOwnerHierarchy)
                {
                    if (attRoot->getChildren().empty())
                    {
                        prewarmAttObjTex(attRoot.get());
                        continue;
                    }
                    auto foundBr = sAttachmentBranches.find(attRoot.get());
                    if (foundBr != sAttachmentBranches.end() && foundBr->second.rootId == attRoot->getID())
                    {
                        const auto& brNodes = foundBr->second.nodes;
                        for (std::size_t ni = 0u; ni < brNodes.size();)
                        {
                            if ((ni & 3u) == 0u && prewarmBudgetExhausted()) break;
                            const LLViewerObject* brObj = brNodes[ni].object;
                            if (!brObj || brObj->isDead() || brObj->isHUDAttachment())
                            {
                                ni = brNodes[ni].end;
                                continue;
                            }
                            prewarmAttObjTex(brObj);
                            ++ni;
                        }
                        continue;
                    }
                }
                sPrewarmAttStack.clear();
                sPrewarmAttStack.push_back(attRoot.get());
                while (!sPrewarmAttStack.empty() && !prewarmBudgetExhausted())
                {
                    const LLViewerObject* curObj = sPrewarmAttStack.back();
                    sPrewarmAttStack.pop_back();
                    prewarmAttObjTex(curObj);
                    for (const LLPointer<LLViewerObject>& ch : curObj->getChildren())
                    {
                        if (ch.notNull() && !ch->isDead() && !ch->isHUDAttachment())
                        {
                            sPrewarmAttStack.push_back(ch.get());
                        }
                    }
                }
            }
        }
        const auto elapsedPrewarm = ClubClock::now() - tAvPrewarmStart;
        frameCrowdTexPrewarmSpent += elapsedPrewarm;
        if (sample2bAvClock)
        {
            clubAvatarLoop.prewarmTime += elapsedPrewarm;
        }
    };
    const float farPrewarmDistSq = std::max(zFar, 64.0f) * std::max(zFar, 64.0f);
    static thread_local std::size_t sNearTexPrewarmCursor = 1u;
    static thread_local std::size_t sDistantTexPrewarmCursor = 1u;
    std::size_t selectedNearPrewarmDi = 0u;
    std::size_t selectedDistantPrewarmDi = 0u;
    if (!skipCrowdTexPrewarm && sRoFrameAvatarDecisions.size() > 1u)
    {
        const std::size_t decCount = sRoFrameAvatarDecisions.size();
        if (sNearTexPrewarmCursor >= decCount || sNearTexPrewarmCursor == 0u)
        {
            sNearTexPrewarmCursor = 1u;
        }
        std::size_t nearVisited = 0u;
        while (nearVisited < (decCount - 1u) && selectedNearPrewarmDi == 0u)
        {
            const std::size_t candDi = sNearTexPrewarmCursor;
            sNearTexPrewarmCursor = (candDi + 1u < decCount) ? (candDi + 1u) : 1u;
            ++nearVisited;
            const auto& candDec = sRoFrameAvatarDecisions[candDi];
            LLVOAvatar* candAv = candDec.avatarp;
            if (!candAv || candAv->isDead() || candDec.isSelf || candDec.isInvisible ||
                candDec.isJellyDoll || candAv->isControlAvatar())
            {
                continue;
            }
            if (candDec.distSq > (16.0f * 16.0f))
            {
                continue;
            }
            const bool candCloudRootVisible = (candAv->mRoot && isAvatarJointNodeVisible(candAv->mRoot));
            const bool candNeedsPrewarm =
                !candCloudRootVisible || candDec.isCloudUnready ||
                (!candDec.rosterRezzedAppearanceNoTex && !candAv->hasRezzedAppearance(false)) ||
                (!candDec.hasCompleteReadyImpostor && candDec.suppress3DInMainView);
            if (candNeedsPrewarm)
            {
                selectedNearPrewarmDi = candDi;
            }
        }
        if (sDistantTexPrewarmCursor >= decCount || sDistantTexPrewarmCursor == 0u)
        {
            sDistantTexPrewarmCursor = 1u;
        }
        std::size_t farVisited = 0u;
        while (farVisited < (decCount - 1u) && selectedDistantPrewarmDi == 0u)
        {
            const std::size_t candDi = sDistantTexPrewarmCursor;
            sDistantTexPrewarmCursor = (candDi + 1u < decCount) ? (candDi + 1u) : 1u;
            ++farVisited;
            const auto& candDec = sRoFrameAvatarDecisions[candDi];
            LLVOAvatar* candAv = candDec.avatarp;
            if (!candAv || candAv->isDead() || candDec.isSelf || candDec.isInvisible ||
                candDec.isJellyDoll || candAv->isControlAvatar())
            {
                continue;
            }
            if (candDec.distSq <= (16.0f * 16.0f) || candDec.distSq > farPrewarmDistSq)
            {
                continue;
            }
            const bool candCloudRootVisible = (candAv->mRoot && isAvatarJointNodeVisible(candAv->mRoot));
            const bool candNeedsPrewarm =
                !candCloudRootVisible || candDec.isCloudUnready ||
                (!candDec.rosterRezzedAppearanceNoTex && !candAv->hasRezzedAppearance(false)) ||
                (!candDec.hasCompleteReadyImpostor && candDec.suppress3DInMainView);
            if (candNeedsPrewarm)
            {
                selectedDistantPrewarmDi = candDi;
            }
        }
    }
    if (regionChangedOrUnloaded)
    {
        sStagedFirstBakes.clear();
    }
    else if ((frameNum & 63u) == 0u && !sStagedFirstBakes.empty())
    {
        std::erase_if(sStagedFirstBakes, [&](const auto& kv) {
            return frameNum - kv.second.lastTouchFrame > 240u;
        });
    }
    // Keep ordinary harvest slots in roster order, but use the scheduler's
    // priority order for the few slots reserved for impostor attempts.
    const auto& bakeOrder = reservedImpostorBakeOrder();
    static thread_local std::vector<std::uint16_t> bakeRosterSlots;
    bakeRosterSlots.assign(bakeOrder.begin(), bakeOrder.end());
    std::sort(bakeRosterSlots.begin(), bakeRosterSlots.end());
    std::size_t nextBake = 0u;
    U32 angleRebakesAttemptedThisFrame = 0u;
    U32 proxyCapturesThisFrame = 0u;
    U32 frameProxyDraws = 0u;
    U32 frameProxyVerts = 0u;
    U32 frameProxyTris = 0u;
    maintainAnimatedAvatarProxyManagerBeginFrame();
    auto& step0Sample = firedodo_d3d12_crowd_step0::pendingStep0HarvestSample();
    step0Sample = firedodo_d3d12_crowd_step0::Step0HarvestFrameSample{};
    const bool sampleDanceSyncThisFrame = ((frameNum % 30u) == 0u);
    static thread_local std::vector<firedodo_d3d12_crowd_step0::DanceSyncSample> sStep0DanceSamples;
    if (sampleDanceSyncThisFrame)
    {
        sStep0DanceSamples.clear();
        sStep0DanceSamples.reserve(sRoFrameAvatarDecisions.size());
    }
    tCrowdLoop = clubNow();
    for (std::size_t roster = 1u; roster < sRoFrameAvatarDecisions.size(); ++roster)
    {
        const std::size_t di = nextBake < bakeRosterSlots.size() && bakeRosterSlots[nextBake] == roster
            ? bakeOrder[nextBake++] : roster;
        FrameAvatarDecisionEntry& dec = sRoFrameAvatarDecisions[di];
        LLVOAvatar* avatarp = dec.avatarp;
        if (!avatarp || avatarp->isDead())
        {
            continue;
        }
        const auto tStep0AvStart = ClubClock::now();
        const U64 step0BindUploadBefore = sFrameRiggedBindUploadBytes;
        const U32 step0BakeCountBefore = clubAvatarLoop.bakeAvatars;
        bool step0CountVisibleAvatar = false;
        struct ScopedStep0AvatarZoneTimer
        {
            firedodo_d3d12_crowd_step0::Step0HarvestFrameSample& sample;
            const FrameAvatarDecisionEntry& dec;
            const ClubClock::time_point tStart;
            const U64 bindBefore;
            const U32 bakeBefore;
            const U64& bindNow;
            const U32& bakeNow;
            const bool& active;
            ~ScopedStep0AvatarZoneTimer() noexcept
            {
                if (!active) return;
                const double ms = std::chrono::duration<double, std::milli>(ClubClock::now() - tStart).count();
                firedodo_d3d12_crowd_step0::Step0ZoneClassifyInputs zin{};
                const bool steadyAnimatedProxy = dec.useAnimatedProxy && dec.suppress3DInMainView;
                zin.wantImpostor = dec.suppress3DInMainView || dec.emitImpostorBillboard;
                zin.emitImpostorBillboard = dec.emitImpostorBillboard || steadyAnimatedProxy;
                zin.hasValidGpuImpostor = dec.hasValidGpuImpostor || steadyAnimatedProxy;
                zin.willBakeThisFrame = dec.isBakingImpostorThisFrame || (bakeNow > bakeBefore);
                zin.modeChangedRecently = dec.preBakeUnsuppressThisFrame || dec.defer3DReentryOneFrame ||
                    dec.resume3D || dec.continuingUploadCapBake;
                zin.uploadedRiggedThisFrame = (bindNow > bindBefore);
                zin.asyncPackPending = dec.deferredAsyncRigUpload;
                switch (firedodo_d3d12_crowd_step0::classifyStep0AvatarZone(zin))
                {
                case firedodo_d3d12_crowd_step0::Step0AvatarZoneKind::Near3DSteady:
                    ++sample.near3dCount;
                    sample.near3dMs += ms;
                    break;
                case firedodo_d3d12_crowd_step0::Step0AvatarZoneKind::TransitionOrBake:
                    ++sample.transitionCount;
                    sample.transitionMs += ms;
                    break;
                case firedodo_d3d12_crowd_step0::Step0AvatarZoneKind::ImpostorSteady:
                    ++sample.impostorSteadyCount;
                    sample.impostorSteadyMs += ms;
                    break;
                }
            }
        } step0AvTimer{step0Sample, dec, tStep0AvStart, step0BindUploadBefore, step0BakeCountBefore,
                       sFrameRiggedBindUploadBytes, clubAvatarLoop.bakeAvatars, step0CountVisibleAvatar};
        const auto& attachments = sFrameAvatarAttachmentRanges[di];
        if (!dec.isSelf && dec.isJellyDoll && avatarp->isRlvSilhouette())
        {
            ++frameRlvSilhouetteJellyDolls;
        }
        const U32 avLocalId = dec.avLocalId;
        const std::uint64_t avObjKey64 = makeObjKey64(avatarp);
        if (!dec.isInvisible && !dec.isJellyDoll && !avatarp->isControlAvatar())
        {
            const bool pollCloudPrewarm = dec.isSelf
                ? (((frameNum + avLocalId) & 3u) == 0u)
                : (((frameNum + avLocalId) & 15u) == 0u);
            bool prewarmDue = false;
            if (dec.isSelf)
            {
                if (pollCloudPrewarm)
                {
                    const bool cloudRootVisible = (avatarp->mRoot && isAvatarJointNodeVisible(avatarp->mRoot));
                    prewarmDue = !cloudRootVisible || dec.isCloudUnready || !avatarp->hasRezzedAppearance(false);
                }
            }
            else
            {
                prewarmDue =
                    !skipCrowdTexPrewarm &&
                    (di == selectedNearPrewarmDi || di == selectedDistantPrewarmDi) &&
                    (frameCrowdTexPrewarmSpent < kMaxCrowdTexPrewarmBudget);
            }
            if (prewarmDue)
            {
                const bool isImpostorTarget = !dec.isSelf && (dec.emitImpostorBillboard || dec.suppress3DInMainView);
                const U32 cloudGoalDim = dec.isSelf
                    ? 2048u
                    : (isImpostorTarget
                           ? firedodo_d3d12_cutover::firedodoComputeFastReplayAvatarGoalDim(false, true, dec.distSq)
                           : ((dec.distSq <= 64.0f) ? 1024u : ((dec.distSq <= 1024.0f) ? 512u : 256u)));
                prewarmAvatarTexturesForCrowd(avatarp, dec.isSelf, isImpostorTarget, cloudGoalDim);
            }
        }
        if (!dec.isSelf && (dec.isInvisible || dec.isCloudUnready || dec.culledOffFrustum))
        {
            // R145: Step 2bOct rejects attachments of invisible/cloud/off-frustum avatars in O(1)
            // via sRoFrameAttachmentOwners + sStep2bSuppressedAvPtrs; skip ~16K-key/frame stamping.
            markObjKey64Rendered(avObjKey64);
            continue;
        }
        if (dec.isSelf && hideSelfAvatarInMainView && !retainMouselookHiddenSelfDraws)
        {
            stampAllAvatarAttachmentsRendered(avatarp, attachments, dec.attachmentDirtyEpoch);
            markObjKey64Rendered(avObjKey64);
            continue;
        }
        step0CountVisibleAvatar = true;
        if (sampleDanceSyncThisFrame)
        {
            firedodo_d3d12_crowd_step0::DanceSyncSample ds{};
            S32 bestPrio = -1000;
            F32 bestDur = -1.0f;
            for (LLMotion* m : avatarp->getMotionController().getActiveMotions())
            {
                if (!m || m->getID().isNull()) continue;
                const F32 dur = m->getDuration();
                const S32 prio = static_cast<S32>(m->getPriority());
                // Prefer highest-priority looping/long motion (club dances are typically prio >= 2 and dur > 1s).
                if (prio > bestPrio || (prio == bestPrio && dur > bestDur))
                {
                    bestPrio = prio;
                    bestDur = dur;
                    std::uint64_t lo = 0u;
                    std::uint64_t hi = 0u;
                    std::memcpy(&lo, m->getID().mData, 8u);
                    std::memcpy(&hi, m->getID().mData + 8u, 8u);
                    const std::uint64_t h = (lo ^ (hi * 0x9E3779B97F4A7C15ULL)) * 0xBF58476D1CE4E5B9ULL;
                    ds.motionUuidHash = (h != 0u) ? h : 1u;
                    std::uint32_t phaseBucket = 0u;
                    if (LLPose* pose = m->getPose())
                    {
                        if (LLJointState* js = pose->getFirstJointState())
                        {
                            const LLQuaternion q = js->getRotation();
                            const auto qBin = [](float v) noexcept -> std::uint32_t {
                                if (!std::isfinite(v)) return 0u;
                                const int b = static_cast<int>(std::floor(std::clamp(v, -1.0f, 1.0f) * 8.0f + 0.5f));
                                return static_cast<std::uint32_t>(b + 16) & 0x3Fu;
                            };
                            phaseBucket = qBin(q.mQ[0]) | (qBin(q.mQ[1]) << 6u) | (qBin(q.mQ[2]) << 12u);
                        }
                    }
                    ds.phaseBucket200ms = phaseBucket;
                }
            }
            sStep0DanceSamples.push_back(ds);
        }
        const bool savedHideAllSelfInMainView = activeHarvestHideInMainCameraView;
        struct ScopedSelfAvatarMainViewHideReset
        {
            bool& flag;
            bool prev;
            ~ScopedSelfAvatarMainViewHideReset() noexcept { flag = prev; }
        } scopedSelfAvatarHideReset{activeHarvestHideInMainCameraView, savedHideAllSelfInMainView};
        if (dec.isSelf && hideSelfAvatarInMainView && retainMouselookHiddenSelfDraws)
        {
            activeHarvestHideInMainCameraView = true;
        }
        if (!dec.isSelf && (!dec.suppress3DInMainView || dec.useAnimatedProxy))
        {
            tryPushPickableObjectRecord(avatarp);
        }

        // Round 128/140 (Step 2B): Animated Merged 3D Avatar Proxy path (opt-in FIREDODO_D3D12_ANIMATED_AVATAR_PROXY=1).
        // When ready, emits 1-3 GPU-skinned draws for the entire avatar and skips the 200-attachment harvest loop
        // (unless dec.proxyDiscoveryHold or dec.proxyCrossfadeActive is active).
        std::size_t crossfadeProxyDrawStart = 0u;
        std::size_t crossfadeProxyDrawEnd = 0u;
        std::size_t crossfadeProxyMatStart = 0u;
        std::size_t crossfadeProxyMatEnd = 0u;
        U32 crossfadeProxyEmittedCount = 0u;
        bool crossfadeProxyEmittedThisAvatar = false;
        if (dec.useAnimatedProxy || dec.proxyCrossfadeActive)
        {
            const std::size_t drawStartBeforeProxy = mergedDraws.size();
            const std::size_t matStartBeforeProxy = proxyMaterialDraws.size();
            const U32 emittedBeforeProxy = dec.emitted3DDrawCount;
            const auto tProxyCall = sample2bAvClock ? ClubClock::now() : ClubClock::time_point{};
            const bool proxyEmitted = tryHarvestOrScheduleAnimatedAvatarProxy(
                dec, attachments, proxyCapturesThisFrame, frameProxyDraws, frameProxyVerts, frameProxyTris);
            if (sample2bAvClock)
            {
                clubAvatarLoop.proxyMs += std::chrono::duration<double, std::milli>(ClubClock::now() - tProxyCall).count();
            }
            if (proxyEmitted && !dec.proxyDiscoveryHold && !dec.proxyCrossfadeActive)
            {
                // R145: Step 2bOct rejects ready Animated Proxy attachments in O(1) via
                // sRoFrameAttachmentOwners + sStep2bSuppressedAvPtrs; skip per-prim key stamping.
                if (dec.isSelf)
                {
                    stampAllAvatarAttachmentsRendered(avatarp, attachments, dec.attachmentDirtyEpoch);
                }
                markObjKey64Rendered(avObjKey64);
                continue;
            }
            if (proxyEmitted && dec.proxyCrossfadeActive)
            {
                crossfadeProxyDrawStart = drawStartBeforeProxy;
                crossfadeProxyDrawEnd = mergedDraws.size();
                crossfadeProxyMatStart = matStartBeforeProxy;
                crossfadeProxyMatEnd = proxyMaterialDraws.size();
                crossfadeProxyEmittedCount =
                    (dec.emitted3DDrawCount >= emittedBeforeProxy)
                        ? (dec.emitted3DDrawCount - emittedBeforeProxy)
                        : 0u;
                crossfadeProxyEmittedThisAvatar = true;
            }
            // Round 140/142 anti-invisibility & state-parity guard: If a ready proxy could not be
            // emitted while 3D was suppressed, unsuppress 3D fallback; and whenever !proxyEmitted
            // (including 3D->Proxy demotion while proxy builds), clear useAnimatedProxy &
            // proxyDiscoveryHold so sMainAvatarSeats, sHeldAvatarMeshes, and compaction treat this
            // frame truthfully as 3D instead of dropping its 3D seat or stripping 3D draws!
            if (!proxyEmitted && dec.hasReadyAnimatedProxy && dec.suppress3DInMainView)
            {
                dec.suppress3DInMainView = false;
                dec.ditherCoverage3D = 255u;
            }
            if (!proxyEmitted)
            {
                dec.useAnimatedProxy = false;
                dec.proxyDiscoveryHold = false;
                if (dec.proxyCrossfadeActive)
                {
                    dec.proxyCrossfadeActive = false;
                    dec.ditherCoverage3D = 255u;
                    dec.ditherCoverageImpostor = 0u;
                    resetAvatarProxyCrossfadeState(dec.uuidLo, dec.uuidHi, 255u);
                    // Step 2a may already have emitted rigged 3D draws for this avatar at partial
                    // Bayer coverage; restore them to 100% solid so the avatar never fades out.
                    for (auto& existingDraw : mergedDraws)
                    {
                        if (!existingDraw.isProxyPerVertexMaterial &&
                            existingDraw.ditherCoverage255 >= 1u &&
                            existingDraw.ditherCoverage255 <= 254u &&
                            (existingDraw.riggedAvatarId == dec.avLocalId ||
                             (existingDraw.drawId != 0u &&
                              sRoFrameAttachmentOwners.findByObjLocalId(existingDraw.drawId) == di)))
                        {
                            existingDraw.ditherCoverage255 = 255u;
                            existingDraw.invertBayerDither = 0u;
                        }
                    }
                }
            }
        }

        // 1. Emit D3D12 GPU Impostor Billboard (knife-sharp SL transition: ditherCoverage255 = 255u, 0 Bayer holes).
        if (!dec.isSelf && dec.emitImpostorBillboard && dec.hasValidGpuImpostor)
        {
            FiredodoAvatarImpostorBillboardItem bb{};
            bb.atlasSlot = dec.impostorAtlasSlot;
            bb.bakeEpoch = dec.impostorAtlasEpoch;
            bb.centerWorld[0] = dec.renderCenterWorld[0];
            bb.centerWorld[1] = dec.renderCenterWorld[1];
            bb.centerWorld[2] = dec.renderCenterWorld[2];
            bb.prevCenterWorld[0] = dec.prevCenterWorld[0];
            bb.prevCenterWorld[1] = dec.prevCenterWorld[1];
            bb.prevCenterWorld[2] = dec.prevCenterWorld[2];
            bb.halfWidth = dec.halfWidth;
            bb.halfHeight = dec.halfHeight;
            bb.avatarYawRad = dec.currYawRad;
            if (dec.isJellyDoll)
            {
                bb.tintRGBA[0] = dec.jellyColor[0];
                bb.tintRGBA[1] = dec.jellyColor[1];
                bb.tintRGBA[2] = dec.jellyColor[2];
                bb.tintRGBA[3] = 1.0f;
                ++frameJellyImpostors;
            }
            else
            {
                bb.tintRGBA[0] = 1.0f;
                bb.tintRGBA[1] = 1.0f;
                bb.tintRGBA[2] = 1.0f;
                bb.tintRGBA[3] = 1.0f;
                ++frameNormalImpostors;
                if (avatarProfile && dec.hasCompleteReadyImpostor) ++avatarProfile->completeImpostorBillboards;
            }
            bb.ditherCoverage255 = 255u;
            bb.invertBayerDither = 0u;
            bb.flags =
                (dec.isJellyDoll ? kFiredodoImpostorFlagUnlitJellyDoll : 0u) |
                ((dec.distMeters <= 80.0f) ? kFiredodoImpostorFlagCastsShadow : 0u);
            impostorBillboards.push_back(bb);
        }

        // Bug 3C fix: Keep avatars with active async pack transitions (and their attached Animesh)
        // in sLive3DAvatarLocalIds so the post-loop sweep NEVER evicts their hot persistentSkinnedSlot
        // or sRiggedSliceCache entries while background workers finish packing.
        bool keepHotForAsyncTransition = false;
        if (asyncRiggedPackAllowedForRemote && !dec.isSelf && avLocalId != 0u)
        {
            auto& asyncPackerLive = firedodo_rigged_async_pack::RiggedAsyncPacker::instance();
            keepHotForAsyncTransition = asyncPackerLive.isInImpostorTransition(
                avLocalId, sRiggedBindArenaGeneration);
            if (!keepHotForAsyncTransition && avatarp->isControlAvatar())
            {
                if (LLControlAvatar* ctrlAv = dynamic_cast<LLControlAvatar*>(avatarp))
                {
                    if (LLVOAvatar* ctrlOwnerAv = ctrlAv->getAttachedAvatar();
                        ctrlOwnerAv != nullptr && !ctrlOwnerAv->isDead())
                    {
                        const U32 ownerId = static_cast<U32>(ctrlOwnerAv->getLocalID());
                        keepHotForAsyncTransition =
                            (ownerId != 0u) &&
                            asyncPackerLive.isInImpostorTransition(ownerId, sRiggedBindArenaGeneration);
                    }
                }
            }
        }

        constexpr double kBakeTimeBudgetMs = 2.0;
        const bool hybridImpostorsActiveNow =
            firedodo_d3d12_hybrid_impostor::sHybridTelemetry.active.load(std::memory_order_relaxed) != 0u;
        const bool interactiveAngleRebakeNow =
            !gHeadlessClient && dec.bakeReasonCameraAngleOnly && dec.hasValidGpuImpostor;
        const double effectiveBakeTimeBudgetMs = interactiveAngleRebakeNow
            ? ((angleRebakesAttemptedThisFrame == 0u)
                   ? firedodo_d3d12_hybrid_impostor::kHybridFirstAngleRebakeTotalBudgetMs
                   : firedodo_d3d12_hybrid_impostor::kHybridAngleRebakeTimeBudgetMs)
            : (hybridImpostorsActiveNow
                   ? firedodo_d3d12_hybrid_impostor::kHybridBakeTimeBudgetMs
                   : kBakeTimeBudgetMs);
        const bool rawHybridUploadBusyDefer =
            firedodo_d3d12_hybrid_impostor::hybridShouldDeferBakeOnUploadBusy(
                hybridImpostorsActiveNow, sFrameRiggedBindUploadBytes);
        const U32 effectiveBakesDoneForDefer =
            interactiveAngleRebakeNow ? angleRebakesAttemptedThisFrame : clubAvatarLoop.bakeAvatars;
        const bool hybridUploadBusyDeferBake =
            rawHybridUploadBusyDefer &&
            firedodo_d3d12_hybrid_impostor::hybridShouldDeferBakeOnUploadBusyForReason(
                hybridImpostorsActiveNow,
                sFrameRiggedBindUploadBytes,
                interactiveAngleRebakeNow,
                dec.continuingUploadCapBake,
                effectiveBakesDoneForDefer);
        const bool exceedsCrowdBakeAvatarCap = interactiveAngleRebakeNow
            ? (angleRebakesAttemptedThisFrame >= 3u)
            : (sActive3DCrowdCountThisFrame >= 12u && clubAvatarLoop.bakeAvatars >= 2u);
        const double bakeSpentMs =
            std::chrono::duration<double, std::milli>(clubAvatarLoop.bakeTime).count();
        const CrowdAvatarImpostorRecord* preCheckBakeRec =
            (!dec.isSelf && dec.isBakingImpostorThisFrame)
                ? sCrowdImpostorTracker.findPtr(dec.uuidLo, dec.uuidHi)
                : nullptr;
        const bool preSkipBakeBackoffOrPending =
            (preCheckBakeRec != nullptr && preCheckBakeRec->uploadCapBackoffUntilFrame > frameNum) ||
            (asyncRiggedPackAllowedForRemote &&
             avLocalId != 0u &&
             firedodo_rigged_async_pack::RiggedAsyncPacker::instance().hasPendingBatch(
                 avLocalId, sRiggedBindArenaGeneration, frameNum));
        if (!dec.isSelf &&
            dec.isBakingImpostorThisFrame &&
            dec.bakeTargetSlot < kFiredodoAvatarImpostorMaxSlots &&
            (preSkipBakeBackoffOrPending ||
             hybridUploadBusyDeferBake ||
             bakeSpentMs >= effectiveBakeTimeBudgetMs ||
             exceedsCrowdBakeAvatarCap))
        {
            if (interactiveAngleRebakeNow)
            {
                firedodo_d3d12_hybrid_impostor::sHybridTelemetry.angleRebakesDeferred.fetch_add(
                    1u, std::memory_order_relaxed);
            }
            if (hybridUploadBusyDeferBake && !preSkipBakeBackoffOrPending)
            {
                firedodo_d3d12_hybrid_impostor::sHybridTelemetry.bakeDeferredBusyCount.fetch_add(
                    1u, std::memory_order_relaxed);
            }
            CrowdAvatarImpostorRecord& deferRec = sCrowdImpostorTracker.findOrCreate(dec.uuidLo, dec.uuidHi);
            sImpostorSlotIncompleteMeshesOrSlices[dec.bakeTargetSlot].store(0u, std::memory_order_relaxed);
            sCrowdImpostorTracker.releaseSlot(dec.bakeTargetSlot);
            deferRec.pendingSlot = 0xFFFFFFFFu;
            deferRec.pendingEpoch = 0u;
            deferRec.pendingScheduledFrame = 0u;
            deferRec.hasPendingBakeCameraBasis = false;
            deferRec.pendingBakeWasCameraAngleOnly = false;
            dec.isBakingImpostorThisFrame = false;
            dec.bakeTargetSlot = 0xFFFFFFFFu;
            dec.bakeTargetEpoch = 0u;
        }

        // 2. O(1) Fast Skip for cached Impostor avatars not scheduled to bake this frame.
        if (!dec.isSelf && dec.suppress3DInMainView && !dec.isBakingImpostorThisFrame)
        {
            const bool keepHotForAngleContinuation =
                !gHeadlessClient && dec.hasValidGpuImpostor && dec.continuingUploadCapBake;
            if (keepHotForAsyncTransition || keepHotForAngleContinuation)
            {
                sLive3DAvatarLocalIds.insert(avLocalId);
                curLive3DAvatarSetHash ^= (static_cast<std::uint64_t>(avLocalId) * 11400714819323198485ULL);
                ++curLive3DAvatarCount;
            }
            stampAllAvatarAttachmentsRendered(avatarp, attachments, dec.attachmentDirtyEpoch);
            markObjKey64Rendered(avObjKey64);
            continue;
        }

        const bool bakingThisAvatar =
            (!dec.isSelf &&
             dec.isBakingImpostorThisFrame &&
             dec.bakeTargetSlot < kFiredodoAvatarImpostorMaxSlots);
        if (bakingThisAvatar && interactiveAngleRebakeNow)
        {
            ++angleRebakesAttemptedThisFrame;
        }
        const bool directAngleRebakeHarvest =
            firedodo_d3d12_avatar_impostor::shouldUseDirectAngleRebakeHarvest(
                !gHeadlessClient, dec.hasValidGpuImpostor, dec.bakeReasonCameraAngleOnly);
        const bool boundedFirstBake = bakingThisAvatar && !dec.hasActiveCompleteImpostor &&
            !dec.isSelf && !dec.isJellyDoll && dec.suppress3DInMainView;
        const bool useStagedFirstBake = boundedFirstBake && !directAngleRebakeHarvest;

        if (avLocalId != 0u &&
            (dec.isSelf || !dec.suppress3DInMainView ||
             (dec.isBakingImpostorThisFrame && !boundedFirstBake) ||
             directAngleRebakeHarvest ||
             keepHotForAsyncTransition))
        {
            sLive3DAvatarLocalIds.insert(avLocalId);
            curLive3DAvatarSetHash ^= (static_cast<std::uint64_t>(avLocalId) * 11400714819323198485ULL);
            ++curLive3DAvatarCount;
        }

        // 3. Active 3D Harvest AND/OR GPU Impostor Bake Harvest (up to kFiredodoAvatarImpostorMaxBakesPerFrame/frame).
        activeHarvestAvatarDecIdx = static_cast<std::uint16_t>(di);
        U32 firstBakeDraw = 0u;
        const auto firstBakeVertex = impostorBakeVerts.size();
        const auto firstBakeIndex = impostorBakeIndices.size();
        // Charge body and attachments to the bake when a harvest can emit to both views.
        const bool profileMainAvatar = sample2bAvClock && !bakingThisAvatar;
        const auto tAvatarBake = bakingThisAvatar ? ClubClock::now() : ClubClock::time_point{};
        const U64 bindUploadBeforeBake = bakingThisAvatar ? sFrameRiggedBindUploadBytes : 0u;
        bool prepareOnly = false, gatherPreparedOutfit = false;
        U32 prepStart = 0u, nextPrepNode = 0u, prepWorked = 0u;
        bool yieldedColdWork = false;
        if (useStagedFirstBake)
        {
            // The cursor is solely a preparation hint. Hash mounted root identities
            // to restart it on replacement; the final frame rechecks every child,
            // face, texture and simulator announcement before publishing a job.
            U64 outfit = 1469598103934665603ull;
            for (const auto* point : frameAttachmentPoints.subspan(attachments.firstPoint, attachments.pointCount))
                for (const auto& root : point->mAttachedObjects)
                    if (root.notNull() && !root->isDead())
                        outfit = (outfit ^ makeObjKey64(root.get())) * 1099511628211ull;
            prepStart = loadFirstBakeWork(dec, frameNum, outfit, sRiggedBindArenaGeneration, prepareOnly, gatherPreparedOutfit);
            nextPrepNode = prepStart;
        }
        constexpr double kSuppressedBakeTimeSliceMs = 2.5;
        constexpr double kPreparedBakeTimeSliceMs = 6.0;
        const double effectiveSuppressedBakeSliceMs = directAngleRebakeHarvest
            ? firedodo_d3d12_hybrid_impostor::kHybridAngleRebakeTimeBudgetMs
            : (hybridImpostorsActiveNow
                   ? firedodo_d3d12_hybrid_impostor::kHybridSuppressedBakeTimeSliceMs
                   : kSuppressedBakeTimeSliceMs);
        const double effectivePreparedBakeSliceMs = hybridImpostorsActiveNow
            ? firedodo_d3d12_hybrid_impostor::kHybridPreparedBakeTimeSliceMs
            : kPreparedBakeTimeSliceMs;
        const auto firstBakeTimeExpired = [&] {
            const double thisBakeMs =
                std::chrono::duration<double, std::milli>(ClubClock::now() - tAvatarBake).count();
            const double measuredMs = directAngleRebakeHarvest ? thisBakeMs : (bakeSpentMs + thisBakeMs);
            return prepWorked > 0u &&
                ((sFirstBakeUnitBudgetForTesting != 0u && prepWorked >= sFirstBakeUnitBudgetForTesting) ||
                 measuredMs >
                     (gatherPreparedOutfit ? effectivePreparedBakeSliceMs : effectiveSuppressedBakeSliceMs));
        };
        const auto& groupReplays = sRoFrameAvatarBakeReplays[di];
        const U32 groupCount = static_cast<U32>(groupReplays.size());
        const char* outfitBlocker = nullptr;
        U32 blockerObject = 0u;
        S32 blockerFace = -1, blockerDrawableFaces = 0, blockerAuthoredFaces = 0;
        sFirstBakeIncompleteSubReason = nullptr;
        sBakeTextureWait = BakeTextureWait{};
        bool stagedDeferredPublishNextFrame = false;
        bool stagedBlockedExternal = false;
        U32 stagedCompletedUnits = 0u;
        U32 stagedTotalUnits = 0u;
        U32 stagedProgressed = 0u;
        if (bakingThisAvatar && !useStagedFirstBake)
        {
            noteStartedImpostorBake(dec);
            sBakeEmittedVbRanges.clear();
            sBakeRedirect = ImpostorBakeRedirectState{};
            sBakeRedirect.active = true;
            sBakeRedirect.refCenterW = dec.renderCenterWorld;
            firstBakeDraw = static_cast<U32>(impostorBakeDraws.size());

            // Replay Step-2a attachment batches into impostorBakeDraws ONLY (never duplicating main scene).
            if (!dec.isJellyDoll && !groupReplays.empty())
            {
                sBakeRedirect.suppressMainScene = true;
                for (U32 group = 0u; group < groupCount; ++group)
                {
                    const BakedStep2aReplayDraw& rep = groupReplays[group];
                    appendDrawInfoBatch(
                        rep.info,
                        rep.isRigged,
                        rep.drawMode,
                        nullptr,
                        nullptr,
                        rep.poolType,
                        0u,
                        dec.distSq,
                        rep.passType);
                }
            }
            sBakeRedirect.suppressMainScene = dec.suppress3DInMainView;
        }
        else if (useStagedFirstBake)
        {
            noteStartedImpostorBake(dec);
            sBakeEmittedVbRanges.clear();
            sBakeRedirect = ImpostorBakeRedirectState{};
            sBakeRedirect.active = true;
            sBakeRedirect.suppressMainScene = true;
            sBakeRedirect.refCenterW = dec.renderCenterWorld;
            firstBakeDraw = static_cast<U32>(impostorBakeDraws.size());
        }

        // Round 28c: the classic body uses the avatar's skin cadence, like its rigged parts.
        const U32 effAvThrottle = bakingThisAvatar ? 1u : dec.skinCadence;
        if (useStagedFirstBake)
        {
            if (avatarp->mRoot != nullptr)
            {
                avatarp->mRoot->updateWorldMatrixChildren();
            }
            const U64 curRegionHandle = avatarp->getRegion() ? avatarp->getRegion()->getHandle() : 0u;
            StagedFirstBakeAvatar& stage = acquireStagedFirstBakeAvatar(
                dec, curRegionHandle, sRiggedBindArenaGeneration, sStaticArenaGeneration, frameNum);

            static thread_local std::unordered_set<U64> sSeenGroupKeys;
            sSeenGroupKeys.clear();

            // Helper lambdas shared between staging and publication for this bounded first bake.
            auto hashGroupUnit = [&](const BakedStep2aReplayDraw& rep, U64& outKey) -> U64 {
                outKey = 0u;
                LLDrawInfo* info = rep.info;
                if (!info || info->mVertexBuffer.isNull()) return 0u;
                uint64_t vboSer = 0u;
                uint32_t vboEp = 0u;
                queryVboSerialAndEpochCached(info->mVertexBuffer.get(), vboSer, vboEp);
                U64 key = 14695981039346656037ULL;
                key = mixStageU64(key, vboSer);
                key = mixStageU64(key, info->mStart);
                key = mixStageU64(key, info->mEnd);
                key = mixStageU64(key, info->mOffset);
                key = mixStageU64(key, info->mCount);
                key = mixStageU64(key, rep.passType);
                key = mixStageU64(key, rep.drawMode);
                key = mixStageU64(key, rep.poolType);
                key = mixStageU64(key, rep.isRigged ? 1u : 0u);
                key = mixStageU64(key, reinterpret_cast<std::uintptr_t>(info->mSkinInfo.get()));
                key = mixStageUuid(key, info->mFiredodoOwnerID);
                if (key == 0u) key = 1u;
                while (sSeenGroupKeys.contains(key))
                {
                    key = mixStageU64(key, 0x9e3779b97f4a7c15ULL);
                    if (key == 0u) key = 1u;
                }
                outKey = key;

                U64 stamp = mixStageU64(key, vboEp);
                stamp = mixStageU64(stamp, info->mFiredodoFaceMask);
                stamp = mixStageU64(stamp, info->mShaderMask);
                stamp = mixStageFloat(stamp, info->mEnvIntensity);
                stamp = mixStageFloat(stamp, info->mAlphaMaskCutoff);
                stamp = mixStageFloat(stamp, info->mSpecColor.mV[0]);
                stamp = mixStageFloat(stamp, info->mSpecColor.mV[1]);
                stamp = mixStageFloat(stamp, info->mSpecColor.mV[2]);
                stamp = mixStageFloat(stamp, info->mSpecColor.mV[3]);
                stamp = mixStageU64(stamp,
                    (info->mFullbright ? 1u : 0u) | (info->mHasGlow ? 2u : 0u) |
                    (static_cast<U32>(info->mDiffuseAlphaMode) << 4u) |
                    (static_cast<U32>(info->mBump) << 12u) |
                    (static_cast<U32>(info->mShiny) << 20u));
                stamp = mixStageUuid(stamp, info->mMaterialID);
                stamp = mixStageU64(stamp, reinterpret_cast<std::uintptr_t>(info->mMaterial.get()));
                stamp = mixStageGltf(stamp, info->mGLTFMaterial.get());
                stamp = mixStageU64(stamp, reinterpret_cast<std::uintptr_t>(info->mSkinInfo.get()));
                stamp = mixStageU64(stamp, reinterpret_cast<std::uintptr_t>(info->mAvatar.get()));
                stamp = mixStageUuid(stamp, info->mFiredodoOwnerID);
                stamp = mixStageUuid(stamp, info->mTexture.notNull() ? info->mTexture->getID() : LLUUID::null);
                stamp = mixStageUuid(stamp, info->mNormalMap.notNull() ? info->mNormalMap->getID() : LLUUID::null);
                stamp = mixStageUuid(stamp, info->mSpecularMap.notNull() ? info->mSpecularMap->getID() : LLUUID::null);
                stamp = mixStageU64(stamp, info->mTextureList.size());
                for (const auto& t : info->mTextureList)
                {
                    stamp = mixStageUuid(stamp, t.notNull() ? t->getID() : LLUUID::null);
                }
                if (!rep.isRigged && info->mModelMatrix)
                {
                    const F32* mm = &info->mModelMatrix->mMatrix[0][0];
                    for (U32 mi = 0u; mi < 16u; ++mi) stamp = mixStageQuant(stamp, mm[mi]);
                }
                return stamp ? stamp : 1u;
            };

            static thread_local std::unordered_set<StagedVbRangeKey, StagedVbRangeKeyHash> sGroupEmittedSet;
            sGroupEmittedSet.clear();
            auto hashAttachmentObj = [&](LLViewerObject* obj, bool includeRigidXform) -> U64 {
                U64 h = 14695981039346656037ULL;
                h = mixStageU64(h, obj->getLocalID());
                h = mixStageUuid(h, obj->getID());
                h = mixStageU64(h, obj->getPCode());
                const U8 numTes = obj->getNumTEs();
                h = mixStageU64(h, numTes);
                const LLDrawable* dr = obj->mDrawable.get();
                const bool drLive = dr != nullptr && !dr->isDead();
                const bool drHidden = drLive && dr->isState(LLDrawable::FORCE_INVISIBLE);
                const S32 drFaces = drLive ? dr->getNumFaces() : 0;
                h = mixStageU64(h, (drLive ? 1u : 0u) | (drHidden ? 2u : 0u));
                h = mixStageU64(h, static_cast<U32>(drFaces));
                if (obj->getPCode() == LL_PCODE_VOLUME && !drHidden)
                {
                    const LLVOVolume* vov = static_cast<const LLVOVolume*>(obj);
                    const LLVolume* vol = vov->getVolume();
                    const bool isMesh = vov->isMesh();
                    const bool meshLoaded = !isMesh || (vol && vol->isMeshAssetLoaded());
                    const S32 authFaces = vol ? std::min<S32>(vol->getNumVolumeFaces(), numTes) : 0;
                    h = mixStageU64(h, (vol ? 1u : 0u) | (isMesh ? 2u : 0u) | (meshLoaded ? 4u : 0u));
                    h = mixStageU64(h, static_cast<U32>(authFaces));
                    h = mixStageU64(h, reinterpret_cast<std::uintptr_t>(vov->getSkinInfo()));
                    const S32 faceCap = std::max(drFaces, authFaces);
                    for (S32 fi = 0; fi < faceCap; ++fi)
                    {
                        const LLFace* f = (drLive && fi < drFaces) ? dr->getFace(fi) : nullptr;
                        if (f && f->getVertexBuffer())
                        {
                            uint64_t vboSer = 0u;
                            uint32_t vboEp = 0u;
                            queryVboSerialAndEpochCached(f->getVertexBuffer(), vboSer, vboEp);
                            const U32 vs = f->getGeomStart();
                            const U32 vc = f->getGeomCount();
                            const U32 io = static_cast<U32>(std::max<S32>(0, f->getIndicesStart()));
                            const U32 ic = f->getIndicesCount();
                            h = mixStageU64(h, vboSer);
                            h = mixStageU64(h, vboEp);
                            h = mixStageU64(h, vs);
                            h = mixStageU64(h, vc);
                            h = mixStageU64(h, io);
                            h = mixStageU64(h, ic);
                            h = mixStageU64(h, f->getPoolType());
                            h = mixStageU64(h, f->isState(LLFace::TEXTURE_ANIM) ? 1u : 0u);
                            h = mixStageU64(h, reinterpret_cast<std::uintptr_t>(f->mSkinInfo.get()));
                            if (vc >= 3u && sGroupEmittedSet.contains(StagedVbRangeKey{vboSer, vboEp, vs, vs + vc - 1u}))
                            {
                                h = mixStageU64(h, 0xC07E5ED1ULL);
                            }
                        }
                        else
                        {
                            h = mixStageU64(h, 0xDEADFACEULL);
                        }
                        const S32 rawTe = f ? f->getTEOffset() : fi;
                        const U8 teIdx = (rawTe >= 0 && rawTe < static_cast<S32>(numTes))
                            ? static_cast<U8>(rawTe)
                            : static_cast<U8>(fi < static_cast<S32>(numTes) ? fi : 0);
                        const LLTextureEntry* te = (f && f->getTextureEntry())
                            ? f->getTextureEntry()
                            : (teIdx < numTes ? obj->getTE(teIdx) : nullptr);
                        h = mixStageUuid(h, teIdx < numTes ? obj->getRenderMaterialID(teIdx) : LLUUID::null);
                        if (te)
                        {
                            h = mixStageUuid(h, te->getID());
                            h = mixStageColor4(h, te->getColor());
                            h = mixStageU64(h, (te->getFullbright() ? 1u : 0u) | (static_cast<U32>(te->getBumpmap()) << 4u) |
                                               (static_cast<U32>(te->getShiny()) << 12u));
                            h = mixStageFloat(h, te->getGlow());
                            h = mixStageU64(h, reinterpret_cast<std::uintptr_t>(te->getMaterialParams().get()));
                            const LLGLTFMaterial* rawGm = te->getGLTFRenderMaterial()
                                ? te->getGLTFRenderMaterial()
                                : te->getGLTFMaterial();
                            h = mixStageGltf(h, rawGm);
                        }
                        else
                        {
                            h = mixStageColor4(h, f ? f->getFaceColor() : LLColor4::white);
                        }
                        if (f)
                        {
                            const LLViewerTexture* ft0 = f->getTexture();
                            const LLViewerTexture* ftB = f->getTexture(LLRender::BASECOLOR_MAP);
                            h = mixStageUuid(h, ft0 ? ft0->getID() : LLUUID::null);
                            h = mixStageUuid(h, ftB ? ftB->getID() : LLUUID::null);
                        }
                    }
                }
                if (includeRigidXform)
                {
                    const LLVector3 rp = obj->getRenderPosition();
                    const LLQuaternion rr = obj->getRenderRotation();
                    h = mixStageQuant(h, rp.mV[0]);
                    h = mixStageQuant(h, rp.mV[1]);
                    h = mixStageQuant(h, rp.mV[2]);
                    h = mixStageQuant(h, rr.mQ[0], 4096.0f);
                    h = mixStageQuant(h, rr.mQ[1], 4096.0f);
                    h = mixStageQuant(h, rr.mQ[2], 4096.0f);
                    h = mixStageQuant(h, rr.mQ[3], 4096.0f);
                }
                return h ? h : 1u;
            };

            auto captureCleanUnit = [&](StagedFirstBakeUnit& unit,
                                        U64 stamp,
                                        std::size_t drawBefore,
                                        std::size_t vertBefore,
                                        std::size_t idxBefore,
                                        std::size_t vbRangeBefore,
                                        bool& outTexFail) -> bool {
                outTexFail = false;
                unit.draws.clear();
                unit.pbrRoleUvPairs.clear();
                unit.dynVerts.clear();
                unit.dynIndices.clear();
                unit.emittedVbRanges.clear();
                unit.hasNonGpuSkinnedDraw = false;
                unit.valid = false;
                for (std::size_t di2 = drawBefore; di2 < impostorBakeDraws.size(); ++di2)
                {
                    D3D12NativeMeshDrawItem d = impostorBakeDraws[di2];
                    StagedFirstBakeDraw sd{};
                    const std::array<U32, 4> slots{d.textureSlot, d.normalTextureSlot, d.ormTextureSlot, d.emissiveTextureSlot};
                    for (std::size_t ti = 0u; ti < slots.size(); ++ti)
                    {
                        const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(slots[ti]);
                        if (wi < kDirectNativeWorldTexSlotCount)
                        {
                            const U64 key = harvestedTextureKeys.expectedKeys[wi];
                            if (key == 0u || !harvestedTextureKeys.matchesWorldSlotKey(slots[ti], key))
                            {
                                outTexFail = true;
                                return false;
                            }
                            sd.textureKeys[ti] = key;
                        }
                    }
                    if (d.pbrRoleUvIndex != 0u)
                    {
                        if (d.pbrRoleUvIndex > mergedPbrRoleUvPairs.size())
                        {
                            return false;
                        }
                        unit.pbrRoleUvPairs.push_back(mergedPbrRoleUvPairs[d.pbrRoleUvIndex - 1u]);
                        d.pbrRoleUvIndex = static_cast<U32>(unit.pbrRoleUvPairs.size());
                    }
                    const bool isGpuSkinned = (d.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
                    if (!isGpuSkinned)
                    {
                        unit.hasNonGpuSkinnedDraw = true;
                        if (!d.useStaticArena)
                        {
                            if (U64(d.firstIndex) + d.indexCount > impostorBakeIndices.size() || d.indexCount == 0u)
                            {
                                return false;
                            }
                            const auto first = impostorBakeIndices.begin() + d.firstIndex;
                            const auto last = first + d.indexCount;
                            const auto [low, high] = std::minmax_element(first, last);
                            const S64 vBeg = S64(d.baseVertex) + *low;
                            const S64 vEnd2 = S64(d.baseVertex) + *high + 1;
                            if (vBeg < 0 || U64(vEnd2) > impostorBakeVerts.size())
                            {
                                return false;
                            }
                            d.baseVertex = static_cast<S32>(unit.dynVerts.size());
                            d.firstIndex = static_cast<U32>(unit.dynIndices.size());
                            unit.dynVerts.insert(unit.dynVerts.end(),
                                impostorBakeVerts.begin() + vBeg, impostorBakeVerts.begin() + vEnd2);
                            for (auto itIdx = first; itIdx != last; ++itIdx)
                            {
                                unit.dynIndices.push_back(*itIdx - *low);
                            }
                        }
                    }
                    sd.draw = d;
                    unit.draws.push_back(sd);
                }
                for (std::size_t vi = vbRangeBefore; vi < sBakeEmittedVbRanges.size(); ++vi)
                {
                    const auto& r = sBakeEmittedVbRanges[vi];
                    if (!r.vb) continue;
                    uint64_t vboSer = 0u;
                    uint32_t vboEp = 0u;
                    queryVboSerialAndEpochCached(r.vb, vboSer, vboEp);
                    unit.emittedVbRanges.push_back(StagedVbRangeKey{vboSer, vboEp, r.vStart, r.vEnd});
                }
                unit.stamp = stamp;
                unit.stagedCamOrigin = camOriginArr;
                unit.verifiedFrame = frameNum;
                unit.valid = true;
                return true;
            };

            auto checkAndHarvestSingleAttachment = [&](LLViewerObject* attObj, const char*& unitBlocker) {
                if (!attObj || attObj->isDead() || attObj->isHUDAttachment()) return;
                const U32 attLocalId = static_cast<U32>(attObj->getLocalID());
                if (attLocalId == 0u) return;
                LLDrawable* attDrw = attObj->mDrawable.get();
                if (attObj->getPCode() == LL_PCODE_VOLUME)
                {
                    LLVOVolume* attVov = static_cast<LLVOVolume*>(attObj);
                    if (attVov->mGLTFAsset) return;
                    const bool attForceInvisible =
                        attDrw != nullptr && !attDrw->isDead() && attDrw->isState(LLDrawable::FORCE_INVISIBLE);
                    if (!attForceInvisible)
                    {
                        const LLVolume* volume = attVov->getVolume();
                        if (attVov->isMesh() && volume && volume->isMeshAssetLoaded() &&
                            !attVov->getSkinInfo() && !attVov->isSkinInfoUnavaliable())
                        {
                            if (!outfitBlocker)
                            {
                                blockerObject = attObj->getLocalID();
                                blockerFace = -1;
                                blockerDrawableFaces = attDrw && !attDrw->isDead() ? attDrw->getNumFaces() : 0;
                                blockerAuthoredFaces = std::min<S32>(volume->getNumVolumeFaces(), attVov->getNumTEs());
                            }
                            unitBlocker = "skin-info";
                            sBakeRedirect.hasIncompleteBake = true;
                            return;
                        }
                        bool attHasReadyFaceVb = false;
                        bool attLoadedMeshWithoutVb = false;
                        const S32 drawableFaces = attDrw && !attDrw->isDead() ? attDrw->getNumFaces() : 0;
                        const S32 authoredFaces = volume ? std::min<S32>(volume->getNumVolumeFaces(), attVov->getNumTEs()) : 0;
                        for (S32 fi = 0; fi < std::max(drawableFaces, authoredFaces); ++fi)
                        {
                            LLFace* f = fi < drawableFaces ? attDrw->getFace(fi) : nullptr;
                            if (f && f->getVertexBuffer() && f->getGeomCount() >= 3u && f->getIndicesCount() >= 3u)
                            {
                                attHasReadyFaceVb = true;
                            }
                            else if (expectsAttachmentFace(*attVov, f, fi))
                            {
                                if (!outfitBlocker)
                                {
                                    blockerObject = attObj->getLocalID();
                                    blockerFace = fi;
                                    blockerDrawableFaces = drawableFaces;
                                    blockerAuthoredFaces = authoredFaces;
                                }
                                bool repairRequested = false;
                                if (!dec.hasActiveCompleteImpostor &&
                                    !dec.isJellyDoll && !dec.isInvisible && !dec.culledOffFrustum &&
                                    (!attVov->isMesh() || (volume && volume->isMeshAssetLoaded())))
                                {
                                    repairRequested = requestColdOutfitFaceRebuild(*attVov, frameNum);
                                }
                                if (!dec.hasActiveCompleteImpostor && !dec.isJellyDoll)
                                {
                                    noteFirstBakeFaceVboBlocked(dec.avLocalId, *attVov, attDrw, f, fi, drawableFaces,
                                                                authoredFaces, repairRequested, frameNum);
                                }
                                attLoadedMeshWithoutVb = true;
                                break;
                            }
                        }
                        if (!attLoadedMeshWithoutVb && attHasReadyFaceVb)
                        {
                            noteFirstBakeFaceVboReady(static_cast<U32>(attObj->getLocalID()), frameNum);
                        }
                        const bool attGeomRebuildWithoutVb =
                            !volume &&
                            attDrw != nullptr &&
                            !attDrw->isDead() &&
                            !attHasReadyFaceVb &&
                            attDrw->isState(LLDrawable::REBUILD_VOLUME | LLDrawable::REBUILD_GEOMETRY);
                        if ((attVov->isMesh() && (!volume || !volume->isMeshAssetLoaded())) ||
                            (!volume && drawableFaces == 0) ||
                            attGeomRebuildWithoutVb || attLoadedMeshWithoutVb)
                        {
                            unitBlocker = attLoadedMeshWithoutVb ? "face-vbo" : "mesh-asset";
                            sBakeRedirect.hasIncompleteBake = true;
                            return;
                        }
                    }
                }
                if (!attDrw || attDrw->isDead() || attDrw->isState(LLDrawable::FORCE_INVISIBLE))
                {
                    return;
                }
                harvestUnrenderedDrawableFaces(attObj, avatarp, dec.distSq);
            };

            // 1. Collect & stage current Step-2a group replays (stable key + exact stamp).
            static thread_local std::vector<std::pair<U64, U32>> sActiveGroupKeys;
            sActiveGroupKeys.clear();
            sActiveGroupKeys.reserve(groupCount);
            static thread_local std::vector<LLViewerObject*> sCurAttObjs;
            static thread_local std::vector<LLViewerObject*> sStageAttStack;
            static thread_local std::unordered_set<U64> sSeenAttKeys;
            bool anyUploadCap = false;
            bool anyAsyncPending = false;
            bool anyUnreadyTex = false;
            bool anyIncompleteGeom = false;
            U32 blockedUnitCount = 0u;
            constexpr U32 kSuppressedBakeDeferredSliceCap = 16u;

            {
                struct ScopedFirstBakeStagingOnly
                {
                    bool prev;
                    ScopedFirstBakeStagingOnly() noexcept : prev(sFirstBakeStagingOnly) { sFirstBakeStagingOnly = true; }
                    ~ScopedFirstBakeStagingOnly() noexcept { sFirstBakeStagingOnly = prev; }
                } stagingOnlyGuard;

                for (U32 gi = 0u; gi < groupCount; ++gi)
                {
                    U64 gKey = 0u;
                    const U64 gStamp = hashGroupUnit(groupReplays[gi], gKey);
                    if (gKey == 0u) continue;
                    sActiveGroupKeys.push_back({gKey, gi});
                    sSeenGroupKeys.insert(gKey);
                    auto it = stage.groupUnits.find(gKey);
                    if (it != stage.groupUnits.end() && it->second.valid && it->second.stamp == gStamp)
                    {
                        it->second.verifiedFrame = frameNum;
                        for (const auto& r : it->second.emittedVbRanges) sGroupEmittedSet.insert(r);
                        continue;
                    }
                    const bool uploadBlocked = anyUploadCap && frameDeferredBakeSlices >= kSuppressedBakeDeferredSliceCap;
                    if (uploadBlocked || firstBakeTimeExpired())
                    {
                        if (!uploadBlocked && !outfitBlocker) outfitBlocker = "cpu-time-slice";
                        yieldedColdWork = true;
                        break;
                    }
                    const std::size_t dBef = impostorBakeDraws.size();
                    const std::size_t vBef = impostorBakeVerts.size();
                    const std::size_t iBef = impostorBakeIndices.size();
                    const std::size_t uvBef = mergedPbrRoleUvPairs.size();
                    sBakeEmittedVbRanges.clear();
                    sBakeRedirect.hasUnreadyTextures = false;
                    sBakeRedirect.hasIncompleteBake = false;
                    sBakeRedirect.abortedByUploadCap = false;
                    sBakeRedirect.abortedByAsyncPending = false;
                    const BakedStep2aReplayDraw& rep = groupReplays[gi];
                    appendDrawInfoBatch(
                        rep.info, rep.isRigged, rep.drawMode, nullptr, nullptr, rep.poolType, 0u, dec.distSq, rep.passType);
                    ++prepWorked;
                    const bool unitClean = !sBakeRedirect.abortedByUploadCap && !sBakeRedirect.abortedByAsyncPending &&
                        !sBakeRedirect.hasUnreadyTextures && !sBakeRedirect.hasIncompleteBake;
                    if (unitClean)
                    {
                        auto& unit = stage.groupUnits[gKey];
                        bool capTexFail = false;
                        if (captureCleanUnit(unit, gStamp, dBef, vBef, iBef, 0u, capTexFail))
                        {
                            for (const auto& r : unit.emittedVbRanges) sGroupEmittedSet.insert(r);
                            ++stagedProgressed;
                        }
                        else
                        {
                            stage.groupUnits.erase(gKey);
                            anyUnreadyTex |= capTexFail;
                            anyIncompleteGeom |= !capTexFail;
                            ++blockedUnitCount;
                        }
                    }
                    else
                    {
                        stage.groupUnits.erase(gKey);
                        anyUploadCap |= sBakeRedirect.abortedByUploadCap;
                        anyAsyncPending |= sBakeRedirect.abortedByAsyncPending;
                        anyUnreadyTex |= sBakeRedirect.hasUnreadyTextures;
                        anyIncompleteGeom |= sBakeRedirect.hasIncompleteBake;
                        ++blockedUnitCount;
                    }
                    impostorBakeDraws.resize(dBef);
                    impostorBakeVerts.resize(vBef);
                    impostorBakeIndices.resize(iBef);
                    mergedPbrRoleUvPairs.resize(uvBef);
                }
                if (!yieldedColdWork)
                {
                    std::erase_if(stage.groupUnits, [&](const auto& kv) { return !sSeenGroupKeys.contains(kv.first); });
                }

                // 2. Collect flat list of live non-HUD attachment objects in deterministic hierarchy order.
                sCurAttObjs.clear();
                sSeenAttKeys.clear();
                for (const auto* attPt : frameAttachmentPoints.subspan(attachments.firstPoint, attachments.pointCount))
                {
                    for (const LLPointer<LLViewerObject>& attRoot : attPt->mAttachedObjects)
                    {
                        if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment()) continue;
                        if constexpr (kCacheAttachmentOwnerHierarchy)
                        {
                            if (attRoot->getChildren().empty())
                            {
                                sCurAttObjs.push_back(attRoot.get());
                                continue;
                            }
                            auto foundBr = sAttachmentBranches.find(attRoot.get());
                            if (foundBr != sAttachmentBranches.end() && foundBr->second.rootId == attRoot->getID())
                            {
                                const auto& brNodes = foundBr->second.nodes;
                                for (std::size_t ni = 0u; ni < brNodes.size();)
                                {
                                    LLViewerObject* brObj = brNodes[ni].object;
                                    if (brObj->isDead() || brObj->isHUDAttachment())
                                    {
                                        ni = brNodes[ni].end;
                                        continue;
                                    }
                                    sCurAttObjs.push_back(brObj);
                                    ++ni;
                                }
                                continue;
                            }
                        }
                        sStageAttStack.clear();
                        sStageAttStack.push_back(attRoot.get());
                        while (!sStageAttStack.empty())
                        {
                            LLViewerObject* curObj = sStageAttStack.back();
                            sStageAttStack.pop_back();
                            if (!curObj || curObj->isDead() || curObj->isHUDAttachment()) continue;
                            sCurAttObjs.push_back(curObj);
                            for (const LLPointer<LLViewerObject>& ch : curObj->getChildren())
                            {
                                if (ch.notNull() && !ch->isDead() && !ch->isHUDAttachment())
                                {
                                    sStageAttStack.push_back(ch.get());
                                }
                            }
                        }
                    }
                }
                stagedTotalUnits = static_cast<U32>(sActiveGroupKeys.size() + sCurAttObjs.size());

                // 3. Validate cached attachment units and stage missing/dirty units within this frame's budget,
                // resuming from stage.nextAttCursor so blocked prefix units never starve the rest of the outfit.
                const std::size_t attCount = sCurAttObjs.size();
                const std::size_t attStart = (attCount > 0u) ? (stage.nextAttCursor % attCount) : 0u;
                for (std::size_t stepIdx = 0u; stepIdx < attCount; ++stepIdx)
                {
                    const std::size_t idx = (attStart + stepIdx) % attCount;
                    LLViewerObject* attObj = sCurAttObjs[idx];
                    const U64 attKey = makeObjKey64(attObj);
                    if (attKey == 0u) continue;
                    sSeenAttKeys.insert(attKey);
                    if (yieldedColdWork) continue;
                    auto it = stage.attUnits.find(attKey);
                    const bool hadRigid = (it != stage.attUnits.end() && it->second.hasNonGpuSkinnedDraw);
                    const U64 attStamp = hashAttachmentObj(attObj, hadRigid);
                    if (it != stage.attUnits.end() && it->second.valid && it->second.stamp == attStamp)
                    {
                        it->second.verifiedFrame = frameNum;
                        continue;
                    }
                    const bool uploadBlocked = anyUploadCap && frameDeferredBakeSlices >= kSuppressedBakeDeferredSliceCap;
                    if (uploadBlocked || firstBakeTimeExpired())
                    {
                        stage.nextAttCursor = static_cast<U32>(idx);
                        if (!uploadBlocked && !outfitBlocker) outfitBlocker = "cpu-time-slice";
                        yieldedColdWork = true;
                        continue;
                    }
                    const std::size_t dBef = impostorBakeDraws.size();
                    const std::size_t vBef = impostorBakeVerts.size();
                    const std::size_t iBef = impostorBakeIndices.size();
                    const std::size_t uvBef = mergedPbrRoleUvPairs.size();
                    sBakeEmittedVbRanges.clear();
                    // Seed deduplication for any face of attObj already emitted by a valid staged group replay.
                    if (!sGroupEmittedSet.empty() && attObj->mDrawable.notNull() && !attObj->mDrawable->isDead())
                    {
                        for (LLFace* f : attObj->mDrawable->getFaces())
                        {
                            if (!f || !f->getVertexBuffer() || f->getGeomCount() < 3u) continue;
                            uint64_t fSer = 0u;
                            uint32_t fEp = 0u;
                            queryVboSerialAndEpochCached(f->getVertexBuffer(), fSer, fEp);
                            const U32 vs = f->getGeomStart();
                            const U32 ve = vs + f->getGeomCount() - 1u;
                            if (sGroupEmittedSet.contains(StagedVbRangeKey{fSer, fEp, vs, ve}))
                            {
                                noteBakeVbRangeEmitted(f->getVertexBuffer(), vs, ve);
                            }
                        }
                    }
                    const std::size_t vbBef = sBakeEmittedVbRanges.size();
                    sBakeRedirect.hasUnreadyTextures = false;
                    sBakeRedirect.hasIncompleteBake = false;
                    sBakeRedirect.abortedByUploadCap = false;
                    sBakeRedirect.abortedByAsyncPending = false;
                    const char* unitBlocker = nullptr;
                    checkAndHarvestSingleAttachment(attObj, unitBlocker);
                    ++prepWorked;
                    const bool unitClean = !unitBlocker && !sBakeRedirect.abortedByUploadCap &&
                        !sBakeRedirect.abortedByAsyncPending && !sBakeRedirect.hasUnreadyTextures &&
                        !sBakeRedirect.hasIncompleteBake;
                    if (unitClean)
                    {
                        auto& unit = stage.attUnits[attKey];
                        bool capTexFail = false;
                        if (captureCleanUnit(unit, attStamp, dBef, vBef, iBef, vbBef, capTexFail))
                        {
                            if (unit.hasNonGpuSkinnedDraw && !hadRigid)
                            {
                                unit.stamp = hashAttachmentObj(attObj, true);
                            }
                            ++stagedProgressed;
                        }
                        else
                        {
                            stage.attUnits.erase(attKey);
                            anyUnreadyTex |= capTexFail;
                            anyIncompleteGeom |= !capTexFail;
                            ++blockedUnitCount;
                        }
                    }
                    else
                    {
                        stage.attUnits.erase(attKey);
                        if (unitBlocker && !outfitBlocker) outfitBlocker = unitBlocker;
                        anyUploadCap |= sBakeRedirect.abortedByUploadCap;
                        anyAsyncPending |= sBakeRedirect.abortedByAsyncPending;
                        anyUnreadyTex |= sBakeRedirect.hasUnreadyTextures;
                        anyIncompleteGeom |= sBakeRedirect.hasIncompleteBake;
                        ++blockedUnitCount;
                    }
                    stage.nextAttCursor = static_cast<U32>((idx + 1u) % attCount);
                    impostorBakeDraws.resize(dBef);
                    impostorBakeVerts.resize(vBef);
                    impostorBakeIndices.resize(iBef);
                    mergedPbrRoleUvPairs.resize(uvBef);
                }
                if (!yieldedColdWork)
                {
                    std::erase_if(stage.attUnits, [&](const auto& kv) { return !sSeenAttKeys.contains(kv.first); });
                    stage.nextAttCursor = 0u;
                }
                stagedCompletedUnits = std::min(
                    stagedTotalUnits,
                    static_cast<U32>(stage.groupUnits.size() + stage.attUnits.size()));
            }

            // 4. Whole-avatar guards and coherent final packet publication (or incomplete job submission on external blocker).
            bool submittedStagedJob = false;
            if (!yieldedColdWork && !anyUploadCap && !anyAsyncPending)
            {
                if (hasUnboundPendingWorldAttachment(*avatarp))
                {
                    if (!outfitBlocker) outfitBlocker = "pending-world-object";
                    anyIncompleteGeom = true;
                }
                else if (missingAnnouncedWorldAttachment(*avatarp) &&
                         !announcedAttachmentWaitExpired(*avatarp, dec, frameNum, curSceneElapsedSec))
                {
                    // Round 23: bounded wait; afterwards the outfit publishes with what is present.
                    if (!outfitBlocker) outfitBlocker = "announced-world-object";
                    anyIncompleteGeom = true;
                }
                bool suppressBody = false;
                bool attachmentListPending = false;
                if (!avatarp->isControlAvatar())
                {
                    const CrowdAvatarImpostorRecord* existRec =
                        sCrowdImpostorTracker.findPtr(dec.uuidLo, dec.uuidHi);
                    const double seenAgeSec =
                        (existRec != nullptr && existRec->firstSeenElapsedSec > 0.0 &&
                         curSceneElapsedSec >= existRec->firstSeenElapsedSec)
                            ? (curSceneElapsedSec - existRec->firstSeenElapsedSec)
                            : 0.0;
                    if (avatarp->hasPendingAttachedMeshes() && seenAgeSec < 20.0)
                    {
                        suppressBody = true;
                    }
                    else if (existRec != nullptr &&
                             firstBakeAttachmentDataUnsettled(*avatarp, existRec->firstSeenElapsedSec, curSceneElapsedSec))
                    {
                        // Round 22: late arrival without attachment list or attachments; never stage a bare body.
                        suppressBody = true;
                        attachmentListPending = true;
                    }
                }
                if (suppressBody)
                {
                    if (!outfitBlocker) outfitBlocker = attachmentListPending ? "attachment-list-pending" : "body-awaits-outfit";
                    sBakeRedirect.abortedByAsyncPending = true;
                    stagedBlockedExternal = true;
                }
                else
                {
                    const bool allUnitsStaged = !anyUnreadyTex && !anyIncompleteGeom && blockedUnitCount == 0u;
                    stagedBlockedExternal = !allUnitsStaged;
                    if (allUnitsStaged && prepWorked > 0u && firstBakeTimeExpired())
                    {
                        stagedDeferredPublishNextFrame = true;
                    }
                    else
                    {
                        // Validate every staged draw's live GPU resources, freshly skin rigged slices for this exact frame,
                        // and emit a coherent packet (complete when allUnitsStaged, or explicitly marked incomplete on external
                        // blockers so GPU rejection and rebake backoff remain exact).
                        sBakeRedirect.hasUnreadyTextures = false;
                        sBakeRedirect.hasIncompleteBake = false;
                        sBakeRedirect.abortedByUploadCap = false;
                        sBakeRedirect.abortedByAsyncPending = false;
                        sBakeRedirect.anyBounds = false;
                        sBakeRedirect.minW = {1e30f, 1e30f, 1e30f};
                        sBakeRedirect.maxW = {-1e30f, -1e30f, -1e30f};
                        sBakeRedirect.maxRadialXY = 0.0f;
                        auto& cutState = nativeCutoverState();
                        const std::size_t firstBakePbrUv = mergedPbrRoleUvPairs.size();
                        bool publishValid = true;
                        bool arenaSlotShortage = false;
                        bool publishLockContended = false;
                        U32 invalidatedUnitCount = 0u;

                        // Pre-validate all staged units in a single zero-allocation pass so transient
                        // texture-mutex contention never deletes staged units and any evicted slices or
                        // textures are purged together in one pass instead of 1 unit every 4 frames.
                        auto validateStagedUnitLive = [&](StagedFirstBakeUnit& unit,
                                                          const LLDrawInfo* liveGroupInfo,
                                                          const LLViewerObject* liveAttObj,
                                                          bool& outLockContended) -> bool {
                            outLockContended = false;
                            for (StagedFirstBakeDraw& sd : unit.draws)
                            {
                                D3D12NativeMeshDrawItem& d = sd.draw;
                                std::array<U32*, 4> slots{&d.textureSlot, &d.normalTextureSlot, &d.ormTextureSlot, &d.emissiveTextureSlot};
                                for (std::size_t ti = 0u; ti < slots.size(); ++ti)
                                {
                                    const U64 key = sd.textureKeys[ti];
                                    if (key == 0u) continue;
                                    U32 wi = firedodoWorldTexSrvSlotToPoolIdx(*slots[ti]);
                                    if (wi >= kDirectNativeWorldTexSlotCount ||
                                        cutState.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) != key)
                                    {
                                        std::unique_lock lock(cutState.mutex, std::try_to_lock);
                                        if (!lock.owns_lock())
                                        {
                                            outLockContended = true;
                                            noteFirstBakeIncompleteSubReason("publish-tex-lock");
                                            return false;
                                        }
                                        const auto foundTex = cutState.directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(key));
                                        if (foundTex == cutState.directPresentWorldTexKeyToSlotIdx.end())
                                        {
                                            noteFirstBakeIncompleteSubReason("publish-tex-evicted");
                                            return false;
                                        }
                                        wi = foundTex->second;
                                        if (wi >= kDirectNativeWorldTexSlotCount || cutState.directPresentWorldTexKey[wi] != key ||
                                            (ti != 1u && cutState.directPresentWorldTexFormat[wi] == DXGI_FORMAT_BC5_UNORM))
                                        {
                                            noteFirstBakeIncompleteSubReason("publish-tex-evicted");
                                            return false;
                                        }
                                        *slots[ti] = firedodoWorldTexPoolIdxToSrvSlot(wi);
                                    }
                                    if (harvestedTextureKeys.expectedKeys[wi] &&
                                        !harvestedTextureKeys.matchesWorldSlotKey(*slots[ti], key))
                                    {
                                        noteFirstBakeIncompleteSubReason("publish-tex-conflict");
                                        return false;
                                    }
                                }

                                const bool isGpuSkinned = (d.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
                                if (isGpuSkinned)
                                {
                                    auto itSl = sRiggedSliceCache.find(d.dxrSliceSourceVbo);
                                    if (itSl == sRiggedSliceCache.end())
                                    {
                                        noteFirstBakeIncompleteSubReason("publish-rig-evicted");
                                        return false;
                                    }
                                    const D3D12CachedRiggedSlice& rSlice = itSl->second;
                                    if (rSlice.ownerAvatarLocalId != d.riggedAvatarId ||
                                        rSlice.riggedArenaGeneration != sRiggedBindArenaGeneration ||
                                        rSlice.emittedIndexCount < 3u ||
                                        rSlice.vCount != d.dxrSliceVertexCount ||
                                        d.firstIndex < rSlice.riggedArenaFirstIdx ||
                                        U64(d.firstIndex) + d.indexCount > U64(rSlice.riggedArenaFirstIdx) + rSlice.emittedIndexCount)
                                    {
                                        noteFirstBakeIncompleteSubReason("publish-rig-evicted");
                                        return false;
                                    }
                                    LLVOAvatar* skinAv = (d.riggedAvatarId == dec.avLocalId) ? avatarp : nullptr;
                                    if (!skinAv && d.riggedAvatarId != 0u)
                                    {
                                        const auto skinIdx = sRoFrameAttachmentOwners.findByAvatarLocalId(d.riggedAvatarId);
                                        if (skinIdx > 0u && skinIdx < sRoFrameAvatarDecisions.size())
                                        {
                                            skinAv = sRoFrameAvatarDecisions[skinIdx].avatarp;
                                        }
                                    }
                                    if (!skinAv || skinAv->isDead())
                                    {
                                        noteFirstBakeIncompleteSubReason("publish-skin-av");
                                        return false;
                                    }
                                    const LLMeshSkinInfo* liveSkin = liveGroupInfo
                                        ? liveGroupInfo->mSkinInfo.get()
                                        : resolveLiveSkinInfoForAttachment(liveAttObj, rSlice.cachedSkinInfo);
                                    if (!liveSkin)
                                    {
                                        noteFirstBakeIncompleteSubReason("publish-skin-info");
                                        return false;
                                    }
                                }
                                else if (d.useStaticArena)
                                {
                                    if (stage.staticGeneration != sStaticArenaGeneration)
                                    {
                                        noteFirstBakeIncompleteSubReason("publish-static-evicted");
                                        return false;
                                    }
                                    const auto keysIt = sVboSerialToSliceKeys.find(d.dxrSliceSourceVbo);
                                    if (keysIt == sVboSerialToSliceKeys.end())
                                    {
                                        noteFirstBakeIncompleteSubReason("publish-static-evicted");
                                        return false;
                                    }
                                    bool foundStatic = false;
                                    for (const U64 sk : keysIt->second)
                                    {
                                        const auto sIt = staticVboSliceCache.find(sk);
                                        if (sIt == staticVboSliceCache.end()) continue;
                                        const auto& s = sIt->second;
                                        if (s.arenaGeneration == sStaticArenaGeneration &&
                                            s.dxrRangeRevision == d.dxrSliceRevision &&
                                            s.arenaBaseVert == d.baseVertex &&
                                            d.firstIndex >= s.arenaFirstIdx &&
                                            U64(d.firstIndex) + d.indexCount <= U64(s.arenaFirstIdx) + s.emittedIndexCount)
                                        {
                                            foundStatic = true;
                                            break;
                                        }
                                    }
                                    if (!foundStatic)
                                    {
                                        noteFirstBakeIncompleteSubReason("publish-static-evicted");
                                        return false;
                                    }
                                }
                            }
                            return true;
                        };

                        for (const auto& [gKey, gi] : sActiveGroupKeys)
                        {
                            auto it = stage.groupUnits.find(gKey);
                            if (it == stage.groupUnits.end())
                            {
                                if (stagedBlockedExternal) continue;
                                publishValid = false;
                                ++invalidatedUnitCount;
                                continue;
                            }
                            bool lockCont = false;
                            if (!validateStagedUnitLive(it->second, groupReplays[gi].info, nullptr, lockCont))
                            {
                                publishValid = false;
                                if (lockCont)
                                {
                                    publishLockContended = true;
                                    break;
                                }
                                stage.groupUnits.erase(it);
                                ++invalidatedUnitCount;
                            }
                        }
                        if (!publishLockContended)
                        {
                            for (LLViewerObject* attObj : sCurAttObjs)
                            {
                                const U64 attKey = makeObjKey64(attObj);
                                if (attKey == 0u) continue;
                                auto it = stage.attUnits.find(attKey);
                                if (it == stage.attUnits.end())
                                {
                                    if (stagedBlockedExternal) continue;
                                    publishValid = false;
                                    ++invalidatedUnitCount;
                                    continue;
                                }
                                bool lockCont = false;
                                if (!validateStagedUnitLive(it->second, nullptr, attObj, lockCont))
                                {
                                    publishValid = false;
                                    if (lockCont)
                                    {
                                        publishLockContended = true;
                                        break;
                                    }
                                    stage.attUnits.erase(it);
                                    ++invalidatedUnitCount;
                                }
                            }
                        }

                        auto emitStagedUnitForPublish = [&](StagedFirstBakeUnit& unit,
                                                            const LLDrawInfo* liveGroupInfo,
                                                            const LLViewerObject* liveAttObj) -> bool {
                            S32 unitDynVertOff = 0;
                            U32 unitDynIdxOff = 0u;
                            U32 unitPbrUvOff = 0u;
                            if (!unit.pbrRoleUvPairs.empty())
                            {
                                if (mergedPbrRoleUvPairs.size() + unit.pbrRoleUvPairs.size() > kMaxPbrRoleUvPairs)
                                {
                                    noteFirstBakeIncompleteSubReason("publish-pbr-uv-cap");
                                    return false;
                                }
                                unitPbrUvOff = static_cast<U32>(mergedPbrRoleUvPairs.size());
                                mergedPbrRoleUvPairs.insert(
                                    mergedPbrRoleUvPairs.end(),
                                    unit.pbrRoleUvPairs.begin(),
                                    unit.pbrRoleUvPairs.end());
                            }
                            if (!unit.dynVerts.empty() || !unit.dynIndices.empty())
                            {
                                unitDynVertOff = static_cast<S32>(impostorBakeVerts.size());
                                unitDynIdxOff = static_cast<U32>(impostorBakeIndices.size());
                                impostorBakeVerts.insert(impostorBakeVerts.end(), unit.dynVerts.begin(), unit.dynVerts.end());
                                impostorBakeIndices.insert(impostorBakeIndices.end(), unit.dynIndices.begin(), unit.dynIndices.end());
                            }
                            for (StagedFirstBakeDraw& sd : unit.draws)
                            {
                                D3D12NativeMeshDrawItem d = sd.draw;
                                if (d.pbrRoleUvIndex != 0u)
                                {
                                    d.pbrRoleUvIndex += unitPbrUvOff;
                                }
                                std::array<U32*, 4> slots{&d.textureSlot, &d.normalTextureSlot, &d.ormTextureSlot, &d.emissiveTextureSlot};
                                for (std::size_t ti = 0u; ti < slots.size(); ++ti)
                                {
                                    const U64 key = sd.textureKeys[ti];
                                    if (key == 0u) continue;
                                    U32 wi = firedodoWorldTexSrvSlotToPoolIdx(*slots[ti]);
                                    if (wi >= kDirectNativeWorldTexSlotCount ||
                                        cutState.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) != key)
                                    {
                                        std::unique_lock lock(cutState.mutex, std::try_to_lock);
                                        if (!lock.owns_lock())
                                        {
                                            publishLockContended = true;
                                            noteFirstBakeIncompleteSubReason("publish-tex-lock");
                                            return false;
                                        }
                                        const auto foundTex = cutState.directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(key));
                                        if (foundTex == cutState.directPresentWorldTexKeyToSlotIdx.end())
                                        {
                                            noteFirstBakeIncompleteSubReason("publish-tex-evicted");
                                            return false;
                                        }
                                        wi = foundTex->second;
                                        if (wi >= kDirectNativeWorldTexSlotCount || cutState.directPresentWorldTexKey[wi] != key ||
                                            (ti != 1u && cutState.directPresentWorldTexFormat[wi] == DXGI_FORMAT_BC5_UNORM))
                                        {
                                            noteFirstBakeIncompleteSubReason("publish-tex-evicted");
                                            return false;
                                        }
                                        *slots[ti] = firedodoWorldTexPoolIdxToSrvSlot(wi);
                                    }
                                    if (harvestedTextureKeys.expectedKeys[wi] &&
                                        !harvestedTextureKeys.matchesWorldSlotKey(*slots[ti], key))
                                    {
                                        noteFirstBakeIncompleteSubReason("publish-tex-conflict");
                                        return false;
                                    }
                                    touchWorldTexSlotFrame(*slots[ti]);
                                    firedodo_d3d12_cutover::noteWorldTexSrvSlotDemand(
                                        cutState,
                                        *slots[ti],
                                        firedodo_d3d12_cutover::kWorldTexOwnerBitImpostorBake,
                                        firedodo_d3d12_cutover::kImpostorBakeMaxTexDim);
                                    harvestedTextureKeys.note(*slots[ti], key);
                                }

                                const bool isGpuSkinned = (d.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u;
                                if (isGpuSkinned)
                                {
                                    auto itSl = sRiggedSliceCache.find(d.dxrSliceSourceVbo);
                                    if (itSl == sRiggedSliceCache.end())
                                    {
                                        noteFirstBakeIncompleteSubReason("publish-rig-evicted");
                                        return false;
                                    }
                                    D3D12CachedRiggedSlice& rSlice = itSl->second;
                                    if (rSlice.ownerAvatarLocalId != d.riggedAvatarId ||
                                        rSlice.riggedArenaGeneration != sRiggedBindArenaGeneration ||
                                        rSlice.emittedIndexCount < 3u ||
                                        rSlice.vCount != d.dxrSliceVertexCount ||
                                        d.firstIndex < rSlice.riggedArenaFirstIdx ||
                                        U64(d.firstIndex) + d.indexCount > U64(rSlice.riggedArenaFirstIdx) + rSlice.emittedIndexCount)
                                    {
                                        noteFirstBakeIncompleteSubReason("publish-rig-evicted");
                                        return false;
                                    }
                                    LLVOAvatar* skinAv = (d.riggedAvatarId == dec.avLocalId) ? avatarp : nullptr;
                                    if (!skinAv && d.riggedAvatarId != 0u)
                                    {
                                        const auto skinIdx = sRoFrameAttachmentOwners.findByAvatarLocalId(d.riggedAvatarId);
                                        if (skinIdx > 0u && skinIdx < sRoFrameAvatarDecisions.size())
                                        {
                                            skinAv = sRoFrameAvatarDecisions[skinIdx].avatarp;
                                        }
                                    }
                                    if (!skinAv || skinAv->isDead())
                                    {
                                        noteFirstBakeIncompleteSubReason("publish-skin-av");
                                        return false;
                                    }
                                    const LLMeshSkinInfo* liveSkin = liveGroupInfo
                                        ? liveGroupInfo->mSkinInfo.get()
                                        : resolveLiveSkinInfoForAttachment(liveAttObj, rSlice.cachedSkinInfo);
                                    if (!liveSkin)
                                    {
                                        noteFirstBakeIncompleteSubReason("publish-skin-info");
                                        return false;
                                    }
                                    if (!ensureSlicePersistentSkinnedSlot(rSlice, rSlice.vCount))
                                    {
                                        arenaSlotShortage = true;
                                        return false;
                                    }
                                    FrameAvatarSkinPaletteEntry* palEntry = resolveFrameAvatarSkinPalette(skinAv, liveSkin);
                                    if (!palEntry || !palEntry->palettePtr || palEntry->paletteJointCount == 0u)
                                    {
                                        noteFirstBakeIncompleteSubReason("publish-skin-palette");
                                        return false;
                                    }
                                    const LLMatrix4a* skinPal = palEntry->palettePtr;
                                    const U32 skinPalCount = palEntry->paletteJointCount;
                                    std::uint64_t fullPalHash = palEntry->palettePoseHash;
                                    if (fullPalHash == 0u)
                                    {
                                        fullPalHash = 14695981039346656037ULL;
                                        for (U32 bi = 0u; bi < skinPalCount; ++bi)
                                        {
                                            fullPalHash = hashQuantizedBoneMatrix3x4(fullPalHash, skinPal[bi].getF32ptr());
                                        }
                                        if (fullPalHash == 0u) fullPalHash = 1ULL;
                                    }
                                    std::uint64_t skinPalHash = fullPalHash;
                                    if (rSlice.lastVerifiedFullPalHash == fullPalHash &&
                                        rSlice.hasValidBounds && rSlice.skinPaletteHash != 0u)
                                    {
                                        skinPalHash = rSlice.skinPaletteHash;
                                    }
                                    else if (!rSlice.jointBindBoxes.empty())
                                    {
                                        std::uint64_t weightedHash = 14695981039346656037ULL;
                                        const std::uint32_t* preHashes =
                                            palEntry->jointQuantHashCount > 0u ? palEntry->jointQuantHashes32.data() : nullptr;
                                        const U32 preHashCount = preHashes ? palEntry->jointQuantHashCount : 0u;
                                        for (const auto& jb : rSlice.jointBindBoxes)
                                        {
                                            if (jb.jointIdx < skinPalCount)
                                            {
                                                weightedHash = (weightedHash ^ static_cast<U64>(jb.jointIdx)) * 1099511628211ULL;
                                                if (jb.jointIdx < preHashCount)
                                                    weightedHash = (weightedHash ^ static_cast<U64>(preHashes[jb.jointIdx])) * 1099511628211ULL;
                                                else
                                                    weightedHash = hashQuantizedBoneMatrix3x4(weightedHash, skinPal[jb.jointIdx].getF32ptr());
                                            }
                                        }
                                        skinPalHash = weightedHash ? weightedHash : 1ULL;
                                        rSlice.lastVerifiedFullPalHash = fullPalHash;
                                    }
                                    else
                                    {
                                        rSlice.lastVerifiedFullPalHash = fullPalHash;
                                    }
                                    if (!rSlice.hasValidBounds || rSlice.skinPaletteHash != skinPalHash)
                                    {
                                        float minWx = 1e30f, minWy = 1e30f, minWz = 1e30f;
                                        float maxWx = -1e30f, maxWy = -1e30f, maxWz = -1e30f;
                                        for (const auto& jb : rSlice.jointBindBoxes)
                                        {
                                            const U32 jIdx = std::min<U32>(jb.jointIdx, skinPalCount - 1u);
                                            const F32* m = skinPal[jIdx].getF32ptr();
                                            const float cx = 0.5f * (jb.minP[0] + jb.maxP[0]);
                                            const float cy = 0.5f * (jb.minP[1] + jb.maxP[1]);
                                            const float cz = 0.5f * (jb.minP[2] + jb.maxP[2]);
                                            const float hx = 0.5f * std::max(0.0f, jb.maxP[0] - jb.minP[0]);
                                            const float hy = 0.5f * std::max(0.0f, jb.maxP[1] - jb.minP[1]);
                                            const float hz = 0.5f * std::max(0.0f, jb.maxP[2] - jb.minP[2]);
                                            const float wcx = cx * m[0] + cy * m[4] + cz * m[8] + m[12];
                                            const float wcy = cx * m[1] + cy * m[5] + cz * m[9] + m[13];
                                            const float wcz = cx * m[2] + cy * m[6] + cz * m[10] + m[14];
                                            const float whx = hx * std::fabs(m[0]) + hy * std::fabs(m[4]) + hz * std::fabs(m[8]);
                                            const float why = hx * std::fabs(m[1]) + hy * std::fabs(m[5]) + hz * std::fabs(m[9]);
                                            const float whz = hx * std::fabs(m[2]) + hy * std::fabs(m[6]) + hz * std::fabs(m[10]);
                                            if (std::isfinite(wcx) && std::isfinite(wcy) && std::isfinite(wcz) &&
                                                std::isfinite(whx) && std::isfinite(why) && std::isfinite(whz))
                                            {
                                                minWx = std::min(minWx, wcx - whx);
                                                minWy = std::min(minWy, wcy - why);
                                                minWz = std::min(minWz, wcz - whz);
                                                maxWx = std::max(maxWx, wcx + whx);
                                                maxWy = std::max(maxWy, wcy + why);
                                                maxWz = std::max(maxWz, wcz + whz);
                                            }
                                        }
                                        if (minWx <= maxWx && minWy <= maxWy && minWz <= maxWz)
                                        {
                                            rSlice.hasValidBounds = finalizeConservativeRiggedAabb(
                                                minWx, minWy, minWz, maxWx, maxWy, maxWz,
                                                rSlice.worldCenter, rSlice.worldHalfExtents);
                                        }
                                        rSlice.skinPaletteHash = skinPalHash;
                                        rSlice.lastSkinFrame = frameNum;
                                    }
                                    const U32 outSkinnedBaseVert = dispatchOrReuseGpuSkinnedSlice(
                                        rSlice, rSlice.vCount, true, false, skinPalHash, fullPalHash,
                                        palEntry, skinPal, skinPalCount, skinAv, liveSkin, rSlice.cachedSkinHash, d.drawId);
                                    d.baseVertex = static_cast<S32>(outSkinnedBaseVert);
                                    d.dxrSliceRevision = rSlice.lastGpuSkinnedPoseHash ? rSlice.lastGpuSkinnedPoseHash : 1ull;
                                    d.usePreviousSkinnedPosition = false;
                                    d.hasLocalCenter = rSlice.hasValidBounds;
                                    d.localCenter = rSlice.worldCenter;
                                    d.worldHalfExtents = rSlice.worldHalfExtents;
                                    d.worldMatrixCamRel = {
                                        1.0f, 0.0f, 0.0f, -camOriginArr[0],
                                        0.0f, 1.0f, 0.0f, -camOriginArr[1],
                                        0.0f, 0.0f, 1.0f, -camOriginArr[2],
                                        0.0f, 0.0f, 0.0f,  1.0f};
                                    rSlice.lastUsedFrame = frameNum;
                                }
                                else if (d.useStaticArena)
                                {
                                    if (stage.staticGeneration != sStaticArenaGeneration) return false;
                                    const auto keysIt = sVboSerialToSliceKeys.find(d.dxrSliceSourceVbo);
                                    if (keysIt == sVboSerialToSliceKeys.end()) return false;
                                    bool foundStatic = false;
                                    for (const U64 sk : keysIt->second)
                                    {
                                        const auto sIt = staticVboSliceCache.find(sk);
                                        if (sIt == staticVboSliceCache.end()) continue;
                                        auto& s = sIt->second;
                                        if (s.arenaGeneration == sStaticArenaGeneration &&
                                            s.dxrRangeRevision == d.dxrSliceRevision &&
                                            s.arenaBaseVert == d.baseVertex &&
                                            d.firstIndex >= s.arenaFirstIdx &&
                                            U64(d.firstIndex) + d.indexCount <= U64(s.arenaFirstIdx) + s.emittedIndexCount)
                                        {
                                            s.lastUsedFrame = frameNum;
                                            foundStatic = true;
                                            break;
                                        }
                                    }
                                    if (!foundStatic) return false;
                                    for (std::size_t ci = 0u; ci < 3u; ++ci)
                                    {
                                        d.worldMatrixCamRel[ci * 4u + 3u] += unit.stagedCamOrigin[ci] - camOriginArr[ci];
                                    }
                                }
                                else
                                {
                                    d.baseVertex += unitDynVertOff;
                                    d.firstIndex += unitDynIdxOff;
                                    for (std::size_t ci = 0u; ci < 3u; ++ci)
                                    {
                                        d.worldMatrixCamRel[ci * 4u + 3u] += unit.stagedCamOrigin[ci] - camOriginArr[ci];
                                    }
                                }

                                impostorBakeDraws.push_back(d);
                                if (d.hasLocalCenter)
                                {
                                    const bool isRiggedWorldSpaceBounds =
                                        (d.materialFlags & (128u | kFiredodoGpuSkinnedArenaFlag)) != 0u ||
                                        d.riggedAvatarId != 0u;
                                    float wcx = d.localCenter[0];
                                    float wcy = d.localCenter[1];
                                    float wcz = d.localCenter[2];
                                    if (!isRiggedWorldSpaceBounds)
                                    {
                                        wcx = d.worldMatrixCamRel[0] * d.localCenter[0] +
                                              d.worldMatrixCamRel[1] * d.localCenter[1] +
                                              d.worldMatrixCamRel[2] * d.localCenter[2] +
                                              d.worldMatrixCamRel[3] + camOriginArr[0];
                                        wcy = d.worldMatrixCamRel[4] * d.localCenter[0] +
                                              d.worldMatrixCamRel[5] * d.localCenter[1] +
                                              d.worldMatrixCamRel[6] * d.localCenter[2] +
                                              d.worldMatrixCamRel[7] + camOriginArr[1];
                                        wcz = d.worldMatrixCamRel[8] * d.localCenter[0] +
                                              d.worldMatrixCamRel[9] * d.localCenter[1] +
                                              d.worldMatrixCamRel[10] * d.localCenter[2] +
                                              d.worldMatrixCamRel[11] + camOriginArr[2];
                                    }
                                    const float rdx = wcx - sBakeRedirect.refCenterW[0];
                                    const float rdy = wcy - sBakeRedirect.refCenterW[1];
                                    const float rdz = wcz - sBakeRedirect.refCenterW[2];
                                    if (std::isfinite(wcx) && std::isfinite(wcy) && std::isfinite(wcz) &&
                                        (rdx * rdx + rdy * rdy + rdz * rdz) <= (5.0f * 5.0f))
                                    {
                                        const float hx = std::clamp(d.worldHalfExtents[0], 0.05f, 3.5f);
                                        const float hy = std::clamp(d.worldHalfExtents[1], 0.05f, 3.5f);
                                        const float hz = std::clamp(d.worldHalfExtents[2], 0.05f, 4.5f);
                                        sBakeRedirect.minW[0] = std::min(sBakeRedirect.minW[0], wcx - hx);
                                        sBakeRedirect.minW[1] = std::min(sBakeRedirect.minW[1], wcy - hy);
                                        sBakeRedirect.minW[2] = std::min(sBakeRedirect.minW[2], wcz - hz);
                                        sBakeRedirect.maxW[0] = std::max(sBakeRedirect.maxW[0], wcx + hx);
                                        sBakeRedirect.maxW[1] = std::max(sBakeRedirect.maxW[1], wcy + hy);
                                        sBakeRedirect.maxW[2] = std::max(sBakeRedirect.maxW[2], wcz + hz);
                                        const float drawRadXY = std::hypot(rdx, rdy) + std::max(hx, hy);
                                        if (std::isfinite(drawRadXY))
                                        {
                                            sBakeRedirect.maxRadialXY = std::max(sBakeRedirect.maxRadialXY, drawRadXY);
                                        }
                                        sBakeRedirect.anyBounds = true;
                                    }
                                }
                            }
                            return true;
                        };

                        if (publishValid)
                        {
                            for (const auto& [gKey, gi] : sActiveGroupKeys)
                            {
                                auto it = stage.groupUnits.find(gKey);
                                if (it == stage.groupUnits.end())
                                {
                                    if (stagedBlockedExternal) continue;
                                    publishValid = false;
                                    break;
                                }
                                if (!emitStagedUnitForPublish(it->second, groupReplays[gi].info, nullptr))
                                {
                                    if (!arenaSlotShortage && !publishLockContended) stage.groupUnits.erase(it);
                                    publishValid = false;
                                    break;
                                }
                            }
                        }
                        if (publishValid)
                        {
                            for (LLViewerObject* attObj : sCurAttObjs)
                            {
                                const U64 attKey = makeObjKey64(attObj);
                                if (attKey == 0u) continue;
                                auto it = stage.attUnits.find(attKey);
                                if (it == stage.attUnits.end())
                                {
                                    if (stagedBlockedExternal) continue;
                                    publishValid = false;
                                    break;
                                }
                                if (!emitStagedUnitForPublish(it->second, nullptr, attObj))
                                {
                                    if (!arenaSlotShortage && !publishLockContended) stage.attUnits.erase(it);
                                    publishValid = false;
                                    break;
                                }
                            }
                        }
                        if (publishValid)
                        {
                            // Harvest classic system avatar body fresh for the publication frame.
                            const bool rootJointVisible = (avatarp->mRoot && isAvatarJointNodeVisible(avatarp->mRoot));
                            if (rootJointVisible)
                            {
                                const auto& meshLodJoints = D3D12AvatarAppearanceAccessor::getMeshLod(*avatarp);
                                if (!meshLodJoints.empty())
                                {
                                    for (LLAvatarJoint* meshJoint : meshLodJoints)
                                    {
                                        appendAvatarMeshJoint(meshJoint, avatarp, avLocalId, effAvThrottle, dec.distSq);
                                    }
                                }
                                else
                                {
                                    appendAvatarJointTree(
                                        appendAvatarJointTree, avatarp->mRoot, avatarp, avLocalId, effAvThrottle, dec.distSq);
                                }
                            }
                            if (stagedBlockedExternal)
                            {
                                sBakeRedirect.hasUnreadyTextures |= anyUnreadyTex;
                                sBakeRedirect.hasIncompleteBake |= anyIncompleteGeom;
                            }
                            if (!sBakeRedirect.abortedByUploadCap && !sBakeRedirect.abortedByAsyncPending)
                            {
                                submittedStagedJob = true;
                            }
                        }
                        else
                        {
                            impostorBakeDraws.resize(firstBakeDraw);
                            impostorBakeVerts.resize(firstBakeVertex);
                            impostorBakeIndices.resize(firstBakeIndex);
                            mergedPbrRoleUvPairs.resize(firstBakePbrUv);
                            if (allUnitsStaged)
                            {
                                if (arenaSlotShortage || (publishLockContended && invalidatedUnitCount == 0u))
                                {
                                    if (arenaSlotShortage)
                                    {
                                        sBakeRedirect.hasIncompleteBake = true;
                                        noteFirstBakeIncompleteSubReason("publish-skinned-slot");
                                    }
                                    stagedDeferredPublishNextFrame = true;
                                }
                                else
                                {
                                    // Staged slice(s) or texture(s) were evicted; re-stage only the invalidated units.
                                    yieldedColdWork = true;
                                    if (!outfitBlocker) outfitBlocker = "restage-evicted";
                                }
                            }
                            else
                            {
                                sBakeRedirect.hasUnreadyTextures = anyUnreadyTex;
                                sBakeRedirect.hasIncompleteBake = anyIncompleteGeom;
                            }
                        }
                    }
                }
            }
            else
            {
                sBakeRedirect.abortedByUploadCap = anyUploadCap;
                sBakeRedirect.abortedByAsyncPending = anyAsyncPending;
                sBakeRedirect.hasUnreadyTextures = anyUnreadyTex;
                sBakeRedirect.hasIncompleteBake = anyIncompleteGeom;
            }

            // Retain bind slices and keep referenced world texture slots hot across frames while staging,
            // even when another unit on this outfit is briefly waiting on an external face VBO or texture.
            if (!submittedStagedJob && (!stage.groupUnits.empty() || !stage.attUnits.empty()))
            {
                auto& cutStateTouch = nativeCutoverState();
                auto touchStageMap = [&](const std::unordered_map<U64, StagedFirstBakeUnit>& m) {
                    for (const auto& [k, u] : m)
                    {
                        for (const auto& sd : u.draws)
                        {
                            const std::array<U32, 4> texSlots{
                                sd.draw.textureSlot,
                                sd.draw.normalTextureSlot,
                                sd.draw.ormTextureSlot,
                                sd.draw.emissiveTextureSlot};
                            for (std::size_t ti = 0u; ti < texSlots.size(); ++ti)
                            {
                                const U64 key = sd.textureKeys[ti];
                                if (key == 0u) continue;
                                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(texSlots[ti]);
                                if (wi < kDirectNativeWorldTexSlotCount &&
                                    cutStateTouch.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) == key)
                                {
                                    touchWorldTexSlotFrame(texSlots[ti]);
                                    firedodo_d3d12_cutover::noteWorldTexSrvSlotDemand(
                                        cutStateTouch,
                                        texSlots[ti],
                                        firedodo_d3d12_cutover::kWorldTexOwnerBitImpostorBake,
                                        firedodo_d3d12_cutover::kImpostorBakeMaxTexDim);
                                }
                            }
                            if constexpr (kImpostorBindRetentionBytes > 0u)
                            {
                                if ((sd.draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) == 0u) continue;
                                auto itSl = sRiggedSliceCache.find(sd.draw.dxrSliceSourceVbo);
                                if (itSl != sRiggedSliceCache.end() &&
                                    itSl->second.riggedArenaGeneration == sRiggedBindArenaGeneration &&
                                    itSl->second.emittedIndexCount >= 3u)
                                {
                                    itSl->second.lastImpostorBindBakeFrame = frameNum;
                                    itSl->second.impostorBindOwnerUuidLo = dec.uuidLo;
                                    itSl->second.impostorBindOwnerUuidHi = dec.uuidHi;
                                }
                            }
                        }
                    }
                };
                touchStageMap(stage.groupUnits);
                touchStageMap(stage.attUnits);
            }
            stampAllAvatarAttachmentsRendered(avatarp, attachments, dec.attachmentDirtyEpoch);
            prepareOnly = !submittedStagedJob && !stagedBlockedExternal;
            nextPrepNode = stagedCompletedUnits;
        }
        else if (!dec.isSelf && dec.isJellyDoll)
        {
            // Render AOA_JELLYDOLL avatars either into their 2D impostor bake or directly as
            // solid-color 3D silhouettes in the main view when Animated Proxy mode disables 2D bakes.
            stampAllAvatarAttachmentsRendered(avatarp, attachments, dec.attachmentDirtyEpoch);
            if (bakingThisAvatar || !dec.suppress3DInMainView)
            {
                if (avatarp->mRoot)
                {
                    avatarp->mRoot->updateWorldMatrixChildren();
                }
                emitJellyOrFallbackHumanoid(avatarp, avLocalId, 1u, dec.distSq, dec.jellyColor);
            }
            if (!dec.suppress3DInMainView)
            {
                ++frameJelly3DEmits;
            }
        }
        else
        {
            if (bakingThisAvatar && avatarp->mRoot != nullptr)
            {
                avatarp->mRoot->updateWorldMatrixChildren();
            }
            bool suppressBareSystemBody = false;
            // Round 11: Evaluate bare-system-body suppression for BOTH main 3D view AND suppressed
            // impostor bakes so a distant avatar whose mesh attachments are still downloading/unbuilt
            // is NEVER baked as a naked Linden body into a GPU impostor slot.
            if (!yieldedColdWork && !prepareOnly && !dec.isSelf && !dec.isJellyDoll && !avatarp->isControlAvatar() &&
                (!dec.suppress3DInMainView || bakingThisAvatar))
            {
                auto shouldSuppressBareSystemBody = [&]() -> bool {
                    struct BareBodyCleanMemo
                    {
                        U32 verifiedFrame = 0u;
                        U64 attachmentEpoch = 0u;
                    };
                    static thread_local std::unordered_map<U32, BareBodyCleanMemo> sBareBodyCleanMemo;
                    static thread_local U32 sBareBodyCleanSweepFrame = 0u;
                    if (regionChangedOrUnloaded)
                    {
                        sBareBodyCleanMemo.clear();
                    }
                    else if (frameNum != sBareBodyCleanSweepFrame && (frameNum & 255u) == 0u &&
                             sBareBodyCleanMemo.size() > 256u)
                    {
                        sBareBodyCleanSweepFrame = frameNum;
                        std::erase_if(sBareBodyCleanMemo, [&](const auto& kv) {
                            return frameNum < kv.second.verifiedFrame ||
                                   (frameNum - kv.second.verifiedFrame) > 256u;
                        });
                    }
                    const CrowdAvatarImpostorRecord* existRec =
                        sCrowdImpostorTracker.findPtr(dec.uuidLo, dec.uuidHi);
                    const double seenAgeSec =
                        (existRec != nullptr && existRec->firstSeenElapsedSec > 0.0 &&
                         curSceneElapsedSec >= existRec->firstSeenElapsedSec)
                            ? (curSceneElapsedSec - existRec->firstSeenElapsedSec)
                            : 0.0;
                    // Round 48: once seenAgeSec >= 60 s, the bare-body suppression window has
                    // expired unconditionally; return immediately BEFORE walking every attachment
                    // prim and face of every live 3D avatar in the club.
                    if (seenAgeSec >= 60.0)
                    {
                        return false;
                    }
                    const bool canUseCleanMemo = !sBakeRedirect.active && !bakingThisAvatar && avLocalId != 0u;
                    if (canUseCleanMemo)
                    {
                        auto itMemo = sBareBodyCleanMemo.find(avLocalId);
                        if (itMemo != sBareBodyCleanMemo.end() &&
                            itMemo->second.attachmentEpoch == dec.attachmentDirtyEpoch &&
                            frameNum >= itMemo->second.verifiedFrame &&
                            (frameNum - itMemo->second.verifiedFrame) < 15u &&
                            !avatarp->hasPendingAttachedMeshes())
                        {
                            return false;
                        }
                    }
                    const bool hasPendingClubAtts =
                        avatarp->hasPendingAttachedMeshes() || hasUnboundPendingWorldAttachment(*avatarp);
                    auto isDownloadingMeshAtt = [](const LLViewerObject* attObj) noexcept -> bool {
                        if (!attObj || attObj->isDead() || attObj->isHUDAttachment() ||
                            attObj->getPCode() != LL_PCODE_VOLUME)
                        {
                            return false;
                        }
                        const LLDrawable* attDrw = attObj->mDrawable.get();
                        if (attDrw != nullptr && !attDrw->isDead() && attDrw->isState(LLDrawable::FORCE_INVISIBLE))
                        {
                            return false;
                        }
                        const LLVOVolume* vov = fastAsVolume(const_cast<LLViewerObject*>(attObj));
                        if (vov == nullptr || !vov->isMesh())
                        {
                            return false;
                        }
                        if (vov->getVolume() == nullptr || !vov->getVolume()->isMeshAssetLoaded())
                        {
                            return true;
                        }
                        const S32 drawableFaces = attDrw && !attDrw->isDead() ? attDrw->getNumFaces() : 0;
                        for (S32 i = 0; i < drawableFaces; ++i)
                        {
                            LLFace* f = attDrw->getFace(i);
                            if (f != nullptr && f->hasGeometry() &&
                                f->getVertexBuffer() != nullptr && f->getGeomCount() >= 3u)
                            {
                                return false;
                            }
                        }
                        for (S32 i = 0; i < vov->getVolume()->getNumVolumeFaces(); ++i)
                        {
                            if (expectsAttachmentFace(*vov, i < drawableFaces ? attDrw->getFace(i) : nullptr, i)) return true;
                        }
                        return false;
                    };
                    bool anyMeshAttDownloading = false;
                    static thread_local std::vector<const LLViewerObject*> sReadyAttStack;
                    for (const auto* attPt : frameAttachmentPoints.subspan(attachments.firstPoint, attachments.pointCount))
                    {
                        for (const LLPointer<LLViewerObject>& attRoot : attPt->mAttachedObjects)
                        {
                            if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment()) continue;
                            if constexpr (kCacheAttachmentOwnerHierarchy)
                            {
                                if (attRoot->getChildren().empty())
                                {
                                    if (isDownloadingMeshAtt(attRoot.get()))
                                    {
                                        anyMeshAttDownloading = true;
                                        break;
                                    }
                                    continue;
                                }
                                auto foundBr = sAttachmentBranches.find(attRoot.get());
                                if (foundBr != sAttachmentBranches.end() && foundBr->second.rootId == attRoot->getID())
                                {
                                    const auto& brNodes = foundBr->second.nodes;
                                    for (std::size_t ni = 0u; ni < brNodes.size();)
                                    {
                                        const LLViewerObject* brObj = brNodes[ni].object;
                                        if (!brObj || brObj->isDead() || brObj->isHUDAttachment())
                                        {
                                            ni = brNodes[ni].end;
                                            continue;
                                        }
                                        if (isDownloadingMeshAtt(brObj))
                                        {
                                            anyMeshAttDownloading = true;
                                            break;
                                        }
                                        ++ni;
                                    }
                                    if (anyMeshAttDownloading) break;
                                    continue;
                                }
                            }
                            sReadyAttStack.clear();
                            sReadyAttStack.push_back(attRoot.get());
                            while (!sReadyAttStack.empty())
                            {
                                const LLViewerObject* curObj = sReadyAttStack.back();
                                sReadyAttStack.pop_back();
                                if (isDownloadingMeshAtt(curObj))
                                {
                                    anyMeshAttDownloading = true;
                                    break;
                                }
                                for (const LLPointer<LLViewerObject>& ch : curObj->getChildren())
                                {
                                    if (ch.notNull() && !ch->isDead() && !ch->isHUDAttachment())
                                    {
                                        sReadyAttStack.push_back(ch.get());
                                    }
                                }
                            }
                            if (anyMeshAttDownloading) break;
                        }
                        if (anyMeshAttDownloading) break;
                    }
                    // Round 11: If the avatar actually wears mesh attachments that are STILL
                    // downloading or missing face VBOs, keep the bare classic system body suppressed
                    // up to 60s (even past the 12s hasPendingAttachedMeshes() timeout and even if 1
                    // small accessory slice like a ring/eyelash already cached in RiggedBindArena).
                    if (anyMeshAttDownloading && seenAgeSec < 60.0)
                    {
                        return true;
                    }
                    // Round 10: Keep bare system body suppressed past the 10-11.8s progressive club
                    // decloud timer (up to 20s) while mesh attachments are still pending/downloading.
                    if ((seenAgeSec >= 8.0 && !hasPendingClubAtts) || seenAgeSec >= 20.0)
                    {
                        if (canUseCleanMemo && !anyMeshAttDownloading && !hasPendingClubAtts)
                        {
                            sBareBodyCleanMemo[avLocalId] = BareBodyCleanMemo{frameNum, dec.attachmentDirtyEpoch};
                        }
                        return false;
                    }
                    if (avLocalId != 0u)
                    {
                        auto itOwnSlices = sRiggedOwnerSliceKeys.find(avLocalId);
                        if (itOwnSlices != sRiggedOwnerSliceKeys.end())
                        {
                            for (const std::uint64_t sKey : itOwnSlices->second)
                            {
                                auto itSl = sRiggedSliceCache.find(sKey);
                                if (itSl != sRiggedSliceCache.end() &&
                                    !itSl->second.isClassicPolyMesh &&
                                    itSl->second.riggedArenaGeneration == sRiggedBindArenaGeneration &&
                                    itSl->second.emittedIndexCount >= 3u)
                                {
                                    if (canUseCleanMemo && !anyMeshAttDownloading && !hasPendingClubAtts)
                                    {
                                        sBareBodyCleanMemo[avLocalId] = BareBodyCleanMemo{frameNum, dec.attachmentDirtyEpoch};
                                    }
                                    return false;
                                }
                            }
                        }
                    }
                    if (avatarp->hasPendingAttachedMeshes())
                    {
                        return true;
                    }
                    if (canUseCleanMemo && !anyMeshAttDownloading && !hasPendingClubAtts)
                    {
                        sBareBodyCleanMemo[avLocalId] = BareBodyCleanMemo{frameNum, dec.attachmentDirtyEpoch};
                    }
                    return false;
                };
                suppressBareSystemBody = shouldSuppressBareSystemBody();
                if (bakingThisAvatar && suppressBareSystemBody && !directAngleRebakeHarvest)
                {
                    outfitBlocker = "body-awaits-outfit";
                    sBakeRedirect.abortedByAsyncPending = true;
                }
                else if (bakingThisAvatar && !dec.hasActiveCompleteImpostor)
                {
                    // Round 22: the direct (unstaged) first bake of a late arrival must not capture
                    // a bare body before the attachment list or the attachments themselves arrive.
                    const CrowdAvatarImpostorRecord* seenRec = sCrowdImpostorTracker.findPtr(dec.uuidLo, dec.uuidHi);
                    if (seenRec != nullptr &&
                        firstBakeAttachmentDataUnsettled(*avatarp, seenRec->firstSeenElapsedSec, curSceneElapsedSec))
                    {
                        outfitBlocker = "attachment-list-pending";
                        sBakeRedirect.abortedByAsyncPending = true;
                    }
                }
            }
            const bool rootJointVisible = (avatarp->mRoot && isAvatarJointNodeVisible(avatarp->mRoot));
            const bool bakeAbortedEarly =
                sBakeRedirect.active && sBakeRedirect.suppressMainScene &&
                (sBakeRedirect.abortedByUploadCap || sBakeRedirect.abortedByAsyncPending);
            const bool emitAvatarBodyThisFrame =
                !yieldedColdWork && !prepareOnly && rootJointVisible &&
                !bakeAbortedEarly &&
                (dec.isSelf || !suppressBareSystemBody);

            if (emitAvatarBodyThisFrame)
            {
                const auto tBody = profileMainAvatar ? ClubClock::now() : ClubClock::time_point{};
                const auto bodyDrawBegin = profileMainAvatar ? mergedDraws.size() : 0u;
                // Round 33: the parts of bodyTime are measured on the same avatars.
                bodyStageProfile = profileMainAvatar ? &clubAvatarLoop : nullptr;
                const auto& meshLodJoints = D3D12AvatarAppearanceAccessor::getMeshLod(*avatarp);
                if (!meshLodJoints.empty())
                {
                    for (LLAvatarJoint* meshJoint : meshLodJoints)
                    {
                        appendAvatarMeshJoint(
                            meshJoint, avatarp, avLocalId, effAvThrottle, dec.distSq);
                    }
                }
                else
                {
                    appendAvatarJointTree(
                        appendAvatarJointTree, avatarp->mRoot, avatarp, avLocalId, effAvThrottle, dec.distSq);
                }
                bodyStageProfile = nullptr; // Round 33: the bodyTime window ends here
                if (profileMainAvatar)
                {
                    clubAvatarLoop.bodyTime += ClubClock::now() - tBody;
                    clubAvatarLoop.bodyDraws += mergedDraws.size() - bodyDrawBegin;
                }
            }

            if (sBakeRedirect.active)
            {
                if (hasUnboundPendingWorldAttachment(*avatarp)) outfitBlocker = "pending-world-object";
                else if (missingAnnouncedWorldAttachment(*avatarp) &&
                         !announcedAttachmentWaitExpired(*avatarp, dec, frameNum, curSceneElapsedSec))
                    outfitBlocker = "announced-world-object";
                if (outfitBlocker) sBakeRedirect.hasIncompleteBake = true;
            }
            // Round 50/147: when Step 2bAv rigged maps already verified every single attachment prim of this
            // avatar (primSummaryComplete + live FORCE_INVISIBLE / zero-geom / single-VBO range coverage),
            // skip the entire attachment walk (collectAvatarAttachmentWalkOrder + warm prefetch + traversal).
            // Also applies to non-mouselook own avatar (zero first-person hidden attachment points).
            const bool skipFullyMarkedAttachmentWalk =
                dec.allAttachmentsMarkedRendered &&
                !sBakeRedirect.active &&
                !bakingThisAvatar &&
                !(dec.isSelf && selfInMouselookMainView) &&
                !showDebugAlpha &&
                tracedPbrFace == nullptr;
            if (!skipFullyMarkedAttachmentWalk)
            {
            const auto tAttachmentHarvest = profileMainAvatar ? ClubClock::now() : ClubClock::time_point{};
            // Round 30: the parts of attachmentTime are measured on the same avatars.
            attStageProfile = profileMainAvatar ? &clubAvatarLoop : nullptr;
            const double texWallBeforeAttachments = profileMainAvatar ? texResolverPtr->frameTexResolveWallMs : 0.0;
            auto harvestAvatarAttachmentDirect = [&](LLViewerObject* attObj) {
                if (!attObj || attObj->isDead() || attObj->isHUDAttachment()) return;
                const U32 attLocalId = static_cast<U32>(attObj->getLocalID());
                if (attLocalId == 0u) return;
                LLDrawable* attDrw = attObj->mDrawable.get();
                const bool savedAttHideInMainView = activeHarvestHideInMainCameraView;
                struct ScopedAttHideInMainViewReset
                {
                    bool& flag;
                    bool prev;
                    ~ScopedAttHideInMainViewReset() noexcept { flag = prev; }
                } scopedAttHideReset{activeHarvestHideInMainCameraView, savedAttHideInMainView};
                if (dec.isSelf && selfInMouselookMainView && !sBakeRedirect.active)
                {
                    const LLSpatialBridge* attBr =
                        (attDrw != nullptr && !attDrw->isDead()) ? attDrw->getSpatialBridge() : nullptr;
                    if ((attBr != nullptr && attBr->mDrawableType == 0) ||
                        sSelfHiddenMouselookObjIds.contains(attLocalId))
                    {
                        if (!retainMouselookHiddenSelfDraws)
                        {
                            const std::uint64_t hk = makeObjKey64(attObj);
                            if (hk != 0u) markObjKey64Rendered(hk);
                            return;
                        }
                        activeHarvestHideInMainCameraView = true;
                    }
                }
                if (sBakeRedirect.active && sBakeRedirect.suppressMainScene &&
                    (sBakeRedirect.abortedByUploadCap || sBakeRedirect.abortedByAsyncPending))
                {
                    if (attObj->getPCode() != LL_PCODE_VOLUME || !attDrw || attDrw->isDead())
                    {
                        return;
                    }
                    const LLVOVolume* abortVov = static_cast<const LLVOVolume*>(attObj);
                    if (!abortVov->isRiggedMesh() && !attDrw->isState(LLDrawable::RIGGED))
                    {
                        return;
                    }
                }
                if (sBakeRedirect.active && attObj->getPCode() == LL_PCODE_VOLUME)
                {
                    LLVOVolume* attVov = static_cast<LLVOVolume*>(attObj);
                    if (attVov->mGLTFAsset) return;
                    const bool attForceInvisible =
                        attDrw != nullptr && !attDrw->isDead() && attDrw->isState(LLDrawable::FORCE_INVISIBLE);
                    if (!attForceInvisible)
                    {
                        const LLVolume* volume = attVov->getVolume();
                        if (attVov->isMesh() && volume && volume->isMeshAssetLoaded() &&
                            !attVov->getSkinInfo() && !attVov->isSkinInfoUnavaliable())
                        {
                            if (!outfitBlocker)
                            {
                                blockerObject = attObj->getLocalID();
                                blockerFace = -1;
                                blockerDrawableFaces = attDrw && !attDrw->isDead() ? attDrw->getNumFaces() : 0;
                                blockerAuthoredFaces = std::min<S32>(volume->getNumVolumeFaces(), attVov->getNumTEs());
                                outfitBlocker = "skin-info";
                            }
                            sBakeRedirect.hasIncompleteBake = true;
                            return;
                        }
                        bool attHasReadyFaceVb = false;
                        bool attLoadedMeshWithoutVb = false;
                        const S32 drawableFaces = attDrw && !attDrw->isDead() ? attDrw->getNumFaces() : 0;
                        const S32 authoredFaces = volume ? std::min<S32>(volume->getNumVolumeFaces(), attVov->getNumTEs()) : 0;
                        for (S32 fi = 0; fi < std::max(drawableFaces, authoredFaces); ++fi)
                        {
                            LLFace* f = fi < drawableFaces ? attDrw->getFace(fi) : nullptr;
                            if (f && f->getVertexBuffer() && f->getGeomCount() >= 3u && f->getIndicesCount() >= 3u)
                            {
                                attHasReadyFaceVb = true;
                            }
                            else if (expectsAttachmentFace(*attVov, f, fi))
                            {
                                if (!outfitBlocker)
                                {
                                    blockerObject = attObj->getLocalID();
                                    blockerFace = fi;
                                    blockerDrawableFaces = drawableFaces;
                                    blockerAuthoredFaces = authoredFaces;
                                }
                                bool repairRequested = false;
                                if (!dec.hasActiveCompleteImpostor &&
                                    !dec.isJellyDoll && !dec.isInvisible && !dec.culledOffFrustum &&
                                    (!attVov->isMesh() || (volume && volume->isMeshAssetLoaded())))
                                {
                                    repairRequested = requestColdOutfitFaceRebuild(*attVov, frameNum);
                                }
                                if (!dec.hasActiveCompleteImpostor && !dec.isJellyDoll)
                                {
                                    noteFirstBakeFaceVboBlocked(dec.avLocalId, *attVov, attDrw, f, fi, drawableFaces,
                                                                authoredFaces, repairRequested, frameNum);
                                }
                                attLoadedMeshWithoutVb = true;
                                break;
                            }
                        }
                        if (!attLoadedMeshWithoutVb && attHasReadyFaceVb)
                        {
                            noteFirstBakeFaceVboReady(static_cast<U32>(attObj->getLocalID()), frameNum);
                        }
                        const bool attGeomRebuildWithoutVb =
                            !volume &&
                            attDrw != nullptr &&
                            !attDrw->isDead() &&
                            !attHasReadyFaceVb &&
                            attDrw->isState(LLDrawable::REBUILD_VOLUME | LLDrawable::REBUILD_GEOMETRY);
                        if ((attVov->isMesh() && (!volume || !volume->isMeshAssetLoaded())) ||
                            (!volume && drawableFaces == 0) ||
                            attGeomRebuildWithoutVb || attLoadedMeshWithoutVb)
                        {
                            if (!outfitBlocker) outfitBlocker = attLoadedMeshWithoutVb ? "face-vbo" : "mesh-asset";
                            sBakeRedirect.hasIncompleteBake = true;
                        }
                    }
                }
                if (!attDrw || attDrw->isDead() || attDrw->isState(LLDrawable::FORCE_INVISIBLE))
                {
                    return;
                }
                const std::uint64_t attObjKey64 = makeObjKey64(attObj);
                if (!sBakeRedirect.active && isObjKey64Rendered(attObjKey64)) return;
                if (!sBakeRedirect.active && !showDebugAlpha && tracedPbrFace == nullptr)
                {
                    const auto& faceVec = attDrw->getFaces();
                    if (!faceVec.empty())
                    {
                        bool allFacesDone = true;
                        for (S32 fi = 0; fi < static_cast<S32>(faceVec.size()); ++fi)
                        {
                            LLFace* f = faceVec[static_cast<std::size_t>(fi)];
                            if (!f || !f->hasGeometry()) continue;
                            const U32 fPool = f->getPoolType();
                            if (fPool == LLDrawPool::POOL_ALPHA_PRE_WATER ||
                                fPool == LLDrawPool::POOL_WATER ||
                                fPool == LLDrawPool::POOL_WL_SKY)
                            {
                                continue;
                            }
                            LLVertexBuffer* fVb = f->getVertexBuffer();
                            const U32 fVCount = f->getGeomCount();
                            if (fVb && fVCount >= 3u &&
                                isVbRangeRendered(fVb, f->getGeomStart(), f->getGeomStart() + fVCount - 1u))
                            {
                                continue;
                            }
                            if (isFaceIntentionallyHidden(attObj, f, fi))
                            {
                                continue;
                            }
                            if (!fVb || fVCount < 3u || f->getIndicesCount() < 3u)
                            {
                                continue;
                            }
                            allFacesDone = false;
                            break;
                        }
                        if (allFacesDone)
                        {
                            markObjKey64Rendered(attObjKey64);
                            return;
                        }
                    }
                }
                const bool hasCachedRiggedReplay =
                    !sBakeRedirect.active &&
                    !showDebugAlpha &&
                    tracedPbrFace == nullptr &&
                    attObj->getPCode() == LL_PCODE_VOLUME &&
                    attObjKey64 != 0u &&
                    !sCachedRiggedObjectFaces.empty();
                (void)hasCachedRiggedReplay;
                Step2aCpuScope attHarvestScope(attStageProfile ? &attStageProfile->attHarvestMs : nullptr);
                if (attStageProfile) ++attStageProfile->attPrims;
                harvestUnrenderedDrawableFaces(attObj, avatarp, dec.distSq);
            };
            static thread_local std::vector<LLViewerObject*> sDirectAttStack;
            constexpr U32 kSuppressedBakeDeferredSliceCap = 16u;
            const U32 effectiveDeferredSliceCap = directAngleRebakeHarvest ? 64u : kSuppressedBakeDeferredSliceCap;
            U32 bakeVisitedAttachments = useStagedFirstBake ? groupCount : 0u;
            bool abortedSuppressedBakeTraversal = yieldedColdWork;
            // Round 35: the walk warms the prims ahead of it (see prefetchAvatarAttachmentWalk).
            std::size_t warmWalkPos = 0u;
            std::size_t warmEnd = 0u;
            bool warmAhead = false;
            auto harvestNextAttachment = [&](LLViewerObject* obj) {
                if (warmAhead)
                {
                    // Round 35: reads only. Warms the next chunk when the walk is half way through the
                    // warmed prims.
                    ++warmWalkPos;
                    if (warmWalkPos + kWarmChunkPrims / 2u >= warmEnd && warmEnd < sWarmWalkOrder.size())
                    {
                        const std::size_t next = std::min(sWarmWalkOrder.size(), warmEnd + kWarmChunkPrims);
                        prefetchAvatarAttachmentWalk(warmEnd, next);
                        warmEnd = next;
                    }
                }
                if (!bakingThisAvatar || !sBakeRedirect.suppressMainScene)
                {
                    harvestAvatarAttachmentDirect(obj);
                    return true;
                }
                const U32 node = bakeVisitedAttachments++;
                if (node < prepStart) return true;
                const bool uploadBlocked = sBakeRedirect.abortedByUploadCap &&
                    frameDeferredBakeSlices >= effectiveDeferredSliceCap;
                // R18 tested the clock before the first attachment and then
                // retried from zero. Always prepare one indivisible object. The
                // final, coherent gather gets one larger, still bounded turn.
                const bool checkTime = prepWorked != 0u && (useStagedFirstBake || (prepWorked & 7u) == 0u);
                const bool timeExpired = checkTime && firstBakeTimeExpired();
                if (uploadBlocked || timeExpired)
                {
                    if (timeExpired && !outfitBlocker) outfitBlocker = "cpu-time-slice";
                    abortedSuppressedBakeTraversal = true;
                    yieldedColdWork = useStagedFirstBake;
                    sBakeRedirect.hasIncompleteBake = true;
                    if (!useStagedFirstBake) sBakeRedirect.abortedByAsyncPending = true;
                    return false;
                }
                harvestAvatarAttachmentDirect(obj);
                ++prepWorked;
                nextPrepNode = node + 1u;
                return true;
            };
            // Paket D1 (R50/R147 CPU follow-up): when ownerAvatarPrimSummaryComplete[di] is set for a
            // live-3D avatar (including non-mouselook self), even if 1-2 prims remained unrendered after
            // Step 2bAv (so allAttachmentsMarkedRendered was false), scan the flat contiguous summary list
            // and harvest only the unrendered prims without running collectAvatarAttachmentWalkOrder,
            // prefetchAvatarAttachmentWalk, or the attachment-point/branch tree walk.
            bool handledByPartialSummaryWalk = false;
            if (!sBakeRedirect.active && !bakingThisAvatar && !(dec.isSelf && selfInMouselookMainView) &&
                !showDebugAlpha &&
                tracedPbrFace == nullptr &&
                di < crowdTls.ownerAvatarPrimSummaryComplete.size() &&
                crowdTls.ownerAvatarPrimSummaryComplete[di] != 0u &&
                di < crowdTls.ownerAvatarPrimVbSummaries.size())
            {
                const auto& summaries = crowdTls.ownerAvatarPrimVbSummaries[di];
                if (!summaries.empty())
                {
                    static thread_local std::vector<LLViewerObject*> sPartialSummaryPendingObjs;
                    sPartialSummaryPendingObjs.clear();
                    bool summaryLiveAndValid = true;
                    for (const auto& ps : summaries)
                    {
                        if (ps.objKey64 != 0u && isObjKey64Rendered(ps.objKey64))
                        {
                            continue;
                        }
                        if (ps.obj == nullptr || ps.obj->isDead() || ps.obj->isHUDAttachment() ||
                            ps.drawable == nullptr || ps.obj->mDrawable.get() != ps.drawable ||
                            ps.drawable->isDead())
                        {
                            summaryLiveAndValid = false;
                            break;
                        }
                        if (ps.drawable->isState(LLDrawable::FORCE_INVISIBLE))
                        {
                            continue;
                        }
                        sPartialSummaryPendingObjs.push_back(ps.obj);
                    }
                    if (summaryLiveAndValid)
                    {
                        for (LLViewerObject* pendingObj : sPartialSummaryPendingObjs)
                        {
                            harvestAvatarAttachmentDirect(pendingObj);
                        }
                        handledByPartialSummaryWalk = true;
                        firedodo_d3d12_arena_indirection::noteAttachmentPartialWalkSkip();
                    }
                }
            }
            if (!handledByPartialSummaryWalk)
            {
            if (!sBakeRedirect.active && !abortedSuppressedBakeTraversal && !showDebugAlpha && tracedPbrFace == nullptr)
            {
                // Round 32: reads only. Round 35: in walk order, the first chunk before the walk.
                collectAvatarAttachmentWalkOrder(attachments, dec.isSelf && selfInMouselookMainView && !retainMouselookHiddenSelfDraws);
                warmEnd = std::min(sWarmWalkOrder.size(), kWarmChunkPrims);
                prefetchAvatarAttachmentWalk(0u, warmEnd);
                warmAhead = warmEnd < sWarmWalkOrder.size();
            }
            for (const auto* attPt : frameAttachmentPoints.subspan(attachments.firstPoint, attachments.pointCount))
            {
                if (abortedSuppressedBakeTraversal)
                {
                    break;
                }
                const bool isSelfFirstPersonHiddenPt =
                    dec.isSelf && selfInMouselookMainView && !sBakeRedirect.active && !attPt->getVisibleInFirstPerson();
                if (isSelfFirstPersonHiddenPt && !retainMouselookHiddenSelfDraws)
                {
                    for (const LLPointer<LLViewerObject>& attRoot : attPt->mAttachedObjects)
                    {
                        if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment()) continue;
                        sDirectAttStack.clear();
                        sDirectAttStack.push_back(attRoot.get());
                        while (!sDirectAttStack.empty())
                        {
                            LLViewerObject* curObj = sDirectAttStack.back();
                            sDirectAttStack.pop_back();
                            if (!curObj || curObj->isDead() || curObj->isHUDAttachment()) continue;
                            const std::uint64_t hk = makeObjKey64(curObj);
                            if (hk != 0u) markObjKey64Rendered(hk);
                            for (const LLPointer<LLViewerObject>& childObj : curObj->getChildren())
                            {
                                if (childObj.notNull() && !childObj->isDead() && !childObj->isHUDAttachment())
                                {
                                    sDirectAttStack.push_back(childObj.get());
                                }
                            }
                        }
                    }
                    continue;
                }
                const bool savedAttPtHideInMainView = activeHarvestHideInMainCameraView;
                struct ScopedAttPtHideInMainViewReset
                {
                    bool& flag;
                    bool prev;
                    ~ScopedAttPtHideInMainViewReset() noexcept { flag = prev; }
                } scopedAttPtHideReset{activeHarvestHideInMainCameraView, savedAttPtHideInMainView};
                if (isSelfFirstPersonHiddenPt)
                {
                    activeHarvestHideInMainCameraView = true;
                }
                for (const LLPointer<LLViewerObject>& attRoot : attPt->mAttachedObjects)
                {
                    if (abortedSuppressedBakeTraversal)
                    {
                        break;
                    }
                    if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment()) continue;
                    if constexpr (kCacheAttachmentOwnerHierarchy)
                    {
                        if (attRoot->getChildren().empty())
                        {
                            if (!harvestNextAttachment(attRoot.get()))
                            {
                                break;
                            }
                            continue;
                        }
                        auto foundBr = sAttachmentBranches.find(attRoot.get());
                        if (foundBr != sAttachmentBranches.end() && foundBr->second.rootId == attRoot->getID())
                        {
                            const auto& brNodes = foundBr->second.nodes;
                            for (std::size_t ni = 0u; ni < brNodes.size();)
                            {
                                LLViewerObject* brObj = brNodes[ni].object;
                                if (brObj->isDead() || brObj->isHUDAttachment())
                                {
                                    ni = brNodes[ni].end;
                                    continue;
                                }
                                if (!harvestNextAttachment(brObj))
                                {
                                    break;
                                }
                                ++ni;
                            }
                            if (abortedSuppressedBakeTraversal)
                            {
                                break;
                            }
                            continue;
                        }
                    }
                    sDirectAttStack.clear();
                    sDirectAttStack.push_back(attRoot.get());
                    while (!sDirectAttStack.empty())
                    {
                        LLViewerObject* curObj = sDirectAttStack.back();
                        sDirectAttStack.pop_back();
                        if (!harvestNextAttachment(curObj)) break;
                        for (const LLPointer<LLViewerObject>& childObj : curObj->getChildren())
                        {
                            if (childObj.notNull() && !childObj->isDead() && !childObj->isHUDAttachment())
                            {
                                sDirectAttStack.push_back(childObj.get());
                            }
                        }
                    }
                    if (abortedSuppressedBakeTraversal)
                    {
                        break;
                    }
                }
            }
            if (abortedSuppressedBakeTraversal)
            {
                stampAllAvatarAttachmentsRendered(avatarp, attachments, dec.attachmentDirtyEpoch);
            }
            }
            attStageProfile = nullptr; // Round 30: the attachmentTime window ends here
            if (profileMainAvatar)
            {
                clubAvatarLoop.attachmentTime += ClubClock::now() - tAttachmentHarvest;
                clubAvatarLoop.attachmentRoots += attachments.rootCount;
                clubAvatarLoop.attTexMs += texResolverPtr->frameTexResolveWallMs - texWallBeforeAttachments;
            }
            }
            const bool deferredAsyncThisFrame =
                asyncRiggedPackAllowedForRemote && !dec.suppress3DInMainView && !dec.isSelf && !dec.isJellyDoll &&
                avLocalId != 0u &&
                firedodo_rigged_async_pack::RiggedAsyncPacker::instance().wasAvatarDeferredThisFrame(avLocalId, frameNum);
            const bool deferredAsyncTransition =
                deferredAsyncThisFrame &&
                firedodo_rigged_async_pack::RiggedAsyncPacker::instance().isInImpostorTransition(
                    avLocalId, sRiggedBindArenaGeneration);
            // Round 141: Hard zero-blink post-harvest Animated Proxy fallback!
            // If a remote 3D avatar with a ready Animated Proxy either had its 3D draws deferred
            // for lockstep compaction (without a complete previous 3D mesh) OR emitted literally 0
            // 3D draws this frame (e.g. gen-wait, unbuilt VBOs, source-lod, upload-cap, frustum entry),
            // emit its live Animated Proxy on this exact frame so it NEVER flashes invisible (3d -> none)!
            // Fynd 8 safety invariant: if a crossfade proxy was emitted this frame while 3D produced
            // zero live draws (or was deferred into async packing), promote the already-emitted proxy
            // draws back to 100% solid and hold crossfade at 0 so the avatar never fades into nothing.
            const U32 actual3DDrawsEmitted =
                (dec.emitted3DDrawCount >= crossfadeProxyEmittedCount)
                    ? (dec.emitted3DDrawCount - crossfadeProxyEmittedCount)
                    : 0u;
            if (dec.proxyCrossfadeActive && crossfadeProxyEmittedThisAvatar &&
                (actual3DDrawsEmitted == 0u || deferredAsyncThisFrame))
            {
                for (std::size_t pd = crossfadeProxyDrawStart;
                     pd < crossfadeProxyDrawEnd && pd < mergedDraws.size();
                     ++pd)
                {
                    mergedDraws[pd].ditherCoverage255 = 255u;
                    mergedDraws[pd].invertBayerDither = 0u;
                }
                for (std::size_t pm = crossfadeProxyMatStart;
                     pm < crossfadeProxyMatEnd && pm < proxyMaterialDraws.size();
                     ++pm)
                {
                    proxyMaterialDraws[pm].ditherCoverage255 = 255u;
                    proxyMaterialDraws[pm].invertBayerDither = 0u;
                }
                dec.proxyCrossfadeActive = false;
                dec.useAnimatedProxy = true;
                dec.ditherCoverage3D = 0u;
                dec.ditherCoverageImpostor = 0u;
                resetAvatarProxyCrossfadeState(dec.uuidLo, dec.uuidHi, 0u);
            }
            const bool zeroDrawOrDeferredProxyFallback =
                !dec.isSelf && !dec.isJellyDoll && !dec.isInvisible && !dec.isCloudUnready &&
                !dec.suppress3DInMainView && !dec.useAnimatedProxy && !dec.emitImpostorBillboard &&
                !bakingThisAvatar && dec.hasReadyAnimatedProxy && avLocalId != 0u &&
                (actual3DDrawsEmitted == 0u ||
                 (deferredAsyncThisFrame && !hasPreviousMainAvatarMesh(dec, frameNum)));
            if (zeroDrawOrDeferredProxyFallback)
            {
                const std::uint16_t savedActiveHarvestDecIdx = activeHarvestAvatarDecIdx;
                activeHarvestAvatarDecIdx = 0u;
                dec.proxyCrossfadeActive = false;
                dec.ditherCoverage3D = 0u;
                dec.ditherCoverageImpostor = 0u;
                resetAvatarProxyCrossfadeState(dec.uuidLo, dec.uuidHi, 0u);
                dec.useAnimatedProxy = true;
                const auto tProxyFbCall = sample2bAvClock ? ClubClock::now() : ClubClock::time_point{};
                const bool proxyFallbackEmitted = tryHarvestOrScheduleAnimatedAvatarProxy(
                    dec, attachments, proxyCapturesThisFrame, frameProxyDraws, frameProxyVerts, frameProxyTris);
                if (sample2bAvClock)
                {
                    clubAvatarLoop.proxyMs += std::chrono::duration<double, std::milli>(ClubClock::now() - tProxyFbCall).count();
                }
                activeHarvestAvatarDecIdx = savedActiveHarvestDecIdx;
                if (proxyFallbackEmitted)
                {
                    noteAvatarRepresentationReason(
                        static_cast<U32>(di),
                        frameNum,
                        deferredAsyncThisFrame ? "rig-pack-pending" : "proxy-zero-draw-fallback");
                }
                else
                {
                    dec.useAnimatedProxy = false;
                }
            }
            if (deferredAsyncTransition && !dec.useAnimatedProxy)
            {
                if (!dec.emitImpostorBillboard && dec.hasValidGpuImpostor && !hasPreviousMainAvatarMesh(dec, frameNum))
                {
                    CrowdAvatarImpostorRecord& impRec = sCrowdImpostorTracker.findOrCreate(dec.uuidLo, dec.uuidHi);
                    if (impRec.activeSlot < kFiredodoAvatarImpostorMaxSlots &&
                        impRec.activeEpoch != 0u &&
                        firedodoQueryD3D12AvatarImpostorSlotValid(impRec.activeSlot, impRec.activeEpoch))
                    {
                        FiredodoAvatarImpostorBillboardItem bb{};
                        bb.atlasSlot = impRec.activeSlot;
                        bb.bakeEpoch = impRec.activeEpoch;
                        bb.centerWorld[0] = dec.renderCenterWorld[0];
                        bb.centerWorld[1] = dec.renderCenterWorld[1];
                        bb.centerWorld[2] = dec.renderCenterWorld[2];
                        bb.prevCenterWorld[0] = dec.prevCenterWorld[0];
                        bb.prevCenterWorld[1] = dec.prevCenterWorld[1];
                        bb.prevCenterWorld[2] = dec.prevCenterWorld[2];
                        bb.halfWidth = dec.halfWidth;
                        bb.halfHeight = dec.halfHeight;
                        bb.avatarYawRad = dec.currYawRad;
                        bb.tintRGBA[0] = 1.0f;
                        bb.tintRGBA[1] = 1.0f;
                        bb.tintRGBA[2] = 1.0f;
                        bb.tintRGBA[3] = 1.0f;
                        bb.ditherCoverage255 = 255u;
                        bb.invertBayerDither = 0u;
                        bb.flags = (dec.distMeters <= 80.0f) ? kFiredodoImpostorFlagCastsShadow : 0u;
                        noteAvatarRepresentationReason(static_cast<U32>(di), frameNum, "rig-pack-pending");
                        dec.emitImpostorBillboard = true;
                        dec.impostorAtlasSlot = impRec.activeSlot;
                        dec.impostorAtlasEpoch = impRec.activeEpoch;
                        impostorBillboards.push_back(bb);
                        ++frameNormalImpostors;
                    }
                }
            }
            if (zeroDrawOrDeferredProxyFallback && !dec.useAnimatedProxy && !gHeadlessClient)
            {
                static thread_local U32 sLastProxyFallbackMissLogFrame = 0u;
                if (sLastProxyFallbackMissLogFrame == 0u || frameNum < sLastProxyFallbackMissLogFrame ||
                    (frameNum - sLastProxyFallbackMissLogFrame) >= 60u)
                {
                    sLastProxyFallbackMissLogFrame = frameNum;
                    LL_WARNS("Firedodo") << "[D3D12ProxyFallbackMiss] frame=" << frameNum
                        << " av=" << avLocalId << " distM=" << dec.distMeters
                        << " emitted3D=" << dec.emitted3DDrawCount
                        << " deferred=" << (deferredAsyncThisFrame ? 1 : 0)
                        << " uploadVerts=" << sFrameRiggedBindUploadVerts
                        << " bindVerts=" << sRiggedBindArenaTotalVerts
                        << " skinVerts=" << sSkinnedOutputArenaTotalVerts << LL_ENDL;
                }
            }
        }

        if (bakingThisAvatar)
        {
            if (useStagedFirstBake)
            {
                const bool keepStaging = yieldedColdWork || (!stagedBlockedExternal &&
                    (sBakeRedirect.abortedByUploadCap || sBakeRedirect.abortedByAsyncPending));
                const bool readyNext = stagedDeferredPublishNextFrame;
                const char* phaseName = readyNext ? "stage-ready" :
                    stagedBlockedExternal ? "blocked" :
                    keepStaging ? "stage" : "publish";
                saveFirstBakeWork(dec, frameNum, prepStart, keepStaging ? nextPrepNode : 0u,
                                  keepStaging, readyNext, phaseName, prepWorked);
            }
            const bool bakeAbortedThisFrame =
                prepareOnly || yieldedColdWork || stagedDeferredPublishNextFrame ||
                sBakeRedirect.abortedByUploadCap || sBakeRedirect.abortedByAsyncPending;
            if (bakeAbortedThisFrame)
            {
                // These streams belong only to bake draws. Bind uploads and
                // skin work remain resident; unused per-frame payload does not.
                impostorBakeDraws.resize(firstBakeDraw);
                impostorBakeVerts.resize(firstBakeVertex);
                impostorBakeIndices.resize(firstBakeIndex);
            }
            const U32 bakeDrawCount =
                (!bakeAbortedThisFrame && impostorBakeDraws.size() >= firstBakeDraw)
                    ? static_cast<U32>(impostorBakeDraws.size() - firstBakeDraw)
                    : 0u;
            CrowdAvatarImpostorRecord& rec = sCrowdImpostorTracker.findOrCreate(dec.uuidLo, dec.uuidHi);
            if (!dec.hasActiveCompleteImpostor && !dec.isJellyDoll)
            {
                const char* gate = outfitBlocker ? outfitBlocker :
                    stagedDeferredPublishNextFrame ? "staged-ready" :
                    prepareOnly ? "preparing-outfit" :
                    sBakeRedirect.abortedByUploadCap ? "bind-upload-cap" :
                    sBakeRedirect.abortedByAsyncPending ? "rig-not-ready" :
                    sBakeRedirect.hasUnreadyTextures ? "required-color" :
                    sBakeRedirect.hasIncompleteBake ? "geometry-incomplete" :
                    bakeDrawCount ? "awaiting-gpu" : "zero-draw";
                // Round 25: a required-color line names the first texture the bake waited on.
                const bool requiredColorGate = !outfitBlocker && !stagedDeferredPublishNextFrame && !prepareOnly &&
                    !sBakeRedirect.abortedByUploadCap && !sBakeRedirect.abortedByAsyncPending &&
                    sBakeRedirect.hasUnreadyTextures;
                const std::string textureWaitDetail =
                    requiredColorGate ? describeBakeTextureWait(sFirstBakeIncompleteSubReason) : std::string();
                noteFirstImpostorBakeGate(dec, frameNum, gate, bakeDrawCount, dec.bakeTargetSlot, dec.bakeTargetEpoch,
                                         blockerObject, blockerFace, blockerDrawableFaces, blockerAuthoredFaces,
                                         requiredColorGate ? textureWaitDetail.c_str() : sFirstBakeIncompleteSubReason);
                if (!directAngleRebakeHarvest)
                {
                    if (boundedFirstBake && avatarp) noteFirstBakeFocus(avatarp->getID(), frameNum, gate);
                }
            }
            if (bakeDrawCount > 0u)
            {
                if (useStagedFirstBake && avLocalId != 0u && !sLive3DAvatarLocalIds.contains(avLocalId))
                {
                    sLive3DAvatarLocalIds.insert(avLocalId);
                    curLive3DAvatarSetHash ^= (static_cast<std::uint64_t>(avLocalId) * 11400714819323198485ULL);
                    ++curLive3DAvatarCount;
                }
                const std::array<float, 3> spineBase = rec.hasLastPos ? rec.lastWorldPos : dec.renderCenterWorld;
                float bakeCenterZ = dec.renderCenterWorld[2];
                float bakeHalfW = dec.halfWidth;
                float bakeHalfH = dec.halfHeight;

                float bakeUpVec[3] = {camUpArr[0], camUpArr[1], camUpArr[2]};
                const float bakeUpLenSq =
                    bakeUpVec[0] * bakeUpVec[0] + bakeUpVec[1] * bakeUpVec[1] + bakeUpVec[2] * bakeUpVec[2];
                if (bakeUpLenSq > 1e-8f && std::isfinite(bakeUpLenSq))
                {
                    const float invUpLen = 1.0f / std::sqrt(bakeUpLenSq);
                    bakeUpVec[0] *= invUpLen;
                    bakeUpVec[1] *= invUpLen;
                    bakeUpVec[2] *= invUpLen;
                }
                else
                {
                    bakeUpVec[0] = 0.0f;
                    bakeUpVec[1] = 0.0f;
                    bakeUpVec[2] = 1.0f;
                }

                if (sBakeRedirect.anyBounds &&
                    sBakeRedirect.minW[0] <= sBakeRedirect.maxW[0] &&
                    sBakeRedirect.minW[1] <= sBakeRedirect.maxW[1] &&
                    sBakeRedirect.minW[2] <= sBakeRedirect.maxW[2])
                {
                    bakeCenterZ = 0.5f * (sBakeRedirect.minW[2] + sBakeRedirect.maxW[2]);
                    const float maxDx = std::max(
                        std::fabs(sBakeRedirect.maxW[0] - spineBase[0]),
                        std::fabs(spineBase[0] - sBakeRedirect.minW[0]));
                    const float maxDy = std::max(
                        std::fabs(sBakeRedirect.maxW[1] - spineBase[1]),
                        std::fabs(spineBase[1] - sBakeRedirect.minW[1]));
                    const float spanZ = sBakeRedirect.maxW[2] - sBakeRedirect.minW[2];
                    // Round 119 + Round 121 (BUG-01 + Alternativ B): Tight omnidirectional radial
                    // bounds for the 13-view hemisphere bake (baked from bakeDistF >= 16 m, so skip
                    // close-camera single-view perspective bloat and sqrt(2) AABB corner inflation).
                    const float aabbDiagXY = std::hypot(maxDx, maxDy);
                    const float tightRadiusXY = (sBakeRedirect.maxRadialXY > 1e-4f)
                        ? std::min(aabbDiagXY, sBakeRedirect.maxRadialXY)
                        : std::min(aabbDiagXY, std::max(maxDx, maxDy) * 1.15f);
                    const float omniHalfW = std::clamp(tightRadiusXY + 0.06f, 0.32f, 4.50f);
                    const float omniHalfH = std::clamp(0.5f * spanZ + 0.06f, 0.35f, 4.50f);
                    if constexpr (firedodo_d3d12_avatar_impostor::kImpostorEightViewAtlasEnabled)
                    {
                        bakeHalfW = omniHalfW;
                        bakeHalfH = omniHalfH;
                    }
                    else
                    {
                        const float quadCenterW[3] = {spineBase[0], spineBase[1], bakeCenterZ};
                        float projFwd[3] = {
                            quadCenterW[0] - camOriginArr[0],
                            quadCenterW[1] - camOriginArr[1],
                            quadCenterW[2] - camOriginArr[2]};
                        const float projDistSq =
                            projFwd[0] * projFwd[0] + projFwd[1] * projFwd[1] + projFwd[2] * projFwd[2];
                        if (std::isfinite(projDistSq) && projDistSq > 1e-6f)
                        {
                            const float projDist = std::sqrt(projDistSq);
                            const float invProjDist = 1.0f / projDist;
                            projFwd[0] *= invProjDist;
                            projFwd[1] *= invProjDist;
                            projFwd[2] *= invProjDist;
                            float projRight[3] = {};
                            float projUp[3] = {};
                            firedodo_d3d12_avatar_impostor::computeStabilizedImpostorBasis(
                                projFwd, bakeUpVec, projRight, projUp);
                            firedodo_d3d12_avatar_impostor::computePerspectiveProjectedImpostorHalfExtents(
                                sBakeRedirect.minW.data(),
                                sBakeRedirect.maxW.data(),
                                quadCenterW,
                                projFwd,
                                projRight,
                                projUp,
                                projDist,
                                bakeHalfW,
                                bakeHalfH);
                            bakeHalfW = std::clamp(std::max(bakeHalfW, omniHalfW), 0.35f, 4.50f);
                            bakeHalfH = std::clamp(std::max(bakeHalfH, omniHalfH), 0.35f, 4.50f);
                        }
                        else
                        {
                            bakeHalfW = omniHalfW;
                            bakeHalfH = omniHalfH;
                        }
                    }
                }

                FiredodoAvatarImpostorBakeJob job{};
                job.atlasSlot = dec.bakeTargetSlot;
                job.bakeEpoch = dec.bakeTargetEpoch;
                job.avatarUuidLo = dec.uuidLo;
                job.avatarUuidHi = dec.uuidHi;
                job.boundsCenterWorld[0] = spineBase[0];
                job.boundsCenterWorld[1] = spineBase[1];
                job.boundsCenterWorld[2] = bakeCenterZ;
                job.bakeCamOriginWorld[0] = camOriginArr[0];
                job.bakeCamOriginWorld[1] = camOriginArr[1];
                job.bakeCamOriginWorld[2] = camOriginArr[2];
                job.bakeCamUpWorld[0] = bakeUpVec[0];
                job.bakeCamUpWorld[1] = bakeUpVec[1];
                job.bakeCamUpWorld[2] = bakeUpVec[2];
                job.halfWidth = bakeHalfW;
                job.halfHeight = bakeHalfH;
                job.baseYawRad = dec.currYawRad;
                job.firstBakeDraw = firstBakeDraw;
                job.bakeDrawCount = bakeDrawCount;
                job.isUnlitJellyDoll = dec.isJellyDoll ? 1u : 0u;
                job.hasUnreadyTextures = (!dec.isJellyDoll && sBakeRedirect.hasUnreadyTextures) ? 1u : 0u;
                job.hasIncompleteBake = (!dec.isJellyDoll && sBakeRedirect.hasIncompleteBake) ? 1u : 0u;
                if (job.atlasSlot < kFiredodoAvatarImpostorMaxSlots)
                {
                    sImpostorSlotIncompleteMeshesOrSlices[job.atlasSlot].store(
                        job.hasIncompleteBake, std::memory_order_relaxed);
                }
                if (job.hasIncompleteBake != 0u)
                {
                    sFas18Telemetry.impostorIncompleteMeshBakesTotal.fetch_add(1u, std::memory_order_relaxed);
                }
                impostorBakeJobs.push_back(job);
                if constexpr (kImpostorBindRetentionBytes > 0u)
                {
                    // Cache ready draws across mesh retries. A job waiting for textures keeps
                    // the normal off-3D retirement policy.
                    const bool retainBind =
                        (kRetainBindFromPartialImpostorBakes || !job.hasIncompleteBake);
                    if (avLocalId != 0u && !job.isUnlitJellyDoll && (retainBind || riggedImpostorProbe || bindMissHistory))
                    {
                        for (U32 i = firstBakeDraw; i < firstBakeDraw + bakeDrawCount; ++i)
                        {
                            const auto& draw = impostorBakeDraws[i];
                            if ((draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) == 0u || draw.riggedAvatarId != avLocalId)
                            {
                                continue;
                            }
                            auto it = sRiggedSliceCache.find(draw.dxrSliceSourceVbo);
                            if (it == sRiggedSliceCache.end())
                            {
                                continue;
                            }
                            auto& slice = it->second;
                            if (slice.ownerAvatarLocalId != avLocalId ||
                                slice.riggedArenaGeneration != sRiggedBindArenaGeneration ||
                                slice.skinnedArenaGeneration != sRiggedBindArenaGeneration ||
                                slice.persistentSkinnedVertCount != slice.vCount ||
                                draw.baseVertex != static_cast<S32>(slice.persistentSkinnedBaseVert) ||
                                draw.firstIndex < slice.riggedArenaFirstIdx ||
                                static_cast<U64>(draw.firstIndex) + draw.indexCount >
                                    static_cast<U64>(slice.riggedArenaFirstIdx) + slice.emittedIndexCount)
                            {
                                continue;
                            }
                            if (riggedImpostorProbe && riggedImpostorProbe->record)
                            {
                                const bool reusedBind = hasRecentImpostorBindBake(slice) &&
                                    slice.lastImpostorBindBakeFrame != frameNum &&
                                    slice.impostorBindOwnerUuidLo == dec.uuidLo &&
                                    slice.impostorBindOwnerUuidHi == dec.uuidHi;
                                riggedImpostorProbe->record(riggedImpostorProbe->owner, {
                                    firedodo_rigged_impostor::Kind::BakeBind, frameNum, avLocalId,
                                    draw.drawId, draw.dxrSliceSourceVbo, draw.firstIndex, reusedBind});
                            }
                            if (bindMissHistory)
                            {
                                // A pending texture does not invalidate an existing lease. Record
                                // the denial only as evidence for subsequent unleased retirement.
                                slice.bindTextureWaitObserved = job.hasUnreadyTextures != 0u;
                            }
                            if (retainBind)
                            {
                                slice.lastImpostorBindBakeFrame = frameNum;
                                slice.impostorBindOwnerUuidLo = dec.uuidLo;
                                slice.impostorBindOwnerUuidHi = dec.uuidHi;
                            }
                        }
                    }
                }

                float bakedDir[3] = {
                    job.boundsCenterWorld[0] - camOriginArr[0],
                    job.boundsCenterWorld[1] - camOriginArr[1],
                    job.boundsCenterWorld[2] - camOriginArr[2]};
                const float bakedDirLenSq =
                    bakedDir[0] * bakedDir[0] + bakedDir[1] * bakedDir[1] + bakedDir[2] * bakedDir[2];
                const float bakedDist = (bakedDirLenSq > 1e-8f && std::isfinite(bakedDirLenSq))
                    ? std::sqrt(bakedDirLenSq)
                    : std::max(dec.distMeters, 0.5f);
                if (bakedDirLenSq > 1e-8f && std::isfinite(bakedDirLenSq))
                {
                    const float invDirLen = 1.0f / bakedDist;
                    bakedDir[0] *= invDirLen;
                    bakedDir[1] *= invDirLen;
                    bakedDir[2] *= invDirLen;
                }
                else
                {
                    bakedDir[0] = camFwdArr[0];
                    bakedDir[1] = camFwdArr[1];
                    bakedDir[2] = camFwdArr[2];
                }

                rec.pendingBounds = {
                    std::clamp(bakeCenterZ - spineBase[2], -3.5f, 3.5f), bakeHalfW, bakeHalfH};
                rec.pendingBakeCamDir[0] = bakedDir[0];
                rec.pendingBakeCamDir[1] = bakedDir[1];
                rec.pendingBakeCamDir[2] = bakedDir[2];
                rec.pendingBakeCamUp[0] = bakeUpVec[0];
                rec.pendingBakeCamUp[1] = bakeUpVec[1];
                rec.pendingBakeCamUp[2] = bakeUpVec[2];
                rec.pendingBakeDist = bakedDist;
                rec.pendingBakePoseHash = dec.poseHash;
                rec.pendingBakeDrawCount = bakeDrawCount;
                rec.hasPendingBakeCameraBasis = true;
                rec.pendingBakeWasCameraAngleOnly = dec.bakeReasonCameraAngleOnly;
                if (dec.bakeReasonCameraAngleOnly)
                {
                    firedodo_d3d12_hybrid_impostor::sHybridTelemetry.angleRebakesSubmitted.fetch_add(
                        1u, std::memory_order_relaxed);
                }
                if (!rec.hasBakeCameraBasis || rec.activeEpoch == 0u)
                {
                    rec.lastBakeCamDir[0] = bakedDir[0];
                    rec.lastBakeCamDir[1] = bakedDir[1];
                    rec.lastBakeCamDir[2] = bakedDir[2];
                    rec.lastBakeCamUp[0] = bakeUpVec[0];
                    rec.lastBakeCamUp[1] = bakeUpVec[1];
                    rec.lastBakeCamUp[2] = bakeUpVec[2];
                    rec.lastBakeDist = bakedDist;
                    rec.lastBakePoseHash = dec.poseHash;
                    rec.activeBakeDrawCount = bakeDrawCount;
                    rec.hasBakeCameraBasis = true;
                }
                rec.lastObservedUnreadyTextures = (job.hasUnreadyTextures != 0u);
                const U32 bakeTexCommitSerial =
                    nativeCutoverState().worldTexCommitSerialAtomic.load(std::memory_order_acquire);
                const U32 bakeReadyTexCount = countAvatarReadyTexturesForCrowd(avatarp, nullptr);
                rec.lastBakeTexCommitSerial = bakeTexCommitSerial;
                rec.lastBakeReadyTexCount = bakeReadyTexCount;
                rec.cachedReadyTexCount = bakeReadyTexCount;
                rec.lastReadyTexScanFrame = frameNum;
                rec.lastReadyTexCommitSerial = bakeTexCommitSerial;
                rec.lastObservedIncompleteMesh = (job.hasIncompleteBake != 0u);
                rec.lastBakeFrame = frameNum;
                rec.uploadCapContinueUntilFrame = 0u;
                rec.uploadCapAbortStreak = 0u;
                rec.uploadCapBackoffUntilFrame = 0u;
            }
            else
            {
                if (dec.bakeReasonCameraAngleOnly)
                {
                    firedodo_d3d12_hybrid_impostor::sHybridTelemetry.angleRebakesAborted.fetch_add(
                        1u, std::memory_order_relaxed);
                    if (!gHeadlessClient)
                    {
                        static thread_local U32 sLastAngleAbortLogFrame = 0u;
                        if (sLastAngleAbortLogFrame == 0u || frameNum < sLastAngleAbortLogFrame ||
                            (frameNum - sLastAngleAbortLogFrame) >= 30u)
                        {
                            sLastAngleAbortLogFrame = frameNum;
                            const char* abortReason = outfitBlocker ? outfitBlocker :
                                (sBakeRedirect.abortedByUploadCap ? "upload-cap" :
                                 (sBakeRedirect.abortedByAsyncPending ? "async-bake-pending" : "zero-draw"));
                            LL_INFOS("Firedodo")
                                << "[D3D12ImpostorAngle] frame=" << frameNum
                                << " avatar=" << dec.avLocalId
                                << " dist=" << dec.distMeters
                                << " slot=" << rec.activeSlot << "->" << dec.bakeTargetSlot
                                << " streak=" << rec.uploadCapAbortStreak
                                << " uploaded=" << (sFrameRiggedBindUploadBytes > bindUploadBeforeBake ? 1 : 0)
                                << " outcome=aborted reason=" << abortReason << LL_ENDL;
                        }
                    }
                }
                // Unstreamed AOA_NORMAL avatar had 0 bake draws ready yet (or multi-frame upload cap deferred it);
                // release pending slot so it retries cleanly. Retain freshly uploaded rigged slices across
                // upload-cap multi-frame continuations (even while textures are still streaming) and apply
                // bounded backoff if an avatar aborts > 8 times consecutively so queues can drain smoothly.
                const bool bakeUploadedBytesThisFrame = (sFrameRiggedBindUploadBytes > bindUploadBeforeBake);
                if (yieldedColdWork || prepareOnly || stagedDeferredPublishNextFrame ||
                    sBakeRedirect.abortedByUploadCap || sBakeRedirect.abortedByAsyncPending)
                {
                    if constexpr (kImpostorBindRetentionBytes > 0u)
                    {
                        if (avLocalId != 0u && !dec.isSelf && !dec.isJellyDoll)
                        {
                            auto itOwnBake = sRiggedOwnerSliceKeys.find(avLocalId);
                            if (itOwnBake != sRiggedOwnerSliceKeys.end())
                            {
                                for (const U64 bKey : itOwnBake->second)
                                {
                                    auto itSl = sRiggedSliceCache.find(bKey);
                                    if (itSl != sRiggedSliceCache.end() &&
                                        itSl->second.riggedArenaGeneration == sRiggedBindArenaGeneration &&
                                        itSl->second.emittedIndexCount >= 3u)
                                    {
                                        itSl->second.lastImpostorBindBakeFrame = frameNum;
                                        itSl->second.impostorBindOwnerUuidLo = dec.uuidLo;
                                        itSl->second.impostorBindOwnerUuidHi = dec.uuidHi;
                                    }
                                }
                            }
                        }
                    }
                    if ((yieldedColdWork || prepareOnly || stagedDeferredPublishNextFrame) &&
                        !sBakeRedirect.abortedByUploadCap && !sBakeRedirect.abortedByAsyncPending)
                    {
                        // Keep scheduled CPU work eligible without async pack backoff.
                        rec.uploadCapAbortStreak = 0u;
                        rec.uploadCapBackoffUntilFrame = 0u;
                    }
                    else if (bakeUploadedBytesThisFrame || (useStagedFirstBake && stagedProgressed > 0u))
                    {
                        rec.uploadCapAbortStreak = 0u;
                        rec.uploadCapContinueUntilFrame = frameNum + 12u;
                        rec.uploadCapBackoffUntilFrame = 0u;
                    }
                    else if (sBakeRedirect.abortedByAsyncPending)
                    {
                        ++rec.uploadCapAbortStreak;
                        if (useStagedFirstBake && rec.uploadCapAbortStreak <= 4u)
                        {
                            // Async rigged pack jobs typically complete within 1-2 frames; yield briefly
                            // instead of entering 24-48 frame exponential backoff that starves staging and
                            // exposes staged slices to eviction.
                            rec.uploadCapContinueUntilFrame = frameNum + 16u;
                            rec.uploadCapBackoffUntilFrame = frameNum + 2u;
                        }
                        else if (directAngleRebakeHarvest && rec.uploadCapAbortStreak <= 8u)
                        {
                            // Round 75: Keep interactive angle-rebake slices warm across async pack frames
                            // so orbiting around evicted impostors commits on the very next frame.
                            rec.uploadCapContinueUntilFrame = frameNum + 16u;
                            rec.uploadCapBackoffUntilFrame = frameNum + 1u;
                        }
                        else
                        {
                            rec.uploadCapContinueUntilFrame = 0u;
                            const U32 fastLimit = directAngleRebakeHarvest ? 8u : (useStagedFirstBake ? 4u : 0u);
                            const U32 asyncShift = std::min<U32>(
                                (rec.uploadCapAbortStreak > fastLimit)
                                    ? (rec.uploadCapAbortStreak - fastLimit - 1u)
                                    : 0u,
                                2u);
                            rec.uploadCapBackoffUntilFrame = frameNum + (6u << asyncShift);
                        }
                    }
                    else
                    {
                        ++rec.uploadCapAbortStreak;
                        if (rec.uploadCapAbortStreak <= 8u)
                        {
                            rec.uploadCapContinueUntilFrame = frameNum + 12u;
                        }
                        else
                        {
                            rec.uploadCapContinueUntilFrame = 0u;
                            rec.uploadCapBackoffUntilFrame =
                                frameNum + firedodo_d3d12_avatar_impostor::computeIncompleteBakeBackoffFrames(
                                               std::min<U32>(rec.uploadCapAbortStreak - 9u, 3u));
                        }
                    }
                }
                else
                {
                    rec.uploadCapContinueUntilFrame = 0u;
                    if (stagedBlockedExternal)
                    {
                        if (sBakeRedirect.hasIncompleteBake)
                        {
                            ++rec.incompleteMeshRebakeStreak;
                            rec.lastObservedIncompleteMesh = true;
                        }
                        if (sBakeRedirect.hasUnreadyTextures)
                        {
                            ++rec.incompleteTexRebakeStreak;
                            rec.lastObservedUnreadyTextures = true;
                        }
                        rec.rejectedIncompleteEpoch = rec.desiredEpoch;
                        rec.rejectedIncompleteMesh = sBakeRedirect.hasIncompleteBake;
                        rec.rejectedIncompleteTextures = sBakeRedirect.hasUnreadyTextures;
                        rec.lastBakeFrame = frameNum;
                    }
                }
                if (dec.bakeTargetSlot < kFiredodoAvatarImpostorMaxSlots)
                {
                    sImpostorSlotIncompleteMeshesOrSlices[dec.bakeTargetSlot].store(0u, std::memory_order_relaxed);
                }
                sCrowdImpostorTracker.releaseSlot(dec.bakeTargetSlot);
                rec.pendingSlot = 0xFFFFFFFFu;
                rec.pendingEpoch = 0u;
                rec.pendingScheduledFrame = 0u;
            }
            sBakeRedirect.active = false;
            sBakeRedirect.suppressMainScene = false;
            sBakeRedirect.hasDynOverride = false;
            sBakeRedirect.hasUnreadyTextures = false;
            sBakeRedirect.hasIncompleteBake = false;
            sBakeRedirect.abortedByUploadCap = false;
            sBakeRedirect.abortedByAsyncPending = false;
            clubAvatarLoop.bakeTime += ClubClock::now() - tAvatarBake;
            ++clubAvatarLoop.bakeAvatars;
            clubAvatarLoop.bakeBindUploadBytes += sFrameRiggedBindUploadBytes - bindUploadBeforeBake;
        }

        activeHarvestAvatarDecIdx = 0u;
        markObjKey64Rendered(avObjKey64);
    }
    tCrowdLoopEnd = clubNow();
    maintainAnimatedAvatarProxyManagerEndFrame(frameProxyDraws, frameProxyVerts, frameProxyTris);
    if (sampleDanceSyncThisFrame)
    {
        step0Sample.hasDanceSync = true;
        step0Sample.danceSync = firedodo_d3d12_crowd_step0::computeDanceSyncStats(
            sStep0DanceSamples.data(), sStep0DanceSamples.size());
    }
    {
        // RC-MISSING-4: Immediately release persistentSkinnedSlot (SkinnedOutputArena) for any non-self avatar
        // that transitioned to a cached Impostor/JellyDoll or left 3D view, and publish live arena watermarks!
        curLive3DAvatarSetHash = (curLive3DAvatarSetHash ^ static_cast<std::uint64_t>(curLive3DAvatarCount)) * 1099511628211ULL;
        const bool needFullRiggedSweep =
            !sHasCachedRiggedWatermarks ||
            (curLive3DAvatarSetHash != sPrevLive3DAvatarSetHash) ||
            ((frameNum & 7u) == 0u);
        U32 protectedSelfRigged = sCachedProtectedSelfRigged;
        U32 liveBindVerts = sCachedLiveBindVerts;
        U32 liveBindIndices = sCachedLiveBindIndices;
        U32 liveSkinnedVerts = sCachedLiveSkinnedVerts;
        if (needFullRiggedSweep)
        {
            sPrevLive3DAvatarSetHash = curLive3DAvatarSetHash;
            protectedSelfRigged = 0u;
            liveBindVerts = 0u;
            liveBindIndices = 0u;
            liveSkinnedVerts = 0u;
            bool retiredAnyOff3DSlice = false;
            bool releasedSkinnedSlots = false;
            U64 retainedImpostorBindBytes = 0u;
            U32 retainedImpostorBindSlices = 0u;
            const auto isActiveStagingOwner = [&](const FrameAvatarDecisionEntry* owner) noexcept -> bool {
                if (owner == nullptr) return false;
                if (!gHeadlessClient && owner->hasValidGpuImpostor &&
                    (owner->isBakingImpostorThisFrame || owner->continuingUploadCapBake))
                {
                    return true;
                }
                return !owner->hasValidGpuImpostor &&
                    (owner->isBakingImpostorThisFrame ||
                     owner->continuingUploadCapBake ||
                     hasFirstBakeWorkLease(*owner, frameNum) ||
                     hasActiveStagedFirstBake(owner->uuidLo, owner->uuidHi, frameNum));
            };
            const auto findImpostorBindOwner = [&](U32 ownId) -> const FrameAvatarDecisionEntry* {
                const auto idx = sRoFrameAttachmentOwners.findByAvatarLocalId(ownId);
                if (idx > 0u && idx < sRoFrameAvatarDecisions.size())
                {
                    const auto& owner = sRoFrameAvatarDecisions[idx];
                    if ((owner.emitImpostorBillboard || owner.suppress3DInMainView) &&
                        ((owner.hasValidGpuImpostor || owner.isBakingImpostorThisFrame || owner.continuingUploadCapBake) ||
                         owner.inUploadCapBackoff || hasFirstBakeWorkLease(owner, frameNum) ||
                         hasActiveStagedFirstBake(owner.uuidLo, owner.uuidHi, frameNum)) &&
                        !owner.isJellyDoll &&
                        !owner.isInvisible && !owner.isCloudUnready)
                    {
                        return &owner;
                    }
                }
                return nullptr;
            };
            // Round 11 + 20.2: Under crowd/arena pressure, dynamically bound off-3D impostor bind retention
            // so completed impostors do not bloat RiggedBindArena to 1091 MB or evict actively staging outfits
            // via unordered hash-map iteration (keep exact constants for unit probes).
            U64 effectiveBindRetentionBytes = bindRetentionBytes;
            U64 effectiveCompletedImpostorRetentionBytes = bindRetentionBytes;
            U32 effectiveBindRetentionFrames = kImpostorBindRetentionFrames;
            U32 effectiveCompletedImpostorRetentionFrames = kImpostorBindRetentionFrames;
            if (!riggedBindProbe)
            {
                if (sRiggedBindArenaTotalVerts > (kMaxRiggedBindArenaVerts * 7u) / 10u)
                {
                    effectiveBindRetentionBytes = std::min<U64>(effectiveBindRetentionBytes, 96ull * 1024ull * 1024ull);
                    effectiveCompletedImpostorRetentionBytes = std::min<U64>(effectiveBindRetentionBytes, 32ull * 1024ull * 1024ull);
                    effectiveBindRetentionFrames = std::min<U32>(effectiveBindRetentionFrames, 240u);
                    effectiveCompletedImpostorRetentionFrames = std::min<U32>(effectiveCompletedImpostorRetentionFrames, 120u);
                }
                else if (sRiggedBindArenaTotalVerts > (kMaxRiggedBindArenaVerts / 2u) ||
                         sRoFrameAvatarDecisions.size() > 24u)
                {
                    effectiveBindRetentionBytes = std::min<U64>(effectiveBindRetentionBytes, 128ull * 1024ull * 1024ull);
                    effectiveCompletedImpostorRetentionBytes = std::min<U64>(effectiveBindRetentionBytes, 64ull * 1024ull * 1024ull);
                    effectiveBindRetentionFrames = std::min<U32>(effectiveBindRetentionFrames, 300u);
                    effectiveCompletedImpostorRetentionFrames = std::min<U32>(effectiveCompletedImpostorRetentionFrames, 180u);
                }
            }
            const auto eligibleBind = [&](
                const D3D12CachedRiggedSlice& slice, const FrameAvatarDecisionEntry* owner) {
                // Round 24: a staged first bake keeps its slices for the age of its seat, also
                // under arena pressure (240 / 300 frames) and while its owner is out of view.
                const U32 maxAgeFrames = (!riggedBindProbe && owner && retainsStagedFirstBakeBinds(*owner, frameNum))
                    ? kImpostorBindRetentionFrames
                    : (!riggedBindProbe && owner && owner->hasValidGpuImpostor && !isActiveStagingOwner(owner))
                    ? effectiveCompletedImpostorRetentionFrames
                    : effectiveBindRetentionFrames;
                return owner && hasRecentImpostorBindBake(slice) &&
                    (frameNum - slice.lastImpostorBindBakeFrame <= maxAgeFrames) &&
                    slice.impostorBindOwnerUuidLo == owner->uuidLo && slice.impostorBindOwnerUuidHi == owner->uuidHi;
            };
            const auto sliceBindBytes = [](const D3D12CachedRiggedSlice& slice) {
                return static_cast<U64>(slice.vCount) * sizeof(GpuRiggedBindVertex64) +
                    static_cast<U64>(slice.emittedIndexCount) * sizeof(U32);
            };
            const auto retentionLimit = [&](U64 usedBytes, U32 usedSlices, U64 nextBytes) {
                if (usedSlices >= kImpostorBindRetentionSlices) return RiggedBindPressure::RetentionSlices;
                if (usedBytes >= effectiveBindRetentionBytes ||
                    nextBytes > effectiveBindRetentionBytes - usedBytes) return RiggedBindPressure::RetentionBytes;
                return RiggedBindPressure::None;
            };
            std::unordered_map<U64, RiggedBindPressure> rejectedByRecency;
            bool runPrioritizedBindRetention = !riggedBindProbe;
            if (riggedBindProbe && riggedBindProbe->preferRecentlyBaked)
            {
                runPrioritizedBindRetention = true;
            }
            if (runPrioritizedBindRetention)
            {
                struct BindCandidate
                {
                    U64 key;
                    U64 bytes;
                    U32 bakeAge;
                    bool activeStaging;
                    bool stagingSeat;
                };
                static thread_local std::vector<BindCandidate> candidates;
                candidates.clear();
                U64 requestedBytes = 0u;
                U64 requestedCompletedBytes = 0u;
                for (const auto& [ownId, keys] : sRiggedOwnerSliceKeys)
                {
                    if (sLive3DAvatarLocalIds.contains(ownId)) continue;
                    const auto* owner = findImpostorBindOwner(ownId);
                    if (!owner) continue;
                    const bool ownerStaging = !riggedBindProbe && isActiveStagingOwner(owner);
                    // Round 23: the few owners holding a staging seat keep their slices first.
                    const bool ownerSeat = ownerStaging && holdsStagedFirstBakeSeat(*owner, frameNum);
                    // Round 24: so do staged bakes whose lease pauses out of view, and both are
                    // kept outside the retention budget (at most the staging cap of owners).
                    const bool ownerStagedBinds = ownerStaging &&
                        (ownerSeat || (!riggedBindProbe && retainsStagedFirstBakeBinds(*owner, frameNum)));
                    for (const auto key : keys)
                    {
                        const auto found = sRiggedSliceCache.find(key);
                        if (found == sRiggedSliceCache.end()) continue;
                        const auto& slice = found->second;
                        if (!slice.isSelfOwner && frameNum > slice.lastLive3DFrame + 16u && eligibleBind(slice, owner))
                        {
                            const U64 bytes = sliceBindBytes(slice);
                            requestedBytes += bytes;
                            if (!ownerStaging) requestedCompletedBytes += bytes;
                            candidates.push_back({key, bytes, frameNum - slice.lastImpostorBindBakeFrame, ownerStaging, ownerStagedBinds});
                        }
                    }
                }
                if (requestedBytes > effectiveBindRetentionBytes ||
                    requestedCompletedBytes > effectiveCompletedImpostorRetentionBytes ||
                    candidates.size() > kImpostorBindRetentionSlices)
                {
                    std::sort(candidates.begin(), candidates.end(), [](const BindCandidate& a, const BindCandidate& b) {
                        if (a.stagingSeat != b.stagingSeat) return a.stagingSeat;
                        if (a.activeStaging != b.activeStaging) return a.activeStaging;
                        if (a.bakeAge != b.bakeAge) return a.bakeAge < b.bakeAge;
                        return a.key < b.key;
                    });
                    U64 selectedBytes = 0u;
                    U64 selectedCompletedBytes = 0u;
                    U32 selectedSlices = 0u;
                    for (const auto& candidate : candidates)
                    {
                        auto pressure = candidate.stagingSeat
                            ? RiggedBindPressure::None
                            : retentionLimit(selectedBytes, selectedSlices, candidate.bytes);
                        if (pressure == RiggedBindPressure::None && !riggedBindProbe && !candidate.activeStaging &&
                            (selectedCompletedBytes >= effectiveCompletedImpostorRetentionBytes ||
                             candidate.bytes > effectiveCompletedImpostorRetentionBytes - selectedCompletedBytes))
                        {
                            pressure = RiggedBindPressure::RetentionBytes;
                        }
                        if (pressure == RiggedBindPressure::None)
                        {
                            selectedBytes += candidate.bytes;
                            if (!candidate.activeStaging) selectedCompletedBytes += candidate.bytes;
                            ++selectedSlices;
                        }
                        else
                        {
                            rejectedByRecency.emplace(candidate.key, pressure);
                        }
                    }
                }
            }
            for (auto itOwn = sRiggedOwnerSliceKeys.begin(); itOwn != sRiggedOwnerSliceKeys.end();)
            {
                const U32 ownId = itOwn->first;
                std::vector<std::uint64_t>& ownKeys = itOwn->second;
                const bool ownerLive3D = sLive3DAvatarLocalIds.contains(ownId);
                const auto ownerIdx = !ownerLive3D
                    ? sRoFrameAttachmentOwners.findByAvatarLocalId(ownId)
                    : 0u;
                const FrameAvatarDecisionEntry* offFrustumOwner =
                    (ownerIdx > 0u && ownerIdx < sRoFrameAvatarDecisions.size())
                        ? &sRoFrameAvatarDecisions[ownerIdx]
                        : nullptr;
                // Round 143: Settled Animated Proxies (in-view or off-frustum) keep their merged
                // proxy ready and use Seamless Proxy Hold during Proxy->3D promotion, so retire their
                // unused full-3D rigged slices after the standard 16-frame grace window instead of
                // pinning 4-6M stale verts in RiggedBindArena for 600-3600 frames.
                const bool settledAnimatedProxyOwner =
                    offFrustumOwner != nullptr &&
                    offFrustumOwner->hasReadyAnimatedProxy &&
                    offFrustumOwner->suppress3DInMainView;
                const bool keepOffFrustumNear3D =
                    offFrustumOwner != nullptr &&
                    !settledAnimatedProxyOwner &&
                    offFrustumOwner->culledOffFrustum &&
                    !offFrustumOwner->isInvisible &&
                    !offFrustumOwner->isJellyDoll &&
                    !offFrustumOwner->isCloudUnready &&
                    !offFrustumOwner->suppress3DInMainView;
                // Round 24: a near 3D owner (crowd 3D rank limit or 20 m) that is not drawn this
                // frame, in or out of view, keeps its slices for the same window.
                // Round 46: immediate neighbors within 14 m of the user's own avatar retain their
                // slices for 3600 frames (~1-2 min) while the camera zooms into a distant cluster.
                const bool keepNear3D = keepOffFrustumNear3D ||
                    (!riggedBindProbe && offFrustumOwner != nullptr && rigSliceOwnerKeepsNear3D(*offFrustumOwner, frameNum));
                const bool keepNear3DActive = keepNear3D && !settledAnimatedProxyOwner;
                const bool keepSelfAnchorNear = keepNear3DActive &&
                    offFrustumOwner != nullptr &&
                    offFrustumOwner->hasSelfAnchor &&
                    offFrustumOwner->selfDistSq <= kSelfAnchorRetainMetersSq &&
                    !offFrustumOwner->isInvisible &&
                    !offFrustumOwner->isJellyDoll &&
                    !offFrustumOwner->isCloudUnready &&
                    !offFrustumOwner->emitImpostorBillboard;
                const U32 idleRetainFrames = keepNear3DActive
                    ? (keepSelfAnchorNear ? kOffFrustumSelfAnchorRetentionFrames : kOffFrustumNear3DRetentionFrames)
                    : 16u;
                // Round 25: a copy the owner's current look has replaced keeps only 16 frames
                // (isReplacedRigSlice, slice_cache.cpp).
                U32 ownerNewestLive3D = 0u;
                if (keepNear3DActive)
                {
                    for (std::uint64_t sKey : ownKeys)
                    {
                        if (const auto itNewest = sRiggedSliceCache.find(sKey); itNewest != sRiggedSliceCache.end())
                        {
                            ownerNewestLive3D = std::max(ownerNewestLive3D, itNewest->second.lastLive3DFrame);
                        }
                    }
                }
                const FrameAvatarDecisionEntry* impostorOwner = nullptr;
                if constexpr (kImpostorBindRetentionBytes > 0u)
                {
                    if (!ownerLive3D) impostorOwner = findImpostorBindOwner(ownId);
                }
                std::size_t keepWrite = 0u;
                for (std::uint64_t sKey : ownKeys)
                {
                    auto itSl = sRiggedSliceCache.find(sKey);
                    if (itSl == sRiggedSliceCache.end())
                    {
                        continue;
                    }
                    D3D12CachedRiggedSlice& rSl = itSl->second;
                    if (rSl.isSelfOwner)
                    {
                        ++protectedSelfRigged;
                    }
                    else if (!ownerLive3D)
                    {
                        releasedSkinnedSlots |= releaseSlicePersistentSkinnedSlot(
                            rSl, static_cast<U32>(rSl.lastUsedFrame));
                        const U32 sliceRetainFrames =
                            (keepNear3DActive && isReplacedRigSlice(rSl.lastLive3DFrame, ownerNewestLive3D)) ? 16u : idleRetainFrames;
                        if (frameNum > rSl.lastLive3DFrame + sliceRetainFrames)
                        {
                            const U64 bindBytes = sliceBindBytes(rSl);
                            const bool eligible = eligibleBind(rSl, impostorOwner);
                            auto pressure = RiggedBindPressure::None;
                            if (eligible)
                            {
                                if (rejectedByRecency.empty())
                                {
                                    pressure = retentionLimit(retainedImpostorBindBytes, retainedImpostorBindSlices, bindBytes);
                                }
                                else if (const auto rejected = rejectedByRecency.find(sKey); rejected != rejectedByRecency.end())
                                {
                                    pressure = rejected->second;
                                }
                            }
                            if (eligible && pressure == RiggedBindPressure::None)
                            {
                                retainedImpostorBindBytes += bindBytes;
                                ++retainedImpostorBindSlices;
                            }
                            else
                            {
                                if (bindMissHistory)
                                {
                                    const auto reason = eligible ? RiggedBindMiss::Pressure :
                                        (impostorOwner ? unleasedBindReason(rSl) : RiggedBindMiss::Other);
                                    rememberBindRetirement(sKey, rSl, reason, pressure);
                                }
                                noteRigOwnerSliceRetired(ownId, frameNum);
                                noteRiggedBindArenaSliceDead(rSl, static_cast<U32>(rSl.lastUsedFrame), true);
                                releaseRiggedSliceHeapBytes(rSl);
                                sRiggedSliceCache.erase(itSl);
                                bumpRiggedSliceEraseEpoch();
                                retiredAnyOff3DSlice = true;
                                continue;
                            }
                        }
                    }
                    if (rSl.riggedArenaGeneration == sRiggedBindArenaGeneration && rSl.emittedIndexCount >= 3u)
                    {
                        if (rSl.isSelfOwner || (frameNum - rSl.lastUsedFrame) <= 120u)
                        {
                            liveBindVerts += rSl.vCount;
                            liveBindIndices += rSl.emittedIndexCount;
                        }
                    }
                    if (rSl.skinnedArenaGeneration == sRiggedBindArenaGeneration && rSl.persistentSkinnedVertCount > 0u)
                    {
                        liveSkinnedVerts += rSl.persistentSkinnedVertCount;
                    }
                    ownKeys[keepWrite++] = sKey;
                }
                if (keepWrite == 0u)
                {
                    itOwn = sRiggedOwnerSliceKeys.erase(itOwn);
                }
                else
                {
                    ownKeys.resize(keepWrite);
                    ++itOwn;
                }
            }
            // No slots are allocated during the sweep. Each trim coalesces its free list,
            // so finish each affected arena only once after all releases.
            if (retiredAnyOff3DSlice)
            {
                trimTrailingFreeRiggedArenaSpansImpl(sRiggedBindFreeVertSpans, sRiggedBindArenaTotalVerts, sRiggedBindArenaDeadVerts, frameNum);
                trimTrailingFreeRiggedArenaSpansImpl(sRiggedBindFreeIdxSpans, sRiggedBindArenaTotalIndices, sRiggedBindArenaDeadIndices, frameNum);
            }
            if (retiredAnyOff3DSlice || releasedSkinnedSlots)
            {
                trimTrailingFreeRiggedArenaSpansImpl(sSkinnedOutputFreeSpans, sSkinnedOutputArenaTotalVerts, sSkinnedOutputArenaDeadVerts, frameNum);
            }
            sCachedProtectedSelfRigged = protectedSelfRigged;
            sCachedLiveBindVerts = liveBindVerts;
            sCachedLiveBindIndices = liveBindIndices;
            sCachedLiveSkinnedVerts = liveSkinnedVerts;
            sRetainedImpostorBindBytesAtSweep = retainedImpostorBindBytes;
            sRetainedImpostorBindSlicesAtSweep = retainedImpostorBindSlices;
            sHasCachedRiggedWatermarks = true;
        }
        if (firedodo_d3d12_avatar_proxy::animatedAvatarProxyEnvEnabled())
        {
            firedodo_d3d12_avatar_proxy::AnimatedAvatarProxyManager::instance()
                .accumulateLiveArenaUsageMainThread(
                    sRiggedBindArenaGeneration, liveBindVerts, liveBindIndices, liveSkinnedVerts);
        }
        sRiggedArenaLiveVertsHint.store(liveBindVerts, std::memory_order_relaxed);
        sRiggedArenaLiveIndicesHint.store(liveBindIndices, std::memory_order_relaxed);
        sSkinnedArenaLiveVertsHint.store(liveSkinnedVerts, std::memory_order_relaxed);
        sFas17SceneTelemetry.activeNormalImpostorsCount.store(frameNormalImpostors, std::memory_order_relaxed);
        sFas17SceneTelemetry.activeJellyDollImpostorsCount.store(frameJellyImpostors, std::memory_order_relaxed);
        sFas17SceneTelemetry.jellyDoll3DEmitsLastFrame.store(frameJelly3DEmits, std::memory_order_relaxed);
        sFas17SceneTelemetry.rlvSilhouetteJellyDollsLastFrame.store(frameRlvSilhouetteJellyDolls, std::memory_order_relaxed);
        sFas17SceneTelemetry.selfRiggedSlicesProtectedCount.store(protectedSelfRigged, std::memory_order_relaxed);
    }
    }
    void releaseFirstBakeFocusAvatar(const LLUUID& id, U32 frame, const char* reason)
    {
        if (id.isNull() || sFirstBakeFocusCount.load(std::memory_order_relaxed) == 0u) return;
        std::lock_guard<std::mutex> lock(sFirstBakeFocusMutex);
        releaseFirstBakeFocusLocked(id, frame, reason);
        publishFirstBakeFocusCountLocked();
    }
} // namespace firedodo_d3d12_scene

// Round 21: read by LLPipeline's rebuild queues (pipeline.cpp) without a header change.
std::size_t firedodoCopyFirstBakeFocusAvatars(LLUUID* out, std::size_t cap) noexcept
{
    return firedodo_d3d12_scene::copyFirstBakeFocusAvatars(out, cap);
}

void firedodoSetFirstBakeUnitBudgetForTesting(U32 maxUnitsPerTurn) noexcept
{
    firedodo_d3d12_scene::setFirstBakeUnitBudgetForTesting(maxUnitsPerTurn);
}
