// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// <FS:Firedodo>
// firedodo_viewer_d3d12_scopes_internal.h
// Lean, header-only viewer-facing D3D12 UI/RTT/snapshot RAII scopes and extern queries (ARCH C7).
// Intentionally free of <d3d12.h>, <d3dcompiler.h>, <dxgi*.h>, NGX headers, and firedodo_native_*.h
// so general viewer translation units never pull in the monolithic firedodo_render_bridge_internal.h hub.
#pragma once

#include <cstdint>

class LLGLTexture;
class LLVertexBuffer;

extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
extern bool firedodoIsNativeD3D12UiPassScopeActive() noexcept;
extern void firedodoSetNativeUiTrackedCullFace(uint32_t mode) noexcept;
extern void firedodoSetNativeUiTrackedPolygonWireframe(bool wireframe) noexcept;
extern void firedodoSetNativeUiCustomViewport(bool active, int32_t x, int32_t y, int32_t width, int32_t height) noexcept;
extern void firedodoRecordNativeD3D12BoundTargetOrMainClear(
    bool clearColor,
    const float (&rgba)[4],
    bool clearDepth,
    float depth) noexcept;

extern void firedodoNoteVboGpuArenaResident(const LLVertexBuffer* vb, uint64_t frameIndex) noexcept;
extern void firedodoMarkVboEligibleForColdCpuEviction(const LLVertexBuffer* vb, uint64_t frameIndex) noexcept;
extern void firedodoPinVboPreventColdCpuEviction(const LLVertexBuffer* vb) noexcept;
extern bool firedodoIsVboColdCpuEvicted(const LLVertexBuffer* vb) noexcept;
extern uint64_t firedodoFlushColdCpuVboEvictions(uint64_t frameIndex, uint64_t minColdFrames = 180u) noexcept;
extern uint64_t firedodoTrimVboPoolIdleFreeList(uint64_t maxReservedBytes = 16ULL * 1024ULL * 1024ULL) noexcept;
extern void firedodoQueryColdCpuVboEvictionStats(
    uint64_t* outEvictedCount,
    uint64_t* outCurrentlyEvictedBytes,
    uint64_t* outTotalReclaimedBytes,
    uint64_t* outRehydratedCount) noexcept;

#ifndef FIREDODO_DYNAMIC_UI_SUBPASS_SCOPE_DEFINED
#define FIREDODO_DYNAMIC_UI_SUBPASS_SCOPE_DEFINED

extern void firedodoSetNativeD3D12UiSubpass(uint8_t subpass) noexcept;
extern uint8_t firedodoGetNativeD3D12UiSubpass() noexcept;
extern uint8_t firedodoEnterDynamicNativeD3D12UiSubpass() noexcept;
extern void firedodoLeaveDynamicNativeD3D12UiSubpass(uint8_t prevSubpass) noexcept;
extern void firedodoRegisterLluiDynamicSubpassHooks(
    uint8_t (*enterFn)() noexcept,
    void (*leaveFn)(uint8_t prevSubpass) noexcept) noexcept;

struct FiredodoDynamicUiSubpassScope
{
    uint8_t prevSubpass = 0xFFu;

    explicit FiredodoDynamicUiSubpassScope(bool active = true) noexcept
        : prevSubpass(active ? firedodoEnterDynamicNativeD3D12UiSubpass() : 0xFFu)
    {
    }

    ~FiredodoDynamicUiSubpassScope() noexcept
    {
        if (prevSubpass != 0xFFu)
        {
            firedodoLeaveDynamicNativeD3D12UiSubpass(prevSubpass);
        }
    }

    FiredodoDynamicUiSubpassScope(const FiredodoDynamicUiSubpassScope&) = delete;
    FiredodoDynamicUiSubpassScope& operator=(const FiredodoDynamicUiSubpassScope&) = delete;
};

#endif // FIREDODO_DYNAMIC_UI_SUBPASS_SCOPE_DEFINED

#ifndef FIREDODO_WAVEC_VIEWER_RTT_SNAPSHOT_BRIDGE_DEFINED
#define FIREDODO_WAVEC_VIEWER_RTT_SNAPSHOT_BRIDGE_DEFINED

