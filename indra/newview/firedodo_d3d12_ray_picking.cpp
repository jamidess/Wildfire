// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_ray_picking.cpp
 * @brief Main-thread & cutover-locked ray picking (M3b).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_ray_picking_internal.h"
#include <algorithm>
#include <cmath>

namespace firedodo_d3d12_cutover
{
    MainThreadPickState& mainThreadPickState() noexcept
    {
        static MainThreadPickState* const sPick = new MainThreadPickState();
        return *sPick;
    }

    void updateMainThreadPickStateFromCutoverLocked(const FiredodoD3D12NativeCutoverState& st) noexcept
    {
        auto& mp = mainThreadPickState();
        std::lock_guard<std::mutex> pickLock(mp.mutex);
        mp.viewportWidth = st.viewportWidth;
        mp.viewportHeight = st.viewportHeight;
        mp.invViewProjMatrix = st.invViewProjMatrix;
        mp.pickableObjects = st.pickableObjects;
        mp.sceneIndexCount = st.sceneIndices.size();
        mp.fallbackDraws.clear();
        if (st.pickableObjects.empty() && st.sceneIndices.size() >= 3u && st.sceneIndices.size() <= 12288u)
        {
            mp.fallbackDraws.reserve(st.sceneDraws.size());
            for (const auto& draw : st.sceneDraws)
            {
                if (draw.drawId == 0u || draw.indexCount < 3u) continue;
                MainThreadPickFallbackDraw d{};
                d.drawId = draw.drawId;
                d.indexCount = draw.indexCount;
                d.centerCamRel = {
                    draw.worldMatrixCamRel[3],
                    draw.worldMatrixCamRel[7],
                    draw.worldMatrixCamRel[11]};
                mp.fallbackDraws.push_back(d);
            }
        }
    }

    template <typename StateLike, typename FallbackFn>
    bool tryPickObjectRayGeneric(
        const StateLike& st,
        std::size_t sceneIndexCount,
        FallbackFn&& tryFallbackDraws,
        S32 screenX,
        S32 screenY,
        U32& outObjectDrawId,
        float& outNormalizedDepth) noexcept
    {
        outObjectDrawId = 0u;
        outNormalizedDepth = 1.0f;
        if (st.viewportWidth == 0u || st.viewportHeight == 0u)
        {
            return false;
        }

        const bool reverseMainDepth = firedodoCoreNativeMainReverseZTrialEnabled();
        S32 bestObjIdx = -1;
        float bestDepth = 1.0f;
        U32 bestId = 0u;

        for (std::size_t idx = 0u; idx < st.pickableObjects.size(); ++idx)
        {
            const auto& obj = st.pickableObjects[idx];
            float d = 1.0f;
            if (firedodoRayPickCameraRelativeSphere(
                    screenX,
                    screenY,
                    st.viewportWidth,
                    st.viewportHeight,
                    st.invViewProjMatrix,
                    obj.centerCamRel,
                    obj.radius,
                    d, reverseMainDepth))
            {
                if (bestObjIdx < 0 || d < bestDepth)
                {
                    bestObjIdx = static_cast<S32>(idx);
                    bestDepth = d;
                    bestId = obj.drawId;
                }
            }
        }

        if (bestObjIdx < 0 && st.pickableObjects.empty() && sceneIndexCount >= 3u && sceneIndexCount <= 12288u)
        {
            tryFallbackDraws(bestObjIdx, bestDepth, bestId, reverseMainDepth);
        }

        if (bestObjIdx >= 0)
        {
            outObjectDrawId = bestId;
            outNormalizedDepth = bestDepth;
            return true;
        }
        return false;
    }

