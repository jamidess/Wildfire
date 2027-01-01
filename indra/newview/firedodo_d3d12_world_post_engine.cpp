// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_world_post_engine.cpp
 * @brief NativeD3D12WorldPostEngine implementation extracted from firedodo_d3d12_cutover_core.cpp (M2e).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_world_post_engine_internal.h"
#include "firedodo_d3d12_pso_library_internal.h"
#include "firedodo_color_lut.h"
#include "llerror.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

extern bool firedodoCompileD3D12HlslBytecode(
    ID3D12Device* device,
    const char* virtualName,
    const char* hlslSource,
    std::size_t hlslLength,
    const char* entryPoint,
    const char* targetStage,
    bool preferSm66Dxil,
    std::vector<std::uint8_t>& outBytecode) noexcept;
extern const char* firedodoGetComputeAutoExposureHlsl() noexcept;

namespace firedodo_d3d12_cutover
{
    namespace
    {
    class NativeD3D12WorldPostEngineImpl
    {
    public:
        static constexpr U32 kTileLumSrvSlot = 0u;
        static constexpr U32 kTileLumUavSlot = 1u;
        static constexpr U32 kExpSrvSlot0 = 2u;
        static constexpr U32 kExpSrvSlot1 = 3u;
        static constexpr U32 kExpUavSlot0 = 4u;
        static constexpr U32 kExpUavSlot1 = 5u;
        static constexpr U32 kSceneSrvBase = 6u;       // 6, 7, 8 (per frame slot)
        static constexpr U32 kCompHudlessSrvBase = 9u; // 9, 10, 11 (per frame slot)
        static constexpr U32 kCompUiLayerSrvBase = 12u;// 12, 13, 14 (per frame slot)
        static constexpr U32 kBlackFallbackSrvSlot = 15u;
        static constexpr U32 kBloomMipCount = 5u;      // 1/2 .. 1/32 HDR Dual-Kawase / Jimenez mips
        static constexpr U32 kBloomMipSrvBase = 16u;   // 16..20
        static constexpr U32 kDofHdrSrvSlot = 21u;
        static constexpr U32 kAaTempSrvSlot = 22u;
        static constexpr U32 kDofDepthSrvBase = 23u;   // 23, 24, 25 (per frame slot)
        static constexpr U32 kGlowMaskSrvBase = 26u;   // 26, 27, 28 (per frame slot: render-res worldHdr .a glow mask)
        static constexpr U32 kSurroundingsSrvBase = 29u; // 29 = as collected, 30 = spread out (what the tone pass reads)
        static constexpr U32 kSurroundingsUavBase = 31u; // 31, 32
        static constexpr U32 kSurfacesSrvSlot = 33u;     // the base color and the marks of the surfaces, from the prepass
        static constexpr U32 kColorLutSrvSlot = 34u;     // optional 3D color grading LUT (.cube, R16G16B16A16_FLOAT)
        static constexpr U32 kBloomHistUavSlot = 35u;    // half-res temporal bloom mip 0 history UAV
        static constexpr U32 kTotalDescCount = kBloomHistUavSlot + 1u;
        static_assert(kTotalDescCount <= kUnifiedPostEngineCount, "WorldPost descriptors must fit in kUnifiedPostEngineCount");
        static constexpr U32 kDofRtvSlot = kBloomMipCount + 0u;    // 5
        static constexpr U32 kAaTempRtvSlot = kBloomMipCount + 1u; // 6
        static constexpr U32 kTotalPostRtvCount = kBloomMipCount + 2u;
        static constexpr U32 kDefaultMaxTiles = 131072u; // Covers up to 8192x4096 (8K UHD) without reallocation
        // Local exposure: how far each place wants to come up or go down, kept apart by how light the pixels are.
        static constexpr U32 kSurroundingsWidth = 64u;
        static constexpr U32 kSurroundingsHeight = 36u;
        static constexpr U32 kSurroundingsLayers = 33u; // 32 steps of half a stop, and one for all of them
        static constexpr float kLightPlacesBegin = 0.0f; // stops: the white of an ordinary screen

        struct WaveCPostConstants
        {
            U32 srcWidth = 1u;
            U32 srcHeight = 1u;
            U32 depthWidth = 1u;
            U32 depthHeight = 1u;
            float focusDistance = 10.0f;
            float focalLengthMm = 50.0f;
            float fNumber = 9.0f;
            float maxCoCPixels = 12.0f;
            float fovYRadians = 1.04719755f;
            float nearZ = 0.1f;
            float farZ = 512.0f;
            U32 reverseZ = 0u;
            U32 fsaaMode = 1u;
            U32 hdr10Mode = 0u;
            float hdrPaperWhiteNits = 203.0f;
            float casSharpness = 0.0f;
            float pad1[8] = {};
        };
        static_assert(sizeof(WaveCPostConstants) == 96u, "WaveCPostConstants must be 24 DWORDs");

        struct PostConstants
        {
            U32 sourceWidth = 1u;
            U32 sourceHeight = 1u;
            U32 transfer = 0u;
            U32 flags = 0u; // bit0=hasExposure, bit1=useLastExposure, bit2=cinematicAdaptation
            float legacyGamma = 1.0f;
            float manualExposure = 1.0f;
            float tonemapMix = 1.0f;
            float coefficient = 0.5f;
            float exposureMin = 1.0f;
            float exposureMax = 1.0f;
            float diffuseScale = 0.5f;
            float speedError = 0.05f;
            float speedTarget = 2.0f;
            float dtSeconds = 1.0f / 60.0f;
            U32 tileCount = 0u;
            U32 groupsX = 0u;
            U32 hdr10Mode = 0u;
            float hdrPaperWhiteNits = 203.0f;
            float hdrPeakNits = 1000.0f;
            float hdrMaxFullFrameNits = 800.0f;
            float bloomIntensity = 0.0f;
            float bloomThreshold = 0.85f;
            float bloomKnee = 0.65f;
            U32 bloomActive = 0u;
        };
        static_assert(sizeof(PostConstants) == 96u, "PostConstants must be 24 DWORDs");

        struct ColorGradeConstants
        {
            float temperature = 0.0f;
            float tint = 0.0f;
            float contrast = 1.0f;
            float saturation = 1.0f;
            float vibrance = 0.0f;
            float lutStrength = 0.0f;
            float lutSize = 0.0f;
            U32   gradeFlags = 0u; // bit0=linearGradeActive, bit1=lut3dActive
            float lutDomainMin[3] = {0.0f, 0.0f, 0.0f};
            float pad0 = 0.0f;
            float lutDomainInvSpan[3] = {1.0f, 1.0f, 1.0f};
            float pad1 = 0.0f;
        };
        static_assert(sizeof(ColorGradeConstants) == 64u, "ColorGradeConstants must be 16 DWORDs");

        void resetHistory() noexcept
        {
            mHasHistory = false;
            mHasBloomHist = false;
            mPendingHasBloomHist = false;
            mLastEpoch = 0u;
            mWriteParity = 0u;
            mPendingCommit = false;
        }

        void commitSubmittedState() noexcept
        {
            if (!mPendingCommit)
            {
                return;
            }
            mTileLumInUavState = mPendingTileLumInUavState;
            mWriteParity = mPendingWriteParity;
            mHasHistory = mPendingHasHistory;
            mLastEpoch = mPendingLastEpoch;
            mHasSurroundings = mPendingHasSurroundings;
            mHasBloomHist = mPendingHasBloomHist;
            mPendingCommit = false;
        }

        void rollbackUnsubmittedState() noexcept
        {
            mPendingCommit = false;
        }

        void invalidateSceneSrvs() noexcept
        {
            mBoundSceneTex = {nullptr, nullptr, nullptr};
            mBoundDepthTex = {nullptr, nullptr, nullptr};
            mBoundGlowMaskTex = {nullptr, nullptr, nullptr};
            mBoundCompHudlessTex = {nullptr, nullptr, nullptr};
            mBoundCompHudlessFmt = {DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN};
            mBoundCompUiTex = {nullptr, nullptr, nullptr};
            mSlotSyncedVersion.fill(0u);
        }

        ID3D12Resource* currentExposureTexture() const noexcept
        {
            if (!mHasHistory)
            {
                return nullptr;
            }
            return mExposureHistoryTex[(mWriteParity ^ 1u) & 1u];
        }

        void release() noexcept
        {
            resetHistory();
            if (mReduceLogLumCsPso) { mReduceLogLumCsPso->Release(); mReduceLogLumCsPso = nullptr; }
            if (mAdaptExposureCsPso) { mAdaptExposureCsPso->Release(); mAdaptExposureCsPso = nullptr; }
            if (mBloomPrefilterPso) { mBloomPrefilterPso->Release(); mBloomPrefilterPso = nullptr; }
            if (mBloomDownsamplePso) { mBloomDownsamplePso->Release(); mBloomDownsamplePso = nullptr; }
            if (mBloomUpsamplePso) { mBloomUpsamplePso->Release(); mBloomUpsamplePso = nullptr; }
            if (mBloomTemporalCsPso) { mBloomTemporalCsPso->Release(); mBloomTemporalCsPso = nullptr; }
            if (mDofBokehPso) { mDofBokehPso->Release(); mDofBokehPso = nullptr; }
            if (mWorldTonemapPso) { mWorldTonemapPso->Release(); mWorldTonemapPso = nullptr; }
            if (mTonemapPsoHdr10) { mTonemapPsoHdr10->Release(); mTonemapPsoHdr10 = nullptr; }
            if (mTonemapGradePsoSdr) { mTonemapGradePsoSdr->Release(); mTonemapGradePsoSdr = nullptr; }
            if (mTonemapGradePsoHdr10) { mTonemapGradePsoHdr10->Release(); mTonemapGradePsoHdr10 = nullptr; }
            if (mSurroundingsCollectPso) { mSurroundingsCollectPso->Release(); mSurroundingsCollectPso = nullptr; }
            if (mSurroundingsSpreadPso) { mSurroundingsSpreadPso->Release(); mSurroundingsSpreadPso = nullptr; }
            if (mWorldFxaaPso) { mWorldFxaaPso->Release(); mWorldFxaaPso = nullptr; }
            if (mFxaaPsoHdr10) { mFxaaPsoHdr10->Release(); mFxaaPsoHdr10 = nullptr; }
            if (mDisplayCompositePsoSdr) { mDisplayCompositePsoSdr->Release(); mDisplayCompositePsoSdr = nullptr; }
            if (mDisplayCompositePsoHdr10) { mDisplayCompositePsoHdr10->Release(); mDisplayCompositePsoHdr10 = nullptr; }
            if (mComputeRootSig) { mComputeRootSig->Release(); mComputeRootSig = nullptr; }
            if (mTonemapGradeRootSig) { mTonemapGradeRootSig->Release(); mTonemapGradeRootSig = nullptr; }
            if (mRootSig) { mRootSig->Release(); mRootSig = nullptr; }
            if (mColorLutTex) { mColorLutTex->Release(); mColorLutTex = nullptr; }
            if (mBloomHistTex) { mBloomHistTex->Release(); mBloomHistTex = nullptr; }
            mBloomHistW = 0u;
            mBloomHistH = 0u;
            mHasBloomHist = false;
            mPendingHasBloomHist = false;
            mColorLutSize = 0u;
            mUploadedLutRevision = 0u;
            mSyncedSrvHeap = nullptr;
            mSlotSyncedVersion.fill(0u);
            mPersistentTargetsVersion = 1u;
            if (mBloomRtvHeap) { mBloomRtvHeap->Release(); mBloomRtvHeap = nullptr; }
            if (mTileLumBuffer) { mTileLumBuffer->Release(); mTileLumBuffer = nullptr; }
            mTileLumCapTiles = 0u;
            mTileLumInUavState = false;
            mPendingTileLumInUavState = false;
            for (auto*& tex : mExposureHistoryTex)
            {
                if (tex) { tex->Release(); tex = nullptr; }
            }
            for (auto*& tex : mSurroundingsTex)
            {
                if (tex) { tex->Release(); tex = nullptr; }
            }
            mHasSurroundings = false;
            mPendingHasSurroundings = false;
            {
                auto& st = nativeCutoverState();
                auto& ng = nextGenState();
                RgDeferReleaseCtx deferCtx{&st, st.directPresentFenceValue + 1u};
                firedodo_d3d12_render_graph::RgDeferReleaseFn deferFn =
                    (st.directPresentDevice != nullptr && st.directPresentFence != nullptr)
                        ? rgDeferReleaseToQueue
                        : nullptr;
                for (U32 m = 0u; m < kBloomMipCount; ++m)
                {
                    const auto bloomSlot = static_cast<firedodo_d3d12_render_graph::RgTransientSlot>(
                        static_cast<U32>(firedodo_d3d12_render_graph::RgTransientSlot::PostBloomMip0) + m);
                    ng.directTransientPool.retireSlot(bloomSlot, deferFn, &deferCtx);
                    mBloomMipTex[m] = nullptr;
                    mBloomMipGen[m] = 0u;
                }
                ng.directTransientPool.retireSlot(
                    firedodo_d3d12_render_graph::RgTransientSlot::PostDofHdr, deferFn, &deferCtx);
                mDofHdrTex = nullptr;
                mDofHdrGen = 0u;
                mDofWidth = 0u;
                mDofHeight = 0u;
                ng.directTransientPool.retireSlot(
                    firedodo_d3d12_render_graph::RgTransientSlot::PostAaTemp, deferFn, &deferCtx);
                mAaTempTex = nullptr;
                mAaTempGen = 0u;
            }
            mAaTempWidth = 0u;
            mAaTempHeight = 0u;
            mAaTempFormat = DXGI_FORMAT_UNKNOWN;
            mBloomMipWidths.fill(0u);
            mBloomMipHeights.fill(0u);
            mBloomBaseW = 0u;
            mBloomBaseH = 0u;
            mBoundSceneTex = {nullptr, nullptr, nullptr};
            mBoundDepthTex = {nullptr, nullptr, nullptr};
            mBoundGlowMaskTex = {nullptr, nullptr, nullptr};
            mBoundCompHudlessTex = {nullptr, nullptr, nullptr};
            mBoundCompHudlessFmt = {DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN};
            mBoundCompUiTex = {nullptr, nullptr, nullptr};
            mTonemapFormat = DXGI_FORMAT_UNKNOWN;
            mFxaaFormat = DXGI_FORMAT_UNKNOWN;
            mCompositeSdrFormat = DXGI_FORMAT_UNKNOWN;
            mDevice = nullptr;
        }

        bool ensureInitialized(ID3D12Device* dev, DXGI_FORMAT targetFormat) noexcept
        {
            if (!dev || targetFormat == DXGI_FORMAT_UNKNOWN) return false;
            if (mDevice && mDevice != dev)
            {
                release();
            }
            const bool wantHdr10Format = (targetFormat == DXGI_FORMAT_R10G10B10A2_UNORM);
            auto retireOrReleasePso = [&](ID3D12PipelineState*& pso) noexcept {
                if (!pso) return;
                auto& st = nativeCutoverState();
                if (st.directPresentDevice == dev && st.directPresentFence != nullptr)
                {
                    try
                    {
                        st.deferredReleaseQueue.push_back(
                            {pso, st.directPresentFenceValue + 1u, 0u});
                        pso = nullptr;
                        return;
                    }
                    catch (...)
                    {
                    }
                }
                pso->Release();
                pso = nullptr;
            };
            if (!wantHdr10Format && mWorldTonemapPso && mTonemapFormat != targetFormat)
            {
                retireOrReleasePso(mWorldTonemapPso);
            }
            if (!wantHdr10Format && mTonemapGradePsoSdr && mTonemapFormat != targetFormat)
            {
                retireOrReleasePso(mTonemapGradePsoSdr);
            }
            if (!wantHdr10Format && mWorldFxaaPso && mFxaaFormat != targetFormat)
            {
                retireOrReleasePso(mWorldFxaaPso);
            }
            if (!wantHdr10Format && mDisplayCompositePsoSdr && mCompositeSdrFormat != targetFormat)
            {
                retireOrReleasePso(mDisplayCompositePsoSdr);
            }
            const bool haveTonemapForFmt = wantHdr10Format
                ? (mTonemapPsoHdr10 != nullptr && mTonemapGradePsoHdr10 != nullptr)
                : (mWorldTonemapPso != nullptr && mTonemapGradePsoSdr != nullptr);
            const bool haveFxaaForFmt = wantHdr10Format ? (mFxaaPsoHdr10 != nullptr) : (mWorldFxaaPso != nullptr);
            const bool haveCompForFmt = wantHdr10Format ? (mDisplayCompositePsoHdr10 != nullptr) : (mDisplayCompositePsoSdr != nullptr);
            const bool haveBloomPsos = (mBloomPrefilterPso != nullptr &&
                                        mBloomDownsamplePso != nullptr &&
                                        mBloomUpsamplePso != nullptr &&
                                        mBloomTemporalCsPso != nullptr);
            const bool haveWaveCPsos = (mDofBokehPso != nullptr && haveFxaaForFmt);
            if (mDevice == dev && mRootSig && mTonemapGradeRootSig && mComputeRootSig &&
                mReduceLogLumCsPso && mAdaptExposureCsPso &&
                haveBloomPsos && haveWaveCPsos && haveTonemapForFmt && haveCompForFmt &&
                mTileLumBuffer && mExposureHistoryTex[0] && mExposureHistoryTex[1] &&
                mSurroundingsCollectPso && mSurroundingsSpreadPso && mSurroundingsTex[0] && mSurroundingsTex[1] &&
                mBloomRtvHeap)
            {
                return true;
            }
            mDevice = dev;

            const std::string psoCachePath = ensureDiskPsoCacheLoadedOnce();
            const std::size_t psoCacheEntriesBefore = FiredodoD3D12DiskPsoCache::instance().entryCount();
            struct PostDiskPsoCacheFlushOnExit
            {
                const std::string& path;
                std::size_t before;
                ~PostDiskPsoCacheFlushOnExit() noexcept
                {
                    saveDiskPsoCacheIfGrown(path, before);
                }
            } postDiskCacheFlushGuard{psoCachePath, psoCacheEntriesBefore};

            if (!mRootSig)
            {
                D3D12_DESCRIPTOR_RANGE srvRange0 = {};
                srvRange0.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
                srvRange0.NumDescriptors = 1u;
                srvRange0.BaseShaderRegister = 0u;
                srvRange0.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

                D3D12_DESCRIPTOR_RANGE srvRange1 = srvRange0;
                srvRange1.BaseShaderRegister = 1u;

                D3D12_DESCRIPTOR_RANGE srvRange2 = srvRange0;
                srvRange2.BaseShaderRegister = 2u;

                D3D12_DESCRIPTOR_RANGE srvRange3 = srvRange0;
                srvRange3.BaseShaderRegister = 3u;

                D3D12_ROOT_PARAMETER params[5] = {};
                params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
                params[0].Constants.ShaderRegister = 0u;
                params[0].Constants.Num32BitValues = 24u;
                params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                params[1].DescriptorTable.NumDescriptorRanges = 1u;
                params[1].DescriptorTable.pDescriptorRanges = &srvRange0;
                params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                params[2].DescriptorTable.NumDescriptorRanges = 1u;
                params[2].DescriptorTable.pDescriptorRanges = &srvRange1;
                params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                params[3].DescriptorTable.NumDescriptorRanges = 1u;
                params[3].DescriptorTable.pDescriptorRanges = &srvRange2;
                params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                params[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; // read by the tone pass alone
                params[4].DescriptorTable.NumDescriptorRanges = 1u;
                params[4].DescriptorTable.pDescriptorRanges = &srvRange3;
                params[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                D3D12_STATIC_SAMPLER_DESC sampler = {};
                sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
                sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                sampler.MaxAnisotropy = 1u;
                sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
                sampler.MaxLOD = D3D12_FLOAT32_MAX;
                sampler.ShaderRegister = 0u;
                sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
                rsDesc.NumParameters = 5u;
                rsDesc.pParameters = params;
                rsDesc.NumStaticSamplers = 1u;
                rsDesc.pStaticSamplers = &sampler;
                rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

                if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                        dev, rsDesc, L"Firedodo_WorldPostGraphicsRootSig", mRootSig))
                {
                    return false;
                }
            }

            if (!mTonemapGradeRootSig)
            {
                D3D12_DESCRIPTOR_RANGE srvRange0 = {};
                srvRange0.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
                srvRange0.NumDescriptors = 1u;
                srvRange0.BaseShaderRegister = 0u;
                srvRange0.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

                D3D12_DESCRIPTOR_RANGE srvRange1 = srvRange0;
                srvRange1.BaseShaderRegister = 1u;

                D3D12_DESCRIPTOR_RANGE srvRange2 = srvRange0;
                srvRange2.BaseShaderRegister = 2u;

                D3D12_DESCRIPTOR_RANGE srvRange3 = srvRange0;
                srvRange3.BaseShaderRegister = 3u;

                D3D12_DESCRIPTOR_RANGE srvRange4 = srvRange0;
                srvRange4.BaseShaderRegister = 4u;

                D3D12_ROOT_PARAMETER gParams[7] = {};
                gParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
                gParams[0].Constants.ShaderRegister = 0u;
                gParams[0].Constants.Num32BitValues = 24u;
                gParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                gParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                gParams[1].DescriptorTable.NumDescriptorRanges = 1u;
                gParams[1].DescriptorTable.pDescriptorRanges = &srvRange0;
                gParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                gParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                gParams[2].DescriptorTable.NumDescriptorRanges = 1u;
                gParams[2].DescriptorTable.pDescriptorRanges = &srvRange1;
                gParams[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                gParams[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                gParams[3].DescriptorTable.NumDescriptorRanges = 1u;
                gParams[3].DescriptorTable.pDescriptorRanges = &srvRange2;
                gParams[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                gParams[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                gParams[4].DescriptorTable.NumDescriptorRanges = 1u;
                gParams[4].DescriptorTable.pDescriptorRanges = &srvRange3;
                gParams[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                gParams[5].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                gParams[5].DescriptorTable.NumDescriptorRanges = 1u;
                gParams[5].DescriptorTable.pDescriptorRanges = &srvRange4;
                gParams[5].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                gParams[6].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
                gParams[6].Constants.ShaderRegister = 1u;
                gParams[6].Constants.Num32BitValues = 16u;
                gParams[6].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                D3D12_STATIC_SAMPLER_DESC gSampler = {};
                gSampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
                gSampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                gSampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                gSampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                gSampler.MaxAnisotropy = 1u;
                gSampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
                gSampler.MaxLOD = D3D12_FLOAT32_MAX;
                gSampler.ShaderRegister = 0u;
                gSampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

                D3D12_ROOT_SIGNATURE_DESC gRsDesc = {};
                gRsDesc.NumParameters = 7u;
                gRsDesc.pParameters = gParams;
                gRsDesc.NumStaticSamplers = 1u;
                gRsDesc.pStaticSamplers = &gSampler;
                gRsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

                if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                        dev, gRsDesc, L"Firedodo_WorldPostTonemapGradeRootSig", mTonemapGradeRootSig))
                {
                    return false;
                }
            }

            if (!mComputeRootSig)
            {
                D3D12_DESCRIPTOR_RANGE srvRange0 = {};
                srvRange0.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
                srvRange0.NumDescriptors = 1u;
                srvRange0.BaseShaderRegister = 0u;
                srvRange0.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

                D3D12_DESCRIPTOR_RANGE srvRange1 = srvRange0;
                srvRange1.BaseShaderRegister = 1u;

                D3D12_DESCRIPTOR_RANGE srvRange2 = srvRange0;
                srvRange2.BaseShaderRegister = 2u;

                D3D12_DESCRIPTOR_RANGE uavRange0 = {};
                uavRange0.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
                uavRange0.NumDescriptors = 1u;
                uavRange0.BaseShaderRegister = 0u;
                uavRange0.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

                D3D12_ROOT_PARAMETER csParams[5] = {};
                csParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
                csParams[0].Constants.ShaderRegister = 0u;
                csParams[0].Constants.Num32BitValues = 16u;
                csParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                csParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                csParams[1].DescriptorTable.NumDescriptorRanges = 1u;
                csParams[1].DescriptorTable.pDescriptorRanges = &srvRange0;
                csParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                csParams[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                csParams[2].DescriptorTable.NumDescriptorRanges = 1u;
                csParams[2].DescriptorTable.pDescriptorRanges = &srvRange1;
                csParams[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                csParams[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                csParams[3].DescriptorTable.NumDescriptorRanges = 1u;
                csParams[3].DescriptorTable.pDescriptorRanges = &uavRange0;
                csParams[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                csParams[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; // read by CSSurroundingsCollect alone
                csParams[4].DescriptorTable.NumDescriptorRanges = 1u;
                csParams[4].DescriptorTable.pDescriptorRanges = &srvRange2;
                csParams[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                D3D12_STATIC_SAMPLER_DESC csSampler = {};
                csSampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
                csSampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                csSampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                csSampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                csSampler.MaxAnisotropy = 1u;
                csSampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
                csSampler.MaxLOD = D3D12_FLOAT32_MAX;
                csSampler.ShaderRegister = 0u;
                csSampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

                D3D12_ROOT_SIGNATURE_DESC csRsDesc = {};
                csRsDesc.NumParameters = 5u;
                csRsDesc.pParameters = csParams;
                csRsDesc.NumStaticSamplers = 1u;
                csRsDesc.pStaticSamplers = &csSampler;
                csRsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

                if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                        dev, csRsDesc, L"Firedodo_WorldPostComputeRootSig", mComputeRootSig))
                {
                    return false;
                }
            }

            static const char kWorldPostHlsl[] = R"(
Texture2D<float4> tSource0 : register(t0);
Texture2D<float4> tSource1 : register(t1);
Texture2D<float4> tSource2 : register(t2);
Texture3D<float2> tSurroundings : register(t3); // made by CSSurroundingsCollect and CSSurroundingsSpread
#ifdef FIREDODO_ENABLE_COLOR_GRADE_LUT
Texture3D<float4> tColorLut : register(t4);
cbuffer ColorGradeCb : register(b1)
{
    float  gGradeTemperature;
    float  gGradeTint;
    float  gGradeContrast;
    float  gGradeSaturation;
    float  gGradeVibrance;
    float  gLutStrength;
    float  gLutSize;
    uint   gGradeFlags;
    float3 gLutDomainMin;
    float  gGradePad0;
    float3 gLutDomainInvSpan;
    float  gGradePad1;
};
#endif
SamplerState sLinearClamp  : register(s0);

cbuffer PostConstants : register(b0)
{
    uint2 gSourceSize;
    uint  gTransfer;
    uint  gFlags;
    float gLegacyGamma;
    float gManualExposure;
    float gTonemapMix;
    float gCoefficient;
    float gExposureMin;
    float gExposureMax;
    float gDiffuseScale;
    float gSpeedError;
    float gSpeedTarget;
    float gDtSeconds;
    uint2 gTileAndGroupPad;
    uint  gHdr10Mode;
    float gHdrPaperWhiteNits;
    float gHdrPeakNits;
    float gHdrMaxFullFrameNits;
    float gBloomIntensity;
    float gBloomThreshold;
    float gBloomKnee;
    uint  gBloomActive;
};

float4 VSPostFullScreen(uint id : SV_VertexID) : SV_Position
{
    float2 p[3] = {float2(-1.0, -1.0), float2(-1.0, 3.0), float2(3.0, -1.0)};
    return float4(p[id], 0.0, 1.0);
}

float3 postSanitizeHdr(float3 v)
{
    if (any(isnan(v)) || any(isinf(v))) return 0.0.xxx;
    return clamp(v, 0.0.xxx, 65000.0.xxx);
}

float postLuma709(float3 c)
{
    return dot(c, float3(0.2126, 0.7152, 0.0722));
}

float postKarisWeight(float3 c)
{
    return 1.0 / (1.0 + postLuma709(c));
}

float3 postApplySoftBloomThreshold(float3 c, float threshold, float knee)
{
    // R109: Use luminance-weighted brightness rather than raw max(R,G,B) so saturated warm diffuse
    // objects (bamboo, warm wood, skin) do not over-trigger bloom below true HDR radiance.
    float br = lerp(postLuma709(c), max(c.r, max(c.g, c.b)), 0.35);
    if (br <= 1e-6) return 0.0.xxx;
    float k = max(threshold * knee, 1e-4);
    float rq = clamp(br - threshold + k, 0.0, 2.0 * k);
    rq = (rq * rq) / (4.0 * k);
    float contrib = max(rq, br - threshold) / br;
    return c * max(contrib, 0.0);
}

float4 PSBloomPrefilterKaris(float4 p : SV_Position) : SV_Target
{
    float2 dstSz = float2(max(gTileAndGroupPad, uint2(1u, 1u)));
    float2 uv = p.xy / dstSz;
    float2 texel = 1.0 / float2(max(gSourceSize, uint2(1u, 1u)));

    // R80 (A3): Evaluate bloom threshold in post-exposure space so dark interiors & daylight behave consistently.
    float autoExp = ((gFlags & 1u) != 0u) ? tSource1.Load(int3(0, 0, 0)).r : 1.0;
    if (isnan(autoExp) || isinf(autoExp) || autoExp <= 1e-4) autoExp = 1.0;
    float totalExp = clamp(gManualExposure * autoExp, 1e-3, 128.0);
    float invTotalExp = rcp(totalExp);

    float3 A = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2(-2.0, -2.0), 0.0).rgb);
    float3 B = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2( 0.0, -2.0), 0.0).rgb);
    float3 C = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2( 2.0, -2.0), 0.0).rgb);
    float3 D = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2(-1.0, -1.0), 0.0).rgb);
    float3 E = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2( 1.0, -1.0), 0.0).rgb);
    float3 F = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2(-2.0,  0.0), 0.0).rgb);
    float3 G = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv,                              0.0).rgb);
    float3 H = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2( 2.0,  0.0), 0.0).rgb);
    float3 I = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2(-1.0,  1.0), 0.0).rgb);
    float3 J = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2( 1.0,  1.0), 0.0).rgb);
    float3 K = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2(-2.0,  2.0), 0.0).rgb);
    float3 L = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2( 0.0,  2.0), 0.0).rgb);
    float3 M = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2( 2.0,  2.0), 0.0).rgb);

    float3 g0 = (D + E + I + J) * 0.25;
    float3 g1 = (A + B + F + G) * 0.25;
    float3 g2 = (B + C + G + H) * 0.25;
    float3 g3 = (F + G + K + L) * 0.25;
    float3 g4 = (G + H + L + M) * 0.25;

    // Karis-weighted average of temporally stabilized tSource0 (post-DLSS/FSR/TAA when upscaling)
    float wb0 = postKarisWeight(g0 * totalExp) * 0.5;
    float wb1 = postKarisWeight(g1 * totalExp) * 0.125;
    float wb2 = postKarisWeight(g2 * totalExp) * 0.125;
    float wb3 = postKarisWeight(g3 * totalExp) * 0.125;
    float wb4 = postKarisWeight(g4 * totalExp) * 0.125;
    float3 stableHdr = (g0 * wb0 + g1 * wb1 + g2 * wb2 + g3 * wb3 + g4 * wb4) / max(wb0 + wb1 + wb2 + wb3 + wb4, 1e-6);

    // R85 (A4) + R107 + Wildfire R159: Separate SL prim-glow / emissive mask channel in tSource2.a.
    // Use Karis-weighted 3x3 tent averaging (no max-filter peakGlow / compactEmitter spike boost)
    // and blend toward temporally stabilized tSource0 radiance when upscaling so distant 1-2px
    // fairy lights and thin LED rings do not strobe on Halton sub-pixel jitter.
    float3 primOut = 0.0.xxx;
    if ((gFlags & 8u) != 0u)
    {
        uint glowW = 1u;
        uint glowH = 1u;
        tSource2.GetDimensions(glowW, glowH);
        float2 glowTexel = 1.0 / float2(max(uint2(glowW, glowH), uint2(1u, 1u)));
        float4 sC  = tSource2.SampleLevel(sLinearClamp, uv,                                  0.0);
        float4 sL  = tSource2.SampleLevel(sLinearClamp, uv + glowTexel * float2(-1.0,  0.0), 0.0);
        float4 sR  = tSource2.SampleLevel(sLinearClamp, uv + glowTexel * float2( 1.0,  0.0), 0.0);
        float4 sU  = tSource2.SampleLevel(sLinearClamp, uv + glowTexel * float2( 0.0, -1.0), 0.0);
        float4 sDn = tSource2.SampleLevel(sLinearClamp, uv + glowTexel * float2( 0.0,  1.0), 0.0);
        float4 sUL = tSource2.SampleLevel(sLinearClamp, uv + glowTexel * float2(-1.0, -1.0), 0.0);
        float4 sUR = tSource2.SampleLevel(sLinearClamp, uv + glowTexel * float2( 1.0, -1.0), 0.0);
        float4 sDL = tSource2.SampleLevel(sLinearClamp, uv + glowTexel * float2(-1.0,  1.0), 0.0);
        float4 sDR = tSource2.SampleLevel(sLinearClamp, uv + glowTexel * float2( 1.0,  1.0), 0.0);

        float mC  = saturate(sC.a);
        float mL  = saturate(sL.a);
        float mR  = saturate(sR.a);
        float mU  = saturate(sU.a);
        float mDn = saturate(sDn.a);
        float mUL = saturate(sUL.a);
        float mUR = saturate(sUR.a);
        float mDL = saturate(sDL.a);
        float mDR = saturate(sDR.a);

        float3 gC  = postSanitizeHdr(sC.rgb)  * mC;
        float3 gL  = postSanitizeHdr(sL.rgb)  * mL;
        float3 gR  = postSanitizeHdr(sR.rgb)  * mR;
        float3 gU  = postSanitizeHdr(sU.rgb)  * mU;
        float3 gDn = postSanitizeHdr(sDn.rgb) * mDn;
        float3 gUL = postSanitizeHdr(sUL.rgb) * mUL;
        float3 gUR = postSanitizeHdr(sUR.rgb) * mUR;
        float3 gDL = postSanitizeHdr(sDL.rgb) * mDL;
        float3 gDR = postSanitizeHdr(sDR.rgb) * mDR;

        float kwC  = postKarisWeight(gC  * totalExp) * 0.25;
        float kwL  = postKarisWeight(gL  * totalExp) * 0.125;
        float kwR  = postKarisWeight(gR  * totalExp) * 0.125;
        float kwU  = postKarisWeight(gU  * totalExp) * 0.125;
        float kwDn = postKarisWeight(gDn * totalExp) * 0.125;
        float kwUL = postKarisWeight(gUL * totalExp) * 0.0625;
        float kwUR = postKarisWeight(gUR * totalExp) * 0.0625;
        float kwDL = postKarisWeight(gDL * totalExp) * 0.0625;
        float kwDR = postKarisWeight(gDR * totalExp) * 0.0625;
        float kwSum = max(kwC + kwL + kwR + kwU + kwDn + kwUL + kwUR + kwDL + kwDR, 1e-6);
        float3 areaGlow = (gC * kwC + gL * kwL + gR * kwR + gU * kwU + gDn * kwDn +
                           gUL * kwUL + gUR * kwUR + gDL * kwDL + gDR * kwDR) / kwSum;
        float avgMask = mC * 0.25 + (mL + mR + mU + mDn) * 0.125 + (mUL + mUR + mDL + mDR) * 0.0625;

        float3 primBase = areaGlow;
        if ((gFlags & 16u) != 0u)
        {
            primBase = lerp(areaGlow, stableHdr * avgMask, 0.55);
        }
        float primGlowGain = (gBloomIntensity > 1e-4) ? clamp(0.68 / gBloomIntensity, 0.85, 3.2) : 0.85;
        float3 primScaled = primBase * primGlowGain;
        float primLuma = postLuma709(primScaled);
        primOut = min(primScaled / (1.0 + primLuma * 0.28), float3(3.0, 3.0, 3.0));
    }

    g0 = postApplySoftBloomThreshold(g0 * totalExp, gBloomThreshold, gBloomKnee) * invTotalExp;
    g1 = postApplySoftBloomThreshold(g1 * totalExp, gBloomThreshold, gBloomKnee) * invTotalExp;
    g2 = postApplySoftBloomThreshold(g2 * totalExp, gBloomThreshold, gBloomKnee) * invTotalExp;
    g3 = postApplySoftBloomThreshold(g3 * totalExp, gBloomThreshold, gBloomKnee) * invTotalExp;
    g4 = postApplySoftBloomThreshold(g4 * totalExp, gBloomThreshold, gBloomKnee) * invTotalExp;

    float w0 = postKarisWeight(g0 * totalExp) * 0.5;
    float w1 = postKarisWeight(g1 * totalExp) * 0.125;
    float w2 = postKarisWeight(g2 * totalExp) * 0.125;
    float w3 = postKarisWeight(g3 * totalExp) * 0.125;
    float w4 = postKarisWeight(g4 * totalExp) * 0.125;
    float wSum = max(w0 + w1 + w2 + w3 + w4, 1e-6);
    float3 hdrOut = (g0 * w0 + g1 * w1 + g2 * w2 + g3 * w3 + g4 * w4) / wSum;
    float3 outRgb = max(hdrOut, primOut);
    return float4(postSanitizeHdr(outRgb), 1.0);
}