struct FiredodoNativeRtt3DPreviewParams
{
    float keyLightDirView[3] = { 0.45f, 0.55f, 0.703f }; // Studio key light dir in view/eye space (+Z toward camera)
    float keyLightColor[3]   = { 1.00f, 0.98f, 0.94f };
    float ambientColor[3]    = { 0.22f, 0.24f, 0.28f };
    float fillLightColor[3]  = { 0.28f, 0.32f, 0.40f };
    float rimLightColor[3]   = { 0.30f, 0.28f, 0.25f };
    float specularStrength   = 0.30f;
    float shininess          = 32.0f;
    bool  clearDepthOnBegin  = true;
    bool  doubleSided        = false;
};

struct FiredodoNativeRttGltfPreviewMaterialDesc
{
    float baseColorFactor[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    float emissiveFactor[3]  = { 0.0f, 0.0f, 0.0f };
    float metallicFactor     = 1.0f;
    float roughnessFactor    = 1.0f;
    float alphaCutoff        = 0.5f;
    float normalScale        = 1.0f;
    float occlusionStrength  = 1.0f;
    int   alphaMode          = 0; // 0 = OPAQUE, 1 = BLEND, 2 = MASK (LLGLTFMaterial::AlphaMode)
    bool  doubleSided        = false;
    LLGLTexture* baseColorTex         = nullptr;
    LLGLTexture* normalTex            = nullptr;
    LLGLTexture* metallicRoughnessTex = nullptr;
    LLGLTexture* emissiveTex          = nullptr;
};

// 3D Studio Lit + Depth-Buffered Offscreen RTT Preview API (implemented in firedodo_d3d12_cutover_core.cpp)
extern void firedodoBeginNativeRtt3DPreview(
    const FiredodoNativeRtt3DPreviewParams* params = nullptr) noexcept;
extern void firedodoEndNativeRtt3DPreview() noexcept;
extern bool firedodoIsNativeRtt3DPreviewActive() noexcept;

inline void firedodoBeginNativeRtt3DPreview(
    const float* keyLightDirView,
    const float* keyLightColorRgb,
    const float* ambientColorRgb,
    bool clearDepthOnBegin = true,
    bool doubleSided = false) noexcept
{
    FiredodoNativeRtt3DPreviewParams p{};
    if (keyLightDirView)
    {
        p.keyLightDirView[0] = keyLightDirView[0];
        p.keyLightDirView[1] = keyLightDirView[1];
        p.keyLightDirView[2] = keyLightDirView[2];
    }
    if (keyLightColorRgb)
    {
        p.keyLightColor[0] = keyLightColorRgb[0];
        p.keyLightColor[1] = keyLightColorRgb[1];
        p.keyLightColor[2] = keyLightColorRgb[2];
    }
    if (ambientColorRgb)
    {
        p.ambientColor[0] = ambientColorRgb[0];
        p.ambientColor[1] = ambientColorRgb[1];
        p.ambientColor[2] = ambientColorRgb[2];
    }
    p.clearDepthOnBegin = clearDepthOnBegin;
    p.doubleSided = doubleSided;
    firedodoBeginNativeRtt3DPreview(&p);
}

struct FiredodoNativeRtt3DPreviewScope
{
    bool active = false;

    explicit FiredodoNativeRtt3DPreviewScope(
        bool enable = true,
        const FiredodoNativeRtt3DPreviewParams* params = nullptr) noexcept
        : active(enable)
    {
        if (active)
        {
            firedodoBeginNativeRtt3DPreview(params);
        }
    }

    FiredodoNativeRtt3DPreviewScope(
        bool enable,
        const float* keyLightDirView,
        const float* keyLightColorRgb,
        const float* ambientColorRgb,
        bool clearDepthOnBegin = true,
        bool doubleSided = false) noexcept
        : active(enable)
    {
        if (active)
        {
            firedodoBeginNativeRtt3DPreview(
                keyLightDirView,
                keyLightColorRgb,
                ambientColorRgb,
                clearDepthOnBegin,
                doubleSided);
        }
    }

