// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_pipelines.cpp
 * @brief Native D3D12 PSO builders, bindless sampler/impostor/fallback SRV helpers (M2g).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_pipelines_internal.h"
#include "firedodo_d3d12_pso_library_internal.h"
#include "firedodo_d3d12_texture_slab_allocator_internal.h"
#include "firedodo_d3d12_arenas_internal.h"
#include "firedodo_d3d12_csm_indirect_internal.h"
#include "firedodo_d3d12_caps_internal.h"
#include "firedodo_d3d12_brdf_lut.h"
#include "firedodo_native_csm_shader_probe.h"
#include "llerror.h"

extern thread_local FiredodoNativeCsmShaderProbe tCsmShaderProbe;

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace firedodo_d3d12_csm_indirect
{
    using PfnCsmLoadOrCreateComputePso = HRESULT(*)(
        ID3D12Device*,
        const wchar_t*,
        const D3D12_COMPUTE_PIPELINE_STATE_DESC&,
        ID3D12PipelineState**) noexcept;
    void setCsmIndirectComputePsoFactory(PfnCsmLoadOrCreateComputePso fn) noexcept;
}

extern bool firedodoCompileD3D12HlslBytecode(
    ID3D12Device* device,
    const char* virtualName,
    const char* hlslSource,
    std::size_t hlslLength,
    const char* entryPoint,
    const char* targetStage,
    bool preferSm66Dxil,
    std::vector<std::uint8_t>& outBytecode) noexcept;
extern bool firedodoSupportsD3D12Sm66Bindless(ID3D12Device* dev) noexcept;
extern bool firedodoCompileD3D12Sm66BindlessBytecode(
    ID3D12Device* dev,
    const char* cacheTag,
    const char* hlslSrc,
    std::size_t hlslLen,
    const char* entryPoint,
    const char* targetProfile,
    const D3D_SHADER_MACRO* defines,
    std::vector<std::uint8_t>& outBytecode,
    std::string* outError = nullptr) noexcept;
extern std::string firedodoBuildSpecializedLitMeshPsHlsl(
    std::uint32_t specializedKind,
    bool alphaMaskDiscard,
    bool pbrEmissiveRgb);
extern const char* firedodoGetNativeCutover3DAndSkyHlsl() noexcept;
extern const char* firedodoGetFallbackUiBatchHlsl() noexcept;
extern const char* firedodoGetBindlessCutover3DAndSkyHlsl() noexcept;
extern const char* firedodoGetBindlessSpecializedLitMeshPsHlsl(std::uint32_t specKind) noexcept;
extern const char* firedodoGetGpuSkinningComputeHlsl() noexcept;
extern const char* firedodoGetSkinnedTangentComputeHlsl() noexcept;
extern const char* firedodoGetDepthThinGBufferVelocityPrepassHlsl() noexcept;
extern const char* firedodoGetHiZPyramidAndPredicationComputeHlsl() noexcept;
extern const char* firedodoGetBindlessPrepassHlsl() noexcept;
extern const char* firedodoGetPersistentSceneScatterComputeHlsl() noexcept;
extern const char* firedodoGetBindlessIndirectCullComputeHlsl() noexcept;
extern const char* firedodoGetBindlessCsmIndirectComputeHlsl() noexcept;
extern const char* firedodoGetAvatarImpostorAtlasHlsl() noexcept;

namespace firedodo_d3d12_cutover
{
    bool compileDirectNativeHlslCached(
        const char* shaderTag,
        const char* hlslSource,
        const char* entryPoint,
        const char* targetProfile,
        std::vector<std::uint8_t>& outBytecode) noexcept
    {
        if (!shaderTag || !hlslSource || !entryPoint || !targetProfile) return false;
        const std::string srcStr(hlslSource);
        if (FiredodoD3D12ShaderCompiler::instance().compileOrGetCached(
                shaderTag,
                entryPoint,
                targetProfile,
                srcStr,
                0xD3D12FC02ull,
                outBytecode) &&
            outBytecode.size() > 32u)
        {
            return true;
        }
        return false;
    }

