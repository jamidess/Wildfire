// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

// Runtime source-cache coverage. The actual source has RGBA8/RGBA8/RGBA16 UNORM
// material planes and D24 depth; it is deliberately not an ordinary HDR draw.
// CPU controls contain independently authored original binary cube assets.
// No observed GPU pixel is reused as an input and no comparison bound changes.
#include "../firedodo_native_impostor_atlas.h"
#include "../firedodo_impostor_generation_capture.h"
#include <dxgi1_4.h>

namespace probe_binding_test
{
static unsigned impostorRuntimeComparisons=0,impostorRuntimeExactU16Components=0;
static unsigned impostorRuntimeExactByteComponents=0,impostorRuntimeDepthPixels=0;
static unsigned impostorRuntimeDecisiveControls=0,impostorRuntimePendingOwnershipChecks=0;
static unsigned impostorRuntimePolicyRejections=0,impostorRuntimeSourceCameraChecks=0;
static unsigned impostorRuntimePostPasses=0,impostorRuntimeRadianceInvariantControls=0;
static unsigned impostorRuntimeCollectorPairs=0;
static unsigned impostorRuntimeRetiredWitnessChecks=0;

namespace impostor_binding_detail
{
using Matrix=std::array<float,16>;
constexpr Matrix sourceProjectionGL{{1,0,0,0, 0,1,0,0, 0,0,-1,0, 0,0,-1,1}};
// Row-major native projection of that same orthographic GL source camera.
constexpr Matrix sourceProjectionNative{{1,0,0,0, 0,1,0,0, 0,0,-.5f,0, 0,0,0,1}};
constexpr std::array<float,9> sourceRotation{{0,0,1, 0,1,0, -1,0,0}};

struct Readback
{
    Com<ID3D12Resource> buffer;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 bytes=0;
    unsigned pixelBytes=0;
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES original,unsigned stride)
    {
        check(resource && (stride==4 || stride==8),"actual atlas readback resource and storage width");
        const auto desc=resource->GetDesc();
        check(desc.Width==side && desc.Height==side,"actual atlas readback retains the complete source extent");
        pixelBytes=stride;
        device->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&bytes);
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC target{};target.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        target.Width=bytes;target.Height=target.DepthOrArraySize=target.MipLevels=1;
        target.SampleDesc.Count=1;target.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        check(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&target,
            D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&buffer))),"whole source plane/depth readback allocation");
        if(original!=D3D12_RESOURCE_STATE_COPY_SOURCE)
            pf::transition(list,resource,original,D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=resource;
        from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        to.pResource=buffer.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;to.PlacedFootprint=footprint;
        list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        if(original!=D3D12_RESOURCE_STATE_COPY_SOURCE)
            pf::transition(list,resource,D3D12_RESOURCE_STATE_COPY_SOURCE,original);
    }
    std::vector<std::uint8_t> read() const
    {
        check(buffer && bytes && pixelBytes,"only allocated retired atlas observations are mapped");
        void* mapped=nullptr;D3D12_RANGE range{0,static_cast<SIZE_T>(bytes)};
        check(SUCCEEDED(buffer->Map(0,&range,&mapped)) && mapped,"map actual complete source observation");
        std::vector<std::uint8_t> result(std::size_t(side)*side*pixelBytes);
        for(unsigned row=0;row<side;++row)
            std::memcpy(result.data()+std::size_t(row)*side*pixelBytes,
                static_cast<const std::uint8_t*>(mapped)+footprint.Offset+
                std::size_t(row)*footprint.Footprint.RowPitch,std::size_t(side)*pixelBytes);
        D3D12_RANGE empty{};buffer->Unmap(0,&empty);return result;
    }
};

