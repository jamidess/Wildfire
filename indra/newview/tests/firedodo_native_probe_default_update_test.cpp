// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_NATIVE_BOOTSTRAP_FIXTURE
#error Script supplies entrypoint-only renamed native bootstrap fixture.
#endif
#include FIREDODO_NATIVE_BOOTSTRAP_FIXTURE
#ifndef FIREDODO_NATIVE_DEFAULT_SCENE_FIXTURE
#error Script supplies original authored default source scene helpers.
#endif
#include FIREDODO_NATIVE_DEFAULT_SCENE_FIXTURE
#include "../firedodo_native_probe_default_update.h"

namespace default_update_test
{
using namespace firedodo_native;namespace boot=bootstrap_test;namespace authored=probe_source_test;
namespace pf=probe_filter_test;namespace local=local_source_test;
static unsigned checks=0;static void need(bool value,const char* message){++checks;::require(value,message);}
using Capture=std::shared_ptr<const ProbeDefaultCapturedFace>;
using Images=boot::Images;
static NativeDefaultProbeUpdateScope scope(const boot::Rows& rows)
{NativeDefaultProbeUpdateScope result;result.source=rows.global;result.config=rows.scope().config;
    result.config.sourceDomain=ReflectionProbeSourceDomain::DefaultEnvironment;result.backendEpoch=1;result.hdr=true;return result;}
static std::array<float,16> multiplyRows(const std::array<float,16>& a,const std::array<float,16>& b)
{std::array<float,16> result{};for(unsigned row=0;row<4;++row)for(unsigned column=0;column<4;++column)for(unsigned k=0;k<4;++k)result[row*4+column]+=a[row*4+k]*b[k*4+column];return result;}
static std::array<float,16> originalGlInverse(const std::array<float,16>& projection)
{const auto inverse=glm::transpose(glm::inverse(glm::make_mat4(projection.data())));std::array<float,16> result{};std::memcpy(result.data(),glm::value_ptr(inverse),sizeof(result));return result;}
static std::shared_ptr<const ProbePbrCapturedFace> localCapture(const boot::Rows& rows,bool other,unsigned generation,unsigned phase,unsigned face)
{
    const auto input=boot::capture(rows,other,generation,phase,face);auto selection=input->selection;
    auto influences=selection.volume.influences();influences[1].sphere[3]=3.9f;influences[2].sphere[3]=1.5f;
    WaterProbeVolumeSnapshot volume;
    need(volume.capture(selection.frame,131,143000,selection.volume.arrayCubes(),std::move(influences),selection.volume.buckets())==WaterProbeVolumeCheck::Ready,
        "authored finite local spheres retain real peer-covered and global-fallback portions of the original source geometry");
    selection.volume=std::move(volume);selection.revision=131;need(selection.valid(),"new default-update selector retains exact source identity and sparse row mapping");
    ProbePbrViewerCapture collector;need(collector.begin(input->source,3,input->config.sourceDomain)&&collector.camera(input->source,input->camera),"default-update local source recollects actual original camera");
    for(const auto& batch:input->batches)need(collector.capture(batch.geometry,batch.view,batch.drawn,batch.staticDraws,batch.riggedDraws,batch.paletteSkips),"finite selector preserves unchanged original PBR patches");
    for(unsigned family=0;family<2;++family){const auto& batch=input->simpleBatches[family];const auto mode=family?TexturedMeshMode::AlphaMask:TexturedMeshMode::OpaqueSimple;
        need(batch.drawn?collector.captureSimple(mode,batch.geometry,batch.view,batch.drawn,batch.staticDraws,batch.riggedDraws,batch.paletteSkips):collector.emptySimple(mode,batch.paletteSkips),"finite selector preserves original Simple batches");}
    const auto& shiny=input->shinyBatch;
    need(collector.emptyLegacy(0)&&collector.emptyFullbright(false,3)&&collector.emptyFullbright(true,3)&&collector.emptyBump(3)&&collector.emptyPostBump(3)&&
        collector.captureShiny(shiny.geometry,shiny.view,shiny.environmentTransform,shiny.physicalDraws,shiny.staticPhysical,shiny.riggedPhysical,shiny.seenPhases)&&
        collector.captureEnvironment(input->environment)&&collector.lighting(selection,input->lighting,input->pbr)&&collector.finish(input->source,selection),
        "finite selector owns the complete original local source including nonempty canonical shiny and environment");
    return collector.sealed();
}
static void water(ReflectionProbeSourceScene& scene,const SpatialProbeVolumeSnapshot& spatial)
{
    const auto& observation=scene.observation;const Id revision=observation.frame;
    std::array<WaterVertex,4> vertices{};const float corners[4][2]={{-1.5f,.2f},{-1.5f,1.5f},{-.2f,.2f},{-.2f,1.5f}};
    for(unsigned corner=0;corner<4;++corner){vertices[corner].position=authored::world(observation.view,corners[corner][0],corners[corner][1],-2.5f);
        vertices[corner].normal=authored::world(observation.view,0,0,1);vertices[corner].uv={{float(corner&1),float((corner>>1)&1)}};}
    const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    SkyTextureSnapshot normal;normal.resource=141000;normal.role=SkyTextureRole::Environment;normal.format=SkyTextureFormat::LinearRGBA8;
    normal.u=normal.v=SkyTextureWrap::Repeat;normal.filter=SkyTextureFilter::Point;normal.mips={{1,1,{192,96,255,255}}};normal.revision=skyTextureContentRevision(normal);
    WaterParameters parameters;parameters.productionOptics=parameters.productionLighting=parameters.productionProbeSelection=true;parameters.productionProbeLevel=3;
    parameters.comparisonColorPrecision=WaterColorPrecision::Float16;parameters.normalScale={{1,1,1}};parameters.lightDirection={{0,0,1}};parameters.eye=observation.origin;
    parameters.environmentTransform=spatial.environmentTransform();parameters.fresnelOffset=.4f;parameters.blurMultiplier=.25f;parameters.refScale=.3f;parameters.specular={{1,.8f,.6f}};
    WaterDrawSource draw;draw.resource=141001;draw.revision=revision;draw.vertices=vertices.data();draw.vertexCount=vertices.size();draw.indices=indices.data();draw.indexCount=indices.size();
    ReflectionProbeSourceWaterBatch batch;
    need(batch.snapshot.capture({observation.frame,revision,141002,revision},&draw,1,&normal,1,parameters)==WaterCheck::Ready,"same-level default retains original nonempty optical water geometry and normal asset");
    const auto projection=authored::transpose(observation.projection),modelView=authored::transpose(observation.view),clip=multiplyRows(projection,modelView);
    WaterDrawMatrices matrices;matrices.modelView=modelView;matrices.glModelViewProjection=clip;matrices.glClipCaptured=true;matrices.modelViewProjection=clip;
    for(unsigned column=0;column<4;++column)matrices.modelViewProjection[8+column]=.5f*(clip[8+column]+clip[12+column]);
    std::copy_n(modelView.begin(),12,matrices.normalTransform.begin());batch.view.width=observation.extent.width;batch.view.height=observation.extent.height;batch.view.matrices={matrices};
    need(batch.camera.capture(observation.frame,revision,projection,originalGlInverse(observation.projection))&&batch.camera.matchesDraw(modelView,clip),"actual original perspective source water camera matches captured draw");
    WaterReflectionPolicy policy;policy.enabled=policy.radianceAvailable=policy.irradianceAvailable=true;policy.level=3;policy.resolution=64;policy.configuredCapacity=256;policy.activeMaps=3;policy.maxProbeLod=5;
    WaterAtmosphereParameters atmosphere;
    need(batch.lighting.capture(observation.frame,revision,scene.lighting,policy,&parameters.environmentTransform,&atmosphere)==WaterLightingCheck::Ready,"same-level optical water owns original scalar native spatial reflection policy");
    scene.water.push_back(std::move(batch));scene.waterCheckpointExtent={320,180};scene.waterCheckpointColorFormat=0x881a;scene.waterCheckpointDepthFormat=0x81a6;
    scene.waterSampling.captured=scene.waterCopySampling.captured=true;for(auto& sampler:scene.waterCopySampling.samplers)sampler.filter=WaterSceneFilter::Point;
    scene.census.pass(ReflectionProbeSourcePass::Water)={true,true,false,1,1};
}
static ProbeDefaultPostSnapshot post(const ReflectionProbeSourceScene& scene,unsigned variant)
{
    ProbeDefaultPostSnapshot result;result.localLightsObserved=true;
    auto& atmosphere=result.atmosphere;atmosphere.frame=scene.observation.frame;atmosphere.extent=scene.observation.extent;atmosphere.observed=true;atmosphere.enabled=variant!=1;
    atmosphere.lighting=scene.lighting;atmosphere.inverseProjection=originalGlInverse(scene.observation.projection);atmosphere.waterPlane={{0,0,1,2.5f}};atmosphere.depthSampler.filter=WaterSceneFilter::Point;
    atmosphere.atmosphere.blueHorizon={{.07f,.1f,.14f}};atmosphere.atmosphere.hazeHorizon=.08f;atmosphere.atmosphere.distanceMultiplier=1;
    atmosphere.atmosphere.skyHdrScale=1.5f;atmosphere.atmosphere.glow={{.2f,.5f,-.5f}};atmosphere.atmosphere.waterFogColor={{.01f,.1f,.15f,.2f}};atmosphere.atmosphere.waterFogDensity=.15f;atmosphere.atmosphere.waterFogKS=.8f;
    if(atmosphere.enabled){atmosphere.checkpointExtent={352,192};atmosphere.copySampling.captured=true;for(auto& sampler:atmosphere.copySampling.samplers)sampler.filter=WaterSceneFilter::Point;}
    auto& haze=result.waterHaze;haze.observed=true;WaterHazeParameters parameters;parameters.enabled=variant!=2;parameters.aboveWater=1;
    parameters.inverseProjection=originalGlInverse(scene.observation.projection);parameters.waterPlane={{0,0,1,2.5f}};parameters.fogColor={{.03f,.35f,.72f,.6f}};parameters.density=.5f;parameters.ks=.8f;
    parameters.depthSampler.filter=parameters.exclusionSampler.filter=WaterSceneFilter::Point;
    std::array<WaterHazeVertex,4> vertices{};const float corners[4][2]={{-3,-3},{-3,3},{3,-3},{3,3}};
    for(unsigned corner=0;corner<4;++corner)vertices[corner].position=authored::world(scene.observation.view,corners[corner][0],corners[corner][1],-2.5f);
    const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};WaterHazeDrawSource draw;draw.resource=142000;draw.revision=1;draw.vertices=vertices.data();draw.vertexCount=vertices.size();draw.indices=indices.data();draw.indexCount=indices.size();
    draw.state.mvp=multiplyRows(authored::transpose(scene.observation.projection),authored::transpose(scene.observation.view));
    for(unsigned column=0;column<4;++column)draw.state.mvp[8+column]=.5f*(draw.state.mvp[8+column]+draw.state.mvp[12+column]);
    need(haze.snapshot.capture({scene.observation.frame,1,142001,1},scene.observation.extent,parameters,parameters.enabled?&draw:nullptr,parameters.enabled?1u:0u)==GrassCheck::Ready,"source haze preserves actual raw tape and explicit enabled/disabled invocation");
    if(parameters.enabled){haze.checkpointExtent={288,160};haze.exclusionExtent=scene.exclusionExtent;haze.copySampling.captured=true;for(auto& sampler:haze.copySampling.samplers)sampler.filter=WaterSceneFilter::Point;}
    return result;
}
static Capture capture(const boot::Rows& rows,const ReflectionProbeUpdateIdentity& identity,unsigned generation,unsigned phase,unsigned face,unsigned variant=0,bool edited=false)
{
    const auto current=scope(rows);auto observation=pf::producerObservation(current.config,generation,phase,face);observation.origin={{0,0,0}};
    auto result=std::make_shared<ProbeDefaultCapturedFace>();result->ticket=nextProbeSourceVersion();result->config=current.config;
    // Authored sky stays fixed across feedback cycles; only edited D4 changes it.
    result->scene=authored::scene(identity,edited?5u:1u,observation,phase?1.f:.5f,phase?1.f:0.f,1);
    auto& scene=result->scene;scene.generation=generation;scene.features.refmapLevel=3;
    const auto localSource=localCapture(rows,false,generation,phase,face);
    result->source=localSource->source;result->source.identity=rows.global;result->source.defaultEnvironment=true;
    result->selection=localSource->selection;result->selection.source=result->source;result->selection.rows=rows.all();
    need(result->spatial.capture(observation.frame,result->selection.revision,3,result->selection.volume,localSource->pbr.environmentTransform)==SpatialProbeCheck::Ready,"genuine default source captures actual same-level sparse selector without CPU probe images");
    scene.pbrLighting.environmentTransform=result->spatial.environmentTransform();scene.defaultProbeInfluence=result->selection.volume.influences()[0];
    scene.pbrLighting.defaultProbeCenterEye={{scene.defaultProbeInfluence.sphere[0],scene.defaultProbeInfluence.sphere[1],scene.defaultProbeInfluence.sphere[2]}};
    water(scene,result->spatial);
    if(variant==3)
    {
        scene.water.clear();scene.census.pass(ReflectionProbeSourcePass::Water)={true,true,false,0,0};
        scene.waterCheckpointExtent={};scene.waterCheckpointColorFormat=scene.waterCheckpointDepthFormat=0;
        scene.waterSampling={};scene.waterCopySampling={};
    }
    result->post=post(scene,variant);
    need(probeDefaultCapturedFacePayload(*result,result->payloadBytes),"default source charges all original scene/post assets before admission");
    std::string diagnostic;const auto valid=validateProbeDefaultCapturedFace(*result,&diagnostic);if(!valid)std::cerr<<diagnostic<<std::endl;
    need(valid,"genuine same-level default scene, camera, source selection and nonempty original post passes validate");return result;
}
static void cpu()
{
    boot::cpu();boot::Rows rows;const auto current=scope(rows);need(current.valid(),"default update owns genuine cube0 DefaultEnvironment3 scope");
    NativeLocalProbeSchedule schedule;
    need(schedule.retainDefault(rows.global)&&schedule.retain(rows.a)&&schedule.retain(rows.b)&&schedule.size()==3&&schedule.localSize()==2&&schedule.selected(rows.global),"production schedule retains default separately from its bounded local participants");
    need(!schedule.completedCycle(rows.a)&&schedule.completedCycle(rows.global)&&schedule.selected(rows.a)&&schedule.completedCycle(rows.a)&&schedule.selected(rows.b)&&schedule.completedCycle(rows.b)&&schedule.selected(rows.global),"only completed genuine default/local cycles rotate production default-first round robin");
    auto staleDefault=rows.global;++staleDefault.propertyRevision;need(!schedule.retainDefault(staleDefault)&&!schedule.retain(rows.global),"default source version aliases and local-role default admission reject");
    const ReflectionProbeUpdateIdentity identity{900,901,50,1000,25,26};const auto original=capture(rows,identity,1,0,0);
    const auto inside=[](const WaterProbeInfluence& row,const std::array<float,3>& point){float distance=0;for(unsigned axis=0;axis<3;++axis){const auto delta=point[axis]-row.sphere[axis];distance+=delta*delta;}return distance<row.sphere[3]*row.sphere[3];};
    const auto& selected=original->selection.volume.influences();
    need(!inside(selected[1],{{1.8f,1.8f,-3.2f}})&&!inside(selected[2],{{1.8f,1.8f,-3.2f}})&&
        inside(selected[1],{{1.8f,0,-3.2f}})&&!inside(selected[2],{{1.8f,0,-3.2f}})&&inside(selected[2],{{0,0,-4}}),
        "authored source patches exercise global fallback as well as distinct own and peer finite-probe regions");
    need(NativeProbePublicationRegistry::validateDefaultCaptureMetadata(*original,1),"registry device-free validator shares actual genuine default contract");
    need(nativeDefaultProbeCaptureAdmission(*original,current,ReflectionProbeSourcePhase::Direct,0)==NativeLocalProbeUpdateCheck::Accepted&&nativeDefaultProbeCaptureAdmission(*original,current,ReflectionProbeSourcePhase::Bounce,0)==NativeLocalProbeUpdateCheck::WrongFace&&nativeDefaultProbeCaptureAdmission(*original,current,ReflectionProbeSourcePhase::Direct,1)==NativeLocalProbeUpdateCheck::WrongFace,"genuine default admission owns exact next phase/face without GPU allocation");
    for(unsigned field=0;field<19;++field)
    {
        auto bad=*original;if(field==0)bad.source.defaultEnvironment=false;if(field==1)bad.source.identity.cubeIndex=17;
        if(field==2)bad.config.probeLevel=0;if(field==3)bad.config.sourceDomain=ReflectionProbeSourceDomain::BoundedEnvironmentGeometry;
        if(field==4)bad.scene.features.refmapLevel=0;if(field==5)bad.scene.observation.profile=reflectionProbeSourceProfile(rows.scope().config,ReflectionProbeSourcePhase::Direct);
        if(field==6)bad.post.atmosphere.observed=false;if(field==7)bad.post.atmosphere.checkpointExtent={};if(field==8)bad.post.atmosphere.copySampling.captured=false;
        if(field==9)bad.post.waterHaze.observed=false;if(field==10)bad.post.waterHaze.exclusionExtent={1,1};if(field==11)bad.post.localLightsObserved=false;if(field==12)bad.post.localLightDraws=1;
        if(field==13)bad.scene.water.clear();if(field==14)bad.payloadBytes=0;if(field==15)bad.payloadBytes=64u*1024u*1024u+1;
        if(field==16)bad.selection.rows[0].propertyRevision++;if(field==17)bad.scene.generation=0;
        if(field==18)bad.post.atmosphere.waterPlane[3]+=1;
        need(!validateProbeDefaultCapturedFace(bad),"genuine default rejects wrong role/profile/level/post/census/payload rather than relabeling level-zero data");
    }
    for(unsigned variant=1;variant<=3;++variant){const auto disabled=capture(rows,identity,1,0,0,variant);need(validateProbeDefaultCapturedFace(*disabled),"explicit observed-disabled optical-water or post control remains a valid genuine source");}
    std::size_t bytes=0;need(!probeDefaultCapturedFacePayload(*original,bytes,original->payloadBytes-1),"default scene logical payload bound fails before copying full retained assets");
    ProbeLightClipProof proof;proof.frame=original->source.frame;proof.extent=original->source.sourceExtent;
    proof.modelViewProjectionGL={{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    proof.center={{4,0,0}};proof.size=.25f;
    for(unsigned vertex=0;vertex<8;++vertex)for(unsigned axis=0;axis<3;++axis)
        proof.positions[vertex][axis]=(vertex&(1u<<axis))?1.f:-1.f;
    auto clipped=*original;clipped.post.localLightDraws=1;clipped.post.clippedLocalLights.push_back(proof);
    need(probeDefaultCapturedFacePayload(clipped,clipped.payloadBytes) &&
        clipped.payloadBytes==original->payloadBytes+sizeof(ProbeLightClipProof) &&
        validateProbeDefaultCapturedFace(clipped) && NativeProbePublicationRegistry::validateDefaultCaptureMetadata(clipped,1) &&
        nativeDefaultProbeCaptureAdmission(clipped,current,ReflectionProbeSourcePhase::Direct,0)==NativeLocalProbeUpdateCheck::Accepted,
        "real default packet retains physical light census and charges one independently recomputable empty-volume proof");
    proof.center={{0,0,0}};
    need(validateProbeDefaultCapturedFace(clipped),"sealed default packet owns clip values independently of caller mutation");
    for(unsigned field=0;field<9;++field)
    {
        auto bad=clipped;
        if(field==0)bad.post.localLightDraws=0;
        if(field==1)bad.post.localLightDraws=2;
        if(field==2)bad.post.clippedLocalLights[0].frame++;
        if(field==3)bad.post.clippedLocalLights[0].extent.width++;
        if(field==4)bad.post.clippedLocalLights[0].center={{0,0,0}};
        if(field==5)bad.post.clippedLocalLights[0].positions[0]=bad.post.clippedLocalLights[0].positions[1];
        if(field==6)bad.post.clippedLocalLights[0].size=std::numeric_limits<float>::quiet_NaN();
        if(field==7)bad.post.clippedLocalLights[0].kind=static_cast<ProbeLightClipKind>(99);
        if(field==8)bad.payloadBytes=original->payloadBytes;
        need(!validateProbeDefaultCapturedFace(bad),"default admission rejects missing census, stale or forged clip inputs, uncertain coverage and uncharged proof storage");
    }
    need(!probeDefaultCapturedFacePayload(clipped,bytes,clipped.payloadBytes-1),"retained clip proof participates in exact final source-byte bound");
    auto over=clipped;over.post.clippedLocalLights.resize(ProbeDefaultPostSnapshot::maxClippedLocalLights+1,clipped.post.clippedLocalLights[0]);
    over.post.localLightDraws=over.post.clippedLocalLights.size();
    need(!over.post.validFor(over.source.frame,over.source.sourceExtent),"physical empty-light proof census has a finite bound independent of byte budget");
    TerrainPointLight pointLight;pointLight.positionEye={{1.f,-2.f,-8.f}};pointLight.radius=15.f;
    pointLight.colorLinear={{.8f,.7f,.5f}};pointLight.falloff=2.f;
    auto pointLit=*original;pointLit.post.localLightDraws=1;
    pointLit.post.pointLights.inverseProjection=pointLit.scene.pbrLighting.inverseProjection;
    pointLit.post.pointLights.lights.push_back(pointLight);
    need(probeDefaultCapturedFacePayload(pointLit,pointLit.payloadBytes) &&
        pointLit.payloadBytes==original->payloadBytes+sizeof(TerrainPointLight) &&
        validateProbeDefaultCapturedFace(pointLit) && NativeProbePublicationRegistry::validateDefaultCaptureMetadata(pointLit,1) &&
        nativeDefaultProbeCaptureAdmission(pointLit,current,ReflectionProbeSourcePhase::Direct,0)==NativeLocalProbeUpdateCheck::Accepted,
        "real default packet retains intersecting point-box light and charges its native replay payload");
    for(unsigned field=0;field<5;++field)
    {
        auto bad=pointLit;
        if(field==0)bad.post.localLightDraws=0;
        if(field==1)bad.post.localLightDraws=2;
        if(field==2)bad.post.pointLights.inverseProjection[0]+=1.f;
        if(field==3)bad.post.pointLights.lights[0].radius=0.f;
        if(field==4)bad.payloadBytes=original->payloadBytes;
        need(!validateProbeDefaultCapturedFace(bad),"default admission rejects mismatched point-light census, projection, parameters or payload");
    }
    TerrainSpotLight spotLight;spotLight.positionEye={{-2.f,1.f,-9.f}};spotLight.radius=15.f;
    spotLight.colorLinear={{.9f,.6f,.4f}};spotLight.falloff=.5f;
    spotLight.projectorNormalEye={{0.f,0.f,-1.f}};spotLight.ambiance=.25f;
    spotLight.projectorParameters={{1.f,14.f,2.f,-1.f}};spotLight.projectorOriginEye={{-2.f,1.f,-8.f}};
    auto spotProjector=original->scene.pbrLighting.brdf;spotProjector.resource=777;spotProjector.role=SkyTextureRole::Environment;
    for(auto& mip:spotProjector.mips)mip.bytes=MipByteBuffer(std::vector<std::uint8_t>(mip.bytes.begin(),mip.bytes.end()));
    spotProjector.revision=skyTextureContentRevision(spotProjector);
    auto spotLit=pointLit;spotLit.post.localLightDraws=2;
    spotLit.post.spotLights.inverseProjection=spotLit.scene.pbrLighting.inverseProjection;
    spotLit.post.spotLights.lights.push_back(spotLight);
    spotLit.post.spotLights.projectors.push_back(spotProjector);
    spotLit.post.spotLights.bindings.push_back({0u,-1});
    need(probeDefaultCapturedFacePayload(spotLit,spotLit.payloadBytes) &&
        validateProbeDefaultCapturedFace(spotLit) && NativeProbePublicationRegistry::validateDefaultCaptureMetadata(spotLit,1) &&
        nativeDefaultProbeCaptureAdmission(spotLit,current,ReflectionProbeSourcePhase::Direct,0)==NativeLocalProbeUpdateCheck::Accepted,
        "real default packet retains intersecting spot-box light and projector asset and charges its native replay payload");
    for(unsigned field=0;field<6;++field)
    {
        auto bad=spotLit;
        if(field==0)bad.post.localLightDraws=1;
        if(field==1)bad.post.spotLights.inverseProjection[0]+=1.f;
        if(field==2)bad.post.spotLights.lights[0].radius=0.f;
        if(field==3){bad.post.spotLights.lights[0].projectorParameters[3]=0.5f;bad.post.spotLights.bindings[0].shadowChannel=2;}
        if(field==4)bad.post.spotLights.bindings.clear();
        if(field==5)bad.payloadBytes=pointLit.payloadBytes;
        need(!validateProbeDefaultCapturedFace(bad),"default admission rejects mismatched spot-light census, projection, shadow channel, bindings or payload");
    }
    std::cout<<"PASS genuine same-level default update CPU="<<checks<<" GPUExecuted=0"<<std::endl;
}
struct DefaultDelete
{
    void operator()(NativeDefaultProbeUpdateCoordinator* owner) const noexcept
    {if(!owner)return;try{owner->cancel();const auto deadline=GetTickCount64()+30000;
        while(!owner->safeToRelease()&&!owner->producer().poisoned()&&GetTickCount64()<deadline){std::string diagnostic;(void)owner->poll(owner->scope(),&diagnostic);Sleep(1);}
        if(owner->safeToRelease()){delete owner;return;}}
        catch(...){ /* Failed cleanup retains all submitted resources. */ }
        std::cerr<<"retaining unsafe default test owner until process/backend teardown"<<std::endl;}
};
using DefaultOwner=std::unique_ptr<NativeDefaultProbeUpdateCoordinator,DefaultDelete>;
struct Event{Id source=0,producer=0,generation=0,before=0,after=0;unsigned faceCount=0;std::string role,kind;};
struct Trace
{
    std::vector<NativeLocalProbeUpdateCoordinator*> locals;std::vector<NativeDefaultProbeUpdateCoordinator*> defaults;std::vector<Event> events;
    std::size_t maxFlights=0,maxQueued=0,maxBytes=0;unsigned waits=0;
    std::size_t flights() const{std::size_t count=0;for(const auto* owner:locals)count+=static_cast<std::size_t>(owner->producer().submitted()-owner->producer().policy().completedFence());for(const auto* owner:defaults)count+=static_cast<std::size_t>(owner->producer().submitted()-owner->producer().policy().completedFence());return count;}
    std::size_t queued() const{std::size_t count=0;for(const auto* owner:locals)count+=owner->queuedFaces();for(const auto* owner:defaults)count+=owner->queuedFaces();return count;}
    void check(){const auto actual=flights(),packets=queued();std::size_t bytes=0;for(const auto* owner:locals)bytes+=owner->queuedBytes();for(const auto* owner:defaults)bytes+=owner->queuedBytes();
        maxFlights=(std::max)(maxFlights,actual);maxQueued=(std::max)(maxQueued,packets);maxBytes=(std::max)(maxBytes,bytes);need(actual<=1&&packets<=1&&bytes<=64u*1024u*1024u,"global default/local bank has one actual native job and one bounded CPU packet");}
    template<class Coordinator>HRESULT poll(Coordinator& owner,const char* role)
    {const auto before=owner.producer().submitted();const auto count=owner.producer().policy().faceCount();const auto stage=owner.producer().policy().stage();std::string diagnostic;
        const auto hr=owner.poll(owner.scope(),&diagnostic);if(hr!=S_OK&&hr!=E_PENDING&&hr!=S_FALSE)std::cerr<<diagnostic<<std::endl;
        need(hr==S_OK||hr==E_PENDING||hr==S_FALSE,"genuine same-level default/local coordinator progresses without imported complete seeds");const auto after=owner.producer().submitted();
        need(after>=before&&after-before<=1,"one selected coordinator poll submits at most one actual source/filter work");if(owner.waitingForNativeDependencies())++waits;
        if(after!=before){const auto now=owner.producer().policy().faceCount();events.push_back({owner.scope().source.sourceSerial,owner.producer().policy().identity().epoch,owner.generation(),before,after,now,role,
            now==count+1?"source":stage==ReflectionProbeUpdateStage::AwaitIrradiance?"irradiance-filter":"radiance-filter"});}check();return hr;}
};
template<class Coordinator>static void retire(Coordinator& owner,const char* role,Trace& trace)
{const auto deadline=GetTickCount64()+60000;while(!owner.safeToRelease()){need(GetTickCount64()<deadline,"actual default/local owner retires safely");trace.poll(owner,role);Sleep(1);}}
static DefaultOwner makeDefault(pf::GPU& gpu,const boot::Rows& rows,Id epoch,std::shared_ptr<NativeProbePublicationRegistry> registry,Trace& trace)
{need(trace.flights()==0,"new genuine default clear waits for global source retirement");DefaultOwner owner(new NativeDefaultProbeUpdateCoordinator);std::string diagnostic;
    need(SUCCEEDED(owner->create(gpu.device.Get(),gpu.queue.Get(),scope(rows),{900,901,epoch,rows.global.sourceSerial,0,0},std::move(registry),&diagnostic)),"genuine default creates its own authoritative native producer");trace.defaults.push_back(owner.get());trace.check();retire(*owner,"default",trace);return owner;}
static boot::Owner makeLocal(pf::GPU& gpu,const boot::Rows& rows,bool other,Id epoch,std::shared_ptr<NativeProbePublicationRegistry> registry,Trace& trace)
{need(trace.flights()==0,"local clear waits for global default/source retirement");boot::Owner owner(new NativeLocalProbeUpdateCoordinator);std::string diagnostic;
    need(SUCCEEDED(owner->create(gpu.device.Get(),gpu.queue.Get(),rows.scope(other),{900,901,epoch,(other?rows.b:rows.a).sourceSerial,0,0},std::move(registry),&diagnostic)),"local peer creates actual retained native producer");trace.locals.push_back(owner.get());trace.check();retire(*owner,"local",trace);return owner;}
template<class Coordinator,class Factory>static ReflectionProbeNativeGeneration drive(Coordinator& owner,const char* role,unsigned generation,
    NativeLocalProbeSchedule& schedule,const ReflectionProbeNativeSourceBootstrap& bootstrap,Trace& trace,Factory factory)
{
    need(schedule.selected(owner.scope().source),"production default/local round robin selects the exact source cycle");const auto deadline=GetTickCount64()+60000;Id frame=1000;double seconds=0;
    for(;;){need(GetTickCount64()<deadline,"same-level genuine default/local cycle completes automatically");trace.poll(owner,role);const auto publication=owner.published();
        if(publication.valid()&&publication.witness->generation==generation&&owner.safeToRelease()){need(schedule.completedCycle(owner.scope().source),"only a complete native pair advances the actual production schedule");return publication;}
        const auto stage=owner.producer().policy().stage();if(stage==ReflectionProbeUpdateStage::Idle||stage==ReflectionProbeUpdateStage::DirectFaces||stage==ReflectionProbeUpdateStage::BounceFaces)
        {const unsigned phase=stage==ReflectionProbeUpdateStage::BounceFaces?1u:0u,face=owner.producer().policy().faceCount()%6;seconds+=.25;++frame;
            auto observation=pf::producerObservation(owner.scope().config,generation,phase,face);observation.origin={{0,0,0}};ProbeSourceContext context;context.identity=owner.scope().source;
            context.frame=observation.frame;context.phase=observation.phase;context.face=face;context.resolution=64;context.sourceExtent=observation.extent;context.origin=observation.origin;context.nearClip=observation.nearClip;context.resetFade=context.baseAmbiance=1;context.defaultEnvironment=std::strcmp(role,"default")==0;
            if(schedule.captureAllowed(context.identity,frame,seconds,trace.queued(),trace.flights())&&owner.wants(context)){const auto packet=factory(phase,face);std::string diagnostic;
                need(owner.offer(packet,owner.scope(),&diagnostic)==NativeLocalProbeUpdateCheck::Accepted,"production policy admits exactly one genuine source packet");schedule.captured(frame,seconds);
                need(owner.ensureBootstrapForQueued(bootstrap,&diagnostic)==NativeProbeRegistryCheck::Ready,"same-level exact selection retains completed publications and initializes only missing neutral rows");trace.check();}}
        Sleep(1);}
}
static void writeImage(const std::filesystem::path& path,const std::vector<std::uint8_t>& value,unsigned set,unsigned index)
{
    const bool ir=index>=36;const unsigned face=ir?index-36:index/6,mip=ir?0:index%6,side=ir?16:64u>>mip;
    need(set<15&&index<42&&value.size()==std::size_t(side)*side*4,"bounded original native default/local numeric image export");std::ofstream out;out.exceptions(std::ios::badbit|std::ios::failbit);out.open(path,std::ios::binary);
    out<<"{\"schema\":\"firedodo-r11g11b10-probe-image-v1\",\"format\":\"DXGI_FORMAT_R11G11B10_FLOAT\",\"case\":"<<set<<",\"imageKind\":\""<<(ir?"irradiance":"radiance")<<"\",\"face\":"<<face<<",\"mip\":"<<mip<<",\"width\":"<<side<<",\"height\":"<<side<<",\"pixelOrder\":\"row-major-yx\",\"pixels\":[\n";
    for(std::size_t at=0;at<value.size();at+=4){std::uint32_t word=0;std::memcpy(&word,value.data()+at,4);if(at)out<<",\n";out<<'['<<(word&2047u)<<','<<((word>>11)&2047u)<<','<<((word>>22)&1023u)<<']';}out<<"\n]}\n";out.close();
}
static Images readSet(pf::GPU& gpu,const ReflectionProbeNativeCube& rad,const ReflectionProbeNativeCube& ir,const std::filesystem::path& output,unsigned set,bool zero=false)
{CloudCommandContext commands;need(SUCCEEDED(commands.create(gpu.device.Get(),gpu.queue.Get()))&&SUCCEEDED(commands.begin()),"diagnostic original-image readback records after native publication retirement");std::array<local::Read,42> reads;
    for(unsigned index=0;index<42;++index)reads[index].record(gpu.device.Get(),commands.list(),index<36?rad.resource():ir.resource(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,index<36?index:index-36);
    need(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"all genuine default/local original images retire before CPU evidence");Images result;
    for(unsigned index=0;index<42;++index){result[index]=reads[index].read();const bool allZero=std::all_of(result[index].begin(),result[index].end(),[](std::uint8_t value){return value==0;});need(zero?allZero:!allZero,"neutral originals are zero and complete scene images are meaningful");
        writeImage(output/("case"+std::to_string(set)+(index<36?"-radiance":"-irradiance")+std::to_string(index<36?index:index-36)+".json"),result[index],set,index);}return result;}
// Native-only component proof: checkpoint rows must not move covered depth to
// the opposite screen half. No GL images or CPU-authored texture uploads enter it.
static void atmosphereOrientation(pf::GPU& gpu,const boot::Rows& rows)
{
    constexpr unsigned side=256;
    struct Resources
    {
        local::Com<ID3D12Resource> color,depth;local::Com<ID3D12DescriptorHeap> rtv,dsv;
        ProbeDefaultAtmosphereRecording atmosphere;CloudCommandContext commands;
        local::Com<ID3D12RootSignature> depthRoot;local::Com<ID3D12PipelineState> depthPipeline;
        local::Com<ID3DBlob> depthVS,depthPS,depthRootBytes,depthError;
        local::Read colorBefore,depthBefore,colorAfter,depthAfter;
    };
    auto retained=std::make_unique<Resources>();auto& color=retained->color;auto& depth=retained->depth;
    auto& rtv=retained->rtv;auto& dsv=retained->dsv;auto& atmosphere=retained->atmosphere;auto& commands=retained->commands;
    auto& colorBefore=retained->colorBefore;auto& depthBefore=retained->depthBefore;
    auto& colorAfter=retained->colorAfter;auto& depthAfter=retained->depthAfter;
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=desc.Height=side;
    desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
    desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;D3D12_CLEAR_VALUE clear{};clear.Format=desc.Format;
    clear.Color[0]=.25f;clear.Color[1]=.5f;clear.Color[2]=.75f;clear.Color[3]=1;
    need(SUCCEEDED(gpu.device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,&clear,IID_PPV_ARGS(&color))),"asymmetric orientation owns original native HDR target");
    desc.Format=DXGI_FORMAT_R32_TYPELESS;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    clear={};clear.Format=DXGI_FORMAT_D32_FLOAT;clear.DepthStencil.Depth=1;
    need(SUCCEEDED(gpu.device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_DEPTH_WRITE,&clear,IID_PPV_ARGS(&depth))),"asymmetric orientation owns native D32 source depth");
    D3D12_DESCRIPTOR_HEAP_DESC descriptors{};descriptors.NumDescriptors=1;descriptors.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    need(SUCCEEDED(gpu.device->CreateDescriptorHeap(&descriptors,IID_PPV_ARGS(&rtv))),"native orientation RTV owns its descriptor through retirement");
    descriptors.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    need(SUCCEEDED(gpu.device->CreateDescriptorHeap(&descriptors,IID_PPV_ARGS(&dsv))),"native orientation DSV owns its descriptor through retirement");
    gpu.device->CreateRenderTargetView(color.Get(),nullptr,rtv->GetCPUDescriptorHandleForHeapStart());
    D3D12_DEPTH_STENCIL_VIEW_DESC depthView{};depthView.Format=DXGI_FORMAT_D32_FLOAT;depthView.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
    gpu.device->CreateDepthStencilView(depth.Get(),&depthView,dsv->GetCPUDescriptorHandleForHeapStart());
    const char depthShader[]=R"hlsl(
float4 vs(uint id:SV_VertexID):SV_Position {
 const float2 points[3]={float2(-1,1),float2(-1,-3),float2(3,1)};
 return float4(points[id],0,1);
}
float ps():SV_Depth {return .25;}
)hlsl";
    const D3D12_ROOT_SIGNATURE_DESC depthRootDescription{};
    need(SUCCEEDED(D3D12SerializeRootSignature(&depthRootDescription,D3D_ROOT_SIGNATURE_VERSION_1,&retained->depthRootBytes,&retained->depthError))&&
        SUCCEEDED(gpu.device->CreateRootSignature(0,retained->depthRootBytes->GetBufferPointer(),retained->depthRootBytes->GetBufferSize(),IID_PPV_ARGS(&retained->depthRoot))),"native asymmetric depth writer owns an empty root signature");
    need(SUCCEEDED(D3DCompile(depthShader,sizeof(depthShader)-1,"native-atmosphere-orientation-depth",nullptr,nullptr,"vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&retained->depthVS,&retained->depthError))&&
        SUCCEEDED(D3DCompile(depthShader,sizeof(depthShader)-1,"native-atmosphere-orientation-depth",nullptr,nullptr,"ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&retained->depthPS,&retained->depthError)),"native asymmetric depth shader compiles without original-image uploads");
    D3D12_GRAPHICS_PIPELINE_STATE_DESC depthPipeline{};depthPipeline.pRootSignature=retained->depthRoot.Get();
    depthPipeline.VS={retained->depthVS->GetBufferPointer(),retained->depthVS->GetBufferSize()};
    depthPipeline.PS={retained->depthPS->GetBufferPointer(),retained->depthPS->GetBufferSize()};
    depthPipeline.SampleMask=UINT_MAX;depthPipeline.SampleDesc.Count=1;depthPipeline.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    depthPipeline.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;depthPipeline.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;depthPipeline.RasterizerState.DepthClipEnable=TRUE;
    depthPipeline.DepthStencilState.DepthEnable=TRUE;depthPipeline.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
    depthPipeline.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;depthPipeline.DSVFormat=DXGI_FORMAT_D32_FLOAT;
    depthPipeline.DepthStencilState.StencilReadMask=depthPipeline.DepthStencilState.StencilWriteMask=0xff;
    depthPipeline.DepthStencilState.FrontFace={D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_COMPARISON_FUNC_ALWAYS};
    depthPipeline.DepthStencilState.BackFace=depthPipeline.DepthStencilState.FrontFace;
    for(auto& blend:depthPipeline.BlendState.RenderTarget)
    {blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;
        blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;blend.LogicOp=D3D12_LOGIC_OP_NOOP;}
    need(SUCCEEDED(gpu.device->CreateGraphicsPipelineState(&depthPipeline,IID_PPV_ARGS(&retained->depthPipeline))),"native depth-only pipeline writes D32 with zero color targets");
    auto snapshot=capture(rows,{900,901,80,1000,25,26},1,0,0)->post.atmosphere;
    snapshot.lighting.blueDensity={{.08f,.1f,.13f}};snapshot.lighting.hazeDensity=.1f;snapshot.lighting.densityMultiplier=1;
    snapshot.atmosphere.distanceMultiplier=20;
    need(SUCCEEDED(atmosphere.create(gpu.device.Get(),snapshot)),"actual native ATM recorder accepts asymmetric source/checkpoint component");
    need(SUCCEEDED(commands.create(gpu.device.Get(),gpu.queue.Get()))&&SUCCEEDED(commands.begin()),"native orientation records a single owned diagnostic command list");
    const float pixel[4]{.25f,.5f,.75f,1};commands.list()->ClearRenderTargetView(rtv->GetCPUDescriptorHandleForHeapStart(),pixel,0,nullptr);
    const auto depthHandle=dsv->GetCPUDescriptorHandleForHeapStart();commands.list()->ClearDepthStencilView(depthHandle,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
    const D3D12_RECT upper{0,0,LONG(side),LONG(side/2)};const D3D12_VIEWPORT viewport{0,0,float(side),float(side),0,1};
    commands.list()->OMSetRenderTargets(0,nullptr,FALSE,&depthHandle);commands.list()->RSSetViewports(1,&viewport);commands.list()->RSSetScissorRects(1,&upper);
    commands.list()->SetGraphicsRootSignature(retained->depthRoot.Get());commands.list()->SetPipelineState(retained->depthPipeline.Get());
    commands.list()->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);commands.list()->DrawInstanced(3,1,0,0);
    colorBefore.record(gpu.device.Get(),commands.list(),color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET);
    depthBefore.record(gpu.device.Get(),commands.list(),depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE);
    need(SUCCEEDED(atmosphere.record(commands.list(),color.Get(),depth.Get()))&&atmosphere.recorded(),"actual ATM executes through its native D24 checkpoint with independent dimensions");
    colorAfter.record(gpu.device.Get(),commands.list(),color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET);
    depthAfter.record(gpu.device.Get(),commands.list(),depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE);
    const auto submitted=commands.submit();const auto retired=SUCCEEDED(submitted)?commands.wait(30000):submitted;
    if(FAILED(retired)&&commands.submitted())(void)retained.release(); // Preserve uncertain submitted owners through backend teardown.
    need(SUCCEEDED(submitted)&&SUCCEEDED(retired),"native asymmetric ATM proof retires before pixel inspection");
    const auto before=colorBefore.read(),after=colorAfter.read(),zBefore=depthBefore.read(),zAfter=depthAfter.read();
    need(before.size()==std::size_t(side)*side*8&&before.size()==after.size()&&zBefore==zAfter,"ATM orientation preserves every original D32 source depth bit");
    unsigned changedUpper=0,preservedLower=0;
    for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x)
    {
        const auto offset=(std::size_t(y)*side+x)*8;
        if(y<side/2){if(std::memcmp(before.data()+offset,after.data()+offset,6)!=0)++changedUpper;}
        else if(std::memcmp(before.data()+offset,after.data()+offset,8)==0)++preservedLower;
    }
    need(changedUpper==side*side/2&&preservedLower==side*side/2,"actual ATM changes every covered native upper pixel and preserves every depth-one lower RGBA bit");
}
static void gpu(const std::filesystem::path& output)
{
    need(!std::filesystem::exists(output)&&std::filesystem::create_directories(output),"create-only genuine same-level default evidence");pf::GPU gpu;boot::Rows rows;Trace trace;atmosphereOrientation(gpu,rows);
    auto registry=std::make_shared<NativeProbePublicationRegistry>();need(registry->reset(gpu.device.Get(),gpu.queue.Get(),900,901,1)==NativeProbeRegistryCheck::Ready,"genuine default campaign starts with an empty native registry");
    boot::BootstrapOwner birth(new ReflectionProbeSourceBootstrapProducer);const auto bootstrap=boot::makeBootstrap(gpu,*birth,rows,true,registry.get());const auto zero=readSet(gpu,bootstrap.radiance(),bootstrap.irradiance(),output,0,true);
    auto def=makeDefault(gpu,rows,50,registry,trace);auto a=makeLocal(gpu,rows,false,30,registry,trace),b=makeLocal(gpu,rows,true,31,registry,trace);
    NativeLocalProbeSchedule schedule;need(schedule.retainDefault(rows.global)&&schedule.retain(rows.a)&&schedule.retain(rows.b),"actual production schedule includes separate genuine default plus bounded locals");
    const auto defaultCycle=[&](unsigned generation,unsigned variant=0,bool edited=false){return drive(*def,"default",generation,schedule,bootstrap,trace,[&](unsigned phase,unsigned face){return capture(rows,def->producer().policy().identity(),generation,phase,face,variant,edited);});};
    const auto localCycle=[&](bool other,unsigned generation){auto& owner=other?*b:*a;return drive(owner,"local",generation,schedule,bootstrap,trace,[&](unsigned phase,unsigned face){return localCapture(rows,other,generation,phase,face);});};
    const auto d1=defaultCycle(1);const auto d1bits=readSet(gpu,d1.radiance,d1.irradiance,output,1);
    need(d1.witness->config.sourceDomain==ReflectionProbeSourceDomain::DefaultEnvironment&&d1.witness->config.probeLevel==3&&registry->dependencyState(rows.global)==NativeProbeDependencyState::Complete,"real twelve-face same-level default replaces neutral cube0 without changing its source-domain witness");
    const auto a1=localCycle(false,1);const auto a1bits=readSet(gpu,a1.radiance,a1.irradiance,output,2);const auto b1=localCycle(true,1);const auto b1bits=readSet(gpu,b1.radiance,b1.irradiance,output,3);
    need(registry->completeSize()==3&&registry->bootstrapSize()==0&&a1.witness->config.sourceDomain==ReflectionProbeSourceDomain::BoundedEnvironmentGeometry,"both real local cycles consume completed genuine default while preserving distinct domain witnesses");
    const auto d2=defaultCycle(2);const auto d2bits=readSet(gpu,d2.radiance,d2.irradiance,output,4);const auto a2=localCycle(false,2);const auto a2bits=readSet(gpu,a2.radiance,a2.irradiance,output,5);const auto b2=localCycle(true,2);const auto b2bits=readSet(gpu,b2.radiance,b2.irradiance,output,6);
    need(boot::changed(d1bits,d2bits)==36&&boot::changed(a1bits,a2bits)==36&&boot::changed(b1bits,b2bits)==36,"frozen authored default and local inputs evolve through actual completed native feedback");
    {
        pf::Gate held(gpu.device.Get(),gpu.queue.Get());const auto packet=capture(rows,def->producer().policy().identity(),3,0,0);std::string diagnostic;
        need(def->offer(packet,def->scope(),&diagnostic)==NativeLocalProbeUpdateCheck::Accepted,"held default cancellation owns a genuine complete source packet");trace.poll(*def,"default");def->cancel();
        need(!def->safeToRelease()&&def->published().radiance.resource()==d2.radiance.resource()&&!schedule.captureAllowed(rows.global,9000,1000,trace.queued(),trace.flights()),"default cancellation retains actual source/post/water resources and prior D2 while global fence blocks replacement");held.release();
    }
    retire(*def,"default",trace);const auto d4=defaultCycle(4,0,true);const auto d4bits=readSet(gpu,d4.radiance,d4.irradiance,output,7);need(boot::changed(d2bits,d4bits)==36,"edited original sky reaches every completed default radiance image after canceled D3");
    auto controlRegistry=std::make_shared<NativeProbePublicationRegistry>();need(controlRegistry->reset(gpu.device.Get(),gpu.queue.Get(),900,901,1)==NativeProbeRegistryCheck::Ready,"default-contribution control owns independent empty native registry");
    auto control=makeLocal(gpu,rows,false,32,controlRegistry,trace);NativeLocalProbeSchedule controlSchedule;need(controlSchedule.retain(rows.a),"native default-loss control uses same actual local source policy");
    const auto absent=drive(*control,"local",1,controlSchedule,bootstrap,trace,[&](unsigned phase,unsigned face){return localCapture(rows,false,1,phase,face);});const auto absentBits=readSet(gpu,absent.radiance,absent.irradiance,output,8);
    need(controlRegistry->dependencyState(rows.global)==NativeProbeDependencyState::Bootstrap&&boot::changed(a1bits,absentBits)==36,"actual genuine default contribution changes every local filtered image relative to typed neutral default control");
    trace.locals.clear();trace.defaults.clear();control.reset();a.reset();b.reset();def.reset();birth.reset();
    need(d1bits==readSet(gpu,d1.radiance,d1.irradiance,output,9)&&a1bits==readSet(gpu,a1.radiance,a1.irradiance,output,10)&&zero==readSet(gpu,bootstrap.radiance(),bootstrap.irradiance(),output,11,true),"genuine default, local and neutral leases retain every original bit after source owner destruction");
    unsigned postChanges[3]{};
    for(unsigned variant=1;variant<=3;++variant)
    {
        auto postRegistry=std::make_shared<NativeProbePublicationRegistry>();need(postRegistry->reset(gpu.device.Get(),gpu.queue.Get(),900,901,1)==NativeProbeRegistryCheck::Ready,"post-loss source controls begin from same genuinely neutral native dependencies");
        auto owner=makeDefault(gpu,rows,59+variant,postRegistry,trace);NativeLocalProbeSchedule postSchedule;need(postSchedule.retainDefault(rows.global),"post-loss control invokes actual genuine default scheduler role");
        const auto publication=drive(*owner,"default",1,postSchedule,bootstrap,trace,[&](unsigned phase,unsigned face){return capture(rows,owner->producer().policy().identity(),1,phase,face,variant);});
        const auto pixels=readSet(gpu,publication.radiance,publication.irradiance,output,11+variant);postChanges[variant-1]=boot::changed(d1bits,pixels);
        need(postChanges[variant-1]>0,"disabling only one original optical-water/ATM/haze pass changes completed native default image bits");trace.defaults.clear();owner.reset();
    }
    need(trace.waits==0,"all genuine same-level default/local sources progress from explicit native dependencies without synthetic completed seeds");transport_entry_test::requireCleanDebugQueue(gpu);
    std::ofstream report(output/"report.json");report<<"{\"schema\":\"firedodo-native-probe-default-update-v1\",\"status\":\"pass\",\"hardwareGPUExecuted\":true,\"radianceEncoding\":\"firedodo-r11g11b10-probe-image-v1\",\"imageSets\":15,\"radianceSubresourcesPerSet\":36,\"irradianceFacesPerSet\":6,\"defaultState\":\"Complete\",\"defaultProbeLevel\":3,\"defaultSourceDomain\":\"DefaultEnvironment\",\"localSourceDomain\":\"BoundedEnvironmentGeometry\",\"sourceDomainRelabels\":0,\"nativeAnalyticSeedProducers\":0,\"actualProductionSchedule\":true,\"controlledLogicalClock\":true,\"defaultAuthoredSkyFrozenAcrossFirstTwoCycles\":true,\"defaultWaterDrawsPerFace\":1,\"atmosphereEnabled\":true,\"waterHazeEnabled\":true,\"atmosphereOrientationUpperChangedPixels\":32768,\"atmosphereOrientationLowerPreservedPixels\":32768,\"atmosphereOrientationDepthPreservedPixels\":65536,\"sourceExtent\":[256,256],\"waterCheckpointExtent\":[320,180],\"atmosphereCheckpointExtent\":[352,192],\"hazeCheckpointExtent\":[288,160],\"completedCycles\":11,\"canceledCycles\":1,\"nativeClearSubmissions\":8,\"ordinaryMixedDomainConsumerExecuted\":false,\"maxGlobalNativeFlights\":"<<trace.maxFlights<<",\"maxGlobalQueuedFaces\":"<<trace.maxQueued<<",\"maxGlobalQueuedBytes\":"<<trace.maxBytes<<",\"atmosphereLossChangedRadianceSubresources\":"<<postChanges[0]<<",\"waterHazeLossChangedRadianceSubresources\":"<<postChanges[1]<<",\"opticalWaterLossChangedRadianceSubresources\":"<<postChanges[2]<<",\"dependencyWaits\":"<<trace.waits<<",\"fullSceneComplete\":false,\"nativeReplayReady\":false,\"GLParityClaimed\":false,\"GLImageUploadsToNative\":0,\"liveViewerCaptureClaimed\":false,\"submissionEvents\":[";
    for(unsigned index=0;index<trace.events.size();++index){const auto& event=trace.events[index];if(index)report<<',';report<<"{\"source\":"<<event.source<<",\"producerEpoch\":"<<event.producer<<",\"generation\":"<<event.generation<<",\"before\":"<<event.before<<",\"after\":"<<event.after<<",\"faceCount\":"<<event.faceCount<<",\"role\":\""<<event.role<<"\",\"kind\":\""<<event.kind<<"\"}";}report<<"]}\n";report.close();need(bool(report),"genuine same-level default evidence commits after native output, post controls and strict debug checks");
    std::cout<<"PASS genuine same-level default update GPU="<<checks<<std::endl;
}
}
int main(int argc,char** argv)
{
    try{const bool cpuOnly=argc==2&&!std::strcmp(argv[1],"--cpu-only"),hardware=argc==3&&!std::strcmp(argv[1],"--output");
        ::require(cpuOnly||hardware,"usage: --cpu-only | --output <new-directory>");default_update_test::cpu();if(hardware)default_update_test::gpu(std::filesystem::absolute(std::filesystem::u8path(argv[2])));return 0;}
    catch(const std::exception& error){std::cerr<<"FAIL genuine default update: "<<error.what()<<std::endl;return 1;}
}
