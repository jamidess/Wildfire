// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_native_probe_pbr_capture.h"
#include "../firedodo_native_probe_local_schedule.h"
#include "../firedodo_native_probe_source_limits.h"
#include "../firedodo_native_tree.h"
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace firedodo_native;
static unsigned checks=0;
static void need(bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);}
static std::array<float,16> identity(){return {{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};}
static SkyTextureSnapshot texture()
{SkyTextureSnapshot value;value.resource=90;value.revision=1;value.role=SkyTextureRole::Environment;
 value.mips={{1,1,{180,120,200,255}}};return value;}
struct Fixture
{
    ProbeSourceContext context;
    ReflectionProbeFaceObservation camera;
    ProbeSourceSelectionObservation selection;
    TerrainLightingParameters parameters;
    TerrainPbrLightingSnapshot pbr;
    PbrMeshSnapshot opaque,mask;
    GrassFrameView view;
    Fixture()
    {
        context.identity={1,2,3,4,17};context.frame=700;context.resolution=64;context.sourceExtent={256,256};
        context.origin={{1,2,3}};context.nearClip=.25f;context.resetFade=1;context.baseAmbiance=1;
        ReflectionProbeUpdateConfig config;config.resolution=64;config.probeLevel=3;
        config.sourceDomain=ReflectionProbeSourceDomain::BoundedPbrGeometry;
        camera.frame=context.frame;camera.camera=80;camera.extent=context.sourceExtent;camera.origin=context.origin;
        camera.nearClip=context.nearClip;camera.farClip=128;camera.view=camera.projection=identity();
        camera.view[12]=-1;camera.view[13]=-2;camera.view[14]=-3;
        camera.profile=reflectionProbeSourceProfile(config,camera.phase);
        selection.frame=context.frame;selection.revision=201;selection.managerEpoch=1;selection.source=context;selection.view=camera.view;
        selection.rows={{1,10,11,12,0},context.identity};
        WaterProbeInfluence global;global.sphere={{-1,-2,-3,4096}};global.parameters={{0,.5f,1,-4096}};global.index={{0,-1,0,0}};
        WaterProbeInfluence local;local.sphere={{0,0,0,20}};local.parameters={{0,.5f,.25f,.25f}};local.index={{17,-1,0,1}};
        std::array<std::int32_t,256> buckets;buckets.fill(1);
        need(selection.volume.capture(context.frame,selection.revision,88,18,{global,local},buckets)==WaterProbeVolumeCheck::Ready,"fixture selector");
        pbr.frame=context.frame;pbr.probesEnabled=true;pbr.brdf=texture();pbr.inverseProjection=terrainLightingInverseProjection(camera.projection);
        pbr.maxProbeLod=5;pbr.irradianceScale=0;pbr.radianceScale=.5f;pbr.defaultProbeCenterEye={{-1,-2,-3}};pbr.defaultProbeRadius=4096;
        std::array<PbrMeshVertex,3> vertices{};
        vertices[1].position[0]=1;vertices[2].position[1]=1;
        for(auto& v:vertices){v.normal={{0,0,1}};v.tangent={{1,0,0,1}};v.color={{255,255,255,255}};}
        const std::array<std::uint32_t,3> indices{{0,1,2}};auto asset=texture();
        PbrMeshDrawSource draw;draw.resource=5;draw.revision=1;draw.vertices=vertices.data();draw.vertexCount=3;
        draw.indices=indices.data();draw.indexCount=3;draw.textures.fill(&asset);
        need(opaque.capture({context.frame,1,5,1},&draw,1)==GrassCheck::Ready,"fixture opaque");
        draw.material.minimumAlpha=.5f;
        need(mask.capture({context.frame,1,5,1},&draw,1,nullptr,PbrMeshMode::AlphaMask)==GrassCheck::Ready,"fixture mask");
        view.width=view.height=256;GrassDrawMatrices matrices;
        matrices.modelView=treeMatrixFromOpenGL(camera.view);matrices.modelViewProjection=treeClipFromOpenGL(camera.view);
        view.matrices={matrices};
    }
    void start(ProbePbrViewerCapture& sink)
    {need(sink.begin(context,3),"source begins");need(sink.camera(context,camera),"actual source camera");}
    void complete(ProbePbrViewerCapture& sink)
    {need(sink.capture(opaque,view,1,1,0,2),"opaque contribution");need(sink.capture(mask,view,1,1,0,0),"mask contribution");
     need(sink.lighting(selection,parameters,pbr),"owned lighting+selector");}
};
// Capacity/admission only: these controls do not render a complete scene,
// reclaim scratch, pool cross-family images, or assert a total-RSS bound.
static void sourcePayloadCapacity()
{
    const auto limit=ProbeSourcePayloadLimits::maxFaceBytes;
    constexpr std::size_t historicalLimit=256u*1024u*1024u;
    need(limit==2048ull*1024ull*1024ull && ProbePbrViewerCapture::maxPayloadBytes==limit &&
        ProbeSourcePayloadLimits::validFaceBytes(historicalLimit) &&
        SkyTextureSnapshot::maxBytes==64ull*1024*1024,
        "adaptive face hard ceiling is 1 GiB, historical 256 MiB remains selectable and each image stays capped at 64 MiB");
    Fixture f;
    auto image=texture();image.resource=9901;image.revision=17;
    image.mips[0].width=image.mips[0].height=4096;
    image.mips[0].bytes.resize(static_cast<std::size_t>(SkyTextureSnapshot::maxBytes));
    for(std::size_t at=0;at<image.mips[0].bytes.size();++at)
        image.mips[0].bytes[at]=static_cast<std::uint8_t>((at*13u+37u)%251u);
    need(image.validate()==SkyTextureCheck::Ready,"one real 4096-square RGBA8 image fits the unchanged exact image cap");
    std::array<PbrMeshVertex,3> vertices{};
    vertices[1].position[0]=1;vertices[2].position[1]=1;
    for(auto& vertex:vertices){vertex.normal={{0,0,1}};vertex.tangent={{1,0,0,1}};vertex.color={{255,255,255,255}};}
    const std::array<std::uint32_t,3> indices{{0,1,2}};
    PbrMeshDrawSource draw;draw.resource=9902;draw.revision=19;
    draw.vertices=vertices.data();draw.vertexCount=vertices.size();draw.indices=indices.data();draw.indexCount=indices.size();
    draw.textures.fill(&image);
    need(f.opaque.capture({f.context.frame,1,9902,19},&draw,1)==GrassCheck::Ready &&
        f.opaque.textures().size()==1 && f.opaque.textures()[0].mips[0].bytes==image.mips[0].bytes,
        "actual PBR snapshot owns every original large-image byte and deduplicates only its own repeated material roles");
    image={}; // Destroy the producer's 64-MiB image before the collector copy.
    std::size_t bytes=0;
    need(probeSourceGeometryPayload(f.opaque,f.view,bytes) && bytes>64u*1024u*1024u && bytes<limit,
        "real geometry and source-view overhead exceed the former face cap and fit shared policy");
    const auto pbrBytes=bytes;
    need(!probeSourceGeometryPayload(f.opaque,f.view,bytes,64u*1024u*1024u),
        "the same real original snapshot decisively rejects the former 64-MiB face limit");
    need(probeSourceGeometryPayload(f.opaque,f.view,bytes,pbrBytes) && bytes==pbrBytes &&
        !probeSourceGeometryPayload(f.opaque,f.view,bytes,pbrBytes-1),
        "production geometry payload admits its exact measured byte count and rejects one byte less");
    ProbePbrViewerCapture sink;f.start(sink);
    need(sink.capture(f.opaque,f.view,1,1,0,7) && sink.empty(PbrMeshMode::AlphaMask,0) &&
        sink.lighting(f.selection,f.parameters,f.pbr) && sink.finish(f.context,f.selection),
        "production collector seals the genuine greater-than-64-MiB PBR snapshot with explicit empty mask and actual source lighting");
    const auto retained=sink.sealed();
    need(retained && retained->payloadBytes>pbrBytes && retained->payloadBytes<limit &&
        retained->batches[0].drawn==1 && retained->batches[0].staticDraws==1 && retained->batches[0].riggedDraws==0 &&
        retained->batches[0].paletteSkips==7 && retained->batches[1].observed &&
        !retained->fullSceneComplete && !retained->nativeReplayReady,
        "large-image admission preserves exact original census without minting full-scene or replay readiness");
    need(retained->batches[0].geometry.textures()[0].resource==9901 &&
        retained->batches[0].geometry.textures()[0].revision==17 &&
        retained->batches[0].geometry.textures()[0].mips[0].bytes==f.opaque.textures()[0].mips[0].bytes,
        "all original large-image bytes and source resource/revision survive the independent collector copy");

    std::array<GrassVertex,3> simpleVertices{};
    simpleVertices[1].position[0]=1;simpleVertices[2].position[1]=1;
    for(auto& vertex:simpleVertices){vertex.normal={{0,0,1}};vertex.color={{255,255,255,255}};}
    auto smallImage=texture();GrassDrawSource simpleDraw;simpleDraw.resource=9903;simpleDraw.revision=1;
    simpleDraw.vertices=simpleVertices.data();simpleDraw.vertexCount=simpleVertices.size();
    simpleDraw.indices=indices.data();simpleDraw.indexCount=indices.size();simpleDraw.texture=&smallImage;
    GrassSnapshot simple;
    need(simple.capture({f.context.frame,1,9903,1},&simpleDraw,1)==GrassCheck::Ready &&
        probeSourceGeometryPayload(simple,f.view,bytes),"second actual SIMPLE family has a measured original contribution");
    const auto simpleBytes=bytes;
    need(pbrBytes<=limit && simpleBytes<=limit-pbrBytes,"cross-family sizes fit policy before subtraction");
    const auto pendingEnvironmentBytes=limit-pbrBytes-simpleBytes;
    const auto startEnvironment=[&](std::size_t faceLimit=ProbeSourcePayloadLimits::maxFaceBytes) {
        sink.cancel();auto observation=f.camera;ReflectionProbeUpdateConfig config;
        config.resolution=f.context.resolution;config.probeLevel=3;
        config.sourceDomain=ReflectionProbeSourceDomain::BoundedEnvironmentGeometry;
        observation.profile=reflectionProbeSourceProfile(config,observation.phase);
        need(sink.begin(f.context,3,config.sourceDomain,faceLimit) && sink.camera(f.context,observation),
            "capacity-only environment reservation begins under its actual typed camera profile");
    };
    startEnvironment();
    need(sink.reserveEnvironment(pendingEnvironmentBytes) && sink.capture(f.opaque,f.view,1,1,0,0) &&
        sink.current()->payloadBytes==limit-simpleBytes,
        "pending environment reservation and actual large PBR family leave exactly the second-family bytes");
    need(sink.captureSimple(TexturedMeshMode::OpaqueSimple,simple,f.view,1,1,0,0) &&
        sink.current()->payloadBytes==limit && !sink.current()->fullSceneComplete && !sink.current()->nativeReplayReady,
        "two real families plus explicit pending environment reservation reach exact aggregate capacity without certifying a scene");
    need(!sink.reserveEnvironment(1) && sink.failed() && sink.current()->payloadBytes==limit && sink.sealed()==retained,
        "one byte beyond exact aggregate cap rejects without replacing the prior sealed original face");
    startEnvironment();
    need(sink.reserveEnvironment(pendingEnvironmentBytes+1) && sink.capture(f.opaque,f.view,1,1,0,0),
        "one-byte-overflow control retains valid first family and exact reservation history");
    const auto before=sink.current()->payloadBytes;
    need(!sink.captureSimple(TexturedMeshMode::OpaqueSimple,simple,f.view,1,1,0,0) && sink.failed() &&
        sink.current()->payloadBytes==before && !sink.current()->simpleBatches[0].observed &&
        !sink.current()->simpleBatches[0].geometry.ready() && sink.sealed()==retained,
        "second-family one-byte overflow rejects before geometry copy and leaves prior publication untouched");
    startEnvironment();
    need(!sink.reserveEnvironment((std::numeric_limits<std::size_t>::max)(),2) && sink.failed() &&
        sink.current()->payloadBytes==0,"count-times-stride overflow rejects before allocation and cannot wrap face accounting");
    startEnvironment();
    need(!sink.reserveEnvironment(limit+1) && sink.failed() && sink.current()->payloadBytes==0,
        "aggregate cap plus one rejects without creating a large synthetic buffer");
    startEnvironment();
    need(!sink.reserveEnvironment(1,0) && sink.current()->payloadBytes==0,
        "zero-stride environment reservation cannot mutate logical payload accounting");
    startEnvironment(historicalLimit);
    need(sink.byteLimit()==historicalLimit && sink.reserveEnvironment(historicalLimit-pbrBytes-simpleBytes) &&
        sink.capture(f.opaque,f.view,1,1,0,0) && sink.captureSimple(TexturedMeshMode::OpaqueSimple,simple,f.view,1,1,0,0) &&
        sink.current()->payloadBytes==historicalLimit,
        "real original PBR and SIMPLE images retain the historical exact 256-MiB selected-face boundary");
    need(!sink.reserveEnvironment(1) && sink.current()->payloadBytes==historicalLimit && sink.failed(),
        "historical selected 256-MiB face cannot borrow from the new 1-GiB hard ceiling");
    sink.cancel();
    need(sink.begin(f.context,3,ReflectionProbeSourceDomain::BoundedPbrGeometry,64u*1024u*1024u) &&
        sink.camera(f.context,f.camera) && !sink.capture(f.opaque,f.view,1,1,0,0) && sink.current()->payloadBytes==0,
        "actual 64-MiB image plus original geometry rejects a selected 64-MiB face despite the higher hard ceiling");
    sink.cancel();f.opaque.clear();
    const auto& retainedPixels=retained->batches[0].geometry.textures()[0].mips[0].bytes;
    need(sink.sealed()==retained && retainedPixels.size()==SkyTextureSnapshot::maxBytes &&
        retainedPixels.front()==37 && retainedPixels.back()==static_cast<std::uint8_t>(((retainedPixels.size()-1)*13u+37u)%251u),
        "clearing original large geometry and all failed captures preserves the old independently owned bytes");
    std::cout<<"[PASS] Source face capacity: one actual 64-MiB original image plus geometry, exact/one-byte cross-family reservation bounds, overflow rejection; capacity only, GPUExecuted=0 fullSceneComplete=0\n";
}
static void cowMipSharingCacheAndScheduleBackoff()
{
    SkyTextureSnapshot shared=texture();shared.resource=4401;shared.revision=7;
    shared.mips[0].width=shared.mips[0].height=16;
    shared.mips[0].bytes.assign(16*16*4,42);
    shared.mips[0].bytes.share();
    SkyTextureSnapshot copy=shared;
    need(shared.mips[0].bytes.sharedIdentity()!=nullptr &&
        shared.mips[0].bytes.sharedIdentity()==copy.mips[0].bytes.sharedIdentity(),
        "copying shared SkyTextureSnapshot shares immutable COW MipByteBuffer allocation");
    copy.mips[0].bytes[0]=99;
    need(std::as_const(shared).mips[0].bytes[0]==42 && std::as_const(copy).mips[0].bytes[0]==99 &&
        shared.mips[0].bytes.sharedIdentity()!=nullptr && copy.mips[0].bytes.sharedIdentity()==nullptr,
        "mutating MipByteBuffer detaches via copy-on-write without mutating original snapshot");

    SharedMipChargeTracker tracker;
    SkyTextureSnapshot alias=shared;
    need(tracker.mark(shared.mips[0].bytes) &&
        tracker.contains(alias.mips[0].bytes) &&
        !tracker.mark(alias.mips[0].bytes) &&
        !tracker.mark(copy.mips[0].bytes),
        "SharedMipChargeTracker deduplicates shared COW mip buffers across faces and distinguishes unshared buffers");

    GlSkyTextureFaceCache cache;
    GlSkyTextureFaceCache::Entry entryA;
    entryA.texture=4401;entryA.snapshot=shared;entryA.totalBytes=shared.mips[0].bytes.size();
    GlSkyTextureFaceCache::Entry entryB=entryA;
    entryB.texture=4402;entryB.snapshot.resource=4402;
    cache.store(4401,entryA);
    cache.store(4402,entryB);
    const auto* hitA=cache.find(4401);
    const auto* hitB=cache.find(4402);
    need(hitA && hitA->snapshot.mips[0].bytes.sharedIdentity()==shared.mips[0].bytes.sharedIdentity() &&
        hitB && cache.cachedBytes()==2*shared.mips[0].bytes.size(),
        "GlSkyTextureFaceCache reuses immutable mip allocations across probe faces");
    cache.invalidate(4401);
    need(!cache.find(4401) && cache.find(4402) && cache.cachedBytes()==shared.mips[0].bytes.size(),
        "GlSkyTextureFaceCache::invalidate evicts mutated GL texture names while preserving unaffected entries");

    NativeLocalProbeSchedule schedule;
    const ProbeSourceIdentity def{1,1,1,1,0},localA{1,2,1,10,1},localB{1,3,1,11,2};
    need(schedule.retainDefault(def) && schedule.retain(localA) && schedule.retain(localB),
        "NativeLocalProbeSchedule admits default and local sources");
    schedule.preferDefault();
    need(schedule.selected(def),"default source selected initially");
    schedule.rejectedAttempt(def,100,10.0,true);
    need(!schedule.cooldownExpired(def,10.2) && schedule.cooldownExpired(def,10.6) &&
        schedule.rejectedCount()==1,
        "rejectedAttempt records exponential cooldown window and increments rejectedCount");
    need(schedule.preferWhere(10.2,[&](const ProbeSourceIdentity& id){return id!=def;}) &&
        schedule.selected(localA),
        "preferWhere rotates away from cooling-down source to eligible local source");
    std::cout<<"[PASS] COW MipByteBuffer deduplication, GlSkyTextureFaceCache invalidation and NativeLocalProbeSchedule backoff\n";
}
int main()
{
    Fixture good;
    for(float classic:{0.f,1.f})
    {
        ProbePbrViewerCapture sink;good.parameters.classicMode=classic;good.start(sink);good.complete(sink);
        need(sink.finish(good.context,good.selection),"complete contribution seals");const auto first=sink.sealed();
        need(first&&first->batches[0].paletteSkips==2&&!first->fullSceneComplete&&!first->nativeReplayReady,"bounded census never mints native/fullscene readiness");
        need(first->spatial.cubeIndices()==std::vector<std::uint32_t>({0,17}),"sparse cube mapping preserved");
        Fixture other;good.start(sink);good.complete(sink);need(sink.finish(good.context,good.selection),"second capture replaces retained face");
        need(first->ticket!=sink.sealed()->ticket&&first->batches[0].geometry.ready(),"old immutable packet survives replacement");
    }
    // Each mutation is applied at the actual public admission boundary.
    for(unsigned mode=0;mode<10;++mode)
    {
        Fixture f;ProbePbrViewerCapture sink;f.start(sink);
        switch(mode)
        {
        case 0:++f.selection.source.identity.slotRevision;break;
        case 1:++f.selection.rows[1].propertyRevision;break;
        case 2:++f.selection.managerEpoch;break;
        case 3:f.selection.view[12]=0;break; // same-frame ordinary camera
        case 4:++f.selection.frame;break;
        case 5:++f.pbr.frame;break;
        case 6:f.pbr.defaultProbeCenterEye[0]=9;break;
        case 7:f.pbr.radianceScale=1;break;
        case 8:f.pbr.inverseProjection[0]=2;break;
        case 9:f.pbr.maxProbeLod=4;break;
        }
        need(!sink.lighting(f.selection,f.parameters,f.pbr)&&sink.failed(),"stale/mixed-eye/foreign/scalar metadata rejected");
    }
    for(unsigned mode=0;mode<6;++mode)
    {
        Fixture f;ProbePbrViewerCapture sink;auto context=f.context;
        switch(mode){case 0:context.defaultEnvironment=true;context.identity.cubeIndex=0;break;
        case 1:context.identity.slotRevision=0;break;case 2:context.resolution=32;break;
        case 3:context.sourceExtent.width=128;break;case 4:context.resetFade=.5f;break;case 5:context.identity.sourceSerial=0;break;}
        need(!sink.begin(context,3)&&!sink.pending(),"default/invalid/transitional contexts reject");
    }
    {
        Fixture f;ProbePbrViewerCapture sink;f.start(sink);f.complete(sink);
        ++f.context.identity.propertyRevision;
        need(!sink.finish(f.context,f.selection)&&sink.failed()&&!sink.sealed(),"source changes at seal reject");
    }
    {
        Fixture f;ProbePbrViewerCapture sink;f.start(sink);f.complete(sink);
        ++f.selection.revision;
        need(!sink.finish(f.context,f.selection),"changed UBO upload revision at seal rejects");
    }
    {
        Fixture f;ProbePbrViewerCapture sink;f.start(sink);
        need(sink.empty(PbrMeshMode::Opaque,0),"explicitly observed empty opaque");
        need(sink.lighting(f.selection,f.parameters,f.pbr),"empty source lighting");
        need(!sink.finish(f.context,f.selection),"missing mask invocation cannot become empty by inference");
    }
    {
        Fixture f;ProbePbrViewerCapture sink;f.start(sink);
        need(sink.empty(PbrMeshMode::Opaque,0)&&!sink.empty(PbrMeshMode::Opaque,0),"duplicate empty invocation fails");
    }
    {
        Fixture f;ProbePbrViewerCapture sink;f.start(sink);
        need(!sink.capture(f.opaque,f.view,2,2,0,0),"draw loss cannot pass census");
    }
    {
        Fixture f;ProbePbrViewerCapture sink;f.start(sink);f.complete(sink);
        const auto original=f.opaque.textures()[0].mips[0].bytes;
        f.opaque.clear();f.mask.clear();f.view.matrices.clear();f.pbr.brdf.mips[0].bytes[0]=0;
        need(sink.finish(f.context,f.selection),"caller geometry/material mutation cannot corrupt captured ownership");
        need(sink.sealed()->batches[0].geometry.textures()[0].mips[0].bytes==original,"owned original bytes survive");
    }
    sourcePayloadCapacity();
    cowMipSharingCacheAndScheduleBackoff();
    std::cout<<"PASS local PBR viewer collector controls="<<checks<<" devices=0 GPUExecuted=0 fullSceneComplete=0\n";
}