    bool tryPickObjectRayLocked(
        const FiredodoD3D12NativeCutoverState& st,
        S32 screenX,
        S32 screenY,
        U32& outObjectDrawId,
        float& outNormalizedDepth) noexcept
    {
        return tryPickObjectRayGeneric(
            st,
            st.sceneIndices.size(),
            [&](S32& bestObjIdx, float& bestDepth, U32& bestId, bool reverseMainDepth) noexcept {
                for (std::size_t di = 0u; di < st.sceneDraws.size(); ++di)
                {
                    const auto& draw = st.sceneDraws[di];
                    if (draw.drawId == 0u || draw.indexCount < 3u) continue;
                    const std::array<float, 3> drawCenter = {
                        draw.worldMatrixCamRel[3],
                        draw.worldMatrixCamRel[7],
                        draw.worldMatrixCamRel[11]};
                    float d = 1.0f;
                    if (firedodoRayPickCameraRelativeSphere(
                            screenX,
                            screenY,
                            st.viewportWidth,
                            st.viewportHeight,
                            st.invViewProjMatrix,
                            drawCenter,
                            2.0f,
                            d, reverseMainDepth))
                    {
                        if (bestObjIdx < 0 || d < bestDepth)
                        {
                            bestObjIdx = static_cast<S32>(di);
                            bestDepth = d;
                            bestId = draw.drawId;
                        }
                    }
                }
            },
            screenX,
            screenY,
            outObjectDrawId,
            outNormalizedDepth);
    }

    bool tryPickObjectRayMainThread(
        const MainThreadPickState& mp,
        S32 screenX,
        S32 screenY,
        U32& outObjectDrawId,
        float& outNormalizedDepth) noexcept
    {
        return tryPickObjectRayGeneric(
            mp,
            mp.sceneIndexCount,
            [&](S32& bestObjIdx, float& bestDepth, U32& bestId, bool reverseMainDepth) noexcept {
                for (std::size_t di = 0u; di < mp.fallbackDraws.size(); ++di)
                {
                    const auto& draw = mp.fallbackDraws[di];
                    if (draw.drawId == 0u || draw.indexCount < 3u) continue;
                    float d = 1.0f;
                    if (firedodoRayPickCameraRelativeSphere(
                            screenX,
                            screenY,
                            mp.viewportWidth,
                            mp.viewportHeight,
                            mp.invViewProjMatrix,
                            draw.centerCamRel,
                            2.0f,
                            d, reverseMainDepth))
                    {
                        if (bestObjIdx < 0 || d < bestDepth)
                        {
                            bestObjIdx = static_cast<S32>(di);
                            bestDepth = d;
                            bestId = draw.drawId;
                        }
                    }
                }
            },
            screenX,
            screenY,
            outObjectDrawId,
            outNormalizedDepth);
    }

