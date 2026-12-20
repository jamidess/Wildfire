// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Main-view integration of a retired native cache image through the same
// deferred lighting and depth composition used by native opaque geometry.
#pragma push_macro("main")
#undef main
#define main impostorSceneUnusedCacheMain
#include "firedodo_native_impostor_cache_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_native_terrain_compose.h"
#include "../firedodo_native_targets.h"

namespace impostor_scene_test
{
namespace base=impostor_test;
namespace cached=impostor_cache_test;
namespace inherited=avatar_test;
namespace accepted=legacy_ssr_test;
namespace common=mesh_spatial_test;
using Pixel=base::Pixel;
using Image=base::Image;
using Scene=common::Scene;
constexpr unsigned side=base::side;
static unsigned cpuChecks=0,scenePairs=0,lightingPairs=0,compositionPairs=0;
static unsigned nearPixels=0,billboardPixels=0,backgroundPixels=0,heldConsumerPairs=0;

static void check(bool condition,const char* label)
{ ++cpuChecks; require(condition,label); }

static void cpu()
{
    NativeImpostorBillboardFrame empty;
    check(!empty.output(0)&&!empty.depthOutput()&&!empty.completionFence()&&empty.frame()==0,
        "uncreated scene billboard publishes no speculative native producer or image");
    ImpostorBillboardFrame missing;
    missing.frame=801; missing.backend=1703; missing.width=missing.height=side;
    missing.draws.emplace_back();
    check(!missing.valid(),"absent retired native lease cannot describe a main deferred geometry layer");
    TerrainSceneFrameOwner owner; TerrainOutputSnapshot snapshot; TerrainSceneInput input;
    Frame frame; frame.number=801; frame.reset=Reset::FirstFrame;
    check(!owner.adopt(std::move(snapshot),frame,{side,side},input,Opaque|Alpha)&&!input.valid(),
        "an empty native billboard generation never becomes a typed main-scene input");
    TerrainDeferredSceneFrame deferred; TerrainLightingDiagnosticFrame lit;
    TerrainLitSceneInput layer; LitSceneLayerSet layers;
    check(!layer.bind(lit,deferred)&&!layers.add(layer)&&!layers.valid(),
        "common composition refuses a missing deferred lighting or depth generation");
    std::array<ImpostorBillboardVertex,6> vertices{};
    check(captureImpostorBillboardVertices({{0,0,2}},{{0,0,0}},{{0,1,0}},{{.4f,.8f}},vertices),
        "main camera supplies the actual six source vertices without any GL atlas pixel input");
    check(vertices[0].position==std::array<float,3>{{.4f,-.8f,2}}&&
        vertices[5].uv==std::array<float,2>{{0,1}},
        "exact authored camera-facing quad order and dimensions survive the scene boundary");
    std::cout<<"[PASS] Native impostor scene CPU="<<cpuChecks
        <<" devices=0 GLContexts=0 viewerHookClaim=0"<<std::endl;
}

static void readPlanes(const std::array<CloudReadback,4>& colors,const CloudReadback& depth,Image& result)
{
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x)
    {
        const auto at=y*side+x;
        for(unsigned plane=0;plane<4;++plane)
            require(SUCCEEDED(colors[plane].copyRgbaPixel(x,y,result.planes[plane][at])),
                "retired main billboard source plane remains independently observable");
        require(SUCCEEDED(depth.copyR32fPixel(x,y,result.depth[at])),
            "retired main billboard depth is read as D32 instead of source-cache D24");
    }
}

