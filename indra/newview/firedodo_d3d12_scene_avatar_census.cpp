// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_avatar_census.cpp
 * @brief Round 27: avatar mesh LOD census (telemetry only, changes no rendering).
 */

#include "llviewerprecompiledheaders.h"

#include "firedodo_d3d12_scene_impostor_tracker_internal.h"
#include "firedodo_d3d12_scene_rigged_helpers_internal.h"
#include "firedodo_d3d12_avatar_census_policy_internal.h"

#include "llface.h"
#include "llmeshrepository.h"
#include "llviewercamera.h"
#include "llviewerjointattachment.h"
#include "llvovolume.h"
#include "llvolume.h"
#include "llvolumemgr.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <unordered_map>
#include <utility>
#include <vector>

namespace firedodo_d3d12_scene
{
    bool isAttachmentFaceIntentionallyHidden(const LLViewerObject* obj, const LLFace* face, S32 faceIndex) noexcept; // avatar_harvest.cpp

    namespace
    {
        namespace census = firedodo_d3d12_avatar_census;
        using CensusClock = std::chrono::steady_clock;

        constexpr std::size_t kMaxCachedMeshes = 65536u;
        constexpr std::size_t kMaxChildrenPerRoot = 512u;
        constexpr std::size_t kRepCount = static_cast<std::size_t>(census::CensusRep::Count);
        constexpr std::size_t kLowLods = 3u; // creator LODs 0 (lowest), 1 and 2 below the high LOD 3

        // Estimated triangles per creator LOD (0 = lowest, 3 = high) from the mesh header.
        using LodTris = std::array<float, 4>;

        struct AvatarTally
        {
            U32 avLocalId = 0u;
            float distMeters = 0.0f;
            float heightPx = 0.0f;
            census::CensusRep rep = census::CensusRep::ThreeD;
            bool culled = false;
            U32 objects = 0u;
            U32 meshObjects = 0u;
            U32 riggedObjects = 0u;
            U32 unknownHeader = 0u;
            double estTrisMax = 0.0;                // each part's largest LOD
            std::array<double, 4> estTris{};        // per creator LOD
            std::array<double, kLowLods> emptyMass{}; // estTrisMax of the parts that vanish at LOD 0, 1, 2
            std::array<double, kLowLods> stubMass{};  // estTrisMax of the parts that are a stub at LOD 0, 1, 2
            std::array<U32, kLowLods> emptyParts{};
            double loadedVerts = 0.0; // volume faces as loaded now
            double loadedTris = 0.0;
            double hiddenVerts = 0.0; // of which on intentionally hidden faces (they get no vertex buffer)
            std::array<U32, 4> lodMix{}; // objects by loaded LOD

            void add(const AvatarTally& o) noexcept
            {
                objects += o.objects;
                meshObjects += o.meshObjects;
                riggedObjects += o.riggedObjects;
                unknownHeader += o.unknownHeader;
                estTrisMax += o.estTrisMax;
                for (std::size_t lod = 0u; lod < estTris.size(); ++lod) estTris[lod] += o.estTris[lod];
                for (std::size_t lod = 0u; lod < kLowLods; ++lod)
                {
                    emptyMass[lod] += o.emptyMass[lod];
                    stubMass[lod] += o.stubMass[lod];
                    emptyParts[lod] += o.emptyParts[lod];
                }
                loadedVerts += o.loadedVerts;
                loadedTris += o.loadedTris;
                hiddenVerts += o.hiddenVerts;
                for (std::size_t lod = 0u; lod < lodMix.size(); ++lod) lodMix[lod] += o.lodMix[lod];
            }
        };

