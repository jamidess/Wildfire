// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Included after the entrypoint-renamed local source fixture and pf::GPU.
#pragma once

#include "../firedodo_native_probe_publication_registry.h"
#include "../firedodo_native_probe_pbr_transport.h"

namespace material_chain_test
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
    const ProbeSourceIdentity& source,bool omitLegacy)
{
    auto oldObservation=observation;
    auto oldConfig=ReflectionProbeUpdateConfig{};oldConfig.resolution=64;oldConfig.probeLevel=3;
    oldConfig.sourceDomain=ReflectionProbeSourceDomain::BoundedOpaqueGeometry;
    oldObservation.profile=reflectionProbeSourceProfile(oldConfig,observation.phase);
    const auto input=opaque_chain_test::chainCapture(oldObservation,source,false);
    ProbePbrViewerCapture collector;
    chainNeed(collector.begin(input->source,3,ReflectionProbeSourceDomain::BoundedMaterialGeometry)&&
        collector.camera(input->source,observation),"actual collector begins native bounded material source camera");
    for(const auto& batch:input->batches)
        chainNeed(collector.capture(batch.geometry,batch.view,batch.drawn,batch.staticDraws,batch.riggedDraws,batch.paletteSkips),
            "unchanged PBR central patches captured in material source");
    for(unsigned family=0;family<2;++family)
    {
        const auto& batch=input->simpleBatches[family];
        chainNeed(collector.captureSimple(family?TexturedMeshMode::AlphaMask:TexturedMeshMode::OpaqueSimple,
            batch.geometry,batch.view,batch.drawn,batch.staticDraws,batch.riggedDraws,batch.paletteSkips),
            "unchanged Simple room remains in both native material cases");
    }
    if(omitLegacy)chainNeed(collector.emptyLegacy(0),"legacy loss control explicitly observes complete empty pool");
    else
    {
        chain_local::Room room;
        std::array<material_source_test::LegacyInput,6> assets;
        std::array<LegacyMaterialDrawSource,6> draws;
        for(unsigned face=0;face<6;++face)
        {
            // This sensitivity control needs meaningful direct RGB even on
            // room walls facing away from sunlight. Stock emissive alpha=1
            // provides that witness without changing retained Simple/PBR data.
            // Opaque/mask ordering and depth have independent composition cases.
            const auto mode=LegacyMaterialAlphaMode::Emissive;
            assets[face]=material_source_test::legacyInput(mode,0,false);
            assets[face].textures[0].mips[0]={1,1,{190,90,130,255}};
            assets[face].textures[0].revision=skyTextureContentRevision(assets[face].textures[0]);
            for(unsigned corner=0;corner<4;++corner)
            {
                auto& output=assets[face].vertices[corner];const auto& vertex=room.vertices[face][corner];
                output.position=vertex.position;
                // Keep the actual Legacy surface in front of the unchanged
                // SIMPLE room; its later alpha-mask pass must retain stock
                // depth/order rather than erase a coplanar sensitivity witness.
                for(auto& coordinate:output.position)coordinate*=.9f;
                output.normal=vertex.normal;
                output.uv[0]=vertex.uv;output.uv[1]={{1-vertex.uv[0],vertex.uv[1]}};
                output.uv[2]={{vertex.uv[1],vertex.uv[0]}};
                output.tangent=face/2==0?std::array<float,4>{{0,1,0,1}}:std::array<float,4>{{1,0,0,1}};
            }
            draws[face]=assets[face].source(83000+face);
        }
        LegacyMaterialSnapshot geometry;
        chainNeed(geometry.capture({observation.frame,1,83100,1},draws.data(),draws.size())==GrassCheck::Ready,
            "all six original emissive material room walls preserve actual normal/spec maps");
        chainNeed(collector.captureLegacy(geometry,room.view(observation),6,6,0,0,0xffffff),
            "actual collector owns complete 24-pass legacy material census");
    }
    chainNeed(collector.lighting(input->selection,input->lighting,input->pbr)&&collector.finish(input->source,input->selection),
        "actual collector seals material source with unchanged selector and original lookup");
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
    bad=capture;++bad.legacyBatch.drawn;reject(bad,"material-census");
    bad=capture;bad.legacyBatch.observed=false;reject(bad,"missing-material-pool");
    bad=capture;bad.legacyBatch.seenPasses=0xfffffe;reject(bad,"missing-material-static-pass");
    bad=capture;bad.legacyBatch.view.width=123;reject(bad,"malformed-material-camera");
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
    bool omitLegacy=false;
    ProbePbrSourceDraw translated;
    chain_local::Read sourceRead;
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* target,D3D12_CPU_DESCRIPTOR_HANDLE rtv,
        const ReflectionProbeFaceObservation& observation,const ReflectionProbeGpuSourceInputs& environment) override
    {
        {
            const auto capture=chainCapture(observation,source,omitLegacy);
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
    config.sourceDomain=ReflectionProbeSourceDomain::BoundedMaterialGeometry;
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
            draw->omitLegacy=ordinal==1;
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
    chainNeed(changedSource==12&&changedRadiance==36,"losing only native Legacy geometry alters every source face and filtered subresource");
    chainNeed(*rejected>=5,"mixed actual-publication rejection controls executed");
    std::ofstream report(output/"report.json");
    report<<"{\"schema\":\"firedodo-native-probe-material-source-chain-v1\",\"status\":\"pass\","
        "\"cases\":2,\"sourceFacesPerCase\":12,\"radianceSubresourcesPerCase\":36,"
        "\"sourceResolution\":256,\"radianceResolution\":64,\"legacyGeometryChangedSourceFaces\":"<<changedSource
        <<",\"legacyGeometryChangedRadianceSubresources\":"<<changedRadiance
        <<",\"PBRAndSimpleInputGeometryUnchangedReported\":true,\"hardwareGPUExecuted\":true,"
        "\"liveViewerCaptureClaimed\":false,\"GLImageUploadsToNative\":0,\"fullSceneComplete\":false}\n";
    report.close();chainNeed(bool(report),"mixed source chain report committed");return *rejected;
}
}