    void updateDirectNativeShadowSrvLocked(
        FiredodoD3D12NativeCutoverState& st) noexcept
    {
        if (!st.directPresentDevice || !st.directPresentSrvMasterHeap)
        {
            return;
        }
        D3D12_SHADER_RESOURCE_VIEW_DESC shadowSrvDesc = {};
        shadowSrvDesc.Format = DXGI_FORMAT_R32_FLOAT;
        shadowSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        shadowSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        shadowSrvDesc.Texture2DArray.MostDetailedMip = 0u;
        shadowSrvDesc.Texture2DArray.MipLevels = 1u;
        shadowSrvDesc.Texture2DArray.FirstArraySlice = 0u;
        shadowSrvDesc.Texture2DArray.ArraySize = kDirectNativeCsmCascadeCount;
        shadowSrvDesc.Texture2DArray.PlaneSlice = 0u;
        shadowSrvDesc.Texture2DArray.ResourceMinLODClamp = 0.0f;
        D3D12_CPU_DESCRIPTOR_HANDLE cpuSrv5 = st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
        cpuSrv5.ptr += static_cast<SIZE_T>(kDirectNativeShadowSrvSlot) * st.directPresentSrvDescriptorSize;
        st.directPresentDevice->CreateShaderResourceView(
            st.directPresentShadowDepthD3D12, &shadowSrvDesc, cpuSrv5);
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeShadowSrvSlot);
    }


    void deferReleasePsoLocked(
        FiredodoD3D12NativeCutoverState& st,
        ID3D12PipelineState*& pso) noexcept
    {
        if (!pso)
        {
            return;
        }
        try
        {
            st.deferredReleaseQueue.push_back(
                {pso, st.directPresentFenceValue + 1u, 0u, 0u});
            pso = nullptr;
            return;
        }
        catch (...)
        {
        }
        pso->Release();
        pso = nullptr;
    }


    void writeDirectNativeBindlessSamplerBank(
        ID3D12Device* dev,
        ID3D12DescriptorHeap* heap,
        U32 bankIdx,
        float dlssMipBias) noexcept
    {
        if (!dev || !heap) return;
        const U32 sampStride = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        const D3D12_CPU_DESCRIPTOR_HANDLE sampStart = heap->GetCPUDescriptorHandleForHeapStart();
        const U32 base = (bankIdx % kDirectNativeSamplerBankCount) * kDirectNativeSamplerBankDescriptors;
        auto sampHandle = [&](U32 localIdx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
            D3D12_CPU_DESCRIPTOR_HANDLE h = sampStart;
            h.ptr += static_cast<SIZE_T>(base + localIdx) * sampStride;
            return h;
        };

        D3D12_SAMPLER_DESC s = {};
        s.MipLODBias = dlssMipBias;
        s.MinLOD = 0.0f;
        s.MaxLOD = D3D12_FLOAT32_MAX;
        s.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;

        // [0] Aniso16x Wrap (world materials — DLSS negative MipLODBias active)
        s.Filter = D3D12_FILTER_ANISOTROPIC;
        s.MaxAnisotropy = 16u;
        s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        dev->CreateSampler(&s, sampHandle(0u));

        // [1] Linear Clamp (world materials — DLSS negative MipLODBias active)
        s.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        s.MaxAnisotropy = 1u;
        s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        dev->CreateSampler(&s, sampHandle(1u));

        // [2] Linear Wrap (world materials — DLSS negative MipLODBias active)
        s.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        s.MaxAnisotropy = 1u;
        s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        dev->CreateSampler(&s, sampHandle(2u));

        // [3] Aniso16x Mirror (world materials — DLSS negative MipLODBias active)
        s.Filter = D3D12_FILTER_ANISOTROPIC;
        s.MaxAnisotropy = 16u;
        s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
        dev->CreateSampler(&s, sampHandle(3u));

        // [4] Aniso16x Clamp (world materials — DLSS negative MipLODBias active)
        s.Filter = D3D12_FILTER_ANISOTROPIC;
        s.MaxAnisotropy = 16u;
        s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        dev->CreateSampler(&s, sampHandle(4u));

        // Unbiased utility samplers [5..15] (MipLODBias = 0.0f)
        s.MipLODBias = 0.0f;

        // [5] Point Clamp
        s.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
        s.MaxAnisotropy = 1u;
        s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        dev->CreateSampler(&s, sampHandle(5u));

        // [6] Comparison Linear Clamp LESS_EQUAL (CSM shadow map)
        D3D12_SAMPLER_DESC cmpS = s;
        cmpS.Filter = D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        cmpS.AddressU = cmpS.AddressV = cmpS.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        cmpS.ComparisonFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
        cmpS.BorderColor[0] = cmpS.BorderColor[1] = cmpS.BorderColor[2] = cmpS.BorderColor[3] = 1.0f;
        dev->CreateSampler(&cmpS, sampHandle(6u));

        // [7] Point Wrap
        s.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
        s.MaxAnisotropy = 1u;
        s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        dev->CreateSampler(&s, sampHandle(7u));

        // [8] sClampUnbiased: Linear Clamp with MipLODBias = 0.0f for IBL/LUT/sky/post lookups
        s.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        s.MaxAnisotropy = 1u;
        s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        s.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
        dev->CreateSampler(&s, sampHandle(kDirectNativeSamplerSlotClampUnbiased));

        // [9..13] Unbiased (MipLODBias = 0.0f) mirrors of world-material samplers [0..4] for Prepass normal/ORM
        // maps so DLSS/FSR negative texture bias never oversharpens normal maps into distant specular shimmer.
        s.MipLODBias = 0.0f;
        s.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
        s.Filter = D3D12_FILTER_ANISOTROPIC;
        s.MaxAnisotropy = 16u;
        s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        dev->CreateSampler(&s, sampHandle(9u));

        s.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        s.MaxAnisotropy = 1u;
        s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        dev->CreateSampler(&s, sampHandle(10u));

        s.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        s.MaxAnisotropy = 1u;
        s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        dev->CreateSampler(&s, sampHandle(11u));

        s.Filter = D3D12_FILTER_ANISOTROPIC;
        s.MaxAnisotropy = 16u;
        s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
        dev->CreateSampler(&s, sampHandle(12u));

        s.Filter = D3D12_FILTER_ANISOTROPIC;
        s.MaxAnisotropy = 16u;
        s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        dev->CreateSampler(&s, sampHandle(13u));

        // [14..15] Valid unbiased Linear Clamp padding so every descriptor in the 48-slot heap is initialized
        s.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        s.MaxAnisotropy = 1u;
        s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        for (U32 padIdx = 14u; padIdx < kDirectNativeSamplerBankDescriptors; ++padIdx)
        {
            dev->CreateSampler(&s, sampHandle(padIdx));
        }
    }

    bool ensureDirectNativeImpostorAtlasResourcesLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 requiredSlices,
        ID3D12GraphicsCommandList* copyCmdList) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || !st.directPresentSrvMasterHeap) return false;
        auto& ng = nextGenState();

        const U32 clampedReq = std::clamp<U32>(requiredSlices, 1u, kFiredodoAvatarImpostorAtlasSlices);
        const U32 targetSlices = firedodoImpostorAtlasGrowingEnabled()
            ? clampedReq
            : kFiredodoAvatarImpostorAtlasSlices;

        const D3D12_RESOURCE_STATES srvStates =
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

        auto bindAtlasSrvs = [&]() noexcept {
            const U32 boundSlices = std::clamp<U32>(
                ng.impostorAtlasAllocatedSlices, 1u, kFiredodoAvatarImpostorAtlasSlices);
            D3D12_SHADER_RESOURCE_VIEW_DESC albSrv = {};
            albSrv.Format = kFiredodoAvatarImpostorAlbedoSrvFormat;
            albSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
            albSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            albSrv.Texture2DArray.MostDetailedMip = 0u;
            albSrv.Texture2DArray.MipLevels = 1u;
            albSrv.Texture2DArray.FirstArraySlice = 0u;
            albSrv.Texture2DArray.ArraySize = boundSlices;

            D3D12_SHADER_RESOURCE_VIEW_DESC nrmSrv = albSrv;
            nrmSrv.Format = kFiredodoAvatarImpostorNormalFormat;

            D3D12_CPU_DESCRIPTOR_HANDLE hAlb =
                st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
            hAlb.ptr += static_cast<SIZE_T>(kDirectNativeImpostorAlbedoAtlasSrvSlot) *
                        st.directPresentSrvDescriptorSize;
            dev->CreateShaderResourceView(ng.impostorAlbedoAtlasD3D12, &albSrv, hAlb);
            firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeImpostorAlbedoAtlasSrvSlot);

            D3D12_CPU_DESCRIPTOR_HANDLE hNrm =
                st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
            hNrm.ptr += static_cast<SIZE_T>(kDirectNativeImpostorNormalAtlasSrvSlot) *
                        st.directPresentSrvDescriptorSize;
            dev->CreateShaderResourceView(ng.impostorNormalAtlasD3D12, &nrmSrv, hNrm);
            firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeImpostorNormalAtlasSrvSlot);
            ng.impostorAtlasSrvsBound = true;
        };

        const bool hasAllResources =
            ng.impostorAlbedoAtlasD3D12 &&
            ng.impostorNormalAtlasD3D12 &&
            ng.impostorBakeScratchAlbedoD3D12 &&
            ng.impostorBakeScratchNormalD3D12 &&
            ng.impostorBakeDepthD3D12 &&
            ng.impostorBakeRtvHeap &&
            ng.impostorBakeDsvHeap &&
            ng.impostorAtlasAllocatedSlices > 0u;

        if (hasAllResources && ng.impostorAtlasAllocatedSlices >= targetSlices)
        {
            if (!ng.impostorAtlasSrvsBound)
            {
                bindAtlasSrvs();
            }
            return true;
        }

        D3D12_HEAP_PROPERTIES defaultHeap = {};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        defaultHeap.CreationNodeMask = 1u;
        defaultHeap.VisibleNodeMask = 1u;

        // Round 112 + Round 123 (Granskning 3.1 + 3.5): Grow the Texture2DArray slice-by-slice.
        // When tiled (CreateReservedResource + per-slice 64 MiB ID3D12Heap), growth maps ONLY
        // new slices via UpdateTileMappings with ZERO CopyTextureRegion copies, ZERO 2x VRAM peak,
        // and ZERO old-atlas fence retirement. Non-tiled GPUs fall back cleanly to committed copy.
        if (hasAllResources && ng.impostorAtlasAllocatedSlices < targetSlices)
        {
            const U32 oldSlices = ng.impostorAtlasAllocatedSlices;
            const U64 frameSerialNow = st.directPresentFrameSerial;
            if (firedodo_d3d12_tiled_impostor_atlas::shouldBackoffImpostorAtlasGrowth(
                    frameSerialNow, ng.impostorAtlasGrowFailBackoffUntilFrame))
            {
                if (!ng.impostorAtlasSrvsBound)
                {
                    bindAtlasSrvs();
                }
                return true;
            }

            constexpr U64 kScratchTotalBytes =
                static_cast<U64>(kFiredodoAvatarImpostorTileWidth) *
                kFiredodoAvatarImpostorTileHeight * 12ull;
            const auto growStart = std::chrono::steady_clock::now();

            auto noteGrowFailure = [&](const char* modeTag) noexcept {
                firedodo_d3d12_tiled_impostor_atlas::sTiledImpostorAtlasTelemetry.growFailCount.fetch_add(
                    1u, std::memory_order_relaxed);
                ng.impostorAtlasGrowFailBackoffUntilFrame =
                    frameSerialNow + firedodo_d3d12_tiled_impostor_atlas::kGrowFailBackoffFrames;
                if (ng.impostorAtlasGrowFailLastLogFrame == 0u ||
                    frameSerialNow >= ng.impostorAtlasGrowFailLastLogFrame +
                        firedodo_d3d12_tiled_impostor_atlas::kGrowFailLogIntervalFrames)
                {
                    ng.impostorAtlasGrowFailLastLogFrame = frameSerialNow;
                    LL_WARNS("Firedodo") << "[D3D12ImpostorAtlas] grow failed (" << modeTag << ") slices "
                                         << oldSlices << " -> " << targetSlices
                                         << " backoffFrames="
                                         << firedodo_d3d12_tiled_impostor_atlas::kGrowFailBackoffFrames
                                         << LL_ENDL;
                }
            };

            if (ng.impostorAtlasIsTiled && st.directPresentQueue != nullptr)
            {
                bool allSlicesMapped = true;
                U32 mappedUpTo = oldSlices;
                for (U32 slice = oldSlices; slice < targetSlices; ++slice)
                {
                    ID3D12Heap* albHeap = nullptr;
                    ID3D12Heap* nrmHeap = nullptr;
                    if (!firedodo_d3d12_tiled_impostor_atlas::mapImpostorAtlasSliceHeap(
                            dev, st.directPresentQueue, ng.impostorAlbedoAtlasD3D12,
                            slice, ng.impostorAtlasAlbedoLayout,
                            &setD3D12PageableResidencyPriorityHigh,
                            L"Firedodo_ImpostorAlbedoSliceHeap", &albHeap) ||
                        !firedodo_d3d12_tiled_impostor_atlas::mapImpostorAtlasSliceHeap(
                            dev, st.directPresentQueue, ng.impostorNormalAtlasD3D12,
                            slice, ng.impostorAtlasNormalLayout,
                            &setD3D12PageableResidencyPriorityHigh,
                            L"Firedodo_ImpostorNormalSliceHeap", &nrmHeap))
                    {
                        if (albHeap)
                        {
                            firedodo_d3d12_tiled_impostor_atlas::unmapImpostorAtlasSlice(
                                st.directPresentQueue, ng.impostorAlbedoAtlasD3D12,
                                slice, ng.impostorAtlasAlbedoLayout);
                            albHeap->Release();
                        }
                        if (nrmHeap)
                        {
                            firedodo_d3d12_tiled_impostor_atlas::unmapImpostorAtlasSlice(
                                st.directPresentQueue, ng.impostorNormalAtlasD3D12,
                                slice, ng.impostorAtlasNormalLayout);
                            nrmHeap->Release();
                        }
                        allSlicesMapped = false;
                        break;
                    }
                    ng.impostorAlbedoSliceHeaps[slice] = albHeap;
                    ng.impostorNormalSliceHeaps[slice] = nrmHeap;
                    mappedUpTo = slice + 1u;
                }

                if (mappedUpTo > oldSlices)
                {
                    ng.impostorAtlasAllocatedSlices = mappedUpTo;
                    ng.impostorAtlasInSrvState = true;
                    ng.impostorAtlasSrvsBound = false;
                    bindAtlasSrvs();

                    const U64 growMicros = static_cast<U64>(
                        std::chrono::duration_cast<std::chrono::microseconds>(
                            std::chrono::steady_clock::now() - growStart).count());
                    const U64 peakBytes =
                        firedodo_d3d12_tiled_impostor_atlas::computeImpostorAtlasGrowthPeakBytes(
                            true, kFiredodoAvatarImpostorAtlasWidth, kFiredodoAvatarImpostorAtlasHeight,
                            oldSlices, mappedUpTo, kScratchTotalBytes);
                    firedodo_d3d12_tiled_impostor_atlas::recordGrowTelemetry(peakBytes, growMicros);
                    const U64 newTotalMiB = peakBytes / (1024ull * 1024ull);
                    LL_INFOS("Firedodo") << "[D3D12ImpostorAtlas] grew slices "
                                         << oldSlices << " -> " << mappedUpTo
                                         << " totalMiB=" << newTotalMiB
                                         << " tiled=1 ms=" << (static_cast<double>(growMicros) * 0.001)
                                         << " peakMiB=" << newTotalMiB << LL_ENDL;
                }
                if (!allSlicesMapped)
                {
                    noteGrowFailure("tiled");
                }
                else
                {
                    ng.impostorAtlasGrowFailBackoffUntilFrame = 0u;
                }
                if (!ng.impostorAtlasSrvsBound)
                {
                    bindAtlasSrvs();
                }
                return true;
            }

            const D3D12_RESOURCE_STATES initialGrowState =
                copyCmdList ? D3D12_RESOURCE_STATE_COPY_DEST : srvStates;

            D3D12_RESOURCE_DESC albDesc = {};
            albDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            albDesc.Width = kFiredodoAvatarImpostorAtlasWidth;
            albDesc.Height = kFiredodoAvatarImpostorAtlasHeight;
            albDesc.DepthOrArraySize = static_cast<UINT16>(targetSlices);
            albDesc.MipLevels = 1;
            albDesc.Format = kFiredodoAvatarImpostorAlbedoResourceFormat;
            albDesc.SampleDesc.Count = 1u;
            albDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            albDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

            D3D12_RESOURCE_DESC nrmDesc = albDesc;
            nrmDesc.Format = kFiredodoAvatarImpostorNormalFormat;

            ID3D12Resource* newAlb = nullptr;
            ID3D12Resource* newNrm = nullptr;
            if (FAILED(dev->CreateCommittedResource(
                    &defaultHeap, D3D12_HEAP_FLAG_NONE, &albDesc, initialGrowState, nullptr,
                    __uuidof(ID3D12Resource), reinterpret_cast<void**>(&newAlb))) ||
                !newAlb ||
                FAILED(dev->CreateCommittedResource(
                    &defaultHeap, D3D12_HEAP_FLAG_NONE, &nrmDesc, initialGrowState, nullptr,
                    __uuidof(ID3D12Resource), reinterpret_cast<void**>(&newNrm))) ||
                !newNrm)
            {
                if (newNrm) newNrm->Release();
                if (newAlb) newAlb->Release();
                noteGrowFailure("committed");
                if (!ng.impostorAtlasSrvsBound)
                {
                    bindAtlasSrvs();
                }
                return true;
            }

            (void)newAlb->SetName(L"Firedodo_ImpostorAlbedoAtlas");
            setD3D12PageableResidencyPriorityHigh(dev, newAlb);
            (void)newNrm->SetName(L"Firedodo_ImpostorNormalAtlas");
            setD3D12PageableResidencyPriorityHigh(dev, newNrm);

            ID3D12Resource* const oldAlb = ng.impostorAlbedoAtlasD3D12;
            ID3D12Resource* const oldNrm = ng.impostorNormalAtlasD3D12;

            if (copyCmdList)
            {
                D3D12_RESOURCE_BARRIER oldToCopy[2] = {};
                oldToCopy[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                oldToCopy[0].Transition.pResource = oldAlb;
                oldToCopy[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                oldToCopy[0].Transition.StateBefore = srvStates;
                oldToCopy[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
                oldToCopy[1] = oldToCopy[0];
                oldToCopy[1].Transition.pResource = oldNrm;
                copyCmdList->ResourceBarrier(2u, oldToCopy);

                for (U32 slice = 0u; slice < oldSlices; ++slice)
                {
                    D3D12_TEXTURE_COPY_LOCATION srcAlb = {};
                    srcAlb.pResource = oldAlb;
                    srcAlb.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                    srcAlb.SubresourceIndex = slice;
                    D3D12_TEXTURE_COPY_LOCATION dstAlb = {};
                    dstAlb.pResource = newAlb;
                    dstAlb.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                    dstAlb.SubresourceIndex = slice;
                    copyCmdList->CopyTextureRegion(&dstAlb, 0u, 0u, 0u, &srcAlb, nullptr);

                    D3D12_TEXTURE_COPY_LOCATION srcNrm = {};
                    srcNrm.pResource = oldNrm;
                    srcNrm.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                    srcNrm.SubresourceIndex = slice;
                    D3D12_TEXTURE_COPY_LOCATION dstNrm = {};
                    dstNrm.pResource = newNrm;
                    dstNrm.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                    dstNrm.SubresourceIndex = slice;
                    copyCmdList->CopyTextureRegion(&dstNrm, 0u, 0u, 0u, &srcNrm, nullptr);
                }

                D3D12_RESOURCE_BARRIER newToSrv[2] = {};
                newToSrv[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                newToSrv[0].Transition.pResource = newAlb;
                newToSrv[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                newToSrv[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
                newToSrv[0].Transition.StateAfter = srvStates;
                newToSrv[1] = newToSrv[0];
                newToSrv[1].Transition.pResource = newNrm;
                copyCmdList->ResourceBarrier(2u, newToSrv);
            }
            else
            {
                firedodoCoreResetAllImpostorSlotEpochs();
            }

            const U64 retireFence = st.directPresentFenceValue + 1u;
            const U64 oldAtlasBytes =
                static_cast<U64>(kFiredodoAvatarImpostorAtlasWidth) *
                kFiredodoAvatarImpostorAtlasHeight *
                static_cast<U64>(oldSlices) * 4u;
            auto retireOldAtlas = [&](IUnknown* obj) noexcept {
                if (!obj) return;
                try
                {
                    st.deferredReleaseQueue.push_back({obj, retireFence, oldAtlasBytes, 0u});
                    sFas19Telemetry.deferredFenceRetirementsQueuedTotal.fetch_add(
                        1u, std::memory_order_relaxed);
                }
                catch (...)
                {
                    if (!firedodoDeferReleaseD3D12ObjectOnNativeFence(obj, oldAtlasBytes))
                    {
                        obj->Release();
                    }
                }
            };
            retireOldAtlas(oldNrm);
            retireOldAtlas(oldAlb);

            ng.impostorAlbedoAtlasD3D12 = newAlb;
            ng.impostorNormalAtlasD3D12 = newNrm;
            ng.impostorAtlasAllocatedSlices = targetSlices;
            ng.impostorAtlasGrowFailBackoffUntilFrame = 0u;
            ng.impostorAtlasInSrvState = true;
            ng.impostorAtlasSrvsBound = false;
            bindAtlasSrvs();

            const U64 growMicros = static_cast<U64>(
                std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::steady_clock::now() - growStart).count());
            const U64 peakBytes =
                firedodo_d3d12_tiled_impostor_atlas::computeImpostorAtlasGrowthPeakBytes(
                    false, kFiredodoAvatarImpostorAtlasWidth, kFiredodoAvatarImpostorAtlasHeight,
                    oldSlices, targetSlices, kScratchTotalBytes);
            firedodo_d3d12_tiled_impostor_atlas::recordGrowTelemetry(peakBytes, growMicros);
            const U64 newTotalMiB =
                (static_cast<U64>(kFiredodoAvatarImpostorAtlasWidth) *
                 kFiredodoAvatarImpostorAtlasHeight *
                 static_cast<U64>(targetSlices) * 8u +
                 kScratchTotalBytes) / (1024ull * 1024ull);
            LL_INFOS("Firedodo") << "[D3D12ImpostorAtlas] grew slices "
                                 << oldSlices << " -> " << targetSlices
                                 << " totalMiB=" << newTotalMiB
                                 << " tiled=0 ms=" << (static_cast<double>(growMicros) * 0.001)
                                 << " peakMiB=" << (peakBytes / (1024ull * 1024ull)) << LL_ENDL;
            return true;
        }

        auto releaseImpostorPartial = [&]() noexcept {
            if (ng.impostorBakeDsvHeap) { ng.impostorBakeDsvHeap->Release(); ng.impostorBakeDsvHeap = nullptr; }
            if (ng.impostorBakeRtvHeap) { ng.impostorBakeRtvHeap->Release(); ng.impostorBakeRtvHeap = nullptr; }
            ng.impostorBakeRtvStride = 0u;
            if (ng.impostorBakeDepthD3D12) { ng.impostorBakeDepthD3D12->Release(); ng.impostorBakeDepthD3D12 = nullptr; }
            if (ng.impostorBakeScratchNormalD3D12) { ng.impostorBakeScratchNormalD3D12->Release(); ng.impostorBakeScratchNormalD3D12 = nullptr; }
            if (ng.impostorBakeScratchAlbedoD3D12) { ng.impostorBakeScratchAlbedoD3D12->Release(); ng.impostorBakeScratchAlbedoD3D12 = nullptr; }
            if (ng.impostorNormalAtlasD3D12) { ng.impostorNormalAtlasD3D12->Release(); ng.impostorNormalAtlasD3D12 = nullptr; }
            if (ng.impostorAlbedoAtlasD3D12) { ng.impostorAlbedoAtlasD3D12->Release(); ng.impostorAlbedoAtlasD3D12 = nullptr; }
            for (auto*& h : ng.impostorNormalSliceHeaps)
            {
                if (h) { h->Release(); h = nullptr; }
            }
            for (auto*& h : ng.impostorAlbedoSliceHeaps)
            {
                if (h) { h->Release(); h = nullptr; }
            }
            ng.impostorAtlasAlbedoLayout = {};
            ng.impostorAtlasNormalLayout = {};
            ng.impostorAtlasIsTiled = false;
            firedodo_d3d12_tiled_impostor_atlas::sTiledImpostorAtlasTelemetry.tiledActive.store(
                0u, std::memory_order_relaxed);
            ng.impostorAtlasAllocatedSlices = 0u;
            ng.impostorAtlasInSrvState = false;
            ng.impostorAtlasSrvsBound = false;
            firedodoCoreResetAllImpostorSlotEpochs();
        };
        releaseImpostorPartial();

        // Round 123 (Granskning 3.1 + 3.5): Prefer a virtual 16-slice CreateReservedResource atlas
        // backed by per-slice 64 MiB ID3D12Heap chunks via UpdateTileMappings (zero copy, zero 2x
        // growth peak, zero old-atlas fence retirement). Fall back to committed Texture2DArray on
        // Tier-0 GPUs or when FIREDODO_D3D12_TILED_IMPOSTOR_ATLAS=0.
        bool createdTiledAtlas = false;
        const auto d3dCaps = firedodo_d3d12_caps::queryD3D12CapsForDevice(dev);
        if (st.directPresentQueue != nullptr &&
            firedodo_d3d12_tiled_impostor_atlas::isTiledImpostorAtlasEnvEnabled(d3dCaps.tiledResourcesTier))
        {
            ID3D12Resource* resAlb = nullptr;
            ID3D12Resource* resNrm = nullptr;
            firedodo_d3d12_tiled_impostor_atlas::TiledImpostorSliceLayout albLayout{};
            firedodo_d3d12_tiled_impostor_atlas::TiledImpostorSliceLayout nrmLayout{};
            if (firedodo_d3d12_tiled_impostor_atlas::createReservedImpostorAtlasTexture(
                    dev,
                    kFiredodoAvatarImpostorAtlasWidth,
                    kFiredodoAvatarImpostorAtlasHeight,
                    kFiredodoAvatarImpostorAtlasSlices,
                    kFiredodoAvatarImpostorAlbedoResourceFormat,
                    srvStates,
                    L"Firedodo_ImpostorAlbedoAtlas",
                    &resAlb,
                    albLayout) &&
                firedodo_d3d12_tiled_impostor_atlas::createReservedImpostorAtlasTexture(
                    dev,
                    kFiredodoAvatarImpostorAtlasWidth,
                    kFiredodoAvatarImpostorAtlasHeight,
                    kFiredodoAvatarImpostorAtlasSlices,
                    kFiredodoAvatarImpostorNormalFormat,
                    srvStates,
                    L"Firedodo_ImpostorNormalAtlas",
                    &resNrm,
                    nrmLayout))
            {
                bool mappedOk = true;
                for (U32 slice = 0u; slice < targetSlices; ++slice)
                {
                    ID3D12Heap* albHeap = nullptr;
                    ID3D12Heap* nrmHeap = nullptr;
                    if (!firedodo_d3d12_tiled_impostor_atlas::mapImpostorAtlasSliceHeap(
                            dev, st.directPresentQueue, resAlb, slice, albLayout,
                            &setD3D12PageableResidencyPriorityHigh,
                            L"Firedodo_ImpostorAlbedoSliceHeap", &albHeap) ||
                        !firedodo_d3d12_tiled_impostor_atlas::mapImpostorAtlasSliceHeap(
                            dev, st.directPresentQueue, resNrm, slice, nrmLayout,
                            &setD3D12PageableResidencyPriorityHigh,
                            L"Firedodo_ImpostorNormalSliceHeap", &nrmHeap))
                    {
                        if (albHeap)
                        {
                            firedodo_d3d12_tiled_impostor_atlas::unmapImpostorAtlasSlice(
                                st.directPresentQueue, resAlb, slice, albLayout);
                            albHeap->Release();
                        }
                        if (nrmHeap)
                        {
                            firedodo_d3d12_tiled_impostor_atlas::unmapImpostorAtlasSlice(
                                st.directPresentQueue, resNrm, slice, nrmLayout);
                            nrmHeap->Release();
                        }
                        mappedOk = false;
                        break;
                    }
                    ng.impostorAlbedoSliceHeaps[slice] = albHeap;
                    ng.impostorNormalSliceHeaps[slice] = nrmHeap;
                }
                if (mappedOk)
                {
                    ng.impostorAlbedoAtlasD3D12 = resAlb;
                    ng.impostorNormalAtlasD3D12 = resNrm;
                    ng.impostorAtlasAlbedoLayout = albLayout;
                    ng.impostorAtlasNormalLayout = nrmLayout;
                    ng.impostorAtlasIsTiled = true;
                    firedodo_d3d12_tiled_impostor_atlas::sTiledImpostorAtlasTelemetry.tiledActive.store(
                        1u, std::memory_order_relaxed);
                    createdTiledAtlas = true;
                }
                else
                {
                    for (U32 s = 0u; s < targetSlices; ++s)
                    {
                        if (ng.impostorAlbedoSliceHeaps[s])
                        {
                            firedodo_d3d12_tiled_impostor_atlas::unmapImpostorAtlasSlice(
                                st.directPresentQueue, resAlb, s, albLayout);
                        }
                        if (ng.impostorNormalSliceHeaps[s])
                        {
                            firedodo_d3d12_tiled_impostor_atlas::unmapImpostorAtlasSlice(
                                st.directPresentQueue, resNrm, s, nrmLayout);
                        }
                    }
                    resNrm->Release();
                    resAlb->Release();
                    releaseImpostorPartial();
                }
            }
            else
            {
                if (resNrm) resNrm->Release();
                if (resAlb) resAlb->Release();
            }
        }

        if (!createdTiledAtlas)
        {
            // Committed fallback: atlas arrays are copy-updated from scratch bake targets,
            // so they need no ALLOW_RENDER_TARGET flag and start at targetSlices (1 slice = 128 MiB).
            D3D12_RESOURCE_DESC albDesc = {};
            albDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            albDesc.Width = kFiredodoAvatarImpostorAtlasWidth;
            albDesc.Height = kFiredodoAvatarImpostorAtlasHeight;
            albDesc.DepthOrArraySize = static_cast<UINT16>(targetSlices);
            albDesc.MipLevels = 1;
            albDesc.Format = kFiredodoAvatarImpostorAlbedoResourceFormat;
            albDesc.SampleDesc.Count = 1u;
            albDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            albDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

            if (FAILED(dev->CreateCommittedResource(
                    &defaultHeap, D3D12_HEAP_FLAG_NONE, &albDesc, srvStates, nullptr,
                    __uuidof(ID3D12Resource), reinterpret_cast<void**>(&ng.impostorAlbedoAtlasD3D12))) ||
                !ng.impostorAlbedoAtlasD3D12)
            {
                releaseImpostorPartial();
                return false;
            }
            (void)ng.impostorAlbedoAtlasD3D12->SetName(L"Firedodo_ImpostorAlbedoAtlas");
            setD3D12PageableResidencyPriorityHigh(dev, ng.impostorAlbedoAtlasD3D12);

            D3D12_RESOURCE_DESC nrmDesc = albDesc;
            nrmDesc.Format = kFiredodoAvatarImpostorNormalFormat;

            if (FAILED(dev->CreateCommittedResource(
                    &defaultHeap, D3D12_HEAP_FLAG_NONE, &nrmDesc, srvStates, nullptr,
                    __uuidof(ID3D12Resource), reinterpret_cast<void**>(&ng.impostorNormalAtlasD3D12))) ||
                !ng.impostorNormalAtlasD3D12)
            {
                releaseImpostorPartial();
                return false;
            }
            (void)ng.impostorNormalAtlasD3D12->SetName(L"Firedodo_ImpostorNormalAtlas");
            setD3D12PageableResidencyPriorityHigh(dev, ng.impostorNormalAtlasD3D12);
        }

        // 512x512 bake scratch surfaces (3 MiB total: Albedo + Normal + D32 Depth, vs 64 MiB 4096x4096 depth).
        D3D12_RESOURCE_DESC scratchAlbDesc = {};
        scratchAlbDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        scratchAlbDesc.Width = kFiredodoAvatarImpostorTileWidth;
        scratchAlbDesc.Height = kFiredodoAvatarImpostorTileHeight;
        scratchAlbDesc.DepthOrArraySize = 1;
        scratchAlbDesc.MipLevels = 1;
        scratchAlbDesc.Format = kFiredodoAvatarImpostorAlbedoResourceFormat;
        scratchAlbDesc.SampleDesc.Count = 1u;
        scratchAlbDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        scratchAlbDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

        D3D12_CLEAR_VALUE albClear = {};
        albClear.Format = kFiredodoAvatarImpostorAlbedoRtvFormat;
        albClear.Color[0] = 0.0f;
        albClear.Color[1] = 0.0f;
        albClear.Color[2] = 0.0f;
        albClear.Color[3] = 0.0f;

        if (FAILED(dev->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &scratchAlbDesc,
                D3D12_RESOURCE_STATE_RENDER_TARGET, &albClear,
                __uuidof(ID3D12Resource), reinterpret_cast<void**>(&ng.impostorBakeScratchAlbedoD3D12))) ||
            !ng.impostorBakeScratchAlbedoD3D12)
        {
            releaseImpostorPartial();
            return false;
        }
        (void)ng.impostorBakeScratchAlbedoD3D12->SetName(L"Firedodo_ImpostorBakeScratchAlbedo");
        setD3D12PageableResidencyPriorityHigh(dev, ng.impostorBakeScratchAlbedoD3D12);

        D3D12_RESOURCE_DESC scratchNrmDesc = scratchAlbDesc;
        scratchNrmDesc.Format = kFiredodoAvatarImpostorNormalFormat;
        D3D12_CLEAR_VALUE nrmClear = {};
        nrmClear.Format = kFiredodoAvatarImpostorNormalFormat;
        nrmClear.Color[0] = 0.5f;
        nrmClear.Color[1] = 0.5f;
        nrmClear.Color[2] = 0.0f;
        nrmClear.Color[3] = 0.0f;

        if (FAILED(dev->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &scratchNrmDesc,
                D3D12_RESOURCE_STATE_RENDER_TARGET, &nrmClear,
                __uuidof(ID3D12Resource), reinterpret_cast<void**>(&ng.impostorBakeScratchNormalD3D12))) ||
            !ng.impostorBakeScratchNormalD3D12)
        {
            releaseImpostorPartial();
            return false;
        }
        (void)ng.impostorBakeScratchNormalD3D12->SetName(L"Firedodo_ImpostorBakeScratchNormal");
        setD3D12PageableResidencyPriorityHigh(dev, ng.impostorBakeScratchNormalD3D12);

        D3D12_RESOURCE_DESC depDesc = {};
        depDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        depDesc.Width = kFiredodoAvatarImpostorTileWidth;
        depDesc.Height = kFiredodoAvatarImpostorTileHeight;
        depDesc.DepthOrArraySize = 1;
        depDesc.MipLevels = 1;
        depDesc.Format = DXGI_FORMAT_D32_FLOAT;
        depDesc.SampleDesc.Count = 1u;
        depDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        depDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

        D3D12_CLEAR_VALUE depClear = {};
        depClear.Format = DXGI_FORMAT_D32_FLOAT;
        depClear.DepthStencil.Depth = 1.0f;
        depClear.DepthStencil.Stencil = 0u;

        if (FAILED(dev->CreateCommittedResource(
                &defaultHeap, D3D12_HEAP_FLAG_NONE, &depDesc, D3D12_RESOURCE_STATE_DEPTH_WRITE, &depClear,
                __uuidof(ID3D12Resource), reinterpret_cast<void**>(&ng.impostorBakeDepthD3D12))) ||
            !ng.impostorBakeDepthD3D12)
        {
            releaseImpostorPartial();
            return false;
        }
        (void)ng.impostorBakeDepthD3D12->SetName(L"Firedodo_ImpostorBakeDepth");
        setD3D12PageableResidencyPriorityHigh(dev, ng.impostorBakeDepthD3D12);

        D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc = {};
        rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtvHeapDesc.NumDescriptors = 2u;
        rtvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        if (FAILED(dev->CreateDescriptorHeap(
                &rtvHeapDesc, __uuidof(ID3D12DescriptorHeap),
                reinterpret_cast<void**>(&ng.impostorBakeRtvHeap))) || !ng.impostorBakeRtvHeap)
        {
            releaseImpostorPartial();
            return false;
        }
        (void)ng.impostorBakeRtvHeap->SetName(L"Firedodo_ImpostorBakeRtvHeap");

        D3D12_DESCRIPTOR_HEAP_DESC dsvHeapDesc = {};
        dsvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        dsvHeapDesc.NumDescriptors = 1u;
        dsvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        if (FAILED(dev->CreateDescriptorHeap(
                &dsvHeapDesc, __uuidof(ID3D12DescriptorHeap),
                reinterpret_cast<void**>(&ng.impostorBakeDsvHeap))) || !ng.impostorBakeDsvHeap)
        {
            releaseImpostorPartial();
            return false;
        }
        (void)ng.impostorBakeDsvHeap->SetName(L"Firedodo_ImpostorBakeDsvHeap");

        const U32 rtvStride = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        ng.impostorBakeRtvStride = rtvStride;
        D3D12_CPU_DESCRIPTOR_HANDLE rtvStart = ng.impostorBakeRtvHeap->GetCPUDescriptorHandleForHeapStart();

        D3D12_RENDER_TARGET_VIEW_DESC albRtv = {};
        albRtv.Format = kFiredodoAvatarImpostorAlbedoRtvFormat;
        albRtv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        albRtv.Texture2D.MipSlice = 0u;
        dev->CreateRenderTargetView(ng.impostorBakeScratchAlbedoD3D12, &albRtv, rtvStart);

        D3D12_RENDER_TARGET_VIEW_DESC nrmRtv = {};
        nrmRtv.Format = kFiredodoAvatarImpostorNormalFormat;
        nrmRtv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        nrmRtv.Texture2D.MipSlice = 0u;
        D3D12_CPU_DESCRIPTOR_HANDLE h1 = rtvStart;
        h1.ptr += static_cast<SIZE_T>(rtvStride);
        dev->CreateRenderTargetView(ng.impostorBakeScratchNormalD3D12, &nrmRtv, h1);

        D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc = {};
        dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
        dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        dsvDesc.Texture2D.MipSlice = 0u;
        dev->CreateDepthStencilView(
            ng.impostorBakeDepthD3D12, &dsvDesc,
            ng.impostorBakeDsvHeap->GetCPUDescriptorHandleForHeapStart());

        ng.impostorAtlasAllocatedSlices = targetSlices;
        ng.impostorAtlasInSrvState = true;
        ng.impostorAtlasSrvsBound = false;
        bindAtlasSrvs();
        return true;
    }

    void releaseDirectNativeBindlessScenePsosLocked(
        DirectNativeNextGenState& ng,
        bool keepDepthOnlyPsos,
        FiredodoD3D12NativeCutoverState* deferState) noexcept
    {
        auto relPso = [deferState](ID3D12PipelineState*& p) noexcept {
            if (!p)
            {
                return;
            }
            if (deferState)
            {
                deferReleasePsoLocked(*deferState, p);
            }
            else
            {
                p->Release();
                p = nullptr;
            }
        };
        if (!keepDepthOnlyPsos)
        {
            relPso(ng.bindlessShadowPso);
            relPso(ng.bindlessShadowDoubleSidedPso);
            relPso(ng.bindlessShadowAlphaMaskPso);
            relPso(ng.bindlessPrepassOpaquePso);
            relPso(ng.bindlessPrepassOpaqueDoubleSidedPso);
            relPso(ng.bindlessPrepassMaskPso);
            relPso(ng.bindlessPrepassMaskDoubleSidedPso);
            relPso(ng.bindlessPrepassSnowBlanketPso);
            relPso(ng.bindlessPrepassFurShellPso);
            relPso(ng.impostorBillboardShadowPso);
            relPso(ng.impostorBillboardPrepassPso);
        }
        relPso(ng.impostorBakePso);
        relPso(ng.impostorBakeSoftAlphaPso);
        for (auto*& sp : ng.bindlessLitOpaqueZeroWritePso) relPso(sp);
        for (auto*& sp : ng.bindlessLitOpaqueZeroWriteDoubleSidedPso) relPso(sp);
        relPso(ng.bindlessLitMeshFallbackPso);
        relPso(ng.bindlessLitMeshFallbackDoubleSidedPso);
        relPso(ng.bindlessAlphaMaskZeroWritePso);
        relPso(ng.bindlessAlphaMaskZeroWriteDoubleSidedPso);
        relPso(ng.bindlessAlphaMaskDepthWritePso);
        relPso(ng.bindlessAlphaMaskDepthWriteDoubleSidedPso);
        relPso(ng.bindlessPlanarMirrorOpaquePso);
        relPso(ng.bindlessPlanarMirrorAlphaMaskPso);
        relPso(ng.bindlessSkyPso);
        relPso(ng.bindlessLitSnowBlanketZeroWritePso);
        relPso(ng.bindlessLitSnowBlanketDepthWritePso);
        relPso(ng.bindlessLitFurShellZeroWritePso);
        relPso(ng.bindlessLitFurShellDepthWritePso);
        relPso(ng.bindlessWaterPso);
        relPso(ng.bindlessRiggedAlphaCorePso);
        relPso(ng.bindlessRiggedAlphaFringePso);
        relPso(ng.bindlessAlphaPso);
        relPso(ng.bindlessAlphaUnlitPso);
        relPso(ng.bindlessAlphaUnlitBackCullPso);
        relPso(ng.bindlessAlphaUnlitAddSrcAlphaPso);
        relPso(ng.bindlessAlphaUnlitAddOneOnePso);
        relPso(ng.bindlessAlphaLegacyWorldPso);
        relPso(ng.bindlessAlphaLegacyWorldBackCullPso);
        relPso(ng.bindlessAlphaPbrWorldPso);
        relPso(ng.bindlessAlphaPbrWorldBackCullPso);
        relPso(ng.bindlessFurShellAlphaPso);
        relPso(ng.bindlessMirrorGlassAlphaPso);
        relPso(ng.bindlessAlphaAdditiveSrcAlphaPso);
        relPso(ng.bindlessAlphaAdditiveOneOnePso);
        relPso(ng.bindlessAlphaModulatePso);
        relPso(ng.bindlessAlphaDepthPrepassPso);
        relPso(nativeCutoverState().bindlessPreWaterAlphaDepthPso);
        relPso(ng.bindlessPbrGeometricAlphaPso);
        relPso(ng.bindlessPbrAlphaBackCullPso);
        relPso(ng.bindlessRiggedPbrGeometricAlphaPso);
        relPso(ng.bindlessWboitPso);
        relPso(ng.bindlessRiggedPpllPso);
        relPso(ng.bindlessRiggedFurShellPpllPso);
        relPso(ng.impostorBillboardLitZeroWritePso);
        relPso(ng.impostorBillboardLitDepthWritePso);
        ng.impostorPsoInitFailed = false;
        ng.builtBindlessWorldRtvFormat = DXGI_FORMAT_UNKNOWN;
    }

    bool ensureDirectNativeBindlessAndIndirectPipelinesLocked(
        FiredodoD3D12NativeCutoverState& st,
        DXGI_FORMAT expectedWorldRtvFormat,
        bool sdrWorldColor,
        bool hdrWorldColor) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev) return false;
        auto& ng = nextGenState();

        if (!ng.bindlessHardwareChecked || ng.bindlessCheckedDevice != dev)
        {
            ng.bindlessCheckedDevice = dev;
            ng.bindlessHardwareSupported = firedodoSupportsD3D12Sm66Bindless(dev);
            ng.bindlessHardwareChecked = true;
            ng.bindlessPipelineInitFailed = false;
            ng.indirectPipelineInitFailed = false;
            ng.impostorPsoInitFailed = false;
        }
        if (!ng.bindlessHardwareSupported)
        {
            return true;
        }

        // Build the 48-descriptor (3 frame banks x 16) shader-visible sampler heap when SM 6.6 is supported
        // so Bindless Scene rasterization and CSDxrBindlessTraceMain never mutate in-flight descriptors.
        if (!ng.bindlessSamplerHeap)
        {
            D3D12_DESCRIPTOR_HEAP_DESC sampHeapDesc = {};
            sampHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
            sampHeapDesc.NumDescriptors = kDirectNativeSamplerHeapTotalDescriptors;
            sampHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            sampHeapDesc.NodeMask = 0u;
            if (FAILED(dev->CreateDescriptorHeap(
                    &sampHeapDesc,
                    __uuidof(ID3D12DescriptorHeap),
                    reinterpret_cast<void**>(&ng.bindlessSamplerHeap))) || !ng.bindlessSamplerHeap)
            {
                ng.bindlessPipelineInitFailed = true;
                return true;
            }
            (void)ng.bindlessSamplerHeap->SetName(L"Firedodo_BindlessSamplerHeap");
            setD3D12PageableResidencyPriorityHigh(dev, ng.bindlessSamplerHeap);
            for (U32 bank = 0u; bank < kDirectNativeSamplerBankCount; ++bank)
            {
                writeDirectNativeBindlessSamplerBank(dev, ng.bindlessSamplerHeap, bank, 0.0f);
                ng.bindlessSamplerBankMipBias[bank] = 0.0f;
            }
            ng.activeDlssMipBias.store(0.0f, std::memory_order_relaxed);
            ng.activeSamplerBankIndex.store(0u, std::memory_order_relaxed);
            ng.activeSamplerBankGpuHandlePtr.store(
                ng.bindlessSamplerHeap->GetGPUDescriptorHandleForHeapStart().ptr,
                std::memory_order_relaxed);
        }

        if (!firedodoCoreBindlessSceneTrialEnabled() || ng.bindlessPipelineInitFailed)
        {
            return true;
        }

        const bool reverseMainDepth = firedodoCoreNativeMainReverseZTrialEnabled();
        const bool pbrAuthoredMask = firedodoCorePbrAuthoredMaskTrialEnabled();
        const bool pbrEmissiveRgb = firedodoCorePbrEmissiveRgbTrialEnabled();
        const bool pbrCapturedIbl = firedodoCorePbrCapturedIblTrialEnabled();
        const bool pbrRoleUv = firedodoCorePbrRoleUvTrialEnabled();
        const bool wantGeomAlpha = firedodoCorePbrGeometricAlphaTrialEnabled();
        const bool wantAlphaSidedness = firedodoCorePbrAlphaSidednessTrialEnabled();
        const bool wantRiggedGeomAlpha = firedodoCoreRiggedPbrGeometricDepthTrialEnabled();
        const bool wantWboitPso =
            firedodoCoreWboitTrialEnabled() || firedodoCoreRiggedAlphaWboitEnabled();
        const bool wantExactRiggedPpllPso =
            firedodoCoreRiggedAlphaWboitEnabled() && firedodoCoreExactRiggedOitEnabled();

        const bool hasAnyBindlessPso =
            ng.bindlessShadowPso != nullptr ||
            ng.bindlessPrepassOpaquePso != nullptr ||
            ng.bindlessLitOpaqueZeroWritePso[0] != nullptr ||
            ng.bindlessAlphaPso != nullptr ||
            ng.impostorBillboardLitZeroWritePso != nullptr;
        const bool depthOrMaskChanged =
            ng.builtBindlessReverseZ != reverseMainDepth ||
            ng.builtBindlessAuthoredMask != pbrAuthoredMask;
        const bool colorOrPbrChanged =
            ng.builtBindlessWorldRtvFormat != expectedWorldRtvFormat ||
            ng.builtBindlessEmissiveRgb != pbrEmissiveRgb ||
            ng.builtBindlessCapturedIbl != pbrCapturedIbl ||
            ng.builtBindlessRoleUv != pbrRoleUv;

        if (hasAnyBindlessPso && (depthOrMaskChanged || colorOrPbrChanged))
        {
            releaseDirectNativeBindlessScenePsosLocked(ng, !depthOrMaskChanged, &st);
        }

        const char* impHlslProbe = firedodoGetAvatarImpostorAtlasHlsl();
        const bool wantImpostorPsos =
            !ng.impostorPsoInitFailed && impHlslProbe != nullptr && impHlslProbe[0] != '\0';
        const bool allImpostorReady = !wantImpostorPsos || (
            ng.impostorBakePso &&
            ng.impostorBakeSoftAlphaPso &&
            ng.impostorBillboardShadowPso &&
            ng.impostorBillboardPrepassPso &&
            ng.impostorBillboardLitZeroWritePso &&
            ng.impostorBillboardLitDepthWritePso);

        // Round 46 (Gap analysis Rang 4) + Paket C (ARCH C4 / Gap G13) + Round 71:
        // Opaque back-face culling (FIREDODO_D3D12_OPAQUE_BACK_CULL) is ON by default after live
        // 70-avatar club verification (-42% GPU time, 0 light leaks/holes), matching LL GL_CULL_FACE
        // parity with paired CULL_MODE_NONE double-sided PSOs for GLTF mDoubleSided, negative-scale
        // mirrored transforms, and rigged avatar meshes. Set FIREDODO_D3D12_OPAQUE_BACK_CULL=0/false/off/no
        // as an instant kill-switch to revert to CULL_MODE_NONE everywhere.
        static const bool sOpaqueBackCullEnabled = []() noexcept {
            auto parseOpaqueBackCullDefaultOn = [](const char* raw) noexcept -> bool {
                if (!raw || raw[0] == '\0')
                {
                    return true;
                }
                if ((raw[0] == '0' && raw[1] == '\0') ||
                    _stricmp(raw, "false") == 0 ||
                    _stricmp(raw, "off") == 0 ||
                    _stricmp(raw, "no") == 0)
                {
                    return false;
                }
                return true;
            };
#if defined(_MSC_VER)
            char* raw = nullptr;
            std::size_t len = 0u;
            bool on = true;
            if (_dupenv_s(&raw, &len, "FIREDODO_D3D12_OPAQUE_BACK_CULL") == 0 && raw != nullptr)
            {
                on = parseOpaqueBackCullDefaultOn(raw);
                std::free(raw);
            }
            return on;
#else
            return parseOpaqueBackCullDefaultOn(std::getenv("FIREDODO_D3D12_OPAQUE_BACK_CULL"));
#endif
        }();
        ng.opaqueBackCullActive = sOpaqueBackCullEnabled;
        const bool allDoubleSidedOpaqueReady = !sOpaqueBackCullEnabled || (
            ng.bindlessShadowDoubleSidedPso &&
            ng.bindlessPrepassOpaqueDoubleSidedPso &&
            ng.bindlessPrepassMaskDoubleSidedPso &&
            ng.bindlessLitOpaqueZeroWriteDoubleSidedPso[0] &&
            ng.bindlessLitOpaqueZeroWriteDoubleSidedPso[1] &&
            ng.bindlessLitOpaqueZeroWriteDoubleSidedPso[2] &&
            ng.bindlessLitOpaqueZeroWriteDoubleSidedPso[3] &&
            ng.bindlessLitMeshFallbackDoubleSidedPso &&
            ng.bindlessAlphaMaskZeroWriteDoubleSidedPso &&
            ng.bindlessAlphaMaskDepthWriteDoubleSidedPso);

        const bool allBindlessGraphicsReady =
            ng.bindlessSceneRootSig &&
            ng.bindlessIndirectCmdSig &&
            ng.bindlessShadowPso &&
            ng.bindlessShadowAlphaMaskPso &&
            ng.bindlessPrepassOpaquePso &&
            ng.bindlessPrepassMaskPso &&
            ng.bindlessPrepassSnowBlanketPso &&
            ng.bindlessPrepassFurShellPso &&
            ng.bindlessLitOpaqueZeroWritePso[0] &&
            ng.bindlessLitOpaqueZeroWritePso[1] &&
            ng.bindlessLitOpaqueZeroWritePso[2] &&
            ng.bindlessLitOpaqueZeroWritePso[3] &&
            ng.bindlessLitMeshFallbackPso &&
            allDoubleSidedOpaqueReady &&
            ng.bindlessAlphaMaskZeroWritePso &&
            ng.bindlessAlphaMaskDepthWritePso &&
            ng.bindlessPlanarMirrorOpaquePso &&
            ng.bindlessPlanarMirrorAlphaMaskPso &&
            ng.bindlessSkyPso &&
            ng.bindlessLitSnowBlanketZeroWritePso &&
            ng.bindlessLitSnowBlanketDepthWritePso &&
            ng.bindlessLitFurShellZeroWritePso &&
            ng.bindlessLitFurShellDepthWritePso &&
            ng.bindlessWaterPso &&
            st.bindlessPreWaterAlphaDepthPso &&
            ng.bindlessRiggedAlphaCorePso &&
            ng.bindlessRiggedAlphaFringePso &&
            ng.bindlessAlphaPso &&
            ng.bindlessAlphaUnlitPso &&
            ng.bindlessAlphaUnlitBackCullPso &&
            ng.bindlessAlphaUnlitAddSrcAlphaPso &&
            ng.bindlessAlphaUnlitAddOneOnePso &&
            ng.bindlessAlphaLegacyWorldPso &&
            ng.bindlessAlphaLegacyWorldBackCullPso &&
            ng.bindlessAlphaPbrWorldPso &&
            ng.bindlessAlphaPbrWorldBackCullPso &&
            ng.bindlessFurShellAlphaPso &&
            ng.bindlessMirrorGlassAlphaPso &&
            ng.bindlessAlphaAdditiveSrcAlphaPso &&
            ng.bindlessAlphaAdditiveOneOnePso &&
            ng.bindlessAlphaModulatePso &&
            ng.bindlessAlphaDepthPrepassPso &&
            (!wantGeomAlpha || ng.bindlessPbrGeometricAlphaPso) &&
            (!wantAlphaSidedness || ng.bindlessPbrAlphaBackCullPso) &&
            (!wantRiggedGeomAlpha || ng.bindlessRiggedPbrGeometricAlphaPso) &&
            (!wantWboitPso || ng.bindlessWboitPso) &&
            (!wantExactRiggedPpllPso || ng.ppllInitFailed || (ng.bindlessRiggedPpllPso && ng.bindlessRiggedFurShellPpllPso)) &&
            allImpostorReady;

        const bool wantIndirect = firedodoCoreExecuteIndirectTrialEnabled() && !ng.indirectPipelineInitFailed;
        const bool allIndirectReady = !wantIndirect || (
            ng.indirectCullRootSig &&
            ng.indirectClassifyStage1Pso &&
            ng.indirectClassifyStage2Pso &&
            ng.indirectBucketPrefixScanPso &&
            ng.indirectEmitOrderedPso &&
            (firedodo_d3d12_csm_indirect::globalCsmIndirectEngine().isPipelineReady() ||
             firedodo_d3d12_csm_indirect::globalCsmIndirectEngine().isPipelineInitFailed()));

        if (allBindlessGraphicsReady && allIndirectReady)
        {
            return true;
        }

        // 1. 12-DWORD SM 6.6 Bindless Scene Root Signature (#136 §1.2)
        if (!ng.bindlessSceneRootSig)
        {
            D3D12_ROOT_PARAMETER params[5] = {};
            // Param[0]: 4x 32-bit constants b0, space0 (uDrawPacketIndex, uSrvHeapFrameBase, uPassModeAndFlags, uPassAux)
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            params[0].Constants.ShaderRegister = 0u;
            params[0].Constants.RegisterSpace = 0u;
            params[0].Constants.Num32BitValues = 4u;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            // Param[1]: Root CBV b1, space0 (SceneFrameCB)
            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            params[1].Descriptor.ShaderRegister = 1u;
            params[1].Descriptor.RegisterSpace = 0u;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            // Param[2]: Root CBV b2, space0 (FiredodoBindlessPassFrameCB)
            params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            params[2].Descriptor.ShaderRegister = 2u;
            params[2].Descriptor.RegisterSpace = 0u;
            params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            // Param[3]: Root SRV t0, space1 (gDrawPackets)
            params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
            params[3].Descriptor.ShaderRegister = 0u;
            params[3].Descriptor.RegisterSpace = 1u;
            params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            // Param[4]: Root SRV t1, space1 (gPrevSkinnedPos)
            params[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
            params[4].Descriptor.ShaderRegister = 1u;
            params[4].Descriptor.RegisterSpace = 1u;
            params[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 5u;
            rsDesc.pParameters = params;
            rsDesc.NumStaticSamplers = 0u;
            rsDesc.pStaticSamplers = nullptr;
            rsDesc.Flags =
                D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT |
                D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED |
                D3D12_ROOT_SIGNATURE_FLAG_SAMPLER_HEAP_DIRECTLY_INDEXED;

            if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    dev, rsDesc, L"Firedodo_BindlessSceneRootSig", ng.bindlessSceneRootSig))
            {
                LL_WARNS("Firedodo") << "[BindlessInit] Failed to create Firedodo_BindlessSceneRootSig; disabling SM 6.6 bindless path." << LL_ENDL;
                ng.bindlessPipelineInitFailed = true;
                return true;
            }
        }

        // 2. 24-Byte ExecuteIndirect Command Signature (arg[0]=CONSTANT b0[0], arg[1]=DRAW_INDEXED)
        if (!ng.bindlessIndirectCmdSig)
        {
            D3D12_INDIRECT_ARGUMENT_DESC indArgs[2] = {};
            indArgs[0].Type = D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT;
            indArgs[0].Constant.RootParameterIndex = 0u;
            indArgs[0].Constant.DestOffsetIn32BitValues = 0u;
            indArgs[0].Constant.Num32BitValuesToSet = 1u;
            indArgs[1].Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;

            D3D12_COMMAND_SIGNATURE_DESC cmdSigDesc = {};
            cmdSigDesc.ByteStride = sizeof(FiredodoGpuIndirectDrawCmd);
            cmdSigDesc.NumArgumentDescs = 2u;
            cmdSigDesc.pArgumentDescs = indArgs;
            cmdSigDesc.NodeMask = 0u;
            if (FAILED(dev->CreateCommandSignature(
                    &cmdSigDesc,
                    ng.bindlessSceneRootSig,
                    __uuidof(ID3D12CommandSignature),
                    reinterpret_cast<void**>(&ng.bindlessIndirectCmdSig))) || !ng.bindlessIndirectCmdSig)
            {
                LL_WARNS("Firedodo") << "[BindlessInit] Failed to create Firedodo_BindlessIndirectCmdSig; disabling SM 6.6 bindless path." << LL_ENDL;
                ng.bindlessPipelineInitFailed = true;
                return true;
            }
            (void)ng.bindlessIndirectCmdSig->SetName(L"Firedodo_BindlessIndirectCmdSig");
        }

        // 3. Compile Bindless Graphics PSOs via firedodoCompileD3D12Sm66BindlessBytecode
        if (!allBindlessGraphicsReady)
        {
            const std::string psoCachePath = ensureDiskPsoCacheLoadedOnce();
            const std::size_t psoCacheBefore = FiredodoD3D12DiskPsoCache::instance().entryCount();
            struct BindlessCacheFlushGuard
            {
                const std::string& path;
                std::size_t before;
                ~BindlessCacheFlushGuard() noexcept { saveDiskPsoCacheIfGrown(path, before); }
            } cacheFlushGuard{psoCachePath, psoCacheBefore};

            const auto mainDepthCompare = reverseMainDepth
                ? D3D12_COMPARISON_FUNC_GREATER_EQUAL
                : D3D12_COMPARISON_FUNC_LESS_EQUAL;
            const int mainDepthBiasSign = reverseMainDepth ? -1 : 1;
            const float mainDepthBiasFloatSign = static_cast<float>(mainDepthBiasSign);

            const D3D12_INPUT_ELEMENT_DESC meshInputElems[4] = {
                {"POSITION", 0u, DXGI_FORMAT_R32G32B32_FLOAT, 0u, 0u,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
                {"NORMAL",   0u, DXGI_FORMAT_R32G32B32_FLOAT, 0u, 12u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
                {"TEXCOORD", 0u, DXGI_FORMAT_R32G32_FLOAT,    0u, 24u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
                {"COLOR",    0u, DXGI_FORMAT_R8G8B8A8_UNORM,  0u, 32u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
            };

            auto initBindlessPsoDesc = [&](D3D12_GRAPHICS_PIPELINE_STATE_DESC& pso) noexcept {
                std::memset(&pso, 0, sizeof(pso));
                pso.pRootSignature = ng.bindlessSceneRootSig;
                pso.InputLayout = {meshInputElems, 4u};
                pso.BlendState.AlphaToCoverageEnable = FALSE;
                pso.BlendState.IndependentBlendEnable = FALSE;
                auto& rt0 = pso.BlendState.RenderTarget[0];
                rt0.BlendEnable = FALSE;
                rt0.LogicOpEnable = FALSE;
                rt0.SrcBlend = D3D12_BLEND_ONE;
                rt0.DestBlend = D3D12_BLEND_ZERO;
                rt0.BlendOp = D3D12_BLEND_OP_ADD;
                rt0.SrcBlendAlpha = D3D12_BLEND_ONE;
                rt0.DestBlendAlpha = D3D12_BLEND_ZERO;
                rt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                rt0.LogicOp = D3D12_LOGIC_OP_NOOP;
                rt0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                pso.SampleMask = UINT_MAX;
                pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                pso.RasterizerState.FrontCounterClockwise = TRUE;
                pso.RasterizerState.DepthBias = D3D12_DEFAULT_DEPTH_BIAS;
                pso.RasterizerState.DepthBiasClamp = D3D12_DEFAULT_DEPTH_BIAS_CLAMP;
                pso.RasterizerState.SlopeScaledDepthBias = D3D12_DEFAULT_SLOPE_SCALED_DEPTH_BIAS;
                pso.RasterizerState.DepthClipEnable = TRUE;
                pso.DepthStencilState.DepthEnable = TRUE;
                pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
                pso.DepthStencilState.DepthFunc = mainDepthCompare;
                pso.DepthStencilState.StencilEnable = FALSE;
                pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                pso.NumRenderTargets = 1u;
                pso.RTVFormats[0] = expectedWorldRtvFormat;
                pso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
                pso.SampleDesc.Count = 1u;
            };

            auto buildDefines = [&](
                D3D_SHADER_MACRO (&outDefs)[10],
                bool incWorldRtv,
                bool incRevZ,
                bool incAuthMask,
                bool incRoleUv,
                bool incEmissive,
                bool incCaptIbl,
                bool incLitZeroWrite = false,
                bool incPlanarMirrorOpaque = false) noexcept -> const D3D_SHADER_MACRO*
            {
                std::size_t n = 0u;
                if (incWorldRtv)
                {
                    if (hdrWorldColor)
                    {
                        outDefs[n++] = {"FIREDODO_HDR_WORLD_RTV", "1"};
                    }
                    else if (sdrWorldColor)
                    {
                        outDefs[n++] = {"FIREDODO_PBR_SDR_COLOR", "1"};
                        outDefs[n++] = {"FIREDODO_SDR_WORLD_RTV", "1"};
                    }
                }
                if (incRevZ && reverseMainDepth) outDefs[n++] = {"FIREDODO_NATIVE_MAIN_REVERSE_Z", "1"};
                if (incAuthMask && pbrAuthoredMask) outDefs[n++] = {"FIREDODO_PBR_AUTHORED_MASK", "1"};
                if (incRoleUv && pbrRoleUv) outDefs[n++] = {"FIREDODO_PBR_ROLE_UV", "1"};
                if (incEmissive && pbrEmissiveRgb) outDefs[n++] = {"FIREDODO_PBR_EMISSIVE_RGB", "1"};
                if (incCaptIbl && pbrCapturedIbl) outDefs[n++] = {"FIREDODO_PBR_CAPTURED_IBL", "1"};
                if (incLitZeroWrite) outDefs[n++] = {"FIREDODO_LIT_ZERO_WRITE", "1"};
                if (incPlanarMirrorOpaque) outDefs[n++] = {"FIREDODO_PLANAR_MIRROR_OPAQUE", "1"};
                outDefs[n] = {nullptr, nullptr};
                return (n > 0u) ? outDefs : nullptr;
            };

            const char* bindless3dHlsl = firedodoGetBindlessCutover3DAndSkyHlsl();
            const std::size_t bindless3dLen = bindless3dHlsl ? std::strlen(bindless3dHlsl) : 0u;
            const char* bindlessPreHlsl = firedodoGetBindlessPrepassHlsl();
            const std::size_t bindlessPreLen = bindlessPreHlsl ? std::strlen(bindlessPreHlsl) : 0u;
            const char* rtvTag = hdrWorldColor ? "hdr" : (sdrWorldColor ? "sdr" : "raw");

            // Shadow Opaque & Shadow AlphaMask PSOs
            const D3D12_CULL_MODE opaqueCullMode = sOpaqueBackCullEnabled ? D3D12_CULL_MODE_BACK : D3D12_CULL_MODE_NONE;
            // Round 66: Batch bindless + impostor graphics PSO creation across parallel workers.
            FiredodoParallelPsoBatch bindlessPsoBatch(dev);
            bool impostorBatchFailed = false;

            if (!ng.bindlessShadowPso || !ng.bindlessShadowAlphaMaskPso ||
                (sOpaqueBackCullEnabled && !ng.bindlessShadowDoubleSidedPso))
            {
                D3D_SHADER_MACRO shDefs[10] = {};
                const D3D_SHADER_MACRO* shMaskDefs =
                    buildDefines(shDefs, false, false, true, false, false, false);
                std::vector<std::uint8_t> shVs, shMaskVs, shMaskPs;
                char shMaskKey[96] = {};
                std::snprintf(shMaskKey, sizeof(shMaskKey), "bindless_shadow_mask_ps_am%u_v3", pbrAuthoredMask ? 1u : 0u);
                if (!firedodoCompileD3D12Sm66BindlessBytecode(
                        dev, "bindless_shadow_vs_v7", bindless3dHlsl, bindless3dLen,
                        "VSShadowBindlessMain", "vs_6_6", nullptr, shVs) ||
                    !firedodoCompileD3D12Sm66BindlessBytecode(
                        dev, "bindless_shadow_mask_vs_v2", bindless3dHlsl, bindless3dLen,
                        "VSShadowMaskBindlessMain", "vs_6_6", nullptr, shMaskVs) ||
                    !firedodoCompileD3D12Sm66BindlessBytecode(
                        dev, shMaskKey, bindless3dHlsl, bindless3dLen,
                        "PSShadowMaskBindlessMain", "ps_6_6", shMaskDefs, shMaskPs))
                {
                    LL_WARNS("Firedodo") << "[BindlessInit] Shadow shader compile failed (" << shMaskKey << "); disabling SM 6.6 bindless path." << LL_ENDL;
                    ng.bindlessPipelineInitFailed = true;
                    return true;
                }

                if (!ng.bindlessShadowPso || (sOpaqueBackCullEnabled && !ng.bindlessShadowDoubleSidedPso))
                {
                    // Round 58 (Gap G13): Position-only 1-element InputLayout (POSITION at byte 0).
                    // Compatible with both 12-byte position-only static shadow VB and 36-byte dynamic/skinned VBs.
                    const D3D12_INPUT_ELEMENT_DESC shadowPosOnlyElem[1] = {
                        {"POSITION", 0u, DXGI_FORMAT_R32G32B32_FLOAT, 0u, 0u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
                    };
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC d = {};
                    initBindlessPsoDesc(d);
                    d.InputLayout = {shadowPosOnlyElem, 1u};
                    d.VS = {shVs.data(), shVs.size()};
                    d.PS = {nullptr, 0u};
                    d.NumRenderTargets = 0u;
                    d.RTVFormats[0] = DXGI_FORMAT_UNKNOWN;
                    d.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                    d.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
                    d.RasterizerState.CullMode = opaqueCullMode;
                    // R88 (B5): Enable hardware depth clamping (pancaking) on shadow PSOs so tall casters
                    // outside the sun frustum near plane still project solid shadows without near-clip holes.
                    d.RasterizerState.DepthClipEnable = FALSE;
                    d.RasterizerState.DepthBias = 650;
                    d.RasterizerState.DepthBiasClamp = 0.0045f;
                    d.RasterizerState.SlopeScaledDepthBias = 1.85f;
                    if (!ng.bindlessShadowPso)
                    {
                        bindlessPsoBatch.enqueueGraphics(
                            sOpaqueBackCullEnabled ? L"bindless_shadow_bc" : L"bindless_shadow",
                            d, &ng.bindlessShadowPso);
                    }
                    if (sOpaqueBackCullEnabled && !ng.bindlessShadowDoubleSidedPso)
                    {
                        d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                        bindlessPsoBatch.enqueueGraphics(
                            L"bindless_shadow", d, &ng.bindlessShadowDoubleSidedPso);
                    }
                }
                if (!ng.bindlessShadowAlphaMaskPso)
                {
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC d = {};
                    initBindlessPsoDesc(d);
                    d.VS = {shMaskVs.data(), shMaskVs.size()};
                    d.PS = {shMaskPs.data(), shMaskPs.size()};
                    d.NumRenderTargets = 0u;
                    d.RTVFormats[0] = DXGI_FORMAT_UNKNOWN;
                    d.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                    d.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
                    d.RasterizerState.DepthClipEnable = FALSE;
                    d.RasterizerState.DepthBias = 500;
                    d.RasterizerState.DepthBiasClamp = 0.0040f;
                    d.RasterizerState.SlopeScaledDepthBias = 1.50f;
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_shadow_alpha_mask", d, &ng.bindlessShadowAlphaMaskPso);
                }
            }

            // Prepass Opaque & Prepass Mask PSOs
            if (!ng.bindlessPrepassOpaquePso || !ng.bindlessPrepassMaskPso ||
                (sOpaqueBackCullEnabled &&
                 (!ng.bindlessPrepassOpaqueDoubleSidedPso || !ng.bindlessPrepassMaskDoubleSidedPso)))
            {
                D3D_SHADER_MACRO preDefs[10] = {};
                const D3D_SHADER_MACRO* preMacroPtr =
                    buildDefines(preDefs, false, true, true, false, false, false);
                char preVsKey[96] = {}, preOpKey[96] = {}, preMkKey[96] = {};
                std::snprintf(preVsKey, sizeof(preVsKey), "bindless_prepass_vs_r%u_am%u_v11",
                    reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u);
                std::snprintf(preOpKey, sizeof(preOpKey), "bindless_prepass_op_ps_r%u_v25",
                    reverseMainDepth ? 1u : 0u);
                std::snprintf(preMkKey, sizeof(preMkKey), "bindless_prepass_mk_ps_r%u_am%u_v26",
                    reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u);

                std::vector<std::uint8_t> preVs, preOpPs, preMkPs;
                if (!firedodoCompileD3D12Sm66BindlessBytecode(
                        dev, preVsKey, bindlessPreHlsl, bindlessPreLen,
                        "VSDepthVelocityBindlessMain", "vs_6_6", preMacroPtr, preVs) ||
                    !firedodoCompileD3D12Sm66BindlessBytecode(
                        dev, preOpKey, bindlessPreHlsl, bindlessPreLen,
                        "PSDepthThinGBufferVelocityOpaqueBindlessMain", "ps_6_6", preMacroPtr, preOpPs) ||
                    !firedodoCompileD3D12Sm66BindlessBytecode(
                        dev, preMkKey, bindlessPreHlsl, bindlessPreLen,
                        "PSDepthThinGBufferVelocityMaskBindlessMain", "ps_6_6", preMacroPtr, preMkPs))
                {
                    LL_WARNS("Firedodo") << "[BindlessInit] Prepass shader compile failed (" << preOpKey << " / " << preMkKey << "); disabling SM 6.6 bindless path." << LL_ENDL;
                    ng.bindlessPipelineInitFailed = true;
                    return true;
                }

                D3D12_GRAPHICS_PIPELINE_STATE_DESC preDesc = {};
                initBindlessPsoDesc(preDesc);
                preDesc.VS = {preVs.data(), preVs.size()};
                preDesc.PS = {preOpPs.data(), preOpPs.size()};
                preDesc.NumRenderTargets = 3u;
                preDesc.RTVFormats[0] = DXGI_FORMAT_R16G16_FLOAT;
                preDesc.RTVFormats[1] = DXGI_FORMAT_R10G10B10A2_UNORM;
                preDesc.RTVFormats[2] = DXGI_FORMAT_R8G8B8A8_UNORM;
                preDesc.BlendState.RenderTarget[1] = preDesc.BlendState.RenderTarget[0];
                preDesc.BlendState.RenderTarget[2] = preDesc.BlendState.RenderTarget[0];
                preDesc.RasterizerState.CullMode = opaqueCullMode;
                preDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                if (!ng.bindlessPrepassOpaquePso)
                {
                    bindlessPsoBatch.enqueueGraphics(
                        sOpaqueBackCullEnabled ? L"bindless_prepass_opaque_bc_v13" : L"bindless_prepass_opaque_v13",
                        preDesc, &ng.bindlessPrepassOpaquePso);
                }
                if (sOpaqueBackCullEnabled && !ng.bindlessPrepassOpaqueDoubleSidedPso)
                {
                    preDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_prepass_opaque_v13", preDesc, &ng.bindlessPrepassOpaqueDoubleSidedPso);
                }

                preDesc.RasterizerState.CullMode = opaqueCullMode;
                preDesc.PS = {preMkPs.data(), preMkPs.size()};
                preDesc.RasterizerState.DepthBias = mainDepthBiasSign * (-1);
                preDesc.RasterizerState.DepthBiasClamp = mainDepthBiasFloatSign * (-0.000002f);
                preDesc.RasterizerState.SlopeScaledDepthBias = 0.0f;
                if (!ng.bindlessPrepassMaskPso)
                {
                    bindlessPsoBatch.enqueueGraphics(
                        sOpaqueBackCullEnabled ? L"bindless_prepass_mask_bc_v13" : L"bindless_prepass_mask_v13",
                        preDesc, &ng.bindlessPrepassMaskPso);
                }
                if (sOpaqueBackCullEnabled && !ng.bindlessPrepassMaskDoubleSidedPso)
                {
                    preDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_prepass_mask_v13", preDesc, &ng.bindlessPrepassMaskDoubleSidedPso);
                }
            }

            // Weather Phase 5++: True 3D Draped Snow Blanket Prepass PSO (320x320 procedural mesh, zero VB/IB)
            if (!ng.bindlessPrepassSnowBlanketPso)
            {
                D3D_SHADER_MACRO sbPreDefs[10] = {};
                const D3D_SHADER_MACRO* sbPreMacroPtr =
                    buildDefines(sbPreDefs, false, true, false, false, false, false);
                char sbPreVsKey[96] = {}, sbPrePsKey[96] = {};
                std::snprintf(sbPreVsKey, sizeof(sbPreVsKey), "bindless_snow_blanket_prepass_vs_r%u_v6",
                    reverseMainDepth ? 1u : 0u);
                std::snprintf(sbPrePsKey, sizeof(sbPrePsKey), "bindless_snow_blanket_prepass_ps_r%u_v6",
                    reverseMainDepth ? 1u : 0u);
                std::vector<std::uint8_t> sbPreVs, sbPrePs;
                if (!firedodoCompileD3D12Sm66BindlessBytecode(
                        dev, sbPreVsKey, bindlessPreHlsl, bindlessPreLen,
                        "VSSnowBlanketPrepassBindlessMain", "vs_6_6", sbPreMacroPtr, sbPreVs) ||
                    !firedodoCompileD3D12Sm66BindlessBytecode(
                        dev, sbPrePsKey, bindlessPreHlsl, bindlessPreLen,
                        "PSDepthThinGBufferVelocitySnowBlanketBindlessMain", "ps_6_6", sbPreMacroPtr, sbPrePs))
                {
                    LL_WARNS("Firedodo") << "[BindlessInit] SnowBlanket prepass shader compile failed; disabling SM 6.6 bindless path." << LL_ENDL;
                    ng.bindlessPipelineInitFailed = true;
                    return true;
                }
                D3D12_GRAPHICS_PIPELINE_STATE_DESC sbPreDesc = {};
                initBindlessPsoDesc(sbPreDesc);
                sbPreDesc.InputLayout = {nullptr, 0u};
                sbPreDesc.VS = {sbPreVs.data(), sbPreVs.size()};
                sbPreDesc.PS = {sbPrePs.data(), sbPrePs.size()};
                sbPreDesc.NumRenderTargets = 3u;
                sbPreDesc.RTVFormats[0] = DXGI_FORMAT_R16G16_FLOAT;
                sbPreDesc.RTVFormats[1] = DXGI_FORMAT_R10G10B10A2_UNORM;
                sbPreDesc.RTVFormats[2] = DXGI_FORMAT_R8G8B8A8_UNORM;
                sbPreDesc.BlendState.RenderTarget[1] = sbPreDesc.BlendState.RenderTarget[0];
                sbPreDesc.BlendState.RenderTarget[2] = sbPreDesc.BlendState.RenderTarget[0];
                sbPreDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                sbPreDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                bindlessPsoBatch.enqueueGraphics(
                    L"bindless_prepass_snow_blanket_v6", sbPreDesc, &ng.bindlessPrepassSnowBlanketPso);
            }

            // Fas 3: Instanced Hashed-Alpha Fur Shell Prepass PSO (exact VS extrusion + velocity + ThinGBuffer)
            if (!ng.bindlessPrepassFurShellPso)
            {
                D3D_SHADER_MACRO furPreDefs[10] = {};
                const D3D_SHADER_MACRO* furPreMacroPtr =
                    buildDefines(furPreDefs, false, true, true, false, false, false);
                char furPreVsKey[96] = {}, furPrePsKey[96] = {};
                std::snprintf(furPreVsKey, sizeof(furPreVsKey), "bindless_fur_shell_prepass_vs_r%u_am%u_v2",
                    reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u);
                std::snprintf(furPrePsKey, sizeof(furPrePsKey), "bindless_fur_shell_prepass_ps_r%u_am%u_v4",
                    reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u);
                std::vector<std::uint8_t> furPreVs, furPrePs;
                if (!firedodoCompileD3D12Sm66BindlessBytecode(
                        dev, furPreVsKey, bindlessPreHlsl, bindlessPreLen,
                        "VSFurShellPrepassBindlessMain", "vs_6_6", furPreMacroPtr, furPreVs) ||
                    !firedodoCompileD3D12Sm66BindlessBytecode(
                        dev, furPrePsKey, bindlessPreHlsl, bindlessPreLen,
                        "PSFurShellPrepassBindlessMain", "ps_6_6", furPreMacroPtr, furPrePs))
                {
                    LL_WARNS("Firedodo") << "[BindlessInit] FurShell prepass shader compile failed; disabling SM 6.6 bindless path." << LL_ENDL;
                    ng.bindlessPipelineInitFailed = true;
                    return true;
                }
                D3D12_GRAPHICS_PIPELINE_STATE_DESC furPreDesc = {};
                initBindlessPsoDesc(furPreDesc);
                furPreDesc.VS = {furPreVs.data(), furPreVs.size()};
                furPreDesc.PS = {furPrePs.data(), furPrePs.size()};
                furPreDesc.NumRenderTargets = 3u;
                furPreDesc.RTVFormats[0] = DXGI_FORMAT_R16G16_FLOAT;
                furPreDesc.RTVFormats[1] = DXGI_FORMAT_R10G10B10A2_UNORM;
                furPreDesc.RTVFormats[2] = DXGI_FORMAT_R8G8B8A8_UNORM;
                furPreDesc.BlendState.RenderTarget[1] = furPreDesc.BlendState.RenderTarget[0];
                furPreDesc.BlendState.RenderTarget[2] = furPreDesc.BlendState.RenderTarget[0];
                furPreDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                furPreDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                bindlessPsoBatch.enqueueGraphics(
                    L"bindless_prepass_fur_shell_v4", furPreDesc, &ng.bindlessPrepassFurShellPso);
            }

            // Shared Bindless Lit / Water / Alpha Vertex + Pixel Bytecode
            D3D_SHADER_MACRO vsDefsArr[10] = {};
            const D3D_SHADER_MACRO* meshVsDefs =
                buildDefines(vsDefsArr, false, true, true, true, false, false);
            D3D_SHADER_MACRO litDefsArr[10] = {};
            const D3D_SHADER_MACRO* litPsDefs =
                buildDefines(litDefsArr, true, true, true, true, true, true);
            auto copyMacrosWithExtras = [](
                const D3D_SHADER_MACRO* src,
                D3D_SHADER_MACRO (&dst)[16],
                std::initializer_list<D3D_SHADER_MACRO> extras) noexcept -> const D3D_SHADER_MACRO*
            {
                std::size_t n = 0u;
                while (src && src[n].Name && n + 1u < 16u)
                {
                    dst[n] = src[n];
                    ++n;
                }
                for (const auto& ex : extras)
                {
                    if (n + 1u < 16u && ex.Name)
                    {
                        dst[n++] = ex;
                    }
                }
                dst[n] = {nullptr, nullptr};
                return dst;
            };
            D3D_SHADER_MACRO alphaOnlyDefsArr[16] = {};
            const D3D_SHADER_MACRO* alphaOnlyPsDefs = copyMacrosWithExtras(
                litPsDefs, alphaOnlyDefsArr, {{"FIREDODO_ALPHA_PASS_ONLY", "1"}});
            D3D_SHADER_MACRO waterDefsArr[10] = {};
            const D3D_SHADER_MACRO* waterPsDefs =
                buildDefines(waterDefsArr, true, true, false, false, false, false);

            char vsKey[96] = {}, waterVsKey[96] = {}, skyVsKey[96] = {}, skyPsKey[96] = {}, litOpKey[96] = {}, litMeshKey[96] = {}, waterKey[96] = {};
            std::snprintf(vsKey, sizeof(vsKey), "bindless_mesh_vs_r%u_am%u_uv%u_v11",
                reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u, pbrRoleUv ? 1u : 0u);
            std::snprintf(waterVsKey, sizeof(waterVsKey), "bindless_water_vs_r%u_am%u_uv%u_v12",
                reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u, pbrRoleUv ? 1u : 0u);
            std::snprintf(skyVsKey, sizeof(skyVsKey), "bindless_sky_vs_r%u_v1",
                reverseMainDepth ? 1u : 0u);
            std::snprintf(skyPsKey, sizeof(skyPsKey), "bindless_sky_ps_%s_r%u_v4",
                rtvTag, reverseMainDepth ? 1u : 0u);
            const bool csmDiagnostic = tCsmShaderProbe && hdrWorldColor;
            std::string csmBindlessOpaqueSource;
            if (csmDiagnostic &&
                (!tCsmShaderProbe(FiredodoNativeCsmProbeRoute::BindlessDepthWrite, bindless3dHlsl,
                    csmBindlessOpaqueSource) || csmBindlessOpaqueSource.empty()))
            {
                return false;
            }
            const char* bindlessOpaqueSource = csmDiagnostic ? csmBindlessOpaqueSource.c_str() : bindless3dHlsl;
            const std::size_t bindlessOpaqueLength = csmDiagnostic ? csmBindlessOpaqueSource.size() : bindless3dLen;
            std::snprintf(litOpKey, sizeof(litOpKey), "bindless_lit_opaque_ps_%s_r%u_am%u_uv%u_e%u_i%u_v55%s",
                rtvTag, reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u,
                pbrRoleUv ? 1u : 0u, pbrEmissiveRgb ? 1u : 0u, pbrCapturedIbl ? 1u : 0u,
                csmDiagnostic ? "_csm_probe2" : "");
            std::snprintf(litMeshKey, sizeof(litMeshKey), "bindless_lit_mesh_ps_%s_r%u_am%u_uv%u_e%u_i%u_v58",
                rtvTag, reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u,
                pbrRoleUv ? 1u : 0u, pbrEmissiveRgb ? 1u : 0u, pbrCapturedIbl ? 1u : 0u);
            char litAlphaDualSrcKey[112] = {};
            std::snprintf(litAlphaDualSrcKey, sizeof(litAlphaDualSrcKey), "bindless_lit_alpha_dualsrc_ps_%s_r%u_am%u_uv%u_e%u_i%u_v45",
                rtvTag, reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u,
                pbrRoleUv ? 1u : 0u, pbrEmissiveRgb ? 1u : 0u, pbrCapturedIbl ? 1u : 0u);
            char litAlphaDualSrcEarlyZKey[112] = {};
            std::snprintf(litAlphaDualSrcEarlyZKey, sizeof(litAlphaDualSrcEarlyZKey), "bindless_lit_alpha_dualsrc_ez_ps_%s_r%u_am%u_uv%u_e%u_i%u_v40",
                rtvTag, reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u,
                pbrRoleUv ? 1u : 0u, pbrEmissiveRgb ? 1u : 0u, pbrCapturedIbl ? 1u : 0u);
            char litAlphaDualSrcEarlyZNoOptKey[120] = {};
            std::snprintf(litAlphaDualSrcEarlyZNoOptKey, sizeof(litAlphaDualSrcEarlyZNoOptKey), "bindless_lit_alpha_dualsrc_ez_noopt_ps_%s_r%u_am%u_uv%u_e%u_i%u_v39",
                rtvTag, reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u,
                pbrRoleUv ? 1u : 0u, pbrEmissiveRgb ? 1u : 0u, pbrCapturedIbl ? 1u : 0u);
            char litAlphaSingleSrcEarlyZKey[112] = {};
            std::snprintf(litAlphaSingleSrcEarlyZKey, sizeof(litAlphaSingleSrcEarlyZKey), "bindless_lit_alpha_singlesrc_ez_ps_%s_r%u_am%u_uv%u_e%u_i%u_v38",
                rtvTag, reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u,
                pbrRoleUv ? 1u : 0u, pbrEmissiveRgb ? 1u : 0u, pbrCapturedIbl ? 1u : 0u);
            char riggedAlphaCoreDepthKey[112] = {};
            std::snprintf(riggedAlphaCoreDepthKey, sizeof(riggedAlphaCoreDepthKey), "bindless_rigged_alpha_core_depth_ps_%s_r%u_am%u_uv%u_v2",
                rtvTag, reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u, pbrRoleUv ? 1u : 0u);
            std::snprintf(waterKey, sizeof(waterKey), "bindless_water_ps_%s_r%u_v39",
                rtvTag, reverseMainDepth ? 1u : 0u);

            std::vector<std::uint8_t> meshVs, skyVs, skyPs, waterVs, litOpPs, litMeshPs, litAlphaDualSrcPs, litAlphaDualSrcEarlyZPs, litAlphaDualSrcEarlyZNoOptPs, litAlphaSingleSrcEarlyZPs, riggedAlphaCoreDepthPs, waterPs;
            bool opaqueShaderCompiled = true;
            const char* failedCoreEntry = nullptr;
            if (!firedodoCompileD3D12Sm66BindlessBytecode(
                    dev, vsKey, bindless3dHlsl, bindless3dLen,
                    "VSLitMeshBindlessMain", "vs_6_6", meshVsDefs, meshVs))
            {
                failedCoreEntry = "VSLitMeshBindlessMain";
            }
            else if (!firedodoCompileD3D12Sm66BindlessBytecode(
                    dev, skyVsKey, bindless3dHlsl, bindless3dLen,
                    "VSSkyMain", "vs_6_6", waterPsDefs, skyVs))
            {
                failedCoreEntry = "VSSkyMain";
            }
            else if (!firedodoCompileD3D12Sm66BindlessBytecode(
                    dev, skyPsKey, bindless3dHlsl, bindless3dLen,
                    "PSSkyMain", "ps_6_6", waterPsDefs, skyPs))
            {
                failedCoreEntry = "PSSkyMain";
            }
            else if (!firedodoCompileD3D12Sm66BindlessBytecode(
                    dev, waterVsKey, bindless3dHlsl, bindless3dLen,
                    "VSWaterBindlessMain", "vs_6_6", meshVsDefs, waterVs))
            {
                failedCoreEntry = "VSWaterBindlessMain";
            }
            else if (!(opaqueShaderCompiled = firedodoCompileD3D12Sm66BindlessBytecode(
                    dev, litOpKey, bindlessOpaqueSource, bindlessOpaqueLength,
                    "PSLitOpaqueBindlessMain", "ps_6_6", litPsDefs, litOpPs)))
            {
                failedCoreEntry = "PSLitOpaqueBindlessMain";
            }
            else if (!firedodoCompileD3D12Sm66BindlessBytecode(
                    dev, litMeshKey, bindless3dHlsl, bindless3dLen,
                    "PSLitMeshBindlessMain", "ps_6_6", litPsDefs, litMeshPs))
            {
                failedCoreEntry = "PSLitMeshBindlessMain";
            }
            else if (!firedodoCompileD3D12Sm66BindlessBytecode(
                    dev, litAlphaDualSrcKey, bindless3dHlsl, bindless3dLen,
                    "PSLitAlphaDualSrcBindlessMain", "ps_6_6", litPsDefs, litAlphaDualSrcPs))
            {
                failedCoreEntry = "PSLitAlphaDualSrcBindlessMain";
            }
            else if (!firedodoCompileD3D12Sm66BindlessBytecode(
                    dev, litAlphaDualSrcEarlyZKey, bindless3dHlsl, bindless3dLen,
                    "PSLitAlphaDualSrcEarlyZBindlessMain", "ps_6_6", alphaOnlyPsDefs, litAlphaDualSrcEarlyZPs))
            {
                failedCoreEntry = "PSLitAlphaDualSrcEarlyZBindlessMain";
            }
            else if (!firedodoCompileD3D12Sm66BindlessBytecode(
                    dev, litAlphaDualSrcEarlyZNoOptKey, bindless3dHlsl, bindless3dLen,
                    "PSLitAlphaDualSrcEarlyZNoOptDepthBindlessMain", "ps_6_6", alphaOnlyPsDefs, litAlphaDualSrcEarlyZNoOptPs))
            {
                failedCoreEntry = "PSLitAlphaDualSrcEarlyZNoOptDepthBindlessMain";
            }
            else if (!firedodoCompileD3D12Sm66BindlessBytecode(
                    dev, litAlphaSingleSrcEarlyZKey, bindless3dHlsl, bindless3dLen,
                    "PSLitAlphaSingleSrcEarlyZBindlessMain", "ps_6_6", alphaOnlyPsDefs, litAlphaSingleSrcEarlyZPs))
            {
                failedCoreEntry = "PSLitAlphaSingleSrcEarlyZBindlessMain";
            }
            else if (!firedodoCompileD3D12Sm66BindlessBytecode(
                    dev, riggedAlphaCoreDepthKey, bindless3dHlsl, bindless3dLen,
                    "PSRiggedAlphaCoreDepthBindlessMain", "ps_6_6", litPsDefs, riggedAlphaCoreDepthPs))
            {
                failedCoreEntry = "PSRiggedAlphaCoreDepthBindlessMain";
            }
            else if (!firedodoCompileD3D12Sm66BindlessBytecode(
                    dev, waterKey, bindless3dHlsl, bindless3dLen,
                    "PSWaterBindlessMain", "ps_6_6", waterPsDefs, waterPs))
            {
                failedCoreEntry = "PSWaterBindlessMain";
            }
            if (failedCoreEntry != nullptr)
            {
                if (csmDiagnostic && !opaqueShaderCompiled) return false;
                LL_WARNS("Firedodo") << "[BindlessInit] Core bindless shader compile failed (entry=" << failedCoreEntry
                                     << ", rtv=" << rtvTag << "); disabling SM 6.6 bindless path." << LL_ENDL;
                ng.bindlessPipelineInitFailed = true;
                return true;
            }

            if (!ng.bindlessSkyPso)
            {
                D3D12_GRAPHICS_PIPELINE_STATE_DESC skyDesc = {};
                initBindlessPsoDesc(skyDesc);
                skyDesc.InputLayout = {nullptr, 0u};
                skyDesc.VS = {skyVs.data(), skyVs.size()};
                skyDesc.PS = {skyPs.data(), skyPs.size()};
                skyDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
                bindlessPsoBatch.enqueueGraphics(L"bindless_sky", skyDesc, &ng.bindlessSkyPso);
            }

            // Weather Phase 5++: True 3D Draped Snow Blanket Lit PSOs (Zero-Write EQUAL + Depth-Write fallback)
            if (!ng.bindlessLitSnowBlanketZeroWritePso || !ng.bindlessLitSnowBlanketDepthWritePso)
            {
                const char* sbLitSrc = firedodoGetBindlessSpecializedLitMeshPsHlsl(0u);
                const std::size_t sbLitLen = sbLitSrc ? std::strlen(sbLitSrc) : 0u;
                auto appendSnowBlanketMacro = [](D3D_SHADER_MACRO (&defs)[10]) noexcept {
                    for (std::size_t i = 0u; i + 1u < 10u; ++i)
                    {
                        if (defs[i].Name == nullptr)
                        {
                            defs[i] = {"FIREDODO_SNOW_BLANKET_PASS", "1"};
                            defs[i + 1u] = {nullptr, nullptr};
                            break;
                        }
                    }
                };
                D3D_SHADER_MACRO sbVsDefs[10] = {};
                (void)buildDefines(sbVsDefs, false, true, false, false, false, false);
                appendSnowBlanketMacro(sbVsDefs);
                D3D_SHADER_MACRO sbPsZwDefs[10] = {};
                (void)buildDefines(sbPsZwDefs, true, true, false, false, false, true, true);
                appendSnowBlanketMacro(sbPsZwDefs);
                D3D_SHADER_MACRO sbPsDwDefs[10] = {};
                (void)buildDefines(sbPsDwDefs, true, true, false, false, false, true, false);
                appendSnowBlanketMacro(sbPsDwDefs);

                char sbLitVsKey[112] = {}, sbLitZwPsKey[112] = {}, sbLitDwPsKey[112] = {};
                std::snprintf(sbLitVsKey, sizeof(sbLitVsKey), "bindless_snow_blanket_lit_vs_r%u_v6",
                    reverseMainDepth ? 1u : 0u);
                std::snprintf(sbLitZwPsKey, sizeof(sbLitZwPsKey), "bindless_snow_blanket_lit_zw_ps_%s_r%u_i%u_v9",
                    rtvTag, reverseMainDepth ? 1u : 0u, pbrCapturedIbl ? 1u : 0u);
                std::snprintf(sbLitDwPsKey, sizeof(sbLitDwPsKey), "bindless_snow_blanket_lit_dw_ps_%s_r%u_i%u_v9",
                    rtvTag, reverseMainDepth ? 1u : 0u, pbrCapturedIbl ? 1u : 0u);

                std::vector<std::uint8_t> sbLitVs, sbLitZwPs, sbLitDwPs;
                if (!firedodoCompileD3D12Sm66BindlessBytecode(
                        dev, sbLitVsKey, sbLitSrc, sbLitLen,
                        "VSSnowBlanketLitBindlessMain", "vs_6_6", sbVsDefs, sbLitVs) ||
                    !firedodoCompileD3D12Sm66BindlessBytecode(
                        dev, sbLitZwPsKey, sbLitSrc, sbLitLen,
                        "PSSnowBlanketLitBindlessMain", "ps_6_6", sbPsZwDefs, sbLitZwPs) ||
                    !firedodoCompileD3D12Sm66BindlessBytecode(
                        dev, sbLitDwPsKey, sbLitSrc, sbLitLen,
                        "PSSnowBlanketLitBindlessMain", "ps_6_6", sbPsDwDefs, sbLitDwPs))
                {
                    LL_WARNS("Firedodo") << "[BindlessInit] SnowBlanket lit shader compile failed; disabling SM 6.6 bindless path." << LL_ENDL;
                    ng.bindlessPipelineInitFailed = true;
                    return true;
                }
                if (!ng.bindlessLitSnowBlanketZeroWritePso)
                {
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC sbZw = {};
                    initBindlessPsoDesc(sbZw);
                    sbZw.InputLayout = {nullptr, 0u};
                    sbZw.VS = {sbLitVs.data(), sbLitVs.size()};
                    sbZw.PS = {sbLitZwPs.data(), sbLitZwPs.size()};
                    sbZw.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                    sbZw.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
                    sbZw.DepthStencilState.DepthFunc = mainDepthCompare;
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_lit_snow_blanket_zw_v9", sbZw, &ng.bindlessLitSnowBlanketZeroWritePso);
                }
                if (!ng.bindlessLitSnowBlanketDepthWritePso)
                {
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC sbDw = {};
                    initBindlessPsoDesc(sbDw);
                    sbDw.InputLayout = {nullptr, 0u};
                    sbDw.VS = {sbLitVs.data(), sbLitVs.size()};
                    sbDw.PS = {sbLitDwPs.data(), sbLitDwPs.size()};
                    sbDw.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                    sbDw.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                    sbDw.DepthStencilState.DepthFunc = mainDepthCompare;
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_lit_snow_blanket_dw_v9", sbDw, &ng.bindlessLitSnowBlanketDepthWritePso);
                }
            }

            // Fas 3: Instanced Hashed-Alpha Fur Shell Lit PSOs (Zero-Write EQUAL after Prepass + Depth-Write fallback)
            if (!ng.bindlessLitFurShellZeroWritePso || !ng.bindlessLitFurShellDepthWritePso)
            {
                const char* furLitSrc = firedodoGetBindlessSpecializedLitMeshPsHlsl(0u);
                const std::size_t furLitLen = std::strlen(furLitSrc);
                auto appendFurShellMacro = [](D3D_SHADER_MACRO defs[10]) {
                    for (int di = 0; di < 9; ++di)
                    {
                        if (!defs[di].Name)
                        {
                            defs[di] = {"FIREDODO_FUR_SHELL_PASS", "1"};
                            defs[di + 1] = {nullptr, nullptr};
                            break;
                        }
                    }
                };
                D3D_SHADER_MACRO furVsDefs[10] = {};
                (void)buildDefines(furVsDefs, false, true, true, true, false, false);
                appendFurShellMacro(furVsDefs);
                D3D_SHADER_MACRO furPsZwDefs[10] = {};
                (void)buildDefines(furPsZwDefs, true, true, true, true, true, true, true);
                appendFurShellMacro(furPsZwDefs);
                D3D_SHADER_MACRO furPsDwDefs[10] = {};
                (void)buildDefines(furPsDwDefs, true, true, true, true, true, true, false);
                appendFurShellMacro(furPsDwDefs);

                char furLitVsKey[112] = {}, furLitZwPsKey[112] = {}, furLitDwPsKey[112] = {};
                std::snprintf(furLitVsKey, sizeof(furLitVsKey), "bindless_fur_shell_lit_vs_r%u_am%u_uv%u_v2",
                    reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u, pbrRoleUv ? 1u : 0u);
                std::snprintf(furLitZwPsKey, sizeof(furLitZwPsKey), "bindless_fur_shell_lit_zw_ps_%s_r%u_am%u_uv%u_e%u_i%u_v4",
                    rtvTag, reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u,
                    pbrRoleUv ? 1u : 0u, pbrEmissiveRgb ? 1u : 0u, pbrCapturedIbl ? 1u : 0u);
                std::snprintf(furLitDwPsKey, sizeof(furLitDwPsKey), "bindless_fur_shell_lit_dw_ps_%s_r%u_am%u_uv%u_e%u_i%u_v4",
                    rtvTag, reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u,
                    pbrRoleUv ? 1u : 0u, pbrEmissiveRgb ? 1u : 0u, pbrCapturedIbl ? 1u : 0u);

                std::vector<std::uint8_t> furLitVs, furLitZwPs, furLitDwPs;
                if (!firedodoCompileD3D12Sm66BindlessBytecode(
                        dev, furLitVsKey, furLitSrc, furLitLen,
                        "VSFurShellLitBindlessMain", "vs_6_6", furVsDefs, furLitVs) ||
                    !firedodoCompileD3D12Sm66BindlessBytecode(
                        dev, furLitZwPsKey, furLitSrc, furLitLen,
                        "PSFurShellLitBindlessMain", "ps_6_6", furPsZwDefs, furLitZwPs) ||
                    !firedodoCompileD3D12Sm66BindlessBytecode(
                        dev, furLitDwPsKey, furLitSrc, furLitLen,
                        "PSFurShellLitBindlessMain", "ps_6_6", furPsDwDefs, furLitDwPs))
                {
                    LL_WARNS("Firedodo") << "[BindlessInit] FurShell lit shader compile failed; disabling SM 6.6 bindless path." << LL_ENDL;
                    ng.bindlessPipelineInitFailed = true;
                    return true;
                }
                if (!ng.bindlessLitFurShellZeroWritePso)
                {
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC furZw = {};
                    initBindlessPsoDesc(furZw);
                    furZw.VS = {furLitVs.data(), furLitVs.size()};
                    furZw.PS = {furLitZwPs.data(), furLitZwPs.size()};
                    furZw.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                    furZw.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
                    furZw.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_EQUAL;
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_lit_fur_shell_zw_v4", furZw, &ng.bindlessLitFurShellZeroWritePso);
                }
                if (!ng.bindlessLitFurShellDepthWritePso)
                {
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC furDw = {};
                    initBindlessPsoDesc(furDw);
                    furDw.VS = {furLitVs.data(), furLitVs.size()};
                    furDw.PS = {furLitDwPs.data(), furLitDwPs.size()};
                    furDw.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                    furDw.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                    furDw.DepthStencilState.DepthFunc = mainDepthCompare;
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_lit_fur_shell_dw_v4", furDw, &ng.bindlessLitFurShellDepthWritePso);
                }
            }

            // Specialized Zero-Write Lit-Mesh PSOs [0..3]
            for (U32 kind = 0u; kind < 4u; ++kind)
            {
                if (ng.bindlessLitOpaqueZeroWritePso[kind] &&
                    (!sOpaqueBackCullEnabled || ng.bindlessLitOpaqueZeroWriteDoubleSidedPso[kind]))
                {
                    continue;
                }
                const char* specSrc = firedodoGetBindlessSpecializedLitMeshPsHlsl(kind);
                std::string testSource;
                if (csmDiagnostic)
                {
                    const auto route = static_cast<FiredodoNativeCsmProbeRoute>(
                        static_cast<unsigned>(FiredodoNativeCsmProbeRoute::BindlessKind0) + kind);
                    if (!specSrc || !tCsmShaderProbe(route, specSrc, testSource) || testSource.empty())
                    {
                        return false;
                    }
                    specSrc = testSource.c_str();
                }
                const std::size_t specLen = specSrc ? std::strlen(specSrc) : 0u;
                D3D_SHADER_MACRO specDefsArr[10] = {};
                const D3D_SHADER_MACRO* specDefs = buildDefines(
                    specDefsArr, true, true, true, true,
                    pbrEmissiveRgb && (kind == 0u || kind == 3u),
                    true, true);
                char specKey[112] = {};
                std::snprintf(
                    specKey, sizeof(specKey),
                    "bindless_spec_zw_k%u_%s_r%u_am%u_uv%u_e%u_i%u_v42%s",
                    kind, rtvTag, reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u,
                    pbrRoleUv ? 1u : 0u, pbrEmissiveRgb ? 1u : 0u, pbrCapturedIbl ? 1u : 0u,
                    csmDiagnostic ? "_csm_probe2" : "");
                std::vector<std::uint8_t> specPsBytes;
                if (!firedodoCompileD3D12Sm66BindlessBytecode(
                        dev, specKey, specSrc, specLen,
                        "PSLitOpaqueBindlessMain", "ps_6_6", specDefs, specPsBytes))
                {
                    if (csmDiagnostic) return false;
                    LL_WARNS("Firedodo") << "[BindlessInit] Specialized opaque PS compile failed (" << specKey << "); disabling SM 6.6 bindless path." << LL_ENDL;
                    ng.bindlessPipelineInitFailed = true;
                    return true;
                }
                D3D12_GRAPHICS_PIPELINE_STATE_DESC zwDesc = {};
                initBindlessPsoDesc(zwDesc);
                zwDesc.RasterizerState.CullMode = opaqueCullMode;
                zwDesc.VS = {meshVs.data(), meshVs.size()};
                zwDesc.PS = {specPsBytes.data(), specPsBytes.size()};
                zwDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
                zwDesc.DepthStencilState.DepthFunc = mainDepthCompare;
                if (!ng.bindlessLitOpaqueZeroWritePso[kind])
                {
                    bindlessPsoBatch.enqueueGraphics(
                        sOpaqueBackCullEnabled ? L"bindless_lit_opaque_zw_bc" : L"bindless_lit_opaque_zw",
                        zwDesc, &ng.bindlessLitOpaqueZeroWritePso[kind], nullptr, csmDiagnostic);
                }
                if (sOpaqueBackCullEnabled && !ng.bindlessLitOpaqueZeroWriteDoubleSidedPso[kind])
                {
                    zwDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_lit_opaque_zw", zwDesc,
                        &ng.bindlessLitOpaqueZeroWriteDoubleSidedPso[kind], nullptr, csmDiagnostic);
                }
            }

            // Fallback Depth-Write Lit Opaque PSO
            if (!ng.bindlessLitMeshFallbackPso ||
                (sOpaqueBackCullEnabled && !ng.bindlessLitMeshFallbackDoubleSidedPso))
            {
                D3D12_GRAPHICS_PIPELINE_STATE_DESC d = {};
                initBindlessPsoDesc(d);
                d.RasterizerState.CullMode = opaqueCullMode;
                d.VS = {meshVs.data(), meshVs.size()};
                d.PS = {litOpPs.data(), litOpPs.size()};
                d.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                if (!ng.bindlessLitMeshFallbackPso)
                {
                    bindlessPsoBatch.enqueueGraphics(
                        sOpaqueBackCullEnabled ? L"bindless_lit_mesh_fallback_bc" : L"bindless_lit_mesh_fallback",
                        d, &ng.bindlessLitMeshFallbackPso, nullptr, csmDiagnostic);
                }
                if (sOpaqueBackCullEnabled && !ng.bindlessLitMeshFallbackDoubleSidedPso)
                {
                    d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_lit_mesh_fallback", d,
                        &ng.bindlessLitMeshFallbackDoubleSidedPso, nullptr, csmDiagnostic);
                }
            }

            // AlphaMask Zero-Write + Depth-Write PSOs (OpenGL GL_CULL_FACE parity with paired double-sided PSOs)
            if (!ng.bindlessAlphaMaskZeroWritePso || !ng.bindlessAlphaMaskDepthWritePso ||
                (sOpaqueBackCullEnabled &&
                 (!ng.bindlessAlphaMaskZeroWriteDoubleSidedPso || !ng.bindlessAlphaMaskDepthWriteDoubleSidedPso)))
            {
                std::vector<std::uint8_t> litMeshZwPs;
                if (!ng.bindlessAlphaMaskZeroWritePso ||
                    (sOpaqueBackCullEnabled && !ng.bindlessAlphaMaskZeroWriteDoubleSidedPso))
                {
                    D3D_SHADER_MACRO litMeshZwBaseArr[10] = {};
                    const D3D_SHADER_MACRO* litMeshZwBase =
                        buildDefines(litMeshZwBaseArr, true, true, true, true, true, true, true);
                    D3D_SHADER_MACRO litMeshZwDefsArr[16] = {};
                    const D3D_SHADER_MACRO* litMeshZwDefs = copyMacrosWithExtras(
                        litMeshZwBase, litMeshZwDefsArr, {{"FIREDODO_OPAQUE_MASK_PASS_ONLY", "1"}});
                    char litMeshZwKey[112] = {};
                    std::snprintf(
                        litMeshZwKey, sizeof(litMeshZwKey),
                        "bindless_lit_mesh_zw_ps_%s_r%u_am%u_uv%u_e%u_i%u_v50",
                        rtvTag, reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u,
                        pbrRoleUv ? 1u : 0u, pbrEmissiveRgb ? 1u : 0u, pbrCapturedIbl ? 1u : 0u);
                    if (!firedodoCompileD3D12Sm66BindlessBytecode(
                            dev, litMeshZwKey, bindless3dHlsl, bindless3dLen,
                            "PSLitMeshBindlessMain", "ps_6_6", litMeshZwDefs, litMeshZwPs))
                    {
                        LL_WARNS("Firedodo") << "[BindlessInit] AlphaMask ZW shader compile failed (" << litMeshZwKey << "); disabling SM 6.6 bindless path." << LL_ENDL;
                        ng.bindlessPipelineInitFailed = true;
                        return true;
                    }
                }
                D3D12_GRAPHICS_PIPELINE_STATE_DESC mkDesc = {};
                initBindlessPsoDesc(mkDesc);
                mkDesc.VS = {meshVs.data(), meshVs.size()};
                mkDesc.PS = {litMeshZwPs.data(), litMeshZwPs.size()};
                mkDesc.RasterizerState.CullMode = opaqueCullMode;
                mkDesc.RasterizerState.DepthBias = mainDepthBiasSign * (-1);
                mkDesc.RasterizerState.DepthBiasClamp = mainDepthBiasFloatSign * (-0.000002f);
                mkDesc.RasterizerState.SlopeScaledDepthBias = 0.0f;
                mkDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
                // Bit-exact match against bindlessPrepassMaskPso (same precise VS + DepthBias):
                // EQUAL rejects 100% of transparent foliage/cutout pixels in Hardware Early-Z.
                mkDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_EQUAL;
                if (!ng.bindlessAlphaMaskZeroWritePso)
                {
                    bindlessPsoBatch.enqueueGraphics(
                        sOpaqueBackCullEnabled ? L"bindless_alpha_mask_zw_bc_v2" : L"bindless_alpha_mask_zw_v2",
                        mkDesc, &ng.bindlessAlphaMaskZeroWritePso);
                }
                if (sOpaqueBackCullEnabled && !ng.bindlessAlphaMaskZeroWriteDoubleSidedPso)
                {
                    mkDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_alpha_mask_zw_v2", mkDesc, &ng.bindlessAlphaMaskZeroWriteDoubleSidedPso);
                }
                mkDesc.PS = {litMeshPs.data(), litMeshPs.size()};
                mkDesc.RasterizerState.CullMode = opaqueCullMode;
                mkDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                mkDesc.DepthStencilState.DepthFunc = mainDepthCompare;
                if (!ng.bindlessAlphaMaskDepthWritePso)
                {
                    bindlessPsoBatch.enqueueGraphics(
                        sOpaqueBackCullEnabled ? L"bindless_alpha_mask_dw_bc" : L"bindless_alpha_mask_dw",
                        mkDesc, &ng.bindlessAlphaMaskDepthWritePso);
                }
                if (sOpaqueBackCullEnabled && !ng.bindlessAlphaMaskDepthWriteDoubleSidedPso)
                {
                    mkDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_alpha_mask_dw", mkDesc, &ng.bindlessAlphaMaskDepthWriteDoubleSidedPso);
                }
            }

            if (!ng.bindlessPlanarMirrorOpaquePso || !ng.bindlessPlanarMirrorAlphaMaskPso)
            {
                std::vector<std::uint8_t> pmOpPs;
                if (!ng.bindlessPlanarMirrorOpaquePso)
                {
                    D3D_SHADER_MACRO pmOpDefsArr[10] = {};
                    const D3D_SHADER_MACRO* pmOpDefs =
                        buildDefines(pmOpDefsArr, true, true, true, true, true, true, false, true);
                    char pmOpKey[112] = {};
                    std::snprintf(
                        pmOpKey, sizeof(pmOpKey),
                        "bindless_planar_mirror_op_ps_%s_r%u_am%u_uv%u_e%u_i%u_v21%s",
                        rtvTag, reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u,
                        pbrRoleUv ? 1u : 0u, pbrEmissiveRgb ? 1u : 0u, pbrCapturedIbl ? 1u : 0u,
                        csmDiagnostic ? "_csm_probe2" : "");
                    if (!firedodoCompileD3D12Sm66BindlessBytecode(
                            dev, pmOpKey, bindlessOpaqueSource, bindlessOpaqueLength,
                            "PSLitOpaqueBindlessMain", "ps_6_6", pmOpDefs, pmOpPs))
                    {
                        if (csmDiagnostic) return false;
                        LL_WARNS("Firedodo") << "[BindlessInit] Planar mirror opaque PS compile failed (" << pmOpKey << "); disabling SM 6.6 bindless path." << LL_ENDL;
                        ng.bindlessPipelineInitFailed = true;
                        return true;
                    }
                }
                D3D12_GRAPHICS_PIPELINE_STATE_DESC pmOpDesc = {};
                initBindlessPsoDesc(pmOpDesc);
                pmOpDesc.VS = {meshVs.data(), meshVs.size()};
                pmOpDesc.PS = {pmOpPs.data(), pmOpPs.size()};
                pmOpDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                pmOpDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                if (!ng.bindlessPlanarMirrorOpaquePso)
                {
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_planar_mirror_opaque", pmOpDesc,
                        &ng.bindlessPlanarMirrorOpaquePso, nullptr, csmDiagnostic);
                }

                D3D12_GRAPHICS_PIPELINE_STATE_DESC pmMkDesc = {};
                initBindlessPsoDesc(pmMkDesc);
                pmMkDesc.VS = {meshVs.data(), meshVs.size()};
                pmMkDesc.PS = {litMeshPs.data(), litMeshPs.size()};
                pmMkDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                pmMkDesc.RasterizerState.DepthBias = mainDepthBiasSign * (-1);
                pmMkDesc.RasterizerState.DepthBiasClamp = mainDepthBiasFloatSign * (-0.000002f);
                pmMkDesc.RasterizerState.SlopeScaledDepthBias = 0.0f;
                pmMkDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                if (!ng.bindlessPlanarMirrorAlphaMaskPso)
                {
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_planar_mirror_alpha_mask", pmMkDesc,
                        &ng.bindlessPlanarMirrorAlphaMaskPso, nullptr, csmDiagnostic);
                }
            }

            // Water PSO
            if (!ng.bindlessWaterPso)
            {
                D3D12_GRAPHICS_PIPELINE_STATE_DESC wDesc = {};
                initBindlessPsoDesc(wDesc);
                wDesc.VS = {waterVs.data(), waterVs.size()};
                wDesc.PS = {waterPs.data(), waterPs.size()};
                wDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
                auto& rt0 = wDesc.BlendState.RenderTarget[0];
                rt0.BlendEnable = TRUE;
                rt0.SrcBlend = D3D12_BLEND_SRC_ALPHA;
                rt0.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
                // R85 (A4): Preserve opaque worldHdr.a prim-glow mask through water/alpha blending.
                rt0.SrcBlendAlpha = D3D12_BLEND_ZERO;
                rt0.DestBlendAlpha = D3D12_BLEND_ONE;
                bindlessPsoBatch.enqueueGraphics(L"bindless_water", wDesc, &ng.bindlessWaterPso);
            }

            // 2-Pass Rigged Hair Core & Fringe PSOs (Wildfire R159c: dual-source alpha-glow write)
            if (!ng.bindlessRiggedAlphaCorePso || !ng.bindlessRiggedAlphaFringePso)
            {
                D3D12_GRAPHICS_PIPELINE_STATE_DESC hairDesc = {};
                initBindlessPsoDesc(hairDesc);
                hairDesc.VS = {meshVs.data(), meshVs.size()};
                // Depth-only Core pass writes zero color targets (RenderTargetWriteMask = 0u);
                // Paket J: use lightweight zero-UAV PSRiggedAlphaCoreDepthBindlessMain so Pass 5 drops
                // uber-shader register pressure and keeps hardware Hi-Z pre-rejection active.
                hairDesc.PS = {riggedAlphaCoreDepthPs.data(), riggedAlphaCoreDepthPs.size()};
                hairDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                // R109: Remove excessive -1/256 slope & -0.00002 clamp depth bias on rigged alpha PSOs
                // so BoM/alpha-blend bodies never pull 1-7mm forward through tight-fitting opaque clothing,
                // while retaining 1-ULP (-0.000001f clamp) bias for exact coplanar decals/eyeshadow.
                hairDesc.RasterizerState.DepthBias = mainDepthBiasSign * (-1);
                hairDesc.RasterizerState.DepthBiasClamp = mainDepthBiasFloatSign * (-0.000001f);
                hairDesc.RasterizerState.SlopeScaledDepthBias = 0.0f;
                // Paket 4: Core pass is Depth-Only (no color write / no 10% background blend leak at alpha=0.90);
                // Fringe pass shades the entire [0.004..1.0] hair alpha range cleanly against DepthFunc >= / <=.
                hairDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                auto& rt0 = hairDesc.BlendState.RenderTarget[0];
                rt0.BlendEnable = FALSE;
                rt0.RenderTargetWriteMask = 0u;
                if (!ng.bindlessRiggedAlphaCorePso)
                {
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_rigged_alpha_core", hairDesc, &ng.bindlessRiggedAlphaCorePso);
                }

                // Paket J: Pass 6 Fringe has DepthWriteMask=ZERO; bind [earlydepthstencil] PS so hardware
                // Early-Z rejects occluded hair layers behind Pass 5 Core and opaque bodies/walls.
                hairDesc.PS = {litAlphaDualSrcEarlyZPs.data(), litAlphaDualSrcEarlyZPs.size()};
                hairDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
                rt0.BlendEnable = TRUE;
                rt0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                rt0.SrcBlend = D3D12_BLEND_SRC_ALPHA;
                rt0.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
                rt0.SrcBlendAlpha = D3D12_BLEND_SRC1_ALPHA;
                rt0.DestBlendAlpha = D3D12_BLEND_ONE;
                rt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                if (!ng.bindlessRiggedAlphaFringePso)
                {
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_rigged_alpha_fringe", hairDesc, &ng.bindlessRiggedAlphaFringePso);
                }
            }

            // AlphaDepthPrepass & Ordered Rigged PBR Geometric Alpha PSOs
            if (!ng.bindlessAlphaDepthPrepassPso || (wantRiggedGeomAlpha && !ng.bindlessRiggedPbrGeometricAlphaPso))
            {
                D3D12_GRAPHICS_PIPELINE_STATE_DESC apDesc = {};
                initBindlessPsoDesc(apDesc);
                apDesc.VS = {meshVs.data(), meshVs.size()};
                apDesc.PS = {litAlphaDualSrcPs.data(), litAlphaDualSrcPs.size()};
                apDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                apDesc.RasterizerState.DepthBias = mainDepthBiasSign * (-1);
                apDesc.RasterizerState.DepthBiasClamp = mainDepthBiasFloatSign * (-0.000001f);
                apDesc.RasterizerState.SlopeScaledDepthBias = 0.0f;
                auto& rt0 = apDesc.BlendState.RenderTarget[0];
                rt0.BlendEnable = TRUE;
                rt0.SrcBlend = D3D12_BLEND_SRC_ALPHA;
                rt0.DestBlend = D3D12_BLEND_SRC1_COLOR; // 1 - opacity, times what glass lets through
                rt0.SrcBlendAlpha = D3D12_BLEND_SRC1_ALPHA;
                rt0.DestBlendAlpha = D3D12_BLEND_ONE;
                rt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                if (!ng.bindlessAlphaDepthPrepassPso)
                {
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_alpha_depth_prepass", apDesc, &ng.bindlessAlphaDepthPrepassPso);
                }
                if (wantRiggedGeomAlpha && !ng.bindlessRiggedPbrGeometricAlphaPso)
                {
                    apDesc.RasterizerState.DepthBias = mainDepthBiasSign * (-1);
                    apDesc.RasterizerState.DepthBiasClamp = mainDepthBiasFloatSign * (-0.000001f);
                    apDesc.RasterizerState.SlopeScaledDepthBias = 0.0f;
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_rigged_pbr_geom_alpha", apDesc, &ng.bindlessRiggedPbrGeometricAlphaPso);
                }
            }

            // Standard Alpha-Blend + Specialized Unlit/World-Legacy/World-PBR Alpha + Dedicated FurShell Alpha + Mirror Glass Premultiplied Alpha + PBR Geometric Alpha + PBR Back-Cull Alpha + Wave 2B Custom/Additive Blend PSOs
            if (!ng.bindlessAlphaPso ||
                !ng.bindlessAlphaUnlitPso ||
                !ng.bindlessAlphaUnlitBackCullPso ||
                !ng.bindlessAlphaUnlitAddSrcAlphaPso ||
                !ng.bindlessAlphaUnlitAddOneOnePso ||
                !ng.bindlessAlphaLegacyWorldPso ||
                !ng.bindlessAlphaLegacyWorldBackCullPso ||
                !ng.bindlessAlphaPbrWorldPso ||
                !ng.bindlessAlphaPbrWorldBackCullPso ||
                !ng.bindlessFurShellAlphaPso ||
                !ng.bindlessMirrorGlassAlphaPso ||
                !st.bindlessPreWaterAlphaDepthPso ||
                !ng.bindlessAlphaAdditiveSrcAlphaPso ||
                !ng.bindlessAlphaAdditiveOneOnePso ||
                !ng.bindlessAlphaModulatePso ||
                (wantGeomAlpha && !ng.bindlessPbrGeometricAlphaPso) ||
                (wantAlphaSidedness && !ng.bindlessPbrAlphaBackCullPso))
            {
                D3D12_GRAPHICS_PIPELINE_STATE_DESC aDesc = {};
                initBindlessPsoDesc(aDesc);
                aDesc.VS = {meshVs.data(), meshVs.size()};
                // Paket J: All standard/additive/PBR alpha-blend PSOs below have DepthWriteMask=ZERO;
                // use [earlydepthstencil] PS so the mip-feedback UAV never disables Early-Z culling.
                aDesc.PS = {litAlphaDualSrcEarlyZPs.data(), litAlphaDualSrcEarlyZPs.size()};
                aDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
                aDesc.RasterizerState.DepthBias = mainDepthBiasSign * (-1);
                aDesc.RasterizerState.DepthBiasClamp = mainDepthBiasFloatSign * (-0.00002f);
                aDesc.RasterizerState.SlopeScaledDepthBias = mainDepthBiasFloatSign * (-1.0f / 256.0f);
                auto& rt0 = aDesc.BlendState.RenderTarget[0];
                rt0.BlendEnable = TRUE;
                rt0.SrcBlend = D3D12_BLEND_SRC_ALPHA;
                rt0.DestBlend = D3D12_BLEND_SRC1_COLOR; // 1 - opacity, times what glass lets through
                // Wildfire R159c: Dual-source alpha blend writes outAlpha * hdrGlowMask into worldHdr.a
                // while preserving existing opaque glow (src1.a == 0 on non-glowing transparent glass).
                rt0.SrcBlendAlpha = D3D12_BLEND_SRC1_ALPHA;
                rt0.DestBlendAlpha = D3D12_BLEND_ONE;
                rt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                if (!ng.bindlessAlphaPso)
                {
                    bindlessPsoBatch.enqueueGraphics(L"bindless_alpha", aDesc, &ng.bindlessAlphaPso);
                }
                if (!ng.bindlessAlphaUnlitPso ||
                    !ng.bindlessAlphaUnlitBackCullPso ||
                    !ng.bindlessAlphaUnlitAddSrcAlphaPso ||
                    !ng.bindlessAlphaUnlitAddOneOnePso)
                {
                    // Compact (~34 KB vs 433 KB) Fullbright / Unlit Alpha PSOs for high SM wave occupancy
                    // on club neon signs, light beams, glow halos, and unlit additive particles.
                    D3D_SHADER_MACRO unlitDefsArr[16] = {};
                    const D3D_SHADER_MACRO* unlitDefs = copyMacrosWithExtras(
                        litPsDefs, unlitDefsArr,
                        {{"FIREDODO_ALPHA_PASS_ONLY", "1"}, {"FIREDODO_ALPHA_UNLIT_FAST", "1"}});
                    char unlitEzKey[120] = {}, unlitNoOptKey[128] = {};
                    std::snprintf(
                        unlitEzKey, sizeof(unlitEzKey),
                        "bindless_alpha_unlit_ez_ps_%s_r%u_am%u_uv%u_e%u_i%u_v1",
                        rtvTag, reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u,
                        pbrRoleUv ? 1u : 0u, pbrEmissiveRgb ? 1u : 0u, pbrCapturedIbl ? 1u : 0u);
                    std::snprintf(
                        unlitNoOptKey, sizeof(unlitNoOptKey),
                        "bindless_alpha_unlit_ez_noopt_ps_%s_r%u_am%u_uv%u_e%u_i%u_v1",
                        rtvTag, reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u,
                        pbrRoleUv ? 1u : 0u, pbrEmissiveRgb ? 1u : 0u, pbrCapturedIbl ? 1u : 0u);
                    std::vector<std::uint8_t> unlitEzPs, unlitNoOptPs;
                    if (!firedodoCompileD3D12Sm66BindlessBytecode(
                            dev, unlitEzKey, bindless3dHlsl, bindless3dLen,
                            "PSLitAlphaDualSrcEarlyZBindlessMain", "ps_6_6", unlitDefs, unlitEzPs) ||
                        !firedodoCompileD3D12Sm66BindlessBytecode(
                            dev, unlitNoOptKey, bindless3dHlsl, bindless3dLen,
                            "PSLitAlphaDualSrcEarlyZNoOptDepthBindlessMain", "ps_6_6", unlitDefs, unlitNoOptPs))
                    {
                        LL_WARNS("Firedodo") << "[BindlessInit] Unlit alpha PS compile failed; disabling SM 6.6 bindless path." << LL_ENDL;
                        ng.bindlessPipelineInitFailed = true;
                        return true;
                    }
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC uDesc = aDesc;
                    uDesc.PS = {unlitEzPs.data(), unlitEzPs.size()};
                    uDesc.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_SRC1_COLOR;
                    if (!ng.bindlessAlphaUnlitPso)
                    {
                        bindlessPsoBatch.enqueueGraphics(L"bindless_alpha_unlit_v1", uDesc, &ng.bindlessAlphaUnlitPso);
                    }
                    if (!ng.bindlessAlphaUnlitBackCullPso)
                    {
                        D3D12_GRAPHICS_PIPELINE_STATE_DESC uBcDesc = uDesc;
                        uBcDesc.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
                        uBcDesc.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_SRC1_COLOR;
                        bindlessPsoBatch.enqueueGraphics(L"bindless_alpha_unlit_backcull_v1", uBcDesc, &ng.bindlessAlphaUnlitBackCullPso);
                    }
                    if (!ng.bindlessAlphaUnlitAddSrcAlphaPso)
                    {
                        D3D12_GRAPHICS_PIPELINE_STATE_DESC uAddSrc = aDesc;
                        uAddSrc.PS = {unlitNoOptPs.data(), unlitNoOptPs.size()};
                        auto& uRt = uAddSrc.BlendState.RenderTarget[0];
                        uRt.SrcBlend = D3D12_BLEND_SRC_ALPHA;
                        uRt.DestBlend = D3D12_BLEND_ONE;
                        uRt.SrcBlendAlpha = D3D12_BLEND_SRC1_ALPHA;
                        uRt.DestBlendAlpha = D3D12_BLEND_ONE;
                        uRt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                        bindlessPsoBatch.enqueueGraphics(L"bindless_alpha_unlit_add_srcalpha_v1", uAddSrc, &ng.bindlessAlphaUnlitAddSrcAlphaPso);
                    }
                    if (!ng.bindlessAlphaUnlitAddOneOnePso)
                    {
                        D3D12_GRAPHICS_PIPELINE_STATE_DESC uAddOne = aDesc;
                        uAddOne.PS = {unlitNoOptPs.data(), unlitNoOptPs.size()};
                        auto& uRt = uAddOne.BlendState.RenderTarget[0];
                        uRt.SrcBlend = D3D12_BLEND_ONE;
                        uRt.DestBlend = D3D12_BLEND_ONE;
                        uRt.SrcBlendAlpha = D3D12_BLEND_SRC1_ALPHA;
                        uRt.DestBlendAlpha = D3D12_BLEND_ONE;
                        uRt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                        bindlessPsoBatch.enqueueGraphics(L"bindless_alpha_unlit_add_oneone_v1", uAddOne, &ng.bindlessAlphaUnlitAddOneOnePso);
                    }
                }
                if (!ng.bindlessAlphaLegacyWorldPso || !ng.bindlessAlphaLegacyWorldBackCullPso)
                {
                    // Specialized Legacy Blinn-Phong non-rigged non-mirror world alpha PSO (~85-90% of world alpha):
                    // strips glTF PBR/GGX/BRDF-LUT/SpecAA/PBR-Emissive + rigged/skin/hair/fur/mirror/opaque code for high occupancy.
                    D3D_SHADER_MACRO legDefsArr[16] = {};
                    const D3D_SHADER_MACRO* legDefs = copyMacrosWithExtras(
                        litPsDefs, legDefsArr,
                        {{"FIREDODO_ALPHA_PASS_ONLY", "1"},
                         {"FIREDODO_ALPHA_NO_RIGGED", "1"},
                         {"FIREDODO_ALPHA_NO_MIRROR", "1"},
                         {"FIREDODO_ALPHA_MAT_KIND", "2"}});
                    char legKey[128] = {};
                    std::snprintf(
                        legKey, sizeof(legKey),
                        "bindless_alpha_leg_world_ez_ps_%s_r%u_am%u_uv%u_e%u_i%u_v4",
                        rtvTag, reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u,
                        pbrRoleUv ? 1u : 0u, pbrEmissiveRgb ? 1u : 0u, pbrCapturedIbl ? 1u : 0u);
                    std::vector<std::uint8_t> legPs;
                    if (!firedodoCompileD3D12Sm66BindlessBytecode(
                            dev, legKey, bindless3dHlsl, bindless3dLen,
                            "PSLitAlphaDualSrcEarlyZBindlessMain", "ps_6_6", legDefs, legPs))
                    {
                        LL_WARNS("Firedodo") << "[BindlessInit] Legacy world alpha PS compile failed (" << legKey << "); disabling SM 6.6 bindless path." << LL_ENDL;
                        ng.bindlessPipelineInitFailed = true;
                        return true;
                    }
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC lDesc = aDesc;
                    lDesc.PS = {legPs.data(), legPs.size()};
                    lDesc.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_SRC1_COLOR;
                    if (!ng.bindlessAlphaLegacyWorldPso)
                    {
                        bindlessPsoBatch.enqueueGraphics(L"bindless_alpha_leg_world_v4", lDesc, &ng.bindlessAlphaLegacyWorldPso);
                    }
                    if (!ng.bindlessAlphaLegacyWorldBackCullPso)
                    {
                        D3D12_GRAPHICS_PIPELINE_STATE_DESC lBcDesc = lDesc;
                        lBcDesc.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
                        lBcDesc.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_SRC1_COLOR;
                        bindlessPsoBatch.enqueueGraphics(L"bindless_alpha_leg_world_backcull_v4", lBcDesc, &ng.bindlessAlphaLegacyWorldBackCullPso);
                    }
                }
                if (!ng.bindlessAlphaPbrWorldPso || !ng.bindlessAlphaPbrWorldBackCullPso)
                {
                    // Specialized glTF PBR non-rigged non-mirror world alpha PSO:
                    // strips legacy Blinn-Phong + rigged/skin/hair/fur/mirror/opaque code and completes allBindlessGraphicsReady.
                    D3D_SHADER_MACRO pbrWDefsArr[16] = {};
                    const D3D_SHADER_MACRO* pbrWDefs = copyMacrosWithExtras(
                        litPsDefs, pbrWDefsArr,
                        {{"FIREDODO_ALPHA_PASS_ONLY", "1"},
                         {"FIREDODO_ALPHA_NO_RIGGED", "1"},
                         {"FIREDODO_ALPHA_NO_MIRROR", "1"},
                         {"FIREDODO_ALPHA_MAT_KIND", "3"}});
                    char pbrWKey[128] = {};
                    std::snprintf(
                        pbrWKey, sizeof(pbrWKey),
                        "bindless_alpha_pbr_world_ez_ps_%s_r%u_am%u_uv%u_e%u_i%u_v4",
                        rtvTag, reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u,
                        pbrRoleUv ? 1u : 0u, pbrEmissiveRgb ? 1u : 0u, pbrCapturedIbl ? 1u : 0u);
                    std::vector<std::uint8_t> pbrWPs;
                    if (!firedodoCompileD3D12Sm66BindlessBytecode(
                            dev, pbrWKey, bindless3dHlsl, bindless3dLen,
                            "PSLitAlphaDualSrcEarlyZBindlessMain", "ps_6_6", pbrWDefs, pbrWPs))
                    {
                        LL_WARNS("Firedodo") << "[BindlessInit] PBR world alpha PS compile failed (" << pbrWKey << "); disabling SM 6.6 bindless path." << LL_ENDL;
                        ng.bindlessPipelineInitFailed = true;
                        return true;
                    }
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC pDesc = aDesc;
                    pDesc.PS = {pbrWPs.data(), pbrWPs.size()};
                    pDesc.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_SRC1_COLOR;
                    if (!ng.bindlessAlphaPbrWorldPso)
                    {
                        bindlessPsoBatch.enqueueGraphics(L"bindless_alpha_pbr_world_v4", pDesc, &ng.bindlessAlphaPbrWorldPso);
                    }
                    if (!ng.bindlessAlphaPbrWorldBackCullPso)
                    {
                        D3D12_GRAPHICS_PIPELINE_STATE_DESC pBcDesc = pDesc;
                        pBcDesc.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
                        pBcDesc.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_SRC1_COLOR;
                        bindlessPsoBatch.enqueueGraphics(L"bindless_alpha_pbr_world_backcull_v4", pBcDesc, &ng.bindlessAlphaPbrWorldBackCullPso);
                    }
                }
                if (!ng.bindlessFurShellAlphaPso)
                {
                    // Dedicated Fas 2 FurShell Alpha PSO compiled with FIREDODO_ALPHA_PASS_ONLY=1 + FIREDODO_FUR_SHELL_PASS=1
                    // so all standard alpha/PPLL/WBOIT PSOs carry zero FurShell DXIL/VGPR/compile overhead.
                    D3D_SHADER_MACRO furAlphaDefs[16] = {};
                    const D3D_SHADER_MACRO* furAlphaMacroPtr = copyMacrosWithExtras(
                        litPsDefs, furAlphaDefs,
                        {{"FIREDODO_ALPHA_PASS_ONLY", "1"}, {"FIREDODO_FUR_SHELL_PASS", "1"}});
                    char furAlphaPsKey[120] = {};
                    std::snprintf(
                        furAlphaPsKey, sizeof(furAlphaPsKey),
                        "bindless_fur_shell_alpha_ez_ps_%s_r%u_am%u_uv%u_e%u_i%u_v6",
                        rtvTag, reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u,
                        pbrRoleUv ? 1u : 0u, pbrEmissiveRgb ? 1u : 0u, pbrCapturedIbl ? 1u : 0u);
                    std::vector<std::uint8_t> furAlphaPs;
                    if (!firedodoCompileD3D12Sm66BindlessBytecode(
                            dev, furAlphaPsKey, bindless3dHlsl, bindless3dLen,
                            "PSLitAlphaDualSrcEarlyZBindlessMain", "ps_6_6", furAlphaMacroPtr, furAlphaPs))
                    {
                        LL_WARNS("Firedodo") << "[BindlessInit] FurShell alpha PS compile failed (" << furAlphaPsKey << "); disabling SM 6.6 bindless path." << LL_ENDL;
                        ng.bindlessPipelineInitFailed = true;
                        return true;
                    }
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC furAlphaDesc = aDesc;
                    furAlphaDesc.PS = {furAlphaPs.data(), furAlphaPs.size()};
                    furAlphaDesc.BlendState.RenderTarget[0].DestBlend = D3D12_BLEND_SRC1_COLOR;
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_fur_shell_alpha_v3", furAlphaDesc, &ng.bindlessFurShellAlphaPso);
                }
                if (!ng.bindlessMirrorGlassAlphaPso)
                {
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC mgDesc = aDesc;
                    mgDesc.PS = {litAlphaSingleSrcEarlyZPs.data(), litAlphaSingleSrcEarlyZPs.size()};
                    mgDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                    auto& mgRt0 = mgDesc.BlendState.RenderTarget[0];
                    mgRt0.BlendEnable = TRUE;
                    mgRt0.SrcBlend = D3D12_BLEND_ONE;
                    mgRt0.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
                    mgRt0.SrcBlendAlpha = D3D12_BLEND_ZERO;
                    mgRt0.DestBlendAlpha = D3D12_BLEND_ONE;
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_mirror_glass_alpha", mgDesc, &ng.bindlessMirrorGlassAlphaPso);
                }
                if (!st.bindlessPreWaterAlphaDepthPso)
                {
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC preWaterDepthDesc = aDesc;
                    preWaterDepthDesc.PS = {litMeshPs.data(), litMeshPs.size()};
                    preWaterDepthDesc.DepthStencilState.DepthEnable = TRUE;
                    preWaterDepthDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                    preWaterDepthDesc.DepthStencilState.DepthFunc = mainDepthCompare;
                    preWaterDepthDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                    auto& pwRt0 = preWaterDepthDesc.BlendState.RenderTarget[0];
                    pwRt0.BlendEnable = FALSE;
                    pwRt0.DestBlend = D3D12_BLEND_ZERO;
                    pwRt0.SrcBlendAlpha = D3D12_BLEND_ZERO;
                    pwRt0.DestBlendAlpha = D3D12_BLEND_ONE;
                    pwRt0.RenderTargetWriteMask = 0;
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_prewater_alpha_depth", preWaterDepthDesc, &st.bindlessPreWaterAlphaDepthPso);
                }
                if (!ng.bindlessAlphaAdditiveSrcAlphaPso)
                {
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC addDesc = aDesc;
                    addDesc.PS = {litAlphaDualSrcEarlyZNoOptPs.data(), litAlphaDualSrcEarlyZNoOptPs.size()};
                    auto& addRt0 = addDesc.BlendState.RenderTarget[0];
                    addRt0.SrcBlend = D3D12_BLEND_SRC_ALPHA;
                    addRt0.DestBlend = D3D12_BLEND_ONE;
                    addRt0.SrcBlendAlpha = D3D12_BLEND_SRC1_ALPHA;
                    addRt0.DestBlendAlpha = D3D12_BLEND_ONE;
                    addRt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_alpha_add_srcalpha", addDesc, &ng.bindlessAlphaAdditiveSrcAlphaPso);
                }
                if (!ng.bindlessAlphaAdditiveOneOnePso)
                {
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC addDesc = aDesc;
                    addDesc.PS = {litAlphaDualSrcEarlyZNoOptPs.data(), litAlphaDualSrcEarlyZNoOptPs.size()};
                    auto& addRt0 = addDesc.BlendState.RenderTarget[0];
                    addRt0.SrcBlend = D3D12_BLEND_ONE;
                    addRt0.DestBlend = D3D12_BLEND_ONE;
                    addRt0.SrcBlendAlpha = D3D12_BLEND_SRC1_ALPHA;
                    addRt0.DestBlendAlpha = D3D12_BLEND_ONE;
                    addRt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_alpha_add_oneone", addDesc, &ng.bindlessAlphaAdditiveOneOnePso);
                }
                if (!ng.bindlessAlphaModulatePso)
                {
                    D3D12_GRAPHICS_PIPELINE_STATE_DESC modDesc = aDesc;
                    modDesc.PS = {litAlphaSingleSrcEarlyZPs.data(), litAlphaSingleSrcEarlyZPs.size()};
                    auto& modRt0 = modDesc.BlendState.RenderTarget[0];
                    modRt0.SrcBlend = D3D12_BLEND_DEST_COLOR;
                    modRt0.DestBlend = D3D12_BLEND_ZERO;
                    modRt0.SrcBlendAlpha = D3D12_BLEND_ZERO;
                    modRt0.DestBlendAlpha = D3D12_BLEND_ONE;
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_alpha_modulate", modDesc, &ng.bindlessAlphaModulatePso);
                }
                if (wantGeomAlpha && !ng.bindlessPbrGeometricAlphaPso)
                {
                    aDesc.RasterizerState.DepthBias = mainDepthBiasSign * (-1);
                    aDesc.RasterizerState.SlopeScaledDepthBias = mainDepthBiasFloatSign * (-1.0f / 256.0f);
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_pbr_geom_alpha", aDesc, &ng.bindlessPbrGeometricAlphaPso);
                }
                if (wantAlphaSidedness && !ng.bindlessPbrAlphaBackCullPso)
                {
                    if (ng.bindlessPbrGeometricAlphaPso || wantGeomAlpha)
                    {
                        aDesc.RasterizerState.DepthBias = mainDepthBiasSign * (-1);
                        aDesc.RasterizerState.SlopeScaledDepthBias = mainDepthBiasFloatSign * (-1.0f / 256.0f);
                    }
                    aDesc.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
                    bindlessPsoBatch.enqueueGraphics(
                        L"bindless_pbr_alpha_back_cull", aDesc, &ng.bindlessPbrAlphaBackCullPso);
                }
            }

            // Wave W6: Weighted Blended OIT Gather PSO (MRT: accum R16G16B16A16_FLOAT + reveal R8_UNORM, read-only depth)
            if (wantWboitPso && !ng.bindlessWboitPso)
            {
                char wboitKey[112] = {};
                std::snprintf(wboitKey, sizeof(wboitKey), "bindless_wboit_ps_%s_r%u_am%u_uv%u_e%u_i%u_v26",
                    rtvTag, reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u,
                    pbrRoleUv ? 1u : 0u, pbrEmissiveRgb ? 1u : 0u, pbrCapturedIbl ? 1u : 0u);
                std::vector<std::uint8_t> wboitPs;
                if (!firedodoCompileD3D12Sm66BindlessBytecode(
                        dev, wboitKey, bindless3dHlsl, bindless3dLen,
                        "PSWboitBindlessMain", "ps_6_6", alphaOnlyPsDefs, wboitPs))
                {
                    LL_WARNS("Firedodo") << "[BindlessInit] WBOIT shader compile failed (" << wboitKey << "); disabling SM 6.6 bindless path." << LL_ENDL;
                    ng.bindlessPipelineInitFailed = true;
                    return true;
                }
                D3D12_GRAPHICS_PIPELINE_STATE_DESC wboitDesc = {};
                initBindlessPsoDesc(wboitDesc);
                wboitDesc.VS = {meshVs.data(), meshVs.size()};
                wboitDesc.PS = {wboitPs.data(), wboitPs.size()};
                wboitDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
                wboitDesc.RasterizerState.DepthBias = mainDepthBiasSign * (-1);
                wboitDesc.RasterizerState.DepthBiasClamp = mainDepthBiasFloatSign * (-0.00002f);
                wboitDesc.RasterizerState.SlopeScaledDepthBias = mainDepthBiasFloatSign * (-1.0f / 256.0f);
                wboitDesc.NumRenderTargets = 2u;
                wboitDesc.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
                wboitDesc.RTVFormats[1] = DXGI_FORMAT_R8_UNORM;
                wboitDesc.BlendState.IndependentBlendEnable = TRUE;
                auto& wrt0 = wboitDesc.BlendState.RenderTarget[0];
                wrt0.BlendEnable = TRUE;
                wrt0.SrcBlend = D3D12_BLEND_ONE;
                wrt0.DestBlend = D3D12_BLEND_ONE;
                wrt0.BlendOp = D3D12_BLEND_OP_ADD;
                wrt0.SrcBlendAlpha = D3D12_BLEND_ONE;
                wrt0.DestBlendAlpha = D3D12_BLEND_ONE;
                wrt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                wrt0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                auto& wrt1 = wboitDesc.BlendState.RenderTarget[1];
                wrt1.BlendEnable = TRUE;
                wrt1.LogicOpEnable = FALSE;
                wrt1.SrcBlend = D3D12_BLEND_ZERO;
                wrt1.DestBlend = D3D12_BLEND_INV_SRC_COLOR;
                wrt1.BlendOp = D3D12_BLEND_OP_ADD;
                wrt1.SrcBlendAlpha = D3D12_BLEND_ZERO;
                wrt1.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
                wrt1.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                wrt1.LogicOp = D3D12_LOGIC_OP_NOOP;
                wrt1.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                bindlessPsoBatch.enqueueGraphics(L"bindless_wboit_gather", wboitDesc, &ng.bindlessWboitPso);
            }

            // Exact Per-Pixel Linked-List (PPLL / A-Buffer) OIT Gather PSOs for close-up rigged avatar alpha.
            // Matches bindlessRiggedAlphaCorePso R109 depth bias & CullMode=NONE bit-for-bit so solid hair
            // cores written by Pass 5 Depth-Only Prepass pass DepthFunc (>= / <=) without self-culling.
            // Dedicated bindlessRiggedFurShellPpllPso keeps rigged fluffy clothing/Animesh fur inside the
            // exact same per-pixel Z-sorted PPLL bracket as draped hair strands with zero FurShell DXIL
            // overhead on standard bindlessRiggedPpllPso.
            if (wantExactRiggedPpllPso && !ng.ppllInitFailed &&
                (!ng.bindlessRiggedPpllPso || !ng.bindlessRiggedFurShellPpllPso))
            {
                D3D12_GRAPHICS_PIPELINE_STATE_DESC ppllBaseDesc = {};
                initBindlessPsoDesc(ppllBaseDesc);
                ppllBaseDesc.VS = {meshVs.data(), meshVs.size()};
                ppllBaseDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                ppllBaseDesc.RasterizerState.DepthBias = mainDepthBiasSign * (-1);
                ppllBaseDesc.RasterizerState.DepthBiasClamp = mainDepthBiasFloatSign * (-0.000001f);
                ppllBaseDesc.RasterizerState.SlopeScaledDepthBias = 0.0f;
                ppllBaseDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
                ppllBaseDesc.NumRenderTargets = 2u;
                ppllBaseDesc.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
                ppllBaseDesc.RTVFormats[1] = DXGI_FORMAT_R8_UNORM;
                ppllBaseDesc.BlendState.IndependentBlendEnable = TRUE;
                auto& prt0 = ppllBaseDesc.BlendState.RenderTarget[0];
                prt0.BlendEnable = TRUE;
                prt0.SrcBlend = D3D12_BLEND_ONE;
                prt0.DestBlend = D3D12_BLEND_ONE;
                prt0.BlendOp = D3D12_BLEND_OP_ADD;
                prt0.SrcBlendAlpha = D3D12_BLEND_ONE;
                prt0.DestBlendAlpha = D3D12_BLEND_ONE;
                prt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                prt0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                auto& prt1 = ppllBaseDesc.BlendState.RenderTarget[1];
                prt1.BlendEnable = TRUE;
                prt1.LogicOpEnable = FALSE;
                prt1.SrcBlend = D3D12_BLEND_ZERO;
                prt1.DestBlend = D3D12_BLEND_INV_SRC_COLOR;
                prt1.BlendOp = D3D12_BLEND_OP_ADD;
                prt1.SrcBlendAlpha = D3D12_BLEND_ZERO;
                prt1.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
                prt1.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                prt1.LogicOp = D3D12_LOGIC_OP_NOOP;
                prt1.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

                if (!ng.bindlessRiggedPpllPso)
                {
                    D3D_SHADER_MACRO ppllDefsArr[16] = {};
                    const D3D_SHADER_MACRO* ppllPsDefs = copyMacrosWithExtras(
                        litPsDefs, ppllDefsArr,
                        {{"FIREDODO_ALPHA_PASS_ONLY", "1"},
                         {"FIREDODO_ALPHA_NO_MIRROR", "1"},
                         {"FIREDODO_PPLL_GATHER_PASS", "1"}});
                    char ppllKey[112] = {};
                    std::snprintf(ppllKey, sizeof(ppllKey), "bindless_ppll_gather_ps_%s_r%u_am%u_uv%u_e%u_i%u_v19",
                        rtvTag, reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u,
                        pbrRoleUv ? 1u : 0u, pbrEmissiveRgb ? 1u : 0u, pbrCapturedIbl ? 1u : 0u);
                    std::vector<std::uint8_t> ppllPs;
                    if (!firedodoCompileD3D12Sm66BindlessBytecode(
                            dev, ppllKey, bindless3dHlsl, bindless3dLen,
                            "PSPpllGatherBindlessMain", "ps_6_6", ppllPsDefs, ppllPs))
                    {
                        LL_WARNS("Firedodo") << "[BindlessInit] Exact PPLL OIT gather shader compile failed (" << ppllKey << "); falling back to Scoped Rigged WBOIT." << LL_ENDL;
                        ng.ppllInitFailed = true;
                    }
                    else
                    {
                        D3D12_GRAPHICS_PIPELINE_STATE_DESC ppllDesc = ppllBaseDesc;
                        ppllDesc.PS = {ppllPs.data(), ppllPs.size()};
                        bindlessPsoBatch.enqueueGraphics(L"bindless_rigged_ppll_gather_v2", ppllDesc, &ng.bindlessRiggedPpllPso);
                    }
                }
                if (!ng.ppllInitFailed && !ng.bindlessRiggedFurShellPpllPso)
                {
                    D3D_SHADER_MACRO furPpllDefsArr[16] = {};
                    const D3D_SHADER_MACRO* furPpllPsDefs = copyMacrosWithExtras(
                        litPsDefs, furPpllDefsArr,
                        {{"FIREDODO_ALPHA_PASS_ONLY", "1"},
                         {"FIREDODO_ALPHA_NO_MIRROR", "1"},
                         {"FIREDODO_PPLL_GATHER_PASS", "1"},
                         {"FIREDODO_FUR_SHELL_PASS", "1"}});
                    char furPpllKey[120] = {};
                    std::snprintf(furPpllKey, sizeof(furPpllKey), "bindless_rigged_fur_ppll_gather_ps_%s_r%u_am%u_uv%u_e%u_i%u_v3",
                        rtvTag, reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u,
                        pbrRoleUv ? 1u : 0u, pbrEmissiveRgb ? 1u : 0u, pbrCapturedIbl ? 1u : 0u);
                    std::vector<std::uint8_t> furPpllPs;
                    if (!firedodoCompileD3D12Sm66BindlessBytecode(
                            dev, furPpllKey, bindless3dHlsl, bindless3dLen,
                            "PSPpllGatherBindlessMain", "ps_6_6", furPpllPsDefs, furPpllPs))
                    {
                        LL_WARNS("Firedodo") << "[BindlessInit] Exact PPLL FurShell gather shader compile failed (" << furPpllKey << "); rigged fur shells will fall back to bindlessFurShellAlphaPso." << LL_ENDL;
                    }
                    else
                    {
                        D3D12_GRAPHICS_PIPELINE_STATE_DESC furPpllDesc = ppllBaseDesc;
                        furPpllDesc.PS = {furPpllPs.data(), furPpllPs.size()};
                        bindlessPsoBatch.enqueueGraphics(L"bindless_rigged_fur_ppll_gather_v3", furPpllDesc, &ng.bindlessRiggedFurShellPpllPso);
                    }
                }
            }

            // Wave 1A: Multi-Angle Avatar Impostor Atlas Bake & Billboard PSOs
            if (wantImpostorPsos && !allImpostorReady)
            {
                const char* impHlsl = firedodoGetAvatarImpostorAtlasHlsl();
                const std::size_t impLen = impHlsl ? std::strlen(impHlsl) : 0u;
                bool impOk = (impHlsl != nullptr && impLen > 0u);

                if (impOk && (!ng.impostorBakePso || !ng.impostorBakeSoftAlphaPso))
                {
                    D3D_SHADER_MACRO bakeDefsArr[10] = {};
                    const D3D_SHADER_MACRO* bakeDefs =
                        buildDefines(bakeDefsArr, false, false, true, true, false, false);
                    char bakeVsKey[96] = {}, bakePsKey[96] = {};
                    std::snprintf(bakeVsKey, sizeof(bakeVsKey), "imp_bake_vs_am%u_uv%u_f18_v3",
                        pbrAuthoredMask ? 1u : 0u, pbrRoleUv ? 1u : 0u);
                    std::snprintf(bakePsKey, sizeof(bakePsKey), "imp_bake_ps_am%u_uv%u_f18_v3",
                        pbrAuthoredMask ? 1u : 0u, pbrRoleUv ? 1u : 0u);
                    std::vector<std::uint8_t> bakeVs, bakePs;
                    if (!firedodoCompileD3D12Sm66BindlessBytecode(
                            dev, bakeVsKey, impHlsl, impLen,
                            "VSImpostorBakeMain", "vs_6_6", bakeDefs, bakeVs) ||
                        !firedodoCompileD3D12Sm66BindlessBytecode(
                            dev, bakePsKey, impHlsl, impLen,
                            "PSImpostorBakeMain", "ps_6_6", bakeDefs, bakePs))
                    {
                        impOk = false;
                    }
                    else
                    {
                        D3D12_GRAPHICS_PIPELINE_STATE_DESC bDesc = {};
                        initBindlessPsoDesc(bDesc);
                        bDesc.VS = {bakeVs.data(), bakeVs.size()};
                        bDesc.PS = {bakePs.size() ? bakePs.data() : nullptr, bakePs.size()};
                        bDesc.NumRenderTargets = 2u;
                        bDesc.RTVFormats[0] = kFiredodoAvatarImpostorAlbedoRtvFormat;
                        bDesc.RTVFormats[1] = kFiredodoAvatarImpostorNormalFormat;
                        bDesc.BlendState.RenderTarget[1] = bDesc.BlendState.RenderTarget[0];
                        bDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                        bDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
                        bDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                        if (!ng.impostorBakePso)
                        {
                            bindlessPsoBatch.enqueueGraphics(
                                L"impostor_bake", bDesc, &ng.impostorBakePso, &impostorBatchFailed);
                        }
                        if (!ng.impostorBakeSoftAlphaPso)
                        {
                            D3D12_GRAPHICS_PIPELINE_STATE_DESC saDesc = bDesc;
                            saDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
                            saDesc.BlendState.IndependentBlendEnable = TRUE;
                            auto& saRt0 = saDesc.BlendState.RenderTarget[0];
                            saRt0.BlendEnable = TRUE;
                            saRt0.LogicOpEnable = FALSE;
                            saRt0.SrcBlend = D3D12_BLEND_ONE;
                            saRt0.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
                            saRt0.BlendOp = D3D12_BLEND_OP_ADD;
                            saRt0.SrcBlendAlpha = D3D12_BLEND_ONE;
                            saRt0.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
                            saRt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                            saRt0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                            auto& saRt1 = saDesc.BlendState.RenderTarget[1];
                            saRt1.BlendEnable = FALSE;
                            saRt1.LogicOpEnable = FALSE;
                            saRt1.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                            bindlessPsoBatch.enqueueGraphics(
                                L"impostor_bake_soft_alpha", saDesc, &ng.impostorBakeSoftAlphaPso, &impostorBatchFailed);
                        }
                    }
                }

                if (impOk && !ng.impostorBillboardShadowPso)
                {
                    std::vector<std::uint8_t> bbShVs, bbShPs;
                    if (!firedodoCompileD3D12Sm66BindlessBytecode(
                            dev, "imp_bb_shadow_vs_f17_v5", impHlsl, impLen,
                            "VSAvatarImpostorShadowMain", "vs_6_6", nullptr, bbShVs) ||
                        !firedodoCompileD3D12Sm66BindlessBytecode(
                            dev, "imp_bb_shadow_ps_f17_v4", impHlsl, impLen,
                            "PSAvatarImpostorShadowMain", "ps_6_6", nullptr, bbShPs))
                    {
                        impOk = false;
                    }
                    else
                    {
                        D3D12_GRAPHICS_PIPELINE_STATE_DESC shDesc = {};
                        initBindlessPsoDesc(shDesc);
                        shDesc.InputLayout = {nullptr, 0u};
                        shDesc.VS = {bbShVs.data(), bbShVs.size()};
                        shDesc.PS = {bbShPs.data(), bbShPs.size()};
                        shDesc.NumRenderTargets = 0u;
                        shDesc.RTVFormats[0] = DXGI_FORMAT_UNKNOWN;
                        shDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                        shDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
                        shDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                        shDesc.RasterizerState.DepthBias = 850;
                        shDesc.RasterizerState.DepthBiasClamp = 0.0055f;
                        shDesc.RasterizerState.SlopeScaledDepthBias = 2.15f;
                        bindlessPsoBatch.enqueueGraphics(
                            L"impostor_bb_shadow", shDesc, &ng.impostorBillboardShadowPso, &impostorBatchFailed);
                    }
                }

                if (impOk && !ng.impostorBillboardPrepassPso)
                {
                    D3D_SHADER_MACRO bbPreDefsArr[10] = {};
                    const D3D_SHADER_MACRO* bbPreDefs =
                        buildDefines(bbPreDefsArr, false, true, false, false, false, false);
                    char bbPreVsKey[96] = {}, bbPrePsKey[96] = {};
                    std::snprintf(bbPreVsKey, sizeof(bbPreVsKey), "imp_bb_pre_vs_r%u_f17_v5", reverseMainDepth ? 1u : 0u);
                    std::snprintf(bbPrePsKey, sizeof(bbPrePsKey), "imp_bb_pre_ps_r%u_f17_v5", reverseMainDepth ? 1u : 0u);
                    std::vector<std::uint8_t> bbPreVs, bbPrePs;
                    if (!firedodoCompileD3D12Sm66BindlessBytecode(
                            dev, bbPreVsKey, impHlsl, impLen,
                            "VSAvatarImpostorMain", "vs_6_6", bbPreDefs, bbPreVs) ||
                        !firedodoCompileD3D12Sm66BindlessBytecode(
                            dev, bbPrePsKey, impHlsl, impLen,
                            "PSAvatarImpostorPrepassMain", "ps_6_6", bbPreDefs, bbPrePs))
                    {
                        impOk = false;
                    }
                    else
                    {
                        D3D12_GRAPHICS_PIPELINE_STATE_DESC preDesc = {};
                        initBindlessPsoDesc(preDesc);
                        preDesc.InputLayout = {nullptr, 0u};
                        preDesc.VS = {bbPreVs.data(), bbPreVs.size()};
                        preDesc.PS = {bbPrePs.data(), bbPrePs.size()};
                        preDesc.NumRenderTargets = 3u;
                        preDesc.RTVFormats[0] = DXGI_FORMAT_R16G16_FLOAT;
                        preDesc.RTVFormats[1] = DXGI_FORMAT_R10G10B10A2_UNORM;
                        preDesc.RTVFormats[2] = DXGI_FORMAT_R8G8B8A8_UNORM;
                        preDesc.BlendState.RenderTarget[1] = preDesc.BlendState.RenderTarget[0];
                        preDesc.BlendState.RenderTarget[2] = preDesc.BlendState.RenderTarget[0];
                        preDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                        preDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                        preDesc.RasterizerState.DepthBias = mainDepthBiasSign * (-2);
                        preDesc.RasterizerState.DepthBiasClamp = mainDepthBiasFloatSign * (-0.00002f);
                        preDesc.RasterizerState.SlopeScaledDepthBias = mainDepthBiasFloatSign * (-0.05f);
                        bindlessPsoBatch.enqueueGraphics(
                            L"impostor_bb_prepass_v2", preDesc, &ng.impostorBillboardPrepassPso, &impostorBatchFailed);
                    }
                }

                if (impOk && (!ng.impostorBillboardLitZeroWritePso || !ng.impostorBillboardLitDepthWritePso))
                {
                    D3D_SHADER_MACRO bbLitDefsArr[10] = {};
                    const D3D_SHADER_MACRO* bbLitDefs =
                        buildDefines(bbLitDefsArr, true, true, true, false, true, true);
                    char bbLitVsKey[96] = {}, bbLitPsKey[96] = {};
                    std::snprintf(bbLitVsKey, sizeof(bbLitVsKey), "imp_bb_lit_vs_r%u_f17_v5", reverseMainDepth ? 1u : 0u);
                    std::snprintf(
                        bbLitPsKey, sizeof(bbLitPsKey),
                        "imp_bb_lit_ps_%s_r%u_am%u_e%u_i%u_f17_v10",
                        rtvTag, reverseMainDepth ? 1u : 0u, pbrAuthoredMask ? 1u : 0u,
                        pbrEmissiveRgb ? 1u : 0u, pbrCapturedIbl ? 1u : 0u);
                    std::vector<std::uint8_t> bbLitVs, bbLitPs;
                    if (!firedodoCompileD3D12Sm66BindlessBytecode(
                            dev, bbLitVsKey, impHlsl, impLen,
                            "VSAvatarImpostorMain", "vs_6_6", bbLitDefs, bbLitVs) ||
                        !firedodoCompileD3D12Sm66BindlessBytecode(
                            dev, bbLitPsKey, impHlsl, impLen,
                            "PSAvatarImpostorMain", "ps_6_6", bbLitDefs, bbLitPs))
                    {
                        impOk = false;
                    }
                    else
                    {
                        D3D12_GRAPHICS_PIPELINE_STATE_DESC litDesc = {};
                        initBindlessPsoDesc(litDesc);
                        litDesc.InputLayout = {nullptr, 0u};
                        litDesc.VS = {bbLitVs.data(), bbLitVs.size()};
                        litDesc.PS = {bbLitPs.data(), bbLitPs.size()};
                        litDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                        litDesc.RasterizerState.DepthBias = mainDepthBiasSign * (-2);
                        litDesc.RasterizerState.DepthBiasClamp = mainDepthBiasFloatSign * (-0.00002f);
                        litDesc.RasterizerState.SlopeScaledDepthBias = mainDepthBiasFloatSign * (-0.05f);
                        // R85 (A4): Write RGB only so distant avatar impostors never pollute worldHdr.a prim-glow mask.
                        litDesc.BlendState.RenderTarget[0].RenderTargetWriteMask =
                            D3D12_COLOR_WRITE_ENABLE_RED | D3D12_COLOR_WRITE_ENABLE_GREEN | D3D12_COLOR_WRITE_ENABLE_BLUE;
                        litDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
                        if (!ng.impostorBillboardLitZeroWritePso)
                        {
                            bindlessPsoBatch.enqueueGraphics(
                                L"impostor_bb_lit_zw", litDesc, &ng.impostorBillboardLitZeroWritePso, &impostorBatchFailed);
                        }
                        litDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                        if (!ng.impostorBillboardLitDepthWritePso)
                        {
                            bindlessPsoBatch.enqueueGraphics(
                                L"impostor_bb_lit_dw", litDesc, &ng.impostorBillboardLitDepthWritePso, &impostorBatchFailed);
                        }
                    }
                }

                if (!impOk)
                {
                    ng.impostorPsoInitFailed = true;
                }
            }

            {
                bool csmDiagBatchFailed = false;
                if (!bindlessPsoBatch.executeAndJoin(&csmDiagBatchFailed))
                {
                    if (csmDiagnostic && csmDiagBatchFailed)
                    {
                        return false;
                    }
                    LL_WARNS("Firedodo") << "[BindlessInit] Parallel graphics PSO batch failed; disabling SM 6.6 bindless path." << LL_ENDL;
                    ng.bindlessPipelineInitFailed = true;
                    return true;
                }
                if (impostorBatchFailed)
                {
                    ng.impostorPsoInitFailed = true;
                }
            }

            ng.builtBindlessWorldRtvFormat = expectedWorldRtvFormat;
            ng.builtBindlessReverseZ = reverseMainDepth;
            ng.builtBindlessAuthoredMask = pbrAuthoredMask;
            ng.builtBindlessEmissiveRgb = pbrEmissiveRgb;
            ng.builtBindlessCapturedIbl = pbrCapturedIbl;
            ng.builtBindlessRoleUv = pbrRoleUv;
            ng.builtBindlessGeometricAlpha = wantGeomAlpha;
            ng.builtBindlessAlphaSidedness = wantAlphaSidedness;
            ng.builtBindlessRiggedGeometricAlpha = wantRiggedGeomAlpha;
        }

        // 4. Indirect Cull Compute RootSig + 4 PSOs + Fenced Per-Slot Shader-Visible Heap (#136 §2.2, #147 #6)
        if (wantIndirect && !allIndirectReady)
        {
            if (!ng.indirectCullRootSig)
            {
                D3D12_DESCRIPTOR_RANGE srvRange = {};
                srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
                srvRange.NumDescriptors = 4u; // t0..t3
                srvRange.BaseShaderRegister = 0u;
                srvRange.RegisterSpace = 0u;
                srvRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

                D3D12_DESCRIPTOR_RANGE uavRange = {};
                uavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
                uavRange.NumDescriptors = 4u; // u0..u3
                uavRange.BaseShaderRegister = 0u;
                uavRange.RegisterSpace = 0u;
                uavRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

                D3D12_ROOT_PARAMETER csParams[5] = {};
                csParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
                csParams[0].Constants.ShaderRegister = 0u;
                csParams[0].Constants.RegisterSpace = 0u;
                csParams[0].Constants.Num32BitValues = 44u;
                csParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                csParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                csParams[1].DescriptorTable.NumDescriptorRanges = 1u;
                csParams[1].DescriptorTable.pDescriptorRanges = &srvRange;
                csParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                csParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                csParams[2].DescriptorTable.NumDescriptorRanges = 1u;
                csParams[2].DescriptorTable.pDescriptorRanges = &uavRange;
                csParams[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                // Param[3]: Root SRV t4, space0 (gLodTable for GPU 4-LOD selection; 0 heap slots).
                csParams[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
                csParams[3].Descriptor.ShaderRegister = 4u;
                csParams[3].Descriptor.RegisterSpace = 0u;
                csParams[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                // Param[4]: Root SRV t5, space0 (gOrderedSceneSlots for sSortedOpaqueDraws / opaqueMapOrder; 0 heap slots).
                csParams[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
                csParams[4].Descriptor.ShaderRegister = 5u;
                csParams[4].Descriptor.RegisterSpace = 0u;
                csParams[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                D3D12_ROOT_SIGNATURE_DESC csRsDesc = {};
                csRsDesc.NumParameters = 5u;
                csRsDesc.pParameters = csParams;
                csRsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

                if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                        dev, csRsDesc, L"Firedodo_IndirectCullRootSig", ng.indirectCullRootSig))
                {
                    ng.indirectPipelineInitFailed = true;
                    return true;
                }
            }

            const char* indCsHlsl = firedodoGetBindlessIndirectCullComputeHlsl();
            const std::size_t indCsLen = indCsHlsl ? std::strlen(indCsHlsl) : 0u;
            const bool useWaveOps = firedodo_d3d12_caps::waveIntrinsicsActiveForDevice(dev);
            static constexpr D3D_SHADER_MACRO kDisableWaveDefines[] = {
                {"FIREDODO_DISABLE_WAVE_INTRINSICS", "1"},
                {nullptr, nullptr},
            };
            const D3D_SHADER_MACRO* const waveMacroPtr = useWaveOps ? nullptr : kDisableWaveDefines;
            FiredodoParallelPsoBatch indCsBatch(dev);
            auto makeIndirectCsPso = [&](const char* key, const char* entry, ID3D12PipelineState*& outPso) -> bool {
                if (outPso) return true;
                std::vector<std::uint8_t> csBytes;
                if (!firedodoCompileD3D12Sm66BindlessBytecode(
                        dev, key, indCsHlsl, indCsLen, entry, "cs_6_6", waveMacroPtr, csBytes))
                {
                    return false;
                }
                if (useWaveOps)
                {
                    firedodo_d3d12_caps::sWaveTelemetry.wavePipelinesCompiled.fetch_add(1u, std::memory_order_relaxed);
                }
                D3D12_COMPUTE_PIPELINE_STATE_DESC d = {};
                d.pRootSignature = ng.indirectCullRootSig;
                d.CS = {csBytes.data(), csBytes.size()};
                wchar_t wKey[96]{};
                if (key)
                {
                    std::size_t wi = 0u;
                    while (key[wi] != '\0' && wi + 1u < 96u)
                    {
                        wKey[wi] = static_cast<wchar_t>(static_cast<unsigned char>(key[wi]));
                        ++wi;
                    }
                }
                indCsBatch.enqueueCompute(wKey[0] ? wKey : L"bindless_ind_cs", d, &outPso);
                return true;
            };
            if (!makeIndirectCsPso("bindless_ind_classify_s1_cs_v4", "CSCullClassifyStage1Main", ng.indirectClassifyStage1Pso) ||
                !makeIndirectCsPso("bindless_ind_classify_s2_cs_v4", "CSCullClassifyStage2Main", ng.indirectClassifyStage2Pso) ||
                !makeIndirectCsPso("bindless_ind_prefix_scan_cs_v2", "CSBucketPrefixScanMain", ng.indirectBucketPrefixScanPso) ||
                !makeIndirectCsPso("bindless_ind_emit_ordered_cs_v4", "CSEmitIndirectOrderedMain", ng.indirectEmitOrderedPso) ||
                !indCsBatch.executeAndJoin())
            {
                ng.indirectPipelineInitFailed = true;
                return true;
            }

            // Wave C (Rank 2): Ensure GPU-driven CSM ExecuteIndirect compute pipelines (non-fatal fallback).
            {
                static_assert(firedodo_d3d12_csm_indirect::kCullFlagShadowAllBitsMask == kCullFlagShadowAllBitsMask);
                std::vector<std::uint8_t> csmScratch;
                const auto csmCompile = [](ID3D12Device* d, const char* tag, const char* src, std::size_t len,
                    const char* ep, const char* prof, void* ctx, std::uint8_t** p, std::size_t* n) noexcept -> bool {
                    auto* b = static_cast<std::vector<std::uint8_t>*>(ctx);
                    const bool csmWaveOn = firedodo_d3d12_caps::waveIntrinsicsActiveForDevice(d);
                    static constexpr D3D_SHADER_MACRO kCsmDisableWave[] = {
                        {"FIREDODO_DISABLE_WAVE_INTRINSICS", "1"},
                        {nullptr, nullptr},
                    };
                    if (!b || !firedodoCompileD3D12Sm66BindlessBytecode(
                            d, tag, src, len, ep, prof, csmWaveOn ? nullptr : kCsmDisableWave, *b)) return false;
                    if (csmWaveOn)
                    {
                        firedodo_d3d12_caps::sWaveTelemetry.wavePipelinesCompiled.fetch_add(1u, std::memory_order_relaxed);
                    }
                    *p = b->data(); *n = b->size(); return !b->empty();
                };
                const char* csmHlsl = firedodoGetBindlessCsmIndirectComputeHlsl();
                firedodo_d3d12_csm_indirect::setCsmIndirectComputePsoFactory(&::firedodoLoadOrCreateComputePso);
                (void)firedodo_d3d12_csm_indirect::globalCsmIndirectEngine().ensurePipelines(
                    dev, csmHlsl, csmHlsl ? std::strlen(csmHlsl) : 0u, csmCompile, &csmScratch);
            }
        }

        // 5. Wave W7: Persistent GPU Scene dirty-only scatter pipeline (root descriptors only, 0 heap slots).
        if (firedodoCorePersistentGpuSceneEnabled() && !ng.scatterPipelineInitFailed && (!ng.scatterSceneRootSig || !ng.scatterScenePso))
        {
            if (!ng.scatterSceneRootSig)
            {
                D3D12_ROOT_PARAMETER scParams[7] = {};
                scParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
                scParams[0].Constants.ShaderRegister = 0u;
                scParams[0].Constants.RegisterSpace = 0u;
                scParams[0].Constants.Num32BitValues = 4u;
                scParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
                for (UINT i = 0u; i < 3u; ++i)
                {
                    scParams[1u + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
                    scParams[1u + i].Descriptor.ShaderRegister = i;
                    scParams[1u + i].Descriptor.RegisterSpace = 0u;
                    scParams[1u + i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                    scParams[4u + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
                    scParams[4u + i].Descriptor.ShaderRegister = i;
                    scParams[4u + i].Descriptor.RegisterSpace = 0u;
                    scParams[4u + i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
                }
                D3D12_ROOT_SIGNATURE_DESC scRsDesc = {};
                scRsDesc.NumParameters = 7u;
                scRsDesc.pParameters = scParams;
                scRsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
                if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                        dev, scRsDesc, L"Firedodo_ScatterSceneRootSig", ng.scatterSceneRootSig))
                {
                    ng.scatterPipelineInitFailed = true;
                }
            }
            if (ng.scatterSceneRootSig && !ng.scatterScenePso && !ng.scatterPipelineInitFailed)
            {
                const char* scHlsl = firedodoGetPersistentSceneScatterComputeHlsl();
                const std::size_t scLen = scHlsl ? std::strlen(scHlsl) : 0u;
                std::vector<std::uint8_t> scBytes;
                HRESULT scHr = E_FAIL;
                if (firedodoCompileD3D12Sm66BindlessBytecode(
                        dev, "w7_scatter_scene_cs_v1", scHlsl, scLen, "CSScatterSceneUpdatesMain", "cs_6_6", nullptr, scBytes))
                {
                    D3D12_COMPUTE_PIPELINE_STATE_DESC scDesc = {};
                    scDesc.pRootSignature = ng.scatterSceneRootSig;
                    scDesc.CS = {scBytes.data(), scBytes.size()};
                    scHr = ::firedodoLoadOrCreateComputePso(
                        dev, L"w7_scatter_scene_cs_v1", scDesc, &ng.scatterScenePso);
                }
                if (!ng.scatterScenePso && scHr != E_PENDING)
                {
                    ng.scatterPipelineInitFailed = true;
                }
            }
        }

        return true;
    }

    void writeWave2BMasterHeapTypedFallbackSrvsLocked(
        ID3D12Device* dev,
        ID3D12DescriptorHeap* heap,
        U32 descriptorSize,
        ID3D12Resource* existingShadowDepthRes) noexcept
    {
        if (!dev || !heap || descriptorSize == 0u) return;
        const D3D12_CPU_DESCRIPTOR_HANDLE heapStart = heap->GetCPUDescriptorHandleForHeapStart();
        auto cpuAt = [&](U32 slot) noexcept {
            D3D12_CPU_DESCRIPTOR_HANDLE h = heapStart;
            h.ptr += static_cast<SIZE_T>(slot) * descriptorSize;
            return h;
        };

        // 5u: 4-Cascade CSM Shadow Texture2DArray<float> (never clobber if shadow depth resource already exists)
        if (!existingShadowDepthRes)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC shadowNull = {};
            shadowNull.Format = DXGI_FORMAT_R32_FLOAT;
            shadowNull.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
            shadowNull.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            shadowNull.Texture2DArray.MostDetailedMip = 0u;
            shadowNull.Texture2DArray.MipLevels = 1u;
            shadowNull.Texture2DArray.FirstArraySlice = 0u;
            shadowNull.Texture2DArray.ArraySize = kDirectNativeCsmCascadeCount;
            dev->CreateShaderResourceView(nullptr, &shadowNull, cpuAt(kDirectNativeShadowSrvSlot));
            firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeShadowSrvSlot);
        }

        // 8232u: 2-Slot Projector Shadow Texture2DArray<float>
        if (!nextGenState().projectorShadowDepthD3D12)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC projShadowNull = {};
            projShadowNull.Format = DXGI_FORMAT_R32_FLOAT;
            projShadowNull.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
            projShadowNull.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            projShadowNull.Texture2DArray.MostDetailedMip = 0u;
            projShadowNull.Texture2DArray.MipLevels = 1u;
            projShadowNull.Texture2DArray.FirstArraySlice = 0u;
            projShadowNull.Texture2DArray.ArraySize = kDirectNativeProjectorShadowSlotCount;
            dev->CreateShaderResourceView(nullptr, &projShadowNull, cpuAt(kDirectNativeProjectorShadowSrvSlot));
            firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeProjectorShadowSrvSlot);
            nextGenState().lastBoundProjectorShadowSrvHeap = nullptr;
        }

        // 8210u..8211u: Impostor Atlas Texture2DArray<float4>
        D3D12_SHADER_RESOURCE_VIEW_DESC nullArrSrvDesc = {};
        nullArrSrvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        nullArrSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        nullArrSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        nullArrSrvDesc.Texture2DArray.MostDetailedMip = 0u;
        nullArrSrvDesc.Texture2DArray.MipLevels = 1u;
        nullArrSrvDesc.Texture2DArray.FirstArraySlice = 0u;
        nullArrSrvDesc.Texture2DArray.ArraySize = kFiredodoAvatarImpostorAtlasSlices;
        dev->CreateShaderResourceView(nullptr, &nullArrSrvDesc, cpuAt(kDirectNativeImpostorAlbedoAtlasSrvSlot));
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeImpostorAlbedoAtlasSrvSlot);
        nullArrSrvDesc.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
        dev->CreateShaderResourceView(nullptr, &nullArrSrvDesc, cpuAt(kDirectNativeImpostorNormalAtlasSrvSlot));
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeImpostorNormalAtlasSrvSlot);
        nextGenState().impostorAtlasSrvsBound = false;

        // 8212u: StructuredBuffer<FiredodoGpuPunctualLight>
        D3D12_SHADER_RESOURCE_VIEW_DESC bufNull = {};
        bufNull.Format = DXGI_FORMAT_UNKNOWN;
        bufNull.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        bufNull.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        bufNull.Buffer.FirstElement = 0u;
        bufNull.Buffer.NumElements = 1u;
        bufNull.Buffer.StructureByteStride = sizeof(FiredodoGpuPunctualLight);
        dev->CreateShaderResourceView(nullptr, &bufNull, cpuAt(kDirectNativePunctualLightsSrvSlot));
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativePunctualLightsSrvSlot);

        // 8213u: StructuredBuffer<FiredodoGpuTerrainRegionMaterial>
        bufNull.Buffer.StructureByteStride = sizeof(FiredodoGpuTerrainRegionMaterial);
        dev->CreateShaderResourceView(nullptr, &bufNull, cpuAt(kDirectNativeTerrainRegionsSrvSlot));
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeTerrainRegionsSrvSlot);

        // 8228u & 8229u: Fas 19 StructuredBuffer<FiredodoGpuRegionWaterEntry> & <FiredodoGpuDrawTexMatrix2x3>
        bufNull.Buffer.StructureByteStride = sizeof(FiredodoGpuRegionWaterEntry);
        dev->CreateShaderResourceView(nullptr, &bufNull, cpuAt(kDirectNativeRegionWaterTableSrvSlot));
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeRegionWaterTableSrvSlot);

        bufNull.Buffer.StructureByteStride = sizeof(FiredodoGpuDrawTexMatrix2x3);
        dev->CreateShaderResourceView(nullptr, &bufNull, cpuAt(kDirectNativeDrawTexMatrixSrvSlot));
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeDrawTexMatrixSrvSlot);

        // 8197u: Fas 3 S1 StructuredBuffer<DxrGpuEmissiveLight> (48B per emissive area proxy)
        bufNull.Buffer.StructureByteStride = 48u;
        dev->CreateShaderResourceView(nullptr, &bufNull, cpuAt(kDirectNativeDxrEmissiveLightsSrvSlot));
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeDxrEmissiveLightsSrvSlot);

        // 8231u: StructuredBuffer<float4> (emissiveRgb.xyz, metallic.w) per DXR instance
        bufNull.Buffer.StructureByteStride = sizeof(float) * 4u;
        dev->CreateShaderResourceView(nullptr, &bufNull, cpuAt(kDirectNativeDxrMetaExtrasSrvSlot));
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeDxrMetaExtrasSrvSlot);

        // 8233u & 8234u: Wave 8 Q4 Clustered Light Grid (uint2) & Cluster Light Index (uint)
        bufNull.Buffer.StructureByteStride = sizeof(U32) * 2u;
        dev->CreateShaderResourceView(nullptr, &bufNull, cpuAt(kDirectNativeClusterLightGridSrvSlot));
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeClusterLightGridSrvSlot);

        bufNull.Buffer.StructureByteStride = sizeof(U32);
        dev->CreateShaderResourceView(nullptr, &bufNull, cpuAt(kDirectNativeClusterLightIndexSrvSlot));
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeClusterLightIndexSrvSlot);

        // 8214u..8217u, 8226u, 8227u, 8230u: Water PreAlphaHdr, SceneDepth, WaterExclusionMask, PlanarHeroMirror, GTAO, OpaqueShoreDepth, DxrRefl
        D3D12_SHADER_RESOURCE_VIEW_DESC tex2dNull = {};
        tex2dNull.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        tex2dNull.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        tex2dNull.Texture2D.MostDetailedMip = 0u;
        tex2dNull.Texture2D.MipLevels = 1u;
        tex2dNull.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        dev->CreateShaderResourceView(nullptr, &tex2dNull, cpuAt(kDirectNativeWaterPreAlphaHdrSrvSlot));
        dev->CreateShaderResourceView(nullptr, &tex2dNull, cpuAt(kDirectNativePlanarMirrorSrvSlot));
        tex2dNull.Format = DXGI_FORMAT_R32_FLOAT;
        dev->CreateShaderResourceView(nullptr, &tex2dNull, cpuAt(kDirectNativeSceneDepthSrvSlot));
        dev->CreateShaderResourceView(nullptr, &tex2dNull, cpuAt(kDirectNativeWaterOpaqueShoreDepthSrvSlot));
        tex2dNull.Format = DXGI_FORMAT_R8_UNORM;
        dev->CreateShaderResourceView(nullptr, &tex2dNull, cpuAt(kDirectNativeWaterExclusionMaskSrvSlot));
        dev->CreateShaderResourceView(nullptr, &tex2dNull, cpuAt(kDirectNativeScreenShadowMaskSrvSlot));
        tex2dNull.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        dev->CreateShaderResourceView(nullptr, &tex2dNull, cpuAt(kDirectNativeGtaoOcclusionSrvSlot));
        dev->CreateShaderResourceView(nullptr, &tex2dNull, cpuAt(kDirectNativeDxrPrimaryAlbedoSrvSlot));
        D3D12_SHADER_RESOURCE_VIEW_DESC tex3dNull = {};
        tex3dNull.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        tex3dNull.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
        tex3dNull.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        tex3dNull.Texture3D.MostDetailedMip = 0u;
        tex3dNull.Texture3D.MipLevels = 1u;
        dev->CreateShaderResourceView(nullptr, &tex3dNull, cpuAt(kDirectNativeVolFogFroxelSrvSlot));
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterPreAlphaHdrSrvSlot);
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeSceneDepthSrvSlot);
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterOpaqueShoreDepthSrvSlot);
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterExclusionMaskSrvSlot);
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativePlanarMirrorSrvSlot);
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeDxrReflSrvSlot);
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeGtaoOcclusionSrvSlot);
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeDxrPrimaryAlbedoSrvSlot);
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeVolFogFroxelSrvSlot);

        // 8252u..8255u: Weather Shelter Depth (R32_FLOAT), 2D World Cloud Map (R16_FLOAT),
        // Quarter-Res Volumetric Clouds (RGBA16F), and Region Water Terrain Heightfield (R32_FLOAT)
        D3D12_SHADER_RESOURCE_VIEW_DESC weatherNull = {};
        weatherNull.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        weatherNull.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        weatherNull.Texture2D.MipLevels = 1u;
        weatherNull.Format = DXGI_FORMAT_R32_FLOAT;
        dev->CreateShaderResourceView(nullptr, &weatherNull, cpuAt(kDirectNativeWeatherShelterSrvSlot));
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC landNull = {};
            landNull.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
            landNull.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            landNull.Texture2DArray.MipLevels = 1u;
            landNull.Texture2DArray.ArraySize = static_cast<UINT>(kSeaLandSpanM.size());
            landNull.Format = DXGI_FORMAT_R32_FLOAT;
            dev->CreateShaderResourceView(nullptr, &landNull, cpuAt(kDirectNativeWaterTerrainHeightSrvSlot));
        }
        weatherNull.Format = DXGI_FORMAT_R16_FLOAT;
        dev->CreateShaderResourceView(nullptr, &weatherNull, cpuAt(kDirectNativeWeatherCloudMapSrvSlot));
        weatherNull.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        dev->CreateShaderResourceView(nullptr, &weatherNull, cpuAt(kDirectNativeWeatherVolCloudsSrvSlot));
        D3D12_SHADER_RESOURCE_VIEW_DESC waterFoamNull = {};
        waterFoamNull.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        waterFoamNull.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        waterFoamNull.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        waterFoamNull.Texture2D.MipLevels = 10u;
        dev->CreateShaderResourceView(nullptr, &waterFoamNull, cpuAt(kDirectNativeWaterFoamSrvSlot));
        D3D12_SHADER_RESOURCE_VIEW_DESC waterFftNull = {};
        waterFftNull.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        waterFftNull.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        waterFftNull.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        waterFftNull.Texture2DArray.MostDetailedMip = 0u;
        waterFftNull.Texture2DArray.MipLevels = 5u;
        waterFftNull.Texture2DArray.FirstArraySlice = 0u;
        waterFftNull.Texture2DArray.ArraySize = 6u;
        dev->CreateShaderResourceView(nullptr, &waterFftNull, cpuAt(kDirectNativeWaterFftAtlasSrvSlot));
        D3D12_SHADER_RESOURCE_VIEW_DESC waterFoamSimNull = {};
        waterFoamSimNull.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        waterFoamSimNull.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        waterFoamSimNull.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        waterFoamSimNull.Texture2DArray.MipLevels = 1u;
        waterFoamSimNull.Texture2DArray.ArraySize = 2u;
        dev->CreateShaderResourceView(nullptr, &waterFoamSimNull, cpuAt(kDirectNativeWaterFoamSimSrvSlot));
        D3D12_SHADER_RESOURCE_VIEW_DESC snowTrailNull = {};
        snowTrailNull.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        snowTrailNull.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        snowTrailNull.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        snowTrailNull.Texture2D.MipLevels = 1u;
        dev->CreateShaderResourceView(nullptr, &snowTrailNull, cpuAt(kDirectNativeWeatherSnowTrailSrvSlot));
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWeatherShelterSrvSlot);
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWeatherCloudMapSrvSlot);
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWeatherVolCloudsSrvSlot);
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterTerrainHeightSrvSlot);
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterFoamSrvSlot);
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterFftAtlasSrvSlot);
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterFoamSimSrvSlot);
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWeatherSnowTrailSrvSlot);
        nextGenState().lastBoundWeatherShelterDepth = nullptr;
        nextGenState().lastBoundWeatherShelterHeap = nullptr;
        nextGenState().lastBoundWeatherCloudMap = nullptr;
        nextGenState().lastBoundWeatherCloudMapHeap = nullptr;
        nextGenState().lastBoundWeatherVolClouds = nullptr;
        nextGenState().lastBoundWeatherVolCloudsHeap = nullptr;
        nextGenState().boundWaterLandD3D12 = nullptr;
        nextGenState().boundWaterLandHeap = nullptr;
        nextGenState().lastBoundWaterFoam = nullptr;
        nextGenState().lastBoundWaterFoamHeap = nullptr;
        nextGenState().lastBoundWaterFftAtlas = nullptr;
        nextGenState().lastBoundWaterFftAtlasHeap = nullptr;
        nextGenState().lastBoundWaterFoamSim = nullptr;
        nextGenState().lastBoundWaterFoamSimHeap = nullptr;
        nextGenState().lastBoundWeatherSnowTrail = nullptr;
        nextGenState().lastBoundWeatherSnowTrailHeap = nullptr;

        // 8198u, 8205u & R86 8218u..8225u: Primary + 16-Probe TextureCubeArray (8218u/8222u) + Metadata StructuredBuffer (8219u)
        D3D12_SHADER_RESOURCE_VIEW_DESC nullCubeDesc = {};
        nullCubeDesc.Format = DXGI_FORMAT_R11G11B10_FLOAT;
        nullCubeDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
        nullCubeDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        nullCubeDesc.TextureCube.MipLevels = 1u;
        dev->CreateShaderResourceView(nullptr, &nullCubeDesc, cpuAt(kDirectNativeLocalProbeSrvSlot));
        dev->CreateShaderResourceView(nullptr, &nullCubeDesc, cpuAt(kDirectNativeLocalProbeIrradianceSrvSlot));
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeLocalProbeSrvSlot);
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeLocalProbeIrradianceSrvSlot);

        D3D12_SHADER_RESOURCE_VIEW_DESC nullCubeArrDesc = {};
        nullCubeArrDesc.Format = DXGI_FORMAT_R11G11B10_FLOAT;
        nullCubeArrDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
        nullCubeArrDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        nullCubeArrDesc.TextureCubeArray.MostDetailedMip = 0u;
        nullCubeArrDesc.TextureCubeArray.MipLevels = 1u;
        nullCubeArrDesc.TextureCubeArray.First2DArrayFace = 0u;
        nullCubeArrDesc.TextureCubeArray.NumCubes = kDirectNativeMaxLocalProbeCubes;
        dev->CreateShaderResourceView(nullptr, &nullCubeArrDesc, cpuAt(kDirectNativeMultiProbeRadArraySrvSlot));
        dev->CreateShaderResourceView(nullptr, &nullCubeArrDesc, cpuAt(kDirectNativeMultiProbeIrrArraySrvSlot));
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeMultiProbeRadArraySrvSlot);
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeMultiProbeIrrArraySrvSlot);

        bufNull.Buffer.StructureByteStride = sizeof(FiredodoGpuLocalProbeMeta);
        dev->CreateShaderResourceView(nullptr, &bufNull, cpuAt(kDirectNativeMultiProbeMetaSrvSlot));
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeMultiProbeMetaSrvSlot);

        // Initialize slot 8223 (kDirectNativeAlphaOpticalDepthUavSlot, RWTexture2D<uint>) and
        // slot 8224 (kDirectNativeWaterRtSurfUavSlot, RWTexture2D<float4>) with matching null 2D UAVs
        // instead of null TextureCube SRVs so D3D12 validation matches shader UAV declarations before first bind.
        D3D12_UNORDERED_ACCESS_VIEW_DESC nullOptDepthUav = {};
        nullOptDepthUav.Format = DXGI_FORMAT_R32_UINT;
        nullOptDepthUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullOptDepthUav, cpuAt(kDirectNativeAlphaOpticalDepthUavSlot));
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeAlphaOpticalDepthUavSlot);

        D3D12_UNORDERED_ACCESS_VIEW_DESC nullWaterSurfUav = {};
        nullWaterSurfUav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        nullWaterSurfUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullWaterSurfUav, cpuAt(kDirectNativeWaterRtSurfUavSlot));
        firedodoCoreMarkMasterSrvDescriptorDirtyLocked(kDirectNativeWaterRtSurfUavSlot);

        masterSrvCacheState().lastBoundLocalProbeRadRes = nullptr;
        masterSrvCacheState().lastBoundLocalProbeRadGen = 0u;
        masterSrvCacheState().lastBoundLocalProbeIrrRes = nullptr;
        masterSrvCacheState().lastBoundLocalProbeIrrGen = 0u;
        masterSrvCacheState().hasInitializedNullLocalProbeSrvs = false;
        masterSrvCacheState().lastBoundMultiProbeRadRes.fill(nullptr);
        masterSrvCacheState().lastBoundMultiProbeRadGen.fill(0u);
        masterSrvCacheState().lastBoundMultiProbeIrrRes.fill(nullptr);
        masterSrvCacheState().lastBoundMultiProbeIrrGen.fill(0u);
        masterSrvCacheState().hasInitializedNullMultiProbeSrvs = false;
        nextGenState().lastBoundMultiProbeArrayHeap = nullptr;
        nextGenState().lastBoundMultiProbeMetaRes = nullptr;
        nextGenState().lastBoundMultiProbeMetaHeap = nullptr;
        masterSrvCacheState().lastBoundWaterSceneDepth = nullptr;
        masterSrvCacheState().lastBoundWaterSceneDepthHeap = nullptr;
        masterSrvCacheState().lastBoundWaterOpaqueShoreDepth = nullptr;
        masterSrvCacheState().lastBoundWaterOpaqueShoreDepthHeap = nullptr;
        masterSrvCacheState().lastBoundWaterTargetsHeap = nullptr;
        masterSrvCacheState().lastBoundPlanarMirrorHeap = nullptr;
        masterSrvCacheState().lastBoundGtaoTargetsHeap = nullptr;
        masterSrvCacheState().lastWave2BFallbackInitMasterHeap = heap;
    }

    static void initDirectNativePsoDesc(
        D3D12_GRAPHICS_PIPELINE_STATE_DESC& pso,
        ID3D12RootSignature* rootSignature,
        DXGI_FORMAT colorFormat) noexcept
    {
        std::memset(&pso, 0, sizeof(pso));
        pso.pRootSignature = rootSignature;
        pso.BlendState.AlphaToCoverageEnable = FALSE;
        pso.BlendState.IndependentBlendEnable = FALSE;
        auto& rt0 = pso.BlendState.RenderTarget[0];
        rt0.BlendEnable = FALSE;
        rt0.LogicOpEnable = FALSE;
        rt0.SrcBlend = D3D12_BLEND_ONE;
        rt0.DestBlend = D3D12_BLEND_ZERO;
        rt0.BlendOp = D3D12_BLEND_OP_ADD;
        rt0.SrcBlendAlpha = D3D12_BLEND_ONE;
        rt0.DestBlendAlpha = D3D12_BLEND_ZERO;
        rt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        rt0.LogicOp = D3D12_LOGIC_OP_NOOP;
        rt0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        pso.SampleMask = UINT_MAX;
        pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        pso.RasterizerState.FrontCounterClockwise = TRUE;
        pso.RasterizerState.DepthBias = D3D12_DEFAULT_DEPTH_BIAS;
        pso.RasterizerState.DepthBiasClamp = D3D12_DEFAULT_DEPTH_BIAS_CLAMP;
        pso.RasterizerState.SlopeScaledDepthBias = D3D12_DEFAULT_SLOPE_SCALED_DEPTH_BIAS;
        pso.RasterizerState.DepthClipEnable = TRUE;
        pso.RasterizerState.MultisampleEnable = FALSE;
        pso.RasterizerState.AntialiasedLineEnable = FALSE;
        pso.RasterizerState.ForcedSampleCount = 0u;
        pso.RasterizerState.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;
        pso.DepthStencilState.DepthEnable = FALSE;
        pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
        pso.DepthStencilState.StencilEnable = FALSE;
        pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pso.NumRenderTargets = 1u;
        pso.RTVFormats[0] = colorFormat;
        pso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        pso.SampleDesc.Count = 1u;
        pso.SampleDesc.Quality = 0u;
    }

    // The start screen needs this one and no other, so it is made at once and before the rest.
    static bool ensureDirectNativeUiPipelineLocked(FiredodoD3D12NativeCutoverState& st) noexcept
    {
        if (st.directPresentUiBatchPso) return true;
        const FiredodoPipelineCollector::OnThisThread atOnce(nullptr);
        ID3D12Device* dev = st.directPresentDevice;

        std::string uiBatchHlslSrc;
        {
            const char* candidatePaths[] = {
                "app_settings/shaders_hlsl/ui/d3d12_ui_batch_uber.hlsl",
                "indra/newview/app_settings/shaders_hlsl/ui/d3d12_ui_batch_uber.hlsl",
                "../../indra/newview/app_settings/shaders_hlsl/ui/d3d12_ui_batch_uber.hlsl"};
            for (const char* p : candidatePaths)
            {
                std::ifstream ifs(p, std::ios::binary);
                if (ifs.is_open())
                {
                    uiBatchHlslSrc.assign(
                        (std::istreambuf_iterator<char>(ifs)),
                        std::istreambuf_iterator<char>());
                    if (uiBatchHlslSrc.size() > 64u) break;
                }
            }
            if (uiBatchHlslSrc.size() <= 64u)
            {
                uiBatchHlslSrc = firedodoGetFallbackUiBatchHlsl();
            }
        }

        std::vector<std::uint8_t> uiVs, uiPs;
        const char* const uiTag = "ui/d3d12_ui_batch_uber_v29.hlsl";
        if (!firedodoCompileD3D12HlslBytecode(
                dev, uiTag, uiBatchHlslSrc.c_str(), uiBatchHlslSrc.size(), "VSMain", "vs", true, uiVs) ||
            !firedodoCompileD3D12HlslBytecode(
                dev, uiTag, uiBatchHlslSrc.c_str(), uiBatchHlslSrc.size(), "PSMain", "ps", true, uiPs))
        {
            return false;
        }

        D3D12_INPUT_ELEMENT_DESC uiInputElems[3] = {
            {"POSITION", 0u, DXGI_FORMAT_R32G32_FLOAT,   0u, 0u,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
            {"TEXCOORD", 0u, DXGI_FORMAT_R32G32_FLOAT,   0u, 8u,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
            {"COLOR",    0u, DXGI_FORMAT_R8G8B8A8_UNORM, 0u, 16u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
        };

        D3D12_GRAPHICS_PIPELINE_STATE_DESC uiPso = {};
        initDirectNativePsoDesc(uiPso, st.directPresentRootSig, DXGI_FORMAT_R8G8B8A8_UNORM);
        uiPso.InputLayout = {uiInputElems, 3u};
        uiPso.VS = {uiVs.data(), uiVs.size()};
        uiPso.PS = {uiPs.data(), uiPs.size()};
        auto& rt0 = uiPso.BlendState.RenderTarget[0];
        rt0.BlendEnable = TRUE;
        rt0.SrcBlend = D3D12_BLEND_SRC_ALPHA;
        rt0.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        rt0.SrcBlendAlpha = D3D12_BLEND_ONE;
        rt0.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        rt0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        return SUCCEEDED(::firedodoLoadOrCreateGraphicsPso(
                   dev, L"direct_ui_batch", uiPso, &st.directPresentUiBatchPso)) &&
            st.directPresentUiBatchPso != nullptr;
    }

    bool ensureDirectNativePipelineStatesLocked(
        FiredodoD3D12NativeCutoverState& st,
        DXGI_FORMAT rtvFormat, bool sdrWorldColor, bool hdrWorldColor) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev) return false;
        const DXGI_FORMAT expectedWorldRtvFormat = hdrWorldColor
            ? DXGI_FORMAT_R16G16B16A16_FLOAT
            : (sdrWorldColor ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : rtvFormat);
        static DXGI_FORMAT sLastBuiltWorldRtvFormat = DXGI_FORMAT_UNKNOWN;
        static bool sLastBuiltRiggedHairReverseZ = false;
        auto& ng = nextGenState();
        if (sLastBuiltWorldRtvFormat != expectedWorldRtvFormat)
        {
            deferReleasePsoLocked(st, st.directPresentSkyPso);
            deferReleasePsoLocked(st, st.directPresentLitMeshPso);
            deferReleasePsoLocked(st, st.directPresentAlphaMaskPso);
            deferReleasePsoLocked(st, st.directPresentAlphaDepthPrepassPso);
            deferReleasePsoLocked(st, st.directPresentRiggedPbrGeometricAlphaPso);
            deferReleasePsoLocked(st, st.directPresentRiggedAlphaCorePso);
            deferReleasePsoLocked(st, st.directPresentRiggedAlphaFringePso);
            deferReleasePsoLocked(st, st.directPresentAlphaPso);
            deferReleasePsoLocked(st, st.directPresentPreWaterAlphaDepthPso);
            deferReleasePsoLocked(st, ng.fallbackAlphaAdditiveSrcAlphaPso);
            deferReleasePsoLocked(st, ng.fallbackAlphaAdditiveOneOnePso);
            deferReleasePsoLocked(st, ng.fallbackAlphaModulatePso);
            deferReleasePsoLocked(st, st.directPresentPbrGeometricAlphaPso);
            deferReleasePsoLocked(st, st.directPresentPbrAlphaBackCullPso);
            deferReleasePsoLocked(st, st.directPresentWaterPso);
            for (auto*& sp : ng.litOpaqueZeroWritePso)
            {
                deferReleasePsoLocked(st, sp);
            }
            deferReleasePsoLocked(st, ng.alphaMaskZeroWritePso);
            sLastBuiltWorldRtvFormat = expectedWorldRtvFormat;
        }
        const bool pbrEmissiveRgb = firedodoCorePbrEmissiveRgbTrialEnabled();
        const bool reverseMainDepth = firedodoCoreNativeMainReverseZTrialEnabled();
        if (sLastBuiltRiggedHairReverseZ != reverseMainDepth)
        {
            deferReleasePsoLocked(st, st.directPresentRiggedAlphaCorePso);
            deferReleasePsoLocked(st, st.directPresentRiggedAlphaFringePso);
            deferReleasePsoLocked(st, st.directPresentPreWaterAlphaDepthPso);
        }
        if (ng.builtZeroWriteRtvFormat != expectedWorldRtvFormat ||
            ng.builtZeroWriteReverseZ != reverseMainDepth ||
            ng.builtZeroWriteEmissiveRgb != pbrEmissiveRgb)
        {
            for (auto*& sp : ng.litOpaqueZeroWritePso)
            {
                deferReleasePsoLocked(st, sp);
            }
            deferReleasePsoLocked(st, ng.alphaMaskZeroWritePso);
        }
        if (ng.builtPrepassReverseZ != reverseMainDepth)
        {
            deferReleasePsoLocked(st, ng.prepassOpaquePso);
            deferReleasePsoLocked(st, ng.prepassMaskPso);
            deferReleasePsoLocked(st, ng.waterExclusionPso);
        }
        if (ng.waterExclusionReverseZ != reverseMainDepth && ng.waterExclusionPso != nullptr)
        {
            deferReleasePsoLocked(st, ng.waterExclusionPso);
        }
        const auto mainDepthCompare = reverseMainDepth
            ? D3D12_COMPARISON_FUNC_GREATER_EQUAL : D3D12_COMPARISON_FUNC_LESS_EQUAL;
        const int mainDepthBiasSign = reverseMainDepth ? -1 : 1;
        const float mainDepthBiasFloatSign = static_cast<float>(mainDepthBiasSign);

        const bool needPbrGeometricAlpha = firedodoCorePbrGeometricAlphaTrialEnabled() && !st.directPresentPbrGeometricAlphaPso;
        const bool needPbrAlphaSidedness = firedodoCorePbrAlphaSidednessTrialEnabled() && !st.directPresentPbrAlphaBackCullPso;
        const bool needRiggedPbrGeometricAlpha =
            firedodoCoreRiggedPbrGeometricDepthTrialEnabled() && !st.directPresentRiggedPbrGeometricAlphaPso;
        if (st.directPresentRootSig &&
            st.directPresentShadowPso &&
            st.directPresentShadowAlphaMaskPso &&
            st.directPresentSkyPso &&
            st.directPresentLitMeshPso &&
            st.directPresentAlphaMaskPso &&
            ng.litOpaqueZeroWritePso[0] &&
            ng.litOpaqueZeroWritePso[1] &&
            ng.litOpaqueZeroWritePso[2] &&
            ng.litOpaqueZeroWritePso[3] &&
            ng.skinCsRootSig &&
            ng.skinCsPso &&
            ng.skinnedTangentCsRootSig &&
            ng.skinnedTangentClearCsPso &&
            ng.skinnedTangentAccumCsPso &&
            ng.skinnedTangentFinalizeCsPso &&
            ng.prepassRootSig &&
            ng.prepassOpaquePso &&
            ng.prepassMaskPso &&
            ng.hiZCsRootSig &&
            ng.hiZMip0CsPso &&
            ng.hiZDownCsPso &&
            ng.hiZCullCsPso &&
            ng.prepassRtvHeap &&
            st.directPresentSelectionOutlinePso &&
            st.directPresentFaceSelectionPso &&
            st.directPresentAlphaDepthPrepassPso &&
            st.directPresentRiggedAlphaCorePso &&
            st.directPresentRiggedAlphaFringePso &&
            st.directPresentAlphaPso &&
            st.directPresentPreWaterAlphaDepthPso &&
            ng.fallbackAlphaAdditiveSrcAlphaPso &&
            ng.fallbackAlphaAdditiveOneOnePso &&
            ng.fallbackAlphaModulatePso &&
            ng.waterExclusionPso &&
            !needPbrGeometricAlpha &&
            !needPbrAlphaSidedness &&
            !needRiggedPbrGeometricAlpha &&
            st.directPresentWaterPso &&
            st.directPresentUiBatchPso &&
            st.directPresentSrvHeap &&
            st.directPresentSrvMasterHeap &&
            st.directPresentDefaultTexD3D12[0] &&
            st.directPresentDefaultTexD3D12[1] &&
            st.directPresentDefaultTexD3D12[2] &&
            st.directPresentDefaultTexD3D12[3])
        {
            return ensureDirectNativeBindlessAndIndirectPipelinesLocked(
                st, expectedWorldRtvFormat, sdrWorldColor, hdrWorldColor);
        }

        const std::string psoCachePath = ensureDiskPsoCacheLoadedOnce();
        const std::size_t psoCacheEntriesBefore = FiredodoD3D12DiskPsoCache::instance().entryCount();
        struct CutoverDiskPsoCacheFlushOnExit
        {
            const std::string& path;
            std::size_t before;
            ~CutoverDiskPsoCacheFlushOnExit() noexcept
            {
                saveDiskPsoCacheIfGrown(path, before);
            }
        } cutoverDiskCacheFlushGuard{psoCachePath, psoCacheEntriesBefore};

        if (!st.directPresentRootSig)
        {
            D3D12_DESCRIPTOR_RANGE srvRangeAlbedo = {};
            srvRangeAlbedo.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRangeAlbedo.NumDescriptors = 1u;
            srvRangeAlbedo.BaseShaderRegister = 0u;
            srvRangeAlbedo.RegisterSpace = 0u;
            srvRangeAlbedo.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

            D3D12_DESCRIPTOR_RANGE srvRangeShadow = {};
            srvRangeShadow.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRangeShadow.NumDescriptors = 1u;
            srvRangeShadow.BaseShaderRegister = 1u;
            srvRangeShadow.RegisterSpace = 0u;
            srvRangeShadow.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

            D3D12_DESCRIPTOR_RANGE srvRangeNormal = {};
            srvRangeNormal.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRangeNormal.NumDescriptors = 1u;
            srvRangeNormal.BaseShaderRegister = 2u;
            srvRangeNormal.RegisterSpace = 0u;
            srvRangeNormal.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

            D3D12_DESCRIPTOR_RANGE srvRangeOrm = {};
            srvRangeOrm.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRangeOrm.NumDescriptors = 1u;
            srvRangeOrm.BaseShaderRegister = 3u;
            srvRangeOrm.RegisterSpace = 0u;
            srvRangeOrm.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

            D3D12_DESCRIPTOR_RANGE srvRangeEmissive = {};
            srvRangeEmissive.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRangeEmissive.NumDescriptors = 1u;
            srvRangeEmissive.BaseShaderRegister = 4u;
            srvRangeEmissive.RegisterSpace = 0u;
            srvRangeEmissive.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

            D3D12_DESCRIPTOR_RANGE srvRangeLocalProbe = srvRangeEmissive;
            srvRangeLocalProbe.BaseShaderRegister = 5u;
            D3D12_DESCRIPTOR_RANGE probeMaterialRanges[4] = {
                srvRangeLocalProbe, srvRangeLocalProbe, srvRangeLocalProbe, srvRangeLocalProbe};
            probeMaterialRanges[0].OffsetInDescriptorsFromTableStart = 0u;
            UINT probeMaterialRangeCount = 1u;
            if (firedodoCorePbrBrdfLutTrialEnabled())
            {
                auto& range = probeMaterialRanges[probeMaterialRangeCount++];
                range.BaseShaderRegister = 6u;
                range.OffsetInDescriptorsFromTableStart = kPbrBrdfLutSrvSlot - kDirectNativeLocalProbeSrvSlot;
            }
            const bool pbrRoleUv = firedodoCorePbrRoleUvTrialEnabled();
            if (pbrRoleUv)
            {
                auto& range = probeMaterialRanges[probeMaterialRangeCount++];
                range.BaseShaderRegister = 7u;
                range.OffsetInDescriptorsFromTableStart = kPbrRoleUvSrvSlot - kDirectNativeLocalProbeSrvSlot;
            }
            if (firedodoCorePbrCapturedIblTrialEnabled())
            {
                auto& range = probeMaterialRanges[probeMaterialRangeCount++];
                range.BaseShaderRegister = 8u;
                range.OffsetInDescriptorsFromTableStart =
                    kDirectNativeLocalProbeIrradianceSrvSlot - kDirectNativeLocalProbeSrvSlot;
            }

            D3D12_ROOT_PARAMETER rootParams[9] = {};
            rootParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            rootParams[0].Constants.ShaderRegister = 0u;
            rootParams[0].Constants.RegisterSpace = 0u;
            rootParams[0].Constants.Num32BitValues = 52u;
            rootParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            rootParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            rootParams[1].DescriptorTable.NumDescriptorRanges = 1u;
            rootParams[1].DescriptorTable.pDescriptorRanges = &srvRangeAlbedo;
            rootParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            rootParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            rootParams[2].DescriptorTable.NumDescriptorRanges = 1u;
            rootParams[2].DescriptorTable.pDescriptorRanges = &srvRangeShadow;
            rootParams[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            rootParams[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            rootParams[3].Descriptor.ShaderRegister = 1u;
            rootParams[3].Descriptor.RegisterSpace = 0u;
            rootParams[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            rootParams[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            rootParams[4].DescriptorTable.NumDescriptorRanges = 1u;
            rootParams[4].DescriptorTable.pDescriptorRanges = &srvRangeNormal;
            rootParams[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            rootParams[5].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            rootParams[5].DescriptorTable.NumDescriptorRanges = 1u;
            rootParams[5].DescriptorTable.pDescriptorRanges = &srvRangeOrm;
            rootParams[5].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            rootParams[6].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            rootParams[6].DescriptorTable.NumDescriptorRanges = 1u;
            rootParams[6].DescriptorTable.pDescriptorRanges = &srvRangeEmissive;
            rootParams[6].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            rootParams[7] = rootParams[6];
            rootParams[7].DescriptorTable.NumDescriptorRanges = probeMaterialRangeCount;
            rootParams[7].DescriptorTable.pDescriptorRanges = probeMaterialRanges;
            if (pbrRoleUv)
            {
                rootParams[7].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
            }

            rootParams[8].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            rootParams[8].Constants.ShaderRegister = 2u;
            rootParams[8].Constants.Num32BitValues = 4u;
            rootParams[8].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            D3D12_STATIC_SAMPLER_DESC staticSamplers[2] = {};
            staticSamplers[0].Filter = D3D12_FILTER_ANISOTROPIC;
            staticSamplers[0].AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
            staticSamplers[0].AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
            staticSamplers[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
            staticSamplers[0].MipLODBias = 0.0f;
            staticSamplers[0].MaxAnisotropy = 16u;
            staticSamplers[0].ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
            staticSamplers[0].BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
            staticSamplers[0].MinLOD = 0.0f;
            staticSamplers[0].MaxLOD = D3D12_FLOAT32_MAX;
            staticSamplers[0].ShaderRegister = 0u;
            staticSamplers[0].RegisterSpace = 0u;
            staticSamplers[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            staticSamplers[1] = staticSamplers[0];
            staticSamplers[1].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            staticSamplers[1].MaxAnisotropy = 1u;
            staticSamplers[1].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            staticSamplers[1].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            staticSamplers[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            staticSamplers[1].ShaderRegister = 1u;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = pbrEmissiveRgb ? 9u : 8u;
            rsDesc.pParameters = rootParams;
            rsDesc.NumStaticSamplers = 2u;
            rsDesc.pStaticSamplers = staticSamplers;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

            if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    dev, rsDesc, L"Firedodo_DirectPresentRootSig", st.directPresentRootSig))
            {
                return false;
            }
        }

        if (!st.directPresentSrvMasterHeap)
        {
            D3D12_DESCRIPTOR_HEAP_DESC masterHeapDesc = {};
            masterHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            masterHeapDesc.NumDescriptors = kDirectNativeSrvHeapDescriptors;
            masterHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            masterHeapDesc.NodeMask = 0u;
            ID3D12DescriptorHeap* masterHeap = nullptr;
            if (FAILED(dev->CreateDescriptorHeap(
                    &masterHeapDesc,
                    __uuidof(ID3D12DescriptorHeap),
                    reinterpret_cast<void**>(&masterHeap))) || !masterHeap)
            {
                if (masterHeap) masterHeap->Release();
                return false;
            }
            (void)masterHeap->SetName(L"Firedodo_MasterSrvCpuHeap");
            const U32 descriptorSize = dev->GetDescriptorHandleIncrementSize(
                D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

            // Every copied master entry must be initialized, including unused slots.
            D3D12_SHADER_RESOURCE_VIEW_DESC nullSrvDesc = {};
            nullSrvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            nullSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            nullSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            nullSrvDesc.Texture2D.MostDetailedMip = 0u;
            nullSrvDesc.Texture2D.MipLevels = 1u;
            D3D12_CPU_DESCRIPTOR_HANDLE nullSrv = masterHeap->GetCPUDescriptorHandleForHeapStart();
            for (U32 di = 0u; di < kDirectNativeSrvHeapDescriptors; ++di)
            {
                dev->CreateShaderResourceView(nullptr, &nullSrvDesc, nullSrv);
                nullSrv.ptr += static_cast<SIZE_T>(descriptorSize);
            }
            writeWave2BMasterHeapTypedFallbackSrvsLocked(
                dev, masterHeap, descriptorSize, st.directPresentShadowDepthD3D12);
            st.directPresentSrvDescriptorSize = descriptorSize;
            st.directPresentSrvMasterHeap = masterHeap;
            firedodoCoreMarkAllMasterSrvSlotsFullSyncLocked();
        }

        if (!st.directPresentSrvHeap)
        {
            D3D12_DESCRIPTOR_HEAP_DESC srvHeapDesc = {};
            srvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            srvHeapDesc.NumDescriptors =
                kDirectNativeSrvHeapDescriptors * kDirectNativeSrvFrameRegionCount;
            srvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            srvHeapDesc.NodeMask = 0u;
            ID3D12DescriptorHeap* srvHeap = nullptr;
            if (FAILED(dev->CreateDescriptorHeap(
                    &srvHeapDesc,
                    __uuidof(ID3D12DescriptorHeap),
                    reinterpret_cast<void**>(&srvHeap))) || !srvHeap)
            {
                if (srvHeap) srvHeap->Release();
                return false;
            }
            (void)srvHeap->SetName(L"Firedodo_UnifiedSrvShaderVisibleHeap");
            setD3D12PageableResidencyPriorityHigh(dev, srvHeap);
            st.directPresentSrvHeap = srvHeap;
            firedodoCoreMarkAllMasterSrvSlotsFullSyncLocked();
        }

        if (!st.directPresentDefaultTexD3D12[0] ||
            !st.directPresentDefaultTexD3D12[1] ||
            !st.directPresentDefaultTexD3D12[2] ||
            !st.directPresentDefaultTexD3D12[3])
        {
            auto releasePartialDefaults = [&]() noexcept {
                for (U32 k = 0u; k < 4u; ++k)
                {
                    if (st.directPresentDefaultTexD3D12[k])
                    {
                        st.directPresentDefaultTexD3D12[k]->Release();
                        st.directPresentDefaultTexD3D12[k] = nullptr;
                    }
                    if (st.directPresentDefaultTexUpload[k])
                    {
                        st.directPresentDefaultTexUpload[k]->Release();
                        st.directPresentDefaultTexUpload[k] = nullptr;
                    }
                }
                st.directPresentDefaultTexUploaded = false;
                st.directPresentDefaultTexUploadFence = 0u;
            };
            releasePartialDefaults();

            D3D12_HEAP_PROPERTIES defaultHeap = {};
            defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defaultHeap.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
            defaultHeap.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
            defaultHeap.CreationNodeMask = 1u;
            defaultHeap.VisibleNodeMask = 1u;

            D3D12_HEAP_PROPERTIES uploadHeap = {};
            uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
            uploadHeap.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
            uploadHeap.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
            uploadHeap.CreationNodeMask = 1u;
            uploadHeap.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC texDesc = {};
            texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            texDesc.Alignment = 0u;
            texDesc.Width = 32u;
            texDesc.Height = 32u;
            texDesc.DepthOrArraySize = 1;
            texDesc.MipLevels = 1;
            texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            texDesc.SampleDesc.Count = 1u;
            texDesc.SampleDesc.Quality = 0u;
            texDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            texDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

            D3D12_RESOURCE_DESC upDesc = {};
            upDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            upDesc.Alignment = 0u;
            upDesc.Width = 256u * 32u;
            upDesc.Height = 1u;
            upDesc.DepthOrArraySize = 1;
            upDesc.MipLevels = 1;
            upDesc.Format = DXGI_FORMAT_UNKNOWN;
            upDesc.SampleDesc.Count = 1u;
            upDesc.SampleDesc.Quality = 0u;
            upDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            upDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

            for (U32 ti = 0u; ti < 4u; ++ti)
            {
                if (FAILED(dev->CreateCommittedResource(
                        &defaultHeap,
                        D3D12_HEAP_FLAG_NONE,
                        &texDesc,
                        D3D12_RESOURCE_STATE_COPY_DEST,
                        nullptr,
                        __uuidof(ID3D12Resource),
                        reinterpret_cast<void**>(&st.directPresentDefaultTexD3D12[ti]))) ||
                    !st.directPresentDefaultTexD3D12[ti])
                {
                    releasePartialDefaults();
                    return false;
                }
                (void)st.directPresentDefaultTexD3D12[ti]->SetName(L"Firedodo_DefaultFallbackTex");
                if (FAILED(dev->CreateCommittedResource(
                        &uploadHeap,
                        D3D12_HEAP_FLAG_NONE,
                        &upDesc,
                        D3D12_RESOURCE_STATE_GENERIC_READ,
                        nullptr,
                        __uuidof(ID3D12Resource),
                        reinterpret_cast<void**>(&st.directPresentDefaultTexUpload[ti]))) ||
                    !st.directPresentDefaultTexUpload[ti])
                {
                    releasePartialDefaults();
                    return false;
                }
                (void)st.directPresentDefaultTexUpload[ti]->SetName(L"Firedodo_DefaultFallbackTexUpload");

                void* mapped = nullptr;
                const D3D12_RANGE emptyRead = {0u, 0u};
                if (FAILED(st.directPresentDefaultTexUpload[ti]->Map(0u, &emptyRead, &mapped)) || !mapped)
                {
                    releasePartialDefaults();
                    return false;
                }
                {
                    auto* dstBytes = static_cast<std::uint8_t*>(mapped);
                    std::memset(dstBytes, 0, 256u * 32u);
                    for (U32 y = 0u; y < 32u; ++y)
                    {
                        auto* row = dstBytes + y * 256u;
                        for (U32 x = 0u; x < 32u; ++x)
                        {
                            std::uint8_t r = 255u, g = 255u, b = 255u, a = 255u;
                            const U32 h = ((x * 73u) ^ (y * 151u) ^ ((x + y) * 37u)) & 31u;
                            if (ti == 1u)
                            {
                                r = static_cast<std::uint8_t>(215u + (h % 36u));
                                g = static_cast<std::uint8_t>(225u + (h % 30u));
                                b = static_cast<std::uint8_t>(205u + (h % 28u));
                            }
                            else if (ti == 2u)
                            {
                                r = 172u;
                                g = 176u;
                                b = 182u;
                                a = 255u;
                            }
                            else if (ti == 3u)
                            {
                                r = static_cast<std::uint8_t>(190u + (h % 50u));
                                g = static_cast<std::uint8_t>(218u + (h % 36u));
                                b = static_cast<std::uint8_t>(240u + (h % 15u));
                                a = 225u;
                            }
                            row[x * 4u + 0u] = r;
                            row[x * 4u + 1u] = g;
                            row[x * 4u + 2u] = b;
                            row[x * 4u + 3u] = a;
                        }
                    }
                    st.directPresentDefaultTexUpload[ti]->Unmap(0u, nullptr);
                }

                D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
                srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srvDesc.Texture2D.MostDetailedMip = 0u;
                srvDesc.Texture2D.MipLevels = 1u;

                D3D12_CPU_DESCRIPTOR_HANDLE cpuSrv = st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
                cpuSrv.ptr += static_cast<SIZE_T>(ti) * st.directPresentSrvDescriptorSize;
                dev->CreateShaderResourceView(st.directPresentDefaultTexD3D12[ti], &srvDesc, cpuSrv);
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC srvDescFallback = {};
            srvDescFallback.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            srvDescFallback.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvDescFallback.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDescFallback.Texture2D.MostDetailedMip = 0u;
            srvDescFallback.Texture2D.MipLevels = 1u;
            for (U32 di = 4u; di < kDirectNativeSrvHeapDescriptors; ++di)
            {
                D3D12_CPU_DESCRIPTOR_HANDLE cpuSrv = st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
                cpuSrv.ptr += static_cast<SIZE_T>(di) * st.directPresentSrvDescriptorSize;
                dev->CreateShaderResourceView(st.directPresentDefaultTexD3D12[0], &srvDescFallback, cpuSrv);
            }
            writeWave2BMasterHeapTypedFallbackSrvsLocked(
                dev,
                st.directPresentSrvMasterHeap,
                st.directPresentSrvDescriptorSize,
                st.directPresentShadowDepthD3D12);
            if (firedodoCorePbrBrdfLutTrialEnabled())
            {
                auto brdfSrv = st.directPresentSrvMasterHeap->GetCPUDescriptorHandleForHeapStart();
                brdfSrv.ptr += static_cast<SIZE_T>(kPbrBrdfLutSrvSlot) * st.directPresentSrvDescriptorSize;
                firedodo_d3d12_brdf_lut::writeSrv(dev, nullptr, brdfSrv);
            }
            st.directPresentDefaultTexUploaded = false;
            firedodoCoreMarkAllMasterSrvSlotsFullSyncLocked();
        }

        updateDirectNativeShadowSrvLocked(st);

        if (!ensureDirectNativeUiPipelineLocked(st)) return false;

        const char* kNativeCutover3DAndSkyHlsl = firedodoGetNativeCutover3DAndSkyHlsl();
        std::string reverseDepthHlsl;
        const char* worldDepthShaderSource = kNativeCutover3DAndSkyHlsl;
        if (reverseMainDepth)
        {
            reverseDepthHlsl = "#define FIREDODO_NATIVE_MAIN_REVERSE_Z 1\n";
            reverseDepthHlsl += kNativeCutover3DAndSkyHlsl;
            worldDepthShaderSource = reverseDepthHlsl.c_str();
        }
        std::string worldColorHlsl;
        const char* skyPixelShaderSource = worldDepthShaderSource;
        const char* waterPixelShaderSource = kNativeCutover3DAndSkyHlsl;
        if (hdrWorldColor)
        {
            worldColorHlsl = "#define FIREDODO_HDR_WORLD_RTV 1\n";
            worldColorHlsl += worldDepthShaderSource;
            skyPixelShaderSource = worldColorHlsl.c_str();
            waterPixelShaderSource = skyPixelShaderSource;
        }
        else if (sdrWorldColor)
        {
            worldColorHlsl = "#define FIREDODO_SDR_WORLD_RTV 1\n";
            worldColorHlsl += worldDepthShaderSource;
            skyPixelShaderSource = worldColorHlsl.c_str();
            waterPixelShaderSource = skyPixelShaderSource;
        }
        const bool pbrAuthoredMask = firedodoCorePbrAuthoredMaskTrialEnabled();
        std::string authoredMaskHlsl, reverseAuthoredMaskHlsl;
        const char* alphaMaskShaderSource = kNativeCutover3DAndSkyHlsl;
        const char* meshVertexShaderSource = worldDepthShaderSource;
        if (pbrAuthoredMask)
        {
            authoredMaskHlsl = "#define FIREDODO_PBR_AUTHORED_MASK 1\n";
            authoredMaskHlsl += kNativeCutover3DAndSkyHlsl;
            alphaMaskShaderSource = authoredMaskHlsl.c_str();
            meshVertexShaderSource = alphaMaskShaderSource;
            if (reverseMainDepth)
            {
                reverseAuthoredMaskHlsl = "#define FIREDODO_PBR_AUTHORED_MASK 1\n";
                reverseAuthoredMaskHlsl += worldDepthShaderSource;
                meshVertexShaderSource = reverseAuthoredMaskHlsl.c_str();
            }
        }
        std::string litMaterialHlsl;
        const char* litShaderSource = alphaMaskShaderSource;
        const bool pbrCapturedIbl = firedodoCorePbrCapturedIblTrialEnabled();
        const bool pbrRoleUv = firedodoCorePbrRoleUvTrialEnabled();
        std::string roleUvVertexHlsl;
        if (pbrRoleUv)
        {
            roleUvVertexHlsl = "#define FIREDODO_PBR_ROLE_UV 1\n";
            roleUvVertexHlsl += meshVertexShaderSource;
            meshVertexShaderSource = roleUvVertexHlsl.c_str();
        }
        if (pbrEmissiveRgb || pbrCapturedIbl || pbrRoleUv || sdrWorldColor || hdrWorldColor)
        {
            if (hdrWorldColor)
            {
                litMaterialHlsl += "#define FIREDODO_HDR_WORLD_RTV 1\n";
            }
            else if (sdrWorldColor)
            {
                litMaterialHlsl += "#define FIREDODO_PBR_SDR_COLOR 1\n#define FIREDODO_SDR_WORLD_RTV 1\n";
            }
            if (pbrRoleUv) litMaterialHlsl += "#define FIREDODO_PBR_ROLE_UV 1\n";
            if (pbrEmissiveRgb) litMaterialHlsl += "#define FIREDODO_PBR_EMISSIVE_RGB 1\n";
            if (pbrCapturedIbl) litMaterialHlsl += "#define FIREDODO_PBR_CAPTURED_IBL 1\n";
            litMaterialHlsl += alphaMaskShaderSource;
            litShaderSource = litMaterialHlsl.c_str();
        }

        const char* skyPsCacheKey = hdrWorldColor
            ? "native_cutover_sky_ps_v30_hdr"
            : (sdrWorldColor ? "native_cutover_sky_ps_v30_sdr" : "native_cutover_sky_ps_v30");
        const bool csmDiagnostic = tCsmShaderProbe && hdrWorldColor;
        std::string csmClassicOpaqueSource;
        if (csmDiagnostic &&
            (!tCsmShaderProbe(FiredodoNativeCsmProbeRoute::ClassicDepthWrite, litShaderSource,
                csmClassicOpaqueSource) || csmClassicOpaqueSource.empty()))
        {
            return false;
        }
        const char* classicOpaqueSource = csmDiagnostic ? csmClassicOpaqueSource.c_str() : litShaderSource;
        const char* meshOpaquePsCacheKey = hdrWorldColor
            ? (csmDiagnostic ? "native_cutover_mesh_opaque_v57_hdr_csm_probe2" : "native_cutover_mesh_opaque_v57_hdr")
            : (sdrWorldColor ? "native_cutover_mesh_opaque_v57_sdr" : "native_cutover_mesh_opaque_v57");
        const char* meshPsCacheKey = hdrWorldColor
            ? "native_cutover_mesh_v58_hdr"
            : (sdrWorldColor ? "native_cutover_mesh_v58_sdr" : "native_cutover_mesh_v58");
        const char* waterPsCacheKey = hdrWorldColor
            ? "native_cutover_water_v56_hdr"
            : (sdrWorldColor ? "native_cutover_water_v56_sdr" : "native_cutover_water_v56");

        auto compileSm66OrFallback = [&](const char* cacheKey,
                                         const char* src,
                                         const char* entry,
                                         const char* stage,
                                         std::vector<std::uint8_t>& outBytes) noexcept -> bool {
            return firedodoCompileD3D12HlslBytecode(
                dev, cacheKey, src, src ? std::strlen(src) : 0u, entry, stage, true, outBytes);
        };

        std::vector<std::uint8_t> shadowVs, shadowMaskVs, shadowMaskPs, skyVs, skyPs, meshVs, meshOpaquePs, meshPs, waterPs;
        std::vector<std::uint8_t> selectionVs, selectionGs, selectionPs;
        std::vector<std::uint8_t> faceSelectionVs, faceSelectionPs;
        if (!compileSm66OrFallback("native_cutover_shadow_v34", kNativeCutover3DAndSkyHlsl, "VSShadowMain", "vs", shadowVs) ||
            !compileSm66OrFallback("native_cutover_shadow_mask_vs_v30", kNativeCutover3DAndSkyHlsl, "VSShadowMaskMain", "vs", shadowMaskVs) ||
            !compileSm66OrFallback("native_cutover_shadow_mask_ps_v30", alphaMaskShaderSource, "PSShadowMaskMain", "ps", shadowMaskPs) ||
            !compileSm66OrFallback("native_cutover_sky_vs_v29", worldDepthShaderSource, "VSSkyMain", "vs", skyVs) ||
            !compileSm66OrFallback(skyPsCacheKey, skyPixelShaderSource, "PSSkyMain", "ps", skyPs) ||
            !compileSm66OrFallback("native_cutover_mesh_vs_v34", meshVertexShaderSource, "VSLitMeshMain", "vs", meshVs) ||
            !compileSm66OrFallback(meshOpaquePsCacheKey, classicOpaqueSource, "PSLitOpaqueMain", "ps", meshOpaquePs) ||
            !compileSm66OrFallback(meshPsCacheKey, litShaderSource, "PSLitMeshMain", "ps", meshPs) ||
            !compileDirectNativeHlslCached("native_cutover_selection_outline", worldDepthShaderSource, "VSSelectionOutlineMain", "vs_5_0", selectionVs) ||
            !compileDirectNativeHlslCached("native_cutover_selection_outline", worldDepthShaderSource, "GSSelectionOutlineMain", "gs_5_0", selectionGs) ||
            !compileDirectNativeHlslCached("native_cutover_selection_outline", kNativeCutover3DAndSkyHlsl, "PSSelectionOutlineMain", "ps_5_0", selectionPs) ||
            !compileSm66OrFallback("native_cutover_face_selection_v29", worldDepthShaderSource, "VSFaceSelectionMain", "vs", faceSelectionVs) ||
            !compileSm66OrFallback("native_cutover_face_selection_v29", kNativeCutover3DAndSkyHlsl, "PSFaceSelectionMain", "ps", faceSelectionPs) ||
            !compileSm66OrFallback(waterPsCacheKey, waterPixelShaderSource, "PSWaterMain", "ps", waterPs))
        {
            return false;
        }

        D3D12_INPUT_ELEMENT_DESC meshInputElems[4] = {
            {"POSITION",     0u, DXGI_FORMAT_R32G32B32_FLOAT,    0u, 0u,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
            {"NORMAL",       0u, DXGI_FORMAT_R32G32B32_FLOAT,    0u, 12u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
            {"TEXCOORD",     0u, DXGI_FORMAT_R32G32_FLOAT,       0u, 24u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
            {"COLOR",        0u, DXGI_FORMAT_R8G8B8A8_UNORM,     0u, 32u, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
        };


        auto initCommonPsoDesc = [&](D3D12_GRAPHICS_PIPELINE_STATE_DESC& pso, bool worldColor = false) {
            initDirectNativePsoDesc(pso, st.directPresentRootSig, worldColor ? expectedWorldRtvFormat : rtvFormat);
        };

        // Round 66: Batch classic/fallback/specialized-zero-write graphics PSOs across parallel workers.
        FiredodoParallelPsoBatch directPsoBatch(dev);

        if (!st.directPresentShadowPso)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC shadowPso = {};
            initCommonPsoDesc(shadowPso);
            shadowPso.InputLayout = {meshInputElems, 4u};
            shadowPso.VS = {shadowVs.data(), shadowVs.size()};
            shadowPso.PS = {nullptr, 0u};
            shadowPso.NumRenderTargets = 0u;
            shadowPso.RTVFormats[0] = DXGI_FORMAT_UNKNOWN;
            shadowPso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            shadowPso.DepthStencilState.DepthEnable = TRUE;
            shadowPso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
            shadowPso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
            shadowPso.RasterizerState.DepthClipEnable = FALSE;
            shadowPso.RasterizerState.DepthBias = 650;
            shadowPso.RasterizerState.DepthBiasClamp = 0.0045f;
            shadowPso.RasterizerState.SlopeScaledDepthBias = 1.85f;
            directPsoBatch.enqueueGraphics(L"direct_shadow", shadowPso, &st.directPresentShadowPso);
        }

        if (!st.directPresentShadowAlphaMaskPso)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC shadowMaskPso = {};
            initCommonPsoDesc(shadowMaskPso);
            shadowMaskPso.InputLayout = {meshInputElems, 4u};
            shadowMaskPso.VS = {shadowMaskVs.data(), shadowMaskVs.size()};
            shadowMaskPso.PS = {shadowMaskPs.data(), shadowMaskPs.size()};
            shadowMaskPso.NumRenderTargets = 0u;
            shadowMaskPso.RTVFormats[0] = DXGI_FORMAT_UNKNOWN;
            shadowMaskPso.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            shadowMaskPso.DepthStencilState.DepthEnable = TRUE;
            shadowMaskPso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
            shadowMaskPso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
            shadowMaskPso.RasterizerState.DepthClipEnable = FALSE;
            shadowMaskPso.RasterizerState.DepthBias = 500;
            shadowMaskPso.RasterizerState.DepthBiasClamp = 0.0040f;
            shadowMaskPso.RasterizerState.SlopeScaledDepthBias = 1.50f;
            directPsoBatch.enqueueGraphics(L"direct_shadow_alpha_mask", shadowMaskPso, &st.directPresentShadowAlphaMaskPso);
        }

        if (!st.directPresentSkyPso)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC skyPso = {};
            initCommonPsoDesc(skyPso, true);
            skyPso.VS = {skyVs.data(), skyVs.size()};
            skyPso.PS = {skyPs.data(), skyPs.size()};
            skyPso.DepthStencilState.DepthEnable = TRUE;
            skyPso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
            skyPso.DepthStencilState.DepthFunc = mainDepthCompare;
            directPsoBatch.enqueueGraphics(L"direct_sky", skyPso, &st.directPresentSkyPso);
        }

        if (!st.directPresentLitMeshPso)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC meshPso = {};
            initCommonPsoDesc(meshPso, true);
            meshPso.InputLayout = {meshInputElems, 4u};
            meshPso.VS = {meshVs.data(), meshVs.size()};
            meshPso.PS = {meshOpaquePs.data(), meshOpaquePs.size()};
            meshPso.DepthStencilState.DepthEnable = TRUE;
            meshPso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
            meshPso.DepthStencilState.DepthFunc = mainDepthCompare;
            directPsoBatch.enqueueGraphics(L"direct_lit_mesh", meshPso, &st.directPresentLitMeshPso);
        }

        if (!st.directPresentSelectionOutlinePso)
        {
            D3D12_INPUT_ELEMENT_DESC selectionInputElems[] = {
                {"POSITION", 0u, DXGI_FORMAT_R32G32B32_FLOAT, 0u,
                    offsetof(FiredodoD3D12SelectionVertex, positionCamRel), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
                {"COLOR", 0u, DXGI_FORMAT_R8G8B8A8_UNORM, 0u,
                    offsetof(FiredodoD3D12SelectionVertex, color), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0u},
            };
            D3D12_GRAPHICS_PIPELINE_STATE_DESC selectionPso = {};
            initCommonPsoDesc(selectionPso);
            selectionPso.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
            selectionPso.InputLayout = {selectionInputElems, 2u};
            selectionPso.VS = {selectionVs.data(), selectionVs.size()};
            selectionPso.GS = {selectionGs.data(), selectionGs.size()};
            selectionPso.PS = {selectionPs.data(), selectionPs.size()};
            selectionPso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
            selectionPso.DepthStencilState.DepthEnable = TRUE;
            selectionPso.DepthStencilState.DepthFunc = mainDepthCompare;
            auto& selectionRt0 = selectionPso.BlendState.RenderTarget[0];
            selectionRt0.BlendEnable = TRUE;
            selectionRt0.SrcBlend = D3D12_BLEND_SRC_ALPHA;
            selectionRt0.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
            selectionRt0.SrcBlendAlpha = D3D12_BLEND_ONE;
            selectionRt0.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
            selectionRt0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            directPsoBatch.enqueueGraphics(L"direct_selection_outline", selectionPso, &st.directPresentSelectionOutlinePso);
        }

        if (!st.directPresentFaceSelectionPso)
        {
            const D3D12_INPUT_ELEMENT_DESC faceSelectionInputElems[] = {meshInputElems[0], meshInputElems[2]};
            D3D12_GRAPHICS_PIPELINE_STATE_DESC faceSelectionPso = {};
            initCommonPsoDesc(faceSelectionPso);
            faceSelectionPso.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
            faceSelectionPso.InputLayout = {faceSelectionInputElems, 2u};
            faceSelectionPso.VS = {faceSelectionVs.data(), faceSelectionVs.size()};
            faceSelectionPso.PS = {faceSelectionPs.data(), faceSelectionPs.size()};
            faceSelectionPso.DepthStencilState.DepthEnable = TRUE;
            faceSelectionPso.DepthStencilState.DepthFunc = mainDepthCompare;
            auto& faceSelectionRt0 = faceSelectionPso.BlendState.RenderTarget[0];
            faceSelectionRt0.BlendEnable = TRUE;
            faceSelectionRt0.SrcBlend = D3D12_BLEND_SRC_ALPHA;
            faceSelectionRt0.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
            faceSelectionRt0.SrcBlendAlpha = D3D12_BLEND_ONE;
            faceSelectionRt0.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
            faceSelectionRt0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            directPsoBatch.enqueueGraphics(L"direct_face_selection", faceSelectionPso, &st.directPresentFaceSelectionPso);
        }

        if (!st.directPresentAlphaMaskPso)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC maskPso = {};
            initCommonPsoDesc(maskPso, true);
            maskPso.InputLayout = {meshInputElems, 4u};
            maskPso.VS = {meshVs.data(), meshVs.size()};
            maskPso.PS = {meshPs.data(), meshPs.size()};
            maskPso.DepthStencilState.DepthEnable = TRUE;
            maskPso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
            maskPso.DepthStencilState.DepthFunc = mainDepthCompare;
            maskPso.RasterizerState.DepthBias = mainDepthBiasSign * (-1);
            maskPso.RasterizerState.DepthBiasClamp = mainDepthBiasFloatSign * (-0.000002f);
            maskPso.RasterizerState.SlopeScaledDepthBias = 0.0f;
            auto& maskRt0 = maskPso.BlendState.RenderTarget[0];
            maskRt0.BlendEnable = FALSE;
            maskRt0.SrcBlend = D3D12_BLEND_ONE;
            maskRt0.DestBlend = D3D12_BLEND_ZERO;
            maskRt0.SrcBlendAlpha = D3D12_BLEND_ONE;
            maskRt0.DestBlendAlpha = D3D12_BLEND_ZERO;
            directPsoBatch.enqueueGraphics(L"direct_alpha_mask", maskPso, &st.directPresentAlphaMaskPso);
        }

        if (!st.directPresentAlphaDepthPrepassPso || needRiggedPbrGeometricAlpha)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC alphaPrePso = {};
            initCommonPsoDesc(alphaPrePso, true);
            alphaPrePso.InputLayout = {meshInputElems, 4u};
            alphaPrePso.VS = {meshVs.data(), meshVs.size()};
            alphaPrePso.PS = {meshPs.data(), meshPs.size()};
            alphaPrePso.DepthStencilState.DepthEnable = TRUE;
            alphaPrePso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
            alphaPrePso.DepthStencilState.DepthFunc = mainDepthCompare;
            alphaPrePso.RasterizerState.DepthBias = mainDepthBiasSign * (-1);
            alphaPrePso.RasterizerState.DepthBiasClamp = mainDepthBiasFloatSign * (-0.000001f);
            alphaPrePso.RasterizerState.SlopeScaledDepthBias = 0.0f;
            auto& rt0 = alphaPrePso.BlendState.RenderTarget[0];
            rt0.BlendEnable = TRUE;
            rt0.SrcBlend = D3D12_BLEND_SRC_ALPHA;
            rt0.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
            rt0.SrcBlendAlpha = D3D12_BLEND_ZERO;
            rt0.DestBlendAlpha = D3D12_BLEND_ONE;
            if (!st.directPresentAlphaDepthPrepassPso)
            {
                directPsoBatch.enqueueGraphics(L"direct_alpha_depth_prepass", alphaPrePso, &st.directPresentAlphaDepthPrepassPso);
            }
            if (needRiggedPbrGeometricAlpha)
            {
                // Ordered rigged PBR still blends and writes depth in one pass.
                // Keep a 1-ULP tolerance without grazing slope pull-through against fitted clothing.
                alphaPrePso.RasterizerState.DepthBias = mainDepthBiasSign * (-1);
                alphaPrePso.RasterizerState.DepthBiasClamp = mainDepthBiasFloatSign * (-0.000001f);
                alphaPrePso.RasterizerState.SlopeScaledDepthBias = 0.0f;
                directPsoBatch.enqueueGraphics(L"direct_rigged_pbr_geom_alpha", alphaPrePso, &st.directPresentRiggedPbrGeometricAlphaPso);
            }
        }

        if (!st.directPresentAlphaPso ||
            !st.directPresentPreWaterAlphaDepthPso ||
            !ng.fallbackAlphaAdditiveSrcAlphaPso ||
            !ng.fallbackAlphaAdditiveOneOnePso ||
            !ng.fallbackAlphaModulatePso ||
            needPbrGeometricAlpha || needPbrAlphaSidedness)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC alphaPso = {};
            initCommonPsoDesc(alphaPso, true);
            alphaPso.InputLayout = {meshInputElems, 4u};
            alphaPso.VS = {meshVs.data(), meshVs.size()};
            alphaPso.PS = {meshPs.data(), meshPs.size()};
            alphaPso.DepthStencilState.DepthEnable = TRUE;
            alphaPso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
            alphaPso.DepthStencilState.DepthFunc = mainDepthCompare;
            alphaPso.RasterizerState.DepthBias = mainDepthBiasSign * (-1);
            alphaPso.RasterizerState.DepthBiasClamp = mainDepthBiasFloatSign * (-0.00002f);
            alphaPso.RasterizerState.SlopeScaledDepthBias = mainDepthBiasFloatSign * (-1.0f / 256.0f);
            auto& rt0 = alphaPso.BlendState.RenderTarget[0];
            rt0.BlendEnable = TRUE;
            rt0.SrcBlend = D3D12_BLEND_SRC_ALPHA;
            rt0.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
            rt0.SrcBlendAlpha = D3D12_BLEND_ZERO;
            rt0.DestBlendAlpha = D3D12_BLEND_ONE;
            if (!st.directPresentAlphaPso)
            {
                directPsoBatch.enqueueGraphics(L"direct_alpha", alphaPso, &st.directPresentAlphaPso);
            }
            if (!st.directPresentPreWaterAlphaDepthPso)
            {
                D3D12_GRAPHICS_PIPELINE_STATE_DESC preWaterDepthPso = alphaPso;
                preWaterDepthPso.DepthStencilState.DepthEnable = TRUE;
                preWaterDepthPso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                preWaterDepthPso.DepthStencilState.DepthFunc = mainDepthCompare;
                preWaterDepthPso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                auto& pwRt0 = preWaterDepthPso.BlendState.RenderTarget[0];
                pwRt0.BlendEnable = FALSE;
                pwRt0.RenderTargetWriteMask = 0u;
                directPsoBatch.enqueueGraphics(L"direct_prewater_alpha_depth", preWaterDepthPso, &st.directPresentPreWaterAlphaDepthPso);
            }
            if (!ng.fallbackAlphaAdditiveSrcAlphaPso)
            {
                D3D12_GRAPHICS_PIPELINE_STATE_DESC addDesc = alphaPso;
                auto& addRt0 = addDesc.BlendState.RenderTarget[0];
                addRt0.SrcBlend = D3D12_BLEND_SRC_ALPHA;
                addRt0.DestBlend = D3D12_BLEND_ONE;
                addRt0.SrcBlendAlpha = D3D12_BLEND_ZERO;
                addRt0.DestBlendAlpha = D3D12_BLEND_ONE;
                directPsoBatch.enqueueGraphics(L"fallback_alpha_add_srcalpha", addDesc, &ng.fallbackAlphaAdditiveSrcAlphaPso);
            }
            if (!ng.fallbackAlphaAdditiveOneOnePso)
            {
                D3D12_GRAPHICS_PIPELINE_STATE_DESC addDesc = alphaPso;
                auto& addRt0 = addDesc.BlendState.RenderTarget[0];
                addRt0.SrcBlend = D3D12_BLEND_ONE;
                addRt0.DestBlend = D3D12_BLEND_ONE;
                addRt0.SrcBlendAlpha = D3D12_BLEND_ZERO;
                addRt0.DestBlendAlpha = D3D12_BLEND_ONE;
                directPsoBatch.enqueueGraphics(L"fallback_alpha_add_oneone", addDesc, &ng.fallbackAlphaAdditiveOneOnePso);
            }
            if (!ng.fallbackAlphaModulatePso)
            {
                D3D12_GRAPHICS_PIPELINE_STATE_DESC modDesc = alphaPso;
                auto& modRt0 = modDesc.BlendState.RenderTarget[0];
                modRt0.SrcBlend = D3D12_BLEND_DEST_COLOR;
                modRt0.DestBlend = D3D12_BLEND_ZERO;
                modRt0.SrcBlendAlpha = D3D12_BLEND_ZERO;
                modRt0.DestBlendAlpha = D3D12_BLEND_ONE;
                directPsoBatch.enqueueGraphics(L"fallback_alpha_modulate", modDesc, &ng.fallbackAlphaModulatePso);
            }
            if (needPbrGeometricAlpha)
            {
                // Ordinary glTF blend already uses geometric clip depth in VSLitMeshMain.
                // Keep a small tolerance for separately triangulated coplanar surfaces.
                alphaPso.RasterizerState.DepthBias = mainDepthBiasSign * (-1);
                alphaPso.RasterizerState.SlopeScaledDepthBias = mainDepthBiasFloatSign * (-1.0f / 256.0f);
                directPsoBatch.enqueueGraphics(L"direct_pbr_geom_alpha", alphaPso, &st.directPresentPbrGeometricAlphaPso);
            }
            if (needPbrAlphaSidedness)
            {
                // Keep the active non-rigged PBR depth settings even if its PSO was already created.
                if (st.directPresentPbrGeometricAlphaPso || needPbrGeometricAlpha)
                {
                    alphaPso.RasterizerState.DepthBias = mainDepthBiasSign * (-1);
                    alphaPso.RasterizerState.SlopeScaledDepthBias = mainDepthBiasFloatSign * (-1.0f / 256.0f);
                }
                alphaPso.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
                directPsoBatch.enqueueGraphics(L"direct_pbr_alpha_back_cull", alphaPso, &st.directPresentPbrAlphaBackCullPso);
            }
        }

        // On its own: with an empty shader cache it is ready one round later than the alpha pipelines, and a piece that
        // is never made sends every frame of the session through all of this function.
        if (!ng.waterExclusionPso)
        {
            static const char kWaterExclPsHlsl[] =
                "float4 PSWaterExclusionMaskMain() : SV_Target { return float4(1.0, 1.0, 1.0, 1.0); }\n";
            std::vector<std::uint8_t> waterExclPs;
            if (!compileSm66OrFallback(
                    "native_cutover_water_exclusion_ps_v1",
                    kWaterExclPsHlsl,
                    "PSWaterExclusionMaskMain",
                    "ps",
                    waterExclPs))
            {
                return false;
            }
            D3D12_GRAPHICS_PIPELINE_STATE_DESC exclDesc = {};
            initCommonPsoDesc(exclDesc, false);
            exclDesc.InputLayout = {meshInputElems, 4u};
            exclDesc.VS = {shadowVs.data(), shadowVs.size()};
            exclDesc.PS = {waterExclPs.data(), waterExclPs.size()};
            exclDesc.NumRenderTargets = 1u;
            exclDesc.RTVFormats[0] = DXGI_FORMAT_R8_UNORM;
            exclDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            exclDesc.DepthStencilState.DepthEnable = TRUE;
            exclDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
            exclDesc.DepthStencilState.DepthFunc = mainDepthCompare;
            exclDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            directPsoBatch.enqueueGraphics(L"direct_water_exclusion", exclDesc, &ng.waterExclusionPso);
            ng.waterExclusionReverseZ = reverseMainDepth;
        }

        if (!st.directPresentRiggedAlphaCorePso || !st.directPresentRiggedAlphaFringePso)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC riggedHairPso = {};
            initCommonPsoDesc(riggedHairPso, true);
            riggedHairPso.InputLayout = {meshInputElems, 4u};
            riggedHairPso.VS = {meshVs.data(), meshVs.size()};
            riggedHairPso.PS = {meshPs.data(), meshPs.size()};
            riggedHairPso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            // R109: Match bindless rigged alpha 1-ULP clamp & zero slope bias so bodies never poke through clothing.
            riggedHairPso.RasterizerState.DepthBias = mainDepthBiasSign * (-1);
            riggedHairPso.RasterizerState.DepthBiasClamp = mainDepthBiasFloatSign * (-0.000001f);
            riggedHairPso.RasterizerState.SlopeScaledDepthBias = 0.0f;
            riggedHairPso.DepthStencilState.DepthEnable = TRUE;
            riggedHairPso.DepthStencilState.DepthFunc = mainDepthCompare;

            if (!st.directPresentRiggedAlphaCorePso)
            {
                // Paket 4: Depth-Only Core pass prevents 0.90 seam & background bleed; Fringe pass shades full alpha range.
                riggedHairPso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
                auto& rt0 = riggedHairPso.BlendState.RenderTarget[0];
                rt0.BlendEnable = FALSE;
                rt0.RenderTargetWriteMask = 0u;
                directPsoBatch.enqueueGraphics(L"direct_rigged_alpha_core", riggedHairPso, &st.directPresentRiggedAlphaCorePso);
            }

            if (!st.directPresentRiggedAlphaFringePso)
            {
                riggedHairPso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
                auto& rt0 = riggedHairPso.BlendState.RenderTarget[0];
                rt0.BlendEnable = TRUE;
                rt0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                rt0.SrcBlend = D3D12_BLEND_SRC_ALPHA;
                rt0.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
                rt0.BlendOp = D3D12_BLEND_OP_ADD;
                rt0.SrcBlendAlpha = D3D12_BLEND_ZERO;
                rt0.DestBlendAlpha = D3D12_BLEND_ONE;
                rt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                directPsoBatch.enqueueGraphics(L"direct_rigged_alpha_fringe", riggedHairPso, &st.directPresentRiggedAlphaFringePso);
            }
            sLastBuiltRiggedHairReverseZ = reverseMainDepth;
        }

        if (!st.directPresentWaterPso)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC waterPso = {};
            initCommonPsoDesc(waterPso, true);
            waterPso.InputLayout = {meshInputElems, 4u};
            waterPso.VS = {meshVs.data(), meshVs.size()};
            waterPso.PS = {waterPs.data(), waterPs.size()};
            waterPso.DepthStencilState.DepthEnable = TRUE;
            waterPso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
            waterPso.DepthStencilState.DepthFunc = mainDepthCompare;
            auto& rt0 = waterPso.BlendState.RenderTarget[0];
            rt0.BlendEnable = TRUE;
            rt0.SrcBlend = D3D12_BLEND_SRC_ALPHA;
            rt0.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
            rt0.SrcBlendAlpha = D3D12_BLEND_ZERO;
            rt0.DestBlendAlpha = D3D12_BLEND_ONE;
            directPsoBatch.enqueueGraphics(L"direct_water", waterPso, &st.directPresentWaterPso);
        }

        // Specialized Zero-Overdraw Lit-Mesh PSOs (0=UberFallback, 1=TerrainPso, 2=LegacyLitPso, 3=GltfPbrPso)
        if (!ng.litOpaqueZeroWritePso[0] ||
            !ng.litOpaqueZeroWritePso[1] ||
            !ng.litOpaqueZeroWritePso[2] ||
            !ng.litOpaqueZeroWritePso[3])
        {
            std::string specDefinePrefix;
            if (hdrWorldColor)
            {
                specDefinePrefix += "#define FIREDODO_HDR_WORLD_RTV 1\n";
            }
            else if (sdrWorldColor)
            {
                specDefinePrefix += "#define FIREDODO_PBR_SDR_COLOR 1\n#define FIREDODO_SDR_WORLD_RTV 1\n";
            }
            if (reverseMainDepth) specDefinePrefix += "#define FIREDODO_NATIVE_MAIN_REVERSE_Z 1\n";
            if (pbrAuthoredMask) specDefinePrefix += "#define FIREDODO_PBR_AUTHORED_MASK 1\n";
            if (pbrRoleUv) specDefinePrefix += "#define FIREDODO_PBR_ROLE_UV 1\n";
            if (pbrCapturedIbl) specDefinePrefix += "#define FIREDODO_PBR_CAPTURED_IBL 1\n";

            for (U32 kind = 0u; kind < 4u; ++kind)
            {
                if (ng.litOpaqueZeroWritePso[kind]) continue;
                const std::string specPsSrc =
                    specDefinePrefix + firedodoBuildSpecializedLitMeshPsHlsl(kind, false, pbrEmissiveRgb);
                std::string csmClassicSpecSource;
                if (csmDiagnostic)
                {
                    const auto route = static_cast<FiredodoNativeCsmProbeRoute>(
                        static_cast<unsigned>(FiredodoNativeCsmProbeRoute::ClassicKind0) + kind);
                    if (!tCsmShaderProbe(route, specPsSrc, csmClassicSpecSource) || csmClassicSpecSource.empty())
                    {
                        return false;
                    }
                }
                const auto& opaqueSpecSource = csmDiagnostic ? csmClassicSpecSource : specPsSrc;
                char keyBuf[96] = {};
                std::snprintf(
                    keyBuf, sizeof(keyBuf),
                    "native_cutover_spec_lit_zw_k%u_%s_r%u_e%u_v21%s",
                    kind,
                    hdrWorldColor ? "hdr" : (sdrWorldColor ? "sdr" : "raw"),
                    reverseMainDepth ? 1u : 0u,
                    pbrEmissiveRgb ? 1u : 0u,
                    csmDiagnostic ? "_csm_probe2" : "");
                std::vector<std::uint8_t> specPsBytes;
                if (!firedodoCompileD3D12HlslBytecode(
                        dev, keyBuf, opaqueSpecSource.c_str(), opaqueSpecSource.size(),
                        "PSLitOpaqueMain", "ps", true, specPsBytes))
                {
                    return false;
                }
                D3D12_GRAPHICS_PIPELINE_STATE_DESC zwPso = {};
                initCommonPsoDesc(zwPso, true);
                zwPso.InputLayout = {meshInputElems, 4u};
                zwPso.VS = {meshVs.data(), meshVs.size()};
                zwPso.PS = {specPsBytes.data(), specPsBytes.size()};
                zwPso.DepthStencilState.DepthEnable = TRUE;
                zwPso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
                zwPso.DepthStencilState.DepthFunc = mainDepthCompare;
                directPsoBatch.enqueueGraphics(L"direct_spec_lit_zw", zwPso, &ng.litOpaqueZeroWritePso[kind]);
            }
            ng.builtZeroWriteRtvFormat = expectedWorldRtvFormat;
            ng.builtZeroWriteReverseZ = reverseMainDepth;
            ng.builtZeroWriteEmissiveRgb = pbrEmissiveRgb;
        }

        if (!directPsoBatch.executeAndJoin())
        {
            return false;
        }

        // 8-DWORD Bindless/Root-Descriptor GPU Skinning Compute Root Signature + PSO
        // Cost: b0 (4 root constants = 4 DWORDs) + t0 (Root SRV = 2 DWORDs) + t1..t3 table (1 DWORD) + u0..u1 table (1 DWORD) = 8 DWORDs
        if (!ng.skinCsRootSig)
        {
            D3D12_DESCRIPTOR_RANGE skinSrvRange = {};
            skinSrvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            skinSrvRange.NumDescriptors = 3u; // t1=gBindVerts, t2=gCurrBonePalette, t3=gPrevBonePalette
            skinSrvRange.BaseShaderRegister = 1u;
            skinSrvRange.RegisterSpace = 0u;
            skinSrvRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

            D3D12_DESCRIPTOR_RANGE skinUavRange = {};
            skinUavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            skinUavRange.NumDescriptors = 2u; // u0=gOutSkinnedVerts36B, u1=gOutPrevSkinnedPos
            skinUavRange.BaseShaderRegister = 0u;
            skinUavRange.RegisterSpace = 0u;
            skinUavRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

            D3D12_ROOT_PARAMETER skinParams[4] = {};
            skinParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            skinParams[0].Constants.ShaderRegister = 0u;
            skinParams[0].Constants.Num32BitValues = 4u;
            skinParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            skinParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
            skinParams[1].Descriptor.ShaderRegister = 0u; // t0=gSkinJobs
            skinParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            skinParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            skinParams[2].DescriptorTable.NumDescriptorRanges = 1u;
            skinParams[2].DescriptorTable.pDescriptorRanges = &skinSrvRange;
            skinParams[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            skinParams[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            skinParams[3].DescriptorTable.NumDescriptorRanges = 1u;
            skinParams[3].DescriptorTable.pDescriptorRanges = &skinUavRange;
            skinParams[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC skinRsDesc = {};
            skinRsDesc.NumParameters = 4u;
            skinRsDesc.pParameters = skinParams;
            skinRsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

            if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    dev, skinRsDesc, L"Firedodo_GpuSkinCsRootSig", ng.skinCsRootSig))
            {
                return false;
            }
        }

        FiredodoParallelPsoBatch computeAndPrepassBatch(dev);
        if (!ng.skinCsPso)
        {
            const char* skinHlsl = firedodoGetGpuSkinningComputeHlsl();
            std::vector<std::uint8_t> skinCsBytes;
            if (!compileSm66OrFallback(
                    "native_cutover_gpu_skin_cs_v2", skinHlsl, "CSSkinRiggedVerticesMain", "cs", skinCsBytes))
            {
                return false;
            }
            D3D12_COMPUTE_PIPELINE_STATE_DESC csDesc = {};
            csDesc.pRootSignature = ng.skinCsRootSig;
            csDesc.CS = {skinCsBytes.data(), skinCsBytes.size()};
            computeAndPrepassBatch.enqueueCompute(L"direct_gpu_skin_cs_v2", csDesc, &ng.skinCsPso);
        }

        // Post-skin smooth MikkTSpace vertex tangent compute pipeline (Root SRVs/UAVs, zero heap descriptors)
        if (!ng.skinnedTangentCsRootSig)
        {
            D3D12_ROOT_PARAMETER tanParams[6] = {};
            tanParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            tanParams[0].Constants.ShaderRegister = 0u; // b0=SkinnedTangentCB
            tanParams[0].Constants.Num32BitValues = 4u;
            tanParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            tanParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
            tanParams[1].Descriptor.ShaderRegister = 0u; // t0=gTangentJobs
            tanParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            tanParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
            tanParams[2].Descriptor.ShaderRegister = 1u; // t1=gSkinnedVerts36B
            tanParams[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            tanParams[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
            tanParams[3].Descriptor.ShaderRegister = 2u; // t2=gRiggedIndices
            tanParams[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            tanParams[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
            tanParams[4].Descriptor.ShaderRegister = 0u; // u0=gTangentAccum
            tanParams[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            tanParams[5].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
            tanParams[5].Descriptor.ShaderRegister = 1u; // u1=gOutPrevPosAndTangent
            tanParams[5].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC tanRsDesc = {};
            tanRsDesc.NumParameters = 6u;
            tanRsDesc.pParameters = tanParams;
            tanRsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

            if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    dev, tanRsDesc, L"Firedodo_SkinnedTangentCsRootSig", ng.skinnedTangentCsRootSig))
            {
                return false;
            }
        }
        if (!ng.skinnedTangentClearCsPso || !ng.skinnedTangentAccumCsPso || !ng.skinnedTangentFinalizeCsPso)
        {
            const char* tanHlsl = firedodoGetSkinnedTangentComputeHlsl();
            auto buildTanCs = [&](const char* cacheKey, const char* entry, const wchar_t* label, ID3D12PipelineState** outPso) -> bool {
                if (*outPso) return true;
                std::vector<std::uint8_t> csBytes;
                if (!compileSm66OrFallback(cacheKey, tanHlsl, entry, "cs", csBytes))
                {
                    return false;
                }
                D3D12_COMPUTE_PIPELINE_STATE_DESC csDesc = {};
                csDesc.pRootSignature = ng.skinnedTangentCsRootSig;
                csDesc.CS = {csBytes.data(), csBytes.size()};
                computeAndPrepassBatch.enqueueCompute(label, csDesc, outPso);
                return true;
            };
            if (!buildTanCs("native_cutover_skinned_tan_clear_cs_v1", "CSSkinnedTangentClearMain", L"direct_skinned_tan_clear_cs_v1", &ng.skinnedTangentClearCsPso) ||
                !buildTanCs("native_cutover_skinned_tan_accum_cs_v1", "CSSkinnedTangentAccumMain", L"direct_skinned_tan_accum_cs_v1", &ng.skinnedTangentAccumCsPso) ||
                !buildTanCs("native_cutover_skinned_tan_final_cs_v1", "CSSkinnedTangentFinalizeMain", L"direct_skinned_tan_final_cs_v1", &ng.skinnedTangentFinalizeCsPso))
            {
                return false;
            }
        }

        // Depth + Thin G-Buffer (R10G10B10A2_UNORM) + Motion Vectors (R16G16_FLOAT) Prepass RootSig + PSOs
        if (!ng.prepassRootSig)
        {
            D3D12_DESCRIPTOR_RANGE preAlbedoRange = {};
            preAlbedoRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            preAlbedoRange.NumDescriptors = 1u;
            preAlbedoRange.BaseShaderRegister = 0u;
            preAlbedoRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

            D3D12_ROOT_PARAMETER preParams[5] = {};
            preParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            preParams[0].Descriptor.ShaderRegister = 0u; // b0=PrepassTransformCB
            preParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            preParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            preParams[1].Constants.ShaderRegister = 1u; // b1=PrepassUvCB
            preParams[1].Constants.Num32BitValues = 4u;
            preParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

            preParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            preParams[2].Constants.ShaderRegister = 2u; // b2=PrepassSkinViewportCB
            preParams[2].Constants.Num32BitValues = 4u;
            preParams[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            preParams[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            preParams[3].DescriptorTable.NumDescriptorRanges = 1u;
            preParams[3].DescriptorTable.pDescriptorRanges = &preAlbedoRange;
            preParams[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            preParams[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
            preParams[4].Descriptor.ShaderRegister = 1u; // t1=gPrevSkinnedPos
            preParams[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

            D3D12_STATIC_SAMPLER_DESC preSampler = {};
            preSampler.Filter = D3D12_FILTER_ANISOTROPIC;
            preSampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
            preSampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
            preSampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
            preSampler.MaxAnisotropy = 16u;
            preSampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
            preSampler.MaxLOD = D3D12_FLOAT32_MAX;
            preSampler.ShaderRegister = 0u;
            preSampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            D3D12_ROOT_SIGNATURE_DESC preRsDesc = {};
            preRsDesc.NumParameters = 5u;
            preRsDesc.pParameters = preParams;
            preRsDesc.NumStaticSamplers = 1u;
            preRsDesc.pStaticSamplers = &preSampler;
            preRsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

            if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    dev, preRsDesc, L"Firedodo_PrepassRootSig", ng.prepassRootSig))
            {
                return false;
            }
        }

        if (!ng.prepassOpaquePso || !ng.prepassMaskPso)
        {
            const char* preHlsl = firedodoGetDepthThinGBufferVelocityPrepassHlsl();
            std::vector<std::uint8_t> preVs, preOpaquePs, preMaskPs;
            if (!compileSm66OrFallback(
                    "native_cutover_prepass_vs_v1", preHlsl, "VSDepthVelocityMain", "vs", preVs) ||
                !compileSm66OrFallback(
                    "native_cutover_prepass_opaque_ps_v8", preHlsl, "PSDepthThinGBufferVelocityOpaqueMain", "ps", preOpaquePs) ||
                !compileSm66OrFallback(
                    "native_cutover_prepass_mask_ps_v7", preHlsl, "PSDepthThinGBufferVelocityMaskMain", "ps", preMaskPs))
            {
                return false;
            }

            D3D12_GRAPHICS_PIPELINE_STATE_DESC preDesc = {};
            initCommonPsoDesc(preDesc);
            preDesc.pRootSignature = ng.prepassRootSig;
            preDesc.InputLayout = {meshInputElems, 4u};
            preDesc.VS = {preVs.data(), preVs.size()};
            preDesc.PS = {preOpaquePs.data(), preOpaquePs.size()};
            preDesc.NumRenderTargets = 3u;
            preDesc.RTVFormats[0] = DXGI_FORMAT_R16G16_FLOAT;
            preDesc.RTVFormats[1] = DXGI_FORMAT_R10G10B10A2_UNORM;
            preDesc.RTVFormats[2] = DXGI_FORMAT_R8G8B8A8_UNORM;
            preDesc.BlendState.RenderTarget[1] = preDesc.BlendState.RenderTarget[0];
            preDesc.BlendState.RenderTarget[2] = preDesc.BlendState.RenderTarget[0];
            preDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            preDesc.DepthStencilState.DepthEnable = TRUE;
            preDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
            preDesc.DepthStencilState.DepthFunc = mainDepthCompare;
            if (!ng.prepassOpaquePso)
            {
                computeAndPrepassBatch.enqueueGraphics(L"direct_prepass_opaque_v2", preDesc, &ng.prepassOpaquePso);
            }

            preDesc.PS = {preMaskPs.data(), preMaskPs.size()};
            preDesc.RasterizerState.DepthBias = mainDepthBiasSign * (-1);
            preDesc.RasterizerState.DepthBiasClamp = mainDepthBiasFloatSign * (-0.000002f);
            preDesc.RasterizerState.SlopeScaledDepthBias = 0.0f;
            if (!ng.prepassMaskPso)
            {
                computeAndPrepassBatch.enqueueGraphics(L"direct_prepass_mask_v2", preDesc, &ng.prepassMaskPso);
            }
            ng.builtPrepassReverseZ = reverseMainDepth;
        }

        // Hi-Z Pyramid + Compute Predication Culling RootSig + PSOs
        if (!ng.hiZCsRootSig)
        {
            D3D12_DESCRIPTOR_RANGE hizSrv0 = {};
            hizSrv0.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            hizSrv0.NumDescriptors = 1u;
            hizSrv0.BaseShaderRegister = 0u;
            hizSrv0.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

            D3D12_DESCRIPTOR_RANGE hizSrv1 = hizSrv0;
            hizSrv1.BaseShaderRegister = 1u;

            D3D12_DESCRIPTOR_RANGE hizUav0 = {};
            hizUav0.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            hizUav0.NumDescriptors = 1u;
            hizUav0.BaseShaderRegister = 0u;
            hizUav0.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

            D3D12_ROOT_PARAMETER hizParams[4] = {};
            hizParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            hizParams[0].Constants.ShaderRegister = 0u;
            hizParams[0].Constants.Num32BitValues = 24u; // Covers HiZCB (8) and HiZCullCB (24)
            hizParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            hizParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            hizParams[1].DescriptorTable.NumDescriptorRanges = 1u;
            hizParams[1].DescriptorTable.pDescriptorRanges = &hizSrv0;
            hizParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            hizParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            hizParams[2].DescriptorTable.NumDescriptorRanges = 1u;
            hizParams[2].DescriptorTable.pDescriptorRanges = &hizSrv1;
            hizParams[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            hizParams[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            hizParams[3].DescriptorTable.NumDescriptorRanges = 1u;
            hizParams[3].DescriptorTable.pDescriptorRanges = &hizUav0;
            hizParams[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC hizRsDesc = {};
            hizRsDesc.NumParameters = 4u;
            hizRsDesc.pParameters = hizParams;
            hizRsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

            if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    dev, hizRsDesc, L"Firedodo_HiZCsRootSig", ng.hiZCsRootSig))
            {
                return false;
            }
        }

        if (!ng.hiZMip0CsPso || !ng.hiZDownCsPso || !ng.hiZCullCsPso)
        {
            const char* hizHlsl = firedodoGetHiZPyramidAndPredicationComputeHlsl();
            std::vector<std::uint8_t> mip0Bytes, downBytes, cullBytes;
            if (!compileSm66OrFallback(
                    "native_cutover_hiz_mip0_cs_v1", hizHlsl, "CSBuildHiZMip0Main", "cs", mip0Bytes) ||
                !compileSm66OrFallback(
                    "native_cutover_hiz_down_cs_v1", hizHlsl, "CSDownsampleHiZMipMain", "cs", downBytes) ||
                !compileSm66OrFallback(
                    "native_cutover_hiz_cull_cs_v1", hizHlsl, "CSCullHiZPredicationMain", "cs", cullBytes))
            {
                return false;
            }
            auto enqueueHizCsPso = [&](const wchar_t* psoName, const std::vector<std::uint8_t>& csBytes, ID3D12PipelineState*& outPso) {
                if (outPso) return;
                D3D12_COMPUTE_PIPELINE_STATE_DESC d = {};
                d.pRootSignature = ng.hiZCsRootSig;
                d.CS = {csBytes.data(), csBytes.size()};
                computeAndPrepassBatch.enqueueCompute(psoName, d, &outPso);
            };
            enqueueHizCsPso(L"direct_hiz_mip0_cs", mip0Bytes, ng.hiZMip0CsPso);
            enqueueHizCsPso(L"direct_hiz_down_cs", downBytes, ng.hiZDownCsPso);
            enqueueHizCsPso(L"direct_hiz_cull_cs", cullBytes, ng.hiZCullCsPso);
        }
        if (!computeAndPrepassBatch.executeAndJoin())
        {
            return false;
        }

        if (!ng.prepassRtvHeap)
        {
            D3D12_DESCRIPTOR_HEAP_DESC rtvDesc = {};
            rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            rtvDesc.NumDescriptors = 3u;
            rtvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            if (FAILED(dev->CreateDescriptorHeap(
                    &rtvDesc, __uuidof(ID3D12DescriptorHeap),
                    reinterpret_cast<void**>(&ng.prepassRtvHeap))) || !ng.prepassRtvHeap)
            {
                return false;
            }
            (void)ng.prepassRtvHeap->SetName(L"Firedodo_PrepassRtvHeap");
            ng.prepassRtvStride =
                dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        }

        return ensureDirectNativeBindlessAndIndirectPipelinesLocked(
            st, expectedWorldRtvFormat, sdrWorldColor, hdrWorldColor);
    }

    bool ensureDirectNativePipelinesLocked(
        FiredodoD3D12NativeCutoverState& st,
        DXGI_FORMAT rtvFormat, bool sdrWorldColor, bool hdrWorldColor,
        bool startScreen) noexcept
    {
        const bool behindThePicture = startScreen && firedodoPipelinesBuiltBehindThePicture();
        const auto ask = [&]() noexcept {
            return ensureDirectNativePipelineStatesLocked(st, rtvFormat, sdrWorldColor, hdrWorldColor);
        };
        // The shader probe of the tests answers on this thread only.
        if (tCsmShaderProbe || !firedodoParallelPsoCompileEnabled()) return ask();
        static FiredodoPipelineBuild* const sBuild = new FiredodoPipelineBuild();
        bool answer = false;
        if (sBuild->step(ask, !behindThePicture, answer)) return answer;
        return st.directPresentUiBatchPso != nullptr;
    }
} // namespace firedodo_d3d12_cutover