        struct CensusPass
        {
            bool active = false;
            U32 index = 0u; // logged passes
            U32 startFrame = 0u;
            U32 lastEndFrame = 0u;
            bool lastFoundAvatars = false;
            std::vector<std::pair<std::uint64_t, std::uint64_t>> roster; // avatar UUIDs at the pass start
            std::size_t next = 0u;
            U32 frames = 0u;
            double cpuMs = 0.0;
            double maxFrameCpuMs = 0.0;
            U32 avatars = 0u; // others, not self
            U32 missing = 0u; // left the roster before their visit
            U32 control = 0u; // animesh control avatars, skipped
            U32 culled = 0u;
            std::array<U32, kRepCount> reps{};
            std::array<U32, census::kAvatarTrisBucketCount> trisHist{};
            std::array<std::array<U32, census::kHeightBucketCount>, kRepCount> heightHist{};
            std::array<U32, kLowLods> avatarsLosing10Pct{}; // empty or stub parts over 10% of the avatar at LOD 0, 1, 2
            AvatarTally others;
            AvatarTally self;
            bool haveSelf = false;
            // Sharing over every visited avatar, self included: one entry per distinct mesh asset,
            // bits 0-3 mark the loaded LODs already counted in uniqueMeshVerts.
            std::unordered_map<LLUUID, std::uint8_t> meshSeen;
            double meshInstances = 0.0;
            double meshInstanceVerts = 0.0;
            double uniqueMeshVerts = 0.0;
            double calibActualTris = 0.0;
            double calibEstTris = 0.0;
            std::vector<AvatarTally> top;
        };

        CensusPass& censusPass() noexcept
        {
            static CensusPass sPass; // render thread only
            return sPass;
        }

        std::unordered_map<LLUUID, LodTris>& meshLodCache() noexcept
        {
            static std::unordered_map<LLUUID, LodTris> sCache; // render thread only; headers never change
            return sCache;
        }

        long long roundCount(double value) noexcept
        {
            return std::llround(value);
        }

        bool meshLodTris(const LLUUID& meshId, LodTris& out)
        {
            auto& cache = meshLodCache();
            const auto it = cache.find(meshId);
            if (it != cache.end())
            {
                out = it->second;
                return true;
            }
            // LLMeshCostData fills a missing LOD with the next higher one; getCostData returns true
            // with an empty estimate for a 404 or unusable header.
            LLMeshCostData data;
            if (!gMeshRepo.getCostData(meshId, data) || data.getSizeTotal() <= 0) return false;
            for (S32 lod = 0; lod < 4; ++lod) out[static_cast<std::size_t>(lod)] = data.getEstTrisByLOD(lod);
            if (cache.size() >= kMaxCachedMeshes) cache.clear();
            cache.emplace(meshId, out);
            return true;
        }

        void visitObject(LLViewerObject* obj, AvatarTally& t, CensusPass& pass)
        {
            if (!obj || obj->isDead() || obj->isHUDAttachment()) return;
            const LLVOVolume* v = fastAsVolume(obj);
            const LLDrawable* d = obj->mDrawable.get();
            if (!v || !d || d->isDead()) return;
            ++t.objects;
            LLVolume* vol = v->getVolume();
            const bool isMesh = v->isMesh();
            S32 loadedLod = -1;
            double verts = 0.0;
            double tris = 0.0;
            if (vol && (!isMesh || vol->isMeshAssetLoaded()))
            {
                loadedLod = llclamp(LLVolumeLODGroup::getVolumeDetailFromScale(vol->getDetail()), 0, 3);
                ++t.lodMix[static_cast<std::size_t>(loadedLod)];
                const auto& faceList = d->getFaces();
                const S32 faceCount = vol->getNumVolumeFaces();
                for (S32 fi = 0; fi < faceCount; ++fi)
                {
                    const LLVolumeFace& vf = vol->peekVolumeFace(fi);
                    const double faceVerts = static_cast<double>(std::max<S32>(0, vf.mNumVertices));
                    verts += faceVerts;
                    tris += static_cast<double>(std::max<S32>(0, vf.mNumIndices) / 3);
                    const LLFace* face = fi < static_cast<S32>(faceList.size()) ? faceList[static_cast<std::size_t>(fi)] : nullptr;
                    if (face && isAttachmentFaceIntentionallyHidden(obj, face, fi)) t.hiddenVerts += faceVerts;
                }
                t.loadedVerts += verts;
                t.loadedTris += tris;
            }
            if (!isMesh) return; // prims have neither creator LODs nor a shared asset
            ++t.meshObjects;
            if (v->isRiggedMeshFast()) ++t.riggedObjects;
            const LLUUID meshId = vol ? vol->getParams().getSculptID() : LLUUID::null;
            LodTris lodTris{};
            if (meshId.isNull() || !meshLodTris(meshId, lodTris))
            {
                ++t.unknownHeader;
                return;
            }
            const float maxTris = *std::max_element(lodTris.begin(), lodTris.end());
            t.estTrisMax += maxTris;
            for (std::size_t lod = 0u; lod < lodTris.size(); ++lod) t.estTris[lod] += lodTris[lod];
            for (std::size_t lod = 0u; lod < kLowLods; ++lod)
            {
                const census::LodShape shape = census::classifyLod(lodTris[lod], maxTris);
                if (shape == census::LodShape::Empty)
                {
                    t.emptyMass[lod] += maxTris;
                    ++t.emptyParts[lod];
                }
                else if (shape == census::LodShape::Stub)
                {
                    t.stubMass[lod] += maxTris;
                }
            }
            pass.meshInstances += 1.0;
            std::uint8_t& seen = pass.meshSeen[meshId];
            if (loadedLod >= 0)
            {
                pass.meshInstanceVerts += verts;
                pass.calibActualTris += tris;
                pass.calibEstTris += lodTris[static_cast<std::size_t>(loadedLod)];
                const std::uint8_t bit = static_cast<std::uint8_t>(1u << loadedLod);
                if ((seen & bit) == 0u)
                {
                    seen = static_cast<std::uint8_t>(seen | bit);
                    pass.uniqueMeshVerts += verts;
                }
            }
        }

