// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Native main capture excludes an attachment already present in its retained
// self atlas. Every GL draw still executes; its independent reference images
// are never uploaded to native source, lighting or composition resources.
#pragma push_macro("main")
#undef main
#define main simpleMainUnusedPortableMain
#include "firedodo_impostor_simple_attachment_main_test.cpp"
#undef main
#define main simpleMainUnusedSourceMain
#define FIREDODO_MASK_ATTACHMENT_GPU_NO_MAIN 1
#include "firedodo_native_impostor_alpha_mask_attachment_test.cpp"
#undef FIREDODO_MASK_ATTACHMENT_GPU_NO_MAIN
#undef main
#pragma pop_macro("main")
#include "../firedodo_native_terrain_compose.h"
#include "../firedodo_native_targets.h"

namespace impostor_simple_attachment_main_gpu_test {
namespace source=impostor_simple_attachment_test;
namespace base=impostor_test;
namespace spatial=impostor_spatial_source_test;
namespace accepted=legacy_ssr_test;
namespace portable=impostor_simple_attachment_main_test;
using Image=base::Image;
using Pixel=base::Pixel;
using Face=source::Face;
using Scene=mesh_spatial_test::Scene;
constexpr unsigned side=base::side;
constexpr Id mainFrame=901;
static unsigned sourcePairs=0,materialPairs=0,finalPixels=0,duplicatePixels=0,missingWorldPixels=0;
static unsigned duplicateHdrPixels=0,duplicateDepthPixels=0,missingWorldHdrPixels=0;
static unsigned excluded=0,unrelated=0,unchangedGlPixels=0,held=0;
static Face worldFace() {
    Face face; face.resource=78401; face.image=frozen_pbr::texture(78402,{{.82f,.14f,.64f,1}});
    face.pose.modelView={{.4f,0,0,.8f,0,.4f,0,-.65f,0,0,.4f,-1.15f,0,0,0,1}};
    face.pose.normalTransform={{2.5f,0,0,0,0,2.5f,0,0,0,0,2.5f,0}};
    face.pose.modelViewProjection=source::multiply(source::projection(),face.pose.modelView);
    for(auto& vertex:face.vertices) vertex.color={{255,255,255,0}};
    return face;
}
static Face movedAttachment(const Face& prior) {
    auto face=prior; face.pose.modelView[3]=.48f; face.pose.modelView[7]=.05f; face.pose.modelView[11]=-.95f;
    face.pose.modelViewProjection=source::multiply(source::projection(),face.pose.modelView); return face;
}
struct Produced {
    TerrainOutputSnapshot snapshot;
    Image pixels;
};
template<class Owner> static void observe(ID3D12Device* device,Owner& owner,
    std::array<CloudReadback,4>& colors,CloudReadback& depth) {
    for(unsigned plane=0;plane<4;++plane)
        require(SUCCEEDED(colors[plane].create(device,owner.output(plane),side,side))&&
            SUCCEEDED(colors[plane].record(owner.readbackCommands(),owner.output(plane))),"main exclusion observes actual native material resources");
    require(SUCCEEDED(depth.create(device,owner.depthOutput(),side,side))&&SUCCEEDED(depth.record(owner.readbackCommands(),owner.depthOutput())),
        "main exclusion observes actual native main D32");
}
static Image read(const std::array<CloudReadback,4>& colors,const CloudReadback& depth) {
    Image result; for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const auto at=y*side+x; for(unsigned plane=0;plane<4;++plane)
            require(SUCCEEDED(colors[plane].copyRgbaPixel(x,y,result.planes[plane][at])),"retired native main material pixel");
        require(SUCCEEDED(depth.copyR32fPixel(x,y,result.depth[at])),"retired native main D32 pixel");
    } return result;
}
static Produced billboard(ID3D12Device* device,ID3D12CommandQueue* queue,ImpostorBillboardFrame input) {
    NativeImpostorBillboardFrame renderer; TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR; config.emissive=true;
    std::string diagnostic; const auto start=base::accepted::info->GetNumStoredMessages();
    const auto hr=renderer.create(device,queue,config,input,&diagnostic); if(FAILED(hr)) std::cerr<<diagnostic<<std::endl;
    require(SUCCEEDED(hr),"retained atlas with attachment enters ordinary native depth-preserving main producer");
    base::samplerSpans.emplace_back(start,base::accepted::info->GetNumStoredMessages()); const auto clear=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(renderer.record()),"native main cached self records actual attachment-bearing D24 reconstruction");
    base::clearSpans.emplace_back(clear,base::accepted::info->GetNumStoredMessages()); Produced result;
    require(SUCCEEDED(renderer.snapshot(result.snapshot)),"cached self main produces an actual common deferred snapshot");
    std::array<CloudReadback,4> colors; CloudReadback depth; observe(device,renderer,colors,depth);
    input={}; require(SUCCEEDED(renderer.submit())&&SUCCEEDED(renderer.wait(30000)),"cached self producer retires after caller frame expires");
    result.pixels=read(colors,depth); return result;
}
static Produced ordinary(ID3D12Device* device,ID3D12CommandQueue* queue,std::vector<Face> faces) {
    std::vector<GrassDrawSource> draws; GrassFrameView view; view.width=view.height=side;
    for(const auto& face:faces) { draws.push_back(face.draw()); view.matrices.push_back(face.pose); }
    GrassSnapshot snapshot; require(snapshot.capture({mainFrame,1,78501,1},draws.data(),draws.size())==GrassCheck::Ready,
        "only main policy Capture results become owned ordinary SIMPLE geometry");
    GrassRenderer renderer; TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR; config.emissive=true;
    const auto start=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(renderer.create(device,queue,config,snapshot,nullptr,TexturedMeshMode::OpaqueSimple)),"ordinary main SIMPLE uses its existing actual native producer");
    base::samplerSpans.emplace_back(start,base::accepted::info->GetNumStoredMessages()); const auto clear=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(renderer.record(snapshot,view)),"ordinary main preserves effective current model/normal/texture matrix");
    base::clearSpans.emplace_back(clear,base::accepted::info->GetNumStoredMessages()); Produced result;
    require(SUCCEEDED(renderer.snapshot(result.snapshot)),"ordinary SIMPLE snapshot shares common native scene boundary");
    std::array<CloudReadback,4> colors; CloudReadback depth; observe(device,renderer,colors,depth);
    faces.clear(); draws.clear(); snapshot.clear(); view={};
    require(SUCCEEDED(renderer.submit())&&SUCCEEDED(renderer.wait(30000)),"ordinary main expires CPU geometry/materials before retirement");
    result.pixels=read(colors,depth); return result;
}
static TerrainPbrLightingSnapshot pbr(const firedodo_native_test::LegacyLightingFixture& controls) {
    auto result=firedodo_native_test::legacyLightingSnapshot(mainFrame,controls); std::array<float,16> inverse{};
    require(impostorDepthInverse(source::projection(),inverse),"authored main camera is invertible for common native/GL lighting inputs");
    for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c) result.inverseProjection[r*4+c]=inverse[c*4+r];
    require(result.validFor(mainFrame),"common lighting owns exact main-frame probe assets and native row-vector inverse camera"); return result;
}
struct Layer {
    TerrainSceneFrameOwner owner;
    TerrainDeferredSceneFrame deferred;
    TerrainLightingDiagnosticFrame lighting;
    TerrainLitSceneInput input;
    TerrainPbrLightingSnapshot probes;
    CloudReadback litRead;
    Image pixels;
};
static std::unique_ptr<Layer> layer(ID3D12Device* device,ID3D12GraphicsCommandList* list,Produced sourceLayer,
    const TerrainLightingParameters& light,const firedodo_native_test::LegacyLightingFixture& controls) {
    auto result=std::make_unique<Layer>(); result->pixels=sourceLayer.pixels; result->probes=pbr(controls);
    Frame frame; frame.number=mainFrame; frame.reset=Reset::FirstFrame; frame.preExposure=1;
    TerrainSceneInput typed; require(result->owner.adopt(std::move(sourceLayer.snapshot),frame,{side,side},typed,Opaque|Alpha)&&
        SUCCEEDED(result->deferred.record(device,list,typed)),"actual cached or ordinary source snapshot enters common native deferred ownership");
    TerrainSunShadowSnapshot shadow; shadow.extent={side,side}; shadow.texels.assign(side*side,controls.shadow);
    TerrainAmbientOcclusionSnapshot ao; ao.extent={side,side}; ao.texels.assign(side*side,controls.ao);
    std::string diagnostic; const auto start=base::accepted::info->GetNumStoredMessages();
    const auto hr=result->lighting.record(device,list,result->deferred,light,&diagnostic,&shadow,&ao,nullptr,nullptr,nullptr,&result->probes,true);
    base::samplerSpans.emplace_back(start,base::accepted::info->GetNumStoredMessages()); if(FAILED(hr)) std::cerr<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&result->input.bind(result->lighting,result->deferred),"same unchanged common legacy lighting owns cached and ordinary geometry layers");
    require(SUCCEEDED(result->litRead.create(device,result->lighting.color(),side,side))&&
        SUCCEEDED(result->litRead.record(list,result->lighting.color())),"common actual HDR lighting remains independently observable"); return result;
}
static constexpr std::array<float,4> sky{{.03125f,.0625f,.125f,1}};
struct Composition {
    Targets target;
    std::array<TerrainLitSceneComposer,2> composer;
    CloudReadback color,depth;
};
static std::unique_ptr<Composition> compose(ID3D12Device* device,ID3D12GraphicsCommandList* list,const Layer* ordinaryLayer,const Layer& cacheLayer) {
    auto result=std::make_unique<Composition>(); const firedodo_native::Config config{{side,side},{side,side}};
    require(SUCCEEDED(result->target.create(device,config)),"final main exclusion owns real HDR16F+D32 scene targets");
    const Layer* layers[]={ordinaryLayer,&cacheLayer}; const unsigned first=ordinaryLayer?0:1;
    for(unsigned at=first;at<2;++at) {
        const auto start=base::accepted::info->GetNumStoredMessages(); require(SUCCEEDED(result->composer[at].create(device)),"ordinary final scene compositor");
        base::samplerSpans.emplace_back(start,base::accepted::info->GetNumStoredMessages()); const auto clear=base::accepted::info->GetNumStoredMessages();
        require(SUCCEEDED(result->composer[at].record(list,layers[at]->input,result->target.color.Get(),result->target.depth.Get(),side,side,
            at==first?sky.data():nullptr)),"common final native composition preserves actual depth order around excluded source-owned attachment");
        base::clearSpans.emplace_back(clear,base::accepted::info->GetNumStoredMessages());
    }
    base::transition(list,result->target.color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
    base::transition(list,result->target.depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(result->color.create(device,result->target.color.Get(),side,side))&&SUCCEEDED(result->color.record(list,result->target.color.Get()))&&
        SUCCEEDED(result->depth.create(device,result->target.depth.Get(),side,side))&&SUCCEEDED(result->depth.record(list,result->target.depth.Get())),
        "final composed native HDR/D32 are observed without any GL image input"); return result;
}
static Image materialWinner(const Image& world,const Image& cached) {
    Image result=world;
    for(unsigned at=0;at<side*side;++at) if(cached.depth[at]<1&&cached.depth[at]<=world.depth[at]) {
        result.depth[at]=cached.depth[at]; for(unsigned plane=0;plane<4;++plane) result.planes[plane][at]=cached.planes[plane][at];
    }
    return result;
}
static void run(base::Oracle& oracle,source::SimpleOracle& simple,impostor_post_test::PostOracle& eyes,
    ID3D12Device* device,ID3D12CommandQueue* queue) {
    source::Case authored(1); authored.faces.resize(1); base::GlTargets atlas(oracle,true); ImpostorGenerationSource packet;
    const auto glAtlas=source::stockGenerate(oracle,simple,eyes,atlas,authored,&packet);
    require(packet.valid()&&packet.census.simpleAttachmentDraws==1,"retained explicit self source owns exactly this ordinary one-face attachment");
    const auto produced=spatial::produce(device,queue,packet); base::compareAtlas(produced.pixels,glAtlas,"main exclusion source remains independently generated attachment atlas"); ++sourcePairs;
    auto draw=base::billboard(produced.image); draw.depthCamera=source::camera(mainFrame); draw.state.cullEnabled=false;
    draw.modelViewProjection=source::multiply(draw.depthCamera.projection,draw.depthCamera.view);
    const auto world=worldFace(),moved=movedAttachment(authored.faces[0]);
    auto selected=portable::ticket(1); selected.sourceFrame=produced.image.sourceFrame(); selected.identity=produced.image.identity();
    const auto rootRange=portable::range(); const auto worldRange=portable::unrelated(); portable::Capture policy;
    require(policy.arm(selected,&rootRange,1),"actual retained source identity and approved root interval arm one main frame");
    spatial::DepthOracle depthOracle(oracle); base::GlTargets reference(oracle,false),physicalGl(oracle,false);
    reference.bind(); simple.draw(world); const auto worldRoute=policy.observe(selected,worldRange,true);
    require(worldRoute==portable::Route::Capture,"actual unrelated main SIMPLE GL draw stays in native capture"); ++unrelated;
    depthOracle.draw(draw,atlas,packet.depthCamera); const auto expected=reference.read();
    // The excluded GL draw still executes. Keep it in a separate observation
    // surface so this deliberately moved stale-source negative cannot mutate
    // the independent intended cached-billboard/world material reference.
    physicalGl.bind(); simple.draw(moved); const auto physicalBefore=physicalGl.read();
    const auto rootRoute=policy.observe(selected,rootRange,true);
    require(rootRoute==portable::Route::Exclude&&policy.finish(selected)&&policy.stats().complete&&policy.stats().excluded==1&&
        policy.stats().unrelated==1&&!policy.stats().missing&&!policy.stats().unsupported,
        "actual GL root draw is preserved while complete once-only root closure excludes only its native packet"); ++excluded;
    std::vector<Face> captured; if(worldRoute==portable::Route::Capture) captured.push_back(world);
    if(rootRoute==portable::Route::Capture) captured.push_back(moved);
    require(captured.size()==1,"root-owned ordinary attachment must never be duplicated beside its retained native atlas");
    auto cached=billboard(device,queue,base::frame({draw})); auto main=ordinary(device,queue,captured);
    auto duplicate=ordinary(device,queue,{world,moved});
    source::failureTrace={}; source::compare(materialWinner(main.pixels,cached.pixels),expected,
        "native policy-routed ordinary/world plus cached source materials match untouched independent GL reference"); ++materialPairs;
    auto light=accepted::lighting(true); light.preExposure=1;
    firedodo_native_test::LegacyLightingFixture controls; controls.shadow=.7f; controls.ao=.8f; controls.radiance={{.8f,.6f,.4f}};
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"same common lighting/composition command owner");
    auto cacheLayer=layer(device,commands.list(),std::move(cached),light,controls);
    auto worldLayer=layer(device,commands.list(),std::move(main),light,controls);
    auto duplicateLayer=layer(device,commands.list(),std::move(duplicate),light,controls);
    auto correct=compose(device,commands.list(),worldLayer.get(),*cacheLayer);
    auto wrong=compose(device,commands.list(),duplicateLayer.get(),*cacheLayer);
    auto missing=compose(device,commands.list(),nullptr,*cacheLayer);
    Microsoft::WRL::ComPtr<ID3D12Fence> gate;
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1))&&
        SUCCEEDED(commands.submit())&&commands.ready()==E_PENDING,"actual common final layers remain held through authoritative composition fence");
    captured.clear(); packet={}; require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(commands.wait(30000)),"owned final native layers retire after borrowed capture data expires"); ++held;
    Scene glScene; glScene.planes=expected.planes; glScene.depth=expected.depth; glScene.pbr=pbr(controls);
    const auto historyStart=base::accepted::info->GetNumStoredMessages();
    const auto history=accepted::history(device,queue,.345f,false,1,900);
    base::samplerSpans.emplace_back(historyStart,base::accepted::info->GetNumStoredMessages());
    base::clearSpans.emplace_back(historyStart,base::accepted::info->GetNumStoredMessages());
    auto parameters=accepted::parameters(glScene.pbr); parameters.frame=mainFrame;
    parameters.poisson=oracle.poisson; oracle.spatial=nullptr;
    const auto glLighting=oracle.terminal(glScene,light,history,parameters,controls);
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const auto at=y*side+x; Pixel a{},b{},c{}; float da=0,db=0,dc=0;
        require(SUCCEEDED(correct->color.copyRgbaPixel(x,y,a))&&SUCCEEDED(correct->depth.copyR32fPixel(x,y,da))&&
            SUCCEEDED(wrong->color.copyRgbaPixel(x,y,b))&&SUCCEEDED(wrong->depth.copyR32fPixel(x,y,db))&&
            SUCCEEDED(missing->color.copyRgbaPixel(x,y,c))&&SUCCEEDED(missing->depth.copyR32fPixel(x,y,dc)),"retired final HDR and actual D32 from all policy controls");
        require(std::isfinite(da)&&std::fabs(da-expected.depth[at])<.00002f,"correct main exclusion preserves original independent GL D32 bound");
        const bool duplicateDepth=std::fabs(da-db)>=.00002f;
        bool duplicateHdr=false,omittedHdr=false;
        bool duplicated=duplicateDepth,omitted=std::fabs(da-dc)>=.00002f;
        for(unsigned channel=0;channel<3;++channel) {
            const float wanted=expected.depth[at]<1?glLighting.terminal.pixels[at][channel]:sky[channel];
            const float bound=.002f+.001f*std::fabs(wanted);
            if(!std::isfinite(a[channel])||std::fabs(a[channel]-wanted)>=bound)
                std::cerr<<"main exclusion HDR pixel="<<at<<" channel="<<channel<<" native="<<a[channel]<<" GL="<<wanted<<" bound="<<bound<<std::endl;
            require(std::isfinite(a[channel])&&std::fabs(a[channel]-wanted)<bound,
                "correct final main composition matches independent GL source/terminal/soften at original HDR bound");
            duplicateHdr|=std::fabs(a[channel]-b[channel])>=bound; omittedHdr|=std::fabs(a[channel]-c[channel])>=bound;
        }
        duplicated|=duplicateHdr; omitted|=omittedHdr;
        require(a[3]==1&&b[3]==1&&c[3]==1,"actual common final native scene preserves exact opaque/sky alpha");
        duplicatePixels+=duplicated; missingWorldPixels+=omitted; duplicateHdrPixels+=duplicateHdr;
        duplicateDepthPixels+=duplicateDepth; missingWorldHdrPixels+=omittedHdr; ++finalPixels;
    }
    require(duplicateHdrPixels>0&&duplicateDepthPixels>0&&missingWorldHdrPixels>0,
        "duplicate moved attachment changes actual final native RGB and D32; blanket unrelated-world omission also changes final RGB");
    physicalGl.bind(false); const auto physicalAfter=physicalGl.read(); atlas.bind(false); const auto atlasAfter=atlas.read();
    require(physicalBefore.planes==physicalAfter.planes&&physicalBefore.depth==physicalAfter.depth&&
        glAtlas.planes==atlasAfter.planes&&glAtlas.depth==atlasAfter.depth,"native capture exclusion cannot mutate executed GL draw surface or independent GL source atlas");
    unchangedGlPixels+=2*side*side;
}
}

