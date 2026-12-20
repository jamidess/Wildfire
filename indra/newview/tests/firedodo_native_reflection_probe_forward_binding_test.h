// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

// Runtime extension of the typed binding fixture. Native inputs are only
// producer-minted leases; CPU controls are authored from the original binary
// source assets. This adds no persisted artifacts or new comparison bound.
#include "../firedodo_native_pbr_alpha_scene.h"
#include "../firedodo_native_legacy_alpha_scene.h"
#include "../firedodo_native_alpha_blend_scene.h"

namespace probe_binding_test
{
static unsigned forwardRuntimeComparisons=0,forwardRuntimeExactHalfComponents=0;
static unsigned forwardRuntimeMixedBankRejections=0,forwardRuntimeDecisiveControls=0;
static unsigned forwardRuntimePendingOwnershipChecks=0,forwardRuntimeMaskChecks=0;

namespace forward_binding_detail
{
using Color=std::array<float,4>;
enum class Family { Pbr,Legacy,Simple,Particle,AvatarRgb,AvatarDepth };
constexpr Color background{{.125f,.25f,.375f,.625f}};

inline SkyTextureSnapshot texture(Id id,Color color)
{
    SkyTextureSnapshot result;result.resource=id;result.role=SkyTextureRole::Environment;
    result.format=SkyTextureFormat::LinearRGBA32F;result.filter=SkyTextureFilter::Point;
    result.u=result.v=SkyTextureWrap::Repeat;
    SkyTextureMip mip;mip.width=mip.height=1;mip.bytes.resize(sizeof(color));
    std::memcpy(mip.bytes.data(),color.data(),sizeof(color));result.mips.push_back(std::move(mip));
    result.revision=skyTextureContentRevision(result);return result;
}

struct Fixture
{
    std::array<GrassVertex,4> simple{};
    std::array<PbrMeshVertex,4> pbr{};
    std::array<LegacyMaterialVertex,4> legacy{};
    std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    std::array<SkyTextureSnapshot,4> textures;
    AlphaBlendDrawState state;
    GrassFrameView view;
    float roughness=.45f;
    explicit Fixture(Family family,float sampledRoughness=.45f):roughness(sampledRoughness)
    {
        textures={texture(8101,{{.8f,.5f,.25f,.625f}}),texture(8102,{{.5f,.5f,1,1}}),
            texture(8103,{{1,1,.4f,1}}),texture(8104,{{0,0,0,1}})};
        const std::array<std::array<float,3>,4> positions{{
            {{-1,-1,.5f}},{{-1,1,.5f}},{{1,-1,.5f}},{{1,1,.5f}}}};
        for(unsigned index=0;index<4;++index)
        {
            simple[index].position=pbr[index].position=legacy[index].position=positions[index];
            simple[index].normal=pbr[index].normal=legacy[index].normal={{0,0,1}};
            simple[index].uv=pbr[index].uv={{.25f,.25f}};
            legacy[index].uv={{{.25f,.25f},{.25f,.25f},{.25f,.25f}}};
            simple[index].color=pbr[index].color=legacy[index].color={{204,179,230,192}};
            pbr[index].tangent=legacy[index].tangent={{1,0,0,1}};
            simple[index].weights=pbr[index].weights=legacy[index].weights={{.25f,0,0,0}};
        }
        state.minimumAlpha=.004f;state.cullMode=AlphaBlendCullMode::None;
        state.fullbright=false;state.blendEnabled=true;state.depthWrite=false;
        if(family==Family::Particle)
        {
            state.particle=true;state.useLitParticles=true;state.hasLocalLights=true;
        }
        GrassDrawMatrices matrices;
        for(unsigned index=0;index<4;++index)
            matrices.modelViewProjection[index*5]=matrices.modelView[index*5]=1;
        for(unsigned index=0;index<3;++index)matrices.normalTransform[index*5]=1;
        matrices.modelView[11]=-1.5f;
        if(family==Family::AvatarRgb || family==Family::AvatarDepth)
        {
            state.avatarSkin.enabled=true;state.hasLocalLights=true;
            for(unsigned joint=0;joint<15;++joint)
            {
                state.avatarSkin.palette[joint]={{1,0,0,0}};
                state.avatarSkin.palette[joint+15]={{0,1,0,0}};
                state.avatarSkin.palette[joint+30]={{0,0,1,0}};
            }
            state.colorWriteMask=family==Family::AvatarRgb?7:0;
            state.depthWrite=family==Family::AvatarDepth;
        }
        view.width=view.height=side;view.matrices.push_back(matrices);
    }
    AlphaBlendSnapshot simpleSnapshot() const
    {
        AlphaBlendDrawSource source;source.state=state;
        source.geometry.resource=8111;source.geometry.revision=1;
        source.geometry.vertices=simple.data();source.geometry.vertexCount=simple.size();
        source.geometry.indices=indices.data();source.geometry.indexCount=indices.size();
        source.geometry.texture=&textures[0];
        AlphaBlendSnapshot result;
        check(result.capture({frameNumber,1,8121,1},&source,1)==GrassCheck::Ready,
            "owned simple/particle/avatar forward binding source");return result;
    }
    PbrAlphaSnapshot pbrSnapshot() const
    {
        PbrAlphaDrawSource source;source.resource=8112;source.revision=1;source.state=state;
        source.vertices=pbr.data();source.vertexCount=pbr.size();source.indices=indices.data();source.indexCount=indices.size();
        source.material.metallicFactor=.5f;source.material.roughnessFactor=roughness;
        for(unsigned index=0;index<4;++index)source.textures[index]=&textures[index];
        PbrAlphaSnapshot result;
        check(result.capture({frameNumber,1,8122,1},&source,1)==GrassCheck::Ready,
            "owned PBR forward binding source");return result;
    }
    LegacyAlphaSnapshot legacySnapshot() const
    {
        LegacyAlphaDrawSource source;source.resource=8113;source.revision=1;source.state=state;
        source.vertices=legacy.data();source.vertexCount=legacy.size();source.indices=indices.data();source.indexCount=indices.size();
        // Use the same analytically exact LOD2.25 as the opaque binding
        // fixture. Perfect legacy environment (LOD0) is not claimed here.
        source.material.envIntensity=0;source.material.specularColor={{.7f,.6f,.5f,1-roughness}};
        for(unsigned index=0;index<3;++index)source.textures[index]=&textures[index];
        LegacyAlphaSnapshot result;
        check(result.capture({frameNumber,1,8123,1},&source,1)==GrassCheck::Ready,
            "owned legacy forward binding source");return result;
    }
};

struct Target
{
    Com<ID3D12Resource> color,depth,depthSeed;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT depthFootprint{};
    Com<ID3D12DescriptorHeap> rtv,dsv;
    explicit Target(ID3D12Device* device)
    {
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=desc.Height=side;desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE clear{};clear.Format=desc.Format;
        std::copy(background.begin(),background.end(),clear.Color);
        check(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_RENDER_TARGET,&clear,IID_PPV_ARGS(&color))),"forward HDR target");
        desc.Format=DXGI_FORMAT_R32_TYPELESS;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        clear={};clear.Format=DXGI_FORMAT_D32_FLOAT;clear.DepthStencil.Depth=1;
        check(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_DEPTH_WRITE,&clear,IID_PPV_ARGS(&depth))),"forward depth target");
        // Author the two depth regions as original fixture data. Two distinct
        // fast-clear values on one DSV would emit a mismatch warning; the copy
        // preserves the same .25/1 occlusion without broadening debug policy.
        UINT64 seedBytes=0;device->GetCopyableFootprints(&desc,0,1,0,&depthFootprint,nullptr,nullptr,&seedBytes);
        D3D12_RESOURCE_DESC seed{};seed.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        seed.Width=seedBytes;seed.Height=seed.DepthOrArraySize=seed.MipLevels=1;
        seed.SampleDesc.Count=1;seed.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        check(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&seed,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&depthSeed))),"authored forward occlusion upload");
        void* mapped=nullptr;D3D12_RANGE empty{};
        check(SUCCEEDED(depthSeed->Map(0,&empty,&mapped)),"map original forward depth regions");
        std::memset(mapped,0,static_cast<std::size_t>(seedBytes));
        for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x) {
            const float value=x<side/2?.25f:1.f;
            std::memcpy(static_cast<std::uint8_t*>(mapped)+depthFootprint.Offset+
                y*depthFootprint.Footprint.RowPitch+x*sizeof(float),&value,sizeof(value));
        }
        D3D12_RANGE written{0,static_cast<SIZE_T>(seedBytes)};depthSeed->Unmap(0,&written);
        D3D12_DESCRIPTOR_HEAP_DESC descriptors{};descriptors.NumDescriptors=1;descriptors.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        check(SUCCEEDED(device->CreateDescriptorHeap(&descriptors,IID_PPV_ARGS(&rtv))),"forward RTV");
        descriptors.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        check(SUCCEEDED(device->CreateDescriptorHeap(&descriptors,IID_PPV_ARGS(&dsv))),"forward DSV");
        device->CreateRenderTargetView(color.Get(),nullptr,rtv->GetCPUDescriptorHandleForHeapStart());
        D3D12_DEPTH_STENCIL_VIEW_DESC depthView{};depthView.Format=DXGI_FORMAT_D32_FLOAT;
        depthView.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(depth.Get(),&depthView,dsv->GetCPUDescriptorHandleForHeapStart());
    }
    void clear(ID3D12GraphicsCommandList* list)
    {
        list->ClearRenderTargetView(rtv->GetCPUDescriptorHandleForHeapStart(),background.data(),0,nullptr);
        pf::transition(list,depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_DEST);
        D3D12_TEXTURE_COPY_LOCATION destination{};destination.pResource=depth.Get();
        destination.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION source{};source.pResource=depthSeed.Get();
        source.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;source.PlacedFootprint=depthFootprint;
        list->CopyTextureRegion(&destination,0,0,0,&source,nullptr);
        pf::transition(list,depth.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_DEPTH_WRITE);
    }
};

