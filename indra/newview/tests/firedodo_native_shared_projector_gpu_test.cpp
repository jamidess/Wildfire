// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// One immutable native upload bank is shared by every common lighting layer.
// Unchanged batch/material/caster fixtures remain the independent reference.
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
#include "../firedodo_native_spot_projector_resources.h"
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
namespace shared_projector_frozen
{
#include "firedodo_native_spot_light_batch_gpu_test.cpp"
}
namespace shared_projector_test
{
using namespace firedodo_native;
namespace batch=shared_projector_frozen::multi_projector_test;
namespace frozen=batch::frozen;
namespace base=batch::base;
namespace infra=batch::infra;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
constexpr unsigned side=batch::side,pixels=batch::pixels;
using Image=batch::Image;
using Bank=TerrainSpotProjectorResources;
using SharedBank=std::shared_ptr<const Bank>;
std::size_t cpuChecks=0;
static void check(bool value,const char* message) { ++cpuChecks; require(value,message); }

static TerrainSpotLightSnapshot cpuPacket()
{
    TerrainSpotLightSnapshot p; p.inverseProjection=base::inverse();
    for(unsigned n=0;n<3;++n)
    {
        auto source=frozen::spots(n%2,p.inverseProjection);
        p.lights.push_back(source.lights.front()); p.projectors.push_back(batch::image(n));
        p.lights.back().projectorParameters[3]=n==2?-1.f:.125f+.125f*float(n);
        p.bindings.push_back({n,n==2?-1:static_cast<std::int32_t>(2+n)});
    }
    require(p.valid(),"portable strict bank-matching fixture"); return p;
}
static void cpuCases()
{
    const auto p=cpuPacket(); auto copy=p;
    check(sameTerrainSpotLightSnapshot(p,p),"canonical valid packet matches itself without requiring a GPU");
    check(sameTerrainSpotLightSnapshot(p,copy),"external deep packet copy matches every light/routing/sampler/mip byte");
    const auto reject=[&](const TerrainSpotLightSnapshot& candidate) {
        check(!sameTerrainSpotLightSnapshot(p,candidate) && !sameTerrainSpotLightSnapshot(candidate,p),
            "strict immutable bank contract rejects either direction of a changed external packet");
    };
    auto wrong=p; ++wrong.projectors[0].resource; reject(wrong);
    wrong=p; ++wrong.projectors[1].revision; reject(wrong);
    wrong=p; wrong.projectors[1].filter=SkyTextureFilter::Point; reject(wrong);
    wrong=p; wrong.projectors[0].u=SkyTextureWrap::Repeat; reject(wrong);
    wrong=p; wrong.projectors[1].v=SkyTextureWrap::Clamp; reject(wrong);
    wrong=p; wrong.projectors[2].lastMip=2; reject(wrong);
    wrong=p; const float changed=.913f;
    std::memcpy(wrong.projectors[1].mips[0].bytes.data()+4,&changed,sizeof(changed));
    check(wrong.valid() && wrong.projectors[1].revision==p.projectors[1].revision,
        "changed content with deliberately unchanged revision remains an independently valid packet"); reject(wrong);
    wrong=p; wrong.projectors[0].mips[0].width=8; wrong.projectors[0].mips[0].height=2;
    wrong.projectors[0].mips[1].width=4; wrong.projectors[0].mips[1].height=1;
    wrong.projectors[0].mips[2].width=2; wrong.projectors[0].mips[2].height=1;
    const auto tail=wrong.projectors[0].mips[2].bytes;
    wrong.projectors[0].mips[2].bytes.insert(wrong.projectors[0].mips[2].bytes.end(),tail.begin(),tail.end());
    check(wrong.valid(),"different selected-base mip topology is valid independently of its prior bank"); reject(wrong);
    wrong=p; std::swap(wrong.bindings[0].projectorAsset,wrong.bindings[1].projectorAsset); reject(wrong);
    wrong=p; std::swap(wrong.bindings[0].shadowChannel,wrong.bindings[1].shadowChannel); reject(wrong);
    wrong=p; wrong.lights[0].positionEye[0]+=.25f; reject(wrong);
    wrong=p; wrong.lights[0].radius+=1; reject(wrong);
    wrong=p; wrong.lights[1].colorLinear[1]+=.25f; reject(wrong);
    wrong=p; wrong.lights[1].falloff+=.125f; reject(wrong);
    wrong=p; wrong.lights[2].projection[12]+=.1f; reject(wrong);
    wrong=p; wrong.lights[2].projectorOriginEye[1]+=.25f; reject(wrong);
    wrong=p; wrong.lights[2].projectorOriginPadding=.5f; reject(wrong);
    wrong=p; wrong.lights[2].ambiance=.125f; reject(wrong);
    wrong=p; wrong.lights[0].projectorParameters[0]+=.125f; reject(wrong);
    wrong=p; wrong.lights[1].projectorParameters[3]=.625f; reject(wrong);
    wrong=p; wrong.inverseProjection[0]+=.125f; reject(wrong);
    wrong=p; std::reverse(wrong.projectors.begin(),wrong.projectors.end());
    for(auto& binding:wrong.bindings) binding.projectorAsset=2-binding.projectorAsset;
    check(wrong.valid(),"remapped asset permutation remains a valid source packet"); reject(wrong);
    wrong=p; wrong.projectors.push_back(batch::image(3)); wrong.lights.push_back(wrong.lights.back()); wrong.bindings.push_back({3,-1}); reject(wrong);
    wrong=p; wrong.bindings[0].projectorAsset=99; reject(wrong);
    copy.projectors[0].mips.clear(); check(p.valid(),"external packet destruction cannot mutate the immutable reference assets");
    auto legacy=batch::single(p,0); auto legacyCopy=legacy;
    check(sameTerrainSpotLightSnapshot(legacy,legacyCopy),"legacy one-projector packet matching stays compatible");
    legacyCopy.projector.filter=SkyTextureFilter::Linear;
    check(!sameTerrainSpotLightSnapshot(legacy,legacyCopy),"legacy sampler interpretation also participates in bank identity");
    TerrainSpotLightSnapshot empty; check(!sameTerrainSpotLightSnapshot(empty,empty),"invalid empty packets cannot acquire canonical authority");
    Bank bank; check(bank.ready()==E_UNEXPECTED && !bank.prepared() && !bank.valid() && bank.assetCount()==0,
        "default bank has no producer reservation, resource authority or fake completion");
    std::cout<<"[PASS] "<<cpuChecks<<" portable strict shared projector metadata/content/ownership checks; no GPU device/context/queue created"<<std::endl;
}
static void statistics(ID3D12Device* device,const Bank& bank,const TerrainSpotLightSnapshot& packet)
{
    std::uint64_t uploadBytes=0,defaultBytes=0; std::size_t copies=0;
    require(bank.assetCount()==packet.projectorCount(),"bank owns exactly the referenced independent source asset count");
    for(std::size_t asset=0;asset<bank.assetCount();++asset)
    {
        auto* resource=bank.resourceAt(asset); require(resource && bank.srvAt(asset) && bank.samplerAt(asset),"actual bank texture, SRV and sampler descriptors exist");
        const auto desc=resource->GetDesc(); UINT64 staging=0;
        device->GetCopyableFootprints(&desc,0,desc.MipLevels,0,nullptr,nullptr,nullptr,&staging);
        const auto allocation=device->GetResourceAllocationInfo(0,1,&desc);
        require(allocation.SizeInBytes!=std::numeric_limits<UINT64>::max(),"actual native texture allocation footprint");
        uploadBytes+=staging; defaultBytes+=allocation.SizeInBytes; copies+=desc.MipLevels;
        require(desc.Width==packet.projectorAt(asset).mips[0].width && desc.Height==packet.projectorAt(asset).mips[0].height &&
            desc.MipLevels==packet.projectorAt(asset).mips.size(),"actual physical textures preserve the source selected base and full owned mip range");
        for(std::size_t prior=0;prior<asset;++prior) require(resource!=bank.resourceAt(prior),"independent bank assets have distinct physical GPU resources");
    }
    require(bank.uploadBytes()==uploadBytes && bank.defaultAllocationBytes()==defaultBytes && bank.mipCopyCount()==copies,
        "bank accounting equals actual staging footprints/default allocations/recorded per-mip copy commands");
    require(!bank.resourceAt(bank.assetCount()) && !bank.srvAt(bank.assetCount()) && !bank.samplerAt(bank.assetCount()),
        "out-of-range physical asset lookup grants no resource or descriptor");
}
static std::shared_ptr<Bank> upload(ID3D12Device* device,ID3D12CommandQueue* queue,
    const Frame& frame,const TerrainSpotLightSnapshot& packet)
{
    auto bank=std::make_shared<Bank>(); std::string diagnostic;
    require(SUCCEEDED(bank->create(device,frame,packet,&diagnostic)),diagnostic.c_str());
    require(bank->prepared() && !bank->valid() && bank->ready()==E_PENDING && bank->mipCopyCount()==0,
        "prepared GPU assets do not falsely advertise recorded copies or completed producer work");
    auto producer=std::make_shared<CloudCommandContext>();
    require(SUCCEEDED(producer->create(device,queue))&&SUCCEEDED(producer->begin()),"dedicated shared-projector producer list");
    require(SUCCEEDED(bank->record(producer,&diagnostic)),diagnostic.c_str());
    require(bank->valid() && bank->ready()==E_PENDING && producer->submitted()==0,
        "recorded but unsubmitted producer reservation cannot be consumed");
    require(SUCCEEDED(producer->submit())&&SUCCEEDED(producer->wait(30000))&&bank->ready()==S_OK,
        "actual completed dedicated producer fence admits consumers");
    statistics(device,*bank,packet);
    std::weak_ptr<CloudCommandContext> retainedProducer=producer; producer.reset();
    require(!retainedProducer.expired() && bank->ready()==S_OK,"bank retains the entire producer allocator/list/queue/fence reservation after caller release");
    return bank;
}
static HRESULT record(ID3D12Device* device,ID3D12GraphicsCommandList* list,
    const TerrainDeferredSceneFrame& scene,infra::Family family,int classic,frozen::Result& shadows,
    const TerrainSpotLightSnapshot& packet,SharedBank bank,TerrainLightingDiagnosticFrame& output)
{
    auto probes=infra::lighting(family,infra::packet(0)); probes.inverseProjection=packet.inverseProjection;
    auto local=batch::points(packet.inverseProjection); TerrainSpotShadowInputs inputs;
    for(unsigned slot=0;slot<2;++slot) if(packet.usesShadowSlot(slot)) inputs.native[slot]=shadows.owner[slot].get();
    const bool pbr=family==infra::Family::PbrMesh||family==infra::Family::PbrTerrain||family==infra::Family::Legacy;
    std::string diagnostic; HRESULT hr;
    { infra::BaselineScope baseline;
        hr=output.record(device,list,scene,infra::parameters(classic),&diagnostic,nullptr,nullptr,&local,&packet,
            nullptr,pbr?&probes:nullptr,family==infra::Family::Legacy,nullptr,nullptr,nullptr,nullptr,&inputs,std::move(bank));
    }
    if(FAILED(hr)) std::cerr<<"shared projector record hr="<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    return hr;
}
static Image lighting(ID3D12Device* device,ID3D12CommandQueue* queue,
    const TerrainDeferredSceneFrame& scene,infra::Family family,int classic,frozen::Result& shadows,
    const TerrainSpotLightSnapshot& packet,SharedBank bank,const Bank& reference)
{
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"shared/private layer consumer list");
    TerrainLightingDiagnosticFrame output; const bool shared=bool(bank);
    require(SUCCEEDED(record(device,commands.list(),scene,family,classic,shadows,packet,std::move(bank),output)),"actual shared/private projector common-family draw");
    require(output.projectorAssetCount()==reference.assetCount() && output.projectorsShared()==shared,"consumer reports its actual physical source allocation path");
    for(std::size_t asset=0;asset<reference.assetCount();++asset)
        require(output.projectorResourceAt(asset) && ((output.projectorResourceAt(asset)==reference.resourceAt(asset))==shared),
            "every shared consumer binds the same physical bank texture while private consumers own distinct textures");
    require(output.projectorMipCopyCount()==(shared?0:reference.mipCopyCount()) &&
        output.projectorUploadBytes()==(shared?0:reference.uploadBytes()) &&
        output.projectorDefaultAllocationBytes()==(shared?0:reference.defaultAllocationBytes()),
        "shared consumers record zero texture copies and allocate zero private projector staging/default bytes");
    CloudReadback observer; require(SUCCEEDED(observer.create(device,output.color(),side,side))&&SUCCEEDED(observer.record(commands.list(),output.color())),"shared/private HDR observer");
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"shared/private layer consumer fence");
    Image image; require(SUCCEEDED(observer.copyRgba32f(image)),"decode shared/private native HDR target"); return image;
}
static void admission(ID3D12Device* device,ID3D12CommandQueue* queue,const TerrainDeferredSceneFrame& scene,
    frozen::Result& shadows,const std::shared_ptr<Bank>& bank)
{
    const auto packet=bank->snapshot();
    auto pending=std::make_shared<Bank>(); std::string diagnostic;
    require(pending->create(device,scene.frame(),packet,&diagnostic)==S_OK,"pending bank owns valid GPU sources");
    require(pending->record(nullptr,&diagnostic)==E_INVALIDARG && !pending->valid() && pending->mipCopyCount()==0,
        "null producer cannot publish copy commands or poison a valid future reservation");
    auto producer=std::make_shared<CloudCommandContext>(); require(SUCCEEDED(producer->create(device,queue))&&SUCCEEDED(producer->begin()),"pending shared bank producer");
    require(pending->record(producer,&diagnostic)==S_OK && pending->record(producer,&diagnostic)==E_UNEXPECTED,
        "exact one producer reservation records once and rejects duplicate uploads");
    CloudCommandContext consumer; require(SUCCEEDED(consumer.create(device,queue))&&SUCCEEDED(consumer.begin()),"pre-command shared bank admission consumer");
    TerrainLightingDiagnosticFrame retry; TerrainSpotShadowInputs inputs;
    inputs.native={{shadows.owner[0].get(),shadows.owner[1].get()}}; auto local=batch::points(packet.inverseProjection);
    const auto first=infra::info->GetNumStoredMessages();
    const auto attempt=[&](const TerrainSpotLightSnapshot& candidate,SharedBank selected,HRESULT expected) {
        const auto hr=retry.record(device,consumer.list(),scene,infra::parameters(0),nullptr,nullptr,nullptr,&local,&candidate,
            nullptr,nullptr,false,nullptr,nullptr,nullptr,nullptr,&inputs,std::move(selected));
        require(hr==expected && !retry.valid() && retry.color()==nullptr && infra::info->GetNumStoredMessages()==first,
            "pending or mismatched shared bank rejects before commands/resources and preserves same-object retry");
    };
    attempt(packet,pending,E_PENDING);
    require(producer->submitted()==0 && pending->ready()==E_PENDING,"consumer rejection does not synthesize producer completion");
    require(SUCCEEDED(producer->submit())&&SUCCEEDED(producer->wait(30000))&&pending->ready()==S_OK,
        "only real producer submission and completed reservation retire pending bank state");
    auto wrong=packet; ++wrong.projectors[0].resource; attempt(wrong,bank,E_INVALIDARG);
    wrong=packet; ++wrong.projectors[1].revision; attempt(wrong,bank,E_INVALIDARG);
    wrong=packet; wrong.projectors[1].filter=SkyTextureFilter::Point; attempt(wrong,bank,E_INVALIDARG);
    wrong=packet; wrong.projectors[0].u=SkyTextureWrap::Repeat; attempt(wrong,bank,E_INVALIDARG);
    wrong=packet; wrong.projectors[2].lastMip=2; attempt(wrong,bank,E_INVALIDARG);
    wrong=packet; const float changed=.93f; std::memcpy(wrong.projectors[1].mips[1].bytes.data(),&changed,sizeof(changed)); attempt(wrong,bank,E_INVALIDARG);
    wrong=packet; std::swap(wrong.bindings[0].projectorAsset,wrong.bindings[1].projectorAsset); attempt(wrong,bank,E_INVALIDARG);
    wrong=packet; std::swap(wrong.bindings[0].shadowChannel,wrong.bindings[1].shadowChannel); attempt(wrong,bank,E_INVALIDARG);
    wrong=packet; wrong.lights[0].positionEye[0]+=.25f; attempt(wrong,bank,E_INVALIDARG);
    wrong=packet; wrong.projectors.push_back(batch::image(3)); wrong.lights.push_back(wrong.lights.back()); wrong.bindings.push_back({3,-1}); attempt(wrong,bank,E_INVALIDARG);
    auto wrongFrame=scene.frame(); ++wrongFrame.number;
    auto frameBank=upload(device,queue,wrongFrame,packet); attempt(packet,frameBank,E_INVALIDARG);
    Com<IDXGIFactory4> factory; Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign; Com<IUnknown> primaryIdentity,foreignIdentity;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))&&SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&
        SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"actual foreign canonical WARP device");
    require(SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&primaryIdentity)))&&SUCCEEDED(foreign.As(&foreignIdentity))&&primaryIdentity.Get()!=foreignIdentity.Get(),
        "foreign device is an actually different canonical identity");
    Com<ID3D12CommandQueue> foreignQueue; D3D12_COMMAND_QUEUE_DESC desc{};
    require(SUCCEEDED(foreign->CreateCommandQueue(&desc,IID_PPV_ARGS(&foreignQueue))),"foreign queue for independently valid foreign bank");
    auto foreignBank=upload(foreign.Get(),foreignQueue.Get(),scene.frame(),packet); attempt(packet,foreignBank,E_INVALIDARG);
    require(!bank->matchesDevice(foreign.Get()) && !foreignBank->matchesDevice(device),"canonical bank device identities cannot interchange");
    auto foreignCommands=std::make_shared<CloudCommandContext>();
    require(SUCCEEDED(foreignCommands->create(foreign.Get(),foreignQueue.Get()))&&SUCCEEDED(foreignCommands->begin()),"foreign recording context for pre-command bank producer admission");
    Bank producerRetry; require(producerRetry.create(device,scene.frame(),packet)==S_OK &&
        producerRetry.record(foreignCommands)==E_INVALIDARG && !producerRetry.valid() && producerRetry.mipCopyCount()==0,
        "foreign canonical producer list cannot reserve or upload primary-device assets");
    require(SUCCEEDED(foreignCommands->submit())&&SUCCEEDED(foreignCommands->wait(30000)),"empty foreign admission fixture retires normally");
    { infra::BaselineScope baseline;
        require(retry.record(device,consumer.list(),scene,infra::parameters(0),nullptr,nullptr,nullptr,&local,&bank->snapshot(),
            nullptr,nullptr,false,nullptr,nullptr,nullptr,nullptr,&inputs,bank)==S_OK,
            "same rejected output admits canonical O1 snapshot and actually completed bank on valid retry");
    }
    require(SUCCEEDED(consumer.submit())&&SUCCEEDED(consumer.wait(30000)),"shared-bank same-object valid retry consumer fence");
    std::cout<<"[PASS] Real producer pending/fence/record-once and shared consumer frame/canonical-device/resource/revision/sampler/mip/content/routing/extra-asset pre-command admission with valid retry"<<std::endl;
}
static void cases(ID3D12Device* device,ID3D12CommandQueue* queue,frozen::Result& shadows)
{
    const auto packet=batch::batch(shadows); std::shared_ptr<Bank> bank;
    unsigned images=0,contrast=0;
    for(auto family:{infra::Family::Terrain,infra::Family::Simple,infra::Family::PbrMesh,infra::Family::PbrTerrain,infra::Family::Legacy})
    {
        infra::Producer producer(family); { infra::BaselineScope baseline; producer.create(device,queue); }
        CloudCommandContext generation; require(SUCCEEDED(generation.create(device,queue))&&SUCCEEDED(generation.begin()),"actual shared-bank common material producer");
        TerrainDeferredSceneFrame scene; require(SUCCEEDED(scene.record(device,generation.list(),producer.input))&&SUCCEEDED(generation.submit())&&SUCCEEDED(generation.wait(30000)),"shared-bank native material producer fence");
        const auto before=infra::readInputs(device,queue,scene);
        if(!bank) { bank=upload(device,queue,scene.frame(),packet); admission(device,queue,scene,shadows,bank); }
        const auto copies=bank->mipCopyCount(),uploadBytes=bank->uploadBytes(),defaultBytes=bank->defaultAllocationBytes();
        for(int classic=0;classic<2;++classic)
        {
            const auto privateImage=lighting(device,queue,scene,family,classic,shadows,packet,{},*bank);
            const auto sharedImage=lighting(device,queue,scene,family,classic,shadows,bank->snapshot(),bank,*bank);
            require(privateImage==sharedImage,"actual shared bank is byte-identical to unchanged private uploads for every material and classic mode"); images+=2;
            const auto baseImage=batch::lighting(device,queue,scene,family,classic,shadows,nullptr); ++images;
            contrast+=batch::contrast(sharedImage,baseImage);
            require(bank->mipCopyCount()==copies && bank->uploadBytes()==uploadBytes && bank->defaultAllocationBytes()==defaultBytes,
                "additional material consumers never reupload/reallocate the shared projector asset bank");
        }
        const auto after=infra::readInputs(device,queue,scene);
        require(before.depth==after.depth && before.planes==after.planes,"sharing projectors preserves every source material/glow/depth byte and state");
    }
    require(contrast>0,"shared/private RGB equivalence is not an unlit or clipped-light fixture");
    std::cout<<"[PASS] "<<images<<" five-family classic0/1 shared/private/base HDR images: exact shared/private bytes, nonzero light RGB="<<contrast
        <<", one bank assets="<<bank->assetCount()<<" copies="<<bank->mipCopyCount()<<" staging="<<bank->uploadBytes()<<" default="<<bank->defaultAllocationBytes()<<std::endl;
}
static void capacityAndLifetime(ID3D12Device* device,ID3D12CommandQueue* queue,frozen::Result& shadows)
{
    infra::Producer producer(infra::Family::Terrain); { infra::BaselineScope baseline; producer.create(device,queue); }
    CloudCommandContext generation; require(SUCCEEDED(generation.create(device,queue))&&SUCCEEDED(generation.begin()),"shared capacity material producer");
    TerrainDeferredSceneFrame scene; require(SUCCEEDED(scene.record(device,generation.list(),producer.input))&&SUCCEEDED(generation.submit())&&SUCCEEDED(generation.wait(30000)),"shared capacity material fence");
    const auto packet=batch::batch(shadows); auto twelve=packet;
    twelve.projectors.clear(); twelve.lights.clear(); twelve.bindings.clear();
    for(unsigned n=0;n<TerrainSpotLightSnapshot::maxProjectors;++n)
    {
        twelve.projectors.push_back(batch::image(n)); auto light=packet.lights[n%3]; light.colorLinear={{.2f+.01f*float(n),.3f,.4f}};
        twelve.lights.push_back(light); twelve.bindings.push_back({n,packet.bindings[n%3].shadowChannel});
    }
    require(twelve.valid() && twelve.usesShadowSlot(0) && twelve.usesShadowSlot(1),"all twelve shared shader assets and both selected shadow slots are active");
    auto twelveBank=upload(device,queue,scene.frame(),twelve);
    const auto twelvePrivate=lighting(device,queue,scene,infra::Family::Terrain,0,shadows,twelve,{},*twelveBank);
    const auto twelveShared=lighting(device,queue,scene,infra::Family::Terrain,0,shadows,twelveBank->snapshot(),twelveBank,*twelveBank);
    require(twelvePrivate==twelveShared && twelveBank->assetCount()==12 && twelveBank->mipCopyCount()==36,
        "all twelve physical asset routes preserve private HDR bytes with exactly36 once-only mip copies");
    auto many=packet; many.projectors.resize(1); many.lights.clear(); many.bindings.clear();
    for(unsigned n=0;n<TerrainSpotLightSnapshot::maxBatchLights;++n)
    {
        auto light=packet.lights[n%3]; light.colorLinear={{.08f,.09f,.07f}};
        many.lights.push_back(light); many.bindings.push_back({0,packet.bindings[n%3].shadowChannel});
    }
    require(many.valid(),"all256 shared light routes bind one canonical GPU asset and both shadows");
    auto manyBank=upload(device,queue,scene.frame(),many);
    const auto manyPrivate=lighting(device,queue,scene,infra::Family::Terrain,0,shadows,many,{},*manyBank);
    const auto manyShared=lighting(device,queue,scene,infra::Family::Terrain,0,shadows,manyBank->snapshot(),manyBank,*manyBank);
    require(manyPrivate==manyShared && manyBank->assetCount()==1 && manyBank->mipCopyCount()==3,
        "all256 lights preserve private HDR bytes while one physical image receives only three mip copies");

    auto bank=upload(device,queue,scene.frame(),packet);
    const auto expected0=lighting(device,queue,scene,infra::Family::Terrain,0,shadows,packet,{},*bank);
    const auto expected1=lighting(device,queue,scene,infra::Family::Terrain,1,shadows,packet,{},*bank);
    std::array<std::unique_ptr<TerrainLightingDiagnosticFrame>,2> output;
    std::array<std::unique_ptr<CloudCommandContext>,2> commands;
    std::array<CloudReadback,2> read;
    for(unsigned n=0;n<2;++n)
    {
        output[n]=std::make_unique<TerrainLightingDiagnosticFrame>(); commands[n]=std::make_unique<CloudCommandContext>();
        require(SUCCEEDED(commands[n]->create(device,queue))&&SUCCEEDED(commands[n]->begin()),"independent pending shared consumer list");
        require(SUCCEEDED(record(device,commands[n]->list(),scene,infra::Family::Terrain,static_cast<int>(n),shadows,bank->snapshot(),bank,*output[n])),
            "both pending consumers independently retain one shared immutable upload bank");
        for(std::size_t asset=0;asset<bank->assetCount();++asset)
            require(output[n]->projectorResourceAt(asset)==bank->resourceAt(asset),"pending layers actually reference identical shared physical textures");
        require(SUCCEEDED(read[n].create(device,output[n]->color(),side,side))&&SUCCEEDED(read[n].record(commands[n]->list(),output[n]->color())),"pending shared consumer output observer");
    }
    std::weak_ptr<const Bank> lifetime=bank; bank.reset();
    for(auto& owner:shadows.owner) owner.reset();
    require(!lifetime.expired(),"caller bank and both native visibility wrappers may disappear before submission because each production consumer retains its dependencies");
    for(unsigned n=0;n<2;++n)
        require(SUCCEEDED(commands[n]->submit())&&SUCCEEDED(commands[n]->wait(30000)),"each consumer reservation retires before release of its shared bank ownership");
    for(unsigned n=0;n<2;++n)
    { Image actual; require(SUCCEEDED(read[n].copyRgba32f(actual))&&actual==(n?expected1:expected0),"caller-destroyed shared bank/two-slot dependencies preserve exact private reference bytes"); }
    output[0].reset(); require(!lifetime.expired(),"first consumer release cannot release shared assets still owned by a second consumer");
    output[1].reset(); require(lifetime.expired(),"last retired consumer release frees the shared producer and asset bank without hidden global ownership");
    std::cout<<"[PASS] Twelve shared assets/256 lights/two native slots, actual once-only allocation/copy statistics and two pending consumers retaining caller-released bank through individual fences"<<std::endl;
}
}
int main(int argc,char** argv)
{
    using namespace shared_projector_test;
    cpuCases(); if(argc==2 && std::string(argv[1])=="--cpu-only") return 0;
    require(argc==1,"recognized --cpu-only option or no arguments");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"shared-projector DXGI factory");
    for(UINT n=0;factory->EnumAdapterByGpuPreference(n,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++n)
    {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"native hardware adapter description");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))))
        { std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break; } adapter.Reset();
    }
    require(device!=nullptr,"shared-projector hardware native device");
    Com<ID3D12InfoQueue> messages; require(SUCCEEDED(device.As(&messages)),"complete shared-projector diagnostics"); infra::info=messages.Get();
    require(SUCCEEDED(messages->SetMessageCountLimit(65536)),"bounded debug storage without warning filters or discards");
    Com<ID3D12CommandQueue> queue; D3D12_COMMAND_QUEUE_DESC desc{};
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"native direct queue for serial producer/consumers");
    auto merged=base::generation(device.Get(),queue.Get());
    auto shadows=frozen::run(device.Get(),queue.Get(),*merged.geometry,frozen::parameters(1));
    cases(device.Get(),queue.Get(),shadows); capacityAndLifetime(device.Get(),queue.Get(),shadows);
    infra::checkDebug(); return 0;
}
