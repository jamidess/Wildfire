// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// GL dependency instrumentation, strict native-frontend isolation guard, and
// direct-GL call inventory outside LLRender/LLVertexBuffer/LLRenderTarget.
#pragma once

#include "firedodo_native_frame.h"
#include <array>
#include <cstddef>
#include <cstdint>

namespace firedodo_native
{
enum class NativeGlDependencyCategory : std::uint32_t
{
    None                 = 0u,
    UniformQuery         = 1u << 0, // glGetUniform*, glGetActiveUniform*
    StateBindingQuery    = 1u << 1, // glGetIntegerv, glGetTexParameter*, glGetTexLevelParameter*
    TexturePixelReadback = 1u << 2, // glGetTexImage, glReadPixels
    RenderedTargetImport = 1u << 3, // GL-rendered FBO/probe/atlas/depth import into native
    ShaderProgramBinding = 1u << 4, // glUseProgram / LLGLSLShader::bind for native state extraction
    DirectGlDrawOrState  = 1u << 5, // Raw glDraw*, glBindFramebuffer, glEnable outside LLRender
    LegacyFallback       = 1u << 6, // Silent fallback to GL draw or hybrid interop
    AllCategories        = (1u << 7) - 1u
};

constexpr std::uint32_t nativeGlCategoryMask(NativeGlDependencyCategory category) noexcept
{
    return static_cast<std::uint32_t>(category);
}

enum class NativeGlIsolationCheck
{
    Ready,
    UnexpectedGlDependency,
    InvalidScope,
    IncompleteInventory
};

struct NativeGlViolationRecord
{
    NativeGlDependencyCategory category = NativeGlDependencyCategory::None;
    Id frame = 0;
    Id epoch = 0;
    const char* site = "";
    bool valid() const noexcept
    {
        return category != NativeGlDependencyCategory::None && site && site[0] != '\0';
    }
};

class NativeGlAuditTracker
{
public:
    static constexpr std::size_t categoryCount = 7;

private:
    std::array<std::uint64_t, categoryCount> mCounts{};
    std::uint64_t mUnexpectedViolations = 0;
    NativeGlViolationRecord mFirstViolation{};
    Id mFrame = 0;
    Id mEpoch = 0;
    std::uint32_t mAllowedMask = 0;
    bool mActive = false;
    bool mStrictNative = false;

    static constexpr int bitIndex(NativeGlDependencyCategory category) noexcept
    {
        switch (category)
        {
        case NativeGlDependencyCategory::UniformQuery:         return 0;
        case NativeGlDependencyCategory::StateBindingQuery:    return 1;
        case NativeGlDependencyCategory::TexturePixelReadback: return 2;
        case NativeGlDependencyCategory::RenderedTargetImport: return 3;
        case NativeGlDependencyCategory::ShaderProgramBinding: return 4;
        case NativeGlDependencyCategory::DirectGlDrawOrState:  return 5;
        case NativeGlDependencyCategory::LegacyFallback:       return 6;
        default:                                               return -1;
        }
    }

public:
    void reset() noexcept
    {
        mCounts.fill(0);
        mUnexpectedViolations = 0;
        mFirstViolation = {};
        mFrame = 0;
        mEpoch = 0;
        mAllowedMask = 0;
        mActive = false;
        mStrictNative = false;
    }

    bool beginScope(Id frame, Id epoch, bool strictNative, std::uint32_t allowedMask = 0) noexcept
    {
        if (mActive || !frame || !epoch) return false;
        if (strictNative && allowedMask != 0) return false;
        if (allowedMask & ~nativeGlCategoryMask(NativeGlDependencyCategory::AllCategories)) return false;
        mCounts.fill(0);
        mUnexpectedViolations = 0;
        mFirstViolation = {};
        mFrame = frame;
        mEpoch = epoch;
        mAllowedMask = strictNative ? 0u : allowedMask;
        mStrictNative = strictNative;
        mActive = true;
        return true;
    }

    void endScope() noexcept
    {
        mActive = false;
    }

