// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_world_tex_encoder.cpp
 * @brief CPU BCn / RGBA World Texture Upload Layout, Census, and Payload Encoder (M3b).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_world_tex_encoder_internal.h"
#include "firedodo_step2a_raw_admission_profile.h"
#include "firedodo_d3d12_bc5_trials.h"
#include "firedodo_rgba_alpha_probe.h"
#include "llerror.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace firedodo_d3d12_cutover
{
    D3D12WorldTexUploadLayout computeD3D12WorldTexUploadLayout(
        U32 baseW,
        U32 baseH,
        DXGI_FORMAT format,
        U32 mipCount) noexcept
    {
        D3D12WorldTexUploadLayout out{};
        out.format = format;
        out.mipCount = std::clamp<U32>(mipCount, 1u, static_cast<U32>(out.mips.size()));
        U32 curOffset = 0u;
        U32 gpuBytes = 0u;
        for (U32 mip = 0u; mip < out.mipCount; ++mip)
        {
            const U32 mipW = std::max<U32>(1u, baseW >> mip);
            const U32 mipH = std::max<U32>(1u, baseH >> mip);
            U32 rawRowBytes = 0u;
            U32 rowCount = 0u;
            if (format == DXGI_FORMAT_BC1_UNORM)
            {
                const U32 blocksX = std::max<U32>(1u, (mipW + 3u) / 4u);
                const U32 blocksY = std::max<U32>(1u, (mipH + 3u) / 4u);
                rawRowBytes = blocksX * 8u;
                rowCount = blocksY;
            }
            else if (format == DXGI_FORMAT_BC3_UNORM || format == DXGI_FORMAT_BC3_UNORM_SRGB ||
                     format == DXGI_FORMAT_BC5_UNORM ||
                     format == DXGI_FORMAT_BC7_UNORM || format == DXGI_FORMAT_BC7_UNORM_SRGB)
            {
                const U32 blocksX = std::max<U32>(1u, (mipW + 3u) / 4u);
                const U32 blocksY = std::max<U32>(1u, (mipH + 3u) / 4u);
                rawRowBytes = blocksX * 16u;
                rowCount = blocksY;
            }
            else
            {
                rawRowBytes = mipW * 4u;
                rowCount = mipH;
            }
            const U32 rowPitch = (rawRowBytes + 255u) & ~255u;
            const U32 sliceBytes = rowPitch * rowCount;
            curOffset = (mip == 0u) ? 0u : ((curOffset + 511u) & ~511u);
            auto& info = out.mips[mip];
            info.width = mipW;
            info.height = mipH;
            info.rowCount = rowCount;
            info.rawRowBytes = rawRowBytes;
            info.rowPitch = rowPitch;
            info.sliceBytes = sliceBytes;
            info.uploadOffset = curOffset;
            curOffset += sliceBytes;
            gpuBytes += rawRowBytes * rowCount;
        }
        out.totalUploadBytes = curOffset;
        out.totalGpuBytes = gpuBytes;
        return out;
    }

    bool makeWorldTextureMipTailDesc(const D3D12_RESOURCE_DESC& source, U32 submittedExtent,
        D3D12_RESOURCE_DESC& tail) noexcept
    {
        const bool blockCompressed = source.Format == DXGI_FORMAT_BC1_UNORM ||
            source.Format == DXGI_FORMAT_BC3_UNORM || source.Format == DXGI_FORMAT_BC5_UNORM ||
            source.Format == DXGI_FORMAT_BC7_UNORM || source.Format == DXGI_FORMAT_BC7_UNORM_SRGB;
        if (source.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
            (source.Format != DXGI_FORMAT_R8G8B8A8_UNORM && !blockCompressed) ||
            source.Width == 0u || source.Height == 0u || source.DepthOrArraySize != 1u ||
            source.SampleDesc.Count != 1u || source.SampleDesc.Quality != 0u ||
            source.Layout != D3D12_TEXTURE_LAYOUT_UNKNOWN || source.Flags != D3D12_RESOURCE_FLAG_NONE ||
            source.MipLevels <= 1u || source.MipLevels > kDirectNativeWorldTexMipCapacity ||
            std::max<U64>(source.Width, source.Height) != submittedExtent ||
            submittedExtent > kDirectNativeWorldTexDim ||
            (submittedExtent >> (source.MipLevels - 1u)) != 1u) return false;

        const U64 width = std::max<U64>(1u, source.Width >> 1u);
        const U32 height = std::max<U32>(1u, source.Height >> 1u);
        // A BC mip can be smaller than a block inside a chain. The new resource's base must be block-aligned.
        if (blockCompressed && ((source.Width | source.Height | width | height) & 3u) != 0u) return false;
        tail = source;
        tail.Width = width;
        tail.Height = height;
        --tail.MipLevels;
        tail.Alignment = 0u;
        return true;
    }

    U32 sliceEncodedWorldTexturePayloadTopMips(
        EncodedWorldTexturePayload& payload,
        U32 maxExtent) noexcept
    {
        if (maxExtent == 0u ||
            payload.mipCount <= 1u ||
            payload.targetW == 0u ||
            payload.targetH == 0u ||
            payload.encodedBytes.empty())
        {
            return 0u;
        }
        const U32 curMaxDim = std::max(payload.targetW, payload.targetH);
        if (curMaxDim <= maxExtent)
        {
            return 0u;
        }
        const DXGI_FORMAT fmt = payload.chosenFormat;
        const bool blockCompressed =
            fmt == DXGI_FORMAT_BC1_UNORM ||
            fmt == DXGI_FORMAT_BC3_UNORM ||
            fmt == DXGI_FORMAT_BC3_UNORM_SRGB ||
            fmt == DXGI_FORMAT_BC5_UNORM ||
            fmt == DXGI_FORMAT_BC7_UNORM ||
            fmt == DXGI_FORMAT_BC7_UNORM_SRGB;
        const bool uncompressedRgba =
            fmt == DXGI_FORMAT_R8G8B8A8_UNORM ||
            fmt == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        if (!blockCompressed && !uncompressedRgba)
        {
            return 0u;
        }

        const D3D12WorldTexUploadLayout oldLayout = computeD3D12WorldTexUploadLayout(
            payload.targetW, payload.targetH, fmt, payload.mipCount);
        if (oldLayout.mipCount != payload.mipCount ||
            oldLayout.totalUploadBytes == 0u ||
            payload.encodedBytes.size() < oldLayout.totalUploadBytes)
        {
            return 0u;
        }

        U32 dropMips = 0u;
        while (dropMips + 1u < payload.mipCount)
        {
            const U32 nextW = std::max<U32>(1u, payload.targetW >> (dropMips + 1u));
            const U32 nextH = std::max<U32>(1u, payload.targetH >> (dropMips + 1u));
            if (std::max(nextW, nextH) < 64u)
            {
                break;
            }
            if (blockCompressed && ((nextW & 3u) != 0u || (nextH & 3u) != 0u))
            {
                break;
            }
            ++dropMips;
            if (std::max(nextW, nextH) <= maxExtent)
            {
                break;
            }
        }
        if (dropMips == 0u)
        {
            return 0u;
        }

        const U32 newW = std::max<U32>(1u, payload.targetW >> dropMips);
        const U32 newH = std::max<U32>(1u, payload.targetH >> dropMips);
        const U32 newMipCount = payload.mipCount - dropMips;
        const D3D12WorldTexUploadLayout newLayout = computeD3D12WorldTexUploadLayout(
            newW, newH, fmt, newMipCount);
        if (newLayout.mipCount != newMipCount || newLayout.totalUploadBytes == 0u)
        {
            return 0u;
        }
        for (U32 m = 0u; m < newMipCount; ++m)
        {
            const auto& oldMip = oldLayout.mips[m + dropMips];
            const auto& newMip = newLayout.mips[m];
            if (oldMip.width != newMip.width ||
                oldMip.height != newMip.height ||
                oldMip.rowCount != newMip.rowCount ||
                oldMip.rawRowBytes != newMip.rawRowBytes)
            {
                return 0u;
            }
        }

        std::vector<std::uint8_t> sliced;
        try
        {
            sliced.assign(newLayout.totalUploadBytes, 0u);
        }
        catch (...)
        {
            return 0u;
        }
        for (U32 m = 0u; m < newMipCount; ++m)
        {
            const auto& oldMip = oldLayout.mips[m + dropMips];
            const auto& newMip = newLayout.mips[m];
            const std::uint8_t* srcSlice = payload.encodedBytes.data() + oldMip.uploadOffset;
            std::uint8_t* dstSlice = sliced.data() + newMip.uploadOffset;
            for (U32 r = 0u; r < newMip.rowCount; ++r)
            {
                std::memcpy(
                    dstSlice + static_cast<std::size_t>(r) * newMip.rowPitch,
                    srcSlice + static_cast<std::size_t>(r) * oldMip.rowPitch,
                    newMip.rawRowBytes);
            }
        }

        payload.encodedBytes.swap(sliced);
        payload.targetW = newW;
        payload.targetH = newH;
        payload.mipCount = newMipCount;
        payload.totalGpuBytes = newLayout.totalGpuBytes;
        const U32 newMaxDim = std::max(newW, newH);
        if (payload.cappedSrcExtent > newMaxDim)
        {
            payload.cappedSrcExtent = newMaxDim;
        }
        return dropMips;
    }

    static void encodeBc1ColorBlock(
        const std::uint8_t* blockRgba,
        std::uint8_t* out8Bytes,
        bool weightByAlpha = false) noexcept
    {
        std::uint8_t alphaMaskThreshold = 0u;
        if (weightByAlpha)
        {
            bool hasAlpha16 = false;
            bool hasAlpha1 = false;
            for (int i = 0; i < 16; ++i)
            {
                const std::uint8_t a = blockRgba[i * 4 + 3];
                if (a >= 16u)
                {
                    hasAlpha16 = true;
                    break;
                }
                if (a > 0u)
                {
                    hasAlpha1 = true;
                }
            }
            alphaMaskThreshold = hasAlpha16 ? 16u : (hasAlpha1 ? 1u : 0u);
        }

        std::uint8_t minR = 255u, minG = 255u, minB = 255u;
        std::uint8_t maxR = 0u, maxG = 0u, maxB = 0u;
        int sumR = 0, sumG = 0, sumB = 0;
        int visibleCount = 0;
        for (int i = 0; i < 16; ++i)
        {
            if (weightByAlpha && alphaMaskThreshold > 0u && blockRgba[i * 4 + 3] < alphaMaskThreshold)
            {
                continue;
            }
            const std::uint8_t r = blockRgba[i * 4 + 0];
            const std::uint8_t g = blockRgba[i * 4 + 1];
            const std::uint8_t b = blockRgba[i * 4 + 2];
            if (r < minR) minR = r;
            if (r > maxR) maxR = r;
            if (g < minG) minG = g;
            if (g > maxG) maxG = g;
            if (b < minB) minB = b;
            if (b > maxB) maxB = b;
            sumR += r;
            sumG += g;
            sumB += b;
            ++visibleCount;
        }
        if (visibleCount <= 0)
        {
            visibleCount = 16;
            sumR = sumG = sumB = 0;
            for (int i = 0; i < 16; ++i)
            {
                const std::uint8_t r = blockRgba[i * 4 + 0];
                const std::uint8_t g = blockRgba[i * 4 + 1];
                const std::uint8_t b = blockRgba[i * 4 + 2];
                if (r < minR) minR = r;
                if (r > maxR) maxR = r;
                if (g < minG) minG = g;
                if (g > maxG) maxG = g;
                if (b < minB) minB = b;
                if (b > maxB) maxB = b;
                sumR += r;
                sumG += g;
                sumB += b;
            }
        }
        auto packRgb565 = [](int r, int g, int b) noexcept -> std::uint16_t {
            const std::uint16_t r5 = static_cast<std::uint16_t>((r * 31 + 127) / 255);
            const std::uint16_t g6 = static_cast<std::uint16_t>((g * 63 + 127) / 255);
            const std::uint16_t b5 = static_cast<std::uint16_t>((b * 31 + 127) / 255);
            return static_cast<std::uint16_t>((r5 << 11) | (g6 << 5) | b5);
        };

        const int rangeR = static_cast<int>(maxR) - static_cast<int>(minR);
        const int rangeG = static_cast<int>(maxG) - static_cast<int>(minG);
        const int rangeB = static_cast<int>(maxB) - static_cast<int>(minB);
        const int insetR = rangeR >> 4;
        const int insetG = rangeG >> 4;
        const int insetB = rangeB >> 4;
        int e0R = static_cast<int>(minR) + insetR;
        int e0G = static_cast<int>(minG) + insetG;
        int e0B = static_cast<int>(minB) + insetB;
        int e1R = static_cast<int>(maxR) - insetR;
        int e1G = static_cast<int>(maxG) - insetG;
        int e1B = static_cast<int>(maxB) - insetB;

        const int midR = (static_cast<int>(minR) + static_cast<int>(maxR)) >> 1;
        const int midG = (static_cast<int>(minG) + static_cast<int>(maxG)) >> 1;
        const int midB = (static_cast<int>(minB) + static_cast<int>(maxB)) >> 1;
        const int domAxis = (rangeR > rangeG && rangeR >= rangeB) ? 0 : ((rangeB > rangeG && rangeB > rangeR) ? 2 : 1);
        int covR = 0, covG = 0, covB = 0;
        for (int i = 0; i < 16; ++i)
        {
            if (weightByAlpha && alphaMaskThreshold > 0u && blockRgba[i * 4 + 3] < alphaMaskThreshold)
            {
                continue;
            }
            const int dr = static_cast<int>(blockRgba[i * 4 + 0]) - midR;
            const int dg = static_cast<int>(blockRgba[i * 4 + 1]) - midG;
            const int db = static_cast<int>(blockRgba[i * 4 + 2]) - midB;
            const int dDom = (domAxis == 0) ? dr : ((domAxis == 2) ? db : dg);
            covR += dr * dDom;
            covG += dg * dDom;
            covB += db * dDom;
        }
        if (covR < 0) std::swap(e0R, e1R);
        if (covG < 0) std::swap(e0G, e1G);
        if (covB < 0) std::swap(e0B, e1B);

        std::uint16_t c0 = packRgb565(e0R, e0G, e0B);
        std::uint16_t c1 = packRgb565(e1R, e1G, e1B);
        if (c0 == c1)
        {
            const int avgR = (sumR + (visibleCount >> 1)) / visibleCount;
            const int avgG = (sumG + (visibleCount >> 1)) / visibleCount;
            const int avgB = (sumB + (visibleCount >> 1)) / visibleCount;
            int loR5 = (avgR * 31) / 255;
            if (((loR5 << 3) | (loR5 >> 2)) > avgR && loR5 > 0) --loR5;
            int hiR5 = (((loR5 << 3) | (loR5 >> 2)) < avgR && loR5 < 31) ? (loR5 + 1) : loR5;
            int loG6 = (avgG * 63) / 255;
            if (((loG6 << 2) | (loG6 >> 4)) > avgG && loG6 > 0) --loG6;
            int hiG6 = (((loG6 << 2) | (loG6 >> 4)) < avgG && loG6 < 63) ? (loG6 + 1) : loG6;
            int loB5 = (avgB * 31) / 255;
            if (((loB5 << 3) | (loB5 >> 2)) > avgB && loB5 > 0) --loB5;
            int hiB5 = (((loB5 << 3) | (loB5 >> 2)) < avgB && loB5 < 31) ? (loB5 + 1) : loB5;
            c0 = static_cast<std::uint16_t>((hiR5 << 11) | (hiG6 << 5) | hiB5);
            c1 = static_cast<std::uint16_t>((loR5 << 11) | (loG6 << 5) | loB5);
        }
        if (c0 < c1)
        {
            std::swap(c0, c1);
        }
        else if (c0 == c1)
        {
            out8Bytes[0] = static_cast<std::uint8_t>(c0 & 0xFFu);
            out8Bytes[1] = static_cast<std::uint8_t>(c0 >> 8u);
            out8Bytes[2] = static_cast<std::uint8_t>(c1 & 0xFFu);
            out8Bytes[3] = static_cast<std::uint8_t>(c1 >> 8u);
            out8Bytes[4] = 0u;
            out8Bytes[5] = 0u;
            out8Bytes[6] = 0u;
            out8Bytes[7] = 0u;
            return;
        }

        const int r0_5 = (c0 >> 11) & 31;
        const int g0_6 = (c0 >> 5) & 63;
        const int b0_5 = c0 & 31;
        const int p0R = (r0_5 << 3) | (r0_5 >> 2);
        const int p0G = (g0_6 << 2) | (g0_6 >> 4);
        const int p0B = (b0_5 << 3) | (b0_5 >> 2);
        const int r1_5 = (c1 >> 11) & 31;
        const int g1_6 = (c1 >> 5) & 63;
        const int b1_5 = c1 & 31;
        const int p1R = (r1_5 << 3) | (r1_5 >> 2);
        const int p1G = (g1_6 << 2) | (g1_6 >> 4);
        const int p1B = (b1_5 << 3) | (b1_5 >> 2);
        const int dR = p1R - p0R;
        const int dG = p1G - p0G;
        const int dB = p1B - p0B;
        const int lenSq = dR * dR + dG * dG + dB * dB;
        std::uint32_t indexBits = 0u;
        if (lenSq > 0)
        {
            const int t1 = lenSq;
            const int t2 = lenSq * 3;
            const int t3 = lenSq * 5;
            for (int i = 0; i < 16; ++i)
            {
                const int r = static_cast<int>(blockRgba[i * 4 + 0]);
                const int g = static_cast<int>(blockRgba[i * 4 + 1]);
                const int b = static_cast<int>(blockRgba[i * 4 + 2]);
                const int dot6 = ((r - p0R) * dR + (g - p0G) * dG + (b - p0B) * dB) * 6;
                const std::uint32_t code = (dot6 < t2)
                    ? ((dot6 < t1) ? 0u : 2u)
                    : ((dot6 < t3) ? 3u : 1u);
                indexBits |= (code << (i * 2));
            }
        }
        out8Bytes[0] = static_cast<std::uint8_t>(c0 & 0xFFu);
        out8Bytes[1] = static_cast<std::uint8_t>(c0 >> 8u);
        out8Bytes[2] = static_cast<std::uint8_t>(c1 & 0xFFu);
        out8Bytes[3] = static_cast<std::uint8_t>(c1 >> 8u);
        out8Bytes[4] = static_cast<std::uint8_t>(indexBits & 0xFFu);
        out8Bytes[5] = static_cast<std::uint8_t>((indexBits >> 8u) & 0xFFu);
        out8Bytes[6] = static_cast<std::uint8_t>((indexBits >> 16u) & 0xFFu);
        out8Bytes[7] = static_cast<std::uint8_t>((indexBits >> 24u) & 0xFFu);
    }

    template<U32 Channel>
    static void encodeBc4UnormChannel(const std::uint8_t* blockRgba, std::uint8_t* out8Bytes) noexcept
    {
        std::uint8_t minA = 255u;
        std::uint8_t maxA = 0u;
        for (int i = 0; i < 16; ++i)
        {
            const std::uint8_t a = blockRgba[i * 4 + Channel];
            if (a < minA) minA = a;
            if (a > maxA) maxA = a;
        }
        if (maxA == minA)
        {
            out8Bytes[0] = maxA;
            out8Bytes[1] = minA;
            out8Bytes[2] = 0u;
            out8Bytes[3] = 0u;
            out8Bytes[4] = 0u;
            out8Bytes[5] = 0u;
            out8Bytes[6] = 0u;
            out8Bytes[7] = 0u;
            return;
        }
        out8Bytes[0] = maxA;
        out8Bytes[1] = minA;
        const std::uint32_t range = static_cast<std::uint32_t>(maxA - minA);
        const std::uint32_t recip = (7u * 65536u + (range >> 1u)) / range;
        static constexpr std::uint64_t kBc3StepToCode[8] = {0ull, 2ull, 3ull, 4ull, 5ull, 6ull, 7ull, 1ull};
        std::uint64_t alphaBits = 0ull;
        for (int i = 0; i < 16; ++i)
        {
            const std::uint32_t diff = static_cast<std::uint32_t>(maxA - blockRgba[i * 4 + Channel]);
            std::uint32_t step = (diff * recip + 32768u) >> 16u;
            if (step > 7u) step = 7u;
            alphaBits |= (kBc3StepToCode[step] << (i * 3));
        }
        out8Bytes[2] = static_cast<std::uint8_t>(alphaBits & 0xFFull);
        out8Bytes[3] = static_cast<std::uint8_t>((alphaBits >> 8ull) & 0xFFull);
        out8Bytes[4] = static_cast<std::uint8_t>((alphaBits >> 16ull) & 0xFFull);
        out8Bytes[5] = static_cast<std::uint8_t>((alphaBits >> 24ull) & 0xFFull);
        out8Bytes[6] = static_cast<std::uint8_t>((alphaBits >> 32ull) & 0xFFull);
        out8Bytes[7] = static_cast<std::uint8_t>((alphaBits >> 40ull) & 0xFFull);
    }

    bool worldBc3AlphaEndpointsTrialEnabled() noexcept
    {
        static const bool enabled = []() {
            const char* value = std::getenv("FIREDODO_D3D12_BC3_ALPHA_ENDPOINTS");
            return !(value && std::strcmp(value, "0") == 0);
        }();
        return enabled;
    }

    static void tryImproveBc3AlphaBlock(const std::uint8_t* blockRgba, std::uint8_t* out8Bytes) noexcept
    {
        // With stock endpoints 255 and 0, visible alpha up to 18 rounds to zero.
        if (out8Bytes[0] != 255u || out8Bytes[1] != 0u) return;
        int low = 255;
        int high = 0;
        bool hasFaintAlpha = false;
        for (int i = 0; i < 16; ++i)
        {
            const int alpha = blockRgba[i * 4 + 3];
            if (alpha > 0 && alpha < 255)
            {
                low = std::min(low, alpha);
                high = std::max(high, alpha);
                hasFaintAlpha = hasFaintAlpha || (alpha >= 4 && alpha <= 18);
            }
        }
        if (!hasFaintAlpha) return;

        // BC3's ascending endpoint mode supplies exact 0 and 255 as extra codes.
        // Use a common denominator for the two palettes to compare exact errors.
        constexpr int kScale = 35;
        constexpr std::array<int, 8> kStockPalette{255 * 35, 0, 255 * 30, 255 * 25,
            255 * 20, 255 * 15, 255 * 10, 255 * 5};
        const std::array<int, 8> palette{low * kScale, high * kScale,
            (4 * low + high) * 7, (3 * low + 2 * high) * 7, (2 * low + 3 * high) * 7,
            (low + 4 * high) * 7, 0, 255 * kScale};
        // Preserve classifications around the ordinary blend, texture visibility and
        // rigged depth thresholds at unit tint, including either rounding of a palette entry.
        const auto alphaBand = [](int alpha) {
            return (alpha >= 3) + (alpha >= 4) + (alpha >= 141);
        };
        std::uint64_t stockBits = 0u;
        for (unsigned byte = 0u; byte < 6u; ++byte)
        {
            stockBits |= static_cast<std::uint64_t>(out8Bytes[byte + 2u]) << (byte * 8u);
        }
        int stockSquaredError = 0;
        int stockMaxError = 0;
        int squaredError = 0;
        int maxError = 0;
        std::uint64_t alphaBits = 0u;
        for (unsigned i = 0u; i < 16u; ++i)
        {
            const int alpha = blockRgba[i * 4u + 3u];
            const int band = alphaBand(alpha);
            const int target = alpha * kScale;
            int bestError = 256 * kScale;
            unsigned bestCode = 0u;
            for (unsigned code = 0u; code < palette.size(); ++code)
            {
                const int entry = palette[code];
                if (alphaBand(entry / kScale) != band || alphaBand((entry + kScale - 1) / kScale) != band) continue;
                const int error = std::abs(target - entry);
                if (error < bestError)
                {
                    bestError = error;
                    bestCode = code;
                }
            }
            if (bestError == 256 * kScale) return;
            const int stockError = std::abs(target - kStockPalette[(stockBits >> (i * 3u)) & 7u]);
            stockSquaredError += stockError * stockError;
            stockMaxError = std::max(stockMaxError, stockError);
            squaredError += bestError * bestError;
            maxError = std::max(maxError, bestError);
            alphaBits |= static_cast<std::uint64_t>(bestCode) << (i * 3u);
        }
        if (squaredError > stockSquaredError || maxError > stockMaxError) return;

        out8Bytes[0] = static_cast<std::uint8_t>(low);
        out8Bytes[1] = static_cast<std::uint8_t>(high);
        for (unsigned byte = 0u; byte < 6u; ++byte)
        {
            out8Bytes[byte + 2u] = static_cast<std::uint8_t>(alphaBits >> (byte * 8u));
        }
    }

    static void downsampleRgba8Mip2x2(
        const std::uint8_t* srcRgba,
        U32 srcW,
        U32 srcH,
        std::uint8_t* dstRgba,
        U32 dstW,
        U32 dstH,
        bool preserveAlphaMaskCoverage,
        bool preserveZeroAlphaNonBlackPolicy = true) noexcept
    {
        for (U32 dy = 0u; dy < dstH; ++dy)
        {
            const U32 sy0 = std::min<U32>(dy * 2u, srcH - 1u);
            const U32 sy1 = std::min<U32>(dy * 2u + 1u, srcH - 1u);
            const std::size_t row0 = static_cast<std::size_t>(sy0) * srcW * 4u;
            const std::size_t row1 = static_cast<std::size_t>(sy1) * srcW * 4u;
            const std::size_t dstRow = static_cast<std::size_t>(dy) * dstW * 4u;
            for (U32 dx = 0u; dx < dstW; ++dx)
            {
                const U32 sx0 = std::min<U32>(dx * 2u, srcW - 1u);
                const U32 sx1 = std::min<U32>(dx * 2u + 1u, srcW - 1u);
                const std::uint8_t* p00 = srcRgba + row0 + static_cast<std::size_t>(sx0) * 4u;
                const std::uint8_t* p10 = srcRgba + row0 + static_cast<std::size_t>(sx1) * 4u;
                const std::uint8_t* p01 = srcRgba + row1 + static_cast<std::size_t>(sx0) * 4u;
                const std::uint8_t* p11 = srcRgba + row1 + static_cast<std::size_t>(sx1) * 4u;
                std::uint8_t* outPx = dstRgba + dstRow + static_cast<std::size_t>(dx) * 4u;

                const U32 a00 = p00[3], a10 = p10[3], a01 = p01[3], a11 = p11[3];
                const U32 sumA = a00 + a10 + a01 + a11;
                const bool hasZeroAlphaNonBlackRgb = preserveZeroAlphaNonBlackPolicy &&
                    ((a00 == 0u && (p00[0] | p00[1] | p00[2]) != 0u) ||
                     (a10 == 0u && (p10[0] | p10[1] | p10[2]) != 0u) ||
                     (a01 == 0u && (p01[0] | p01[1] | p01[2]) != 0u) ||
                     (a11 == 0u && (p11[0] | p11[1] | p11[2]) != 0u));
                if (sumA > 0u && sumA < 1016u && !hasZeroAlphaNonBlackRgb)
                {
                    outPx[0] = static_cast<std::uint8_t>((p00[0] * a00 + p10[0] * a10 + p01[0] * a01 + p11[0] * a11 + (sumA >> 1u)) / sumA);
                    outPx[1] = static_cast<std::uint8_t>((p00[1] * a00 + p10[1] * a10 + p01[1] * a01 + p11[1] * a11 + (sumA >> 1u)) / sumA);
                    outPx[2] = static_cast<std::uint8_t>((p00[2] * a00 + p10[2] * a10 + p01[2] * a01 + p11[2] * a11 + (sumA >> 1u)) / sumA);
                }
                else
                {
                    outPx[0] = static_cast<std::uint8_t>((static_cast<U32>(p00[0]) + p10[0] + p01[0] + p11[0] + 2u) >> 2u);
                    outPx[1] = static_cast<std::uint8_t>((static_cast<U32>(p00[1]) + p10[1] + p01[1] + p11[1] + 2u) >> 2u);
                    outPx[2] = static_cast<std::uint8_t>((static_cast<U32>(p00[2]) + p10[2] + p01[2] + p11[2] + 2u) >> 2u);
                }
                const U32 avgA = (sumA + 2u) >> 2u;
                if (preserveAlphaMaskCoverage && sumA > 0u && sumA < 1016u)
                {
                    const U32 maxA = std::max(std::max(a00, a10), std::max(a01, a11));
                    const U32 passCount =
                        (a00 >= 128u ? 1u : 0u) + (a10 >= 128u ? 1u : 0u) +
                        (a01 >= 128u ? 1u : 0u) + (a11 >= 128u ? 1u : 0u);
                    U32 covA = std::min<U32>(255u, std::max<U32>(avgA, (avgA * 5u + maxA * 3u + 4u) >> 3u));
                    if (passCount >= 2u && covA < 132u)
                    {
                        covA = 132u;
                    }
                    outPx[3] = static_cast<std::uint8_t>(covA);
                }
                else
                {
                    outPx[3] = static_cast<std::uint8_t>(avgA);
                }
            }
        }
        if (preserveAlphaMaskCoverage)
        {
            sFas18Telemetry.bcnCutoutMaskCoveragePreservedTotal.fetch_add(1u, std::memory_order_relaxed);
        }
    }

    static void encodeMipLevelIntoUploadSlice(
        const std::uint8_t* mipRgba,
        const D3D12WorldTexMipSubresourceInfo& mipInfo,
        DXGI_FORMAT format,
        std::uint8_t* dstSliceBase,
        bool weightBc3ByAlpha = false) noexcept
    {
        if (format == DXGI_FORMAT_BC1_UNORM || format == DXGI_FORMAT_BC3_UNORM || format == DXGI_FORMAT_BC5_UNORM)
        {
            const U32 blocksX = std::max<U32>(1u, (mipInfo.width + 3u) / 4u);
            const U32 blocksY = std::max<U32>(1u, (mipInfo.height + 3u) / 4u);
            const U32 blockBytes = (format == DXGI_FORMAT_BC1_UNORM) ? 8u : 16u;
            const bool improveBc3Alpha = format == DXGI_FORMAT_BC3_UNORM && worldBc3AlphaEndpointsTrialEnabled();
            alignas(16) std::uint8_t blockRgba[64];
            for (U32 by = 0u; by < blocksY; ++by)
            {
                std::uint8_t* dstRow = dstSliceBase + static_cast<std::size_t>(by) * mipInfo.rowPitch;
                const U32 pyBase = by * 4u;
                for (U32 bx = 0u; bx < blocksX; ++bx)
                {
                    const U32 pxBase = bx * 4u;
                    if (pxBase + 4u <= mipInfo.width && pyBase + 4u <= mipInfo.height)
                    {
                        const std::size_t rowStride = static_cast<std::size_t>(mipInfo.width) * 4u;
                        const std::uint8_t* srcBlock = mipRgba + static_cast<std::size_t>(pyBase) * rowStride + static_cast<std::size_t>(pxBase) * 4u;
                        std::memcpy(blockRgba + 0u, srcBlock + 0u * rowStride, 16u);
                        std::memcpy(blockRgba + 16u, srcBlock + 1u * rowStride, 16u);
                        std::memcpy(blockRgba + 32u, srcBlock + 2u * rowStride, 16u);
                        std::memcpy(blockRgba + 48u, srcBlock + 3u * rowStride, 16u);
                    }
                    else
                    {
                        for (U32 iy = 0u; iy < 4u; ++iy)
                        {
                            const U32 sy = std::min<U32>(pyBase + iy, mipInfo.height - 1u);
                            for (U32 ix = 0u; ix < 4u; ++ix)
                            {
                                const U32 sx = std::min<U32>(pxBase + ix, mipInfo.width - 1u);
                                const std::uint8_t* sp = mipRgba + (static_cast<std::size_t>(sy) * mipInfo.width + sx) * 4u;
                                std::uint8_t* dp = blockRgba + (iy * 4u + ix) * 4u;
                                dp[0] = sp[0];
                                dp[1] = sp[1];
                                dp[2] = sp[2];
                                dp[3] = sp[3];
                            }
                        }
                    }
                    std::uint8_t* dstBlock = dstRow + static_cast<std::size_t>(bx) * blockBytes;
                    if (format == DXGI_FORMAT_BC5_UNORM)
                    {
                        encodeBc4UnormChannel<0>(blockRgba, dstBlock);
                        encodeBc4UnormChannel<1>(blockRgba, dstBlock + 8u);
                    }
                    else if (format == DXGI_FORMAT_BC3_UNORM)
                    {
                        encodeBc4UnormChannel<3>(blockRgba, dstBlock);
                        if (improveBc3Alpha)
                        {
                            tryImproveBc3AlphaBlock(blockRgba, dstBlock);
                        }
                        encodeBc1ColorBlock(blockRgba, dstBlock + 8u, weightBc3ByAlpha);
                    }
                    else
                    {
                        encodeBc1ColorBlock(blockRgba, dstBlock);
                    }
                }
            }
        }
        else
        {
            const std::size_t srcRowBytes = static_cast<std::size_t>(mipInfo.width) * 4u;
            for (U32 row = 0u; row < mipInfo.height; ++row)
            {
                std::memcpy(
                    dstSliceBase + static_cast<std::size_t>(row) * mipInfo.rowPitch,
                    mipRgba + static_cast<std::size_t>(row) * srcRowBytes,
                    srcRowBytes);
            }
        }
    }

    U32 worldTextureTargetDimension(U32 sourceDimension) noexcept
    {
        const U32 clamped = std::clamp<U32>(sourceDimension, 4u, kDirectNativeWorldTexDim);
        return clamped >= 64u ? std::clamp<U32>((clamped + 2u) & ~3u, 64u, kDirectNativeWorldTexDim) : clamped;
    }

    // The cutover mutex guards this opt-in scratch table. No pixels or viewer objects are kept.
    WorldBc5RawCensus& worldBc5RawCensusLocked() noexcept
    {
        static WorldBc5RawCensus census;
        return census;
    }

    U32 estimateWorldBc5RawSavingsBytes(U32 width, U32 height) noexcept
    {
        const U32 targetW = worldTextureTargetDimension(width);
        const U32 targetH = worldTextureTargetDimension(height);
        U32 mips = 1u;
        for (U32 extent = std::max(targetW, targetH); extent > 1u; extent >>= 1u) ++mips;
        return computeD3D12WorldTexUploadLayout(targetW, targetH, DXGI_FORMAT_R8G8B8A8_UNORM, mips).totalGpuBytes -
            computeD3D12WorldTexUploadLayout(targetW, targetH, DXGI_FORMAT_BC5_UNORM, mips).totalGpuBytes;
    }

    void logWorldBc5RawCensusLocked(U64 frame) noexcept
    {
        if (!firedodoWorldBc5RawCensusEnabled()) return;
        const auto census = worldBc5RawCensusLocked().take();
        constexpr double kToMiB = 1.0 / (1024.0 * 1024.0);
        LL_INFOS("Firedodo") << "[D3D12WorldBc5RawCensus] frame=" << frame
            << " maxKeys=" << WorldBc5RawCensus::maxKeys
            << " unique=" << census.unique << " saturatedOffers=" << census.saturatedOffers
            << " unknown=" << census.unknown << " fullChannels=" << census.fullChannels
            << " vetoedEligible=" << census.vetoedEligible << " normalIneligible=" << census.normalIneligible
            << " eligible=" << census.eligible << " admitted=" << census.admitted
            << " eligibleHypotheticalPayloadMiB=" << (static_cast<double>(census.offeredSavingsBytes) * kToMiB)
            << " admittedHypotheticalPayloadMiB=" << (static_cast<double>(census.admittedSavingsBytes) * kToMiB)
            << LL_ENDL;
    }


    bool encodeDirectNativeWorldTexturePayload(
        U64 textureKey,
        U32 srcWidth,
        U32 srcHeight,
        const std::uint8_t* srcRgbaPixels,
        bool flipY,
        U32 srcComponents,
        bool isAlphaOnlyFormat,
        EncodedWorldTexturePayload& outPayload,
        bool previewOnly) noexcept
    {
        if (textureKey == 0u || srcWidth == 0u || srcHeight == 0u || !srcRgbaPixels ||
            srcComponents < 1u || srcComponents > 4u)
        {
            return false;
        }
        const U32 cappedSrcExtent = std::min<U32>(std::max<U32>(srcWidth, srcHeight), kDirectNativeWorldTexDim);
        const bool preserveLegacyEmissiveRgb = firedodoCoreWorldTexRequiresLegacyEmissiveRgb(textureKey);
        outPayload.preservesLegacyEmissiveRgb = preserveLegacyEmissiveRgb;
        firedodoCoreTraceWorldTextureGpu(textureKey, "encodeStart", static_cast<S32>(cappedSrcExtent), 0);
        using namespace firedodo_step2a_raw;
        Span classify(Stage::InlineCpuClassify);
        std::uint8_t minAlpha = 255u;
        std::uint8_t maxAlpha = 0u;
        U32 transparentAlphaSamples = 0u;
        U32 opaqueAlphaSamples = 0u;
        U32 midAlphaSamples = 0u;
        U32 whiteTransparentMatteSamples = 0u;
        U32 zeroAlphaColoredSamples = 0u;
        const bool srcHasAlphaChannel =
            (srcComponents == 4u) ||
            (srcComponents == 2u) ||
            (srcComponents == 1u && isAlphaOnlyFormat);
        const bool srcHasRgbChannels = (srcComponents >= 3u) && !isAlphaOnlyFormat;
        const U32 sampleStepY = (srcHeight <= 512u) ? 1u : std::max<U32>(1u, srcHeight / 512u);
        const U32 sampleStepX = (srcWidth <= 512u) ? 1u : std::max<U32>(1u, srcWidth / 512u);
        const std::size_t alphaCompOffset =
            (srcComponents == 4u) ? 3u : ((srcComponents == 2u) ? 1u : 0u);
        // R125 (Granskning 3.6): Exact full-scan SSE2 alpha opacity check at ALL resolutions
        // (including 1024/2048) so sparse 1-2 px lace alpha holes are never missed by subsampling.
        const bool opaquePackedRgba = srcComponents == 4u &&
            firedodo_texture::rgbaAlphaIsOpaqueForCompression(srcRgbaPixels, static_cast<std::size_t>(srcWidth) * srcHeight);
        if (srcComponents == 4u && !opaquePackedRgba)
        {
            minAlpha = 251u;
        }
        if (srcHasAlphaChannel && !opaquePackedRgba)
        {
            for (U32 sy = 0u; sy < srcHeight; sy += sampleStepY)
            {
                const std::size_t rowBase = static_cast<std::size_t>(sy) * srcWidth * srcComponents;
                for (U32 sx = 0u; sx < srcWidth; sx += sampleStepX)
                {
                    const std::size_t pxBase = rowBase + static_cast<std::size_t>(sx) * srcComponents;
                    const std::uint8_t a = srcRgbaPixels[pxBase + alphaCompOffset];
                    minAlpha = std::min(minAlpha, a);
                    maxAlpha = std::max(maxAlpha, a);
                    if (a < 64u)
                    {
                        ++transparentAlphaSamples;
                        if (srcHasRgbChannels && a < 16u)
                        {
                            const std::uint8_t pr = srcRgbaPixels[pxBase + 0u];
                            const std::uint8_t pg = srcRgbaPixels[pxBase + 1u];
                            const std::uint8_t pb = srcRgbaPixels[pxBase + 2u];
                            const std::uint8_t maxRgb = std::max(std::max(pr, pg), pb);
                            const std::uint8_t minRgb = std::min(std::min(pr, pg), pb);
                            if (minRgb >= 225u)
                            {
                                ++whiteTransparentMatteSamples;
                            }
                            else if (maxRgb > 16u && minRgb < 240u && (maxRgb - minRgb) > 8u)
                            {
                                ++zeroAlphaColoredSamples;
                            }
                        }
                    }
                    else if (a > 210u)
                    {
                        ++opaqueAlphaSamples;
                    }
                    else
                    {
                        ++midAlphaSamples;
                    }
                }
            }
        }
        else
        {
            maxAlpha = 255u;
            opaqueAlphaSamples = 1u;
        }
        const U32 totalAlphaSamples = transparentAlphaSamples + opaqueAlphaSamples + midAlphaSamples;
        const bool hasEnoughMaskHoles =
            (transparentAlphaSamples * 100u >= totalAlphaSamples) ||
            (transparentAlphaSamples >= 16u && (midAlphaSamples * 4u <= transparentAlphaSamples));
        const bool hasAlphaMaskPixels =
            (totalAlphaSamples > 0u) &&
            (opaqueAlphaSamples * 20u >= totalAlphaSamples) &&
            hasEnoughMaskHoles &&
            (midAlphaSamples * 3u <= (transparentAlphaSamples + opaqueAlphaSamples));
        const bool hasZeroAlphaColoredArtwork =
            srcHasRgbChannels && transparentAlphaSamples > 0u &&
            (zeroAlphaColoredSamples * 4u >= transparentAlphaSamples);
        const bool preserveZeroAlphaRgb = preserveLegacyEmissiveRgb || hasZeroAlphaColoredArtwork;
        const bool hasWhiteTransparentMatte =
            srcHasRgbChannels &&
            (opaqueAlphaSamples > 0u) &&
            (transparentAlphaSamples > 0u) &&
            (whiteTransparentMatteSamples >= 4u) &&
            (whiteTransparentMatteSamples * 3u >= transparentAlphaSamples);
        const bool cutoutOrWhiteMatte =
            !isAlphaOnlyFormat && (hasAlphaMaskPixels || hasWhiteTransparentMatte);
        constexpr std::uint8_t kVisibleAlphaThreshold = 4u;
        // Never mark coarse FastCache/bootstrap previews or <= 64x64 mips as fully transparent:
        // fine alpha details (eyelashes, hair strands, lace trim, BOM layers) average below 4/255 at <= 64x64.
        bool isFullyTransparentTex =
            !previewOnly && !preserveLegacyEmissiveRgb &&
            (srcWidth > 64u) &&
            (srcHeight > 64u) &&
            srcHasAlphaChannel &&
            (totalAlphaSamples > 0u) &&
            (maxAlpha < kVisibleAlphaThreshold);
        if (isFullyTransparentTex && (sampleStepX > 1u || sampleStepY > 1u))
        {
            // Only cull the whole texture after checking for visible details between the samples.
            const std::size_t pixelCount = static_cast<std::size_t>(srcWidth) * srcHeight;
            for (std::size_t i = 0u; i < pixelCount; ++i)
            {
                if (srcRgbaPixels[i * srcComponents + alphaCompOffset] >= kVisibleAlphaThreshold)
                {
                    isFullyTransparentTex = false;
                    break;
                }
            }
        }
        const bool hasSemiTransparentPixels = (minAlpha < 252u);

        const U32 targetW = worldTextureTargetDimension(srcWidth);
        const U32 targetH = worldTextureTargetDimension(srcHeight);

        const bool blockCompatible =
            (targetW >= 64u && targetH >= 64u && (targetW & 3u) == 0u && (targetH & 3u) == 0u);
        DXGI_FORMAT chosenFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
        if (blockCompatible && srcHasRgbChannels &&
            (srcComponents == 3u || (srcComponents == 4u && !hasSemiTransparentPixels)) &&
            !isAlphaOnlyFormat && firedodoCoreWorldBc5TrialWantsNormal(textureKey))
        {
            chosenFormat = DXGI_FORMAT_BC5_UNORM;
        }
        else if (blockCompatible)
        {
            chosenFormat = hasSemiTransparentPixels ? DXGI_FORMAT_BC3_UNORM : DXGI_FORMAT_BC1_UNORM;
        }

        U32 mipCount = 1u;
        {
            U32 mw = targetW;
            U32 mh = targetH;
            while (mipCount < kDirectNativeWorldTexMipCapacity && (mw > 1u || mh > 1u))
            {
                mw = std::max<U32>(1u, mw >> 1u);
                mh = std::max<U32>(1u, mh >> 1u);
                ++mipCount;
            }
        }

        const D3D12WorldTexUploadLayout layout =
            computeD3D12WorldTexUploadLayout(targetW, targetH, chosenFormat, mipCount);

        classify.finish();
        Span encode(Stage::InlineCpuEncode);
        static thread_local std::vector<std::uint8_t> sMipScratchA;
        static thread_local std::vector<std::uint8_t> sMipScratchB;
        const std::size_t mip0RgbaBytes = static_cast<std::size_t>(targetW) * targetH * 4u;
        const std::uint8_t* mip0RgbaPtr = nullptr;
        if (srcComponents == 4u && !isAlphaOnlyFormat && srcWidth == targetW && srcHeight == targetH && !flipY)
        {
            mip0RgbaPtr = srcRgbaPixels;
        }
        else
        {
            sMipScratchA.resize(mip0RgbaBytes);
            if (srcWidth == targetW && srcHeight == targetH)
            {
                const std::size_t dstRowBytes = static_cast<std::size_t>(targetW) * 4u;
                const std::size_t srcRowBytes = static_cast<std::size_t>(targetW) * srcComponents;
                if (srcComponents == 4u && !isAlphaOnlyFormat)
                {
                    for (U32 dy = 0u; dy < targetH; ++dy)
                    {
                        const U32 sy = flipY ? ((targetH - 1u) - dy) : dy;
                        std::memcpy(
                            sMipScratchA.data() + static_cast<std::size_t>(dy) * dstRowBytes,
                            srcRgbaPixels + static_cast<std::size_t>(sy) * srcRowBytes,
                            dstRowBytes);
                    }
                }
                else if (srcComponents == 3u)
                {
                    for (U32 dy = 0u; dy < targetH; ++dy)
                    {
                        const U32 sy = flipY ? ((targetH - 1u) - dy) : dy;
                        const std::uint8_t* srcRow = srcRgbaPixels + static_cast<std::size_t>(sy) * srcRowBytes;
                        std::uint8_t* dstRow = sMipScratchA.data() + static_cast<std::size_t>(dy) * dstRowBytes;
                        for (U32 dx = 0u; dx < targetW; ++dx)
                        {
                            dstRow[0u] = srcRow[0u];
                            dstRow[1u] = srcRow[1u];
                            dstRow[2u] = srcRow[2u];
                            dstRow[3u] = 255u;
                            srcRow += 3u;
                            dstRow += 4u;
                        }
                    }
                }
                else if (srcComponents == 2u)
                {
                    for (U32 dy = 0u; dy < targetH; ++dy)
                    {
                        const U32 sy = flipY ? ((targetH - 1u) - dy) : dy;
                        const std::uint8_t* srcRow = srcRgbaPixels + static_cast<std::size_t>(sy) * srcRowBytes;
                        std::uint8_t* dstRow = sMipScratchA.data() + static_cast<std::size_t>(dy) * dstRowBytes;
                        for (U32 dx = 0u; dx < targetW; ++dx)
                        {
                            const std::uint8_t lum = srcRow[0u];
                            dstRow[0u] = lum;
                            dstRow[1u] = lum;
                            dstRow[2u] = lum;
                            dstRow[3u] = srcRow[1u];
                            srcRow += 2u;
                            dstRow += 4u;
                        }
                    }
                }
                else if (srcComponents == 4u)
                {
                    for (U32 dy = 0u; dy < targetH; ++dy)
                    {
                        const U32 sy = flipY ? ((targetH - 1u) - dy) : dy;
                        const std::uint8_t* srcRow = srcRgbaPixels + static_cast<std::size_t>(sy) * srcRowBytes;
                        std::uint8_t* dstRow = sMipScratchA.data() + static_cast<std::size_t>(dy) * dstRowBytes;
                        for (U32 dx = 0u; dx < targetW; ++dx)
                        {
                            dstRow[0u] = 255u;
                            dstRow[1u] = 255u;
                            dstRow[2u] = 255u;
                            dstRow[3u] = srcRow[3u];
                            srcRow += 4u;
                            dstRow += 4u;
                        }
                    }
                }
                else if (isAlphaOnlyFormat)
                {
                    for (U32 dy = 0u; dy < targetH; ++dy)
                    {
                        const U32 sy = flipY ? ((targetH - 1u) - dy) : dy;
                        const std::uint8_t* srcRow = srcRgbaPixels + static_cast<std::size_t>(sy) * srcRowBytes;
                        std::uint8_t* dstRow = sMipScratchA.data() + static_cast<std::size_t>(dy) * dstRowBytes;
                        for (U32 dx = 0u; dx < targetW; ++dx)
                        {
                            dstRow[0u] = 255u;
                            dstRow[1u] = 255u;
                            dstRow[2u] = 255u;
                            dstRow[3u] = srcRow[0u];
                            ++srcRow;
                            dstRow += 4u;
                        }
                    }
                }
                else
                {
                    for (U32 dy = 0u; dy < targetH; ++dy)
                    {
                        const U32 sy = flipY ? ((targetH - 1u) - dy) : dy;
                        const std::uint8_t* srcRow = srcRgbaPixels + static_cast<std::size_t>(sy) * srcRowBytes;
                        std::uint8_t* dstRow = sMipScratchA.data() + static_cast<std::size_t>(dy) * dstRowBytes;
                        for (U32 dx = 0u; dx < targetW; ++dx)
                        {
                            const std::uint8_t lum = srcRow[0u];
                            dstRow[0u] = lum;
                            dstRow[1u] = lum;
                            dstRow[2u] = lum;
                            dstRow[3u] = 255u;
                            ++srcRow;
                            dstRow += 4u;
                        }
                    }
                }
            }
            else
            {
                for (U32 dy = 0u; dy < targetH; ++dy)
                {
                    const U32 rawSy = std::min<U32>((dy * srcHeight) / targetH, srcHeight - 1u);
                    const U32 sy = flipY ? ((srcHeight - 1u) - rawSy) : rawSy;
                    for (U32 dx = 0u; dx < targetW; ++dx)
                    {
                        const U32 sx = std::min<U32>((dx * srcWidth) / targetW, srcWidth - 1u);
                        const std::size_t srcOff = (static_cast<std::size_t>(sy) * srcWidth + sx) * srcComponents;
                        const std::size_t dstOff = (static_cast<std::size_t>(dy) * targetW + dx) * 4u;
                        if (srcComponents == 4u)
                        {
                            sMipScratchA[dstOff + 0u] = isAlphaOnlyFormat ? 255u : srcRgbaPixels[srcOff + 0u];
                            sMipScratchA[dstOff + 1u] = isAlphaOnlyFormat ? 255u : srcRgbaPixels[srcOff + 1u];
                            sMipScratchA[dstOff + 2u] = isAlphaOnlyFormat ? 255u : srcRgbaPixels[srcOff + 2u];
                            sMipScratchA[dstOff + 3u] = srcRgbaPixels[srcOff + 3u];
                        }
                        else if (srcComponents == 3u)
                        {
                            sMipScratchA[dstOff + 0u] = srcRgbaPixels[srcOff + 0u];
                            sMipScratchA[dstOff + 1u] = srcRgbaPixels[srcOff + 1u];
                            sMipScratchA[dstOff + 2u] = srcRgbaPixels[srcOff + 2u];
                            sMipScratchA[dstOff + 3u] = 255u;
                        }
                        else if (srcComponents == 2u)
                        {
                            const std::uint8_t lum = srcRgbaPixels[srcOff + 0u];
                            sMipScratchA[dstOff + 0u] = lum;
                            sMipScratchA[dstOff + 1u] = lum;
                            sMipScratchA[dstOff + 2u] = lum;
                            sMipScratchA[dstOff + 3u] = srcRgbaPixels[srcOff + 1u];
                        }
                        else if (isAlphaOnlyFormat)
                        {
                            sMipScratchA[dstOff + 0u] = 255u;
                            sMipScratchA[dstOff + 1u] = 255u;
                            sMipScratchA[dstOff + 2u] = 255u;
                            sMipScratchA[dstOff + 3u] = srcRgbaPixels[srcOff + 0u];
                        }
                        else
                        {
                            const std::uint8_t lum = srcRgbaPixels[srcOff + 0u];
                            sMipScratchA[dstOff + 0u] = lum;
                            sMipScratchA[dstOff + 1u] = lum;
                            sMipScratchA[dstOff + 2u] = lum;
                            sMipScratchA[dstOff + 3u] = 255u;
                        }
                    }
                }
            }
            mip0RgbaPtr = sMipScratchA.data();
        }

        if (!preserveZeroAlphaRgb && cutoutOrWhiteMatte && hasSemiTransparentPixels && srcHasRgbChannels)
        {
            if (mip0RgbaPtr == srcRgbaPixels)
            {
                sMipScratchA.resize(mip0RgbaBytes);
                std::memcpy(sMipScratchA.data(), srcRgbaPixels, mip0RgbaBytes);
                mip0RgbaPtr = sMipScratchA.data();
            }
            sMipScratchB.resize(mip0RgbaBytes);
            std::memcpy(sMipScratchB.data(), mip0RgbaPtr, mip0RgbaBytes);
            const std::uint8_t* srcBleed = sMipScratchB.data();
            std::uint8_t* dstBleed = sMipScratchA.data();
            const std::uint8_t zeroBleedThresh = hasWhiteTransparentMatte ? 16u : 1u;
            for (U32 y = 0u; y < targetH; ++y)
            {
                const U32 y0 = (y > 0u) ? (y - 1u) : 0u;
                const U32 y1 = std::min<U32>(y + 1u, targetH - 1u);
                for (U32 x = 0u; x < targetW; ++x)
                {
                    const std::size_t cOff = (static_cast<std::size_t>(y) * targetW + x) * 4u;
                    if (srcBleed[cOff + 3u] >= zeroBleedThresh) continue;
                    const std::uint8_t cr = srcBleed[cOff + 0u];
                    const std::uint8_t cg = srcBleed[cOff + 1u];
                    const std::uint8_t cb = srcBleed[cOff + 2u];
                    if (std::max(std::max(cr, cg), cb) > 16u && std::min(std::min(cr, cg), cb) < 240u) continue;
                    const U32 x0 = (x > 0u) ? (x - 1u) : 0u;
                    const U32 x1 = std::min<U32>(x + 1u, targetW - 1u);
                    U32 sumR16 = 0u, sumG16 = 0u, sumB16 = 0u, sumW16 = 0u;
                    U32 sumR1 = 0u, sumG1 = 0u, sumB1 = 0u, sumW1 = 0u;
                    for (U32 ny = y0; ny <= y1; ++ny)
                    {
                        const std::size_t rBase = static_cast<std::size_t>(ny) * targetW * 4u;
                        for (U32 nx = x0; nx <= x1; ++nx)
                        {
                            const std::uint8_t* np = srcBleed + rBase + static_cast<std::size_t>(nx) * 4u;
                            const U32 na = np[3u];
                            if (na >= 16u)
                            {
                                sumR16 += static_cast<U32>(np[0u]) * na;
                                sumG16 += static_cast<U32>(np[1u]) * na;
                                sumB16 += static_cast<U32>(np[2u]) * na;
                                sumW16 += na;
                            }
                            else if (na > 0u)
                            {
                                sumR1 += static_cast<U32>(np[0u]) * na;
                                sumG1 += static_cast<U32>(np[1u]) * na;
                                sumB1 += static_cast<U32>(np[2u]) * na;
                                sumW1 += na;
                            }
                        }
                    }
                    if (sumW16 > 0u)
                    {
                        dstBleed[cOff + 0u] = static_cast<std::uint8_t>((sumR16 + (sumW16 >> 1u)) / sumW16);
                        dstBleed[cOff + 1u] = static_cast<std::uint8_t>((sumG16 + (sumW16 >> 1u)) / sumW16);
                        dstBleed[cOff + 2u] = static_cast<std::uint8_t>((sumB16 + (sumW16 >> 1u)) / sumW16);
                    }
                    else if (sumW1 > 0u)
                    {
                        dstBleed[cOff + 0u] = static_cast<std::uint8_t>((sumR1 + (sumW1 >> 1u)) / sumW1);
                        dstBleed[cOff + 1u] = static_cast<std::uint8_t>((sumG1 + (sumW1 >> 1u)) / sumW1);
                        dstBleed[cOff + 2u] = static_cast<std::uint8_t>((sumB1 + (sumW1 >> 1u)) / sumW1);
                    }
                }
            }
            mip0RgbaPtr = sMipScratchA.data();
        }

        const bool weightBc3ByAlpha = !preserveZeroAlphaRgb && cutoutOrWhiteMatte &&
            (chosenFormat == DXGI_FORMAT_BC3_UNORM);
        outPayload.encodedBytes.resize(layout.totalUploadBytes);
        encodeMipLevelIntoUploadSlice(
            mip0RgbaPtr,
            layout.mips[0],
            chosenFormat,
            outPayload.encodedBytes.data() + layout.mips[0].uploadOffset,
            weightBc3ByAlpha);

        const std::uint8_t* prevMipPtr = mip0RgbaPtr;
        for (U32 mip = 1u; mip < layout.mipCount; ++mip)
        {
            const auto& prevInfo = layout.mips[mip - 1u];
            const auto& curInfo = layout.mips[mip];
            std::vector<std::uint8_t>& dstMipBuf = ((mip & 1u) != 0u) ? sMipScratchB : sMipScratchA;
            dstMipBuf.resize(static_cast<std::size_t>(curInfo.width) * curInfo.height * 4u);
            downsampleRgba8Mip2x2(
                prevMipPtr,
                prevInfo.width,
                prevInfo.height,
                dstMipBuf.data(),
                curInfo.width,
                curInfo.height,
                hasAlphaMaskPixels,
                preserveZeroAlphaRgb || !cutoutOrWhiteMatte);
            encodeMipLevelIntoUploadSlice(
                dstMipBuf.data(),
                curInfo,
                chosenFormat,
                outPayload.encodedBytes.data() + curInfo.uploadOffset,
                weightBc3ByAlpha);
            prevMipPtr = dstMipBuf.data();
        }
        if (hasAlphaMaskPixels && layout.mipCount > 1u)
        {
            sFas18Telemetry.bcnCutoutMaskCoveragePreservedTotal.fetch_add(1u, std::memory_order_relaxed);
        }
        if (sMipScratchA.capacity() > 4u * 1024u * 1024u)
        {
            std::vector<std::uint8_t>().swap(sMipScratchA);
        }
        if (sMipScratchB.capacity() > 2u * 1024u * 1024u)
        {
            std::vector<std::uint8_t>().swap(sMipScratchB);
        }

        outPayload.textureKey = textureKey;
        outPayload.cappedSrcExtent = cappedSrcExtent;
        outPayload.targetW = targetW;
        outPayload.targetH = targetH;
        outPayload.chosenFormat = chosenFormat;
        outPayload.mipCount = layout.mipCount;
        outPayload.totalGpuBytes = layout.totalGpuBytes;
        outPayload.hasAlphaMaskPixels = hasAlphaMaskPixels;
        outPayload.hasSemiTransparentPixels = hasSemiTransparentPixels;
        outPayload.isFullyTransparentTex = isFullyTransparentTex;
        firedodoCoreTraceWorldTextureGpu(textureKey, "encodeComplete", static_cast<S32>(cappedSrcExtent),
            static_cast<S32>(layout.totalUploadBytes));
        return true;
    }

} // namespace firedodo_d3d12_cutover
