// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#if !defined(_WIN32)
#error firedodo_native_frontend_backend.h requires Windows D3D12 headers
#endif

#include "firedodo_native_asset_cache.h"
#include "firedodo_native_bump_renderer.h"
#include "firedodo_native_frontend_state.h"
#include "firedodo_native_index_range.h"
#include "firedodo_native_gl_isolation.h"
#include "firedodo_native_grass_renderer.h"
#include "firedodo_native_legacy_material_renderer.h"
#include "firedodo_native_pbr_mesh_renderer.h"
#include "firedodo_native_pso_cache.h"
#include "firedodo_native_resource_arena.h"
#include "firedodo_native_scene_profiles.h"
#include "firedodo_native_shader_cache.h"
#include "firedodo_native_temporal_motion.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace firedodo_native
{
enum class NativeFrontendBackendCheck : unsigned
{
    Ready = 0,
    InvalidFramePacket,
    GlIsolationViolation,
    DirectGlInventoryViolation,
    DeviceEpochMismatch,
    AssetCacheFailure,
    ArenaExhausted,
    PipelineCreationFailure,
    RenderTargetFailure,
    CommandRecordingFailure,
    ReadbackFailure,
};

inline const char* nativeFrontendBackendCheckName(NativeFrontendBackendCheck check) noexcept
{
    switch (check)
    {
    case NativeFrontendBackendCheck::Ready: return "Ready";
    case NativeFrontendBackendCheck::InvalidFramePacket: return "InvalidFramePacket";
    case NativeFrontendBackendCheck::GlIsolationViolation: return "GlIsolationViolation";
    case NativeFrontendBackendCheck::DirectGlInventoryViolation: return "DirectGlInventoryViolation";
    case NativeFrontendBackendCheck::DeviceEpochMismatch: return "DeviceEpochMismatch";
    case NativeFrontendBackendCheck::AssetCacheFailure: return "AssetCacheFailure";
    case NativeFrontendBackendCheck::ArenaExhausted: return "ArenaExhausted";
    case NativeFrontendBackendCheck::PipelineCreationFailure: return "PipelineCreationFailure";
    case NativeFrontendBackendCheck::RenderTargetFailure: return "RenderTargetFailure";
    case NativeFrontendBackendCheck::CommandRecordingFailure: return "CommandRecordingFailure";
    case NativeFrontendBackendCheck::ReadbackFailure: return "ReadbackFailure";
    }
    return "InvalidNativeFrontendBackendCheck";
}

struct NativeConnectedRecordersReceipt
{
    Id frameNumber = 0;
    Id deviceEpoch = 0;
    bool grassExecuted = false;
    bool pbrExecuted = false;
    bool legacyMaterialExecuted = false;
    bool bumpExecuted = false;
    unsigned grassResourceBuilds = 0;
    unsigned pbrResourceBuilds = 0;
    unsigned legacyMaterialResourceBuilds = 0;
    unsigned bumpResourceBuilds = 0;
    unsigned grassTargetGenerations = 0;
    unsigned pbrTargetGenerations = 0;
    unsigned legacyMaterialTargetGenerations = 0;
    unsigned bumpTargetGenerations = 0;
    std::uint64_t psoCacheHitsDelta = 0;
    std::uint64_t psoCacheMissesDelta = 0;
    std::uint64_t shaderHitsDelta = 0;
    std::uint64_t shaderMissesDelta = 0;
    std::uint64_t glUnexpectedViolations = 0;
    std::uint64_t glTotalDependencies = 0;
};

struct NativeFrontendFrameReceipt
{
    Id frameNumber = 0;
    std::uint64_t fenceValue = 0;
    Id deviceEpoch = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t sceneDrawCount = 0;
    std::uint32_t uiDrawCount = 0;
    std::uint32_t uploadedTextureCount = 0;
    std::uint32_t barrierTransitionCount = 0;

    std::uint64_t psoCacheHitsDelta = 0;
    std::uint64_t psoCacheMissesDelta = 0;
    std::uint64_t rootSigHitsDelta = 0;
    std::uint64_t rootSigMissesDelta = 0;
    std::uint64_t shaderHitsDelta = 0;
    std::uint64_t shaderMissesDelta = 0;

    std::uint64_t assetTextureHitsDelta = 0;
    std::uint64_t assetTextureMissesDelta = 0;
    std::uint64_t assetBufferHitsDelta = 0;
    std::uint64_t assetBufferMissesDelta = 0;

    std::uint64_t arenaCbvReusedSlicesDelta = 0;
    std::uint64_t arenaSrvReusedTablesDelta = 0;
    std::uint64_t arenaUploadReusedSlicesDelta = 0;
    std::uint64_t renderTargetReallocationsDelta = 0;

    std::uint64_t glUnexpectedViolations = 0;
    std::uint64_t glTotalDependencies = 0;
    std::uint32_t nonBackgroundScenePixelCount = 0;
    std::uint32_t uiOverlayPixelCount = 0;
    std::vector<std::uint8_t> rgba8Readback;
};

struct NativeSceneProfileReceipt
{
    NativeFrontendFrameReceipt frameReceipt{};
    NativeSceneProfileAdmissionResult admission{};
    bool dofPostPassExecuted = false;
    bool defaultProbeAdditiveLightsExecuted = false;
    bool gpuDirectPublished = false;
    std::uint32_t nonDefaultAlphaPixelCount = 0;
    double meanLuma = 0.0;
    double edgeVariance = 0.0;
    std::array<std::uint8_t, 4> centerPixelRgba{0, 0, 0, 0};
};

struct NativeMultiCameraGraphReceipt
{
    std::uint32_t shadowCascadePassesExecuted = 0;
    std::uint32_t projectorShadowPassesExecuted = 0;
    std::uint32_t defaultProbeFacePassesExecuted = 0;
    std::uint32_t localProbeFacePassesExecuted = 0;
    std::uint32_t impostorAtlasPassesExecuted = 0;
    std::uint32_t planarMirrorPassesExecuted = 0;
    std::uint32_t publishedAuxiliaryTextures = 0;
    std::uint32_t gpuDirectPublishedTextures = 0;
    std::uint64_t totalAuxiliaryScenePixels = 0;
    std::uint64_t glUnexpectedViolations = 0;
    std::uint64_t glTotalDependencies = 0;
    std::vector<NativeSceneProfileReceipt> auxiliaryReceipts;
    NativeSceneProfileReceipt mainSceneReceipt{};
};

class NativeFrontendBackendExecutor
{
    template <typename T>
    using Com = Microsoft::WRL::ComPtr<T>;

    struct alignas(16) SceneDrawConstants
    {
        float modelViewProjection[16]{};
        float modelView[16]{};
        float normalRow0[4]{};
        float normalRow1[4]{};
        float normalRow2[4]{};
        float uvRow0[4]{};
        float uvRow1[4]{};
        float baseColorFactor[4]{};
        float emissiveAndCutoff[4]{};
        float pbrParams[4]{};
        float sunDirAndAmbient[4]{};
    };

    struct UiGpuVertex
    {
        float posNdc[2]{};
        float uv[2]{};
        float color[4]{};
    };

    Com<ID3D12Device> mDevice;
    Com<ID3D12CommandQueue> mQueue;
    Com<ID3D12CommandAllocator> mCmdAlloc;
    Com<ID3D12GraphicsCommandList> mCmdList;
    Com<ID3D12Fence> mFence;
    HANDLE mFenceEvent = nullptr;

    Id mDeviceEpoch = 0;
    std::uint64_t mNextFenceValue = 1;

    Com<ID3D12Resource> mColorTarget;
    Com<ID3D12Resource> mDepthTarget;
    Com<ID3D12Resource> mReadbackBuffer;
    Com<ID3D12DescriptorHeap> mRtvHeap;
    Com<ID3D12DescriptorHeap> mDsvHeap;
    std::uint32_t mTargetWidth = 0;
    std::uint32_t mTargetHeight = 0;
    UINT mReadbackRowPitch = 0;
    std::uint64_t mRenderTargetAllocations = 0;

    ID3D12Resource* mHardwareVrsShadingRateImage = nullptr;
    std::uint32_t mHardwareVrsImageWidth = 0;
    std::uint32_t mHardwareVrsImageHeight = 0;
    std::uint32_t mHardwareVrsTileSize = 16;
    bool mHardwareVrsEnabled = false;
    std::uint64_t mHardwareVrsApplications = 0;

    SkyTextureSnapshot mFallbackWhiteTextureSnapshot{};
    Id mFallbackWhiteAssetId = 0x7FFFFFFEu;

    inline static constexpr const char kSceneShaderHlsl[] = R"(
cbuffer SceneCb : register(b0)
{
    row_major float4x4 uModelViewProjection;
    row_major float4x4 uModelView;
    float4 uNormalRow0;
    float4 uNormalRow1;
    float4 uNormalRow2;
    float4 uUvRow0;
    float4 uUvRow1;
    float4 uBaseColorFactor;
    float4 uEmissiveAndCutoff;
    float4 uPbrParams;
    float4 uSunDirAndAmbient;
};

Texture2D<float4> tBaseColor : register(t0);
Texture2D<float4> tSecondary : register(t1);
SamplerState sMaterial : register(s0);

struct VSIn
{
    float3 pos : POSITION;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    float4 weights : BLENDWEIGHT0;
};

struct VSOut
{
    float4 pos : SV_POSITION;
    float3 normalV : NORMAL;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};

VSOut VSMain(VSIn v)
{
    VSOut o;
    o.pos = mul(uModelViewProjection, float4(v.pos, 1.0));
    float3 n;
    n.x = dot(uNormalRow0.xyz, v.normal);
    n.y = dot(uNormalRow1.xyz, v.normal);
    n.z = dot(uNormalRow2.xyz, v.normal);
    float lenN = max(length(n), 1e-4);
    o.normalV = n / lenN;
    float3 uvH = float3(v.uv, 1.0);
    o.uv = float2(dot(uUvRow0.xyz, uvH), dot(uUvRow1.xyz, uvH));
    o.color = v.color;
    return o;
}

float4 PSMain(VSOut i) : SV_TARGET0
{
    float4 tex = tBaseColor.SampleLevel(sMaterial, i.uv, uPbrParams.w);
    float4 sec = tSecondary.SampleLevel(sMaterial, i.uv, uPbrParams.w);
    float4 base = tex * uBaseColorFactor * i.color;
    if (uEmissiveAndCutoff.w > 0.0 && base.a < uEmissiveAndCutoff.w)
        discard;

    uint progKind = (uint)(uPbrParams.z + 0.5);
    float3 L = normalize(uSunDirAndAmbient.xyz);
    float3 N = normalize(i.normalV);
    float ndl = max(abs(dot(N, L)), 0.25);
    float ambient = uSunDirAndAmbient.w;

    float3 lit = base.rgb;
    if (progKind == 0u || progKind == 1u || progKind == 2u)
    {
        lit = base.rgb * (ambient + (1.0 - ambient) * ndl) + uEmissiveAndCutoff.rgb;
    }
    else if (progKind == 4u || progKind == 5u)
    {
        float spec = pow(ndl, 6.0) * 0.22 * sec.g;
        lit = base.rgb * (ambient + (1.0 - ambient) * ndl) + spec + uEmissiveAndCutoff.rgb;
    }
    else
    {
        float metallic = saturate(uPbrParams.x * sec.b);
        float roughness = clamp(uPbrParams.y * sec.g, 0.05, 1.0);
        float3 diffuse = base.rgb * (1.0 - metallic * 0.6);
        float specStrength = (1.0 - roughness * 0.7) * (0.12 + 0.5 * metallic);
        lit = diffuse * (ambient + (1.0 - ambient) * ndl) + specStrength * ndl + uEmissiveAndCutoff.rgb;
    }
    return float4(saturate(lit), saturate(base.a));
}
)";

    inline static constexpr const char kUiShaderHlsl[] = R"(
Texture2D<float4> tUiTex : register(t0);
SamplerState sUi : register(s0);

struct VSIn
{
    float2 posNdc : POSITION;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};

struct VSOut
{
    float4 pos : SV_POSITION;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};

VSOut VSMain(VSIn v)
{
    VSOut o;
    o.pos = float4(v.posNdc.x, v.posNdc.y, 0.0, 1.0);
    o.uv = v.uv;
    o.color = v.color;
    return o;
}

float4 PSMain(VSOut i) : SV_TARGET0
{
    float4 tex = tUiTex.SampleLevel(sUi, i.uv, 0.0);
    return saturate(tex * i.color);
}
)";

    HRESULT ensureRenderTargets(std::uint32_t width, std::uint32_t height)
    {
        if (width == 0 || height == 0) return E_INVALIDARG;
        if (mColorTarget && mDepthTarget && mReadbackBuffer &&
            mTargetWidth == width && mTargetHeight == height)
        {
            return S_OK;
        }

        mColorTarget.Reset();
        mDepthTarget.Reset();
        mReadbackBuffer.Reset();

        if (!mRtvHeap)
        {
            D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
            rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            rtvDesc.NumDescriptors = 1;
            HRESULT hr = mDevice->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&mRtvHeap));
            if (FAILED(hr)) return hr;
        }
        if (!mDsvHeap)
        {
            D3D12_DESCRIPTOR_HEAP_DESC dsvDesc{};
            dsvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
            dsvDesc.NumDescriptors = 1;
            HRESULT hr = mDevice->CreateDescriptorHeap(&dsvDesc, IID_PPV_ARGS(&mDsvHeap));
            if (FAILED(hr)) return hr;
        }

        D3D12_HEAP_PROPERTIES defaultHeap{};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;

        D3D12_RESOURCE_DESC colorDesc{};
        colorDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        colorDesc.Width = width;
        colorDesc.Height = height;
        colorDesc.DepthOrArraySize = 1;
        colorDesc.MipLevels = 1;
        colorDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        colorDesc.SampleDesc.Count = 1;
        colorDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

        HRESULT hr = mDevice->CreateCommittedResource(
            &defaultHeap, D3D12_HEAP_FLAG_NONE, &colorDesc,
            D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, IID_PPV_ARGS(&mColorTarget));
        if (FAILED(hr)) return hr;

        mDevice->CreateRenderTargetView(
            mColorTarget.Get(), nullptr, mRtvHeap->GetCPUDescriptorHandleForHeapStart());

        D3D12_RESOURCE_DESC depthDesc = colorDesc;
        depthDesc.Format = DXGI_FORMAT_R32_TYPELESS;
        depthDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        D3D12_CLEAR_VALUE depthClear{};
        depthClear.Format = DXGI_FORMAT_D32_FLOAT;
        depthClear.DepthStencil.Depth = 1.0f;

        hr = mDevice->CreateCommittedResource(
            &defaultHeap, D3D12_HEAP_FLAG_NONE, &depthDesc,
            D3D12_RESOURCE_STATE_DEPTH_WRITE, &depthClear, IID_PPV_ARGS(&mDepthTarget));
        if (FAILED(hr)) return hr;

        D3D12_DEPTH_STENCIL_VIEW_DESC dsvViewDesc{};
        dsvViewDesc.Format = DXGI_FORMAT_D32_FLOAT;
        dsvViewDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        dsvViewDesc.Flags = D3D12_DSV_FLAG_NONE;
        mDevice->CreateDepthStencilView(
            mDepthTarget.Get(), &dsvViewDesc, mDsvHeap->GetCPUDescriptorHandleForHeapStart());

        const UINT rawRowBytes = width * 4u;
        mReadbackRowPitch = (rawRowBytes + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1u) &
                            ~(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1u);
        const UINT64 readbackBytes = static_cast<UINT64>(mReadbackRowPitch) * height;

        D3D12_HEAP_PROPERTIES readbackHeap{};
        readbackHeap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC rbDesc{};
        rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rbDesc.Width = readbackBytes;
        rbDesc.Height = 1;
        rbDesc.DepthOrArraySize = 1;
        rbDesc.MipLevels = 1;
        rbDesc.SampleDesc.Count = 1;
        rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        hr = mDevice->CreateCommittedResource(
            &readbackHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&mReadbackBuffer));
        if (FAILED(hr)) return hr;

        mTargetWidth = width;
        mTargetHeight = height;
        ++mRenderTargetAllocations;
        return S_OK;
    }

    static D3D12_COMPARISON_FUNC toD3D12DepthFunc(NativeDepthFunc fn) noexcept
    {
        switch (fn)
        {
        case NativeDepthFunc::Never: return D3D12_COMPARISON_FUNC_NEVER;
        case NativeDepthFunc::Always: return D3D12_COMPARISON_FUNC_ALWAYS;
        case NativeDepthFunc::Less: return D3D12_COMPARISON_FUNC_LESS;
        case NativeDepthFunc::LessEqual: return D3D12_COMPARISON_FUNC_LESS_EQUAL;
        case NativeDepthFunc::Equal: return D3D12_COMPARISON_FUNC_EQUAL;
        case NativeDepthFunc::Greater: return D3D12_COMPARISON_FUNC_GREATER;
        case NativeDepthFunc::GreaterEqual: return D3D12_COMPARISON_FUNC_GREATER_EQUAL;
        }
        return D3D12_COMPARISON_FUNC_LESS_EQUAL;
    }

    static void applyBlendMode(
        NativeBlendMode blendMode,
        std::uint8_t colorWriteMask,
        D3D12_RENDER_TARGET_BLEND_DESC& rtBlend) noexcept
    {
        rtBlend = {};
        rtBlend.RenderTargetWriteMask = colorWriteMask & 0x0Fu;
        switch (blendMode)
        {
        case NativeBlendMode::Opaque:
            rtBlend.BlendEnable = FALSE;
            break;
        case NativeBlendMode::AlphaBlend:
            rtBlend.BlendEnable = TRUE;
            rtBlend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
            rtBlend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
            rtBlend.BlendOp = D3D12_BLEND_OP_ADD;
            rtBlend.SrcBlendAlpha = D3D12_BLEND_ONE;
            rtBlend.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
            rtBlend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            break;
        case NativeBlendMode::Additive:
            rtBlend.BlendEnable = TRUE;
            rtBlend.SrcBlend = D3D12_BLEND_ONE;
            rtBlend.DestBlend = D3D12_BLEND_ONE;
            rtBlend.BlendOp = D3D12_BLEND_OP_ADD;
            rtBlend.SrcBlendAlpha = D3D12_BLEND_ONE;
            rtBlend.DestBlendAlpha = D3D12_BLEND_ONE;
            rtBlend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            break;
        case NativeBlendMode::AdditiveWithAlpha:
            rtBlend.BlendEnable = TRUE;
            rtBlend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
            rtBlend.DestBlend = D3D12_BLEND_ONE;
            rtBlend.BlendOp = D3D12_BLEND_OP_ADD;
            rtBlend.SrcBlendAlpha = D3D12_BLEND_ONE;
            rtBlend.DestBlendAlpha = D3D12_BLEND_ONE;
            rtBlend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            break;
        case NativeBlendMode::Multiply:
            rtBlend.BlendEnable = TRUE;
            rtBlend.SrcBlend = D3D12_BLEND_DEST_COLOR;
            rtBlend.DestBlend = D3D12_BLEND_ZERO;
            rtBlend.BlendOp = D3D12_BLEND_OP_ADD;
            rtBlend.SrcBlendAlpha = D3D12_BLEND_DEST_ALPHA;
            rtBlend.DestBlendAlpha = D3D12_BLEND_ZERO;
            rtBlend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            break;
        }
    }

    std::unique_ptr<GrassRenderer> mGrassRecorder;
    std::unique_ptr<PbrMeshRenderer> mPbrRecorder;
    std::unique_ptr<LegacyMaterialRenderer> mLegacyMaterialRecorder;
    std::unique_ptr<BumpRenderer> mBumpRecorder;

    HRESULT getOrBuildScenePipeline(
        const NativeRenderStateContract& renderState,
        NativePipelineCache& psoCache,
        Com<ID3D12RootSignature>& outRootSig,
        Com<ID3D12PipelineState>& outPso)
    {
        Com<ID3DBlob> vs;
        Com<ID3DBlob> ps;
        Com<ID3DBlob> err;
        HRESULT hr = compileCachedD3DShader(
            kSceneShaderHlsl, sizeof(kSceneShaderHlsl) - 1,
            "M2SceneVS", nullptr, nullptr, "VSMain", "vs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS, 0, &vs, &err);
        if (FAILED(hr)) return hr;
        err.Reset();
        hr = compileCachedD3DShader(
            kSceneShaderHlsl, sizeof(kSceneShaderHlsl) - 1,
            "M2ScenePS", nullptr, nullptr, "PSMain", "ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS, 0, &ps, &err);
        if (FAILED(hr)) return hr;

        D3D12_DESCRIPTOR_RANGE srvRange{};
        srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        srvRange.NumDescriptors = 2;
        srvRange.BaseShaderRegister = 0;

        D3D12_DESCRIPTOR_RANGE sampRange{};
        sampRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
        sampRange.NumDescriptors = 1;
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

        Com<ID3DBlob> sigBlob;
        Com<ID3DBlob> errBlob;
        hr = ::D3D12SerializeRootSignature(
            &rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
        if (FAILED(hr)) return hr;

        hr = psoCache.getOrCreateRootSignature(
            mDevice.Get(), 0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), &outRootSig);
        if (FAILED(hr)) return hr;

        static const D3D12_INPUT_ELEMENT_DESC kLayout[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,
                static_cast<UINT>(offsetof(GrassVertex, position)),
                D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,
                static_cast<UINT>(offsetof(GrassVertex, normal)),
                D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0,
                static_cast<UINT>(offsetof(GrassVertex, uv)),
                D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0,
                static_cast<UINT>(offsetof(GrassVertex, color)),
                D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"BLENDWEIGHT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0,
                static_cast<UINT>(offsetof(GrassVertex, weights)),
                D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        };

        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
        psoDesc.pRootSignature = outRootSig.Get();
        psoDesc.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
        psoDesc.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
        psoDesc.InputLayout = {kLayout, static_cast<UINT>(std::size(kLayout))};
        psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        psoDesc.SampleMask = UINT_MAX;
        psoDesc.NumRenderTargets = 1;
        psoDesc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        psoDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        psoDesc.SampleDesc.Count = 1;

        psoDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        switch (renderState.cullMode)
        {
        case NativeCullMode::None:
            psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            break;
        case NativeCullMode::Back:
            psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
            break;
        case NativeCullMode::Front:
            psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_FRONT;
            break;
        }
        psoDesc.RasterizerState.DepthClipEnable = TRUE;

        applyBlendMode(
            renderState.blendMode,
            renderState.colorWriteMask,
            psoDesc.BlendState.RenderTarget[0]);

        psoDesc.DepthStencilState.DepthEnable = renderState.depthEnable ? TRUE : FALSE;
        psoDesc.DepthStencilState.DepthWriteMask = renderState.depthWrite
            ? D3D12_DEPTH_WRITE_MASK_ALL
            : D3D12_DEPTH_WRITE_MASK_ZERO;
        psoDesc.DepthStencilState.DepthFunc = toD3D12DepthFunc(renderState.depthFunc);

        return psoCache.getOrCreateGraphicsPso(mDevice.Get(), psoDesc, &outPso);
    }

    HRESULT getOrBuildUiPipeline(
        const NativeRenderStateContract& renderState,
        NativePipelineCache& psoCache,
        Com<ID3D12RootSignature>& outRootSig,
        Com<ID3D12PipelineState>& outPso)
    {
        Com<ID3DBlob> vs;
        Com<ID3DBlob> ps;
        Com<ID3DBlob> err;
        HRESULT hr = compileCachedD3DShader(
            kUiShaderHlsl, sizeof(kUiShaderHlsl) - 1,
            "M2UiVS", nullptr, nullptr, "VSMain", "vs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS, 0, &vs, &err);
        if (FAILED(hr)) return hr;
        err.Reset();
        hr = compileCachedD3DShader(
            kUiShaderHlsl, sizeof(kUiShaderHlsl) - 1,
            "M2UiPS", nullptr, nullptr, "PSMain", "ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS, 0, &ps, &err);
        if (FAILED(hr)) return hr;

        D3D12_DESCRIPTOR_RANGE srvRange{};
        srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        srvRange.NumDescriptors = 1;
        srvRange.BaseShaderRegister = 0;

        D3D12_DESCRIPTOR_RANGE sampRange{};
        sampRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
        sampRange.NumDescriptors = 1;
        sampRange.BaseShaderRegister = 0;

        D3D12_ROOT_PARAMETER params[2]{};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[0].DescriptorTable.NumDescriptorRanges = 1;
        params[0].DescriptorTable.pDescriptorRanges = &srvRange;
        params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[1].DescriptorTable.NumDescriptorRanges = 1;
        params[1].DescriptorTable.pDescriptorRanges = &sampRange;
        params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_ROOT_SIGNATURE_DESC rsDesc{};
        rsDesc.NumParameters = 2;
        rsDesc.pParameters = params;
        rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

        Com<ID3DBlob> sigBlob;
        Com<ID3DBlob> errBlob;
        hr = ::D3D12SerializeRootSignature(
            &rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
        if (FAILED(hr)) return hr;

        hr = psoCache.getOrCreateRootSignature(
            mDevice.Get(), 0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), &outRootSig);
        if (FAILED(hr)) return hr;

        static const D3D12_INPUT_ELEMENT_DESC kUiLayout[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0,
                static_cast<UINT>(offsetof(UiGpuVertex, posNdc)),
                D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0,
                static_cast<UINT>(offsetof(UiGpuVertex, uv)),
                D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0,
                static_cast<UINT>(offsetof(UiGpuVertex, color)),
                D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        };

        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
        psoDesc.pRootSignature = outRootSig.Get();
        psoDesc.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
        psoDesc.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
        psoDesc.InputLayout = {kUiLayout, static_cast<UINT>(std::size(kUiLayout))};
        psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        psoDesc.SampleMask = UINT_MAX;
        psoDesc.NumRenderTargets = 1;
        psoDesc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        psoDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        psoDesc.SampleDesc.Count = 1;
        psoDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        switch (renderState.cullMode)
        {
        case NativeCullMode::None:
            psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            break;
        case NativeCullMode::Back:
            psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
            break;
        case NativeCullMode::Front:
            psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_FRONT;
            break;
        }
        psoDesc.RasterizerState.DepthClipEnable = TRUE;

        applyBlendMode(
            renderState.blendMode,
            renderState.colorWriteMask,
            psoDesc.BlendState.RenderTarget[0]);

        psoDesc.DepthStencilState.DepthEnable = FALSE;
        psoDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;

        return psoCache.getOrCreateGraphicsPso(mDevice.Get(), psoDesc, &outPso);
    }

public:
    ~NativeFrontendBackendExecutor()
    {
        if (mFenceEvent)
        {
            ::CloseHandle(mFenceEvent);
            mFenceEvent = nullptr;
        }
    }

    HRESULT initialize(ID3D12Device* device, Id deviceEpoch = 1)
    {
        if (!device || deviceEpoch == 0) return E_INVALIDARG;

        if (mFenceEvent)
        {
            ::CloseHandle(mFenceEvent);
            mFenceEvent = nullptr;
        }
        mColorTarget.Reset();
        mDepthTarget.Reset();
        mReadbackBuffer.Reset();
        mPostSourceTex.Reset();
        mRtvHeap.Reset();
        mDsvHeap.Reset();
        mGrassRecorder.reset();
        mPbrRecorder.reset();
        mLegacyMaterialRecorder.reset();
        mBumpRecorder.reset();
        mTargetWidth = 0;
        mTargetHeight = 0;
        mPostSourceWidth = 0;
        mPostSourceHeight = 0;
        mRenderTargetAllocations = 0;
        mHardwareVrsShadingRateImage = nullptr;
        mHardwareVrsImageWidth = 0;
        mHardwareVrsImageHeight = 0;
        mHardwareVrsTileSize = 16;
        mHardwareVrsEnabled = false;
        mHardwareVrsApplications = 0;
        mTemporalHistory = {};

        D3D12_COMMAND_QUEUE_DESC qDesc{};
        qDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        HRESULT hr = device->CreateCommandQueue(&qDesc, IID_PPV_ARGS(&mQueue));
        if (FAILED(hr)) return hr;

        hr = device->CreateCommandAllocator(
            D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&mCmdAlloc));
        if (FAILED(hr)) return hr;

        hr = device->CreateCommandList(
            0, D3D12_COMMAND_LIST_TYPE_DIRECT, mCmdAlloc.Get(), nullptr, IID_PPV_ARGS(&mCmdList));
        if (FAILED(hr)) return hr;
        mCmdList->Close();

        hr = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&mFence));
        if (FAILED(hr)) return hr;

        mFenceEvent = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!mFenceEvent) return HRESULT_FROM_WIN32(::GetLastError());

        mDevice = device;
        mDeviceEpoch = deviceEpoch;
        mNextFenceValue = 1;

        mFallbackWhiteTextureSnapshot = {};
        mFallbackWhiteTextureSnapshot.resource = mFallbackWhiteAssetId;
        mFallbackWhiteTextureSnapshot.revision = 1;
        mFallbackWhiteTextureSnapshot.role = SkyTextureRole::Environment;
        mFallbackWhiteTextureSnapshot.format = SkyTextureFormat::LinearRGBA8;
        mFallbackWhiteTextureSnapshot.u = SkyTextureWrap::Clamp;
        mFallbackWhiteTextureSnapshot.v = SkyTextureWrap::Clamp;
        mFallbackWhiteTextureSnapshot.filter = SkyTextureFilter::Linear;
        SkyTextureMip mip{};
        mip.width = 1;
        mip.height = 1;
        mip.bytes = {255, 255, 255, 255};
        mFallbackWhiteTextureSnapshot.mips = {mip};
        mFallbackWhiteTextureSnapshot.revision = skyTextureContentRevision(mFallbackWhiteTextureSnapshot);

        return S_OK;
    }

    std::uint64_t renderTargetAllocations() const noexcept { return mRenderTargetAllocations; }
    Id deviceEpoch() const noexcept { return mDeviceEpoch; }
    ID3D12Device* device() const noexcept { return mDevice.Get(); }
    ID3D12CommandQueue* commandQueue() const noexcept { return mQueue.Get(); }
    void setHardwareVrsState(
        ID3D12Resource* shadingRateImage,
        std::uint32_t imageWidth,
        std::uint32_t imageHeight,
        std::uint32_t tileSize,
        bool enabled) noexcept
    {
        mHardwareVrsShadingRateImage = enabled ? shadingRateImage : nullptr;
        mHardwareVrsImageWidth = enabled ? imageWidth : 0u;
        mHardwareVrsImageHeight = enabled ? imageHeight : 0u;
        mHardwareVrsTileSize = (tileSize > 0u) ? tileSize : 16u;
        mHardwareVrsEnabled = enabled && (shadingRateImage != nullptr);
    }
    std::uint64_t hardwareVrsApplications() const noexcept { return mHardwareVrsApplications; }
    NativeMainCameraTemporalHistory& temporalHistory() noexcept { return mTemporalHistory; }
    const NativeMainCameraTemporalHistory& temporalHistory() const noexcept { return mTemporalHistory; }
    const SkyTextureSnapshot& fallbackWhiteTextureSnapshot() const noexcept
    {
        return mFallbackWhiteTextureSnapshot;
    }

    HRESULT recordNativeGrassPass(
        const NativeFrontendFramePacket& packet,
        const std::vector<SkyTextureSnapshot>& sourceTextures,
        const std::vector<NativeVertexBufferContract>& sourceBuffers,
        NativeGlAuditTracker& glTracker,
        TerrainOutputSnapshot* outSnapshot = nullptr,
        TexturedMeshMode mode = TexturedMeshMode::GrassMask,
        NativeFrontendBackendCheck* outCheck = nullptr)
    {
        const auto setCheck = [&](NativeFrontendBackendCheck c, HRESULT hr) {
            if (outCheck) *outCheck = c;
            return hr;
        };
        if (!mDevice || !mQueue) return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, E_UNEXPECTED);
        if (validateDirectGlCallInventory() != NativeGlIsolationCheck::Ready)
            return setCheck(NativeFrontendBackendCheck::DirectGlInventoryViolation, E_FAIL);
        if (!packet.valid())
            return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);
        if (packet.epoch != mDeviceEpoch)
            return setCheck(NativeFrontendBackendCheck::DeviceEpochMismatch, DXGI_ERROR_DEVICE_REMOVED);
        if (glTracker.unexpectedViolations() != 0 || glTracker.active() ||
            threadNativeGlAuditTracker().unexpectedViolations() != 0)
            return setCheck(NativeFrontendBackendCheck::GlIsolationViolation, E_FAIL);

        NativeGlIsolationScope glScope(glTracker, packet.frame.number, packet.epoch, true, 0);
        if (!glScope.opened() || glScope.validate() != NativeGlIsolationCheck::Ready)
            return setCheck(NativeFrontendBackendCheck::GlIsolationViolation, E_FAIL);

        GrassSnapshot snapshot{};
        GrassFrameView view{};
        if (!populateFromFrontendDraw(packet, sourceBuffers, sourceTextures, snapshot, view, mode))
            return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);

        TerrainPipelineConfig cfg{};
        cfg.emissive = true;
        if (!mGrassRecorder)
        {
            auto candidate = std::make_unique<GrassRenderer>();
            HRESULT hr = candidate->create(mDevice.Get(), mQueue.Get(), cfg, snapshot, nullptr, mode);
            if (FAILED(hr)) return setCheck(NativeFrontendBackendCheck::PipelineCreationFailure, hr);
            mGrassRecorder = std::move(candidate);
        }
        HRESULT hr = mGrassRecorder->record(snapshot, view);
        if (FAILED(hr)) return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);
        if (outSnapshot)
        {
            hr = mGrassRecorder->snapshot(*outSnapshot);
            if (FAILED(hr)) return setCheck(NativeFrontendBackendCheck::ReadbackFailure, hr);
        }
        hr = mGrassRecorder->submit();
        if (FAILED(hr)) return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);
        hr = mGrassRecorder->wait();
        if (FAILED(hr)) return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);
        if (glScope.validate() != NativeGlIsolationCheck::Ready ||
            threadNativeGlAuditTracker().unexpectedViolations() != 0)
            return setCheck(NativeFrontendBackendCheck::GlIsolationViolation, E_FAIL);
        return setCheck(NativeFrontendBackendCheck::Ready, S_OK);
    }

    HRESULT executeConnectedNativeRecorders(
        const NativeFrontendFramePacket& packet,
        const std::vector<SkyTextureSnapshot>& sourceTextures,
        const std::vector<NativeVertexBufferContract>& sourceBuffers,
        NativeGlAuditTracker& glTracker,
        NativeConnectedRecordersReceipt& outReceipt,
        NativeFrontendBackendCheck* outCheck = nullptr)
    {
        outReceipt = {};
        const auto setCheck = [&](NativeFrontendBackendCheck c, HRESULT hr) {
            if (outCheck) *outCheck = c;
            return hr;
        };
        if (!mDevice || !mQueue) return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, E_UNEXPECTED);
        if (validateDirectGlCallInventory() != NativeGlIsolationCheck::Ready)
            return setCheck(NativeFrontendBackendCheck::DirectGlInventoryViolation, E_FAIL);
        if (!packet.valid())
            return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);
        if (packet.epoch != mDeviceEpoch)
            return setCheck(NativeFrontendBackendCheck::DeviceEpochMismatch, DXGI_ERROR_DEVICE_REMOVED);
        if (glTracker.unexpectedViolations() != 0 || glTracker.active() ||
            threadNativeGlAuditTracker().unexpectedViolations() != 0)
        {
            outReceipt.glUnexpectedViolations = glTracker.unexpectedViolations() +
                threadNativeGlAuditTracker().unexpectedViolations();
            outReceipt.glTotalDependencies = glTracker.totalDependencies();
            return setCheck(NativeFrontendBackendCheck::GlIsolationViolation, E_FAIL);
        }

        NativeGlIsolationScope glScope(glTracker, packet.frame.number, packet.epoch, true, 0);
        if (!glScope.opened() || glScope.validate() != NativeGlIsolationCheck::Ready)
            return setCheck(NativeFrontendBackendCheck::GlIsolationViolation, E_FAIL);

        const auto psoBefore = processNativePipelineCache().stats();
        const auto shaderBefore = cachedD3DShaderStats();
        TerrainPipelineConfig cfg{};
        cfg.emissive = true;

        // 1. GrassRenderer
        {
            GrassSnapshot grassSnap{};
            GrassFrameView grassView{};
            if (populateFromFrontendDraw(
                    packet, sourceBuffers, sourceTextures, grassSnap, grassView, TexturedMeshMode::GrassMask))
            {
                if (!mGrassRecorder)
                {
                    auto candidate = std::make_unique<GrassRenderer>();
                    HRESULT hr = candidate->create(
                        mDevice.Get(), mQueue.Get(), cfg, grassSnap, nullptr, TexturedMeshMode::GrassMask);
                    if (FAILED(hr)) return setCheck(NativeFrontendBackendCheck::PipelineCreationFailure, hr);
                    mGrassRecorder = std::move(candidate);
                }
                HRESULT hr = mGrassRecorder->record(grassSnap, grassView);
                if (FAILED(hr)) return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);
                hr = mGrassRecorder->submit();
                if (FAILED(hr)) return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);
                hr = mGrassRecorder->wait();
                if (FAILED(hr)) return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);
                outReceipt.grassExecuted = true;
                outReceipt.grassResourceBuilds = mGrassRecorder->resourceBuilds();
                outReceipt.grassTargetGenerations = mGrassRecorder->targetGenerations();
            }
        }

        // 2. PbrMeshRenderer
        {
            PbrMeshSnapshot pbrSnap{};
            GrassFrameView pbrView{};
            if (populateFromFrontendDraw(
                    packet, sourceBuffers, sourceTextures, pbrSnap, pbrView, PbrMeshMode::Opaque))
            {
                if (!mPbrRecorder)
                {
                    auto candidate = std::make_unique<PbrMeshRenderer>();
                    HRESULT hr = candidate->create(mDevice.Get(), mQueue.Get(), cfg, pbrSnap);
                    if (FAILED(hr)) return setCheck(NativeFrontendBackendCheck::PipelineCreationFailure, hr);
                    mPbrRecorder = std::move(candidate);
                }
                HRESULT hr = mPbrRecorder->record(pbrSnap, pbrView);
                if (FAILED(hr)) return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);
                hr = mPbrRecorder->submit();
                if (FAILED(hr)) return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);
                hr = mPbrRecorder->wait();
                if (FAILED(hr)) return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);
                outReceipt.pbrExecuted = true;
                outReceipt.pbrResourceBuilds = mPbrRecorder->resourceBuilds();
                outReceipt.pbrTargetGenerations = mPbrRecorder->targetGenerations();
            }
        }

        // 3. LegacyMaterialRenderer
        {
            LegacyMaterialSnapshot legacySnap{};
            GrassFrameView legacyView{};
            if (populateFromFrontendDraw(
                    packet, sourceBuffers, sourceTextures, legacySnap, legacyView))
            {
                if (!mLegacyMaterialRecorder)
                {
                    auto candidate = std::make_unique<LegacyMaterialRenderer>();
                    HRESULT hr = candidate->create(mDevice.Get(), mQueue.Get(), cfg, legacySnap);
                    if (FAILED(hr)) return setCheck(NativeFrontendBackendCheck::PipelineCreationFailure, hr);
                    mLegacyMaterialRecorder = std::move(candidate);
                }
                HRESULT hr = mLegacyMaterialRecorder->record(legacySnap, legacyView);
                if (FAILED(hr)) return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);
                hr = mLegacyMaterialRecorder->submit();
                if (FAILED(hr)) return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);
                hr = mLegacyMaterialRecorder->wait();
                if (FAILED(hr)) return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);
                outReceipt.legacyMaterialExecuted = true;
                outReceipt.legacyMaterialResourceBuilds = mLegacyMaterialRecorder->resourceBuilds();
                outReceipt.legacyMaterialTargetGenerations = mLegacyMaterialRecorder->targetGenerations();
            }
        }

        // 4. BumpRenderer
        {
            LegacyMaterialSnapshot bumpSnap{};
            GrassFrameView bumpView{};
            if (BumpRenderer::populateFromFrontendDraw(
                    packet, sourceBuffers, sourceTextures, bumpSnap, bumpView))
            {
                if (!mBumpRecorder)
                {
                    auto candidate = std::make_unique<BumpRenderer>();
                    HRESULT hr = candidate->create(mDevice.Get(), mQueue.Get(), cfg, bumpSnap);
                    if (FAILED(hr)) return setCheck(NativeFrontendBackendCheck::PipelineCreationFailure, hr);
                    mBumpRecorder = std::move(candidate);
                }
                HRESULT hr = mBumpRecorder->record(bumpSnap, bumpView);
                if (FAILED(hr)) return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);
                hr = mBumpRecorder->submit();
                if (FAILED(hr)) return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);
                hr = mBumpRecorder->wait();
                if (FAILED(hr)) return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);
                outReceipt.bumpExecuted = true;
                outReceipt.bumpResourceBuilds = mBumpRecorder->resourceBuilds();
                outReceipt.bumpTargetGenerations = mBumpRecorder->targetGenerations();
            }
        }

        if (!outReceipt.grassExecuted && !outReceipt.pbrExecuted &&
            !outReceipt.legacyMaterialExecuted && !outReceipt.bumpExecuted)
        {
            return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);
        }

        const auto psoAfter = processNativePipelineCache().stats();
        const auto shaderAfter = cachedD3DShaderStats();
        outReceipt.frameNumber = packet.frame.number;
        outReceipt.deviceEpoch = mDeviceEpoch;
        outReceipt.psoCacheHitsDelta = psoAfter.graphicsPsoHits - psoBefore.graphicsPsoHits;
        outReceipt.psoCacheMissesDelta = psoAfter.graphicsPsoMisses - psoBefore.graphicsPsoMisses;
        outReceipt.shaderHitsDelta = shaderAfter.hits - shaderBefore.hits;
        outReceipt.shaderMissesDelta = shaderAfter.misses - shaderBefore.misses;
        outReceipt.glUnexpectedViolations = glTracker.unexpectedViolations() +
            threadNativeGlAuditTracker().unexpectedViolations();
        outReceipt.glTotalDependencies = glTracker.totalDependencies() +
            threadNativeGlAuditTracker().totalDependencies();
        if (glScope.validate() != NativeGlIsolationCheck::Ready ||
            outReceipt.glUnexpectedViolations != 0)
            return setCheck(NativeFrontendBackendCheck::GlIsolationViolation, E_FAIL);

        return setCheck(NativeFrontendBackendCheck::Ready, S_OK);
    }

    HRESULT executeFrame(
        const NativeFrontendFramePacket& packet,
        const std::vector<SkyTextureSnapshot>& sourceTextures,
        const std::vector<NativeVertexBufferContract>& sourceBuffers,
        NativeAssetCache& assetCache,
        NativeResourceArena& resourceArena,
        NativePipelineCache& psoCache,
        NativeGlAuditTracker& glTracker,
        NativeFrontendFrameReceipt& outReceipt,
        NativeFrontendBackendCheck* outCheck = nullptr,
        bool autoRetireFrameFence = true)
    {
        outReceipt = {};
        const auto setCheck = [&](NativeFrontendBackendCheck c, HRESULT hr) {
            if (outCheck) *outCheck = c;
            return hr;
        };

        if (!mDevice) return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, E_UNEXPECTED);
        if (validateDirectGlCallInventory() != NativeGlIsolationCheck::Ready)
            return setCheck(NativeFrontendBackendCheck::DirectGlInventoryViolation, E_FAIL);

        if (!packet.valid())
            return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);

        if (glTracker.unexpectedViolations() != 0 || glTracker.active() ||
            threadNativeGlAuditTracker().unexpectedViolations() != 0)
        {
            outReceipt.glUnexpectedViolations = glTracker.unexpectedViolations() +
                threadNativeGlAuditTracker().unexpectedViolations();
            outReceipt.glTotalDependencies = glTracker.totalDependencies() +
                threadNativeGlAuditTracker().totalDependencies();
            return setCheck(NativeFrontendBackendCheck::GlIsolationViolation, E_FAIL);
        }

        NativeGlIsolationScope glScope(glTracker, packet.frame.number, packet.epoch, true, 0);
        if (!glScope.opened() || glScope.validate() != NativeGlIsolationCheck::Ready)
        {
            outReceipt.glUnexpectedViolations = glTracker.unexpectedViolations();
            outReceipt.glTotalDependencies = glTracker.totalDependencies();
            return setCheck(NativeFrontendBackendCheck::GlIsolationViolation, E_FAIL);
        }

        if (packet.epoch != mDeviceEpoch ||
            assetCache.deviceEpoch() != mDeviceEpoch ||
            resourceArena.deviceEpoch() != mDeviceEpoch ||
            psoCache.deviceEpoch() != mDeviceEpoch)
        {
            return setCheck(NativeFrontendBackendCheck::DeviceEpochMismatch, DXGI_ERROR_DEVICE_REMOVED);
        }

        const auto psoBefore = psoCache.stats();
        const auto shaderBefore = cachedD3DShaderStats();
        const auto assetBefore = assetCache.queryResidency();
        const auto arenaBefore = resourceArena.stats();
        const std::uint64_t rtAllocsBefore = mRenderTargetAllocations;

        HRESULT hr = ensureRenderTargets(
            packet.sceneTarget.extent.width, packet.sceneTarget.extent.height);
        if (FAILED(hr))
            return setCheck(NativeFrontendBackendCheck::RenderTargetFailure, hr);

        const std::uint64_t fenceValue = mNextFenceValue++;

        NativeCachedTextureLease fallbackLease{};
        NativeAssetCacheCheck cacheCheck = NativeAssetCacheCheck::Ready;
        hr = assetCache.acquireTexture(
            mFallbackWhiteTextureSnapshot, fenceValue, fallbackLease, &cacheCheck);
        if (FAILED(hr))
            return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);

        const auto findSourceTex = [&](Id assetId, std::uint64_t revision) -> const SkyTextureSnapshot* {
            for (const auto& t : sourceTextures)
            {
                if (t.resource == assetId && t.revision == revision) return &t;
            }
            return nullptr;
        };
        const auto findSourceBuf = [&](Id bufferId) -> const NativeVertexBufferContract* {
            for (const auto& b : sourceBuffers)
            {
                if (b.bufferId == bufferId) return &b;
            }
            return nullptr;
        };

        struct ResolvedSceneDraw
        {
            const NativeSceneDrawCommand* cmd = nullptr;
            NativeCachedBufferLease bufLease{};
            NativeCachedTextureLease baseTexLease{};
            NativeCachedTextureLease secTexLease{};
            NativeCbvAllocation cbvAlloc{};
            NativeDescriptorTableAllocation srvTable{};
            NativeDescriptorTableAllocation sampTable{};
            Com<ID3D12RootSignature> rootSig;
            Com<ID3D12PipelineState> pso;
        };

        std::vector<ResolvedSceneDraw> resolvedSceneDraws;
        resolvedSceneDraws.reserve(packet.sceneDraws.size());

        for (const auto& draw : packet.sceneDraws)
        {
            ResolvedSceneDraw r{};
            r.cmd = &draw;

            const NativeVertexBufferContract* srcBuf = findSourceBuf(draw.vertexBufferId);
            if (!srcBuf || srcBuf->revision != draw.vertexBufferRevision ||
                !nativeDrawIndexRangeFits(draw.firstIndex, draw.indexCount, srcBuf->indices.size()))
                return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);

            hr = assetCache.acquireVertexBuffer(*srcBuf, fenceValue, r.bufLease, &cacheCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);

            r.baseTexLease = fallbackLease;
            r.secTexLease = fallbackLease;
            for (unsigned s = 0; s < draw.material.slotCount; ++s)
            {
                const auto& slot = draw.material.slots[s];
                const SkyTextureSnapshot* snap = findSourceTex(slot.assetId, slot.contentRevision);
                if (!snap)
                    return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);

                SkyTextureSnapshot typedSnap = *snap;
                typedSnap.role = slot.role;
                typedSnap.format = slot.sampler.format;
                typedSnap.u = slot.sampler.wrapU;
                typedSnap.v = slot.sampler.wrapV;
                typedSnap.filter = slot.sampler.filter;
                typedSnap.lastMip = slot.sampler.lastMip;

                NativeCachedTextureLease lease{};
                hr = assetCache.acquireTexture(typedSnap, fenceValue, lease, &cacheCheck);
                if (FAILED(hr))
                    return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);

                if (s == 0)
                    r.baseTexLease = lease;
                else if (s == 1)
                    r.secTexLease = lease;
            }

            GrassDrawMatrices derivedMatrices{};
            if (!packet.camera.deriveDrawMatrices(draw.modelMatrix, derivedMatrices))
                return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);

            SceneDrawConstants cb{};
            std::memcpy(
                cb.modelViewProjection,
                derivedMatrices.modelViewProjection.data(),
                sizeof(cb.modelViewProjection));
            std::memcpy(
                cb.modelView,
                derivedMatrices.modelView.data(),
                sizeof(cb.modelView));
            std::memcpy(cb.normalRow0, &derivedMatrices.normalTransform[0], 4 * sizeof(float));
            std::memcpy(cb.normalRow1, &derivedMatrices.normalTransform[4], 4 * sizeof(float));
            std::memcpy(cb.normalRow2, &derivedMatrices.normalTransform[8], 4 * sizeof(float));
            std::memcpy(cb.uvRow0, draw.material.slots[0].uvRow0.data(), sizeof(cb.uvRow0));
            std::memcpy(cb.uvRow1, draw.material.slots[0].uvRow1.data(), sizeof(cb.uvRow1));
            std::memcpy(
                cb.baseColorFactor,
                draw.material.baseColorFactor.data(),
                sizeof(cb.baseColorFactor));
            cb.emissiveAndCutoff[0] = draw.material.emissiveFactor[0];
            cb.emissiveAndCutoff[1] = draw.material.emissiveFactor[1];
            cb.emissiveAndCutoff[2] = draw.material.emissiveFactor[2];
            const bool isAlphaMask =
                draw.material.family == NativeMaterialFamily::SimpleAlphaMask ||
                draw.material.family == NativeMaterialFamily::GrassMask ||
                draw.material.family == NativeMaterialFamily::PbrAlphaMask;
            cb.emissiveAndCutoff[3] = isAlphaMask ? draw.material.alphaCutoff : 0.0f;
            cb.pbrParams[0] = draw.material.metallicFactor;
            cb.pbrParams[1] = draw.material.roughnessFactor;
            cb.pbrParams[2] = static_cast<float>(static_cast<unsigned>(draw.shader.program));
            cb.pbrParams[3] = draw.material.slots[0].sampler.lastMip
                ? static_cast<float>(*draw.material.slots[0].sampler.lastMip)
                : 0.0f;
            cb.sunDirAndAmbient[0] = 0.35f;
            cb.sunDirAndAmbient[1] = 0.80f;
            cb.sunDirAndAmbient[2] = 0.48f;
            cb.sunDirAndAmbient[3] = 0.35f;

            NativeArenaCheck arenaCheck = NativeArenaCheck::Ready;
            hr = resourceArena.allocateCbv(&cb, sizeof(cb), fenceValue, r.cbvAlloc, &arenaCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);

            hr = resourceArena.allocateSrvTable(2, fenceValue, r.srvTable, &arenaCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);

            hr = resourceArena.allocateSamplerTable(1, fenceValue, r.sampTable, &arenaCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);

            mDevice->CreateShaderResourceView(
                r.baseTexLease.texture, &r.baseTexLease.srv, r.srvTable.cpuHandle(0));
            mDevice->CreateShaderResourceView(
                r.secTexLease.texture, &r.secTexLease.srv, r.srvTable.cpuHandle(1));
            mDevice->CreateSampler(&r.baseTexLease.sampler, r.sampTable.cpuHandle(0));

            hr = getOrBuildScenePipeline(draw.renderState, psoCache, r.rootSig, r.pso);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::PipelineCreationFailure, hr);

            resolvedSceneDraws.push_back(std::move(r));
        }

        struct ResolvedUiDraw
        {
            const NativeUiDrawCommand* cmd = nullptr;
            NativeCachedTextureLease texLease{};
            NativeUploadAllocation vbAlloc{};
            std::uint32_t expandedVertexCount = 0;
            NativeDescriptorTableAllocation srvTable{};
            NativeDescriptorTableAllocation sampTable{};
            Com<ID3D12RootSignature> rootSig;
            Com<ID3D12PipelineState> pso;
        };

        std::vector<ResolvedUiDraw> resolvedUiDraws;
        resolvedUiDraws.reserve(packet.uiDraws.size());

        const float screenW = static_cast<float>(packet.uiTarget.extent.width);
        const float screenH = static_cast<float>(packet.uiTarget.extent.height);

        for (const auto& ui : packet.uiDraws)
        {
            ResolvedUiDraw r{};
            r.cmd = &ui;
            const SkyTextureSnapshot* snap = findSourceTex(ui.textureAssetId, ui.textureRevision);
            if (!snap)
                return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);

            hr = assetCache.acquireTexture(*snap, fenceValue, r.texLease, &cacheCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);

            hr = getOrBuildUiPipeline(ui.renderState, psoCache, r.rootSig, r.pso);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::PipelineCreationFailure, hr);

            std::vector<UiGpuVertex> gpuVerts;
            gpuVerts.reserve(ui.indices.size());
            for (std::uint32_t idx : ui.indices)
            {
                const auto& srcV = ui.vertices[idx];
                const float px = (srcV.position[0] + ui.uiTranslation[0]) * ui.uiScale[0];
                const float py = (srcV.position[1] + ui.uiTranslation[1]) * ui.uiScale[1];
                UiGpuVertex gv{};
                gv.posNdc[0] = (px / screenW) * 2.0f - 1.0f;
                gv.posNdc[1] = 1.0f - (py / screenH) * 2.0f;
                gv.uv[0] = srcV.uv[0];
                gv.uv[1] = srcV.uv[1];
                gv.color[0] = static_cast<float>(srcV.color[0]) / 255.0f;
                gv.color[1] = static_cast<float>(srcV.color[1]) / 255.0f;
                gv.color[2] = static_cast<float>(srcV.color[2]) / 255.0f;
                gv.color[3] = static_cast<float>(srcV.color[3]) / 255.0f;
                gpuVerts.push_back(gv);
            }

            r.expandedVertexCount = static_cast<std::uint32_t>(gpuVerts.size());
            const std::uint64_t vbBytes = gpuVerts.size() * sizeof(UiGpuVertex);
            NativeArenaCheck arenaCheck = NativeArenaCheck::Ready;
            hr = resourceArena.allocateUpload(
                vbBytes, alignof(UiGpuVertex), fenceValue, r.vbAlloc, &arenaCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);
            std::memcpy(r.vbAlloc.cpuPtr, gpuVerts.data(), static_cast<std::size_t>(vbBytes));

            hr = resourceArena.allocateSrvTable(1, fenceValue, r.srvTable, &arenaCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);
            hr = resourceArena.allocateSamplerTable(1, fenceValue, r.sampTable, &arenaCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);

            mDevice->CreateShaderResourceView(
                r.texLease.texture, &r.texLease.srv, r.srvTable.cpuHandle(0));
            mDevice->CreateSampler(&r.texLease.sampler, r.sampTable.cpuHandle(0));

            resolvedUiDraws.push_back(std::move(r));
        }

        if (glScope.validate() != NativeGlIsolationCheck::Ready ||
            threadNativeGlAuditTracker().unexpectedViolations() != 0)
        {
            outReceipt.glUnexpectedViolations = glTracker.unexpectedViolations() +
                threadNativeGlAuditTracker().unexpectedViolations();
            outReceipt.glTotalDependencies = glTracker.totalDependencies() +
                threadNativeGlAuditTracker().totalDependencies();
            return setCheck(NativeFrontendBackendCheck::GlIsolationViolation, E_FAIL);
        }

        hr = mCmdAlloc->Reset();
        if (FAILED(hr))
            return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);
        hr = mCmdList->Reset(mCmdAlloc.Get(), nullptr);
        if (FAILED(hr))
            return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);

        unsigned uploadedCount = 0;
        hr = assetCache.recordPendingUploads(mCmdList.Get(), fenceValue, &uploadedCount);
        if (FAILED(hr))
        {
            mCmdList->Close();
            return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);
        }

        D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = mRtvHeap->GetCPUDescriptorHandleForHeapStart();
        D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle = mDsvHeap->GetCPUDescriptorHandleForHeapStart();

        mCmdList->OMSetRenderTargets(1, &rtvHandle, FALSE, &dsvHandle);
        mCmdList->ClearRenderTargetView(rtvHandle, packet.sceneClearColor.data(), 0, nullptr);
        mCmdList->ClearDepthStencilView(dsvHandle, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

        D3D12_VIEWPORT vp{};
        vp.TopLeftX = 0.0f;
        vp.TopLeftY = 0.0f;
        vp.Width = static_cast<float>(packet.sceneTarget.extent.width);
        vp.Height = static_cast<float>(packet.sceneTarget.extent.height);
        vp.MinDepth = 0.0f;
        vp.MaxDepth = 1.0f;
        mCmdList->RSSetViewports(1, &vp);

        D3D12_RECT fullScissor{
            0, 0,
            static_cast<LONG>(packet.sceneTarget.extent.width),
            static_cast<LONG>(packet.sceneTarget.extent.height)};
        mCmdList->RSSetScissorRects(1, &fullScissor);

        ID3D12DescriptorHeap* heaps[2] = {
            resourceArena.srvHeap(),
            resourceArena.samplerHeap()};
        mCmdList->SetDescriptorHeaps(2, heaps);

        // Pass 1: 3D Scene Draws
        mCmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        for (const auto& r : resolvedSceneDraws)
        {
            D3D12_RECT sc = fullScissor;
            if (r.cmd->renderState.scissorEnable)
            {
                sc.left = r.cmd->renderState.scissorRect[0];
                sc.top = r.cmd->renderState.scissorRect[1];
                sc.right = r.cmd->renderState.scissorRect[2];
                sc.bottom = r.cmd->renderState.scissorRect[3];
            }
            mCmdList->RSSetScissorRects(1, &sc);

            mCmdList->SetGraphicsRootSignature(r.rootSig.Get());
            mCmdList->SetPipelineState(r.pso.Get());
            mCmdList->SetGraphicsRootConstantBufferView(0, r.cbvAlloc.gpuAddress);
            mCmdList->SetGraphicsRootDescriptorTable(1, r.srvTable.gpuBase);
            mCmdList->SetGraphicsRootDescriptorTable(2, r.sampTable.gpuBase);
            mCmdList->IASetVertexBuffers(0, 1, &r.bufLease.vertexView);
            mCmdList->IASetIndexBuffer(&r.bufLease.indexView);
            mCmdList->DrawIndexedInstanced(
                r.cmd->indexCount, 1, r.cmd->firstIndex, 0, 0);
        }

        // Pass 2: 2D UI / HUD Draws (LLRender replacement)
        for (const auto& r : resolvedUiDraws)
        {
            mCmdList->SetGraphicsRootSignature(r.rootSig.Get());
            mCmdList->SetPipelineState(r.pso.Get());
            mCmdList->SetGraphicsRootDescriptorTable(0, r.srvTable.gpuBase);
            mCmdList->SetGraphicsRootDescriptorTable(1, r.sampTable.gpuBase);

            D3D12_RECT sc = fullScissor;
            if (r.cmd->renderState.scissorEnable)
            {
                sc.left = r.cmd->renderState.scissorRect[0];
                sc.top = r.cmd->renderState.scissorRect[1];
                sc.right = r.cmd->renderState.scissorRect[2];
                sc.bottom = r.cmd->renderState.scissorRect[3];
            }
            mCmdList->RSSetScissorRects(1, &sc);

            D3D12_VERTEX_BUFFER_VIEW uiVbv{};
            uiVbv.BufferLocation = r.vbAlloc.gpuAddress;
            uiVbv.SizeInBytes = static_cast<UINT>(r.vbAlloc.sizeBytes);
            uiVbv.StrideInBytes = sizeof(UiGpuVertex);
            mCmdList->IASetVertexBuffers(0, 1, &uiVbv);
            mCmdList->DrawInstanced(r.expandedVertexCount, 1, 0, 0);
        }

        // Pass 3: Barrier transition + readback
        D3D12_RESOURCE_BARRIER toCopy{};
        toCopy.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        toCopy.Transition.pResource = mColorTarget.Get();
        toCopy.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        toCopy.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        toCopy.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        mCmdList->ResourceBarrier(1, &toCopy);

        D3D12_TEXTURE_COPY_LOCATION srcLoc{};
        srcLoc.pResource = mColorTarget.Get();
        srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        srcLoc.SubresourceIndex = 0;

        D3D12_TEXTURE_COPY_LOCATION dstLoc{};
        dstLoc.pResource = mReadbackBuffer.Get();
        dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dstLoc.PlacedFootprint.Offset = 0;
        dstLoc.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        dstLoc.PlacedFootprint.Footprint.Width = packet.sceneTarget.extent.width;
        dstLoc.PlacedFootprint.Footprint.Height = packet.sceneTarget.extent.height;
        dstLoc.PlacedFootprint.Footprint.Depth = 1;
        dstLoc.PlacedFootprint.Footprint.RowPitch = mReadbackRowPitch;

        mCmdList->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);

        D3D12_RESOURCE_BARRIER toRt = toCopy;
        toRt.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
        toRt.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        mCmdList->ResourceBarrier(1, &toRt);

        hr = mCmdList->Close();
        if (FAILED(hr))
            return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);

        ID3D12CommandList* lists[] = {mCmdList.Get()};
        mQueue->ExecuteCommandLists(1, lists);
        hr = mQueue->Signal(mFence.Get(), fenceValue);
        if (FAILED(hr))
            return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);

        if (mFence->GetCompletedValue() < fenceValue)
        {
            hr = mFence->SetEventOnCompletion(fenceValue, mFenceEvent);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);
            ::WaitForSingleObject(mFenceEvent, INFINITE);
        }

        if (autoRetireFrameFence)
        {
            hr = assetCache.retire(fenceValue);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);
            hr = resourceArena.retire(fenceValue);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);
        }

        const std::uint32_t width = packet.sceneTarget.extent.width;
        const std::uint32_t height = packet.sceneTarget.extent.height;
        const UINT64 rbTotalBytes = static_cast<UINT64>(mReadbackRowPitch) * height;
        void* mapped = nullptr;
        const D3D12_RANGE readRange{0, static_cast<SIZE_T>(rbTotalBytes)};
        hr = mReadbackBuffer->Map(0, &readRange, &mapped);
        if (FAILED(hr) || !mapped)
            return setCheck(NativeFrontendBackendCheck::ReadbackFailure, FAILED(hr) ? hr : E_FAIL);

        outReceipt.rgba8Readback.resize(static_cast<std::size_t>(width) * height * 4u);
        const auto* srcBytes = static_cast<const std::uint8_t*>(mapped);
        for (std::uint32_t y = 0; y < height; ++y)
        {
            std::memcpy(
                outReceipt.rgba8Readback.data() + static_cast<std::size_t>(y) * width * 4u,
                srcBytes + static_cast<std::size_t>(y) * mReadbackRowPitch,
                static_cast<std::size_t>(width) * 4u);
        }
        const D3D12_RANGE emptyRange{0, 0};
        mReadbackBuffer->Unmap(0, &emptyRange);

        const std::uint8_t bgR = static_cast<std::uint8_t>(
            std::clamp(packet.sceneClearColor[0] * 255.0f + 0.5f, 0.0f, 255.0f));
        const std::uint8_t bgG = static_cast<std::uint8_t>(
            std::clamp(packet.sceneClearColor[1] * 255.0f + 0.5f, 0.0f, 255.0f));
        const std::uint8_t bgB = static_cast<std::uint8_t>(
            std::clamp(packet.sceneClearColor[2] * 255.0f + 0.5f, 0.0f, 255.0f));

        for (std::uint32_t y = 0; y < height; ++y)
        {
            for (std::uint32_t x = 0; x < width; ++x)
            {
                const std::size_t idx = (static_cast<std::size_t>(y) * width + x) * 4u;
                const std::uint8_t r = outReceipt.rgba8Readback[idx + 0];
                const std::uint8_t g = outReceipt.rgba8Readback[idx + 1];
                const std::uint8_t b = outReceipt.rgba8Readback[idx + 2];
                const bool differsFromBg =
                    (std::abs(static_cast<int>(r) - static_cast<int>(bgR)) > 3) ||
                    (std::abs(static_cast<int>(g) - static_cast<int>(bgG)) > 3) ||
                    (std::abs(static_cast<int>(b) - static_cast<int>(bgB)) > 3);
                if (!differsFromBg) continue;

                bool insideUiScissor = false;
                for (const auto& ui : packet.uiDraws)
                {
                    if (ui.renderState.scissorEnable)
                    {
                        const int sx0 = ui.renderState.scissorRect[0];
                        const int sy0 = ui.renderState.scissorRect[1];
                        const int sx1 = ui.renderState.scissorRect[2];
                        const int sy1 = ui.renderState.scissorRect[3];
                        if (static_cast<int>(x) >= sx0 && static_cast<int>(x) < sx1 &&
                            static_cast<int>(y) >= sy0 && static_cast<int>(y) < sy1)
                        {
                            insideUiScissor = true;
                            break;
                        }
                    }
                }
                if (insideUiScissor)
                    ++outReceipt.uiOverlayPixelCount;
                else
                    ++outReceipt.nonBackgroundScenePixelCount;
            }
        }

        const auto psoAfter = psoCache.stats();
        const auto shaderAfter = cachedD3DShaderStats();
        const auto assetAfter = assetCache.queryResidency();
        const auto arenaAfter = resourceArena.stats();

        outReceipt.frameNumber = packet.frame.number;
        outReceipt.fenceValue = fenceValue;
        outReceipt.deviceEpoch = mDeviceEpoch;
        outReceipt.width = width;
        outReceipt.height = height;
        outReceipt.sceneDrawCount = static_cast<std::uint32_t>(resolvedSceneDraws.size());
        outReceipt.uiDrawCount = static_cast<std::uint32_t>(resolvedUiDraws.size());
        outReceipt.uploadedTextureCount = uploadedCount;
        outReceipt.barrierTransitionCount = 2u + uploadedCount;

        outReceipt.psoCacheHitsDelta = psoAfter.graphicsPsoHits - psoBefore.graphicsPsoHits;
        outReceipt.psoCacheMissesDelta = psoAfter.graphicsPsoMisses - psoBefore.graphicsPsoMisses;
        outReceipt.rootSigHitsDelta = psoAfter.rootSigHits - psoBefore.rootSigHits;
        outReceipt.rootSigMissesDelta = psoAfter.rootSigMisses - psoBefore.rootSigMisses;
        outReceipt.shaderHitsDelta = shaderAfter.hits - shaderBefore.hits;
        outReceipt.shaderMissesDelta = shaderAfter.misses - shaderBefore.misses;

        outReceipt.assetTextureHitsDelta = assetAfter.textureHits - assetBefore.textureHits;
        outReceipt.assetTextureMissesDelta = assetAfter.textureMisses - assetBefore.textureMisses;
        outReceipt.assetBufferHitsDelta = assetAfter.bufferHits - assetBefore.bufferHits;
        outReceipt.assetBufferMissesDelta = assetAfter.bufferMisses - assetBefore.bufferMisses;

        outReceipt.arenaCbvReusedSlicesDelta =
            arenaAfter.cbvReusedSlices - arenaBefore.cbvReusedSlices;
        outReceipt.arenaSrvReusedTablesDelta =
            arenaAfter.srvReusedTables - arenaBefore.srvReusedTables;
        outReceipt.arenaUploadReusedSlicesDelta =
            arenaAfter.uploadReusedSlices - arenaBefore.uploadReusedSlices;
        outReceipt.renderTargetReallocationsDelta =
            mRenderTargetAllocations - rtAllocsBefore;

        outReceipt.glUnexpectedViolations = glTracker.unexpectedViolations() +
            threadNativeGlAuditTracker().unexpectedViolations();
        outReceipt.glTotalDependencies = glTracker.totalDependencies() +
            threadNativeGlAuditTracker().totalDependencies();
        if (glScope.validate() != NativeGlIsolationCheck::Ready ||
            outReceipt.glUnexpectedViolations != 0)
            return setCheck(NativeFrontendBackendCheck::GlIsolationViolation, E_FAIL);

        return setCheck(NativeFrontendBackendCheck::Ready, S_OK);
    }

