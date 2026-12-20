// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Execute the extracted production signature function against deterministic CPU
// settings/hardware fixtures. No OpenGL context or shader compiler is used.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

using S32 = std::int32_t;
using U32 = std::uint32_t;
using F32 = float;

template<class T, class Low, class High>
T llclamp(T value, Low minimum, High maximum)
{
    return std::clamp(value, static_cast<T>(minimum), static_cast<T>(maximum));
}

template<class... Args>
std::string llformat(const char* format, Args... args)
{
    const int count = std::snprintf(nullptr, 0, format, args...);
    if (count < 0) throw std::runtime_error("signature formatting failed");
    std::vector<char> buffer(static_cast<std::size_t>(count) + 1);
    std::snprintf(buffer.data(), buffer.size(), format, args...);
    return std::string(buffer.data(), static_cast<std::size_t>(count));
}

struct Settings
{
    std::map<std::string, double> values{
        {"RenderReflectionsEnabled", 1}, {"LocalTerrainPaintEnabled", 0},
        {"RenderShaderLightingMaxLevel", 3}, {"RenderEnableEmissiveBuffer", 1},
        {"RenderScreenSpaceReflections", 1}, {"RenderMirrors", 0},
        {"RenderReflectionProbeLevel", 3}, {"RenderShadowDetail", 2},
        {"RenderTerrainPBRPlanarSampleCount", 3}, {"RenderTerrainPBRTriplanarBlendFactor", 0.5},
        {"RenderTerrainPBRDetail", 0}, {"RenderGlow", 1}, {"RenderGlowNoise", 1},
        {"RenderDeferredSSAO", 1}, {"RenderAvatarCloth", 1}, {"TerrainPaintBitDepth", 8},
        {"RenderShaderCacheEnabled", 1}
    };
    bool getBOOL(const char* name) const { return values.at(name) != 0; }
    S32 getS32(const char* name) const { return static_cast<S32>(values.at(name)); }
    U32 getU32(const char* name) const { return static_cast<U32>(values.at(name)); }
    F32 getF32(const char* name) const { return static_cast<F32>(values.at(name)); }
} gSavedSettings;

struct GLManager
{
    S32 mGLSLVersionMajor = 4;
    S32 mGLSLVersionMinor = 60;
    F32 mGLVersion = 4.6f;
} gGLManager;
struct LLSkinningUtil { static U32 getMaxJointCount() { return 110; } };
struct LLPipeline { inline static bool sRenderTransparentWater = true; };
constexpr S32 TERRAIN_PBR_DETAIL_MIN = -4;
constexpr S32 TERRAIN_PBR_DETAIL_MAX = 0;

// Both complete functions are copied byte-for-byte from llviewershadermgr.cpp.
#include "shader-config-signature-body.h"

static unsigned checks = 0;
static void require(bool condition, const char* message)
{
    ++checks;
    if (!condition) throw std::runtime_error(message);
}

int main()
{
    try
    {
        const auto enabled = compute_shader_config_signature();
        require(enabled == compute_shader_config_signature(), "unchanged enabled configuration must stay stable");

        gSavedSettings.values.at("RenderShaderCacheEnabled") = 0;
        const auto disabled = compute_shader_config_signature();
        require(disabled != enabled, "cache enabled-to-disabled must invalidate the reload signature");
        require(disabled == compute_shader_config_signature(), "unchanged disabled configuration must stay stable");

        gSavedSettings.values.at("RenderShaderCacheEnabled") = 1;
        const auto enabledAgain = compute_shader_config_signature();
        require(enabledAgain != disabled, "cache disabled-to-enabled must invalidate the reload signature");
        require(enabledAgain == enabled, "restored configuration must recover its original signature");

        gSavedSettings.values.at("RenderShadowDetail") = 1;
        require(compute_shader_config_signature() != enabledAgain, "existing shadow permutations remain represented");
        gSavedSettings.values.at("RenderShadowDetail") = 2;
        require(compute_shader_config_signature() == enabledAgain, "restored existing permutation must stay stable");

        std::cout << "PASS shader config signature CPU=" << checks
                  << " extractedProductionFunctions=2 actualGLExecuted=0 GPUExecuted=0 fullShaderReloadExecuted=0\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL shader config signature CPU=" << checks << " message=" << error.what() << '\n';
        return 1;
    }
}
