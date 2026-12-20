// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Included after the entrypoint-renamed local source fixture and pf::GPU.
#pragma once

#include "../firedodo_native_probe_publication_registry.h"
#include "../firedodo_native_probe_pbr_transport.h"

namespace shiny_chain_test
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
    const ProbeSourceIdentity& source,bool omitShiny)
{
    auto oldObservation=observation;ReflectionProbeUpdateConfig oldConfig;oldConfig.resolution=64;oldConfig.probeLevel=3;
    oldConfig.sourceDomain=ReflectionProbeSourceDomain::BoundedFullbrightGeometry;
    oldObservation.profile=reflectionProbeSourceProfile(oldConfig,observation.phase);
    const auto input=fullbright_chain_test::chainCapture(oldObservation,source,false);
    ProbePbrViewerCapture collector;
    chainNeed(collector.begin(input->source,3,ReflectionProbeSourceDomain::BoundedShinyGeometry)&&
        collector.camera(input->source,observation),"actual collector begins original fullbright shiny source");
    for(const auto& batch:input->batches)
        chainNeed(collector.capture(batch.geometry,batch.view,batch.drawn,batch.staticDraws,batch.riggedDraws,batch.paletteSkips),
            "unchanged PBR input retained in source shiny loss cases");
    for(unsigned family=0;family<2;++family)
    {
        const auto& batch=input->simpleBatches[family];
        chainNeed(collector.captureSimple(family?TexturedMeshMode::AlphaMask:TexturedMeshMode::OpaqueSimple,
            batch.geometry,batch.view,batch.drawn,batch.staticDraws,batch.riggedDraws,batch.paletteSkips),
            "unchanged Simple input retained in source shiny loss cases");
    }
    const auto& legacy=input->legacyBatch;
    chainNeed(collector.captureLegacy(legacy.geometry,legacy.view,legacy.drawn,legacy.staticDraws,legacy.riggedDraws,
        legacy.paletteSkips,legacy.seenPasses),"unchanged original Legacy material input retained in shiny loss cases");
    for(unsigned family=0;family<2;++family)
    {
        const auto& batch=input->fullbrightBatches[family];
        chainNeed(batch.drawn?collector.captureFullbright(family!=0,batch.geometry,batch.view,batch.physicalDraws,
            batch.staticPhysical,batch.riggedPhysical,batch.seenPhases):collector.emptyFullbright(family!=0,batch.seenPhases),
            "unchanged fullbright base/mask input retained in shiny loss cases");
    }
    if(omitShiny)chainNeed(collector.emptyShiny(3),"shiny loss control explicitly observes empty static and weighted phases");
    else
    {
        chain_local::Room room;std::array<shiny_source_test::Input,6> assets;std::array<FullbrightShinyDrawSource,6> draws;
        for(unsigned face=0;face<6;++face)
        {
            assets[face]=shiny_source_test::input(0,128);
            for(unsigned corner=0;corner<4;++corner)
            {
                auto& vertex=assets[face].vertices[corner];const auto& original=room.vertices[face][corner];
                vertex.position=original.position;for(auto& coordinate:vertex.position)coordinate*=.8f;
                vertex.normal=original.normal;vertex.uv=original.uv;
                vertex.color={{130,230,70,128}};
            }
            draws[face]=assets[face].source(98100+face);
        }
        FullbrightShinySnapshot geometry;
        chainNeed(geometry.capture({observation.frame,1,98200,1},draws.data(),draws.size())==GrassCheck::Ready,
            "actual six shiny walls preserve original normal maps, strength and diffuse assets");
        chainNeed(collector.captureShiny(geometry,room.view(observation),input->pbr.environmentTransform,6,6,0,3),
            "actual collector owns original shiny source and both completed physical phases");
    }
    chainNeed(collector.lighting(input->selection,input->lighting,input->pbr)&&collector.finish(input->source,input->selection),
        "actual collector seals original complete shiny source with native feedback selector metadata");return collector.sealed();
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
    bad=capture;bad.fullbrightBatches[0].observed=false;reject(bad,"missing-fullbright-base");
    bad=capture;bad.fullbrightBatches[1].seenPhases=1;reject(bad,"missing-fullbright-mask-rigged-phase");
    bad=capture;++bad.fullbrightBatches[0].physicalDraws;reject(bad,"fullbright-physical-census");
    bad=capture;bad.fullbrightBatches[0].view.width=123;reject(bad,"fullbright-source-camera");
    bad=capture;
    for(auto& batch:bad.batches){batch={};batch.observed=true;}
    for(auto& batch:bad.simpleBatches){batch={};batch.observed=true;}
    bad.legacyBatch={};bad.legacyBatch.observed=true;bad.legacyBatch.seenPasses=0xffffff;
    for(auto& batch:bad.fullbrightBatches){batch={};batch.observed=true;batch.seenPhases=3;}
    bad.shinyBatch={};bad.shinyBatch.observed=true;bad.shinyBatch.seenPhases=3;
    bad.payloadBytes=0;
    for(const auto* image:{&bad.pbr.brdf,&bad.pbr.legacyLightFunc})for(const auto& mip:image->mips)bad.payloadBytes+=mip.bytes.size();
    reject(bad,"fully-observed-but-all-empty-source");
    bad=capture;bad.shinyBatch.observed=false;reject(bad,"missing-shiny-source");
    bad=capture;bad.shinyBatch.seenPhases=1;reject(bad,"missing-shiny-weighted-phase");
    bad=capture;++bad.shinyBatch.physicalDraws;reject(bad,"shiny-physical-census");
    bad=capture;bad.shinyBatch.view.width=123;reject(bad,"shiny-source-camera");
    bad=capture;bad.shinyBatch.environmentTransform[0]=.7f;reject(bad,"shiny-source-environment-transform");
    for(unsigned residue=0;residue<5;++residue)
    {
        bad=capture;bad.config.sourceDomain=ReflectionProbeSourceDomain::BoundedFullbrightGeometry;
        bad.camera.profile=reflectionProbeSourceProfile(bad.config,bad.camera.phase);bad.shinyBatch={};
        if(residue==0)bad.shinyBatch.observed=true;if(residue==1)bad.shinyBatch.seenPhases=3;
        if(residue==2)bad.shinyBatch.drawn=1;if(residue==3)bad.shinyBatch.environmentTransform[0]=1;
        if(residue==4)bad.shinyBatch.geometry=shiny_source_test::batch(.5f,capture.source.frame,128,0,capture.camera.extent.width).geometry;
        NativeProbeSourceResolution result;std::string diagnostic;
        chainNeed(registry.resolve(bad,source,identity,1,inputs,result,&diagnostic)==NativeProbeRegistryCheck::InvalidCapture&&
            !result.ready()&&result.elements.empty(),"old source domain rejects every shiny residue kind with exact InvalidCapture and empty output");++rejected;
    }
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
    bool omitShiny=false;
    ProbePbrSourceDraw translated;
    chain_local::Read sourceRead;
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* target,D3D12_CPU_DESCRIPTOR_HANDLE rtv,
        const ReflectionProbeFaceObservation& observation,const ReflectionProbeGpuSourceInputs& environment) override
    {
        {
            const auto capture=chainCapture(observation,source,omitShiny);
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
    config.sourceDomain=ReflectionProbeSourceDomain::BoundedShinyGeometry;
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
            draw->omitShiny=ordinal==1;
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
    chainNeed(changedSource==12&&changedRadiance==36,"losing only native Shiny geometry alters every source face and filtered subresource");
    chainNeed(*rejected>=5,"mixed actual-publication rejection controls executed");
    std::ofstream report(output/"report.json");
    report<<"{\"schema\":\"firedodo-native-probe-shiny-source-chain-v1\",\"status\":\"pass\","
        "\"cases\":2,\"sourceFacesPerCase\":12,\"radianceSubresourcesPerCase\":36,"
        "\"sourceResolution\":256,\"radianceResolution\":64,\"shinyGeometryChangedSourceFaces\":"<<changedSource
        <<",\"shinyGeometryChangedRadianceSubresources\":"<<changedRadiance
        <<",\"MaterialAndFullbrightInputGeometryUnchangedReported\":true,\"hardwareGPUExecuted\":true,"
        "\"liveViewerCaptureClaimed\":false,\"GLImageUploadsToNative\":0,\"fullSceneComplete\":false}\n";
    report.close();chainNeed(bool(report),"mixed source chain report committed");return *rejected;
}
}
