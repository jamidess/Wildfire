// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Reproduce optical-depth coverage disagreeing with stock same-pixel raster depth.
// Keep the old optical repro, then prove native same-pixel water composition.
#define NOMINMAX
#include <windows.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <vector>
#include "../firedodo_native_water_renderer.h"
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_alpha_blend_scene.h"
#include "../firedodo_native_grass_renderer.h"
#include "../firedodo_native_resolved_scene_queue.h"

namespace coverage_fixture {
#define main coverageFixtureMain
#include "firedodo_water_resolved_coverage_test.cpp"
#undef main
}

using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
using Fixture=coverage_fixture::Fixture;
using M4=std::array<float,16>;
static constexpr unsigned side=Fixture::width;
using V4=std::array<float,4>;
static ID3D12InfoQueue* debugMessages=nullptr;
static std::vector<std::pair<UINT64,UINT64>> baselineClear,baselineSampler;
struct BaselineScope {
    std::vector<std::pair<UINT64,UINT64>>& ranges; UINT64 first;
    explicit BaselineScope(bool sampler):ranges(sampler?baselineSampler:baselineClear),first(debugMessages->GetNumStoredMessages()) {}
    ~BaselineScope() { ranges.emplace_back(first,debugMessages->GetNumStoredMessages()); }
};