    ~FiredodoNativeRtt3DPreviewScope() noexcept
    {
        if (active)
        {
            firedodoEndNativeRtt3DPreview();
        }
    }

    FiredodoNativeRtt3DPreviewScope(const FiredodoNativeRtt3DPreviewScope&) = delete;
    FiredodoNativeRtt3DPreviewScope& operator=(const FiredodoNativeRtt3DPreviewScope&) = delete;
};

// Skinning matrix palette contract for 3D RTT previews:
// - floatsPerMatrix == 16: LLMatrix4 row-vector 4x4 (m[row*4 + col]; row 3 = translation tx,ty,tz,1; v' = v * M).
// - floatsPerMatrix == 12: 3x4 affine rows (3 * float4: row0, row1, row2 where v'.xyz = dot(float4(v,1), row0/1/2)).
// - useWeight4 == false: SL classic avatar TYPE_WEIGHT (1 float w: i0 = clamp(floor(w), 0, N-1), f = frac(w), i1 = min(i0+1, N-1)).
// - useWeight4 == true: Rigged mesh uploader TYPE_WEIGHT4 (float4 packed jointIdx = floor(c), weight = frac(c) per component).
// - showSkinWeightHeatmap == true: override diffuse vertex color with SL skin-weight joint rainbow/heatmap visualization.
extern void firedodoSetNativeRttSkinMatrixPalette(
    const float* matrices,
    uint32_t matrixCount,
    uint32_t floatsPerMatrix,
    bool useWeight4,
    bool showSkinWeightHeatmap = false) noexcept;
extern void firedodoClearNativeRttSkinMatrixPalette() noexcept;

struct FiredodoNativeRttSkinPaletteScope
{
    bool active = false;

    FiredodoNativeRttSkinPaletteScope(
        bool enable,
        const float* matrices,
        uint32_t matrixCount,
        uint32_t floatsPerMatrix,
        bool useWeight4,
        bool showSkinWeightHeatmap = false) noexcept
        : active(enable && matrices != nullptr && matrixCount > 0u)
    {
        if (active)
        {
            firedodoSetNativeRttSkinMatrixPalette(
                matrices,
                matrixCount,
                floatsPerMatrix,
                useWeight4,
                showSkinWeightHeatmap);
        }
    }

    ~FiredodoNativeRttSkinPaletteScope() noexcept
    {
        if (active)
        {
            firedodoClearNativeRttSkinMatrixPalette();
        }
    }

    FiredodoNativeRttSkinPaletteScope(const FiredodoNativeRttSkinPaletteScope&) = delete;
    FiredodoNativeRttSkinPaletteScope& operator=(const FiredodoNativeRttSkinPaletteScope&) = delete;
};

extern void firedodoSetNativeRttGltfPreviewMaterial(
    const FiredodoNativeRttGltfPreviewMaterialDesc& desc) noexcept;
extern void firedodoClearNativeRttGltfPreviewMaterial() noexcept;

inline void firedodoSetNativeRttGltfPreviewMaterial(
    const float baseColorFactor[4],
    float metallicFactor,
    float roughnessFactor,
    const float emissiveFactor[3],
    int alphaMode,
    float alphaCutoff,
    bool doubleSided,
    LLGLTexture* baseColorTex,
    LLGLTexture* normalTex,
    LLGLTexture* metallicRoughnessTex,
    LLGLTexture* emissiveTex,
    float normalScale = 1.0f,
    float occlusionStrength = 1.0f) noexcept
{
    FiredodoNativeRttGltfPreviewMaterialDesc desc{};
    if (baseColorFactor)
    {
        for (int i = 0; i < 4; ++i) desc.baseColorFactor[i] = baseColorFactor[i];
    }
    if (emissiveFactor)
    {
        for (int i = 0; i < 3; ++i) desc.emissiveFactor[i] = emissiveFactor[i];
    }
    desc.metallicFactor = metallicFactor;
    desc.roughnessFactor = roughnessFactor;
    desc.alphaCutoff = alphaCutoff;
    desc.normalScale = normalScale;
    desc.occlusionStrength = occlusionStrength;
    desc.alphaMode = alphaMode;
    desc.doubleSided = doubleSided;
    desc.baseColorTex = baseColorTex;
    desc.normalTex = normalTex;
    desc.metallicRoughnessTex = metallicRoughnessTex;
    desc.emissiveTex = emissiveTex;
    firedodoSetNativeRttGltfPreviewMaterial(desc);
}

struct FiredodoNativeRttGltfPreviewMaterialScope
{
    bool active = false;

