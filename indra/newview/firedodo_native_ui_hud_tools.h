// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Firedodo Native D3D12 M6 — UI, HUD, World Overlays, GPU Picking, RTT Previews & Snapshots.
// Provides the complete zero-GL native D3D12 UI/HUD/tools architecture built on top of
// M2 (NativeFrontendState, NativeAssetCache, NativeResourceArena, NativePipelineCache, NativeGlIsolation),
// M3 (NativeSceneProfiles, NativeFrontendBackend),
// M4 (NativeContinuousWorldRenderer), and
// M5 (NativeTemporalMotionGpuExecutor).
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>

#include "firedodo_native_session.h"
#include "firedodo_native_gl_isolation.h"
#include "firedodo_native_frontend_state.h"
#include "firedodo_native_asset_cache.h"
#include "firedodo_native_resource_arena.h"
#include "firedodo_native_pso_cache.h"
#include "firedodo_native_shader_cache.h"
#include "firedodo_native_scene_profiles.h"
#include "firedodo_native_temporal_motion.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace firedodo_native
{

// ============================================================================
// 1. M6 UI / HUD / Tools Feature Inventory & Zero-GL Contract
// ============================================================================
enum class NativeUiFeatureCategory : std::uint8_t
{
    LoginAndErrorRecoveryScreen = 0,
    MenusFloatersAndNineSliceWidgets = 1,
    TextGlyphAtlasAndInputControls = 2,
    HierarchicalClipScissorAndBlendStack = 3,
    WebMediaAndCefSurfaceContract = 4,
    HudAttachmentsAndMinimapOverlay = 5,
    WorldLabelsAndDepthTestedNameTags = 6,
    ParcelSelectionEditGizmoAndNavmeshOverlay = 7,
    GpuPickingAndIdQueryPass = 8,
    RenderToTexturePreviewTools = 9,
    NativeSnapshotCaptureTool = 10,
    Count = 11
};

inline constexpr std::uint32_t nativeUiFeatureBit(NativeUiFeatureCategory cat) noexcept
{
    return (static_cast<std::uint8_t>(cat) < static_cast<std::uint8_t>(NativeUiFeatureCategory::Count))
        ? (1u << static_cast<std::uint32_t>(cat))
        : 0u;
}

inline constexpr std::uint32_t kAllNativeUiFeaturesMask =
    (1u << static_cast<std::uint32_t>(NativeUiFeatureCategory::Count)) - 1u;

inline constexpr const char* nativeUiFeatureCategoryName(NativeUiFeatureCategory cat) noexcept
{
    switch (cat)
    {
    case NativeUiFeatureCategory::LoginAndErrorRecoveryScreen:
        return "LoginAndErrorRecoveryScreen";
    case NativeUiFeatureCategory::MenusFloatersAndNineSliceWidgets:
        return "MenusFloatersAndNineSliceWidgets";
    case NativeUiFeatureCategory::TextGlyphAtlasAndInputControls:
        return "TextGlyphAtlasAndInputControls";
    case NativeUiFeatureCategory::HierarchicalClipScissorAndBlendStack:
        return "HierarchicalClipScissorAndBlendStack";
    case NativeUiFeatureCategory::WebMediaAndCefSurfaceContract:
        return "WebMediaAndCefSurfaceContract";
    case NativeUiFeatureCategory::HudAttachmentsAndMinimapOverlay:
        return "HudAttachmentsAndMinimapOverlay";
    case NativeUiFeatureCategory::WorldLabelsAndDepthTestedNameTags:
        return "WorldLabelsAndDepthTestedNameTags";
    case NativeUiFeatureCategory::ParcelSelectionEditGizmoAndNavmeshOverlay:
        return "ParcelSelectionEditGizmoAndNavmeshOverlay";
    case NativeUiFeatureCategory::GpuPickingAndIdQueryPass:
        return "GpuPickingAndIdQueryPass";
    case NativeUiFeatureCategory::RenderToTexturePreviewTools:
        return "RenderToTexturePreviewTools";
    case NativeUiFeatureCategory::NativeSnapshotCaptureTool:
        return "NativeSnapshotCaptureTool";
    default:
        return "UnknownUiFeatureCategory";
    }
}

struct NativeUiFeatureInventoryEntry
{
    NativeUiFeatureCategory category = NativeUiFeatureCategory::LoginAndErrorRecoveryScreen;
    const char* viewerSourceAnchor = "";
    const char* legacyGlMechanism = "";
    const char* nativeD3D12Replacement = "";
    NativeGlDependencyCategory retiredGlCategory = NativeGlDependencyCategory::None;
    bool zeroGlDependencyReadyInM6 = false;
};

inline const std::array<NativeUiFeatureInventoryEntry, 11>& m6UiFeatureInventory() noexcept
{
    static constexpr std::array<NativeUiFeatureInventoryEntry, 11> kInventory{{
        {NativeUiFeatureCategory::LoginAndErrorRecoveryScreen,
         "indra/newview/llviewerdisplay.cpp, llstartup.cpp, llprogressview.cpp",
         "OpenGL 2D progress screen + modal error dialog requiring active GL context",
         "NativeLoginAndErrorRecoveryContract (standalone D3D12 login, progress bar & non-freezing recovery banner)",
         NativeGlDependencyCategory::DirectGlDrawOrState,
         true},
        {NativeUiFeatureCategory::MenusFloatersAndNineSliceWidgets,
         "indra/llui/llfloater.cpp, llmenugl.cpp, llbutton.cpp, llpanel.cpp, llscrollbar.cpp",
         "gGL.begin(LLRender::TRIANGLES) immediate-mode 9-slice & widget quad submission",
         "NativeNineSlicePanelContract + NativeUiWidgetContract (D3D12 post-upscale output-space UI batches)",
         NativeGlDependencyCategory::DirectGlDrawOrState,
         true},
        {NativeUiFeatureCategory::TextGlyphAtlasAndInputControls,
         "indra/llrender/llfontgl.cpp, llfontbitmapcache.cpp, indra/llui/lllineeditor.cpp",
         "GL_ALPHA/GL_RGBA glyph subimage uploads + immediate-mode caret/selection quads",
         "NativeGlyphAtlasManager + NativeTextInputControlContract (versioned GPU glyph atlas SRV + DPI quads)",
         NativeGlDependencyCategory::TexturePixelReadback,
         true},
        {NativeUiFeatureCategory::HierarchicalClipScissorAndBlendStack,
         "indra/llrender/llrender.cpp, llui.cpp (LLLocalClipRect / glScissor / glBlendFuncSeparate)",
         "glScissor + GL_SCISSOR_TEST + glBlendFunc state mutations",
         "NativeUiClipScissorStack + NativeUiBlendMode (intersected D3D12 RSSetScissorRects + keyed PSOs)",
         NativeGlDependencyCategory::StateBindingQuery,
         true},
        {NativeUiFeatureCategory::WebMediaAndCefSurfaceContract,
         "indra/newview/llviewermedia.cpp, llmediactrl.cpp, llpluginprocessparent.cpp",
         "glTexSubImage2D with GL_BGRA / GL_UNPACK_ROW_LENGTH on CEF/media PBOs",
         "NativeWebMediaSurfaceProducer (BGRA8/RGBA8 pitch-aligned & Y-flip fenced upload into NativeAssetCache)",
         NativeGlDependencyCategory::DirectGlDrawOrState,
         true},
        {NativeUiFeatureCategory::HudAttachmentsAndMinimapOverlay,
         "indra/newview/llhudrender.cpp, llnetmap.cpp, llfloaterworldmap.cpp, pipeline.cpp",
         "renderHUDAttachments ortho GL matrices + immediate-mode minimap radar markers",
         "NativeHudAttachmentDraw + NativeMinimapOverlayContract (orthographic D3D12 HUD & radar pass)",
         NativeGlDependencyCategory::DirectGlDrawOrState,
         true},
        {NativeUiFeatureCategory::WorldLabelsAndDepthTestedNameTags,
         "indra/newview/llhudtext.cpp, llhudnametag.cpp, llviewercamera.cpp",
         "3D-to-2D gluProject + GL depth-buffer occlusion testing for avatar name tags",
         "NativeWorldNameTagContract (CPU camera projection + D3D12 R32_FLOAT world depth SRV occlusion shader)",
         NativeGlDependencyCategory::StateBindingQuery,
         true},
        {NativeUiFeatureCategory::ParcelSelectionEditGizmoAndNavmeshOverlay,
         "indra/newview/llmanip.cpp, llmaniptranslate.cpp, llselectmgr.cpp, llviewerparceloverlay.cpp",
         "Immediate-mode GL lines/triangles against world depth buffer before UI pass",
         "NativeWorldOverlayDrawContract (render-space D3D12 gizmo/parcel/navmesh pass against hardware D32_FLOAT DSV)",
         NativeGlDependencyCategory::DirectGlDrawOrState,
         true},
        {NativeUiFeatureCategory::GpuPickingAndIdQueryPass,
         "indra/newview/lltoolpie.cpp, llviewerwindow.cpp (rawPick / glReadPixels)",
         "Offscreen GL pick FBO + synchronous glReadPixels(cursorX, cursorY, 1, 1)",
         "NativeGpuPickingQuery + R32G32B32A32_UINT D3D12 picking pass with fenced 1x1 CopyTextureRegion readback",
         NativeGlDependencyCategory::TexturePixelReadback,
         true},
        {NativeUiFeatureCategory::RenderToTexturePreviewTools,
         "indra/newview/llpreviewtexture.cpp, llfloateravatar.cpp, llvisualparamhint.cpp",
         "LLRenderTarget GL FBO preview bound via glBindTexture in UI floater",
         "NativeRttPreviewPassContract + NativeAssetCache::registerGpuOnlyRenderedTexture GPU-direct SRV publication",
         NativeGlDependencyCategory::RenderedTargetImport,
         true},
        {NativeUiFeatureCategory::NativeSnapshotCaptureTool,
         "indra/newview/llfloatersnapshot.cpp, llviewerwindow.cpp (rawSnapshot / glReadPixels)",
         "glReadPixels from backbuffer or temporary GL FBO for WorldOnly / HUD / UI snapshots",
         "NativeSnapshotCaptureMode (WorldOnlyNoUi, WorldPlusWorldOverlaysAndHud, FullCompositeWithUi GPU stage captures)",
         NativeGlDependencyCategory::TexturePixelReadback,
         true}
    }};
    return kInventory;
}

inline NativeGlIsolationCheck validateM6UiFeatureInventory() noexcept
{
    const auto& inv = m6UiFeatureInventory();
    std::uint32_t seenMask = 0u;
    for (std::size_t i = 0; i < inv.size(); ++i)
    {
        const auto& e = inv[i];
        if (static_cast<std::size_t>(e.category) != i)
            return NativeGlIsolationCheck::IncompleteInventory;
        if (!e.viewerSourceAnchor || e.viewerSourceAnchor[0] == '\0' ||
            !e.legacyGlMechanism || e.legacyGlMechanism[0] == '\0' ||
            !e.nativeD3D12Replacement || e.nativeD3D12Replacement[0] == '\0' ||
            e.retiredGlCategory == NativeGlDependencyCategory::None ||
            !e.zeroGlDependencyReadyInM6)
        {
            return NativeGlIsolationCheck::IncompleteInventory;
        }
        seenMask |= nativeUiFeatureBit(e.category);
    }
    return (seenMask == kAllNativeUiFeaturesMask)
        ? NativeGlIsolationCheck::Ready
        : NativeGlIsolationCheck::IncompleteInventory;
}

// ============================================================================
// 2. Explicit Pass Ordering & Blend / Clip / Scissor / DPI Contracts
// ============================================================================
enum class NativeUiPassOrderStage : std::uint8_t
{
    OffscreenRenderToTexturePreviews = 0,
    WorldSceneRenderAtRenderExtent = 1,
    WorldTemporalUpscaleAndTonemap = 2,
    SnapshotCaptureWorldOnly = 3,
    WorldBoundOverlaysAtRenderExtent = 4,
    WorldLabelsAndHudAtOutputExtent = 5,
    SnapshotCaptureWorldPlusHud = 6,
    ScreenSpaceUiCompositionAtOutput = 7,
    SnapshotCaptureFullComposite = 8,
    GpuPickingIdAndDepthPass = 9,
    Count = 10
};

inline constexpr const char* nativeUiPassOrderStageName(NativeUiPassOrderStage stage) noexcept
{
    switch (stage)
    {
    case NativeUiPassOrderStage::OffscreenRenderToTexturePreviews:
        return "OffscreenRenderToTexturePreviews";
    case NativeUiPassOrderStage::WorldSceneRenderAtRenderExtent:
        return "WorldSceneRenderAtRenderExtent";
    case NativeUiPassOrderStage::WorldTemporalUpscaleAndTonemap:
        return "WorldTemporalUpscaleAndTonemap";
    case NativeUiPassOrderStage::SnapshotCaptureWorldOnly:
        return "SnapshotCaptureWorldOnly";
    case NativeUiPassOrderStage::WorldBoundOverlaysAtRenderExtent:
        return "WorldBoundOverlaysAtRenderExtent";
    case NativeUiPassOrderStage::WorldLabelsAndHudAtOutputExtent:
        return "WorldLabelsAndHudAtOutputExtent";
    case NativeUiPassOrderStage::SnapshotCaptureWorldPlusHud:
        return "SnapshotCaptureWorldPlusHud";
    case NativeUiPassOrderStage::ScreenSpaceUiCompositionAtOutput:
        return "ScreenSpaceUiCompositionAtOutput";
    case NativeUiPassOrderStage::SnapshotCaptureFullComposite:
        return "SnapshotCaptureFullComposite";
    case NativeUiPassOrderStage::GpuPickingIdAndDepthPass:
        return "GpuPickingIdAndDepthPass";
    default:
        return "UnknownUiPassOrderStage";
    }
}

enum class NativeUiBlendMode : std::uint8_t
{
    Opaque = 0,
    AlphaBlendStraight = 1,
    AlphaBlendPremultiplied = 2,
    AdditiveHighlight = 3
};

inline constexpr const char* nativeUiBlendModeName(NativeUiBlendMode mode) noexcept
{
    switch (mode)
    {
    case NativeUiBlendMode::Opaque: return "Opaque";
    case NativeUiBlendMode::AlphaBlendStraight: return "AlphaBlendStraight";
    case NativeUiBlendMode::AlphaBlendPremultiplied: return "AlphaBlendPremultiplied";
    case NativeUiBlendMode::AdditiveHighlight: return "AdditiveHighlight";
    }
    return "UnknownUiBlendMode";
}

struct NativeUiClipRect
{
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;

    constexpr int width() const noexcept { return (right > left) ? (right - left) : 0; }
    constexpr int height() const noexcept { return (bottom > top) ? (bottom - top) : 0; }
    constexpr bool empty() const noexcept { return right <= left || bottom <= top; }

    constexpr D3D12_RECT toD3D12Rect() const noexcept
    {
        return D3D12_RECT{
            static_cast<LONG>(left),
            static_cast<LONG>(top),
            static_cast<LONG>(right),
            static_cast<LONG>(bottom)};
    }

    static constexpr NativeUiClipRect intersect(
        const NativeUiClipRect& a,
        const NativeUiClipRect& b) noexcept
    {
        const int l = (a.left > b.left) ? a.left : b.left;
        const int t = (a.top > b.top) ? a.top : b.top;
        const int r = (a.right < b.right) ? a.right : b.right;
        const int bt = (a.bottom < b.bottom) ? a.bottom : b.bottom;
        if (r <= l || bt <= t)
            return NativeUiClipRect{l, t, l, t};
        return NativeUiClipRect{l, t, r, bt};
    }
};

class NativeUiClipScissorStack
{
    Extent mOutputExtent{128, 72};
    float mDpiScale = 1.0f;
    std::vector<NativeUiClipRect> mStack;
    std::uint32_t mZeroAreaRejections = 0;

public:
    NativeUiClipScissorStack() = default;

    bool beginFrame(Extent outputExtent, float dpiScale = 1.0f) noexcept
    {
        if (!outputExtent.valid() || !std::isfinite(dpiScale) || dpiScale < 1.0f || dpiScale > 2.0f)
            return false;
        mOutputExtent = outputExtent;
        mDpiScale = dpiScale;
        mStack.clear();
        mStack.push_back(NativeUiClipRect{
            0, 0,
            static_cast<int>(outputExtent.width),
            static_cast<int>(outputExtent.height)});
        mZeroAreaRejections = 0;
        return true;
    }

    float dpiScale() const noexcept { return mDpiScale; }
    Extent outputExtent() const noexcept { return mOutputExtent; }
    std::size_t depth() const noexcept { return mStack.size(); }
    std::uint32_t zeroAreaRejections() const noexcept { return mZeroAreaRejections; }

    NativeUiClipRect currentClipRect() const noexcept
    {
        if (mStack.empty())
            return NativeUiClipRect{0, 0, 0, 0};
        return mStack.back();
    }

    bool shouldCullDraws() const noexcept
    {
        return mStack.empty() || mStack.back().empty();
    }

    NativeUiClipRect scaleLogicalRectToOutputPixels(
        float logicalX,
        float logicalY,
        float logicalWidth,
        float logicalHeight) const noexcept
    {
        if (!std::isfinite(logicalX) || !std::isfinite(logicalY) ||
            !std::isfinite(logicalWidth) || !std::isfinite(logicalHeight) ||
            logicalWidth <= 0.0f || logicalHeight <= 0.0f)
        {
            return NativeUiClipRect{0, 0, 0, 0};
        }
        const int l = static_cast<int>(std::lround(logicalX * mDpiScale));
        const int t = static_cast<int>(std::lround(logicalY * mDpiScale));
        const int r = static_cast<int>(std::lround((logicalX + logicalWidth) * mDpiScale));
        const int b = static_cast<int>(std::lround((logicalY + logicalHeight) * mDpiScale));
        return NativeUiClipRect{l, t, r, b};
    }

    bool pushClipRectLogical(
        float logicalX,
        float logicalY,
        float logicalWidth,
        float logicalHeight)
    {
        const NativeUiClipRect scaled = scaleLogicalRectToOutputPixels(
            logicalX, logicalY, logicalWidth, logicalHeight);
        return pushClipRectOutputPixels(scaled);
    }

    bool pushClipRect(
        float logicalX,
        float logicalY,
        float logicalWidth,
        float logicalHeight)
    {
        return pushClipRectLogical(logicalX, logicalY, logicalWidth, logicalHeight);
    }

    bool pushClipRect(const NativeUiClipRect& logicalRect)
    {
        return pushClipRectLogical(
            static_cast<float>(logicalRect.left),
            static_cast<float>(logicalRect.top),
            static_cast<float>(logicalRect.width()),
            static_cast<float>(logicalRect.height()));
    }

    bool pushClipRectOutputPixels(const NativeUiClipRect& childRect)
    {
        const NativeUiClipRect parent = currentClipRect();
        const NativeUiClipRect root{
            0, 0,
            static_cast<int>(mOutputExtent.width),
            static_cast<int>(mOutputExtent.height)};
        const NativeUiClipRect clampedChild = NativeUiClipRect::intersect(childRect, root);
        const NativeUiClipRect intersected = NativeUiClipRect::intersect(parent, clampedChild);
        mStack.push_back(intersected);
        if (intersected.empty())
        {
            ++mZeroAreaRejections;
            return false;
        }
        return true;
    }

    bool popClipRect() noexcept
    {
        if (mStack.size() <= 1u)
            return false;
        mStack.pop_back();
        return true;
    }
};

// ============================================================================
// 3. GPU Glyph Atlas & Text / Input Control Contracts
// ============================================================================
struct NativeM6UiVertex
{
    float positionPx[2]{0.0f, 0.0f};
    float uv[2]{0.0f, 0.0f};
    float color[4]{1.0f, 1.0f, 1.0f, 1.0f};
};

class NativeGlyphAtlasManager
{
public:
    static constexpr Id kDefaultAtlasAssetId = 880001u;
    static constexpr std::uint32_t kAtlasWidth = 128u;
    static constexpr std::uint32_t kAtlasHeight = 64u;
    static constexpr std::uint32_t kCellWidth = 8u;
    static constexpr std::uint32_t kCellHeight = 10u;
    static constexpr std::uint32_t kColumns = 16u;
    static constexpr std::uint32_t kRows = 6u;

private:
    Id mAtlasAssetId = kDefaultAtlasAssetId;
    std::uint64_t mRevision = 1u;
    std::vector<std::uint8_t> mRgbaBytes;

    // Crisp 6x8 bitmap rows for printable ASCII characters
    static std::array<std::uint8_t, 8> glyphRowsForChar(char c) noexcept
    {
        if (c >= 'a' && c <= 'z')
            c = static_cast<char>(c - 'a' + 'A');
        switch (c)
        {
        case 'A': return {0x18, 0x24, 0x42, 0x7E, 0x42, 0x42, 0x42, 0x00};
        case 'B': return {0x7C, 0x42, 0x42, 0x7C, 0x42, 0x42, 0x7C, 0x00};
        case 'C': return {0x3C, 0x42, 0x40, 0x40, 0x40, 0x42, 0x3C, 0x00};
        case 'D': return {0x78, 0x44, 0x42, 0x42, 0x42, 0x44, 0x78, 0x00};
        case 'E': return {0x7E, 0x40, 0x40, 0x7C, 0x40, 0x40, 0x7E, 0x00};
        case 'F': return {0x7E, 0x40, 0x40, 0x7C, 0x40, 0x40, 0x40, 0x00};
        case 'G': return {0x3C, 0x42, 0x40, 0x4E, 0x42, 0x42, 0x3C, 0x00};
        case 'H': return {0x42, 0x42, 0x42, 0x7E, 0x42, 0x42, 0x42, 0x00};
        case 'I': return {0x3E, 0x08, 0x08, 0x08, 0x08, 0x08, 0x3E, 0x00};
        case 'J': return {0x1E, 0x04, 0x04, 0x04, 0x44, 0x44, 0x38, 0x00};
        case 'K': return {0x42, 0x44, 0x48, 0x70, 0x48, 0x44, 0x42, 0x00};
        case 'L': return {0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x7E, 0x00};
        case 'M': return {0x42, 0x66, 0x5A, 0x42, 0x42, 0x42, 0x42, 0x00};
        case 'N': return {0x42, 0x62, 0x52, 0x4A, 0x46, 0x42, 0x42, 0x00};
        case 'O': return {0x3C, 0x42, 0x42, 0x42, 0x42, 0x42, 0x3C, 0x00};
        case 'P': return {0x7C, 0x42, 0x42, 0x7C, 0x40, 0x40, 0x40, 0x00};
        case 'Q': return {0x3C, 0x42, 0x42, 0x42, 0x4A, 0x44, 0x3A, 0x00};
        case 'R': return {0x7C, 0x42, 0x42, 0x7C, 0x48, 0x44, 0x42, 0x00};
        case 'S': return {0x3C, 0x42, 0x40, 0x3C, 0x02, 0x42, 0x3C, 0x00};
        case 'T': return {0x7F, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x00};
        case 'U': return {0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x3C, 0x00};
        case 'V': return {0x42, 0x42, 0x42, 0x42, 0x24, 0x24, 0x18, 0x00};
        case 'W': return {0x42, 0x42, 0x42, 0x42, 0x5A, 0x66, 0x42, 0x00};
        case 'X': return {0x42, 0x24, 0x18, 0x18, 0x18, 0x24, 0x42, 0x00};
        case 'Y': return {0x41, 0x22, 0x14, 0x08, 0x08, 0x08, 0x08, 0x00};
        case 'Z': return {0x7E, 0x04, 0x08, 0x10, 0x20, 0x40, 0x7E, 0x00};
        case '0': return {0x3C, 0x46, 0x4A, 0x52, 0x62, 0x42, 0x3C, 0x00};
        case '1': return {0x08, 0x18, 0x28, 0x08, 0x08, 0x08, 0x3E, 0x00};
        case '2': return {0x3C, 0x42, 0x02, 0x1C, 0x20, 0x40, 0x7E, 0x00};
        case '3': return {0x3C, 0x42, 0x02, 0x1C, 0x02, 0x42, 0x3C, 0x00};
        case '4': return {0x0C, 0x14, 0x24, 0x44, 0x7E, 0x04, 0x04, 0x00};
        case '5': return {0x7E, 0x40, 0x7C, 0x02, 0x02, 0x42, 0x3C, 0x00};
        case '6': return {0x3C, 0x40, 0x40, 0x7C, 0x42, 0x42, 0x3C, 0x00};
        case '7': return {0x7E, 0x02, 0x04, 0x08, 0x10, 0x10, 0x10, 0x00};
        case '8': return {0x3C, 0x42, 0x42, 0x3C, 0x42, 0x42, 0x3C, 0x00};
        case '9': return {0x3C, 0x42, 0x42, 0x3E, 0x02, 0x02, 0x3C, 0x00};
        case '-': return {0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x00, 0x00};
        case ':': return {0x00, 0x18, 0x18, 0x00, 0x18, 0x18, 0x00, 0x00};
        case '.': return {0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x18, 0x00};
        case '/': return {0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x00, 0x00};
        case '_': return {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x7E, 0x00};
        case ' ': return {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
        default:  return {0x7E, 0x42, 0x5A, 0x5A, 0x5A, 0x42, 0x7E, 0x00};
        }
    }

public:
    NativeGlyphAtlasManager()
    {
        rebuildAtlasPixels();
    }

    void rebuildAtlasPixels()
    {
        mRgbaBytes.assign(static_cast<std::size_t>(kAtlasWidth) * kAtlasHeight * 4u, 0u);
        for (std::uint32_t ascii = 32u; ascii < 128u; ++ascii)
        {
            const std::uint32_t glyphIdx = ascii - 32u;
            const std::uint32_t col = glyphIdx % kColumns;
            const std::uint32_t row = glyphIdx / kColumns;
            if (row >= kRows) continue;

            const auto bits = glyphRowsForChar(static_cast<char>(ascii));
            const std::uint32_t baseX = col * kCellWidth;
            const std::uint32_t baseY = row * kCellHeight;

            for (std::uint32_t y = 0; y < kCellHeight; ++y)
            {
                const std::uint8_t rowMask = (y >= 1u && y <= 8u) ? bits[y - 1u] : 0u;
                for (std::uint32_t x = 0; x < kCellWidth; ++x)
                {
                    const bool stroke = (rowMask & (1u << (7u - x))) != 0u;
                    const std::size_t dstIdx =
                        (static_cast<std::size_t>(baseY + y) * kAtlasWidth + (baseX + x)) * 4u;
                    mRgbaBytes[dstIdx + 0] = 255u;
                    mRgbaBytes[dstIdx + 1] = 255u;
                    mRgbaBytes[dstIdx + 2] = 255u;
                    mRgbaBytes[dstIdx + 3] = stroke ? 255u : 0u;
                }
            }
        }
    }

    // Dynamically registers/updates a custom glyph cell and bumps the monotonic atlas revision
    void updateCustomGlyphBlock(char asciiChar, std::uint8_t fillMask = 0x7Eu)
    {
        const std::uint32_t ascii = static_cast<std::uint8_t>(asciiChar);
        if (ascii < 32u || ascii >= 128u) return;
        const std::uint32_t glyphIdx = ascii - 32u;
        const std::uint32_t col = glyphIdx % kColumns;
        const std::uint32_t row = glyphIdx / kColumns;
        const std::uint32_t baseX = col * kCellWidth;
        const std::uint32_t baseY = row * kCellHeight;

        for (std::uint32_t y = 1u; y < kCellHeight - 1u; ++y)
        {
            for (std::uint32_t x = 0; x < kCellWidth; ++x)
            {
                const bool on = (fillMask & (1u << (7u - x))) != 0u;
                const std::size_t dstIdx =
                    (static_cast<std::size_t>(baseY + y) * kAtlasWidth + (baseX + x)) * 4u;
                mRgbaBytes[dstIdx + 0] = 255u;
                mRgbaBytes[dstIdx + 1] = 255u;
                mRgbaBytes[dstIdx + 2] = 255u;
                mRgbaBytes[dstIdx + 3] = on ? 255u : 0u;
            }
        }
        ++mRevision;
    }

    Id atlasAssetId() const noexcept { return mAtlasAssetId; }
    std::uint64_t revision() const noexcept { return mRevision; }

    SkyTextureSnapshot makeTextureSnapshot() const
    {
        SkyTextureSnapshot snap{};
        snap.resource = mAtlasAssetId;
        snap.revision = mRevision;
        snap.role = SkyTextureRole::StarBloom;
        snap.format = SkyTextureFormat::LinearRGBA8;
        snap.u = SkyTextureWrap::Clamp;
        snap.v = SkyTextureWrap::Clamp;
        snap.filter = SkyTextureFilter::Point;
        snap.lastMip = 0u;
        SkyTextureMip mip0{};
        mip0.width = kAtlasWidth;
        mip0.height = kAtlasHeight;
        mip0.bytes = mRgbaBytes;
        snap.mips = {std::move(mip0)};
        return snap;
    }

    static void getGlyphUvRect(
        char c,
        float& outU0,
        float& outV0,
        float& outU1,
        float& outV1) noexcept
    {
        std::uint32_t ascii = static_cast<std::uint8_t>(c);
        if (ascii < 32u || ascii >= 128u) ascii = 63u; // '?'
        const std::uint32_t glyphIdx = ascii - 32u;
        const std::uint32_t col = glyphIdx % kColumns;
        const std::uint32_t row = glyphIdx / kColumns;
        outU0 = static_cast<float>(col * kCellWidth) / static_cast<float>(kAtlasWidth);
        outV0 = static_cast<float>(row * kCellHeight) / static_cast<float>(kAtlasHeight);
        outU1 = static_cast<float>((col + 1u) * kCellWidth) / static_cast<float>(kAtlasWidth);
        outV1 = static_cast<float>((row + 1u) * kCellHeight) / static_cast<float>(kAtlasHeight);
    }

    static void appendTextQuadsOutputPx(
        const std::string& text,
        float startOutputX,
        float startOutputY,
        float glyphScale,
        const std::array<float, 4>& color,
        std::vector<NativeM6UiVertex>& inOutVertices,
        std::vector<std::uint16_t>& inOutIndices)
    {
        const float charW = std::max(1.0f, std::round(static_cast<float>(kCellWidth) * glyphScale));
        const float charH = std::max(1.0f, std::round(static_cast<float>(kCellHeight) * glyphScale));
        float cursorX = std::round(startOutputX);
        const float topY = std::round(startOutputY);

        for (char c : text)
        {
            if (c == ' ')
            {
                cursorX += charW;
                continue;
            }
            float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
            getGlyphUvRect(c, u0, v0, u1, v1);

            const std::uint16_t baseIdx = static_cast<std::uint16_t>(inOutVertices.size());
            inOutVertices.push_back({{cursorX, topY}, {u0, v0}, {color[0], color[1], color[2], color[3]}});
            inOutVertices.push_back({{cursorX + charW, topY}, {u1, v0}, {color[0], color[1], color[2], color[3]}});
            inOutVertices.push_back({{cursorX + charW, topY + charH}, {u1, v1}, {color[0], color[1], color[2], color[3]}});
            inOutVertices.push_back({{cursorX, topY + charH}, {u0, v1}, {color[0], color[1], color[2], color[3]}});

            inOutIndices.push_back(baseIdx + 0u);
            inOutIndices.push_back(baseIdx + 1u);
            inOutIndices.push_back(baseIdx + 2u);
            inOutIndices.push_back(baseIdx + 0u);
            inOutIndices.push_back(baseIdx + 2u);
            inOutIndices.push_back(baseIdx + 3u);

            cursorX += charW;
        }
    }
};

using NativeUiGlyphAtlas = NativeGlyphAtlasManager;

struct NativeTextRunContract
{
    Id widgetId = 0;
    float logicalX = 0.0f;
    float logicalY = 0.0f;
    float fontScale = 1.0f;
    std::string text;
    std::array<float, 4> color{1.0f, 1.0f, 1.0f, 1.0f};
    bool hasCustomClip = false;
    NativeUiClipRect customLogicalClip{};
};

struct NativeTextInputControlContract
{
    Id widgetId = 0;
    float logicalX = 0.0f;
    float logicalY = 0.0f;
    float logicalWidth = 100.0f;
    float logicalHeight = 16.0f;
    std::string text;
    std::uint32_t selectionStartChar = 0;
    std::uint32_t selectionEndChar = 0;
    std::uint32_t caretCharIndex = 0;
    bool focused = true;
    float caretBlinkPeriodSeconds = 1.0f;
    float elapsedSeconds = 0.0f;
    std::array<float, 4> backgroundColor{0.10f, 0.12f, 0.16f, 1.0f};
    std::array<float, 4> borderColor{0.45f, 0.65f, 0.95f, 1.0f};
    std::array<float, 4> selectionHighlightColor{0.20f, 0.50f, 0.90f, 0.85f};
    std::array<float, 4> textColor{0.96f, 0.98f, 1.00f, 1.0f};
    std::array<float, 4> caretColor{1.00f, 0.92f, 0.25f, 1.0f};

    bool isCaretVisibleThisFrame() const noexcept
    {
        if (!focused || caretBlinkPeriodSeconds <= 0.0f || !std::isfinite(elapsedSeconds))
            return false;
        const float phase = std::fmod(std::max(0.0f, elapsedSeconds), caretBlinkPeriodSeconds);
        return phase < (0.5f * caretBlinkPeriodSeconds);
    }

    bool hasActiveSelection() const noexcept
    {
        return selectionEndChar > selectionStartChar;
    }
};

// ============================================================================
// 4. Menus, Floaters, Buttons, Checkboxes, Scrollbars & 9-Slice Panels
// ============================================================================
enum class NativeUiWidgetKind : std::uint8_t
{
    MainMenuBar = 0,
    StatusBar = 1,
    FloaterWindow = 2,
    PushButton = 3,
    Checkbox = 4,
    Scrollbar = 5,
    NineSlicePanel = 6,
    MediaSurfaceQuad = 7,
    RttPreviewQuad = 8,
    ErrorRecoveryBanner = 9
};

struct NativeNineSliceBorderContract
{
    float borderThicknessPx = 1.0f;
    std::array<float, 4> borderColor{0.90f, 0.95f, 1.00f, 1.0f};
    std::array<float, 4> interiorFillColor{0.14f, 0.17f, 0.22f, 0.92f};

    static void appendNineSliceQuadsOutputPx(
        float x0,
        float y0,
        float width,
        float height,
        float borderPx,
        const std::array<float, 4>& borderCol,
        const std::array<float, 4>& fillCol,
        std::vector<NativeM6UiVertex>& inOutVertices,
        std::vector<std::uint16_t>& inOutIndices)
    {
        const float rx0 = std::round(x0);
        const float ry0 = std::round(y0);
        const float rx3 = std::round(x0 + width);
        const float ry3 = std::round(y0 + height);
        const float b = std::max(1.0f, std::round(borderPx));
        const float rx1 = std::min(rx0 + b, rx3);
        const float ry1 = std::min(ry0 + b, ry3);
        const float rx2 = std::max(rx1, rx3 - b);
        const float ry2 = std::max(ry1, ry3 - b);

        auto addQuad = [&](float qx0, float qy0, float qx1, float qy1, const std::array<float, 4>& c)
        {
            if (qx1 <= qx0 || qy1 <= qy0) return;
            const std::uint16_t base = static_cast<std::uint16_t>(inOutVertices.size());
            inOutVertices.push_back({{qx0, qy0}, {0.0f, 0.0f}, {c[0], c[1], c[2], c[3]}});
            inOutVertices.push_back({{qx1, qy0}, {1.0f, 0.0f}, {c[0], c[1], c[2], c[3]}});
            inOutVertices.push_back({{qx1, qy1}, {1.0f, 1.0f}, {c[0], c[1], c[2], c[3]}});
            inOutVertices.push_back({{qx0, qy1}, {0.0f, 1.0f}, {c[0], c[1], c[2], c[3]}});
            inOutIndices.push_back(base + 0u);
            inOutIndices.push_back(base + 1u);
            inOutIndices.push_back(base + 2u);
            inOutIndices.push_back(base + 0u);
            inOutIndices.push_back(base + 2u);
            inOutIndices.push_back(base + 3u);
        };

        // Center slice
        addQuad(rx1, ry1, rx2, ry2, fillCol);
        // 4 corner slices + 4 edge slices (exact borderPx thickness)
        addQuad(rx0, ry0, rx1, ry1, borderCol);
        addQuad(rx1, ry0, rx2, ry1, borderCol);
        addQuad(rx2, ry0, rx3, ry1, borderCol);
        addQuad(rx0, ry1, rx1, ry2, borderCol);
        addQuad(rx2, ry1, rx3, ry2, borderCol);
        addQuad(rx0, ry2, rx1, ry3, borderCol);
        addQuad(rx1, ry2, rx2, ry3, borderCol);
        addQuad(rx2, ry2, rx3, ry3, borderCol);
    }
};

using NativeNineSlicePanelContract = NativeNineSliceBorderContract;

struct NativeUiWidgetContract
{
    Id widgetId = 0;
    Id subWidgetId = 0;
    NativeUiWidgetKind kind = NativeUiWidgetKind::FloaterWindow;
    NativeUiBlendMode blendMode = NativeUiBlendMode::AlphaBlendStraight;
    float logicalX = 0.0f;
    float logicalY = 0.0f;
    float logicalWidth = 64.0f;
    float logicalHeight = 32.0f;
    bool useNineSlice = true;
    NativeNineSliceBorderContract nineSlice{};
    std::array<float, 4> solidOrTintColor{1.0f, 1.0f, 1.0f, 1.0f};
    Id textureAssetId = 0;
    std::uint64_t textureRevision = 1;
    std::string labelText;
    std::array<float, 4> labelColor{1.0f, 1.0f, 1.0f, 1.0f};
    bool hasParentClip = false;
    NativeUiClipRect parentLogicalClip{};
    bool hasChildClip = false;
    NativeUiClipRect childLogicalClip{};
    bool pickable = true;
};

struct NativeLoginAndErrorRecoveryContract
{
    bool loginScreenActive = false;
    bool worldActive = true;
    bool errorRecoveryBannerActive = false;
    float progressFraction = 0.65f;
    std::string loginTitle = "FIREDODO D3D12 LOGIN";
    std::string errorBannerText = "REGION RECOVERY ACTIVE";
    Id errorBannerWidgetId = 9901u;
    Id retryButtonWidgetId = 9902u;
    std::array<float, 4> loginClearColor{0.05f, 0.07f, 0.12f, 1.0f};
    std::array<float, 4> loginPanelFillColor{0.12f, 0.16f, 0.24f, 1.0f};
    std::array<float, 4> loginPanelBorderColor{0.40f, 0.72f, 0.98f, 1.0f};
    std::array<float, 4> progressFillColor{0.18f, 0.82f, 0.52f, 1.0f};
    std::array<float, 4> errorBannerColor{0.88f, 0.16f, 0.18f, 1.0f};
};

// ============================================================================
// 5. Web / Media / CEF Dynamic Texture Producer Contract
// ============================================================================
enum class NativeCefMediaFormat : std::uint8_t
{
    BGRA8_UNORM = 0,
    RGBA8_UNORM = 1
};

struct NativeWebMediaFramePacket
{
    Id mediaAssetId = 0;
    std::uint64_t frameRevision = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t sourceRowPitchBytes = 0;
    NativeCefMediaFormat format = NativeCefMediaFormat::BGRA8_UNORM;
    bool flipVertical = false;
    std::vector<std::uint8_t> pixelBytes;

    bool valid() const noexcept
    {
        if (!mediaAssetId || !frameRevision || !width || !height ||
            width > 8192u || height > 8192u)
            return false;
        const std::uint32_t minPitch = width * 4u;
        if (sourceRowPitchBytes < minPitch)
            return false;
        const std::size_t requiredBytes =
            static_cast<std::size_t>(height - 1u) * sourceRowPitchBytes + minPitch;
        return pixelBytes.size() >= requiredBytes;
    }
};

class NativeWebMediaSurfaceProducer
{
    std::unordered_map<Id, std::uint64_t> mLastProducerRevision;
    std::uint64_t mUploadedFramesCount = 0;
    std::uint64_t mRejectedNonMonotonicCount = 0;

public:
    HRESULT submitMediaFrameToAssetCache(
        const NativeWebMediaFramePacket& packet,
        std::uint64_t consumerFenceValue,
        NativeAssetCache& assetCache,
        NativeCachedTextureLease& outLease)
    {
        outLease = {};
        if (!packet.valid() || !consumerFenceValue)
            return E_INVALIDARG;

        const auto it = mLastProducerRevision.find(packet.mediaAssetId);
        if (it != mLastProducerRevision.end() && packet.frameRevision <= it->second)
        {
            ++mRejectedNonMonotonicCount;
            return E_INVALIDARG;
        }

        // Convert pitch-padded BGRA8/RGBA8 (+ optional vertical flip) to tight RGBA8 mip
        SkyTextureMip mip0{};
        mip0.width = packet.width;
        mip0.height = packet.height;
        mip0.bytes.resize(static_cast<std::size_t>(packet.width) * packet.height * 4u);

        for (std::uint32_t dstY = 0; dstY < packet.height; ++dstY)
        {
            const std::uint32_t srcY = packet.flipVertical
                ? (packet.height - 1u - dstY)
                : dstY;
            const std::uint8_t* srcRow =
                packet.pixelBytes.data() + static_cast<std::size_t>(srcY) * packet.sourceRowPitchBytes;
            std::uint8_t* dstRow =
                mip0.bytes.data() + static_cast<std::size_t>(dstY) * packet.width * 4u;

            for (std::uint32_t x = 0; x < packet.width; ++x)
            {
                const std::uint8_t c0 = srcRow[x * 4u + 0u];
                const std::uint8_t c1 = srcRow[x * 4u + 1u];
                const std::uint8_t c2 = srcRow[x * 4u + 2u];
                const std::uint8_t c3 = srcRow[x * 4u + 3u];
                if (packet.format == NativeCefMediaFormat::BGRA8_UNORM)
                {
                    dstRow[x * 4u + 0u] = c2; // R
                    dstRow[x * 4u + 1u] = c1; // G
                    dstRow[x * 4u + 2u] = c0; // B
                    dstRow[x * 4u + 3u] = c3; // A
                }
                else
                {
                    dstRow[x * 4u + 0u] = c0;
                    dstRow[x * 4u + 1u] = c1;
                    dstRow[x * 4u + 2u] = c2;
                    dstRow[x * 4u + 3u] = c3;
                }
            }
        }

        SkyTextureSnapshot snap{};
        snap.resource = packet.mediaAssetId;
        snap.revision = packet.frameRevision;
        snap.role = SkyTextureRole::Environment;
        snap.format = SkyTextureFormat::LinearRGBA8;
        snap.u = SkyTextureWrap::Clamp;
        snap.v = SkyTextureWrap::Clamp;
        snap.filter = SkyTextureFilter::Point;
        snap.lastMip = 0u;
        snap.mips = {std::move(mip0)};

        HRESULT hr = assetCache.acquireTexture(snap, consumerFenceValue, outLease);
        if (SUCCEEDED(hr))
        {
            mLastProducerRevision[packet.mediaAssetId] = packet.frameRevision;
            ++mUploadedFramesCount;
        }
        return hr;
    }

    std::uint64_t uploadedFramesCount() const noexcept { return mUploadedFramesCount; }
    std::uint64_t rejectedNonMonotonicCount() const noexcept { return mRejectedNonMonotonicCount; }
};

using NativeCefMediaSurfaceProducer = NativeWebMediaSurfaceProducer;

// ============================================================================
// 6. HUD Attachments, Minimap Overlay, Depth-Tested World Labels & World Gizmos
// ============================================================================
struct NativeHudAttachmentDraw
{
    Id attachmentId = 0;
    float logicalX = 0.0f;
    float logicalY = 0.0f;
    float logicalWidth = 32.0f;
    float logicalHeight = 18.0f;
    std::array<float, 4> color{0.18f, 0.86f, 0.54f, 1.0f};
    std::string labelText;
    bool pickable = true;
};

struct NativeMinimapRadarMarker
{
    std::array<float, 2> relativeOffsetMeters{0.0f, 0.0f};
    std::array<float, 4> markerColor{0.25f, 1.0f, 0.35f, 1.0f};
};

struct NativeMinimapOverlayContract
{
    bool enabled = false;
    Id widgetId = 6601u;
    float logicalX = 6.0f;
    float logicalY = 6.0f;
    float logicalSize = 28.0f;
    float rangeMeters = 64.0f;
    std::array<float, 4> terrainBgColor{0.10f, 0.32f, 0.20f, 0.95f};
    std::array<float, 4> parcelBorderColor{0.96f, 0.80f, 0.20f, 1.0f};
    std::array<float, 4> frustumConeColor{0.35f, 0.78f, 1.00f, 0.65f};
    std::vector<NativeMinimapRadarMarker> avatarMarkers;
};

struct NativeWorldNameTagContract
{
    Id entityId = 0;
    Id widgetId = 0;
    std::array<float, 3> worldAnchorPos{0.0f, 0.0f, 0.5f};
    float logicalWidth = 36.0f;
    float logicalHeight = 12.0f;
    std::string nameText = "Avatar";
    std::array<float, 4> badgeColor{0.15f, 0.55f, 0.95f, 0.90f};
    std::array<float, 4> textColor{1.0f, 1.0f, 1.0f, 1.0f};
    float occludedAlphaMultiplier = 0.15f;
    float depthBias = 0.002f;
};

inline bool projectWorldAnchorToOutputScreen(
    const std::array<float, 3>& worldPos,
    const std::array<float, 16>& unjitteredViewProj,
    Extent outputExtent,
    float& outScreenX,
    float& outScreenY,
    float& outScreenUvX,
    float& outScreenUvY,
    float& outNdcDepth) noexcept
{
    if (!outputExtent.valid()) return false;
    float clip[4]{};
    for (int j = 0; j < 4; ++j)
    {
        clip[j] = worldPos[0] * unjitteredViewProj[0 * 4 + j] +
                  worldPos[1] * unjitteredViewProj[1 * 4 + j] +
                  worldPos[2] * unjitteredViewProj[2 * 4 + j] +
                  1.0f * unjitteredViewProj[3 * 4 + j];
    }
    if (!std::isfinite(clip[3]) || clip[3] <= 1e-5f)
        return false;
    const float invW = 1.0f / clip[3];
    const float ndcX = clip[0] * invW;
    const float ndcY = clip[1] * invW;
    const float ndcZ = clip[2] * invW;
    if (!std::isfinite(ndcX) || !std::isfinite(ndcY) || !std::isfinite(ndcZ) ||
        ndcX < -1.0f || ndcX > 1.0f ||
        ndcY < -1.0f || ndcY > 1.0f ||
        ndcZ < 0.0f || ndcZ > 1.0f)
    {
        return false;
    }

    outScreenUvX = std::clamp(ndcX * 0.5f + 0.5f, 0.0f, 1.0f);
    outScreenUvY = std::clamp(-ndcY * 0.5f + 0.5f, 0.0f, 1.0f);
    outScreenX = outScreenUvX * static_cast<float>(outputExtent.width);
    outScreenY = outScreenUvY * static_cast<float>(outputExtent.height);
    outNdcDepth = ndcZ;
    return true;
}

enum class NativeWorldOverlayPrimitiveKind : std::uint8_t
{
    TranslateGizmoAxisX = 0,
    TranslateGizmoAxisY = 1,
    TranslateGizmoAxisZ = 2,
    RotateGizmoRing = 3,
    ScaleGizmoHandle = 4,
    SelectionOutlineBox = 5,
    ParcelBoundaryLine = 6,
    NavmeshTriangleOverlay = 7,
    DebugWorldPrimitive = 8
};

struct NativeWorldOverlayDrawContract
{
    Id objectId = 0;
    Id gizmoAxisOrSubPartId = 0;
    NativeWorldOverlayPrimitiveKind kind = NativeWorldOverlayPrimitiveKind::TranslateGizmoAxisX;
    std::array<float, 16> worldMatrix = makeIdentityMatrix4();
    std::array<float, 4> color{1.0f, 0.2f, 0.2f, 1.0f};
    bool depthTestAgainstWorld = true;
    bool pickable = true;
    std::vector<NativeTemporalMotionVertex> vertices;
    std::vector<std::uint16_t> indices;
};

// ============================================================================
// 7. GPU Picking, Render-to-Texture Previews & 3-Mode Native Snapshots
// ============================================================================
enum class NativePickedDomain : std::uint32_t
{
    None = 0u,
    WorldObject = 1u,
    WorldGizmoOrOverlay = 2u,
    HudAttachment = 3u,
    UiWidget = 4u
};

inline constexpr const char* nativePickedDomainName(NativePickedDomain d) noexcept
{
    switch (d)
    {
    case NativePickedDomain::None: return "None";
    case NativePickedDomain::WorldObject: return "WorldObject";
    case NativePickedDomain::WorldGizmoOrOverlay: return "WorldGizmoOrOverlay";
    case NativePickedDomain::HudAttachment: return "HudAttachment";
    case NativePickedDomain::UiWidget: return "UiWidget";
    }
    return "UnknownPickedDomain";
}

struct NativeGpuPickingQuery
{
    std::uint32_t cursorOutputX = 0;
    std::uint32_t cursorOutputY = 0;
};

struct NativeGpuPickingResult
{
    bool validPick = false;
    std::uint32_t cursorOutputX = 0;
    std::uint32_t cursorOutputY = 0;
    NativePickedDomain domain = NativePickedDomain::None;
    std::uint32_t primaryId = 0;
    std::uint32_t subPartId = 0;
    float normalizedDepth = 1.0f;
};

enum class NativeRttPreviewKind : std::uint8_t
{
    AvatarPreview = 0,
    ObjectBuildPreview = 1,
    MaterialPreview = 2,
    InventoryThumbnail = 3
};

struct NativeRttPreviewPassContract
{
    static constexpr std::uint32_t kMaxRttPreviewDimension = 4096u;

    NativeRttPreviewKind kind = NativeRttPreviewKind::AvatarPreview;
    Id publishedAssetId = 0;
    std::uint64_t publishedRevision = 1;
    Extent extent{64, 64};
    std::array<float, 4> clearColor{0.06f, 0.10f, 0.16f, 1.0f};
    std::array<float, 16> viewMatrix = makeIdentityMatrix4();
    std::array<float, 16> projMatrix = makeIdentityMatrix4();
    std::vector<NativeTemporalMotionDrawCommand> previewDraws;
    bool publishWithMetadataSnapshot = false;

    bool valid() const noexcept
    {
        return publishedAssetId != 0 && publishedRevision != 0 &&
               extent.width > 0 && extent.height > 0 &&
               extent.width <= kMaxRttPreviewDimension &&
               extent.height <= kMaxRttPreviewDimension;
    }
};

enum class NativeSnapshotCaptureMode : std::uint8_t
{
    WorldOnlyNoUi = 0,
    WorldPlusWorldOverlaysAndHud = 1,
    FullCompositeWithUi = 2
};

inline constexpr const char* nativeSnapshotCaptureModeName(NativeSnapshotCaptureMode mode) noexcept
{
    switch (mode)
    {
    case NativeSnapshotCaptureMode::WorldOnlyNoUi:
        return "WorldOnlyNoUi";
    case NativeSnapshotCaptureMode::WorldPlusWorldOverlaysAndHud:
        return "WorldPlusWorldOverlaysAndHud";
    case NativeSnapshotCaptureMode::FullCompositeWithUi:
        return "FullCompositeWithUi";
    }
    return "UnknownSnapshotCaptureMode";
}

struct NativeSnapshotCaptureOutput
{
    NativeSnapshotCaptureMode mode = NativeSnapshotCaptureMode::FullCompositeWithUi;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> rgba8Pixels;
    std::uint32_t worldPixelCount = 0;
    std::uint32_t worldOverlayAndHudPixelCount = 0;
    std::uint32_t uiFloaterPixelCount = 0;
    std::uint32_t rttPreviewPixelCount = 0;
};

enum class NativeReadbackPacingMode : std::uint8_t
{
    SynchronousImmediate = 0,
    AsyncRingBufferedThreeSlot = 1
};

using AsyncRingBufferedReadbackMode = NativeReadbackPacingMode;

inline constexpr const char* nativeReadbackPacingModeName(NativeReadbackPacingMode mode) noexcept
{
    switch (mode)
    {
    case NativeReadbackPacingMode::SynchronousImmediate:
        return "SynchronousImmediate";
    case NativeReadbackPacingMode::AsyncRingBufferedThreeSlot:
        return "AsyncRingBufferedThreeSlot";
    }
    return "UnknownReadbackPacingMode";
}

struct NativeM6FramePacket
{
    Id frameNumber = 1;
    Id deviceEpoch = 1;
    float dpiScale = 1.0f;
    float dtSeconds = 1.0f / 60.0f;
    float targetExposure = 1.0f;
    float targetGlowEnergy = 0.2f;
    Reset explicitReset = Reset::None;
    NativeReadbackPacingMode readbackPacingMode = NativeReadbackPacingMode::SynchronousImmediate;

    NativeLoginAndErrorRecoveryContract loginAndRecovery{};
    std::array<float, 16> worldView = makeIdentityMatrix4();
    std::array<float, 16> worldProj = makeIdentityMatrix4();
    std::array<float, 3> cameraOrigin{0.0f, 0.0f, 0.0f};
    std::array<float, 3> cameraForward{0.0f, 0.0f, 1.0f};

    std::vector<NativeRttPreviewPassContract> rttPreviews;
    std::vector<NativeTemporalMotionDrawCommand> worldDraws;
    std::vector<NativeWorldOverlayDrawContract> worldOverlays;
    std::vector<NativeWorldNameTagContract> worldNameTags;
    std::vector<NativeHudAttachmentDraw> hudAttachments;
    NativeMinimapOverlayContract minimap{};
    std::vector<NativeUiWidgetContract> uiWidgets;
    std::vector<NativeUiDrawCommand> frontendUiDraws;
    std::vector<NativeTextRunContract> textRuns;
    std::vector<NativeTextInputControlContract> textInputs;
    std::vector<NativeGpuPickingQuery> pickingQueries;
    std::vector<NativeSnapshotCaptureMode> requestedSnapshots;
};

struct NativeM6FrameReceipt
{
    Id frameNumber = 0;
    Id reservationId = 0;
    Id m6ConsumerReservationId = 0;
    std::uint64_t m6ArenaFenceValue = 0;
    Extent renderExtent{};
    Extent outputExtent{};
    float dpiScale = 1.0f;
    std::uint32_t activeUiFeatureMask = 0u;
    std::vector<NativeUiPassOrderStage> executedStages;

    NativeReadbackPacingMode readbackPacingMode = NativeReadbackPacingMode::SynchronousImmediate;
    std::uint32_t midFrameGpuDrainsPerTick = 0;
    std::uint32_t writeReadbackRingSlot = 0;
    std::uint32_t retiredReadbackRingSlot = 0;
    Id resolvedReadbackSourceFrameNumber = 0;
    bool readbackResolvedFromRetiredSlot = false;
    bool readbackWarmupFallbackUsed = false;

    NativeTemporalMotionFrameReceipt worldTemporalReceipt{};
    std::uint32_t rttPreviewsRendered = 0;
    std::uint32_t rttGpuDirectPublications = 0;
    std::uint32_t worldOverlayDrawsRecorded = 0;
    std::uint32_t worldNameTagsRecorded = 0;
    std::vector<float> evaluatedNameTagEffectiveAlphas;
    std::uint32_t hudDrawsRecorded = 0;
    std::uint32_t uiDrawsRecorded = 0;
    std::uint32_t zeroAreaClipRejections = 0;

    std::vector<NativeGpuPickingResult> pickingResults;
    std::vector<NativeSnapshotCaptureOutput> capturedSnapshots;

    std::uint64_t glTotalDependencies = 0;
    std::uint64_t glUnexpectedViolations = 0;
};

// ============================================================================
// 8. HLSL Shaders for M6 Offscreen RTT, World Overlays, Post-Upscale UI/HUD,
//    Depth-Tested Name Tags, Snapshot Stages & GPU ID Picking
// ============================================================================
inline constexpr const char* kM6RttPreviewShaderHlsl = R"(
cbuffer RttPreviewCb : register(b0)
{
    row_major float4x4 uViewProj;
    row_major float4x4 uWorld;
    float4 uBaseColor;
};

struct VSIn
{
    float3 pos     : POSITION;
    float3 normal  : NORMAL;
    float2 uv      : TEXCOORD0;
    float4 color   : COLOR0;
    float4 weights : BLENDWEIGHT0;
};

struct PSIn
{
    float4 svPos  : SV_POSITION;
    float3 normal : NORMAL;
    float4 color  : COLOR0;
};

PSIn VSMain(VSIn input)
{
    PSIn o;
    float4 wp = mul(float4(input.pos, 1.0f), uWorld);
    o.svPos = mul(wp, uViewProj);
    o.normal = normalize(mul(float4(input.normal, 0.0f), uWorld).xyz);
    o.color = input.color * uBaseColor;
    return o;
}

float4 PSMain(PSIn input) : SV_Target0
{
    float3 L = normalize(float3(0.35f, 0.65f, -0.65f));
    float ndotl = saturate(dot(normalize(input.normal), L)) * 0.65f + 0.35f;
    return float4(saturate(input.color.rgb * ndotl), saturate(input.color.a));
}
)";

inline constexpr const char* kM6WorldBoundOverlayShaderHlsl = R"(
cbuffer WorldOverlayCb : register(b0)
{
    row_major float4x4 uViewProj;
    row_major float4x4 uWorld;
    float4 uOverlayColor;
};

struct VSIn
{
    float3 pos     : POSITION;
    float3 normal  : NORMAL;
    float2 uv      : TEXCOORD0;
    float4 color   : COLOR0;
    float4 weights : BLENDWEIGHT0;
};

struct PSIn
{
    float4 svPos : SV_POSITION;
    float4 color : COLOR0;
};

PSIn VSMain(VSIn input)
{
    PSIn o;
    float4 wp = mul(float4(input.pos, 1.0f), uWorld);
    o.svPos = mul(wp, uViewProj);
    o.color = input.color * uOverlayColor;
    return o;
}

float4 PSMain(PSIn input) : SV_Target0
{
    return input.color;
}
)";