private:
    struct alignas(16) M3SceneDrawConstants
    {
        float modelViewProjection[16]{};
        float modelView[16]{};
        float modelMatrix[16]{};
        float normalRow0[4]{};
        float normalRow1[4]{};
        float normalRow2[4]{};
        float uvRow0[4][4]{}; // per-slot UV transform row 0 for slots 0..3
        float uvRow1[4][4]{}; // per-slot UV transform row 1 for slots 0..3
        float baseColorFactor[4]{};
        float emissiveAndCutoff[4]{};
        float pbrAndMaterialParams[4]{};   // x=metallic, y=roughness, z=progKind, w=lastMip
        float sunDirAndAmbient[4]{};       // xyz=sunDir, w=ambient
        float multiSrvAndSkinParams[4]{};  // x=slotCount, y=normalScale, z=occlusionStrength, w=skinJointCount
        float glareAndPostBumpParams[4]{}; // x=glossiness, y=specularGlareAlpha, z=postBumpEmboss, w=postBumpDepthBias
        float postBumpAndWaterExtra[4]{};  // x=postBumpSlopeScale, y=waterFogKs, z=waterFresnelScale, w=auxShadowProbeActive
        float waterPlane[4]{};
        float waterFogColorAndDensity[4]{}; // rgb=fogColor, w=fogDensity
        float waterOpticsAndCaustics[4]{};  // x=waterEnabled, y=underwaterCamera, z=causticsStrength, w=waveFoamIntensity
        float envAndMirrorParams[4]{};      // x=hdriIntensity, y=mirrorReflectivity, z=clipPlaneActive, w=shadowAndCloudAtten
        float hdriTintAndRotation[4]{};     // rgb=hdriTintLinear, w=hdriRotationRadians
        float cloudShadowParams[4]{};       // x=coverage, y=shadowDarkening, z=windOffsetX, w=windOffsetY
        float clipPlane[4]{};
        float sssAndSsgiParams[4]{};        // x=sssStrength, y=ssgiIntensity, z=volumetricDensity, w=probeEnvBoost
        float sssFalloffAndAniso[4]{};      // rgb=sssFalloffColor, w=volumetricAnisotropyG
        float ssgiBounceTint[4]{};          // rgb=ssgiBounceTint, w=unused
        float volumetricScatterColor[4]{};  // rgb=volumetricScatterColor, w=unused
        float localLightPosAndRadius[4][4]{};
        float localLightColorAndSpot[4][4]{};
        float localLightDirAndInnerCos[4][4]{};
        float defaultProbeLightControls[4]{}; // x=activeCount, y=hdrClampMax, z=classicScale, w=storageRoundingBits
        float skinPaletteRows[330][4]{};      // 110 joints * 3 float4 rows
    };

    struct alignas(16) M3DofPostConstants
    {
        float dofParams0[4]{}; // x=invWidth, y=invHeight, z=maxCoCRadiusPixels, w=focalDistance
        float dofParams1[4]{}; // x=focalLengthMm, y=fStop, z=nearClip, w=farClip
    };

    Com<ID3D12Resource> mPostSourceTex;
    std::uint32_t mPostSourceWidth = 0;
    std::uint32_t mPostSourceHeight = 0;
    NativeMainCameraTemporalHistory mTemporalHistory;

    inline static constexpr const char kM3SceneShaderHlsl[] = R"(
