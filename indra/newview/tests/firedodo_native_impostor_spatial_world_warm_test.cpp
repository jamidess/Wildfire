// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// A complete modern/local-probe source reaches the ordinary world retry path.
// GL rasterizes independent observations; none of its rendered pixels become
// native cache, G-buffer, shadow, lighting or composition inputs.
#pragma push_macro("main")
#undef main
#define main spatialWorldWarmUnusedSourceMain
#include "firedodo_native_impostor_spatial_source_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_impostor_main_capture.h"
#include "../firedodo_impostor_world_warm_request.h"
#include "../firedodo_native_terrain_compose.h"
#include "../firedodo_native_targets.h"
#include <chrono>

namespace impostor_spatial_world_warm_test
{
namespace spatial=impostor_spatial_source_test;
namespace modern=impostor_modern_source_test;
namespace post=impostor_post_test;
namespace base=impostor_test;
namespace accepted=legacy_ssr_test;
using Image=base::Image;
using Pixel=base::Pixel;
using Scene=mesh_spatial_test::Scene;
constexpr unsigned side=base::side;
static unsigned cpuChecks=0,sourceRequests=0,pendingQueries=0,sourcePairs=0;
static unsigned warmPixels=0,coldPixels=0,backgroundPixels=0,omissionPixels=0;
static unsigned localComponents=0,cameraComponents=0,contactComponents=0,shadowComponents=0;
static unsigned compositionPixels=0,lightingPairs=0,incompleteCensuses=0,completeCensuses=0;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }

static void depthMetadata(ImpostorGenerationSource& source,const ImpostorContactShadowParameters& contact)
{
    source.depthCamera.enabled=true; source.depthCamera.frame=801; source.depthCamera.extent={side,side};
    source.depthCamera.projection=post::contact_fixture::nativeProjection(contact.projection);
    source.depthCamera.view=spatial::identity();
    require(source.valid(),"source camera matches actual perspective body/contact generation");
}
static void sourceContract(const ImpostorGenerationSource& source)
{
    require(source.valid()&&source.hasAvatarPost&&source.depthCamera.enabled,
        "whole native source owns body, two post invocations and original native D24 camera");
    for(const auto& phase:source.avatarPost) {
        require(phase.lighting.classicMode==0&&phase.hasPbr&&phase.pbr.probesEnabled&&
            phase.hasSpatialProbes&&phase.spatial.probeLevel()==1&&
            phase.spatial.environmentTransform()==phase.pbr.environmentTransform&&
            phase.directionalShadowPermutation&&phase.shadowCasters&&phase.contact.enabled,
            "each physical eye phase owns modern local irradiance, selected source camera and native sun/contact inputs");
        bool manualBox=false;
        for(const auto& influence:phase.spatial.volume().influences()) manualBox|=influence.index[3]<0;
        require(manualBox,"active level-one source contains a real manual box rather than only the default probe");
    }
}