inline constexpr const char* kM6OverlayCompositeShaderHlsl = R"(
Texture2D<float4> tOverlayTex : register(t0);
SamplerState sOverlaySampler : register(s0);

struct PSIn
{
    float4 svPos : SV_POSITION;
    float2 uv    : TEXCOORD0;
};

PSIn VSMain(uint vid : SV_VertexID)
{
    PSIn o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.uv = uv;
    o.svPos = float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, 0.0f, 1.0f);
    return o;
}

float4 PSMain(PSIn input) : SV_Target0
{
    return tOverlayTex.SampleLevel(sOverlaySampler, input.uv, 0);
}
)";

inline constexpr const char* kM6UiHudCompositeShaderHlsl = R"(
cbuffer UiDrawConstants : register(b0)
{
    float4 uViewportAndMode; // x=outW, y=outH, z=mode(0=Solid,1=Textured,2=DepthNameTag), w=anchorNdcDepth
    float4 uDepthTestParams; // x=anchorUvX, y=anchorUvY, z=occludedAlphaMult, w=depthBias
    float4 uTintColor;
    float4 uExtraParams;     // x=renderW, y=renderH, z=unused, w=unused
};

Texture2D<float4> tUiTex      : register(t0);
Texture2D<float>  tWorldDepth : register(t1);
SamplerState      sUiSampler  : register(s0);

