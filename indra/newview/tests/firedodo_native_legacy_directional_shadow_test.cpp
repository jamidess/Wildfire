// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Reuse the authoritative native caster/receiver fixture without executing its
// capacity suite. The separate legacy scalar oracle transcribes stock GLSL.
#define NOMINMAX
#include <windows.h>
#include <iostream>
#include "../firedodo_native_cloud_commands.h"
static void require(bool value,const char* message);
#include "firedodo_native_legacy_material_test.h"
#include "firedodo_native_legacy_material_lighting_test.h"
#define main directionalShadowFixtureMain
#include "firedodo_native_directional_shadow_test.cpp"
#undef main

namespace legacy_shadow_test
{
namespace legacy=firedodo_native_test;
constexpr unsigned extent=16;
struct Pixels { std::vector<float> visibility,diffuse,normal,depth,hdr; };
static legacy::LegacyFixture material(float emissive=0,float gloss=.68f)
{
    auto draw=legacy::legacyFixture();
    for(auto& vertex:draw.vertices) {
        vertex.normal={0,0,1}; vertex.tangent={1,0,0,1};
        vertex.color={220,210,200,0};
    }
    auto& texture=draw.textures[0];
    for(unsigned p=0;p<16;++p) {
        const std::array<std::uint8_t,4> value{{160,180,200,255}};
        std::copy(value.begin(),value.end(),texture.mips[0].bytes.begin()+p*4);
    }
    texture.revision=skyTextureContentRevision(texture);
    draw.material.hasNormalMap=draw.material.hasSpecularMap=false;
    draw.material.envIntensity=0; draw.material.emissiveBrightness=emissive;
    draw.material.specularColor[3]=gloss;
    return draw;
}
static TerrainLightingParameters lightParameters(int classicMode=0,bool angled=false)
{
    auto result=lightingParameters(); result.sunlight={.8f,.9f,1};
    result.ambient={.1f,.12f,.14f}; result.preExposure=1.25f;
    result.classicMode=static_cast<float>(classicMode);
    if(angled) result.lightDirection={-.698626f,.689669f,.19047f};
    return result;
}
// Specialized stock shadowUtil PCF oracle for a half-plane caster. Native
// receivers reconstruct the actual 16px eye positions; map texels are 32px.
// These equations are independent of the shared production shadow functions.
static float halfPlaneVisibility(unsigned x,unsigned y,bool withCaster)
{
    if(!withCaster) return 1;
    constexpr float resolution=static_cast<float>(size);
    const float u=std::floor((x+.5f)/extent*resolution+
        fract((1-(y+.5f)/extent)*resolution))/resolution;
    const auto comparison=[](float tapU) {
        const float coordinate=tapU*size-.5f;
        const int left=static_cast<int>(std::floor(coordinate));
        const float part=fract(coordinate);
        // Surface reference=.65; native caster=.25, native clear=1.
        return (left>=static_cast<int>(size/2)?1.f:0.f)*(1-part)+
            (left+1>=static_cast<int>(size/2)?1.f:0.f)*part;
    };
    // The owned caster covers the entire vertical extent.
    float sum=comparison(u)*4;
    for(float offset:{1.5f,.5f,-1.5f,-.5f}) sum+=comparison(u+offset/resolution);
    return std::clamp(sum*.125f,0.f,1.f);
}
static Pixels renderMaterial(ID3D12Device* device,ID3D12CommandQueue* queue,
    const legacy::LegacyFixture& draw,bool withCaster,int classicMode=0,bool angled=false)
{
    constexpr Id frameNumber=3101;
    auto packet=draw.capture(frameNumber); LegacyMaterialRenderer producer;
    {
        LegacyDiagnosticScope baseline(device);
        require(SUCCEEDED(producer.create(device,queue,legacy::legacyConfig(CloudTargetLayout::ViewerHDR),packet))&&
            SUCCEEDED(producer.record(packet,legacy::legacyView())),"actual legacy producer records native UNORM material MRT");
    }
    TerrainOutputSnapshot output;
    {
        LegacyDiagnosticScope baseline(device);
        require(SUCCEEDED(producer.snapshot(output))&&SUCCEEDED(producer.submit())&&SUCCEEDED(producer.wait(30000)),
            "actual legacy producer completes G-buffer fence");
    }
    packet.clear(); Frame frame; frame.number=frameNumber; frame.reset=Reset::FirstFrame;
    TerrainSceneFrameOwner owner; TerrainSceneInput input;
    require(owner.adopt(std::move(output),frame,{extent,extent},input,Opaque),"legacy receiver owns actual producer outputs");
    legacy::LegacyLightingFixture oracleLight; oracleLight.probes=false;
    auto lightingSnapshot=legacy::legacyLightingSnapshot(frameNumber,oracleLight);
    const auto params=lightParameters(classicMode,angled);
    auto shadowParameters=parameters(); shadowParameters.identity.frame=frameNumber;
    shadowParameters.inverseProjection=lightingSnapshot.inverseProjection;
    shadowParameters.sunDirection=params.lightDirection;
    Casts casts; if(withCaster) for(auto& cascade:casts) cascade.emplace_back(-1.f,0.f,-1.f,1.f,.25f);
    auto casterPacket=capture(shadowParameters,casts); DirectionalShadowRenderer shadows; std::string diagnostics;
    require(SUCCEEDED(shadows.create(device,casterPacket,&diagnostics)),"native generated shadow maps for actual legacy receiver");
    casterPacket.clear(); casts={}; // GPU generation must own all caster inputs.
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"legacy shadow consumer commands");
    CloudReadback beforeDiffuse,beforeNormal;
    require(SUCCEEDED(beforeDiffuse.create(device,input.diffuse(),extent,extent))&&SUCCEEDED(beforeDiffuse.record(commands.list(),input.diffuse()))&&
        SUCCEEDED(beforeNormal.create(device,input.normal(),extent,extent))&&SUCCEEDED(beforeNormal.record(commands.list(),input.normal())),
        "actual legacy MRT bytes before native shadow generation");
    require(SUCCEEDED(shadows.record(commands.list())),"actual native caster tape draws four light-space depth maps");
    TerrainDeferredSceneFrame deferred; require(SUCCEEDED(deferred.record(device,commands.list(),input)),"actual legacy deferred MRT copy");
    DirectionalShadowVisibilityFrame visibility;
    auto hr=visibility.record(device,commands.list(),shadows,deferred,nullptr,&diagnostics);
    if(FAILED(hr)) std::cerr<<"legacy native visibility: "<<diagnostics<<std::endl;
    require(SUCCEEDED(hr)&&visibility.validFor(frameNumber,{extent,extent}),"actual legacy depth and encoded normal generate native visibility");
    TerrainLightingDiagnosticFrame lighting;
    {
        LegacyDiagnosticScope baseline(device);
        hr=lighting.record(device,commands.list(),deferred,params,&diagnostics,
            nullptr,nullptr,nullptr,nullptr,nullptr,&lightingSnapshot,true,&visibility);
    }
    if(FAILED(hr)) std::cerr<<"legacy native shadow lighting: "<<diagnostics<<std::endl;
    require(SUCCEEDED(hr),"stock legacy lighting consumes GPU native shadow visibility without CPU mask");
    std::array<CloudReadback,4> maps; CloudReadback vis,diffuse,normal,depth,hdr;
    for(unsigned c=0;c<4;++c) {
        transition(commands.list(),shadows.resource(c),shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(maps[c].create(device,shadows.resource(c),size,size))&&SUCCEEDED(maps[c].record(commands.list(),shadows.resource(c))),"generated legacy receiver cascade readback");
    }
    transition(commands.list(),visibility.resource(),shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
    transition(commands.list(),deferred.resource(0),shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
    transition(commands.list(),deferred.resource(2),shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
    transition(commands.list(),deferred.depth(),shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(vis.create(device,visibility.resource(),extent,extent))&&SUCCEEDED(vis.record(commands.list(),visibility.resource()))&&
        SUCCEEDED(diffuse.create(device,deferred.resource(0),extent,extent))&&SUCCEEDED(diffuse.record(commands.list(),deferred.resource(0)))&&
        SUCCEEDED(normal.create(device,deferred.resource(2),extent,extent))&&SUCCEEDED(normal.record(commands.list(),deferred.resource(2)))&&
        SUCCEEDED(depth.create(device,deferred.depth(),extent,extent))&&SUCCEEDED(depth.record(commands.list(),deferred.depth()))&&
        SUCCEEDED(hdr.create(device,lighting.color(),extent,extent))&&SUCCEEDED(hdr.record(commands.list(),lighting.color())),"legacy native receiver/HDR readbacks");
    lightingSnapshot={};
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"legacy shadow final consumer fence after caller lighting destruction");
    for(auto& map:maps) {
        std::vector<float> actual; require(SUCCEEDED(map.copyR32f(actual)),"decode native legacy caster depth map");
        for(unsigned y=0;y<size;++y) for(unsigned x=0;x<size;++x)
            close(actual[y*size+x],withCaster&&x<size/2?.25f:1.f,"independent native caster half-plane depth oracle",.0000001f);
    }
    Pixels result;
    require(SUCCEEDED(vis.copyR32f(result.visibility))&&SUCCEEDED(diffuse.copyRgba32f(result.diffuse))&&
        SUCCEEDED(normal.copyRgba32f(result.normal))&&SUCCEEDED(depth.copyR32f(result.depth))&&SUCCEEDED(hdr.copyRgba32f(result.hdr)),"decode actual legacy receiving/HDR outputs");
    std::vector<float> originalDiffuse,originalNormal;
    require(SUCCEEDED(beforeDiffuse.copyRgba32f(originalDiffuse))&&SUCCEEDED(beforeNormal.copyRgba32f(originalNormal))&&
        originalDiffuse==result.diffuse&&originalNormal==result.normal,"native shadows preserve original actual legacy MRT bytes exactly");
    for(unsigned pixel=0;pixel<extent*extent;++pixel) {
        close(result.depth[pixel],.4f,"native shadow passes preserve actual legacy producer D32 depth",.0000001f);
        close(result.diffuse[pixel*4+3],std::round(draw.material.emissiveBrightness*255)/255,
            "actual legacy diffuse alpha carries emissive brightness, independently of opaque texture alpha",.0000001f);
        close(result.normal[pixel*4+3],.34f,"actual legacy normal encoding retains legacy branch flag",.00002f);
    }
    unsigned fractional=0;
    for(unsigned x=1;x<extent-1;++x) for(unsigned y=1;y<extent-1;++y) {
        const unsigned pixel=y*extent+x; const float shadow=halfPlaneVisibility(x,y,withCaster);
        if(shadow>0&&shadow<1) ++fractional;
        close(result.visibility[pixel],shadow,"independent stock half-plane/cascade fractional PCF native legacy visibility",.000001f);
        oracleLight.shadow=shadow;
        const auto expected=legacy::legacyLitOracle(draw,params,oracleLight,x,y);
        for(unsigned channel=0;channel<3;++channel) {
            if(std::abs(result.hdr[pixel*4+channel]-expected[channel])>.002f+.001f*std::abs(expected[channel]))
                std::cerr<<"legacy oracle context classic="<<classicMode<<" angled="<<angled<<" caster="<<withCaster<<" x="<<x<<" y="<<y<<" channel="<<channel<<" shadow="<<shadow<<" gloss="<<draw.material.specularColor[3]<<std::endl;
            close(result.hdr[pixel*4+channel],expected[channel],"actual native legacy shadow HDR vs independent stock material/lighting oracle",.002f+.001f*std::abs(expected[channel]));
        }
        close(result.hdr[pixel*4+3],1,"native legacy HDR coverage alpha",0);
    }
    require(!withCaster||fractional>0,"stock native legacy receiver fixture observes fractional PCF rather than binary visibility only");
    return result;
}
static void cases(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const auto receiver=material();
    const auto clear=renderMaterial(device,queue,receiver,false),cast=renderMaterial(device,queue,receiver,true);
    for(unsigned channel=0;channel<3;++channel) {
        const unsigned covered=(8*extent+3)*4+channel,lit=(8*extent+12)*4+channel;
        require(clear.hdr[covered]-cast.hdr[covered]>.05f,"native opaque legacy directional shadow decisively reduces actual diffuse and specular HDR");
        close(clear.hdr[lit],cast.hdr[lit],"native legacy unoccluded HDR remains identical",0);
    }
    auto diffuseOnly=receiver; diffuseOnly.material.specularColor[3]=0;
    const auto noSpec=renderMaterial(device,queue,diffuseOnly,true);
    require(cast.hdr[(8*extent+12)*4+2]-noSpec.hdr[(8*extent+12)*4+2]>.01f,"lit native legacy direct specular is independently observable");
    for(unsigned channel=0;channel<3;++channel)
        close(cast.hdr[(8*extent+3)*4+channel],noSpec.hdr[(8*extent+3)*4+channel],"occlusion suppresses direct specular as well as diffuse",.00001f);
    const auto fullbright=material(1);
    const auto brightClear=renderMaterial(device,queue,fullbright,false),brightCast=renderMaterial(device,queue,fullbright,true);
    require(brightClear.hdr==brightCast.hdr,"actual native legacy fullbright bypasses directional irradiance/specular shadows exactly");
    for(int classicMode:{0,1}) {
        const auto angledClear=renderMaterial(device,queue,diffuseOnly,false,classicMode,true);
        const auto angledCast=renderMaterial(device,queue,diffuseOnly,true,classicMode,true);
        for(unsigned channel=0;channel<3;++channel) {
            const unsigned covered=(8*extent+3)*4+channel;
            require(angledClear.hdr[covered]-angledCast.hdr[covered]>.01f,"live angled NL=.19047 native legacy shadow suppresses direct diffuse in both classic modes");
            // One edge has PCF .875 > NL .19047. Stock legacy uses min(NL,
            // shadow), while a PBR-style multiplication would darken it.
            const unsigned edge=(8*extent+8)*4+channel;
            require(halfPlaneVisibility(8,8,true)>lightParameters(classicMode,true).lightDirection[2]&&
                halfPlaneVisibility(8,8,true)<1,"fractional PCF control lies above the low live NL");
            close(angledClear.hdr[edge],angledCast.hdr[edge],"legacy stock min(NL,PCF) keeps diffuse unchanged when fractional shadow exceeds angled NL",.00001f);
        }
        const auto angledBrightClear=renderMaterial(device,queue,fullbright,false,classicMode,true);
        const auto angledBrightCast=renderMaterial(device,queue,fullbright,true,classicMode,true);
        require(angledBrightClear.hdr==angledBrightCast.hdr,"legacy classic0/classic1 angled fullbright stays shadow independent");
    }
    const auto simpleClear=render(device,queue,Casts{}),simpleCast=render(device,queue,oneCaster(Caster(-1,0,-1,1,.25f)));
    for(unsigned channel=0;channel<3;++channel) {
        const unsigned covered=(16*size+6)*4+channel,lit=(16*size+25)*4+channel;
        require(simpleClear.lit[covered]-simpleCast.lit[covered]>.01f,"actual OpaqueSimple native producer receives directional shadow");
        close(simpleClear.lit[lit],simpleCast.lit[lit],"actual OpaqueSimple unoccluded HDR remains identical",0);
    }
    std::cout<<"[PASS] Actual LegacyMaterialRenderer and OpaqueSimple producers -> four native caster maps -> native visibility -> HDR lighting; independent stock legacy MRT/lighting oracle, opaque emissive alpha, lit/occluded diffuse+specular, classic0/classic1 live angled NL=.19047 and fractional PCF stock min(NL,shadow), exact fullbright independence, map/source/depth preservation and caller ownership"<<std::endl;
}
}
int main()
{
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"legacy native shadow D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"legacy native shadow DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc); if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break; adapter.Reset();
    }
    require(device!=nullptr,"legacy native shadow hardware GPU"); Com<ID3D12InfoQueue> messages;
    require(SUCCEEDED(device.As(&messages)),"legacy native shadow debug queue"); primaryMessages=messages.Get();
    D3D12_COMMAND_QUEUE_DESC desc={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"legacy native shadow direct queue");
    legacy_shadow_test::cases(device.Get(),queue.Get());
    unsigned warnings=0,baselineClear=0,baselineSampler=0;
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i) {
        SIZE_T bytes=0; messages->GetMessage(i,nullptr,&bytes); std::vector<unsigned char> storage(bytes);
        auto* m=reinterpret_cast<D3D12_MESSAGE*>(storage.data()); require(SUCCEEDED(messages->GetMessage(i,m,&bytes)),"legacy shadow debug read");
        if(m->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<m->pDescription<<std::endl; require(false,"legacy native shadow debug error/corruption"); }
        if(m->Severity==D3D12_MESSAGE_SEVERITY_WARNING) {
            const bool baseline=std::any_of(legacyMessageRanges.begin(),legacyMessageRanges.end(),[i](const auto& range){return i>=range.first&&i<range.second;});
            if(baseline&&std::strstr(m->pDescription,"did not pass any clear value to resource creation")) ++baselineClear;
            else if(baseline&&std::strstr(m->pDescription,"ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter")) ++baselineSampler;
            else { ++warnings; std::cerr<<"D3D12 unexpected warning: "<<m->pDescription<<std::endl; }
        }
    }
    require(warnings==0,"legacy directional shadow new/unclassified debug warnings");
    std::cout<<"[PASS] Legacy native directional shadow D3D12 debug: new/unclassified warnings=0; no errors/corruption; unchanged producer/lighting diagnostics optimized-clear="<<baselineClear<<", noncomparison sampler="<<baselineSampler<<std::endl;
}
