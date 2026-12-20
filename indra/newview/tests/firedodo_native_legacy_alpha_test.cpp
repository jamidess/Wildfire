// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include <windows.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <cstdlib>
#include <iostream>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>
#include "../firedodo_native_legacy_alpha_scene.h"
#include "../firedodo_native_alpha_blend_scene.h"
#include "../firedodo_native_ordered_alpha_scene.h"
#include "../firedodo_native_cloud_commands.h"
#include "../firedodo_native_cloud_readback.h"
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
using V4=std::array<float,4>;
constexpr unsigned extent=16;
static void require(bool value,const char* message) {
    if(!value) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
static void close(float value,float expected,const char* message,float tolerance=.002f) {
    if(!std::isfinite(value) || std::abs(value-expected)>tolerance) {
        std::cerr<<message<<" actual="<<value<<" expected="<<expected<<std::endl; require(false,message);
    }
}
static float linear(float value) {
    return value<=.04045f?value/12.92f:std::pow((value+.055f)/1.055f,2.4f);
}
static GrassDrawMatrices matrices() {
    GrassDrawMatrices value;
    for(unsigned d=0;d<4;++d) value.modelViewProjection[d*5]=value.modelView[d*5]=1;
    for(unsigned d=0;d<3;++d) value.normalTransform[d*5]=1;
    value.modelView[11]=-1.5f; return value;
}
static SkyTextureSnapshot texture(Id id,std::initializer_list<V4> pixels,unsigned width=1,unsigned height=1) {
    SkyTextureSnapshot result; result.resource=id; result.revision=1; result.role=SkyTextureRole::Environment;
    result.format=SkyTextureFormat::LinearRGBA32F; result.filter=SkyTextureFilter::Point;
    result.u=result.v=SkyTextureWrap::Repeat;
    SkyTextureMip mip; mip.width=width; mip.height=height; mip.bytes.resize(pixels.size()*16);
    std::memcpy(mip.bytes.data(),pixels.begin(),mip.bytes.size()); result.mips.push_back(std::move(mip));
    result.revision=skyTextureContentRevision(result); return result;
}
struct Fixture {
    std::array<LegacyMaterialVertex,4> vertices{};
    std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    std::array<SkyTextureSnapshot,3> textures;
    LegacyAlphaMaterial material;
    AlphaBlendDrawState state;
    GrassDrawMatrices pose=matrices();
    bool skinned=false;
    bool hasLights=false;
    LegacyAlphaLights lights;
    std::array<float,16> animation{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    Fixture() {
        const std::array<std::array<float,3>,4> positions{{{{-1,-1,.5f}},{{-1,1,.5f}},{{1,-1,.5f}},{{1,1,.5f}}}};
        for(unsigned index=0;index<4;++index) {
            vertices[index].position=positions[index]; vertices[index].normal={0,0,1};
            vertices[index].tangent={1,0,0,1}; vertices[index].color={255,255,255,255};
            vertices[index].uv={{{.1f,.1f},{.6f,.1f},{.1f,.6f}}}; vertices[index].weights={.999f,0,0,0};
        }
        textures[0]=texture(501,{{.8f,.4f,.2f,.5f}}); textures[1]=texture(502,{{.5f,.5f,1,1}});
        textures[2]=texture(503,{{1,1,1,1}}); material.emissiveBrightness=1;
        state.minimumAlpha=.99f; state.cullMode=AlphaBlendCullMode::None;
        state.blendEnabled=false; state.depthWrite=true;
    }
    LegacyAlphaDrawSource source(Id id) const {
        LegacyAlphaDrawSource value; value.resource=id; value.revision=1;
        value.vertices=vertices.data(); value.vertexCount=vertices.size(); value.indices=indices.data(); value.indexCount=indices.size();
        value.textureMatrix=animation; value.material=material; value.skinned=skinned; value.state=state;
        value.hasLights=hasLights; value.lights=lights;
        for(unsigned role=0;role<3;++role) value.textures[role]=&textures[role]; return value;
    }
};

static LegacyAlphaSnapshot snapshot(const std::vector<Fixture>& inputs) {
    std::vector<LegacyAlphaDrawSource> sources;
    for(std::size_t index=0;index<inputs.size();++index) sources.push_back(inputs[index].source(511+index));
    LegacyAlphaSnapshot result;
    require(result.capture({801,1,521,1},sources.data(),sources.size())==GrassCheck::Ready,"owned forward BLEND snapshot"); return result;
}
static GrassFrameView view(const std::vector<Fixture>& inputs) {
    GrassFrameView result; result.width=result.height=extent;
    for(const auto& input:inputs) result.matrices.push_back(input.pose); return result;
}
static TerrainPbrLightingSnapshot probeLighting(bool probes=true) {
    TerrainPbrLightingSnapshot result; result.frame=801; result.probesEnabled=probes;
    result.brdf=texture(531,{{0,0,0,1}});
    result.legacyLightFunc=texture(532,{{1,0,0,1}});
    result.legacyLightFunc.u=result.legacyLightFunc.v=SkyTextureWrap::Clamp; result.legacyLightFunc.lastMip=0;
    for(unsigned role=0;role<2;++role) {
        WaterProbeMip mip; mip.width=mip.height=1; mip.rgba.resize(24);
        for(unsigned face=0;face<6;++face) {
            mip.rgba[face*4]=role==0?.75f:0; mip.rgba[face*4+1]=role==0?.5f:0;
            mip.rgba[face*4+2]=role==0?.25f:0; mip.rgba[face*4+3]=1;
        }
        auto& cube=role==0?result.radiance:result.irradiance;
        require(cube.capture(801,1,533+role,1,{mip})==WaterProbeCheck::Ready,"owned default lighting cube");
    }
    require(result.validFor(801) && result.hasLegacyLightFunc(),"default probes and exact lightFunc"); return result;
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
struct Image {
    std::array<V4,extent*extent> pixels{};
    std::array<float,extent*extent> depth{};
    const V4& pixel(unsigned x=8,unsigned y=8) const { return pixels[y*extent+x]; }
};
static Image readback(ID3D12Device* device,Target& target,CloudCommandContext& commands) {
    target.forReadback(commands.list()); CloudReadback rgb,depth;
    require(SUCCEEDED(rgb.create(device,target.color.Get(),extent,extent)) &&
        SUCCEEDED(rgb.record(commands.list(),target.color.Get())) &&
        SUCCEEDED(depth.create(device,target.depth.Get(),extent,extent)) &&
        SUCCEEDED(depth.record(commands.list(),target.depth.Get())),"owned HDR and depth readback");
    require(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"consumer fence before resource release");
    Image result;
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x)
        require(SUCCEEDED(rgb.copyRgbaPixel(x,y,result.pixels[y*extent+x])) &&
            SUCCEEDED(depth.copyR32fPixel(x,y,result.depth[y*extent+x])),"decode native pixels");
    return result;
}
static Image render(ID3D12Device* device,ID3D12CommandQueue* queue,std::vector<Fixture> inputs,
    const TerrainLightingParameters& lighting=TerrainLightingParameters{},
    const TerrainPbrLightingSnapshot* pbrInput=nullptr,const LegacyAlphaLights* lightsInput=nullptr,
    const AlphaBlendAtmosphereParameters* fogInput=nullptr,bool occluder=false) {
    auto packet=snapshot(inputs); auto camera=view(inputs);
    auto pbr=pbrInput?*pbrInput:TerrainPbrLightingSnapshot{};
    auto lights=lightsInput?*lightsInput:LegacyAlphaLights{};
    auto fog=fogInput?*fogInput:AlphaBlendAtmosphereParameters{};
    LegacyAlphaSceneRecorder recorder; std::string diagnostic;
    const auto hr=recorder.create(device,packet,camera,lighting,&diagnostic,
        fogInput?&fog:nullptr,pbrInput?&pbr:nullptr,lightsInput?&lights:nullptr);
    if(FAILED(hr)) std::cerr<<"create=0x"<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr) && recorder.ready() && !recorder.recorded(),"forward material recorder admission");
    // Every successful render tests ownership, including animated vertices,
    // material textures, probe images, light packets, and skin matrices.
    inputs.clear(); inputs.shrink_to_fit(); packet={}; camera={}; pbr={}; lights={}; fog={};
    Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),"native command context");
    target.clear(commands.list(),{0,0,0,0},occluder);
    require(FAILED(recorder.recordRange(commands.list(),target.color.Get(),target.depth.Get(),extent,extent,0,0)) &&
        !recorder.recorded(),"invalid range preserves first valid recording");
    require(SUCCEEDED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"native forward material draw");
    require(FAILED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"draw bank cannot be replayed");
    return readback(device,target,commands);
}
static TerrainLightingParameters directLighting() {
    TerrainLightingParameters result; result.lightDirection={0,0,1}; result.lightNorm={0,1,0};
    result.sunlight={1,1,1}; result.ambient={0,0,0}; result.preExposure=1;
    result.classicMode=0; result.densityMultiplier=0; return result;
}
static void animatedUvsAndNoCutoff(ID3D12Device* device,ID3D12CommandQueue* queue) {
    Fixture zero; zero.textures[0]=texture(501,{{.8f,.4f,.2f,0}});
    const auto zeroImage=render(device,queue,{zero});
    close(zeroImage.pixel()[0],linear(.8f),"zero-alpha BLEND has RGB and no mask cutoff");
    close(zeroImage.pixel()[3],0,"zero-alpha BLEND alpha"); close(zeroImage.depth[136],.5f,"zero-alpha BLEND writes actual depth");
    Fixture diffuse; diffuse.textures[0]=texture(501,{{1,0,0,.2f},{0,1,0,.7f},{0,0,1,.3f},{1,1,0,.9f}},2,2);
    const auto before=render(device,queue,{diffuse}); diffuse.animation[3]=.5f;
    const auto after=render(device,queue,{diffuse});
    close(before.pixel()[0],1,"diffuse UV role chooses first atlas cell"); close(before.pixel()[1],0,"diffuse role before animation");
    close(after.pixel()[0],0,"diffuse atlas animation switches RGB"); close(after.pixel()[1],1,"diffuse animated cell");
    close(before.pixel()[3],.2f,"diffuse alpha below ignored minimum_alpha"); close(after.pixel()[3],.7f,"diffuse animation preserves alpha");
    Fixture normal; normal.material.emissiveBrightness=0; normal.material.hasNormalMap=true;
    normal.textures[0]=texture(501,{{1,1,1,.5f}});
    normal.textures[1]=texture(502,{{1,.5f,.5f,1},{.5f,.5f,1,1},{1,.5f,.5f,1},{1,.5f,.5f,1}},2,2);
    const auto lighting=directLighting(); const auto up=render(device,queue,{normal},lighting);
    normal.animation[3]=.5f; const auto tangent=render(device,queue,{normal},lighting);
    close(up.pixel()[0],1,"independent UV1 chooses up-facing normal");
    close(tangent.pixel()[0],0,"animated independent normal UV wraps to tangent normal");
    close(up.pixel()[3],.5f,"normal animation leaves diffuse alpha");
    auto pbr=probeLighting(); Fixture spec; spec.material.emissiveBrightness=0;
    spec.material.hasSpecularMap=true; spec.material.envIntensity=.8f;
    spec.textures[0]=texture(501,{{.1f,.1f,.1f,.1f}});
    spec.textures[2]=texture(503,{{0,0,0,.1f},{0,0,0,.2f},{0,0,0,.5f},{0,0,0,.9f}},2,2);
    for(auto& vertex:spec.vertices) vertex.color[3]=128;
    auto dark=directLighting(); dark.sunlight={0,0,0};
    const auto specBefore=render(device,queue,{spec},dark,&pbr);
    spec.animation[3]=.5f; const auto specAfter=render(device,queue,{spec},dark,&pbr);
    close(specBefore.pixel()[3],.75f*.8f*.5f*(128.f/255),"independent UV2 alpha scales environment glare");
    close(specAfter.pixel()[3],.75f*.8f*.9f*(128.f/255),"specular UV animation changes glare-derived alpha");
    std::cout<<"[PASS] Native legacy BLEND: no cutoff and three independent animated UV roles"<<std::endl;
}
static LegacyAlphaLights pointLight(float strength=1) {
    LegacyAlphaLights lights; lights.position[1]={0,0,0,1}; lights.attenuation[1]={1,1,1,0};
    lights.diffuse[1]={strength,strength,strength,0}; return lights;
}
static void glareLightingAndOwnedPackets(ID3D12Device* device,ID3D12CommandQueue* queue) {
    auto dark=directLighting(); dark.sunlight={0,0,0}; auto pbr=probeLighting();
    Fixture env; env.material.emissiveBrightness=0; env.material.envIntensity=.8f;
    env.textures[0]=texture(501,{{.1f,.1f,.1f,.1f}});
    for(auto& vertex:env.vertices) vertex.color[3]=128;
    for(float emissive:{0.f,.25f,1.f}) {
        env.material.emissiveBrightness=emissive; const auto result=render(device,queue,{env},dark,&pbr);
        close(result.pixel()[3],std::max(.1f,.6f*(1-emissive))*(128.f/255),"max diffuse/glare then vertex alpha");
    }
    pbr=probeLighting(false); auto lights=pointLight(); Fixture local;
    local.material.emissiveBrightness=0; local.material.specularColor={1,1,1,1};
    local.textures[0]=texture(501,{{.2f,.2f,.2f,0}});
    const auto lit=render(device,queue,{local},dark,&pbr,&lights);
    require(lit.pixel()[0]>.1f && lit.pixel()[3]>.5f,"actual local light and legacy lightFunc produce glare and RGB");
    local.material.specularColor[3]=0; const auto noGloss=render(device,queue,{local},dark,&pbr,&lights);
    close(noGloss.pixel()[3],0,"zero gloss removes local glare"); require(noGloss.pixel()[0]>0,"diffuse local light remains");
    local.material.specularColor[3]=1; local.hasLights=true; local.lights={};
    const auto overridden=render(device,queue,{local},dark,&pbr,&lights);
    close(overridden.pixel()[0],0,"owned draw light packet overrides global packet RGB");
    close(overridden.pixel()[3],0,"owned draw light packet overrides global packet glare");
    auto first=local; first.lights=pointLight();
    for(auto& vertex:first.vertices) vertex.position[0]=(vertex.position[0]-1)*.5f;
    for(auto& vertex:local.vertices) vertex.position[0]=(vertex.position[0]+1)*.5f;
    const auto split=render(device,queue,{first,local},dark,&pbr,&lights);
    require(split.pixel(4,8)[0]>.02f && split.pixel(4,8)[3]>0,"first owned per-draw light remains active");
    close(split.pixel(12,8)[0],0,"next sorted draw has distinct owned light RGB");
    close(split.pixel(12,8)[3],0,"next sorted draw has distinct owned glare");
    Fixture mapped; mapped.material.emissiveBrightness=0; mapped.material.specularColor={1,1,1,1};
    mapped.material.hasNormalMap=mapped.material.hasSpecularMap=true;
    mapped.textures[0]=texture(501,{{0,0,0,0}}); mapped.textures[1]=texture(502,{{.5f,.5f,1,1}});
    mapped.textures[2]=texture(503,{{1,0,0,1}});
    const auto red=render(device,queue,{mapped},dark,&pbr,&lights);
    require(red.pixel()[0]>.1f,"active specular map colors local specular reflection");
    close(red.pixel()[1],0,"specular map green zero"); close(red.pixel()[2],0,"specular map blue zero");
    close(red.pixel()[3],std::min(2*red.pixel()[0],1.f),"stock local max-red plus max-channel glare");
    mapped.textures[1]=texture(502,{{.5f,.5f,1,0}}); const auto matte=render(device,queue,{mapped},dark,&pbr,&lights);
    close(matte.pixel()[0],0,"normal-map alpha scales material gloss to zero");
    close(matte.pixel()[3],0,"normal-map gloss alpha removes local glare");
    std::cout<<"[PASS] Native legacy BLEND: default-probe glare, emissive and vertex alpha, lightFunc/local lights per draw"<<std::endl;
}
static void forwardFogOrder(ID3D12Device* device,ID3D12CommandQueue* queue) {
    Fixture fixture; fixture.state.waterPlane={0,0,0,1};
    auto lighting=directLighting(); lighting.classicMode=1; lighting.preExposure=2;
    lighting.ambient={.25f,.25f,.25f}; lighting.sunlight={0,0,0};
    lighting.blueDensity={.2f,.1f,.05f}; lighting.hazeDensity=.1f;
    lighting.densityMultiplier=.05f; lighting.maxY=100;
    AlphaBlendAtmosphereParameters fog; fog.distanceMultiplier=.8f; fog.blueHorizon={.3f,.2f,.1f};
    fog.hazeHorizon=.2f; fog.skyHdrScale=1.2f;
    const auto above=render(device,queue,{fixture},lighting,nullptr,nullptr,&fog);
    const float distance=std::sqrt(1.f+2*.0625f*.0625f);
    const float attenuation=std::exp(-.3f*distance*.05f*.8f);
    const float additive=(.3f*(.2f/.3f)*.25f+.2f*(.1f/.3f)*.25f)*(1-attenuation);
    const float skyRed=(linear(.8f)*attenuation+linear(2*additive)*1.2f)*2.2f;
    close(above.pixel()[0],skyRed,"forward sky fog before classic scale and exposure");
    close(above.pixel()[3],.5f,"sky fog does not alter material BLEND alpha");
    // Isolate water fog below the exact captured plane, rather than testing a
    // generic fog blend that would hide the GLSL integral and scaling order.
    fixture.state.waterPlane={0,0,1,0}; fixture.state.waterSign=-1;
    fog.waterFogDensity=2; fog.waterFogKS=1; fog.waterFogColor={.4f,.2f,.1f,1};
    const auto below=render(device,queue,{fixture},lighting,nullptr,nullptr,&fog);
    const float t2=2+1/distance;
    const float integral=(-2/t2)*(std::pow(.98f,t2*distance)-1);
    const float scattered=std::pow(integral,1.f/1.7f),transmitted=std::pow(.98f,distance*2);
    close(below.pixel()[0],(linear(.8f)*transmitted+linear(.4f)*scattered)*2.2f,"forward water fog analytic integral before exposure");
    close(below.pixel()[3],.5f,"water fog does not replace material alpha");
    std::cout<<"[PASS] Native legacy BLEND: forward sky/water fog oracle and final classic/exposure order"<<std::endl;
}
static void riggedDepthAndClip(ID3D12Device* device,ID3D12CommandQueue* queue) {
    Fixture rig; rig.skinned=true; rig.pose.modelViewProjection[10]=0; rig.pose.modelViewProjection[11]=.5f;
    rig.pose.skin.joints={{{1,0,0,.25f,0,1,0,0,0,0,1,0}}};
    for(auto& vertex:rig.vertices) { vertex.position[0]*=.5f; vertex.position[1]*=.5f; }
    rig.textures[0]=texture(501,{{1,.2f,0,0}});
    const auto image=render(device,queue,{rig});
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
        const bool covered=x>=6 && x<14 && y>=4 && y<12;
        close(image.pixel(x,y)[0],covered?1.f:0.f,"rigged palette translation owns coverage");
        close(image.pixel(x,y)[3],0,"rigged zero alpha remains without cutoff");
        close(image.depth[y*extent+x],covered?.5f:1.f,"rigged zero alpha writes depth only inside skin geometry");
    }
    const auto occluded=render(device,queue,{rig},TerrainLightingParameters{},nullptr,nullptr,nullptr,true);
    close(occluded.pixel(6,8)[0],0,"shared native opaque depth occludes rigged alpha");
    close(occluded.depth[8*extent+6],.2f,"opaque depth remains"); close(occluded.pixel(10,8)[0],1,"unoccluded rigged alpha survives");
    rig.state.waterPlane={0,0,0,-1}; const auto clipped=render(device,queue,{rig});
    close(clipped.pixel()[0],0,"actual water plane clips rigged draw"); close(clipped.depth[136],1,"water clip prevents depth writes");
    std::cout<<"[PASS] Native legacy BLEND: owned skin palette, zero-alpha depth, native occlusion and water clipping"<<std::endl;
}
static void orderedFamilies(ID3D12Device* device,ID3D12CommandQueue* queue) {
    std::array<GrassVertex,4> vertices{};
    const Fixture base;
    for(unsigned n=0;n<4;++n) { vertices[n].position=base.vertices[n].position; vertices[n].normal={0,0,1};
        vertices[n].uv={.1f,.1f}; vertices[n].color={255,255,255,255}; }
    std::array<SkyTextureSnapshot,2> textures{{texture(551,{{1,0,0,.5f}}),texture(552,{{0,0,1,.5f}})}};
    std::array<AlphaBlendDrawSource,2> sources{};
    AlphaBlendDrawState blend; blend.minimumAlpha=0; blend.fullbright=true; blend.cullMode=AlphaBlendCullMode::None;
    blend.alphaBlendSource=1; blend.alphaBlendDestination=0;
    for(unsigned n=0;n<2;++n) { auto& src=sources[n]; src.geometry.resource=561+n; src.geometry.revision=1;
        src.geometry.vertices=vertices.data(); src.geometry.vertexCount=4; src.geometry.indices=base.indices.data(); src.geometry.indexCount=6;
        src.geometry.texture=&textures[n]; src.state=blend; }
    AlphaBlendSnapshot simplePacket; require(simplePacket.capture({801,1,521,1},sources.data(),sources.size())==GrassCheck::Ready,"ordered Simple snapshot");
    GrassFrameView simpleView; simpleView.width=simpleView.height=extent; simpleView.matrices={matrices(),matrices()};
    auto simple=std::make_unique<AlphaBlendSceneRecorder>(); std::string diag;
    require(SUCCEEDED(simple->create(device,simplePacket,simpleView,TerrainLightingParameters{},&diag)),"ordered Simple recorder");
    Fixture middle; middle.state=blend; middle.state.fullbright=false; middle.textures[0]=texture(571,{{0,1,0,.5f}});
    auto legacyPacket=snapshot({middle}); auto legacyView=view({middle});
    auto legacy=std::make_unique<LegacyAlphaSceneRecorder>();
    require(SUCCEEDED(legacy->create(device,legacyPacket,legacyView,TerrainLightingParameters{},&diag)),"ordered Legacy recorder");
    OrderedAlphaSceneRecording ordered;
    require(SUCCEEDED(ordered.append(std::move(simple),std::move(legacy),{
        {AlphaShaderFamily::Simple,0,1},{AlphaShaderFamily::LegacyMaterial,0,1},{AlphaShaderFamily::Simple,1,1}})),"ordered mixed family tape");
    // Releasing every external packet verifies the resource bank owns inputs
    // across the Simple -> Legacy -> Simple descriptor/PSO switches.
    simplePacket={}; simpleView={}; legacyPacket={}; legacyView={}; textures={}; middle={};
    Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),"ordered command context");
    target.clear(commands.list(),{0,0,0,0},false);
    require(SUCCEEDED(ordered.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"ordered mixed native draws");
    const auto image=readback(device,target,commands);
    for(const auto& pixel:image.pixels) { close(pixel[0],.125f,"Simple red behind Legacy green behind Simple blue");
        close(pixel[1],.25f,"Legacy run stays between Simple runs"); close(pixel[2],.5f,"final Simple run remains last");
        close(pixel[3],.5f,"ordered separate alpha blend factors"); }
    for(float depth:image.depth) close(depth,1,"ordered transparency does not write native depth");
    std::cout<<"[PASS] Native ordered Simple -> Legacy -> Simple replay: owned inputs, bank reuse, original blend order"<<std::endl;
}
static void validation(ID3D12Device* device) {
    Fixture fixture; auto source=fixture.source(601); LegacyAlphaSnapshot packet;
    source.hasLights=true; source.lights.position[3][2]=std::numeric_limits<float>::quiet_NaN();
    require(packet.capture({801,1,521,1},&source,1)==GrassCheck::InvalidData && !packet.ready(),"active invalid local light snapshot rejected atomically");
    source.hasLights=false; require(packet.capture({801,1,521,1},&source,1)==GrassCheck::Ready,"inactive light packet ignored");
    fixture.skinned=true; packet=snapshot({fixture}); auto camera=view({fixture}); LegacyAlphaSceneRecorder recorder;
    require(FAILED(recorder.create(device,packet,camera,TerrainLightingParameters{})) && !recorder.ready(),"rigged palette admission");
    camera.matrices[0].skin.joints={{{1,0,0,0,0,1,0,0,0,0,1,0}}};
    require(SUCCEEDED(recorder.create(device,packet,camera,TerrainLightingParameters{})),"invalid admission permits corrected skin retry");
    std::cout<<"[PASS] Native legacy BLEND snapshot and palette admission"<<std::endl;
}
int main() {
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"DXGI factory");
    for(UINT n=0;factory->EnumAdapterByGpuPreference(n,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++n) {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc);
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) && SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset(); }
    require(device!=nullptr,"hardware device"); Com<ID3D12InfoQueue> messages; require(SUCCEEDED(device.As(&messages)),"debug info queue");
    D3D12_COMMAND_QUEUE_DESC qd={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue))),"direct queue");
    validation(device.Get()); animatedUvsAndNoCutoff(device.Get(),queue.Get());
    glareLightingAndOwnedPackets(device.Get(),queue.Get()); riggedDepthAndClip(device.Get(),queue.Get()); orderedFamilies(device.Get(),queue.Get());
    forwardFogOrder(device.Get(),queue.Get());
    for(UINT64 n=0;n<messages->GetNumStoredMessages();++n) {
        SIZE_T bytes=0; messages->GetMessage(n,nullptr,&bytes); std::vector<unsigned char> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        require(SUCCEEDED(messages->GetMessage(n,message,&bytes)),"debug message read");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION) {
            std::cerr<<message->pDescription<<std::endl; require(false,"D3D12 debug layer error/corruption"); } }
    std::cout<<"[PASS] Native legacy alpha D3D12 debug layer: no errors/corruption"<<std::endl;
    return 0;
}