inline ImpostorGenerationSource source(const TerrainPbrLightingSnapshot& pbr,
    const std::array<ImpostorModernSourceNativeInputs,2>& native)
{
    ImpostorGenerationSource result;result.identity={8801,8802,1,8803};
    std::array<AvatarVertex,4> vertices{};
    const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    const std::array<std::array<float,3>,4> positions{{
        {{-1,-1,0}},{{-1,1,0}},{{1,-1,0}},{{1,1,0}}}};
    for(unsigned at=0;at<4;++at)
    {
        vertices[at].position=positions[at];vertices[at].normal={{0,0,1}};
        vertices[at].uv={{.25f,.25f}};vertices[at].weight=.25f;
    }
    auto image=forward_binding_detail::texture(8811,{{.2f,.3f,.4f,1}});
    AvatarDrawSource body;body.resource=8812;body.revision=1;body.body=true;
    body.vertices=vertices.data();body.vertexCount=vertices.size();
    body.indices=indices.data();body.indexCount=indices.size();body.texture=&image;
    body.state.scope=AvatarDrawScope::ImpostorGeneration;body.state.cullEnabled=false;
    check(result.avatar.capture({frameNumber,1,8813,1},&body,1)==GrassCheck::Ready,
        "actual deep-owned deferred avatar body source");
    AvatarDrawMatrices pose;pose.body=true;pose.modelViewProjection=sourceProjectionNative;
    pose.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
    for(unsigned joint=0;joint<15;++joint)
    {
        pose.palette[joint]={{1,0,0,0}};pose.palette[joint+15]={{0,1,0,0}};
        pose.palette[joint+30]={{0,0,1,-1.6f}};
    }
    result.view.width=result.view.height=side;result.view.matrices.push_back(pose);
    result.census.complete=true;result.census.opaqueBodyDraws=1;
    result.census.postDeferredEyeDraws=result.census.postDeferredRepeatEyeDraws=1;
    result.hasAvatarPost=true;
    for(unsigned pass=0;pass<2;++pass)
    {
        forward_binding_detail::Fixture eye(forward_binding_detail::Family::AvatarRgb);
        eye.textures[0]=forward_binding_detail::texture(8820+pass,
            pass?std::array<float,4>{{.37f,.71f,.49f,.8f}}:std::array<float,4>{{.83f,.46f,.67f,.8f}});
        for(auto& vertex:eye.simple)
        {
            vertex.position[0]=vertex.position[0]*.5f+(pass?.5f:-.5f);
            vertex.position[2]=0;
        }
        for(unsigned joint=0;joint<15;++joint)
            eye.state.avatarSkin.palette[joint+30]={{0,0,1,-1}};
        eye.view.matrices[0].modelViewProjection=sourceProjectionNative;
        eye.state.depthWrite=true;eye.state.blendEnabled=false;
        auto& output=result.avatarPost[pass];output.avatar=eye.simpleSnapshot();output.view=eye.view;
        output.lighting.sunlight={{0,0,0}};output.lighting.ambient={{0,0,0}};
        output.hasPbr=true;output.pbr=pbr;output.nativeInputs=native[pass];
    }
    check(result.valid(),"complete actual source generation with two separately owned physical post invocations");
    return result;
}

inline TerrainPbrLightingSnapshot sourcePacket(const ReflectionProbeGpuSourceInputs& environment)
{
    auto result=packet(environment);
    result.environmentTransform=sourceRotation;
    result.inverseProjection=terrainLightingInverseProjection(sourceProjectionGL);
    result.defaultProbeCenterEye={{.375f,-.625f,-1.25f}};
    check(result.environmentTransform!=packet(environment).environmentTransform &&
        result.inverseProjection!=packet(environment).inverseProjection,
        "source packet keeps its own rotated eye and inverse projection instead of main camera metadata");
    return result;
}

inline void reject(ID3D12Device* device,ID3D12CommandQueue* queue,const ImpostorGenerationSource& invalid)
{
    NativeImpostorAtlas atlas;
    check(!invalid.valid() && atlas.create(device,queue,invalid)==E_INVALIDARG,
        "invalid native source dependency rejects before native atlas allocation or recording");
    ++impostorRuntimePolicyRejections;
}

inline ImpostorGenerationPostInputs postInputs(const ImpostorAvatarAlphaPass& pass)
{
    ImpostorGenerationPostInputs result;result.lighting=pass.lighting;
    result.hasPbr=pass.hasPbr;result.pbr=pass.pbr;result.nativeInputs=pass.nativeInputs;
    return result;
}