cbuffer M3SceneCb : register(b0)
{
    row_major float4x4 uModelViewProjection;
    row_major float4x4 uModelView;
    row_major float4x4 uModelMatrix;
    float4 uNormalRow0;
    float4 uNormalRow1;
    float4 uNormalRow2;
    float4 uUvRow0[4];
    float4 uUvRow1[4];
    float4 uBaseColorFactor;
    float4 uEmissiveAndCutoff;
    float4 uPbrAndMaterialParams;
    float4 uSunDirAndAmbient;
    float4 uMultiSrvAndSkinParams;
    float4 uGlareAndPostBumpParams;
    float4 uPostBumpAndWaterExtra;
    float4 uWaterPlane;
    float4 uWaterFogColorAndDensity;
    float4 uWaterOpticsAndCaustics;
    float4 uEnvAndMirrorParams;
    float4 uHdriTintAndRotation;
    float4 uCloudShadowParams;
    float4 uClipPlane;
    float4 uSssAndSsgiParams;
    float4 uSssFalloffAndAniso;
    float4 uSsgiBounceTint;
    float4 uVolumetricScatterColor;
    float4 uLocalLightPosAndRadius[4];
    float4 uLocalLightColorAndSpot[4];
    float4 uLocalLightDirAndInnerCos[4];
    float4 uDefaultProbeLightControls;
    float4 uSkinPaletteRows[330];
};

Texture2D<float4> tBaseColor : register(t0);
Texture2D<float4> tNormalMap : register(t1);
Texture2D<float4> tMetallicRoughness : register(t2);
Texture2D<float4> tEmissiveMap : register(t3);
Texture2D<float4> tHdriEnv : register(t4);
Texture2D<float4> tPlanarMirror : register(t5);
Texture2D<float4> tCloudMask : register(t6);
Texture2D<float4> tAuxShadowAndProbe : register(t7);

SamplerState sMat0 : register(s0);
SamplerState sMat1 : register(s1);
SamplerState sMat2 : register(s2);
SamplerState sMat3 : register(s3);

struct VSIn
{
    float3 pos : POSITION;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    float4 weights : BLENDWEIGHT0;
};

struct VSOut
{
    float4 pos : SV_POSITION;
    float3 normalV : NORMAL;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    float3 worldPos : TEXCOORD1;
    float3 viewPos : TEXCOORD2;
};

float2 evalSlotUv(float2 rawUv, uint slotIdx)
{
    float4 r0 = uUvRow0[slotIdx];
    float4 r1 = uUvRow1[slotIdx];
    return float2(
        rawUv.x * r0.x + rawUv.y * r0.y + r0.z + r0.w,
        rawUv.x * r1.x + rawUv.y * r1.y + r1.z + r1.w);
}

void evaluateSkinning(float3 inPos, float3 inNormal, float4 weights, uint jointCount, out float3 outPos, out float3 outNormal)
{
    float4 row0 = float4(0.0, 0.0, 0.0, 0.0);
    float4 row1 = float4(0.0, 0.0, 0.0, 0.0);
    float4 row2 = float4(0.0, 0.0, 0.0, 0.0);
    float totalW = 0.0;

    bool packedJointIndices = (weights.x >= 1.0 || weights.y >= 1.0 || weights.z >= 1.0 || weights.w >= 1.0);
    [unroll]
    for (uint lane = 0u; lane < 4u; ++lane)
    {
        float raw = weights[lane];
        uint jIdx = lane;
        float w = raw;
        if (packedJointIndices)
        {
            jIdx = (uint)clamp(floor(raw), 0.0, (float)(jointCount - 1u));
            w = frac(raw);
            if (w <= 1e-5 && raw >= 1.0 && lane == 0u)
                w = 1.0;
        }
        if (jIdx >= jointCount)
            jIdx = jointCount - 1u;
        if (w > 0.0)
        {
            uint baseRow = jIdx * 3u;
            row0 += uSkinPaletteRows[baseRow + 0u] * w;
            row1 += uSkinPaletteRows[baseRow + 1u] * w;
            row2 += uSkinPaletteRows[baseRow + 2u] * w;
            totalW += w;
        }
    }

    if (totalW > 1e-5)
    {
        float invW = 1.0 / totalW;
        row0 *= invW;
        row1 *= invW;
        row2 *= invW;
        float4 p4 = float4(inPos, 1.0);
        outPos = float3(dot(row0, p4), dot(row1, p4), dot(row2, p4));
        float3 n3 = float3(dot(row0.xyz, inNormal), dot(row1.xyz, inNormal), dot(row2.xyz, inNormal));
        outNormal = n3 / max(length(n3), 1e-4);
    }
    else
    {
        outPos = inPos;
        outNormal = inNormal;
    }
}

VSOut VSMain(VSIn v)
{
    VSOut o;
    float3 localPos = v.pos;
    float3 localNormal = v.normal;
    uint jointCount = (uint)(uMultiSrvAndSkinParams.w + 0.5);
    if (jointCount > 0u)
    {
        evaluateSkinning(v.pos, v.normal, v.weights, min(jointCount, 110u), localPos, localNormal);
    }

    float4 worldP = mul(uModelMatrix, float4(localPos, 1.0));
    float4 viewP  = mul(uModelView, float4(localPos, 1.0));
    float4 clipP  = mul(uModelViewProjection, float4(localPos, 1.0));
    clipP.z += (uGlareAndPostBumpParams.w + uPostBumpAndWaterExtra.x * 0.0005) * clipP.w;

    o.pos = clipP;
    o.worldPos = worldP.xyz;
    o.viewPos = viewP.xyz;

    float3 n;
    n.x = dot(uNormalRow0.xyz, localNormal);
    n.y = dot(uNormalRow1.xyz, localNormal);
    n.z = dot(uNormalRow2.xyz, localNormal);
    o.normalV = n / max(length(n), 1e-4);

    o.uv = v.uv;
    o.color = v.color;
    return o;
}

