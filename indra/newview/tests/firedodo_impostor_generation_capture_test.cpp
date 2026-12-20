// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_impostor_generation_capture.h"
#include "../firedodo_native_impostor_registry.h"
#include "../firedodo_native_impostor_cache_policy.h"
#include "../firedodo_native_directional_shadow_scene.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace impostor_generation_capture_test
{
using namespace firedodo_native;
static unsigned checks=0,completed=0;
static ImpostorGenerationSource acceptedSourceForFailedTake;
static void check(bool condition,const char* message) { ++checks; if(!condition) throw std::runtime_error(message); }
static constexpr Id frame=801,backend=1703;
static constexpr Extent extent{16,16};
static constexpr std::array<float,16> identityMatrix{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};

static SkyTextureSnapshot texture(Id resource=2101)
{
    SkyTextureSnapshot result; result.resource=resource; result.revision=1;
    result.format=SkyTextureFormat::LinearRGBA8; result.filter=SkyTextureFilter::Point;
    result.u=result.v=SkyTextureWrap::Mirror; result.mips.push_back({1,1,{64,128,192,255}}); return result;
}
static ImpostorGenerationPostInputs classicPostInputs()
{
    ImpostorGenerationPostInputs result;
    result.lighting.classicMode=1.f; result.lighting.preExposure=1.f;
    return result;
}
static TerrainPbrLightingSnapshot ownedDefaultProbe()
{
    TerrainPbrLightingSnapshot result; result.frame=frame; result.probesEnabled=true;
    result.brdf=texture(2501);
    for(unsigned role=0;role<2;++role) {
        WaterProbeMip mip; mip.width=mip.height=1; mip.rgba.assign(24,.25f);
        for(unsigned face=0;face<6;++face) mip.rgba[face*4+3]=1.f;
        auto& cube=role==0?result.radiance:result.irradiance;
        check(cube.capture(frame,1,2502+role,1,{std::move(mip)})==WaterProbeCheck::Ready,
            "modern mode stability fixture owns each actual default cube payload and source frame");
    }
    check(result.validFor(frame)&&result.probesEnabled,"modern mode stability fixture has complete enabled owned default probe inputs");
    return result;
}
static constexpr std::array<float,9> spatialEnvironment{{0,-1,0,1,0,0,0,0,1}};
static AlphaProbeSnapshot ownedSpatialProbe(std::uint32_t level=1,Id sourceFrame=frame,
    const std::array<float,9>& environment=spatialEnvironment)
{
    WaterProbeInfluence fallback;
    fallback.sphere={{0,0,0,4096}}; fallback.parameters={{.7f,1,1,-4096}}; fallback.index={{0,-1,0,0}};
    WaterProbeInfluence sphere;
    sphere.sphere={{.2f,0,-1.4f,2}}; sphere.parameters={{1,1,1,-3.4f}};
    sphere.index={{3,0,1,1}}; sphere.neighbors={2};
    WaterProbeInfluence box;
    box.sphere={{0,0,-1.4f,2}}; box.parameters={{.9f,1,1,-3.4f}}; box.index={{5,-1,0,-1}};
    box.box={{1,0,0,0,0,1,0,0,0,0,1,0,0,0,1.4f,1}};
    std::array<std::int32_t,256> buckets{}; buckets.fill(1);
    WaterProbeVolumeSnapshot volume;
    check(volume.capture(sourceFrame,1,2601,8,{fallback,sphere,box},buckets)==WaterProbeVolumeCheck::Ready,
        "spatial eye fixture owns complete sphere/box, neighbor, bucket and sparse cube metadata");
    std::vector<WaterProbeCubeElement> cubes;
    for(std::uint32_t id:{0u,3u,5u}) {
        WaterProbeCubeElement cube; cube.cubeIndex=id; WaterProbeMip mip;
        mip.width=mip.height=1; mip.rgba.assign(24,.1f+.05f*static_cast<float>(id));
        for(unsigned face=0;face<6;++face) mip.rgba[face*4+3]=1.f;
        cube.mips.push_back(std::move(mip)); cubes.push_back(std::move(cube));
    }
    WaterIrradianceArraySnapshot irradiance;
    check(irradiance.capture(sourceFrame,1,2602,8,std::move(cubes))==WaterIrradianceCheck::Ready,
        "spatial eye fixture owns every referenced original irradiance cube including the default");
    AlphaProbeSnapshot result;
    check(result.capture(sourceFrame,1,level,std::move(volume),std::move(irradiance),environment)==AlphaProbeCheck::Ready&&
        result.validFor(sourceFrame),"spatial fixture validates its own exact frame, level and source-camera transform");
    return result;
}
static ImpostorGenerationPostInputs spatialPostInputs(std::uint32_t level=1,
    const std::array<float,9>& environment=spatialEnvironment)
{
    auto result=classicPostInputs(); result.lighting.classicMode=0.f;
    result.hasPbr=true; result.pbr=ownedDefaultProbe(); result.pbr.environmentTransform=environment;
    result.hasSpatialProbes=true; result.spatial=ownedSpatialProbe(level,frame,environment);
    return result;
}
static std::array<std::array<float,4>,45> palette()
{
    std::array<std::array<float,4>,45> result{};
    for(unsigned joint=0;joint<15;++joint) {
        result[joint]={{1,0,0,.002f*static_cast<float>(joint)}};
        result[joint+15]={{0,1,0,.003f*static_cast<float>(joint)}};
        result[joint+30]={{0,0,1,-1.4f-.001f*static_cast<float>(joint)}};
    }
    return result;
}
struct Body
{
    std::array<AvatarVertex,4> vertices{};
    std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    SkyTextureSnapshot image=texture();
    AvatarDrawState state;
    AvatarDrawMatrices matrices;
    explicit Body(bool transparent=false)
    {
        const std::array<std::array<float,3>,4> positions{{{{-1,-1,0}},{{1,-1,0}},{{-1,1,0}},{{1,1,0}}}};
        for(unsigned at=0;at<4;++at) {
            vertices[at].position=positions[at]; vertices[at].normal={{0,0,1}}; vertices[at].weight=.5f;
            vertices[at].uv={{at%2?1.f:0.f,at/2?1.f:0.f}};
        }
        state.scope=AvatarDrawScope::ImpostorGeneration; state.transparentBody=transparent; state.blendEnabled=transparent;
        for(auto& target:state.blends) if(transparent) {
            target.enabled=true; target.sourceRgb=target.sourceAlpha=0x0302;
            target.destinationRgb=target.destinationAlpha=0x0303;
        }
        matrices.body=true; matrices.cloth=false; matrices.palette=palette(); matrices.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
        matrices.modelViewProjection=identityMatrix;
        matrices.modelViewProjection[8]=matrices.modelViewProjection[9]=matrices.modelViewProjection[10]=0;
        matrices.modelViewProjection[11]=transparent?.4f:.8f;
    }
    AvatarDrawSource draw(Id resource=2201) const
    {
        AvatarDrawSource result; result.resource=resource; result.revision=1; result.vertices=vertices.data(); result.vertexCount=vertices.size();
        result.indices=indices.data(); result.indexCount=indices.size(); result.texture=&image; result.state=state; result.body=matrices.body; return result;
    }
};
struct Eye
{
    std::array<GrassVertex,4> vertices{};
    std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    SkyTextureSnapshot image=texture(2102);
    AlphaBlendDrawState state;
    GrassDrawMatrices matrices;
    Eye()
    {
        const Body body;
        for(unsigned at=0;at<4;++at) {
            vertices[at].position=body.vertices[at].position; vertices[at].normal={{0,0,1}};
            vertices[at].uv=body.vertices[at].uv; vertices[at].color={{255,255,255,255}}; vertices[at].weights={{0,0,0,0}};
        }
        state.avatarSkin.enabled=true; state.avatarSkin.palette=palette(); state.colorWriteMask=7;
        state.blendEnabled=false; state.depthWrite=true; state.minimumAlpha=.004f;
        state.alphaBlendSource=0x0302;
        matrices.modelView=identityMatrix; matrices.modelViewProjection=identityMatrix;
        matrices.modelViewProjection[8]=matrices.modelViewProjection[9]=matrices.modelViewProjection[10]=0;
        matrices.modelViewProjection[11]=.4f; matrices.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
    }
    AlphaBlendDrawSource draw(Id resource=2301) const
    {
        AlphaBlendDrawSource result; result.geometry.resource=resource; result.geometry.revision=1;
        result.geometry.vertices=vertices.data(); result.geometry.vertexCount=vertices.size();
        result.geometry.indices=indices.data(); result.geometry.indexCount=indices.size();
        result.geometry.texture=&image; result.geometry.alphaCutoff=state.minimumAlpha; result.state=state; return result;
    }
};
static ImpostorAvatarAlphaPass post(Id epoch=1,Id sourceFrame=frame,Extent sourceExtent=extent)
{
    Eye eye; const auto source=eye.draw(); ImpostorAvatarAlphaPass result;
    check(result.avatar.capture({sourceFrame,epoch,2401,1},&source,1)==GrassCheck::Ready,
        "controlled physical eye packet owns scalar-zero stream and all retained raw45 rows");
    result.view.width=sourceExtent.width; result.view.height=sourceExtent.height; result.view.matrices.push_back(eye.matrices);
    result.lighting.classicMode=1.f; result.lighting.preExposure=1; return result;
}

struct Ticket
{
    ImpostorIdentity identity;
    ImpostorCacheStamp stamp{1,1,1};
    ImpostorRegistryUuid uuid{};
    std::uintptr_t cookie=0;
};
static Ticket ticket(NativeImpostorRegistry& registry,std::uint8_t uuidByte=1,std::uintptr_t cookie=91)
{
    Ticket result; result.uuid[0]=uuidByte; result.cookie=cookie; const auto observed=registry.observe(result.uuid,cookie);
    check(observed.accepted()&&registry.find(result.uuid,cookie).valid(),"collector ticket is issued externally from an exact UUID/lifetime registry observation");
    result.identity={observed.current.avatar,observed.current.resource,observed.current.generation,backend}; return result;
}
static Ticket nextTicket(NativeImpostorRegistry& registry,const Ticket& previous)
{
    auto result=previous; const auto dirtied=registry.dirty(previous.uuid,previous.cookie);
    check(dirtied.status==ImpostorRegistryStatus::Dirtied&&dirtied.current.generation>previous.identity.generation,
        "actual same-avatar regeneration receives an externally issued strictly newer generation token");
    result.identity={dirtied.current.avatar,dirtied.current.resource,dirtied.current.generation,backend}; ++result.stamp.content; return result;
}
static ImpostorGenerationCensus census(bool blended=true)
{
    ImpostorGenerationCensus result; result.complete=true; result.rigidEyeDraws=2; result.opaqueBodyDraws=1;
    result.transparentBodyDraws=blended?3:0; result.postDeferredEyeDraws=result.postDeferredRepeatEyeDraws=2; return result;
}

static Id deferred(ImpostorGenerationCapture& capture,const Ticket& selected,bool blended=true,bool masked=false,Id firstSerial=1)
{
    Id physicalSerial=firstSerial;
    check(capture.beginPass(ImpostorGenerationCapturePass::DeferredRigid),"source first deferred phase opens rigid eye draws");
    for(unsigned eye=0;eye<2;++eye) {
        Body rigid; rigid.matrices.body=false; for(auto& vertex:rigid.vertices) vertex.weight=0;
        const auto draw=rigid.draw(2201+eye);
        check(capture.deferredDraw(selected.cookie,physicalSerial++,draw,rigid.matrices),"actual rigid phase packet appends in source physical order");
        rigid.vertices[0].position[0]=99; rigid.image.mips[0].bytes[0]=0; rigid.matrices.modelViewProjection[0]=99;
    }
    check(capture.endPass(2),"rigid phase reports exact executed draw census");
    check(capture.beginPass(ImpostorGenerationCapturePass::DeferredBody),"source body phase follows rigid phase");
    Body opaque; const auto opaqueDraw=opaque.draw(2203);
    check(capture.deferredDraw(selected.cookie,physicalSerial++,opaqueDraw,opaque.matrices),"opaque weighted body owns its source state and matrices");
    opaque.vertices[0].normal={{0,0,0}}; opaque.matrices.palette[0][0]=99; opaque.image.mips.clear();
    if(blended) for(unsigned route=0;route<3;++route) {
        Body transparent(true);
        if(masked) { transparent.state.blendEnabled=false; for(auto& blend:transparent.state.blends) blend.enabled=false; }
        const auto draw=transparent.draw(2204+route);
        check(capture.deferredDraw(selected.cookie,physicalSerial++,draw,transparent.matrices),"skirt/lash/hair packets retain chronological deferred per-target blend state");
        transparent.state.blends[2].sourceAlpha=0; transparent.vertices[0].weight=99;
    }
    check(capture.endPass(blended?4:1),"body phase includes every actual opaque and blended draw in census");
    check(capture.beginPass(ImpostorGenerationCapturePass::DeferredNoop)&&capture.endPass(0),"source deferred third phase is an explicitly witnessed zero-draw stage");
    return physicalSerial;
}
static Id postPhase(ImpostorGenerationCapture& capture,const Ticket& selected,
    ImpostorGenerationCapturePass phase,Id physicalSerial,const ImpostorGenerationPostInputs* shadowInputs=nullptr)
{
    auto inputs=classicPostInputs();
    if(shadowInputs) inputs=*shadowInputs;
    check(capture.beginPass(phase,&inputs),"each physical post invocation owns a separately observed environment packet");
    for(unsigned eye=0;eye<2;++eye) {
        Eye value;
        if(!eye&&phase==ImpostorGenerationCapturePass::Post0) {
            value.state.hasLocalLights=true; value.state.localLights.position[1]={{.2f,.1f,-.7f,1}};
            value.state.localLights.attenuation[1]={{1,.9f,1,0}}; value.state.localLights.direction[1]={{0,0,-1,0}};
            value.state.localLights.diffuse[1]={{.3f,.5f,.2f,1}};
        }
        const auto draw=value.draw(2301+eye);
        check(capture.postDraw(selected.cookie,physicalSerial++,draw,value.matrices),"actual enabled scalar-zero eye packet retains source raw45 bank in exact physical order");
        value.vertices[0].weights[0]=99; value.state.avatarSkin.palette[0][0]=99; value.state.localLights.diffuse[1][0]=99; value.image.mips.clear();
    }
    check(capture.endPass(2),"both physical eyes are censused independently for this post invocation"); return physicalSerial;
}
static void allPasses(ImpostorGenerationCapture& capture,const Ticket& selected,bool blended=true)
{
    const auto serial=deferred(capture,selected,blended);
    const auto afterFirst=postPhase(capture,selected,ImpostorGenerationCapturePass::Post0,serial);
    (void)postPhase(capture,selected,ImpostorGenerationCapturePass::Post1,afterFirst);
}
static ImpostorGenerationSource take(ImpostorGenerationCapture& capture,const Ticket& selected)
{
    const auto epoch=capture.sourceEpoch(); ImpostorGenerationSource result; ImpostorCacheStamp stamp;
    check(capture.take(result,stamp)&&result.valid()&&stamp==selected.stamp&&sameImpostorIdentity(result.identity,selected.identity),
        "complete collector produces a native-cache-admissible owned source and exact external ticket stamp");
    check(result.avatar.identity().frame==frame&&result.avatar.identity().epoch==epoch&&epoch&&
        result.avatarPost[0].avatar.identity().epoch==epoch&&result.avatarPost[1].avatar.identity().epoch==epoch,
        "deferred and both post snapshots share exactly this generation source frame/epoch");
    check(!capture.active()&&!capture.ready(),"taken source is one immutable completion and cannot be submitted twice"); ++completed; return result;
}
static void success()
{
    NativeImpostorRegistry registry; const auto selected=ticket(registry); ImpostorGenerationCapture capture;
    check(capture.arm(frame,backend)&&capture.armed()&&!capture.active()&&!capture.ready(),
        "dedicated early arm succeeds before any main-view arm, device, GL context or one-shot submission");
    check(capture.begin(selected.identity,selected.cookie,selected.stamp,extent,ImpostorGenerationCaptureFlags{}),
        "exact UUID/lifetime registry ticket opens ordinary generation independently of later main-view capture");
    const auto firstEpoch=capture.sourceEpoch(); allPasses(capture,selected);
    check(capture.finish(selected.identity,selected.cookie,census())&&capture.ready(),"all five source phases and complete external census finalize exactly once");
    auto result=take(capture,selected); acceptedSourceForFailedTake=result;
    check(result.census.rigidEyeDraws==2&&result.census.opaqueBodyDraws==1&&result.census.transparentBodyDraws==3&&
        result.census.postDeferredEyeDraws==2&&result.census.postDeferredRepeatEyeDraws==2&&result.hasAvatarPost,
        "collector counts the complete executed supported source rather than silently publishing one subset");
    check(result.avatar.vertices()[0].position[0]==-1&&result.avatar.textures()[0].mips[0].bytes[0]==64&&
        result.view.matrices[0].modelViewProjection[0]==1&&result.view.matrices[2].palette==palette()&&
        result.avatarPost[0].avatar.geometry().vertices()[0].weights[0]==0&&
        result.avatarPost[0].avatar.states()[0].avatarSkin.palette==palette()&&
        result.avatarPost[0].avatar.states()[0].hasLocalLights&&result.avatarPost[0].avatar.states()[0].localLights.diffuse[1][0]==.3f,
        "owned capture survives immediate caller vertex/image/state/palette mutation without fabricated fresh eye palette");
    check(!result.avatar.states()[2].transparentBody&&result.avatar.states()[3].transparentBody&&
        result.avatar.states()[4].transparentBody&&result.avatar.states()[5].transparentBody&&
        result.avatar.states()[3].blends[2].sourceAlpha==0x0302,
        "deferred source preserves opaque then chronological blended draw state and shader-output-alpha factors");
    std::uint64_t bytes=0; ImpostorCacheLineage cachePolicy;
    check(impostorCacheSourceBytes(result,bytes)&&bytes>0&&cachePolicy.initialize(selected.identity.avatar,selected.identity.resource,backend,selected.stamp)&&
        cachePolicy.acceptSubmitted(result.identity,selected.stamp)&&cachePolicy.publishable(result.identity,selected.stamp,cachePolicy.dirtySerial()),
        "collector output satisfies original cache source ownership and monotonic submission policy without creating native GPU work");
    const auto next=nextTicket(registry,selected);
    check(capture.armed()&&capture.begin(next.identity,next.cookie,next.stamp,extent,ImpostorGenerationCaptureFlags{})&&capture.sourceEpoch()>firstEpoch,
        "same early arm permits another actual generation with a new internal epoch and external generation token");
    allPasses(capture,next,false); check(capture.finish(next.identity,next.cookie,census(false)),"second generation keeps its separately captured physical phases/census");
    const auto nextSource=take(capture,next); check(nextSource.identity.generation>result.identity.generation&&nextSource.avatar.identity().epoch>result.avatar.identity().epoch,
        "multiple generations in one viewer frame retain distinct source epoch and monotonic cache content generation");
    check(capture.stats().attempts==2&&capture.stats().physicalDraws==7&&capture.stats().deferredDraws==3&&
        capture.stats().postDraws==std::array<std::size_t,2>{{2,2}}&&capture.stats().frameTextureBytes>0&&capture.stats().frameSourceBytes>0,
        "accepted physical census and cumulative frame reservations remain observable after owned source is taken");
    auto repeated=result; check(!capture.take(repeated)&&!repeated.valid(),"second take clears previously valid caller output and exposes no repeated source packet");
    check(post().valid(frame,1,extent),"standalone controlled eye pass obeys original raw45/scalar-zero/native source-format prerequisite");
    capture.disarm(); check(!capture.armed()&&!capture.active()&&!capture.ready(),"ending dedicated early window has no main-view policy/state input");
}

static void maskedTransparentSuccess()
{
    NativeImpostorRegistry registry; const auto selected=ticket(registry); ImpostorGenerationCapture capture;
    check(capture.arm(frame,backend)&&capture.begin(selected.identity,selected.cookie,selected.stamp,extent),
        "corrected generation opens the exact fresh external source ticket");
    const auto serial=deferred(capture,selected,true,true);
    const auto afterFirst=postPhase(capture,selected,ImpostorGenerationCapturePass::Post0,serial);
    (void)postPhase(capture,selected,ImpostorGenerationCapturePass::Post1,afterFirst);
    check(capture.finish(selected.identity,selected.cookie,census()),
        "all masked skirt/lash/hair draws still count toward complete source census");
    const auto result=take(capture,selected);
    for(std::size_t at=3;at<6;++at) check(result.avatar.states()[at].transparentBody&&
        !result.avatar.states()[at].blendEnabled&&result.avatar.states()[at].depthWrite&&
        result.avatar.states()[at].minimumAlpha==.2f,
        "owned masked transparent state retains source cutoff/depth and does not become an opaque census draw");
    auto mislabeled=result; ++mislabeled.census.opaqueBodyDraws; --mislabeled.census.transparentBodyDraws;
    check(!mislabeled.valid()&&result.valid(),"disabled blend cannot hide missing transparent mesh census in complete source proof");
}

static std::shared_ptr<DirectionalShadowSnapshot> shadowBank()
{
    DirectionalShadowParameters parameters; parameters.identity={frame,1,7001,1};
    parameters.clip={{4,8,16,32}}; parameters.inverseProjection=identityMatrix;
    for(unsigned map=0;map<4;++map) { parameters.cascadeExtent[map]=extent; parameters.eyeToShadow[map]=identityMatrix; }
    std::array<DirectionalShadowCascadeSource,4> cascades{};
    for(auto& cascade:cascades) cascade.complete=true;
    auto result=std::make_shared<DirectionalShadowSnapshot>();
    check(result->capture(parameters,cascades)==GrassCheck::Ready,"CPU shadow source is a complete owned same-frame four-cascade tape");
    return result;
}
static void shadowInputOwnership()
{
    NativeImpostorRegistry registry; const auto selected=ticket(registry); ImpostorGenerationCapture capture;
    check(capture.arm(frame,backend)&&capture.begin(selected.identity,selected.cookie,selected.stamp,extent),
        "shadow source begins against the exact native avatar ticket");
    const auto serial=deferred(capture,selected,true,true);
    auto callerBank=shadowBank(); auto inputs=classicPostInputs();
    inputs.directionalShadowPermutation=true; inputs.shadowCasters=callerBank;
    inputs.shadowParameters=callerBank->parameters(); inputs.shadowScreenResolution={{37,29}};
    check(inputs.valid(frame),"same-frame CPU shadow source and actual non-atlas screen resolution admit without a GPU renderer");
    const auto afterFirst=postPhase(capture,selected,ImpostorGenerationCapturePass::Post0,serial,&inputs);
    inputs.shadowParameters.bias=.03f;
    (void)postPhase(capture,selected,ImpostorGenerationCapturePass::Post1,afterFirst,&inputs);
    callerBank->clear();
    check(capture.finish(selected.identity,selected.cookie,census()),
        "captured source finishes after caller shadow bank mutation without retaining a mutable alias");
    const auto output=take(capture,selected);
    check(output.avatarPost[0].shadowCasters->ready()&&
        output.avatarPost[0].shadowCasters.get()==output.avatarPost[1].shadowCasters.get()&&
        output.avatarPost[0].shadowCasters.get()!=callerBank.get()&&
        output.avatarPost[0].shadowParameters.bias==0&&output.avatarPost[1].shadowParameters.bias==.03f&&
        output.avatarPost[1].shadowScreenResolution==std::array<float,2>{{37,29}},
        "both physical post invocations share a deep-owned bank and retain their separately observed receiver constants");
    auto mismatched=output;
    mismatched.avatarPost[1].shadowCasters=std::make_shared<const DirectionalShadowSnapshot>(*output.avatarPost[0].shadowCasters);
    check(!mismatched.valid()&&output.valid(),"equal metadata cannot substitute a second source bank between post invocations");
    std::uint64_t bytes=0,shadowBytes=0;
    check(impostorCacheSourceBytes(output,bytes)&&bytes>0&&
        impostorCacheShadowSourceBytes(output,shadowBytes)&&shadowBytes==2*output.avatarPost[0].shadowBankLease.logicalBytes(),
        "avatar reservation and sealed shadow reservation remain separately bounded and counted once across two passes");
    for(unsigned mode=0;mode<6;++mode) {
        auto invalid=classicPostInputs();
        invalid.directionalShadowPermutation=true; invalid.shadowCasters=shadowBank();
        invalid.shadowParameters=invalid.shadowCasters->parameters(); invalid.shadowScreenResolution={{37,29}};
        if(mode==0) invalid.shadowCasters.reset();
        else if(mode==1) ++invalid.shadowParameters.identity.frame;
        else if(mode==2) ++invalid.shadowParameters.identity.resource;
        else if(mode==3) invalid.shadowParameters.cascadeExtent[1].width=8;
        else if(mode==4) invalid.shadowScreenResolution[0]=.5f;
        else invalid.shadows=std::make_shared<DirectionalShadowRenderer>();
        check(!invalid.valid(frame),"missing/foreign/frame/extent/screen/external shadow inputs refuse the CPU source boundary");
    }
}

static ImpostorGenerationPostInputs contactInputs()
{
    auto result=classicPostInputs(); result.directionalShadowPermutation=true;
    result.shadowCasters=shadowBank(); result.shadowParameters=result.shadowCasters->parameters();
    result.shadowScreenResolution={{37,29}}; auto& contact=result.contact; contact.enabled=true;
    contact.projection={{2,0,0,0,0,2,0,0,0,0,-1.02020202f,-.202020202f,0,0,-1,0}};
    contact.inverseProjection={{.5f,0,0,0,0,.5f,0,0,0,0,0,-1,0,0,-4.95f,5.05f}};
    contact.viewport={{0,0,float(extent.width),float(extent.height)}}; return result;
}
static void contactInputOwnership()
{
    NativeImpostorRegistry registry; const auto selected=ticket(registry);
    ImpostorGenerationCapture capture;
    check(capture.arm(frame,backend)&&capture.begin(selected.identity,selected.cookie,selected.stamp,extent),
        "contact source starts through full ordinary collector with actual shadow-source prerequisite");
    const auto serial=deferred(capture,selected,true,true);
    auto inputs=contactInputs(); check(inputs.valid(frame),"contact source owns typed raw GL projection/inverse with no image lease");
    const auto first=inputs.contact;
    const auto afterFirst=postPhase(capture,selected,ImpostorGenerationCapturePass::Post0,serial,&inputs);
    inputs.contact.projection[0]=3;inputs.contact.inverseProjection[0]=1.f/3;
    const auto second=inputs.contact;
    (void)postPhase(capture,selected,ImpostorGenerationCapturePass::Post1,afterFirst,&inputs);
    inputs.contact={};
    check(capture.finish(selected.identity,selected.cookie,census()),"whole contact source finishes after caller input mutation");
    const auto output=take(capture,selected);
    check(output.avatarPost[0].contact.enabled&&output.avatarPost[1].contact.enabled&&
        output.avatarPost[0].contact.projection==first.projection&&output.avatarPost[1].contact.projection==second.projection,
        "both post invocations own their independently observed contact camera packets");
    for(unsigned mode=0;mode<5;++mode) {
        auto bad=output;
        if(mode==0) bad.avatarPost[1].contact={};
        if(mode==1) bad.avatarPost[0].contact.viewport[2]++;
        if(mode==2) bad.avatarPost[0].contact.inverseProjection[0]*=2;
        if(mode==3) { for(auto& post:bad.avatarPost) post.directionalShadowPermutation=false; }
        if(mode==4) bad.avatarPost[0].shadowParameters.enabled=false;
        check(!bad.valid()&&output.valid(),"mixed contact modes, wrong viewport, inverse or absent shadow permutation cannot publish source");
    }
    for(unsigned mode=0;mode<5;++mode) {
        ImpostorGenerationCapture rejected;
        check(rejected.arm(frame,backend)&&rejected.begin(selected.identity,selected.cookie,selected.stamp,extent),
            "negative contact collector fixture opens");
        const auto next=deferred(rejected,selected,true,true); auto packet=contactInputs();
        if(mode==0) packet.contact.viewport[2]++;
        if(mode==1) packet.contact.inverseProjection[0]*=2;
        if(mode==2) packet.contact.enabled=false;
        if(mode==4) packet.shadowParameters.enabled=false;
        if(mode<3 || mode==4) check(!rejected.beginPass(ImpostorGenerationCapturePass::Post0,&packet),
            "contact viewport/inverse/disabled residue refuses before post geometry ownership");
        else {
            const auto after=postPhase(rejected,selected,ImpostorGenerationCapturePass::Post0,next,&packet);
            (void)after;packet.contact={};
            check(!rejected.beginPass(ImpostorGenerationCapturePass::Post1,&packet),
                "contact permutation cannot silently turn off between physical source invocations");
        }
        check(!rejected.finish(selected.identity,selected.cookie,census()),"partial contact generation never finalizes");
    }
}

static void noOutput(ImpostorGenerationCapture& capture,const char* label)
{
    auto source=acceptedSourceForFailedTake; ImpostorCacheStamp stamp{9,9,9};
    check(!capture.take(source,stamp)&&!source.valid()&&!stamp.valid()&&!capture.ready(),label);
}
static void open(ImpostorGenerationCapture& capture,const Ticket& selected,
    const ImpostorGenerationCaptureLimits& limits=ImpostorGenerationCaptureLimits{})
{
    check(capture.arm(frame,backend,limits)&&capture.begin(selected.identity,selected.cookie,selected.stamp,extent),
        "independent early armed ordinary generation fixture opens valid external ticket");
}
static void armingAndTickets()
{
    NativeImpostorRegistry registry; const auto selected=ticket(registry); ImpostorGenerationCapture unarmed;
    check(!unarmed.begin(selected.identity,selected.cookie,selected.stamp,extent)&&!unarmed.active(),"unarmed collector cannot intercept unrelated main-view avatar draws");
    for(unsigned mode=0;mode<4;++mode) {
        ImpostorGenerationCapture rejected;
        const Id armFrame=mode==0?0:(mode==1?(std::numeric_limits<Id>::max)():frame);
        const Id armBackend=mode==2?0:(mode==3?(std::numeric_limits<Id>::max)():backend);
        check(!rejected.arm(armFrame,armBackend)&&!rejected.armed(),"zero/exhausted early frame/backend tokens reject before beginning physical capture");
    }
    for(unsigned mode=0;mode<11;++mode) {
        ImpostorGenerationCaptureLimits invalid;
        if(mode==0) invalid.maxAttempts=0; else if(mode==1) invalid.maxAttempts=9;
        else if(mode==2) invalid.maxLineages=0; else if(mode==3) invalid.maxLineages=257;
        else if(mode==4) invalid.maxDeferredDraws=AvatarSnapshot::maxDraws+1;
        else if(mode==5) invalid.maxPostDraws=ImpostorAvatarAlphaPass::maxDraws+1;
        else if(mode==6) invalid.maxVertices=AvatarSnapshot::maxVertices+1;
        else if(mode==7) invalid.maxIndices=AvatarSnapshot::maxIndices+1;
        else if(mode==8) invalid.maxTextureBytes=0; else if(mode==9) invalid.maxOwnedSourceBytes=0;
        else invalid.maxDeferredDraws=0;
        ImpostorGenerationCapture rejected; check(!invalid.valid()&&!rejected.arm(frame,backend,invalid)&&!rejected.armed(),"invalid attempt/lineage/draw/geometry/texture/source bounds leave dedicated early arm unavailable");
    }
    ImpostorGenerationCapture capture; open(capture,selected); const auto epoch=capture.sourceEpoch();
    check(capture.frame()==frame&&capture.backend()==backend&&capture.lifetimeCookie()==selected.cookie&&sameImpostorIdentity(capture.identity(),selected.identity),
        "active collector retains exact generation ticket and early window identity independently of main arm");
    check(!capture.expire(frame)&&capture.active(),"same viewer frame does not expire an ongoing generation");
    check(capture.expire(frame+1)&&!capture.armed()&&!capture.active(),"viewer frame advance expires incomplete generation and revokes early window"); noOutput(capture,"expired generation exposes no partial native source");
    check(!capture.arm(frame,backend)&&capture.arm(frame+1,backend),"older/same frame cannot replenish early attempt budget while a genuinely newer frame can");
    check(!capture.begin(selected.identity,selected.cookie,selected.stamp,extent)&&capture.sourceEpoch()>epoch,
        "spent cancelled generation remains unavailable after frame expiry even though source epoch advances");
    const auto next=nextTicket(registry,selected);
    check(capture.begin(next.identity,next.cookie,next.stamp,extent),"new external generation ticket can capture in a later early window");
    capture.cancel("source-cancelled"); check(capture.armed()&&!capture.active()&&!capture.ready()&&capture.diagnostic()=="source-cancelled",
        "capture cancellation revokes source data without consuming a later main-view capture arm"); noOutput(capture,"cancelled generation exposes no partial or previous source");
    check(!capture.arm(frame+2,backend-1)&&capture.arm(frame+2,backend+1),"backend generation cannot rewind but newer backend may establish another early frame");
    auto backendNext=nextTicket(registry,next); backendNext.identity.backend=backend+1;
    check(capture.begin(backendNext.identity,backendNext.cookie,backendNext.stamp,extent),"backend replacement preserves registry monotonic source generation and issues new native backend identity"); capture.cancel();

    for(unsigned mode=0;mode<8;++mode) {
        ImpostorGenerationCapture malformed; check(malformed.arm(frame,backend),"malformed ticket fixture arms separately");
        auto identity=selected.identity; auto stamp=selected.stamp; auto cookie=selected.cookie; auto sourceExtent=extent;
        if(mode==0) identity.avatar=0; else if(mode==1) identity.resource=0; else if(mode==2) identity.generation=0;
        else if(mode==3) ++identity.backend; else if(mode==4) stamp.content=0; else if(mode==5) cookie=0;
        else if(mode==6) sourceExtent.width=0; else sourceExtent.height=513;
        check(!malformed.begin(identity,cookie,stamp,sourceExtent)&&malformed.stats().attempts==1&&malformed.stats().failed&&!malformed.active(),
            "malformed registry ticket/stamp/lifetime/extent consumes a bounded attempt and fails closed"); noOutput(malformed,"invalid begin never returns a native generation source");
    }
    for(unsigned mode=0;mode<8;++mode) {
        ImpostorGenerationCaptureFlags flags;
        if(mode==0) flags.previewAvatar=true; else if(mode==1) flags.forProfile=true; else if(mode==2) flags.specificAttachment=true;
        else if(mode==3) flags.muted=true; else if(mode==4) flags.tooComplex=true; else if(mode==5) flags.rlvSilhouette=true;
        else if(mode==6) flags.attachmentDraws=1; else flags.unsupportedDraws=1;
        ImpostorGenerationCapture rejected; check(rejected.arm(frame,backend)&&!rejected.begin(selected.identity,selected.cookie,selected.stamp,extent,flags)&&
            rejected.stats().attempts==1&&rejected.stats().failed&&!rejected.active(),"preview/profile/attachment/muted/complex/RLV/unsupported variant refuses complete system avatar publication");
        noOutput(rejected,"unsupported generation never exposes a supported subset");
        check(!rejected.begin(selected.identity,selected.cookie,selected.stamp,extent),"rejected actual generation ticket is spent and cannot replay after its flags change");
    }
    ImpostorGenerationCapture budgeted; ImpostorGenerationCaptureLimits limited; limited.maxAttempts=2;
    check(budgeted.arm(frame,backend,limited),"bounded early attempt fixture arms");
    auto firstAttempt=selected; for(unsigned attempt=0;attempt<2;++attempt) {
        if(attempt) firstAttempt=nextTicket(registry,firstAttempt);
        ImpostorGenerationCaptureFlags flags; flags.muted=true;
        check(!budgeted.begin(firstAttempt.identity,firstAttempt.cookie,firstAttempt.stamp,extent,flags)&&budgeted.stats().attempts==attempt+1,
            "failed ordinary generation consumes only the dedicated bounded early attempt budget");
    }
    const auto exhausted=nextTicket(registry,firstAttempt);
    check(!budgeted.begin(exhausted.identity,exhausted.cookie,exhausted.stamp,extent)&&budgeted.stats().attempts==2&&budgeted.diagnostic()=="frame-attempt-limit",
        "attempt exhaustion cannot be replenished by repeated generation calls in the same frame"); noOutput(budgeted,"attempt exhaustion exposes no stale source");
    ImpostorGenerationCapture epochLimit((std::numeric_limits<Id>::max)()-1); check(epochLimit.arm(frame,backend)&&
        epochLimit.begin(selected.identity,selected.cookie,selected.stamp,extent)&&epochLimit.sourceEpoch()==(std::numeric_limits<Id>::max)()-1,
        "last representable source epoch admits once without wrapping"); epochLimit.cancel();
    check(!epochLimit.begin(exhausted.identity,exhausted.cookie,exhausted.stamp,extent)&&epochLimit.stats().failed&&epochLimit.sourceEpoch()==0,
        "source epoch exhaustion fails closed instead of wrapping or using frame/backend as epoch");
}

static void passOrderAndCensus()
{
    NativeImpostorRegistry registry; const auto selected=ticket(registry); const auto other=ticket(registry,2,selected.cookie);
    for(unsigned mode=0;mode<10;++mode) {
        ImpostorGenerationCapture capture; open(capture,selected); allPasses(capture,selected);
        auto observed=census();
        if(mode==0) observed.complete=false; else if(mode==1) observed.silhouette=true;
        else if(mode==2) observed.unsupportedDraws=1; else if(mode==3) observed.transparentDraws=1;
        else if(mode==4) observed.attachmentDraws=1; else if(mode==5) ++observed.opaqueBodyDraws;
        else if(mode==6) --observed.rigidEyeDraws; else if(mode==7) --observed.transparentBodyDraws;
        else if(mode==8) observed.postDeferredEyeDraws=0; else observed.postDeferredRepeatEyeDraws=0;
        check(!capture.finish(selected.identity,selected.cookie,observed)&&capture.stats().failed&&!capture.active(),
            "whole source census mismatch/unsupported family/silhouette prevents publishing an otherwise valid supported packet");
        noOutput(capture,"incomplete whole-avatar census never exposes partial collector output");
    }
    for(unsigned mode=0;mode<7;++mode) {
        ImpostorGenerationCapture capture; open(capture,selected); auto inputs=classicPostInputs();
        if(mode==0) check(!capture.beginPass(ImpostorGenerationCapturePass::DeferredBody),"body cannot precede source rigid phase");
        else if(mode==1) check(capture.beginPass(ImpostorGenerationCapturePass::DeferredRigid)&&!capture.beginPass(ImpostorGenerationCapturePass::DeferredRigid),"nested or duplicate deferred phase fails closed");
        else if(mode==2) check(!capture.beginPass(ImpostorGenerationCapturePass::DeferredRigid,&inputs),"post environment packet cannot be attached to deferred phase");
        else if(mode==3) {
            (void)deferred(capture,selected); check(!capture.beginPass(ImpostorGenerationCapturePass::Post1,&inputs),"second physical post invocation cannot replace missing first post invocation");
        } else if(mode==4) {
            (void)deferred(capture,selected); check(!capture.beginPass(ImpostorGenerationCapturePass::Post0),"each post invocation requires its own actual observed environment packet");
        } else if(mode==5) {
            const auto serial=deferred(capture,selected); (void)postPhase(capture,selected,ImpostorGenerationCapturePass::Post0,serial);
            check(!capture.beginPass(ImpostorGenerationCapturePass::Post0,&inputs),"duplicate first post invocation cannot satisfy second physical post phase");
        } else check(!capture.endPass(0),"phase cannot end before actual source phase begin");
        check(!capture.finish(selected.identity,selected.cookie,census()),"failed pass-order attempt cannot finalize even with a complete claimed census");
        noOutput(capture,"invalid source phase progression exposes no generation");
    }
    for(unsigned mode=0;mode<3;++mode) {
        ImpostorGenerationCapture capture; open(capture,selected); const auto serial=deferred(capture,selected);
        if(mode==1) (void)postPhase(capture,selected,ImpostorGenerationCapturePass::Post0,serial);
        if(mode==2) {
            auto inputs=classicPostInputs(); check(capture.beginPass(ImpostorGenerationCapturePass::Post0,&inputs)&&!capture.endPass(0),
                "empty first physical eye invocation is not certified as an executed post pass");
        }
        check(!capture.finish(selected.identity,selected.cookie,census()),"missing/empty post invocations fail whole-generation completion"); noOutput(capture,"missing post phase cannot publish deferred-only cache source");
    }
    for(unsigned mode=0;mode<3;++mode) {
        ImpostorGenerationCapture capture; open(capture,selected); allPasses(capture,selected);
        auto changed=selected.identity; auto cookie=selected.cookie;
        if(mode==0) changed=other.identity; else if(mode==1) ++changed.generation; else ++cookie;
        check(!capture.finish(changed,cookie,census()),"exact current UUID-derived ticket/generation/lifetime must still match at generation finalization");
        noOutput(capture,"foreign or dirtied final registry ticket revokes source before native submission");
    }
    // The known third deferred stage has no shader or physical geometry.
    ImpostorGenerationCapture noop; open(noop,selected);
    check(noop.beginPass(ImpostorGenerationCapturePass::DeferredRigid)&&noop.endPass(0)&&
        noop.beginPass(ImpostorGenerationCapturePass::DeferredBody)&&noop.endPass(0)&&noop.beginPass(ImpostorGenerationCapturePass::DeferredNoop),
        "explicit no-op negative fixture reaches source third deferred stage");
    Body body; const auto draw=body.draw(); check(!noop.deferredDraw(selected.cookie,1,draw,body.matrices)&&!noop.endPass(1)&&
        !noop.finish(selected.identity,selected.cookie,census()),"unexpected physical geometry in source no-op stage poisons the complete source"); noOutput(noop,"unhandled no-op geometry cannot be silently omitted from native source");

    ImpostorGenerationCapture unobserved; open(unobserved,selected);
    check(unobserved.beginPass(ImpostorGenerationCapturePass::DeferredRigid)&&!unobserved.endPass(1)&&!unobserved.finish(selected.identity,selected.cookie,census()),
        "executed draw absent from observed packet count fails closed instead of undercounted publication"); noOutput(unobserved,"missed actual physical draw invalidates entire generation");
    ImpostorGenerationCapture unsupported; open(unsupported,selected); check(unsupported.beginPass(ImpostorGenerationCapturePass::DeferredRigid),"unknown mesh physical observation fixture begins");
    unsupported.rejectDraw(selected.cookie,1,"unknown-avatar-mesh-or-state-observer");
    check(unsupported.stats().physicalDraws==1&&unsupported.stats().failed&&!unsupported.endPass(1)&&!unsupported.finish(selected.identity,selected.cookie,census()),
        "explicit unsupported/failed observer route is physically censused and poisons whole generation"); noOutput(unsupported,"rejectDraw cannot expose a successful supported subset");
}

static void malformedDeferred()
{
    NativeImpostorRegistry registry; const auto selected=ticket(registry);
    for(unsigned mode=0;mode<15;++mode) {
        ImpostorGenerationCapture capture; open(capture,selected);
        check(capture.beginPass(ImpostorGenerationCapturePass::DeferredRigid)&&capture.endPass(0)&&
            capture.beginPass(ImpostorGenerationCapturePass::DeferredBody),"malformed body observation fixture reaches its actual physical route");
        Body value; auto draw=value.draw(); auto pose=value.matrices; auto cookie=selected.cookie; Id serial=1;
        if(mode==0) value.indices[0]=4; else if(mode==1) value.vertices[0].weight=14.01f;
        else if(mode==2) value.vertices[0].normal={{0,0,0}}; else if(mode==3) value.image.mips[0].bytes.pop_back();
        else if(mode==4) draw.state.scope=AvatarDrawScope::MainOpaque; else if(mode==5) draw.state.depthWrite=false;
        else if(mode==6) draw.state.blendEnabled=true; else if(mode==7) pose.palette[0][0]=std::numeric_limits<float>::quiet_NaN();
        else if(mode==8) pose.body=false; else if(mode==9) ++cookie; else if(mode==10) serial=2;
        else if(mode==11) draw.vertexCount=AvatarSnapshot::maxVertices+1; else if(mode==12) draw.indexCount=AvatarSnapshot::maxIndices+3;
        else if(mode==13) draw.texture=nullptr; else draw.state.minimumAlpha=-.001f;
        check(!capture.deferredDraw(cookie,serial,draw,pose)&&capture.stats().failed,"malformed observed body geometry/index/weight/palette/state/lifetime/order/limits fails immediate owned admission");
        check(!capture.finish(selected.identity,selected.cookie,census()),"failed raw observation cannot finalize despite a complete claimed census"); noOutput(capture,"malformed actual geometry packet exposes no speculative source");
    }
    ImpostorGenerationCapture ordered; open(ordered,selected);
    check(ordered.beginPass(ImpostorGenerationCapturePass::DeferredRigid)&&ordered.endPass(0)&&ordered.beginPass(ImpostorGenerationCapturePass::DeferredBody),"chronological body negative reaches source route");
    Body opaque,blended(true); const auto first=opaque.draw(),second=blended.draw(2202);
    check(ordered.deferredDraw(selected.cookie,1,first,opaque.matrices)&&ordered.deferredDraw(selected.cookie,2,second,blended.matrices)&&
        !ordered.deferredDraw(selected.cookie,3,first,opaque.matrices),"opaque body cannot be regrouped after source skirt/lash/hair blended geometry");
    check(!ordered.finish(selected.identity,selected.cookie,census()),"wrong deferred chronology poisons whole generation"); noOutput(ordered,"out-of-order body/blend packet never publishes");
    ImpostorGenerationCapture foreign; open(foreign,selected); check(foreign.beginPass(ImpostorGenerationCapturePass::DeferredRigid),"foreign source route fixture begins");
    check(!foreign.deferredDraw(selected.cookie,1,first,opaque.matrices)&&!foreign.finish(selected.identity,selected.cookie,census()),"weighted body cannot be mislabeled as a rigid eye route"); noOutput(foreign,"wrong source shader family never publishes");
}

static void malformedPost()
{
    NativeImpostorRegistry registry; const auto selected=ticket(registry);
    for(unsigned mode=0;mode<16;++mode) {
        ImpostorGenerationCapture capture; open(capture,selected); const auto serial=deferred(capture,selected); auto inputs=classicPostInputs();
        check(capture.beginPass(ImpostorGenerationCapturePass::Post0,&inputs),"malformed post-eye fixture opens actual first post invocation");
        Eye value; auto draw=value.draw(); auto pose=value.matrices; auto cookie=selected.cookie; Id observedSerial=serial;
        if(mode==0) draw.state.avatarSkin.enabled=false; else if(mode==1) value.vertices[0].weights[0]=14.01f;
        else if(mode==2) value.vertices[0].normal={{0,0,0}}; else if(mode==3) draw.state.avatarSkin.palette[44][0]=std::numeric_limits<float>::quiet_NaN();
        else if(mode==4) draw.geometry.skinned=true; else if(mode==5) pose.skin.joints.push_back({});
        else if(mode==6) draw.state.colorWriteMask=16; else if(mode==7) draw.state.blendSource=0xf00d;
        else if(mode==8) { draw.geometry.textureMatrix[0]=(std::numeric_limits<float>::max)(); draw.geometry.textureMatrix[1]=(std::numeric_limits<float>::max)(); }
        else if(mode==9) draw.state.avatarSkin.palette={}; else if(mode==10) draw.state.fullbright=true;
        else if(mode==11) ++cookie; else if(mode==12) ++observedSerial; else if(mode==13) draw.geometry.indexCount=AlphaBlendSnapshot::maxIndices+3;
        else if(mode==14) draw.geometry.texture=nullptr; else { draw.state.hasLocalLights=true; draw.state.localLights.diffuse[1][0]=std::numeric_limits<float>::quiet_NaN(); }
        check(!capture.postDraw(cookie,observedSerial,draw,pose)&&capture.stats().failed,"malformed retained45/weight/normal/object-skin/UV/state/lighting/lifetime/order post-eye packet rejects immediately");
        check(!capture.finish(selected.identity,selected.cookie,census()),"invalid post observer cannot finalize a deferred-only successful subset"); noOutput(capture,"failed post-eye observation exposes no native source");
    }
    for(unsigned mode=0;mode<7;++mode) {
        ImpostorGenerationCapture capture; open(capture,selected); (void)deferred(capture,selected); auto inputs=classicPostInputs();
        if(mode==0) inputs.directionalShadowPermutation=true;
        else if(mode==1) inputs.shadows=std::make_shared<DirectionalShadowRenderer>();
        else if(mode==2) { inputs.directionalShadowPermutation=true; inputs.shadows=std::make_shared<DirectionalShadowRenderer>(); }
        else if(mode==3) inputs.lighting.preExposure=2;
        else if(mode==4) { inputs.hasAtmosphere=true; inputs.atmosphere.skyHdrScale=std::numeric_limits<float>::quiet_NaN(); }
        else if(mode==5) inputs.hasPbr=true; else inputs.hasSpatialProbes=true;
        check(!capture.beginPass(ImpostorGenerationCapturePass::Post0,&inputs)&&capture.stats().failed,
            "unretired shadow dependency/invalid source exposure/atmosphere/stale PBR/spatial packet rejects before post geometry ownership");
        check(!capture.finish(selected.identity,selected.cookie,census()),"invalid post environment cannot produce a partial cache source"); noOutput(capture,"shadow/lighting preflight failure never returns native image inputs");
    }
    ImpostorGenerationCapture sourceMismatch; open(sourceMismatch,selected);
    check(sourceMismatch.beginPass(ImpostorGenerationCapturePass::DeferredRigid),"post shader wrong-phase fixture begins"); Eye eye; const auto draw=eye.draw();
    check(!sourceMismatch.postDraw(selected.cookie,1,draw,eye.matrices)&&!sourceMismatch.finish(selected.identity,selected.cookie,census()),
        "post-alpha geometry cannot be mislabeled as deferred rigid eye packet"); noOutput(sourceMismatch,"wrong shader route exposes no collector output");
}

static void budgetsAndReservations()
{
    NativeImpostorRegistry registry; auto selected=ticket(registry);
    ImpostorGenerationCaptureLimits limits; limits.maxTextureBytes=8; limits.maxOwnedSourceBytes=16384;
    ImpostorGenerationCapture capture; open(capture,selected,limits);
    check(capture.beginPass(ImpostorGenerationCapturePass::DeferredRigid)&&capture.reserveReadback(4,256)&&
        capture.stats().frameTextureBytes==4&&capture.stats().frameSourceBytes==256,
        "source reserves material and logical ownership quota before controlled readback or geometry copy");
    capture.rejectDraw(selected.cookie,1,"material-readback-failed"); capture.cancel();
    check(capture.remainingMaterialBytes()==4&&capture.remainingSourceBytes()==16384-256&&capture.stats().frameTextureBytes==4,
        "failed observation and cancellation do not refund cumulative early frame material/source reservations");
    selected=nextTicket(registry,selected); check(capture.begin(selected.identity,selected.cookie,selected.stamp,extent)&&
        capture.beginPass(ImpostorGenerationCapturePass::DeferredRigid)&&capture.reserveReadback(4,256)&&capture.remainingMaterialBytes()==0,
        "another actual generation consumes remaining early window quota instead of resetting it"); capture.cancel();
    selected=nextTicket(registry,selected); check(capture.begin(selected.identity,selected.cookie,selected.stamp,extent)&&
        capture.beginPass(ImpostorGenerationCapturePass::DeferredRigid)&&!capture.reserveReadback(1,0)&&capture.stats().physicalDraws==0,
        "exhausted frame material budget refuses before any physical source packet is read or copied"); noOutput(capture,"reservation failure cannot return a previous generation");
    check(!capture.arm(frame,backend)&&capture.remainingMaterialBytes()==0,"repeated early arm cannot replenish same-frame readback quota");
    check(capture.arm(frame+1,backend,limits)&&capture.remainingMaterialBytes()==8&&capture.remainingSourceBytes()==16384&&
        capture.stats().frameTextureBytes==0&&capture.stats().frameSourceBytes==0,"only a genuinely newer early frame establishes new cumulative material/source quota");

    ImpostorGenerationCapture credited; open(credited,selected);
    check(credited.beginPass(ImpostorGenerationCapturePass::DeferredRigid)&&credited.reserveReadback(4,4096),"successful observed material/geometry reserves quota before append");
    Body rigid; rigid.matrices.body=false; const auto draw=rigid.draw();
    check(credited.deferredDraw(selected.cookie,1,draw,rigid.matrices)&&credited.stats().textureBytes==4&&credited.stats().frameTextureBytes==4&&
        credited.stats().frameSourceBytes>=4096,"owned append consumes reserved credits without charging material twice"); credited.cancel();
    const auto frameSource=credited.stats().frameSourceBytes; check(frameSource>=4096&&credited.stats().frameTextureBytes==4,
        "successful append cancellation still retains committed cumulative reservation charges");
    ImpostorGenerationCaptureLimits sourceLimit; sourceLimit.maxOwnedSourceBytes=32; ImpostorGenerationCapture sourceBound; open(sourceBound,selected,sourceLimit);
    check(sourceBound.beginPass(ImpostorGenerationCapturePass::DeferredRigid)&&sourceBound.reserveReadback(0,32)&&
        sourceBound.remainingSourceBytes()==0&&!sourceBound.reserveReadback(0,1),"cumulative owned-source quota rejects an excess reservation without overflow or refund"); sourceBound.cancel();

    for(unsigned kind=0;kind<4;++kind) {
        ImpostorGenerationCaptureLimits constrained;
        if(kind==0) constrained.maxDeferredDraws=1; else if(kind==1) constrained.maxVertices=3;
        else if(kind==2) constrained.maxIndices=5; else constrained.maxTextureBytes=3;
        ImpostorGenerationCapture limited; open(limited,selected,constrained);
        check(limited.beginPass(ImpostorGenerationCapturePass::DeferredRigid),"per-attempt bounded source fixture begins");
        if(kind==0) check(limited.deferredDraw(selected.cookie,1,draw,rigid.matrices)&&!limited.deferredDraw(selected.cookie,2,draw,rigid.matrices),
            "aggregate deferred draw cap includes every witnessed physical packet");
        else check(!limited.deferredDraw(selected.cookie,1,draw,rigid.matrices),"selected geometry/indices/material payload over quota fails before deep ownership");
        check(!limited.finish(selected.identity,selected.cookie,census()),"source quota failure prevents final native-cache packet"); noOutput(limited,"bounded source rejects partial output");
    }
    ImpostorGenerationCaptureLimits postLimit; postLimit.maxPostDraws=1; ImpostorGenerationCapture postBound; open(postBound,selected,postLimit);
    const auto serial=deferred(postBound,selected); auto inputs=classicPostInputs(); Eye eye; const auto postDraw=eye.draw();
    check(postBound.beginPass(ImpostorGenerationCapturePass::Post0,&inputs)&&postBound.postDraw(selected.cookie,serial,postDraw,eye.matrices)&&
        !postBound.postDraw(selected.cookie,serial+1,postDraw,eye.matrices),"post packet cap includes every actual eye observed in each distinct invocation");
    check(!postBound.finish(selected.identity,selected.cookie,census()),"post source cap failure refuses complete nativecache source"); noOutput(postBound,"post quota cannot publish a supported subset");
    ImpostorGenerationCapture lineage; ImpostorGenerationCaptureLimits lineageLimit; lineageLimit.maxLineages=1;
    open(lineage,selected,lineageLimit); lineage.cancel(); const auto second=ticket(registry,2,92);
    check(!lineage.begin(second.identity,second.cookie,second.stamp,extent)&&lineage.diagnostic()=="ticket-lineage-limit",
        "bounded exact ticket lineage history cannot be evicted or recycled after cancelled generation");
    auto alias=second; alias.identity.resource=selected.identity.resource; ImpostorGenerationCapture aliasCapture; open(aliasCapture,selected); aliasCapture.cancel();
    check(!aliasCapture.begin(alias.identity,alias.cookie,alias.stamp,extent)&&aliasCapture.diagnostic()=="resource-ticket-avatar-alias",
        "another UUID-derived avatar cannot claim a previously issued resource token even after cancellation");
    ImpostorGenerationCapture newerFailure; open(newerFailure,selected); ImpostorGenerationCaptureLimits invalidLimits; invalidLimits.maxAttempts=0;
    check(!newerFailure.arm(frame+1,backend,invalidLimits)&&!newerFailure.armed()&&!newerFailure.active(),
        "a failed newer-frame arming attempt expires old early-window data instead of permitting stale-frame draw capture");
    noOutput(newerFailure,"failed newer arm cannot retain old generation source for submission");
}

static void postInputReservations()
{
    NativeImpostorRegistry registry; const auto selected=ticket(registry);
    // These ordinary classic inputs have no dynamic probe payload; their
    // logical ownership consists exactly of the represented input packet.
    const std::uint64_t inputBytes=sizeof(ImpostorGenerationPostInputs);
    auto inputs=classicPostInputs(); Eye eye; const auto draw=eye.draw();
    ImpostorGenerationCapture complete; open(complete,selected);
    auto serial=deferred(complete,selected); const auto before=complete.stats();
    check(complete.reservePostInputReadback(32,inputBytes+256)&&
        complete.stats().frameTextureBytes==before.frameTextureBytes+32&&
        complete.stats().frameSourceBytes==before.frameSourceBytes+inputBytes+256,
        "post probe material and conservative source quota are charged before opening the first physical eye pass");
    const auto reserved=complete.stats();
    check(complete.beginPass(ImpostorGenerationCapturePass::Post0,&inputs)&&
        complete.stats().frameSourceBytes==reserved.frameSourceBytes&&
        complete.stats().ownedSourceBytes==before.ownedSourceBytes+inputBytes,
        "post input ownership consumes its own source reservation without double charging full retained packet bytes");
    check(complete.postDraw(selected.cookie,serial++,draw,eye.matrices)&&
        complete.stats().frameTextureBytes==reserved.frameTextureBytes+4&&
        complete.stats().frameSourceBytes>reserved.frameSourceBytes&&complete.endPass(1),
        "surplus post source reservation and probe material charge cannot fund later physical eye surface copies");
    const auto secondBefore=complete.stats(); const auto shortCredit=inputBytes/2;
    check(complete.reservePostInputReadback(48,shortCredit)&&
        complete.beginPass(ImpostorGenerationCapturePass::Post1,&inputs)&&
        complete.stats().frameSourceBytes==secondBefore.frameSourceBytes+inputBytes&&
        complete.stats().ownedSourceBytes==secondBefore.ownedSourceBytes+inputBytes,
        "second phase independently reserves once, charges an undersized credit's deficit, and cannot inherit first-phase surplus");
    const auto secondInputs=complete.stats();
    check(complete.postDraw(selected.cookie,serial,draw,eye.matrices)&&complete.endPass(1)&&
        complete.stats().frameTextureBytes==secondInputs.frameTextureBytes+4&&
        complete.stats().frameSourceBytes>secondInputs.frameSourceBytes,
        "each post draw keeps separate material and source accounting after its invocation input credit is retired");
    auto actualCensus=census(); actualCensus.postDeferredEyeDraws=actualCensus.postDeferredRepeatEyeDraws=1;
    check(complete.finish(selected.identity,selected.cookie,actualCensus),
        "a fully censused source with independently reserved post inputs remains eligible for ordinary final aggregation");
    (void)take(complete,selected);

    for(unsigned scope=0;scope<6;++scope) {
        ImpostorGenerationCapture invalid;
        if(scope>0) check(invalid.arm(frame,backend),"post reservation scope fixture arms");
        if(scope>1) check(invalid.begin(selected.identity,selected.cookie,selected.stamp,extent),"post reservation scope fixture begins");
        if(scope==3) check(invalid.beginPass(ImpostorGenerationCapturePass::DeferredRigid),"deferred-open reservation fixture begins");
        if(scope==4) check(invalid.beginPass(ImpostorGenerationCapturePass::DeferredRigid)&&invalid.endPass(0),"deferred boundary reservation fixture advances");
        if(scope==5) {
            (void)deferred(invalid,selected);
            check(invalid.beginPass(ImpostorGenerationCapturePass::Post0,&inputs),"post-open reservation fixture begins");
        }
        const auto old=invalid.stats();
        check(!invalid.reservePostInputReadback(1,1)&&invalid.stats().failed&&
            invalid.stats().frameTextureBytes==old.frameTextureBytes&&invalid.stats().frameSourceBytes==old.frameSourceBytes,
            "post input reservation requires active closed exact Post0/Post1 boundary before any new quota is charged");
        invalid.cancel(); noOutput(invalid,"invalid reservation scope cannot expose an earlier or partial source");
    }
    for(unsigned failure=0;failure<3;++failure) {
        ImpostorGenerationCapture aborted; open(aborted,selected); (void)deferred(aborted,selected);
        check(aborted.reservePostInputReadback(71,inputBytes+4096),"failed/cancelled post readback fixture reserves before observation");
        const auto charged=aborted.stats();
        if(failure==1) {
            auto invalid=inputs; invalid.lighting.preExposure=2;
            check(!aborted.beginPass(ImpostorGenerationCapturePass::Post0,&invalid),"invalid post observation rejects after its pre-readback quota was spent");
        }
        if(failure==2) check(!aborted.reservePostInputReadback(9,9),"duplicate reservation in one post boundary refuses without adding a second charge");
        aborted.cancel();
        check(aborted.stats().frameTextureBytes==charged.frameTextureBytes&&
            aborted.stats().frameSourceBytes==charged.frameSourceBytes&&!aborted.active()&&!aborted.ready(),
            "failed observation, duplicate reservation and cancellation never refund cumulative post readback quota");
        const auto newer=nextTicket(registry,selected);
        check(aborted.begin(newer.identity,newer.cookie,newer.stamp,extent),"later generation may use only genuinely remaining same-frame quota");
        (void)deferred(aborted,newer); const auto fresh=aborted.stats();
        check(aborted.beginPass(ImpostorGenerationCapturePass::Post0,&inputs)&&
            aborted.stats().frameSourceBytes==fresh.frameSourceBytes+inputBytes,
            "cancelled attempt's unused post credit cannot fund the next generation's unreserved input packet");
        aborted.cancel();
        const auto nextFrameTicket=nextTicket(registry,newer);
        check(aborted.arm(frame+1,backend)&&aborted.stats().frameTextureBytes==0&&aborted.stats().frameSourceBytes==0&&
            aborted.begin(nextFrameTicket.identity,nextFrameTicket.cookie,nextFrameTicket.stamp,extent),
            "new frame replenishes counters while revoking every pending post-specific reservation");
        (void)deferred(aborted,nextFrameTicket); const auto rearmed=aborted.stats();
        check(aborted.beginPass(ImpostorGenerationCapturePass::Post0,&inputs)&&
            aborted.stats().frameSourceBytes==rearmed.frameSourceBytes+inputBytes,
            "new arm cannot retain a stale phase credit even though its cumulative frame counters were reset");
    }

    ImpostorGenerationCapture measured; open(measured,selected); (void)deferred(measured,selected);
    const auto prefix=measured.stats();
    for(bool enough:{false,true}) {
        ImpostorGenerationCaptureLimits cap; cap.maxOwnedSourceBytes=prefix.ownedSourceBytes+inputBytes-(enough?0:1);
        ImpostorGenerationCapture bounded; open(bounded,selected,cap); (void)deferred(bounded,selected);
        const auto remaining=bounded.remainingSourceBytes();
        check(remaining==inputBytes-(enough?0:1)&&bounded.reservePostInputReadback(0,remaining)&&bounded.remainingSourceBytes()==0,
            "post input exact-bound fixture reserves all remaining frame source quota");
        const auto reservedSource=bounded.stats().frameSourceBytes;
        check(bounded.beginPass(ImpostorGenerationCapturePass::Post0,&inputs)==enough&&
            bounded.stats().frameSourceBytes==reservedSource,
            "reserved source is subtracted only from frame charge while full input packet must still fit retained ownership cap");
        if(enough) check(bounded.stats().ownedSourceBytes==cap.maxOwnedSourceBytes,
            "exact retained ownership boundary succeeds with no remaining frame source room and no double charge");
        bounded.cancel();
    }
    for(bool material:{false,true}) {
        ImpostorGenerationCapture bounded; open(bounded,selected); (void)deferred(bounded,selected);
        const auto old=bounded.stats();
        const auto materialBytes=material?bounded.remainingMaterialBytes()+1:0;
        const auto sourceBytes=material?0:bounded.remainingSourceBytes()+1;
        check(!bounded.reservePostInputReadback(materialBytes,sourceBytes)&&
            bounded.stats().frameTextureBytes==old.frameTextureBytes&&bounded.stats().frameSourceBytes==old.frameSourceBytes,
            "post reservation refuses each over-limit dimension atomically before any readback charge");
    }
    ImpostorGenerationCaptureLimits huge;
    huge.maxTextureBytes=huge.maxOwnedSourceBytes=(std::numeric_limits<std::uint64_t>::max)();
    ImpostorGenerationCapture overflow; open(overflow,selected,huge); (void)deferred(overflow,selected);
    check(overflow.reservePostInputReadback(overflow.remainingMaterialBytes(),overflow.remainingSourceBytes())&&
        overflow.stats().frameTextureBytes==(std::numeric_limits<std::uint64_t>::max)()&&
        overflow.stats().frameSourceBytes==(std::numeric_limits<std::uint64_t>::max)()&&
        overflow.remainingMaterialBytes()==0&&overflow.remainingSourceBytes()==0,
        "post reservation additions remain bounded without integer wrap even at the full uint64 counter limit");
    check(overflow.beginPass(ImpostorGenerationCapturePass::Post0,&inputs)&&
        overflow.stats().frameSourceBytes==(std::numeric_limits<std::uint64_t>::max)(),
        "fully prepaid post ownership does not overflow or double charge a saturated cumulative source counter");
    const auto saturated=overflow.stats();
    check(!overflow.postDraw(selected.cookie,overflow.nextPhysicalSerial(),draw,eye.matrices)&&
        overflow.stats().frameTextureBytes==saturated.frameTextureBytes&&overflow.stats().frameSourceBytes==saturated.frameSourceBytes,
        "saturated dedicated post credit cannot be reused as material or source credit by a later surface draw");
}

static void stablePostLightingMode()
{
    NativeImpostorRegistry registry; const auto selected=ticket(registry);
    for(bool firstClassic:{false,true}) {
        ImpostorGenerationCapture capture; open(capture,selected); auto serial=deferred(capture,selected);
        auto first=classicPostInputs(); first.hasPbr=true; first.pbr=ownedDefaultProbe();
        first.lighting.classicMode=firstClassic?1.f:0.f;
        check(first.valid(frame),"each first mode is independently valid with actual enabled owned probe inputs before chronology is tested");
        serial=postPhase(capture,selected,ImpostorGenerationCapturePass::Post0,serial,&first);
        auto changed=first; changed.lighting.classicMode=firstClassic?0.f:1.f;
        check(changed.valid(frame),"opposite-mode packet independently admits so only cross-invocation mode instability causes rejection");
        const auto before=capture.stats();
        check(capture.reservePostInputReadback(16,sizeof(changed)),"second mode-change observation reserves before linked source input capture");
        const auto reserved=capture.stats();
        check(!capture.beginPass(ImpostorGenerationCapturePass::Post1,&changed)&&
            capture.diagnostic()=="post-lighting-mode-changed"&&capture.stats().ownedSourceBytes==before.ownedSourceBytes&&
            capture.stats().frameTextureBytes==reserved.frameTextureBytes&&capture.stats().frameSourceBytes==reserved.frameSourceBytes,
            "one source generation cannot combine actual classic and modern eye invocations or refund their spent readback quota");
        check(!capture.finish(selected.identity,selected.cookie,census()),"mixed lighting branches invalidate the complete source");
        noOutput(capture,"mixed eye lighting modes never publish a partial atlas source");
    }
}

static ImpostorAvatarAlphaPass postWithInputs(const ImpostorGenerationPostInputs& inputs)
{
    auto result=post(); result.lighting=inputs.lighting;
    result.hasPbr=inputs.hasPbr; result.pbr=inputs.pbr;
    result.hasSpatialProbes=inputs.hasSpatialProbes; result.spatial=inputs.spatial;
    return result;
}
static ImpostorGenerationPostInputs class2PostInputs()
{
    ImpostorGenerationPostInputs result; result.hasPbr=true;
    result.pbr.frame=frame; result.pbr.probesEnabled=false; result.pbr.class2CpuSky=true;
    result.pbr.brdf=texture(2801); result.pbr.reflectionProbeAmbiance=10.f;
    WaterProbeMip mip; mip.width=mip.height=64; mip.rgba.assign(64u*64u*6u*4u,128.f/255.f);
    for(std::size_t at=3;at<mip.rgba.size();at+=4) mip.rgba[at]=1.f;
    check(result.pbr.radiance.capture(frame,17,2802,1,{std::move(mip)})==WaterProbeCheck::Ready,
        "class2 fixture owns canonical original byte-valued CPU sky faces without irradiance or rendered probes");
    return result;
}
static void class2PostInputContracts()
{
    NativeImpostorRegistry registry; const auto selected=ticket(registry);
    auto inputs=class2PostInputs();
    for(float ambiance:{0.f,.37f,1.f,4.f,10.f}) {
        auto value=inputs; value.pbr.reflectionProbeAmbiance=ambiance;
        check(value.valid(frame)&&postWithInputs(value).valid(frame,1,extent),
            "modern class2 source eyes admit stock unclamped ambiance through10 with a strict owned CPU provider");
    }
    for(unsigned mutation=0;mutation<14;++mutation) {
        auto bad=inputs;
        if(mutation==0) bad.hasPbr=false;
        if(mutation==1) bad.pbr.probesEnabled=true;
        if(mutation==2) bad.pbr.class2CpuSky=false;
        if(mutation==3) bad.pbr.irradiance=ownedDefaultProbe().irradiance;
        if(mutation==4 || mutation==5) {
            auto mips=bad.pbr.radiance.mips(); if(mutation==5)mips[0].rgba[0]+=.001f;
            check(bad.pbr.radiance.capture(mutation==4?frame+1:frame,17,2802,1,std::move(mips))==WaterProbeCheck::Ready,
                "wrong-frame and non-byte-valued inputs remain genuine well-formed cube packets before class2 admission");
        }
        if(mutation==6) bad.pbr.reflectionProbeAmbiance=10.01f;
        if(mutation==7) bad.pbr.reflectionProbeAmbiance=-.01f;
        if(mutation==8) bad.pbr.reflectionProbeAmbiance=std::numeric_limits<float>::quiet_NaN();
        if(mutation==9) {bad.hasSpatialProbes=true;bad.spatial=ownedSpatialProbe();}
        if(mutation==10) ++bad.pbr.frame;
        if(mutation==11) bad.pbr.brdf={};
        if(mutation==12) bad.pbr.radianceScale=2;
        if(mutation==13) bad.pbr.maxProbeLod=1;
        check(!bad.valid(frame)&&!postWithInputs(bad).valid(frame,1,extent),
            "both source boundaries reject None, mixed class3, stale/non-original CPU sky and invalid ambiance metadata");
    }
    ImpostorGenerationCapture accepted; open(accepted,selected); auto serial=deferred(accepted,selected);
    serial=postPhase(accepted,selected,ImpostorGenerationCapturePass::Post0,serial,&inputs);
    (void)postPhase(accepted,selected,ImpostorGenerationCapturePass::Post1,serial,&inputs);
    check(accepted.finish(selected.identity,selected.cookie,census()),
        "a complete modern avatar source publishes both class2 eye traversals with its unchanged physical census");
    const auto output=take(accepted,selected);std::uint64_t sourceBytes=0;
    check(impostorCacheSourceBytes(output,sourceBytes)&&sourceBytes>=4*inputs.pbr.radiance.valueCount()*sizeof(float),
        "both immutable class2 CPU cube copies remain charged in the unchanged doubled cache source reservation");
    for(unsigned mutation=0;mutation<12;++mutation) {
        auto changed=inputs;
        if(mutation==0) changed.pbr=ownedDefaultProbe();
        if(mutation==1) changed.pbr.reflectionProbeAmbiance=.37f;
        if(mutation==2) changed.pbr.environmentTransform=spatialEnvironment;
        if(mutation>=3 && mutation<=5) {
            auto mips=changed.pbr.radiance.mips();if(mutation==5)mips[0].rgba[0]=129.f/255.f;
            check(changed.pbr.radiance.capture(frame,mutation==4?18:17,mutation==3?2803:2802,1,std::move(mips))==WaterProbeCheck::Ready,
                "changed cube owner, revision and original bytes independently form valid owned class2 providers");
        }
        if(mutation==6) ++changed.pbr.brdf.resource;
        if(mutation==7) ++changed.pbr.brdf.revision;
        if(mutation==8) ++changed.pbr.brdf.mips[0].bytes[0];
        if(mutation==9) changed.lighting.ambient[0]+=.01f;
        if(mutation==10) changed.hasAtmosphere=true;
        if(mutation==11) changed.pbr.specularOcclusion=true;
        check(changed.valid(frame),"a changed second provider is independently valid before cross-sweep consistency is enforced");
        auto malformed=output;auto& second=malformed.avatarPost[1];
        second.pbr=changed.pbr;second.lighting=changed.lighting;second.hasAtmosphere=changed.hasAtmosphere;
        check(!malformed.valid(),"direct source admission cannot bypass class2 ownership and actual lighting consistency between sweeps");
        ImpostorGenerationCapture rejected;open(rejected,selected);auto start=deferred(rejected,selected);
        (void)postPhase(rejected,selected,ImpostorGenerationCapturePass::Post0,start,&inputs);
        const auto before=rejected.stats();
        check(!rejected.beginPass(ImpostorGenerationCapturePass::Post1,&changed)&&
            rejected.diagnostic()=="post-class2-owned-provider-or-lighting-changed"&&
            rejected.stats().ownedSourceBytes==before.ownedSourceBytes,
            "collector rejects class2/class3 mixing or changed owned metadata before allocating a second input bank");
    }
    ImpostorGenerationCaptureLimits limits;limits.maxOwnedSourceBytes=128u*1024u;
    ImpostorGenerationCapture bounded;open(bounded,selected,limits);(void)deferred(bounded,selected);
    check(!bounded.beginPass(ImpostorGenerationCapturePass::Post0,&inputs)&&bounded.diagnostic()=="post-owned-source-limit",
        "class2 cube ownership cannot bypass the pre-existing source byte cap");
}
static void spatialPostInputContracts()
{
    NativeImpostorRegistry registry; const auto selected=ticket(registry);
    auto inputs=spatialPostInputs();
    check(inputs.valid(frame)&&postWithInputs(inputs).valid(frame,1,extent),
        "modern spatial eyes independently admit complete source-camera-aligned enabled default and local probe ownership");
    auto classic=classicPostInputs();
    check(classic.valid(frame)&&postWithInputs(classic).valid(frame,1,extent),
        "classic source eyes continue to admit without PBR or spatial probe dependencies");
    auto defaultOnly=inputs; defaultOnly.hasSpatialProbes=false; defaultOnly.spatial.clear();
    check(defaultOnly.valid(frame)&&postWithInputs(defaultOnly).valid(frame,1,extent),
        "accepted modern default-only eyes continue to admit without a local probe representation");
    for(unsigned invalid=0;invalid<8;++invalid) {
        auto rejected=inputs;
        if(invalid==0) rejected.hasPbr=false;
        if(invalid==1) rejected.pbr.probesEnabled=false;
        if(invalid==2) rejected.lighting.classicMode=1.f;
        if(invalid==3) rejected.spatial=ownedSpatialProbe(1,frame+1);
        if(invalid==4) ++rejected.pbr.frame;
        if(invalid==5) rejected.pbr.environmentTransform={{1,0,0,0,1,0,0,0,1}};
        if(invalid==6) rejected.spatial=ownedSpatialProbe(1,frame,{{1,0,0,0,1,0,0,0,1}});
        if(invalid==7) rejected.spatial.clear();
        check(!rejected.valid(frame)&&!postWithInputs(rejected).valid(frame,1,extent)&&inputs.valid(frame),
            "spatial collector and standalone native post gates reject absent/disabled/classic/stale or mismatched source-camera inputs");
    }
    ImpostorGenerationCapture captured; open(captured,selected); auto serial=deferred(captured,selected);
    serial=postPhase(captured,selected,ImpostorGenerationCapturePass::Post0,serial,&inputs);
    (void)postPhase(captured,selected,ImpostorGenerationCapturePass::Post1,serial,&inputs);
    inputs.spatial.clear(); inputs.pbr.environmentTransform={{1,0,0,0,1,0,0,0,1}};
    check(captured.finish(selected.identity,selected.cookie,census()),
        "complete modern spatial generation finalizes after mutable caller probe packets are discarded");
    const auto source=take(captured,selected);
    for(const auto& pass:source.avatarPost) check(pass.hasSpatialProbes&&pass.hasPbr&&pass.pbr.probesEnabled&&
        pass.lighting.classicMode==0.f&&pass.spatial.probeLevel()==1&&pass.spatial.validFor(frame)&&
        pass.spatial.environmentTransform()==spatialEnvironment&&pass.pbr.environmentTransform==spatialEnvironment&&
        pass.spatial.volume().influences().size()==3&&pass.spatial.volume().neighborCount()==1&&
        pass.spatial.irradiance().cubes().size()==3&&pass.spatial.irradiance().cubes()[2].cubeIndex==5,
        "both post invocations retain independent complete local inputs, exact camera rotation and original sparse cube identities");
    for(unsigned changed=0;changed<4;++changed) {
        auto broken=source;
        if(changed==0) broken.avatarPost[1].hasSpatialProbes=false;
        if(changed==1) broken.avatarPost[1].spatial=ownedSpatialProbe(2);
        if(changed==2) {
            const std::array<float,9> anotherCamera{{1,0,0,0,1,0,0,0,1}};
            broken.avatarPost[1].pbr.environmentTransform=anotherCamera;
            broken.avatarPost[1].spatial=ownedSpatialProbe(1,frame,anotherCamera);
        }
        if(changed==3) {
            broken.avatarPost[1].hasSpatialProbes=false;
            broken.avatarPost[1].lighting.classicMode=1.f;
        }
        check(broken.avatarPost[0].valid(frame,source.avatar.identity().epoch,extent)&&
            broken.avatarPost[1].valid(frame,source.avatar.identity().epoch,extent)&&!broken.valid()&&source.valid(),
            "complete native source rejects individually valid physical posts with changed representation, level, camera or lighting mode");
    }
    for(unsigned changed=0;changed<4;++changed) {
        ImpostorGenerationCapture rejected; open(rejected,selected); const auto start=deferred(rejected,selected);
        auto first=spatialPostInputs(); auto second=first;
        if(changed==0) second.hasSpatialProbes=false;
        if(changed==1) first.hasSpatialProbes=false;
        if(changed==2) second.spatial=ownedSpatialProbe(2);
        if(changed==3) {
            const std::array<float,9> anotherCamera{{1,0,0,0,1,0,0,0,1}};
            second.pbr.environmentTransform=anotherCamera; second.spatial=ownedSpatialProbe(1,frame,anotherCamera);
        }
        check(first.valid(frame)&&second.valid(frame),
            "both changed physical post input packets independently validate before source chronology is tested");
        (void)postPhase(rejected,selected,ImpostorGenerationCapturePass::Post0,start,&first);
        const auto before=rejected.stats();
        check(rejected.reservePostInputReadback(128,4096),"changed spatial post metadata is observed only after its bounded pre-readback reservation");
        const auto reserved=rejected.stats();
        check(!rejected.beginPass(ImpostorGenerationCapturePass::Post1,&second)&&
            rejected.diagnostic()=="post-spatial-probe-representation-level-or-camera-changed"&&
            rejected.stats().ownedSourceBytes==before.ownedSourceBytes&&
            rejected.stats().frameTextureBytes==reserved.frameTextureBytes&&rejected.stats().frameSourceBytes==reserved.frameSourceBytes,
            "second post cannot change optional spatial representation, compiled probe level or aligned source camera; quota remains spent");
        check(!rejected.finish(selected.identity,selected.cookie,census()),"changed spatial source state prevents whole-avatar completion");
        noOutput(rejected,"mixed local-probe source invocation states cannot expose a partial native atlas packet");
    }
}

// This family is an explicitly witnessed source prefix, not an exception to
// whole-avatar census or a way to feed ordinary main-camera attachment data.
struct SimpleAttachment
{
    std::array<GrassVertex,4> vertices{};
    std::array<std::uint32_t,6> indices{{0,1,2,2,1,3}};
    SkyTextureSnapshot image=texture(2701);
    GrassDrawMatrices matrices;
    AvatarDrawState state;
    SimpleAttachment()
    {
        const Body body;
        for(unsigned at=0;at<4;++at) {
            vertices[at].position=body.vertices[at].position; vertices[at].normal={{0,0,1}};
            vertices[at].uv=body.vertices[at].uv; vertices[at].color={{153,204,89,191}};
        }
        matrices.modelView=identityMatrix; matrices.modelViewProjection=identityMatrix;
        matrices.modelViewProjection[10]=0; matrices.modelViewProjection[11]=.3f;
        matrices.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
        state.scope=AvatarDrawScope::ImpostorGeneration; state.minimumAlpha=0;
    }
    GrassDrawSource draw(Id resource=2702) const
    {
        GrassDrawSource result; result.resource=resource; result.revision=1;
        result.vertices=vertices.data(); result.vertexCount=vertices.size(); result.indices=indices.data(); result.indexCount=indices.size();
        result.texture=&image; result.textureMatrix=identityMatrix; result.textureMatrix[3]=.375f; result.alphaCutoff=0; return result;
    }
};
static constexpr std::uintptr_t simpleAttachmentCookie=771;
static ImpostorGenerationCaptureFlags simpleFlags()
{
    ImpostorGenerationCaptureFlags flags; flags.attachmentDraws=1; flags.approvedSimpleAttachmentCookies[0]=simpleAttachmentCookie; return flags;
}
static void openSimple(ImpostorGenerationCapture& capture,const Ticket& selected,
    const ImpostorGenerationCaptureLimits& limits=ImpostorGenerationCaptureLimits{})
{
    check(capture.arm(frame,backend,limits)&&capture.begin(selected.identity,selected.cookie,selected.stamp,extent,simpleFlags()),
        "one exact approved root attachment cookie opens optional SIMPLE source prefix");
}
static void simpleAttachmentContracts()
{
    NativeImpostorRegistry registry; auto selected=ticket(registry); ImpostorGenerationCapture capture; openSimple(capture,selected);
    check(capture.beginPass(ImpostorGenerationCapturePass::DeferredSimple),"actual attachment SIMPLE pool precedes rigid/body source passes");
    for(Id serial=1;serial<=2;++serial) {
        SimpleAttachment face; const auto draw=face.draw(2701+serial);
        check(capture.simpleAttachmentDraw(selected.cookie,serial,simpleAttachmentCookie,draw,face.matrices,face.state),
            "each observed source SIMPLE physical draw retains exact root owner and monotonically ordered source serial");
        face.vertices[0].position[0]=99; face.vertices[0].color[3]=0; face.image.mips[0].bytes[0]=0;
        face.matrices.modelViewProjection[0]=99; face.state.depthWrite=false;
    }
    check(capture.endPass(2),"nonempty SIMPLE prefix independently witnesses all executed attachment draws");
    auto serial=deferred(capture,selected,false,false,3);
    serial=postPhase(capture,selected,ImpostorGenerationCapturePass::Post0,serial);
    (void)postPhase(capture,selected,ImpostorGenerationCapturePass::Post1,serial);
    auto observed=census(false); observed.simpleAttachmentDraws=2;
    check(capture.finish(selected.identity,selected.cookie,observed),"approved root plus exact six-phase physical census certifies complete source attachment generation");
    auto result=take(capture,selected);
    check(result.census.simpleAttachmentDraws==2&&!result.census.attachmentDraws&&result.simpleAttachment.draws().size()==2&&
        result.simpleAttachment.textures().size()==1&&result.simpleAttachment.vertices()[0].position[0]==-1&&
        result.simpleAttachment.vertices()[0].color[3]==191&&result.simpleAttachment.textures()[0].mips[0].bytes[0]==64&&
        result.simpleAttachment.draws()[0].textureMatrix[3]==.375f&&result.simpleAttachmentView.matrices[0].modelViewProjection[0]==1&&
        result.simpleAttachmentStates[0].depthWrite,
        "source SIMPLE texture/selected geometry/tint/shiny/UV/effective pose/state ownership survives caller mutation without image imports");
    check(result.simpleAttachment.identity().frame==frame&&result.simpleAttachment.identity().epoch==result.avatar.identity().epoch&&
        capture.stats().simpleAttachmentDraws==2&&capture.stats().physicalDraws==9,
        "attachment snapshot joins exact source frame/epoch and physical census without replacing body or eye counts");
    auto without=result; without.simpleAttachment={}; without.simpleAttachmentView={}; without.simpleAttachmentStates.clear(); without.census.simpleAttachmentDraws=0;
    std::uint64_t fullBytes=0,bodyBytes=0;
    check(without.valid()&&impostorCacheSourceBytes(result,fullBytes)&&impostorCacheSourceBytes(without,bodyBytes)&&fullBytes>bodyBytes,
        "ordinary cache resident logical-source reservation includes every owned attachment geometry/material/state/view byte");

    for(unsigned mode=0;mode<4;++mode) {
        auto flags=simpleFlags();
        if(mode==0) flags.approvedSimpleAttachmentCookies={};
        else if(mode==1) flags.attachmentDraws=0;
        else if(mode==2) flags.attachmentDraws=2;
        else flags.unsupportedDraws=1;
        ImpostorGenerationCapture invalid; check(invalid.arm(frame,backend)&&!invalid.begin(selected.identity,selected.cookie,selected.stamp,extent,flags)&&
            invalid.stats().failed,"unapproved/mismatched/multiple/unsupported actual attachment roots cannot receive partial source approval");
        noOutput(invalid,"invalid attachment owner flags expose no native source");
    }
    for(unsigned mode=0;mode<5;++mode) {
        ImpostorGenerationCapture invalid; openSimple(invalid,selected);
        if(mode==0) check(!invalid.beginPass(ImpostorGenerationCapturePass::DeferredRigid),"approved source cannot skip physically required attachment prefix");
        else {
            check(invalid.beginPass(ImpostorGenerationCapturePass::DeferredSimple),"attachment prefix malformed-phase fixture opens");
            SimpleAttachment face; const auto draw=face.draw();
            if(mode==1) check(!invalid.endPass(0),"zero observed SIMPLE draws cannot certify an attached root");
            else if(mode==2) check(invalid.simpleAttachmentDraw(selected.cookie,1,simpleAttachmentCookie,draw,face.matrices,face.state)&&!invalid.endPass(2),
                "executed attachment draw absent from owned packet count poisons complete source");
            else if(mode==3) check(invalid.simpleAttachmentDraw(selected.cookie,1,simpleAttachmentCookie,draw,face.matrices,face.state)&&invalid.endPass(1)&&
                !invalid.beginPass(ImpostorGenerationCapturePass::DeferredSimple),"source attachment prefix cannot run twice");
            else check(!invalid.deferredDraw(selected.cookie,1,Body{}.draw(),Body{}.matrices),"body shader cannot masquerade as static SIMPLE source prefix");
        }
        check(!invalid.finish(selected.identity,selected.cookie,observed),"missing/duplicated/misreported prefix cannot finish whole-avatar source");
        noOutput(invalid,"failed source prefix cannot return body-only attachment subset");
    }
    for(unsigned mode=0;mode<15;++mode) {
        ImpostorGenerationCapture invalid; openSimple(invalid,selected);
        check(invalid.beginPass(ImpostorGenerationCapturePass::DeferredSimple),"malformed actual attachment draw fixture opens source prefix");
        SimpleAttachment face; auto draw=face.draw(); auto cookie=selected.cookie; auto owner=simpleAttachmentCookie; Id physicalSerial=1;
        switch(mode) {
        case 0: ++owner; break;
        case 1: ++cookie; break;
        case 2: physicalSerial=2; break;
        case 3: face.state.scope=AvatarDrawScope::MainOpaque; break;
        case 4: face.state.depthTest=false; break;
        case 5: face.state.depthWrite=false; break;
        case 6: face.state.blendEnabled=true; face.state.blends[0].enabled=true; break;
        case 7: face.state.colorWriteMasks[1]=7; break;
        case 8: face.state.textureSwizzle[0]=6404; break;
        case 9: draw.skinned=true; break;
        case 10: face.matrices.skin.joints.push_back({{1,0,0,0,0,1,0,0,0,0,1,0}}); break;
        case 11: face.vertices[0].normal={{0,0,0}}; break;
        case 12: face.matrices.modelViewProjection[0]=std::numeric_limits<float>::quiet_NaN(); break;
        case 13: draw.texture=nullptr; break;
        default: face.state.depthFunction=0x0201; break;
        }
        check(!invalid.simpleAttachmentDraw(cookie,physicalSerial,owner,draw,face.matrices,face.state)&&invalid.stats().failed,
            "foreign lifetime/root/serial/shader/state/skinning/normal/source transform cannot enter SIMPLE source ownership");
        check(!invalid.finish(selected.identity,selected.cookie,observed),"rejected attachment draw poisons whole native generation census");
        noOutput(invalid,"unsupported physical attachment never silently publishes remaining supported avatar");
    }
    ImpostorGenerationCapture bounded; openSimple(bounded,selected);
    check(bounded.beginPass(ImpostorGenerationCapturePass::DeferredSimple),"attachment draw quota fixture opens");
    SimpleAttachment face; const auto draw=face.draw();
    for(Id i=1;i<=8;++i) check(bounded.simpleAttachmentDraw(selected.cookie,i,simpleAttachmentCookie,draw,face.matrices,face.state),
        "bounded one-root native prefix retains each of eight physical simple draws");
    check(!bounded.simpleAttachmentDraw(selected.cookie,9,simpleAttachmentCookie,draw,face.matrices,face.state)&&bounded.stats().simpleAttachmentDraws==8,
        "ninth native simple source draw refuses instead of truncating whole-avatar capture"); bounded.cancel();

    ImpostorGenerationCaptureLimits limits; limits.maxTextureBytes=4; limits.maxOwnedSourceBytes=16384;
    ImpostorGenerationCapture reserved; openSimple(reserved,selected,limits);
    check(reserved.beginPass(ImpostorGenerationCapturePass::DeferredSimple)&&reserved.reserveReadback(4,4096)&&
        reserved.simpleAttachmentDraw(selected.cookie,1,simpleAttachmentCookie,draw,face.matrices,face.state)&&
        reserved.stats().frameTextureBytes==4&&reserved.stats().textureBytes==4,
        "source attachment shares existing material/source pre-readback credit without double charging");
    const auto sourceCharge=reserved.stats().frameSourceBytes; reserved.cancel();
    check(reserved.remainingMaterialBytes()==0&&reserved.stats().frameSourceBytes==sourceCharge&&sourceCharge>=4096,
        "attachment source cancellation cannot refund actual early-frame material or logical-source reservations");
    selected=nextTicket(registry,selected);
    check(reserved.begin(selected.identity,selected.cookie,selected.stamp,extent,simpleFlags())&&
        reserved.beginPass(ImpostorGenerationCapturePass::DeferredSimple)&&!reserved.reserveReadback(1,1)&&reserved.stats().physicalDraws==0,
        "later same-frame source generation refuses exhausted attachment readback before any material or physical packet copy");
    noOutput(reserved,"spent attachment source quota exposes no prior successful generation");
}

static ImpostorGenerationCensus emptyPostCensus(bool blended=true)
{
    auto result=census(blended); result.postDeferredEyeDraws=result.postDeferredRepeatEyeDraws=0; return result;
}
static void witnessedEmptyPostContracts()
{
    using Pass=ImpostorGenerationCapturePass;
    NativeImpostorRegistry registry; auto selected=ticket(registry);
    ImpostorGenerationCapture capture; open(capture,selected);
    (void)deferred(capture,selected);
    const auto before=capture.stats(); const auto epoch=capture.sourceEpoch();
    check(capture.beginPass(Pass::Post0,nullptr,true)&&capture.endPass(0)&&
        capture.beginPass(Pass::Post1,nullptr,true)&&capture.endPass(0),
        "both corrected source post boundaries are separately witnessed empty in the original five-phase order");
    const auto after=capture.stats();
    check(after.physicalDraws==before.physicalDraws&&after.vertices==before.vertices&&after.indices==before.indices&&
        after.textureBytes==before.textureBytes&&after.ownedSourceBytes==before.ownedSourceBytes&&
        after.frameTextureBytes==before.frameTextureBytes&&after.frameSourceBytes==before.frameSourceBytes&&
        after.ownedShadowSourceBytes==0&&after.frameShadowSourceBytes==0&&
        after.postDraws==std::array<std::size_t,2>{{0,0}}&&!capture.hasSourceShadowBank(),
        "declared no-op pair owns no physical eyes, material/probe/shadow inputs and charges no readback/source budget");
    check(capture.finish(selected.identity,selected.cookie,emptyPostCensus())&&capture.ready(),
        "complete deferred source and exact zero-post census finalize only after both actual empty boundaries");
    ImpostorGenerationSource result; ImpostorCacheStamp stamp;
    check(capture.take(result,stamp)&&result.valid()&&!result.hasAvatarPost&&stamp==selected.stamp&&
        sameImpostorIdentity(result.identity,selected.identity)&&result.avatar.identity().frame==frame&&
        result.avatar.identity().epoch==epoch&&result.avatar.draws().size()==6&&
        result.census.postDeferredEyeDraws==0&&result.census.postDeferredRepeatEyeDraws==0,
        "corrected source preserves every deferred/transparent draw and exact source lineage without fabricated post content");
    ++completed;
    for(const auto& phase:result.avatarPost)
        check(!phase.avatar.ready()&&phase.avatar.geometry().vertices().empty()&&phase.avatar.geometry().indices().empty()&&
            phase.avatar.geometry().draws().empty()&&phase.avatar.geometry().textures().empty()&&phase.avatar.states().empty()&&
            phase.view.width==0&&phase.view.height==0&&phase.view.matrices.empty()&&
            !phase.hasAtmosphere&&!phase.hasPbr&&!phase.hasSpatialProbes&&!phase.directionalShadowPermutation&&
            !phase.shadows&&!phase.shadowCasters&&phase.shadowBankLease.empty()&&!phase.contact.enabled&&
            phase.pbr.frame==0&&phase.shadowParameters.identity.frame==0,
            "each omitted post packet stays default-empty, including geometry/matrices and all light/contact/probe/bank ownership");
    std::uint64_t emptyBytes=0;
    check(impostorCacheSourceBytes(result,emptyBytes)&&emptyBytes>0&&capture.stats().ownedSourceBytes==0,
        "no-op completion remains cache-budget admissible and take releases only the retained owned source");

    // The old calling convention still admits its complete nonempty pair.
    selected=nextTicket(registry,selected);
    check(capture.begin(selected.identity,selected.cookie,selected.stamp,extent),
        "begin after taken no-op generation resets both per-phase declarations");
    allPasses(capture,selected);
    check(capture.finish(selected.identity,selected.cookie,census()),
        "default legacy post callers remain strict and complete after a prior no-op pair");
    auto legacy=take(capture,selected); auto stripped=legacy;
    stripped.hasAvatarPost=false; stripped.avatarPost={}; stripped.census.postDeferredEyeDraws=0;
    stripped.census.postDeferredRepeatEyeDraws=0;
    std::uint64_t legacyBytes=0,strippedBytes=0;
    check(stripped.valid()&&impostorCacheSourceBytes(legacy,legacyBytes)&&
        impostorCacheSourceBytes(stripped,strippedBytes)&&strippedBytes==emptyBytes&&legacyBytes>emptyBytes,
        "logical snapshot bytes equal exactly the same deferred source with no post payload, and remain below legacy eye payload");

    // Failed/cancelled declarations cannot leak into a later valid attempt.
    for(unsigned reset=0;reset<2;++reset) {
        ImpostorGenerationCapture fresh; open(fresh,selected); (void)deferred(fresh,selected,false);
        check(fresh.beginPass(Pass::Post0,nullptr,true),"reset fixture witnesses only its actual first empty post boundary");
        fresh.cancel("test-empty-post-cancel");
        const auto next=nextTicket(registry,selected);
        if(reset) {
            fresh.disarm(); check(fresh.arm(frame+1,backend),"disarm and newer arm reset empty-post policy without reusing frame");
        }
        check(fresh.begin(next.identity,next.cookie,next.stamp,extent),"cancelled empty policy does not survive the next begin");
        allPasses(fresh,next,false);
        check(fresh.finish(next.identity,next.cookie,census(false))&&fresh.ready(),
            "legacy nonempty pair remains admissible after cancel/disarm of an incomplete no-op pair");
        fresh.cancel(); selected=next;
    }

    for(unsigned mode=0;mode<18;++mode) {
        ImpostorGenerationCapture invalid; open(invalid,selected);
        const auto serial=deferred(invalid,selected); auto inputs=classicPostInputs();
        const auto baseline=invalid.stats();
        if(mode==0) {
            check(invalid.beginPass(Pass::Post0,nullptr,true)&&invalid.endPass(0)&&
                !invalid.beginPass(Pass::Post1,&inputs),"empty first post cannot mix with legacy second post inputs");
        } else if(mode==1) {
            (void)postPhase(invalid,selected,Pass::Post0,serial);
            check(!invalid.beginPass(Pass::Post1,nullptr,true),"legacy first post cannot mix with declared-empty second post");
        } else if(mode==2) {
            check(!invalid.beginPass(Pass::Post1,nullptr,true),"declared-empty second post cannot skip its first physical boundary");
        } else if(mode==3) {
            check(!invalid.finish(selected.identity,selected.cookie,emptyPostCensus()),
                "unobserved post pair never becomes implicitly empty at finish");
        } else if(mode==4) {
            check(invalid.beginPass(Pass::Post0,nullptr,true)&&invalid.endPass(0)&&
                !invalid.finish(selected.identity,selected.cookie,emptyPostCensus()),"one empty boundary never substitutes for the complete pair");
        } else if(mode==5) {
            check(!invalid.beginPass(Pass::Post0,&inputs,true),"declared-empty pass must not retain even otherwise valid post lighting input");
        } else if(mode==6) {
            check(!invalid.beginPass(Pass::Post0),"old default call with no post input is still rejected rather than silently becoming empty");
        } else if(mode==7) {
            check(invalid.beginPass(Pass::Post0,&inputs)&&!invalid.endPass(0),
                "old default nonempty post still requires actual physical eye draws");
        } else if(mode==8 || mode==9 || mode==10 || mode==11) {
            check(invalid.beginPass(Pass::Post0,nullptr,true),"unexpected-draw fixture opens its explicitly empty source phase");
            if(mode==8) {
                Eye eye; const auto draw=eye.draw(); check(!invalid.postDraw(selected.cookie,serial,draw,eye.matrices),
                    "real post-eye draw in a declared-empty phase fails before retaining any eye source");
            } else if(mode==9) {
                Body body; const auto draw=body.draw(); check(!invalid.deferredDraw(selected.cookie,serial,draw,body.matrices),
                    "a deferred shader draw cannot hide inside a declared-empty post phase");
            } else if(mode==10) {
                invalid.rejectDraw(selected.cookie,serial,"unexpected-physical-post-draw");
                check(invalid.stats().failed,"unsupported physical draw still poisons declared-empty source phase");
            } else check(!invalid.endPass(1),"nonzero external physical count contradicts a declared-empty pass");
            check(invalid.stats().frameSourceBytes==baseline.frameSourceBytes&&
                invalid.stats().frameTextureBytes==baseline.frameTextureBytes&&invalid.stats().postDraws[0]==0,
                "unexpected empty-phase geometry refuses without source/material copy or post payload credit");
        } else if(mode==12) {
            check(invalid.beginPass(Pass::Post0,nullptr,true)&&!invalid.reserveReadback(1,1)&&
                invalid.stats().frameTextureBytes==baseline.frameTextureBytes&&invalid.stats().frameSourceBytes==baseline.frameSourceBytes,
                "declared-empty post cannot reserve speculative surface readback bytes");
        } else if(mode==13) {
            check(invalid.beginPass(Pass::Post0,nullptr,true)&&invalid.endPass(0)&&!invalid.reservePostInputReadback(1,1)&&
                invalid.stats().frameTextureBytes==baseline.frameTextureBytes&&invalid.stats().frameSourceBytes==baseline.frameSourceBytes,
                "declared-empty pair cannot reserve probe/light inputs at its second boundary");
        } else if(mode==14) {
            check(invalid.reservePostInputReadback(1,1)&&!invalid.beginPass(Pass::Post0,nullptr,true)&&
                invalid.stats().frameTextureBytes==baseline.frameTextureBytes+1&&
                invalid.stats().frameSourceBytes==baseline.frameSourceBytes+1,
                "already reserved post readback cannot be relabeled empty or refunded by an empty declaration");
        } else if(mode==15) {
            check(invalid.beginPass(Pass::Post0,nullptr,true)&&invalid.endPass(0)&&
                !invalid.beginPass(Pass::Post0,nullptr,true),"duplicate empty first phase cannot satisfy second boundary");
        } else if(mode==16) {
            check(invalid.beginPass(Pass::Post0,nullptr,true)&&invalid.endPass(0)&&
                invalid.beginPass(Pass::Post1,nullptr,true)&&invalid.endPass(0)&&
                !invalid.finish(selected.identity,selected.cookie,census()),
                "declared-empty pair cannot certify a census claiming omitted physical eyes");
        } else {
            check(invalid.beginPass(Pass::Post0,nullptr,true)&&invalid.endPass(0)&&
                invalid.beginPass(Pass::Post1,nullptr,true)&&!invalid.endPass(2),
                "second declared-empty phase also requires exact independently reported zero physical draws");
        }
        if(invalid.active()) check(!invalid.finish(selected.identity,selected.cookie,emptyPostCensus()),
            "every malformed, mixed, missing or unwitnessed empty policy fails complete-source publication");
        noOutput(invalid,"invalid empty-post observation cannot publish a partial or previously accepted avatar source");
    }
    for(Pass phase:{Pass::DeferredRigid,Pass::DeferredBody,Pass::DeferredNoop}) {
        ImpostorGenerationCapture invalid; open(invalid,selected);
        if(phase!=Pass::DeferredRigid) check(invalid.beginPass(Pass::DeferredRigid)&&invalid.endPass(0),
            "nonpost empty-flag fixture witnesses preceding rigid boundary");
        if(phase==Pass::DeferredNoop) check(invalid.beginPass(Pass::DeferredBody)&&invalid.endPass(0),
            "nonpost empty-flag fixture witnesses preceding body boundary");
        check(!invalid.beginPass(phase,nullptr,true)&&invalid.stats().failed,
            "witnessedEmptyPost flag is forbidden on every original deferred phase");
        noOutput(invalid,"nonpost route cannot use the new declaration to weaken source completeness");
    }
    ImpostorGenerationCapture simpleFlag; openSimple(simpleFlag,selected);
    check(!simpleFlag.beginPass(Pass::DeferredSimple,nullptr,true)&&simpleFlag.stats().failed,
        "optional attachment prefix also forbids the post-only empty declaration");
    noOutput(simpleFlag,"empty post declaration cannot omit required approved attachment source");
    ImpostorGenerationCapture skippedNoop; open(skippedNoop,selected);
    check(skippedNoop.beginPass(Pass::DeferredRigid)&&skippedNoop.endPass(0)&&
        skippedNoop.beginPass(Pass::DeferredBody)&&skippedNoop.endPass(0)&&
        !skippedNoop.beginPass(Pass::Post0,nullptr,true),
        "new empty post policy still requires the independently witnessed DeferredNoop boundary");
    noOutput(skippedNoop,"missing old source phase cannot be inferred by an empty post declaration");
    ImpostorGenerationCapture missingBody; open(missingBody,selected);
    check(missingBody.beginPass(Pass::DeferredRigid)&&missingBody.endPass(0)&&
        missingBody.beginPass(Pass::DeferredBody)&&missingBody.endPass(0)&&
        missingBody.beginPass(Pass::DeferredNoop)&&missingBody.endPass(0)&&
        missingBody.beginPass(Pass::Post0,nullptr,true)&&missingBody.endPass(0)&&
        missingBody.beginPass(Pass::Post1,nullptr,true)&&missingBody.endPass(0),
        "missing-body negative witnesses every phase but owns no ordinary deferred geometry");
    ImpostorGenerationCensus empty; empty.complete=true;
    check(!missingBody.finish(selected.identity,selected.cookie,empty),
        "empty post support never weakens required complete nonempty opaque avatar source admission");
    noOutput(missingBody,"all-empty phase census cannot fabricate a native cache source");
}

static constexpr std::uintptr_t secondSimpleAttachmentCookie=883;
static ImpostorGenerationCaptureFlags pairedSimpleFlags()
{
    ImpostorGenerationCaptureFlags flags; flags.attachmentDraws=2;
    flags.approvedSimpleAttachmentCookies={{simpleAttachmentCookie,secondSimpleAttachmentCookie}};
    return flags;
}
static ImpostorGenerationCensus approvedSimplePasses(ImpostorGenerationCapture& capture,const Ticket& selected,
    const std::vector<std::uintptr_t>& owners,bool emptyPosts=false,bool triangularPrim=false)
{
    using Pass=ImpostorGenerationCapturePass;
    check(capture.beginPass(Pass::DeferredSimple),"approved roots share one chronological SIMPLE prefix before rigid/body");
    Id serial=1;
    for(auto owner:owners) {
        // Author material by physical serial, independently of owner labels,
        // so a second collector can prove those labels do not alter payload.
        SimpleAttachment face; face.image.resource=serial%2?2802:2801;
        face.image.mips[0].bytes[0]=serial%2?73:37;
        face.matrices.modelViewProjection[3]=.01f*static_cast<float>(serial);
        auto draw=face.draw(2900+serial);
        if(triangularPrim && owner==simpleAttachmentCookie) { draw.vertexCount=3; draw.indexCount=3; }
        check(capture.simpleAttachmentDraw(selected.cookie,serial++,owner,draw,face.matrices,face.state),
            "each physical SIMPLE packet belongs to one exact approved root independent of approved-list draw order");
        face.vertices[0].position[0]=99; face.image.mips[0].bytes[0]=0;
        face.matrices.modelViewProjection[3]=99; face.state.colorWriteMasks[0]=0;
    }
    check(capture.endPass(owners.size()),"shared prefix independently closes its exact physical draw count");
    serial=deferred(capture,selected,false,false,serial);
    if(emptyPosts) {
        check(capture.beginPass(Pass::Post0,nullptr,true)&&capture.endPass(0)&&
            capture.beginPass(Pass::Post1,nullptr,true)&&capture.endPass(0),
            "two approved roots preserve explicit separately witnessed empty post policy");
    } else {
        serial=postPhase(capture,selected,Pass::Post0,serial);
        (void)postPhase(capture,selected,Pass::Post1,serial);
    }
    auto observed=emptyPosts?emptyPostCensus(false):census(false);
    observed.simpleAttachmentDraws=owners.size(); return observed;
}
static void twoSimpleAttachmentContracts()
{
    using Pass=ImpostorGenerationCapturePass;
    const auto paired=pairedSimpleFlags();
    check(ImpostorGenerationCaptureFlags{}.valid()&&ImpostorGenerationCaptureFlags{}.approvedSimpleAttachmentCount()==0&&
        simpleFlags().valid()&&simpleFlags().approvedSimpleAttachmentCount()==1&&paired.valid()&&paired.approvedSimpleAttachmentCount()==2,
        "zero/single/two approved roots retain a canonical nonzero prefix and exact conservative attachment count");
    NativeImpostorRegistry registry; auto selected=ticket(registry);
    ImpostorGenerationCapture capture;
    check(capture.arm(frame,backend)&&capture.begin(selected.identity,selected.cookie,selected.stamp,extent,paired),
        "two unique certified root cookies open one complete bounded avatar source attempt");
    const auto observed=approvedSimplePasses(capture,selected,
        {secondSimpleAttachmentCookie,simpleAttachmentCookie,secondSimpleAttachmentCookie});
    check(capture.finish(selected.identity,selected.cookie,observed),
        "interleaved B/A/B physical draws certify both roots without changing source phase chronology");
    const auto result=take(capture,selected);
    const auto& simple=result.simpleAttachment;
    check(simple.draws().size()==3&&simple.textures().size()==2&&result.census.simpleAttachmentDraws==3&&
        capture.stats().simpleAttachmentDraws==3&&capture.stats().physicalDraws==10&&
        simple.draws()[0].resource==2901&&simple.draws()[1].resource==2902&&simple.draws()[2].resource==2903&&
        simple.textures()[simple.draws()[0].textureIndex].resource==2802&&
        simple.textures()[simple.draws()[1].textureIndex].resource==2801&&
        simple.textures()[simple.draws()[2].textureIndex].resource==2802&&
        simple.textures()[simple.draws()[0].textureIndex].mips[0].bytes[0]==73&&
        simple.textures()[simple.draws()[1].textureIndex].mips[0].bytes[0]==37&&
        result.simpleAttachmentView.matrices[1].modelViewProjection[3]==.02f&&
        result.simpleAttachmentStates[0].colorWriteMasks[0]==15&&simple.vertices()[0].position[0]==-1,
        "two-root packet keeps original physical order and owned per-root geometry/material/state without introducing root fields into native payload");
    std::uint64_t resultBytes=0;
    check(impostorCacheSourceBytes(result,resultBytes)&&resultBytes>0,
        "two-root source uses the unchanged ordinary geometry/material/state byte counter");

    // Re-approve the very same physical packets as one root: only viewer owner
    // context changes, so the immutable native packet and byte budget must not.
    ImpostorGenerationCapture samePayload; openSimple(samePayload,selected);
    const auto oneObserved=approvedSimplePasses(samePayload,selected,
        {simpleAttachmentCookie,simpleAttachmentCookie,simpleAttachmentCookie});
    check(samePayload.finish(selected.identity,selected.cookie,oneObserved),
        "single approved root still owns multiple complete physical SIMPLE draws under the original contract");
    ImpostorGenerationSource oneResult;
    check(samePayload.take(oneResult)&&oneResult.valid()&&oneResult.simpleAttachment.draws().size()==3,
        "single-root API-compatible source remains independently cache-admissible");
    std::uint64_t oneBytes=0;
    check(impostorCacheSourceBytes(oneResult,oneBytes)&&oneBytes==resultBytes&&
        oneResult.simpleAttachment.indices()==simple.indices()&&
        oneResult.simpleAttachment.vertices().size()==simple.vertices().size()&&
        oneResult.simpleAttachment.textures().size()==simple.textures().size(),
        "identical physical payload under one-root and two-root approval has exactly the same source byte reservation and geometry tape");
    for(std::size_t at=0;at<simple.textures().size();++at)
        check(sameAvatarTexture(simple.textures()[at],oneResult.simpleAttachment.textures()[at]),
            "root approval context never changes exact owned material bytes or sampler identity");
    for(std::size_t at=0;at<simple.vertices().size();++at) {
        const auto& a=simple.vertices()[at]; const auto& b=oneResult.simpleAttachment.vertices()[at];
        check(a.position==b.position&&a.normal==b.normal&&a.uv==b.uv&&a.color==b.color&&a.weights==b.weights,
            "root approval context never changes copied vertex attributes");
    }
    for(std::size_t at=0;at<simple.draws().size();++at) {
        const auto& a=simple.draws()[at]; const auto& b=oneResult.simpleAttachment.draws()[at];
        check(a.resource==b.resource&&a.revision==b.revision&&a.firstVertex==b.firstVertex&&a.vertexCount==b.vertexCount&&
            a.firstIndex==b.firstIndex&&a.indexCount==b.indexCount&&a.textureIndex==b.textureIndex&&a.model==b.model&&
            a.textureMatrix==b.textureMatrix&&a.alphaCutoff==b.alphaCutoff&&a.skinned==b.skinned&&
            result.simpleAttachmentView.matrices[at].modelViewProjection==oneResult.simpleAttachmentView.matrices[at].modelViewProjection&&
            sameAvatarDrawState(result.simpleAttachmentStates[at],oneResult.simpleAttachmentStates[at]),
            "root ownership is checked without changing physical ranges, effective source transform or state");
    }

    // A new attempt after take cannot borrow the previously observed B draw.
    selected=nextTicket(registry,selected);
    check(capture.begin(selected.identity,selected.cookie,selected.stamp,extent,paired),
        "taken two-root source resets its root ownership evidence at the next attempt");
    const auto missingAfterTake=approvedSimplePasses(capture,selected,{simpleAttachmentCookie,simpleAttachmentCookie},true);
    check(!capture.finish(selected.identity,selected.cookie,missingAfterTake)&&
        capture.diagnostic()=="generation-finish-before-all-approved-simple-roots",
        "two A draws cannot substitute the missing B root even after a previous complete B/A/B source was taken");
    noOutput(capture,"missing root cannot publish a numerically complete total draw census");

    for(unsigned mode=0;mode<9;++mode) {
        auto flags=paired;
        if(mode==0) flags.approvedSimpleAttachmentCookies[1]=flags.approvedSimpleAttachmentCookies[0];
        else if(mode==1) { flags.approvedSimpleAttachmentCookies[0]=0; flags.attachmentDraws=1; }
        else if(mode==2) flags.attachmentDraws=0;
        else if(mode==3) flags.attachmentDraws=1;
        else if(mode==4) flags.attachmentDraws=3;
        else if(mode==5) flags.approvedSimpleAttachmentCookies={};
        else if(mode==6) flags.approvedSimpleAttachmentCookies[1]=0;
        else if(mode==7) { flags.approvedSimpleAttachmentCookies={{0,secondSimpleAttachmentCookie}}; flags.attachmentDraws=0; }
        else flags.unsupportedDraws=1;
        ImpostorGenerationCapture invalid;
        check(!flags.valid()&&invalid.arm(frame,backend)&&
            !invalid.begin(selected.identity,selected.cookie,selected.stamp,extent,flags)&&invalid.stats().failed&&
            invalid.stats().physicalDraws==0&&invalid.stats().frameTextureBytes==0&&invalid.stats().frameSourceBytes==0,
            "duplicate/hole/third-root/count-mismatch/unsupported approval rejects before any source ownership or budget charge");
        noOutput(invalid,"invalid approved-root set never publishes a supported subset");
    }
    for(std::uintptr_t owner:{std::uintptr_t(0),std::uintptr_t(999)}) {
        ImpostorGenerationCapture foreign;
        check(foreign.arm(frame,backend)&&foreign.begin(selected.identity,selected.cookie,selected.stamp,extent,paired)&&
            foreign.beginPass(Pass::DeferredSimple),"foreign-root fixture opens only its certified two-root prefix");
        SimpleAttachment face; const auto draw=face.draw();
        check(!foreign.simpleAttachmentDraw(selected.cookie,1,owner,draw,face.matrices,face.state)&&
            foreign.stats().simpleAttachmentDraws==0&&foreign.stats().frameTextureBytes==0&&foreign.stats().frameSourceBytes==0,
            "zero or foreign third root cannot consume geometry/material ownership under a valid two-root ticket");
        noOutput(foreign,"foreign root poisons complete source rather than being silently omitted");
    }
    for(bool emptyPosts:{false,true}) for(std::uintptr_t owner:{simpleAttachmentCookie,secondSimpleAttachmentCookie}) {
        ImpostorGenerationCapture missing;
        check(missing.arm(frame,backend)&&missing.begin(selected.identity,selected.cookie,selected.stamp,extent,paired),
            "missing-root fixture begins a fresh exact two-root source ticket");
        const auto incomplete=approvedSimplePasses(missing,selected,{owner,owner},emptyPosts);
        check(!missing.finish(selected.identity,selected.cookie,incomplete)&&
            missing.diagnostic()=="generation-finish-before-all-approved-simple-roots",
            "each approved root independently requires an owned draw with either strict legacy or explicit empty posts");
        noOutput(missing,"complete aggregate draw count cannot hide either missing approved root");
    }
    // The successful two-root empty-post route must retain the existing default
    // no-post packet semantics, not manufacture unused lighting dependencies.
    ImpostorGenerationCapture noPosts;
    check(noPosts.arm(frame,backend)&&noPosts.begin(selected.identity,selected.cookie,selected.stamp,extent,paired),
        "two-root source also opens the corrected no-eye-post route");
    const auto emptyObserved=approvedSimplePasses(noPosts,selected,{simpleAttachmentCookie,secondSimpleAttachmentCookie},true);
    check(noPosts.finish(selected.identity,selected.cookie,emptyObserved),"both approved roots and declared empty posts complete together");
    ImpostorGenerationSource emptyResult;
    check(noPosts.take(emptyResult)&&emptyResult.valid()&&!emptyResult.hasAvatarPost&&emptyResult.simpleAttachment.draws().size()==2&&
        emptyResult.avatarPost[0].avatar.geometry().draws().empty()&&emptyResult.avatarPost[1].avatar.geometry().draws().empty(),
        "two roots do not weaken the previously corrected default-empty source post contract");

    for(unsigned reset=0;reset<2;++reset) {
        ImpostorGenerationCapture restarted;
        check(restarted.arm(frame,backend)&&restarted.begin(selected.identity,selected.cookie,selected.stamp,extent,paired)&&
            restarted.beginPass(Pass::DeferredSimple),"root-evidence reset fixture begins its first physical prefix");
        SimpleAttachment face; const auto draw=face.draw();
        check(restarted.simpleAttachmentDraw(selected.cookie,1,simpleAttachmentCookie,draw,face.matrices,face.state),
            "first interrupted attempt owns only root A");
        const auto spent=restarted.stats().frameTextureBytes;
        restarted.cancel("two-root-test-interrupted"); const auto next=nextTicket(registry,selected);
        if(reset) { restarted.disarm(); check(restarted.arm(frame+1,backend),"new arm after disarm resets per-root source evidence"); }
        else check(restarted.stats().frameTextureBytes==spent,"cancel keeps previously spent frame material quota while dropping root-seen ownership");
        check(restarted.begin(next.identity,next.cookie,next.stamp,extent,paired),"new attempt restores only its explicitly reapproved roots");
        const auto onlyB=approvedSimplePasses(restarted,next,{secondSimpleAttachmentCookie},true);
        check(!restarted.finish(next.identity,next.cookie,onlyB)&&restarted.diagnostic()=="generation-finish-before-all-approved-simple-roots",
            "cancel/disarm reset prevents an old A draw completing a later B-only source");
        noOutput(restarted,"interrupted root ownership never survives a new source attempt"); selected=next;
    }
    ImpostorGenerationCapture capped;
    check(capped.arm(frame,backend)&&capped.begin(selected.identity,selected.cookie,selected.stamp,extent,paired)&&
        capped.beginPass(Pass::DeferredSimple),"shared draw-cap fixture opens both approved roots");
    SimpleAttachment face; const auto draw=face.draw();
    for(Id serial=1;serial<=8;++serial)
        check(capped.simpleAttachmentDraw(selected.cookie,serial,serial%2?simpleAttachmentCookie:secondSimpleAttachmentCookie,
            draw,face.matrices,face.state),"two roots share the same original eight total physical SIMPLE draw slots");
    const auto capStats=capped.stats();
    check(!capped.simpleAttachmentDraw(selected.cookie,9,simpleAttachmentCookie,draw,face.matrices,face.state)&&
        capped.stats().simpleAttachmentDraws==8&&capped.stats().frameTextureBytes==capStats.frameTextureBytes&&
        capped.stats().frameSourceBytes==capStats.frameSourceBytes,
        "ninth combined draw fails before new ownership or charge; two roots do not double any native source budget");
    noOutput(capped,"draw cap refuses instead of truncating either approved root");

    ImpostorGenerationCaptureLimits materialLimit; materialLimit.maxTextureBytes=8;
    ImpostorGenerationCapture materialBound;
    check(materialBound.arm(frame,backend,materialLimit)&&
        materialBound.begin(selected.identity,selected.cookie,selected.stamp,extent,paired)&&
        materialBound.beginPass(Pass::DeferredSimple)&&
        materialBound.simpleAttachmentDraw(selected.cookie,1,simpleAttachmentCookie,draw,face.matrices,face.state)&&
        materialBound.simpleAttachmentDraw(selected.cookie,2,secondSimpleAttachmentCookie,draw,face.matrices,face.state)&&
        materialBound.stats().frameTextureBytes==8&&materialBound.remainingMaterialBytes()==0,
        "both roots consume the same cumulative material-byte quota rather than receiving per-root limits");
    const auto materialStats=materialBound.stats();
    check(!materialBound.simpleAttachmentDraw(selected.cookie,3,secondSimpleAttachmentCookie,draw,face.matrices,face.state)&&
        materialBound.stats().simpleAttachmentDraws==2&&materialBound.stats().frameTextureBytes==8&&
        materialBound.stats().frameSourceBytes==materialStats.frameSourceBytes,
        "third source material refuses before ownership/charge once the combined two-root quota is exhausted");
    noOutput(materialBound,"two approved roots cannot bypass the original source material budget");
}

static void simpleAttachmentMeshCensusContracts()
{
    using Pass=ImpostorGenerationCapturePass;
    const auto takeOwned=[](ImpostorGenerationCapture& owner,const Ticket& key) {
        const auto epoch=owner.sourceEpoch(); ImpostorGenerationSource value; ImpostorCacheStamp stamp;
        check(owner.take(value,stamp)&&value.valid()&&stamp==key.stamp&&sameImpostorIdentity(value.identity,key.identity),
            "mesh census source is independently valid and retains its exact external generation stamp");
        check(value.avatar.identity().frame==owner.frame()&&value.avatar.identity().epoch==epoch&&
            value.simpleAttachment.identity().epoch==epoch&&!value.hasAvatarPost&&
            value.avatarPost[0].avatar.geometry().draws().empty()&&value.avatarPost[1].avatar.geometry().draws().empty()&&
            !owner.active()&&!owner.ready(),
            "derived mesh census survives take once with exact deferred/SIMPLE epoch and current empty post pair");
        ++completed; return value;
    };
    NativeImpostorRegistry registry; auto selected=ticket(registry);
    auto flags=pairedSimpleFlags(); flags.approvedSimpleAttachmentMeshRoots={{false,true}};
    ImpostorGenerationCapture capture;
    check(flags.valid()&&capture.arm(frame,backend)&&
        capture.begin(selected.identity,selected.cookie,selected.stamp,extent,flags),
        "mixed prim and mesh root admission freezes canonical owner-aligned flags");
    // The caller's mutable approval is no longer an input after begin(). The
    // helper likewise destroys/mutates each physical geometry/image/pose.
    flags.approvedSimpleAttachmentMeshRoots={{true,false}};
    flags.approvedSimpleAttachmentCookies={}; flags.attachmentDraws=0;
    auto observed=approvedSimplePasses(capture,selected,
        {secondSimpleAttachmentCookie,simpleAttachmentCookie,secondSimpleAttachmentCookie},true,true);
    observed.simpleAttachmentMeshRoots=observed.simpleAttachmentMeshDraws=
        observed.simpleAttachmentMeshVertices=observed.simpleAttachmentMeshIndices=
            (std::numeric_limits<std::size_t>::max)();
    check(capture.finish(selected.identity,selected.cookie,observed),
        "external mesh labels cannot replace successfully owned physical source classification");
    const auto mixed=takeOwned(capture,selected);
    check(mixed.valid()&&mixed.simpleAttachmentMeshDrawMask==5&&
        mixed.census.simpleAttachmentMeshRoots==1&&mixed.census.simpleAttachmentMeshDraws==2&&
        mixed.census.simpleAttachmentMeshVertices==8&&mixed.census.simpleAttachmentMeshIndices==12,
        "split mesh root B in B-A-B physical order owns bits0/2 and exact native snapshot vertex/index subtotals");
    check(mixed.census.simpleAttachmentDraws==3&&capture.stats().simpleAttachmentDraws==3&&
        capture.stats().physicalDraws==6&&!mixed.hasAvatarPost&&
        mixed.simpleAttachment.draws()[0].resource==2901&&mixed.simpleAttachment.draws()[1].resource==2902&&
        mixed.simpleAttachment.draws()[2].resource==2903&&
        mixed.simpleAttachment.vertices()[0].position[0]==-1&&
        mixed.simpleAttachment.textures()[mixed.simpleAttachment.draws()[0].textureIndex].mips[0].bytes[0]==73,
        "mesh subsets never double count actual draws or reorder immutable caller-expired source payload");
    std::uint64_t validBytes=0;
    check(impostorCacheSourceBytes(mixed,validBytes)&&validBytes>0,
        "derived mesh metadata remains admissible under the ordinary cache source-byte reservation");
    for(unsigned mutation=0;mutation<13;++mutation) {
        auto malformed=mixed;
        if(mutation==0) malformed.simpleAttachmentMeshDrawMask=0;
        else if(mutation==1) malformed.simpleAttachmentMeshDrawMask|=std::uint32_t(1)<<8;
        else if(mutation==2) malformed.simpleAttachmentMeshDrawMask|=std::uint32_t(1)<<3;
        else if(mutation==3) malformed.simpleAttachmentMeshDrawMask=2;
        else if(mutation==4) ++malformed.census.simpleAttachmentMeshDraws;
        else if(mutation==5) ++malformed.census.simpleAttachmentMeshVertices;
        else if(mutation==6) ++malformed.census.simpleAttachmentMeshIndices;
        else if(mutation==7) malformed.census.simpleAttachmentMeshRoots=0;
        else if(mutation==8) malformed.census.simpleAttachmentMeshRoots=3;
        else if(mutation==9) malformed.simpleAttachmentMeshDrawMask|=2;
        else if(mutation==10) malformed.census.simpleAttachmentMeshVertices=(std::numeric_limits<std::size_t>::max)();
        else if(mutation==11) malformed.census.simpleAttachmentMeshIndices=(std::numeric_limits<std::size_t>::max)();
        else malformed.simpleAttachmentMeshDrawMask=3;
        check(!malformed.valid(),
            "missing/out-of-range/changed physical mesh mask or forged subset/root counts reject before native cache allocation");
    }
    for(unsigned root=0;root<2;++root) {
        auto invalidFlags=root?simpleFlags():ImpostorGenerationCaptureFlags{};
        invalidFlags.approvedSimpleAttachmentMeshRoots[root]=true;
        ImpostorGenerationCapture invalid;
        check(!invalidFlags.valid()&&invalid.arm(frame,backend)&&
            !invalid.begin(selected.identity,selected.cookie,selected.stamp,extent,invalidFlags)&&
            invalid.stats().physicalDraws==0&&invalid.stats().frameSourceBytes==0&&invalid.stats().frameTextureBytes==0,
            "a mesh flag without its matching approved root rejects before source ownership or charge");
        noOutput(invalid,"absent-root mesh admission cannot publish a partial source");
    }
    // All eight actual draw slots remain shared across prim/mesh roots. The
    // mask's highest legal bit is exercised without changing that limit.
    auto both=pairedSimpleFlags(); both.approvedSimpleAttachmentMeshRoots={{true,true}};
    ImpostorGenerationCapture full;
    check(full.arm(frame,backend)&&full.begin(selected.identity,selected.cookie,selected.stamp,extent,both),
        "two mesh roots use the unchanged whole-source draw quota");
    const auto fullObserved=approvedSimplePasses(full,selected,{simpleAttachmentCookie,secondSimpleAttachmentCookie,
        simpleAttachmentCookie,secondSimpleAttachmentCookie,simpleAttachmentCookie,secondSimpleAttachmentCookie,
        simpleAttachmentCookie,secondSimpleAttachmentCookie},true);
    check(full.finish(selected.identity,selected.cookie,fullObserved),"every approved mesh root closes under all eight physical SIMPLE draws");
    const auto fullResult=takeOwned(full,selected);
    check(fullResult.simpleAttachmentMeshDrawMask==255&&fullResult.census.simpleAttachmentMeshRoots==2&&
        fullResult.census.simpleAttachmentMeshDraws==8&&fullResult.census.simpleAttachmentMeshVertices==32&&
        fullResult.census.simpleAttachmentMeshIndices==48&&fullResult.census.simpleAttachmentDraws==8,
        "all legal mask bits and both mesh-root counts derive from owned physical geometry rather than attachment labels");
    for(std::uintptr_t only:{simpleAttachmentCookie,secondSimpleAttachmentCookie}) {
        ImpostorGenerationCapture missing;
        check(missing.arm(frame,backend)&&missing.begin(selected.identity,selected.cookie,selected.stamp,extent,both),
            "missing mesh root fixture begins an independently complete source attempt");
        const auto incomplete=approvedSimplePasses(missing,selected,{only,only},true);
        check(!missing.finish(selected.identity,selected.cookie,incomplete)&&
            missing.diagnostic()=="generation-finish-before-all-approved-simple-roots",
            "two mesh draws for one root cannot substitute the other approved mesh root");
        noOutput(missing,"missing mesh root cannot publish a plausible aggregate mesh census");
    }
    // Reuse after take and after each cancellation boundary must clear mesh
    // admission, while the previously returned immutable source stays intact.
    for(unsigned reset=0;reset<3;++reset) {
        if(reset) {
            selected=nextTicket(registry,selected);
            check(capture.begin(selected.identity,selected.cookie,selected.stamp,extent,both)&&
                capture.beginPass(Pass::DeferredSimple),"interrupted mesh generation begins with fresh frozen flags");
            SimpleAttachment face; const auto draw=face.draw();
            check(capture.simpleAttachmentDraw(selected.cookie,1,simpleAttachmentCookie,draw,face.matrices,face.state),
                "interrupted generation owns an actual mesh draw before its cancellation boundary");
            capture.cancel("mesh-census-reset");
            if(reset==2) {
                capture.disarm();
                check(capture.arm(frame+1,backend),"disarm and rearm discard prior mesh classification authority");
            }
        }
        selected=nextTicket(registry,selected);
        check(capture.begin(selected.identity,selected.cookie,selected.stamp,extent,pairedSimpleFlags()),
            "fresh prim-only admission after take/cancel/disarm carries no previous mesh-root flag");
        auto ordinary=approvedSimplePasses(capture,selected,{simpleAttachmentCookie,secondSimpleAttachmentCookie},true);
        ordinary.simpleAttachmentMeshRoots=2; ordinary.simpleAttachmentMeshDraws=2;
        ordinary.simpleAttachmentMeshVertices=8; ordinary.simpleAttachmentMeshIndices=12;
        check(capture.finish(selected.identity,selected.cookie,ordinary),
            "legacy external census remains compatible while untrusted positive mesh labels are independently ignored");
        const auto result=takeOwned(capture,selected);
        check(!result.simpleAttachmentMeshDrawMask&&!result.census.simpleAttachmentMeshRoots&&
            !result.census.simpleAttachmentMeshDraws&&!result.census.simpleAttachmentMeshVertices&&
            !result.census.simpleAttachmentMeshIndices&&result.census.simpleAttachmentDraws==2&&
            mixed.simpleAttachmentMeshDrawMask==5&&mixed.census.simpleAttachmentMeshDraws==2,
            "ordinary prim sources retain zero mesh defaults and cannot mutate a previously returned source census");
        auto forged=result; forged.census.simpleAttachmentMeshRoots=1;
        check(!forged.valid(),"a zero mesh mask cannot carry a nonzero mesh-root claim");
    }
}

static ImpostorGenerationCensus approvedAlphaMaskPasses(ImpostorGenerationCapture& capture,const Ticket& selected,
    const ImpostorGenerationCaptureFlags& flags,unsigned drawsPerRoot=1)
{
    using Pass=ImpostorGenerationCapturePass;
    Id serial=1; std::size_t total=0,masks=0;
    for(bool mask:{false,true}) {
        bool present=false;
        for(std::size_t root=0;root<flags.approvedSimpleAttachmentCount();++root)
            present|=flags.approvedSimpleAttachmentAlphaMaskRoots[root]==mask;
        if(!present) continue;
        check(capture.beginPass(mask?Pass::DeferredAlphaMask:Pass::DeferredSimple),
            "only an approved explicit family opens its own ordered source prefix");
        std::size_t phaseDraws=0;
        for(std::size_t root=0;root<flags.approvedSimpleAttachmentCount();++root)
            if(flags.approvedSimpleAttachmentAlphaMaskRoots[root]==mask) for(unsigned repeat=0;repeat<drawsPerRoot;++repeat) {
                SimpleAttachment face; auto draw=face.draw(3100+serial);
                draw.alphaCutoff=mask?(repeat%2?1.f:0.f):.75f;
                face.state.minimumAlpha=mask?draw.alphaCutoff:.125f;
                face.image.mips[0].bytes[3]=repeat%2?255:0;
                check(capture.simpleAttachmentDraw(selected.cookie,serial++,flags.approvedSimpleAttachmentCookies[root],
                    draw,face.matrices,face.state),"frozen root family, not cutoff or sampled alpha, owns each physical attachment draw");
                face.image.mips[0].bytes.clear(); face.state.minimumAlpha=.37f;
                draw.alphaCutoff=.88f; face.vertices[0].position[0]=99;
                ++total; ++phaseDraws; masks+=mask;
            }
        check(capture.endPass(phaseDraws),"each nonempty family prefix closes its exact independent physical census");
    }
    serial=deferred(capture,selected,false,false,serial);
    serial=postPhase(capture,selected,Pass::Post0,serial);
    (void)postPhase(capture,selected,Pass::Post1,serial);
    auto observed=census(false); observed.simpleAttachmentDraws=total; observed.alphaMaskAttachmentDraws=masks;
    return observed;
}
static void alphaMaskAttachmentContracts()
{
    using Pass=ImpostorGenerationCapturePass;
    check(static_cast<unsigned>(Pass::DeferredSimple)==5&&static_cast<unsigned>(Pass::DeferredAlphaMask)==6,
        "new MASK capture phase preserves all original physical avatar and SIMPLE enum values");
    check(!ImpostorGenerationSource{}.simpleAttachmentAlphaMaskDrawMask&&
        !ImpostorGenerationCensus{}.alphaMaskAttachmentDraws,
        "default source and census preserve the opaque attachment contract");
    for(std::size_t count=0;count<=8;++count) for(std::uint32_t bits=0;bits<512;++bits) {
        bool expected=true,seen=false;
        for(std::size_t at=0;at<9;++at) {
            const bool bit=(bits&(std::uint32_t(1)<<at))!=0;
            if(at>=count) expected&=!bit;
            else { if(seen&&!bit) expected=false; seen|=bit; }
        }
        check(validImpostorSimpleAttachmentAlphaMaskDrawMask(bits,count)==expected,
            "every bounded explicit family mask is accepted exactly when it is an in-range suffix");
    }
    check(!validImpostorSimpleAttachmentAlphaMaskDrawMask(0,9),"family mask admission preserves the shared eight-draw cap");
    ImpostorGenerationSource mixed;
    for(unsigned roots=1;roots<=2;++roots) for(unsigned families=0;families<(1u<<roots);++families) {
        NativeImpostorRegistry registry; const auto selected=ticket(registry); ImpostorGenerationCapture capture;
        auto flags=roots==1?simpleFlags():pairedSimpleFlags();
        for(unsigned root=0;root<roots;++root) {
            flags.approvedSimpleAttachmentAlphaMaskRoots[root]=(families&(1u<<root))!=0;
            flags.approvedSimpleAttachmentMeshRoots[root]=root==1;
        }
        const auto frozen=flags;
        check(flags.valid()&&capture.arm(frame,backend)&&capture.begin(selected.identity,selected.cookie,selected.stamp,extent,flags),
            "one/two homogeneous or mixed SIMPLE/MASK roots open one bounded source attempt");
        flags.approvedSimpleAttachmentAlphaMaskRoots={{!flags.approvedSimpleAttachmentAlphaMaskRoots[0],false}};
        flags.approvedSimpleAttachmentCookies={}; flags.attachmentDraws=0;
        const auto observed=approvedAlphaMaskPasses(capture,selected,frozen,2);
        check(capture.finish(selected.identity,selected.cookie,observed),
            "frozen per-root family survives caller mutation and closes both required prefixes");
        auto result=take(capture,selected);
        const auto count=observed.simpleAttachmentDraws,maskCount=observed.alphaMaskAttachmentDraws;
        const auto expectedMask=maskCount?((std::uint32_t(1)<<maskCount)-1)<<(count-maskCount):0u;
        check(result.simpleAttachmentAlphaMaskDrawMask==expectedMask&&result.census.alphaMaskAttachmentDraws==maskCount&&
            result.census.simpleAttachmentDraws==count&&capture.stats().simpleAttachmentDraws==count,
            "explicit MASK bits and subset census are derived from frozen physical ownership without double counting");
        check(result.simpleAttachment.draws()[0].alphaCutoff==(families==(1u<<roots)-1?0.f:.75f)&&
            result.simpleAttachment.textures()[result.simpleAttachment.draws()[0].textureIndex].mips[0].bytes[3]==0&&
            result.simpleAttachment.vertices()[0].position[0]==-1,
            "material alpha and cutoff stay deeply owned without reclassifying explicit family");
        check(result.census.simpleAttachmentMeshRoots==(roots==2?1u:0u)&&
            result.census.simpleAttachmentMeshDraws==(roots==2?2u:0u),
            "mesh provenance remains an independent subset across both attachment families");
        if(roots==2&&families==2) mixed=result;
    }
    check(mixed.valid()&&mixed.simpleAttachmentAlphaMaskDrawMask==12,
        "mixed fixture contains two ordinary draws followed by two explicit MASK draws");
    for(unsigned mutation=0;mutation<10;++mutation) {
        auto invalid=mixed;
        if(mutation==0) invalid.simpleAttachmentAlphaMaskDrawMask=0;
        else if(mutation==1) invalid.simpleAttachmentAlphaMaskDrawMask=5;
        else if(mutation==2) invalid.simpleAttachmentAlphaMaskDrawMask|=16;
        else if(mutation==3) invalid.simpleAttachmentAlphaMaskDrawMask|=std::uint32_t(1)<<31;
        else if(mutation==4) ++invalid.census.alphaMaskAttachmentDraws;
        else if(mutation==5) invalid.census.alphaMaskAttachmentDraws=1;
        else if(mutation==6) invalid.simpleAttachmentStates[2].minimumAlpha=.25f;
        else if(mutation==7) invalid.simpleAttachmentStates[2].minimumAlpha=(std::numeric_limits<float>::quiet_NaN)();
        else if(mutation==8) invalid.simpleAttachmentStates[2].minimumAlpha=-.1f;
        else invalid.simpleAttachmentStates[2].minimumAlpha=1.1f;
        check(!invalid.valid(),"forged family mask, subset census or MASK cutoff cannot certify an owned source");
    }
    for(unsigned root=0;root<2;++root) {
        ImpostorGenerationCaptureFlags invalid; invalid.approvedSimpleAttachmentAlphaMaskRoots[root]=true;
        check(!invalid.valid(),"MASK admission cannot name an absent approved root");
    }
    for(unsigned mode=0;mode<16;++mode) {
        NativeImpostorRegistry registry; const auto selected=ticket(registry); ImpostorGenerationCapture capture;
        auto flags=pairedSimpleFlags(); flags.approvedSimpleAttachmentAlphaMaskRoots[1]=true;
        if(mode==6) flags.approvedSimpleAttachmentAlphaMaskRoots[0]=true;
        if(mode==7) flags.approvedSimpleAttachmentAlphaMaskRoots[1]=false;
        if(mode==8) flags={};
        check(capture.arm(frame,backend)&&capture.begin(selected.identity,selected.cookie,selected.stamp,extent,flags),
            "negative family-order fixture begins from otherwise valid frozen roots");
        SimpleAttachment face; auto draw=face.draw();
        if(mode==0||mode==7||mode==8) check(!capture.beginPass(Pass::DeferredAlphaMask),
            "MASK prefix cannot precede required SIMPLE or exist without approved MASK roots");
        else if(mode==1) check(!capture.beginPass(Pass::DeferredRigid),"avatar cannot skip both required family prefixes");
        else if(mode==6) check(!capture.beginPass(Pass::DeferredSimple),"all-MASK roots cannot open an unapproved SIMPLE prefix");
        else if(mode==9) check(!capture.beginPass(static_cast<Pass>(99)),"unknown physical phase cannot bypass prefix closure");
        else {
            check(capture.beginPass(Pass::DeferredSimple),"mixed negative opens required ordinary prefix");
            if(mode==11) check(!capture.endPass(0),"required SIMPLE prefix cannot be empty");
            else if(mode==12||mode==15) check(!capture.simpleAttachmentDraw(selected.cookie,1,
                mode==12?secondSimpleAttachmentCookie:999,draw,face.matrices,face.state),
                "wrong-family or foreign root cannot append to the ordinary prefix");
            else {
                check(capture.simpleAttachmentDraw(selected.cookie,1,simpleAttachmentCookie,draw,face.matrices,face.state)&&capture.endPass(1),
                    "negative fixture closes a complete ordinary prefix");
                if(mode==2) check(!capture.beginPass(Pass::DeferredRigid),"avatar cannot skip required MASK prefix after SIMPLE");
                else if(mode==3) check(!capture.beginPass(Pass::DeferredSimple),"SIMPLE prefix cannot repeat");
                else {
                    check(capture.beginPass(Pass::DeferredAlphaMask),"negative fixture opens its explicit MASK prefix second");
                    if(mode==10) check(!capture.endPass(0),"required MASK prefix cannot be empty");
                    else if(mode==13) check(!capture.simpleAttachmentDraw(selected.cookie,2,simpleAttachmentCookie,draw,face.matrices,face.state),
                        "ordinary root cannot append to MASK even when its numerical cutoff matches");
                    else {
                        check(capture.simpleAttachmentDraw(selected.cookie,2,secondSimpleAttachmentCookie,draw,face.matrices,face.state)&&capture.endPass(1),
                            "negative fixture completes both explicit family prefixes");
                        if(mode==4) check(!capture.beginPass(Pass::DeferredAlphaMask),"MASK prefix cannot repeat");
                        else if(mode==5) check(!capture.beginPass(Pass::DeferredSimple),"SIMPLE cannot run after MASK");
                        else {
                            check(capture.beginPass(Pass::DeferredRigid),"avatar rigid phase follows both complete prefixes");
                            check(!capture.simpleAttachmentDraw(selected.cookie,3,secondSimpleAttachmentCookie,draw,face.matrices,face.state),
                                "attachment draw cannot escape into an avatar phase");
                        }
                    }
                }
            }
        }
        check(capture.stats().failed&&!capture.finish(selected.identity,selected.cookie,census(false))&&!capture.ready(),
            "wrong family or prefix chronology poisons complete source publication");
    }
    for(unsigned mutation=0;mutation<12;++mutation) {
        NativeImpostorRegistry registry; const auto selected=ticket(registry); ImpostorGenerationCapture capture;
        auto flags=simpleFlags(); flags.approvedSimpleAttachmentAlphaMaskRoots[0]=true;
        check(capture.arm(frame,backend)&&capture.begin(selected.identity,selected.cookie,selected.stamp,extent,flags)&&
            capture.beginPass(Pass::DeferredAlphaMask),"negative MASK state opens the explicit all-mask route");
        SimpleAttachment face; auto draw=face.draw(); draw.alphaCutoff=.5f; face.state.minimumAlpha=.5f;
        if(mutation==0) draw.alphaCutoff=(std::numeric_limits<float>::quiet_NaN)();
        else if(mutation==1) draw.alphaCutoff=(std::numeric_limits<float>::infinity)();
        else if(mutation==2) draw.alphaCutoff=-.1f;
        else if(mutation==3) draw.alphaCutoff=1.1f;
        else if(mutation==4) face.state.minimumAlpha=(std::numeric_limits<float>::quiet_NaN)();
        else if(mutation==5) face.state.minimumAlpha=(std::numeric_limits<float>::infinity)();
        else if(mutation==6) face.state.minimumAlpha=-.1f;
        else if(mutation==7) face.state.minimumAlpha=1.1f;
        else if(mutation==8) face.state.minimumAlpha=.25f;
        else if(mutation==9) face.state.depthWrite=false;
        else if(mutation==10) face.state.blendEnabled=true;
        else face.state.colorWriteMasks[2]=7;
        check(!capture.simpleAttachmentDraw(selected.cookie,1,simpleAttachmentCookie,draw,face.matrices,face.state)&&
            capture.stats().failed&&!capture.stats().simpleAttachmentDraws,
            "nonfinite/out-of-range/mismatched MASK cutoff and unsupported effective state reject without an owned draw");
        if(mutation<9) check(!capture.stats().frameTextureBytes&&!capture.stats().frameSourceBytes,
            "invalid explicit MASK cutoff rejects before material read or ownership reservation");
    }
    for(unsigned mutation=0;mutation<3;++mutation) {
        NativeImpostorRegistry registry; const auto selected=ticket(registry); ImpostorGenerationCapture capture;
        auto flags=pairedSimpleFlags(); flags.approvedSimpleAttachmentAlphaMaskRoots={{true,true}};
        check(capture.arm(frame,backend)&&capture.begin(selected.identity,selected.cookie,selected.stamp,extent,flags),
            "all-MASK completeness fixture freezes two required roots");
        if(mutation==0) {
            check(capture.beginPass(Pass::DeferredAlphaMask),"incomplete all-MASK root fixture opens prefix");
            SimpleAttachment face; auto draw=face.draw();
            check(capture.simpleAttachmentDraw(selected.cookie,1,simpleAttachmentCookie,draw,face.matrices,face.state)&&capture.endPass(1),
                "one valid owned MASK root cannot witness an absent second root");
            auto serial=deferred(capture,selected,false,false,2);
            serial=postPhase(capture,selected,Pass::Post0,serial); (void)postPhase(capture,selected,Pass::Post1,serial);
            auto observed=census(false); observed.simpleAttachmentDraws=observed.alphaMaskAttachmentDraws=1;
            check(!capture.finish(selected.identity,selected.cookie,observed)&&
                capture.diagnostic()=="generation-finish-before-all-approved-simple-roots",
                "all approved MASK roots require actual owned draw closure");
        } else {
            auto observed=approvedAlphaMaskPasses(capture,selected,flags);
            if(mutation==1) observed.alphaMaskAttachmentDraws=0; else ++observed.alphaMaskAttachmentDraws;
            check(!capture.finish(selected.identity,selected.cookie,observed)&&!capture.ready(),
                "external physical MASK census must equal the derived explicit subset");
        }
    }
    {
        NativeImpostorRegistry registry; const auto selected=ticket(registry); ImpostorGenerationCapture capture;
        auto flags=pairedSimpleFlags(); flags.approvedSimpleAttachmentAlphaMaskRoots={{true,true}};
        check(capture.arm(frame,backend)&&capture.begin(selected.identity,selected.cookie,selected.stamp,extent,flags),
            "eight-draw MASK fixture preserves the existing combined draw budget");
        const auto observed=approvedAlphaMaskPasses(capture,selected,flags,4);
        check(capture.finish(selected.identity,selected.cookie,observed),"all eight explicit MASK draws close both approved roots");
        const auto result=take(capture,selected);
        check(result.simpleAttachmentAlphaMaskDrawMask==255&&result.census.alphaMaskAttachmentDraws==8&&
            result.census.simpleAttachmentDraws==8,"eight MASK draws retain exactly one combined packet and full suffix");
    }
    for(bool duplicateSerial:{false,true}) {
        NativeImpostorRegistry registry; const auto selected=ticket(registry); ImpostorGenerationCapture capture;
        auto flags=simpleFlags(); flags.approvedSimpleAttachmentAlphaMaskRoots[0]=true;
        check(capture.arm(frame,backend)&&capture.begin(selected.identity,selected.cookie,selected.stamp,extent,flags)&&
            capture.beginPass(Pass::DeferredAlphaMask),"bounded MASK rejection fixture begins the explicit family");
        SimpleAttachment face; const auto draw=face.draw();
        const Id count=duplicateSerial?1:8;
        for(Id serial=1;serial<=count;++serial)
            check(capture.simpleAttachmentDraw(selected.cookie,serial,simpleAttachmentCookie,draw,face.matrices,face.state),
                "bounded fixture owns every preceding physical MASK draw");
        const auto before=capture.stats();
        check(!capture.simpleAttachmentDraw(selected.cookie,duplicateSerial?1:9,simpleAttachmentCookie,draw,face.matrices,face.state)&&
            capture.stats().simpleAttachmentDraws==count&&capture.stats().frameTextureBytes==before.frameTextureBytes&&
            capture.stats().frameSourceBytes==before.frameSourceBytes,
            "duplicate physical MASK serial or ninth draw rejects before another owned material allocation");
    }
}

} // namespace impostor_generation_capture_test

