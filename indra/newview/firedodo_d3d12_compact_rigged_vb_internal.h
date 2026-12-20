// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// Round 54 (Gap G15): Compact 40-byte GPU Rigged Bind Vertex Format.
// Shrinks the persistent GPU rigged bind vertex arena & delta uploads from 64 B -> 40 B/vertex
// (-37.5% VRAM & PCIe/GPU read bandwidth) while keeping:
//   - Position: exact FP32 (12 B)
//   - Color: exact RGBA8 (4 B)
//   - Normal: octahedral SNORM16x2 (4 B, < 0.0001 rad angular error; axis normals bit-exact)
//   - Joint indices: exact 4x uint8 (4 B)
//   - UV: exact FP32 (8 B, zero tiled/UDIM precision drift on SL meshes)
//   - Weights: 4x UNORM16 (8 B, 1/65535 = 1.5e-5 precision; 1-bone and 50/50 bit-exact)
// Runtime kill-switch: FIREDODO_D3D12_COMPACT_RIGGED_VB=0 restores legacy 64 B GPU format.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace firedodo_d3d12_compact_rigged_vb
{
    struct GpuRiggedBindVertex40
    {
        float         pos[3]{0.0f, 0.0f, 0.0f};
        std::uint32_t colorPacked = 0xFFFFFFFFu;
        std::uint32_t normOctSnorm16x2 = 0u;
        std::uint32_t jointsPacked = 0u;
        float         uv[2]{0.0f, 0.0f};
        std::uint32_t weightsUnorm16Lo = 0x0000FFFFu;
        std::uint32_t weightsUnorm16Hi = 0u;
    };
    static_assert(sizeof(GpuRiggedBindVertex40) == 40u, "GpuRiggedBindVertex40 must be 40 bytes");
    static_assert(sizeof(GpuRiggedBindVertex40) % 4u == 0u, "GpuRiggedBindVertex40 must be 4-byte aligned for Raw SRV");
    static_assert(offsetof(GpuRiggedBindVertex40, pos) == 0u);
    static_assert(offsetof(GpuRiggedBindVertex40, colorPacked) == 12u);
    static_assert(offsetof(GpuRiggedBindVertex40, normOctSnorm16x2) == 16u);
    static_assert(offsetof(GpuRiggedBindVertex40, jointsPacked) == 20u);
    static_assert(offsetof(GpuRiggedBindVertex40, uv) == 24u);
    static_assert(offsetof(GpuRiggedBindVertex40, weightsUnorm16Lo) == 32u);
    static_assert(offsetof(GpuRiggedBindVertex40, weightsUnorm16Hi) == 36u);

    inline constexpr std::uint32_t kCompactRiggedBindStrideBytes = static_cast<std::uint32_t>(sizeof(GpuRiggedBindVertex40));
    inline constexpr std::uint32_t kLegacyRiggedBindStrideBytes = 64u;
    inline constexpr std::uint32_t kBytesSavedPerVertex = kLegacyRiggedBindStrideBytes - kCompactRiggedBindStrideBytes;
    inline constexpr std::uint32_t kSkinCsFlagCompactBind40B = 8u; // root const gFlags bit 3

    struct CompactRiggedVbTelemetry
    {
        std::atomic<std::uint64_t> vertsPackedTotal{0u};
        std::atomic<std::uint64_t> uploadBytesSavedTotal{0u};
        std::atomic<std::uint64_t> residentArenaSavedBytes{0u};
    };

    inline CompactRiggedVbTelemetry sCompactRiggedVbTelemetry{};

    inline bool parseEnvBoolDefaultTrue(const char* envName) noexcept
    {
#if defined(_MSC_VER)
        char* raw = nullptr;
        std::size_t len = 0u;
        bool on = true;
        if (_dupenv_s(&raw, &len, envName) == 0 && raw != nullptr)
        {
            on = !(raw[0] == '0' && raw[1] == '\0') &&
                 _stricmp(raw, "false") != 0 &&
                 _stricmp(raw, "off") != 0;
            std::free(raw);
        }
        return on;
#else
        const char* raw = std::getenv(envName);
        if (!raw || raw[0] == '\0') return true;
        return !(raw[0] == '0' && raw[1] == '\0');
#endif
    }

    inline bool compactRiggedBindVbEnabled() noexcept
    {
        static const bool sEnabled = parseEnvBoolDefaultTrue("FIREDODO_D3D12_COMPACT_RIGGED_VB");
        return sEnabled;
    }

    inline std::uint32_t activeRiggedBindStrideBytes() noexcept
    {
        return compactRiggedBindVbEnabled() ? kCompactRiggedBindStrideBytes : kLegacyRiggedBindStrideBytes;
    }

    // Encodes a 3D normal into octahedral SNORM16x2 (low 16 = x, high 16 = y).
    // Non-finite or zero normals safely map to +Z (0, 0, 1) -> packed 0x00000000.
    inline std::uint32_t encodeOctNormalSnorm16x2(float nx, float ny, float nz) noexcept
    {
        const float lenSq = nx * nx + ny * ny + nz * nz;
        if (!std::isfinite(lenSq) || lenSq <= 1e-12f)
        {
            return 0u; // decodes exactly to (0, 0, 1)
        }
        const float invLen = 1.0f / std::sqrt(lenSq);
        const float ux = nx * invLen;
        const float uy = ny * invLen;
        const float uz = nz * invLen;
        const float l1 = std::fabs(ux) + std::fabs(uy) + std::fabs(uz);
        const float invL1 = (l1 > 1e-12f) ? (1.0f / l1) : 1.0f;
        float ox = ux * invL1;
        float oy = uy * invL1;
        if (uz < 0.0f)
        {
            const float sx = (ox >= 0.0f) ? 1.0f : -1.0f;
            const float sy = (oy >= 0.0f) ? 1.0f : -1.0f;
            const float tx = (1.0f - std::fabs(oy)) * sx;
            const float ty = (1.0f - std::fabs(ox)) * sy;
            ox = tx;
            oy = ty;
        }
        const float sx = std::clamp(ox * 32767.0f, -32767.0f, 32767.0f);
        const float sy = std::clamp(oy * 32767.0f, -32767.0f, 32767.0f);
        const std::int16_t ix = static_cast<std::int16_t>(sx + ((sx >= 0.0f) ? 0.5f : -0.5f));
        const std::int16_t iy = static_cast<std::int16_t>(sy + ((sy >= 0.0f) ? 0.5f : -0.5f));
        return static_cast<std::uint32_t>(static_cast<std::uint16_t>(ix)) |
               (static_cast<std::uint32_t>(static_cast<std::uint16_t>(iy)) << 16u);
    }

    // Exact CPU reference mirror of HLSL decodeOctNormalSnorm16x2().
    inline void decodeOctNormalSnorm16x2(std::uint32_t packed, float outNorm[3]) noexcept
    {
        const std::int16_t ix = static_cast<std::int16_t>(packed & 0xFFFFu);
        const std::int16_t iy = static_cast<std::int16_t>(packed >> 16u);
        float ex = std::clamp(static_cast<float>(ix) * (1.0f / 32767.0f), -1.0f, 1.0f);
        float ey = std::clamp(static_cast<float>(iy) * (1.0f / 32767.0f), -1.0f, 1.0f);
        float ez = 1.0f - std::fabs(ex) - std::fabs(ey);
        if (ez < 0.0f)
        {
            const float sx = (ex >= 0.0f) ? 1.0f : -1.0f;
            const float sy = (ey >= 0.0f) ? 1.0f : -1.0f;
            const float tx = (1.0f - std::fabs(ey)) * sx;
            const float ty = (1.0f - std::fabs(ex)) * sy;
            ex = tx;
            ey = ty;
        }
        const float lenSq = ex * ex + ey * ey + ez * ez;
        if (lenSq > 1e-12f && std::isfinite(lenSq))
        {
            const float invLen = 1.0f / std::sqrt(lenSq);
            outNorm[0] = ex * invLen;
            outNorm[1] = ey * invLen;
            outNorm[2] = ez * invLen;
        }
        else
        {
            outNorm[0] = 0.0f;
            outNorm[1] = 0.0f;
            outNorm[2] = 1.0f;
        }
    }

    // Normalizes and quantizes 4 non-negative skinning weights to 4x UNORM16.
    inline void encodeWeightsUnorm16x4(
        const float inW[4],
        std::uint32_t& outLo,
        std::uint32_t& outHi) noexcept
    {
        float w0 = (std::isfinite(inW[0]) && inW[0] > 0.0f) ? inW[0] : 0.0f;
        float w1 = (std::isfinite(inW[1]) && inW[1] > 0.0f) ? inW[1] : 0.0f;
        float w2 = (std::isfinite(inW[2]) && inW[2] > 0.0f) ? inW[2] : 0.0f;
        float w3 = (std::isfinite(inW[3]) && inW[3] > 0.0f) ? inW[3] : 0.0f;
        const float sum = w0 + w1 + w2 + w3;
        if (sum > 1e-6f)
        {
            const float inv = 1.0f / sum;
            w0 *= inv;
            w1 *= inv;
            w2 *= inv;
            w3 *= inv;
        }
        else
        {
            w0 = 1.0f;
            w1 = 0.0f;
            w2 = 0.0f;
            w3 = 0.0f;
        }
        const auto q16 = [](float v) noexcept -> std::uint32_t {
            const float scaled = std::clamp(v * 65535.0f, 0.0f, 65535.0f);
            return static_cast<std::uint32_t>(scaled + 0.5f);
        };
        outLo = q16(w0) | (q16(w1) << 16u);
        outHi = q16(w2) | (q16(w3) << 16u);
    }

    inline void decodeWeightsUnorm16x4(
        std::uint32_t lo,
        std::uint32_t hi,
        float outW[4]) noexcept
    {
        constexpr float kInv65535 = 1.0f / 65535.0f;
        float w0 = static_cast<float>(lo & 0xFFFFu) * kInv65535;
        float w1 = static_cast<float>(lo >> 16u) * kInv65535;
        float w2 = static_cast<float>(hi & 0xFFFFu) * kInv65535;
        float w3 = static_cast<float>(hi >> 16u) * kInv65535;
        const float sum = w0 + w1 + w2 + w3;
        if (sum > 1e-6f)
        {
            const float inv = 1.0f / sum;
            outW[0] = w0 * inv;
            outW[1] = w1 * inv;
            outW[2] = w2 * inv;
            outW[3] = w3 * inv;
        }
        else
        {
            outW[0] = 1.0f;
            outW[1] = 0.0f;
            outW[2] = 0.0f;
            outW[3] = 0.0f;
        }
    }

    template <typename Vertex64T>
    inline GpuRiggedBindVertex40 packSingleBindVert64To40(const Vertex64T& src) noexcept
    {
        GpuRiggedBindVertex40 dst{};
        dst.pos[0] = src.pos[0];
        dst.pos[1] = src.pos[1];
        dst.pos[2] = src.pos[2];
        dst.colorPacked = src.colorPacked;
        dst.normOctSnorm16x2 = encodeOctNormalSnorm16x2(src.norm[0], src.norm[1], src.norm[2]);
        dst.jointsPacked = src.jointsPacked;
        dst.uv[0] = src.uv[0];
        dst.uv[1] = src.uv[1];
        encodeWeightsUnorm16x4(src.weights, dst.weightsUnorm16Lo, dst.weightsUnorm16Hi);
        return dst;
    }

    template <typename Vertex64T>
    inline void packBindVerts64To40(
        const Vertex64T* src,
        GpuRiggedBindVertex40* dst,
        std::size_t count) noexcept
    {
        if (!src || !dst || count == 0u)
        {
            return;
        }
        for (std::size_t i = 0u; i < count; ++i)
        {
            dst[i] = packSingleBindVert64To40(src[i]);
        }
        sCompactRiggedVbTelemetry.vertsPackedTotal.fetch_add(
            static_cast<std::uint64_t>(count), std::memory_order_relaxed);
        sCompactRiggedVbTelemetry.uploadBytesSavedTotal.fetch_add(
            static_cast<std::uint64_t>(count) * kBytesSavedPerVertex, std::memory_order_relaxed);
    }
}
