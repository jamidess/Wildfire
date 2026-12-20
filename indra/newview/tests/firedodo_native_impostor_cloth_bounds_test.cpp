// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Evaluate actual cloth-deformed hair before fitting its source frustum. The
// independent GL shader remains the position/depth oracle, including the
// AVATAR_CLOTH-defined-zero permutation and the absence of an upper sx clamp.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#pragma push_macro("main")
#undef main
#define main clothBoundsUnusedSourceBoundsMain
#include "firedodo_native_impostor_source_bounds_test.cpp"
#undef main
#pragma pop_macro("main")

namespace impostor_cloth_bounds_test
{
namespace depth=impostor_depth_test;
namespace base=impostor_test;
namespace bounds=impostor_source_bounds_gpu_test;
namespace accepted=legacy_ssr_test;
using Matrix=depth::Matrix;
constexpr unsigned side=depth::side;
static unsigned cpuChecks=0,sourcePairs=0,imagePairs=0,repairedCrown=0,guardPixels=0,nearFrontCases=0;
static float minimumSx=std::numeric_limits<float>::infinity();
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }

static std::vector<avatar_test::Fixture> authored(const Matrix& projection,int define=0,float hairDistance=1.5f)
{
    auto result=bounds::authored(projection);
    auto& hair=result[1]; hair.pose.cloth=true; hair.clothDefine=define;
    // For +Z normals the wind offset is 3. Zero frequency and phase PI put
    // the primary minimax wave at zero. Thus sx is approximately 3, not 1.
    hair.pose.wind={{0,0,1,1}}; hair.pose.sine={{0,0,0,3.141592f}}; hair.pose.gravity={{0,0,0,0}};
    for(unsigned at=0;at<4;++at) {
        hair.vertices[at].position[1]=at&2?.55f:.1f;
        hair.vertices[at].position[2]=-hairDistance;
        hair.vertices[at].clothing={{0,at&2?.4f:.1f,0,1}};
    }
    return result;
}
struct EvaluatedBounds
{
    std::array<float,3> minimum{},maximum{};
    std::array<std::array<float,3>,8> corners{};
};
static EvaluatedBounds evaluate(const std::vector<avatar_test::Fixture>& draws,bool cloth=true)
{
    EvaluatedBounds result; bool first=true;
    for(const auto& draw:draws) for(const auto& vertex:draw.vertices) {
        auto pose=draw.pose; if(!cloth) pose.cloth=false;
        std::array<float,3> eye{};
        require(validAvatarTransformedVertex(vertex,pose,&eye),"actual finite cloth deformation is admissible and publishes source-eye position");
        if(first) { result.minimum=result.maximum=eye; first=false; }
        else for(unsigned axis=0;axis<3;++axis) {
            result.minimum[axis]=(std::min)(result.minimum[axis],eye[axis]);
            result.maximum[axis]=(std::max)(result.maximum[axis],eye[axis]);
        }
    }
    require(!first,"actual hair/body bounds contain authored referenced vertices");
    result.corners=source_bounds_test::box(result.minimum[0],result.maximum[0],result.minimum[1],result.maximum[1],-result.maximum[2],-result.minimum[2]);
    return result;
}
static ImpostorSourceFrustumFit fitted(const EvaluatedBounds& actual,float nearZ=.25f)
{
    ImpostorSourceFrustumFit result;
    require(fitImpostorSourceFrustum(actual.corners,2,{{.75f,1}},side,side,nearZ,4,result),"actual cloth output owns a valid angular source fit without rejecting nonzero clothing");
    return result;
}
static void cpu()
{
    const auto geometry=authored(depth::projection());
    for(const auto& vertex:geometry[1].vertices) {
        std::array<float,3> eye{{9,8,7}};
        check(validAvatarTransformedVertex(vertex,geometry[1].pose,&eye)&&validAvatarTransformedVertex(vertex,geometry[1].pose),
            "optional position observation preserves original valid cloth admission and default API");
        const float sx=(eye[1]-vertex.position[1])/vertex.clothing[1]; minimumSx=(std::min)(minimumSx,sx);
        check(sx>2.99f&&std::abs(sx-3)<.00003f&&eye[0]==vertex.position[0]&&eye[2]==vertex.position[2],
            "independent constant-wave analytic fixture proves sx above one and actual finite eye XYZ");
        check(std::abs(eye[1]-(vertex.position[1]+3*vertex.clothing[1]))<.00003f,
            "finite clothing displacement retains the shader lower-only clamp rather than an invented unit upper bound");
    }
    const auto actual=evaluate(geometry),undeformed=evaluate(geometry,false);
    const auto fit=fitted(actual),wrong=fitted(undeformed);
    check(actual.maximum[1]>1.74f&&undeformed.maximum[1]<.56f&&fit.halfDimensions[1]>wrong.halfDimensions[1],
        "actual cloth crown extends beyond undeformed hair and body bounds despite all inputs being finite");
    unsigned cropped=0;
    for(const auto& corner:actual.corners) {
        const double y=std::abs(double(corner[1]))*2/(-double(corner[2])*fit.halfDimensions[1]);
        check(y<=1-2.0/side,"evaluated cloth position bounds fit inside the complete one-source-pixel angular guard");
        cropped+=std::abs(double(corner[1]))*2/(-double(corner[2])*wrong.halfDimensions[1])>1;
    }
    check(cropped>0,"undeformed-bound negative provably crops actual cloth positions before any GPU work");
    const auto nearFront=evaluate(authored(depth::projection(),0,.6f));
    const float selectedNear=-nearFront.maximum[2]*.5f;
    ImpostorSourceFrustumFit nearFit{{{9,8}},{{7,6}},{{5,4}}}; const auto untouched=nearFit;
    check(!fitImpostorSourceFrustum(nearFront.corners,2,{{.75f,1}},side,side,1,4,nearFit)&&source_bounds_test::equal(nearFit,untouched),
        "fixed one-metre source near plane rejects a finite positive .6-metre volume without partial output");
    check(std::abs(selectedNear-.3f)<1e-6f&&fitImpostorSourceFrustum(nearFront.corners,2,{{.75f,1}},side,side,selectedNear,4,nearFit),
        "half the actual minimum positive corner depth admits the same near-front volume with a matched .3-metre source near plane");
    for(unsigned mode=0;mode<5;++mode) {
        auto vertex=geometry[1].vertices[3]; auto pose=geometry[1].pose;
        if(mode==0) vertex.weight=15;
        else if(mode==1) vertex.normal={{0,0,0}};
        else if(mode==2) pose.wind[3]=std::numeric_limits<float>::infinity();
        else if(mode==3) pose.palette[0][0]=std::numeric_limits<float>::quiet_NaN();
        else pose.modelViewProjection[0]=std::numeric_limits<float>::infinity();
        std::array<float,3> output{{9,8,7}};
        check(!validAvatarTransformedVertex(vertex,pose,&output)&&output==std::array<float,3>{{9,8,7}},
            "failed original transform checks never publish partial or nonfinite optional positions");
    }
    std::cout<<"[PASS] Native impostor cloth bounds CPU="<<cpuChecks<<" minimumSx="<<minimumSx<<" devices=0 GLContexts=0"<<std::endl;
}
static void cases(base::Oracle& stock,ID3D12Device* device,ID3D12CommandQueue* queue)
{
    depth::DepthOracle feature(stock);
    for(unsigned kind=0;kind<3;++kind) {
        const int define=kind==1?1:0; const float hairDistance=kind==2?.6f:1.5f;
        const auto initial=authored(depth::projection(),define,hairDistance);
        const auto actualBounds=evaluate(initial),undeformed=evaluate(initial,false);
        const float nearZ=kind==2?-actualBounds.maximum[2]*.5f:.25f;
        const auto fit=fitted(actualBounds,nearZ),oldFit=fitted(undeformed,nearZ);
        auto projection=bounds::perspective(fit.halfDimensions),oldProjection=bounds::perspective(oldFit.halfDimensions);
        for(auto* p:{&projection,&oldProjection}) { (*p)[10]=-4/(4-nearZ); (*p)[11]=-4*nearZ/(4-nearZ); }
        const auto geometry=authored(projection,define,hairDistance),wrongGeometry=authored(oldProjection,define,hairDistance);
        auto main=depth::camera(depth::mainFrame); main.projection=projection;
        auto sourceCamera=depth::camera(); sourceCamera.projection=projection;
        auto wrongCamera=depth::camera(); wrongCamera.projection=oldProjection;
        base::GlTargets fittedGL(stock,true),croppedGL(stock,true),target(stock,false);
        const auto expectedSource=stock.generate(fittedGL,geometry),expectedCrop=stock.generate(croppedGL,wrongGeometry);
        auto produced=depth::produce(device,queue,bounds::source(geometry,projection,static_cast<Id>(31+kind*2)));
        auto cropped=depth::produce(device,queue,bounds::source(wrongGeometry,oldProjection,static_cast<Id>(32+kind*2)));
        base::compareAtlas(produced.pixels,expectedSource,"actual defined cloth hair and alpha depth fit independent GL source");
        base::compareAtlas(cropped.pixels,expectedCrop,"undeformed fit independently reproduces cropped actual cloth source"); sourcePairs+=2;
        for(unsigned x=0;x<side;++x) {
            require(produced.pixels.planes[0][x][3]==0&&produced.pixels.planes[0][(side-1)*side+x][3]==0,
                "actual GL/native cloth source leaves full top/bottom guarded coverage after angular fitting"); guardPixels+=2;
        }
        const auto draw=depth::draw(produced.image,main),wrongDraw=depth::draw(cropped.image,main);
        target.bind(); feature.render(draw,fittedGL,sourceCamera); const auto expected=target.read();
        const auto output=depth::consume(device,queue,base::frame({draw}));
        depth::compare(output.pixels,expected,"actual cloth native source D24 reaches unchanged depth consumer and independent GL feature"); ++imagePairs;
        const auto directGL=bounds::directGL(stock,target,geometry);
        depth::compare(output.pixels,directGL,"evaluated cloth angular bounds cover independently rasterized full direct GL alpha crown"); ++imagePairs;
        const auto direct=depth::direct(device,queue,geometry,main);
        depth::compare(output.pixels,direct.pixels,"evaluated cloth angular bounds cover independently rasterized full direct native alpha crown"); ++imagePairs;
        target.bind(); feature.render(wrongDraw,croppedGL,wrongCamera); const auto wrongReference=target.read();
        const auto wrongOutput=depth::consume(device,queue,base::frame({wrongDraw}));
        depth::compare(wrongOutput.pixels,wrongReference,"undeformed source fit remains decisive cropped negative under actual active cloth shader"); ++imagePairs;
        unsigned repaired=0;
        for(unsigned at=0;at<side*side;++at) {
            if(output.pixels.depth[at]<1 && output.pixels.planes[0][at][0]>.7f &&
               (wrongOutput.pixels.depth[at]>=1||std::fabs(output.pixels.planes[0][at][0]-wrongOutput.pixels.planes[0][at][0])>=.0041f)) ++repaired;
        }
        require(repaired>0,"ignoring finite nonzero cloth in source bounds loses actual crown pixels beyond original bounds for each defined permutation"); repairedCrown+=repaired;
        nearFrontCases+=kind==2;
    }
}
}