static void compareLighting(const CloudReadback& pixels,const Scene& scene,
    const inherited::Stock::Result& stock,const TerrainLightingParameters& light)
{
    unsigned covered=0;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x)
    {
        const auto at=y*side+x; Pixel observed{};
        require(SUCCEEDED(pixels.copyRgbaPixel(x,y,observed)),"retired common lighting pixel copy");
        if(scene.depth[at]>=1) { require(observed==Pixel{},"sparse scene lighting leaves uncovered geometry empty"); continue; }
        ++covered;
        for(unsigned channel=0;channel<3;++channel)
        {
            const float expected=stock.terminal.pixels[at][channel]*light.preExposure;
            const float bound=.002f+.001f*std::fabs(expected);
            if(!std::isfinite(observed[channel])||std::fabs(observed[channel]-expected)>=bound)
                std::cerr<<"impostor common soften pixel="<<at<<" channel="<<channel
                    <<" native="<<observed[channel]<<" stock="<<expected<<" bound="<<bound<<std::endl;
            require(std::isfinite(observed[channel])&&std::fabs(observed[channel]-expected)<bound,
                "cached billboard consumes unchanged source-extracted soften terminal at original .002+.001abs bound");
        }
        require(observed[3]==1,"common lit billboard preserves exact opaque coverage alpha");
    }
    require(covered>0,"common lighting checks actual cached billboard pixels"); ++lightingPairs;
}

static void recordLighting(ID3D12Device* device,ID3D12GraphicsCommandList* list,
    const Scene& scene,const TerrainLightingParameters& light,
    const firedodo_native_test::LegacyLightingFixture& controls,TerrainLightingDiagnosticFrame& output)
{
    TerrainSunShadowSnapshot shadow; shadow.extent={side,side}; shadow.texels.assign(side*side,controls.shadow);
    TerrainAmbientOcclusionSnapshot ao; ao.extent={side,side}; ao.texels.assign(side*side,controls.ao);
    std::string diagnostic; const auto before=accepted::info->GetNumStoredMessages();
    const auto hr=output.record(device,list,scene.native,light,&diagnostic,&shadow,&ao,
        nullptr,nullptr,nullptr,&scene.pbr,true);
    base::samplerSpans.emplace_back(before,accepted::info->GetNumStoredMessages());
    if(FAILED(hr)) std::cerr<<"impostor common lighting "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&output.valid(),
        "retired native impostor G-buffer enters common legacy lighting with shared shadow/AO/exposure inputs");
}