        void visitAvatar(const FrameAvatarDecisionEntry& dec, const LLViewerCamera* cam, CensusPass& pass, U32& objectsThisFrame)
        {
            AvatarTally t;
            t.avLocalId = dec.avLocalId;
            t.distMeters = dec.distMeters;
            t.culled = dec.culledOffFrustum;
            t.rep = census::classifyRepresentation(dec.isInvisible || dec.isJellyDoll, dec.suppress3DInMainView,
                                                   dec.hasActiveCompleteImpostor);
            if (cam)
            {
                t.heightPx = census::projectedHeightPx(dec.halfHeight, dec.distMeters, cam->getView(),
                                                       static_cast<float>(cam->getViewHeightInPixels()));
            }
            for (const auto& attPair : dec.avatarp->mAttachmentPoints)
            {
                const LLViewerJointAttachment* attPt = attPair.second;
                if (!attPt || attPt->getIsHUDAttachment()) continue;
                for (const LLPointer<LLViewerObject>& attRoot : attPt->mAttachedObjects)
                {
                    if (attRoot.isNull() || attRoot->isDead() || attRoot->isHUDAttachment()) continue;
                    visitObject(attRoot.get(), t, pass);
                    std::size_t children = 0u;
                    for (const LLPointer<LLViewerObject>& child : attRoot->getChildren())
                    {
                        if (children++ >= kMaxChildrenPerRoot) break;
                        visitObject(child.get(), t, pass);
                    }
                }
            }
            objectsThisFrame += t.objects;
            if (dec.isSelf)
            {
                pass.self = t;
                pass.haveSelf = true;
                return;
            }
            ++pass.avatars;
            const std::size_t rep = static_cast<std::size_t>(t.rep);
            ++pass.reps[rep];
            if (t.culled) ++pass.culled;
            else if (t.heightPx > 0.0f) ++pass.heightHist[rep][census::heightBucket(t.heightPx)];
            ++pass.trisHist[census::avatarTrisBucket(static_cast<float>(t.estTrisMax))];
            for (std::size_t lod = 0u; lod < kLowLods; ++lod)
            {
                if (census::sharePct(t.emptyMass[lod] + t.stubMass[lod], t.estTrisMax) > 10L) ++pass.avatarsLosing10Pct[lod];
            }
            pass.others.add(t);
            pass.top.push_back(t);
            std::sort(pass.top.begin(), pass.top.end(),
                      [](const AvatarTally& a, const AvatarTally& b) { return a.estTrisMax > b.estTrisMax; });
            if (pass.top.size() > census::kTopAvatars) pass.top.resize(census::kTopAvatars);
        }