static void cpu()
{
    auto source=spatial::authored(spatial::scenario(spatial::Selection::Box),1,true);
    depthMetadata(source,source.avatarPost[0].contact); sourceContract(source);
    check(source.avatarPost[0].spatial.irradiance().cubes()[1].cubeIndex==3,
        "source packet preserves the actual sparse local manual-box cube identity");
    check(source.avatarPost[0].spatial.volume().influences()[1].parameters!=
        source.avatarPost[1].spatial.volume().influences()[1].parameters,
        "independent physical source phases retain different authored local lighting");
    NativeImpostorCache empty; NativeImpostorAtlasImage missing; Id observed=99;
    const ImpostorCacheStamp stamp{1,1,1};
    check(empty.acquire(1701,1702,stamp,missing)==E_UNEXPECTED&&!missing.valid(),
        "uncreated cache cannot synthesize an ordinary-world image");
    check(!empty.pendingSource(source.identity,stamp,&observed)&&observed==0,
        "uncreated cache exposes no speculative native producer ticket");
    constexpr std::uintptr_t cookie=0x98509;
    ImpostorWorldWarmRequest adopted;
    check(adopted.arm(901,1703,cookie,100,source.identity,801)&&!adopted.needsSource()&&
        !adopted.claimSource(901,101),"exact pending adoption does not authorize a second source generation");
    check(adopted.poll(901,1703,cookie,source.identity,false,102)==ImpostorWorldWarmPoll::Waiting,
        "source packet validity alone cannot complete a pending ordinary-world request");
    check(adopted.poll(902,1703,cookie,source.identity,true,103)==ImpostorWorldWarmPoll::Ready&&
        adopted.activeRenderFrame(902,cookie),"retired exact ticket admits one later main-view frame");
    check(adopted.poll(902,1703,cookie,source.identity,true,104)==ImpostorWorldWarmPoll::Waiting&&
        adopted.consumed()&&!adopted.consumed(),"ordinary-world retry is a single consumption");
    for(unsigned mode=0;mode<5;++mode) {
        ImpostorWorldWarmRequest invalid;
        check(invalid.arm(901,1703,cookie,100,source.identity,801),"independent exact-ticket negative starts armed");
        auto changed=source.identity; Id frame=902,backend=1703; auto lifetime=cookie; std::uint64_t now=101;
        if(mode==0) ++changed.generation; else if(mode==1) ++backend;
        else if(mode==2) ++lifetime; else if(mode==3) frame=901+ImpostorWorldWarmRequest::maxFrames;
        else now=100+ImpostorWorldWarmRequest::maxMilliseconds;
        check(invalid.poll(frame,backend,lifetime,changed,true,now)==ImpostorWorldWarmPoll::Failed&&
            !invalid.activeRenderFrame(frame,lifetime)&&*invalid.diagnostic(),
            "generation/backend/lifetime/frame/time changes revoke the exact settled-world request");
    }
    std::cout<<"[PASS] Spatial ordinary world warm CPU="<<cpuChecks<<" devices=0 GLContexts=0"<<std::endl;
}

