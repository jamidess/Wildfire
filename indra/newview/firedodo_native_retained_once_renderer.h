// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual offscreen Grass/Simple Once stages. No viewer/GL/present activation,
// CPU fence waits, sleeps, recapture or implicit request replacement.
#pragma once
#include "firedodo_native_retained_once.h"
#include "firedodo_native_finalized_once_textures.h"
#include "firedodo_native_grass_renderer.h"
#include "firedodo_native_cloud_readback.h"
#include "firedodo_native_terrain_lighting.h"
#include <array>
#include <memory>
#include <string>
#include <utility>

namespace firedodo_native
{
// Diagnostic values only. These never authorize work or own GPU resources.
enum class RetainedOncePhase : unsigned char
{
    Inactive, AcceptAllocation, AcceptRequest, RequestGuard, GeometryPending,
    RasterInputs, RasterAllocation, RasterCreate, RasterRecord, RasterSnapshot,
    RasterReadbackCreate, RasterReadbackRecord, RasterDepthReadbackCreate, RasterDepthReadbackRecord,
    RasterBeforeExecuteGuard, RasterSubmitAndSeal, RasterMarkSubmitted, RasterWait,
    RasterInspect, RasterDepthInspect, RasterValidate,
    LightingInputs, LightingAllocation, LightingAdopt, LightingCommandsCreate, LightingCommandsBegin,
    LightingSceneRecord, LightingRecord, LightingReadbackCreate, LightingReadbackRecord,
    LightingBeforeExecuteGuard, LightingSubmit, LightingWait, LightingInspect, LightingValidate,
    FinalValidate, Complete, Failed, CloseCancel, CloseUncertain, CloseLightingWait, CloseRasterWait,
    ClosePoisoned, CloseRendererRelease, CloseRequest, Closed,
    TextureMipPrepare, TextureMipWait, CloseTextureMips
};
enum class RetainedOncePlane : unsigned char { None, GBuffer0, GBuffer1, GBuffer2, Depth, Lighting };
inline const char* retainedOncePhaseName(RetainedOncePhase value) noexcept
{
    switch (value)
    {
#define FIREDODO_ONCE_PHASE_NAME(name) case RetainedOncePhase::name: return #name;
    FIREDODO_ONCE_PHASE_NAME(Inactive) FIREDODO_ONCE_PHASE_NAME(AcceptAllocation)
    FIREDODO_ONCE_PHASE_NAME(AcceptRequest) FIREDODO_ONCE_PHASE_NAME(RequestGuard)
    FIREDODO_ONCE_PHASE_NAME(GeometryPending) FIREDODO_ONCE_PHASE_NAME(RasterInputs)
    FIREDODO_ONCE_PHASE_NAME(RasterAllocation) FIREDODO_ONCE_PHASE_NAME(RasterCreate)
    FIREDODO_ONCE_PHASE_NAME(RasterRecord) FIREDODO_ONCE_PHASE_NAME(RasterSnapshot)
    FIREDODO_ONCE_PHASE_NAME(RasterReadbackCreate) FIREDODO_ONCE_PHASE_NAME(RasterReadbackRecord)
    FIREDODO_ONCE_PHASE_NAME(RasterDepthReadbackCreate) FIREDODO_ONCE_PHASE_NAME(RasterDepthReadbackRecord)
    FIREDODO_ONCE_PHASE_NAME(RasterBeforeExecuteGuard) FIREDODO_ONCE_PHASE_NAME(RasterSubmitAndSeal)
    FIREDODO_ONCE_PHASE_NAME(RasterMarkSubmitted) FIREDODO_ONCE_PHASE_NAME(RasterWait)
    FIREDODO_ONCE_PHASE_NAME(RasterInspect) FIREDODO_ONCE_PHASE_NAME(RasterDepthInspect)
    FIREDODO_ONCE_PHASE_NAME(RasterValidate) FIREDODO_ONCE_PHASE_NAME(LightingInputs)
    FIREDODO_ONCE_PHASE_NAME(LightingAllocation) FIREDODO_ONCE_PHASE_NAME(LightingAdopt)
    FIREDODO_ONCE_PHASE_NAME(LightingCommandsCreate) FIREDODO_ONCE_PHASE_NAME(LightingCommandsBegin)
    FIREDODO_ONCE_PHASE_NAME(LightingSceneRecord) FIREDODO_ONCE_PHASE_NAME(LightingRecord)
    FIREDODO_ONCE_PHASE_NAME(LightingReadbackCreate) FIREDODO_ONCE_PHASE_NAME(LightingReadbackRecord)
    FIREDODO_ONCE_PHASE_NAME(LightingBeforeExecuteGuard) FIREDODO_ONCE_PHASE_NAME(LightingSubmit)
    FIREDODO_ONCE_PHASE_NAME(LightingWait) FIREDODO_ONCE_PHASE_NAME(LightingInspect)
    FIREDODO_ONCE_PHASE_NAME(LightingValidate) FIREDODO_ONCE_PHASE_NAME(FinalValidate)
    FIREDODO_ONCE_PHASE_NAME(Complete) FIREDODO_ONCE_PHASE_NAME(Failed)
    FIREDODO_ONCE_PHASE_NAME(CloseCancel) FIREDODO_ONCE_PHASE_NAME(CloseUncertain)
    FIREDODO_ONCE_PHASE_NAME(CloseLightingWait) FIREDODO_ONCE_PHASE_NAME(CloseRasterWait)
    FIREDODO_ONCE_PHASE_NAME(ClosePoisoned) FIREDODO_ONCE_PHASE_NAME(CloseRendererRelease)
    FIREDODO_ONCE_PHASE_NAME(CloseRequest) FIREDODO_ONCE_PHASE_NAME(Closed)
    FIREDODO_ONCE_PHASE_NAME(TextureMipPrepare) FIREDODO_ONCE_PHASE_NAME(TextureMipWait)
    FIREDODO_ONCE_PHASE_NAME(CloseTextureMips)
#undef FIREDODO_ONCE_PHASE_NAME
    }
    return "Unknown";
}
inline const char* retainedOncePlaneName(RetainedOncePlane value) noexcept
{
    switch (value)
    {
    case RetainedOncePlane::None: return "None";
    case RetainedOncePlane::GBuffer0: return "GBuffer0";
    case RetainedOncePlane::GBuffer1: return "GBuffer1";
    case RetainedOncePlane::GBuffer2: return "GBuffer2";
    case RetainedOncePlane::Depth: return "Depth";
    case RetainedOncePlane::Lighting: return "Lighting";
    }
    return "Unknown";
}
// Current Job uses the non-PBR lighting PS: depth>=1 writes RGBA0, otherwise
// alpha1. Raster has already validated full finite depth in [0,1]. This is an
// aggregate sample contract, not per-pixel image parity.
inline bool retainedOnceLightingPixelsValid(const CloudReadbackStats& stats,std::uint64_t pixels,
    std::uint64_t activeDepth,const CloudReadbackAlphaStats& alpha) noexcept
{
    return pixels!=0 && stats.pixels==pixels && stats.finite && activeDepth<=pixels &&
        alpha.onePixels==activeDepth && alpha.zeroPixels==pixels-activeDepth &&
        stats.nonzeroPixels==activeDepth;
}
struct RetainedGrassOnceStats
{
    bool textureMipsRequested = false, textureMipsPrepared = false;
    NativeFinalizedSamplingPolicy textureSamplingPolicy = NativeFinalizedSamplingPolicy::PreserveCaptured;
    NativeFinalizedOnceTextureSource textureSourceMode = NativeFinalizedOnceTextureSource::FrozenCpu;
    bool textureMemoRequested = false;
    bool passed = false, gbufferSubmitted = false, lightingSubmitted = false;
    bool readbacksVerified = false, gbufferVerified = false, lightingVerified = false, lightingRequested = false;
    std::array<CloudReadbackStats, 3> gbuffer{};
    CloudReadbackStats depth{}, lighting{};
    std::uint32_t width = 0, height = 0;
    std::uint64_t sourceFrame = 0;
    std::size_t sourceDraws = 0, vertices = 0, indices = 0, textures = 0;
    HRESULT failure = S_OK;
    RetainedOncePhase phase = RetainedOncePhase::Inactive, failurePhase = RetainedOncePhase::Inactive;
    RetainedOncePlane plane = RetainedOncePlane::None, failurePlane = RetainedOncePlane::None;
    RetainedOncePhase closeFailurePhase = RetainedOncePhase::Inactive;
    RetainedOncePlane closeFailurePlane = RetainedOncePlane::None;
    // Raw first terminal return, distinct from the existing normalized failure.
    bool failureRecorded = false, rasterSubmitAttempted = false, lightingSubmitAttempted = false;
    HRESULT failureHRESULT = S_OK, closeResultHRESULT = S_OK, closeFailureHRESULT = S_OK;
    bool closeFailureRecorded = false;
    std::array<bool, 3> gbufferInspectAttempted{}, gbufferInspectSucceeded{};
    std::array<HRESULT, 3> gbufferInspectHRESULT{{S_FALSE, S_FALSE, S_FALSE}};
    bool depthInspectAttempted = false, depthInspectSucceeded = false;
    bool lightingInspectAttempted = false, lightingInspectSucceeded = false;
    HRESULT depthInspectHRESULT = S_FALSE, lightingInspectHRESULT = S_FALSE;
    std::uint64_t diffuseZeroAlphaPixels = 0, normalMaterialAlphaPixels = 0, rasterCoveragePixels = 0;
    RetainedOncePlane rasterCoveragePlane = RetainedOncePlane::None;
    std::uint64_t depthActivePixels = 0, lightingZeroAlphaPixels = 0, lightingOneAlphaPixels = 0;
};

class RetainedGrassOnceJob
{
    enum class Stage { Geometry, Raster, Lighting, Complete, Failed };
    struct State
    {
        // This wrapper outlives every renderer resource borrowing its packet.
        RetainedGrassOnceRequest request;
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
        std::unique_ptr<NativeFinalizedOnceTextures> finalizedTextures;
        std::unique_ptr<GrassRenderer> renderer;
        std::array<CloudReadback, 3> readbacks{};
        CloudReadback depthReadback;
        TerrainOutputSnapshot outputSnapshot;
        std::unique_ptr<TerrainSceneFrameOwner> sceneOwner;
        std::unique_ptr<TerrainDeferredSceneFrame> scene;
        std::unique_ptr<TerrainLightingDiagnosticFrame> lighting;
        std::unique_ptr<CloudCommandContext> sceneCommands;
        CloudReadback lightingReadback;
        Stage stage = Stage::Geometry;
        bool rasterInFlight = false, lightingInFlight = false, uncertain = false, closing = false;
    };
    std::unique_ptr<State> m;
    RetainedOnceKey mKey{};
    NativeOnceResult mResult = NativeOnceResult::Inactive;
    RetainedGrassOnceStats mStats{};
    bool mAttempted = false;

