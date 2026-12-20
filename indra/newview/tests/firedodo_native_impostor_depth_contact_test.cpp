// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Transitive real-GPU chain: independently tested native depth reprojection
// feeds the independently tested main contact/blur path. This is deliberately
// a native-vs-true-3D chain proof, not another claim of full GL pixel identity.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_native_directional_shadow_scene.h"
#include "../firedodo_native_directional_shadow_filter_parameters.h"
#pragma push_macro("main")
#undef main
#define main impostorDepthContactUnusedDepthMain
#include "firedodo_native_impostor_depth_test.cpp"
#undef main
#pragma pop_macro("main")

namespace impostor_depth_contact_test {
namespace depth=impostor_depth_test;
namespace base=impostor_test;
namespace accepted=legacy_ssr_test;
using Matrix=depth::Matrix;
using Pixel=depth::Pixel;
constexpr unsigned side=depth::side,pixelCount=side*side;
constexpr Id frameNumber=depth::mainFrame;
constexpr auto readState=opaque_geometry_detail::shaderRead;
static unsigned cpuChecks=0,banks=0,chains=0,rawComparisons=0,filteredComparisons=0;
static unsigned rawContactPixels=0,filteredContactPixels=0,rawPlanarPixels=0,filteredPlanarPixels=0;
static unsigned rawHeadPixels=0,filteredHeadPixels=0,torsoRawPixels=0,torsoFilteredPixels=0,heldPairs=0;
static float maxRawDifference=0,maxFilteredDifference=0;
static Matrix transpose(const Matrix& input) {
    Matrix result{}; for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c) result[r*4+c]=input[c*4+r]; return result;
}
static Matrix inverseNative(const ImpostorDepthCamera& camera) {
    Matrix result{}; require(impostorDepthInverse(camera.projection,result),"chain native perspective inverse exists"); return transpose(result);
}
static DirectionalContactShadowParameters contactParameters(const ImpostorDepthCamera& camera,bool enabled=true) {
    DirectionalContactShadowParameters result; result.frame=frameNumber; result.extent={side,side}; result.enabled=enabled;
    result.projection=camera.projection;
    for(unsigned c=0;c<4;++c) result.projection[8+c]=2*camera.projection[8+c]-camera.projection[12+c];
    require(impostorDepthInverse(result.projection,result.inverseProjection),"chain derives raw GL clip camera from actual native main camera without image inputs");
    result.screenResolution={{float(side),float(side)}}; result.depthWrapU=result.depthWrapV=SkyTextureWrap::Clamp;
    return result;
}
static DirectionalShadowParameters shadowParameters(const ImpostorDepthCamera& camera) {
    DirectionalShadowParameters result; result.identity={frameNumber,1,189101,1}; result.inverseProjection=inverseNative(camera);
    result.clip={{16,32,64,128}};
    const float length=std::sqrt(.15f*.15f+.7f*.7f+.7f*.7f);
    result.sunDirection=result.moonDirection={{.15f/length,.7f/length,.7f/length}};
    for(unsigned c=0;c<4;++c) { result.cascadeExtent[c]={side,side}; result.eyeToShadow[c]={{.01f,0,0,.5f,0,.01f,0,.5f,0,0,.0001f,.05f,0,0,0,1}}; }
    return result;
}
static DirectionalShadowFilterParameters filterParameters(const ImpostorDepthCamera& camera) {
    DirectionalShadowFilterParameters result; result.frame=frameNumber; result.extent={side,side}; result.blurEnabled=true; result.lightMapHdr=true;
    for(unsigned phase=0;phase<2;++phase) {
        auto& blur=result.blur[phase]; blur.frame=frameNumber; blur.extent={side,side}; blur.inverseProjection=inverseNative(camera);
        blur.delta={{phase?0.f:1.f,phase?1.f:0.f}}; blur.distFactor=phase?2.7f:2.1f; blur.kernScale=phase?.91f:.81f;
        blur.kernel={{{{.43f,0,0}},{{.24f,0,.71f}},{{.11f,0,1.83f}},{{.037f,0,3.27f}}}};
        if(phase) { blur.kernel[0][0]=.61f; blur.kernel[1][0]=.19f; blur.kernel[2][0]=.083f; blur.kernel[3][0]=.021f; }
        blur.depthLinear=false; blur.depthWrapU=blur.depthWrapV=blur.lightWrapU=blur.lightWrapV=SkyTextureWrap::Clamp;
    }
    return result;
}
static std::vector<avatar_test::Fixture> authored() {
    // A full-screen torso gives the main filter a defined +Z normal at every
    // pixel; the independent primary depth suite already covers sparse masks.
    // The real head/torso separation is .25m, inside the unchanged .4m SSCS ray.
    auto result=std::vector<avatar_test::Fixture>{
        depth::rectangle(-1.25f,1.25f,-1.25f,1.25f,1,{{.19f,.43f,.71f,1}}),
        depth::rectangle(-.375f,.375f,.125f,.875f,.75f,{{.83f,.27f,.11f,1}})};
    for(auto& draw:result) for(auto& vertex:draw.vertices) vertex.normal={{0,0,1}};
    return result;
}
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
static void cpu() {
    const auto camera=depth::camera(frameNumber); const auto contact=contactParameters(camera); const auto shadow=shadowParameters(camera); const auto filter=filterParameters(camera);
    check(contact.validFor(frameNumber,{side,side})&&shadow.valid()&&filter.validFor(frameNumber,{side,side}),"depth, main raw-GL contact, native PCF inverse and both red filter phases agree on one actual camera/frame");
    auto off=contact; off.enabled=false; check(off.valid(),"contact-off keeps the same real camera metadata for a meaningful control");
    check(filter.blur[0].inverseProjection==shadow.inverseProjection&&filter.blur[1].inverseProjection==shadow.inverseProjection,
        "both independent red phases use actual parent receiver camera rather than a fabricated blur inverse");
    check(filter.blur[0].kernel[0][0]!=filter.blur[1].kernel[0][0]&&filter.blur[0].delta!=filter.blur[1].delta,
        "horizontal and vertical red phases carry distinct owned kernels and actual axes");
    const auto draws=authored(); check(draws.size()==2&&draws[0].vertices[0].position[2]==-1&&draws[1].vertices[0].position[2]==-.75f,
        "authored true head and torso retain .25m source-space depth separation without a screen-space shadow image");
    auto source=depth::source(draws,11); check(source.valid()&&source.depthCamera.enabled,"complete depth-enabled native source owns both real body geometry surfaces");
    for(unsigned mode=0;mode<3;++mode) {
        auto bad=filter; if(mode==0) ++bad.frame; else if(mode==1) ++bad.blur[1].extent.height; else bad.blur[0].kernel[0][0]=0;
        check(!bad.validFor(frameNumber,{side,side})&&filter.valid(),"chain metadata guards retain unchanged valid filter packet after rejected frame/extent/red-weight control");
    }
    std::cout<<"[PASS] Native impostor depth-contact chain CPU="<<cpuChecks<<" devices=0 GLContexts=0"<<std::endl;
}
struct Bank {
    std::unique_ptr<TerrainDeferredSceneFrame> layer;
    std::unique_ptr<OpaqueGeometryFrame> merged;
    std::array<float,pixelCount> actualDepth{};
    std::array<Pixel,pixelCount> actualNormal{};
};
static void observeBank(ID3D12Device* device,ID3D12CommandQueue* queue,Bank& bank,bool unchanged=false) {
    CloudCommandContext commands; CloudReadback depthRead,normalRead;
    require(bank.merged&&SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"chain owns actual native whole-opaque depth/normal generation");
    for(auto* resource:{bank.merged->depth(),bank.merged->normal()}) base::transition(commands.list(),resource,readState,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(depthRead.create(device,bank.merged->depth(),side,side))&&SUCCEEDED(depthRead.record(commands.list(),bank.merged->depth()))&&
        SUCCEEDED(normalRead.create(device,bank.merged->normal(),side,side))&&SUCCEEDED(normalRead.record(commands.list(),bank.merged->normal())),"chain observes actual merged native depth and matching normal without GL image imports");
    for(auto* resource:{bank.merged->depth(),bank.merged->normal()}) base::transition(commands.list(),resource,D3D12_RESOURCE_STATE_COPY_SOURCE,readState);
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"chain geometry observer retires");
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        float d=0; Pixel n{}; require(SUCCEEDED(depthRead.copyR32fPixel(x,y,d))&&SUCCEEDED(normalRead.copyRgbaPixel(x,y,n)),"retired actual chain geometry pixel observation");
        const auto at=y*side+x;
        if(unchanged) require(d==bank.actualDepth[at]&&n==bank.actualNormal[at],"main contact and both red blur phases never mutate source opaque depth or normal");
        else { bank.actualDepth[at]=d; bank.actualNormal[at]=n; }
    }
}
static Bank bank(ID3D12Device* device,ID3D12CommandQueue* queue,TerrainOutputSnapshot snapshot) {
    Bank result; result.layer=depth::adopt(device,queue,std::move(snapshot)); result.merged=std::make_unique<OpaqueGeometryFrame>();
    const TerrainDeferredSceneFrame* layers[]={result.layer.get()}; CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&SUCCEEDED(result.merged->record(device,commands.list(),layers,1))&&SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),
        "actual cached or true-3D geometry enters the same ordinary whole-opaque depth/normal bank before main sun visibility");
    observeBank(device,queue,result); ++banks; return result;
}
struct Result { std::vector<float> raw,filtered; };
static bool halfMember(float value) {
    if(!std::isfinite(value)||std::fabs(value)>65504) return false;
    int power=0; std::frexp(std::fabs(value),&power); const double step=std::fabs(value)<std::ldexp(1.f,-14)?std::ldexp(1.,-24):std::ldexp(1.,power-11);
    return double(value)/step==std::round(double(value)/step);
}
static Result run(ID3D12Device* device,ID3D12CommandQueue* queue,Bank& input,const ImpostorDepthCamera& camera,bool contacts=true,bool held=false) {
    auto parameters=shadowParameters(camera); std::array<DirectionalShadowCascadeSource,4> sources{}; for(auto& cascade:sources) cascade.complete=true;
    DirectionalShadowSnapshot snapshot; require(snapshot.capture(parameters,sources)==GrassCheck::Ready,"native four-cascade PCF bank is independently complete and clear-lit to isolate actual head contact");
    auto renderer=std::make_unique<DirectionalShadowRenderer>(); require(SUCCEEDED(renderer->create(device,snapshot)),"chain creates real native directional map producer rather than an injected visibility image"); snapshot.clear();
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&SUCCEEDED(renderer->record(commands.list())),"actual native clear maps record on the same command list before main raw visibility");
    auto contact=contactParameters(camera,contacts); auto filter=filterParameters(camera); DirectionalShadowVisibilityFrame owner; std::string diagnostic;
    const auto start=accepted::info->GetNumStoredMessages(); const auto hr=owner.record(device,commands.list(),*renderer,*input.merged,&contact,&diagnostic);
    if(FAILED(hr)) std::cerr<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&owner.validFor(frameNumber,{side,side}),"actual main whole-opaque contact pass receives retained native impostor depth and actual raw-GL camera");
    base::samplerSpans.emplace_back(start,accepted::info->GetNumStoredMessages());
    require(SUCCEEDED(owner.recordFilter(device,commands.list(),*input.merged,filter,&diagnostic))&&owner.filtered(),"same actual list records both native red blur phases after actual raw contact visibility");
    require(owner.rawResource()!=owner.resource()&&owner.rawResource()->GetDesc().Format==DXGI_FORMAT_R32_FLOAT&&
        owner.filterRawResource()->GetDesc().Format==DXGI_FORMAT_R16_FLOAT&&owner.firstBlurResource()->GetDesc().Format==DXGI_FORMAT_R16_FLOAT&&owner.resource()->GetDesc().Format==DXGI_FORMAT_R32_FLOAT,
        "chain preserves original R32 raw visibility and actual R16 raw/horizontal stores before final half-valued R32 output");
    CloudReadback raw,filtered;
    for(auto* resource:{owner.rawResource(),owner.resource()}) base::transition(commands.list(),resource,readState,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(raw.create(device,owner.rawResource(),side,side))&&SUCCEEDED(raw.record(commands.list(),owner.rawResource()))&&
        SUCCEEDED(filtered.create(device,owner.resource(),side,side))&&SUCCEEDED(filtered.record(commands.list(),owner.resource())),"actual raw and final filtered visibility are independently observed on GPU");
    for(auto* resource:{owner.rawResource(),owner.resource()}) base::transition(commands.list(),resource,D3D12_RESOURCE_STATE_COPY_SOURCE,readState);
    Microsoft::WRL::ComPtr<ID3D12Fence> gate;
    if(held) {
        require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1)),"authoritative queue gate holds the whole native depth-contact-filter consumer generation");
        input.merged.reset(); input.layer.reset(); renderer.reset();
    }
    contact={}; filter={}; parameters={}; require(SUCCEEDED(commands.submit()),"main raw and two-phase filtered visibility submit after caller packets expire");
    if(held) { require(commands.ready()==E_PENDING,"actual raw/filter consumers retain geometry and native PCF dependencies after producer wrappers expire"); require(SUCCEEDED(gate->Signal(1)),"release actual chain queue gate"); ++heldPairs; }
    Result result; require(SUCCEEDED(commands.wait(30000))&&SUCCEEDED(raw.copyR32f(result.raw))&&SUCCEEDED(filtered.copyR32f(result.filtered))&&result.raw.size()==pixelCount&&result.filtered.size()==pixelCount,
        "actual native chain output retires with complete raw and filtered R32 images");
    for(unsigned at=0;at<pixelCount;++at) require(std::isfinite(result.raw[at])&&result.raw[at]>=0&&result.raw[at]<=1&&halfMember(result.filtered[at]),"raw visibility is finite and final output belongs to actual half grid, not unconstrained unquantized float");
    ++chains; return result;
}
static void compare(const Result& actual,const Result& direct,const char* label) {
    for(unsigned at=0;at<pixelCount;++at) {
        const float rawError=std::fabs(actual.raw[at]-direct.raw[at]),filteredError=std::fabs(actual.filtered[at]-direct.filtered[at]);
        maxRawDifference=(std::max)(maxRawDifference,rawError); maxFilteredDifference=(std::max)(maxFilteredDifference,filteredError);
        if(rawError>.006f||filteredError>.006f) std::cerr<<label<<" pixel="<<at<<" raw="<<actual.raw[at]<<" true3D="<<direct.raw[at]<<" filtered="<<actual.filtered[at]<<" true3Dfiltered="<<direct.filtered[at]<<std::endl;
        require(rawError<=.006f&&filteredError<=.006f,"depth-preserved native cache and independent true 3D geometry retain original general directional raw/filtered bound .006");
    }
    ++rawComparisons; ++filteredComparisons; std::cout<<"[PASS] Native depth-contact chain "<<label<<std::endl;
}
static unsigned differences(const std::vector<float>& first,const std::vector<float>& second) {
    unsigned result=0; for(unsigned at=0;at<pixelCount;++at) result+=std::fabs(first[at]-second[at])>.006f; return result;
}
static void cases(ID3D12Device* device,ID3D12CommandQueue* queue) {
    const auto camera=depth::camera(frameNumber); const auto geometry=authored();
    auto generated=depth::produce(device,queue,depth::source(geometry,11));
    auto sourceDraw=depth::draw(generated.image,camera); auto depthOutput=depth::consume(device,queue,base::frame({sourceDraw}));
    auto directOutput=depth::direct(device,queue,geometry,camera); auto cacheBank=bank(device,queue,std::move(depthOutput.snapshot)); auto directBank=bank(device,queue,std::move(directOutput.snapshot));
    for(unsigned at=0;at<pixelCount;++at) {
        require(std::fabs(cacheBank.actualDepth[at]-directBank.actualDepth[at])<.00002f,"cached source D24 preserves true 3D merged head/torso D32 at original terminal bound before contact");
        for(unsigned c=0;c<4;++c) require(std::fabs(cacheBank.actualNormal[at][c]-directBank.actualNormal[at][c])<.00006f,"cached and independently rasterized true 3D bank retain matching eye normals at original format bound");
    }
    const auto cached=run(device,queue,cacheBank,camera),direct=run(device,queue,directBank,camera); compare(cached,direct,"actual native cache depth reproduces true 3D head-to-torso raw contact and both red blur phases");
    observeBank(device,queue,cacheBank,true); observeBank(device,queue,directBank,true);
    const auto off=run(device,queue,cacheBank,camera,false); rawContactPixels=differences(cached.raw,off.raw); filteredContactPixels=differences(cached.filtered,off.filtered);
    auto planarDraw=sourceDraw; planarDraw.depthCamera.enabled=false; auto planarOutput=depth::consume(device,queue,base::frame({planarDraw})); auto planarBank=bank(device,queue,std::move(planarOutput.snapshot));
    const auto planar=run(device,queue,planarBank,camera); rawPlanarPixels=differences(cached.raw,planar.raw); filteredPlanarPixels=differences(cached.filtered,planar.filtered);
    const auto torsoOnly=std::vector<avatar_test::Fixture>{geometry[0]}; auto removedOutput=depth::direct(device,queue,torsoOnly,camera); auto removedBank=bank(device,queue,std::move(removedOutput.snapshot));
    const auto headRemoved=run(device,queue,removedBank,camera); rawHeadPixels=differences(cached.raw,headRemoved.raw); filteredHeadPixels=differences(cached.filtered,headRemoved.filtered);
    const auto torsoClip=depth::transform(camera.projection,{{0,0,-1,1}}); const float torsoDepth=static_cast<float>(torsoClip[2]/torsoClip[3]);
    for(unsigned at=0;at<pixelCount;++at) if(std::fabs(cacheBank.actualDepth[at]-torsoDepth)<.00002f) {
        torsoRawPixels+=off.raw[at]-cached.raw[at]>.006f&&headRemoved.raw[at]-cached.raw[at]>.006f;
        torsoFilteredPixels+=off.filtered[at]-cached.filtered[at]>.006f&&headRemoved.filtered[at]-cached.filtered[at]>.006f;
    }
    require(rawContactPixels>0&&filteredContactPixels>0&&rawPlanarPixels>0&&filteredPlanarPixels>0&&rawHeadPixels>0&&filteredHeadPixels>0&&torsoRawPixels>0&&torsoFilteredPixels>0,
        "actual torso receives nonzero head contact in raw and filtered outputs; contact-off, planar consumer and removed-head controls are decisive beyond unchanged .006");
    generated.image={}; sourceDraw={}; planarDraw={}; const auto held=run(device,queue,cacheBank,camera,true,true); compare(held,cached,"sole retained native depth/map/filter dependency graph survives caller and geometry-wrapper destruction");
}
} // namespace impostor_depth_contact_test