float4 PSBloomDownsample13Tap(float4 p : SV_Position) : SV_Target
{
    float2 dstSz = float2(max(gTileAndGroupPad, uint2(1u, 1u)));
    float2 uv = p.xy / dstSz;
    float2 texel = 1.0 / float2(max(gSourceSize, uint2(1u, 1u)));

    float3 A = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2(-2.0, -2.0), 0.0).rgb);
    float3 B = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2( 0.0, -2.0), 0.0).rgb);
    float3 C = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2( 2.0, -2.0), 0.0).rgb);
    float3 D = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2(-1.0, -1.0), 0.0).rgb);
    float3 E = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2( 1.0, -1.0), 0.0).rgb);
    float3 F = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2(-2.0,  0.0), 0.0).rgb);
    float3 G = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv,                              0.0).rgb);
    float3 H = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2( 2.0,  0.0), 0.0).rgb);
    float3 I = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2(-1.0,  1.0), 0.0).rgb);
    float3 J = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2( 1.0,  1.0), 0.0).rgb);
    float3 K = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2(-2.0,  2.0), 0.0).rgb);
    float3 L = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2( 0.0,  2.0), 0.0).rgb);
    float3 M = postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + texel * float2( 2.0,  2.0), 0.0).rgb);

    float3 outRgb = G * 0.125;
    outRgb += (D + E + I + J) * 0.125;
    outRgb += (B + F + H + L) * 0.0625;
    outRgb += (A + C + K + M) * 0.03125;
    return float4(postSanitizeHdr(outRgb), 1.0);
}

float4 PSBloomUpsampleTent9Tap(float4 p : SV_Position) : SV_Target
{
    float2 dstSz = float2(max(gTileAndGroupPad, uint2(1u, 1u)));
    float2 uv = p.xy / dstSz;
    float2 d = 1.35 / float2(max(gSourceSize, uint2(1u, 1u)));

    float3 s = 0.0.xxx;
    s += postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + float2(-d.x, -d.y), 0.0).rgb) * 1.0;
    s += postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + float2( 0.0, -d.y), 0.0).rgb) * 2.0;
    s += postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + float2( d.x, -d.y), 0.0).rgb) * 1.0;
    s += postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + float2(-d.x,  0.0), 0.0).rgb) * 2.0;
    s += postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv,                      0.0).rgb) * 4.0;
    s += postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + float2( d.x,  0.0), 0.0).rgb) * 2.0;
    s += postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + float2(-d.x,  d.y), 0.0).rgb) * 1.0;
    s += postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + float2( 0.0,  d.y), 0.0).rgb) * 2.0;
    s += postSanitizeHdr(tSource0.SampleLevel(sLinearClamp, uv + float2( d.x,  d.y), 0.0).rgb) * 1.0;
    return float4(postSanitizeHdr(s * (1.0 / 16.0) * gBloomKnee), 1.0);
}

float3 postLinearToSrgb(float3 c)
{
    c = saturate(c);
    float3 low = c * 12.92;
    float3 high = 1.055 * pow(max(c, 0.0), 1.0 / 2.4) - 0.055;
    return float3(
        c.r < 0.0031308 ? low.r : high.r,
        c.g < 0.0031308 ? low.g : high.g,
        c.b < 0.0031308 ? low.b : high.b);
}

float3 postSrgbToLinear(float3 c)
{
    c = saturate(c);
    float3 low = c / 12.92;
    float3 high = pow(max((c + 0.055) / 1.055, 0.0), 2.4);
    return float3(
        c.r <= 0.04045 ? low.r : high.r,
        c.g <= 0.04045 ? low.g : high.g,
        c.b <= 0.04045 ? low.b : high.b);
}

float3 postRec709ToRec2020(float3 c)
{
    return max(float3(
        0.6274040 * c.r + 0.3292820 * c.g + 0.0433136 * c.b,
        0.0690970 * c.r + 0.9195400 * c.g + 0.0113612 * c.b,
        0.0163916 * c.r + 0.0880132 * c.g + 0.8955950 * c.b), 0.0);
}

float3 postLinearNitsToPq(float3 nits)
{
    float3 L = clamp(nits / 10000.0, 0.0, 1.0);
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    float3 Lm1 = pow(max(L, 0.0), m1);
    float3 num = c1 + c2 * Lm1;
    float3 den = 1.0 + c3 * Lm1;
    return saturate(pow(max(num / den, 0.0), m2));
}

float3 postPqToLinearNits(float3 pq)
{
    pq = saturate(pq);
    const float invM1 = 1.0 / 0.1593017578125;
    const float invM2 = 1.0 / 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    float3 Vp = pow(max(pq, 0.0), invM2);
    float3 num = max(Vp - c1, 0.0);
    float3 den = max(c2 - c3 * Vp, 1e-6);
    return pow(num / den, invM1) * 10000.0;
}
)"
R"(
float3 postHdr10RollOffNits(float3 lin709, float paperWhiteNits, float peakNits)
{
    float3 nits2020 = postRec709ToRec2020(max(lin709, 0.0)) * paperWhiteNits;
    float effPeak = max(peakNits, paperWhiteNits + 50.0);
    float kneeNits = min(paperWhiteNits * 1.25, effPeak * 0.5);
    float peak = max(nits2020.r, max(nits2020.g, nits2020.b));
    if (peak > kneeNits)
    {
        float headroom = max(effPeak - kneeNits, 1.0);
        float excess = peak - kneeNits;
        float compressedPeak = kneeNits + (headroom * excess) / (excess + headroom);
        float scale = compressedPeak / max(peak, 1e-6);
        float desat = saturate((peak - kneeNits) / (effPeak * 2.5)) * 0.18;
        nits2020 = lerp(nits2020 * scale, compressedPeak.xxx, desat);
    }
    return clamp(nits2020, 0.0, effPeak);
}

float3 postMulACESInput(float3 c)
{
    return float3(
        0.59719 * c.r + 0.35458 * c.g + 0.04823 * c.b,
        0.07600 * c.r + 0.90834 * c.g + 0.01566 * c.b,
        0.02840 * c.r + 0.13383 * c.g + 0.83777 * c.b);
}

float3 postMulACESOutput(float3 c)
{
    return float3(
         1.60475 * c.r - 0.53108 * c.g - 0.07367 * c.b,
        -0.10208 * c.r + 1.10813 * c.g - 0.00605 * c.b,
        -0.00327 * c.r - 0.07276 * c.g + 1.07602 * c.b);
}

float3 postRrtAndOdtFit(float3 v)
{
    float3 a = v * (v + 0.0245786) - 0.000090537;
    float3 b = v * (0.983729 * v + 0.4329510) + 0.238081;
    return a / b;
}

float3 postToneMapACES_Hill(float3 color)
{
    color = postMulACESInput(color);
    color = postRrtAndOdtFit(color);
    color = postMulACESOutput(color);
    return saturate(color);
}

float3 postPbrNeutralToneMapping(float3 color)
{
    const float startCompression = 0.8 - 0.04;
    const float desaturation = 0.15;
    float x = min(color.r, min(color.g, color.b));
    float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
    color -= offset;
    float peak = max(color.r, max(color.g, color.b));
    if (peak < startCompression) return color;
    const float d = 1.0 - startCompression;
    float newPeak = 1.0 - d * d / (peak + d - startCompression);
    color *= newPeak / peak;
    float g = 1.0 - 1.0 / (desaturation * (peak - newPeak) + 1.0);
    return lerp(color, newPeak.xxx, g);
}

float3 postAgxDefaultContrastApprox(float3 x)
{
    float3 x2 = x * x;
    float3 x4 = x2 * x2;
    return + 15.5     * x4 * x2
           - 40.14    * x4 * x
           + 31.96    * x4
           - 6.868    * x2 * x
           + 0.4298   * x2
           + 0.1191   * x
           - 0.00232;
}

float3 postToneMapAgXLinear(float3 color)
{
    // R152 + AgX Punchy calibration: Troy Sobotka AgX inset/outset + 6th-order sigmoid (exact inverse matrices:
    // outset * inset == I), calibrated with Punchy toe/white-point (1.30x exposure, [-10.2, +2.4] EV, 1.45 power,
    // midtone chroma preservation) so blacks stay crisp, whites reach clean display brightness without milky haze,
    // and saturated neons/fire/skin roll smoothly toward white without ACES hue skew.
    float3 v = max(color, 0.0) * 1.30;
    float3 inset = float3(
        0.842479062253094  * v.r + 0.0784335999999992 * v.g + 0.0792237451477643 * v.b,
        0.0423282422610123 * v.r + 0.878468636469772  * v.g + 0.0791661274605434 * v.b,
        0.0423756549057051 * v.r + 0.0784336          * v.g + 0.879142973793104  * v.b);
    const float minEv = -10.2;
    const float maxEv = 2.4;
    inset = clamp(log2(max(inset, 1e-10)), minEv, maxEv);
    inset = (inset - minEv) / (maxEv - minEv);
    float3 curved = postAgxDefaultContrastApprox(inset);
    float3 outset = float3(
         1.19687900512017   * curved.r - 0.0980208811401368 * curved.g - 0.0990297440797205 * curved.b,
        -0.0528968517574562 * curved.r + 1.15190312990417   * curved.g - 0.0989611768448433 * curved.b,
        -0.0529716355144438 * curved.r - 0.0980434501171241 * curved.g + 1.15107367264116   * curved.b);
    float3 lin = pow(saturate(outset), 1.45 * 2.2);
    float luma = postLuma709(lin);
    float peak = max(lin.r, max(lin.g, lin.b));
    float satBoost = 1.0 + 0.14 * (1.0 - smoothstep(0.55, 0.98, peak));
    return saturate(lerp(luma.xxx, lin, satBoost));
}

float3 postApplyLookToneAndGradeLinear(float3 mappedIn, uint lookProfile)
{
    // Optional Camera Color Look grade layered cleanly ON TOP of the active Tone Mapper (Khronos Neutral,
    // ACES, or AgX Punchy). Uses display-perceptual S-curve contrast that preserves crisp whites and deep
    // blacks instead of dulling highlights or overriding the selected Tone Mapper.
    float3 mapped = saturate(mappedIn);
    float3 s = pow(mapped, 1.0 / 2.2);
    float3 sCurve = s * s * (3.0 - 2.0 * s);
    if (lookProfile == 1u)
    {
        // Natural Filmic: gentle perceptual S-contrast + clean subtle vibrance, zero highlight wash-out
        mapped = pow(saturate(lerp(s, sCurve, 0.16)), 2.2);
        float luma = postLuma709(mapped);
        float maxC = max(mapped.r, max(mapped.g, mapped.b));
        float minC = min(mapped.r, min(mapped.g, mapped.b));
        float curSat = (maxC > 1e-4) ? ((maxC - minC) / maxC) : 0.0;
        mapped = lerp(luma.xxx, mapped, 1.0 + 0.09 * (1.0 - curSat * 0.5));
        return saturate(mapped);
    }
    if (lookProfile == 2u)
    {
        // Cinematic Club / Moody: crisp shadow anchor, cool-slate shadows, warm-amber highlights
        mapped = pow(saturate(lerp(s, sCurve, 0.24)), 2.2);
        float luma = postLuma709(mapped);
        float shW = pow(saturate(1.0 - luma * 1.45), 2.0);
        float hiW = smoothstep(0.30, 0.90, luma);
        float3 splitTint = lerp(float3(1.0, 1.0, 1.0), float3(0.94, 0.99, 1.07), shW * 0.85);
        splitTint = lerp(splitTint, float3(1.05, 1.01, 0.95), hiW * 0.65);
        mapped *= splitTint;
        luma = postLuma709(mapped);
        mapped = lerp(luma.xxx, mapped, 1.10);
        return saturate(mapped);
    }
    // Profile 3: Vivid Daylight: crisp midtone clarity, warm sun highlights, skin-safe vibrance
    mapped = pow(saturate(lerp(s, sCurve, 0.14)), 2.2);
    float luma = postLuma709(mapped);
    float maxC = max(mapped.r, max(mapped.g, mapped.b));
    float minC = min(mapped.r, min(mapped.g, mapped.b));
    float curSat = (maxC > 1e-4) ? ((maxC - minC) / maxC) : 0.0;
    float vibranceScale = 1.0 + 0.18 * (1.0 - curSat);
    mapped = lerp(luma.xxx, mapped, vibranceScale);
    float hiWarm = smoothstep(0.35, 0.95, luma);
    mapped *= lerp(float3(1.0, 1.0, 1.0), float3(1.03, 1.01, 0.98), hiWarm * 0.65);
    return saturate(mapped);
}

float postEvalLensVignette(float2 uv, uint2 dstSz, float vignetteStrength)
{
    if (vignetteStrength <= 1e-3) return 1.0;
    float aspect = float(max(dstSz.x, 1u)) / float(max(dstSz.y, 1u));
    float2 centered = (uv - 0.5) * float2(max(aspect * 0.5625, 0.75), 1.0) * 2.0;
    float r2 = dot(centered, centered);
    float falloff = smoothstep(0.35, 1.45, r2);
    return saturate(1.0 - saturate(vignetteStrength) * 0.48 * falloff);
}

float3 postApplyFilmGrainDisplay(float3 displayRgb, float2 pixelXy, float grainStrength, float grainSeed)
{
    if (grainStrength <= 1e-3) return displayRgb;
    float2 p = floor(pixelXy) + float2(grainSeed * 17.31, grainSeed * 31.73);
    float n1 = frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715))));
    float n2 = frac(52.9829189 * frac(dot(p + float2(13.7, 29.3), float2(0.06711056, 0.00583715))));
    // Triangular-PDF zero-mean film grain weighted toward darks/midtones to soften 8-bit banding.
    float triNoise = (n1 + n2) - 1.0;
    float luma = postLuma709(saturate(displayRgb));
    float weight = (1.0 - 0.55 * luma) * saturate(grainStrength) * 0.032;
    return saturate(displayRgb + (triNoise * weight).xxx);
}

float3 postHdrSharedToneCurve(float3 exposed, uint transfer, float tonemapMix, float paperWhiteNits, float peakNits, uint lookProfile)
{
    // R83 (B13 / Sec 4 #15) + R152: Shared SDR/HDR filmic tone curve (Khronos Neutral / ACES / AgX Punchy)
    // with optional Camera Look grade layered cleanly on top.
    float mixAmt = saturate(tonemapMix);
    float hdrRatio = max(peakNits / max(paperWhiteNits, 80.0), 1.25);
    float peakIn = max(exposed.r, max(exposed.g, exposed.b));
    float3 sdrMapped = (transfer == 6u)
        ? postToneMapAgXLinear(exposed)
        : ((transfer == 4u)
            ? postToneMapACES_Hill(exposed)
            : postPbrNeutralToneMapping(exposed));
    float3 sdrBlended = lerp(exposed, sdrMapped, mixAmt);
    if (lookProfile > 0u)
    {
        sdrBlended = postApplyLookToneAndGradeLinear(sdrBlended, lookProfile);
    }
    float hiBlend = smoothstep(0.65, 2.0, peakIn);
    float sdrPeak = max(sdrBlended.r, max(sdrBlended.g, sdrBlended.b));
    float3 chromaDir = (sdrPeak > 1e-4) ? (sdrBlended / sdrPeak) : float3(1.0, 1.0, 1.0);
    float3 hdrExtended = lerp(sdrBlended, chromaDir * peakIn, hiBlend * mixAmt);
    return postHdr10RollOffNits(min(hdrExtended, (hdrRatio * 8.0).xxx), paperWhiteNits, peakNits);
}

// Local exposure: dark places are shown lighter and light ones darker, so that a room and the view through its window can
// both be seen. By how much, a pixel hears from those around it that are about as light as it is (CSSurroundingsCollect):
// no light rim grows along the window frame, and textures keep nearly all of their contrast.
// Its numbers travel in constants that the tone pass has no other use for:
//   gCoefficient = the share of it that is done, 0 = off
//   gDtSeconds, gBloomThreshold, gBloomKnee = place and size of this picture in the live one
float postLocalExposure(float3 c, float exposure, float2 uv)
{
    if (!(gCoefficient > 0.0)) return 1.0;
    float3 lit = c * exposure;
    // Half way to the strongest of the three colors: blue light is light, too.
    float own = clamp(log2(max(lerp(postLuma709(lit), max(lit.r, max(lit.g, lit.b)), 0.5), 1e-6)), -12.0, 3.5);
    float2 at = float2(gDtSeconds, gBloomThreshold) + uv * gBloomKnee;
    float2 said = tSurroundings.SampleLevel(sLinearClamp, float3(at, ((own + 12.0) * 2.0 + 0.5) / 33.0), 0.0);
    // What is small gets little: a lamp keeps its glow, and black hair stays black. A window counts in full.
    float2 most = tSurroundings.SampleLevel(sLinearClamp, float3(at, 32.5 / 33.0), 0.0) * float2(5.0, 12.0);
    float stops = clamp(said.x / max(said.y, 1e-4), -most.y, most.x);
    return exp2(clamp(stops * gCoefficient, -2.0, 2.0));
}
)"
R"(
#ifdef FIREDODO_ENABLE_COLOR_GRADE_LUT
float3 postRec2020ToRec709(float3 c)
{
    return float3(
         1.6604910 * c.r - 0.5876411 * c.g - 0.0728499 * c.b,
        -0.1245505 * c.r + 1.1328999 * c.g - 0.0083494 * c.b,
        -0.0181508 * c.r - 0.1005789 * c.g + 1.1187297 * c.b);
}

