// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Real perspective source rasterization, D24 lease and depth consumer. The
// fitted native result is compared with independent GL source/feature and
// direct 3D rasterization; a legacy source must visibly crop the crown.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_impostor_source_bounds.h"
#pragma push_macro("main")
#undef main
#define main sourceBoundsUnusedDepthMain
#include "firedodo_native_impostor_depth_test.cpp"
#undef main
#define main sourceBoundsUnusedCpuMain
#include "firedodo_impostor_source_bounds_test.cpp"
#undef main
#pragma pop_macro("main")

namespace impostor_source_bounds_gpu_test
{
namespace depth=impostor_depth_test;
namespace base=impostor_test;
namespace accepted=legacy_ssr_test;
using Matrix=depth::Matrix;
using Pixel=depth::Pixel;
constexpr unsigned side=depth::side;
static unsigned repairedPixels=0,alphaPixels=0,sourceGuardPixels=0;

static Matrix perspective(const std::array<float,2>& half)
{
    auto result=depth::projection(); result[0]=2/half[0]; result[5]=2/half[1]; return result;
}
static avatar_test::Fixture rectangle(float left,float right,float bottom,float top,float distance,
    const Pixel& color,const Matrix& projection)
{
    auto result=depth::rectangle(0,1,0,1,distance,color,projection);
    for(unsigned at=0;at<4;++at) {
        result.vertices[at].position={{at&1?right:left,at&2?top:bottom,-distance}};
        result.vertices[at].normal={{0,0,1}};
    }
    result.state.minimumAlpha=.5f; return result;
}
static std::vector<avatar_test::Fixture> authored(const Matrix& projection)
{
    std::vector<avatar_test::Fixture> result{
        rectangle(-.4f,.4f,-.85f,.55f,2.25f,{{.19f,.43f,.71f,1}},projection),
        rectangle(-.45f,.45f,.3f,1.35f,1.5f,{{.83f,.27f,.11f,1}},projection)};
    std::vector<Pixel> mask;
    for(unsigned y=0;y<8;++y) for(unsigned x=0;x<8;++x) {
        const float u=(float(x)+.5f)/8-.5f,v=(float(y)+.5f)/8-.5f;
        const bool covered=u*u+v*v<.48f*.48f && !(x==3&&y==3);
        mask.push_back({{.83f,.27f,.11f,covered?1.f:0.f}});
    }
    result[1].image=avatar_test::texture(189311,mask,8,8);
    result[1].image.filter=SkyTextureFilter::Point;
    result[1].image.u=result[1].image.v=SkyTextureWrap::Clamp;
    return result;
}
static ImpostorGenerationSource source(const std::vector<avatar_test::Fixture>& draws,
    const Matrix& projection,Id generation)
{
    auto result=depth::source(draws,generation); result.depthCamera.projection=projection; return result;
}
static base::Image directGL(base::Oracle& stock,base::GlTargets& target,
    const std::vector<avatar_test::Fixture>& draws)
{
    target.bind(); for(const auto& draw:draws) stock.draw(draw); return target.read();
}
static void cases(base::Oracle& stock,ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const auto eyeCorners=source_bounds_test::box(-.45f,.45f,-.85f,1.35f,1.5f,2.25f);
    ImpostorSourceFrustumFit fit;
    require(fitImpostorSourceFrustum(eyeCorners,2,{{.75f,1}},side,side,.25f,4,fit) && fit.oldNdcMax[1]>1,
        "authored near-front alpha crown exceeds actual legacy center-plane source FOV");
    const auto fittedProjection=perspective(fit.halfDimensions),legacyProjection=perspective({{.75f,1}});
    const auto geometry=authored(fittedProjection),legacyGeometry=authored(legacyProjection);
    auto main=depth::camera(depth::mainFrame); main.projection=fittedProjection;
    auto fittedCamera=depth::camera(); fittedCamera.projection=fittedProjection;
    auto legacyCamera=depth::camera(); legacyCamera.projection=legacyProjection;

    base::GlTargets fittedGL(stock,true),legacyGL(stock,true),target(stock,false);
    const auto fittedSourceGL=stock.generate(fittedGL,geometry),legacySourceGL=stock.generate(legacyGL,legacyGeometry);
    auto fitted=depth::produce(device,queue,source(geometry,fittedProjection,21));
    auto legacy=depth::produce(device,queue,source(legacyGeometry,legacyProjection,22));
    base::compareAtlas(fitted.pixels,fittedSourceGL,"fitted angular source owns independent alpha-masked crown and D24");
    base::compareAtlas(legacy.pixels,legacySourceGL,"unchanged legacy source independently reproduces actual source-frustum crop");
    for(unsigned at=0;at<side;++at) {
        require(fitted.pixels.planes[0][at][3]==0 && fitted.pixels.planes[0][(side-1)*side+at][3]==0,
            "fitted source leaves its derived one-pixel vertical guard outside actual opaque coverage");
        sourceGuardPixels+=2;
    }
    const auto fittedDraw=depth::draw(fitted.image,main),legacyDraw=depth::draw(legacy.image,main);
    depth::DepthOracle feature(stock);
    target.bind(); feature.render(fittedDraw,fittedGL,fittedCamera); const auto featureReference=target.read();
    const auto actual=depth::consume(device,queue,base::frame({fittedDraw}));
    depth::compare(actual.pixels,featureReference,"fitted perspective source D24 reprojects through unchanged native depth consumer");
    const auto trueGL=directGL(stock,target,geometry);
    depth::compare(actual.pixels,trueGL,"fitted cached alpha crown matches independent full direct 3D GL at original terminal bounds");
    const auto trueNative=depth::direct(device,queue,geometry,main);
    depth::compare(actual.pixels,trueNative.pixels,"fitted cached alpha crown matches independent full direct native 3D at original terminal bounds");

    target.bind(); feature.render(legacyDraw,legacyGL,legacyCamera); const auto croppedGL=target.read();
    const auto cropped=depth::consume(device,queue,base::frame({legacyDraw}));
    depth::compare(cropped.pixels,croppedGL,"legacy source remains a decisive independently reproduced cropped negative");
    for(unsigned at=0;at<side*side;++at) {
        const bool crown=actual.pixels.depth[at]<1 && actual.pixels.planes[0][at][0]>.7f;
        if(crown && (cropped.pixels.depth[at]>=1 || std::fabs(actual.pixels.planes[0][at][0]-cropped.pixels.planes[0][at][0])>=.0041f)) ++repairedPixels;
    }
    require(repairedPixels>0,"actual legacy source loses crown pixels which angular fitting restores beyond unchanged original material/depth bounds");
    auto unmasked=geometry; unmasked[1].state.minimumAlpha=0;
    const auto noCutout=directGL(stock,target,unmasked);
    for(unsigned at=0;at<side*side;++at)
        alphaPixels+=std::fabs(noCutout.planes[0][at][0]-trueGL.planes[0][at][0])>=.0041f;
    require(alphaPixels>0,"independent ignored-alpha control proves crown cutout coverage is physically exercised");
}
}