float4 PSMain(VSOut i) : SV_TARGET0
{
    if (uEnvAndMirrorParams.z > 0.5)
    {
        float planeDist = dot(float4(i.worldPos, 1.0), uClipPlane);
        if (planeDist < 0.0)
            discard;
    }

    float mipLod = uPbrAndMaterialParams.w;
    float2 uv0 = evalSlotUv(i.uv, 0u);
    float2 uv1 = evalSlotUv(i.uv, 1u);
    float2 uv2 = evalSlotUv(i.uv, 2u);
    float2 uv3 = evalSlotUv(i.uv, 3u);

    float4 baseTap = tBaseColor.SampleLevel(sMat0, uv0, mipLod);
    float4 normTap = tNormalMap.SampleLevel(sMat1, uv1, mipLod);
    float4 mrTap   = tMetallicRoughness.SampleLevel(sMat2, uv2, mipLod);
    float4 emiTap  = tEmissiveMap.SampleLevel(sMat3, uv3, mipLod);

    float4 base = baseTap * uBaseColorFactor * i.color;
    if (uEmissiveAndCutoff.w > 0.0 && base.a < uEmissiveAndCutoff.w)
        discard;

    uint progKind = (uint)(uPbrAndMaterialParams.z + 0.5);
    uint slotCount = (uint)(uMultiSrvAndSkinParams.x + 0.5);

    // ShadowCasterDepth pass (15)
    if (progKind == 15u)
    {
        float d = saturate(i.pos.z);
        return float4(d, d * 0.8 + 0.1, d * 0.6 + 0.15, 1.0);
    }

    // PostBump pass (9): scalar emboss in all 4 channels
    if (progKind == 9u)
    {
        float emboss = max(baseTap.a + (1.0 - normTap.a) - 0.5, 0.0) * max(uGlareAndPostBumpParams.z, 0.25);
        return float4(saturate(base.rgb * 0.35 + emboss), saturate(max(emboss, base.a)));
    }

    float3 N = normalize(i.normalV);
    if (slotCount >= 2u)
    {
        float3 nPerturb = (normTap.xyz * 2.0 - 1.0) * uMultiSrvAndSkinParams.y;
        N = normalize(N + float3(nPerturb.x, nPerturb.y, 0.0) * 0.55);
    }

    float3 emissive = uEmissiveAndCutoff.rgb;
    if (slotCount >= 4u)
    {
        emissive = emiTap.rgb * max(uEmissiveAndCutoff.rgb, float3(0.25, 0.25, 0.25));
    }

    // Fullbright pass (7)
    if (progKind == 7u)
    {
        return float4(saturate(base.rgb + emissive), saturate(base.a));
    }

    float3 L = normalize(uSunDirAndAmbient.xyz);
    float ndl = max(abs(dot(N, L)), 0.22);
    float ambient = uSunDirAndAmbient.w;
    float directShadowAtten = uEnvAndMirrorParams.w;

    // Sample CloudShadows mask texture (t6) when enabled
    if (uCloudShadowParams.x > 0.0)
    {
        float2 cloudUv = frac(uv0 + uCloudShadowParams.zw);
        float4 cloudTap = tCloudMask.SampleLevel(sMat0, cloudUv, 0.0);
        float cloudLuma = dot(cloudTap.rgb, float3(0.299, 0.587, 0.114));
        float cloudFactor = 1.0 - (1.0 - saturate(cloudLuma) * 0.75) * uCloudShadowParams.x * uCloudShadowParams.y;
        directShadowAtten *= saturate(cloudFactor);
    }

    float envBoost = uEnvAndMirrorParams.x + uSssAndSsgiParams.w;

    // FullbrightShiny pass (8)
    if (progKind == 8u)
    {
        float3 envDir = reflect(normalize(float3(uv0 - 0.5, -1.0)), N);
        float fresnel = saturate(0.35 + 0.65 * abs(envDir.z));
        float3 envColor = float3(0.45, 0.62, 0.85) * max(envBoost, 0.6) * fresnel;
        float3 shinyLit = lerp(base.rgb, base.rgb * 0.5 + envColor, saturate(uGlareAndPostBumpParams.x)) + emissive;
        float outAlpha = max(base.a, uGlareAndPostBumpParams.y);
        return float4(saturate(shinyLit), saturate(outAlpha));
    }

    // WaterSurface pass (12)
    if (progKind == 12u)
    {
        float waveRipple = (normTap.r - 0.5) * 0.4 + (normTap.g - 0.5) * 0.4;
        float fresnelScale = max(uPostBumpAndWaterExtra.z, 0.25);
        float fresnel = saturate((0.28 + 0.55 * abs(N.z + waveRipple)) * fresnelScale);
        float foam = saturate((baseTap.r + normTap.b) * 0.5) * uWaterOpticsAndCaustics.w;
        float3 waterBase = lerp(uWaterFogColorAndDensity.rgb, base.rgb, 0.55);
        float3 skyRefl = float3(0.32, 0.54, 0.78) * (0.6 + 0.4 * envBoost);
        float3 waterLit = lerp(waterBase, skyRefl, fresnel) + foam;
        if (uWaterOpticsAndCaustics.y > 0.5)
        {
            waterLit = lerp(waterLit, uWaterFogColorAndDensity.rgb * 0.75, 0.45);
        }
        return float4(saturate(waterLit), clamp(base.a, 0.35, 0.85));
    }

    // ParticleLight pass (13)
    if (progKind == 13u)
    {
        float2 centered = uv0 * 2.0 - 1.0;
        float radial = saturate(1.0 - dot(centered, centered) * 0.65);
        float3 partColor = base.rgb * (0.65 + 0.75 * radial) + emissive;
        return float4(saturate(partColor), saturate(base.a * (0.5 + 0.5 * radial)));
    }

    // General PBR / Terrain / Vegetation / Legacy / Bump / CustomGLTF lighting
    float metallic = uPbrAndMaterialParams.x;
    float roughness = uPbrAndMaterialParams.y;
    float occlusion = 1.0;
    if (slotCount >= 3u)
    {
        occlusion = lerp(1.0, mrTap.r, saturate(uMultiSrvAndSkinParams.z));
        roughness = clamp(roughness * mrTap.g, 0.05, 1.0);
        metallic  = saturate(metallic * mrTap.b);
    }

    float3 diffuse = base.rgb * (1.0 - metallic * 0.55);
    float specPower = lerp(16.0, 2.0, roughness);
    float specStrength = (1.0 - roughness * 0.65) * (0.14 + 0.55 * metallic + 0.25 * uGlareAndPostBumpParams.x);
    float specTerm = pow(ndl, specPower) * specStrength;

    float3 lit = diffuse * (ambient * occlusion + (1.0 - ambient) * ndl * directShadowAtten)
               + specTerm * directShadowAtten
               + emissive;

    // HDRI (t4) & published native reflection probe / shadow auxiliary texture (t7) contribution
    if (envBoost > 0.0)
    {
        float2 hdriUv = float2(frac(uv0.x + uHdriTintAndRotation.w * 0.15915494), uv0.y);
        float3 hdriSample = tHdriEnv.SampleLevel(sMat0, hdriUv, 0.0).rgb * uHdriTintAndRotation.rgb;
        float3 probeSample = (uPostBumpAndWaterExtra.w > 0.5)
            ? tAuxShadowAndProbe.SampleLevel(sMat0, uv0, 0.0).rgb
            : float3(0.28, 0.36, 0.48);
        float3 envSample = (uEnvAndMirrorParams.x > 0.0)
            ? lerp(probeSample, hdriSample, 0.65)
            : probeSample;
        float3 envRefl = envSample * envBoost * (1.0 - roughness * 0.5);
        lit += envRefl * (0.25 + 0.55 * metallic);
    }

    // Hero / planar mirror reflection modulation sampling tPlanarMirror (t5)
    if (uEnvAndMirrorParams.y > 0.0)
    {
        float2 mirrorUv = float2(1.0 - uv0.x, uv0.y);
        float3 mirrorTex = tPlanarMirror.SampleLevel(sMat0, mirrorUv, 0.0).rgb;
        float3 mirrorTint = (mirrorTex * 0.65 + float3(0.15, 0.22, 0.30)) * uEnvAndMirrorParams.y;
        lit = lerp(lit, lit * 0.45 + mirrorTint, saturate(uEnvAndMirrorParams.y * 0.6));
    }

    // Subsurface scattering (SSS), SSGI, and Volumetrics
    if (uSssAndSsgiParams.x > 0.0)
    {
        float wrapNdl = saturate((dot(N, L) + 0.55) / 1.55);
        lit += base.rgb * uSssFalloffAndAniso.rgb * wrapNdl * uSssAndSsgiParams.x * 0.5;
    }
    if (uSssAndSsgiParams.y > 0.0)
    {
        lit += base.rgb * uSsgiBounceTint.rgb * occlusion * uSssAndSsgiParams.y * 0.35;
    }
    if (uSssAndSsgiParams.z > 0.0)
    {
        float anisoBoost = 1.0 + 0.35 * uSssFalloffAndAniso.w;
        lit = lerp(lit, lit + uVolumetricScatterColor.rgb * uSssAndSsgiParams.z * anisoBoost * 0.35, saturate(uSssAndSsgiParams.z * 0.5));
    }

    // Local point and spot lights (with directional cone evaluation for spot lights)
    uint localCount = (uint)(uDefaultProbeLightControls.x + 0.5);
    [unroll]
    for (uint li = 0u; li < 4u; ++li)
    {
        if (li < localCount)
        {
            float3 toLight = uLocalLightPosAndRadius[li].xyz - i.viewPos;
            float dist = length(toLight);
            float radius = max(uLocalLightPosAndRadius[li].w, 0.01);
            float atten = saturate(1.0 - dist / radius);
            atten *= atten;
            if (uLocalLightDirAndInnerCos[li].w > -1.5)
            {
                float3 lightToFrag = (dist > 1e-4) ? (-toLight / dist) : float3(0.0, 0.0, 1.0);
                float3 spotDir = normalize(uLocalLightDirAndInnerCos[li].xyz);
                float cosAngle = dot(lightToFrag, spotDir);
                float outerCos = uLocalLightColorAndSpot[li].w;
                float innerCos = max(uLocalLightDirAndInnerCos[li].w, outerCos + 1e-4);
                atten *= saturate((cosAngle - outerCos) / (innerCos - outerCos));
            }
            lit += uLocalLightColorAndSpot[li].rgb * atten * max(uDefaultProbeLightControls.z, 1.0);
        }
    }

    // Water optics: underwater absorption and wave caustics
    if (uWaterOpticsAndCaustics.x > 0.5)
    {
        float signedWaterDist = dot(float4(i.worldPos, 1.0), uWaterPlane);
        if (uWaterOpticsAndCaustics.y > 0.5 || signedWaterDist < 0.0)
        {
            float fogKs = max(uPostBumpAndWaterExtra.y, 0.25);
            float fogFactor = 1.0 - exp(-max(uWaterFogColorAndDensity.w, 0.05) * 3.5 * fogKs);
            lit = lerp(lit, uWaterFogColorAndDensity.rgb, saturate(fogFactor * 0.65));
            if (uWaterOpticsAndCaustics.z > 0.0)
            {
                float causticPattern = 0.5 + 0.5 * sin(uv0.x * 18.84955 + uv0.y * 12.56637);
                lit += float3(0.18, 0.34, 0.42) * causticPattern * uWaterOpticsAndCaustics.z;
            }
        }
    }

    // Preserve HDR clamp and classic storage rounding when default-probe light controls are active
    float hdrClamp = max(uDefaultProbeLightControls.y, 1.0);
    lit = clamp(lit, float3(0.0, 0.0, 0.0), float3(hdrClamp, hdrClamp, hdrClamp));
    if (uDefaultProbeLightControls.w >= 7.5 && uDefaultProbeLightControls.w <= 8.5)
    {
        lit = floor(saturate(lit) * 255.0 + 0.5) / 255.0;
    }

    float outAlpha = base.a;
    if (uGlareAndPostBumpParams.y > 0.0)
    {
        outAlpha = saturate(uGlareAndPostBumpParams.y);
    }
    return float4(saturate(lit), saturate(outAlpha));
}
)";

    inline static constexpr const char kM3DofPostShaderHlsl[] = R"(
cbuffer M3DofCb : register(b0)
{
    float4 uDofParams0; // x=invWidth, y=invHeight, z=maxCoCRadiusPixels, w=focalDistance
    float4 uDofParams1; // x=focalLengthMm, y=fStop, z=nearClip, w=farClip
};

Texture2D<float4> tSceneColor : register(t0);
Texture2D<float>  tSceneDepth : register(t1);
SamplerState sLinearClamp : register(s0);

struct VSOut
{
    float4 pos : SV_POSITION;
    float2 uv : TEXCOORD0;
};

