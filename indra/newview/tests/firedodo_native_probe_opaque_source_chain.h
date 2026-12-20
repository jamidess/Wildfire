// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Included after the entrypoint-renamed local source fixture and pf::GPU.
#pragma once

#include "../firedodo_native_probe_publication_registry.h"
#include "../firedodo_native_probe_pbr_transport.h"

namespace opaque_chain_test
{
namespace chain_local=local_source_test;
namespace chain_pf=probe_filter_test;
namespace chain_bank=spatial_bank_test;
using namespace firedodo_native;

static void chainNeed(bool value,const char* message) { chain_local::need(value,message); }

static ProbeSourceIdentity chainStamp(Id serial,std::int32_t cube)
{ return {1,serial,11+serial,21+serial,cube}; }

static PbrMeshSnapshot chainRoomBatch(const chain_local::Room& room,Id frame,PbrMeshMode mode)
{
    std::array<PbrMeshDrawSource,3> draws;
    const unsigned first=mode==PbrMeshMode::Opaque?0u:3u;
    for(unsigned index=0;index<draws.size();++index)
    {
        const unsigned face=first+index;
        auto& draw=draws[index]; draw=room.assets.source(6100+face);
        draw.vertices=room.vertices[face].data(); draw.indices=room.indices.data(); draw.indexCount=6;
        draw.material.minimumAlpha=mode==PbrMeshMode::Opaque?-1.f:.5f;
    }
    PbrMeshSnapshot result;
    chainNeed(result.capture({frame,1,6010+first,1},draws.data(),draws.size(),nullptr,mode)==GrassCheck::Ready,
        "transport owns three actual room walls in each physical PBR family");
    return result;
}

static std::shared_ptr<const ProbePbrCapturedFace> chainCapture(const ReflectionProbeFaceObservation& observation,
    const ProbeSourceIdentity& source,bool omitSimple)
{
    const auto spatial=chain_local::volume(observation,false);
    ProbeSourceContext context; context.identity=source; context.frame=observation.frame;
    context.phase=observation.phase; context.face=observation.face; context.resolution=64;
    context.sourceExtent=observation.extent; context.origin=observation.origin;
    context.nearClip=observation.nearClip; context.resetFade=1; context.baseAmbiance=1;
    ProbeSourceSelectionObservation selection; selection.frame=observation.frame;
    selection.revision=spatial.revision(); selection.managerEpoch=1; selection.source=context;
    selection.view=observation.view; selection.volume=spatial.volume();
    selection.rows={chainStamp(1000,0),source,chainStamp(1001,4)};
    chainNeed(selection.valid(),"transport captures exact source-eye rows and stable versions");
    auto pbr=chain_local::material::pbrLightingFixture(observation.frame);
    pbr.radiance.clear();pbr.irradiance.clear();
    pbr.legacyLightFunc=pbr.brdf;pbr.legacyLightFunc.resource=75200;
    pbr.legacyLightFunc.u=pbr.legacyLightFunc.v=SkyTextureWrap::Clamp;
    pbr.legacyLightFunc.lastMip=0;
    const std::array<float,4> lookup{{.5f,.5f,.5f,1}};
    std::memcpy(pbr.legacyLightFunc.mips[0].bytes.data(),lookup.data(),sizeof(lookup));
    pbr.legacyLightFunc.revision=skyTextureContentRevision(pbr.legacyLightFunc);
    chainNeed(pbr.hasLegacyLightFunc(),"mixed source owns original point/clamp RGBA32F legacy lookup");
    pbr.inverseProjection=terrainLightingInverseProjection(observation.projection);
    pbr.environmentTransform=spatial.environmentTransform(); pbr.maxProbeLod=5;
    const auto& global=selection.volume.influences()[0];
    pbr.radianceScale=global.parameters[1]; pbr.irradianceScale=global.parameters[0];
    pbr.defaultProbeRadius=global.sphere[3];
    std::copy_n(global.sphere.begin(),3,pbr.defaultProbeCenterEye.begin());
    TerrainLightingParameters lighting; lighting.sunlight={{.4f,.5f,.65f}};
    lighting.ambient={{.2f,.15f,.1f}}; lighting.preExposure=1;
    ProbePbrViewerCapture collector;
    chainNeed(collector.begin(context,3,ReflectionProbeSourceDomain::BoundedOpaqueGeometry)&&collector.camera(context,observation),"actual bounded collector source/camera begin");
    chain_local::Room room;
    auto view=room.view(observation); view.matrices.resize(3);
    auto smallRoom=room;
    for(unsigned face=0;face<6;++face)for(auto& vertex:smallRoom.vertices[face])
        for(unsigned axis=0;axis<3;++axis)if(axis!=face/2)vertex.position[axis]*=.25f;
    const auto opaque=chainRoomBatch(smallRoom,observation.frame,PbrMeshMode::Opaque);
    const auto mask=chainRoomBatch(smallRoom,observation.frame,PbrMeshMode::AlphaMask);
    chainNeed(collector.capture(opaque,view,3,3,0,0)&&collector.capture(mask,view,3,3,0,0),
        "actual collector owns unchanged three opaque and three mask PBR central patches");
    for(unsigned family=0;family<2;++family)
    {
        const auto mode=family?TexturedMeshMode::AlphaMask:TexturedMeshMode::OpaqueSimple;
        if(omitSimple){chainNeed(collector.emptySimple(mode,0),"Simple loss control explicitly observes both empty invocations");continue;}
        auto image=opaque_source_test::simpleImage(false);
        image.resource=75300+family;image.mips[0].bytes[3]=255;image.revision=skyTextureContentRevision(image);
        std::array<std::array<GrassVertex,4>,3> vertices;
        const std::array<std::uint32_t,12> indices{{0,1,2,2,1,3,0,2,1,2,3,1}};
        std::array<GrassDrawSource,3> draws;
        for(unsigned index=0;index<3;++index)
        {
            const unsigned face=family*3+index;
            for(unsigned corner=0;corner<4;++corner)
            {
                auto& output=vertices[index][corner];const auto& input=room.vertices[face][corner];
                output.position=input.position;output.normal=input.normal;output.uv=input.uv;
                output.color={{static_cast<std::uint8_t>(100+face*20),180,210,255}};
            }
            auto& draw=draws[index];draw.resource=75400+face;draw.revision=1;draw.vertices=vertices[index].data();
            draw.vertexCount=4;draw.indices=indices.data();draw.indexCount=indices.size();draw.texture=&image;draw.alphaCutoff=.5f;
        }
        GrassSnapshot geometry;
        chainNeed(geometry.capture({observation.frame,1,75500+family,1},draws.data(),draws.size())==GrassCheck::Ready,
            "native Simple room owns original vertices and full material images");
        chainNeed(collector.captureSimple(mode,geometry,view,3,3,0,0),
            "actual collector owns nonempty physical Simple family");
    }
    chainNeed(collector.lighting(selection,lighting,pbr)&&collector.finish(context,selection),
        "actual collector seals observed selector lighting and complete bounded census");
    chainNeed(collector.sealed()&&collector.sealed()->batches[0].drawn==3&&
        collector.sealed()->batches[1].drawn==3&&collector.sealed()->simpleBatches[0].observed&&collector.sealed()->simpleBatches[1].observed,"sealed packet contains three opaque and three mask draws");
    return collector.sealed();
}

static std::size_t chainRegistryRejections(NativeProbePublicationRegistry& registry,
    const ProbePbrCapturedFace& capture,const ProbeSourceIdentity& source,
    const ReflectionProbeUpdateIdentity& identity,const ReflectionProbeGpuSourceInputs& inputs)
{
    std::size_t rejected=0;
    const auto reject=[&](const ProbePbrCapturedFace& face,const char* label) {
        NativeProbeSourceResolution resolved;std::string diagnostic;
        const auto status=registry.resolve(face,source,identity,1,inputs,resolved,&diagnostic);
        if(status==NativeProbeRegistryCheck::Ready)std::cerr<<label<<std::endl;
        chainNeed(status!=NativeProbeRegistryCheck::Ready&&!resolved.ready()&&resolved.elements.empty(),
            "mixed registry rejects invalid census/source profile without partial publication");++rejected;
    };
    auto bad=capture;++bad.simpleBatches[0].drawn;reject(bad,"simple-census");
    bad=capture;bad.simpleBatches[1].observed=false;reject(bad,"missing-simple-mask");
    bad=capture;bad.pbr.legacyLightFunc={};reject(bad,"missing-original-lightFunc");
    bad=capture;++bad.selection.rows[0].propertyRevision;reject(bad,"stale-default-property");
    bad=capture;bad.config.sourceDomain=ReflectionProbeSourceDomain::BoundedPbrGeometry;
    reject(bad,"simple-geometry-in-pbr-only-source-domain");
    return rejected;
}

struct ChainSource final:ReflectionProbeNativeSourceDraw
{
    chain_local::Com<ID3D12Device> device;
    chain_local::Com<ID3D12CommandQueue> queue;
    ReflectionProbeUpdateIdentity identity;
    ProbeSourceIdentity source;
    std::shared_ptr<NativeProbePublicationRegistry> registry;
    std::vector<NativeSpatialProbeElement> seed;
    std::shared_ptr<std::size_t> rejected;
    bool omitSimple=false;
    ProbePbrSourceDraw translated;
    chain_local::Read sourceRead;
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* target,D3D12_CPU_DESCRIPTOR_HANDLE rtv,
        const ReflectionProbeFaceObservation& observation,const ReflectionProbeGpuSourceInputs& environment) override
    {
        {
            const auto capture=chainCapture(observation,source,omitSimple);
            if(observation.phase==ReflectionProbeSourcePhase::Direct&&!observation.face)
                *rejected+=chainRegistryRejections(*registry,*capture,source,identity,environment);
            NativeProbeSourceResolution resolution; std::string diagnostic;
            const auto resolved=registry->resolve(*capture,source,identity,1,environment,resolution,&diagnostic);
            if(resolved!=NativeProbeRegistryCheck::Ready)std::cerr<<diagnostic<<std::endl;
            chainNeed(resolved==NativeProbeRegistryCheck::Ready&&resolution.ready(),
                "actual collector packet resolves stable identities to completed native publications");
            std::shared_ptr<const ProbePbrSourcePacket> packet;
            chainNeed(makeProbePbrSourcePacket(*capture,resolution,packet,&diagnostic)&&packet,
                "production transport adapter creates dual-batch source packet");
            chainNeed(SUCCEEDED(translated.create(device.Get(),queue.Get(),packet)),
                "actual translated source callback retains the transported packet");
            const auto result=translated.record(list,target,rtv,observation,environment);
            if(FAILED(result))std::cerr<<translated.diagnostics()<<std::endl;
            chainNeed(SUCCEEDED(result)&&translated.recorded()&&translated.feedbackBinding()&&
                translated.feedbackBinding()->validFor(device.Get(),list,observation.frame),
                "transported opaque and mask geometry executes with exact native phase feedback");
            chainNeed(translated.record(list,target,rtv,observation,environment)==E_UNEXPECTED,
                "transported source callback rejects replay");
        }
        sourceRead.record(device.Get(),list,target,D3D12_RESOURCE_STATE_RENDER_TARGET); return S_OK;
    }
};