static void integration(base::Oracle& oracle,ID3D12Device* device,
    ID3D12CommandQueue* producerQueue,ID3D12CommandQueue* consumerQueue,bool classic,float exposure)
{
    // Authored materials remain source inputs. GL independently executes the
    // original whole generation and main billboard shaders for observation.
    auto sourceFixture=cached::material({{.19f,.43f,.71f,1}});
    sourceFixture.pose.modelViewProjection[0]=.78f;
    sourceFixture.pose.modelViewProjection[5]=.71f;
    for(unsigned at=0;at<sourceFixture.vertices.size();++at)
        sourceFixture.vertices[at].normal={{.15f+.08f*static_cast<float>(at),-.07f*static_cast<float>(at),1}};
    const std::vector<base::Fixture> fixtures{sourceFixture};
    base::GlTargets stockAtlas(oracle,true); (void)oracle.generate(stockAtlas,fixtures);
    auto cache=std::make_unique<NativeImpostorCache>(); const ImpostorCacheStamp stamp{1,1,1};
    require(cache->create(device,producerQueue,1703,cached::budget())==S_OK&&
        cache->invalidate(1701,1702,stamp)==S_OK,"bounded native cache and exact source stamp initialize");
    NativeImpostorAtlasImage missing;
    require(cache->acquire(1701,1702,stamp,missing)==S_FALSE&&!missing.valid(),
        "missing native atlas is unavailable promptly instead of invoking a GL rendered image fallback");
    auto source=base::source(fixtures); require(cached::request(*cache,source,stamp)==S_OK,
        "complete authored native source submits the real cache producer"); source={};
    cached::complete(device,producerQueue,*cache,1);
    auto image=cached::acquire(*cache,1701,1702,stamp);
    auto stale=stamp; ++stale.view;
    require(cache->acquire(1701,1702,stale,missing)==S_FALSE&&!missing.valid(),
        "wrong exact desired stamp cannot manufacture a cached main-view image");
    auto draw=base::billboard(image,.61f); draw.textureMatrix[3]=.1731f; draw.textureMatrix[7]=.2137f;
    base::GlTargets stockTarget(oracle,false); stockTarget.bind(); oracle.terminalDraw(draw,stockAtlas);
    const auto stockBillboard=stockTarget.read();
    auto frameInput=base::frame({draw}); frameInput.frame=801;
    // Common scene adoption consumes the actual Viewer RGBA8 diffuse plane;
    // the standalone foundation's R16F override is only a terminal observer.
    TerrainPipelineConfig sceneConfig;
    sceneConfig.layout=CloudTargetLayout::ViewerHDR; sceneConfig.emissive=true;
    NativeImpostorBillboardFrame billboard; const auto createBefore=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(billboard.create(device,consumerQueue,sceneConfig,frameInput)),
        "scene billboard admits only a retired native generated atlas on its canonical device");
    base::samplerSpans.emplace_back(createBefore,accepted::info->GetNumStoredMessages());
    const auto recordBefore=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(billboard.record()),"main-view native billboard records its own HDR/spec/normal/emissive/D32 generation");
    base::clearSpans.emplace_back(recordBefore,accepted::info->GetNumStoredMessages());
    TerrainOutputSnapshot snapshot; require(SUCCEEDED(billboard.snapshot(snapshot)),
        "main-view billboard exposes ordinary immutable typed geometry snapshot");
    std::array<CloudReadback,4> raw; CloudReadback rawDepth;
    for(unsigned plane=0;plane<4;++plane)
        require(SUCCEEDED(raw[plane].create(device,billboard.output(plane),side,side))&&
            SUCCEEDED(raw[plane].record(billboard.readbackCommands(),billboard.output(plane))),
            "independent billboard main MRT readback is appended before native consumer submission");
    require(billboard.depthOutput()->GetDesc().Format==DXGI_FORMAT_R32_TYPELESS&&
        SUCCEEDED(rawDepth.create(device,billboard.depthOutput(),side,side))&&
        SUCCEEDED(rawDepth.record(billboard.readbackCommands(),billboard.depthOutput())),
        "main cached billboard retains native D32 plane depth");

    firedodo_native_test::LegacyLightingFixture controls; controls.shadow=.47f; controls.ao=.61f;
    controls.radiance={{.8f,.6f,.4f}}; const auto pbr=accepted::probe(controls,false);
    auto foreground=cached::material({{.83f,.27f,.11f,1}});
    foreground.state.scope=AvatarDrawScope::MainOpaque;
    foreground.pose.modelViewProjection[0]=.38f; foreground.pose.modelViewProjection[3]=-.42f;
    foreground.pose.modelViewProjection[5]=.76f; foreground.pose.modelViewProjection[11]=.23f;
    const auto foregroundBefore=accepted::info->GetNumStoredMessages();
    auto nearScene=inherited::produce(device,producerQueue,{foreground},pbr);
    base::samplerSpans.emplace_back(foregroundBefore,accepted::info->GetNumStoredMessages());
    base::clearSpans.emplace_back(foregroundBefore,accepted::info->GetNumStoredMessages());

    // One gate covers billboard generation plus every downstream scene copy,
    // lighting and composition on the same queue. No native atlas fence wait
    // is submitted by those consumers; its cache lease was already retired.
    cached::QueueGate gate(device,consumerQueue);
    require(SUCCEEDED(billboard.submit())&&billboard.ready()==E_PENDING,
        "actual main cached billboard consumer remains held on its independent queue fence");
    frameInput={}; draw={}; image={};
    require(cache->close()==S_OK&&cache->stats().residentImages==0,
        "closing native cache revokes all resident cache images while scene consumer lease remains in flight");
    cache.reset();
    require(billboard.ready()==E_PENDING,"cache destruction cannot retire or invalidate submitted billboard work");

    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,consumerQueue))&&SUCCEEDED(commands.begin()),
        "shared main scene downstream list preserves same direct queue producer ordering");
    Frame mainFrame; mainFrame.number=801; mainFrame.reset=Reset::FirstFrame; mainFrame.preExposure=exposure;
    TerrainSceneFrameOwner snapshotOwner; TerrainSceneInput typed; Scene scene; scene.pbr=pbr;
    require(snapshotOwner.adopt(std::move(snapshot),mainFrame,{side,side},typed,Opaque|Alpha)&&
        SUCCEEDED(scene.native.record(device,commands.list(),typed)),
        "native cached geometry snapshot enters common scene-owned deferred MRT copy before lighting");
    auto light=accepted::lighting(classic); light.preExposure=exposure;
    TerrainLightingDiagnosticFrame lit,nearLit;
    recordLighting(device,commands.list(),scene,light,controls,lit);
    recordLighting(device,commands.list(),nearScene,light,controls,nearLit);
    TerrainLitSceneInput layer,nearLayer; LitSceneLayerSet ordered;
    require(layer.bind(lit,scene.native)&&nearLayer.bind(nearLit,nearScene.native)&&
        ordered.add(nearLayer)&&ordered.add(layer)&&ordered.coverage()==(Opaque|Alpha),
        "cached impostor shares exact ordinary lit geometry layer and deferred-depth admission");
    CloudReadback lightRead,nearLightRead;
    require(SUCCEEDED(lightRead.create(device,lit.color(),side,side))&&SUCCEEDED(lightRead.record(commands.list(),lit.color()))&&
        SUCCEEDED(nearLightRead.create(device,nearLit.color(),side,side))&&SUCCEEDED(nearLightRead.record(commands.list(),nearLit.color())),
        "both cached and nearer native geometry terminal colors are read independently");
    std::array<Targets,2> destinations;
    std::array<std::array<TerrainLitSceneComposer,2>,2> composers;
    std::array<CloudReadback,2> composed,composedDepth;
    const float sky[4]={.03125f,.0625f,.125f,1}; const Config config{{side,side},{side,side}};
    for(unsigned order=0;order<2;++order)
    {
        require(SUCCEEDED(destinations[order].create(device,config)),"independently owned main scene color/D32 destination");
        for(auto& composer:composers[order])
        {
            const auto samplerBefore=accepted::info->GetNumStoredMessages();
            require(SUCCEEDED(composer.create(device)),"native sparse layer compositor pipeline");
            base::samplerSpans.emplace_back(samplerBefore,accepted::info->GetNumStoredMessages());
        }
        const auto clearBefore=accepted::info->GetNumStoredMessages();
        const auto& first=order?layer:nearLayer; const auto& second=order?nearLayer:layer;
        require(SUCCEEDED(composers[order][0].record(commands.list(),first,destinations[order].color.Get(),
            destinations[order].depth.Get(),side,side,sky))&&
            SUCCEEDED(composers[order][1].record(commands.list(),second,destinations[order].color.Get(),
            destinations[order].depth.Get(),side,side)),
            "common LEQUAL color/depth composition handles cached and nearer native opaque layers in either order");
        base::clearSpans.emplace_back(clearBefore,accepted::info->GetNumStoredMessages());
        base::transition(commands.list(),destinations[order].color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        base::transition(commands.list(),destinations[order].depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(composed[order].create(device,destinations[order].color.Get(),side,side))&&
            SUCCEEDED(composed[order].record(commands.list(),destinations[order].color.Get()))&&
            SUCCEEDED(composedDepth[order].create(device,destinations[order].depth.Get(),side,side))&&
            SUCCEEDED(composedDepth[order].record(commands.list(),destinations[order].depth.Get())),
            "full native composition color and plane depth are observed after the actual scene consumer fence");
    }
    require(SUCCEEDED(commands.submit())&&commands.ready()==E_PENDING&&billboard.ready()==E_PENDING,
        "cache-source lease and downstream resources remain alive through held final scene consumer fence");
    gate.release(); require(SUCCEEDED(commands.wait(30000))&&billboard.ready()==S_OK,
        "only final same-queue scene consumer retirement releases held native source dependency work"); ++heldConsumerPairs;
    Image actual; readPlanes(raw,rawDepth,actual); base::compareTerminal(actual,stockBillboard,
        "retired native cache -> shared main deferred scene, source lease survives destroyed cache");
    scene.planes=actual.planes; scene.depth=actual.depth;
    const auto history=accepted::history(device,producerQueue,.345f);
    auto parameters=accepted::parameters(pbr); parameters.poisson=oracle.poisson;
    oracle.spatial=nullptr;
    compareLighting(lightRead,scene,oracle.terminal(scene,light,history,parameters,controls),light);
    compareLighting(nearLightRead,nearScene,oracle.terminal(nearScene,light,history,parameters,controls),light);
    unsigned nearCount=0,billboardCount=0,backgroundCount=0;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x)
    {
        const auto at=y*side+x; Pixel expected{}; float z=1;
        if(nearScene.depth[at]<1&&nearScene.depth[at]<=scene.depth[at])
        { require(SUCCEEDED(nearLightRead.copyRgbaPixel(x,y,expected)),"near winner independent terminal source"); z=nearScene.depth[at]; ++nearCount; }
        else if(scene.depth[at]<1)
        { require(SUCCEEDED(lightRead.copyRgbaPixel(x,y,expected)),"cached winner independent terminal source"); z=scene.depth[at]; ++billboardCount; }
        else { std::copy(std::begin(sky),std::end(sky),expected.begin()); ++backgroundCount; }
        for(unsigned order=0;order<2;++order)
        {
            Pixel color{}; float observedDepth=0;
            require(SUCCEEDED(composed[order].copyRgbaPixel(x,y,color))&&
                SUCCEEDED(composedDepth[order].copyR32fPixel(x,y,observedDepth)),"retired shared sparse composition output");
            require(color==expected&&observedDepth==z,
                "common native composition preserves winning lit pixel and exact D32 with nearer opaque occlusion in either order");
        }
    }
    require(nearCount>0&&billboardCount>0&&backgroundCount>0,
        "scene test covers genuinely nearer opaque, visible cached billboard and uncovered native sky pixels");
    nearPixels+=nearCount; billboardPixels+=billboardCount; backgroundPixels+=backgroundCount;
    compositionPairs+=2; ++scenePairs;
    std::cout<<"[PASS] Native impostor shared scene classic="<<classic<<" exposure="<<exposure
        <<" near="<<nearCount<<" cached="<<billboardCount<<" background="<<backgroundCount<<std::endl;
}
} // namespace impostor_scene_test