inline void collectorPair(const ImpostorGenerationSource& original,
    const ImpostorGenerationPostInputs& first,const ImpostorGenerationPostInputs& second,bool accepted)
{
    ImpostorGenerationCapture capture;const auto cookie=std::uintptr_t(8891);
    check(capture.arm(frameNumber,original.identity.backend) &&
        capture.begin(original.identity,cookie,{1,1,1},{side,side}) &&
        capture.beginPass(ImpostorGenerationCapturePass::DeferredRigid) && capture.endPass(0) &&
        capture.beginPass(ImpostorGenerationCapturePass::DeferredBody),
        "actual collector begins source ticket and physical deferred prefix");
    const auto& bank=original.avatar;const auto& draw=bank.draws()[0];
    AvatarDrawSource body;body.resource=draw.resource;body.revision=draw.revision;body.body=true;
    body.vertices=bank.vertices().data()+draw.firstVertex;body.vertexCount=draw.vertexCount;
    body.indices=bank.indices().data()+draw.firstIndex;body.indexCount=draw.indexCount;
    body.texture=&bank.textures()[draw.textureIndex];body.state=bank.states()[0];
    check(capture.deferredDraw(cookie,1,body,original.view.matrices[0]) && capture.endPass(1) &&
        capture.beginPass(ImpostorGenerationCapturePass::DeferredNoop) && capture.endPass(0) &&
        capture.beginPass(ImpostorGenerationCapturePass::Post0,&first),
        "actual collector admits the first immutable source provider after all deferred phases");
    const auto physical=[&](unsigned pass,Id serial)
    {
        const auto& observed=original.avatarPost[pass];const auto& geometry=observed.avatar.geometry();
        const auto& selected=geometry.draws()[0];AlphaBlendDrawSource source;
        source.state=observed.avatar.states()[0];source.geometry.resource=selected.resource;
        source.geometry.revision=selected.revision;
        source.geometry.vertices=geometry.vertices().data()+selected.firstVertex;
        source.geometry.vertexCount=selected.vertexCount;
        source.geometry.indices=geometry.indices().data()+selected.firstIndex;
        source.geometry.indexCount=selected.indexCount;
        source.geometry.texture=&geometry.textures()[selected.textureIndex];
        source.geometry.model=selected.model;source.geometry.textureMatrix=selected.textureMatrix;
        source.geometry.alphaCutoff=selected.alphaCutoff;source.geometry.skinned=selected.skinned;
        return capture.postDraw(cookie,serial,source,observed.view.matrices[0]) && capture.endPass(1);
    };
    check(physical(0,2),"actual collector owns the complete physical Post0 draw");
    check(capture.beginPass(ImpostorGenerationCapturePass::Post1,&second)==accepted,
        "actual collector rejects provider/control-block mutation at Post1 without an elapsed-time exception");
    if(!accepted)
    {
        check(!capture.ready() && !capture.diagnostic().empty(),"rejected source cannot publish a partial generation");
        ++impostorRuntimePolicyRejections;return;
    }
    check(physical(1,3) && capture.finish(original.identity,cookie,original.census),
        "actual collector seals both physical post invocations and full source census");
    ImpostorGenerationSource output;
    check(capture.take(output) && output.valid() &&
        output.avatarPost[0].nativeInputs.samePublication(output.avatarPost[1].nativeInputs) &&
        output.avatarPost[1].pbr.irradianceScale==second.pbr.irradianceScale,
        "collector output preserves publication identity and each actual invocation's own effective scale");
    ++impostorRuntimeCollectorPairs;
}

