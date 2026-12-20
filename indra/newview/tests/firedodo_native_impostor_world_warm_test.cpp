// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Exact pending-source admission and a genuinely cold ordinary impostor beside
// a prewarmed avatar. GL oracle images remain observations, never native inputs.
#pragma push_macro("main")
#undef main
#define main worldWarmUnusedSceneMain
#include "firedodo_native_impostor_scene_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_impostor_world_warm_request.h"

namespace impostor_world_warm_test
{
namespace base=impostor_test;
namespace cached=impostor_cache_test;
namespace shared=impostor_scene_test;
namespace accepted=legacy_ssr_test;
using Image=base::Image;
using Pixel=base::Pixel;
constexpr unsigned side=base::side;
static unsigned cpuChecks=0,pendingQueries=0,sourceRequests=0,compositionPixels=0;
static unsigned warmPixels=0,coldPixels=0,backgroundPixels=0,omissionPixels=0;
static void check(bool condition,const char* label) { ++cpuChecks; require(condition,label); }

static void cpu()
{
    NativeImpostorCache empty; const ImpostorCacheStamp stamp{1,2,3};
    const ImpostorIdentity identity{1701,1702,1,1703};
    for(unsigned field=0;field<8;++field) {
        auto key=identity; auto revisions=stamp;
        if(field==1) key.avatar=0; else if(field==2) key.resource=0;
        else if(field==3) key.generation=0; else if(field==4) key.backend=0;
        else if(field==5) revisions.content=0; else if(field==6) revisions.view=0;
        else if(field==7) revisions.lighting=0;
        Id frame=99;
        check(!empty.pendingSource(key,revisions,&frame)&&frame==0,
            "uncreated/invalid exact pending observation clears source frame without device creation");
    }
    check(!empty.pendingSource(identity,stamp),"optional pending-source frame output is genuinely optional");
    std::cout<<"[PASS] Ordinary impostor warm CPU="<<cpuChecks<<" devices=0 GLContexts=0"<<std::endl;
}

static void queryNegatives(NativeImpostorCache& cache,const ImpostorIdentity& identity,
    const ImpostorCacheStamp& stamp,Id expectedFrame)
{
    const auto before=cache.stats();
    const auto messages=accepted::info->GetNumStoredMessages();
    const auto started=std::chrono::steady_clock::now();
    for(unsigned repeat=0;repeat<512;++repeat) {
        Id observed=0;
        require(cache.pendingSource(identity,stamp,&observed)&&observed==expectedFrame,
            "held source exposes exact owned authored frame without polling or resubmitting"); ++pendingQueries;
    }
    require(std::chrono::steady_clock::now()-started<std::chrono::seconds(1),
        "pure pending inspection never waits on the held native queue");
    for(unsigned field=0;field<7;++field) {
        auto wrong=identity; auto revisions=stamp;
        if(field==0) ++wrong.avatar; else if(field==1) ++wrong.resource;
        else if(field==2) ++wrong.generation; else if(field==3) ++wrong.backend;
        else if(field==4) ++revisions.content; else if(field==5) ++revisions.view;
        else ++revisions.lighting;
        Id observed=99;
        require(!cache.pendingSource(wrong,revisions,&observed)&&observed==0,
            "foreign avatar/resource/generation/backend or revision cannot claim another source producer"); ++pendingQueries;
    }
    const auto after=cache.stats();
    require(before.pendingProducers==after.pendingProducers&&before.atlasBytes==after.atlasBytes&&
        before.published==after.published&&before.discarded==after.discarded&&
        accepted::info->GetNumStoredMessages()==messages,
        "repeated source observations leave exact producer ownership and GPU command stream unchanged");
}

static void run(base::Oracle& oracle,ID3D12Device* device,
    ID3D12CommandQueue* producerQueue,ID3D12CommandQueue* consumerQueue)
{
    const ImpostorCacheStamp stamp{1,1,1};
    auto warmFixture=cached::material({{.19f,.43f,.71f,1}});
    auto coldFixture=cached::material({{.83f,.27f,.11f,1}});
    coldFixture.image=avatar_test::texture(38503,{{{.83f,.27f,.11f,1}},{{.83f,.27f,.11f,0}},
        {{.83f,.27f,.11f,1}},{{.83f,.27f,.11f,1}}},2,2);
    coldFixture.image.filter=SkyTextureFilter::Point;
    coldFixture.image.u=coldFixture.image.v=SkyTextureWrap::Clamp;
    const std::vector<base::Fixture> warmFixtures{warmFixture},coldFixtures{coldFixture};
    base::GlTargets glWarm(oracle,true),glCold(oracle,true);
    (void)oracle.generate(glWarm,warmFixtures); (void)oracle.generate(glCold,coldFixtures);
    auto cache=std::make_unique<NativeImpostorCache>();
    require(cache->create(device,producerQueue,1703,cached::budget())==S_OK,"ordinary warm test creates bounded native cache");
    auto warmSource=base::source(warmFixtures);
    require(cached::request(*cache,warmSource,stamp)==S_OK,"first avatar is prewarmed exactly once"); ++sourceRequests;
    cached::complete(device,producerQueue,*cache,1);
    auto warmImage=cached::acquire(*cache,1701,1702,stamp);
    Id observed=99;
    require(!cache->pendingSource(warmSource.identity,stamp,&observed)&&observed==0,
        "already retired warm image is not misreported as a pending source");
    auto coldSource=base::source(coldFixtures); coldSource.identity.avatar=1801; coldSource.identity.resource=1802;
    const auto coldIdentity=coldSource.identity; const Id coldFrame=coldSource.avatar.identity().frame;
    NativeImpostorAtlasImage missing;
    require(cache->acquire(1801,1802,stamp,missing)==S_FALSE&&!missing.valid(),
        "second ordinary avatar genuinely starts cold with no rendered-image fallback");
    cached::QueueGate producerGate(device,producerQueue);
    require(cached::request(*cache,coldSource,stamp)==S_OK,"cold avatar submits exactly one complete native source"); ++sourceRequests;
    coldSource={}; warmSource={};
    constexpr std::uintptr_t lifetime=0x38509;
    ImpostorWorldWarmRequest coordinator;
    require(coordinator.arm(901,1703,lifetime,100,coldIdentity,coldFrame)&&!coordinator.needsSource()&&
        !coordinator.claimSource(901,101),"world warm coordinator adopts the exact pending source and never authorizes a duplicate generation");
    queryNegatives(*cache,coldIdentity,stamp,coldFrame);
    require(cache->acquire(1801,1802,stamp,missing)==S_FALSE&&!missing.valid()&&cached::timedPoll(*cache)==E_PENDING,
        "pending admission does not publish a speculative native image");
    require(coordinator.poll(901,1703,lifetime,coldIdentity,false,102)==ImpostorWorldWarmPoll::Waiting,
        "held authoritative producer leaves ordinary scene retry waiting without a viewer or GPU wait");
    producerGate.release(); cached::drain(device,producerQueue);
    observed=0;
    require(cache->pendingSource(coldIdentity,stamp,&observed)&&observed==coldFrame,
        "inspection remains an owned-pending observation even after GPU completion until authoritative cache poll");
    std::size_t published=0,discarded=0;
    require(cache->poll(&published,&discarded)==S_OK&&published==1&&discarded==0&&
        !cache->pendingSource(coldIdentity,stamp,&observed)&&observed==0,
        "one retirement poll publishes the exact source and clears pending status");
    auto coldImage=cached::acquire(*cache,1801,1802,stamp);
    require(coordinator.poll(902,1703,lifetime,coldIdentity,coldImage.valid(),103)==ImpostorWorldWarmPoll::Ready&&
        coordinator.activeRenderFrame(902,lifetime)&&
        coordinator.poll(902,1703,lifetime,coldIdentity,true,104)==ImpostorWorldWarmPoll::Waiting,
        "real retired cache lease authorizes exactly one later ordinary main-view frame");
    auto warmDraw=base::billboard(warmImage,.61f),coldDraw=base::billboard(coldImage,.37f);
    warmDraw.modelViewProjection[0]=.62f; warmDraw.modelViewProjection[3]=-.28f;
    warmDraw.modelViewProjection[5]=.78f;
    coldDraw.modelViewProjection[0]=.62f; coldDraw.modelViewProjection[3]=.28f;
    coldDraw.modelViewProjection[5]=.78f;
    require(!warmDraw.depthCamera.enabled&&!coldDraw.depthCamera.enabled,
        "ordinary moving-camera planar path remains unchanged by warm scheduling");
    base::GlTargets glTarget(oracle,false); glTarget.bind();
    oracle.terminalDraw(warmDraw,glWarm); oracle.terminalDraw(coldDraw,glCold);
    const auto expected=glTarget.read();
    glTarget.bind(); oracle.terminalDraw(warmDraw,glWarm); const auto omitted=glTarget.read();
    for(unsigned at=0;at<side*side;++at) {
        warmPixels+=std::fabs(expected.depth[at]-.61f)<.00002f;
        coldPixels+=std::fabs(expected.depth[at]-.37f)<.00002f;
        backgroundPixels+=expected.depth[at]>=1;
        omissionPixels+=std::fabs(expected.depth[at]-omitted.depth[at])>=.00002f;
    }
    require(warmPixels&&coldPixels&&backgroundPixels&&omissionPixels,
        "two-avatar oracle decisively covers warm, cold, background and omitted-cold negative control");
    auto input=base::frame({warmDraw,coldDraw}); input.frame=902;
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR; config.emissive=true;
    NativeImpostorBillboardFrame billboard; auto messageBegin=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(billboard.create(device,consumerQueue,config,input)),"both retired avatars enter one ordinary native billboard frame");
    base::samplerSpans.emplace_back(messageBegin,accepted::info->GetNumStoredMessages());
    messageBegin=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(billboard.record()),"two native avatar billboards record with actual D32 occlusion");
    base::clearSpans.emplace_back(messageBegin,accepted::info->GetNumStoredMessages());
    TerrainOutputSnapshot snapshot; require(SUCCEEDED(billboard.snapshot(snapshot)),"ordinary warm frame exposes native shared-scene snapshot");
    std::array<CloudReadback,4> raw; CloudReadback rawDepth;
    for(unsigned plane=0;plane<4;++plane)
        require(SUCCEEDED(raw[plane].create(device,billboard.output(plane),side,side))&&
            SUCCEEDED(raw[plane].record(billboard.readbackCommands(),billboard.output(plane))),"ordinary pair independent material readback");
    require(SUCCEEDED(rawDepth.create(device,billboard.depthOutput(),side,side))&&
        SUCCEEDED(rawDepth.record(billboard.readbackCommands(),billboard.depthOutput())),"ordinary pair independent D32 readback");
    cached::QueueGate consumerGate(device,consumerQueue);
    require(SUCCEEDED(billboard.submit())&&billboard.ready()==E_PENDING,"final pair consumer remains held on its own fence");
    input={}; warmDraw={}; coldDraw={}; warmImage={}; coldImage={};
    require(cache->close()==S_OK,"cache may close after transferring both source leases to final consumer"); cache.reset();
    require(billboard.ready()==E_PENDING,"cache destruction neither retires nor releases held ordinary consumer leases");

    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,consumerQueue))&&SUCCEEDED(commands.begin()),"shared downstream same-queue command list");
    Frame mainFrame; mainFrame.number=902; mainFrame.reset=Reset::FirstFrame; mainFrame.preExposure=1.f;
    TerrainSceneFrameOwner snapshotOwner; TerrainSceneInput typed; shared::Scene scene;
    firedodo_native_test::LegacyLightingFixture controls; controls.shadow=.47f; controls.ao=.61f;
    controls.radiance={{.8f,.6f,.4f}};
    // The inherited probe helper authors frame 801. This is a genuinely later
    // main-view generation, so author its outer packet and both owned cubes at
    // the admitted retry frame rather than retagging older probe metadata.
    scene.pbr=firedodo_native_test::legacyLightingSnapshot(mainFrame.number,controls);
    require(scene.pbr.validFor(mainFrame.number)&&!scene.pbr.validFor(801),
        "ordinary retry owns its exact later-frame probe packet and cube generations");
    require(snapshotOwner.adopt(std::move(snapshot),mainFrame,{side,side},typed,Opaque|Alpha)&&
        SUCCEEDED(scene.native.record(device,commands.list(),typed)),"both cached avatars enter common deferred scene ownership");
    auto light=accepted::lighting(true); light.preExposure=mainFrame.preExposure;
    TerrainLightingDiagnosticFrame lit;
    shared::recordLighting(device,commands.list(),scene,light,controls,lit);
    CloudReadback litRead; require(SUCCEEDED(litRead.create(device,lit.color(),side,side))&&
        SUCCEEDED(litRead.record(commands.list(),lit.color())),"ordinary pair common lighting readback");
    TerrainLitSceneInput layer; require(layer.bind(lit,scene.native),"common lit layer preserves both ordinary avatars");
    Targets destination; const Config targetConfig{{side,side},{side,side}};
    require(SUCCEEDED(destination.create(device,targetConfig)),"ordinary pair native composition destination");
    TerrainLitSceneComposer composer; messageBegin=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(composer.create(device)),"ordinary pair shared scene compositor");
    base::samplerSpans.emplace_back(messageBegin,accepted::info->GetNumStoredMessages());
    const float sky[4]={.03125f,.0625f,.125f,1}; messageBegin=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(composer.record(commands.list(),layer,destination.color.Get(),destination.depth.Get(),side,side,sky)),
        "native common compositor consumes the ordinary pair with sky fallback");
    base::clearSpans.emplace_back(messageBegin,accepted::info->GetNumStoredMessages());
    base::transition(commands.list(),destination.color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
    base::transition(commands.list(),destination.depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    CloudReadback composed,composedDepth;
    require(SUCCEEDED(composed.create(device,destination.color.Get(),side,side))&&SUCCEEDED(composed.record(commands.list(),destination.color.Get()))&&
        SUCCEEDED(composedDepth.create(device,destination.depth.Get(),side,side))&&SUCCEEDED(composedDepth.record(commands.list(),destination.depth.Get())),
        "ordinary pair final native color and D32 readback");
    require(SUCCEEDED(commands.submit())&&commands.ready()==E_PENDING&&billboard.ready()==E_PENDING,
        "both native source leases survive cache destruction through held final scene fence");
    consumerGate.release(); require(SUCCEEDED(commands.wait(30000))&&billboard.ready()==S_OK,"explicit test fence retires final pair scene");
    Image actual; shared::readPlanes(raw,rawDepth,actual);
    base::compareTerminal(actual,expected,"prewarmed plus formerly cold ordinary avatars retain original material/depth bounds");
    scene.planes=actual.planes; scene.depth=actual.depth;
    const auto history=accepted::history(device,producerQueue,.345f); auto parameters=accepted::parameters(scene.pbr);
    parameters.poisson=oracle.poisson; oracle.spatial=nullptr;
    shared::compareLighting(litRead,scene,oracle.terminal(scene,light,history,parameters,controls),light);
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const auto at=y*side+x; Pixel wanted{},color{}; float depth=0;
        if(actual.depth[at]<1) require(SUCCEEDED(litRead.copyRgbaPixel(x,y,wanted)),"lit ordinary pair source pixel");
        else std::copy(std::begin(sky),std::end(sky),wanted.begin());
        require(SUCCEEDED(composed.copyRgbaPixel(x,y,color))&&SUCCEEDED(composedDepth.copyR32fPixel(x,y,depth))&&
            color==wanted&&depth==actual.depth[at],"final common composition preserves exact winning native color and D32"); ++compositionPixels;
    }
    require(coordinator.consumed()&&!coordinator.active()&&!coordinator.activeRenderFrame(902,lifetime),
        "successful final ordinary scene consumes its admitted retry exactly once");

    // A new ordinary generation revokes accepted pending input immediately,
    // even while that exact source is still physically held on the queue.
    NativeImpostorCache revoked; require(revoked.create(device,producerQueue,1703,cached::budget())==S_OK,"independent revoked-pending fixture");
    auto stale=base::source(warmFixtures,3); const auto staleIdentity=stale.identity;
    const Id staleFrame=stale.avatar.identity().frame;
    ImpostorWorldWarmRequest fresh;
    require(fresh.arm(staleFrame,1703,lifetime,200)&&fresh.needsSource()&&fresh.claimSource(staleFrame,201),
        "genuinely absent ordinary source receives one explicit bounded generation claim");
    cached::QueueGate staleGate(device,producerQueue);
    require(cached::request(revoked,stale,stamp)==S_OK,"revocation fixture submits one actual source"); ++sourceRequests;
    require(fresh.submitted(staleFrame,lifetime,staleIdentity,true)&&!fresh.needsSource()&&!fresh.claimSource(staleFrame,202),
        "submitted fresh source cannot cause repeated regeneration while pending");
    observed=0; require(revoked.pendingSource(staleIdentity,stamp,&observed),"fresh held revocation fixture is pending");
    require(revoked.invalidate(staleIdentity.avatar,staleIdentity.resource,stamp)==S_OK&&
        !revoked.pendingSource(staleIdentity,stamp,&observed)&&observed==0,
        "same-stamp dirty serial revokes pending-source authorization without guessing producer completion");
    auto changed=staleIdentity; ++changed.generation;
    require(fresh.poll(staleFrame+1,1703,lifetime,changed,false,203)==ImpostorWorldWarmPoll::Failed&&
        !fresh.activeRenderFrame(staleFrame+1,lifetime),"ordinary generation change revokes the retry rather than presenting a stale source lease");
    require(revoked.close()==E_PENDING&&!revoked.pendingSource(staleIdentity,stamp,&observed)&&observed==0,
        "closed cache cannot authorize pending work although physical ownership remains retained");
    staleGate.release(); cached::complete(device,producerQueue,revoked,0,1);
}
}