struct Recording
{
    std::unique_ptr<AlphaSceneRecording> recorder;
    bool native=false;unsigned uploads=0;
};
inline Recording create(ID3D12Device* device,Family family,const Fixture& fixture,
    const TerrainPbrLightingSnapshot& pbr,const ReflectionProbeGpuSourceInputs* environment,bool reject=false)
{
    InheritedSamplerScope samplerScope;
    TerrainLightingParameters lighting;lighting.sunlight={{0,0,0}};lighting.ambient={{0,0,0}};
    std::string diagnostics;HRESULT hr=E_UNEXPECTED;Recording result;
    if(family==Family::Pbr)
    {
        auto source=fixture.pbrSnapshot();auto recorder=std::make_unique<PbrAlphaSceneRecorder>();
        hr=recorder->create(device,source,fixture.view,lighting,&diagnostics,nullptr,&pbr,
            nullptr,nullptr,nullptr,nullptr,environment);
        result.native=recorder->nativeDefaultProbes();result.uploads=recorder->defaultProbeUploadCount();
        result.recorder=std::move(recorder);
    }
    else if(family==Family::Legacy)
    {
        auto source=fixture.legacySnapshot();auto recorder=std::make_unique<LegacyAlphaSceneRecorder>();
        hr=recorder->create(device,source,fixture.view,lighting,&diagnostics,nullptr,&pbr,
            nullptr,nullptr,nullptr,nullptr,environment);
        result.native=recorder->nativeDefaultProbes();result.uploads=recorder->defaultProbeUploadCount();
        result.recorder=std::move(recorder);
    }
    else
    {
        auto source=fixture.simpleSnapshot();auto recorder=std::make_unique<AlphaBlendSceneRecorder>();
        hr=recorder->create(device,source,fixture.view,lighting,&diagnostics,nullptr,&pbr,
            nullptr,nullptr,AlphaBlendTargetScope::MainScene,false,nullptr,nullptr,nullptr,false,environment);
        result.native=recorder->nativeDefaultProbes();result.uploads=recorder->defaultProbeUploadCount();
        result.recorder=std::move(recorder);
    }
    if(reject)
    {
        check(hr==E_INVALIDARG && !result.recorder->ready(),"forward mixed native/CPU banks reject before recording");
        ++forwardRuntimeMixedBankRejections;return result;
    }
    if(FAILED(hr))std::cerr<<"forward binding family="<<int(family)<<" hr=0x"<<std::hex<<hr<<std::dec<<" "<<diagnostics<<std::endl;
    check(SUCCEEDED(hr) && result.recorder->ready(),"actual forward recorder provider admitted");return result;
}

