// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

// Included after the binding fixture and its forward extension. This is an
// ordinary fullbright-shiny consumer test, not a stronger LOD0 filter oracle.
// The unchanged filter evidence permits GL<->analytic one packed unit and
// native<->GL one unit. Independently authored analytic endpoints therefore
// bracket two units. Every endpoint must produce the SAME exact half image as
// the nominal CPU provider before that image can certify the native binding.
// No readback is reused as a CPU asset, and no output tolerance is introduced.
#include "../firedodo_native_fullbright_shiny_scene.h"

namespace probe_binding_test
{
static unsigned shinyRuntimeComparisons=0,shinyRuntimeExactHalfComponents=0;
static unsigned shinyRuntimeEndpointCertifications=0,shinyRuntimeDecisiveControls=0;
static unsigned shinyRuntimePendingOwnershipChecks=0,shinyRuntimeMaskChecks=0;
static unsigned shinyRuntimePolicyRejections=0;

namespace shiny_binding_detail
{
using Target=forward_binding_detail::Target;

inline WaterProbeSnapshot analyticEndpoint(float multiplier,int units,Id resource)
{
    check(units>=-2 && units<=2,"shiny endpoint uses only the inherited one-plus-one packed-unit interval");
    const auto original=packedConstant(multiplier);
    std::array<float,3> value{};
    for(unsigned channel=0;channel<3;++channel)
    {
        const unsigned mantissa=channel==2?5u:6u;
        const int code=static_cast<int>(pf::channel(original,channel))+units;
        check(code>0 && code<static_cast<int>(31u<<mantissa),"original analytic endpoint stays normal finite packed HDR");
        const auto fraction=static_cast<unsigned>(code)&((1u<<mantissa)-1u);
        value[channel]=std::ldexp(1.f+static_cast<float>(fraction)/static_cast<float>(1u<<mantissa),
            (code>>mantissa)-15);
    }
    std::vector<WaterProbeMip> mips;
    for(unsigned level=0;level<pf::levelCount(pf::resolution);++level)
    {
        WaterProbeMip mip;mip.width=mip.height=pf::resolution>>level;
        mip.rgba.resize(std::size_t(mip.width)*mip.height*6*4);
        for(std::size_t pixel=0;pixel<mip.rgba.size()/4;++pixel)
        {
            std::copy(value.begin(),value.end(),mip.rgba.begin()+pixel*4);
            mip.rgba[pixel*4+3]=1;
        }
        mips.push_back(std::move(mip));
    }
    WaterProbeSnapshot result;
    check(result.capture(frameNumber,1,resource,1,std::move(mips))==WaterProbeCheck::Ready,
        "shiny CPU endpoint derives exclusively from original binary source assets and packed storage codes");
    return result;
}

struct Fixture
{
    std::array<GrassVertex,4> vertices{};
    std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    SkyTextureSnapshot texture;
    GrassFrameView view;
    FullbrightShinyDrawState state;
    bool rigged=false;
    Fixture(unsigned material,bool weighted,std::uint8_t mask):rigged(weighted)
    {
        check(material<2,"two original authored shiny material intensities");
        const float diffuse=material?.5f:1.f;
        texture=forward_binding_detail::texture(8501,{{diffuse,diffuse,diffuse,0}});
        const std::array<std::array<float,3>,4> positions{{
            {{-1,-1,.5f}},{{-1,1,.5f}},{{1,-1,.5f}},{{1,1,.5f}}}};
        for(unsigned at=0;at<4;++at)
        {
            vertices[at].position=positions[at];vertices[at].normal={{0,0,-1}};
            vertices[at].uv={{.25f,.25f}};
            vertices[at].color={{255,255,255,static_cast<std::uint8_t>(material?6:17)}};
            vertices[at].weights={{.25f,1.75f,0,0}};
        }
        // No culling is an actual supported material state. These normals make
        // the original Fresnel saturate at one everywhere, including both
        // independent skin paths, so every original pixel is certifiable.
        state.cullEnabled=false;state.blendEnabled=false;state.colorWriteMask=mask;
        GrassDrawMatrices matrices;
        for(unsigned at=0;at<4;++at)
            matrices.modelViewProjection[at*5]=matrices.modelView[at*5]=1;
        for(unsigned at=0;at<3;++at)matrices.normalTransform[at*5]=1;
        matrices.modelView[11]=-1.5f;
        if(rigged)
        {
            matrices.modelViewProjection[11]=1.5f;
            const std::array<float,12> joint{{1,0,0,0,0,1,0,0,0,0,1,0}};
            matrices.skin.joints={joint,joint};
        }
        view.width=view.height=side;view.matrices.push_back(matrices);
    }
    FullbrightShinySnapshot snapshot() const
    {
        FullbrightShinyDrawSource source;source.state=state;
        auto& geometry=source.geometry;
        geometry.resource=8511;geometry.revision=1;
        geometry.vertices=vertices.data();geometry.vertexCount=vertices.size();
        geometry.indices=indices.data();geometry.indexCount=indices.size();
        geometry.texture=&texture;geometry.skinned=rigged;
        for(unsigned at=0;at<4;++at)geometry.textureMatrix[at*5]=1;
        FullbrightShinySnapshot result;
        check(result.capture({frameNumber,1,8512,1},&source,1)==GrassCheck::Ready,
            "actual fullbright-shiny packet owns authored material/state/static-or-weighted geometry");
        return result;
    }
};

inline std::unique_ptr<FullbrightShinySceneRecorder> create(ID3D12Device* device,
    const Fixture& fixture,const TerrainPbrLightingSnapshot& pbr,
    const ReflectionProbeGpuSourceInputs* nativeDefaults)
{
    InheritedSamplerScope samplerScope;
    auto source=fixture.snapshot();auto result=std::make_unique<FullbrightShinySceneRecorder>();
    std::string diagnostic;
    const auto hr=result->create(device,source,fixture.view,&diagnostic,&pbr,nullptr,nativeDefaults);
    if(FAILED(hr))std::cerr<<"shiny binding hr=0x"<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    check(SUCCEEDED(hr) && result->ready() && result->drawCount()==1 &&
        result->reflectionDrawCount()==1 && result->riggedCount()==unsigned(fixture.rigged),
        "real fullbright-shiny recorder preserves material and skin policy");
    check(result->nativeDefaultProbes()==bool(nativeDefaults) &&
        result->defaultProbeUploadCount()==unsigned(nativeDefaults?0:1),
        "shiny native lease has zero cube uploads; unchanged CPU provider uploads exactly its sampled radiance");
    return result;
}

inline void negatives(ID3D12Device* device,const ReflectionProbeGpuSourceInputs& environment,
    float radianceMultiplier,float irradianceMultiplier)
{
    Fixture fixture(0,false,7);auto source=fixture.snapshot();
    const auto nativePacket=packet(environment);
    for(unsigned kind=0;kind<6;++kind)
    {
        auto inputs=environment;auto pbr=nativePacket;
        PbrProbeSnapshot spatial;
        const PbrProbeSnapshot* spatialPointer=nullptr;
        if(kind==0)pbr.radiance=cpuCube(pf::resolution,pf::levelCount(pf::resolution),radianceMultiplier,8520);
        if(kind==1)pbr.irradiance=cpuCube(16,1,irradianceMultiplier,8521);
        if(kind==2){inputs.irradiance={};inputs.irradianceScale=0;pbr.irradianceScale=0;}
        if(kind==3)inputs.irradiance=inputs.radiance;
        if(kind==4){pbr.probesEnabled=false;pbr.class2CpuSky=true;}
        if(kind==5)spatialPointer=&spatial;
        FullbrightShinySceneRecorder rejected;
        check(rejected.create(device,source,fixture.view,nullptr,&pbr,spatialPointer,&inputs)==E_INVALIDARG &&
            !rejected.ready() && !rejected.nativeDefaultProbes() && !rejected.defaultProbeUploadCount(),
            "shiny native path rejects CPU-bank mixing, missing/aliased IR, class2 and spatial overrides before GPU work");
        ++shinyRuntimePolicyRejections;
    }
}

inline std::vector<std::uint8_t> compare(ID3D12Device* device,ID3D12CommandQueue* queue,
    const ReflectionProbeGpuSourceInputs& environment,float radianceMultiplier,float irradianceMultiplier,
    unsigned material,bool rigged,std::uint8_t mask)
{
    const auto radOwner=environment.radiance.artifact().owner(),irrOwner=environment.irradiance.artifact().owner();
    const auto radBaseline=radOwner.use_count(),irrBaseline=irrOwner.use_count();
    auto envelope=environment;auto nativePacket=packet(envelope);
    Fixture fixture(material,rigged,mask);
    std::array<TerrainPbrLightingSnapshot,3> cpuPackets{{nativePacket,nativePacket,nativePacket}};
    std::array<std::unique_ptr<FullbrightShinySceneRecorder>,4> recorders;
    recorders[0]=create(device,fixture,nativePacket,&envelope);
    check(recorders[0]->defaultRadianceResource()==environment.radiance.resource(),
        "actual shiny SRV points to the producer-minted native radiance resource");
    for(unsigned at=0;at<3;++at)
    {
        cpuPackets[at].radiance=analyticEndpoint(radianceMultiplier,(static_cast<int>(at)-1)*2,8530+at);
        cpuPackets[at].irradiance=cpuCube(16,1,irradianceMultiplier,8540+at);
        check(cpuPackets[at].validFor(frameNumber),"independent shiny CPU endpoint provider is valid without native metadata");
        recorders[at+1]=create(device,fixture,cpuPackets[at],nullptr);
    }
    std::array<std::unique_ptr<Target>,4> targets;
    std::array<pf::Readback,4> colors;
    std::array<CloudReadback,4> depths;
    CloudCommandContext commands;
    check(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),"shiny caller-list context");
    for(unsigned at=0;at<4;++at)
    {
        targets[at]=std::make_unique<Target>(device);targets[at]->clear(commands.list());
        if(at==0)
        {
            check(recorders[at]->validateRecordTargets(commands.list(),envelope.radiance.resource(),
                targets[at]->depth.Get(),side,side)==E_INVALIDARG &&
                recorders[at]->validateRecordTargets(commands.list(),envelope.irradiance.resource(),
                targets[at]->depth.Get(),side,side)==E_INVALIDARG,
                "both retained native cube roles reject as draw targets before resource view creation");
        }
        check(SUCCEEDED(recorders[at]->record(commands.list(),targets[at]->color.Get(),targets[at]->depth.Get(),side,side)),
            "actual shiny draw and independent CPU providers record on the caller list");
        pf::transition(commands.list(),targets[at]->color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        colors[at].record(device,commands.list(),targets[at]->color.Get());
        pf::transition(commands.list(),targets[at]->depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        check(SUCCEEDED(depths[at].create(device,targets[at]->depth.Get(),side,side)) &&
            SUCCEEDED(depths[at].record(commands.list(),targets[at]->depth.Get())),"every shiny depth value retained for comparison");
    }
    pf::Gate held(device,queue);
    check(SUCCEEDED(commands.submit()) && commands.ready()==E_PENDING,"actual shiny consumer held before its authoritative fence");
    envelope={};nativePacket={};cpuPackets={};
    check(radOwner.use_count()>radBaseline && irrOwner.use_count()>irrBaseline,
        "pending shiny recorder retains both published cube owners after caller envelopes are released");
    ++shinyRuntimePendingOwnershipChecks;
    held.release();check(SUCCEEDED(commands.wait(30000)),"shiny consumers retire before observing original pixels or releasing owners");
    std::array<std::vector<std::uint8_t>,4> images;
    for(unsigned at=0;at<4;++at)images[at]=colors[at].read(true);
    check(images[1]==images[2] && images[2]==images[3],
        "both independently authored two-packed-unit endpoints certify the nominal CPU provider's exact half image");
    ++shinyRuntimeEndpointCertifications;
    check(images[0]==images[2] && images[0].size()==std::size_t(side)*side*8,
        "all native shiny half RGBA bits equal the endpoint-certified independent CPU-provider image");
    shinyRuntimeExactHalfComponents+=side*side*4;
    bool visible=false;
    const std::array<std::uint16_t,4> background{{0x3000,0x3400,0x3600,0x3900}};
    for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x)
    {
        float referenceDepth=0;
        check(SUCCEEDED(depths[0].copyR32fPixel(x,y,referenceDepth)) &&
            referenceDepth==(x<side/2?.25f:.5f),"shiny mask and skin paths preserve depth test and actual writes");
        for(unsigned at=1;at<4;++at)
        {
            float value=0;
            check(SUCCEEDED(depths[at].copyR32fPixel(x,y,value)) && value==referenceDepth,
                "every native and independent CPU shiny depth value is exactly equal");
        }
        std::array<std::uint16_t,4> codes{};
        std::memcpy(codes.data(),images[0].data()+(std::size_t(y)*side+x)*8,8);
        for(auto code:codes)check((code&0x7c00)!=0x7c00,"every original shiny half output component is finite");
        if(x<side/2 || !mask)check(codes==background,"depth occlusion or zero color mask preserves every background bit");
        else
        {
            visible|=codes[0]!=background[0] || codes[1]!=background[1] || codes[2]!=background[2];
            check(codes[3]==(mask==7?background[3]:0x3c00),"RGB-only shiny mask preserves destination alpha; RGBA writes the original one");
        }
    }
    if(mask)check(visible,"positive shiny source remains visible even though diffuse texture alpha is zero");
    ++shinyRuntimeMaskChecks;
    for(auto& recorder:recorders)recorder.reset();
    check(radOwner.use_count()==radBaseline && irrOwner.use_count()==irrBaseline,
        "shiny recorder releases both additional native leases only after its fence and destruction");
    ++shinyRuntimeComparisons;return images[0];
}
}

inline void shinyBindings(ID3D12Device* device,ID3D12CommandQueue* queue,
    const ReflectionProbeGpuSourceInputs& environment,float radianceMultiplier,float irradianceMultiplier)
{
    using namespace shiny_binding_detail;
    check(environment.matchesDevice(device) && environment.irradiance.valid() &&
        environment.radiance.info().kind==ReflectionProbeArtifactKind::Radiance &&
        environment.radiance.info().generation==environment.irradiance.info().generation,
        "shiny campaign requires the actual completed same-generation native pair");
    negatives(device,environment,radianceMultiplier,irradianceMultiplier);
    for(unsigned material=0;material<2;++material)for(std::uint8_t mask:{std::uint8_t(0),std::uint8_t(7),std::uint8_t(15)})
    {
        std::vector<std::uint8_t> staticImage;
        for(bool rigged:{false,true})
        {
            const auto baseline=compare(device,queue,environment,radianceMultiplier,irradianceMultiplier,material,rigged,mask);
            if(!rigged)staticImage=baseline;
            else check(staticImage==baseline,"identical original skin palettes preserve every static and weighted shiny output bit");
            if(mask)
            {
                auto noRadiance=environment;noRadiance.radianceScale=0;
                const auto control=compare(device,queue,noRadiance,radianceMultiplier,irradianceMultiplier,material,rigged,mask);
                check(differentRgb(baseline,control),"shiny LOD0 native radiance contributes decisively at both authored material intensities");
                ++shinyRuntimeDecisiveControls;
            }
        }
    }
}
}
