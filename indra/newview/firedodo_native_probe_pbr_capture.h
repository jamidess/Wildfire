// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// CPU-owned bounded PBR contribution from an actual local probe invocation.
#pragma once
#include "firedodo_native_probe_source_limits.h"
#include "firedodo_native_probe_source_identity.h"
#include "firedodo_native_reflection_probe_source_capture.h"
#include "firedodo_native_pbr_mesh.h"
#include "firedodo_native_legacy_material.h"
#include "firedodo_native_fullbright.h"
#include "firedodo_native_fullbright_shiny.h"
#include "firedodo_native_probe_bump.h"
#include "firedodo_native_post_bump.h"
#include "firedodo_native_probe_environment.h"
#include "firedodo_native_grass.h"
#include "firedodo_native_spatial_probe.h"
#include "firedodo_native_lighting_projection.h"
#include <memory>
#include <string>

namespace firedodo_native
{
struct ProbePbrCapturedBatch
{
    PbrMeshSnapshot geometry;
    GrassFrameView view;
    std::size_t drawn=0,staticDraws=0,riggedDraws=0,paletteSkips=0;
    bool observed=false;
};

struct ProbeSimpleCapturedBatch
{
    GrassSnapshot geometry;
    GrassFrameView view;
    std::size_t drawn=0,staticDraws=0,riggedDraws=0,paletteSkips=0;
    bool observed=false;
};

struct ProbeLegacyCapturedBatch
{
    LegacyMaterialSnapshot geometry;
    GrassFrameView view;
    std::size_t drawn=0,staticDraws=0,riggedDraws=0,paletteSkips=0;
    std::uint32_t seenPasses=0;
    bool observed=false;
    static constexpr std::uint32_t expectedPasses=0x00ffffffu;
};

struct ProbeFullbrightCapturedBatch
{
    FullbrightSnapshot geometry;
    GrassFrameView view;
    std::size_t drawn=0,staticDraws=0,riggedDraws=0;
    // Indexed texture runs can expand one completed physical GL draw into
    // several owned native draws. Do not conflate the two counts.
    std::size_t physicalDraws=0,staticPhysical=0,riggedPhysical=0;
    std::uint32_t seenPhases=0;
    bool observed=false;
    static constexpr std::uint32_t expectedPhases=3;
};

struct ProbeShinyCapturedBatch
{
    FullbrightShinySnapshot geometry;
    GrassFrameView view;
    std::array<float,9> environmentTransform{};
    std::size_t drawn=0,staticDraws=0,riggedDraws=0;
    std::size_t physicalDraws=0,staticPhysical=0,riggedPhysical=0;
    std::uint32_t seenPhases=0;
    bool observed=false;
    static constexpr std::uint32_t expectedPhases=3;
};

template<class Geometry> struct ProbeBumpPhaseCapturedBatch
{
    Geometry geometry;
    GrassFrameView view;
    // Both pools submit exactly one native draw per completed physical draw.
    std::size_t drawn=0,staticDraws=0,riggedDraws=0;
    std::uint32_t seenPhases=0;
    bool observed=false;
    static constexpr std::uint32_t expectedPhases=3;
};
using ProbeBumpCapturedBatch=ProbeBumpPhaseCapturedBatch<LegacyMaterialSnapshot>;
using ProbePostBumpCapturedBatch=ProbeBumpPhaseCapturedBatch<PostBumpSnapshot>;

// Owns PBR opaque/mask and, in the explicit bounded opaque domain, SIMPLE
// opaque/mask. Never certifies a complete GL local face. Other scene families
// and native publication leases remain separate dependencies.
struct ProbePbrCapturedFace
{
    Id ticket=0;
    ProbeSourceContext source;
    ReflectionProbeUpdateConfig config;
    ReflectionProbeFaceObservation camera;
    ProbeSourceSelectionObservation selection;
    SpatialProbeVolumeSnapshot spatial;
    TerrainLightingParameters lighting;
    TerrainPbrLightingSnapshot pbr;
    std::array<ProbePbrCapturedBatch,2> batches;
    std::array<ProbeSimpleCapturedBatch,2> simpleBatches;
    ProbeLegacyCapturedBatch legacyBatch;
    std::array<ProbeFullbrightCapturedBatch,2> fullbrightBatches;
    ProbeShinyCapturedBatch shinyBatch;
    ProbeBumpCapturedBatch bumpBatch;
    ProbePostBumpCapturedBatch postBumpBatch;
    ProbeEnvironmentBatch environment;
    std::size_t payloadBytes=0;
    std::size_t payloadByteLimit=ProbeSourcePayloadLimits::maxFaceBytes;
    bool lightingObserved=false;
    static constexpr bool fullSceneComplete=false,nativeReplayReady=false;
};

// Charge original payload before making another copy. Shared geometry owners
// and the registry use the same checked aggregate bound as the collector.
template<class Geometry>
inline bool probeSourceGeometryPayload(const Geometry& geometry,const GrassFrameView& view,
    std::size_t& bytes,std::size_t limit=ProbeSourcePayloadLimits::maxFaceBytes,
    SharedMipChargeTracker* tracker=nullptr)
{
    bytes=0;
    SharedMipChargeTracker localTracker;
    auto& activeTracker=tracker?*tracker:localTracker;
    const auto add=[&](std::size_t count,std::size_t stride=1) {
        if(!stride || bytes>limit || count>(limit-bytes)/stride)return false;bytes+=count*stride;return true;
    };
    if(!add(geometry.vertices().size(),sizeof(geometry.vertices()[0])) ||
        !add(geometry.indices().size(),sizeof(geometry.indices()[0])) ||
        !add(geometry.draws().size(),sizeof(geometry.draws()[0])))return false;
    for(const auto& texture:geometry.textures())for(const auto& mip:texture.mips)
        if(!activeTracker.charge(mip.bytes,add))return false;
    for(const auto& matrix:view.matrices)
        if(!add(1,sizeof(matrix)) || !add(matrix.skin.joints.size(),sizeof(std::array<float,12>)))return false;
    return true;
}

inline bool probeSourceLegacyPayload(const LegacyMaterialSnapshot& geometry,const GrassFrameView& view,
    std::size_t& bytes,std::size_t limit=ProbeSourcePayloadLimits::maxFaceBytes,
    SharedMipChargeTracker* tracker=nullptr)
{
    if(!probeSourceGeometryPayload(geometry,view,bytes,limit,tracker) ||
        geometry.samplerTextureIndices().size()>(limit-bytes)/sizeof(std::uint32_t))return false;
    bytes+=geometry.samplerTextureIndices().size()*sizeof(std::uint32_t);return true;
}

inline bool probeSourceFullbrightPayload(const FullbrightSnapshot& geometry,const GrassFrameView& view,
    std::size_t& bytes,std::size_t limit=ProbeSourcePayloadLimits::maxFaceBytes,
    SharedMipChargeTracker* tracker=nullptr)
{
    if(!probeSourceGeometryPayload(geometry,view,bytes,limit,tracker) ||
        geometry.states().size()>(limit-bytes)/sizeof(FullbrightDrawState))return false;
    bytes+=geometry.states().size()*sizeof(FullbrightDrawState);
    if(geometry.samplerTextureIndices().size()>(limit-bytes)/sizeof(std::uint32_t))return false;
    bytes+=geometry.samplerTextureIndices().size()*sizeof(std::uint32_t);return true;
}

inline bool probeSourceShinyPayload(const FullbrightShinySnapshot& geometry,const GrassFrameView& view,
    std::size_t& bytes,std::size_t limit=ProbeSourcePayloadLimits::maxFaceBytes,
    SharedMipChargeTracker* tracker=nullptr)
{
    if(!probeSourceGeometryPayload(geometry.geometry(),view,bytes,limit,tracker) ||
        geometry.states().size()>(limit-bytes)/sizeof(FullbrightShinyDrawState))return false;
    bytes+=geometry.states().size()*sizeof(FullbrightShinyDrawState);return true;
}

inline bool probeSourcePostBumpPayload(const PostBumpSnapshot& geometry,const GrassFrameView& view,
    std::size_t& bytes,std::size_t limit=ProbeSourcePayloadLimits::maxFaceBytes,
    SharedMipChargeTracker* tracker=nullptr)
{
    if(!probeSourceGeometryPayload(geometry,view,bytes,limit,tracker) ||
        geometry.states().size()>(limit-bytes)/sizeof(PostBumpDrawState))return false;
    bytes+=geometry.states().size()*sizeof(PostBumpDrawState);
    if(geometry.samplerTextureIndices().size()>(limit-bytes)/sizeof(std::uint32_t))return false;
    bytes+=geometry.samplerTextureIndices().size()*sizeof(std::uint32_t);return true;
}

class ProbePbrViewerCapture
{
    std::unique_ptr<ProbePbrCapturedFace> mCurrent;
    std::shared_ptr<const ProbePbrCapturedFace> mSealed;
    std::string mDiagnostic;
    bool mFailed=false,mCamera=false;
    std::size_t mEnvironmentReserved=0;
    GlSkyTextureFaceCache mTextureCache;
    SharedMipChargeTracker mChargedMips;
    SharedMipChargeTracker mPendingEnvironmentMips;
    static unsigned slot(PbrMeshMode mode) {return mode==PbrMeshMode::AlphaMask?1u:0u;}
    static bool emptyCube(const WaterProbeSnapshot& value)
    {return !value.frame()&&!value.resource()&&!value.revision()&&!value.arrayCubes()&&value.mips().empty();}
    void clearFaceTracking() noexcept
    {
        mTextureCache.clearFaceCharges();
        mChargedMips.clear();
        mPendingEnvironmentMips.clear();
    }
    bool commitChargedPayload(std::size_t bytes,SharedMipChargeTracker& candidateMips) noexcept
    {
        if(!ProbeSourcePayloadLimits::validFaceBytes(byteLimit()) || mCurrent->payloadBytes>byteLimit())
            return false;
        std::size_t reclaimed=mPendingEnvironmentMips.overlapBytes(candidateMips);
        if(reclaimed>mEnvironmentReserved)reclaimed=mEnvironmentReserved;
        if(reclaimed>bytes)reclaimed=bytes;
        const std::size_t netBytes=bytes-reclaimed;
        if(netBytes>remainingPayloadBytes())return false;
        mEnvironmentReserved-=reclaimed;
        mPendingEnvironmentMips.subtract(candidateMips);
        mCurrent->payloadBytes+=netBytes;
        mChargedMips=std::move(candidateMips);
        return true;
    }
    template<class BatchRef>
    bool captureEnvironmentImpl(BatchRef&& batch) noexcept
    {
        if(!active() || !capturesEnvironment())return false;
        try
        {
            SharedMipChargeTracker candidateMips=mChargedMips;
            std::size_t bytes=0;
            if(mCurrent->environment.observed || !probeEnvironmentBatchValid(batch,mCurrent->camera) ||
                (mCurrent->lightingObserved && batch.skyPolicy.classicMode!=mCurrent->lighting.classicMode) ||
                !probeEnvironmentPayload(batch,bytes,byteLimit(),&candidateMips) || mEnvironmentReserved>mCurrent->payloadBytes ||
                mCurrent->payloadBytes-mEnvironmentReserved>byteLimit() ||
                bytes>byteLimit()-(mCurrent->payloadBytes-mEnvironmentReserved))
            {fail(PbrMeshMode::Opaque,"local-environment-census-state-or-payload");return false;}
            const std::size_t basePayload=mCurrent->payloadBytes-mEnvironmentReserved;
            mCurrent->environment=std::forward<BatchRef>(batch);
            mCurrent->payloadBytes=basePayload+bytes;
            mEnvironmentReserved=0;
            mPendingEnvironmentMips.clear();
            mChargedMips=std::move(candidateMips);
            return true;
        }
        catch(...){fail(PbrMeshMode::Opaque,"local-environment-ownership");return false;}
    }
    template<class GeometryRef,class ViewRef>
    bool captureImpl(GeometryRef&& geometry,ViewRef&& view,
        std::size_t eligible,std::size_t staticDraws,std::size_t riggedDraws,std::size_t paletteSkips) noexcept
    {
        if(!active())return false;
        try
        {
            const auto mode=geometry.mode();
            if(!validPbrMeshMode(mode)||mCurrent->batches[slot(mode)].observed||!geometry.ready()||
                geometry.identity().frame!=mCurrent->source.frame||eligible!=geometry.draws().size()||
                staticDraws>eligible||riggedDraws!=eligible-staticDraws||!view.valid(eligible)||
                view.width!=mCurrent->camera.extent.width||view.height!=mCurrent->camera.extent.height)
            {fail(mode,"local-pbr-geometry-census-or-camera");return false;}
            const auto actualRigged=static_cast<std::size_t>(std::count_if(geometry.draws().begin(),geometry.draws().end(),
                [](const PbrMeshDraw& draw){return draw.skinned;}));
            if(actualRigged!=riggedDraws){fail(mode,"local-pbr-skin-census");return false;}
            SharedMipChargeTracker candidateMips=mChargedMips;
            std::size_t bytes=0;
            if(!probeSourceGeometryPayload(geometry,view,bytes,byteLimit(),&candidateMips) ||
                !commitChargedPayload(bytes,candidateMips))
            {fail(mode,"local-pbr-payload-limit");return false;}
            ProbePbrCapturedBatch batch;batch.geometry=std::forward<GeometryRef>(geometry);batch.view=std::forward<ViewRef>(view);
            batch.drawn=eligible;batch.staticDraws=staticDraws;batch.riggedDraws=riggedDraws;
            batch.paletteSkips=paletteSkips;batch.observed=true;
            mCurrent->batches[slot(mode)]=std::move(batch);return true;
        }
        catch(...){fail(PbrMeshMode::Opaque,"local-pbr-geometry-ownership");return false;}
    }
    template<class GeometryRef,class ViewRef>
    bool captureSimpleImpl(TexturedMeshMode mode,GeometryRef&& geometry,ViewRef&& view,
        std::size_t eligible,std::size_t staticDraws,std::size_t riggedDraws,std::size_t paletteSkips) noexcept
    {
        if(!active() || !capturesSimple())return false;
        try
        {
            if((mode!=TexturedMeshMode::OpaqueSimple && mode!=TexturedMeshMode::AlphaMask) ||
                mCurrent->simpleBatches[mode==TexturedMeshMode::AlphaMask?1u:0u].observed || !geometry.ready() ||
                geometry.identity().frame!=mCurrent->source.frame || eligible!=geometry.draws().size() ||
                staticDraws>eligible || riggedDraws!=eligible-staticDraws || !view.valid(eligible) ||
                view.width!=mCurrent->camera.extent.width || view.height!=mCurrent->camera.extent.height)
            {fail(PbrMeshMode::Opaque,"local-simple-geometry-census-or-camera");return false;}
            const auto actualRigged=static_cast<std::size_t>(std::count_if(geometry.draws().begin(),geometry.draws().end(),
                [](const GrassDraw& draw){return draw.skinned;}));
            SharedMipChargeTracker candidateMips=mChargedMips;
            std::size_t bytes=0;
            if(actualRigged!=riggedDraws || !probeSourceGeometryPayload(geometry,view,bytes,byteLimit(),&candidateMips) ||
                !commitChargedPayload(bytes,candidateMips))
            {fail(PbrMeshMode::Opaque,"local-simple-skin-census-or-payload");return false;}
            ProbeSimpleCapturedBatch batch;batch.geometry=std::forward<GeometryRef>(geometry);batch.view=std::forward<ViewRef>(view);
            batch.drawn=eligible;batch.staticDraws=staticDraws;batch.riggedDraws=riggedDraws;
            batch.paletteSkips=paletteSkips;batch.observed=true;
            mCurrent->simpleBatches[mode==TexturedMeshMode::AlphaMask?1u:0u]=std::move(batch);return true;
        }
        catch(...){fail(PbrMeshMode::Opaque,"local-simple-geometry-ownership");return false;}
    }
    template<class GeometryRef,class ViewRef>
    bool captureFullbrightImpl(bool mask,GeometryRef&& geometry,ViewRef&& view,
        std::size_t physicalDraws,std::size_t staticPhysical,std::size_t riggedPhysical,
        std::uint32_t seenPhases) noexcept
    {
        if(!active() || !capturesFullbright())return false;
        try
        {
            const auto nativeDraws=geometry.draws().size();
            if(mCurrent->fullbrightBatches[mask?1u:0u].observed || !geometry.ready() ||
                !probeFullbrightSourceGeometryValid(geometry,view,mCurrent->source.frame,mCurrent->camera.extent,mask) ||
                seenPhases!=ProbeFullbrightCapturedBatch::expectedPhases ||
                !physicalDraws || physicalDraws>nativeDraws || staticPhysical>physicalDraws ||
                riggedPhysical!=physicalDraws-staticPhysical || !view.valid(nativeDraws) ||
                view.width!=mCurrent->camera.extent.width || view.height!=mCurrent->camera.extent.height ||
                !probeFullbrightSourceOrder(geometry,mask))
            {fail(PbrMeshMode::Opaque,"local-fullbright-census-state-or-camera");return false;}
            const auto rigged=static_cast<std::size_t>(std::count_if(geometry.draws().begin(),geometry.draws().end(),
                [](const FullbrightDraw& draw){return draw.skinned;}));
            const auto statics=nativeDraws-rigged;
            if(staticPhysical>statics || riggedPhysical>rigged ||
                bool(staticPhysical)!=bool(statics) || bool(riggedPhysical)!=bool(rigged))
            {fail(PbrMeshMode::Opaque,"local-fullbright-native-physical-census");return false;}
            SharedMipChargeTracker candidateMips=mChargedMips;
            std::size_t bytes=0;
            if(!probeSourceFullbrightPayload(geometry,view,bytes,byteLimit(),&candidateMips) ||
                !commitChargedPayload(bytes,candidateMips))
            {fail(PbrMeshMode::Opaque,"local-fullbright-payload-limit");return false;}
            ProbeFullbrightCapturedBatch batch;batch.geometry=std::forward<GeometryRef>(geometry);batch.view=std::forward<ViewRef>(view);
            batch.drawn=nativeDraws;batch.staticDraws=statics;batch.riggedDraws=rigged;
            batch.physicalDraws=physicalDraws;batch.staticPhysical=staticPhysical;batch.riggedPhysical=riggedPhysical;
            batch.observed=true;batch.seenPhases=seenPhases;
            mCurrent->fullbrightBatches[mask?1u:0u]=std::move(batch);return true;
        }
        catch(...){fail(PbrMeshMode::Opaque,"local-fullbright-geometry-ownership");return false;}
    }
    template<class GeometryRef,class ViewRef>
    bool captureShinyImpl(GeometryRef&& geometry,ViewRef&& view,
        const std::array<float,9>& environmentTransform,std::size_t physicalDraws,
        std::size_t staticPhysical,std::size_t riggedPhysical,std::uint32_t seenPhases) noexcept
    {
        if(!active() || !capturesShiny())return false;
        try
        {
            const auto& draws=geometry.geometry().draws();const auto nativeDraws=draws.size();
            if(mCurrent->shinyBatch.observed ||
                !probeShinySourceGeometryValid(geometry,view,mCurrent->source.frame,mCurrent->camera.extent) ||
                seenPhases!=ProbeShinyCapturedBatch::expectedPhases || !physicalDraws || physicalDraws>nativeDraws ||
                staticPhysical>physicalDraws || riggedPhysical!=physicalDraws-staticPhysical ||
                !std::all_of(environmentTransform.begin(),environmentTransform.end(),[](float v){return std::isfinite(v);}) ||
                (mCurrent->lightingObserved && environmentTransform!=mCurrent->pbr.environmentTransform))
            {fail(PbrMeshMode::Opaque,"local-shiny-census-state-camera-or-environment");return false;}
            const auto rigged=static_cast<std::size_t>(std::count_if(draws.begin(),draws.end(),
                [](const GrassDraw& draw){return draw.skinned;}));const auto statics=nativeDraws-rigged;
            if(staticPhysical>statics || riggedPhysical>rigged || bool(staticPhysical)!=bool(statics) ||
                bool(riggedPhysical)!=bool(rigged))
            {fail(PbrMeshMode::Opaque,"local-shiny-native-physical-census");return false;}
            SharedMipChargeTracker candidateMips=mChargedMips;
            std::size_t bytes=0;
            if(!probeSourceShinyPayload(geometry,view,bytes,byteLimit(),&candidateMips) ||
                !commitChargedPayload(bytes,candidateMips))
            {fail(PbrMeshMode::Opaque,"local-shiny-payload-limit");return false;}
            ProbeShinyCapturedBatch batch;batch.geometry=std::forward<GeometryRef>(geometry);batch.view=std::forward<ViewRef>(view);
            batch.environmentTransform=environmentTransform;
            batch.drawn=nativeDraws;batch.staticDraws=statics;batch.riggedDraws=rigged;
            batch.physicalDraws=physicalDraws;batch.staticPhysical=staticPhysical;batch.riggedPhysical=riggedPhysical;
            batch.observed=true;batch.seenPhases=seenPhases;
            mCurrent->shinyBatch=std::move(batch);return true;
        }
        catch(...){fail(PbrMeshMode::Opaque,"local-shiny-geometry-ownership");return false;}
    }
    template<class GeometryRef,class ViewRef>
    bool captureLegacyImpl(GeometryRef&& geometry,ViewRef&& view,
        std::size_t eligible,std::size_t staticDraws,std::size_t riggedDraws,std::size_t paletteSkips,
        std::uint32_t seenPasses) noexcept
    {
        if(!active() || !capturesLegacy())return false;
        try
        {
            if(mCurrent->legacyBatch.observed || !geometry.ready() ||
                geometry.identity().frame!=mCurrent->source.frame || eligible!=geometry.draws().size() ||
                staticDraws>eligible || riggedDraws!=eligible-staticDraws || !view.valid(eligible) ||
                view.width!=mCurrent->camera.extent.width || view.height!=mCurrent->camera.extent.height ||
                seenPasses!=ProbeLegacyCapturedBatch::expectedPasses || !probeLegacySourceOrder(geometry.draws()))
            {fail(PbrMeshMode::Opaque,"local-material-census-frame-order");return false;}
            const auto actualRigged=static_cast<std::size_t>(std::count_if(geometry.draws().begin(),geometry.draws().end(),
                [](const LegacyMaterialDraw& draw){return draw.skinned;}));
            SharedMipChargeTracker candidateMips=mChargedMips;
            std::size_t bytes=0;
            if(actualRigged!=riggedDraws || !probeSourceLegacyPayload(geometry,view,bytes,byteLimit(),&candidateMips) ||
                !commitChargedPayload(bytes,candidateMips))
            {fail(PbrMeshMode::Opaque,"local-material-skin-census-or-payload");return false;}
            ProbeLegacyCapturedBatch batch;batch.geometry=std::forward<GeometryRef>(geometry);batch.view=std::forward<ViewRef>(view);
            batch.drawn=eligible;batch.staticDraws=staticDraws;batch.riggedDraws=riggedDraws;
            batch.paletteSkips=paletteSkips;batch.seenPasses=seenPasses;batch.observed=true;
            mCurrent->legacyBatch=std::move(batch);return true;
        }
        catch(...){fail(PbrMeshMode::Opaque,"local-material-geometry-ownership");return false;}
    }
public:
    static constexpr std::size_t maxPayloadBytes=ProbeSourcePayloadLimits::maxFaceBytes;
    bool active() const {return mCurrent && mCamera && !mFailed;}
    bool pending() const {return mCurrent!=nullptr;}
    GlSkyTextureFaceCache* textureCache() noexcept {return active()?&mTextureCache:nullptr;}
    GlSkyTextureFaceCache& rawTextureCache() noexcept {return mTextureCache;}
    void clearTextureCache() noexcept {mTextureCache.clear();}
    bool isSharedMipCharged(const MipByteBuffer& bytes) const noexcept
    {return mChargedMips.contains(bytes) || mPendingEnvironmentMips.contains(bytes);}
    bool capturesSimple() const {return mCurrent &&
        (mCurrent->config.sourceDomain==ReflectionProbeSourceDomain::BoundedOpaqueGeometry ||
         mCurrent->config.sourceDomain==ReflectionProbeSourceDomain::BoundedMaterialGeometry ||
         mCurrent->config.sourceDomain==ReflectionProbeSourceDomain::BoundedFullbrightGeometry || capturesShiny());}
    bool capturesLegacy() const {return mCurrent &&
        (mCurrent->config.sourceDomain==ReflectionProbeSourceDomain::BoundedMaterialGeometry ||
         mCurrent->config.sourceDomain==ReflectionProbeSourceDomain::BoundedFullbrightGeometry || capturesShiny());}
    bool capturesFullbright() const {return mCurrent &&
        (mCurrent->config.sourceDomain==ReflectionProbeSourceDomain::BoundedFullbrightGeometry || capturesShiny());}
    bool capturesShiny() const {return mCurrent &&
        (mCurrent->config.sourceDomain==ReflectionProbeSourceDomain::BoundedShinyGeometry || capturesBump());}
    bool capturesBump() const {return mCurrent &&
        (mCurrent->config.sourceDomain==ReflectionProbeSourceDomain::BoundedBumpGeometry || capturesEnvironment());}
    bool capturesPostBump() const {return capturesBump();}
    bool capturesEnvironment() const {return mCurrent &&
        mCurrent->config.sourceDomain==ReflectionProbeSourceDomain::BoundedEnvironmentGeometry;}
    std::size_t byteLimit() const noexcept {return mCurrent?mCurrent->payloadByteLimit:0;}
    std::size_t remainingPayloadBytes() const noexcept
    {
        return active() && ProbeSourcePayloadLimits::validFaceBytes(byteLimit()) &&
            mCurrent->payloadBytes<=byteLimit()?byteLimit()-mCurrent->payloadBytes:0;
    }
    std::size_t environmentRemaining() const noexcept
    {return capturesEnvironment()?remainingPayloadBytes():0;}
    // Charge in-flight original assets immediately, so later pool captures
    // cannot consume the same remaining face budget before environment seals.
    bool reserveEnvironment(std::size_t count,std::size_t stride=1) noexcept
    {
        if(!active() || !capturesEnvironment() || mCurrent->environment.observed || !stride)return false;
        if(!ProbeSourcePayloadLimits::validFaceBytes(byteLimit()) ||
            mCurrent->payloadBytes>byteLimit() || count>remainingPayloadBytes()/stride)
        {fail(PbrMeshMode::Opaque,"local-environment-reservation-limit");return false;}
        const auto bytes=count*stride;mCurrent->payloadBytes+=bytes;mEnvironmentReserved+=bytes;return true;
    }
    bool reserveEnvironmentMip(const MipByteBuffer& bytes) noexcept
    {
        const auto* id=bytes.sharedIdentity();
        if(id && (mChargedMips.contains(bytes) || mPendingEnvironmentMips.contains(bytes)))return true;
        if(!reserveEnvironment(bytes.size()))return false;
        if(id)
        {
            try{mPendingEnvironmentMips.mark(bytes);}
            catch(...){fail(PbrMeshMode::Opaque,"local-environment-ownership");return false;}
        }
        return true;
    }
    bool captureEnvironment(const ProbeEnvironmentBatch& batch) noexcept
    {return captureEnvironmentImpl(batch);}
    bool captureEnvironment(ProbeEnvironmentBatch&& batch) noexcept
    {return captureEnvironmentImpl(std::move(batch));}
    bool failed() const {return mFailed;}
    const std::string& diagnostic() const {return mDiagnostic;}
    const ProbePbrCapturedFace* current() const {return mCurrent.get();}
    const std::shared_ptr<const ProbePbrCapturedFace>& sealed() const {return mSealed;}
    // Transfer only the requested sealed ticket; a stale consumer cannot
    // remove a newer capture from the viewer's single sealed slot.
    std::shared_ptr<const ProbePbrCapturedFace> takeSealed(Id ticket) noexcept
    {
        if(!mSealed || mSealed->ticket!=ticket)return {};
        return std::move(mSealed);
    }
    void fail(PbrMeshMode,const char* reason,std::size_t=0,std::size_t=0) noexcept
    {
        mFailed=true;
        try {if(mDiagnostic.empty())mDiagnostic=reason?reason:"local-pbr-capture-failed";}catch(...){}
    }
    void cancel() noexcept {mCurrent.reset();mCamera=false;mFailed=false;mEnvironmentReserved=0;mDiagnostic.clear();clearFaceTracking();}
    bool begin(const ProbeSourceContext& source,std::uint32_t level,
        ReflectionProbeSourceDomain domain=ReflectionProbeSourceDomain::BoundedPbrGeometry,
        std::size_t byteLimit=ProbeSourcePayloadLimits::maxFaceBytes) noexcept
    {
        if(mCurrent || !ProbeSourcePayloadLimits::validFaceBytes(byteLimit))return false;
        cancel();
        try
        {
            ReflectionProbeUpdateConfig config;config.resolution=source.resolution;config.probeLevel=level;
            config.sourceDomain=domain;
            if((domain!=ReflectionProbeSourceDomain::BoundedPbrGeometry && domain!=ReflectionProbeSourceDomain::BoundedOpaqueGeometry &&
                domain!=ReflectionProbeSourceDomain::BoundedMaterialGeometry &&
                domain!=ReflectionProbeSourceDomain::BoundedFullbrightGeometry &&
                domain!=ReflectionProbeSourceDomain::BoundedShinyGeometry &&
                domain!=ReflectionProbeSourceDomain::BoundedBumpGeometry &&
                domain!=ReflectionProbeSourceDomain::BoundedEnvironmentGeometry)||
                !source.valid()||source.defaultEnvironment||!config.valid()||source.resetFade!=1.f||
                source.sourceExtent.width!=config.sourceExtent().width||source.sourceExtent.height!=config.sourceExtent().height)
                return false;
            auto next=std::make_unique<ProbePbrCapturedFace>();next->source=source;next->config=config;
            next->payloadByteLimit=byteLimit;
            next->ticket=nextProbeSourceVersion();if(!next->ticket)return false;
            mCurrent=std::move(next);return true;
        }
        catch(...) {fail(PbrMeshMode::Opaque,"local-pbr-begin-allocation");return false;}
    }
    bool camera(const ProbeSourceContext& source,const ReflectionProbeFaceObservation& observed) noexcept
    {
        if(!mCurrent||mFailed)return false;
        if(mCamera||!(source==mCurrent->source)||observed.frame!=source.frame||!observed.camera||
            observed.camera==invalidCompletion||observed.face!=source.face||observed.phase!=source.phase||
            observed.extent.width!=source.sourceExtent.width||observed.extent.height!=source.sourceExtent.height||
            observed.origin!=source.origin||observed.nearClip!=source.nearClip||
            !std::isfinite(observed.farClip)||observed.farClip<=observed.nearClip||
            !reflectionProbeSourceMatrixValid(observed.view)||!reflectionProbeSourceMatrixValid(observed.projection)||
            !(observed.profile==reflectionProbeSourceProfile(mCurrent->config,source.phase)))
        {fail(PbrMeshMode::Opaque,"local-pbr-camera-scope");return false;}
        mCurrent->camera=observed;mCamera=true;return true;
    }
    bool empty(PbrMeshMode mode,std::size_t paletteSkips) noexcept
    {
        if(!active())return false;
        if(!validPbrMeshMode(mode)||mCurrent->batches[slot(mode)].observed)
        {fail(mode,"local-pbr-duplicate-or-unsupported-mode");return false;}
        auto& batch=mCurrent->batches[slot(mode)];batch.observed=true;batch.paletteSkips=paletteSkips;return true;
    }
    bool capture(const PbrMeshSnapshot& geometry,const GrassFrameView& view,
        std::size_t eligible,std::size_t staticDraws,std::size_t riggedDraws,std::size_t paletteSkips) noexcept
    {return captureImpl(geometry,view,eligible,staticDraws,riggedDraws,paletteSkips);}
    bool capture(PbrMeshSnapshot&& geometry,GrassFrameView&& view,
        std::size_t eligible,std::size_t staticDraws,std::size_t riggedDraws,std::size_t paletteSkips) noexcept
    {return captureImpl(std::move(geometry),std::move(view),eligible,staticDraws,riggedDraws,paletteSkips);}
    bool emptySimple(TexturedMeshMode mode,std::size_t paletteSkips) noexcept
    {
        if(!active() || !capturesSimple())return false;
        if((mode!=TexturedMeshMode::OpaqueSimple && mode!=TexturedMeshMode::AlphaMask) ||
            mCurrent->simpleBatches[mode==TexturedMeshMode::AlphaMask?1u:0u].observed)
        {fail(PbrMeshMode::Opaque,"local-simple-duplicate-or-unsupported-mode");return false;}
        auto& batch=mCurrent->simpleBatches[mode==TexturedMeshMode::AlphaMask?1u:0u];
        batch.observed=true;batch.paletteSkips=paletteSkips;return true;
    }
    bool captureSimple(TexturedMeshMode mode,const GrassSnapshot& geometry,const GrassFrameView& view,
        std::size_t eligible,std::size_t staticDraws,std::size_t riggedDraws,std::size_t paletteSkips) noexcept
    {return captureSimpleImpl(mode,geometry,view,eligible,staticDraws,riggedDraws,paletteSkips);}
    bool captureSimple(TexturedMeshMode mode,GrassSnapshot&& geometry,GrassFrameView&& view,
        std::size_t eligible,std::size_t staticDraws,std::size_t riggedDraws,std::size_t paletteSkips) noexcept
    {return captureSimpleImpl(mode,std::move(geometry),std::move(view),eligible,staticDraws,riggedDraws,paletteSkips);}
    bool emptyFullbright(bool mask,std::uint32_t seenPhases) noexcept
    {
        if(!active() || !capturesFullbright())return false;
        auto& batch=mCurrent->fullbrightBatches[mask?1u:0u];
        if(batch.observed || seenPhases!=ProbeFullbrightCapturedBatch::expectedPhases)
        {fail(PbrMeshMode::Opaque,"local-fullbright-duplicate-or-incomplete-phases");return false;}
        batch.observed=true;batch.seenPhases=seenPhases;return true;
    }
    bool captureFullbright(bool mask,const FullbrightSnapshot& geometry,const GrassFrameView& view,
        std::size_t physicalDraws,std::size_t staticPhysical,std::size_t riggedPhysical,
        std::uint32_t seenPhases) noexcept
    {return captureFullbrightImpl(mask,geometry,view,physicalDraws,staticPhysical,riggedPhysical,seenPhases);}
    bool captureFullbright(bool mask,FullbrightSnapshot&& geometry,GrassFrameView&& view,
        std::size_t physicalDraws,std::size_t staticPhysical,std::size_t riggedPhysical,
        std::uint32_t seenPhases) noexcept
    {return captureFullbrightImpl(mask,std::move(geometry),std::move(view),physicalDraws,staticPhysical,riggedPhysical,seenPhases);}
    bool emptyShiny(std::uint32_t seenPhases) noexcept
    {
        if(!active() || !capturesShiny())return false;
        auto& batch=mCurrent->shinyBatch;
        if(batch.observed || seenPhases!=ProbeShinyCapturedBatch::expectedPhases)
        {fail(PbrMeshMode::Opaque,"local-shiny-duplicate-or-incomplete-phases");return false;}
        batch.observed=true;batch.seenPhases=seenPhases;return true;
    }
    bool captureShiny(const FullbrightShinySnapshot& geometry,const GrassFrameView& view,
        const std::array<float,9>& environmentTransform,std::size_t physicalDraws,
        std::size_t staticPhysical,std::size_t riggedPhysical,std::uint32_t seenPhases) noexcept
    {return captureShinyImpl(geometry,view,environmentTransform,physicalDraws,staticPhysical,riggedPhysical,seenPhases);}
    bool captureShiny(FullbrightShinySnapshot&& geometry,GrassFrameView&& view,
        const std::array<float,9>& environmentTransform,std::size_t physicalDraws,
        std::size_t staticPhysical,std::size_t riggedPhysical,std::uint32_t seenPhases) noexcept
    {return captureShinyImpl(std::move(geometry),std::move(view),environmentTransform,physicalDraws,staticPhysical,riggedPhysical,seenPhases);}
private:
    template<class Batch> bool emptyBumpPhase(Batch& batch,std::uint32_t seenPhases) noexcept
    {
        if(batch.observed || seenPhases!=Batch::expectedPhases)
        {fail(PbrMeshMode::Opaque,"local-bump-duplicate-or-incomplete-phases");return false;}
        batch.observed=true;batch.seenPhases=seenPhases;return true;
    }
    template<class Batch,class GeometryRef,class ViewRef,class Validator,class Payload>
    bool captureBumpPhase(Batch& destination,GeometryRef&& geometry,ViewRef&& view,
        std::size_t drawn,std::size_t staticDraws,std::size_t riggedDraws,std::uint32_t seenPhases,
        Validator validate,Payload payload) noexcept
    {
        try
        {
            if(destination.observed || seenPhases!=Batch::expectedPhases || !drawn ||
                drawn!=geometry.draws().size() || staticDraws>drawn || riggedDraws!=drawn-staticDraws ||
                !validate(geometry,view,mCurrent->source.frame,mCurrent->camera.extent))
            {fail(PbrMeshMode::Opaque,"local-bump-census-state-camera-or-phase");return false;}
            const auto actual=static_cast<std::size_t>(std::count_if(geometry.draws().begin(),geometry.draws().end(),
                [](const auto& draw){return draw.skinned;}));
            SharedMipChargeTracker candidateMips=mChargedMips;
            std::size_t bytes=0;
            if(actual!=riggedDraws || !payload(geometry,view,bytes,byteLimit(),&candidateMips) ||
                !commitChargedPayload(bytes,candidateMips))
            {fail(PbrMeshMode::Opaque,"local-bump-skin-census-or-payload");return false;}
            Batch batch;batch.geometry=std::forward<GeometryRef>(geometry);batch.view=std::forward<ViewRef>(view);batch.drawn=drawn;
            batch.staticDraws=staticDraws;batch.riggedDraws=riggedDraws;
            batch.seenPhases=seenPhases;batch.observed=true;
            destination=std::move(batch);return true;
        }
        catch(...){fail(PbrMeshMode::Opaque,"local-bump-geometry-ownership");return false;}
    }
public:
    bool emptyBump(std::uint32_t seenPhases) noexcept
    {return active() && capturesBump() && emptyBumpPhase(mCurrent->bumpBatch,seenPhases);}
    bool emptyPostBump(std::uint32_t seenPhases) noexcept
    {return active() && capturesPostBump() && emptyBumpPhase(mCurrent->postBumpBatch,seenPhases);}
    bool captureBump(const LegacyMaterialSnapshot& geometry,const GrassFrameView& view,
        std::size_t drawn,std::size_t staticDraws,std::size_t riggedDraws,std::uint32_t seenPhases) noexcept
    {
        return active() && capturesBump() && captureBumpPhase(mCurrent->bumpBatch,geometry,view,
            drawn,staticDraws,riggedDraws,seenPhases,probeBumpSourceGeometryValid,probeSourceLegacyPayload);
    }
    bool captureBump(LegacyMaterialSnapshot&& geometry,GrassFrameView&& view,
        std::size_t drawn,std::size_t staticDraws,std::size_t riggedDraws,std::uint32_t seenPhases) noexcept
    {
        return active() && capturesBump() && captureBumpPhase(mCurrent->bumpBatch,std::move(geometry),std::move(view),
            drawn,staticDraws,riggedDraws,seenPhases,probeBumpSourceGeometryValid,probeSourceLegacyPayload);
    }
    bool capturePostBump(const PostBumpSnapshot& geometry,const GrassFrameView& view,
        std::size_t drawn,std::size_t staticDraws,std::size_t riggedDraws,std::uint32_t seenPhases) noexcept
    {
        return active() && capturesPostBump() && captureBumpPhase(mCurrent->postBumpBatch,geometry,view,
            drawn,staticDraws,riggedDraws,seenPhases,probePostBumpSourceGeometryValid,probeSourcePostBumpPayload);
    }
    bool capturePostBump(PostBumpSnapshot&& geometry,GrassFrameView&& view,
        std::size_t drawn,std::size_t staticDraws,std::size_t riggedDraws,std::uint32_t seenPhases) noexcept
    {
        return active() && capturesPostBump() && captureBumpPhase(mCurrent->postBumpBatch,std::move(geometry),std::move(view),
            drawn,staticDraws,riggedDraws,seenPhases,probePostBumpSourceGeometryValid,probeSourcePostBumpPayload);
    }
    bool emptyLegacy(std::size_t paletteSkips) noexcept
    {
        if(!active() || !capturesLegacy())return false;
        if(mCurrent->legacyBatch.observed)
        {fail(PbrMeshMode::Opaque,"local-material-duplicate-invocation");return false;}
        auto& batch=mCurrent->legacyBatch;batch.observed=true;batch.paletteSkips=paletteSkips;
        batch.seenPasses=ProbeLegacyCapturedBatch::expectedPasses;return true;
    }
    bool captureLegacy(const LegacyMaterialSnapshot& geometry,const GrassFrameView& view,
        std::size_t eligible,std::size_t staticDraws,std::size_t riggedDraws,std::size_t paletteSkips,
        std::uint32_t seenPasses) noexcept
    {return captureLegacyImpl(geometry,view,eligible,staticDraws,riggedDraws,paletteSkips,seenPasses);}
    bool captureLegacy(LegacyMaterialSnapshot&& geometry,GrassFrameView&& view,
        std::size_t eligible,std::size_t staticDraws,std::size_t riggedDraws,std::size_t paletteSkips,
        std::uint32_t seenPasses) noexcept
    {return captureLegacyImpl(std::move(geometry),std::move(view),eligible,staticDraws,riggedDraws,paletteSkips,seenPasses);}
    bool lighting(const ProbeSourceSelectionObservation& selection,const TerrainLightingParameters& lighting,
        const TerrainPbrLightingSnapshot& pbr) noexcept
    {
        if(!active())return false;
        try
        {
            if(mCurrent->lightingObserved||!selection.valid()||!(selection.source==mCurrent->source)||
                selection.view!=mCurrent->camera.view||!lighting.valid()||lighting.preExposure!=1.f||
                (lighting.classicMode!=0.f&&lighting.classicMode!=1.f)||pbr.frame!=mCurrent->source.frame||
                !pbr.probesEnabled||pbr.class2CpuSky||!emptyCube(pbr.radiance)||!emptyCube(pbr.irradiance)||
                pbr.brdf.role!=SkyTextureRole::Environment||pbr.brdf.validate()!=SkyTextureCheck::Ready||
                (capturesSimple()?!pbr.hasLegacyLightFunc():!pbr.legacyLightFunc.mips.empty())||
                pbr.inverseProjection!=terrainLightingInverseProjection(mCurrent->camera.projection)||
                pbr.maxProbeLod!=float(mCurrent->config.radianceMipLevels()-1))
            {fail(PbrMeshMode::Opaque,"local-pbr-lighting-selection-or-profile");return false;}
            const auto& global=selection.volume.influences()[0];
            if(pbr.irradianceScale!=global.parameters[0]||pbr.radianceScale!=global.parameters[1]||
                pbr.defaultProbeRadius!=global.sphere[3]||
                !std::equal(pbr.defaultProbeCenterEye.begin(),pbr.defaultProbeCenterEye.end(),global.sphere.begin()))
            {fail(PbrMeshMode::Opaque,"local-pbr-default-scalars");return false;}
            SpatialProbeVolumeSnapshot spatial;
            if(spatial.capture(selection.frame,selection.revision,mCurrent->config.probeLevel,selection.volume,
                pbr.environmentTransform)!=SpatialProbeCheck::Ready)
            {fail(PbrMeshMode::Opaque,"local-pbr-spatial-selector");return false;}
            SharedMipChargeTracker candidateMips=mChargedMips;
            std::size_t bytes=0;
            const auto addLut=[&](std::size_t count) {
                if(count>byteLimit()-bytes)return false;
                bytes+=count;return true;
            };
            for(const auto& mip:pbr.brdf.mips)
                if(!candidateMips.charge(mip.bytes,addLut)){fail(PbrMeshMode::Opaque,"local-pbr-lut-limit");return false;}
            for(const auto& mip:pbr.legacyLightFunc.mips)
                if(!candidateMips.charge(mip.bytes,addLut)){fail(PbrMeshMode::Opaque,"local-simple-lut-limit");return false;}
            if(!commitChargedPayload(bytes,candidateMips)){fail(PbrMeshMode::Opaque,"local-pbr-payload-limit");return false;}
            mCurrent->selection=selection;mCurrent->spatial=std::move(spatial);mCurrent->lighting=lighting;
            mCurrent->pbr=pbr;mCurrent->lightingObserved=true;return true;
        }
        catch(...){fail(PbrMeshMode::Opaque,"local-pbr-lighting-ownership");return false;}
    }
    bool finish(const ProbeSourceContext& source,const ProbeSourceSelectionObservation& current) noexcept
    {
        if(!active()||!ProbeSourcePayloadLimits::validFaceBytes(byteLimit()) ||
            !mCurrent->payloadBytes || mCurrent->payloadBytes>byteLimit() ||
            !(source==mCurrent->source)||!mCurrent->selection.matches(current)||
            !mCurrent->lightingObserved||!mCurrent->batches[0].observed||!mCurrent->batches[1].observed||
            (capturesSimple()&&(!mCurrent->simpleBatches[0].observed||!mCurrent->simpleBatches[1].observed))||
            (capturesLegacy()&&(!mCurrent->legacyBatch.observed ||
                mCurrent->legacyBatch.seenPasses!=ProbeLegacyCapturedBatch::expectedPasses)) ||
            (capturesFullbright()&&(!mCurrent->fullbrightBatches[0].observed || !mCurrent->fullbrightBatches[1].observed ||
                mCurrent->fullbrightBatches[0].seenPhases!=ProbeFullbrightCapturedBatch::expectedPhases ||
                mCurrent->fullbrightBatches[1].seenPhases!=ProbeFullbrightCapturedBatch::expectedPhases)) ||
            (capturesShiny()&&(!mCurrent->shinyBatch.observed ||
                mCurrent->shinyBatch.seenPhases!=ProbeShinyCapturedBatch::expectedPhases ||
                (mCurrent->shinyBatch.drawn && mCurrent->shinyBatch.environmentTransform!=mCurrent->pbr.environmentTransform))) ||
            (capturesEnvironment() && (!mCurrent->environment.observed ||
                mCurrent->environment.skyPolicy.classicMode!=mCurrent->lighting.classicMode)) ||
            (capturesBump()&&(!mCurrent->bumpBatch.observed || !mCurrent->postBumpBatch.observed ||
                mCurrent->bumpBatch.seenPhases!=ProbeBumpCapturedBatch::expectedPhases ||
                mCurrent->postBumpBatch.seenPhases!=ProbePostBumpCapturedBatch::expectedPhases)))
        {fail(PbrMeshMode::Opaque,"local-pbr-finish-incomplete-or-stale");cancelCurrent();return false;}
        try
        {
            mSealed=std::shared_ptr<const ProbePbrCapturedFace>(mCurrent.release());
            mCamera=false;
            clearFaceTracking();
            return true;
        }
        catch(...){fail(PbrMeshMode::Opaque,"local-pbr-seal-allocation");cancelCurrent();return false;}
    }
    void cancelCurrent() noexcept {mCurrent.reset();mCamera=false;mEnvironmentReserved=0;clearFaceTracking();}
};

inline ProbePbrViewerCapture& probePbrViewerCapture()
{static thread_local ProbePbrViewerCapture value;return value;}
}
