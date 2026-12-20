// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_NATIVE_ENVIRONMENT_SOURCE_FIXTURE
#error Script supplies entrypoint-renamed native environment source fixture.
#endif
#include FIREDODO_NATIVE_ENVIRONMENT_SOURCE_FIXTURE
#include "../firedodo_native_probe_local_update.h"
#include <set>
#include <tuple>
namespace local_update_test
{
using namespace firedodo_native;
namespace env=environment_source_test;namespace chain=environment_chain_test;namespace pf=probe_filter_test;
namespace bank=spatial_bank_test;namespace local=local_source_test;
static unsigned checks=0;static void need(bool value,const char* message){++checks;::require(value,message);}
using Capture=std::shared_ptr<const ProbePbrCapturedFace>;
using Radiance=std::array<std::vector<std::uint8_t>,36>;
static NativeLocalProbeUpdateScope scope()
{
    NativeLocalProbeUpdateScope result;result.source=chain::chainStamp(2000,17);result.backendEpoch=1;
    result.config.resolution=64;result.config.probeLevel=3;result.config.sourceDomain=ReflectionProbeSourceDomain::BoundedEnvironmentGeometry;return result;
}
static Capture capture(unsigned generation,unsigned phase,unsigned face,unsigned omission=0)
{
    const auto current=scope();auto observation=pf::producerObservation(current.config,generation,phase,face);observation.origin={{0,0,0}};
    return chain::chainCapture(observation,current.source,omission);
}
static void refill(ProbePbrViewerCapture& sink,const ProbePbrCapturedFace& input)
{
    need(sink.begin(input.source,3,input.config.sourceDomain)&&sink.camera(input.source,input.camera),"sealed transfer fixture begins actual original source camera");
    for(unsigned family=0;family<2;++family)
    {const auto& batch=input.batches[family];need(batch.drawn?sink.capture(batch.geometry,batch.view,batch.drawn,batch.staticDraws,batch.riggedDraws,batch.paletteSkips):
        sink.empty(family?PbrMeshMode::AlphaMask:PbrMeshMode::Opaque,batch.paletteSkips),"sealed transfer keeps original PBR invocation");}
    for(unsigned family=0;family<2;++family)
    {const auto& batch=input.simpleBatches[family];const auto mode=family?TexturedMeshMode::AlphaMask:TexturedMeshMode::OpaqueSimple;
        need(batch.drawn?sink.captureSimple(mode,batch.geometry,batch.view,batch.drawn,batch.staticDraws,batch.riggedDraws,batch.paletteSkips):
            sink.emptySimple(mode,batch.paletteSkips),"sealed transfer keeps original Simple invocation");}
    need(sink.emptyLegacy(0)&&sink.emptyFullbright(false,3)&&sink.emptyFullbright(true,3)&&sink.emptyShiny(3)&&sink.emptyBump(3)&&sink.emptyPostBump(3)&&
        sink.captureEnvironment(input.environment)&&sink.lighting(input.selection,input.lighting,input.pbr)&&sink.finish(input.source,input.selection),"sealed transfer completes the coherent actual collector");
}
static void cpu()
{
    env::cpu();const auto current=scope();need(current.valid()&&current.matches(current),"continuous local scope owns explicit bounded source profile and stable identities");
    for(unsigned field=0;field<8;++field)
    {
        auto bad=current;if(field==0)bad.source.managerEpoch=0;if(field==1)bad.source.sourceSerial=0;if(field==2)bad.source.cubeIndex=-1;
        if(field==3)bad.backendEpoch=0;if(field==4)bad.config.sourceDomain=ReflectionProbeSourceDomain::BoundedBumpGeometry;
        if(field==5)bad.config.probeLevel=0;if(field==6)bad.config.shadows=true;if(field==7)bad.config.resolution=63;
        need(!bad.valid()&&!current.matches(bad),"continuous local scope rejects absent identities and unimplemented storage/render profiles");
    }
    auto changed=current;++changed.source.propertyRevision;need(changed.valid()&&!current.matches(changed),"a changed source property revision is a different scope");
    changed=current;++changed.source.slotRevision;need(changed.valid()&&!current.matches(changed),"a changed native slot revision is a different scope");
    const auto original=capture(1,0,0);need(NativeProbePublicationRegistry::validateCaptureMetadata(*original,1),"continuous admission shares actual complete registry CPU metadata validation");
    need(nativeLocalProbeCaptureAdmission(*original,current,ReflectionProbeSourcePhase::Direct,0)==NativeLocalProbeUpdateCheck::Accepted,"device-free coordinator admits exact original source metadata");
    need(nativeLocalProbeCaptureAdmission(*original,current,ReflectionProbeSourcePhase::Bounce,0)==NativeLocalProbeUpdateCheck::WrongFace&&
        nativeLocalProbeCaptureAdmission(*original,current,ReflectionProbeSourcePhase::Direct,1)==NativeLocalProbeUpdateCheck::WrongFace,"wrong phase or face rejects before allocating native source work");
    need(nativeLocalProbeCaptureAdmission(*original,current,ReflectionProbeSourcePhase::Direct,0,original->source.frame+1)==NativeLocalProbeUpdateCheck::Stale&&
        nativeLocalProbeCaptureAdmission(*original,current,ReflectionProbeSourcePhase::Direct,0,0,original->ticket)==NativeLocalProbeUpdateCheck::Stale,"older source frame and already consumed sealed ticket reject device-free");
    for(unsigned invalid=0;invalid<7;++invalid)
    {auto bad=*original;if(invalid==0)bad.payloadBytes=ProbePbrViewerCapture::maxPayloadBytes+1;if(invalid==1)bad.environment.observed=false;
        if(invalid==2)bad.environment.pass(ProbeEnvironmentFamily::Tree).complete=false;if(invalid==3)bad.camera.extent.width=32;
        if(invalid==4)bad.source.identity.propertyRevision++;if(invalid==5)bad.pbr.legacyLightFunc={};if(invalid==6)bad.environment.skyPolicy.classicMode=1;
        need(!NativeProbePublicationRegistry::validateCaptureMetadata(bad,1),"missing/stale/malformed captured input cannot enter continuous GPU work");}
    need(!NativeProbePublicationRegistry::validateCaptureMetadata(*original,2),"another manager epoch cannot adopt an original packet");
    ProbePbrViewerCapture transfer;refill(transfer,*original);const auto first=transfer.sealed();
    need(!transfer.takeSealed(first->ticket+1)&&transfer.sealed()==first,"wrong ticket cannot consume the viewer sealed slot");
    need(transfer.takeSealed(first->ticket)==first&&!transfer.sealed(),"matching ticket moves original ownership and empties the sealed slot");
    const auto newer=capture(2,0,0);refill(transfer,*newer);const auto second=transfer.sealed();
    need(second->ticket!=first->ticket&&!transfer.takeSealed(first->ticket)&&transfer.sealed()==second,"a stale consumer cannot remove a newer captured face");
    need(transfer.takeSealed(second->ticket)==second&&!transfer.sealed(),"newer matching ticket transfers once");
    NativeLocalProbeUpdateCoordinator empty;std::string diagnostic;auto registry=std::make_shared<NativeProbePublicationRegistry>();
    need(FAILED(empty.create(nullptr,nullptr,current,{900,901,30,2000,0,0},registry,&diagnostic))&&empty.queuedFaces()==0,"missing device cannot establish continuous GPU ownership");
    need(!empty.wants(original->source)&&empty.offer(original,current,&diagnostic)!=NativeLocalProbeUpdateCheck::Accepted&&empty.queuedFaces()==0,"uncreated coordinator does not retain an offered face");
    need(!ProbePbrCapturedFace::fullSceneComplete&&!ProbePbrCapturedFace::nativeReplayReady,"continuous bounded update does not widen live full scene/replay certification");
    std::cout<<"PASS native local update CPU="<<checks<<" devices=0 GPUExecuted=0"<<std::endl;
}
struct Event{Id tick=0,before=0,after=0,generation=0;unsigned faceCount=0;std::string kind;};
struct Feedback{Id generation=0,prior=0,irradiance=0;unsigned phase=0,face=0;float radianceScale=0,irradianceScale=0;};
struct Trace
{
    Id ticks=0;std::size_t maxQueued=0,maxBytes=0;Id maxOutstanding=0;std::vector<Event> events;std::vector<Feedback> feedback;
    std::set<std::tuple<Id,unsigned,unsigned>> inspected;
    void inspect(const NativeLocalProbeUpdateCoordinator& owner,Id generation,unsigned phase,unsigned face)
    {
        const auto inputs=owner.producer().sourceInputs();if(inputs.radiance.empty())return;
        if(!inspected.emplace(generation,phase,face).second)return;
        const auto publication=owner.published();const Id prior=publication.valid()?publication.witness->generation:0;
        need(inputs.radiance.info().generation==prior&&inputs.radianceScale==(phase?1.f:.5f)&&inputs.irradianceScale==(phase?1.f:0.f),"actual phase source uses prior radiance and stock direct/bounce scalars");
        if(phase)need(inputs.irradiance.valid()&&inputs.irradiance.info().generation==generation&&inputs.irradiance.resource()!=inputs.radiance.resource(),"bounce actual callback input retains this generation's separate completed irradiance");
        else need(inputs.irradiance.empty()||inputs.irradiance.info().generation==prior,"direct never consumes a fresh unretired irradiance generation");
        feedback.push_back({generation,prior,inputs.irradiance.empty()?0:inputs.irradiance.info().generation,phase,face,inputs.radianceScale,inputs.irradianceScale});
    }
    HRESULT poll(NativeLocalProbeUpdateCoordinator& owner,const NativeLocalProbeUpdateScope& current)
    {
        ++ticks;const auto before=owner.producer().submitted();const auto stage=owner.producer().policy().stage();const auto count=owner.producer().policy().faceCount();
        std::string diagnostic;const auto hr=owner.poll(current,&diagnostic);
        if(hr!=S_OK&&hr!=E_PENDING)std::cerr<<diagnostic<<std::endl;
        need(hr==S_OK||hr==S_FALSE||hr==E_PENDING,"continuous poll is nonblocking and has no hidden dependency fallback");
        const auto after=owner.producer().submitted();need(after>=before&&after-before<=1,"one poll tick submits at most one actual source/filter work item");
        need(after>=owner.producer().policy().completedFence(),"actual source fence completion is monotonic");
        const auto outstanding=after-owner.producer().policy().completedFence();need(outstanding<=1,"source and filters together retain at most one queued native work item");
        maxOutstanding=(std::max)(maxOutstanding,outstanding);maxQueued=(std::max)(maxQueued,owner.queuedFaces());maxBytes=(std::max)(maxBytes,owner.queuedBytes());
        need(owner.queuedFaces()<=1&&owner.queuedBytes()<=ProbePbrViewerCapture::maxPayloadBytes,"continuous original CPU packet queue remains bounded to one/64MiB");
        if(after!=before)
        {
            const auto afterCount=owner.producer().policy().faceCount();const bool source=afterCount==count+1;
            const auto kind=source?"source":stage==ReflectionProbeUpdateStage::AwaitIrradiance?"irradiance-filter":"radiance-filter";
            events.push_back({ticks,before,after,owner.generation(),source?afterCount:count,kind});
        }
        return hr;
    }
};
static void retire(NativeLocalProbeUpdateCoordinator& owner,const NativeLocalProbeUpdateScope& current,Trace& trace)
{
    const auto deadline=GetTickCount64()+60000;while(!owner.producer().retired())
    {need(GetTickCount64()<deadline,"native coordinator retires behind authoritative queue fence");trace.poll(owner,current);Sleep(1);}
}
static void drive(NativeLocalProbeUpdateCoordinator& owner,const NativeLocalProbeUpdateScope& current,unsigned generation,unsigned omission,Trace& trace)
{
    const auto deadline=GetTickCount64()+60000;
    for(;;)
    {
        need(GetTickCount64()<deadline,"continuous automatic generation completes without manual capture");
        const auto publication=owner.published();if(publication.valid()&&publication.witness->generation==generation&&owner.producer().retired())return;
        trace.poll(owner,current);
        const auto& policy=owner.producer().policy();const auto stage=policy.stage();
        if(stage==ReflectionProbeUpdateStage::Idle||stage==ReflectionProbeUpdateStage::DirectFaces||stage==ReflectionProbeUpdateStage::BounceFaces)
        {
            const unsigned phase=stage==ReflectionProbeUpdateStage::BounceFaces?1u:0u,face=policy.faceCount()%6;
            auto observation=pf::producerObservation(current.config,generation,phase,face);observation.origin={{0,0,0}};
            ProbeSourceContext context;context.identity=current.source;context.frame=observation.frame;context.phase=observation.phase;context.face=face;
            context.resolution=64;context.sourceExtent=observation.extent;context.origin=observation.origin;context.nearClip=observation.nearClip;context.resetFade=1;context.baseAmbiance=1;
            if(owner.wants(context))
            {trace.inspect(owner,generation,phase,face);std::string diagnostic;
                const auto packet=capture(generation,phase,face,omission);
                need(owner.offer(packet,current,&diagnostic)==NativeLocalProbeUpdateCheck::Accepted,"coordinator accepts exact next actual capture without a preview command");}
        }
        Sleep(1);
    }
}
static Radiance readRadiance(pf::GPU& gpu,const ReflectionProbeNativeGeneration& publication,const std::filesystem::path& output,unsigned ordinal)
{
    need(publication.valid(),"only complete published native pairs authorize original radiance reads");
    CloudCommandContext commands;need(SUCCEEDED(commands.create(gpu.device.Get(),gpu.queue.Get()))&&SUCCEEDED(commands.begin()),"retired native publication diagnostic consumer list");
    std::array<local::Read,36> reads;
    for(unsigned at=0;at<reads.size();++at)reads[at].record(gpu.device.Get(),commands.list(),publication.radiance.resource(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,at);
    need(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"publication readback consumer retires before CPU reads");Radiance result;
    for(unsigned at=0;at<reads.size();++at)
    {result[at]=reads[at].read();chain::writeRadianceImageJson(output/("case"+std::to_string(ordinal)+"-radiance"+std::to_string(at)+".json"),result[at],ordinal,at);}
    return result;
}
static std::array<std::vector<std::uint8_t>,2> selectorPair(pf::GPU& gpu,const std::vector<NativeSpatialProbeElement>& elements,
    const std::filesystem::path& output,unsigned ordinal,bool control=false)
{
    const auto volume=bank::volume();NativeSpatialProbeResources packed;
    need(SUCCEEDED(packed.create(gpu.device.Get(),gpu.queue.Get(),volume,elements)),"same-profile completed native publications create actual ordinary receiver bank");
    CloudCommandContext commands;need(SUCCEEDED(commands.create(gpu.device.Get(),gpu.queue.Get()))&&SUCCEEDED(commands.begin())&&packed.record(commands.list(),gpu.queue.Get()),"actual consumer bank packing records on its caller list");
    std::array<std::unique_ptr<bank::Selector>,2> selectors;std::array<local::Read,2> reads;
    for(unsigned direct=0;direct<2;++direct)
    {selectors[direct]=std::make_unique<bank::Selector>(gpu.device.Get(),direct!=0,false);
        selectors[direct]->record(gpu.device.Get(),commands.list(),packed,elements,control&&direct?1u:0u);
        reads[direct].record(gpu.device.Get(),commands.list(),selectors[direct]->target.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);}
    need(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"ordinary bank and direct immutable-cube references finish before original pixels read");
    std::array<std::vector<std::uint8_t>,2> result;
    for(unsigned direct=0;direct<2;++direct)
    {result[direct]=reads[direct].read();pf::writeFile(output/(std::string(control?"control":"consumer")+std::to_string(ordinal)+(direct?"-reference.bin":"-bank.bin")),result[direct]);}
    if(!control)need(result[0]==result[1],"every original ordinary receiver HDR pixel matches exact direct published cube reference");
    else need(result[0]!=result[1],"swapped immutable native cube control visibly changes ordinary spatial receiver output");return result;
}
struct RetiredOwnerDelete
{
    void operator()(NativeLocalProbeUpdateCoordinator* owner) const noexcept
    {
        if(!owner)return;
        // The diagnostic queue gate unwinds first. Assertions must still not
        // destroy submitted descriptors/resources before authoritative retire.
        try
        {
            owner->cancel();const auto deadline=GetTickCount64()+30000;
            while(!owner->safeToRelease()&&!owner->producer().poisoned()&&GetTickCount64()<deadline)
            {std::string diagnostic;(void)owner->poll(owner->scope(),&diagnostic);Sleep(1);}
            if(owner->safeToRelease()){delete owner;return;}
        }
        catch(...){ /* Retain the owner if cleanup itself cannot be proved. */ }
        std::cerr<<"retaining unsafe test coordinator until process/backend teardown"<<std::endl;
    }
};
static void gpu(const std::filesystem::path& output)
{
    need(!std::filesystem::exists(output)&&std::filesystem::create_directories(output),"create-only automatic native local update evidence");
    pf::GPU gpu;auto registry=std::make_shared<NativeProbePublicationRegistry>();const auto current=scope();
    need(registry->reset(gpu.device.Get(),gpu.queue.Get(),900,901,1)==NativeProbeRegistryCheck::Ready,"one stable native registry spans repeated local updates");
    std::unique_ptr<NativeLocalProbeUpdateCoordinator,RetiredOwnerDelete> owner(new NativeLocalProbeUpdateCoordinator);std::string diagnostic;
    need(SUCCEEDED(owner->create(gpu.device.Get(),gpu.queue.Get(),current,{900,901,30,2000,0,0},registry,&diagnostic)),"actual repeated local owner creates exactly one stable producer/fence");
    Trace trace;retire(*owner,current,trace);const auto identity=owner->producer().policy().identity();
    const auto first=capture(1,0,0);need(owner->wants(first->source),"settled native owner requests only the next actual source face");
    auto invalid=std::make_shared<ProbePbrCapturedFace>(*first);invalid->payloadBytes=ProbePbrViewerCapture::maxPayloadBytes+1;
    const auto initialSubmitted=owner->producer().submitted();
    need(owner->offer(invalid,current,&diagnostic)==NativeLocalProbeUpdateCheck::Limit&&owner->queuedFaces()==0&&owner->producer().submitted()==initialSubmitted,"oversized owned packet rejects before queueing/submitting");
    invalid=std::make_shared<ProbePbrCapturedFace>(*first);invalid->environment.observed=false;
    need(owner->offer(invalid,current,&diagnostic)==NativeLocalProbeUpdateCheck::InvalidCapture&&owner->queuedFaces()==0,"invalid complete census cannot enter continuous queue");
    need(owner->offer(first,current,&diagnostic)==NativeLocalProbeUpdateCheck::Accepted&&owner->queuedFaces()==1&&owner->queuedBytes()==first->payloadBytes,"one original captured packet is retained before native work");
    need(owner->offer(first,current,&diagnostic)==NativeLocalProbeUpdateCheck::Busy&&owner->queuedFaces()==1,"second packet cannot grow continuous source queue");
    for(unsigned wait=0;wait<3;++wait)
    {trace.poll(*owner,current);need(owner->waitingForNativeDependencies()&&owner->queuedFaces()==1&&owner->queuedBytes()==first->payloadBytes&&
        owner->producer().submitted()==initialSubmitted&&!owner->published().valid(),"missing global native dependency waits without fabricated leases, imports or source submission");}
    auto shader=std::make_shared<pf::ProducerPipeline>(gpu.device.Get());
    std::array<std::unique_ptr<ReflectionProbeGpuProducer>,2> seedProducers;std::vector<NativeSpatialProbeElement> elements(3);
    for(unsigned index=0;index<2;++index)
    {
        seedProducers[index]=std::make_unique<ReflectionProbeGpuProducer>();ReflectionProbeUpdateIdentity requested{900,901,10+index,1000+index,0,0};
        need(SUCCEEDED(seedProducers[index]->create(gpu.device.Get(),gpu.queue.Get(),requested,current.config)),"matching-profile native analytic seed producer owns real source/filter resources");
        const auto publication=bank::produce(*seedProducers[index],gpu.device.Get(),shader,1,1+index*5);
        const unsigned slot=index?2u:0u;elements[slot]={index?4u:0u,publication.witness->identity,publication};
        const auto source=chain::chainStamp(1000+index,index?4:0);
        need(owner->publishDependency(source,publication.witness->identity,current.config,publication,&diagnostic)==NativeProbeRegistryCheck::Ready,"real completed same-level native dependency enables source feedback");
        if(!index)
        {trace.poll(*owner,current);need(owner->waitingForNativeDependencies()&&owner->queuedFaces()==1&&owner->producer().submitted()==initialSubmitted,
            "missing native neighbor still waits after global native seed becomes available");}
        need(owner->publishDependency(source,publication.witness->identity,current.config,publication,&diagnostic)==NativeProbeRegistryCheck::StaleGeneration,"duplicate native dependency cannot replace an equal publication generation");
    }
    trace.inspect(*owner,1,0,0);trace.poll(*owner,current);need(owner->queuedFaces()==0,"same retained packet resumes when actual native dependencies arrive without recapture");
    drive(*owner,current,1,0,trace);const auto firstPublication=owner->published();
    need(firstPublication.valid()&&firstPublication.witness->generation==1&&firstPublication.witness->faces.size()==12&&registry->size()==3,"first continuous update publishes one complete native pair into the same registry");
    const auto firstPixels=readRadiance(gpu,firstPublication,output,0);
    drive(*owner,current,2,0,trace);const auto secondPublication=owner->published();
    need(secondPublication.valid()&&secondPublication.witness->generation==2&&secondPublication.witness->identity==identity&&registry->size()==3,
        "same producer/fence and stable registry replace complete native generation without slot growth");
    const auto secondPixels=readRadiance(gpu,secondPublication,output,1);unsigned feedbackChanged=0;
    for(unsigned index=0;index<36;++index)feedbackChanged+=firstPixels[index]!=secondPixels[index];
    need(feedbackChanged==36,"same original scene changes every filtered image through actual repeated-generation native feedback");
    const auto stale=owner->offer(first,current,&diagnostic);
    need(stale==NativeLocalProbeUpdateCheck::Stale&&owner->queuedFaces()==0,"already consumed original sealed packet cannot be reused in a newer generation");
    const auto canceled=capture(3,0,0);
    {
        pf::Gate held(gpu.device.Get(),gpu.queue.Get());
        auto packet=canceled;need(owner->offer(packet,current,&diagnostic)==NativeLocalProbeUpdateCheck::Accepted,"cancellation case queues one actual original source packet");
        trace.poll(*owner,current);need(!owner->producer().retired()&&owner->queuedFaces()==0,"actual source work remains pending behind held native GPU queue fence");
        auto changedContext=packet->source;changedContext.baseAmbiance+=.25f;
        need(!owner->wants(changedContext)&&owner->lastCheck()==NativeLocalProbeUpdateCheck::Stale&&owner->producer().policy().stage()==ReflectionProbeUpdateStage::Idle,
            "same-identity EEP ambiance change cancels the frozen generation instead of stranding continuous update");
        need(!owner->safeToRelease()&&!owner->producer().retired()&&owner->published().witness->generation==2&&owner->published().radiance.resource()==secondPublication.radiance.resource(),
            "changed-context cancellation cannot release in-flight source owner or replace prior complete publication");
        need(owner->offer(capture(4,0,0,2),current,&diagnostic)==NativeLocalProbeUpdateCheck::Busy,"replacement stays blocked while canceled native source remains in flight");
        trace.poll(*owner,current);need(!owner->safeToRelease(),"nonblocking cancel poll preserves actual fence retention");held.release();
    }
    retire(*owner,current,trace);need(owner->safeToRelease()&&owner->published().witness->generation==2,"canceled generation never publishes after its fence retires");
    drive(*owner,current,4,2,trace);const auto fourthPublication=owner->published();
    need(fourthPublication.valid()&&fourthPublication.witness->generation==4&&fourthPublication.witness->identity==identity&&registry->size()==3,
        "replacement consumes generation4 after cancel3 without re-creating producer or native source identity");
    const auto fourthPixels=readRadiance(gpu,fourthPublication,output,2);unsigned revisionChanged=0;
    for(unsigned index=0;index<36;++index)revisionChanged+=secondPixels[index]!=fourthPixels[index];
    need(revisionChanged==36,"changed original terrain contribution reaches every replacement filtered image");
    auto changed=current;++changed.source.propertyRevision;need(owner->poll(changed,&diagnostic)==S_FALSE&&!owner->published().valid()&&registry->size()==2&&owner->safeToRelease(),
        "changed source property scope revokes new selection and drains without relabeling old complete publications");
    owner.reset();
    const auto firstRetained=readRadiance(gpu,firstPublication,output,3),secondRetained=readRadiance(gpu,secondPublication,output,4);
    need(firstPixels==firstRetained&&secondPixels==secondRetained,"all original old-generation bits survive replacement, held cancellation, invalidation and producer destruction");
    const std::array<ReflectionProbeNativeGeneration,3> publications{{firstPublication,secondPublication,fourthPublication}};
    for(unsigned ordinal=0;ordinal<publications.size();++ordinal)
    {elements[1]={17,identity,publications[ordinal]};(void)selectorPair(gpu,elements,output,ordinal);}
    (void)selectorPair(gpu,elements,output,2,true);
    transport_entry_test::requireCleanDebugQueue(gpu);
    std::ofstream report(output/"report.json");
    report<<"{\"schema\":\"firedodo-native-probe-local-update-v1\",\"status\":\"pass\",\"hardwareGPUExecuted\":true,\"completedGenerations\":[1,2,4],\"canceledGeneration\":3,"
        "\"sameOriginalSceneGenerations\":[1,2],\"modifiedOriginalTerrainGeneration\":4,\"radianceEncoding\":\"firedodo-r11g11b10-image-v1\",\"radianceSets\":5,\"radianceSubresourcesPerSet\":36,"
        "\"ordinaryConsumerPairs\":3,\"consumerWidth\":64,\"consumerHeight\":32,\"nativeDependencySeedFixture\":\"analytic-native-GPU-source-filter\","
        "\"consumerComparison\":\"packed-bank-vs-original-native-cubes-same-selector\",\"independentSelectorArithmeticOracle\":false,"
        "\"waitedForDefaultAndNeighbor\":true,\"resumedWithoutRecapture\":true,\"previousPublicationPreservedOnCancel\":true,\"retainedAfterProducerDestruction\":true,"
        "\"invalidatedScopeRevokedSelection\":true,\"sourceFaceReadbackClaimed\":false,\"fullSceneComplete\":false,\"nativeReplayReady\":false,\"liveViewerCaptureClaimed\":false,\"GLParityClaimed\":false,\"GLImageUploadsToNative\":0,"
        "\"feedbackChangedSubresources\":"<<feedbackChanged<<",\"revisionChangedSubresources\":"<<revisionChanged<<",\"ticks\":"<<trace.ticks<<",\"maxQueuedFaces\":"<<trace.maxQueued<<",\"maxQueuedBytes\":"<<trace.maxBytes
        <<",\"maxOutstandingSourceWork\":"<<trace.maxOutstanding<<",\"submissionEvents\":[";
    for(unsigned at=0;at<trace.events.size();++at)
    {const auto& event=trace.events[at];if(at)report<<',';report<<"{\"tick\":"<<event.tick<<",\"before\":"<<event.before<<",\"after\":"<<event.after
        <<",\"generation\":"<<event.generation<<",\"faceCount\":"<<event.faceCount<<",\"kind\":\""<<event.kind<<"\"}";}
    report<<"],\"feedbackObservations\":[";
    for(unsigned at=0;at<trace.feedback.size();++at)
    {const auto& value=trace.feedback[at];if(at)report<<',';report<<"{\"generation\":"<<value.generation<<",\"phase\":"<<value.phase<<",\"face\":"<<value.face
        <<",\"priorRadianceGeneration\":"<<value.prior<<",\"irradianceGeneration\":"<<value.irradiance<<",\"radianceScale\":"<<value.radianceScale<<",\"irradianceScale\":"<<value.irradianceScale<<'}';}
    report<<"]}\n";report.close();need(bool(report),"automatic continuous evidence commits after all original pixels, lifecycle and debug checks");
    std::cout<<"PASS automatic native local update GPU="<<checks<<std::endl;
}
}
int main(int argc,char** argv)
{
    try{const bool cpuOnly=argc==2&&!std::strcmp(argv[1],"--cpu-only"),hardware=argc==3&&!std::strcmp(argv[1],"--output");
        ::require(cpuOnly||hardware,"usage: --cpu-only | --output <new-directory>");local_update_test::cpu();
        if(hardware)local_update_test::gpu(std::filesystem::absolute(std::filesystem::u8path(argv[2])));return 0;}
    catch(const std::exception& error){std::cerr<<"FAIL native local update: "<<error.what()<<std::endl;return 1;}
}