int main(int argc,char** argv)
{
    using namespace impostor_world_warm_test; cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
    require(argc==1,"ordinary warm suite accepts only CPU-only flag");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"ordinary warm hardware debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"ordinary warm hardware factory");
    for(UINT index=0;factory->EnumAdapterByGpuPreference(index,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++index) {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"ordinary warm adapter metadata");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break;
        } adapter.Reset();
    }
    require(device!=nullptr,"ordinary warm suite uses actual native hardware"); Com<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"ordinary warm unfiltered bounded debug queue");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{}; Com<ID3D12CommandQueue> producerQueue,consumerQueue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&producerQueue)))&&
        SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&consumerQueue))),"ordinary warm independent producer and held consumer queues");
    mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=producerQueue.Get();
    spatial_alpha_test::gl_oracle::Context context; base::Oracle oracle;
    run(oracle,device.Get(),producerQueue.Get(),consumerQueue.Get()); base::validateDebug();
    std::cout<<"[PASS] Ordinary impostor WORLD WARM CPU="<<cpuChecks<<" exactPendingQueries="<<pendingQueries
        <<" sourceRequests="<<sourceRequests<<" prewarmPixels="<<warmPixels<<" coldPixels="<<coldPixels
        <<" backgroundPixels="<<backgroundPixels<<" omittedColdControlPixels="<<omissionPixels
        <<" compositionPixels="<<compositionPixels<<" originalMaterialBounds=.0041/.00006"
        <<" sourceSoftenBound=.002+.001abs GLAtlasUploadsToNative=0 ordinaryPlanar=1"
        <<" producerWaitsInCoordinator=0 finalSoleLeaseAfterCacheClose=1 viewerCollectorClaim=0"<<std::endl;
    return 0;
}
