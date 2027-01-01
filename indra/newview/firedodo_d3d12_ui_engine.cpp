// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_ui_engine.cpp
 * @brief Native D3D12 Retained UI Engine, HUD/RTT Replay, and Resident World Media Paints (M2c)
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_pso_library_internal.h"
#include "firedodo_d3d12_bcn_disk_cache_internal.h"
#include "firedodo_d3d12_ui_engine_internal.h"
#include "firedodo_d3d12_root_sig_helper_internal.h"
#include "firedodo_d3d12_bc5_trials.h"
#include "firedodo_d3d12_debug_text_sample_gpu.h"
#include "firedodo_d3d12_login_media_gpu.h"
#include "firedodo_native_media_paint.h"
#include "firedodo_d3d12_startup_screen.h"
#include "firedodo_d3d12_startup_ui_scope.h"
#include "firedodo_d3d12_startup_menu.h"
#include "firedodo_sky_beacon_probe.h"
#include "firedodo_viewer_texture_inbox.h"
#include "llviewercontrol.h"
#include "llviewerwindow.h"
#include "llappviewer.h"
#include "llgl.h"
#include "llframetimer.h"
#include "llerror.h"
#include "llvertexbuffer.h"
#include "llimagegl.h"
#include "llimage.h"
#include "llrendertarget.h"
#include "llviewertexture.h"
#include "llviewertexturelist.h"
#include "llglslshader.h"
#include "llviewershadermgr.h"
#include "pipeline.h"
#include "lldrawpoolalpha.h"
#include "lluuid.h"
#define XXH_INLINE_ALL
#include "xxhash/xxhash.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <d3dcompiler.h>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include <wrl/client.h>

extern void firedodoBumpLluiTreeMutationEpoch() noexcept;
extern bool gSnapshot;
extern bool gHeadlessClient;
extern void firedodoQueryVertexBufferSerialAndEpoch(
    const LLVertexBuffer* vb,
    uint64_t& outSerial,
    uint32_t& outEpoch) noexcept;

using namespace firedodo_d3d12_cutover;
using firedodo_d3d12_bc5::kTableSize;

// ============================================================================
// Common Native D3D12 UI Leaf Engine (Zero-OpenGL Cutover)
// ============================================================================

using FiredodoNativeUiStageFullImageFn = void (*)(
    const LLImageGL* owner,
    U32 texName,
    S32 width,
    S32 height,
    S32 formatInternal,
    U32 formatPrimary,
    U32 formatType,
    S32 components,
    bool isCompressed,
    const U8* srcPixels,
    U32 srcBytes,
    S32 addressMode,
    S32 filterOption,
    bool useMipMaps) noexcept;

using FiredodoNativeUiStageSubImageFn = void (*)(
    const LLImageGL* owner,
    U32 texName,
    S32 texWidth,
    S32 texHeight,
    S32 dataWidth,
    S32 dataHeight,
    S32 xPos,
    S32 yPos,
    S32 width,
    S32 height,
    S32 formatInternal,
    U32 formatPrimary,
    U32 formatType,
    S32 components,
    const U8* datap,
    S32 addressMode,
    S32 filterOption) noexcept;

using FiredodoNativeUiCopyFromFramebufferFn = void (*)(
    const LLImageGL* owner,
    U32 texName,
    S32 texWidth,
    S32 texHeight,
    S32 dstX,
    S32 dstY,
    S32 srcX,
    S32 srcY,
    S32 width,
    S32 height,
    S32 addressMode,
    S32 filterOption) noexcept;

using FiredodoNativeUiUpdateSamplerFn = void (*)(
    const LLImageGL* owner,
    U32 texName,
    S32 addressMode,
    S32 filterOption) noexcept;

using FiredodoNativeUiRetireTextureFn = void (*)(
    const LLImageGL* owner,
    U32 texName) noexcept;

extern void firedodoRegisterNativeD3D12UiTextureHooks(
    FiredodoNativeUiStageFullImageFn stageFullFn,
    FiredodoNativeUiStageSubImageFn stageSubFn,
    FiredodoNativeUiCopyFromFramebufferFn copyFbFn,
    FiredodoNativeUiUpdateSamplerFn updateSamplerFn,
    FiredodoNativeUiRetireTextureFn retireFn) noexcept;

using FiredodoNativeRttRegisterFn = void (*)(
    const LLRenderTarget* target,
    U32 fboId,
    U32 colorTexId,
    U32 depthTexId,
    U32 resX,
    U32 resY,
    U32 colorFormat,
    bool useDepth) noexcept;

using FiredodoNativeRttBindFn = void (*)(const LLRenderTarget* target) noexcept;

using FiredodoNativeRttClearFn = void (*)(
    const LLRenderTarget* target,
    bool clearColor,
    bool clearDepth) noexcept;

using FiredodoNativeRttRetireFn = void (*)(
    const LLRenderTarget* target,
    U32 fboId,
    U32 colorTexId,
    U32 depthTexId) noexcept;

extern void firedodoRegisterNativeD3D12RenderTargetHooks(
    FiredodoNativeRttRegisterFn registerFn,
    FiredodoNativeRttBindFn bindFn,
    FiredodoNativeRttClearFn clearFn,
    FiredodoNativeRttRetireFn retireFn) noexcept;

using FiredodoNativeUiVertexDrawFn = void (*)(
    const LLVertexBuffer* vb,
    U32 mode,
    bool indexed,
    U32 firstOrStart,
    U32 endVertex,
    U32 count,
    U32 indicesOffset,
    U32 typeMask,
    U32 numVerts,
    U32 numIndices,
    U32 indicesStride,
    const U8* mappedVertexData,
    const U8* mappedIndexData,
    const U32* offsets) noexcept;

extern void firedodoRegisterNativeD3D12UiVertexDrawHook(FiredodoNativeUiVertexDrawFn drawFn) noexcept;

extern void firedodoQueryNativeUiTrackedGlState(
    bool& outBlendEnabled,
    bool& outCullEnabled,
    U32& outCullFaceMode,
    bool& outWireframe,
    bool& outDepthEnabled,
    bool& outDepthWrite,
    U32& outDepthFunc,
    bool& outScissorEnabled,
    S32 (&outScissorBox)[4]) noexcept;

extern void firedodoQueryNativeUiBoundShaderSemantics(
    U32& outShaderKind,
    F32 (&outDiffuseColor)[4],
    F32 (&outClipPlane)[4],
    F32& outMinimumAlpha) noexcept;

extern void firedodoQueryNativeUiRenderState(
    F32 (&outMvp)[16],
    F32 (&outModelView)[16],
    F32 (&outTexture0)[16],
    U8& outBlendColorSrc,
    U8& outBlendColorDst,
    U8& outBlendAlphaSrc,
    U8& outBlendAlphaDst,
    U8& outColorWriteMask,
    bool& outTex0Pending,
    bool& outTex0BindDepth,
    bool& outTex0ExplicitAddress,
    bool& outTex0ExplicitFilter,
    bool& outTex0HasMipMaps,
    S32& outTex0AddressMode,
    S32& outTex0FilterOption,
    U32& outTex0Name,
    const LLTexture*& outTex0OwnerTexture,
    const LLImageGL*& outTex0OwnerImageGL,
    const LLRenderTarget*& outTex0OwnerRenderTarget) noexcept;

extern void firedodoQueryNativeUiTexUnitSlot(
    U32 unitIndex,
    bool& outPending,
    bool& outBindDepth,
    bool& outExplicitAddress,
    bool& outExplicitFilter,
    bool& outHasMipMaps,
    S32& outAddressMode,
    S32& outFilterOption,
    U32& outTexName,
    const LLTexture*& outOwnerTexture,
    const LLImageGL*& outOwnerImageGL,
    const LLRenderTarget*& outOwnerRenderTarget) noexcept;

extern void firedodoResetNativeUiRenderStateForTest() noexcept;
extern S32 gGLViewport[4];

using FiredodoHudGltfShaderHitProbe = void (*)(S32, const F32*, const F32*, F32) noexcept;
using FiredodoHudMaskHighlightProbe = void (*)(bool, U32, U32, U32) noexcept;

namespace firedodo_d3d12_cutover
{
    FiredodoD3D12UiBatchRecorder& FiredodoD3D12UiBatchRecorder::instance() noexcept
    {
        static FiredodoD3D12UiBatchRecorder sRecorder;
        return sRecorder;
    }
} // namespace firedodo_d3d12_cutover

namespace
{
    struct WorldTexRegistryLockGuard
    {
        FiredodoD3D12NativeCutoverState& st;
        explicit WorldTexRegistryLockGuard(FiredodoD3D12NativeCutoverState& s) noexcept : st(s)
        {
            firedodoUiCoreLockWorldTexRegistry(st);
        }
        ~WorldTexRegistryLockGuard() noexcept
        {
            firedodoUiCoreUnlockWorldTexRegistry(st);
        }
        WorldTexRegistryLockGuard(const WorldTexRegistryLockGuard&) = delete;
        WorldTexRegistryLockGuard& operator=(const WorldTexRegistryLockGuard&) = delete;
    };
} // namespace

namespace
{
    thread_local FiredodoHudGltfShaderHitProbe sHudGltfShaderHitProbeForTest = nullptr;
    thread_local FiredodoHudMaskHighlightProbe sHudMaskHighlightProbeForTest = nullptr;

    struct NativeUiHudGltfDrawEntry
    {
        const LLVertexBuffer* vb = nullptr;
        U32 indicesOffset = 0u;
        U32 indexCount = 0u;
        F32 baseColorTransform[8] = {1.f, 1.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f};
        F32 baseColorSrgb[4] = {1.f, 1.f, 1.f, 1.f};
        S32 alphaMode = 0;
        F32 alphaCutoff = 0.5f;
    };

    struct NativeUiHudGltfTable
    {
        std::mutex mutex;
        bool active = false;
        std::vector<NativeUiHudGltfDrawEntry> entries;
    };

    NativeUiHudGltfTable& hudGltfTable() noexcept
    {
        static NativeUiHudGltfTable* const sTable = new NativeUiHudGltfTable();
        return *sTable;
    }

    float linearChannelToSrgb(float c) noexcept
    {
        if (!(c > 0.0f)) return 0.0f;
        if (c >= 1.0f) return 1.0f;
        return (c <= 0.0031308f) ? (12.92f * c) : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
    }
} // namespace

FiredodoHudGltfShaderHitProbe firedodoExchangeHudGltfShaderHitProbeForTest(
    FiredodoHudGltfShaderHitProbe probe) noexcept
{
    auto previous = sHudGltfShaderHitProbeForTest;
    sHudGltfShaderHitProbeForTest = probe;
    return previous;
}

FiredodoHudMaskHighlightProbe firedodoExchangeHudMaskHighlightProbeForTest(
    FiredodoHudMaskHighlightProbe probe) noexcept
{
    auto previous = sHudMaskHighlightProbeForTest;
    sHudMaskHighlightProbeForTest = probe;
    return previous;
}

void firedodoBeginNativeUiHudGltfScope() noexcept
{
    auto& tbl = hudGltfTable();
    std::lock_guard<std::mutex> lock(tbl.mutex);
    tbl.active = true;
    tbl.entries.clear();
}

void firedodoRegisterNativeUiHudGltfDraw(
    const LLVertexBuffer* vb,
    U32 indicesOffset,
    U32 indexCount,
    const F32 (&baseColorTransform)[8],
    const F32 (&baseColorLinear)[4],
    S32 alphaMode,
    F32 alphaCutoff) noexcept
{
    if (!vb || indexCount == 0u) return;
    auto& tbl = hudGltfTable();
    std::lock_guard<std::mutex> lock(tbl.mutex);
    if (!tbl.active) return;
    NativeUiHudGltfDrawEntry e{};
    e.vb = vb;
    e.indicesOffset = indicesOffset;
    e.indexCount = indexCount;
    std::memcpy(e.baseColorTransform, baseColorTransform, sizeof(e.baseColorTransform));
    e.baseColorSrgb[0] = linearChannelToSrgb(baseColorLinear[0]);
    e.baseColorSrgb[1] = linearChannelToSrgb(baseColorLinear[1]);
    e.baseColorSrgb[2] = linearChannelToSrgb(baseColorLinear[2]);
    e.baseColorSrgb[3] = std::clamp(baseColorLinear[3], 0.0f, 1.0f);
    e.alphaMode = alphaMode;
    e.alphaCutoff = alphaCutoff;
    tbl.entries.push_back(e);
}

void firedodoEndNativeUiHudGltfScope() noexcept
{
    auto& tbl = hudGltfTable();
    std::lock_guard<std::mutex> lock(tbl.mutex);
    tbl.active = false;
    tbl.entries.clear();
}

bool firedodoLookupNativeUiHudGltfDraw(
    const LLVertexBuffer* vb,
    U32 indicesOffset,
    U32 indexCount,
    F32 (&outTransform)[8],
    F32 (&outBaseColorSrgb)[4],
    S32& outAlphaMode,
    F32& outAlphaCutoff) noexcept
{
    if (!vb) return false;
    auto& tbl = hudGltfTable();
    std::lock_guard<std::mutex> lock(tbl.mutex);
    if (!tbl.active || tbl.entries.empty()) return false;
    for (const auto& e : tbl.entries)
    {
        if (e.vb == vb && e.indicesOffset == indicesOffset && e.indexCount == indexCount)
        {
            std::memcpy(outTransform, e.baseColorTransform, sizeof(outTransform));
            std::memcpy(outBaseColorSrgb, e.baseColorSrgb, sizeof(outBaseColorSrgb));
            outAlphaMode = e.alphaMode;
            outAlphaCutoff = e.alphaCutoff;
            return true;
        }
    }
    return false;
}

namespace
{
    struct NativeUiHudBoundShaderInfo
    {
        bool isHudShader = false;
        bool isHudPbr = false;
        bool isHudPbrOpaque = false;
        bool isHudFullbright = false;
        bool isHudFullbrightShiny = false;
        bool isHudFullbrightAlphaMask = false;
        bool isHudFullbrightAlphaMaskBlended = false;
    };

    bool matchesShaderProgramOrVariant(const LLGLSLShader* cur, const LLGLSLShader& prog) noexcept
    {
        if (!cur) return false;
        if (cur == &prog || cur == prog.mRiggedVariant) return true;
        for (const auto& v : prog.mGLTFVariants)
        {
            if (cur == &v) return true;
        }
        return false;
    }

    NativeUiHudBoundShaderInfo classifyNativeUiBoundHudShader(const LLGLSLShader* curShader) noexcept
    {
        NativeUiHudBoundShaderInfo info{};
        if (!curShader) return info;

        const std::string& name = curShader->mName;
        if (matchesShaderProgramOrVariant(curShader, gHUDPBROpaqueProgram) ||
            name.find("HUD PBR Opaque") != std::string::npos)
        {
            info.isHudShader = true;
            info.isHudPbr = true;
            info.isHudPbrOpaque = true;
        }
        else if (matchesShaderProgramOrVariant(curShader, gHUDPBRAlphaProgram) ||
                 name.find("HUD PBR") != std::string::npos)
        {
            info.isHudShader = true;
            info.isHudPbr = true;
        }
        else if (matchesShaderProgramOrVariant(curShader, gHUDFullbrightShinyProgram) ||
                 name.find("HUD Fullbright Shiny") != std::string::npos)
        {
            info.isHudShader = true;
            info.isHudFullbrightShiny = true;
        }
        else if (matchesShaderProgramOrVariant(curShader, gHUDFullbrightAlphaMaskAlphaProgram) ||
                 name.find("HUD Fullbright Alpha Mask Alpha") != std::string::npos)
        {
            info.isHudShader = true;
            info.isHudFullbrightAlphaMaskBlended = true;
        }
        else if (matchesShaderProgramOrVariant(curShader, gHUDFullbrightAlphaMaskProgram) ||
                 name.find("HUD Fullbright Alpha Mask") != std::string::npos)
        {
            info.isHudShader = true;
            info.isHudFullbrightAlphaMask = true;
        }
        else if (matchesShaderProgramOrVariant(curShader, gHUDFullbrightProgram) ||
                 name.find("HUD Fullbright") != std::string::npos)
        {
            info.isHudShader = true;
            info.isHudFullbright = true;
        }
        else if (matchesShaderProgramOrVariant(curShader, gHUDAlphaProgram) ||
                 name.find("HUD Alpha") != std::string::npos)
        {
            info.isHudShader = true;
        }
        return info;
    }
} // namespace

void firedodoQueryNativeUiBoundShaderTextureRouting(
    U32& outIndexedTextureChannels,
    S32& outDiffuseMapChannel,
    bool& outIsHudPbr,
    bool& outIsHudPbrOpaque) noexcept
{
    outIndexedTextureChannels = 0u;
    outDiffuseMapChannel = -1;
    outIsHudPbr = false;
    outIsHudPbrOpaque = false;

    const LLGLSLShader* curShader = LLGLSLShader::sCurBoundShaderPtr;
    if (!curShader) return;

    if ((curShader->mAttributeMask & LLVertexBuffer::MAP_TEXTURE_INDEX) != 0u &&
        curShader->mFeatures.mIndexedTextureChannels > 1)
    {
        outIndexedTextureChannels = static_cast<U32>(curShader->mFeatures.mIndexedTextureChannels);
    }

    if (LLShaderMgr::DIFFUSE_MAP >= 0 &&
        static_cast<std::size_t>(LLShaderMgr::DIFFUSE_MAP) < curShader->mTexture.size())
    {
        outDiffuseMapChannel = curShader->mTexture[LLShaderMgr::DIFFUSE_MAP];
    }

    const NativeUiHudBoundShaderInfo hudInfo = classifyNativeUiBoundHudShader(curShader);
    outIsHudPbr = hudInfo.isHudPbr;
    outIsHudPbrOpaque = hudInfo.isHudPbrOpaque;
}

namespace
{
    constexpr U32 kUiGlNever          = 0x0200u;
    constexpr U32 kUiGlLess           = 0x0201u;
    constexpr U32 kUiGlEqual          = 0x0202u;
    constexpr U32 kUiGlLequal         = 0x0203u;
    constexpr U32 kUiGlGreater        = 0x0204u;
    constexpr U32 kUiGlNotequal       = 0x0205u;
    constexpr U32 kUiGlGequal         = 0x0206u;
    constexpr U32 kUiGlAlways         = 0x0207u;

    constexpr U32 kUiGlFront          = 0x0404u;
    constexpr U32 kUiGlBack           = 0x0405u;
    constexpr U32 kUiGlFrontAndBack   = 0x0408u;

    std::atomic<bool> sNativeMediaPaintReady{false};
    std::atomic<bool> sResidentWorldMediaPending{false};
    constexpr U32 kUiGlUnsignedByte   = 0x1401u;
    constexpr U32 kUiGlFloat          = 0x1406u;
    constexpr U32 kUiGlRed            = 0x1903u;
    constexpr U32 kUiGlAlpha          = 0x1906u;
    constexpr U32 kUiGlRgb            = 0x1907u;
    constexpr U32 kUiGlRgba           = 0x1908u;
    constexpr U32 kUiGlLuminance      = 0x1909u;
    constexpr U32 kUiGlLuminanceAlpha = 0x190Au;
    constexpr U32 kUiGlAlpha8         = 0x803Cu;
    constexpr U32 kUiGlLuminance8     = 0x8040u;
    constexpr U32 kUiGlLuminance8Alpha8 = 0x8045u;
    constexpr U32 kUiGlRgb8           = 0x8051u;
    constexpr U32 kUiGlRgba8          = 0x8058u;
    constexpr U32 kUiGlBgr            = 0x80E0u;
    constexpr U32 kUiGlBgra           = 0x80E1u;
    constexpr U32 kUiGlRg             = 0x8227u;
    constexpr U32 kUiGlUint8888       = 0x8035u;
    constexpr U32 kUiGlUint8888Rev    = 0x8367u;
    constexpr U32 kUiGlDxt1Rgb        = 0x83F0u;
    constexpr U32 kUiGlDxt1Rgba       = 0x83F1u;
    constexpr U32 kUiGlDxt3Rgba       = 0x83F2u;
    constexpr U32 kUiGlDxt5Rgba       = 0x83F3u;

    struct NativeUiVertex
    {
        float pos[3];
        float uv[2];
        U32 rgba;
    };
    static_assert(sizeof(NativeUiVertex) == 24u, "NativeUiVertex must be 24 bytes");

    struct alignas(256) NativeUiDrawCb
    {
        float mvp[16];
        float mv[16];
        float tex0[16];
        float diffuseColor[4];
        float clipPlane[4];
        float minimumAlpha;
        U32 shaderKind;
        U32 samplerIndex;
        U32 untextured;
        U32 offscreenFlipY;
        U32 reverseZ;
        U32 pad[2];
    };
    static_assert(sizeof(NativeUiDrawCb) == 256u, "NativeUiDrawCb must be 256 bytes");

    struct NativeUi3DVertex
    {
        float pos[3];
        float normal[3];
        float tangent[4];
        float uv[2];
        U32 rgba;
    };
    static_assert(sizeof(NativeUi3DVertex) == 52u, "NativeUi3DVertex must be 52 bytes");

    struct alignas(256) NativeUi3DDrawCb
    {
        float mvp[16];
        float mv[16];
        float normalMat[12];
        float tex0[16];
        float diffuseColor[4];
        float keyLightDirAndSpec[4];
        float keyLightColorAndShininess[4];
        float ambientColorAndFlags[4];
        float fillLightColorAndPad[4];
        float rimLightColorAndPad[4];
        float gltfBaseColorFactor[4];
        float gltfEmissiveAndAlphaCutoff[4];
        float gltfPbrParams[4];
        U32 modeFlags[4];
        U32 samplerIndices[4];
        U8 padTo512[96];
    };
    static_assert(sizeof(NativeUi3DDrawCb) == 512u, "NativeUi3DDrawCb must be 512 bytes");

    struct NativeUi3DTexRef
    {
        bool present = false;
        bool pending = false;
        bool isUiLayoutTex = false;
        bool hadOwner = false;
        S32 addressMode = 0;
        S32 filterOption = 1;
        U32 texName = 0u;
        U64 worldKey = 0u;
    };

    struct NativeUi3DPreviewPayload
    {
        FiredodoNativeRtt3DPreviewParams studio{};
        bool isGltfPbr = false;
        bool isOpaqueFullbright = false;
        bool wasSkinned = false;
        float baseColorFactor[4] = {1.f, 1.f, 1.f, 1.f};
        float emissiveFactor[3] = {0.f, 0.f, 0.f};
        float metallicFactor = 1.f;
        float roughnessFactor = 1.f;
        float alphaCutoff = 0.5f;
        float normalScale = 1.f;
        float occlusionStrength = 1.f;
        int alphaMode = 0;
        NativeUi3DTexRef pbrTex[4]{};
    };

    inline std::atomic<bool> sRtt3DPreviewActiveAtomic{false};

    struct NativeUiPsoKey
    {
        U64 lo = 0u;
        U64 hi = 0u;
        bool operator==(const NativeUiPsoKey& o) const noexcept
        {
            return lo == o.lo && hi == o.hi;
        }
    };

    struct NativeUiPsoKeyHash
    {
        std::size_t operator()(const NativeUiPsoKey& k) const noexcept
        {
            const U64 h = k.lo ^ (k.hi * 0x9E3779B97F4A7C15ull + (k.lo << 6) + (k.lo >> 2));
            return static_cast<std::size_t>(h);
        }
    };

    struct PendingUiSubRect
    {
        U32 x = 0u;
        U32 y = 0u;
        U32 w = 0u;
        U32 h = 0u;
        U64 serial = 0u;
        std::vector<U8> rgba;
    };

    constexpr U64 kMaxProactiveDrainBytesPerFrame = 8ull * 1024ull * 1024ull;
    // The UI cache mutex protects held source capacity and all binding lifetimes.
    std::size_t sResidentWorldMediaBackingBytes = 0u;

    struct ResidentWorldMediaPaint
    {
        U64 key = 0u;
        U64 slotGeneration = 0u;
        U64 bindingSerial = 0u;
        U64 stagedRevision = 0u;
        U64 pendingRevision = 0u;
        U32 slot = 0u;
        std::shared_ptr<firedodo_d3d12_cutover::GpuBcnMediaRefreshState> bc1;
    };

    struct RetainedWorldMediaPaint final : ResidentWorldMediaPaint
    {
        explicit RetainedWorldMediaPaint(const ResidentWorldMediaPaint& paint) noexcept
            : ResidentWorldMediaPaint(paint)
        {
        }

        RetainedWorldMediaPaint(const RetainedWorldMediaPaint&) = delete;
        RetainedWorldMediaPaint& operator=(const RetainedWorldMediaPaint&) = delete;

        ~RetainedWorldMediaPaint()
        {
            if (bc1) bc1->latestRevision.store(0u, std::memory_order_release);
            sResidentWorldMediaBackingBytes -= backingBytes;
        }

        void charge(std::size_t bytes) noexcept
        {
            backingBytes = bytes;
            sResidentWorldMediaBackingBytes += bytes;
        }

        std::size_t backingBytes = 0u;
    };

    struct NativeUiTextureEntry
    {
        const LLImageGL* owner = nullptr;
        U32 texName = 0u;
        U32 width = 0u;
        U32 height = 0u;
        DXGI_FORMAT dxgiFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
        bool isCompressed = false;
        bool hasValidContent = false;
        bool dirty = false;
        bool cpuBytesDropped = false;
        bool allowCpuDrop = false;
        bool isRttCopyTarget = false;
        bool hasNonUiWorldRole = false;
        bool isLocalSkinFile = false;
        bool isSubRectAtlas = false;
        S32 ownerCategory = -1;
        U64 worldKey = 0u;
        S32 addressMode = 0; // TAM_WRAP
        S32 filterOption = 1; // TFO_BILINEAR
        U64 revision = 0u;
        U64 contentOverwriteRevision = 0u;
        U64 stagedFrame = 0u;
        U64 lastUiDrawFrame = 0u;
        U64 pendingUploadFence = 0u;
        U64 pendingUploadFenceRev = 0u;
        std::vector<U8> cpuBytes;
        std::vector<PendingUiSubRect> pendingSubRects;
        std::unique_ptr<RetainedWorldMediaPaint> residentWorldMediaPaint;

        ID3D12Resource* gpuTex = nullptr;
        U64 gpuAllocBytes = 0u;
        U32 gpuWidth = 0u;
        U32 gpuHeight = 0u;
        DXGI_FORMAT gpuFormat = DXGI_FORMAT_UNKNOWN;
        D3D12_RESOURCE_STATES gpuState = D3D12_RESOURCE_STATE_COMMON;
    };

    struct NativeUiRttEntry
    {
        const LLRenderTarget* target = nullptr;
        U32 fboId = 0u;
        U32 colorTexId = 0u;
        U32 depthTexId = 0u;
        U32 width = 0u;
        U32 height = 0u;
        bool useDepth = false;
        bool promoted3DDepth = false;
        U64 contentSerial = 1u;

        ID3D12Resource* colorTex = nullptr;
        U64 colorAllocBytes = 0u;
        D3D12_RESOURCE_STATES colorState = D3D12_RESOURCE_STATE_RENDER_TARGET;
        U32 rtvSlot = 0xFFFFFFFFu;

        ID3D12Resource* depthTex = nullptr;
        U64 depthAllocBytes = 0u;
        D3D12_RESOURCE_STATES depthState = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        U32 dsvSlot = 0xFFFFFFFFu;
        float createdClearRgba[4]{0.0f, 0.0f, 0.0f, 0.0f};
    };

    enum class NativeUiCmdKind : U8
    {
        UiDraw = 0,
        RttClear = 1,
        RttCopyToTexture = 2,
        MainClear = 3
    };

    static void advanceNativeUiTextureRevision(NativeUiTextureEntry& entry) noexcept
    {
        ++entry.revision;
        const auto* paint = entry.residentWorldMediaPaint.get();
        if (!paint || !paint->bc1) return;
        auto& latest = paint->bc1->latestRevision;
        if (entry.revision == 0u)
        {
            latest.store(0u, std::memory_order_release);
            return;
        }
        U64 previous = latest.load(std::memory_order_relaxed);
        while (previous != 0u && previous < entry.revision &&
               !latest.compare_exchange_weak(previous, entry.revision, std::memory_order_release, std::memory_order_relaxed))
        {
        }
    }

    struct NativeUiCommand
    {
        NativeUiCmdKind kind = NativeUiCmdKind::UiDraw;
        U8 subpass = 0u; // 0=World3DHud, 1=Cacheable2D, 2=DynamicOverlay2D

        // Target / RTT fields
        const LLRenderTarget* boundRtt = nullptr;
        bool clearColor = false;
        bool clearDepth = false;
        float clearRgba[4] = {0.f, 0.f, 0.f, 0.f};
        float clearDepthVal = 1.f;

        // RttCopyToTexture fields
        U32 dstTexName = 0u;
        U32 dstTexWidth = 0u;
        U32 dstTexHeight = 0u;
        S32 copyDstX = 0;
        S32 copyDstY = 0;
        S32 copySrcX = 0;
        S32 copySrcY = 0;
        S32 copyWidth = 0;
        S32 copyHeight = 0;
        S32 copyAddressMode = 0;
        S32 copyFilterOption = 1;

        // UiDraw fields
        U32 firstExpandedVertex = 0u;
        U32 expandedVertexCount = 0u;
        U8 geomMode = 0u; // 0=TriangleList, 1=LineList, 2=PointList

        bool isRtt3DPreview = false;
        U32 first3DVertex = 0u;
        U32 rtt3DVertexCount = 0u;
        U32 rtt3DPayloadIndex = 0u;

        float mvp[16]{};
        float mv[16]{};
        float tex0[16]{};
        float diffuseColor[4]{1.f, 1.f, 1.f, 1.f};
        float clipPlane[4]{0.f, 0.f, 0.f, 0.f};
        float minimumAlpha = 0.f;
        U32 shaderKind = 0u;
        bool forceOpaqueAlpha = false;
        U32 hudPsFlags = 0u; // bit0=HUD AlphaMask discard on t.a before pin.col; bit1=HUD non-blended RGB-only modulate (ignore pin.col.a / t.a)

        bool blendEnabled = true;
        U8 blendColorSrc = 7u;
        U8 blendColorDst = 9u;
        U8 blendAlphaSrc = 7u;
        U8 blendAlphaDst = 9u;
        U8 colorWriteMask = 0x0Fu;

        bool cullEnabled = false;
        U32 cullFaceMode = kUiGlBack;
        bool wireframe = false;
        bool depthEnabled = false;
        bool depthWrite = false;
        U32 depthFunc = kUiGlLequal;

        bool hasCustomViewport = false;
        S32 viewportBox[4]{0, 0, 0, 0};
        bool scissorEnabled = false;
        S32 scissorBox[4]{0, 0, 0, 0};

        bool tex0Pending = false;
        bool tex0BindDepth = false;
        bool tex0ExplicitAddress = false;
        bool tex0ExplicitFilter = false;
        bool tex0IsUiLayout = false;
        bool tex0IsLocalSkinFile = false;
        bool tex0HadOwner = false;
        bool tex0DiagWanted = false;
        U16 tex0DiagOrigW = 0u;
        U16 tex0DiagOrigH = 0u;
        U16 tex0DiagFullW = 0u;
        U16 tex0DiagFullH = 0u;
        S32 tex0AddressMode = 0;
        S32 tex0FilterOption = 1;
        U32 tex0Name = 0u;
        U64 tex0WorldKey = 0u;
        const LLRenderTarget* tex0OwnerRenderTarget = nullptr;
        char tex0DiagShortName[48]{};
    };

    using PrepareUiWorldTexFn = void (*)(const LLViewerTexture* vtex, U64 worldKey) noexcept;
    PrepareUiWorldTexFn sPrepareUiWorldTexFn = nullptr;
    using NoteUiWorldTexSubmittedFn = void (*)(FiredodoD3D12NativeCutoverState& st, U32 wi, U32 curViewerFrame) noexcept;
    NoteUiWorldTexSubmittedFn sNoteUiWorldTexSubmittedFn = nullptr;

    struct RetiredUiComObject
    {
        IUnknown* obj = nullptr;
        U64 fenceVal = 0u;
    };

    struct NativeUiSrvKey
    {
        ID3D12Resource* res = nullptr;
        DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN;
        U32 mostDetailedMip = 0u;
        U32 mipLevels = 1u;
        bool operator==(const NativeUiSrvKey& o) const noexcept
        {
            return res == o.res && fmt == o.fmt && mostDetailedMip == o.mostDetailedMip && mipLevels == o.mipLevels;
        }
    };

    struct NativeUiSrvKeyHash
    {
        std::size_t operator()(const NativeUiSrvKey& k) const noexcept
        {
            const std::size_t h1 = std::hash<void*>{}(k.res);
            const std::size_t h2 =
                static_cast<std::size_t>(k.fmt) * 1315423911u + (static_cast<std::size_t>(k.mostDetailedMip) << 8u) + k.mipLevels;
            return h1 ^ (h2 + 0x9e3779b9u + (h1 << 6) + (h1 >> 2));
        }
    };

    struct NativeD3D12UiEngine
    {
        std::mutex mutex;

        std::unordered_map<U32, NativeUiTextureEntry> texMap;
        std::vector<U32> residentWorldMediaPaints;
        std::unordered_map<const LLRenderTarget*, NativeUiRttEntry> rttMap;
        const LLRenderTarget* currentBoundRtt = nullptr;

        std::vector<NativeUiVertex> frameVertices;
        std::vector<NativeUiCommand> frameCommands;

        // Etapp 4.1: Offscreen 3D Studio + Skinned + glTF PBR RTT preview state & resources
        bool rtt3DPreviewActive = false;
        U32 rtt3DPreviewDepth = 0u;
        FiredodoNativeRtt3DPreviewParams rtt3DParams{};
        std::vector<const LLRenderTarget*> rtt3DClearedTargets;
        std::vector<float> rttSkinPalette;
        U32 rttSkinMatrixCount = 0u;
        U32 rttSkinFloatsPerMatrix = 16u;
        bool rttSkinUseWeight4 = false;
        bool rttSkinShowHeatmap = false;
        bool rttGltfActive = false;
        FiredodoNativeRttGltfPreviewMaterialDesc rttGltfDesc{};
        std::vector<NativeUi3DVertex> frame3DVertices;
        std::vector<NativeUi3DPreviewPayload> frame3DPayloads;

        ID3D12Device* boundDevice = nullptr;
        ID3D12RootSignature* rootSig = nullptr;
        Microsoft::WRL::ComPtr<ID3DBlob> vsBlob;
        Microsoft::WRL::ComPtr<ID3DBlob> vsCompositeBlob;
        Microsoft::WRL::ComPtr<ID3DBlob> psBlob;
        std::unordered_map<NativeUiPsoKey, ID3D12PipelineState*, NativeUiPsoKeyHash> psoCache;

        ID3D12RootSignature* rootSig3D = nullptr;
        Microsoft::WRL::ComPtr<ID3DBlob> vs3DBlob;
        Microsoft::WRL::ComPtr<ID3DBlob> ps3DBlob;
        std::unordered_map<NativeUiPsoKey, ID3D12PipelineState*, NativeUiPsoKeyHash> pso3DCache;

        ID3D12DescriptorHeap* rttRtvHeap = nullptr;
        U32 rttRtvCap = 0u;
        U32 rttRtvDescSize = 0u;
        std::vector<U32> freeRttRtvSlots;

        ID3D12DescriptorHeap* rttDsvHeap = nullptr;
        U32 rttDsvCap = 0u;
        U32 rttDsvDescSize = 0u;
        std::vector<U32> freeRttDsvSlots;

        static constexpr U32 kSlotCount = 3u;
        std::array<ID3D12Resource*, kSlotCount> texUploadArena{};
        std::array<U64, kSlotCount> texUploadCap{};
        std::array<U32, kSlotCount> texUploadIdleFrames{};

        std::array<ID3D12Resource*, kSlotCount> vbUpload{};
        std::array<U64, kSlotCount> vbUploadCap{};
        std::array<U32, kSlotCount> vbUploadIdleFrames{};

        std::array<ID3D12Resource*, kSlotCount> cbUpload{};
        std::array<U64, kSlotCount> cbUploadCap{};

        std::array<ID3D12Resource*, kSlotCount> vb3DUpload{};
        std::array<U64, kSlotCount> vb3DUploadCap{};
        std::array<U32, kSlotCount> vb3DUploadIdleFrames{};

        std::array<ID3D12Resource*, kSlotCount> cb3DUpload{};
        std::array<U64, kSlotCount> cb3DUploadCap{};

        U32 srvDescSize = 0u;

        struct PendingReplayTexMutation
        {
            U32 texName = 0u;
            ID3D12Resource* gpuTex = nullptr;
            D3D12_RESOURCE_STATES prevGpuState = D3D12_RESOURCE_STATE_COMMON;
            bool uploadedFullImage = false;
            std::size_t uploadedSubRectCount = 0u;
            U64 uploadedMaxSubRectSerial = 0u;
            U64 uploadedRevision = 0u;
        };
        struct PendingReplayRttMutation
        {
            const LLRenderTarget* target = nullptr;
            ID3D12Resource* colorTex = nullptr;
            D3D12_RESOURCE_STATES prevColorState = D3D12_RESOURCE_STATE_RENDER_TARGET;
            ID3D12Resource* depthTex = nullptr;
            D3D12_RESOURCE_STATES prevDepthState = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        };
        std::vector<PendingReplayTexMutation> pendingReplayTexMutations;
        std::vector<PendingReplayRttMutation> pendingReplayRttMutations;
        bool hasUnsubmittedReplay = false;
        bool pendingReplayCanDropCpuBytes = false;
        bool hasPendingCpuDrops = false;

        std::vector<IUnknown*> pendingRetireThisSubmission;
        std::vector<RetiredUiComObject> retiredQueue;

        U8 currentSubpass = 0u;
        ID3D12Resource* uiCachedLayerTex = nullptr;
        U64 uiCachedLayerAllocBytes = 0u;
        U32 uiCachedLayerWidth = 0u;
        U32 uiCachedLayerHeight = 0u;
        D3D12_RESOURCE_STATES uiCachedLayerState = D3D12_RESOURCE_STATE_COMMON;
        ID3D12DescriptorHeap* uiCachedLayerRtvHeap = nullptr;
        bool uiCachedLayerValid = false;
        U64 cachedSubpass1Digest = 0u;

        bool pendingReplayTouchedUiCache = false;
        D3D12_RESOURCE_STATES pendingReplayPrevUiCacheState = D3D12_RESOURCE_STATE_COMMON;
        bool pendingReplayUiCacheValidAfter = false;
        U64 pendingReplayUiCacheDigestAfter = 0u;

        U64 uiCacheHits = 0u;
        U64 uiCacheMisses = 0u;
        U64 uiCacheBypassed = 0u;
        bool uiCacheLastFrameHit = false;
        bool frameSubpass1FastSkipped = false;
        U64 uiSubpass1SealedFullEpoch = 0u;
        U64 uiSubpass1CommittedFullEpoch = 0u;
        U64 activeReplaySubpass1FullEpoch = 0u;
        U64 pendingReplaySubpass1FullEpoch = 0u;
        U64 nextPendingSubRectSerial = 1u;
        U32 lastCommittedSubpass1Demotions = 0u;
        std::vector<U32> lastCommittedDemotedCmdIndices;

        U64 texStageSerial = 0u;
        U64 lastMaintSweepFrame = 0u;
        U64 lastWorldRoleScanFrame = 0u;
        U64 lastWorldRoleScanStageSerial = 0u;
        U64 lastWorldRoleScanWorldTexCommitSerial = 0u;
        U64 cachedUiTexGpuBytes = 0u;

        struct CachedHudSliceRun
        {
            U32 unit = 0u;
            U32 vertCount = 0u;
        };
        struct CachedHudExpandedSlice
        {
            const LLVertexBuffer* vb = nullptr;
            uint64_t vboSerial = 0u;
            uint32_t vboEpoch = 0u;
            U32 mode = 0u;
            U32 indicesOffset = 0u;
            U32 count = 0u;
            U32 typeMask = 0u;
            U32 indicesStride = 0u;
            const U8* mappedVertexData = nullptr;
            const U8* mappedIndexData = nullptr;
            U32 maxIndexedChannels = 0u;
            U32 fallbackRgba = 0u;
            bool canUseIndexedTex = false;
            bool forceHudPbrOpaqueVertexAlpha = false;
            U32 usedUnitsMask = 0u;
            bool splitIndexedUnits = false;
            U32 lastUsedFrame = 0u;
            std::vector<NativeUiVertex> verts;
            std::vector<CachedHudSliceRun> runs;
        };
        std::unordered_map<U64, CachedHudExpandedSlice> hudSliceCache;
        std::size_t hudSliceCacheTotalVerts = 0u;
        U32 hudSliceCacheLastSweepFrame = 0u;

        FiredodoNativeD3D12UiCounters counters{};
    };

    static bool uiSubpassCacheEnabled() noexcept
    {
        static const bool sEnabled = []() noexcept -> bool {
            const char* env = std::getenv("FIREDODO_D3D12_UI_CACHE");
            if (!env || !*env) return true;
            return !(std::strcmp(env, "0") == 0 ||
                     _stricmp(env, "false") == 0 ||
                     _stricmp(env, "off") == 0);
        }();
        return sEnabled;
    }

    NativeD3D12UiEngine& uiEngine() noexcept
    {
        // Intentionally heap-allocated so global LLRenderTarget/LLImageGL destructors at CRT exit
        // never access a destroyed mutex or unordered_map; GPU COM objects are released explicitly
        // during runtime D3D12 shutdown via releaseNativeD3D12UiEngineGpuResources().
        static NativeD3D12UiEngine* const sEngine = new NativeD3D12UiEngine();
        return *sEngine;
    }

    struct CutoverUiEngineFrameSlot
    {
        std::vector<NativeUiVertex> frameVertices;
        std::vector<NativeUiCommand> frameCommands;
        std::vector<NativeUi3DVertex> frame3DVertices;
        std::vector<NativeUi3DPreviewPayload> frame3DPayloads;
        std::vector<const LLRenderTarget*> rtt3DClearedTargets;
        std::vector<float> rttSkinPalette;
        U32 rttSkinMatrixCount = 0u;
        U32 rttSkinFloatsPerMatrix = 16u;
        bool rttSkinUseWeight4 = false;
        bool rttSkinShowHeatmap = false;
        bool rtt3DPreviewActive = false;
        U32 rtt3DPreviewDepth = 0u;
        FiredodoNativeRtt3DPreviewParams rtt3DParams{};
        bool rttGltfActive = false;
        FiredodoNativeRttGltfPreviewMaterialDesc rttGltfDesc{};
        bool frameSubpass1FastSkipped = false;
        U64 subpass1FullEpoch = 0u;
        bool valid = false;
    };

    inline std::array<CutoverUiEngineFrameSlot, 2>& cutoverUiEngineSlots() noexcept
    {
        static std::array<CutoverUiEngineFrameSlot, 2>* const sUiSlots =
            new std::array<CutoverUiEngineFrameSlot, 2>();
        return *sUiSlots;
    }

    static U8 floatToUnorm8(float v) noexcept
    {
        if (!(v > 0.0f)) return 0u;
        if (v >= 1.0f) return 255u;
        return static_cast<U8>(v * 255.0f + 0.5f);
    }

    static U32 sourcePixelStrideBytes(U32 formatPrimary, U32 formatType, S32 components) noexcept
    {
        if (formatType == kUiGlFloat)
        {
            U32 ch = 4u;
            if (formatPrimary == kUiGlAlpha || formatPrimary == kUiGlLuminance || formatPrimary == kUiGlRed) ch = 1u;
            else if (formatPrimary == kUiGlLuminanceAlpha || formatPrimary == kUiGlRg) ch = 2u;
            else if (formatPrimary == kUiGlRgb || formatPrimary == kUiGlBgr) ch = 3u;
            else if (formatPrimary == kUiGlRgba || formatPrimary == kUiGlBgra) ch = 4u;
            else if (components >= 1 && components <= 4) ch = static_cast<U32>(components);
            return ch * sizeof(float);
        }
        if (formatType == kUiGlUint8888 || formatType == kUiGlUint8888Rev)
        {
            return 4u;
        }
        if (formatPrimary == kUiGlRgba || formatPrimary == kUiGlBgra) return 4u;
        if (formatPrimary == kUiGlRgb || formatPrimary == kUiGlBgr) return 3u;
        if (formatPrimary == kUiGlLuminanceAlpha || formatPrimary == kUiGlRg) return 2u;
        if (formatPrimary == kUiGlAlpha || formatPrimary == kUiGlLuminance || formatPrimary == kUiGlRed) return 1u;
        return static_cast<U32>(std::clamp<S32>(components, 1, 4));
    }

    static void unpackUiPixelRowToRgba8(
        U8* dstRgba,
        const U8* srcRow,
        U32 pixelCount,
        S32 formatInternal,
        U32 formatPrimary,
        U32 formatType,
        S32 components) noexcept
    {
        const U32 uIntFmt = static_cast<U32>(formatInternal);
        const bool forceOpaque =
            (uIntFmt == kUiGlRgb) ||
            (uIntFmt == kUiGlRgb8) ||
            (formatInternal == 3) ||
            (components == 3 && formatPrimary != kUiGlRgba && formatPrimary != kUiGlBgra) ||
            (formatPrimary == kUiGlRgb) ||
            (formatPrimary == kUiGlBgr);
        const bool redAsAlpha = (uIntFmt == kUiGlAlpha || uIntFmt == kUiGlAlpha8);

        if (formatType == kUiGlFloat)
        {
            const U32 strideFloats = sourcePixelStrideBytes(formatPrimary, formatType, components) / sizeof(float);
            const float* fp = reinterpret_cast<const float*>(srcRow);
            for (U32 x = 0u; x < pixelCount; ++x, fp += strideFloats, dstRgba += 4)
            {
                if (formatPrimary == kUiGlAlpha || (formatPrimary == kUiGlRed && redAsAlpha))
                {
                    dstRgba[0] = 0u;
                    dstRgba[1] = 0u;
                    dstRgba[2] = 0u;
                    dstRgba[3] = floatToUnorm8(fp[0]);
                }
                else if (formatPrimary == kUiGlLuminance || formatPrimary == kUiGlRed || strideFloats == 1u)
                {
                    const U8 l = floatToUnorm8(fp[0]);
                    dstRgba[0] = l;
                    dstRgba[1] = l;
                    dstRgba[2] = l;
                    dstRgba[3] = 255u;
                }
                else if (formatPrimary == kUiGlLuminanceAlpha ||
                         (formatPrimary == kUiGlRg && (uIntFmt == kUiGlLuminanceAlpha || uIntFmt == kUiGlLuminance8Alpha8)))
                {
                    const U8 l = floatToUnorm8(fp[0]);
                    dstRgba[0] = l;
                    dstRgba[1] = l;
                    dstRgba[2] = l;
                    dstRgba[3] = floatToUnorm8(fp[1]);
                }
                else if (formatPrimary == kUiGlRg)
                {
                    dstRgba[0] = floatToUnorm8(fp[0]);
                    dstRgba[1] = floatToUnorm8(fp[1]);
                    dstRgba[2] = 0u;
                    dstRgba[3] = 255u;
                }
                else if (formatPrimary == kUiGlBgr || formatPrimary == kUiGlBgra)
                {
                    dstRgba[0] = floatToUnorm8(fp[2]);
                    dstRgba[1] = floatToUnorm8(fp[1]);
                    dstRgba[2] = floatToUnorm8(fp[0]);
                    dstRgba[3] = (forceOpaque || strideFloats < 4u) ? 255u : floatToUnorm8(fp[3]);
                }
                else
                {
                    dstRgba[0] = floatToUnorm8(fp[0]);
                    dstRgba[1] = strideFloats > 1u ? floatToUnorm8(fp[1]) : dstRgba[0];
                    dstRgba[2] = strideFloats > 2u ? floatToUnorm8(fp[2]) : dstRgba[0];
                    dstRgba[3] = (forceOpaque || strideFloats < 4u) ? 255u : floatToUnorm8(fp[3]);
                }
            }
            return;
        }

        if (formatType == kUiGlUint8888)
        {
            for (U32 x = 0u; x < pixelCount; ++x, srcRow += 4, dstRgba += 4)
            {
                U32 packed = 0u;
                std::memcpy(&packed, srcRow, sizeof(U32));
                const U8 c0 = static_cast<U8>((packed >> 24) & 0xFFu);
                const U8 c1 = static_cast<U8>((packed >> 16) & 0xFFu);
                const U8 c2 = static_cast<U8>((packed >> 8) & 0xFFu);
                const U8 c3 = static_cast<U8>(packed & 0xFFu);
                if (formatPrimary == kUiGlBgra)
                {
                    dstRgba[0] = c2;
                    dstRgba[1] = c1;
                    dstRgba[2] = c0;
                    dstRgba[3] = forceOpaque ? 255u : c3;
                }
                else
                {
                    dstRgba[0] = c0;
                    dstRgba[1] = c1;
                    dstRgba[2] = c2;
                    dstRgba[3] = forceOpaque ? 255u : c3;
                }
            }
            return;
        }

        const U32 bpp = sourcePixelStrideBytes(formatPrimary, formatType, components);
        for (U32 x = 0u; x < pixelCount; ++x, srcRow += bpp, dstRgba += 4)
        {
            if (formatPrimary == kUiGlAlpha || (formatPrimary == kUiGlRed && redAsAlpha))
            {
                dstRgba[0] = 0u;
                dstRgba[1] = 0u;
                dstRgba[2] = 0u;
                dstRgba[3] = srcRow[0];
            }
            else if (formatPrimary == kUiGlLuminance || formatPrimary == kUiGlRed || bpp == 1u)
            {
                dstRgba[0] = srcRow[0];
                dstRgba[1] = srcRow[0];
                dstRgba[2] = srcRow[0];
                dstRgba[3] = 255u;
            }
            else if (formatPrimary == kUiGlLuminanceAlpha || (bpp == 2u && formatPrimary != kUiGlRg) ||
                     (formatPrimary == kUiGlRg && (uIntFmt == kUiGlLuminanceAlpha || uIntFmt == kUiGlLuminance8Alpha8)))
            {
                dstRgba[0] = srcRow[0];
                dstRgba[1] = srcRow[0];
                dstRgba[2] = srcRow[0];
                dstRgba[3] = srcRow[1];
            }
            else if (formatPrimary == kUiGlRg)
            {
                dstRgba[0] = srcRow[0];
                dstRgba[1] = srcRow[1];
                dstRgba[2] = 0u;
                dstRgba[3] = 255u;
            }
            else if (formatPrimary == kUiGlBgr)
            {
                dstRgba[0] = srcRow[2];
                dstRgba[1] = srcRow[1];
                dstRgba[2] = srcRow[0];
                dstRgba[3] = 255u;
            }
            else if (formatPrimary == kUiGlBgra)
            {
                dstRgba[0] = srcRow[2];
                dstRgba[1] = srcRow[1];
                dstRgba[2] = srcRow[0];
                dstRgba[3] = forceOpaque ? 255u : srcRow[3];
            }
            else if (bpp == 3u)
            {
                dstRgba[0] = srcRow[0];
                dstRgba[1] = srcRow[1];
                dstRgba[2] = srcRow[2];
                dstRgba[3] = 255u;
            }
            else
            {
                dstRgba[0] = srcRow[0];
                dstRgba[1] = srcRow[1];
                dstRgba[2] = srcRow[2];
                dstRgba[3] = forceOpaque ? 255u : srcRow[3];
            }
        }
    }

    static void deferUiObjectReleaseLocked(NativeD3D12UiEngine& eng, IUnknown* obj) noexcept
    {
        if (!obj) return;
        try
        {
            eng.pendingRetireThisSubmission.push_back(obj);
        }
        catch (...)
        {
        }
    }

    static bool isDefinitelyNonUiOwnerCategory(S32 cat) noexcept
    {
        return cat == LLGLTexture::BOOST_NONE ||
               cat == LLGLTexture::BOOST_AVATAR ||
               cat == LLGLTexture::BOOST_AVATAR_BAKED ||
               cat == LLGLTexture::BOOST_AVATAR_BAKED_SELF ||
               cat == LLGLTexture::BOOST_AVATAR_SELF ||
               cat == LLGLTexture::AVATAR_SCRATCH_TEX ||
               cat == LLGLTexture::BOOST_TERRAIN ||
               cat == LLGLTexture::BOOST_HIGH ||
               cat == LLGLTexture::BOOST_SUPER_HIGH ||
               cat == LLGLTexture::BOOST_SELECTED ||
               cat == LLGLTexture::BOOST_BUMP ||
               cat == LLGLTexture::BOOST_SCULPTED ||
               cat == LLGLTexture::LOCAL ||
               cat == LLGLTexture::DYNAMIC_TEX ||
               cat == LLGLTexture::MEDIA ||
               cat == LLGLTexture::OTHER;
    }

    static bool isNativeUiLayoutTexture(const LLTexture* texture) noexcept
    {
        const auto* viewerTexture = dynamic_cast<const LLViewerTexture*>(texture);
        // The legacy getter only reads mBoostLevel, but its declaration lacks const.
        return viewerTexture &&
            const_cast<LLViewerTexture*>(viewerTexture)->getBoostLevel() == LLGLTexture::BOOST_UI;
    }

    static bool isLocalSkinViewerTexture(const LLTexture* texture) noexcept
    {
        const auto* viewerTexture = dynamic_cast<const LLViewerTexture*>(texture);
        if (!viewerTexture ||
            const_cast<LLViewerTexture*>(viewerTexture)->getBoostLevel() != LLGLTexture::BOOST_UI ||
            viewerTexture->getUseMipMaps())
        {
            return false;
        }
        const auto* fetchedTexture = dynamic_cast<const LLViewerFetchedTexture*>(viewerTexture);
        if (!fetchedTexture)
        {
            return false;
        }
        const std::string& url = fetchedTexture->getUrl();
        return fetchedTexture->getFTType() == FTT_LOCAL_FILE || url.rfind("file://", 0) == 0;
    }

    static bool hasResidentWorldMediaBacking(const NativeUiTextureEntry& entry) noexcept
    {
        using namespace firedodo_d3d12_cutover;
        const auto* paint = entry.residentWorldMediaPaint.get();
        if (!paint || !entry.hasValidContent || entry.cpuBytesDropped || entry.isRttCopyTarget ||
            paint->slot >= kDirectNativeWorldTexSlotCount) return false;
        auto& st = nativeCutoverState();
        return !st.worldTexResidencyPressure.load(std::memory_order_relaxed) &&
            (!paint->bc1 || (paint->bc1->latestRevision.load(std::memory_order_acquire) != 0u &&
                paint->bc1->epoch == firedodoLoadAsyncWorldTexGlobalEpoch())) &&
            st.directPresentWorldTexKeyAtomic[paint->slot].load(std::memory_order_acquire) == paint->key &&
            firedodoUiCoreLoadWorldTexSlotGeneration(paint->slot) == paint->slotGeneration;
    }

    static void releaseInvalidResidentWorldMediaBackingLocked(NativeUiTextureEntry& entry) noexcept
    {
        if (entry.residentWorldMediaPaint && !hasResidentWorldMediaBacking(entry))
            entry.residentWorldMediaPaint.reset();
    }

    static U64 reclaimUiEntryCpuBytesLocked(NativeUiTextureEntry& entry) noexcept
    {
        if (hasResidentWorldMediaBacking(entry)) return 0u;
        entry.residentWorldMediaPaint.reset();
        // Genuine local skin files retain their POT-padded pixels because their UIImage UV clip
        // cannot be rebuilt from a non-POT world representation. Grid-fetched FTT_DEFAULT UUID
        // BOOST_UI textures (e.g. LLUI::getUIImageByID radar/profile/chat icons) reclaim 100%
        // of cpuBytes once uploaded to entry.gpuTex.
        // Wildfire R159d: Retain CPU pixel backing for sub-rect UI atlases (LLFontBitmapCache glyph
        // atlases) as well as local skin files so UI text can survive any GPU resource reset.
        if ((entry.ownerCategory == LLGLTexture::BOOST_UI && entry.isLocalSkinFile) ||
            entry.isSubRectAtlas)
        {
            return 0u;
        }
        const U64 capBytes = static_cast<U64>(entry.cpuBytes.capacity());
        entry.cpuBytes.clear();
        entry.cpuBytes.shrink_to_fit();
        entry.cpuBytesDropped = true;
        if (capBytes > 0u)
        {
            sFas19Telemetry.uiCpuStagingBytesReclaimedTotal.fetch_add(
                capBytes, std::memory_order_relaxed);
        }
        return capBytes;
    }

    // Transient GPU -> READBACK copy for zeroGl=1 UI textures whose cpuBytes were reclaimed.
    // Must NEVER be called while holding eng.mutex (enforces strict firedodoUiCoreRenderFrameMutex() -> eng.mutex order).
    static bool readbackUiGpuTextureBytes(
        U32 texName,
        U32& outW,
        U32& outH,
        bool& outCompressed,
        DXGI_FORMAT& outFmt,
        std::vector<U8>& outBytes) noexcept
    {
        outW = 0u;
        outH = 0u;
        outCompressed = false;
        outFmt = DXGI_FORMAT_UNKNOWN;
        outBytes.clear();
        if (texName == 0u) return false;

        // Lock-light CPU fast path: check retained cpuBytes under eng.mutex alone without touching st.mutex or GPU fences.
        {
            auto& eng = uiEngine();
            std::lock_guard<std::mutex> engLock(eng.mutex);
            const auto it = eng.texMap.find(texName);
            if (it == eng.texMap.end() ||
                !it->second.hasValidContent ||
                it->second.width == 0u ||
                it->second.height == 0u)
            {
                return false;
            }
            if (!it->second.cpuBytes.empty())
            {
                outW = it->second.width;
                outH = it->second.height;
                outCompressed = it->second.isCompressed;
                outFmt = it->second.dxgiFormat;
                try
                {
                    outBytes = it->second.cpuBytes;
                    return true;
                }
                catch (...)
                {
                    outBytes.clear();
                    return false;
                }
            }
            if (!it->second.gpuTex ||
                it->second.gpuWidth != it->second.width ||
                it->second.gpuHeight != it->second.height ||
                it->second.gpuFormat != it->second.dxgiFormat)
            {
                return false;
            }
        }

        auto& st = nativeCutoverState();
        std::lock_guard<std::recursive_mutex> renderLock(firedodoUiCoreRenderFrameMutex());
        // Never drain the D3D12 command queue while a frame command list is open.
        if (firedodoUiCoreIsDirectNativeCmdListOpen() ||
            !st.directPresentDevice ||
            !st.directPresentQueue ||
            !st.directPresentFence ||
            firedodoUiCoreIsDeviceRemoved(st.directPresentDevice, st.directPresentFence) ||
            st.directPresentFenceValue >= UINT64_MAX - 2u)
        {
            return false;
        }
        if (st.directPresentSubmissionUnfenced &&
            !firedodoUiCoreDrainQueueLocked(st, "ui-tex-readback-unfenced"))
        {
            return false;
        }
        if (st.directPresentFenceValue > 0u &&
            !firedodoUiCoreWaitForFenceLocked(
                st.directPresentFence,
                st.directPresentFenceEvent,
                st.directPresentFenceValue,
                "ui-tex-readback-sync"))
        {
            return false;
        }
        firedodoUiCoreRetireDeferredResourcesLocked(st, st.directPresentFence->GetCompletedValue());

        Microsoft::WRL::ComPtr<ID3D12Resource> gpuTex;
        D3D12_RESOURCE_STATES curState = D3D12_RESOURCE_STATE_COMMON;
        std::vector<PendingUiSubRect> pendingSubs;
        {
            auto& eng = uiEngine();
            std::lock_guard<std::mutex> engLock(eng.mutex);
            const auto it = eng.texMap.find(texName);
            if (it == eng.texMap.end() ||
                !it->second.hasValidContent ||
                it->second.width == 0u ||
                it->second.height == 0u)
            {
                return false;
            }
            if (!it->second.cpuBytes.empty())
            {
                outW = it->second.width;
                outH = it->second.height;
                outCompressed = it->second.isCompressed;
                outFmt = it->second.dxgiFormat;
                try
                {
                    outBytes = it->second.cpuBytes;
                    return true;
                }
                catch (...)
                {
                    return false;
                }
            }
            if (!it->second.gpuTex ||
                it->second.gpuWidth != it->second.width ||
                it->second.gpuHeight != it->second.height ||
                it->second.gpuFormat != it->second.dxgiFormat)
            {
                return false;
            }
            gpuTex = it->second.gpuTex;
            curState = it->second.gpuState;
            outW = it->second.width;
            outH = it->second.height;
            outCompressed = it->second.isCompressed;
            outFmt = it->second.dxgiFormat;
            try
            {
                pendingSubs = it->second.pendingSubRects;
            }
            catch (...)
            {
                return false;
            }
        }

        try
        {
            st.deferredReleaseQueue.reserve(st.deferredReleaseQueue.size() + 3u);
        }
        catch (...)
        {
            return false;
        }

        const D3D12_RESOURCE_DESC texDesc = gpuTex->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
        UINT numRows = 0u;
        UINT64 rowSizeInBytes = 0u;
        UINT64 totalBytes = 0u;
        st.directPresentDevice->GetCopyableFootprints(
            &texDesc, 0u, 1u, 0u, &footprint, &numRows, &rowSizeInBytes, &totalBytes);
        if (totalBytes == 0u || numRows == 0u)
        {
            return false;
        }

        D3D12_HEAP_PROPERTIES rbHeap{};
        rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC rbDesc{};
        rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rbDesc.Width = totalBytes;
        rbDesc.Height = 1u;
        rbDesc.DepthOrArraySize = 1u;
        rbDesc.MipLevels = 1u;
        rbDesc.Format = DXGI_FORMAT_UNKNOWN;
        rbDesc.SampleDesc.Count = 1u;
        rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        ID3D12Resource* readbackBuf = nullptr;
        if (FAILED(st.directPresentDevice->CreateCommittedResource(
                &rbHeap,
                D3D12_HEAP_FLAG_NONE,
                &rbDesc,
                D3D12_RESOURCE_STATE_COPY_DEST,
                nullptr,
                IID_PPV_ARGS(&readbackBuf))) ||
            !readbackBuf)
        {
            return false;
        }
        (void)readbackBuf->SetName(L"Firedodo_UiReadbackBuf");

        ID3D12CommandAllocator* tmpAlloc = nullptr;
        if (FAILED(st.directPresentDevice->CreateCommandAllocator(
                D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&tmpAlloc))) ||
            !tmpAlloc)
        {
            readbackBuf->Release();
            return false;
        }
        ID3D12GraphicsCommandList* tmpList = nullptr;
        if (FAILED(st.directPresentDevice->CreateCommandList(
                0u, D3D12_COMMAND_LIST_TYPE_DIRECT, tmpAlloc, nullptr, IID_PPV_ARGS(&tmpList))) ||
            !tmpList)
        {
            tmpAlloc->Release();
            readbackBuf->Release();
            return false;
        }

        if (curState != D3D12_RESOURCE_STATE_COPY_SOURCE)
        {
            D3D12_RESOURCE_BARRIER b{};
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition.pResource = gpuTex.Get();
            b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            b.Transition.StateBefore = curState;
            b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
            tmpList->ResourceBarrier(1u, &b);
        }

        D3D12_TEXTURE_COPY_LOCATION dstLoc{};
        dstLoc.pResource = readbackBuf;
        dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dstLoc.PlacedFootprint = footprint;

        D3D12_TEXTURE_COPY_LOCATION srcLoc{};
        srcLoc.pResource = gpuTex.Get();
        srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        srcLoc.SubresourceIndex = 0u;
        tmpList->CopyTextureRegion(&dstLoc, 0u, 0u, 0u, &srcLoc, nullptr);

        if (curState != D3D12_RESOURCE_STATE_COPY_SOURCE)
        {
            D3D12_RESOURCE_BARRIER b{};
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition.pResource = gpuTex.Get();
            b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
            b.Transition.StateAfter = curState;
            tmpList->ResourceBarrier(1u, &b);
        }

        if (FAILED(tmpList->Close()))
        {
            tmpList->Release();
            tmpAlloc->Release();
            readbackBuf->Release();
            return false;
        }

        ID3D12CommandList* lists[] = {tmpList};
        st.directPresentQueue->ExecuteCommandLists(1u, lists);
        st.directPresentSubmissionUnfenced = true;
        const U64 sigVal = ++st.directPresentFenceValue;
        const bool signaled = SUCCEEDED(st.directPresentQueue->Signal(st.directPresentFence, sigVal));
        if (signaled) st.directPresentSubmissionUnfenced = false;
        if (!signaled || !firedodoUiCoreWaitForFenceLocked(
                st.directPresentFence, st.directPresentFenceEvent, sigVal, "ui-tex-readback-wait"))
        {
            if (firedodoUiCoreIsDeviceRemoved(st.directPresentDevice, st.directPresentFence))
            {
                tmpList->Release();
                tmpAlloc->Release();
                readbackBuf->Release();
            }
            else
            {
                st.deferredReleaseQueue.push_back({tmpList, sigVal, 0u, 0u});
                st.deferredReleaseQueue.push_back({tmpAlloc, sigVal, 0u, 0u});
                st.deferredReleaseQueue.push_back({readbackBuf, sigVal, static_cast<U64>(totalBytes), 0u});
            }
            return false;
        }

        const std::size_t dstRowPitch = outCompressed
            ? static_cast<std::size_t>(std::max<U32>(1u, (outW + 3u) / 4u)) *
                  ((outFmt == DXGI_FORMAT_BC1_UNORM) ? 8u : 16u)
            : static_cast<std::size_t>(outW) * 4u;
        const std::size_t dstTotalBytes = dstRowPitch * static_cast<std::size_t>(numRows);
        try
        {
            outBytes.assign(dstTotalBytes, 0u);
        }
        catch (...)
        {
            tmpList->Release();
            tmpAlloc->Release();
            readbackBuf->Release();
            return false;
        }

        void* mapped = nullptr;
        const D3D12_RANGE readRange{0u, static_cast<SIZE_T>(totalBytes)};
        if (FAILED(readbackBuf->Map(0u, &readRange, &mapped)) || !mapped)
        {
            tmpList->Release();
            tmpAlloc->Release();
            readbackBuf->Release();
            outBytes.clear();
            return false;
        }

        const U8* srcBase = static_cast<const U8*>(mapped) + footprint.Offset;
        const std::size_t copyRowBytes = std::min<std::size_t>(dstRowPitch, static_cast<std::size_t>(rowSizeInBytes));
        for (UINT r = 0u; r < numRows; ++r)
        {
            std::memcpy(
                outBytes.data() + static_cast<std::size_t>(r) * dstRowPitch,
                srcBase + static_cast<std::size_t>(r) * footprint.Footprint.RowPitch,
                copyRowBytes);
        }
        const D3D12_RANGE writeNone{0u, 0u};
        readbackBuf->Unmap(0u, &writeNone);
        tmpList->Release();
        tmpAlloc->Release();
        readbackBuf->Release();

        if (!outCompressed && outFmt == DXGI_FORMAT_R8G8B8A8_UNORM && !pendingSubs.empty())
        {
            for (const auto& sub : pendingSubs)
            {
                if (sub.w == 0u || sub.h == 0u ||
                    sub.x + sub.w > outW || sub.y + sub.h > outH ||
                    sub.rgba.size() < static_cast<std::size_t>(sub.w) * sub.h * 4u)
                {
                    continue;
                }
                for (U32 sr = 0u; sr < sub.h; ++sr)
                {
                    std::memcpy(
                        outBytes.data() + (static_cast<std::size_t>(sub.y + sr) * outW + sub.x) * 4u,
                        sub.rgba.data() + static_cast<std::size_t>(sr) * sub.w * 4u,
                        static_cast<std::size_t>(sub.w) * 4u);
                }
            }
        }
        return true;
    }

    static void onNativeUiStageFullImage(
        const LLImageGL* owner,
        U32 texName,
        S32 width,
        S32 height,
        S32 formatInternal,
        U32 formatPrimary,
        U32 formatType,
        S32 components,
        bool isCompressed,
        const U8* srcPixels,
        U32 srcBytes,
        S32 addressMode,
        S32 filterOption,
        bool /*useMipMaps*/) noexcept
    {
        if (texName == 0u || width <= 0 || height <= 0) return;
        const U32 w = static_cast<U32>(width);
        const U32 h = static_cast<U32>(height);

        // If srcPixels == nullptr and previous synthetic/GL texName had cpuBytes reclaimed,
        // recover its RGBA8 bytes via GPU readback BEFORE acquiring eng.mutex (strict lock order).
        std::vector<U8> recoveredPrevRgba;
        if (!isCompressed && srcPixels == nullptr && owner != nullptr)
        {
            const U32 prevTexName = static_cast<U32>(owner->getTexName());
            if (prevTexName != 0u && prevTexName != texName)
            {
                bool needPrevGpuReadback = false;
                {
                    auto& engCheck = uiEngine();
                    std::lock_guard<std::mutex> checkLock(engCheck.mutex);
                    const auto itPrev = engCheck.texMap.find(prevTexName);
                    if (itPrev != engCheck.texMap.end() &&
                        !itPrev->second.isCompressed &&
                        itPrev->second.width == w &&
                        itPrev->second.height == h &&
                        itPrev->second.hasValidContent &&
                        itPrev->second.cpuBytes.empty() &&
                        itPrev->second.gpuTex != nullptr)
                    {
                        needPrevGpuReadback = true;
                    }
                }
                if (needPrevGpuReadback)
                {
                    U32 rbW = 0u, rbH = 0u;
                    bool rbComp = false;
                    DXGI_FORMAT rbFmt = DXGI_FORMAT_UNKNOWN;
                    if (!readbackUiGpuTextureBytes(prevTexName, rbW, rbH, rbComp, rbFmt, recoveredPrevRgba) ||
                        rbComp || rbFmt != DXGI_FORMAT_R8G8B8A8_UNORM || rbW != w || rbH != h)
                    {
                        recoveredPrevRgba.clear();
                    }
                }
            }
        }

        auto& eng = uiEngine();
        std::lock_guard<std::mutex> lock(eng.mutex);

        auto& entry = eng.texMap[texName];
        ++eng.texStageSerial;
        if (entry.owner != owner)
        {
            entry.residentWorldMediaPaint.reset();
            entry.isLocalSkinFile = false;
            entry.isSubRectAtlas = false;
            entry.hasNonUiWorldRole = false;
            entry.worldKey = 0u;
            entry.ownerCategory = -1;
        }
        entry.owner = owner;
        if (owner != nullptr)
        {
            entry.ownerCategory = owner->getCategory();
        }
        entry.texName = texName;
        entry.addressMode = addressMode;
        entry.filterOption = filterOption;
        entry.stagedFrame = static_cast<U64>(LLFrameTimer::getFrameCount());
        entry.pendingUploadFence = 0u;
        entry.pendingUploadFenceRev = 0u;

        if (isCompressed)
        {
            entry.residentWorldMediaPaint.reset();
            const U32 uFmt = static_cast<U32>(formatInternal);
            DXGI_FORMAT bcFmt = DXGI_FORMAT_UNKNOWN;
            U32 blockBytes = 0u;
            if (uFmt == kUiGlDxt1Rgb || uFmt == kUiGlDxt1Rgba)
            {
                bcFmt = DXGI_FORMAT_BC1_UNORM;
                blockBytes = 8u;
            }
            else if (uFmt == kUiGlDxt3Rgba)
            {
                bcFmt = DXGI_FORMAT_BC2_UNORM;
                blockBytes = 16u;
            }
            else if (uFmt == kUiGlDxt5Rgba)
            {
                bcFmt = DXGI_FORMAT_BC3_UNORM;
                blockBytes = 16u;
            }
            if (bcFmt == DXGI_FORMAT_UNKNOWN) return;

            const U32 blocksX = std::max<U32>(1u, (w + 3u) / 4u);
            const U32 blocksY = std::max<U32>(1u, (h + 3u) / 4u);
            const std::size_t mip0Bytes = static_cast<std::size_t>(blocksX) * blocksY * blockBytes;
            entry.width = w;
            entry.height = h;
            entry.dxgiFormat = bcFmt;
            entry.isCompressed = true;
            entry.allowCpuDrop = true;
            entry.pendingSubRects.clear();
            if (srcPixels && srcBytes >= mip0Bytes)
            {
                entry.cpuBytes.assign(srcPixels, srcPixels + mip0Bytes);
                entry.cpuBytesDropped = false;
                entry.hasValidContent = true;
                entry.dirty = true;
                advanceNativeUiTextureRevision(entry);
                ++entry.contentOverwriteRevision;
            }
            return;
        }

        const std::size_t dstBytes = static_cast<std::size_t>(w) * h * 4u;
        const bool dimChanged = (entry.width != w || entry.height != h || entry.isCompressed);
        if (dimChanged || !srcPixels) entry.residentWorldMediaPaint.reset();
        entry.width = w;
        entry.height = h;
        entry.dxgiFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
        entry.isCompressed = false;
        entry.isRttCopyTarget = false;
        entry.allowCpuDrop = firedodoIsNativeD3D12ZeroGlModeActive() || (dstBytes >= 64ull * 1024ull);

        if (srcPixels == nullptr)
        {
            bool copiedFromPrev = false;
            if (owner != nullptr)
            {
                const U32 prevTexName = static_cast<U32>(owner->getTexName());
                if (prevTexName != 0u && prevTexName != texName)
                {
                    const auto itPrev = eng.texMap.find(prevTexName);
                    if (itPrev != eng.texMap.end() &&
                        !itPrev->second.isCompressed &&
                        itPrev->second.width == w &&
                        itPrev->second.height == h &&
                        itPrev->second.hasValidContent &&
                        itPrev->second.cpuBytes.size() == dstBytes)
                    {
                        entry.cpuBytes = itPrev->second.cpuBytes;
                        entry.pendingSubRects.clear();
                        entry.cpuBytesDropped = false;
                        entry.hasValidContent = true;
                        entry.dirty = true;
                        advanceNativeUiTextureRevision(entry);
                        ++entry.contentOverwriteRevision;
                        ++eng.counters.copyOnNewTexNameCount;
                        copiedFromPrev = true;
                    }
                    else if (recoveredPrevRgba.size() == dstBytes)
                    {
                        entry.cpuBytes = std::move(recoveredPrevRgba);
                        entry.pendingSubRects.clear();
                        entry.cpuBytesDropped = false;
                        entry.hasValidContent = true;
                        entry.dirty = true;
                        advanceNativeUiTextureRevision(entry);
                        ++entry.contentOverwriteRevision;
                        ++eng.counters.copyOnNewTexNameCount;
                        copiedFromPrev = true;
                    }
                }
            }
            if (copiedFromPrev && entry.lastUiDrawFrame > 0u && !LLView::sIsDrawing)
            {
                firedodoBumpLluiTreeMutationEpoch();
            }
            if (!copiedFromPrev)
            {
                // Do not eagerly allocate dstBytes of zeros on setManualImage(..., nullptr) (e.g. 1024x1024 RTT
                // color attachments in crowded clubs): onNativeUiStageSubImage lazily allocates entry.cpuBytes
                // if setSubImage is ever called on this texture!
                std::vector<U8>().swap(entry.cpuBytes);
                entry.pendingSubRects.clear();
                entry.cpuBytesDropped = false;
                entry.hasValidContent = false;
                entry.dirty = false;
                ++entry.contentOverwriteRevision;
            }
            return;
        }

        const U32 srcBpp = sourcePixelStrideBytes(formatPrimary, formatType, components);
        const std::size_t neededSrcBytes = static_cast<std::size_t>(w) * h * srcBpp;
        if (srcBytes != 0u && srcBytes < neededSrcBytes)
        {
            return;
        }

        entry.pendingSubRects.clear();
        entry.cpuBytesDropped = false;
        entry.cpuBytes.resize(dstBytes);
        for (U32 r = 0u; r < h; ++r)
        {
            unpackUiPixelRowToRgba8(
                entry.cpuBytes.data() + static_cast<std::size_t>(r) * w * 4u,
                srcPixels + static_cast<std::size_t>(r) * w * srcBpp,
                w,
                formatInternal,
                formatPrimary,
                formatType,
                components);
        }
        entry.hasValidContent = true;
        entry.dirty = true;
        advanceNativeUiTextureRevision(entry);
        ++entry.contentOverwriteRevision;
        if (entry.lastUiDrawFrame > 0u && !LLView::sIsDrawing)
        {
            firedodoBumpLluiTreeMutationEpoch();
        }
    }

    static void onNativeUiStageSubImage(
        const LLImageGL* owner,
        U32 texName,
        S32 texWidth,
        S32 texHeight,
        S32 dataWidth,
        S32 dataHeight,
        S32 xPos,
        S32 yPos,
        S32 width,
        S32 height,
        S32 formatInternal,
        U32 formatPrimary,
        U32 formatType,
        S32 components,
        const U8* datap,
        S32 addressMode,
        S32 filterOption) noexcept
    {
        if (texName == 0u || !datap || texWidth <= 0 || texHeight <= 0 ||
            dataWidth <= 0 || dataHeight <= 0 || width <= 0 || height <= 0 ||
            xPos < 0 || yPos < 0 ||
            (xPos + width) > texWidth || (yPos + height) > texHeight ||
            (xPos + width) > dataWidth || (yPos + height) > dataHeight)
        {
            return;
        }

        const U32 tw = static_cast<U32>(texWidth);
        const U32 th = static_cast<U32>(texHeight);
        const U32 subW = static_cast<U32>(width);
        const U32 subH = static_cast<U32>(height);
        const std::size_t dstBytes = static_cast<std::size_t>(tw) * th * 4u;
        const U32 srcBpp = sourcePixelStrideBytes(formatPrimary, formatType, components);

        auto& eng = uiEngine();
        std::lock_guard<std::mutex> lock(eng.mutex);

        auto& entry = eng.texMap[texName];
        ++eng.texStageSerial;
        const bool hadValidContentBefore = entry.hasValidContent;
        if (entry.owner != owner)
        {
            entry.residentWorldMediaPaint.reset();
            entry.isLocalSkinFile = false;
            entry.isSubRectAtlas = false;
            entry.hasNonUiWorldRole = false;
            entry.worldKey = 0u;
            entry.ownerCategory = -1;
        }
        entry.owner = owner;
        if (owner != nullptr)
        {
            entry.ownerCategory = owner->getCategory();
        }
        entry.texName = texName;
        entry.addressMode = addressMode;
        entry.filterOption = filterOption;
        entry.stagedFrame = static_cast<U64>(LLFrameTimer::getFrameCount());
        entry.pendingUploadFence = 0u;
        entry.pendingUploadFenceRev = 0u;
        if ((hadValidContentBefore || subW < tw || subH < th) &&
            !entry.isRttCopyTarget &&
            entry.worldKey == 0u &&
            !entry.hasNonUiWorldRole &&
            !entry.isCompressed &&
            tw <= 2048u && th <= 2048u)
        {
            entry.isSubRectAtlas = true;
        }

        const bool gpuReadyForSubRect =
            firedodoIsNativeD3D12ZeroGlModeActive() &&
            entry.gpuTex != nullptr &&
            entry.gpuWidth == tw &&
            entry.gpuHeight == th &&
            entry.gpuFormat == DXGI_FORMAT_R8G8B8A8_UNORM &&
            !entry.isCompressed &&
            entry.width == tw &&
            entry.height == th &&
            !entry.dirty;

        // Fast zeroGl=1 sub-rect path when cpuBytes were explicitly dropped (e.g. RTT-copied or world-backed textures).
        if (gpuReadyForSubRect && entry.cpuBytesDropped && entry.cpuBytes.empty())
        {
            const std::size_t subBytes = static_cast<std::size_t>(subW) * subH * 4u;
            PendingUiSubRect* targetRect = nullptr;
            if (xPos == 0 && yPos == 0 && subW == tw && subH == th)
            {
                entry.pendingSubRects.clear();
            }
            else
            {
                for (auto& existing : entry.pendingSubRects)
                {
                    if (existing.x == static_cast<U32>(xPos) &&
                        existing.y == static_cast<U32>(yPos) &&
                        existing.w == subW &&
                        existing.h == subH &&
                        existing.rgba.size() == subBytes)
                    {
                        targetRect = &existing;
                        break;
                    }
                }
            }
            try
            {
                if (!targetRect)
                {
                    PendingUiSubRect fresh{};
                    fresh.x = static_cast<U32>(xPos);
                    fresh.y = static_cast<U32>(yPos);
                    fresh.w = subW;
                    fresh.h = subH;
                    fresh.rgba.resize(subBytes);
                    entry.pendingSubRects.push_back(std::move(fresh));
                    targetRect = &entry.pendingSubRects.back();
                }
                for (S32 r = 0; r < height; ++r)
                {
                    const U8* srcRow = datap +
                        (static_cast<std::size_t>(yPos + r) * static_cast<std::size_t>(dataWidth) +
                         static_cast<std::size_t>(xPos)) * srcBpp;
                    U8* dstRow = targetRect->rgba.data() + static_cast<std::size_t>(r) * subW * 4u;
                    unpackUiPixelRowToRgba8(
                        dstRow,
                        srcRow,
                        subW,
                        formatInternal,
                        formatPrimary,
                        formatType,
                        components);
                }
                targetRect->serial = eng.nextPendingSubRectSerial++;
                entry.hasValidContent = true;
                advanceNativeUiTextureRevision(entry);
                ++entry.contentOverwriteRevision;
                ++eng.counters.stagedSubImageUpdates;
                if (entry.lastUiDrawFrame > 0u)
                {
                    firedodoBumpLluiTreeMutationEpoch();
                }
                return;
            }
            catch (...)
            {
                return;
            }
        }

        bool resetBacking = false;
        if (entry.isCompressed || entry.width != tw || entry.height != th || entry.cpuBytes.size() != dstBytes)
        {
            entry.residentWorldMediaPaint.reset();
            entry.width = tw;
            entry.height = th;
            entry.dxgiFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
            entry.isCompressed = false;
            entry.allowCpuDrop = (dstBytes >= 64ull * 1024ull);
            entry.pendingSubRects.clear();
            entry.cpuBytesDropped = false;
            entry.cpuBytes.assign(dstBytes, 0u);
            resetBacking = true;
        }

        bool overwroteExistingContent = resetBacking || !hadValidContentBefore;
        PendingUiSubRect* subUploadRect = nullptr;
        if (gpuReadyForSubRect && !resetBacking)
        {
            const std::size_t subBytes = static_cast<std::size_t>(subW) * subH * 4u;
            if (xPos == 0 && yPos == 0 && subW == tw && subH == th)
            {
                entry.pendingSubRects.clear();
            }
            else
            {
                for (auto& existing : entry.pendingSubRects)
                {
                    if (existing.x == static_cast<U32>(xPos) &&
                        existing.y == static_cast<U32>(yPos) &&
                        existing.w == subW &&
                        existing.h == subH &&
                        existing.rgba.size() == subBytes)
                    {
                        subUploadRect = &existing;
                        break;
                    }
                }
            }
            if (!subUploadRect)
            {
                try
                {
                    PendingUiSubRect fresh{};
                    fresh.x = static_cast<U32>(xPos);
                    fresh.y = static_cast<U32>(yPos);
                    fresh.w = subW;
                    fresh.h = subH;
                    fresh.rgba.resize(subBytes);
                    entry.pendingSubRects.push_back(std::move(fresh));
                    subUploadRect = &entry.pendingSubRects.back();
                }
                catch (...)
                {
                    subUploadRect = nullptr;
                }
            }
        }

        const std::size_t rowByteLen = static_cast<std::size_t>(subW) * 4u;
        for (S32 r = 0; r < height; ++r)
        {
            const U8* srcRow = datap +
                (static_cast<std::size_t>(yPos + r) * static_cast<std::size_t>(dataWidth) +
                 static_cast<std::size_t>(xPos)) * srcBpp;
            U8* dstRow = entry.cpuBytes.data() +
                (static_cast<std::size_t>(yPos + r) * tw + static_cast<std::size_t>(xPos)) * 4u;
            if (!overwroteExistingContent)
            {
                for (std::size_t bi = 0u; bi < rowByteLen; ++bi)
                {
                    if (dstRow[bi] != 0u)
                    {
                        overwroteExistingContent = true;
                        break;
                    }
                }
            }
            unpackUiPixelRowToRgba8(
                dstRow,
                srcRow,
                subW,
                formatInternal,
                formatPrimary,
                formatType,
                components);
            if (subUploadRect)
            {
                std::memcpy(
                    subUploadRect->rgba.data() + static_cast<std::size_t>(r) * rowByteLen,
                    dstRow,
                    rowByteLen);
            }
        }
        if (subUploadRect)
        {
            subUploadRect->serial = eng.nextPendingSubRectSerial++;
        }
        entry.hasValidContent = true;
        if (!subUploadRect)
        {
            entry.dirty = true;
        }
        entry.stagedFrame = static_cast<U64>(LLFrameTimer::getFrameCount());
        entry.pendingUploadFence = 0u;
        entry.pendingUploadFenceRev = 0u;
        advanceNativeUiTextureRevision(entry);
        if (overwroteExistingContent)
        {
            ++entry.contentOverwriteRevision;
        }
        ++eng.counters.stagedSubImageUpdates;
        if (entry.lastUiDrawFrame > 0u)
        {
            firedodoBumpLluiTreeMutationEpoch();
        }
    }

    static void onNativeUiCopyFromFramebuffer(
        const LLImageGL* owner,
        U32 texName,
        S32 texWidth,
        S32 texHeight,
        S32 dstX,
        S32 dstY,
        S32 srcX,
        S32 srcY,
        S32 width,
        S32 height,
        S32 addressMode,
        S32 filterOption) noexcept
    {
        if (texName == 0u || texWidth <= 0 || texHeight <= 0 || width <= 0 || height <= 0) return;

        const LLRenderTarget* boundTarget = LLRenderTarget::getCurrentBoundTarget();
        auto& eng = uiEngine();
        std::lock_guard<std::mutex> lock(eng.mutex);

        const LLRenderTarget* srcRtt = boundTarget ? boundTarget : eng.currentBoundRtt;
        if (!srcRtt) return;

        auto& entry = eng.texMap[texName];
        ++eng.texStageSerial;
        if (entry.owner != owner)
        {
            entry.residentWorldMediaPaint.reset();
            entry.isLocalSkinFile = false;
            entry.isSubRectAtlas = false;
            entry.hasNonUiWorldRole = false;
            entry.worldKey = 0u;
            entry.ownerCategory = -1;
        }
        entry.owner = owner;
        if (owner != nullptr)
        {
            entry.ownerCategory = owner->getCategory();
        }
        entry.texName = texName;
        entry.width = static_cast<U32>(texWidth);
        entry.height = static_cast<U32>(texHeight);
        entry.dxgiFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
        entry.isCompressed = false;
        entry.isRttCopyTarget = true;
        entry.residentWorldMediaPaint.reset();
        entry.addressMode = addressMode;
        entry.filterOption = filterOption;
        entry.hasValidContent = true;
        if (dstX == 0 && dstY == 0 && width == texWidth && height == texHeight)
        {
            entry.dirty = false;
            entry.pendingSubRects.clear();
            entry.allowCpuDrop = true;
            if (firedodoIsNativeD3D12ZeroGlModeActive())
            {
                std::vector<U8>().swap(entry.cpuBytes);
                entry.cpuBytesDropped = true;
            }
        }
        advanceNativeUiTextureRevision(entry);
        ++entry.contentOverwriteRevision;

        NativeUiCommand cmd{};
        cmd.kind = NativeUiCmdKind::RttCopyToTexture;
        cmd.subpass = eng.currentSubpass;
        cmd.boundRtt = srcRtt;
        cmd.dstTexName = texName;
        cmd.dstTexWidth = static_cast<U32>(texWidth);
        cmd.dstTexHeight = static_cast<U32>(texHeight);
        cmd.copyDstX = dstX;
        cmd.copyDstY = dstY;
        cmd.copySrcX = srcX;
        cmd.copySrcY = srcY;
        cmd.copyWidth = width;
        cmd.copyHeight = height;
        cmd.copyAddressMode = addressMode;
        cmd.copyFilterOption = filterOption;
        eng.frameCommands.push_back(cmd);
    }

    static void onNativeUiUpdateSampler(
        const LLImageGL* owner,
        U32 texName,
        S32 addressMode,
        S32 filterOption) noexcept
    {
        if (texName == 0u) return;
        auto& eng = uiEngine();
        std::lock_guard<std::mutex> lock(eng.mutex);
        const auto it = eng.texMap.find(texName);
        if (it != eng.texMap.end())
        {
            if (owner && owner != it->second.owner)
            {
                it->second.residentWorldMediaPaint.reset();
                it->second.owner = owner;
            }
            it->second.addressMode = addressMode;
            it->second.filterOption = filterOption;
        }
    }

    static void onNativeUiRetireTexture(
        const LLImageGL* owner,
        U32 texName) noexcept
    {
        if (texName == 0u && owner == nullptr) return;
        auto& eng = uiEngine();
        std::lock_guard<std::mutex> lock(eng.mutex);
        if (texName != 0u)
        {
            const auto it = eng.texMap.find(texName);
            if (it != eng.texMap.end())
            {
                if (it->second.gpuTex)
                {
                    deferUiObjectReleaseLocked(eng, it->second.gpuTex);
                    it->second.gpuTex = nullptr;
                    it->second.gpuAllocBytes = 0u;
                }
                if (!it->second.cpuBytes.empty())
                {
                    it->second.isLocalSkinFile = false;
                    it->second.isSubRectAtlas = false;
                    (void)reclaimUiEntryCpuBytesLocked(it->second);
                }
                eng.texMap.erase(it);
            }
        }
        if (owner != nullptr)
        {
            for (auto it = eng.texMap.begin(); it != eng.texMap.end();)
            {
                if (!it->second.isRttCopyTarget && it->second.owner == owner)
                {
                    if (it->second.gpuTex)
                    {
                        deferUiObjectReleaseLocked(eng, it->second.gpuTex);
                        it->second.gpuTex = nullptr;
                        it->second.gpuAllocBytes = 0u;
                    }
                    if (!it->second.cpuBytes.empty())
                    {
                        it->second.isLocalSkinFile = false;
                        it->second.isSubRectAtlas = false;
                        (void)reclaimUiEntryCpuBytesLocked(it->second);
                    }
                    it = eng.texMap.erase(it);
                }
                else
                {
                    ++it;
                }
            }
        }
    }

    static void releaseRttGpuResourcesLocked(NativeD3D12UiEngine& eng, NativeUiRttEntry& rtt) noexcept
    {
        if (rtt.colorTex)
        {
            deferUiObjectReleaseLocked(eng, rtt.colorTex);
            rtt.colorTex = nullptr;
        }
        rtt.colorAllocBytes = 0u;
        if (rtt.depthTex)
        {
            deferUiObjectReleaseLocked(eng, rtt.depthTex);
            rtt.depthTex = nullptr;
        }
        rtt.depthAllocBytes = 0u;
        if (rtt.rtvSlot != 0xFFFFFFFFu)
        {
            eng.freeRttRtvSlots.push_back(rtt.rtvSlot);
            rtt.rtvSlot = 0xFFFFFFFFu;
        }
        if (rtt.dsvSlot != 0xFFFFFFFFu)
        {
            eng.freeRttDsvSlots.push_back(rtt.dsvSlot);
            rtt.dsvSlot = 0xFFFFFFFFu;
        }
    }

    static void onNativeRttRegister(
        const LLRenderTarget* target,
        U32 fboId,
        U32 colorTexId,
        U32 depthTexId,
        U32 resX,
        U32 resY,
        U32 /*colorFormat*/,
        bool useDepth) noexcept
    {
        if (!target || resX == 0u || resY == 0u) return;
        auto& eng = uiEngine();
        std::lock_guard<std::mutex> lock(eng.mutex);
        auto& entry = eng.rttMap[target];
        const bool effUseDepth = useDepth || entry.promoted3DDepth;
        if (entry.width != resX || entry.height != resY || entry.useDepth != effUseDepth)
        {
            releaseRttGpuResourcesLocked(eng, entry);
            ++entry.contentSerial;
        }
        entry.target = target;
        entry.fboId = fboId;
        entry.colorTexId = colorTexId;
        entry.depthTexId = depthTexId;
        entry.width = resX;
        entry.height = resY;
        entry.useDepth = effUseDepth;
    }

    static void onNativeRttBind(const LLRenderTarget* target) noexcept
    {
        auto& eng = uiEngine();
        std::lock_guard<std::mutex> lock(eng.mutex);
        eng.currentBoundRtt = target;
    }

    static void recordNativeRttClear(
        const LLRenderTarget* target,
        bool clearColor,
        const float (&rgba)[4],
        bool clearDepth,
        float depth) noexcept
    {
        if (!target || (!clearColor && !clearDepth)) return;
        auto& eng = uiEngine();
        std::lock_guard<std::mutex> lock(eng.mutex);
        auto& rttEntry = eng.rttMap[target];
        if (rttEntry.target == nullptr)
        {
            rttEntry.target = target;
            rttEntry.width = std::max<U32>(1u, target->getWidth());
            rttEntry.height = std::max<U32>(1u, target->getHeight());
            rttEntry.useDepth = (target->getDepth() != 0u);
        }
        if (clearDepth)
        {
            rttEntry.useDepth = true;
            rttEntry.promoted3DDepth = true;
        }
        ++rttEntry.contentSerial;
        NativeUiCommand cmd{};
        cmd.kind = NativeUiCmdKind::RttClear;
        cmd.subpass = eng.currentSubpass;
        cmd.boundRtt = target;
        cmd.clearColor = clearColor;
        cmd.clearDepth = clearDepth;
        for (int i = 0; i < 4; ++i) cmd.clearRgba[i] = rgba[i];
        cmd.clearDepthVal = depth;
        eng.frameCommands.push_back(cmd);
    }

    static void onNativeRttClear(
        const LLRenderTarget* target,
        bool clearColor,
        bool clearDepth) noexcept
    {
        static constexpr float kDefaultRttClear[4] = {0.f, 0.f, 0.f, 0.f};
        recordNativeRttClear(target, clearColor, kDefaultRttClear, clearDepth, 1.0f);
    }

    static void onNativeRttRetire(
        const LLRenderTarget* target,
        U32 /*fboId*/,
        U32 colorTexId,
        U32 depthTexId) noexcept
    {
        if (!target) return;
        auto& eng = uiEngine();
        std::lock_guard<std::mutex> lock(eng.mutex);
        if (eng.currentBoundRtt == target)
        {
            eng.currentBoundRtt = nullptr;
        }
        eng.rtt3DClearedTargets.erase(
            std::remove(eng.rtt3DClearedTargets.begin(), eng.rtt3DClearedTargets.end(), target),
            eng.rtt3DClearedTargets.end());
        eng.frameCommands.erase(
            std::remove_if(
                eng.frameCommands.begin(),
                eng.frameCommands.end(),
                [target](const NativeUiCommand& c) noexcept {
                    return c.boundRtt == target;
                }),
            eng.frameCommands.end());
        for (auto& c : eng.frameCommands)
        {
            const bool matchNameOnly =
                (c.tex0OwnerRenderTarget == nullptr) &&
                (c.tex0Name != 0u) &&
                ((colorTexId != 0u && c.tex0Name == colorTexId) ||
                 (depthTexId != 0u && c.tex0Name == depthTexId)) &&
                (eng.texMap.find(c.tex0Name) == eng.texMap.end());
            if (c.tex0OwnerRenderTarget == target || matchNameOnly)
            {
                c.tex0OwnerRenderTarget = nullptr;
                c.tex0Name = 0u;
                c.tex0WorldKey = 0u;
                c.tex0Pending = true;
                c.tex0HadOwner = true;
            }
        }
        const auto it = eng.rttMap.find(target);
        if (it != eng.rttMap.end())
        {
            releaseRttGpuResourcesLocked(eng, it->second);
            eng.rttMap.erase(it);
        }
    }

    static bool isBlueHighlightDraw(const NativeUiCommand& cmd) noexcept
    {
        return cmd.shaderKind == 3u && cmd.diffuseColor[0] == 0.f && cmd.diffuseColor[1] == 0.f &&
               cmd.diffuseColor[2] == 1.f && cmd.diffuseColor[3] == 1.f;
    }

    static void onNativeUiVertexDraw(
        const LLVertexBuffer* vb,
        U32 mode,
        bool indexed,
        U32 firstOrStart,
        U32 /*endVertex*/,
        U32 count,
        U32 indicesOffset,
        U32 typeMask,
        U32 numVerts,
        U32 numIndices,
        U32 indicesStride,
        const U8* mappedVertexData,
        const U8* mappedIndexData,
        const U32* offsets) noexcept
    {
        if (!firedodoIsNativeD3D12UiPassScopeActive()) return;
        if (!mappedVertexData || !offsets || count == 0u || numVerts == 0u) return;
        if ((typeMask & LLVertexBuffer::MAP_VERTEX) == 0u) return;
        if (indexed && (!mappedIndexData || (indicesOffset + count) > numIndices)) return;
        if (!indexed && (firstOrStart + count) > numVerts) return;

        U8 geomMode = 0u; // 0=TriangleList, 1=LineList, 2=PointList
        U32 expandedCount = 0u;
        switch (mode)
        {
        case LLRender::TRIANGLES:
            geomMode = 0u;
            expandedCount = (count / 3u) * 3u;
            break;
        case LLRender::TRIANGLE_STRIP:
        case LLRender::TRIANGLE_FAN:
            geomMode = 0u;
            expandedCount = (count >= 3u) ? (count - 2u) * 3u : 0u;
            break;
        case LLRender::POINTS:
            geomMode = 2u;
            expandedCount = count;
            break;
        case LLRender::LINES:
            geomMode = 1u;
            expandedCount = (count / 2u) * 2u;
            break;
        case LLRender::LINE_STRIP:
            geomMode = 1u;
            expandedCount = (count >= 2u) ? (count - 1u) * 2u : 0u;
            break;
        case LLRender::LINE_LOOP:
            geomMode = 1u;
            expandedCount = (count >= 2u) ? count * 2u : 0u;
            break;
        default:
            return;
        }
        if (expandedCount == 0u) return;

        NativeUiCommand cmd{};
        cmd.kind = NativeUiCmdKind::UiDraw;
        cmd.boundRtt = LLRenderTarget::getCurrentBoundTarget();
        cmd.geomMode = geomMode;

        firedodoQueryNativeUiBoundShaderSemantics(
            cmd.shaderKind,
            cmd.diffuseColor,
            cmd.clipPlane,
            cmd.minimumAlpha);

        firedodoQueryNativeUiTrackedGlState(
            cmd.blendEnabled,
            cmd.cullEnabled,
            cmd.cullFaceMode,
            cmd.wireframe,
            cmd.depthEnabled,
            cmd.depthWrite,
            cmd.depthFunc,
            cmd.scissorEnabled,
            cmd.scissorBox);

        bool unusedHasMips = false;
        const LLTexture* rawTex0OwnerTexture = nullptr;
        const LLImageGL* rawTex0OwnerImageGL = nullptr;
        firedodoQueryNativeUiRenderState(
            cmd.mvp,
            cmd.mv,
            cmd.tex0,
            cmd.blendColorSrc,
            cmd.blendColorDst,
            cmd.blendAlphaSrc,
            cmd.blendAlphaDst,
            cmd.colorWriteMask,
            cmd.tex0Pending,
            cmd.tex0BindDepth,
            cmd.tex0ExplicitAddress,
            cmd.tex0ExplicitFilter,
            unusedHasMips,
            cmd.tex0AddressMode,
            cmd.tex0FilterOption,
            cmd.tex0Name,
            rawTex0OwnerTexture,
            rawTex0OwnerImageGL,
            cmd.tex0OwnerRenderTarget);

        // HUD-RC1: LLPipeline::renderGeomPostDeferred() sets gGL.setColorMask(true, false) (0x07) across
        // non-alpha HUD pools, which previously left directPresentUiLayerD3D12.a == 0.0 so PSDisplayCompositeMain
        // let the 3D world shine 100% through opaque HUDs. Promote any RGB-writing draw on the main premultiplied
        // UI/HUD coverage target to 0x0F (D3D12_COLOR_WRITE_ENABLE_ALL).
        if (cmd.boundRtt == nullptr && (cmd.colorWriteMask & 0x07u) != 0u)
        {
            cmd.colorWriteMask = 0x0Fu;
        }

        auto captureCmdTexMetadata = [](NativeUiCommand& dstCmd, const LLTexture* ownerTex, const LLImageGL* ownerImg) noexcept {
            dstCmd.tex0WorldKey = 0u;
            dstCmd.tex0IsUiLayout = false;
            dstCmd.tex0IsLocalSkinFile = false;
            dstCmd.tex0HadOwner =
                (ownerTex != nullptr || ownerImg != nullptr || dstCmd.tex0OwnerRenderTarget != nullptr);
            dstCmd.tex0DiagWanted = false;
            dstCmd.tex0DiagOrigW = 0u;
            dstCmd.tex0DiagOrigH = 0u;
            dstCmd.tex0DiagFullW = 0u;
            dstCmd.tex0DiagFullH = 0u;
            dstCmd.tex0DiagShortName[0] = '\0';

            if (ownerTex != nullptr && dstCmd.tex0OwnerRenderTarget == nullptr)
            {
                if (const auto* vtex = dynamic_cast<const LLViewerTexture*>(ownerTex))
                {
                    static const bool sDiagEnabled = []() noexcept {
                        const char* value = std::getenv("FIREDODO_FAS20_UI_DIAGNOSTICS");
                        return value && value[0] == '1' && value[1] == '\0';
                    }();
                    if (sDiagEnabled)
                    {
                        if (const auto* ftex = dynamic_cast<const LLViewerFetchedTexture*>(vtex))
                        {
                            const std::string& diagUrl = ftex->getUrl();
                            const std::size_t namePos = diagUrl.find_last_of("/\\");
                            const std::size_t nameStart = (namePos == std::string::npos) ? 0u : namePos + 1u;
                            if (diagUrl.compare(nameStart, 4u, "Cam_") == 0 ||
                                diagUrl.compare(nameStart, 9u, "Movement_") == 0 ||
                                diagUrl.compare(nameStart, 5u, "Move_") == 0)
                            {
                                dstCmd.tex0DiagWanted = true;
                                const std::size_t copyLen =
                                    std::min<std::size_t>(sizeof(dstCmd.tex0DiagShortName) - 1u, diagUrl.size() - nameStart);
                                if (copyLen > 0u)
                                {
                                    std::memcpy(dstCmd.tex0DiagShortName, diagUrl.data() + nameStart, copyLen);
                                }
                                dstCmd.tex0DiagShortName[copyLen] = '\0';
                                const S32 ow = const_cast<LLViewerFetchedTexture*>(ftex)->getOriginalWidth();
                                const S32 oh = const_cast<LLViewerFetchedTexture*>(ftex)->getOriginalHeight();
                                const S32 fw = ftex->getFullWidth();
                                const S32 fh = ftex->getFullHeight();
                                dstCmd.tex0DiagOrigW = static_cast<U16>(std::clamp(ow, 0, 65535));
                                dstCmd.tex0DiagOrigH = static_cast<U16>(std::clamp(oh, 0, 65535));
                                dstCmd.tex0DiagFullW = static_cast<U16>(std::clamp(fw, 0, 65535));
                                dstCmd.tex0DiagFullH = static_cast<U16>(std::clamp(fh, 0, 65535));
                            }
                        }
                    }

                    if (isNativeUiLayoutTexture(vtex))
                    {
                        dstCmd.tex0IsUiLayout = true;
                        dstCmd.tex0IsLocalSkinFile = isLocalSkinViewerTexture(vtex);
                        return;
                    }
                    const bool isFetchedOrLod =
                        (vtex->getType() == LLViewerTexture::FETCHED_TEXTURE ||
                         vtex->getType() == LLViewerTexture::LOD_TEXTURE);
                    if (isFetchedOrLod)
                    {
                        auto* ftex = const_cast<LLViewerFetchedTexture*>(static_cast<const LLViewerFetchedTexture*>(vtex));
                        const bool isHudStatsTex =
                            LLPipeline::sRenderingHUDs ||
                            (ftex->getBoostLevel() >= LLGLTexture::BOOST_HUD);
                        const F32 minUiVirtualSize = isHudStatsTex ? 4194304.0f : 65536.0f;
                        if (ftex->getMaxVirtualSize() < minUiVirtualSize)
                        {
                            ftex->addTextureStats(minUiVirtualSize);
                        }
                    }
                    dstCmd.tex0WorldKey = (vtex->getNativeCopyTextureResource() != 0u)
                        ? vtex->getNativeCopyTextureResource()
                        : static_cast<U64>(reinterpret_cast<std::uintptr_t>(vtex));
                    if (dstCmd.tex0WorldKey != 0u && sPrepareUiWorldTexFn != nullptr)
                    {
                        bool stagedInUiEngine = false;
                        if (dstCmd.tex0Name != 0u)
                        {
                            const U32 goalExtent =
                                (vtex->getFullWidth() > 0 && vtex->getFullHeight() > 0)
                                    ? std::min<U32>(
                                          2048u,
                                          static_cast<U32>(std::max(vtex->getFullWidth(), vtex->getFullHeight())))
                                    : 256u;
                            auto& engCheck = uiEngine();
                            std::lock_guard<std::mutex> lock(engCheck.mutex);
                            const auto itT = engCheck.texMap.find(dstCmd.tex0Name);
                            if (itT != engCheck.texMap.end())
                            {
                                itT->second.worldKey = dstCmd.tex0WorldKey;
                                if (itT->second.hasValidContent)
                                {
                                    const bool isCoarsePreview =
                                        isFetchedOrLod &&
                                        ((vtex->getDiscardLevel() > 0) ||
                                         (std::max(itT->second.width, itT->second.height) < goalExtent));
                                    stagedInUiEngine = !isCoarsePreview;
                                }
                            }
                        }
                        if (!stagedInUiEngine)
                        {
                            sPrepareUiWorldTexFn(vtex, dstCmd.tex0WorldKey);
                        }
                    }
                }
            }
        };

        auto populateCmdTexUnit = [&](NativeUiCommand& dstCmd, U32 unitIdx, const LLTexture* initOwnerTex, const LLImageGL* initOwnerImg) noexcept {
            const LLTexture* unitOwnerTex = initOwnerTex;
            const LLImageGL* unitOwnerImg = initOwnerImg;
            if (unitIdx > 0u)
            {
                bool unitHasMips = false;
                firedodoQueryNativeUiTexUnitSlot(
                    unitIdx,
                    dstCmd.tex0Pending,
                    dstCmd.tex0BindDepth,
                    dstCmd.tex0ExplicitAddress,
                    dstCmd.tex0ExplicitFilter,
                    unitHasMips,
                    dstCmd.tex0AddressMode,
                    dstCmd.tex0FilterOption,
                    dstCmd.tex0Name,
                    unitOwnerTex,
                    unitOwnerImg,
                    dstCmd.tex0OwnerRenderTarget);
            }
            captureCmdTexMetadata(dstCmd, unitOwnerTex, unitOwnerImg);
        };

        S32 customVp[4]{0, 0, 0, 0};
        if (firedodoGetNativeUiCustomViewport(customVp) && customVp[2] > 0 && customVp[3] > 0)
        {
            cmd.hasCustomViewport = true;
            for (int i = 0; i < 4; ++i) cmd.viewportBox[i] = customVp[i];
        }
        else if (cmd.boundRtt != nullptr)
        {
            cmd.hasCustomViewport = true;
            cmd.viewportBox[0] = 0;
            cmd.viewportBox[1] = 0;
            cmd.viewportBox[2] = static_cast<S32>(cmd.boundRtt->getWidth());
            cmd.viewportBox[3] = static_cast<S32>(cmd.boundRtt->getHeight());
        }
        else if (gGLViewport[2] > 0 && gGLViewport[3] > 0)
        {
            cmd.hasCustomViewport = true;
            for (int i = 0; i < 4; ++i) cmd.viewportBox[i] = gGLViewport[i];
        }

        constexpr U32 kMapTextureIndex = (1u << LLVertexBuffer::TYPE_TEXTURE_INDEX);
        const bool hasUv = (typeMask & LLVertexBuffer::MAP_TEXCOORD0) != 0u;
        const bool hasColor = (typeMask & LLVertexBuffer::MAP_COLOR) != 0u;
        const U32 posOffset = offsets[LLVertexBuffer::TYPE_VERTEX];
        const U32 uvOffset = hasUv ? offsets[LLVertexBuffer::TYPE_TEXCOORD0] : 0u;
        const U32 colOffset = hasColor ? offsets[LLVertexBuffer::TYPE_COLOR] : 0u;
        const U32 posStride = LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX];
        const U32 uvStride = LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_TEXCOORD0];
        const U32 colStride = LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_COLOR];

        U32 maxIndexedChannels = 0u;
        S32 shaderDiffuseChannel = -1;
        bool isHudPbrShader = false;
        bool isHudPbrOpaqueShader = false;
        firedodoQueryNativeUiBoundShaderTextureRouting(
            maxIndexedChannels,
            shaderDiffuseChannel,
            isHudPbrShader,
            isHudPbrOpaqueShader);
        const NativeUiHudBoundShaderInfo hudShaderInfo =
            classifyNativeUiBoundHudShader(LLGLSLShader::sCurBoundShaderPtr);
        if (maxIndexedChannels > 16u)
        {
            maxIndexedChannels = 16u;
        }
        const bool canUseIndexedTex =
            (maxIndexedChannels > 1u) &&
            ((typeMask & kMapTextureIndex) != 0u) &&
            (posStride >= 16u);

        bool applyHudGltfUvTransform = false;
        bool applyHudGltfBaseColor = false;
        bool forceHudPbrOpaqueVertexAlpha = false;
        F32 hudGltfTransform[8] = {1.f, 1.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f};
        F32 hudGltfBaseColorSrgb[4] = {1.f, 1.f, 1.f, 1.f};
        F32 origTex0Matrix[16]{};

        // HUD-RC2..RC4: Explicitly handle non-alpha HUD shaders (gHUDFullbrightProgram,
        // gHUDFullbrightShinyProgram, gHUDFullbrightAlphaMaskProgram, gHUDPBROpaqueProgram).
        if (hudShaderInfo.isHudFullbright || hudShaderInfo.isHudFullbrightShiny)
        {
            cmd.shaderKind = 0u;
            cmd.blendEnabled = false;
            cmd.forceOpaqueAlpha = true;
            cmd.hudPsFlags |= 2u; // outCol = float4(pin.col.rgb * t.rgb, 1.0f), ignoring SHININESS_TO_ALPHA in pin.col.a & <1 diffuse alpha
            cmd.diffuseColor[3] = 1.0f;
            forceHudPbrOpaqueVertexAlpha = true;
        }
        else if (hudShaderInfo.isHudFullbrightAlphaMask)
        {
            cmd.shaderKind = 2u;
            if (cmd.minimumAlpha <= 0.0f)
            {
                cmd.minimumAlpha = 0.004f;
            }
            cmd.blendEnabled = false;
            cmd.forceOpaqueAlpha = true;
            cmd.hudPsFlags |= 1u; // test (t.a < minimumAlpha) BEFORE multiplying pin.col, then output float4(pin.col.rgb * t.rgb, 1.0f)
            cmd.diffuseColor[3] = 1.0f;
        }
        else if (hudShaderInfo.isHudFullbrightAlphaMaskBlended)
        {
            cmd.shaderKind = 2u;
            if (cmd.minimumAlpha <= 0.0f)
            {
                cmd.minimumAlpha = 0.004f;
            }
        }

        if (isHudPbrShader)
        {
            F32 gltfBaseColorSrgb[4] = {1.f, 1.f, 1.f, 1.f};
            S32 gltfAlphaMode = 0;
            F32 gltfAlphaCutoff = 0.5f;
            if (firedodoLookupNativeUiHudGltfDraw(
                    vb,
                    indicesOffset,
                    count,
                    hudGltfTransform,
                    gltfBaseColorSrgb,
                    gltfAlphaMode,
                    gltfAlphaCutoff))
            {
                applyHudGltfUvTransform = true;
                applyHudGltfBaseColor = true;
                std::memcpy(hudGltfBaseColorSrgb, gltfBaseColorSrgb, sizeof(hudGltfBaseColorSrgb));
                std::memcpy(origTex0Matrix, cmd.tex0, sizeof(origTex0Matrix));
                std::memset(cmd.tex0, 0, sizeof(cmd.tex0));
                cmd.tex0[0] = cmd.tex0[5] = cmd.tex0[10] = cmd.tex0[15] = 1.0f;

                for (int ci = 0; ci < 4; ++ci)
                {
                    cmd.diffuseColor[ci] = gltfBaseColorSrgb[ci];
                }
                if (gltfAlphaMode == 2) // LLGLTFMaterial::ALPHA_MODE_MASK
                {
                    cmd.shaderKind = 2u;
                    cmd.minimumAlpha = gltfAlphaCutoff;
                    cmd.blendEnabled = false;
                    cmd.forceOpaqueAlpha = true;
                }
                else if (gltfAlphaMode == 0 || isHudPbrOpaqueShader) // ALPHA_MODE_OPAQUE
                {
                    cmd.blendEnabled = false;
                    cmd.forceOpaqueAlpha = true;
                    cmd.hudPsFlags |= 2u;
                    cmd.diffuseColor[3] = 1.0f;
                    forceHudPbrOpaqueVertexAlpha = true;
                }
                if (const auto probe = sHudGltfShaderHitProbeForTest)
                {
                    probe(gltfAlphaMode, hudGltfTransform, gltfBaseColorSrgb, gltfAlphaCutoff);
                }
            }
            else if (isHudPbrOpaqueShader)
            {
                cmd.blendEnabled = false;
                cmd.forceOpaqueAlpha = true;
                cmd.hudPsFlags |= 2u;
                cmd.diffuseColor[3] = 1.0f;
                forceHudPbrOpaqueVertexAlpha = true;
            }
        }

        const U32 fallbackRgba =
            (static_cast<U32>(floatToUnorm8(cmd.diffuseColor[0]))) |
            (static_cast<U32>(floatToUnorm8(cmd.diffuseColor[1])) << 8u) |
            (static_cast<U32>(floatToUnorm8(cmd.diffuseColor[2])) << 16u) |
            (static_cast<U32>(floatToUnorm8(cmd.diffuseColor[3])) << 24u);

        auto resolveLogicalVertex = [&](U32 k, U32& outVertIdx) noexcept -> bool {
            if (!indexed)
            {
                outVertIdx = firstOrStart + k;
                return outVertIdx < numVerts;
            }
            if (indicesStride == 4u)
            {
                U32 idx32 = 0u;
                std::memcpy(&idx32, mappedIndexData + static_cast<std::size_t>(indicesOffset + k) * 4u, sizeof(U32));
                outVertIdx = idx32;
                return outVertIdx < numVerts;
            }
            U16 idx16 = 0u;
            std::memcpy(&idx16, mappedIndexData + static_cast<std::size_t>(indicesOffset + k) * 2u, sizeof(U16));
            outVertIdx = static_cast<U32>(idx16);
            return outVertIdx < numVerts;
        };

        // Wave C 4.1: Lit, Skinned & glTF-PBR 3D Offscreen RTT Preview Path
        if (cmd.boundRtt != nullptr && sRtt3DPreviewActiveAtomic.load(std::memory_order_acquire))
        {
            bool snap3DActive = false;
            FiredodoNativeRtt3DPreviewParams snapStudio{};
            std::vector<float> snapSkinPalette;
            U32 snapSkinCount = 0u;
            U32 snapSkinFloatsPerMat = 16u;
            bool snapUseWeight4 = false;
            bool snapShowHeatmap = false;
            bool snapGltfActive = false;
            FiredodoNativeRttGltfPreviewMaterialDesc snapGltfDesc{};
            {
                auto& engSnap = uiEngine();
                std::lock_guard<std::mutex> lockSnap(engSnap.mutex);
                snap3DActive = engSnap.rtt3DPreviewActive;
                if (snap3DActive)
                {
                    snapStudio = engSnap.rtt3DParams;
                    snapSkinCount = engSnap.rttSkinMatrixCount;
                    snapSkinFloatsPerMat = engSnap.rttSkinFloatsPerMatrix;
                    snapUseWeight4 = engSnap.rttSkinUseWeight4;
                    snapShowHeatmap = engSnap.rttSkinShowHeatmap;
                    if (snapSkinCount > 0u && !engSnap.rttSkinPalette.empty())
                    {
                        snapSkinPalette = engSnap.rttSkinPalette;
                    }
                    snapGltfActive = engSnap.rttGltfActive;
                    if (snapGltfActive)
                    {
                        snapGltfDesc = engSnap.rttGltfDesc;
                    }
                }
            }

            if (snap3DActive)
            {
                NativeUi3DPreviewPayload payload{};
                payload.studio = snapStudio;
                payload.isGltfPbr = snapGltfActive;
                payload.isOpaqueFullbright = !snapGltfActive &&
                    LLGLSLShader::sCurBoundShaderPtr == &gDeferredFullbrightProgram;
                if (payload.isOpaqueFullbright)
                {
                    // Opaque classic vertices pack shininess in COLOR.a.
                    cmd.blendEnabled = false;
                }

                if (snapGltfActive)
                {
                    for (int ci = 0; ci < 4; ++ci) payload.baseColorFactor[ci] = snapGltfDesc.baseColorFactor[ci];
                    for (int ci = 0; ci < 3; ++ci) payload.emissiveFactor[ci] = snapGltfDesc.emissiveFactor[ci];
                    payload.metallicFactor = std::clamp(snapGltfDesc.metallicFactor, 0.0f, 1.0f);
                    payload.roughnessFactor = std::clamp(snapGltfDesc.roughnessFactor, 0.04f, 1.0f);
                    payload.alphaCutoff = snapGltfDesc.alphaCutoff;
                    payload.normalScale = snapGltfDesc.normalScale;
                    payload.occlusionStrength = std::clamp(snapGltfDesc.occlusionStrength, 0.0f, 1.0f);
                    payload.alphaMode = snapGltfDesc.alphaMode;

                    LLGLTexture* const gltfTexPtrs[4] = {
                        snapGltfDesc.baseColorTex,
                        snapGltfDesc.normalTex,
                        snapGltfDesc.metallicRoughnessTex,
                        snapGltfDesc.emissiveTex};
                    for (int ti = 0; ti < 4; ++ti)
                    {
                        LLGLTexture* glTex = gltfTexPtrs[ti];
                        if (!glTex) continue;
                        NativeUiCommand tmpCmd{};
                        tmpCmd.tex0Name = glTex->getTexName();
                        LLImageGL* glImg = glTex->getGLTexture();
                        captureCmdTexMetadata(tmpCmd, glTex, glImg);
                        auto& ref = payload.pbrTex[ti];
                        ref.present = true;
                        ref.pending = false;
                        ref.isUiLayoutTex = tmpCmd.tex0IsUiLayout;
                        ref.hadOwner = true;
                        ref.addressMode = 0; // TAM_WRAP
                        ref.filterOption = 1; // TFO_BILINEAR
                        ref.texName = tmpCmd.tex0Name;
                        ref.worldKey = tmpCmd.tex0WorldKey;
                    }
                }
                else
                {
                    const U32 singleUnit = (maxIndexedChannels == 0u && shaderDiffuseChannel > 0)
                        ? static_cast<U32>(shaderDiffuseChannel)
                        : 0u;
                    populateCmdTexUnit(cmd, singleUnit, rawTex0OwnerTexture, rawTex0OwnerImageGL);
                    const bool untextured =
                        (cmd.shaderKind == 5u) ||
                        (!cmd.tex0Pending &&
                         cmd.tex0Name == 0u &&
                         cmd.tex0WorldKey == 0u &&
                         !cmd.tex0HadOwner);
                    auto& ref = payload.pbrTex[0];
                    ref.present = !untextured;
                    ref.pending = cmd.tex0Pending;
                    ref.isUiLayoutTex = cmd.tex0IsUiLayout;
                    ref.hadOwner = cmd.tex0HadOwner;
                    ref.addressMode = cmd.tex0AddressMode;
                    ref.filterOption = cmd.tex0FilterOption;
                    ref.texName = cmd.tex0Name;
                    ref.worldKey = cmd.tex0WorldKey;
                }

                const bool hasNormal = (typeMask & LLVertexBuffer::MAP_NORMAL) != 0u;
                const bool hasTangent = (typeMask & LLVertexBuffer::MAP_TANGENT) != 0u;
                const bool hasWeight = (typeMask & LLVertexBuffer::MAP_WEIGHT) != 0u;
                const bool hasWeight4 = (typeMask & LLVertexBuffer::MAP_WEIGHT4) != 0u;
                const U32 nrmOffset = hasNormal ? offsets[LLVertexBuffer::TYPE_NORMAL] : 0u;
                const U32 tanOffset = hasTangent ? offsets[LLVertexBuffer::TYPE_TANGENT] : 0u;
                const U32 wgtOffset = hasWeight ? offsets[LLVertexBuffer::TYPE_WEIGHT] : 0u;
                const U32 wgt4Offset = hasWeight4 ? offsets[LLVertexBuffer::TYPE_WEIGHT4] : 0u;
                const U32 nrmStride = LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_NORMAL];
                const U32 tanStride = LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_TANGENT];
                const U32 wgtStride = LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_WEIGHT];
                const U32 wgt4Stride = LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_WEIGHT4];

                const bool validSkinPalette =
                    snapSkinCount > 0u &&
                    (snapSkinFloatsPerMat == 16u || snapSkinFloatsPerMat == 12u) &&
                    snapSkinPalette.size() >= static_cast<std::size_t>(snapSkinCount) * snapSkinFloatsPerMat;
                const bool applySkinning =
                    validSkinPalette && ((snapUseWeight4 && hasWeight4) || (!snapUseWeight4 && hasWeight));
                payload.wasSkinned = applySkinning;

                auto jointHeatmapRgb = [](U32 jointIdx, float& outR, float& outG, float& outB) noexcept {
                    const float h = std::fmod(static_cast<float>(jointIdx) * 0.61803398875f, 1.0f) * 6.0f;
                    const int sector = static_cast<int>(h);
                    const float f = h - static_cast<float>(sector);
                    const float p = 0.18f;
                    const float q = 0.95f * (1.0f - 0.81f * f);
                    const float t = 0.95f * (1.0f - 0.81f * (1.0f - f));
                    switch (sector % 6)
                    {
                    case 0: outR = 0.95f; outG = t;     outB = p;     break;
                    case 1: outR = q;     outG = 0.95f; outB = p;     break;
                    case 2: outR = p;     outG = 0.95f; outB = t;     break;
                    case 3: outR = p;     outG = q;     outB = 0.95f; break;
                    case 4: outR = t;     outG = p;     outB = 0.95f; break;
                    default:outR = 0.95f; outG = p;     outB = q;     break;
                    }
                };

                if (snapShowHeatmap && (hasWeight || hasWeight4))
                {
                    cmd.diffuseColor[0] = 1.0f;
                    cmd.diffuseColor[1] = 1.0f;
                    cmd.diffuseColor[2] = 1.0f;
                    cmd.diffuseColor[3] = 1.0f;
                    payload.pbrTex[0].present = false;
                }

                const U32 fallback3DRgba = snapGltfActive ? 0xFFFFFFFFu : fallbackRgba;

                auto readVertex3D = [&](U32 vIdx) noexcept -> NativeUi3DVertex {
                    NativeUi3DVertex v{};
                    std::memcpy(
                        v.pos,
                        mappedVertexData + static_cast<std::size_t>(posOffset) + static_cast<std::size_t>(vIdx) * posStride,
                        3u * sizeof(float));
                    if (hasNormal)
                    {
                        std::memcpy(
                            v.normal,
                            mappedVertexData + static_cast<std::size_t>(nrmOffset) + static_cast<std::size_t>(vIdx) * nrmStride,
                            3u * sizeof(float));
                    }
                    else
                    {
                        v.normal[0] = 0.0f;
                        v.normal[1] = 0.0f;
                        v.normal[2] = 1.0f;
                    }
                    if (hasTangent)
                    {
                        std::memcpy(
                            v.tangent,
                            mappedVertexData + static_cast<std::size_t>(tanOffset) + static_cast<std::size_t>(vIdx) * tanStride,
                            4u * sizeof(float));
                        if (std::fabs(v.tangent[3]) < 0.1f) v.tangent[3] = 1.0f;
                    }
                    else
                    {
                        v.tangent[0] = 0.0f;
                        v.tangent[1] = 0.0f;
                        v.tangent[2] = 0.0f;
                        v.tangent[3] = 0.0f;
                    }
                    if (hasUv)
                    {
                        std::memcpy(
                            v.uv,
                            mappedVertexData + static_cast<std::size_t>(uvOffset) + static_cast<std::size_t>(vIdx) * uvStride,
                            2u * sizeof(float));
                    }
                    if (hasColor)
                    {
                        std::memcpy(
                            &v.rgba,
                            mappedVertexData + static_cast<std::size_t>(colOffset) + static_cast<std::size_t>(vIdx) * colStride,
                            sizeof(U32));
                    }
                    else
                    {
                        v.rgba = fallback3DRgba;
                    }

                    U32 jIdx[4] = {0u, 0u, 0u, 0u};
                    float jWgt[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                    U32 activeWeightCount = 0u;
                    if (snapUseWeight4 && hasWeight4)
                    {
                        float rawW4[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                        std::memcpy(
                            rawW4,
                            mappedVertexData + static_cast<std::size_t>(wgt4Offset) + static_cast<std::size_t>(vIdx) * wgt4Stride,
                            4u * sizeof(float));
                        float wSum = 0.0f;
                        for (int wi = 0; wi < 4; ++wi)
                        {
                            const float c = std::isfinite(rawW4[wi]) ? std::max(0.0f, rawW4[wi]) : 0.0f;
                            const float fl = std::floor(c);
                            const U32 ji = (snapSkinCount > 0u)
                                ? static_cast<U32>(std::clamp<int>(static_cast<int>(fl), 0, static_cast<int>(snapSkinCount - 1u)))
                                : static_cast<U32>(std::max(0, static_cast<int>(fl)));
                            const float fw = c - fl;
                            jIdx[wi] = ji;
                            jWgt[wi] = fw;
                            wSum += fw;
                        }
                        if (wSum > 1e-6f)
                        {
                            const float invSum = 1.0f / wSum;
                            for (int wi = 0; wi < 4; ++wi) jWgt[wi] *= invSum;
                            activeWeightCount = 4u;
                        }
                    }
                    else if (hasWeight)
                    {
                        float rawW = 0.0f;
                        std::memcpy(
                            &rawW,
                            mappedVertexData + static_cast<std::size_t>(wgtOffset) + static_cast<std::size_t>(vIdx) * wgtStride,
                            sizeof(float));
                        const float c = std::isfinite(rawW) ? std::max(0.0f, rawW) : 0.0f;
                        const float fl = std::floor(c);
                        const int baseJ = std::max(0, static_cast<int>(fl));
                        const U32 j0 = (snapSkinCount > 0u)
                            ? static_cast<U32>(std::min<int>(baseJ, static_cast<int>(snapSkinCount - 1u)))
                            : static_cast<U32>(baseJ);
                        const U32 j1 = (snapSkinCount > 0u)
                            ? static_cast<U32>(std::min<int>(baseJ + 1, static_cast<int>(snapSkinCount - 1u)))
                            : static_cast<U32>(baseJ + 1);
                        const float f = std::clamp(c - fl, 0.0f, 1.0f);
                        jIdx[0] = j0;
                        jIdx[1] = j1;
                        jWgt[0] = 1.0f - f;
                        jWgt[1] = f;
                        activeWeightCount = 2u;
                    }

                    if (applySkinning && activeWeightCount > 0u)
                    {
                        if (snapSkinFloatsPerMat == 16u)
                        {
                            float bm[16] = {};
                            for (U32 wi = 0u; wi < activeWeightCount; ++wi)
                            {
                                const float w = jWgt[wi];
                                if (w <= 0.0f) continue;
                                const float* m = snapSkinPalette.data() + static_cast<std::size_t>(jIdx[wi]) * 16u;
                                for (int mi = 0; mi < 16; ++mi) bm[mi] += w * m[mi];
                            }
                            const float px = v.pos[0], py = v.pos[1], pz = v.pos[2];
                            v.pos[0] = px * bm[0] + py * bm[4] + pz * bm[8]  + bm[12];
                            v.pos[1] = px * bm[1] + py * bm[5] + pz * bm[9]  + bm[13];
                            v.pos[2] = px * bm[2] + py * bm[6] + pz * bm[10] + bm[14];
                            if (hasNormal)
                            {
                                const float nx = v.normal[0], ny = v.normal[1], nz = v.normal[2];
                                const float snx = nx * bm[0] + ny * bm[4] + nz * bm[8];
                                const float sny = nx * bm[1] + ny * bm[5] + nz * bm[9];
                                const float snz = nx * bm[2] + ny * bm[6] + nz * bm[10];
                                const float nLen = std::sqrt(snx * snx + sny * sny + snz * snz);
                                if (nLen > 1e-6f)
                                {
                                    v.normal[0] = snx / nLen;
                                    v.normal[1] = sny / nLen;
                                    v.normal[2] = snz / nLen;
                                }
                            }
                            if (hasTangent)
                            {
                                const float tx = v.tangent[0], ty = v.tangent[1], tz = v.tangent[2];
                                const float stx = tx * bm[0] + ty * bm[4] + tz * bm[8];
                                const float sty = tx * bm[1] + ty * bm[5] + tz * bm[9];
                                const float stz = tx * bm[2] + ty * bm[6] + tz * bm[10];
                                const float tLen = std::sqrt(stx * stx + sty * sty + stz * stz);
                                if (tLen > 1e-6f)
                                {
                                    v.tangent[0] = stx / tLen;
                                    v.tangent[1] = sty / tLen;
                                    v.tangent[2] = stz / tLen;
                                }
                            }
                        }
                        else // snapSkinFloatsPerMat == 12u (3x4 affine rows)
                        {
                            float bm[12] = {};
                            for (U32 wi = 0u; wi < activeWeightCount; ++wi)
                            {
                                const float w = jWgt[wi];
                                if (w <= 0.0f) continue;
                                const float* m = snapSkinPalette.data() + static_cast<std::size_t>(jIdx[wi]) * 12u;
                                for (int mi = 0; mi < 12; ++mi) bm[mi] += w * m[mi];
                            }
                            const float px = v.pos[0], py = v.pos[1], pz = v.pos[2];
                            v.pos[0] = px * bm[0] + py * bm[1] + pz * bm[2]  + bm[3];
                            v.pos[1] = px * bm[4] + py * bm[5] + pz * bm[6]  + bm[7];
                            v.pos[2] = px * bm[8] + py * bm[9] + pz * bm[10] + bm[11];
                            if (hasNormal)
                            {
                                const float nx = v.normal[0], ny = v.normal[1], nz = v.normal[2];
                                const float snx = nx * bm[0] + ny * bm[1] + nz * bm[2];
                                const float sny = nx * bm[4] + ny * bm[5] + nz * bm[6];
                                const float snz = nx * bm[8] + ny * bm[9] + nz * bm[10];
                                const float nLen = std::sqrt(snx * snx + sny * sny + snz * snz);
                                if (nLen > 1e-6f)
                                {
                                    v.normal[0] = snx / nLen;
                                    v.normal[1] = sny / nLen;
                                    v.normal[2] = snz / nLen;
                                }
                            }
                            if (hasTangent)
                            {
                                const float tx = v.tangent[0], ty = v.tangent[1], tz = v.tangent[2];
                                const float stx = tx * bm[0] + ty * bm[1] + tz * bm[2];
                                const float sty = tx * bm[4] + ty * bm[5] + tz * bm[6];
                                const float stz = tx * bm[8] + ty * bm[9] + tz * bm[10];
                                const float tLen = std::sqrt(stx * stx + sty * sty + stz * stz);
                                if (tLen > 1e-6f)
                                {
                                    v.tangent[0] = stx / tLen;
                                    v.tangent[1] = sty / tLen;
                                    v.tangent[2] = stz / tLen;
                                }
                            }
                        }
                    }

                    if (snapShowHeatmap && activeWeightCount > 0u)
                    {
                        float hr = 0.0f, hg = 0.0f, hb = 0.0f;
                        for (U32 wi = 0u; wi < activeWeightCount; ++wi)
                        {
                            if (jWgt[wi] <= 0.0f) continue;
                            float jr = 0.0f, jg = 0.0f, jb = 0.0f;
                            jointHeatmapRgb(jIdx[wi], jr, jg, jb);
                            hr += jWgt[wi] * jr;
                            hg += jWgt[wi] * jg;
                            hb += jWgt[wi] * jb;
                        }
                        v.rgba =
                            static_cast<U32>(floatToUnorm8(hr)) |
                            (static_cast<U32>(floatToUnorm8(hg)) << 8u) |
                            (static_cast<U32>(floatToUnorm8(hb)) << 16u) |
                            0xFF000000u;
                    }
                    return v;
                };

                std::vector<NativeUi3DVertex> localVerts3D;
                try
                {
                    localVerts3D.reserve(expandedCount);
                }
                catch (...)
                {
                    return;
                }

                auto push3DIdx = [&](U32 k) noexcept -> bool {
                    U32 vIdx = 0u;
                    if (!resolveLogicalVertex(k, vIdx)) return false;
                    localVerts3D.push_back(readVertex3D(vIdx));
                    return true;
                };

                bool ok3D = true;
                switch (mode)
                {
                case LLRender::TRIANGLES:
                    for (U32 k = 0u; k + 2u < count && ok3D; k += 3u)
                    {
                        ok3D = push3DIdx(k) && push3DIdx(k + 1u) && push3DIdx(k + 2u);
                    }
                    break;
                case LLRender::TRIANGLE_STRIP:
                    for (U32 t = 0u; t + 2u < count && ok3D; ++t)
                    {
                        if ((t & 1u) == 0u) ok3D = push3DIdx(t) && push3DIdx(t + 1u) && push3DIdx(t + 2u);
                        else ok3D = push3DIdx(t + 1u) && push3DIdx(t) && push3DIdx(t + 2u);
                    }
                    break;
                case LLRender::TRIANGLE_FAN:
                    for (U32 t = 0u; t + 2u < count && ok3D; ++t)
                    {
                        ok3D = push3DIdx(0u) && push3DIdx(t + 1u) && push3DIdx(t + 2u);
                    }
                    break;
                case LLRender::POINTS:
                    for (U32 k = 0u; k < count && ok3D; ++k) ok3D = push3DIdx(k);
                    break;
                case LLRender::LINES:
                    for (U32 k = 0u; k + 1u < count && ok3D; k += 2u) ok3D = push3DIdx(k) && push3DIdx(k + 1u);
                    break;
                case LLRender::LINE_STRIP:
                    for (U32 s = 0u; s + 1u < count && ok3D; ++s) ok3D = push3DIdx(s) && push3DIdx(s + 1u);
                    break;
                case LLRender::LINE_LOOP:
                    for (U32 s = 0u; s + 1u < count && ok3D; ++s) ok3D = push3DIdx(s) && push3DIdx(s + 1u);
                    if (ok3D && count >= 2u) ok3D = push3DIdx(count - 1u) && push3DIdx(0u);
                    break;
                default:
                    ok3D = false;
                    break;
                }
                if (!ok3D || localVerts3D.empty()) return;

                if (!hasNormal && geomMode == 0u)
                {
                    for (std::size_t ti = 0u; ti + 2u < localVerts3D.size(); ti += 3u)
                    {
                        auto& v0 = localVerts3D[ti + 0u];
                        auto& v1 = localVerts3D[ti + 1u];
                        auto& v2 = localVerts3D[ti + 2u];
                        const float e1x = v1.pos[0] - v0.pos[0];
                        const float e1y = v1.pos[1] - v0.pos[1];
                        const float e1z = v1.pos[2] - v0.pos[2];
                        const float e2x = v2.pos[0] - v0.pos[0];
                        const float e2y = v2.pos[1] - v0.pos[1];
                        const float e2z = v2.pos[2] - v0.pos[2];
                        float fnx = e1y * e2z - e1z * e2y;
                        float fny = e1z * e2x - e1x * e2z;
                        float fnz = e1x * e2y - e1y * e2x;
                        const float fnLen = std::sqrt(fnx * fnx + fny * fny + fnz * fnz);
                        if (fnLen > 1e-8f)
                        {
                            fnx /= fnLen;
                            fny /= fnLen;
                            fnz /= fnLen;
                        }
                        else
                        {
                            fnx = 0.0f;
                            fny = 0.0f;
                            fnz = 1.0f;
                        }
                        v0.normal[0] = v1.normal[0] = v2.normal[0] = fnx;
                        v0.normal[1] = v1.normal[1] = v2.normal[1] = fny;
                        v0.normal[2] = v1.normal[2] = v2.normal[2] = fnz;
                    }
                }

                auto& eng = uiEngine();
                std::lock_guard<std::mutex> lock(eng.mutex);
                auto& rtt = eng.rttMap[cmd.boundRtt];
                if (rtt.target == nullptr)
                {
                    rtt.target = cmd.boundRtt;
                    rtt.width = std::max<U32>(1u, cmd.boundRtt->getWidth());
                    rtt.height = std::max<U32>(1u, cmd.boundRtt->getHeight());
                }
                rtt.useDepth = true;
                rtt.promoted3DDepth = true;
                ++rtt.contentSerial;

                if (snapStudio.clearDepthOnBegin)
                {
                    bool alreadyCleared = false;
                    for (const LLRenderTarget* clearedPtr : eng.rtt3DClearedTargets)
                    {
                        if (clearedPtr == cmd.boundRtt)
                        {
                            alreadyCleared = true;
                            break;
                        }
                    }
                    if (!alreadyCleared)
                    {
                        eng.rtt3DClearedTargets.push_back(cmd.boundRtt);
                        NativeUiCommand clrCmd{};
                        clrCmd.kind = NativeUiCmdKind::RttClear;
                        clrCmd.subpass = 0u;
                        clrCmd.boundRtt = cmd.boundRtt;
                        clrCmd.clearColor = false;
                        clrCmd.clearDepth = true;
                        clrCmd.clearDepthVal = 1.0f;
                        eng.frameCommands.push_back(clrCmd);
                    }
                }

                cmd.subpass = 0u;
                cmd.isRtt3DPreview = true;
                cmd.firstExpandedVertex = 0u;
                cmd.expandedVertexCount = 0u;
                cmd.first3DVertex = static_cast<U32>(eng.frame3DVertices.size());
                cmd.rtt3DVertexCount = static_cast<U32>(localVerts3D.size());
                cmd.rtt3DPayloadIndex = static_cast<U32>(eng.frame3DPayloads.size());
                cmd.depthEnabled = true;
                if (cmd.depthFunc == kUiGlAlways)
                {
                    cmd.depthFunc = kUiGlLequal;
                }
                if (snapGltfActive)
                {
                    if (snapGltfDesc.alphaMode == 0) // OPAQUE
                    {
                        cmd.blendEnabled = false;
                        cmd.depthWrite = true;
                    }
                    else if (snapGltfDesc.alphaMode == 2) // MASK
                    {
                        cmd.blendEnabled = false;
                        cmd.depthWrite = true;
                        cmd.minimumAlpha = snapGltfDesc.alphaCutoff;
                    }
                    else // BLEND
                    {
                        cmd.blendEnabled = true;
                        cmd.depthWrite = false;
                    }
                }
                else if (!cmd.blendEnabled)
                {
                    cmd.depthWrite = true;
                }
                if (snapStudio.doubleSided || (snapGltfActive && snapGltfDesc.doubleSided))
                {
                    cmd.cullEnabled = false;
                }

                try
                {
                    eng.frame3DPayloads.push_back(payload);
                    eng.frame3DVertices.insert(
                        eng.frame3DVertices.end(),
                        localVerts3D.begin(),
                        localVerts3D.end());
                    eng.frameCommands.push_back(cmd);
                    ++eng.counters.recordedUiDraws;
                }
                catch (...)
                {
                }
                return;
            }
        }

        auto readVertexTexIndex = [&](U32 vIdx) noexcept -> U32 {
            if (!canUseIndexedTex) return 0u;
            U32 rawTexIdx = 0u;
            std::memcpy(
                &rawTexIdx,
                mappedVertexData + static_cast<std::size_t>(posOffset) + static_cast<std::size_t>(vIdx) * posStride + 12u,
                sizeof(U32));
            return (rawTexIdx < maxIndexedChannels) ? rawTexIdx : 0u;
        };

        const float gltfRotCos = applyHudGltfUvTransform ? std::cos(hudGltfTransform[2]) : 1.0f;
        const float gltfRotSin = applyHudGltfUvTransform ? std::sin(hudGltfTransform[2]) : 0.0f;

        auto readVertex = [&](U32 vIdx) noexcept -> NativeUiVertex {
            NativeUiVertex v{};
            std::memcpy(v.pos, mappedVertexData + static_cast<std::size_t>(posOffset) + static_cast<std::size_t>(vIdx) * posStride, 3u * sizeof(float));
            if (hasUv)
            {
                std::memcpy(v.uv, mappedVertexData + static_cast<std::size_t>(uvOffset) + static_cast<std::size_t>(vIdx) * uvStride, 2u * sizeof(float));
                if (applyHudGltfUvTransform)
                {
                    const float uAnim = v.uv[0] * origTex0Matrix[0] + v.uv[1] * origTex0Matrix[4] + origTex0Matrix[12];
                    const float vAnim = v.uv[0] * origTex0Matrix[1] + v.uv[1] * origTex0Matrix[5] + origTex0Matrix[13];
                    const float su = hudGltfTransform[0] * uAnim;
                    const float sv = hudGltfTransform[1] * (1.0f - vAnim);
                    const float uKhr = su * gltfRotCos + sv * gltfRotSin + hudGltfTransform[4];
                    const float vKhr = -su * gltfRotSin + sv * gltfRotCos + hudGltfTransform[5];
                    v.uv[0] = uKhr;
                    v.uv[1] = 1.0f - vKhr;
                }
            }
            if (hasColor)
            {
                std::memcpy(&v.rgba, mappedVertexData + static_cast<std::size_t>(colOffset) + static_cast<std::size_t>(vIdx) * colStride, sizeof(U32));
                if (applyHudGltfBaseColor)
                {
                    // HUD-RC5: Multiply per-vertex COLOR0 by gltfBaseColorSrgb instead of skipping baseColorFactor!
                    constexpr float kInv255 = 1.0f / 255.0f;
                    const float vr = static_cast<float>(v.rgba & 0xFFu) * kInv255;
                    const float vg = static_cast<float>((v.rgba >> 8u) & 0xFFu) * kInv255;
                    const float vbCh = static_cast<float>((v.rgba >> 16u) & 0xFFu) * kInv255;
                    const float va = static_cast<float>((v.rgba >> 24u) & 0xFFu) * kInv255;
                    v.rgba =
                        static_cast<U32>(floatToUnorm8(vr * hudGltfBaseColorSrgb[0])) |
                        (static_cast<U32>(floatToUnorm8(vg * hudGltfBaseColorSrgb[1])) << 8u) |
                        (static_cast<U32>(floatToUnorm8(vbCh * hudGltfBaseColorSrgb[2])) << 16u) |
                        (static_cast<U32>(floatToUnorm8(va * hudGltfBaseColorSrgb[3])) << 24u);
                }
            }
            else
            {
                v.rgba = fallbackRgba;
            }
            if (forceHudPbrOpaqueVertexAlpha)
            {
                v.rgba |= 0xFF000000u;
            }
            return v;
        };

        const bool canUseHudSliceCache =
            LLPipeline::sRenderingHUDs &&
            vb != nullptr &&
            indexed &&
            expandedCount >= 6u &&
            expandedCount <= 65536u &&
            cmd.boundRtt == nullptr &&
            !applyHudGltfUvTransform &&
            !applyHudGltfBaseColor &&
            !gSnapshot &&
            !LLDrawPoolAlpha::sShowDebugAlpha &&
            sHudGltfShaderHitProbeForTest == nullptr &&
            sHudMaskHighlightProbeForTest == nullptr &&
            firedodo_sky_beacon::activeBody == nullptr;
        U64 hudSliceKey = 0u;
        uint64_t hudVboSerial = 0u;
        uint32_t hudVboEpoch = 0u;
        const U32 curHudFrame = canUseHudSliceCache ? static_cast<U32>(LLFrameTimer::getFrameCount()) : 0u;
        auto hudSliceMatchesEntry = [&](const NativeD3D12UiEngine::CachedHudExpandedSlice& e) noexcept -> bool {
            return e.vb == vb &&
                e.vboSerial == hudVboSerial &&
                e.vboEpoch == hudVboEpoch &&
                e.mode == mode &&
                e.indicesOffset == indicesOffset &&
                e.count == count &&
                e.typeMask == typeMask &&
                e.indicesStride == indicesStride &&
                e.mappedVertexData == mappedVertexData &&
                e.mappedIndexData == mappedIndexData &&
                e.maxIndexedChannels == maxIndexedChannels &&
                e.fallbackRgba == fallbackRgba &&
                e.canUseIndexedTex == canUseIndexedTex &&
                e.forceHudPbrOpaqueVertexAlpha == forceHudPbrOpaqueVertexAlpha;
        };
        if (canUseHudSliceCache)
        {
            struct HudVboSerialFrameCacheEntry
            {
                const LLVertexBuffer* vb = nullptr;
                U32 frame = 0xFFFFFFFFu;
                uint64_t serial = 0u;
                uint32_t epoch = 0u;
            };
            static thread_local std::array<HudVboSerialFrameCacheEntry, 8u> sHudVboSerialCache{};
            const std::size_t hudVboIdx = static_cast<std::size_t>(
                ((reinterpret_cast<std::uintptr_t>(vb) >> 6u) ^ (reinterpret_cast<std::uintptr_t>(vb) >> 13u)) & 7u);
            auto& hudVboEntry = sHudVboSerialCache[hudVboIdx];
            if (hudVboEntry.vb == vb && hudVboEntry.frame == curHudFrame)
            {
                hudVboSerial = hudVboEntry.serial;
                hudVboEpoch = hudVboEntry.epoch;
            }
            else
            {
                firedodoQueryVertexBufferSerialAndEpoch(vb, hudVboSerial, hudVboEpoch);
                hudVboEntry.vb = vb;
                hudVboEntry.frame = curHudFrame;
                hudVboEntry.serial = hudVboSerial;
                hudVboEntry.epoch = hudVboEpoch;
            }
            hudSliceKey = static_cast<U64>(reinterpret_cast<std::uintptr_t>(vb)) * 0x9E3779B97F4A7C15ULL;
            hudSliceKey ^= (static_cast<U64>(indicesOffset) << 32u) | static_cast<U64>(count);
            hudSliceKey *= 0xBF58476D1CE4E5B9ULL;
            hudSliceKey ^= (static_cast<U64>(mode) << 48u) ^ (static_cast<U64>(typeMask) << 16u) ^ static_cast<U64>(fallbackRgba);
            hudSliceKey ^= (static_cast<U64>(maxIndexedChannels) << 8u) ^
                (canUseIndexedTex ? 1ULL : 0ULL) ^
                (forceHudPbrOpaqueVertexAlpha ? 2ULL : 0ULL);
            hudSliceKey ^= (hudSliceKey >> 31u);

            bool hudHit = false;
            U32 hitUsedUnitsMask = 0u;
            bool hitSplitIndexed = false;
            {
                auto& engProbe = uiEngine();
                std::lock_guard<std::mutex> lock(engProbe.mutex);
                auto itHud = engProbe.hudSliceCache.find(hudSliceKey);
                if (itHud != engProbe.hudSliceCache.end() && hudSliceMatchesEntry(itHud->second))
                {
                    hudHit = true;
                    hitUsedUnitsMask = itHud->second.usedUnitsMask;
                    hitSplitIndexed = itHud->second.splitIndexedUnits;
                }
            }
            if (hudHit)
            {
                std::array<NativeUiCommand, 16> hitUnitCmds{};
                if (hitSplitIndexed)
                {
                    for (U32 u = 0u; u < maxIndexedChannels; ++u)
                    {
                        if ((hitUsedUnitsMask & (1u << u)) != 0u)
                        {
                            hitUnitCmds[u] = cmd;
                            populateCmdTexUnit(hitUnitCmds[u], u, rawTex0OwnerTexture, rawTex0OwnerImageGL);
                        }
                    }
                }
                else
                {
                    const U32 singleUnit = (maxIndexedChannels == 0u && shaderDiffuseChannel > 0)
                        ? static_cast<U32>(shaderDiffuseChannel)
                        : 0u;
                    populateCmdTexUnit(cmd, singleUnit, rawTex0OwnerTexture, rawTex0OwnerImageGL);
                }

                auto& eng = uiEngine();
                std::lock_guard<std::mutex> lock(eng.mutex);
                auto itHud = eng.hudSliceCache.find(hudSliceKey);
                if (itHud != eng.hudSliceCache.end() && hudSliceMatchesEntry(itHud->second))
                {
                    auto& cached = itHud->second;
                    cached.lastUsedFrame = curHudFrame;
                    cmd.subpass = eng.currentSubpass;
                    const std::size_t startVertHit = eng.frameVertices.size();
                    try
                    {
                        eng.frameVertices.insert(
                            eng.frameVertices.end(),
                            cached.verts.begin(),
                            cached.verts.end());
                    }
                    catch (...)
                    {
                        eng.frameVertices.resize(startVertHit);
                        return;
                    }
                    U32 hitPushedCmds = 0u;
                    auto pushOrCoalesceHitCmd = [&](const NativeUiCommand& newCmd) {
                        if (!eng.frameCommands.empty())
                        {
                            auto& prev = eng.frameCommands.back();
                            if (prev.kind == NativeUiCmdKind::UiDraw &&
                                newCmd.kind == NativeUiCmdKind::UiDraw &&
                                !prev.isRtt3DPreview &&
                                !newCmd.isRtt3DPreview &&
                                prev.subpass == newCmd.subpass &&
                                prev.boundRtt == newCmd.boundRtt &&
                                prev.geomMode == newCmd.geomMode &&
                                prev.firstExpandedVertex + prev.expandedVertexCount == newCmd.firstExpandedVertex &&
                                prev.shaderKind == newCmd.shaderKind &&
                                prev.forceOpaqueAlpha == newCmd.forceOpaqueAlpha &&
                                prev.hudPsFlags == newCmd.hudPsFlags &&
                                prev.minimumAlpha == newCmd.minimumAlpha &&
                                prev.blendEnabled == newCmd.blendEnabled &&
                                (!prev.blendEnabled ||
                                 (prev.blendColorSrc == newCmd.blendColorSrc &&
                                  prev.blendColorDst == newCmd.blendColorDst &&
                                  prev.blendAlphaSrc == newCmd.blendAlphaSrc &&
                                  prev.blendAlphaDst == newCmd.blendAlphaDst)) &&
                                prev.colorWriteMask == newCmd.colorWriteMask &&
                                prev.cullEnabled == newCmd.cullEnabled &&
                                (!prev.cullEnabled || prev.cullFaceMode == newCmd.cullFaceMode) &&
                                prev.wireframe == newCmd.wireframe &&
                                prev.depthEnabled == newCmd.depthEnabled &&
                                (!prev.depthEnabled ||
                                 (prev.depthWrite == newCmd.depthWrite && prev.depthFunc == newCmd.depthFunc)) &&
                                prev.hasCustomViewport == newCmd.hasCustomViewport &&
                                (!prev.hasCustomViewport ||
                                 std::memcmp(prev.viewportBox, newCmd.viewportBox, sizeof(prev.viewportBox)) == 0) &&
                                prev.scissorEnabled == newCmd.scissorEnabled &&
                                (!prev.scissorEnabled ||
                                 std::memcmp(prev.scissorBox, newCmd.scissorBox, sizeof(prev.scissorBox)) == 0) &&
                                prev.tex0Pending == newCmd.tex0Pending &&
                                prev.tex0BindDepth == newCmd.tex0BindDepth &&
                                prev.tex0ExplicitAddress == newCmd.tex0ExplicitAddress &&
                                prev.tex0ExplicitFilter == newCmd.tex0ExplicitFilter &&
                                prev.tex0AddressMode == newCmd.tex0AddressMode &&
                                prev.tex0FilterOption == newCmd.tex0FilterOption &&
                                prev.tex0Name == newCmd.tex0Name &&
                                prev.tex0WorldKey == newCmd.tex0WorldKey &&
                                prev.tex0IsUiLayout == newCmd.tex0IsUiLayout &&
                                prev.tex0HadOwner == newCmd.tex0HadOwner &&
                                prev.tex0OwnerRenderTarget == newCmd.tex0OwnerRenderTarget &&
                                std::memcmp(prev.mvp, newCmd.mvp, sizeof(prev.mvp)) == 0 &&
                                std::memcmp(prev.mv, newCmd.mv, sizeof(prev.mv)) == 0 &&
                                std::memcmp(prev.tex0, newCmd.tex0, sizeof(prev.tex0)) == 0 &&
                                std::memcmp(prev.diffuseColor, newCmd.diffuseColor, sizeof(prev.diffuseColor)) == 0 &&
                                std::memcmp(prev.clipPlane, newCmd.clipPlane, sizeof(prev.clipPlane)) == 0)
                            {
                                prev.expandedVertexCount += newCmd.expandedVertexCount;
                                return;
                            }
                        }
                        eng.frameCommands.push_back(newCmd);
                        ++hitPushedCmds;
                    };
                    if (hitSplitIndexed)
                    {
                        std::size_t runVertCursor = startVertHit;
                        for (const auto& run : cached.runs)
                        {
                            if (run.unit < maxIndexedChannels && run.vertCount > 0u)
                            {
                                NativeUiCommand subCmd = hitUnitCmds[run.unit];
                                subCmd.subpass = eng.currentSubpass;
                                subCmd.firstExpandedVertex = static_cast<U32>(runVertCursor);
                                subCmd.expandedVertexCount = run.vertCount;
                                pushOrCoalesceHitCmd(subCmd);
                            }
                            runVertCursor += run.vertCount;
                        }
                        eng.counters.recordedUiDraws += hitPushedCmds;
                    }
                    else
                    {
                        cmd.firstExpandedVertex = static_cast<U32>(startVertHit);
                        cmd.expandedVertexCount = static_cast<U32>(cached.verts.size());
                        if (cmd.expandedVertexCount > 0u)
                        {
                            pushOrCoalesceHitCmd(cmd);
                            eng.counters.recordedUiDraws += hitPushedCmds;
                        }
                    }
                    return;
                }
            }
        }

        U32 usedUnitsMask = 0u;
        if (canUseIndexedTex)
        {
            for (U32 k = 0u; k < count; ++k)
            {
                U32 vIdx = 0u;
                if (!resolveLogicalVertex(k, vIdx))
                {
                    return;
                }
                usedUnitsMask |= (1u << readVertexTexIndex(vIdx));
            }
        }

        const bool splitIndexedUnits = canUseIndexedTex && ((usedUnitsMask & ~1u) != 0u);
        std::array<NativeUiCommand, 16> unitCmds{};
        if (splitIndexedUnits)
        {
            for (U32 u = 0u; u < maxIndexedChannels; ++u)
            {
                if ((usedUnitsMask & (1u << u)) != 0u)
                {
                    unitCmds[u] = cmd;
                    populateCmdTexUnit(unitCmds[u], u, rawTex0OwnerTexture, rawTex0OwnerImageGL);
                }
            }
        }
        else
        {
            const U32 singleUnit = (maxIndexedChannels == 0u && shaderDiffuseChannel > 0)
                ? static_cast<U32>(shaderDiffuseChannel)
                : 0u;
            populateCmdTexUnit(cmd, singleUnit, rawTex0OwnerTexture, rawTex0OwnerImageGL);
        }

        auto& eng = uiEngine();
        std::lock_guard<std::mutex> lock(eng.mutex);
        cmd.subpass = eng.currentSubpass;
        if (cmd.boundRtt)
        {
            auto& rtt = eng.rttMap[cmd.boundRtt];
            if (rtt.target == nullptr)
            {
                rtt.target = cmd.boundRtt;
                rtt.width = std::max<U32>(1u, cmd.boundRtt->getWidth());
                rtt.height = std::max<U32>(1u, cmd.boundRtt->getHeight());
                rtt.useDepth = (cmd.boundRtt->getDepth() != 0u);
            }
            ++rtt.contentSerial;
        }

        const std::size_t startVert = eng.frameVertices.size();
        const std::size_t startCmd = eng.frameCommands.size();
        eng.frameVertices.reserve(startVert + expandedCount);

        std::size_t currentRunStartVert = startVert;
        U32 currentRunUnit = 0xFFFFFFFFu;
        U32 pushedCommands = 0u;

        auto pushOrCoalesceUiDrawCmd = [&](const NativeUiCommand& newCmd) {
            if (!eng.frameCommands.empty())
            {
                auto& prev = eng.frameCommands.back();
                if (prev.kind == NativeUiCmdKind::UiDraw &&
                    newCmd.kind == NativeUiCmdKind::UiDraw &&
                    !prev.isRtt3DPreview &&
                    !newCmd.isRtt3DPreview &&
                    prev.subpass == newCmd.subpass &&
                    prev.boundRtt == newCmd.boundRtt &&
                    prev.geomMode == newCmd.geomMode &&
                    prev.firstExpandedVertex + prev.expandedVertexCount == newCmd.firstExpandedVertex &&
                    prev.shaderKind == newCmd.shaderKind &&
                    prev.forceOpaqueAlpha == newCmd.forceOpaqueAlpha &&
                    prev.hudPsFlags == newCmd.hudPsFlags &&
                    prev.minimumAlpha == newCmd.minimumAlpha &&
                    prev.blendEnabled == newCmd.blendEnabled &&
                    (!prev.blendEnabled ||
                     (prev.blendColorSrc == newCmd.blendColorSrc &&
                      prev.blendColorDst == newCmd.blendColorDst &&
                      prev.blendAlphaSrc == newCmd.blendAlphaSrc &&
                      prev.blendAlphaDst == newCmd.blendAlphaDst)) &&
                    prev.colorWriteMask == newCmd.colorWriteMask &&
                    prev.cullEnabled == newCmd.cullEnabled &&
                    (!prev.cullEnabled || prev.cullFaceMode == newCmd.cullFaceMode) &&
                    prev.wireframe == newCmd.wireframe &&
                    prev.depthEnabled == newCmd.depthEnabled &&
                    (!prev.depthEnabled ||
                     (prev.depthWrite == newCmd.depthWrite && prev.depthFunc == newCmd.depthFunc)) &&
                    prev.hasCustomViewport == newCmd.hasCustomViewport &&
                    (!prev.hasCustomViewport ||
                     std::memcmp(prev.viewportBox, newCmd.viewportBox, sizeof(prev.viewportBox)) == 0) &&
                    prev.scissorEnabled == newCmd.scissorEnabled &&
                    (!prev.scissorEnabled ||
                     std::memcmp(prev.scissorBox, newCmd.scissorBox, sizeof(prev.scissorBox)) == 0) &&
                    prev.tex0Pending == newCmd.tex0Pending &&
                    prev.tex0BindDepth == newCmd.tex0BindDepth &&
                    prev.tex0ExplicitAddress == newCmd.tex0ExplicitAddress &&
                    prev.tex0ExplicitFilter == newCmd.tex0ExplicitFilter &&
                    prev.tex0AddressMode == newCmd.tex0AddressMode &&
                    prev.tex0FilterOption == newCmd.tex0FilterOption &&
                    prev.tex0Name == newCmd.tex0Name &&
                    prev.tex0WorldKey == newCmd.tex0WorldKey &&
                    prev.tex0IsUiLayout == newCmd.tex0IsUiLayout &&
                    prev.tex0HadOwner == newCmd.tex0HadOwner &&
                    prev.tex0OwnerRenderTarget == newCmd.tex0OwnerRenderTarget &&
                    std::memcmp(prev.mvp, newCmd.mvp, sizeof(prev.mvp)) == 0 &&
                    std::memcmp(prev.mv, newCmd.mv, sizeof(prev.mv)) == 0 &&
                    std::memcmp(prev.tex0, newCmd.tex0, sizeof(prev.tex0)) == 0 &&
                    std::memcmp(prev.diffuseColor, newCmd.diffuseColor, sizeof(prev.diffuseColor)) == 0 &&
                    std::memcmp(prev.clipPlane, newCmd.clipPlane, sizeof(prev.clipPlane)) == 0)
                {
                    prev.expandedVertexCount += newCmd.expandedVertexCount;
                    return;
                }
            }
            eng.frameCommands.push_back(newCmd);
            ++pushedCommands;
        };

        std::vector<NativeD3D12UiEngine::CachedHudSliceRun> recordedHudRuns;
        auto flushCurrentRun = [&]() noexcept {
            if (!splitIndexedUnits || currentRunUnit >= maxIndexedChannels) return;
            const U32 runCount = static_cast<U32>(eng.frameVertices.size() - currentRunStartVert);
            if (runCount > 0u)
            {
                if (canUseHudSliceCache)
                {
                    try
                    {
                        recordedHudRuns.push_back({currentRunUnit, runCount});
                    }
                    catch (...)
                    {
                    }
                }
                NativeUiCommand subCmd = unitCmds[currentRunUnit];
                subCmd.subpass = eng.currentSubpass;
                subCmd.firstExpandedVertex = static_cast<U32>(currentRunStartVert);
                subCmd.expandedVertexCount = runCount;
                pushOrCoalesceUiDrawCmd(subCmd);
                currentRunStartVert = eng.frameVertices.size();
            }
        };

        auto beginPrimForLogicalVertex = [&](U32 kProvoking) noexcept -> bool {
            if (!splitIndexedUnits) return true;
            U32 vIdx = 0u;
            if (!resolveLogicalVertex(kProvoking, vIdx)) return false;
            const U32 unit = readVertexTexIndex(vIdx);
            if (currentRunUnit == 0xFFFFFFFFu)
            {
                currentRunUnit = unit;
                currentRunStartVert = eng.frameVertices.size();
            }
            else if (unit != currentRunUnit)
            {
                flushCurrentRun();
                currentRunUnit = unit;
            }
            return true;
        };

        auto pushIdx = [&](U32 k) noexcept -> bool {
            U32 vIdx = 0u;
            if (!resolveLogicalVertex(k, vIdx)) return false;
            eng.frameVertices.push_back(readVertex(vIdx));
            return true;
        };

        bool ok = true;
        switch (mode)
        {
        case LLRender::TRIANGLES:
            for (U32 k = 0u; k + 2u < count && ok; k += 3u)
            {
                ok = beginPrimForLogicalVertex(k) && pushIdx(k) && pushIdx(k + 1u) && pushIdx(k + 2u);
            }
            break;
        case LLRender::TRIANGLE_STRIP:
            for (U32 t = 0u; t + 2u < count && ok; ++t)
            {
                if ((t & 1u) == 0u) ok = beginPrimForLogicalVertex(t) && pushIdx(t) && pushIdx(t + 1u) && pushIdx(t + 2u);
                else ok = beginPrimForLogicalVertex(t + 1u) && pushIdx(t + 1u) && pushIdx(t) && pushIdx(t + 2u);
            }
            break;
        case LLRender::TRIANGLE_FAN:
            for (U32 t = 0u; t + 2u < count && ok; ++t)
            {
                ok = beginPrimForLogicalVertex(t + 1u) && pushIdx(0u) && pushIdx(t + 1u) && pushIdx(t + 2u);
            }
            break;
        case LLRender::POINTS:
            for (U32 k = 0u; k < count && ok; ++k) ok = beginPrimForLogicalVertex(k) && pushIdx(k);
            break;
        case LLRender::LINES:
            for (U32 k = 0u; k + 1u < count && ok; k += 2u) ok = beginPrimForLogicalVertex(k) && pushIdx(k) && pushIdx(k + 1u);
            break;
        case LLRender::LINE_STRIP:
            for (U32 s = 0u; s + 1u < count && ok; ++s) ok = beginPrimForLogicalVertex(s) && pushIdx(s) && pushIdx(s + 1u);
            break;
        case LLRender::LINE_LOOP:
            for (U32 s = 0u; s + 1u < count && ok; ++s) ok = beginPrimForLogicalVertex(s) && pushIdx(s) && pushIdx(s + 1u);
            if (ok && count >= 2u) ok = beginPrimForLogicalVertex(count - 1u) && pushIdx(count - 1u) && pushIdx(0u);
            break;
        default:
            ok = false;
            break;
        }

        if (!ok)
        {
            eng.frameVertices.resize(startVert);
            eng.frameCommands.resize(startCmd);
            return;
        }

        if (splitIndexedUnits)
        {
            flushCurrentRun();
            eng.counters.recordedUiDraws += pushedCommands;
        }
        else
        {
            cmd.firstExpandedVertex = static_cast<U32>(startVert);
            cmd.expandedVertexCount = static_cast<U32>(eng.frameVertices.size() - startVert);
            if (cmd.expandedVertexCount > 0u)
            {
                pushOrCoalesceUiDrawCmd(cmd);
                eng.counters.recordedUiDraws += pushedCommands;
                if (auto* proof = mode == LLRender::LINES ? firedodo_sky_beacon::activeBody : nullptr)
                {
                    ++proof->nativeDraws;
                    proof->nativeVertices += cmd.expandedVertexCount;
                    proof->nativeSubpass = cmd.subpass;
                    proof->nativeTextureName = cmd.tex0Name;
                    proof->nativeBoundRtt = cmd.boundRtt != nullptr;
                    proof->nativeHasViewport = cmd.hasCustomViewport;
                    std::copy_n(cmd.mvp, proof->nativeMvp.size(), proof->nativeMvp.begin());
                    std::copy_n(cmd.viewportBox, proof->nativeViewport.size(), proof->nativeViewport.begin());
                    const auto observedVertices = std::min<std::size_t>(cmd.expandedVertexCount, proof->nativePositions.size());
                    for (std::size_t i = 0; i < observedVertices; ++i)
                    {
                        const auto& vertex = eng.frameVertices[startVert + i];
                        std::copy_n(vertex.pos, proof->nativePositions[i].size(), proof->nativePositions[i].begin());
                        proof->nativeRgba[i] = vertex.rgba;
                    }
                }
                if (const auto probe = sHudMaskHighlightProbeForTest; probe && indexed && isBlueHighlightDraw(cmd))
                {
                    // A blue Highlight draw can also be a legacy material mask. Identify the actual HUD PBR range.
                    F32 transform[8], color[4], cutoff;
                    S32 alphaMode;
                    if (firedodoLookupNativeUiHudGltfDraw(vb, indicesOffset, count, transform, color, alphaMode, cutoff)
                        && alphaMode == LLGLTFMaterial::ALPHA_MODE_MASK)
                    {
                        probe(false, cmd.tex0Name, cmd.firstExpandedVertex, cmd.expandedVertexCount);
                    }
                }
            }
        }
        if (canUseHudSliceCache)
        {
            if (((curHudFrame & 63u) == 0u) && eng.hudSliceCacheLastSweepFrame != curHudFrame && !eng.hudSliceCache.empty())
            {
                eng.hudSliceCacheLastSweepFrame = curHudFrame;
                for (auto itSw = eng.hudSliceCache.begin(); itSw != eng.hudSliceCache.end();)
                {
                    if (curHudFrame >= itSw->second.lastUsedFrame &&
                        (curHudFrame - itSw->second.lastUsedFrame) > 120u)
                    {
                        eng.hudSliceCacheTotalVerts = (eng.hudSliceCacheTotalVerts >= itSw->second.verts.size())
                            ? (eng.hudSliceCacheTotalVerts - itSw->second.verts.size())
                            : 0u;
                        itSw = eng.hudSliceCache.erase(itSw);
                    }
                    else
                    {
                        ++itSw;
                    }
                }
            }
            const std::size_t newVertCount = eng.frameVertices.size() - startVert;
            if (newVertCount > 0u &&
                eng.hudSliceCache.size() < 512u &&
                eng.hudSliceCacheTotalVerts + newVertCount <= 262144u)
            {
                try
                {
                    auto itOld = eng.hudSliceCache.find(hudSliceKey);
                    if (itOld != eng.hudSliceCache.end())
                    {
                        eng.hudSliceCacheTotalVerts = (eng.hudSliceCacheTotalVerts >= itOld->second.verts.size())
                            ? (eng.hudSliceCacheTotalVerts - itOld->second.verts.size())
                            : 0u;
                    }
                    NativeD3D12UiEngine::CachedHudExpandedSlice entry{};
                    entry.vb = vb;
                    entry.vboSerial = hudVboSerial;
                    entry.vboEpoch = hudVboEpoch;
                    entry.mode = mode;
                    entry.indicesOffset = indicesOffset;
                    entry.count = count;
                    entry.typeMask = typeMask;
                    entry.indicesStride = indicesStride;
                    entry.mappedVertexData = mappedVertexData;
                    entry.mappedIndexData = mappedIndexData;
                    entry.maxIndexedChannels = maxIndexedChannels;
                    entry.fallbackRgba = fallbackRgba;
                    entry.canUseIndexedTex = canUseIndexedTex;
                    entry.forceHudPbrOpaqueVertexAlpha = forceHudPbrOpaqueVertexAlpha;
                    entry.usedUnitsMask = usedUnitsMask;
                    entry.splitIndexedUnits = splitIndexedUnits;
                    entry.lastUsedFrame = curHudFrame;
                    entry.verts.assign(
                        eng.frameVertices.begin() + static_cast<std::ptrdiff_t>(startVert),
                        eng.frameVertices.end());
                    if (splitIndexedUnits)
                    {
                        entry.runs = std::move(recordedHudRuns);
                    }
                    eng.hudSliceCacheTotalVerts += entry.verts.size();
                    eng.hudSliceCache[hudSliceKey] = std::move(entry);
                }
                catch (...)
                {
                }
            }
        }
    }

    static bool ensureNativeUiShadersAndRootSigLocked(NativeD3D12UiEngine& eng, ID3D12Device* device) noexcept
    {
        if (!device) return false;
        if (eng.boundDevice != device)
        {
            // Device changed: clear old PSOs/rootSig/resources
            for (auto& kv : eng.psoCache)
            {
                if (kv.second) kv.second->Release();
            }
            eng.psoCache.clear();
            for (auto& kv : eng.pso3DCache)
            {
                if (kv.second) kv.second->Release();
            }
            eng.pso3DCache.clear();
            if (eng.rootSig)
            {
                eng.rootSig->Release();
                eng.rootSig = nullptr;
            }
            if (eng.rootSig3D)
            {
                eng.rootSig3D->Release();
                eng.rootSig3D = nullptr;
            }
            if (eng.uiCachedLayerTex)
            {
                eng.uiCachedLayerTex->Release();
                eng.uiCachedLayerTex = nullptr;
            }
            if (eng.uiCachedLayerRtvHeap)
            {
                eng.uiCachedLayerRtvHeap->Release();
                eng.uiCachedLayerRtvHeap = nullptr;
            }
            eng.uiCachedLayerAllocBytes = 0u;
            eng.uiCachedLayerWidth = 0u;
            eng.uiCachedLayerHeight = 0u;
            eng.uiCachedLayerState = D3D12_RESOURCE_STATE_COMMON;
            eng.uiCachedLayerValid = false;
            eng.cachedSubpass1Digest = 0u;
            eng.uiSubpass1SealedFullEpoch = 0u;
            eng.uiSubpass1CommittedFullEpoch = 0u;
            eng.activeReplaySubpass1FullEpoch = 0u;
            eng.pendingReplaySubpass1FullEpoch = 0u;
            eng.lastCommittedSubpass1Demotions = 0u;
            eng.lastCommittedDemotedCmdIndices.clear();
            eng.boundDevice = device;
        }
        if (eng.rootSig && eng.vsBlob && eng.vsCompositeBlob && eng.psBlob) return true;

        static const char* kNativeUiHlsl = R"(
cbuffer UiDrawCb : register(b0)
{
    float4 mvp[4];
    float4 mv[4];
    float4 tex0[4];
    float4 diffuseColor;
    float4 clipPlane;
    float  minimumAlpha;
    uint   shaderKind;
    uint   samplerIndex;
    uint   untextured;
    uint   offscreenFlipY;
    uint   reverseZ;
    uint2  pad0;
};

Texture2D<float4> gUiTex : register(t0);
SamplerState gSamp0 : register(s0);
SamplerState gSamp1 : register(s1);
SamplerState gSamp2 : register(s2);
SamplerState gSamp3 : register(s3);
SamplerState gSamp4 : register(s4);
SamplerState gSamp5 : register(s5);

struct VsIn
{
    float3 pos  : POSITION;
    float2 uv   : TEXCOORD0;
    float4 col  : COLOR0;
};

struct PsIn
{
    float4 pos    : SV_POSITION;
    float2 uv     : TEXCOORD0;
    float4 col    : COLOR0;
    float4 eyePos : TEXCOORD1;
};

PsIn vs_main(VsIn vin)
{
    PsIn o;
    float4 clipPos = vin.pos.x * mvp[0] + vin.pos.y * mvp[1] + vin.pos.z * mvp[2] + mvp[3];
    if (offscreenFlipY != 0u)
    {
        clipPos.y = -clipPos.y;
    }
    if (reverseZ != 0u)
    {
        clipPos.z = 0.5f * (clipPos.w - clipPos.z);
    }
    else
    {
        clipPos.z = 0.5f * (clipPos.z + clipPos.w);
    }
    o.pos = clipPos;
    o.eyePos = vin.pos.x * mv[0] + vin.pos.y * mv[1] + vin.pos.z * mv[2] + mv[3];
    float4 tc = vin.uv.x * tex0[0] + vin.uv.y * tex0[1] + tex0[3];
    o.uv = tc.xy;
    o.col = vin.col;
    return o;
}

PsIn vs_composite(uint vid : SV_VertexID)
{
    PsIn o;
    float2 uv = float2((vid << 1u) & 2u, vid & 2u);
    o.pos = float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, 0.0f, 1.0f);
    o.uv = uv;
    o.col = float4(1.0f, 1.0f, 1.0f, 1.0f);
    o.eyePos = float4(0.0f, 0.0f, 0.0f, 1.0f);
    return o;
}

float4 sampleUiTex(float2 uv)
{
    if (untextured != 0u)
    {
        return float4(1.0f, 1.0f, 1.0f, 1.0f);
    }
    [branch]
    switch (samplerIndex)
    {
    case 0u: return gUiTex.Sample(gSamp0, uv);
    case 1u: return gUiTex.Sample(gSamp1, uv);
    case 2u: return gUiTex.Sample(gSamp2, uv);
    case 3u: return gUiTex.Sample(gSamp3, uv);
    case 4u: return gUiTex.Sample(gSamp4, uv);
    default: return gUiTex.Sample(gSamp5, uv);
    }
}

float4 ps_main(PsIn pin) : SV_TARGET
{
    if (shaderKind == 6u)
    {
        return gUiTex.Load(int3(pin.pos.xy, 0));
    }
    float4 outCol;
    if (shaderKind == 5u)
    {
        outCol = max(diffuseColor, 0.0f);
    }
    else if (shaderKind == 4u)
    {
        if (dot(pin.eyePos, clipPlane) < 0.0f)
        {
            discard;
        }
        float4 tClip = sampleUiTex(pin.uv);
        outCol = max(diffuseColor * tClip, 0.0f);
    }
    else
    {
        float4 t = sampleUiTex(pin.uv);
        if (shaderKind == 1u)
        {
            outCol = float4(diffuseColor.rgb, t.a * diffuseColor.a);
        }
        else if (shaderKind == 3u)
        {
            outCol = max(diffuseColor * t, 0.0f);
        }
        else
        {
            if ((pad0.y & 1u) != 0u)
            {
                if (t.a < minimumAlpha)
                {
                    discard;
                }
                outCol = float4(pin.col.rgb * t.rgb, 1.0f);
            }
            else if ((pad0.y & 2u) != 0u)
            {
                outCol = float4(pin.col.rgb * t.rgb, 1.0f);
            }
            else
            {
                outCol = pin.col * t;
                if (shaderKind == 2u)
                {
                    if (outCol.a < minimumAlpha)
                    {
                        discard;
                    }
                }
            }
        }
    }
    if (pad0.x != 0u)
    {
        outCol.a = 1.0f;
    }
    return outCol;
}
)";

        if (!eng.vsBlob || !eng.vsCompositeBlob || !eng.psBlob)
        {
            HMODULE compilerMod = GetModuleHandleW(L"d3dcompiler_47.dll");
            if (!compilerMod) compilerMod = LoadLibraryW(L"d3dcompiler_47.dll");
            if (!compilerMod) return false;
            auto pfnCompile = reinterpret_cast<PFN_D3DCompile>(GetProcAddress(compilerMod, "D3DCompile"));
            if (!pfnCompile) return false;

            Microsoft::WRL::ComPtr<ID3DBlob> errBlob;
            if (!eng.vsBlob)
            {
                const HRESULT hr = pfnCompile(
                    kNativeUiHlsl,
                    std::strlen(kNativeUiHlsl),
                    "NativeUiVs",
                    nullptr,
                    nullptr,
                    "vs_main",
                    "vs_5_0",
                    D3DCOMPILE_OPTIMIZATION_LEVEL3,
                    0u,
                    eng.vsBlob.GetAddressOf(),
                    errBlob.GetAddressOf());
                if (FAILED(hr) || !eng.vsBlob) return false;
            }
            errBlob.Reset();
            if (!eng.vsCompositeBlob)
            {
                const HRESULT hr = pfnCompile(
                    kNativeUiHlsl,
                    std::strlen(kNativeUiHlsl),
                    "NativeUiCompositeVs",
                    nullptr,
                    nullptr,
                    "vs_composite",
                    "vs_5_0",
                    D3DCOMPILE_OPTIMIZATION_LEVEL3,
                    0u,
                    eng.vsCompositeBlob.GetAddressOf(),
                    errBlob.GetAddressOf());
                if (FAILED(hr) || !eng.vsCompositeBlob) return false;
            }
            errBlob.Reset();
            if (!eng.psBlob)
            {
                const HRESULT hr = pfnCompile(
                    kNativeUiHlsl,
                    std::strlen(kNativeUiHlsl),
                    "NativeUiPs",
                    nullptr,
                    nullptr,
                    "ps_main",
                    "ps_5_0",
                    D3DCOMPILE_OPTIMIZATION_LEVEL3,
                    0u,
                    eng.psBlob.GetAddressOf(),
                    errBlob.GetAddressOf());
                if (FAILED(hr) || !eng.psBlob) return false;
            }
        }

        if (!eng.rootSig)
        {
            D3D12_DESCRIPTOR_RANGE srvRange{};
            srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRange.NumDescriptors = 1u;
            srvRange.BaseShaderRegister = 0u;
            srvRange.RegisterSpace = 0u;
            srvRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

            D3D12_ROOT_PARAMETER params[2]{};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            params[0].Descriptor.ShaderRegister = 0u;
            params[0].Descriptor.RegisterSpace = 0u;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[1].DescriptorTable.NumDescriptorRanges = 1u;
            params[1].DescriptorTable.pDescriptorRanges = &srvRange;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            D3D12_STATIC_SAMPLER_DESC samplers[6]{};
            const D3D12_TEXTURE_ADDRESS_MODE addrModes[3] = {
                D3D12_TEXTURE_ADDRESS_MODE_WRAP,
                D3D12_TEXTURE_ADDRESS_MODE_MIRROR,
                D3D12_TEXTURE_ADDRESS_MODE_CLAMP};
            for (U32 si = 0u; si < 6u; ++si)
            {
                const bool linear = (si >= 3u);
                const D3D12_TEXTURE_ADDRESS_MODE am = addrModes[si % 3u];
                samplers[si].Filter = linear ? D3D12_FILTER_MIN_MAG_MIP_LINEAR : D3D12_FILTER_MIN_MAG_MIP_POINT;
                samplers[si].AddressU = am;
                samplers[si].AddressV = am;
                samplers[si].AddressW = am;
                samplers[si].MipLODBias = 0.0f;
                samplers[si].MaxAnisotropy = 1u;
                samplers[si].ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
                samplers[si].BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
                samplers[si].MinLOD = 0.0f;
                samplers[si].MaxLOD = D3D12_FLOAT32_MAX;
                samplers[si].ShaderRegister = si;
                samplers[si].RegisterSpace = 0u;
                samplers[si].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
            }

            D3D12_ROOT_SIGNATURE_DESC rsDesc{};
            rsDesc.NumParameters = 2u;
            rsDesc.pParameters = params;
            rsDesc.NumStaticSamplers = 6u;
            rsDesc.pStaticSamplers = samplers;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

            if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    device, rsDesc, L"Firedodo_Ui2DRootSig", eng.rootSig))
            {
                return false;
            }
        }
        return true;
    }

    static D3D12_BLEND mapUiBlendFactorColor(U8 bf) noexcept
    {
        switch (bf)
        {
        case LLRender::BF_ONE:                    return D3D12_BLEND_ONE;
        case LLRender::BF_ZERO:                   return D3D12_BLEND_ZERO;
        case LLRender::BF_DEST_COLOR:             return D3D12_BLEND_DEST_COLOR;
        case LLRender::BF_SOURCE_COLOR:           return D3D12_BLEND_SRC_COLOR;
        case LLRender::BF_ONE_MINUS_DEST_COLOR:   return D3D12_BLEND_INV_DEST_COLOR;
        case LLRender::BF_ONE_MINUS_SOURCE_COLOR: return D3D12_BLEND_INV_SRC_COLOR;
        case LLRender::BF_DEST_ALPHA:             return D3D12_BLEND_DEST_ALPHA;
        case LLRender::BF_SOURCE_ALPHA:           return D3D12_BLEND_SRC_ALPHA;
        case LLRender::BF_ONE_MINUS_DEST_ALPHA:   return D3D12_BLEND_INV_DEST_ALPHA;
        case LLRender::BF_ONE_MINUS_SOURCE_ALPHA: return D3D12_BLEND_INV_SRC_ALPHA;
        default:                                  return D3D12_BLEND_SRC_ALPHA;
        }
    }

    static D3D12_BLEND mapUiBlendFactorAlpha(U8 bf) noexcept
    {
        switch (bf)
        {
        case LLRender::BF_ONE:                    return D3D12_BLEND_ONE;
        case LLRender::BF_ZERO:                   return D3D12_BLEND_ZERO;
        case LLRender::BF_DEST_COLOR:
        case LLRender::BF_DEST_ALPHA:             return D3D12_BLEND_DEST_ALPHA;
        case LLRender::BF_SOURCE_COLOR:
        case LLRender::BF_SOURCE_ALPHA:           return D3D12_BLEND_SRC_ALPHA;
        case LLRender::BF_ONE_MINUS_DEST_COLOR:
        case LLRender::BF_ONE_MINUS_DEST_ALPHA:   return D3D12_BLEND_INV_DEST_ALPHA;
        case LLRender::BF_ONE_MINUS_SOURCE_COLOR:
        case LLRender::BF_ONE_MINUS_SOURCE_ALPHA: return D3D12_BLEND_INV_SRC_ALPHA;
        default:                                  return D3D12_BLEND_INV_SRC_ALPHA;
        }
    }

    static D3D12_COMPARISON_FUNC mapUiDepthFunc(U32 glDepthFunc, bool reverseZ) noexcept
    {
        switch (glDepthFunc)
        {
        case kUiGlNever:    return D3D12_COMPARISON_FUNC_NEVER;
        case kUiGlLess:     return reverseZ ? D3D12_COMPARISON_FUNC_GREATER : D3D12_COMPARISON_FUNC_LESS;
        case kUiGlEqual:    return D3D12_COMPARISON_FUNC_EQUAL;
        case kUiGlLequal:   return reverseZ ? D3D12_COMPARISON_FUNC_GREATER_EQUAL : D3D12_COMPARISON_FUNC_LESS_EQUAL;
        case kUiGlGreater:  return reverseZ ? D3D12_COMPARISON_FUNC_LESS : D3D12_COMPARISON_FUNC_GREATER;
        case kUiGlNotequal: return D3D12_COMPARISON_FUNC_NOT_EQUAL;
        case kUiGlGequal:   return reverseZ ? D3D12_COMPARISON_FUNC_LESS_EQUAL : D3D12_COMPARISON_FUNC_GREATER_EQUAL;
        case kUiGlAlways:
        default:            return D3D12_COMPARISON_FUNC_ALWAYS;
        }
    }

    static ID3D12PipelineState* acquireNativeUiPsoLocked(
        NativeD3D12UiEngine& eng,
        ID3D12Device* device,
        DXGI_FORMAT rtvFormat,
        bool hasDsv,
        U8 geomMode,
        bool blendEnabled,
        U8 blendColorSrc,
        U8 blendColorDst,
        U8 blendAlphaSrc,
        U8 blendAlphaDst,
        U8 colorWriteMask,
        bool cullEnabled,
        U32 cullFaceMode,
        bool wireframe,
        bool frontCCW,
        bool depthEnabled,
        bool depthWrite,
        D3D12_COMPARISON_FUNC depthFunc,
        bool premultCoverageTarget = false,
        bool fullscreenCompositeNoIa = false) noexcept
    {
        const D3D12_BLEND rawSrcCol = mapUiBlendFactorColor(blendColorSrc);
        const D3D12_BLEND rawDstCol = mapUiBlendFactorColor(blendColorDst);
        const D3D12_BLEND rawSrcAlp = mapUiBlendFactorAlpha(blendAlphaSrc);
        const D3D12_BLEND rawDstAlp = mapUiBlendFactorAlpha(blendAlphaDst);
        bool effBlendEnable = blendEnabled;
        D3D12_BLEND srcCol = rawSrcCol;
        D3D12_BLEND dstCol = rawDstCol;
        D3D12_BLEND srcAlp = rawSrcAlp;
        D3D12_BLEND dstAlp = rawDstAlp;
        if (premultCoverageTarget)
        {
            if (!blendEnabled || (rawSrcCol == D3D12_BLEND_ONE && rawDstCol == D3D12_BLEND_ZERO))
            {
                effBlendEnable = false;
            }
            else if (rawSrcCol == D3D12_BLEND_SRC_ALPHA && rawDstCol == D3D12_BLEND_INV_SRC_ALPHA)
            {
                srcCol = D3D12_BLEND_SRC_ALPHA;
                dstCol = D3D12_BLEND_INV_SRC_ALPHA;
                srcAlp = D3D12_BLEND_ONE;
                dstAlp = D3D12_BLEND_INV_SRC_ALPHA;
            }
            else if (rawSrcCol == D3D12_BLEND_ONE && rawDstCol == D3D12_BLEND_INV_SRC_ALPHA)
            {
                srcCol = D3D12_BLEND_ONE;
                dstCol = D3D12_BLEND_INV_SRC_ALPHA;
                srcAlp = D3D12_BLEND_ONE;
                dstAlp = D3D12_BLEND_INV_SRC_ALPHA;
            }
            else if (rawDstCol == D3D12_BLEND_ONE)
            {
                srcCol = rawSrcCol;
                dstCol = D3D12_BLEND_ONE;
                srcAlp = D3D12_BLEND_ZERO;
                dstAlp = D3D12_BLEND_ONE;
            }
        }
        const D3D12_CULL_MODE cullMode = (!cullEnabled)
            ? D3D12_CULL_MODE_NONE
            : ((cullFaceMode == kUiGlFront) ? D3D12_CULL_MODE_FRONT : D3D12_CULL_MODE_BACK);
        const bool effDepthEnable = hasDsv && depthEnabled;
        const bool effDepthWrite = effDepthEnable && depthWrite;
        const D3D12_COMPARISON_FUNC effDepthFunc = effDepthEnable ? depthFunc : D3D12_COMPARISON_FUNC_ALWAYS;
        const U8 effColorWriteMask =
            (premultCoverageTarget && ((colorWriteMask & 0x07u) != 0u))
                ? 0x0Fu
                : static_cast<U8>(colorWriteMask & 0x0Fu);

        NativeUiPsoKey key{};
        key.lo =
            (static_cast<U64>(rtvFormat) & 0xFFFFull) |
            (static_cast<U64>(hasDsv ? 1u : 0u) << 16u) |
            (static_cast<U64>(geomMode & 0x3u) << 17u) |
            (static_cast<U64>(effBlendEnable ? 1u : 0u) << 19u) |
            (static_cast<U64>(srcCol) << 20u) |
            (static_cast<U64>(dstCol) << 25u) |
            (static_cast<U64>(srcAlp) << 30u) |
            (static_cast<U64>(dstAlp) << 35u) |
            (static_cast<U64>(effColorWriteMask) << 40u) |
            (static_cast<U64>(cullMode) << 44u) |
            (static_cast<U64>(wireframe ? 1u : 0u) << 47u) |
            (static_cast<U64>(frontCCW ? 1u : 0u) << 48u) |
            (static_cast<U64>(effDepthEnable ? 1u : 0u) << 49u) |
            (static_cast<U64>(effDepthWrite ? 1u : 0u) << 50u) |
            (static_cast<U64>(effDepthFunc) << 51u);
        key.hi =
            (premultCoverageTarget ? 1ull : 0ull) |
            (fullscreenCompositeNoIa ? 2ull : 0ull);

        const auto it = eng.psoCache.find(key);
        if (it != eng.psoCache.end()) return it->second;

        D3D12_INPUT_ELEMENT_DESC inputElems[3]{};
        inputElems[0] = {"POSITION", 0u, DXGI_FORMAT_R32G32B32_FLOAT, 0u, 0u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u};
        inputElems[1] = {"TEXCOORD", 0u, DXGI_FORMAT_R32G32_FLOAT, 0u, 12u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u};
        inputElems[2] = {"COLOR", 0u, DXGI_FORMAT_R8G8B8A8_UNORM, 0u, 20u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u};

        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
        pso.pRootSignature = eng.rootSig;
        if (fullscreenCompositeNoIa)
        {
            if (!eng.vsCompositeBlob) return nullptr;
            pso.VS = {eng.vsCompositeBlob->GetBufferPointer(), eng.vsCompositeBlob->GetBufferSize()};
        }
        else
        {
            pso.VS = {eng.vsBlob->GetBufferPointer(), eng.vsBlob->GetBufferSize()};
        }
        pso.PS = {eng.psBlob->GetBufferPointer(), eng.psBlob->GetBufferSize()};

        auto& rtBlend = pso.BlendState.RenderTarget[0];
        rtBlend.BlendEnable = effBlendEnable ? TRUE : FALSE;
        rtBlend.LogicOpEnable = FALSE;
        rtBlend.SrcBlend = srcCol;
        rtBlend.DestBlend = dstCol;
        rtBlend.BlendOp = D3D12_BLEND_OP_ADD;
        rtBlend.SrcBlendAlpha = srcAlp;
        rtBlend.DestBlendAlpha = dstAlp;
        rtBlend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        rtBlend.LogicOp = D3D12_LOGIC_OP_NOOP;
        rtBlend.RenderTargetWriteMask = static_cast<UINT8>(effColorWriteMask);

        pso.SampleMask = UINT_MAX;
        pso.RasterizerState.FillMode = wireframe ? D3D12_FILL_MODE_WIREFRAME : D3D12_FILL_MODE_SOLID;
        pso.RasterizerState.CullMode = cullMode;
        pso.RasterizerState.FrontCounterClockwise = frontCCW ? TRUE : FALSE;
        pso.RasterizerState.DepthBias = D3D12_DEFAULT_DEPTH_BIAS;
        pso.RasterizerState.DepthBiasClamp = D3D12_DEFAULT_DEPTH_BIAS_CLAMP;
        pso.RasterizerState.SlopeScaledDepthBias = D3D12_DEFAULT_SLOPE_SCALED_DEPTH_BIAS;
        pso.RasterizerState.DepthClipEnable = TRUE;
        pso.RasterizerState.MultisampleEnable = FALSE;
        pso.RasterizerState.AntialiasedLineEnable = FALSE;
        pso.RasterizerState.ForcedSampleCount = 0u;
        pso.RasterizerState.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;

        pso.DepthStencilState.DepthEnable = effDepthEnable ? TRUE : FALSE;
        pso.DepthStencilState.DepthWriteMask = effDepthWrite ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
        pso.DepthStencilState.DepthFunc = effDepthFunc;
        pso.DepthStencilState.StencilEnable = FALSE;

        pso.InputLayout = fullscreenCompositeNoIa
            ? D3D12_INPUT_LAYOUT_DESC{nullptr, 0u}
            : D3D12_INPUT_LAYOUT_DESC{inputElems, 3u};
        pso.PrimitiveTopologyType = (geomMode == 0u)
            ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE
            : ((geomMode == 1u) ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE : D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT);
        pso.NumRenderTargets = 1u;
        pso.RTVFormats[0] = rtvFormat;
        pso.DSVFormat = hasDsv ? DXGI_FORMAT_D32_FLOAT : DXGI_FORMAT_UNKNOWN;
        pso.SampleDesc.Count = 1u;
        pso.SampleDesc.Quality = 0u;

        wchar_t psoLibName[80] = {};
        swprintf_s(
            psoLibName,
            L"ui_2d_pso_%016llx_%016llx",
            static_cast<unsigned long long>(key.lo),
            static_cast<unsigned long long>(key.hi));
        ID3D12PipelineState* createdPso = nullptr;
        if (FAILED(::firedodoLoadOrCreateGraphicsPso(device, psoLibName, pso, &createdPso)) || !createdPso)
        {
            return nullptr;
        }
        eng.psoCache.emplace(key, createdPso);
        eng.counters.compiledPsoCount = static_cast<U32>(eng.psoCache.size() + eng.pso3DCache.size());
        return createdPso;
    }

    static bool ensureNativeUi3DShadersAndRootSigLocked(NativeD3D12UiEngine& eng, ID3D12Device* device) noexcept
    {
        if (!device) return false;
        if (!ensureNativeUiShadersAndRootSigLocked(eng, device)) return false;
        if (eng.rootSig3D && eng.vs3DBlob && eng.ps3DBlob) return true;

        static const char* kNativeUi3DHlsl = R"(
cbuffer Ui3DDrawCb : register(b0)
{
    float4 mvp[4];
    float4 mv[4];
    float4 normalMat[3];
    float4 tex0[4];
    float4 diffuseColor;
    float4 keyLightDirAndSpec;
    float4 keyLightColorAndShininess;
    float4 ambientColorAndFlags;
    float4 fillLightColorAndPad;
    float4 rimLightColorAndPad;
    float4 gltfBaseColorFactor;
    float4 gltfEmissiveAndAlphaCutoff;
    float4 gltfPbrParams;
    uint4  modeFlags;
    uint4  samplerIndices;
};

Texture2D<float4> gPbrTex0 : register(t0);
Texture2D<float4> gPbrTex1 : register(t1);
Texture2D<float4> gPbrTex2 : register(t2);
Texture2D<float4> gPbrTex3 : register(t3);
SamplerState gSamp0 : register(s0);
SamplerState gSamp1 : register(s1);
SamplerState gSamp2 : register(s2);
SamplerState gSamp3 : register(s3);
SamplerState gSamp4 : register(s4);
SamplerState gSamp5 : register(s5);

struct Vs3DIn
{
    float3 pos : POSITION;
    float3 nrm : NORMAL;
    float4 tan : TANGENT;
    float2 uv  : TEXCOORD0;
    float4 col : COLOR0;
};

struct Ps3DIn
{
    float4 pos    : SV_POSITION;
    float3 eyePos : TEXCOORD0;
    float3 nrm    : TEXCOORD1;
    float4 tan    : TEXCOORD2;
    float2 uv     : TEXCOORD3;
    float4 col    : COLOR0;
};

Ps3DIn vs_3d_main(Vs3DIn vin)
{
    Ps3DIn o;
    float4 clipPos = vin.pos.x * mvp[0] + vin.pos.y * mvp[1] + vin.pos.z * mvp[2] + mvp[3];
    if ((modeFlags.w & 1u) != 0u)
    {
        clipPos.y = -clipPos.y;
    }
    if ((modeFlags.w & 2u) != 0u)
    {
        clipPos.z = 0.5f * (clipPos.w - clipPos.z);
    }
    else
    {
        clipPos.z = 0.5f * (clipPos.z + clipPos.w);
    }
    o.pos = clipPos;
    float4 ep = vin.pos.x * mv[0] + vin.pos.y * mv[1] + vin.pos.z * mv[2] + mv[3];
    o.eyePos = ep.xyz;
    o.nrm = vin.nrm.x * normalMat[0].xyz + vin.nrm.y * normalMat[1].xyz + vin.nrm.z * normalMat[2].xyz;
    float3 et = vin.tan.x * mv[0].xyz + vin.tan.y * mv[1].xyz + vin.tan.z * mv[2].xyz;
    o.tan = float4(et, vin.tan.w);
    float4 tc = vin.uv.x * tex0[0] + vin.uv.y * tex0[1] + tex0[3];
    o.uv = tc.xy;
    o.col = vin.col;
    return o;
}

float4 sampleTexWithIdx(Texture2D<float4> tex, uint sIdx, float2 uv)
{
    [branch]
    switch (sIdx)
    {
    case 0u: return tex.Sample(gSamp0, uv);
    case 1u: return tex.Sample(gSamp1, uv);
    case 2u: return tex.Sample(gSamp2, uv);
    case 3u: return tex.Sample(gSamp3, uv);
    case 4u: return tex.Sample(gSamp4, uv);
    default: return tex.Sample(gSamp5, uv);
    }
}

float3 srgbToLin(float3 c)
{
    c = max(c, 0.0f);
    float3 lo = c / 12.92f;
    float3 hi = pow((c + 0.055f) / 1.055f, 2.4f);
    return (c <= 0.04045f) ? lo : hi;
}

float3 linToSrgb(float3 c)
{
    c = max(c, 0.0f);
    float3 lo = c * 12.92f;
    float3 hi = 1.055f * pow(c, 1.0f / 2.4f) - 0.055f;
    return saturate((c <= 0.0031308f) ? lo : hi);
}

float3 pbrNeutralTonemap(float3 color)
{
    const float startCompression = 0.8f - 0.04f;
    const float desaturation = 0.15f;
    float x = min(color.r, min(color.g, color.b));
    float offset = (x < 0.08f) ? (x - 6.25f * x * x) : 0.04f;
    color -= offset;
    float peak = max(color.r, max(color.g, color.b));
    if (peak < startCompression) return max(color, 0.0f);
    const float d = 1.0f - startCompression;
    float newPeak = 1.0f - d * d / (peak + d - startCompression);
    color *= newPeak / max(peak, 1e-6f);
    float g = 1.0f - 1.0f / (desaturation * (peak - newPeak) + 1.0f);
    return max(lerp(color, newPeak.xxx, g), 0.0f);
}

float3 evalStudioEnv(float3 dirView, float roughness)
{
    float up = clamp(dirView.y, -1.0f, 1.0f);
    float3 skyTop = float3(0.55f, 0.65f, 0.82f);
    float3 horizon = float3(0.30f, 0.31f, 0.34f);
    float3 floorCol = float3(0.10f, 0.095f, 0.09f);
    float3 baseEnv = (up >= 0.0f)
        ? lerp(horizon, skyTop, pow(up, 0.65f))
        : lerp(horizon, floorCol, pow(-up, 0.75f));
    float3 keyBoxDir = normalize(keyLightDirAndSpec.xyz);
    float3 fillBoxDir = normalize(float3(-0.62f, 0.48f, 0.62f));
    float glossExp = lerp(96.0f, 3.0f, saturate(roughness * roughness));
    float glossGain = lerp(3.2f, 0.25f, saturate(roughness));
    float box1 = pow(saturate(dot(dirView, keyBoxDir)), glossExp) * glossGain;
    float box2 = pow(saturate(dot(dirView, fillBoxDir)), glossExp * 0.5f) * (glossGain * 0.45f);
    return baseEnv + keyLightColorAndShininess.rgb * box1 + float3(0.75f, 0.85f, 1.0f) * box2;
}

float3 evalDirectPbrLight(float3 N, float3 V, float3 L, float3 lightRadiance, float3 diffAlbedo, float3 F0, float alphaRough)
{
    float ndl = saturate(dot(N, L));
    if (ndl <= 0.0f) return 0.0f.xxx;
    float ndv = max(dot(N, V), 1e-4f);
    float3 H = normalize(V + L);
    float ndh = saturate(dot(N, H));
    float vdh = saturate(dot(V, H));
    float a2 = alphaRough * alphaRough;
    float denom = ndh * ndh * (a2 - 1.0f) + 1.0f;
    float D = a2 / max(3.14159265f * denom * denom, 1e-6f);
    float gv = ndl * sqrt(ndv * ndv * (1.0f - a2) + a2);
    float gl = ndv * sqrt(ndl * ndl * (1.0f - a2) + a2);
    float Vis = 0.5f / max(gv + gl, 1e-5f);
    float3 F = F0 + (1.0f - F0) * pow(1.0f - vdh, 5.0f);
    float3 spec = D * Vis * F;
    float3 diff = (1.0f - F) * (diffAlbedo * 0.318309886f);
    return (diff + spec) * lightRadiance * ndl;
}

float4 ps_3d_main(Ps3DIn pin, bool isFrontFace : SV_IsFrontFace) : SV_TARGET
{
    float3 N = (dot(pin.nrm, pin.nrm) > 1e-10f) ? normalize(pin.nrm) : float3(0.0f, 0.0f, 1.0f);
    if (!isFrontFace)
    {
        N = -N;
    }
    float3 V = (dot(pin.eyePos, pin.eyePos) > 1e-10f) ? normalize(-pin.eyePos) : float3(0.0f, 0.0f, 1.0f);

    if (modeFlags.x == 2u)
    {
        float4 tUnlit = ((modeFlags.y & 1u) != 0u) ? sampleTexWithIdx(gPbrTex0, samplerIndices.x, pin.uv) : float4(1, 1, 1, 1);
        float4 cUnlit = pin.col * diffuseColor * tUnlit;
        if (modeFlags.z == 2u && cUnlit.a < gltfEmissiveAndAlphaCutoff.w) discard;
        return float4(saturate(cUnlit.rgb), (modeFlags.z == 0u || modeFlags.z == 2u) ? 1.0f : saturate(cUnlit.a));
    }

    if (modeFlags.x == 0u)
    {
        float4 texCol = ((modeFlags.y & 1u) != 0u) ? sampleTexWithIdx(gPbrTex0, samplerIndices.x, pin.uv) : float4(1, 1, 1, 1);
        float4 baseCol = pin.col * diffuseColor * texCol;
        if (modeFlags.z == 2u && baseCol.a < gltfEmissiveAndAlphaCutoff.w)
        {
            discard;
        }
        float3 Lkey = (dot(keyLightDirAndSpec.xyz, keyLightDirAndSpec.xyz) > 1e-8f)
            ? normalize(keyLightDirAndSpec.xyz)
            : normalize(float3(0.45f, 0.55f, 0.703f));
        float3 Lfill = normalize(float3(-Lkey.x * 0.85f - 0.25f, 0.55f, 0.50f));
        float3 Lrim = normalize(float3(-Lkey.x, -0.20f, -0.65f));
        float rawNdl = dot(N, Lkey);
        float ndlKey = saturate(rawNdl);
        float ndlWrap = saturate(rawNdl * 0.78f + 0.22f) * smoothstep(-0.28f, 0.12f, rawNdl);
        float ndlFill = saturate(dot(N, Lfill) * 0.65f + 0.35f);
        float fresRim = pow(1.0f - saturate(dot(N, V)), 3.0f) * saturate(0.65f + 0.35f * dot(N, Lrim));
        float3 H = normalize(Lkey + V);
        float spec = (ndlKey > 0.0f)
            ? (pow(saturate(dot(N, H)), max(keyLightColorAndShininess.w, 1.0f)) * keyLightDirAndSpec.w)
            : 0.0f;
        float3 lit =
            baseCol.rgb * (ambientColorAndFlags.rgb + keyLightColorAndShininess.rgb * ndlWrap + fillLightColorAndPad.rgb * ndlFill) +
            rimLightColorAndPad.rgb * fresRim * (0.35f + 0.65f * baseCol.rgb) +
            keyLightColorAndShininess.rgb * spec;
        float outA = (modeFlags.z == 0u || modeFlags.z == 2u) ? 1.0f : saturate(baseCol.a);
        return float4(saturate(lit), outA);
    }

    // Mode 1: glTF 2.0 Metallic-Roughness Cook-Torrance PBR + Studio IBL
    float4 baseSample = ((modeFlags.y & 1u) != 0u) ? sampleTexWithIdx(gPbrTex0, samplerIndices.x, pin.uv) : float4(1, 1, 1, 1);
    float3 baseLin = srgbToLin(baseSample.rgb) * max(gltfBaseColorFactor.rgb, 0.0f) * srgbToLin(pin.col.rgb);
    float alpha = baseSample.a * gltfBaseColorFactor.a * pin.col.a;
    if (modeFlags.z == 2u)
    {
        if (alpha < gltfEmissiveAndAlphaCutoff.w) discard;
        alpha = 1.0f;
    }
    else if (modeFlags.z == 0u)
    {
        alpha = 1.0f;
    }

    if ((modeFlags.y & 2u) != 0u)
    {
        float4 nmRaw = sampleTexWithIdx(gPbrTex1, samplerIndices.y, pin.uv);
        float2 nXY = nmRaw.xy * 2.0f - 1.0f;
        float nZ = ((modeFlags.w & 8u) != 0u)
            ? sqrt(saturate(1.0f - dot(nXY, nXY)))
            : (nmRaw.z * 2.0f - 1.0f);
        float3 nTS = normalize(float3(nXY * gltfPbrParams.z, max(nZ, 1e-3f)));
        if (abs(pin.tan.w) > 0.5f && dot(pin.tan.xyz, pin.tan.xyz) > 1e-6f)
        {
            float3 T = normalize(pin.tan.xyz - N * dot(N, pin.tan.xyz));
            float3 B = cross(N, T) * (isFrontFace ? pin.tan.w : -pin.tan.w);
            N = normalize(T * nTS.x + B * nTS.y + N * nTS.z);
        }
        else
        {
            float3 dp1 = ddx(pin.eyePos);
            float3 dp2 = ddy(pin.eyePos);
            float2 duv1 = ddx(pin.uv);
            float2 duv2 = ddy(pin.uv);
            float3 dp2perp = cross(dp2, N);
            float3 dp1perp = cross(N, dp1);
            float3 T = dp2perp * duv1.x + dp1perp * duv2.x;
            float3 B = dp2perp * duv1.y + dp1perp * duv2.y;
            float invMax = rsqrt(max(dot(T, T), dot(B, B)) + 1e-12f);
            N = normalize(N * nTS.z + (T * nTS.x + B * nTS.y) * invMax);
        }
    }

    float metallic = saturate(gltfPbrParams.x);
    float roughness = clamp(gltfPbrParams.y, 0.045f, 1.0f);
    float ao = 1.0f;
    if ((modeFlags.y & 4u) != 0u)
    {
        float4 mrRaw = sampleTexWithIdx(gPbrTex2, samplerIndices.z, pin.uv);
        metallic = saturate(metallic * mrRaw.b);
        roughness = clamp(roughness * mrRaw.g, 0.045f, 1.0f);
        if (mrRaw.r > 0.002f)
        {
            ao = lerp(1.0f, mrRaw.r, saturate(gltfPbrParams.w));
        }
    }

    float alphaRough = roughness * roughness;
    float3 F0 = lerp(float3(0.04f, 0.04f, 0.04f), baseLin, metallic);
    float3 diffAlbedo = baseLin * (1.0f - metallic);

    float3 Lkey = (dot(keyLightDirAndSpec.xyz, keyLightDirAndSpec.xyz) > 1e-8f)
        ? normalize(keyLightDirAndSpec.xyz)
        : normalize(float3(0.577f, 0.577f, 0.577f));
    float3 Lfill = normalize(float3(-0.60f, 0.45f, 0.66f));
    float3 Lrim = normalize(float3(-Lkey.x, 0.15f, -0.75f));

    float3 directLo =
        evalDirectPbrLight(N, V, Lkey, keyLightColorAndShininess.rgb * 2.6f, diffAlbedo, F0, alphaRough) +
        evalDirectPbrLight(N, V, Lfill, float3(0.45f, 0.52f, 0.65f), diffAlbedo, F0, alphaRough) +
        evalDirectPbrLight(N, V, Lrim, float3(0.40f, 0.36f, 0.32f), diffAlbedo, F0, alphaRough);

    float ndv = saturate(dot(N, V));
    float3 kS = F0 + (max((1.0f - roughness).xxx, F0) - F0) * pow(1.0f - ndv, 5.0f);
    float3 kD = (1.0f - kS) * (1.0f - metallic);
    float3 envDiff = evalStudioEnv(N, 1.0f) * diffAlbedo * kD;
    float3 R = reflect(-V, N);
    float specOcclusion = saturate(pow(ndv + ao, exp2(-16.0f * roughness - 1.0f)) - 1.0f + ao);
    float3 envSpec = evalStudioEnv(R, roughness) * kS * specOcclusion;
    float3 ibl = (envDiff * ao) + envSpec;

    float3 emisSample = ((modeFlags.y & 8u) != 0u)
        ? srgbToLin(sampleTexWithIdx(gPbrTex3, samplerIndices.w, pin.uv).rgb)
        : float3(1.0f, 1.0f, 1.0f);
    float3 emissive = max(gltfEmissiveAndAlphaCutoff.rgb, 0.0f) * emisSample;

    float3 hdrColor = directLo + ibl + emissive;
    float3 srgbOut = linToSrgb(pbrNeutralTonemap(hdrColor));
    return float4(srgbOut, saturate(alpha));
}
)";

        if (!eng.vs3DBlob || !eng.ps3DBlob)
        {
            HMODULE compilerMod = GetModuleHandleW(L"d3dcompiler_47.dll");
            if (!compilerMod) compilerMod = LoadLibraryW(L"d3dcompiler_47.dll");
            if (!compilerMod) return false;
            auto pfnCompile = reinterpret_cast<PFN_D3DCompile>(GetProcAddress(compilerMod, "D3DCompile"));
            if (!pfnCompile) return false;

            Microsoft::WRL::ComPtr<ID3DBlob> errBlob;
            if (!eng.vs3DBlob)
            {
                const HRESULT hr = pfnCompile(
                    kNativeUi3DHlsl,
                    std::strlen(kNativeUi3DHlsl),
                    "NativeUi3DVs",
                    nullptr,
                    nullptr,
                    "vs_3d_main",
                    "vs_5_0",
                    D3DCOMPILE_OPTIMIZATION_LEVEL3,
                    0u,
                    eng.vs3DBlob.GetAddressOf(),
                    errBlob.GetAddressOf());
                if (FAILED(hr) || !eng.vs3DBlob) return false;
            }
            errBlob.Reset();
            if (!eng.ps3DBlob)
            {
                const HRESULT hr = pfnCompile(
                    kNativeUi3DHlsl,
                    std::strlen(kNativeUi3DHlsl),
                    "NativeUi3DPs",
                    nullptr,
                    nullptr,
                    "ps_3d_main",
                    "ps_5_0",
                    D3DCOMPILE_OPTIMIZATION_LEVEL3,
                    0u,
                    eng.ps3DBlob.GetAddressOf(),
                    errBlob.GetAddressOf());
                if (FAILED(hr) || !eng.ps3DBlob) return false;
            }
        }

        if (!eng.rootSig3D)
        {
            D3D12_DESCRIPTOR_RANGE srvRange{};
            srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRange.NumDescriptors = 4u;
            srvRange.BaseShaderRegister = 0u;
            srvRange.RegisterSpace = 0u;
            srvRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

            D3D12_ROOT_PARAMETER params[2]{};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            params[0].Descriptor.ShaderRegister = 0u;
            params[0].Descriptor.RegisterSpace = 0u;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[1].DescriptorTable.NumDescriptorRanges = 1u;
            params[1].DescriptorTable.pDescriptorRanges = &srvRange;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            D3D12_STATIC_SAMPLER_DESC samplers[6]{};
            const D3D12_TEXTURE_ADDRESS_MODE addrModes[3] = {
                D3D12_TEXTURE_ADDRESS_MODE_WRAP,
                D3D12_TEXTURE_ADDRESS_MODE_MIRROR,
                D3D12_TEXTURE_ADDRESS_MODE_CLAMP};
            for (U32 si = 0u; si < 6u; ++si)
            {
                const bool linear = (si >= 3u);
                const D3D12_TEXTURE_ADDRESS_MODE am = addrModes[si % 3u];
                samplers[si].Filter = linear ? D3D12_FILTER_ANISOTROPIC : D3D12_FILTER_MIN_MAG_MIP_POINT;
                samplers[si].AddressU = am;
                samplers[si].AddressV = am;
                samplers[si].AddressW = am;
                samplers[si].MipLODBias = 0.0f;
                samplers[si].MaxAnisotropy = linear ? 8u : 1u;
                samplers[si].ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
                samplers[si].BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
                samplers[si].MinLOD = 0.0f;
                samplers[si].MaxLOD = D3D12_FLOAT32_MAX;
                samplers[si].ShaderRegister = si;
                samplers[si].RegisterSpace = 0u;
                samplers[si].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
            }

            D3D12_ROOT_SIGNATURE_DESC rsDesc{};
            rsDesc.NumParameters = 2u;
            rsDesc.pParameters = params;
            rsDesc.NumStaticSamplers = 6u;
            rsDesc.pStaticSamplers = samplers;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

            if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    device, rsDesc, L"Firedodo_Ui3DRootSig", eng.rootSig3D))
            {
                return false;
            }
        }
        return true;
    }

    static ID3D12PipelineState* acquireNativeUi3DPsoLocked(
        NativeD3D12UiEngine& eng,
        ID3D12Device* device,
        DXGI_FORMAT rtvFormat,
        bool hasDsv,
        U8 geomMode,
        bool blendEnabled,
        U8 blendColorSrc,
        U8 blendColorDst,
        U8 blendAlphaSrc,
        U8 blendAlphaDst,
        U8 colorWriteMask,
        bool cullEnabled,
        U32 cullFaceMode,
        bool wireframe,
        bool frontCCW,
        bool depthEnabled,
        bool depthWrite,
        D3D12_COMPARISON_FUNC depthFunc) noexcept
    {
        if (!eng.rootSig3D || !eng.vs3DBlob || !eng.ps3DBlob) return nullptr;
        const D3D12_BLEND srcCol = mapUiBlendFactorColor(blendColorSrc);
        const D3D12_BLEND dstCol = mapUiBlendFactorColor(blendColorDst);
        const D3D12_BLEND srcAlp = mapUiBlendFactorAlpha(blendAlphaSrc);
        const D3D12_BLEND dstAlp = mapUiBlendFactorAlpha(blendAlphaDst);
        const D3D12_CULL_MODE cullMode = (!cullEnabled)
            ? D3D12_CULL_MODE_NONE
            : ((cullFaceMode == kUiGlFront) ? D3D12_CULL_MODE_FRONT : D3D12_CULL_MODE_BACK);
        const bool effDepthEnable = hasDsv && depthEnabled;
        const bool effDepthWrite = effDepthEnable && depthWrite;
        const D3D12_COMPARISON_FUNC effDepthFunc = effDepthEnable ? depthFunc : D3D12_COMPARISON_FUNC_ALWAYS;

        NativeUiPsoKey key{};
        key.lo =
            (static_cast<U64>(rtvFormat) & 0xFFFFull) |
            (static_cast<U64>(hasDsv ? 1u : 0u) << 16u) |
            (static_cast<U64>(geomMode & 0x3u) << 17u) |
            (static_cast<U64>(blendEnabled ? 1u : 0u) << 19u) |
            (static_cast<U64>(srcCol) << 20u) |
            (static_cast<U64>(dstCol) << 25u) |
            (static_cast<U64>(srcAlp) << 30u) |
            (static_cast<U64>(dstAlp) << 35u) |
            (static_cast<U64>(colorWriteMask & 0x0Fu) << 40u) |
            (static_cast<U64>(cullMode) << 44u) |
            (static_cast<U64>(wireframe ? 1u : 0u) << 47u) |
            (static_cast<U64>(frontCCW ? 1u : 0u) << 48u) |
            (static_cast<U64>(effDepthEnable ? 1u : 0u) << 49u) |
            (static_cast<U64>(effDepthWrite ? 1u : 0u) << 50u) |
            (static_cast<U64>(effDepthFunc) << 51u);
        key.hi = 0x3D00ull;

        const auto it = eng.pso3DCache.find(key);
        if (it != eng.pso3DCache.end()) return it->second;

        D3D12_INPUT_ELEMENT_DESC inputElems[5]{};
        inputElems[0] = {"POSITION", 0u, DXGI_FORMAT_R32G32B32_FLOAT,    0u, 0u,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u};
        inputElems[1] = {"NORMAL",   0u, DXGI_FORMAT_R32G32B32_FLOAT,    0u, 12u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u};
        inputElems[2] = {"TANGENT",  0u, DXGI_FORMAT_R32G32B32A32_FLOAT, 0u, 24u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u};
        inputElems[3] = {"TEXCOORD", 0u, DXGI_FORMAT_R32G32_FLOAT,       0u, 40u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u};
        inputElems[4] = {"COLOR",    0u, DXGI_FORMAT_R8G8B8A8_UNORM,     0u, 48u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u};

        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
        pso.pRootSignature = eng.rootSig3D;
        pso.VS = {eng.vs3DBlob->GetBufferPointer(), eng.vs3DBlob->GetBufferSize()};
        pso.PS = {eng.ps3DBlob->GetBufferPointer(), eng.ps3DBlob->GetBufferSize()};

        auto& rtBlend = pso.BlendState.RenderTarget[0];
        rtBlend.BlendEnable = blendEnabled ? TRUE : FALSE;
        rtBlend.LogicOpEnable = FALSE;
        rtBlend.SrcBlend = srcCol;
        rtBlend.DestBlend = dstCol;
        rtBlend.BlendOp = D3D12_BLEND_OP_ADD;
        rtBlend.SrcBlendAlpha = srcAlp;
        rtBlend.DestBlendAlpha = dstAlp;
        rtBlend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        rtBlend.LogicOp = D3D12_LOGIC_OP_NOOP;
        rtBlend.RenderTargetWriteMask = static_cast<UINT8>(colorWriteMask & 0x0Fu);

        pso.SampleMask = UINT_MAX;
        pso.RasterizerState.FillMode = wireframe ? D3D12_FILL_MODE_WIREFRAME : D3D12_FILL_MODE_SOLID;
        pso.RasterizerState.CullMode = cullMode;
        pso.RasterizerState.FrontCounterClockwise = frontCCW ? TRUE : FALSE;
        pso.RasterizerState.DepthBias = (wireframe || geomMode != 0u) ? -16 : D3D12_DEFAULT_DEPTH_BIAS;
        pso.RasterizerState.DepthBiasClamp = D3D12_DEFAULT_DEPTH_BIAS_CLAMP;
        pso.RasterizerState.SlopeScaledDepthBias = (wireframe || geomMode != 0u) ? -1.0f : D3D12_DEFAULT_SLOPE_SCALED_DEPTH_BIAS;
        pso.RasterizerState.DepthClipEnable = TRUE;
        pso.RasterizerState.MultisampleEnable = FALSE;
        pso.RasterizerState.AntialiasedLineEnable = FALSE;
        pso.RasterizerState.ForcedSampleCount = 0u;
        pso.RasterizerState.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;

        pso.DepthStencilState.DepthEnable = effDepthEnable ? TRUE : FALSE;
        pso.DepthStencilState.DepthWriteMask = effDepthWrite ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
        pso.DepthStencilState.DepthFunc = effDepthFunc;
        pso.DepthStencilState.StencilEnable = FALSE;

        pso.InputLayout = {inputElems, 5u};
        pso.PrimitiveTopologyType = (geomMode == 0u)
            ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE
            : ((geomMode == 1u) ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE : D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT);
        pso.NumRenderTargets = 1u;
        pso.RTVFormats[0] = rtvFormat;
        pso.DSVFormat = hasDsv ? DXGI_FORMAT_D32_FLOAT : DXGI_FORMAT_UNKNOWN;
        pso.SampleDesc.Count = 1u;
        pso.SampleDesc.Quality = 0u;

        wchar_t psoLibName[80] = {};
        swprintf_s(
            psoLibName,
            L"ui_3d_pso_%016llx_%016llx",
            static_cast<unsigned long long>(key.lo),
            static_cast<unsigned long long>(key.hi));
        ID3D12PipelineState* createdPso = nullptr;
        if (FAILED(::firedodoLoadOrCreateGraphicsPso(device, psoLibName, pso, &createdPso)) || !createdPso)
        {
            return nullptr;
        }
        eng.pso3DCache.emplace(key, createdPso);
        eng.counters.compiledPsoCount = static_cast<U32>(eng.psoCache.size() + eng.pso3DCache.size());
        return createdPso;
    }

    static bool ensureUiUploadBufferLocked(
        NativeD3D12UiEngine& eng,
        ID3D12Device* device,
        U64 requiredBytes,
        ID3D12Resource*& ioBuffer,
        U64& ioCap) noexcept
    {
        if (requiredBytes == 0u) return true;
        if (ioBuffer && ioCap >= requiredBytes) return true;
        if (!device) return false;

        if (ioBuffer)
        {
            try
            {
                eng.pendingRetireThisSubmission.reserve(eng.pendingRetireThisSubmission.size() + 1u);
            }
            catch (...)
            {
                return false;
            }
        }

        const U64 allocBytes = std::max<U64>((requiredBytes + 65535ull) & ~65535ull, std::max<U64>(65536ull, ioCap * 2ull));
        D3D12_HEAP_PROPERTIES heapProps{};
        heapProps.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = allocBytes;
        desc.Height = 1u;
        desc.DepthOrArraySize = 1u;
        desc.MipLevels = 1u;
        desc.Format = DXGI_FORMAT_UNKNOWN;
        desc.SampleDesc.Count = 1u;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        ID3D12Resource* newBuf = nullptr;
        if (FAILED(device->CreateCommittedResource(
                &heapProps,
                D3D12_HEAP_FLAG_NONE,
                &desc,
                D3D12_RESOURCE_STATE_GENERIC_READ,
                nullptr,
                IID_PPV_ARGS(&newBuf))) ||
            !newBuf)
        {
            return false;
        }
        (void)newBuf->SetName(L"Firedodo_UiUploadBuf");
        if (ioBuffer)
        {
            deferUiObjectReleaseLocked(eng, ioBuffer);
        }
        ioBuffer = newBuf;
        ioCap = allocBytes;
        return true;
    }

    static void updateUiUploadBufferIdleShrinkLocked(
        NativeD3D12UiEngine& eng,
        ID3D12Device* device,
        U64 neededBytes,
        ID3D12Resource*& ioBuffer,
        U64& ioCap,
        U32& ioIdleFrames) noexcept
    {
        constexpr U64 kIdleShrinkThresholdBytes = 4ull * 1024ull * 1024ull;
        if (ioBuffer && ioCap > kIdleShrinkThresholdBytes && neededBytes * 4ull < ioCap)
        {
            if (++ioIdleFrames >= 256u)
            {
                ioIdleFrames = 0u;
                try
                {
                    eng.pendingRetireThisSubmission.reserve(eng.pendingRetireThisSubmission.size() + 1u);
                }
                catch (...)
                {
                    return;
                }
                if (neededBytes == 0u)
                {
                    deferUiObjectReleaseLocked(eng, ioBuffer);
                    ioBuffer = nullptr;
                    ioCap = 0u;
                }
                else if (device)
                {
                    const U64 shrunkBytes = std::max<U64>(65536ull, (neededBytes + 65535ull) & ~65535ull);
                    if (shrunkBytes < ioCap)
                    {
                        D3D12_HEAP_PROPERTIES heapProps{};
                        heapProps.Type = D3D12_HEAP_TYPE_UPLOAD;
                        D3D12_RESOURCE_DESC desc{};
                        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                        desc.Width = shrunkBytes;
                        desc.Height = 1u;
                        desc.DepthOrArraySize = 1u;
                        desc.MipLevels = 1u;
                        desc.Format = DXGI_FORMAT_UNKNOWN;
                        desc.SampleDesc.Count = 1u;
                        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                        ID3D12Resource* shrunkBuf = nullptr;
                        if (SUCCEEDED(device->CreateCommittedResource(
                                &heapProps,
                                D3D12_HEAP_FLAG_NONE,
                                &desc,
                                D3D12_RESOURCE_STATE_GENERIC_READ,
                                nullptr,
                                IID_PPV_ARGS(&shrunkBuf))) &&
                            shrunkBuf)
                        {
                            (void)shrunkBuf->SetName(L"Firedodo_UiUploadBufShrunk");
                            deferUiObjectReleaseLocked(eng, ioBuffer);
                            ioBuffer = shrunkBuf;
                            ioCap = shrunkBytes;
                        }
                    }
                }
            }
        }
        else
        {
            ioIdleFrames = 0u;
        }
    }

    static bool ensureUiSrvHeapLocked(
        NativeD3D12UiEngine& eng,
        ID3D12Device* device,
        U32 slot,
        U32 requiredDescriptors) noexcept
    {
        (void)slot;
        (void)requiredDescriptors;
        const auto& st = nativeCutoverState();
        if (!device || !st.directPresentSrvHeap || st.directPresentSrvDescriptorSize == 0u)
        {
            return false;
        }
        eng.srvDescSize = st.directPresentSrvDescriptorSize;
        return true;
    }

    static bool growUiRttDescriptorHeapLocked(
        NativeD3D12UiEngine& eng,
        ID3D12Device* device,
        D3D12_DESCRIPTOR_HEAP_TYPE heapType,
        ID3D12DescriptorHeap*& ioHeap,
        U32& ioCap,
        U32& ioDescSize,
        std::vector<U32>& ioFreeSlots) noexcept
    {
        if (!device) return false;
        const U32 oldCap = ioHeap ? ioCap : 0u;
        if (oldCap >= 16384u) return false;
        const U32 newCap = (oldCap == 0u) ? 256u : std::min<U32>(16384u, oldCap * 2u);
        try
        {
            ioFreeSlots.reserve(ioFreeSlots.size() + (newCap - oldCap));
            if (ioHeap)
            {
                eng.pendingRetireThisSubmission.reserve(eng.pendingRetireThisSubmission.size() + 1u);
            }
        }
        catch (...)
        {
            return false;
        }

        D3D12_DESCRIPTOR_HEAP_DESC hd{};
        hd.Type = heapType;
        hd.NumDescriptors = newCap;
        hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        ID3D12DescriptorHeap* newHeap = nullptr;
        if (FAILED(device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&newHeap))) || !newHeap)
        {
            return false;
        }
        (void)newHeap->SetName(
            (heapType == D3D12_DESCRIPTOR_HEAP_TYPE_DSV)
                ? L"Firedodo_UiRttDsvHeap"
                : L"Firedodo_UiRttRtvHeap");
        ioDescSize = device->GetDescriptorHandleIncrementSize(heapType);
        if (ioHeap && oldCap > 0u)
        {
            device->CopyDescriptorsSimple(
                oldCap,
                newHeap->GetCPUDescriptorHandleForHeapStart(),
                ioHeap->GetCPUDescriptorHandleForHeapStart(),
                heapType);
            deferUiObjectReleaseLocked(eng, ioHeap);
        }
        ioHeap = newHeap;
        ioCap = newCap;
        for (U32 i = newCap; i > oldCap; --i)
        {
            ioFreeSlots.push_back(i - 1u);
        }
        return true;
    }

    static bool ensureRttGpuResourcesLocked(
        NativeD3D12UiEngine& eng,
        ID3D12Device* device,
        NativeUiRttEntry& rtt,
        const float* initialClearRgba = nullptr,
        const float* initialClearDepth = nullptr) noexcept
    {
        if (!device || rtt.width == 0u || rtt.height == 0u) return false;
        if (rtt.colorTex && (!rtt.useDepth || rtt.depthTex)) return true;

        if ((!eng.rttRtvHeap || (!rtt.colorTex && eng.freeRttRtvSlots.empty())) &&
            !growUiRttDescriptorHeapLocked(
                eng,
                device,
                D3D12_DESCRIPTOR_HEAP_TYPE_RTV,
                eng.rttRtvHeap,
                eng.rttRtvCap,
                eng.rttRtvDescSize,
                eng.freeRttRtvSlots))
        {
            return false;
        }
        if (rtt.useDepth &&
            (!eng.rttDsvHeap || (!rtt.depthTex && eng.freeRttDsvSlots.empty())) &&
            !growUiRttDescriptorHeapLocked(
                eng,
                device,
                D3D12_DESCRIPTOR_HEAP_TYPE_DSV,
                eng.rttDsvHeap,
                eng.rttDsvCap,
                eng.rttDsvDescSize,
                eng.freeRttDsvSlots))
        {
            return false;
        }

        D3D12_HEAP_PROPERTIES defaultHeap{};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;

        if (!rtt.colorTex)
        {
            if (eng.freeRttRtvSlots.empty()) return false;
            D3D12_RESOURCE_DESC cd{};
            cd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            cd.Width = rtt.width;
            cd.Height = rtt.height;
            cd.DepthOrArraySize = 1u;
            cd.MipLevels = 1u;
            cd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            cd.SampleDesc.Count = 1u;
            cd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

            D3D12_CLEAR_VALUE cv{};
            cv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            if (initialClearRgba)
            {
                for (int i = 0; i < 4; ++i)
                {
                    cv.Color[i] = std::clamp(initialClearRgba[i], 0.0f, 1.0f);
                }
            }
            if (FAILED(device->CreateCommittedResource(
                    &defaultHeap,
                    D3D12_HEAP_FLAG_NONE,
                    &cd,
                    D3D12_RESOURCE_STATE_RENDER_TARGET,
                    &cv,
                    IID_PPV_ARGS(&rtt.colorTex))) ||
                !rtt.colorTex)
            {
                rtt.colorTex = nullptr;
                return false;
            }
            (void)rtt.colorTex->SetName(L"Firedodo_UiRttColorTex");
            std::copy_n(cv.Color, 4u, rtt.createdClearRgba);
            const D3D12_RESOURCE_ALLOCATION_INFO colorAlloc = device->GetResourceAllocationInfo(0u, 1u, &cd);
            rtt.colorAllocBytes = (colorAlloc.SizeInBytes != UINT64_MAX && colorAlloc.SizeInBytes != 0u)
                ? colorAlloc.SizeInBytes
                : (static_cast<U64>(rtt.width) * rtt.height * 4ull);
            rtt.colorState = D3D12_RESOURCE_STATE_RENDER_TARGET;
            rtt.rtvSlot = eng.freeRttRtvSlots.back();
            eng.freeRttRtvSlots.pop_back();
            D3D12_CPU_DESCRIPTOR_HANDLE rtvH = eng.rttRtvHeap->GetCPUDescriptorHandleForHeapStart();
            rtvH.ptr += static_cast<SIZE_T>(rtt.rtvSlot) * eng.rttRtvDescSize;
            device->CreateRenderTargetView(rtt.colorTex, nullptr, rtvH);
        }

        if (rtt.useDepth && !rtt.depthTex)
        {
            if (eng.freeRttDsvSlots.empty())
            {
                releaseRttGpuResourcesLocked(eng, rtt);
                return false;
            }
            D3D12_RESOURCE_DESC dd{};
            dd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            dd.Width = rtt.width;
            dd.Height = rtt.height;
            dd.DepthOrArraySize = 1u;
            dd.MipLevels = 1u;
            dd.Format = DXGI_FORMAT_R32_TYPELESS;
            dd.SampleDesc.Count = 1u;
            dd.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

            D3D12_CLEAR_VALUE dcv{};
            dcv.Format = DXGI_FORMAT_D32_FLOAT;
            dcv.DepthStencil.Depth = initialClearDepth ? std::clamp(*initialClearDepth, 0.0f, 1.0f) : 1.0f;
            if (FAILED(device->CreateCommittedResource(
                    &defaultHeap,
                    D3D12_HEAP_FLAG_NONE,
                    &dd,
                    D3D12_RESOURCE_STATE_DEPTH_WRITE,
                    &dcv,
                    IID_PPV_ARGS(&rtt.depthTex))) ||
                !rtt.depthTex)
            {
                rtt.depthTex = nullptr;
                releaseRttGpuResourcesLocked(eng, rtt);
                return false;
            }
            (void)rtt.depthTex->SetName(L"Firedodo_UiRttDepthTex");
            const D3D12_RESOURCE_ALLOCATION_INFO depthAlloc = device->GetResourceAllocationInfo(0u, 1u, &dd);
            rtt.depthAllocBytes = (depthAlloc.SizeInBytes != UINT64_MAX && depthAlloc.SizeInBytes != 0u)
                ? depthAlloc.SizeInBytes
                : (static_cast<U64>(rtt.width) * rtt.height * 4ull);
            rtt.depthState = D3D12_RESOURCE_STATE_DEPTH_WRITE;
            rtt.dsvSlot = eng.freeRttDsvSlots.back();
            eng.freeRttDsvSlots.pop_back();
            D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
            dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
            dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
            D3D12_CPU_DESCRIPTOR_HANDLE dsvH = eng.rttDsvHeap->GetCPUDescriptorHandleForHeapStart();
            dsvH.ptr += static_cast<SIZE_T>(rtt.dsvSlot) * eng.rttDsvDescSize;
            device->CreateDepthStencilView(rtt.depthTex, &dsvDesc, dsvH);
        }

        return true;
    }

    static bool ensureUiTextureGpuAllocationLocked(
        NativeD3D12UiEngine& eng,
        ID3D12Device* device,
        NativeUiTextureEntry& entry,
        D3D12_RESOURCE_STATES initialState) noexcept
    {
        if (!device || entry.width == 0u || entry.height == 0u || entry.dxgiFormat == DXGI_FORMAT_UNKNOWN) return false;
        if (entry.gpuTex &&
            entry.gpuWidth == entry.width &&
            entry.gpuHeight == entry.height &&
            entry.gpuFormat == entry.dxgiFormat)
        {
            return true;
        }
        if (entry.gpuTex)
        {
            deferUiObjectReleaseLocked(eng, entry.gpuTex);
            entry.gpuTex = nullptr;
            entry.gpuAllocBytes = 0u;
        }

        D3D12_RESOURCE_DESC td{};
        td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        td.Width = entry.width;
        td.Height = entry.height;
        td.DepthOrArraySize = 1u;
        td.MipLevels = 1u;
        td.Format = entry.dxgiFormat;
        td.SampleDesc.Count = 1u;
        td.Flags = D3D12_RESOURCE_FLAG_NONE;

        U64 allocBytes = 0u;
        if (!firedodoUiCoreAllocateSlabTexture2D(
                device, td, initialState, entry.gpuTex, allocBytes) ||
            !entry.gpuTex)
        {
            entry.gpuTex = nullptr;
            entry.gpuAllocBytes = 0u;
            return false;
        }
        entry.gpuAllocBytes = allocBytes;
        entry.gpuWidth = entry.width;
        entry.gpuHeight = entry.height;
        entry.gpuFormat = entry.dxgiFormat;
        entry.gpuState = initialState;
        return true;
    }

    static void transitionResourceIfNeeded(
        ID3D12GraphicsCommandList* cmdList,
        ID3D12Resource* res,
        D3D12_RESOURCE_STATES& ioCurrent,
        D3D12_RESOURCE_STATES desired) noexcept
    {
        if (!res || ioCurrent == desired) return;
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource = res;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = ioCurrent;
        b.Transition.StateAfter = desired;
        cmdList->ResourceBarrier(1u, &b);
        ioCurrent = desired;
    }

    static bool ensureUiCachedLayerLocked(
        NativeD3D12UiEngine& eng,
        ID3D12Device* device,
        U32 width,
        U32 height) noexcept
    {
        if (!device || width == 0u || height == 0u) return false;
        if (eng.uiCachedLayerTex &&
            eng.uiCachedLayerRtvHeap &&
            eng.uiCachedLayerWidth == width &&
            eng.uiCachedLayerHeight == height)
        {
            return true;
        }

        if (eng.uiCachedLayerTex)
        {
            try
            {
                eng.pendingRetireThisSubmission.reserve(eng.pendingRetireThisSubmission.size() + 1u);
            }
            catch (...)
            {
                return false;
            }
            deferUiObjectReleaseLocked(eng, eng.uiCachedLayerTex);
            eng.uiCachedLayerTex = nullptr;
            eng.uiCachedLayerAllocBytes = 0u;
            eng.uiCachedLayerWidth = 0u;
            eng.uiCachedLayerHeight = 0u;
            eng.uiCachedLayerState = D3D12_RESOURCE_STATE_COMMON;
            eng.uiCachedLayerValid = false;
            eng.cachedSubpass1Digest = 0u;
        }

        if (!eng.uiCachedLayerRtvHeap)
        {
            D3D12_DESCRIPTOR_HEAP_DESC hd{};
            hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            hd.NumDescriptors = 1u;
            hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            if (FAILED(device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&eng.uiCachedLayerRtvHeap))) ||
                !eng.uiCachedLayerRtvHeap)
            {
                eng.uiCachedLayerRtvHeap = nullptr;
                return false;
            }
            (void)eng.uiCachedLayerRtvHeap->SetName(L"Firedodo_UiCachedLayerRtvHeap");
        }

        D3D12_HEAP_PROPERTIES defaultHeap{};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;

        D3D12_RESOURCE_DESC td{};
        td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        td.Width = width;
        td.Height = height;
        td.DepthOrArraySize = 1u;
        td.MipLevels = 1u;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1u;
        td.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

        D3D12_CLEAR_VALUE cv{};
        cv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        cv.Color[0] = 0.0f;
        cv.Color[1] = 0.0f;
        cv.Color[2] = 0.0f;
        cv.Color[3] = 0.0f;

        if (FAILED(device->CreateCommittedResource(
                &defaultHeap,
                D3D12_HEAP_FLAG_NONE,
                &td,
                D3D12_RESOURCE_STATE_RENDER_TARGET,
                &cv,
                IID_PPV_ARGS(&eng.uiCachedLayerTex))) ||
            !eng.uiCachedLayerTex)
        {
            eng.uiCachedLayerTex = nullptr;
            return false;
        }
        (void)eng.uiCachedLayerTex->SetName(L"Firedodo_UiCachedLayerTex");

        const D3D12_RESOURCE_ALLOCATION_INFO allocInfo = device->GetResourceAllocationInfo(0u, 1u, &td);
        eng.uiCachedLayerAllocBytes = (allocInfo.SizeInBytes != UINT64_MAX && allocInfo.SizeInBytes != 0u)
            ? allocInfo.SizeInBytes
            : (static_cast<U64>(width) * height * 4ull);
        eng.uiCachedLayerWidth = width;
        eng.uiCachedLayerHeight = height;
        eng.uiCachedLayerState = D3D12_RESOURCE_STATE_RENDER_TARGET;
        eng.uiCachedLayerValid = false;
        eng.cachedSubpass1Digest = 0u;

        device->CreateRenderTargetView(
            eng.uiCachedLayerTex,
            nullptr,
            eng.uiCachedLayerRtvHeap->GetCPUDescriptorHandleForHeapStart());
        return true;
    }

    static void runUiEngineMainThreadMaintSweepLocked(
        FiredodoD3D12NativeCutoverState* optCutoverSt,
        NativeD3D12UiEngine& eng,
        U64 gcViewerFrame,
        std::array<U32, 8>& proactiveDrainTexNames,
        U32& proactiveDrainCount,
        double* outMaintScanMs) noexcept
    {
        U64 uiTexGpuBytes = 0u;
        constexpr U64 kUiTexGpuGcThresholdBytes = 256ull * 1024ull * 1024ull;
        constexpr U64 kUiTexGpuGcTargetBytes = 224ull * 1024ull * 1024ull;
        {
            const auto tMaint0 = (outMaintScanMs != nullptr)
                ? std::chrono::steady_clock::now()
                : std::chrono::steady_clock::time_point{};
            eng.lastMaintSweepFrame = gcViewerFrame;
            bool hasUnseenWorldCandidate = false;
            for (auto it = eng.texMap.begin(); it != eng.texMap.end();)
            {
                auto& entry = it->second;
                const bool ownerLiveInImageList =
                    (entry.owner != nullptr) &&
                    (LLImageGL::sImageList.find(const_cast<LLImageGL*>(entry.owner)) != LLImageGL::sImageList.end());
                const bool ownerOrphaned =
                    (entry.owner != nullptr) &&
                    !entry.isRttCopyTarget &&
                    (!ownerLiveInImageList || static_cast<U32>(entry.owner->getTexName()) != entry.texName);
                if (ownerOrphaned)
                {
                    if (entry.gpuTex)
                    {
                        deferUiObjectReleaseLocked(eng, entry.gpuTex);
                        entry.gpuTex = nullptr;
                    }
                    sFas18Telemetry.uiOrphanedTexEvictionsTotal.fetch_add(1u, std::memory_order_relaxed);
                    it = eng.texMap.erase(it);
                    continue;
                }
                if (ownerLiveInImageList)
                {
                    entry.ownerCategory = entry.owner->getCategory();
                }
                if (entry.gpuTex)
                {
                    uiTexGpuBytes += entry.gpuAllocBytes;
                }
                if ((entry.lastUiDrawFrame == 0u ||
                     (entry.ownerCategory == LLGLTexture::BOOST_UI && !entry.isLocalSkinFile)) &&
                    !entry.cpuBytes.empty() &&
                    entry.pendingSubRects.empty() &&
                    entry.owner != nullptr)
                {
                    hasUnseenWorldCandidate = true;
                }
                ++it;
            }

            const U64 curWorldTexCommitSerial = optCutoverSt->worldTexCommitSerialAtomic.load(std::memory_order_relaxed);
            const bool worldRoleScanIntervalReady =
                (eng.lastWorldRoleScanFrame == 0u) ||
                (gcViewerFrame < eng.lastWorldRoleScanFrame) ||
                ((gcViewerFrame - eng.lastWorldRoleScanFrame) >= 30u);
            const bool wantWorldRoleScan =
                worldRoleScanIntervalReady &&
                ((uiTexGpuBytes > kUiTexGpuGcThresholdBytes) ||
                 (hasUnseenWorldCandidate &&
                  (eng.texStageSerial != eng.lastWorldRoleScanStageSerial ||
                   curWorldTexCommitSerial != eng.lastWorldRoleScanWorldTexCommitSerial)));

            if (wantWorldRoleScan && gTextureList.isInitialized())
            {
                eng.lastWorldRoleScanFrame = gcViewerFrame;
                try
                {
                    struct WorldGlRoleInfo
                    {
                        U64 worldKey = 0u;
                        bool residentFullChannel = false;
                        bool isNonUiWorldRole = false;
                        bool isLocalSkinFile = false;
                    };
                    static thread_local std::unordered_set<const LLImageGL*> sCandidateUiOwners;
                    static thread_local std::unordered_map<const LLImageGL*, WorldGlRoleInfo> sWorldGlMap;
                    sCandidateUiOwners.clear();
                    sWorldGlMap.clear();
                    bool checkedResidency = true;
                    const bool overGpuThreshForRole = (uiTexGpuBytes > kUiTexGpuGcThresholdBytes);
                    for (const auto& kv : eng.texMap)
                    {
                        const auto& entry = kv.second;
                        if (entry.owner == nullptr) continue;
                        if (overGpuThreshForRole ||
                            !entry.isLocalSkinFile ||
                            entry.worldKey == 0u ||
                            (!entry.cpuBytes.empty() && entry.lastUiDrawFrame == 0u))
                        {
                            sCandidateUiOwners.insert(entry.owner);
                        }
                    }
                    if (!sCandidateUiOwners.empty())
                    {
                        for (const auto& fetchedPtr : gTextureList)
                        {
                            if (fetchedPtr.isNull()) continue;
                            const LLImageGL* glTex = fetchedPtr->getGLTexture();
                            if (!glTex || sCandidateUiOwners.find(glTex) == sCandidateUiOwners.end()) continue;
                            if (isLocalSkinViewerTexture(fetchedPtr.get()))
                            {
                                WorldGlRoleInfo skinInfo{};
                                skinInfo.isLocalSkinFile = true;
                                sWorldGlMap[glTex] = skinInfo;
                                continue;
                            }
                            if (isNativeUiLayoutTexture(fetchedPtr.get()) && !fetchedPtr->getUseMipMaps())
                            {
                                continue;
                            }
                            const U64 wKey = (fetchedPtr->getNativeCopyTextureResource() != 0u)
                                ? fetchedPtr->getNativeCopyTextureResource()
                                : static_cast<U64>(reinterpret_cast<std::uintptr_t>(fetchedPtr.get()));
                            WorldGlRoleInfo info{};
                            info.worldKey = wKey;
                            const S32 boostLvl = fetchedPtr.get()->getBoostLevel();
                            info.isNonUiWorldRole =
                                fetchedPtr->getUseMipMaps() ||
                                (boostLvl != LLGLTexture::BOOST_UI &&
                                 boostLvl != LLGLTexture::BOOST_HUD);
                            sWorldGlMap[glTex] = info;
                        }
                        // The render worker can evict and replace slots while the main thread seals UI.
                        // Hold the registry only for the lookups, and retry on the next sweep if busy.
                        {
                            std::unique_lock<std::mutex> registryLock(optCutoverSt->mutex, std::try_to_lock);
                            checkedResidency = registryLock.owns_lock();
                            if (checkedResidency)
                            {
                                for (auto& role : sWorldGlMap)
                                {
                                    auto& info = role.second;
                                    if (info.worldKey == 0u) continue;
                                    const auto itW = optCutoverSt->directPresentWorldTexKeyToSlotIdx.find(
                                        static_cast<std::uintptr_t>(info.worldKey));
                                    if (itW == optCutoverSt->directPresentWorldTexKeyToSlotIdx.end()) continue;
                                    const U32 wi = itW->second;
                                    info.residentFullChannel = wi < kDirectNativeWorldTexSlotCount &&
                                        optCutoverSt->directPresentWorldTexKey[wi] == info.worldKey &&
                                        optCutoverSt->directPresentWorldTexD3D12[wi] != nullptr &&
                                        optCutoverSt->directPresentWorldTexSubmittedExtent[wi] != 0u &&
                                        optCutoverSt->directPresentWorldTexResourceInSrvState[wi] &&
                                        optCutoverSt->directPresentWorldTexD3D12[wi]->GetDesc().Format != DXGI_FORMAT_BC5_UNORM;
                                }
                            }
                        }
                        if (!sWorldGlMap.empty())
                        {
                            for (auto& kv : eng.texMap)
                            {
                                auto& entry = kv.second;
                                if (entry.owner == nullptr) continue;
                                const auto itRole = sWorldGlMap.find(entry.owner);
                                if (itRole == sWorldGlMap.end()) continue;
                                if (itRole->second.isLocalSkinFile)
                                {
                                    entry.isLocalSkinFile = true;
                                    continue;
                                }
                                if (itRole->second.worldKey != 0u)
                                {
                                    entry.worldKey = itRole->second.worldKey;
                                }
                                entry.hasNonUiWorldRole = itRole->second.isNonUiWorldRole;
                                if (itRole->second.residentFullChannel)
                                {
                                    entry.allowCpuDrop = true;
                                    if (entry.lastUiDrawFrame == 0u &&
                                        !hasResidentWorldMediaBacking(entry) &&
                                        !entry.cpuBytes.empty() &&
                                        entry.pendingSubRects.empty())
                                    {
                                        (void)reclaimUiEntryCpuBytesLocked(entry);
                                        entry.dirty = false;
                                        entry.pendingUploadFence = 0u;
                                    }
                                }
                            }
                        }
                    }
                    if (checkedResidency)
                    {
                        eng.lastWorldRoleScanStageSerial = eng.texStageSerial;
                        eng.lastWorldRoleScanWorldTexCommitSerial = curWorldTexCommitSerial;
                    }
                }
                catch (...)
                {
                }
            }

            const bool periodicIdleUiGc = ((gcViewerFrame % 60u) == 0u);
            if (uiTexGpuBytes > kUiTexGpuGcThresholdBytes || periodicIdleUiGc)
            {
                std::unordered_set<U32> activeRttTexIds;
                for (const auto& rkv : eng.rttMap)
                {
                    if (rkv.second.colorTexId != 0u) activeRttTexIds.insert(rkv.second.colorTexId);
                    if (rkv.second.depthTexId != 0u) activeRttTexIds.insert(rkv.second.depthTexId);
                }

                struct UiGcCandidate
                {
                    U64 sortKey = 0u;
                    NativeUiTextureEntry* entry = nullptr;
                };
                std::vector<UiGcCandidate> gcCands;
                gcCands.reserve(eng.texMap.size());

                const bool overBudget = (uiTexGpuBytes > kUiTexGpuGcThresholdBytes);
                for (auto& kv : eng.texMap)
                {
                    auto& entry = kv.second;
                    if (!entry.gpuTex || entry.pendingUploadFence != 0u) continue;
                    if (entry.isRttCopyTarget || activeRttTexIds.find(entry.texName) != activeRttTexIds.end()) continue;

                    const bool neverDrawnInUi = (entry.lastUiDrawFrame == 0u);
                    const bool hasReloadBacking =
                        !entry.cpuBytes.empty() || entry.worldKey != 0u || entry.hasNonUiWorldRole;

                    if (neverDrawnInUi)
                    {
                        if (!hasReloadBacking && entry.cpuBytesDropped) continue;
                        if (gcViewerFrame <= entry.stagedFrame + 180u) continue;
                        gcCands.push_back({entry.stagedFrame, &entry});
                    }
                    else if (overBudget)
                    {
                        if (!hasReloadBacking && entry.cpuBytesDropped)
                        {
                            continue;
                        }
                        const U64 minIdle = hasReloadBacking ? 180u : 900u;
                        if (gcViewerFrame <= entry.lastUiDrawFrame + minIdle ||
                            gcViewerFrame <= entry.stagedFrame + minIdle)
                        {
                            continue;
                        }
                        const U64 key = (hasReloadBacking ? 0ull : (1ull << 62u)) | entry.lastUiDrawFrame;
                        gcCands.push_back({key, &entry});
                    }
                    else if (hasReloadBacking &&
                             !(eng.uiCachedLayerValid && eng.uiCacheLastFrameHit) &&
                             gcViewerFrame > entry.lastUiDrawFrame + 900u &&
                             gcViewerFrame > entry.stagedFrame + 900u)
                    {
                        gcCands.push_back({entry.lastUiDrawFrame, &entry});
                    }
                }

                std::sort(
                    gcCands.begin(),
                    gcCands.end(),
                    [](const UiGcCandidate& a, const UiGcCandidate& b) noexcept {
                        return a.sortKey < b.sortKey;
                    });

                for (const auto& cand : gcCands)
                {
                    auto& entry = *cand.entry;
                    const bool neverDrawnInUi = (entry.lastUiDrawFrame == 0u);
                    if (!neverDrawnInUi && overBudget && uiTexGpuBytes <= kUiTexGpuGcTargetBytes)
                    {
                        break;
                    }
                    const U64 freedBytes = entry.gpuAllocBytes;
                    deferUiObjectReleaseLocked(eng, entry.gpuTex);
                    entry.gpuTex = nullptr;
                    entry.gpuAllocBytes = 0u;
                    entry.gpuWidth = 0u;
                    entry.gpuHeight = 0u;
                    entry.gpuFormat = DXGI_FORMAT_UNKNOWN;
                    entry.gpuState = D3D12_RESOURCE_STATE_COMMON;
                    if (entry.cpuBytes.empty())
                    {
                        entry.hasValidContent = false;
                        entry.dirty = false;
                        entry.pendingSubRects.clear();
                    }
                    else
                    {
                        entry.dirty = true;
                    }
                    uiTexGpuBytes = (uiTexGpuBytes > freedBytes) ? (uiTexGpuBytes - freedBytes) : 0u;
                    sFas18Telemetry.uiOrphanedTexEvictionsTotal.fetch_add(1u, std::memory_order_relaxed);
                }
            }

            U64 proactivePlannedBytes = 0u;
            bool proactiveQueueFull = false;
            for (auto& kv : eng.texMap)
            {
                auto& entry = kv.second;
                if (entry.cpuBytes.empty() || !entry.hasValidContent || entry.pendingUploadFence != 0u)
                {
                    continue;
                }
                // Demand-only UI GPU upload: NEVER proactively upload textures that have never been drawn in UI/HUD
                // (e.g. avatar baked layers & world textures routed through LLImageGL::setImage).
                if (entry.lastUiDrawFrame == 0u)
                {
                    const bool unownedLegacyLut =
                        (entry.owner == nullptr && entry.ownerCategory < 0 && !entry.isRttCopyTarget);
                    const bool isNonUiStagingOnly =
                        entry.hasNonUiWorldRole ||
                        entry.worldKey != 0u ||
                        isDefinitelyNonUiOwnerCategory(entry.ownerCategory) ||
                        unownedLegacyLut;
                    if (isNonUiStagingOnly)
                    {
                        if (gcViewerFrame > entry.stagedFrame + 90u &&
                            !hasResidentWorldMediaBacking(entry) && entry.pendingSubRects.empty())
                        {
                            (void)reclaimUiEntryCpuBytesLocked(entry);
                            entry.hasValidContent = false;
                            entry.dirty = false;
                        }
                        continue;
                    }
                    if (entry.isLocalSkinFile ||
                        entry.isRttCopyTarget ||
                        gcViewerFrame <= entry.stagedFrame + 16u)
                    {
                        continue;
                    }
                }
                const bool needsGpuUpload =
                    entry.dirty ||
                    entry.gpuTex == nullptr ||
                    entry.gpuWidth != entry.width ||
                    entry.gpuHeight != entry.height ||
                    entry.gpuFormat != entry.dxgiFormat;
                if (!needsGpuUpload)
                {
                    const bool canSafelyDropCpu =
                        !entry.isRttCopyTarget &&
                        (firedodoIsNativeD3D12ZeroGlModeActive() ||
                         entry.isCompressed ||
                         (entry.allowCpuDrop && (entry.worldKey != 0u || entry.hasNonUiWorldRole)));
                    if (canSafelyDropCpu && entry.pendingSubRects.empty())
                    {
                        (void)reclaimUiEntryCpuBytesLocked(entry);
                    }
                    continue;
                }
                if (proactiveQueueFull)
                {
                    continue;
                }
                const U64 itemBytes = static_cast<U64>(entry.cpuBytes.size());
                if (proactiveDrainCount > 0u &&
                    (proactivePlannedBytes + itemBytes) > kMaxProactiveDrainBytesPerFrame)
                {
                    continue;
                }
                proactiveDrainTexNames[proactiveDrainCount++] = entry.texName;
                proactivePlannedBytes += itemBytes;
                if (proactiveDrainCount >= proactiveDrainTexNames.size() ||
                    proactivePlannedBytes >= kMaxProactiveDrainBytesPerFrame)
                {
                    proactiveQueueFull = true;
                }
            }
            eng.cachedUiTexGpuBytes = uiTexGpuBytes;
            if (outMaintScanMs != nullptr)
            {
                *outMaintScanMs = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - tMaint0).count();
            }
        }
    }

} // namespace

    bool sealUiEngineFrameToSlotMainThread(
        FiredodoD3D12NativeCutoverState* optCutoverSt,
        FiredodoRenderFramePacket& pkt) noexcept
    {
        auto& eng = uiEngine();
        std::lock_guard<std::mutex> lock(eng.mutex);

        const bool canDrainCpuBytes =
            (optCutoverSt != nullptr) &&
            (pkt.settings.zeroGlModeActive || firedodoIsNativeD3D12ZeroGlModeActive());
        const U64 gcViewerFrame = pkt.camera.viewerFrame;
        constexpr U64 kUiTexGpuGcThresholdBytes = 256ull * 1024ull * 1024ull;
        const bool runUiMaintSweep = canDrainCpuBytes && !eng.texMap.empty() &&
            ((eng.lastMaintSweepFrame == 0u) ||
             (gcViewerFrame < eng.lastMaintSweepFrame) ||
             ((gcViewerFrame - eng.lastMaintSweepFrame) >= 16u) ||
             ((eng.texStageSerial != eng.lastWorldRoleScanStageSerial) &&
              ((gcViewerFrame < eng.lastMaintSweepFrame) ||
               ((gcViewerFrame - eng.lastMaintSweepFrame) >= 8u))) ||
             (eng.cachedUiTexGpuBytes > kUiTexGpuGcThresholdBytes));

        pkt.proactiveDrainTexNames.fill(0u);
        pkt.proactiveDrainCount = 0u;
        pkt.mainMaintScanMs = 0.0;
        if (runUiMaintSweep)
        {
            runUiEngineMainThreadMaintSweepLocked(
                optCutoverSt,
                eng,
                gcViewerFrame,
                pkt.proactiveDrainTexNames,
                pkt.proactiveDrainCount,
                &pkt.mainMaintScanMs);
        }
        pkt.maintSweepRanOnMainThread = true;

        CutoverUiEngineFrameSlot& uiSlot = cutoverUiEngineSlots()[pkt.slotIndex & 1u];
        uiSlot.frameVertices.swap(eng.frameVertices);
        eng.frameVertices.clear();
        uiSlot.frameCommands.swap(eng.frameCommands);
        eng.frameCommands.clear();
        uiSlot.frame3DVertices.swap(eng.frame3DVertices);
        eng.frame3DVertices.clear();
        uiSlot.frame3DPayloads.swap(eng.frame3DPayloads);
        eng.frame3DPayloads.clear();
        uiSlot.rtt3DClearedTargets = eng.rtt3DClearedTargets;
        uiSlot.rttSkinPalette = eng.rttSkinPalette;

        uiSlot.rttSkinMatrixCount = eng.rttSkinMatrixCount;
        uiSlot.rttSkinFloatsPerMatrix = eng.rttSkinFloatsPerMatrix;
        uiSlot.rttSkinUseWeight4 = eng.rttSkinUseWeight4;
        uiSlot.rttSkinShowHeatmap = eng.rttSkinShowHeatmap;
        uiSlot.rtt3DPreviewActive = eng.rtt3DPreviewActive;
        uiSlot.rtt3DPreviewDepth = eng.rtt3DPreviewDepth;
        uiSlot.rtt3DParams = eng.rtt3DParams;
        uiSlot.rttGltfActive = eng.rttGltfActive;
        uiSlot.rttGltfDesc = eng.rttGltfDesc;
        uiSlot.frameSubpass1FastSkipped = eng.frameSubpass1FastSkipped;
        if (!eng.frameSubpass1FastSkipped && !uiSlot.frameCommands.empty())
        {
            ++eng.uiSubpass1SealedFullEpoch;
            uiSlot.subpass1FullEpoch = eng.uiSubpass1SealedFullEpoch;
        }
        else
        {
            uiSlot.subpass1FullEpoch = 0u;
        }
        uiSlot.valid = true;

        eng.frameSubpass1FastSkipped = false;
        pkt.ui.batchCount = uiSlot.frameCommands.size();
        pkt.ui.vertexCount = uiSlot.frameVertices.size();
        return true;
    }

namespace
{

    static U32 replayNativeD3D12UiEngineCoreLocked(
        FiredodoD3D12NativeCutoverState* optCutoverSt,
        NativeD3D12UiEngine& eng,
        ID3D12Device* device,
        ID3D12GraphicsCommandList* cmdList,
        U32 slot,
        U32 mainWidth,
        U32 mainHeight,
        DXGI_FORMAT mainRtvFormat,
        D3D12_CPU_DESCRIPTOR_HANDLE mainRtv,
        const D3D12_CPU_DESCRIPTOR_HANDLE* optMainDsv,
        bool mainReverseZ,
        bool mainTargetIsPremultUiLayer = false,
        double* outMaintScanMs = nullptr) noexcept
    {
        const U32 safeSlot = slot % NativeD3D12UiEngine::kSlotCount;
        const bool fastSkippedThisFrame = eng.frameSubpass1FastSkipped;
        struct ResetFastSkipGuard
        {
            NativeD3D12UiEngine& e;
            ~ResetFastSkipGuard() noexcept { e.frameSubpass1FastSkipped = false; }
        } const resetFastSkipGuard{eng};
        firedodoUiCoreSetReversePainterDemotions(0u, false);
        if (!fastSkippedThisFrame)
        {
            eng.lastCommittedSubpass1Demotions = 0u;
            eng.lastCommittedDemotedCmdIndices.clear();
        }
        if (optCutoverSt != nullptr)
        {
            sFas18Telemetry.hudAttachmentDrawsLastFrame.store(0u, std::memory_order_relaxed);
        }
        if (!device || !cmdList || mainWidth == 0u || mainHeight == 0u)
        {
            eng.frameVertices.clear();
            eng.frameCommands.clear();
            return 0u;
        }

        const bool canDrainCpuBytes =
            (optCutoverSt != nullptr) &&
            ((tActiveRenderFramePacket != nullptr)
                ? tActiveRenderFramePacket->settings.zeroGlModeActive
                : firedodoIsNativeD3D12ZeroGlModeActive());
        std::array<U32, 8> proactiveDrainTexNames{};
        U32 proactiveDrainCount = 0u;
        if (tActiveRenderFramePacket != nullptr && tActiveRenderFramePacket->maintSweepRanOnMainThread)
        {
            proactiveDrainTexNames = tActiveRenderFramePacket->proactiveDrainTexNames;
            proactiveDrainCount = tActiveRenderFramePacket->proactiveDrainCount;
            if (outMaintScanMs != nullptr)
            {
                *outMaintScanMs = tActiveRenderFramePacket->mainMaintScanMs;
            }
        }
        else
        {
            const U64 gcViewerFrame = firedodoUiCoreActiveViewerFrameCount64();
            constexpr U64 kUiTexGpuGcThresholdBytes = 256ull * 1024ull * 1024ull;
            const bool runUiMaintSweep = canDrainCpuBytes && !eng.texMap.empty() &&
                ((eng.lastMaintSweepFrame == 0u) ||
                 (gcViewerFrame < eng.lastMaintSweepFrame) ||
                 ((gcViewerFrame - eng.lastMaintSweepFrame) >= 16u) ||
                 ((eng.texStageSerial != eng.lastWorldRoleScanStageSerial) &&
                  ((gcViewerFrame < eng.lastMaintSweepFrame) ||
                   ((gcViewerFrame - eng.lastMaintSweepFrame) >= 8u))) ||
                 (eng.cachedUiTexGpuBytes > kUiTexGpuGcThresholdBytes));
            if (runUiMaintSweep)
            {
                runUiEngineMainThreadMaintSweepLocked(
                    optCutoverSt,
                    eng,
                    gcViewerFrame,
                    proactiveDrainTexNames,
                    proactiveDrainCount,
                    outMaintScanMs);
            }
        }

        if (eng.frameCommands.empty() &&
            !fastSkippedThisFrame &&
            proactiveDrainCount == 0u &&
            eng.pendingRetireThisSubmission.empty())
        {
            eng.uiCachedLayerValid = false;
            eng.cachedSubpass1Digest = 0u;
            eng.pendingReplaySubpass1FullEpoch = 0u;
            eng.lastCommittedSubpass1Demotions = 0u;
            eng.lastCommittedDemotedCmdIndices.clear();
            updateUiUploadBufferIdleShrinkLocked(
                eng, device, 0u, eng.texUploadArena[safeSlot], eng.texUploadCap[safeSlot], eng.texUploadIdleFrames[safeSlot]);
            updateUiUploadBufferIdleShrinkLocked(
                eng, device, 0u, eng.vbUpload[safeSlot], eng.vbUploadCap[safeSlot], eng.vbUploadIdleFrames[safeSlot]);
            updateUiUploadBufferIdleShrinkLocked(
                eng, device, 0u, eng.vb3DUpload[safeSlot], eng.vb3DUploadCap[safeSlot], eng.vb3DUploadIdleFrames[safeSlot]);
            eng.frameVertices.clear();
            eng.frame3DVertices.clear();
            eng.frame3DPayloads.clear();
            if (optCutoverSt != nullptr)
            {
                firedodoUiCoreSetRtt3DPreviewDraws(0u, 0u, 0u);
            }
            return 0u;
        }
        if (!ensureNativeUiShadersAndRootSigLocked(eng, device))
        {
            eng.frameVertices.clear();
            eng.frame3DVertices.clear();
            eng.frame3DPayloads.clear();
            eng.frameCommands.clear();
            return 0u;
        }

        eng.pendingReplayTexMutations.clear();
        eng.pendingReplayRttMutations.clear();
        eng.pendingReplayTouchedUiCache = false;
        eng.pendingReplayUiCacheValidAfter = false;
        eng.pendingReplayUiCacheDigestAfter = 0u;
        eng.pendingReplaySubpass1FullEpoch = 0u;
        eng.hasUnsubmittedReplay = false;
        eng.pendingReplayCanDropCpuBytes = canDrainCpuBytes;

        auto snapshotTexBeforeTransition = [&](NativeUiTextureEntry& e, bool fullUploaded, std::size_t subRectsUploaded, U64 maxSubRectSerial = 0u) noexcept {
            for (auto& m : eng.pendingReplayTexMutations)
            {
                if (m.texName == e.texName)
                {
                    if (fullUploaded) m.uploadedFullImage = true;
                    if (subRectsUploaded > m.uploadedSubRectCount) m.uploadedSubRectCount = subRectsUploaded;
                    if (maxSubRectSerial > m.uploadedMaxSubRectSerial) m.uploadedMaxSubRectSerial = maxSubRectSerial;
                    m.uploadedRevision = e.revision;
                    return;
                }
            }
            try
            {
                NativeD3D12UiEngine::PendingReplayTexMutation m{};
                m.texName = e.texName;
                m.gpuTex = e.gpuTex;
                m.prevGpuState = e.gpuState;
                m.uploadedFullImage = fullUploaded;
                m.uploadedSubRectCount = subRectsUploaded;
                m.uploadedMaxSubRectSerial = maxSubRectSerial;
                m.uploadedRevision = e.revision;
                eng.pendingReplayTexMutations.push_back(m);
            }
            catch (...)
            {
            }
        };

        auto snapshotRttBeforeTransition = [&](const LLRenderTarget* target, NativeUiRttEntry& r) noexcept {
            for (const auto& m : eng.pendingReplayRttMutations)
            {
                if (m.target == target) return;
            }
            try
            {
                NativeD3D12UiEngine::PendingReplayRttMutation m{};
                m.target = target;
                m.colorTex = r.colorTex;
                m.prevColorState = r.colorState;
                m.depthTex = r.depthTex;
                m.prevDepthState = r.depthState;
                eng.pendingReplayRttMutations.push_back(m);
            }
            catch (...)
            {
            }
        };

        // 1. Pre-scan commands to ensure RTTs and plan full/sub-rect texture uploads.
        struct PlannedSubRectUpload
        {
            std::size_t subIdx = 0u;
            U64 serial = 0u;
            U32 dstX = 0u;
            U32 dstY = 0u;
            U32 w = 0u;
            U32 h = 0u;
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
            UINT numRows = 0u;
            UINT64 rowSizeBytes = 0u;
        };
        struct PendingTexUploadPlan
        {
            NativeUiTextureEntry* entry = nullptr;
            bool uploadFullImage = false;
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT fullFootprint{};
            UINT fullNumRows = 0u;
            UINT64 fullRowSizeBytes = 0u;
            std::vector<PlannedSubRectUpload> subRects;
        };
        std::vector<PendingTexUploadPlan> uploadPlans;
        std::unordered_set<U32> plannedTexNames;
        U64 totalTexUploadBytes = 0u;

        auto planDirtyTextureIfNeeded = [&](U32 texName) {
            if (texName == 0u || plannedTexNames.find(texName) != plannedTexNames.end()) return;
            const auto it = eng.texMap.find(texName);
            if (it == eng.texMap.end()) return;
            auto& entry = it->second;
            if (!entry.hasValidContent) return;

            const bool needsGpuRealloc =
                !entry.gpuTex ||
                entry.gpuWidth != entry.width ||
                entry.gpuHeight != entry.height ||
                entry.gpuFormat != entry.dxgiFormat;
            const bool wantFullUpload = (needsGpuRealloc || entry.dirty) && !entry.cpuBytes.empty();
            const bool wantSubUploads =
                !wantFullUpload &&
                !needsGpuRealloc &&
                !entry.isCompressed &&
                entry.gpuFormat == DXGI_FORMAT_R8G8B8A8_UNORM &&
                !entry.pendingSubRects.empty();
            if (!wantFullUpload && !wantSubUploads) return;

            if (wantFullUpload)
            {
                if (!ensureUiTextureGpuAllocationLocked(eng, device, entry, D3D12_RESOURCE_STATE_COPY_DEST)) return;
            }

            PendingTexUploadPlan plan{};
            plan.entry = &entry;
            if (wantFullUpload)
            {
                totalTexUploadBytes = (totalTexUploadBytes + 511ull) & ~511ull;
                const D3D12_RESOURCE_DESC desc = entry.gpuTex->GetDesc();
                UINT64 reqBytes = 0u;
                device->GetCopyableFootprints(
                    &desc,
                    0u,
                    1u,
                    totalTexUploadBytes,
                    &plan.fullFootprint,
                    &plan.fullNumRows,
                    &plan.fullRowSizeBytes,
                    &reqBytes);
                totalTexUploadBytes += reqBytes;
                plan.uploadFullImage = true;
            }
            if (!entry.isCompressed && entry.gpuFormat == DXGI_FORMAT_R8G8B8A8_UNORM && !entry.pendingSubRects.empty())
            {
                try
                {
                    plan.subRects.reserve(entry.pendingSubRects.size());
                    for (std::size_t si = 0u; si < entry.pendingSubRects.size(); ++si)
                    {
                        const auto& sub = entry.pendingSubRects[si];
                        if (sub.w == 0u || sub.h == 0u ||
                            sub.x + sub.w > entry.width || sub.y + sub.h > entry.height ||
                            sub.rgba.size() < static_cast<std::size_t>(sub.w) * sub.h * 4u)
                        {
                            continue;
                        }
                        totalTexUploadBytes = (totalTexUploadBytes + 511ull) & ~511ull;
                        D3D12_RESOURCE_DESC subDesc{};
                        subDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                        subDesc.Width = sub.w;
                        subDesc.Height = sub.h;
                        subDesc.DepthOrArraySize = 1u;
                        subDesc.MipLevels = 1u;
                        subDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                        subDesc.SampleDesc.Count = 1u;
                        PlannedSubRectUpload sp{};
                        sp.subIdx = si;
                        sp.serial = sub.serial;
                        sp.dstX = sub.x;
                        sp.dstY = sub.y;
                        sp.w = sub.w;
                        sp.h = sub.h;
                        UINT64 subReqBytes = 0u;
                        device->GetCopyableFootprints(
                            &subDesc,
                            0u,
                            1u,
                            totalTexUploadBytes,
                            &sp.footprint,
                            &sp.numRows,
                            &sp.rowSizeBytes,
                            &subReqBytes);
                        totalTexUploadBytes += subReqBytes;
                        plan.subRects.push_back(sp);
                    }
                }
                catch (...)
                {
                    return;
                }
            }
            if (!plan.uploadFullImage && plan.subRects.empty()) return;
            uploadPlans.push_back(std::move(plan));
            plannedTexNames.insert(texName);
        };

        for (const auto& cmd : eng.frameCommands)
        {
            if (cmd.boundRtt)
            {
                const auto itRtt = eng.rttMap.find(cmd.boundRtt);
                if (itRtt != eng.rttMap.end())
                {
                    const float* initCol = (cmd.kind == NativeUiCmdKind::RttClear && cmd.clearColor) ? cmd.clearRgba : nullptr;
                    const float clampedDepth = std::clamp(cmd.clearDepthVal, 0.0f, 1.0f);
                    const float* initDep = (cmd.kind == NativeUiCmdKind::RttClear && cmd.clearDepth) ? &clampedDepth : nullptr;
                    if (!ensureRttGpuResourcesLocked(eng, device, itRtt->second, initCol, initDep))
                    {
                        releaseRttGpuResourcesLocked(eng, itRtt->second);
                    }
                }
            }
            if (cmd.kind == NativeUiCmdKind::RttCopyToTexture)
            {
                const auto itDst = eng.texMap.find(cmd.dstTexName);
                if (itDst != eng.texMap.end())
                {
                    if ((itDst->second.dirty && !itDst->second.cpuBytes.empty()) || !itDst->second.pendingSubRects.empty())
                    {
                        planDirtyTextureIfNeeded(cmd.dstTexName);
                    }
                    else if (!itDst->second.isCompressed &&
                             (itDst->second.dxgiFormat == DXGI_FORMAT_R8G8B8A8_UNORM ||
                              itDst->second.dxgiFormat == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ||
                              itDst->second.dxgiFormat == DXGI_FORMAT_R8G8B8A8_TYPELESS))
                    {
                        (void)ensureUiTextureGpuAllocationLocked(eng, device, itDst->second, D3D12_RESOURCE_STATE_COPY_DEST);
                    }
                }
            }
            else if (cmd.kind == NativeUiCmdKind::UiDraw)
            {
                if (cmd.isRtt3DPreview)
                {
                    if (cmd.rtt3DPayloadIndex < eng.frame3DPayloads.size())
                    {
                        for (const auto& ref : eng.frame3DPayloads[cmd.rtt3DPayloadIndex].pbrTex)
                        {
                            if (!ref.present || ref.texName == 0u) continue;
                            planDirtyTextureIfNeeded(ref.texName);
                            if (eng.texMap.find(ref.texName) == eng.texMap.end())
                            {
                                for (auto& kv : eng.rttMap)
                                {
                                    if ((kv.second.colorTexId != 0u && kv.second.colorTexId == ref.texName) ||
                                        (kv.second.depthTexId != 0u && kv.second.depthTexId == ref.texName))
                                    {
                                        if (!ensureRttGpuResourcesLocked(eng, device, kv.second))
                                        {
                                            releaseRttGpuResourcesLocked(eng, kv.second);
                                        }
                                        break;
                                    }
                                }
                            }
                        }
                    }
                }
                else if (cmd.tex0OwnerRenderTarget)
                {
                    const auto itRtt = eng.rttMap.find(cmd.tex0OwnerRenderTarget);
                    if (itRtt != eng.rttMap.end())
                    {
                        if (!ensureRttGpuResourcesLocked(eng, device, itRtt->second))
                        {
                            releaseRttGpuResourcesLocked(eng, itRtt->second);
                        }
                    }
                }
                else if (cmd.tex0Name != 0u)
                {
                    if (cmd.tex0IsLocalSkinFile)
                    {
                        const auto itSkin = eng.texMap.find(cmd.tex0Name);
                        if (itSkin != eng.texMap.end())
                        {
                            itSkin->second.isLocalSkinFile = true;
                        }
                    }
                    planDirtyTextureIfNeeded(cmd.tex0Name);
                    if (eng.texMap.find(cmd.tex0Name) == eng.texMap.end())
                    {
                        for (auto& kv : eng.rttMap)
                        {
                            if ((kv.second.colorTexId != 0u && kv.second.colorTexId == cmd.tex0Name) ||
                                (kv.second.depthTexId != 0u && kv.second.depthTexId == cmd.tex0Name))
                            {
                                if (!ensureRttGpuResourcesLocked(eng, device, kv.second))
                                {
                                    releaseRttGpuResourcesLocked(eng, kv.second);
                                }
                                break;
                            }
                        }
                    }
                }
            }
        }
        for (U32 di = 0u; di < proactiveDrainCount; ++di)
        {
            planDirtyTextureIfNeeded(proactiveDrainTexNames[di]);
        }

        // 1a. Etapp 2.3 + Fas 17 Lager A: Exact Reverse-Painter Occlusion Demotion +
        // Stable 3-Subpass Partition (0 -> 1 -> 2) + Contiguous Vertex Compaction.
        // Guarantees 100% mathematically watertight Painter's Algorithm Z-order on mainRtv:
        // no pair (i < j) with B_i intersect B_j != empty can ever remain (effSub[i] == 2, effSub[j] == 1).
        if (eng.frameCommands.size() > 1u)
        {
            const std::size_t totalCmds = eng.frameCommands.size();
            const std::size_t origVertTotal = eng.frameVertices.size();
            std::size_t firstSub2Idx = totalCmds;
            std::size_t lastSub1Idx = 0u;
            bool hasAnySub1 = false;

            for (std::size_t ci = 0u; ci < totalCmds; ++ci)
            {
                auto& c = eng.frameCommands[ci];
                U8 effSub = (c.subpass <= 2u) ? c.subpass : 2u;
                if (c.boundRtt != nullptr ||
                    c.kind == NativeUiCmdKind::RttClear ||
                    c.kind == NativeUiCmdKind::RttCopyToTexture ||
                    (c.kind == NativeUiCmdKind::MainClear && effSub == 1u))
                {
                    effSub = 0u;
                }
                c.subpass = effSub;
                if (effSub == 2u && firstSub2Idx == totalCmds)
                {
                    firstSub2Idx = ci;
                }
                else if (effSub == 1u)
                {
                    lastSub1Idx = ci;
                    hasAnySub1 = true;
                }
            }

            // Fas 17 Lager A: Exact Reverse-Painter Occlusion Demotion over [firstSub2Idx .. lastSub1Idx].
            // Zero work (0 ns) when all Subpass 2 commands already follow lastSub1Idx.
            if (hasAnySub1 && firstSub2Idx < lastSub1Idx)
            {
                const S32 mainW32 = static_cast<S32>(std::min<U32>(mainWidth, 0x3FFFFFFFu));
                const S32 mainH32 = static_cast<S32>(std::min<U32>(mainHeight, 0x3FFFFFFFu));
                const U64 mainW64 = static_cast<U64>(std::max<S32>(1, mainW32));
                const U64 mainH64 = static_cast<U64>(std::max<S32>(1, mainH32));

                auto computeMainScreenRect = [&](const NativeUiCommand& c) noexcept -> std::array<S32, 4> {
                    if (c.boundRtt != nullptr)
                    {
                        return {0, 0, 0, 0};
                    }
                    if (c.kind == NativeUiCmdKind::MainClear)
                    {
                        if (c.clearColor)
                        {
                            return {0, 0, mainW32, mainH32};
                        }
                        return {0, 0, 0, 0};
                    }
                    if (c.kind != NativeUiCmdKind::UiDraw ||
                        c.expandedVertexCount == 0u ||
                        static_cast<std::size_t>(c.firstExpandedVertex) + c.expandedVertexCount > origVertTotal)
                    {
                        return {0, 0, 0, 0};
                    }

                    S32 scLeft = 0;
                    S32 scTop = 0;
                    S32 scRight = mainW32;
                    S32 scBottom = mainH32;
                    if (c.scissorEnabled)
                    {
                        if (c.scissorBox[2] <= 0 || c.scissorBox[3] <= 0)
                        {
                            return {0, 0, 0, 0};
                        }
                        const auto clampCoord = [](S64 v, S32 lim) noexcept -> S32 {
                            return static_cast<S32>(std::clamp<S64>(v, 0, static_cast<S64>(lim)));
                        };
                        const S64 sx = c.scissorBox[0];
                        const S64 sy = c.scissorBox[1];
                        const S64 sw = c.scissorBox[2];
                        const S64 sh = c.scissorBox[3];
                        scLeft = clampCoord(sx, mainW32);
                        scTop = clampCoord(static_cast<S64>(mainH32) - sy - sh, mainH32);
                        scRight = clampCoord(sx + sw, mainW32);
                        scBottom = clampCoord(static_cast<S64>(mainH32) - sy, mainH32);
                        if (scRight <= scLeft || scBottom <= scTop)
                        {
                            return {0, 0, 0, 0};
                        }
                    }

                    float vpX = 0.0f;
                    float vpY = 0.0f;
                    float vpW = static_cast<float>(mainW32);
                    float vpH = static_cast<float>(mainH32);
                    if (c.hasCustomViewport && c.viewportBox[2] > 0 && c.viewportBox[3] > 0)
                    {
                        vpX = static_cast<float>(c.viewportBox[0]);
                        vpY = static_cast<float>(mainH32 - c.viewportBox[1] - c.viewportBox[3]);
                        vpW = static_cast<float>(c.viewportBox[2]);
                        vpH = static_cast<float>(c.viewportBox[3]);
                    }

                    const S32 vpLeft = std::clamp<S32>(static_cast<S32>(std::floor(vpX)), 0, mainW32);
                    const S32 vpTop = std::clamp<S32>(static_cast<S32>(std::floor(vpY)), 0, mainH32);
                    const S32 vpRight = std::clamp<S32>(static_cast<S32>(std::ceil(vpX + vpW)), 0, mainW32);
                    const S32 vpBottom = std::clamp<S32>(static_cast<S32>(std::ceil(vpY + vpH)), 0, mainH32);
                    scLeft = std::max(scLeft, vpLeft);
                    scTop = std::max(scTop, vpTop);
                    scRight = std::min(scRight, vpRight);
                    scBottom = std::min(scBottom, vpBottom);
                    if (scRight <= scLeft || scBottom <= scTop)
                    {
                        return {0, 0, 0, 0};
                    }

                    const float* const m = c.mvp;
                    const NativeUiVertex* const verts = eng.frameVertices.data() + c.firstExpandedVertex;
                    const U32 vCount = c.expandedVertexCount;
                    float minSx = 1e30f;
                    float minSy = 1e30f;
                    float maxSx = -1e30f;
                    float maxSy = -1e30f;
                    bool anyPosW = false;
                    bool anyNonPosW = false;

                    for (U32 vi = 0u; vi < vCount; ++vi)
                    {
                        const float px = verts[vi].pos[0];
                        const float py = verts[vi].pos[1];
                        const float pz = verts[vi].pos[2];
                        const float clipX = px * m[0] + py * m[4] + pz * m[8]  + m[12];
                        const float clipY = px * m[1] + py * m[5] + pz * m[9]  + m[13];
                        const float clipW = px * m[3] + py * m[7] + pz * m[11] + m[15];
                        if (!std::isfinite(clipX) || !std::isfinite(clipY) || !std::isfinite(clipW))
                        {
                            continue;
                        }
                        if (clipW <= 1e-6f)
                        {
                            anyNonPosW = true;
                            continue;
                        }
                        anyPosW = true;
                        const float invW = 1.0f / clipW;
                        const float ndcX = clipX * invW;
                        const float ndcY = clipY * invW;
                        const float sx = vpX + (ndcX * 0.5f + 0.5f) * vpW;
                        const float sy = vpY + (0.5f - ndcY * 0.5f) * vpH;
                        if (sx < minSx) minSx = sx;
                        if (sx > maxSx) maxSx = sx;
                        if (sy < minSy) minSy = sy;
                        if (sy > maxSy) maxSy = sy;
                    }

                    if (!anyPosW)
                    {
                        return {0, 0, 0, 0};
                    }
                    if (anyNonPosW)
                    {
                        // Conservative near-plane straddle fallback: bound by active viewport & scissor
                        return {scLeft, scTop, scRight, scBottom};
                    }

                    const float limW = static_cast<float>(mainW32);
                    const float limH = static_cast<float>(mainH32);
                    const float clMinX = std::clamp(minSx - 1.0f, 0.0f, limW);
                    const float clMaxX = std::clamp(maxSx + 1.0f, 0.0f, limW);
                    const float clMinY = std::clamp(minSy - 1.0f, 0.0f, limH);
                    const float clMaxY = std::clamp(maxSy + 1.0f, 0.0f, limH);

                    const S32 left = std::max(scLeft, static_cast<S32>(std::floor(clMinX)));
                    const S32 top = std::max(scTop, static_cast<S32>(std::floor(clMinY)));
                    const S32 right = std::min(scRight, static_cast<S32>(std::ceil(clMaxX)));
                    const S32 bottom = std::min(scBottom, static_cast<S32>(std::ceil(clMaxY)));
                    if (right <= left || bottom <= top)
                    {
                        return {0, 0, 0, 0};
                    }
                    return {left, top, right, bottom};
                };

                auto computeTileSpan = [&](
                    const std::array<S32, 4>& r,
                    U32& outTy0,
                    U32& outTy1,
                    std::uint64_t& outXMask) noexcept
                {
                    const U32 tx0 = static_cast<U32>(
                        std::min<U64>(63ull, (static_cast<U64>(r[0]) * 64ull) / mainW64));
                    const U32 tx1 = static_cast<U32>(
                        std::min<U64>(63ull, (static_cast<U64>(r[2] - 1) * 64ull) / mainW64));
                    outTy0 = static_cast<U32>(
                        std::min<U64>(63ull, (static_cast<U64>(r[1]) * 64ull) / mainH64));
                    outTy1 = static_cast<U32>(
                        std::min<U64>(63ull, (static_cast<U64>(r[3] - 1) * 64ull) / mainH64));
                    const std::uint64_t hiMask =
                        (tx1 >= 63u) ? ~std::uint64_t{0} : ((std::uint64_t{1} << (tx1 + 1u)) - 1u);
                    outXMask = hiMask & (~std::uint64_t{0} << tx0);
                };

                try
                {
                    std::uint64_t frontSub1Tiles[64]{};
                    static std::vector<std::array<S32, 4>> sFrontSub1Rects;
                    sFrontSub1Rects.clear();
                    if (sFrontSub1Rects.capacity() < 256u)
                    {
                        sFrontSub1Rects.reserve(256u);
                    }

                    auto insertFrontSub1 = [&](
                        const std::array<S32, 4>& r,
                        U32 ty0,
                        U32 ty1,
                        std::uint64_t xMask)
                    {
                        for (U32 ty = ty0; ty <= ty1; ++ty)
                        {
                            frontSub1Tiles[ty] |= xMask;
                        }
                        if (!sFrontSub1Rects.empty())
                        {
                            const auto& back = sFrontSub1Rects.back();
                            if (r[0] >= back[0] && r[1] >= back[1] && r[2] <= back[2] && r[3] <= back[3])
                            {
                                return;
                            }
                        }
                        sFrontSub1Rects.push_back(r);
                    };

                    U32 demotedThisFrame = 0u;
                    for (std::size_t revIdx = lastSub1Idx + 1u; revIdx > firstSub2Idx; --revIdx)
                    {
                        const std::size_t ci = revIdx - 1u;
                        auto& cmd = eng.frameCommands[ci];
                        const U8 effSub = cmd.subpass;
                        if (effSub != 1u && effSub != 2u)
                        {
                            continue;
                        }
                        const std::array<S32, 4> rect = computeMainScreenRect(cmd);
                        if (rect[0] >= rect[2] || rect[1] >= rect[3])
                        {
                            continue;
                        }
                        U32 ty0 = 0u, ty1 = 0u;
                        std::uint64_t xMask = 0u;
                        computeTileSpan(rect, ty0, ty1, xMask);

                        if (effSub == 1u)
                        {
                            insertFrontSub1(rect, ty0, ty1, xMask);
                        }
                        else
                        {
                            bool tileHit = false;
                            for (U32 ty = ty0; ty <= ty1; ++ty)
                            {
                                if ((frontSub1Tiles[ty] & xMask) != 0u)
                                {
                                    tileHit = true;
                                    break;
                                }
                            }
                            if (tileHit)
                            {
                                bool exactOverlap = false;
                                for (std::size_t ri = sFrontSub1Rects.size(); ri > 0u; --ri)
                                {
                                    const auto& b = sFrontSub1Rects[ri - 1u];
                                    if (rect[0] < b[2] && rect[2] > b[0] &&
                                        rect[1] < b[3] && rect[3] > b[1])
                                    {
                                        exactOverlap = true;
                                        break;
                                    }
                                }
                                if (exactOverlap)
                                {
                                    cmd.subpass = 1u;
                                    ++demotedThisFrame;
                                    eng.lastCommittedDemotedCmdIndices.push_back(static_cast<U32>(ci));
                                    insertFrontSub1(rect, ty0, ty1, xMask);
                                }
                            }
                        }
                    }

                    eng.lastCommittedSubpass1Demotions = demotedThisFrame;
                    if (demotedThisFrame > 0u)
                    {
                        firedodoUiCoreSetReversePainterDemotions(demotedThisFrame, true);
                    }
                }
                catch (...)
                {
                }
            }

            bool needsSubpassPartition = false;
            U8 prevSub = 0u;
            U32 expectedVert = 0u;
            std::size_t cmdBucketCount[3] = {0u, 0u, 0u};
            U32 vertBucketCount[3] = {0u, 0u, 0u};

            for (const auto& c : eng.frameCommands)
            {
                const U8 effSub = (c.subpass <= 2u) ? c.subpass : 2u;
                if (effSub < prevSub)
                {
                    needsSubpassPartition = true;
                }
                prevSub = effSub;
                ++cmdBucketCount[effSub];

                if (c.expandedVertexCount > 0u &&
                    static_cast<std::size_t>(c.firstExpandedVertex) + c.expandedVertexCount <= origVertTotal)
                {
                    if (c.firstExpandedVertex != expectedVert)
                    {
                        needsSubpassPartition = true;
                    }
                    expectedVert = c.firstExpandedVertex + c.expandedVertexCount;
                    vertBucketCount[effSub] += c.expandedVertexCount;
                }
            }

            if (needsSubpassPartition && cmdBucketCount[1] > 0u)
            {
                try
                {
                    static std::vector<NativeUiCommand> sPartitionCmdScratch;
                    static std::vector<NativeUiVertex> sPartitionVertScratch;
                    const std::size_t totalCmds = eng.frameCommands.size();
                    const U32 totalPartitionVerts =
                        vertBucketCount[0] + vertBucketCount[1] + vertBucketCount[2];

                    sPartitionCmdScratch.resize(totalCmds);
                    sPartitionVertScratch.resize(totalPartitionVerts);

                    std::size_t cmdWrite[3] = {
                        0u,
                        cmdBucketCount[0],
                        cmdBucketCount[0] + cmdBucketCount[1]};
                    U32 vertWrite[3] = {
                        0u,
                        vertBucketCount[0],
                        vertBucketCount[0] + vertBucketCount[1]};

                    for (const auto& srcCmd : eng.frameCommands)
                    {
                        const U8 b = (srcCmd.subpass <= 2u) ? srcCmd.subpass : 2u;
                        NativeUiCommand dstCmd = srcCmd;
                        if (dstCmd.expandedVertexCount > 0u &&
                            static_cast<std::size_t>(dstCmd.firstExpandedVertex) + dstCmd.expandedVertexCount <= origVertTotal)
                        {
                            std::memcpy(
                                sPartitionVertScratch.data() + vertWrite[b],
                                eng.frameVertices.data() + dstCmd.firstExpandedVertex,
                                static_cast<std::size_t>(dstCmd.expandedVertexCount) * sizeof(NativeUiVertex));
                            dstCmd.firstExpandedVertex = vertWrite[b];
                            vertWrite[b] += dstCmd.expandedVertexCount;
                        }
                        else
                        {
                            dstCmd.firstExpandedVertex = vertWrite[b];
                            dstCmd.expandedVertexCount = 0u;
                        }
                        sPartitionCmdScratch[cmdWrite[b]++] = dstCmd;
                    }

                    eng.frameCommands.swap(sPartitionCmdScratch);
                    eng.frameVertices.swap(sPartitionVertScratch);
                    if (sPartitionVertScratch.capacity() > 262144u && totalPartitionVerts < 32768u)
                    {
                        std::vector<NativeUiVertex>().swap(sPartitionVertScratch);
                    }
                }
                catch (...)
                {
                }
            }
        }

        // 1b. Phase 11 Domain 3A: 3-Subpass XXH3_64 Premultiplied UI Render-Target Cache Analysis.
        const U32 curViewerFrame = firedodoUiCoreActiveViewerFrameCount32();
        std::size_t sub1Beg = eng.frameCommands.size();
        std::size_t sub1End = 0u;
        for (std::size_t ci = 0u; ci < eng.frameCommands.size(); ++ci)
        {
            if (eng.frameCommands[ci].subpass == 1u)
            {
                if (sub1Beg == eng.frameCommands.size()) sub1Beg = ci;
                sub1End = ci + 1u;
            }
        }
        const bool hasAnySubpass1 = (sub1Beg < sub1End);
        bool subpass1UseCache = false;
        bool subpass1CacheHit = false;
        U64 subpass1Digest = 0u;
        U32 vSub1Beg = 0u;
        U32 vSub1End = 0u;
        bool elideSub1Verts = false;
        U32 elidedVertCount = 0u;
        bool invalidateUiCacheBecauseEmptySub1 = false;

        if (!hasAnySubpass1)
        {
            if (fastSkippedThisFrame &&
                uiSubpassCacheEnabled() &&
                eng.uiCachedLayerValid &&
                eng.uiCachedLayerTex != nullptr &&
                eng.uiCachedLayerWidth == mainWidth &&
                eng.uiCachedLayerHeight == mainHeight)
            {
                subpass1UseCache = true;
                subpass1CacheHit = true;
                ++eng.uiCacheHits;
                eng.uiCacheLastFrameHit = true;
            }
            else
            {
                eng.uiCacheLastFrameHit = false;
                eng.lastCommittedSubpass1Demotions = 0u;
                eng.lastCommittedDemotedCmdIndices.clear();
                if (eng.uiCachedLayerValid)
                {
                    invalidateUiCacheBecauseEmptySub1 = true;
                }
            }
        }
        else if (!uiSubpassCacheEnabled())
        {
            eng.uiCacheLastFrameHit = false;
            if (eng.uiCachedLayerValid)
            {
                invalidateUiCacheBecauseEmptySub1 = true;
            }
        }
        else
        {
            bool hasNonAssociativeBlend = false;
            for (std::size_t ci = sub1Beg; ci < sub1End; ++ci)
            {
                const auto& c = eng.frameCommands[ci];
                if (c.subpass != 1u ||
                    c.kind != NativeUiCmdKind::UiDraw ||
                    c.boundRtt != nullptr ||
                    c.colorWriteMask != 0x0Fu ||
                    c.depthEnabled)
                {
                    hasNonAssociativeBlend = true;
                    break;
                }
                if (c.blendEnabled)
                {
                    const D3D12_BLEND sc = mapUiBlendFactorColor(c.blendColorSrc);
                    const D3D12_BLEND dc = mapUiBlendFactorColor(c.blendColorDst);
                    const D3D12_BLEND sa = mapUiBlendFactorAlpha(c.blendAlphaSrc);
                    const D3D12_BLEND da = mapUiBlendFactorAlpha(c.blendAlphaDst);
                    const bool isOpaque = (sc == D3D12_BLEND_ONE && dc == D3D12_BLEND_ZERO);
                    const bool isStraightOver =
                        (sc == D3D12_BLEND_SRC_ALPHA &&
                         dc == D3D12_BLEND_INV_SRC_ALPHA &&
                         (sa == D3D12_BLEND_SRC_ALPHA || sa == D3D12_BLEND_ONE) &&
                         da == D3D12_BLEND_INV_SRC_ALPHA);
                    const bool isPremultOver =
                        (sc == D3D12_BLEND_ONE &&
                         dc == D3D12_BLEND_INV_SRC_ALPHA &&
                         (sa == D3D12_BLEND_ONE || sa == D3D12_BLEND_SRC_ALPHA) &&
                         da == D3D12_BLEND_INV_SRC_ALPHA);
                    if (!isOpaque && !isStraightOver && !isPremultOver)
                    {
                        hasNonAssociativeBlend = true;
                        break;
                    }
                }
            }

            if (hasNonAssociativeBlend || !ensureUiCachedLayerLocked(eng, device, mainWidth, mainHeight))
            {
                ++eng.uiCacheBypassed;
                eng.uiCacheLastFrameHit = false;
                if (eng.uiCachedLayerValid)
                {
                    invalidateUiCacheBecauseEmptySub1 = true;
                }
            }
            else
            {
                XXH3_state_t xxhState{};
                XXH3_64bits_reset(&xxhState);

                const U32 headerWords[4] = {
                    mainWidth,
                    mainHeight,
                    static_cast<U32>(sub1End - sub1Beg),
                    0x55494331u};
                XXH3_64bits_update(&xxhState, headerWords, sizeof(headerWords));

                const std::size_t totalVertCount = eng.frameVertices.size();
                vSub1Beg = eng.frameCommands[sub1Beg].firstExpandedVertex;
                U32 curExpectedVert = vSub1Beg;
                bool vertsContiguous = (static_cast<std::size_t>(vSub1Beg) <= totalVertCount);
                for (std::size_t ci = sub1Beg; ci < sub1End; ++ci)
                {
                    const auto& c = eng.frameCommands[ci];
                    const std::size_t endV = static_cast<std::size_t>(c.firstExpandedVertex) + c.expandedVertexCount;
                    if (endV > totalVertCount || c.firstExpandedVertex != curExpectedVert)
                    {
                        vertsContiguous = false;
                        break;
                    }
                    curExpectedVert = static_cast<U32>(endV);
                }
                vSub1End = curExpectedVert;

                if (vertsContiguous && vSub1End > vSub1Beg)
                {
                    XXH3_64bits_update(
                        &xxhState,
                        eng.frameVertices.data() + vSub1Beg,
                        static_cast<std::size_t>(vSub1End - vSub1Beg) * sizeof(NativeUiVertex));
                }

                struct Subpass1CmdDigestRecord
                {
                    U32 relFirstVert;
                    U32 expandedVertexCount;
                    U32 packedState0;
                    U32 cullFaceMode;
                    U32 shaderKind;
                    float minimumAlpha;
                    float mvp[16];
                    float mv[16];
                    float tex0[16];
                    float diffuseColor[4];
                    float clipPlane[4];
                    S32 viewportBox[4];
                    S32 scissorBox[4];
                    U32 resolvedTexTag;
                    S32 effAddress;
                    S32 effFilter;
                    U32 pad;
                    U64 texId0;
                    U64 texId1;
                    U64 texRev0;
                    U64 texRev1;
                };

                for (std::size_t ci = sub1Beg; ci < sub1End; ++ci)
                {
                    const auto& c = eng.frameCommands[ci];
                    if (!vertsContiguous &&
                        c.expandedVertexCount > 0u &&
                        static_cast<std::size_t>(c.firstExpandedVertex) + c.expandedVertexCount <= totalVertCount)
                    {
                        XXH3_64bits_update(
                            &xxhState,
                            eng.frameVertices.data() + c.firstExpandedVertex,
                            static_cast<std::size_t>(c.expandedVertexCount) * sizeof(NativeUiVertex));
                    }

                    Subpass1CmdDigestRecord rec{};
                    rec.relFirstVert = vertsContiguous ? (c.firstExpandedVertex - vSub1Beg) : c.firstExpandedVertex;
                    rec.expandedVertexCount = c.expandedVertexCount;
                    rec.packedState0 =
                        static_cast<U32>(c.geomMode & 0x3u) |
                        (static_cast<U32>(c.blendEnabled ? 1u : 0u) << 2u) |
                        (static_cast<U32>(c.blendColorSrc) << 3u) |
                        (static_cast<U32>(c.blendColorDst) << 8u) |
                        (static_cast<U32>(c.blendAlphaSrc) << 13u) |
                        (static_cast<U32>(c.blendAlphaDst) << 18u) |
                        (static_cast<U32>(c.colorWriteMask & 0x0Fu) << 23u) |
                        (static_cast<U32>(c.cullEnabled ? 1u : 0u) << 27u) |
                        (static_cast<U32>(c.wireframe ? 1u : 0u) << 28u) |
                        (static_cast<U32>(c.hasCustomViewport ? 1u : 0u) << 29u) |
                        (static_cast<U32>(c.scissorEnabled ? 1u : 0u) << 30u) |
                        (static_cast<U32>(c.forceOpaqueAlpha ? 1u : 0u) << 31u);
                    rec.cullFaceMode = c.cullFaceMode;
                    rec.shaderKind = c.shaderKind;
                    rec.minimumAlpha = c.minimumAlpha;
                    rec.pad = c.hudPsFlags;
                    std::memcpy(rec.mvp, c.mvp, sizeof(rec.mvp));
                    std::memcpy(rec.mv, c.mv, sizeof(rec.mv));
                    std::memcpy(rec.tex0, c.tex0, sizeof(rec.tex0));
                    std::memcpy(rec.diffuseColor, c.diffuseColor, sizeof(rec.diffuseColor));
                    std::memcpy(rec.clipPlane, c.clipPlane, sizeof(rec.clipPlane));
                    if (c.hasCustomViewport)
                    {
                        std::memcpy(rec.viewportBox, c.viewportBox, sizeof(rec.viewportBox));
                    }
                    if (c.scissorEnabled)
                    {
                        std::memcpy(rec.scissorBox, c.scissorBox, sizeof(rec.scissorBox));
                    }

                    const bool shaderSamplesTex0 = (c.shaderKind != 5u);
                    const bool isExplicitlyUntextured =
                        !c.tex0Pending &&
                        c.tex0Name == 0u &&
                        c.tex0WorldKey == 0u &&
                        !c.tex0HadOwner &&
                        c.tex0OwnerRenderTarget == nullptr;
                    rec.effAddress = c.tex0AddressMode;
                    rec.effFilter = c.tex0FilterOption;

                    if (!shaderSamplesTex0 || isExplicitlyUntextured)
                    {
                        rec.resolvedTexTag = 0u;
                    }
                    else if (c.tex0OwnerRenderTarget != nullptr)
                    {
                        rec.resolvedTexTag = 1u;
                        if (!c.tex0Pending)
                        {
                            const auto itRtt = eng.rttMap.find(c.tex0OwnerRenderTarget);
                            if (itRtt != eng.rttMap.end())
                            {
                                const auto& sRtt = itRtt->second;
                                const bool okRes = c.tex0BindDepth ? (sRtt.depthTex != nullptr) : (sRtt.colorTex != nullptr);
                                if (okRes)
                                {
                                    rec.resolvedTexTag = c.tex0BindDepth ? 3u : 2u;
                                    rec.texId0 = static_cast<U64>(reinterpret_cast<std::uintptr_t>(c.tex0OwnerRenderTarget));
                                    rec.texId1 = (static_cast<U64>(sRtt.width) << 32u) | sRtt.height;
                                    rec.texRev0 = sRtt.contentSerial;
                                }
                            }
                        }
                        if (!c.tex0ExplicitAddress) rec.effAddress = 2;
                        if (!c.tex0ExplicitFilter) rec.effFilter = c.tex0BindDepth ? 0 : 1;
                    }
                    else
                    {
                        rec.resolvedTexTag = 1u;
                        if (!c.tex0Pending && c.tex0Name != 0u)
                        {
                            const auto itTex = eng.texMap.find(c.tex0Name);
                            if (itTex != eng.texMap.end() && itTex->second.gpuTex && itTex->second.hasValidContent)
                            {
                                auto& texEntry = itTex->second;
                                const U32 uiTexMaxExt = std::max(texEntry.width, texEntry.height);
                                bool preferWorldSlot = false;
                                if (optCutoverSt != nullptr &&
                                    !c.tex0IsUiLayout &&
                                    (c.tex0WorldKey != 0u || texEntry.worldKey != 0u))
                                {
                                    const U64 wKeyCheck = (c.tex0WorldKey != 0u) ? c.tex0WorldKey : texEntry.worldKey;
                                    if (wKeyCheck != 0u)
                                    {
                                        WorldTexRegistryLockGuard regLock(*optCutoverSt);
                                        const auto itW = optCutoverSt->directPresentWorldTexKeyToSlotIdx.find(
                                            static_cast<std::uintptr_t>(wKeyCheck));
                                        if (itW != optCutoverSt->directPresentWorldTexKeyToSlotIdx.end())
                                        {
                                            const U32 wi = itW->second;
                                            if (wi < kDirectNativeWorldTexSlotCount &&
                                                optCutoverSt->directPresentWorldTexKey[wi] == wKeyCheck &&
                                                optCutoverSt->directPresentWorldTexD3D12[wi] != nullptr &&
                                                optCutoverSt->directPresentWorldTexResourceInSrvState[wi] &&
                                                optCutoverSt->directPresentWorldTexSubmittedExtent[wi] > uiTexMaxExt &&
                                                firedodoUiCoreRequireWorldTextureFullChannelsLocked(*optCutoverSt, wi))
                                            {
                                                preferWorldSlot = true;
                                                if (!c.tex0ExplicitAddress) rec.effAddress = texEntry.addressMode;
                                                if (!c.tex0ExplicitFilter) rec.effFilter = texEntry.filterOption;
                                            }
                                        }
                                    }
                                }
                                if (!preferWorldSlot)
                                {
                                    texEntry.lastUiDrawFrame = curViewerFrame;
                                    rec.resolvedTexTag = 4u;
                                    rec.texId0 = c.tex0Name;
                                    rec.texId1 = (static_cast<U64>(texEntry.gpuWidth) << 32u) | texEntry.gpuHeight;
                                    rec.texRev0 = texEntry.contentOverwriteRevision;
                                    rec.texRev1 = static_cast<U64>(texEntry.gpuFormat);
                                    if (!c.tex0ExplicitAddress) rec.effAddress = texEntry.addressMode;
                                    if (!c.tex0ExplicitFilter) rec.effFilter = texEntry.filterOption;
                                }
                            }
                            else
                            {
                                for (const auto& kv : eng.rttMap)
                                {
                                    const auto& sRtt = kv.second;
                                    const bool mCol = (sRtt.colorTexId != 0u && sRtt.colorTexId == c.tex0Name);
                                    const bool mDep = (!mCol && sRtt.depthTexId != 0u && sRtt.depthTexId == c.tex0Name);
                                    if (!mCol && !mDep) continue;
                                    if (mDep && sRtt.depthTex)
                                    {
                                        rec.resolvedTexTag = 5u;
                                        rec.texId0 = static_cast<U64>(reinterpret_cast<std::uintptr_t>(kv.first));
                                        rec.texId1 = 1u;
                                        rec.texRev0 = sRtt.contentSerial;
                                        if (!c.tex0ExplicitAddress) rec.effAddress = 2;
                                        if (!c.tex0ExplicitFilter) rec.effFilter = 0;
                                    }
                                    else if (mCol && sRtt.colorTex)
                                    {
                                        rec.resolvedTexTag = 5u;
                                        rec.texId0 = static_cast<U64>(reinterpret_cast<std::uintptr_t>(kv.first));
                                        rec.texId1 = 0u;
                                        rec.texRev0 = sRtt.contentSerial;
                                        if (!c.tex0ExplicitAddress) rec.effAddress = 2;
                                        if (!c.tex0ExplicitFilter) rec.effFilter = 1;
                                    }
                                    break;
                                }
                            }
                        }
                        if (rec.resolvedTexTag == 1u && optCutoverSt && !c.tex0IsUiLayout)
                        {
                            const U64 worldKey = c.tex0WorldKey;
                            if (worldKey != 0u)
                            {
                                WorldTexRegistryLockGuard regLock(*optCutoverSt);
                                const auto itW = optCutoverSt->directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(worldKey));
                                if (itW != optCutoverSt->directPresentWorldTexKeyToSlotIdx.end())
                                {
                                    const U32 wi = itW->second;
                                    if (wi < kDirectNativeWorldTexSlotCount &&
                                        optCutoverSt->directPresentWorldTexKey[wi] == worldKey &&
                                        optCutoverSt->directPresentWorldTexD3D12[wi] != nullptr &&
                                        optCutoverSt->directPresentWorldTexResourceInSrvState[wi] &&
                                        optCutoverSt->directPresentWorldTexSubmittedExtent[wi] != 0u &&
                                        firedodoUiCoreRequireWorldTextureFullChannelsLocked(*optCutoverSt, wi))
                                    {
                                        ID3D12Resource* wRes = optCutoverSt->directPresentWorldTexD3D12[wi];
                                        const D3D12_RESOURCE_DESC wDesc = wRes->GetDesc();
                                        optCutoverSt->directPresentWorldTexLru[wi] = ++optCutoverSt->directPresentWorldTexLruClock;
                                        optCutoverSt->directPresentWorldTexLastUsedFrame[wi] = curViewerFrame;
                                        if (sNoteUiWorldTexSubmittedFn != nullptr)
                                        {
                                            sNoteUiWorldTexSubmittedFn(*optCutoverSt, wi, curViewerFrame);
                                        }
                                        const U32 mediaRev =
                                            (optCutoverSt->hasWorldMediaSlots && optCutoverSt->worldMediaSlots[wi])
                                                ? optCutoverSt->worldMedia.submittedRevision
                                                : 0u;
                                        rec.resolvedTexTag = 6u;
                                        rec.texId0 = worldKey;
                                        rec.texId1 = (static_cast<U64>(wi) << 32u) | optCutoverSt->directPresentWorldTexSubmittedExtent[wi];
                                        rec.texRev0 = optCutoverSt->directPresentWorldTexSlotGeneration[wi];
                                        rec.texRev1 = (static_cast<U64>(mediaRev) << 32u) | static_cast<U64>(wDesc.Format);
                                    }
                                }
                                if (rec.resolvedTexTag == 1u)
                                {
                                    if (optCutoverSt->directPresentWantedTexKeyLastFrame.size() > 16384u)
                                    {
                                        optCutoverSt->directPresentWantedTexKeyLastFrame.clear();
                                    }
                                    optCutoverSt->directPresentWantedTexKeyLastFrame[static_cast<std::uintptr_t>(worldKey)] = curViewerFrame;
                                    rec.texId0 = worldKey;
                                }
                            }
                        }
                    }

                    XXH3_64bits_update(&xxhState, &rec, sizeof(rec));
                }

                subpass1Digest = XXH3_64bits_digest(&xxhState);
                subpass1UseCache = true;
                subpass1CacheHit = eng.uiCachedLayerValid && (subpass1Digest == eng.cachedSubpass1Digest);
                if (subpass1CacheHit)
                {
                    ++eng.uiCacheHits;
                    eng.uiCacheLastFrameHit = true;
                    if (vertsContiguous && vSub1End >= vSub1Beg && static_cast<std::size_t>(vSub1End) <= totalVertCount)
                    {
                        bool strictPartition = true;
                        for (std::size_t ci = 0u; ci < sub1Beg; ++ci)
                        {
                            const auto& c = eng.frameCommands[ci];
                            if (c.kind == NativeUiCmdKind::UiDraw &&
                                c.firstExpandedVertex + c.expandedVertexCount > vSub1Beg)
                            {
                                strictPartition = false;
                                break;
                            }
                        }
                        if (strictPartition)
                        {
                            for (std::size_t ci = sub1End; ci < eng.frameCommands.size(); ++ci)
                            {
                                const auto& c = eng.frameCommands[ci];
                                if (c.kind == NativeUiCmdKind::UiDraw && c.firstExpandedVertex < vSub1End)
                                {
                                    strictPartition = false;
                                    break;
                                }
                            }
                        }
                        if (strictPartition)
                        {
                            elideSub1Verts = true;
                            elidedVertCount = vSub1End - vSub1Beg;
                        }
                    }
                }
                else
                {
                    ++eng.uiCacheMisses;
                    eng.uiCacheLastFrameHit = false;
                }
            }
        }

        // 2. Idle-shrink & allocate/map VB, CB, SRV heap, and texUploadArena BEFORE recording GPU state transitions.
        updateUiUploadBufferIdleShrinkLocked(
            eng,
            device,
            totalTexUploadBytes,
            eng.texUploadArena[safeSlot],
            eng.texUploadCap[safeSlot],
            eng.texUploadIdleFrames[safeSlot]);

        const std::size_t keptVertCount = elideSub1Verts
            ? (eng.frameVertices.size() - static_cast<std::size_t>(elidedVertCount))
            : eng.frameVertices.size();
        const U64 reqVbBytes = static_cast<U64>(keptVertCount) * sizeof(NativeUiVertex);
        updateUiUploadBufferIdleShrinkLocked(
            eng,
            device,
            reqVbBytes,
            eng.vbUpload[safeSlot],
            eng.vbUploadCap[safeSlot],
            eng.vbUploadIdleFrames[safeSlot]);

        if (reqVbBytes > 0u)
        {
            if (!ensureUiUploadBufferLocked(eng, device, reqVbBytes, eng.vbUpload[safeSlot], eng.vbUploadCap[safeSlot]))
            {
                eng.frameVertices.clear();
                eng.frame3DVertices.clear();
                eng.frame3DPayloads.clear();
                eng.frameCommands.clear();
                return 0u;
            }
            void* vbMapped = nullptr;
            const D3D12_RANGE readNone{0u, 0u};
            if (FAILED(eng.vbUpload[safeSlot]->Map(0u, &readNone, &vbMapped)) || !vbMapped)
            {
                eng.frameVertices.clear();
                eng.frame3DVertices.clear();
                eng.frame3DPayloads.clear();
                eng.frameCommands.clear();
                return 0u;
            }
            if (elideSub1Verts)
            {
                auto* dstVerts = static_cast<NativeUiVertex*>(vbMapped);
                if (vSub1Beg > 0u)
                {
                    std::memcpy(dstVerts, eng.frameVertices.data(), static_cast<std::size_t>(vSub1Beg) * sizeof(NativeUiVertex));
                }
                const std::size_t tailVerts = eng.frameVertices.size() - static_cast<std::size_t>(vSub1End);
                if (tailVerts > 0u)
                {
                    std::memcpy(
                        dstVerts + vSub1Beg,
                        eng.frameVertices.data() + vSub1End,
                        tailVerts * sizeof(NativeUiVertex));
                }
            }
            else
            {
                std::memcpy(vbMapped, eng.frameVertices.data(), static_cast<std::size_t>(reqVbBytes));
            }
            eng.vbUpload[safeSlot]->Unmap(0u, nullptr);
        }

        U32 maxDrawCmds = 0u;
        U32 max3DDrawCmds = 0u;
        for (std::size_t ci = 0u; ci < eng.frameCommands.size(); ++ci)
        {
            if (subpass1UseCache && subpass1CacheHit && ci >= sub1Beg && ci < sub1End) continue;
            const auto& c = eng.frameCommands[ci];
            if (c.kind == NativeUiCmdKind::UiDraw)
            {
                if (c.isRtt3DPreview) ++max3DDrawCmds;
                else ++maxDrawCmds;
            }
            else if ((c.kind == NativeUiCmdKind::MainClear ||
                      c.kind == NativeUiCmdKind::RttClear) &&
                     c.clearColor)
            {
                ++maxDrawCmds;
            }
        }
        if (subpass1UseCache)
        {
            ++maxDrawCmds; // +1 for fullscreen Subpass 1 cached composite draw
        }

        if (max3DDrawCmds > 0u && !ensureNativeUi3DShadersAndRootSigLocked(eng, device))
        {
            eng.frameVertices.clear();
            eng.frame3DVertices.clear();
            eng.frame3DPayloads.clear();
            eng.frameCommands.clear();
            return 0u;
        }

        const U64 reqVb3DBytes =
            (max3DDrawCmds > 0u) ? (static_cast<U64>(eng.frame3DVertices.size()) * sizeof(NativeUi3DVertex)) : 0u;
        updateUiUploadBufferIdleShrinkLocked(
            eng,
            device,
            reqVb3DBytes,
            eng.vb3DUpload[safeSlot],
            eng.vb3DUploadCap[safeSlot],
            eng.vb3DUploadIdleFrames[safeSlot]);
        if (reqVb3DBytes > 0u)
        {
            if (!ensureUiUploadBufferLocked(eng, device, reqVb3DBytes, eng.vb3DUpload[safeSlot], eng.vb3DUploadCap[safeSlot]))
            {
                eng.frameVertices.clear();
                eng.frame3DVertices.clear();
                eng.frame3DPayloads.clear();
                eng.frameCommands.clear();
                return 0u;
            }
            void* vb3DMapped = nullptr;
            const D3D12_RANGE readNone{0u, 0u};
            if (FAILED(eng.vb3DUpload[safeSlot]->Map(0u, &readNone, &vb3DMapped)) || !vb3DMapped)
            {
                eng.frameVertices.clear();
                eng.frame3DVertices.clear();
                eng.frame3DPayloads.clear();
                eng.frameCommands.clear();
                return 0u;
            }
            std::memcpy(vb3DMapped, eng.frame3DVertices.data(), static_cast<std::size_t>(reqVb3DBytes));
            eng.vb3DUpload[safeSlot]->Unmap(0u, nullptr);
        }

        const U32 totalDrawCmds = maxDrawCmds + max3DDrawCmds;
        if (totalDrawCmds > 0u)
        {
            if (!ensureUiSrvHeapLocked(eng, device, safeSlot, maxDrawCmds + max3DDrawCmds * 4u + 8u))
            {
                eng.frameVertices.clear();
                eng.frame3DVertices.clear();
                eng.frame3DPayloads.clear();
                eng.frameCommands.clear();
                return 0u;
            }
        }

        NativeUiDrawCb* cbMapped = nullptr;
        if (maxDrawCmds > 0u)
        {
            const U64 reqCbBytes = static_cast<U64>(maxDrawCmds) * sizeof(NativeUiDrawCb);
            if (!ensureUiUploadBufferLocked(eng, device, reqCbBytes, eng.cbUpload[safeSlot], eng.cbUploadCap[safeSlot]))
            {
                eng.frameVertices.clear();
                eng.frame3DVertices.clear();
                eng.frame3DPayloads.clear();
                eng.frameCommands.clear();
                return 0u;
            }
            const D3D12_RANGE readNone{0u, 0u};
            if (FAILED(eng.cbUpload[safeSlot]->Map(0u, &readNone, reinterpret_cast<void**>(&cbMapped))) || !cbMapped)
            {
                eng.frameVertices.clear();
                eng.frame3DVertices.clear();
                eng.frame3DPayloads.clear();
                eng.frameCommands.clear();
                return 0u;
            }
        }

        NativeUi3DDrawCb* cb3DMapped = nullptr;
        if (max3DDrawCmds > 0u)
        {
            const U64 reqCb3DBytes = static_cast<U64>(max3DDrawCmds) * sizeof(NativeUi3DDrawCb);
            if (!ensureUiUploadBufferLocked(eng, device, reqCb3DBytes, eng.cb3DUpload[safeSlot], eng.cb3DUploadCap[safeSlot]))
            {
                if (cbMapped) eng.cbUpload[safeSlot]->Unmap(0u, nullptr);
                eng.frameVertices.clear();
                eng.frame3DVertices.clear();
                eng.frame3DPayloads.clear();
                eng.frameCommands.clear();
                return 0u;
            }
            const D3D12_RANGE readNone{0u, 0u};
            if (FAILED(eng.cb3DUpload[safeSlot]->Map(0u, &readNone, reinterpret_cast<void**>(&cb3DMapped))) || !cb3DMapped)
            {
                if (cbMapped) eng.cbUpload[safeSlot]->Unmap(0u, nullptr);
                eng.frameVertices.clear();
                eng.frame3DVertices.clear();
                eng.frame3DPayloads.clear();
                eng.frameCommands.clear();
                return 0u;
            }
        }

        eng.hasUnsubmittedReplay = true;
        eng.pendingReplaySubpass1FullEpoch = eng.activeReplaySubpass1FullEpoch;

        // 3. Execute batched CPU -> UPLOAD -> DEFAULT texture copies (full images + dirty sub-rects).
        if (!uploadPlans.empty())
        {
            if (ensureUiUploadBufferLocked(
                    eng,
                    device,
                    totalTexUploadBytes,
                    eng.texUploadArena[safeSlot],
                    eng.texUploadCap[safeSlot]))
            {
                U8* mapped = nullptr;
                const D3D12_RANGE readNone{0u, 0u};
                if (SUCCEEDED(eng.texUploadArena[safeSlot]->Map(0u, &readNone, reinterpret_cast<void**>(&mapped))) && mapped)
                {
                    for (const auto& plan : uploadPlans)
                    {
                        auto& entry = *plan.entry;
                        if (plan.uploadFullImage)
                        {
                            const std::size_t srcRowPitch = entry.isCompressed
                                ? static_cast<std::size_t>(std::max<U32>(1u, (entry.width + 3u) / 4u)) *
                                      ((entry.dxgiFormat == DXGI_FORMAT_BC1_UNORM) ? 8u : 16u)
                                : static_cast<std::size_t>(entry.width) * 4u;
                            const std::size_t copyRowBytes = std::min<std::size_t>(srcRowPitch, static_cast<std::size_t>(plan.fullRowSizeBytes));
                            U8* dstBase = mapped + plan.fullFootprint.Offset;
                            for (UINT r = 0u; r < plan.fullNumRows; ++r)
                            {
                                if (static_cast<std::size_t>(r) * srcRowPitch + copyRowBytes <= entry.cpuBytes.size())
                                {
                                    std::memcpy(
                                        dstBase + static_cast<std::size_t>(r) * plan.fullFootprint.Footprint.RowPitch,
                                        entry.cpuBytes.data() + static_cast<std::size_t>(r) * srcRowPitch,
                                        copyRowBytes);
                                }
                            }
                        }
                        for (const auto& sp : plan.subRects)
                        {
                            if (sp.subIdx >= entry.pendingSubRects.size()) continue;
                            const auto& sub = entry.pendingSubRects[sp.subIdx];
                            const std::size_t srcRowPitch = static_cast<std::size_t>(sp.w) * 4u;
                            const std::size_t copyRowBytes = std::min<std::size_t>(srcRowPitch, static_cast<std::size_t>(sp.rowSizeBytes));
                            U8* dstBase = mapped + sp.footprint.Offset;
                            for (UINT r = 0u; r < sp.numRows; ++r)
                            {
                                if (static_cast<std::size_t>(r) * srcRowPitch + copyRowBytes <= sub.rgba.size())
                                {
                                    std::memcpy(
                                        dstBase + static_cast<std::size_t>(r) * sp.footprint.Footprint.RowPitch,
                                        sub.rgba.data() + static_cast<std::size_t>(r) * srcRowPitch,
                                        copyRowBytes);
                                }
                            }
                        }
                    }
                    eng.texUploadArena[safeSlot]->Unmap(0u, nullptr);

                    for (const auto& plan : uploadPlans)
                    {
                        auto& entry = *plan.entry;
                        U64 maxSubRectSerial = 0u;
                        for (const auto& sp : plan.subRects)
                        {
                            if (sp.serial > maxSubRectSerial)
                            {
                                maxSubRectSerial = sp.serial;
                            }
                        }
                        if (plan.uploadFullImage)
                        {
                            for (const auto& sub : entry.pendingSubRects)
                            {
                                if (sub.serial > maxSubRectSerial)
                                {
                                    maxSubRectSerial = sub.serial;
                                }
                            }
                        }
                        snapshotTexBeforeTransition(entry, plan.uploadFullImage, plan.subRects.size(), maxSubRectSerial);
                        transitionResourceIfNeeded(cmdList, entry.gpuTex, entry.gpuState, D3D12_RESOURCE_STATE_COPY_DEST);
                        D3D12_TEXTURE_COPY_LOCATION dstLoc{};
                        dstLoc.pResource = entry.gpuTex;
                        dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                        dstLoc.SubresourceIndex = 0u;

                        if (plan.uploadFullImage)
                        {
                            D3D12_TEXTURE_COPY_LOCATION srcLoc{};
                            srcLoc.pResource = eng.texUploadArena[safeSlot];
                            srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                            srcLoc.PlacedFootprint = plan.fullFootprint;
                            cmdList->CopyTextureRegion(&dstLoc, 0u, 0u, 0u, &srcLoc, nullptr);
                        }
                        for (const auto& sp : plan.subRects)
                        {
                            D3D12_TEXTURE_COPY_LOCATION srcLoc{};
                            srcLoc.pResource = eng.texUploadArena[safeSlot];
                            srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                            srcLoc.PlacedFootprint = sp.footprint;
                            cmdList->CopyTextureRegion(&dstLoc, sp.dstX, sp.dstY, 0u, &srcLoc, nullptr);
                        }
                        transitionResourceIfNeeded(cmdList, entry.gpuTex, entry.gpuState, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                        ++eng.counters.uploadedUiTextures;
                    }
                }
            }
        }

        const auto& uiSt = nativeCutoverState();
        auto uiSrvCpuAt = [&](U32 idx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
            return firedodoUiCoreUnifiedSvCpuHandle(
                uiSt.directPresentSrvHeap, uiSt.directPresentSrvDescriptorSize, safeSlot, kUnifiedUiPoolBase, idx);
        };
        auto uiSrvGpuAt = [&](U32 idx) noexcept -> D3D12_GPU_DESCRIPTOR_HANDLE {
            return firedodoUiCoreUnifiedSvGpuHandle(
                uiSt.directPresentSrvHeap, uiSt.directPresentSrvDescriptorSize, safeSlot, kUnifiedUiPoolBase, idx);
        };

        std::unordered_map<NativeUiSrvKey, U32, NativeUiSrvKeyHash> srvCache;
        U32 nextSrvIdx = 0u;
        U32 dummySrvIdx = 0u;
        if (totalDrawCmds > 0u)
        {
            // Slot 0 in the unified UI SRV pool is a valid null Texture2D SRV for untextured / Debug draws.
            D3D12_SHADER_RESOURCE_VIEW_DESC nullSrv{};
            nullSrv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            nullSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            nullSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            nullSrv.Texture2D.MipLevels = 1u;
            device->CreateShaderResourceView(nullptr, &nullSrv, uiSrvCpuAt(0u));
            dummySrvIdx = 0u;
            nextSrvIdx = 1u;
        }

        auto writeSrvAtSlot = [&](U32 idx, ID3D12Resource* res, DXGI_FORMAT fmt, U32 mostDetailedMip, U32 mipLevels) noexcept {
            const D3D12_CPU_DESCRIPTOR_HANDLE cpuH = uiSrvCpuAt(idx);
            if (!res)
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC nullSrv{};
                nullSrv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                nullSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                nullSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                nullSrv.Texture2D.MipLevels = 1u;
                device->CreateShaderResourceView(nullptr, &nullSrv, cpuH);
                return;
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC sd{};
            sd.Format = fmt;
            sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            const bool singleChannelGray =
                (fmt == DXGI_FORMAT_R32_FLOAT ||
                 fmt == DXGI_FORMAT_R8_UNORM ||
                 fmt == DXGI_FORMAT_R16_UNORM ||
                 fmt == DXGI_FORMAT_R16_FLOAT ||
                 fmt == DXGI_FORMAT_BC4_UNORM);
            sd.Shader4ComponentMapping = singleChannelGray
                ? D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(0, 0, 0, D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_1)
                : D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            sd.Texture2D.MostDetailedMip = mostDetailedMip;
            sd.Texture2D.MipLevels = std::max<U32>(1u, mipLevels);
            device->CreateShaderResourceView(res, &sd, cpuH);
        };

        auto getOrCreateSrv = [&](ID3D12Resource* res, DXGI_FORMAT fmt, U32 mostDetailedMip, U32 mipLevels) -> U32 {
            if (!res) return dummySrvIdx;
            NativeUiSrvKey k{res, fmt, mostDetailedMip, std::max<U32>(1u, mipLevels)};
            const auto it = srvCache.find(k);
            if (it != srvCache.end()) return it->second;
            if (nextSrvIdx >= kUnifiedUiPoolCount) return dummySrvIdx;
            const U32 idx = nextSrvIdx++;
            writeSrvAtSlot(idx, res, fmt, k.mostDetailedMip, k.mipLevels);
            srvCache.emplace(k, idx);
            return idx;
        };

        const D3D12_VERTEX_BUFFER_VIEW uiVbv = {
            reqVbBytes > 0u ? eng.vbUpload[safeSlot]->GetGPUVirtualAddress() : 0ull,
            static_cast<UINT>(reqVbBytes),
            sizeof(NativeUiVertex)};
        const D3D12_VERTEX_BUFFER_VIEW ui3DVbv = {
            reqVb3DBytes > 0u ? eng.vb3DUpload[safeSlot]->GetGPUVirtualAddress() : 0ull,
            static_cast<UINT>(reqVb3DBytes),
            sizeof(NativeUi3DVertex)};

        const LLRenderTarget* const kUiCachedLayerSentinel =
            reinterpret_cast<const LLRenderTarget*>(static_cast<std::uintptr_t>(2u));
        const LLRenderTarget* activeRttPtr = reinterpret_cast<const LLRenderTarget*>(static_cast<std::uintptr_t>(1u));
        ID3D12PipelineState* lastPso = nullptr;
        U8 lastGeomMode = 0xFFu;
        bool hasLastVp = false;
        D3D12_VIEWPORT lastVp{};
        bool hasLastSc = false;
        D3D12_RECT lastSc{};
        bool hasLastSrvGpu = false;
        UINT64 lastSrvGpuPtr = 0u;
        bool boundAnyPipeline = false;
        bool bound3DPipeline = false;
        U32 cbCursor = 0u;
        U32 cb3DCursor = 0u;
        U32 replayedDraws = 0u;
        U32 replayed3DDraws = 0u;
        U32 replayed3DSkinnedDraws = 0u;
        U32 replayed3DGltfDraws = 0u;
        bool subpass1MissActive = false;

        auto ensure2DPipelineBound = [&]() noexcept {
            if (!boundAnyPipeline || bound3DPipeline)
            {
                cmdList->SetGraphicsRootSignature(eng.rootSig);
                if (reqVbBytes > 0u)
                {
                    cmdList->IASetVertexBuffers(0u, 1u, &uiVbv);
                }
                lastPso = nullptr;
                hasLastSrvGpu = false;
                boundAnyPipeline = true;
                bound3DPipeline = false;
            }
        };

        auto ensure3DPipelineBound = [&]() noexcept {
            if (!boundAnyPipeline || !bound3DPipeline)
            {
                cmdList->SetGraphicsRootSignature(eng.rootSig3D);
                if (reqVb3DBytes > 0u)
                {
                    cmdList->IASetVertexBuffers(0u, 1u, &ui3DVbv);
                }
                lastPso = nullptr;
                hasLastSrvGpu = false;
                boundAnyPipeline = true;
                bound3DPipeline = true;
            }
        };

        auto bindUiViewportAndScissor = [&](const D3D12_VIEWPORT& vp, const D3D12_RECT& sc) noexcept {
            if (!hasLastVp ||
                lastVp.TopLeftX != vp.TopLeftX ||
                lastVp.TopLeftY != vp.TopLeftY ||
                lastVp.Width != vp.Width ||
                lastVp.Height != vp.Height ||
                lastVp.MinDepth != vp.MinDepth ||
                lastVp.MaxDepth != vp.MaxDepth)
            {
                cmdList->RSSetViewports(1u, &vp);
                lastVp = vp;
                hasLastVp = true;
            }
            if (!hasLastSc ||
                lastSc.left != sc.left ||
                lastSc.top != sc.top ||
                lastSc.right != sc.right ||
                lastSc.bottom != sc.bottom)
            {
                cmdList->RSSetScissorRects(1u, &sc);
                lastSc = sc;
                hasLastSc = true;
            }
        };

        auto bindUiSrvTable = [&](D3D12_GPU_DESCRIPTOR_HANDLE srvGpu) noexcept {
            if (!hasLastSrvGpu || lastSrvGpuPtr != srvGpu.ptr)
            {
                cmdList->SetGraphicsRootDescriptorTable(1u, srvGpu);
                lastSrvGpuPtr = srvGpu.ptr;
                hasLastSrvGpu = true;
            }
        };

        auto snapshotUiCacheBeforeTransition = [&]() noexcept {
            if (!eng.pendingReplayTouchedUiCache)
            {
                eng.pendingReplayTouchedUiCache = true;
                eng.pendingReplayPrevUiCacheState = eng.uiCachedLayerState;
                eng.pendingReplayUiCacheValidAfter = eng.uiCachedLayerValid;
                eng.pendingReplayUiCacheDigestAfter = eng.cachedSubpass1Digest;
            }
        };

        auto emitSubpass1CompositeToMain = [&]() noexcept {
            if (!eng.uiCachedLayerTex || !cbMapped || cbCursor >= maxDrawCmds) return;
            ensure2DPipelineBound();
            snapshotUiCacheBeforeTransition();
            transitionResourceIfNeeded(
                cmdList,
                eng.uiCachedLayerTex,
                eng.uiCachedLayerState,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            if (activeRttPtr != nullptr)
            {
                cmdList->OMSetRenderTargets(1u, &mainRtv, FALSE, optMainDsv);
                activeRttPtr = nullptr;
            }
            ID3D12PipelineState* compPso = acquireNativeUiPsoLocked(
                eng,
                device,
                mainRtvFormat,
                optMainDsv != nullptr,
                0u,
                true,
                static_cast<U8>(LLRender::BF_ONE),
                static_cast<U8>(LLRender::BF_ONE_MINUS_SOURCE_ALPHA),
                static_cast<U8>(LLRender::BF_ONE),
                static_cast<U8>(LLRender::BF_ONE_MINUS_SOURCE_ALPHA),
                0x0Fu,
                false,
                kUiGlBack,
                false,
                true,
                false,
                false,
                D3D12_COMPARISON_FUNC_ALWAYS,
                mainTargetIsPremultUiLayer,
                true);
            if (!compPso) return;

            if (compPso != lastPso)
            {
                cmdList->SetPipelineState(compPso);
                lastPso = compPso;
            }
            if (lastGeomMode != 0u)
            {
                cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                lastGeomMode = 0u;
            }
            D3D12_VIEWPORT fullVp{};
            fullVp.TopLeftX = 0.0f;
            fullVp.TopLeftY = 0.0f;
            fullVp.Width = static_cast<float>(mainWidth);
            fullVp.Height = static_cast<float>(mainHeight);
            fullVp.MinDepth = 0.0f;
            fullVp.MaxDepth = 1.0f;
            const D3D12_RECT fullSc{0, 0, static_cast<LONG>(mainWidth), static_cast<LONG>(mainHeight)};
            bindUiViewportAndScissor(fullVp, fullSc);

            NativeUiDrawCb& cb = cbMapped[cbCursor];
            cb = NativeUiDrawCb{};
            cb.diffuseColor[0] = 1.0f;
            cb.diffuseColor[1] = 1.0f;
            cb.diffuseColor[2] = 1.0f;
            cb.diffuseColor[3] = 1.0f;
            cb.shaderKind = 6u;
            cb.samplerIndex = 0u;
            cb.untextured = 0u;
            cb.offscreenFlipY = 0u;
            cb.reverseZ = 0u;
            cb.pad[0] = 0u;
            cb.pad[1] = 0u;

            const D3D12_GPU_VIRTUAL_ADDRESS cbAddr =
                eng.cbUpload[safeSlot]->GetGPUVirtualAddress() + static_cast<U64>(cbCursor) * sizeof(NativeUiDrawCb);
            ++cbCursor;
            cmdList->SetGraphicsRootConstantBufferView(0u, cbAddr);

            const U32 srvIdx = getOrCreateSrv(eng.uiCachedLayerTex, DXGI_FORMAT_R8G8B8A8_UNORM, 0u, 1u);
            bindUiSrvTable(uiSrvGpuAt(srvIdx));

            cmdList->DrawInstanced(3u, 1u, 0u, 0u);
            ++replayedDraws;
            ++eng.counters.replayedUiDraws;
        };

        auto clearRgbaMatches = [](const float a[4], const float b[4]) noexcept -> bool {
            return std::fabs(a[0] - b[0]) <= 1e-4f &&
                   std::fabs(a[1] - b[1]) <= 1e-4f &&
                   std::fabs(a[2] - b[2]) <= 1e-4f &&
                   std::fabs(a[3] - b[3]) <= 1e-4f;
        };

        auto emitFullscreenSolidColorFill = [&](
            const float rgba[4],
            U32 fillW,
            U32 fillH,
            DXGI_FORMAT fillFormat,
            bool fillHasDsv) noexcept
        {
            if (!cbMapped || cbCursor >= maxDrawCmds || fillW == 0u || fillH == 0u || !uiSt.directPresentSrvHeap) return;
            ensure2DPipelineBound();
            ID3D12PipelineState* fillPso = acquireNativeUiPsoLocked(
                eng,
                device,
                fillFormat,
                fillHasDsv,
                0u,
                false,
                static_cast<U8>(LLRender::BF_ONE),
                static_cast<U8>(LLRender::BF_ZERO),
                static_cast<U8>(LLRender::BF_ONE),
                static_cast<U8>(LLRender::BF_ZERO),
                0x0Fu,
                false,
                kUiGlBack,
                false,
                true,
                false,
                false,
                D3D12_COMPARISON_FUNC_ALWAYS,
                false,
                true);
            if (!fillPso) return;

            if (fillPso != lastPso)
            {
                cmdList->SetPipelineState(fillPso);
                lastPso = fillPso;
            }
            if (lastGeomMode != 0u)
            {
                cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                lastGeomMode = 0u;
            }
            D3D12_VIEWPORT fillVp{};
            fillVp.TopLeftX = 0.0f;
            fillVp.TopLeftY = 0.0f;
            fillVp.Width = static_cast<float>(fillW);
            fillVp.Height = static_cast<float>(fillH);
            fillVp.MinDepth = 0.0f;
            fillVp.MaxDepth = 1.0f;
            const D3D12_RECT fillSc{0, 0, static_cast<LONG>(fillW), static_cast<LONG>(fillH)};
            bindUiViewportAndScissor(fillVp, fillSc);

            NativeUiDrawCb& cb = cbMapped[cbCursor];
            cb = NativeUiDrawCb{};
            cb.diffuseColor[0] = rgba[0];
            cb.diffuseColor[1] = rgba[1];
            cb.diffuseColor[2] = rgba[2];
            cb.diffuseColor[3] = rgba[3];
            cb.shaderKind = 5u;
            cb.samplerIndex = 0u;
            cb.untextured = 1u;
            cb.offscreenFlipY = 0u;
            cb.reverseZ = 0u;
            cb.pad[0] = 0u;
            cb.pad[1] = 0u;

            const D3D12_GPU_VIRTUAL_ADDRESS cbAddr =
                eng.cbUpload[safeSlot]->GetGPUVirtualAddress() + static_cast<U64>(cbCursor) * sizeof(NativeUiDrawCb);
            ++cbCursor;
            cmdList->SetGraphicsRootConstantBufferView(0u, cbAddr);

            bindUiSrvTable(uiSrvGpuAt(dummySrvIdx));

            cmdList->DrawInstanced(3u, 1u, 0u, 0u);
        };

        if (invalidateUiCacheBecauseEmptySub1)
        {
            snapshotUiCacheBeforeTransition();
            eng.uiCachedLayerValid = false;
            eng.cachedSubpass1Digest = 0u;
            eng.pendingReplayUiCacheValidAfter = false;
            eng.pendingReplayUiCacheDigestAfter = 0u;
            eng.hasUnsubmittedReplay = true;
        eng.pendingReplaySubpass1FullEpoch = eng.activeReplaySubpass1FullEpoch;
        }

        bool fastSkippedCompositeEmitted = false;
        for (std::size_t cmdIdx = 0u; cmdIdx < eng.frameCommands.size(); ++cmdIdx)
        {
            if (fastSkippedThisFrame && subpass1UseCache && subpass1CacheHit &&
                !fastSkippedCompositeEmitted &&
                eng.frameCommands[cmdIdx].subpass >= 2u)
            {
                emitSubpass1CompositeToMain();
                fastSkippedCompositeEmitted = true;
            }
            if (subpass1MissActive && cmdIdx == sub1End)
            {
                emitSubpass1CompositeToMain();
                subpass1MissActive = false;
            }

            if (subpass1UseCache && cmdIdx == sub1Beg)
            {
                if (subpass1CacheHit)
                {
                    emitSubpass1CompositeToMain();
                    cmdIdx = sub1End - 1u;
                    continue;
                }
                if (eng.uiCachedLayerTex && eng.uiCachedLayerRtvHeap)
                {
                    snapshotUiCacheBeforeTransition();
                    eng.pendingReplayUiCacheValidAfter = true;
                    eng.pendingReplayUiCacheDigestAfter = subpass1Digest;
                    transitionResourceIfNeeded(
                        cmdList,
                        eng.uiCachedLayerTex,
                        eng.uiCachedLayerState,
                        D3D12_RESOURCE_STATE_RENDER_TARGET);
                    const D3D12_CPU_DESCRIPTOR_HANDLE cacheRtv =
                        eng.uiCachedLayerRtvHeap->GetCPUDescriptorHandleForHeapStart();
                    cmdList->OMSetRenderTargets(1u, &cacheRtv, FALSE, nullptr);
                    static constexpr float kTransparentCacheClear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                    cmdList->ClearRenderTargetView(cacheRtv, kTransparentCacheClear, 0u, nullptr);
                    activeRttPtr = kUiCachedLayerSentinel;
                    subpass1MissActive = true;
                }
            }

            const auto& cmd = eng.frameCommands[cmdIdx];
            if (cmd.kind == NativeUiCmdKind::RttClear)
            {
                const auto itRtt = eng.rttMap.find(cmd.boundRtt);
                if (itRtt == eng.rttMap.end() ||
                    !itRtt->second.colorTex ||
                    (itRtt->second.useDepth && !itRtt->second.depthTex) ||
                    !eng.rttRtvHeap ||
                    itRtt->second.rtvSlot >= eng.rttRtvCap ||
                    (itRtt->second.depthTex && (!eng.rttDsvHeap || itRtt->second.dsvSlot >= eng.rttDsvCap)))
                {
                    continue;
                }
                auto& rtt = itRtt->second;
                snapshotRttBeforeTransition(cmd.boundRtt, rtt);
                transitionResourceIfNeeded(cmdList, rtt.colorTex, rtt.colorState, D3D12_RESOURCE_STATE_RENDER_TARGET);
                if (rtt.depthTex)
                {
                    transitionResourceIfNeeded(cmdList, rtt.depthTex, rtt.depthState, D3D12_RESOURCE_STATE_DEPTH_WRITE);
                }
                if (cmd.clearColor)
                {
                    D3D12_CPU_DESCRIPTOR_HANDLE rtvH = eng.rttRtvHeap->GetCPUDescriptorHandleForHeapStart();
                    rtvH.ptr += static_cast<SIZE_T>(rtt.rtvSlot) * eng.rttRtvDescSize;
                    if (clearRgbaMatches(cmd.clearRgba, rtt.createdClearRgba))
                    {
                        cmdList->ClearRenderTargetView(rtvH, cmd.clearRgba, 0u, nullptr);
                    }
                    else
                    {
                        if (rtt.depthTex)
                        {
                            D3D12_CPU_DESCRIPTOR_HANDLE dsvH = eng.rttDsvHeap->GetCPUDescriptorHandleForHeapStart();
                            dsvH.ptr += static_cast<SIZE_T>(rtt.dsvSlot) * eng.rttDsvDescSize;
                            cmdList->OMSetRenderTargets(1u, &rtvH, FALSE, &dsvH);
                        }
                        else
                        {
                            cmdList->OMSetRenderTargets(1u, &rtvH, FALSE, nullptr);
                        }
                        emitFullscreenSolidColorFill(
                            cmd.clearRgba,
                            rtt.width,
                            rtt.height,
                            DXGI_FORMAT_R8G8B8A8_UNORM,
                            rtt.depthTex != nullptr);
                        activeRttPtr = cmd.boundRtt;
                    }
                }
                if (cmd.clearDepth && rtt.depthTex)
                {
                    D3D12_CPU_DESCRIPTOR_HANDLE dsvH = eng.rttDsvHeap->GetCPUDescriptorHandleForHeapStart();
                    dsvH.ptr += static_cast<SIZE_T>(rtt.dsvSlot) * eng.rttDsvDescSize;
                    cmdList->ClearDepthStencilView(dsvH, D3D12_CLEAR_FLAG_DEPTH, std::clamp(cmd.clearDepthVal, 0.0f, 1.0f), 0u, 0u, nullptr);
                }
                ++eng.counters.rttClears;
                continue;
            }

            if (cmd.kind == NativeUiCmdKind::MainClear)
            {
                static constexpr float kMainCreatedClearRgba[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                if (cmd.clearColor)
                {
                    if (clearRgbaMatches(cmd.clearRgba, kMainCreatedClearRgba))
                    {
                        cmdList->ClearRenderTargetView(mainRtv, cmd.clearRgba, 0u, nullptr);
                    }
                    else
                    {
                        cmdList->OMSetRenderTargets(1u, &mainRtv, FALSE, optMainDsv);
                        emitFullscreenSolidColorFill(
                            cmd.clearRgba,
                            mainWidth,
                            mainHeight,
                            mainRtvFormat,
                            optMainDsv != nullptr);
                    }
                }
                if (cmd.clearDepth && optMainDsv)
                {
                    const float d = mainReverseZ ? (1.0f - cmd.clearDepthVal) : cmd.clearDepthVal;
                    cmdList->ClearDepthStencilView(*optMainDsv, D3D12_CLEAR_FLAG_DEPTH, std::clamp(d, 0.0f, 1.0f), 0u, 0u, nullptr);
                }
                activeRttPtr = reinterpret_cast<const LLRenderTarget*>(static_cast<std::uintptr_t>(1u));
                ++eng.counters.mainClears;
                continue;
            }

            if (cmd.kind == NativeUiCmdKind::RttCopyToTexture)
            {
                const auto itRtt = eng.rttMap.find(cmd.boundRtt);
                const auto itDst = eng.texMap.find(cmd.dstTexName);
                if (itRtt == eng.rttMap.end() || !itRtt->second.colorTex ||
                    itDst == eng.texMap.end() || !itDst->second.gpuTex)
                {
                    continue;
                }
                auto& srcRtt = itRtt->second;
                auto& dstTex = itDst->second;
                const auto isR8G8B8A8CopyCompatible = [](DXGI_FORMAT f) noexcept -> bool {
                    return f == DXGI_FORMAT_R8G8B8A8_UNORM ||
                           f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ||
                           f == DXGI_FORMAT_R8G8B8A8_TYPELESS ||
                           f == DXGI_FORMAT_R8G8B8A8_UINT ||
                           f == DXGI_FORMAT_R8G8B8A8_SNORM ||
                           f == DXGI_FORMAT_R8G8B8A8_SINT;
                };
                if (dstTex.isCompressed || !isR8G8B8A8CopyCompatible(dstTex.gpuFormat))
                {
                    continue;
                }
                const D3D12_RESOURCE_DESC srcDesc = srcRtt.colorTex->GetDesc();
                const D3D12_RESOURCE_DESC dstDesc = dstTex.gpuTex->GetDesc();
                if (srcDesc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
                    dstDesc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
                    srcDesc.SampleDesc.Count != 1u ||
                    dstDesc.SampleDesc.Count != 1u ||
                    !isR8G8B8A8CopyCompatible(srcDesc.Format) ||
                    !isR8G8B8A8CopyCompatible(dstDesc.Format))
                {
                    continue;
                }
                if (cmd.copySrcX < 0 || cmd.copySrcY < 0 || cmd.copyDstX < 0 || cmd.copyDstY < 0) continue;
                const S32 actualSrcW = static_cast<S32>(std::min<UINT64>(srcDesc.Width, 0x7FFFFFFFull));
                const S32 actualSrcH = static_cast<S32>(std::min<UINT>(srcDesc.Height, 0x7FFFFFFFu));
                const S32 actualDstW = static_cast<S32>(std::min<UINT64>(dstDesc.Width, 0x7FFFFFFFull));
                const S32 actualDstH = static_cast<S32>(std::min<UINT>(dstDesc.Height, 0x7FFFFFFFu));
                const S32 maxSrcW = std::min(static_cast<S32>(srcRtt.width), actualSrcW) - cmd.copySrcX;
                const S32 maxSrcH = std::min(static_cast<S32>(srcRtt.height), actualSrcH) - cmd.copySrcY;
                const S32 maxDstW = std::min(static_cast<S32>(dstTex.gpuWidth), actualDstW) - cmd.copyDstX;
                const S32 maxDstH = std::min(static_cast<S32>(dstTex.gpuHeight), actualDstH) - cmd.copyDstY;
                const S32 copyW = std::min({cmd.copyWidth, maxSrcW, maxDstW});
                const S32 copyH = std::min({cmd.copyHeight, maxSrcH, maxDstH});
                if (copyW <= 0 || copyH <= 0) continue;

                snapshotRttBeforeTransition(cmd.boundRtt, srcRtt);
                snapshotTexBeforeTransition(dstTex, false, 0u);
                transitionResourceIfNeeded(cmdList, srcRtt.colorTex, srcRtt.colorState, D3D12_RESOURCE_STATE_COPY_SOURCE);
                transitionResourceIfNeeded(cmdList, dstTex.gpuTex, dstTex.gpuState, D3D12_RESOURCE_STATE_COPY_DEST);

                D3D12_TEXTURE_COPY_LOCATION dstLoc{};
                dstLoc.pResource = dstTex.gpuTex;
                dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                dstLoc.SubresourceIndex = 0u;

                D3D12_TEXTURE_COPY_LOCATION srcLoc{};
                srcLoc.pResource = srcRtt.colorTex;
                srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                srcLoc.SubresourceIndex = 0u;

                D3D12_BOX srcBox{};
                srcBox.left = static_cast<UINT>(cmd.copySrcX);
                srcBox.top = static_cast<UINT>(cmd.copySrcY);
                srcBox.front = 0u;
                srcBox.right = static_cast<UINT>(cmd.copySrcX + copyW);
                srcBox.bottom = static_cast<UINT>(cmd.copySrcY + copyH);
                srcBox.back = 1u;

                cmdList->CopyTextureRegion(
                    &dstLoc,
                    static_cast<UINT>(cmd.copyDstX),
                    static_cast<UINT>(cmd.copyDstY),
                    0u,
                    &srcLoc,
                    &srcBox);
                transitionResourceIfNeeded(cmdList, dstTex.gpuTex, dstTex.gpuState, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                activeRttPtr = reinterpret_cast<const LLRenderTarget*>(static_cast<std::uintptr_t>(1u));
                ++eng.counters.rttCopies;
                continue;
            }

            // NativeUiCmdKind::UiDraw
            if (cmd.cullEnabled && cmd.cullFaceMode == kUiGlFrontAndBack && cmd.geomMode == 0u)
            {
                continue;
            }

            if (cmd.isRtt3DPreview)
            {
                if (!cmd.boundRtt ||
                    !cb3DMapped ||
                    cb3DCursor >= max3DDrawCmds ||
                    cmd.rtt3DVertexCount == 0u ||
                    static_cast<std::size_t>(cmd.first3DVertex) + cmd.rtt3DVertexCount > eng.frame3DVertices.size() ||
                    cmd.rtt3DPayloadIndex >= eng.frame3DPayloads.size() ||
                    nextSrvIdx + 4u > kUnifiedUiPoolCount)
                {
                    continue;
                }
                const auto itRtt3D = eng.rttMap.find(cmd.boundRtt);
                if (itRtt3D == eng.rttMap.end() ||
                    !itRtt3D->second.colorTex ||
                    (itRtt3D->second.useDepth && !itRtt3D->second.depthTex) ||
                    !eng.rttRtvHeap ||
                    itRtt3D->second.rtvSlot >= eng.rttRtvCap ||
                    (itRtt3D->second.depthTex && (!eng.rttDsvHeap || itRtt3D->second.dsvSlot >= eng.rttDsvCap)))
                {
                    continue;
                }

                const auto& payload = eng.frame3DPayloads[cmd.rtt3DPayloadIndex];
                ID3D12Resource* slotRes[4] = {nullptr, nullptr, nullptr, nullptr};
                DXGI_FORMAT slotFmt[4] = {
                    DXGI_FORMAT_R8G8B8A8_UNORM,
                    DXGI_FORMAT_R8G8B8A8_UNORM,
                    DXGI_FORMAT_R8G8B8A8_UNORM,
                    DXGI_FORMAT_R8G8B8A8_UNORM};
                U32 slotMostMip[4] = {0u, 0u, 0u, 0u};
                U32 slotMipLevels[4] = {1u, 1u, 1u, 1u};
                U32 slotSamplerIdx[4] = {3u, 3u, 3u, 3u};
                bool normalIsBc5 = false;

                auto resolve3DTexSlot = [&](int ti) noexcept -> bool {
                    const auto& ref = payload.pbrTex[ti];
                    if (!ref.present) return false;
                    const bool allowBc5 = (ti == 1);
                    S32 effAddr3 = ref.addressMode;
                    S32 effFilt3 = ref.filterOption;

                    auto tryResolveWorld3D = [&](U64 wKey) noexcept -> bool {
                        if (!optCutoverSt || wKey == 0u) return false;
                        WorldTexRegistryLockGuard regLock(*optCutoverSt);
                        const auto itW = optCutoverSt->directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(wKey));
                        if (itW != optCutoverSt->directPresentWorldTexKeyToSlotIdx.end())
                        {
                            const U32 wi = itW->second;
                            if (wi < kDirectNativeWorldTexSlotCount &&
                                optCutoverSt->directPresentWorldTexKey[wi] == wKey &&
                                optCutoverSt->directPresentWorldTexD3D12[wi] != nullptr &&
                                optCutoverSt->directPresentWorldTexResourceInSrvState[wi] &&
                                optCutoverSt->directPresentWorldTexSubmittedExtent[wi] != 0u)
                            {
                                ID3D12Resource* wRes = optCutoverSt->directPresentWorldTexD3D12[wi];
                                const D3D12_RESOURCE_DESC wDesc = wRes->GetDesc();
                                const bool isBc5 = allowBc5 && (wDesc.Format == DXGI_FORMAT_BC5_UNORM);
                                if (isBc5 || firedodoUiCoreRequireWorldTextureFullChannelsLocked(*optCutoverSt, wi))
                                {
                                    slotRes[ti] = wRes;
                                    slotFmt[ti] = wDesc.Format;
                                    slotMostMip[ti] = 0u;
                                    slotMipLevels[ti] = std::max<U32>(1u, wDesc.MipLevels);
                                    if (isBc5) normalIsBc5 = true;
                                    optCutoverSt->directPresentWorldTexLru[wi] = ++optCutoverSt->directPresentWorldTexLruClock;
                                    optCutoverSt->directPresentWorldTexLastUsedFrame[wi] = curViewerFrame;
                                    if (sNoteUiWorldTexSubmittedFn != nullptr)
                                    {
                                        sNoteUiWorldTexSubmittedFn(*optCutoverSt, wi, curViewerFrame);
                                    }
                                    ++eng.counters.worldFallbackTextureDraws;
                                    return true;
                                }
                            }
                        }
                        if (optCutoverSt->directPresentWantedTexKeyLastFrame.size() > 16384u)
                        {
                            optCutoverSt->directPresentWantedTexKeyLastFrame.clear();
                        }
                        optCutoverSt->directPresentWantedTexKeyLastFrame[static_cast<std::uintptr_t>(wKey)] = curViewerFrame;
                        return false;
                    };

                    const U64 fallbackWorldKey = ref.isUiLayoutTex ? 0u : ref.worldKey;

                    if (!ref.pending && ref.texName != 0u)
                    {
                        const auto itTex = eng.texMap.find(ref.texName);
                        if (itTex != eng.texMap.end() && itTex->second.gpuTex && itTex->second.hasValidContent)
                        {
                            auto& texEntry = itTex->second;
                            const U32 uiMaxExt = std::max(texEntry.width, texEntry.height);
                            bool usedWorldHiRes = false;
                            const U64 checkKey = ref.isUiLayoutTex
                                ? 0u
                                : ((fallbackWorldKey != 0u) ? fallbackWorldKey : texEntry.worldKey);
                            if (optCutoverSt != nullptr && checkKey != 0u)
                            {
                                bool worldLarger = false;
                                {
                                    WorldTexRegistryLockGuard regLock(*optCutoverSt);
                                    const auto itW = optCutoverSt->directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(checkKey));
                                    if (itW != optCutoverSt->directPresentWorldTexKeyToSlotIdx.end())
                                    {
                                        const U32 wi = itW->second;
                                        if (wi < kDirectNativeWorldTexSlotCount &&
                                            optCutoverSt->directPresentWorldTexKey[wi] == checkKey &&
                                            optCutoverSt->directPresentWorldTexD3D12[wi] != nullptr &&
                                            optCutoverSt->directPresentWorldTexResourceInSrvState[wi] &&
                                            optCutoverSt->directPresentWorldTexSubmittedExtent[wi] > uiMaxExt)
                                        {
                                            worldLarger = true;
                                        }
                                    }
                                }
                                if (worldLarger)
                                {
                                    usedWorldHiRes = tryResolveWorld3D(checkKey);
                                }
                            }
                            if (!usedWorldHiRes)
                            {
                                texEntry.lastUiDrawFrame = curViewerFrame;
                                snapshotTexBeforeTransition(texEntry, false, 0u);
                                transitionResourceIfNeeded(cmdList, texEntry.gpuTex, texEntry.gpuState, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                                slotRes[ti] = texEntry.gpuTex;
                                slotFmt[ti] = texEntry.gpuFormat;
                                slotMostMip[ti] = 0u;
                                slotMipLevels[ti] = 1u;
                                effAddr3 = texEntry.addressMode;
                                effFilt3 = texEntry.filterOption;
                            }
                        }
                        else
                        {
                            for (auto& kv : eng.rttMap)
                            {
                                if (kv.first == cmd.boundRtt) continue;
                                auto& sampleRtt = kv.second;
                                if (sampleRtt.colorTexId != 0u && sampleRtt.colorTexId == ref.texName && sampleRtt.colorTex)
                                {
                                    snapshotRttBeforeTransition(kv.first, sampleRtt);
                                    transitionResourceIfNeeded(cmdList, sampleRtt.colorTex, sampleRtt.colorState, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                                    slotRes[ti] = sampleRtt.colorTex;
                                    slotFmt[ti] = DXGI_FORMAT_R8G8B8A8_UNORM;
                                    effAddr3 = 2;
                                    effFilt3 = 1;
                                    break;
                                }
                            }
                        }
                    }

                    if (!slotRes[ti] && fallbackWorldKey != 0u)
                    {
                        (void)tryResolveWorld3D(fallbackWorldKey);
                    }
                    const U32 addrIdx3 = static_cast<U32>(std::clamp<S32>(effAddr3, 0, 2));
                    const U32 filtGrp3 = (effFilt3 != 0) ? 1u : 0u;
                    slotSamplerIdx[ti] = filtGrp3 * 3u + addrIdx3;
                    return slotRes[ti] != nullptr;
                };

                U32 texPresentMask = 0u;
                const int slotLimit = payload.isGltfPbr ? 4 : 1;
                for (int ti = 0; ti < slotLimit; ++ti)
                {
                    if (resolve3DTexSlot(ti))
                    {
                        texPresentMask |= (1u << static_cast<U32>(ti));
                    }
                }
                if (!payload.isGltfPbr && payload.pbrTex[0].present && slotRes[0] == nullptr)
                {
                    ++eng.counters.skippedPendingTextureDraws;
                    continue;
                }

                auto& rtt3D = itRtt3D->second;
                const U32 targetW3 = rtt3D.width;
                const U32 targetH3 = rtt3D.height;
                const bool targetHasDsv3 = (rtt3D.depthTex != nullptr);
                snapshotRttBeforeTransition(cmd.boundRtt, rtt3D);
                transitionResourceIfNeeded(cmdList, rtt3D.colorTex, rtt3D.colorState, D3D12_RESOURCE_STATE_RENDER_TARGET);
                if (rtt3D.depthTex)
                {
                    transitionResourceIfNeeded(cmdList, rtt3D.depthTex, rtt3D.depthState, D3D12_RESOURCE_STATE_DEPTH_WRITE);
                }
                if (activeRttPtr != cmd.boundRtt)
                {
                    D3D12_CPU_DESCRIPTOR_HANDLE rtvH = eng.rttRtvHeap->GetCPUDescriptorHandleForHeapStart();
                    rtvH.ptr += static_cast<SIZE_T>(rtt3D.rtvSlot) * eng.rttRtvDescSize;
                    if (rtt3D.depthTex)
                    {
                        D3D12_CPU_DESCRIPTOR_HANDLE dsvH = eng.rttDsvHeap->GetCPUDescriptorHandleForHeapStart();
                        dsvH.ptr += static_cast<SIZE_T>(rtt3D.dsvSlot) * eng.rttDsvDescSize;
                        cmdList->OMSetRenderTargets(1u, &rtvH, FALSE, &dsvH);
                    }
                    else
                    {
                        cmdList->OMSetRenderTargets(1u, &rtvH, FALSE, nullptr);
                    }
                    activeRttPtr = cmd.boundRtt;
                }

                D3D12_VIEWPORT vp3{};
                vp3.MinDepth = 0.0f;
                vp3.MaxDepth = 1.0f;
                if (cmd.hasCustomViewport && cmd.viewportBox[2] > 0 && cmd.viewportBox[3] > 0)
                {
                    vp3.TopLeftX = static_cast<float>(cmd.viewportBox[0]);
                    vp3.TopLeftY = static_cast<float>(cmd.viewportBox[1]);
                    vp3.Width = static_cast<float>(cmd.viewportBox[2]);
                    vp3.Height = static_cast<float>(cmd.viewportBox[3]);
                }
                else
                {
                    vp3.TopLeftX = 0.0f;
                    vp3.TopLeftY = 0.0f;
                    vp3.Width = static_cast<float>(targetW3);
                    vp3.Height = static_cast<float>(targetH3);
                }

                D3D12_RECT sc3{0, 0, static_cast<LONG>(targetW3), static_cast<LONG>(targetH3)};
                if (cmd.scissorEnabled)
                {
                    if (cmd.scissorBox[2] <= 0 || cmd.scissorBox[3] <= 0) continue;
                    const auto clampCoord3 = [](S64 v, U32 lim) -> LONG {
                        return static_cast<LONG>(std::clamp<S64>(v, 0, static_cast<S64>(lim)));
                    };
                    sc3.left = clampCoord3(cmd.scissorBox[0], targetW3);
                    sc3.top = clampCoord3(cmd.scissorBox[1], targetH3);
                    sc3.right = clampCoord3(static_cast<S64>(cmd.scissorBox[0]) + cmd.scissorBox[2], targetW3);
                    sc3.bottom = clampCoord3(static_cast<S64>(cmd.scissorBox[1]) + cmd.scissorBox[3], targetH3);
                    if (sc3.right <= sc3.left || sc3.bottom <= sc3.top) continue;
                }

                ID3D12PipelineState* pso3 = acquireNativeUi3DPsoLocked(
                    eng,
                    device,
                    DXGI_FORMAT_R8G8B8A8_UNORM,
                    targetHasDsv3,
                    cmd.geomMode,
                    cmd.blendEnabled,
                    cmd.blendColorSrc,
                    cmd.blendColorDst,
                    cmd.blendAlphaSrc,
                    cmd.blendAlphaDst,
                    cmd.colorWriteMask,
                    cmd.cullEnabled,
                    cmd.cullFaceMode,
                    cmd.wireframe,
                    false, // frontCCW=false because offscreenFlipY=1 negates NDC Y
                    cmd.depthEnabled,
                    cmd.depthWrite,
                    mapUiDepthFunc(cmd.depthFunc, false));
                if (!pso3) continue;

                ensure3DPipelineBound();
                if (pso3 != lastPso)
                {
                    cmdList->SetPipelineState(pso3);
                    lastPso = pso3;
                }
                if (cmd.geomMode != lastGeomMode)
                {
                    const D3D_PRIMITIVE_TOPOLOGY topo3 = (cmd.geomMode == 0u)
                        ? D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST
                        : ((cmd.geomMode == 1u) ? D3D_PRIMITIVE_TOPOLOGY_LINELIST : D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
                    cmdList->IASetPrimitiveTopology(topo3);
                    lastGeomMode = cmd.geomMode;
                }
                bindUiViewportAndScissor(vp3, sc3);

                NativeUi3DDrawCb& cb3 = cb3DMapped[cb3DCursor];
                cb3 = NativeUi3DDrawCb{};
                std::memcpy(cb3.mvp, cmd.mvp, sizeof(cb3.mvp));
                std::memcpy(cb3.mv, cmd.mv, sizeof(cb3.mv));
                std::memcpy(cb3.tex0, cmd.tex0, sizeof(cb3.tex0));
                std::memcpy(cb3.diffuseColor, cmd.diffuseColor, sizeof(cb3.diffuseColor));

                // 3x3 cofactor inverse-transpose of MV upper-left 3x3 for non-uniform scale normals
                const float c0x = cmd.mv[0], c0y = cmd.mv[1], c0z = cmd.mv[2];
                const float c1x = cmd.mv[4], c1y = cmd.mv[5], c1z = cmd.mv[6];
                const float c2x = cmd.mv[8], c2y = cmd.mv[9], c2z = cmd.mv[10];
                const float cof0x = c1y * c2z - c1z * c2y;
                const float cof0y = c1z * c2x - c1x * c2z;
                const float cof0z = c1x * c2y - c1y * c2x;
                const float det3 = c0x * cof0x + c0y * cof0y + c0z * cof0z;
                if (std::isfinite(det3) && std::fabs(det3) > 1e-10f)
                {
                    const float invDet = 1.0f / det3;
                    cb3.normalMat[0] = cof0x * invDet;
                    cb3.normalMat[1] = cof0y * invDet;
                    cb3.normalMat[2] = cof0z * invDet;
                    cb3.normalMat[4] = (c2y * c0z - c2z * c0y) * invDet;
                    cb3.normalMat[5] = (c2z * c0x - c2x * c0z) * invDet;
                    cb3.normalMat[6] = (c2x * c0y - c2y * c0x) * invDet;
                    cb3.normalMat[8] = (c0y * c1z - c0z * c1y) * invDet;
                    cb3.normalMat[9] = (c0z * c1x - c0x * c1z) * invDet;
                    cb3.normalMat[10] = (c0x * c1y - c0y * c1x) * invDet;
                }
                else
                {
                    cb3.normalMat[0] = c0x; cb3.normalMat[1] = c0y; cb3.normalMat[2] = c0z;
                    cb3.normalMat[4] = c1x; cb3.normalMat[5] = c1y; cb3.normalMat[6] = c1z;
                    cb3.normalMat[8] = c2x; cb3.normalMat[9] = c2y; cb3.normalMat[10] = c2z;
                }

                cb3.keyLightDirAndSpec[0] = payload.studio.keyLightDirView[0];
                cb3.keyLightDirAndSpec[1] = payload.studio.keyLightDirView[1];
                cb3.keyLightDirAndSpec[2] = payload.studio.keyLightDirView[2];
                cb3.keyLightDirAndSpec[3] = std::max(0.0f, payload.studio.specularStrength);
                cb3.keyLightColorAndShininess[0] = payload.studio.keyLightColor[0];
                cb3.keyLightColorAndShininess[1] = payload.studio.keyLightColor[1];
                cb3.keyLightColorAndShininess[2] = payload.studio.keyLightColor[2];
                cb3.keyLightColorAndShininess[3] = std::max(1.0f, payload.studio.shininess);
                cb3.ambientColorAndFlags[0] = payload.studio.ambientColor[0];
                cb3.ambientColorAndFlags[1] = payload.studio.ambientColor[1];
                cb3.ambientColorAndFlags[2] = payload.studio.ambientColor[2];
                cb3.fillLightColorAndPad[0] = payload.studio.fillLightColor[0];
                cb3.fillLightColorAndPad[1] = payload.studio.fillLightColor[1];
                cb3.fillLightColorAndPad[2] = payload.studio.fillLightColor[2];
                cb3.rimLightColorAndPad[0] = payload.studio.rimLightColor[0];
                cb3.rimLightColorAndPad[1] = payload.studio.rimLightColor[1];
                cb3.rimLightColorAndPad[2] = payload.studio.rimLightColor[2];

                for (int ci = 0; ci < 4; ++ci) cb3.gltfBaseColorFactor[ci] = payload.baseColorFactor[ci];
                cb3.gltfEmissiveAndAlphaCutoff[0] = payload.emissiveFactor[0];
                cb3.gltfEmissiveAndAlphaCutoff[1] = payload.emissiveFactor[1];
                cb3.gltfEmissiveAndAlphaCutoff[2] = payload.emissiveFactor[2];
                cb3.gltfEmissiveAndAlphaCutoff[3] = payload.isGltfPbr ? payload.alphaCutoff : cmd.minimumAlpha;
                cb3.gltfPbrParams[0] = payload.metallicFactor;
                cb3.gltfPbrParams[1] = payload.roughnessFactor;
                cb3.gltfPbrParams[2] = payload.normalScale;
                cb3.gltfPbrParams[3] = payload.occlusionStrength;

                cb3.modeFlags[0] = (cmd.wireframe || cmd.geomMode != 0u) ? 2u : (payload.isGltfPbr ? 1u : 0u);
                cb3.modeFlags[1] = texPresentMask;
                cb3.modeFlags[2] = payload.isGltfPbr
                    ? static_cast<U32>(std::clamp(payload.alphaMode, 0, 2))
                    : ((cmd.shaderKind == 2u) ? 2u : (cmd.blendEnabled ? 1u : 0u));
                if (payload.isOpaqueFullbright)
                {
                    cb3.modeFlags[0] = 2u; // unlit
                    cb3.modeFlags[2] = 0u; // opaque
                }
                cb3.modeFlags[3] =
                    1u | // offscreenFlipY
                    ((!cmd.cullEnabled) ? 4u : 0u) |
                    (normalIsBc5 ? 8u : 0u);
                for (int ti = 0; ti < 4; ++ti) cb3.samplerIndices[ti] = slotSamplerIdx[ti];

                const D3D12_GPU_VIRTUAL_ADDRESS cb3Addr =
                    eng.cb3DUpload[safeSlot]->GetGPUVirtualAddress() + static_cast<U64>(cb3DCursor) * sizeof(NativeUi3DDrawCb);
                ++cb3DCursor;
                cmdList->SetGraphicsRootConstantBufferView(0u, cb3Addr);

                const U32 baseSrv3 = nextSrvIdx;
                nextSrvIdx += 4u;
                for (int ti = 0; ti < 4; ++ti)
                {
                    writeSrvAtSlot(baseSrv3 + static_cast<U32>(ti), slotRes[ti], slotFmt[ti], slotMostMip[ti], slotMipLevels[ti]);
                }
                bindUiSrvTable(uiSrvGpuAt(baseSrv3));

                cmdList->DrawInstanced(cmd.rtt3DVertexCount, 1u, cmd.first3DVertex, 0u);
                ++replayedDraws;
                ++replayed3DDraws;
                if (payload.wasSkinned) ++replayed3DSkinnedDraws;
                if (payload.isGltfPbr) ++replayed3DGltfDraws;
                ++eng.counters.replayedUiDraws;
                continue;
            }

            // Resolve texture or untextured state BEFORE modifying render target state.
            const bool shaderSamplesTex0 = (cmd.shaderKind != 5u);
            const bool isExplicitlyUntextured =
                !cmd.tex0Pending &&
                cmd.tex0Name == 0u &&
                cmd.tex0WorldKey == 0u &&
                !cmd.tex0HadOwner &&
                cmd.tex0OwnerRenderTarget == nullptr;

            ID3D12Resource* resolvedSrvRes = nullptr;
            DXGI_FORMAT resolvedSrvFmt = DXGI_FORMAT_R8G8B8A8_UNORM;
            U32 resolvedMostDetailedMip = 0u;
            U32 resolvedMipLevels = 1u;
            S32 effAddress = cmd.tex0AddressMode;
            S32 effFilter = cmd.tex0FilterOption;

            if (shaderSamplesTex0 && !isExplicitlyUntextured)
            {
                auto tryResolveWorldFallbackSrv = [&](const NativeUiCommand& uiCmd) noexcept -> bool {
                    if (!optCutoverSt || uiCmd.tex0OwnerRenderTarget != nullptr || uiCmd.tex0IsUiLayout)
                    {
                        return false;
                    }
                    const U64 worldKey = uiCmd.tex0WorldKey;
                    if (worldKey == 0u)
                    {
                        return false;
                    }
                    {
                        WorldTexRegistryLockGuard regLock(*optCutoverSt);
                        const auto itW = optCutoverSt->directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(worldKey));
                        if (itW != optCutoverSt->directPresentWorldTexKeyToSlotIdx.end())
                        {
                            const U32 wi = itW->second;
                            if (wi < kDirectNativeWorldTexSlotCount &&
                                optCutoverSt->directPresentWorldTexKey[wi] == worldKey &&
                                optCutoverSt->directPresentWorldTexD3D12[wi] != nullptr &&
                                optCutoverSt->directPresentWorldTexResourceInSrvState[wi] &&
                                optCutoverSt->directPresentWorldTexSubmittedExtent[wi] != 0u &&
                                firedodoUiCoreRequireWorldTextureFullChannelsLocked(*optCutoverSt, wi))
                            {
                                ID3D12Resource* wRes = optCutoverSt->directPresentWorldTexD3D12[wi];
                                const D3D12_RESOURCE_DESC wDesc = wRes->GetDesc();
                                resolvedSrvRes = wRes;
                                resolvedSrvFmt = wDesc.Format;
                                resolvedMostDetailedMip = 0u;
                                resolvedMipLevels = std::max<U32>(1u, wDesc.MipLevels);
                                optCutoverSt->directPresentWorldTexLru[wi] = ++optCutoverSt->directPresentWorldTexLruClock;
                                optCutoverSt->directPresentWorldTexLastUsedFrame[wi] = curViewerFrame;
                                if (sNoteUiWorldTexSubmittedFn != nullptr)
                                {
                                    sNoteUiWorldTexSubmittedFn(*optCutoverSt, wi, curViewerFrame);
                                }
                                ++eng.counters.worldFallbackTextureDraws;
                                return true;
                            }
                        }
                        if (optCutoverSt->directPresentWantedTexKeyLastFrame.size() > 16384u)
                        {
                            optCutoverSt->directPresentWantedTexKeyLastFrame.clear();
                        }
                        optCutoverSt->directPresentWantedTexKeyLastFrame[static_cast<std::uintptr_t>(worldKey)] = curViewerFrame;
                    }
                    return false;
                };

                if (cmd.tex0Pending)
                {
                    if (!tryResolveWorldFallbackSrv(cmd))
                    {
                        ++eng.counters.skippedPendingTextureDraws;
                        continue;
                    }
                }
                else if (cmd.tex0OwnerRenderTarget != nullptr)
                {
                    if (cmd.tex0OwnerRenderTarget == cmd.boundRtt)
                    {
                        ++eng.counters.skippedPendingTextureDraws;
                        continue;
                    }
                    const auto itRtt = eng.rttMap.find(cmd.tex0OwnerRenderTarget);
                    if (itRtt != eng.rttMap.end())
                    {
                        auto& sampleRtt = itRtt->second;
                        if (cmd.tex0BindDepth)
                        {
                            if (sampleRtt.depthTex)
                            {
                                snapshotRttBeforeTransition(cmd.tex0OwnerRenderTarget, sampleRtt);
                                transitionResourceIfNeeded(cmdList, sampleRtt.depthTex, sampleRtt.depthState, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                                resolvedSrvRes = sampleRtt.depthTex;
                                resolvedSrvFmt = DXGI_FORMAT_R32_FLOAT;
                            }
                        }
                        else if (sampleRtt.colorTex)
                        {
                            snapshotRttBeforeTransition(cmd.tex0OwnerRenderTarget, sampleRtt);
                            transitionResourceIfNeeded(cmdList, sampleRtt.colorTex, sampleRtt.colorState, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                            resolvedSrvRes = sampleRtt.colorTex;
                            resolvedSrvFmt = DXGI_FORMAT_R8G8B8A8_UNORM;
                        }
                    }
                    if (!cmd.tex0ExplicitAddress) effAddress = 2; // TAM_CLAMP
                    if (!cmd.tex0ExplicitFilter) effFilter = cmd.tex0BindDepth ? 0 : 1;
                }
                else
                {
                    bool rejectedSelfRtt = false;
                    if (cmd.tex0Name != 0u)
                    {
                        const auto itTex = eng.texMap.find(cmd.tex0Name);
                        if (itTex != eng.texMap.end() && itTex->second.gpuTex && itTex->second.hasValidContent)
                        {
                            auto& texEntry = itTex->second;
                            const U32 uiTexMaxExt = std::max(texEntry.width, texEntry.height);
                            bool preferredWorldFallback = false;
                            if (optCutoverSt != nullptr && !cmd.tex0IsUiLayout &&
                                (cmd.tex0WorldKey != 0u || texEntry.worldKey != 0u))
                            {
                                const U64 wKeyCheck = (cmd.tex0WorldKey != 0u) ? cmd.tex0WorldKey : texEntry.worldKey;
                                if (wKeyCheck != 0u)
                                {
                                    bool shouldTryWorldPrefer = false;
                                    {
                                        WorldTexRegistryLockGuard regLock(*optCutoverSt);
                                        const auto itW = optCutoverSt->directPresentWorldTexKeyToSlotIdx.find(
                                            static_cast<std::uintptr_t>(wKeyCheck));
                                        if (itW != optCutoverSt->directPresentWorldTexKeyToSlotIdx.end())
                                        {
                                            const U32 wi = itW->second;
                                            if (wi < kDirectNativeWorldTexSlotCount &&
                                                optCutoverSt->directPresentWorldTexKey[wi] == wKeyCheck &&
                                                optCutoverSt->directPresentWorldTexD3D12[wi] != nullptr &&
                                                optCutoverSt->directPresentWorldTexResourceInSrvState[wi] &&
                                                optCutoverSt->directPresentWorldTexSubmittedExtent[wi] > uiTexMaxExt &&
                                                firedodoUiCoreRequireWorldTextureFullChannelsLocked(*optCutoverSt, wi))
                                            {
                                                shouldTryWorldPrefer = true;
                                            }
                                        }
                                    }
                                    if (shouldTryWorldPrefer)
                                    {
                                        NativeUiCommand worldCmd = cmd;
                                        worldCmd.tex0WorldKey = wKeyCheck;
                                        preferredWorldFallback = tryResolveWorldFallbackSrv(worldCmd);
                                        if (preferredWorldFallback)
                                        {
                                            if (!cmd.tex0ExplicitAddress) effAddress = texEntry.addressMode;
                                            if (!cmd.tex0ExplicitFilter) effFilter = texEntry.filterOption;
                                        }
                                    }
                                }
                            }
                            if (!preferredWorldFallback)
                            {
                                texEntry.lastUiDrawFrame = curViewerFrame;
                                snapshotTexBeforeTransition(texEntry, false, 0u);
                                transitionResourceIfNeeded(cmdList, texEntry.gpuTex, texEntry.gpuState, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                                resolvedSrvRes = texEntry.gpuTex;
                                resolvedSrvFmt = texEntry.gpuFormat;
                                resolvedMostDetailedMip = 0u;
                                resolvedMipLevels = 1u;
                                if (!cmd.tex0ExplicitAddress) effAddress = texEntry.addressMode;
                                if (!cmd.tex0ExplicitFilter) effFilter = texEntry.filterOption;
                            }
                        }
                        else
                        {
                            for (auto& kv : eng.rttMap)
                            {
                                auto& sampleRtt = kv.second;
                                const bool matchColor = (sampleRtt.colorTexId != 0u && sampleRtt.colorTexId == cmd.tex0Name);
                                const bool matchDepth = (!matchColor && sampleRtt.depthTexId != 0u && sampleRtt.depthTexId == cmd.tex0Name);
                                if (!matchColor && !matchDepth) continue;
                                if (kv.first == cmd.boundRtt)
                                {
                                    rejectedSelfRtt = true;
                                    break;
                                }
                                if (matchDepth)
                                {
                                    if (sampleRtt.depthTex)
                                    {
                                        snapshotRttBeforeTransition(kv.first, sampleRtt);
                                        transitionResourceIfNeeded(cmdList, sampleRtt.depthTex, sampleRtt.depthState, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                                        resolvedSrvRes = sampleRtt.depthTex;
                                        resolvedSrvFmt = DXGI_FORMAT_R32_FLOAT;
                                        if (!cmd.tex0ExplicitAddress) effAddress = 2; // TAM_CLAMP
                                        if (!cmd.tex0ExplicitFilter) effFilter = 0; // TFO_POINT
                                    }
                                }
                                else if (sampleRtt.colorTex)
                                {
                                    snapshotRttBeforeTransition(kv.first, sampleRtt);
                                    transitionResourceIfNeeded(cmdList, sampleRtt.colorTex, sampleRtt.colorState, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                                    resolvedSrvRes = sampleRtt.colorTex;
                                    resolvedSrvFmt = DXGI_FORMAT_R8G8B8A8_UNORM;
                                    if (!cmd.tex0ExplicitAddress) effAddress = 2; // TAM_CLAMP
                                    if (!cmd.tex0ExplicitFilter) effFilter = 1; // TFO_BILINEAR
                                }
                                break;
                            }
                        }
                    }
                    if (rejectedSelfRtt)
                    {
                        ++eng.counters.skippedPendingTextureDraws;
                        continue;
                    }
                    if (!resolvedSrvRes)
                    {
                        (void)tryResolveWorldFallbackSrv(cmd);
                    }
                }

                if (!resolvedSrvRes)
                {
                    // Strictly skip draws whose bound texture is pending/non-resident (zero white placeholder substitution).
                    ++eng.counters.skippedPendingTextureDraws;
                    continue;
                }
            }
            else if (isExplicitlyUntextured && shaderSamplesTex0)
            {
                ++eng.counters.untexturedUiDraws;
            }

            // Opt-in evidence for NPOT camera/movement images: compare UIImage clipping
            // with the captured UV/matrix and the resource actually selected for replay.
            static const bool uiMappingDiagnostics = []() noexcept {
                const char* value = std::getenv("FIREDODO_FAS20_UI_DIAGNOSTICS");
                return value && value[0] == '1' && value[1] == '\0';
            }();
            struct UiMappingDiagnosticState { U32 texName = 0u; U64 digest = 0u; };
            static std::array<UiMappingDiagnosticState, 64u> uiMappingDiagnosticStates{};
            static U32 uiMappingDiagnosticCount = 0u; // Protected by eng.mutex, like replay itself.
            if (uiMappingDiagnostics && uiMappingDiagnosticCount < 64u && resolvedSrvRes && cmd.tex0DiagWanted)
            {
                const D3D12_RESOURCE_DESC diagnosticDesc = resolvedSrvRes->GetDesc();
                const auto diagnosticEntry = eng.texMap.find(cmd.tex0Name);
                const bool ownedUi = diagnosticEntry != eng.texMap.end() &&
                    diagnosticEntry->second.gpuTex == resolvedSrvRes;
                const U32 uiWidth = diagnosticEntry != eng.texMap.end() ? diagnosticEntry->second.width : 0u;
                const U32 uiHeight = diagnosticEntry != eng.texMap.end() ? diagnosticEntry->second.height : 0u;
                const bool cpuDropped = diagnosticEntry != eng.texMap.end() && diagnosticEntry->second.cpuBytesDropped;
                const U64 cpuBytes = diagnosticEntry != eng.texMap.end() ? diagnosticEntry->second.cpuBytes.size() : 0u;
                float uvBounds[4] = {0.f, 0.f, 0.f, 0.f};
                const std::size_t firstVertex = cmd.firstExpandedVertex;
                const std::size_t endVertex = std::min<std::size_t>(
                    eng.frameVertices.size(), firstVertex + cmd.expandedVertexCount);
                if (firstVertex < endVertex)
                {
                    uvBounds[0] = uvBounds[2] = eng.frameVertices[firstVertex].uv[0];
                    uvBounds[1] = uvBounds[3] = eng.frameVertices[firstVertex].uv[1];
                    for (std::size_t vi = firstVertex + 1u; vi < endVertex; ++vi)
                    {
                        uvBounds[0] = std::min(uvBounds[0], eng.frameVertices[vi].uv[0]);
                        uvBounds[1] = std::min(uvBounds[1], eng.frameVertices[vi].uv[1]);
                        uvBounds[2] = std::max(uvBounds[2], eng.frameVertices[vi].uv[0]);
                        uvBounds[3] = std::max(uvBounds[3], eng.frameVertices[vi].uv[1]);
                    }
                }
                const U64 diagnosticWords[] = {
                    diagnosticDesc.Width, diagnosticDesc.Height, resolvedMostDetailedMip, resolvedMipLevels,
                    uiWidth, uiHeight, cpuDropped ? 1ull : 0ull, cpuBytes, ownedUi ? 1ull : 0ull,
                    cmd.shaderKind, cmd.subpass};
                const U64 diagnosticDigest =
                    XXH3_64bits(diagnosticWords, sizeof(diagnosticWords)) ^
                    XXH3_64bits(cmd.tex0, sizeof(cmd.tex0)) ^ XXH3_64bits(uvBounds, sizeof(uvBounds));
                auto stateIt = std::find_if(uiMappingDiagnosticStates.begin(), uiMappingDiagnosticStates.end(),
                    [&](const UiMappingDiagnosticState& state) { return state.texName == cmd.tex0Name; });
                if (stateIt == uiMappingDiagnosticStates.end())
                {
                    stateIt = std::find_if(uiMappingDiagnosticStates.begin(), uiMappingDiagnosticStates.end(),
                        [](const UiMappingDiagnosticState& state) { return state.texName == 0u; });
                }
                if (stateIt != uiMappingDiagnosticStates.end() &&
                    (stateIt->texName == 0u || stateIt->digest != diagnosticDigest))
                {
                    *stateIt = {cmd.tex0Name, diagnosticDigest};
                    ++uiMappingDiagnosticCount;
                    LL_INFOS("Firedodo") << "[Fas20UiReplayMapping] url=" << cmd.tex0DiagShortName
                        << " frame=" << curViewerFrame << " texName=" << cmd.tex0Name
                        << " original=" << cmd.tex0DiagOrigW << "x" << cmd.tex0DiagOrigH
                        << " full=" << cmd.tex0DiagFullW << "x" << cmd.tex0DiagFullH
                        << " ui=" << uiWidth << "x" << uiHeight
                        << " srv=" << (ownedUi ? "ui" : "world-or-rtt")
                        << " srvSize=" << diagnosticDesc.Width << "x" << diagnosticDesc.Height
                        << " mip=" << resolvedMostDetailedMip << "/" << resolvedMipLevels
                        << " cpuDropped=" << cpuDropped << " cpuBytes=" << cpuBytes
                        << " uvMinMax=" << uvBounds[0] << "," << uvBounds[1] << "," << uvBounds[2] << "," << uvBounds[3]
                        << " texMatrix=" << cmd.tex0[0] << "," << cmd.tex0[4] << "," << cmd.tex0[12]
                        << "," << cmd.tex0[1] << "," << cmd.tex0[5] << "," << cmd.tex0[13]
                        << " shader=" << cmd.shaderKind << " subpass=" << (U32)cmd.subpass
                        << " sampler=" << effAddress << "," << effFilter << LL_ENDL;
                }
            }

            // Resolve target RTV/DSV, dimensions, viewport, and scissor.
            const bool inSubpass1CacheMiss = subpass1MissActive && (cmdIdx >= sub1Beg && cmdIdx < sub1End);
            const bool isOffscreen = (!inSubpass1CacheMiss) && (cmd.boundRtt != nullptr);
            U32 targetW = mainWidth;
            U32 targetH = mainHeight;
            DXGI_FORMAT targetFmt = inSubpass1CacheMiss ? DXGI_FORMAT_R8G8B8A8_UNORM : mainRtvFormat;
            bool targetHasDsv = inSubpass1CacheMiss ? false : (optMainDsv != nullptr);
            const bool effReverseZ = (!isOffscreen && !inSubpass1CacheMiss) && mainReverseZ;

            if (inSubpass1CacheMiss)
            {
                if (activeRttPtr != kUiCachedLayerSentinel && eng.uiCachedLayerRtvHeap)
                {
                    const D3D12_CPU_DESCRIPTOR_HANDLE cacheRtv =
                        eng.uiCachedLayerRtvHeap->GetCPUDescriptorHandleForHeapStart();
                    cmdList->OMSetRenderTargets(1u, &cacheRtv, FALSE, nullptr);
                    activeRttPtr = kUiCachedLayerSentinel;
                }
            }
            else if (isOffscreen)
            {
                const auto itRtt = eng.rttMap.find(cmd.boundRtt);
                if (itRtt == eng.rttMap.end() ||
                    !itRtt->second.colorTex ||
                    (itRtt->second.useDepth && !itRtt->second.depthTex) ||
                    !eng.rttRtvHeap ||
                    itRtt->second.rtvSlot >= eng.rttRtvCap ||
                    (itRtt->second.depthTex && (!eng.rttDsvHeap || itRtt->second.dsvSlot >= eng.rttDsvCap)))
                {
                    continue;
                }
                auto& rtt = itRtt->second;
                targetW = rtt.width;
                targetH = rtt.height;
                targetFmt = DXGI_FORMAT_R8G8B8A8_UNORM;
                targetHasDsv = (rtt.depthTex != nullptr);
                snapshotRttBeforeTransition(cmd.boundRtt, rtt);
                transitionResourceIfNeeded(cmdList, rtt.colorTex, rtt.colorState, D3D12_RESOURCE_STATE_RENDER_TARGET);
                if (rtt.depthTex)
                {
                    transitionResourceIfNeeded(cmdList, rtt.depthTex, rtt.depthState, D3D12_RESOURCE_STATE_DEPTH_WRITE);
                }
                if (activeRttPtr != cmd.boundRtt)
                {
                    D3D12_CPU_DESCRIPTOR_HANDLE rtvH = eng.rttRtvHeap->GetCPUDescriptorHandleForHeapStart();
                    rtvH.ptr += static_cast<SIZE_T>(rtt.rtvSlot) * eng.rttRtvDescSize;
                    if (rtt.depthTex)
                    {
                        D3D12_CPU_DESCRIPTOR_HANDLE dsvH = eng.rttDsvHeap->GetCPUDescriptorHandleForHeapStart();
                        dsvH.ptr += static_cast<SIZE_T>(rtt.dsvSlot) * eng.rttDsvDescSize;
                        cmdList->OMSetRenderTargets(1u, &rtvH, FALSE, &dsvH);
                    }
                    else
                    {
                        cmdList->OMSetRenderTargets(1u, &rtvH, FALSE, nullptr);
                    }
                    activeRttPtr = cmd.boundRtt;
                }
            }
            else if (activeRttPtr != nullptr)
            {
                cmdList->OMSetRenderTargets(1u, &mainRtv, FALSE, optMainDsv);
                activeRttPtr = nullptr;
            }

            D3D12_VIEWPORT vp{};
            vp.MinDepth = 0.0f;
            vp.MaxDepth = 1.0f;
            if (cmd.hasCustomViewport && cmd.viewportBox[2] > 0 && cmd.viewportBox[3] > 0)
            {
                vp.TopLeftX = static_cast<float>(cmd.viewportBox[0]);
                vp.TopLeftY = isOffscreen
                    ? static_cast<float>(cmd.viewportBox[1])
                    : static_cast<float>(static_cast<S32>(targetH) - cmd.viewportBox[1] - cmd.viewportBox[3]);
                vp.Width = static_cast<float>(cmd.viewportBox[2]);
                vp.Height = static_cast<float>(cmd.viewportBox[3]);
            }
            else
            {
                vp.TopLeftX = 0.0f;
                vp.TopLeftY = 0.0f;
                vp.Width = static_cast<float>(targetW);
                vp.Height = static_cast<float>(targetH);
            }

            D3D12_RECT sc{0, 0, static_cast<LONG>(targetW), static_cast<LONG>(targetH)};
            if (cmd.scissorEnabled)
            {
                if (cmd.scissorBox[2] <= 0 || cmd.scissorBox[3] <= 0) continue;
                const auto clampCoord = [](S64 v, U32 lim) -> LONG {
                    return static_cast<LONG>(std::clamp<S64>(v, 0, static_cast<S64>(lim)));
                };
                const S64 sx = cmd.scissorBox[0];
                const S64 sy = cmd.scissorBox[1];
                const S64 sw = cmd.scissorBox[2];
                const S64 sh = cmd.scissorBox[3];
                if (isOffscreen)
                {
                    sc.left = clampCoord(sx, targetW);
                    sc.top = clampCoord(sy, targetH);
                    sc.right = clampCoord(sx + sw, targetW);
                    sc.bottom = clampCoord(sy + sh, targetH);
                }
                else
                {
                    sc.left = clampCoord(sx, targetW);
                    sc.top = clampCoord(static_cast<S64>(targetH) - sy - sh, targetH);
                    sc.right = clampCoord(sx + sw, targetW);
                    sc.bottom = clampCoord(static_cast<S64>(targetH) - sy, targetH);
                }
                if (sc.right <= sc.left || sc.bottom <= sc.top) continue;
            }

            const bool frontCCW = !isOffscreen;
            const bool usePremultCoverageTarget = inSubpass1CacheMiss || (!isOffscreen && mainTargetIsPremultUiLayer);
            ID3D12PipelineState* pso = acquireNativeUiPsoLocked(
                eng,
                device,
                targetFmt,
                targetHasDsv,
                cmd.geomMode,
                cmd.blendEnabled,
                cmd.blendColorSrc,
                cmd.blendColorDst,
                cmd.blendAlphaSrc,
                cmd.blendAlphaDst,
                cmd.colorWriteMask,
                cmd.cullEnabled,
                cmd.cullFaceMode,
                cmd.wireframe,
                frontCCW,
                cmd.depthEnabled,
                cmd.depthWrite,
                mapUiDepthFunc(cmd.depthFunc, effReverseZ),
                usePremultCoverageTarget,
                false);
            if (!pso) continue;

            ensure2DPipelineBound();
            if (pso != lastPso)
            {
                cmdList->SetPipelineState(pso);
                lastPso = pso;
            }
            if (cmd.geomMode != lastGeomMode)
            {
                const D3D_PRIMITIVE_TOPOLOGY topo = (cmd.geomMode == 0u)
                    ? D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST
                    : ((cmd.geomMode == 1u) ? D3D_PRIMITIVE_TOPOLOGY_LINELIST : D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
                cmdList->IASetPrimitiveTopology(topo);
                lastGeomMode = cmd.geomMode;
            }

            bindUiViewportAndScissor(vp, sc);

            const U32 addrIdx = static_cast<U32>(std::clamp<S32>(effAddress, 0, 2));
            const U32 filtGroup = (effFilter != 0) ? 1u : 0u;
            const U32 samplerIdx = filtGroup * 3u + addrIdx;

            const bool isOpaquePremultDraw =
                cmd.forceOpaqueAlpha ||
                (usePremultCoverageTarget &&
                 (!cmd.blendEnabled ||
                  (mapUiBlendFactorColor(cmd.blendColorSrc) == D3D12_BLEND_ONE &&
                   mapUiBlendFactorColor(cmd.blendColorDst) == D3D12_BLEND_ZERO)));

            NativeUiDrawCb& cb = cbMapped[cbCursor];
            std::memcpy(cb.mvp, cmd.mvp, sizeof(cb.mvp));
            std::memcpy(cb.mv, cmd.mv, sizeof(cb.mv));
            std::memcpy(cb.tex0, cmd.tex0, sizeof(cb.tex0));
            std::memcpy(cb.diffuseColor, cmd.diffuseColor, sizeof(cb.diffuseColor));
            std::memcpy(cb.clipPlane, cmd.clipPlane, sizeof(cb.clipPlane));
            cb.minimumAlpha = cmd.minimumAlpha;
            cb.shaderKind = cmd.shaderKind;
            cb.samplerIndex = samplerIdx;
            cb.untextured = (isExplicitlyUntextured || !shaderSamplesTex0) ? 1u : 0u;
            cb.offscreenFlipY = isOffscreen ? 1u : 0u;
            cb.reverseZ = effReverseZ ? 1u : 0u;
            cb.pad[0] = isOpaquePremultDraw ? 1u : 0u;
            cb.pad[1] = cmd.hudPsFlags;

            const D3D12_GPU_VIRTUAL_ADDRESS cbAddr =
                eng.cbUpload[safeSlot]->GetGPUVirtualAddress() + static_cast<U64>(cbCursor) * sizeof(NativeUiDrawCb);
            ++cbCursor;
            cmdList->SetGraphicsRootConstantBufferView(0u, cbAddr);

            const U32 srvIdx = getOrCreateSrv(resolvedSrvRes, resolvedSrvFmt, resolvedMostDetailedMip, resolvedMipLevels);
            bindUiSrvTable(uiSrvGpuAt(srvIdx));

            const U32 drawFirstVert =
                (elideSub1Verts && cmdIdx >= sub1End && cmd.firstExpandedVertex >= elidedVertCount)
                    ? (cmd.firstExpandedVertex - elidedVertCount)
                    : cmd.firstExpandedVertex;
            cmdList->DrawInstanced(cmd.expandedVertexCount, 1u, drawFirstVert, 0u);
            if (const auto probe = sHudMaskHighlightProbeForTest;
                probe && resolvedSrvRes && srvIdx != dummySrvIdx && isBlueHighlightDraw(cmd))
            {
                // Compare in recorded coordinates even when replay elides cached UI vertices.
                probe(true, cmd.tex0Name, cmd.firstExpandedVertex, cmd.expandedVertexCount);
            }
            ++replayedDraws;
            ++eng.counters.replayedUiDraws;
        }

        if (subpass1MissActive)
        {
            emitSubpass1CompositeToMain();
            subpass1MissActive = false;
        }
        if (fastSkippedThisFrame && subpass1UseCache && subpass1CacheHit && !fastSkippedCompositeEmitted)
        {
            emitSubpass1CompositeToMain();
            fastSkippedCompositeEmitted = true;
        }

        if (cbMapped)
        {
            eng.cbUpload[safeSlot]->Unmap(0u, nullptr);
        }
        if (cb3DMapped)
        {
            eng.cb3DUpload[safeSlot]->Unmap(0u, nullptr);
        }
        if (activeRttPtr != nullptr)
        {
            cmdList->OMSetRenderTargets(1u, &mainRtv, FALSE, optMainDsv);
        }

        if (optCutoverSt != nullptr)
        {
            U32 hudSubpass0Draws = 0u;
            for (const auto& c : eng.frameCommands)
            {
                if (c.kind == NativeUiCmdKind::UiDraw && !c.isRtt3DPreview && c.boundRtt == nullptr && c.subpass == 0u)
                {
                    ++hudSubpass0Draws;
                }
            }
            sFas18Telemetry.hudAttachmentDrawsLastFrame.store(hudSubpass0Draws, std::memory_order_relaxed);

            firedodoUiCoreSetRtt3DPreviewDraws(replayed3DDraws, replayed3DSkinnedDraws, replayed3DGltfDraws);
        }

        eng.frameVertices.clear();
        eng.frame3DVertices.clear();
        eng.frame3DPayloads.clear();
        eng.frameCommands.clear();
        return replayedDraws;
    }

} // namespace

    void releaseNativeD3D12UiEngineGpuResources() noexcept
    {
        {
            auto& eng = uiEngine();
            std::lock_guard<std::mutex> lock(eng.mutex);

            eng.pendingReplayTexMutations.clear();
            eng.pendingReplayRttMutations.clear();
            eng.hasUnsubmittedReplay = false;
            eng.pendingReplayCanDropCpuBytes = false;
            eng.hasPendingCpuDrops = false;

            for (auto& obj : eng.pendingRetireThisSubmission)
            {
                if (obj) obj->Release();
            }
            eng.pendingRetireThisSubmission.clear();
            for (auto& r : eng.retiredQueue)
            {
                if (r.obj)
                {
                    r.obj->Release();
                    ++eng.counters.retiredResources;
                }
            }
            eng.retiredQueue.clear();

            for (auto& kv : eng.texMap)
            {
                if (kv.second.gpuTex)
                {
                    kv.second.gpuTex->Release();
                    kv.second.gpuTex = nullptr;
                }
                kv.second.gpuAllocBytes = 0u;
                kv.second.gpuWidth = 0u;
                kv.second.gpuHeight = 0u;
                kv.second.gpuFormat = DXGI_FORMAT_UNKNOWN;
                kv.second.gpuState = D3D12_RESOURCE_STATE_COMMON;
                kv.second.pendingUploadFence = 0u;
                kv.second.pendingUploadFenceRev = 0u;
                if (kv.second.hasValidContent && !kv.second.cpuBytes.empty())
                {
                    kv.second.dirty = true;
                    kv.second.cpuBytesDropped = false;
                }
                else
                {
                    kv.second.hasValidContent = false;
                    kv.second.dirty = false;
                    kv.second.cpuBytesDropped = false;
                    kv.second.pendingSubRects.clear();
                }
            }

            for (auto& kv : eng.rttMap)
            {
                if (kv.second.colorTex)
                {
                    kv.second.colorTex->Release();
                    kv.second.colorTex = nullptr;
                }
                kv.second.colorAllocBytes = 0u;
                if (kv.second.depthTex)
                {
                    kv.second.depthTex->Release();
                    kv.second.depthTex = nullptr;
                }
                kv.second.depthAllocBytes = 0u;
                kv.second.rtvSlot = 0xFFFFFFFFu;
                kv.second.dsvSlot = 0xFFFFFFFFu;
            }

            if (eng.rttRtvHeap)
            {
                eng.rttRtvHeap->Release();
                eng.rttRtvHeap = nullptr;
            }
            eng.rttRtvCap = 0u;
            eng.freeRttRtvSlots.clear();

            if (eng.rttDsvHeap)
            {
                eng.rttDsvHeap->Release();
                eng.rttDsvHeap = nullptr;
            }
            eng.rttDsvCap = 0u;
            eng.freeRttDsvSlots.clear();

            if (eng.uiCachedLayerTex)
            {
                eng.uiCachedLayerTex->Release();
                eng.uiCachedLayerTex = nullptr;
            }
            if (eng.uiCachedLayerRtvHeap)
            {
                eng.uiCachedLayerRtvHeap->Release();
                eng.uiCachedLayerRtvHeap = nullptr;
            }
            eng.uiCachedLayerAllocBytes = 0u;
            eng.uiCachedLayerWidth = 0u;
            eng.uiCachedLayerHeight = 0u;
            eng.uiCachedLayerState = D3D12_RESOURCE_STATE_COMMON;
            eng.uiCachedLayerValid = false;
            eng.cachedSubpass1Digest = 0u;
            eng.uiSubpass1SealedFullEpoch = 0u;
            eng.uiSubpass1CommittedFullEpoch = 0u;
            eng.activeReplaySubpass1FullEpoch = 0u;
            eng.pendingReplaySubpass1FullEpoch = 0u;
            eng.lastCommittedSubpass1Demotions = 0u;
            eng.lastCommittedDemotedCmdIndices.clear();
            eng.pendingReplayTouchedUiCache = false;

            for (U32 i = 0u; i < NativeD3D12UiEngine::kSlotCount; ++i)
            {
                if (eng.texUploadArena[i])
                {
                    eng.texUploadArena[i]->Release();
                    eng.texUploadArena[i] = nullptr;
                }
                eng.texUploadCap[i] = 0u;
                eng.texUploadIdleFrames[i] = 0u;

                if (eng.vbUpload[i])
                {
                    eng.vbUpload[i]->Release();
                    eng.vbUpload[i] = nullptr;
                }
                eng.vbUploadCap[i] = 0u;
                eng.vbUploadIdleFrames[i] = 0u;

                if (eng.cbUpload[i])
                {
                    eng.cbUpload[i]->Release();
                    eng.cbUpload[i] = nullptr;
                }
                eng.cbUploadCap[i] = 0u;

                if (eng.vb3DUpload[i])
                {
                    eng.vb3DUpload[i]->Release();
                    eng.vb3DUpload[i] = nullptr;
                }
                eng.vb3DUploadCap[i] = 0u;
                eng.vb3DUploadIdleFrames[i] = 0u;

                if (eng.cb3DUpload[i])
                {
                    eng.cb3DUpload[i]->Release();
                    eng.cb3DUpload[i] = nullptr;
                }
                eng.cb3DUploadCap[i] = 0u;
            }

            for (auto& kv : eng.psoCache)
            {
                if (kv.second) kv.second->Release();
            }
            eng.psoCache.clear();
            for (auto& kv : eng.pso3DCache)
            {
                if (kv.second) kv.second->Release();
            }
            eng.pso3DCache.clear();
            if (eng.rootSig)
            {
                eng.rootSig->Release();
                eng.rootSig = nullptr;
            }
            if (eng.rootSig3D)
            {
                eng.rootSig3D->Release();
                eng.rootSig3D = nullptr;
            }
            eng.boundDevice = nullptr;
            eng.frameVertices.clear();
            eng.frame3DVertices.clear();
            eng.frame3DPayloads.clear();
            eng.frameCommands.clear();
        }
        firedodoUiCoreReapEmptyTextureSlabs(1u);
    }

    void clearNativeD3D12UiEngineCpuMaps() noexcept
    {
        auto& eng = uiEngine();
        std::lock_guard<std::mutex> lock(eng.mutex);
        for (auto& kv : eng.texMap)
        {
            if (kv.second.gpuTex)
            {
                kv.second.gpuTex->Release();
                kv.second.gpuTex = nullptr;
            }
        }
        for (auto& kv : eng.rttMap)
        {
            if (kv.second.colorTex)
            {
                kv.second.colorTex->Release();
                kv.second.colorTex = nullptr;
            }
            if (kv.second.depthTex)
            {
                kv.second.depthTex->Release();
                kv.second.depthTex = nullptr;
            }
        }
        eng.texMap.clear();
        eng.hudSliceCache.clear();
        eng.hudSliceCacheTotalVerts = 0u;
        eng.residentWorldMediaPaints.clear();
        sResidentWorldMediaPending.store(false, std::memory_order_release);
        eng.rttMap.clear();
        eng.currentBoundRtt = nullptr;
        eng.pendingReplayTexMutations.clear();
        eng.pendingReplayRttMutations.clear();
        eng.pendingReplaySubpass1FullEpoch = 0u;
        eng.hasUnsubmittedReplay = false;
        eng.pendingReplayCanDropCpuBytes = false;
        eng.hasPendingCpuDrops = false;
        eng.frameVertices.clear();
        eng.frame3DVertices.clear();
        eng.frame3DPayloads.clear();
        eng.frameCommands.clear();
    }

    void retireNativeD3D12UiEngineCompletedResources(U64 completedFenceVal) noexcept
    {
        bool releasedAny = false;
        {
            auto& eng = uiEngine();
            std::lock_guard<std::mutex> lock(eng.mutex);
            if (eng.hasPendingCpuDrops)
            {
                bool stillHasPending = false;
                for (auto& kv : eng.texMap)
                {
                    auto& entry = kv.second;
                    if (entry.pendingUploadFence == 0u) continue;
                    if (entry.pendingUploadFence <= completedFenceVal)
                    {
                        if (!entry.dirty &&
                            entry.gpuTex != nullptr &&
                            (entry.allowCpuDrop || entry.isCompressed) &&
                            entry.revision == entry.pendingUploadFenceRev &&
                            entry.pendingSubRects.empty() &&
                            !entry.cpuBytes.empty())
                        {
                            (void)reclaimUiEntryCpuBytesLocked(entry);
                        }
                        entry.pendingUploadFence = 0u;
                        entry.pendingUploadFenceRev = 0u;
                    }
                    else
                    {
                        stillHasPending = true;
                    }
                }
                eng.hasPendingCpuDrops = stillHasPending;
            }
            if (!eng.retiredQueue.empty())
            {
                std::size_t writeIdx = 0u;
                for (std::size_t i = 0u; i < eng.retiredQueue.size(); ++i)
                {
                    auto& item = eng.retiredQueue[i];
                    if (item.fenceVal != 0u && item.fenceVal <= completedFenceVal)
                    {
                        if (item.obj)
                        {
                            item.obj->Release();
                            ++eng.counters.retiredResources;
                            releasedAny = true;
                        }
                    }
                    else
                    {
                        eng.retiredQueue[writeIdx++] = item;
                    }
                }
                eng.retiredQueue.resize(writeIdx);
            }
        }
        if (releasedAny)
        {
            firedodoUiCoreReapEmptyTextureSlabs(1u);
        }
    }

    void flushIdleNativeD3D12UiEnginePendingRetires() noexcept
    {
        bool releasedAny = false;
        {
            auto& eng = uiEngine();
            std::lock_guard<std::mutex> lock(eng.mutex);
            if (eng.hasUnsubmittedReplay || eng.pendingRetireThisSubmission.empty()) return;
            for (IUnknown* obj : eng.pendingRetireThisSubmission)
            {
                if (obj)
                {
                    obj->Release();
                    ++eng.counters.retiredResources;
                    releasedAny = true;
                }
            }
            eng.pendingRetireThisSubmission.clear();
        }
        if (releasedAny)
        {
            firedodoUiCoreReapEmptyTextureSlabs(1u);
        }
    }

    void rollbackUnsubmittedNativeD3D12UiEngineReplay() noexcept
    {
        auto& eng = uiEngine();
        std::lock_guard<std::mutex> lock(eng.mutex);
        if (!eng.hasUnsubmittedReplay) return;
        for (const auto& mut : eng.pendingReplayTexMutations)
        {
            const auto it = eng.texMap.find(mut.texName);
            if (it != eng.texMap.end() && it->second.gpuTex == mut.gpuTex)
            {
                it->second.gpuState = mut.prevGpuState;
            }
        }
        for (const auto& mut : eng.pendingReplayRttMutations)
        {
            const auto it = eng.rttMap.find(mut.target);
            if (it != eng.rttMap.end())
            {
                if (it->second.colorTex == mut.colorTex)
                {
                    it->second.colorState = mut.prevColorState;
                }
                if (it->second.depthTex == mut.depthTex)
                {
                    it->second.depthState = mut.prevDepthState;
                }
            }
        }
        if (eng.pendingReplayTouchedUiCache)
        {
            eng.uiCachedLayerState = eng.pendingReplayPrevUiCacheState;
            eng.pendingReplayTouchedUiCache = false;
        }
        eng.pendingReplayTexMutations.clear();
        eng.pendingReplayRttMutations.clear();
        eng.pendingReplaySubpass1FullEpoch = 0u;
        eng.hasUnsubmittedReplay = false;
        eng.pendingReplayCanDropCpuBytes = false;
    }

    U32 replayNativeD3D12UiEngineCommandsLocked(
        FiredodoD3D12NativeCutoverState& st,
        ID3D12GraphicsCommandList* cmdList,
        U32 slot,
        U32 mainWidth,
        U32 mainHeight,
        DXGI_FORMAT mainRtvFormat,
        D3D12_CPU_DESCRIPTOR_HANDLE mainRtv,
        D3D12_CPU_DESCRIPTOR_HANDLE mainDsv,
        bool reverseZ,
        bool mainTargetIsPremultUiLayer,
        double* outMaintScanMs) noexcept
    {
        auto& eng = uiEngine();
        std::lock_guard<std::mutex> lock(eng.mutex);

        struct ScopedUiSlotSwap
        {
            NativeD3D12UiEngine& e;
            CutoverUiEngineFrameSlot* uiSlot = nullptr;
            std::vector<NativeUiVertex> savedVerts;
            std::vector<NativeUiCommand> savedCmds;
            std::vector<NativeUi3DVertex> saved3DVerts;
            std::vector<NativeUi3DPreviewPayload> saved3DPayloads;
            std::vector<const LLRenderTarget*> savedClearedTargets;
            std::vector<float> savedSkinPalette;
            U32 savedSkinMatrixCount = 0u;
            U32 savedSkinFloatsPerMatrix = 16u;
            bool savedSkinUseWeight4 = false;
            bool savedSkinShowHeatmap = false;
            bool saved3DPreviewActive = false;
            U32 saved3DPreviewDepth = 0u;
            FiredodoNativeRtt3DPreviewParams saved3DParams{};
            bool savedGltfActive = false;
            FiredodoNativeRttGltfPreviewMaterialDesc savedGltfDesc{};
            bool savedSubpass1FastSkipped = false;
            U64 savedSubpass1FullEpoch = 0u;

            explicit ScopedUiSlotSwap(NativeD3D12UiEngine& engine) noexcept
                : e(engine)
            {
                if (tActiveRenderFramePacket != nullptr && tActiveRenderFramePacket->maintSweepRanOnMainThread)
                {
                    CutoverUiEngineFrameSlot& candidate =
                        cutoverUiEngineSlots()[tActiveRenderFramePacket->slotIndex & 1u];
                    if (candidate.valid)
                    {
                        uiSlot = &candidate;
                        savedVerts.swap(e.frameVertices);
                        savedCmds.swap(e.frameCommands);
                        saved3DVerts.swap(e.frame3DVertices);
                        saved3DPayloads.swap(e.frame3DPayloads);
                        savedClearedTargets.swap(e.rtt3DClearedTargets);
                        savedSkinPalette.swap(e.rttSkinPalette);

                        savedSkinMatrixCount = e.rttSkinMatrixCount;
                        savedSkinFloatsPerMatrix = e.rttSkinFloatsPerMatrix;
                        savedSkinUseWeight4 = e.rttSkinUseWeight4;
                        savedSkinShowHeatmap = e.rttSkinShowHeatmap;
                        saved3DPreviewActive = e.rtt3DPreviewActive;
                        saved3DPreviewDepth = e.rtt3DPreviewDepth;
                        saved3DParams = e.rtt3DParams;
                        savedGltfActive = e.rttGltfActive;
                        savedGltfDesc = e.rttGltfDesc;
                        savedSubpass1FastSkipped = e.frameSubpass1FastSkipped;
                        savedSubpass1FullEpoch = e.activeReplaySubpass1FullEpoch;

                        e.frameVertices.swap(uiSlot->frameVertices);
                        e.frameCommands.swap(uiSlot->frameCommands);
                        e.frame3DVertices.swap(uiSlot->frame3DVertices);
                        e.frame3DPayloads.swap(uiSlot->frame3DPayloads);
                        e.rtt3DClearedTargets.swap(uiSlot->rtt3DClearedTargets);
                        e.rttSkinPalette.swap(uiSlot->rttSkinPalette);

                        e.rttSkinMatrixCount = uiSlot->rttSkinMatrixCount;
                        e.rttSkinFloatsPerMatrix = uiSlot->rttSkinFloatsPerMatrix;
                        e.rttSkinUseWeight4 = uiSlot->rttSkinUseWeight4;
                        e.rttSkinShowHeatmap = uiSlot->rttSkinShowHeatmap;
                        e.rtt3DPreviewActive = uiSlot->rtt3DPreviewActive;
                        e.rtt3DPreviewDepth = uiSlot->rtt3DPreviewDepth;
                        e.rtt3DParams = uiSlot->rtt3DParams;
                        e.rttGltfActive = uiSlot->rttGltfActive;
                        e.rttGltfDesc = uiSlot->rttGltfDesc;
                        e.frameSubpass1FastSkipped = uiSlot->frameSubpass1FastSkipped;
                        e.activeReplaySubpass1FullEpoch = uiSlot->subpass1FullEpoch;
                    }
                }
            }

            ~ScopedUiSlotSwap() noexcept
            {
                if (uiSlot != nullptr)
                {
                    uiSlot->frameVertices.swap(e.frameVertices);
                    uiSlot->frameCommands.swap(e.frameCommands);
                    uiSlot->frame3DVertices.swap(e.frame3DVertices);
                    uiSlot->frame3DPayloads.swap(e.frame3DPayloads);
                    uiSlot->rtt3DClearedTargets.swap(e.rtt3DClearedTargets);
                    uiSlot->rttSkinPalette.swap(e.rttSkinPalette);

                    uiSlot->rtt3DClearedTargets.clear();
                    uiSlot->rttSkinPalette.clear();
                    uiSlot->valid = false;

                    e.frameVertices.swap(savedVerts);
                    e.frameCommands.swap(savedCmds);
                    e.frame3DVertices.swap(saved3DVerts);
                    e.frame3DPayloads.swap(saved3DPayloads);
                    e.rtt3DClearedTargets.swap(savedClearedTargets);
                    e.rttSkinPalette.swap(savedSkinPalette);

                    e.rttSkinMatrixCount = savedSkinMatrixCount;
                    e.rttSkinFloatsPerMatrix = savedSkinFloatsPerMatrix;
                    e.rttSkinUseWeight4 = savedSkinUseWeight4;
                    e.rttSkinShowHeatmap = savedSkinShowHeatmap;
                    e.rtt3DPreviewActive = saved3DPreviewActive;
                    e.rtt3DPreviewDepth = saved3DPreviewDepth;
                    e.rtt3DParams = saved3DParams;
                    e.rttGltfActive = savedGltfActive;
                    e.rttGltfDesc = savedGltfDesc;
                    e.frameSubpass1FastSkipped = savedSubpass1FastSkipped;
                    e.activeReplaySubpass1FullEpoch = savedSubpass1FullEpoch;
                }
            }
        } const uiSlotGuard{eng};

        return replayNativeD3D12UiEngineCoreLocked(
            &st,
            eng,
            st.directPresentDevice,
            cmdList,
            slot,
            mainWidth,
            mainHeight,
            mainRtvFormat,
            mainRtv,
            &mainDsv,
            reverseZ,
            mainTargetIsPremultUiLayer,
            outMaintScanMs);
    }

    void commitNativeD3D12UiEngineSubmissionFence(U64 signalFenceVal) noexcept
    {
        auto& eng = uiEngine();
        std::lock_guard<std::mutex> lock(eng.mutex);
        if (eng.hasUnsubmittedReplay)
        {
            if (eng.pendingReplayTouchedUiCache)
            {
                eng.uiCachedLayerValid = eng.pendingReplayUiCacheValidAfter;
                eng.cachedSubpass1Digest = eng.pendingReplayUiCacheDigestAfter;
                eng.pendingReplayTouchedUiCache = false;
            }
            if (eng.pendingReplaySubpass1FullEpoch > eng.uiSubpass1CommittedFullEpoch)
            {
                eng.uiSubpass1CommittedFullEpoch = eng.pendingReplaySubpass1FullEpoch;
            }
            eng.pendingReplaySubpass1FullEpoch = 0u;
            for (const auto& mut : eng.pendingReplayTexMutations)
            {
                const auto it = eng.texMap.find(mut.texName);
                if (it == eng.texMap.end() || it->second.gpuTex != mut.gpuTex) continue;
                auto& entry = it->second;
                if (mut.uploadedMaxSubRectSerial > 0u && !entry.pendingSubRects.empty())
                {
                    entry.pendingSubRects.erase(
                        std::remove_if(
                            entry.pendingSubRects.begin(),
                            entry.pendingSubRects.end(),
                            [&](const PendingUiSubRect& r) noexcept {
                                return r.serial <= mut.uploadedMaxSubRectSerial;
                            }),
                        entry.pendingSubRects.end());
                    if (entry.pendingSubRects.empty())
                    {
                        std::vector<PendingUiSubRect>().swap(entry.pendingSubRects);
                    }
                }
                if (mut.uploadedFullImage && entry.revision == mut.uploadedRevision)
                {
                    entry.dirty = false;
                    if (eng.pendingReplayCanDropCpuBytes &&
                        (entry.allowCpuDrop || entry.isCompressed) &&
                        entry.pendingSubRects.empty())
                    {
                        if (signalFenceVal == 0u)
                        {
                            (void)reclaimUiEntryCpuBytesLocked(entry);
                            entry.pendingUploadFence = 0u;
                            entry.pendingUploadFenceRev = 0u;
                        }
                        else if (!entry.cpuBytes.empty())
                        {
                            entry.pendingUploadFence = signalFenceVal;
                            entry.pendingUploadFenceRev = entry.revision;
                            eng.hasPendingCpuDrops = true;
                        }
                    }
                }
            }
            eng.pendingReplayTexMutations.clear();
            eng.pendingReplayRttMutations.clear();
            eng.hasUnsubmittedReplay = false;
            eng.pendingReplayCanDropCpuBytes = false;
        }

        if (eng.pendingRetireThisSubmission.empty()) return;
        try
        {
            eng.retiredQueue.reserve(eng.retiredQueue.size() + eng.pendingRetireThisSubmission.size());
            for (IUnknown* obj : eng.pendingRetireThisSubmission)
            {
                if (obj)
                {
                    eng.retiredQueue.push_back(RetiredUiComObject{obj, signalFenceVal});
                }
            }
            eng.pendingRetireThisSubmission.clear();
        }
        catch (...)
        {
        }
    }

    UiEngineMemoryAccounting queryNativeD3D12UiEngineMemoryAccounting() noexcept
    {
        UiEngineMemoryAccounting out{};
        auto& eng = uiEngine();
        std::lock_guard<std::mutex> lock(eng.mutex);
        for (const auto& kv : eng.texMap)
        {
            out.texCpuBytes += static_cast<U64>(kv.second.cpuBytes.capacity());
            for (const auto& sub : kv.second.pendingSubRects)
            {
                out.texCpuBytes += static_cast<U64>(sub.rgba.capacity());
            }
            if (kv.second.gpuTex)
            {
                ++out.texGpuCount;
                out.texGpuPhysicalBytes += kv.second.gpuAllocBytes;
            }
        }
        for (const auto& kv : eng.rttMap)
        {
            if (kv.second.colorTex || kv.second.depthTex)
            {
                ++out.rttGpuCount;
                out.rttGpuPhysicalBytes += kv.second.colorAllocBytes + kv.second.depthAllocBytes;
            }
        }
        if (eng.uiCachedLayerTex)
        {
            ++out.rttGpuCount;
            out.rttGpuPhysicalBytes += eng.uiCachedLayerAllocBytes;
        }
        for (U32 i = 0u; i < NativeD3D12UiEngine::kSlotCount; ++i)
        {
            if (eng.texUploadArena[i])
            {
                ++out.uploadBufCount;
                out.uploadHeapBytes += eng.texUploadCap[i];
            }
            if (eng.vbUpload[i])
            {
                ++out.uploadBufCount;
                out.uploadHeapBytes += eng.vbUploadCap[i];
            }
            if (eng.cbUpload[i])
            {
                ++out.uploadBufCount;
                out.uploadHeapBytes += eng.cbUploadCap[i];
            }
            if (eng.vb3DUpload[i])
            {
                ++out.uploadBufCount;
                out.uploadHeapBytes += eng.vb3DUploadCap[i];
            }
            if (eng.cb3DUpload[i])
            {
                ++out.uploadBufCount;
                out.uploadHeapBytes += eng.cb3DUploadCap[i];
            }
        }
        return out;
    }
// global UI engine entry points

void firedodoBootstrapNativeD3D12UiHooks() noexcept
{
    static std::atomic<bool> sBootstrapped{false};
    if (!sBootstrapped.exchange(true, std::memory_order_acq_rel))
    {
        firedodoRegisterNativeD3D12UiTextureHooks(
            &onNativeUiStageFullImage,
            &onNativeUiStageSubImage,
            &onNativeUiCopyFromFramebuffer,
            &onNativeUiUpdateSampler,
            &onNativeUiRetireTexture);
        firedodoRegisterNativeD3D12RenderTargetHooks(
            &onNativeRttRegister,
            &onNativeRttBind,
            &onNativeRttClear,
            &onNativeRttRetire);
        firedodoRegisterNativeD3D12UiVertexDrawHook(&onNativeUiVertexDraw);
        sNativeMediaPaintReady.store(true, std::memory_order_release);
    }
}

void firedodoSyncNativeD3D12ZeroGlModeFromSettings() noexcept
{
    firedodoBootstrapNativeD3D12UiHooks();
    firedodoSetNativeD3D12ZeroGlModeActive(true);
    if (!LLVertexBuffer::sLazyGLBufferMode)
    {
        LLVertexBuffer::setLazyGLBufferMode(true);
    }
}

bool firedodoCanFastSkipNativeD3D12UiSubpass1(U32 mainWidth, U32 mainHeight) noexcept
{
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    return uiSubpassCacheEnabled() &&
           eng.uiCachedLayerValid &&
           eng.uiCachedLayerTex != nullptr &&
           eng.uiCachedLayerWidth == mainWidth &&
           eng.uiCachedLayerHeight == mainHeight &&
           eng.uiSubpass1CommittedFullEpoch == eng.uiSubpass1SealedFullEpoch;
}

std::uint32_t firedodoGetNativeD3D12UiRecordedCommandCount() noexcept
{
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    return static_cast<std::uint32_t>(eng.frameCommands.size());
}

bool firedodoAnyNativeD3D12UiCmdDemotedInRange(std::uint32_t cmdBegin, std::uint32_t cmdEnd) noexcept
{
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    for (U32 idx : eng.lastCommittedDemotedCmdIndices)
    {
        if (cmdBegin <= idx && idx < cmdEnd)
        {
            return true;
        }
    }
    return false;
}

void firedodoMarkNativeD3D12UiSubpass1FastSkipped() noexcept
{
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    eng.frameSubpass1FastSkipped = true;
}

void firedodoBeginNativeD3D12UiFrame() noexcept
{
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    eng.frameVertices.clear();
    eng.frame3DVertices.clear();
    eng.frame3DPayloads.clear();
    eng.frameCommands.clear();
    eng.currentBoundRtt = nullptr;
    eng.currentSubpass = 0u;
    eng.frameSubpass1FastSkipped = false;
    eng.rtt3DPreviewActive = false;
    eng.rtt3DPreviewDepth = 0u;
    eng.rtt3DClearedTargets.clear();
    eng.rttSkinPalette.clear();
    eng.rttSkinMatrixCount = 0u;
    eng.rttSkinShowHeatmap = false;
    eng.rttGltfActive = false;
    eng.rttGltfDesc = FiredodoNativeRttGltfPreviewMaterialDesc{};
    sRtt3DPreviewActiveAtomic.store(false, std::memory_order_release);
}

void firedodoRecordNativeD3D12MainClear(
    bool clearColor,
    const float (&rgba)[4],
    bool clearDepth,
    float depth) noexcept
{
    if (!clearColor && !clearDepth) return;
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    if (!clearColor && clearDepth && !eng.frameCommands.empty())
    {
        const auto& prev = eng.frameCommands.back();
        if (prev.kind == NativeUiCmdKind::MainClear &&
            !prev.clearColor &&
            prev.clearDepth &&
            prev.subpass == eng.currentSubpass &&
            std::fabs(prev.clearDepthVal - depth) < 1e-5f)
        {
            return;
        }
    }
    NativeUiCommand cmd{};
    cmd.kind = NativeUiCmdKind::MainClear;
    cmd.subpass = eng.currentSubpass;
    cmd.clearColor = clearColor;
    cmd.clearDepth = clearDepth;
    for (int i = 0; i < 4; ++i) cmd.clearRgba[i] = rgba[i];
    cmd.clearDepthVal = depth;
    eng.frameCommands.push_back(cmd);
}

void firedodoRecordNativeD3D12BoundTargetOrMainClear(
    bool clearColor,
    const float (&rgba)[4],
    bool clearDepth,
    float depth) noexcept
{
    if (LLRenderTarget* bound = LLRenderTarget::getCurrentBoundTarget())
    {
        recordNativeRttClear(bound, clearColor, rgba, clearDepth, depth);
    }
    else
    {
        firedodoRecordNativeD3D12MainClear(clearColor, rgba, clearDepth, depth);
    }
}

void firedodoBeginNativeRtt3DPreview(const FiredodoNativeRtt3DPreviewParams* params) noexcept
{
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    if (eng.rtt3DPreviewDepth == 0u)
    {
        eng.rtt3DClearedTargets.clear();
    }
    ++eng.rtt3DPreviewDepth;
    eng.rtt3DPreviewActive = true;
    eng.rtt3DParams = params ? *params : FiredodoNativeRtt3DPreviewParams{};
    sRtt3DPreviewActiveAtomic.store(true, std::memory_order_release);
}

void firedodoEndNativeRtt3DPreview() noexcept
{
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    if (eng.rtt3DPreviewDepth > 0u)
    {
        --eng.rtt3DPreviewDepth;
    }
    if (eng.rtt3DPreviewDepth == 0u)
    {
        eng.rtt3DPreviewActive = false;
        eng.rtt3DClearedTargets.clear();
        eng.rttSkinPalette.clear();
        eng.rttSkinMatrixCount = 0u;
        eng.rttSkinShowHeatmap = false;
        eng.rttGltfActive = false;
        eng.rttGltfDesc = FiredodoNativeRttGltfPreviewMaterialDesc{};
        sRtt3DPreviewActiveAtomic.store(false, std::memory_order_release);
    }
}

bool firedodoIsNativeRtt3DPreviewActive() noexcept
{
    return sRtt3DPreviewActiveAtomic.load(std::memory_order_acquire);
}

void firedodoSetNativeRttSkinMatrixPalette(
    const float* matrices,
    uint32_t matrixCount,
    uint32_t floatsPerMatrix,
    bool useWeight4,
    bool showSkinWeightHeatmap) noexcept
{
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    if (!matrices || matrixCount == 0u || (floatsPerMatrix != 16u && floatsPerMatrix != 12u))
    {
        eng.rttSkinPalette.clear();
        eng.rttSkinMatrixCount = 0u;
        eng.rttSkinFloatsPerMatrix = 16u;
        eng.rttSkinUseWeight4 = false;
        eng.rttSkinShowHeatmap = showSkinWeightHeatmap;
        return;
    }
    try
    {
        const U32 clampedCount = std::min<U32>(matrixCount, 512u);
        const std::size_t totalFloats = static_cast<std::size_t>(clampedCount) * floatsPerMatrix;
        eng.rttSkinPalette.assign(matrices, matrices + totalFloats);
        eng.rttSkinMatrixCount = clampedCount;
        eng.rttSkinFloatsPerMatrix = floatsPerMatrix;
        eng.rttSkinUseWeight4 = useWeight4;
        eng.rttSkinShowHeatmap = showSkinWeightHeatmap;
    }
    catch (...)
    {
        eng.rttSkinPalette.clear();
        eng.rttSkinMatrixCount = 0u;
    }
}

void firedodoClearNativeRttSkinMatrixPalette() noexcept
{
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    eng.rttSkinPalette.clear();
    eng.rttSkinMatrixCount = 0u;
    eng.rttSkinFloatsPerMatrix = 16u;
    eng.rttSkinUseWeight4 = false;
    eng.rttSkinShowHeatmap = false;
}

void firedodoSetNativeRttGltfPreviewMaterial(const FiredodoNativeRttGltfPreviewMaterialDesc& desc) noexcept
{
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    eng.rttGltfActive = true;
    eng.rttGltfDesc = desc;
}

void firedodoClearNativeRttGltfPreviewMaterial() noexcept
{
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    eng.rttGltfActive = false;
    eng.rttGltfDesc = FiredodoNativeRttGltfPreviewMaterialDesc{};
}

void firedodoMarkNativeUi3DWorldOverlayEndBeforeHud() noexcept
{
    static constexpr float kZeroRgba[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    firedodoRecordNativeD3D12MainClear(false, kZeroRgba, true, 1.0f);
    firedodoUiCoreMarkUiDepthClearedBeforeHud();
}

void firedodoResetNativeD3D12UiEngineForTest() noexcept
{
    releaseNativeD3D12UiEngineGpuResources();
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    eng.texMap.clear();
    eng.residentWorldMediaPaints.clear();
    sResidentWorldMediaPending.store(false, std::memory_order_release);
    eng.rttMap.clear();
    eng.currentBoundRtt = nullptr;
    eng.currentSubpass = 0u;
    eng.rtt3DPreviewActive = false;
    eng.rtt3DPreviewDepth = 0u;
    eng.rtt3DClearedTargets.clear();
    eng.rttSkinPalette.clear();
    eng.rttSkinMatrixCount = 0u;
    eng.rttSkinShowHeatmap = false;
    eng.rttGltfActive = false;
    eng.rttGltfDesc = FiredodoNativeRttGltfPreviewMaterialDesc{};
    sRtt3DPreviewActiveAtomic.store(false, std::memory_order_release);
    eng.uiCachedLayerValid = false;
    eng.cachedSubpass1Digest = 0u;
    eng.uiCacheHits = 0u;
    eng.uiCacheMisses = 0u;
    eng.uiCacheBypassed = 0u;
    eng.uiCacheLastFrameHit = false;
    eng.counters = {};
    firedodoResetNativeUiRenderStateForTest();
    firedodoSetNativeUiCustomViewport(false, 0, 0, 0, 0);
    firedodoSetNativeUiTrackedCullFace(kUiGlBack);
    firedodoSetNativeUiTrackedPolygonWireframe(false);
}

FiredodoNativeD3D12UiCounters firedodoQueryNativeD3D12UiCounters() noexcept
{
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    FiredodoNativeD3D12UiCounters out = eng.counters;
    out.activeTextureEntries = static_cast<U32>(eng.texMap.size());
    out.activeRttEntries = static_cast<U32>(eng.rttMap.size());
    out.compiledPsoCount = static_cast<U32>(eng.psoCache.size() + eng.pso3DCache.size());
    return out;
}

bool firedodoReplayNativeD3D12UiForTest(
    ID3D12Device* device,
    ID3D12GraphicsCommandList* cmdList,
    U32 slot,
    U32 mainWidth,
    U32 mainHeight,
    DXGI_FORMAT mainRtvFormat,
    D3D12_CPU_DESCRIPTOR_HANDLE mainRtv,
    const D3D12_CPU_DESCRIPTOR_HANDLE* mainDsv,
    bool reverseZ,
    U64 signalFenceValue) noexcept
{
    if (!device || !cmdList) return false;
    {
        auto& eng = uiEngine();
        std::lock_guard<std::mutex> lock(eng.mutex);
        (void)replayNativeD3D12UiEngineCoreLocked(
            nullptr,
            eng,
            device,
            cmdList,
            slot,
            mainWidth,
            mainHeight,
            mainRtvFormat,
            mainRtv,
            mainDsv,
            reverseZ);
    }
    commitNativeD3D12UiEngineSubmissionFence(signalFenceValue);
    return true;
}

void firedodoRetireNativeD3D12UiForTest(U64 completedFenceValue) noexcept
{
    retireNativeD3D12UiEngineCompletedResources(completedFenceValue);
}

void firedodoQueryNativeD3D12UiPresentSummary(
    U64& outDrawsTotal,
    U64& outSkippedPendingTex,
    U64& outRttCopies,
    U32& outActiveTex) noexcept
{
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    outDrawsTotal = eng.counters.replayedUiDraws;
    outSkippedPendingTex = eng.counters.skippedPendingTextureDraws;
    outRttCopies = eng.counters.rttCopies;
    outActiveTex = static_cast<U32>(eng.texMap.size());
}

namespace
{
    static void prepareUiWorldTextureOnMainThread(const LLViewerTexture* vtex, U64 worldKey) noexcept
    {
        if (!vtex || worldKey == 0u || isNativeUiLayoutTexture(vtex)) return;
        const S8 texType = vtex->getType();
        if (texType != LLViewerTexture::FETCHED_TEXTURE && texType != LLViewerTexture::LOD_TEXTURE)
        {
            return;
        }

        auto* fetchedTex = const_cast<LLViewerFetchedTexture*>(static_cast<const LLViewerFetchedTexture*>(vtex));
        if (fetchedTex->isMissingAsset())
        {
            return;
        }

        const bool isHudTex =
            LLPipeline::sRenderingHUDs ||
            (fetchedTex->getBoostLevel() == LLGLTexture::BOOST_HUD);
        S32 fullW = fetchedTex->getFullWidth();
        S32 fullH = fetchedTex->getFullHeight();
        if ((fullW <= 0 || fullH <= 0) && fetchedTex->getID().notNull())
        {
            U32 warmFw = 0u, warmFh = 0u;
            if (queryDiskBcnWarmCommitInfoInternal(fetchedTex->getID().mData, &warmFw, &warmFh, nullptr, nullptr) &&
                warmFw > 0u && warmFh > 0u)
            {
                fullW = static_cast<S32>(warmFw);
                fullH = static_cast<S32>(warmFh);
            }
        }
        const U32 minSatisfiedSrcExtent = (!isHudTex)
            ? ((fullW > 0 && fullH > 0)
                   ? std::min<U32>(kDirectNativeWorldTexDim, static_cast<U32>(std::max(fullW, fullH)))
                   : 256u)
            : ((fullW > 0 && fullH > 0)
                   ? std::min<U32>(kDirectNativeWorldTexDim, static_cast<U32>(std::max(fullW, fullH)))
                   : kDirectNativeWorldTexDim);

        const U64 curFrame = static_cast<U64>(LLFrameTimer::getFrameCount());
        U32 existingSrcExtent = 0u;
        U32 existingSubmittedExtent = 0u;
        auto& st = nativeCutoverState();
        {
            WorldTexRegistryLockGuard regLock(st);
            if (!st.directPresentDevice)
            {
                return;
            }
            if (st.directPresentWantedTexKeyLastFrame.size() > 16384u)
            {
                st.directPresentWantedTexKeyLastFrame.clear();
            }
            st.directPresentWantedTexKeyLastFrame[static_cast<std::uintptr_t>(worldKey)] = curFrame;
            firedodoUiCoreRequireWorldBc5TrialColorLocked(st, worldKey);

            const auto itW = st.directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(worldKey));
            if (itW != st.directPresentWorldTexKeyToSlotIdx.end())
            {
                const U32 wi = itW->second;
                if (wi < kDirectNativeWorldTexSlotCount && st.directPresentWorldTexKey[wi] == worldKey)
                {
                    if (isHudTex)
                    {
                        st.worldTexLastHudSubmittedFrame[wi] = curFrame + 1u;
                        st.directPresentWorldTexDemandOwnerMaskAtomic[wi].fetch_or(
                            kWorldTexOwnerBitHud, std::memory_order_relaxed);
                        st.directPresentWorldTexDemandMaxGoalDimAtomic[wi].store(
                            static_cast<std::uint16_t>(kDirectNativeWorldTexDim), std::memory_order_relaxed);
                    }
                    existingSrcExtent = st.directPresentWorldTexSrcExtent[wi];
                    existingSubmittedExtent = st.directPresentWorldTexSubmittedExtent[wi];
                    const bool residentMeetsGoal =
                        st.directPresentWorldTexD3D12[wi] != nullptr &&
                        st.directPresentWorldTexResourceInSrvState[wi] &&
                        existingSubmittedExtent >= minSatisfiedSrcExtent &&
                        existingSrcExtent >= minSatisfiedSrcExtent &&
                        firedodoUiCoreRequireWorldTextureFullChannelsLocked(st, wi);
                    const bool dirtyMeetsGoal =
                        st.directPresentWorldTexDirty[wi] && existingSrcExtent >= minSatisfiedSrcExtent;
                    if (residentMeetsGoal || dirtyMeetsGoal)
                    {
                        return;
                    }
                }
            }
        }

        if (isHudTex)
        {
            if (fetchedTex->getID() != IMG_DEFAULT && fetchedTex->getBoostLevel() < LLGLTexture::BOOST_HUD)
            {
                fetchedTex->setBoostLevel(LLGLTexture::BOOST_HUD);
            }
            if (fetchedTex->getMaxVirtualSize() < 4194304.0f)
            {
                fetchedTex->addTextureStats(4194304.0f);
            }
        }
        const LLUUID& texId = fetchedTex->getID();
        if (texId.notNull())
        {
            const S32 goalDim = (fullW > 0 && fullH > 0)
                ? std::min<S32>(static_cast<S32>(kDirectNativeWorldTexDim), std::max(fullW, fullH))
                : (isHudTex ? static_cast<S32>(kDirectNativeWorldTexDim) : 512);
            if (firedodoRequestD3D12WorldBcnDiskCacheWarmLoad(
                    texId.mData, worldKey, fetchedTex, goalDim, false))
            {
                return;
            }
        }

        LLImageRaw* rawImg = fetchedTex->getSavedRawImage();
        if (!rawImg || !rawImg->getData() || rawImg->getWidth() <= 0 || rawImg->getHeight() <= 0)
        {
            rawImg = fetchedTex->getRawImage();
        }
        if ((!rawImg || !rawImg->getData() || rawImg->getHeight() <= 0 || rawImg->getWidth() <= 0) &&
            fetchedTex->getAuxRawImage() &&
            fetchedTex->getAuxRawImage()->getComponents() >= 3)
        {
            rawImg = const_cast<LLImageRaw*>(fetchedTex->getAuxRawImage());
        }

        if (rawImg)
        {
            LLImageDataSharedLock rawLock(rawImg);
            if (rawImg->getData() && rawImg->getWidth() > 0 && rawImg->getHeight() > 0)
            {
                const U32 rawW = static_cast<U32>(rawImg->getWidth());
                const U32 rawH = static_cast<U32>(rawImg->getHeight());
                const U32 rawMaxExtent = std::max(rawW, rawH);
                const S8 comps = rawImg->getComponents();
                const std::size_t expectedBytes =
                    static_cast<std::size_t>(rawW) * rawH * static_cast<std::size_t>(std::max<S8>(1, comps));
                if (comps >= 1 && comps <= 4 &&
                    static_cast<std::size_t>(rawImg->getDataSize()) >= expectedBytes &&
                    (rawMaxExtent > existingSrcExtent ||
                     (isHudTex && existingSubmittedExtent < minSatisfiedSrcExtent && rawMaxExtent > existingSubmittedExtent)))
                {
                    U32 unusedTrial = kTableSize;
                    (void)firedodoNotifyWorldTextureRawCreated(
                        worldKey,
                        rawW,
                        rawH,
                        rawImg->getData(),
                        static_cast<U32>(comps),
                        false,
                        isHudTex,
                        firedodo_d3d12_bc5::RawRole::FullChannels,
                        unusedTrial,
                        false);
                    if (rawMaxExtent >= minSatisfiedSrcExtent)
                    {
                        return;
                    }
                }
            }
        }

        if ((isHudTex || fetchedTex->getDiscardLevel() >= 0) &&
            !fetchedTex->isFetching() &&
            !fetchedTex->needsToSaveRawImage())
        {
            static thread_local U64 sUiRawReloadFrame = 0u;
            static thread_local U32 sUiRawReloadCount = 0u;
            static thread_local U32 sHudRawReloadCount = 0u;
            static thread_local std::unordered_map<U64, U64> sUiLastRawReloadByKey;
            if (sUiRawReloadFrame != curFrame)
            {
                sUiRawReloadFrame = curFrame;
                sUiRawReloadCount = 0u;
                sHudRawReloadCount = 0u;
                if (sUiLastRawReloadByKey.size() > 8192u)
                {
                    sUiLastRawReloadByKey.clear();
                }
            }
            const bool withinBudget = isHudTex ? (sHudRawReloadCount < 64u) : (sUiRawReloadCount < 16u);
            const U64 retryCooldownFrames = isHudTex ? 120u : 180u;
            if (withinBudget)
            {
                const auto itReq = sUiLastRawReloadByKey.find(worldKey);
                if (itReq == sUiLastRawReloadByKey.end() || curFrame > itReq->second + retryCooldownFrames)
                {
                    sUiLastRawReloadByKey[worldKey] = curFrame;
                    if (isHudTex) ++sHudRawReloadCount;
                    else ++sUiRawReloadCount;
                    S32 desiredDiscard = isHudTex ? 0 : std::max<S32>(0, fetchedTex->getDiscardLevel());
                    const S32 fw = fetchedTex->getFullWidth();
                    const S32 fh = fetchedTex->getFullHeight();
                    if (fw > 0 && fh > 0)
                    {
                        while (desiredDiscard < MAX_DISCARD_LEVEL &&
                               ((fw >> desiredDiscard) > static_cast<S32>(kDirectNativeWorldTexDim) ||
                                (fh >> desiredDiscard) > static_cast<S32>(kDirectNativeWorldTexDim)))
                        {
                            ++desiredDiscard;
                        }
                    }
                    fetchedTex->forceToSaveRawImage(desiredDiscard, isHudTex ? 5.0f : 2.0f);
                }
            }
        }
    }

    static void noteUiWorldTextureSubmitted(FiredodoD3D12NativeCutoverState& st, U32 wi, U32 curViewerFrame) noexcept
    {
        if (wi < kDirectNativeWorldTexSlotCount)
        {
            const U64 stamp = static_cast<U64>(curViewerFrame) + 1u;
            st.worldTexLastSubmittedFrame[wi] = stamp;
            st.worldTexLastHudSubmittedFrame[wi] = stamp;
            st.directPresentWorldTexDemandOwnerMaskAtomic[wi].fetch_or(
                kWorldTexOwnerBitHud, std::memory_order_relaxed);
            st.directPresentWorldTexDemandMaxGoalDimAtomic[wi].store(
                static_cast<std::uint16_t>(kDirectNativeWorldTexDim), std::memory_order_relaxed);
        }
    }

    struct NativeUiWorldTexHookRegistrar
    {
        NativeUiWorldTexHookRegistrar() noexcept
        {
            sPrepareUiWorldTexFn = &prepareUiWorldTextureOnMainThread;
            sNoteUiWorldTexSubmittedFn = &noteUiWorldTextureSubmitted;
        }
    } sNativeUiWorldTexHookRegistrar;
} // namespace

firedodo_native_media::StagedPaint firedodo_native_media::stagePaint(
    const LLImageGL& backing, const OpaqueBgra8Paint& paint) noexcept
{
    if (!paint.pixels || !sNativeMediaPaintReady.load(std::memory_order_acquire) ||
        !firedodoIsNativeD3D12ZeroGlModeActive() ||
        !backing.hasReusableOpaqueBgra8Backing())
    {
        return StagedPaint::Unsupported;
    }

    const S32 width = backing.getWidth();
    const S32 height = backing.getHeight();
    const auto fits = [](S32 start, S32 count, S32 source, S32 target) noexcept {
        return start >= 0 && count > 0 && start < source && count <= source - start &&
            start < target && count <= target - start;
    };
    if (!fits(paint.x, paint.width, paint.sourceWidth, width) ||
        !fits(paint.y, paint.height, paint.sourceHeight, height) ||
        static_cast<U64>(paint.sourceWidth) * static_cast<U64>(paint.sourceHeight) * 4u >
            (std::numeric_limits<std::size_t>::max)())
    {
        return StagedPaint::Unsupported;
    }

    const U32 key = backing.getTexName();
    const S32 address = static_cast<S32>(backing.getAddressMode());
    const S32 filter = static_cast<S32>(backing.getFilteringOption());
    if (paint.x == 0 && paint.y == 0 && paint.width == width && paint.height == height &&
        paint.sourceWidth == width && paint.sourceHeight == height)
    {
        const U64 bytes = static_cast<U64>(width) * static_cast<U64>(height) * 4u;
        if (bytes > (std::numeric_limits<U32>::max)())
        {
            return StagedPaint::Unsupported;
        }
        onNativeUiStageFullImage(&backing, key, width, height, kUiGlRgb, kUiGlBgra,
            kUiGlUnsignedByte, 4, false, paint.pixels, static_cast<U32>(bytes), address, filter, false);
        return StagedPaint::FullImage;
    }

    onNativeUiStageSubImage(&backing, key, width, height, paint.sourceWidth, paint.sourceHeight,
        paint.x, paint.y, paint.width, paint.height, kUiGlRgb, kUiGlBgra, kUiGlUnsignedByte,
        4, paint.pixels, address, filter);
    return StagedPaint::SubImage;
}

bool firedodo_native_media::queryCachedBackingForTest(const LLImageGL& backing, CachedBackingProbe& result) noexcept
{
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    const auto found = eng.texMap.find(backing.getTexName());
    if (found == eng.texMap.end() || found->second.owner != &backing || !found->second.hasValidContent)
    {
        return false;
    }

    const auto& entry = found->second;
    result.revision = entry.revision;
    result.overwriteRevision = entry.contentOverwriteRevision;
    result.cpuBytes = static_cast<U32>(entry.cpuBytes.size());
    result.pendingRects = static_cast<U32>(entry.pendingSubRects.size());
    result.addressMode = entry.addressMode;
    result.filterOption = entry.filterOption;
    result.dirty = entry.dirty;
    result.allowCpuDrop = entry.allowCpuDrop;
    result.gpuResident = entry.gpuTex != nullptr;
    return true;
}

namespace
{
    // Both dimensions must reach 64 before the ordinary world encoder
    // chooses BCn. LLImageGL backings use power-of-two dimensions.
    constexpr U32 kResidentWorldMediaLongSide = 64u;
    constexpr U32 kResidentWorldMediaShortSide = 32u;
    constexpr std::size_t kResidentWorldMediaInlineBytes =
        static_cast<std::size_t>(kResidentWorldMediaLongSide) * kResidentWorldMediaLongSide * 4u;

    bool residentMediaBc1Extent(U32 width, U32 height) noexcept
    {
        return firedodoUiCoreIsGpuBcnMediaSourceShape(width, height);
    }

    bool residentMediaExtent(U32 width, U32 height) noexcept
    {
        return residentMediaBc1Extent(width, height) ||
            (width >= 4u && height >= 4u && std::max(width, height) <= kResidentWorldMediaLongSide &&
                std::min(width, height) <= kResidentWorldMediaShortSide);
    }

    bool forceLegacyBc1WorldMediaRefresh() noexcept
    {
        static const bool forced = [] {
            const auto enabled = [](const char* name) {
                const char* value = std::getenv(name);
                return value && value[0] == '1' && value[1] == '\0';
            };
            return enabled("FIREDODO_D3D12_PROFILE_RESIDENT_BC1_MEDIA") &&
                enabled("FIREDODO_D3D12_TEST_LEGACY_RESIDENT_BC1_MEDIA");
        }();
        return forced;
    }

    bool completeMediaBacking(const NativeUiTextureEntry& entry) noexcept
    {
        return entry.hasValidContent && !entry.cpuBytesDropped && !entry.isCompressed && !entry.isRttCopyTarget &&
            residentMediaExtent(entry.width, entry.height) && entry.dxgiFormat == DXGI_FORMAT_R8G8B8A8_UNORM &&
            entry.cpuBytes.size() == static_cast<std::size_t>(entry.width) * entry.height * 4u;
    }

} // namespace

    void drainResidentWorldMediaPaints() noexcept
    {
        using namespace firedodo_d3d12_cutover;
        auto& st = nativeCutoverState();
        if (st.directPresentSubmissionUnfenced) return;
        auto& eng = uiEngine();

        std::array<U32, 8u> work{};
        {
            std::lock_guard<std::mutex> lock(eng.mutex);
            const auto count = std::min(work.size(), eng.residentWorldMediaPaints.size());
            std::copy_n(eng.residentWorldMediaPaints.begin(), count, work.begin());
            std::rotate(eng.residentWorldMediaPaints.begin(), eng.residentWorldMediaPaints.begin() + count,
                        eng.residentWorldMediaPaints.end());
        }
        std::vector<U8> largeBacking;
        std::size_t capturedBytes = 0u;
        for (U32 alias : work)
        {
            if (!alias) break;
            ResidentWorldMediaPaint captured;
            U32 width = 0u, height = 0u;
            std::array<U8, kResidentWorldMediaInlineBytes> inlineBacking;
            U8* rgba = inlineBacking.data();
            {
                std::lock_guard<std::mutex> lock(eng.mutex);
                const auto found = eng.texMap.find(alias);
                if (found == eng.texMap.end() || !found->second.residentWorldMediaPaint)
                {
                    std::erase(eng.residentWorldMediaPaints, alias);
                    continue;
                }
                auto& entry = found->second;
                auto& paint = *entry.residentWorldMediaPaint;
                if (!completeMediaBacking(entry) || !hasResidentWorldMediaBacking(entry))
                {
                    entry.residentWorldMediaPaint.reset();
                    std::erase(eng.residentWorldMediaPaints, alias);
                    continue;
                }
                if (entry.revision != paint.pendingRevision || paint.pendingRevision <= paint.stagedRevision)
                {
                    paint.pendingRevision = 0u;
                    std::erase(eng.residentWorldMediaPaints, alias);
                    continue;
                }
                if (paint.bc1)
                {
                    if (!firedodoUiCoreIsGpuBcnMediaEnabled())
                    {
                        entry.residentWorldMediaPaint.reset();
                        std::erase(eng.residentWorldMediaPaints, alias);
                        continue;
                    }
                    if (paint.bc1->queuedRevision.load(std::memory_order_acquire) != 0u) continue;
                }
                captured = paint;
                width = entry.width;
                height = entry.height;
                const auto sourceBytes = entry.cpuBytes.size();
                if (sourceBytes > kMaxProactiveDrainBytesPerFrame - capturedBytes) continue;
                if (sourceBytes > inlineBacking.size())
                {
                    try { largeBacking.resize(sourceBytes); }
                    catch (...) { continue; }
                    rgba = largeBacking.data();
                }
                std::copy(entry.cpuBytes.begin(), entry.cpuBytes.end(), rgba);
                capturedBytes += sourceBytes;
            }

            EncodedWorldTexturePayload payload;
            std::shared_ptr<void> preparedGpuJob;
            if (captured.bc1)
            {
                preparedGpuJob = firedodoUiCorePreClassifyGpuBcnMediaJob(captured.key, width, height, rgba);
                if (!preparedGpuJob) continue;
            }
            else if (!firedodoUiCoreEncodeWorldMediaPayload(captured.key, width, height, rgba, payload))
                continue;

            // Revalidate the live alias and slot together after encoding.
            std::scoped_lock lock(eng.mutex, st.mutex);
            const auto found = eng.texMap.find(alias);
            if (found == eng.texMap.end() || !found->second.residentWorldMediaPaint) continue;
            auto& paint = *found->second.residentWorldMediaPaint;
            if (paint.bindingSerial != captured.bindingSerial || paint.pendingRevision != captured.pendingRevision ||
                found->second.revision != captured.pendingRevision || paint.stagedRevision >= captured.pendingRevision)
            {
                continue;
            }
            const U32 slot = paint.slot;
            if (paint.bc1)
            {
                const auto& owner = paint.bc1;
                if (!hasResidentWorldMediaBacking(found->second) || owner != firedodoUiCoreGetGpuBcnMediaOwnerLocked(st, paint.key))
                {
                    found->second.residentWorldMediaPaint.reset();
                    std::erase(eng.residentWorldMediaPaints, alias);
                    continue;
                }
                const U64 revision = paint.pendingRevision;
                if (owner->submittedRevision >= revision)
                {
                    paint.stagedRevision = revision;
                    paint.pendingRevision = 0u;
                    std::erase(eng.residentWorldMediaPaints, alias);
                    continue;
                }
                (void)firedodoUiCoreTryQueueGpuBcnMediaRefreshLocked(
                    st, preparedGpuJob, owner, paint.key, slot, paint.slotGeneration, revision);
                // The pending revision remains until the actual native Signal records it.
                continue;
            }
            const auto mapped = st.directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(paint.key));
            if (!hasResidentWorldMediaBacking(found->second) || mapped == st.directPresentWorldTexKeyToSlotIdx.end() ||
                mapped->second != slot || firedodoUiCoreWorldMediaOwnsSlot(st, slot) ||
                st.directPresentWorldTexKey[slot] != paint.key ||
                st.directPresentWorldTexSlotGeneration[slot] != paint.slotGeneration ||
                st.directPresentWorldTexFirstResidentMip[slot] != 0u ||
                st.directPresentWorldTexWidth[slot] != payload.targetW || st.directPresentWorldTexHeight[slot] != payload.targetH ||
                st.directPresentWorldTexFormat[slot] != static_cast<U16>(payload.chosenFormat) ||
                st.directPresentWorldTexMipCount[slot] != payload.mipCount)
            {
                found->second.residentWorldMediaPaint.reset();
                std::erase(eng.residentWorldMediaPaints, alias);
                continue;
            }
            auto* texture = st.directPresentWorldTexD3D12[slot];
            if (st.directPresentWorldTexSubmittedExtent[slot] != payload.cappedSrcExtent ||
                !st.directPresentWorldTexResourceInSrvState[slot] || !texture) continue;
            const auto description = texture->GetDesc();
            if (description.Width != payload.targetW || description.Height != payload.targetH ||
                description.Format != payload.chosenFormat || description.MipLevels != payload.mipCount) continue;

            U32 srvSlot = 0u;
            if (firedodoUiCoreCommitWorldMediaPayloadLocked(st, payload, srvSlot))
            {
                // This records staging only. The existing upload path records
                // the actual submitted frame and its normal signal/fence.
                paint.stagedRevision = captured.pendingRevision;
                paint.pendingRevision = 0u;
                std::erase(eng.residentWorldMediaPaints, alias);
            }
        }
        std::lock_guard<std::mutex> lock(eng.mutex);
        sResidentWorldMediaPending.store(!eng.residentWorldMediaPaints.empty(), std::memory_order_release);
    }
// end drainResidentWorldMediaPaints

bool firedodo_native_media::copyWorldBacking(const LLImageGL& backing, WorldBackingRead& read,
    std::vector<U8>& rgba) noexcept
{
    if (!backing.hasReusableOpaqueBgra8Backing()) return false;
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    const auto found = eng.texMap.find(backing.getTexName());
    if (found == eng.texMap.end()) return false;
    const auto& entry = found->second;
    if (entry.owner != &backing || entry.revision == 0u || !completeMediaBacking(entry) ||
        entry.width != static_cast<U32>(backing.getWidth()) || entry.height != static_cast<U32>(backing.getHeight())) return false;
    try { rgba = entry.cpuBytes; }
    catch (...) { return false; }
    read = {entry.texName, entry.width, entry.height, entry.revision};
    return true;
}

void firedodo_native_media::bindWorldBacking(const LLImageGL& backing, const WorldBackingRead& read,
    U64 key, U32 srvSlot) noexcept
{
    using namespace firedodo_d3d12_cutover;
    const U32 slot = firedodoWorldTexSrvSlotToPoolIdx(srvSlot);
    if (!key || !read.alias || !read.revision || slot >= kDirectNativeWorldTexSlotCount) return;
    auto& st = nativeCutoverState();
    auto& eng = uiEngine();
    std::scoped_lock lock(eng.mutex, st.mutex);
    const bool bc1 = residentMediaBc1Extent(read.width, read.height);
    if (st.worldTexResidencyPressure.load(std::memory_order_relaxed) ||
        st.directPresentWorldTexKey[slot] != key || firedodoUiCoreWorldMediaOwnsSlot(st, slot) ||
        st.directPresentWorldTexWidth[slot] != read.width || st.directPresentWorldTexHeight[slot] != read.height ||
        st.directPresentWorldTexFormat[slot] != (bc1 ? DXGI_FORMAT_BC1_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM)) return;
    const auto found = eng.texMap.find(read.alias);
    if (found == eng.texMap.end() || found->second.owner != &backing || backing.getTexName() != read.alias ||
        found->second.revision != read.revision || !completeMediaBacking(found->second)) return;
    auto& entry = found->second;
    const auto charge = entry.cpuBytes.capacity();
    const auto oldCharge = entry.residentWorldMediaPaint ? entry.residentWorldMediaPaint->backingBytes : 0u;
    // Bound the persistent source pool to one UI staging drain window. A
    // refused source keeps the ordinary generic import and discard rules.
    if (charge > kMaxProactiveDrainBytesPerFrame - (sResidentWorldMediaBackingBytes - oldCharge)) return;
    try
    {
        auto next = std::make_unique<RetainedWorldMediaPaint>(ResidentWorldMediaPaint{
            key, st.directPresentWorldTexSlotGeneration[slot],
            firedodo_native::ViewerTextureInbox::allocateResourceToken(), read.revision, 0u, slot, {}});
        if (bc1)
        {
            next->bc1 = firedodoUiCoreBindInitialGpuBcnMediaJobLocked(st, key, slot, read.revision, entry.cpuBytes,
                kMaxProactiveDrainBytesPerFrame / kResidentWorldMediaInlineBytes);
            if (!next->bc1) return;
        }
        entry.residentWorldMediaPaint.reset();
        next->charge(charge);
        entry.residentWorldMediaPaint = std::move(next);
        std::erase(eng.residentWorldMediaPaints, read.alias);
    }
    catch (...) {}
}

firedodo_native_media::ResidentWorldPaintRead firedodo_native_media::readResidentWorldPaint(
    const LLImageGL& backing, U64 key) noexcept
{
    if (!backing.hasReusableOpaqueBgra8Backing() ||
        !residentMediaExtent(static_cast<U32>(backing.getWidth()), static_cast<U32>(backing.getHeight()))) return {};
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    const auto found = eng.texMap.find(backing.getTexName());
    if (found == eng.texMap.end()) return {};
    auto& entry = found->second;
    releaseInvalidResidentWorldMediaBackingLocked(entry);
    if (entry.owner != &backing || !entry.residentWorldMediaPaint || !completeMediaBacking(entry)) return {};
    const auto& paint = *entry.residentWorldMediaPaint;
    if (paint.key != key || entry.revision < paint.stagedRevision || entry.revision < paint.pendingRevision) return {};
    return {entry.texName, paint.bindingSerial, entry.revision};
}

void firedodo_native_media::queueResidentWorldPaint(const LLImageGL& backing, U64 key,
    const ResidentWorldPaintRead& previous) noexcept
{
    if (!previous.alias || backing.getTexName() != previous.alias) return;
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    const auto found = eng.texMap.find(previous.alias);
    if (found == eng.texMap.end()) return;
    auto& entry = found->second;
    releaseInvalidResidentWorldMediaBackingLocked(entry);
    if (entry.owner != &backing || !entry.residentWorldMediaPaint || !completeMediaBacking(entry)) return;
    auto& paint = *entry.residentWorldMediaPaint;
    if (paint.key != key || paint.bindingSerial != previous.bindingSerial || entry.revision <= previous.revision ||
        entry.revision <= paint.stagedRevision ||
        entry.revision <= paint.pendingRevision) return;
    if (paint.bc1 && forceLegacyBc1WorldMediaRefresh()) return;
    try
    {
        if (!paint.pendingRevision) eng.residentWorldMediaPaints.push_back(entry.texName);
        paint.pendingRevision = entry.revision;
        sResidentWorldMediaPending.store(true, std::memory_order_release);
    }
    catch (...) {}
}

bool firedodo_native_media::queryResidentBc1ForTest(const LLImageGL& backing, ResidentBc1Proof& result) noexcept
{
    using namespace firedodo_d3d12_cutover;
    auto& st = nativeCutoverState();
    auto& eng = uiEngine();
    std::scoped_lock lock(eng.mutex, st.mutex);
    const auto found = eng.texMap.find(backing.getTexName());
    if (found == eng.texMap.end() || found->second.owner != &backing ||
        !hasResidentWorldMediaBacking(found->second) || !st.directPresentFence) return false;
    const auto& paint = *found->second.residentWorldMediaPaint;
    const auto& owner = paint.bc1;
    if (!owner || owner != firedodoUiCoreGetGpuBcnMediaOwnerLocked(st, paint.key)) return false;
    const U64 completedFence = st.directPresentFence->GetCompletedValue();
    if (completedFence == UINT64_MAX) return false;
    result = {paint.key, paint.slotGeneration, found->second.revision,
        owner->queuedRevision.load(std::memory_order_acquire), owner->submittedRevision,
        owner->submittedFence, completedFence, paint.slot};
    return true;
}

bool firedodoCopyNativeUiStagedTextureRGBA8(
    U32 texName,
    U32& outW,
    U32& outH,
    std::vector<std::uint8_t>& outRgba) noexcept
{
    outW = 0u;
    outH = 0u;
    if (texName == 0u) return false;
    bool needGpuReadback = false;
    {
        auto& eng = uiEngine();
        std::lock_guard<std::mutex> lock(eng.mutex);
        const auto it = eng.texMap.find(texName);
        if (it == eng.texMap.end()) return false;
        const auto& entry = it->second;
        if (entry.isCompressed || !entry.hasValidContent ||
            entry.dxgiFormat != DXGI_FORMAT_R8G8B8A8_UNORM ||
            entry.width == 0u || entry.height == 0u)
        {
            return false;
        }
        const std::size_t reqBytes = static_cast<std::size_t>(entry.width) * entry.height * 4u;
        if (entry.cpuBytes.size() >= reqBytes && !entry.cpuBytesDropped)
        {
            outW = entry.width;
            outH = entry.height;
            outRgba.assign(entry.cpuBytes.data(), entry.cpuBytes.data() + reqBytes);
            return true;
        }
        if (entry.gpuTex == nullptr)
        {
            return false;
        }
        needGpuReadback = true;
    }
    if (!needGpuReadback)
    {
        return false;
    }
    // Round 11: Never stall the main thread inside geometry: on renderFrameMutex() + two
    // synchronous GPU fence waits via readbackUiGpuTextureBytes() during live interactive rendering.
    if (!gSnapshot && !gHeadlessClient)
    {
        return false;
    }
    bool isComp = false;
    DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN;
    if (!readbackUiGpuTextureBytes(texName, outW, outH, isComp, fmt, outRgba) ||
        isComp || fmt != DXGI_FORMAT_R8G8B8A8_UNORM ||
        outRgba.size() < static_cast<std::size_t>(outW) * outH * 4u)
    {
        outW = 0u;
        outH = 0u;
        outRgba.clear();
        return false;
    }
    outRgba.resize(static_cast<std::size_t>(outW) * outH * 4u);
    return true;
}

void firedodoSetNativeD3D12UiSubpass(uint8_t subpass) noexcept
{
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    eng.currentSubpass = (subpass <= 2u) ? subpass : 2u;
}

void firedodoQueryNativeD3D12UiCacheStats(
    uint64_t* outHits,
    uint64_t* outMisses,
    uint64_t* outBypassed,
    bool* outLastFrameHit) noexcept
{
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    if (outHits) *outHits = eng.uiCacheHits;
    if (outMisses) *outMisses = eng.uiCacheMisses;
    if (outBypassed) *outBypassed = eng.uiCacheBypassed;
    if (outLastFrameHit) *outLastFrameHit = eng.uiCacheLastFrameHit;
}

std::uint64_t firedodoReclaimUploadedUiCpuStagingBytes() noexcept
{
    auto& eng = uiEngine();
    std::lock_guard<std::mutex> lock(eng.mutex);
    if (eng.texMap.empty() || eng.hasUnsubmittedReplay)
    {
        return 0u;
    }
    const bool zeroGlActive = firedodoIsNativeD3D12ZeroGlModeActive();
    const U64 curViewerFrame = static_cast<U64>(LLFrameTimer::getFrameCount());
    std::uint64_t reclaimedBytes = 0u;
    for (auto& kv : eng.texMap)
    {
        auto& entry = kv.second;
        releaseInvalidResidentWorldMediaBackingLocked(entry);
        if (entry.cpuBytes.empty() ||
            entry.pendingUploadFence != 0u ||
            !entry.pendingSubRects.empty() ||
            entry.isRttCopyTarget)
        {
            continue;
        }

        if (!entry.hasValidContent && !entry.dirty)
        {
            reclaimedBytes += reclaimUiEntryCpuBytesLocked(entry);
            continue;
        }

        if (entry.gpuTex != nullptr &&
            entry.hasValidContent &&
            !entry.dirty &&
            entry.gpuWidth == entry.width &&
            entry.gpuHeight == entry.height &&
            entry.gpuFormat == entry.dxgiFormat &&
            (zeroGlActive || entry.isCompressed || entry.allowCpuDrop))
        {
            reclaimedBytes += reclaimUiEntryCpuBytesLocked(entry);
            continue;
        }

        const bool unownedLegacyLut =
            (entry.owner == nullptr && entry.ownerCategory < 0 && !entry.isRttCopyTarget);
        if (zeroGlActive &&
            entry.lastUiDrawFrame == 0u &&
            entry.gpuTex == nullptr &&
            (entry.hasNonUiWorldRole ||
             entry.worldKey != 0u ||
             isDefinitelyNonUiOwnerCategory(entry.ownerCategory) ||
             unownedLegacyLut) &&
            curViewerFrame > entry.stagedFrame + 2u &&
            !hasResidentWorldMediaBacking(entry))
        {
            reclaimedBytes += reclaimUiEntryCpuBytesLocked(entry);
            entry.hasValidContent = false;
            entry.dirty = false;
        }
    }
    return reclaimedBytes;
}

bool firedodoIsResidentWorldMediaPending() noexcept
{
    return sResidentWorldMediaPending.load(std::memory_order_acquire);
}
