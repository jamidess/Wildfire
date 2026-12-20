// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Several independent native projectors share one common HDR lighting draw.
// Frozen native caster, material and readback fixtures are reused unchanged.
// No GL frame/light-map image feeds a production resource in this proof.
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/wglext.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <vector>
#include "../firedodo_native_cloud_commands.h"
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_terrain_lighting.h"
#include "../firedodo_native_grass_renderer.h"
#include "../firedodo_gl_glow_capture.h"
#include "../firedodo_gl_glow_depth_bias.h"
#include "../firedodo_gl_water_absorption_capture.h"
#include "../firedodo_gl_ambient_occlusion_capture.h"
#include "../firedodo_native_directional_shadow_geometry.h"
#include "../firedodo_native_projector_shadow_scene.h"
#include "../firedodo_gl_projector_shadow_capture.h"
static void require(bool value,const char* message)
{
    if(!value) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
#include "firedodo_native_pbr_mesh_test.h"
#include "firedodo_native_pbr_lighting_test.h"
#include "firedodo_native_legacy_material_test.h"
#include "firedodo_native_legacy_material_lighting_test.h"
// Global dependencies are loaded before this namespace. The reused file's
// internal main macros remain private; its old main/suite are never called.
namespace multi_projector_frozen
{
#include "firedodo_native_projector_shadow_gpu_test.cpp"
}

namespace multi_projector_test
{
using namespace firedodo_native;
namespace frozen=multi_projector_frozen::projector_test;
namespace base=frozen::base;
namespace infra=frozen::infra;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
constexpr unsigned side=frozen::side,pixels=frozen::pixels;
using Image=std::vector<float>;

static SkyTextureSnapshot image(unsigned variant)
{
    SkyTextureSnapshot result; result.resource=97200+variant;
    result.role=SkyTextureRole::Environment; result.format=SkyTextureFormat::LinearRGBA32F;
    result.filter=static_cast<SkyTextureFilter>(variant%3);
    result.u=static_cast<SkyTextureWrap>(variant%3);
    result.v=static_cast<SkyTextureWrap>((variant+1)%3);
    for(unsigned level=0,size=4;level<3;++level,size/=2)
    {
        std::vector<float> values(size*size*4);
        for(unsigned y=0;y<size;++y) for(unsigned x=0;x<size;++x)
        {
            const unsigned at=(y*size+x)*4;
            // Each mip and asset carries different RGB/alpha. The pattern is
            // asymmetric in both axes and the selected sampler actually matters.
            values[at]=.15f+.08f*float((x+2*y+variant+level)%7);
            values[at+1]=.12f+.09f*float((2*x+y+2*variant+level)%7);
            values[at+2]=.18f+.07f*float((x+3*y+3*variant+2*level)%7);
            values[at+3]=.35f+.1f*float((x+y+variant+level)%6);
        }
        SkyTextureMip mip; mip.width=mip.height=size; mip.bytes.resize(values.size()*sizeof(float));
        std::memcpy(mip.bytes.data(),values.data(),mip.bytes.size()); result.mips.push_back(std::move(mip));
    }
    result.revision=skyTextureContentRevision(result);
    require(result.validate()==SkyTextureCheck::Ready,"actual distinct owned projector mip/sampler asset"); return result;
}
static TerrainSpotLightSnapshot batch(const frozen::Result& shadows)
{
    TerrainSpotLightSnapshot result;
    result.inverseProjection=shadows.owner[0]->parameters().inverseProjection;
    for(unsigned n=0;n<3;++n)
    {
        auto legacy=frozen::spots(n%2,result.inverseProjection);
        auto light=legacy.lights.front();
        light.positionEye[0]+=.5f*float(n); light.positionEye[1]-=.25f*float(n);
        light.colorLinear={{2.5f+float(n),4.f-.5f*float(n),1.5f+.75f*float(n)}};
        light.ambiance=.2f+.05f*float(n);
        light.projectorParameters={{.3f,72.f,2.f,n==2?-1.f:(n==0?.125f:.375f)}};
        light.projection[0]=.004f+.001f*float(n);
        light.projection[5]=.006f-.001f*float(n);
        light.projection[12]=.43f+.07f*float(n);
        light.projection[13]=.53f-.05f*float(n);
        result.lights.push_back(light); result.projectors.push_back(image(n));
        result.bindings.push_back({n,n==2?-1:static_cast<std::int32_t>(2+n)});
    }
    require(result.valid(),"three-light batch has distinct textures and both actual selected shadow slots"); return result;
}
static TerrainSpotLightSnapshot single(const TerrainSpotLightSnapshot& source,unsigned index)
{
    TerrainSpotLightSnapshot p; p.inverseProjection=source.inverseProjection;
    p.lights={source.lights[index]}; const auto binding=source.bindings[index];
    p.projector=source.projectors[binding.projectorAsset]; p.shadowChannel=binding.shadowChannel;
    require(p.valid(),"unchanged one-light API is the independent accumulation reference"); return p;
}
static TerrainPointLightSnapshot points(const std::array<float,16>& inverse)
{
    TerrainPointLightSnapshot p; p.inverseProjection=inverse;
    TerrainPointLight light; light.positionEye={{.25f,.5f,1.f}}; light.radius=128;
    light.colorLinear={{.35f,.22f,.41f}}; light.falloff=.25f;
    p.lights={light}; require(p.valid(),"nonzero independent point contribution belongs to the common base once"); return p;
}
static Image lighting(ID3D12Device* device,ID3D12CommandQueue* queue,
    const TerrainDeferredSceneFrame& scene,infra::Family family,int classic,
    frozen::Result& shadows,const TerrainSpotLightSnapshot* source,
    bool cpu=false,bool destroyNative=false)
{
    CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"one native multi-projector consumer list");
    TerrainLightingDiagnosticFrame output; const auto params=infra::parameters(classic);
    auto probes=infra::lighting(family,infra::packet(0));
    probes.inverseProjection=shadows.owner[0]->parameters().inverseProjection;
    auto local=points(probes.inverseProjection);
    TerrainSpotLightSnapshot owned; if(source) owned=*source;
    std::array<TerrainSpotShadowSnapshot,2> scalar;
    TerrainSpotShadowInputs inputs;
    if(source) for(unsigned slot=0;slot<2;++slot) if(owned.usesShadowSlot(slot))
    {
        if(cpu) { scalar[slot].extent={side,side}; scalar[slot].texels=shadows.planes[slot][2]; inputs.cpu[slot]=&scalar[slot]; }
        else inputs.native[slot]=shadows.owner[slot].get();
    }
    const bool pbr=family==infra::Family::PbrMesh || family==infra::Family::PbrTerrain || family==infra::Family::Legacy;
    const bool explicitBatch=source && owned.batched();
    const int slot=source && !explicitBatch && owned.shadowChannel>=2?owned.shadowChannel-2:-1;
    std::string diagnostic; HRESULT hr;
    // Classify only exact known preexisting sampler warnings by provenance.
    // Invalid admission below and caster/visibility commands are outside it.
    { infra::BaselineScope baseline;
        hr=output.record(device,commands.list(),scene,params,&diagnostic,
            nullptr,nullptr,&local,source?&owned:nullptr,
            slot>=0&&cpu?&scalar[static_cast<unsigned>(slot)]:nullptr,
            pbr?&probes:nullptr,family==infra::Family::Legacy,
            nullptr,nullptr,nullptr,
            slot>=0&&!cpu?shadows.owner[static_cast<unsigned>(slot)].get():nullptr,
            explicitBatch?&inputs:nullptr);
    }
    if(FAILED(hr)) std::cerr<<"multi-projector record hr="<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr),"actual one-draw common-family batch projector lighting");
    CloudReadback observer;
    require(SUCCEEDED(observer.create(device,output.color(),side,side)) &&
        SUCCEEDED(observer.record(commands.list(),output.color())),"actual native HDR batch observer");
    // These owned snapshots disappear before queue submission. In the special
    // lifetime case both selected visibility wrappers disappear as well; only
    // the production common-lighting frame owns their retained dependencies.
    owned={}; scalar={}; probes={}; local={}; inputs={};
    if(destroyNative) for(auto& owner:shadows.owner) owner.reset();
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),
        "native batch asset/sampler/routing/two-slot ownership survives caller destruction until fence");
    Image result; require(SUCCEEDED(observer.copyRgba32f(result)),"decode actual one-draw batch HDR target"); return result;
}
// The independent result is base + the RGB-only contribution of each old
// one-light invocation. Every operand was stored once in RGBA16F; bound each
// actual half-store separately plus the final store and a 256-operation float
// envelope. This is neither an image-wide nor percentage error allowance.
static double aggregationBound(double expected,double baseValue,const std::vector<Image>& singles,unsigned lane)
{
    double storage=infra::halfUlp(expected)+double(singles.size()-1)*infra::halfUlp(baseValue);
    double magnitude=std::abs(baseValue);
    for(const auto& image:singles) { storage+=infra::halfUlp(image[lane]); magnitude+=std::abs(double(image[lane])-baseValue); }
    return storage+256*double(std::numeric_limits<float>::epsilon())*std::max(1.,magnitude);
}
static void aggregation(const Image& actual,const Image& baseImage,const std::vector<Image>& singles,const char* label)
{
    require(actual.size()==pixels*4 && baseImage.size()==actual.size() && !singles.empty(),"complete HDR aggregation comparison operands");
    for(unsigned pixel=0;pixel<pixels;++pixel)
    {
        require(actual[pixel*4+3]==baseImage[pixel*4+3],"many projectors preserve material/glow output alpha exactly");
        for(unsigned c=0;c<3;++c)
        {
            const unsigned at=pixel*4+c; double expected=baseImage[at];
            for(const auto& image:singles) expected+=double(image[at])-baseImage[at];
            const double limit=aggregationBound(expected,baseImage[at],singles,at);
            if(!std::isfinite(actual[at]) || std::abs(double(actual[at])-expected)>limit)
            {
                std::cerr<<label<<" x="<<pixel%side<<" y="<<pixel/side<<" c="<<c<<" actual="<<actual[at]<<" expected="<<expected<<" per-store-bound="<<limit<<std::endl;
                require(false,label);
            }
        }
    }
}
static unsigned contrast(const Image& a,const Image& b)
{
    unsigned changed=0;
    for(unsigned pixel=0;pixel<pixels;++pixel) for(unsigned c=0;c<3;++c)
    {
        const unsigned at=pixel*4+c;
        changed+=std::abs(double(a[at])-b[at])>4*(infra::halfUlp(a[at])+infra::halfUlp(b[at]))?1u:0u;
    }
    return changed;
}
static void admission(ID3D12Device* device,ID3D12CommandQueue* queue,
    const TerrainDeferredSceneFrame& scene,frozen::Result& shadows)
{
    CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"batch pre-command admission list");
    TerrainLightingDiagnosticFrame retry; const auto p=batch(shadows); auto local=points(p.inverseProjection);
    TerrainSpotShadowInputs inputs; inputs.native={{shadows.owner[0].get(),shadows.owner[1].get()}};
    std::array<TerrainSpotShadowSnapshot,2> scalar;
    for(unsigned slot=0;slot<2;++slot) { scalar[slot].extent={side,side}; scalar[slot].texels=shadows.planes[slot][2]; }
    const auto first=infra::info->GetNumStoredMessages();
    const auto reject=[&](const TerrainSpotLightSnapshot& packet,const TerrainSpotShadowInputs* map,
        const TerrainSpotShadowSnapshot* legacyCpu=nullptr,const ProjectorShadowVisibilityFrame* legacyNative=nullptr)
    {
        const auto hr=retry.record(device,commands.list(),scene,infra::parameters(0),nullptr,
            nullptr,nullptr,&local,&packet,legacyCpu,nullptr,false,nullptr,nullptr,nullptr,legacyNative,map);
        require(hr==E_INVALIDARG && !retry.valid() && retry.color()==nullptr &&
            infra::info->GetNumStoredMessages()==first,"invalid batch admission records no commands/resources and preserves retry");
    };
    reject(p,nullptr);
    auto wrongInputs=inputs; wrongInputs.native[1]=nullptr; reject(p,&wrongInputs);
    wrongInputs=inputs; std::swap(wrongInputs.native[0],wrongInputs.native[1]); reject(p,&wrongInputs);
    wrongInputs=inputs; wrongInputs.cpu[0]=&scalar[0]; reject(p,&wrongInputs);
    reject(p,&inputs,&scalar[0]); reject(p,&inputs,nullptr,shadows.owner[0].get());
    auto wrong=p; wrong.bindings[1].projectorAsset=12; reject(wrong,&inputs);
    wrong=p; wrong.bindings[2].projectorAsset=0; reject(wrong,&inputs);
    wrong=p; wrong.inverseProjection[0]+=.125f; reject(wrong,&inputs);
    auto unshadowed=p;
    for(std::size_t n=0;n<unshadowed.lights.size();++n) { unshadowed.bindings[n].shadowChannel=-1; unshadowed.lights[n].projectorParameters[3]=-1; }
    reject(unshadowed,&inputs); // unused foreign slots may not silently attach
    { infra::BaselineScope baseline;
        require(SUCCEEDED(retry.record(device,commands.list(),scene,infra::parameters(0),nullptr,
            nullptr,nullptr,&local,&p,nullptr,nullptr,false,nullptr,nullptr,nullptr,nullptr,&inputs)),
            "same production batch frame admits a complete valid retry after all rejected inputs");
    }
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"valid batch admission retry fence");
    std::cout<<"[PASS] Batch pre-command missing/swap/mixed/legacy/asset/camera/unreferenced-slot admission and same-object valid retry"<<std::endl;
}
static void cases(ID3D12Device* device,ID3D12CommandQueue* queue,frozen::Result& shadows)
{
    unsigned images=0,wrongAssets=0,wrongSlots=0,fadeChanges=0,doubleFadeChanges=0,samplerChanges=0,mipChanges=0,baseChanges=0;
    const auto p=batch(shadows);
    for(auto family:{infra::Family::Terrain,infra::Family::Simple,infra::Family::PbrMesh,infra::Family::PbrTerrain,infra::Family::Legacy})
    {
        infra::Producer producer(family); { infra::BaselineScope baseline; producer.create(device,queue); }
        CloudCommandContext generation; require(SUCCEEDED(generation.create(device,queue))&&SUCCEEDED(generation.begin()),"actual common-family native material generation");
        TerrainDeferredSceneFrame scene;
        require(SUCCEEDED(scene.record(device,generation.list(),producer.input)) &&
            SUCCEEDED(generation.submit())&&SUCCEEDED(generation.wait(30000)),"native common material generation fence");
        const auto before=infra::readInputs(device,queue,scene);
        if(family==infra::Family::Terrain) admission(device,queue,scene,shadows);
        for(int classic=0;classic<2;++classic)
        {
            const auto baseImage=lighting(device,queue,scene,family,classic,shadows,nullptr);
            std::vector<Image> singles;
            for(unsigned n=0;n<3;++n) { auto one=single(p,n); singles.push_back(lighting(device,queue,scene,family,classic,shadows,&one)); }
            const auto actual=lighting(device,queue,scene,family,classic,shadows,&p);
            const auto scalar=lighting(device,queue,scene,family,classic,shadows,&p,true); images+=6;
            require(actual==scalar,"both native selected-slot SRVs equal their exact independently owned scalar controls in one batch");
            aggregation(actual,baseImage,singles,"independent old one-light deltas sum without duplicated base/point/ambient/glow");
            baseChanges+=contrast(actual,baseImage);

            auto reordered=p; std::reverse(reordered.projectors.begin(),reordered.projectors.end());
            for(auto& binding:reordered.bindings) binding.projectorAsset=2-binding.projectorAsset;
            const auto assetPermutation=lighting(device,queue,scene,family,classic,shadows,&reordered); ++images;
            require(assetPermutation==actual,"owned asset ordering may change with remapped bindings without altering one output byte");
            reordered=p; std::reverse(reordered.lights.begin(),reordered.lights.end()); std::reverse(reordered.bindings.begin(),reordered.bindings.end());
            const auto lightPermutation=lighting(device,queue,scene,family,classic,shadows,&reordered); ++images;
            aggregation(lightPermutation,baseImage,singles,"light permutation preserves independently computed RGB accumulation");

            auto wrong=p; std::swap(wrong.bindings[0].projectorAsset,wrong.bindings[1].projectorAsset);
            const auto assetControl=lighting(device,queue,scene,family,classic,shadows,&wrong); ++images; wrongAssets+=contrast(actual,assetControl);
            wrong=p; std::swap(wrong.bindings[0].shadowChannel,wrong.bindings[1].shadowChannel);
            const auto slotControl=lighting(device,queue,scene,family,classic,shadows,&wrong); ++images; wrongSlots+=contrast(actual,slotControl);
            wrong=p; wrong.lights[0].projectorParameters[3]=wrong.lights[1].projectorParameters[3]=0;
            const auto fadeControl=lighting(device,queue,scene,family,classic,shadows,&wrong); ++images; fadeChanges+=contrast(actual,fadeControl);
            wrong=p; wrong.lights[0].projectorParameters[3]*=2; wrong.lights[1].projectorParameters[3]*=2;
            const auto doubleFadeControl=lighting(device,queue,scene,family,classic,shadows,&wrong); ++images; doubleFadeChanges+=contrast(actual,doubleFadeControl);
            wrong=p;
            for(auto& asset:wrong.projectors) { asset.filter=SkyTextureFilter::Point; asset.revision=skyTextureContentRevision(asset); }
            const auto samplerControl=lighting(device,queue,scene,family,classic,shadows,&wrong); ++images; samplerChanges+=contrast(actual,samplerControl);
            wrong=p;
            for(auto& asset:wrong.projectors)
            {
                const auto value=std::array<float,4>{{.17f,.38f,.59f,.77f}};
                for(auto& mip:asset.mips) for(std::size_t at=0;at<mip.bytes.size();at+=sizeof(value)) std::memcpy(mip.bytes.data()+at,value.data(),sizeof(value));
                asset.revision=skyTextureContentRevision(asset);
            }
            const auto mipControl=lighting(device,queue,scene,family,classic,shadows,&wrong); ++images; mipChanges+=contrast(actual,mipControl);
        }
        const auto after=infra::readInputs(device,queue,scene);
        require(before.depth==after.depth && before.planes==after.planes,"many-light sampling preserves every source material/glow-alpha plane and D32 byte/state exactly");
    }
    require(baseChanges && wrongAssets && wrongSlots && fadeChanges && doubleFadeChanges && samplerChanges && mipChanges,
        "base/independent assets/both slots/single late fade/effective samplers/authored mips controls all change actual rendered RGB");
    std::cout<<"[PASS] "<<images<<" actual batch/single/common-family classic0/1 HDR images; contrast base="<<baseChanges<<" wrongAsset="<<wrongAssets<<" wrongSlot="<<wrongSlots<<" fade="<<fadeChanges<<" doubleFade="<<doubleFadeChanges<<" sampler="<<samplerChanges<<" mips="<<mipChanges<<std::endl;
}
static void capacityAndLifetime(ID3D12Device* device,ID3D12CommandQueue* queue,frozen::Result& shadows)
{
    infra::Producer producer(infra::Family::Terrain); { infra::BaselineScope baseline; producer.create(device,queue); }
    CloudCommandContext generation; require(SUCCEEDED(generation.create(device,queue))&&SUCCEEDED(generation.begin()),"capacity actual terrain producer list");
    TerrainDeferredSceneFrame scene;
    require(SUCCEEDED(scene.record(device,generation.list(),producer.input)) && SUCCEEDED(generation.submit())&&SUCCEEDED(generation.wait(30000)),"capacity native material fence");
    const auto p=batch(shadows); const auto baseImage=lighting(device,queue,scene,infra::Family::Terrain,0,shadows,nullptr);
    auto fullAssets=p; fullAssets.projectors.clear(); fullAssets.lights.clear(); fullAssets.bindings.clear();
    std::vector<Image> references;
    for(unsigned n=0;n<TerrainSpotLightSnapshot::maxProjectors;++n)
    {
        fullAssets.projectors.push_back(image(n));
        auto light=p.lights[n%3]; light.colorLinear={{.2f+.01f*float(n),.3f,.4f}};
        light.projectorParameters[3]=-1; fullAssets.lights.push_back(light); fullAssets.bindings.push_back({n,-1});
    }
    require(fullAssets.valid(),"all twelve fixed shader texture/sampler cases are referenced in a valid aggregate");
    for(unsigned n=0;n<TerrainSpotLightSnapshot::maxProjectors;++n)
    { auto one=single(fullAssets,n); references.push_back(lighting(device,queue,scene,infra::Family::Terrain,0,shadows,&one)); }
    const auto allAssets=lighting(device,queue,scene,infra::Family::Terrain,0,shadows,&fullAssets);
    aggregation(allAssets,baseImage,references,"all twelve shader asset cases route independently including index eleven");
    auto fullLights=fullAssets; fullLights.projectors.resize(1);
    auto authored=fullAssets.lights.front(); authored.colorLinear={{.08f,.09f,.07f}};
    fullLights.lights.assign(TerrainSpotLightSnapshot::maxBatchLights,authored);
    fullLights.bindings.assign(fullLights.lights.size(),TerrainSpotLightBinding{0,-1});
    require(fullLights.valid(),"all256 GPU light routes share one independently owned asset");
    auto one=single(fullLights,0); const auto oneImage=lighting(device,queue,scene,infra::Family::Terrain,0,shadows,&one);
    const auto allLights=lighting(device,queue,scene,infra::Family::Terrain,0,shadows,&fullLights);
    aggregation(allLights,baseImage,std::vector<Image>(TerrainSpotLightSnapshot::maxBatchLights,oneImage),"all256 shader light iterations add their contribution while the common base runs once");
    const auto expected=lighting(device,queue,scene,infra::Family::Terrain,0,shadows,&p);
    const auto retained=lighting(device,queue,scene,infra::Family::Terrain,0,shadows,&p,false,true);
    require(!shadows.owner[0] && !shadows.owner[1] && retained==expected,
        "both native visibility wrappers, CPU textures and routing may disappear before queue submit without changing consumer bytes");
    std::cout<<"[PASS] Actual twelve-asset and256-light fixed shader boundaries plus sole consumer ownership of both selected shadow generations"<<std::endl;
}
}

int main()
{
    using namespace multi_projector_test;
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"DXGI native multi-projector test factory");
    for(UINT n=0;factory->EnumAdapterByGpuPreference(n,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++n)
    {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"hardware adapter description");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) && SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))))
        { std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break; } adapter.Reset();
    }
    require(device!=nullptr,"native hardware D3D12 device");
    Com<ID3D12InfoQueue> messages; require(SUCCEEDED(device.As(&messages)),"complete debug diagnostics"); infra::info=messages.Get();
    require(SUCCEEDED(messages->SetMessageCountLimit(65536)),"bounded diagnostics without filters or drops");
    Com<ID3D12CommandQueue> queue; D3D12_COMMAND_QUEUE_DESC description{};
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"native direct queue");
    auto merged=base::generation(device.Get(),queue.Get());
    const auto params=frozen::parameters(1);
    auto shadows=frozen::run(device.Get(),queue.Get(),*merged.geometry,params);
    cases(device.Get(),queue.Get(),shadows);
    capacityAndLifetime(device.Get(),queue.Get(),shadows);
    infra::checkDebug(); return 0;
}