inline std::vector<std::uint8_t> compare(ID3D12Device* device,ID3D12CommandQueue* queue,
    const ReflectionProbeGpuSourceInputs& environment,float radianceMultiplier,float irradianceMultiplier,Family family)
{
    const auto radOwner=environment.radiance.artifact().owner(),irrOwner=environment.irradiance.artifact().owner();
    const auto radBaseline=radOwner.use_count(),irrBaseline=irrOwner.use_count();
    auto envelope=environment;auto nativePacket=packet(envelope,family==Family::Legacy);auto cpuPacket=nativePacket;
    cpuPacket.radiance=cpuCube(pf::resolution,pf::levelCount(pf::resolution),radianceMultiplier,8211);
    cpuPacket.irradiance=cpuCube(16,1,irradianceMultiplier,8212);
    check(cpuPacket.validFor(frameNumber),"forward original analytic CPU bank is independently valid");
    Fixture fixture(family,2.25f/static_cast<float>(environment.radiance.info().mipLevels-1));
    auto rejected=create(device,family,fixture,cpuPacket,&envelope,true);rejected.recorder.reset();
    auto native=create(device,family,fixture,nativePacket,&envelope);
    auto cpu=create(device,family,fixture,cpuPacket,nullptr);
    check(native.native && native.uploads==0 && !cpu.native &&
        cpu.uploads==unsigned(family==Family::Pbr || family==Family::Legacy?2:1),
        "actual native forward SRVs have zero uploads; CPU control retains its original upload count");
    Target nativeTarget(device),cpuTarget(device);CloudCommandContext commands;
    check(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),"forward caller command context");
    nativeTarget.clear(commands.list());cpuTarget.clear(commands.list());
    check(SUCCEEDED(native.recorder->record(commands.list(),nativeTarget.color.Get(),nativeTarget.depth.Get(),side,side)) &&
        SUCCEEDED(cpu.recorder->record(commands.list(),cpuTarget.color.Get(),cpuTarget.depth.Get(),side,side)),
        "actual native and CPU forward draws record on the caller list");
    pf::Readback nativeRead,cpuRead;
    pf::transition(commands.list(),nativeTarget.color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    pf::transition(commands.list(),cpuTarget.color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    nativeRead.record(device,commands.list(),nativeTarget.color.Get());cpuRead.record(device,commands.list(),cpuTarget.color.Get());
    CloudReadback nativeDepth,cpuDepth;
    pf::transition(commands.list(),nativeTarget.depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    pf::transition(commands.list(),cpuTarget.depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    check(SUCCEEDED(nativeDepth.create(device,nativeTarget.depth.Get(),side,side)) &&
        SUCCEEDED(nativeDepth.record(commands.list(),nativeTarget.depth.Get())) &&
        SUCCEEDED(cpuDepth.create(device,cpuTarget.depth.Get(),side,side)) &&
        SUCCEEDED(cpuDepth.record(commands.list(),cpuTarget.depth.Get())),"complete forward depth readbacks");
    pf::Gate held(device,queue);
    check(SUCCEEDED(commands.submit()) && commands.ready()==E_PENDING,"forward consumer is authoritatively pending behind its queue gate");
    nativePacket={};cpuPacket={};envelope={};fixture=Fixture(Family::Simple);
    check(radOwner.use_count()>radBaseline && irrOwner.use_count()>irrBaseline,
        "forward recorder retains native cube owners after caller packet/envelope release while pending");
    ++forwardRuntimePendingOwnershipChecks;
    held.release();check(SUCCEEDED(commands.wait(30000)),"forward consumer retires before images or owners are observed");
    const auto actual=nativeRead.read(true),reference=cpuRead.read(true);
    check(actual==reference && actual.size()==std::size_t(side)*side*8,
        "every forward output half RGBA bit equals the unchanged analytic CPU-provider path");
    forwardRuntimeExactHalfComponents+=side*side*4;
    bool visible=false;
    for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x)
    {
        float first=0,second=0;
        check(SUCCEEDED(nativeDepth.copyR32fPixel(x,y,first)) && SUCCEEDED(cpuDepth.copyR32fPixel(x,y,second)) &&
            std::isfinite(first) && first==second,"every forward native/CPU depth value is identical and finite");
        check(first==(x<side/2?.25f:(family==Family::AvatarDepth?.5f:1.f)),
            "actual forward occlusion and avatar-only depth writes preserve the original depth contract");
        const std::size_t pixel=(std::size_t(y)*side+x)*8;
        std::array<std::uint16_t,4> codes{};std::memcpy(codes.data(),actual.data()+pixel,8);
        const std::array<std::uint16_t,4> backgroundCodes{{0x3000,0x3400,0x3600,0x3900}};
        if(x<side/2 || family==Family::AvatarDepth)
            check(codes==backgroundCodes,"opaque depth or avatar color-mask preserves every background half component");
        else
        {
            visible|=codes[0]!=backgroundCodes[0] || codes[1]!=backgroundCodes[1] || codes[2]!=backgroundCodes[2];
            if(family==Family::AvatarRgb)check(codes[3]==backgroundCodes[3],"avatar RGB-only draw leaves destination alpha unchanged");
        }
    }
    if(family!=Family::AvatarDepth)check(visible,"actual forward RGB contributes on unoccluded pixels");
    if(family==Family::AvatarRgb || family==Family::AvatarDepth)++forwardRuntimeMaskChecks;
    native.recorder.reset();cpu.recorder.reset();
    check(radOwner.use_count()==radBaseline && irrOwner.use_count()==irrBaseline,
        "forward recorder releases its additional native ownership after its own fence and destruction");
    ++forwardRuntimeComparisons;return actual;
}
}

inline void forwardBindings(ID3D12Device* device,ID3D12CommandQueue* queue,
    const ReflectionProbeGpuSourceInputs& environment,float radianceMultiplier,float irradianceMultiplier)
{
    using namespace forward_binding_detail;
    check(environment.valid() && environment.irradiance.valid(),"forward campaign requires an actual complete native pair");
    for(Family family: {Family::Pbr,Family::Legacy,Family::Simple,Family::Particle,Family::AvatarRgb,Family::AvatarDepth})
    {
        const auto baseline=compare(device,queue,environment,radianceMultiplier,irradianceMultiplier,family);
        if(family==Family::Pbr || family==Family::Legacy)
        {
            auto noRadiance=environment;noRadiance.radianceScale=0;
            const auto control=compare(device,queue,noRadiance,radianceMultiplier,irradianceMultiplier,family);
            check(differentRgb(baseline,control),"forward PBR/legacy RGB decisively consumes native radiance");
            ++forwardRuntimeDecisiveControls;
        }
        if(family!=Family::AvatarDepth)
        {
            auto noIrradiance=environment;noIrradiance.irradianceScale=0;
            const auto control=compare(device,queue,noIrradiance,radianceMultiplier,irradianceMultiplier,family);
            check(differentRgb(baseline,control),"lit forward RGB decisively consumes native irradiance");
            ++forwardRuntimeDecisiveControls;
        }
    }
}
}
