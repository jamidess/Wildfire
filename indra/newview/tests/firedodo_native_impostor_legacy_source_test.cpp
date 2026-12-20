// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include <windows.h>
#include "../firedodo_native_impostor_material_recorder.h"
#include <cstdlib>
#include <iostream>

namespace impostor_legacy_source_test
{
using namespace firedodo_native;
static unsigned checks=0;
static void need(bool value,const char* label){++checks;if(!value){std::cerr<<"FAIL "<<label<<std::endl;std::exit(1);}}
static std::array<float,16> identity(){return {{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};}
static ImpostorDepthCamera camera()
{
    ImpostorDepthCamera value;value.enabled=true;value.frame=801;value.extent={16,16};value.view=identity();
    value.projection={{1,0,0,0,0,1,0,0,0,0,-16.f/15.f,-4.f/15.f,0,0,-1,0}};return value;
}
static GrassDrawMatrices pose(bool skinned)
{
    GrassDrawMatrices value;value.modelView=identity();value.modelView[11]=-3;
    value.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
    value.modelViewProjection=skinned?camera().projection:impostorDepthMultiply(camera().projection,value.modelView);
    if(skinned){value.skin.joints.resize(110,{{1,0,0,0,0,1,0,0,0,0,1,0}});value.skin.joints[1][3]=-.2f;value.skin.joints[109][3]=.1f;}
    return value;
}
static SkyTextureSnapshot image(Id resource)
{
    SkyTextureSnapshot value;value.resource=resource;value.revision=1;value.role=SkyTextureRole::Environment;
    value.filter=SkyTextureFilter::Point;value.u=value.v=SkyTextureWrap::Repeat;
    SkyTextureMip mip;mip.width=mip.height=1;mip.bytes={128,128,255,255};value.mips.push_back(std::move(mip));return value;
}
static std::array<LegacyMaterialVertex,4> vertices()
{
    std::array<LegacyMaterialVertex,4> result;
    for(unsigned at=0;at<4;++at){auto& vertex=result[at];vertex.position={{at%2?1.f:-1.f,at/2?1.f:-1.f,0}};
        vertex.normal={{0,0,1}};vertex.tangent={{1,0,0,1}};vertex.color={{255,255,255,255}};vertex.weights={{1.25f,109.75f,0,0}};
        for(unsigned role=0;role<3;++role)vertex.uv[role]={{at%2?1.f:0.f,at/2?1.f:0.f}};
    }return result;
}
static std::vector<unsigned> admittedPasses()
{
    std::vector<unsigned> result;for(unsigned pass=0;pass<24;++pass)if(pass%3!=2)result.push_back(pass);return result;
}
// Every physical call owns an explicit index interval. The optional first
// call splits across both nodes while retaining identical material and pose.
static ImpostorMaterialSourcePacket packet(std::vector<unsigned> passes,bool cross=false,unsigned changed=0,bool unique=false,
    float brightness=0.f,const std::vector<float>* perDrawBrightness=nullptr)
{
    if(cross)passes.insert(passes.begin(),passes.front());
    if(perDrawBrightness)need(perDrawBrightness->size()==passes.size(),"fixture brightness has one original value per owned draw");
    ImpostorMaterialSourcePacket result;result.depthCamera=camera();result.nodes={{1001,1,ImpostorMeshSourceNode::noParent,0},{1002,1,0,0}};
    const auto mesh=vertices();const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    std::vector<SkyTextureSnapshot> images;for(std::size_t at=0;at<(unique?passes.size()*3:3);++at)images.push_back(image(1101+at));
    std::vector<LegacyMaterialDrawSource> sources;result.legacyView.width=result.legacyView.height=16;
    Id serial=0;
    for(std::size_t at=0;at<passes.size();++at){const auto pass=passes[at];LegacyMaterialDrawSource source;
        source.resource=2101+at;source.revision=1;source.vertices=mesh.data();source.vertexCount=mesh.size();source.indices=indices.data();source.indexCount=indices.size();
        source.skinned=pass>=12;source.material.hasNormalMap=pass%12>=6;source.material.hasSpecularMap=pass%6>=3;
        source.material.alphaMode=pass%3==1?LegacyMaterialAlphaMode::AlphaMask:pass%3==2?LegacyMaterialAlphaMode::Emissive:LegacyMaterialAlphaMode::Opaque;
        source.material.minimumAlpha=.5f;source.material.envIntensity=.25f;source.material.specularColor={{.2f,.4f,.6f,.7f}};
        source.material.emissiveBrightness=perDrawBrightness?(*perDrawBrightness)[at]:brightness;
        if(at==0&&changed==1)source.material.emissiveBrightness=.2f;
        if(at==0&&changed==2)source.material.alphaMode=LegacyMaterialAlphaMode::Emissive;
        if(at==0&&changed==3)source.material.minimumAlpha=1.5f;
        if(at==1&&changed==4)source.material.envIntensity=.7f;
        if(at==1&&changed==5)source.textureMatrix[3]=.25f;
        for(unsigned role=0;role<3;++role)source.textures[role]=&images[(unique?at*3:0)+role];sources.push_back(source);
        result.legacyView.matrices.push_back(pose(source.skinned));
        const bool second=cross&&at==1;if(!second)++serial;
        ImpostorMaterialLegacyDraw proof;proof.node=static_cast<std::uint16_t>(cross&&at==0?0:1);proof.physicalSerial=serial;
        proof.firstIndex=second?13u:static_cast<std::uint32_t>(7+at*18);proof.indexCount=6;proof.pass=pass;result.legacyDraws.push_back(proof);
        result.events.push_back({ImpostorMaterialSourceBank::Legacy,at});
        if(!second){const auto count=cross&&at==0?2u:1u;
            result.physical.push_back({ImpostorMaterialSourceBank::Legacy,serial,serial,proof.firstIndex,6*count,at,count,count});
            if(count==2){++result.nodes[0].physicalDraws;++result.nodes[1].physicalDraws;}else ++result.nodes[proof.node].physicalDraws;
        }
        result.census.staticRuns+=!source.skinned;result.census.riggedRuns+=source.skinned;
        result.census.maskRuns+=source.material.alphaMode==LegacyMaterialAlphaMode::AlphaMask;++result.census.legacyRuns;++result.census.legacyPassRuns[pass];
    }
    need(result.legacy.capture({801,1,3101,1},sources.data(),sources.size())==GrassCheck::Ready,"deep-owned legacy source bank capture");
    result.census.complete=true;result.census.physicalDraws=result.physical.size();result.census.nativeRuns=sources.size();result.census.rootCount=1;result.census.nodeCount=2;
    result.census.crossNodePhysicalDraws=cross?1:0;result.census.physicalNodeMemberships=result.physical.size()+(cross?1:0);return result;
}
static void addMixedBanks(ImpostorMaterialSourcePacket& result)
{
    const auto mesh=vertices();const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};auto texture=image(4101);
    std::array<GrassVertex,4> simpleVertices;std::array<PbrMeshVertex,4> pbrVertices;
    for(std::size_t at=0;at<mesh.size();++at){auto& simple=simpleVertices[at];auto& pbr=pbrVertices[at];
        simple.position=pbr.position=mesh[at].position;simple.normal=pbr.normal=mesh[at].normal;simple.color=pbr.color=mesh[at].color;
        simple.uv=pbr.uv=mesh[at].uv[0];pbr.tangent=mesh[at].tangent;
    }
    auto& simple=result.simple;simple.depthCamera=result.depthCamera;simple.view.width=simple.view.height=16;simple.nodes=result.nodes;
    for(auto& node:simple.nodes)node.physicalDraws=0;
    std::array<GrassDrawSource,2> simpleSources;
    for(unsigned at=0;at<2;++at){auto& source=simpleSources[at];source.resource=4201+at;source.revision=1;source.vertices=simpleVertices.data();source.vertexCount=simpleVertices.size();source.indices=indices.data();source.indexCount=indices.size();source.texture=&texture;source.alphaCutoff=at?.5f:0.f;
        AvatarDrawState state;state.scope=AvatarDrawScope::ImpostorGeneration;state.minimumAlpha=source.alphaCutoff;
        simple.draws.push_back({state,at?ImpostorMeshSourceFamily::Mask:ImpostorMeshSourceFamily::Simple,0,at+1});simple.view.matrices.push_back(pose(false));
        simple.runSpans.push_back({37+at*12,6});simple.physical.push_back({at+1,37+at*12,6,at,1,1});
    }
    need(simple.geometry.capture({801,1,4301,1},simpleSources.data(),simpleSources.size())==GrassCheck::Ready,"mixed SIMPLE and MASK source capture");
    simple.nodes[0].physicalDraws=2;simple.census.complete=true;simple.census.physicalDraws=simple.census.nativeRuns=2;
    simple.census.rootCount=1;simple.census.nodeCount=2;simple.census.staticRuns=2;simple.census.maskRuns=1;simple.census.physicalNodeMemberships=2;
    need(simple.valid(),"local SIMPLE physical tape retains its own node census");
    for(unsigned at=0;at<2;++at){auto& bank=at?result.mask:result.opaque;auto& view=at?result.maskView:result.opaqueView;auto& proofs=at?result.maskDraws:result.opaqueDraws;
        PbrMeshDrawSource source;source.resource=4401+at;source.revision=1;source.vertices=pbrVertices.data();source.vertexCount=pbrVertices.size();source.indices=indices.data();source.indexCount=indices.size();
        source.material.minimumAlpha=at?.5f:-1.f;for(auto& role:source.textures)role=&texture;
        need(bank.capture({801,1,4501+at,1},&source,1,nullptr,at?PbrMeshMode::AlphaMask:PbrMeshMode::Opaque)==GrassCheck::Ready,"mixed typed PBR source capture");
        view.width=view.height=16;view.matrices.push_back(pose(false));ImpostorMaterialPbrDraw proof;proof.node=1;proof.physicalSerial=1;proof.firstIndex=67+at*12;proof.indexCount=6;proofs.push_back(proof);
    }
    result.events.insert(result.events.begin(),{ImpostorMaterialSourceBank::Simple,0});
    result.events.push_back({ImpostorMaterialSourceBank::Opaque,0});result.events.push_back({ImpostorMaterialSourceBank::Mask,0});result.events.push_back({ImpostorMaterialSourceBank::Simple,1});
    for(auto& call:result.physical){++call.serial;++call.firstEvent;}
    result.physical.insert(result.physical.begin(),{ImpostorMaterialSourceBank::Simple,1,1,37,6,0,1,1});
    const auto opaqueEvent=result.events.size()-3;
    result.physical.push_back({ImpostorMaterialSourceBank::Opaque,result.physical.size()+1,1,67,6,opaqueEvent,1,1});
    result.physical.push_back({ImpostorMaterialSourceBank::Mask,result.physical.size()+1,1,79,6,opaqueEvent+1,1,1});
    result.physical.push_back({ImpostorMaterialSourceBank::Simple,result.physical.size()+1,2,49,6,opaqueEvent+2,1,1});
    result.nodes[0].physicalDraws+=2;result.nodes[1].physicalDraws+=2;result.census.physicalDraws+=4;result.census.nativeRuns+=4;
    result.census.staticRuns+=4;result.census.maskRuns+=2;result.census.pbrRuns+=2;result.census.physicalNodeMemberships+=4;
}
static std::uint64_t expectedBytes(const ImpostorMaterialSourcePacket& value)
{
    std::uint64_t result=0;
    const auto imageBytes=[&](const auto& images){result+=images.size()*sizeof(SkyTextureSnapshot);for(const auto& texture:images){result+=texture.mips.size()*sizeof(SkyTextureMip);for(const auto& mip:texture.mips)result+=mip.bytes.size();}};
    const auto poses=[&](const GrassFrameView& view){result+=view.matrices.size()*sizeof(GrassDrawMatrices);for(const auto& draw:view.matrices)result+=draw.skin.joints.size()*sizeof(std::array<float,12>);};
    result+=value.legacy.vertices().size()*sizeof(LegacyMaterialVertex)+value.legacy.indices().size()*sizeof(std::uint32_t)+value.legacy.draws().size()*sizeof(LegacyMaterialDraw);
    imageBytes(value.legacy.textures());result+=value.legacy.samplerTextureIndices().size()*sizeof(std::uint32_t);poses(value.legacyView);result+=value.legacyDraws.size()*sizeof(ImpostorMaterialLegacyDraw);
    const auto& simple=value.simple;result+=simple.geometry.vertices().size()*sizeof(GrassVertex)+simple.geometry.indices().size()*sizeof(std::uint32_t)+simple.geometry.draws().size()*sizeof(GrassDraw);
    imageBytes(simple.geometry.textures());poses(simple.view);result+=simple.draws.size()*sizeof(ImpostorMeshSourceDraw)+simple.nodes.size()*sizeof(ImpostorMeshSourceNode)+simple.physical.size()*sizeof(ImpostorMeshSourcePhysical)+simple.runSpans.size()*sizeof(ImpostorMeshSourceRunSpan);
    for(unsigned at=0;at<2;++at){const auto& bank=at?value.mask:value.opaque;const auto& view=at?value.maskView:value.opaqueView;const auto& proofs=at?value.maskDraws:value.opaqueDraws;
        result+=bank.vertices().size()*sizeof(PbrMeshVertex)+bank.indices().size()*sizeof(std::uint32_t)+bank.draws().size()*sizeof(PbrMeshDraw);imageBytes(bank.textures());poses(view);result+=proofs.size()*sizeof(ImpostorMaterialPbrDraw);
    }
    result+=value.nodes.size()*sizeof(ImpostorMeshSourceNode)+value.events.size()*sizeof(ImpostorMaterialSourceEvent)+value.physical.size()*sizeof(ImpostorMaterialSourcePhysical);return result;
}
static void run()
{
    static_assert(static_cast<unsigned>(ImpostorMaterialSourceBank::Avatar)==3,"existing Avatar bank ordinal stays unchanged");
    static_assert(static_cast<unsigned>(ImpostorMaterialSourceBank::Legacy)==4,"Legacy appends to the existing bank ABI");
    const auto& shader=nativeImpostorMaterialLegacyShader();
    for(bool pixel:{false,true}){
        Microsoft::WRL::ComPtr<ID3DBlob> bytecode,error;
        const auto hr=D3DCompile(shader.data(),shader.size(),"impostor-legacy-source-cpu",nullptr,nullptr,
            pixel?"ps":"vs",pixel?"ps_5_1":"vs_5_1",D3DCOMPILE_ENABLE_STRICTNESS,0,&bytecode,&error);
        if(FAILED(hr)&&error)std::cerr.write(static_cast<const char*>(error->GetBufferPointer()),static_cast<std::streamsize>(error->GetBufferSize()));
        need(SUCCEEDED(hr)&&bytecode&&bytecode->GetBufferSize()>0,"real source-only five-MRT HLSL compiles with no device or GL context");
    }
    std::uint64_t bytes=999;ImpostorMaterialSourcePacket neutral;
    need(neutral.neutral()&&neutral.dynamicBytes(bytes)&&bytes==0,"default Material packet has no legacy permissions or charge");
    for(unsigned pass=0;pass<24;++pass){auto value=packet({pass});need(value.valid(),"all 24 physical OPAQUE/MASK/EMISSIVE slots are admitted at brightness0");
        need(value.dynamicBytes(bytes)&&bytes==expectedBytes(value),"isolated static or weighted material owns all exact logical bytes");
        need(value.census.legacyRuns==1&&value.census.legacyPassRuns[pass]==1,"exact physical pass contributes to census");need(value.triangleBase(0)==1,"each isolated native source has one triangle owner space");
    }
    for(bool cross:{false,true}){
        auto value=packet(admittedPasses(),cross);need(value.valid(),"pure legacy all-16 packet retains static/rigged slot order and cross-node provenance");
        need(value.frame()==801&&value.extent().width==16&&!value.neutral()&&value.rasterSelection().mode==ImpostorAvatarRasterMode::DepthOnlyMirrored,"legacy-only packet owns the complete source camera");
        need(value.dynamicBytes(bytes)&&bytes==expectedBytes(value),"all-16 source bytes include images, per-role samplers, physical tape and 110-joint palettes");
        for(std::size_t at=0;at<value.events.size();++at)need(value.triangleBase(at)==1+2*at,"legacy triangles retain a globally unique primitive owner range");
        if(cross)for(unsigned mutation=0;mutation<37;++mutation){auto bad=value;switch(mutation){
            case 0:bad.census.complete=false;break;case 1:--bad.census.legacyRuns;break;case 2:--bad.census.legacyPassRuns[0];break;
            case 3:++bad.census.legacyPassRuns[2];break;case 4:bad.legacyDraws[0].pass=24;break;case 5:bad.legacyDraws[0].pass=2;break;
            case 6:bad.legacyDraws[0].pass=1;break;case 7:bad.legacyDraws[0].state.blendEnabled=true;break;case 8:bad.legacyDraws[0].state.depthWrite=false;break;
            case 9:bad.legacyDraws[0].state.depthFunction=0x0201;break;case 10:bad.legacyDraws[0].state.colorWriteMasks[3]=0;break;case 11:bad.legacyDraws[1].state.frontFace=0x0900;break;
            case 12:bad.legacyView.matrices[1].modelView[3]=.1f;break;case 13:bad.legacyView.matrices.back().skin.joints.resize(2);break;case 14:bad.legacyView.matrices[0].modelViewProjection[0]=2;break;
            case 15:bad.legacyView.clear[0]=.1f;break;case 16:bad.legacyDraws[0].node=2;break;case 17:bad.legacyDraws[1].node=0;break;
            case 18:bad.legacyDraws[1].physicalSerial=2;break;case 19:++bad.legacyDraws[1].firstIndex;break;case 20:--bad.legacyDraws[1].firstIndex;break;
            case 21:bad.legacyDraws[1].indexCount=3;break;case 22:bad.events.erase(bad.events.begin());break;case 23:std::swap(bad.events[0],bad.events[1]);break;
            case 24:bad.events[0].bank=static_cast<ImpostorMaterialSourceBank>(5);break;case 25:bad.physical[0].bank=static_cast<ImpostorMaterialSourceBank>(5);break;
            case 26:bad.physical[0].firstIndex=(std::numeric_limits<std::uint32_t>::max)();break;case 27:bad.physical[0].eventCount=1;break;case 28:bad.physical[0].nodeCount=1;break;
            case 29:bad.physical[1].serial=1;break;case 30:bad.physical[1].bankSerial=1;break;case 31:bad.nodes[1].parent=1;break;
            case 32:bad.nodes[1].physicalDraws=0;break;case 33:bad.census.crossNodePhysicalDraws=0;break;case 34:bad.depthCamera.frame=802;break;
            case 35:bad.legacyDraws.pop_back();break;default:bad.legacyView.matrices[0].modelView[15]=2;break;
        }need(!bad.valid(),"malformed legacy pass, raster, pose, physical partition or tree is refused atomically");}
        addMixedBanks(value);need(value.valid(),"SIMPLE then all legacy slots then PBR then SIMPLE MASK share ordered D24 events");
        need(value.simple.nodes[0].physicalDraws==2&&value.simple.nodes[1].physicalDraws==0&&value.nodes[1].physicalDraws>0,"global node memberships remain distinct from SIMPLE bank-local census");
        need(value.dynamicBytes(bytes)&&bytes==expectedBytes(value),"mixed banks share budget while retaining all logical owned payloads");
        auto bad=value;std::swap(bad.events[0],bad.events[1]);need(!bad.valid(),"SIMPLE cannot move behind the legacy prefix");
        bad=value;std::swap(bad.events[bad.events.size()-3],bad.events[bad.events.size()-4]);need(!bad.valid(),"PBR cannot move before the last legacy slot");
        bad=value;std::swap(bad.events[bad.events.size()-1],bad.events[bad.events.size()-2]);need(!bad.valid(),"SIMPLE MASK cannot move before PBR MASK");
    }
    need(!packet({0},false,1).valid(),"fractional legacy brightness is excluded from the actual deferred0/1 scope");
    need(!packet({0},false,2).valid(),"legacy EMISSIVE cannot be relabelled as an OPAQUE physical pass");
    need(!packet({1},false,3).valid(),"legacy alpha mask cutoff must remain in its admitted domain");
    need(!packet({0},true,4).valid(),"one physical legacy call cannot claim different material factors across nodes");
    need(!packet({0},true,5).valid(),"one physical legacy call cannot claim different UV matrices across nodes");
    need(!packet(admittedPasses(),false,0,true).valid(),"global material texture bound remains 32 for legacy-only sources");
    need(!packet(std::vector<unsigned>(65,0)).valid(),"global physical and run bounds remain 64 for legacy-only sources");
    auto hidden=neutral;hidden.legacyDraws.push_back({});need(!hidden.neutral()&&hidden.dynamicBytes(bytes)&&bytes==sizeof(ImpostorMaterialLegacyDraw),"hidden invalid legacy proof is not neutral or free");
    hidden=neutral;hidden.legacyView.matrices.push_back(pose(true));need(!hidden.neutral()&&hidden.dynamicBytes(bytes)&&bytes==sizeof(GrassDrawMatrices)+110*sizeof(std::array<float,12>),"hidden invalid legacy palette is charged before admission");
    hidden=neutral;hidden.census.legacyPassRuns[23]=1;need(!hidden.neutral()&&hidden.dynamicBytes(bytes)&&bytes==0,"inline slot census affects neutrality without duplicating inline byte charges");
    std::cout<<"PASS legacy impostor material source CPU "<<checks<<" checks devices=0 GLContexts=0"<<std::endl;
}
}
int main(){impostor_legacy_source_test::run();return 0;}