struct ChainRun
{
    std::unique_ptr<ReflectionProbeGpuProducer> producer;
    ReflectionProbeNativeGeneration publication;
    std::vector<std::shared_ptr<ChainSource>> draws;
    std::array<std::vector<std::uint8_t>,12> source;
    std::array<std::vector<std::uint8_t>,36> radiance;
};

static ChainRun chainRun(ID3D12Device* device,ID3D12CommandQueue* queue,
    const std::vector<NativeSpatialProbeElement>& seed,unsigned ordinal,const std::filesystem::path& folder,
    const std::shared_ptr<std::size_t>& rejected)
{
    ChainRun result; result.producer=std::make_unique<ReflectionProbeGpuProducer>();
    ReflectionProbeUpdateConfig config; config.resolution=64; config.probeLevel=3;
    config.sourceDomain=ReflectionProbeSourceDomain::BoundedOpaqueGeometry;
    ReflectionProbeUpdateIdentity identity{900,901,30+ordinal,2000+ordinal,0,0};
    chainNeed(SUCCEEDED(result.producer->create(device,queue,identity,config)),"transport uses actual native producer");
    identity=result.producer->policy().identity();
    const auto source=chainStamp(identity.defaultProbe,17);
    auto registry=std::make_shared<NativeProbePublicationRegistry>();
    chainNeed(registry->reset(device,queue,900,901,1)==NativeProbeRegistryCheck::Ready,"transport registry owns actual backend scope");
    for(unsigned index:{0u,2u})
    {
        const auto& element=seed[index];
        chainNeed(registry->publish(chainStamp(element.expectedIdentity.defaultProbe,static_cast<std::int32_t>(element.cubeIndex)),
            element.expectedIdentity,element.publication.witness->config,element.publication)==NativeProbeRegistryCheck::Ready,
            "stable source registry retains complete native seed publication");
    }
    chain_pf::producerUntil(*result.producer,[&]{return result.producer->retired();});
    chainNeed(SUCCEEDED(result.producer->begin(1)),"transport source direct cycle starts after bootstrap retirement");
    for(unsigned phase=0;phase<2;++phase)
    {
        if(phase)chain_pf::producerUntil(*result.producer,[&]{return result.producer->policy().stage()==ReflectionProbeUpdateStage::BounceFaces;});
        for(unsigned face=0;face<6;++face)
        {
            auto draw=std::make_shared<ChainSource>(); draw->device=device; draw->queue=queue;
            draw->identity=identity; draw->source=source; draw->registry=registry; draw->seed=seed; draw->rejected=rejected;
            draw->omitSimple=ordinal==1;
            auto observation=chain_pf::producerObservation(config,1,phase,face); observation.origin={{0,0,0}};
            chainNeed(SUCCEEDED(result.producer->recordFace(observation,draw)),"actual producer executes each transported source face");
            result.draws.push_back(std::move(draw));
        }
    }
    chain_pf::producerUntil(*result.producer,[&]{return result.producer->published().valid()&&result.producer->retired();});
    result.publication=result.producer->published();
    for(unsigned index=0;index<12;++index)
    {
        result.source[index]=result.draws[index]->sourceRead.read();
        chain_pf::writeFile(folder/("case"+std::to_string(ordinal)+"-source"+std::to_string(index)+".bin"),result.source[index]);
    }
    CloudCommandContext reads;
    chainNeed(SUCCEEDED(reads.create(device,queue))&&SUCCEEDED(reads.begin()),"transport publication evidence caller list");
    std::array<chain_local::Read,36> radiance;
    for(unsigned face=0;face<6;++face)for(unsigned mip=0;mip<6;++mip)
        radiance[face*6+mip].record(device,reads.list(),result.publication.radiance.resource(),
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,mip+face*6);
    chainNeed(SUCCEEDED(reads.submit())&&SUCCEEDED(reads.wait(30000)),"transport publication evidence fence retires");
    for(unsigned index=0;index<36;++index)
    {
        result.radiance[index]=radiance[index].read();
        chain_pf::writeFile(folder/("case"+std::to_string(ordinal)+"-radiance"+std::to_string(index)+".bin"),result.radiance[index]);
    }
    return result;
}

