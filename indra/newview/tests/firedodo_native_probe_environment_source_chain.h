// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Included after the entrypoint-renamed local source fixture and pf::GPU.
#pragma once

#include "../firedodo_native_probe_publication_registry.h"
#include "../firedodo_native_probe_pbr_transport.h"

namespace environment_chain_test
{
// Diagnostic images use explicit channel codes instead of an untyped binary
// blob. This retains every original packed GPU bit while making the on-disk
// artifact human-readable. No quarantined artifact is read or reconstructed.
static std::string radianceImageJson(const std::vector<std::uint8_t>& bytes,unsigned caseIndex,unsigned index)
{
    if(caseIndex>=5 || index>=36)throw std::invalid_argument("radiance image case/subresource");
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

static std::array<std::array<float,3>,4> patch(const chain_local::Room& room,unsigned face,float centerA,float centerB)
{
    std::array<std::array<float,3>,4> result;const unsigned axis=face/2,a=(axis+1)%3,b=(axis+2)%3;
    for(unsigned corner=0;corner<4;++corner)
    {result[corner]=room.vertices[face][corner].position;result[corner][axis]*=.8f;
        result[corner][a]=centerA+room.vertices[face][corner].position[a]*.175f;
        result[corner][b]=centerB+room.vertices[face][corner].position[b]*.175f;}
    return result;
}
static ProbeEnvironmentBatch chainEnvironment(const ReflectionProbeFaceObservation& observation,unsigned omission)
{
    namespace env=environment_source_test;auto result=env::emptyEnvironment(observation);
    if(omission!=1)env::addSky(result,observation,true);
    chain_local::Room room;const auto view=room.view(observation);
    std::vector<std::array<std::array<float,3>,4>> terrain,grass,trees;std::vector<std::array<float,3>> normals;
    for(unsigned face=0;face<6;++face)
    {terrain.push_back(patch(room,face,-1.8f,-1.8f));grass.push_back(patch(room,face,1.8f,-1.8f));
        trees.push_back(patch(room,face,-1.8f,1.8f));normals.push_back(room.vertices[face][0].normal);}
    if(omission!=2){result.terrain.push_back(env::terrainBatch(observation.frame,false,terrain,normals,view));env::setCensus(result,ProbeEnvironmentFamily::Terrain,6);}
    if(omission!=3){result.grass.push_back(env::grassBatch(observation.frame,grass,normals,view,true));env::setCensus(result,ProbeEnvironmentFamily::Grass,6);}
    if(omission!=4){result.trees.push_back(env::treeBatch(observation.frame,trees,normals,view,true));env::setCensus(result,ProbeEnvironmentFamily::Tree,6);}
    chainNeed(probeEnvironmentBatchValid(result,observation),"complete original environment family census, camera and assets validate");return result;
}
static std::shared_ptr<const ProbePbrCapturedFace> chainCapture(const ReflectionProbeFaceObservation& observation,
    const ProbeSourceIdentity& source,unsigned omission)
{
    auto oldObservation=observation;ReflectionProbeUpdateConfig oldConfig;oldConfig.resolution=64;oldConfig.probeLevel=3;
    oldConfig.sourceDomain=ReflectionProbeSourceDomain::BoundedOpaqueGeometry;
    oldObservation.profile=reflectionProbeSourceProfile(oldConfig,observation.phase);
    const auto input=opaque_chain_test::chainCapture(oldObservation,source,false);
    ProbePbrViewerCapture collector;
    chainNeed(collector.begin(input->source,3,ReflectionProbeSourceDomain::BoundedEnvironmentGeometry)&&collector.camera(input->source,observation),
        "actual collector begins coherent open environment and object source");
    for(const auto& batch:input->batches)chainNeed(collector.capture(batch.geometry,batch.view,batch.drawn,batch.staticDraws,batch.riggedDraws,batch.paletteSkips),
        "unchanged original central PBR object patches retained in all environment loss cases");
    chain_local::Room room;auto image=opaque_source_test::simpleImage(false);image.mips[0].bytes[3]=255;image.revision=skyTextureContentRevision(image);
    std::array<std::array<GrassVertex,4>,6> vertices;std::array<GrassDrawSource,6> draws;
    const std::array<std::uint32_t,12> indices{{0,2,1,2,3,1,0,1,2,2,1,3}};
    for(unsigned face=0;face<6;++face)
    {
        const auto positions=patch(room,face,1.8f,1.8f);
        for(unsigned corner=0;corner<4;++corner)
        {auto& vertex=vertices[face][corner];vertex.position=positions[corner];vertex.normal=room.vertices[face][corner].normal;
            vertex.uv=room.vertices[face][corner].uv;vertex.color={{255,255,255,255}};}
        auto& draw=draws[face];draw.resource=111000+face;draw.revision=1;draw.vertices=vertices[face].data();draw.vertexCount=4;
        draw.indices=indices.data();draw.indexCount=indices.size();draw.texture=&image;
    }
    GrassSnapshot geometry;chainNeed(geometry.capture({observation.frame,1,111010,1},draws.data(),draws.size())==GrassCheck::Ready,"open object geometry owns original Simple images");
    chainNeed(collector.captureSimple(TexturedMeshMode::OpaqueSimple,geometry,room.view(observation),6,6,0,0)&&
        collector.emptySimple(TexturedMeshMode::AlphaMask,0)&&collector.emptyLegacy(0)&&
        collector.emptyFullbright(false,3)&&collector.emptyFullbright(true,3)&&collector.emptyShiny(3)&&collector.emptyBump(3)&&collector.emptyPostBump(3),
        "retained objects and all explicitly empty older source pools complete their real invocation census");
    chainNeed(collector.captureEnvironment(chainEnvironment(observation,omission)),"actual collector deep-owns all admitted original environment families");
    chainNeed(collector.lighting(input->selection,input->lighting,input->pbr)&&collector.finish(input->source,input->selection),
        "actual collector seals open source with native selector metadata and one material lighting pass");return collector.sealed();
}
static std::size_t chainRegistryRejections(NativeProbePublicationRegistry& registry,
    const ProbePbrCapturedFace& capture,const ProbeSourceIdentity& source,
    const ReflectionProbeUpdateIdentity& identity,const ReflectionProbeGpuSourceInputs& inputs)
{
    std::size_t rejected=0;
    const auto reject=[&](const ProbePbrCapturedFace& face,const char* label) {
        NativeProbeSourceResolution result;std::string diagnostic;const auto status=registry.resolve(face,source,identity,1,inputs,result,&diagnostic);
        if(status==NativeProbeRegistryCheck::Ready)std::cerr<<label<<std::endl;
        chainNeed(status==NativeProbeRegistryCheck::InvalidCapture&&!result.ready()&&result.elements.empty(),"environment registry rejects invalid owned source metadata without stale output");++rejected;
    };
    auto bad=capture;bad.environment.observed=false;reject(bad,"missing-environment");
    for(unsigned family=0;family<7;++family)
    {bad=capture;bad.environment.census[family].complete=false;reject(bad,"missing-environment-invocation");
        bad=capture;++bad.environment.census[family].drawn;reject(bad,"environment-physical-census");}
    bad=capture;++bad.environment.skyPolicy.frameId;reject(bad,"stale-environment-policy-frame");
    bad=capture;bad.environment.skyPolicy.classicMode=1;reject(bad,"environment-shared-lighting-mode");
    bad=capture;bad.environment.skyPolicy.extent.width=123;reject(bad,"wrong-environment-policy-extent");
    bad=capture;for(auto& batch:bad.batches)if(batch.geometry.ready())batch.view.clear[0]=.5f;
    for(auto& batch:bad.simpleBatches)if(batch.geometry.ready())batch.view.clear[0]=.5f;
    if(bad.legacyBatch.geometry.ready())bad.legacyBatch.view.clear[0]=.5f;
    if(bad.bumpBatch.geometry.ready())bad.bumpBatch.view.clear[0]=.5f;
    for(auto& batch:bad.fullbrightBatches)if(batch.geometry.ready())batch.view.clear[0]=.5f;
    if(bad.shinyBatch.geometry.ready())bad.shinyBatch.view.clear[0]=.5f;
    if(bad.postBumpBatch.geometry.ready())bad.postBumpBatch.view.clear[0]=.5f;
    reject(bad,"simultaneous-nonzero-object-source-clears");
    if(!capture.environment.terrain.empty()){bad=capture;bad.environment.terrain[0].view.width=123;reject(bad,"terrain-camera");}
    if(!capture.environment.grass.empty()){bad=capture;bad.environment.grass[0].view.clear[0]=.5f;reject(bad,"grass-distinct-clear");}
    if(!capture.environment.trees.empty()){bad=capture;bad.environment.trees[0].view.matrices.clear();reject(bad,"tree-missing-camera");}
    for(unsigned residue=0;residue<3;++residue)
    {bad=capture;bad.config.sourceDomain=ReflectionProbeSourceDomain::BoundedBumpGeometry;bad.camera.profile=reflectionProbeSourceProfile(bad.config,bad.camera.phase);
        bad.environment={};if(residue==0)bad.environment.observed=true;if(residue==1)bad.environment.skyPolicy.frameId=capture.source.frame;
        if(residue==2)bad.environment.census[0].complete=true;reject(bad,"old-domain-environment-residue");}
    bad=capture;for(auto& batch:bad.batches){batch={};batch.observed=true;}for(auto& batch:bad.simpleBatches){batch={};batch.observed=true;}
    bad.legacyBatch={};bad.legacyBatch.observed=true;bad.legacyBatch.seenPasses=0xffffff;
    for(auto& batch:bad.fullbrightBatches){batch={};batch.observed=true;batch.seenPhases=3;}
    bad.shinyBatch={};bad.shinyBatch.observed=true;bad.shinyBatch.seenPhases=3;bad.bumpBatch={};bad.bumpBatch.observed=true;bad.bumpBatch.seenPhases=3;
    bad.postBumpBatch={};bad.postBumpBatch.observed=true;bad.postBumpBatch.seenPhases=3;bad.environment=environment_source_test::emptyEnvironment(capture.camera);
    bad.payloadBytes=0;for(const auto* image:{&bad.pbr.brdf,&bad.pbr.legacyLightFunc})for(const auto& mip:image->mips)bad.payloadBytes+=mip.bytes.size();
    reject(bad,"all-observed-source-families-empty");return rejected;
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
    config.sourceDomain=ReflectionProbeSourceDomain::BoundedEnvironmentGeometry;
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
    std::array<ChainRun,5> runs;
    for(unsigned ordinal=0;ordinal<runs.size();++ordinal)runs[ordinal]=chainRun(gpu.device.Get(),gpu.queue.Get(),seed,ordinal,output,rejected);
    std::array<unsigned,4> changedSource{},changedRadiance{};
    for(unsigned ordinal=1;ordinal<runs.size();++ordinal)
    {
        for(unsigned index=0;index<12;++index)if(runs[0].source[index]!=runs[ordinal].source[index])++changedSource[ordinal-1];
        for(unsigned index=0;index<36;++index)if(runs[0].radiance[index]!=runs[ordinal].radiance[index])++changedRadiance[ordinal-1];
        chainNeed(changedSource[ordinal-1]==12&&changedRadiance[ordinal-1]==36,"each omitted environment family changes all12 actual source faces and36 numeric filtered images");
    }
    std::ofstream report(output/"report.json");
    report<<"{\"schema\":\"firedodo-native-probe-environment-source-chain-v1\",\"status\":\"pass\","
        "\"radianceEncoding\":\"firedodo-r11g11b10-image-v1\",\"cases\":5,\"sourceFacesPerCase\":12,\"radianceSubresourcesPerCase\":36,"
        "\"sourceResolution\":256,\"radianceResolution\":64,\"ObjectInputGeometryUnchangedReported\":true,"
        "\"hardwareGPUExecuted\":true,\"liveViewerCaptureClaimed\":false,\"GLImageUploadsToNative\":0,\"fullSceneComplete\":false,";
    const std::array<const char*,4> families{{"sky","terrain","grass","tree"}};
    for(unsigned index=0;index<families.size();++index)
    {if(index)report<<',';report<<'\"'<<families[index]<<"LossChangedSourceFaces\":"<<changedSource[index]<<",\""<<families[index]<<"LossChangedRadianceSubresources\":"<<changedRadiance[index];}
    report<<"}\n";report.close();chainNeed(bool(report),"coherent environment source chain report committed");return *rejected;
}
}