// Test-only fence owners. Production cache/coordinator inspection never waits.
struct QueueGate
{
    Com<ID3D12Fence> fence; bool released=false;
    QueueGate(ID3D12Device* device,ID3D12CommandQueue* queue) {
        require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)))&&
            SUCCEEDED(queue->Wait(fence.Get(),1)),"test holds actual source/consumer queue before submission");
    }
    void release() { require(!released&&SUCCEEDED(fence->Signal(1)),"explicit test signal releases held GPU queue"); released=true; }
    ~QueueGate() { if(!released&&fence) (void)fence->Signal(1); }
};
static void drain(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    Com<ID3D12Fence> fence;
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)))&&
        SUCCEEDED(queue->Signal(fence.Get(),1)),"test retirement fence follows actual submitted producers");
    HANDLE event=CreateEvent(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"test retirement event");
    const auto hr=fence->SetEventOnCompletion(1,event);
    const auto result=SUCCEEDED(hr)?WaitForSingleObject(event,30000):WAIT_FAILED; CloseHandle(event);
    require(SUCCEEDED(hr)&&result==WAIT_OBJECT_0&&fence->GetCompletedValue()>=1&&
        fence->GetCompletedValue()!=UINT64_MAX,"explicit test fence retires actual queue without cache polling loops");
}
static ImpostorCacheBudget budget()
{
    ImpostorCacheBudget result; result.maxEntries=2; result.maxPending=1; result.maxLineages=8; return result;
}
static HRESULT request(NativeImpostorCache& cache,const ImpostorGenerationSource& source,const ImpostorCacheStamp& stamp)
{
    const auto begin=accepted::info->GetNumStoredMessages(); const auto hr=cache.request(source,stamp);
    const auto end=accepted::info->GetNumStoredMessages();
    base::samplerSpans.emplace_back(begin,end); base::clearSpans.emplace_back(begin,end); ++sourceRequests; return hr;
}
static HRESULT timedPoll(NativeImpostorCache& cache,std::size_t* published=nullptr,std::size_t* discarded=nullptr)
{
    const auto started=std::chrono::steady_clock::now(); const auto hr=cache.poll(published,discarded);
    require(std::chrono::steady_clock::now()-started<std::chrono::seconds(1),
        "ordinary cache retirement inspection never waits on a held producer"); return hr;
}
static NativeImpostorAtlasImage acquire(NativeImpostorCache& cache,const ImpostorIdentity& identity,const ImpostorCacheStamp& stamp)
{
    NativeImpostorAtlasImage image;
    require(cache.acquire(identity.avatar,identity.resource,stamp,image)==S_OK&&image.valid()&&
        sameImpostorIdentity(image.identity(),identity),"exact retired generation acquires one owned native image"); return image;
}
static void complete(ID3D12Device* device,ID3D12CommandQueue* queue,NativeImpostorCache& cache,
    std::size_t expectedPublished,std::size_t expectedDiscarded=0)
{
    drain(device,queue); std::size_t published=99,discarded=99;
    require(timedPoll(cache,&published,&discarded)==S_OK&&published==expectedPublished&&discarded==expectedDiscarded,
        "one authoritative retirement poll publishes only eligible complete native sources");
}
static Image readSource(ID3D12Device* device,ID3D12CommandQueue* queue,const NativeImpostorAtlasImage& image)
{
    require(image.valid()&&image.matchesDevice(device)&&image.depth()&&image.depthCamera().enabled&&
        image.extent().width==side&&image.extent().height==side,
        "cache source observation uses retained actual native textures and source-compatible D24");
    CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"retired source diagnostic command owner");
    std::array<CloudReadback,3> read;
    for(unsigned plane=0;plane<3;++plane) {
        auto* resource=image.color(plane); base::transition(commands.list(),resource,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(read[plane].create(device,resource,side,side))&&SUCCEEDED(read[plane].record(commands.list(),resource)),
            "independent observation copies native-owned source material only");
        base::transition(commands.list(),resource,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
    base::transition(commands.list(),image.depth(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    base::Depth24Readback depth; depth.record(device,commands.list(),image.depth());
    base::transition(commands.list(),image.depth(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"source readbacks retire before observation");
    Image result; result.depth=depth.read();
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) for(unsigned plane=0;plane<3;++plane)
        require(SUCCEEDED(read[plane].copyRgbaPixel(x,y,result.planes[plane][y*side+x])),"retired native source plane observation");
    return result;
}
static void queryPending(NativeImpostorCache& cache,const ImpostorIdentity& identity,const ImpostorCacheStamp& stamp)
{
    const auto before=cache.stats(); const auto messages=accepted::info->GetNumStoredMessages();
    const auto started=std::chrono::steady_clock::now();
    for(unsigned repeat=0;repeat<512;++repeat) {
        Id observed=0; require(cache.pendingSource(identity,stamp,&observed)&&observed==801,
            "exact source inspection retains captured frame without waiting or resubmitting"); ++pendingQueries;
    }
    require(std::chrono::steady_clock::now()-started<std::chrono::seconds(1),"bounded pure pending queries never await the producer");
    for(unsigned field=0;field<7;++field) {
        auto wrong=identity; auto revisions=stamp;
        if(field==0) ++wrong.avatar; else if(field==1) ++wrong.resource; else if(field==2) ++wrong.generation;
        else if(field==3) ++wrong.backend; else if(field==4) ++revisions.content; else if(field==5) ++revisions.view; else ++revisions.lighting;
        Id observed=99; require(!cache.pendingSource(wrong,revisions,&observed)&&observed==0,
            "foreign avatar/resource/generation/backend or revision cannot adopt another native source"); ++pendingQueries;
    }
    const auto after=cache.stats();
    require(before.pendingProducers==after.pendingProducers&&before.atlasBytes==after.atlasBytes&&
        before.published==after.published&&before.discarded==after.discarded&&accepted::info->GetNumStoredMessages()==messages,
        "pending observations change neither ownership/budget/publication nor the native command stream");
}
static void readPlanes(const std::array<CloudReadback,4>& read,const CloudReadback& depth,Image& output)
{
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const auto at=y*side+x;
        for(unsigned plane=0;plane<4;++plane) require(SUCCEEDED(read[plane].copyRgbaPixel(x,y,output.planes[plane][at])),"retired ordinary native MRT observation");
        require(SUCCEEDED(depth.copyR32fPixel(x,y,output.depth[at])),"ordinary final depth is observed as D32");
    }
}
static void recordLighting(ID3D12Device* device,ID3D12GraphicsCommandList* list,const Scene& scene,
    const TerrainLightingParameters& light,const firedodo_native_test::LegacyLightingFixture& controls,TerrainLightingDiagnosticFrame& output)
{
    TerrainSunShadowSnapshot shadow; shadow.extent={side,side}; shadow.texels.assign(side*side,controls.shadow);
    TerrainAmbientOcclusionSnapshot ao; ao.extent={side,side}; ao.texels.assign(side*side,controls.ao);
    std::string diagnostic; const auto begin=accepted::info->GetNumStoredMessages();
    const auto hr=output.record(device,list,scene.native,light,&diagnostic,&shadow,&ao,nullptr,nullptr,nullptr,&scene.pbr,true);
    base::samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
    if(FAILED(hr)) std::cerr<<"ordinary spatial main lighting: "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&output.valid(),"both ordinary native impostors enter unchanged common deferred lighting");
}
static void compareLighting(const CloudReadback& read,const Scene& scene,const avatar_test::Stock::Result& stock,const TerrainLightingParameters& light)
{
    unsigned covered=0;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const auto at=y*side+x; Pixel actual{}; require(SUCCEEDED(read.copyRgbaPixel(x,y,actual)),"retired ordinary common lighting pixel");
        if(scene.depth[at]>=1) { require(actual==Pixel{},"uncovered common geometry remains empty"); continue; }
        ++covered;
        for(unsigned channel=0;channel<3;++channel) {
            const auto expected=stock.terminal.pixels[at][channel]*light.preExposure;
            const auto bound=.002f+.001f*std::fabs(expected);
            if(!std::isfinite(actual[channel])||std::fabs(actual[channel]-expected)>=bound)
                std::cerr<<"spatial ordinary soften pixel="<<at<<" channel="<<channel<<" native="<<actual[channel]<<" stock="<<expected<<" bound="<<bound<<std::endl;
            require(std::isfinite(actual[channel])&&std::fabs(actual[channel]-expected)<bound,
                "full source-extracted common soften retains original .002+.001abs lighting bound");
        }
        require(actual[3]==1,"ordinary common lighting preserves exact covered alpha");
    }
    require(covered>0,"ordinary common lighting oracle has actual covered pixels"); ++lightingPairs;
}

