// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Real optional-self source feedback: no fabricated row, analytic seed or GL image.
#ifndef FIREDODO_NATIVE_OPTIONAL_SELF_DEFAULT_FIXTURE
#error Driver supplies the entrypoint-only renamed genuine default update fixture.
#endif
#include FIREDODO_NATIVE_OPTIONAL_SELF_DEFAULT_FIXTURE

namespace optional_self_test
{
using namespace firedodo_native;
namespace prior=default_update_test;namespace boot=bootstrap_test;namespace pf=probe_filter_test;
namespace local=local_source_test;
static unsigned checks=0;static void need(bool value,const char* message){++checks;::require(value,message);}
enum class Mode {DefaultOnly,PeerOnly,Present,Transitions};
using Capture=std::shared_ptr<const ProbePbrCapturedFace>;
using Images=boot::Images;
static bool present(Mode mode,unsigned phase,unsigned face)
{return mode==Mode::Present || (mode==Mode::Transitions && (phase==1 || face==1 || face==3));}
static Capture capture(const boot::Rows& rows,Mode mode,unsigned generation,unsigned phase,unsigned face)
{
    const auto input=prior::localCapture(rows,false,generation,phase,face);auto selection=input->selection;
    std::vector<unsigned> kept{0};if(present(mode,phase,face))kept.push_back(1);if(mode!=Mode::DefaultOnly)kept.push_back(2);
    const auto original=selection.volume.influences();std::vector<WaterProbeInfluence> influences;
    std::vector<ProbeSourceIdentity> identities;unsigned cursor=0;
    for(unsigned old:kept)
    {
        auto row=original[old];std::vector<std::int32_t> neighbors;
        for(auto neighbor:row.neighbors)for(unsigned at=0;at<kept.size();++at)
            if(neighbor==static_cast<std::int32_t>(kept[at]))neighbors.push_back(static_cast<std::int32_t>(at));
        row.neighbors=std::move(neighbors);row.index[1]=row.neighbors.empty()?-1:static_cast<std::int32_t>(cursor/4);
        row.index[2]=static_cast<std::int32_t>(row.neighbors.size());cursor+=static_cast<unsigned>(row.neighbors.size());cursor=(cursor+3u)&~3u;
        // Explicit finite sensitivity coefficients within the real source UBO
        // contract. The same originals are used in both generations.
        if(old==1){row.sphere[3]=20.f;row.parameters[0]=phase?16.f:0.f;row.parameters[2]=.5f;}
        if(old==2){row.sphere={{0,0,0,3.9f}};row.parameters[0]=phase?8.f:0.f;row.parameters[2]=.5f;}
        influences.push_back(std::move(row));identities.push_back(selection.rows[old]);
    }
    std::array<std::int32_t,256> buckets;buckets.fill(1);WaterProbeVolumeSnapshot volume;
    const Id revision=200+static_cast<unsigned>(mode);
    need(volume.capture(selection.frame,revision,selection.volume.resource(),selection.volume.arrayCubes(),
        std::move(influences),buckets)==WaterProbeVolumeCheck::Ready,"exact authored optional-self UBO keeps only actual selected rows");
    selection.volume=std::move(volume);selection.rows=std::move(identities);selection.revision=revision;
    need(selection.valid(),"an original updating source need not appear in selected UBO rows");
    ProbePbrViewerCapture collector;
    need(collector.begin(input->source,3,input->config.sourceDomain)&&collector.camera(input->source,input->camera),"optional-self collector retains exact source and genuine cube camera");
    for(const auto& batch:input->batches)need(collector.capture(batch.geometry,batch.view,batch.drawn,batch.staticDraws,batch.riggedDraws,batch.paletteSkips),"same original PBR geometry survives selection change");
    for(unsigned family=0;family<2;++family){const auto& batch=input->simpleBatches[family];const auto modeValue=family?TexturedMeshMode::AlphaMask:TexturedMeshMode::OpaqueSimple;
        need(batch.drawn?collector.captureSimple(modeValue,batch.geometry,batch.view,batch.drawn,batch.staticDraws,batch.riggedDraws,batch.paletteSkips):collector.emptySimple(modeValue,batch.paletteSkips),"same original Simple source invocations remain observed");}
    const auto& shiny=input->shinyBatch;
    need(collector.emptyLegacy(0)&&collector.emptyFullbright(false,3)&&collector.emptyFullbright(true,3)&&collector.emptyBump(3)&&collector.emptyPostBump(3)&&
        collector.captureShiny(shiny.geometry,shiny.view,shiny.environmentTransform,shiny.physicalDraws,shiny.staticPhysical,shiny.riggedPhysical,shiny.seenPhases)&&
        collector.captureEnvironment(input->environment)&&collector.lighting(selection,input->lighting,input->pbr)&&collector.finish(input->source,selection),
        "actual collector seals unchanged environment and objects against exact optional-self selection");
    return collector.sealed();
}
static void cpu()
{
    const boot::Rows rows;
    for(unsigned mode=0;mode<4;++mode)for(unsigned phase=0;phase<2;++phase)for(unsigned face=0;face<6;++face)
    {
        const auto packet=capture(rows,static_cast<Mode>(mode),1,phase,face);const bool own=present(static_cast<Mode>(mode),phase,face);
        need(NativeProbePublicationRegistry::validateCaptureMetadata(*packet,1),"real full source metadata is valid with present or absent updating row");
        need(nativeLocalProbeCaptureAdmission(*packet,rows.scope(),packet->source.phase,face)==NativeLocalProbeUpdateCheck::Accepted,"real coordinator admission preserves source/camera even without selected own row");
        need(packet->selection.rows.size()==(mode==0?1u:own?3u:2u)&&packet->spatial.cubeIndices().size()==packet->selection.rows.size()&&
            std::count(packet->selection.rows.begin(),packet->selection.rows.end(),rows.a)==(own?1:0),"selected rows are exact and no self row is invented");
        need(packet->source.identity==rows.a&&packet->selection.rows.front()==rows.global&&packet->spatial.volumeBytes().size()==SpatialProbeVolumeSnapshot::byteSize,
            "updating identity remains separate from mandatory actual default row and original UBO bytes");
    }
    const auto packet=capture(rows,Mode::PeerOnly,1,0,0);
    for(unsigned field=0;field<8;++field)
    {
        auto bad=*packet;
        if(field==0)++bad.selection.rows[0].managerEpoch;if(field==1)bad.selection.rows.push_back(bad.selection.rows[0]);
        if(field==2)++bad.camera.frame;if(field==3)bad.selection.source.identity=rows.b;
        if(field==4)bad.payloadBytes=bad.payloadByteLimit+1;if(field==5)bad.environment.observed=false;
        if(field==6)bad.source.identity.managerEpoch=2;if(field==7)bad.pbr.radianceScale=.75f;
        need(!NativeProbePublicationRegistry::validateCaptureMetadata(bad,1),"absence does not admit malformed census, epochs, selector, phase metadata or payload");
    }
    need(!ProbePbrCapturedFace::fullSceneComplete&&!ProbePbrCapturedFace::nativeReplayReady,"optional-self support preserves bounded source coverage");
    std::cout<<"PASS optional self source CPU="<<checks<<" devices=0 GPUExecuted=0 fullSceneComplete=0"<<std::endl;
}
struct BankRow {unsigned number=0,mode=0,phase=0,row=0,cube=0;bool ownIrAbsent=false;};
struct Witness {Capture capture;ReflectionProbeGpuSourceInputs inputs;ReflectionProbeUpdateIdentity identity;Id generation=0;};
static unsigned rejected=0;static std::vector<BankRow> bankRows;static std::vector<Witness> priorChecks;
static void rejectResolve(NativeProbePublicationRegistry& registry,const ProbePbrCapturedFace& packet,
    const ProbeSourceIdentity& source,const ReflectionProbeUpdateIdentity& identity,Id generation,const ReflectionProbeGpuSourceInputs& inputs)
{
    NativeProbeSourceResolution output;std::string diagnostic;
    need(registry.resolve(packet,source,identity,generation,inputs,output,&diagnostic)!=NativeProbeRegistryCheck::Ready&&
        !output.ready()&&output.elements.empty()&&output.sources.empty()&&!output.volume.ready(),"invalid optional-self resolution fails closed without partial native bank");++rejected;
}
static NativeProbeSourceResolution resolve(NativeProbePublicationRegistry& registry,NativeLocalProbeUpdateCoordinator& owner,const Capture& packet)
{
    NativeProbeSourceResolution result;std::string diagnostic;
    need(registry.resolve(*packet,owner.scope().source,owner.producer().policy().identity(),owner.generation(),owner.producer().sourceInputs(),result,&diagnostic)==NativeProbeRegistryCheck::Ready,
        "actual registry resolves genuine source without requiring its own selected row");
    need(result.ready()&&result.sources==packet->selection.rows&&result.volume.cubeIndices()==packet->spatial.cubeIndices()&&result.volume.volumeBytes()==packet->spatial.volumeBytes(),"resolution preserves exact selected source order and original metadata bytes");
    const bool selected=std::find(result.sources.begin(),result.sources.end(),packet->source.identity)!=result.sources.end();
    const bool certificate=!selected&&owner.producer().sourceInputs().radiance.info().generation!=0;
    need(certificate?result.updatingPublication.valid():(!result.updatingPublication.witness&&result.updatingPublication.radiance.empty()&&result.updatingPublication.irradiance.empty()),
        "only an absent later-generation source carries its own independently authenticated prior certificate");
    std::shared_ptr<const ProbePbrSourcePacket> transported;
    need(makeProbePbrSourcePacket(*packet,result,transported,&diagnostic)&&transported&&transported->bank.size()==result.elements.size()&&
        transported->volume.volumeBytes()==packet->spatial.volumeBytes()&&transported->updatingCube==static_cast<unsigned>(packet->source.identity.cubeIndex),
        "production transport revalidates exact selected bank while retaining separately authenticated callback pair");
    auto bad=result;
    if(certificate)bad.updatingPublication={};else bad.updatingPublication=result.elements[0].publication;
    std::shared_ptr<const ProbePbrSourcePacket> rejectedPacket=transported;
    need(!makeProbePbrSourcePacket(*packet,bad,rejectedPacket,&diagnostic)&&!rejectedPacket,
        "missing absent-source prior certificate and extra selected/first-clear certificate cannot pass transport");++rejected;
    auto raw=std::make_shared<ProbePbrSourcePacket>(*transported);raw->updatingPublication=result.elements[0].publication;
    ProbePbrSourceDraw invalid;
    need(FAILED(invalid.create(result.device.Get(),result.queue.Get(),raw,&diagnostic))&&!invalid.created(),
        "raw native packet cannot bypass the optional-self prior certificate boundary");++rejected;
    if(selected&&owner.generation()==2&&packet->source.phase==ReflectionProbeSourcePhase::Direct)
    {
        const auto own=std::find_if(result.elements.begin(),result.elements.end(),[&](const NativeSpatialProbeElement& element){return element.cubeIndex==static_cast<unsigned>(packet->source.identity.cubeIndex);});
        need(own!=result.elements.end()&&own->publication.valid(),"wrong-cube control retains a genuinely valid completed prior own row");
        const auto wrongCube=packet->selection.volume.arrayCubes()-1;
        auto wrong=std::make_shared<ProbePbrSourcePacket>(*transported);wrong->updatingCube=wrongCube;ProbePbrSourceDraw invalidPacket;
        need(FAILED(invalidPacket.create(result.device.Get(),result.queue.Get(),wrong,&diagnostic))&&!invalidPacket.created(),
            "raw source packet cannot treat a selected own producer under another cube as a foreign complete dependency");++rejected;
        NativeSourceSpatialProbeResources invalidBank;
        need(FAILED(invalidBank.create(result.device.Get(),result.queue.Get(),result.volume,result.elements,wrongCube,owner.generation(),
            packet->source.phase,owner.producer().sourceInputs(),packet->config,1))&&!invalidBank.ready(),
            "standalone source bank rejects same own serial under the wrong cube before recording");++rejected;
    }
    return result;
}
static void negatives(NativeProbePublicationRegistry& registry,NativeLocalProbeUpdateCoordinator& owner,const Capture& packet)
{
    const auto source=owner.scope().source;const auto id=owner.producer().policy().identity();const auto generation=owner.generation();const auto inputs=owner.producer().sourceInputs();
    for(unsigned field=0;field<6;++field){auto wrong=id;if(field==0)++wrong.backend;if(field==1)++wrong.provider;if(field==2)++wrong.epoch;if(field==3)++wrong.defaultProbe;if(field==4)++wrong.queue;if(field==5)++wrong.fence;rejectResolve(registry,*packet,source,wrong,generation,inputs);}
    rejectResolve(registry,*packet,source,id,0,inputs);rejectResolve(registry,*packet,source,id,invalidCompletion,inputs);
    auto wrong=inputs;wrong.radianceScale=.75f;rejectResolve(registry,*packet,source,id,generation,wrong);
    wrong=inputs;wrong.irradianceScale=.25f;rejectResolve(registry,*packet,source,id,generation,wrong);
    const boot::Rows rows;const auto wrongPhase=capture(rows,Mode::PeerOnly,static_cast<unsigned>(generation),1,0);
    rejectResolve(registry,*wrongPhase,source,id,generation,inputs);
    auto bad=*packet;bad.source.identity.cubeIndex=static_cast<std::int32_t>(bad.selection.volume.arrayCubes());bad.selection.source=bad.source;
    rejectResolve(registry,bad,bad.source.identity,id,generation,inputs);
    bad=*packet;++bad.selection.rows[0].propertyRevision;rejectResolve(registry,bad,source,id,generation,inputs);
    bad=*packet;bad.selection.rows.push_back(bad.selection.rows[0]);rejectResolve(registry,bad,source,id,generation,inputs);
    if(generation==2)priorChecks.push_back({packet,inputs,id,generation});
}
static void bankProof(pf::GPU& gpu,NativeProbePublicationRegistry& registry,NativeLocalProbeUpdateCoordinator& owner,
    const Capture& packet,Mode mode,unsigned phase,const std::filesystem::path& output)
{
    const auto resolution=resolve(registry,owner,packet);const auto inputs=owner.producer().sourceInputs();
    need(!present(mode,phase,packet->source.face)&&resolution.sources.size()==(mode==Mode::DefaultOnly?1u:2u),"bank oracle contains only actual default and optional peer, never its own producer");
    need(phase?(!inputs.irradiance.empty()&&inputs.irradiance.info().generation==1):inputs.irradiance.empty(),"actual first Direct has no own IR and Bounce carries fresh own IR which must remain unselected");
    NativeSourceSpatialProbeResources invalid;
    need(FAILED(invalid.create(gpu.device.Get(),gpu.queue.Get(),resolution.volume,resolution.elements,packet->selection.volume.arrayCubes(),
        owner.generation(),packet->source.phase,inputs,packet->config,1))&&!invalid.ready(),"an unselected updating cube outside actual array bounds cannot authorize a native source bank");
    auto bank=std::make_shared<NativeSourceSpatialProbeResources>();
    need(SUCCEEDED(bank->create(gpu.device.Get(),gpu.queue.Get(),resolution.volume,resolution.elements,static_cast<unsigned>(packet->source.identity.cubeIndex),
        owner.generation(),packet->source.phase,inputs,packet->config,1)),"real native source bank accepts exact absent-self bank in both phase roles");
    CloudCommandContext commands;need(SUCCEEDED(commands.create(gpu.device.Get(),gpu.queue.Get()))&&SUCCEEDED(commands.begin())&&bank->record(commands.list(),gpu.queue.Get()),"native absent-self bank records on the diagnostic caller list after source retirement");
    const auto binding=bank->binding();need(binding&&binding->sourceFeedback()&&binding->validFor(gpu.device.Get(),commands.list(),packet->source.frame)&&
        binding->snapshot().volumeBytes()==packet->spatial.volumeBytes()&&binding->snapshot().cubeIndices()==packet->spatial.cubeIndices(),"native bound source bank retains exact UBO bytes, row order and source-only role");
    const auto& global=resolution.elements[0].publication;
    need(global.valid()&&binding->defaultRadiance()==global.radiance.resource()&&binding->defaultInputs().irradiance.resource()==global.irradiance.resource(),"unselected empty own IR never replaces or clears actual completed default pair");
    std::vector<std::array<local::Read,6>> actual(resolution.elements.size()),reference(resolution.elements.size());
    for(unsigned row=0;row<resolution.elements.size();++row)for(unsigned face=0;face<6;++face)
    {
        actual[row][face].record(gpu.device.Get(),commands.list(),binding->irradiance(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,row*6+face);
        reference[row][face].record(gpu.device.Get(),commands.list(),resolution.elements[row].publication.irradiance.resource(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,face);
    }
    need(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"native bank and independently leased reference IR reads retire before CPU inspection");
    for(unsigned row=0;row<resolution.elements.size();++row)
    {
        const auto number=static_cast<unsigned>(bankRows.size());need(number<6,"closed six-row bank diagnostic inventory");
        for(unsigned face=0;face<6;++face)
        {
            const auto a=actual[row][face].read(),b=reference[row][face].read();
            need(a==b&&!std::all_of(a.begin(),a.end(),[](std::uint8_t byte){return byte==0;}),"all packed selected IR bits equal the actual completed lease; no phantom own slot or accidental default clear");
            boot::writeImage(output/("bank"+std::to_string(number)+"-packed-face"+std::to_string(face)+".json"),a,number,36+face);
            boot::writeImage(output/("bank"+std::to_string(number)+"-reference-face"+std::to_string(face)+".json"),b,number,36+face);
        }
        bankRows.push_back({number,static_cast<unsigned>(mode),phase,row,packet->spatial.cubeIndices()[row],inputs.irradiance.empty()});
    }
}
static ReflectionProbeNativeGeneration drive(pf::GPU& gpu,NativeLocalProbeUpdateCoordinator& owner,
    std::shared_ptr<NativeProbePublicationRegistry> registry,const boot::Rows& rows,Mode mode,unsigned generation,
    const ReflectionProbeNativeSourceBootstrap& bootstrap,prior::Trace& trace,const std::filesystem::path& output)
{
    NativeLocalProbeSchedule schedule;need(schedule.retain(rows.a),"production schedule retains actual updating source even when source UBO omits it");
    const auto deadline=GetTickCount64()+60000;Id frame=1000;double seconds=0;
    for(;;)
    {
        need(GetTickCount64()<deadline,"offered first absent-self packet cannot deadlock the real source/filter coordinator");trace.poll(owner,"local");
        const auto published=owner.published();if(published.valid()&&published.witness->generation==generation&&owner.safeToRelease())
        {need(schedule.completedCycle(rows.a),"only complete native publication rotates actual source scheduler");return published;}
        const auto stage=owner.producer().policy().stage();
        if(stage==ReflectionProbeUpdateStage::Idle||stage==ReflectionProbeUpdateStage::DirectFaces||stage==ReflectionProbeUpdateStage::BounceFaces)
        {
            const unsigned phase=stage==ReflectionProbeUpdateStage::BounceFaces?1u:0u,face=owner.producer().policy().faceCount()%6;
            const auto packet=capture(rows,mode,generation,phase,face);seconds+=.25;++frame;
            if(schedule.captureAllowed(rows.a,frame,seconds,trace.queued(),trace.flights())&&owner.wants(packet->source))
            {
                if((phase==0&&face==1)||(phase==1&&face==0))
                {
                    (void)resolve(*registry,owner,packet);
                    if(phase==0){negatives(*registry,owner,packet);}
                    if(generation==1&&(mode==Mode::DefaultOnly||mode==Mode::PeerOnly))bankProof(gpu,*registry,owner,packet,mode,phase,output);
                }
                std::string diagnostic;need(owner.offer(packet,owner.scope(),&diagnostic)==NativeLocalProbeUpdateCheck::Accepted,"actual coordinator queues one exact source face with optional self feedback");
                schedule.captured(frame,seconds);need(owner.ensureBootstrapForQueued(bootstrap,&diagnostic)==NativeProbeRegistryCheck::Ready,"bootstrap initialization covers exact captured rows and does not append updating source");trace.check();
            }
        }
        Sleep(1);
    }
}
static Images readSet(pf::GPU& gpu,const ReflectionProbeNativeGeneration& generation,const std::filesystem::path& output,unsigned ordinal)
{return boot::readSet(gpu,generation.radiance,generation.irradiance,output,ordinal);}
static void gpu(const std::filesystem::path& output)
{
    need(!std::filesystem::exists(output)&&std::filesystem::create_directories(output),"create-only optional-self native evidence directory");pf::GPU gpu;const boot::Rows rows;prior::Trace trace;
    auto seeds=std::make_shared<NativeProbePublicationRegistry>();need(seeds->reset(gpu.device.Get(),gpu.queue.Get(),900,901,1)==NativeProbeRegistryCheck::Ready,"empty actual dependency registry");
    boot::BootstrapOwner birth(new ReflectionProbeSourceBootstrapProducer);const auto bootstrap=boot::makeBootstrap(gpu,*birth,rows,false);
    auto def=prior::makeDefault(gpu,rows,90,seeds,trace);NativeLocalProbeSchedule defaultSchedule;need(defaultSchedule.retainDefault(rows.global),"genuine default participant is scheduled explicitly");
    const auto defaultPair=prior::drive(*def,"default",1,defaultSchedule,bootstrap,trace,[&](unsigned phase,unsigned face){return prior::capture(rows,def->producer().policy().identity(),1,phase,face);});
    auto peer=prior::makeLocal(gpu,rows,true,91,seeds,trace);NativeLocalProbeSchedule peerSchedule;need(peerSchedule.retain(rows.b),"genuine peer participant retains separate source scope");
    const auto peerPair=prior::drive(*peer,"local",1,peerSchedule,bootstrap,trace,[&](unsigned phase,unsigned face){return prior::localCapture(rows,true,1,phase,face);});
    need(defaultPair.witness->config.sourceDomain==ReflectionProbeSourceDomain::DefaultEnvironment&&peerPair.witness->config.sourceDomain==ReflectionProbeSourceDomain::BoundedEnvironmentGeometry,"real completed scene dependencies retain their original different source domains");
    (void)readSet(gpu,defaultPair,output,0);(void)readSet(gpu,peerPair,output,1);
    std::array<std::array<ReflectionProbeNativeGeneration,2>,4> publications;std::array<std::array<Images,2>,4> images;
    std::vector<boot::Owner> owners;std::vector<std::shared_ptr<NativeProbePublicationRegistry>> registries;
    for(unsigned mode=0;mode<4;++mode)
    {
        auto registry=std::make_shared<NativeProbePublicationRegistry>();need(registry->reset(gpu.device.Get(),gpu.queue.Get(),900,901,1)==NativeProbeRegistryCheck::Ready&&
            registry->publish(rows.global,defaultPair.witness->identity,defaultPair.witness->config,defaultPair)==NativeProbeRegistryCheck::Ready&&
            registry->publish(rows.b,peerPair.witness->identity,peerPair.witness->config,peerPair)==NativeProbeRegistryCheck::Ready,"each real cohort reuses exact genuinely completed default/peer publications");
        auto owner=prior::makeLocal(gpu,rows,false,100+mode,registry,trace);
        for(unsigned generation=1;generation<=2;++generation)
        {publications[mode][generation-1]=drive(gpu,*owner,registry,rows,static_cast<Mode>(mode),generation,bootstrap,trace,output);
            images[mode][generation-1]=readSet(gpu,publications[mode][generation-1],output,2+mode*2+generation-1);}
        if(mode<2)need(images[mode][0]==images[mode][1],"unused own prior RAD and fresh IR cannot affect any selected-only output bit across generations");
        if(mode>=2)need(boot::changed(images[mode][0],images[mode][1])==36,"selected own feedback affects every filtered RAD subresource without changing original scene inputs");
        for(const auto& saved:priorChecks)if(saved.identity==owner->producer().policy().identity())
        {
            rejectResolve(*registry,*saved.capture,rows.a,saved.identity,saved.generation,saved.inputs);
            auto wrong=saved.inputs;wrong.irradiance=publications[mode][1].irradiance;
            rejectResolve(*registry,*saved.capture,rows.a,saved.identity,saved.generation,wrong);
            auto stale=std::make_shared<NativeProbePublicationRegistry>();need(stale->reset(gpu.device.Get(),gpu.queue.Get(),900,901,1)==NativeProbeRegistryCheck::Ready,"stale own-version negative registry");
            need(stale->publish(rows.global,defaultPair.witness->identity,defaultPair.witness->config,defaultPair)==NativeProbeRegistryCheck::Ready&&stale->publish(rows.b,peerPair.witness->identity,peerPair.witness->config,peerPair)==NativeProbeRegistryCheck::Ready,"negative registry retains correct selected dependencies");
            auto changed=rows.a;++changed.propertyRevision;
            need(stale->publish(changed,publications[mode][0].witness->identity,publications[mode][0].witness->config,publications[mode][0])==NativeProbeRegistryCheck::Ready,"registered own source version is independently current, not fabricated UBO metadata");
            rejectResolve(*stale,*saved.capture,rows.a,saved.identity,saved.generation,saved.inputs);
        }
        owners.push_back(std::move(owner));registries.push_back(std::move(registry));
    }
    need(boot::changed(images[0][0],images[1][0])==36,"actual selected peer changes every filtered RAD image relative to default-only selection");
    need(boot::changed(images[1][0],images[2][0])==36,"actual selected own feedback changes every filtered RAD image relative to absent-self selection");
    trace.locals.clear();trace.defaults.clear();owners.clear();registries.clear();def.reset();peer.reset();birth.reset();seeds.reset();
    need(images[1][0]==readSet(gpu,publications[1][0],output,10)&&images[3][0]==readSet(gpu,publications[3][0],output,11),"independently retained publications preserve every original RAD/IR bit after source owner destruction");
    need(bankRows.size()==6&&trace.waits==0&&trace.maxFlights==1&&trace.maxQueued==1,"optional-self actual source/filter production makes bounded progress without first-packet dependency deadlock");
    transport_entry_test::requireCleanDebugQueue(gpu);
    std::ofstream report(output/"report.json");report<<"{\"schema\":\"firedodo-native-probe-optional-self-v1\",\"status\":\"pass\",\"hardwareGPUExecuted\":true,\"radianceEncoding\":\"firedodo-r11g11b10-probe-image-v1\",\"publicationSets\":12,\"imagesPerPublicationSet\":42,\"bankRows\":6,\"bankImagesPerRow\":12,\"completedCycles\":10,\"optionalSelfCycles\":8,\"nativeAnalyticSeedProducers\":0,\"GLImageUploadsToNative\":0,\"inventedSelectedRows\":0,\"sourceMetadataPreserved\":true,\"separateCallbackPairAuthenticated\":true,\"firstDirectOwnIRAbsent\":true,\"bounceFreshOwnIRNotInjectedWhenUnselected\":true,\"absentGenerationPairsBitExact\":2,\"presentFeedbackChangedRadianceSubresources\":36,\"transitionFeedbackChangedRadianceSubresources\":36,\"transitionDirectSelfFaces\":[1,3],\"transitionBounceSelfFaces\":[0,1,2,3,4,5],\"peerSelectionChangedRadianceSubresources\":36,\"ownSelectionChangedRadianceSubresources\":36,\"retainedPublicationSets\":2,\"ownSphereRadius\":20,\"ownIrradianceScale\":16,\"ownFade\":0.5,\"peerSphereRadius\":3.9,\"peerIrradianceScale\":8,\"peerFade\":0.5,\"maxGlobalNativeFlights\":"<<trace.maxFlights<<",\"maxGlobalQueuedFaces\":"<<trace.maxQueued<<",\"dependencyWaits\":"<<trace.waits<<",\"rejectedControls\":"<<rejected<<",\"fullSceneComplete\":false,\"nativeReplayReady\":false,\"liveViewerCaptureClaimed\":false,\"crossAPIPixelParityClaimed\":false,\"bankObservations\":[";
    for(unsigned at=0;at<bankRows.size();++at){const auto& row=bankRows[at];if(at)report<<',';report<<"{\"case\":"<<row.number<<",\"mode\":"<<row.mode<<",\"phase\":"<<row.phase<<",\"row\":"<<row.row<<",\"cube\":"<<row.cube<<",\"ownIrradianceAbsent\":"<<(row.ownIrAbsent?"true":"false")<<",\"packedMetadataBytesPreserved\":true,\"selectedLeaseBitsPreserved\":true}";}
    report<<"]}\n";report.close();need(bool(report),"complete bounded native optional-self evidence commits only after strict debug validation");
    std::cout<<"PASS optional self source GPU="<<checks<<" files=577"<<std::endl;
}
}
int main(int argc,char** argv)
{
    try{const bool cpuOnly=argc==2&&!std::strcmp(argv[1],"--cpu-only"),hardware=argc==3&&!std::strcmp(argv[1],"--output");
        ::require(cpuOnly||hardware,"usage: --cpu-only | --output <new-directory>");optional_self_test::cpu();if(hardware)optional_self_test::gpu(std::filesystem::absolute(std::filesystem::u8path(argv[2])));return 0;}
    catch(const std::exception& error){std::cerr<<"FAIL optional self source: "<<error.what()<<std::endl;return 1;}
}