struct VSIn
{
    float2 posPx : POSITION;
    float2 uv    : TEXCOORD0;
    float4 color : COLOR0;
};

struct PSIn
{
    float4 svPos : SV_POSITION;
    float2 uv    : TEXCOORD0;
    float4 color : COLOR0;
};

PSIn VSMain(VSIn input)
{
    PSIn o;
    float ndcX = (input.posPx.x / max(1.0f, uViewportAndMode.x)) * 2.0f - 1.0f;
    float ndcY = 1.0f - (input.posPx.y / max(1.0f, uViewportAndMode.y)) * 2.0f;
    o.svPos = float4(ndcX, ndcY, 0.0f, 1.0f);
    o.uv = input.uv;
    o.color = input.color;
    return o;
}

float4 PSMain(PSIn input) : SV_Target0
{
    float4 texCol = float4(1.0f, 1.0f, 1.0f, 1.0f);
    if (uViewportAndMode.z >= 0.5f)
    {
        texCol = tUiTex.Sample(sUiSampler, input.uv);
    }
    float4 outCol = texCol * input.color * uTintColor;

    // Mode 2: Depth-tested 3D->2D World Label / Name Tag reading native D3D12 R32_FLOAT world depth SRV
    if (abs(uViewportAndMode.z - 2.0f) < 0.25f)
    {
        int2 depthDim = int2(max(1, (int)uExtraParams.x), max(1, (int)uExtraParams.y));
        int2 anchorCoord = clamp(int2(uDepthTestParams.xy * float2(depthDim)), int2(0, 0), depthDim - int2(1, 1));
        float2 pixUv = saturate(input.svPos.xy / max(float2(1.0f, 1.0f), uViewportAndMode.xy));
        int2 pixCoord = clamp(int2(pixUv * float2(depthDim)), int2(0, 0), depthDim - int2(1, 1));
        float dAnchor = tWorldDepth.Load(int3(anchorCoord, 0));
        float dPix = tWorldDepth.Load(int3(pixCoord, 0));
        float closestWorldDepth = min(dAnchor, dPix);
        if (closestWorldDepth < (uViewportAndMode.w - uDepthTestParams.w))
        {
            outCol.a *= uDepthTestParams.z;
        }
    }
    return outCol;
}
)";

inline constexpr const char* kM6SnapshotBlitShaderHlsl = R"(
Texture2D<float4> tFinalColor : register(t0);

struct PSIn
{
    float4 svPos : SV_POSITION;
};

PSIn VSMain(uint vid : SV_VertexID)
{
    PSIn o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.svPos = float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, 0.0f, 1.0f);
    return o;
}

float4 PSMain(PSIn input) : SV_Target0
{
    int2 coord = int2(input.svPos.xy);
    float4 c = tFinalColor.Load(int3(coord, 0));
    return float4(saturate(c.rgb), saturate(c.a));
}
)";

inline constexpr const char* kM6GpuPickingShaderHlsl = R"(
cbuffer PickingConstants : register(b0)
{
    row_major float4x4 uViewProj;
    row_major float4x4 uWorld;
    uint4 uPickIds;        // x=domain, y=primaryId, z=subPartId, w=is2DScreenSpace
    float4 uViewportSize;  // x=outputW, y=outputH, z=fixedDepth2D, w=unused
};

struct VSIn
{
    float3 pos : POSITION;
};

struct PSIn
{
    float4 svPos : SV_POSITION;
};

PSIn VSMain(VSIn input)
{
    PSIn o;
    if (uPickIds.w != 0u)
    {
        float ndcX = (input.pos.x / max(1.0f, uViewportSize.x)) * 2.0f - 1.0f;
        float ndcY = 1.0f - (input.pos.y / max(1.0f, uViewportSize.y)) * 2.0f;
        o.svPos = float4(ndcX, ndcY, uViewportSize.z, 1.0f);
    }
    else
    {
        float4 wp = mul(float4(input.pos, 1.0f), uWorld);
        o.svPos = mul(wp, uViewProj);
    }
    return o;
}

uint4 PSMain(PSIn input) : SV_Target0
{
    return uint4(uPickIds.x, uPickIds.y, uPickIds.z, asuint(saturate(input.svPos.z)));
}
)";

// ============================================================================
// 9. NativeUiHudToolsGpuExecutor — Full D3D12 M6 Execution Engine
// ============================================================================
class NativeUiHudToolsGpuExecutor
{
    template <class T>
    using Com = Microsoft::WRL::ComPtr<T>;

    struct GpuRttConstants
    {
        float viewProj[16]{};
        float world[16]{};
        float baseColor[4]{};
    };

    struct GpuWorldOverlayConstants
    {
        float viewProj[16]{};
        float world[16]{};
        float overlayColor[4]{};
    };

    struct GpuUiDrawConstants
    {
        float viewportAndMode[4]{};
        float depthTestParams[4]{};
        float tintColor[4]{};
        float extraParams[4]{};
    };

    struct GpuPickingConstants
    {
        float viewProj[16]{};
        float world[16]{};
        std::uint32_t pickIds[4]{};
        float viewportSize[4]{};
    };

    struct PickingVertex
    {
        float pos[3]{0.0f, 0.0f, 0.0f};
    };

    ID3D12Device* mDevice = nullptr;
    ID3D12CommandQueue* mQueue = nullptr;
    NativeTemporalMotionGpuExecutor* mWorldExecutor = nullptr;
    NativeAssetCache* mAssetCache = nullptr;
    NativeResourceArena* mResourceArena = nullptr;
    NativePipelineCache* mPsoCache = nullptr;

    NativeGlyphAtlasManager mGlyphAtlas;
    NativeWebMediaSurfaceProducer mMediaProducer;
    SkyTextureSnapshot mSolidWhiteTexture{};
    static constexpr Id kSolidWhiteAssetId = 880000u;

    // Pipelines
    Com<ID3D12RootSignature> mRttRootSig;
    Com<ID3D12PipelineState> mPsoRttPreview;

    Com<ID3D12RootSignature> mWorldOverlayRootSig;
    Com<ID3D12PipelineState> mPsoWorldOverlayDepthTested;
    Com<ID3D12PipelineState> mPsoWorldOverlayXray;

    Com<ID3D12RootSignature> mOverlayCompositeRootSig;
    Com<ID3D12PipelineState> mPsoOverlayComposite;

    Com<ID3D12RootSignature> mUiRootSig;
    std::array<Com<ID3D12PipelineState>, 4> mPsoUiBlend{};

    Com<ID3D12RootSignature> mSnapshotBlitRootSig;
    Com<ID3D12PipelineState> mPsoSnapshotBlit;

    Com<ID3D12RootSignature> mPickingRootSig;
    Com<ID3D12PipelineState> mPsoPicking3D;
    Com<ID3D12PipelineState> mPsoPicking3DXray;
    Com<ID3D12PipelineState> mPsoPicking2D;

    // Command allocator & command list for M6 passes
    Com<ID3D12CommandAllocator> mCmdAlloc;
    Com<ID3D12GraphicsCommandList> mCmdList;

    // Descriptor heaps for internal RTV/DSV/SRV management
    // RTV: 0: unused/legacy, 1: WorldOverlay, 2: FinalColor, 3: Color, 4..6: Snapshots[0..2], 7: Picking, 8..31: RTT slots[0..23]
    // DSV: 0: unused/legacy, 1: World depth, 2: Picking depth, 3: reserved, 4..27: RTT depth slots[0..23]
    static constexpr UINT kRttBaseRtvIndex = 8u;
    static constexpr UINT kRttBaseDsvIndex = 4u;
    static constexpr UINT kMaxRttPreviewSlotsPerFrame = 24u;

    struct RttPreviewTargetSlot
    {
        Extent extent{};
        std::array<float, 4> clearColor{0.05f, 0.06f, 0.08f, 1.0f};
        Com<ID3D12Resource> colorTarget;
        Com<ID3D12Resource> depthTarget;
    };

    Com<ID3D12DescriptorHeap> mRtvHeap;
    Com<ID3D12DescriptorHeap> mDsvHeap;
    Com<ID3D12DescriptorHeap> mInternalSrvHeap; // 0: WorldOverlay SRV, 1: FinalColor SRV
    UINT mRtvStride = 0;
    UINT mDsvStride = 0;
    UINT mSrvStride = 0;

    // Sized GPU targets
    Extent mAllocatedRenderExtent{};
    Extent mAllocatedOutputExtent{};

    std::vector<RttPreviewTargetSlot> mRttPreviewSlots;
    Com<ID3D12Resource> mWorldOverlayColorTarget;
    std::array<Com<ID3D12Resource>, 3> mSnapshotColorTargets{};
    Com<ID3D12Resource> mPickingColorTarget;
    Com<ID3D12Resource> mPickingDepthTarget;

    Com<ID3D12Resource> mPickingReadbackBuffer;
    UINT64 mPickingReadbackCapacity = 0;
    Com<ID3D12Resource> mSnapshotReadbackBuffer;
    UINT64 mSnapshotReadbackCapacity = 0;
    Com<ID3D12Resource> mDepthProbeReadbackBuffer;
    UINT64 mDepthProbeReadbackCapacity = 0;

    struct AsyncReadbackSlot
    {
        Com<ID3D12CommandAllocator> cmdAlloc;
        Com<ID3D12Resource> pickingReadbackBuffer;
        UINT64 pickingReadbackCapacity = 0;
        Com<ID3D12Resource> depthProbeReadbackBuffer;
        UINT64 depthProbeReadbackCapacity = 0;
        Id recordedFrameNumber = 0;
        Id recordedDeviceEpoch = 0;
        Id consumerReservationId = 0;
        std::uint64_t arenaFenceValue = 0;
        std::vector<NativeWorldNameTagContract> recordedNameTags;
        std::vector<NativeGpuPickingQuery> recordedPickingQueries;
        std::array<float, 16> recordedWorldVP = makeIdentityMatrix4();
        Extent recordedOutputExtent{};
        bool valid = false;
    };

    std::array<AsyncReadbackSlot, 3> mAsyncReadbackSlots{};
    std::uint64_t mAsyncFrameCounter = 0;
    Id mLastAsyncDeviceEpoch = 0;

    std::uint64_t mNextInternalFence = 1;
    bool mInitialized = false;

    static void transitionResource(
        ID3D12GraphicsCommandList* list,
        ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,
        D3D12_RESOURCE_STATES after) noexcept
    {
        if (!list || !resource || before == after) return;
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource = resource;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = before;
        b.Transition.StateAfter = after;
        list->ResourceBarrier(1, &b);
    }

    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle(UINT index) const noexcept
    {
        D3D12_CPU_DESCRIPTOR_HANDLE h = mRtvHeap->GetCPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<SIZE_T>(index) * mRtvStride;
        return h;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle(UINT index) const noexcept
    {
        D3D12_CPU_DESCRIPTOR_HANDLE h = mDsvHeap->GetCPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<SIZE_T>(index) * mDsvStride;
        return h;
    }

    HRESULT createPipelines()
    {
        const D3D12_INPUT_ELEMENT_DESC meshLayout[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"BLENDWEIGHT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 48, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        };

        // 1. RTT Preview pipeline
        {
            D3D12_ROOT_PARAMETER param{};
            param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            param.Descriptor.ShaderRegister = 0;
            param.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc{};
            rsDesc.NumParameters = 1;
            rsDesc.pParameters = &param;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

            Com<ID3DBlob> sigBlob, errBlob;
            HRESULT hr = ::D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
            if (FAILED(hr)) return hr;
            hr = mPsoCache->getOrCreateRootSignature(
                mDevice, 0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), &mRttRootSig);
            if (FAILED(hr)) return hr;

            Com<ID3DBlob> vs, ps;
            hr = compileCachedD3DShader(kM6RttPreviewShaderHlsl, std::strlen(kM6RttPreviewShaderHlsl),
                "M6RttVS", nullptr, nullptr, "VSMain", "vs_5_0", D3DCOMPILE_ENABLE_STRICTNESS, 0, &vs, &errBlob);
            if (FAILED(hr)) return hr;
            hr = compileCachedD3DShader(kM6RttPreviewShaderHlsl, std::strlen(kM6RttPreviewShaderHlsl),
                "M6RttPS", nullptr, nullptr, "PSMain", "ps_5_0", D3DCOMPILE_ENABLE_STRICTNESS, 0, &ps, &errBlob);
            if (FAILED(hr)) return hr;

            D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
            pso.pRootSignature = mRttRootSig.Get();
            pso.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
            pso.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
            pso.InputLayout = {meshLayout, _countof(meshLayout)};
            pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pso.SampleMask = UINT_MAX;
            pso.NumRenderTargets = 1;
            pso.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
            pso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            pso.SampleDesc.Count = 1;
            pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            pso.RasterizerState.DepthClipEnable = TRUE;
            pso.BlendState.RenderTarget[0].RenderTargetWriteMask = 0x0Fu;
            pso.DepthStencilState.DepthEnable = TRUE;
            pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
            pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
            hr = mPsoCache->getOrCreateGraphicsPso(mDevice, pso, &mPsoRttPreview);
            if (FAILED(hr)) return hr;
        }

        // 2. World-Bound Overlays pipeline (executes at config.render with hardware D32_FLOAT world DSV)
        {
            D3D12_ROOT_PARAMETER param{};
            param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            param.Descriptor.ShaderRegister = 0;
            param.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc{};
            rsDesc.NumParameters = 1;
            rsDesc.pParameters = &param;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

            Com<ID3DBlob> sigBlob, errBlob;
            HRESULT hr = ::D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
            if (FAILED(hr)) return hr;
            hr = mPsoCache->getOrCreateRootSignature(
                mDevice, 0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), &mWorldOverlayRootSig);
            if (FAILED(hr)) return hr;

            Com<ID3DBlob> vs, ps;
            hr = compileCachedD3DShader(kM6WorldBoundOverlayShaderHlsl, std::strlen(kM6WorldBoundOverlayShaderHlsl),
                "M6WorldOverlayVS", nullptr, nullptr, "VSMain", "vs_5_0", D3DCOMPILE_ENABLE_STRICTNESS, 0, &vs, &errBlob);
            if (FAILED(hr)) return hr;
            hr = compileCachedD3DShader(kM6WorldBoundOverlayShaderHlsl, std::strlen(kM6WorldBoundOverlayShaderHlsl),
                "M6WorldOverlayPS", nullptr, nullptr, "PSMain", "ps_5_0", D3DCOMPILE_ENABLE_STRICTNESS, 0, &ps, &errBlob);
            if (FAILED(hr)) return hr;

            D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
            pso.pRootSignature = mWorldOverlayRootSig.Get();
            pso.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
            pso.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
            pso.InputLayout = {meshLayout, _countof(meshLayout)};
            pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pso.SampleMask = UINT_MAX;
            pso.NumRenderTargets = 1;
            pso.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            pso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            pso.SampleDesc.Count = 1;
            pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            pso.RasterizerState.DepthClipEnable = TRUE;
            pso.BlendState.RenderTarget[0].BlendEnable = TRUE;
            pso.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
            pso.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
            pso.BlendState.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
            pso.BlendState.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
            pso.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
            pso.BlendState.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
            pso.BlendState.RenderTarget[0].RenderTargetWriteMask = 0x0Fu;
            pso.DepthStencilState.DepthEnable = TRUE;
            pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
            pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
            hr = mPsoCache->getOrCreateGraphicsPso(mDevice, pso, &mPsoWorldOverlayDepthTested);
            if (FAILED(hr)) return hr;

            pso.DepthStencilState.DepthEnable = FALSE;
            hr = mPsoCache->getOrCreateGraphicsPso(mDevice, pso, &mPsoWorldOverlayXray);
            if (FAILED(hr)) return hr;
        }

        // 3. Overlay composite onto finalColor/color
        {
            D3D12_DESCRIPTOR_RANGE srvRange{};
            srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRange.NumDescriptors = 1;
            srvRange.BaseShaderRegister = 0;

            D3D12_ROOT_PARAMETER param{};
            param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            param.DescriptorTable.NumDescriptorRanges = 1;
            param.DescriptorTable.pDescriptorRanges = &srvRange;
            param.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            D3D12_STATIC_SAMPLER_DESC staticSamp{};
            staticSamp.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
            staticSamp.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            staticSamp.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            staticSamp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            staticSamp.ShaderRegister = 0;
            staticSamp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc{};
            rsDesc.NumParameters = 1;
            rsDesc.pParameters = &param;
            rsDesc.NumStaticSamplers = 1;
            rsDesc.pStaticSamplers = &staticSamp;

            Com<ID3DBlob> sigBlob, errBlob;
            HRESULT hr = ::D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
            if (FAILED(hr)) return hr;
            hr = mPsoCache->getOrCreateRootSignature(
                mDevice, 0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), &mOverlayCompositeRootSig);
            if (FAILED(hr)) return hr;

            Com<ID3DBlob> vs, ps;
            hr = compileCachedD3DShader(kM6OverlayCompositeShaderHlsl, std::strlen(kM6OverlayCompositeShaderHlsl),
                "M6OverlayCompVS", nullptr, nullptr, "VSMain", "vs_5_0", D3DCOMPILE_ENABLE_STRICTNESS, 0, &vs, &errBlob);
            if (FAILED(hr)) return hr;
            hr = compileCachedD3DShader(kM6OverlayCompositeShaderHlsl, std::strlen(kM6OverlayCompositeShaderHlsl),
                "M6OverlayCompPS", nullptr, nullptr, "PSMain", "ps_5_0", D3DCOMPILE_ENABLE_STRICTNESS, 0, &ps, &errBlob);
            if (FAILED(hr)) return hr;

            D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
            pso.pRootSignature = mOverlayCompositeRootSig.Get();
            pso.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
            pso.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
            pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pso.SampleMask = UINT_MAX;
            pso.NumRenderTargets = 1;
            pso.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            pso.SampleDesc.Count = 1;
            pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            pso.RasterizerState.DepthClipEnable = TRUE;
            pso.BlendState.RenderTarget[0].BlendEnable = TRUE;
            pso.BlendState.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
            pso.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
            pso.BlendState.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
            pso.BlendState.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
            pso.BlendState.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
            pso.BlendState.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
            pso.BlendState.RenderTarget[0].RenderTargetWriteMask = 0x0Fu;
            hr = mPsoCache->getOrCreateGraphicsPso(mDevice, pso, &mPsoOverlayComposite);
            if (FAILED(hr)) return hr;
        }