int main(int argc,char** argv)
{
    namespace test=impostor_cloth_bounds_test;
    test::cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
    require(argc==1,"native cloth bounds regression accepts only --cpu-only");
    Microsoft::WRL::ComPtr<ID3D12Debug> debug;
    require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"cloth-bounds actual D3D12 debug layer"); debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<IDXGIFactory6> factory; Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter; Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"cloth-bounds hardware DXGI factory");
    for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at) {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"cloth-bounds hardware identity");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break;
        }
        adapter.Reset();
    }
    require(device!=nullptr,"cloth-bounds regression requires actual hardware"); Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"cloth-bounds unfiltered bounded debug queue");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{}; Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"cloth-bounds actual native direct queue");
    mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    spatial_alpha_test::gl_oracle::Context context; impostor_test::Oracle stock;
    test::cases(stock,device.Get(),queue.Get()); impostor_test::validateDebug();
    std::cout<<"[PASS] Native impostor CLOTH_BOUNDS CPU="<<test::cpuChecks<<" sourcePairs="<<test::sourcePairs<<" images="<<test::imagePairs
        <<" minimumSx="<<test::minimumSx<<" repairedCrown="<<test::repairedCrown<<" guardPixels="<<test::guardPixels
        <<" nearFrontCases="<<test::nearFrontCases
        <<" originalMaterialBound=.0041 originalNormalBound=.00006 originalDepthBound=.00002 defined0And1=1 GLAtlasUploadsToNative=0"<<std::endl;
    return 0;
}