#include "firedodo_impostor_two_attachment_main_regression_test.h"
#include "firedodo_impostor_mixed_main_regression_test.h"

int main(int argc,char** argv) {
    namespace test=impostor_simple_attachment_main_gpu_test; impostor_simple_attachment_main_test::cpu(); impostor_two_attachment_test::cpu();
    if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
    require(argc==3&&!std::strcmp(argv[1],"--output"),"usage: --cpu-only | --output <new-directory>");
    Microsoft::WRL::ComPtr<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"main exclusion actual debug layer"); debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<IDXGIFactory6> factory; Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter; Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"main exclusion hardware factory");
    for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at) {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"main exclusion hardware adapter");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) { std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break; } adapter.Reset();
    }
    require(device!=nullptr,"main exclusion suite requires actual hardware"); Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"main exclusion retains complete bounded diagnostics");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{}; Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"actual main exclusion source/consumer queue");
    mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    spatial_alpha_test::gl_oracle::Context context; glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    impostor_test::Oracle oracle; test::source::SimpleOracle simple(oracle); impostor_post_test::PostOracle eyes;
    test::run(oracle,simple,eyes,device.Get(),queue.Get());
    impostor_two_attachment_main_test::run(oracle,simple,device.Get(),queue.Get());
    const bool mixedMainPassed=impostor_mixed_main_test::suite(std::filesystem::absolute(std::filesystem::u8path(argv[2])),oracle,eyes,device.Get(),queue.Get());
    impostor_test::validateDebug();
    std::cout<<"MEASURE mixed main graphics diagnostics=pass originalMainCasesPassed=2"<<std::endl;
    require(mixedMainPassed,"both mixed main cases preserve all source, material, final HDR/D32 and positive-control bounds");
    std::cout<<"[PASS] Native SIMPLE_ATTACHMENT_MAIN sourcePairs="<<test::sourcePairs<<" materialPairs="<<test::materialPairs<<" finalHDRPixels="<<test::finalPixels
        <<" excluded="<<test::excluded<<" unrelated="<<test::unrelated<<" movedDuplicate="<<test::duplicatePixels<<" missingWorld="<<test::missingWorldPixels
        <<" movedDuplicateHDR="<<test::duplicateHdrPixels<<" movedDuplicateD32="<<test::duplicateDepthPixels<<" missingWorldHDR="<<test::missingWorldHdrPixels
        <<" unchangedGL="<<test::unchangedGlPixels<<" held="<<test::held
        <<" originalMaterialBounds=.0041/.00006 originalD24Steps=2 originalD32Bound=.00002 originalHDRBound=.002+.001abs GLAtlasUploadsToNative=0"<<std::endl;
    return 0;
}