float3 postApplyLinearColorGrade(float3 c)
{
    if ((gGradeFlags & 1u) == 0u) return c;
    float temp = clamp(gGradeTemperature, -1.0, 1.0);
    float tint = clamp(gGradeTint, -1.0, 1.0);
    if (abs(temp) > 1e-4 || abs(tint) > 1e-4)
    {
        float3 wbGain = float3(
            exp2(temp * 0.35 + tint * 0.20),
            exp2(-tint * 0.32),
            exp2(-temp * 0.42 + tint * 0.20));
        float wbLuma = max(postLuma709(wbGain), 1e-4);
        c *= (wbGain / wbLuma);
    }
    float contrast = clamp(gGradeContrast, 0.5, 1.5);
    if (abs(contrast - 1.0) > 1e-4)
    {
        const float kPivot = 0.18;
        c = pow(max(c / kPivot, 0.0), contrast) * kPivot;
    }
    float sat = clamp(gGradeSaturation, 0.0, 2.0);
    float vib = clamp(gGradeVibrance, -1.0, 1.0);
    if (abs(sat - 1.0) > 1e-4 || abs(vib) > 1e-4)
    {
        float luma = postLuma709(c);
        float maxC = max(c.r, max(c.g, c.b));
        float minC = min(c.r, min(c.g, c.b));
        float chroma = (maxC > 1e-5) ? saturate((maxC - minC) / maxC) : 0.0;
        float skinProt = (vib > 0.0 && maxC > 1e-5)
            ? (1.0 - 0.35 * smoothstep(0.05, 0.35, (c.r - c.b) / maxC) * smoothstep(0.0, 0.30, (c.g - c.b) / maxC))
            : 1.0;
        float effSat = max(0.0, sat + vib * (1.0 - chroma) * 0.65 * skinProt);
        c = max(lerp(luma.xxx, c, effSat), 0.0);
    }
    return max(c, 0.0);
}

float3 postApplyColorLut3DSrgb(float3 sdrSrgb)
{
    if ((gGradeFlags & 2u) == 0u || gLutStrength <= 1e-4 || gLutSize < 2.0) return sdrSrgb;
    float3 norm = saturate((sdrSrgb - gLutDomainMin) * gLutDomainInvSpan);
    float scale = (gLutSize - 1.0) / gLutSize;
    float offset = 0.5 / gLutSize;
    float3 uvw = norm * scale + offset;
    float3 lutRgb = tColorLut.SampleLevel(sLinearClamp, uvw, 0.0).rgb;
    if (any(isnan(lutRgb)) || any(isinf(lutRgb))) return sdrSrgb;
    return saturate(lerp(sdrSrgb, saturate(lutRgb), saturate(gLutStrength)));
}

float3 postApplyColorLut3DHdr10Nits(float3 nits2020, float paperWhiteNits, float peakNits)
{
    if ((gGradeFlags & 2u) == 0u || gLutStrength <= 1e-4 || gLutSize < 2.0) return nits2020;
    float pw = max(paperWhiteNits, 80.0);
    float3 lin709 = max(postRec2020ToRec709(nits2020 / pw), 0.0);
    float peak709 = max(lin709.r, max(lin709.g, lin709.b));
    float hdrScale = max(peak709, 1.0);
    float3 coreSrgb = postLinearToSrgb(saturate(lin709 / hdrScale));
    float3 gradedSrgb = postApplyColorLut3DSrgb(coreSrgb);
    float3 gradedLin709 = postSrgbToLinear(gradedSrgb) * hdrScale;
    return clamp(postRec709ToRec2020(gradedLin709) * pw, 0.0, max(peakNits, pw + 50.0));
}
#endif

float4 PSWorldTonemap(float4 p : SV_Position) : SV_Target
{
    uint2 srcSz = max(gSourceSize, uint2(1u, 1u));
    uint2 dstSz = max(gTileAndGroupPad, srcSz);
    float2 sampleUv = saturate(p.xy / float2(dstSz));
    float4 hdrSample;
    if (srcSz.x == dstSz.x && srcSz.y == dstSz.y)
    {
        int2 pixel = min(int2(p.xy), int2(srcSz) - 1);
        hdrSample = tSource0.Load(int3(pixel, 0));
        sampleUv = saturate(p.xy / float2(srcSz));
    }
    else
    {
        hdrSample = tSource0.SampleLevel(sLinearClamp, sampleUv, 0.0);
    }
    float3 c = any(isnan(hdrSample.rgb)) || any(isinf(hdrSample.rgb)) ? 0.0.xxx : max(hdrSample.rgb, 0.0);
    // Old skies (transfer 1) are shown as they are; the newer ones have an exposure.
    float exposure = 1.0;
    if (gTransfer != 1u && gTransfer != 5u)
    {
        float autoExp = ((gFlags & 1u) != 0u) ? tSource1.Load(int3(0, 0, 0)).r : 1.0;
        if (isnan(autoExp) || isinf(autoExp)) autoExp = 1.0;
        exposure = max(gManualExposure * autoExp, 0.0);
    }
    c *= postLocalExposure(c, exposure, sampleUv);
    if (gBloomActive != 0u && gBloomIntensity > 0.0)
    {
        float3 bloomRgb = tSource2.SampleLevel(sLinearClamp, sampleUv, 0.0).rgb;
        if (!any(isnan(bloomRgb)) && !any(isinf(bloomRgb)))
        {
            c += max(bloomRgb, 0.0) * gBloomIntensity;
        }
    }
    const uint lookProfile = (gFlags >> 4u) & 15u;
    const bool hasLookLens = ((gFlags & 256u) != 0u);
    const float lookVignette = hasLookLens ? saturate(gExposureMax) : 0.0;
    const float lookGrain = hasLookLens ? saturate(gDiffuseScale) : 0.0;
    const float lookGrainSeed = hasLookLens ? gSpeedError : 0.0;
    if (gHdr10Mode != 0u)
    {
        float paperWhite = clamp(gHdrPaperWhiteNits, 80.0, 400.0);
        float peakNits = max(gHdrPeakNits, paperWhite + 50.0);
        if (gTransfer == 1u)
        {
            if (hasLookLens && lookVignette > 1e-3)
            {
                c *= postEvalLensVignette(sampleUv, dstSz, lookVignette);
            }
            c = postLinearToSrgb(c);
            c = 1.0 - pow(max(1.0 - saturate(c), 0.0), max(gLegacyGamma, 0.01));
            float3 nitsLegacy = postHdr10RollOffNits(postSrgbToLinear(saturate(c)), paperWhite, peakNits);
            float3 pqLegacy = postLinearNitsToPq(nitsLegacy);
            if (hasLookLens && lookGrain > 1e-3)
            {
                pqLegacy = postApplyFilmGrainDisplay(pqLegacy, p.xy, lookGrain * 0.65, lookGrainSeed);
            }
            return float4(pqLegacy, 1.0);
        }
        if (gTransfer == 5u)
        {
            float3 nitsDirect = postHdr10RollOffNits(c, paperWhite, peakNits);
            return float4(postLinearNitsToPq(nitsDirect), 1.0);
        }
        float3 exposedHdr = c * exposure;
        if (hasLookLens && lookVignette > 1e-3)
        {
            exposedHdr *= postEvalLensVignette(sampleUv, dstSz, lookVignette);
        }
#ifdef FIREDODO_ENABLE_COLOR_GRADE_LUT
        exposedHdr = postApplyLinearColorGrade(exposedHdr);
#endif
        float3 nits2020 = postHdrSharedToneCurve(exposedHdr, gTransfer, gTonemapMix, paperWhite, peakNits, lookProfile);
#ifdef FIREDODO_ENABLE_COLOR_GRADE_LUT
        nits2020 = postApplyColorLut3DHdr10Nits(nits2020, paperWhite, peakNits);
#endif
        float3 pqOut = postLinearNitsToPq(nits2020);
        if (hasLookLens && lookGrain > 1e-3)
        {
            pqOut = postApplyFilmGrainDisplay(pqOut, p.xy, lookGrain * 0.65, lookGrainSeed);
        }
        return float4(pqOut, 1.0);
    }
    if (gTransfer == 1u)
    {
        if (hasLookLens && lookVignette > 1e-3)
        {
            c *= postEvalLensVignette(sampleUv, dstSz, lookVignette);
        }
        if (hasLookLens && lookGrain > 1e-3)
        {
            c = postSrgbToLinear(postApplyFilmGrainDisplay(saturate(postLinearToSrgb(c)), p.xy, lookGrain, lookGrainSeed));
        }
        c = postLinearToSrgb(c);
        c = 1.0 - pow(max(1.0 - saturate(c), 0.0), max(gLegacyGamma, 0.01));
        return float4(saturate(c), 1.0);
    }
    if (gTransfer == 5u)
    {
        return float4(saturate(postLinearToSrgb(c)), 1.0);
    }
    float3 exposed = c * exposure;
    if (hasLookLens && lookVignette > 1e-3)
    {
        exposed *= postEvalLensVignette(sampleUv, dstSz, lookVignette);
    }
#ifdef FIREDODO_ENABLE_COLOR_GRADE_LUT
    exposed = postApplyLinearColorGrade(exposed);
#endif
    if (gTransfer == 6u)
    {
        c = lerp(exposed, postToneMapAgXLinear(exposed), saturate(gTonemapMix));
    }
    else if (gTransfer == 4u)
    {
        c = lerp(exposed, postToneMapACES_Hill(exposed), saturate(gTonemapMix));
    }
    else
    {
        c = lerp(exposed, postPbrNeutralToneMapping(exposed), saturate(gTonemapMix));
    }
    if (lookProfile > 0u)
    {
        c = postApplyLookToneAndGradeLinear(c, lookProfile);
    }
    float3 sdrOut = saturate(postLinearToSrgb(saturate(c)));
#ifdef FIREDODO_ENABLE_COLOR_GRADE_LUT
    sdrOut = postApplyColorLut3DSrgb(sdrOut);
#endif
    if (hasLookLens && lookGrain > 1e-3)
    {
        sdrOut = postApplyFilmGrainDisplay(sdrOut, p.xy, lookGrain, lookGrainSeed);
    }
    return float4(sdrOut, 1.0);
}