static ImpostorGenerationSource generateReference(base::Oracle& deferred,spatial::Oracle& oracle,
    post::SourceTargets& target,const spatial::Phases& phases,Image& expected)
{
    auto selected=modern::fixture(true,true); ImpostorGenerationSource source;
    expected=spatial::stockGenerate(deferred,oracle,target,selected,phases,source);
    depthMetadata(source,selected.contact); sourceContract(source); return source;
}

static void run(base::Oracle& oracle,spatial::Oracle& sourceOracle,ID3D12Device* device,
    ID3D12CommandQueue* producerQueue,ID3D12CommandQueue* consumerQueue)
{
    const ImpostorCacheStamp stamp{1,1,1}; constexpr std::uintptr_t lifetime=0x98509;
    const auto warmPhases=spatial::scenario(spatial::Selection::Box); auto coldPhases=warmPhases;
    for(auto& phase:coldPhases) { phase.influences[1].parameters[0]*=.43f; phase.influences[2].parameters[0]*=1.31f; }
    post::SourceTargets glWarm(oracle,true),glCold(oracle,true); Image expectedWarm,expectedCold;
    auto warmSource=generateReference(oracle,sourceOracle,glWarm,warmPhases,expectedWarm);
    auto coldSource=generateReference(oracle,sourceOracle,glCold,coldPhases,expectedCold);
    coldSource.identity.avatar=1801; coldSource.identity.resource=1802;
    const auto warmIdentity=warmSource.identity,coldIdentity=coldSource.identity;
    require(post::differences(expectedWarm,expectedCold)>0,"two real source generations have distinguishable actual local lighting");

    // All independent negative producers finish BEFORE a queue is held below.
    auto changed=coldSource;
    for(auto& phase:changed.avatarPost) { phase.hasSpatialProbes=false; phase.spatial={}; }
    localComponents=spatial::negative(device,producerQueue,expectedCold,std::move(changed),
        "default-only source loses actual manual-box irradiance beyond original material bounds");
    changed=coldSource;
    for(unsigned phase=0;phase<2;++phase) {
        auto wrong=coldPhases[phase]; wrong.environment=modern::identityRotation;
        changed.avatarPost[phase].spatial=spatial::spatial(wrong,1);
        changed.avatarPost[phase].pbr.environmentTransform=wrong.environment;
    }
    cameraComponents=spatial::negative(device,producerQueue,expectedCold,std::move(changed),
        "substituting the main camera for the actual source camera changes local cube samples");
    changed=coldSource; for(auto& phase:changed.avatarPost) phase.contact={};
    contactComponents=spatial::negative(device,producerQueue,expectedCold,std::move(changed),
        "source per-eye native contact shadows remain decisive with local irradiance");
    changed=coldSource;
    for(auto& phase:changed.avatarPost) {
        phase.contact={}; phase.directionalShadowPermutation=false; phase.shadowCasters.reset(); phase.shadowBankLease={};
        phase.shadowParameters={}; phase.shadowScreenResolution={};
    }
    shadowComponents=spatial::negative(device,producerQueue,expectedCold,std::move(changed),
        "native source sun/contact branch cannot be omitted from the combined ordinary-world result");

    auto cache=std::make_unique<NativeImpostorCache>();
    require(cache->create(device,producerQueue,1703,budget())==S_OK,"bounded native cache serves warm and cold ordinary avatars");
    require(request(*cache,warmSource,stamp)==S_OK,"first complete modern/local-probe source is prewarmed exactly once");
    complete(device,producerQueue,*cache,1); auto warmImage=acquire(*cache,warmIdentity,stamp);
    base::compareAtlas(readSource(device,producerQueue,warmImage),expectedWarm,"prewarmed modern/manual-box source through real cache"); ++sourcePairs;
    NativeImpostorAtlasImage missing;
    require(cache->acquire(coldIdentity.avatar,coldIdentity.resource,stamp,missing)==S_FALSE&&!missing.valid(),
        "second ordinary avatar genuinely has no cached native image before preparation");

    // Executed discovery remains incomplete; its later warm draw is still
    // counted accurately. It cannot publish a partial one-avatar main frame.
    {
        ImpostorMainCapture discovery;
        require(discovery.arm(901,1703,side,side)&&discovery.deferSource(discovery.observe()),"cold executed draw defers one future source");
        const auto warmDiscovery=base::billboard(warmImage,.61f);
        require(discovery.append(discovery.observe(),lifetime,warmIdentity,warmDiscovery)&&!discovery.finish(2)&&
            discovery.stats().physical==2&&discovery.stats().owned==1&&discovery.stats().missing==1&&
            discovery.stats().unsupported==0&&!discovery.stats().complete,"initial warm-plus-cold census remains accurately incomplete");
        ImpostorBillboardFrame noPartial;
        require(!discovery.take(noPartial)&&noPartial.draws.empty(),"incomplete discovery cannot escape as a renderable frame"); ++incompleteCensuses;
    }

    QueueGate producerGate(device,producerQueue);
    require(request(*cache,coldSource,stamp)==S_OK,"cold avatar submits exactly one whole modern/spatial native generation");
    // Both native source packets and their caller-owned post assets expire
    // while the authoritative producer is still behind the real queue gate.
    coldSource={}; warmSource={};
    ImpostorWorldWarmRequest coordinator;
    require(coordinator.arm(901,1703,lifetime,100,coldIdentity,801)&&!coordinator.needsSource()&&
        !coordinator.claimSource(901,101),"coordinator adopts exact pending source instead of regenerating it");
    queryPending(*cache,coldIdentity,stamp);
    require(cache->acquire(coldIdentity.avatar,coldIdentity.resource,stamp,missing)==S_FALSE&&!missing.valid()&&timedPoll(*cache)==E_PENDING,
        "held modern/spatial producer never publishes a speculative lease");
    require(coordinator.poll(901,1703,lifetime,coldIdentity,false,102)==ImpostorWorldWarmPoll::Waiting,
        "pending exact-ticket preparation leaves final ordinary main frame deferred");
    producerGate.release(); drain(device,producerQueue); Id observed=0;
    require(cache->pendingSource(coldIdentity,stamp,&observed)&&observed==801,
        "physical GPU completion alone does not mutate authoritative pending admission");
    std::size_t published=0,discarded=0;
    require(timedPoll(*cache,&published,&discarded)==S_OK&&published==1&&discarded==0&&
        !cache->pendingSource(coldIdentity,stamp,&observed)&&observed==0,"one poll publishes exact cold generation and retires its pending ticket");
    auto coldImage=acquire(*cache,coldIdentity,stamp);
    base::compareAtlas(readSource(device,producerQueue,coldImage),expectedCold,"formerly cold modern/manual-box source through real cache"); ++sourcePairs;
    require(coordinator.poll(902,1703,lifetime,coldIdentity,coldImage.valid(),103)==ImpostorWorldWarmPoll::Ready&&
        coordinator.sourceFrame()==801&&coordinator.readyFrame()==902&&coordinator.activeRenderFrame(902,lifetime)&&
        coordinator.poll(902,1703,lifetime,coldIdentity,true,104)==ImpostorWorldWarmPoll::Waiting,
        "only real retired exact source authorizes one later ordinary-world retry");

    auto warmDraw=base::billboard(warmImage,.61f),coldDraw=base::billboard(coldImage,.37f);
    warmDraw.modelViewProjection[0]=.62f; warmDraw.modelViewProjection[3]=-.28f; warmDraw.modelViewProjection[5]=.78f;
    coldDraw.modelViewProjection[0]=.62f; coldDraw.modelViewProjection[3]=.28f; coldDraw.modelViewProjection[5]=.78f;
    require(!warmDraw.depthCamera.enabled&&!coldDraw.depthCamera.enabled,"ordinary nonself billboards retain the accepted planar consumer");
    base::GlTargets glTarget(oracle,false); glTarget.bind(); oracle.terminalDraw(warmDraw,glWarm); oracle.terminalDraw(coldDraw,glCold);
    const auto expected=glTarget.read(); glTarget.bind(); oracle.terminalDraw(warmDraw,glWarm); const auto omitted=glTarget.read();
    for(unsigned at=0;at<side*side;++at) {
        warmPixels+=std::fabs(expected.depth[at]-.61f)<.00002f; coldPixels+=std::fabs(expected.depth[at]-.37f)<.00002f;
        backgroundPixels+=expected.depth[at]>=1; omissionPixels+=std::fabs(expected.depth[at]-omitted.depth[at])>=.00002f;
    }
    require(warmPixels&&coldPixels&&backgroundPixels&&omissionPixels,"ordinary two-avatar oracle covers warm/cold/background and decisive omitted-cold control");
    ImpostorMainCapture main;
    require(main.arm(902,1703,side,side)&&main.append(main.observe(),lifetime,warmIdentity,warmDraw)&&
        main.append(main.observe(),lifetime,coldIdentity,coldDraw)&&main.finish(2)&&main.stats().complete&&
        main.stats().physical==2&&main.stats().owned==2&&!main.stats().missing&&!main.stats().unsupported,
        "retry observes and owns both exact ordinary draw leases in actual physical order");
    ImpostorBillboardFrame input; require(main.take(input)&&input.valid()&&input.draws.size()==2&&!main.take(input),"complete census transfers its frame exactly once"); ++completeCensuses;
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR; config.emissive=true;
    NativeImpostorBillboardFrame billboard; auto begin=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(billboard.create(device,consumerQueue,config,input)),"complete ordinary two-avatar frame owns both retired sources");
    base::samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages()); begin=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(billboard.record()),"ordinary native pair records actual material and D32 occlusion");
    base::clearSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
    TerrainOutputSnapshot snapshot; require(SUCCEEDED(billboard.snapshot(snapshot)),"ordinary pair exposes shared deferred scene snapshot");
    std::array<CloudReadback,4> raw; CloudReadback rawDepth;
    for(unsigned plane=0;plane<4;++plane) require(SUCCEEDED(raw[plane].create(device,billboard.output(plane),side,side))&&
        SUCCEEDED(raw[plane].record(billboard.readbackCommands(),billboard.output(plane))),"ordinary pair independent final material readback");
    require(SUCCEEDED(rawDepth.create(device,billboard.depthOutput(),side,side))&&
        SUCCEEDED(rawDepth.record(billboard.readbackCommands(),billboard.depthOutput())),"ordinary pair independent final D32 readback");
    QueueGate consumerGate(device,consumerQueue);
    require(SUCCEEDED(billboard.submit())&&billboard.ready()==E_PENDING,"final ordinary consumer remains held by its own fence");
    input={}; warmDraw={}; coldDraw={}; warmImage={}; coldImage={}; main.cancel("transferred to renderer");
    require(cache->close()==S_OK,"cache can close after transferring both completed image leases"); cache.reset();
    require(billboard.ready()==E_PENDING,"cache destruction cannot retire or free the held native billboard inputs");

    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,consumerQueue))&&SUCCEEDED(commands.begin()),"same-queue common deferred and composition command owner");
    Frame mainFrame; mainFrame.number=902; mainFrame.reset=Reset::FirstFrame; mainFrame.preExposure=1;
    TerrainSceneFrameOwner snapshotOwner; TerrainSceneInput typed; Scene scene;
    firedodo_native_test::LegacyLightingFixture controls; controls.shadow=.47f; controls.ao=.61f; controls.radiance={{.8f,.6f,.4f}};
    scene.pbr=firedodo_native_test::legacyLightingSnapshot(mainFrame.number,controls);
    require(scene.pbr.validFor(902)&&!scene.pbr.validFor(801),"later common main generation authors its own probes instead of retagging source assets");
    require(snapshotOwner.adopt(std::move(snapshot),mainFrame,{side,side},typed,Opaque|Alpha)&&
        SUCCEEDED(scene.native.record(device,commands.list(),typed)),"both ordinary sources enter common native deferred ownership");
    auto light=accepted::lighting(false); light.preExposure=mainFrame.preExposure;
    TerrainLightingDiagnosticFrame lit; recordLighting(device,commands.list(),scene,light,controls,lit);
    CloudReadback litRead; require(SUCCEEDED(litRead.create(device,lit.color(),side,side))&&SUCCEEDED(litRead.record(commands.list(),lit.color())),"common modern lighting observation");
    TerrainLitSceneInput layer; require(layer.bind(lit,scene.native),"common lit layer preserves both ordinary cached avatars");
    Targets destination; const Config targetConfig{{side,side},{side,side}};
    require(SUCCEEDED(destination.create(device,targetConfig)),"ordinary final native color/depth destination");
    TerrainLitSceneComposer composer; begin=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(composer.create(device)),"ordinary common composition owner");
    base::samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
    const float sky[4]={.03125f,.0625f,.125f,1}; begin=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(composer.record(commands.list(),layer,destination.color.Get(),destination.depth.Get(),side,side,sky)),"common native composition consumes warm and formerly cold avatars");
    base::clearSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
    base::transition(commands.list(),destination.color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
    base::transition(commands.list(),destination.depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    CloudReadback composed,composedDepth;
    require(SUCCEEDED(composed.create(device,destination.color.Get(),side,side))&&SUCCEEDED(composed.record(commands.list(),destination.color.Get()))&&
        SUCCEEDED(composedDepth.create(device,destination.depth.Get(),side,side))&&SUCCEEDED(composedDepth.record(commands.list(),destination.depth.Get())),"final composition color and D32 readbacks");
    require(SUCCEEDED(commands.submit())&&commands.ready()==E_PENDING&&billboard.ready()==E_PENDING,
        "source leases outlive cache and caller inputs through the held final composition fence");
    consumerGate.release(); require(SUCCEEDED(commands.wait(30000))&&billboard.ready()==S_OK,"only test-owned fence retires final common scene");
    Image actual; readPlanes(raw,rawDepth,actual); base::compareTerminal(actual,expected,"modern/spatial warm+cold ordinary pair keeps original terminal/depth bounds");
    scene.planes=actual.planes; scene.depth=actual.depth;
    const auto history=accepted::history(device,producerQueue,.345f); auto parameters=accepted::parameters(scene.pbr);
    parameters.frame=mainFrame.number; parameters.poisson=oracle.poisson; oracle.spatial=nullptr;
    compareLighting(litRead,scene,oracle.terminal(scene,light,history,parameters,controls),light);
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const auto at=y*side+x; Pixel wanted{},color{}; float depth=0;
        if(actual.depth[at]<1) require(SUCCEEDED(litRead.copyRgbaPixel(x,y,wanted)),"common lit native composition source");
        else std::copy(std::begin(sky),std::end(sky),wanted.begin());
        require(SUCCEEDED(composed.copyRgbaPixel(x,y,color))&&SUCCEEDED(composedDepth.copyR32fPixel(x,y,depth))&&
            color==wanted&&depth==actual.depth[at],"final composition preserves exact winning native color and D32"); ++compositionPixels;
    }
    require(coordinator.consumed()&&!coordinator.active()&&!coordinator.activeRenderFrame(902,lifetime),"successful ordinary frame consumes its single authorized retry");

    // A separate genuinely fresh path exercises claim/submission and dirty
    // revocation while the original modern/spatial producer remains retained.
    NativeImpostorCache revoked; require(revoked.create(device,producerQueue,1703,budget())==S_OK,"independent fresh-source revocation cache");
    auto stale=spatial::authored(coldPhases,1,true); depthMetadata(stale,stale.avatarPost[0].contact);
    stale.identity.generation=3; const auto staleIdentity=stale.identity; ImpostorWorldWarmRequest fresh;
    require(fresh.arm(801,1703,lifetime,200)&&fresh.needsSource()&&fresh.claimSource(801,201),"absent source receives one fresh generation claim");
    QueueGate staleGate(device,producerQueue); require(request(revoked,stale,stamp)==S_OK,"fresh source submits actual modern/local-probe native work"); stale={};
    require(fresh.submitted(801,lifetime,staleIdentity,true)&&!fresh.needsSource()&&!fresh.claimSource(801,202),"pending fresh source never authorizes repeated generation");
    require(revoked.pendingSource(staleIdentity,stamp,&observed)&&observed==801,"fresh source owns exact native pending ticket");
    require(revoked.invalidate(staleIdentity.avatar,staleIdentity.resource,stamp)==S_OK&&
        !revoked.pendingSource(staleIdentity,stamp,&observed)&&observed==0,"same-stamp dirty serial revokes pending adoption before GPU retirement");
    auto different=staleIdentity; ++different.generation;
    require(fresh.poll(802,1703,lifetime,different,false,203)==ImpostorWorldWarmPoll::Failed&&!fresh.activeRenderFrame(802,lifetime),"changed generation cannot present a stale ordinary source");
    require(revoked.close()==E_PENDING&&!revoked.pendingSource(staleIdentity,stamp,&observed),"closed cache retains physical work but authorizes no pending source");
    staleGate.release(); complete(device,producerQueue,revoked,0,1);
}
}