    std::uint32_t coverage() const noexcept
        { return Opaque | (mKey.kind == NativeOnceKind::Grass ? Alpha : 0u); }
    void phase(RetainedOncePhase value, RetainedOncePlane plane = RetainedOncePlane::None) noexcept
        { mStats.phase = value; mStats.plane = plane; }
    void observeFailure(HRESULT hr) noexcept
    {
        if (!mStats.failureRecorded)
        {
            mStats.failureRecorded = true; mStats.failureHRESULT = hr;
            mStats.failurePhase = mStats.phase; mStats.failurePlane = mStats.plane;
        }
    }
    HRESULT observeClose(HRESULT hr, bool failure = false) noexcept
    {
        mStats.closeResultHRESULT = hr;
        if (failure)
        {
            if (!mStats.closeFailureRecorded)
            {
                mStats.closeFailureRecorded = true; mStats.closeFailureHRESULT = hr;
                mStats.closeFailurePhase = mStats.phase; mStats.closeFailurePlane = mStats.plane;
            }
            observeFailure(hr);
        }
        return hr;
    }
    NativeOnceResult failed(HRESULT hr, bool uncertain = false) noexcept
    {
        observeFailure(hr);
        mResult = NativeOnceResult::Failed; mStats.failure = FAILED(hr) ? hr : E_FAIL;
        phase(RetainedOncePhase::Failed);
        if (m)
        {
            m->stage = Stage::Failed;
            if (uncertain)
            {
                m->uncertain = true;
                if (m->finalizedTextures) m->finalizedTextures->poisonUncertainSubmission(mStats.failure);
            }
            (void)m->request.fail(mKey, mStats.failure, uncertain);
        }
        return mResult;
    }
    HRESULT recordRaster(std::uint64_t epoch, std::uint64_t frame)
    {
        phase(RetainedOncePhase::RasterInputs);
        const auto* source = m->request.source(); const auto* view = m->request.view();
        if (!source || !view) return E_UNEXPECTED;
        phase(RetainedOncePhase::RasterAllocation);
        m->renderer = std::make_unique<GrassRenderer>();
        TerrainPipelineConfig config; config.layout = CloudTargetLayout::ViewerHDR;
        const auto mode = mKey.kind == NativeOnceKind::Simple ? TexturedMeshMode::OpaqueSimple : TexturedMeshMode::GrassMask;
        std::string diagnostics;
        const auto* prepared = m->finalizedTextures ? nullptr : m->request.texturesForAdoption();
        auto* cache = prepared ? prepared->cache() : nullptr;
        auto* finalized = m->finalizedTextures ? m->finalizedTextures->earlyBindingsForAdoption() : nullptr;
        if (m->finalizedTextures && !finalized) return E_UNEXPECTED; // Never fall back to CPU upload.
        phase(RetainedOncePhase::RasterCreate);
        HRESULT hr = m->renderer->create(m->device.Get(), m->queue.Get(), config, *source,
            &diagnostics, mode, cache, m->request.geometry(),
            m->finalizedTextures ? nullptr : m->request.texturesForAdoption(),
            finalized);
        if (hr != S_OK) return hr;
        phase(RetainedOncePhase::RasterRecord);
        hr = m->renderer->record(*source, *view);
        if (hr != S_OK) return hr;
        if (mStats.lightingRequested)
        {
            phase(RetainedOncePhase::RasterSnapshot);
            hr = m->renderer->snapshot(m->outputSnapshot);
            if (hr != S_OK) return hr;
        }
        for (unsigned i = 0; i < m->readbacks.size(); ++i)
        {
            const auto plane = static_cast<RetainedOncePlane>(static_cast<unsigned>(RetainedOncePlane::GBuffer0) + i);
            phase(RetainedOncePhase::RasterReadbackCreate, plane);
            hr = m->readbacks[i].create(m->device.Get(), m->renderer->output(i), view->width, view->height);
            if (hr == S_OK)
            {
                phase(RetainedOncePhase::RasterReadbackRecord, plane);
                hr = m->readbacks[i].record(m->renderer->readbackCommands(), m->renderer->output(i));
            }
            if (hr != S_OK) return hr;
        }
        phase(RetainedOncePhase::RasterDepthReadbackCreate, RetainedOncePlane::Depth);
        hr = m->depthReadback.create(m->device.Get(), m->renderer->depthOutput(), view->width, view->height);
        if (hr == S_OK)
        {
            phase(RetainedOncePhase::RasterDepthReadbackRecord, RetainedOncePlane::Depth);
            hr = m->depthReadback.record(m->renderer->readbackCommands(), m->renderer->depthOutput());
        }
        if (hr != S_OK) return hr;
        // Shader compilation/allocation can be lengthy. Recheck reset/removal
        // after recording and immediately before the actual Execute boundary.
        phase(RetainedOncePhase::RasterBeforeExecuteGuard);
        hr = m->request.poll(mKey, epoch, frame);
        if (hr != S_OK) return hr;
        // Every failure from this point may follow a real Execute. Keep all
        // commands/readbacks and poison both texture and geometry evidence.
        m->uncertain = true;
        phase(RetainedOncePhase::RasterSubmitAndSeal);
        mStats.rasterSubmitAttempted = true;
        if (m->finalizedTextures) m->finalizedTextures->executionPossible();
        hr = m->renderer->submit();
        if (hr != S_OK) return hr;
        m->rasterInFlight = true; mStats.gbufferSubmitted = true;
        // The private session, not any renderer-local scalar, owns this DIRECT
        // domain. Signal its real tail after the raster Execute and all seals.
        if (m->finalizedTextures)
        {
            hr = m->finalizedTextures->submitted();
            if (hr != S_OK) return hr;
        }
        phase(RetainedOncePhase::RasterMarkSubmitted);
        hr = m->request.markSubmitted(mKey);
        if (hr != S_OK) return hr;
        m->uncertain = false; m->stage = Stage::Raster;
        phase(RetainedOncePhase::RasterWait); return S_OK;
    }
    HRESULT inspectRaster()
    {
        phase(RetainedOncePhase::RasterInputs);
        const auto* view = m->request.view();
        if (!view) return E_UNEXPECTED;
        CloudReadbackAlphaStats diffuseAlpha{}, normalAlpha{};
        CloudReadbackDepthStats depth{};
        for (unsigned i = 0; i < mStats.gbuffer.size(); ++i)
        {
            phase(RetainedOncePhase::RasterInspect,
                static_cast<RetainedOncePlane>(static_cast<unsigned>(RetainedOncePlane::GBuffer0) + i));
            mStats.gbufferInspectAttempted[i] = true;
            const auto hr = m->readbacks[i].inspect(mStats.gbuffer[i],
                i == 0 ? &diffuseAlpha : i == 2 ? &normalAlpha : nullptr);
            mStats.gbufferInspectHRESULT[i] = hr; mStats.gbufferInspectSucceeded[i] = hr == S_OK;
            if (hr != S_OK) return hr;
        }
        mStats.diffuseZeroAlphaPixels = diffuseAlpha.zeroPixels;
        mStats.normalMaterialAlphaPixels = normalAlpha.materialPixels;
        // ViewerHDR is RGBA8/RGBA16 UNORM. Shader alpha markers are 0/.34;
        // shared clear alpha cannot match the selected witness across the .17 gap.
        const bool normalWitness = view->clear[3] <= .17f;
        mStats.rasterCoveragePlane = normalWitness ? RetainedOncePlane::GBuffer2 : RetainedOncePlane::GBuffer0;
        mStats.rasterCoveragePixels = normalWitness ? normalAlpha.materialPixels : diffuseAlpha.zeroPixels;
        phase(RetainedOncePhase::RasterDepthInspect, RetainedOncePlane::Depth);
        mStats.depthInspectAttempted = true;
        const auto hr = m->depthReadback.inspect(mStats.depth,nullptr,&depth);
        mStats.depthActivePixels = depth.activePixels;
        mStats.depthInspectHRESULT = hr; mStats.depthInspectSucceeded = hr == S_OK;
        if (hr != S_OK) return hr;
        phase(RetainedOncePhase::RasterValidate);
        const auto pixels = static_cast<std::uint64_t>(mStats.width) * mStats.height;
        const auto& a = mStats.gbuffer[0]; const auto& b = mStats.gbuffer[1]; const auto& c = mStats.gbuffer[2];
        const bool zeroClear = view->clear[0] == 0.f && view->clear[1] == 0.f && view->clear[2] == 0.f && view->clear[3] == 0.f;
        mStats.gbufferVerified = a.pixels == pixels && a.finite && mStats.rasterCoveragePixels > 0 &&
            b.pixels == pixels && b.finite && (mKey.kind == NativeOnceKind::Simple || !zeroClear || b.nonzeroPixels == 0) &&
            c.pixels == pixels && c.finite && c.nonzeroPixels > 0 && mStats.depth.pixels == pixels &&
            mStats.depth.finite && mStats.depth.minimum >= 0.f && mStats.depth.maximum <= 1.f;
        return mStats.gbufferVerified ? S_OK : E_FAIL;
    }
    HRESULT recordLighting(std::uint64_t epoch, std::uint64_t currentFrame)
    {
        phase(RetainedOncePhase::LightingInputs);
        const auto* parameters = m->request.lighting(); const auto* source = m->request.source();
        if (!parameters || !source) return E_UNEXPECTED;
        Frame frame; frame.number = source->identity().frame; frame.reset = Reset::FirstFrame; frame.preExposure = parameters->preExposure;
        const Extent extent{mStats.width, mStats.height}; TerrainSceneInput input;
        phase(RetainedOncePhase::LightingAllocation);
        m->sceneOwner = std::make_unique<TerrainSceneFrameOwner>();
        m->scene = std::make_unique<TerrainDeferredSceneFrame>();
        m->lighting = std::make_unique<TerrainLightingDiagnosticFrame>();
        m->sceneCommands = std::make_unique<CloudCommandContext>();
        phase(RetainedOncePhase::LightingAdopt);
        if (!m->sceneOwner->adopt(std::move(m->outputSnapshot), frame, extent, input, coverage())) return E_INVALIDARG;
        phase(RetainedOncePhase::LightingCommandsCreate);
        HRESULT hr = m->sceneCommands->create(m->device.Get(), m->queue.Get());
        if (hr == S_OK)
        { phase(RetainedOncePhase::LightingCommandsBegin); hr = m->sceneCommands->begin(); }
        if (hr == S_OK)
        { phase(RetainedOncePhase::LightingSceneRecord); hr = m->scene->record(m->device.Get(), m->sceneCommands->list(), input); }
        std::string diagnostics;
        if (hr == S_OK)
        {
            phase(RetainedOncePhase::LightingRecord);
            hr = m->lighting->record(m->device.Get(), m->sceneCommands->list(), *m->scene, *parameters, &diagnostics);
        }
        if (hr == S_OK)
        { phase(RetainedOncePhase::LightingReadbackCreate, RetainedOncePlane::Lighting); hr = m->lightingReadback.create(m->device.Get(), m->lighting->color(), mStats.width, mStats.height); }
        if (hr == S_OK)
        { phase(RetainedOncePhase::LightingReadbackRecord, RetainedOncePlane::Lighting); hr = m->lightingReadback.record(m->sceneCommands->list(), m->lighting->color()); }
        if (hr != S_OK) return hr;
        phase(RetainedOncePhase::LightingBeforeExecuteGuard);
        hr = m->request.poll(mKey, epoch, currentFrame);
        if (hr != S_OK) return hr;
        m->uncertain = true;
        phase(RetainedOncePhase::LightingSubmit);
        mStats.lightingSubmitAttempted = true;
        hr = m->sceneCommands->submit();
        if (hr != S_OK) return hr;
        m->lightingInFlight = true; mStats.lightingSubmitted = true;
        m->uncertain = false; m->stage = Stage::Lighting;
        phase(RetainedOncePhase::LightingWait); return S_OK;
    }
    HRESULT inspectLighting()
    {
        phase(RetainedOncePhase::LightingInspect, RetainedOncePlane::Lighting);
        mStats.lightingInspectAttempted = true;
        CloudReadbackAlphaStats alpha{};
        const auto hr = m->lightingReadback.inspect(mStats.lighting,&alpha);
        mStats.lightingZeroAlphaPixels = alpha.zeroPixels;
        mStats.lightingOneAlphaPixels = alpha.onePixels;
        mStats.lightingInspectHRESULT = hr; mStats.lightingInspectSucceeded = hr == S_OK;
        if (hr != S_OK) return hr;
        phase(RetainedOncePhase::LightingValidate);
        const auto* source = m->request.source();
        mStats.lightingVerified = source && m->lighting->valid() && m->lighting->frame().number == source->identity().frame &&
            m->lighting->coverage() == coverage() && retainedOnceLightingPixelsValid(mStats.lighting,
                static_cast<std::uint64_t>(mStats.width) * mStats.height,mStats.depthActivePixels,alpha);
        return mStats.lightingVerified ? S_OK : E_FAIL;
    }
public:
    RetainedGrassOnceJob() = default;
    RetainedGrassOnceJob(const RetainedGrassOnceJob&) = delete;
    RetainedGrassOnceJob& operator=(const RetainedGrassOnceJob&) = delete;
    ~RetainedGrassOnceJob() { if (m) (void)m.release(); }