float4 PSDisplayCompositeMain(float4 p : SV_Position) : SV_Target
{
    int2 pixel = min(int2(p.xy), int2(max(gSourceSize, uint2(1u, 1u))) - 1);
    float4 hudless = tSource0.Load(int3(pixel, 0));
    float4 ui = tSource1.Load(int3(pixel, 0));
    float uiPeakRgb = max(ui.r, max(ui.g, ui.b));
    if (ui.a <= (0.5 / 255.0) && uiPeakRgb <= (0.5 / 255.0))
    {
        return float4(hudless.rgb, 1.0);
    }
    float invCov = saturate(1.0 - ui.a);
    if (gHdr10Mode != 0u)
    {
        float paperWhite = clamp(gHdrPaperWhiteNits, 80.0, 400.0);
        float3 sceneNits2020 = postPqToLinearNits(hudless.rgb);
        float3 uiPreLin709 = (ui.a <= (0.5 / 255.0))
            ? postSrgbToLinear(saturate(ui.rgb))
            : (postSrgbToLinear(saturate(ui.rgb / max(ui.a, 1.0 / 255.0))) * saturate(ui.a));
        float3 uiNits2020 = postRec709ToRec2020(uiPreLin709) * paperWhite;
        float3 outNits2020 = uiNits2020 + sceneNits2020 * invCov;
        return float4(postLinearNitsToPq(outNits2020), 1.0);
    }
    float3 outSdr = saturate(ui.rgb + hudless.rgb * invCov);
    return float4(outSdr, 1.0);
}
)";

            if (!mReduceLogLumCsPso || !mAdaptExposureCsPso)
            {
                const char* aeCsHlsl = firedodoGetComputeAutoExposureHlsl();
                if (!aeCsHlsl || aeCsHlsl[0] == '\0') return false;
                const std::size_t aeCsLen = std::strlen(aeCsHlsl);
                std::vector<std::uint8_t> reduceCs, adaptCs;
                if (!firedodoCompileD3D12HlslBytecode(
                        dev, "native_world_post_reduce_lum_cs_v2", aeCsHlsl, aeCsLen,
                        "CSReduceLogLuminanceMain", "cs", true, reduceCs) ||
                    !firedodoCompileD3D12HlslBytecode(
                        dev, "native_world_post_adapt_exp_cs_v2", aeCsHlsl, aeCsLen,
                        "CSAdaptExposure1x1Main", "cs", true, adaptCs))
                {
                    return false;
                }
                if (!mReduceLogLumCsPso)
                {
                    D3D12_COMPUTE_PIPELINE_STATE_DESC csDesc = {};
                    csDesc.pRootSignature = mComputeRootSig;
                    csDesc.CS = {reduceCs.data(), reduceCs.size()};
                    if (FAILED(::firedodoLoadOrCreateComputePso(
                            dev, L"post_reduce_log_lum_cs", csDesc, &mReduceLogLumCsPso)) || !mReduceLogLumCsPso)
                    {
                        return false;
                    }
                }
                if (!mAdaptExposureCsPso)
                {
                    D3D12_COMPUTE_PIPELINE_STATE_DESC csDesc = {};
                    csDesc.pRootSignature = mComputeRootSig;
                    csDesc.CS = {adaptCs.data(), adaptCs.size()};
                    if (FAILED(::firedodoLoadOrCreateComputePso(
                            dev, L"post_adapt_exposure_cs", csDesc, &mAdaptExposureCsPso)) || !mAdaptExposureCsPso)
                    {
                        return false;
                    }
                }
            }

            if (!mSurroundingsCollectPso || !mSurroundingsSpreadPso)
            {
                static const char kSurroundingsHlsl[] = R"(
// What the local exposure looks up (postLocalExposure): a bilateral grid, 64 x 36 cells over the picture with 32 steps of
// brightness each, half a stop apart. Every pixel says how far it wants to come up, because little light falls on it, or
// to go down, because it is very light itself. Only those that are about as light hear it: the wall of a dark room does
// not hear the window next to it.
//   x = what the pixels say (in stops), added up      y = how many they are, as a share of the cell
// The last layer is about the whole cell, whatever its brightness:
//   x = how far it wants to come up, on average       y = how far it wants to go down
static const uint3 kCells = uint3(64u, 36u, 33u);
static const uint kSteps = 32u;
static const float kDarkest = -12.0; // stops

cbuffer PostConstants : register(b0) // the first 16 numbers
{
    uint2 gSourceSize;
    uint  gTransfer;
    uint  gFlags;         // 1 = tExposure counts, 8 = tSurfaces shows this picture
    float gLegacyGamma;
    float gManualExposure;
    float2 gRest0;
    float gGreyInTheOpen; // what a grey card out in the open sends out under this sky, before the exposure
    float3 gRest1;
    float gLightPlaces;   // where they begin, in stops
    float3 gRest2;
};
Texture2D<float4>   tPicture     : register(t0);
Texture3D<float2>   tCollected   : register(t0);
Texture2D<float4>   tExposure    : register(t1);
Texture2D<float4>   tSurfaces    : register(t2); // their color, and in the last channel the marks (flags8 in the prepass)
RWTexture3D<float2> uCells       : register(u0);
SamplerState        sLinearClamp : register(s0);

groupshared int  sSaid[32];
groupshared uint sCount[32];
groupshared uint sUp;
groupshared uint sDown;

// Of three colors: half way from how light they look to the strongest one. Blue light is light, too.
float brightness(float3 rgb)
{
    return lerp(dot(rgb, float3(0.2126, 0.7152, 0.0722)), max(rgb.r, max(rgb.g, rgb.b)), 0.5);
}

// How far something lies beyond a limit, with a soft start: nothing up to a stop before it, all of it from a stop after.
float stopsBeyond(float stops)
{
    float t = clamp(stops + 1.0, 0.0, 2.0);
    return max(stops, 0.25 * t * t);
}

// How light the place is, in stops: as light as an ordinary grey surface would look there. Black clothes and dark skin in
// the light are not a dark place.
float placeLight(float own, float2 uv)
{
    if ((gFlags & 8u) == 0u) return own;
    uint2 size;
    tSurfaces.GetDimensions(size.x, size.y);
    float4 surface = tSurfaces.Load(int3(uv * float2(size), 0));
    uint marks = uint(surface.a * 255.0 + 0.5);
    // The sky and what is drawn at full brightness are not lit by the place, and have nothing to say about it.
    if ((marks & 1u) == 0u || (marks & 0xE2u) == 0xE0u) return 99.0;
    // A mirror shows other places, whatever its own color.
    if ((marks & 16u) != 0u) return own;
    return own + max(log2(0.19 / (brightness(pow(surface.rgb, 2.2)) + 0.01)), 0.0);
}

[numthreads(8, 8, 1)]
void CSSurroundingsCollect(uint3 cell : SV_GroupID, uint3 at : SV_GroupThreadID, uint index : SV_GroupIndex)
{
    if (index < kSteps)
    {
        sSaid[index] = 0;
        sCount[index] = 0u;
    }
    if (index == 0u)
    {
        sUp = 0u;
        sDown = 0u;
    }
    GroupMemoryBarrierWithGroupSync();

    float exposure = 1.0;
    float openCountry = gGreyInTheOpen;
    if (gTransfer != 1u && gTransfer != 5u)
    {
        float autoExp = ((gFlags & 1u) != 0u) ? tExposure.Load(int3(0, 0, 0)).r : 1.0;
        if (isnan(autoExp) || isinf(autoExp)) autoExp = 1.0;
        exposure = max(gManualExposure * autoExp, 0.0);
        // Eyes dazzled by the sky see the ground dark. That does not make the country a dark one.
        openCountry *= max(gManualExposure * max(autoExp, 1.0), 0.0);
    }
    // Dark is what is darker than the picture's middle grey, or than the open country under this sky: nights stay nights.
    const float darkPlaces = log2(clamp(openCountry, 1e-6, 0.18));
    // 16 x 16 points in the cell, four for each thread. Threads can only add up whole numbers.
    for (uint i = 0u; i < 4u; ++i)
    {
        float2 inCell = (float2(at.xy) + float2(float(i & 1u), float(i >> 1u)) * 0.5 + 0.25) / 8.0;
        float2 uv = (float2(cell.xy) + inCell) / float2(kCells.xy);
        float3 lit = tPicture.SampleLevel(sLinearClamp, uv, 0.0).rgb * exposure;
        float own = clamp(log2(max(brightness(max(lit, 0.0)), 1e-6)), kDarkest, 3.5);
        // Dim rooms come up nearly in full. The deeper the darkness, the less of it: black stays black.
        float up = 2.5 * (1.0 - exp(stopsBeyond(darkPlaces - placeLight(own, uv)) / -2.5));
        float down = stopsBeyond(own - gLightPlaces);
        InterlockedAdd(sUp, uint(up * 1024.0 + 0.5));
        InterlockedAdd(sDown, uint(down * 1024.0 + 0.5));
        // Shared between the two steps it lies between.
        float level = (own - kDarkest) * 2.0;
        uint low = min(uint(level), kSteps - 2u);
        int toHigh = int((level - float(low)) * 1024.0 + 0.5);
        int says = int(round((up - down) * 64.0));
        InterlockedAdd(sCount[low], uint(1024 - toHigh));
        InterlockedAdd(sSaid[low], says * (1024 - toHigh));
        InterlockedAdd(sCount[low + 1u], uint(toHigh));
        InterlockedAdd(sSaid[low + 1u], says * toHigh);
    }
    GroupMemoryBarrierWithGroupSync();

    if (index > kSteps) return;
    float2 sum = float2(float(sUp), float(sDown));
    if (index < kSteps)
    {
        sum = 0.0.xx;
        for (uint k = 0u; k < kSteps; ++k)
        {
            // Only what is as light as the step counts: a dark ceiling must not draw a light band on the wall below it, though
            // it is little darker. The others are heard faintly, so that no brightness is left without an answer.
            float apart = float(k) - float(index);
            float counts = (k == index) ? 1.0 : 0.003 * exp(-0.03 * apart * apart);
            sum += float2(float(sSaid[k]) / 64.0, float(sCount[k])) * counts;
        }
    }
    uCells[uint3(cell.xy, index)] = sum / (1024.0 * 256.0);
}

[numthreads(8, 8, 4)]
void CSSurroundingsSpread(uint3 id : SV_DispatchThreadID)
{
    if (any(id >= kCells)) return;
    // Two cells to each side. The last layer is the average of a fifth of the picture, read four cells at a time.
    const bool last = id.z == kSteps;
    const int reach = last ? 7 : 2;
    const float spread = last ? 6.5 : 1.25;
    float2 sum = 0.0.xx;
    float total = 0.0;
    for (int y = -reach; y <= reach; ++y)
    {
        for (int x = -reach; x <= reach; ++x)
        {
            float2 d = float2(float(x), float(y));
            if (last) d = d * 2.0 + 0.5;
            float w = exp(-0.5 * dot(d, d) / (spread * spread));
            sum += tCollected.SampleLevel(sLinearClamp, (float3(float2(id.xy) + d, float(id.z)) + 0.5) / float3(kCells), 0.0) * w;
            total += w;
        }
    }
    uCells[id] = sum / total;
}
)";
                std::vector<std::uint8_t> collectCs, spreadCs;
                const std::size_t surroundingsLen = sizeof(kSurroundingsHlsl) - 1u;
                if (!firedodoCompileD3D12HlslBytecode(
                        dev, "native_world_post_surroundings_collect_v1", kSurroundingsHlsl, surroundingsLen,
                        "CSSurroundingsCollect", "cs", true, collectCs) ||
                    !firedodoCompileD3D12HlslBytecode(
                        dev, "native_world_post_surroundings_spread_v1", kSurroundingsHlsl, surroundingsLen,
                        "CSSurroundingsSpread", "cs", true, spreadCs))
                {
                    return false;
                }
                D3D12_COMPUTE_PIPELINE_STATE_DESC csDesc = {};
                csDesc.pRootSignature = mComputeRootSig;
                csDesc.CS = {collectCs.data(), collectCs.size()};
                if (!mSurroundingsCollectPso &&
                    (FAILED(::firedodoLoadOrCreateComputePso(
                         dev, L"post_surroundings_collect_cs_v1", csDesc, &mSurroundingsCollectPso)) || !mSurroundingsCollectPso))
                {
                    return false;
                }
                csDesc.CS = {spreadCs.data(), spreadCs.size()};
                if (!mSurroundingsSpreadPso &&
                    (FAILED(::firedodoLoadOrCreateComputePso(
                         dev, L"post_surroundings_spread_cs_v1", csDesc, &mSurroundingsSpreadPso)) || !mSurroundingsSpreadPso))
                {
                    return false;
                }
            }

            if (!haveBloomPsos || !haveTonemapForFmt || !haveCompForFmt)
            {
                std::vector<std::uint8_t> postVs, tonemapPs, tonemapGradePs, compositePs, bloomPrefilterPs, bloomDownPs, bloomUpPs;
                const std::size_t postHlslLen = sizeof(kWorldPostHlsl) - 1u;
                std::string gradeHlsl;
                gradeHlsl.reserve(postHlslLen + 48u);
                gradeHlsl.append("#define FIREDODO_ENABLE_COLOR_GRADE_LUT 1\n");
                gradeHlsl.append(kWorldPostHlsl, postHlslLen);
                if (!firedodoCompileD3D12HlslBytecode(
                        dev, "native_world_post_vs_v4", kWorldPostHlsl, postHlslLen,
                        "VSPostFullScreen", "vs", true, postVs) ||
                    !firedodoCompileD3D12HlslBytecode(
                        dev, "native_world_post_tonemap_v10", kWorldPostHlsl, postHlslLen,
                        "PSWorldTonemap", "ps", true, tonemapPs) ||
                    !firedodoCompileD3D12HlslBytecode(
                        dev, "native_world_post_tonemap_lut_v3", gradeHlsl.c_str(), gradeHlsl.size(),
                        "PSWorldTonemap", "ps", true, tonemapGradePs) ||
                    !firedodoCompileD3D12HlslBytecode(
                        dev, "native_world_post_composite_v2", kWorldPostHlsl, postHlslLen,
                        "PSDisplayCompositeMain", "ps", true, compositePs) ||
                    !firedodoCompileD3D12HlslBytecode(
                        dev, "native_world_post_bloom_prefilter_v7", kWorldPostHlsl, postHlslLen,
                        "PSBloomPrefilterKaris", "ps", true, bloomPrefilterPs) ||
                    !firedodoCompileD3D12HlslBytecode(
                        dev, "native_world_post_bloom_down_v1", kWorldPostHlsl, postHlslLen,
                        "PSBloomDownsample13Tap", "ps", true, bloomDownPs) ||
                    !firedodoCompileD3D12HlslBytecode(
                        dev, "native_world_post_bloom_up_v1", kWorldPostHlsl, postHlslLen,
                        "PSBloomUpsampleTent9Tap", "ps", true, bloomUpPs))
                {
                    return false;
                }
                D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = {};
                desc.pRootSignature = mRootSig;
                desc.VS = {postVs.data(), postVs.size()};
                auto& rt0 = desc.BlendState.RenderTarget[0];
                rt0.SrcBlend = D3D12_BLEND_ONE;
                rt0.DestBlend = D3D12_BLEND_ZERO;
                rt0.BlendOp = D3D12_BLEND_OP_ADD;
                rt0.SrcBlendAlpha = D3D12_BLEND_ONE;
                rt0.DestBlendAlpha = D3D12_BLEND_ZERO;
                rt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                rt0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                desc.SampleMask = UINT_MAX;
                desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                desc.RasterizerState.DepthClipEnable = TRUE;
                desc.DepthStencilState.DepthEnable = FALSE;
                desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                desc.NumRenderTargets = 1u;
                desc.RTVFormats[0] = targetFormat;
                desc.DSVFormat = DXGI_FORMAT_UNKNOWN;
                desc.SampleDesc.Count = 1u;

                if (!mBloomPrefilterPso)
                {
                    desc.PS = {bloomPrefilterPs.data(), bloomPrefilterPs.size()};
                    desc.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
                    rt0.BlendEnable = FALSE;
                    rt0.DestBlend = D3D12_BLEND_ZERO;
                    if (FAILED(::firedodoLoadOrCreateGraphicsPso(
                            dev, L"post_bloom_prefilter_v5", desc, &mBloomPrefilterPso)) || !mBloomPrefilterPso)
                    {
                        return false;
                    }
                }
                if (!mBloomTemporalCsPso)
                {
                    static constexpr char kBloomTemporalHlsl[] = R"(
cbuffer BloomTemporalCb : register(b0)
{
    uint2 gSize;
    uint  gPad0;
    uint  gFlags;
    float gPad1;
    float gPad2;
    float gPad3;
    float gKeep;
    float4 gRest0;
    float4 gRest1;
};
Texture2D<float4>   tBloomCurr : register(t0);
RWTexture2D<float4> uBloomHist : register(u0);

[numthreads(8, 8, 1)]
void CSBloomTemporalStabilize(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= gSize.x || id.y >= gSize.y) return;
    float3 curr = tBloomCurr.Load(int3(id.xy, 0)).rgb;
    curr = (any(isnan(curr)) || any(isinf(curr))) ? 0.0.xxx : max(curr, 0.0);
    float keep = saturate(gKeep);
    float3 outRgb = curr;
    if (keep > 1e-4)
    {
        float3 prev = uBloomHist[id.xy].rgb;
        if (all(isfinite(prev)))
        {
            outRgb = lerp(curr, max(prev, 0.0), keep);
        }
    }
    uBloomHist[id.xy] = float4(min(outRgb, 64.0.xxx), 1.0);
}
)";
                    std::vector<std::uint8_t> bloomTemporalCs;
                    if (!firedodoCompileD3D12HlslBytecode(
                            dev, "native_world_post_bloom_temporal_cs_v1", kBloomTemporalHlsl, sizeof(kBloomTemporalHlsl) - 1u,
                            "CSBloomTemporalStabilize", "cs", true, bloomTemporalCs))
                    {
                        return false;
                    }
                    D3D12_COMPUTE_PIPELINE_STATE_DESC csDesc = {};
                    csDesc.pRootSignature = mComputeRootSig;
                    csDesc.CS = {bloomTemporalCs.data(), bloomTemporalCs.size()};
                    if (FAILED(::firedodoLoadOrCreateComputePso(
                            dev, L"post_bloom_temporal_cs_v1", csDesc, &mBloomTemporalCsPso)) || !mBloomTemporalCsPso)
                    {
                        return false;
                    }
                }
                if (!mBloomDownsamplePso)
                {
                    desc.PS = {bloomDownPs.data(), bloomDownPs.size()};
                    desc.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
                    rt0.BlendEnable = FALSE;
                    rt0.DestBlend = D3D12_BLEND_ZERO;
                    if (FAILED(::firedodoLoadOrCreateGraphicsPso(
                            dev, L"post_bloom_downsample", desc, &mBloomDownsamplePso)) || !mBloomDownsamplePso)
                    {
                        return false;
                    }
                }
                if (!mBloomUpsamplePso)
                {
                    desc.PS = {bloomUpPs.data(), bloomUpPs.size()};
                    desc.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
                    rt0.BlendEnable = TRUE;
                    rt0.SrcBlend = D3D12_BLEND_ONE;
                    rt0.DestBlend = D3D12_BLEND_ONE;
                    rt0.BlendOp = D3D12_BLEND_OP_ADD;
                    rt0.SrcBlendAlpha = D3D12_BLEND_ONE;
                    rt0.DestBlendAlpha = D3D12_BLEND_ZERO;
                    if (FAILED(::firedodoLoadOrCreateGraphicsPso(
                            dev, L"post_bloom_upsample", desc, &mBloomUpsamplePso)) || !mBloomUpsamplePso)
                    {
                        return false;
                    }
                    rt0.BlendEnable = FALSE;
                    rt0.DestBlend = D3D12_BLEND_ZERO;
                }

                if (wantHdr10Format)
                {
                    if (!mTonemapPsoHdr10)
                    {
                        desc.pRootSignature = mRootSig;
                        desc.PS = {tonemapPs.data(), tonemapPs.size()};
                        desc.RTVFormats[0] = DXGI_FORMAT_R10G10B10A2_UNORM;
                        if (FAILED(::firedodoLoadOrCreateGraphicsPso(
                                dev, L"post_tonemap_hdr10_v4", desc, &mTonemapPsoHdr10)) || !mTonemapPsoHdr10)
                        {
                            return false;
                        }
                    }
                    if (!mTonemapGradePsoHdr10)
                    {
                        desc.pRootSignature = mTonemapGradeRootSig;
                        desc.PS = {tonemapGradePs.data(), tonemapGradePs.size()};
                        desc.RTVFormats[0] = DXGI_FORMAT_R10G10B10A2_UNORM;
                        if (FAILED(::firedodoLoadOrCreateGraphicsPso(
                                dev, L"post_tonemap_grade_lut_hdr10_v1", desc, &mTonemapGradePsoHdr10)) || !mTonemapGradePsoHdr10)
                        {
                            return false;
                        }
                        desc.pRootSignature = mRootSig;
                    }
                    if (!mDisplayCompositePsoHdr10)
                    {
                        desc.PS = {compositePs.data(), compositePs.size()};
                        desc.RTVFormats[0] = DXGI_FORMAT_R10G10B10A2_UNORM;
                        if (FAILED(::firedodoLoadOrCreateGraphicsPso(
                                dev, L"post_display_composite_hdr10", desc, &mDisplayCompositePsoHdr10)) || !mDisplayCompositePsoHdr10)
                        {
                            return false;
                        }
                    }
                }
                else
                {
                    if (!mWorldTonemapPso)
                    {
                        desc.pRootSignature = mRootSig;
                        desc.PS = {tonemapPs.data(), tonemapPs.size()};
                        desc.RTVFormats[0] = targetFormat;
                        if (FAILED(::firedodoLoadOrCreateGraphicsPso(
                                dev, L"post_world_tonemap_sdr_v4", desc, &mWorldTonemapPso)) || !mWorldTonemapPso)
                        {
                            return false;
                        }
                        mTonemapFormat = targetFormat;
                    }
                    if (!mTonemapGradePsoSdr)
                    {
                        desc.pRootSignature = mTonemapGradeRootSig;
                        desc.PS = {tonemapGradePs.data(), tonemapGradePs.size()};
                        desc.RTVFormats[0] = targetFormat;
                        if (FAILED(::firedodoLoadOrCreateGraphicsPso(
                                dev, L"post_world_tonemap_grade_lut_sdr_v1", desc, &mTonemapGradePsoSdr)) || !mTonemapGradePsoSdr)
                        {
                            return false;
                        }
                        desc.pRootSignature = mRootSig;
                        mTonemapFormat = targetFormat;
                    }
                    if (!mDisplayCompositePsoSdr)
                    {
                        desc.PS = {compositePs.data(), compositePs.size()};
                        desc.RTVFormats[0] = targetFormat;
                        if (FAILED(::firedodoLoadOrCreateGraphicsPso(
                                dev, L"post_display_composite_sdr", desc, &mDisplayCompositePsoSdr)) || !mDisplayCompositePsoSdr)
                        {
                            return false;
                        }
                        mCompositeSdrFormat = targetFormat;
                    }
                }
            }

            if (!haveWaveCPsos)
            {
                static constexpr char kWorldPostWaveCHlsl[] = R"(
cbuffer WaveCPostCb : register(b0)
{
    uint2 gSrcSize;
    uint2 gDepthSize;
    float gFocusDistance;
    float gFocalLengthMm;
    float gFNumber;
    float gMaxCoCPixels;
    float gFovYRadians;
    float gNearZ;
    float gFarZ;
    uint  gReverseZ;
    uint  gFsaaMode;
    uint  gHdr10Mode;
    float gHdrPaperWhiteNits;
    float gCasSharpness;
    float4 gWaveCPad1;
    float4 gWaveCPad2;
};

Texture2D<float4> tSource0 : register(t0);
Texture2D<float4> tSource1 : register(t1);
Texture2D<float4> tSource2 : register(t2);
SamplerState sLinearClamp : register(s0);

float4 VSPostWaveCFullScreen(uint vid : SV_VertexID) : SV_Position
{
    float2 uv = float2((vid << 1) & 2, vid & 2);
    return float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
}

float linearizeWaveCDepth(float rawDepth)
{
    float n = max(gNearZ, 0.01);
    float f = max(gFarZ, n + 1.0);
    float dStd = (gReverseZ != 0u) ? saturate(1.0 - rawDepth) : saturate(rawDepth);
    return (n * f) / max(f - dStd * (f - n), 1e-5);
}

float computeSignedCoCPixels(float zEye)
{
    float focusDist = max(gFocusDistance, 0.05);
    float focalM = clamp(gFocalLengthMm, 1.0, 1000.0) * 0.001;
    float fNum = clamp(gFNumber, 0.5, 128.0);
    float halfFov = 0.5 * clamp(gFovYRadians, 0.08, 2.8);
    float pxScale = 0.5 * float(max(gSrcSize.y, 1u)) / max(tan(halfFov), 0.04);
    float denomFocus = max(focusDist - focalM, 0.05);
    float coc = (focalM / (fNum * denomFocus)) * ((zEye - focusDist) / max(zEye, 0.05)) * pxScale;
    return clamp(coc, -gMaxCoCPixels, gMaxCoCPixels);
}

float loadWaveCLinearDepthAtUv(float2 uv)
{
    int2 dMax = int2(max(gDepthSize, uint2(1u, 1u))) - 1;
    int2 dPix = clamp(int2(saturate(uv) * float2(max(gDepthSize, uint2(1u, 1u)))), int2(0, 0), dMax);
    return linearizeWaveCDepth(tSource1.Load(int3(dPix, 0)).r);
}

float4 PSDofBokehGather(float4 p : SV_Position) : SV_Target
{
    float2 invSrc = 1.0 / float2(max(gSrcSize, uint2(1u, 1u)));
    float2 uv = p.xy * invSrc;
    float centerZ = 0.0;
    bool haveCenterZ = false;
    // Weather Phase 6: Depth- and horizon-gated daytime Heat Haze shimmer (gWaveCPad1.x = strength, .y = timeSec)
    // Strictly protects foreground avatars/objects (< 14m) and UI, gently shimmering distant sunlit ground/horizon.
    if (gWaveCPad1.x > 0.01)
    {
        centerZ = loadWaveCLinearDepthAtUv(uv);
        haveCenterZ = true;
        float distGate = smoothstep(14.0, 52.0, centerZ) * (1.0 - smoothstep(280.0, 440.0, centerZ));
        float vertGate = smoothstep(0.18, 0.52, uv.y) * (1.0 - smoothstep(0.92, 1.0, uv.y));
        float hazeW = gWaveCPad1.x * distGate * vertGate;
        if (hazeW > 0.004)
        {
            float tH = gWaveCPad1.y;
            float w1 = sin(uv.x * 58.0 + uv.y * 19.0 + tH * 4.2) * cos(uv.y * 46.0 + tH * 5.8);
            float w2 = sin(uv.x * 112.0 - uv.y * 34.0 + tH * 6.9 + w1 * 1.4);
            float2 uvOff = float2((w1 * 0.60 + w2 * 0.40) * 0.0018, w2 * 0.00095) * hazeW;
            float2 candUv = clamp(uv + uvOff, invSrc * 0.5, 1.0 - invSrc * 0.5);
            // Foreground depth guard: never refract a nearby avatar/foreground silhouette into the background
            if (loadWaveCLinearDepthAtUv(candUv) >= 12.0)
            {
                uv = candUv;
            }
        }
    }
    float4 centerHdr = tSource0.SampleLevel(sLinearClamp, uv, 0.0);
    float3 centerRgb = (any(isnan(centerHdr.rgb)) || any(isinf(centerHdr.rgb))) ? 0.0.xxx : max(centerHdr.rgb, 0.0);
    if (gMaxCoCPixels <= 0.1)
    {
        return float4(centerRgb, 1.0);
    }

    if (!haveCenterZ)
    {
        centerZ = loadWaveCLinearDepthAtUv(uv);
    }
    float centerCoC = computeSignedCoCPixels(centerZ);
    float maxFgCoC = max(-centerCoC, 0.0);
    const float2 kDilateDirs[4] = {
        float2( 1.0,  0.0), float2(-1.0,  0.0),
        float2( 0.0,  1.0), float2( 0.0, -1.0)
    };
    float dilateStepPx = max(gMaxCoCPixels * 0.5, 2.0);
    [unroll]
    for (int d = 0; d < 4; ++d)
    {
        float dZ = loadWaveCLinearDepthAtUv(uv + kDilateDirs[d] * dilateStepPx * invSrc);
        float dCoC = computeSignedCoCPixels(dZ);
        if (dZ < centerZ)
        {
            maxFgCoC = max(maxFgCoC, -dCoC);
        }
    }

    float gatherRadiusPx = max(abs(centerCoC), maxFgCoC);
    if (gatherRadiusPx < 0.55)
    {
        return float4(centerRgb, 1.0);
    }

    // 24-tap Golden-Angle Poisson disc HDR bokeh gather with scatter-as-gather bilateral CoC weights
    float rotHash = frac(52.9829189 * frac(dot(floor(p.xy), float2(0.06711056, 0.00583715)))) * 6.2831853;
    float3 accumRgb = centerRgb;
    float accumW = 1.0;

    [unroll]
    for (int i = 0; i < 24; ++i)
    {
        float rNorm = sqrt((float(i) + 0.5) / 24.0);
        float theta = float(i) * 2.39996323 + rotHash;
        float2 diskOffset = float2(cos(theta), sin(theta)) * (rNorm * gatherRadiusPx);
        float tapDistPx = rNorm * gatherRadiusPx;
        float2 tapUv = clamp(uv + diskOffset * invSrc, invSrc * 0.5, 1.0 - invSrc * 0.5);

        float3 tapHdr = tSource0.SampleLevel(sLinearClamp, tapUv, 0.0).rgb;
        if (any(isnan(tapHdr)) || any(isinf(tapHdr))) continue;
        tapHdr = max(tapHdr, 0.0);

        float tapZ = loadWaveCLinearDepthAtUv(tapUv);
        float tapCoC = computeSignedCoCPixels(tapZ);
        float tapAbsCoC = abs(tapCoC);

        // Foreground bokeh blurs over background; sharp foreground never bleeds into blurry background!
        float bgWeight = saturate(min(abs(centerCoC), tapAbsCoC) - tapDistPx + 1.0);
        float fgWeight = (tapZ < centerZ - 0.08 && tapCoC < -0.5)
            ? saturate((-tapCoC) - tapDistPx + 1.0)
            : 0.0;
        float sampleWeight = max(bgWeight, fgWeight);
        // Gentle Karis-like firefly stabilization that preserves specular bokeh discs
        float luma = dot(tapHdr, float3(0.2126, 0.7152, 0.0722));
        float highlightPreserve = 1.0 / (1.0 + max(luma - 8.0, 0.0) * 0.05);
        float w = sampleWeight * highlightPreserve;
        accumRgb += tapHdr * w;
        accumW += w;
    }

    float3 outRgb = accumRgb / max(accumW, 1e-4);
    float blendT = saturate((gatherRadiusPx - 0.5) * 1.5);
    return float4(lerp(centerRgb, outRgb, blendT), 1.0);
}

float fxaaPerceptualLuma(float3 c)
{
    // Works directly on sRGB SDR [0..1] AND ST.2084 PQ HDR10 [0..1] (both already perceptually encoded!)
    return dot(saturate(c), float3(0.299, 0.587, 0.114));
}

float4 PSWorldFxaaSmaa(float4 p : SV_Position) : SV_Target
{
    float2 rcpFrame = 1.0 / float2(max(gSrcSize, uint2(1u, 1u)));
    float2 uv = p.xy * rcpFrame;

    float4 rgbyM = tSource0.SampleLevel(sLinearClamp, uv, 0.0);
    float2 finalUv = uv;
    float3 aaRgb = rgbyM.rgb;
    if (gFsaaMode > 0u)
    {
        float lumaM  = fxaaPerceptualLuma(rgbyM.rgb);
        float lumaN  = fxaaPerceptualLuma(tSource0.SampleLevel(sLinearClamp, uv + float2( 0.0, -rcpFrame.y), 0.0).rgb);
        float lumaS  = fxaaPerceptualLuma(tSource0.SampleLevel(sLinearClamp, uv + float2( 0.0,  rcpFrame.y), 0.0).rgb);
        float lumaW  = fxaaPerceptualLuma(tSource0.SampleLevel(sLinearClamp, uv + float2(-rcpFrame.x,  0.0), 0.0).rgb);
        float lumaE  = fxaaPerceptualLuma(tSource0.SampleLevel(sLinearClamp, uv + float2( rcpFrame.x,  0.0), 0.0).rgb);

        float rangeMin = min(lumaM, min(min(lumaN, lumaS), min(lumaW, lumaE)));
        float rangeMax = max(lumaM, max(max(lumaN, lumaS), max(lumaW, lumaE)));
        float range = rangeMax - rangeMin;
        float edgeThresh = (gFsaaMode >= 2u) ? max(0.055, rangeMax * 0.166) : max(0.0312, rangeMax * 0.125);
        if (range >= edgeThresh)
        {
            float lumaNW = fxaaPerceptualLuma(tSource0.SampleLevel(sLinearClamp, uv + float2(-rcpFrame.x, -rcpFrame.y), 0.0).rgb);
            float lumaNE = fxaaPerceptualLuma(tSource0.SampleLevel(sLinearClamp, uv + float2( rcpFrame.x, -rcpFrame.y), 0.0).rgb);
            float lumaSW = fxaaPerceptualLuma(tSource0.SampleLevel(sLinearClamp, uv + float2(-rcpFrame.x,  rcpFrame.y), 0.0).rgb);
            float lumaSE = fxaaPerceptualLuma(tSource0.SampleLevel(sLinearClamp, uv + float2( rcpFrame.x,  rcpFrame.y), 0.0).rgb);

            float lumaNS = lumaN + lumaS;
            float lumaWE = lumaW + lumaE;
            float lumaNWSW = lumaNW + lumaSW;
            float lumaNESE = lumaNE + lumaSE;
            float lumaNWNE = lumaNW + lumaNE;
            float lumaSWSE = lumaSW + lumaSE;

            float edgeHorz = abs(-2.0 * lumaW + lumaNWSW) + abs(-2.0 * lumaM + lumaNS) * 2.0 + abs(-2.0 * lumaE + lumaNESE);
            float edgeVert = abs(-2.0 * lumaN + lumaNWNE) + abs(-2.0 * lumaM + lumaWE) * 2.0 + abs(-2.0 * lumaS + lumaSWSE);
            bool horzSpan = (edgeHorz >= edgeVert);

            float luma1 = horzSpan ? lumaN : lumaW;
            float luma2 = horzSpan ? lumaS : lumaE;
            float grad1 = abs(luma1 - lumaM);
            float grad2 = abs(luma2 - lumaM);
            bool is1Steepest = (grad1 >= grad2);
            float gradScaled = 0.25 * max(grad1, grad2);

            float stepLen = horzSpan ? rcpFrame.y : rcpFrame.x;
            float lumaLocalAvg = 0.5 * ((is1Steepest ? luma1 : luma2) + lumaM);
            if (is1Steepest) stepLen = -stepLen;

            float2 curUv = uv;
            if (horzSpan) curUv.y += stepLen * 0.5;
            else          curUv.x += stepLen * 0.5;

            // 12-step FXAA 3.11 Quality / SMAA morphological edge search
            float2 edgeStep = horzSpan ? float2(rcpFrame.x, 0.0) : float2(0.0, rcpFrame.y);
            float2 uv1 = curUv - edgeStep;
            float2 uv2 = curUv + edgeStep;
            float lumaEnd1 = fxaaPerceptualLuma(tSource0.SampleLevel(sLinearClamp, uv1, 0.0).rgb) - lumaLocalAvg;
            float lumaEnd2 = fxaaPerceptualLuma(tSource0.SampleLevel(sLinearClamp, uv2, 0.0).rgb) - lumaLocalAvg;
            bool reached1 = (abs(lumaEnd1) >= gradScaled);
            bool reached2 = (abs(lumaEnd2) >= gradScaled);

            const float kQualitySteps[11] = {1.0, 1.0, 1.0, 1.0, 1.5, 2.0, 2.0, 2.0, 2.0, 4.0, 8.0};
            [unroll]
            for (int s = 0; s < 11; ++s)
            {
                if (!reached1)
                {
                    uv1 -= edgeStep * kQualitySteps[s];
                    lumaEnd1 = fxaaPerceptualLuma(tSource0.SampleLevel(sLinearClamp, uv1, 0.0).rgb) - lumaLocalAvg;
                    reached1 = (abs(lumaEnd1) >= gradScaled);
                }
                if (!reached2)
                {
                    uv2 += edgeStep * kQualitySteps[s];
                    lumaEnd2 = fxaaPerceptualLuma(tSource0.SampleLevel(sLinearClamp, uv2, 0.0).rgb) - lumaLocalAvg;
                    reached2 = (abs(lumaEnd2) >= gradScaled);
                }
            }

            float dist1 = horzSpan ? (uv.x - uv1.x) : (uv.y - uv1.y);
            float dist2 = horzSpan ? (uv2.x - uv.x) : (uv2.y - uv.y);
            bool isDir1 = (dist1 < dist2);
            float distFinal = min(dist1, dist2);
            float edgeLength = max(dist1 + dist2, 1e-5);
            float pixelOffset = -distFinal / edgeLength + 0.5;

            bool isLumaMSmaller = (lumaM < lumaLocalAvg);
            bool correctVar = (((isDir1 ? lumaEnd1 : lumaEnd2) < 0.0) != isLumaMSmaller);
            float finalOffset = correctVar ? pixelOffset : 0.0;

            float lumaAvg = (1.0 / 12.0) * (2.0 * (lumaNS + lumaWE) + lumaNWSW + lumaNESE);
            float subpixOffset1 = saturate(abs(lumaAvg - lumaM) / max(range, 1e-5));
            float subpixOffset2 = (-2.0 * subpixOffset1 + 3.0) * subpixOffset1 * subpixOffset1;
            float subpixStrength = (gFsaaMode >= 2u) ? 0.20 : 0.75;
            float subpixFinal = subpixOffset2 * subpixOffset2 * subpixStrength;
            finalOffset = max(finalOffset, subpixFinal);

            if (horzSpan) finalUv.y += finalOffset * stepLen;
            else          finalUv.x += finalOffset * stepLen;

            aaRgb = tSource0.SampleLevel(sLinearClamp, finalUv, 0.0).rgb;
        }
    }

    if (gCasSharpness > 0.001)
    {
        float3 b = tSource0.SampleLevel(sLinearClamp, uv + float2(0.0, -rcpFrame.y), 0.0).rgb;
        float3 d = tSource0.SampleLevel(sLinearClamp, uv + float2(-rcpFrame.x, 0.0), 0.0).rgb;
        float3 f = tSource0.SampleLevel(sLinearClamp, uv + float2(rcpFrame.x, 0.0), 0.0).rgb;
        float3 h = tSource0.SampleLevel(sLinearClamp, uv + float2(0.0, rcpFrame.y), 0.0).rgb;
        float3 e = aaRgb;
        float3 minRgb = min(min(min(b, d), min(f, h)), e);
        float3 maxRgb = max(max(max(b, d), max(f, h)), e);
        float3 rcpM = 1.0 / max(maxRgb, 1e-5);
        float3 amp = sqrt(saturate(min(minRgb, 2.0 - maxRgb) * rcpM));
        float peak = -1.0 / lerp(8.0, 5.0, saturate(gCasSharpness));
        float3 w = amp * peak;
        aaRgb = saturate((b * w + d * w + f * w + h * w + e) / max(1.0 + 4.0 * w, 1e-4));
    }
    return float4(aaRgb, rgbyM.a);
}
)";
                std::vector<std::uint8_t> waveCVs, dofPs, fxaaPs;
                const std::size_t waveCHlslLen = sizeof(kWorldPostWaveCHlsl) - 1u;
                if (!firedodoCompileD3D12HlslBytecode(
                        dev, "native_world_post_wavec_vs_v1", kWorldPostWaveCHlsl, waveCHlslLen,
                        "VSPostWaveCFullScreen", "vs", true, waveCVs) ||
                    !firedodoCompileD3D12HlslBytecode(
                        dev, "native_world_post_dof_bokeh_v2", kWorldPostWaveCHlsl, waveCHlslLen,
                        "PSDofBokehGather", "ps", true, dofPs) ||
                    !firedodoCompileD3D12HlslBytecode(
                        dev, "native_world_post_fxaa_smaa_v2", kWorldPostWaveCHlsl, waveCHlslLen,
                        "PSWorldFxaaSmaa", "ps", true, fxaaPs))
                {
                    return false;
                }

                D3D12_GRAPHICS_PIPELINE_STATE_DESC wDesc = {};
                wDesc.pRootSignature = mRootSig;
                wDesc.VS = {waveCVs.data(), waveCVs.size()};
                auto& wrt0 = wDesc.BlendState.RenderTarget[0];
                wrt0.BlendEnable = FALSE;
                wrt0.SrcBlend = D3D12_BLEND_ONE;
                wrt0.DestBlend = D3D12_BLEND_ZERO;
                wrt0.BlendOp = D3D12_BLEND_OP_ADD;
                wrt0.SrcBlendAlpha = D3D12_BLEND_ONE;
                wrt0.DestBlendAlpha = D3D12_BLEND_ZERO;
                wrt0.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                wrt0.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                wDesc.SampleMask = UINT_MAX;
                wDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                wDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                wDesc.RasterizerState.DepthClipEnable = TRUE;
                wDesc.DepthStencilState.DepthEnable = FALSE;
                wDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                wDesc.NumRenderTargets = 1u;
                wDesc.DSVFormat = DXGI_FORMAT_UNKNOWN;
                wDesc.SampleDesc.Count = 1u;

                if (!mDofBokehPso)
                {
                    wDesc.PS = {dofPs.data(), dofPs.size()};
                    wDesc.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
                    if (FAILED(::firedodoLoadOrCreateGraphicsPso(
                            dev, L"post_dof_bokeh", wDesc, &mDofBokehPso)) || !mDofBokehPso)
                    {
                        return false;
                    }
                }
                if (wantHdr10Format)
                {
                    if (!mFxaaPsoHdr10)
                    {
                        wDesc.PS = {fxaaPs.data(), fxaaPs.size()};
                        wDesc.RTVFormats[0] = DXGI_FORMAT_R10G10B10A2_UNORM;
                        if (FAILED(::firedodoLoadOrCreateGraphicsPso(
                                dev, L"post_fxaa_hdr10", wDesc, &mFxaaPsoHdr10)) || !mFxaaPsoHdr10)
                        {
                            return false;
                        }
                    }
                }
                else
                {
                    if (!mWorldFxaaPso)
                    {
                        wDesc.PS = {fxaaPs.data(), fxaaPs.size()};
                        wDesc.RTVFormats[0] = targetFormat;
                        if (FAILED(::firedodoLoadOrCreateGraphicsPso(
                                dev, L"post_fxaa_sdr", wDesc, &mWorldFxaaPso)) || !mWorldFxaaPso)
                        {
                            return false;
                        }
                        mFxaaFormat = targetFormat;
                    }
                }
            }

            D3D12_HEAP_PROPERTIES defaultHeap = {};
            defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defaultHeap.CreationNodeMask = 1u;
            defaultHeap.VisibleNodeMask = 1u;

            if (!mTileLumBuffer)
            {
                D3D12_RESOURCE_DESC bufDesc = {};
                bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                bufDesc.Width = static_cast<UINT64>(kDefaultMaxTiles) * sizeof(float);
                bufDesc.Height = 1u;
                bufDesc.DepthOrArraySize = 1;
                bufDesc.MipLevels = 1;
                bufDesc.Format = DXGI_FORMAT_UNKNOWN;
                bufDesc.SampleDesc.Count = 1u;
                bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                bufDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                if (FAILED(dev->CreateCommittedResource(
                        &defaultHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
                        D3D12_RESOURCE_STATE_COMMON, nullptr,
                        __uuidof(ID3D12Resource), reinterpret_cast<void**>(&mTileLumBuffer))) || !mTileLumBuffer)
                {
                    return false;
                }
                (void)mTileLumBuffer->SetName(L"Firedodo_PostTileLumBuf");
                mTileLumCapTiles = kDefaultMaxTiles;
                mTileLumInUavState = false;
                ++mPersistentTargetsVersion;
                mSlotSyncedVersion.fill(0u);
            }

            for (U32 i = 0u; i < 2u; ++i)
            {
                if (!mExposureHistoryTex[i])
                {
                    D3D12_RESOURCE_DESC expDesc = {};
                    expDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                    expDesc.Width = 1u;
                    expDesc.Height = 1u;
                    expDesc.DepthOrArraySize = 1;
                    expDesc.MipLevels = 1;
                    expDesc.Format = DXGI_FORMAT_R32_FLOAT;
                    expDesc.SampleDesc.Count = 1u;
                    expDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                    if (FAILED(dev->CreateCommittedResource(
                            &defaultHeap, D3D12_HEAP_FLAG_NONE, &expDesc,
                            D3D12_RESOURCE_STATE_COMMON,
                            nullptr,
                            __uuidof(ID3D12Resource), reinterpret_cast<void**>(&mExposureHistoryTex[i]))) || !mExposureHistoryTex[i])
                    {
                        return false;
                    }
                    (void)mExposureHistoryTex[i]->SetName(
                        (i == 0u) ? L"Firedodo_PostExposureHistoryTex0" : L"Firedodo_PostExposureHistoryTex1");
                    ++mPersistentTargetsVersion;
                    mSlotSyncedVersion.fill(0u);
                }
            }

            for (U32 i = 0u; i < 2u; ++i)
            {
                if (!mSurroundingsTex[i])
                {
                    D3D12_RESOURCE_DESC cellDesc = {};
                    cellDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE3D;
                    cellDesc.Width = kSurroundingsWidth;
                    cellDesc.Height = kSurroundingsHeight;
                    cellDesc.DepthOrArraySize = static_cast<UINT16>(kSurroundingsLayers);
                    cellDesc.MipLevels = 1;
                    cellDesc.Format = DXGI_FORMAT_R16G16_FLOAT;
                    cellDesc.SampleDesc.Count = 1u;
                    cellDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                    if (FAILED(dev->CreateCommittedResource(
                            &defaultHeap, D3D12_HEAP_FLAG_NONE, &cellDesc,
                            D3D12_RESOURCE_STATE_COMMON,
                            nullptr,
                            __uuidof(ID3D12Resource), reinterpret_cast<void**>(&mSurroundingsTex[i]))) || !mSurroundingsTex[i])
                    {
                        return false;
                    }
                    (void)mSurroundingsTex[i]->SetName(
                        (i == 0u) ? L"Firedodo_PostSurroundingsCollected" : L"Firedodo_PostSurroundingsSpread");
                    mHasSurroundings = false;
                    ++mPersistentTargetsVersion;
                    mSlotSyncedVersion.fill(0u);
                }
            }

            if (!mBloomRtvHeap)
            {
                D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc = {};
                rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
                rtvHeapDesc.NumDescriptors = kTotalPostRtvCount;
                rtvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
                if (FAILED(dev->CreateDescriptorHeap(
                        &rtvHeapDesc, __uuidof(ID3D12DescriptorHeap), reinterpret_cast<void**>(&mBloomRtvHeap))) || !mBloomRtvHeap)
                {
                    return false;
                }
                (void)mBloomRtvHeap->SetName(L"Firedodo_PostBloomRtvHeap");
                mBloomRtvStride = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            }
            return true;
        }

        bool ensureSlotPersistentDescriptors(ID3D12Device* dev, U32 slotIdx) noexcept
        {
            const auto& st = nativeCutoverState();
            if (!dev || !st.directPresentSrvHeap || st.directPresentSrvDescriptorSize == 0u ||
                !mTileLumBuffer || mTileLumCapTiles == 0u ||
                !mExposureHistoryTex[0] || !mExposureHistoryTex[1] ||
                !mSurroundingsTex[0] || !mSurroundingsTex[1])
            {
                return false;
            }
            const U32 sIdx = slotIdx % 3u;
            if (mSyncedSrvHeap != st.directPresentSrvHeap)
            {
                mSyncedSrvHeap = st.directPresentSrvHeap;
                mSlotSyncedVersion.fill(0u);
                mBoundSceneTex = {nullptr, nullptr, nullptr};
                mBoundDepthTex = {nullptr, nullptr, nullptr};
                mBoundGlowMaskTex = {nullptr, nullptr, nullptr};
                mBoundCompHudlessTex = {nullptr, nullptr, nullptr};
                mBoundCompHudlessFmt = {DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN};
                mBoundCompUiTex = {nullptr, nullptr, nullptr};
            }
            if (mSlotSyncedVersion[sIdx] == mPersistentTargetsVersion)
            {
                return true;
            }

            writeTileLumDescriptors(dev, sIdx);

            for (U32 i = 0u; i < 2u; ++i)
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
                srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
                srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srvDesc.Texture2D.MostDetailedMip = 0u;
                srvDesc.Texture2D.MipLevels = 1u;
                dev->CreateShaderResourceView(mExposureHistoryTex[i], &srvDesc, srvCpuHandle(sIdx, kExpSrvSlot0 + i));

                D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
                uavDesc.Format = DXGI_FORMAT_R32_FLOAT;
                uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                uavDesc.Texture2D.MipSlice = 0u;
                dev->CreateUnorderedAccessView(mExposureHistoryTex[i], nullptr, &uavDesc, srvCpuHandle(sIdx, kExpUavSlot0 + i));

                D3D12_SHADER_RESOURCE_VIEW_DESC cellSrvDesc = {};
                cellSrvDesc.Format = DXGI_FORMAT_R16G16_FLOAT;
                cellSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
                cellSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                cellSrvDesc.Texture3D.MipLevels = 1u;
                dev->CreateShaderResourceView(mSurroundingsTex[i], &cellSrvDesc, srvCpuHandle(sIdx, kSurroundingsSrvBase + i));

                D3D12_UNORDERED_ACCESS_VIEW_DESC cellUavDesc = {};
                cellUavDesc.Format = DXGI_FORMAT_R16G16_FLOAT;
                cellUavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
                cellUavDesc.Texture3D.WSize = kSurroundingsLayers;
                dev->CreateUnorderedAccessView(
                    mSurroundingsTex[i], nullptr, &cellUavDesc, srvCpuHandle(sIdx, kSurroundingsUavBase + i));
            }

            D3D12_SHADER_RESOURCE_VIEW_DESC hdrSrvDesc = {};
            hdrSrvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            hdrSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            hdrSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            hdrSrvDesc.Texture2D.MipLevels = 1u;
            dev->CreateShaderResourceView(nullptr, &hdrSrvDesc, srvCpuHandle(sIdx, kBlackFallbackSrvSlot));
            const auto& ng = nextGenState();
            for (U32 bm = 0u; bm < kBloomMipCount; ++bm)
            {
                const auto bloomSlot = static_cast<firedodo_d3d12_render_graph::RgTransientSlot>(
                    static_cast<U32>(firedodo_d3d12_render_graph::RgTransientSlot::PostBloomMip0) + bm);
                ID3D12Resource* liveBloom = ng.directTransientPool.resolveResourceIfGeneration(bloomSlot, mBloomMipGen[bm]);
                if (!liveBloom)
                {
                    mBloomMipTex[bm] = nullptr;
                    mBloomMipGen[bm] = 0u;
                }
                dev->CreateShaderResourceView(liveBloom, &hdrSrvDesc, srvCpuHandle(sIdx, kBloomMipSrvBase + bm));
            }
            ID3D12Resource* liveDof = ng.directTransientPool.resolveResourceIfGeneration(
                firedodo_d3d12_render_graph::RgTransientSlot::PostDofHdr, mDofHdrGen);
            if (!liveDof)
            {
                mDofHdrTex = nullptr;
                mDofHdrGen = 0u;
            }
            dev->CreateShaderResourceView(liveDof, &hdrSrvDesc, srvCpuHandle(sIdx, kDofHdrSrvSlot));

            ID3D12Resource* liveAa = ng.directTransientPool.resolveResourceIfGeneration(
                firedodo_d3d12_render_graph::RgTransientSlot::PostAaTemp, mAaTempGen);
            if (!liveAa)
            {
                mAaTempTex = nullptr;
                mAaTempGen = 0u;
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC aaSrvDesc = {};
            aaSrvDesc.Format = (liveAa && mAaTempFormat != DXGI_FORMAT_UNKNOWN) ? mAaTempFormat : DXGI_FORMAT_R8G8B8A8_UNORM;
            aaSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            aaSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            aaSrvDesc.Texture2D.MipLevels = 1u;
            dev->CreateShaderResourceView(liveAa, &aaSrvDesc, srvCpuHandle(sIdx, kAaTempSrvSlot));

            D3D12_SHADER_RESOURCE_VIEW_DESC lutSrvDesc = {};
            lutSrvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            lutSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
            lutSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            lutSrvDesc.Texture3D.MostDetailedMip = 0u;
            lutSrvDesc.Texture3D.MipLevels = 1u;
            dev->CreateShaderResourceView(mColorLutTex, &lutSrvDesc, srvCpuHandle(sIdx, kColorLutSrvSlot));

            D3D12_UNORDERED_ACCESS_VIEW_DESC bloomHistUav = {};
            bloomHistUav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            bloomHistUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            bloomHistUav.Texture2D.MipSlice = 0u;
            dev->CreateUnorderedAccessView(mBloomHistTex, nullptr, &bloomHistUav, srvCpuHandle(sIdx, kBloomHistUavSlot));

            if (mSlotSyncedVersion[sIdx] == 0u)
            {
                dev->CreateShaderResourceView(nullptr, &hdrSrvDesc, srvCpuHandle(sIdx, kSceneSrvBase + sIdx));
                D3D12_SHADER_RESOURCE_VIEW_DESC rgbaNull = {};
                rgbaNull.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                rgbaNull.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                rgbaNull.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                rgbaNull.Texture2D.MipLevels = 1u;
                dev->CreateShaderResourceView(nullptr, &rgbaNull, srvCpuHandle(sIdx, kCompHudlessSrvBase + sIdx));
                dev->CreateShaderResourceView(nullptr, &rgbaNull, srvCpuHandle(sIdx, kCompUiLayerSrvBase + sIdx));
                dev->CreateShaderResourceView(nullptr, &rgbaNull, srvCpuHandle(sIdx, kSurfacesSrvSlot));
                D3D12_SHADER_RESOURCE_VIEW_DESC depthNull = {};
                depthNull.Format = DXGI_FORMAT_R32_FLOAT;
                depthNull.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                depthNull.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                depthNull.Texture2D.MipLevels = 1u;
                dev->CreateShaderResourceView(nullptr, &depthNull, srvCpuHandle(sIdx, kDofDepthSrvBase + sIdx));
                dev->CreateShaderResourceView(nullptr, &hdrSrvDesc, srvCpuHandle(sIdx, kGlowMaskSrvBase + sIdx));
            }

            mSlotSyncedVersion[sIdx] = mPersistentTargetsVersion;
            return true;
        }

        bool ensureDofTarget(ID3D12Device* dev, U32 slotIdx, U32 w, U32 h) noexcept
        {
            auto& st = nativeCutoverState();
            auto& ng = nextGenState();
            if (!dev || !st.directPresentSrvHeap || !mBloomRtvHeap || w == 0u || h == 0u) return false;

            D3D12_CLEAR_VALUE clearVal = {};
            clearVal.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;

            D3D12_RESOURCE_DESC desc = {};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width = w;
            desc.Height = h;
            desc.DepthOrArraySize = 1;
            desc.MipLevels = 1;
            desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            desc.SampleDesc.Count = 1u;
            desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

            RgDeferReleaseCtx deferCtx{&st, st.directPresentFenceValue + 1u};
            firedodo_d3d12_render_graph::RgDeferReleaseFn deferFn =
                (st.directPresentDevice == dev && st.directPresentFence != nullptr)
                    ? rgDeferReleaseToQueue
                    : nullptr;
            ID3D12Resource* newTex = ng.directTransientPool.ensureDynamicSlot(
                dev,
                firedodo_d3d12_render_graph::RgTransientSlot::PostDofHdr,
                desc,
                &clearVal,
                firedodoWorldPostIsTransientAliasingEnabled(),
                deferFn,
                &deferCtx);
            if (!newTex)
            {
                return false;
            }
            const U64 curGen = ng.directTransientPool.getResourceGeneration(
                firedodo_d3d12_render_graph::RgTransientSlot::PostDofHdr);
            if (mDofHdrTex == newTex && mDofHdrGen == curGen && mDofWidth == w && mDofHeight == h) return true;

            mDofHdrTex = newTex;
            mDofHdrGen = curGen;
            mDofWidth = w;
            mDofHeight = h;

            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Texture2D.MipLevels = 1u;
            dev->CreateShaderResourceView(newTex, &srvDesc, srvCpuHandle(slotIdx, kDofHdrSrvSlot));

            D3D12_RENDER_TARGET_VIEW_DESC rtvDesc = {};
            rtvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            rtvDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
            dev->CreateRenderTargetView(newTex, &rtvDesc, bloomRtvCpuHandle(kDofRtvSlot));
            const U64 prevVer = mPersistentTargetsVersion;
            ++mPersistentTargetsVersion;
            if (mSlotSyncedVersion[slotIdx % 3u] == prevVer)
            {
                mSlotSyncedVersion[slotIdx % 3u] = mPersistentTargetsVersion;
            }
            return true;
        }

        bool ensureAaTempTarget(ID3D12Device* dev, U32 slotIdx, U32 w, U32 h, DXGI_FORMAT fmt) noexcept
        {
            auto& st = nativeCutoverState();
            auto& ng = nextGenState();
            if (!dev || !st.directPresentSrvHeap || !mBloomRtvHeap || w == 0u || h == 0u || fmt == DXGI_FORMAT_UNKNOWN) return false;

            D3D12_CLEAR_VALUE clearVal = {};
            clearVal.Format = fmt;

            D3D12_RESOURCE_DESC desc = {};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width = w;
            desc.Height = h;
            desc.DepthOrArraySize = 1;
            desc.MipLevels = 1;
            desc.Format = fmt;
            desc.SampleDesc.Count = 1u;
            desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

            RgDeferReleaseCtx deferCtx{&st, st.directPresentFenceValue + 1u};
            firedodo_d3d12_render_graph::RgDeferReleaseFn deferFn =
                (st.directPresentDevice == dev && st.directPresentFence != nullptr)
                    ? rgDeferReleaseToQueue
                    : nullptr;
            ID3D12Resource* newTex = ng.directTransientPool.ensureDynamicSlot(
                dev,
                firedodo_d3d12_render_graph::RgTransientSlot::PostAaTemp,
                desc,
                &clearVal,
                firedodoWorldPostIsTransientAliasingEnabled(),
                deferFn,
                &deferCtx);
            if (!newTex)
            {
                return false;
            }
            const U64 curGen = ng.directTransientPool.getResourceGeneration(
                firedodo_d3d12_render_graph::RgTransientSlot::PostAaTemp);
            if (mAaTempTex == newTex && mAaTempGen == curGen && mAaTempWidth == w && mAaTempHeight == h && mAaTempFormat == fmt) return true;

            mAaTempTex = newTex;
            mAaTempGen = curGen;
            mAaTempWidth = w;
            mAaTempHeight = h;
            mAaTempFormat = fmt;

            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Format = fmt;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Texture2D.MipLevels = 1u;
            dev->CreateShaderResourceView(newTex, &srvDesc, srvCpuHandle(slotIdx, kAaTempSrvSlot));

            D3D12_RENDER_TARGET_VIEW_DESC rtvDesc = {};
            rtvDesc.Format = fmt;
            rtvDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
            dev->CreateRenderTargetView(newTex, &rtvDesc, bloomRtvCpuHandle(kAaTempRtvSlot));
            const U64 prevVer = mPersistentTargetsVersion;
            ++mPersistentTargetsVersion;
            if (mSlotSyncedVersion[slotIdx % 3u] == prevVer)
            {
                mSlotSyncedVersion[slotIdx % 3u] = mPersistentTargetsVersion;
            }
            return true;
        }

        bool ensureBloomTargets(ID3D12Device* dev, U32 slotIdx, U32 baseW, U32 baseH) noexcept
        {
            auto& st = nativeCutoverState();
            auto& ng = nextGenState();
            if (!dev || !st.directPresentSrvHeap || !mBloomRtvHeap || baseW == 0u || baseH == 0u) return false;

            D3D12_CLEAR_VALUE clearVal = {};
            clearVal.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;

            RgDeferReleaseCtx deferCtx{&st, st.directPresentFenceValue + 1u};
            firedodo_d3d12_render_graph::RgDeferReleaseFn deferFn =
                (st.directPresentDevice == dev && st.directPresentFence != nullptr)
                    ? rgDeferReleaseToQueue
                    : nullptr;

            bool anyChanged = (mBloomBaseW != baseW || mBloomBaseH != baseH);
            U32 curW = baseW;
            U32 curH = baseH;
            for (U32 m = 0u; m < kBloomMipCount; ++m)
            {
                curW = std::max<U32>(1u, curW >> 1u);
                curH = std::max<U32>(1u, curH >> 1u);

                D3D12_RESOURCE_DESC desc = {};
                desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                desc.Width = curW;
                desc.Height = curH;
                desc.DepthOrArraySize = 1;
                desc.MipLevels = 1;
                desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                desc.SampleDesc.Count = 1u;
                desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

                const auto bloomSlot = static_cast<firedodo_d3d12_render_graph::RgTransientSlot>(
                    static_cast<U32>(firedodo_d3d12_render_graph::RgTransientSlot::PostBloomMip0) + m);
                ID3D12Resource* newTex = ng.directTransientPool.ensureDynamicSlot(
                    dev,
                    bloomSlot,
                    desc,
                    &clearVal,
                    firedodoWorldPostIsTransientAliasingEnabled(),
                    deferFn,
                    &deferCtx);
                if (!newTex)
                {
                    return false;
                }
                const U64 curGen = ng.directTransientPool.getResourceGeneration(bloomSlot);
                if (mBloomMipTex[m] != newTex || mBloomMipGen[m] != curGen || mBloomMipWidths[m] != curW || mBloomMipHeights[m] != curH)
                {
                    mBloomMipTex[m] = newTex;
                    mBloomMipGen[m] = curGen;
                    mBloomMipWidths[m] = curW;
                    mBloomMipHeights[m] = curH;

                    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
                    srvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    srvDesc.Texture2D.MostDetailedMip = 0u;
                    srvDesc.Texture2D.MipLevels = 1u;
                    dev->CreateShaderResourceView(newTex, &srvDesc, srvCpuHandle(slotIdx, kBloomMipSrvBase + m));

                    D3D12_RENDER_TARGET_VIEW_DESC rtvDesc = {};
                    rtvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                    rtvDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
                    dev->CreateRenderTargetView(newTex, &rtvDesc, bloomRtvCpuHandle(m));
                    anyChanged = true;
                }
            }
            if (anyChanged)
            {
                mBloomBaseW = baseW;
                mBloomBaseH = baseH;
                const U64 prevVer = mPersistentTargetsVersion;
                ++mPersistentTargetsVersion;
                if (mSlotSyncedVersion[slotIdx % 3u] == prevVer)
                {
                    mSlotSyncedVersion[slotIdx % 3u] = mPersistentTargetsVersion;
                }
            }
            return true;
        }

        bool ensureBloomHistTarget(ID3D12Device* dev, U32 slotIdx, U32 w, U32 h) noexcept
        {
            auto& st = nativeCutoverState();
            if (!dev || !st.directPresentSrvHeap || w == 0u || h == 0u) return false;
            if (mBloomHistTex && mBloomHistW == w && mBloomHistH == h) return true;

            D3D12_HEAP_PROPERTIES defaultHeap = {};
            defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defaultHeap.CreationNodeMask = 1u;
            defaultHeap.VisibleNodeMask = 1u;
            D3D12_RESOURCE_DESC desc = {};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width = w;
            desc.Height = h;
            desc.DepthOrArraySize = 1;
            desc.MipLevels = 1;
            desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            desc.SampleDesc.Count = 1u;
            desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

            ID3D12Resource* newTex = nullptr;
            if (FAILED(dev->CreateCommittedResource(
                    &defaultHeap, D3D12_HEAP_FLAG_NONE, &desc,
                    D3D12_RESOURCE_STATE_COMMON, nullptr,
                    __uuidof(ID3D12Resource), reinterpret_cast<void**>(&newTex))) || !newTex)
            {
                return false;
            }
            (void)newTex->SetName(L"Firedodo_PostBloomTemporalHist");
            if (mBloomHistTex)
            {
                const U64 oldBytes = static_cast<U64>(mBloomHistW) * mBloomHistH * 8u;
                try
                {
                    st.deferredReleaseQueue.push_back(
                        {mBloomHistTex, st.directPresentFenceValue + 1u, oldBytes});
                }
                catch (...)
                {
                    mBloomHistTex->Release();
                }
            }
            mBloomHistTex = newTex;
            mBloomHistW = w;
            mBloomHistH = h;
            mHasBloomHist = false;
            D3D12_UNORDERED_ACCESS_VIEW_DESC bloomHistUav = {};
            bloomHistUav.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            bloomHistUav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            bloomHistUav.Texture2D.MipSlice = 0u;
            dev->CreateUnorderedAccessView(mBloomHistTex, nullptr, &bloomHistUav, srvCpuHandle(slotIdx % 3u, kBloomHistUavSlot));
            const U64 prevVer = mPersistentTargetsVersion;
            ++mPersistentTargetsVersion;
            if (mSlotSyncedVersion[slotIdx % 3u] == prevVer)
            {
                mSlotSyncedVersion[slotIdx % 3u] = mPersistentTargetsVersion;
            }
            return true;
        }

        bool record(
            ID3D12Device* dev,
            ID3D12GraphicsCommandList* cmdList,
            U32 slot,
            U32 width,
            U32 height,
            ID3D12Resource* worldHdrTex,
            DXGI_FORMAT displayFormat,
            D3D12_CPU_DESCRIPTOR_HANDLE displayRtv,
            const CutoverDisplayAndExposurePolicy& rawPolicy,
            bool policyReady,
            bool hdr10Active,
            float hdrPaperWhiteNits,
            float hdrPeakNits,
            float hdrMaxFullFrameNits,
            D3D12FramePerfStats& perf,
            U32 srcWidth = 0u,
            U32 srcHeight = 0u,
            ID3D12Resource* worldDepthTex = nullptr,
            U32 depthWidth = 0u,
            U32 depthHeight = 0u,
            float nearZ = 0.1f,
            float farZ = 512.0f,
            bool reverseZ = false,
            bool dlssEvaluatedThisFrame = false,
            ID3D12Resource* glowMaskSourceTex = nullptr,
            ID3D12Resource* surfacesTex = nullptr) noexcept
        {
            mPendingCommit = false;
            if (!dev || !cmdList || !worldHdrTex || width == 0u || height == 0u) return false;
            if (!ensureInitialized(dev, displayFormat)) return false;

            const U32 slotIdx = slot % 3u;
            if (!ensureSlotPersistentDescriptors(dev, slotIdx)) return false;

            const U32 effSrcW = (srcWidth > 0u) ? srcWidth : width;
            const U32 effSrcH = (srcHeight > 0u) ? srcHeight : height;
            const U32 effDepthW = (depthWidth > 0u) ? depthWidth : effSrcW;
            const U32 effDepthH = (depthHeight > 0u) ? depthHeight : effSrcH;

            const U32 sceneSrvIdx = kSceneSrvBase + slotIdx;
            if (mBoundSceneTex[slotIdx] != worldHdrTex)
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC sceneSrv = {};
                sceneSrv.Format = worldHdrTex->GetDesc().Format;
                sceneSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                sceneSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                sceneSrv.Texture2D.MostDetailedMip = 0u;
                sceneSrv.Texture2D.MipLevels = 1u;
                dev->CreateShaderResourceView(worldHdrTex, &sceneSrv, srvCpuHandle(slotIdx, sceneSrvIdx));
                mBoundSceneTex[slotIdx] = worldHdrTex;
            }

            CutoverDisplayAndExposurePolicy policy = rawPolicy;
            if (!policyReady)
            {
                policy = {};
                policy.transfer = 0u;
                policy.manualExposure = 1.0f;
                policy.tonemapMix = 1.0f;
                policy.dynamicExposureEnabled = false;
                policy.useSkySettings = false;
                policy.exposureMin = 1.0f;
                policy.exposureMax = 1.0f;
            }

            if (policy.noPost)
            {
                if (!policy.legacy && policy.transfer != 1u)
                {
                    policy.transfer = 5u;
                }
                policy.manualExposure = 1.0f;
                policy.tonemapMix = 0.0f;
                policy.dynamicExposureEnabled = false;
                policy.useSkySettings = false;
                policy.bloomEnabled = false;
                policy.bloomIntensity = 0.0f;
                policy.dofEnabled = false;
                policy.fsaaMode = 0u;
            }

            const bool runExposurePass = !policy.noPost &&
                (policy.transfer == 0u || policy.transfer == 4u || policy.transfer == 6u) &&
                (policy.dynamicExposureEnabled || policy.useSkySettings);
            const bool useLastExposure = runExposurePass && policy.dynamicExposureEnabled &&
                mHasHistory && (policy.epoch == mLastEpoch);
            // Freeze live adapted exposure during Snapshot Tool capture (including multi-pass PT
            // and multi-tile high-res snapshots) so brightness matches the live viewport 1:1 with
            // zero exposure drift or tile-to-tile seams — even if a mid-snapshot epoch update occurs.
            const bool freezeSnapshotExposure =
                runExposurePass && policy.dynamicExposureEnabled &&
                mHasHistory && firedodoCoreActiveIsSnapshot();
            const bool runExposureCompute = runExposurePass && !freezeSnapshotExposure;
            const bool wantBloom = !policy.noPost && policy.bloomEnabled && (policy.bloomIntensity > 1e-5f);
            const bool wantHeatHaze = !policy.noPost &&
                (policy.weatherHeatHazeStrength > 0.01f) && (worldDepthTex != nullptr) && (mDofBokehPso != nullptr);
            const bool wantDof = (!policy.noPost && policy.dofEnabled &&
                (policy.dofMaxCoCPixels > 0.1f) && (worldDepthTex != nullptr) && (mDofBokehPso != nullptr)) ||
                wantHeatHaze;

            // A large snapshot is taken in tiles. They look their surroundings up in the last whole picture, at their
            // place in it, so that they fit together. Skip on legacy non-HDR skies (transfer==1) and raw passthrough (5).
            const bool isPartOfPicture = policy.localExposurePart[2] < 0.999f;
            const bool wantLocalExposure = policy.localExposure > 1e-3f && policy.transfer != 1u && policy.transfer != 5u;
            const bool collectSurroundings = wantLocalExposure && !isPartOfPicture;
            const bool useLocalExposure = collectSurroundings || (wantLocalExposure && mHasSurroundings);
            const bool surfacesKnown = collectSurroundings && surfacesTex != nullptr;
            if (surfacesKnown)
            {
                // Bound anew for every picture: the prepass may have made the texture again.
                D3D12_SHADER_RESOURCE_VIEW_DESC surfacesSrv = {};
                surfacesSrv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                surfacesSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                surfacesSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                surfacesSrv.Texture2D.MipLevels = 1u;
                dev->CreateShaderResourceView(surfacesTex, &surfacesSrv, srvCpuHandle(slotIdx, kSurfacesSrvSlot));
            }

            const firedodo_color_lut::ColorGradeSnapshot colorGrade =
                firedodo_color_lut::consumeColorGradeSnapshot();
            const bool colorLutWanted =
                !policy.noPost && (policy.transfer != 1u && policy.transfer != 5u) && colorGrade.hasActiveLut();
            bool colorLutReady = false;
            if (colorLutWanted && colorGrade.lut)
            {
                colorLutReady = ensureColorLutUploaded(dev, cmdList, slotIdx, *colorGrade.lut, colorGrade.lutRevision);
            }
            const bool useColorGradeOrLut =
                !policy.noPost &&
                (policy.transfer != 1u && policy.transfer != 5u) &&
                (colorGrade.hasActiveColorGrade() || colorLutReady);

            const U32 groupsX = std::max<U32>(1u, (effSrcW + 15u) >> 4u);
            const U32 groupsY = std::max<U32>(1u, (effSrcH + 15u) >> 4u);
            const U32 tileCount = groupsX * groupsY;

            if (runExposurePass && tileCount > mTileLumCapTiles)
            {
                const U32 grownTiles = std::max<U32>(tileCount, mTileLumCapTiles * 2u);
                D3D12_HEAP_PROPERTIES defaultHeap = {};
                defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
                defaultHeap.CreationNodeMask = 1u;
                defaultHeap.VisibleNodeMask = 1u;
                D3D12_RESOURCE_DESC bufDesc = {};
                bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                bufDesc.Width = static_cast<UINT64>(grownTiles) * sizeof(float);
                bufDesc.Height = 1u;
                bufDesc.DepthOrArraySize = 1;
                bufDesc.MipLevels = 1;
                bufDesc.Format = DXGI_FORMAT_UNKNOWN;
                bufDesc.SampleDesc.Count = 1u;
                bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                bufDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                ID3D12Resource* grownBuf = nullptr;
                if (FAILED(dev->CreateCommittedResource(
                        &defaultHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
                        D3D12_RESOURCE_STATE_COMMON, nullptr,
                        __uuidof(ID3D12Resource), reinterpret_cast<void**>(&grownBuf))) || !grownBuf)
                {
                    return false;
                }
                (void)grownBuf->SetName(L"Firedodo_PostTileLumBuf");
                if (mTileLumBuffer)
                {
                    auto& st = nativeCutoverState();
                    try
                    {
                        st.deferredReleaseQueue.push_back(
                            {mTileLumBuffer,
                             st.directPresentFenceValue + 1u,
                             static_cast<U64>(mTileLumCapTiles) * sizeof(float)});
                    }
                    catch (...)
                    {
                        mTileLumBuffer->Release();
                    }
                }
                mTileLumBuffer = grownBuf;
                mTileLumCapTiles = grownTiles;
                mTileLumInUavState = false;
                writeTileLumDescriptors(dev, slotIdx);
                const U64 prevVer = mPersistentTargetsVersion;
                ++mPersistentTargetsVersion;
                if (mSlotSyncedVersion[slotIdx] == prevVer)
                {
                    mSlotSyncedVersion[slotIdx] = mPersistentTargetsVersion;
                }
            }

            const bool useHdr10Pso = hdr10Active && (displayFormat == DXGI_FORMAT_R10G10B10A2_UNORM);
            PostConstants cb{};
            cb.sourceWidth = effSrcW;
            cb.sourceHeight = effSrcH;
            cb.transfer = policy.transfer;
            cb.flags = (runExposurePass ? 1u : 0u) |
                       (useLastExposure ? 2u : 0u) |
                       (policy.cinematicEyeAdaptation ? 4u : 0u);
            cb.legacyGamma = policy.legacyGamma;
            cb.manualExposure = policy.manualExposure;
            cb.tonemapMix = policy.tonemapMix;
            cb.coefficient = policy.exposureCoefficient;
            cb.exposureMin = policy.exposureMin;
            cb.exposureMax = policy.exposureMax;
            cb.diffuseScale = policy.diffuseLuminanceScale;
            cb.speedError = policy.speedError;
            cb.speedTarget = policy.speedTarget;
            cb.dtSeconds = policy.frameDeltaSeconds;
            cb.tileCount = tileCount;
            cb.groupsX = groupsX;
            cb.hdr10Mode = useHdr10Pso ? 1u : 0u;
            cb.hdrPaperWhiteNits = hdrPaperWhiteNits;
            cb.hdrPeakNits = hdrPeakNits;
            cb.hdrMaxFullFrameNits = hdrMaxFullFrameNits;

            constexpr D3D12_RESOURCE_STATES kShaderReadBoth =
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            (void)kShaderReadBoth;

            const bool ebActive = firedodoWorldPostIsEnhancedBarriersActive(dev);
            const bool readyDof = wantDof && ensureDofTarget(dev, slotIdx, effSrcW, effSrcH);
            const bool expUsesDepth = runExposureCompute && (worldDepthTex != nullptr);
            const bool needDepthSrv = (readyDof || expUsesDepth) && (worldDepthTex != nullptr);
            if (needDepthSrv)
            {
                const U32 depthSrvIdx = kDofDepthSrvBase + slotIdx;
                if (mBoundDepthTex[slotIdx] != worldDepthTex)
                {
                    D3D12_SHADER_RESOURCE_VIEW_DESC depthSrv = {};
                    depthSrv.Format = DXGI_FORMAT_R32_FLOAT;
                    depthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                    depthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    depthSrv.Texture2D.MipLevels = 1u;
                    dev->CreateShaderResourceView(worldDepthTex, &depthSrv, srvCpuHandle(slotIdx, depthSrvIdx));
                    mBoundDepthTex[slotIdx] = worldDepthTex;
                }
            }
            const bool readyBloom = wantBloom && mBloomPrefilterPso && mBloomDownsamplePso && mBloomUpsamplePso &&
                ensureBloomTargets(dev, slotIdx, effSrcW, effSrcH);
            const bool isSnapshotFrame = firedodoCoreActiveIsSnapshot();
            const bool runBloomTemporal = readyBloom && !isSnapshotFrame &&
                (mBloomTemporalCsPso != nullptr) &&
                ensureBloomHistTarget(dev, slotIdx, mBloomMipWidths[0], mBloomMipHeights[0]);
            float bloomTemporalKeep = 0.0f;
            if (runBloomTemporal && mHasBloomHist)
            {
                auto& ngBloom = nextGenState();
                if (ngBloom.hasPrevCameraHistory && ngBloom.exportedCameraCutReset == 0u)
                {
                    float maxMatDelta = 0.0f;
                    for (U32 mi = 0u; mi < 16u; ++mi)
                    {
                        const float expected = ((mi % 5u) == 0u) ? 1.0f : 0.0f;
                        const float mv = ngBloom.exportedClipToPrevClip[mi];
                        if (!std::isfinite(mv)) { maxMatDelta = 1.0f; break; }
                        maxMatDelta = std::max(maxMatDelta, std::fabs(mv - expected));
                    }
                    const float camTrans = std::sqrt(
                        ngBloom.prevCameraDelta[0] * ngBloom.prevCameraDelta[0] +
                        ngBloom.prevCameraDelta[1] * ngBloom.prevCameraDelta[1] +
                        ngBloom.prevCameraDelta[2] * ngBloom.prevCameraDelta[2]);
                    const float motion = std::max(maxMatDelta / 0.0030f, camTrans / 0.025f);
                    const float calm = std::clamp(1.0f - (motion - 0.12f) / 0.88f, 0.0f, 1.0f);
                    bloomTemporalKeep = 0.76f * calm;
                }
            }
            const bool hasGlowMaskChannel = readyBloom && (glowMaskSourceTex != nullptr);
            const bool separateGlowMaskTex = hasGlowMaskChannel && (glowMaskSourceTex != worldHdrTex);
            const U32 glowMaskSrvIdx = separateGlowMaskTex ? (kGlowMaskSrvBase + slotIdx) : sceneSrvIdx;
            if (separateGlowMaskTex && mBoundGlowMaskTex[slotIdx] != glowMaskSourceTex)
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC glowSrv = {};
                glowSrv.Format = glowMaskSourceTex->GetDesc().Format;
                glowSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                glowSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                glowSrv.Texture2D.MostDetailedMip = 0u;
                glowSrv.Texture2D.MipLevels = 1u;
                dev->CreateShaderResourceView(glowMaskSourceTex, &glowSrv, srvCpuHandle(slotIdx, glowMaskSrvIdx));
                mBoundGlowMaskTex[slotIdx] = glowMaskSourceTex;
            }

            ID3D12PipelineState* fxaaPso = useHdr10Pso ? mFxaaPsoHdr10 : mWorldFxaaPso;
            const U32 appliedFsaaMode = !dlssEvaluatedThisFrame ? std::min<U32>(policy.fsaaMode, 2u) : 0u;
            const float appliedCasSharpness = std::clamp(policy.casSharpness, 0.0f, 1.0f);
            const bool runFxaaSmaa = !policy.noPost &&
                ((appliedFsaaMode > 0u) || (appliedCasSharpness > 1e-3f)) &&
                (fxaaPso != nullptr) &&
                ensureAaTempTarget(dev, slotIdx, width, height, displayFormat);

            const U32 curParity = mWriteParity & 1u;
            const U32 prevParity = 1u - curParity;
            const U32 activeSceneSrvIdx = readyDof ? kDofHdrSrvSlot : sceneSrvIdx;
            const U32 activeExpSrvIdx = runExposurePass
                ? (kExpSrvSlot0 + (freezeSnapshotExposure ? prevParity : curParity))
                : kExpSrvSlot0;
            const float appliedBloomIntensity = readyBloom ? std::clamp(policy.bloomIntensity, 0.0f, 4.0f) : 0.0f;
            const U32 bloomPassesRecorded = readyBloom ? (1u + (kBloomMipCount - 1u) * 2u) : 0u;

            struct PostGraphCtx
            {
                NativeD3D12WorldPostEngineImpl* self = nullptr;
                ID3D12Device* dev = nullptr;
                D3D12FramePerfStats* perf = nullptr;
                PostConstants cb{};
                CutoverDisplayAndExposurePolicy policy{};
                D3D12_CPU_DESCRIPTOR_HANDLE displayRtv{};
                ID3D12PipelineState* fxaaPso = nullptr;
                U32 slotIdx = 0u;
                U32 width = 0u;
                U32 height = 0u;
                U32 effSrcW = 0u;
                U32 effSrcH = 0u;
                U32 effDepthW = 0u;
                U32 effDepthH = 0u;
                U32 groupsX = 1u;
                U32 groupsY = 1u;
                U32 activeSceneSrvIdx = 0u;
                U32 rawSceneSrvIdx = 0u;
                U32 glowMaskSrvIdx = 0u;
                U32 activeExpSrvIdx = 0u;
                U32 curParity = 0u;
                U32 prevParity = 1u;
                U32 appliedFsaaMode = 0u;
                float appliedCasSharpness = 0.0f;
                float appliedBloomIntensity = 0.0f;
                float nearZ = 0.1f;
                float farZ = 512.0f;
                float hdrPaperWhiteNits = 200.0f;
                bool reverseZ = false;
                bool useHdr10Pso = false;
                bool ebActive = false;
                bool dofRan = false;
                bool bloomRan = false;
                bool hasGlowMaskChannel = false;
                bool separateGlowMaskTex = false;
                bool runBloomTemporal = false;
                float bloomTemporalKeep = 0.0f;
                bool runExposurePass = false;
                bool expUsesDepth = false;
                bool runFxaaSmaa = false;
                bool useLocalExposure = false;
                bool surfacesKnown = false;
                bool useColorGradeOrLut = false;
                bool colorLutReady = false;
                firedodo_color_lut::ColorGradeSnapshot colorGrade{};
            };

            PostGraphCtx postCtx{};
            postCtx.self = this;
            postCtx.dev = dev;
            postCtx.perf = &perf;
            postCtx.cb = cb;
            postCtx.policy = policy;
            postCtx.displayRtv = displayRtv;
            postCtx.fxaaPso = fxaaPso;
            postCtx.slotIdx = slotIdx;
            postCtx.width = width;
            postCtx.height = height;
            postCtx.effSrcW = effSrcW;
            postCtx.effSrcH = effSrcH;
            postCtx.effDepthW = effDepthW;
            postCtx.effDepthH = effDepthH;
            postCtx.groupsX = groupsX;
            postCtx.groupsY = groupsY;
            postCtx.activeSceneSrvIdx = activeSceneSrvIdx;
            postCtx.rawSceneSrvIdx = sceneSrvIdx;
            postCtx.glowMaskSrvIdx = glowMaskSrvIdx;
            postCtx.activeExpSrvIdx = activeExpSrvIdx;
            postCtx.curParity = curParity;
            postCtx.prevParity = prevParity;
            postCtx.appliedFsaaMode = appliedFsaaMode;
            postCtx.appliedCasSharpness = appliedCasSharpness;
            postCtx.appliedBloomIntensity = appliedBloomIntensity;
            postCtx.nearZ = nearZ;
            postCtx.farZ = farZ;
            postCtx.hdrPaperWhiteNits = hdrPaperWhiteNits;
            postCtx.reverseZ = reverseZ;
            postCtx.useHdr10Pso = useHdr10Pso;
            postCtx.ebActive = ebActive;
            postCtx.dofRan = readyDof;
            postCtx.bloomRan = readyBloom;
            postCtx.hasGlowMaskChannel = hasGlowMaskChannel;
            postCtx.separateGlowMaskTex = separateGlowMaskTex;
            postCtx.runBloomTemporal = runBloomTemporal;
            postCtx.bloomTemporalKeep = bloomTemporalKeep;
            postCtx.runExposurePass = runExposurePass;
            postCtx.expUsesDepth = expUsesDepth;
            postCtx.runFxaaSmaa = runFxaaSmaa;
            postCtx.useLocalExposure = useLocalExposure;
            postCtx.surfacesKnown = surfacesKnown;
            postCtx.useColorGradeOrLut = useColorGradeOrLut;
            postCtx.colorLutReady = colorLutReady;
            postCtx.colorGrade = colorGrade;

            // Legacy-to-Enhanced boundary: ensure worldHdrTex / worldDepthTex / glowMaskSourceTex enter RenderGraph at COMMON.
            if (ebActive)
            {
                D3D12_RESOURCE_BARRIER enterBars[3] = {};
                U32 enterN = 0u;
                enterBars[enterN].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                enterBars[enterN].Transition = {
                    worldHdrTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COMMON};
                ++enterN;
                if (needDepthSrv && worldDepthTex)
                {
                    enterBars[enterN].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    enterBars[enterN].Transition = {
                        worldDepthTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_COMMON};
                    ++enterN;
                }
                if (separateGlowMaskTex)
                {
                    enterBars[enterN].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    enterBars[enterN].Transition = {
                        glowMaskSourceTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COMMON};
                    ++enterN;
                }
                cmdList->ResourceBarrier(enterN, enterBars);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += enterN;
            }

            using namespace firedodo_d3d12_render_graph;
            auto& ng = nextGenState();
            auto& rg = ng.frameRenderGraph;
            rg.reset();

            RgResourceDesc hdrDesc{};
            hdrDesc.name = "PostWorldHdr";
            hdrDesc.resource = worldHdrTex;
            hdrDesc.sizeBytes = static_cast<std::uint64_t>(effSrcW) * effSrcH * 8u;
            hdrDesc.initialAccess = ebActive ? RgResourceAccess::Common : RgResourceAccess::RenderTarget;
            hdrDesc.finalAccess = hdrDesc.initialAccess;
            hdrDesc.isPersistentHistory = true;
            hdrDesc.isAliasEligible = false;
            const std::uint32_t rgWorldHdr = rg.declareResource(hdrDesc);

            std::uint32_t rgGlowMask = UINT32_MAX;
            if (separateGlowMaskTex)
            {
                RgResourceDesc glowDesc{};
                glowDesc.name = "PostGlowMaskHdr";
                glowDesc.resource = glowMaskSourceTex;
                glowDesc.sizeBytes = static_cast<std::uint64_t>(effDepthW) * effDepthH * 8u;
                glowDesc.initialAccess = ebActive ? RgResourceAccess::Common : RgResourceAccess::RenderTarget;
                glowDesc.finalAccess = glowDesc.initialAccess;
                glowDesc.isPersistentHistory = true;
                glowDesc.isAliasEligible = false;
                rgGlowMask = rg.declareResource(glowDesc);
            }

            std::uint32_t rgWorldDepth = UINT32_MAX;
            if (needDepthSrv && worldDepthTex)
            {
                RgResourceDesc depthDesc{};
                depthDesc.name = "PostWorldDepth";
                depthDesc.resource = worldDepthTex;
                depthDesc.sizeBytes = static_cast<std::uint64_t>(effDepthW) * effDepthH * 4u;
                depthDesc.initialAccess = ebActive ? RgResourceAccess::Common : RgResourceAccess::DepthWrite;
                depthDesc.finalAccess = depthDesc.initialAccess;
                depthDesc.isPersistentHistory = true;
                depthDesc.isAliasEligible = false;
                rgWorldDepth = rg.declareResource(depthDesc);
            }

            std::uint32_t rgTileLum = UINT32_MAX;
            if (runExposurePass && mTileLumBuffer)
            {
                RgResourceDesc lumDesc{};
                lumDesc.name = "PostTileLum";
                lumDesc.resource = mTileLumBuffer;
                lumDesc.kind = RgResourceKind::Buffer;
                lumDesc.sizeBytes = static_cast<std::uint64_t>(mTileLumCapTiles) * sizeof(float);
                lumDesc.initialAccess = RgResourceAccess::Common;
                lumDesc.finalAccess = RgResourceAccess::Common;
                lumDesc.isPersistentHistory = true;
                lumDesc.isAliasEligible = false;
                rgTileLum = rg.declareResource(lumDesc);
            }

            RgResourceDesc expCurDesc{};
            expCurDesc.name = "PostExposureHistCur";
            expCurDesc.resource = mExposureHistoryTex[runExposurePass ? curParity : 0u];
            expCurDesc.sizeBytes = 4u;
            expCurDesc.initialAccess = RgResourceAccess::Common;
            expCurDesc.finalAccess = RgResourceAccess::Common;
            expCurDesc.isPersistentHistory = true;
            expCurDesc.isAliasEligible = false;
            const std::uint32_t rgExpCur = rg.declareResource(expCurDesc);

            std::uint32_t rgExpPrev = UINT32_MAX;
            if (runExposurePass)
            {
                RgResourceDesc expPrevDesc = expCurDesc;
                expPrevDesc.resource = mExposureHistoryTex[prevParity];
                rgExpPrev = rg.declareResource(expPrevDesc);
            }

            std::uint32_t rgSurroundings[2] = {UINT32_MAX, UINT32_MAX};
            for (U32 i = collectSurroundings ? 0u : 1u; useLocalExposure && i < 2u; ++i)
            {
                RgResourceDesc cellDesc{};
                cellDesc.name = (i == 0u) ? "PostSurroundingsCollected" : "PostSurroundingsSpread";
                cellDesc.resource = mSurroundingsTex[i];
                cellDesc.sizeBytes = 4ull * kSurroundingsWidth * kSurroundingsHeight * kSurroundingsLayers;
                cellDesc.initialAccess = RgResourceAccess::Common;
                cellDesc.finalAccess = RgResourceAccess::Common;
                cellDesc.isPersistentHistory = true;
                cellDesc.isAliasEligible = false;
                rgSurroundings[i] = rg.declareResource(cellDesc);
            }

            auto execDof = [](void* rawCtx, ID3D12GraphicsCommandList* cl) {
                auto* ctx = static_cast<PostGraphCtx*>(rawCtx);
                auto& pool = nextGenState().directTransientPool;
                pool.activateForPass(
                    cl, RgTransientSlot::PostDofHdr, RgResourceAccess::RenderTarget,
                    RgQueueKind::Direct, ctx->ebActive,
                    &ctx->perf->resourceBarrierCalls, &ctx->perf->resourceTransitionsCount);

                WaveCPostConstants dcb{};
                dcb.srcWidth = ctx->effSrcW;
                dcb.srcHeight = ctx->effSrcH;
                dcb.depthWidth = ctx->effDepthW;
                dcb.depthHeight = ctx->effDepthH;
                dcb.focusDistance = ctx->policy.dofFocusDistance;
                dcb.focalLengthMm = ctx->policy.dofFocalLengthMm;
                dcb.fNumber = ctx->policy.dofFNumber;
                dcb.maxCoCPixels = ctx->policy.dofEnabled ? ctx->policy.dofMaxCoCPixels : 0.0f;
                dcb.fovYRadians = ctx->policy.dofFovRadians;
                dcb.nearZ = ctx->nearZ;
                dcb.farZ = ctx->farZ;
                dcb.reverseZ = ctx->reverseZ ? 1u : 0u;
                dcb.pad1[0] = std::clamp(ctx->policy.weatherHeatHazeStrength, 0.0f, 1.5f);
                dcb.pad1[1] = std::isfinite(ctx->policy.weatherHeatHazeTimeSec) ? ctx->policy.weatherHeatHazeTimeSec : 0.0f;

                const D3D12_VIEWPORT dvp = {0.0f, 0.0f, static_cast<float>(ctx->effSrcW), static_cast<float>(ctx->effSrcH), 0.0f, 1.0f};
                const D3D12_RECT dsc = {0, 0, static_cast<LONG>(ctx->effSrcW), static_cast<LONG>(ctx->effSrcH)};
                const D3D12_CPU_DESCRIPTOR_HANDLE dofRtv = ctx->self->bloomRtvCpuHandle(kDofRtvSlot);
                cl->SetGraphicsRootSignature(ctx->self->mRootSig);
                cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                cl->RSSetViewports(1u, &dvp);
                cl->RSSetScissorRects(1u, &dsc);
                cl->OMSetRenderTargets(1u, &dofRtv, FALSE, nullptr);
                cl->SetPipelineState(ctx->self->mDofBokehPso);
                cl->SetGraphicsRoot32BitConstants(0u, 24u, &dcb, 0u);
                cl->SetGraphicsRootDescriptorTable(1u, ctx->self->srvGpuHandle(ctx->slotIdx, ctx->rawSceneSrvIdx));
                cl->SetGraphicsRootDescriptorTable(2u, ctx->self->srvGpuHandle(ctx->slotIdx, kDofDepthSrvBase + ctx->slotIdx));
                cl->SetGraphicsRootDescriptorTable(3u, ctx->self->srvGpuHandle(ctx->slotIdx, kBlackFallbackSrvSlot));
                cl->DrawInstanced(3u, 1u, 0u, 0u);
                ++ctx->perf->psoSwitchCount;
                ctx->perf->rootDescTableCalls += 3u;
                ++ctx->perf->drawInstancedCount;

                pool.transitionSlot(
                    cl, RgTransientSlot::PostDofHdr, RgResourceAccess::ShaderReadAll,
                    RgQueueKind::Direct, ctx->ebActive,
                    &ctx->perf->resourceBarrierCalls, &ctx->perf->resourceTransitionsCount);
            };

            auto execExpReduce = [](void* rawCtx, ID3D12GraphicsCommandList* cl) {
                auto* ctx = static_cast<PostGraphCtx*>(rawCtx);
                PostConstants rcb = ctx->cb;
                if (ctx->expUsesDepth)
                {
                    rcb.flags |= 8u;
                }
                if (ctx->reverseZ)
                {
                    rcb.flags |= 16u;
                }
                cl->SetComputeRootSignature(ctx->self->mComputeRootSig);
                cl->SetComputeRoot32BitConstants(0u, 16u, &rcb, 0u);
                cl->SetPipelineState(ctx->self->mReduceLogLumCsPso);
                cl->SetComputeRootDescriptorTable(1u, ctx->self->srvGpuHandle(ctx->slotIdx, ctx->activeSceneSrvIdx));
                cl->SetComputeRootDescriptorTable(
                    2u,
                    ctx->self->srvGpuHandle(
                        ctx->slotIdx,
                        ctx->expUsesDepth ? (kDofDepthSrvBase + ctx->slotIdx) : kBlackFallbackSrvSlot));
                cl->SetComputeRootDescriptorTable(3u, ctx->self->srvGpuHandle(ctx->slotIdx, kTileLumUavSlot));
                cl->Dispatch(ctx->groupsX, ctx->groupsY, 1u);
                ++ctx->perf->psoSwitchCount;
                ctx->perf->rootDescTableCalls += 3u;
            };

            auto execExpAdapt = [](void* rawCtx, ID3D12GraphicsCommandList* cl) {
                auto* ctx = static_cast<PostGraphCtx*>(rawCtx);
                cl->SetComputeRootSignature(ctx->self->mComputeRootSig);
                cl->SetComputeRoot32BitConstants(0u, 16u, &ctx->cb, 0u);
                cl->SetPipelineState(ctx->self->mAdaptExposureCsPso);
                cl->SetComputeRootDescriptorTable(1u, ctx->self->srvGpuHandle(ctx->slotIdx, kTileLumSrvSlot));
                cl->SetComputeRootDescriptorTable(2u, ctx->self->srvGpuHandle(ctx->slotIdx, kExpSrvSlot0 + ctx->prevParity));
                cl->SetComputeRootDescriptorTable(3u, ctx->self->srvGpuHandle(ctx->slotIdx, kExpUavSlot0 + ctx->curParity));
                cl->Dispatch(1u, 1u, 1u);
                ++ctx->perf->psoSwitchCount;
                ctx->perf->rootDescTableCalls += 3u;
            };

            auto execCollect = [](void* rawCtx, ID3D12GraphicsCommandList* cl) {
                auto* ctx = static_cast<PostGraphCtx*>(rawCtx);
                PostConstants ccb = ctx->cb;
                const float headroom = ctx->useHdr10Pso
                    ? std::log2(std::clamp(ctx->cb.hdrPeakNits / std::max(ctx->hdrPaperWhiteNits, 80.0f), 1.0f, 64.0f))
                    : 0.0f;
                ccb.flags |= ctx->surfacesKnown ? 8u : 0u;
                ccb.exposureMin = std::isfinite(ctx->policy.greyInTheOpen) ? std::max(ctx->policy.greyInTheOpen, 0.0f) : 0.18f;
                ccb.speedTarget = kLightPlacesBegin + headroom;
                cl->SetComputeRootSignature(ctx->self->mComputeRootSig);
                cl->SetComputeRoot32BitConstants(0u, 16u, &ccb, 0u);
                cl->SetPipelineState(ctx->self->mSurroundingsCollectPso);
                cl->SetComputeRootDescriptorTable(1u, ctx->self->srvGpuHandle(ctx->slotIdx, ctx->activeSceneSrvIdx));
                cl->SetComputeRootDescriptorTable(
                    2u,
                    ctx->self->srvGpuHandle(
                        ctx->slotIdx, ctx->runExposurePass ? ctx->activeExpSrvIdx : kBlackFallbackSrvSlot));
                cl->SetComputeRootDescriptorTable(3u, ctx->self->srvGpuHandle(ctx->slotIdx, kSurroundingsUavBase));
                // The prepass leaves its surfaces ready for compute shaders, so they need no barrier.
                cl->SetComputeRootDescriptorTable(4u, ctx->self->srvGpuHandle(ctx->slotIdx, kSurfacesSrvSlot));
                cl->Dispatch(kSurroundingsWidth, kSurroundingsHeight, 1u); // one group for each cell
                ++ctx->perf->psoSwitchCount;
                ctx->perf->rootDescTableCalls += 4u;
            };

            auto execSpread = [](void* rawCtx, ID3D12GraphicsCommandList* cl) {
                auto* ctx = static_cast<PostGraphCtx*>(rawCtx);
                cl->SetComputeRootSignature(ctx->self->mComputeRootSig);
                cl->SetComputeRoot32BitConstants(0u, 16u, &ctx->cb, 0u);
                cl->SetPipelineState(ctx->self->mSurroundingsSpreadPso);
                cl->SetComputeRootDescriptorTable(1u, ctx->self->srvGpuHandle(ctx->slotIdx, kSurroundingsSrvBase));
                cl->SetComputeRootDescriptorTable(2u, ctx->self->srvGpuHandle(ctx->slotIdx, kBlackFallbackSrvSlot));
                cl->SetComputeRootDescriptorTable(3u, ctx->self->srvGpuHandle(ctx->slotIdx, kSurroundingsUavBase + 1u));
                cl->Dispatch(
                    (kSurroundingsWidth + 7u) / 8u, (kSurroundingsHeight + 7u) / 8u, (kSurroundingsLayers + 3u) / 4u);
                ++ctx->perf->psoSwitchCount;
                ctx->perf->rootDescTableCalls += 3u;
            };

            auto execBloom = [](void* rawCtx, ID3D12GraphicsCommandList* cl) {
                auto* ctx = static_cast<PostGraphCtx*>(rawCtx);
                auto& pool = nextGenState().directTransientPool;
                auto mipSlot = [](U32 m) noexcept {
                    return static_cast<RgTransientSlot>(static_cast<U32>(RgTransientSlot::PostBloomMip0) + m);
                };

                cl->SetGraphicsRootSignature(ctx->self->mRootSig);
                cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                // R80 (A3) + R85 (A4): Bind adapted exposure texture to tSource1 and render-res glow mask to tSource2.
                cl->SetGraphicsRootDescriptorTable(
                    2u,
                    ctx->self->srvGpuHandle(
                        ctx->slotIdx,
                        ctx->runExposurePass ? ctx->activeExpSrvIdx : kBlackFallbackSrvSlot));
                cl->SetGraphicsRootDescriptorTable(
                    3u,
                    ctx->self->srvGpuHandle(
                        ctx->slotIdx,
                        ctx->hasGlowMaskChannel ? ctx->glowMaskSrvIdx : kBlackFallbackSrvSlot));
                ctx->perf->rootDescTableCalls += 2u;
                // Wildfire R159f: Honor configured RenderGlowIterations directly without adding a forced
                // extra high-res pyramid level that merges dense fairy-light clusters into a white cloud.
                const U32 activeBloomMips = std::clamp<U32>(ctx->policy.bloomIterations, 2u, kBloomMipCount);

                // Pass 0: Karis-weighted soft-knee prefilter -> mip 0 at 1/2 res
                {
                    pool.activateForPass(
                        cl, mipSlot(0u), RgResourceAccess::RenderTarget,
                        RgQueueKind::Direct, ctx->ebActive,
                        &ctx->perf->resourceBarrierCalls, &ctx->perf->resourceTransitionsCount);
                    PostConstants bcb = ctx->cb;
                    if (ctx->hasGlowMaskChannel)
                    {
                        bcb.flags |= 8u;
                    }
                    if (ctx->separateGlowMaskTex)
                    {
                        bcb.flags |= 16u;
                    }
                    bcb.sourceWidth = ctx->effSrcW;
                    bcb.sourceHeight = ctx->effSrcH;
                    bcb.tileCount = ctx->self->mBloomMipWidths[0];
                    bcb.groupsX = ctx->self->mBloomMipHeights[0];
                    bcb.bloomIntensity = ctx->appliedBloomIntensity;
                    // R78 (A3): Honor configured bloom threshold and knee from policy instead of hardcoded 0.85/0.65.
                    bcb.bloomThreshold = std::isfinite(ctx->policy.bloomThreshold)
                        ? std::clamp(ctx->policy.bloomThreshold, 0.05f, 4.0f)
                        : 0.85f;
                    bcb.bloomKnee = std::isfinite(ctx->policy.bloomKnee)
                        ? std::clamp(ctx->policy.bloomKnee, 0.05f, 1.5f)
                        : 0.50f;
                    const D3D12_VIEWPORT bvp = {0.0f, 0.0f, static_cast<float>(ctx->self->mBloomMipWidths[0]), static_cast<float>(ctx->self->mBloomMipHeights[0]), 0.0f, 1.0f};
                    const D3D12_RECT bsc = {0, 0, static_cast<LONG>(ctx->self->mBloomMipWidths[0]), static_cast<LONG>(ctx->self->mBloomMipHeights[0])};
                    const D3D12_CPU_DESCRIPTOR_HANDLE rtv0 = ctx->self->bloomRtvCpuHandle(0u);
                    cl->RSSetViewports(1u, &bvp);
                    cl->RSSetScissorRects(1u, &bsc);
                    cl->OMSetRenderTargets(1u, &rtv0, FALSE, nullptr);
                    cl->SetPipelineState(ctx->self->mBloomPrefilterPso);
                    cl->SetGraphicsRoot32BitConstants(0u, 24u, &bcb, 0u);
                    cl->SetGraphicsRootDescriptorTable(1u, ctx->self->srvGpuHandle(ctx->slotIdx, ctx->activeSceneSrvIdx));
                    cl->DrawInstanced(3u, 1u, 0u, 0u);
                    ++ctx->perf->psoSwitchCount;
                    ++ctx->perf->rootDescTableCalls;
                    ++ctx->perf->drawInstancedCount;

                    if (ctx->runBloomTemporal && ctx->self->mBloomHistTex && ctx->self->mBloomTemporalCsPso)
                    {
                        pool.transitionSlot(
                            cl, mipSlot(0u), RgResourceAccess::ShaderReadCS,
                            RgQueueKind::Direct, ctx->ebActive,
                            &ctx->perf->resourceBarrierCalls, &ctx->perf->resourceTransitionsCount);
                        D3D12_RESOURCE_BARRIER histBar = {};
                        histBar.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                        histBar.Transition = {
                            ctx->self->mBloomHistTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                            D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
                        cl->ResourceBarrier(1u, &histBar);
                        ++ctx->perf->resourceBarrierCalls;
                        ++ctx->perf->resourceTransitionsCount;

                        PostConstants tcb = ctx->cb;
                        tcb.sourceWidth = ctx->self->mBloomMipWidths[0];
                        tcb.sourceHeight = ctx->self->mBloomMipHeights[0];
                        tcb.coefficient = ctx->bloomTemporalKeep;
                        cl->SetComputeRootSignature(ctx->self->mComputeRootSig);
                        cl->SetComputeRoot32BitConstants(0u, 16u, &tcb, 0u);
                        cl->SetPipelineState(ctx->self->mBloomTemporalCsPso);
                        cl->SetComputeRootDescriptorTable(1u, ctx->self->srvGpuHandle(ctx->slotIdx, kBloomMipSrvBase));
                        cl->SetComputeRootDescriptorTable(2u, ctx->self->srvGpuHandle(ctx->slotIdx, kBlackFallbackSrvSlot));
                        cl->SetComputeRootDescriptorTable(3u, ctx->self->srvGpuHandle(ctx->slotIdx, kBloomHistUavSlot));
                        cl->Dispatch(
                            (ctx->self->mBloomMipWidths[0] + 7u) / 8u,
                            (ctx->self->mBloomMipHeights[0] + 7u) / 8u,
                            1u);
                        ++ctx->perf->psoSwitchCount;
                        ctx->perf->rootDescTableCalls += 3u;

                        if (ctx->bloomTemporalKeep > 1e-4f && ctx->self->mBloomMipTex[0])
                        {
                            pool.transitionSlot(
                                cl, mipSlot(0u), RgResourceAccess::CopyDst,
                                RgQueueKind::Direct, ctx->ebActive,
                                &ctx->perf->resourceBarrierCalls, &ctx->perf->resourceTransitionsCount);
                            histBar.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                            histBar.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
                            cl->ResourceBarrier(1u, &histBar);
                            ++ctx->perf->resourceBarrierCalls;
                            ++ctx->perf->resourceTransitionsCount;

                            cl->CopyResource(ctx->self->mBloomMipTex[0], ctx->self->mBloomHistTex);

                            histBar.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
                            histBar.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                            cl->ResourceBarrier(1u, &histBar);
                            ++ctx->perf->resourceBarrierCalls;
                            ++ctx->perf->resourceTransitionsCount;
                            pool.transitionSlot(
                                cl, mipSlot(0u), RgResourceAccess::ShaderReadPS,
                                RgQueueKind::Direct, ctx->ebActive,
                                &ctx->perf->resourceBarrierCalls, &ctx->perf->resourceTransitionsCount);
                        }
                        else
                        {
                            histBar.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                            histBar.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                            cl->ResourceBarrier(1u, &histBar);
                            ++ctx->perf->resourceBarrierCalls;
                            ++ctx->perf->resourceTransitionsCount;
                            pool.transitionSlot(
                                cl, mipSlot(0u), RgResourceAccess::ShaderReadPS,
                                RgQueueKind::Direct, ctx->ebActive,
                                &ctx->perf->resourceBarrierCalls, &ctx->perf->resourceTransitionsCount);
                        }
                    }
                    else
                    {
                        pool.transitionSlot(
                            cl, mipSlot(0u), RgResourceAccess::ShaderReadPS,
                            RgQueueKind::Direct, ctx->ebActive,
                            &ctx->perf->resourceBarrierCalls, &ctx->perf->resourceTransitionsCount);
                    }
                }

                // Passes 1..activeBloomMips-1: 13-tap Jimenez downsample
                cl->SetPipelineState(ctx->self->mBloomDownsamplePso);
                ++ctx->perf->psoSwitchCount;
                for (U32 m = 1u; m < activeBloomMips; ++m)
                {
                    pool.activateForPass(
                        cl, mipSlot(m), RgResourceAccess::RenderTarget,
                        RgQueueKind::Direct, ctx->ebActive,
                        &ctx->perf->resourceBarrierCalls, &ctx->perf->resourceTransitionsCount);
                    PostConstants bcb = ctx->cb;
                    bcb.sourceWidth = ctx->self->mBloomMipWidths[m - 1u];
                    bcb.sourceHeight = ctx->self->mBloomMipHeights[m - 1u];
                    bcb.tileCount = ctx->self->mBloomMipWidths[m];
                    bcb.groupsX = ctx->self->mBloomMipHeights[m];
                    const D3D12_VIEWPORT bvp = {0.0f, 0.0f, static_cast<float>(ctx->self->mBloomMipWidths[m]), static_cast<float>(ctx->self->mBloomMipHeights[m]), 0.0f, 1.0f};
                    const D3D12_RECT bsc = {0, 0, static_cast<LONG>(ctx->self->mBloomMipWidths[m]), static_cast<LONG>(ctx->self->mBloomMipHeights[m])};
                    const D3D12_CPU_DESCRIPTOR_HANDLE rtvm = ctx->self->bloomRtvCpuHandle(m);
                    cl->RSSetViewports(1u, &bvp);
                    cl->RSSetScissorRects(1u, &bsc);
                    cl->OMSetRenderTargets(1u, &rtvm, FALSE, nullptr);
                    cl->SetGraphicsRoot32BitConstants(0u, 24u, &bcb, 0u);
                    cl->SetGraphicsRootDescriptorTable(1u, ctx->self->srvGpuHandle(ctx->slotIdx, kBloomMipSrvBase + m - 1u));
                    cl->DrawInstanced(3u, 1u, 0u, 0u);
                    ++ctx->perf->rootDescTableCalls;
                    ++ctx->perf->drawInstancedCount;
                    pool.transitionSlot(
                        cl, mipSlot(m), RgResourceAccess::ShaderReadPS,
                        RgQueueKind::Direct, ctx->ebActive,
                        &ctx->perf->resourceBarrierCalls, &ctx->perf->resourceTransitionsCount);
                }

                // Upsample passes: 9-tap 3x3 tent additive upsample
                cl->SetPipelineState(ctx->self->mBloomUpsamplePso);
                ++ctx->perf->psoSwitchCount;
                for (U32 m = activeBloomMips - 1u; m > 0u; --m)
                {
                    const U32 dstMip = m - 1u;
                    pool.transitionSlot(
                        cl, mipSlot(dstMip), RgResourceAccess::RenderTarget,
                        RgQueueKind::Direct, ctx->ebActive,
                        &ctx->perf->resourceBarrierCalls, &ctx->perf->resourceTransitionsCount);
                    PostConstants bcb = ctx->cb;
                    bcb.sourceWidth = ctx->self->mBloomMipWidths[m];
                    bcb.sourceHeight = ctx->self->mBloomMipHeights[m];
                    bcb.tileCount = ctx->self->mBloomMipWidths[dstMip];
                    bcb.groupsX = ctx->self->mBloomMipHeights[dstMip];
                    bcb.bloomKnee = 0.90f;
                    const D3D12_VIEWPORT bvp = {0.0f, 0.0f, static_cast<float>(ctx->self->mBloomMipWidths[dstMip]), static_cast<float>(ctx->self->mBloomMipHeights[dstMip]), 0.0f, 1.0f};
                    const D3D12_RECT bsc = {0, 0, static_cast<LONG>(ctx->self->mBloomMipWidths[dstMip]), static_cast<LONG>(ctx->self->mBloomMipHeights[dstMip])};
                    const D3D12_CPU_DESCRIPTOR_HANDLE rtvDst = ctx->self->bloomRtvCpuHandle(dstMip);
                    cl->RSSetViewports(1u, &bvp);
                    cl->RSSetScissorRects(1u, &bsc);
                    cl->OMSetRenderTargets(1u, &rtvDst, FALSE, nullptr);
                    cl->SetGraphicsRoot32BitConstants(0u, 24u, &bcb, 0u);
                    cl->SetGraphicsRootDescriptorTable(1u, ctx->self->srvGpuHandle(ctx->slotIdx, kBloomMipSrvBase + m));
                    cl->DrawInstanced(3u, 1u, 0u, 0u);
                    ++ctx->perf->rootDescTableCalls;
                    ++ctx->perf->drawInstancedCount;
                    pool.transitionSlot(
                        cl, mipSlot(dstMip), RgResourceAccess::ShaderReadPS,
                        RgQueueKind::Direct, ctx->ebActive,
                        &ctx->perf->resourceBarrierCalls, &ctx->perf->resourceTransitionsCount);
                }
            };

            auto execTonemap = [](void* rawCtx, ID3D12GraphicsCommandList* cl) {
                auto* ctx = static_cast<PostGraphCtx*>(rawCtx);
                auto& pool = nextGenState().directTransientPool;
                if (ctx->runFxaaSmaa)
                {
                    pool.activateForPass(
                        cl, RgTransientSlot::PostAaTemp, RgResourceAccess::RenderTarget,
                        RgQueueKind::Direct, ctx->ebActive,
                        &ctx->perf->resourceBarrierCalls, &ctx->perf->resourceTransitionsCount);
                }

                PostConstants tcb = ctx->cb;
                tcb.sourceWidth = ctx->effSrcW;
                tcb.sourceHeight = ctx->effSrcH;
                tcb.tileCount = ctx->width;
                tcb.groupsX = ctx->height;
                tcb.bloomIntensity = ctx->appliedBloomIntensity;
                tcb.bloomActive = ctx->bloomRan ? 1u : 0u;
                // R152: Pack optional Camera Look profile & lens grading in unused PSWorldTonemap slots
                // while preserving the exact 24-DWORD PostConstants ABI and bit-identical SL-Faithful default.
                tcb.flags &= ~0x1F0u;
                if (!ctx->policy.noPost)
                {
                    const U32 clampedLookProfile = (ctx->policy.lookProfile <= 3u) ? ctx->policy.lookProfile : 0u;
                    const float clampedVignette = std::isfinite(ctx->policy.lookVignette)
                        ? std::clamp(ctx->policy.lookVignette, 0.0f, 1.0f)
                        : 0.0f;
                    const float clampedGrain = std::isfinite(ctx->policy.lookFilmGrain)
                        ? std::clamp(ctx->policy.lookFilmGrain, 0.0f, 1.0f)
                        : 0.0f;
                    tcb.flags |= (clampedLookProfile & 15u) << 4u;
                    if (clampedVignette > 1e-3f || clampedGrain > 1e-3f)
                    {
                        tcb.flags |= 256u;
                        tcb.exposureMax = clampedVignette;
                        tcb.diffuseScale = clampedGrain;
                        tcb.speedError = static_cast<float>(ctx->policy.lookFrameIndex & 255u);
                    }
                }
                // Local exposure, see postLocalExposure in the shader.
                tcb.coefficient = 0.0f;
                if (ctx->useLocalExposure)
                {
                    tcb.coefficient = 0.7f * std::clamp(ctx->policy.localExposure, 0.0f, 1.0f);
                    tcb.dtSeconds = ctx->policy.localExposurePart[0];
                    tcb.bloomThreshold = ctx->policy.localExposurePart[1];
                    tcb.bloomKnee = ctx->policy.localExposurePart[2];
                }
                const D3D12_VIEWPORT vp = {0.0f, 0.0f, static_cast<float>(ctx->width), static_cast<float>(ctx->height), 0.0f, 1.0f};
                const D3D12_RECT sc = {0, 0, static_cast<LONG>(ctx->width), static_cast<LONG>(ctx->height)};
                const D3D12_CPU_DESCRIPTOR_HANDLE tonemapRtv =
                    ctx->runFxaaSmaa ? ctx->self->bloomRtvCpuHandle(kAaTempRtvSlot) : ctx->displayRtv;
                const bool runGradeLut =
                    ctx->useColorGradeOrLut &&
                    ctx->self->mTonemapGradeRootSig != nullptr &&
                    (ctx->useHdr10Pso ? (ctx->self->mTonemapGradePsoHdr10 != nullptr) : (ctx->self->mTonemapGradePsoSdr != nullptr));
                if (runGradeLut)
                {
                    ColorGradeConstants gcb{};
                    gcb.temperature = ctx->colorGrade.temperature;
                    gcb.tint        = ctx->colorGrade.tint;
                    gcb.contrast    = ctx->colorGrade.contrast;
                    gcb.saturation  = ctx->colorGrade.saturation;
                    gcb.vibrance    = ctx->colorGrade.vibrance;
                    if (ctx->colorGrade.hasActiveColorGrade())
                    {
                        gcb.gradeFlags |= 1u;
                    }
                    if (ctx->colorLutReady && ctx->colorGrade.lut && ctx->self->mColorLutTex && ctx->self->mColorLutSize >= 2u)
                    {
                        const auto& lut = *ctx->colorGrade.lut;
                        gcb.gradeFlags |= 2u;
                        gcb.lutStrength = ctx->colorGrade.lutStrength;
                        gcb.lutSize = static_cast<float>(ctx->self->mColorLutSize);
                        for (int ci = 0; ci < 3; ++ci)
                        {
                            gcb.lutDomainMin[ci] = lut.domainMin[ci];
                            const float span = lut.domainMax[ci] - lut.domainMin[ci];
                            gcb.lutDomainInvSpan[ci] = (span > 1e-6f) ? (1.0f / span) : 1.0f;
                        }
                    }
                    cl->SetGraphicsRootSignature(ctx->self->mTonemapGradeRootSig);
                    cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    cl->SetGraphicsRoot32BitConstants(0u, 24u, &tcb, 0u);
                    cl->SetGraphicsRoot32BitConstants(6u, 16u, &gcb, 0u);
                    cl->RSSetViewports(1u, &vp);
                    cl->RSSetScissorRects(1u, &sc);
                    cl->OMSetRenderTargets(1u, &tonemapRtv, FALSE, nullptr);
                    cl->SetPipelineState(ctx->useHdr10Pso ? ctx->self->mTonemapGradePsoHdr10 : ctx->self->mTonemapGradePsoSdr);
                    cl->SetGraphicsRootDescriptorTable(1u, ctx->self->srvGpuHandle(ctx->slotIdx, ctx->activeSceneSrvIdx));
                    cl->SetGraphicsRootDescriptorTable(2u, ctx->self->srvGpuHandle(ctx->slotIdx, ctx->activeExpSrvIdx));
                    cl->SetGraphicsRootDescriptorTable(3u, ctx->self->srvGpuHandle(ctx->slotIdx, ctx->bloomRan ? kBloomMipSrvBase : kBlackFallbackSrvSlot));
                    cl->SetGraphicsRootDescriptorTable(4u, ctx->self->srvGpuHandle(ctx->slotIdx, kSurroundingsSrvBase + 1u));
                    cl->SetGraphicsRootDescriptorTable(5u, ctx->self->srvGpuHandle(ctx->slotIdx, kColorLutSrvSlot));
                    cl->DrawInstanced(3u, 1u, 0u, 0u);
                    ++ctx->perf->psoSwitchCount;
                    ctx->perf->rootDescTableCalls += 5u;
                    ++ctx->perf->drawInstancedCount;
                }
                else
                {
                    cl->SetGraphicsRootSignature(ctx->self->mRootSig);
                    cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    cl->SetGraphicsRoot32BitConstants(0u, 24u, &tcb, 0u);
                    cl->RSSetViewports(1u, &vp);
                    cl->RSSetScissorRects(1u, &sc);
                    cl->OMSetRenderTargets(1u, &tonemapRtv, FALSE, nullptr);
                    cl->SetPipelineState(ctx->useHdr10Pso ? ctx->self->mTonemapPsoHdr10 : ctx->self->mWorldTonemapPso);
                    cl->SetGraphicsRootDescriptorTable(1u, ctx->self->srvGpuHandle(ctx->slotIdx, ctx->activeSceneSrvIdx));
                    cl->SetGraphicsRootDescriptorTable(2u, ctx->self->srvGpuHandle(ctx->slotIdx, ctx->activeExpSrvIdx));
                    cl->SetGraphicsRootDescriptorTable(3u, ctx->self->srvGpuHandle(ctx->slotIdx, ctx->bloomRan ? kBloomMipSrvBase : kBlackFallbackSrvSlot));
                    cl->SetGraphicsRootDescriptorTable(4u, ctx->self->srvGpuHandle(ctx->slotIdx, kSurroundingsSrvBase + 1u));
                    cl->DrawInstanced(3u, 1u, 0u, 0u);
                    ++ctx->perf->psoSwitchCount;
                    ctx->perf->rootDescTableCalls += 4u;
                    ++ctx->perf->drawInstancedCount;
                }

                if (ctx->runFxaaSmaa)
                {
                    pool.transitionSlot(
                        cl, RgTransientSlot::PostAaTemp, RgResourceAccess::ShaderReadPS,
                        RgQueueKind::Direct, ctx->ebActive,
                        &ctx->perf->resourceBarrierCalls, &ctx->perf->resourceTransitionsCount);
                }
            };

            auto execFxaa = [](void* rawCtx, ID3D12GraphicsCommandList* cl) {
                auto* ctx = static_cast<PostGraphCtx*>(rawCtx);
                WaveCPostConstants fcb{};
                fcb.srcWidth = ctx->width;
                fcb.srcHeight = ctx->height;
                fcb.fsaaMode = ctx->appliedFsaaMode;
                fcb.hdr10Mode = ctx->useHdr10Pso ? 1u : 0u;
                fcb.hdrPaperWhiteNits = ctx->hdrPaperWhiteNits;
                fcb.casSharpness = ctx->appliedCasSharpness;

                cl->SetGraphicsRootSignature(ctx->self->mRootSig);
                cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                const D3D12_VIEWPORT vp = {0.0f, 0.0f, static_cast<float>(ctx->width), static_cast<float>(ctx->height), 0.0f, 1.0f};
                const D3D12_RECT sc = {0, 0, static_cast<LONG>(ctx->width), static_cast<LONG>(ctx->height)};
                cl->RSSetViewports(1u, &vp);
                cl->RSSetScissorRects(1u, &sc);
                cl->OMSetRenderTargets(1u, &ctx->displayRtv, FALSE, nullptr);
                cl->SetPipelineState(ctx->fxaaPso);
                cl->SetGraphicsRoot32BitConstants(0u, 24u, &fcb, 0u);
                cl->SetGraphicsRootDescriptorTable(1u, ctx->self->srvGpuHandle(ctx->slotIdx, kAaTempSrvSlot));
                cl->SetGraphicsRootDescriptorTable(2u, ctx->self->srvGpuHandle(ctx->slotIdx, kBlackFallbackSrvSlot));
                cl->SetGraphicsRootDescriptorTable(3u, ctx->self->srvGpuHandle(ctx->slotIdx, kBlackFallbackSrvSlot));
                cl->DrawInstanced(3u, 1u, 0u, 0u);
                ++ctx->perf->psoSwitchCount;
                ctx->perf->rootDescTableCalls += 3u;
                ++ctx->perf->drawInstancedCount;
            };

            auto execFinalize = [](void* rawCtx, ID3D12GraphicsCommandList* cl) {
                auto* ctx = static_cast<PostGraphCtx*>(rawCtx);
                auto& pool = nextGenState().directTransientPool;
                if (ctx->dofRan)
                {
                    pool.transitionSlot(
                        cl, RgTransientSlot::PostDofHdr, RgResourceAccess::Common,
                        RgQueueKind::Direct, ctx->ebActive,
                        &ctx->perf->resourceBarrierCalls, &ctx->perf->resourceTransitionsCount);
                }
                if (ctx->bloomRan)
                {
                    for (U32 m = 0u; m < kBloomMipCount; ++m)
                    {
                        pool.transitionSlot(
                            cl, static_cast<RgTransientSlot>(static_cast<U32>(RgTransientSlot::PostBloomMip0) + m),
                            RgResourceAccess::Common, RgQueueKind::Direct, ctx->ebActive,
                            &ctx->perf->resourceBarrierCalls, &ctx->perf->resourceTransitionsCount);
                    }
                }
                if (ctx->runFxaaSmaa)
                {
                    pool.transitionSlot(
                        cl, RgTransientSlot::PostAaTemp, RgResourceAccess::Common,
                        RgQueueKind::Direct, ctx->ebActive,
                        &ctx->perf->resourceBarrierCalls, &ctx->perf->resourceTransitionsCount);
                }
            };

            std::uint32_t dofPassId = UINT32_MAX;
            if (readyDof)
            {
                const RgPassAccess dofAcc[2] = {
                    {rgWorldHdr, RgResourceAccess::ShaderReadAll},
                    {rgWorldDepth, RgResourceAccess::ShaderReadPS}};
                dofPassId = rg.addPass("Post_DoF", RgQueueKind::Direct, dofAcc, 2u, execDof, &postCtx);
            }

            std::uint32_t expReducePassId = UINT32_MAX;
            std::uint32_t expAdaptPassId = UINT32_MAX;
            if (runExposureCompute)
            {
                RgPassAccess redAcc[3] = {};
                std::uint32_t redN = 0u;
                if (!readyDof)
                {
                    redAcc[redN++] = {rgWorldHdr, RgResourceAccess::ShaderReadAll};
                }
                if (expUsesDepth && rgWorldDepth != UINT32_MAX)
                {
                    redAcc[redN++] = {rgWorldDepth, RgResourceAccess::ShaderReadAll};
                }
                redAcc[redN++] = {rgTileLum, RgResourceAccess::UnorderedAccess};
                expReducePassId = rg.addPass(
                    "Post_Exposure_Reduce", RgQueueKind::Direct, redAcc, redN, execExpReduce, &postCtx);

                const RgPassAccess adaptAcc[3] = {
                    {rgTileLum, RgResourceAccess::ShaderReadCS},
                    {rgExpPrev, RgResourceAccess::ShaderReadCS},
                    {rgExpCur, RgResourceAccess::UnorderedAccess}};
                expAdaptPassId = rg.addPass(
                    "Post_Exposure_Adapt", RgQueueKind::Direct, adaptAcc, 3u, execExpAdapt, &postCtx);
                if (dofPassId != UINT32_MAX)
                {
                    rg.addDependency(dofPassId, expReducePassId);
                }
            }

            const std::uint32_t rgExpForRead =
                (freezeSnapshotExposure && rgExpPrev != UINT32_MAX) ? rgExpPrev : rgExpCur;

            std::uint32_t bloomPassId = UINT32_MAX;
            if (readyBloom)
            {
                RgPassAccess bloomAcc[3] = {};
                std::uint32_t bloomN = 0u;
                if (!readyDof || (hasGlowMaskChannel && !separateGlowMaskTex))
                {
                    bloomAcc[bloomN++] = {rgWorldHdr, RgResourceAccess::ShaderReadAll};
                }
                if (runExposurePass)
                {
                    bloomAcc[bloomN++] = {rgExpForRead, RgResourceAccess::ShaderReadPS};
                }
                if (separateGlowMaskTex && rgGlowMask != UINT32_MAX)
                {
                    bloomAcc[bloomN++] = {rgGlowMask, RgResourceAccess::ShaderReadPS};
                }
                bloomPassId = rg.addPass(
                    "Post_Bloom", RgQueueKind::Direct, bloomAcc, bloomN, execBloom, &postCtx);
                if (dofPassId != UINT32_MAX)
                {
                    rg.addDependency(dofPassId, bloomPassId);
                }
                if (expAdaptPassId != UINT32_MAX)
                {
                    rg.addDependency(expAdaptPassId, bloomPassId);
                }
            }

            std::uint32_t spreadPassId = UINT32_MAX;
            if (collectSurroundings)
            {
                RgPassAccess collectAcc[3] = {};
                std::uint32_t collectN = 0u;
                if (!readyDof)
                {
                    collectAcc[collectN++] = {rgWorldHdr, RgResourceAccess::ShaderReadAll};
                }
                if (runExposurePass)
                {
                    collectAcc[collectN++] = {rgExpForRead, RgResourceAccess::ShaderReadAll};
                }
                collectAcc[collectN++] = {rgSurroundings[0], RgResourceAccess::UnorderedAccess};
                const std::uint32_t collectPassId = rg.addPass(
                    "Post_Surroundings_Collect", RgQueueKind::Direct, collectAcc, collectN, execCollect, &postCtx);
                if (dofPassId != UINT32_MAX) rg.addDependency(dofPassId, collectPassId);
                if (expAdaptPassId != UINT32_MAX) rg.addDependency(expAdaptPassId, collectPassId);

                const RgPassAccess spreadAcc[2] = {
                    {rgSurroundings[0], RgResourceAccess::ShaderReadCS},
                    {rgSurroundings[1], RgResourceAccess::UnorderedAccess}};
                spreadPassId = rg.addPass(
                    "Post_Surroundings_Spread", RgQueueKind::Direct, spreadAcc, 2u, execSpread, &postCtx);
                rg.addDependency(collectPassId, spreadPassId);
            }

            RgPassAccess toneAcc[3] = {};
            std::uint32_t toneN = 0u;
            if (!readyDof)
            {
                toneAcc[toneN++] = {rgWorldHdr, RgResourceAccess::ShaderReadAll};
            }
            toneAcc[toneN++] = {rgExpForRead, RgResourceAccess::ShaderReadPS};
            if (useLocalExposure)
            {
                toneAcc[toneN++] = {rgSurroundings[1], RgResourceAccess::ShaderReadPS};
            }
            const std::uint32_t tonemapPassId = rg.addPass(
                "Post_Tonemap", RgQueueKind::Direct, toneAcc, toneN, execTonemap, &postCtx);
            if (dofPassId != UINT32_MAX) rg.addDependency(dofPassId, tonemapPassId);
            if (expAdaptPassId != UINT32_MAX) rg.addDependency(expAdaptPassId, tonemapPassId);
            if (bloomPassId != UINT32_MAX) rg.addDependency(bloomPassId, tonemapPassId);
            if (spreadPassId != UINT32_MAX) rg.addDependency(spreadPassId, tonemapPassId);

            std::uint32_t lastPostPassId = tonemapPassId;
            if (runFxaaSmaa)
            {
                lastPostPassId = rg.addPass(
                    "Post_FxaaSmaa", RgQueueKind::Direct, nullptr, 0u, execFxaa, &postCtx);
                rg.addDependency(tonemapPassId, lastPostPassId);
            }

            RgPassAccess finAcc[8] = {};
            std::uint32_t finN = 0u;
            finAcc[finN++] = {rgWorldHdr, ebActive ? RgResourceAccess::Common : RgResourceAccess::RenderTarget};
            if (separateGlowMaskTex && rgGlowMask != UINT32_MAX)
            {
                finAcc[finN++] = {rgGlowMask, ebActive ? RgResourceAccess::Common : RgResourceAccess::RenderTarget};
            }
            if (needDepthSrv && rgWorldDepth != UINT32_MAX)
            {
                finAcc[finN++] = {rgWorldDepth, ebActive ? RgResourceAccess::Common : RgResourceAccess::DepthWrite};
            }
            if (rgTileLum != UINT32_MAX)
            {
                finAcc[finN++] = {rgTileLum, RgResourceAccess::Common};
            }
            finAcc[finN++] = {rgExpCur, RgResourceAccess::Common};
            if (rgExpPrev != UINT32_MAX)
            {
                finAcc[finN++] = {rgExpPrev, RgResourceAccess::Common};
            }
            for (const std::uint32_t cells : rgSurroundings)
            {
                if (cells != UINT32_MAX)
                {
                    finAcc[finN++] = {cells, RgResourceAccess::Common};
                }
            }
            const std::uint32_t finPassId = rg.addPass(
                "Post_Finalize", RgQueueKind::Direct, finAcc, finN, execFinalize, &postCtx);
            rg.addDependency(lastPostPassId, finPassId);

            if (rg.compile(firedodoWorldPostIsTransientAliasingEnabled()))
            {
                rg.execute(
                    cmdList, ebActive,
                    &perf.resourceBarrierCalls, &perf.resourceTransitionsCount);
            }

            if (ebActive)
            {
                D3D12_RESOURCE_BARRIER exitBars[3] = {};
                U32 exitN = 0u;
                exitBars[exitN].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                exitBars[exitN].Transition = {
                    worldHdrTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET};
                ++exitN;
                if (needDepthSrv && worldDepthTex)
                {
                    exitBars[exitN].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    exitBars[exitN].Transition = {
                        worldDepthTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_DEPTH_WRITE};
                    ++exitN;
                }
                if (separateGlowMaskTex)
                {
                    exitBars[exitN].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    exitBars[exitN].Transition = {
                        glowMaskSourceTex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET};
                    ++exitN;
                }
                cmdList->ResourceBarrier(exitN, exitBars);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += exitN;
            }

            if (runExposurePass)
            {
                mPendingTileLumInUavState = false;
                mPendingWriteParity = freezeSnapshotExposure ? mWriteParity : prevParity;
                mPendingHasHistory = freezeSnapshotExposure ? true : policy.dynamicExposureEnabled;
                mPendingLastEpoch = freezeSnapshotExposure ? mLastEpoch : policy.epoch;
                mPendingCommit = true;
            }
            else
            {
                mPendingTileLumInUavState = false;
                mPendingWriteParity = mWriteParity;
                mPendingHasHistory = false;
                mPendingLastEpoch = policy.epoch;
                mPendingCommit = true;
            }
            mPendingHasSurroundings = collectSurroundings || mHasSurroundings;
            mPendingHasBloomHist = runBloomTemporal || (isSnapshotFrame && mHasBloomHist);

            ng.wave3cDofActiveLastFrame.store(readyDof ? 1u : 0u, std::memory_order_relaxed);
            ng.wave3cDofFocusDistLastFrame.store(
                readyDof ? policy.dofFocusDistance : 0.0f, std::memory_order_relaxed);
            ng.wave3cDofMaxCoCLastFrame.store(
                readyDof ? policy.dofMaxCoCPixels : 0.0f, std::memory_order_relaxed);
            ng.wave3cNoPostActiveLastFrame.store(policy.noPost ? 1u : 0u, std::memory_order_relaxed);
            if (readyDof)
            {
                ng.wave3cDofPassesTotal.fetch_add(1u, std::memory_order_relaxed);
            }
            ng.wave2bBloomActiveLastFrame.store(readyBloom ? 1u : 0u, std::memory_order_relaxed);
            ng.wave2bBloomPassesLastFrame.store(bloomPassesRecorded, std::memory_order_relaxed);
            ng.wave2bBloomIntensityLastFrame.store(appliedBloomIntensity, std::memory_order_relaxed);
            if (readyBloom)
            {
                ng.wave2bBloomPassesTotal.fetch_add(1u, std::memory_order_relaxed);
            }
            ng.wave3cFsaaModeLastFrame.store((runFxaaSmaa && appliedFsaaMode > 0u) ? appliedFsaaMode : 0u, std::memory_order_relaxed);
            if (runFxaaSmaa && appliedFsaaMode > 0u)
            {
                ng.wave3cFxaaSmaaPassesTotal.fetch_add(1u, std::memory_order_relaxed);
            }
            return true;
        }

        bool recordDisplayComposite(
            ID3D12Device* dev,
            ID3D12GraphicsCommandList* cmdList,
            U32 slot,
            U32 width,
            U32 height,
            ID3D12Resource* hudlessTex,
            DXGI_FORMAT hudlessSrvFormat,
            ID3D12Resource* uiLayerTex,
            DXGI_FORMAT compositeFormat,
            D3D12_CPU_DESCRIPTOR_HANDLE compositeRtv,
            bool hdr10Active,
            float hdrPaperWhiteNits,
            float hdrPeakNits,
            float hdrMaxFullFrameNits,
            D3D12FramePerfStats& perf) noexcept
        {
            if (!dev || !cmdList || !hudlessTex || !uiLayerTex || width == 0u || height == 0u) return false;
            if (!ensureInitialized(dev, compositeFormat)) return false;

            const U32 slotIdx = slot % 3u;
            if (!ensureSlotPersistentDescriptors(dev, slotIdx)) return false;
            const U32 hudlessSrvIdx = kCompHudlessSrvBase + slotIdx;
            const U32 uiSrvIdx = kCompUiLayerSrvBase + slotIdx;

            if (mBoundCompHudlessTex[slotIdx] != hudlessTex || mBoundCompHudlessFmt[slotIdx] != hudlessSrvFormat)
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
                srvDesc.Format = hudlessSrvFormat;
                srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srvDesc.Texture2D.MostDetailedMip = 0u;
                srvDesc.Texture2D.MipLevels = 1u;
                dev->CreateShaderResourceView(hudlessTex, &srvDesc, srvCpuHandle(slotIdx, hudlessSrvIdx));
                mBoundCompHudlessTex[slotIdx] = hudlessTex;
                mBoundCompHudlessFmt[slotIdx] = hudlessSrvFormat;
            }
            if (mBoundCompUiTex[slotIdx] != uiLayerTex)
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
                srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srvDesc.Texture2D.MostDetailedMip = 0u;
                srvDesc.Texture2D.MipLevels = 1u;
                dev->CreateShaderResourceView(uiLayerTex, &srvDesc, srvCpuHandle(slotIdx, uiSrvIdx));
                mBoundCompUiTex[slotIdx] = uiLayerTex;
            }

            const bool useHdr10Comp = hdr10Active && (compositeFormat == DXGI_FORMAT_R10G10B10A2_UNORM);
            PostConstants cb{};
            cb.sourceWidth = width;
            cb.sourceHeight = height;
            cb.hdr10Mode = useHdr10Comp ? 1u : 0u;
            cb.hdrPaperWhiteNits = hdrPaperWhiteNits;
            cb.hdrPeakNits = hdrPeakNits;
            cb.hdrMaxFullFrameNits = hdrMaxFullFrameNits;

            const D3D12_VIEWPORT vp = {0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
            const D3D12_RECT sc = {0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
            cmdList->SetGraphicsRootSignature(mRootSig);
            cmdList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            cmdList->SetGraphicsRoot32BitConstants(0u, 24u, &cb, 0u);
            cmdList->RSSetViewports(1u, &vp);
            cmdList->RSSetScissorRects(1u, &sc);
            cmdList->OMSetRenderTargets(1u, &compositeRtv, FALSE, nullptr);
            cmdList->SetPipelineState(useHdr10Comp ? mDisplayCompositePsoHdr10 : mDisplayCompositePsoSdr);
            cmdList->SetGraphicsRootDescriptorTable(1u, srvGpuHandle(slotIdx, hudlessSrvIdx));
            cmdList->SetGraphicsRootDescriptorTable(2u, srvGpuHandle(slotIdx, uiSrvIdx));
            cmdList->SetGraphicsRootDescriptorTable(3u, srvGpuHandle(slotIdx, kBlackFallbackSrvSlot));
            cmdList->DrawInstanced(3u, 1u, 0u, 0u);
            ++perf.psoSwitchCount;
            perf.rootDescTableCalls += 3u;
            ++perf.drawInstancedCount;
            return true;
        }

    private:
        D3D12_CPU_DESCRIPTOR_HANDLE bloomRtvCpuHandle(U32 index) const noexcept
        {
            auto h = mBloomRtvHeap->GetCPUDescriptorHandleForHeapStart();
            h.ptr += static_cast<SIZE_T>(index) * mBloomRtvStride;
            return h;
        }

        void writeTileLumDescriptors(ID3D12Device* dev, U32 slotIdx) noexcept
        {
            const auto& st = nativeCutoverState();
            if (!dev || !st.directPresentSrvHeap || st.directPresentSrvDescriptorSize == 0u ||
                !mTileLumBuffer || mTileLumCapTiles == 0u)
            {
                return;
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Format = DXGI_FORMAT_UNKNOWN;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Buffer.FirstElement = 0u;
            srvDesc.Buffer.NumElements = mTileLumCapTiles;
            srvDesc.Buffer.StructureByteStride = sizeof(float);
            srvDesc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
            dev->CreateShaderResourceView(mTileLumBuffer, &srvDesc, srvCpuHandle(slotIdx, kTileLumSrvSlot));

            D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
            uavDesc.Format = DXGI_FORMAT_UNKNOWN;
            uavDesc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
            uavDesc.Buffer.FirstElement = 0u;
            uavDesc.Buffer.NumElements = mTileLumCapTiles;
            uavDesc.Buffer.StructureByteStride = sizeof(float);
            uavDesc.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_NONE;
            dev->CreateUnorderedAccessView(mTileLumBuffer, nullptr, &uavDesc, srvCpuHandle(slotIdx, kTileLumUavSlot));
        }

        bool ensureColorLutUploaded(
            ID3D12Device* dev,
            ID3D12GraphicsCommandList* cmdList,
            U32 slotIdx,
            const firedodo_color_lut::ParsedColorLut3D& lut,
            U64 lutRevision) noexcept
        {
            if (!dev || !cmdList || !lut.valid())
            {
                return false;
            }
            if (mColorLutTex && mUploadedLutRevision == lutRevision && mColorLutSize == lut.size)
            {
                return true;
            }

            const U32 N = lut.size;
            D3D12_RESOURCE_DESC texDesc = {};
            texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE3D;
            texDesc.Width = N;
            texDesc.Height = N;
            texDesc.DepthOrArraySize = static_cast<UINT16>(N);
            texDesc.MipLevels = 1;
            texDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            texDesc.SampleDesc.Count = 1u;
            texDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            texDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

            D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
            UINT numRows = 0u;
            UINT64 rowSizeBytes = 0u;
            UINT64 totalBytes = 0u;
            dev->GetCopyableFootprints(&texDesc, 0u, 1u, 0u, &footprint, &numRows, &rowSizeBytes, &totalBytes);
            if (totalBytes == 0u || rowSizeBytes < static_cast<UINT64>(N) * 8u)
            {
                return false;
            }

            D3D12_HEAP_PROPERTIES defaultHeap = {};
            defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defaultHeap.CreationNodeMask = 1u;
            defaultHeap.VisibleNodeMask = 1u;

            ID3D12Resource* newTex = nullptr;
            if (FAILED(dev->CreateCommittedResource(
                    &defaultHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
                    D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                    __uuidof(ID3D12Resource), reinterpret_cast<void**>(&newTex))) || !newTex)
            {
                return false;
            }
            (void)newTex->SetName(L"Firedodo_PostColorLut3D");

            D3D12_HEAP_PROPERTIES uploadHeap = {};
            uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
            uploadHeap.CreationNodeMask = 1u;
            uploadHeap.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC upDesc = {};
            upDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            upDesc.Width = totalBytes;
            upDesc.Height = 1u;
            upDesc.DepthOrArraySize = 1;
            upDesc.MipLevels = 1;
            upDesc.Format = DXGI_FORMAT_UNKNOWN;
            upDesc.SampleDesc.Count = 1u;
            upDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

            ID3D12Resource* uploadBuf = nullptr;
            if (FAILED(dev->CreateCommittedResource(
                    &uploadHeap, D3D12_HEAP_FLAG_NONE, &upDesc,
                    D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                    __uuidof(ID3D12Resource), reinterpret_cast<void**>(&uploadBuf))) || !uploadBuf)
            {
                newTex->Release();
                return false;
            }
            (void)uploadBuf->SetName(L"Firedodo_PostColorLut3DUpload");

            void* mapped = nullptr;
            D3D12_RANGE readRange{0u, 0u};
            if (FAILED(uploadBuf->Map(0u, &readRange, &mapped)) || !mapped)
            {
                uploadBuf->Release();
                newTex->Release();
                return false;
            }

            const std::size_t srcRowBytes = static_cast<std::size_t>(N) * 4u * sizeof(std::uint16_t);
            const std::size_t dstRowPitch = static_cast<std::size_t>(footprint.Footprint.RowPitch);
            const std::size_t dstSlicePitch = dstRowPitch * static_cast<std::size_t>(numRows);
            const auto* srcBase = reinterpret_cast<const std::uint8_t*>(lut.rgba16f.data());
            auto* dstBase = static_cast<std::uint8_t*>(mapped) + static_cast<std::size_t>(footprint.Offset);
            for (U32 z = 0u; z < N; ++z)
            {
                for (U32 y = 0u; y < N; ++y)
                {
                    const std::size_t srcOff = (static_cast<std::size_t>(z) * N + y) * srcRowBytes;
                    const std::size_t dstOff = static_cast<std::size_t>(z) * dstSlicePitch + static_cast<std::size_t>(y) * dstRowPitch;
                    std::memcpy(dstBase + dstOff, srcBase + srcOff, srcRowBytes);
                }
            }
            uploadBuf->Unmap(0u, nullptr);

            D3D12_TEXTURE_COPY_LOCATION srcLoc = {};
            srcLoc.pResource = uploadBuf;
            srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            srcLoc.PlacedFootprint = footprint;

            D3D12_TEXTURE_COPY_LOCATION dstLoc = {};
            dstLoc.pResource = newTex;
            dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            dstLoc.SubresourceIndex = 0u;

            cmdList->CopyTextureRegion(&dstLoc, 0u, 0u, 0u, &srcLoc, nullptr);

            D3D12_RESOURCE_BARRIER toSrv = {};
            toSrv.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            toSrv.Transition.pResource = newTex;
            toSrv.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            toSrv.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
            toSrv.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            cmdList->ResourceBarrier(1u, &toSrv);

            auto& st = nativeCutoverState();
            const U64 uploadFence = st.directPresentFenceValue + 1u;
            const U64 oldTexFence = st.directPresentFenceValue + 3u;
            try
            {
                st.deferredReleaseQueue.push_back({uploadBuf, uploadFence, totalBytes});
            }
            catch (...)
            {
                uploadBuf->Release();
            }

            if (mColorLutTex)
            {
                const U64 oldBytes = static_cast<U64>(mColorLutSize) * mColorLutSize * mColorLutSize * 8u;
                try
                {
                    st.deferredReleaseQueue.push_back({mColorLutTex, oldTexFence, oldBytes});
                }
                catch (...)
                {
                    mColorLutTex->Release();
                }
            }

            mColorLutTex = newTex;
            mColorLutSize = N;
            mUploadedLutRevision = lutRevision;

            D3D12_SHADER_RESOURCE_VIEW_DESC lutSrvDesc = {};
            lutSrvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            lutSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
            lutSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            lutSrvDesc.Texture3D.MostDetailedMip = 0u;
            lutSrvDesc.Texture3D.MipLevels = 1u;
            const U32 sIdx = slotIdx % 3u;
            dev->CreateShaderResourceView(mColorLutTex, &lutSrvDesc, srvCpuHandle(sIdx, kColorLutSrvSlot));

            const U64 prevVer = mPersistentTargetsVersion;
            ++mPersistentTargetsVersion;
            if (mSlotSyncedVersion[sIdx] == prevVer)
            {
                mSlotSyncedVersion[sIdx] = mPersistentTargetsVersion;
            }
            return true;
        }

        D3D12_CPU_DESCRIPTOR_HANDLE srvCpuHandle(U32 slotIdx, U32 index) const noexcept
        {
            const auto& st = nativeCutoverState();
            return unifiedSvCpuHandle(
                st.directPresentSrvHeap, st.directPresentSrvDescriptorSize, slotIdx, kUnifiedPostEngineBase, index);
        }

        D3D12_GPU_DESCRIPTOR_HANDLE srvGpuHandle(U32 slotIdx, U32 index) const noexcept
        {
            const auto& st = nativeCutoverState();
            return unifiedSvGpuHandle(
                st.directPresentSrvHeap, st.directPresentSrvDescriptorSize, slotIdx, kUnifiedPostEngineBase, index);
        }

        ID3D12Device* mDevice = nullptr;
        ID3D12RootSignature* mRootSig = nullptr;
        ID3D12RootSignature* mTonemapGradeRootSig = nullptr;
        ID3D12RootSignature* mComputeRootSig = nullptr;
        ID3D12PipelineState* mReduceLogLumCsPso = nullptr;
        ID3D12PipelineState* mAdaptExposureCsPso = nullptr;
        ID3D12PipelineState* mBloomPrefilterPso = nullptr;
        ID3D12PipelineState* mBloomDownsamplePso = nullptr;
        ID3D12PipelineState* mBloomUpsamplePso = nullptr;
        ID3D12PipelineState* mBloomTemporalCsPso = nullptr;
        ID3D12PipelineState* mDofBokehPso = nullptr;
        ID3D12PipelineState* mWorldTonemapPso = nullptr;
        ID3D12PipelineState* mTonemapPsoHdr10 = nullptr;
        ID3D12PipelineState* mTonemapGradePsoSdr = nullptr;
        ID3D12PipelineState* mTonemapGradePsoHdr10 = nullptr;
        ID3D12PipelineState* mSurroundingsCollectPso = nullptr;
        ID3D12PipelineState* mSurroundingsSpreadPso = nullptr;
        ID3D12PipelineState* mWorldFxaaPso = nullptr;
        ID3D12PipelineState* mFxaaPsoHdr10 = nullptr;
        ID3D12PipelineState* mDisplayCompositePsoSdr = nullptr;
        ID3D12PipelineState* mDisplayCompositePsoHdr10 = nullptr;
        ID3D12DescriptorHeap* mBloomRtvHeap = nullptr;
        ID3D12DescriptorHeap* mSyncedSrvHeap = nullptr;
        std::array<U64, 3> mSlotSyncedVersion{0u, 0u, 0u};
        U64 mPersistentTargetsVersion = 1u;
        ID3D12Resource* mTileLumBuffer = nullptr;
        ID3D12Resource* mExposureHistoryTex[2] = {nullptr, nullptr};
        ID3D12Resource* mSurroundingsTex[2] = {nullptr, nullptr}; // as collected, and spread out
        ID3D12Resource* mColorLutTex = nullptr;
        ID3D12Resource* mBloomHistTex = nullptr;
        U32 mBloomHistW = 0u;
        U32 mBloomHistH = 0u;
        U32 mColorLutSize = 0u;
        U64 mUploadedLutRevision = 0u;
        std::array<ID3D12Resource*, kBloomMipCount> mBloomMipTex{};
        std::array<U64, kBloomMipCount> mBloomMipGen{};
        std::array<U32, kBloomMipCount> mBloomMipWidths{};
        std::array<U32, kBloomMipCount> mBloomMipHeights{};
        ID3D12Resource* mDofHdrTex = nullptr;
        U64 mDofHdrGen = 0u;
        U32 mDofWidth = 0u;
        U32 mDofHeight = 0u;
        ID3D12Resource* mAaTempTex = nullptr;
        U64 mAaTempGen = 0u;
        U32 mAaTempWidth = 0u;
        U32 mAaTempHeight = 0u;
        DXGI_FORMAT mAaTempFormat = DXGI_FORMAT_UNKNOWN;
        U32 mBloomBaseW = 0u;
        U32 mBloomBaseH = 0u;
        U32 mBloomRtvStride = 0u;
        std::array<ID3D12Resource*, 3> mBoundSceneTex{nullptr, nullptr, nullptr};
        std::array<ID3D12Resource*, 3> mBoundDepthTex{nullptr, nullptr, nullptr};
        std::array<ID3D12Resource*, 3> mBoundGlowMaskTex{nullptr, nullptr, nullptr};
        std::array<ID3D12Resource*, 3> mBoundCompHudlessTex{nullptr, nullptr, nullptr};
        std::array<DXGI_FORMAT, 3> mBoundCompHudlessFmt{DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN};
        std::array<ID3D12Resource*, 3> mBoundCompUiTex{nullptr, nullptr, nullptr};
        DXGI_FORMAT mTonemapFormat = DXGI_FORMAT_UNKNOWN;
        DXGI_FORMAT mFxaaFormat = DXGI_FORMAT_UNKNOWN;
        DXGI_FORMAT mCompositeSdrFormat = DXGI_FORMAT_UNKNOWN;
        U32 mTileLumCapTiles = 0u;
        U64 mLastEpoch = 0u;
        U32 mWriteParity = 0u;
        bool mHasHistory = false;
        bool mTileLumInUavState = false;
        U64 mPendingLastEpoch = 0u;
        U32 mPendingWriteParity = 0u;
        bool mPendingHasHistory = false;
        bool mHasSurroundings = false;        // the spread-out cells hold a whole picture
        bool mPendingHasSurroundings = false;
        bool mHasBloomHist = false;
        bool mPendingHasBloomHist = false;
        bool mPendingTileLumInUavState = false;
        bool mPendingCommit = false;
    };
        static NativeD3D12WorldPostEngineImpl& worldPostImpl() noexcept
        {
            static auto* sImpl = new NativeD3D12WorldPostEngineImpl();
            return *sImpl;
        }
    } // namespace

    NativeD3D12WorldPostEngine& NativeD3D12WorldPostEngine::instance() noexcept
    {
        static NativeD3D12WorldPostEngine sFacade;
        return sFacade;
    }

    void NativeD3D12WorldPostEngine::resetHistory() noexcept
    {
        worldPostImpl().resetHistory();
    }

    void NativeD3D12WorldPostEngine::commitSubmittedState() noexcept
    {
        worldPostImpl().commitSubmittedState();
    }

    void NativeD3D12WorldPostEngine::rollbackUnsubmittedState() noexcept
    {
        worldPostImpl().rollbackUnsubmittedState();
    }

    void NativeD3D12WorldPostEngine::invalidateSceneSrvs() noexcept
    {
        worldPostImpl().invalidateSceneSrvs();
    }

    void NativeD3D12WorldPostEngine::release() noexcept
    {
        worldPostImpl().release();
    }

    ID3D12Resource* NativeD3D12WorldPostEngine::currentExposureTexture() const noexcept
    {
        return worldPostImpl().currentExposureTexture();
    }

    bool NativeD3D12WorldPostEngine::record(
        ID3D12Device* dev,
        ID3D12GraphicsCommandList* cmdList,
        U32 slot,
        U32 width,
        U32 height,
        ID3D12Resource* worldHdrTex,
        DXGI_FORMAT displayFormat,
        D3D12_CPU_DESCRIPTOR_HANDLE displayRtv,
        const CutoverDisplayAndExposurePolicy& rawPolicy,
        bool policyReady,
        bool hdr10Active,
        float hdrPaperWhiteNits,
        float hdrPeakNits,
        float hdrMaxFullFrameNits,
        D3D12FramePerfStats& perf,
        U32 srcWidth,
        U32 srcHeight,
        ID3D12Resource* worldDepthTex,
        U32 depthWidth,
        U32 depthHeight,
        float nearZ,
        float farZ,
        bool reverseZ,
        bool dlssEvaluatedThisFrame,
        ID3D12Resource* glowMaskSourceTex,
        ID3D12Resource* surfacesTex) noexcept
    {
        return worldPostImpl().record(
            dev, cmdList, slot, width, height, worldHdrTex, displayFormat, displayRtv,
            rawPolicy, policyReady, hdr10Active, hdrPaperWhiteNits, hdrPeakNits, hdrMaxFullFrameNits,
            perf, srcWidth, srcHeight, worldDepthTex, depthWidth, depthHeight,
            nearZ, farZ, reverseZ, dlssEvaluatedThisFrame, glowMaskSourceTex, surfacesTex);
    }

    bool NativeD3D12WorldPostEngine::recordDisplayComposite(
        ID3D12Device* dev,
        ID3D12GraphicsCommandList* cmdList,
        U32 slot,
        U32 width,
        U32 height,
        ID3D12Resource* hudlessTex,
        DXGI_FORMAT hudlessSrvFormat,
        ID3D12Resource* uiLayerTex,
        DXGI_FORMAT compositeFormat,
        D3D12_CPU_DESCRIPTOR_HANDLE compositeRtv,
        bool hdr10Active,
        float hdrPaperWhiteNits,
        float hdrPeakNits,
        float hdrMaxFullFrameNits,
        D3D12FramePerfStats& perf) noexcept
    {
        return worldPostImpl().recordDisplayComposite(
            dev, cmdList, slot, width, height, hudlessTex, hudlessSrvFormat, uiLayerTex,
            compositeFormat, compositeRtv, hdr10Active, hdrPaperWhiteNits, hdrPeakNits,
            hdrMaxFullFrameNits, perf);
    }
} // namespace firedodo_d3d12_cutover
