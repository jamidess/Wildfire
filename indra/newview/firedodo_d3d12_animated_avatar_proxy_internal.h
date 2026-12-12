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
    inline constexpr std::uint32_t kProxyBlobVersion               = 2u;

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
        11000u,
        5200u,
        2200u,
    };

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
        std::uint16_t materialIndex = 0u;      // index into avatar's material table (0..kProxyMaxMaterialsPerAvatar-1)
        ProxyDrawBucket bucket = ProxyDrawBucket::Opaque;
        bool          isHairOrFineAlpha = false;
        bool          isAlphaHidden = false;   // hidden by BOM/HUD alpha cut -> stripped completely!
        bool          isFlexiOrParticleOrLight = false; // excluded from proxy mesh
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
        Fnv1a64 h{};
        h.mixU32(kProxyBlobVersion);
        for (const auto& f : faces)
        {
            if (f.isAlphaHidden || f.isFlexiOrParticleOrLight || f.vertices.empty() || f.indices.size() < 3u)
            {
                continue;
            }
            h.mixU64(f.sourceFaceId);
            h.mixU32(static_cast<std::uint32_t>(f.materialIndex));
            h.mixU32(static_cast<std::uint32_t>(f.bucket));
            h.mixU32(f.isHairOrFineAlpha ? 1u : 0u);
            h.mixU32(f.isRigidAttachment ? 1u : 0u);
            h.mixU32(static_cast<std::uint32_t>(f.rigidAttachJointIdx));
            h.mixU32(static_cast<std::uint32_t>(f.vertices.size()));
            h.mixU32(static_cast<std::uint32_t>(f.indices.size()));
            // Quantize at 1 cm (100.0f) so sub-millimeter animation/floating-point drift on
            // rigid attachment transforms or classic morph breathing never triggers false rebuilds.
            for (float v : f.bindShapeMatrix.m) h.mixQuantizedFloat(v, 100.0f);
            for (const auto& jm : f.localJointMap)
            {
                h.mixU32(jm.canonicalJointIdx);
                for (float v : jm.invBind.m) h.mixQuantizedFloat(v, 100.0f);
            }
            // Sample first/mid/last vertex positions (1 cm quantization)
            const std::size_t n = f.vertices.size();
            const std::size_t sampleIdx[3] = {0u, n / 2u, n - 1u};
            for (std::size_t si : sampleIdx)
            {
                h.mixQuantizedFloat(f.vertices[si].pos[0], 100.0f);
                h.mixQuantizedFloat(f.vertices[si].pos[1], 100.0f);
                h.mixQuantizedFloat(f.vertices[si].pos[2], 100.0f);
            }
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
            // SL clothing/hair meshes split nearly every panel along UV borders; locking borders
            // on Medium/Low tiers prevents meaningful reduction (34k+ tris/proxy). Only lock on High.
            const unsigned int simpOpts = (tier == 0u && isHairOrFineAlpha) ? meshopt_SimplifyLockBorder : 0u;
            const float targetError = isHairOrFineAlpha
                ? ((tier == 0u) ? 0.05f : 0.10f)
                : ((tier == 0u) ? 0.08f : 0.16f);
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
            // Controlled sloppy fallback when non-manifold UV seams stall topology-preserving simplify
            const bool needSloppy =
                (!isHairOrFineAlpha && simplifiedCount > (clampedTarget * 3u) / 2u) ||
                (isHairOrFineAlpha && tier >= 1u && simplifiedCount > clampedTarget * 2u);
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

    // Main worker-thread builder: produces all 3 LOD tiers, deduplicated (joint, invBind) palette,
    // mBindShapeMatrix-baked vertices, 1-bone rigid attachments, >256-bone skin chunks, and
    // 1-3 bucketed index spans (Opaque, AlphaMaskOrHashedHair, AlphaBlend).
    inline BuiltAvatarProxy buildMergedAnimatedAvatarProxy(
        const std::vector<ProxySourceFace>& faces)
    {
        BuiltAvatarProxy result{};
        result.geomHash = computeProxyGeometryHash(faces);

        ProxyBonePaletteBuilder paletteBuilder;
        struct PreparedFace
        {
            const ProxySourceFace* src = nullptr;
            std::vector<std::uint32_t> globalJointRemap; // localJoint -> globalPaletteIdx
            std::uint32_t rigidGlobalJoint = 0u;
            std::uint32_t srcTris = 0u;
        };

        std::vector<PreparedFace> activeFaces;
        activeFaces.reserve(faces.size());
        std::uint16_t maxMatIdx = 0u;
        bool hasAnyMat = false;
        std::uint64_t totalSourceTris = 0u;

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

            for (const auto& pf : activeFaces)
            {
                const ProxySourceFace& f = *pf.src;
                // Keep hair/fine alpha slightly higher detail than opaque slabs
                const double effRatio = f.isHairOrFineAlpha
                    ? std::min(1.0, tierRatio * 1.5)
                    : tierRatio;
                const std::uint32_t targetTris = std::max<std::uint32_t>(
                    4u,
                    static_cast<std::uint32_t>(std::ceil(static_cast<double>(pf.srcTris) * effRatio)));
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
                lod.vertices.reserve(lod.vertices.size() + simpVerts.size());

                for (const auto& sv : simpVerts)
                {
                    firedodo_d3d12_compact_rigged_vb::GpuRiggedBindVertex40 gv{};
                    if (f.isRigidAttachment)
                    {
                        // Rigid attachment: bindShapeMatrix is stored in invBind of rigidGlobalJoint,
                        // so vertex stays in attachment-local space and skins with weight 1.0!
                        gv.pos[0] = sv.pos[0];
                        gv.pos[1] = sv.pos[1];
                        gv.pos[2] = sv.pos[2];
                        gv.normOctSnorm16x2 =
                            firedodo_d3d12_compact_rigged_vb::encodeOctNormalSnorm16x2(
                                sv.norm[0], sv.norm[1], sv.norm[2]);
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
                        transformPoint3x4(f.bindShapeMatrix, sv.pos, bakedPos);
                        transformNormal3x4(f.bindShapeMatrix, sv.norm, bakedNorm);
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
                dstIdx.reserve(dstIdx.size() + simpIdx.size());
                for (std::uint32_t li : simpIdx)
                {
                    dstIdx.push_back(baseVert + li);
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