VSOut VSMain(uint vid : SV_VertexID)
{
    VSOut o;
    float2 grid = float2((vid << 1u) & 2u, vid & 2u);
    o.pos = float4(grid * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    o.uv = grid;
    return o;
}

float4 PSMain(VSOut i) : SV_TARGET0
{
    float rawDepth = tSceneDepth.SampleLevel(sLinearClamp, i.uv, 0.0);
    float focalDepth = (uDofParams0.w <= 1.0)
        ? uDofParams0.w
        : saturate(uDofParams0.w / max(uDofParams1.w, 1.0));
    float depthDiff = abs(rawDepth - focalDepth);
    float apertureScale = clamp((uDofParams1.x / max(uDofParams1.y, 0.5)) * 0.08, 0.25, 4.0);
    float cocPixels = clamp(depthDiff * apertureScale * uDofParams0.z * 4.0, 0.0, uDofParams0.z);
    if (cocPixels < 0.05)
    {
        return saturate(tSceneColor.SampleLevel(sLinearClamp, i.uv, 0.0));
    }

    float2 stepUv = uDofParams0.xy * clamp(cocPixels * 0.45, 0.35, 4.0);
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    float wSum = 0.0;
    [unroll]
    for (int dy = -2; dy <= 2; ++dy)
    {
        [unroll]
        for (int dx = -2; dx <= 2; ++dx)
        {
            float w = 1.0 / (1.0 + (float)(dx * dx + dy * dy) * 0.35);
            float2 sampleUv = clamp(i.uv + float2((float)dx, (float)dy) * stepUv, 0.001, 0.999);
            sum += tSceneColor.SampleLevel(sLinearClamp, sampleUv, 0.0) * w;
            wSum += w;
        }
    }
    return saturate(sum / max(wSum, 1e-4));
}
)";

    HRESULT ensurePostSourceTexture(std::uint32_t width, std::uint32_t height)
    {
        if (width == 0 || height == 0) return E_INVALIDARG;
        if (mPostSourceTex && mPostSourceWidth == width && mPostSourceHeight == height)
            return S_OK;
        mPostSourceTex.Reset();

        D3D12_HEAP_PROPERTIES defaultHeap{};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;

        D3D12_RESOURCE_DESC texDesc{};
        texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        texDesc.Width = width;
        texDesc.Height = height;
        texDesc.DepthOrArraySize = 1;
        texDesc.MipLevels = 1;
        texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        texDesc.SampleDesc.Count = 1;
        texDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

        HRESULT hr = mDevice->CreateCommittedResource(
            &defaultHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&mPostSourceTex));
        if (FAILED(hr)) return hr;
        mPostSourceWidth = width;
        mPostSourceHeight = height;
        return S_OK;
    }

    HRESULT getOrBuildM3ScenePipeline(
        const NativeRenderStateContract& renderState,
        NativePipelineCache& psoCache,
        Com<ID3D12RootSignature>& outRootSig,
        Com<ID3D12PipelineState>& outPso)
    {
        Com<ID3DBlob> vs;
        Com<ID3DBlob> ps;
        Com<ID3DBlob> err;
        HRESULT hr = compileCachedD3DShader(
            kM3SceneShaderHlsl, sizeof(kM3SceneShaderHlsl) - 1,
            "M3SceneVS", nullptr, nullptr, "VSMain", "vs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS, 0, &vs, &err);
        if (FAILED(hr)) return hr;
        err.Reset();
        hr = compileCachedD3DShader(
            kM3SceneShaderHlsl, sizeof(kM3SceneShaderHlsl) - 1,
            "M3ScenePS", nullptr, nullptr, "PSMain", "ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS, 0, &ps, &err);
        if (FAILED(hr)) return hr;

        D3D12_DESCRIPTOR_RANGE srvRange{};
        srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        srvRange.NumDescriptors = 8; // t0..t3=material slots, t4=HDRI, t5=Mirror, t6=CloudMask, t7=AuxShadowAndProbe
        srvRange.BaseShaderRegister = 0;

        D3D12_DESCRIPTOR_RANGE sampRange{};
        sampRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
        sampRange.NumDescriptors = 4; // s0..s3 per-slot samplers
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

        Com<ID3DBlob> sigBlob;
        Com<ID3DBlob> errBlob;
        hr = ::D3D12SerializeRootSignature(
            &rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
        if (FAILED(hr)) return hr;

        hr = psoCache.getOrCreateRootSignature(
            mDevice.Get(), 0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), &outRootSig);
        if (FAILED(hr)) return hr;

        static const D3D12_INPUT_ELEMENT_DESC kLayout[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,
                static_cast<UINT>(offsetof(GrassVertex, position)),
                D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,
                static_cast<UINT>(offsetof(GrassVertex, normal)),
                D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0,
                static_cast<UINT>(offsetof(GrassVertex, uv)),
                D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0,
                static_cast<UINT>(offsetof(GrassVertex, color)),
                D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"BLENDWEIGHT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0,
                static_cast<UINT>(offsetof(GrassVertex, weights)),
                D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        };

        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
        psoDesc.pRootSignature = outRootSig.Get();
        psoDesc.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
        psoDesc.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
        psoDesc.InputLayout = {kLayout, static_cast<UINT>(std::size(kLayout))};
        psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        psoDesc.SampleMask = UINT_MAX;
        psoDesc.NumRenderTargets = 1;
        psoDesc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        psoDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        psoDesc.SampleDesc.Count = 1;

        psoDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        switch (renderState.cullMode)
        {
        case NativeCullMode::None:
            psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            break;
        case NativeCullMode::Back:
            psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
            break;
        case NativeCullMode::Front:
            psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_FRONT;
            break;
        }
        psoDesc.RasterizerState.DepthClipEnable = TRUE;

        applyBlendMode(
            renderState.blendMode,
            renderState.colorWriteMask,
            psoDesc.BlendState.RenderTarget[0]);

        psoDesc.DepthStencilState.DepthEnable = renderState.depthEnable ? TRUE : FALSE;
        psoDesc.DepthStencilState.DepthWriteMask = renderState.depthWrite
            ? D3D12_DEPTH_WRITE_MASK_ALL
            : D3D12_DEPTH_WRITE_MASK_ZERO;
        psoDesc.DepthStencilState.DepthFunc = toD3D12DepthFunc(renderState.depthFunc);

        return psoCache.getOrCreateGraphicsPso(mDevice.Get(), psoDesc, &outPso);
    }

    HRESULT getOrBuildM3DofPipeline(
        NativePipelineCache& psoCache,
        Com<ID3D12RootSignature>& outRootSig,
        Com<ID3D12PipelineState>& outPso)
    {
        Com<ID3DBlob> vs;
        Com<ID3DBlob> ps;
        Com<ID3DBlob> err;
        HRESULT hr = compileCachedD3DShader(
            kM3DofPostShaderHlsl, sizeof(kM3DofPostShaderHlsl) - 1,
            "M3DofVS", nullptr, nullptr, "VSMain", "vs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS, 0, &vs, &err);
        if (FAILED(hr)) return hr;
        err.Reset();
        hr = compileCachedD3DShader(
            kM3DofPostShaderHlsl, sizeof(kM3DofPostShaderHlsl) - 1,
            "M3DofPS", nullptr, nullptr, "PSMain", "ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS, 0, &ps, &err);
        if (FAILED(hr)) return hr;

        D3D12_DESCRIPTOR_RANGE srvRange{};
        srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        srvRange.NumDescriptors = 2; // t0=SceneColor, t1=SceneDepth
        srvRange.BaseShaderRegister = 0;

        D3D12_DESCRIPTOR_RANGE sampRange{};
        sampRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
        sampRange.NumDescriptors = 1;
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

        Com<ID3DBlob> sigBlob;
        Com<ID3DBlob> errBlob;
        hr = ::D3D12SerializeRootSignature(
            &rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
        if (FAILED(hr)) return hr;

        hr = psoCache.getOrCreateRootSignature(
            mDevice.Get(), 0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), &outRootSig);
        if (FAILED(hr)) return hr;

        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
        psoDesc.pRootSignature = outRootSig.Get();
        psoDesc.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
        psoDesc.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
        psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        psoDesc.SampleMask = UINT_MAX;
        psoDesc.NumRenderTargets = 1;
        psoDesc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        psoDesc.DSVFormat = DXGI_FORMAT_UNKNOWN;
        psoDesc.SampleDesc.Count = 1;
        psoDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        psoDesc.RasterizerState.DepthClipEnable = TRUE;
        psoDesc.BlendState.RenderTarget[0].BlendEnable = FALSE;
        psoDesc.BlendState.RenderTarget[0].RenderTargetWriteMask = 0x0Fu;
        psoDesc.DepthStencilState.DepthEnable = FALSE;
        psoDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;

        return psoCache.getOrCreateGraphicsPso(mDevice.Get(), psoDesc, &outPso);
    }

    void stepTemporalHistoryForSceneProfilePass(const NativeSceneProfilePacket& profilePacket)
    {
        const auto& packet = profilePacket.basePacket;
        const auto cameraProfile = classifyCameraSourceProfile(profilePacket.profileKind);
        const Config cfg{
            packet.sceneTarget.extent,
            packet.sceneTarget.extent};
        NativeTemporalCanonicalContract contract{};
        (void)mTemporalHistory.beginCameraPass(
            cameraProfile,
            packet.frame.number,
            cfg,
            NativeUpscaleMode::DlssSuperResolution,
            DlssQuality::Quality,
            packet.camera.view,
            packet.camera.projection,
            packet.camera.origin,
            packet.camera.forward,
            1.0f,
            0.2f,
            1.0f / 60.0f,
            packet.frame.reset,
            contract);
        if (doesCameraProfileOwnTemporalHistory(cameraProfile))
        {
            std::vector<NativeTemporalMotionDrawCommand> translatedDraws;
            (void)translateSceneProfilePacketToTemporalMotionDraws(
                profilePacket, translatedDraws);
            for (const auto& d : translatedDraws)
            {
                (void)mTemporalHistory.updateEntityMotion(
                    cameraProfile,
                    d.entityId,
                    d.worldMatrix,
                    d.isSkinnedRigged,
                    d.skinPaletteFloats.data(),
                    d.hasVertexDeformation,
                    d.deformParams,
                    d.impostorTransform,
                    d.velocityPolicy);
            }
        }
    }

public:
    struct ExternalSceneProfileTargetView
    {
        ID3D12Resource* colorTarget = nullptr;
        ID3D12Resource* depthTarget = nullptr;
        ID3D12Resource* postSourceTex = nullptr;
        D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle{};
        D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle{};
        std::uint32_t width = 0;
        std::uint32_t height = 0;
    };

    struct RecordedSceneProfilePassHandles
    {
        std::vector<Id> referencedTextureIds;
        std::vector<Id> referencedBufferIds;
        std::vector<std::uint64_t> arenaLeaseIds;
        std::uint64_t uploadedTexturesCount = 0;
        std::uint64_t uploadedBuffersCount = 0;
        std::uint64_t uploadedBytesCount = 0;

        static void appendUniqueId(std::vector<Id>& vec, Id id)
        {
            if (id == 0) return;
            for (Id existing : vec)
            {
                if (existing == id) return;
            }
            vec.push_back(id);
        }

        static void appendUniqueLease(std::vector<std::uint64_t>& vec, std::uint64_t leaseId)
        {
            if (leaseId == 0) return;
            for (std::uint64_t existing : vec)
            {
                if (existing == leaseId) return;
            }
            vec.push_back(leaseId);
        }
    };

    // Explicitly prepared DEFAULT/COPY geometry for one recording. The views are
    // borrows only: the preparer acquires typed leases BEFORE recording, keeps
    // them across the actual Execute and seals or cancels them itself. When a
    // set is supplied, no draw falls back to the UPLOAD asset-cache geometry.
    struct PreparedSceneGeometry
    {
        Id bufferId = 0;
        std::uint64_t revision = 0;
        D3D12_VERTEX_BUFFER_VIEW vertexView{};
        D3D12_INDEX_BUFFER_VIEW indexView{};
        std::uint32_t vertexCount = 0;
        std::uint32_t indexCount = 0;
    };

    struct PreparedSceneGeometrySet
    {
        std::vector<PreparedSceneGeometry> entries;

        const PreparedSceneGeometry* find(Id bufferId, std::uint64_t revision) const noexcept
        {
            for (const auto& entry : entries)
            {
                if (entry.bufferId == bufferId && entry.revision == revision) return &entry;
            }
            return nullptr;
        }
    };

    HRESULT recordSceneProfileToCommandList(
        ID3D12GraphicsCommandList* cmdList,
        const ExternalSceneProfileTargetView& targetView,
        std::uint64_t fenceValue,
        const NativeSceneProfilePacket& profilePacket,
        const std::vector<SkyTextureSnapshot>& sourceTextures,
        const std::vector<NativeVertexBufferContract>& sourceBuffers,
        NativeAssetCache& assetCache,
        NativeResourceArena& resourceArena,
        NativePipelineCache& psoCache,
        NativeGlAuditTracker& glTracker,
        NativeSceneProfileReceipt& outReceipt,
        RecordedSceneProfilePassHandles* outHandles = nullptr,
        NativeFrontendBackendCheck* outCheck = nullptr,
        const PreparedSceneGeometrySet* preparedGeometry = nullptr)
    {
        outReceipt = {};
        const auto setCheck = [&](NativeFrontendBackendCheck c, HRESULT hr) {
            if (outCheck) *outCheck = c;
            return hr;
        };

        if (!mDevice || !cmdList || !targetView.colorTarget || !targetView.depthTarget)
            return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, E_UNEXPECTED);
        if (validateDirectGlCallInventory() != NativeGlIsolationCheck::Ready)
            return setCheck(NativeFrontendBackendCheck::DirectGlInventoryViolation, E_FAIL);

        outReceipt.admission = evaluateSceneProfileAdmission(profilePacket);
        if (!outReceipt.admission.admitted())
            return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);

        const auto& packet = profilePacket.basePacket;
        if (targetView.width != packet.sceneTarget.extent.width ||
            targetView.height != packet.sceneTarget.extent.height)
        {
            return setCheck(NativeFrontendBackendCheck::RenderTargetFailure, E_INVALIDARG);
        }
        if (profilePacket.depthOfField.enabled && !targetView.postSourceTex)
        {
            return setCheck(NativeFrontendBackendCheck::RenderTargetFailure, E_INVALIDARG);
        }

        if (glTracker.unexpectedViolations() != 0 || glTracker.active() ||
            threadNativeGlAuditTracker().unexpectedViolations() != 0)
        {
            outReceipt.frameReceipt.glUnexpectedViolations = glTracker.unexpectedViolations() +
                threadNativeGlAuditTracker().unexpectedViolations();
            outReceipt.frameReceipt.glTotalDependencies = glTracker.totalDependencies() +
                threadNativeGlAuditTracker().totalDependencies();
            return setCheck(NativeFrontendBackendCheck::GlIsolationViolation, E_FAIL);
        }

        NativeGlIsolationScope glScope(glTracker, packet.frame.number, packet.epoch, true, 0);
        if (!glScope.opened() || glScope.validate() != NativeGlIsolationCheck::Ready)
        {
            outReceipt.frameReceipt.glUnexpectedViolations = glTracker.unexpectedViolations();
            outReceipt.frameReceipt.glTotalDependencies = glTracker.totalDependencies();
            return setCheck(NativeFrontendBackendCheck::GlIsolationViolation, E_FAIL);
        }

        if (packet.epoch != mDeviceEpoch ||
            assetCache.deviceEpoch() != mDeviceEpoch ||
            resourceArena.deviceEpoch() != mDeviceEpoch ||
            psoCache.deviceEpoch() != mDeviceEpoch)
        {
            return setCheck(NativeFrontendBackendCheck::DeviceEpochMismatch, DXGI_ERROR_DEVICE_REMOVED);
        }

        const auto psoBefore = psoCache.stats();
        const auto shaderBefore = cachedD3DShaderStats();
        const auto assetBefore = assetCache.queryResidency();
        const auto arenaBefore = resourceArena.stats();

        NativeCachedTextureLease fallbackLease{};
        NativeAssetCacheCheck cacheCheck = NativeAssetCacheCheck::Ready;
        HRESULT hr = assetCache.acquireTexture(
            mFallbackWhiteTextureSnapshot, fenceValue, fallbackLease, &cacheCheck);
        if (FAILED(hr))
            return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);
        if (outHandles)
            RecordedSceneProfilePassHandles::appendUniqueId(
                outHandles->referencedTextureIds, mFallbackWhiteAssetId);

        const auto findSourceTex = [&](Id assetId, std::uint64_t revision) -> const SkyTextureSnapshot* {
            for (const auto& t : sourceTextures)
            {
                if (t.resource == assetId && t.revision == revision) return &t;
            }
            return nullptr;
        };
        const auto findSourceBuf = [&](Id bufferId) -> const NativeVertexBufferContract* {
            for (const auto& b : sourceBuffers)
            {
                if (b.bufferId == bufferId) return &b;
            }
            return nullptr;
        };

        const auto acquireOrResidentTex = [&](
            Id assetId,
            std::uint64_t rev,
            const SkyTextureRole* overrideRole,
            const NativeSamplerStateContract* overrideSampler,
            NativeCachedTextureLease& outLease,
            bool& outFound) -> HRESULT
        {
            outFound = false;
            const SkyTextureSnapshot* snap = findSourceTex(assetId, rev);
            if (snap && !snap->mips.empty())
            {
                outFound = true;
                const bool sameRole = !overrideRole || (*overrideRole == snap->role);
                const bool sameSampler = !overrideSampler ||
                    (overrideSampler->format == snap->format &&
                     overrideSampler->wrapU == snap->u &&
                     overrideSampler->wrapV == snap->v &&
                     overrideSampler->filter == snap->filter &&
                     (!overrideSampler->lastMip.has_value() || overrideSampler->lastMip == snap->lastMip));
                if (sameRole && sameSampler)
                {
                    HRESULT h = assetCache.acquireTexture(*snap, fenceValue, outLease, &cacheCheck);
                    if (SUCCEEDED(h) && outHandles)
                        RecordedSceneProfilePassHandles::appendUniqueId(
                            outHandles->referencedTextureIds, assetId);
                    return h;
                }
                SkyTextureSnapshot typedSnap = *snap;
                if (overrideRole) typedSnap.role = *overrideRole;
                if (overrideSampler)
                {
                    typedSnap.format = overrideSampler->format;
                    typedSnap.u = overrideSampler->wrapU;
                    typedSnap.v = overrideSampler->wrapV;
                    typedSnap.filter = overrideSampler->filter;
                    if (overrideSampler->lastMip.has_value())
                        typedSnap.lastMip = overrideSampler->lastMip;
                }
                HRESULT h = assetCache.acquireTexture(typedSnap, fenceValue, outLease, &cacheCheck);
                if (SUCCEEDED(h) && outHandles)
                    RecordedSceneProfilePassHandles::appendUniqueId(
                        outHandles->referencedTextureIds, assetId);
                return h;
            }
            if (assetCache.hasResidentTexture(assetId, rev))
            {
                outFound = true;
                HRESULT h = assetCache.acquireResidentTexture(
                    assetId,
                    rev,
                    fenceValue,
                    outLease,
                    overrideSampler,
                    overrideRole ? *overrideRole : SkyTextureRole::Environment,
                    &cacheCheck);
                if (SUCCEEDED(h) && outHandles)
                    RecordedSceneProfilePassHandles::appendUniqueId(
                        outHandles->referencedTextureIds, assetId);
                return h;
            }
            return E_INVALIDARG;
        };

        NativeCachedTextureLease hdriLease = fallbackLease;
        NativeCachedTextureLease mirLease = fallbackLease;
        NativeCachedTextureLease cloudLease = fallbackLease;
        NativeCachedTextureLease auxEnvOrShadowLease = fallbackLease;

        if (profilePacket.hdriEnvironment.enabled)
        {
            bool found = false;
            hr = acquireOrResidentTex(
                profilePacket.hdriEnvironment.hdriAssetId,
                profilePacket.hdriEnvironment.hdriRevision,
                nullptr, nullptr, hdriLease, found);
            if (!found)
            {
                outReceipt.admission.check = NativeSceneProfileAdmissionCheck::MissingHdriEnvironmentContract;
                outReceipt.admission.missingOrForbiddenFeatureMask =
                    nativeM3FeatureBit(NativeM3Feature::HdriEnvironmentSky);
                return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);
            }
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);
        }

        if (profilePacket.planarMirror.enabled &&
            profilePacket.profileKind == NativeCameraProfileKind::MainScene)
        {
            bool found = false;
            hr = acquireOrResidentTex(
                profilePacket.planarMirror.mirrorTextureAssetId,
                profilePacket.planarMirror.mirrorTextureRevision,
                nullptr, nullptr, mirLease, found);
            if (!found)
            {
                outReceipt.admission.check = NativeSceneProfileAdmissionCheck::InvalidMirrorClipPlaneOrCamera;
                outReceipt.admission.missingOrForbiddenFeatureMask =
                    nativeM3FeatureBit(NativeM3Feature::HeroPlanarMirror);
                return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);
            }
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);
        }

        if (profilePacket.cloudShadows.enabled)
        {
            bool found = false;
            hr = acquireOrResidentTex(
                profilePacket.cloudShadows.cloudMaskAssetId,
                profilePacket.cloudShadows.cloudMaskRevision,
                nullptr, nullptr, cloudLease, found);
            if (!found)
            {
                outReceipt.admission.check = NativeSceneProfileAdmissionCheck::InvalidCloudShadowContract;
                outReceipt.admission.missingOrForbiddenFeatureMask =
                    nativeM3FeatureBit(NativeM3Feature::CloudShadows);
                return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);
            }
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);
        }

        const std::pair<Id, std::uint64_t> auxBindings[5] = {
            {profilePacket.directionalShadowAssetId, profilePacket.directionalShadowRevision},
            {profilePacket.projectorShadowAssetId, profilePacket.projectorShadowRevision},
            {profilePacket.defaultProbeAssetId, profilePacket.defaultProbeRevision},
            {profilePacket.localProbeAssetId, profilePacket.localProbeRevision},
            {profilePacket.impostorAtlasAssetId, profilePacket.impostorAtlasRevision}};
        for (const auto& [auxId, auxRev] : auxBindings)
        {
            if (auxId != 0)
            {
                bool found = false;
                hr = acquireOrResidentTex(
                    auxId, auxRev, nullptr, nullptr, auxEnvOrShadowLease, found);
                if (!found)
                    return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);
                if (FAILED(hr))
                    return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);
            }
        }

        struct ResolvedM3SceneDraw
        {
            const NativeSceneDrawCommand* cmd = nullptr;
            NativeCachedBufferLease bufLease{};
            std::array<NativeCachedTextureLease, 4> slotLeases{};
            NativeCbvAllocation cbvAlloc{};
            NativeDescriptorTableAllocation srvTable{};
            NativeDescriptorTableAllocation sampTable{};
            Com<ID3D12RootSignature> rootSig;
            Com<ID3D12PipelineState> pso;
        };

        std::vector<ResolvedM3SceneDraw> resolvedSceneDraws;
        resolvedSceneDraws.reserve(packet.sceneDraws.size());

        std::vector<NativeLocalLightContract> activeLights;
        if (profilePacket.defaultProbeLights.enabled)
        {
            for (const auto& pl : profilePacket.defaultProbeLights.pointLights)
                activeLights.push_back(pl);
            for (const auto& sl : profilePacket.defaultProbeLights.spotLights)
                activeLights.push_back(sl);
            outReceipt.defaultProbeAdditiveLightsExecuted = !activeLights.empty();
        }
        for (const auto& ml : profilePacket.mainLocalLights)
            activeLights.push_back(ml);

        const float combinedShadowAtten = std::clamp(
            profilePacket.shadowAttenuationFactor, 0.0f, 1.0f);

        for (const auto& draw : packet.sceneDraws)
        {
            ResolvedM3SceneDraw r{};
            r.cmd = &draw;

            if (preparedGeometry)
            {
                // DEFAULT/COPY profile: exact externally leased revision only.
                const PreparedSceneGeometry* prepared =
                    preparedGeometry->find(draw.vertexBufferId, draw.vertexBufferRevision);
                if (!prepared ||
                    prepared->vertexView.StrideInBytes != sizeof(GrassVertex) ||
                    prepared->indexView.Format != DXGI_FORMAT_R32_UINT ||
                    !nativeDrawIndexRangeFits(draw.firstIndex, draw.indexCount, prepared->indexCount))
                    return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);
                r.bufLease.bufferId = prepared->bufferId;
                r.bufLease.revision = prepared->revision;
                r.bufLease.vertexView = prepared->vertexView;
                r.bufLease.indexView = prepared->indexView;
                r.bufLease.vertexCount = prepared->vertexCount;
                r.bufLease.indexCount = prepared->indexCount;
            }
            else
            {
                const NativeVertexBufferContract* srcBuf = findSourceBuf(draw.vertexBufferId);
                if (!srcBuf || srcBuf->revision != draw.vertexBufferRevision ||
                    !nativeDrawIndexRangeFits(draw.firstIndex, draw.indexCount, srcBuf->indices.size()))
                    return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);

                hr = assetCache.acquireVertexBuffer(*srcBuf, fenceValue, r.bufLease, &cacheCheck);
                if (FAILED(hr))
                    return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);
                if (outHandles)
                    RecordedSceneProfilePassHandles::appendUniqueId(
                        outHandles->referencedBufferIds, draw.vertexBufferId);
            }

            r.slotLeases = {fallbackLease, fallbackLease, fallbackLease, fallbackLease};
            for (unsigned s = 0; s < draw.material.slotCount; ++s)
            {
                const auto& slot = draw.material.slots[s];
                bool found = false;
                NativeCachedTextureLease lease{};
                hr = acquireOrResidentTex(
                    slot.assetId, slot.contentRevision,
                    &slot.role, &slot.sampler, lease, found);
                if (!found)
                    return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);
                if (FAILED(hr))
                    return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);
                r.slotLeases[s] = lease;
            }

            GrassDrawMatrices derivedMatrices{};
            if (!packet.camera.deriveDrawMatrices(draw.modelMatrix, derivedMatrices))
                return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);

            M3SceneDrawConstants cb{};
            std::memcpy(
                cb.modelViewProjection,
                derivedMatrices.modelViewProjection.data(),
                sizeof(cb.modelViewProjection));
            std::memcpy(
                cb.modelView,
                derivedMatrices.modelView.data(),
                sizeof(cb.modelView));
            std::memcpy(
                cb.modelMatrix,
                draw.modelMatrix.data(),
                sizeof(cb.modelMatrix));
            std::memcpy(cb.normalRow0, &derivedMatrices.normalTransform[0], 4 * sizeof(float));
            std::memcpy(cb.normalRow1, &derivedMatrices.normalTransform[4], 4 * sizeof(float));
            std::memcpy(cb.normalRow2, &derivedMatrices.normalTransform[8], 4 * sizeof(float));
            for (unsigned s = 0; s < 4u; ++s)
            {
                std::memcpy(cb.uvRow0[s], draw.material.slots[s].uvRow0.data(), 4 * sizeof(float));
                std::memcpy(cb.uvRow1[s], draw.material.slots[s].uvRow1.data(), 4 * sizeof(float));
            }
            std::memcpy(
                cb.baseColorFactor,
                draw.material.baseColorFactor.data(),
                sizeof(cb.baseColorFactor));
            cb.emissiveAndCutoff[0] = draw.material.emissiveFactor[0];
            cb.emissiveAndCutoff[1] = draw.material.emissiveFactor[1];
            cb.emissiveAndCutoff[2] = draw.material.emissiveFactor[2];
            const bool isAlphaMask =
                draw.material.family == NativeMaterialFamily::SimpleAlphaMask ||
                draw.material.family == NativeMaterialFamily::GrassMask ||
                draw.material.family == NativeMaterialFamily::TreeVegetation ||
                draw.material.family == NativeMaterialFamily::PbrAlphaMask;
            cb.emissiveAndCutoff[3] = isAlphaMask ? draw.material.alphaCutoff : 0.0f;

            cb.pbrAndMaterialParams[0] = draw.material.metallicFactor;
            cb.pbrAndMaterialParams[1] = draw.material.roughnessFactor;
            cb.pbrAndMaterialParams[2] = static_cast<float>(static_cast<unsigned>(draw.shader.program));
            cb.pbrAndMaterialParams[3] = draw.material.slots[0].sampler.lastMip
                ? static_cast<float>(*draw.material.slots[0].sampler.lastMip)
                : 0.0f;

            cb.sunDirAndAmbient[0] = 0.35f;
            cb.sunDirAndAmbient[1] = 0.80f;
            cb.sunDirAndAmbient[2] = 0.48f;
            cb.sunDirAndAmbient[3] = 0.32f;

            const unsigned jointCount = static_cast<unsigned>(
                std::min<std::size_t>(draw.skinJoints.size(), kMaxNativeSkinJoints));
            cb.multiSrvAndSkinParams[0] = static_cast<float>(draw.material.slotCount);
            cb.multiSrvAndSkinParams[1] = draw.material.normalScale;
            cb.multiSrvAndSkinParams[2] = draw.material.occlusionStrength;
            cb.multiSrvAndSkinParams[3] = static_cast<float>(jointCount);

            cb.glareAndPostBumpParams[0] = draw.material.glossinessFactor;
            cb.glareAndPostBumpParams[1] = draw.material.specularGlareAlpha;
            cb.glareAndPostBumpParams[2] = draw.material.postBumpParams[3] > 0.f
                ? draw.material.postBumpParams[3]
                : 1.0f;
            cb.glareAndPostBumpParams[3] = draw.material.postBumpParams[2] > 0.5f
                ? draw.material.postBumpParams[1]
                : 0.0f;

            cb.postBumpAndWaterExtra[0] = draw.material.postBumpParams[0];
            cb.postBumpAndWaterExtra[1] = profilePacket.waterOptics.waterFogKs;
            cb.postBumpAndWaterExtra[2] = profilePacket.waterOptics.enabled
                ? std::clamp(profilePacket.waterOptics.fresnelScale, 0.0f, 1.0f)
                : 0.5f;
            cb.postBumpAndWaterExtra[3] = (profilePacket.defaultProbeAssetId != 0 ||
                                           profilePacket.localProbeAssetId != 0 ||
                                           profilePacket.directionalShadowAssetId != 0 ||
                                           profilePacket.projectorShadowAssetId != 0)
                ? 1.0f
                : 0.0f;

            std::memcpy(cb.waterPlane, profilePacket.waterOptics.waterPlane.data(), sizeof(cb.waterPlane));
            cb.waterFogColorAndDensity[0] = profilePacket.waterOptics.waterFogColor[0];
            cb.waterFogColorAndDensity[1] = profilePacket.waterOptics.waterFogColor[1];
            cb.waterFogColorAndDensity[2] = profilePacket.waterOptics.waterFogColor[2];
            cb.waterFogColorAndDensity[3] = profilePacket.waterOptics.waterFogDensity;

            cb.waterOpticsAndCaustics[0] = profilePacket.waterOptics.enabled ? 1.0f : 0.0f;
            cb.waterOpticsAndCaustics[1] = profilePacket.waterOptics.underwaterCamera ? 1.0f : 0.0f;
            cb.waterOpticsAndCaustics[2] = (profilePacket.waterOptics.enabled && profilePacket.waterOptics.causticsEnabled)
                ? profilePacket.waterOptics.causticsIntensity
                : 0.0f;
            cb.waterOpticsAndCaustics[3] = profilePacket.waterOptics.waveFoamIntensity;

            cb.envAndMirrorParams[0] = profilePacket.hdriEnvironment.enabled
                ? profilePacket.hdriEnvironment.intensity
                : draw.material.environmentIntensity;
            cb.envAndMirrorParams[1] = (profilePacket.planarMirror.enabled &&
                                        profilePacket.profileKind == NativeCameraProfileKind::MainScene)
                ? profilePacket.planarMirror.reflectivity
                : 0.0f;
            cb.envAndMirrorParams[2] = (profilePacket.planarMirror.enabled &&
                                        profilePacket.profileKind == NativeCameraProfileKind::PlanarHeroMirror)
                ? 1.0f
                : 0.0f;
            cb.envAndMirrorParams[3] = combinedShadowAtten;
            std::memcpy(cb.clipPlane, profilePacket.planarMirror.clipPlane.data(), sizeof(cb.clipPlane));

            cb.hdriTintAndRotation[0] = profilePacket.hdriEnvironment.enabled
                ? profilePacket.hdriEnvironment.tintLinear[0]
                : 1.0f;
            cb.hdriTintAndRotation[1] = profilePacket.hdriEnvironment.enabled
                ? profilePacket.hdriEnvironment.tintLinear[1]
                : 1.0f;
            cb.hdriTintAndRotation[2] = profilePacket.hdriEnvironment.enabled
                ? profilePacket.hdriEnvironment.tintLinear[2]
                : 1.0f;
            cb.hdriTintAndRotation[3] = profilePacket.hdriEnvironment.enabled
                ? profilePacket.hdriEnvironment.rotationRadians
                : 0.0f;

            cb.cloudShadowParams[0] = profilePacket.cloudShadows.enabled
                ? profilePacket.cloudShadows.coverage
                : 0.0f;
            cb.cloudShadowParams[1] = profilePacket.cloudShadows.enabled
                ? profilePacket.cloudShadows.shadowDarkening
                : 0.0f;
            cb.cloudShadowParams[2] = profilePacket.cloudShadows.enabled
                ? profilePacket.cloudShadows.windOffset[0]
                : 0.0f;
            cb.cloudShadowParams[3] = profilePacket.cloudShadows.enabled
                ? profilePacket.cloudShadows.windOffset[1]
                : 0.0f;

            cb.sssAndSsgiParams[0] = std::max(
                draw.material.sssStrength,
                profilePacket.sss.enabled ? profilePacket.sss.diffusionWidth : 0.0f);
            cb.sssAndSsgiParams[1] = profilePacket.ssgi.enabled ? profilePacket.ssgi.intensity : 0.0f;
            cb.sssAndSsgiParams[2] = profilePacket.volumetrics.enabled ? profilePacket.volumetrics.density : 0.0f;
            cb.sssAndSsgiParams[3] = profilePacket.probeEnvironmentBoost;

            cb.sssFalloffAndAniso[0] = profilePacket.sss.enabled ? profilePacket.sss.falloffColor[0] : 1.0f;
            cb.sssFalloffAndAniso[1] = profilePacket.sss.enabled ? profilePacket.sss.falloffColor[1] : 0.35f;
            cb.sssFalloffAndAniso[2] = profilePacket.sss.enabled ? profilePacket.sss.falloffColor[2] : 0.20f;
            cb.sssFalloffAndAniso[3] = profilePacket.volumetrics.enabled ? profilePacket.volumetrics.anisotropyG : 0.0f;

            cb.ssgiBounceTint[0] = profilePacket.ssgi.enabled ? profilePacket.ssgi.bounceTint[0] : 0.90f;
            cb.ssgiBounceTint[1] = profilePacket.ssgi.enabled ? profilePacket.ssgi.bounceTint[1] : 0.92f;
            cb.ssgiBounceTint[2] = profilePacket.ssgi.enabled ? profilePacket.ssgi.bounceTint[2] : 1.00f;
            cb.ssgiBounceTint[3] = profilePacket.ssgi.enabled ? profilePacket.ssgi.radius : 1.0f;

            cb.volumetricScatterColor[0] = profilePacket.volumetrics.enabled ? profilePacket.volumetrics.scatterColor[0] : 0.55f;
            cb.volumetricScatterColor[1] = profilePacket.volumetrics.enabled ? profilePacket.volumetrics.scatterColor[1] : 0.68f;
            cb.volumetricScatterColor[2] = profilePacket.volumetrics.enabled ? profilePacket.volumetrics.scatterColor[2] : 0.90f;
            cb.volumetricScatterColor[3] = 1.0f;

            const unsigned lightCount = static_cast<unsigned>(
                std::min<std::size_t>(activeLights.size(), 4u));
            for (unsigned li = 0; li < lightCount; ++li)
            {
                const auto& l = activeLights[li];
                cb.localLightPosAndRadius[li][0] = l.positionView[0];
                cb.localLightPosAndRadius[li][1] = l.positionView[1];
                cb.localLightPosAndRadius[li][2] = l.positionView[2];
                cb.localLightPosAndRadius[li][3] = l.radius;
                cb.localLightColorAndSpot[li][0] = l.colorLinear[0] * l.classicScale;
                cb.localLightColorAndSpot[li][1] = l.colorLinear[1] * l.classicScale;
                cb.localLightColorAndSpot[li][2] = l.colorLinear[2] * l.classicScale;
                cb.localLightColorAndSpot[li][3] = l.isSpot ? l.spotCosOuter : 0.0f;
                cb.localLightDirAndInnerCos[li][0] = l.directionView[0];
                cb.localLightDirAndInnerCos[li][1] = l.directionView[1];
                cb.localLightDirAndInnerCos[li][2] = l.directionView[2];
                cb.localLightDirAndInnerCos[li][3] = l.isSpot ? l.spotCosInner : -1.0f;
            }
            cb.defaultProbeLightControls[0] = static_cast<float>(lightCount);
            cb.defaultProbeLightControls[1] = profilePacket.defaultProbeLights.enabled
                ? profilePacket.defaultProbeLights.hdrClampMax
                : 10.0f;
            cb.defaultProbeLightControls[2] = profilePacket.defaultProbeLights.enabled
                ? profilePacket.defaultProbeLights.classicAttenuationScale
                : 1.0f;
            cb.defaultProbeLightControls[3] = profilePacket.defaultProbeLights.enabled
                ? static_cast<float>(profilePacket.defaultProbeLights.storageRoundingBits)
                : 16.0f;

            for (unsigned j = 0; j < jointCount; ++j)
            {
                const auto& joint = draw.skinJoints[j];
                std::memcpy(cb.skinPaletteRows[j * 3u + 0u], &joint[0], 4 * sizeof(float));
                std::memcpy(cb.skinPaletteRows[j * 3u + 1u], &joint[4], 4 * sizeof(float));
                std::memcpy(cb.skinPaletteRows[j * 3u + 2u], &joint[8], 4 * sizeof(float));
            }

            NativeArenaCheck arenaCheck = NativeArenaCheck::Ready;
            hr = resourceArena.allocateCbv(&cb, sizeof(cb), fenceValue, r.cbvAlloc, &arenaCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);
            if (outHandles)
                RecordedSceneProfilePassHandles::appendUniqueLease(
                    outHandles->arenaLeaseIds, r.cbvAlloc.leaseId);

            bool reusedSrvTable = false;
            bool reusedSampTable = false;
            if (packet.sceneDraws.size() > 3u)
            {
                for (const auto& prev : resolvedSceneDraws)
                {
                    if (!reusedSrvTable)
                    {
                        bool sameSrv = true;
                        for (unsigned s = 0; s < 4; ++s)
                        {
                            if (r.slotLeases[s].texture != prev.slotLeases[s].texture ||
                                std::memcmp(&r.slotLeases[s].srv, &prev.slotLeases[s].srv,
                                    sizeof(D3D12_SHADER_RESOURCE_VIEW_DESC)) != 0)
                            {
                                sameSrv = false;
                                break;
                            }
                        }
                        if (sameSrv)
                        {
                            r.srvTable = prev.srvTable;
                            reusedSrvTable = true;
                        }
                    }
                    if (!reusedSampTable)
                    {
                        bool sameSamp = true;
                        for (unsigned s = 0; s < 4; ++s)
                        {
                            if (std::memcmp(&r.slotLeases[s].sampler, &prev.slotLeases[s].sampler,
                                    sizeof(D3D12_SAMPLER_DESC)) != 0)
                            {
                                sameSamp = false;
                                break;
                            }
                        }
                        if (sameSamp)
                        {
                            r.sampTable = prev.sampTable;
                            reusedSampTable = true;
                        }
                    }
                    if (reusedSrvTable && reusedSampTable)
                        break;
                }
            }

            if (!reusedSrvTable)
            {
                hr = resourceArena.allocateSrvTable(8, fenceValue, r.srvTable, &arenaCheck);
                if (FAILED(hr))
                    return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);
                if (outHandles)
                    RecordedSceneProfilePassHandles::appendUniqueLease(
                        outHandles->arenaLeaseIds, r.srvTable.leaseId);
                for (unsigned s = 0; s < 4; ++s)
                {
                    mDevice->CreateShaderResourceView(
                        r.slotLeases[s].texture,
                        &r.slotLeases[s].srv,
                        r.srvTable.cpuHandle(s));
                }
                mDevice->CreateShaderResourceView(
                    hdriLease.texture, &hdriLease.srv, r.srvTable.cpuHandle(4));
                mDevice->CreateShaderResourceView(
                    mirLease.texture, &mirLease.srv, r.srvTable.cpuHandle(5));
                mDevice->CreateShaderResourceView(
                    cloudLease.texture, &cloudLease.srv, r.srvTable.cpuHandle(6));
                mDevice->CreateShaderResourceView(
                    auxEnvOrShadowLease.texture, &auxEnvOrShadowLease.srv, r.srvTable.cpuHandle(7));
            }

            if (!reusedSampTable)
            {
                hr = resourceArena.allocateSamplerTable(4, fenceValue, r.sampTable, &arenaCheck);
                if (FAILED(hr))
                    return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);
                if (outHandles)
                    RecordedSceneProfilePassHandles::appendUniqueLease(
                        outHandles->arenaLeaseIds, r.sampTable.leaseId);
                for (unsigned s = 0; s < 4; ++s)
                {
                    mDevice->CreateSampler(&r.slotLeases[s].sampler, r.sampTable.cpuHandle(s));
                }
            }

            hr = getOrBuildM3ScenePipeline(draw.renderState, psoCache, r.rootSig, r.pso);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::PipelineCreationFailure, hr);

            resolvedSceneDraws.push_back(std::move(r));
        }

        NativeCbvAllocation dofCbv{};
        NativeDescriptorTableAllocation dofSrvTable{};
        NativeDescriptorTableAllocation dofSampTable{};
        Com<ID3D12RootSignature> dofRootSig;
        Com<ID3D12PipelineState> dofPso;
        if (profilePacket.depthOfField.enabled)
        {
            M3DofPostConstants dofCb{};
            dofCb.dofParams0[0] = 1.0f / static_cast<float>(packet.sceneTarget.extent.width);
            dofCb.dofParams0[1] = 1.0f / static_cast<float>(packet.sceneTarget.extent.height);
            dofCb.dofParams0[2] = profilePacket.depthOfField.maxCoCRadiusPixels;
            dofCb.dofParams0[3] = profilePacket.depthOfField.focalDistance;
            dofCb.dofParams1[0] = profilePacket.depthOfField.focalLengthMm;
            dofCb.dofParams1[1] = profilePacket.depthOfField.fStop;
            dofCb.dofParams1[2] = packet.camera.nearClip;
            dofCb.dofParams1[3] = packet.camera.farClip;

            NativeArenaCheck arenaCheck = NativeArenaCheck::Ready;
            hr = resourceArena.allocateCbv(&dofCb, sizeof(dofCb), fenceValue, dofCbv, &arenaCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);
            hr = resourceArena.allocateSrvTable(2, fenceValue, dofSrvTable, &arenaCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);
            hr = resourceArena.allocateSamplerTable(1, fenceValue, dofSampTable, &arenaCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);

            if (outHandles)
            {
                RecordedSceneProfilePassHandles::appendUniqueLease(
                    outHandles->arenaLeaseIds, dofCbv.leaseId);
                RecordedSceneProfilePassHandles::appendUniqueLease(
                    outHandles->arenaLeaseIds, dofSrvTable.leaseId);
                RecordedSceneProfilePassHandles::appendUniqueLease(
                    outHandles->arenaLeaseIds, dofSampTable.leaseId);
            }

            D3D12_SHADER_RESOURCE_VIEW_DESC postSrv{};
            postSrv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            postSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            postSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            postSrv.Texture2D.MipLevels = 1;
            mDevice->CreateShaderResourceView(targetView.postSourceTex, &postSrv, dofSrvTable.cpuHandle(0));

            D3D12_SHADER_RESOURCE_VIEW_DESC depthSrv{};
            depthSrv.Format = DXGI_FORMAT_R32_FLOAT;
            depthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            depthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            depthSrv.Texture2D.MipLevels = 1;
            mDevice->CreateShaderResourceView(targetView.depthTarget, &depthSrv, dofSrvTable.cpuHandle(1));

            D3D12_SAMPLER_DESC postSamp{};
            postSamp.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            postSamp.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            postSamp.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            postSamp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            postSamp.MaxLOD = D3D12_FLOAT32_MAX;
            mDevice->CreateSampler(&postSamp, dofSampTable.cpuHandle(0));

            hr = getOrBuildM3DofPipeline(psoCache, dofRootSig, dofPso);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::PipelineCreationFailure, hr);
        }

        struct ResolvedUiDraw
        {
            const NativeUiDrawCommand* cmd = nullptr;
            NativeCachedTextureLease texLease{};
            NativeUploadAllocation vbAlloc{};
            std::uint32_t expandedVertexCount = 0;
            NativeDescriptorTableAllocation srvTable{};
            NativeDescriptorTableAllocation sampTable{};
            Com<ID3D12RootSignature> rootSig;
            Com<ID3D12PipelineState> pso;
        };

        std::vector<ResolvedUiDraw> resolvedUiDraws;
        resolvedUiDraws.reserve(packet.uiDraws.size());
        const float screenW = static_cast<float>(packet.uiTarget.extent.width);
        const float screenH = static_cast<float>(packet.uiTarget.extent.height);

        for (const auto& ui : packet.uiDraws)
        {
            ResolvedUiDraw r{};
            r.cmd = &ui;
            bool found = false;
            hr = acquireOrResidentTex(
                ui.textureAssetId, ui.textureRevision,
                nullptr, nullptr, r.texLease, found);
            if (!found)
                return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);

            hr = getOrBuildUiPipeline(ui.renderState, psoCache, r.rootSig, r.pso);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::PipelineCreationFailure, hr);

            std::vector<UiGpuVertex> gpuVerts;
            gpuVerts.reserve(ui.indices.size());
            for (std::uint32_t idx : ui.indices)
            {
                const auto& srcV = ui.vertices[idx];
                const float px = (srcV.position[0] + ui.uiTranslation[0]) * ui.uiScale[0];
                const float py = (srcV.position[1] + ui.uiTranslation[1]) * ui.uiScale[1];
                UiGpuVertex gv{};
                gv.posNdc[0] = (px / screenW) * 2.0f - 1.0f;
                gv.posNdc[1] = 1.0f - (py / screenH) * 2.0f;
                gv.uv[0] = srcV.uv[0];
                gv.uv[1] = srcV.uv[1];
                gv.color[0] = static_cast<float>(srcV.color[0]) / 255.0f;
                gv.color[1] = static_cast<float>(srcV.color[1]) / 255.0f;
                gv.color[2] = static_cast<float>(srcV.color[2]) / 255.0f;
                gv.color[3] = static_cast<float>(srcV.color[3]) / 255.0f;
                gpuVerts.push_back(gv);
            }

            r.expandedVertexCount = static_cast<std::uint32_t>(gpuVerts.size());
            const std::uint64_t vbBytes = gpuVerts.size() * sizeof(UiGpuVertex);
            NativeArenaCheck arenaCheck = NativeArenaCheck::Ready;
            hr = resourceArena.allocateUpload(
                vbBytes, alignof(UiGpuVertex), fenceValue, r.vbAlloc, &arenaCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);
            std::memcpy(r.vbAlloc.cpuPtr, gpuVerts.data(), static_cast<std::size_t>(vbBytes));

            hr = resourceArena.allocateSrvTable(1, fenceValue, r.srvTable, &arenaCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);
            hr = resourceArena.allocateSamplerTable(1, fenceValue, r.sampTable, &arenaCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);

            if (outHandles)
            {
                RecordedSceneProfilePassHandles::appendUniqueLease(
                    outHandles->arenaLeaseIds, r.vbAlloc.leaseId);
                RecordedSceneProfilePassHandles::appendUniqueLease(
                    outHandles->arenaLeaseIds, r.srvTable.leaseId);
                RecordedSceneProfilePassHandles::appendUniqueLease(
                    outHandles->arenaLeaseIds, r.sampTable.leaseId);
            }

            mDevice->CreateShaderResourceView(
                r.texLease.texture, &r.texLease.srv, r.srvTable.cpuHandle(0));
            mDevice->CreateSampler(&r.texLease.sampler, r.sampTable.cpuHandle(0));

            resolvedUiDraws.push_back(std::move(r));
        }

        unsigned uploadedCount = 0;
        hr = assetCache.recordPendingUploads(cmdList, fenceValue, &uploadedCount);
        if (FAILED(hr))
            return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);
        const auto residencyPostUpload = assetCache.queryResidency();

        if (outHandles)
        {
            outHandles->uploadedTexturesCount += uploadedCount;
            if (residencyPostUpload.uniqueGpuResidentBytes > assetBefore.uniqueGpuResidentBytes)
            {
                outHandles->uploadedBytesCount +=
                    (residencyPostUpload.uniqueGpuResidentBytes - assetBefore.uniqueGpuResidentBytes);
            }
            outHandles->uploadedBuffersCount +=
                static_cast<std::uint32_t>(residencyPostUpload.bufferMisses - assetBefore.bufferMisses);
        }

        D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = targetView.rtvHandle;
        D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle = targetView.dsvHandle;

        cmdList->OMSetRenderTargets(1, &rtvHandle, FALSE, &dsvHandle);
        cmdList->ClearRenderTargetView(rtvHandle, packet.sceneClearColor.data(), 0, nullptr);
        cmdList->ClearDepthStencilView(dsvHandle, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

        D3D12_VIEWPORT vp{};
        vp.TopLeftX = 0.0f;
        vp.TopLeftY = 0.0f;
        vp.Width = static_cast<float>(packet.sceneTarget.extent.width);
        vp.Height = static_cast<float>(packet.sceneTarget.extent.height);
        vp.MinDepth = 0.0f;
        vp.MaxDepth = 1.0f;
        cmdList->RSSetViewports(1, &vp);

        D3D12_RECT fullScissor{
            0, 0,
            static_cast<LONG>(packet.sceneTarget.extent.width),
            static_cast<LONG>(packet.sceneTarget.extent.height)};
        cmdList->RSSetScissorRects(1, &fullScissor);

        ID3D12DescriptorHeap* heaps[2] = {
            resourceArena.srvHeap(),
            resourceArena.samplerHeap()};
        cmdList->SetDescriptorHeaps(2, heaps);

        cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        Com<ID3D12GraphicsCommandList5> vrsCmdList5;
        const bool applyHardwareVrs =
            mHardwareVrsEnabled &&
            mHardwareVrsShadingRateImage != nullptr &&
            mHardwareVrsTileSize > 0u &&
            (mHardwareVrsImageWidth * mHardwareVrsTileSize >= packet.sceneTarget.extent.width) &&
            (mHardwareVrsImageHeight * mHardwareVrsTileSize >= packet.sceneTarget.extent.height);
        if (applyHardwareVrs && SUCCEEDED(cmdList->QueryInterface(IID_PPV_ARGS(&vrsCmdList5))) && vrsCmdList5)
        {
            vrsCmdList5->RSSetShadingRateImage(mHardwareVrsShadingRateImage);
            const D3D12_SHADING_RATE_COMBINER combiners[2] = {
                D3D12_SHADING_RATE_COMBINER_PASSTHROUGH,
                D3D12_SHADING_RATE_COMBINER_OVERRIDE
            };
            vrsCmdList5->RSSetShadingRate(D3D12_SHADING_RATE_1X1, combiners);
            ++mHardwareVrsApplications;
        }
        for (const auto& r : resolvedSceneDraws)
        {
            D3D12_RECT sc = fullScissor;
            if (r.cmd->renderState.scissorEnable)
            {
                sc.left = r.cmd->renderState.scissorRect[0];
                sc.top = r.cmd->renderState.scissorRect[1];
                sc.right = r.cmd->renderState.scissorRect[2];
                sc.bottom = r.cmd->renderState.scissorRect[3];
            }
            cmdList->RSSetScissorRects(1, &sc);

            cmdList->SetGraphicsRootSignature(r.rootSig.Get());
            cmdList->SetPipelineState(r.pso.Get());
            cmdList->SetGraphicsRootConstantBufferView(0, r.cbvAlloc.gpuAddress);
            cmdList->SetGraphicsRootDescriptorTable(1, r.srvTable.gpuBase);
            cmdList->SetGraphicsRootDescriptorTable(2, r.sampTable.gpuBase);
            cmdList->IASetVertexBuffers(0, 1, &r.bufLease.vertexView);
            cmdList->IASetIndexBuffer(&r.bufLease.indexView);
            cmdList->DrawIndexedInstanced(
                r.cmd->indexCount, 1, r.cmd->firstIndex, 0, 0);
        }
        if (vrsCmdList5)
        {
            const D3D12_SHADING_RATE_COMBINER resetCombiners[2] = {
                D3D12_SHADING_RATE_COMBINER_PASSTHROUGH,
                D3D12_SHADING_RATE_COMBINER_PASSTHROUGH
            };
            vrsCmdList5->RSSetShadingRate(D3D12_SHADING_RATE_1X1, resetCombiners);
            vrsCmdList5->RSSetShadingRateImage(nullptr);
        }

        std::uint32_t extraBarriers = 0;
        if (profilePacket.depthOfField.enabled)
        {
            D3D12_RESOURCE_BARRIER preCopy[3]{};
            preCopy[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            preCopy[0].Transition.pResource = targetView.colorTarget;
            preCopy[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            preCopy[0].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            preCopy[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;

            preCopy[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            preCopy[1].Transition.pResource = targetView.postSourceTex;
            preCopy[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            preCopy[1].Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            preCopy[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;

            preCopy[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            preCopy[2].Transition.pResource = targetView.depthTarget;
            preCopy[2].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            preCopy[2].Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
            preCopy[2].Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            cmdList->ResourceBarrier(3, preCopy);

            cmdList->CopyResource(targetView.postSourceTex, targetView.colorTarget);

            D3D12_RESOURCE_BARRIER postCopy[2]{};
            postCopy[0] = preCopy[0];
            postCopy[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
            postCopy[0].Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;

            postCopy[1] = preCopy[1];
            postCopy[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
            postCopy[1].Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            cmdList->ResourceBarrier(2, postCopy);

            cmdList->OMSetRenderTargets(1, &rtvHandle, FALSE, nullptr);
            cmdList->RSSetScissorRects(1, &fullScissor);
            cmdList->SetGraphicsRootSignature(dofRootSig.Get());
            cmdList->SetPipelineState(dofPso.Get());
            cmdList->SetGraphicsRootConstantBufferView(0, dofCbv.gpuAddress);
            cmdList->SetGraphicsRootDescriptorTable(1, dofSrvTable.gpuBase);
            cmdList->SetGraphicsRootDescriptorTable(2, dofSampTable.gpuBase);
            cmdList->DrawInstanced(3, 1, 0, 0);

            D3D12_RESOURCE_BARRIER depthBack{};
            depthBack.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            depthBack.Transition.pResource = targetView.depthTarget;
            depthBack.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            depthBack.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            depthBack.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
            cmdList->ResourceBarrier(1, &depthBack);
            cmdList->OMSetRenderTargets(1, &rtvHandle, FALSE, &dsvHandle);
            extraBarriers += 6u;
            outReceipt.dofPostPassExecuted = true;
        }

        for (const auto& r : resolvedUiDraws)
        {
            cmdList->SetGraphicsRootSignature(r.rootSig.Get());
            cmdList->SetPipelineState(r.pso.Get());
            cmdList->SetGraphicsRootDescriptorTable(0, r.srvTable.gpuBase);
            cmdList->SetGraphicsRootDescriptorTable(1, r.sampTable.gpuBase);

            D3D12_RECT sc = fullScissor;
            if (r.cmd->renderState.scissorEnable)
            {
                sc.left = r.cmd->renderState.scissorRect[0];
                sc.top = r.cmd->renderState.scissorRect[1];
                sc.right = r.cmd->renderState.scissorRect[2];
                sc.bottom = r.cmd->renderState.scissorRect[3];
            }
            cmdList->RSSetScissorRects(1, &sc);

            D3D12_VERTEX_BUFFER_VIEW uiVbv{};
            uiVbv.BufferLocation = r.vbAlloc.gpuAddress;
            uiVbv.SizeInBytes = static_cast<UINT>(r.vbAlloc.sizeBytes);
            uiVbv.StrideInBytes = sizeof(UiGpuVertex);
            cmdList->IASetVertexBuffers(0, 1, &uiVbv);
            cmdList->DrawInstanced(r.expandedVertexCount, 1, 0, 0);
        }

        // Direct GPU-to-GPU publication without any CPU readback or blocking drain
        if (profilePacket.publishedOutputAssetId != 0)
        {
            Com<ID3D12Resource> publishedGpuTex;
            bool reusedTarget = false;
            hr = assetCache.acquireOrCreateGpuPublicationTarget(
                packet.sceneTarget.extent.width,
                packet.sceneTarget.extent.height,
                SkyTextureFormat::LinearRGBA8,
                publishedGpuTex,
                &reusedTarget);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::RenderTargetFailure, hr);

            D3D12_RESOURCE_BARRIER toCopy[2]{};
            toCopy[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            toCopy[0].Transition.pResource = targetView.colorTarget;
            toCopy[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            toCopy[0].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            toCopy[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
            UINT toCopyCount = 1u;
            if (reusedTarget)
            {
                toCopy[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                toCopy[1].Transition.pResource = publishedGpuTex.Get();
                toCopy[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                toCopy[1].Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                toCopy[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
                toCopyCount = 2u;
            }
            cmdList->ResourceBarrier(toCopyCount, toCopy);

            cmdList->CopyResource(publishedGpuTex.Get(), targetView.colorTarget);

            D3D12_RESOURCE_BARRIER postPub[2]{};
            postPub[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            postPub[0].Transition.pResource = publishedGpuTex.Get();
            postPub[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            postPub[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
            postPub[0].Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

            postPub[1] = toCopy[0];
            postPub[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
            postPub[1].Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
            cmdList->ResourceBarrier(2, postPub);
            extraBarriers += (toCopyCount + 2u);

            const std::uint64_t pubRevision = profilePacket.publishedOutputRevision != 0
                ? profilePacket.publishedOutputRevision
                : packet.frame.number;
            NativeCachedTextureLease pubLease{};
            hr = assetCache.registerGpuOnlyRenderedTexture(
                profilePacket.publishedOutputAssetId,
                pubRevision,
                packet.sceneTarget.extent.width,
                packet.sceneTarget.extent.height,
                SkyTextureFormat::LinearRGBA8,
                SkyTextureRole::Environment,
                SkyTextureWrap::Clamp,
                SkyTextureWrap::Clamp,
                SkyTextureFilter::Linear,
                publishedGpuTex.Get(),
                fenceValue,
                pubLease,
                &cacheCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);

            outReceipt.gpuDirectPublished = true;
            if (outHandles)
                RecordedSceneProfilePassHandles::appendUniqueId(
                    outHandles->referencedTextureIds, profilePacket.publishedOutputAssetId);
        }

        const auto psoAfter = psoCache.stats();
        const auto shaderAfter = cachedD3DShaderStats();
        const auto assetAfter = assetCache.queryResidency();
        const auto arenaAfter = resourceArena.stats();

        auto& frameOut = outReceipt.frameReceipt;
        frameOut.frameNumber = packet.frame.number;
        frameOut.fenceValue = fenceValue;
        frameOut.deviceEpoch = mDeviceEpoch;
        frameOut.width = packet.sceneTarget.extent.width;
        frameOut.height = packet.sceneTarget.extent.height;
        frameOut.sceneDrawCount = static_cast<std::uint32_t>(resolvedSceneDraws.size());
        frameOut.uiDrawCount = static_cast<std::uint32_t>(resolvedUiDraws.size());
        frameOut.uploadedTextureCount = uploadedCount;
        frameOut.barrierTransitionCount = uploadedCount + extraBarriers;

        frameOut.psoCacheHitsDelta = psoAfter.graphicsPsoHits - psoBefore.graphicsPsoHits;
        frameOut.psoCacheMissesDelta = psoAfter.graphicsPsoMisses - psoBefore.graphicsPsoMisses;
        frameOut.rootSigHitsDelta = psoAfter.rootSigHits - psoBefore.rootSigHits;
        frameOut.rootSigMissesDelta = psoAfter.rootSigMisses - psoBefore.rootSigMisses;
        frameOut.shaderHitsDelta = shaderAfter.hits - shaderBefore.hits;
        frameOut.shaderMissesDelta = shaderAfter.misses - shaderBefore.misses;

        frameOut.assetTextureHitsDelta = assetAfter.textureHits - assetBefore.textureHits;
        frameOut.assetTextureMissesDelta = assetAfter.textureMisses - assetBefore.textureMisses;
        frameOut.assetBufferHitsDelta = assetAfter.bufferHits - assetBefore.bufferHits;
        frameOut.assetBufferMissesDelta = assetAfter.bufferMisses - assetBefore.bufferMisses;

        frameOut.arenaCbvReusedSlicesDelta =
            arenaAfter.cbvReusedSlices - arenaBefore.cbvReusedSlices;
        frameOut.arenaSrvReusedTablesDelta =
            arenaAfter.srvReusedTables - arenaBefore.srvReusedTables;
        frameOut.arenaUploadReusedSlicesDelta =
            arenaAfter.uploadReusedSlices - arenaBefore.uploadReusedSlices;
        frameOut.renderTargetReallocationsDelta = 0;

        frameOut.glUnexpectedViolations = glTracker.unexpectedViolations() +
            threadNativeGlAuditTracker().unexpectedViolations();
        frameOut.glTotalDependencies = glTracker.totalDependencies() +
            threadNativeGlAuditTracker().totalDependencies();
        if (glScope.validate() != NativeGlIsolationCheck::Ready ||
            frameOut.glUnexpectedViolations != 0)
            return setCheck(NativeFrontendBackendCheck::GlIsolationViolation, E_FAIL);

        stepTemporalHistoryForSceneProfilePass(profilePacket);
        return setCheck(NativeFrontendBackendCheck::Ready, S_OK);
    }

    HRESULT executeSceneProfileFrame(
        const NativeSceneProfilePacket& profilePacket,
        const std::vector<SkyTextureSnapshot>& sourceTextures,
        const std::vector<NativeVertexBufferContract>& sourceBuffers,
        NativeAssetCache& assetCache,
        NativeResourceArena& resourceArena,
        NativePipelineCache& psoCache,
        NativeGlAuditTracker& glTracker,
        NativeSceneProfileReceipt& outReceipt,
        NativeFrontendBackendCheck* outCheck = nullptr,
        bool autoRetireFrameFence = true,
        bool enableValidationReadback = true)
    {
        outReceipt = {};
        const auto setCheck = [&](NativeFrontendBackendCheck c, HRESULT hr) {
            if (outCheck) *outCheck = c;
            return hr;
        };

        if (!mDevice) return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, E_UNEXPECTED);
        if (validateDirectGlCallInventory() != NativeGlIsolationCheck::Ready)
            return setCheck(NativeFrontendBackendCheck::DirectGlInventoryViolation, E_FAIL);

        outReceipt.admission = evaluateSceneProfileAdmission(profilePacket);
        if (!outReceipt.admission.admitted())
            return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);

        const auto& packet = profilePacket.basePacket;
        if (glTracker.unexpectedViolations() != 0 || glTracker.active() ||
            threadNativeGlAuditTracker().unexpectedViolations() != 0)
        {
            outReceipt.frameReceipt.glUnexpectedViolations = glTracker.unexpectedViolations() +
                threadNativeGlAuditTracker().unexpectedViolations();
            outReceipt.frameReceipt.glTotalDependencies = glTracker.totalDependencies() +
                threadNativeGlAuditTracker().totalDependencies();
            return setCheck(NativeFrontendBackendCheck::GlIsolationViolation, E_FAIL);
        }

        NativeGlIsolationScope glScope(glTracker, packet.frame.number, packet.epoch, true, 0);
        if (!glScope.opened() || glScope.validate() != NativeGlIsolationCheck::Ready)
        {
            outReceipt.frameReceipt.glUnexpectedViolations = glTracker.unexpectedViolations();
            outReceipt.frameReceipt.glTotalDependencies = glTracker.totalDependencies();
            return setCheck(NativeFrontendBackendCheck::GlIsolationViolation, E_FAIL);
        }

        if (packet.epoch != mDeviceEpoch ||
            assetCache.deviceEpoch() != mDeviceEpoch ||
            resourceArena.deviceEpoch() != mDeviceEpoch ||
            psoCache.deviceEpoch() != mDeviceEpoch)
        {
            return setCheck(NativeFrontendBackendCheck::DeviceEpochMismatch, DXGI_ERROR_DEVICE_REMOVED);
        }

        const auto psoBefore = psoCache.stats();
        const auto shaderBefore = cachedD3DShaderStats();
        const auto assetBefore = assetCache.queryResidency();
        const auto arenaBefore = resourceArena.stats();
        const std::uint64_t rtAllocsBefore = mRenderTargetAllocations;

        HRESULT hr = ensureRenderTargets(
            packet.sceneTarget.extent.width, packet.sceneTarget.extent.height);
        if (FAILED(hr))
            return setCheck(NativeFrontendBackendCheck::RenderTargetFailure, hr);

        if (profilePacket.depthOfField.enabled)
        {
            hr = ensurePostSourceTexture(
                packet.sceneTarget.extent.width, packet.sceneTarget.extent.height);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::RenderTargetFailure, hr);
        }

        const std::uint64_t fenceValue = mNextFenceValue++;

        NativeCachedTextureLease fallbackLease{};
        NativeAssetCacheCheck cacheCheck = NativeAssetCacheCheck::Ready;
        hr = assetCache.acquireTexture(
            mFallbackWhiteTextureSnapshot, fenceValue, fallbackLease, &cacheCheck);
        if (FAILED(hr))
            return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);

        const auto findSourceTex = [&](Id assetId, std::uint64_t revision) -> const SkyTextureSnapshot* {
            for (const auto& t : sourceTextures)
            {
                if (t.resource == assetId && t.revision == revision) return &t;
            }
            return nullptr;
        };
        const auto findSourceBuf = [&](Id bufferId) -> const NativeVertexBufferContract* {
            for (const auto& b : sourceBuffers)
            {
                if (b.bufferId == bufferId) return &b;
            }
            return nullptr;
        };
        const auto acquireOrResidentTex = [&](
            Id assetId,
            std::uint64_t rev,
            const SkyTextureRole* overrideRole,
            const NativeSamplerStateContract* overrideSampler,
            NativeCachedTextureLease& outLease,
            bool& outFound) -> HRESULT
        {
            outFound = false;
            const SkyTextureSnapshot* snap = findSourceTex(assetId, rev);
            if (snap && !snap->mips.empty())
            {
                outFound = true;
                SkyTextureSnapshot typedSnap = *snap;
                if (overrideRole) typedSnap.role = *overrideRole;
                if (overrideSampler)
                {
                    typedSnap.format = overrideSampler->format;
                    typedSnap.u = overrideSampler->wrapU;
                    typedSnap.v = overrideSampler->wrapV;
                    typedSnap.filter = overrideSampler->filter;
                    if (overrideSampler->lastMip.has_value())
                        typedSnap.lastMip = overrideSampler->lastMip;
                }
                return assetCache.acquireTexture(typedSnap, fenceValue, outLease, &cacheCheck);
            }
            if (assetCache.hasResidentTexture(assetId, rev))
            {
                outFound = true;
                return assetCache.acquireResidentTexture(
                    assetId,
                    rev,
                    fenceValue,
                    outLease,
                    overrideSampler,
                    overrideRole ? *overrideRole : SkyTextureRole::Environment,
                    &cacheCheck);
            }
            return E_INVALIDARG;
        };

        // Verify and acquire optional HDRI, Planar Mirror, Cloud Shadow, and Auxiliary Probe/Shadow textures
        NativeCachedTextureLease hdriLease = fallbackLease;
        NativeCachedTextureLease mirLease = fallbackLease;
        NativeCachedTextureLease cloudLease = fallbackLease;
        NativeCachedTextureLease auxEnvOrShadowLease = fallbackLease;

        if (profilePacket.hdriEnvironment.enabled)
        {
            bool found = false;
            hr = acquireOrResidentTex(
                profilePacket.hdriEnvironment.hdriAssetId,
                profilePacket.hdriEnvironment.hdriRevision,
                nullptr, nullptr, hdriLease, found);
            if (!found)
            {
                outReceipt.admission.check = NativeSceneProfileAdmissionCheck::MissingHdriEnvironmentContract;
                outReceipt.admission.missingOrForbiddenFeatureMask =
                    nativeM3FeatureBit(NativeM3Feature::HdriEnvironmentSky);
                return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);
            }
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);
        }

        if (profilePacket.planarMirror.enabled &&
            profilePacket.profileKind == NativeCameraProfileKind::MainScene)
        {
            bool found = false;
            hr = acquireOrResidentTex(
                profilePacket.planarMirror.mirrorTextureAssetId,
                profilePacket.planarMirror.mirrorTextureRevision,
                nullptr, nullptr, mirLease, found);
            if (!found)
            {
                outReceipt.admission.check = NativeSceneProfileAdmissionCheck::InvalidMirrorClipPlaneOrCamera;
                outReceipt.admission.missingOrForbiddenFeatureMask =
                    nativeM3FeatureBit(NativeM3Feature::HeroPlanarMirror);
                return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);
            }
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);
        }

        if (profilePacket.cloudShadows.enabled)
        {
            bool found = false;
            hr = acquireOrResidentTex(
                profilePacket.cloudShadows.cloudMaskAssetId,
                profilePacket.cloudShadows.cloudMaskRevision,
                nullptr, nullptr, cloudLease, found);
            if (!found)
            {
                outReceipt.admission.check = NativeSceneProfileAdmissionCheck::InvalidCloudShadowContract;
                outReceipt.admission.missingOrForbiddenFeatureMask =
                    nativeM3FeatureBit(NativeM3Feature::CloudShadows);
                return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);
            }
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);
        }

        const std::pair<Id, std::uint64_t> auxBindings[5] = {
            {profilePacket.directionalShadowAssetId, profilePacket.directionalShadowRevision},
            {profilePacket.projectorShadowAssetId, profilePacket.projectorShadowRevision},
            {profilePacket.defaultProbeAssetId, profilePacket.defaultProbeRevision},
            {profilePacket.localProbeAssetId, profilePacket.localProbeRevision},
            {profilePacket.impostorAtlasAssetId, profilePacket.impostorAtlasRevision}};
        for (const auto& [auxId, auxRev] : auxBindings)
        {
            if (auxId != 0)
            {
                bool found = false;
                hr = acquireOrResidentTex(
                    auxId, auxRev, nullptr, nullptr, auxEnvOrShadowLease, found);
                if (!found)
                    return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);
                if (FAILED(hr))
                    return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);
            }
        }

        struct ResolvedM3SceneDraw
        {
            const NativeSceneDrawCommand* cmd = nullptr;
            NativeCachedBufferLease bufLease{};
            std::array<NativeCachedTextureLease, 4> slotLeases{};
            NativeCbvAllocation cbvAlloc{};
            NativeDescriptorTableAllocation srvTable{};
            NativeDescriptorTableAllocation sampTable{};
            Com<ID3D12RootSignature> rootSig;
            Com<ID3D12PipelineState> pso;
        };

        std::vector<ResolvedM3SceneDraw> resolvedSceneDraws;
        resolvedSceneDraws.reserve(packet.sceneDraws.size());

        // Gather active local lights (from defaultProbeLights or mainLocalLights)
        std::vector<NativeLocalLightContract> activeLights;
        if (profilePacket.defaultProbeLights.enabled)
        {
            for (const auto& pl : profilePacket.defaultProbeLights.pointLights)
                activeLights.push_back(pl);
            for (const auto& sl : profilePacket.defaultProbeLights.spotLights)
                activeLights.push_back(sl);
            outReceipt.defaultProbeAdditiveLightsExecuted = !activeLights.empty();
        }
        for (const auto& ml : profilePacket.mainLocalLights)
            activeLights.push_back(ml);

        const float combinedShadowAtten = std::clamp(
            profilePacket.shadowAttenuationFactor, 0.0f, 1.0f);

        for (const auto& draw : packet.sceneDraws)
        {
            ResolvedM3SceneDraw r{};
            r.cmd = &draw;

            const NativeVertexBufferContract* srcBuf = findSourceBuf(draw.vertexBufferId);
            if (!srcBuf || srcBuf->revision != draw.vertexBufferRevision ||
                !nativeDrawIndexRangeFits(draw.firstIndex, draw.indexCount, srcBuf->indices.size()))
                return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);

            hr = assetCache.acquireVertexBuffer(*srcBuf, fenceValue, r.bufLease, &cacheCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);

            r.slotLeases = {fallbackLease, fallbackLease, fallbackLease, fallbackLease};
            for (unsigned s = 0; s < draw.material.slotCount; ++s)
            {
                const auto& slot = draw.material.slots[s];
                bool found = false;
                NativeCachedTextureLease lease{};
                hr = acquireOrResidentTex(
                    slot.assetId, slot.contentRevision,
                    &slot.role, &slot.sampler, lease, found);
                if (!found)
                    return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);
                if (FAILED(hr))
                    return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);

                r.slotLeases[s] = lease;
            }

            GrassDrawMatrices derivedMatrices{};
            if (!packet.camera.deriveDrawMatrices(draw.modelMatrix, derivedMatrices))
                return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);

            M3SceneDrawConstants cb{};
            std::memcpy(
                cb.modelViewProjection,
                derivedMatrices.modelViewProjection.data(),
                sizeof(cb.modelViewProjection));
            std::memcpy(
                cb.modelView,
                derivedMatrices.modelView.data(),
                sizeof(cb.modelView));
            std::memcpy(
                cb.modelMatrix,
                draw.modelMatrix.data(),
                sizeof(cb.modelMatrix));
            std::memcpy(cb.normalRow0, &derivedMatrices.normalTransform[0], 4 * sizeof(float));
            std::memcpy(cb.normalRow1, &derivedMatrices.normalTransform[4], 4 * sizeof(float));
            std::memcpy(cb.normalRow2, &derivedMatrices.normalTransform[8], 4 * sizeof(float));
            for (unsigned s = 0; s < 4u; ++s)
            {
                std::memcpy(cb.uvRow0[s], draw.material.slots[s].uvRow0.data(), 4 * sizeof(float));
                std::memcpy(cb.uvRow1[s], draw.material.slots[s].uvRow1.data(), 4 * sizeof(float));
            }
            std::memcpy(
                cb.baseColorFactor,
                draw.material.baseColorFactor.data(),
                sizeof(cb.baseColorFactor));
            cb.emissiveAndCutoff[0] = draw.material.emissiveFactor[0];
            cb.emissiveAndCutoff[1] = draw.material.emissiveFactor[1];
            cb.emissiveAndCutoff[2] = draw.material.emissiveFactor[2];
            const bool isAlphaMask =
                draw.material.family == NativeMaterialFamily::SimpleAlphaMask ||
                draw.material.family == NativeMaterialFamily::GrassMask ||
                draw.material.family == NativeMaterialFamily::TreeVegetation ||
                draw.material.family == NativeMaterialFamily::PbrAlphaMask;
            cb.emissiveAndCutoff[3] = isAlphaMask ? draw.material.alphaCutoff : 0.0f;

            cb.pbrAndMaterialParams[0] = draw.material.metallicFactor;
            cb.pbrAndMaterialParams[1] = draw.material.roughnessFactor;
            cb.pbrAndMaterialParams[2] = static_cast<float>(static_cast<unsigned>(draw.shader.program));
            cb.pbrAndMaterialParams[3] = draw.material.slots[0].sampler.lastMip
                ? static_cast<float>(*draw.material.slots[0].sampler.lastMip)
                : 0.0f;

            cb.sunDirAndAmbient[0] = 0.35f;
            cb.sunDirAndAmbient[1] = 0.80f;
            cb.sunDirAndAmbient[2] = 0.48f;
            cb.sunDirAndAmbient[3] = 0.32f;

            const unsigned jointCount = static_cast<unsigned>(
                std::min<std::size_t>(draw.skinJoints.size(), kMaxNativeSkinJoints));
            cb.multiSrvAndSkinParams[0] = static_cast<float>(draw.material.slotCount);
            cb.multiSrvAndSkinParams[1] = draw.material.normalScale;
            cb.multiSrvAndSkinParams[2] = draw.material.occlusionStrength;
            cb.multiSrvAndSkinParams[3] = static_cast<float>(jointCount);

            cb.glareAndPostBumpParams[0] = draw.material.glossinessFactor;
            cb.glareAndPostBumpParams[1] = draw.material.specularGlareAlpha;
            cb.glareAndPostBumpParams[2] = draw.material.postBumpParams[3] > 0.f
                ? draw.material.postBumpParams[3]
                : 1.0f;
            cb.glareAndPostBumpParams[3] = draw.material.postBumpParams[2] > 0.5f
                ? draw.material.postBumpParams[1]
                : 0.0f;

            cb.postBumpAndWaterExtra[0] = draw.material.postBumpParams[0];
            cb.postBumpAndWaterExtra[1] = profilePacket.waterOptics.waterFogKs;
            cb.postBumpAndWaterExtra[2] = profilePacket.waterOptics.enabled
                ? std::clamp(profilePacket.waterOptics.fresnelScale, 0.0f, 1.0f)
                : 0.5f;
            cb.postBumpAndWaterExtra[3] = (profilePacket.defaultProbeAssetId != 0 ||
                                           profilePacket.localProbeAssetId != 0 ||
                                           profilePacket.directionalShadowAssetId != 0 ||
                                           profilePacket.projectorShadowAssetId != 0 ||
                                           profilePacket.impostorAtlasAssetId != 0)
                ? 1.0f
                : 0.0f;

            std::memcpy(cb.waterPlane, profilePacket.waterOptics.waterPlane.data(), sizeof(cb.waterPlane));
            cb.waterFogColorAndDensity[0] = profilePacket.waterOptics.waterFogColor[0];
            cb.waterFogColorAndDensity[1] = profilePacket.waterOptics.waterFogColor[1];
            cb.waterFogColorAndDensity[2] = profilePacket.waterOptics.waterFogColor[2];
            cb.waterFogColorAndDensity[3] = profilePacket.waterOptics.waterFogDensity;

            cb.waterOpticsAndCaustics[0] = profilePacket.waterOptics.enabled ? 1.0f : 0.0f;
            cb.waterOpticsAndCaustics[1] = profilePacket.waterOptics.underwaterCamera ? 1.0f : 0.0f;
            cb.waterOpticsAndCaustics[2] = (profilePacket.waterOptics.enabled && profilePacket.waterOptics.causticsEnabled)
                ? profilePacket.waterOptics.causticsIntensity
                : 0.0f;
            cb.waterOpticsAndCaustics[3] = profilePacket.waterOptics.waveFoamIntensity;

            cb.envAndMirrorParams[0] = profilePacket.hdriEnvironment.enabled
                ? profilePacket.hdriEnvironment.intensity
                : draw.material.environmentIntensity;
            cb.envAndMirrorParams[1] = (profilePacket.planarMirror.enabled &&
                                        profilePacket.profileKind == NativeCameraProfileKind::MainScene)
                ? profilePacket.planarMirror.reflectivity
                : 0.0f;
            cb.envAndMirrorParams[2] = (profilePacket.planarMirror.enabled &&
                                        profilePacket.profileKind == NativeCameraProfileKind::PlanarHeroMirror)
                ? 1.0f
                : 0.0f;
            cb.envAndMirrorParams[3] = combinedShadowAtten;
            std::memcpy(cb.clipPlane, profilePacket.planarMirror.clipPlane.data(), sizeof(cb.clipPlane));

            cb.hdriTintAndRotation[0] = profilePacket.hdriEnvironment.enabled
                ? profilePacket.hdriEnvironment.tintLinear[0]
                : 1.0f;
            cb.hdriTintAndRotation[1] = profilePacket.hdriEnvironment.enabled
                ? profilePacket.hdriEnvironment.tintLinear[1]
                : 1.0f;
            cb.hdriTintAndRotation[2] = profilePacket.hdriEnvironment.enabled
                ? profilePacket.hdriEnvironment.tintLinear[2]
                : 1.0f;
            cb.hdriTintAndRotation[3] = profilePacket.hdriEnvironment.enabled
                ? profilePacket.hdriEnvironment.rotationRadians
                : 0.0f;

            cb.cloudShadowParams[0] = profilePacket.cloudShadows.enabled
                ? profilePacket.cloudShadows.coverage
                : 0.0f;
            cb.cloudShadowParams[1] = profilePacket.cloudShadows.enabled
                ? profilePacket.cloudShadows.shadowDarkening
                : 0.0f;
            cb.cloudShadowParams[2] = profilePacket.cloudShadows.enabled
                ? profilePacket.cloudShadows.windOffset[0]
                : 0.0f;
            cb.cloudShadowParams[3] = profilePacket.cloudShadows.enabled
                ? profilePacket.cloudShadows.windOffset[1]
                : 0.0f;

            cb.sssAndSsgiParams[0] = std::max(
                draw.material.sssStrength,
                profilePacket.sss.enabled ? profilePacket.sss.diffusionWidth : 0.0f);
            cb.sssAndSsgiParams[1] = profilePacket.ssgi.enabled ? profilePacket.ssgi.intensity : 0.0f;
            cb.sssAndSsgiParams[2] = profilePacket.volumetrics.enabled ? profilePacket.volumetrics.density : 0.0f;
            cb.sssAndSsgiParams[3] = profilePacket.probeEnvironmentBoost;

            cb.sssFalloffAndAniso[0] = profilePacket.sss.enabled ? profilePacket.sss.falloffColor[0] : 1.0f;
            cb.sssFalloffAndAniso[1] = profilePacket.sss.enabled ? profilePacket.sss.falloffColor[1] : 0.35f;
            cb.sssFalloffAndAniso[2] = profilePacket.sss.enabled ? profilePacket.sss.falloffColor[2] : 0.20f;
            cb.sssFalloffAndAniso[3] = profilePacket.volumetrics.enabled ? profilePacket.volumetrics.anisotropyG : 0.0f;

            cb.ssgiBounceTint[0] = profilePacket.ssgi.enabled ? profilePacket.ssgi.bounceTint[0] : 0.90f;
            cb.ssgiBounceTint[1] = profilePacket.ssgi.enabled ? profilePacket.ssgi.bounceTint[1] : 0.92f;
            cb.ssgiBounceTint[2] = profilePacket.ssgi.enabled ? profilePacket.ssgi.bounceTint[2] : 1.00f;
            cb.ssgiBounceTint[3] = profilePacket.ssgi.enabled ? profilePacket.ssgi.radius : 1.0f;

            cb.volumetricScatterColor[0] = profilePacket.volumetrics.enabled ? profilePacket.volumetrics.scatterColor[0] : 0.55f;
            cb.volumetricScatterColor[1] = profilePacket.volumetrics.enabled ? profilePacket.volumetrics.scatterColor[1] : 0.68f;
            cb.volumetricScatterColor[2] = profilePacket.volumetrics.enabled ? profilePacket.volumetrics.scatterColor[2] : 0.90f;
            cb.volumetricScatterColor[3] = 1.0f;

            const unsigned lightCount = static_cast<unsigned>(
                std::min<std::size_t>(activeLights.size(), 4u));
            for (unsigned li = 0; li < lightCount; ++li)
            {
                const auto& l = activeLights[li];
                cb.localLightPosAndRadius[li][0] = l.positionView[0];
                cb.localLightPosAndRadius[li][1] = l.positionView[1];
                cb.localLightPosAndRadius[li][2] = l.positionView[2];
                cb.localLightPosAndRadius[li][3] = l.radius;
                cb.localLightColorAndSpot[li][0] = l.colorLinear[0] * l.classicScale;
                cb.localLightColorAndSpot[li][1] = l.colorLinear[1] * l.classicScale;
                cb.localLightColorAndSpot[li][2] = l.colorLinear[2] * l.classicScale;
                cb.localLightColorAndSpot[li][3] = l.isSpot ? l.spotCosOuter : 0.0f;
                cb.localLightDirAndInnerCos[li][0] = l.directionView[0];
                cb.localLightDirAndInnerCos[li][1] = l.directionView[1];
                cb.localLightDirAndInnerCos[li][2] = l.directionView[2];
                cb.localLightDirAndInnerCos[li][3] = l.isSpot ? l.spotCosInner : -1.0f;
            }
            cb.defaultProbeLightControls[0] = static_cast<float>(lightCount);
            cb.defaultProbeLightControls[1] = profilePacket.defaultProbeLights.enabled
                ? profilePacket.defaultProbeLights.hdrClampMax
                : 10.0f;
            cb.defaultProbeLightControls[2] = profilePacket.defaultProbeLights.enabled
                ? profilePacket.defaultProbeLights.classicAttenuationScale
                : 1.0f;
            cb.defaultProbeLightControls[3] = profilePacket.defaultProbeLights.enabled
                ? static_cast<float>(profilePacket.defaultProbeLights.storageRoundingBits)
                : 16.0f;

            for (unsigned j = 0; j < jointCount; ++j)
            {
                const auto& joint = draw.skinJoints[j];
                std::memcpy(cb.skinPaletteRows[j * 3u + 0u], &joint[0], 4 * sizeof(float));
                std::memcpy(cb.skinPaletteRows[j * 3u + 1u], &joint[4], 4 * sizeof(float));
                std::memcpy(cb.skinPaletteRows[j * 3u + 2u], &joint[8], 4 * sizeof(float));
            }

            NativeArenaCheck arenaCheck = NativeArenaCheck::Ready;
            hr = resourceArena.allocateCbv(&cb, sizeof(cb), fenceValue, r.cbvAlloc, &arenaCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);

            bool reusedDescriptorTables = false;
            if (packet.sceneDraws.size() > 3u)
            {
                for (const auto& prev : resolvedSceneDraws)
                {
                    bool sameTables = true;
                    for (unsigned s = 0; s < 4; ++s)
                    {
                        if (prev.slotLeases[s].texture != r.slotLeases[s].texture ||
                            prev.slotLeases[s].version != r.slotLeases[s].version ||
                            prev.slotLeases[s].srv.Format != r.slotLeases[s].srv.Format ||
                            std::memcmp(&prev.slotLeases[s].sampler, &r.slotLeases[s].sampler, sizeof(D3D12_SAMPLER_DESC)) != 0)
                        {
                            sameTables = false;
                            break;
                        }
                    }
                    if (sameTables)
                    {
                        r.srvTable = prev.srvTable;
                        r.sampTable = prev.sampTable;
                        reusedDescriptorTables = true;
                        break;
                    }
                }
            }

            if (!reusedDescriptorTables)
            {
                hr = resourceArena.allocateSrvTable(8, fenceValue, r.srvTable, &arenaCheck);
                if (FAILED(hr))
                    return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);

                hr = resourceArena.allocateSamplerTable(4, fenceValue, r.sampTable, &arenaCheck);
                if (FAILED(hr))
                    return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);

                for (unsigned s = 0; s < 4; ++s)
                {
                    mDevice->CreateShaderResourceView(
                        r.slotLeases[s].texture,
                        &r.slotLeases[s].srv,
                        r.srvTable.cpuHandle(s));
                    mDevice->CreateSampler(&r.slotLeases[s].sampler, r.sampTable.cpuHandle(s));
                }
                mDevice->CreateShaderResourceView(
                    hdriLease.texture, &hdriLease.srv, r.srvTable.cpuHandle(4));
                mDevice->CreateShaderResourceView(
                    mirLease.texture, &mirLease.srv, r.srvTable.cpuHandle(5));
                mDevice->CreateShaderResourceView(
                    cloudLease.texture, &cloudLease.srv, r.srvTable.cpuHandle(6));
                mDevice->CreateShaderResourceView(
                    auxEnvOrShadowLease.texture, &auxEnvOrShadowLease.srv, r.srvTable.cpuHandle(7));
            }

            hr = getOrBuildM3ScenePipeline(draw.renderState, psoCache, r.rootSig, r.pso);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::PipelineCreationFailure, hr);

            resolvedSceneDraws.push_back(std::move(r));
        }

        // Prepare optional DoF post-process resources before command list recording
        NativeCbvAllocation dofCbv{};
        NativeDescriptorTableAllocation dofSrvTable{};
        NativeDescriptorTableAllocation dofSampTable{};
        Com<ID3D12RootSignature> dofRootSig;
        Com<ID3D12PipelineState> dofPso;
        if (profilePacket.depthOfField.enabled)
        {
            M3DofPostConstants dofCb{};
            dofCb.dofParams0[0] = 1.0f / static_cast<float>(packet.sceneTarget.extent.width);
            dofCb.dofParams0[1] = 1.0f / static_cast<float>(packet.sceneTarget.extent.height);
            dofCb.dofParams0[2] = profilePacket.depthOfField.maxCoCRadiusPixels;
            dofCb.dofParams0[3] = profilePacket.depthOfField.focalDistance;
            dofCb.dofParams1[0] = profilePacket.depthOfField.focalLengthMm;
            dofCb.dofParams1[1] = profilePacket.depthOfField.fStop;
            dofCb.dofParams1[2] = packet.camera.nearClip;
            dofCb.dofParams1[3] = packet.camera.farClip;

            NativeArenaCheck arenaCheck = NativeArenaCheck::Ready;
            hr = resourceArena.allocateCbv(&dofCb, sizeof(dofCb), fenceValue, dofCbv, &arenaCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);
            hr = resourceArena.allocateSrvTable(2, fenceValue, dofSrvTable, &arenaCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);
            hr = resourceArena.allocateSamplerTable(1, fenceValue, dofSampTable, &arenaCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);

            D3D12_SHADER_RESOURCE_VIEW_DESC postSrv{};
            postSrv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            postSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            postSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            postSrv.Texture2D.MipLevels = 1;
            mDevice->CreateShaderResourceView(mPostSourceTex.Get(), &postSrv, dofSrvTable.cpuHandle(0));

            D3D12_SHADER_RESOURCE_VIEW_DESC depthSrv{};
            depthSrv.Format = DXGI_FORMAT_R32_FLOAT;
            depthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            depthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            depthSrv.Texture2D.MipLevels = 1;
            mDevice->CreateShaderResourceView(mDepthTarget.Get(), &depthSrv, dofSrvTable.cpuHandle(1));

            D3D12_SAMPLER_DESC postSamp{};
            postSamp.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            postSamp.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            postSamp.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            postSamp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            postSamp.MaxLOD = D3D12_FLOAT32_MAX;
            mDevice->CreateSampler(&postSamp, dofSampTable.cpuHandle(0));

            hr = getOrBuildM3DofPipeline(psoCache, dofRootSig, dofPso);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::PipelineCreationFailure, hr);
        }

        // Resolve optional UI draws
        struct ResolvedUiDraw
        {
            const NativeUiDrawCommand* cmd = nullptr;
            NativeCachedTextureLease texLease{};
            NativeUploadAllocation vbAlloc{};
            std::uint32_t expandedVertexCount = 0;
            NativeDescriptorTableAllocation srvTable{};
            NativeDescriptorTableAllocation sampTable{};
            Com<ID3D12RootSignature> rootSig;
            Com<ID3D12PipelineState> pso;
        };

        std::vector<ResolvedUiDraw> resolvedUiDraws;
        resolvedUiDraws.reserve(packet.uiDraws.size());
        const float screenW = static_cast<float>(packet.uiTarget.extent.width);
        const float screenH = static_cast<float>(packet.uiTarget.extent.height);

        for (const auto& ui : packet.uiDraws)
        {
            ResolvedUiDraw r{};
            r.cmd = &ui;
            bool found = false;
            hr = acquireOrResidentTex(
                ui.textureAssetId, ui.textureRevision,
                nullptr, nullptr, r.texLease, found);
            if (!found)
                return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);

            hr = getOrBuildUiPipeline(ui.renderState, psoCache, r.rootSig, r.pso);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::PipelineCreationFailure, hr);

            std::vector<UiGpuVertex> gpuVerts;
            gpuVerts.reserve(ui.indices.size());
            for (std::uint32_t idx : ui.indices)
            {
                const auto& srcV = ui.vertices[idx];
                const float px = (srcV.position[0] + ui.uiTranslation[0]) * ui.uiScale[0];
                const float py = (srcV.position[1] + ui.uiTranslation[1]) * ui.uiScale[1];
                UiGpuVertex gv{};
                gv.posNdc[0] = (px / screenW) * 2.0f - 1.0f;
                gv.posNdc[1] = 1.0f - (py / screenH) * 2.0f;
                gv.uv[0] = srcV.uv[0];
                gv.uv[1] = srcV.uv[1];
                gv.color[0] = static_cast<float>(srcV.color[0]) / 255.0f;
                gv.color[1] = static_cast<float>(srcV.color[1]) / 255.0f;
                gv.color[2] = static_cast<float>(srcV.color[2]) / 255.0f;
                gv.color[3] = static_cast<float>(srcV.color[3]) / 255.0f;
                gpuVerts.push_back(gv);
            }

            r.expandedVertexCount = static_cast<std::uint32_t>(gpuVerts.size());
            const std::uint64_t vbBytes = gpuVerts.size() * sizeof(UiGpuVertex);
            NativeArenaCheck arenaCheck = NativeArenaCheck::Ready;
            hr = resourceArena.allocateUpload(
                vbBytes, alignof(UiGpuVertex), fenceValue, r.vbAlloc, &arenaCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);
            std::memcpy(r.vbAlloc.cpuPtr, gpuVerts.data(), static_cast<std::size_t>(vbBytes));

            hr = resourceArena.allocateSrvTable(1, fenceValue, r.srvTable, &arenaCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);
            hr = resourceArena.allocateSamplerTable(1, fenceValue, r.sampTable, &arenaCheck);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);

            mDevice->CreateShaderResourceView(
                r.texLease.texture, &r.texLease.srv, r.srvTable.cpuHandle(0));
            mDevice->CreateSampler(&r.texLease.sampler, r.sampTable.cpuHandle(0));

            resolvedUiDraws.push_back(std::move(r));
        }

        hr = mCmdAlloc->Reset();
        if (FAILED(hr))
            return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);
        hr = mCmdList->Reset(mCmdAlloc.Get(), nullptr);
        if (FAILED(hr))
            return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);

        unsigned uploadedCount = 0;
        hr = assetCache.recordPendingUploads(mCmdList.Get(), fenceValue, &uploadedCount);
        if (FAILED(hr))
        {
            mCmdList->Close();
            return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);
        }

        D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = mRtvHeap->GetCPUDescriptorHandleForHeapStart();
        D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle = mDsvHeap->GetCPUDescriptorHandleForHeapStart();

        mCmdList->OMSetRenderTargets(1, &rtvHandle, FALSE, &dsvHandle);
        mCmdList->ClearRenderTargetView(rtvHandle, packet.sceneClearColor.data(), 0, nullptr);
        mCmdList->ClearDepthStencilView(dsvHandle, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

        D3D12_VIEWPORT vp{};
        vp.TopLeftX = 0.0f;
        vp.TopLeftY = 0.0f;
        vp.Width = static_cast<float>(packet.sceneTarget.extent.width);
        vp.Height = static_cast<float>(packet.sceneTarget.extent.height);
        vp.MinDepth = 0.0f;
        vp.MaxDepth = 1.0f;
        mCmdList->RSSetViewports(1, &vp);

        D3D12_RECT fullScissor{
            0, 0,
            static_cast<LONG>(packet.sceneTarget.extent.width),
            static_cast<LONG>(packet.sceneTarget.extent.height)};
        mCmdList->RSSetScissorRects(1, &fullScissor);

        ID3D12DescriptorHeap* heaps[2] = {
            resourceArena.srvHeap(),
            resourceArena.samplerHeap()};
        mCmdList->SetDescriptorHeaps(2, heaps);

        // Record M3 3D scene draws in strict stage order
        mCmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        Com<ID3D12GraphicsCommandList5> vrsCmdList5;
        const bool applyHardwareVrs =
            mHardwareVrsEnabled &&
            mHardwareVrsShadingRateImage != nullptr &&
            mHardwareVrsTileSize > 0u &&
            (mHardwareVrsImageWidth * mHardwareVrsTileSize >= packet.sceneTarget.extent.width) &&
            (mHardwareVrsImageHeight * mHardwareVrsTileSize >= packet.sceneTarget.extent.height);
        if (applyHardwareVrs && SUCCEEDED(mCmdList->QueryInterface(IID_PPV_ARGS(&vrsCmdList5))) && vrsCmdList5)
        {
            vrsCmdList5->RSSetShadingRateImage(mHardwareVrsShadingRateImage);
            const D3D12_SHADING_RATE_COMBINER combiners[2] = {
                D3D12_SHADING_RATE_COMBINER_PASSTHROUGH,
                D3D12_SHADING_RATE_COMBINER_OVERRIDE
            };
            vrsCmdList5->RSSetShadingRate(D3D12_SHADING_RATE_1X1, combiners);
            ++mHardwareVrsApplications;
        }
        for (const auto& r : resolvedSceneDraws)
        {
            D3D12_RECT sc = fullScissor;
            if (r.cmd->renderState.scissorEnable)
            {
                sc.left = r.cmd->renderState.scissorRect[0];
                sc.top = r.cmd->renderState.scissorRect[1];
                sc.right = r.cmd->renderState.scissorRect[2];
                sc.bottom = r.cmd->renderState.scissorRect[3];
            }
            mCmdList->RSSetScissorRects(1, &sc);

            mCmdList->SetGraphicsRootSignature(r.rootSig.Get());
            mCmdList->SetPipelineState(r.pso.Get());
            mCmdList->SetGraphicsRootConstantBufferView(0, r.cbvAlloc.gpuAddress);
            mCmdList->SetGraphicsRootDescriptorTable(1, r.srvTable.gpuBase);
            mCmdList->SetGraphicsRootDescriptorTable(2, r.sampTable.gpuBase);
            mCmdList->IASetVertexBuffers(0, 1, &r.bufLease.vertexView);
            mCmdList->IASetIndexBuffer(&r.bufLease.indexView);
            mCmdList->DrawIndexedInstanced(
                r.cmd->indexCount, 1, r.cmd->firstIndex, 0, 0);
        }
        if (vrsCmdList5)
        {
            const D3D12_SHADING_RATE_COMBINER resetCombiners[2] = {
                D3D12_SHADING_RATE_COMBINER_PASSTHROUGH,
                D3D12_SHADING_RATE_COMBINER_PASSTHROUGH
            };
            vrsCmdList5->RSSetShadingRate(D3D12_SHADING_RATE_1X1, resetCombiners);
            vrsCmdList5->RSSetShadingRateImage(nullptr);
        }

        // Optional GPU Depth-of-Field Post-Process Pass before UI overlay
        std::uint32_t extraBarriers = 0;
        if (profilePacket.depthOfField.enabled)
        {
            D3D12_RESOURCE_BARRIER preCopy[3]{};
            preCopy[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            preCopy[0].Transition.pResource = mColorTarget.Get();
            preCopy[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            preCopy[0].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            preCopy[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;

            preCopy[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            preCopy[1].Transition.pResource = mPostSourceTex.Get();
            preCopy[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            preCopy[1].Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            preCopy[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;

            preCopy[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            preCopy[2].Transition.pResource = mDepthTarget.Get();
            preCopy[2].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            preCopy[2].Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
            preCopy[2].Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            mCmdList->ResourceBarrier(3, preCopy);

            mCmdList->CopyResource(mPostSourceTex.Get(), mColorTarget.Get());

            D3D12_RESOURCE_BARRIER postCopy[2]{};
            postCopy[0] = preCopy[0];
            postCopy[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
            postCopy[0].Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;

            postCopy[1] = preCopy[1];
            postCopy[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
            postCopy[1].Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            mCmdList->ResourceBarrier(2, postCopy);

            // Unbind DSV while mDepthTarget is bound as SRV (t1)
            mCmdList->OMSetRenderTargets(1, &rtvHandle, FALSE, nullptr);
            mCmdList->RSSetScissorRects(1, &fullScissor);
            mCmdList->SetGraphicsRootSignature(dofRootSig.Get());
            mCmdList->SetPipelineState(dofPso.Get());
            mCmdList->SetGraphicsRootConstantBufferView(0, dofCbv.gpuAddress);
            mCmdList->SetGraphicsRootDescriptorTable(1, dofSrvTable.gpuBase);
            mCmdList->SetGraphicsRootDescriptorTable(2, dofSampTable.gpuBase);
            mCmdList->DrawInstanced(3, 1, 0, 0);

            D3D12_RESOURCE_BARRIER depthBack{};
            depthBack.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            depthBack.Transition.pResource = mDepthTarget.Get();
            depthBack.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            depthBack.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            depthBack.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
            mCmdList->ResourceBarrier(1, &depthBack);
            mCmdList->OMSetRenderTargets(1, &rtvHandle, FALSE, &dsvHandle);
            extraBarriers += 6u;
            outReceipt.dofPostPassExecuted = true;
        }

        // Record 2D UI draws after world/DoF
        for (const auto& r : resolvedUiDraws)
        {
            mCmdList->SetGraphicsRootSignature(r.rootSig.Get());
            mCmdList->SetPipelineState(r.pso.Get());
            mCmdList->SetGraphicsRootDescriptorTable(0, r.srvTable.gpuBase);
            mCmdList->SetGraphicsRootDescriptorTable(1, r.sampTable.gpuBase);

            D3D12_RECT sc = fullScissor;
            if (r.cmd->renderState.scissorEnable)
            {
                sc.left = r.cmd->renderState.scissorRect[0];
                sc.top = r.cmd->renderState.scissorRect[1];
                sc.right = r.cmd->renderState.scissorRect[2];
                sc.bottom = r.cmd->renderState.scissorRect[3];
            }
            mCmdList->RSSetScissorRects(1, &sc);

            D3D12_VERTEX_BUFFER_VIEW uiVbv{};
            uiVbv.BufferLocation = r.vbAlloc.gpuAddress;
            uiVbv.SizeInBytes = static_cast<UINT>(r.vbAlloc.sizeBytes);
            uiVbv.StrideInBytes = sizeof(UiGpuVertex);
            mCmdList->IASetVertexBuffers(0, 1, &uiVbv);
            mCmdList->DrawInstanced(r.expandedVertexCount, 1, 0, 0);
        }

        const std::uint32_t width = packet.sceneTarget.extent.width;
        const std::uint32_t height = packet.sceneTarget.extent.height;
        auto& frameOut = outReceipt.frameReceipt;
        const std::uint64_t pubRevision = profilePacket.publishedOutputRevision != 0
            ? profilePacket.publishedOutputRevision
            : packet.frame.number;

        // Optional direct GPU-to-GPU publication into NativeAssetCache DEFAULT-heap texture
        Com<ID3D12Resource> publishedGpuTex;
        if (profilePacket.publishedOutputAssetId != 0 || enableValidationReadback)
        {
            D3D12_RESOURCE_BARRIER toCopy{};
            toCopy.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            toCopy.Transition.pResource = mColorTarget.Get();
            toCopy.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            toCopy.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            toCopy.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
            mCmdList->ResourceBarrier(1, &toCopy);

            if (profilePacket.publishedOutputAssetId != 0)
            {
                bool reusedTarget = false;
                hr = assetCache.acquireOrCreateGpuPublicationTarget(
                    width,
                    height,
                    SkyTextureFormat::LinearRGBA8,
                    publishedGpuTex,
                    &reusedTarget);
                if (FAILED(hr))
                {
                    mCmdList->Close();
                    return setCheck(NativeFrontendBackendCheck::RenderTargetFailure, hr);
                }
                if (reusedTarget)
                {
                    D3D12_RESOURCE_BARRIER pubToCopy{};
                    pubToCopy.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    pubToCopy.Transition.pResource = publishedGpuTex.Get();
                    pubToCopy.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    pubToCopy.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                    pubToCopy.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
                    mCmdList->ResourceBarrier(1, &pubToCopy);
                    extraBarriers += 1u;
                }
                mCmdList->CopyResource(publishedGpuTex.Get(), mColorTarget.Get());

                D3D12_RESOURCE_BARRIER pubToSrv{};
                pubToSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                pubToSrv.Transition.pResource = publishedGpuTex.Get();
                pubToSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                pubToSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
                pubToSrv.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
                mCmdList->ResourceBarrier(1, &pubToSrv);
                extraBarriers += 1u;
            }

            if (enableValidationReadback)
            {
                D3D12_TEXTURE_COPY_LOCATION srcLoc{};
                srcLoc.pResource = mColorTarget.Get();
                srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                srcLoc.SubresourceIndex = 0;

                D3D12_TEXTURE_COPY_LOCATION dstLoc{};
                dstLoc.pResource = mReadbackBuffer.Get();
                dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                dstLoc.PlacedFootprint.Offset = 0;
                dstLoc.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                dstLoc.PlacedFootprint.Footprint.Width = width;
                dstLoc.PlacedFootprint.Footprint.Height = height;
                dstLoc.PlacedFootprint.Footprint.Depth = 1;
                dstLoc.PlacedFootprint.Footprint.RowPitch = mReadbackRowPitch;

                mCmdList->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
            }

            D3D12_RESOURCE_BARRIER toRt = toCopy;
            toRt.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
            toRt.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
            mCmdList->ResourceBarrier(1, &toRt);
        }

        hr = mCmdList->Close();
        if (FAILED(hr))
            return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);

        ID3D12CommandList* lists[] = {mCmdList.Get()};
        mQueue->ExecuteCommandLists(1, lists);
        hr = mQueue->Signal(mFence.Get(), fenceValue);
        if (FAILED(hr))
            return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);

        if (mFence->GetCompletedValue() < fenceValue)
        {
            hr = mFence->SetEventOnCompletion(fenceValue, mFenceEvent);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, hr);
            ::WaitForSingleObject(mFenceEvent, INFINITE);
        }

        if (autoRetireFrameFence)
        {
            hr = assetCache.retire(fenceValue);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);
            hr = resourceArena.retire(fenceValue);
            if (FAILED(hr))
                return setCheck(NativeFrontendBackendCheck::ArenaExhausted, hr);
        }

        if (enableValidationReadback)
        {
            const UINT64 rbTotalBytes = static_cast<UINT64>(mReadbackRowPitch) * height;
            void* mapped = nullptr;
            const D3D12_RANGE readRange{0, static_cast<SIZE_T>(rbTotalBytes)};
            hr = mReadbackBuffer->Map(0, &readRange, &mapped);
            if (FAILED(hr) || !mapped)
                return setCheck(NativeFrontendBackendCheck::ReadbackFailure, FAILED(hr) ? hr : E_FAIL);

            frameOut.rgba8Readback.resize(static_cast<std::size_t>(width) * height * 4u);
            const auto* srcBytes = static_cast<const std::uint8_t*>(mapped);
            for (std::uint32_t y = 0; y < height; ++y)
            {
                std::memcpy(
                    frameOut.rgba8Readback.data() + static_cast<std::size_t>(y) * width * 4u,
                    srcBytes + static_cast<std::size_t>(y) * mReadbackRowPitch,
                    static_cast<std::size_t>(width) * 4u);
            }
            const D3D12_RANGE emptyRange{0, 0};
            mReadbackBuffer->Unmap(0, &emptyRange);

            if (publishedGpuTex)
            {
                SkyTextureSnapshot publishedSnap{};
                publishedSnap.resource = profilePacket.publishedOutputAssetId;
                publishedSnap.revision = pubRevision;
                publishedSnap.role = SkyTextureRole::Environment;
                publishedSnap.format = SkyTextureFormat::LinearRGBA8;
                publishedSnap.u = SkyTextureWrap::Clamp;
                publishedSnap.v = SkyTextureWrap::Clamp;
                publishedSnap.filter = SkyTextureFilter::Linear;
                publishedSnap.lastMip = 0;
                SkyTextureMip mip0{};
                mip0.width = width;
                mip0.height = height;
                mip0.bytes = frameOut.rgba8Readback;
                publishedSnap.mips = {std::move(mip0)};

                NativeCachedTextureLease pubLease{};
                hr = assetCache.registerGpuRenderedTexture(
                    publishedSnap, publishedGpuTex.Get(), fenceValue, pubLease, &cacheCheck);
                if (FAILED(hr))
                    return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);
                outReceipt.gpuDirectPublished = true;
            }

            const std::uint8_t bgR = static_cast<std::uint8_t>(
                std::clamp(packet.sceneClearColor[0] * 255.0f + 0.5f, 0.0f, 255.0f));
            const std::uint8_t bgG = static_cast<std::uint8_t>(
                std::clamp(packet.sceneClearColor[1] * 255.0f + 0.5f, 0.0f, 255.0f));
            const std::uint8_t bgB = static_cast<std::uint8_t>(
                std::clamp(packet.sceneClearColor[2] * 255.0f + 0.5f, 0.0f, 255.0f));

            double totalLuma = 0.0;
            double totalEdgeDiff = 0.0;
            std::uint64_t edgePairs = 0;

            for (std::uint32_t y = 0; y < height; ++y)
            {
                for (std::uint32_t x = 0; x < width; ++x)
                {
                    const std::size_t idx = (static_cast<std::size_t>(y) * width + x) * 4u;
                    const std::uint8_t r = frameOut.rgba8Readback[idx + 0];
                    const std::uint8_t g = frameOut.rgba8Readback[idx + 1];
                    const std::uint8_t b = frameOut.rgba8Readback[idx + 2];
                    const std::uint8_t a = frameOut.rgba8Readback[idx + 3];

                    const double luma = 0.2126 * r + 0.7152 * g + 0.0722 * b;
                    totalLuma += luma;

                    if (x + 1 < width)
                    {
                        const std::size_t rightIdx = idx + 4u;
                        const double rLuma =
                            0.2126 * frameOut.rgba8Readback[rightIdx + 0] +
                            0.7152 * frameOut.rgba8Readback[rightIdx + 1] +
                            0.0722 * frameOut.rgba8Readback[rightIdx + 2];
                        totalEdgeDiff += std::fabs(luma - rLuma);
                        ++edgePairs;
                    }
                    if (y + 1 < height)
                    {
                        const std::size_t downIdx = idx + static_cast<std::size_t>(width) * 4u;
                        const double dLuma =
                            0.2126 * frameOut.rgba8Readback[downIdx + 0] +
                            0.7152 * frameOut.rgba8Readback[downIdx + 1] +
                            0.0722 * frameOut.rgba8Readback[downIdx + 2];
                        totalEdgeDiff += std::fabs(luma - dLuma);
                        ++edgePairs;
                    }

                    if (a != 255u)
                        ++outReceipt.nonDefaultAlphaPixelCount;

                    const bool differsFromBg =
                        (std::abs(static_cast<int>(r) - static_cast<int>(bgR)) > 3) ||
                        (std::abs(static_cast<int>(g) - static_cast<int>(bgG)) > 3) ||
                        (std::abs(static_cast<int>(b) - static_cast<int>(bgB)) > 3);
                    if (!differsFromBg) continue;

                    bool insideUiScissor = false;
                    for (const auto& ui : packet.uiDraws)
                    {
                        if (ui.renderState.scissorEnable)
                        {
                            const int sx0 = ui.renderState.scissorRect[0];
                            const int sy0 = ui.renderState.scissorRect[1];
                            const int sx1 = ui.renderState.scissorRect[2];
                            const int sy1 = ui.renderState.scissorRect[3];
                            if (static_cast<int>(x) >= sx0 && static_cast<int>(x) < sx1 &&
                                static_cast<int>(y) >= sy0 && static_cast<int>(y) < sy1)
                            {
                                insideUiScissor = true;
                                break;
                            }
                        }
                    }
                    if (insideUiScissor)
                        ++frameOut.uiOverlayPixelCount;
                    else
                        ++frameOut.nonBackgroundScenePixelCount;
                }
            }

            outReceipt.meanLuma = totalLuma / static_cast<double>(width * height);
            outReceipt.edgeVariance = edgePairs > 0
                ? (totalEdgeDiff / static_cast<double>(edgePairs))
                : 0.0;
            const std::size_t centerIdx =
                (static_cast<std::size_t>(height / 2u) * width + (width / 2u)) * 4u;
            outReceipt.centerPixelRgba = {
                frameOut.rgba8Readback[centerIdx + 0],
                frameOut.rgba8Readback[centerIdx + 1],
                frameOut.rgba8Readback[centerIdx + 2],
                frameOut.rgba8Readback[centerIdx + 3]};
        }
        else
        {
            if (publishedGpuTex)
            {
                NativeCachedTextureLease pubLease{};
                hr = assetCache.registerGpuOnlyRenderedTexture(
                    profilePacket.publishedOutputAssetId,
                    pubRevision,
                    width,
                    height,
                    SkyTextureFormat::LinearRGBA8,
                    SkyTextureRole::Environment,
                    SkyTextureWrap::Clamp,
                    SkyTextureWrap::Clamp,
                    SkyTextureFilter::Linear,
                    publishedGpuTex.Get(),
                    fenceValue,
                    pubLease,
                    &cacheCheck);
                if (FAILED(hr))
                    return setCheck(NativeFrontendBackendCheck::AssetCacheFailure, hr);
                outReceipt.gpuDirectPublished = true;
            }
        }

        const auto psoAfter = psoCache.stats();
        const auto shaderAfter = cachedD3DShaderStats();
        const auto assetAfter = assetCache.queryResidency();
        const auto arenaAfter = resourceArena.stats();

        frameOut.frameNumber = packet.frame.number;
        frameOut.fenceValue = fenceValue;
        frameOut.deviceEpoch = mDeviceEpoch;
        frameOut.width = width;
        frameOut.height = height;
        frameOut.sceneDrawCount = static_cast<std::uint32_t>(resolvedSceneDraws.size());
        frameOut.uiDrawCount = static_cast<std::uint32_t>(resolvedUiDraws.size());
        frameOut.uploadedTextureCount = uploadedCount;
        frameOut.barrierTransitionCount =
            ((profilePacket.publishedOutputAssetId != 0 || enableValidationReadback) ? 2u : 0u) +
            uploadedCount + extraBarriers;

        frameOut.psoCacheHitsDelta = psoAfter.graphicsPsoHits - psoBefore.graphicsPsoHits;
        frameOut.psoCacheMissesDelta = psoAfter.graphicsPsoMisses - psoBefore.graphicsPsoMisses;
        frameOut.rootSigHitsDelta = psoAfter.rootSigHits - psoBefore.rootSigHits;
        frameOut.rootSigMissesDelta = psoAfter.rootSigMisses - psoBefore.rootSigMisses;
        frameOut.shaderHitsDelta = shaderAfter.hits - shaderBefore.hits;
        frameOut.shaderMissesDelta = shaderAfter.misses - shaderBefore.misses;

        frameOut.assetTextureHitsDelta = assetAfter.textureHits - assetBefore.textureHits;
        frameOut.assetTextureMissesDelta = assetAfter.textureMisses - assetBefore.textureMisses;
        frameOut.assetBufferHitsDelta = assetAfter.bufferHits - assetBefore.bufferHits;
        frameOut.assetBufferMissesDelta = assetAfter.bufferMisses - assetBefore.bufferMisses;

        frameOut.arenaCbvReusedSlicesDelta =
            arenaAfter.cbvReusedSlices - arenaBefore.cbvReusedSlices;
        frameOut.arenaSrvReusedTablesDelta =
            arenaAfter.srvReusedTables - arenaBefore.srvReusedTables;
        frameOut.arenaUploadReusedSlicesDelta =
            arenaAfter.uploadReusedSlices - arenaBefore.uploadReusedSlices;
        frameOut.renderTargetReallocationsDelta =
            mRenderTargetAllocations - rtAllocsBefore;

        frameOut.glUnexpectedViolations = glTracker.unexpectedViolations() +
            threadNativeGlAuditTracker().unexpectedViolations();
        frameOut.glTotalDependencies = glTracker.totalDependencies() +
            threadNativeGlAuditTracker().totalDependencies();
        if (glScope.validate() != NativeGlIsolationCheck::Ready ||
            frameOut.glUnexpectedViolations != 0)
            return setCheck(NativeFrontendBackendCheck::GlIsolationViolation, E_FAIL);

        stepTemporalHistoryForSceneProfilePass(profilePacket);
        return setCheck(NativeFrontendBackendCheck::Ready, S_OK);
    }

    // Executes auxiliary camera passes (ShadowCascade, ProjectorShadow,
    // ReflectionProbeDefaultFace, ReflectionProbeLocalFace, ImpostorAtlas, PlanarHeroMirror)
    // natively on D3D12 without any GL cubemap FBO or GL atlas, publishes their outputs directly
    // via GPU CopyResource into NativeAssetCache (plus metadata in sourceTextures), and then
    // executes MainScene consuming them.
    HRESULT executeMultiCameraSceneGraph(
        const std::vector<NativeSceneProfilePacket>& auxiliaryPasses,
        const std::vector<Id>& publishedAuxAssetIds,
        const NativeSceneProfilePacket& mainScenePass,
        std::vector<SkyTextureSnapshot>& inOutSourceTextures,
        const std::vector<NativeVertexBufferContract>& sourceBuffers,
        NativeAssetCache& assetCache,
        NativeResourceArena& resourceArena,
        NativePipelineCache& psoCache,
        NativeGlAuditTracker& glTracker,
        NativeMultiCameraGraphReceipt& outGraphReceipt,
        NativeFrontendBackendCheck* outCheck = nullptr,
        bool enableValidationReadback = true)
    {
        outGraphReceipt = {};
        const auto setCheck = [&](NativeFrontendBackendCheck c, HRESULT hr) {
            if (outCheck) *outCheck = c;
            return hr;
        };

        if (auxiliaryPasses.empty() || publishedAuxAssetIds.size() != auxiliaryPasses.size() ||
            mainScenePass.profileKind != NativeCameraProfileKind::MainScene)
        {
            return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);
        }

        NativeSceneProfilePacket wiredMainPass = mainScenePass;

        outGraphReceipt.auxiliaryReceipts.reserve(auxiliaryPasses.size());
        for (std::size_t i = 0; i < auxiliaryPasses.size(); ++i)
        {
            NativeSceneProfilePacket auxPkt = auxiliaryPasses[i];
            if (auxPkt.profileKind == NativeCameraProfileKind::MainScene)
                return setCheck(NativeFrontendBackendCheck::InvalidFramePacket, E_INVALIDARG);

            const Id pubId = publishedAuxAssetIds[i];
            auxPkt.publishedOutputAssetId = pubId;
            const std::uint64_t pubRev = auxPkt.publishedOutputRevision != 0
                ? auxPkt.publishedOutputRevision
                : auxPkt.basePacket.frame.number;

            NativeSceneProfileReceipt auxReceipt{};
            NativeFrontendBackendCheck auxCheck = NativeFrontendBackendCheck::Ready;
            HRESULT hr = executeSceneProfileFrame(
                auxPkt, inOutSourceTextures, sourceBuffers,
                assetCache, resourceArena, psoCache, glTracker,
                auxReceipt, &auxCheck, true, enableValidationReadback);
            if (FAILED(hr))
                return setCheck(auxCheck, hr);

            if (enableValidationReadback && auxReceipt.frameReceipt.nonBackgroundScenePixelCount == 0)
                return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, E_FAIL);
            if (!enableValidationReadback && auxReceipt.frameReceipt.sceneDrawCount == 0)
                return setCheck(NativeFrontendBackendCheck::CommandRecordingFailure, E_FAIL);

            switch (auxPkt.profileKind)
            {
            case NativeCameraProfileKind::ShadowCascade:
                ++outGraphReceipt.shadowCascadePassesExecuted;
                if (pubId != 0 && wiredMainPass.directionalShadowAssetId == 0)
                {
                    wiredMainPass.directionalShadowAssetId = pubId;
                    wiredMainPass.directionalShadowRevision = pubRev;
                }
                break;
            case NativeCameraProfileKind::ProjectorShadow:
                ++outGraphReceipt.projectorShadowPassesExecuted;
                if (pubId != 0 && wiredMainPass.projectorShadowAssetId == 0)
                {
                    wiredMainPass.projectorShadowAssetId = pubId;
                    wiredMainPass.projectorShadowRevision = pubRev;
                }
                break;
            case NativeCameraProfileKind::ReflectionProbeDefaultFace:
                ++outGraphReceipt.defaultProbeFacePassesExecuted;
                if (pubId != 0 && wiredMainPass.defaultProbeAssetId == 0)
                {
                    wiredMainPass.defaultProbeAssetId = pubId;
                    wiredMainPass.defaultProbeRevision = pubRev;
                }
                break;
            case NativeCameraProfileKind::ReflectionProbeLocalFace:
                ++outGraphReceipt.localProbeFacePassesExecuted;
                if (pubId != 0 && wiredMainPass.localProbeAssetId == 0)
                {
                    wiredMainPass.localProbeAssetId = pubId;
                    wiredMainPass.localProbeRevision = pubRev;
                }
                break;
            case NativeCameraProfileKind::ImpostorAtlas:
                ++outGraphReceipt.impostorAtlasPassesExecuted;
                if (pubId != 0 && wiredMainPass.impostorAtlasAssetId == 0)
                {
                    wiredMainPass.impostorAtlasAssetId = pubId;
                    wiredMainPass.impostorAtlasRevision = pubRev;
                }
                break;
            case NativeCameraProfileKind::PlanarHeroMirror:
                ++outGraphReceipt.planarMirrorPassesExecuted;
                if (pubId != 0 && wiredMainPass.planarMirror.enabled &&
                    (wiredMainPass.planarMirror.mirrorTextureAssetId == 0 ||
                     wiredMainPass.planarMirror.mirrorTextureAssetId == pubId))
                {
                    wiredMainPass.planarMirror.mirrorTextureAssetId = pubId;
                    wiredMainPass.planarMirror.mirrorTextureRevision = pubRev;
                }
                break;
            default:
                break;
            }

            if (pubId != 0)
            {
                for (auto& draw : wiredMainPass.basePacket.sceneDraws)
                {
                    for (unsigned s = 0; s < draw.material.slotCount; ++s)
                    {
                        if (draw.material.slots[s].assetId == pubId)
                            draw.material.slots[s].contentRevision = pubRev;
                    }
                }
            }

            outGraphReceipt.totalAuxiliaryScenePixels +=
                auxReceipt.frameReceipt.nonBackgroundScenePixelCount;
            outGraphReceipt.glUnexpectedViolations += auxReceipt.frameReceipt.glUnexpectedViolations;
            outGraphReceipt.glTotalDependencies += auxReceipt.frameReceipt.glTotalDependencies;

            if (pubId != 0)
            {
                SkyTextureSnapshot publishedSnap{};
                publishedSnap.resource = pubId;
                publishedSnap.revision = pubRev;
                publishedSnap.role = SkyTextureRole::Environment;
                publishedSnap.format = SkyTextureFormat::LinearRGBA8;
                publishedSnap.u = SkyTextureWrap::Clamp;
                publishedSnap.v = SkyTextureWrap::Clamp;
                publishedSnap.filter = SkyTextureFilter::Linear;
                publishedSnap.lastMip = 0;
                if (enableValidationReadback)
                {
                    SkyTextureMip mip0{};
                    mip0.width = auxReceipt.frameReceipt.width;
                    mip0.height = auxReceipt.frameReceipt.height;
                    mip0.bytes = auxReceipt.frameReceipt.rgba8Readback;
                    publishedSnap.mips = {std::move(mip0)};
                }

                bool replaced = false;
                for (auto& existing : inOutSourceTextures)
                {
                    if (existing.resource == pubId)
                    {
                        existing = publishedSnap;
                        replaced = true;
                        break;
                    }
                }
                if (!replaced)
                    inOutSourceTextures.push_back(publishedSnap);

                ++outGraphReceipt.publishedAuxiliaryTextures;
                if (auxReceipt.gpuDirectPublished)
                    ++outGraphReceipt.gpuDirectPublishedTextures;
            }

            outGraphReceipt.auxiliaryReceipts.push_back(std::move(auxReceipt));
        }

        NativeFrontendBackendCheck mainCheck = NativeFrontendBackendCheck::Ready;
        HRESULT hr = executeSceneProfileFrame(
            wiredMainPass, inOutSourceTextures, sourceBuffers,
            assetCache, resourceArena, psoCache, glTracker,
            outGraphReceipt.mainSceneReceipt, &mainCheck, true, enableValidationReadback);
        if (FAILED(hr))
            return setCheck(mainCheck, hr);

        outGraphReceipt.glUnexpectedViolations +=
            outGraphReceipt.mainSceneReceipt.frameReceipt.glUnexpectedViolations;
        outGraphReceipt.glTotalDependencies +=
            outGraphReceipt.mainSceneReceipt.frameReceipt.glTotalDependencies;

        return setCheck(NativeFrontendBackendCheck::Ready, S_OK);
    }
};
}

#include "firedodo_native_continuous_world.h"