int main(int argc,char** argv)
{
    using namespace impostor_spatial_world_warm_test;
    cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
    require(argc==1,"spatial ordinary warm suite accepts only --cpu-only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"spatial ordinary warm native debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"spatial ordinary warm hardware factory");
    for(UINT index=0;factory->EnumAdapterByGpuPreference(index,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++index) {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"spatial ordinary warm hardware description");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break;
        }
        adapter.Reset();
    }
    require(device!=nullptr,"combined ordinary warm suite requires native hardware"); Com<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"combined ordinary warm retains bounded unfiltered debug evidence");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{}; Com<ID3D12CommandQueue> producerQueue,consumerQueue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&producerQueue)))&&
        SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&consumerQueue))),"independent actual native source and final consumer queues");
    mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=producerQueue.Get();
    spatial_alpha_test::gl_oracle::Context context; base::Oracle oracle; spatial::Oracle sourceOracle(1,true);
    run(oracle,sourceOracle,device.Get(),producerQueue.Get(),consumerQueue.Get()); base::validateDebug();
    std::cout<<"[PASS] Native impostor SPATIAL_WORLD_WARM CPU="<<cpuChecks<<" sourceRequests="<<sourceRequests
        <<" sourcePairs="<<sourcePairs<<" linkedSpatial="<<spatial::boundReads<<" linkedLighting="<<spatial::lightingReads
        <<" exactPendingQueries="<<pendingQueries<<" incompleteCensuses="<<incompleteCensuses<<" completeCensuses="<<completeCensuses
        <<" warmPixels="<<warmPixels<<" coldPixels="<<coldPixels<<" backgroundPixels="<<backgroundPixels<<" omittedCold="<<omissionPixels
        <<" omittedLocal="<<localComponents<<" wrongSourceCamera="<<cameraComponents<<" contacts="<<contactComponents<<" shadowBranch="<<shadowComponents
        <<" lightingPairs="<<lightingPairs<<" compositionPixels="<<compositionPixels
        <<" originalMaterialBounds=.0041/.00006 originalD24Steps=2 originalD32Bound=.00002"
        <<" softenBound=.002+.001abs GLRenderedImageImports=0 ordinaryPlanar=1 pendingAdopt=1 freshRevocation=1"
        <<" heldProducer=1 heldConsumer=1 finalLeasesSurviveCacheClose=1 viewerClassificationClaim=0 settledEnvironment=1"<<std::endl;
    return 0;
}