int main(int argc,char** argv) {
    namespace test=impostor_depth_contact_test;
    test::cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0; require(argc==1,"depth-contact chain accepts only --cpu-only");
    Microsoft::WRL::ComPtr<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"native depth-contact chain actual debug layer"); debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<IDXGIFactory6> factory; Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter; Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"native depth-contact chain factory");
    for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at) {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"native depth-contact chain hardware description");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) { std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break; } adapter.Reset();
    }
    require(device!=nullptr,"native depth-contact chain requires actual hardware"); Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"native depth-contact chain keeps all bounded debug messages");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{}; Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"native depth-contact chain actual direct queue"); mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    test::cases(device.Get(),queue.Get()); impostor_test::validateDebug();
    std::cout<<"[PASS] Native impostor DEPTH_CONTACT CPU="<<test::cpuChecks<<" banks="<<test::banks<<" chains="<<test::chains<<" rawComparisons="<<test::rawComparisons<<" filteredComparisons="<<test::filteredComparisons
        <<" rawContact="<<test::rawContactPixels<<" filteredContact="<<test::filteredContactPixels<<" rawPlanar="<<test::rawPlanarPixels<<" filteredPlanar="<<test::filteredPlanarPixels
        <<" rawHeadRemoved="<<test::rawHeadPixels<<" filteredHeadRemoved="<<test::filteredHeadPixels<<" torsoRaw="<<test::torsoRawPixels<<" torsoFiltered="<<test::torsoFilteredPixels
        <<" maxRawDifference="<<test::maxRawDifference<<" maxFilteredDifference="<<test::maxFilteredDifference<<" held="<<test::heldPairs
        <<" rawBound=.006 filteredBound=.006 GLContexts=0 GLAtlasUploadsToNative=0 fullNewGLOracleClaim=0 transitiveNativeChainProof=1"<<std::endl;
    return 0;
}