        // 4. Screen-space UI / HUD / Glyph Text / CEF Media / RTT / Depth-Tested Name Tags
        {
            const D3D12_INPUT_ELEMENT_DESC uiLayout[] = {
                {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
                {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
                {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            };

            D3D12_DESCRIPTOR_RANGE srvRange{};
            srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRange.NumDescriptors = 2; // t0 = UI texture, t1 = World Depth SRV
            srvRange.BaseShaderRegister = 0;

            D3D12_DESCRIPTOR_RANGE sampRange{};
            sampRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
            sampRange.NumDescriptors = 1; // s0
            sampRange.BaseShaderRegister = 0;

            D3D12_ROOT_PARAMETER params[3]{};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            params[0].Descriptor.ShaderRegister = 0;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[1].DescriptorTable.NumDescriptorRanges = 1;
            params[1].DescriptorTable.pDescriptorRanges = &srvRange;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[2].DescriptorTable.NumDescriptorRanges = 1;
            params[2].DescriptorTable.pDescriptorRanges = &sampRange;
            params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc{};
            rsDesc.NumParameters = 3;
            rsDesc.pParameters = params;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

            Com<ID3DBlob> sigBlob, errBlob;
            HRESULT hr = ::D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
            if (FAILED(hr)) return hr;
            hr = mPsoCache->getOrCreateRootSignature(
                mDevice, 0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), &mUiRootSig);
            if (FAILED(hr)) return hr;

            Com<ID3DBlob> vs, ps;
            hr = compileCachedD3DShader(kM6UiHudCompositeShaderHlsl, std::strlen(kM6UiHudCompositeShaderHlsl),
                "M6UiHudVS", nullptr, nullptr, "VSMain", "vs_5_0", D3DCOMPILE_ENABLE_STRICTNESS, 0, &vs, &errBlob);
            if (FAILED(hr)) return hr;
            hr = compileCachedD3DShader(kM6UiHudCompositeShaderHlsl, std::strlen(kM6UiHudCompositeShaderHlsl),
                "M6UiHudPS", nullptr, nullptr, "PSMain", "ps_5_0", D3DCOMPILE_ENABLE_STRICTNESS, 0, &ps, &errBlob);
            if (FAILED(hr)) return hr;

            for (std::size_t bm = 0; bm < 4u; ++bm)
            {
                D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
                pso.pRootSignature = mUiRootSig.Get();
                pso.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
                pso.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
                pso.InputLayout = {uiLayout, _countof(uiLayout)};
                pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                pso.SampleMask = UINT_MAX;
                pso.NumRenderTargets = 1;
                pso.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
                pso.SampleDesc.Count = 1;
                pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                pso.RasterizerState.DepthClipEnable = TRUE;

                auto& rt0 = pso.BlendState.RenderTarget[0];
                rt0.RenderTargetWriteMask = 0x0Fu;
                switch (static_cast<NativeUiBlendMode>(bm))
                {
                case NativeUiBlendMode::Opaque:
                    rt0.BlendEnable = FALSE;
                    break;
                case NativeUiBlendMode::AlphaBlendStraight:
                    rt0.BlendEnable = TRUE;
                    rt0.SrcBlend = D3D12_BLEND_SRC_ALPHA;
                    rt0.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
                    rt0.BlendOp = D3D12_BLEND_OP_ADD;
                    rt0.SrcBlendAlpha = D3D12_BLEND_ONE;
                    rt0.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
                    rt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                    break;
                case NativeUiBlendMode::AlphaBlendPremultiplied:
                    rt0.BlendEnable = TRUE;
                    rt0.SrcBlend = D3D12_BLEND_ONE;
                    rt0.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
                    rt0.BlendOp = D3D12_BLEND_OP_ADD;
                    rt0.SrcBlendAlpha = D3D12_BLEND_ONE;
                    rt0.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
                    rt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                    break;
                case NativeUiBlendMode::AdditiveHighlight:
                    rt0.BlendEnable = TRUE;
                    rt0.SrcBlend = D3D12_BLEND_SRC_ALPHA;
                    rt0.DestBlend = D3D12_BLEND_ONE;
                    rt0.BlendOp = D3D12_BLEND_OP_ADD;
                    rt0.SrcBlendAlpha = D3D12_BLEND_ONE;
                    rt0.DestBlendAlpha = D3D12_BLEND_ONE;
                    rt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                    break;
                }
                hr = mPsoCache->getOrCreateGraphicsPso(mDevice, pso, &mPsoUiBlend[bm]);
                if (FAILED(hr)) return hr;
            }
        }

        // 5. Snapshot Blit (R16G16B16A16_FLOAT finalColor -> R8G8B8A8_UNORM snapshot target)
        {
            D3D12_DESCRIPTOR_RANGE srvRange{};
            srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRange.NumDescriptors = 1;
            srvRange.BaseShaderRegister = 0;

            D3D12_ROOT_PARAMETER param{};
            param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            param.DescriptorTable.NumDescriptorRanges = 1;
            param.DescriptorTable.pDescriptorRanges = &srvRange;
            param.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc{};
            rsDesc.NumParameters = 1;
            rsDesc.pParameters = &param;

            Com<ID3DBlob> sigBlob, errBlob;
            HRESULT hr = ::D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
            if (FAILED(hr)) return hr;
            hr = mPsoCache->getOrCreateRootSignature(
                mDevice, 0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), &mSnapshotBlitRootSig);
            if (FAILED(hr)) return hr;

            Com<ID3DBlob> vs, ps;
            hr = compileCachedD3DShader(kM6SnapshotBlitShaderHlsl, std::strlen(kM6SnapshotBlitShaderHlsl),
                "M6SnapBlitVS", nullptr, nullptr, "VSMain", "vs_5_0", D3DCOMPILE_ENABLE_STRICTNESS, 0, &vs, &errBlob);
            if (FAILED(hr)) return hr;
            hr = compileCachedD3DShader(kM6SnapshotBlitShaderHlsl, std::strlen(kM6SnapshotBlitShaderHlsl),
                "M6SnapBlitPS", nullptr, nullptr, "PSMain", "ps_5_0", D3DCOMPILE_ENABLE_STRICTNESS, 0, &ps, &errBlob);
            if (FAILED(hr)) return hr;

            D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
            pso.pRootSignature = mSnapshotBlitRootSig.Get();
            pso.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
            pso.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
            pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pso.SampleMask = UINT_MAX;
            pso.NumRenderTargets = 1;
            pso.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
            pso.SampleDesc.Count = 1;
            pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            pso.RasterizerState.DepthClipEnable = TRUE;
            pso.BlendState.RenderTarget[0].RenderTargetWriteMask = 0x0Fu;
            hr = mPsoCache->getOrCreateGraphicsPso(mDevice, pso, &mPsoSnapshotBlit);
            if (FAILED(hr)) return hr;
        }

        // 6. GPU Picking & ID Query Pass (R32G32B32A32_UINT RTV + D32_FLOAT DSV)
        {
            const D3D12_INPUT_ELEMENT_DESC pickLayout[] = {
                {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            };

            D3D12_ROOT_PARAMETER param{};
            param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            param.Descriptor.ShaderRegister = 0;
            param.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc{};
            rsDesc.NumParameters = 1;
            rsDesc.pParameters = &param;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

            Com<ID3DBlob> sigBlob, errBlob;
            HRESULT hr = ::D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
            if (FAILED(hr)) return hr;
            hr = mPsoCache->getOrCreateRootSignature(
                mDevice, 0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), &mPickingRootSig);
            if (FAILED(hr)) return hr;

            Com<ID3DBlob> vs, ps;
            hr = compileCachedD3DShader(kM6GpuPickingShaderHlsl, std::strlen(kM6GpuPickingShaderHlsl),
                "M6PickVS", nullptr, nullptr, "VSMain", "vs_5_0", D3DCOMPILE_ENABLE_STRICTNESS, 0, &vs, &errBlob);
            if (FAILED(hr)) return hr;
            hr = compileCachedD3DShader(kM6GpuPickingShaderHlsl, std::strlen(kM6GpuPickingShaderHlsl),
                "M6PickPS", nullptr, nullptr, "PSMain", "ps_5_0", D3DCOMPILE_ENABLE_STRICTNESS, 0, &ps, &errBlob);
            if (FAILED(hr)) return hr;

            D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
            pso.pRootSignature = mPickingRootSig.Get();
            pso.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
            pso.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
            pso.InputLayout = {pickLayout, _countof(pickLayout)};
            pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pso.SampleMask = UINT_MAX;
            pso.NumRenderTargets = 1;
            pso.RTVFormats[0] = DXGI_FORMAT_R32G32B32A32_UINT;
            pso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            pso.SampleDesc.Count = 1;
            pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
            pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            pso.RasterizerState.DepthClipEnable = TRUE;
            pso.BlendState.RenderTarget[0].RenderTargetWriteMask = 0x0Fu;
            pso.DepthStencilState.DepthEnable = TRUE;
            pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
            pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
            hr = mPsoCache->getOrCreateGraphicsPso(mDevice, pso, &mPsoPicking3D);
            if (FAILED(hr)) return hr;

            pso.DepthStencilState.DepthEnable = FALSE;
            pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
            hr = mPsoCache->getOrCreateGraphicsPso(mDevice, pso, &mPsoPicking3DXray);
            if (FAILED(hr)) return hr;

            hr = mPsoCache->getOrCreateGraphicsPso(mDevice, pso, &mPsoPicking2D);
            if (FAILED(hr)) return hr;
        }

        return S_OK;
    }

    void waitWorldTimelineSubmittedAndRetired() noexcept
    {
        if (!mWorldExecutor || !mWorldExecutor->timeline() || mWorldExecutor->timeline()->poisoned())
            return;
        Submission* tl = mWorldExecutor->timeline();
        if (tl->lastRetirementSignal() > 0)
        {
            (void)tl->waitRetired(tl->lastRetirementSignal(), 10000);
        }
        if (tl->lastSubmitted() > 0)
        {
            (void)tl->waitReady(tl->lastSubmitted(), 10000);
        }
    }

    HRESULT ensureRenderAndOutputTargets(Extent renderExt, Extent outputExt)
    {
        if (!renderExt.valid() || !outputExt.valid()) return E_INVALIDARG;
        if (mWorldOverlayColorTarget &&
            mAllocatedRenderExtent.width == renderExt.width &&
            mAllocatedRenderExtent.height == renderExt.height &&
            mPickingColorTarget &&
            mAllocatedOutputExtent.width == outputExt.width &&
            mAllocatedOutputExtent.height == outputExt.height)
        {
            return S_OK;
        }

        waitWorldTimelineSubmittedAndRetired();

        D3D12_HEAP_PROPERTIES defaultHeap{};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;

        // World overlay target at renderExt
        {
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width = renderExt.width;
            desc.Height = renderExt.height;
            desc.DepthOrArraySize = 1;
            desc.MipLevels = 1;
            desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            desc.SampleDesc.Count = 1;
            desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            D3D12_CLEAR_VALUE overlayClear{};
            overlayClear.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            HRESULT hr = mDevice->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &desc,
                D3D12_RESOURCE_STATE_RENDER_TARGET, &overlayClear,
                IID_PPV_ARGS(&mWorldOverlayColorTarget));
            if (FAILED(hr)) return hr;
            mDevice->CreateRenderTargetView(mWorldOverlayColorTarget.Get(), nullptr, rtvHandle(1));

            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srv.Texture2D.MipLevels = 1;
            mDevice->CreateShaderResourceView(
                mWorldOverlayColorTarget.Get(), &srv,
                mInternalSrvHeap->GetCPUDescriptorHandleForHeapStart());
        }

        // Snapshot targets (3 modes) & Picking targets at outputExt
        for (UINT m = 0; m < 3u; ++m)
        {
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width = outputExt.width;
            desc.Height = outputExt.height;
            desc.DepthOrArraySize = 1;
            desc.MipLevels = 1;
            desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            HRESULT hr = mDevice->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &desc,
                D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr,
                IID_PPV_ARGS(&mSnapshotColorTargets[m]));
            if (FAILED(hr)) return hr;
            mDevice->CreateRenderTargetView(mSnapshotColorTargets[m].Get(), nullptr, rtvHandle(4u + m));
        }

        {
            D3D12_RESOURCE_DESC pickColorDesc{};
            pickColorDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            pickColorDesc.Width = outputExt.width;
            pickColorDesc.Height = outputExt.height;
            pickColorDesc.DepthOrArraySize = 1;
            pickColorDesc.MipLevels = 1;
            pickColorDesc.Format = DXGI_FORMAT_R32G32B32A32_UINT;
            pickColorDesc.SampleDesc.Count = 1;
            pickColorDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            D3D12_CLEAR_VALUE pickColorClear{};
            pickColorClear.Format = DXGI_FORMAT_R32G32B32A32_UINT;
            HRESULT hr = mDevice->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &pickColorDesc,
                D3D12_RESOURCE_STATE_RENDER_TARGET, &pickColorClear,
                IID_PPV_ARGS(&mPickingColorTarget));
            if (FAILED(hr)) return hr;
            mDevice->CreateRenderTargetView(mPickingColorTarget.Get(), nullptr, rtvHandle(7));

            D3D12_RESOURCE_DESC pickDepthDesc = pickColorDesc;
            pickDepthDesc.Format = DXGI_FORMAT_D32_FLOAT;
            pickDepthDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
            D3D12_CLEAR_VALUE pickDepthClear{};
            pickDepthClear.Format = DXGI_FORMAT_D32_FLOAT;
            pickDepthClear.DepthStencil.Depth = 1.0f;
            pickDepthClear.DepthStencil.Stencil = 0;
            hr = mDevice->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &pickDepthDesc,
                D3D12_RESOURCE_STATE_DEPTH_WRITE, &pickDepthClear,
                IID_PPV_ARGS(&mPickingDepthTarget));
            if (FAILED(hr)) return hr;
            mDevice->CreateDepthStencilView(mPickingDepthTarget.Get(), nullptr, dsvHandle(2));
        }

        mAllocatedRenderExtent = renderExt;
        mAllocatedOutputExtent = outputExt;
        return S_OK;
    }

    HRESULT acquireRttPreviewTargetSlot(
        std::size_t slotIndex,
        Extent rttExt,
        const std::array<float, 4>& clearColor,
        D3D12_CPU_DESCRIPTOR_HANDLE& outRtv,
        D3D12_CPU_DESCRIPTOR_HANDLE& outDsv,
        ID3D12Resource*& outColorTarget)
    {
        outColorTarget = nullptr;
        if (!rttExt.valid() ||
            rttExt.width > NativeRttPreviewPassContract::kMaxRttPreviewDimension ||
            rttExt.height > NativeRttPreviewPassContract::kMaxRttPreviewDimension ||
            slotIndex >= kMaxRttPreviewSlotsPerFrame)
        {
            return E_INVALIDARG;
        }

        if (mRttPreviewSlots.size() <= slotIndex)
        {
            mRttPreviewSlots.resize(slotIndex + 1u);
        }

        RttPreviewTargetSlot& slot = mRttPreviewSlots[slotIndex];
        const UINT rtvIdx = kRttBaseRtvIndex + static_cast<UINT>(slotIndex);
        const UINT dsvIdx = kRttBaseDsvIndex + static_cast<UINT>(slotIndex);

        if (!slot.colorTarget || !slot.depthTarget ||
            slot.extent.width != rttExt.width ||
            slot.extent.height != rttExt.height ||
            slot.clearColor != clearColor)
        {
            if (slot.colorTarget)
            {
                waitWorldTimelineSubmittedAndRetired();
            }

            D3D12_HEAP_PROPERTIES defaultHeap{};
            defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;

            D3D12_RESOURCE_DESC cDesc{};
            cDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            cDesc.Width = rttExt.width;
            cDesc.Height = rttExt.height;
            cDesc.DepthOrArraySize = 1;
            cDesc.MipLevels = 1;
            cDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            cDesc.SampleDesc.Count = 1;
            cDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            D3D12_CLEAR_VALUE rttColorClear{};
            rttColorClear.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            rttColorClear.Color[0] = clearColor[0];
            rttColorClear.Color[1] = clearColor[1];
            rttColorClear.Color[2] = clearColor[2];
            rttColorClear.Color[3] = clearColor[3];
            HRESULT hr = mDevice->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &cDesc,
                D3D12_RESOURCE_STATE_RENDER_TARGET, &rttColorClear,
                IID_PPV_ARGS(&slot.colorTarget));
            if (FAILED(hr)) return hr;
            mDevice->CreateRenderTargetView(slot.colorTarget.Get(), nullptr, rtvHandle(rtvIdx));

            D3D12_RESOURCE_DESC dDesc = cDesc;
            dDesc.Format = DXGI_FORMAT_D32_FLOAT;
            dDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
            D3D12_CLEAR_VALUE rttDepthClear{};
            rttDepthClear.Format = DXGI_FORMAT_D32_FLOAT;
            rttDepthClear.DepthStencil.Depth = 1.0f;
            rttDepthClear.DepthStencil.Stencil = 0;
            hr = mDevice->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &dDesc,
                D3D12_RESOURCE_STATE_DEPTH_WRITE, &rttDepthClear,
                IID_PPV_ARGS(&slot.depthTarget));
            if (FAILED(hr)) return hr;
            mDevice->CreateDepthStencilView(slot.depthTarget.Get(), nullptr, dsvHandle(dsvIdx));

            slot.extent = rttExt;
            slot.clearColor = clearColor;
        }

        outRtv = rtvHandle(rtvIdx);
        outDsv = dsvHandle(dsvIdx);
        outColorTarget = slot.colorTarget.Get();
        return S_OK;
    }

    HRESULT ensureReadbackBufferCapacity(
        Com<ID3D12Resource>& inOutBuffer,
        UINT64& inOutCapacity,
        std::size_t requiredEntries)
    {
        const UINT64 requiredBytes = std::max<UINT64>(
            65536ull,
            static_cast<UINT64>(requiredEntries) * 256ull);
        if (inOutBuffer && inOutCapacity >= requiredBytes)
            return S_OK;

        if (inOutBuffer)
        {
            waitWorldTimelineSubmittedAndRetired();
        }

        inOutBuffer.Reset();
        D3D12_HEAP_PROPERTIES rbHeap{};
        rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC rbDesc{};
        rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rbDesc.Width = requiredBytes;
        rbDesc.Height = 1;
        rbDesc.DepthOrArraySize = 1;
        rbDesc.MipLevels = 1;
        rbDesc.SampleDesc.Count = 1;
        rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        HRESULT hr = mDevice->CreateCommittedResource(
            &rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&inOutBuffer));
        if (FAILED(hr)) return hr;
        inOutCapacity = requiredBytes;
        return S_OK;
    }