static void require(bool ok,const char* text)
{
    if(!ok) { std::cerr<<"FAIL: "<<text<<std::endl; std::exit(1); }
}
static void close(float value,float expected,const char* text,float tolerance=2e-6f)
{
    if(!std::isfinite(value)||std::abs(value-expected)>tolerance) {
        std::cerr<<text<<" actual="<<value<<" expected="<<expected<<std::endl; require(false,text);
    }
}
static M4 identity() { M4 m{}; for(unsigned i=0;i<4;++i) m[i*5]=1; return m; }
static M4 multiply(const M4& a,const M4& b)
{
    M4 result{};
    for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c)
        for(unsigned k=0;k<4;++k) result[r*4+c]+=a[r*4+k]*b[k*4+c];
    return result;
}
static void configure(Fixture& f,float rasterDepth,float eyeDepth=10)
{
    // Consistent orthographic camera: water eye Z=-eyeDepth and D3D raster depth=rasterDepth.
    // GL depth is 2*rasterDepth-1; waterV's reference adds .2 BEFORE the xy/z quotient.
    const float nearPlane=1,range=(eyeDepth-nearPlane)/rasterDepth,farPlane=nearPlane+range;
    M4 projection=identity(),inverse=identity();
    projection[10]=-2/range; projection[11]=-(farPlane+nearPlane)/range;
    inverse[10]=-range/2; inverse[11]=-(farPlane+nearPlane)/2;
    auto& matrices=f.view.matrices[0];
    matrices.modelView=identity(); matrices.modelView[11]=-eyeDepth-.9f;
    matrices.glModelViewProjection=multiply(projection,matrices.modelView);
    matrices.glClipCaptured=true;
    matrices.modelViewProjection=matrices.glModelViewProjection;
    for(unsigned c=0;c<4;++c)
        matrices.modelViewProjection[8+c]=.5f*(matrices.glModelViewProjection[8+c]+matrices.glModelViewProjection[12+c]);
    std::array<WaterShadowCascade,4> cascades{}; std::array<M4,4> transforms{};
    for(unsigned c=0;c<4;++c) {
        cascades[c].width=cascades[c].height=2; cascades[c].depth.assign(4,1); transforms[c]=identity();
    }
    require(f.shadow.capture(703,1,std::move(cascades),transforms,{8,32,96,256},
        {0,0,1},{0,0,-1},{2,2},0,0,true,false,false,1,projection,inverse)==WaterShadowCheck::Ready,
        "own physically consistent optical projection/inverse without native shadow dependence");
    // Coupled camera proof independent of production conversion/helpers.
    const float sourceZ=.9f,eyeZ=sourceZ+matrices.modelView[11];
    const float glZ=projection[10]*eyeZ+projection[11];
    close(eyeZ,-eyeDepth,"actual water eye position");
    close((glZ+1)*.5f,rasterDepth,"GL and D3D raster depth share the same camera");
    close(inverse[10]*glZ+inverse[11],eyeZ,"projection inverse reconstructs the real water surface");
}
struct Scene {
    WaterSceneInputSnapshot packet;
    std::vector<float> depth; // Original GL rows: bottom-up, as captured by the viewer.
};
static Scene makeScene(unsigned shape)
{
    Scene result; result.depth.resize(side*side); std::vector<float> rgba(side*side*4),mask(side*side,1);
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const auto pixel=y*side+x;
        // Representative pre-water card depth. Every texel has an unambiguous near/far ordering.
        const bool rectangle=x>=5&&x<10&&y>=5&&y<11;
        const bool triangle=x>=4&&x<12&&y>=4&&y<12&&x+y<15;
        const bool foreground=shape==0?rectangle:(shape==1?triangle:!rectangle);
        result.depth[pixel]=foreground?.5f:.97f;
        rgba[pixel*4]=.12f+float(x)*.025f; rgba[pixel*4+1]=.08f+float(y)*.027f;
        rgba[pixel*4+2]=.52f; rgba[pixel*4+3]=1;
    }
    WaterSceneSampling sampling; for(auto& sampler:sampling.samplers) sampler.filter=WaterSceneFilter::Point;
    require(result.packet.capture(703,1,side,side,std::move(rgba),result.depth,std::move(mask),sampling)==WaterSceneCheck::Ready,
        "own pre-water card color/depth with exact point sampling");
    return result;
}
struct Output { std::array<std::vector<float>,3> color; std::array<std::vector<float>,5> terms; std::vector<float> depth; };
static Output render(const Fixture& f,const Scene& scene,ID3D12Device* device,ID3D12CommandQueue* queue,WaterColorOutput mode,bool terms=false)
{
    WaterRenderer renderer; std::string diagnostic;
    HRESULT hr;
    { BaselineScope scope(true); hr=f.create(renderer,device,queue,scene.packet,diagnostic,mode,terms); }
    if(FAILED(hr)) std::cerr<<"water create hr="<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr),"actual native water creation");
    { BaselineScope scope(false); require(SUCCEEDED(renderer.record(f.source,f.view)),"actual unchanged native water optics and raster recording"); }
    std::array<CloudReadback,3> colors; std::array<CloudReadback,5> termReads; CloudReadback depth;
    for(unsigned i=0;i<3;++i) require(SUCCEEDED(colors[i].create(device,renderer.output(i),side,side))&&
        SUCCEEDED(colors[i].record(renderer.readbackCommands(),renderer.output(i))),"water MRT readback");
    if(terms) for(unsigned i=0;i<5;++i) require(SUCCEEDED(termReads[i].create(device,renderer.termOutput(i),side,side))&&
        SUCCEEDED(termReads[i].record(renderer.readbackCommands(),renderer.termOutput(i))),"unchanged production water term readback");
    require(SUCCEEDED(depth.create(device,renderer.depthOutput(),side,side))&&
        SUCCEEDED(depth.record(renderer.readbackCommands(),renderer.depthOutput())),"actual hardware water raster depth");
    require(SUCCEEDED(renderer.submit())&&SUCCEEDED(renderer.wait(30000)),"retire actual water GPU pixels");
    Output result;
    for(unsigned i=0;i<3;++i) require(SUCCEEDED(colors[i].copyRgba32f(result.color[i])),"decode unchanged production optical MRT");
    if(terms) for(unsigned i=0;i<5;++i) require(SUCCEEDED(termReads[i].copyRgba32f(result.terms[i])),"decode unchanged production optical terms");
    require(SUCCEEDED(depth.copyR32f(result.depth)),"decode actual water D32 footprint"); return result;
}
static unsigned point(float uv) {
    return std::min(side-1,static_cast<unsigned>(std::floor(std::clamp(uv,0.f,1.f)*side)));
}
struct OpticalScene {
    Scene scene;
    std::vector<float> rgba;
    float mask=1.f/60;
};
static OpticalScene opticalScene(unsigned shape,float eyeDepth)
{
    OpticalScene result; result.scene.depth.resize(side*side); result.rgba.resize(side*side*4);
    std::vector<float> mask(side*side,result.mask);
    const float range=(eyeDepth-1)/.75f;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const auto pixel=y*side+x;
        const bool foreground=shape==0?(x>=5&&x<10&&y>=5&&y<11):
            (x>=4&&x<12&&y>=4&&y<12&&x+y<15);
        // Binary camera ranges (16,128) make these depth values reconstruct
        // exactly to eyeZ+0.25 or eyeZ-2. No tolerance decides foreground.
        result.scene.depth[pixel]=.75f+(foreground?-.25f:2.f)/range;
        result.rgba[pixel*4]=.12f+float(x)*.025f;
        result.rgba[pixel*4+1]=.08f+float(y)*.027f;
        result.rgba[pixel*4+2]=.52f; result.rgba[pixel*4+3]=1;
    }
    WaterSceneSampling sampling; for(auto& s:sampling.samplers) s.filter=WaterSceneFilter::Point;
    require(result.scene.packet.capture(703,1,side,side,result.rgba,result.scene.depth,std::move(mask),sampling)==WaterSceneCheck::Ready,
        "owned distant/near rectangular and triangular optical depth cards");
    return result;
}
static WaterSnapshot shorelineSource(const WaterSnapshot& source,bool enabled)
{
    const auto& original=source.draws()[0]; WaterDrawSource draw;
    draw.resource=original.resource; draw.revision=original.revision;
    draw.vertices=source.vertices().data(); draw.vertexCount=source.vertices().size();
    draw.indices=source.indices().data(); draw.indexCount=source.indices().size();
    auto parameters=source.parameters(); parameters.shorelineFade=enabled;
    WaterSnapshot result;
    require(result.capture(source.identity(),&draw,1,source.normalTextures().data(),source.normalTextures().size(),parameters)==WaterCheck::Ready,
        "capture actual shoreline permutation without altering optics or geometry");
    return result;
}
struct OpticalPrediction { V4 refraction{}; float fade=0,sceneZ=0; bool warpGuard=false; };
// Independent scalar transcription of waterF.glsl's reference lookup,
// SHORELINE_FADE branch, chromatic samples and original 0.05 warped-depth guard.
// It never calls the production optical helpers or reads a produced depth map.
static OpticalPrediction stockOptics(const OpticalScene& scene,unsigned x,unsigned y,float eyeDepth,
    bool shoreline,bool extraFadeZero=false)
{
    const float waterZ=-eyeDepth,range=(eyeDepth-1)/.75f;
    const float ndcX=(float(x)+.5f)*2/side-1,ndcY=1-(float(y)+.5f)*2/side;
    const std::array<float,2> reference{{.5f+.5f*ndcX/.7f,.5f+.5f*ndcY/.7f}};
    const auto sceneZ=[&](const std::array<float,2>& uv) {
        return -1-range*scene.scene.depth[point(uv[1])*side+point(uv[0])];
    };
    OpticalPrediction o; o.sceneZ=sceneZ(reference);
    o.fade=(shoreline?std::clamp((waterZ-o.sceneZ)/10,0.f,1.f):1.f)*scene.mask;
    if(extraFadeZero&&waterZ<o.sceneZ-.005f) o.fade=0;
    // All three waves sample the same captured 1x1 linear UNORM normal.
    // Weighted stock wavef=(wave1+.4*wave2+.6*wave3)*.5.
    const std::array<float,2> wave{{192.f/255*2-1,96.f/255*2-1}};
    const float distance=std::sqrt(ndcX*ndcX+ndcY*ndcY+eyeDepth*eyeDepth);
    std::array<float,2> distorted{};
    for(unsigned k=0;k<2;++k) {
        const float shifted=std::clamp(reference[k]+wave[k]*3*.3f/std::max(std::sqrt(distance),1.f)*2,0.f,.999f);
        distorted[k]=reference[k]+(shifted-reference[k])*std::min(1.f,o.fade*10);
    }
    o.warpGuard=waterZ<sceneZ(distorted)-.05f;
    if(o.warpGuard) distorted=reference;
    const std::array<float,2> dispersion{{distorted[0]-reference[0],distorted[1]-reference[1]}};
    for(unsigned k=0;k<3;++k) {
        const float chromatic=k==0?.08f:(k==2?-.08f:0);
        const unsigned sx=point(distorted[0]+dispersion[0]*chromatic),sy=point(distorted[1]+dispersion[1]*chromatic);
        o.refraction[k]=scene.rgba[(sy*side+sx)*4+k];
    }
    o.refraction[3]=std::min(1.f,o.fade*60); return o;
}
static float stockColor(const OpticalPrediction& p,const Output& terms,std::size_t at,unsigned channel)
{
    const double refracted=p.refraction[channel],fresnel=terms.terms[1][at+3];
    const double reflection=terms.terms[2][at+channel],direct=terms.terms[1][at+channel],fade=p.refraction[3];
    return static_cast<float>(std::clamp(refracted*(1-fade)+fade*(refracted*(1-fresnel)+reflection+direct),0.,1.));
}
static float arithmeticBound(float magnitude,unsigned operations)
{
    // Standard gamma(n) bound for n float arithmetic steps. Terms are actual
    // float32 values; comparisons neither waive image errors nor use a percent.
    const float nEpsilon=float(operations)*std::numeric_limits<float>::epsilon();
    return nEpsilon/(1-nEpsilon)*std::max(magnitude,std::numeric_limits<float>::min());
}
static void opticalCases(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    unsigned cases=0,oldForcedPixels=0,oldZeroPixels=0,guardedPixels=0,warpedPixels=0;
    // Six owned 16x16 cases, no viewer, imported source images or live replay.
    for(unsigned camera=0;camera<3;++camera) {
        const float eyeDepth=camera==0?13.f:97.f; const unsigned shape=camera==2?1:0;
        Fixture f; configure(f,.75f,eyeDepth); const auto scene=opticalScene(shape,eyeDepth);
        std::array<Output,2> diagnostics,rasters;
        for(unsigned permutation=0;permutation<2;++permutation) {
            const bool shoreline=permutation!=0; f.source=shorelineSource(f.source,shoreline);
            diagnostics[permutation]=render(f,scene.scene,device,queue,WaterColorOutput::DiagnosticFade,true);
            rasters[permutation]=render(f,scene.scene,device,queue,WaterColorOutput::RasterCoverage);
            const auto& diagnostic=diagnostics[permutation]; const auto& raster=rasters[permutation];
            require(diagnostic.depth==raster.depth&&diagnostic.color[1]==raster.color[1]&&diagnostic.color[2]==raster.color[2],
                "stock optical permutation leaves native coverage-mode D32 and other MRT pixels bit-identical");
            unsigned foreground=0,background=0;
            for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
                const auto pixel=y*side+x,at=pixel*4; const bool covered=x>=2&&x<14&&y>=2&&y<14;
                close(raster.depth[pixel],covered?.75f:1.f,"shoreline controls leave actual water raster depth unchanged",
                    covered?arithmeticBound(.75f,8):0);
                close(raster.color[0][at+3],covered?1.f:0.f,"RasterCoverage is independent of shoreline/refraction card edges",0);
                if(!covered) {
                    for(unsigned k=0;k<4;++k) close(diagnostic.color[0][at+k],0,"optical permutation leaves outside geometry clear",0);
                    continue;
                }
                const auto expected=stockOptics(scene,x,y,eyeDepth,shoreline);
                const auto forced=stockOptics(scene,x,y,eyeDepth,true);
                const auto zero=stockOptics(scene,x,y,eyeDepth,shoreline,true);
                const bool behind=-eyeDepth<expected.sceneZ-.005f;
                if(behind) ++foreground; else ++background;
                if(expected.warpGuard) ++guardedPixels; else ++warpedPixels;
                close(diagnostic.terms[0][at+3],expected.refraction[3],"stock optional shoreline fade contains no extra .005 RGB exclusion",
                    arithmeticBound(expected.refraction[3],6));
                close(diagnostic.color[0][at+3],behind?0.f:expected.refraction[3],"legacy diagnostic alpha exclusion remains separate from stock RGB fade",
                    arithmeticBound(expected.refraction[3],6));
                for(unsigned k=0;k<3;++k) {
                    // A point texture lookup has no floating interpolation.
                    close(diagnostic.terms[0][at+k],expected.refraction[k],"independent stock reference/warp/chromatic point sampling",0);
                    const float color=stockColor(expected,diagnostic,at,k);
                    const float magnitude=std::abs(expected.refraction[k])+std::abs(diagnostic.terms[2][at+k])+
                        std::abs(diagnostic.terms[1][at+k]);
                    const float bound=arithmeticBound(magnitude,20);
                    close(diagnostic.color[0][at+k],color,"full-image independent stock water terminal RGB mix",bound);
                    close(raster.color[0][at+k],color,"RasterCoverage preserves corrected stock optical RGB",bound);
                    if(!shoreline&&std::abs(stockColor(forced,diagnostic,at,k)-color)>bound) ++oldForcedPixels;
                    if(!shoreline&&behind&&std::abs(stockColor(zero,diagnostic,at,k)-color)>bound) ++oldZeroPixels;
                }
            }
            require(foreground>0&&background>0,"actual optical cards include both scene-in-front and scene-behind water");
            ++cases;
        }
        require(rasters[0].depth==rasters[1].depth&&rasters[0].color[2]==rasters[1].color[2]&&
            diagnostics[0].terms[1]==diagnostics[1].terms[1]&&diagnostics[0].terms[2]==diagnostics[1].terms[2],
            "shoreline changes neither geometry/depth/normal nor unshadowed direct/reflection terms");
        std::cout<<"[PASS] Stock optical card camera="<<eyeDepth<<" shape="<<shape<<" shoreline=0/1, independent full-image refraction/RGB, unchanged RasterCoverage/D32"<<std::endl;
    }
    require(cases==6&&oldForcedPixels>0&&oldZeroPixels>0&&guardedPixels>0&&warpedPixels>0,
        "optics controls decisively reject old forced-shoreline and old .005 fade-zero RGB policies while retaining original .05 guard");
    std::cout<<"[PASS] Stock water optics: cases="<<cases<<" oldForcedShorelineWrongRGB="<<oldForcedPixels
        <<" oldExtraFadeZeroWrongRGB="<<oldZeroPixels<<" stockWarpGuard="<<guardedPixels<<" stockWarpRetained="<<warpedPixels
        <<"; exact point samples, bounded float arithmetic, independent near/distant card depth, actual coverage/depth unchanged"<<std::endl;
}
static void run(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    unsigned rejectPassing=0,includeFailing=0,cases=0;
    for(float rasterDepth:{.65f,.75f,.85f}) for(unsigned shape=0;shape<3;++shape) {
        Fixture fixture; configure(fixture,rasterDepth); const auto scene=makeScene(shape);
        const auto diagnostic=render(fixture,scene,device,queue,WaterColorOutput::DiagnosticFade);
        const auto resolved=render(fixture,scene,device,queue,WaterColorOutput::ResolvedCoverage);
        const auto raster=render(fixture,scene,device,queue,WaterColorOutput::RasterCoverage);
        require(diagnostic.depth==resolved.depth&&diagnostic.color[1]==resolved.color[1]&&diagnostic.color[2]==resolved.color[2],
            "coverage mode preserves all native depth/specular/normal pixels");
        require(raster.depth==resolved.depth&&raster.color[1]==resolved.color[1]&&raster.color[2]==resolved.color[2],
            "new RasterCoverage preserves old native MRT and depth exactly");
        const float range=9/rasterDepth,denominator=2*rasterDepth-1+.2f;
        unsigned rejected=0,included=0;
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
            const auto pixel=y*side+x,offset=pixel*4; const bool water=x>=2&&x<14&&y>=2&&y<14;
            for(unsigned k=0;k<3;++k) require(diagnostic.color[0][offset+k]==resolved.color[0][offset+k]&&
                raster.color[0][offset+k]==resolved.color[0][offset+k]&&std::isfinite(resolved.color[0][offset+k]),
                "all three production output modes preserve optics RGB bit-identically");
            close(raster.color[0][offset+3],water?1.f:0.f,"RasterCoverage marks actual triangles independently of optical lookup",0);
            close(resolved.depth[pixel],water?rasterDepth:1.f,"unchanged actual GPU raster footprint",2e-7f);
            if(!water) { close(resolved.color[0][offset+3],0,"outside real water triangles remains empty",0); continue; }
            const float ndcX=(float(x)+.5f)*2/side-1,ndcY=1-(float(y)+.5f)*2/side;
            const float u=.5f+.5f*ndcX/denominator,v=.5f+.5f*ndcY/denominator;
            const unsigned opticalX=point(u),opticalY=point(v);
            const float opticalDepth=scene.depth[opticalY*side+opticalX];
            // GL-style raster comparison uses this fragment's same framebuffer pixel.
            // It does not use waterV's optical clip.z+.2 reference or refracted UV.
            const float samePixelDepth=scene.depth[(side-y-1)*side+x];
            const bool stockRasterPass=rasterDepth<=samePixelDepth;
            const float opticalEyeZ=-1-range*opticalDepth;
            const bool opticalCoverage=!(-10<opticalEyeZ-.005f);
            close(resolved.color[0][offset+3],opticalCoverage?1.f:0.f,
                "current native coverage follows shifted optical depth, not same-pixel raster depth",0);
            if(stockRasterPass&&!opticalCoverage) ++rejected;
            if(!stockRasterPass&&opticalCoverage) ++included;
        }
        rejectPassing+=rejected; includeFailing+=included; ++cases;
        std::cout<<"[REPRO] rasterDepth="<<rasterDepth<<" card="<<shape<<" rejected-pass="<<rejected
            <<" included-fail="<<included<<" opticalDenominator="<<denominator<<std::endl;
    }
    require(rejectPassing>=8&&includeFailing>=8,"decisive contradictions in BOTH directions, not a tolerance-boundary artifact");
    std::cout<<"[PASS] Reproduced current optical coverage vs independent stock same-pixel GL-style depth: full-image cases="
        <<cases<<", wrongly rejected raster passes="<<rejectPassing<<", wrongly included raster failures="<<includeFailing
        <<"; physically coupled projection/inverse, rectangle/triangle cards and original RGB/MRT/depth unchanged"<<std::endl;
}
static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
    D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
{
    D3D12_RESOURCE_BARRIER b={}; b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after}; list->ResourceBarrier(1,&b);
}
static float linear(float v) { return v<=.04045f?v/12.92f:std::pow((v+.055f)/1.055f,2.4f); }
static V4 blend(V4 src,V4 dst)
{
    for(unsigned c=0;c<3;++c) dst[c]=linear(src[c])*src[3]+dst[c]*(1-src[3]);
    dst[3]*=1-src[3]; return dst;
}
struct Target {
    Com<ID3D12Resource> color,depth; Com<ID3D12DescriptorHeap> rtv,dsv;
    V4 background{}; float initialDepth=1; unsigned extent=side;
    void create(ID3D12Device* device,V4 clearColor={},float clearDepth=1,unsigned size=side)
    {
        background=clearColor; initialDepth=clearDepth; extent=size;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=desc.Height=size; desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE clear={}; clear.Format=desc.Format; std::copy(background.begin(),background.end(),clear.Color);
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_RENDER_TARGET,&clear,IID_PPV_ARGS(&color))),"own optimized HDR destination");
        desc.Format=DXGI_FORMAT_R32_TYPELESS; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        clear={}; clear.Format=DXGI_FORMAT_D32_FLOAT; clear.DepthStencil.Depth=clearDepth;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_DEPTH_WRITE,&clear,IID_PPV_ARGS(&depth))),"own optimized native D32 destination");
        D3D12_DESCRIPTOR_HEAP_DESC hd={}; hd.NumDescriptors=1; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtv))),"destination RTV"); hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&dsv))),"destination DSV");
        device->CreateRenderTargetView(color.Get(),nullptr,rtv->GetCPUDescriptorHandleForHeapStart());
        D3D12_DEPTH_STENCIL_VIEW_DESC dv={}; dv.Format=DXGI_FORMAT_D32_FLOAT; dv.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(depth.Get(),&dv,dsv->GetCPUDescriptorHandleForHeapStart());
    }
    void clear(ID3D12GraphicsCommandList* list)
    {
        list->ClearRenderTargetView(rtv->GetCPUDescriptorHandleForHeapStart(),background.data(),0,nullptr);
        list->ClearDepthStencilView(dsv->GetCPUDescriptorHandleForHeapStart(),D3D12_CLEAR_FLAG_DEPTH,initialDepth,0,0,nullptr);
    }
    void readState(ID3D12GraphicsCommandList* list)
    {
        transition(list,color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(list,depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    }
};
struct Card {
    std::array<GrassVertex,4> vertices{};
    std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    SkyTextureSnapshot texture; AlphaBlendDrawState state; GrassDrawMatrices pose;
    Card(Id id,float z,const std::vector<V4>& pixels,bool write)
    {
        const std::array<std::array<float,3>,4> positions{{{{-1,-1,z}},{{-1,1,z}},{{1,-1,z}},{{1,1,z}}}};
        const std::array<std::array<float,2>,4> uvs{{{{0,0}},{{0,1}},{{1,0}},{{1,1}}}};
        for(unsigned n=0;n<4;++n) { vertices[n].position=positions[n]; vertices[n].uv=uvs[n]; vertices[n].normal={{0,0,1}}; vertices[n].color={{255,255,255,255}}; }
        pose.modelViewProjection=pose.modelView=identity(); pose.normalTransform[0]=pose.normalTransform[5]=pose.normalTransform[10]=1;
        texture.resource=id; texture.role=SkyTextureRole::Environment; texture.format=SkyTextureFormat::LinearRGBA32F;
        texture.filter=SkyTextureFilter::Point; texture.u=texture.v=SkyTextureWrap::Clamp;
        SkyTextureMip mip; mip.width=mip.height=pixels.size()==1?1:side; mip.bytes.resize(pixels.size()*sizeof(V4));
        std::memcpy(mip.bytes.data(),pixels.data(),mip.bytes.size()); texture.mips.push_back(std::move(mip)); texture.revision=skyTextureContentRevision(texture);
        state.fullbright=true; state.depthWrite=write; state.minimumAlpha=.01f; state.cullMode=AlphaBlendCullMode::None;
    }
    AlphaBlendDrawSource source() const {
        AlphaBlendDrawSource s; s.state=state; s.geometry.resource=texture.resource+1; s.geometry.revision=1;
        s.geometry.vertices=vertices.data(); s.geometry.vertexCount=vertices.size(); s.geometry.indices=indices.data(); s.geometry.indexCount=indices.size();
        s.geometry.texture=&texture; s.geometry.textureMatrix=identity(); return s;
    }
    GrassFrameView view() const { GrassFrameView v; v.width=v.height=side; v.matrices.push_back(pose); return v; }
};
static void createCard(ID3D12Device* device,const Card& card,AlphaBlendSceneRecorder& recorder)
{
    const auto source=card.source(); AlphaBlendSnapshot packet;
    require(packet.capture({703,1,card.texture.resource+2,1},&source,1)==GrassCheck::Ready,"own actual alpha-card generation");
    std::string diagnostic; HRESULT hr;
    { BaselineScope scope(true); hr=recorder.create(device,packet,card.view(),TerrainLightingParameters{},&diagnostic); }
    if(FAILED(hr)) std::cerr<<diagnostic<<std::endl;
    require(SUCCEEDED(hr),"actual fullbright alpha raster/blend/depth pipeline");
}
static std::vector<V4> cardPixels(const Scene& scene)
{
    std::vector<V4> result(side*side);
    for(unsigned n=0;n<result.size();++n) result[n]={{1,.3f,0,scene.depth[n]==.5f?.5f:0.f}};
    return result;
}
struct WaterSource { std::unique_ptr<WaterRenderer> owner; Output pixels; };
static WaterSource waterSource(Fixture& f,const Scene& scene,ID3D12Device* device,ID3D12CommandQueue* queue)
{
    f.config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
    WaterSource result; result.owner=std::make_unique<WaterRenderer>(); std::string diagnostic; HRESULT hr;
    { BaselineScope scope(true); hr=f.create(*result.owner,device,queue,scene.packet,diagnostic,WaterColorOutput::RasterCoverage); }
    if(FAILED(hr)) std::cerr<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&result.owner->rasterCoverage()&&!result.owner->resolvedCoverage(),"own actual RasterCoverage HDR color/D32 pair");
    { BaselineScope scope(false); hr=result.owner->record(f.source,f.view);
      if(FAILED(hr)) std::cerr<<"water raster record hr="<<std::hex<<hr<<std::dec<<std::endl;
      require(SUCCEEDED(hr),"record independent water triangles/optics"); }
    CloudReadback rgb,depth;
    require(SUCCEEDED(rgb.create(device,result.owner->output(0),side,side))&&SUCCEEDED(rgb.record(result.owner->readbackCommands(),result.owner->output(0)))&&
        SUCCEEDED(depth.create(device,result.owner->depthOutput(),side,side))&&SUCCEEDED(depth.record(result.owner->readbackCommands(),result.owner->depthOutput())),"observe original water source pair");
    require(SUCCEEDED(result.owner->submit())&&SUCCEEDED(result.owner->wait(30000)),"retire native water producer before shared-scene composition");
    require(SUCCEEDED(rgb.copyRgba32f(result.pixels.color[0]))&&SUCCEEDED(depth.copyR32f(result.pixels.depth)),"decode original HDR/D32 pair"); return result;
}
static Output readTarget(ID3D12Device* device,CloudCommandContext& commands,Target& target)
{
    target.readState(commands.list()); CloudReadback rgb,depth;
    require(SUCCEEDED(rgb.create(device,target.color.Get(),side,side))&&SUCCEEDED(rgb.record(commands.list(),target.color.Get()))&&
        SUCCEEDED(depth.create(device,target.depth.Get(),side,side))&&SUCCEEDED(depth.record(commands.list(),target.depth.Get())),"read destination HDR/D32");
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"retire depth-aware composition before source recycle");
    Output result; require(SUCCEEDED(rgb.copyRgba32f(result.color[0]))&&SUCCEEDED(depth.copyR32f(result.depth)),"decode shared native destination"); return result;
}
static void checkComposition(const Output& actual,const Output& water,const Scene& scene,
    V4 background,float initialDepth,bool pre,bool post,bool depthAware,bool clearGlow,const char* label)
{
    unsigned accepted=0,blocked=0,postBlocked=0;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const auto pixel=y*side+x,off=pixel*4; V4 expected=background; float z=initialDepth;
        const bool foreground=scene.depth[(side-y-1)*side+x]==.5f;
        if(pre&&foreground&&.5f<=z) { expected=blend({{1,.3f,0,.5f}},expected); z=.5f; }
        const bool covered=water.color[0][off+3]>0;
        if(covered&&(!depthAware||water.depth[pixel]<=z)) {
            for(unsigned c=0;c<4;++c) expected[c]=water.color[0][off+c]; if(clearGlow) expected[3]=0;
            if(depthAware) z=water.depth[pixel]; ++accepted;
        } else if(covered) ++blocked;
        if(post&&.85f<=z) expected=blend({{0,.3f,1,.5f}},expected); else if(post) ++postBlocked;
        for(unsigned c=0;c<4;++c) close(actual.color[0][off+c],expected[c],label,.002f);
        close(actual.depth[pixel],z,"same-pixel native LEQUAL/writeALL depth oracle",2e-7f);
    }
    require(accepted>0,"actual native water contributes covered pixels");
    if(pre&&depthAware) require(blocked>0,"near pre-alpha really occludes water at its raster pixel");
    if(post&&depthAware) require(postBlocked>=144,"post-alpha behind actual water cannot overwrite it");
}
static void composerCases(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const V4 background{{.0625f,.125f,.25f,.75f}};
    for(unsigned shape=0;shape<3;++shape) for(bool clearGlow:{false,true}) {
        Fixture f; configure(f,.75f); auto scene=makeScene(shape); auto water=waterSource(f,scene,device,queue);
        const auto original=water.pixels; auto* sourceColor=water.owner->output(0); auto* sourceDepth=water.owner->depthOutput();
        WaterSceneComposer composer; require(SUCCEEDED(composer.create(device)),"create production water composer");
        for(bool depthAware:{true,false}) {
            Target target; target.create(device,background,.97f); CloudCommandContext commands;
            require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"depth-aware scene command begin"); target.clear(commands.list());
            Card before(301,.5f,cardPixels(scene),true),after(311,.85f,{{{0,.3f,1,.5f}}},false);
            AlphaBlendSceneRecorder pre,post; createCard(device,before,pre); createCard(device,after,post);
            require(SUCCEEDED(pre.record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"actual pre-water alpha card writes native D32");
            require(SUCCEEDED(composer.record(commands.list(),sourceColor,target.color.Get(),side,side,clearGlow,
                depthAware?sourceDepth:nullptr,depthAware?target.depth.Get():nullptr)),"actual water composer records selected depth policy");
            require(SUCCEEDED(post.record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"actual post-water alpha uses shared D32");
            CloudReadback sourceRgb,sourceZ;
            require(SUCCEEDED(sourceRgb.create(device,sourceColor,side,side))&&SUCCEEDED(sourceRgb.record(commands.list(),sourceColor))&&
                SUCCEEDED(sourceZ.create(device,sourceDepth,side,side))&&SUCCEEDED(sourceZ.record(commands.list(),sourceDepth)),"source pair restored to COPY_SOURCE after water composition");
            auto actual=readTarget(device,commands,target); std::vector<float> sourceColorAfter,sourceDepthAfter;
            require(SUCCEEDED(sourceRgb.copyRgba32f(sourceColorAfter))&&SUCCEEDED(sourceZ.copyR32f(sourceDepthAfter))&&
                sourceColorAfter==original.color[0]&&sourceDepthAfter==original.depth,"water source color/depth untouched bit-for-bit");
            checkComposition(actual,original,scene,background,.97f,true,true,depthAware,clearGlow,"full-image pre-alpha -> water -> post-alpha stock raster oracle");
            require(composer.recorded()&&composer.record(commands.list(),sourceColor,target.color.Get(),side,side)==E_UNEXPECTED,
                "composer rejects duplicate recording before fence/recycle");
            require(SUCCEEDED(composer.recycle())&&!composer.recorded(),"fence-retired water composer recycles owned input generation");
        }
        std::cout<<"[PASS] Raster composer card="<<shape<<" clearGlow="<<clearGlow<<" full-image depth-aware and old color-only controls"<<std::endl;
    }
    // Equality and the clear-depth value are valid raster fragments. Coverage,
    // rather than depth != 1, separates a far-plane triangle from no geometry.
    for(bool atFarPlane:{false,true}) {
        Fixture f; configure(f,.75f); auto scene=makeScene(0);
        if(atFarPlane) {
            // Deliberately place the emitted triangle at clip Z=W exactly,
            // preserving the captured GL -> D3D depth-row contract.
            auto& m=f.view.matrices[0];
            for(unsigned c=0;c<3;++c) m.glModelViewProjection[8+c]=m.modelViewProjection[8+c]=0;
            m.glModelViewProjection[11]=m.modelViewProjection[11]=1;
        }
        auto water=waterSource(f,scene,device,queue); const float z=atFarPlane?1.f:.75f;
        require(water.pixels.color[0][5*side*4+5*4+3]==1,"actual raster triangle has positive coverage at equality/far-plane depth");
        close(water.pixels.depth[5*side+5],z,"actual source equality/far-plane D32",0);
        Target target; target.create(device,background,z); WaterSceneComposer composer; CloudCommandContext commands;
        require(SUCCEEDED(composer.create(device))&&SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"equal/far composition setup"); target.clear(commands.list());
        auto* color=water.owner->output(0); auto* depth=water.owner->depthOutput();
        require(SUCCEEDED(composer.record(commands.list(),color,target.color.Get(),side,side,true,depth,target.depth.Get())),"equal/far LEQUAL composition");
        // Sole producer destruction occurs before submission. Only production
        // composer retention keeps both descriptor inputs alive on the GPU.
        water.owner.reset(); auto actual=readTarget(device,commands,target);
        checkComposition(actual,water.pixels,scene,background,z,false,false,true,true,"producer destruction + equal/far-plane full-image oracle");
        require(SUCCEEDED(composer.recycle()),"release sole retained pair only after composition fence");
    }
    std::cout<<"[PASS] Native RasterCoverage/WaterSceneComposer: full-image pre/post alpha depth order, LEQUAL/writeALL, equal/far-plane1, glow clear, sole source-pair retention/recycle and unchanged old color-only path"<<std::endl;
}
static void composerAdmission(ID3D12Device* device,ID3D12CommandQueue* queue,ID3D12Device* foreign)
{
    Target source,destination,shortTarget,alien; source.create(device); destination.create(device); shortTarget.create(device,{},1,8); alien.create(foreign);
    WaterSceneComposer composer; CloudCommandContext commands;
    require(SUCCEEDED(composer.create(device))&&SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"admission creates untouched command context");
    auto reject=[&](ID3D12Resource* color,ID3D12Resource* target,ID3D12Resource* depth,ID3D12Resource* dstDepth) {
        require(!composer.validInputs(color,target,side,side,depth,dstDepth)&&
            composer.record(commands.list(),color,target,side,side,false,depth,dstDepth)==E_INVALIDARG&&!composer.recorded(),
            "invalid water resource pair rejects before any descriptor/recording mutation");
    };
    reject(source.color.Get(),destination.color.Get(),source.depth.Get(),nullptr);
    reject(source.color.Get(),destination.color.Get(),nullptr,destination.depth.Get());
    reject(source.color.Get(),source.color.Get(),source.depth.Get(),destination.depth.Get());
    reject(source.color.Get(),destination.color.Get(),source.depth.Get(),source.depth.Get());
    reject(source.color.Get(),destination.color.Get(),source.color.Get(),destination.depth.Get());
    reject(source.color.Get(),destination.color.Get(),source.depth.Get(),destination.color.Get());
    reject(shortTarget.color.Get(),destination.color.Get(),source.depth.Get(),destination.depth.Get());
    reject(source.color.Get(),destination.color.Get(),shortTarget.depth.Get(),destination.depth.Get());
    reject(alien.color.Get(),destination.color.Get(),source.depth.Get(),destination.depth.Get());
    reject(source.color.Get(),destination.color.Get(),alien.depth.Get(),destination.depth.Get());
    // Resource states are unchanged by all negative admissions; this valid
    // retry transitions exactly once from their original native states.
    source.clear(commands.list()); destination.clear(commands.list()); source.readState(commands.list());
    require(SUCCEEDED(composer.record(commands.list(),source.color.Get(),destination.color.Get(),side,side,false,source.depth.Get(),destination.depth.Get())),
        "valid water pair records after all failed admissions without poisoned state");
    (void)readTarget(device,commands,destination);
    std::cout<<"[PASS] Water composer paired-depth, color/depth alias, wrong extent/format/device admission and valid retry before command mutation"<<std::endl;
}
static void queueCase(ID3D12Device* device,ID3D12CommandQueue* queue,ID3D12Device* foreign)
{
    Fixture f; configure(f,.75f); auto scene=makeScene(1); auto water=waterSource(f,scene,device,queue);
    Card opaque(701,.97f,{{{0,0,0,1}}},true),before(711,.5f,cardPixels(scene),true),after(721,.85f,{{{0,.3f,1,.5f}}},false);
    auto draw=opaque.source().geometry; GrassSnapshot packet;
    require(packet.capture({703,1,731,1},&draw,1)==GrassCheck::Ready,"queue owns real opaque geometry G-buffer input");
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR;
    GrassRenderer producer; std::string diagnostic;
    { BaselineScope scope(true); require(SUCCEEDED(producer.create(device,queue,config,packet,&diagnostic,TexturedMeshMode::OpaqueSimple)),"queue native opaque producer create"); }
    { BaselineScope scope(false); require(SUCCEEDED(producer.record(packet,opaque.view())),"queue native opaque geometry raster at .97"); }
    TerrainOutputSnapshot output;
    require(SUCCEEDED(producer.snapshot(output))&&SUCCEEDED(producer.submit())&&SUCCEEDED(producer.wait(30000)),"queue retires owned opaque G-buffer");
    Frame frame; frame.number=703; frame.reset=Reset::FirstFrame; frame.preExposure=1;
    TerrainSceneFrameOwner owner; TerrainSceneInput input;
    require(owner.adopt(std::move(output),frame,{side,side},input,Opaque),"queue admits native opaque color/depth generation");
    CloudCommandContext preparation; require(SUCCEEDED(preparation.create(device,queue))&&SUCCEEDED(preparation.begin()),"queue prepares geometry lighting and zero sky");
    TerrainDeferredSceneFrame deferred; TerrainLightingDiagnosticFrame lit;
    { BaselineScope samplerScope(true); BaselineScope clearScope(false);
      require(SUCCEEDED(deferred.record(device,preparation.list(),input))&&SUCCEEDED(lit.record(device,preparation.list(),deferred,TerrainLightingParameters{},&diagnostic)),
        "queue actual deferred geometry lighting"); }
    TerrainLitSceneInput litInput; LitSceneLayerSet geometry;
    require(litInput.bind(lit,deferred)&&geometry.add(litInput),"queue typed lit geometry binds actual native depth");
    std::array<Target,4> skyTargets; std::array<ID3D12Resource*,4> skyPlanes{};
    for(unsigned n=0;n<4;++n) { skyTargets[n].create(device); skyTargets[n].clear(preparation.list()); skyTargets[n].readState(preparation.list()); skyPlanes[n]=skyTargets[n].color.Get(); }
    CloudOutputSnapshot sky; require(SUCCEEDED(sky.create(device,skyPlanes.data(),4))&&SUCCEEDED(sky.record(preparation.list(),skyPlanes.data(),4)),"queue owns native zero-sky snapshots");
    SpecialSceneInput special(frame,{side,side}); require(special.add(SpecialSourceKind::SkyHaze,sky,frame.number,{side,side}),"queue typed SkyHaze");
    require(SUCCEEDED(preparation.submit())&&SUCCEEDED(preparation.wait(30000)),"queue geometry/sky preparation fence");
    AlphaBlendSceneRecorder pre,post; createCard(device,before,pre); createCard(device,after,post);
    Submission timeline; CopySceneResolver resolver; ResolvedSceneQueue resolved;
    const Config whole={{side,side},{side,side}};
    require(SUCCEEDED(timeline.create(device,queue))&&SUCCEEDED(resolved.create(device,timeline,resolver,whole,1)),"actual native scene submission/ring timeline");
    Target badExtent,badDevice; badExtent.create(device,{},1,8); badDevice.create(foreign);
    auto* color=water.owner->output(0); auto* depth=water.owner->depthOutput(); ResolvedSceneSubmission ticket;
    auto reject=[&](ID3D12Resource* srcColor,ID3D12Resource* srcDepth) {
        require(resolved.begin(special,geometry,ticket,false,srcColor,nullptr,&pre,&post,nullptr,nullptr,srcDepth)==E_INVALIDARG&&
            !ticket.owner&&!ticket.reservation&&!pre.recorded()&&!post.recorded()&&!resolved.poisoned()&&resolved.inFlight()==0,
            "queue water preflight rejects before allocator Reset, reservation or alpha recording");
    };
    reject(nullptr,depth); reject(color,color); reject(color,badExtent.depth.Get()); reject(badExtent.color.Get(),depth);
    reject(color,badDevice.depth.Get()); reject(badDevice.color.Get(),depth);
    reject(litInput.color(),depth); reject(color,litInput.depth());
    CloudSceneRing ring; require(SUCCEEDED(ring.create(device,whole,1,997,998)),"independent public water preflight ring");
    require(ring.preflightWater(1,color,depth)==E_INVALIDARG&&ring.preflightWater(0,nullptr,depth)==E_INVALIDARG&&
        ring.preflightWater(0,color,depth,true)==E_INVALIDARG&&SUCCEEDED(ring.preflightWater(0,color,depth)),
        "ring rejects invalid slot/missing color/hybrid raster pair before reservation and admits valid retry");
    { BaselineScope scope(false); require(SUCCEEDED(resolved.begin(special,geometry,ticket,false,color,nullptr,&pre,&post,nullptr,nullptr,depth)),
        "actual queue geometry -> pre alpha -> raster water -> post alpha -> resolve"); }
    require(ticket.reservation==1&&ticket.typed&&ticket.coverage==(Sky|Opaque|Water|Alpha)&&pre.recorded()&&post.recorded(),
        "invalid water input consumed neither reservation nor exact typed coverage");
    ResolvedSceneRecording recording; require(SUCCEEDED(resolved.recording(ticket,recording))&&recording.valid(),"borrow actual native scene and resolved output");
    // This independent ring must not spuriously reject another ring's output.
    // It is an admission-only control and does not sample the borrowed output.
    require(ring.preflightWater(0,recording.finalColor,depth)==S_OK,"distinct ring output is not spuriously treated as own alias");
    transition(recording.commands,recording.depth,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    CloudReadback rgb,z; require(SUCCEEDED(rgb.create(device,recording.finalColor,side,side))&&SUCCEEDED(rgb.record(recording.commands,recording.finalColor))&&
        SUCCEEDED(z.create(device,recording.depth,side,side))&&SUCCEEDED(z.record(recording.commands,recording.depth)),"queue final HDR/shared D32 readback");
    transition(recording.commands,recording.depth,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    water.owner.reset(); // Queue's slot composer is now the sole source owner.
    require(SUCCEEDED(resolved.submit(ticket))&&SUCCEEDED(resolved.wait(ticket,30000)),"submit actual queue after water producer destruction");
    Output actual; require(SUCCEEDED(rgb.copyRgba32f(actual.color[0]))&&SUCCEEDED(z.copyR32f(actual.depth)),"decode whole-frame native water result");
    checkComposition(actual,water.pixels,scene,{{0,0,0,1}},.97f,true,true,true,false,"actual ResolvedSceneQueue full-image stock same-pixel depth/order oracle");
    require(SUCCEEDED(resolved.release(ticket))&&resolved.inFlight()==0&&!resolved.poisoned(),"release native scene slot and retained water pair after final fence");
    std::cout<<"[PASS] Actual ResolvedSceneQueue/CloudSceneRing: native opaque -> depth-writing pre alpha -> RasterCoverage color/D32 -> depth-tested post alpha -> resolve; full-image oracle, pre-reset resource admissions, reservation1 retry, sole pair ownership and fenced release"<<std::endl;
}

int main(int argc,char** argv)
{
    SYSTEMTIME stamp={}; GetSystemTime(&stamp);
    std::printf("[RUN] GPU start UTC %04u-%02u-%02u %02u:%02u:%02u.%03u\n",unsigned(stamp.wYear),unsigned(stamp.wMonth),unsigned(stamp.wDay),unsigned(stamp.wHour),unsigned(stamp.wMinute),unsigned(stamp.wSecond),unsigned(stamp.wMilliseconds));
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"hardware debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) {
        DXGI_ADAPTER_DESC1 desc={}; require(SUCCEEDED(adapter->GetDesc1(&desc)),"adapter metadata");
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl; break;
        }
        adapter.Reset();
    }
    require(device!=nullptr,"actual hardware adapter"); Com<ID3D12InfoQueue> messages;
    require(SUCCEEDED(device.As(&messages)),"D3D12 info queue");
    debugMessages=messages.Get();
    D3D12_COMMAND_QUEUE_DESC desc={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"direct queue");
    const bool compositionOnly=argc>=2&&!std::strcmp(argv[1],"--composition-only");
    const bool opticsOnly=argc>=2&&!std::strcmp(argv[1],"--optics-only");
    require(argc==1||(argc==2&&(compositionOnly||opticsOnly)),"known bounded water fixture selector");
    if(!compositionOnly&&!opticsOnly) run(device.Get(),queue.Get());
    if(!compositionOnly) opticalCases(device.Get(),queue.Get());
    if(!opticsOnly) {
        composerCases(device.Get(),queue.Get());
        Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign;
        require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&
            SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"distinct foreign WARP device for admission");
        Com<IUnknown> localIdentity,foreignIdentity; require(SUCCEEDED(device.As(&localIdentity))&&SUCCEEDED(foreign.As(&foreignIdentity))&&
            localIdentity.Get()!=foreignIdentity.Get(),"actual foreign canonical identity differs");
        composerAdmission(device.Get(),queue.Get(),foreign.Get());
        queueCase(device.Get(),queue.Get(),foreign.Get());
    }
    unsigned clearWarnings=0,samplerWarnings=0;
    const auto inside=[](UINT64 n,const std::vector<std::pair<UINT64,UINT64>>& ranges) {
        for(const auto& range:ranges) if(n>=range.first&&n<range.second) return true; return false;
    };
    constexpr const char* pointWarning="ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter. This is OK, as the ComparisonFunc will simply be ignored, but is was likely not the intent.";
    constexpr const char* linearWarning="ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_LINEAR is not a comparison filter. This is OK, as the ComparisonFunc will simply be ignored, but is was likely not the intent.";
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i) {
        SIZE_T count=0; require(SUCCEEDED(messages->GetMessage(i,nullptr,&count)),"debug message size");
        std::vector<unsigned char> storage(count); auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        require(SUCCEEDED(messages->GetMessage(i,message,&count)),"debug message read");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"GPU repro debug errors/corruption"); }
        if(message->Severity==D3D12_MESSAGE_SEVERITY_WARNING) {
            if(inside(i,baselineClear)&&(message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE||
                message->ID==D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE)) ++clearWarnings;
            else if(inside(i,baselineSampler)&&(!std::strcmp(message->pDescription,pointWarning)||!std::strcmp(message->pDescription,linearWarning))) ++samplerWarnings;
            else { std::cerr<<"message="<<unsigned(message->ID)<<" "<<message->pDescription<<std::endl; require(false,"new/unclassified water raster warning"); }
        }
    }
    require(messages->GetNumMessagesDiscardedByMessageCountLimit()==0,"no discarded diagnostic messages");
    std::cout<<"[PASS] D3D12 raster debug: new/unclassified warnings=0, errors/corruption=0, discarded=0; scoped old clear warnings="
        <<clearWarnings<<", sampler warnings="<<samplerWarnings<<std::endl;
    GetSystemTime(&stamp);
    std::printf("[RUN] GPU end UTC %04u-%02u-%02u %02u:%02u:%02u.%03u\n",unsigned(stamp.wYear),unsigned(stamp.wMonth),unsigned(stamp.wDay),unsigned(stamp.wHour),unsigned(stamp.wMinute),unsigned(stamp.wSecond),unsigned(stamp.wMilliseconds));
    return 0;
}
