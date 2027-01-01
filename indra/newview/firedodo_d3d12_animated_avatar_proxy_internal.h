// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
/**
 * @file firedodo_d3d12_animated_avatar_proxy_internal.h
 * @brief Round 127 (Step 2A): Animated Merged 3D Avatar Proxy core — pure C++20 builder,
 *        canonical (joint, invBind) bone palette with mBindShapeMatrix baking, rigid unrigged
 *        attachments as 1-bone skinning, separate geomHash/matHash, per-vertex proxyMatOffset
 *        in GpuRiggedBindVertex40::colorPacked, 3-tier meshoptimizer LODs, and binary disk cache.
 *
 * Pure C++20 header (depends only on STL + firedodo_d3d12_compact_rigged_vb_internal.h +
 * optional meshoptimizer.h when FIREDODO_PROXY_WITH_MESHOPT is defined or auto-detected) so
 * standalone unit tests and live RTX 4080 D3D12 Debug Layer harnesses compile it directly
 * under /W4 /WX.
 */

#include "firedodo_d3d12_compact_rigged_vb_internal.h"

#if defined(__has_include)
#if __has_include("meshoptimizer.h")
#include "meshoptimizer.h"
#define FIREDODO_PROXY_HAS_MESHOPT 1
#endif
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace firedodo_d3d12_avatar_proxy
{
    // Bit 31 of FiredodoGpuDrawPacket::metaPacked[3] (sign bit of high non-negative FP16 shadow cutoff).
    // When set on the base draw packet at uDrawPacketIndex, VSDepthVelocityBindlessMain and
    // VSLitMeshMain decode a 16-bit per-vertex material offset from input.color.rg and resolve
    // gDrawPackets[uDrawPacketIndex + matOff] while treating vertex color as white (1,1,1,1).
    inline constexpr std::uint32_t kGpuMeta3ProxyPerVertexMatBit   = 0x80000000u;
    inline constexpr std::uint32_t kGpuMeta3ShadowCutoffFp16Mask   = 0x7FFFu;

    inline constexpr std::uint32_t kProxyMaxJointsPerSkinChunk     = 256u;
    inline constexpr std::uint32_t kProxyMaxMaterialsPerAvatar     = 4096u;
    inline constexpr std::uint32_t kProxyLodTierCount              = 3u;

    inline constexpr std::uint32_t kProxyBlobMagic                 = 0x31585046u; // "FPX1"
    inline constexpr std::uint32_t kProxyBlobVersion               = 12u;

    // R145: FIREDODO_D3D12_ANIMATED_AVATAR_PROXY defaults ON (=1) after live club A/B validation;
    // set FIREDODO_D3D12_ANIMATED_AVATAR_PROXY=0 (or false/off) to revert to legacy impostor path.
    inline bool parseEnvBoolDefaultFalse(const char* envName) noexcept
    {
#if defined(_MSC_VER)
        char* raw = nullptr;
        std::size_t len = 0u;
        bool on = false;
        if (_dupenv_s(&raw, &len, envName) == 0 && raw != nullptr)
        {
            on = (raw[0] == '1' && raw[1] == '\0') ||
                 _stricmp(raw, "true") == 0 ||
                 _stricmp(raw, "on") == 0;
            std::free(raw);
        }
        return on;
#else
        const char* raw = std::getenv(envName);
        if (!raw || raw[0] == '\0') return false;
        return (raw[0] == '1' && raw[1] == '\0');
#endif
    }

    inline bool animatedAvatarProxyEnvEnabled() noexcept
    {
        static const bool sEnabled =
            firedodo_d3d12_compact_rigged_vb::parseEnvBoolDefaultTrue("FIREDODO_D3D12_ANIMATED_AVATAR_PROXY");
        return sEnabled;
    }

    inline bool animatedAvatarProxyDiskCacheEnabled() noexcept
    {
        static const bool sDiskCache =
            firedodo_d3d12_compact_rigged_vb::parseEnvBoolDefaultTrue(
                "FIREDODO_D3D12_ANIMATED_AVATAR_PROXY_DISK_CACHE");
        return sDiskCache;
    }

    // 1-3 draws per proxy avatar:
    //   0: Opaque (Early-Z, zero discard)
    //   1: AlphaMaskOrHashedHair (alpha-cutout + stochastic hashed alpha hair when TAA/DLSS active)
    //   2: AlphaBlend (only for translucent clothing/veils, or hair when no temporal AA is active)
    enum class ProxyDrawBucket : std::uint8_t
    {
        Opaque                = 0u,
        AlphaMaskOrHashedHair = 1u,
        AlphaBlend            = 2u,
        Count                 = 3u,
    };

    enum class ProxyLodTier : std::uint8_t
    {
        High   = 0u, // > 256 px screen height (~16k-24k tris target)
        Medium = 1u, // 128..256 px (~6k-10k tris target)
        Low    = 2u, // < 128 px (~2k-4k tris target)
    };

    inline constexpr std::uint32_t kProxyTierTargetTris[kProxyLodTierCount] = {
        22000u,
        11000u,
        2600u,
    };

    // Fynd 8: Complementary 4x4 Bayer crossfade step (32 = 2 * 16 -> exact hole-free 1-to-1
    // partition across all 16 Bayer thresholds for c3D in {32,64,96,128,160,192,224} and cProxy = 255-c3D).
    inline constexpr std::uint8_t kProxyCrossfadeStep = 32u;

    constexpr std::uint8_t stepProxyCrossfadeCoverage(
        std::uint8_t currentCov,
        bool targetIsProxy,
        bool instantSnap) noexcept
    {
        if (instantSnap)
        {
            return targetIsProxy ? 0u : 255u;
        }
        if (targetIsProxy)
        {
            if (currentCov == 255u) return static_cast<std::uint8_t>(256u - kProxyCrossfadeStep);
            if (currentCov <= kProxyCrossfadeStep) return 0u;
            return static_cast<std::uint8_t>(currentCov - kProxyCrossfadeStep);
        }
        if (currentCov == 0u) return kProxyCrossfadeStep;
        if (currentCov >= static_cast<std::uint8_t>(256u - kProxyCrossfadeStep)) return 255u;
        return static_cast<std::uint8_t>(currentCov + kProxyCrossfadeStep);
    }

    // DXR TLAS crossfade admission: solid draws (0 or 255) always enter; during Bayer crossfade
    // (1..254), only the >=50% side (>=128) enters so exactly one of 3D or Proxy is in TLAS.
    constexpr bool shouldAdmitDitheredDrawToDxr(std::uint8_t ditherCoverage255) noexcept
    {
        return ditherCoverage255 == 0u || ditherCoverage255 >= 128u;
    }

    // Hysteresis-stabilized screen-height LOD selector (avoids ping-ponging near 256 px / 128 px).
    constexpr ProxyLodTier selectProxyLodTierByScreenHeight(
        float screenHeightPx,
        ProxyLodTier prevTier = ProxyLodTier::Medium) noexcept
    {
        if (prevTier == ProxyLodTier::High)
        {
            if (screenHeightPx < 112.0f) return ProxyLodTier::Low;
            if (screenHeightPx < 232.0f) return ProxyLodTier::Medium;
            return ProxyLodTier::High;
        }
        if (prevTier == ProxyLodTier::Low)
        {
            if (screenHeightPx > 280.0f) return ProxyLodTier::High;
            if (screenHeightPx > 144.0f) return ProxyLodTier::Medium;
            return ProxyLodTier::Low;
        }
        // prevTier == Medium
        if (screenHeightPx > 280.0f) return ProxyLodTier::High;
        if (screenHeightPx < 112.0f) return ProxyLodTier::Low;
        return ProxyLodTier::Medium;
    }

    // Packs 16-bit per-vertex material offset into R8G8B8A8_UNORM colorPacked:
    //   R = matOffset & 0xFF, G = (matOffset >> 8) & 0xFF, B = 255, A = 255.
    // Matches HLSL: uint(color.r*255+0.5) | (uint(color.g*255+0.5) << 8).
    constexpr std::uint32_t packProxyMatOffsetColor(std::uint16_t matOffset) noexcept
    {
        return static_cast<std::uint32_t>(matOffset & 0xFFu) |
               (static_cast<std::uint32_t>((matOffset >> 8u) & 0xFFu) << 8u) |
               0xFFFF0000u;
    }

    constexpr std::uint16_t unpackProxyMatOffsetColor(std::uint32_t colorPacked) noexcept
    {
        return static_cast<std::uint16_t>(colorPacked & 0xFFFFu);
    }

    static_assert(unpackProxyMatOffsetColor(packProxyMatOffsetColor(0u)) == 0u);
    static_assert(unpackProxyMatOffsetColor(packProxyMatOffsetColor(255u)) == 255u);
    static_assert(unpackProxyMatOffsetColor(packProxyMatOffsetColor(256u)) == 256u);
    static_assert(unpackProxyMatOffsetColor(packProxyMatOffsetColor(4095u)) == 4095u);
    static_assert(unpackProxyMatOffsetColor(packProxyMatOffsetColor(65535u)) == 65535u);

    // -------------------------------------------------------------------------
    // FNV-1a 64-bit streaming hash helper (used for separate geomHash & matHash)
    // -------------------------------------------------------------------------
    struct Fnv1a64
    {
        std::uint64_t state = 14695981039346656037ULL;

        void mixBytes(const void* data, std::size_t bytes) noexcept
        {
            const auto* p = static_cast<const std::uint8_t*>(data);
            for (std::size_t i = 0u; i < bytes; ++i)
            {
                state ^= static_cast<std::uint64_t>(p[i]);
                state *= 1099511628211ULL;
            }
        }

        void mixU32(std::uint32_t v) noexcept { mixBytes(&v, sizeof(v)); }
        void mixU64(std::uint64_t v) noexcept { mixBytes(&v, sizeof(v)); }

        void mixQuantizedFloat(float v, float scale = 10000.0f) noexcept
        {
            const std::int32_t q = std::isfinite(v)
                ? static_cast<std::int32_t>(std::llround(static_cast<double>(v) * static_cast<double>(scale)))
                : 0;
            mixU32(static_cast<std::uint32_t>(q));
        }

        std::uint64_t finish() const noexcept { return (state != 0u) ? state : 1u; }
    };

    // Row-major 3x4 affine matrix:
    //   [m00 m01 m02 tx]
    //   [m10 m11 m12 ty]
    //   [m20 m21 m22 tz]
    struct Mat3x4
    {
        std::array<float, 12> m{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f};

        static constexpr Mat3x4 identity() noexcept { return Mat3x4{}; }
    };

    inline Mat3x4 mulMat3x4(const Mat3x4& a, const Mat3x4& b) noexcept
    {
        Mat3x4 out{};
        for (int r = 0; r < 3; ++r)
        {
            const float a0 = a.m[r * 4 + 0];
            const float a1 = a.m[r * 4 + 1];
            const float a2 = a.m[r * 4 + 2];
            const float a3 = a.m[r * 4 + 3];
            out.m[r * 4 + 0] = a0 * b.m[0] + a1 * b.m[4] + a2 * b.m[8];
            out.m[r * 4 + 1] = a0 * b.m[1] + a1 * b.m[5] + a2 * b.m[9];
            out.m[r * 4 + 2] = a0 * b.m[2] + a1 * b.m[6] + a2 * b.m[10];
            out.m[r * 4 + 3] = a0 * b.m[3] + a1 * b.m[7] + a2 * b.m[11] + a3;
        }
        return out;
    }

    inline void transformPoint3x4(const Mat3x4& mat, const float inP[3], float outP[3]) noexcept
    {
        const float x = inP[0], y = inP[1], z = inP[2];
        outP[0] = mat.m[0] * x + mat.m[1] * y + mat.m[2] * z + mat.m[3];
        outP[1] = mat.m[4] * x + mat.m[5] * y + mat.m[6] * z + mat.m[7];
        outP[2] = mat.m[8] * x + mat.m[9] * y + mat.m[10] * z + mat.m[11];
    }

    inline void transformNormal3x4(const Mat3x4& mat, const float inN[3], float outN[3]) noexcept
    {
        const float x = inN[0], y = inN[1], z = inN[2];
        const float nx = mat.m[0] * x + mat.m[1] * y + mat.m[2] * z;
        const float ny = mat.m[4] * x + mat.m[5] * y + mat.m[6] * z;
        const float nz = mat.m[8] * x + mat.m[9] * y + mat.m[10] * z;
        const float lenSq = nx * nx + ny * ny + nz * nz;
        if (std::isfinite(lenSq) && lenSq > 1e-12f)
        {
            const float inv = 1.0f / std::sqrt(lenSq);
            outN[0] = nx * inv;
            outN[1] = ny * inv;
            outN[2] = nz * inv;
        }
        else
        {
            outN[0] = 0.0f;
            outN[1] = 0.0f;
            outN[2] = 1.0f;
        }
    }

    // -------------------------------------------------------------------------
    // Canonical (jointIdx, invBind) Bone Palette Deduplicator
    // -------------------------------------------------------------------------
    // In SL, two attachments can reference the SAME canonical avatar joint with
    // DIFFERENT mInvBindMatrix (custom joint offsets / Bento heads / shoes).
    // Deduplicating on (canonicalJointIdx, quantized invBind) keeps one palette
    // entry when they match and separates them cleanly when they differ.
    struct ProxyBonePaletteEntry
    {
        std::uint16_t canonicalJointIdx = 0u;
        std::uint16_t flags = 0u; // bit 0 = rigid unrigged attachment
        Mat3x4        invBind = Mat3x4::identity();
    };

    class ProxyBonePaletteBuilder
    {
    public:
        std::uint32_t internEntry(
            std::uint16_t canonicalJointIdx,
            const Mat3x4& invBind,
            bool isRigidAttachment = false)
        {
            Fnv1a64 h{};
            h.mixU32(static_cast<std::uint32_t>(canonicalJointIdx));
            h.mixU32(isRigidAttachment ? 1u : 0u);
            for (float v : invBind.m)
            {
                h.mixQuantizedFloat(v, 10000.0f);
            }
            const std::uint64_t key = h.finish();

            auto range = mBucketByHash.equal_range(key);
            for (auto it = range.first; it != range.second; ++it)
            {
                const auto& existing = mEntries[it->second];
                if (existing.canonicalJointIdx == canonicalJointIdx &&
                    ((existing.flags & 1u) != 0u) == isRigidAttachment &&
                    matricesNearlyEqual(existing.invBind, invBind))
                {
                    return it->second;
                }
            }
            const std::uint32_t newIdx = static_cast<std::uint32_t>(mEntries.size());
            ProxyBonePaletteEntry e{};
            e.canonicalJointIdx = canonicalJointIdx;
            e.flags = isRigidAttachment ? 1u : 0u;
            e.invBind = invBind;
            mEntries.push_back(e);
            mBucketByHash.emplace(key, newIdx);
            return newIdx;
        }

        const std::vector<ProxyBonePaletteEntry>& entries() const noexcept { return mEntries; }

    private:
        static bool matricesNearlyEqual(const Mat3x4& a, const Mat3x4& b) noexcept
        {
            for (std::size_t i = 0u; i < 12u; ++i)
            {
                if (std::fabs(a.m[i] - b.m[i]) > 1e-4f)
                {
                    return false;
                }
            }
            return true;
        }

        std::vector<ProxyBonePaletteEntry> mEntries;
        std::unordered_multimap<std::uint64_t, std::uint32_t> mBucketByHash;
    };

    // Computes a frame-skip cadence from smoothed viewer FPS and distance so proxy skeletons
    // target consistent Hz (20/15/10 Hz normal, 15/11/8 Hz under CPU pressure) instead of
    // turning into 3-7 Hz slideshows when FPS drops in crowded clubs.
    inline std::uint32_t computeTimeBasedProxyCadence(
        float smoothedFps,
        float distSq,
        std::uint8_t cpuCadenceLevel) noexcept
    {
        const float fps = (std::isfinite(smoothedFps) && smoothedFps >= 5.0f && smoothedFps <= 360.0f)
            ? smoothedFps
            : 60.0f;
        float targetHz = 20.0f;
        std::uint32_t maxSkip = 4u;
        if (distSq > (22.0f * 22.0f))
        {
            targetHz = (cpuCadenceLevel >= 2u) ? 8.0f : 10.0f;
            maxSkip = 6u;
        }
        else if (distSq > (14.0f * 14.0f))
        {
            targetHz = (cpuCadenceLevel >= 2u) ? 11.0f : 15.0f;
            maxSkip = 5u;
        }
        else
        {
            targetHz = (cpuCadenceLevel >= 2u) ? 15.0f : 20.0f;
            maxSkip = 4u;
        }
        const int rounded = static_cast<int>(std::lround(fps / targetHz));
        const int clamped = std::clamp(rounded, 1, static_cast<int>(maxSkip));
        return static_cast<std::uint32_t>(clamped);
    }

    // Checks whether two 3x4-row bone palettes are close enough (max bone translation delta <=
    // maxJumpMeters) for smooth linear palette interpolation without teleport/sit-stand smear.
    inline bool canInterpolateProxyBonePalette(
        const float* startPalette,
        const float* targetPalette,
        std::size_t floatCount,
        float maxJumpMeters = 0.75f) noexcept
    {
        if (!startPalette || !targetPalette || floatCount < 12u || (floatCount % 12u) != 0u)
        {
            return false;
        }
        const float maxJumpSq = maxJumpMeters * maxJumpMeters;
        for (std::size_t off = 0u; off + 11u < floatCount; off += 12u)
        {
            const float dx = targetPalette[off + 3u] - startPalette[off + 3u];
            const float dy = targetPalette[off + 7u] - startPalette[off + 7u];
            const float dz = targetPalette[off + 11u] - startPalette[off + 11u];
            const float dSq = dx * dx + dy * dy + dz * dz;
            if (!std::isfinite(dSq) || dSq > maxJumpSq)
            {
                return false;
            }
        }
        return true;
    }

    inline void blendProxyBonePalette(
        const float* startPalette,
        const float* targetPalette,
        float alpha,
        std::size_t floatCount,
        float* outPalette) noexcept
    {
        const float t = std::clamp(alpha, 0.0f, 1.0f);
        const float invT = 1.0f - t;
        for (std::size_t i = 0u; i < floatCount; ++i)
        {
            outPalette[i] = startPalette[i] * invT + targetPalette[i] * t;
        }
    }

    // Evaluates the GPU bone palette (3 float4 rows per palette entry) for one skin chunk
    // from the avatar's live canonical joint world matrices.
    inline void evaluateProxyChunkBonePalette(
        const std::vector<ProxyBonePaletteEntry>& globalPalette,
        const std::vector<std::uint32_t>& chunkGlobalJointIndices,
        const Mat3x4* canonicalJointWorldMats,
        std::size_t canonicalJointCount,
        float* outPaletteFloat4Rows) noexcept
    {
        const Mat3x4 ident = Mat3x4::identity();
        for (std::size_t i = 0u; i < chunkGlobalJointIndices.size(); ++i)
        {
            const std::uint32_t gIdx = chunkGlobalJointIndices[i];
            const auto& entry = globalPalette[gIdx];
            const Mat3x4& jointWorld =
                (canonicalJointWorldMats && entry.canonicalJointIdx < canonicalJointCount)
                    ? canonicalJointWorldMats[entry.canonicalJointIdx]
                    : ident;
            const Mat3x4 skinMat = mulMat3x4(jointWorld, entry.invBind);
            std::memcpy(outPaletteFloat4Rows + i * 12u, skinMat.m.data(), 12u * sizeof(float));
        }
    }

    // -------------------------------------------------------------------------
    // Proxy Face Source Snapshot (captured on main thread, simplified on worker)
    // -------------------------------------------------------------------------
    struct ProxySourceVertex
    {
        float         pos[3]{0.0f, 0.0f, 0.0f};
        float         norm[3]{0.0f, 0.0f, 1.0f};
        float         uv[2]{0.0f, 0.0f};
        std::uint16_t localJoints[4]{0u, 0u, 0u, 0u};
        float         weights[4]{1.0f, 0.0f, 0.0f, 0.0f};
    };

    struct ProxySourceFace
    {
        std::uint64_t sourceFaceId = 0u;       // stable key (objectLocalId << 16 | faceIdx)
        std::uint32_t ownerAttachmentId = 0u;  // 0 = classic Linden body; >0 = attachment root localId
        std::uint16_t materialIndex = 0u;      // index into avatar's material table (0..kProxyMaxMaterialsPerAvatar-1)
        ProxyDrawBucket bucket = ProxyDrawBucket::Opaque;
        bool          isHairOrFineAlpha = false;
        bool          isBodySkin = false;      // true for classic body or BOM-baked skin faces
        bool          isAlphaHidden = false;   // hidden by BOM/HUD alpha cut -> stripped completely!
        bool          isFlexiOrParticleOrLight = false; // explicit exclusion flag (legacy/test)
        bool          isFlexiblePrim = false;  // Fynd 9: flexible hair/skirt snapshotted rigidly
        bool          isRigidAttachment = false;
        std::uint16_t rigidAttachJointIdx = 0u;
        Mat3x4        bindShapeMatrix = Mat3x4::identity(); // baked into bind pos/norm (or rigid local mat)
        // Per-face local palette mapping: localJoint -> (canonicalJointIdx, invBind3x4)
        std::vector<ProxyBonePaletteEntry> localJointMap;
        std::vector<ProxySourceVertex>     vertices;
        std::vector<std::uint32_t>         indices;
    };

    // Material descriptor (hashed separately from geometry via matHash so HUD color/texture
    // updates only refresh the FiredodoGpuDrawPacket material slice without rebuilding geometry).
    struct ProxyFaceMaterialDesc
    {
        std::uint64_t sourceFaceId = 0u;
        std::uint64_t baseColorTexKey = 0u;
        std::uint64_t normalTexKey = 0u;
        std::uint64_t ormTexKey = 0u;
        std::uint64_t emissiveTexKey = 0u;
        std::uint32_t baseColorSlot = 2u;
        std::uint32_t normalSlot = 0u;
        std::uint32_t ormSlot = 0u;
        std::uint32_t emissiveSlot = 0u;
        std::array<float, 4> baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};
        std::array<float, 4> materialParams{0.5f, 0.0f, 0.0f, 0.0f};
        std::array<float, 4> texCoordScaleBias{1.0f, 1.0f, 0.0f, 0.0f};
        std::array<float, 4> pbrEmissiveRgb{0.0f, 0.0f, 0.0f, 0.0f};
        std::array<float, 6> texMatrix2x3{1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
        bool          hasTexMatrix2x3 = false;
        std::uint32_t materialFlags = 0u;
        float         alphaCutoff = 0.0f;
        ProxyDrawBucket bucket = ProxyDrawBucket::Opaque;
        bool          useHashedAlpha = false;
    };

    inline std::uint64_t computeProxyGeometryHash(const std::vector<ProxySourceFace>& faces) noexcept
    {
        std::vector<std::uint64_t> faceHashes;
        faceHashes.reserve(faces.size());
        for (const auto& f : faces)
        {
            if (f.isAlphaHidden || f.isFlexiOrParticleOrLight || f.vertices.empty() || f.indices.size() < 3u)
            {
                continue;
            }
            Fnv1a64 fh{};
            fh.mixU64(f.sourceFaceId);
            fh.mixU32(static_cast<std::uint32_t>(f.bucket));
            fh.mixU32(f.isHairOrFineAlpha ? 1u : 0u);
            fh.mixU32(f.isBodySkin ? 1u : 0u);
            fh.mixU32(f.isRigidAttachment ? 1u : 0u);
            fh.mixU32(static_cast<std::uint32_t>(f.rigidAttachJointIdx));
            fh.mixU32(static_cast<std::uint32_t>(f.vertices.size()));
            fh.mixU32(static_cast<std::uint32_t>(f.indices.size()));
            // Exclude live-pose rigid bindShapeMatrix (invAttachJointWorld * objWorld) from the
            // cache hash because f.sourceFaceId already mixes persistent attachJointIdx/scale/localPos,
            // and exclude classic system-mesh live morphed/breathing vertex coords (ownerAttachmentId==0).
            if (!f.isRigidAttachment)
            {
                for (float v : f.bindShapeMatrix.m) fh.mixQuantizedFloat(v, 100.0f);
            }
            for (const auto& jm : f.localJointMap)
            {
                fh.mixU32(jm.canonicalJointIdx);
                for (float v : jm.invBind.m) fh.mixQuantizedFloat(v, 100.0f);
            }
            if (f.ownerAttachmentId != 0u && !f.isFlexiblePrim)
            {
                // Sample first/mid/last bind-pose vertex positions (1 cm quantization)
                const std::size_t n = f.vertices.size();
                const std::size_t sampleIdx[3] = {0u, n / 2u, n - 1u};
                for (std::size_t si : sampleIdx)
                {
                    fh.mixQuantizedFloat(f.vertices[si].pos[0], 100.0f);
                    fh.mixQuantizedFloat(f.vertices[si].pos[1], 100.0f);
                    fh.mixQuantizedFloat(f.vertices[si].pos[2], 100.0f);
                }
            }
            faceHashes.push_back(fh.finish());
        }
        // Sort per-face hashes so geomHash is 100% independent of attachment traversal order.
        std::sort(faceHashes.begin(), faceHashes.end());
        Fnv1a64 h{};
        h.mixU32(kProxyBlobVersion);
        h.mixU32(static_cast<std::uint32_t>(faceHashes.size()));
        for (std::uint64_t fh : faceHashes)
        {
            h.mixU64(fh);
        }
        return h.finish();
    }

    inline std::uint64_t computeProxyMaterialHash(const std::vector<ProxyFaceMaterialDesc>& mats) noexcept
    {
        Fnv1a64 h{};
        h.mixU32(static_cast<std::uint32_t>(mats.size()));
        for (const auto& m : mats)
        {
            h.mixU64(m.sourceFaceId);
            h.mixU64(m.baseColorTexKey);
            h.mixU64(m.normalTexKey);
            h.mixU64(m.ormTexKey);
            h.mixU64(m.emissiveTexKey);
            h.mixU32(m.baseColorSlot);
            h.mixU32(m.normalSlot);
            h.mixU32(m.ormSlot);
            h.mixU32(m.emissiveSlot);
            for (float v : m.baseColorFactor) h.mixQuantizedFloat(v, 1000.0f);
            for (float v : m.materialParams) h.mixQuantizedFloat(v, 1000.0f);
            for (float v : m.texCoordScaleBias) h.mixQuantizedFloat(v, 1000.0f);
            for (float v : m.pbrEmissiveRgb) h.mixQuantizedFloat(v, 1000.0f);
            h.mixU32(m.hasTexMatrix2x3 ? 1u : 0u);
            if (m.hasTexMatrix2x3)
            {
                for (float v : m.texMatrix2x3) h.mixQuantizedFloat(v, 1000.0f);
            }
            h.mixU32(m.materialFlags);
            h.mixQuantizedFloat(m.alphaCutoff, 1000.0f);
            h.mixU32(static_cast<std::uint32_t>(m.bucket));
            h.mixU32(m.useHashedAlpha ? 1u : 0u);
        }
        return h.finish();
    }

    // -------------------------------------------------------------------------
    // Built Merged Proxy Geometry (per LOD tier, ready for GpuRiggedBindVertex40)
    // -------------------------------------------------------------------------
    struct ProxySkinChunk
    {
        std::uint32_t firstVertex = 0u;
        std::uint32_t vertexCount = 0u;
        // Local joint index 0..255 -> index in BuiltAvatarProxy::bonePalette
        std::vector<std::uint32_t> paletteIndices;
    };

    struct ProxyBucketSpan
    {
        std::uint32_t firstIndex = 0u;
        std::uint32_t indexCount = 0u;
    };

    struct BuiltProxyLodLevel
    {
        std::vector<firedodo_d3d12_compact_rigged_vb::GpuRiggedBindVertex40> vertices;
        std::vector<std::uint32_t> indices;
        std::vector<ProxySkinChunk> skinChunks;
        std::array<ProxyBucketSpan, 3> bucketSpans{};
    };

    struct BuiltAvatarProxy
    {
        std::uint64_t geomHash = 0u;
        std::uint16_t materialCount = 0u;
        std::uint32_t sourceTriangles = 0u;
        std::uint32_t strippedHiddenFaces = 0u;
        std::uint32_t rigidAttachmentFaces = 0u;
        // Exact sourceFaceId for each compact material slot 0..materialCount-1.
        // Guarantees cachedMatDraws always matches materialCount verbatim (zero OOB matOff reads).
        std::vector<std::uint64_t> materialFaceIds;
        std::vector<ProxyBonePaletteEntry> bonePalette;
        std::array<BuiltProxyLodLevel, kProxyLodTierCount> lods{};
    };

    // Simplifies one face's triangle list using meshoptimizer (when available), returning
    // compacted vertices + indices for that face. Material boundaries are strictly preserved
    // because each face is simplified before merging into the unified avatar buffers.
    inline void simplifyFaceForProxyTier(
        const std::vector<ProxySourceVertex>& srcVerts,
        const std::vector<std::uint32_t>& srcIndices,
        std::uint32_t targetIndexCount,
        bool isHairOrFineAlpha,
        std::uint32_t tier,
        std::vector<ProxySourceVertex>& outVerts,
        std::vector<std::uint32_t>& outIndices)
    {
        outVerts.clear();
        outIndices.clear();
        if (srcVerts.empty() || srcIndices.size() < 3u)
        {
            return;
        }
        const std::size_t srcIdxCount = (srcIndices.size() / 3u) * 3u;
        if (srcIdxCount < 3u)
        {
            return;
        }

        std::vector<std::uint32_t> simplified(srcIdxCount);
        std::size_t simplifiedCount = srcIdxCount;

#if defined(FIREDODO_PROXY_HAS_MESHOPT)
        const std::size_t clampedTarget = std::max<std::size_t>(
            12u,
            std::min<std::size_t>(srcIdxCount, (static_cast<std::size_t>(targetIndexCount) / 3u) * 3u));
        if (clampedTarget < srcIdxCount && srcIdxCount >= 36u)
        {
            // Keep High tier strictly topology-preserving with locked borders on pass 1.
            // Paket G/H/I: Keep High & Medium strictly topology-preserving QEM (NO meshopt_simplifySloppy).
            // When SL UV-island splits stall pass 1 above target, pass 2 runs topology-preserving
            // meshopt_SimplifyPermissive (collapses across attribute seams without voxel shredding)
            // so 65-avatar clubs stay compact (~40-65 MB instead of 298 MB) and 2M-tri monster avatars
            // always produce uploadable High/Medium tiers; reserve simplifySloppy strictly for Low (tier >= 2).
            const unsigned int simpOpts = (tier == 0u) ? meshopt_SimplifyLockBorder : 0u;
            const float targetError = isHairOrFineAlpha
                ? ((tier == 0u) ? 0.014f : ((tier == 1u) ? 0.032f : 0.10f))
                : ((tier == 0u) ? 0.006f : ((tier == 1u) ? 0.035f : 0.14f));
            float resultError = 0.0f;
            simplifiedCount = meshopt_simplify(
                simplified.data(),
                srcIndices.data(),
                srcIdxCount,
                &srcVerts[0].pos[0],
                srcVerts.size(),
                sizeof(ProxySourceVertex),
                clampedTarget,
                targetError,
                simpOpts,
                &resultError);
            const bool needPermissive =
                (tier == 0u && simplifiedCount > clampedTarget * 2u && simplifiedCount > 180u) ||
                (tier >= 1u && simplifiedCount > (clampedTarget * 3u) / 2u);
            if (needPermissive)
            {
                std::vector<std::uint32_t> perm(simplifiedCount);
                const unsigned int permOpts = (tier >= 2u)
                    ? (meshopt_SimplifyPermissive | meshopt_SimplifyPrune)
                    : meshopt_SimplifyPermissive;
                const float permError = isHairOrFineAlpha
                    ? ((tier == 0u) ? 0.022f : ((tier == 1u) ? 0.045f : 0.10f))
                    : ((tier == 0u) ? 0.012f : ((tier == 1u) ? 0.055f : 0.14f));
                const std::size_t permCount = meshopt_simplify(
                    perm.data(),
                    simplified.data(),
                    simplifiedCount,
                    &srcVerts[0].pos[0],
                    srcVerts.size(),
                    sizeof(ProxySourceVertex),
                    clampedTarget,
                    permError,
                    permOpts,
                    &resultError);
                if (permCount >= 12u && permCount < simplifiedCount)
                {
                    simplified.swap(perm);
                    simplifiedCount = permCount;
                }
            }
            // Controlled sloppy fallback ONLY on distant Low tier (tier >= 2) when even permissive stalls
            const bool needSloppy =
                (tier >= 2u) &&
                ((!isHairOrFineAlpha && simplifiedCount > (clampedTarget * 3u) / 2u) ||
                 (isHairOrFineAlpha && simplifiedCount > clampedTarget * 2u));
            if (needSloppy)
            {
                std::vector<std::uint32_t> sloppy(srcIdxCount);
                const float sloppyErr = isHairOrFineAlpha ? 0.12f : 0.22f;
                const std::size_t sloppyCount = meshopt_simplifySloppy(
                    sloppy.data(),
                    srcIndices.data(),
                    srcIdxCount,
                    &srcVerts[0].pos[0],
                    srcVerts.size(),
                    sizeof(ProxySourceVertex),
                    clampedTarget,
                    sloppyErr,
                    &resultError);
                if (sloppyCount >= 12u && sloppyCount < simplifiedCount)
                {
                    simplified.swap(sloppy);
                    simplifiedCount = sloppyCount;
                }
            }
            if (simplifiedCount < 3u)
            {
                std::memcpy(simplified.data(), srcIndices.data(), srcIdxCount * sizeof(std::uint32_t));
                simplifiedCount = srcIdxCount;
            }
        }
        else
        {
            std::memcpy(simplified.data(), srcIndices.data(), srcIdxCount * sizeof(std::uint32_t));
        }
#else
        (void)targetIndexCount;
        (void)isHairOrFineAlpha;
        (void)tier;
        std::memcpy(simplified.data(), srcIndices.data(), srcIdxCount * sizeof(std::uint32_t));
#endif

        simplified.resize(simplifiedCount);

        // Compact vertex buffer so only referenced vertices enter the merged proxy
        std::vector<std::uint32_t> remap(srcVerts.size(), 0xFFFFFFFFu);
        outIndices.reserve(simplifiedCount);
        for (std::uint32_t idx : simplified)
        {
            if (idx >= srcVerts.size())
            {
                outVerts.clear();
                outIndices.clear();
                return;
            }
            if (remap[idx] == 0xFFFFFFFFu)
            {
                remap[idx] = static_cast<std::uint32_t>(outVerts.size());
                outVerts.push_back(srcVerts[idx]);
            }
            outIndices.push_back(remap[idx]);
        }
    }

    // -------------------------------------------------------------------------
    // Paket G: Geometric Layered Tight-Clothing Protection (off-thread build)
    // -------------------------------------------------------------------------
    // Tight-fitting SL clothing (shorts, leggings, bodysuits, stockings, boots,
    // corsets) sits only 1-3 mm outside the mesh body. When simplified on Medium
    // or Low proxy tiers, curved clothing chords shrink inward by 1-4 mm and
    // underlying body/inner-layer vertices poke through.
    //
    // At build time we evaluate every attachment into unified metric pose space
    // using canonicalJointWorlds, hash outer non-skin surface samples (vertices +
    // triangle centroids + long-edge midpoints), and push covered inner-layer
    // vertices inward along their local normal scaled by 1 / |S_3x3 * norm| so
    // the exact metric clearance stays locked behind the clothing through every
    // future animation frame while bare skin and outer clothing stay untouched.
    struct ProxyOuterSurfaceSample
    {
        float pos[3]{0.0f, 0.0f, 0.0f};
        float norm[3]{0.0f, 0.0f, 1.0f};
        std::uint32_t ownerAttachmentId = 0u;
        std::uint8_t  bucket = 0u;
        std::uint8_t  pad[3]{0u, 0u, 0u};
    };

    inline std::uint64_t packProxySpatialCellKey(std::int32_t cx, std::int32_t cy, std::int32_t cz) noexcept
    {
        constexpr std::int64_t kBias = 1 << 20;
        const std::uint64_t ux = static_cast<std::uint64_t>(std::clamp<std::int64_t>(static_cast<std::int64_t>(cx) + kBias, 0, (1LL << 21) - 1));
        const std::uint64_t uy = static_cast<std::uint64_t>(std::clamp<std::int64_t>(static_cast<std::int64_t>(cy) + kBias, 0, (1LL << 21) - 1));
        const std::uint64_t uz = static_cast<std::uint64_t>(std::clamp<std::int64_t>(static_cast<std::int64_t>(cz) + kBias, 0, (1LL << 21) - 1));
        return (ux << 42u) | (uy << 21u) | uz;
    }

    inline std::int32_t proxySpatialCellCoord(float v, float invCellSize) noexcept
    {
        return static_cast<std::int32_t>(std::floor(v * invCellSize));
    }

    inline void evalProxyFaceVertexMetricPose(
        const ProxySourceFace& f,
        const std::vector<Mat3x4>& faceSkinMats,
        const ProxySourceVertex& sv,
        float outBakedPos[3],
        float outBakedNorm[3],
        float outPosePos[3],
        float outPoseNorm[3],
        float& outMetricNormalScale) noexcept
    {
        Mat3x4 skinM = Mat3x4::identity();
        if (f.isRigidAttachment)
        {
            outBakedPos[0] = sv.pos[0];
            outBakedPos[1] = sv.pos[1];
            outBakedPos[2] = sv.pos[2];
            const float nLenSq = sv.norm[0] * sv.norm[0] + sv.norm[1] * sv.norm[1] + sv.norm[2] * sv.norm[2];
            if (std::isfinite(nLenSq) && nLenSq > 1e-12f)
            {
                const float invN = 1.0f / std::sqrt(nLenSq);
                outBakedNorm[0] = sv.norm[0] * invN;
                outBakedNorm[1] = sv.norm[1] * invN;
                outBakedNorm[2] = sv.norm[2] * invN;
            }
            else
            {
                outBakedNorm[0] = 0.0f;
                outBakedNorm[1] = 0.0f;
                outBakedNorm[2] = 1.0f;
            }
            if (!faceSkinMats.empty())
            {
                skinM = faceSkinMats[0];
            }
        }
        else
        {
            transformPoint3x4(f.bindShapeMatrix, sv.pos, outBakedPos);
            transformNormal3x4(f.bindShapeMatrix, sv.norm, outBakedNorm);
            if (!faceSkinMats.empty())
            {
                std::array<float, 12> acc{};
                float wSum = 0.0f;
                for (int k = 0; k < 4; ++k)
                {
                    const float w = sv.weights[k];
                    if (w > 0.0f)
                    {
                        const std::size_t lj = (sv.localJoints[k] < faceSkinMats.size())
                            ? static_cast<std::size_t>(sv.localJoints[k])
                            : 0u;
                        const auto& jm = faceSkinMats[lj].m;
                        for (std::size_t i = 0u; i < 12u; ++i)
                        {
                            acc[i] += w * jm[i];
                        }
                        wSum += w;
                    }
                }
                if (wSum > 1e-5f)
                {
                    const float invW = 1.0f / wSum;
                    for (std::size_t i = 0u; i < 12u; ++i)
                    {
                        skinM.m[i] = acc[i] * invW;
                    }
                }
                else
                {
                    skinM = faceSkinMats[0];
                }
            }
        }

        transformPoint3x4(skinM, outBakedPos, outPosePos);
        const float wx = skinM.m[0] * outBakedNorm[0] + skinM.m[1] * outBakedNorm[1] + skinM.m[2] * outBakedNorm[2];
        const float wy = skinM.m[4] * outBakedNorm[0] + skinM.m[5] * outBakedNorm[1] + skinM.m[6] * outBakedNorm[2];
        const float wz = skinM.m[8] * outBakedNorm[0] + skinM.m[9] * outBakedNorm[1] + skinM.m[10] * outBakedNorm[2];
        const float wLenSq = wx * wx + wy * wy + wz * wz;
        if (std::isfinite(wLenSq) && wLenSq > 1e-8f)
        {
            outMetricNormalScale = std::sqrt(wLenSq);
            const float invL = 1.0f / outMetricNormalScale;
            outPoseNorm[0] = wx * invL;
            outPoseNorm[1] = wy * invL;
            outPoseNorm[2] = wz * invL;
        }
        else
        {
            outMetricNormalScale = 0.0f;
            outPoseNorm[0] = 0.0f;
            outPoseNorm[1] = 0.0f;
            outPoseNorm[2] = 1.0f;
        }
    }

    struct ProxyOuterSurfaceSpatialHash
    {
        static constexpr float kCellSize = 0.020f;
        static constexpr float kInvCellSize = 1.0f / kCellSize;
        static constexpr float kDedupCellSize = 0.008f;
        static constexpr float kInvDedupCellSize = 1.0f / kDedupCellSize;
        static constexpr std::size_t kMaxSamples = 96000u;

        std::vector<ProxyOuterSurfaceSample> samples;
        std::vector<std::uint32_t> sortedIndices;
        std::unordered_map<std::uint64_t, std::pair<std::uint32_t, std::uint32_t>> cellRanges;

        bool empty() const noexcept { return samples.empty(); }

        void finalize()
        {
            if (samples.empty())
            {
                return;
            }
            struct CellEntry
            {
                std::uint64_t cellKey;
                std::uint32_t sampleIdx;
            };
            std::vector<CellEntry> entries;
            entries.reserve(samples.size());
            for (std::uint32_t i = 0u; i < static_cast<std::uint32_t>(samples.size()); ++i)
            {
                const auto& s = samples[i];
                const std::uint64_t key = packProxySpatialCellKey(
                    proxySpatialCellCoord(s.pos[0], kInvCellSize),
                    proxySpatialCellCoord(s.pos[1], kInvCellSize),
                    proxySpatialCellCoord(s.pos[2], kInvCellSize));
                entries.push_back(CellEntry{key, i});
            }
            std::sort(entries.begin(), entries.end(), [](const CellEntry& a, const CellEntry& b) {
                return a.cellKey < b.cellKey;
            });
            sortedIndices.resize(entries.size());
            cellRanges.reserve(entries.size() / 2u + 16u);
            std::size_t i = 0u;
            while (i < entries.size())
            {
                const std::uint64_t key = entries[i].cellKey;
                const std::size_t start = i;
                while (i < entries.size() && entries[i].cellKey == key)
                {
                    sortedIndices[i] = entries[i].sampleIdx;
                    ++i;
                }
                cellRanges.emplace(
                    key,
                    std::make_pair(
                        static_cast<std::uint32_t>(start),
                        static_cast<std::uint32_t>(i - start)));
            }
        }

        float queryCoveredInsetMeters(
            const float posePos[3],
            const float poseNorm[3],
            std::uint32_t ownerAttachmentId,
            bool isBodySkin,
            ProxyDrawBucket bucket,
            std::uint32_t tier,
            bool* outDeepOpaqueCovered = nullptr) const noexcept
        {
            if (outDeepOpaqueCovered)
            {
                *outDeepOpaqueCovered = false;
            }
            if (samples.empty() || tier >= kProxyLodTierCount)
            {
                return 0.0f;
            }
            // Paket H: Allow both Opaque and AlphaMask non-BOM bodies (SL mesh bodies using
            // DIFFUSE_ALPHA_MODE_MASK / alpha-cut HUDs with custom applier skins) to inset cleanly
            // beneath opaque outer clothing on ALL 3 tiers (High, Medium, Low).
            if (!isBodySkin && bucket == ProxyDrawBucket::AlphaBlend)
            {
                return 0.0f;
            }

            static constexpr float kBodyUnderOpaqueInset[kProxyLodTierCount]  = {0.0115f, 0.0125f, 0.0145f};
            static constexpr float kBodyUnderAlphaInset[kProxyLodTierCount]   = {0.0070f, 0.0080f, 0.0095f};
            static constexpr float kInnerUnderOpaqueInset[kProxyLodTierCount] = {0.0090f, 0.0105f, 0.0120f};

            const float maxLat = isBodySkin ? 0.022f : 0.020f;
            const float fullLat = isBodySkin ? 0.012f : 0.011f;
            const float maxLatSq = maxLat * maxLat;
            const float minNormD = isBodySkin ? -0.005f : 0.0003f;
            const float maxNormD = isBodySkin ? 0.026f : 0.024f;
            const float fullNormD = isBodySkin ? 0.018f : 0.016f;
            const float minNormDot = isBodySkin ? 0.45f : 0.55f;

            const std::int32_t cx0 = proxySpatialCellCoord(posePos[0], kInvCellSize);
            const std::int32_t cy0 = proxySpatialCellCoord(posePos[1], kInvCellSize);
            const std::int32_t cz0 = proxySpatialCellCoord(posePos[2], kInvCellSize);

            float bestInset = 0.0f;
            const float maxPossible = isBodySkin
                ? kBodyUnderOpaqueInset[tier]
                : kInnerUnderOpaqueInset[tier];
            if (maxPossible <= 0.0f)
            {
                return 0.0f;
            }

            for (std::int32_t dz = -1; dz <= 1; ++dz)
            {
                for (std::int32_t dy = -1; dy <= 1; ++dy)
                {
                    for (std::int32_t dx = -1; dx <= 1; ++dx)
                    {
                        const auto it = cellRanges.find(packProxySpatialCellKey(cx0 + dx, cy0 + dy, cz0 + dz));
                        if (it == cellRanges.end())
                        {
                            continue;
                        }
                        const std::uint32_t first = it->second.first;
                        const std::uint32_t count = it->second.second;
                        for (std::uint32_t k = 0u; k < count; ++k)
                        {
                            const auto& s = samples[sortedIndices[first + k]];
                            if (s.ownerAttachmentId == ownerAttachmentId)
                            {
                                continue;
                            }
                            const bool sampleOpaque = (s.bucket == static_cast<std::uint8_t>(ProxyDrawBucket::Opaque));
                            if (!isBodySkin && !sampleOpaque)
                            {
                                continue;
                            }
                            const float baseInset = isBodySkin
                                ? (sampleOpaque ? kBodyUnderOpaqueInset[tier] : kBodyUnderAlphaInset[tier])
                                : kInnerUnderOpaqueInset[tier];
                            if (baseInset <= bestInset)
                            {
                                continue;
                            }
                            const float ndot =
                                poseNorm[0] * s.norm[0] +
                                poseNorm[1] * s.norm[1] +
                                poseNorm[2] * s.norm[2];
                            if (ndot < minNormDot)
                            {
                                continue;
                            }
                            const float rx = s.pos[0] - posePos[0];
                            const float ry = s.pos[1] - posePos[1];
                            const float rz = s.pos[2] - posePos[2];
                            const float dNorm = rx * poseNorm[0] + ry * poseNorm[1] + rz * poseNorm[2];
                            if (dNorm < minNormD || dNorm > maxNormD)
                            {
                                continue;
                            }
                            const float lx = rx - dNorm * poseNorm[0];
                            const float ly = ry - dNorm * poseNorm[1];
                            const float lz = rz - dNorm * poseNorm[2];
                            const float latSq = lx * lx + ly * ly + lz * lz;
                            if (latSq > maxLatSq)
                            {
                                continue;
                            }
                            const float latDist = std::sqrt(latSq);
                            const float latW = (latDist <= fullLat)
                                ? 1.0f
                                : std::clamp((maxLat - latDist) / (maxLat - fullLat), 0.0f, 1.0f);
                            const float normW = (dNorm <= fullNormD)
                                ? 1.0f
                                : std::clamp((maxNormD - dNorm) / (maxNormD - fullNormD), 0.0f, 1.0f);
                            const float candInset = baseInset * latW * normW;
                            if (outDeepOpaqueCovered && isBodySkin && sampleOpaque &&
                                candInset >= kBodyUnderOpaqueInset[tier] * 0.90f)
                            {
                                *outDeepOpaqueCovered = true;
                            }
                            if (candInset > bestInset)
                            {
                                bestInset = candInset;
                                if (bestInset >= maxPossible * 0.995f &&
                                    (!outDeepOpaqueCovered || *outDeepOpaqueCovered || !isBodySkin))
                                {
                                    return bestInset;
                                }
                            }
                        }
                    }
                }
            }
            return bestInset;
        }
    };

    // Main worker-thread builder: produces all 3 LOD tiers, deduplicated (joint, invBind) palette,
    // mBindShapeMatrix-baked vertices, 1-bone rigid attachments, >256-bone skin chunks,
    // geometric layered tight-clothing inner-body inset, and 1-3 bucketed index spans.
    inline BuiltAvatarProxy buildMergedAnimatedAvatarProxy(
        const std::vector<ProxySourceFace>& faces,
        const std::vector<Mat3x4>& canonicalJointWorlds = {})
    {
        BuiltAvatarProxy result{};
        result.geomHash = computeProxyGeometryHash(faces);

        ProxyBonePaletteBuilder paletteBuilder;
        struct PreparedFace
        {
            const ProxySourceFace* src = nullptr;
            std::vector<std::uint32_t> globalJointRemap; // localJoint -> globalPaletteIdx
            std::vector<Mat3x4> skinMats;                // localJoint -> jointWorld * invBind (or rigid mat)
            std::uint32_t rigidGlobalJoint = 0u;
            std::uint32_t srcTris = 0u;
            double        surfaceArea = 0.0;
        };

        std::vector<PreparedFace> activeFaces;
        activeFaces.reserve(faces.size());
        std::uint16_t maxMatIdx = 0u;
        bool hasAnyMat = false;
        std::uint64_t totalSourceTris = 0u;
        double totalSurfaceArea = 0.0;

        for (const auto& f : faces)
        {
            if (f.isFlexiOrParticleOrLight)
            {
                continue;
            }
            if (f.isAlphaHidden)
            {
                ++result.strippedHiddenFaces;
                continue;
            }
            if (f.vertices.empty() || f.indices.size() < 3u)
            {
                continue;
            }
            if (f.materialIndex >= kProxyMaxMaterialsPerAvatar)
            {
                continue;
            }

            PreparedFace pf{};
            pf.src = &f;
            pf.srcTris = static_cast<std::uint32_t>(f.indices.size() / 3u);
            totalSourceTris += pf.srcTris;
            {
                // Fynd 13: Estimate metric surface area in bind/local space for area-weighted LOD budgets.
                double areaSum = 0.0;
                const std::size_t vCnt = f.vertices.size();
                const std::size_t idxCnt = (f.indices.size() / 3u) * 3u;
                for (std::size_t ti = 0u; ti < idxCnt; ti += 3u)
                {
                    const std::uint32_t i0 = f.indices[ti + 0u];
                    const std::uint32_t i1 = f.indices[ti + 1u];
                    const std::uint32_t i2 = f.indices[ti + 2u];
                    if (i0 >= vCnt || i1 >= vCnt || i2 >= vCnt) continue;
                    float p0[3]{}, p1[3]{}, p2[3]{};
                    transformPoint3x4(f.bindShapeMatrix, f.vertices[i0].pos, p0);
                    transformPoint3x4(f.bindShapeMatrix, f.vertices[i1].pos, p1);
                    transformPoint3x4(f.bindShapeMatrix, f.vertices[i2].pos, p2);
                    const double e1x = static_cast<double>(p1[0]) - static_cast<double>(p0[0]);
                    const double e1y = static_cast<double>(p1[1]) - static_cast<double>(p0[1]);
                    const double e1z = static_cast<double>(p1[2]) - static_cast<double>(p0[2]);
                    const double e2x = static_cast<double>(p2[0]) - static_cast<double>(p0[0]);
                    const double e2y = static_cast<double>(p2[1]) - static_cast<double>(p0[1]);
                    const double e2z = static_cast<double>(p2[2]) - static_cast<double>(p0[2]);
                    const double cx = e1y * e2z - e1z * e2y;
                    const double cy = e1z * e2x - e1x * e2z;
                    const double cz = e1x * e2y - e1y * e2x;
                    const double cSq = cx * cx + cy * cy + cz * cz;
                    if (std::isfinite(cSq) && cSq > 0.0)
                    {
                        areaSum += 0.5 * std::sqrt(cSq);
                    }
                }
                pf.surfaceArea = std::max(areaSum, 1e-6);
                totalSurfaceArea += pf.surfaceArea;
            }
            if (!hasAnyMat || f.materialIndex > maxMatIdx)
            {
                maxMatIdx = f.materialIndex;
                hasAnyMat = true;
            }
            if (f.isRigidAttachment)
            {
                ++result.rigidAttachmentFaces;
                pf.rigidGlobalJoint = paletteBuilder.internEntry(
                    f.rigidAttachJointIdx, f.bindShapeMatrix, true);
            }
            else
            {
                pf.globalJointRemap.resize(f.localJointMap.size(), 0u);
                for (std::size_t j = 0u; j < f.localJointMap.size(); ++j)
                {
                    pf.globalJointRemap[j] = paletteBuilder.internEntry(
                        f.localJointMap[j].canonicalJointIdx,
                        f.localJointMap[j].invBind,
                        false);
                }
                if (pf.globalJointRemap.empty())
                {
                    pf.globalJointRemap.push_back(
                        paletteBuilder.internEntry(0u, Mat3x4::identity(), false));
                }
            }
            activeFaces.push_back(std::move(pf));
        }

        result.sourceTriangles = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(totalSourceTris, 0xFFFFFFFFull));
        result.materialCount = hasAnyMat ? static_cast<std::uint16_t>(maxMatIdx + 1u) : 0u;
        result.materialFaceIds.assign(result.materialCount, 0u);
        for (const auto& pf : activeFaces)
        {
            if (pf.src && pf.src->materialIndex < result.materialCount)
            {
                result.materialFaceIds[pf.src->materialIndex] = pf.src->sourceFaceId;
            }
        }
        result.bonePalette = paletteBuilder.entries();
        if (activeFaces.empty())
        {
            return result;
        }

        // Paket G: Build per-face metric skinning matrices and a compact outer-clothing spatial hash
        // when at least two distinct attachment owners are present (e.g. body + tight clothing).
        bool hasMultipleOwners = false;
        const std::uint32_t firstOwnerId = activeFaces[0].src->ownerAttachmentId;
        for (const auto& pf : activeFaces)
        {
            if (pf.src->ownerAttachmentId != firstOwnerId)
            {
                hasMultipleOwners = true;
                break;
            }
        }

        ProxyOuterSurfaceSpatialHash outerHash;
        if (hasMultipleOwners)
        {
            const Mat3x4 ident = Mat3x4::identity();
            auto getJointWorld = [&](std::uint16_t cj) noexcept -> const Mat3x4& {
                return (!canonicalJointWorlds.empty() && cj < canonicalJointWorlds.size())
                    ? canonicalJointWorlds[cj]
                    : ident;
            };
            for (auto& pf : activeFaces)
            {
                const ProxySourceFace& f = *pf.src;
                if (f.isRigidAttachment)
                {
                    pf.skinMats.push_back(mulMat3x4(getJointWorld(f.rigidAttachJointIdx), f.bindShapeMatrix));
                }
                else if (!f.localJointMap.empty())
                {
                    pf.skinMats.resize(f.localJointMap.size());
                    for (std::size_t j = 0u; j < f.localJointMap.size(); ++j)
                    {
                        pf.skinMats[j] = mulMat3x4(
                            getJointWorld(f.localJointMap[j].canonicalJointIdx),
                            f.localJointMap[j].invBind);
                    }
                }
                else
                {
                    pf.skinMats.push_back(ident);
                }
            }

            std::unordered_map<std::uint64_t, std::uint8_t> dedupSeen;
            dedupSeen.reserve(16384u);
            auto tryAddOuterSample = [&](
                const float p[3],
                const float n[3],
                std::uint32_t ownerId,
                ProxyDrawBucket bucket) {
                if (outerHash.samples.size() >= ProxyOuterSurfaceSpatialHash::kMaxSamples)
                {
                    return;
                }
                if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2]))
                {
                    return;
                }
                const float nSq = n[0] * n[0] + n[1] * n[1] + n[2] * n[2];
                if (!std::isfinite(nSq) || nSq < 1e-8f)
                {
                    return;
                }
                const std::uint64_t cellKey = packProxySpatialCellKey(
                    proxySpatialCellCoord(p[0], ProxyOuterSurfaceSpatialHash::kInvDedupCellSize),
                    proxySpatialCellCoord(p[1], ProxyOuterSurfaceSpatialHash::kInvDedupCellSize),
                    proxySpatialCellCoord(p[2], ProxyOuterSurfaceSpatialHash::kInvDedupCellSize));
                const std::uint64_t ownerMix =
                    (static_cast<std::uint64_t>(ownerId) * 0x9E3779B97F4A7C15ULL) ^
                    (static_cast<std::uint64_t>(bucket) << 61u);
                const std::uint64_t dedupKey = cellKey ^ ownerMix;
                if (!dedupSeen.emplace(dedupKey, static_cast<std::uint8_t>(1u)).second)
                {
                    return;
                }
                const float invN = 1.0f / std::sqrt(nSq);
                ProxyOuterSurfaceSample s{};
                s.pos[0] = p[0];
                s.pos[1] = p[1];
                s.pos[2] = p[2];
                s.norm[0] = n[0] * invN;
                s.norm[1] = n[1] * invN;
                s.norm[2] = n[2] * invN;
                s.ownerAttachmentId = ownerId;
                s.bucket = static_cast<std::uint8_t>(bucket);
                outerHash.samples.push_back(s);
            };

            std::vector<std::array<float, 3>> facePosePos;
            std::vector<std::array<float, 3>> facePoseNorm;
            constexpr float kLongEdgeSq = 0.025f * 0.025f;
            for (int outerPass = 0; outerPass < 2 && outerHash.samples.size() < ProxyOuterSurfaceSpatialHash::kMaxSamples; ++outerPass)
            {
                for (const auto& pf : activeFaces)
                {
                    if (outerHash.samples.size() >= ProxyOuterSurfaceSpatialHash::kMaxSamples)
                    {
                        break;
                    }
                    const ProxySourceFace& f = *pf.src;
                    if (f.isBodySkin)
                    {
                        continue; // Skin never acts as an outer clothing layer pushing clothes inward
                    }
                    const bool isOpaqueOuter = (f.bucket == ProxyDrawBucket::Opaque);
                    if ((outerPass == 0) != isOpaqueOuter)
                    {
                        continue; // Sample opaque clothing (catsuits, dresses, jeans) before hair/fur/lace
                    }
                    const std::size_t vCnt = f.vertices.size();
                    facePosePos.resize(vCnt);
                    facePoseNorm.resize(vCnt);
                    for (std::size_t vi = 0u; vi < vCnt; ++vi)
                    {
                        float bp[3]{}, bn[3]{}, scale = 0.0f;
                        evalProxyFaceVertexMetricPose(
                            f, pf.skinMats, f.vertices[vi],
                            bp, bn, facePosePos[vi].data(), facePoseNorm[vi].data(), scale);
                        tryAddOuterSample(
                            facePosePos[vi].data(), facePoseNorm[vi].data(),
                            f.ownerAttachmentId, f.bucket);
                    }
                    const std::size_t idxCnt = (f.indices.size() / 3u) * 3u;
                    for (std::size_t ti = 0u; ti < idxCnt; ti += 3u)
                    {
                        if (outerHash.samples.size() >= ProxyOuterSurfaceSpatialHash::kMaxSamples)
                        {
                            break;
                        }
                        const std::uint32_t i0 = f.indices[ti + 0u];
                        const std::uint32_t i1 = f.indices[ti + 1u];
                        const std::uint32_t i2 = f.indices[ti + 2u];
                        if (i0 >= vCnt || i1 >= vCnt || i2 >= vCnt)
                        {
                            continue;
                        }
                        const auto& p0 = facePosePos[i0];
                        const auto& p1 = facePosePos[i1];
                        const auto& p2 = facePosePos[i2];
                        const auto& n0 = facePoseNorm[i0];
                        const auto& n1 = facePoseNorm[i1];
                        const auto& n2 = facePoseNorm[i2];
                        const float cp[3] = {
                            (p0[0] + p1[0] + p2[0]) * (1.0f / 3.0f),
                            (p0[1] + p1[1] + p2[1]) * (1.0f / 3.0f),
                            (p0[2] + p1[2] + p2[2]) * (1.0f / 3.0f)};
                        const float cn[3] = {n0[0] + n1[0] + n2[0], n0[1] + n1[1] + n2[1], n0[2] + n1[2] + n2[2]};
                        tryAddOuterSample(cp, cn, f.ownerAttachmentId, f.bucket);

                        auto maybeAddEdgeMid = [&](
                            const std::array<float, 3>& pa, const std::array<float, 3>& pb,
                            const std::array<float, 3>& na, const std::array<float, 3>& nb) {
                            const float ex = pb[0] - pa[0];
                            const float ey = pb[1] - pa[1];
                            const float ez = pb[2] - pa[2];
                            if ((ex * ex + ey * ey + ez * ez) > kLongEdgeSq)
                            {
                                const float mp[3] = {0.5f * (pa[0] + pb[0]), 0.5f * (pa[1] + pb[1]), 0.5f * (pa[2] + pb[2])};
                                const float mn[3] = {na[0] + nb[0], na[1] + nb[1], na[2] + nb[2]};
                                tryAddOuterSample(mp, mn, f.ownerAttachmentId, f.bucket);
                            }
                        };
                        maybeAddEdgeMid(p0, p1, n0, n1);
                        maybeAddEdgeMid(p1, p2, n1, n2);
                        maybeAddEdgeMid(p2, p0, n2, n0);
                    }
                }
            }
            outerHash.finalize();
        }

        // Build each of the 3 LOD tiers
        for (std::uint32_t tier = 0u; tier < kProxyLodTierCount; ++tier)
        {
            BuiltProxyLodLevel& lod = result.lods[tier];
            const double tierRatio = (totalSourceTris > kProxyTierTargetTris[tier])
                ? (static_cast<double>(kProxyTierTargetTris[tier]) / static_cast<double>(totalSourceTris))
                : 1.0;

            std::array<std::vector<std::uint32_t>, 3> bucketIndices;
            ProxySkinChunk curChunk{};
            std::unordered_map<std::uint32_t, std::uint8_t> curChunkJointToLocal;

            auto flushChunkIfNonEmpty = [&]() {
                if (curChunk.vertexCount > 0u)
                {
                    lod.skinChunks.push_back(std::move(curChunk));
                    curChunk = ProxySkinChunk{};
                    curChunk.firstVertex = static_cast<std::uint32_t>(lod.vertices.size());
                    curChunkJointToLocal.clear();
                }
            };

            std::vector<ProxySourceVertex> simpVerts;
            std::vector<std::uint32_t> simpIdx;
            std::vector<std::uint8_t> vertDeepOpaqueCovered;
            const std::size_t estTierVerts = std::min<std::size_t>(
                static_cast<std::size_t>(kProxyTierTargetTris[tier]) * 2u, 65536u);
            lod.vertices.reserve(estTierVerts);

            for (const auto& pf : activeFaces)
            {
                const ProxySourceFace& f = *pf.src;
                // Keep hair/fine alpha highest, give outer clothing 1.25x share on Medium/Low,
                // and let covered body skin use a leaner 0.75x share on Medium/Low.
                double semMult = 1.0;
                if (f.isHairOrFineAlpha)
                {
                    semMult = 1.5;
                }
                else if (tier >= 1u)
                {
                    semMult = f.isBodySkin ? 0.75 : 1.25;
                }
                else if (f.isBodySkin)
                {
                    semMult = 0.70;
                }
                std::uint32_t targetTris = pf.srcTris;
                if (totalSourceTris > kProxyTierTargetTris[tier] && totalSourceTris > 0u)
                {
                    // Fynd 13: Blend 50% source triangle share + 50% metric surface-area share
                    // so large silhouettes (coats, dresses, hair, heads) keep fidelity while tiny
                    // over-tessellated trinkets decimate aggressively.
                    const double triShare =
                        static_cast<double>(pf.srcTris) / static_cast<double>(totalSourceTris);
                    const double areaShare = (totalSurfaceArea > 1e-6)
                        ? (pf.surfaceArea / totalSurfaceArea)
                        : triShare;
                    const double blendedShare = 0.5 * triShare + 0.5 * areaShare;
                    const double rawTarget =
                        static_cast<double>(kProxyTierTargetTris[tier]) * blendedShare * semMult;
                    targetTris = std::clamp<std::uint32_t>(
                        static_cast<std::uint32_t>(std::ceil(rawTarget)),
                        4u,
                        std::max<std::uint32_t>(4u, pf.srcTris));
                }
                else
                {
                    const double effRatio = std::min(1.0, tierRatio * semMult);
                    targetTris = std::max<std::uint32_t>(
                        4u,
                        static_cast<std::uint32_t>(std::ceil(static_cast<double>(pf.srcTris) * effRatio)));
                }
                simplifyFaceForProxyTier(
                    f.vertices,
                    f.indices,
                    targetTris * 3u,
                    f.isHairOrFineAlpha,
                    tier,
                    simpVerts,
                    simpIdx);
                if (simpVerts.empty() || simpIdx.size() < 3u)
                {
                    continue;
                }

                // Collect unique global joints needed by this face
                std::vector<std::uint32_t> faceNeededGlobalJoints;
                if (f.isRigidAttachment)
                {
                    faceNeededGlobalJoints.push_back(pf.rigidGlobalJoint);
                }
                else
                {
                    for (const auto& sv : simpVerts)
                    {
                        for (int k = 0; k < 4; ++k)
                        {
                            if (sv.weights[k] > 0.0f)
                            {
                                const std::uint16_t lj = sv.localJoints[k];
                                const std::uint32_t gj = (lj < pf.globalJointRemap.size())
                                    ? pf.globalJointRemap[lj]
                                    : pf.globalJointRemap[0];
                                if (curChunkJointToLocal.find(gj) == curChunkJointToLocal.end() &&
                                    std::find(faceNeededGlobalJoints.begin(), faceNeededGlobalJoints.end(), gj) ==
                                        faceNeededGlobalJoints.end())
                                {
                                    faceNeededGlobalJoints.push_back(gj);
                                }
                            }
                        }
                    }
                }

                // Start a new <=256-bone skinning chunk if adding this face would exceed 256 local joints
                if (curChunk.paletteIndices.size() + faceNeededGlobalJoints.size() > kProxyMaxJointsPerSkinChunk)
                {
                    flushChunkIfNonEmpty();
                }

                auto mapGlobalToLocal = [&](std::uint32_t gj) -> std::uint8_t {
                    auto it = curChunkJointToLocal.find(gj);
                    if (it != curChunkJointToLocal.end())
                    {
                        return it->second;
                    }
                    if (curChunk.paletteIndices.size() >= kProxyMaxJointsPerSkinChunk)
                    {
                        return 0u;
                    }
                    const std::uint8_t localIdx = static_cast<std::uint8_t>(curChunk.paletteIndices.size());
                    curChunk.paletteIndices.push_back(gj);
                    curChunkJointToLocal.emplace(gj, localIdx);
                    return localIdx;
                };

                const std::uint32_t baseVert = static_cast<std::uint32_t>(lod.vertices.size());
                const std::uint32_t matColorPacked = packProxyMatOffsetColor(f.materialIndex);

                const bool checkInnerInset =
                    !outerHash.empty() &&
                    (f.isBodySkin || f.bucket != ProxyDrawBucket::AlphaBlend);
                const bool cullDeeplyOccludedBodyTris =
                    checkInnerInset && f.isBodySkin && (tier >= 1u);
                if (cullDeeplyOccludedBodyTris)
                {
                    vertDeepOpaqueCovered.assign(simpVerts.size(), 0u);
                }

                for (std::size_t svi = 0u; svi < simpVerts.size(); ++svi)
                {
                    const auto& sv = simpVerts[svi];
                    firedodo_d3d12_compact_rigged_vb::GpuRiggedBindVertex40 gv{};
                    if (f.isRigidAttachment)
                    {
                        // Rigid attachment: bindShapeMatrix is stored in invBind of rigidGlobalJoint,
                        // so vertex stays in attachment-local space and skins with weight 1.0!
                        float localPos[3]{sv.pos[0], sv.pos[1], sv.pos[2]};
                        float localNorm[3]{sv.norm[0], sv.norm[1], sv.norm[2]};
                        if (checkInnerInset)
                        {
                            float bp[3]{}, bn[3]{}, posePos[3]{}, poseNorm[3]{}, metricScale = 0.0f;
                            evalProxyFaceVertexMetricPose(
                                f, pf.skinMats, sv, bp, bn, posePos, poseNorm, metricScale);
                            if (metricScale > 1e-4f)
                            {
                                bool deepOpaque = false;
                                const float insetM = outerHash.queryCoveredInsetMeters(
                                    posePos, poseNorm, f.ownerAttachmentId, f.isBodySkin, f.bucket, tier,
                                    cullDeeplyOccludedBodyTris ? &deepOpaque : nullptr);
                                if (cullDeeplyOccludedBodyTris && deepOpaque)
                                {
                                    vertDeepOpaqueCovered[svi] = 1u;
                                }
                                if (insetM > 0.0f)
                                {
                                    const float localShift = insetM / metricScale;
                                    localPos[0] -= bn[0] * localShift;
                                    localPos[1] -= bn[1] * localShift;
                                    localPos[2] -= bn[2] * localShift;
                                }
                            }
                        }
                        gv.pos[0] = localPos[0];
                        gv.pos[1] = localPos[1];
                        gv.pos[2] = localPos[2];
                        gv.normOctSnorm16x2 =
                            firedodo_d3d12_compact_rigged_vb::encodeOctNormalSnorm16x2(
                                localNorm[0], localNorm[1], localNorm[2]);
                        const std::uint8_t j0 = mapGlobalToLocal(pf.rigidGlobalJoint);
                        gv.jointsPacked = static_cast<std::uint32_t>(j0);
                        const float rw[4] = {1.0f, 0.0f, 0.0f, 0.0f};
                        firedodo_d3d12_compact_rigged_vb::encodeWeightsUnorm16x4(
                            rw, gv.weightsUnorm16Lo, gv.weightsUnorm16Hi);
                    }
                    else
                    {
                        // Rigged mesh: bake mBindShapeMatrix into bind pos + normal
                        float bakedPos[3]{};
                        float bakedNorm[3]{};
                        if (checkInnerInset)
                        {
                            float posePos[3]{}, poseNorm[3]{}, metricScale = 0.0f;
                            evalProxyFaceVertexMetricPose(
                                f, pf.skinMats, sv, bakedPos, bakedNorm, posePos, poseNorm, metricScale);
                            if (metricScale > 1e-4f)
                            {
                                bool deepOpaque = false;
                                const float insetM = outerHash.queryCoveredInsetMeters(
                                    posePos, poseNorm, f.ownerAttachmentId, f.isBodySkin, f.bucket, tier,
                                    cullDeeplyOccludedBodyTris ? &deepOpaque : nullptr);
                                if (cullDeeplyOccludedBodyTris && deepOpaque)
                                {
                                    vertDeepOpaqueCovered[svi] = 1u;
                                }
                                if (insetM > 0.0f)
                                {
                                    const float localShift = insetM / metricScale;
                                    bakedPos[0] -= bakedNorm[0] * localShift;
                                    bakedPos[1] -= bakedNorm[1] * localShift;
                                    bakedPos[2] -= bakedNorm[2] * localShift;
                                }
                            }
                        }
                        else
                        {
                            transformPoint3x4(f.bindShapeMatrix, sv.pos, bakedPos);
                            transformNormal3x4(f.bindShapeMatrix, sv.norm, bakedNorm);
                        }
                        gv.pos[0] = bakedPos[0];
                        gv.pos[1] = bakedPos[1];
                        gv.pos[2] = bakedPos[2];
                        gv.normOctSnorm16x2 =
                            firedodo_d3d12_compact_rigged_vb::encodeOctNormalSnorm16x2(
                                bakedNorm[0], bakedNorm[1], bakedNorm[2]);

                        std::uint32_t jp = 0u;
                        for (int k = 0; k < 4; ++k)
                        {
                            if (sv.weights[k] > 0.0f)
                            {
                                const std::uint16_t lj = sv.localJoints[k];
                                const std::uint32_t gj = (lj < pf.globalJointRemap.size())
                                    ? pf.globalJointRemap[lj]
                                    : pf.globalJointRemap[0];
                                const std::uint8_t cj = mapGlobalToLocal(gj);
                                jp |= (static_cast<std::uint32_t>(cj) << (k * 8));
                            }
                        }
                        gv.jointsPacked = jp;
                        firedodo_d3d12_compact_rigged_vb::encodeWeightsUnorm16x4(
                            sv.weights, gv.weightsUnorm16Lo, gv.weightsUnorm16Hi);
                    }
                    gv.colorPacked = matColorPacked;
                    gv.uv[0] = sv.uv[0];
                    gv.uv[1] = sv.uv[1];
                    lod.vertices.push_back(gv);
                    ++curChunk.vertexCount;
                }

                const std::size_t bIdx = std::min<std::size_t>(static_cast<std::size_t>(f.bucket), 2u);
                auto& dstIdx = bucketIndices[bIdx];
                const std::size_t triIdxCount = (simpIdx.size() / 3u) * 3u;
                for (std::size_t ti = 0u; ti < triIdxCount; ti += 3u)
                {
                    const std::uint32_t i0 = simpIdx[ti + 0u];
                    const std::uint32_t i1 = simpIdx[ti + 1u];
                    const std::uint32_t i2 = simpIdx[ti + 2u];
                    if (cullDeeplyOccludedBodyTris &&
                        i0 < vertDeepOpaqueCovered.size() &&
                        i1 < vertDeepOpaqueCovered.size() &&
                        i2 < vertDeepOpaqueCovered.size() &&
                        vertDeepOpaqueCovered[i0] != 0u &&
                        vertDeepOpaqueCovered[i1] != 0u &&
                        vertDeepOpaqueCovered[i2] != 0u)
                    {
                        continue;
                    }
                    dstIdx.push_back(baseVert + i0);
                    dstIdx.push_back(baseVert + i1);
                    dstIdx.push_back(baseVert + i2);
                }
            }

            flushChunkIfNonEmpty();

            // Concatenate the 3 draw buckets into one contiguous index buffer
            lod.indices.reserve(
                bucketIndices[0].size() + bucketIndices[1].size() + bucketIndices[2].size());
            for (std::size_t b = 0u; b < 3u; ++b)
            {
                lod.bucketSpans[b].firstIndex = static_cast<std::uint32_t>(lod.indices.size());
                lod.bucketSpans[b].indexCount = static_cast<std::uint32_t>(bucketIndices[b].size());
                lod.indices.insert(lod.indices.end(), bucketIndices[b].begin(), bucketIndices[b].end());
            }
        }

        return result;
    }

    // -------------------------------------------------------------------------
    // Compact Validated Binary Disk-Cache Serializer (keyed by geomHash)
    // -------------------------------------------------------------------------
    struct ProxyBlobHeader
    {
        std::uint32_t magic = kProxyBlobMagic;
        std::uint32_t version = kProxyBlobVersion;
        std::uint64_t geomHash = 0u;
        std::uint64_t payloadChecksum = 0u;
        std::uint32_t materialCount = 0u;
        std::uint32_t sourceTriangles = 0u;
        std::uint32_t strippedHiddenFaces = 0u;
        std::uint32_t rigidAttachmentFaces = 0u;
        std::uint32_t bonePaletteCount = 0u;
        std::uint32_t reserved = 0u;
    };

    inline bool serializeProxyBlob(
        const BuiltAvatarProxy& proxy,
        std::vector<std::uint8_t>& outBytes)
    {
        outBytes.clear();
        auto appendRaw = [&](const void* src, std::size_t n) {
            if (n == 0u) return;
            const std::size_t off = outBytes.size();
            outBytes.resize(off + n);
            std::memcpy(outBytes.data() + off, src, n);
        };
        auto appendU32 = [&](std::uint32_t v) { appendRaw(&v, sizeof(v)); };

        ProxyBlobHeader hdr{};
        hdr.geomHash = proxy.geomHash;
        hdr.materialCount = proxy.materialCount;
        hdr.sourceTriangles = proxy.sourceTriangles;
        hdr.strippedHiddenFaces = proxy.strippedHiddenFaces;
        hdr.rigidAttachmentFaces = proxy.rigidAttachmentFaces;
        hdr.bonePaletteCount = static_cast<std::uint32_t>(proxy.bonePalette.size());
        appendRaw(&hdr, sizeof(hdr));

        if (!proxy.materialFaceIds.empty())
        {
            appendRaw(
                proxy.materialFaceIds.data(),
                proxy.materialFaceIds.size() * sizeof(std::uint64_t));
        }
        if (!proxy.bonePalette.empty())
        {
            appendRaw(
                proxy.bonePalette.data(),
                proxy.bonePalette.size() * sizeof(ProxyBonePaletteEntry));
        }
        for (std::uint32_t tier = 0u; tier < kProxyLodTierCount; ++tier)
        {
            const auto& lod = proxy.lods[tier];
            appendU32(static_cast<std::uint32_t>(lod.vertices.size()));
            appendU32(static_cast<std::uint32_t>(lod.indices.size()));
            appendU32(static_cast<std::uint32_t>(lod.skinChunks.size()));
            for (std::size_t b = 0u; b < 3u; ++b)
            {
                appendU32(lod.bucketSpans[b].firstIndex);
                appendU32(lod.bucketSpans[b].indexCount);
            }
            if (!lod.vertices.empty())
            {
                appendRaw(
                    lod.vertices.data(),
                    lod.vertices.size() * sizeof(firedodo_d3d12_compact_rigged_vb::GpuRiggedBindVertex40));
            }
            if (!lod.indices.empty())
            {
                appendRaw(lod.indices.data(), lod.indices.size() * sizeof(std::uint32_t));
            }
            for (const auto& ch : lod.skinChunks)
            {
                appendU32(ch.firstVertex);
                appendU32(ch.vertexCount);
                appendU32(static_cast<std::uint32_t>(ch.paletteIndices.size()));
                if (!ch.paletteIndices.empty())
                {
                    appendRaw(ch.paletteIndices.data(), ch.paletteIndices.size() * sizeof(std::uint32_t));
                }
            }
        }

        // Compute FNV-1a checksum over payload after header
        Fnv1a64 cs{};
        if (outBytes.size() > sizeof(ProxyBlobHeader))
        {
            cs.mixBytes(outBytes.data() + sizeof(ProxyBlobHeader), outBytes.size() - sizeof(ProxyBlobHeader));
        }
        hdr.payloadChecksum = cs.finish();
        std::memcpy(outBytes.data(), &hdr, sizeof(hdr));
        return true;
    }

    inline bool deserializeProxyBlob(
        const std::uint8_t* data,
        std::size_t size,
        std::uint64_t expectedGeomHash,
        BuiltAvatarProxy& outProxy)
    {
        outProxy = BuiltAvatarProxy{};
        if (!data || size < sizeof(ProxyBlobHeader))
        {
            return false;
        }
        ProxyBlobHeader hdr{};
        std::memcpy(&hdr, data, sizeof(hdr));
        if (hdr.magic != kProxyBlobMagic ||
            hdr.version != kProxyBlobVersion ||
            hdr.geomHash != expectedGeomHash ||
            hdr.materialCount > kProxyMaxMaterialsPerAvatar ||
            hdr.bonePaletteCount > 16384u)
        {
            return false;
        }
        Fnv1a64 cs{};
        if (size > sizeof(ProxyBlobHeader))
        {
            cs.mixBytes(data + sizeof(ProxyBlobHeader), size - sizeof(ProxyBlobHeader));
        }
        if (cs.finish() != hdr.payloadChecksum)
        {
            return false;
        }

        std::size_t pos = sizeof(ProxyBlobHeader);
        auto readRaw = [&](void* dst, std::size_t n) -> bool {
            if (n > size - pos) return false;
            if (n > 0u) std::memcpy(dst, data + pos, n);
            pos += n;
            return true;
        };
        auto readU32 = [&](std::uint32_t& v) -> bool { return readRaw(&v, sizeof(v)); };

        outProxy.geomHash = hdr.geomHash;
        outProxy.materialCount = static_cast<std::uint16_t>(hdr.materialCount);
        outProxy.sourceTriangles = hdr.sourceTriangles;
        outProxy.strippedHiddenFaces = hdr.strippedHiddenFaces;
        outProxy.rigidAttachmentFaces = hdr.rigidAttachmentFaces;
        outProxy.materialFaceIds.resize(outProxy.materialCount);
        if (!readRaw(outProxy.materialFaceIds.data(), outProxy.materialFaceIds.size() * sizeof(std::uint64_t)))
        {
            return false;
        }
        outProxy.bonePalette.resize(hdr.bonePaletteCount);
        if (!readRaw(outProxy.bonePalette.data(), outProxy.bonePalette.size() * sizeof(ProxyBonePaletteEntry)))
        {
            return false;
        }

        for (std::uint32_t tier = 0u; tier < kProxyLodTierCount; ++tier)
        {
            auto& lod = outProxy.lods[tier];
            std::uint32_t vCnt = 0u, iCnt = 0u, cCnt = 0u;
            if (!readU32(vCnt) || !readU32(iCnt) || !readU32(cCnt)) return false;
            if (vCnt > 2000000u || iCnt > 6000000u || cCnt > 128u) return false;
            for (std::size_t b = 0u; b < 3u; ++b)
            {
                if (!readU32(lod.bucketSpans[b].firstIndex) || !readU32(lod.bucketSpans[b].indexCount))
                {
                    return false;
                }
                if (static_cast<std::uint64_t>(lod.bucketSpans[b].firstIndex) +
                        static_cast<std::uint64_t>(lod.bucketSpans[b].indexCount) > iCnt)
                {
                    return false;
                }
            }
            lod.vertices.resize(vCnt);
            lod.indices.resize(iCnt);
            if (!readRaw(lod.vertices.data(), lod.vertices.size() * sizeof(firedodo_d3d12_compact_rigged_vb::GpuRiggedBindVertex40)) ||
                !readRaw(lod.indices.data(), lod.indices.size() * sizeof(std::uint32_t)))
            {
                return false;
            }
            for (const auto& v : lod.vertices)
            {
                if (outProxy.materialCount == 0u || unpackProxyMatOffsetColor(v.colorPacked) >= outProxy.materialCount)
                {
                    return false;
                }
            }
            for (std::uint32_t idx : lod.indices)
            {
                if (idx >= vCnt)
                {
                    return false;
                }
            }
            lod.skinChunks.resize(cCnt);
            for (std::uint32_t ci = 0u; ci < cCnt; ++ci)
            {
                auto& ch = lod.skinChunks[ci];
                std::uint32_t palCnt = 0u;
                if (!readU32(ch.firstVertex) || !readU32(ch.vertexCount) || !readU32(palCnt)) return false;
                if (palCnt > kProxyMaxJointsPerSkinChunk ||
                    static_cast<std::uint64_t>(ch.firstVertex) + static_cast<std::uint64_t>(ch.vertexCount) > vCnt)
                {
                    return false;
                }
                ch.paletteIndices.resize(palCnt);
                if (!readRaw(ch.paletteIndices.data(), ch.paletteIndices.size() * sizeof(std::uint32_t)))
                {
                    return false;
                }
                for (std::uint32_t gj : ch.paletteIndices)
                {
                    if (gj >= outProxy.bonePalette.size()) return false;
                }
            }
        }
        return (pos == size);
    }

    struct AvatarProxyTelemetry
    {
        std::atomic<std::uint32_t> proxiesReadyCount{0u};
        std::atomic<std::uint32_t> proxiesBuildingCount{0u};
        std::atomic<std::uint32_t> proxyDrawsLastFrame{0u};
        std::atomic<std::uint32_t> proxyVertsLastFrame{0u};
        std::atomic<std::uint32_t> proxyTrisLastFrame{0u};
        std::atomic<std::uint64_t> proxyBuildsCompletedTotal{0u};
        std::atomic<std::uint64_t> proxyDiskCacheHitsTotal{0u};
        std::atomic<std::uint64_t> proxyMatOnlyUpdatesTotal{0u};
        std::atomic<std::uint64_t> proxyGeomRebuildsTotal{0u};
        std::atomic<std::uint64_t> proxyArenaBytesResident{0u};
    };

    inline AvatarProxyTelemetry& avatarProxyTelemetry() noexcept
    {
        static AvatarProxyTelemetry sTel{};
        return sTel;
    }
} // namespace firedodo_d3d12_avatar_proxy
