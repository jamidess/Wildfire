// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * Standalone diagnostic-image storage for native regression readbacks.
 *
 * Input is tightly packed, top-down RGBA binary32, such as an already retired
 * CloudReadback::copyRgba32f result. This helper performs no GPU work, imports,
 * gamma conversion, tone mapping, alpha compositing, or reference comparison.
 * RGB is clamped to [0,1] and rounded to the nearest byte (ties upward). Alpha
 * must be finite but is discarded by the explicitly opaque 24-bit BMP format.
 */
#ifndef FIREDODO_NATIVE_REGRESSION_ARTIFACTS_H
#define FIREDODO_NATIVE_REGRESSION_ARTIFACTS_H

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

namespace firedodo_native
{
inline constexpr std::uint64_t nativeRegressionBmpMaxBytes = 256ull * 1024ull * 1024ull;

namespace native_regression_artifacts_detail
{
inline bool fail(std::string* diagnostic, const char* reason) noexcept
{
    if (diagnostic)
    {
        try { *diagnostic = reason; }
        catch (...) {}
    }
    return false;
}

inline void succeeded(std::string* diagnostic) noexcept
{
    if (diagnostic)
    {
        try { diagnostic->clear(); }
        catch (...) {}
    }
}

struct BmpLayout
{
    std::uint32_t rowBytes = 0;
    std::uint32_t pixelBytes = 0;
    std::uint32_t fileBytes = 0;
    std::size_t rgbaFloatCount = 0;
};

// All size admission precedes allocation or access to caller-owned pixels.
inline bool layout(std::uint32_t width, std::uint32_t height,
                   BmpLayout& output, std::string* diagnostic) noexcept
{
    constexpr std::uint64_t headerBytes = 54;
    constexpr auto signedDimensionMax = static_cast<std::uint32_t>((std::numeric_limits<std::int32_t>::max)());
    if (width == 0 || height == 0 || width > signedDimensionMax || height > signedDimensionMax)
        return fail(diagnostic, "native-regression-bmp-invalid-extent");

    const std::uint64_t rowBytes = (std::uint64_t(width) * 3ull + 3ull) & ~3ull;
    if (rowBytes > nativeRegressionBmpMaxBytes - headerBytes ||
        std::uint64_t(height) > (nativeRegressionBmpMaxBytes - headerBytes) / rowBytes)
        return fail(diagnostic, "native-regression-bmp-output-too-large");

    const std::uint64_t pixelBytes = rowBytes * std::uint64_t(height);
    const std::uint64_t floatCount = std::uint64_t(width) * std::uint64_t(height) * 4ull;
    if (floatCount > (std::numeric_limits<std::size_t>::max)())
        return fail(diagnostic, "native-regression-bmp-input-count-overflow");

    BmpLayout candidate;
    candidate.rowBytes = static_cast<std::uint32_t>(rowBytes);
    candidate.pixelBytes = static_cast<std::uint32_t>(pixelBytes);
    candidate.fileBytes = static_cast<std::uint32_t>(headerBytes + pixelBytes);
    candidate.rgbaFloatCount = static_cast<std::size_t>(floatCount);
    output = candidate;
    return true;
}

inline void u16(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint16_t value) noexcept
{
    bytes[at] = static_cast<std::uint8_t>(value);
    bytes[at + 1] = static_cast<std::uint8_t>(value >> 8);
}

inline void u32(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint32_t value) noexcept
{
    for (unsigned part = 0; part != 4; ++part)
        bytes[at + part] = static_cast<std::uint8_t>(value >> (part * 8));
}

inline std::uint8_t channel(float value) noexcept
{
    if (value <= 0.f) return 0;
    if (value >= 1.f) return 255;
    return static_cast<std::uint8_t>(std::floor(static_cast<double>(value) * 255.0 + .5));
}
} // namespace native_regression_artifacts_detail

// On any failure, output bytes remain unchanged. The exact RGBA count and all
// four finite channels are required; there is no implicit stride or row flip.
inline bool encodeNativeRegressionBmp(std::uint32_t width, std::uint32_t height,
                                      const float* rgba, std::size_t rgbaFloatCount,
                                      std::vector<std::uint8_t>& output,
                                      std::string* diagnostic = nullptr) noexcept
{
    namespace detail = native_regression_artifacts_detail;
    detail::BmpLayout admitted;
    if (!detail::layout(width, height, admitted, diagnostic)) return false;
    if (!rgba || rgbaFloatCount != admitted.rgbaFloatCount)
        return detail::fail(diagnostic, "native-regression-bmp-invalid-rgba-count");
    for (std::size_t at = 0; at != rgbaFloatCount; ++at)
        if (!std::isfinite(rgba[at]))
            return detail::fail(diagnostic, "native-regression-bmp-nonfinite-rgba");

    try
    {
        std::vector<std::uint8_t> bytes(admitted.fileBytes, 0);
        bytes[0] = 'B'; bytes[1] = 'M';
        detail::u32(bytes, 2, admitted.fileBytes);
        detail::u32(bytes, 10, 54);
        detail::u32(bytes, 14, 40); // BITMAPINFOHEADER.
        detail::u32(bytes, 18, width);
        detail::u32(bytes, 22, 0u - height); // Signed, negative height: top-down.
        detail::u16(bytes, 26, 1);
        detail::u16(bytes, 28, 24);
        detail::u32(bytes, 34, admitted.pixelBytes); // BI_RGB; all other fields zero.

        for (std::uint32_t y = 0; y != height; ++y)
        {
            const auto row = std::size_t(54) + std::size_t(y) * admitted.rowBytes;
            const auto source = std::size_t(y) * width * 4;
            for (std::uint32_t x = 0; x != width; ++x)
            {
                const auto from = source + std::size_t(x) * 4;
                const auto to = row + std::size_t(x) * 3;
                bytes[to] = detail::channel(rgba[from + 2]);
                bytes[to + 1] = detail::channel(rgba[from + 1]);
                bytes[to + 2] = detail::channel(rgba[from]);
            }
        }
        output.swap(bytes);
        detail::succeeded(diagnostic);
        return true;
    }
    catch (...)
    {
        return detail::fail(diagnostic, "native-regression-bmp-encoding-allocation-failed");
    }
}

// The caller chooses a controlled diagnostic path. No directory is created.
// Encoding completes before opening the file; a valid write replaces that file.
// A storage failure may leave a partial file and must be reported by the caller.
inline bool writeNativeRegressionBmp(const std::filesystem::path& path,
                                     std::uint32_t width, std::uint32_t height,
                                     const float* rgba, std::size_t rgbaFloatCount,
                                     std::string* diagnostic = nullptr) noexcept
{
    namespace detail = native_regression_artifacts_detail;
    if (path.empty()) return detail::fail(diagnostic, "native-regression-bmp-empty-path");
    std::vector<std::uint8_t> bytes;
    if (!encodeNativeRegressionBmp(width, height, rgba, rgbaFloatCount, bytes, diagnostic)) return false;
    try
    {
        std::ofstream stream(path, std::ios::binary | std::ios::trunc);
        if (!stream) return detail::fail(diagnostic, "native-regression-bmp-open-failed");
        stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!stream) return detail::fail(diagnostic, "native-regression-bmp-write-failed");
        stream.flush();
        if (!stream) return detail::fail(diagnostic, "native-regression-bmp-flush-failed");
        stream.close();
        if (stream.fail()) return detail::fail(diagnostic, "native-regression-bmp-close-failed");
        detail::succeeded(diagnostic);
        return true;
    }
    catch (...)
    {
        return detail::fail(diagnostic, "native-regression-bmp-file-exception");
    }
}
} // namespace firedodo_native
#endif // FIREDODO_NATIVE_REGRESSION_ARTIFACTS_H
