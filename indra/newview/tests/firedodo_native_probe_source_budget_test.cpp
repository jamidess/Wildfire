// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Reuse authored original source-scene data only; neither inherited entrypoint
// runs. No GL context, device, image readback or memory query is performed.
#ifndef FIREDODO_NATIVE_ADAPTIVE_SOURCE_FIXTURE
#error Script supplies entrypoint-only renamed original source/filter fixtures.
#endif
#include FIREDODO_NATIVE_ADAPTIVE_SOURCE_FIXTURE
#include "../firedodo_native_probe_source_budget_query.h"
#include "../firedodo_native_reflection_probe_viewer_capture.h"
#include "../firedodo_native_probe_default_update.h"
#include "../firedodo_native_simple.h"
#include "../firedodo_native_tree.h"
#include <limits>
#include <stdexcept>

namespace source_budget_test
{
using namespace firedodo_native;
constexpr std::size_t MiB=1024u*1024u;
constexpr std::array<std::size_t,6> tiers{{64*MiB,128*MiB,256*MiB,512*MiB,1024*MiB,2048*MiB}};
unsigned checks=0;
void need(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
ProbeSourceBudget observation(std::uint64_t cpuTier,std::uint64_t gpuTier,std::uint64_t usage=7*MiB)
{
    ProbeSourceBudget result;result.availablePhysicalBytes=cpuTier*4;result.gpuBudgetBytes=gpuTier*3+usage;
    result.gpuCurrentUsageBytes=usage;result.cpuAvailableKnown=result.gpuBudgetKnown=result.gpuUsageKnown=true;return result;
}
void policy()
{
    need(ProbeSourcePayloadLimits::minFaceBytes==64*MiB && ProbeSourcePayloadLimits::maxFaceBytes==2048*MiB &&
        SkyTextureSnapshot::maxBytes==64ull*MiB && TerrainTexture::maxBytes==64ull*MiB,
        "adaptive hard ceiling is 2GiB and independent original-image limits remain 64MiB");
    for(const auto tier:tiers)
    {
        auto budget=observation(tier,tier);const auto lower=tier==tiers.front()?0:tier/2;
        need(ProbeSourcePayloadLimits::validFaceBytes(tier) && budget.select()==tier,"exact CPU-four-copy/GPU-three-copy headroom selects its tier");
        --budget.availablePhysicalBytes;need(budget.select()==lower,"one CPU byte below a tier falls to the next legal tier or refuses below64MiB");
        budget=observation(tier,tier);--budget.gpuBudgetBytes;need(budget.select()==lower,"one GPU byte below a tier falls to the next legal tier");
        budget=observation(tiers.back(),tier);need(budget.select()==tier,"GPU headroom independently bounds an abundant CPU observation");
        budget=observation(tier,tiers.back());need(budget.select()==tier,"CPU headroom independently bounds an abundant GPU observation");
        need(!ProbeSourcePayloadLimits::validFaceBytes(tier-1) && !ProbeSourcePayloadLimits::validFaceBytes(tier+1),
            "only six exact immutable per-face tiers are admitted");
        const auto selected=budget.select();need(selected<=budget.availablePhysicalBytes/4 &&
            selected<=(budget.gpuBudgetBytes-budget.gpuCurrentUsageBytes)/3,"selected tier preserves both explicit copy/upload headroom factors");
    }
    for(unsigned missing=0;missing<3;++missing)
    {
        auto budget=observation(tiers.back(),tiers.back());
        if(missing==0)budget.cpuAvailableKnown=false;if(missing==1)budget.gpuBudgetKnown=false;if(missing==2)budget.gpuUsageKnown=false;
        need(!budget.select(),"missing current CPU, GPU budget or GPU usage never falls back to the hard maximum");
    }
    auto budget=observation(tiers.back(),tiers.back());budget.availablePhysicalBytes=0;need(!budget.select(),"known zero available CPU memory refuses a face");
    budget=observation(tiers.back(),tiers.back());budget.gpuBudgetBytes=0;need(!budget.select(),"known zero GPU budget refuses without unsigned subtraction");
    budget=observation(tiers.back(),tiers.back());budget.gpuCurrentUsageBytes=budget.gpuBudgetBytes;
    need(!budget.select(),"exhausted GPU budget refuses a face");
    ++budget.gpuCurrentUsageBytes;need(!budget.select(),"GPU usage above budget cannot underflow into abundant memory");
    budget=observation(64*MiB,64*MiB,0);need(budget.select()==64*MiB,"known zero GPU usage is a valid idle adapter observation");
    const auto maximum=(std::numeric_limits<std::uint64_t>::max)();
    budget.availablePhysicalBytes=budget.gpuBudgetBytes=maximum;budget.gpuCurrentUsageBytes=0;
    need(budget.select()==tiers.back(),"near-UINT64_MAX observations divide safely and remain capped at1GiB");
    budget.gpuCurrentUsageBytes=maximum-1;need(!budget.select(),"one remaining GPU byte cannot wrap into a valid tier");
    need(!ProbeSourcePayloadLimits::validFaceBytes(0) && !ProbeSourcePayloadLimits::validFaceBytes((std::numeric_limits<std::size_t>::max)()),
        "zero and maximal integer payload limits are not legal tiers");
}
void queries()
{
    const auto desired=observation(512*MiB,512*MiB);unsigned cpuCalls=0,gpuCalls=0;
    const auto cpu=[&](std::uint64_t& available){++cpuCalls;available=desired.availablePhysicalBytes;return true;};
    const auto gpu=[&](std::uint64_t& budget,std::uint64_t& usage){++gpuCalls;budget=desired.gpuBudgetBytes;usage=desired.gpuCurrentUsageBytes;return true;};
    auto result=queryProbeSourceBudget(cpu,gpu);
    need(cpuCalls==1 && gpuCalls==1 && result.cpuAvailableKnown && result.gpuBudgetKnown && result.gpuUsageKnown &&
        result.availablePhysicalBytes==desired.availablePhysicalBytes && result.gpuBudgetBytes==desired.gpuBudgetBytes &&
        result.gpuCurrentUsageBytes==desired.gpuCurrentUsageBytes && result.select()==512*MiB,"actual portable query seam commits one successful independent CPU and atomic GPU observation");
    result=queryProbeSourceBudget([](std::uint64_t& value){value=999;return false;},gpu);
    need(!result.cpuAvailableKnown && !result.availablePhysicalBytes && result.gpuBudgetKnown && result.gpuUsageKnown &&
        result.gpuBudgetBytes==desired.gpuBudgetBytes && !result.select(),"failed CPU query cannot publish partially written values or suppress valid GPU diagnostics");
    result=queryProbeSourceBudget(cpu,[](std::uint64_t& budget,std::uint64_t& usage){budget=999;usage=1;return false;});
    need(result.cpuAvailableKnown && !result.gpuBudgetKnown && !result.gpuUsageKnown && !result.gpuBudgetBytes && !result.gpuCurrentUsageBytes && !result.select(),
        "failed GPU query commits neither partially written field and retains a valid CPU observation");
    result=queryProbeSourceBudget([](std::uint64_t& value)->bool{value=999;throw std::runtime_error("CPU query");},gpu);
    need(!result.cpuAvailableKnown && !result.availablePhysicalBytes && result.gpuBudgetKnown && !result.select(),"throwing CPU callback remains unknown without escaping noexcept query seam");
    result=queryProbeSourceBudget(cpu,[](std::uint64_t& budget,std::uint64_t& usage)->bool{budget=999;usage=1;throw std::runtime_error("GPU query");});
    need(result.cpuAvailableKnown && !result.gpuBudgetKnown && !result.gpuUsageKnown && !result.gpuBudgetBytes && !result.gpuCurrentUsageBytes && !result.select(),
        "throwing GPU callback cannot leave an apparently known partial adapter observation");
    cpuCalls=gpuCalls=0;
    result=queryProbeSourceBudget([&](std::uint64_t&){++cpuCalls;return false;},[&](std::uint64_t&,std::uint64_t&){++gpuCalls;return false;});
    need(cpuCalls==1 && gpuCalls==1 && !result.select(),"both real query adapters are attempted independently even when neither succeeds");
    result=queryProbeSourceBudget([](std::uint64_t& available){available=0;return true;},gpu);
    need(result.cpuAvailableKnown && !result.select(),"known zero CPU availability remains distinct from query failure and refuses admission");
    result=queryProbeSourceBudget(cpu,[](std::uint64_t& budget,std::uint64_t& usage){budget=0;usage=0;return true;});
    need(result.gpuBudgetKnown && result.gpuUsageKnown && !result.select(),"known zero GPU budget remains distinct from query failure");
}
struct Fixture
{
    ProbeSourceContext source;ReflectionProbeUpdateConfig config;ReflectionProbeFaceObservation camera;
    ProbeSourceSelectionObservation selection;TerrainLightingParameters lighting;TerrainPbrLightingSnapshot pbr;
    PbrMeshSnapshot geometry;GrassFrameView view;ProbeEnvironmentBatch environment;
    Fixture()
    {
        config.resolution=64;config.probeLevel=3;config.sourceDomain=ReflectionProbeSourceDomain::BoundedEnvironmentGeometry;
        source.identity={1,2,3,4,17};source.frame=700;source.resolution=64;source.sourceExtent={256,256};
        source.origin={{1,2,3}};source.nearClip=.25f;source.resetFade=1;source.baseAmbiance=1;
        camera.frame=source.frame;camera.camera=80;camera.extent=source.sourceExtent;camera.origin=source.origin;
        camera.nearClip=.25f;camera.farClip=128;camera.view=camera.projection=probe_source_test::identity();
        camera.view[12]=-1;camera.view[13]=-2;camera.view[14]=-3;camera.profile=reflectionProbeSourceProfile(config,source.phase);
        selection.frame=source.frame;selection.revision=201;selection.managerEpoch=1;selection.source=source;selection.view=camera.view;
        selection.rows={{1,10,11,12,0},source.identity};
        WaterProbeInfluence global;global.sphere={{-1,-2,-3,4096}};global.parameters={{0,.5f,1,-4096}};global.index={{0,-1,0,0}};
        WaterProbeInfluence local;local.sphere={{0,0,0,20}};local.parameters={{0,.5f,.25f,.25f}};local.index={{17,-1,0,1}};
        std::array<std::int32_t,256> buckets;buckets.fill(1);
        need(selection.volume.capture(source.frame,selection.revision,88,18,{global,local},buckets)==WaterProbeVolumeCheck::Ready,"authored selector is admitted by the real source-volume contract");
        pbr.frame=source.frame;pbr.brdf=probe_source_test::lookup(SkyTextureRole::Environment,90,{{.5f,.125f,0,1}});
        pbr.legacyLightFunc=probe_source_test::lookup(SkyTextureRole::Environment,91,{{.25f,0,0,1}});
        pbr.inverseProjection=terrainLightingInverseProjection(camera.projection);pbr.maxProbeLod=5;pbr.irradianceScale=0;pbr.radianceScale=.5f;
        pbr.defaultProbeCenterEye={{-1,-2,-3}};pbr.defaultProbeRadius=4096;
        std::array<PbrMeshVertex,3> vertices{};vertices[1].position[0]=1;vertices[2].position[1]=1;
        for(auto& vertex:vertices){vertex.normal={{0,0,1}};vertex.tangent={{1,0,0,1}};vertex.color={{255,255,255,255}};}
        const std::array<std::uint32_t,3> indices{{0,1,2}};PbrMeshDrawSource draw;draw.resource=99;draw.revision=1;
        draw.vertices=vertices.data();draw.vertexCount=3;draw.indices=indices.data();draw.indexCount=3;draw.textures.fill(&pbr.brdf);
        need(geometry.capture({source.frame,1,99,1},&draw,1)==GrassCheck::Ready,"actual PBR snapshot owns tiny original asset and geometry");
        view.width=view.height=256;view.clear={};GrassDrawMatrices matrices;matrices.modelView=treeMatrixFromOpenGL(camera.view);
        matrices.modelViewProjection=treeClipFromOpenGL(camera.view);view.matrices={matrices};
        environment.observed=true;environment.skyPolicy={source.frame,source.sourceExtent,1,0};
        for(auto& pass:environment.census)pass={true,true,false,0,0};
        environment.pass(ProbeEnvironmentFamily::Clouds)={false,true,true,0,0};
    }
    bool begin(ProbePbrViewerCapture& collector,std::size_t limit) const
    {return collector.begin(source,3,config.sourceDomain,limit) && collector.camera(source,camera);}
    std::shared_ptr<const ProbePbrCapturedFace> seal(std::size_t limit) const
    {
        ProbePbrViewerCapture collector;need(begin(collector,limit),"real local collector captures its chosen legal tier before original inputs");
        need(collector.capture(geometry,view,1,1,0,0) && collector.empty(PbrMeshMode::AlphaMask,0) &&
            collector.emptySimple(TexturedMeshMode::OpaqueSimple,0) && collector.emptySimple(TexturedMeshMode::AlphaMask,0) &&
            collector.emptyLegacy(0) && collector.emptyFullbright(false,3) && collector.emptyFullbright(true,3) &&
            collector.emptyShiny(3) && collector.emptyBump(3) && collector.emptyPostBump(3) && collector.captureEnvironment(environment) &&
            collector.lighting(selection,lighting,pbr) && collector.finish(source,selection),"real source collector seals complete bounded family observations and original assets");
        return collector.sealed();
    }
    ProbeDefaultCapturedFace defaultFace(std::size_t limit) const
    {
        ProbeDefaultCapturedFace out;out.ticket=nextProbeSourceVersion();out.source=source;out.source.identity=selection.rows[0];out.source.defaultEnvironment=true;
        out.config=config;out.config.sourceDomain=ReflectionProbeSourceDomain::DefaultEnvironment;out.payloadByteLimit=limit;
        auto observation=camera;observation.profile=reflectionProbeSourceProfile(out.config,source.phase);
        out.scene=probe_source_test::scene({1,2,3,out.source.identity.sourceSerial,4,5},1,observation,.5f,0,1);
        out.scene.features.refmapLevel=3;out.selection=selection;out.selection.source=out.source;
        need(out.spatial.capture(source.frame,selection.revision,3,selection.volume,pbr.environmentTransform)==SpatialProbeCheck::Ready,"authored same-level default retains original spatial selection metadata");
        out.scene.pbrLighting.environmentTransform=out.spatial.environmentTransform();out.scene.defaultProbeInfluence=selection.volume.influences()[0];
        out.scene.pbrLighting.defaultProbeCenterEye=pbr.defaultProbeCenterEye;
        out.post.atmosphere.frame=source.frame;out.post.atmosphere.extent=source.sourceExtent;out.post.atmosphere.observed=true;
        out.post.waterHaze.observed=true;WaterHazeParameters disabled;disabled.enabled=false;
        need(out.post.waterHaze.snapshot.capture({source.frame,1,193,1},source.sourceExtent,disabled,nullptr,0)==GrassCheck::Ready,"default source explicitly observes an empty disabled water-haze pass");
        out.post.localLightsObserved=true;
        std::string diagnostic;const bool valid=probeDefaultCapturedFacePayload(out,out.payloadBytes,limit) && validateProbeDefaultCapturedFace(out,&diagnostic);
        if(!valid)std::cerr<<"default budget fixture: "<<diagnostic<<'\n';
        need(valid,"genuine typed level3 default scene and chosen budget validate without a native device");
        return out;
    }
};
void actors()
{
    Fixture f;
    for(const auto tier:tiers)
    {
        ProbePbrViewerCapture collector;need(f.begin(collector,tier) && collector.byteLimit()==tier && collector.current()->payloadByteLimit==tier,
            "local actor stores each exact selected tier before its first reservation");
        const auto ticket=collector.current()->ticket;
        need(!collector.begin(f.source,3,f.config.sourceDomain,tiers.back()) && collector.current()->ticket==ticket && collector.byteLimit()==tier,
            "an active local face cannot be re-begun to borrow the hard ceiling");
        need(collector.reserveEnvironment(tier) && !collector.remainingPayloadBytes() && !collector.reserveEnvironment(1) &&
            collector.current()->payloadBytes==tier && collector.byteLimit()==tier,"real local actor enforces exact selected reservation and one-byte overflow");
        collector.cancel();need(!collector.current() && !collector.byteLimit(),"local cancel releases its per-face reservation and budget");
        auto context=f.source;context.identity=f.selection.rows[0];context.defaultEnvironment=true;auto config=f.config;config.sourceDomain=ReflectionProbeSourceDomain::DefaultEnvironment;
        ReflectionProbeViewerCapture actor;
        need(actor.beginSameLevelDefault(context,config,{1,2,3,context.identity.sourceSerial,4,5},1,tier) && actor.byteLimit()==tier &&
            actor.sameLevelDefault->payloadByteLimit==tier,"real default actor stores each selected tier including face metadata overhead");
        const auto remaining=actor.remainingPayloadBytes();
        need(remaining<tier && actor.reserveSource(remaining) && !actor.remainingSource() && !actor.reserveSource(1) && actor.byteLimit()==tier,
            "default metadata and reservation use the chosen face limit rather than the global maximum");
        actor.cancelSameLevelDefault();need(!actor.sameLevelDefault && !actor.sameLevelReserved,"default cancellation releases the prior face reservation");
    }
    for(const auto illegal:{std::size_t(0),tiers.front()-1,tiers.front()+1,tiers.back()+1,(std::numeric_limits<std::size_t>::max)()})
    {
        ProbePbrViewerCapture collector;need(!collector.begin(f.source,3,f.config.sourceDomain,illegal) && !collector.current(),"illegal local budget rejects before original payload allocation");
        auto context=f.source;context.identity=f.selection.rows[0];context.defaultEnvironment=true;auto config=f.config;config.sourceDomain=ReflectionProbeSourceDomain::DefaultEnvironment;
        ReflectionProbeViewerCapture actor;need(actor.beginSameLevelDefault(context,config,{1,2,3,10,4,5},1,tiers.front()),"default guard control starts a valid face");
        const auto* before=actor.sameLevelDefault.get();const auto remaining=actor.remainingSource();
        need(!actor.beginSameLevelDefault(context,config,{1,2,3,10,4,5},1,illegal) && actor.sameLevelDefault.get()==before &&
            actor.remainingSource()==remaining && actor.byteLimit()==tiers.front(),"invalid replacement budget cannot mutate an existing default face");
    }
    auto& global=probePbrViewerCapture();auto& environmentActor=localProbeEnvironmentCapture();
    const auto start=[&](std::size_t limit){environmentActor.cancelLocalEnvironment();global.cancel();
        need(f.begin(global,limit) && environmentActor.beginLocalEnvironment(f.camera),"actual shared local environment actor begins under its collector's frozen tier");};
    start(256*MiB);need(!environmentActor.reserveSource(300*MiB) && environmentActor.byteLimit()==256*MiB,"historical256MiB selected face rejects a300MiB logical reservation without allocation");
    auto memory=observation(512*MiB,512*MiB);const auto chosen=memory.select();start(chosen);
    need(chosen==512*MiB && environmentActor.reserveSource(300*MiB) && environmentActor.byteLimit()==chosen,"real adaptive512MiB actor admits the same capacity-only300MiB reservation");
    memory=observation(64*MiB,64*MiB);need(memory.select()==64*MiB && global.byteLimit()==512*MiB && environmentActor.byteLimit()==512*MiB,
        "later memory observations cannot alter a face already capturing original inputs");
    start(observation(tiers.back(),tiers.back()).select());need(environmentActor.reserveSource(768*MiB) && environmentActor.byteLimit()==tiers.back(),
        "real1GiB tier admits a768MiB logical reservation without manufacturing a large payload");
    const auto before=global.current()->payloadBytes;need(!environmentActor.reserveSource((std::numeric_limits<std::size_t>::max)(),2) &&
        global.current()->payloadBytes==before && global.failed() && !environmentActor.remainingSource(),
        "count-times-stride overflow preserves the payload and closes further admission for the failed face");
    environmentActor.cancelLocalEnvironment();global.cancel();
}
void sealedAdmission()
{
    Fixture f;const auto local=f.seal(tiers.front());auto global=f.defaultFace(tiers.front());
    NativeLocalProbeUpdateScope localScope;localScope.source=f.source.identity;localScope.config=f.config;localScope.backendEpoch=1;
    NativeDefaultProbeUpdateScope defaultScope;defaultScope.source=global.source.identity;defaultScope.config=global.config;defaultScope.backendEpoch=1;
    need(local && local->payloadByteLimit==tiers.front() && local->payloadBytes<tiers.front() &&
        NativeProbePublicationRegistry::validateCaptureMetadata(*local,1) && nativeLocalProbeCaptureAdmission(*local,localScope,ReflectionProbeSourcePhase::Direct,0)==NativeLocalProbeUpdateCheck::Accepted,
        "real sealed lower-budget local packet passes the same registry and queue validator");
    need(NativeProbePublicationRegistry::validateDefaultCaptureMetadata(global,1) &&
        nativeDefaultProbeCaptureAdmission(global,defaultScope,ReflectionProbeSourcePhase::Direct,0)==NativeLocalProbeUpdateCheck::Accepted,
        "valid original default packet carries its own selected lower budget through registry and queue admission");
    for(const auto tier:tiers)
    {
        auto other=*local;other.payloadByteLimit=tier;auto otherDefault=global;otherDefault.payloadByteLimit=tier;
        need(NativeProbePublicationRegistry::validateCaptureMetadata(other,1) && NativeProbePublicationRegistry::validateDefaultCaptureMetadata(otherDefault,1),
            "legal value copies that fit another legal tier remain valid resource metadata without an invented identity seal");
    }
    for(const auto illegal:{std::size_t(0),tiers.front()-1,tiers.front()+1,tiers.back()+1,(std::numeric_limits<std::size_t>::max)()})
    {
        auto bad=*local;bad.payloadByteLimit=illegal;auto badDefault=global;badDefault.payloadByteLimit=illegal;
        need(!NativeProbePublicationRegistry::validateCaptureMetadata(bad,1) && nativeLocalProbeCaptureAdmission(bad,localScope,ReflectionProbeSourcePhase::Direct,0)==NativeLocalProbeUpdateCheck::Limit,
            "local registry and pending queue both reject an illegal or above-hard-ceiling face limit");
        need(!NativeProbePublicationRegistry::validateDefaultCaptureMetadata(badDefault,1) && nativeDefaultProbeCaptureAdmission(badDefault,defaultScope,ReflectionProbeSourcePhase::Direct,0)==NativeLocalProbeUpdateCheck::Limit,
            "default registry and pending queue both reject an illegal or above-hard-ceiling face limit");
    }
    auto bad=*local;bad.payloadBytes=tiers.front()+1;auto badDefault=global;badDefault.payloadBytes=tiers.front()+1;
    need(bad.payloadBytes<ProbeSourcePayloadLimits::maxFaceBytes && !NativeProbePublicationRegistry::validateCaptureMetadata(bad,1) &&
        nativeLocalProbeCaptureAdmission(bad,localScope,ReflectionProbeSourcePhase::Direct,0)==NativeLocalProbeUpdateCheck::Limit,
        "local packet above its frozen64MiB budget cannot borrow from1GiB even when the claimed bytes are below hard maximum");
    need(!NativeProbePublicationRegistry::validateDefaultCaptureMetadata(badDefault,1) &&
        nativeDefaultProbeCaptureAdmission(badDefault,defaultScope,ReflectionProbeSourcePhase::Direct,0)==NativeLocalProbeUpdateCheck::Limit,
        "default packet above its own frozen budget cannot use the global hard ceiling");
    bad=*local;bad.payloadBytes=(std::numeric_limits<std::size_t>::max)();badDefault=global;badDefault.payloadBytes=bad.payloadBytes;
    need(nativeLocalProbeCaptureAdmission(bad,localScope,ReflectionProbeSourcePhase::Direct,0)==NativeLocalProbeUpdateCheck::Limit &&
        nativeDefaultProbeCaptureAdmission(badDefault,defaultScope,ReflectionProbeSourcePhase::Direct,0)==NativeLocalProbeUpdateCheck::Limit,
        "maximal claimed payload rejects before any queue copy or subtraction");
    need(local->payloadByteLimit==tiers.front() && local->payloadBytes<tiers.front(),"public counterfactual mutations do not alter the original immutable sealed face");
}
void nonIndexedSimpleSplitBudget()
{
    // Reproduces live frame=45259: non-indexed rigged/static Simple draws cannot split per triangle.
    SimpleDrawSplitBudget nonIndexed{},indexed{};
    need(computeSimpleDrawSplitBudget(false,4096,18000,nonIndexed) && nonIndexed.groupCount==1 &&
        nonIndexed.splitVertices==4096 && nonIndexed.splitIndices==18000,
        "non-indexed Simple draw reserves 1 draw group and actual vertex count instead of 6000 triangle groups");
    need(computeSimpleDrawSplitBudget(true,4096,18000,indexed) && indexed.groupCount==6000 &&
        indexed.splitVertices==18000 && indexed.splitIndices==18000,
        "multi-texture indexed Simple draw retains worst-case per-triangle group split budget");
    SimpleDrawSplitBudget clamped{};
    need(computeSimpleDrawSplitBudget(false,9000,3000,clamped) && clamped.groupCount==1 && clamped.splitVertices==3000,
        "non-indexed split vertices clamp to indexCount when vertex buffer exceeds referenced indices");
    need(!computeSimpleDrawSplitBudget(false,0,300,clamped) && !computeSimpleDrawSplitBudget(false,100,2,clamped),
        "empty vertices or sub-triangle index counts fail closed");

    const std::size_t perGroupFixed=sizeof(GrassDrawSource)+sizeof(GrassDrawMatrices);
    const std::size_t poseBytes=110u*sizeof(std::array<float,12>); // 110 skin joints = 5280 bytes
    std::size_t nonIndexedReserve=0,indexedReserve=0;
    need(simpleSourceDrawReserveBytes(false,4096,18000,perGroupFixed,poseBytes,nonIndexedReserve) &&
        simpleSourceDrawReserveBytes(true,4096,18000,perGroupFixed,poseBytes,indexedReserve),
        "both non-indexed and indexed Simple reserve helpers compute checked byte totals");
    // Old unconditional triangle-group reservation exceeded 33 MiB for a single 6k-tri skinned draw;
    // actual non-indexed reservation is < 600 KiB and fits inside a tight 2 MiB remaining face budget.
    need(indexedReserve>32*MiB && nonIndexedReserve<MiB,"non-indexed skinned draw avoids >32 MiB phantom pose-group multiplication");
    Fixture f;ProbePbrViewerCapture collector;
    need(f.begin(collector,64*MiB) && collector.reserveEnvironment(62*MiB) &&
        collector.remainingPayloadBytes()==2*MiB,"tight face has 2 MiB remaining");
    need(nonIndexedReserve<=collector.remainingPayloadBytes() && indexedReserve>collector.remainingPayloadBytes(),
        "non-indexed Simple draw fits within remaining 2 MiB where old 6000-group reservation failed with source-geometry-read-budget");
}
void crossFamilySharedTextureDeduplicationAndMoveCapture()
{
    Fixture f;
    // 12 unique 48 MiB RGBA8 textures = 576 MiB unique texel bytes (< 1 GiB hard limit),
    // referenced 37 times across PBR Opaque, PBR AlphaMask, Simple Opaque, Simple AlphaMask,
    // Legacy, Fullbright, PostBump, 4-region PBR Terrain, Grass, and Tree (> 1.73 GiB un-deduplicated).
    std::array<SkyTextureSnapshot,12> shared{};
    std::array<const void*,12> identities{};
    for(unsigned idx=0;idx<shared.size();++idx)
    {
        auto& tex=shared[idx];
        tex.resource=8000+idx;tex.revision=9000+idx;
        tex.role=SkyTextureRole::Environment;tex.format=SkyTextureFormat::LinearRGBA8;
        tex.u=SkyTextureWrap::Repeat;tex.v=SkyTextureWrap::Repeat;tex.filter=SkyTextureFilter::Linear;
        SkyTextureMip mip;mip.width=4096;mip.height=3072;
        mip.bytes=MipByteBuffer(48*MiB,static_cast<std::uint8_t>(17+idx*13));
        mip.bytes.share();
        identities[idx]=mip.bytes.sharedIdentity();
        need(identities[idx]!=nullptr,"shared mip buffer has stable identity");
        tex.mips.push_back(std::move(mip));
        need(tex.validate()==SkyTextureCheck::Ready,"48 MiB shared original texture validates");
    }

    const std::array<std::uint32_t,3> triIndices{{0,1,2}};
    GrassFrameView view1=f.view;view1.matrices[0].normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
    GrassFrameView view2=view1;view2.matrices.push_back(view1.matrices[0]);

    // 1. PBR Opaque (4 slots: shared[0..3] = 192 MiB) & PBR AlphaMask (4 slots: shared[2..5] = 192 MiB)
    std::array<PbrMeshVertex,3> pbrVerts{};pbrVerts[1].position[0]=1;pbrVerts[2].position[1]=1;
    for(auto& v:pbrVerts){v.normal={{0,0,1}};v.tangent={{1,0,0,1}};v.color={{255,255,255,255}};}
    PbrMeshDrawSource pbrOpaqueDraw{};pbrOpaqueDraw.resource=8101;pbrOpaqueDraw.revision=1;
    pbrOpaqueDraw.vertices=pbrVerts.data();pbrOpaqueDraw.vertexCount=3;pbrOpaqueDraw.indices=triIndices.data();pbrOpaqueDraw.indexCount=3;
    pbrOpaqueDraw.textures={{&shared[0],&shared[1],&shared[2],&shared[3]}};
    PbrMeshSnapshot pbrOpaque;
    need(pbrOpaque.capture({f.source.frame,1,8101,1},&pbrOpaqueDraw,1)==GrassCheck::Ready,"PBR opaque captures shared textures");

    PbrMeshDrawSource pbrMaskDraw=pbrOpaqueDraw;pbrMaskDraw.resource=8102;pbrMaskDraw.material.minimumAlpha=.5f;
    pbrMaskDraw.textures={{&shared[2],&shared[3],&shared[4],&shared[5]}};
    PbrMeshSnapshot pbrMask;
    need(pbrMask.capture({f.source.frame,1,8102,1},&pbrMaskDraw,1,nullptr,PbrMeshMode::AlphaMask)==GrassCheck::Ready,
        "PBR alpha-mask captures overlapping shared textures");

    // 2. Simple Opaque (shared[4], shared[6] = 96 MiB) & Simple AlphaMask (shared[5], shared[7] = 96 MiB)
    std::array<GrassVertex,3> grassVerts{};grassVerts[1].position[0]=1;grassVerts[2].position[1]=1;
    for(auto& v:grassVerts){v.normal={{0,0,1}};v.color={{255,255,255,255}};}
    std::array<GrassDrawSource,2> simpleOpaqueDraws{};
    for(unsigned d=0;d<2;++d)
    {
        simpleOpaqueDraws[d].resource=8200+d;simpleOpaqueDraws[d].revision=1;
        simpleOpaqueDraws[d].vertices=grassVerts.data();simpleOpaqueDraws[d].vertexCount=3;
        simpleOpaqueDraws[d].indices=triIndices.data();simpleOpaqueDraws[d].indexCount=3;
        simpleOpaqueDraws[d].texture=&shared[d?6:4];
    }
    GrassSnapshot simpleOpaque;
    need(simpleOpaque.capture({f.source.frame,1,8210,1},simpleOpaqueDraws.data(),2)==GrassCheck::Ready,
        "Simple opaque captures 2 draws");
    std::array<GrassDrawSource,2> simpleMaskDraws=simpleOpaqueDraws;
    simpleMaskDraws[0].texture=&shared[5];simpleMaskDraws[0].alphaCutoff=.5f;
    simpleMaskDraws[1].texture=&shared[7];simpleMaskDraws[1].alphaCutoff=.5f;
    GrassSnapshot simpleMask;
    need(simpleMask.capture({f.source.frame,1,8211,1},simpleMaskDraws.data(),2)==GrassCheck::Ready,
        "Simple mask captures 2 draws");

    // 3. Legacy Material (shared[6], shared[7], shared[8] = 144 MiB) & Bump (shared[8], shared[9] = 96 MiB)
    std::array<LegacyMaterialVertex,3> legVerts{};
    for(unsigned i=0;i<3;++i){legVerts[i].position=pbrVerts[i].position;legVerts[i].normal={{0,0,1}};legVerts[i].tangent={{1,0,0,1}};legVerts[i].color={{255,255,255,255}};}
    LegacyMaterialDrawSource legDraw{};legDraw.resource=8301;legDraw.revision=1;
    legDraw.vertices=legVerts.data();legDraw.vertexCount=3;legDraw.indices=triIndices.data();legDraw.indexCount=3;
    legDraw.textures={{&shared[6],&shared[7],&shared[8]}};
    LegacyMaterialSnapshot legacySnap;
    need(legacySnap.capture({f.source.frame,1,8301,1},&legDraw,1)==GrassCheck::Ready,"Legacy captures 3 shared textures");

    LegacyMaterialDrawSource bumpDraw=legDraw;bumpDraw.resource=8302;
    bumpDraw.material.hasNormalMap=true;bumpDraw.material.hasSpecularMap=false;bumpDraw.material.emissiveBrightness=0;
    bumpDraw.textures={{&shared[8],&shared[9],&shared[8]}};
    LegacyMaterialSnapshot bumpSnap;
    need(bumpSnap.capture({f.source.frame,1,8302,1},&bumpDraw,1)==GrassCheck::Ready,"Bump captures shared diffuse/normal textures");

    // 4. PostBump (shared[9], shared[10] = 96 MiB)
    std::array<PostBumpVertex,3> postVerts{};
    for(unsigned i=0;i<3;++i){postVerts[i].position=pbrVerts[i].position;postVerts[i].uv0={{0,0}};postVerts[i].uv1={{1,0}};}
    PostBumpDrawSource postDraw{};postDraw.resource=8401;postDraw.revision=1;
    postDraw.vertices=postVerts.data();postDraw.vertexCount=3;postDraw.indices=triIndices.data();postDraw.indexCount=3;
    postDraw.textures={{&shared[9],&shared[10]}};postDraw.state.polygonOffsetDepthUnit=1.f/16777215.f;
    PostBumpSnapshot postSnap;
    need(postSnap.capture({f.source.frame,1,8401,1},&postDraw,1)==GrassCheck::Ready,"PostBump captures 2 shared textures");

    // 5. Environment: 4-region PBR Terrain (4 * 5 * 48 MiB = 960 MiB un-deduplicated!) + Grass (48 MiB) + Tree (48 MiB)
    ProbeEnvironmentBatch env=f.environment;
    std::array<TerrainVertex,3> terVerts{};
    terVerts[0].position={{0,0,.5f}};terVerts[1].position={{1,0,.5f}};terVerts[2].position={{0,1,.5f}};
    ReflectionProbeSourceTerrainBatch terrainBatch;
    for(unsigned region=0;region<4;++region)
    {
        std::array<TerrainTexture,5> terImgs{};
        const std::array<unsigned,5> pick{{0,3,6,10,11}};
        for(unsigned s=0;s<5;++s)
        {
            const auto& src=shared[pick[s]];
            auto& dst=terImgs[s];
            dst.resource=src.resource;dst.revision=src.revision+region*100+s;
            dst.role=s==4?TerrainTextureRole::AlphaRamp:static_cast<TerrainTextureRole>(unsigned(TerrainTextureRole::BaseColor0)+s);
            dst.format=TerrainTextureFormat::LinearRGBA8;dst.u=TerrainTextureWrap::Repeat;dst.v=TerrainTextureWrap::Repeat;
            dst.filter=TerrainTextureFilter::Linear;
            dst.mips={{src.mips[0].width,src.mips[0].height,src.mips[0].bytes}};
        }
        TerrainMaterialState state;state.mode=TerrainMode::PbrMaterials;state.pbrDetailMode=-4;
        state.objectPlaneS[3]=static_cast<float>(region*256u);
        TerrainDrawSource tDraw{};tDraw.resource=8500+region;tDraw.revision=1;
        tDraw.vertices=terVerts.data();tDraw.vertexCount=3;tDraw.indices=triIndices.data();
        tDraw.indexCount=3;tDraw.selectedIndexCount=3;
        TerrainSnapshot regionSnap;
        need(regionSnap.capture({f.source.frame,1,8510+region,1},state,terImgs.data(),terImgs.size(),&tDraw,1)==TerrainCheck::Ready,
            "region PBR terrain captures 5 shared 48 MiB textures");
        if(region==0)terrainBatch.snapshot=std::move(regionSnap);
        else need(terrainBatch.snapshot.appendMaterialPools(regionSnap)==TerrainCheck::Ready,"multi-region terrain pool append");
    }
    TerrainDrawMatrices terMat{};terMat.modelView=view1.matrices[0].modelView;
    terMat.modelViewProjection=view1.matrices[0].modelViewProjection;terMat.normalTransform=view1.matrices[0].modelView;
    terrainBatch.view.width=view1.width;terrainBatch.view.height=view1.height;
    terrainBatch.view.matrices={terMat,terMat,terMat,terMat};
    env.terrain.push_back(std::move(terrainBatch));
    env.pass(ProbeEnvironmentFamily::Terrain)={true,true,false,4,4};

    ProbeEnvironmentGrassBatch grassBatch;grassBatch.view=view1;
    GrassDrawSource gDraw{};gDraw.resource=8601;gDraw.revision=1;gDraw.vertices=grassVerts.data();gDraw.vertexCount=3;
    gDraw.indices=triIndices.data();gDraw.indexCount=3;gDraw.texture=&shared[10];gDraw.alphaCutoff=.5f;
    need(grassBatch.geometry.capture({f.source.frame,1,8601,1},&gDraw,1)==GrassCheck::Ready,"Grass captures shared 48 MiB texture");
    env.grass.push_back(std::move(grassBatch));
    env.pass(ProbeEnvironmentFamily::Grass)={true,true,false,1,1};

    std::array<TreeVertex,3> treeVerts{};treeVerts[1].position[0]=1;treeVerts[2].position[1]=1;
    TreeDrawSource trDraw{};trDraw.resource=8701;trDraw.revision=1;trDraw.vertices=treeVerts.data();trDraw.vertexCount=3;
    trDraw.indices=triIndices.data();trDraw.indexCount=3;trDraw.model=trDraw.previousModel=probe_source_test::identity();
    TreeGeometrySnapshot treeGeom;const TreeIdentity treeId{f.source.frame,1,8701,1};
    need(treeGeom.capture(treeId,&trDraw,1)==TreeCheck::Ready,"Tree geometry capture");
    ProbeEnvironmentTreeBatch treeBatch;
    need(treeBatch.geometry.capture(treeId,{},shared[11],treeGeom)==TreeCheck::Ready,"Tree captures shared 48 MiB texture");
    TreeDrawMatrices treeMat{};treeMat.modelView=view1.matrices[0].modelView;
    treeMat.modelViewProjection=view1.matrices[0].modelViewProjection;treeMat.normalTransform=view1.matrices[0].normalTransform;
    treeBatch.view.width=view1.width;treeBatch.view.height=view1.height;treeBatch.view.matrices={treeMat};
    env.trees.push_back(std::move(treeBatch));
    env.pass(ProbeEnvironmentFamily::Tree)={true,true,false,1,1};

    // Un-deduplicated sum across all batches exceeds 1.8 GiB, while unique sum is ~576 MiB (< 1 GiB).
    ProbePbrViewerCapture collector;
    need(f.begin(collector,1024*MiB),"collector begins at unchanged 1 GiB maxFaceBytes");
    auto vPbrOpaque=view1,vPbrMask=view1,vSimpleOpaque=view2,vSimpleMask=view2,vLegacy=view1,vBump=view1,vPost=view1;
    need(collector.capture(std::move(pbrOpaque),std::move(vPbrOpaque),1,1,0,0),"move-capture PBR opaque");
    // Interleaved environment pre-reservation mid-face before AlphaMask/Bump/PostBump:
    need(collector.reserveEnvironmentMip(shared[0].mips[0].bytes) && collector.reserveEnvironmentMip(shared[10].mips[0].bytes) &&
        collector.reserveEnvironment(64*1024),"interleaved environment mip and metadata reservation succeeds");
    const bool sealedOk=collector.capture(std::move(pbrMask),std::move(vPbrMask),1,1,0,0) &&
        collector.captureSimple(TexturedMeshMode::OpaqueSimple,std::move(simpleOpaque),std::move(vSimpleOpaque),2,2,0,0) &&
        collector.captureSimple(TexturedMeshMode::AlphaMask,std::move(simpleMask),std::move(vSimpleMask),2,2,0,0) &&
        collector.captureLegacy(std::move(legacySnap),std::move(vLegacy),1,1,0,0,0x00ffffffu) &&
        collector.emptyFullbright(false,3) && collector.emptyFullbright(true,3) && collector.emptyShiny(3) &&
        collector.captureBump(std::move(bumpSnap),std::move(vBump),1,1,0,3) &&
        collector.capturePostBump(std::move(postSnap),std::move(vPost),1,1,0,3) &&
        collector.captureEnvironment(std::move(env)) &&
        collector.lighting(f.selection,f.lighting,f.pbr) && collector.finish(f.source,f.selection);
    if(!sealedOk)std::cerr<<"crossFamily seal failed: "<<collector.diagnostic()<<'\n';
    need(sealedOk,"1.8 GiB un-deduplicated foreground scene seals cleanly under unchanged 1 GiB cap via shared COW mips");

    const auto sealed=collector.sealed();
    need(sealed && sealed->payloadBytes>=576*MiB && sealed->payloadBytes<580*MiB,
        "sealed payloadBytes charges 576 MiB unique texels plus tiny geometry and reconciles interleaved environment reservation");
    need(sealed->batches[0].geometry.textures()[0].mips[0].bytes.sharedIdentity()==identities[0] &&
        sealed->simpleBatches[0].geometry.textures()[0].mips[0].bytes.sharedIdentity()==identities[4] &&
        sealed->legacyBatch.geometry.textures()[0].mips[0].bytes.sharedIdentity()==identities[6] &&
        sealed->bumpBatch.geometry.textures()[1].mips[0].bytes.sharedIdentity()==identities[9] &&
        sealed->postBumpBatch.geometry.textures()[1].mips[0].bytes.sharedIdentity()==identities[10] &&
        sealed->environment.terrain[0].snapshot.materialBatchCount()==4 &&
        sealed->environment.terrain[0].snapshot.texturesAt(0)[0].mips[0].bytes.sharedIdentity()==identities[0] &&
        sealed->environment.terrain[0].snapshot.texturesAt(3)[0].mips[0].bytes.sharedIdentity()==identities[0] &&
        sealed->environment.grass[0].geometry.textures()[0].mips[0].bytes.sharedIdentity()==identities[10] &&
        sealed->environment.trees[0].geometry.texture().mips[0].bytes.sharedIdentity()==identities[11],
        "move-captured batches and multi-region terrain retain identical underlying COW buffers with zero deep texel copies");

    NativeLocalProbeUpdateScope localScope;localScope.source=f.source.identity;localScope.config=f.config;localScope.backendEpoch=1;
    need(NativeProbePublicationRegistry::validateCaptureMetadata(*sealed,1) &&
        nativeLocalProbeCaptureAdmission(*sealed,localScope,ReflectionProbeSourcePhase::Direct,0)==NativeLocalProbeUpdateCheck::Accepted,
        "publication registry and local update queue admit deduplicated >1.8 GiB un-deduplicated / 576 MiB unique face under 1 GiB cap");
    // Negative control: 512 MiB lower adaptive tier still rejects 576 MiB unique payload!
    auto lowerTierCopy=*sealed;lowerTierCopy.payloadByteLimit=512*MiB;
    need(!NativeProbePublicationRegistry::validateCaptureMetadata(lowerTierCopy,1) &&
        nativeLocalProbeCaptureAdmission(lowerTierCopy,localScope,ReflectionProbeSourcePhase::Direct,0)==NativeLocalProbeUpdateCheck::Limit,
        "576 MiB unique payload still strictly fails a 512 MiB budget ceiling");
}
}
int main()
{
    try
    {
        source_budget_test::policy();source_budget_test::queries();source_budget_test::actors();source_budget_test::sealedAdmission();
        source_budget_test::nonIndexedSimpleSplitBudget();source_budget_test::crossFamilySharedTextureDeduplicationAndMoveCapture();
        std::cout<<"[PASS] Adaptive source budget CPU controls: "<<source_budget_test::checks
            <<"; actual policy/query seams, local/default actors/queues, non-indexed Simple split budget, cross-family COW deduplication; hostMemoryQueries=0 GLContexts=0 GPUExecuted=0 fullSceneComplete=0\n";
        return 0;
    }
    catch(const std::exception& error){std::cerr<<"FAIL: "<<error.what()<<'\n';return 1;}
}