inline void negatives(ID3D12Device* device,ID3D12CommandQueue* queue,
    const ReflectionProbeGpuSourceInputs& environment,
    const std::shared_ptr<const ReflectionProbePublishedGeneration>& published)
{
    ImpostorModernSourceNativeInputs first;
    check(makeImpostorModernSourceNativeInputs(device,environment,published,first),
        "source factory accepts only actual completed native publication");
    auto original=source(sourcePacket(environment),{{first,first}});
    auto bad=original;bad.avatarPost[0].pbr.radiance=cpuCube(pf::resolution,
        pf::levelCount(pf::resolution),2,8831);reject(device,queue,bad);
    bad=original;bad.avatarPost[0].nativeInputs={};reject(device,queue,bad);
    bad=original;bad.avatarPost[0].lighting.classicMode=1;reject(device,queue,bad);
    bad=original;bad.avatarPost[1].pbr.irradianceScale+=.125f;reject(device,queue,bad);
    auto forged=std::make_shared<ReflectionProbePublishedGeneration>(*published);++forged->generation;
    ImpostorModernSourceNativeInputs rejected;
    check(!makeImpostorModernSourceNativeInputs(device,environment,forged,rejected) && rejected.empty(),
        "different publication generation cannot seal an actual source lease");++impostorRuntimePolicyRejections;
    auto wrongRole=environment;wrongRole.radiance=environment.irradiance;
    check(!makeImpostorModernSourceNativeInputs(device,wrongRole,published,rejected) && rejected.empty(),
        "irradiance cannot impersonate the radiance role");++impostorRuntimePolicyRejections;
    auto copiedPublication=std::make_shared<ReflectionProbePublishedGeneration>(*published);
    ImpostorModernSourceNativeInputs copied;
    check(makeImpostorModernSourceNativeInputs(device,environment,copiedPublication,copied),
        "authentic retained images can create a separately identified immutable source envelope");
    bad=original;bad.avatarPost[1].nativeInputs=copied;reject(device,queue,bad);
    const auto& pass=original.avatarPost[0];std::string diagnostic;
    AlphaBlendSceneRecorder mainRejected;
    check(mainRejected.create(device,pass.avatar,pass.view,pass.lighting,&diagnostic,nullptr,&pass.pbr,
        nullptr,nullptr,AlphaBlendTargetScope::MainScene,false,nullptr,nullptr,nullptr,false,
        &environment,&first)==E_INVALIDARG && !mainRejected.ready(),
        "source capability cannot masquerade as an ordinary main-view draw");++impostorRuntimePolicyRejections;
    AlphaBlendSceneRecorder unsealed;
    check(unsealed.create(device,pass.avatar,pass.view,pass.lighting,&diagnostic,nullptr,&pass.pbr,
        nullptr,nullptr,AlphaBlendTargetScope::ImpostorAvatarAlpha,false,nullptr,nullptr,nullptr,false,
        &environment,nullptr)==E_INVALIDARG && !unsealed.ready(),
        "raw native envelope alone cannot bypass source capability admission");++impostorRuntimePolicyRejections;
    // Obtain a genuinely different device identity without recording any work
    // on it. The campaign's original device is the hardware device; the WARP
    // device is used solely for this negative native ownership check.
    Com<IDXGIFactory4> factory;Com<IDXGIAdapter> warp;Com<ID3D12Device> foreign;
    check(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp))) &&
        SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))) &&
        foreign.Get()!=device,"real foreign-device source ownership negative fixture");
    check(!makeImpostorModernSourceNativeInputs(foreign.Get(),environment,published,rejected) && rejected.empty(),
        "actual foreign device cannot seal hardware publication resources");++impostorRuntimePolicyRejections;

    // Exercise the actual portable collector, not only its completed source
    // validator. Source publication identity must survive both physical passes.
    auto nativePost=postInputs(original.avatarPost[0]);auto cpuPost=nativePost;
    cpuPost.nativeInputs={};
    cpuPost.pbr.radiance=cpuCube(pf::resolution,pf::levelCount(pf::resolution),2,8832);
    cpuPost.pbr.irradiance=cpuCube(16,1,1,8833);
    collectorPair(original,nativePost,cpuPost,false);
    collectorPair(original,cpuPost,nativePost,false);
    auto replaced=nativePost;replaced.nativeInputs=copied;
    collectorPair(original,nativePost,replaced,false);
    auto mismatched=nativePost;mismatched.pbr.irradianceScale+=.125f;
    collectorPair(original,nativePost,mismatched,false);
    auto rescaled=environment;rescaled.irradianceScale*=.5f;rescaled.radianceScale*=.75f;
    auto second=nativePost;second.pbr=sourcePacket(rescaled);
    check(makeImpostorModernSourceNativeInputs(device,rescaled,published,second.nativeInputs),
        "second actual invocation may observe different scales of the same immutable publication");
    collectorPair(original,nativePost,second,true);
    collectorPair(original,cpuPost,cpuPost,true);
}

