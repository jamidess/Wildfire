// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_NATIVE_DEFAULT_UPDATE_FIXTURE
#error Script supplies the entrypoint-renamed real default/local update fixture.
#endif
#include FIREDODO_NATIVE_DEFAULT_UPDATE_FIXTURE
#include "firedodo_native_probe_ordinary_receivers_fixture.h"

namespace ordinary_receivers_test
{
static void cpu()
{
    prior::cpu();boot::Rows rows;const auto original=selection(rows);
    need(original.spatial.cubeIndices()==std::vector<std::uint32_t>({0,17,4}),"ordinary compact packing preserves sparse source row order");
    const auto genericBytes=original.spatial.volumeBytes();std::vector<std::uint8_t> waterBytes;
    need(waterSpatialVolumeBytes(original.spatial,waterBytes)&&waterBytes.size()==SpatialProbeVolumeSnapshot::byteSize,
        "production water ABI adapter owns complete metadata without any probe image conversion");
    auto expectedWater=genericBytes;
    for(unsigned row=0;row<3;++row)
    {
        std::int32_t actual=0;const std::int32_t expected=static_cast<std::int32_t>(row)-1;
        const auto at=SpatialProbeVolumeSnapshot::indexOffset+std::size_t(row)*16;
        std::memcpy(&actual,waterBytes.data()+at,4);need(actual==expected,"generic compact default/local rows0/1/2 become canonical water rows-1/0/1");
        std::memcpy(expectedWater.data()+at,&expected,4);
    }
    need(waterBytes==expectedWater&&original.spatial.volumeBytes()==genericBytes,
        "production water ABI adapter preserves every non-index byte and leaves shared ordinary metadata unchanged");
    std::vector<std::uint8_t> again;need(waterSpatialVolumeBytes(original.spatial,again)&&again==waterBytes,
        "repeated water preparation cannot subtract the compact index twice");
    for(unsigned field=0;field<5;++field)
    {
        auto bad=original.spatial;auto& raw=const_cast<std::vector<std::uint8_t>&>(bad.volumeBytes());
        if(field==0)raw.pop_back();
        else {const std::int32_t invalid=field==1?0:field==2?4:field==3?4:3;
            const auto at=field==1?SpatialProbeVolumeSnapshot::countOffset:field==2?SpatialProbeVolumeSnapshot::countOffset+4:
                field==3?SpatialProbeVolumeSnapshot::countOffset+8:SpatialProbeVolumeSnapshot::indexOffset+16;
            std::memcpy(raw.data()+at,&invalid,4);}
        again={1,2,3};need(!waterSpatialVolumeBytes(bad,again)&&again.empty(),"malformed generic byte size/count/compact indices fail closed without stale water metadata");
    }
    again={1,2,3};need(!waterSpatialVolumeBytes(SpatialProbeVolumeSnapshot{},again)&&again.empty(),"missing generic snapshot cannot retain a prior water ABI buffer");
    need(probeOrdinaryMixedDefaultProfile(prior::scope(rows).config)&&
        probeOrdinaryMixedPublicationProfile(prior::scope(rows).config,rows.scope().config,17)&&
        !probeOrdinaryMixedPublicationProfile(rows.scope().config,prior::scope(rows).config,0),
        "ordinary compatibility admits distinct genuine default/local witnesses without relabeling either domain");
    for(unsigned field=0;field<15;++field)
    {
        auto bad=original;
        if(field==0)bad.frame=0;if(field==1)bad.revision=0;if(field==2)bad.managerEpoch=2;
        if(field==3)bad.view={};if(field==4)bad.rows[0].cubeIndex=17;if(field==5)bad.rows[1].managerEpoch=2;
        if(field==6)bad.rows[1].sourceSerial=bad.rows[0].sourceSerial;if(field==7)bad.rows[1].cubeIndex=4;
        if(field==8)bad.rows.pop_back();if(field==9)bad.spatial={};if(field==10)bad.frame++;
        if(field==11)bad.revision++;if(field==12)bad.rows[0].propertyRevision=0;
        if(field==13)bad.rows[0].slotRevision=0;if(field==14)bad.rows[1].sourceSerial=0;
        need(!bad.valid(),"ordinary frozen metadata rejects invalid/stale frame, manager, identity and sparse-row aliases");
    }
    auto changed=original;auto influences=original.spatial.volume().influences();influences[0].parameters[1]=.5f;
    WaterProbeVolumeSnapshot volume;need(volume.capture(frameNumber,original.revision,173001,258,influences,original.spatial.volume().buckets())==WaterProbeVolumeCheck::Ready,
        "source feedback multiplier is individually valid raw metadata");
    need(changed.spatial.capture(frameNumber,original.revision,3,std::move(volume))==SpatialProbeCheck::Ready&&!changed.valid(),
        "ordinary consumer rejects source Direct half-radiance multipliers");
    NativeProbePublicationRegistry registry;NativeProbeOrdinaryResolution output;std::string diagnostic;
    need(registry.resolveOrdinary(original,output,&diagnostic)!=NativeProbeRegistryCheck::Ready&&output.elements.empty(),"unscoped registry cannot fabricate a settled ordinary resolution");
    NativeOrdinaryProbeResources uncreated;need(!uncreated.ready()&&!uncreated.validFor(nullptr,frameNumber)&&!uncreated.ensureRecorded(nullptr),"missing native bank has no ordinary resources or recording opportunity");
    need(pbrGeometry().geometry.ready()&&legacyGeometry().geometry.ready()&&pbrAlpha().ready()&&legacyAlpha().ready()&&simpleAlpha().ready(),
        "portable authored receiver families capture original material state before any native list exists");
    std::cout<<"PASS ordinary mixed completed receiver CPU="<<checks<<" GPUExecuted=0"<<std::endl;
}
using Planes=std::array<std::vector<std::uint8_t>,9>;
static Planes receivers(pf::GPU& gpu,const NativeProbeOrdinaryResolution& resolution,const std::filesystem::path& output,unsigned ordinal);
static void writeHdr(const std::filesystem::path& output,unsigned ordinal,unsigned family,const std::vector<std::uint8_t>& pixels)
{
    need(ordinal<6&&family<families.size()&&pixels.size()==std::size_t(side)*side*8,"bounded bit-exact original HDR numeric export");
    std::ofstream stream;stream.exceptions(std::ios::badbit|std::ios::failbit);stream.open(output/("receiver"+std::to_string(ordinal)+"-"+families[family]+".json"),std::ios::binary);
    stream<<"{\"schema\":\"firedodo-rgba16f-receiver-image-v1\",\"format\":\"DXGI_FORMAT_R16G16B16A16_FLOAT\",\"case\":"<<ordinal<<",\"family\":\""<<families[family]<<"\",\"width\":"<<side<<",\"height\":"<<side<<",\"pixelOrder\":\"row-major-yx\",\"pixels\":[\n";
    for(std::size_t at=0;at<pixels.size();at+=8){std::array<std::uint16_t,4> value{};std::memcpy(value.data(),pixels.data()+at,8);if(at)stream<<",\n";
        stream<<'['<<value[0]<<','<<value[1]<<','<<value[2]<<','<<value[3]<<']';}stream<<"\n]}\n";stream.close();
}
static NativeProbeOrdinaryResolution resolve(pf::GPU& gpu,const boot::Rows& rows,const std::array<ReflectionProbeNativeGeneration,3>& publications,bool outside=false)
{
    NativeProbePublicationRegistry registry;need(registry.reset(gpu.device.Get(),gpu.queue.Get(),900,901,1)==NativeProbeRegistryCheck::Ready,"independent ordinary control registry owns actual backend/queue scope");
    const auto identities=rows.all();for(unsigned index=0;index<3;++index)
        need(registry.publish(identities[index],publications[index].witness->identity,publications[index].witness->config,publications[index])==NativeProbeRegistryCheck::Ready,
            "ordinary control publishes original genuine completed witnesses without changing their domain or generation");
    NativeProbeOrdinaryResolution result;std::string diagnostic;need(registry.resolveOrdinary(selection(rows,outside),result,&diagnostic)==NativeProbeRegistryCheck::Ready&&result.elements.size()==3,
        "actual registry resolves complete mixed domains using original main-camera metadata");return result;
}
static unsigned changed(const std::vector<std::uint8_t>& a,const std::vector<std::uint8_t>& b)
{need(a.size()==b.size()&&a.size()==std::size_t(side)*side*8,"matching original HDR comparison shape");unsigned count=0;
    for(std::size_t at=0;at<a.size();at+=8)if(std::memcmp(a.data()+at,b.data()+at,6)!=0)++count;return count;}
static unsigned rejections(pf::GPU& gpu,const boot::Rows& rows,const NativeProbeOrdinaryResolution& original,const ReflectionProbeNativeSourceBootstrap& neutral)
{
    unsigned count=0;NativeSpatialProbeResources old;
    need(FAILED(old.create(gpu.device.Get(),gpu.queue.Get(),original.selection.spatial,original.elements))&&!old.ready(),"old same-domain ordinary bank remains strict for genuine mixed source profiles");++count;
    NativeProbePublicationRegistry registry;need(registry.reset(gpu.device.Get(),gpu.queue.Get(),900,901,1)==NativeProbeRegistryCheck::Ready&&
        registry.installBootstraps(rows.all(),rows.scope().config,neutral)==NativeProbeRegistryCheck::Ready,"negative ordinary registry owns honestly typed completed native bootstrap rows");
    NativeProbeOrdinaryResolution output;need(registry.resolveOrdinary(original.selection,output)!=NativeProbeRegistryCheck::Ready&&output.elements.empty(),"ordinary registry never exposes source-only neutral rows as complete receiver publications");++count;
    for(unsigned index=0;index<3;++index)need(registry.publish(original.selection.rows[index],original.elements[index].expectedIdentity,
        original.elements[index].publication.witness->config,original.elements[index].publication)==NativeProbeRegistryCheck::Ready,
        "registry exact-version controls promote only genuinely completed native publications");
    for(unsigned field=0;field<2;++field)
    {
        auto stale=original.selection;if(field==0)stale.rows[1].propertyRevision++;else stale.rows[1].slotRevision++;
        output=original;need(stale.valid()&&registry.resolveOrdinary(stale,output)!=NativeProbeRegistryCheck::Ready&&output.elements.empty()&&!output.selection.frame,
            "registry rejects otherwise-valid stale property/slot witnesses and clears prior ordinary output");++count;
    }
    for(unsigned field=0;field<17;++field)
    {
        auto elements=original.elements;auto selected=original.selection;
        if(field==0)elements[0].sourceBootstrap=neutral;if(field==1)elements[1].sourceBootstrap=neutral;
        if(field==2)elements[0].publication.witness={};if(field==3)elements[1].expectedIdentity.epoch++;
        if(field==4)elements[1].cubeIndex=4;if(field==5)std::swap(elements[1],elements[2]);
        if(field==6)elements[1].publication.radiance=elements[0].publication.radiance;
        if(field==7)elements[0].publication.irradiance=elements[0].publication.radiance;
        if(field==8)selected.rows[1].managerEpoch++;
        if(field>=9)
        {
            const unsigned row=field==9?0:1;auto witness=std::make_shared<ReflectionProbePublishedGeneration>(*elements[row].publication.witness);
            if(field==9)witness->config.sourceDomain=ReflectionProbeSourceDomain::BoundedEnvironmentGeometry;
            if(field==10)witness->config.sourceDomain=ReflectionProbeSourceDomain::DefaultEnvironment;
            if(field==11)witness->config.probeLevel=2;if(field==12)witness->config.resolution=128;
            if(field==13)witness->config.shadows=true;if(field==14)witness->generation=0;
            if(field==15)witness->completedFence=0;if(field==16)witness->faces[11].observation.phase=ReflectionProbeSourcePhase::Direct;
            elements[row].publication.witness=std::move(witness);
        }
        NativeOrdinaryProbeResources rejected;need(FAILED(rejected.create(gpu.device.Get(),gpu.queue.Get(),selected,elements))&&!rejected.ready(),
            "ordinary mixed bank rejects bootstrap, stale scopes, incompatible profiles, aliasing and incomplete immutable witnesses before recording");++count;
    }
    return count;
}
static Planes receivers(pf::GPU& gpu,const NativeProbeOrdinaryResolution& resolution,const std::filesystem::path& output,unsigned ordinal)
{
    struct Owner
    {
        std::shared_ptr<NativeOrdinaryProbeResources> probes;CloudCommandContext commands;
        std::array<ProbePbrGeometryFrame,4> geometry;std::array<TerrainLightingDiagnosticFrame,4> lighting;
        std::array<Targets,5> targets;AlphaBlendSceneRecorder simple;LegacyAlphaSceneRecorder legacy;PbrAlphaSceneRecorder pbr;
        FullbrightShinySceneRecorder shiny;NativeWaterSceneRecorder water;WaterInput waterInput;
        std::array<local::Read,9> colorReads,depthReads;
    };
    auto owner=std::make_unique<Owner>();owner->probes=std::make_shared<NativeOrdinaryProbeResources>();
    need(SUCCEEDED(owner->probes->create(gpu.device.Get(),gpu.queue.Get(),resolution.selection,resolution.elements))&&
        owner->probes->validFor(gpu.device.Get(),frameNumber)&&!owner->probes->binding(),"actual ordinary mixed bank creates before any native command list or receiver constructor");
    for(const auto& element:resolution.elements)need(owner->probes->aliases(element.publication.radiance.resource())&&owner->probes->aliases(element.publication.irradiance.resource()),
        "ordinary resource alias admission tracks every original retained default/local RAD and IR lease");
    auto& state=*owner;const auto lighting=light();const auto probe=pbr(resolution.selection);const auto camera=view();std::string diagnostic;
    for(auto& target:state.targets)target.create(gpu.device.Get());
    auto hr=state.simple.create(gpu.device.Get(),simpleAlpha(),camera,lighting,&diagnostic,nullptr,&probe,nullptr,nullptr,
        AlphaBlendTargetScope::MainScene,false,nullptr,nullptr,nullptr,false,nullptr,nullptr,state.probes);
    if(FAILED(hr))std::cerr<<"ordinary SIMPLE alpha: "<<diagnostic<<std::endl;need(SUCCEEDED(hr),"canonical SIMPLE alpha accepts precreated completed native resources");
    hr=state.legacy.create(gpu.device.Get(),legacyAlpha(),camera,lighting,&diagnostic,nullptr,&probe,nullptr,nullptr,nullptr,nullptr,nullptr,state.probes);
    if(FAILED(hr))std::cerr<<"ordinary legacy alpha: "<<diagnostic<<std::endl;need(SUCCEEDED(hr),"canonical legacy alpha accepts precreated completed native resources");
    hr=state.pbr.create(gpu.device.Get(),pbrAlpha(),camera,lighting,&diagnostic,nullptr,&probe,nullptr,nullptr,nullptr,nullptr,nullptr,state.probes);
    if(FAILED(hr))std::cerr<<"ordinary PBR alpha: "<<diagnostic<<std::endl;need(SUCCEEDED(hr),"canonical PBR alpha accepts precreated completed native resources");
    auto shinyInput=shiny::input(.5f,160);const auto shinyDraw=shinyInput.source(173100);FullbrightShinySnapshot shinySnapshot;
    need(shinySnapshot.capture({frameNumber,1,173101,1},&shinyDraw,1)==GrassCheck::Ready,"ordinary shiny keeps original diffuse, normal and authored strength");
    hr=state.shiny.create(gpu.device.Get(),shinySnapshot,camera,&diagnostic,&probe,nullptr,nullptr,{},nullptr,state.probes);
    if(FAILED(hr))std::cerr<<"ordinary shiny: "<<diagnostic<<std::endl;need(SUCCEEDED(hr),"canonical shiny accepts ordinary native wrapper before bank packing");
    state.waterInput.create(gpu.device.Get(),resolution.selection);
    need(!state.probes->binding()&&SUCCEEDED(state.commands.create(gpu.device.Get(),gpu.queue.Get()))&&SUCCEEDED(state.commands.begin()),"all forward material receivers prepare before actual native bank/list recording");
    auto* list=state.commands.list();need(SUCCEEDED(state.waterInput.shadows.record(list)),"ordinary water retains actual same-list neutral native shadow maps");
    TerrainPipelineConfig waterConfig;waterConfig.layout=CloudTargetLayout::ViewerHDR;waterConfig.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
    hr=state.water.create(gpu.device.Get(),waterConfig,state.waterInput.geometry,state.waterInput.view,state.waterInput.checkpoint,&diagnostic,
        &state.waterInput.lighting,nullptr,nullptr,nullptr,true,nullptr,&state.waterInput.shadow,false,&state.waterInput.shadows,
        state.waterInput.exclusion,false,{},nullptr,nullptr,nullptr,{},nullptr,state.probes);
    if(FAILED(hr))std::cerr<<"ordinary water: "<<diagnostic<<std::endl;need(SUCCEEDED(hr)&&state.water.sceneUploadCount()==0&&state.water.defaultProbeUploadCount()==0,
        "ordinary optical water creates with native scene checkpoint and completed spatial bank, zero CPU scene/probe uploads");
    std::array<ID3D12Resource*,9> colors{},depths{};std::array<D3D12_RESOURCE_STATES,9> colorStates{},depthStates{};
    Frame frame;frame.number=frameNumber;frame.reset=Reset::FirstFrame;
    for(unsigned family=0;family<4;++family)
    {
        std::vector<ProbePbrGeometryBatch> pbrBatches;std::vector<ProbeSimpleGeometryBatch> simple;opaque::emptyFamilies(pbrBatches,simple);ProbeLegacyGeometryBatch legacy;legacy.observed=true;
        if(family==0){simple[0]=opaque::simpleQuad(TexturedMeshMode::OpaqueSimple,.5f,frameNumber,side);simple[0].view=camera;}
        if(family==1)legacy=legacyGeometry();if(family==2)pbrBatches[0]=pbrGeometry();
        if(family==3)
        {
            auto environment=env::emptyEnvironment(env::componentObservation(frameNumber));environment.skyPolicy.extent={side,side};
            environment.terrain.push_back(env::terrainBatch(frameNumber,true,{env::quadPositions(.5f)},{{{0,0,1}}},camera));env::setCensus(environment,ProbeEnvironmentFamily::Terrain,1);
            ProbeBumpGeometryBatch bump;bump.observed=true;
            hr=state.geometry[family].recordEnvironmentScene(gpu.device.Get(),list,pbrBatches,simple,legacy,bump,environment,frame,{side,side},&diagnostic);
        }
        else hr=state.geometry[family].recordMaterialScene(gpu.device.Get(),list,pbrBatches,simple,legacy,frame,{side,side},&diagnostic);
        if(FAILED(hr))std::cerr<<"ordinary opaque "<<families[family]<<": "<<diagnostic<<std::endl;
        need(SUCCEEDED(hr)&&state.probes->ensureRecorded(list)&&state.probes->binding()->ordinary(),"typed original opaque geometry packs the exact same frozen mixed bank on its actual caller list");
        hr=state.lighting[family].record(gpu.device.Get(),list,state.geometry[family].deferred(),lighting,&diagnostic,
            nullptr,nullptr,nullptr,nullptr,nullptr,&probe,family==1,nullptr,nullptr,nullptr,nullptr,nullptr,{},nullptr,nullptr,family==0,false,nullptr,false,state.probes->binding());
        if(FAILED(hr))std::cerr<<"ordinary typed lighting "<<families[family]<<": "<<diagnostic<<std::endl;need(SUCCEEDED(hr),"canonical typed ordinary lighting consumes genuine completed native default and local probes");
        colors[family]=state.lighting[family].color();depths[family]=state.geometry[family].deferred().depth();colorStates[family]=D3D12_RESOURCE_STATE_COPY_SOURCE;depthStates[family]=local::shaderRead;
    }
    for(unsigned at=0;at<state.targets.size();++at){state.targets[at].clear(list);colors[at+4]=state.targets[at].color.Get();depths[at+4]=state.targets[at].depth.Get();colorStates[at+4]=D3D12_RESOURCE_STATE_RENDER_TARGET;depthStates[at+4]=D3D12_RESOURCE_STATE_DEPTH_WRITE;}
    need(SUCCEEDED(state.simple.record(list,colors[4],depths[4],side,side))&&SUCCEEDED(state.legacy.record(list,colors[5],depths[5],side,side))&&
        SUCCEEDED(state.pbr.record(list,colors[6],depths[6],side,side))&&SUCCEEDED(state.shiny.record(list,colors[7],depths[7],side,side)),
        "all canonical forward receivers reuse the same ordinary native bank on the same actual command list");
    need(SUCCEEDED(state.water.record(list,colors[8],depths[8],side,side))&&
        SUCCEEDED(state.waterInput.compose.record(list,state.water.outputColor(),colors[8],side,side,false,state.water.outputDepth(),depths[8])),
        "ordinary optical water and stock depth composer execute main-camera semantics with the completed native spatial bank");
    for(unsigned family=0;family<families.size();++family){state.colorReads[family].record(gpu.device.Get(),list,colors[family],colorStates[family]);state.depthReads[family].record(gpu.device.Get(),list,depths[family],depthStates[family]);}
    CloudCommandContext second;need(SUCCEEDED(second.create(gpu.device.Get(),gpu.queue.Get()))&&SUCCEEDED(second.begin())&&!state.probes->ensureRecorded(second.list()),
        "ordinary packed bank rejects a different caller list without repacking or submitting it");
    std::unique_ptr<pf::Gate> gate;if(ordinal==5)gate=std::make_unique<pf::Gate>(gpu.device.Get(),gpu.queue.Get());
    const auto submitted=state.commands.submit();const bool heldValid=!gate || (SUCCEEDED(submitted)&&state.commands.ready()==E_PENDING&&state.probes->validFor(gpu.device.Get(),frameNumber));
    if(gate){gate->release();gate.reset();}const auto retired=SUCCEEDED(submitted)?state.commands.wait(30000):submitted;
    if(FAILED(retired)&&state.commands.submitted())(void)owner.release();
    need(SUCCEEDED(submitted)&&SUCCEEDED(retired)&&heldValid,"ordinary consumer owns all bank/receiver/checkpoint resources until authoritative retirement");
    Planes result;for(unsigned family=0;family<families.size();++family)
    {
        result[family]=state.colorReads[family].read();const auto depth=state.depthReads[family].read();need(depth.size()==std::size_t(side)*side*4,"all original receiver D32 pixels are inspected");const float wanted=family<4||family>=7?.5f:1.f;
        for(std::size_t at=0;at<depth.size();at+=4){float actual=0;std::memcpy(&actual,depth.data()+at,4);need(actual==wanted,"ordinary typed/post receiver depth matches original native write policy at every pixel");}
        writeHdr(output,ordinal,family,result[family]);
    }
    return result;
}
static void gpu(const std::filesystem::path& output)
{
    need(!std::filesystem::exists(output)&&std::filesystem::create_directories(output),"create-only ordinary mixed native evidence");pf::GPU gpu;boot::Rows rows;prior::Trace trace;
    auto registry=std::make_shared<NativeProbePublicationRegistry>();need(registry->reset(gpu.device.Get(),gpu.queue.Get(),900,901,1)==NativeProbeRegistryCheck::Ready,"ordinary campaign starts from genuinely empty native state");
    boot::BootstrapOwner birth(new ReflectionProbeSourceBootstrapProducer);const auto neutral=boot::makeBootstrap(gpu,*birth,rows,true,registry.get());
    auto def=prior::makeDefault(gpu,rows,50,registry,trace);auto a=prior::makeLocal(gpu,rows,false,30,registry,trace),b=prior::makeLocal(gpu,rows,true,31,registry,trace);
    NativeLocalProbeSchedule schedule;need(schedule.retainDefault(rows.global)&&schedule.retain(rows.a)&&schedule.retain(rows.b),"real production schedule owns genuine default and two local source roles");
    const auto defaultCycle=[&](unsigned generation){return prior::drive(*def,"default",generation,schedule,neutral,trace,[&](unsigned phase,unsigned face){return prior::capture(rows,def->producer().policy().identity(),generation,phase,face);});};
    const auto localCycle=[&](bool other,unsigned generation){auto& owner=other?*b:*a;return prior::drive(owner,"local",generation,schedule,neutral,trace,[&](unsigned phase,unsigned face){return prior::localCapture(rows,other,generation,phase,face);});};
    const std::array<ReflectionProbeNativeGeneration,3> first{{defaultCycle(1),localCycle(false,1),localCycle(true,1)}};
    for(unsigned index=0;index<3;++index)(void)prior::readSet(gpu,first[index].radiance,first[index].irradiance,output,index);
    const auto firstResolution=resolve(gpu,rows,first);const auto rejected=rejections(gpu,rows,firstResolution,neutral);const auto firstPixels=receivers(gpu,firstResolution,output,0);
    const std::array<ReflectionProbeNativeGeneration,3> second{{defaultCycle(2),localCycle(false,2),localCycle(true,2)}};
    for(unsigned index=0;index<3;++index)(void)prior::readSet(gpu,second[index].radiance,second[index].irradiance,output,3+index);
    const auto secondResolution=resolve(gpu,rows,second);const auto secondPixels=receivers(gpu,secondResolution,output,1);
    const auto oldDefault=receivers(gpu,resolve(gpu,rows,{{first[0],second[1],second[2]}}),output,2);
    const auto oldLocals=receivers(gpu,resolve(gpu,rows,{{second[0],first[1],first[2]}}),output,3);
    const auto outside=receivers(gpu,resolve(gpu,rows,second,true),output,4);
    trace.defaults.clear();trace.locals.clear();def.reset();a.reset();b.reset();birth.reset();registry.reset();
    const auto retained=receivers(gpu,firstResolution,output,5);need(retained==firstPixels,"ordinary frozen resolution retains every original receiver bit after all source owner/registry destruction");
    for(unsigned family=0;family<families.size();++family)
        need(changed(firstPixels[family],secondPixels[family])&&changed(secondPixels[family],oldDefault[family])&&
            changed(secondPixels[family],oldLocals[family])&&changed(secondPixels[family],outside[family]),
            "every canonical receiver family visibly consumes genuine default and finite completed local probes");
    transport_entry_test::requireCleanDebugQueue(gpu);
    std::ofstream report(output/"report.json");report<<"{\"schema\":\"firedodo-native-probe-ordinary-receivers-v1\",\"status\":\"pass\",\"hardwareGPUExecuted\":true,\"sourceImageSets\":6,\"receiverCases\":6,\"receiverFamilies\":9,\"receiverWidth\":32,\"receiverHeight\":32,\"completedSourceCycles\":6,\"defaultSourceDomain\":\"DefaultEnvironment\",\"localSourceDomain\":\"BoundedEnvironmentGeometry\",\"probeLevel\":3,\"nativeAnalyticSeedProducers\":0,\"GLProbeImageUploads\":0,\"receiverCPUProbeImages\":0,\"ordinaryBankPrecreatedBeforeList\":true,\"retainedOriginalReceiverBitsIdentical\":true,\"heldConsumerFences\":1,\"negativeAdmissionControls\":"<<rejected<<",\"strictDebugClean\":true,\"fullSceneComplete\":false,\"nativeReplayReady\":false,\"GLParityClaimed\":false}\n";report.close();need(bool(report),"ordinary receiver evidence commits after actual native image and debug checks");
    std::cout<<"PASS ordinary mixed completed receiver GPU="<<checks<<std::endl;
}
}
int main(int argc,char** argv)
{
    try{const bool cpuOnly=argc==2&&!std::strcmp(argv[1],"--cpu-only"),hardware=argc==3&&!std::strcmp(argv[1],"--output");
        ::require(cpuOnly||hardware,"usage: --cpu-only | --output <new-directory>");ordinary_receivers_test::cpu();if(hardware)ordinary_receivers_test::gpu(std::filesystem::absolute(std::filesystem::u8path(argv[2])));return 0;}
    catch(const std::exception& error){std::cerr<<"ordinary completed native receivers: "<<error.what()<<std::endl;return 1;}
}