    template <typename StateLike>
    bool tryPickObjectUuidRayCommon(
        const StateLike& st,
        S32 screenX,
        S32 screenY,
        bool allowUnselectable,
        LLUUID& outObjectUuid,
        std::uintptr_t& outRegionKey,
        float& outNormalizedDepth,
        float* outHitDistanceMeters) noexcept
    {
        outObjectUuid.setNull();
        outRegionKey = 0u;
        outNormalizedDepth = 1.0f;
        if (outHitDistanceMeters)
        {
            *outHitDistanceMeters = 0.0f;
        }
        if (st.viewportWidth == 0u || st.viewportHeight == 0u || st.pickableObjects.empty())
        {
            return false;
        }

        const bool reverseMainDepth = firedodoCoreNativeMainReverseZTrialEnabled();
        const float ndcX = (2.0f * (static_cast<float>(screenX) + 0.5f) / static_cast<float>(st.viewportWidth)) - 1.0f;
        const float ndcY = 1.0f - (2.0f * (static_cast<float>(screenY) + 0.5f) / static_cast<float>(st.viewportHeight));

        auto unproject = [&](float ndcZ, std::array<float, 3>& outPt) noexcept -> bool {
            const float x = st.invViewProjMatrix[0] * ndcX + st.invViewProjMatrix[1] * ndcY + st.invViewProjMatrix[2] * ndcZ + st.invViewProjMatrix[3];
            const float y = st.invViewProjMatrix[4] * ndcX + st.invViewProjMatrix[5] * ndcY + st.invViewProjMatrix[6] * ndcZ + st.invViewProjMatrix[7];
            const float z = st.invViewProjMatrix[8] * ndcX + st.invViewProjMatrix[9] * ndcY + st.invViewProjMatrix[10] * ndcZ + st.invViewProjMatrix[11];
            const float w = st.invViewProjMatrix[12] * ndcX + st.invViewProjMatrix[13] * ndcY + st.invViewProjMatrix[14] * ndcZ + st.invViewProjMatrix[15];
            if (!std::isfinite(w) || std::fabs(w) <= 1e-7f) return false;
            const float invW = 1.0f / w;
            outPt = {x * invW, y * invW, z * invW};
            return std::isfinite(outPt[0]) && std::isfinite(outPt[1]) && std::isfinite(outPt[2]);
        };

        std::array<float, 3> nearPt{}, farPt{};
        if (!unproject(reverseMainDepth ? 1.0f : 0.0f, nearPt) ||
            !unproject(reverseMainDepth ? 0.0f : 1.0f, farPt))
        {
            return false;
        }

        float dx = farPt[0] - nearPt[0];
        float dy = farPt[1] - nearPt[1];
        float dz = farPt[2] - nearPt[2];
        const float raySegLen = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!std::isfinite(raySegLen) || raySegLen <= 1e-5f)
        {
            return false;
        }
        const std::array<float, 3> rayDir = {dx / raySegLen, dy / raySegLen, dz / raySegLen};

        S32 bestIdx = -1;
        float bestHitT = raySegLen + 1.0f;
        float bestVolumeTie = FLT_MAX;

        for (std::size_t idx = 0u; idx < st.pickableObjects.size(); ++idx)
        {
            const auto& rec = st.pickableObjects[idx];
            if (rec.objectUuid.isNull() || rec.isAvatar || rec.isReflectionProbe)
            {
                continue;
            }
            if (!allowUnselectable && !rec.canSelect)
            {
                continue;
            }

            float hitT = -1.0f;
            float volumeTie = FLT_MAX;
            const bool hasTightBox =
                std::isfinite(rec.halfExtents[0]) && std::isfinite(rec.halfExtents[1]) && std::isfinite(rec.halfExtents[2]) &&
                (rec.halfExtents[0] > 0.0f || rec.halfExtents[1] > 0.0f || rec.halfExtents[2] > 0.0f);

            if (hasTightBox)
            {
                const float hx = std::max(1e-3f, rec.halfExtents[0]);
                const float hy = std::max(1e-3f, rec.halfExtents[1]);
                const float hz = std::max(1e-3f, rec.halfExtents[2]);
                const std::array<float, 3> halfExt = {hx, hy, hz};
                volumeTie = 8.0f * hx * hy * hz;

                float tNear = -FLT_MAX;
                float tFar = raySegLen;
                bool boxHit = true;
                for (int axis = 0; axis < 3; ++axis)
                {
                    const float bMin = rec.centerCamRel[axis] - halfExt[axis];
                    const float bMax = rec.centerCamRel[axis] + halfExt[axis];
                    const float orig = nearPt[axis];
                    const float dirA = rayDir[axis];
                    if (std::fabs(dirA) <= 1e-8f)
                    {
                        if (orig < bMin || orig > bMax)
                        {
                            boxHit = false;
                            break;
                        }
                    }
                    else
                    {
                        const float invD = 1.0f / dirA;
                        float t0 = (bMin - orig) * invD;
                        float t1 = (bMax - orig) * invD;
                        if (t0 > t1) std::swap(t0, t1);
                        tNear = std::max(tNear, t0);
                        tFar = std::min(tFar, t1);
                        if (tNear > tFar || tFar < 0.0f)
                        {
                            boxHit = false;
                            break;
                        }
                    }
                }
                if (boxHit)
                {
                    const float candidateT = (tNear >= 0.0f) ? tNear : tFar;
                    if (candidateT >= 0.0f && candidateT <= raySegLen)
                    {
                        hitT = candidateT;
                    }
                }
            }
            else if (std::isfinite(rec.radius) && rec.radius > 0.0f)
            {
                volumeTie = 4.1887902f * rec.radius * rec.radius * rec.radius;
                const float ocX = nearPt[0] - rec.centerCamRel[0];
                const float ocY = nearPt[1] - rec.centerCamRel[1];
                const float ocZ = nearPt[2] - rec.centerCamRel[2];
                const float b = ocX * rayDir[0] + ocY * rayDir[1] + ocZ * rayDir[2];
                const float c = (ocX * ocX + ocY * ocY + ocZ * ocZ) - (rec.radius * rec.radius);
                const float disc = b * b - c;
                if (disc >= 0.0f)
                {
                    const float sqrtDisc = std::sqrt(disc);
                    float candidateT = -b - sqrtDisc;
                    if (candidateT < 0.0f) candidateT = -b + sqrtDisc;
                    if (candidateT >= 0.0f && candidateT <= raySegLen)
                    {
                        hitT = candidateT;
                    }
                }
            }

            if (hitT >= 0.0f)
            {
                const bool closer = (bestIdx < 0) ||
                    (hitT + 1e-4f < bestHitT) ||
                    (std::fabs(hitT - bestHitT) <= 1e-4f && volumeTie < bestVolumeTie);
                if (closer)
                {
                    bestIdx = static_cast<S32>(idx);
                    bestHitT = hitT;
                    bestVolumeTie = volumeTie;
                }
            }
        }