inline std::vector<std::uint8_t> compare(ID3D12Device* device,ID3D12CommandQueue* queue,
    const ReflectionProbeGpuSourceInputs& environment,
    const std::shared_ptr<const ReflectionProbePublishedGeneration>& published,
    float radianceMultiplier,float irradianceMultiplier)
{
    const auto radOwner=environment.radiance.artifact().owner(),irrOwner=environment.irradiance.artifact().owner();
    const auto radBaseline=radOwner.use_count(),irrBaseline=irrOwner.use_count();
    auto envelope=environment;auto nativePacket=sourcePacket(envelope);auto cpuPacket=nativePacket;
    cpuPacket.radiance=cpuCube(pf::resolution,pf::levelCount(pf::resolution),radianceMultiplier,8841);
    cpuPacket.irradiance=cpuCube(16,1,irradianceMultiplier,8842);
    check(cpuPacket.validFor(frameNumber),"source CPU reference owns independently authored original binary banks");
    std::array<ImpostorModernSourceNativeInputs,2> native;
    for(auto& pass:native)
        check(makeImpostorModernSourceNativeInputs(device,envelope,published,pass),
            "each physical source invocation owns the same actual native publication");
    auto nativeSource=source(nativePacket,native),cpuSource=source(cpuPacket,{});
    for(unsigned pass=0;pass<2;++pass)
    {
        const auto& observed=nativeSource.avatarPost[pass];
        check(observed.nativeInputs.validFor(frameNumber,observed.pbr) &&
            observed.pbr.environmentTransform==sourceRotation &&
            observed.pbr.inverseProjection==terrainLightingInverseProjection(sourceProjectionGL) &&
            observed.view.matrices[0].modelViewProjection==sourceProjectionNative,
            "actual source eye, inverse projection and linked draw projection survive generation ownership");
        ++impostorRuntimeSourceCameraChecks;
    }
    NativeImpostorAtlas nativeAtlas,cpuAtlas;std::string diagnostic;
    InheritedSamplerScope samplerScope;
    auto hr=nativeAtlas.create(device,queue,nativeSource,&diagnostic);
    if(FAILED(hr))std::cerr<<"impostor native source create hr=0x"<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    check(SUCCEEDED(hr) && SUCCEEDED(cpuAtlas.create(device,queue,cpuSource,&diagnostic)) &&
        SUCCEEDED(nativeAtlas.record()) && SUCCEEDED(cpuAtlas.record()),
        "actual native/CPU source atlas recorders execute body and both physical alpha passes");
    std::array<Readback,4> actualRead,referenceRead;
    const std::array<DXGI_FORMAT,3> formats{{DXGI_FORMAT_R8G8B8A8_UNORM,
        DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R16G16B16A16_UNORM}};
    for(unsigned plane=0;plane<3;++plane)
    {
        check(nativeAtlas.output(plane)->GetDesc().Format==formats[plane] &&
            cpuAtlas.output(plane)->GetDesc().Format==formats[plane],
            "source comparison uses each actual original material storage format");
        actualRead[plane].record(device,nativeAtlas.readbackCommands(),nativeAtlas.output(plane),
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,plane==2?8:4);
        referenceRead[plane].record(device,cpuAtlas.readbackCommands(),cpuAtlas.output(plane),
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,plane==2?8:4);
    }
    actualRead[3].record(device,nativeAtlas.readbackCommands(),nativeAtlas.depthOutput(),nativeAtlas.depthOutputState(),4);
    referenceRead[3].record(device,cpuAtlas.readbackCommands(),cpuAtlas.depthOutput(),cpuAtlas.depthOutputState(),4);
    pf::Gate held(device,queue);
    check(SUCCEEDED(nativeAtlas.submit()) && SUCCEEDED(cpuAtlas.submit()) &&
        nativeAtlas.ready()==E_PENDING && cpuAtlas.ready()==E_PENDING,
        "both actual source submissions remain pending behind the authoritative queue gate");
    check(nativeAtlas.image().retiredSourceWitness().empty() &&
        nativeAtlas.image().retiredSourcePacket()==nullptr &&
        !ImpostorRetiredSourceWitness{}.matches(nativeSource),
        "pending source cannot mint an admission witness or expose a retired source packet");
    ++impostorRuntimeRetiredWitnessChecks;
    nativePacket={};cpuPacket={};nativeSource={};cpuSource={};native={};envelope={};
    check(radOwner.use_count()>radBaseline && irrOwner.use_count()>irrBaseline,
        "source recorders retain native resources after all caller packets and capabilities are released while pending");
    ++impostorRuntimePendingOwnershipChecks;
    held.release();check(SUCCEEDED(nativeAtlas.wait(30000)) && SUCCEEDED(cpuAtlas.wait(30000)),
        "source observations and release occur only after authoritative atlas fences retire");
    const auto image=nativeAtlas.image();
    check(image.valid() && image.nativeDefaultProbePostPasses()==2 &&
        image.nativeDefaultProbeRevision(0).generation==published->generation &&
        image.nativeDefaultProbeRevision(1).generation==published->generation,
        "retired atlas publishes the two value-only native source publication revisions");
    impostorRuntimePostPasses+=2;
    const auto retired=image.retiredSourceWitness();const auto* retained=image.retiredSourcePacket();
    check(!retired.empty() && retained && !retained->valid() && retired.matches(*retained) &&
        retained->avatarPost[0].nativeInputs.empty() && retained->avatarPost[1].nativeInputs.empty(),
        "sealed retired witness admits the exact previously accepted source after transient native inputs are released");
    ++impostorRuntimeRetiredWitnessChecks;
    const auto copiedRetired=*retained;
    check(!retired.matches(copiedRetired) && !ImpostorRetiredSourceWitness{}.matches(*retained),
        "neither a byte-identical copied source nor a default capability can borrow retired admission");
    ++impostorRuntimeRetiredWitnessChecks;
    check(radOwner.use_count()==radBaseline && irrOwner.use_count()==irrBaseline,
        "retired atlas releases transient probe resources even without shadows while cached image stays valid");
    std::vector<std::uint8_t> color;
    for(unsigned plane=0;plane<3;++plane)
    {
        auto actual=actualRead[plane].read();const auto reference=referenceRead[plane].read();
        check(actual==reference,"all actual source material components exactly match the original analytic CPU provider");
        if(plane==2)impostorRuntimeExactU16Components+=side*side*4;
        else impostorRuntimeExactByteComponents+=side*side*4;
        if(!plane)color=std::move(actual);
    }
    const auto actualDepth=actualRead[3].read(),referenceDepth=referenceRead[3].read();
    for(std::size_t pixel=0;pixel<std::size_t(side)*side;++pixel)
    {
        std::uint32_t actual=0,reference=0;
        std::memcpy(&actual,actualDepth.data()+pixel*4,4);
        std::memcpy(&reference,referenceDepth.data()+pixel*4,4);
        check((actual&0xffffffu)==(reference&0xffffffu) && (actual&0xffffffu)<0xffffffu,
            "every actual source D24 depth is exactly equal and covered; unused stencil bits are not depth evidence");
        ++impostorRuntimeDepthPixels;
        check(color[pixel*4+3]==255,"actual source final mask marks every depth-covered pixel opaque");
    }
    ++impostorRuntimeComparisons;return color;
}
}