    bool record(NativeGlDependencyCategory category, const char* site) noexcept
    {
        const int idx = bitIndex(category);
        if (idx < 0 || !site || site[0] == '\0')
        {
            ++mUnexpectedViolations;
            if (!mFirstViolation.valid())
                mFirstViolation = {NativeGlDependencyCategory::DirectGlDrawOrState, mFrame, mEpoch, "invalid-gl-audit-site"};
            return false;
        }
        ++mCounts[static_cast<std::size_t>(idx)];
        const std::uint32_t bit = nativeGlCategoryMask(category);
        if (!mActive || (bit & ~mAllowedMask) != 0u)
        {
            ++mUnexpectedViolations;
            if (!mFirstViolation.valid())
                mFirstViolation = {category, mFrame, mEpoch, site};
            return false;
        }
        return true;
    }

    NativeGlIsolationCheck validateAcceptance() const noexcept
    {
        if (!mActive || !mFrame || !mEpoch) return NativeGlIsolationCheck::InvalidScope;
        if (mUnexpectedViolations != 0) return NativeGlIsolationCheck::UnexpectedGlDependency;
        if (mStrictNative && totalDependencies() != 0) return NativeGlIsolationCheck::UnexpectedGlDependency;
        return NativeGlIsolationCheck::Ready;
    }

    bool active() const noexcept { return mActive; }
    bool strictNative() const noexcept { return mStrictNative; }
    Id frame() const noexcept { return mFrame; }
    Id epoch() const noexcept { return mEpoch; }
    std::uint32_t allowedMask() const noexcept { return mAllowedMask; }
    std::uint64_t unexpectedViolations() const noexcept { return mUnexpectedViolations; }
    const NativeGlViolationRecord& firstViolation() const noexcept { return mFirstViolation; }

    std::uint64_t count(NativeGlDependencyCategory category) const noexcept
    {
        const int idx = bitIndex(category);
        return idx >= 0 ? mCounts[static_cast<std::size_t>(idx)] : 0;
    }