public:
    ~NativeUiHudToolsGpuExecutor()
    {
        shutdown();
    }

    NativeGlyphAtlasManager& glyphAtlas() noexcept { return mGlyphAtlas; }
    const NativeGlyphAtlasManager& glyphAtlas() const noexcept { return mGlyphAtlas; }
    NativeWebMediaSurfaceProducer& mediaProducer() noexcept { return mMediaProducer; }
    const NativeWebMediaSurfaceProducer& mediaProducer() const noexcept { return mMediaProducer; }
    NativeTemporalMotionGpuExecutor* worldExecutor() noexcept { return mWorldExecutor; }
    const NativeTemporalMotionGpuExecutor* worldExecutor() const noexcept { return mWorldExecutor; }
    static constexpr Id solidWhiteAssetId() noexcept { return kSolidWhiteAssetId; }

    HRESULT initialize(
        NativeTemporalMotionGpuExecutor& worldExecutor,
        NativeAssetCache& assetCache,
        NativeResourceArena& resourceArena,
        NativePipelineCache& psoCache)
    {
        if (mInitialized) return E_UNEXPECTED;
        if (!worldExecutor.initialized() || !worldExecutor.device() || !worldExecutor.queue())
            return E_INVALIDARG;

        mDevice = worldExecutor.device();
        mQueue = worldExecutor.queue();
        mWorldExecutor = &worldExecutor;
        mAssetCache = &assetCache;
        mResourceArena = &resourceArena;
        mPsoCache = &psoCache;

        mRtvStride = mDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        mDsvStride = mDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
        mSrvStride = mDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
        rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtvDesc.NumDescriptors = kRttBaseRtvIndex + kMaxRttPreviewSlotsPerFrame;
        HRESULT hr = mDevice->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&mRtvHeap));
        if (FAILED(hr)) return hr;

        D3D12_DESCRIPTOR_HEAP_DESC dsvDesc{};
        dsvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        dsvDesc.NumDescriptors = kRttBaseDsvIndex + kMaxRttPreviewSlotsPerFrame;
        hr = mDevice->CreateDescriptorHeap(&dsvDesc, IID_PPV_ARGS(&mDsvHeap));
        if (FAILED(hr)) return hr;

        D3D12_DESCRIPTOR_HEAP_DESC srvDesc{};
        srvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        srvDesc.NumDescriptors = 8;
        srvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr = mDevice->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&mInternalSrvHeap));
        if (FAILED(hr)) return hr;

        hr = mDevice->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&mCmdAlloc));
        if (FAILED(hr)) return hr;
        hr = mDevice->CreateCommandList(
            0, D3D12_COMMAND_LIST_TYPE_DIRECT, mCmdAlloc.Get(), nullptr, IID_PPV_ARGS(&mCmdList));
        if (FAILED(hr)) return hr;
        hr = mCmdList->Close();
        if (FAILED(hr)) return hr;

        hr = ensureReadbackBufferCapacity(mPickingReadbackBuffer, mPickingReadbackCapacity, 256u);
        if (FAILED(hr)) return hr;
        hr = ensureReadbackBufferCapacity(mDepthProbeReadbackBuffer, mDepthProbeReadbackCapacity, 256u);
        if (FAILED(hr)) return hr;

        for (auto& asyncSlot : mAsyncReadbackSlots)
        {
            asyncSlot = {};
            hr = mDevice->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&asyncSlot.cmdAlloc));
            if (FAILED(hr)) return hr;
            hr = ensureReadbackBufferCapacity(asyncSlot.pickingReadbackBuffer, asyncSlot.pickingReadbackCapacity, 256u);
            if (FAILED(hr)) return hr;
            hr = ensureReadbackBufferCapacity(asyncSlot.depthProbeReadbackBuffer, asyncSlot.depthProbeReadbackCapacity, 256u);
            if (FAILED(hr)) return hr;
        }
        mAsyncFrameCounter = 0;

        // 4x4 Solid white texture snapshot for untextured / 9-slice UI draws
        mSolidWhiteTexture = {};
        mSolidWhiteTexture.resource = kSolidWhiteAssetId;
        mSolidWhiteTexture.revision = 1u;
        mSolidWhiteTexture.role = SkyTextureRole::StarBloom;
        mSolidWhiteTexture.format = SkyTextureFormat::LinearRGBA8;
        mSolidWhiteTexture.u = SkyTextureWrap::Clamp;
        mSolidWhiteTexture.v = SkyTextureWrap::Clamp;
        mSolidWhiteTexture.filter = SkyTextureFilter::Point;
        mSolidWhiteTexture.lastMip = 0u;
        SkyTextureMip whiteMip{};
        whiteMip.width = 4u;
        whiteMip.height = 4u;
        whiteMip.bytes.assign(4u * 4u * 4u, 255u);
        mSolidWhiteTexture.mips = {std::move(whiteMip)};

        hr = createPipelines();
        if (FAILED(hr)) return hr;

        const Config cfg = mWorldExecutor->config();
        hr = ensureRenderAndOutputTargets(cfg.render, cfg.output);
        if (FAILED(hr)) return hr;

        mInitialized = true;
        return S_OK;
    }

    HRESULT reconfigure(
        Config newConfig,
        NativeUpscaleMode newMode,
        DlssQuality newQuality = DlssQuality::Quality)
    {
        if (!mInitialized || !mWorldExecutor) return E_UNEXPECTED;
        resetAsyncReadbackRing();
        HRESULT hr = mWorldExecutor->reconfigureModeOrSize(newConfig, newMode, newQuality);
        if (FAILED(hr)) return hr;
        return ensureRenderAndOutputTargets(newConfig.render, newConfig.output);
    }

    void resetAsyncReadbackRing() noexcept
    {
        const bool timelineHealthy =
            mWorldExecutor && mWorldExecutor->timeline() && !mWorldExecutor->timeline()->poisoned();
        if (timelineHealthy)
        {
            waitWorldTimelineSubmittedAndRetired();
        }
        std::uint64_t maxSlotFence = 0;
        for (auto& asyncSlot : mAsyncReadbackSlots)
        {
            if (timelineHealthy && asyncSlot.consumerReservationId > 0)
            {
                (void)mWorldExecutor->timeline()->waitRetired(asyncSlot.consumerReservationId, 10000);
            }
            maxSlotFence = std::max(maxSlotFence, asyncSlot.arenaFenceValue);
            asyncSlot.recordedFrameNumber = 0;
            asyncSlot.recordedDeviceEpoch = 0;
            asyncSlot.consumerReservationId = 0;
            asyncSlot.arenaFenceValue = 0;
            asyncSlot.recordedNameTags.clear();
            asyncSlot.recordedPickingQueries.clear();
            asyncSlot.valid = false;
        }
        if (timelineHealthy && maxSlotFence > 0)
        {
            if (mAssetCache && maxSlotFence > mAssetCache->completedFenceValue())
            {
                (void)mAssetCache->retire(maxSlotFence);
            }
            if (mResourceArena && maxSlotFence > mResourceArena->completedFenceValue())
            {
                (void)mResourceArena->retire(maxSlotFence);
            }
        }
        mAsyncFrameCounter = 0;
    }

    void shutdown() noexcept
    {
        if (!mInitialized) return;
        resetAsyncReadbackRing();
        mRttPreviewSlots.clear();
        mWorldOverlayColorTarget.Reset();
        for (auto& s : mSnapshotColorTargets) s.Reset();
        mPickingColorTarget.Reset();
        mPickingDepthTarget.Reset();
        mPickingReadbackBuffer.Reset();
        mPickingReadbackCapacity = 0;
        mSnapshotReadbackBuffer.Reset();
        mSnapshotReadbackCapacity = 0;
        mDepthProbeReadbackBuffer.Reset();
        mDepthProbeReadbackCapacity = 0;
        for (auto& asyncSlot : mAsyncReadbackSlots)
        {
            asyncSlot.cmdAlloc.Reset();
            asyncSlot.pickingReadbackBuffer.Reset();
            asyncSlot.pickingReadbackCapacity = 0;
            asyncSlot.depthProbeReadbackBuffer.Reset();
            asyncSlot.depthProbeReadbackCapacity = 0;
            asyncSlot.recordedNameTags.clear();
            asyncSlot.recordedPickingQueries.clear();
            asyncSlot.valid = false;
        }
        mAsyncFrameCounter = 0;
        mLastAsyncDeviceEpoch = 0;
        mCmdList.Reset();
        mCmdAlloc.Reset();
        mRtvHeap.Reset();
        mDsvHeap.Reset();
        mInternalSrvHeap.Reset();
        mAllocatedRenderExtent = {};
        mAllocatedOutputExtent = {};
        mInitialized = false;
    }

    HRESULT executeM6Frame(
        const NativeM6FramePacket& packet,
        NativeGlAuditTracker& glTracker,
        NativeM6FrameReceipt& outReceipt,
        bool deferFinalConsumerRetirement = false)
    {
        outReceipt = {};
        if (!mInitialized || !mWorldExecutor || !mAssetCache || !mResourceArena || !mPsoCache)
            return E_UNEXPECTED;
        if (validateM6UiFeatureInventory() != NativeGlIsolationCheck::Ready)
            return E_FAIL;
        if (packet.rttPreviews.size() > kMaxRttPreviewSlotsPerFrame)
            return E_INVALIDARG;
        for (const auto& rtt : packet.rttPreviews)
        {
            if (!rtt.valid())
                return E_INVALIDARG;
        }

        NativeGlIsolationScope glScope(glTracker, packet.frameNumber, packet.deviceEpoch, true, 0);
        if (!glScope.opened() || glScope.validate() != NativeGlIsolationCheck::Ready)
            return E_FAIL;

        const Config cfg = mWorldExecutor->config();
        HRESULT hr = ensureRenderAndOutputTargets(cfg.render, cfg.output);
        if (FAILED(hr)) return hr;

        const bool asyncReadback =
            (packet.readbackPacingMode == NativeReadbackPacingMode::AsyncRingBufferedThreeSlot) &&
            packet.requestedSnapshots.empty();
        if (mAsyncFrameCounter > 0ull)
        {
            const bool epochChanged =
                (mLastAsyncDeviceEpoch != 0 && packet.deviceEpoch != mLastAsyncDeviceEpoch);
            const bool cameraCutOrResizeReset =
                (packet.explicitReset == Reset::CameraCut || packet.explicitReset == Reset::Resize);
            if (!asyncReadback || epochChanged || cameraCutOrResizeReset)
            {
                resetAsyncReadbackRing();
            }
        }
        if (asyncReadback)
        {
            mLastAsyncDeviceEpoch = packet.deviceEpoch;
        }

        const std::uint32_t asyncWriteSlot = static_cast<std::uint32_t>(mAsyncFrameCounter % 3ull);
        const std::uint32_t asyncRetiredSlot =
            (mAsyncFrameCounter >= 2ull) ? static_cast<std::uint32_t>((mAsyncFrameCounter - 2ull) % 3ull) : 0u;

        outReceipt.frameNumber = packet.frameNumber;
        outReceipt.renderExtent = cfg.render;
        outReceipt.outputExtent = cfg.output;
        outReceipt.dpiScale = packet.dpiScale;
        outReceipt.readbackPacingMode = packet.readbackPacingMode;
        outReceipt.midFrameGpuDrainsPerTick = 0;
        outReceipt.writeReadbackRingSlot = asyncReadback ? asyncWriteSlot : 0u;
        outReceipt.retiredReadbackRingSlot = asyncReadback ? asyncRetiredSlot : 0u;

        const std::uint64_t arenaFence =
            std::max<std::uint64_t>(
                std::max<std::uint64_t>(
                    mAssetCache->completedFenceValue() + 1ull,
                    mResourceArena->completedFenceValue() + 1ull),
                ++mNextInternalFence);
        mNextInternalFence = arenaFence;

        if (asyncReadback && mAsyncReadbackSlots[asyncWriteSlot].consumerReservationId > 0)
        {
            // Retire the 3-frames-ago slot at slot-reuse boundary (not a mid-frame drain of current frame N)
            hr = mWorldExecutor->timeline()->waitRetired(
                mAsyncReadbackSlots[asyncWriteSlot].consumerReservationId, 10000);
            if (FAILED(hr)) return hr;
            const std::uint64_t slotArenaFence = mAsyncReadbackSlots[asyncWriteSlot].arenaFenceValue;
            if (slotArenaFence > 0)
            {
                if (slotArenaFence > mAssetCache->completedFenceValue())
                {
                    hr = mAssetCache->retire(slotArenaFence);
                    if (FAILED(hr)) return hr;
                }
                if (slotArenaFence > mResourceArena->completedFenceValue())
                {
                    hr = mResourceArena->retire(slotArenaFence);
                    if (FAILED(hr)) return hr;
                }
            }
            mAsyncReadbackSlots[asyncWriteSlot].arenaFenceValue = 0;
        }

        // Helper to record Offscreen Render-to-Texture Previews onto mCmdList
        auto recordRttPreviewsOnCommandList = [&]() -> HRESULT
        {
            for (std::size_t rttIdx = 0; rttIdx < packet.rttPreviews.size(); ++rttIdx)
            {
                const auto& rtt = packet.rttPreviews[rttIdx];
                D3D12_CPU_DESCRIPTOR_HANDLE rttRtv{};
                D3D12_CPU_DESCRIPTOR_HANDLE rttDsv{};
                ID3D12Resource* rttColorResource = nullptr;
                HRESULT rhr = acquireRttPreviewTargetSlot(
                    rttIdx, rtt.extent, rtt.clearColor, rttRtv, rttDsv, rttColorResource);
                if (FAILED(rhr)) return rhr;

                D3D12_VIEWPORT rttVp{
                    0.0f, 0.0f,
                    static_cast<float>(rtt.extent.width),
                    static_cast<float>(rtt.extent.height),
                    0.0f, 1.0f};
                D3D12_RECT rttSc{
                    0, 0,
                    static_cast<LONG>(rtt.extent.width),
                    static_cast<LONG>(rtt.extent.height)};
                mCmdList->RSSetViewports(1, &rttVp);
                mCmdList->RSSetScissorRects(1, &rttSc);
                mCmdList->OMSetRenderTargets(1, &rttRtv, FALSE, &rttDsv);
                mCmdList->ClearRenderTargetView(rttRtv, rtt.clearColor.data(), 0, nullptr);
                mCmdList->ClearDepthStencilView(rttDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

                mCmdList->SetGraphicsRootSignature(mRttRootSig.Get());
                mCmdList->SetPipelineState(mPsoRttPreview.Get());
                mCmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

                const std::array<float, 16> rttVP = multiplyRowMajor4x4(rtt.viewMatrix, rtt.projMatrix);
                for (const auto& draw : rtt.previewDraws)
                {
                    if (draw.vertices.empty()) continue;
                    GpuRttConstants cb{};
                    std::memcpy(cb.viewProj, rttVP.data(), sizeof(cb.viewProj));
                    std::memcpy(cb.world, draw.worldMatrix.data(), sizeof(cb.world));
                    std::memcpy(cb.baseColor, draw.baseHdrColor.data(), sizeof(cb.baseColor));

                    NativeCbvAllocation cbAlloc{};
                    rhr = mResourceArena->allocateCbv(&cb, sizeof(cb), arenaFence, cbAlloc);
                    if (FAILED(rhr)) return rhr;

                    const std::uint64_t vbBytes = draw.vertices.size() * sizeof(NativeTemporalMotionVertex);
                    NativeUploadAllocation vbAlloc{};
                    rhr = mResourceArena->allocateUpload(vbBytes, 16u, arenaFence, vbAlloc);
                    if (FAILED(rhr)) return rhr;
                    std::memcpy(vbAlloc.cpuPtr, draw.vertices.data(), static_cast<std::size_t>(vbBytes));

                    mCmdList->SetGraphicsRootConstantBufferView(0, cbAlloc.gpuAddress);
                    D3D12_VERTEX_BUFFER_VIEW vbv{vbAlloc.gpuAddress, static_cast<UINT>(vbBytes), sizeof(NativeTemporalMotionVertex)};
                    mCmdList->IASetVertexBuffers(0, 1, &vbv);

                    if (!draw.indices.empty())
                    {
                        const std::uint64_t ibBytes = draw.indices.size() * sizeof(std::uint16_t);
                        NativeUploadAllocation ibAlloc{};
                        rhr = mResourceArena->allocateUpload(ibBytes, 16u, arenaFence, ibAlloc);
                        if (FAILED(rhr)) return rhr;
                        std::memcpy(ibAlloc.cpuPtr, draw.indices.data(), static_cast<std::size_t>(ibBytes));
                        D3D12_INDEX_BUFFER_VIEW ibv{ibAlloc.gpuAddress, static_cast<UINT>(ibBytes), DXGI_FORMAT_R16_UINT};
                        mCmdList->IASetIndexBuffer(&ibv);
                        mCmdList->DrawIndexedInstanced(static_cast<UINT>(draw.indices.size()), 1, 0, 0, 0);
                    }
                    else
                    {
                        mCmdList->DrawInstanced(static_cast<UINT>(draw.vertices.size()), 1, 0, 0);
                    }
                }

                // Publish RTT texture GPU-direct into NativeAssetCache via CopyResource
                Com<ID3D12Resource> pubTex;
                rhr = mAssetCache->acquireOrCreateGpuPublicationTarget(
                    rtt.extent.width, rtt.extent.height, SkyTextureFormat::LinearRGBA8, pubTex);
                if (FAILED(rhr)) return rhr;

                transitionResource(mCmdList.Get(), rttColorResource,
                    D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
                mCmdList->CopyResource(pubTex.Get(), rttColorResource);
                transitionResource(mCmdList.Get(), rttColorResource,
                    D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
                transitionResource(mCmdList.Get(), pubTex.Get(),
                    D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

                NativeCachedTextureLease rttLease{};
                if (rtt.publishWithMetadataSnapshot)
                {
                    SkyTextureSnapshot metaSnap{};
                    metaSnap.resource = rtt.publishedAssetId;
                    metaSnap.revision = rtt.publishedRevision;
                    metaSnap.role = SkyTextureRole::Environment;
                    metaSnap.format = SkyTextureFormat::LinearRGBA8;
                    metaSnap.u = SkyTextureWrap::Clamp;
                    metaSnap.v = SkyTextureWrap::Clamp;
                    metaSnap.filter = SkyTextureFilter::Point;
                    metaSnap.lastMip = 0u;
                    SkyTextureMip mip0{};
                    mip0.width = rtt.extent.width;
                    mip0.height = rtt.extent.height;
                    mip0.bytes.resize(
                        static_cast<std::size_t>(rtt.extent.width) *
                        static_cast<std::size_t>(rtt.extent.height) * 4u, 0u);
                    metaSnap.mips = {std::move(mip0)};
                    rhr = mAssetCache->registerGpuRenderedTexture(
                        metaSnap, pubTex.Get(), arenaFence, rttLease);
                }
                else
                {
                    rhr = mAssetCache->registerGpuOnlyRenderedTexture(
                        rtt.publishedAssetId,
                        rtt.publishedRevision,
                        rtt.extent.width,
                        rtt.extent.height,
                        SkyTextureFormat::LinearRGBA8,
                        SkyTextureRole::Environment,
                        SkyTextureWrap::Clamp,
                        SkyTextureWrap::Clamp,
                        SkyTextureFilter::Point,
                        pubTex.Get(),
                        arenaFence,
                        rttLease);
                }
                if (FAILED(rhr)) return rhr;

                ++outReceipt.rttPreviewsRendered;
                ++outReceipt.rttGpuDirectPublications;
            }
            return S_OK;
        };

        // Step 1: Offscreen Render-to-Texture Previews (Avatar, Object, Material, Inventory Thumbnail)
        if (!packet.rttPreviews.empty())
        {
            if (!asyncReadback)
            {
                hr = mCmdAlloc->Reset();
                if (FAILED(hr)) return hr;
                hr = mCmdList->Reset(mCmdAlloc.Get(), nullptr);
                if (FAILED(hr)) return hr;

                hr = recordRttPreviewsOnCommandList();
                if (FAILED(hr)) return hr;

                hr = mCmdList->Close();
                if (FAILED(hr)) return hr;

                const Id rttRes = mWorldExecutor->allocateNextReservation();
                hr = mWorldExecutor->timeline()->submit(mCmdList.Get(), rttRes);
                if (FAILED(hr)) return hr;
                hr = mWorldExecutor->timeline()->finishConsumers(rttRes);
                if (FAILED(hr)) return hr;
                hr = mWorldExecutor->timeline()->waitRetired(rttRes, 10000);
                if (FAILED(hr)) return hr;
                ++outReceipt.midFrameGpuDrainsPerTick;
            }

            outReceipt.executedStages.push_back(
                NativeUiPassOrderStage::OffscreenRenderToTexturePreviews);
            outReceipt.activeUiFeatureMask |= nativeUiFeatureBit(
                NativeUiFeatureCategory::RenderToTexturePreviewTools);
        }

        // Step 2: Execute 3D World + M5 Temporal/DLSS Resolve (or standalone Login/Recovery frame)
        Id worldReservation = 0;
        if (packet.loginAndRecovery.worldActive)
        {
            hr = mWorldExecutor->executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                packet.worldView,
                packet.worldProj,
                packet.cameraOrigin,
                packet.cameraForward,
                packet.worldDraws,
                packet.targetExposure,
                packet.targetGlowEnergy,
                packet.dtSeconds,
                packet.explicitReset,
                outReceipt.worldTemporalReceipt,
                mAssetCache);
            if (FAILED(hr)) return hr;
            worldReservation = outReceipt.worldTemporalReceipt.reservationId;
            outReceipt.executedStages.push_back(NativeUiPassOrderStage::WorldSceneRenderAtRenderExtent);
            outReceipt.executedStages.push_back(NativeUiPassOrderStage::WorldTemporalUpscaleAndTonemap);
        }
        else
        {
            // Standalone Login / Error-Recovery frame with no 3D world
            std::vector<NativeTemporalMotionDrawCommand> emptyWorld;
            hr = mWorldExecutor->executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                packet.worldView,
                packet.worldProj,
                packet.cameraOrigin,
                packet.cameraForward,
                emptyWorld,
                1.0f,
                0.0f,
                packet.dtSeconds,
                Reset::FirstFrame,
                outReceipt.worldTemporalReceipt,
                mAssetCache);
            if (FAILED(hr)) return hr;
            worldReservation = outReceipt.worldTemporalReceipt.reservationId;
            outReceipt.activeUiFeatureMask |= nativeUiFeatureBit(
                NativeUiFeatureCategory::LoginAndErrorRecoveryScreen);
        }

        if (!asyncReadback)
        {
            // Wait for the world command list to complete in synchronous mode
            hr = mWorldExecutor->timeline()->waitRetired(worldReservation, 10000);
            if (FAILED(hr)) return hr;
            ++outReceipt.midFrameGpuDrainsPerTick;
        }

        Targets* slotTargets = mWorldExecutor->slotTargets(worldReservation);
        if (!slotTargets || !slotTargets->finalColor || !slotTargets->depth || !slotTargets->color)
            return E_UNEXPECTED;

        // Acquire solid white and glyph atlas textures in NativeAssetCache
        NativeCachedTextureLease whiteLease{};
        hr = mAssetCache->acquireTexture(mSolidWhiteTexture, arenaFence, whiteLease);
        if (FAILED(hr)) return hr;

        NativeCachedTextureLease glyphLease{};
        hr = mAssetCache->acquireTexture(mGlyphAtlas.makeTextureSnapshot(), arenaFence, glyphLease);
        if (FAILED(hr)) return hr;

        // Open M6 post-world command list using ring-buffered allocator in asyncReadback mode
        ID3D12CommandAllocator* activeAlloc = asyncReadback
            ? mAsyncReadbackSlots[asyncWriteSlot].cmdAlloc.Get()
            : mCmdAlloc.Get();
        hr = activeAlloc->Reset();
        if (FAILED(hr)) return hr;
        hr = mCmdList->Reset(activeAlloc, nullptr);
        if (FAILED(hr)) return hr;

        // In asyncReadback mode, record RTT preview passes on the same command list without any mid-frame GPU drain
        if (asyncReadback && !packet.rttPreviews.empty())
        {
            hr = recordRttPreviewsOnCommandList();
            if (FAILED(hr)) return hr;
        }

        // Record any pending texture uploads (glyph atlas, dynamic CEF/media frames, etc.)
        hr = mAssetCache->recordPendingUploads(mCmdList.Get(), arenaFence);
        if (FAILED(hr)) return hr;

        // Bind RTV/DSV/SRV views for slotTargets->finalColor, color, and depth
        const UINT finalSrvSlotIdx = asyncReadback ? (2u + asyncWriteSlot) : 1u;
        mDevice->CreateRenderTargetView(slotTargets->finalColor.Get(), nullptr, rtvHandle(2));
        mDevice->CreateRenderTargetView(slotTargets->color.Get(), nullptr, rtvHandle(3));
        {
            D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
            dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
            dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
            mDevice->CreateDepthStencilView(slotTargets->depth.Get(), &dsvDesc, dsvHandle(1));

            D3D12_CPU_DESCRIPTOR_HANDLE finalSrvCpu = mInternalSrvHeap->GetCPUDescriptorHandleForHeapStart();
            finalSrvCpu.ptr += static_cast<SIZE_T>(finalSrvSlotIdx) * mSrvStride;
            D3D12_SHADER_RESOURCE_VIEW_DESC finalSrvDesc{};
            finalSrvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            finalSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            finalSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            finalSrvDesc.Texture2D.MipLevels = 1;
            mDevice->CreateShaderResourceView(slotTargets->finalColor.Get(), &finalSrvDesc, finalSrvCpu);
        }

        // Transition finalColor from COPY_SOURCE to RENDER_TARGET
        transitionResource(mCmdList.Get(), slotTargets->finalColor.Get(),
            D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);

        // If standalone login screen (!worldActive), clear finalColor to loginClearColor
        if (!packet.loginAndRecovery.worldActive)
        {
            mCmdList->ClearRenderTargetView(
                rtvHandle(2), packet.loginAndRecovery.loginClearColor.data(), 0, nullptr);
        }

        // Helper lambda to record a GPU snapshot blit from finalColor into mSnapshotColorTargets[mode]
        auto recordSnapshotStageOnGpu = [&](NativeSnapshotCaptureMode mode, NativeUiPassOrderStage stageTag)
        {
            if (packet.requestedSnapshots.empty())
                return;

            for (NativeSnapshotCaptureMode req : packet.requestedSnapshots)
            {
                if (req == mode)
                {
                    outReceipt.executedStages.push_back(stageTag);
                    outReceipt.activeUiFeatureMask |= nativeUiFeatureBit(
                        NativeUiFeatureCategory::NativeSnapshotCaptureTool);
                    break;
                }
            }

            const UINT snapIdx = static_cast<UINT>(mode);
            transitionResource(mCmdList.Get(), slotTargets->finalColor.Get(),
                D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

            D3D12_VIEWPORT outVp{0.0f, 0.0f, static_cast<float>(cfg.output.width), static_cast<float>(cfg.output.height), 0.0f, 1.0f};
            D3D12_RECT outSc{0, 0, static_cast<LONG>(cfg.output.width), static_cast<LONG>(cfg.output.height)};
            mCmdList->RSSetViewports(1, &outVp);
            mCmdList->RSSetScissorRects(1, &outSc);
            D3D12_CPU_DESCRIPTOR_HANDLE snapRtv = rtvHandle(4u + snapIdx);
            mCmdList->OMSetRenderTargets(1, &snapRtv, FALSE, nullptr);

            ID3D12DescriptorHeap* heaps[] = {mInternalSrvHeap.Get()};
            mCmdList->SetDescriptorHeaps(1, heaps);
            mCmdList->SetGraphicsRootSignature(mSnapshotBlitRootSig.Get());
            mCmdList->SetPipelineState(mPsoSnapshotBlit.Get());
            D3D12_GPU_DESCRIPTOR_HANDLE finalSrvGpu = mInternalSrvHeap->GetGPUDescriptorHandleForHeapStart();
            finalSrvGpu.ptr += static_cast<UINT64>(finalSrvSlotIdx) * mSrvStride;
            mCmdList->SetGraphicsRootDescriptorTable(0, finalSrvGpu);
            mCmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            mCmdList->DrawInstanced(3, 1, 0, 0);

            transitionResource(mCmdList.Get(), slotTargets->finalColor.Get(),
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        };

        // Step 3: Snapshot Stage 0 — WorldOnlyNoUi (pure 3D world before overlays/HUD/UI)
        recordSnapshotStageOnGpu(
            NativeSnapshotCaptureMode::WorldOnlyNoUi,
            NativeUiPassOrderStage::SnapshotCaptureWorldOnly);

        // Step 4: World-Bound Overlays (Parcel boundaries, selection outlines, 3D edit gizmos, navmesh)
        // Executed in render space (config.render) against the hardware D32_FLOAT world depth buffer!
        if (packet.loginAndRecovery.worldActive && !packet.worldOverlays.empty())
        {
            outReceipt.executedStages.push_back(NativeUiPassOrderStage::WorldBoundOverlaysAtRenderExtent);
            outReceipt.activeUiFeatureMask |= nativeUiFeatureBit(
                NativeUiFeatureCategory::ParcelSelectionEditGizmoAndNavmeshOverlay);

            transitionResource(mCmdList.Get(), slotTargets->depth.Get(),
                D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);

            D3D12_VIEWPORT renVp{0.0f, 0.0f, static_cast<float>(cfg.render.width), static_cast<float>(cfg.render.height), 0.0f, 1.0f};
            D3D12_RECT renSc{0, 0, static_cast<LONG>(cfg.render.width), static_cast<LONG>(cfg.render.height)};
            mCmdList->RSSetViewports(1, &renVp);
            mCmdList->RSSetScissorRects(1, &renSc);

            D3D12_CPU_DESCRIPTOR_HANDLE ovRtv = rtvHandle(1);
            D3D12_CPU_DESCRIPTOR_HANDLE wDsv = dsvHandle(1);
            mCmdList->OMSetRenderTargets(1, &ovRtv, FALSE, &wDsv);
            const float clearZero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            mCmdList->ClearRenderTargetView(ovRtv, clearZero, 0, nullptr);

            mCmdList->SetGraphicsRootSignature(mWorldOverlayRootSig.Get());
            mCmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

            const std::array<float, 16> worldVP = multiplyRowMajor4x4(packet.worldView, packet.worldProj);
            for (const auto& ov : packet.worldOverlays)
            {
                if (ov.vertices.empty()) continue;
                mCmdList->SetPipelineState(
                    ov.depthTestAgainstWorld ? mPsoWorldOverlayDepthTested.Get() : mPsoWorldOverlayXray.Get());

                GpuWorldOverlayConstants cb{};
                std::memcpy(cb.viewProj, worldVP.data(), sizeof(cb.viewProj));
                std::memcpy(cb.world, ov.worldMatrix.data(), sizeof(cb.world));
                std::memcpy(cb.overlayColor, ov.color.data(), sizeof(cb.overlayColor));

                NativeCbvAllocation cbAlloc{};
                hr = mResourceArena->allocateCbv(&cb, sizeof(cb), arenaFence, cbAlloc);
                if (FAILED(hr)) return hr;

                const std::uint64_t vbBytes = ov.vertices.size() * sizeof(NativeTemporalMotionVertex);
                NativeUploadAllocation vbAlloc{};
                hr = mResourceArena->allocateUpload(vbBytes, 16u, arenaFence, vbAlloc);
                if (FAILED(hr)) return hr;
                std::memcpy(vbAlloc.cpuPtr, ov.vertices.data(), static_cast<std::size_t>(vbBytes));

                mCmdList->SetGraphicsRootConstantBufferView(0, cbAlloc.gpuAddress);
                D3D12_VERTEX_BUFFER_VIEW vbv{vbAlloc.gpuAddress, static_cast<UINT>(vbBytes), sizeof(NativeTemporalMotionVertex)};
                mCmdList->IASetVertexBuffers(0, 1, &vbv);

                if (!ov.indices.empty())
                {
                    const std::uint64_t ibBytes = ov.indices.size() * sizeof(std::uint16_t);
                    NativeUploadAllocation ibAlloc{};
                    hr = mResourceArena->allocateUpload(ibBytes, 16u, arenaFence, ibAlloc);
                    if (FAILED(hr)) return hr;
                    std::memcpy(ibAlloc.cpuPtr, ov.indices.data(), static_cast<std::size_t>(ibBytes));
                    D3D12_INDEX_BUFFER_VIEW ibv{ibAlloc.gpuAddress, static_cast<UINT>(ibBytes), DXGI_FORMAT_R16_UINT};
                    mCmdList->IASetIndexBuffer(&ibv);
                    mCmdList->DrawIndexedInstanced(static_cast<UINT>(ov.indices.size()), 1, 0, 0, 0);
                }
                else
                {
                    mCmdList->DrawInstanced(static_cast<UINT>(ov.vertices.size()), 1, 0, 0);
                }
                ++outReceipt.worldOverlayDrawsRecorded;
            }

            // Composite render-space world overlay onto finalColor (config.output) and targets.color (config.render)
            transitionResource(mCmdList.Get(), mWorldOverlayColorTarget.Get(),
                D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            transitionResource(mCmdList.Get(), slotTargets->depth.Get(),
                D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_COPY_SOURCE);

            ID3D12DescriptorHeap* heaps[] = {mInternalSrvHeap.Get()};
            mCmdList->SetDescriptorHeaps(1, heaps);
            mCmdList->SetGraphicsRootSignature(mOverlayCompositeRootSig.Get());
            mCmdList->SetPipelineState(mPsoOverlayComposite.Get());
            mCmdList->SetGraphicsRootDescriptorTable(0, mInternalSrvHeap->GetGPUDescriptorHandleForHeapStart());
            mCmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

            D3D12_VIEWPORT outVp{0.0f, 0.0f, static_cast<float>(cfg.output.width), static_cast<float>(cfg.output.height), 0.0f, 1.0f};
            D3D12_RECT outSc{0, 0, static_cast<LONG>(cfg.output.width), static_cast<LONG>(cfg.output.height)};
            mCmdList->RSSetViewports(1, &outVp);
            mCmdList->RSSetScissorRects(1, &outSc);
            D3D12_CPU_DESCRIPTOR_HANDLE finalRtv = rtvHandle(2);
            mCmdList->OMSetRenderTargets(1, &finalRtv, FALSE, nullptr);
            mCmdList->DrawInstanced(3, 1, 0, 0);

            transitionResource(mCmdList.Get(), mWorldOverlayColorTarget.Get(),
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        }

        // Helper lambda to submit an output-space 2D/UI/HUD/NameTag quad batch into finalColor
        transitionResource(mCmdList.Get(), slotTargets->depth.Get(),
            D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

        auto recordUiQuadBatch = [&](
            const std::vector<NativeM6UiVertex>& verts,
            const std::vector<std::uint16_t>& inds,
            const NativeCachedTextureLease& texLease,
            NativeUiBlendMode blendMode,
            const NativeUiClipRect& scissorRect,
            float modeFlag, // 0=Solid, 1=Textured, 2=DepthNameTag
            float anchorNdcDepth,
            float anchorUvX,
            float anchorUvY,
            float occludedAlphaMult,
            float depthBias,
            const std::array<float, 4>& tintCol) -> HRESULT
        {
            if (verts.empty() || inds.empty() || scissorRect.empty())
                return S_OK;

            GpuUiDrawConstants cb{};
            cb.viewportAndMode[0] = static_cast<float>(cfg.output.width);
            cb.viewportAndMode[1] = static_cast<float>(cfg.output.height);
            cb.viewportAndMode[2] = modeFlag;
            cb.viewportAndMode[3] = anchorNdcDepth;
            cb.depthTestParams[0] = anchorUvX;
            cb.depthTestParams[1] = anchorUvY;
            cb.depthTestParams[2] = occludedAlphaMult;
            cb.depthTestParams[3] = depthBias;
            std::memcpy(cb.tintColor, tintCol.data(), sizeof(cb.tintColor));
            cb.extraParams[0] = static_cast<float>(cfg.render.width);
            cb.extraParams[1] = static_cast<float>(cfg.render.height);

            NativeCbvAllocation cbAlloc{};
            HRESULT h = mResourceArena->allocateCbv(&cb, sizeof(cb), arenaFence, cbAlloc);
            if (FAILED(h)) return h;

            NativeDescriptorTableAllocation srvTable{};
            h = mResourceArena->allocateSrvTable(2u, arenaFence, srvTable);
            if (FAILED(h)) return h;
            mDevice->CreateShaderResourceView(texLease.texture, &texLease.srv, srvTable.cpuHandle(0));

            D3D12_SHADER_RESOURCE_VIEW_DESC depthSrv{};
            depthSrv.Format = DXGI_FORMAT_R32_FLOAT;
            depthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            depthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            depthSrv.Texture2D.MipLevels = 1;
            mDevice->CreateShaderResourceView(slotTargets->depth.Get(), &depthSrv, srvTable.cpuHandle(1));

            NativeDescriptorTableAllocation sampTable{};
            h = mResourceArena->allocateSamplerTable(1u, arenaFence, sampTable);
            if (FAILED(h)) return h;
            mDevice->CreateSampler(&texLease.sampler, sampTable.cpuHandle(0));

            const std::uint64_t vbBytes = verts.size() * sizeof(NativeM6UiVertex);
            NativeUploadAllocation vbAlloc{};
            h = mResourceArena->allocateUpload(vbBytes, 16u, arenaFence, vbAlloc);
            if (FAILED(h)) return h;
            std::memcpy(vbAlloc.cpuPtr, verts.data(), static_cast<std::size_t>(vbBytes));

            const std::uint64_t ibBytes = inds.size() * sizeof(std::uint16_t);
            NativeUploadAllocation ibAlloc{};
            h = mResourceArena->allocateUpload(ibBytes, 16u, arenaFence, ibAlloc);
            if (FAILED(h)) return h;
            std::memcpy(ibAlloc.cpuPtr, inds.data(), static_cast<std::size_t>(ibBytes));

            D3D12_VIEWPORT outVp{0.0f, 0.0f, static_cast<float>(cfg.output.width), static_cast<float>(cfg.output.height), 0.0f, 1.0f};
            D3D12_RECT d3dSc = scissorRect.toD3D12Rect();
            mCmdList->RSSetViewports(1, &outVp);
            mCmdList->RSSetScissorRects(1, &d3dSc);
            D3D12_CPU_DESCRIPTOR_HANDLE finalRtv = rtvHandle(2);
            mCmdList->OMSetRenderTargets(1, &finalRtv, FALSE, nullptr);

            ID3D12DescriptorHeap* heaps[] = {srvTable.heap, sampTable.heap};
            mCmdList->SetDescriptorHeaps(2, heaps);
            mCmdList->SetGraphicsRootSignature(mUiRootSig.Get());
            mCmdList->SetPipelineState(mPsoUiBlend[static_cast<std::size_t>(blendMode)].Get());
            mCmdList->SetGraphicsRootConstantBufferView(0, cbAlloc.gpuAddress);
            mCmdList->SetGraphicsRootDescriptorTable(1, srvTable.gpuBase);
            mCmdList->SetGraphicsRootDescriptorTable(2, sampTable.gpuBase);
            mCmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

            D3D12_VERTEX_BUFFER_VIEW vbv{vbAlloc.gpuAddress, static_cast<UINT>(vbBytes), sizeof(NativeM6UiVertex)};
            D3D12_INDEX_BUFFER_VIEW ibv{ibAlloc.gpuAddress, static_cast<UINT>(ibBytes), DXGI_FORMAT_R16_UINT};
            mCmdList->IASetVertexBuffers(0, 1, &vbv);
            mCmdList->IASetIndexBuffer(&ibv);
            mCmdList->DrawIndexedInstanced(static_cast<UINT>(inds.size()), 1, 0, 0, 0);
            return S_OK;
        };

        const NativeUiClipRect fullOutputClip{
            0, 0,
            static_cast<int>(cfg.output.width),
            static_cast<int>(cfg.output.height)};
        const std::array<float, 4> whiteTint{1.0f, 1.0f, 1.0f, 1.0f};

        // Step 5: World Labels / Depth-Tested Name Tags & Orthographic HUD / Minimap at config.output
        if (packet.loginAndRecovery.worldActive &&
            (!packet.worldNameTags.empty() || !packet.hudAttachments.empty() || packet.minimap.enabled))
        {
            outReceipt.executedStages.push_back(NativeUiPassOrderStage::WorldLabelsAndHudAtOutputExtent);

            const std::array<float, 16> worldVP = multiplyRowMajor4x4(packet.worldView, packet.worldProj);
            for (const auto& tag : packet.worldNameTags)
            {
                float sx = 0.0f, sy = 0.0f, uvX = 0.5f, uvY = 0.5f, ndcZ = 0.5f;
                if (!projectWorldAnchorToOutputScreen(
                        tag.worldAnchorPos, worldVP, cfg.output, sx, sy, uvX, uvY, ndcZ))
                {
                    continue;
                }
                const float wPx = std::round(tag.logicalWidth * packet.dpiScale);
                const float hPx = std::round(tag.logicalHeight * packet.dpiScale);
                const float x0 = std::round(sx - 0.5f * wPx);
                const float y0 = std::round(sy - 0.5f * hPx);

                std::vector<NativeM6UiVertex> v;
                std::vector<std::uint16_t> ind;
                v.push_back({{x0, y0}, {0.0f, 0.0f}, {tag.badgeColor[0], tag.badgeColor[1], tag.badgeColor[2], tag.badgeColor[3]}});
                v.push_back({{x0 + wPx, y0}, {1.0f, 0.0f}, {tag.badgeColor[0], tag.badgeColor[1], tag.badgeColor[2], tag.badgeColor[3]}});
                v.push_back({{x0 + wPx, y0 + hPx}, {1.0f, 1.0f}, {tag.badgeColor[0], tag.badgeColor[1], tag.badgeColor[2], tag.badgeColor[3]}});
                v.push_back({{x0, y0 + hPx}, {0.0f, 1.0f}, {tag.badgeColor[0], tag.badgeColor[1], tag.badgeColor[2], tag.badgeColor[3]}});
                ind = {0, 1, 2, 0, 2, 3};

                hr = recordUiQuadBatch(
                    v, ind, whiteLease, NativeUiBlendMode::AlphaBlendStraight, fullOutputClip,
                    2.0f, ndcZ, uvX, uvY, tag.occludedAlphaMultiplier, tag.depthBias, whiteTint);
                if (FAILED(hr)) return hr;

                if (!tag.nameText.empty())
                {
                    std::vector<NativeM6UiVertex> tv;
                    std::vector<std::uint16_t> tind;
                    NativeGlyphAtlasManager::appendTextQuadsOutputPx(
                        tag.nameText, x0 + 2.0f, y0 + 1.0f, packet.dpiScale, tag.textColor, tv, tind);
                    hr = recordUiQuadBatch(
                        tv, tind, glyphLease, NativeUiBlendMode::AlphaBlendStraight, fullOutputClip,
                        2.0f, ndcZ, uvX, uvY, tag.occludedAlphaMultiplier, tag.depthBias, whiteTint);
                    if (FAILED(hr)) return hr;
                }

                ++outReceipt.worldNameTagsRecorded;
                outReceipt.activeUiFeatureMask |= nativeUiFeatureBit(
                    NativeUiFeatureCategory::WorldLabelsAndDepthTestedNameTags);
            }

            // Orthographic HUD Attachments
            for (const auto& hud : packet.hudAttachments)
            {
                const float x0 = std::round(hud.logicalX * packet.dpiScale);
                const float y0 = std::round(hud.logicalY * packet.dpiScale);
                const float wPx = std::round(hud.logicalWidth * packet.dpiScale);
                const float hPx = std::round(hud.logicalHeight * packet.dpiScale);

                std::vector<NativeM6UiVertex> v;
                std::vector<std::uint16_t> ind;
                NativeNineSliceBorderContract::appendNineSliceQuadsOutputPx(
                    x0, y0, wPx, hPx, std::max(1.0f, std::round(packet.dpiScale)),
                    {1.0f, 1.0f, 1.0f, 1.0f}, hud.color, v, ind);
                hr = recordUiQuadBatch(
                    v, ind, whiteLease, NativeUiBlendMode::AlphaBlendStraight, fullOutputClip,
                    0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, whiteTint);
                if (FAILED(hr)) return hr;
                ++outReceipt.hudDrawsRecorded;
                outReceipt.activeUiFeatureMask |= nativeUiFeatureBit(
                    NativeUiFeatureCategory::HudAttachmentsAndMinimapOverlay);
            }

            // Minimap Overlay (terrain bg, parcel border, frustum cone, avatar radar markers)
            if (packet.minimap.enabled)
            {
                const float mx = std::round(packet.minimap.logicalX * packet.dpiScale);
                const float my = std::round(packet.minimap.logicalY * packet.dpiScale);
                const float ms = std::round(packet.minimap.logicalSize * packet.dpiScale);

                std::vector<NativeM6UiVertex> v;
                std::vector<std::uint16_t> ind;
                NativeNineSliceBorderContract::appendNineSliceQuadsOutputPx(
                    mx, my, ms, ms, std::max(1.0f, std::round(packet.dpiScale)),
                    packet.minimap.parcelBorderColor, packet.minimap.terrainBgColor, v, ind);

                // View frustum cone triangle in the center of the minimap
                const float cx = mx + 0.5f * ms;
                const float cy = my + 0.5f * ms;
                const auto& fc = packet.minimap.frustumConeColor;
                const std::uint16_t fBase = static_cast<std::uint16_t>(v.size());
                v.push_back({{cx, cy}, {0.5f, 0.5f}, {fc[0], fc[1], fc[2], fc[3]}});
                v.push_back({{cx - 0.25f * ms, my + 2.0f}, {0.0f, 0.0f}, {fc[0], fc[1], fc[2], fc[3]}});
                v.push_back({{cx + 0.25f * ms, my + 2.0f}, {1.0f, 0.0f}, {fc[0], fc[1], fc[2], fc[3]}});
                ind.push_back(fBase + 0u);
                ind.push_back(fBase + 1u);
                ind.push_back(fBase + 2u);

                // Avatar radar markers
                for (const auto& mk : packet.minimap.avatarMarkers)
                {
                    const float normX = std::clamp(mk.relativeOffsetMeters[0] / std::max(1.0f, packet.minimap.rangeMeters), -0.45f, 0.45f);
                    const float normY = std::clamp(mk.relativeOffsetMeters[1] / std::max(1.0f, packet.minimap.rangeMeters), -0.45f, 0.45f);
                    const float px = std::round(cx + normX * ms);
                    const float py = std::round(cy + normY * ms);
                    const std::uint16_t mBase = static_cast<std::uint16_t>(v.size());
                    const auto& mc = mk.markerColor;
                    v.push_back({{px - 2.0f, py - 2.0f}, {0.0f, 0.0f}, {mc[0], mc[1], mc[2], mc[3]}});
                    v.push_back({{px + 2.0f, py - 2.0f}, {1.0f, 0.0f}, {mc[0], mc[1], mc[2], mc[3]}});
                    v.push_back({{px + 2.0f, py + 2.0f}, {1.0f, 1.0f}, {mc[0], mc[1], mc[2], mc[3]}});
                    v.push_back({{px - 2.0f, py + 2.0f}, {0.0f, 1.0f}, {mc[0], mc[1], mc[2], mc[3]}});
                    ind.push_back(mBase + 0u);
                    ind.push_back(mBase + 1u);
                    ind.push_back(mBase + 2u);
                    ind.push_back(mBase + 0u);
                    ind.push_back(mBase + 2u);
                    ind.push_back(mBase + 3u);
                }

                hr = recordUiQuadBatch(
                    v, ind, whiteLease, NativeUiBlendMode::AlphaBlendStraight, fullOutputClip,
                    0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, whiteTint);
                if (FAILED(hr)) return hr;
                ++outReceipt.hudDrawsRecorded;
                outReceipt.activeUiFeatureMask |= nativeUiFeatureBit(
                    NativeUiFeatureCategory::HudAttachmentsAndMinimapOverlay);
            }
        }

        // Step 6: Snapshot Stage 1 — WorldPlusWorldOverlaysAndHud (before 2D screen-space UI floaters)
        recordSnapshotStageOnGpu(
            NativeSnapshotCaptureMode::WorldPlusWorldOverlaysAndHud,
            NativeUiPassOrderStage::SnapshotCaptureWorldPlusHud);

        // Step 7: Screen-Space UI Composition at Native Output Resolution (config.output)
        NativeUiClipScissorStack clipStack;
        if (!clipStack.beginFrame(cfg.output, packet.dpiScale))
            return E_INVALIDARG;

        bool anyScreenSpaceUi = false;

        // 7a. Standalone Login Screen / Non-freezing Error Recovery Banner
        if (packet.loginAndRecovery.loginScreenActive || packet.loginAndRecovery.errorRecoveryBannerActive)
        {
            anyScreenSpaceUi = true;
            outReceipt.activeUiFeatureMask |= nativeUiFeatureBit(
                NativeUiFeatureCategory::LoginAndErrorRecoveryScreen);

            if (packet.loginAndRecovery.loginScreenActive)
            {
                const float panelW = std::round(static_cast<float>(cfg.output.width) * 0.65f);
                const float panelH = std::round(static_cast<float>(cfg.output.height) * 0.55f);
                const float panelX = std::round((static_cast<float>(cfg.output.width) - panelW) * 0.5f);
                const float panelY = std::round((static_cast<float>(cfg.output.height) - panelH) * 0.5f);

                std::vector<NativeM6UiVertex> v;
                std::vector<std::uint16_t> ind;
                NativeNineSliceBorderContract::appendNineSliceQuadsOutputPx(
                    panelX, panelY, panelW, panelH, 2.0f,
                    packet.loginAndRecovery.loginPanelBorderColor,
                    packet.loginAndRecovery.loginPanelFillColor, v, ind);

                // Progress bar track + fill
                const float barX = panelX + 6.0f;
                const float barY = panelY + panelH - 12.0f;
                const float barW = std::max(8.0f, (panelW - 12.0f) * std::clamp(packet.loginAndRecovery.progressFraction, 0.0f, 1.0f));
                const float barH = 6.0f;
                const auto& pc = packet.loginAndRecovery.progressFillColor;
                const std::uint16_t pBase = static_cast<std::uint16_t>(v.size());
                v.push_back({{barX, barY}, {0.0f, 0.0f}, {pc[0], pc[1], pc[2], pc[3]}});
                v.push_back({{barX + barW, barY}, {1.0f, 0.0f}, {pc[0], pc[1], pc[2], pc[3]}});
                v.push_back({{barX + barW, barY + barH}, {1.0f, 1.0f}, {pc[0], pc[1], pc[2], pc[3]}});
                v.push_back({{barX, barY + barH}, {0.0f, 1.0f}, {pc[0], pc[1], pc[2], pc[3]}});
                ind.push_back(pBase + 0u);
                ind.push_back(pBase + 1u);
                ind.push_back(pBase + 2u);
                ind.push_back(pBase + 0u);
                ind.push_back(pBase + 2u);
                ind.push_back(pBase + 3u);

                hr = recordUiQuadBatch(
                    v, ind, whiteLease, NativeUiBlendMode::AlphaBlendStraight, fullOutputClip,
                    0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, whiteTint);
                if (FAILED(hr)) return hr;
                ++outReceipt.uiDrawsRecorded;

                if (!packet.loginAndRecovery.loginTitle.empty())
                {
                    std::vector<NativeM6UiVertex> tv;
                    std::vector<std::uint16_t> tind;
                    NativeGlyphAtlasManager::appendTextQuadsOutputPx(
                        packet.loginAndRecovery.loginTitle, panelX + 6.0f, panelY + 6.0f,
                        1.0f, {1.0f, 1.0f, 1.0f, 1.0f}, tv, tind);
                    hr = recordUiQuadBatch(
                        tv, tind, glyphLease, NativeUiBlendMode::AlphaBlendStraight, fullOutputClip,
                        1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, whiteTint);
                    if (FAILED(hr)) return hr;
                    ++outReceipt.uiDrawsRecorded;
                }
            }

            if (packet.loginAndRecovery.errorRecoveryBannerActive)
            {
                const float bx = 8.0f;
                const float by = 4.0f;
                const float bw = std::max(32.0f, static_cast<float>(cfg.output.width) - 16.0f);
                const float bh = 14.0f;
                std::vector<NativeM6UiVertex> v;
                std::vector<std::uint16_t> ind;
                NativeNineSliceBorderContract::appendNineSliceQuadsOutputPx(
                    bx, by, bw, bh, 1.0f,
                    {1.0f, 0.9f, 0.3f, 1.0f},
                    packet.loginAndRecovery.errorBannerColor, v, ind);
                hr = recordUiQuadBatch(
                    v, ind, whiteLease, NativeUiBlendMode::AlphaBlendStraight, fullOutputClip,
                    0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, whiteTint);
                if (FAILED(hr)) return hr;
                ++outReceipt.uiDrawsRecorded;
            }
        }

        // 7b. Menus, Floaters, Buttons, Checkboxes, Scrollbars, 9-Slice Panels, CEF Media & RTT Preview Quads
        for (const auto& w : packet.uiWidgets)
        {
            anyScreenSpaceUi = true;
            outReceipt.activeUiFeatureMask |= nativeUiFeatureBit(
                NativeUiFeatureCategory::MenusFloatersAndNineSliceWidgets);
            outReceipt.activeUiFeatureMask |= nativeUiFeatureBit(
                NativeUiFeatureCategory::HierarchicalClipScissorAndBlendStack);

            int pushedClips = 0;
            if (w.hasParentClip)
            {
                clipStack.pushClipRectLogical(
                    static_cast<float>(w.parentLogicalClip.left),
                    static_cast<float>(w.parentLogicalClip.top),
                    static_cast<float>(w.parentLogicalClip.width()),
                    static_cast<float>(w.parentLogicalClip.height()));
                ++pushedClips;
            }
            if (w.hasChildClip)
            {
                clipStack.pushClipRectLogical(
                    static_cast<float>(w.childLogicalClip.left),
                    static_cast<float>(w.childLogicalClip.top),
                    static_cast<float>(w.childLogicalClip.width()),
                    static_cast<float>(w.childLogicalClip.height()));
                ++pushedClips;
            }

            if (!clipStack.shouldCullDraws())
            {
                const NativeUiClipRect activeScissor = clipStack.currentClipRect();
                const float x0 = std::round(w.logicalX * packet.dpiScale);
                const float y0 = std::round(w.logicalY * packet.dpiScale);
                const float wPx = std::round(w.logicalWidth * packet.dpiScale);
                const float hPx = std::round(w.logicalHeight * packet.dpiScale);

                std::vector<NativeM6UiVertex> v;
                std::vector<std::uint16_t> ind;
                NativeCachedTextureLease boundLease = whiteLease;
                float shaderMode = 0.0f;

                if (w.textureAssetId != 0 && mAssetCache->hasResidentTexture(w.textureAssetId, w.textureRevision))
                {
                    hr = mAssetCache->acquireResidentTexture(
                        w.textureAssetId, w.textureRevision, arenaFence, boundLease);
                    if (FAILED(hr)) return hr;
                    shaderMode = 1.0f;
                    if (w.kind == NativeUiWidgetKind::MediaSurfaceQuad)
                    {
                        outReceipt.activeUiFeatureMask |= nativeUiFeatureBit(
                            NativeUiFeatureCategory::WebMediaAndCefSurfaceContract);
                    }
                    else if (w.kind == NativeUiWidgetKind::RttPreviewQuad)
                    {
                        outReceipt.activeUiFeatureMask |= nativeUiFeatureBit(
                            NativeUiFeatureCategory::RenderToTexturePreviewTools);
                    }
                }

                if (w.useNineSlice && shaderMode < 0.5f)
                {
                    const float scaledBorder = std::max(
                        1.0f, std::round(w.nineSlice.borderThicknessPx * packet.dpiScale));
                    NativeNineSliceBorderContract::appendNineSliceQuadsOutputPx(
                        x0, y0, wPx, hPx, scaledBorder,
                        w.nineSlice.borderColor, w.nineSlice.interiorFillColor, v, ind);
                }
                else
                {
                    const auto& c = w.solidOrTintColor;
                    v.push_back({{x0, y0}, {0.0f, 0.0f}, {c[0], c[1], c[2], c[3]}});
                    v.push_back({{x0 + wPx, y0}, {1.0f, 0.0f}, {c[0], c[1], c[2], c[3]}});
                    v.push_back({{x0 + wPx, y0 + hPx}, {1.0f, 1.0f}, {c[0], c[1], c[2], c[3]}});
                    v.push_back({{x0, y0 + hPx}, {0.0f, 1.0f}, {c[0], c[1], c[2], c[3]}});
                    ind = {0, 1, 2, 0, 2, 3};
                }

                hr = recordUiQuadBatch(
                    v, ind, boundLease, w.blendMode, activeScissor,
                    shaderMode, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, whiteTint);
                if (FAILED(hr)) return hr;
                ++outReceipt.uiDrawsRecorded;

                if (!w.labelText.empty())
                {
                    std::vector<NativeM6UiVertex> tv;
                    std::vector<std::uint16_t> tind;
                    NativeGlyphAtlasManager::appendTextQuadsOutputPx(
                        w.labelText, x0 + 2.0f, y0 + 2.0f, packet.dpiScale, w.labelColor, tv, tind);
                    hr = recordUiQuadBatch(
                        tv, tind, glyphLease, NativeUiBlendMode::AlphaBlendStraight, activeScissor,
                        1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, whiteTint);
                    if (FAILED(hr)) return hr;
                    ++outReceipt.uiDrawsRecorded;
                    outReceipt.activeUiFeatureMask |= nativeUiFeatureBit(
                        NativeUiFeatureCategory::TextGlyphAtlasAndInputControls);
                }
            }

            for (int c = 0; c < pushedClips; ++c)
                clipStack.popClipRect();
        }

        // 7c. Standalone Text Runs (chat, inventory, script editor, crisp post-upscale labels)
        for (const auto& tr : packet.textRuns)
        {
            if (tr.text.empty()) continue;
            anyScreenSpaceUi = true;
            outReceipt.activeUiFeatureMask |= nativeUiFeatureBit(
                NativeUiFeatureCategory::TextGlyphAtlasAndInputControls);

            if (tr.hasCustomClip)
            {
                clipStack.pushClipRectLogical(
                    static_cast<float>(tr.customLogicalClip.left),
                    static_cast<float>(tr.customLogicalClip.top),
                    static_cast<float>(tr.customLogicalClip.width()),
                    static_cast<float>(tr.customLogicalClip.height()));
            }
            if (!clipStack.shouldCullDraws())
            {
                std::vector<NativeM6UiVertex> tv;
                std::vector<std::uint16_t> tind;
                NativeGlyphAtlasManager::appendTextQuadsOutputPx(
                    tr.text,
                    std::round(tr.logicalX * packet.dpiScale),
                    std::round(tr.logicalY * packet.dpiScale),
                    tr.fontScale * packet.dpiScale,
                    tr.color,
                    tv,
                    tind);
                hr = recordUiQuadBatch(
                    tv, tind, glyphLease, NativeUiBlendMode::AlphaBlendStraight,
                    clipStack.currentClipRect(), 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, whiteTint);
                if (FAILED(hr)) return hr;
                ++outReceipt.uiDrawsRecorded;
            }
            if (tr.hasCustomClip)
                clipStack.popClipRect();
        }

        // 7d. Text Input Controls (field background, selection highlight range, glyph text, blinking caret)
        for (const auto& ti : packet.textInputs)
        {
            anyScreenSpaceUi = true;
            outReceipt.activeUiFeatureMask |= nativeUiFeatureBit(
                NativeUiFeatureCategory::TextGlyphAtlasAndInputControls);

            const float x0 = std::round(ti.logicalX * packet.dpiScale);
            const float y0 = std::round(ti.logicalY * packet.dpiScale);
            const float wPx = std::round(ti.logicalWidth * packet.dpiScale);
            const float hPx = std::round(ti.logicalHeight * packet.dpiScale);
            const float charAdvancePx = std::max(
                1.0f, std::round(static_cast<float>(NativeGlyphAtlasManager::kCellWidth) * packet.dpiScale));

            std::vector<NativeM6UiVertex> v;
            std::vector<std::uint16_t> ind;
            NativeNineSliceBorderContract::appendNineSliceQuadsOutputPx(
                x0, y0, wPx, hPx, 1.0f, ti.borderColor, ti.backgroundColor, v, ind);

            if (ti.hasActiveSelection())
            {
                const float selX0 = x0 + 2.0f + static_cast<float>(ti.selectionStartChar) * charAdvancePx;
                const float selX1 = std::min(x0 + wPx - 2.0f, x0 + 2.0f + static_cast<float>(ti.selectionEndChar) * charAdvancePx);
                if (selX1 > selX0)
                {
                    const auto& sc = ti.selectionHighlightColor;
                    const std::uint16_t base = static_cast<std::uint16_t>(v.size());
                    v.push_back({{selX0, y0 + 2.0f}, {0.0f, 0.0f}, {sc[0], sc[1], sc[2], sc[3]}});
                    v.push_back({{selX1, y0 + 2.0f}, {1.0f, 0.0f}, {sc[0], sc[1], sc[2], sc[3]}});
                    v.push_back({{selX1, y0 + hPx - 2.0f}, {1.0f, 1.0f}, {sc[0], sc[1], sc[2], sc[3]}});
                    v.push_back({{selX0, y0 + hPx - 2.0f}, {0.0f, 1.0f}, {sc[0], sc[1], sc[2], sc[3]}});
                    ind.push_back(base + 0u);
                    ind.push_back(base + 1u);
                    ind.push_back(base + 2u);
                    ind.push_back(base + 0u);
                    ind.push_back(base + 2u);
                    ind.push_back(base + 3u);
                }
            }

            if (ti.isCaretVisibleThisFrame())
            {
                const float caretX = std::min(x0 + wPx - 3.0f, x0 + 2.0f + static_cast<float>(ti.caretCharIndex) * charAdvancePx);
                const float caretW = std::max(2.0f, std::round(2.0f * packet.dpiScale));
                const auto& cc = ti.caretColor;
                const std::uint16_t base = static_cast<std::uint16_t>(v.size());
                v.push_back({{caretX, y0 + 2.0f}, {0.0f, 0.0f}, {cc[0], cc[1], cc[2], cc[3]}});
                v.push_back({{caretX + caretW, y0 + 2.0f}, {1.0f, 0.0f}, {cc[0], cc[1], cc[2], cc[3]}});
                v.push_back({{caretX + caretW, y0 + hPx - 2.0f}, {1.0f, 1.0f}, {cc[0], cc[1], cc[2], cc[3]}});
                v.push_back({{caretX, y0 + hPx - 2.0f}, {0.0f, 1.0f}, {cc[0], cc[1], cc[2], cc[3]}});
                ind.push_back(base + 0u);
                ind.push_back(base + 1u);
                ind.push_back(base + 2u);
                ind.push_back(base + 0u);
                ind.push_back(base + 2u);
                ind.push_back(base + 3u);
            }

            hr = recordUiQuadBatch(
                v, ind, whiteLease, NativeUiBlendMode::AlphaBlendStraight, fullOutputClip,
                0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, whiteTint);
            if (FAILED(hr)) return hr;
            ++outReceipt.uiDrawsRecorded;

            if (!ti.text.empty())
            {
                const float borderInLogical = 1.0f / std::max(1.0f, packet.dpiScale);
                clipStack.pushClipRectLogical(
                    ti.logicalX + borderInLogical,
                    ti.logicalY + borderInLogical,
                    std::max(0.0f, ti.logicalWidth - 2.0f * borderInLogical),
                    std::max(0.0f, ti.logicalHeight - 2.0f * borderInLogical));
                outReceipt.activeUiFeatureMask |= nativeUiFeatureBit(
                    NativeUiFeatureCategory::HierarchicalClipScissorAndBlendStack);
                if (!clipStack.shouldCullDraws())
                {
                    std::vector<NativeM6UiVertex> tv;
                    std::vector<std::uint16_t> tind;
                    NativeGlyphAtlasManager::appendTextQuadsOutputPx(
                        ti.text, x0 + 2.0f, y0 + 2.0f, packet.dpiScale, ti.textColor, tv, tind);
                    hr = recordUiQuadBatch(
                        tv, tind, glyphLease, NativeUiBlendMode::AlphaBlendStraight,
                        clipStack.currentClipRect(),
                        1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, whiteTint);
                    if (FAILED(hr))
                    {
                        clipStack.popClipRect();
                        return hr;
                    }
                    ++outReceipt.uiDrawsRecorded;
                }
                clipStack.popClipRect();
            }
        }

        // 7e. Frontend NativeUiDrawCommand batches (M2/M3 NativeFrontendFramePacket / NativeSceneProfilePacket bridge)
        for (const auto& uiCmd : packet.frontendUiDraws)
        {
            if (uiCmd.vertices.empty() || uiCmd.indices.empty())
                continue;
            anyScreenSpaceUi = true;
            outReceipt.activeUiFeatureMask |= nativeUiFeatureBit(
                NativeUiFeatureCategory::MenusFloatersAndNineSliceWidgets);
            outReceipt.activeUiFeatureMask |= nativeUiFeatureBit(
                NativeUiFeatureCategory::HierarchicalClipScissorAndBlendStack);

            bool pushedScissor = false;
            if (uiCmd.renderState.scissorEnable)
            {
                const int sl = uiCmd.renderState.scissorRect[0];
                const int st = uiCmd.renderState.scissorRect[1];
                const int sr = uiCmd.renderState.scissorRect[2];
                const int sb = uiCmd.renderState.scissorRect[3];
                clipStack.pushClipRectLogical(
                    static_cast<float>(sl),
                    static_cast<float>(st),
                    static_cast<float>(std::max(0, sr - sl)),
                    static_cast<float>(std::max(0, sb - st)));
                pushedScissor = true;
            }

            if (!clipStack.shouldCullDraws())
            {
                std::vector<NativeM6UiVertex> v;
                v.reserve(uiCmd.vertices.size());
                for (const auto& sv : uiCmd.vertices)
                {
                    const float px = std::round(
                        (sv.position[0] * uiCmd.uiScale[0] + uiCmd.uiTranslation[0]) * packet.dpiScale);
                    const float py = std::round(
                        (sv.position[1] * uiCmd.uiScale[1] + uiCmd.uiTranslation[1]) * packet.dpiScale);
                    v.push_back({
                        {px, py},
                        {sv.uv[0], sv.uv[1]},
                        {static_cast<float>(sv.color[0]) / 255.0f,
                         static_cast<float>(sv.color[1]) / 255.0f,
                         static_cast<float>(sv.color[2]) / 255.0f,
                         static_cast<float>(sv.color[3]) / 255.0f}});
                }

                std::vector<std::uint16_t> ind;
                ind.reserve(uiCmd.indices.size());
                for (std::uint32_t idx : uiCmd.indices)
                {
                    if (idx < v.size() && idx <= 65535u)
                        ind.push_back(static_cast<std::uint16_t>(idx));
                }

                NativeCachedTextureLease boundLease = whiteLease;
                float shaderMode = 0.0f;
                if (uiCmd.textureAssetId != 0 &&
                    mAssetCache->hasResidentTexture(uiCmd.textureAssetId, uiCmd.textureRevision))
                {
                    hr = mAssetCache->acquireResidentTexture(
                        uiCmd.textureAssetId, uiCmd.textureRevision, arenaFence, boundLease);
                    if (FAILED(hr))
                    {
                        if (pushedScissor) clipStack.popClipRect();
                        return hr;
                    }
                    shaderMode = 1.0f;
                }

                NativeUiBlendMode bm = NativeUiBlendMode::AlphaBlendStraight;
                switch (uiCmd.renderState.blendMode)
                {
                case NativeBlendMode::Opaque:
                    bm = NativeUiBlendMode::Opaque;
                    break;
                case NativeBlendMode::Additive:
                case NativeBlendMode::AdditiveWithAlpha:
                    bm = NativeUiBlendMode::AdditiveHighlight;
                    break;
                case NativeBlendMode::AlphaBlend:
                case NativeBlendMode::Multiply:
                default:
                    bm = NativeUiBlendMode::AlphaBlendStraight;
                    break;
                }

                hr = recordUiQuadBatch(
                    v, ind, boundLease, bm, clipStack.currentClipRect(),
                    shaderMode, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, whiteTint);
                if (FAILED(hr))
                {
                    if (pushedScissor) clipStack.popClipRect();
                    return hr;
                }
                ++outReceipt.uiDrawsRecorded;
            }

            if (pushedScissor)
                clipStack.popClipRect();
        }

        if (anyScreenSpaceUi)
        {
            outReceipt.executedStages.push_back(NativeUiPassOrderStage::ScreenSpaceUiCompositionAtOutput);
        }
        outReceipt.zeroAreaClipRejections = clipStack.zeroAreaRejections();

        // Step 8: Snapshot Stage 2 — FullCompositeWithUi (complete screen with world + HUD + 2D UI + RTT floaters)
        recordSnapshotStageOnGpu(
            NativeSnapshotCaptureMode::FullCompositeWithUi,
            NativeUiPassOrderStage::SnapshotCaptureFullComposite);

        // Step 9: Native D3D12 GPU Picking & ID Query Pass (R32G32B32A32_UINT RTV + D32_FLOAT DSV + 1x1 cursor readback)
        Com<ID3D12Resource>& activePickingReadback = asyncReadback
            ? mAsyncReadbackSlots[asyncWriteSlot].pickingReadbackBuffer
            : mPickingReadbackBuffer;
        UINT64& activePickingCapacity = asyncReadback
            ? mAsyncReadbackSlots[asyncWriteSlot].pickingReadbackCapacity
            : mPickingReadbackCapacity;
        Com<ID3D12Resource>& activeDepthProbeReadback = asyncReadback
            ? mAsyncReadbackSlots[asyncWriteSlot].depthProbeReadbackBuffer
            : mDepthProbeReadbackBuffer;
        UINT64& activeDepthProbeCapacity = asyncReadback
            ? mAsyncReadbackSlots[asyncWriteSlot].depthProbeReadbackCapacity
            : mDepthProbeReadbackCapacity;

        if (!packet.pickingQueries.empty())
        {
            hr = ensureReadbackBufferCapacity(
                activePickingReadback, activePickingCapacity, packet.pickingQueries.size());
            if (FAILED(hr)) return hr;

            outReceipt.executedStages.push_back(NativeUiPassOrderStage::GpuPickingIdAndDepthPass);
            outReceipt.activeUiFeatureMask |= nativeUiFeatureBit(
                NativeUiFeatureCategory::GpuPickingAndIdQueryPass);

            D3D12_VIEWPORT outVp{0.0f, 0.0f, static_cast<float>(cfg.output.width), static_cast<float>(cfg.output.height), 0.0f, 1.0f};
            D3D12_RECT outSc{0, 0, static_cast<LONG>(cfg.output.width), static_cast<LONG>(cfg.output.height)};
            mCmdList->RSSetViewports(1, &outVp);
            mCmdList->RSSetScissorRects(1, &outSc);

            D3D12_CPU_DESCRIPTOR_HANDLE pickRtv = rtvHandle(7);
            D3D12_CPU_DESCRIPTOR_HANDLE pickDsv = dsvHandle(2);
            mCmdList->OMSetRenderTargets(1, &pickRtv, FALSE, &pickDsv);

            const float clearZero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            mCmdList->ClearRenderTargetView(pickRtv, clearZero, 0, nullptr);
            mCmdList->ClearDepthStencilView(pickDsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

            mCmdList->SetGraphicsRootSignature(mPickingRootSig.Get());
            mCmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

            const std::array<float, 16> worldVP = multiplyRowMajor4x4(packet.worldView, packet.worldProj);

            auto recordPickDraw = [&](
                bool is2D,
                bool depthTest3D,
                NativePickedDomain domain,
                std::uint32_t primaryId,
                std::uint32_t subPartId,
                const std::array<float, 16>& worldMat,
                float fixedDepth2D,
                const std::vector<PickingVertex>& pVerts,
                const std::vector<std::uint16_t>& pInds,
                const D3D12_RECT& scRect) -> HRESULT
            {
                if (pVerts.empty() || primaryId == 0u) return S_OK;
                ID3D12PipelineState* pickPso = mPsoPicking2D.Get();
                if (!is2D)
                {
                    pickPso = depthTest3D ? mPsoPicking3D.Get() : mPsoPicking3DXray.Get();
                }
                mCmdList->SetPipelineState(pickPso);
                mCmdList->RSSetScissorRects(1, &scRect);

                GpuPickingConstants cb{};
                std::memcpy(cb.viewProj, worldVP.data(), sizeof(cb.viewProj));
                std::memcpy(cb.world, worldMat.data(), sizeof(cb.world));
                cb.pickIds[0] = static_cast<std::uint32_t>(domain);
                cb.pickIds[1] = primaryId;
                cb.pickIds[2] = subPartId;
                cb.pickIds[3] = is2D ? 1u : 0u;
                cb.viewportSize[0] = static_cast<float>(cfg.output.width);
                cb.viewportSize[1] = static_cast<float>(cfg.output.height);
                cb.viewportSize[2] = fixedDepth2D;

                NativeCbvAllocation cbAlloc{};
                HRESULT h = mResourceArena->allocateCbv(&cb, sizeof(cb), arenaFence, cbAlloc);
                if (FAILED(h)) return h;

                const std::uint64_t vbBytes = pVerts.size() * sizeof(PickingVertex);
                NativeUploadAllocation vbAlloc{};
                h = mResourceArena->allocateUpload(vbBytes, 16u, arenaFence, vbAlloc);
                if (FAILED(h)) return h;
                std::memcpy(vbAlloc.cpuPtr, pVerts.data(), static_cast<std::size_t>(vbBytes));

                mCmdList->SetGraphicsRootConstantBufferView(0, cbAlloc.gpuAddress);
                D3D12_VERTEX_BUFFER_VIEW vbv{vbAlloc.gpuAddress, static_cast<UINT>(vbBytes), sizeof(PickingVertex)};
                mCmdList->IASetVertexBuffers(0, 1, &vbv);

                if (!pInds.empty())
                {
                    const std::uint64_t ibBytes = pInds.size() * sizeof(std::uint16_t);
                    NativeUploadAllocation ibAlloc{};
                    h = mResourceArena->allocateUpload(ibBytes, 16u, arenaFence, ibAlloc);
                    if (FAILED(h)) return h;
                    std::memcpy(ibAlloc.cpuPtr, pInds.data(), static_cast<std::size_t>(ibBytes));
                    D3D12_INDEX_BUFFER_VIEW ibv{ibAlloc.gpuAddress, static_cast<UINT>(ibBytes), DXGI_FORMAT_R16_UINT};
                    mCmdList->IASetIndexBuffer(&ibv);
                    mCmdList->DrawIndexedInstanced(static_cast<UINT>(pInds.size()), 1, 0, 0, 0);
                }
                else
                {
                    mCmdList->DrawInstanced(static_cast<UINT>(pVerts.size()), 1, 0, 0);
                }
                return S_OK;
            };

            // 9a. 3D World Objects
            if (packet.loginAndRecovery.worldActive)
            {
                for (const auto& wd : packet.worldDraws)
                {
                    if (wd.vertices.empty() || wd.entityId == 0) continue;
                    std::vector<PickingVertex> pv;
                    pv.reserve(wd.vertices.size());
                    for (const auto& v : wd.vertices)
                        pv.push_back({{v.position[0], v.position[1], v.position[2]}});
                    hr = recordPickDraw(
                        false, true, NativePickedDomain::WorldObject,
                        static_cast<std::uint32_t>(wd.entityId), 0u,
                        wd.worldMatrix, 0.5f, pv, wd.indices, outSc);
                    if (FAILED(hr)) return hr;
                }

                // 9b. 3D World Gizmos / Overlays (respecting depthTestAgainstWorld vs X-ray mode!)
                for (const auto& ov : packet.worldOverlays)
                {
                    if (!ov.pickable || ov.vertices.empty() || ov.objectId == 0) continue;
                    std::vector<PickingVertex> pv;
                    pv.reserve(ov.vertices.size());
                    for (const auto& v : ov.vertices)
                        pv.push_back({{v.position[0], v.position[1], v.position[2]}});
                    hr = recordPickDraw(
                        false, ov.depthTestAgainstWorld, NativePickedDomain::WorldGizmoOrOverlay,
                        static_cast<std::uint32_t>(ov.objectId),
                        static_cast<std::uint32_t>(ov.gizmoAxisOrSubPartId),
                        ov.worldMatrix, 0.2f, pv, ov.indices, outSc);
                    if (FAILED(hr)) return hr;
                }

                // 9c. HUD Attachments & Minimap Overlay
                for (const auto& hud : packet.hudAttachments)
                {
                    if (!hud.pickable || hud.attachmentId == 0) continue;
                    const float x0 = std::round(hud.logicalX * packet.dpiScale);
                    const float y0 = std::round(hud.logicalY * packet.dpiScale);
                    const float x1 = x0 + std::round(hud.logicalWidth * packet.dpiScale);
                    const float y1 = y0 + std::round(hud.logicalHeight * packet.dpiScale);
                    std::vector<PickingVertex> pv = {
                        {{x0, y0, 0.1f}}, {{x1, y0, 0.1f}}, {{x1, y1, 0.1f}}, {{x0, y1, 0.1f}}};
                    std::vector<std::uint16_t> pi = {0, 1, 2, 0, 2, 3};
                    hr = recordPickDraw(
                        true, false, NativePickedDomain::HudAttachment,
                        static_cast<std::uint32_t>(hud.attachmentId), 0u,
                        makeIdentityMatrix4(), 0.10f, pv, pi, outSc);
                    if (FAILED(hr)) return hr;
                }

                if (packet.minimap.enabled && packet.minimap.widgetId != 0)
                {
                    const float mx0 = std::round(packet.minimap.logicalX * packet.dpiScale);
                    const float my0 = std::round(packet.minimap.logicalY * packet.dpiScale);
                    const float ms = std::round(packet.minimap.logicalSize * packet.dpiScale);
                    std::vector<PickingVertex> pv = {
                        {{mx0, my0, 0.1f}}, {{mx0 + ms, my0, 0.1f}}, {{mx0 + ms, my0 + ms, 0.1f}}, {{mx0, my0 + ms, 0.1f}}};
                    std::vector<std::uint16_t> pi = {0, 1, 2, 0, 2, 3};
                    hr = recordPickDraw(
                        true, false, NativePickedDomain::HudAttachment,
                        static_cast<std::uint32_t>(packet.minimap.widgetId), 0u,
                        makeIdentityMatrix4(), 0.10f, pv, pi, outSc);
                    if (FAILED(hr)) return hr;
                }
            }

            // 9d. 2D UI Widgets, Text Input Controls & Error Recovery Banner (respecting clip/scissor rects!)
            if (packet.loginAndRecovery.errorRecoveryBannerActive &&
                packet.loginAndRecovery.errorBannerWidgetId != 0)
            {
                const float bx = 8.0f;
                const float by = 4.0f;
                const float bw = std::max(32.0f, static_cast<float>(cfg.output.width) - 16.0f);
                const float bh = 14.0f;
                std::vector<PickingVertex> pv = {
                    {{bx, by, 0.05f}}, {{bx + bw, by, 0.05f}}, {{bx + bw, by + bh, 0.05f}}, {{bx, by + bh, 0.05f}}};
                std::vector<std::uint16_t> pi = {0, 1, 2, 0, 2, 3};
                hr = recordPickDraw(
                    true, false, NativePickedDomain::UiWidget,
                    static_cast<std::uint32_t>(packet.loginAndRecovery.errorBannerWidgetId),
                    static_cast<std::uint32_t>(packet.loginAndRecovery.retryButtonWidgetId),
                    makeIdentityMatrix4(), 0.05f, pv, pi, outSc);
                if (FAILED(hr)) return hr;
            }

            for (const auto& w : packet.uiWidgets)
            {
                if (!w.pickable || w.widgetId == 0) continue;
                NativeUiClipScissorStack pickClip;
                pickClip.beginFrame(cfg.output, packet.dpiScale);
                if (w.hasParentClip)
                {
                    pickClip.pushClipRectLogical(
                        static_cast<float>(w.parentLogicalClip.left),
                        static_cast<float>(w.parentLogicalClip.top),
                        static_cast<float>(w.parentLogicalClip.width()),
                        static_cast<float>(w.parentLogicalClip.height()));
                }
                if (w.hasChildClip)
                {
                    pickClip.pushClipRectLogical(
                        static_cast<float>(w.childLogicalClip.left),
                        static_cast<float>(w.childLogicalClip.top),
                        static_cast<float>(w.childLogicalClip.width()),
                        static_cast<float>(w.childLogicalClip.height()));
                }
                if (pickClip.shouldCullDraws()) continue;

                const float x0 = std::round(w.logicalX * packet.dpiScale);
                const float y0 = std::round(w.logicalY * packet.dpiScale);
                const float x1 = x0 + std::round(w.logicalWidth * packet.dpiScale);
                const float y1 = y0 + std::round(w.logicalHeight * packet.dpiScale);
                std::vector<PickingVertex> pv = {
                    {{x0, y0, 0.05f}}, {{x1, y0, 0.05f}}, {{x1, y1, 0.05f}}, {{x0, y1, 0.05f}}};
                std::vector<std::uint16_t> pi = {0, 1, 2, 0, 2, 3};
                hr = recordPickDraw(
                    true, false, NativePickedDomain::UiWidget,
                    static_cast<std::uint32_t>(w.widgetId),
                    static_cast<std::uint32_t>(w.subWidgetId),
                    makeIdentityMatrix4(), 0.05f, pv, pi,
                    pickClip.currentClipRect().toD3D12Rect());
                if (FAILED(hr)) return hr;
            }

            for (const auto& ti : packet.textInputs)
            {
                if (ti.widgetId == 0) continue;
                const float x0 = std::round(ti.logicalX * packet.dpiScale);
                const float y0 = std::round(ti.logicalY * packet.dpiScale);
                const float x1 = x0 + std::round(ti.logicalWidth * packet.dpiScale);
                const float y1 = y0 + std::round(ti.logicalHeight * packet.dpiScale);
                std::vector<PickingVertex> pv = {
                    {{x0, y0, 0.05f}}, {{x1, y0, 0.05f}}, {{x1, y1, 0.05f}}, {{x0, y1, 0.05f}}};
                std::vector<std::uint16_t> pi = {0, 1, 2, 0, 2, 3};
                hr = recordPickDraw(
                    true, false, NativePickedDomain::UiWidget,
                    static_cast<std::uint32_t>(ti.widgetId), 0u,
                    makeIdentityMatrix4(), 0.05f, pv, pi, outSc);
                if (FAILED(hr)) return hr;
            }

            // Record fenced 1x1 CopyTextureRegion for each cursor query
            transitionResource(mCmdList.Get(), mPickingColorTarget.Get(),
                D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);

            for (std::size_t q = 0; q < packet.pickingQueries.size(); ++q)
            {
                const std::uint32_t cx = std::min(packet.pickingQueries[q].cursorOutputX, cfg.output.width - 1u);
                const std::uint32_t cy = std::min(packet.pickingQueries[q].cursorOutputY, cfg.output.height - 1u);

                D3D12_TEXTURE_COPY_LOCATION dstLoc{};
                dstLoc.pResource = activePickingReadback.Get();
                dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                dstLoc.PlacedFootprint.Offset = static_cast<UINT64>(q) * 256ull;
                dstLoc.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R32G32B32A32_UINT;
                dstLoc.PlacedFootprint.Footprint.Width = 1u;
                dstLoc.PlacedFootprint.Footprint.Height = 1u;
                dstLoc.PlacedFootprint.Footprint.Depth = 1u;
                dstLoc.PlacedFootprint.Footprint.RowPitch = 256u;

                D3D12_TEXTURE_COPY_LOCATION srcLoc{};
                srcLoc.pResource = mPickingColorTarget.Get();
                srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                srcLoc.SubresourceIndex = 0;

                D3D12_BOX box{cx, cy, 0u, cx + 1u, cy + 1u, 1u};
                mCmdList->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, &box);
            }

            transitionResource(mCmdList.Get(), mPickingColorTarget.Get(),
                D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        }

        // Also record 1x1 hardware depth probes for any worldNameTags so outReceipt.evaluatedNameTagEffectiveAlphas
        // reports the exact GPU depth-tested alpha
        transitionResource(mCmdList.Get(), slotTargets->depth.Get(),
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);
        if (packet.loginAndRecovery.worldActive && !packet.worldNameTags.empty())
        {
            hr = ensureReadbackBufferCapacity(
                activeDepthProbeReadback, activeDepthProbeCapacity, packet.worldNameTags.size());
            if (FAILED(hr)) return hr;

            const std::array<float, 16> worldVP = multiplyRowMajor4x4(packet.worldView, packet.worldProj);
            for (std::size_t t = 0; t < packet.worldNameTags.size(); ++t)
            {
                float sx = 0.0f, sy = 0.0f, uvX = 0.5f, uvY = 0.5f, ndcZ = 0.5f;
                if (!projectWorldAnchorToOutputScreen(
                        packet.worldNameTags[t].worldAnchorPos, worldVP, cfg.output, sx, sy, uvX, uvY, ndcZ))
                {
                    continue;
                }
                const std::uint32_t dx = std::min(
                    static_cast<std::uint32_t>(uvX * static_cast<float>(cfg.render.width)),
                    cfg.render.width - 1u);
                const std::uint32_t dy = std::min(
                    static_cast<std::uint32_t>(uvY * static_cast<float>(cfg.render.height)),
                    cfg.render.height - 1u);

                D3D12_TEXTURE_COPY_LOCATION dstLoc{};
                dstLoc.pResource = activeDepthProbeReadback.Get();
                dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                dstLoc.PlacedFootprint.Offset = static_cast<UINT64>(t) * 256ull;
                dstLoc.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R32_FLOAT;
                dstLoc.PlacedFootprint.Footprint.Width = 1u;
                dstLoc.PlacedFootprint.Footprint.Height = 1u;
                dstLoc.PlacedFootprint.Footprint.Depth = 1u;
                dstLoc.PlacedFootprint.Footprint.RowPitch = 256u;

                D3D12_TEXTURE_COPY_LOCATION srcLoc{};
                srcLoc.pResource = slotTargets->depth.Get();
                srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                srcLoc.SubresourceIndex = 0;

                D3D12_BOX box{dx, dy, 0u, dx + 1u, dy + 1u, 1u};
                mCmdList->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, &box);
            }
        }

        // Record snapshot readback copies if requested
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT snapFp[3]{};
        UINT64 totalSnapBytes = 0;
        if (!packet.requestedSnapshots.empty())
        {
            const auto desc = mSnapshotColorTargets[0]->GetDesc();
            UINT64 singleBytes = 0;
            mDevice->GetCopyableFootprints(&desc, 0, 1, 0, &snapFp[0], nullptr, nullptr, &singleBytes);
            const UINT64 alignedSingle = (singleBytes + 511ull) & ~511ull;
            totalSnapBytes = alignedSingle * 3ull;

            if (!mSnapshotReadbackBuffer || mSnapshotReadbackCapacity < totalSnapBytes)
            {
                mSnapshotReadbackBuffer.Reset();
                D3D12_HEAP_PROPERTIES rbHeap{};
                rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
                D3D12_RESOURCE_DESC rbDesc{};
                rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                rbDesc.Width = totalSnapBytes;
                rbDesc.Height = 1;
                rbDesc.DepthOrArraySize = 1;
                rbDesc.MipLevels = 1;
                rbDesc.SampleDesc.Count = 1;
                rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                hr = mDevice->CreateCommittedResource(
                    &rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
                    D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&mSnapshotReadbackBuffer));
                if (FAILED(hr)) return hr;
                mSnapshotReadbackCapacity = totalSnapBytes;
            }

            for (UINT m = 0; m < 3u; ++m)
            {
                snapFp[m] = snapFp[0];
                snapFp[m].Offset = static_cast<UINT64>(m) * alignedSingle;

                transitionResource(mCmdList.Get(), mSnapshotColorTargets[m].Get(),
                    D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);

                D3D12_TEXTURE_COPY_LOCATION dstLoc{};
                dstLoc.pResource = mSnapshotReadbackBuffer.Get();
                dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                dstLoc.PlacedFootprint = snapFp[m];

                D3D12_TEXTURE_COPY_LOCATION srcLoc{};
                srcLoc.pResource = mSnapshotColorTargets[m].Get();
                srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                srcLoc.SubresourceIndex = 0;

                mCmdList->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);

                transitionResource(mCmdList.Get(), mSnapshotColorTargets[m].Get(),
                    D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
            }
        }

        // Leave finalColor in COPY_SOURCE as expected by FrameCommands::recycle and readbackSlotTextureBytes
        transitionResource(mCmdList.Get(), slotTargets->finalColor.Get(),
            D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);

        hr = mCmdList->Close();
        if (FAILED(hr)) return hr;

        const Id m6Res = mWorldExecutor->allocateNextReservation();
        mWorldExecutor->extendSlotReservation(worldReservation, m6Res);
        hr = mWorldExecutor->timeline()->submit(mCmdList.Get(), m6Res);
        if (FAILED(hr)) return hr;

        outReceipt.reservationId = worldReservation;
        outReceipt.m6ConsumerReservationId = m6Res;
        outReceipt.m6ArenaFenceValue = arenaFence;

        if (!asyncReadback)
        {
            if (deferFinalConsumerRetirement)
            {
                // Wait only for the M6 GPU passes (depth probes, picking, snapshots) to be ready
                // on the ready fence; final consumer retirement (finishConsumers + asset/arena retire)
                // occurs strictly AFTER the M7 presenter executes IDXGISwapChain3::Present!
                hr = mWorldExecutor->timeline()->waitReady(m6Res, 10000);
                if (FAILED(hr)) return hr;
                ++outReceipt.midFrameGpuDrainsPerTick;
            }
            else
            {
                hr = mWorldExecutor->timeline()->finishConsumers(m6Res);
                if (FAILED(hr)) return hr;
                hr = mWorldExecutor->timeline()->waitRetired(m6Res, 10000);
                if (FAILED(hr)) return hr;
                ++outReceipt.midFrameGpuDrainsPerTick;

                // Retire completed arena and asset cache resources for this frame fence
                hr = mAssetCache->retire(arenaFence);
                if (FAILED(hr)) return hr;
                hr = mResourceArena->retire(arenaFence);
                if (FAILED(hr)) return hr;
            }

            // Resolve hardware depth-tested name tag alphas (SynchronousImmediate)
            if (packet.loginAndRecovery.worldActive && !packet.worldNameTags.empty())
            {
                void* mappedDepth = nullptr;
                D3D12_RANGE dRange{0, static_cast<SIZE_T>(packet.worldNameTags.size() * 256u)};
                hr = mDepthProbeReadbackBuffer->Map(0, &dRange, &mappedDepth);
                if (SUCCEEDED(hr) && mappedDepth)
                {
                    const std::array<float, 16> worldVP = multiplyRowMajor4x4(packet.worldView, packet.worldProj);
                    for (std::size_t t = 0; t < packet.worldNameTags.size(); ++t)
                    {
                        float sx = 0.0f, sy = 0.0f, uvX = 0.5f, uvY = 0.5f, ndcZ = 0.5f;
                        if (!projectWorldAnchorToOutputScreen(
                                packet.worldNameTags[t].worldAnchorPos, worldVP, cfg.output, sx, sy, uvX, uvY, ndcZ))
                        {
                            outReceipt.evaluatedNameTagEffectiveAlphas.push_back(0.0f);
                            continue;
                        }
                        float gpuWorldDepth = 1.0f;
                        std::memcpy(
                            &gpuWorldDepth,
                            static_cast<const std::uint8_t*>(mappedDepth) + t * 256u,
                            sizeof(float));
                        const bool occluded = gpuWorldDepth < (ndcZ - packet.worldNameTags[t].depthBias);
                        const float effAlpha = packet.worldNameTags[t].badgeColor[3] *
                            (occluded ? packet.worldNameTags[t].occludedAlphaMultiplier : 1.0f);
                        outReceipt.evaluatedNameTagEffectiveAlphas.push_back(effAlpha);
                    }
                    D3D12_RANGE empty{0, 0};
                    mDepthProbeReadbackBuffer->Unmap(0, &empty);
                }
            }

            // Resolve 1x1 GPU picking results (SynchronousImmediate)
            if (!packet.pickingQueries.empty())
            {
                void* mappedPick = nullptr;
                D3D12_RANGE pRange{0, static_cast<SIZE_T>(packet.pickingQueries.size() * 256u)};
                hr = mPickingReadbackBuffer->Map(0, &pRange, &mappedPick);
                if (FAILED(hr)) return hr;

                for (std::size_t q = 0; q < packet.pickingQueries.size(); ++q)
                {
                    std::uint32_t raw[4]{};
                    std::memcpy(raw, static_cast<const std::uint8_t*>(mappedPick) + q * 256u, sizeof(raw));

                    NativeGpuPickingResult res{};
                    res.cursorOutputX = packet.pickingQueries[q].cursorOutputX;
                    res.cursorOutputY = packet.pickingQueries[q].cursorOutputY;
                    res.domain = static_cast<NativePickedDomain>(raw[0]);
                    res.primaryId = raw[1];
                    res.subPartId = raw[2];
                    std::memcpy(&res.normalizedDepth, &raw[3], sizeof(float));
                    res.validPick = (res.domain != NativePickedDomain::None && res.primaryId != 0u);
                    outReceipt.pickingResults.push_back(res);
                }
                D3D12_RANGE empty{0, 0};
                mPickingReadbackBuffer->Unmap(0, &empty);
            }
            outReceipt.resolvedReadbackSourceFrameNumber = packet.frameNumber;
        }
        else
        {
            // AsyncRingBufferedThreeSlot mode: zero mid-frame GPU drains on current frame N!
            if (!deferFinalConsumerRetirement)
            {
                hr = mWorldExecutor->timeline()->finishConsumers(m6Res);
                if (FAILED(hr)) return hr;
            }

            auto& writeSlot = mAsyncReadbackSlots[asyncWriteSlot];
            writeSlot.recordedFrameNumber = packet.frameNumber;
            writeSlot.recordedDeviceEpoch = packet.deviceEpoch;
            writeSlot.consumerReservationId = m6Res;
            writeSlot.arenaFenceValue = arenaFence;
            writeSlot.recordedNameTags = packet.worldNameTags;
            writeSlot.recordedPickingQueries = packet.pickingQueries;
            writeSlot.recordedWorldVP = multiplyRowMajor4x4(packet.worldView, packet.worldProj);
            writeSlot.recordedOutputExtent = cfg.output;
            writeSlot.valid = true;

            if (mAsyncFrameCounter >= 2ull &&
                mAsyncReadbackSlots[asyncRetiredSlot].valid &&
                mAsyncReadbackSlots[asyncRetiredSlot].recordedDeviceEpoch == packet.deviceEpoch &&
                mAsyncReadbackSlots[asyncRetiredSlot].recordedOutputExtent.width == cfg.output.width &&
                mAsyncReadbackSlots[asyncRetiredSlot].recordedOutputExtent.height == cfg.output.height)
            {
                auto& retSlot = mAsyncReadbackSlots[asyncRetiredSlot];
                if (retSlot.consumerReservationId > 0)
                {
                    hr = mWorldExecutor->timeline()->waitRetired(retSlot.consumerReservationId, 10000);
                    if (FAILED(hr)) return hr;
                }
                outReceipt.readbackResolvedFromRetiredSlot = true;
                outReceipt.readbackWarmupFallbackUsed = false;
                outReceipt.resolvedReadbackSourceFrameNumber = retSlot.recordedFrameNumber;

                if (packet.loginAndRecovery.worldActive && !retSlot.recordedNameTags.empty() && retSlot.depthProbeReadbackBuffer)
                {
                    void* mappedDepth = nullptr;
                    D3D12_RANGE dRange{0, static_cast<SIZE_T>(retSlot.recordedNameTags.size() * 256u)};
                    hr = retSlot.depthProbeReadbackBuffer->Map(0, &dRange, &mappedDepth);
                    if (SUCCEEDED(hr) && mappedDepth)
                    {
                        for (std::size_t t = 0; t < retSlot.recordedNameTags.size(); ++t)
                        {
                            float sx = 0.0f, sy = 0.0f, uvX = 0.5f, uvY = 0.5f, ndcZ = 0.5f;
                            if (!projectWorldAnchorToOutputScreen(
                                    retSlot.recordedNameTags[t].worldAnchorPos,
                                    retSlot.recordedWorldVP,
                                    retSlot.recordedOutputExtent,
                                    sx, sy, uvX, uvY, ndcZ))
                            {
                                outReceipt.evaluatedNameTagEffectiveAlphas.push_back(0.0f);
                                continue;
                            }
                            float gpuWorldDepth = 1.0f;
                            std::memcpy(
                                &gpuWorldDepth,
                                static_cast<const std::uint8_t*>(mappedDepth) + t * 256u,
                                sizeof(float));
                            const bool occluded = gpuWorldDepth < (ndcZ - retSlot.recordedNameTags[t].depthBias);
                            const float effAlpha = retSlot.recordedNameTags[t].badgeColor[3] *
                                (occluded ? retSlot.recordedNameTags[t].occludedAlphaMultiplier : 1.0f);
                            outReceipt.evaluatedNameTagEffectiveAlphas.push_back(effAlpha);
                        }
                        D3D12_RANGE empty{0, 0};
                        retSlot.depthProbeReadbackBuffer->Unmap(0, &empty);
                    }
                }

                if (!retSlot.recordedPickingQueries.empty() && retSlot.pickingReadbackBuffer)
                {
                    void* mappedPick = nullptr;
                    D3D12_RANGE pRange{0, static_cast<SIZE_T>(retSlot.recordedPickingQueries.size() * 256u)};
                    hr = retSlot.pickingReadbackBuffer->Map(0, &pRange, &mappedPick);
                    if (FAILED(hr)) return hr;

                    for (std::size_t q = 0; q < retSlot.recordedPickingQueries.size(); ++q)
                    {
                        std::uint32_t raw[4]{};
                        std::memcpy(raw, static_cast<const std::uint8_t*>(mappedPick) + q * 256u, sizeof(raw));

                        NativeGpuPickingResult res{};
                        res.cursorOutputX = retSlot.recordedPickingQueries[q].cursorOutputX;
                        res.cursorOutputY = retSlot.recordedPickingQueries[q].cursorOutputY;
                        res.domain = static_cast<NativePickedDomain>(raw[0]);
                        res.primaryId = raw[1];
                        res.subPartId = raw[2];
                        std::memcpy(&res.normalizedDepth, &raw[3], sizeof(float));
                        res.validPick = (res.domain != NativePickedDomain::None && res.primaryId != 0u);
                        outReceipt.pickingResults.push_back(res);
                    }
                    D3D12_RANGE empty{0, 0};
                    retSlot.pickingReadbackBuffer->Unmap(0, &empty);
                }
            }
            else
            {
                // First 2 frames warmup fallback: default unoccluded depth (1.0f) and empty pick
                outReceipt.readbackResolvedFromRetiredSlot = false;
                outReceipt.readbackWarmupFallbackUsed = true;
                outReceipt.resolvedReadbackSourceFrameNumber = 0;

                if (packet.loginAndRecovery.worldActive && !packet.worldNameTags.empty())
                {
                    const std::array<float, 16> worldVP = multiplyRowMajor4x4(packet.worldView, packet.worldProj);
                    for (std::size_t t = 0; t < packet.worldNameTags.size(); ++t)
                    {
                        float sx = 0.0f, sy = 0.0f, uvX = 0.5f, uvY = 0.5f, ndcZ = 0.5f;
                        if (!projectWorldAnchorToOutputScreen(
                                packet.worldNameTags[t].worldAnchorPos, worldVP, cfg.output, sx, sy, uvX, uvY, ndcZ))
                        {
                            outReceipt.evaluatedNameTagEffectiveAlphas.push_back(0.0f);
                            continue;
                        }
                        outReceipt.evaluatedNameTagEffectiveAlphas.push_back(packet.worldNameTags[t].badgeColor[3]);
                    }
                }
                for (std::size_t q = 0; q < packet.pickingQueries.size(); ++q)
                {
                    NativeGpuPickingResult res{};
                    res.cursorOutputX = packet.pickingQueries[q].cursorOutputX;
                    res.cursorOutputY = packet.pickingQueries[q].cursorOutputY;
                    res.domain = NativePickedDomain::None;
                    res.primaryId = 0;
                    res.subPartId = 0;
                    res.normalizedDepth = 1.0f;
                    res.validPick = false;
                    outReceipt.pickingResults.push_back(res);
                }
            }
            ++mAsyncFrameCounter;
        }

        // Resolve requested snapshot images and classify world vs overlay/HUD vs UI floater pixels
        // by comparing actual GPU stage buffers (Stage 0 vs Stage 1 vs Stage 2)
        if (!packet.requestedSnapshots.empty() && mSnapshotReadbackBuffer)
        {
            void* mappedSnap = nullptr;
            D3D12_RANGE sRange{0, static_cast<SIZE_T>(totalSnapBytes)};
            hr = mSnapshotReadbackBuffer->Map(0, &sRange, &mappedSnap);
            if (FAILED(hr)) return hr;

            const std::uint32_t snapW = snapFp[0].Footprint.Width;
            const std::uint32_t snapH = snapFp[0].Footprint.Height;
            std::array<std::vector<std::uint8_t>, 3> stageRgba{};
            for (UINT s = 0; s < 3u; ++s)
            {
                stageRgba[s].resize(static_cast<std::size_t>(snapW) * snapH * 4u);
                const auto* srcBase = static_cast<const std::uint8_t*>(mappedSnap) + snapFp[s].Offset;
                for (std::uint32_t y = 0; y < snapH; ++y)
                {
                    std::memcpy(
                        stageRgba[s].data() + static_cast<std::size_t>(y) * snapW * 4u,
                        srcBase + static_cast<std::size_t>(y) * snapFp[s].Footprint.RowPitch,
                        static_cast<std::size_t>(snapW) * 4u);
                }
            }

            auto pixelChanged = [](const std::uint8_t* a, const std::uint8_t* b) noexcept -> bool
            {
                return (std::abs(static_cast<int>(a[0]) - static_cast<int>(b[0])) > 2) ||
                       (std::abs(static_cast<int>(a[1]) - static_cast<int>(b[1])) > 2) ||
                       (std::abs(static_cast<int>(a[2]) - static_cast<int>(b[2])) > 2);
            };

            for (NativeSnapshotCaptureMode mode : packet.requestedSnapshots)
            {
                const UINT m = static_cast<UINT>(mode);

                NativeSnapshotCaptureOutput snapOut{};
                snapOut.mode = mode;
                snapOut.width = snapW;
                snapOut.height = snapH;
                snapOut.rgba8Pixels = stageRgba[m];

                for (std::uint32_t y = 0; y < snapH; ++y)
                {
                    for (std::uint32_t x = 0; x < snapW; ++x)
                    {
                        const std::size_t idx = (static_cast<std::size_t>(y) * snapW + x) * 4u;
                        const std::uint8_t* px = &snapOut.rgba8Pixels[idx];
                        if (px[0] < 4u && px[1] < 4u && px[2] < 4u)
                            continue;

                        // If capturing FullCompositeWithUi (m == 2), check if Stage 2 modified the pixel relative to Stage 1
                        if (m == 2u && pixelChanged(&stageRgba[2][idx], &stageRgba[1][idx]))
                        {
                            ++snapOut.uiFloaterPixelCount;
                            for (const auto& w : packet.uiWidgets)
                            {
                                if (w.kind != NativeUiWidgetKind::RttPreviewQuad)
                                    continue;
                                const int wx0 = static_cast<int>(std::round(w.logicalX * packet.dpiScale));
                                const int wy0 = static_cast<int>(std::round(w.logicalY * packet.dpiScale));
                                const int wx1 = wx0 + static_cast<int>(std::round(w.logicalWidth * packet.dpiScale));
                                const int wy1 = wy0 + static_cast<int>(std::round(w.logicalHeight * packet.dpiScale));
                                if (static_cast<int>(x) >= wx0 && static_cast<int>(x) < wx1 &&
                                    static_cast<int>(y) >= wy0 && static_cast<int>(y) < wy1)
                                {
                                    ++snapOut.rttPreviewPixelCount;
                                    break;
                                }
                            }
                        }
                        // If capturing Stage 1 or Stage 2 (m >= 1), check if Stage 1 modified the pixel relative to Stage 0
                        else if (m >= 1u && pixelChanged(&stageRgba[1][idx], &stageRgba[0][idx]))
                        {
                            ++snapOut.worldOverlayAndHudPixelCount;
                        }
                        else
                        {
                            ++snapOut.worldPixelCount;
                        }
                    }
                }

                outReceipt.capturedSnapshots.push_back(std::move(snapOut));
            }

            D3D12_RANGE empty{0, 0};
            mSnapshotReadbackBuffer->Unmap(0, &empty);
        }

        outReceipt.glTotalDependencies = glTracker.totalDependencies() +
            threadNativeGlAuditTracker().totalDependencies();
        outReceipt.glUnexpectedViolations = glTracker.unexpectedViolations() +
            threadNativeGlAuditTracker().unexpectedViolations();
        if (glScope.validate() != NativeGlIsolationCheck::Ready ||
            outReceipt.glUnexpectedViolations != 0)
        {
            return E_FAIL;
        }
        return S_OK;
    }
};

// ============================================================================
// 10. M2/M3 Frontend & Scene Profile Bridge into NativeM6FramePacket
// ============================================================================
inline bool translateFrontendFramePacketToM6FramePacket(
    const NativeFrontendFramePacket& frontendPacket,
    float dpiScale,
    NativeM6FramePacket& outM6Packet)
{
    if (!frontendPacket.valid() || !std::isfinite(dpiScale) || dpiScale < 1.0f || dpiScale > 2.0f)
        return false;

    outM6Packet.frameNumber = frontendPacket.frame.number;
    outM6Packet.deviceEpoch = frontendPacket.epoch;
    outM6Packet.dpiScale = dpiScale;
    outM6Packet.worldView = frontendPacket.camera.view;
    outM6Packet.worldProj = frontendPacket.camera.projection;
    outM6Packet.cameraOrigin = frontendPacket.camera.origin;
    outM6Packet.cameraForward = frontendPacket.camera.forward;
    outM6Packet.frontendUiDraws = frontendPacket.uiDraws;
    return true;
}

inline bool translateSceneProfilePacketToM6FramePacket(
    const NativeSceneProfilePacket& profilePacket,
    float dpiScale,
    NativeM6FramePacket& outM6Packet,
    NativeSceneProfileAdmissionResult* outAdmission = nullptr)
{
    const NativeSceneProfileAdmissionResult admission = evaluateSceneProfileAdmission(profilePacket);
    if (outAdmission)
        *outAdmission = admission;
    if (!admission.admitted())
        return false;

    return translateFrontendFramePacketToM6FramePacket(
        profilePacket.basePacket, dpiScale, outM6Packet);
}

} // namespace firedodo_native

#include "firedodo_native_main_window_presenter.h"