inline void impostorBindings(ID3D12Device* device,ID3D12CommandQueue* queue,
    const ReflectionProbeGpuSourceInputs& environment,
    const std::shared_ptr<const ReflectionProbePublishedGeneration>& published,
    float radianceMultiplier,float irradianceMultiplier)
{
    using namespace impostor_binding_detail;
    check(environment.valid() && published,"impostor runtime requires an actual retired complete publication");
    negatives(device,queue,environment,published);
    const auto original=compare(device,queue,environment,published,radianceMultiplier,irradianceMultiplier);
    auto noIrradiance=environment;noIrradiance.irradianceScale=0;
    const auto dark=compare(device,queue,noIrradiance,published,radianceMultiplier,irradianceMultiplier);
    for(unsigned half=0;half<2;++half)
    {
        bool different=false;
        for(unsigned y=0;y<side;++y)for(unsigned x=half*side/2;x<(half+1)*side/2;++x)
        {
            const auto pixel=(std::size_t(y)*side+x)*4;
            different|=std::memcmp(original.data()+pixel,dark.data()+pixel,3)!=0;
        }
        check(different,"each physical source alpha pass decisively consumes native irradiance in its own region");
        ++impostorRuntimeDecisiveControls;
    }
    auto noRadiance=environment;noRadiance.radianceScale=0;
    check(original==compare(device,queue,noRadiance,published,radianceMultiplier,irradianceMultiplier),
        "actual avatar-alpha source shader uses IR only; no radiance contribution is invented");
    ++impostorRuntimeRadianceInvariantControls;
}
}