        if (bestIdx < 0)
        {
            return false;
        }

        const auto& winner = st.pickableObjects[static_cast<std::size_t>(bestIdx)];
        outObjectUuid = winner.objectUuid;
        outRegionKey = winner.regionKey;
        outNormalizedDepth = std::clamp(bestHitT / raySegLen, 0.0f, 1.0f);
        if (outHitDistanceMeters)
        {
            *outHitDistanceMeters = bestHitT;
        }
        sFas18Telemetry.pickUuidHitsTotal.fetch_add(1u, std::memory_order_relaxed);
        if (winner.regionKey != 0u)
        {
            for (std::size_t idx = 0u; idx < st.pickableObjects.size(); ++idx)
            {
                if (static_cast<S32>(idx) == bestIdx) continue;
                const auto& other = st.pickableObjects[idx];
                if (other.regionKey != 0u && other.regionKey != winner.regionKey)
                {
                    sFas18Telemetry.pickUuidCrossSimDisambiguatedTotal.fetch_add(1u, std::memory_order_relaxed);
                    break;
                }
            }
        }
        return true;
    }

    bool tryPickObjectUuidRayLocked(
        const FiredodoD3D12NativeCutoverState& st,
        S32 screenX,
        S32 screenY,
        bool allowUnselectable,
        LLUUID& outObjectUuid,
        std::uintptr_t& outRegionKey,
        float& outNormalizedDepth,
        float* outHitDistanceMeters) noexcept
    {
        return tryPickObjectUuidRayCommon(
            st,
            screenX,
            screenY,
            allowUnselectable,
            outObjectUuid,
            outRegionKey,
            outNormalizedDepth,
            outHitDistanceMeters);
    }

    bool tryPickObjectUuidRayMainThread(
        const MainThreadPickState& mp,
        S32 screenX,
        S32 screenY,
        bool allowUnselectable,
        LLUUID& outObjectUuid,
        std::uintptr_t& outRegionKey,
        float& outNormalizedDepth,
        float* outHitDistanceMeters) noexcept
    {
        return tryPickObjectUuidRayCommon(
            mp,
            screenX,
            screenY,
            allowUnselectable,
            outObjectUuid,
            outRegionKey,
            outNormalizedDepth,
            outHitDistanceMeters);
    }

} // namespace firedodo_d3d12_cutover
