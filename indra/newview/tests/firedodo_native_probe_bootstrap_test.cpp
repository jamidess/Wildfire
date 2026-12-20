// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_NATIVE_LOCAL_UPDATE_FIXTURE
#error Script supplies the entrypoint-renamed original local update fixture.
#endif
#include FIREDODO_NATIVE_LOCAL_UPDATE_FIXTURE
#include "../firedodo_native_probe_bootstrap.h"
#include "../firedodo_native_probe_local_schedule.h"

namespace bootstrap_test
{
using namespace firedodo_native;
namespace previous=local_update_test;namespace chain=environment_chain_test;namespace pf=probe_filter_test;
namespace bank=spatial_bank_test;namespace local=local_source_test;
static unsigned checks=0;static void need(bool value,const char* message){++checks;::require(value,message);}
using Capture=std::shared_ptr<const ProbePbrCapturedFace>;
using Images=std::array<std::vector<std::uint8_t>,42>;
using Owner=std::unique_ptr<NativeLocalProbeUpdateCoordinator,previous::RetiredOwnerDelete>;
struct BootstrapDelete
{
    void operator()(ReflectionProbeSourceBootstrapProducer* owner) const noexcept
    {if(!owner)return;try{const auto deadline=GetTickCount64()+30000;
        while(!owner->safeToRelease()&&!owner->poisoned()&&GetTickCount64()<deadline){(void)owner->poll();Sleep(1);}
        if(owner->safeToRelease()){delete owner;return;}}
        catch(...){ /* An uncertain submission retains the whole clear owner. */ }
        std::cerr<<"retaining unsafe bootstrap test owner through process/backend teardown"<<std::endl;}
};
using BootstrapOwner=std::unique_ptr<ReflectionProbeSourceBootstrapProducer,BootstrapDelete>;
struct Rows
{
    ProbeSourceIdentity global=chain::chainStamp(1000,0),a=chain::chainStamp(2000,17),b=chain::chainStamp(1001,4);
    NativeLocalProbeUpdateScope scope(bool other=false) const
    {auto result=previous::scope();result.source=other?b:a;return result;}
    std::vector<ProbeSourceIdentity> all() const{return {global,a,b};}
};
static Capture capture(const Rows& rows,bool other,unsigned generation,unsigned phase,unsigned face,unsigned omission=0)
{
    auto observation=pf::producerObservation(rows.scope(other).config,generation,phase,face);observation.origin={{0,0,0}};
    // Keep original authored geometry/lighting and recollect both real source
    // identities against the same physical sparse row order, including peer.
    auto input=*chain::chainCapture(observation,chain::chainStamp(2000,17),omission);
    input.source.identity=other?rows.b:rows.a;input.selection.source=input.source;
    input.selection.managerEpoch=input.source.identity.managerEpoch;input.selection.rows=rows.all();
    auto influences=input.selection.volume.influences();influences[2].index[0]=rows.b.cubeIndex;
    WaterProbeVolumeSnapshot volume;
    need(volume.capture(observation.frame,input.selection.volume.revision(),input.selection.volume.resource(),
        input.selection.volume.arrayCubes(),std::move(influences),input.selection.volume.buckets())==WaterProbeVolumeCheck::Ready,
        "actual sparse source volume retains physical row mapping for both cyclic sources");
    input.selection.volume=std::move(volume);need(input.selection.valid(),"both cyclic sources retain exact selected stable row identities");
    ProbePbrViewerCapture collector;
    need(collector.begin(input.source,3,input.config.sourceDomain)&&collector.camera(input.source,input.camera),"cold source recollects exact original observed source camera");
    for(const auto& batch:input.batches)need(collector.capture(batch.geometry,batch.view,batch.drawn,batch.staticDraws,batch.riggedDraws,batch.paletteSkips),"cold source keeps original central PBR input");
    for(unsigned family=0;family<2;++family){const auto& batch=input.simpleBatches[family];const auto mode=family?TexturedMeshMode::AlphaMask:TexturedMeshMode::OpaqueSimple;
        need(batch.drawn?collector.captureSimple(mode,batch.geometry,batch.view,batch.drawn,batch.staticDraws,batch.riggedDraws,batch.paletteSkips):collector.emptySimple(mode,batch.paletteSkips),"cold source keeps original Simple input");}
    need(collector.emptyLegacy(0)&&collector.emptyFullbright(false,3)&&collector.emptyFullbright(true,3)&&collector.emptyBump(3)&&collector.emptyPostBump(3),"other admitted source families retain explicitly completed empty invocations");
    local::Room room;std::array<shiny_source_test::Input,6> assets;std::array<FullbrightShinyDrawSource,6> draws;
    for(unsigned side=0;side<6;++side)
    {
        assets[side]=shiny_source_test::input(0,128);const auto positions=chain::patch(room,side,-1.8f,0);
        for(unsigned corner=0;corner<4;++corner){auto& vertex=assets[side].vertices[corner];vertex.position=positions[corner];
            vertex.normal=room.vertices[side][corner].normal;vertex.uv=room.vertices[side][corner].uv;vertex.color={{130,230,70,128}};}
        draws[side]=assets[side].source(132000+side);
    }
    FullbrightShinySnapshot shiny;
    need(shiny.capture({observation.frame,1,132010,1},draws.data(),draws.size())==GrassCheck::Ready&&
        collector.captureShiny(shiny,room.view(observation),input.pbr.environmentTransform,6,6,0,3),
        "every cold source face owns nonempty original shiny geometry for canonical native bootstrap-reflection create/record");
    need(collector.captureEnvironment(input.environment)&&collector.lighting(input.selection,input.lighting,input.pbr)&&collector.finish(input.source,input.selection),"actual collector seals coherent environment, objects and nonempty shiny source");
    return collector.sealed();
}
static void cpu()
{
    previous::cpu();Rows rows;NativeLocalProbeSchedule schedule;
    need(!schedule.next()&&!schedule.at(0)&&schedule.size()==0,"empty production schedule selects no source");
    need(schedule.retain(rows.a)&&schedule.retain(rows.a)&&schedule.retain(rows.b)&&schedule.size()==2&&schedule.selected(rows.a),
        "actual production schedule retains exact sources idempotently and selects first");
    need(!schedule.completedCycle(rows.b)&&schedule.completedCycle(rows.a)&&schedule.selected(rows.b)&&schedule.completedCycle(rows.b)&&schedule.selected(rows.a),
        "only a completed selected cycle rotates production round robin");
    auto changed=rows.a;++changed.propertyRevision;
    need(!schedule.retain(changed)&&!schedule.retain(rows.global),"schedule rejects stale identity aliases and default-as-local source");
    for(unsigned index=2;index<8;++index){auto source=chain::chainStamp(4000+index,static_cast<int>(20+index));need(schedule.retain(source),"production local owner bound accepts eight exact sources");}
    need(!schedule.retain(chain::chainStamp(5000,40))&&schedule.size()==8,"production local owner census cannot grow beyond eight");
    need(NativeLocalProbeSchedule::sourceWorkAllowed(0,0)&&NativeLocalProbeSchedule::sourceWorkAllowed(1,0)&&
        !NativeLocalProbeSchedule::sourceWorkAllowed(2,0)&&!NativeLocalProbeSchedule::sourceWorkAllowed(0,1),"shared source-work admission rejects packet growth and actual native flight");
    need(schedule.captureAllowed(rows.a,1,0,0,0),"cold selected source is initially capture-admissible");schedule.captured(1,0);
    need(!schedule.captureAllowed(rows.a,1,1,0,0)&&!schedule.captureAllowed(rows.a,2,.249,0,0)&&schedule.captureAllowed(rows.a,2,.25,0,0)&&
        !schedule.captureAllowed(rows.b,2,1,0,0)&&!schedule.captureAllowed(rows.a,2,1,1,0)&&!schedule.captureAllowed(rows.a,2,1,0,1),
        "actual production throttle enforces source selection, once-frame, quarter-second and global queue/fence gates");
    need(!schedule.actionAllowed(0,1)&&!schedule.actionAllowed(2,-1)&&!schedule.actionAllowed(2,std::numeric_limits<double>::infinity()),"schedule rejects invalid frame/time witnesses");
    ReflectionProbeNativeSourceBootstrap empty;need(empty.empty()&&!empty.valid()&&!empty.same(empty),"default pair is absent and cannot impersonate a native clear");
    ReflectionProbeSourceBootstrapProducer producer;
    need(FAILED(producer.create(nullptr,nullptr,{900,901,80,8000,0,0},1,rows.scope().config))&&!producer.bootstrap().valid(),"missing device cannot mint source-only native bootstrap proof");
    for(unsigned other=0;other<2;++other){const auto packet=capture(rows,other!=0,1,0,0);
        need(NativeProbePublicationRegistry::validateCaptureMetadata(*packet,1)&&packet->source.identity==(other?rows.b:rows.a)&&packet->selection.rows==rows.all()&&
            packet->shinyBatch.observed&&packet->shinyBatch.drawn==6&&packet->shinyBatch.physicalDraws==6&&packet->shinyBatch.seenPhases==3,
            "both actual source collectors validate independent A-to-B and B-to-A dependency rows");}
    std::cout<<"PASS native source bootstrap CPU="<<checks<<" GPUExecuted=0"<<std::endl;
}
static void writeImage(const std::filesystem::path& path,const std::vector<std::uint8_t>& value,unsigned set,unsigned index)
{
    const bool ir=index>=36;const unsigned face=ir?index-36:index/6,mip=ir?0:index%6,side=ir?16:64u>>mip;
    need(set<12&&index<42&&value.size()==std::size_t(side)*side*4,"bounded complete original native RAD/IR image export");
    std::ofstream out;out.exceptions(std::ios::badbit|std::ios::failbit);out.open(path,std::ios::binary);
    out<<"{\"schema\":\"firedodo-r11g11b10-probe-image-v1\",\"format\":\"DXGI_FORMAT_R11G11B10_FLOAT\",\"case\":"<<set
        <<",\"imageKind\":\""<<(ir?"irradiance":"radiance")<<"\",\"face\":"<<face<<",\"mip\":"<<mip<<",\"width\":"<<side<<",\"height\":"<<side
        <<",\"pixelOrder\":\"row-major-yx\",\"pixels\":[\n";
    for(std::size_t at=0;at<value.size();at+=4){std::uint32_t word=0;std::memcpy(&word,value.data()+at,4);if(at)out<<",\n";
        out<<'['<<(word&2047u)<<','<<((word>>11)&2047u)<<','<<((word>>22)&1023u)<<']';}out<<"\n]}\n";out.close();
}
static Images readSet(pf::GPU& gpu,const ReflectionProbeNativeCube& rad,const ReflectionProbeNativeCube& ir,
    const std::filesystem::path& output,unsigned set,bool zero=false)
{
    need(rad.valid()&&ir.valid()&&rad.resource()!=ir.resource(),"diagnostic observes separate retained native RAD/IR leases");
    CloudCommandContext commands;need(SUCCEEDED(commands.create(gpu.device.Get(),gpu.queue.Get()))&&SUCCEEDED(commands.begin()),"read native proof on independent retired diagnostic queue work");
    std::array<local::Read,42> reads;
    for(unsigned index=0;index<42;++index)reads[index].record(gpu.device.Get(),commands.list(),index<36?rad.resource():ir.resource(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,index<36?index:index-36);
    need(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"all original publication/clear readbacks retire before CPU inspection");Images result;
    for(unsigned index=0;index<42;++index){auto& value=result[index];value=reads[index].read();const bool allZero=std::all_of(value.begin(),value.end(),[](std::uint8_t v){return v==0;});
        need(zero?allZero:!allZero,"every original native clear is zero and every complete local image is meaningful");
        writeImage(output/("case"+std::to_string(set)+(index<36?"-radiance":"-irradiance")+std::to_string(index<36?index:index-36)+".json"),value,set,index);}
    return result;
}
struct Event{Id source=0,manager=0,producer=0,generation=0,before=0,after=0;unsigned faceCount=0;std::string kind;};
struct Trace
{
    std::vector<NativeLocalProbeUpdateCoordinator*> owners;std::vector<Event> events;
    std::size_t maxFlights=0,maxQueued=0,maxBytes=0;unsigned waits=0;
    std::size_t flights() const
    {std::size_t count=0;for(const auto* owner:owners)count+=static_cast<std::size_t>(owner->producer().submitted()-owner->producer().policy().completedFence());return count;}
    std::size_t queued() const{std::size_t count=0;for(const auto* owner:owners)count+=owner->queuedFaces();return count;}
    void check()
    {const auto actual=flights(),packets=queued();std::size_t bytes=0;for(const auto* owner:owners)bytes+=owner->queuedBytes();
        maxFlights=(std::max)(maxFlights,actual);maxQueued=(std::max)(maxQueued,packets);maxBytes=(std::max)(maxBytes,bytes);
        need(actual<=1&&packets<=1&&bytes<=ProbePbrViewerCapture::maxPayloadBytes,"entire retained local bank owns at most one actual clear/source/filter work and one packet/64MiB");}
    HRESULT poll(NativeLocalProbeUpdateCoordinator& owner,const NativeLocalProbeUpdateScope& current)
    {const auto before=owner.producer().submitted();const auto count=owner.producer().policy().faceCount();const auto stage=owner.producer().policy().stage();std::string diagnostic;
        const auto hr=owner.poll(current,&diagnostic);if(hr!=S_OK&&hr!=E_PENDING&&hr!=S_FALSE)std::cerr<<diagnostic<<std::endl;
        need(hr==S_OK||hr==S_FALSE||hr==E_PENDING,"real source-only dependency resolution progresses without a synthetic complete seed");
        const auto after=owner.producer().submitted();need(after>=before&&after-before<=1,"one local scheduler poll submits at most one native work item");
        if(owner.waitingForNativeDependencies())++waits;
        if(after!=before){const auto now=owner.producer().policy().faceCount();events.push_back({current.source.sourceSerial,current.source.managerEpoch,owner.producer().policy().identity().epoch,owner.generation(),before,after,now,
            now==count+1?"source":stage==ReflectionProbeUpdateStage::AwaitIrradiance?"irradiance-filter":"radiance-filter"});}check();return hr;}
};
static void retire(NativeLocalProbeUpdateCoordinator& owner,Trace& trace)
{const auto deadline=GetTickCount64()+60000;while(!owner.safeToRelease()){need(GetTickCount64()<deadline,"shared global source work retires on real fence");trace.poll(owner,owner.scope());Sleep(1);}}
static Owner makeOwner(pf::GPU& gpu,const Rows& rows,bool other,Id epoch,std::shared_ptr<NativeProbePublicationRegistry> registry,Trace& trace)
{
    need(trace.flights()==0,"new local owner clear waits for bank-wide native retirement");Owner owner(new NativeLocalProbeUpdateCoordinator);std::string diagnostic;
    const auto current=rows.scope(other);need(SUCCEEDED(owner->create(gpu.device.Get(),gpu.queue.Get(),current,{900,901,epoch,current.source.sourceSerial,0,0},std::move(registry),&diagnostic)),"bounded retained local owner creates real initial native radiance clear");
    trace.owners.push_back(owner.get());trace.check();retire(*owner,trace);return owner;
}
static ReflectionProbeNativeGeneration drive(NativeLocalProbeUpdateCoordinator& owner,const Rows& rows,bool other,unsigned generation,
    unsigned omission,NativeLocalProbeSchedule& schedule,const ReflectionProbeNativeSourceBootstrap& bootstrap,Trace& trace)
{
    need(schedule.selected(owner.scope().source),"production round robin selects the actual local source cycle");const auto deadline=GetTickCount64()+60000;Id frame=1000;double seconds=0;
    for(;;)
    {
        need(GetTickCount64()<deadline,"cold cyclic local update completes automatically from explicit native clears");
        trace.poll(owner,owner.scope());const auto publication=owner.published();
        if(publication.valid()&&publication.witness->generation==generation&&owner.safeToRelease())
        {need(schedule.completedCycle(owner.scope().source),"only real completed native cycle advances production round robin");return publication;}
        const auto stage=owner.producer().policy().stage();
        if(stage==ReflectionProbeUpdateStage::Idle||stage==ReflectionProbeUpdateStage::DirectFaces||stage==ReflectionProbeUpdateStage::BounceFaces)
        {
            const unsigned phase=stage==ReflectionProbeUpdateStage::BounceFaces?1u:0u,face=owner.producer().policy().faceCount()%6;
            seconds+=.25;++frame;auto observation=pf::producerObservation(owner.scope().config,generation,phase,face);observation.origin={{0,0,0}};
            ProbeSourceContext context;context.identity=owner.scope().source;context.frame=observation.frame;context.phase=observation.phase;context.face=face;
            context.resolution=64;context.sourceExtent=observation.extent;context.origin=observation.origin;context.nearClip=observation.nearClip;context.resetFade=1;context.baseAmbiance=1;
            if(schedule.captureAllowed(owner.scope().source,frame,seconds,trace.queued(),trace.flights())&&owner.wants(context))
            {const auto packet=capture(rows,other,generation,phase,face,omission);std::string diagnostic;need(owner.offer(packet,owner.scope(),&diagnostic)==NativeLocalProbeUpdateCheck::Accepted,"production global capture policy admits exactly one original sealed next face");schedule.captured(frame,seconds);
                need(owner.ensureBootstrapForQueued(bootstrap,&diagnostic)==NativeProbeRegistryCheck::Ready,"exact queued selection initializes missing native rows without replacing complete peers");trace.check();}
        }
        Sleep(1);
    }
}
static ReflectionProbeNativeSourceBootstrap makeBootstrap(pf::GPU& gpu,ReflectionProbeSourceBootstrapProducer& producer,
    const Rows& rows,bool hold,NativeProbePublicationRegistry* registry=nullptr)
{
    std::unique_ptr<pf::Gate> gate;if(hold)gate=std::make_unique<pf::Gate>(gpu.device.Get(),gpu.queue.Get());
    need(SUCCEEDED(producer.create(gpu.device.Get(),gpu.queue.Get(),{900,901,80+rows.global.managerEpoch,8000,0,0},rows.global.managerEpoch,rows.scope().config)),"one shared neutral pair is created only by real native RAD/IR clears");
    need(producer.submitted()==1&&!producer.bootstrap().valid(),"producer cannot expose a pre-completed bootstrap pair");
    if(gate){const auto hr=producer.poll();need((hr==S_OK||hr==E_PENDING)&&!producer.bootstrap().valid()&&!producer.safeToRelease(),"held actual clear fence prevents bootstrap proof/adoption");
        if(registry)need(registry->installBootstraps(rows.all(),rows.scope().config,producer.bootstrap())!=NativeProbeRegistryCheck::Ready&&registry->size()==0,"unretired native clears cannot enter any selected dependency row");gate->release();gate.reset();}
    const auto deadline=GetTickCount64()+30000;while(!producer.safeToRelease()){need(GetTickCount64()<deadline,"source bootstrap clear retires on authoritative native fence");const auto hr=producer.poll();need(hr==S_OK||hr==E_PENDING,"native clear poll has no hidden import or synthetic completion");Sleep(1);}
    const auto pair=producer.bootstrap();need(pair.valid()&&pair.managerEpoch()==rows.global.managerEpoch&&pair.submittedFence()==1&&pair.completedFence()>=1&&pair.radiance().info().generation==0&&pair.irradiance().info().generation==0,
        "retired immutable neutral pair owns generation-zero separate native RAD/IR without a scene publication");return pair;
}
static unsigned changed(const Images& left,const Images& right)
{unsigned count=0;for(unsigned index=0;index<36;++index)count+=left[index]!=right[index];return count;}
static void gpu(const std::filesystem::path& output)
{
    need(!std::filesystem::exists(output)&&std::filesystem::create_directories(output),"create-only coherent native cold-start evidence");pf::GPU gpu;Rows rows;Trace trace;
    auto registry=std::make_shared<NativeProbePublicationRegistry>();need(registry->reset(gpu.device.Get(),gpu.queue.Get(),900,901,1)==NativeProbeRegistryCheck::Ready,"genuinely empty native registry before any analytic or complete source seed");
    need(registry->size()==0&&registry->bootstrapSize()==0&&registry->completeSize()==0,"cold start has no pre-completed dependency publication");
    BootstrapOwner bootstrapProducer(new ReflectionProbeSourceBootstrapProducer);const auto bootstrap=makeBootstrap(gpu,*bootstrapProducer,rows,true,registry.get());const auto zero=readSet(gpu,bootstrap.radiance(),bootstrap.irradiance(),output,0,true);
    const auto lightingPacket=capture(rows,false,1,0,0);ReflectionProbeGpuSourceInputs clearInputs;
    clearInputs.radiance=bootstrap.radiance();clearInputs.irradiance=bootstrap.irradiance();
    clearInputs.radianceScale=lightingPacket->pbr.radianceScale;clearInputs.irradianceScale=lightingPacket->pbr.irradianceScale;
    const auto clearMetadata=clearInputs.metadata();const auto& sourceLighting=lightingPacket->pbr;
    need(clearInputs.valid()&&!sourceLighting.validFor(sourceLighting.frame,&clearMetadata)&&sourceLighting.validFor(sourceLighting.frame,&clearMetadata,true),
        "actual neutral native pair is valid only with explicit source lighting opt-in, never ordinary default lighting");
    for(unsigned control=0;control<6;++control)
    {auto bad=clearMetadata;auto lighting=sourceLighting;if(control==0)bad.ready=false;
        if(control==1)bad.irradiance=clearMetadata.radiance;if(control==2)bad.radiance=clearMetadata.irradiance;
        if(control==3)bad.irradianceScale+=.25f;if(control==4)bad.radianceScale+=.25f;
        if(control==5){bad.irradiance={};bad.irradianceScale=lighting.irradianceScale=1;}
        need(!lighting.validFor(lighting.frame,&bad,true),"source-only lighting still rejects malformed, aliased, scalar-mismatched or unpaired clear metadata");}
    need(registry->installBootstraps(rows.all(),rows.scope().config,bootstrap)==NativeProbeRegistryCheck::Ready&&registry->size()==3&&registry->bootstrapSize()==3&&registry->completeSize()==0,
        "all three exact cyclic selection rows install one neutral pair without fabricated complete witnesses");
    for(const auto& source:rows.all())need(registry->dependencyState(source)==NativeProbeDependencyState::Bootstrap,"default and both locals begin explicitly Bootstrap");
    auto stale=rows.b;++stale.propertyRevision;need(registry->dependencyState(stale)==NativeProbeDependencyState::Stale&&registry->installBootstrap(stale,rows.scope().config,bootstrap)==NativeProbeRegistryCheck::InvalidSource,"stale source version cannot adopt an existing neutral slot");
    const auto absent=chain::chainStamp(9000,44);
    need(registry->installBootstraps({absent,stale},rows.scope().config,bootstrap)!=NativeProbeRegistryCheck::Ready&&registry->size()==3&&registry->dependencyState(absent)==NativeProbeDependencyState::Missing,"atomic selected-row initialization cannot leave a partial neutral mapping after a later stale row");
    auto wrongConfig=rows.scope().config;wrongConfig.resolution=128;
    need(registry->installBootstrap(chain::chainStamp(9000,44),wrongConfig,bootstrap)!=NativeProbeRegistryCheck::Ready,"neutral source dependency cannot cross storage profile");
    auto wrongManager=chain::chainStamp(9000,44);wrongManager.managerEpoch=2;
    need(registry->installBootstrap(wrongManager,rows.scope().config,bootstrap)!=NativeProbeRegistryCheck::Ready&&registry->size()==3,"neutral source dependency cannot cross manager epoch or partially mutate registry");
    std::vector<NativeSpatialProbeElement> neutral(3);for(unsigned index=0;index<3;++index){neutral[index].cubeIndex=static_cast<std::uint32_t>(rows.all()[index].cubeIndex);neutral[index].sourceBootstrap=bootstrap;}
    NativeSpatialProbeResources ordinary;need(FAILED(ordinary.create(gpu.device.Get(),gpu.queue.Get(),bank::volume(),neutral))&&!ordinary.ready(),"ordinary complete-publication bank rejects explicit source-only neutral rows");
    auto a=makeOwner(gpu,rows,false,30,registry,trace),b=makeOwner(gpu,rows,true,31,registry,trace);NativeLocalProbeSchedule schedule;need(schedule.retain(rows.a)&&schedule.retain(rows.b),"production scheduler retains two independent local source cycles");
    ReflectionProbeNativeGeneration forged;auto forgedWitness=std::make_shared<ReflectionProbePublishedGeneration>();forgedWitness->identity=a->producer().policy().identity();forgedWitness->config=rows.scope().config;forgedWitness->generation=1;
    forged.witness=forgedWitness;forged.radiance=bootstrap.radiance();forged.irradiance=bootstrap.irradiance();
    need(registry->publish(rows.a,a->producer().policy().identity(),rows.scope().config,forged)==NativeProbeRegistryCheck::InvalidPublication&&registry->completeSize()==0,"cleared native pair cannot be relabeled as a complete twelve-face scene publication");
    const auto a1=drive(*a,rows,false,1,0,schedule,bootstrap,trace);const auto a1bits=readSet(gpu,a1.radiance,a1.irradiance,output,1);
    auto mixedMetadata=clearMetadata;mixedMetadata.irradiance=a1.irradiance.artifact();
    need(!sourceLighting.validFor(sourceLighting.frame,&mixedMetadata,true),"neutral radiance cannot adopt another producer's completed irradiance");
    mixedMetadata=clearMetadata;mixedMetadata.radiance=a1.radiance.artifact();
    need(!sourceLighting.validFor(sourceLighting.frame,&mixedMetadata,true),"completed radiance cannot adopt neutral generation-zero irradiance");
    need(registry->dependencyState(rows.a)==NativeProbeDependencyState::Complete&&registry->dependencyState(rows.b)==NativeProbeDependencyState::Bootstrap&&registry->bootstrapSize()==2&&registry->completeSize()==1,"first native complete cycle promotes only its exact source row");
    const auto b1=drive(*b,rows,true,1,0,schedule,bootstrap,trace);const auto b1bits=readSet(gpu,b1.radiance,b1.irradiance,output,2);
    need(registry->completeSize()==2&&registry->bootstrapSize()==1&&registry->dependencyState(rows.global)==NativeProbeDependencyState::Bootstrap,"both cyclic locals promote while same-level default remains honestly neutral");
    need(registry->installBootstraps(rows.all(),rows.scope().config,bootstrap)==NativeProbeRegistryCheck::Ready&&registry->completeSize()==2&&registry->bootstrapSize()==1,"repeated initialization cannot downgrade either completed local publication");
    const auto a2=drive(*a,rows,false,2,0,schedule,bootstrap,trace);const auto a2bits=readSet(gpu,a2.radiance,a2.irradiance,output,3);
    const auto b2=drive(*b,rows,true,2,0,schedule,bootstrap,trace);const auto b2bits=readSet(gpu,b2.radiance,b2.irradiance,output,4);
    need(changed(a1bits,a2bits)==36&&changed(b1bits,b2bits)==36,"both actual second cycles evolve every filtered image through completed cyclic peers");
    {
        pf::Gate held(gpu.device.Get(),gpu.queue.Get());const auto packet=capture(rows,false,3,0,0);std::string diagnostic;
        need(a->offer(packet,a->scope(),&diagnostic)==NativeLocalProbeUpdateCheck::Accepted,"next cold-bank source queues original G3 payload");trace.poll(*a,a->scope());
        auto changedContext=packet->source;changedContext.baseAmbiance+=.25f;need(!a->wants(changedContext)&&!a->safeToRelease()&&a->published().radiance.resource()==a2.radiance.resource(),"actual changed EEP context cancels held source without releasing prior publication or native work");
        need(!schedule.captureAllowed(rows.a,9000,1000,trace.queued(),trace.flights())&&registry->completeSize()==2,"production global fence gate blocks replacement while canceled source remains in flight");held.release();
    }
    retire(*a,trace);const auto a4=drive(*a,rows,false,4,2,schedule,bootstrap,trace);const auto a4bits=readSet(gpu,a4.radiance,a4.irradiance,output,5);need(changed(a2bits,a4bits)==36,"replacement G4 original terrain edit reaches all filtered radiance subresources");
    const auto oldB=rows.b;b->invalidate();retire(*b,trace);trace.owners.erase(std::remove(trace.owners.begin(),trace.owners.end(),b.get()),trace.owners.end());b.reset();
    ++rows.b.propertyRevision;++rows.b.slotRevision;rows.b.cubeIndex=9;
    need(registry->dependencyState(oldB)==NativeProbeDependencyState::Missing&&registry->installBootstrap(rows.b,rows.scope().config,bootstrap)==NativeProbeRegistryCheck::Ready,"remapped peer gets an explicit fresh source-only dependency instead of relabeling old complete pixels");
    b=makeOwner(gpu,rows,true,32,registry,trace);schedule=NativeLocalProbeSchedule{};need(schedule.retain(rows.b)&&schedule.retain(rows.a),"remapped exact rows establish a new bounded round-robin selection");
    const auto remapped=drive(*b,rows,true,1,0,schedule,bootstrap,trace);(void)readSet(gpu,remapped.radiance,remapped.irradiance,output,6);
    need(registry->dependencyState(rows.b)==NativeProbeDependencyState::Complete&&registry->completeSize()==2,"actual remapped peer completes a new native source cycle");
    {
        pf::Gate held(gpu.device.Get(),gpu.queue.Get());std::string diagnostic;const auto packet=capture(rows,false,5,0,0);
        need(a->offer(packet,a->scope(),&diagnostic)==NativeLocalProbeUpdateCheck::Accepted,"reset case submits a real captured source behind held fence");trace.poll(*a,a->scope());
        need(registry->reset(gpu.device.Get(),gpu.queue.Get(),900,901,2)==NativeProbeRegistryCheck::Ready&&registry->size()==0,"new manager epoch clears all selection while prior actual native work is still held");
        auto changedScope=a->scope();changedScope.source.managerEpoch=2;trace.poll(*a,changedScope);
        need(!a->safeToRelease()&&!a->published().valid()&&registry->size()==0,"manager reset invalidates selection while retaining unsafe source owner");held.release();
    }
    retire(*a,trace);b->invalidate();retire(*b,trace);trace.owners.clear();a.reset();b.reset();
    bootstrapProducer.reset();
    need(a1bits==readSet(gpu,a1.radiance,a1.irradiance,output,7)&&b1bits==readSet(gpu,b1.radiance,b1.irradiance,output,8)&&zero==readSet(gpu,bootstrap.radiance(),bootstrap.irradiance(),output,9,true),"old completed and neutral leases retain every bit after remap, manager reset and owner destruction");
    rows.global.managerEpoch=rows.a.managerEpoch=rows.b.managerEpoch=2;
    need(registry->installBootstraps(rows.all(),rows.scope().config,bootstrap)!=NativeProbeRegistryCheck::Ready&&registry->size()==0,"old manager neutral pair cannot seed new-epoch rows");
    BootstrapOwner resetProducer(new ReflectionProbeSourceBootstrapProducer);const auto reset=makeBootstrap(gpu,*resetProducer,rows,false);(void)readSet(gpu,reset.radiance(),reset.irradiance(),output,10,true);
    need(!reset.same(bootstrap)&&registry->installBootstraps(rows.all(),rows.scope().config,reset)==NativeProbeRegistryCheck::Ready,"new manager cold birth requires fresh native clear proof");
    a=makeOwner(gpu,rows,false,40,registry,trace);schedule=NativeLocalProbeSchedule{};need(schedule.retain(rows.a)&&schedule.retain(rows.b),"reset schedule retains only current manager sources");
    const auto resetA=drive(*a,rows,false,1,0,schedule,reset,trace);(void)readSet(gpu,resetA.radiance,resetA.irradiance,output,11);
    need(registry->completeSize()==1&&registry->bootstrapSize()==2&&registry->dependencyState(rows.global)==NativeProbeDependencyState::Bootstrap&&trace.waits==0,"new epoch progresses actual local source from genuine cyclic neutral dependencies without synthetic complete default");
    trace.owners.clear();a.reset();transport_entry_test::requireCleanDebugQueue(gpu);
    std::ofstream report(output/"report.json");report<<"{\"schema\":\"firedodo-native-probe-bootstrap-v1\",\"status\":\"pass\",\"hardwareGPUExecuted\":true,\"radianceEncoding\":\"firedodo-r11g11b10-probe-image-v1\",\"imageSets\":12,\"radianceSubresourcesPerSet\":36,\"irradianceFacesPerSet\":6,"
        "\"nativeAnalyticSeedProducers\":0,\"defaultState\":\"Bootstrap\",\"defaultProbeLevel\":3,\"defaultScenePromoted\":false,\"bootstrapGeneration\":0,\"heldClearRejected\":true,\"allSelectedRowsBootstrapBeforeFirstSource\":true,\"ordinaryBootstrapRejected\":true,\"actualProductionSchedule\":true,\"completedCycles\":7,\"canceledCycles\":2,\"sourceOnlyClearProducerSubmissions\":2,\"internalLocalClearSubmissions\":4,"
        "\"maxGlobalNativeFlights\":"<<trace.maxFlights<<",\"maxGlobalQueuedFaces\":"<<trace.maxQueued<<",\"maxGlobalQueuedBytes\":"<<trace.maxBytes<<",\"dependencyWaits\":"<<trace.waits<<",\"fullSceneComplete\":false,\"nativeReplayReady\":false,\"GLParityClaimed\":false,\"GLImageUploadsToNative\":0,\"liveViewerCaptureClaimed\":false,\"submissionEvents\":[";
    for(unsigned index=0;index<trace.events.size();++index){const auto& event=trace.events[index];if(index)report<<',';report<<"{\"source\":"<<event.source<<",\"managerEpoch\":"<<event.manager<<",\"producerEpoch\":"<<event.producer<<",\"generation\":"<<event.generation<<",\"before\":"<<event.before<<",\"after\":"<<event.after<<",\"faceCount\":"<<event.faceCount<<",\"kind\":\""<<event.kind<<"\"}";}report<<"]}\n";report.close();need(bool(report),"complete coherent native cold-start evidence commits after original pixels and strict debug checks");
    std::cout<<"PASS native source bootstrap GPU="<<checks<<std::endl;
}
}
int main(int argc,char** argv)
{
    try{const bool cpuOnly=argc==2&&!std::strcmp(argv[1],"--cpu-only"),hardware=argc==3&&!std::strcmp(argv[1],"--output");
        ::require(cpuOnly||hardware,"usage: --cpu-only | --output <new-directory>");bootstrap_test::cpu();if(hardware)bootstrap_test::gpu(std::filesystem::absolute(std::filesystem::u8path(argv[2])));return 0;}
    catch(const std::exception& error){std::cerr<<"FAIL native source bootstrap: "<<error.what()<<std::endl;return 1;}
}