static std::size_t chain(chain_pf::GPU& gpu,const std::filesystem::path& output)
{
    chainNeed(!std::filesystem::exists(output)&&std::filesystem::create_directories(output),"create-only transport chain evidence");
    auto shader=std::make_shared<chain_pf::ProducerPipeline>(gpu.device.Get());
    std::array<std::unique_ptr<ReflectionProbeGpuProducer>,2> producers;
    std::vector<NativeSpatialProbeElement> seed(3);
    ReflectionProbeUpdateConfig config; config.resolution=64; config.probeLevel=3;
    for(unsigned index=0;index<2;++index)
    {
        producers[index]=std::make_unique<ReflectionProbeGpuProducer>();
        ReflectionProbeUpdateIdentity identity{900,901,10+index,1000+index,0,0};
        chainNeed(SUCCEEDED(producers[index]->create(gpu.device.Get(),gpu.queue.Get(),identity,config)),
            "independent complete seed probe producer");
        auto publication=chain_bank::produce(*producers[index],gpu.device.Get(),shader,1,1+index*5);
        seed[index?2:0]={index?4u:0u,publication.witness->identity,publication};
    }
    seed[1].cubeIndex=17;
    auto rejected=std::make_shared<std::size_t>(0);
    const auto baseline=chainRun(gpu.device.Get(),gpu.queue.Get(),seed,0,output,rejected);
    const auto noSimple=chainRun(gpu.device.Get(),gpu.queue.Get(),seed,1,output,rejected);
    unsigned changedSource=0,changedRadiance=0;
    for(unsigned index=0;index<12;++index)if(baseline.source[index]!=noSimple.source[index])++changedSource;
    for(unsigned index=0;index<36;++index)if(baseline.radiance[index]!=noSimple.radiance[index])++changedRadiance;
    chainNeed(changedSource==12&&changedRadiance==36,"losing only native Simple geometry alters every source face and filtered subresource");
    chainNeed(*rejected>=5,"mixed actual-publication rejection controls executed");
    std::ofstream report(output/"report.json");
    report<<"{\"schema\":\"firedodo-native-probe-opaque-source-chain-v1\",\"status\":\"pass\","
        "\"cases\":2,\"sourceFacesPerCase\":12,\"radianceSubresourcesPerCase\":36,"
        "\"sourceResolution\":256,\"radianceResolution\":64,\"simpleGeometryChangedSourceFaces\":"<<changedSource
        <<",\"simpleGeometryChangedRadianceSubresources\":"<<changedRadiance
        <<",\"PBRInputGeometryUnchangedReported\":true,\"hardwareGPUExecuted\":true,"
        "\"liveViewerCaptureClaimed\":false,\"GLImageUploadsToNative\":0,\"fullSceneComplete\":false}\n";
    report.close();chainNeed(bool(report),"mixed source chain report committed");return *rejected;
}
}
