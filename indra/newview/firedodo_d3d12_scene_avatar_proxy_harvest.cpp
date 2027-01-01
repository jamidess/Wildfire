// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_avatar_proxy_harvest.cpp
 * @brief Round 128 (Step 2B): Live runtime harvest, snapshot capture, GPU arena upload,
 *        batched GPU skinning dispatch, and 1-3 bucket draw emission for
 *        Animated Merged 3D Avatar Proxies (opt-in FIREDODO_D3D12_ANIMATED_AVATAR_PROXY=1).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_scene_gbuffer_recorder_internal.h"
#include "firedodo_d3d12_animated_avatar_proxy_manager.h"
#include "firedodo_d3d12_split_crowd_regulator_internal.h"
#include "firedodo_d3d12_compact_rigged_vb_internal.h"
#include "firedodo_d3d12_avatar_skin_cadence_internal.h"
#include "llappviewer.h"
#include "llavatarappearancedefines.h"
#include "llfetchedgltfmaterial.h"
#include "llmaterial.h"
#include "llskinningutil.h"
#include "llviewertexturelist.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <span>
#include <unordered_map>
#include <vector>

namespace firedodo_d3d12_scene
{
    namespace
    {
        using namespace firedodo_d3d12_avatar_proxy;
        using namespace firedodo_d3d12_cutover;

        struct ProxyAvatarJointVisAccessor : public LLAvatarJoint
        {
            bool isJointVisible() const noexcept { return mVisible != FALSE; }
        };

        inline bool isProxyJointVisible(const LLAvatarJoint* j) noexcept
        {
            return j != nullptr && static_cast<const ProxyAvatarJointVisAccessor*>(j)->isJointVisible();
        }

        // Convert SL row-vector 4x4 matrix (translation in m[12..14]) to column-vector 3x4 affine matrix.
        inline Mat3x4 mat3x4FromSlRowMajor16(const F32* m) noexcept
        {
            Mat3x4 out = Mat3x4::identity();
            if (!m)
            {
                return out;
            }
            const bool finiteOk =
                std::isfinite(m[0]) && std::isfinite(m[1]) && std::isfinite(m[2]) &&
                std::isfinite(m[4]) && std::isfinite(m[5]) && std::isfinite(m[6]) &&
                std::isfinite(m[8]) && std::isfinite(m[9]) && std::isfinite(m[10]) &&
                std::isfinite(m[12]) && std::isfinite(m[13]) && std::isfinite(m[14]);
            if (!finiteOk)
            {
                return out;
            }
            out.m[0] = m[0];  out.m[1] = m[4];  out.m[2] = m[8];   out.m[3] = m[12];
            out.m[4] = m[1];  out.m[5] = m[5];  out.m[6] = m[9];   out.m[7] = m[13];
            out.m[8] = m[2];  out.m[9] = m[6];  out.m[10] = m[10]; out.m[11] = m[14];
            return out;
        }

        inline Mat3x4 mat3x4FromLLMatrix4a(const LLMatrix4a& mat) noexcept
        {
            return mat3x4FromSlRowMajor16(mat.getF32ptr());
        }

        inline Mat3x4 mat3x4FromLLMatrix4(const LLMatrix4& mat) noexcept
        {
            return mat3x4FromSlRowMajor16(&mat.mMatrix[0][0]);
        }

        // Exact general affine 3x4 inverse: [A | t]^-1 = [A^-1 | -A^-1 * t].
        inline bool invertAffineMat3x4(const Mat3x4& a, Mat3x4& out) noexcept
        {
            const double a00 = a.m[0], a01 = a.m[1], a02 = a.m[2],  tx = a.m[3];
            const double a10 = a.m[4], a11 = a.m[5], a12 = a.m[6],  ty = a.m[7];
            const double a20 = a.m[8], a21 = a.m[9], a22 = a.m[10], tz = a.m[11];

            const double c00 = a11 * a22 - a12 * a21;
            const double c01 = a12 * a20 - a10 * a22;
            const double c02 = a10 * a21 - a11 * a20;

            const double det = a00 * c00 + a01 * c01 + a02 * c02;
            if (!std::isfinite(det) || std::fabs(det) < 1.0e-8)
            {
                out = Mat3x4::identity();
                return false;
            }
            const double invDet = 1.0 / det;

            const double i00 = c00 * invDet;
            const double i01 = (a02 * a21 - a01 * a22) * invDet;
            const double i02 = (a01 * a12 - a02 * a11) * invDet;

            const double i10 = c01 * invDet;
            const double i11 = (a00 * a22 - a02 * a20) * invDet;
            const double i12 = (a02 * a10 - a00 * a12) * invDet;

            const double i20 = c02 * invDet;
            const double i21 = (a01 * a20 - a00 * a21) * invDet;
            const double i22 = (a00 * a11 - a01 * a10) * invDet;

            const double itx = -(i00 * tx + i01 * ty + i02 * tz);
            const double ity = -(i10 * tx + i11 * ty + i12 * tz);
            const double itz = -(i20 * tx + i21 * ty + i22 * tz);

            out.m[0] = static_cast<float>(i00);  out.m[1] = static_cast<float>(i01);
            out.m[2] = static_cast<float>(i02);  out.m[3] = static_cast<float>(itx);
            out.m[4] = static_cast<float>(i10);  out.m[5] = static_cast<float>(i11);
            out.m[6] = static_cast<float>(i12);  out.m[7] = static_cast<float>(ity);
            out.m[8] = static_cast<float>(i20);  out.m[9] = static_cast<float>(i21);
            out.m[10] = static_cast<float>(i22); out.m[11] = static_cast<float>(itz);
            return true;
        }

        inline std::uint64_t hashUuid64(const LLUUID& id) noexcept
        {
            if (id.isNull())
            {
                return 0u;
            }
            std::uint64_t lo = 0u;
            std::uint64_t hi = 0u;
            std::memcpy(&lo, id.mData, 8u);
            std::memcpy(&hi, id.mData + 8u, 8u);
            const std::uint64_t h = (lo ^ (hi * 0x9E3779B97F4A7C15ULL)) * 0xBF58476D1CE4E5B9ULL;
            return (h != 0u) ? h : 1u;
        }

        void gatherAvatarCanonicalJointWorlds(
            LLVOAvatar* av,
            std::vector<Mat3x4>& outJointWorlds,
            std::unordered_map<const LLMatrix4*, std::uint16_t>* outMatPtrToJoint = nullptr)
        {
            outJointWorlds.clear();
            if (outMatPtrToJoint)
            {
                outMatPtrToJoint->clear();
            }
            if (!av || av->isDead())
            {
                outJointWorlds.push_back(Mat3x4::identity());
                return;
            }
            if (av->mRoot && (av->mRoot->mDirtyFlags & LLJoint::MATRIX_DIRTY) != 0)
            {
                av->mRoot->updateWorldMatrixChildren();
            }
            const auto& skeleton = av->getSkeleton();
            const S32 numBones = std::min<S32>(av->mNumBones, static_cast<S32>(skeleton.size()));
            const S32 numColEnd = av->mCollisionVolumes
                ? (av->mNumBones + av->mNumCollisionVolumes)
                : av->mNumBones;
            const std::size_t totalJoints = static_cast<std::size_t>(std::max<S32>(1, numColEnd));
            outJointWorlds.assign(totalJoints, Mat3x4::identity());

            for (S32 j = 0; j < numBones; ++j)
            {
                if (LLJoint* jt = skeleton[static_cast<std::size_t>(j)])
                {
                    outJointWorlds[static_cast<std::size_t>(j)] = mat3x4FromLLMatrix4a(jt->getWorldMatrix4a());
                    if (outMatPtrToJoint)
                    {
                        (*outMatPtrToJoint)[&jt->getWorldMatrix()] = static_cast<std::uint16_t>(j);
                    }
                }
            }
            if (av->mCollisionVolumes)
            {
                for (S32 j = av->mNumBones; j < numColEnd; ++j)
                {
                    LLJoint* jt = &av->mCollisionVolumes[j - av->mNumBones];
                    outJointWorlds[static_cast<std::size_t>(j)] = mat3x4FromLLMatrix4a(jt->getWorldMatrix4a());
                    if (outMatPtrToJoint)
                    {
                        (*outMatPtrToJoint)[&jt->getWorldMatrix()] = static_cast<std::uint16_t>(j);
                    }
                }
            }
        }

        inline std::uint16_t resolveAttachmentCanonicalJointIdx(
            const LLViewerJointAttachment* attPt,
            std::size_t maxJointCount) noexcept
        {
            if (!attPt)
            {
                return 0u;
            }
            LLJoint* cur = const_cast<LLViewerJointAttachment*>(attPt)->getParent();
            while (cur != nullptr)
            {
                const S32 jn = cur->getJointNum();
                if (jn >= 0 && static_cast<std::size_t>(jn) < maxJointCount)
                {
                    return static_cast<std::uint16_t>(jn);
                }
                cur = cur->getParent();
            }
            return 0u;
        }

        // R133: Sparse joint gather — only fetches/converts the ~35-55 canonical joints
        // actually referenced by proxy.bonePalette instead of all ~160 skeleton + collision joints!
        void gatherAvatarSparseJointWorlds(
            LLVOAvatar* av,
            const std::vector<std::uint16_t>& usedJoints,
            std::vector<Mat3x4>& outJointWorlds)
        {
            if (!av || av->isDead() || usedJoints.empty())
            {
                outJointWorlds.assign(1u, Mat3x4::identity());
                return;
            }
            if (av->mRoot && (av->mRoot->mDirtyFlags & LLJoint::MATRIX_DIRTY) != 0)
            {
                av->mRoot->updateWorldMatrixChildren();
            }
            const auto& skeleton = av->getSkeleton();
            const S32 numBones = std::min<S32>(av->mNumBones, static_cast<S32>(skeleton.size()));
            const S32 numColEnd = av->mCollisionVolumes
                ? (av->mNumBones + av->mNumCollisionVolumes)
                : av->mNumBones;
            const std::size_t needSize = static_cast<std::size_t>(usedJoints.back()) + 1u;
            if (outJointWorlds.size() < needSize)
            {
                outJointWorlds.resize(needSize, Mat3x4::identity());
            }
            for (const std::uint16_t uj : usedJoints)
            {
                const S32 j = static_cast<S32>(uj);
                if (j < numBones)
                {
                    if (LLJoint* jt = skeleton[static_cast<std::size_t>(j)])
                    {
                        outJointWorlds[static_cast<std::size_t>(j)] = mat3x4FromLLMatrix4a(jt->getWorldMatrix4a());
                    }
                    else
                    {
                        outJointWorlds[static_cast<std::size_t>(j)] = Mat3x4::identity();
                    }
                }
                else if (av->mCollisionVolumes && j >= av->mNumBones && j < numColEnd)
                {
                    LLJoint* jt = &av->mCollisionVolumes[j - av->mNumBones];
                    outJointWorlds[static_cast<std::size_t>(j)] = mat3x4FromLLMatrix4a(jt->getWorldMatrix4a());
                }
                else
                {
                    outJointWorlds[static_cast<std::size_t>(j)] = Mat3x4::identity();
                }
            }
        }

        inline std::uint64_t computeProxySparsePoseHash(
            const std::vector<std::uint16_t>& usedJoints,
            const std::vector<Mat3x4>& jointWorlds) noexcept
        {
            Fnv1a64 h{};
            h.mixU32(static_cast<std::uint32_t>(usedJoints.size()));
            for (const std::uint16_t uj : usedJoints)
            {
                if (uj < jointWorlds.size())
                {
                    const auto& jm = jointWorlds[uj].m;
                    for (int k = 0; k < 12; ++k)
                    {
                        h.mixQuantizedFloat(jm[static_cast<std::size_t>(k)], 1000.0f);
                    }
                }
            }
            return h.finish();
        }

        inline std::uint64_t computeProxyPoseHash(
            const BuiltAvatarProxy& proxy,
            const std::vector<Mat3x4>& jointWorlds) noexcept
        {
            Fnv1a64 h{};
            h.mixU32(static_cast<std::uint32_t>(proxy.bonePalette.size()));
            for (const auto& entry : proxy.bonePalette)
            {
                if (entry.canonicalJointIdx < jointWorlds.size())
                {
                    const auto& jm = jointWorlds[entry.canonicalJointIdx].m;
                    // Quantize rotation to 1e-3 and translation to 1mm to match Firedodo's pose cache stability
                    for (int k = 0; k < 12; ++k)
                    {
                        const float scale = ((k & 3) == 3) ? 1000.0f : 1000.0f;
                        h.mixQuantizedFloat(jm[static_cast<std::size_t>(k)], scale);
                    }
                }
            }
            return h.finish();
        }

        inline void unpackBindVert40To64(
            const firedodo_d3d12_compact_rigged_vb::GpuRiggedBindVertex40& src,
            GpuRiggedBindVertex64& dst) noexcept
        {
            dst.pos[0] = src.pos[0];
            dst.pos[1] = src.pos[1];
            dst.pos[2] = src.pos[2];
            dst.colorPacked = src.colorPacked; // Exact per-vertex proxyMatOffset in RG!
            firedodo_d3d12_compact_rigged_vb::decodeOctNormalSnorm16x2(src.normOctSnorm16x2, dst.norm);
            dst.jointsPacked = src.jointsPacked;
            dst.uv[0] = src.uv[0];
            dst.uv[1] = src.uv[1];
            dst.pad[0] = 0u;
            dst.pad[1] = 0u;
            firedodo_d3d12_compact_rigged_vb::decodeWeightsUnorm16x4(
                src.weightsUnorm16Lo, src.weightsUnorm16Hi, dst.weights);
        }

        inline bool computeLegacyTexMatrix2x3(
            const LLTextureEntry* te,
            std::array<float, 6>& outMat) noexcept
        {
            if (!te)
            {
                outMat = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
                return false;
            }
            const float su = te->getScaleS();
            const float sv = te->getScaleT();
            const float ou = te->getOffsetS();
            const float ov = te->getOffsetT();
            const float rot = te->getRotation();
            const bool isIdentity =
                std::fabs(su - 1.0f) < 1e-4f &&
                std::fabs(sv - 1.0f) < 1e-4f &&
                std::fabs(ou) < 1e-4f &&
                std::fabs(ov) < 1e-4f &&
                std::fabs(rot) < 1e-4f;
            if (isIdentity)
            {
                outMat = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
                return false;
            }
            const float c = std::cos(rot);
            const float s = std::sin(rot);
            // SL UV transform pivots around (0.5, 0.5):
            //   u' = (u - 0.5)*su*c - (v - 0.5)*sv*s + 0.5 + ou
            //   v' = (u - 0.5)*su*s + (v - 0.5)*sv*c + 0.5 + ov
            const float m00 = su * c;
            const float m01 = -sv * s;
            const float m02 = 0.5f + ou - 0.5f * (m00 + m01);
            const float m10 = su * s;
            const float m11 = sv * c;
            const float m12 = 0.5f + ov - 0.5f * (m10 + m11);
            outMat = {m00, m01, m02, m10, m11, m12};
            return true;
        }
        struct ProxyBuildDiagWindow
        {
            U32 windowFrames = 0u;
            U32 initEnq = 0u;
            U32 rebOutfitLate = 0u;
            U32 rebOutfitOther = 0u;
            U32 rebIncomplete = 0u;
            U32 rebCoarseLod = 0u;
            U32 skipSameHash = 0u;
            U32 skipQueueFull = 0u;
            U32 capRejected = 0u;
            U32 eventLogsInWindow = 0u;
        };
        thread_local ProxyBuildDiagWindow sProxyBuildDiagWindow{};
    } // anonymous namespace

    void SceneGBufferRecorder::maintainAnimatedAvatarProxyManagerBeginFrame()
    {
        if (!firedodo_d3d12_avatar_proxy::animatedAvatarProxyEnvEnabled())
        {
            return;
        }
        auto& mgr = firedodo_d3d12_avatar_proxy::AnimatedAvatarProxyManager::instance();
        mgr.invalidateGpuArenaUploadsMainThread(sRiggedBindArenaGeneration);

        auto retireLodFn = [&](const firedodo_d3d12_avatar_proxy::ProxyLodGpuUploadState& lg) noexcept {
            if (!lg.uploaded || lg.arenaGeneration != sRiggedBindArenaGeneration)
            {
                return;
            }
            if (lg.arenaVertCount > 0u)
            {
                sRiggedBindFreeVertSpans.push_back(RetiredRiggedArenaSpan{lg.arenaBaseVert, lg.arenaVertCount, frameNum});
                sRiggedBindArenaDeadVerts += lg.arenaVertCount;
            }
            if (lg.arenaIdxCount > 0u)
            {
                sRiggedBindFreeIdxSpans.push_back(RetiredRiggedArenaSpan{lg.arenaFirstIdx, lg.arenaIdxCount, frameNum});
                sRiggedBindArenaDeadIndices += lg.arenaIdxCount;
            }
            if (lg.persistentSkinnedBaseVert != 0xFFFFFFFFu && lg.persistentSkinnedVertCap > 0u)
            {
                sSkinnedOutputFreeSpans.push_back(
                    RetiredRiggedArenaSpan{lg.persistentSkinnedBaseVert, lg.persistentSkinnedVertCap, frameNum});
                sSkinnedOutputArenaDeadVerts += lg.persistentSkinnedVertCap;
            }
        };
        mgr.pollCompletedBuildsMainThread(frameNum, retireLodFn);
    }

    void SceneGBufferRecorder::maintainAnimatedAvatarProxyManagerEndFrame(
        U32 frameProxyDraws,
        U32 frameProxyVerts,
        U32 frameProxyTris)
    {
        if (!firedodo_d3d12_avatar_proxy::animatedAvatarProxyEnvEnabled())
        {
            return;
        }
        auto& mgr = firedodo_d3d12_avatar_proxy::AnimatedAvatarProxyManager::instance();
        auto retireLodFn = [&](const firedodo_d3d12_avatar_proxy::ProxyLodGpuUploadState& lg) noexcept {
            if (!lg.uploaded || lg.arenaGeneration != sRiggedBindArenaGeneration)
            {
                return;
            }
            if (lg.arenaVertCount > 0u)
            {
                sRiggedBindFreeVertSpans.push_back(RetiredRiggedArenaSpan{lg.arenaBaseVert, lg.arenaVertCount, frameNum});
                sRiggedBindArenaDeadVerts += lg.arenaVertCount;
            }
            if (lg.arenaIdxCount > 0u)
            {
                sRiggedBindFreeIdxSpans.push_back(RetiredRiggedArenaSpan{lg.arenaFirstIdx, lg.arenaIdxCount, frameNum});
                sRiggedBindArenaDeadIndices += lg.arenaIdxCount;
            }
            if (lg.persistentSkinnedBaseVert != 0xFFFFFFFFu && lg.persistentSkinnedVertCap > 0u)
            {
                sSkinnedOutputFreeSpans.push_back(
                    RetiredRiggedArenaSpan{lg.persistentSkinnedBaseVert, lg.persistentSkinnedVertCap, frameNum});
                sSkinnedOutputArenaDeadVerts += lg.persistentSkinnedVertCap;
            }
        };
        mgr.pruneStaleEntriesMainThread(frameNum, 900u, retireLodFn);
        auto& tel = firedodo_d3d12_avatar_proxy::avatarProxyTelemetry();
        tel.proxyDrawsLastFrame.store(frameProxyDraws, std::memory_order_relaxed);
        tel.proxyVertsLastFrame.store(frameProxyVerts, std::memory_order_relaxed);
        tel.proxyTrisLastFrame.store(frameProxyTris, std::memory_order_relaxed);
        if (!gHeadlessClient)
        {
            ++sProxyBuildDiagWindow.windowFrames;
            if ((frameNum % 300u) == 0u)
            {
                const auto& dw = sProxyBuildDiagWindow;
                const bool anyActivity =
                    (dw.initEnq | dw.rebOutfitLate | dw.rebOutfitOther | dw.rebIncomplete |
                     dw.rebCoarseLod | dw.skipSameHash | dw.skipQueueFull | dw.capRejected) != 0u;
                if (anyActivity)
                {
                    LL_INFOS("Firedodo") << "[D3D12ProxyBuildDiag] frame=" << frameNum
                        << " winFrames=" << dw.windowFrames
                        << " initEnq=" << dw.initEnq
                        << " reb(outfitLate=" << dw.rebOutfitLate
                        << ",outfitOther=" << dw.rebOutfitOther
                        << ",incompleteVbo=" << dw.rebIncomplete
                        << ",coarseLod=" << dw.rebCoarseLod << ")"
                        << " skip(sameHash=" << dw.skipSameHash
                        << ",queueFull=" << dw.skipQueueFull << ")"
                        << " capRej=" << dw.capRejected
                        << LL_ENDL;
                }
                sProxyBuildDiagWindow = ProxyBuildDiagWindow{};
            }
        }
    }

    bool SceneGBufferRecorder::tryHarvestOrScheduleAnimatedAvatarProxy(
        FrameAvatarDecisionEntry& dec,
        const AvatarAttachmentRange& attachments,
        U32& proxyCapturesThisFrame,
        U32& frameProxyDraws,
        U32& frameProxyVerts,
        U32& frameProxyTris)
    {
        if ((!dec.useAnimatedProxy && !dec.proxyCrossfadeActive) ||
            dec.avatarp == nullptr || dec.avatarp->isDead() || dec.avLocalId == 0u)
        {
            return false;
        }

        using namespace firedodo_d3d12_avatar_proxy;
        using namespace firedodo_d3d12_cutover;

        const bool crossfadeEmitOnly = dec.proxyCrossfadeActive && !dec.useAnimatedProxy;
        LLVOAvatar* avatarp = dec.avatarp;
        auto& mgr = AnimatedAvatarProxyManager::instance();
        AvatarProxyRuntimeEntry* entry = mgr.lookupOrCreateEntryMainThread(
            dec.avLocalId, frameNum, !crossfadeEmitOnly);
        if (!entry || (crossfadeEmitOnly && (entry->readyProxy == nullptr || entry->readyProxy->materialCount == 0u)))
        {
            return false;
        }

        const U32 proxyTexGoalDim = firedodoComputeFastReplayAvatarGoalDim(false, false, dec.distSq);
        const float proxyMinVsize = static_cast<float>(proxyTexGoalDim) * static_cast<float>(proxyTexGoalDim);
        const auto& allAttPoints = sceneCrowdPrepassTlsState().frameActiveAvatarAttachmentPoints;
        const std::span<LLViewerJointAttachment* const> avAttPoints =
            (attachments.firstPoint + attachments.pointCount <= allAttPoints.size())
                ? std::span<LLViewerJointAttachment* const>(
                      allAttPoints.data() + attachments.firstPoint, attachments.pointCount)
                : std::span<LLViewerJointAttachment* const>{};

        // R133: O(1) outfitSig fast-path — only walk attachment roots when attachmentDirtyEpoch
        // or rootCount actually changed (zero pointer chases on steady proxy frames!).
        std::uint64_t outfitSig = entry->cachedOutfitSig;
        if (outfitSig == 0u ||
            dec.attachmentDirtyEpoch != entry->lastCheckedDirtyEpoch ||
            static_cast<U32>(attachments.rootCount) != entry->lastCheckedRootCount)
        {
            Fnv1a64 oh{};
            oh.mixU32(static_cast<U32>(attachments.rootCount));
            oh.mixU32(static_cast<U32>(avAttPoints.size()));
            for (const LLViewerJointAttachment* attPt : avAttPoints)
            {
                if (!attPt) continue;
                for (const LLPointer<LLViewerObject>& attRoot : attPt->mAttachedObjects)
                {
                    if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment() ||
                        attRoot->isAnimatedObject())
                    {
                        continue;
                    }
                    if (attRoot->getPCode() == LL_PCODE_VOLUME &&
                        static_cast<const LLVOVolume*>(attRoot.get())->getControlAvatar() != nullptr)
                    {
                        continue;
                    }
                    oh.mixU32(static_cast<U32>(attRoot->getLocalID()));
                    oh.mixU32(static_cast<U32>(attRoot->getChildren().size()));
                }
            }
            outfitSig = oh.finish();
            if (outfitSig == 0u) outfitSig = 1u;
            if (entry->readyProxy == nullptr &&
                (static_cast<U32>(attachments.rootCount) > entry->lastCheckedRootCount ||
                 dec.attachmentDirtyEpoch != entry->lastCheckedDirtyEpoch))
            {
                // Attachments arrived or dirtied for an unbuilt proxy: retry immediately.
                entry->initialCaptureFailStreak = 0u;
                entry->zeroRootInitialWaitAttempts = 0u;
            }
            if (entry->lastCapturedOutfitSig != 0u && outfitSig != entry->cachedOutfitSig)
            {
                entry->lastOutfitChangeObservedFrame = frameNum;
                if (entry->firstOutfitChangePendingFrame == 0u && outfitSig != entry->lastCapturedOutfitSig)
                {
                    entry->firstOutfitChangePendingFrame = frameNum;
                }
            }
            if (entry->lastCapturedOutfitSig != 0u && outfitSig == entry->lastCapturedOutfitSig)
            {
                entry->firstOutfitChangePendingFrame = 0u;
            }
            entry->cachedOutfitSig = outfitSig;
            entry->lastCheckedDirtyEpoch = dec.attachmentDirtyEpoch;
            entry->lastCheckedRootCount = static_cast<U32>(attachments.rootCount);
        }

