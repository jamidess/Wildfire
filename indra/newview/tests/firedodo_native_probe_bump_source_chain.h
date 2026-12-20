// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Included after the entrypoint-renamed local source fixture and pf::GPU.
#pragma once

#include "../firedodo_native_probe_publication_registry.h"
#include "../firedodo_native_probe_pbr_transport.h"

namespace bump_chain_test
{
// Diagnostic images use explicit channel codes instead of an untyped binary
// blob. This retains every original packed GPU bit while making the on-disk
// artifact human-readable. No quarantined artifact is read or reconstructed.
static std::string radianceImageJson(const std::vector<std::uint8_t>& bytes,unsigned caseIndex,unsigned index)
{
    if(caseIndex>=3 || index>=36)throw std::invalid_argument("radiance image case/subresource");
    const unsigned side=64u>>(index%6),face=index/6,mip=index%6;
    if(bytes.size()!=static_cast<std::size_t>(side)*side*4)
        throw std::invalid_argument("radiance image extent/byte count");
    std::string text="{\"schema\":\"firedodo-r11g11b10-image-v1\",\"format\":\"DXGI_FORMAT_R11G11B10_FLOAT\",\"case\":"+
        std::to_string(caseIndex)+",\"face\":"+std::to_string(face)+",\"mip\":"+std::to_string(mip)+
        ",\"width\":"+std::to_string(side)+",\"height\":"+std::to_string(side)+
        ",\"pixelOrder\":\"row-major-yx\",\"pixels\":[\n";
    text.reserve(1024+24*side*side);
    for(std::size_t at=0;at<bytes.size();at+=4)
    {
        const std::uint32_t word=std::uint32_t(bytes[at]) | (std::uint32_t(bytes[at+1])<<8) |
            (std::uint32_t(bytes[at+2])<<16) | (std::uint32_t(bytes[at+3])<<24);
        if(at)text+=",\n";
        text+="["+std::to_string(word&2047u)+","+std::to_string((word>>11)&2047u)+","+
            std::to_string((word>>22)&1023u)+"]";
    }
    text+="\n]}\n";return text;
}
static void writeRadianceImageJson(const std::filesystem::path& path,const std::vector<std::uint8_t>& bytes,
    unsigned caseIndex,unsigned index)
{
    const auto text=radianceImageJson(bytes,caseIndex,index);
    if(std::filesystem::exists(path))throw std::runtime_error("radiance image output already exists");
    std::ofstream output;output.exceptions(std::ios::failbit|std::ios::badbit);
    output.open(path,std::ios::binary);output.write(text.data(),static_cast<std::streamsize>(text.size()));output.close();
}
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
    const ProbeSourceIdentity& source,unsigned omission)
{
    auto oldObservation=observation;ReflectionProbeUpdateConfig oldConfig;oldConfig.resolution=64;oldConfig.probeLevel=3;
    oldConfig.sourceDomain=ReflectionProbeSourceDomain::BoundedShinyGeometry;
    oldObservation.profile=reflectionProbeSourceProfile(oldConfig,observation.phase);
    const auto input=shiny_chain_test::chainCapture(oldObservation,source,false);
    ProbePbrViewerCapture collector;
    chainNeed(collector.begin(input->source,3,ReflectionProbeSourceDomain::BoundedBumpGeometry)&&collector.camera(input->source,observation),
        "actual collector begins coherent deferred BUMP and POST_BUMP source");
    for(const auto& batch:input->batches)chainNeed(collector.capture(batch.geometry,batch.view,batch.drawn,batch.staticDraws,batch.riggedDraws,batch.paletteSkips),"unchanged original PBR source retained");
    for(unsigned family=0;family<2;++family)
    {const auto& batch=input->simpleBatches[family];chainNeed(collector.captureSimple(family?TexturedMeshMode::AlphaMask:TexturedMeshMode::OpaqueSimple,
        batch.geometry,batch.view,batch.drawn,batch.staticDraws,batch.riggedDraws,batch.paletteSkips),"unchanged original Simple source retained");}
    const auto& legacy=input->legacyBatch;chainNeed(collector.captureLegacy(legacy.geometry,legacy.view,legacy.drawn,legacy.staticDraws,legacy.riggedDraws,
        legacy.paletteSkips,legacy.seenPasses),"unchanged original Legacy material source retained");
    for(unsigned family=0;family<2;++family)
    {const auto& batch=input->fullbrightBatches[family];chainNeed(batch.drawn?collector.captureFullbright(family!=0,batch.geometry,batch.view,
        batch.physicalDraws,batch.staticPhysical,batch.riggedPhysical,batch.seenPhases):collector.emptyFullbright(family!=0,batch.seenPhases),"unchanged original fullbright source retained");}
    const auto& shiny=input->shinyBatch;chainNeed(collector.captureShiny(shiny.geometry,shiny.view,shiny.environmentTransform,
        shiny.physicalDraws,shiny.staticPhysical,shiny.riggedPhysical,shiny.seenPhases),"unchanged native shiny source retained");
    chain_local::Room room;
    if(omission==1)chainNeed(collector.emptyBump(3),"deferred BUMP loss explicitly observes empty static/weighted source phases");
    else
    {
        std::array<material_source_test::LegacyInput,6> assets;std::array<LegacyMaterialDrawSource,6> draws;
        for(unsigned face=0;face<6;++face)
        {
            assets[face]=bump_source_test::bumpInput(0);
            for(unsigned corner=0;corner<4;++corner)
            {auto& output=assets[face].vertices[corner];const auto& original=room.vertices[face][corner];output.position=original.position;
                for(unsigned axis=0;axis<3;++axis)output.position[axis]*=axis==face/2?.75f:.75f*.35f;
                output.normal=original.normal;output.uv[0]=original.uv;
                output.tangent=face/2==0?std::array<float,4>{{0,1,0,1}}:std::array<float,4>{{1,0,0,1}};}
            draws[face]=assets[face].source(100500+face);draws[face].textures[2]=draws[face].textures[0];
        }
        LegacyMaterialSnapshot geometry;chainNeed(geometry.capture({observation.frame,1,100510,1},draws.data(),draws.size())==GrassCheck::Ready&&validBumpSnapshot(geometry),
            "six original deferred BUMP central patches remain in front of unchanged shiny room");
        chainNeed(collector.captureBump(geometry,room.view(observation),6,6,0,3),"actual collector owns dedicated deferred BUMP source census");
    }
    if(omission==2)chainNeed(collector.emptyPostBump(3),"POST_BUMP loss explicitly observes empty static/weighted source phases");
    else
    {
        std::array<bump_source_test::PostInput,6> assets;std::array<PostBumpDrawSource,6> draws;
        for(unsigned face=0;face<6;++face)
        {assets[face]=bump_source_test::postInput(0);for(unsigned corner=0;corner<4;++corner)
            {auto& output=assets[face].vertices[corner];const auto& original=room.vertices[face][corner];output.position=original.position;
                for(auto& coordinate:output.position)coordinate*=.8f;output.uv0=original.uv;output.uv1={{1-original.uv[0],original.uv[1]}};}
            draws[face]=assets[face].source(100520+face);}
        PostBumpSnapshot geometry;chainNeed(geometry.capture({observation.frame,1,100530,1},draws.data(),draws.size())==GrassCheck::Ready,
            "six original dual-UV emboss walls preserve source-safe blend and explicit depth-unit fixture");
        chainNeed(collector.capturePostBump(geometry,room.view(observation),6,6,0,3),"actual collector owns POST_BUMP physical source census");
    }
    chainNeed(collector.lighting(input->selection,input->lighting,input->pbr)&&collector.finish(input->source,input->selection),
        "actual collector seals original coherent deferred/forward bump source");return collector.sealed();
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
    bad.bumpBatch={};bad.bumpBatch.observed=true;bad.bumpBatch.seenPhases=3;bad.postBumpBatch={};bad.postBumpBatch.observed=true;bad.postBumpBatch.seenPhases=3;
    bad.payloadBytes=0;
    for(const auto* image:{&bad.pbr.brdf,&bad.pbr.legacyLightFunc})for(const auto& mip:image->mips)bad.payloadBytes+=mip.bytes.size();
    reject(bad,"fully-observed-but-all-empty-source");
    for(unsigned family=0;family<2;++family)
    {
        for(unsigned mutation=0;mutation<4;++mutation)
        {
            bad=capture;
            if(!family){if(mutation==0)bad.bumpBatch.observed=false;if(mutation==1)bad.bumpBatch.seenPhases=1;
                if(mutation==2)++bad.bumpBatch.drawn;if(mutation==3)bad.bumpBatch.view.width=123;}
            else {if(mutation==0)bad.postBumpBatch.observed=false;if(mutation==1)bad.postBumpBatch.seenPhases=1;
                if(mutation==2)++bad.postBumpBatch.drawn;if(mutation==3)bad.postBumpBatch.view.width=123;}
            reject(bad,"deferred-or-post-bump-census-phase-camera");
        }
        for(unsigned residue=0;residue<3;++residue)
        {
            bad=capture;bad.config.sourceDomain=ReflectionProbeSourceDomain::BoundedShinyGeometry;
            bad.camera.profile=reflectionProbeSourceProfile(bad.config,bad.camera.phase);bad.bumpBatch={};bad.postBumpBatch={};
            if(!family){if(residue==0)bad.bumpBatch.geometry=bump_source_test::bumpBatch(.5f,capture.source.frame,0,capture.camera.extent.width).geometry;
                if(residue==1){bad.bumpBatch.observed=true;bad.bumpBatch.seenPhases=3;bad.bumpBatch.view.width=123;}
                if(residue==2){bad.bumpBatch.observed=true;bad.bumpBatch.seenPhases=3;bad.bumpBatch.view.clear[0]=.5f;}}
            else {if(residue==0)bad.postBumpBatch.geometry=bump_source_test::postBatch(.5f,capture.source.frame,0,capture.camera.extent.width).geometry;
                if(residue==1){bad.postBumpBatch.observed=true;bad.postBumpBatch.seenPhases=3;bad.postBumpBatch.view.width=123;}
                if(residue==2){bad.postBumpBatch.observed=true;bad.postBumpBatch.seenPhases=3;bad.postBumpBatch.view.clear[0]=.5f;}}
            NativeProbeSourceResolution result;std::string diagnostic;
            chainNeed(registry.resolve(bad,source,identity,1,inputs,result,&diagnostic)==NativeProbeRegistryCheck::InvalidCapture&&
                !result.ready()&&result.elements.empty(),"old source domain refuses geometry-only or stale empty observed bump residues and clears output");++rejected;
        }
    }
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
    unsigned omission=0;
    ProbePbrSourceDraw translated;
    chain_local::Read sourceRead;
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* target,D3D12_CPU_DESCRIPTOR_HANDLE rtv,
        const ReflectionProbeFaceObservation& observation,const ReflectionProbeGpuSourceInputs& environment) override
    {
        {
            const auto capture=chainCapture(observation,source,omission);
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
    config.sourceDomain=ReflectionProbeSourceDomain::BoundedBumpGeometry;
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
            draw->omission=ordinal;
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
        writeRadianceImageJson(folder/("case"+std::to_string(ordinal)+"-radiance"+std::to_string(index)+".json"),
            result.radiance[index],ordinal,index);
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
    const auto noBump=chainRun(gpu.device.Get(),gpu.queue.Get(),seed,1,output,rejected);
    const auto noPost=chainRun(gpu.device.Get(),gpu.queue.Get(),seed,2,output,rejected);
    unsigned bumpSource=0,bumpRadiance=0,postSource=0,postRadiance=0;
    for(unsigned index=0;index<12;++index){if(baseline.source[index]!=noBump.source[index])++bumpSource;if(baseline.source[index]!=noPost.source[index])++postSource;}
    for(unsigned index=0;index<36;++index){if(baseline.radiance[index]!=noBump.radiance[index])++bumpRadiance;if(baseline.radiance[index]!=noPost.radiance[index])++postRadiance;}
    chainNeed(bumpSource==12&&bumpRadiance==36&&postSource==12&&postRadiance==36,"each independently omitted bump family changes every actual source face and filtered subresource");
    chainNeed(*rejected>=5,"mixed actual-publication rejection controls executed");
    std::ofstream report(output/"report.json");
    report<<"{\"schema\":\"firedodo-native-probe-bump-source-chain-v2\",\"status\":\"pass\","
        "\"radianceEncoding\":\"firedodo-r11g11b10-image-v1\","
        "\"cases\":3,\"sourceFacesPerCase\":12,\"radianceSubresourcesPerCase\":36,"
        "\"sourceResolution\":256,\"radianceResolution\":64,\"bumpLossChangedSourceFaces\":"<<bumpSource
        <<",\"bumpLossChangedRadianceSubresources\":"<<bumpRadiance<<",\"postBumpLossChangedSourceFaces\":"<<postSource
        <<",\"postBumpLossChangedRadianceSubresources\":"<<postRadiance
        <<",\"MaterialFullbrightShinyInputGeometryUnchangedReported\":true,\"hardwareGPUExecuted\":true,"
        "\"liveViewerCaptureClaimed\":false,\"GLImageUploadsToNative\":0,\"fullSceneComplete\":false}\n";
    report.close();chainNeed(bool(report),"mixed source chain report committed");return *rejected;
}
}