    HRESULT accept(ID3D12Device* device, ID3D12CommandQueue* queue, NativeCopyTextureCache& cache,
        ViewerTextureInbox& inbox, RetainedOnceKey key, std::uint64_t start, std::uint64_t frame,
        std::uint64_t deadline, std::size_t selectedSourceDrawCount, const GrassSnapshot& source,
        const GrassFrameView& view, const TerrainLightingParameters* lighting = nullptr,
        GrassGeometryCache* geometryCache = nullptr, bool generateTextureMips = false,
        const NativeFinalizedOnceTextureConfig* textureConfig = nullptr) noexcept
    {
        if (mAttempted || m) return HRESULT_FROM_WIN32(ERROR_BUSY);
        mAttempted = true;
        mStats.textureMipsRequested = generateTextureMips;
        mStats.textureSamplingPolicy = textureConfig ? textureConfig->samplingPolicy : NativeFinalizedSamplingPolicy::PreserveCaptured;
        mStats.textureSourceMode = textureConfig ? textureConfig->sourceMode : NativeFinalizedOnceTextureSource::FrozenCpu;
        mStats.textureMemoRequested = textureConfig && textureConfig->reuseCompletedOutputs;
        bool invalidSampling = !validNativeFinalizedOnceTextureSource(mStats.textureSourceMode) ||
            (!generateTextureMips && mStats.textureSourceMode != NativeFinalizedOnceTextureSource::FrozenCpu) ||
            (mStats.textureMemoRequested && (!generateTextureMips ||
                mStats.textureSourceMode != NativeFinalizedOnceTextureSource::PublishedCopy)) ||
            !validNativeFinalizedSamplingPolicy(mStats.textureSamplingPolicy) ||
            (!generateTextureMips && mStats.textureSamplingPolicy != NativeFinalizedSamplingPolicy::PreserveCaptured);
        if (!invalidSampling && mStats.textureSamplingPolicy == NativeFinalizedSamplingPolicy::GeneratedTrilinear)
        {
            invalidSampling = source.textures().empty();
            for (const auto& texture : source.textures())
                if (!nativeFinalizedSamplingSupportsFilter(mStats.textureSamplingPolicy, texture.filter)) invalidSampling = true;
        }
        if (invalidSampling || (generateTextureMips && source.identity().epoch != key.deviceEpoch))
        {
            observeFailure(E_INVALIDARG); mResult = NativeOnceResult::Failed;
            mStats.failure = E_INVALIDARG; phase(RetainedOncePhase::Failed); return E_INVALIDARG;
        }
        phase(RetainedOncePhase::AcceptAllocation);
        try
        {
            auto candidate = std::make_unique<State>();
            phase(RetainedOncePhase::AcceptRequest);
            auto hr = candidate->request.accept(device, queue, cache, inbox, key, start, frame,
                deadline, selectedSourceDrawCount, source, view, lighting, geometryCache);
            if (hr != S_OK && !candidate->request.created())
            { observeFailure(hr); mResult = NativeOnceResult::Failed; mStats.failure = hr; phase(RetainedOncePhase::Failed); return hr; }
            candidate->device = device; candidate->queue = queue; mKey = key;
            mStats.width = view.width; mStats.height = view.height; mStats.sourceFrame = source.identity().frame;
            mStats.sourceDraws = source.draws().size(); mStats.vertices = source.vertices().size();
            mStats.indices = source.indices().size(); mStats.textures = source.textures().size(); mStats.lightingRequested = lighting != nullptr;
            // Publish the retained owner before any new session allocation can
            // throw. The bridge must still see/close a successfully frozen
            // request and geometry if later mip preparation fails.
            m = std::move(candidate);
            if (hr == S_OK && generateTextureMips)
            {
                const bool published = mStats.textureSourceMode == NativeFinalizedOnceTextureSource::PublishedCopy;
                // Retain every original exact-N DIRECT hold while minting the
                // complete neutral-pin packet. No frame/yield can lose N.
                if (!published) hr = m->request.releaseEarlyTexturesForFinalization();
                if (hr == S_OK)
                {
                    phase(RetainedOncePhase::TextureMipPrepare);
                    m->finalizedTextures = std::make_unique<NativeFinalizedOnceTextures>();
                    hr = m->finalizedTextures->create(device, queue, key.deviceEpoch,
                        m->request.source()->textures(),
                        textureConfig ? *textureConfig : NativeFinalizedOnceTextureConfig{}, &cache);
                }
                if (hr == S_OK && published) hr = m->request.releaseEarlyTexturesForFinalization();
            }
            mResult = hr == S_OK ? NativeOnceResult::Pending : NativeOnceResult::Failed;
            mStats.failure = hr;
            if (hr != S_OK)
            {
                observeFailure(hr); phase(RetainedOncePhase::Failed);
                m->stage = Stage::Failed; (void)m->request.fail(key, hr);
            }
            else phase(RetainedOncePhase::GeometryPending);
            return hr;
        }
        catch (const std::bad_alloc&) { (void)failed(E_OUTOFMEMORY); return E_OUTOFMEMORY; }
        catch (...) { (void)failed(E_FAIL); return E_FAIL; }
    }

