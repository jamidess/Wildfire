// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Included after the entrypoint-renamed local source fixture and pf::GPU.
#pragma once

#include "../firedodo_native_probe_publication_registry.h"
#include "../firedodo_native_probe_pbr_transport.h"

namespace transport_test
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
    const ProbeSourceIdentity& source,bool zeroOwnIrradiance)
{
    const auto spatial=chain_local::volume(observation,zeroOwnIrradiance);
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
    pbr.radiance.clear(); pbr.irradiance.clear(); pbr.legacyLightFunc={};
    pbr.inverseProjection=terrainLightingInverseProjection(observation.projection);
    pbr.environmentTransform=spatial.environmentTransform(); pbr.maxProbeLod=5;
    const auto& global=selection.volume.influences()[0];
    pbr.radianceScale=global.parameters[1]; pbr.irradianceScale=global.parameters[0];
    pbr.defaultProbeRadius=global.sphere[3];
    std::copy_n(global.sphere.begin(),3,pbr.defaultProbeCenterEye.begin());
    TerrainLightingParameters lighting; lighting.sunlight={{.4f,.5f,.65f}};
    lighting.ambient={{.2f,.15f,.1f}}; lighting.preExposure=1;
    ProbePbrViewerCapture collector;
    chainNeed(collector.begin(context,3)&&collector.camera(context,observation),"actual bounded collector source/camera begin");
    chain_local::Room room;
    auto view=room.view(observation); view.matrices.resize(3);
    const auto opaque=chainRoomBatch(room,observation.frame,PbrMeshMode::Opaque);
    const auto mask=chainRoomBatch(room,observation.frame,PbrMeshMode::AlphaMask);
    chainNeed(collector.capture(opaque,view,3,3,0,0)&&collector.capture(mask,view,3,3,0,0),
        "actual collector owns both nonempty physical PBR batches");
    chainNeed(collector.lighting(selection,lighting,pbr)&&collector.finish(context,selection),
        "actual collector seals observed selector lighting and complete bounded census");
    chainNeed(collector.sealed()&&collector.sealed()->batches[0].drawn==3&&
        collector.sealed()->batches[1].drawn==3,"sealed packet contains three opaque and three mask draws");
    return collector.sealed();
}