        const bool curPendingMeshes = avatarp->hasPendingAttachedMeshes();
        if (entry->readyProxy == nullptr && entry->lastCheckedPendingMeshes && !curPendingMeshes)
        {
            // Pending attached meshes just finished downloading: clear initial backoff immediately.
            entry->initialCaptureFailStreak = 0u;
            entry->zeroRootInitialWaitAttempts = 0u;
        }
        entry->lastCheckedPendingMeshes = curPendingMeshes;

        // Determine if we should capture/refresh source geometry & materials this frame.
        // Defer bare 0-attachment initial builds (roots==0) for up to 60 frames (~2-3 s) or while
        // attached meshes are still pending so SL attachments arrive BEFORE the first build instead
        // of building a bare classic proxy and immediately rebuilding outfit-late (roots=0 -> 14+).
        bool zeroRootPreDefer = false;
        if (entry->readyProxy == nullptr && !entry->buildInFlight)
        {
            if (attachments.rootCount > 0u)
            {
                entry->firstZeroRootDeferFrame = 0u;
                entry->zeroRootInitialWaitAttempts = 0u;
            }
            else
            {
                if (entry->firstZeroRootDeferFrame == 0u)
                {
                    entry->firstZeroRootDeferFrame = frameNum;
                }
                const U32 zeroRootWaitFrames =
                    (frameNum >= entry->firstZeroRootDeferFrame)
                        ? (frameNum - entry->firstZeroRootDeferFrame)
                        : 0u;
                zeroRootPreDefer =
                    curPendingMeshes || (zeroRootWaitFrames < 60u);
            }
        }
        // Exponential backoff on failed/empty initial proxy captures (6->15->30->60->120->300f)
        // prevents a permanently invisible/broken avatar from walking all attachments every 6 frames.
        // Cap cooldown at 30f while attached meshes are actively downloading so newly arrived
        // avatars never stay invisible for 10+ seconds.
        static constexpr std::array<U32, 6> kInitialBuildBackoffFrames{6u, 15u, 30u, 60u, 120u, 300u};
        U32 initBuildCooldown = kInitialBuildBackoffFrames[std::min<std::size_t>(
            static_cast<std::size_t>(entry->initialCaptureFailStreak),
            kInitialBuildBackoffFrames.size() - 1u)];
        if (curPendingMeshes && initBuildCooldown > 30u)
        {
            initBuildCooldown = 30u;
        }
        const bool needInitialBuild =
            !crossfadeEmitOnly &&
            !dec.proxyCrossfadeActive &&
            !zeroRootPreDefer &&
            (entry->readyProxy == nullptr) &&
            !entry->buildInFlight &&
            (entry->lastCaptureAttemptFrame == 0u || frameNum >= entry->lastCaptureAttemptFrame + initBuildCooldown);
        // Debounce non-initial proxy rebuilds so streaming SL club outfits settle into one clean
        // rebuild instead of triggering 6-18 consecutive rebuilds (every 12-25f) and RiggedArena churn.
        static constexpr std::array<U32, 4> kIncompleteUpgradeBackoffFrames{90u, 150u, 240u, 360u};
        const std::size_t incompleteBackoffIdx = std::min<std::size_t>(
            static_cast<std::size_t>(entry->incompleteRebuildRetries) +
                static_cast<std::size_t>(entry->incompleteUpgradeCount),
            kIncompleteUpgradeBackoffFrames.size() - 1u);
        const U32 incompleteUpgradeCooldown = kIncompleteUpgradeBackoffFrames[incompleteBackoffIdx];
        constexpr std::uint8_t kMaxIncompleteUpgradeRebuilds = 3u;
        const bool needIncompleteUpgrade =
            !crossfadeEmitOnly &&
            !dec.proxyCrossfadeActive &&
            (entry->readyProxy != nullptr) &&
            entry->builtWithIncompleteVbos &&
            (entry->incompleteUpgradeCount < kMaxIncompleteUpgradeRebuilds) &&
            !entry->buildInFlight &&
            !isCameraMovingForBudget &&
            (frameNum >= entry->lastCaptureAttemptFrame + incompleteUpgradeCooldown);
        // Late SL attachments stream in over 1-3 seconds; wait for outfitSig to stay quiet for
        // 60 frames (~2 s) or cap wait at 240 frames from the FIRST observed change in this burst
        // (not from an old initial capture) so streaming roots consolidate into ONE rebuild.
        const bool lateAttachmentsArrived =
            (static_cast<U32>(attachments.rootCount) > entry->lastCapturedRootCount);
        const U32 outfitChangedCooldown = lateAttachmentsArrived ? 90u : 180u;
        const bool outfitChangeQuietSettled =
            (entry->lastOutfitChangeObservedFrame == 0u) ||
            (frameNum < entry->lastOutfitChangeObservedFrame) ||
            ((frameNum - entry->lastOutfitChangeObservedFrame) >= 60u);
        const bool outfitChangeBurstMaxWaited =
            (entry->firstOutfitChangePendingFrame != 0u) &&
            (frameNum >= entry->firstOutfitChangePendingFrame) &&
            ((frameNum - entry->firstOutfitChangePendingFrame) >= 240u);
        const bool outfitChangeSettled = outfitChangeQuietSettled || outfitChangeBurstMaxWaited;
        const bool outfitChanged =
            !crossfadeEmitOnly &&
            !dec.proxyCrossfadeActive &&
            (entry->readyProxy != nullptr) &&
            !entry->buildInFlight &&
            (entry->lastCapturedOutfitSig != 0u) &&
            (outfitSig != entry->lastCapturedOutfitSig) &&
            outfitChangeSettled &&
            (frameNum >= entry->lastCaptureAttemptFrame + outfitChangedCooldown);
        // Cap proxy coarse-LOD attachment wakes to 1 avatar/frame and settle 30 frames before
        // re-capturing, with a hard cap of 2 coarse-LOD upgrades per avatar.
        static thread_local U32 sLastProxyCoarseWakeFrame = 0xFFFFFFFFu;
        constexpr std::uint8_t kMaxCoarseLodUpgradeRebuilds = 2u;
        if (entry->readyProxy != nullptr &&
            entry->builtWithCoarseSourceLod &&
            (entry->coarseLodUpgradeCount < kMaxCoarseLodUpgradeRebuilds) &&
            !entry->buildInFlight &&
            !isCameraMovingForBudget &&
            !dec.proxyDiscoveryHold &&
            !dec.proxyCrossfadeActive &&
            dec.distMeters <= 11.0f &&
            sLastProxyCoarseWakeFrame != frameNum &&
            (entry->lastCoarseSourceUpgradeWakeFrame == 0u ||
             frameNum < entry->lastCoarseSourceUpgradeWakeFrame ||
             (frameNum - entry->lastCoarseSourceUpgradeWakeFrame) >= 240u))
        {
            sLastProxyCoarseWakeFrame = frameNum;
            entry->lastCoarseSourceUpgradeWakeFrame = frameNum;
            avatarp->noteD3D12Near3D();
            avatarp->upgradeNearD3D12CoarseRiggedAttachments(dec.distMeters);
        }
        const bool coarseLodWakeSettled =
            (entry->lastCoarseSourceUpgradeWakeFrame == 0u) ||
            (frameNum < entry->lastCoarseSourceUpgradeWakeFrame) ||
            ((frameNum - entry->lastCoarseSourceUpgradeWakeFrame) >= 30u);
        const bool needCoarseLodUpgrade =
            (entry->readyProxy != nullptr) &&
            entry->builtWithCoarseSourceLod &&
            (entry->coarseLodUpgradeCount < kMaxCoarseLodUpgradeRebuilds) &&
            !entry->buildInFlight &&
            !isCameraMovingForBudget &&
            !dec.proxyDiscoveryHold &&
            !dec.proxyCrossfadeActive &&
            (dec.distMeters <= 11.0f) &&
            coarseLodWakeSettled &&
            (entry->coarseLodUpgradeRetries < 2u) &&
            (frameNum >= entry->lastCaptureAttemptFrame + 180u);
        U32 matRefreshInterval = 600u;
        if (entry->hasUnreadyOrStaleTex)
        {
            static constexpr std::array<U32, 5> kUnreadyBackoffIntervals{30u, 60u, 120u, 240u, 600u};
            const std::size_t bi = std::min<std::size_t>(
                static_cast<std::size_t>(entry->consecutiveUnreadyMatRefreshes),
                kUnreadyBackoffIntervals.size() - 1u);
            matRefreshInterval = kUnreadyBackoffIntervals[bi];
        }
        static thread_local U32 sProxyMatRefreshBudgetFrame = 0xFFFFFFFFu;
        static thread_local U32 sProxyMatRefreshesThisFrame = 0u;
        if (sProxyMatRefreshBudgetFrame != frameNum)
        {
            sProxyMatRefreshBudgetFrame = frameNum;
            sProxyMatRefreshesThisFrame = 0u;
        }
        const bool matCountMismatch =
            (entry->readyProxy != nullptr) &&
            (entry->cachedMatDraws.size() != entry->readyProxy->materialCount);
        const bool matDirtyEpochChanged =
            (entry->readyProxy != nullptr) &&
            (entry->lastMatRefreshFrame != 0u) &&
            (dec.attachmentDirtyEpoch != entry->lastMatRefreshDirtyEpoch) &&
            (frameNum >= entry->lastMatRefreshFrame + 15u);
        const bool matPeriodicDue =
            (entry->readyProxy != nullptr) &&
            (frameNum > entry->lastMatRefreshFrame) &&
            ((frameNum - entry->lastMatRefreshFrame) >= matRefreshInterval);
        const bool needMatRefresh =
            matCountMismatch ||
            ((matDirtyEpochChanged || matPeriodicDue) && sProxyMatRefreshesThisFrame < 6u);
        if (needMatRefresh && !matCountMismatch)
        {
            ++sProxyMatRefreshesThisFrame;
        }

        static thread_local std::vector<Mat3x4> sJointWorlds;
        static thread_local std::unordered_map<const LLMatrix4*, std::uint16_t> sJointMatPtrMap;
        bool gatheredJoints = false;

        auto ensureJointsGathered = [&](bool needPtrMap) {
            if (!gatheredJoints || (needPtrMap && sJointMatPtrMap.empty()))
            {
                gatherAvatarCanonicalJointWorlds(avatarp, sJointWorlds, needPtrMap ? &sJointMatPtrMap : nullptr);
                gatheredJoints = true;
            }
        };

        auto isBakedBodySkinUuid = [](const LLUUID& id) noexcept -> bool {
            if (id.isNull() ||
                !LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::isBakedImageId(id))
            {
                return false;
            }
            const auto bakedIdx =
                LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::assetIdToBakedTextureIndex(id);
            return bakedIdx != LLAvatarAppearanceDefines::BAKED_EYES &&
                   bakedIdx != LLAvatarAppearanceDefines::BAKED_HAIR &&
                   bakedIdx != LLAvatarAppearanceDefines::BAKED_NUM_INDICES;
        };
        auto skinClassOfTexId = [](const LLUUID& id) noexcept -> firedodo_d3d12_skin_class::SkinClass {
            const bool isBake = id.notNull() &&
                LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::isBakedImageId(id);
            return firedodo_d3d12_skin_class::classOfTexture(
                isBake
                    ? static_cast<int>(
                          LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::assetIdToBakedTextureIndex(id))
                    : firedodo_d3d12_skin_class::kNoBake);
        };

        auto extractAttachmentFaceMaterial = [&](
            const LLViewerObject* obj,
            const LLFace* face,
            S32 faceIdx,
            std::uint64_t sourceFaceId,
            bool isRiggedObj,
            bool isRigidEmitterOrLight,
            bool isNonMeshPrim,
            ProxyFaceMaterialDesc& outDesc,
            ProxyCachedMatSlot& outSlot,
            bool& outIsBodySkin,
            bool& outDeferredUnreadyAlpha) -> bool
        {
            outIsBodySkin = false;
            outDeferredUnreadyAlpha = false;
            const LLTextureEntry* te = face ? face->getTextureEntry() : nullptr;
            if (!te && obj != nullptr)
            {
                const S32 rawTe = face ? face->getTEOffset() : faceIdx;
                const U8 teIdx = (rawTe >= 0 && rawTe < static_cast<S32>(obj->getNumTEs()))
                    ? static_cast<U8>(rawTe)
                    : static_cast<U8>(faceIdx);
                te = obj->getTE(teIdx);
            }

            const LLGLTFMaterial* rawGm = te
                ? sanitizeLiveGltfMat(te->getGLTFRenderMaterial() ? te->getGLTFRenderMaterial() : te->getGLTFMaterial())
                : nullptr;
            const LLFetchedGLTFMaterial* fetchedGm = (te && te->getGLTFRenderMaterial())
                ? dynamic_cast<const LLFetchedGLTFMaterial*>(sanitizeLiveGltfMat(te->getGLTFRenderMaterial()))
                : nullptr;

            // Strip alpha-hidden faces (BOM alpha cuts / hidden body zones / IMG_INVISIBLE / IMG_TRANSPARENT /
            // TEX_INVISIPRIM / UIImgInvisibleUUID) so invisible avatar AO/emitter/face-light cubes and pyramids
            // are never baked into proxies.
            if (rawGm != nullptr)
            {
                const bool pbrIsMask = (rawGm->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_MASK);
                const bool pbrIsBlend = (rawGm->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND);
                if (pbrIsBlend && rawGm->mBaseColor.mV[3] < 0.004f)
                {
                    return false;
                }
                if (pbrIsMask && rawGm->mBaseColor.mV[3] < std::clamp(rawGm->mAlphaCutoff, 0.01f, 0.99f))
                {
                    return false;
                }
                if ((pbrIsMask || pbrIsBlend) &&
                    (isBuiltInInvisibleTexId(rawGm->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR]) ||
                     (fetchedGm && isBuiltInInvisibleTexture(fetchedGm->mBaseColorTexture.get()))))
                {
                    return false;
                }
            }
            else
            {
                const float alphaVal = te
                    ? te->getColor().mV[3]
                    : (face ? face->getFaceColor().mV[3] : 1.0f);
                if (alphaVal < 0.004f)
                {
                    return false;
                }
                const LLMaterial* preLegacyMat = te ? te->getMaterialParams().get() : nullptr;
                const U8 preAlphaMode = preLegacyMat
                    ? preLegacyMat->getDiffuseAlphaMode()
                    : LLMaterial::DIFFUSE_ALPHA_MODE_DEFAULT;
                const bool preUsesAlpha = (preAlphaMode != LLMaterial::DIFFUSE_ALPHA_MODE_NONE);
                if (const LLViewerTexture* pt = face ? face->getTexture() : nullptr)
                {
                    if (pt->getID() == IMG_INVISIBLE ||
                        (preUsesAlpha && isBuiltInInvisibleTexture(pt)))
                    {
                        return false;
                    }
                }
                if (te != nullptr)
                {
                    const LLUUID& teId = te->getID();
                    if (teId == IMG_INVISIBLE ||
                        (preUsesAlpha && isBuiltInInvisibleTexId(teId)))
                    {
                        return false;
                    }
                }
            }

            outDesc = ProxyFaceMaterialDesc{};
            outDesc.sourceFaceId = sourceFaceId;
            outSlot = ProxyCachedMatSlot{};
            D3D12NativeMeshDrawItem& outDraw = outSlot.draw;
            outDraw = D3D12NativeMeshDrawItem{};
            outDraw.drawId = dec.avLocalId;
            outDraw.useStaticArena = false;
            outDraw.materialFlags = kFiredodoGpuSkinnedArenaFlag | 128u;

            const U32 savedGoal = texResolverPtr->activeDrawScreenGoalDim;
            const std::uint8_t savedOwner = texResolverPtr->activeDrawOwnerBit;
            texResolverPtr->activeDrawScreenGoalDim = proxyTexGoalDim;
            texResolverPtr->activeDrawOwnerBit = kWorldTexOwnerBitOtherAvatar;

            auto resolveGltfTexByRole = [&](
                const LLPointer<LLViewerFetchedTexture>* fetchedPtr,
                LLGLTFMaterial::TextureInfo roleIdx,
                bool isNormal,
                bool needAlpha,
                U32 fallbackSlot,
                U64& outKey) -> U32
            {
                LLViewerTexture* tex = (fetchedPtr && fetchedPtr->notNull()) ? fetchedPtr->get() : nullptr;
                LLPointer<LLViewerFetchedTexture> fetchedHold;
                const LLUUID& id = rawGm->mTextureId[roleIdx];
                if (!tex && id.notNull())
                {
                    if (LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::isBakedImageId(id))
                    {
                        tex = avatarp->getBakedTexture(
                            LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::assetIdToBakedTextureIndex(id));
                    }
                    if (!tex)
                    {
                        fetchedHold = LLViewerTextureManager::getFetchedTexture(
                            id, FTT_DEFAULT, true, LLGLTexture::BOOST_NONE, LLViewerTexture::LOD_TEXTURE);
                        tex = fetchedHold.get();
                    }
                }
                if (!tex)
                {
                    outKey = hashUuid64(id);
                    return fallbackSlot;
                }
                const U32 slot = resolveWorldTextureSrvSlot(tex, fallbackSlot, false, proxyTexGoalDim, isNormal, needAlpha);
                outKey = worldTextureKeyForTex(tex);
                refreshWorldTextureStats(tex, proxyMinVsize, slot, isNormal);
                if (firedodoIsWorldTexSrvSlot(slot) && outKey != 0u)
                {
                    harvestedTextureKeys.note(slot, outKey);
                    noteWorldTexSrvSlotDemand(nativeCutoverState(), slot, kWorldTexOwnerBitOtherAvatar, proxyTexGoalDim);
                }
                return slot;
            };

            static LLCachedControl<bool> proxyRenderGlowCtrl(gSavedSettings, "RenderGlow", true);
            const bool proxyGlowFeatureEnabled =
                static_cast<bool>(proxyRenderGlowCtrl) && LLPipeline::sRenderGlow;
            const float proxyGlow01 =
                (proxyGlowFeatureEnabled && te != nullptr && std::isfinite(te->getGlow()))
                    ? std::clamp(te->getGlow(), 0.0f, 1.0f)
                    : 0.0f;
            const bool proxyHasGlow = (proxyGlow01 > 1e-4f);
            const float proxyHdrGlowEmissive = proxyHasGlow
                ? (proxyGlow01 * (1.20f + proxyGlow01 * 1.80f))
                : 0.0f;

            if (rawGm != nullptr)
            {
                outDraw.materialFlags |= 32u; // PBR glTF flag
                if (rawGm->mDoubleSided)
                {
                    outDraw.materialFlags |= 256u;
                }
                if (rawGm->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_OCCLUSION].notNull())
                {
                    outDraw.materialFlags |= 64u;
                }
                const bool isMask = (rawGm->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_MASK);
                const bool isBlend = (rawGm->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND);