    FiredodoNativeRttGltfPreviewMaterialScope(
        bool enable,
        const FiredodoNativeRttGltfPreviewMaterialDesc& desc) noexcept
        : active(enable)
    {
        if (active)
        {
            firedodoSetNativeRttGltfPreviewMaterial(desc);
        }
    }

    ~FiredodoNativeRttGltfPreviewMaterialScope() noexcept
    {
        if (active)
        {
            firedodoClearNativeRttGltfPreviewMaterial();
        }
    }

    FiredodoNativeRttGltfPreviewMaterialScope(const FiredodoNativeRttGltfPreviewMaterialScope&) = delete;
    FiredodoNativeRttGltfPreviewMaterialScope& operator=(const FiredodoNativeRttGltfPreviewMaterialScope&) = delete;
};

// Marks the boundary in render_ui_3d() between world-space 3D overlays (property lines, parcel walls,
// tracker beacons — depth-tested against upsampled world uiDsv) and attached HUD rendering (clean depth).
extern void firedodoMarkNativeUi3DWorldOverlayEndBeforeHud() noexcept;

// Depth snapshot readback (near=0 -> far=255 grayscale RGB8/RGBA8, or 24-bit RGB depth) & silent offscreen snapshot present suppression.
extern bool firedodoReadbackNativeD3D12DepthTargetRGB8(
    uint8_t* dstRgb8OrRgba8,
    uint32_t width,
    uint32_t height,
    int channels = 3,
    bool encode24Bit = false) noexcept;
extern void firedodoSetSuppressSwapChainPresentForSnapshot(bool suppress) noexcept;
extern bool firedodoIsSuppressSwapChainPresentForSnapshot() noexcept;

struct FiredodoSuppressSwapChainPresentScope
{
    bool active = false;
    bool prevSuppressed = false;

    explicit FiredodoSuppressSwapChainPresentScope(bool suppress = true) noexcept
        : active(suppress)
    {
        if (active)
        {
            prevSuppressed = firedodoIsSuppressSwapChainPresentForSnapshot();
            firedodoSetSuppressSwapChainPresentForSnapshot(true);
        }
    }

    ~FiredodoSuppressSwapChainPresentScope() noexcept
    {
        if (active)
        {
            firedodoSetSuppressSwapChainPresentForSnapshot(prevSuppressed);
        }
    }

    FiredodoSuppressSwapChainPresentScope(const FiredodoSuppressSwapChainPresentScope&) = delete;
    FiredodoSuppressSwapChainPresentScope& operator=(const FiredodoSuppressSwapChainPresentScope&) = delete;
};

// The loading screen is not the world, whatever the login has come to. The login sets STATE_STARTED and may then draw
// the loading screen twice more. Such a picture has nothing collected; handed over as the world, it started every pass
// of the world on nothing, and the next picture met what that left behind. Main thread only.
extern void firedodoSetLoadingScreenPicture(bool loadingScreen) noexcept;
extern bool firedodoIsLoadingScreenPicture() noexcept;

struct FiredodoLoadingScreenPictureScope
{
    const bool before = firedodoIsLoadingScreenPicture();

    FiredodoLoadingScreenPictureScope() noexcept { firedodoSetLoadingScreenPicture(true); }
    ~FiredodoLoadingScreenPictureScope() noexcept { firedodoSetLoadingScreenPicture(before); }

    FiredodoLoadingScreenPictureScope(const FiredodoLoadingScreenPictureScope&) = delete;
    FiredodoLoadingScreenPictureScope& operator=(const FiredodoLoadingScreenPictureScope&) = delete;
};

#endif // FIREDODO_WAVEC_VIEWER_RTT_SNAPSHOT_BRIDGE_DEFINED
// </FS:Firedodo>