        const FrameAvatarDecisionEntry* findDecision(std::uint64_t uuidLo, std::uint64_t uuidHi) noexcept
        {
            for (std::size_t di = 1u; di < sRoFrameAvatarDecisions.size(); ++di)
            {
                const FrameAvatarDecisionEntry& dec = sRoFrameAvatarDecisions[di];
                if (dec.uuidLo == uuidLo && dec.uuidHi == uuidHi) return &dec;
            }
            return nullptr;
        }

        const char* repName(census::CensusRep rep) noexcept
        {
            switch (rep)
            {
            case census::CensusRep::ThreeD: return "3d";
            case census::CensusRep::Impostor: return "impostor";
            case census::CensusRep::Loading: return "loading";
            case census::CensusRep::Hidden: return "hidden";
            default: return "?";
            }
        }

        template <typename T, std::size_t N>
        void writeSlashed(std::ostringstream& os, const std::array<T, N>& values)
        {
            for (std::size_t i = 0u; i < N; ++i)
            {
                if (i != 0u) os << '/';
                os << roundCount(static_cast<double>(values[i]));
            }
        }

        void writeShares(std::ostringstream& os, const std::array<double, kLowLods>& mass, double whole)
        {
            for (std::size_t lod = 0u; lod < kLowLods; ++lod)
            {
                if (lod != 0u) os << '/';
                os << census::sharePct(mass[lod], whole);
            }
        }

        void writeTally(std::ostringstream& os, const AvatarTally& t)
        {
            os << " objects=" << t.objects << " meshObjects=" << t.meshObjects << " rigged=" << t.riggedObjects
               << " unknownHeader=" << t.unknownHeader << " estTrisMax=" << roundCount(t.estTrisMax) << " estTrisByLod=";
            writeSlashed(os, t.estTris);
            os << " emptyPctByLod=";
            writeShares(os, t.emptyMass, t.estTrisMax);
            os << " stubPctByLod=";
            writeShares(os, t.stubMass, t.estTrisMax);
            os << " emptyPartsByLod=";
            writeSlashed(os, t.emptyParts);
            os << " loadedVerts=" << roundCount(t.loadedVerts) << " loadedTris=" << roundCount(t.loadedTris)
               << " hiddenVerts=" << roundCount(t.hiddenVerts) << " lodMix=";
            writeSlashed(os, t.lodMix);
        }

        void logPass(const CensusPass& pass, U32 frameNum)
        {
            std::ostringstream os;
            os << std::fixed << std::setprecision(2);
            os << "D3D12AvatarMeshCensus frame=" << frameNum << " pass=" << pass.index << " frames=" << pass.frames
               << " avatars=" << pass.avatars << " missing=" << pass.missing << " control=" << pass.control
               << " rep3d=" << pass.reps[static_cast<std::size_t>(census::CensusRep::ThreeD)]
               << " repImpostor=" << pass.reps[static_cast<std::size_t>(census::CensusRep::Impostor)]
               << " repLoading=" << pass.reps[static_cast<std::size_t>(census::CensusRep::Loading)]
               << " repHidden=" << pass.reps[static_cast<std::size_t>(census::CensusRep::Hidden)]
               << " culled=" << pass.culled;
            writeTally(os, pass.others);
            os << " avatarsLosing10PctByLod=";
            writeSlashed(os, pass.avatarsLosing10Pct);
            os << " meshInstances=" << roundCount(pass.meshInstances) << " distinctMeshes=" << pass.meshSeen.size()
               << " meshInstanceVerts=" << roundCount(pass.meshInstanceVerts)
               << " uniqueMeshVerts=" << roundCount(pass.uniqueMeshVerts)
               << " calibTrisPct=" << census::sharePct(pass.calibActualTris, pass.calibEstTris) << " trisHist=";
            writeSlashed(os, pass.trisHist);
            os << " heightHist3d=";
            writeSlashed(os, pass.heightHist[static_cast<std::size_t>(census::CensusRep::ThreeD)]);
            os << " heightHistImpostor=";
            writeSlashed(os, pass.heightHist[static_cast<std::size_t>(census::CensusRep::Impostor)]);
            os << " heightHistLoading=";
            writeSlashed(os, pass.heightHist[static_cast<std::size_t>(census::CensusRep::Loading)]);
            if (pass.haveSelf)
            {
                os << " selfObjects=" << pass.self.objects << " selfEstTrisMax=" << roundCount(pass.self.estTrisMax)
                   << " selfLoadedVerts=" << roundCount(pass.self.loadedVerts);
            }
            os << " cpuMs=" << pass.cpuMs << " maxFrameMs=" << pass.maxFrameCpuMs;
            LL_INFOS("Firedodo") << os.str() << LL_ENDL;

            std::size_t rank = 0u;
            for (const AvatarTally& a : pass.top)
            {
                std::ostringstream ts;
                ts << std::fixed << std::setprecision(1);
                ts << "D3D12AvatarMeshCensusTop pass=" << pass.index << " rank=" << ++rank << " av=" << a.avLocalId
                   << " dist=" << a.distMeters << " heightPx=" << roundCount(a.heightPx) << " rep=" << repName(a.rep)
                   << " culled=" << (a.culled ? 1 : 0);
                writeTally(ts, a);
                LL_INFOS("Firedodo") << ts.str() << LL_ENDL;
            }
        }

