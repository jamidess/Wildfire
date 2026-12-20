// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_eep_and_sky_internal.h
 * @brief EEP sky lighting, display/exposure policy snapshot, and EEP proof helpers (M4a).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_eep_sky_textures.h"
#include "firedodo_world_eep_lighting.h"
#include <array>
#include <bit>
#include <cstddef>
#include <sstream>
#include <string>
#include <tuple>
#include <type_traits>

namespace firedodo_d3d12_scene
{
    bool validNativePbrSkyLightingSurface(const firedodo_native::TerrainLightingParameters& value) noexcept;

    struct WorldEepLightingProof
    {
        U64 revision = 0;
        U64 offered = 0;
        bool supplied = false;
        bool typed = false;
        bool legacyReady = false;
        std::array<U32, 17> beforePolicy{};
    };


    FiredodoWorldEepSkyTextureProof* firedodoSceneGetWorldEepSkyTextureProof() noexcept;
    FiredodoWorldEepLightingReadProof* firedodoSceneGetWorldEepLightingReadProof() noexcept;

    FiredodoWorldEepSkyTextureSource selectWorldEepSkyTextureSource(
        const FiredodoWorldEepLighting* completed, U64 currentRevision, bool forceLegacy) noexcept;

    template<std::size_t Count, typename... Values>
    std::array<U32, Count> worldEepLightingWords(const Values&... values)
    {
        constexpr auto width = []<typename Value>() {
            if constexpr (std::is_arithmetic_v<Value>) return std::size_t{1};
            else return std::tuple_size_v<Value>;
        };
        static_assert((width.template operator()<Values>() + ...) == Count);
        std::array<U32, Count> words;
        std::size_t index = 0;
        const auto scalar = [&](auto value) { words[index++] = std::bit_cast<U32>(value); };
        const auto append = [&](const auto& value) {
            if constexpr (std::is_arithmetic_v<std::remove_cvref_t<decltype(value)>>) scalar(value);
            else for (auto component : value) scalar(component);
        };
        (append(values), ...);
        return words;
    }

    template<std::size_t Count>
    std::string worldEepLightingBits(const std::array<U32, Count>& words)
    {
        std::ostringstream out;
        for (std::size_t index = 0; index < words.size(); ++index)
        {
            if (index != 0) out << ',';
            out << words[index];
        }
        return out.str();
    }


    bool snapshotNativePbrSkyLighting(
        firedodo_native::TerrainLightingParameters& output,
        const FiredodoWorldEepLighting* completed,
        WorldEepLightingProof* proof,
        U64* typedRevision,
        FiredodoWorldEepLightingReadProof* readProof) noexcept;

    bool snapshotNativeDisplayAndExposurePolicy(
        firedodo_d3d12_cutover::CutoverDisplayAndExposurePolicy& output) noexcept;
} // namespace firedodo_d3d12_scene