int main(int argc,char** argv)
{
    namespace test=impostor_source_bounds_gpu_test;
    source_bounds_test::run();
    if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
    require(argc==1,"native impostor source bounds accepts only --cpu-only");
    Microsoft::WRL::ComPtr<ID3D12Debug> debug;
    require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"source-bounds regression actual debug layer"); debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<IDXGIFactory6> factory; Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter; Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"source-bounds regression DXGI factory");
    for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at) {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"source-bounds hardware identity");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break;
        }
        adapter.Reset();
    }
    require(device!=nullptr,"source-bounds regression requires actual hardware"); Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"source-bounds regression bounded unfiltered debug queue");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{}; Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"source-bounds actual native direct queue");
    mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    spatial_alpha_test::gl_oracle::Context context; impostor_test::Oracle stock;
    test::cases(stock,device.Get(),queue.Get()); impostor_test::validateDebug();
    std::cout<<"[PASS] Native impostor SOURCE_BOUNDS repairedCrown="<<test::repairedPixels<<" alphaControl="<<test::alphaPixels
        <<" guardPixels="<<test::sourceGuardPixels<<" originalMaterialBound=.0041 originalNormalBound=.00006 originalDepthBound=.00002 GLAtlasUploadsToNative=0"<<std::endl;
    return 0;
}