    NativeOnceResult poll(RetainedOnceKey key, std::uint64_t epoch, std::uint64_t frame) noexcept
    {
        if (!m) return mResult;
        if (key != mKey) return NativeOnceResult::Failed; // No mutation of another owner's result.
        if (mResult == NativeOnceResult::Failed || m->closing) return mResult;
        // Submitted here is the FINAL verified result, not the request's
        // earlier GPU-in-flight stage. A late acknowledgement cannot expire
        // an already completed diagnostic or cause another submission.
        if (m->stage == Stage::Complete) return mResult;
        try
        {
            phase(RetainedOncePhase::RequestGuard);
            const auto guard = m->request.poll(key, epoch, frame);
            if (guard != S_OK && guard != E_PENDING) return failed(guard);
            if (m->stage == Stage::Geometry)
            {
                if (m->finalizedTextures)
                {
                    phase(RetainedOncePhase::TextureMipPrepare);
                    const auto textures = m->finalizedTextures->poll(frame);
                    if (textures != S_OK && textures != E_PENDING)
                        return failed(textures, FAILED(m->finalizedTextures->failureReason()));
                    if (textures == E_PENDING) { phase(RetainedOncePhase::TextureMipWait); return NativeOnceResult::Pending; }
                    mStats.textureMipsPrepared = true;
                }
                if (guard == E_PENDING) { phase(RetainedOncePhase::GeometryPending); return NativeOnceResult::Pending; }
                const auto hr = recordRaster(epoch, frame);
                if (hr != S_OK) return failed(hr, m->uncertain || (m->renderer && m->renderer->poisoned()));
                return NativeOnceResult::Pending;
            }
            if (m->stage == Stage::Raster)
            {
                phase(RetainedOncePhase::RasterWait);
                const auto ready = m->renderer->ready();
                if (ready == E_PENDING) return NativeOnceResult::Pending;
                if (ready != S_OK) return failed(ready, true);
                m->rasterInFlight = false;
                if (m->finalizedTextures)
                {
                    const auto textures = m->finalizedTextures->poll(frame);
                    if (textures != S_OK && textures != E_PENDING) return failed(textures, true);
                    if (!m->finalizedTextures->telemetry().tailObserved) return NativeOnceResult::Pending;
                }
                auto hr = inspectRaster();
                if (hr != S_OK) return failed(hr);
                if (mStats.lightingRequested)
                {
                    hr = recordLighting(epoch, frame);
                    if (hr != S_OK) return failed(hr, m->uncertain || (m->sceneCommands && m->sceneCommands->poisoned()));
                    return NativeOnceResult::Pending;
                }
                mStats.lightingVerified = true;
            }
            else if (m->stage == Stage::Lighting)
            {
                phase(RetainedOncePhase::LightingWait);
                const auto ready = m->sceneCommands->ready();
                if (ready == E_PENDING) return NativeOnceResult::Pending;
                if (ready != S_OK) return failed(ready, true);
                m->lightingInFlight = false;
                const auto hr = inspectLighting();
                if (hr != S_OK) return failed(hr);
            }
            phase(RetainedOncePhase::FinalValidate);
            mStats.passed = mStats.gbufferVerified && mStats.lightingVerified;
            mStats.readbacksVerified = mStats.passed;
            if (!mStats.passed) return failed(E_FAIL);
            m->stage = Stage::Complete; mResult = NativeOnceResult::Submitted;
            phase(RetainedOncePhase::Complete); return mResult;
        }
        catch (const std::bad_alloc&) { return failed(E_OUTOFMEMORY, m->uncertain); }
        catch (...) { return failed(E_FAIL, m->uncertain); }
    }

