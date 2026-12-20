// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// CPU-owned default-probe draw capture. No device, GL call, rendered scene
// pixels, GPU artifact factory, viewer settings or main-view singleton state.
#pragma once
#include "firedodo_native_reflection_probe_update.h"
#include "firedodo_native_sky_capture.h"
#include "firedodo_native_sky_constants.h"
#include "firedodo_native_cloud_constants.h"
#include "firedodo_native_terrain.h"
#include "firedodo_native_water.h"
#include "firedodo_native_water_lighting.h"
#include "firedodo_native_water_source_camera.h"
#include "firedodo_native_water_exclusion.h"
#include "firedodo_native_water_absorption.h"
#include "firedodo_native_pbr_lighting.h"
#include "firedodo_native_deferred_sky_policy.h"
#include <array>
#include <memory>
#include <utility>
#include <vector>

namespace firedodo_native
{
enum class ReflectionProbeSourceCheck
{
    Ready, NotReady, InvalidIdentity, InvalidConfig, Busy, WrongFace,
    InvalidObservation, InvalidScene, InvalidCensus, Unsupported, StaleTicket, Limit
};
enum class ReflectionProbeSourcePass : unsigned
{ SkyDome, Sun, Moon, Clouds, Terrain, Water, Exclusion, Lighting, Count };

struct ReflectionProbeSourcePassCensus
{
    bool observed=false,complete=false,explicitlySkipped=false;
    std::size_t drawn=0,captured=0;
    bool valid() const
    {
        return complete && drawn==captured &&
            (explicitlySkipped ? (!observed && !drawn) : observed);
    }
};
struct ReflectionProbeSourceCensus
{
    std::array<ReflectionProbeSourcePassCensus,
        static_cast<unsigned>(ReflectionProbeSourcePass::Count)> passes{};
    bool exclusionClearWhite=false;
    std::size_t stars=0,unsupportedDraws=0;
    ReflectionProbeSourcePassCensus& pass(ReflectionProbeSourcePass value)
    { return passes[static_cast<unsigned>(value)]; }
    const ReflectionProbeSourcePassCensus& pass(ReflectionProbeSourcePass value) const
    { return passes[static_cast<unsigned>(value)]; }
};

// Effective linked-program observations. No values may be inferred from EEP.
// Source adapters may expand this explicit profile when its native shader
// branches exist; an unobserved or currently unsupported branch fails closed.
struct ReflectionProbeSourceFeatures
{
    bool observed=false;
    // Verified sized storage formats: diffuse, ORM, normal, emissive,
    // depth. Unsized RGBA needs actual four-channel 8-bit UNORM witnesses
    // before the metadata collector may represent it as RGBA8.
    // HDR settings alone are not evidence of the source layout.
    std::array<std::uint32_t,5> gbufferFormats{};
    std::uint32_t sourceHdrFormat=0;
    int cubeSnapshot=-1,refmapLevel=-1,heroProbeCount=-1,hasPlanarMirror=-1;
    bool ssao=false,ssgi=false,sss=false,cloudShadows=false;
    bool volumetric=false,waterCaustics=false,hdri=false;
    bool supportedAtLevel(unsigned level) const
    {
        return level<=3 && observed && gbufferFormats==std::array<std::uint32_t,5>{{0x8058,0x8058,0x805b,0x881b,0x81a6}} &&
            sourceHdrFormat==0x881a && cubeSnapshot==1 && refmapLevel==static_cast<int>(level) && heroProbeCount==0 &&
            hasPlanarMirror==0 && !ssao && !ssgi && !sss && !cloudShadows &&
            !volumetric && !waterCaustics && !hdri;
    }
    bool supported() const { return supportedAtLevel(0); }
};

struct ReflectionProbeSourceSkyDomeDraw
{
    SkyDomeSample sample;
    std::vector<SkyGeometrySource> geometry;
};
struct ReflectionProbeSourceTerrainBatch
{
    TerrainSnapshot snapshot;
    TerrainFrameView view;
    TerrainLightingParameters lighting;
};
struct ReflectionProbeSourceWaterBatch
{
    WaterSnapshot snapshot;
    WaterFrameView view;
    WaterLightingSnapshot lighting;
    WaterSourceCamera camera;
};

inline bool reflectionProbeSourceMatrixValid(const std::array<float,16>& matrix)
{
    double rows[4][4]{};
    for(unsigned row=0;row<4;++row) for(unsigned col=0;col<4;++col)
    {
        const float value=matrix[col*4+row];
        if(!std::isfinite(value)) return false;
        rows[row][col]=value;
    }
    for(unsigned column=0;column<4;++column)
    {
        unsigned pivot=column;
        for(unsigned row=column+1;row<4;++row)
            if(std::abs(rows[row][column])>std::abs(rows[pivot][column])) pivot=row;
        if(std::abs(rows[pivot][column])<1.e-15) return false;
        if(pivot!=column) for(unsigned col=column;col<4;++col)
            std::swap(rows[column][col],rows[pivot][col]);
        for(unsigned row=column+1;row<4;++row)
        {
            const auto factor=rows[row][column]/rows[column][column];
            for(unsigned col=column;col<4;++col) rows[row][col]-=factor*rows[column][col];
        }
    }
    return true;
}

// LLGLSquashToFarClip(layer=0) deliberately replaces clip row Z with
// 0.99999f * row W. Only sky clip transforms may have this exact rank-three
// form; camera, model-view and texture transforms remain strictly invertible.
inline bool reflectionProbeSourceSkyClipValid(const std::array<float,16>& matrix)
{
    if(reflectionProbeSourceMatrixValid(matrix)) return true;
    for(float value:matrix) if(!std::isfinite(value)) return false;
    constexpr float depth=0.99999f;
    double rows[3][4]{};
    for(unsigned column=0;column<4;++column)
    {
        if(matrix[column*4+2]!=depth*matrix[column*4+3]) return false;
        rows[0][column]=matrix[column*4];
        rows[1][column]=matrix[column*4+1];
        rows[2][column]=matrix[column*4+3];
    }
    unsigned rank=0;
    for(unsigned column=0;column<4 && rank<3;++column)
    {
        unsigned pivot=rank;
        for(unsigned row=rank+1;row<3;++row)
            if(std::abs(rows[row][column])>std::abs(rows[pivot][column])) pivot=row;
        if(std::abs(rows[pivot][column])<1.e-15) continue;
        if(pivot!=rank) for(unsigned col=column;col<4;++col)
            std::swap(rows[rank][col],rows[pivot][col]);
        for(unsigned row=rank+1;row<3;++row)
        {
            const auto factor=rows[row][column]/rows[rank][column];
            for(unsigned col=column;col<4;++col) rows[row][col]-=factor*rows[rank][col];
        }
        ++rank;
    }
    return rank==3;
}

inline bool reflectionProbeSourceSkyProjectionValid(const std::array<float,16>& matrix,
    const std::array<float,16>& observedCameraProjection)
{
    if(reflectionProbeSourceMatrixValid(matrix)) return true;
    if(!reflectionProbeSourceMatrixValid(observedCameraProjection)) return false;
    constexpr float depth=0.99999f;
    for(unsigned column=0;column<4;++column)
    {
        for(unsigned row: {0u,1u,3u})
            if(matrix[column*4+row]!=observedCameraProjection[column*4+row]) return false;
        if(matrix[column*4+2]!=depth*observedCameraProjection[column*4+3]) return false;
    }
    return true;
}

// Source-domain validation keeps the actual flags. The existing main-view
// SkyBodySample::complete and SkyBodyState validators are not weakened.
inline bool validReflectionProbeSourceBody(const SkyBodySample& body,Id frame)
{
    if(!frame || body.frame!=frame || !body.geometryRevision || !body.geometry.valid() ||
        body.mainView || body.reflection || body.hdri || !body.shaderReady || !body.draw ||
        !reflectionProbeSourceSkyClipValid(body.clipGL) ||
        !reflectionProbeSourceMatrixValid(body.textureGL) ||
        !std::isfinite(body.blendFactor) || !std::isfinite(body.moonBrightness) ||
        !body.current || body.currentCheck!=SkyTextureCheck::Ready ||
        body.current->validate()!=SkyTextureCheck::Ready) return false;
    for(float value:body.moonDirection) if(!std::isfinite(value)) return false;
    if(body.geometry.kind==SkyBodyKind::Sun)
    {
        if(body.current->role!=SkyTextureRole::SunCurrent || body.blendFactor<0 || body.blendFactor>1)
            return false;
        return body.next ? body.nextCheck==SkyTextureCheck::Ready &&
            body.next->role==SkyTextureRole::SunNext && body.next->validate()==SkyTextureCheck::Ready :
            body.blendFactor==0;
    }
    return body.geometry.kind==SkyBodyKind::Moon && body.current->role==SkyTextureRole::Moon &&
        !body.next && body.blendFactor==0 && body.moonBrightness>=0;
}

struct ReflectionProbeSourceScene
{
    ReflectionProbeUpdateIdentity identity;
    Id generation=0;
    ReflectionProbeFaceObservation observation;
    ReflectionProbeSourceCensus census;
    ReflectionProbeSourceFeatures features;
    std::vector<ReflectionProbeSourceSkyDomeDraw> skyDomes;
    std::vector<SkyBodySample> skyBodies;
    std::vector<ReflectionProbeSourceTerrainBatch> terrain;
    std::vector<ReflectionProbeSourceWaterBatch> water;
    TerrainLightingParameters lighting;
    // Scalars/frame/BRDF metadata only: both CPU cube banks MUST remain empty.
    // A separate native binding validates and retains actual GPU cube leases.
    TerrainPbrLightingSnapshot pbrLighting;
    WaterProbeInfluence defaultProbeInfluence;
    // Effective max(sky minimum ambiance, default probe ambiance), and the
    // actual per-face manager reset fade. Neither is inferred from a cube.
    float baseDefaultAmbiance=-1.f,resetFade=-1.f;
    DeferredSkyColorPolicy skyPolicy;
    WaterExclusionSnapshot exclusion;
    Extent waterCheckpointExtent{},exclusionExtent{};
    std::uint32_t waterCheckpointColorFormat=0,waterCheckpointDepthFormat=0;
    WaterSceneSampling waterSampling;
    WaterSceneSampling waterCopySampling;
    std::optional<WaterAbsorptionSnapshot> waterAbsorption;
};

inline bool reflectionProbeSourceSameExtent(Extent left,Extent right)
{ return left.width==right.width && left.height==right.height; }

namespace reflection_probe_source_capture_detail
{
inline ReflectionProbeSourceCheck validateScene(
    const ReflectionProbeSourceScene& scene,const ReflectionProbeUpdateConfig& config,unsigned level)
{
    using Check=ReflectionProbeSourceCheck;
    using Pass=ReflectionProbeSourcePass;
    const auto& observed=scene.observation;
    if(!scene.identity.valid() || !scene.generation || scene.generation==invalidCompletion) return Check::InvalidIdentity;
    if(!config.valid() || config.probeLevel!=level) return Check::Unsupported;
    if(!observed.frame || !observed.camera || observed.face>=6 ||
        (observed.phase!=ReflectionProbeSourcePhase::Direct && observed.phase!=ReflectionProbeSourcePhase::Bounce) ||
        !reflectionProbeSourceSameExtent(observed.extent,config.sourceExtent()) ||
        !(observed.profile==reflectionProbeSourceProfile(config,observed.phase)) ||
        !std::isfinite(observed.nearClip) || !std::isfinite(observed.farClip) ||
        observed.nearClip<=0 || observed.farClip<=observed.nearClip ||
        !reflectionProbeSourceMatrixValid(observed.view) || !reflectionProbeSourceMatrixValid(observed.projection))
        return Check::InvalidObservation;
    for(float value:observed.origin) if(!std::isfinite(value)) return Check::InvalidObservation;
    if(!scene.features.supportedAtLevel(level)) return Check::Unsupported;
    if(scene.skyDomes.size()>2 || scene.skyBodies.size()>2 || scene.terrain.size()>64 || scene.water.size()>32)
        return Check::Limit;
    for(const auto& pass:scene.census.passes) if(!pass.valid()) return Check::InvalidCensus;
    if(scene.census.stars || scene.census.unsupportedDraws || !scene.census.exclusionClearWhite)
        return Check::InvalidCensus;
    if(!scene.lighting.valid() || scene.lighting.preExposure!=1.f ||
        !scene.skyPolicy.valid() || scene.skyPolicy.frameId!=observed.frame ||
        !reflectionProbeSourceSameExtent(scene.skyPolicy.extent,observed.extent) ||
        scene.skyPolicy.classicMode!=static_cast<int>(scene.lighting.classicMode)) return Check::InvalidScene;
    if(scene.waterAbsorption && (!scene.waterAbsorption->valid() ||
        scene.waterAbsorption->frame!=observed.frame ||
        !reflectionProbeSourceSameExtent(scene.waterAbsorption->extent,observed.extent))) return Check::InvalidScene;
    const auto& pbr=scene.pbrLighting;
    if(!std::isfinite(scene.baseDefaultAmbiance) || scene.baseDefaultAmbiance<0 || scene.baseDefaultAmbiance>64 ||
        !std::isfinite(scene.resetFade) || scene.resetFade<0 || scene.resetFade>1) return Check::InvalidScene;
    if(pbr.frame!=observed.frame || !pbr.probesEnabled || pbr.class2CpuSky ||
        pbr.radiance.ready() || pbr.irradiance.ready() || pbr.radiance.valueCount() || pbr.irradiance.valueCount() ||
        !std::isfinite(pbr.maxProbeLod) || pbr.maxProbeLod!=static_cast<float>(config.radianceMipLevels()-1) ||
        !std::isfinite(pbr.radianceScale) || pbr.radianceScale<0 || pbr.radianceScale>64 ||
        !std::isfinite(pbr.irradianceScale) || pbr.irradianceScale<0 || pbr.irradianceScale>64 ||
        pbr.defaultProbeRadius!=4096.f) return Check::InvalidScene;
    for(float value:pbr.inverseProjection) if(!std::isfinite(value)) return Check::InvalidScene;
    for(float value:pbr.environmentTransform) if(!std::isfinite(value)) return Check::InvalidScene;
    for(float value:pbr.defaultProbeCenterEye) if(!std::isfinite(value)) return Check::InvalidScene;
    const auto& influence=scene.defaultProbeInfluence;
    if(influence.sphere[3]!=4096.f || influence.index[0]<0 || influence.index[1]<-1 ||
        influence.index[2]<0 || influence.index[2]>64 || influence.index[3]!=0 ||
        (influence.index[1]==-1 && influence.index[2]!=0) ||
        influence.neighbors.size()!=static_cast<std::size_t>(influence.index[2]) ||
        influence.parameters[0]!=pbr.irradianceScale || influence.parameters[1]!=pbr.radianceScale ||
        influence.parameters[2]<0 || influence.parameters[2]>1) return Check::InvalidScene;
    for(unsigned axis=0;axis<3;++axis)
        if(influence.sphere[axis]!=pbr.defaultProbeCenterEye[axis]) return Check::InvalidScene;
    for(float value:influence.sphere) if(!std::isfinite(value)) return Check::InvalidScene;
    for(float value:influence.parameters) if(!std::isfinite(value)) return Check::InvalidScene;
    std::array<std::size_t,static_cast<unsigned>(Pass::Count)> owned{};
    bool haze=false,clouds=false;
    for(const auto& dome:scene.skyDomes)
    {
        const auto& sample=dome.sample;
        if(sample.parameters.pass==SkyDomePass::Hdri) return Check::Unsupported;
        const bool cloud=sample.parameters.pass==SkyDomePass::Clouds;
        if((cloud && clouds) || (!cloud && haze) || sample.frame!=observed.frame ||
            !sample.geometryRevision || !sample.finite() || !sample.effectiveUniforms ||
            !sample.effectiveUniforms->validEncoding() ||
            !reflectionProbeSourceMatrixValid(sample.modelView) ||
            !reflectionProbeSourceSkyProjectionValid(sample.projection,observed.projection) || dome.geometry.empty()) return Check::InvalidScene;
        if(cloud) {
            CloudConstants constants;
            if(!packCloudConstants(*sample.effectiveUniforms,constants)) return Check::InvalidScene;
            clouds=true;
        } else {
            if(sample.parameters.pass!=SkyDomePass::Haze) return Check::InvalidScene;
            SkyHazeConstants constants;
            if(!packSkyHazeConstants(*sample.effectiveUniforms,constants)) return Check::InvalidScene;
            haze=true;
        }
        const unsigned first=cloud?3:1,second=cloud?4:2;
        const auto firstRole=cloud?SkyTextureRole::CloudCurrent:SkyTextureRole::Rainbow;
        const auto secondRole=cloud?SkyTextureRole::CloudNext:SkyTextureRole::Halo;
        if(!sample.textures[first] || !sample.textures[second] ||
            sample.textures[first]->role!=firstRole || sample.textures[second]->role!=secondRole ||
            sample.textures[first]->validate()!=SkyTextureCheck::Ready ||
            sample.textures[second]->validate()!=SkyTextureCheck::Ready) return Check::InvalidScene;
        for(const auto& geometry:dome.geometry)
            if(geometry.kind!=SkyGeometryKind::DomeStrip || geometry.validate()!=SkyGeometryResult::Ready)
                return Check::InvalidScene;
        owned[static_cast<unsigned>(cloud?Pass::Clouds:Pass::SkyDome)]+=dome.geometry.size();
    }
    if(!haze || (observed.phase==ReflectionProbeSourcePhase::Direct && clouds)) return Check::InvalidScene;
    std::array<bool,2> bodies{};
    for(const auto& body:scene.skyBodies)
    {
        if(!validReflectionProbeSourceBody(body,observed.frame)) return Check::InvalidScene;
        const unsigned index=body.geometry.kind==SkyBodyKind::Sun?0:1;
        if(bodies[index]) return Check::InvalidScene;
        bodies[index]=true; ++owned[static_cast<unsigned>(index?Pass::Moon:Pass::Sun)];
    }
    for(const auto& batch:scene.terrain)
    {
        if(!batch.snapshot.ready() || batch.snapshot.identity().frame!=observed.frame ||
            !batch.view.valid(batch.snapshot.draws().size()) || !batch.lighting.valid() ||
            !reflectionProbeSourceSameExtent({batch.view.width,batch.view.height},observed.extent)) return Check::InvalidScene;
        owned[static_cast<unsigned>(Pass::Terrain)]+=batch.snapshot.draws().size();
    }
    if(!scene.terrain.empty() && pbr.brdf.validate()!=SkyTextureCheck::Ready) return Check::InvalidScene;
    for(const auto& batch:scene.water)
    {
        if(!batch.snapshot.ready() || batch.snapshot.identity().frame!=observed.frame ||
            !batch.view.valid(batch.snapshot.draws().size()) ||
            !reflectionProbeSourceSameExtent({batch.view.width,batch.view.height},observed.extent) ||
            !batch.snapshot.parameters().productionOptics ||
            (!batch.snapshot.parameters().underwater && (!batch.lighting.ready() ||
                batch.lighting.frame()!=observed.frame ||
                !batch.camera.matches(batch.snapshot.identity().frame,batch.snapshot.identity().revision) ||
                !batch.camera.matchesProjectionGL(observed.projection))) ||
            (batch.snapshot.parameters().underwater && !batch.camera.empty()) ||
            scene.waterSampling.depthUnused!=batch.snapshot.parameters().underwater) return Check::InvalidScene;
        if(!batch.snapshot.parameters().underwater)for(const auto& matrices:batch.view.matrices)
            if(!matrices.glClipCaptured || !batch.camera.matchesDraw(matrices.modelView,matrices.glModelViewProjection))
                return Check::InvalidScene;
        owned[static_cast<unsigned>(Pass::Water)]+=batch.snapshot.draws().size();
    }
    if(!scene.water.empty() && (!scene.waterCheckpointExtent.valid() ||
        scene.waterCheckpointColorFormat!=0x881a || scene.waterCheckpointDepthFormat!=0x81a6 ||
        !scene.waterCopySampling.captured || !scene.waterCopySampling.valid() || scene.waterCopySampling.depthUnused ||
        !scene.waterSampling.captured || !scene.waterSampling.valid())) return Check::InvalidScene;
    if(!scene.exclusion.ready() || scene.exclusion.identity().frame!=observed.frame ||
        !scene.exclusionExtent.valid() ||
        !reflectionProbeSourceSameExtent(scene.exclusion.extent(),scene.exclusionExtent)) return Check::InvalidScene;
    owned[static_cast<unsigned>(Pass::Exclusion)]=scene.exclusion.draws().size();
    owned[static_cast<unsigned>(Pass::Lighting)]=1;
    for(unsigned pass=0;pass<owned.size();++pass)
        if(scene.census.passes[pass].captured!=owned[pass]) return Check::InvalidCensus;
    return Check::Ready;
}
} // namespace reflection_probe_source_capture_detail

// The established level-zero API retains its original strict profile.
inline ReflectionProbeSourceCheck validateReflectionProbeSourceScene(
    const ReflectionProbeSourceScene& scene,const ReflectionProbeUpdateConfig& config)
{ return reflection_probe_source_capture_detail::validateScene(scene,config,0); }

// Explicit same-level default admission. This is not the bounded object source
// and does not reinterpret an existing level-zero scene as a richer capture.
inline ReflectionProbeSourceCheck validateReflectionProbeSpatialDefaultScene(
    const ReflectionProbeSourceScene& scene,const ReflectionProbeUpdateConfig& config)
{
    if(config.sourceDomain!=ReflectionProbeSourceDomain::DefaultEnvironment ||
        config.probeLevel<1 || config.probeLevel>3)return ReflectionProbeSourceCheck::Unsupported;
    return reflection_probe_source_capture_detail::validateScene(scene,config,config.probeLevel);
}

struct ReflectionProbeSourceTicket
{
    ReflectionProbeUpdateIdentity identity;
    Id generation=0,serial=0;
    unsigned index=0;
};

class ReflectionProbeSourceCaptureQueue
{
public:
    static constexpr unsigned capacity=12;
    ReflectionProbeSourceCheck reset(ReflectionProbeUpdateIdentity identity,ReflectionProbeUpdateConfig config)
    {
        if(!identity.valid()) return ReflectionProbeSourceCheck::InvalidIdentity;
        if(!config.valid()) return ReflectionProbeSourceCheck::InvalidConfig;
        if(config.probeLevel!=0) return ReflectionProbeSourceCheck::Unsupported;
        const bool same=mIdentity==identity;
        cancel(); mIdentity=identity; mConfig=config;
        if(!same) mLastGeneration=0;
        return ReflectionProbeSourceCheck::Ready;
    }
    // Arm only at the observed actual default Direct face0; other probe or
    // phase observations never create a pending generation implicitly.
    ReflectionProbeSourceCheck arm(Id generation,Id actualProbe,
        const ReflectionProbeFaceObservation& observation,ReflectionProbeSourceTicket& ticket)
    {
        ticket={};
        if(!mIdentity.valid()) return ReflectionProbeSourceCheck::InvalidIdentity;
        if(mArmed) return ReflectionProbeSourceCheck::Busy;
        if(!generation || generation==invalidCompletion || generation<=mLastGeneration)
            return ReflectionProbeSourceCheck::StaleTicket;
        if(observation.phase!=ReflectionProbeSourcePhase::Direct || observation.face)
            return ReflectionProbeSourceCheck::WrongFace;
        const auto check=preflight(actualProbe,observation,0);
        if(check!=ReflectionProbeSourceCheck::Ready) return check;
        mGeneration=mLastGeneration=generation; mArmed=true;
        return start(observation,ticket);
    }
    ReflectionProbeSourceCheck beginFace(Id actualProbe,const ReflectionProbeFaceObservation& observation,
        ReflectionProbeSourceTicket& ticket)
    {
        ticket={};
        if(!mArmed) return ReflectionProbeSourceCheck::NotReady;
        if(mActive) return ReflectionProbeSourceCheck::Busy;
        if(mCaptured>=capacity) return ReflectionProbeSourceCheck::Limit;
        const auto check=preflight(actualProbe,observation,mCaptured);
        return check==ReflectionProbeSourceCheck::Ready ? start(observation,ticket) : check;
    }
    ReflectionProbeSourceScene* scene(const ReflectionProbeSourceTicket& ticket)
    { return matches(ticket)?&mWorking:nullptr; }
    ReflectionProbeSourceCheck seal(const ReflectionProbeSourceTicket& ticket)
    {
        if(!matches(ticket)) return ReflectionProbeSourceCheck::StaleTicket;
        if(!(mWorking.identity==mIdentity) || mWorking.generation!=mGeneration ||
            !sameObservation(mWorking.observation,mActiveObservation)) return ReflectionProbeSourceCheck::InvalidObservation;
        const auto check=validateReflectionProbeSourceScene(mWorking,mConfig);
        if(check!=ReflectionProbeSourceCheck::Ready) return check;
        // Move only after all gates pass. The sealed pointer exposes const data;
        // previous builder references now name an empty, separate builder.
        auto owned=std::make_shared<const ReflectionProbeSourceScene>(std::move(mWorking));
        mPackets[mCaptured++]=std::move(owned); mWorking={}; mActive=false;
        return ReflectionProbeSourceCheck::Ready;
    }
    std::shared_ptr<const ReflectionProbeSourceScene> peek() const
    { return mConsumed<mCaptured?mPackets[mConsumed]:nullptr; }
    std::shared_ptr<const ReflectionProbeSourceScene> peekFor(const ReflectionProbeUpdatePolicy& native) const
    {
        const auto packet=peek();
        return packet && packet->identity==native.identity() && packet->generation==native.generation() &&
            native.canAcceptFace(packet->observation)==ReflectionProbeUpdateCheck::Ready ? packet : nullptr;
    }
    bool consume(const std::shared_ptr<const ReflectionProbeSourceScene>& packet)
    {
        if(!packet || packet!=peek() || !(packet->identity==mIdentity) || packet->generation!=mGeneration)
            return false;
        mPackets[mConsumed++].reset();
        return true;
    }
    // Caller acknowledges publication/cancellation explicitly. Twelve packets
    // cannot turn into a thirteenth face or a silently rearmed next cycle.
    bool finish(Id generation)
    {
        if(!mArmed || mActive || generation!=mGeneration || mCaptured!=capacity || mConsumed!=capacity) return false;
        cancel(); return true;
    }
    void cancel()
    {
        if(mSerial<invalidCompletion-1) ++mSerial;
        mArmed=mActive=false; mGeneration=0;
        mCaptured=mConsumed=0; mWorking={}; mActiveObservation={}; mPackets={};
    }
    bool armed() const { return mArmed; }
    bool active() const { return mActive; }
    bool complete() const { return mArmed && mCaptured==capacity && !mActive; }
    unsigned captured() const { return mCaptured; }
    unsigned consumed() const { return mConsumed; }
    unsigned queued() const { return mCaptured-mConsumed; }
    Id generation() const { return mGeneration; }
    const ReflectionProbeUpdateIdentity& identity() const { return mIdentity; }
    const ReflectionProbeUpdateConfig& config() const { return mConfig; }
private:
    static bool sameObservation(const ReflectionProbeFaceObservation& a,const ReflectionProbeFaceObservation& b)
    {
        return a.frame==b.frame && a.camera==b.camera && a.phase==b.phase && a.face==b.face &&
            reflectionProbeSourceSameExtent(a.extent,b.extent) && a.origin==b.origin &&
            a.view==b.view && a.projection==b.projection && a.nearClip==b.nearClip &&
            a.farClip==b.farClip && a.profile==b.profile;
    }
    ReflectionProbeSourceCheck preflight(Id actualProbe,const ReflectionProbeFaceObservation& value,unsigned index) const
    {
        if(actualProbe!=mIdentity.defaultProbe) return ReflectionProbeSourceCheck::InvalidIdentity;
        const auto phase=index<6?ReflectionProbeSourcePhase::Direct:ReflectionProbeSourcePhase::Bounce;
        if(value.phase!=phase || value.face!=index%6) return ReflectionProbeSourceCheck::WrongFace;
        if(!value.frame || !value.camera || !reflectionProbeSourceSameExtent(value.extent,mConfig.sourceExtent()) ||
            !std::isfinite(value.nearClip) || !std::isfinite(value.farClip) ||
            value.nearClip<=0 || value.farClip<=value.nearClip ||
            !(value.profile==reflectionProbeSourceProfile(mConfig,phase)) ||
            !reflectionProbeSourceMatrixValid(value.view) || !reflectionProbeSourceMatrixValid(value.projection))
            return ReflectionProbeSourceCheck::InvalidObservation;
        for(float coordinate:value.origin) if(!std::isfinite(coordinate)) return ReflectionProbeSourceCheck::InvalidObservation;
        if(index && value.frame<mLastCapturedFrame) return ReflectionProbeSourceCheck::InvalidObservation;
        return ReflectionProbeSourceCheck::Ready;
    }
    ReflectionProbeSourceCheck start(const ReflectionProbeFaceObservation& observed,ReflectionProbeSourceTicket& ticket)
    {
        if(mSerial>=invalidCompletion-1) return ReflectionProbeSourceCheck::Limit;
        ++mSerial; mActive=true; mActiveObservation=observed;
        mLastCapturedFrame=observed.frame; mWorking={};
        mWorking.identity=mIdentity; mWorking.generation=mGeneration; mWorking.observation=observed;
        ticket={mIdentity,mGeneration,mSerial,mCaptured};
        return ReflectionProbeSourceCheck::Ready;
    }
    bool matches(const ReflectionProbeSourceTicket& ticket) const
    {
        return mArmed && mActive && ticket.identity==mIdentity && ticket.generation==mGeneration &&
            ticket.serial==mSerial && ticket.index==mCaptured;
    }
    ReflectionProbeUpdateIdentity mIdentity;
    ReflectionProbeUpdateConfig mConfig;
    Id mGeneration=0,mLastGeneration=0,mSerial=0,mLastCapturedFrame=0;
    bool mArmed=false,mActive=false;
    unsigned mCaptured=0,mConsumed=0;
    ReflectionProbeFaceObservation mActiveObservation;
    ReflectionProbeSourceScene mWorking;
    std::array<std::shared_ptr<const ReflectionProbeSourceScene>,capacity> mPackets{};
};
}
