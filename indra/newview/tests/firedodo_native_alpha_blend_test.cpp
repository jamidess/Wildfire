// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include <windows.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <cstdlib>
#include <iostream>
#include <vector>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <algorithm>
#include "../firedodo_native_alpha_blend_scene.h"
#include "../firedodo_native_cloud_commands.h"
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_grass_renderer.h"
#include "../firedodo_native_resolved_scene_queue.h"

static void require(bool ok,const char* message)
{
    if(!ok) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
#include "firedodo_native_alpha_blend_capture_test.h"

namespace
{
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
using V4=std::array<float,4>;
constexpr unsigned extent=16;
void close(float actual,float expected,const char* message,float tolerance=.002f)
{
    if(!std::isfinite(actual) || std::fabs(actual-expected)>tolerance)
    {
        std::cerr<<message<<" actual="<<actual<<" expected="<<expected<<std::endl;
        require(false,message);
    }
}
float linear(float value)
{
    return value<=.04045f?value/12.92f:std::pow((value+.055f)/1.055f,2.4f);
}
GrassDrawMatrices matrices()
{
    GrassDrawMatrices result;
    for(unsigned d=0;d<4;++d) result.modelViewProjection[d*5]=result.modelView[d*5]=1;
    for(unsigned d=0;d<3;++d) result.normalTransform[d*5]=1;
    return result;
}
struct Fixture
{
    std::array<GrassVertex,4> vertices{};
    std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    SkyTextureSnapshot texture;
    AlphaBlendDrawState state;
    GrassDrawMatrices pose=matrices();
    std::array<float,16> animation{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    AlphaBlendDrawSource source(Id id=8201) const
    {
        AlphaBlendDrawSource result; result.state=state;
        result.geometry.resource=id; result.geometry.revision=1;
        result.geometry.vertices=vertices.data(); result.geometry.vertexCount=vertices.size();
        result.geometry.indices=indices.data(); result.geometry.indexCount=indices.size();
        result.geometry.texture=&texture; result.geometry.textureMatrix=animation;
        return result;
    }
};
Fixture fixture(Id id,float z=.5f)
{
    Fixture result;
    const std::array<std::array<float,3>,4> positions{{{{-1,-1,z}},{{-1,1,z}},{{1,-1,z}},{{1,1,z}}}};
    const std::array<std::array<float,2>,4> uvs{{{{0,0}},{{0,1}},{{1,0}},{{1,1}}}};
    for(unsigned n=0;n<4;++n)
    {
        result.vertices[n].position=positions[n]; result.vertices[n].uv=uvs[n];
        result.vertices[n].normal={{0,0,1}}; result.vertices[n].color={{204,153,255,128}};
    }
    result.texture.resource=id; result.texture.role=SkyTextureRole::Environment;
    result.texture.format=SkyTextureFormat::LinearRGBA32F;
    result.texture.filter=SkyTextureFilter::Point;
    result.texture.u=result.texture.v=SkyTextureWrap::Repeat;
    const std::array<V4,4> pixels{{{{.2f,.6f,.9f,.25f}},{{.8f,.1f,.4f,.625f}},
        {{.4f,.9f,.15f,.5f}},{{.95f,.3f,.6f,.75f}}}};
    SkyTextureMip mip; mip.width=mip.height=2; mip.bytes.resize(sizeof(pixels));
    std::memcpy(mip.bytes.data(),pixels.data(),sizeof(pixels));
    result.texture.mips.push_back(std::move(mip)); result.texture.revision=skyTextureContentRevision(result.texture);
    result.state.fullbright=true; result.state.minimumAlpha=0;
    return result;
}
void constant(Fixture& f,V4 value)
{
    f.texture.format=SkyTextureFormat::LinearRGBA32F;
    f.texture.mips={{1,1,std::vector<std::uint8_t>(16)}};
    std::memcpy(f.texture.mips[0].bytes.data(),value.data(),16);
    f.texture.revision=skyTextureContentRevision(f.texture);
}
AlphaBlendSnapshot snapshot(const std::vector<Fixture>& fixtures,Id frame=8101)
{
    std::vector<AlphaBlendDrawSource> sources;
    for(std::size_t n=0;n<fixtures.size();++n) sources.push_back(fixtures[n].source(8201+n));
    AlphaBlendSnapshot result;
    require(result.capture({frame,1,8301,1},sources.data(),sources.size())==GrassCheck::Ready,"alpha fixture snapshot ready");
    return result;
}
GrassFrameView view(const std::vector<Fixture>& fixtures)
{
    GrassFrameView result; result.width=result.height=extent;
    for(const auto& f:fixtures) result.matrices.push_back(f.pose);
    return result;
}
struct Target
{
    Com<ID3D12Resource> color,depth;
    Com<ID3D12DescriptorHeap> rtv,dsv;
    void create(ID3D12Device* device)
    {
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=desc.Height=extent; desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE clear={}; clear.Format=desc.Format;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_RENDER_TARGET,&clear,IID_PPV_ARGS(&color))),"alpha native HDR target");
        desc.Format=DXGI_FORMAT_R32_TYPELESS; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        clear={}; clear.Format=DXGI_FORMAT_D32_FLOAT; clear.DepthStencil.Depth=1;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_DEPTH_WRITE,&clear,IID_PPV_ARGS(&depth))),"alpha native depth target");
        D3D12_DESCRIPTOR_HEAP_DESC hd={}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors=1;
        require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtv))),"alpha RTV heap");
        hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&dsv))),"alpha DSV heap");
        device->CreateRenderTargetView(color.Get(),nullptr,rtv->GetCPUDescriptorHandleForHeapStart());
        D3D12_DEPTH_STENCIL_VIEW_DESC dv={}; dv.Format=DXGI_FORMAT_D32_FLOAT; dv.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(depth.Get(),&dv,dsv->GetCPUDescriptorHandleForHeapStart());
    }
    void clear(ID3D12GraphicsCommandList* list,const V4& background,bool occluder)
    {
        list->ClearRenderTargetView(rtv->GetCPUDescriptorHandleForHeapStart(),background.data(),0,nullptr);
        list->ClearDepthStencilView(dsv->GetCPUDescriptorHandleForHeapStart(),D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
        if(occluder)
        {
            // This native opaque depth slab occupies the left half of the same
            // D32 target used by the transparent pass. No GL image is involved.
            const D3D12_RECT rect={0,0,extent/2,extent};
            list->ClearDepthStencilView(dsv->GetCPUDescriptorHandleForHeapStart(),D3D12_CLEAR_FLAG_DEPTH,.2f,0,1,&rect);
        }
    }
    void forReadback(ID3D12GraphicsCommandList* list)
    {
        std::array<D3D12_RESOURCE_BARRIER,2> barriers{};
        for(unsigned n=0;n<2;++n)
        {
            auto& b=barriers[n]; b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition.pResource=n?depth.Get():color.Get(); b.Transition.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            b.Transition.StateBefore=n?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET;
            b.Transition.StateAfter=D3D12_RESOURCE_STATE_COPY_SOURCE;
        }
        list->ResourceBarrier(static_cast<UINT>(barriers.size()),barriers.data());
    }
};
struct Image
{
    std::array<V4,extent*extent> pixels{};
    std::array<float,extent*extent> depth{};
    const V4& pixel(unsigned x,unsigned y) const { return pixels[y*extent+x]; }
};
Image render(ID3D12Device* device,ID3D12CommandQueue* queue,const std::vector<Fixture>& inputs,
    V4 background={{.125f,.25f,.375f,.75f}},bool occluder=false,bool destroyCaller=false,
    float exposure=1,const TerrainLightingParameters* lightInput=nullptr,
    const AlphaBlendAtmosphereParameters* fogInput=nullptr)
{
    auto ownedInputs=inputs;
    auto packet=snapshot(ownedInputs); auto camera=view(ownedInputs);
    TerrainLightingParameters lighting=lightInput?*lightInput:TerrainLightingParameters{}; lighting.preExposure=exposure;
    AlphaBlendAtmosphereParameters fog=fogInput?*fogInput:AlphaBlendAtmosphereParameters{};
    AlphaBlendSceneRecorder recorder; std::string diagnostics;
    const HRESULT create=recorder.create(device,packet,camera,lighting,&diagnostics,fogInput?&fog:nullptr);
    if(FAILED(create)) std::cerr<<diagnostics<<std::endl;
    require(SUCCEEDED(create),"alpha recorder native pipeline creation");
    require(recorder.ready() && !recorder.recorded() && recorder.drawCount()==inputs.size(),"alpha recorder immutable owned admission");
    if(destroyCaller) { ownedInputs.clear(); ownedInputs.shrink_to_fit(); packet={}; camera={}; lighting={}; fog={}; }
    Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),"alpha command context begin");
    target.clear(commands.list(),background,occluder);
    require(SUCCEEDED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"alpha record over native color and depth");
    require(recorder.recorded() && FAILED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"alpha recorder refuses second recording");
    target.forReadback(commands.list()); CloudReadback rgb,depth;
    require(SUCCEEDED(rgb.create(device,target.color.Get(),extent,extent)) &&
        SUCCEEDED(rgb.record(commands.list(),target.color.Get())) &&
        SUCCEEDED(depth.create(device,target.depth.Get(),extent,extent)) &&
        SUCCEEDED(depth.record(commands.list(),target.depth.Get())),"alpha native HDR and D32 readbacks");
    require(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"alpha consumer fence retired before release");
    Image result;
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x)
        require(SUCCEEDED(rgb.copyRgbaPixel(x,y,result.pixels[y*extent+x])) &&
            SUCCEEDED(depth.copyR32fPixel(x,y,result.depth[y*extent+x])),"alpha decoded pixels");
    return result;
}
V4 sample(const Fixture& f,unsigned x,unsigned y)
{
    const float u=(x+.5f)/extent,v=1-(y+.5f)/extent;
    const float tu=f.animation[0]*u+f.animation[1]*v+f.animation[3];
    const float tv=f.animation[4]*u+f.animation[5]*v+f.animation[7];
    const auto& mip=f.texture.mips[0];
    const auto index=[](float uv,unsigned size,SkyTextureWrap mode)
    {
        int texel=static_cast<int>(std::floor(uv*size)); const int s=static_cast<int>(size);
        if(mode==SkyTextureWrap::Clamp) return std::max(0,std::min(s-1,texel));
        if(mode==SkyTextureWrap::Mirror) { texel%=2*s; if(texel<0) texel+=2*s; return texel<s?texel:2*s-1-texel; }
        return (texel%s+s)%s;
    };
    const auto pixel=index(tv,mip.height,f.texture.v)*static_cast<int>(mip.width)+index(tu,mip.width,f.texture.u);
    V4 raw{};
    if(f.texture.format==SkyTextureFormat::LinearRGBA32F) std::memcpy(raw.data(),mip.bytes.data()+pixel*16,16);
    else for(unsigned c=0;c<4;++c) raw[c]=mip.bytes[static_cast<std::size_t>(pixel)*4+c]/255.f;
    if(f.texture.format==SkyTextureFormat::SRGBA8) for(unsigned c=0;c<3;++c) raw[c]=linear(raw[c]);
    V4 swizzled{};
    for(unsigned c=0;c<4;++c)
    {
        const auto s=f.state.textureSwizzle[c]; swizzled[c]=s==0?0.f:(s==1?1.f:raw[s-6403]);
    }
    return swizzled;
}
V4 factor(std::uint32_t gl,const V4& src,const V4& dst,bool alpha=false)
{
    V4 result{};
    for(unsigned c=0;c<4;++c)
    {
        const auto channel=alpha?3:c;
        switch(gl)
        {
        case 0: result[c]=0; break;
        case 1: result[c]=1; break;
        case 0x0300: result[c]=src[channel]; break;
        case 0x0301: result[c]=1-src[channel]; break;
        case 0x0302: result[c]=src[3]; break;
        case 0x0303: result[c]=1-src[3]; break;
        case 0x0304: result[c]=dst[3]; break;
        case 0x0305: result[c]=1-dst[3]; break;
        case 0x0306: result[c]=dst[channel]; break;
        case 0x0307: result[c]=1-dst[channel]; break;
        case 0x0308: result[c]=alpha?1.f:std::min(src[3],1-dst[3]); break;
        default: require(false,"oracle blend factor explicitly supported");
        }
    }
    return result;
}
V4 composite(const V4& src,const V4& dst,const AlphaBlendDrawState& state)
{
    if(!state.blendEnabled) return src;
    const auto s=factor(state.blendSource,src,dst),d=factor(state.blendDestination,src,dst);
    const auto sa=factor(state.alphaBlendSource,src,dst,true),da=factor(state.alphaBlendDestination,src,dst,true);
    V4 result{};
    for(unsigned c=0;c<4;++c)
    {
        const auto equation=c==3?state.blendEquationAlpha:state.blendEquationRgb;
        const float source=src[c]*(c==3?sa[c]:s[c]),destination=dst[c]*(c==3?da[c]:d[c]);
        switch(equation)
        {
        case 0x8006: result[c]=source+destination; break;
        case 0x8007: result[c]=std::min(src[c],dst[c]); break;
        case 0x8008: result[c]=std::max(src[c],dst[c]); break;
        case 0x800A: result[c]=source-destination; break;
        case 0x800B: result[c]=destination-source; break;
        default: require(false,"oracle GL blend equation explicitly supported");
        }
    }
    return result;
}
float encoded(float value)
{ return value<=.0031308f?value*12.92f:1.055f*std::pow(value,1.f/2.4f)-.055f; }
// Scalar transcription of the stock alphaF/fullbrightF + atmosphericsFuncs /
// atmosphericsF / waterFogF equations. It never calls native shader helpers.
V4 forwardLighting(const Fixture& f,V4 albedo,const V4& eye,
    const TerrainLightingParameters& p,const AlphaBlendAtmosphereParameters* fog)
{
    std::array<float,3> normal{};
    for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) normal[r]+=f.pose.normalTransform[r*4+c]*f.vertices[0].normal[c];
    float normLength=0; for(float x:normal) normLength+=x*x; normLength=std::sqrt(normLength);
    for(float& x:normal) x/=normLength;
    float nl=0; for(unsigned c=0;c<3;++c) nl+=normal[c]*p.lightDirection[c];
    const float ambientFactor=1-std::pow(std::min(std::fabs(nl),1.f)*.5f,2.f);
    const float direct=std::max(0.f,std::min(1.f,nl));
    std::array<float,3> sun{},amb{},cloudAmbient{};
    for(unsigned c=0;c<3;++c)
    {
        cloudAmbient[c]=p.ambient[c]+(1-p.ambient[c])*p.cloudShadow*.5f;
        const float atten=(p.blueDensity[c]+p.hazeDensity*.25f)*(p.densityMultiplier*p.maxY);
        sun[c]=p.sunlight[c]*std::exp(-atten/std::max(.000001f,p.lightNorm[1]));
        amb[c]=std::pow(cloudAmbient[c],.9f)*.57f*ambientFactor;
    }
    if(!f.state.fullbright)
    {
        if(p.classicMode<1)
        {
            const float gray=linear(amb[0])*.2126f+linear(amb[1])*.7152f+linear(amb[2])*.0722f;
            amb.fill(gray); for(float& value:sun) value=linear(value);
        }
        for(unsigned c=0;c<3;++c)
        {
            amb[c]*=p.skyAmbientScale; sun[c]*=p.skySunlightScale;
            if(p.classicMode>0) albedo[c]*=linear(amb[c]*.9f+encoded(std::pow(direct,1.2f))*sun[c]*1.35f*.7f);
            else albedo[c]*=amb[c]+direct*sun[c];
        }
    }
    if(fog)
    {
        float side=f.state.waterPlane[3]; for(unsigned c=0;c<3;++c) side+=eye[c]*f.state.waterPlane[c];
        if(side>0)
        {
            std::array<float,3> rel{{eye[0],eye[1],eye[2]}};
            if(std::fabs(rel[1])>p.maxY) { const float scale=p.maxY/rel[1]; for(float& value:rel) value*=scale; }
            float length=0; for(float value:rel) length+=value*value; length=std::sqrt(length);
            float facing=0,toward=0;
            for(unsigned c=0;c<3;++c)
            {
                const float direction=rel[c]/length;
                facing+=direction*p.lightNorm[c]; if(!f.state.fullbright) toward+=direction*p.lightDirection[c];
            }
            float glow=std::max(1-facing*std::max(0.f,toward),.001f)*fog->glow[0];
            glow=(std::max(-100000.f,std::min(100000.f,std::pow(glow,fog->glow[2])))+.25f)*fog->sunMoonGlowFactor;
            float attenuationR=1;
            for(unsigned c=0;c<3;++c)
            {
                const float combined=std::max(p.blueDensity[c]+p.hazeDensity,.000001f);
                const float transmission=std::exp(-combined*length*p.densityMultiplier*fog->distanceMultiplier);
                if(c==0) attenuationR=transmission;
                const float skySun=p.sunlight[c]*std::exp(-(p.blueDensity[c]+p.hazeDensity*.25f)*
                    p.densityMultiplier*p.maxY/std::max(.000001f,p.lightNorm[1]));
                const float clearSun=skySun*(1-p.cloudShadow);
                const float scattered=fog->blueHorizon[c]*(p.blueDensity[c]/combined)*(clearSun+cloudAmbient[c])+
                    fog->hazeHorizon*(p.hazeDensity/combined)*(clearSun*glow+cloudAmbient[c]);
                const float additive=std::min(scattered*(1-transmission),10.f);
                albedo[c]=albedo[c]*attenuationR+linear(additive*2)*fog->skyHdrScale;
            }
        }
        else if(fog->waterFogDensity>0)
        {
            float length=0; for(unsigned c=0;c<3;++c) length+=eye[c]*eye[c]; length=std::sqrt(length);
            float es=0; for(unsigned c=0;c<3;++c) es-=eye[c]/length*f.state.waterPlane[c];
            std::array<float,3> intersection{};
            if(f.state.waterPlane[3]>0) for(unsigned c=0;c<3;++c) intersection[c]=eye[c]/length*f.state.waterPlane[3]/es;
            float thickness=0; for(unsigned c=0;c<3;++c) thickness+=(eye[c]-intersection[c])*(eye[c]-intersection[c]);
            thickness=std::max(.1f,std::sqrt(thickness));
            const float t1=-fog->waterFogDensity*std::pow(.98f,fog->waterFogKS*std::max(-f.state.waterPlane[3],0.f));
            const float t2=fog->waterFogDensity+fog->waterFogKS*es;
            const float integral=std::fabs(t2)>1e-6f?t1/t2*(std::pow(.98f,t2*thickness)-1):t1*std::log(.98f)*thickness;
            const float scattered=std::pow(std::max(0.f,std::min(1.f,integral)),1.f/1.7f);
            const float transmitted=std::pow(.98f,thickness*fog->waterFogDensity);
            for(unsigned c=0;c<3;++c) albedo[c]=albedo[c]*transmitted+linear(fog->waterFogColor[c])*scattered;
        }
    }
    for(unsigned c=0;c<3;++c)
    {
        if(!f.state.fullbright && p.classicMode>0) albedo[c]*=1.1f;
        albedo[c]=std::max(0.f,std::min(65504.f,albedo[c]*p.preExposure));
    }
    return albedo;
}
bool depthPass(float src,float dst,std::uint32_t fn)
{
    switch(fn)
    {
    case 0x0200:return false;
    case 0x0201:return src<dst;
    case 0x0202:return src==dst;
    case 0x0203:return src<=dst;
    case 0x0204:return src>dst;
    case 0x0205:return src!=dst;
    case 0x0206:return src>=dst;
    case 0x0207:return true;
    default:require(false,"oracle depth function explicitly supported"); return false;
    }
}
std::pair<V4,float> oracle(const std::vector<Fixture>& fixtures,unsigned x,unsigned y,const V4& background,
    bool occluder=false,float exposure=1,const TerrainLightingParameters* lightInput=nullptr,
    const AlphaBlendAtmosphereParameters* fog=nullptr)
{
    V4 dst=background; float z=occluder && x<extent/2?.2f:1.f;
    auto lighting=lightInput?*lightInput:TerrainLightingParameters{}; lighting.preExposure=exposure;
    for(const auto& f:fixtures)
    {
        if(f.state.cullMode==AlphaBlendCullMode::Front) continue;
        const auto tap=sample(f,x,y); V4 src{};
        for(unsigned c=0;c<3;++c) src[c]=linear(tap[c]*(f.vertices[0].color[c]/255.f));
        src[3]=tap[3]*(f.vertices[0].color[3]/255.f);
        if((f.state.fullbright?tap[3]:src[3])<f.state.minimumAlpha) continue;
        const auto& p=f.vertices[0].position;
        const V4 position{{(x+.5f)/8-1,1-(y+.5f)/8,p[2],1}};
        V4 eye{}; for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c) eye[r]+=f.pose.modelView[r*4+c]*position[c];
        float waterDistance=f.state.waterPlane[3]; for(unsigned c=0;c<3;++c) waterDistance+=f.state.waterPlane[c]*eye[c];
        if(f.state.waterSign>0?waterDistance<0:waterDistance>0) continue;
        src=forwardLighting(f,src,eye,lighting,fog);
        const float drawZ=f.pose.modelViewProjection[10]*p[2]+f.pose.modelViewProjection[11];
        if(f.state.depthTest && !depthPass(drawZ,z,f.state.depthFunction)) continue;
        dst=composite(src,dst,f.state);
        if(f.state.depthWrite && f.state.depthTest) z=drawZ;
    }
    return {dst,z};
}
void check(const Image& image,const std::vector<Fixture>& fixtures,const V4& background,
    bool occluder=false,float exposure=1,const TerrainLightingParameters* lightInput=nullptr,
    const AlphaBlendAtmosphereParameters* fog=nullptr)
{
    for(unsigned y: {3u,11u}) for(unsigned x: {3u,6u,10u,13u})
    {
        const auto expected=oracle(fixtures,x,y,background,occluder,exposure,lightInput,fog);
        for(unsigned c=0;c<4;++c) close(image.pixel(x,y)[c],expected.first[c],"native alpha independent GL color/blend oracle");
        close(image.depth[y*extent+x],expected.second,"native alpha independent depth oracle",.000001f);
    }
}
void validation()
{
    auto f=fixture(8401); auto source=f.source(); AlphaBlendSnapshot packet;
    require(packet.capture({1,1,1,1},&source,1)==GrassCheck::Ready,"CPU valid alpha capture");
    const auto ownedVertex=packet.geometry().vertices()[0]; const auto ownedBytes=packet.geometry().textures()[0].mips[0].bytes;
    f.vertices[0].uv={{99,99}}; f.texture.mips[0].bytes.assign(f.texture.mips[0].bytes.size(),0);
    require(packet.geometry().vertices()[0].uv==ownedVertex.uv && packet.geometry().textures()[0].mips[0].bytes==ownedBytes,
        "CPU alpha owns geometry, animation and effective texture content");
    const auto bad=[&](AlphaBlendDrawSource value,const char* message)
    {
        require(packet.capture({1,1,1,1},&value,1)!=GrassCheck::Ready && !packet.ready(),message);
        require(packet.states().empty() && !packet.geometry().ready(),"invalid alpha capture clears atomically");
    };
    source.state.minimumAlpha=std::numeric_limits<float>::quiet_NaN(); bad(source,"CPU NaN alpha cutoff rejected");
    source=f.source(); source.state.waterPlane[1]=std::numeric_limits<float>::infinity(); bad(source,"CPU nonfinite water plane rejected");
    source=f.source(); source.state.blendSource=0xDEAD; bad(source,"CPU unsupported GL blend rejected");
    source=f.source(); source.state.depthFunction=0xDEAD; bad(source,"CPU unsupported GL depth function rejected");
    source=f.source(); source.state.cullMode=static_cast<AlphaBlendCullMode>(99); bad(source,"CPU unknown culling rejected");
    source=f.source(); source.state.textureSwizzle[0]=99; bad(source,"CPU invalid swizzle rejected");
    source=f.source(); source.geometry.skinned=true; bad(source,"CPU bounded static alpha refuses borrowed skin semantics");
    source=f.source(); source.geometry.textureMatrix[3]=std::numeric_limits<float>::quiet_NaN(); bad(source,"CPU invalid animation rejected");
    source=f.source(); source.geometry.indexCount=5; bad(source,"CPU split triangle index count rejected");
    source=f.source(); source.geometry.resource=0; bad(source,"CPU invalid geometry identity rejected");
    require(packet.capture({0,1,1,1},&source,1)!=GrassCheck::Ready && !packet.ready(),"CPU invalid frame identity rejected");
    f=fixture(8401); source=f.source(); std::vector<AlphaBlendDrawSource> boundary(GrassSnapshot::maxDraws,source);
    for(std::size_t n=0;n<boundary.size();++n) boundary[n].geometry.resource=8501+n;
    require(packet.capture({1,1,1,1},boundary.data(),boundary.size())==GrassCheck::Ready &&
        packet.states().size()==boundary.size(),"CPU exact bounded draw capacity retains every draw");
    boundary.push_back(source);
    require(packet.capture({1,1,1,1},boundary.data(),boundary.size())==GrassCheck::Limit && !packet.ready(),"CPU draw overflow rejects atomically");
    std::cout<<"[PASS] Alpha blend CPU: owned inputs, exact draw capacity, invalid animation/state/indices and atomic failure"<<std::endl;
}
void overlapAndAnimation(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const V4 background{{.125f,.25f,.375f,.75f}};
    std::vector<Fixture> draws{fixture(8601,.6f),fixture(8602,.4f)};
    draws[0].animation[3]=.5f;
    for(auto& v:draws[1].vertices) v.color={{255,204,102,192}};
    draws[1].animation[7]=.5f;
    const auto animated=render(device,queue,draws,background,true,true,1.5f);
    check(animated,draws,background,true,1.5f);
    auto reversed=draws; std::reverse(reversed.begin(),reversed.end());
    const auto wrongOrder=render(device,queue,reversed,background,true);
    check(wrongOrder,reversed,background,true);
    const auto correctOrder=render(device,queue,draws,background,true);
    float orderDifference=0; for(unsigned c=0;c<3;++c) orderDifference+=std::fabs(correctOrder.pixel(13,3)[c]-wrongOrder.pixel(13,3)[c]);
    require(orderDifference>.01f,"GPU reversed order negative control changes alpha overlap");
    auto still=draws; still[0].animation[3]=still[1].animation[7]=0;
    const auto identity=render(device,queue,still,background,true);
    check(identity,still,background,true);
    float uvDifference=0; for(unsigned c=0;c<3;++c) uvDifference+=std::fabs(identity.pixel(13,3)[c]-correctOrder.pixel(13,3)[c]);
    require(uvDifference>.02f,"GPU animation identity negative control changes atlas phase");
    std::cout<<"[PASS] Alpha blend GPU: ordered overlapping animated textures, native opaque depth, vertex alpha, exposure and destroyed caller ownership"<<std::endl;
}
void cutoffs(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const V4 background{{.125f,.25f,.375f,.75f}};
    auto f=fixture(8701); constant(f,{{.8f,.4f,.6f,.5f}});
    for(auto& v:f.vertices) v.color={{255,255,255,0}};
    f.state.minimumAlpha=.5f; f.state.blendEnabled=false;
    auto retained=render(device,queue,{f},background); check(retained,{f},background);
    require(retained.pixel(13,3)[0]>.5f && retained.pixel(13,3)[3]==0,"fullbright cutoff uses texture alpha despite zero vertex alpha");
    f.state.fullbright=false;
    auto simple=render(device,queue,{f},background); check(simple,{f},background);
    require(simple.pixel(13,3)==background,"SIMPLE cutoff uses texture times vertex alpha");
    f.state.fullbright=true; f.state.minimumAlpha=std::nextafter(.5f,1.f);
    auto above=render(device,queue,{f},background); check(above,{f},background);
    require(above.pixel(13,3)==background,"strict less-than rejects next representable value above texture cutoff");
    f.state.minimumAlpha=.25f; f.state.fullbright=false;
    for(auto& v:f.vertices) v.color[3]=255;
    constant(f,{{.8f,.4f,.6f,.25f}});
    auto equal=render(device,queue,{f},background); check(equal,{f},background);
    require(equal.pixel(13,3)[0]>.5f,"SIMPLE exact cutoff equality retains fragment");
    f.state.minimumAlpha=std::nextafter(.25f,1.f);
    auto failed=render(device,queue,{f},background); check(failed,{f},background);
    require(failed.pixel(13,3)==background,"SIMPLE next representable cutoff rejects equality pixel");
    std::cout<<"[PASS] Alpha blend GPU: fullbright texture-only cutoff, SIMPLE combined cutoff and exact equality/nextafter boundaries"<<std::endl;
}
void depthWaterCull(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const V4 background{{.125f,.25f,.375f,.75f}};
    auto a=fixture(8801,.3f),b=fixture(8802,.5f);
    constant(a,{{.8f,.2f,.1f,.75f}}); constant(b,{{.1f,.7f,.4f,.5f}});
    a.state.blendEnabled=b.state.blendEnabled=false;
    a.state.depthWrite=false;
    auto post=render(device,queue,{a,b},background); check(post,{a,b},background);
    a.state.depthWrite=true;
    auto pre=render(device,queue,{a,b},background); check(pre,{a,b},background);
    require(std::fabs(post.pixel(13,3)[0]-pre.pixel(13,3)[0])>.2f && pre.depth[3*extent+13]==.3f,
        "depth pre-pass occludes later alpha whereas post-pass preserves prior native depth");
    for(std::uint32_t fn: {0x0200u,0x0201u,0x0202u,0x0203u,0x0204u,0x0205u,0x0206u,0x0207u})
    {
        b.state.depthFunction=fn; auto image=render(device,queue,{a,b},background); check(image,{a,b},background);
    }
    a.state.depthWrite=false; a.state.waterPlane={{1,0,0,-.125f}};
    for(float sign: {1.f,-1.f})
    {
        a.state.waterSign=sign; auto image=render(device,queue,{a},background); check(image,{a},background);
        const auto left=image.pixel(3,3),right=image.pixel(13,3);
        require(sign>0?(left==background && right!=background):(left!=background && right==background),
            "water clipping sign selects actual eye-space side of plane");
    }
    a.state.waterPlane={{1,0,0,0}}; a.pose.modelView[3]=2;
    a.state.waterSign=1;
    auto translated=render(device,queue,{a},background); check(translated,{a},background);
    require(translated.pixel(3,3)!=background,"water clipping uses owned modelview eye-space translation");
    a.state.waterPlane={{0,0,0,0}};
    for(auto mode:{AlphaBlendCullMode::None,AlphaBlendCullMode::Back,AlphaBlendCullMode::Front})
    {
        a.state.cullMode=mode; auto image=render(device,queue,{a},background); check(image,{a},background);
    }
    std::cout<<"[PASS] Alpha blend GPU: native depth writes/comparisons, eye-space water plane and waterSign, captured culling"<<std::endl;
}
void blendAndFormat(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const V4 background{{.125f,.25f,.375f,.75f}};
    auto f=fixture(8901); constant(f,{{.7f,.3f,.6f,.625f}});
    for(auto& v:f.vertices) v.color={{255,204,153,192}};
    const std::array<std::pair<std::uint32_t,std::uint32_t>,10> blends{{
        {0,1},{1,0},{1,1},{0x0302,0x0303},{0x0300,0x0301},{0x0306,0x0307},
        {0x0304,0x0305},{0x0308,1},{0x0303,0x0302},{0x0305,0x0304}}};
    for(const auto& factors:blends)
    {
        f.state.blendSource=factors.first; f.state.blendDestination=factors.second;
        f.state.alphaBlendSource=1; f.state.alphaBlendDestination=0x0303;
        const auto image=render(device,queue,{f},background); check(image,{f},background);
    }
    for(std::uint32_t equation: {0x8006u,0x8007u,0x8008u,0x800Au,0x800Bu})
    {
        f.state.blendSource=0x0302; f.state.blendDestination=0x0303;
        f.state.alphaBlendSource=0x0300; f.state.alphaBlendDestination=0x0306;
        f.state.blendEquationRgb=equation; f.state.blendEquationAlpha=equation;
        const auto image=render(device,queue,{f},background); check(image,{f},background);
    }
    f.state.blendEnabled=false; f.state.textureSwizzle={{6405,6403,1,6406}};
    auto swizzle=render(device,queue,{f},background); check(swizzle,{f},background);
    f.state.textureSwizzle={{6403,6404,6405,6406}};
    f.texture.format=SkyTextureFormat::SRGBA8;
    f.texture.mips={{1,1,{153,204,102,192}}}; f.texture.revision=skyTextureContentRevision(f.texture);
    auto srgb=render(device,queue,{f},background); check(srgb,{f},background);
    const float once=linear((153.f/255)*(f.vertices[0].color[0]/255.f));
    require(std::fabs(srgb.pixel(13,3)[0]-once)>.05f,"SRGBA8 oracle detects omitted hardware transfer before stock shader transfer");
    f.texture.format=SkyTextureFormat::LinearRGBA8; f.texture.revision=skyTextureContentRevision(f.texture);
    auto unorm=render(device,queue,{f},background); check(unorm,{f},background);
    std::cout<<"[PASS] Alpha blend GPU: GL factor families and ADD/MIN/MAX/SUBTRACT equations, separate alpha factors, swizzle and effective linear/sRGB texture formats"<<std::endl;
}
void coloredLightingAndFog(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const V4 background{{.125f,.25f,.375f,.75f}};
    auto f=fixture(9001); f.state.fullbright=false; f.state.blendEnabled=false;
    for(auto& v:f.vertices) v.normal={{.3f,.4f,.8660254f}};
    f.pose.normalTransform[0]=.8f; f.pose.normalTransform[5]=1.3f; f.pose.normalTransform[10]=.6f;
    f.pose.modelView[3]=.3f; f.pose.modelView[11]=2;
    f.animation={{.75f,.4f,0,.1f,-.3f,.8f,0,.2f,0,0,1,0,0,0,0,1}};
    TerrainLightingParameters lighting; lighting.lightDirection={{.6f,0,.8f}};
    lighting.sunlight={{.8f,.55f,.3f}}; lighting.ambient={{.3f,.2f,.1f}};
    lighting.lightNorm={{.2f,.8f,.4f}}; lighting.blueDensity={{.2f,.3f,.4f}};
    lighting.hazeDensity=.1f; lighting.densityMultiplier=.13f; lighting.maxY=4;
    lighting.skyAmbientScale=1.2f; lighting.skySunlightScale=.7f; lighting.cloudShadow=.35f;
    for(float classic: {0.f,1.f})
    {
        lighting.classicMode=classic;
        const auto image=render(device,queue,{f},background,false,true,1.7f,&lighting);
        check(image,{f},background,false,1.7f,&lighting);
    }
    AlphaBlendAtmosphereParameters fog; fog.blueHorizon={{.2f,.35f,.5f}};
    fog.hazeHorizon=.3f; fog.distanceMultiplier=8; fog.glow={{.8f,0,-.5f}};
    fog.sunMoonGlowFactor=.75f; fog.skyHdrScale=1.3f;
    fog.waterFogColor={{.1f,.3f,.5f,.7f}}; fog.waterFogDensity=4; fog.waterFogKS=.8f;
    lighting.classicMode=0; f.state.waterPlane={{0,0,1,1}}; f.state.waterSign=1;
    for(bool fullbright: {false,true})
    {
        f.state.fullbright=fullbright;
        const auto sky=render(device,queue,{f},background,false,true,1.7f,&lighting,&fog);
        check(sky,{f},background,false,1.7f,&lighting,&fog);
        const auto clear=render(device,queue,{f},background,false,false,1.7f,&lighting);
        float difference=0; for(unsigned c=0;c<3;++c) difference+=std::fabs(sky.pixel(13,3)[c]-clear.pixel(13,3)[c]);
        require(difference>.01f,"captured sky fog negative control changes forward-alpha lighting");
        f.state.waterPlane={{0,0,1,-4}}; f.state.waterSign=-1;
        const auto water=render(device,queue,{f},background,false,true,1.7f,&lighting,&fog);
        check(water,{f},background,false,1.7f,&lighting,&fog);
        auto clearFog=fog; clearFog.waterFogDensity=0;
        const auto zeroWater=render(device,queue,{f},background,false,false,1.7f,&lighting,&clearFog);
        check(zeroWater,{f},background,false,1.7f,&lighting,&clearFog);
        difference=0; for(unsigned c=0;c<3;++c) difference+=std::fabs(water.pixel(13,3)[c]-zeroWater.pixel(13,3)[c]);
        require(difference>.01f,"water density negative control changes underwater forward-alpha fog");
        f.state.waterPlane={{0,0,1,1}}; f.state.waterSign=1;
    }
    std::cout<<"[PASS] Alpha blend GPU: independently transformed normals, colored classic/nonclassic SIMPLE lighting, affine UV animation, sky/water fog and destroyed fog inputs"<<std::endl;
}
void resolvedWaterCopy(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    // WaterRenderer has already mixed refraction/surface color using its fade.
    // Composer receives that resolved HDR RGB. Its alpha marks coverage and
    // must not apply the same fade to RGB again, even for very small coverage.
    const V4 background{{.0625f,.125f,.1875f,.875f}};
    const V4 refraction{{1.25f,.75f,.5f,0}},surface{{.25f,1.5f,3,0}};
    const std::array<float,8> fades{{0,0,.25f,.5f,1,.25f,.5f,.5f}};
    const std::array<float,8> coverage{{0,1,1,1,1,.25f,.5f,1.f/65536}};
    std::array<V4,8> resolved{};
    Target water,destination; water.create(device); destination.create(device);
    CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),
        "resolved water copy command context begin");
    water.clear(commands.list(),{{0,0,0,0}},false);
    destination.clear(commands.list(),background,false);
    for(unsigned n=0;n<resolved.size();++n)
    {
        for(unsigned c=0;c<3;++c)
            resolved[n][c]=refraction[c]*(1-fades[n])+surface[c]*fades[n];
        resolved[n][3]=coverage[n];
        const D3D12_RECT stripe={static_cast<LONG>(n*2),0,static_cast<LONG>((n+1)*2),extent};
        commands.list()->ClearRenderTargetView(water.rtv->GetCPUDescriptorHandleForHeapStart(),
            resolved[n].data(),1,&stripe);
    }
    water.forReadback(commands.list());
    WaterSceneComposer composer;
    require(SUCCEEDED(composer.create(device)) &&
        SUCCEEDED(composer.record(commands.list(),water.color.Get(),destination.color.Get(),extent,extent)),
        "resolved water coverage copies owned native HDR RGB");
    require(composer.recorded() &&
        FAILED(composer.record(commands.list(),water.color.Get(),destination.color.Get(),extent,extent)),
        "resolved water composer refuses recording twice");
    destination.forReadback(commands.list()); CloudReadback rgb,depth,source;
    require(SUCCEEDED(rgb.create(device,destination.color.Get(),extent,extent)) &&
        SUCCEEDED(rgb.record(commands.list(),destination.color.Get())) &&
        SUCCEEDED(depth.create(device,destination.depth.Get(),extent,extent)) &&
        SUCCEEDED(depth.record(commands.list(),destination.depth.Get())) &&
        SUCCEEDED(source.create(device,water.color.Get(),extent,extent)) &&
        SUCCEEDED(source.record(commands.list(),water.color.Get())),
        "resolved water copy color/source/native depth readbacks");
    require(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),
        "resolved water source and composer live through consumer retirement");
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x)
    {
        const auto n=x/2; const auto expected=coverage[n]>0?resolved[n]:background;
        V4 pixel{},waterPixel{}; float z=0;
        require(SUCCEEDED(rgb.copyRgbaPixel(x,y,pixel)) &&
            SUCCEEDED(source.copyRgbaPixel(x,y,waterPixel)) &&
            SUCCEEDED(depth.copyR32fPixel(x,y,z)),"resolved water sampled native resources");
        for(unsigned c=0;c<4;++c)
        {
            close(pixel[c],expected[c],"resolved water fades encoded once, coverage masks HDR copy");
            close(waterPixel[c],resolved[n][c],"resolved water source unchanged by composer");
        }
        require(pixel[3]==expected[3],"resolved water preserves exact half-float positive/zero coverage");
        close(z,1,"resolved water color copy leaves existing native depth untouched",.000001f);
    }
    for(unsigned n:{5u,6u,7u})
    {
        const float oldDoubleWeighted=resolved[n][0]*coverage[n]+background[0]*(1-coverage[n]);
        require(std::fabs(resolved[n][0]-oldDoubleWeighted)>.1f,
            "resolved water oracle detects old second fade weighting including tiny coverage");
    }
    std::cout<<"[PASS] Resolved water GPU: once-encoded 0/.25/.5/1 fades, positive coverage copies HDR RGB/alpha, zero coverage retains background, native depth unchanged"<<std::endl;
}
void sceneOrdering(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    // The real Submission -> ResolvedSceneQueue -> CloudSceneRing path. The
    // opaque producer owns a black native quad at .9. A sparse pre-water alpha
    // writes .3 on the left; the post-water .5 quad must still draw on the
    // right. Already-resolved water overwrites only its covered pixels, leaving
    // the zero-coverage strip's pre-alpha color intact. A misplaced alpha stage
    // remains observable in final HDR; CopySceneResolver does no scaling.
    constexpr Id frameNumber=9201;
    auto opaque=fixture(9203,.9f); constant(opaque,{{0,0,0,1}});
    for(auto& v:opaque.vertices) v.color={{255,255,255,255}};
    auto opaqueSource=opaque.source().geometry; GrassSnapshot opaquePacket;
    require(opaquePacket.capture({frameNumber,1,9209,1},&opaqueSource,1)==GrassCheck::Ready,"integrated scene native opaque capture");
    TerrainPipelineConfig opaqueConfig; opaqueConfig.layout=CloudTargetLayout::ViewerHDR;
    GrassRenderer opaqueRenderer; std::string diagnostics;
    require(SUCCEEDED(opaqueRenderer.create(device,queue,opaqueConfig,opaquePacket,&diagnostics,TexturedMeshMode::OpaqueSimple)) &&
        SUCCEEDED(opaqueRenderer.record(opaquePacket,view({opaque}))),"integrated scene native opaque renderer");
    TerrainOutputSnapshot opaqueOutput;
    require(SUCCEEDED(opaqueRenderer.snapshot(opaqueOutput)) && SUCCEEDED(opaqueRenderer.submit()) &&
        SUCCEEDED(opaqueRenderer.wait(30000)),"integrated native opaque G-buffer producer retirement");
    Frame frame; frame.number=frameNumber; frame.reset=Reset::FirstFrame; frame.preExposure=1;
    TerrainSceneFrameOwner opaqueOwner; TerrainSceneInput opaqueInput;
    require(opaqueOwner.adopt(std::move(opaqueOutput),frame,{extent,extent},opaqueInput,Opaque),"integrated opaque scene owns exact frame and native depth");
    CloudCommandContext preparation;
    require(SUCCEEDED(preparation.create(device,queue)) && SUCCEEDED(preparation.begin()),"integrated scene preparation commands");
    TerrainDeferredSceneFrame deferred; TerrainLightingDiagnosticFrame lit;
    TerrainLightingParameters parameters;
    require(SUCCEEDED(deferred.record(device,preparation.list(),opaqueInput)) &&
        SUCCEEDED(lit.record(device,preparation.list(),deferred,parameters,&diagnostics)),"integrated opaque deferred lighting");
    TerrainLitSceneInput litInput; LitSceneLayerSet geometry;
    require(litInput.bind(lit,deferred) && geometry.add(litInput) && geometry.coverage()==Opaque,
        "integrated opaque layer admits no invented alpha coverage");
    std::array<Target,4> skyTargets;
    std::array<ID3D12Resource*,4> skyPlanes{};
    for(unsigned n=0;n<skyTargets.size();++n)
    {
        skyTargets[n].create(device); skyTargets[n].clear(preparation.list(),{{0,0,0,0}},false);
        skyTargets[n].forReadback(preparation.list()); skyPlanes[n]=skyTargets[n].color.Get();
    }
    CloudOutputSnapshot sky;
    require(SUCCEEDED(sky.create(device,skyPlanes.data(),static_cast<unsigned>(skyPlanes.size()))) &&
        SUCCEEDED(sky.record(preparation.list(),skyPlanes.data(),static_cast<unsigned>(skyPlanes.size()))),"integrated owned zero sky snapshot");
    SpecialSceneInput special(frame,{extent,extent});
    require(special.add(SpecialSourceKind::SkyHaze,sky,frame.number,{extent,extent}),"integrated typed native sky input");
    const V4 waterColor{{.25f,.5f,.75f,.5f}};
    Target water; water.create(device); water.clear(preparation.list(),waterColor,false);
    const V4 uncoveredWater{{1,.125f,.25f,0}};
    const D3D12_RECT waterHole={0,0,extent/4,extent};
    preparation.list()->ClearRenderTargetView(water.rtv->GetCPUDescriptorHandleForHeapStart(),
        uncoveredWater.data(),1,&waterHole);
    water.forReadback(preparation.list());
    require(SUCCEEDED(preparation.submit()) && SUCCEEDED(preparation.wait(30000)),"integrated geometry/sky/water native source retirement");
    auto before=fixture(9221,.3f),after=fixture(9227,.5f);
    for(auto* f:{&before,&after}) for(auto& v:f->vertices) v.color={{255,255,255,255}};
    before.state.depthWrite=true; before.state.minimumAlpha=.01f;
    const std::array<V4,2> sparse{{{{1,.3f,0,.75f}},{{1,.3f,0,0}}}};
    before.texture.mips={{2,1,std::vector<std::uint8_t>(sizeof(sparse))}};
    std::memcpy(before.texture.mips[0].bytes.data(),sparse.data(),sizeof(sparse));
    before.texture.revision=skyTextureContentRevision(before.texture);
    constant(after,{{0,.3f,1,.5f}}); after.state.depthWrite=false;
    AlphaBlendSceneRecorder preAlpha,postAlpha;
    const auto prePacket=snapshot({before},frameNumber),postPacket=snapshot({after},frameNumber);
    require(SUCCEEDED(preAlpha.create(device,prePacket,view({before}),parameters,&diagnostics)) &&
        SUCCEEDED(postAlpha.create(device,postPacket,view({after}),parameters,&diagnostics)),"integrated owned pre/post alpha generations");
    Submission timeline; CopySceneResolver resolver; ResolvedSceneQueue sceneQueue;
    const Config config={{extent,extent},{extent,extent}};
    require(SUCCEEDED(timeline.create(device,queue)) && SUCCEEDED(sceneQueue.create(device,timeline,resolver,config,1)),
        "integrated resolved scene queue uses one native submission timeline");
    ResolvedSceneSubmission ticket;
    require(sceneQueue.begin(special,geometry,ticket,false,water.color.Get(),nullptr,&preAlpha,&preAlpha)==E_INVALIDARG &&
        !preAlpha.recorded() && !sceneQueue.poisoned() && sceneQueue.inFlight()==0,
        "integrated aliasing pre/post alpha owner rejects before any scene/native recording");
    Com<IDXGIFactory4> factory; Com<IDXGIAdapter> warp; Com<ID3D12Device> alternateDevice;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp))) &&
        SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&alternateDevice))),
        "integrated device mismatch control owns distinct WARP device without rendering it");
    require(preAlpha.matchesDevice(device) && !preAlpha.matchesDevice(nullptr) && !preAlpha.matchesDevice(alternateDevice.Get()),
        "integrated alpha generation uses canonical device identity");
    AlphaBlendSceneRecorder wrongDevice;
    require(SUCCEEDED(wrongDevice.create(alternateDevice.Get(),postPacket,view({after}),parameters,&diagnostics)),
        "integrated device mismatch control owns valid alternate-device resources");
    require(sceneQueue.begin(special,geometry,ticket,false,water.color.Get(),nullptr,&preAlpha,&wrongDevice)==E_INVALIDARG &&
        !preAlpha.recorded() && !wrongDevice.recorded() && !sceneQueue.poisoned() && sceneQueue.inFlight()==0,
        "integrated wrong-device alpha rejects before native scene state mutation");
    require(SUCCEEDED(sceneQueue.begin(special,geometry,ticket,false,water.color.Get(),nullptr,&preAlpha,&postAlpha)),
        "integrated native opaque then pre-alpha then water then post-alpha recording");
    require(ticket.typed && ticket.coverage==(Sky|Opaque|Water|Alpha) && preAlpha.recorded() && postAlpha.recorded(),
        "integrated typed admission preserves exact Sky|Opaque|Water|Alpha coverage");
    ResolvedSceneRecording recording;
    require(SUCCEEDED(sceneQueue.recording(ticket,recording)) && recording.valid(),"integrated whole-frame resolved resources available");
    D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={recording.depth,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE};
    recording.commands->ResourceBarrier(1,&barrier);
    CloudReadback rgb,depth;
    require(SUCCEEDED(rgb.create(device,recording.finalColor,extent,extent)) &&
        SUCCEEDED(rgb.record(recording.commands,recording.finalColor)) &&
        SUCCEEDED(depth.create(device,recording.depth,extent,extent)) &&
        SUCCEEDED(depth.record(recording.commands,recording.depth)),"integrated resolved HDR/native depth readback");
    std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);
    recording.commands->ResourceBarrier(1,&barrier);
    require(SUCCEEDED(sceneQueue.submit(ticket)) && SUCCEEDED(sceneQueue.wait(ticket,30000)),"integrated final consumer retirement");
    for(unsigned y:{3u,11u}) for(unsigned x:{3u,6u,13u})
    {
        V4 expected{{0,0,0,1}}; float z=.9f;
        auto tap=sample(before,x,y); V4 preSource{};
        for(unsigned c=0;c<3;++c) preSource[c]=linear(tap[c]); preSource[3]=tap[3];
        if(tap[3]>=before.state.minimumAlpha) { expected=composite(preSource,expected,before.state); z=.3f; }
        if(x>=extent/4) expected=waterColor;
        if(.5f<=z)
        {
            tap=sample(after,x,y); V4 source{};
            for(unsigned c=0;c<3;++c) source[c]=linear(tap[c]); source[3]=tap[3];
            expected=composite(source,expected,after.state);
        }
        V4 pixel{}; float actualDepth=0;
        require(SUCCEEDED(rgb.copyRgbaPixel(x,y,pixel)) && SUCCEEDED(depth.copyR32fPixel(x,y,actualDepth)),"integrated sampled final HDR/native depth");
        for(unsigned c=0;c<4;++c) close(pixel[c],expected[c],"integrated pre-alpha -> water -> post-alpha -> resolve ordering");
        close(actualDepth,z,"integrated pre alpha depth write and post alpha no-write",.000001f);
    }
    const V4 preSource{{1,linear(.3f),0,.75f}};
    const auto correct=waterColor;
    const auto incorrect=composite(preSource,waterColor,before.state);
    require(std::fabs(correct[0]-incorrect[0])>.1f,"integrated oracle detects alpha placed on wrong side of water");
    require(SUCCEEDED(sceneQueue.release(ticket)) && sceneQueue.inFlight()==0,"integrated admission released after all consumers");
    std::cout<<"[PASS] Alpha blend integrated ResolvedSceneQueue/CloudSceneRing: native opaque -> sparse depth-writing pre alpha -> water -> depth-tested post alpha -> resolve, exact typed Alpha coverage"<<std::endl;
}
}
int main()
{
    firedodo_alpha_capture_test::run(); validation(); Com<ID3D12Debug> debug;
    require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"alpha D3D12 debug layer required");
    debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"alpha DXGI factory");
    for(UINT n=0;factory->EnumAdapterByGpuPreference(n,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
        IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++n)
    {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc);
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) &&
            SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    require(device!=nullptr,"alpha hardware D3D12 device required");
    Com<ID3D12InfoQueue> messages; require(SUCCEEDED(device.As(&messages)),"alpha debug message queue");
    D3D12_COMMAND_QUEUE_DESC qd={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue))),"alpha direct queue");
    overlapAndAnimation(device.Get(),queue.Get()); cutoffs(device.Get(),queue.Get());
    depthWaterCull(device.Get(),queue.Get()); blendAndFormat(device.Get(),queue.Get());
    coloredLightingAndFog(device.Get(),queue.Get());
    resolvedWaterCopy(device.Get(),queue.Get());
    sceneOrdering(device.Get(),queue.Get());
    for(UINT64 n=0;n<messages->GetNumStoredMessages();++n)
    {
        SIZE_T bytes=0; messages->GetMessage(n,nullptr,&bytes); std::vector<unsigned char> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        require(SUCCEEDED(messages->GetMessage(n,message,&bytes)),"alpha D3D12 diagnostic read");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION)
        { std::cerr<<message->pDescription<<std::endl; require(false,"alpha D3D12 debug layer error/corruption"); }
    }
    std::cout<<"[PASS] Native alpha blend D3D12 debug layer: no errors/corruption"<<std::endl;
}