int main(int argc,char** argv)
{
    using namespace impostor_scene_test; cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
    require(argc==1,"isolated cached-impostor scene suite accepts CPU-only flag only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"native scene actual D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"cached main scene hardware DXGI factory");
    for(UINT index=0;factory->EnumAdapterByGpuPreference(index,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++index)
    {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"cached scene adapter metadata");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))))
        { std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break; }
        adapter.Reset();
    }
    require(device!=nullptr,"native cached scene uses actual hardware resources"); Com<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"native scene unfiltered bounded debug queue");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{}; Com<ID3D12CommandQueue> producerQueue,consumerQueue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&producerQueue)))&&
        SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&consumerQueue))),"independent native atlas and held scene consumer queues");
    mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=producerQueue.Get();
    spatial_alpha_test::gl_oracle::Context context; base::Oracle oracle;
    for(bool classic:{false,true}) for(float exposure:{1.f,.125f})
        integration(oracle,device.Get(),producerQueue.Get(),consumerQueue.Get(),classic,exposure);
    base::validateDebug();
    std::cout<<"[PASS] Native impostor SCENE CPU="<<cpuChecks<<" scenePairs="<<scenePairs
        <<" lightingPairs="<<lightingPairs<<" compositionPairs="<<compositionPairs
        <<" heldFinalConsumerPairs="<<heldConsumerPairs<<" nearerOpaquePixels="<<nearPixels
        <<" visibleCachedPixels="<<billboardPixels<<" backgroundPixels="<<backgroundPixels
        <<" GLAtlasUploadsToNative=0 atlasProducerWaitsInConsumer=0 preservedMainD32=1"
        <<" originalMaterialBounds=.0041/.00006 sourceSoftenBound=.002+.001abs"
        <<" viewerCollectorClaim=0 completeAvatarCoverageClaim=0"<<std::endl;
    return 0;
}