int main()
{
    try {
        using namespace impostor_generation_capture_test;
        success(); maskedTransparentSuccess(); shadowInputOwnership(); contactInputOwnership(); armingAndTickets(); passOrderAndCensus(); malformedDeferred(); malformedPost(); budgetsAndReservations();
        postInputReservations(); stablePostLightingMode(); spatialPostInputContracts(); class2PostInputContracts(); simpleAttachmentContracts(); witnessedEmptyPostContracts(); twoSimpleAttachmentContracts(); simpleAttachmentMeshCensusContracts();
        alphaMaskAttachmentContracts();
        std::cout<<"[PASS] Impostor generation collector CPU="<<checks<<" completeOwnedSources="<<completed
            <<" devices=0 GLContexts=0 exactExternalRegistryTickets=1 retainedRaw45ScalarZero=1"
            <<" independentEarlyArm=1 boundedCumulativeReadback=1 dedicatedPostInputCredit=1 stablePostLightingMode=1"
            <<" ownedSpatialPostInputs=1 stableSpatialRepresentationLevelCamera=1"
            <<" ownedClass2PostInputs=1 stableClass2ProviderLighting=1 unclampedClass2AmbianceThrough10=1"
            <<" ownedStaticSimpleAttachmentPrefix=1"
            <<" explicitlyWitnessedEmptyPostPair=1 unchangedStrictLegacyPostPolicy=1"
            <<" twoApprovedSimpleRootsExactMembership=1 perRootOwnedDrawClosure=1 sharedEightDrawBudget=1"
            <<" immutableOwnedSimpleMeshCensus=1 physicalMeshDrawMask=1"
            <<" explicitAlphaMaskAttachmentFamilies=1 orderedSimpleMaskPrefixes=1 exactMaskCutoffState=1"
            <<" nativeCacheSourceAdmission=1 GPUExecutionClaim=0 mainViewCollectorReplacementClaim=0"<<std::endl;
        return 0;
    }
    catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<std::endl; return 1; }
}