static std::size_t chainRegistryRejections(NativeProbePublicationRegistry& registry,
    ID3D12Device* device,ID3D12CommandQueue* queue,const ProbePbrCapturedFace& captured,
    const ProbeSourceIdentity& source,const ReflectionProbeUpdateIdentity& producer,
    const ReflectionProbeGpuSourceInputs& environment,const std::vector<NativeSpatialProbeElement>& seed)
{
    std::size_t rejected=0;
    const auto reject=[&](const char* control,const NativeProbePublicationRegistry& owner,const ProbePbrCapturedFace& face,
        const ProbeSourceIdentity& stamp,const ReflectionProbeUpdateIdentity& identity,Id generation,
        const ReflectionProbeGpuSourceInputs& inputs) {
        NativeProbeSourceResolution output; std::string diagnostic;
        const auto status=owner.resolve(face,stamp,identity,generation,inputs,output,&diagnostic);
        const bool valid=status!=NativeProbeRegistryCheck::Ready&&!output.ready()&&output.elements.empty()&&
            output.sources.empty()&&!output.volume.ready();
        if(!valid)std::cerr<<"registry rejection control "<<control<<": status="<<static_cast<unsigned>(status)
            <<" diagnostic="<<diagnostic<<std::endl;
        chainNeed(valid,"invalid registry admission rejects without a partial bank");
        ++rejected;
        return status;
    };
    NativeProbePublicationRegistry empty;
    reject("unconfigured",empty,captured,source,producer,1,environment);
    chainNeed(empty.reset(device,queue,900,901,1)==NativeProbeRegistryCheck::Ready,"empty registry has actual native scope");
    reject("missing-seeds",empty,captured,source,producer,1,environment);
    auto stamp=source; ++stamp.propertyRevision; reject("property-version",registry,captured,stamp,producer,1,environment);
    stamp=source; ++stamp.slotRevision; reject("slot-version",registry,captured,stamp,producer,1,environment);
    stamp=source; ++stamp.cubeIndex; reject("cube-slot",registry,captured,stamp,producer,1,environment);
    const char* identityControls[]{"backend","provider","producer-epoch","producer-source","queue","fence"};
    for(unsigned field=0;field<6;++field)
    {
        auto wrong=producer;
        if(field==0)++wrong.backend; else if(field==1)++wrong.provider;
        else if(field==2)++wrong.epoch; else if(field==3)++wrong.defaultProbe;
        else if(field==4)++wrong.queue; else ++wrong.fence;
        reject(identityControls[field],registry,captured,source,wrong,1,environment);
    }
    reject("zero-generation",registry,captured,source,producer,0,environment);
    reject("sentinel-generation",registry,captured,source,producer,invalidCompletion,environment);
    auto wrongInputs=environment; wrongInputs.radianceScale=.75f;
    reject("radiance-scale",registry,captured,source,producer,1,wrongInputs);
    wrongInputs=environment; wrongInputs.irradianceScale=.25f;
    reject("irradiance-scale",registry,captured,source,producer,1,wrongInputs);
    wrongInputs=environment; wrongInputs.radiance=seed[0].publication.radiance;
    reject("foreign-radiance-lease",registry,captured,source,producer,1,wrongInputs);
    wrongInputs=environment; wrongInputs.irradiance=seed[2].publication.irradiance;
    reject("foreign-irradiance-lease",registry,captured,source,producer,1,wrongInputs);
    auto wrongFace=captured; ++wrongFace.selection.rows[0].propertyRevision;
    reject("selected-default-version",registry,wrongFace,source,producer,1,environment);
    wrongFace=captured; ++wrongFace.selection.rows[1].slotRevision;
    reject("selected-own-slot-version",registry,wrongFace,source,producer,1,environment);
    wrongFace=captured; wrongFace.camera.origin[0]+=1;
    reject("camera-origin",registry,wrongFace,source,producer,1,environment);
    wrongFace=captured; wrongFace.config.probeLevel=2;
    reject("capture-config",registry,wrongFace,source,producer,1,environment);
    wrongFace=captured; ++wrongFace.batches[0].drawn;
    reject("draw-census",registry,wrongFace,source,producer,1,environment);
    wrongFace=captured; wrongFace.pbr.environmentTransform[0]+=1;
    reject("environment-transform",registry,wrongFace,source,producer,1,environment);
    wrongFace=captured; ++wrongFace.source.identity.managerEpoch;
    reject("capture-manager-epoch",registry,wrongFace,source,producer,1,environment);
    wrongFace=captured; wrongFace.payloadBytes=1;
    chainNeed(reject("capture-payload-bytes",registry,wrongFace,source,producer,1,environment)==
        NativeProbeRegistryCheck::InvalidCapture,"incorrect aggregate payload bytes reject as InvalidCapture");
    // The source can legitimately be absent from an actual selected UBO. That
    // cannot authorize injecting its cube into a different observed selector.
    auto absent=captured;
    auto influences=absent.selection.volume.influences(); influences.erase(influences.begin()+1);
    influences[1].index[1]=-1; influences[1].index[2]=0; influences[1].neighbors.clear();
    WaterProbeVolumeSnapshot withoutSource;
    chainNeed(withoutSource.capture(absent.selection.frame,absent.selection.revision,
        absent.selection.volume.resource(),absent.selection.volume.arrayCubes(),std::move(influences),
        absent.selection.volume.buckets())==WaterProbeVolumeCheck::Ready,"actual absent-source selector remains valid");
    absent.selection.volume=std::move(withoutSource);
    absent.selection.rows={chainStamp(1000,0),chainStamp(1001,4)};
    chainNeed(absent.spatial.capture(absent.selection.frame,absent.selection.revision,3,
        absent.selection.volume,absent.pbr.environmentTransform)==SpatialProbeCheck::Ready,
        "absent-source compact bank preserves only observed cubes");
    NativeProbeSourceResolution missing;std::string missingDiagnostic;
    const auto missingStatus=registry.resolve(absent,source,producer,1,environment,missing,&missingDiagnostic);
    chainNeed(missingStatus==NativeProbeRegistryCheck::Ready&&missing.ready(),
        "unselected updating source resolves its authenticated callback without injecting a cube");
    chainNeed(missing.sources==absent.selection.rows&&missing.elements.size()==2&&
        missing.elements[0].cubeIndex==0&&missing.elements[1].cubeIndex==4&&
        missing.volume.cubeIndices()==absent.spatial.cubeIndices()&&
        missing.volume.volumeBytes()==absent.spatial.volumeBytes(),
        "absent own source preserves exact default and peer bank rows and observed UBO");
    wrongInputs=environment;wrongInputs.radianceScale=.75f;
    reject("unselected-own-invalid-callback",registry,absent,source,producer,1,wrongInputs);
    const auto rejectPublication=[&](const char* control,const ProbeSourceIdentity& selected,const ReflectionProbeUpdateIdentity& expected,
        const ReflectionProbeUpdateConfig& config,const ReflectionProbeNativeGeneration& publication) {
        const auto count=registry.size();
        std::string diagnostic;
        const auto status=registry.publish(selected,expected,config,publication,&diagnostic);
        const bool valid=status!=NativeProbeRegistryCheck::Ready&&registry.size()==count;
        if(!valid)std::cerr<<"registry rejection control "<<control<<": status="<<static_cast<unsigned>(status)
            <<" diagnostic="<<diagnostic<<std::endl;
        chainNeed(valid,"invalid complete publication cannot mutate the source registry"); ++rejected;
    };
    const auto& publication=seed[0].publication;
    const auto& config=publication.witness->config;
    rejectPublication("duplicate-generation",chainStamp(1000,0),seed[0].expectedIdentity,config,publication);
    auto changed=chainStamp(1000,0); ++changed.propertyRevision;
    rejectPublication("publication-version-remap",changed,seed[0].expectedIdentity,config,publication);
    auto mixed=publication; mixed.irradiance=seed[2].publication.irradiance;
    rejectPublication("mixed-publication",chainStamp(1000,0),seed[0].expectedIdentity,config,mixed);
    auto wrongConfig=config; wrongConfig.resolution=128;
    rejectPublication("publication-config",chainStamp(1000,0),seed[0].expectedIdentity,wrongConfig,publication);
    auto wrongProducer=seed[0].expectedIdentity; ++wrongProducer.epoch;
    rejectPublication("publication-producer",chainStamp(1000,0),wrongProducer,config,publication);
    chainNeed(rejected>=20,"registry sensitivity campaign covers at least twenty invalid admissions");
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
    bool explicitZero=false,zeroOwnIrradiance=false;
    ProbePbrSourceDraw translated;
    chain_local::Read sourceRead;
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* target,D3D12_CPU_DESCRIPTOR_HANDLE rtv,
        const ReflectionProbeFaceObservation& observation,const ReflectionProbeGpuSourceInputs& environment) override
    {
        if(explicitZero)
        {
            const float black[4]{0,0,0,0}; list->ClearRenderTargetView(rtv,black,0,nullptr);
        }
        else
        {
            const auto capture=chainCapture(observation,source,zeroOwnIrradiance);
            if(observation.phase==ReflectionProbeSourcePhase::Direct&&!observation.face)
                *rejected+=chainRegistryRejections(*registry,device.Get(),queue.Get(),*capture,source,identity,environment,seed);
            NativeProbeSourceResolution resolution; std::string diagnostic;
            const auto resolved=registry->resolve(*capture,source,identity,1,environment,resolution,&diagnostic);
            if(resolved!=NativeProbeRegistryCheck::Ready)std::cerr<<diagnostic<<std::endl;
            chainNeed(resolved==NativeProbeRegistryCheck::Ready&&resolution.ready(),
                "actual collector packet resolves stable identities to completed native publications");
            std::shared_ptr<const ProbePbrSourcePacket> packet;
            chainNeed(makeProbePbrSourcePacket(*capture,resolution,packet,&diagnostic)&&packet,
                "production transport adapter creates dual-batch source packet");
            if(observation.phase==ReflectionProbeSourcePhase::Direct&&!observation.face)
            {
                // These adapter controls are distinct from registry admissions
                // and deliberately do not increase registryRejectedControls.
                const auto rejectTransport=[&](const char* control,const NativeProbeSourceResolution& wrong) {
                    auto rejectedPacket=packet;std::string reason;
                    const bool accepted=makeProbePbrSourcePacket(*capture,wrong,rejectedPacket,&reason);
                    if(accepted||rejectedPacket)std::cerr<<"transport rejection control "<<control
                        <<": accepted="<<accepted<<" diagnostic="<<reason<<std::endl;
                    chainNeed(!accepted&&!rejectedPacket,"adapter rejects changed resolution metadata and clears existing output");
                };
                auto wrong=resolution;std::swap(wrong.sources[0],wrong.sources[1]);
                rejectTransport("source-order",wrong);
                wrong=resolution;std::swap(wrong.elements[0],wrong.elements[1]);
                rejectTransport("element-order",wrong);
                wrong=resolution;++wrong.producerIdentity.defaultProbe;
                rejectTransport("producer-source",wrong);
                wrong=resolution;++wrong.producerIdentity.provider;
                rejectTransport("provider",wrong);
                wrong=resolution;
                auto rows=wrong.volume.volume().influences();rows[0].parameters[0]=.25f;
                WaterProbeVolumeSnapshot changedVolume;
                chainNeed(changedVolume.capture(wrong.volume.frame(),wrong.volume.revision(),
                    wrong.volume.volume().resource(),wrong.volume.volume().arrayCubes(),std::move(rows),
                    wrong.volume.volume().buckets())==WaterProbeVolumeCheck::Ready,
                    "adapter mutation retains valid owned volume metadata");
                chainNeed(wrong.volume.capture(wrong.volume.frame(),wrong.volume.revision(),wrong.volume.probeLevel(),
                    std::move(changedVolume),wrong.volume.environmentTransform())==SpatialProbeCheck::Ready,
                    "adapter mutation retains valid compact spatial metadata");
                rejectTransport("volume-parameters",wrong);
            }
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
    config.sourceDomain=ReflectionProbeSourceDomain::BoundedPbrGeometry;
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
            draw->explicitZero=ordinal==1; draw->zeroOwnIrradiance=ordinal==2;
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
    const auto zero=chainRun(gpu.device.Get(),gpu.queue.Get(),seed,1,output,rejected);
    const auto noOwnIR=chainRun(gpu.device.Get(),gpu.queue.Get(),seed,2,output,rejected);
    unsigned geometrySourceChanged=0,bounceChanged=0,radianceChanged=0,geometryRadianceChanged=0;
    for(unsigned index=0;index<12;++index)
    {
        if(baseline.source[index]!=zero.source[index])++geometrySourceChanged;
        if(index<6)chainNeed(baseline.source[index]==noOwnIR.source[index],"own-IR loss keeps every direct source bit exact");
        else if(baseline.source[index]!=noOwnIR.source[index])++bounceChanged;
    }
    for(unsigned index=0;index<36;++index)
    {
        if(baseline.radiance[index]!=noOwnIR.radiance[index])++radianceChanged;
        if(baseline.radiance[index]!=zero.radiance[index])++geometryRadianceChanged;
    }
    chainNeed(geometrySourceChanged==12&&bounceChanged==6&&radianceChanged>0&&geometryRadianceChanged>0,
        "transported real geometry and only fresh own irradiance alter completed publications");
    chainNeed(*rejected>=20,"preserve positive actual-publication registry rejection witness");
    std::ofstream report(output/"report.json");
    report<<"{\"schema\":\"firedodo-native-local-source-v1\",\"status\":\"pass\",\"hardwareGPUExecuted\":true,"
        "\"liveViewerCaptureClaimed\":false,\"GLParityClaimed\":false,\"GLImageUploadsToNative\":0,\"cases\":3,"
        "\"sourceFacesPerCase\":12,\"radianceSubresourcesPerCase\":36,\"sourceResolution\":256,\"radianceResolution\":64,"
        "\"geometryDrawsPerFace\":6,\"geometrySourceChangedFaces\":"<<geometrySourceChanged
        <<",\"geometryChangedRadianceSubresources\":"<<geometryRadianceChanged
        <<",\"freshIrradianceChangedBounceFaces\":"<<bounceChanged
        <<",\"freshIrradianceChangedRadianceSubresources\":"<<radianceChanged<<"}\n";
    report.close(); chainNeed(bool(report),"exact legacy raw-chain report is committed");
    return *rejected;
}
}