    HRESULT closeNonBlocking() noexcept
    {
        if (!m) return S_OK;
        m->closing = true;
        if (mResult == NativeOnceResult::Pending)
        {
            phase(RetainedOncePhase::CloseCancel); observeFailure(E_ABORT);
            mResult = NativeOnceResult::Failed; mStats.failure = E_ABORT;
            (void)m->request.cancel(mKey);
        }
        if (m->uncertain)
        { phase(RetainedOncePhase::CloseUncertain); return observeClose(FAILED(mStats.failure) ? mStats.failure : E_FAIL, true); }
        if (m->lightingInFlight)
        {
            phase(RetainedOncePhase::CloseLightingWait);
            const auto hr = m->sceneCommands->ready();
            if (hr == E_PENDING) return observeClose(S_FALSE);
            if (hr != S_OK) { (void)observeClose(hr, true); (void)failed(hr, true); return hr; }
            m->lightingInFlight = false;
        }
        if (m->rasterInFlight)
        {
            phase(RetainedOncePhase::CloseRasterWait);
            const auto hr = m->renderer->ready();
            if (hr == E_PENDING) return observeClose(S_FALSE);
            if (hr != S_OK) { (void)observeClose(hr, true); (void)failed(hr, true); return hr; }
            m->rasterInFlight = false;
        }
        // A poisoned recorder may retain State/binding borrows internally even
        // before submit. Do not delete its outer wrapper behind those borrows.
        if (m->renderer && m->renderer->poisoned())
        { phase(RetainedOncePhase::ClosePoisoned); (void)observeClose(E_FAIL, true); (void)failed(E_FAIL, true); return E_FAIL; }
        phase(RetainedOncePhase::CloseRendererRelease);
        m->renderer.reset();
        if (m->finalizedTextures)
        {
            // This also resolves an unused reservation with a real queue tail.
            // COPY/COMPUTE and owned DIRECT completion must all retire before
            // the source request/cache prerequisite can be released.
            phase(RetainedOncePhase::CloseTextureMips);
            const auto closed = m->finalizedTextures->closeNonBlocking();
            if (closed != S_OK) return observeClose(closed, FAILED(closed));
            m->finalizedTextures.reset();
        }
        phase(RetainedOncePhase::CloseRequest);
        const auto closed = m->request.closeNonBlocking();
        if (closed != S_OK) return observeClose(closed, FAILED(closed));
        m.reset(); phase(RetainedOncePhase::Closed); return observeClose(S_OK); // Preserve Submitted final result for acknowledgement.
    }
    bool created() const noexcept { return m != nullptr; }
    RetainedOnceKey key() const noexcept { return mKey; }
    NativeOnceResult result() const noexcept { return mResult; }
    RetainedGrassOnceRequest* request() noexcept { return m ? &m->request : nullptr; }
    const RetainedGrassOnceRequest* request() const noexcept { return m ? &m->request : nullptr; }
    GrassRenderer* renderer() noexcept { return m ? m->renderer.get() : nullptr; }
    const GrassRenderer* renderer() const noexcept { return m ? m->renderer.get() : nullptr; }
    NativeFinalizedOnceTextures* finalizedTextures() noexcept { return m ? m->finalizedTextures.get() : nullptr; }
    const NativeFinalizedOnceTextures* finalizedTextures() const noexcept { return m ? m->finalizedTextures.get() : nullptr; }
    const RetainedGrassOnceStats& stats() const noexcept { return mStats; }
    const CloudReadback* readback(unsigned plane) const noexcept
    { return m ? (plane < 3 ? &m->readbacks[plane] : plane == 3 ? &m->depthReadback : nullptr) : nullptr; }
    const CloudReadback* lightingReadback() const noexcept { return m && mStats.lightingRequested ? &m->lightingReadback : nullptr; }
};
}
