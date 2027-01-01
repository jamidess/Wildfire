// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_color_lut.h
 * @brief Clean-room Adobe .cube 3D LUT parser, discovery, and thread-safe color grading snapshot.
 */

#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace firedodo_color_lut
{
    static constexpr std::uint32_t kMinLut3DSize = 2u;
    static constexpr std::uint32_t kMaxLut3DSize = 65u;
    static constexpr std::uint64_t kMaxCubeFileBytes = 32ull * 1024ull * 1024ull;

    struct ParsedColorLut3D
    {
        std::string title;
        std::string sourcePath;
        std::uint32_t size = 0u;
        std::array<float, 3> domainMin{0.0f, 0.0f, 0.0f};
        std::array<float, 3> domainMax{1.0f, 1.0f, 1.0f};
        // Packed IEEE-754 binary16 RGBA (R fastest, then G, then B), matching D3D12 Texture3D layout.
        std::vector<std::uint16_t> rgba16f;

        bool valid() const noexcept
        {
            if (size < kMinLut3DSize || size > kMaxLut3DSize)
            {
                return false;
            }
            const std::size_t expected =
                static_cast<std::size_t>(size) *
                static_cast<std::size_t>(size) *
                static_cast<std::size_t>(size) * 4u;
            return rgba16f.size() == expected;
        }
    };

    struct ColorLutEntry
    {
        std::string id;          // Stored in RenderColorLutName (bare filename e.g. "GoldenHour.cube")
        std::string displayName; // Human-friendly UI label
        std::string fullPath;    // Resolved on-disk path
        bool isUserLut = false;
    };

    struct ColorGradeSnapshot
    {
        float temperature = 0.0f; // [-1, 1] cool <-> warm
        float tint = 0.0f;        // [-1, 1] green <-> magenta
        float contrast = 1.0f;    // [0.5, 1.5] mid-gray pivot contrast
        float saturation = 1.0f;  // [0.0, 2.0] global saturation
        float vibrance = 0.0f;    // [-1, 1] adaptive low-chroma boost
        float lutStrength = 0.0f; // [0.0, 1.0] 3D LUT blend weight
        std::uint64_t lutRevision = 0u;
        std::shared_ptr<const ParsedColorLut3D> lut;

        bool hasActiveColorGrade() const noexcept
        {
            return (std::fabs(temperature) > 1e-4f) ||
                   (std::fabs(tint) > 1e-4f) ||
                   (std::fabs(contrast - 1.0f) > 1e-4f) ||
                   (std::fabs(saturation - 1.0f) > 1e-4f) ||
                   (std::fabs(vibrance) > 1e-4f);
        }

        bool hasActiveLut() const noexcept
        {
            return lut && lut->valid() && (lutStrength > 1e-4f);
        }

        bool isAnyActive() const noexcept
        {
            return hasActiveColorGrade() || hasActiveLut();
        }
    };

    // Exact IEEE-754 float32 <-> float16 conversion (clamps non-finite / overflow safely for GPU LUTs).
    std::uint16_t floatToHalf(float value) noexcept;
    float halfToFloat(std::uint16_t h) noexcept;

    // Clean-room parser for Adobe .cube 3D LUT text/files.
    bool parseAdobeCubeText(
        std::string_view text,
        ParsedColorLut3D& outLut,
        std::string* outError = nullptr);

    bool parseAdobeCubeFile(
        const std::string& filePath,
        ParsedColorLut3D& outLut,
        std::string* outError = nullptr);

    bool isSafeLutFileName(std::string_view name) noexcept;
    std::string formatLutDisplayName(std::string_view filename, bool isUserLut);

    // Discovers built-in and user .cube files (user folder overrides built-in on matching filename).
    std::vector<ColorLutEntry> discoverColorLuts(
        const std::string& appLutsDir,
        const std::string& userLutsDir);

    // Resolves a stored RenderColorLutName to an existing .cube file path, or empty string if absent/invalid.
    std::string resolveColorLutPath(
        std::string_view lutName,
        const std::string& appLutsDir,
        const std::string& userLutsDir);

    // Main-thread update & thread-safe render-thread consumption.
    void updateAndPublishColorGradeSnapshot(
        std::string_view lutName,
        const std::string& appLutsDir,
        const std::string& userLutsDir,
        float lutStrength,
        float temperature,
        float tint,
        float contrast,
        float saturation,
        float vibrance,
        bool forceReload = false);

    ColorGradeSnapshot consumeColorGradeSnapshot();
    void invalidateCachedLutReload() noexcept;
    void resetColorGradeSnapshotForTests();
} // namespace firedodo_color_lut