        void resetPass(CensusPass& pass, U32 frameNum, bool foundAvatars)
        {
            const U32 index = pass.index;
            pass = CensusPass{};
            pass.index = index;
            pass.lastEndFrame = std::max<U32>(frameNum, 1u);
            pass.lastFoundAvatars = foundAvatars;
        }
    } // namespace

    // Round 27 (measurement round): visits the attachments of the roster's avatars a few per frame
    // and logs, once per pass, how large each creator LOD is (D3D12AvatarMeshCensus and
    // D3D12AvatarMeshCensusTop). Telemetry only.
    void runAvatarMeshCensus(U32 frameNum, const LLViewerCamera* cam) noexcept
    {
        try
        {
            CensusPass& pass = censusPass();
            if (!pass.active)
            {
                if (!census::passDue(frameNum, pass.lastEndFrame, pass.lastFoundAvatars)) return;
                if (sRoFrameAvatarDecisions.size() <= 1u)
                {
                    resetPass(pass, frameNum, false);
                    return;
                }
                pass.active = true;
                pass.startFrame = frameNum;
                pass.roster.reserve(sRoFrameAvatarDecisions.size() - 1u);
                for (std::size_t di = 1u; di < sRoFrameAvatarDecisions.size(); ++di)
                {
                    const FrameAvatarDecisionEntry& dec = sRoFrameAvatarDecisions[di];
                    pass.roster.emplace_back(dec.uuidLo, dec.uuidHi);
                }
            }
            const auto t0 = CensusClock::now();
            U32 avatarsThisFrame = 0u;
            U32 objectsThisFrame = 0u;
            while (pass.next < pass.roster.size() && avatarsThisFrame < census::kMaxAvatarsPerFrame &&
                   objectsThisFrame < census::kMaxObjectsPerFrame)
            {
                const auto key = pass.roster[pass.next++];
                const FrameAvatarDecisionEntry* dec = findDecision(key.first, key.second);
                if (!dec || !dec->avatarp || dec->avatarp->isDead())
                {
                    ++pass.missing;
                    continue;
                }
                if (dec->avatarp->isControlAvatar())
                {
                    ++pass.control;
                    continue;
                }
                visitAvatar(*dec, cam, pass, objectsThisFrame);
                ++avatarsThisFrame;
            }
            const double ms = std::chrono::duration<double, std::milli>(CensusClock::now() - t0).count();
            pass.cpuMs += ms;
            pass.maxFrameCpuMs = std::max(pass.maxFrameCpuMs, ms);
            ++pass.frames;
            if (pass.next >= pass.roster.size())
            {
                const bool foundAvatars = pass.avatars > 0u;
                if (foundAvatars)
                {
                    ++pass.index;
                    logPass(pass, frameNum);
                }
                resetPass(pass, frameNum, foundAvatars);
            }
        }
        catch (...)
        {
            resetPass(censusPass(), frameNum, true); // telemetry only: drop the pass, retry after the full interval
        }
    }
} // namespace firedodo_d3d12_scene