    std::uint64_t totalDependencies() const noexcept
    {
        std::uint64_t sum = 0;
        for (const auto value : mCounts) sum += value;
        return sum;
    }
};

inline NativeGlAuditTracker& threadNativeGlAuditTracker() noexcept
{
    thread_local NativeGlAuditTracker tracker;
    return tracker;
}

class NativeGlIsolationScope
{
    NativeGlAuditTracker* mTracker = nullptr;
    bool mOpened = false;

public:
    NativeGlIsolationScope(NativeGlAuditTracker& tracker, Id frame, Id epoch, bool strictNative = true,
        std::uint32_t allowedMask = 0) noexcept
        : mTracker(&tracker), mOpened(tracker.beginScope(frame, epoch, strictNative, allowedMask))
    {
    }
    NativeGlIsolationScope(const NativeGlIsolationScope&) = delete;
    NativeGlIsolationScope& operator=(const NativeGlIsolationScope&) = delete;
    ~NativeGlIsolationScope() noexcept
    {
        if (mOpened && mTracker) mTracker->endScope();
    }
    bool opened() const noexcept { return mOpened; }
    NativeGlIsolationCheck validate() const noexcept
    {
        return mOpened && mTracker ? mTracker->validateAcceptance() : NativeGlIsolationCheck::InvalidScope;
    }
};

enum class DirectGlDomain : std::uint8_t
{
    CameraMatricesAndViewport = 0,
    MaterialAndSamplerBindings,
    ShaderUniformsAndPermutations,
    RenderTargetFboLifecycle,
    VertexBufferImmediateAndIndexedDraws,
    ReflectionProbeCubeCapture,
    ImpostorAtlasGeneration,
    UiHudScissorAndBlendState,
    Count
};

struct DirectGlCallInventoryEntry
{
    DirectGlDomain domain;
    const char* viewerSourceAnchor;
    const char* legacyGlMechanism;
    const char* nativeFrontendReplacement;
    NativeGlDependencyCategory retiredCategory;
    bool cpuContractReadyInM2;
};

inline const std::array<DirectGlCallInventoryEntry, 8>& directGlCallInventory() noexcept
{
    static constexpr std::array<DirectGlCallInventoryEntry, 8> inventory{{
        {DirectGlDomain::CameraMatricesAndViewport,
         "indra/newview/llviewercamera.cpp, pipeline.cpp",
         "gGLModelView/gGLProjection + glViewport + glGetFloatv",
         "NativeCameraStateContract (CPU-derived view/proj/normal matrices & viewport)",
         NativeGlDependencyCategory::StateBindingQuery, true},
        {DirectGlDomain::MaterialAndSamplerBindings,
         "indra/newview/lldrawpoolmaterials.cpp, lldrawpoolgltfPBR.cpp, llimagegl.cpp",
         "glBindTexture/glTexParameteri/glGetTexLevelParameteriv/glGetTexImage",
         "NativeMaterialStateContract + NativeAssetCache (versioned CPU/D3D12 asset & sampler descriptors)",
         NativeGlDependencyCategory::TexturePixelReadback, true},
        {DirectGlDomain::ShaderUniformsAndPermutations,
         "indra/llrender/llglslshader.cpp, indra/newview/llviewershadermgr.cpp",
         "glUseProgram/glUniform*/glGetUniformfv/glGetUniformiv",
         "NativeShaderStateContract + NativePipelineCache (CPU uniform packet & keyed D3D12 PSO/RootSig)",
         NativeGlDependencyCategory::UniformQuery, true},
        {DirectGlDomain::RenderTargetFboLifecycle,
         "indra/llrender/llrendertarget.cpp, indra/newview/pipeline.cpp",
         "glBindFramebuffer/glFramebufferTexture2D/glClear/glBlitFramebuffer",
         "NativeRenderTargetContract + NativeBackendPassDesc (D3D12 RTV/DSV & explicit barriers)",
         NativeGlDependencyCategory::DirectGlDrawOrState, true},
        {DirectGlDomain::VertexBufferImmediateAndIndexedDraws,
         "indra/llrender/llvertexbuffer.cpp, llrender.cpp",
         "glBindVertexArray/glBufferSubData/glDrawElements/glDrawArrays",
         "NativeVertexBufferContract + NativeResourceArena (D3D12 VBV/IBV & fenced upload/CBV rings)",
         NativeGlDependencyCategory::DirectGlDrawOrState, true},
        {DirectGlDomain::ReflectionProbeCubeCapture,
         "indra/newview/llreflectionmapmanager.cpp, firedodo_render_bridge.cpp",
         "GL cubemap FBO pass + glGetUniform*",
         "NativeReflectionProbeProducer + NativeSceneProbeSelection (complete native probe publications)",
         NativeGlDependencyCategory::RenderedTargetImport, true},
        {DirectGlDomain::ImpostorAtlasGeneration,
         "indra/newview/llvoavatar.cpp, firedodo_render_bridge.cpp",
         "GL impostor FBO target + GL texture atlas",
         "NativeImpostorAtlas + NativeImpostorCache (native D3D12 atlas producer & cache lease)",
         NativeGlDependencyCategory::RenderedTargetImport, true},
        {DirectGlDomain::UiHudScissorAndBlendState,
         "indra/newview/llviewerdisplay.cpp, indra/llrender/llrender.cpp",
         "gGL.begin/end + glScissor + glBlendFuncSeparate + gUIProgram",
         "NativeRenderStateContract + NativeUiDrawCommand (CPU UI batch list & D3D12 2D UI PSO)",
         NativeGlDependencyCategory::ShaderProgramBinding, true}
    }};
    return inventory;
}

inline NativeGlIsolationCheck validateDirectGlCallInventory() noexcept
{
    const auto& inv = directGlCallInventory();
    if (inv.size() != static_cast<std::size_t>(DirectGlDomain::Count))
        return NativeGlIsolationCheck::IncompleteInventory;
    for (std::size_t i = 0; i < inv.size(); ++i)
    {
        const auto& entry = inv[i];
        if (static_cast<std::size_t>(entry.domain) != i ||
            !entry.viewerSourceAnchor || entry.viewerSourceAnchor[0] == '\0' ||
            !entry.legacyGlMechanism || entry.legacyGlMechanism[0] == '\0' ||
            !entry.nativeFrontendReplacement || entry.nativeFrontendReplacement[0] == '\0' ||
            entry.retiredCategory == NativeGlDependencyCategory::None ||
            !entry.cpuContractReadyInM2)
            return NativeGlIsolationCheck::IncompleteInventory;
    }
    return NativeGlIsolationCheck::Ready;
}
}