                outSlot.wantsBaseColorTex = rawGm->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR].notNull();
                outIsBodySkin = isBakedBodySkinUuid(rawGm->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR]);
                outDraw.skinClass = skinClassOfTexId(rawGm->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR]);
                if (outDraw.skinClass == firedodo_d3d12_skin_class::SkinClass::NotSkin && te != nullptr)
                {
                    outDraw.skinClass = skinClassOfTexId(te->getID()); // a PBR material worn on a body part
                }
                outDesc.baseColorSlot = resolveGltfTexByRole(
                    fetchedGm ? &fetchedGm->mBaseColorTexture : nullptr,
                    LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR,
                    false, isMask || isBlend, 2u, outDesc.baseColorTexKey);
                if ((isMask || isBlend) &&
                    firedodoIsWorldTexSrvSlot(outDesc.baseColorSlot) &&
                    outDesc.baseColorTexKey != 0u &&
                    texSlotIsFullyTransparentByKey(outDesc.baseColorSlot, outDesc.baseColorTexKey))
                {
                    texResolverPtr->activeDrawOwnerBit = savedOwner;
                    texResolverPtr->activeDrawScreenGoalDim = savedGoal;
                    return false;
                }
                if ((isMask || isBlend) &&
                    isRigidEmitterOrLight && !proxyHasGlow &&
                    outSlot.wantsBaseColorTex && !firedodoIsWorldTexSrvSlot(outDesc.baseColorSlot))
                {
                    outDeferredUnreadyAlpha = true;
                    texResolverPtr->activeDrawOwnerBit = savedOwner;
                    texResolverPtr->activeDrawScreenGoalDim = savedGoal;
                    return false;
                }
                outDesc.normalSlot = resolveGltfTexByRole(
                    fetchedGm ? &fetchedGm->mNormalTexture : nullptr,
                    LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL,
                    true, false, 0u, outDesc.normalTexKey);
                outDesc.ormSlot = resolveGltfTexByRole(
                    fetchedGm ? &fetchedGm->mMetallicRoughnessTexture : nullptr,
                    LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS,
                    false, false, 0u, outDesc.ormTexKey);
                outDesc.emissiveSlot = resolveGltfTexByRole(
                    fetchedGm ? &fetchedGm->mEmissiveTexture : nullptr,
                    LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE,
                    false, false, 0u, outDesc.emissiveTexKey);

                if (outDesc.normalSlot != 0u) outDraw.materialFlags |= 1u;
                // Paket H: Do NOT set bit 4096u on PBR ORM draws — if boundOrmSlot clears during
                // streaming, bit 4096u without bit 2u forces metallic=0 and kills glossy reflectivity!
                if (outDesc.ormSlot != 0u) outDraw.materialFlags |= 2u;
                if (outDesc.emissiveSlot != 0u) outDraw.materialFlags |= 4u;

                outDesc.baseColorFactor = {
                    rawGm->mBaseColor.mV[0], rawGm->mBaseColor.mV[1],
                    rawGm->mBaseColor.mV[2],
                    (!isMask && !isBlend) ? 1.0f : std::clamp(rawGm->mBaseColor.mV[3], 0.0f, 1.0f)};

                const float em0 = std::isfinite(rawGm->mEmissiveColor.mV[0])
                    ? std::clamp(rawGm->mEmissiveColor.mV[0], 0.0f, 64.0f) : 0.0f;
                const float em1 = std::isfinite(rawGm->mEmissiveColor.mV[1])
                    ? std::clamp(rawGm->mEmissiveColor.mV[1], 0.0f, 64.0f) : 0.0f;
                const float em2 = std::isfinite(rawGm->mEmissiveColor.mV[2])
                    ? std::clamp(rawGm->mEmissiveColor.mV[2], 0.0f, 64.0f) : 0.0f;
                const bool hasAuthoredEmissiveTex =
                    (fetchedGm && fetchedGm->mEmissiveTexture.notNull()) ||
                    rawGm->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE].notNull();
                float pbrEmissiveParam = std::max({em0, em1, em2});
                // Paket H: Match Full-3D pbrEmissiveRgb.w semantics (2.0f = multiply by emissive texture,
                // 1.0f = uniform factor only when NO emissive texture is authored). Hardcoding 1.0f
                // caused glossy black PBR outfits with mEmissiveColor=(1,1,1) + dark emissive map to
                // blow out to solid pure white (#FFFFFF) the instant they switched to an Animated Proxy!
                if (pbrEmissiveParam > 1e-4f || hasAuthoredEmissiveTex)
                {
                    outDesc.pbrEmissiveRgb = {em0, em1, em2, hasAuthoredEmissiveTex ? 2.0f : 1.0f};
                    if (proxyHasGlow)
                    {
                        pbrEmissiveParam = std::max(pbrEmissiveParam, proxyHdrGlowEmissive);
                        outDraw.materialFlags |= 1024u;
                    }
                }
                else if (proxyHasGlow)
                {
                    const bool hasBaseTex =
                        (fetchedGm && fetchedGm->mBaseColorTexture.notNull()) ||
                        rawGm->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR].notNull();
                    const float br = std::isfinite(rawGm->mBaseColor.mV[0]) ? std::clamp(rawGm->mBaseColor.mV[0], 0.08f, 4.0f) : 1.0f;
                    const float bg = std::isfinite(rawGm->mBaseColor.mV[1]) ? std::clamp(rawGm->mBaseColor.mV[1], 0.08f, 4.0f) : 1.0f;
                    const float bb = std::isfinite(rawGm->mBaseColor.mV[2]) ? std::clamp(rawGm->mBaseColor.mV[2], 0.08f, 4.0f) : 1.0f;
                    pbrEmissiveParam = proxyHdrGlowEmissive;
                    outDesc.pbrEmissiveRgb = {
                        br * proxyHdrGlowEmissive,
                        bg * proxyHdrGlowEmissive,
                        bb * proxyHdrGlowEmissive,
                        hasBaseTex ? 3.0f : 4.0f};
                    outDraw.materialFlags |= 1024u;
                }
                else
                {
                    outDesc.pbrEmissiveRgb = {0.0f, 0.0f, 0.0f, 0.0f};
                }

                outDesc.materialParams = {
                    std::clamp(rawGm->mRoughnessFactor, 0.0f, 1.0f),
                    std::clamp(rawGm->mMetallicFactor, 0.0f, 1.0f),
                    pbrEmissiveParam,
                    0.0f};

                // Preserve non-identity glTF UV texture transform / face texture matrix for tiled PBR fabrics
                const U32 primaryTfCh =
                    rawGm->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR].notNull()
                        ? LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR
                        : (rawGm->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL].notNull()
                               ? LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL
                               : (rawGm->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS].notNull()
                                      ? LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS
                                      : LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR));
                const auto& baseTf = rawGm->mTextureTransform[primaryTfCh];
                const bool hasGltfUvTf =
                    std::fabs(baseTf.mRotation) > 1e-5f ||
                    std::fabs(baseTf.mScale.mV[0] - 1.0f) > 1e-5f ||
                    std::fabs(baseTf.mScale.mV[1] - 1.0f) > 1e-5f ||
                    std::fabs(baseTf.mOffset.mV[0]) > 1e-5f ||
                    std::fabs(baseTf.mOffset.mV[1]) > 1e-5f;
                const F32* faceTexMatPtr = (face && face->mTextureMatrix)
                    ? &face->mTextureMatrix->mMatrix[0][0]
                    : nullptr;
                if (hasGltfUvTf || faceTexMatPtr != nullptr)
                {
                    outDesc.texMatrix2x3 = extractGpuTexMatrix2x3(
                        faceTexMatPtr,
                        hasGltfUvTf,
                        baseTf.mScale.mV[0],
                        baseTf.mScale.mV[1],
                        baseTf.mRotation,
                        baseTf.mOffset.mV[0],
                        baseTf.mOffset.mV[1]);
                    outDesc.hasTexMatrix2x3 = true;
                    outDraw.materialFlags |= kMatFlagHasTexMatrix2x3;
                }

                if (isMask)
                {
                    outDesc.bucket = ProxyDrawBucket::AlphaMaskOrHashedHair;
                    outDesc.alphaCutoff = std::clamp(rawGm->mAlphaCutoff, 0.01f, 0.99f);
                    outDraw.pipelineKind = 1u;
                    outDraw.materialFlags |= kPbrAuthoredMask;
                }
                else if (isBlend)
                {
                    outDesc.bucket = ProxyDrawBucket::AlphaBlend;
                    outDesc.alphaCutoff = 0.01f;
                    outDesc.useHashedAlpha = true;
                    outDraw.pipelineKind = 2u;
                    outDraw.blendMode = kFiredodoBlendAlphaInvSrcAlpha;
                }
                else
                {
                    outDesc.bucket = ProxyDrawBucket::Opaque;
                    outDesc.alphaCutoff = 0.0f;
                    outDraw.pipelineKind = 0u;
                }
            }
            else
            {
                // R131: Resolve BOM baked textures FIRST on legacy mesh bodies/heads (Maitreya, Legacy, Lelutka),
                // then fall back to face->getTexture() and LLViewerTextureManager::getFetchedTexture() so SL
                // actively downloads/streams distant avatar textures instead of leaving them null/grey.
                LLViewerTexture* diffTex = nullptr;
                LLPointer<LLViewerFetchedTexture> diffFetchedHold;
                const bool teHasBakedId = (te && te->getID().notNull() &&
                    LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::isBakedImageId(te->getID()));
                if (te)
                {
                    outDraw.skinClass = skinClassOfTexId(te->getID());
                }
                if (teHasBakedId)
                {
                    outIsBodySkin = isBakedBodySkinUuid(te->getID());
                    diffTex = avatarp->getBakedTexture(
                        LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::assetIdToBakedTextureIndex(te->getID()));
                }
                if (!diffTex && face != nullptr)
                {
                    diffTex = face->getTexture();
                }
                if (!diffTex && te && te->getID().notNull() &&
                    !teHasBakedId &&
                    te->getID() != IMG_DEFAULT && !isBuiltInInvisibleTexId(te->getID()) && te->getID() != IMG_WHITE)
                {
                    diffFetchedHold = LLViewerTextureManager::getFetchedTexture(
                        te->getID(), FTT_DEFAULT, true, LLGLTexture::BOOST_NONE, LLViewerTexture::LOD_TEXTURE);
                    diffTex = diffFetchedHold.get();
                }
                const LLColor4 c = te ? te->getColor() : (face ? face->getFaceColor() : LLColor4::white);
                const LLMaterial* legacyMat = te ? te->getMaterialParams().get() : nullptr;
                const U8 diffAlphaMode = legacyMat ? legacyMat->getDiffuseAlphaMode() : LLMaterial::DIFFUSE_ALPHA_MODE_DEFAULT;
                const bool usesDiffuseAlpha = (diffAlphaMode != LLMaterial::DIFFUSE_ALPHA_MODE_NONE);
                const bool fullbright = (te && te->getFullbright());
                if (fullbright)
                {
                    outDraw.materialFlags |= kMatFlagUnlitFullbright;
                }

                bool isMask = (diffAlphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_MASK);
                bool isBlend = (c.mV[3] < 0.99f) || (diffAlphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_BLEND);
                if (diffAlphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_NONE)
                {
                    isMask = false;
                    isBlend = (c.mV[3] < 0.99f);
                }

                outSlot.wantsBaseColorTex =
                    teHasBakedId ||
                    (diffTex != nullptr && diffTex->getID() != IMG_WHITE && diffTex->getID() != IMG_DEFAULT && !isBuiltInInvisibleTexture(diffTex)) ||
                    (te && te->getID().notNull() && te->getID() != IMG_WHITE && te->getID() != IMG_DEFAULT && !isBuiltInInvisibleTexId(te->getID()));

                U32 diffSlot = 2u;
                U64 diffKey = 0u;
                if (diffTex != nullptr)
                {
                    diffSlot = resolveWorldTextureSrvSlot(
                        diffTex, 2u, false, proxyTexGoalDim, false,
                        isMask || isBlend ||
                        diffAlphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_DEFAULT ||
                        diffAlphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE);
                    diffKey = worldTextureKeyForTex(diffTex);
                    refreshWorldTextureStats(diffTex, proxyMinVsize, diffSlot, false);
                    if (firedodoIsWorldTexSrvSlot(diffSlot) && diffKey != 0u)
                    {
                        if (usesDiffuseAlpha &&
                            diffAlphaMode != LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE &&
                            texSlotIsFullyTransparentByKey(diffSlot, diffKey))
                        {
                            texResolverPtr->activeDrawOwnerBit = savedOwner;
                            texResolverPtr->activeDrawScreenGoalDim = savedGoal;
                            return false;
                        }
                        harvestedTextureKeys.note(diffSlot, diffKey);
                        noteWorldTexSrvSlotDemand(nativeCutoverState(), diffSlot, kWorldTexOwnerBitOtherAvatar, proxyTexGoalDim);
                        if (diffAlphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_DEFAULT && !isBlend && !isMask)
                        {
                            if (texSlotIsMaskedByKey(diffSlot, diffKey))
                            {
                                isMask = true;
                            }
                            else if (texSlotHasAlphaChannelByKey(diffSlot, diffKey, diffTex))
                            {
                                isBlend = true;
                            }
                        }
                    }
                    else if (usesDiffuseAlpha &&
                             diffAlphaMode != LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE &&
                             outSlot.wantsBaseColorTex)
                    {
                        // Do not permanently bake an unrigged particle/light emitter or unverified
                        // alpha-capable prim into ProxyDrawBucket::Opaque before its texture loads
                        // (otherwise custom all-alpha-0 SL helper cubes/pyramids render solid white!).
                        if (isRigidEmitterOrLight && !proxyHasGlow)
                        {
                            outDeferredUnreadyAlpha = true;
                            texResolverPtr->activeDrawOwnerBit = savedOwner;
                            texResolverPtr->activeDrawScreenGoalDim = savedGoal;
                            return false;
                        }
                        if (diffAlphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_DEFAULT && !isMask && !isBlend)
                        {
                            if (diffTex->getComponents() == 4 || (!isRiggedObj && isNonMeshPrim))
                            {
                                isBlend = true;
                                if (!isRiggedObj && isNonMeshPrim)
                                {
                                    outDeferredUnreadyAlpha = true;
                                }
                            }
                        }
                    }
                }
                else if (usesDiffuseAlpha &&
                         diffAlphaMode != LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE &&
                         outSlot.wantsBaseColorTex)
                {
                    if (isRigidEmitterOrLight && !proxyHasGlow)
                    {
                        outDeferredUnreadyAlpha = true;
                        texResolverPtr->activeDrawOwnerBit = savedOwner;
                        texResolverPtr->activeDrawScreenGoalDim = savedGoal;
                        return false;
                    }
                    if (diffAlphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_DEFAULT && !isMask && !isBlend &&
                        !isRiggedObj && isNonMeshPrim)
                    {
                        isBlend = true;
                        outDeferredUnreadyAlpha = true;
                    }
                }
                outDesc.baseColorSlot = diffSlot;
                outDesc.baseColorTexKey = diffKey;

                if (legacyMat && legacyMat->getNormalID().notNull())
                {
                    LLPointer<LLViewerFetchedTexture> normFetchedHold = LLViewerTextureManager::getFetchedTexture(
                        legacyMat->getNormalID(), FTT_DEFAULT, true, LLGLTexture::BOOST_NONE, LLViewerTexture::LOD_TEXTURE);
                    if (LLViewerTexture* nTex = normFetchedHold.get())
                    {
                        outDesc.normalSlot = resolveWorldTextureSrvSlot(nTex, 0u, false, proxyTexGoalDim, true, false);
                        outDesc.normalTexKey = worldTextureKeyForTex(nTex);
                        refreshWorldTextureStats(nTex, proxyMinVsize, outDesc.normalSlot, true);
                        if (firedodoIsWorldTexSrvSlot(outDesc.normalSlot) && outDesc.normalTexKey != 0u)
                        {
                            outDraw.materialFlags |= 1u;
                            harvestedTextureKeys.note(outDesc.normalSlot, outDesc.normalTexKey);
                            noteWorldTexSrvSlotDemand(nativeCutoverState(), outDesc.normalSlot, kWorldTexOwnerBitOtherAvatar, proxyTexGoalDim);
                        }
                        else
                        {
                            outDesc.normalSlot = 0u;
                        }
                    }
                }

                if (legacyMat && legacyMat->getSpecularID().notNull())
                {
                    LLPointer<LLViewerFetchedTexture> specFetchedHold = LLViewerTextureManager::getFetchedTexture(
                        legacyMat->getSpecularID(), FTT_DEFAULT, true, LLGLTexture::BOOST_NONE, LLViewerTexture::LOD_TEXTURE);
                    if (LLViewerTexture* sTex = specFetchedHold.get())
                    {
                        outDesc.ormSlot = resolveWorldTextureSrvSlot(sTex, 0u, false, proxyTexGoalDim, false, true);
                        outDesc.ormTexKey = worldTextureKeyForTex(sTex);
                        refreshWorldTextureStats(sTex, proxyMinVsize, outDesc.ormSlot, false);
                        if (firedodoIsWorldTexSrvSlot(outDesc.ormSlot) && outDesc.ormTexKey != 0u)
                        {
                            outDraw.materialFlags |= 8u;
                            harvestedTextureKeys.note(outDesc.ormSlot, outDesc.ormTexKey);
                            noteWorldTexSrvSlotDemand(nativeCutoverState(), outDesc.ormSlot, kWorldTexOwnerBitOtherAvatar, proxyTexGoalDim);
                        }
                        else
                        {
                            outDesc.ormSlot = 0u;
                        }
                    }
                }

                // Paket H: Full-3D legacy Blinn-Phong shiny/specular/environment/emissive parity!
                static constexpr float kProxyShinyToEnv[4] = {0.0f, 0.25f, 0.50f, 0.75f};
                const U8 shinyVal = te ? te->getShiny() : 0u;
                const float shinySpec = kProxyShinyToEnv[std::min<U8>(shinyVal, static_cast<U8>(3u))];
                float legacyGloss = shinySpec;
                float legacyEnv = shinySpec;
                if (legacyMat != nullptr && legacyMat->getSpecularID().notNull())
                {
                    legacyGloss = std::clamp(static_cast<float>(legacyMat->getSpecularLightExponent()) * (1.0f / 255.0f), 0.0f, 1.0f);
                    legacyEnv = std::clamp(static_cast<float>(legacyMat->getEnvironmentIntensity()) * (1.0f / 255.0f), 0.0f, 1.0f);
                    const LLColor4U& spCol = legacyMat->getSpecularLightColor();
                    outDesc.pbrEmissiveRgb = {
                        static_cast<float>(spCol.mV[0]) * (1.0f / 255.0f),
                        static_cast<float>(spCol.mV[1]) * (1.0f / 255.0f),
                        static_cast<float>(spCol.mV[2]) * (1.0f / 255.0f),
                        -1.0f};
                }
                else
                {
                    outDesc.pbrEmissiveRgb = {shinySpec, shinySpec, shinySpec, -1.0f};
                }
                float legacyEmissive = 0.0f;
                if (fullbright)
                {
                    legacyEmissive = proxyHasGlow ? (0.55f + proxyHdrGlowEmissive) : 0.55f;
                }
                else if (diffAlphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE)
                {
                    outDraw.materialFlags |= 1024u;
                    legacyEmissive = proxyHasGlow ? (-1.0f - proxyHdrGlowEmissive) : -1.0f;
                }
                else if (proxyHasGlow)
                {
                    outDraw.materialFlags |= 1024u;
                    legacyEmissive = proxyHdrGlowEmissive;
                }

                outDesc.baseColorFactor = {c.mV[0], c.mV[1], c.mV[2], c.mV[3]};
                outDesc.materialParams = {
                    std::clamp(1.0f - legacyGloss, 0.0f, 1.0f),
                    std::clamp(legacyEnv, 0.0f, 1.0f),
                    legacyEmissive,
                    0.0f};
                if (computeLegacyTexMatrix2x3(te, outDesc.texMatrix2x3))
                {
                    outDesc.hasTexMatrix2x3 = true;
                    outDraw.materialFlags |= kMatFlagHasTexMatrix2x3;
                }

                if (diffAlphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE && c.mV[3] >= 0.99f)
                {
                    isMask = false;
                    isBlend = false;
                }

                if (isMask)
                {
                    const float cut = legacyMat
                        ? std::clamp(static_cast<float>(legacyMat->getAlphaMaskCutoff()) / 255.0f, 0.05f, 0.95f)
                        : 0.45f;
                    outDesc.bucket = ProxyDrawBucket::AlphaMaskOrHashedHair;
                    outDesc.alphaCutoff = cut;
                    outDraw.pipelineKind = 1u;
                }
                else if (isBlend)
                {
                    outDesc.bucket = ProxyDrawBucket::AlphaBlend;
                    outDesc.alphaCutoff = 0.01f;
                    outDesc.useHashedAlpha = true;
                    outDraw.pipelineKind = 2u;
                    outDraw.blendMode = kFiredodoBlendAlphaInvSrcAlpha;
                }
                else
                {
                    outDesc.bucket = ProxyDrawBucket::Opaque;
                    outDesc.alphaCutoff = 0.0f;
                    outDraw.pipelineKind = 0u;
                }
            }

            texResolverPtr->activeDrawOwnerBit = savedOwner;
            texResolverPtr->activeDrawScreenGoalDim = savedGoal;

            outDesc.texCoordScaleBias = {1.0f, 1.0f, outDesc.alphaCutoff, (outDesc.bucket == ProxyDrawBucket::AlphaBlend) ? 1.0f : 0.0f};
            outDesc.materialFlags = outDraw.materialFlags;

            outDraw.textureSlot = outDesc.baseColorSlot;
            outDraw.normalTextureSlot = outDesc.normalSlot;
            outDraw.ormTextureSlot = outDesc.ormSlot;
            outDraw.emissiveTextureSlot = outDesc.emissiveSlot;
            outDraw.baseColor = outDesc.baseColorFactor;
            outDraw.materialParams = outDesc.materialParams;
            outDraw.texCoordScaleBias = outDesc.texCoordScaleBias;
            outDraw.pbrEmissiveRgb = outDesc.pbrEmissiveRgb;
            // Never render an AlphaMask/AlphaBlend attachment face with solid white fallback slot 2u
            // while its real texture is still streaming; keep it hidden until resident so transparent
            // prims/layers never flash as opaque white cubes or pyramids.
            if ((outDraw.pipelineKind == 1u || outDraw.pipelineKind == 2u) &&
                outSlot.wantsBaseColorTex &&
                !firedodoIsWorldTexSrvSlot(outDraw.textureSlot))
            {
                outDraw.baseColor[3] = 0.0f;
                outDraw.texCoordScaleBias[2] = 2.0f;
            }
            if (outDesc.hasTexMatrix2x3)
            {
                outDraw.texMatrix2x3 = outDesc.texMatrix2x3;
                outDraw.hasTexMatrix2x3 = true;
            }
            outSlot.texKeys = {
                outDesc.baseColorTexKey,
                outDesc.normalTexKey,
                outDesc.ormTexKey,
                outDesc.emissiveTexKey};
            return true;
        };

        // Capture geometry + materials if needed (R147: allow up to 8 initial arrival builds/frame,
        // keep <= 4/frame for steady outfit changes / incomplete upgrades).
        const U32 proxyCaptureBudgetThisFrame = needInitialBuild ? 8u : 4u;
        // Paket D: Pace synchronous main-thread proxy geometry harvests so walking into a
        // proxy cluster never triggers 4-8 x ~20 ms attachment walks (73-108 ms stalls) in one frame.
        // Non-initial upgrades/outfit rebuilds are capped to 1/frame; initial arrival builds always
        // allow >= 1/frame and stop adding more once main-thread wall time reaches 3.5 ms.
        static thread_local U32 sProxyCaptureTimeFrame = 0xFFFFFFFFu;
        static thread_local double sProxyCaptureWallMsThisFrame = 0.0;
        static thread_local U32 sProxyUpgradeCapturesThisFrame = 0u;
        static thread_local U32 sLastProxyGlobalRebuildFrame = 0u;
        if (sProxyCaptureTimeFrame != frameNum)
        {
            sProxyCaptureTimeFrame = frameNum;
            sProxyCaptureWallMsThisFrame = 0.0;
            sProxyUpgradeCapturesThisFrame = 0u;
        }
        constexpr double kMaxProxyInitialCaptureWallMsPerFrame = 3.5;
        constexpr U32 kProxyGlobalRebuildMinIntervalFrames = 15u;
        const bool nonInitialUpgradeCapture =
            !needInitialBuild && (outfitChanged || needIncompleteUpgrade || needCoarseLodUpgrade);
        const bool withinProxyCapturePacing =
            (proxyCapturesThisFrame == 0u) ||
            (!nonInitialUpgradeCapture &&
             sProxyCaptureWallMsThisFrame < kMaxProxyInitialCaptureWallMsPerFrame);
        const bool globalRebuildWindowReady =
            (sLastProxyGlobalRebuildFrame == 0u) ||
            (frameNum < sLastProxyGlobalRebuildFrame) ||
            ((frameNum - sLastProxyGlobalRebuildFrame) >= kProxyGlobalRebuildMinIntervalFrames);
        const bool upgradeSlotAvailable =
            !nonInitialUpgradeCapture || (sProxyUpgradeCapturesThisFrame == 0u && globalRebuildWindowReady);
        const bool wantGeometryFaces =
            (needInitialBuild || outfitChanged || needIncompleteUpgrade || needCoarseLodUpgrade) &&
            proxyCapturesThisFrame < proxyCaptureBudgetThisFrame &&
            withinProxyCapturePacing &&
            upgradeSlotAvailable;
        const bool doCaptureThisFrame = wantGeometryFaces || needMatRefresh;
        if (doCaptureThisFrame)
        {
            const auto tProxyCaptureStart = (wantGeometryFaces || sample2bAvClock)
                ? std::chrono::steady_clock::now()
                : std::chrono::steady_clock::time_point{};
            ensureJointsGathered(wantGeometryFaces);

            std::vector<ProxySourceFace> capturedFaces;
            std::vector<ProxyFaceMaterialDesc> capturedMats;
            std::vector<ProxyCachedMatSlot> capturedMatDraws;
            capturedMats.reserve(64u);
            capturedMatDraws.reserve(64u);
            if (wantGeometryFaces)
            {
                capturedFaces.reserve(64u);
            }

            bool anyMissingVbo = wantGeometryFaces && avatarp->hasPendingAttachedMeshes();
            bool anyCoarseSourceLod = false;
            U32 capturedLod3MeshObjCount = 0u;
            U32 capturedAttachmentFaceCount = 0u;
            std::uint16_t nextMatIdx = 0u;
            // Session-independent face-key disambiguator (eliminates ephemeral objLocalId/avLocalId
            // from geomHash and materialFaceIds so disk cache hits across sessions and teleports).
            static thread_local std::unordered_map<std::uint64_t, std::uint32_t> sStableFaceKeyOccur;
            sStableFaceKeyOccur.clear();

            // 1. Walk all avatar attachments (rigged mesh + rigid unrigged attachments; skip flexi/particles/lights).
            static thread_local std::vector<LLViewerObject*> sAttWalkStack;
            for (const LLViewerJointAttachment* attPt : avAttPoints)
            {
                if (!attPt) continue;
                const std::uint16_t attachJointIdx = resolveAttachmentCanonicalJointIdx(attPt, sJointWorlds.size());
                Mat3x4 invAttachJointWorld = Mat3x4::identity();
                bool invAttachValid = false;

                for (const LLPointer<LLViewerObject>& attRoot : attPt->mAttachedObjects)
                {
                    if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment() ||
                        attRoot->isAnimatedObject())
                    {
                        continue;
                    }
                    if (attRoot->getPCode() == LL_PCODE_VOLUME &&
                        static_cast<const LLVOVolume*>(attRoot.get())->getControlAvatar() != nullptr)
                    {
                        continue;
                    }
                    const U32 attRootLocalId = static_cast<U32>(attRoot->getLocalID());
                    sAttWalkStack.clear();
                    sAttWalkStack.push_back(attRoot.get());
                    while (!sAttWalkStack.empty())
                    {
                        LLViewerObject* curObj = sAttWalkStack.back();
                        sAttWalkStack.pop_back();
                        if (!curObj || curObj->isDead() || curObj->isHUDAttachment() ||
                            curObj->isAnimatedObject())
                        {
                            continue;
                        }

                        for (const LLPointer<LLViewerObject>& childObj : curObj->getChildren())
                        {
                            if (childObj.notNull() && !childObj->isDead() && !childObj->isHUDAttachment() &&
                                !childObj->isAnimatedObject())
                            {
                                sAttWalkStack.push_back(childObj.get());
                            }
                        }

                        LLVOVolume* vol = fastAsVolume(curObj);
                        // Fynd 9: Admit visible flexible prims (flexi hair/skirts) and visible
                        // particle/light-emitting attachments rigidly bound to their attach joint;
                        // invisible face-lights/emitters (alpha < 0.01) are still stripped cleanly
                        // by extractAttachmentFaceMaterial below.
                        if (!vol || vol->isAnimatedObject() || vol->getControlAvatar() != nullptr)
                        {
                            continue;
                        }
                        const bool isFlexiblePrimObj = vol->isFlexibleFast();
                        LLDrawable* dr = curObj->mDrawable.get();
                        if (dr && !dr->isDead() && dr->isState(LLDrawable::FORCE_INVISIBLE))
                        {
                            continue;
                        }
                        const LLVolume* volMesh = vol->getVolume();
                        if (vol->isMesh() && (!volMesh || !volMesh->isMeshAssetLoaded()))
                        {
                            if (wantGeometryFaces) anyMissingVbo = true;
                            continue;
                        }
                        if (!dr || dr->isDead())
                        {
                            if (wantGeometryFaces && (vol->isMesh() || vol->getNumTEs() > 0))
                            {
                                anyMissingVbo = true;
                            }
                            continue;
                        }
                        const S32 numFaces = dr->getNumFaces();
                        if (numFaces <= 0)
                        {
                            if (wantGeometryFaces && vol->isMesh() && volMesh && volMesh->getNumVolumeFaces() > 0)
                            {
                                anyMissingVbo = true;
                            }
                            continue;
                        }
                        if (wantGeometryFaces && vol->isMesh())
                        {
                            if (vol->getLOD() < 3)
                            {
                                anyCoarseSourceLod = true;
                            }
                            else
                            {
                                ++capturedLod3MeshObjCount;
                            }
                        }

                        const LLMeshSkinInfo* skinInfo = vol->getSkinInfo();
                        firedodo_d3d12_hair_class::RiggedJointSummary objRigJoints{};
                        std::array<firedodo_d3d12_hair_class::JointBucket, 256u> objJointBuckets{};
                        std::size_t objJointBucketCount = 0u;
                        if (skinInfo != nullptr)
                        {
                            if (!skinInfo->mJointNumsInitialized)
                            {
                                LLSkinningUtil::initJointNums(const_cast<LLMeshSkinInfo*>(skinInfo), avatarp);
                            }
                            objJointBucketCount = std::min<std::size_t>(skinInfo->mJointNames.size(), objJointBuckets.size());
                            for (std::size_t ji = 0u; ji < objJointBucketCount; ++ji)
                            {
                                const std::string& jName = skinInfo->mJointNames[ji];
                                objRigJoints.observe(jName);
                                objJointBuckets[ji] = firedodo_d3d12_hair_class::classifyJointBucket(jName);
                            }
                        }
                        const int objAttachPointId = static_cast<int>(ATTACHMENT_ID_FROM_STATE(attRoot->getAttachmentState()));
                        const bool isRiggedObj =
                            (skinInfo != nullptr) &&
                            skinInfo->mJointNumsInitialized &&
                            !skinInfo->mJointNums.empty() &&
                            (skinInfo->mJointNums.size() == skinInfo->mInvBindMatrix.size());

                        Mat3x4 rigidLocalMat = Mat3x4::identity();
                        if (!isRiggedObj && wantGeometryFaces)
                        {
                            if (!invAttachValid)
                            {
                                const Mat3x4& pjWorld = (attachJointIdx < sJointWorlds.size())
                                    ? sJointWorlds[attachJointIdx]
                                    : Mat3x4::identity();
                                invAttachValid = invertAffineMat3x4(pjWorld, invAttachJointWorld);
                            }
                            // Match firedodo_d3d12_scene_step2a_static.cpp:2347-2355: non-root child
                            // prims (including flexi hair strands) already bake child-to-root offset
                            // into their vertex buffer via mRelativeXform, so use dr->getRenderMatrix().
                            const LLMatrix4& objRenderMat = dr->isState(LLDrawable::ANIMATED_CHILD)
                                ? dr->getWorldMatrix()
                                : dr->getRenderMatrix();
                            const Mat3x4 objWorld = mat3x4FromLLMatrix4(objRenderMat);
                            rigidLocalMat = mulMat3x4(invAttachJointWorld, objWorld);
                        }

                        const U32 objLocalId = static_cast<U32>(curObj->getLocalID());
                        const LLVector3 objScale = curObj->getScale();
                        const LLVector3 objLocalPos = curObj->getPosition();
                        bool objFurAnalysisQueried = false;
                        firedodo_d3d12_fur_shell_class::FurShellMeshAnalysis objFurAnalysis{};
                        auto ensureObjFurAnalysis = [&](
                            const firedodo_d3d12_fur_shell_class::WeightedJointMask* faceWeightsHint) noexcept
                            -> const firedodo_d3d12_fur_shell_class::FurShellMeshAnalysis&
                        {
                            if (objFurAnalysisQueried)
                            {
                                return objFurAnalysis;
                            }
                            objFurAnalysisQueried = true;
                            if (!vol->isMesh() || volMesh == nullptr)
                            {
                                return objFurAnalysis;
                            }
                            const S32 volFaceCount = std::min<S32>(
                                volMesh->getNumVolumeFaces(),
                                static_cast<S32>(firedodo_d3d12_fur_shell_class::kMaxTrackedFaces));
                            if (volFaceCount <= 0)
                            {
                                return objFurAnalysis;
                            }
                            std::uint32_t opaqueFaceMask = 0u;
                            for (S32 vfi = 0; vfi < volFaceCount; ++vfi)
                            {
                                const LLTextureEntry* vte = (vfi < static_cast<S32>(curObj->getNumTEs()))
                                    ? curObj->getTE(static_cast<U8>(vfi))
                                    : nullptr;
                                if (!vte)
                                {
                                    continue;
                                }
                                const LLGLTFMaterial* vGm = sanitizeLiveGltfMat(
                                    vte->getGLTFRenderMaterial() ? vte->getGLTFRenderMaterial() : vte->getGLTFMaterial());
                                bool definitelyOpaque = false;
                                if (vGm != nullptr)
                                {
                                    definitelyOpaque =
                                        (vGm->mAlphaMode != LLGLTFMaterial::ALPHA_MODE_MASK) &&
                                        (vGm->mAlphaMode != LLGLTFMaterial::ALPHA_MODE_BLEND);
                                }
                                else
                                {
                                    const LLMaterial* vLm = vte->getMaterialParams().get();
                                    const U8 dm = vLm ? vLm->getDiffuseAlphaMode() : LLMaterial::DIFFUSE_ALPHA_MODE_DEFAULT;
                                    if (vte->getColor().mV[3] >= 0.99f)
                                    {
                                        if (dm == LLMaterial::DIFFUSE_ALPHA_MODE_NONE ||
                                            dm == LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE)
                                        {
                                            definitelyOpaque = true;
                                        }
                                        else if (dm == LLMaterial::DIFFUSE_ALPHA_MODE_DEFAULT)
                                        {
                                            const LLViewerTexture* vTex = curObj->getTEImage(static_cast<U8>(vfi));
                                            if (vTex && vTex->getDiscardLevel() >= 0 && vTex->getComponents() == 3)
                                            {
                                                definitelyOpaque = true;
                                            }
                                        }
                                    }
                                }
                                if (definitelyOpaque)
                                {
                                    opaqueFaceMask |= (1u << static_cast<std::uint32_t>(vfi));
                                }
                            }
                            std::array<float, 256u> perJointScales{};
                            std::size_t perJointCount = 0u;
                            float proxyRiggedMetricScale = 1.0f;
                            if (isRiggedObj && skinInfo != nullptr)
                            {
                                perJointCount = std::min<std::size_t>(
                                    std::min<std::size_t>(skinInfo->mJointNums.size(), skinInfo->mInvBindMatrix.size()),
                                    perJointScales.size());
                                for (std::size_t ji = 0u; ji < perJointCount; ++ji)
                                {
                                    const S32 cj = skinInfo->mJointNums[ji];
                                    if (cj < 0 || static_cast<std::size_t>(cj) >= sJointWorlds.size())
                                    {
                                        continue;
                                    }
                                    const float sInv = firedodo_d3d12_fur_shell_class::cbrtAbsDet3x3Sl16(
                                        skinInfo->mInvBindMatrix[ji].getF32ptr());
                                    const float sWorld = firedodo_d3d12_fur_shell_class::cbrtAbsDet3x3ColMajor3x4(
                                        sJointWorlds[static_cast<std::size_t>(cj)].m.data());
                                    const float s = sInv * sWorld;
                                    if (std::isfinite(s) && s > 1e-5f && s < 1e4f)
                                    {
                                        perJointScales[ji] = s;
                                    }
                                }
                                proxyRiggedMetricScale =
                                    firedodo_d3d12_fur_shell_class::finalizeWeightedRiggedMetricScale(
                                        perJointScales.data(), perJointCount, faceWeightsHint);
                            }
                            auto buildProxyFurCacheKey = [&](float metricScale) noexcept -> std::uint64_t {
                                Fnv1a64 furKey{};
                                furKey.mixU32(0x46555231u);
                                furKey.mixBytes(volMesh->getParams().getSculptID().mData, 16u);
                                furKey.mixU32(static_cast<std::uint32_t>(vol->getLOD()));
                                furKey.mixU32(isRiggedObj ? 1u : 0u);
                                furKey.mixU32(opaqueFaceMask);
                                if (isRiggedObj && skinInfo != nullptr)
                                {
                                    furKey.mixU64(skinInfo->mHash);
                                    furKey.mixU64(firedodo_d3d12_fur_shell_class::hashSlRowMajor16Linear(
                                        skinInfo->mBindShapeMatrix.getF32ptr()));
                                    furKey.mixU32(firedodo_d3d12_fur_shell_class::quantizeScaleForCacheKey(
                                        metricScale));
                                }
                                else
                                {
                                    furKey.mixQuantizedFloat(objScale.mV[0], 200.0f);
                                    furKey.mixQuantizedFloat(objScale.mV[1], 200.0f);
                                    furKey.mixQuantizedFloat(objScale.mV[2], 200.0f);
                                }
                                std::uint64_t k = furKey.finish();
                                return (k != 0u) ? k : 1u;
                            };
                            std::uint64_t cacheKey = buildProxyFurCacheKey(proxyRiggedMetricScale);

                            static thread_local firedodo_d3d12_fur_shell_class::FixedFurShellCache<
                                firedodo_d3d12_fur_shell_class::FurShellMeshAnalysis, 2048u> sProxyFurShellCache{};
                            if (const auto* cached = sProxyFurShellCache.find(cacheKey))
                            {
                                objFurAnalysis = *cached;
                                return objFurAnalysis;
                            }

                            std::array<firedodo_d3d12_fur_shell_class::FaceGeometryView,
                                       firedodo_d3d12_fur_shell_class::kMaxTrackedFaces> views{};
                            firedodo_d3d12_fur_shell_class::WeightedJointMask volWeightMask{};
                            const bool collectVolWeights =
                                isRiggedObj && skinInfo != nullptr && perJointCount > 0u &&
                                (!faceWeightsHint || !faceWeightsHint->anyWeighted);
                            std::size_t totalValidVerts = 0u;
                            bool anyIncompleteFace = false;
                            for (S32 vfi = 0; vfi < volFaceCount; ++vfi)
                            {
                                const LLVolumeFace& vf = volMesh->getVolumeFace(vfi);
                                auto& fv = views[static_cast<std::size_t>(vfi)];
                                fv.positions = vf.mPositions;
                                fv.normals = vf.mNormals;
                                fv.uvs = vf.mTexCoords;
                                fv.posStrideBytes = sizeof(LLVector4a);
                                fv.normStrideBytes = sizeof(LLVector4a);
                                fv.uvStrideBytes = sizeof(LLVector2);
                                fv.vertexCount = (vf.mNumVertices > 0) ? static_cast<std::uint32_t>(vf.mNumVertices) : 0u;
                                fv.faceId = static_cast<std::uint32_t>(vfi);
                                fv.isAlphaCandidate = ((opaqueFaceMask & (1u << static_cast<std::uint32_t>(vfi))) == 0u);
                                if (fv.vertexCount > 0u)
                                {
                                    if (!fv.positions || !fv.normals || !fv.uvs)
                                    {
                                        anyIncompleteFace = true;
                                    }
                                    else
                                    {
                                        totalValidVerts += fv.vertexCount;
                                        if (collectVolWeights && vf.mWeights != nullptr && fv.isAlphaCandidate)
                                        {
                                            const U32 step = std::max<U32>(1u, fv.vertexCount / 64u);
                                            for (U32 vi = 0u; vi < fv.vertexCount; vi += step)
                                            {
                                                firedodo_d3d12_fur_shell_class::observePackedWeight4(
                                                    vf.mWeights[vi].getF32ptr(),
                                                    static_cast<std::uint32_t>(perJointCount),
                                                    volWeightMask);
                                            }
                                        }
                                    }
                                }
                            }
                            // Avoid caching empty/cold streaming meshes before their LLVolumeFace buffers arrive.
                            if (totalValidVerts < 24u || anyIncompleteFace)
                            {
                                return objFurAnalysis;
                            }
                            if (collectVolWeights && volWeightMask.anyWeighted)
                            {
                                proxyRiggedMetricScale =
                                    firedodo_d3d12_fur_shell_class::finalizeWeightedRiggedMetricScale(
                                        perJointScales.data(), perJointCount, &volWeightMask);
                                cacheKey = buildProxyFurCacheKey(proxyRiggedMetricScale);
                                if (const auto* cached2 = sProxyFurShellCache.find(cacheKey))
                                {
                                    objFurAnalysis = *cached2;
                                    return objFurAnalysis;
                                }
                            }
                            firedodo_d3d12_fur_shell_class::Affine3x4 toMeters =
                                firedodo_d3d12_fur_shell_class::Affine3x4::identity();
                            if (isRiggedObj && skinInfo != nullptr)
                            {
                                toMeters = firedodo_d3d12_fur_shell_class::Affine3x4::fromSlRowMajor16(
                                    skinInfo->mBindShapeMatrix.getF32ptr(), proxyRiggedMetricScale);
                            }
                            else
                            {
                                toMeters = firedodo_d3d12_fur_shell_class::Affine3x4::fromScale(
                                    objScale.mV[0], objScale.mV[1], objScale.mV[2]);
                            }
                            objFurAnalysis = firedodo_d3d12_fur_shell_class::analyzeFurShellMesh(
                                views.data(), static_cast<std::size_t>(volFaceCount), toMeters);
                            sProxyFurShellCache.store(cacheKey, objFurAnalysis);
                            return objFurAnalysis;
                        };
                        for (S32 fi = 0; fi < numFaces; ++fi)
                        {
                            if (nextMatIdx >= kProxyMaxMaterialsPerAvatar) break;
                            LLFace* face = dr->getFace(fi);
                            if (!face) continue;

                            // Build a deterministic, session-independent face key from persistent
                            // SL mesh/prim asset params + attachment joint + scale (+ rigid offset)
                            // so disk-cached proxies match across sessions and region crossings.
                            Fnv1a64 fk{};
                            fk.mixU32(0xA77AC401u);
                            fk.mixU32(static_cast<std::uint32_t>(attachJointIdx));
                            fk.mixU32(isRiggedObj ? 1u : 0u);
                            fk.mixU32(static_cast<std::uint32_t>(fi & 0xFFFF));
                            if (volMesh != nullptr)
                            {
                                const LLVolumeParams& vp = volMesh->getParams();
                                fk.mixU32(static_cast<std::uint32_t>(vp.getSculptType()));
                                fk.mixBytes(vp.getSculptID().mData, 16u);
                                if (!vol->isMesh())
                                {
                                    const auto& pathP = vp.getPathParams();
                                    const auto& profP = vp.getProfileParams();
                                    fk.mixU32(static_cast<std::uint32_t>(pathP.getCurveType()));
                                    fk.mixU32(static_cast<std::uint32_t>(profP.getCurveType()));
                                    fk.mixQuantizedFloat(pathP.getBegin(), 100.0f);
                                    fk.mixQuantizedFloat(pathP.getEnd(), 100.0f);
                                    fk.mixQuantizedFloat(profP.getBegin(), 100.0f);
                                    fk.mixQuantizedFloat(profP.getEnd(), 100.0f);
                                    fk.mixQuantizedFloat(profP.getHollow(), 100.0f);
                                }
                            }
                            fk.mixQuantizedFloat(objScale.mV[0], 100.0f);
                            fk.mixQuantizedFloat(objScale.mV[1], 100.0f);
                            fk.mixQuantizedFloat(objScale.mV[2], 100.0f);
                            if (!isRiggedObj)
                            {
                                fk.mixQuantizedFloat(objLocalPos.mV[0], 100.0f);
                                fk.mixQuantizedFloat(objLocalPos.mV[1], 100.0f);
                                fk.mixQuantizedFloat(objLocalPos.mV[2], 100.0f);
                            }
                            const std::uint64_t baseStableKey = fk.finish();
                            const std::uint32_t occIdx = sStableFaceKeyOccur[baseStableKey]++;
                            Fnv1a64 fkUnique{};
                            fkUnique.mixU64(baseStableKey);
                            fkUnique.mixU32(occIdx);
                            std::uint64_t srcFaceId = fkUnique.finish() & 0x7FFFFFFFFFFFFFFFULL;
                            if (srcFaceId == 0u) srcFaceId = 1u;

                            ProxyFaceMaterialDesc matDesc{};
                            ProxyCachedMatSlot matSlot{};
                            bool faceIsBodySkin = false;
                            bool deferredUnreadyAlpha = false;
                            const bool isRigidEmitterOrLight =
                                !isRiggedObj && (curObj->isParticleSource() || vol->getIsLightFast());
                            const bool isNonMeshPrim = !vol->isMesh();
                            if (!extractAttachmentFaceMaterial(
                                    curObj, face, fi, srcFaceId,
                                    isRiggedObj, isRigidEmitterOrLight, isNonMeshPrim,
                                    matDesc, matSlot, faceIsBodySkin, deferredUnreadyAlpha))
                            {
                                if (deferredUnreadyAlpha && wantGeometryFaces)
                                {
                                    anyMissingVbo = true;
                                }
                                if (entry->readyProxy != nullptr)
                                {
                                    auto itPrevMat = entry->liveMatByFaceId.find(srcFaceId);
                                    if (itPrevMat != entry->liveMatByFaceId.end() &&
                                        itPrevMat->second.draw.baseColor[3] > 0.001f)
                                    {
                                        const bool wasOpaqueBucket = (itPrevMat->second.draw.pipelineKind == 0u);
                                        ProxyCachedMatSlot hiddenSlot{};
                                        hiddenSlot.draw.drawId = dec.avLocalId;
                                        hiddenSlot.draw.textureSlot = 2u;
                                        hiddenSlot.draw.pipelineKind = 2u;
                                        hiddenSlot.draw.blendMode = kFiredodoBlendAlphaInvSrcAlpha;
                                        hiddenSlot.draw.useStaticArena = false;
                                        hiddenSlot.draw.materialFlags = kFiredodoGpuSkinnedArenaFlag | 128u;
                                        hiddenSlot.draw.baseColor = {0.0f, 0.0f, 0.0f, 0.0f};
                                        hiddenSlot.draw.materialParams = {0.55f, 0.04f, 0.0f, 0.0f};
                                        hiddenSlot.draw.texCoordScaleBias = {1.0f, 1.0f, 2.0f, 1.0f};
                                        itPrevMat->second = hiddenSlot;
                                        entry->cachedMatDraws.clear();
                                        if (wasOpaqueBucket && entry->lastCapturedOutfitSig == outfitSig)
                                        {
                                            // Face was baked into Opaque bucket (no alpha discard) and just became
                                            // hidden (e.g. transparent texture loaded or script toggled alpha=0):
                                            // schedule one clean proxy rebuild to strip its geometry from Opaque & DXR.
                                            entry->lastCapturedOutfitSig ^= 1ULL;
                                            entry->firstOutfitChangePendingFrame = frameNum;
                                        }
                                    }
                                }
                                continue; // Hidden face stripped cleanly
                            }
                            if (deferredUnreadyAlpha && wantGeometryFaces)
                            {
                                anyMissingVbo = true;
                            }
                            const int proxyBakedIdx = faceIsBodySkin
                                ? 0
                                : firedodo_d3d12_skin_class::kNoBake;
                            const bool proxyIsAlphaCard =
                                (matSlot.draw.pipelineKind == 2u) ||
                                ((matSlot.draw.materialFlags & (16u | 256u | 512u | 16384u)) != 0u) ||
                                ((matSlot.draw.pipelineKind == 1u) &&
                                 (matSlot.draw.skinClass != firedodo_d3d12_skin_class::SkinClass::Skin) &&
                                 (proxyBakedIdx == firedodo_d3d12_skin_class::kNoBake));
                            firedodo_d3d12_hair_class::RiggedWeightSummary faceRigWeights{};
                            firedodo_d3d12_fur_shell_class::WeightedJointMask faceWeightedJointMask{};
                            if (isRiggedObj && objJointBucketCount > 0u)
                            {
                                if (LLVertexBuffer* hairVb = face->getVertexBuffer())
                                {
                                    const U32 hvStart = face->getGeomStart();
                                    const U32 hvCount = face->getGeomCount();
                                    const U8* hvData = hairVb->getMappedData();
                                    if (hvData != nullptr && hvCount > 0u &&
                                        hvStart + hvCount <= hairVb->getNumVerts() &&
                                        hairVb->hasDataType(LLVertexBuffer::TYPE_WEIGHT4))
                                    {
                                        const LLVector4a* hwBase = reinterpret_cast<const LLVector4a*>(
                                            hvData + hairVb->getOffset(LLVertexBuffer::TYPE_WEIGHT4));
                                        const U32 step = std::max<U32>(1u, hvCount / 64u);
                                        for (U32 vi = 0u; vi < hvCount; vi += step)
                                        {
                                            const F32* w4 = hwBase[hvStart + vi].getF32ptr();
                                            firedodo_d3d12_hair_class::accumulatePackedWeight4(
                                                w4,
                                                objJointBuckets.data(),
                                                objJointBucketCount,
                                                faceRigWeights);
                                            firedodo_d3d12_fur_shell_class::observePackedWeight4(
                                                w4,
                                                static_cast<std::uint32_t>(objJointBucketCount),
                                                faceWeightedJointMask);
                                        }
                                    }
                                }
                            }
                            const bool proxyIsEyeByBone = isRiggedObj &&
                                (faceRigWeights.hasWeights()
                                    ? faceRigWeights.isEyeBallRigCandidate()
                                    : objRigJoints.isEyeBallOnlyRig());
                            const bool proxyIsTeethByBone = isRiggedObj &&
                                (faceRigWeights.hasWeights()
                                    ? faceRigWeights.isTeethRigCandidate()
                                    : objRigJoints.isTeethOnlyRig());
                            const bool proxyIsEyeByAttach = !isRiggedObj &&
                                firedodo_d3d12_hair_class::isEyeAttachPoint(objAttachPointId);
                            matSlot.draw.isKnownNonSkinOrgan = false;
                            if (proxyIsEyeByBone || proxyIsEyeByAttach)
                            {
                                matSlot.draw.skinClass = firedodo_d3d12_skin_class::SkinClass::Eye;
                            }
                            else if (proxyIsTeethByBone &&
                                     matSlot.draw.skinClass != firedodo_d3d12_skin_class::SkinClass::Skin)
                            {
                                matSlot.draw.isKnownNonSkinOrgan = true;
                            }
                            const auto candidateHairClass = isRiggedObj
                                ? firedodo_d3d12_hair_class::classifyRiggedSurfaceWithWeights(
                                      faceRigWeights, objRigJoints, matSlot.draw.skinClass, proxyBakedIdx, proxyIsAlphaCard, objAttachPointId)
                                : firedodo_d3d12_hair_class::classifyUnriggedAttachment(
                                      objAttachPointId, matSlot.draw.skinClass, proxyBakedIdx, proxyIsAlphaCard);
                            firedodo_d3d12_fur_shell_class::MaterialEligibilityInput furMat{};
                            const bool proxyIsPbrMat = ((matSlot.draw.materialFlags & 32u) != 0u);
                            const bool proxyIsAlphaBlend =
                                (matSlot.draw.pipelineKind == 2u) || ((matSlot.draw.materialFlags & 16u) != 0u);
                            const bool proxyIsFullbright =
                                ((matSlot.draw.materialFlags & kMatFlagUnlitFullbright) != 0u) ||
                                (!proxyIsPbrMat && matSlot.draw.materialParams[2] > 0.5f);
                            matSlot.draw.isEyeCorneaOverlayCandidate =
                                (matSlot.draw.skinClass == firedodo_d3d12_skin_class::SkinClass::Eye) &&
                                firedodo_d3d12_skin_class::isEyeCorneaOverlayMaterial(
                                    proxyIsAlphaBlend,
                                    proxyIsPbrMat,
                                    proxyIsFullbright,
                                    matSlot.draw.materialParams[0],
                                    matSlot.draw.materialParams[1],
                                    1.0f - matSlot.draw.materialParams[0],
                                    matSlot.draw.materialParams[1]);
                            furMat.isAlphaSurface =
                                (matSlot.draw.pipelineKind == 2u) || (matSlot.draw.pipelineKind == 1u);
                            furMat.isGltfPbr = proxyIsPbrMat;
                            furMat.skinClass = matSlot.draw.skinClass;
                            furMat.isBomSkinBake = faceIsBodySkin;
                            furMat.isWater = matSlot.draw.isWater;
                            furMat.isTerrain = matSlot.draw.isTerrain;
                            furMat.isParticle = matSlot.draw.isParticle || isRigidEmitterOrLight;
                            furMat.isHud = false;
                            furMat.isMirror = ((matSlot.draw.materialFlags & kMatFlagPlanarMirrorReceiver) != 0u);
                            furMat.isFullbright = proxyIsFullbright;
                            furMat.pbrRoughness = matSlot.draw.materialParams[0];
                            furMat.pbrMetallic = matSlot.draw.materialParams[1];
                            furMat.legacyGloss = 1.0f - matSlot.draw.materialParams[0];
                            furMat.legacyEnvIntensity = matSlot.draw.materialParams[1];
                            firedodo_d3d12_fur_shell_class::FurShellFaceResult geomFur{};
                            if (firedodo_d3d12_fur_shell_class::isMaterialEligibleForFurShell(furMat))
                            {
                                const auto& fa = ensureObjFurAnalysis(
                                    faceWeightedJointMask.anyWeighted ? &faceWeightedJointMask : nullptr);
                                const S32 furFaceIdx = (face->getTEOffset() >= 0) ? face->getTEOffset() : fi;
                                if (furFaceIdx >= 0 && static_cast<std::uint32_t>(furFaceIdx) < fa.faceCount)
                                {
                                    geomFur = fa.faces[static_cast<std::size_t>(furFaceIdx)];
                                }
                            }
                            firedodo_d3d12_fur_shell_class::resolveSurfaceFurAndHair(
                                geomFur,
                                furMat,
                                candidateHairClass,
                                matSlot.draw.isFurShell,
                                matSlot.draw.furShellTier,
                                matSlot.draw.hairClass);

                            const std::uint16_t assignedMatIdx = nextMatIdx++;
                            capturedMats.push_back(matDesc);
                            capturedMatDraws.push_back(matSlot);

                            if (!wantGeometryFaces)
                            {
                                continue;
                            }

                            LLVertexBuffer* vb = face->getVertexBuffer();
                            const U32 vStart = face->getGeomStart();
                            const U32 vCount = face->getGeomCount();
                            const S32 rawIStart = face->getIndicesStart();
                            const U32 iCount = (face->getIndicesCount() / 3u) * 3u;
                            if (!vb || vCount < 3u || rawIStart < 0 || iCount < 3u)
                            {
                                // R146: Cold unbuilt mesh faces often have !face->hasGeometry() before
                                // updateGeom() runs; check the loaded LLVolume face vertex count too so
                                // proxy capture does not mistake cold outfits for complete 1-prim outfits!
                                const bool meshExpectsVerts =
                                    face->hasGeometry() ||
                                    (vol->isMesh() && volMesh != nullptr &&
                                     fi < volMesh->getNumVolumeFaces() &&
                                     volMesh->peekVolumeFace(fi).mNumVertices >= 3);
                                if (meshExpectsVerts) anyMissingVbo = true;
                                continue;
                            }
                            const U8* baseByte = vb->getMappedData();
                            const U8* rawIdxByte = vb->getMappedIndices();
                            if (!baseByte || !rawIdxByte || !vb->hasDataType(LLVertexBuffer::TYPE_VERTEX))
                            {
                                anyMissingVbo = true;
                                continue;
                            }
                            const U32 idxType = vb->getIndicesType();
                            const S32 idxStride = vb->getIndicesStride();
                            const bool isIdx16 = (idxType == GL_UNSIGNED_SHORT && idxStride == 2);
                            const bool isIdx32 = (idxType == GL_UNSIGNED_INT && idxStride == 4);
                            if ((!isIdx16 && !isIdx32) ||
                                vStart + vCount > vb->getNumVerts() ||
                                static_cast<std::size_t>(rawIStart) + static_cast<std::size_t>(iCount) > vb->getNumIndices())
                            {
                                continue;
                            }

                            const LLVector4a* posBase = reinterpret_cast<const LLVector4a*>(
                                baseByte + vb->getOffset(LLVertexBuffer::TYPE_VERTEX));
                            const LLVector4a* normBase = vb->hasDataType(LLVertexBuffer::TYPE_NORMAL)
                                ? reinterpret_cast<const LLVector4a*>(baseByte + vb->getOffset(LLVertexBuffer::TYPE_NORMAL))
                                : nullptr;
                            const LLVector2* uvBase = vb->hasDataType(LLVertexBuffer::TYPE_TEXCOORD0)
                                ? reinterpret_cast<const LLVector2*>(baseByte + vb->getOffset(LLVertexBuffer::TYPE_TEXCOORD0))
                                : nullptr;
                            const bool hasWeight4 = isRiggedObj && vb->hasDataType(LLVertexBuffer::TYPE_WEIGHT4);
                            const LLVector4a* weightBase = hasWeight4
                                ? reinterpret_cast<const LLVector4a*>(baseByte + vb->getOffset(LLVertexBuffer::TYPE_WEIGHT4))
                                : nullptr;
                            const U16* idx16 = isIdx16 ? reinterpret_cast<const U16*>(rawIdxByte) : nullptr;
                            const U32* idx32 = isIdx32 ? reinterpret_cast<const U32*>(rawIdxByte) : nullptr;

                            ProxySourceFace sf{};
                            sf.sourceFaceId = srcFaceId;
                            sf.ownerAttachmentId = (attRootLocalId != 0u) ? attRootLocalId : objLocalId;
                            sf.materialIndex = assignedMatIdx;
                            sf.bucket = matDesc.bucket;
                            sf.isHairOrFineAlpha = (matDesc.bucket != ProxyDrawBucket::Opaque);
                            sf.isBodySkin = faceIsBodySkin;
                            sf.isFlexiblePrim = isFlexiblePrimObj;
                            sf.isRigidAttachment = !hasWeight4;
                            sf.rigidAttachJointIdx = attachJointIdx;
                            sf.bindShapeMatrix = hasWeight4 ? Mat3x4::identity() : rigidLocalMat;

                            if (hasWeight4)
                            {
                                const std::size_t jCnt = skinInfo->mJointNums.size();
                                sf.localJointMap.resize(jCnt);
                                for (std::size_t ji = 0u; ji < jCnt; ++ji)
                                {
                                    const S32 cj = skinInfo->mJointNums[ji];
                                    sf.localJointMap[ji].canonicalJointIdx =
                                        (cj >= 0 && static_cast<std::size_t>(cj) < sJointWorlds.size())
                                            ? static_cast<std::uint16_t>(cj)
                                            : 0u;
                                    sf.localJointMap[ji].invBind = mat3x4FromLLMatrix4a(skinInfo->mInvBindMatrix[ji]);
                                }
                            }

                            sf.vertices.resize(vCount);
                            const std::uint32_t maxLocalJ = hasWeight4
                                ? static_cast<std::uint32_t>(std::max<std::size_t>(1u, sf.localJointMap.size()) - 1u)
                                : 0u;
                            for (U32 vi = 0u; vi < vCount; ++vi)
                            {
                                const U32 srcVi = vStart + vi;
                                ProxySourceVertex& pv = sf.vertices[vi];
                                const F32* p = posBase[srcVi].getF32ptr();
                                pv.pos[0] = std::isfinite(p[0]) ? p[0] : 0.0f;
                                pv.pos[1] = std::isfinite(p[1]) ? p[1] : 0.0f;
                                pv.pos[2] = std::isfinite(p[2]) ? p[2] : 0.0f;
                                if (normBase)
                                {
                                    const F32* n = normBase[srcVi].getF32ptr();
                                    pv.norm[0] = std::isfinite(n[0]) ? n[0] : 0.0f;
                                    pv.norm[1] = std::isfinite(n[1]) ? n[1] : 0.0f;
                                    pv.norm[2] = std::isfinite(n[2]) ? n[2] : 1.0f;
                                }
                                if (uvBase)
                                {
                                    pv.uv[0] = std::isfinite(uvBase[srcVi].mV[0]) ? uvBase[srcVi].mV[0] : 0.0f;
                                    pv.uv[1] = std::isfinite(uvBase[srcVi].mV[1]) ? uvBase[srcVi].mV[1] : 0.0f;
                                }
                                if (weightBase)
                                {
                                    // R130: Match scene_drawinfo_batch.cpp:5907-5926 bit-for-bit!
                                    // SL encodes 100% single-bone weights as integer joint index (frac == 0);
                                    // falling back to fallbackIdx0 instead of joint 0 prevents pelvis spikes.
                                    const F32* w4 = weightBase[srcVi].getF32ptr();
                                    std::uint16_t activeIdx[4]{0u, 0u, 0u, 0u};
                                    float activeW[4]{1.0f, 0.0f, 0.0f, 0.0f};
                                    U32 activeCnt = 0u;
                                    float wSum = 0.0f;
                                    std::uint16_t fallbackIdx0 = 0u;
                                    for (int k = 0; k < 4; ++k)
                                    {
                                        const float raw = std::isfinite(w4[k]) ? std::max(0.0f, w4[k]) : 0.0f;
                                        const float fl = std::floor(raw);
                                        const std::uint16_t ji = static_cast<std::uint16_t>(
                                            std::min<U32>(static_cast<U32>(fl), maxLocalJ));
                                        if (k == 0) fallbackIdx0 = ji;
                                        const float wf = std::clamp(raw - fl, 0.0f, 1.0f);
                                        if (wf > 1e-4f)
                                        {
                                            activeIdx[activeCnt] = ji;
                                            activeW[activeCnt] = wf;
                                            wSum += wf;
                                            ++activeCnt;
                                        }
                                    }
                                    if (activeCnt == 0u || wSum <= 1e-5f)
                                    {
                                        pv.localJoints[0] = fallbackIdx0;
                                        pv.localJoints[1] = 0u;
                                        pv.localJoints[2] = 0u;
                                        pv.localJoints[3] = 0u;
                                        pv.weights[0] = 1.0f;
                                        pv.weights[1] = 0.0f;
                                        pv.weights[2] = 0.0f;
                                        pv.weights[3] = 0.0f;
                                    }
                                    else
                                    {
                                        const float invSum = 1.0f / wSum;
                                        for (U32 k = 0u; k < 4u; ++k)
                                        {
                                            pv.localJoints[k] = (k < activeCnt) ? activeIdx[k] : 0u;
                                            pv.weights[k] = (k < activeCnt) ? (activeW[k] * invSum) : 0.0f;
                                        }
                                    }
                                }
                            }

                            sf.indices.reserve(iCount);
                            const U32 iStart = static_cast<U32>(rawIStart);
                            for (U32 ti = 0u; ti + 2u < iCount; ti += 3u)
                            {
                                const U32 i0 = isIdx16 ? static_cast<U32>(idx16[iStart + ti + 0u]) : idx32[iStart + ti + 0u];
                                const U32 i1 = isIdx16 ? static_cast<U32>(idx16[iStart + ti + 1u]) : idx32[iStart + ti + 1u];
                                const U32 i2 = isIdx16 ? static_cast<U32>(idx16[iStart + ti + 2u]) : idx32[iStart + ti + 2u];
                                if (i0 >= vStart && i0 < vStart + vCount &&
                                    i1 >= vStart && i1 < vStart + vCount &&
                                    i2 >= vStart && i2 < vStart + vCount)
                                {
                                    sf.indices.push_back(i0 - vStart);
                                    sf.indices.push_back(i1 - vStart);
                                    sf.indices.push_back(i2 - vStart);
                                }
                            }
                            if (sf.indices.size() >= 3u)
                            {
                                capturedFaces.push_back(std::move(sf));
                                ++capturedAttachmentFaceCount;
                            }
                        }
                    }
                }
            }

            // 2. Walk visible classic system avatar meshes (only when not alpha-masked out).
            auto walkClassicJoints = [&](auto& self, LLJoint* jt) -> void {
                if (!jt || nextMatIdx >= kProxyMaxMaterialsPerAvatar) return;
                LLAvatarJoint* avJ = static_cast<LLAvatarJoint*>(jt);
                if (!isProxyJointVisible(avJ)) return;
                for (LLAvatarJointMesh* part : avJ->mMeshParts)
                {
                    if (!part || !isProxyJointVisible(part) || nextMatIdx >= kProxyMaxMaterialsPerAvatar) continue;
                    F32 pR = 1.0f, pG = 1.0f, pB = 1.0f, pA = 1.0f;
                    part->getColor(&pR, &pG, &pB, &pA);
                    if (pA < 0.01f) continue;

                    LLPolyMesh* mesh = part->getMesh();
                    if (!mesh) continue;
                    const U32 numVerts = mesh->getNumVertices();
                    const U32 numFaces = mesh->getNumFaces();
                    if (numVerts < 3u || numVerts > 16384u || numFaces < 1u) continue;

                    const S32 meshId = static_cast<S32>(part->getMeshID());
                    // The avatar's own table: eyelashes wear the head bake, both eyeballs the eye bake.
                    // A skirt that is not worn has no bake and is left out here.
                    const auto* meshEntry = LLAvatarAppearance::getDictionary()->getMeshEntry(
                        static_cast<LLAvatarAppearanceDefines::EMeshIndex>(meshId));
                    LLViewerTexture* bakedTex =
                        meshEntry ? avatarp->getBakedTexture(static_cast<U8>(meshEntry->mBakedID)) : nullptr;
                    if (!bakedTex || bakedTex->getID() == IMG_INVISIBLE) continue;

                    const U32 partTexSlot = resolveWorldTextureSrvSlot(bakedTex, 0u, false, proxyTexGoalDim, false, true);
                    const U64 partTexKey = worldTextureKeyForTex(bakedTex);
                    refreshWorldTextureStats(bakedTex, proxyMinVsize, partTexSlot, false);
                    if (!firedodoIsWorldTexSrvSlot(partTexSlot) ||
                        (partTexKey != 0u && texSlotIsFullyTransparentByKey(partTexSlot, partTexKey)))
                    {
                        continue; // Hidden by BOM alpha mask (e.g., classic body underneath mesh body)
                    }
                    if (partTexKey != 0u)
                    {
                        harvestedTextureKeys.note(partTexSlot, partTexKey);
                        noteWorldTexSrvSlotDemand(nativeCutoverState(), partTexSlot, kWorldTexOwnerBitOtherAvatar, proxyTexGoalDim);
                    }

                    const bool isTrans = (meshId == 0 || meshId == 2 || part->isTransparent() || pA < 0.99f);
                    // Classic poly-mesh face key is purely meshId-based (no ephemeral avLocalId).
                    const std::uint64_t srcFaceId =
                        0x8000000000000000ULL | static_cast<std::uint64_t>(meshId & 0xFFFF);

                    ProxyFaceMaterialDesc matDesc{};
                    matDesc.sourceFaceId = srcFaceId;
                    matDesc.baseColorSlot = partTexSlot;
                    matDesc.baseColorTexKey = partTexKey;
                    matDesc.baseColorFactor = {pR, pG, pB, pA};
                    matDesc.materialParams = {0.55f, 0.04f, 0.0f, 0.0f};
                    matDesc.alphaCutoff = isTrans ? 0.01f : 0.35f;
                    matDesc.bucket = isTrans ? ProxyDrawBucket::AlphaBlend : ProxyDrawBucket::AlphaMaskOrHashedHair;
                    matDesc.useHashedAlpha = isTrans;
                    matDesc.texCoordScaleBias = {1.0f, 1.0f, matDesc.alphaCutoff, isTrans ? 1.0f : 0.0f};
                    matDesc.materialFlags = kFiredodoGpuSkinnedArenaFlag | 128u;

                    ProxyCachedMatSlot matSlot{};
                    matSlot.draw.drawId = dec.avLocalId;
                    matSlot.draw.textureSlot = partTexSlot;
                    matSlot.draw.pipelineKind = isTrans ? 2u : 1u;
                    matSlot.draw.blendMode = isTrans ? kFiredodoBlendAlphaInvSrcAlpha : 0u;
                    matSlot.draw.baseColor = matDesc.baseColorFactor;
                    matSlot.draw.materialParams = matDesc.materialParams;
                    matSlot.draw.texCoordScaleBias = matDesc.texCoordScaleBias;
                    matSlot.draw.materialFlags = matDesc.materialFlags;
                    matSlot.texKeys = {partTexKey, 0u, 0u, 0u};
                    matSlot.wantsBaseColorTex = true;

                    const std::uint16_t assignedMatIdx = nextMatIdx++;
                    capturedMats.push_back(matDesc);
                    capturedMatDraws.push_back(matSlot);

                    if (wantGeometryFaces)
                    {
                        const LLVector4a* coords = mesh->getCoords();
                        const LLVector4a* norms = mesh->getNormals();
                        const LLVector2* uvs = mesh->getTexCoords();
                        const LLPolyFace* faces = mesh->getFaces();
                        const F32* weights = mesh->hasWeights() ? mesh->getWeights() : nullptr;
                        LLPolyMesh* refMesh = mesh->getReferenceMesh();
                        if (coords && faces)
                        {
                            ProxySourceFace sf{};
                            sf.sourceFaceId = srcFaceId;
                            sf.ownerAttachmentId = 0u;
                            sf.materialIndex = assignedMatIdx;
                            sf.bucket = matDesc.bucket;
                            sf.isHairOrFineAlpha = isTrans;
                            sf.isBodySkin = (meshId == 1 || meshId == 3 || meshId == 4);

                            const U32 numJ = (refMesh && weights)
                                ? std::min<U32>(static_cast<U32>(refMesh->mJointRenderData.size()), 64u)
                                : 0u;
                            if (numJ > 0u)
                            {
                                sf.isRigidAttachment = false;
                                std::array<LLVector3, 64> pivots{};
                                bool lastPivotUp = false;
                                U32 pivotCnt = 0u;
                                for (U32 ji = 0u; ji < numJ; ++ji)
                                {
                                    const LLJointRenderData* jrd = refMesh->mJointRenderData[ji];
                                    const LLSkinJoint* sj = jrd ? jrd->mSkinJoint : nullptr;
                                    if (sj)
                                    {
                                        if (!lastPivotUp && pivotCnt < numJ) pivots[pivotCnt++] = sj->mRootToParentJointSkinOffset;
                                        if (pivotCnt < numJ) pivots[pivotCnt++] = sj->mRootToJointSkinOffset;
                                        lastPivotUp = true;
                                    }
                                    else
                                    {
                                        lastPivotUp = false;
                                    }
                                }
                                sf.localJointMap.resize(numJ);
                                for (U32 ji = 0u; ji < numJ; ++ji)
                                {
                                    const LLJointRenderData* jrd = refMesh->mJointRenderData[ji];
                                    std::uint16_t cj = 0u;
                                    if (jrd && jrd->mWorldMatrix)
                                    {
                                        const auto itJ = sJointMatPtrMap.find(jrd->mWorldMatrix);
                                        if (itJ != sJointMatPtrMap.end()) cj = itJ->second;
                                    }
                                    Mat3x4 invB = Mat3x4::identity();
                                    if (ji < pivotCnt)
                                    {
                                        invB.m[3] = pivots[ji].mV[0];
                                        invB.m[7] = pivots[ji].mV[1];
                                        invB.m[11] = pivots[ji].mV[2];
                                    }
                                    sf.localJointMap[ji].canonicalJointIdx = cj;
                                    sf.localJointMap[ji].invBind = invB;
                                }
                            }
                            else
                            {
                                sf.isRigidAttachment = true;
                                sf.rigidAttachJointIdx = 0u;
                                Mat3x4 invRoot = Mat3x4::identity();
                                invertAffineMat3x4(sJointWorlds[0], invRoot);
                                sf.bindShapeMatrix = mulMat3x4(invRoot, mat3x4FromLLMatrix4(part->getWorldMatrix()));
                            }

                            sf.vertices.resize(numVerts);
                            for (U32 vi = 0u; vi < numVerts; ++vi)
                            {
                                ProxySourceVertex& pv = sf.vertices[vi];
                                const F32* p = coords[vi].getF32ptr();
                                pv.pos[0] = std::isfinite(p[0]) ? p[0] : 0.0f;
                                pv.pos[1] = std::isfinite(p[1]) ? p[1] : 0.0f;
                                pv.pos[2] = std::isfinite(p[2]) ? p[2] : 0.0f;
                                if (norms)
                                {
                                    const F32* n = norms[vi].getF32ptr();
                                    pv.norm[0] = std::isfinite(n[0]) ? n[0] : 0.0f;
                                    pv.norm[1] = std::isfinite(n[1]) ? n[1] : 0.0f;
                                    pv.norm[2] = std::isfinite(n[2]) ? n[2] : 1.0f;
                                }
                                if (uvs)
                                {
                                    pv.uv[0] = uvs[vi].mV[0];
                                    pv.uv[1] = uvs[vi].mV[1];
                                }
                                if (numJ > 0u && weights)
                                {
                                    const float rawW = std::isfinite(weights[vi]) ? weights[vi] : 0.0f;
                                    const float wc = std::clamp(rawW, 0.0f, static_cast<float>(numJ - 1u));
                                    const U32 jf = static_cast<U32>(std::floor(wc));
                                    const U32 jn = std::min<U32>(jf + 1u, numJ - 1u);
                                    const float frac = std::clamp(wc - static_cast<float>(jf), 0.0f, 1.0f);
                                    pv.localJoints[0] = static_cast<std::uint16_t>(jf);
                                    pv.localJoints[1] = static_cast<std::uint16_t>(jn);
                                    pv.weights[0] = 1.0f - frac;
                                    pv.weights[1] = frac;
                                    pv.weights[2] = 0.0f;
                                    pv.weights[3] = 0.0f;
                                }
                            }
                            sf.indices.reserve(numFaces * 3u);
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
                                    sf.indices.push_back(static_cast<U32>(i0));
                                    sf.indices.push_back(static_cast<U32>(i1));
                                    sf.indices.push_back(static_cast<U32>(i2));
                                }
                            }
                            if (sf.indices.size() >= 3u)
                            {
                                capturedFaces.push_back(std::move(sf));
                                ++capturedAttachmentFaceCount;
                            }
                        }
                    }
                    break; // Highest active LOD per joint
                }
                for (LLJoint* ch : jt->mChildren)
                {
                    self(self, ch);
                }
            };
            if (avatarp->mRoot != nullptr)
            {
                walkClassicJoints(walkClassicJoints, avatarp->mRoot);
            }

            // R130: Update liveMatByFaceId map independently of geometry; NEVER shrink or shift
            // cachedMatDraws relative to readyProxy->materialFaceIds (eliminates OOB gDrawPackets TDR!).
            if (!capturedMatDraws.empty())
            {
                bool anyHairClassChanged = false;
                for (std::size_t mi = 0u; mi < capturedMatDraws.size(); ++mi)
                {
                    const auto fid = capturedMats[mi].sourceFaceId;
                    auto itPrev = entry->liveMatByFaceId.find(fid);
                    if (itPrev == entry->liveMatByFaceId.end() ||
                        itPrev->second.draw.hairClass != capturedMatDraws[mi].draw.hairClass ||
                        itPrev->second.draw.isFurShell != capturedMatDraws[mi].draw.isFurShell ||
                        itPrev->second.draw.furShellTier != capturedMatDraws[mi].draw.furShellTier)
                    {
                        anyHairClassChanged = true;
                    }
                    entry->liveMatByFaceId[fid] = capturedMatDraws[mi];
                }
                const std::uint64_t newMatHash = computeProxyMaterialHash(capturedMats);
                const bool matChanged = (newMatHash != entry->cachedMatHash);
                const bool alreadyHadMats = !entry->cachedMatDraws.empty();
                if (entry->readyProxy == nullptr)
                {
                    entry->cachedMatDraws = std::move(capturedMatDraws);
                }
                else if (matChanged || anyHairClassChanged || entry->hasUnreadyOrStaleTex || entry->cachedMatDraws.size() != entry->readyProxy->materialCount)
                {
                    entry->cachedMatDraws.clear(); // Rebuilt strictly 1:1 from readyProxy->materialFaceIds below
                }
                if (alreadyHadMats && matChanged && entry->readyProxy != nullptr)
                {
                    avatarProxyTelemetry().proxyMatOnlyUpdatesTotal.fetch_add(1u, std::memory_order_relaxed);
                }
                if (!entry->hasUnreadyOrStaleTex)
                {
                    entry->consecutiveUnreadyMatRefreshes = 0u;
                }
                else if (entry->consecutiveUnreadyMatRefreshes < 16u)
                {
                    ++entry->consecutiveUnreadyMatRefreshes;
                }
                entry->cachedMatHash = newMatHash;
                entry->lastMatRefreshFrame = frameNum;
                entry->lastMatRefreshDirtyEpoch = dec.attachmentDirtyEpoch;
            }

            if (wantGeometryFaces)
            {
                entry->lastCaptureAttemptFrame = frameNum;
                ++proxyCapturesThisFrame;
                // R132/R146/R147: If an avatar has 1 permanently missing/broken attachment VBO (common on SL
                // club outfits), allow building a temporary proxy from ready faces after 3 post-mesh-load
                // attempts (~1 s) once pending mesh downloads clear, AND mark builtWithIncompleteVbos=true
                // so needIncompleteUpgrade automatically upgrades it if cold VBOs finish building later.
                // Defer bare 0-attachment initial builds (roots==0, faces==3 classic body only)
                // when zeroRootPreDefer did not already skip (e.g. wrap/pending transition).
                const bool deferZeroRootInitialBuild =
                    needInitialBuild &&
                    entry->readyProxy == nullptr &&
                    attachments.rootCount == 0u &&
                    capturedAttachmentFaceCount == 0u &&
                    avatarp->hasPendingAttachedMeshes();
                const bool canAcceptPartialVboFallback =
                    anyMissingVbo &&
                    entry->readyProxy == nullptr &&
                    entry->incompleteVboCaptureAttempts >= 2u &&
                    !avatarp->hasPendingAttachedMeshes() &&
                    !deferZeroRootInitialBuild &&
                    (capturedAttachmentFaceCount > 0u || attachments.rootCount == 0u);
                if (anyMissingVbo && entry->readyProxy == nullptr && entry->incompleteVboCaptureAttempts < 255u)
                {
                    ++entry->incompleteVboCaptureAttempts;
                }
                const U32 minMeaningfulFaceDelta =
                    std::max<U32>(8u, entry->lastCapturedAttachmentFaceCount / 8u);
                const bool finalRetryAnyFaceGain =
                    (entry->incompleteRebuildRetries >= 3u) &&
                    !avatarp->hasPendingAttachedMeshes() &&
                    (capturedAttachmentFaceCount > entry->lastCapturedAttachmentFaceCount);
                const bool incompleteUpgradeImproved =
                    needIncompleteUpgrade &&
                    !capturedFaces.empty() &&
                    (!anyMissingVbo ||
                     capturedAttachmentFaceCount >= entry->lastCapturedAttachmentFaceCount + minMeaningfulFaceDelta ||
                     finalRetryAnyFaceGain);
                const U32 minMeaningfulLod3Delta =
                    std::max<U32>(2u, entry->lastCapturedLod3ObjCount / 4u);
                const bool coarseLodUpgradeImproved =
                    needCoarseLodUpgrade &&
                    !capturedFaces.empty() &&
                    (!anyCoarseSourceLod ||
                     capturedLod3MeshObjCount >= entry->lastCapturedLod3ObjCount + minMeaningfulLod3Delta);
                const bool shouldEnqueueBuild =
                    !capturedFaces.empty() &&
                    !deferZeroRootInitialBuild &&
                    ((needInitialBuild || outfitChanged)
                         ? (!anyMissingVbo || outfitChanged || canAcceptPartialVboFallback)
                         : (needIncompleteUpgrade
                                ? (incompleteUpgradeImproved || coarseLodUpgradeImproved)
                                : coarseLodUpgradeImproved));
                if (shouldEnqueueBuild)
                {
                    entry->initialCaptureFailStreak = 0u;
                    entry->zeroRootInitialWaitAttempts = 0u;
                    entry->firstZeroRootDeferFrame = 0u;
                    entry->firstOutfitChangePendingFrame = 0u;
                    const bool diagWasReady = (entry->readyProxy != nullptr);
                    const U32 diagPrevRoots = entry->lastCapturedRootCount;
                    const U32 diagPrevFaces = entry->lastCapturedAttachmentFaceCount;
                    const U32 diagPrevLod3 = entry->lastCapturedLod3ObjCount;
                    const U32 diagCurRoots = static_cast<U32>(attachments.rootCount);
                    if (!anyMissingVbo)
                    {
                        entry->incompleteVboCaptureAttempts = 0u;
                        entry->incompleteRebuildRetries = 0u;
                    }
                    else if (outfitChanged)
                    {
                        entry->incompleteRebuildRetries = 0u;
                        entry->incompleteUpgradeCount = 0u;
                    }
                    else if (incompleteUpgradeImproved && entry->incompleteUpgradeCount < 255u)
                    {
                        ++entry->incompleteUpgradeCount;
                    }
                    if (!anyCoarseSourceLod || outfitChanged)
                    {
                        entry->coarseLodUpgradeRetries = 0u;
                        if (outfitChanged)
                        {
                            entry->coarseLodUpgradeCount = 0u;
                        }
                    }
                    else if (coarseLodUpgradeImproved && entry->coarseLodUpgradeCount < 255u)
                    {
                        ++entry->coarseLodUpgradeCount;
                    }
                    entry->builtWithIncompleteVbos =
                        anyMissingVbo && (entry->incompleteUpgradeCount < kMaxIncompleteUpgradeRebuilds);
                    entry->builtWithCoarseSourceLod =
                        anyCoarseSourceLod && (entry->coarseLodUpgradeCount < kMaxCoarseLodUpgradeRebuilds);
                    entry->lastCapturedAttachmentFaceCount = capturedAttachmentFaceCount;
                    entry->lastCapturedRootCount = diagCurRoots;
                    entry->lastCapturedLod3ObjCount = capturedLod3MeshObjCount;
                    entry->lastCapturedOutfitSig = outfitSig;
                    // Sort faces by stable sourceFaceId and assign compact material indices 0..N-1
                    // so disk-cached .fpx1 blobs have identical material slot order across sessions.
                    std::sort(
                        capturedFaces.begin(),
                        capturedFaces.end(),
                        [](const ProxySourceFace& a, const ProxySourceFace& b) noexcept {
                            return a.sourceFaceId < b.sourceFaceId;
                        });
                    for (std::size_t fiSorted = 0u; fiSorted < capturedFaces.size(); ++fiSorted)
                    {
                        capturedFaces[fiSorted].materialIndex = static_cast<std::uint16_t>(
                            std::min<std::size_t>(fiSorted, kProxyMaxMaterialsPerAvatar - 1u));
                    }
                    const std::uint64_t geomHash = computeProxyGeometryHash(capturedFaces);
                    const bool diagSameHashBefore =
                        (entry->readyGeomHash == geomHash) ||
                        (entry->pendingReadyGeomHash == geomHash) ||
                        (entry->buildInFlight && entry->pendingGeomHash == geomHash);
                    // Persist only complete clothed builds to the .fpx1 disk cache so partial
                    // streaming builds do not churn out prior sessions' cached club avatars.
                    const bool allowDiskCacheSave = !anyMissingVbo && (attachments.rootCount > 0u);
                    // Fynd 12: Priority-order proxy builds (initial > rebuild, on-frustum > off-frustum,
                    // nearer > farther) so arriving nearby avatars build first during club storms.
                    const float buildPriority =
                        (!diagWasReady ? 1000.0f : 0.0f) +
                        (!dec.culledOffFrustum ? 200.0f : 0.0f) +
                        (100.0f / std::max(dec.distMeters, 1.0f));
                    const bool diagEnqueued = mgr.enqueueBuildMainThread(
                        dec.avLocalId, geomHash, std::move(capturedFaces), frameNum, sJointWorlds,
                        allowDiskCacheSave, buildPriority);
                    if (diagEnqueued && diagWasReady)
                    {
                        sLastProxyGlobalRebuildFrame = frameNum;
                    }
                    if (!gHeadlessClient)
                    {
                        if (diagEnqueued)
                        {
                            const char* diagReason = "initial";
                            if (!diagWasReady)
                            {
                                ++sProxyBuildDiagWindow.initEnq;
                            }
                            else if (outfitChanged && lateAttachmentsArrived)
                            {
                                diagReason = "outfit-late";
                                ++sProxyBuildDiagWindow.rebOutfitLate;
                            }
                            else if (outfitChanged)
                            {
                                diagReason = "outfit-other";
                                ++sProxyBuildDiagWindow.rebOutfitOther;
                            }
                            else if (incompleteUpgradeImproved)
                            {
                                diagReason = "incomplete-vbo";
                                ++sProxyBuildDiagWindow.rebIncomplete;
                            }
                            else
                            {
                                diagReason = "coarse-lod";
                                ++sProxyBuildDiagWindow.rebCoarseLod;
                            }
                            if (diagWasReady && sProxyBuildDiagWindow.eventLogsInWindow < 24u)
                            {
                                ++sProxyBuildDiagWindow.eventLogsInWindow;
                                LL_INFOS("Firedodo") << "[D3D12ProxyRebuild] frame=" << frameNum
                                    << " av=" << dec.avLocalId
                                    << " distM=" << dec.distMeters
                                    << " reason=" << diagReason
                                    << " roots=" << diagPrevRoots << "->" << diagCurRoots
                                    << " faces=" << diagPrevFaces << "->" << capturedAttachmentFaceCount
                                    << " lod3=" << diagPrevLod3 << "->" << capturedLod3MeshObjCount
                                    << " missVbo=" << (anyMissingVbo ? 1 : 0)
                                    << " coarseSrc=" << (anyCoarseSourceLod ? 1 : 0)
                                    << LL_ENDL;
                            }
                        }
                        else if (diagSameHashBefore)
                        {
                            ++sProxyBuildDiagWindow.skipSameHash;
                        }
                        else
                        {
                            ++sProxyBuildDiagWindow.skipQueueFull;
                        }
                    }
                }
                else
                {
                    if (!gHeadlessClient)
                    {
                        ++sProxyBuildDiagWindow.capRejected;
                    }
                    if (needInitialBuild)
                    {
                        if (capturedAttachmentFaceCount > entry->lastCapturedAttachmentFaceCount)
                        {
                            entry->lastCapturedAttachmentFaceCount = capturedAttachmentFaceCount;
                            entry->initialCaptureFailStreak = 0u;
                        }
                        else if (entry->initialCaptureFailStreak < 255u)
                        {
                            ++entry->initialCaptureFailStreak;
                        }
                    }
                    if (needIncompleteUpgrade)
                    {
                        if (entry->incompleteRebuildRetries < 255u)
                        {
                            ++entry->incompleteRebuildRetries;
                        }
                        if (!anyMissingVbo ||
                            (entry->incompleteRebuildRetries >= 4u && !avatarp->hasPendingAttachedMeshes()))
                        {
                            entry->builtWithIncompleteVbos = false;
                        }
                    }
                    if (needCoarseLodUpgrade)
                    {
                        if (entry->coarseLodUpgradeRetries < 255u)
                        {
                            ++entry->coarseLodUpgradeRetries;
                        }
                        if (!anyCoarseSourceLod || entry->coarseLodUpgradeRetries >= 2u)
                        {
                            entry->builtWithCoarseSourceLod = false;
                        }
                    }
                }
                if (nonInitialUpgradeCapture)
                {
                    ++sProxyUpgradeCapturesThisFrame;
                }
                sProxyCaptureWallMsThisFrame += std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - tProxyCaptureStart).count();
            }
            if (sample2bAvClock)
            {
                const double capMs = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - tProxyCaptureStart).count();
                if (wantGeometryFaces) clubAvatarLoop.proxyCapMs += capMs;
                else clubAvatarLoop.proxyMatMs += capMs;
            }
        }

        // If proxy isn't ready yet (worker still building first proxy), let normal 3D path draw this frame.
        if (!entry->readyProxy || entry->readyProxy->materialCount == 0u)
        {
            return false;
        }

        // Compute desired screen-height LOD tier upfront so staged rebuild swaps upload ONLY the
        // active tier before atomically retiring old GPU spans (zero blink, zero multi-tier churn).
        float screenHeightPx =
            (2.0f * std::max(0.5f, dec.halfHeight) / std::max(0.5f, dec.distMeters)) *
            static_cast<float>(std::max<U32>(height, 480u)) /
            std::max(0.25f, 2.0f * std::tan(0.5f * std::max(0.1f, fovY)));
        if (firedodo_d3d12_split_crowd_regulator::splitCrowdRegulatorEnvEnabled())
        {
            const std::uint8_t lodBias = static_cast<std::uint8_t>(
                firedodo_d3d12_split_crowd_regulator::splitCrowdRegulatorTelemetry()
                    .gpuProxyLodBias.load(std::memory_order_relaxed));
            screenHeightPx = firedodo_d3d12_split_crowd_regulator::applyProxyLodBiasToScreenHeight(
                screenHeightPx, lodBias);
        }
        ProxyLodTier desiredLodTier = selectProxyLodTierByScreenHeight(screenHeightPx, entry->activeLodTier);
        // Paket E/F/G/I: High tier preserves lock-border geometry (with permissive fallback on >2x UV stalls)
        // for close-up inspection up to 8.5 m (9.5 m hysteresis if already on High); idle High
        // spans retire after 180 frames while mid-range proxies beyond 8.5 m use sloppy-free
        // permissive Medium (~11k tris) with covered-skin inset protection.
        const float highTierMaxDist = (entry->activeLodTier == ProxyLodTier::High) ? 9.5f : 8.5f;
        if (desiredLodTier == ProxyLodTier::High && dec.distMeters > highTierMaxDist)
        {
            desiredLodTier = ProxyLodTier::Medium;
        }

        // Double-buffered atomic rebuild swap: upload desired tier of pendingReadyProxy first,
        // then retire old lodGpu spans and swap readyProxy in one step. Paced to <= 1 swap/frame.
        if (entry->pendingReadyProxy != nullptr && entry->pendingReadyProxy->materialCount > 0u)
        {
            static thread_local U32 sProxyStagedSwapFrame = 0xFFFFFFFFu;
            static thread_local U32 sProxyStagedSwapsThisFrame = 0u;
            if (sProxyStagedSwapFrame != frameNum)
            {
                sProxyStagedSwapFrame = frameNum;
                sProxyStagedSwapsThisFrame = 0u;
            }
            const bool swapDue =
                !isCameraMovingForBudget ||
                frameNum < entry->pendingReadySinceFrame ||
                (frameNum - entry->pendingReadySinceFrame) >= 60u;
            if (sProxyStagedSwapsThisFrame == 0u && swapDue &&
                sFrameRiggedBindUploadVerts < kMaxRiggedBindUploadVertsPerFrame)
            {
                const BuiltAvatarProxy& nextProxy = *entry->pendingReadyProxy;
                std::size_t swapTi = std::min<std::size_t>(
                    static_cast<std::size_t>(desiredLodTier), kProxyLodTierCount - 1u);
                constexpr std::size_t kSwapLowTi = kProxyLodTierCount - 1u;
                auto tryUploadPendingTier = [&](std::size_t candTi, ProxyLodGpuUploadState& outLg) noexcept -> bool {
                    if (candTi >= kProxyLodTierCount) return false;
                    const auto& candMesh = nextProxy.lods[candTi];
                    if (candMesh.vertices.empty() || candMesh.indices.size() < 3u || candMesh.skinChunks.empty())
                    {
                        return false;
                    }
                    const U32 candV = static_cast<U32>(candMesh.vertices.size());
                    const U32 candI = static_cast<U32>(candMesh.indices.size());
                    const U64 candBytes =
                        static_cast<U64>(candV) * firedodo_d3d12_compact_rigged_vb::activeRiggedBindStrideBytes() +
                        static_cast<U64>(candI) * sizeof(U32);
                    constexpr U32 kSwapVertCap = 393216u;
                    constexpr U64 kSwapByteCap = 24ull * 1024ull * 1024ull;
                    if (!gHeadlessClient && sFrameRiggedBindUploadVerts > 0u &&
                        (sFrameRiggedBindUploadVerts + candV > kSwapVertCap ||
                         sFrameRiggedBindUploadBytes + candBytes > kSwapByteCap))
                    {
                        return false;
                    }
                    if (sFrameRiggedBindUploadVerts + candV > kMaxRiggedBindUploadVertsPerFrame + 131072u)
                    {
                        return false;
                    }
                    const U32 effBindVertCap = riggedArenaEffectiveVertCap();
                    const U32 effBindIdxCap = riggedArenaEffectiveIndexCap();
                    const U32 othersVertCap = (effBindVertCap > kSelfRiggedBindReserveVerts)
                        ? (effBindVertCap - kSelfRiggedBindReserveVerts)
                        : effBindVertCap;
                    const U32 othersIdxCap = (effBindIdxCap > kSelfRiggedBindReserveIndices)
                        ? (effBindIdxCap - kSelfRiggedBindReserveIndices)
                        : effBindIdxCap;
                    U32 bindBaseVert = 0u;
                    U32 bindFirstIdx = 0u;
                    bool okV = allocRetiredRiggedArenaSpanOrBumpImpl(
                        sRiggedBindFreeVertSpans, sRiggedBindArenaTotalVerts, othersVertCap,
                        candV, bindBaseVert, sRiggedBindArenaDeadVerts, frameNum);
                    if (!okV)
                    {
                        return false;
                    }
                    bool okI = allocRetiredRiggedArenaSpanOrBumpImpl(
                        sRiggedBindFreeIdxSpans, sRiggedBindArenaTotalIndices, othersIdxCap,
                        candI, bindFirstIdx, sRiggedBindArenaDeadIndices, frameNum);
                    if (!okI)
                    {
                        sRiggedBindFreeVertSpans.push_back(RetiredRiggedArenaSpan{bindBaseVert, candV, frameNum});
                        sRiggedBindArenaDeadVerts += candV;
                        return false;
                    }
                    const U32 deltaVertStart = static_cast<U32>(sRiggedBindArenaDeltaVerts.size());
                    sRiggedBindArenaDeltaVerts.resize(static_cast<std::size_t>(deltaVertStart) + candV);
                    for (U32 vi = 0u; vi < candV; ++vi)
                    {
                        unpackBindVert40To64(
                            candMesh.vertices[vi],
                            sRiggedBindArenaDeltaVerts[static_cast<std::size_t>(deltaVertStart) + vi]);
                    }
                    appendCoalescedRiggedCopySpanImpl(sRiggedBindCopyVertSpans, bindBaseVert, deltaVertStart, candV);
                    const U32 deltaIdxStart = static_cast<U32>(sRiggedBindArenaDeltaIndices.size());
                    sRiggedBindArenaDeltaIndices.insert(
                        sRiggedBindArenaDeltaIndices.end(), candMesh.indices.begin(), candMesh.indices.end());
                    appendCoalescedRiggedCopySpanImpl(sRiggedBindCopyIdxSpans, bindFirstIdx, deltaIdxStart, candI);
                    sFrameRiggedBindUploadVerts += candV;
                    sFrameRiggedBindUploadBytes += candBytes;
                    outLg = ProxyLodGpuUploadState{};
                    outLg.arenaGeneration = sRiggedBindArenaGeneration;
                    outLg.arenaBaseVert = bindBaseVert;
                    outLg.arenaFirstIdx = bindFirstIdx;
                    outLg.arenaVertCount = candV;
                    outLg.arenaIdxCount = candI;
                    outLg.lastDrawnFrame = frameNum;
                    outLg.prevChunkPalettes.assign(candMesh.skinChunks.size(), {});
                    outLg.uploaded = true;
                    return true;
                };
                ProxyLodGpuUploadState swappedLg{};
                bool swapUploaded = tryUploadPendingTier(swapTi, swappedLg);
                if (!swapUploaded && swapTi != kSwapLowTi)
                {
                    swapTi = kSwapLowTi;
                    swapUploaded = tryUploadPendingTier(swapTi, swappedLg);
                }
                if (swapUploaded)
                {
                    for (auto& oldLg : entry->lodGpu)
                    {
                        if (oldLg.uploaded && oldLg.arenaGeneration == sRiggedBindArenaGeneration)
                        {
                            if (oldLg.arenaVertCount > 0u)
                            {
                                sRiggedBindFreeVertSpans.push_back(
                                    RetiredRiggedArenaSpan{oldLg.arenaBaseVert, oldLg.arenaVertCount, frameNum});
                                sRiggedBindArenaDeadVerts += oldLg.arenaVertCount;
                            }
                            if (oldLg.arenaIdxCount > 0u)
                            {
                                sRiggedBindFreeIdxSpans.push_back(
                                    RetiredRiggedArenaSpan{oldLg.arenaFirstIdx, oldLg.arenaIdxCount, frameNum});
                                sRiggedBindArenaDeadIndices += oldLg.arenaIdxCount;
                            }
                            if (oldLg.persistentSkinnedBaseVert != 0xFFFFFFFFu && oldLg.persistentSkinnedVertCap > 0u)
                            {
                                sSkinnedOutputFreeSpans.push_back(
                                    RetiredRiggedArenaSpan{
                                        oldLg.persistentSkinnedBaseVert, oldLg.persistentSkinnedVertCap, frameNum});
                                sSkinnedOutputArenaDeadVerts += oldLg.persistentSkinnedVertCap;
                            }
                        }
                        oldLg = ProxyLodGpuUploadState{};
                    }
                    entry->lodGpu[swapTi] = std::move(swappedLg);
                    entry->activeLodTier = static_cast<ProxyLodTier>(swapTi);
                    entry->readyProxy = std::move(entry->pendingReadyProxy);
                    entry->readyGeomHash = entry->pendingReadyGeomHash;
                    entry->pendingReadyGeomHash = 0u;
                    entry->pendingReadySinceFrame = 0u;
                    entry->releasedOld3DSlices = false;
                    entry->cachedMatDraws.clear();
                    entry->uniqueTexRefs.clear();
                    entry->usedCanonicalJoints.clear();
                    entry->cachedAnyMissingPrimaryTex = false;
                    entry->consecutiveUnreadyMatRefreshes = 0u;
                    ++sProxyStagedSwapsThisFrame;
                }
            }
        }

        const BuiltAvatarProxy& proxy = *entry->readyProxy;

        // R130 HARD INVARIANT: cachedMatDraws.size() MUST EQUAL proxy.materialCount verbatim,
        // matched 1:1 by proxy.materialFaceIds[mi], with a guaranteed safe white fallback on
        // every slot so VSDepthVelocityBindlessMain / VSLitMeshMain can NEVER read OOB gDrawPackets!
        if (entry->cachedMatDraws.size() != proxy.materialCount)
        {
            ProxyCachedMatSlot safeDefault{};
            safeDefault.draw.drawId = dec.avLocalId;
            safeDefault.draw.textureSlot = 2u;
            safeDefault.draw.pipelineKind = 0u;
            safeDefault.draw.useStaticArena = false;
            safeDefault.draw.materialFlags = kFiredodoGpuSkinnedArenaFlag | 128u;
            safeDefault.draw.baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
            safeDefault.draw.materialParams = {0.55f, 0.04f, 0.0f, 0.0f};
            safeDefault.draw.texCoordScaleBias = {1.0f, 1.0f, 0.0f, 0.0f};

            entry->cachedMatDraws.assign(proxy.materialCount, safeDefault);
            for (U32 mi = 0u; mi < proxy.materialCount; ++mi)
            {
                if (mi < proxy.materialFaceIds.size())
                {
                    const auto itM = entry->liveMatByFaceId.find(proxy.materialFaceIds[mi]);
                    if (itM != entry->liveMatByFaceId.end())
                    {
                        entry->cachedMatDraws[mi] = itM->second;
                    }
                }
            }
            // R133: Precompute deduplicated unique world-texture list for O(unique_tex) per-frame validation!
            entry->uniqueTexRefs.clear();
            entry->cachedAnyMissingPrimaryTex = false;
            auto addUniqueTexRef = [&](U32 slot, U64 key, bool isNorm) {
                if (!firedodoIsWorldTexSrvSlot(slot)) return;
                for (const auto& existing : entry->uniqueTexRefs)
                {
                    if (existing.slot == slot && existing.key == key && existing.isNormal == isNorm)
                    {
                        return;
                    }
                }
                entry->uniqueTexRefs.push_back(ProxyUniqueTexRef{slot, key, isNorm});
            };
            for (const auto& cs : entry->cachedMatDraws)
            {
                if (cs.wantsBaseColorTex && !firedodoIsWorldTexSrvSlot(cs.draw.textureSlot))
                {
                    entry->cachedAnyMissingPrimaryTex = true;
                }
                addUniqueTexRef(cs.draw.textureSlot, cs.texKeys[0], false);
                addUniqueTexRef(cs.draw.normalTextureSlot, cs.texKeys[1], true);
                addUniqueTexRef(cs.draw.ormTextureSlot, cs.texKeys[2], false);
                addUniqueTexRef(cs.draw.emissiveTextureSlot, cs.texKeys[3], false);
            }
        }
        if (entry->usedCanonicalJoints.empty() && !proxy.bonePalette.empty())
        {
            entry->usedCanonicalJoints.reserve(proxy.bonePalette.size());
            for (const auto& bp : proxy.bonePalette)
            {
                entry->usedCanonicalJoints.push_back(bp.canonicalJointIdx);
            }
            std::sort(entry->usedCanonicalJoints.begin(), entry->usedCanonicalJoints.end());
            entry->usedCanonicalJoints.erase(
                std::unique(entry->usedCanonicalJoints.begin(), entry->usedCanonicalJoints.end()),
                entry->usedCanonicalJoints.end());
        }
        std::size_t tierIdx = std::min<std::size_t>(
            static_cast<std::size_t>(desiredLodTier), kProxyLodTierCount - 1u);

        auto isTierUploadedAndReady = [&](std::size_t ti) noexcept -> bool {
            if (ti >= kProxyLodTierCount) return false;
            const auto& lm = proxy.lods[ti];
            const auto& g = entry->lodGpu[ti];
            return !lm.vertices.empty() && lm.indices.size() >= 3u && !lm.skinChunks.empty() &&
                   g.uploaded && g.arenaGeneration == sRiggedBindArenaGeneration &&
                   static_cast<U64>(g.arenaBaseVert) + static_cast<U64>(g.arenaVertCount) <=
                       static_cast<U64>(sRiggedBindArenaTotalVerts) &&
                   static_cast<U64>(g.arenaFirstIdx) + static_cast<U64>(g.arenaIdxCount) <=
                       static_cast<U64>(sRiggedBindArenaTotalIndices);
        };

        auto findUploadedFallbackTier = [&](std::size_t skipTi) noexcept -> std::size_t {
            // Prefer nearest tier (e.g. Medium when switching High<->Low) so camera movement never blinks!
            std::size_t bestTi = kProxyLodTierCount;
            std::size_t bestDist = kProxyLodTierCount + 1u;
            for (std::size_t alt = 0u; alt < kProxyLodTierCount; ++alt)
            {
                if (alt == skipTi || !isTierUploadedAndReady(alt)) continue;
                const std::size_t d = (alt > skipTi) ? (alt - skipTi) : (skipTi - alt);
                if (d < bestDist)
                {
                    bestDist = d;
                    bestTi = alt;
                }
            }
            return bestTi;
        };

        // R132/R140/R142: Give compact Animated Proxies dedicated upload headroom (+128K verts),
        // evict idle 3D rigged slices when RiggedBindArena / SkinnedOutputArena is tight (instead
        // of silently returning false and leaving avatars invisible!), fall back to any already-uploaded
        // tier OR to uploading the compact Low tier (~3K verts) using a dedicated emergency Low-tier
        // per-frame budget (independent of saturated 3D post-compaction upload frames!), and NEVER
        // overwrite entry->activeLodTier until the chosen tier is verified uploaded!
        constexpr U32 kProxyUploadBudgetBonusVerts = 131072u;
        constexpr U32 kProxyLowEmergencyVerts = 32768u;
        constexpr U32 kProxyDedicatedLowEmergencyPerFrameVerts = 131072u;
        constexpr U32 kProxyDedicatedLowMaxSingleVerts = 32768u;
        constexpr std::size_t kLowLodTierIdx = kProxyLodTierCount - 1u;
        const U32 proxyUploadVertCap = kMaxRiggedBindUploadVertsPerFrame + kProxyUploadBudgetBonusVerts;
        static thread_local U32 sProxyEmergencyLowUploadFrame = 0xFFFFFFFFu;
        static thread_local U32 sProxyEmergencyLowUploadVerts = 0u;
        static thread_local U32 sProxyHighTierUploadsThisFrame = 0u;
        if (sProxyEmergencyLowUploadFrame != frameNum)
        {
            sProxyEmergencyLowUploadFrame = frameNum;
            sProxyEmergencyLowUploadVerts = 0u;
            sProxyHighTierUploadsThisFrame = 0u;
        }

        auto tryUploadProxyLodTier = [&](std::size_t candTi, bool allowEmergencyBudget, bool hasVisibleFallbackTier, bool allowCloseHighBypass) noexcept -> bool {
            if (candTi >= kProxyLodTierCount) return false;
            const auto& candMesh = proxy.lods[candTi];
            if (candMesh.vertices.empty() || candMesh.indices.size() < 3u || candMesh.skinChunks.empty())
            {
                return false;
            }
            auto& candLg = entry->lodGpu[candTi];
            if (candLg.uploaded && candLg.arenaGeneration == sRiggedBindArenaGeneration &&
                isTierUploadedAndReady(candTi))
            {
                return true;
            }
            const U32 candV = static_cast<U32>(candMesh.vertices.size());
            const U32 candI = static_cast<U32>(candMesh.indices.size());
            // Paket E/J: Pace interactive non-Low (High/Medium) proxy uploads inside the 24 MiB / 393k vert
            // warm upload ring once at least one upload has occurred this frame (and pace High-tier
            // upgrades to 1/frame when a visible fallback tier is already on screen) so crowd arrivals
            // and post-compaction re-uploads never trigger 40-265 ms GpuSkinPrepare stalls. Compact
            // Low-tier emergency uploads remain uncapped by this guard so avatars never vanish.
            const bool bypassInteractiveCap =
                allowCloseHighBypass && candTi == 0u && sProxyHighTierUploadsThisFrame == 0u;
            if (!gHeadlessClient && (hasVisibleFallbackTier || candTi < kLowLodTierIdx))
            {
                if (hasVisibleFallbackTier && candTi == 0u && sProxyHighTierUploadsThisFrame >= 1u)
                {
                    return false;
                }
                constexpr U32 kInteractiveProxyUpgradeVertCap = 393216u;
                constexpr U64 kInteractiveProxyUpgradeByteCap = 24ull * 1024ull * 1024ull;
                const U64 candBytes =
                    static_cast<U64>(candV) * firedodo_d3d12_compact_rigged_vb::activeRiggedBindStrideBytes() +
                    static_cast<U64>(candI) * sizeof(U32);
                if (!bypassInteractiveCap &&
                    sFrameRiggedBindUploadVerts > 0u &&
                    (sFrameRiggedBindUploadVerts + candV > kInteractiveProxyUpgradeVertCap ||
                     sFrameRiggedBindUploadBytes + candBytes > kInteractiveProxyUpgradeByteCap))
                {
                    return false;
                }
            }
            const U32 effUploadCap = allowEmergencyBudget
                ? (proxyUploadVertCap + kProxyLowEmergencyVerts)
                : proxyUploadVertCap;
            const bool usedDedicatedLowEmergency =
                allowEmergencyBudget &&
                candTi == kLowLodTierIdx &&
                candV <= kProxyDedicatedLowMaxSingleVerts &&
                (sFrameRiggedBindUploadVerts + candV > effUploadCap) &&
                (sProxyEmergencyLowUploadVerts + candV <= kProxyDedicatedLowEmergencyPerFrameVerts);
            if (!usedDedicatedLowEmergency && (sFrameRiggedBindUploadVerts + candV > effUploadCap))
            {
                return false;
            }
            const U32 effBindVertCap = riggedArenaEffectiveVertCap();
            const U32 effBindIdxCap = riggedArenaEffectiveIndexCap();
            const U32 othersVertCap = (effBindVertCap > kSelfRiggedBindReserveVerts)
                ? (effBindVertCap - kSelfRiggedBindReserveVerts)
                : effBindVertCap;
            const U32 othersIdxCap = (effBindIdxCap > kSelfRiggedBindReserveIndices)
                ? (effBindIdxCap - kSelfRiggedBindReserveIndices)
                : effBindIdxCap;

            U32 bindBaseVert = 0u;
            U32 bindFirstIdx = 0u;
            bool okV = allocRetiredRiggedArenaSpanOrBumpImpl(
                sRiggedBindFreeVertSpans, sRiggedBindArenaTotalVerts, othersVertCap,
                candV, bindBaseVert, sRiggedBindArenaDeadVerts, frameNum);
            if (!okV)
            {
                evictIdleRiggedSlicesForArenaSpace(
                    nullptr, RiggedBindPressure::BindVertexArena, candV, candI, 0u);
                okV = allocRetiredRiggedArenaSpanOrBumpImpl(
                    sRiggedBindFreeVertSpans, sRiggedBindArenaTotalVerts, othersVertCap,
                    candV, bindBaseVert, sRiggedBindArenaDeadVerts, frameNum);
            }
            bool okI = okV && allocRetiredRiggedArenaSpanOrBumpImpl(
                sRiggedBindFreeIdxSpans, sRiggedBindArenaTotalIndices, othersIdxCap,
                candI, bindFirstIdx, sRiggedBindArenaDeadIndices, frameNum);
            if (okV && !okI)
            {
                evictIdleRiggedSlicesForArenaSpace(
                    nullptr, RiggedBindPressure::BindIndexArena, 0u, candI, 0u);
                okI = allocRetiredRiggedArenaSpanOrBumpImpl(
                    sRiggedBindFreeIdxSpans, sRiggedBindArenaTotalIndices, othersIdxCap,
                    candI, bindFirstIdx, sRiggedBindArenaDeadIndices, frameNum);
            }
            if (!okI)
            {
                if (okV)
                {
                    sRiggedBindFreeVertSpans.push_back(RetiredRiggedArenaSpan{bindBaseVert, candV, frameNum});
                    sRiggedBindArenaDeadVerts += candV;
                }
                return false;
            }
            const U32 deltaVertStart = static_cast<U32>(sRiggedBindArenaDeltaVerts.size());
            sRiggedBindArenaDeltaVerts.resize(static_cast<std::size_t>(deltaVertStart) + candV);
            for (U32 vi = 0u; vi < candV; ++vi)
            {
                unpackBindVert40To64(
                    candMesh.vertices[vi],
                    sRiggedBindArenaDeltaVerts[static_cast<std::size_t>(deltaVertStart) + vi]);
            }
            appendCoalescedRiggedCopySpanImpl(sRiggedBindCopyVertSpans, bindBaseVert, deltaVertStart, candV);

            const U32 deltaIdxStart = static_cast<U32>(sRiggedBindArenaDeltaIndices.size());
            sRiggedBindArenaDeltaIndices.insert(
                sRiggedBindArenaDeltaIndices.end(), candMesh.indices.begin(), candMesh.indices.end());
            appendCoalescedRiggedCopySpanImpl(sRiggedBindCopyIdxSpans, bindFirstIdx, deltaIdxStart, candI);

            if (usedDedicatedLowEmergency)
            {
                sProxyEmergencyLowUploadVerts += candV;
            }
            if (candTi == 0u)
            {
                ++sProxyHighTierUploadsThisFrame;
            }
            sFrameRiggedBindUploadVerts += candV;
            sFrameRiggedBindUploadBytes +=
                static_cast<U64>(candV) * firedodo_d3d12_compact_rigged_vb::activeRiggedBindStrideBytes() +
                static_cast<U64>(candI) * sizeof(U32);

            candLg.arenaGeneration = sRiggedBindArenaGeneration;
            candLg.arenaBaseVert = bindBaseVert;
            candLg.arenaFirstIdx = bindFirstIdx;
            candLg.arenaVertCount = candV;
            candLg.arenaIdxCount = candI;
            candLg.persistentSkinnedBaseVert = 0xFFFFFFFFu;
            candLg.persistentSkinnedVertCap = 0u;
            candLg.lastGpuSkinnedFrame = 0u;
            candLg.lastDrawnFrame = frameNum;
            candLg.lastPoseHash = 0u;
            candLg.prevChunkPalettes.assign(candMesh.skinChunks.size(), {});
            candLg.interpStartChunkPalettes.clear();
            candLg.interpTargetChunkPalettes.clear();
            candLg.interpSpanFrames = 1u;
            candLg.interpStepFrames = 0u;
            candLg.interpActive = false;
            candLg.uploaded = true;
            return true;
        };

        if (!isTierUploadedAndReady(tierIdx))
        {
            const std::size_t preFallbackTi = findUploadedFallbackTier(tierIdx);
            const bool closeHighUpgrade = (tierIdx == 0u && dec.distMeters <= 8.0f);
            const bool allowEmergencyDesired =
                ((preFallbackTi >= kProxyLodTierCount) && (tierIdx == kLowLodTierIdx)) || closeHighUpgrade;
            if (!tryUploadProxyLodTier(tierIdx, allowEmergencyDesired, preFallbackTi < kProxyLodTierCount, closeHighUpgrade))
            {
                if (preFallbackTi < kProxyLodTierCount)
                {
                    tierIdx = preFallbackTi;
                }
                else if (tierIdx != kLowLodTierIdx && tryUploadProxyLodTier(kLowLodTierIdx, true, false, false))
                {
                    tierIdx = kLowLodTierIdx;
                }
                else
                {
                    return false;
                }
            }
        }
        const BuiltProxyLodLevel* lodMeshPtr = &proxy.lods[tierIdx];
        if (lodMeshPtr->vertices.empty() || lodMeshPtr->indices.size() < 3u || lodMeshPtr->skinChunks.empty())
        {
            return false;
        }
        ProxyLodGpuUploadState* lgPtr = &entry->lodGpu[tierIdx];
        U32 vCount = static_cast<U32>(lodMeshPtr->vertices.size());

        auto ensureSkinnedSlotForTier = [&](ProxyLodGpuUploadState& tierLg, const BuiltProxyLodLevel& tierMesh, U32 tierVerts) noexcept -> bool {
            if (tierLg.persistentSkinnedBaseVert != 0xFFFFFFFFu &&
                tierLg.persistentSkinnedVertCap >= tierVerts &&
                static_cast<U64>(tierLg.persistentSkinnedBaseVert) + static_cast<U64>(tierVerts) <=
                    static_cast<U64>(sSkinnedOutputArenaTotalVerts))
            {
                return true;
            }
            const U32 effSkinnedCap = riggedArenaEffectiveSkinnedCap();
            U32 skinnedBaseVert = 0u;
            bool okSk = allocRetiredRiggedArenaSpanOrBumpImpl(
                sSkinnedOutputFreeSpans, sSkinnedOutputArenaTotalVerts, effSkinnedCap,
                tierVerts, skinnedBaseVert, sSkinnedOutputArenaDeadVerts, frameNum);
            if (!okSk)
            {
                evictIdleRiggedSlicesForArenaSpace(
                    nullptr, RiggedBindPressure::SkinnedOutputArena, 0u, 0u, tierVerts);
                okSk = allocRetiredRiggedArenaSpanOrBumpImpl(
                    sSkinnedOutputFreeSpans, sSkinnedOutputArenaTotalVerts, effSkinnedCap,
                    tierVerts, skinnedBaseVert, sSkinnedOutputArenaDeadVerts, frameNum);
            }
            if (!okSk)
            {
                return false;
            }
            tierLg.persistentSkinnedBaseVert = skinnedBaseVert;
            tierLg.persistentSkinnedVertCap = tierVerts;
            tierLg.lastGpuSkinnedFrame = 0u;
            tierLg.lastPoseHash = 0u;
            tierLg.prevChunkPalettes.assign(tierMesh.skinChunks.size(), {});
            tierLg.interpStartChunkPalettes.clear();
            tierLg.interpTargetChunkPalettes.clear();
            tierLg.interpSpanFrames = 1u;
            tierLg.interpStepFrames = 0u;
            tierLg.interpActive = false;
            return true;
        };

        if (!ensureSkinnedSlotForTier(*lgPtr, *lodMeshPtr, vCount))
        {
            const std::size_t altTi = findUploadedFallbackTier(tierIdx);
            if (altTi >= kProxyLodTierCount)
            {
                return false;
            }
            const auto& altMesh = proxy.lods[altTi];
            auto& altLg = entry->lodGpu[altTi];
            const U32 altV = static_cast<U32>(altMesh.vertices.size());
            if (!ensureSkinnedSlotForTier(altLg, altMesh, altV))
            {
                return false;
            }
            tierIdx = altTi;
            lodMeshPtr = &altMesh;
            lgPtr = &altLg;
            vCount = altV;
        }
        const BuiltProxyLodLevel& lodMesh = *lodMeshPtr;
        ProxyLodGpuUploadState& lg = *lgPtr;

        // Hard GPU bounds safety guard: never submit an out-of-range skin job or draw!
        if (static_cast<U64>(lg.arenaBaseVert) + static_cast<U64>(lg.arenaVertCount) >
                static_cast<U64>(sRiggedBindArenaTotalVerts) ||
            static_cast<U64>(lg.arenaFirstIdx) + static_cast<U64>(lg.arenaIdxCount) >
                static_cast<U64>(sRiggedBindArenaTotalIndices) ||
            static_cast<U64>(lg.persistentSkinnedBaseVert) + static_cast<U64>(lg.arenaVertCount) >
                static_cast<U64>(sSkinnedOutputArenaTotalVerts))
        {
            lg.uploaded = false;
            lg.persistentSkinnedBaseVert = 0xFFFFFFFFu;
            lg.persistentSkinnedVertCap = 0u;
            return false;
        }
        entry->activeLodTier = static_cast<ProxyLodTier>(tierIdx);
        if (tierIdx > 0u && (dec.distMeters <= 8.5f || tierIdx > static_cast<std::size_t>(desiredLodTier)))
        {
            struct ProxyHeldState
            {
                U32 startFrame = 0u;
                U32 lastSeenFrame = 0u;
                U32 lastLogFrame = 0u;
            };
            static thread_local std::unordered_map<U32, ProxyHeldState> sProxyHeld;
            if (sProxyHeld.size() > 256u)
            {
                for (auto it = sProxyHeld.begin(); it != sProxyHeld.end(); )
                {
                    if (frameNum > it->second.lastSeenFrame + 600u)
                    {
                        it = sProxyHeld.erase(it);
                    }
                    else
                    {
                        ++it;
                    }
                }
            }
            ProxyHeldState& hs = sProxyHeld[dec.avLocalId];
            if (hs.startFrame == 0u || frameNum > hs.lastSeenFrame + 60u)
            {
                hs.startFrame = frameNum;
            }
            hs.lastSeenFrame = frameNum;
            if (frameNum >= hs.startFrame + 120u &&
                (hs.lastLogFrame == 0u || frameNum >= hs.lastLogFrame + 600u))
            {
                hs.lastLogFrame = frameNum;
                std::string user = avatarp ? avatarp->getFullname() : std::string();
                LLAvatarName avName;
                std::string display = (avatarp && LLAvatarNameCache::get(avatarp->getID(), &avName))
                    ? avName.getDisplayName()
                    : std::string();
                const auto& highMesh = proxy.lods[0];
                const bool hasHigh =
                    !highMesh.vertices.empty() && highMesh.indices.size() >= 3u && !highMesh.skinChunks.empty();
                const bool highUploaded = isTierUploadedAndReady(0u);
                LL_INFOS("Firedodo") << "[D3D12ProxyLodHeld] frame=" << frameNum
                                     << " av=" << dec.avLocalId
                                     << " user=\"" << user << "\""
                                     << " display=\"" << display << "\""
                                     << " distM=" << dec.distMeters
                                     << " hPx=" << screenHeightPx
                                     << " tier=" << tierIdx
                                     << " wantTier=" << static_cast<std::size_t>(desiredLodTier)
                                     << " heldFrames=" << (frameNum - hs.startFrame)
                                     << " hasHigh=" << (hasHigh ? 1 : 0)
                                     << " highUploaded=" << (highUploaded ? 1 : 0)
                                     << " highV=" << highMesh.vertices.size()
                                     << " upV=" << sFrameRiggedBindUploadVerts
                                     << " capV=" << proxyUploadVertCap
                                     << LL_ENDL;
            }
        }

        // Dispatch batched GPU skinning for each <=256-bone chunk with continuous bone-palette
        // interpolation between skeleton cadence keyframes (smooth monitor-rate motion + accurate
        // per-frame TAA/DLSS motion vectors without extra SL skeleton CPU cost).
        const bool firstSkin = (lg.lastGpuSkinnedFrame == 0u);
        const bool cadenceHit = firstSkin ||
            dec.proxyCrossfadeActive ||
            firedodo_d3d12_avatar_skin_cadence::refreshesThisFrame(dec.skinCadence, frameNum, dec.skinStagger);
        const bool allowPoseInterp =
            !firstSkin &&
            !dec.proxyCrossfadeActive &&
            !frameCameraTeleportCut32m &&
            (dec.skinCadence > 1u) &&
            (dec.distMeters <= 28.0f);
        bool usePrevSkinnedPos = false;
        auto dispatchChunkSkinPalette = [&](
            std::size_t ci,
            const ProxySkinChunk& ch,
            const float* currData,
            std::size_t floatCount,
            bool canUsePrevHistory) {
            const U32 boneCount = static_cast<U32>(ch.paletteIndices.size());
            const U32 rowOffsetFloat4 = static_cast<U32>(sCurrBonePaletteFloat4.size() / 4u);
            const std::size_t currStart = sCurrBonePaletteFloat4.size();
            sCurrBonePaletteFloat4.insert(sCurrBonePaletteFloat4.end(), currData, currData + floatCount);

            auto& prevRows = lg.prevChunkPalettes[ci];
            const bool chunkHasPrev = canUsePrevHistory && (prevRows.size() == floatCount);
            if (chunkHasPrev)
            {
                // Preserve sPrevBonePaletteFloat4 lazy lock-step invariant with sCurrBonePaletteFloat4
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
                    sPrevBonePaletteFloat4.end(), prevRows.begin(), prevRows.end());
                usePrevSkinnedPos = true;
            }
            else if (sFrameHasAnyValidPrevBonePalette)
            {
                sPrevBonePaletteFloat4.insert(
                    sPrevBonePaletteFloat4.end(),
                    sCurrBonePaletteFloat4.begin() + static_cast<std::ptrdiff_t>(currStart),
                    sCurrBonePaletteFloat4.end());
            }

            prevRows.assign(currData, currData + floatCount);

            GpuSkinJob32 job{};
            job.bindBaseVert = lg.arenaBaseVert + ch.firstVertex;
            job.vertexCount = ch.vertexCount;
            job.outSkinnedBaseVert = lg.persistentSkinnedBaseVert + ch.firstVertex;
            job.currPaletteRowOffset = rowOffsetFloat4;
            job.prevPaletteRowOffset = rowOffsetFloat4;
            job.maxPaletteJoints = boneCount;
            job.flags = chunkHasPrev ? kFiredodoSkinJobFlagUsePrevPalette : 0u;
            job.pad1 = 0u;
            sFrameGpuSkinJobs.push_back(job);
            sFrameGpuSkinVertsDispatched += ch.vertexCount;
        };

        auto advanceInterpolatedSkinFrame = [&]() noexcept -> bool {
            if (!lg.interpActive ||
                frameCameraTeleportCut32m ||
                lg.interpStepFrames >= lg.interpSpanFrames ||
                lg.prevChunkPalettes.size() != lodMesh.skinChunks.size() ||
                lg.interpStartChunkPalettes.size() != lodMesh.skinChunks.size() ||
                lg.interpTargetChunkPalettes.size() != lodMesh.skinChunks.size())
            {
                lg.interpActive = false;
                return false;
            }
            ++lg.interpStepFrames;
            const float alpha = std::min(
                1.0f,
                static_cast<float>(lg.interpStepFrames) /
                    static_cast<float>(std::max<U32>(1u, lg.interpSpanFrames)));
            static thread_local std::vector<float> sBlendedChunkPal;
            bool dispatchedAny = false;
            for (std::size_t ci = 0u; ci < lodMesh.skinChunks.size(); ++ci)
            {
                const ProxySkinChunk& ch = lodMesh.skinChunks[ci];
                if (ch.vertexCount == 0u || ch.paletteIndices.empty()) continue;
                const std::size_t floatCount = ch.paletteIndices.size() * 12u;
                const auto& startPal = lg.interpStartChunkPalettes[ci];
                const auto& targetPal = lg.interpTargetChunkPalettes[ci];
                if (startPal.size() != floatCount || targetPal.size() != floatCount) continue;
                sBlendedChunkPal.resize(floatCount);
                blendProxyBonePalette(startPal.data(), targetPal.data(), alpha, floatCount, sBlendedChunkPal.data());
                dispatchChunkSkinPalette(ci, ch, sBlendedChunkPal.data(), floatCount, true);
                dispatchedAny = true;
            }
            if (lg.interpStepFrames >= lg.interpSpanFrames)
            {
                lg.interpActive = false;
            }
            if (dispatchedAny)
            {
                lg.lastGpuSkinnedFrame = frameNum;
            }
            return dispatchedAny;
        };

        if (cadenceHit)
        {
            if (!gatheredJoints && !entry->usedCanonicalJoints.empty())
            {
                gatherAvatarSparseJointWorlds(avatarp, entry->usedCanonicalJoints, sJointWorlds);
                gatheredJoints = true;
            }
            else
            {
                ensureJointsGathered(false);
            }
            const std::uint64_t poseHash = !entry->usedCanonicalJoints.empty()
                ? computeProxySparsePoseHash(entry->usedCanonicalJoints, sJointWorlds)
                : computeProxyPoseHash(proxy, sJointWorlds);
            if (firstSkin || poseHash != lg.lastPoseHash)
            {
                const std::size_t chunkCnt = lodMesh.skinChunks.size();
                if (lg.prevChunkPalettes.size() != chunkCnt)
                {
                    lg.prevChunkPalettes.assign(chunkCnt, {});
                }
                if (lg.interpStartChunkPalettes.size() != chunkCnt)
                {
                    lg.interpStartChunkPalettes.assign(chunkCnt, {});
                }
                if (lg.interpTargetChunkPalettes.size() != chunkCnt)
                {
                    lg.interpTargetChunkPalettes.assign(chunkCnt, {});
                }
                const bool canUsePrevHistory =
                    !firstSkin &&
                    !frameCameraTeleportCut32m &&
                    (frameNum >= lg.lastGpuSkinnedFrame) &&
                    ((frameNum - lg.lastGpuSkinnedFrame) <= std::max<U32>(2u, dec.skinCadence + 1u));

                static thread_local std::vector<float> sEvalChunkPal;
                static thread_local std::vector<float> sStepChunkPal;
                const U32 spanFrames = std::clamp<U32>(dec.skinCadence, 2u, 6u);
                const float firstAlpha = 1.0f / static_cast<float>(spanFrames);
                bool anyChunkInterpolating = false;

                for (std::size_t ci = 0u; ci < chunkCnt; ++ci)
                {
                    const ProxySkinChunk& ch = lodMesh.skinChunks[ci];
                    if (ch.vertexCount == 0u || ch.paletteIndices.empty()) continue;

                    const std::size_t floatCount = ch.paletteIndices.size() * 12u;
                    sEvalChunkPal.resize(floatCount);
                    evaluateProxyChunkBonePalette(
                        proxy.bonePalette,
                        ch.paletteIndices,
                        sJointWorlds.data(),
                        sJointWorlds.size(),
                        sEvalChunkPal.data());

                    auto& prevRows = lg.prevChunkPalettes[ci];
                    const bool chunkCanInterp =
                        allowPoseInterp &&
                        canUsePrevHistory &&
                        prevRows.size() == floatCount &&
                        canInterpolateProxyBonePalette(prevRows.data(), sEvalChunkPal.data(), floatCount, 0.75f);
                    if (chunkCanInterp)
                    {
                        lg.interpStartChunkPalettes[ci] = prevRows;
                        lg.interpTargetChunkPalettes[ci] = sEvalChunkPal;
                        sStepChunkPal.resize(floatCount);
                        blendProxyBonePalette(
                            lg.interpStartChunkPalettes[ci].data(),
                            lg.interpTargetChunkPalettes[ci].data(),
                            firstAlpha,
                            floatCount,
                            sStepChunkPal.data());
                        dispatchChunkSkinPalette(ci, ch, sStepChunkPal.data(), floatCount, true);
                        anyChunkInterpolating = true;
                    }
                    else
                    {
                        lg.interpStartChunkPalettes[ci] = sEvalChunkPal;
                        lg.interpTargetChunkPalettes[ci] = sEvalChunkPal;
                        dispatchChunkSkinPalette(ci, ch, sEvalChunkPal.data(), floatCount, canUsePrevHistory);
                    }
                }
                lg.interpSpanFrames = anyChunkInterpolating ? spanFrames : 1u;
                lg.interpStepFrames = anyChunkInterpolating ? 1u : 0u;
                lg.interpActive = anyChunkInterpolating;
                lg.lastPoseHash = poseHash;
                lg.lastGpuSkinnedFrame = frameNum;
            }
            else if (!advanceInterpolatedSkinFrame())
            {
                ++sFrameGpuSkinPoseCacheHits;
            }
        }
        else if (!advanceInterpolatedSkinFrame())
        {
            ++sFrameGpuSkinPoseCacheHits;
        }

        // Emit contiguous material slice into proxyMaterialDraws and 1-3 merged bucket draws into mergedDraws.
        const U32 matCount = static_cast<U32>(entry->cachedMatDraws.size());
        if (matCount == 0u || matCount != proxy.materialCount || matCount > kProxyMaxMaterialsPerAvatar)
        {
            return false;
        }
        const U32 firstMatSlot = static_cast<U32>(proxyMaterialDraws.size());
        const std::uint8_t proxyDitherCov =
            (dec.proxyCrossfadeActive && dec.ditherCoverage3D >= 1u && dec.ditherCoverage3D <= 254u)
                ? static_cast<std::uint8_t>(255u - dec.ditherCoverage3D)
                : 255u;
        const std::uint8_t proxyInvertBayer =
            (proxyDitherCov >= 1u && proxyDitherCov <= 254u) ? 1u : 0u;
        const std::array<float, 16> camRelIdentity = {
            1.0f, 0.0f, 0.0f, -camOriginArr[0],
            0.0f, 1.0f, 0.0f, -camOriginArr[1],
            0.0f, 0.0f, 1.0f, -camOriginArr[2],
            0.0f, 0.0f, 0.0f,  1.0f};
        // Round 138/145: Cache each proxy's packed 128-byte FiredodoProxyMaterialDrawEntry slice
        // AND its verified world-texture epoch so steady-state frames skip ~2K/frame cross-TU
        // cachedWorldTextureSlotMatchesKey atomic checks when neither worldTexCommitSerialAtomic
        // nor worldGpuBudgetEvictionsTotal changed (with 1-in-16f periodic re-verify + 1-in-8f
        // demand tracking, while harvestedTextureKeys.note() still runs every frame for VRAM safety).
        struct CompactProxyMatSliceCache
        {
            const void* readyProxyPtr = nullptr;
            const void* cachedMatDrawsData = nullptr;
            std::uint64_t cachedMatHash = 0u;
            U32 lastMatRefreshFrame = 0u;
            U32 matCount = 0u;
            S32 lastBaseVertex = -1;
            bool lastUsePrevSkinnedPos = false;
            std::uint8_t lastDitherCov = 255u;
            std::uint8_t lastInvertBayer = 0u;
            bool bodyIsBaked = false;
            bool hasEyeCorneaOverlay = false;
            bool anyTexMatrix = false;
            U32 lastSeenFrame = 0u;
            U64 verifiedTexCommitEpoch = 0u;
            U64 verifiedEvictEpoch = 0u;
            bool verifiedAllUniqueSlotsValid = false;
            std::vector<FiredodoProxyMaterialDrawEntry> entries;
        };
        static thread_local std::unordered_map<U32, CompactProxyMatSliceCache> sCompactProxyMatCache;
        static thread_local U32 sCompactProxyMatLastPruneFrame = 0u;
        if (sCompactProxyMatCache.size() > 160u &&
            (frameNum < sCompactProxyMatLastPruneFrame || (frameNum - sCompactProxyMatLastPruneFrame) >= 256u))
        {
            sCompactProxyMatLastPruneFrame = frameNum;
            const U32 curPruneFrameNum = frameNum;
            std::erase_if(sCompactProxyMatCache, [curPruneFrameNum](const auto& kv) noexcept {
                return curPruneFrameNum < kv.second.lastSeenFrame ||
                       (curPruneFrameNum - kv.second.lastSeenFrame) > 600u;
            });
        }
        auto& cutStateProxyTex = nativeCutoverState();
        const U64 curProxyTexCommitEpoch =
            cutStateProxyTex.worldTexCommitSerialAtomic.load(std::memory_order_acquire);
        const U64 curProxyTexEvictEpoch = cutStateProxyTex.worldGpuBudgetEvictionsTotal;
        auto& cache = sCompactProxyMatCache[dec.avLocalId];
        cache.lastSeenFrame = frameNum;
        bool proxyHasEyeCorneaOverlay = dec.hasEyeCorneaOverlay;
        for (U32 mi = 0u; mi < matCount; ++mi)
        {
            if (entry->cachedMatDraws[mi].draw.isEyeCorneaOverlayCandidate)
            {
                proxyHasEyeCorneaOverlay = true;
                dec.observedEyeCorneaOverlayThisFrame = true;
                break;
            }
        }
        const bool cacheMetaMatches =
            cache.readyProxyPtr == entry->readyProxy.get() &&
            cache.cachedMatDrawsData == entry->cachedMatDraws.data() &&
            cache.cachedMatHash == entry->cachedMatHash &&
            cache.lastMatRefreshFrame == entry->lastMatRefreshFrame &&
            cache.bodyIsBaked == dec.bodyIsBaked &&
            cache.hasEyeCorneaOverlay == proxyHasEyeCorneaOverlay &&
            cache.matCount == matCount &&
            cache.entries.size() == matCount;
        const bool fastVerifyUniqueSlots =
            cacheMetaMatches &&
            cache.verifiedAllUniqueSlotsValid &&
            cache.verifiedTexCommitEpoch == curProxyTexCommitEpoch &&
            cache.verifiedEvictEpoch == curProxyTexEvictEpoch &&
            (((frameNum + dec.avLocalId) & 15u) != 0u);
        const bool noteProxyDemandThisFrame =
            !fastVerifyUniqueSlots || (((frameNum + dec.avLocalId) & 7u) == 0u);

        // R131/R133/R145: Validate & note every unique active world-texture slot ONCE per avatar.
        // On epoch-unchanged steady frames, reuse the verified slot status while still noting every
        // active key in harvestedTextureKeys each frame so VRAM sweep protection stays exact.
        bool anyUnreadyOrStaleTex = entry->cachedAnyMissingPrimaryTex;
        bool allUniqueSlotsValid = true;
        if (fastVerifyUniqueSlots)
        {
            for (const ProxyUniqueTexRef& uref : entry->uniqueTexRefs)
            {
                if (uref.key != 0u)
                {
                    harvestedTextureKeys.note(uref.slot, uref.key);
                    if (noteProxyDemandThisFrame)
                    {
                        noteWorldTexSrvSlotDemand(cutStateProxyTex, uref.slot, kWorldTexOwnerBitOtherAvatar, proxyTexGoalDim);
                    }
                }
            }
        }
        else
        {
            for (const ProxyUniqueTexRef& uref : entry->uniqueTexRefs)
            {
                if (uref.key != 0u && cachedWorldTextureSlotMatchesKey(uref.slot, uref.key, uref.isNormal))
                {
                    harvestedTextureKeys.note(uref.slot, uref.key);
                    touchWorldTexSlotFrame(uref.slot);
                    if (noteProxyDemandThisFrame)
                    {
                        noteWorldTexSrvSlotDemand(cutStateProxyTex, uref.slot, kWorldTexOwnerBitOtherAvatar, proxyTexGoalDim);
                    }
                }
                else
                {
                    allUniqueSlotsValid = false;
                    anyUnreadyOrStaleTex = true;
                }
            }
        }
        auto packCompactProxyMat = [proxyDitherCov, proxyInvertBayer, bodyIsBaked = dec.bodyIsBaked, proxyHasEyeCorneaOverlay](
            const D3D12NativeMeshDrawItem& src,
            U32 avId,
            S32 baseVert,
            bool usePrevPos) noexcept -> FiredodoProxyMaterialDrawEntry
        {
            FiredodoProxyMaterialDrawEntry e{};
            e.drawId = avId;
            e.baseVertex = baseVert;
            e.textureSlot = src.textureSlot;
            e.normalTextureSlot = src.normalTextureSlot;
            e.ormTextureSlot = src.ormTextureSlot;
            e.emissiveTextureSlot = src.emissiveTextureSlot;
            e.materialFlags = src.materialFlags;
            e.pipelineKind = src.pipelineKind;
            e.pbrRoleUvIndex = src.pbrRoleUvIndex;
            e.baseColor = src.baseColor;
            e.materialParams = src.materialParams;
            e.pbrEmissiveRgb = src.pbrEmissiveRgb;
            e.texCoordScaleBias = src.texCoordScaleBias;
            e.texMatrix2x3 = src.texMatrix2x3;
            e.ditherCoverage255 = proxyDitherCov;
            e.invertBayerDither = proxyInvertBayer;
            e.blendMode = src.blendMode;
            const auto skinClass = firedodo_d3d12_skin_class::classOnAvatar(
                src.skinClass, bodyIsBaked, src.isKnownNonSkinOrgan);
            const std::uint32_t hairOrFurBits = (skinClass == firedodo_d3d12_skin_class::SkinClass::Eye)
                ? ((proxyHasEyeCorneaOverlay || src.isEyeCorneaOverlayCandidate)
                    ? static_cast<std::uint32_t>(kProxyMatFlagEyeHasCornea)
                    : 0u)
                : (src.isFurShell
                    ? (static_cast<std::uint32_t>(kProxyMatFlagFurShell) |
                       ((static_cast<std::uint32_t>(src.furShellTier) & 3u) << kProxyMatHairClassShift))
                    : (static_cast<std::uint32_t>(src.hairClass) << kProxyMatHairClassShift));
            e.flags = static_cast<std::uint8_t>(
                (usePrevPos ? kProxyMatFlagUsePrevSkinnedPos : 0u) |
                (src.hasTexMatrix2x3 ? kProxyMatFlagHasTexMatrix2x3 : 0u) |
                (static_cast<std::uint32_t>(skinClass) << kProxyMatSkinClassShift) |
                hairOrFurBits);
            return e;
        };
        const S32 curProxyBaseVert = static_cast<S32>(lg.persistentSkinnedBaseVert);
        if (allUniqueSlotsValid)
        {
            const bool cacheHit = cacheMetaMatches;
            if (!cacheHit)
            {
                cache.entries.resize(matCount);
                bool anyTm = false;
                for (U32 mi = 0u; mi < matCount; ++mi)
                {
                    const auto& srcDraw = entry->cachedMatDraws[mi].draw;
                    if (srcDraw.hasTexMatrix2x3)
                    {
                        anyTm = true;
                    }
                    cache.entries[mi] = packCompactProxyMat(
                        srcDraw, dec.avLocalId, curProxyBaseVert, usePrevSkinnedPos);
                }
                cache.readyProxyPtr = entry->readyProxy.get();
                cache.cachedMatDrawsData = entry->cachedMatDraws.data();
                cache.cachedMatHash = entry->cachedMatHash;
                cache.lastMatRefreshFrame = entry->lastMatRefreshFrame;
                cache.matCount = matCount;
                cache.lastBaseVertex = curProxyBaseVert;
                cache.lastUsePrevSkinnedPos = usePrevSkinnedPos;
                cache.lastDitherCov = proxyDitherCov;
                cache.lastInvertBayer = proxyInvertBayer;
                cache.bodyIsBaked = dec.bodyIsBaked;
                cache.hasEyeCorneaOverlay = proxyHasEyeCorneaOverlay;
                cache.anyTexMatrix = anyTm;
            }
            else if (cache.lastBaseVertex != curProxyBaseVert ||
                     cache.lastUsePrevSkinnedPos != usePrevSkinnedPos ||
                     cache.lastDitherCov != proxyDitherCov ||
                     cache.lastInvertBayer != proxyInvertBayer)
            {
                const std::uint8_t prevBit = usePrevSkinnedPos ? kProxyMatFlagUsePrevSkinnedPos : 0u;
                for (auto& ce : cache.entries)
                {
                    ce.baseVertex = curProxyBaseVert;
                    ce.ditherCoverage255 = proxyDitherCov;
                    ce.invertBayerDither = proxyInvertBayer;
                    ce.flags = static_cast<std::uint8_t>((ce.flags & ~kProxyMatFlagUsePrevSkinnedPos) | prevBit);
                }
                cache.lastBaseVertex = curProxyBaseVert;
                cache.lastUsePrevSkinnedPos = usePrevSkinnedPos;
                cache.lastDitherCov = proxyDitherCov;
                cache.lastInvertBayer = proxyInvertBayer;
            }
            cache.verifiedTexCommitEpoch = curProxyTexCommitEpoch;
            cache.verifiedEvictEpoch = curProxyTexEvictEpoch;
            cache.verifiedAllUniqueSlotsValid = true;
            if (cache.anyTexMatrix)
            {
                proxyMaterialDrawsAnyTexMatrix = true;
            }
            const std::size_t dstOffset = proxyMaterialDraws.size();
            proxyMaterialDraws.resize(dstOffset + matCount);
            std::memcpy(
                proxyMaterialDraws.data() + dstOffset,
                cache.entries.data(),
                static_cast<std::size_t>(matCount) * sizeof(FiredodoProxyMaterialDrawEntry));
        }
        else
        {
            cache.readyProxyPtr = nullptr;
            cache.verifiedAllUniqueSlotsValid = false;
            auto clampEvictedProxyTex = [&](U32& slot, U64 key, bool isNormal, bool isPrimaryWanted) noexcept {
                if (firedodoIsWorldTexSrvSlot(slot))
                {
                    if (key == 0u || !cachedWorldTextureSlotMatchesKey(slot, key, isNormal))
                    {
                        slot = isPrimaryWanted ? 2u : 0u;
                        anyUnreadyOrStaleTex = true;
                    }
                }
                else if (isPrimaryWanted)
                {
                    anyUnreadyOrStaleTex = true;
                }
            };
            for (U32 mi = 0u; mi < matCount; ++mi)
            {
                const ProxyCachedMatSlot& cachedSlot = entry->cachedMatDraws[mi];
                FiredodoProxyMaterialDrawEntry mItem = packCompactProxyMat(
                    cachedSlot.draw, dec.avLocalId, curProxyBaseVert, usePrevSkinnedPos);
                clampEvictedProxyTex(mItem.textureSlot, cachedSlot.texKeys[0], false, cachedSlot.wantsBaseColorTex);
                clampEvictedProxyTex(mItem.normalTextureSlot, cachedSlot.texKeys[1], true, false);
                clampEvictedProxyTex(mItem.ormTextureSlot, cachedSlot.texKeys[2], false, false);
                clampEvictedProxyTex(mItem.emissiveTextureSlot, cachedSlot.texKeys[3], false, false);
                if ((mItem.pipelineKind == 1u || mItem.pipelineKind == 2u) &&
                    cachedSlot.wantsBaseColorTex &&
                    !firedodoIsWorldTexSrvSlot(mItem.textureSlot))
                {
                    mItem.baseColor[3] = 0.0f;
                    mItem.texCoordScaleBias[2] = 2.0f;
                }
                if ((mItem.flags & kProxyMatFlagHasTexMatrix2x3) != 0u)
                {
                    proxyMaterialDrawsAnyTexMatrix = true;
                }
                proxyMaterialDraws.push_back(mItem);
            }
        }
        entry->hasUnreadyOrStaleTex = anyUnreadyOrStaleTex;
        if (!anyUnreadyOrStaleTex)
        {
            entry->consecutiveUnreadyMatRefreshes = 0u;
        }

        U32 emittedBuckets = 0u;
        U32 emittedTris = 0u;
        const U32 emitted3DDrawsBeforeProxy = dec.emitted3DDrawCount;
        for (std::size_t b = 0u; b < 3u; ++b)
        {
            const ProxyBucketSpan& span = lodMesh.bucketSpans[b];
            if (span.indexCount < 3u) continue;

            D3D12NativeMeshDrawItem draw{};
            draw.drawId = dec.avLocalId;
            draw.firstIndex = lg.arenaFirstIdx + span.firstIndex;
            draw.indexCount = span.indexCount;
            draw.baseVertex = static_cast<S32>(lg.persistentSkinnedBaseVert);
            draw.pipelineKind = static_cast<U32>(b);
            draw.blendMode = (b == 2u) ? kFiredodoBlendAlphaInvSrcAlpha : 0u;
            draw.textureSlot = 2u;
            draw.useStaticArena = false;
            draw.usePreviousSkinnedPosition = usePrevSkinnedPos;
            draw.isProxyPerVertexMaterial = true;
            draw.proxyMaterialFirstSlot = firstMatSlot;
            draw.proxyMaterialCount = static_cast<std::uint16_t>(matCount);
            draw.ditherCoverage255 = proxyDitherCov;
            draw.invertBayerDither = proxyInvertBayer;
            draw.materialFlags = kFiredodoGpuSkinnedArenaFlag | 128u;
            draw.baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
            draw.materialParams = {0.55f, 0.04f, 0.0f, 0.0f};
            draw.texCoordScaleBias = {1.0f, 1.0f, (b == 1u ? 0.35f : 0.0f), (b == 2u ? 1.0f : 0.0f)};
            draw.worldMatrixCamRel = camRelIdentity;
            draw.hasLocalCenter = true;
            draw.localCenter = dec.renderCenterWorld;
            draw.hasRiggedSortAnchor = true;
            draw.riggedSortAnchorCamRel[0] = dec.renderCenterWorld[0] - camOriginArr[0];
            draw.riggedSortAnchorCamRel[1] = dec.renderCenterWorld[1] - camOriginArr[1];
            draw.riggedSortAnchorCamRel[2] = dec.renderCenterWorld[2] - camOriginArr[2];
            draw.worldHalfExtents = {
                std::max(0.65f, dec.halfWidth + 0.35f),
                std::max(0.65f, dec.halfWidth + 0.35f),
                std::max(1.05f, dec.halfHeight + 0.25f)};
            // Expose Opaque, AlphaMask, and AlphaBlend proxy buckets to DXR TLAS so proxy avatars
            // keep translucent/alpha-blended clothing, hair, and shadows in RT mirrors and PT.
            if (b <= 2u)
            {
                draw.dxrSliceVertexCount = lg.arenaVertCount;
                draw.dxrSliceSourceVbo =
                    (static_cast<U64>(dec.avLocalId) << 32u) ^
                    (entry->readyGeomHash * 0x9E3779B97F4A7C15ULL) ^
                    (static_cast<U64>(tierIdx) << 8u) ^
                    static_cast<U64>(b) ^
                    0x50524F5859424C41ULL;
                draw.dxrSliceRevision = (lg.lastPoseHash != 0u)
                    ? (lg.lastPoseHash ^ (static_cast<U64>(lg.lastGpuSkinnedFrame) * 0x517CC1B727220A95ULL))
                    : static_cast<U64>(std::max<U32>(lg.lastGpuSkinnedFrame, 1u));
            }
            populateRiggedDrawMetadata(draw, avatarp, dec.avLocalId, true);
            pushMergedDraw(draw, 0u);
            ++emittedBuckets;
            emittedTris += (span.indexCount / 3u);
        }

        if (emittedBuckets > 0u)
        {
            lg.lastDrawnFrame = frameNum;
            // Paket F: Retire abandoned High-tier (tier 0, 50k-200k verts) proxy GPU spans back into
            // RiggedBindArena / SkinnedOutputArena once this avatar has moved out and drawn on
            // Medium/Low for >= 180 frames (~3 s). Stops 209 MB of stale High-tier proxy spans from
            // accumulating in VRAM and triggering 35-68 ms GpuSkinPrepare heap growth stalls.
            if (tierIdx != 0u)
            {
                ProxyLodGpuUploadState& hiLg = entry->lodGpu[0];
                if (hiLg.uploaded &&
                    hiLg.arenaGeneration == sRiggedBindArenaGeneration &&
                    (hiLg.lastDrawnFrame == 0u ||
                     frameNum < hiLg.lastDrawnFrame ||
                     (frameNum - hiLg.lastDrawnFrame) >= 180u))
                {
                    if (hiLg.arenaVertCount > 0u)
                    {
                        sRiggedBindFreeVertSpans.push_back(
                            RetiredRiggedArenaSpan{hiLg.arenaBaseVert, hiLg.arenaVertCount, frameNum});
                        sRiggedBindArenaDeadVerts += hiLg.arenaVertCount;
                    }
                    if (hiLg.arenaIdxCount > 0u)
                    {
                        sRiggedBindFreeIdxSpans.push_back(
                            RetiredRiggedArenaSpan{hiLg.arenaFirstIdx, hiLg.arenaIdxCount, frameNum});
                        sRiggedBindArenaDeadIndices += hiLg.arenaIdxCount;
                    }
                    if (hiLg.persistentSkinnedBaseVert != 0xFFFFFFFFu && hiLg.persistentSkinnedVertCap > 0u)
                    {
                        sSkinnedOutputFreeSpans.push_back(
                            RetiredRiggedArenaSpan{hiLg.persistentSkinnedBaseVert, hiLg.persistentSkinnedVertCap, frameNum});
                        sSkinnedOutputArenaDeadVerts += hiLg.persistentSkinnedVertCap;
                    }
                    hiLg.uploaded = false;
                    hiLg.arenaGeneration = 0u;
                    hiLg.arenaBaseVert = 0u;
                    hiLg.arenaFirstIdx = 0u;
                    hiLg.arenaVertCount = 0u;
                    hiLg.arenaIdxCount = 0u;
                    hiLg.persistentSkinnedBaseVert = 0xFFFFFFFFu;
                    hiLg.persistentSkinnedVertCap = 0u;
                    hiLg.lastGpuSkinnedFrame = 0u;
                    hiLg.lastDrawnFrame = 0u;
                    hiLg.lastPoseHash = 0u;
                    hiLg.prevChunkPalettes.clear();
                }
            }
            frameProxyDraws += emittedBuckets;
            frameProxyVerts += lg.arenaVertCount;
            frameProxyTris += emittedTris;
            if (dec.emitted3DDrawCount < emitted3DDrawsBeforeProxy + emittedBuckets)
            {
                dec.emitted3DDrawCount = emitted3DDrawsBeforeProxy + emittedBuckets;
            }
            return true;
        }
        return false;
    }
} // namespace firedodo_d3d12_scene
