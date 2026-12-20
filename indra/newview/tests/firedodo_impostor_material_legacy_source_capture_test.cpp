// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_impostor_generation_capture.h"
#include "../firedodo_impostor_material_source_capture.h"
#include "../firedodo_impostor_material_legacy_source_stream.h"
#include <iostream>
#include <stdexcept>

namespace {
using namespace firedodo_native;
unsigned checks=0;
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
constexpr Id frame=900,backend=903,epoch=42;
constexpr std::uintptr_t cookie=92;
constexpr Extent extent{16,16};
constexpr ImpostorIdentity ticket{101,102,103,backend};
constexpr ImpostorCacheStamp stamp{1,1,1};
constexpr std::array<float,16> identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
ImpostorDepthCamera camera(){ImpostorDepthCamera value;value.enabled=true;value.frame=frame;value.extent=extent;
    value.projection={{1.3f,0,0,0,0,1.2f,0,0,0,0,-1.01f,-.101f,0,0,-1,0}};value.view=identity;return value;}
SkyTextureSnapshot image(Id resource){SkyTextureSnapshot value;value.resource=resource;value.revision=1;
    value.mips.push_back({1,1,{255,77,23,211}});return value;}
struct Fixture {
    std::array<LegacyMaterialVertex,3> vertices{};
    std::array<std::uint32_t,3> indices{{0,1,2}};
    std::array<SkyTextureSnapshot,3> images{{image(501),image(502),image(503)}};
    Fixture(){for(unsigned at=0;at<3;++at){auto& vertex=vertices[at];vertex.position={{at==1?.2f:0.f,at==2?.2f:0.f,-2.f}};
        vertex.normal={{0,0,1}};vertex.tangent={{1,0,0,-1}};vertex.color={{29,61,127,211}};vertex.weights={{109.5f,0,0,0}};
        vertex.uv[0]={{.11f,.21f}};vertex.uv[1]={{.32f,.42f}};vertex.uv[2]={{.53f,.63f}};}}
    GrassDrawMatrices pose(unsigned pass) const {GrassDrawMatrices value;value.modelView=identity;value.modelViewProjection=camera().projection;
        value.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
        if(pass>=12)value.skin.joints.assign(110,{{1,0,0,0,0,1,0,0,0,0,1,0}});return value;}
    LegacyMaterialDrawSource source(unsigned pass) const {LegacyMaterialDrawSource value;value.resource=701;value.revision=1;
        value.vertices=vertices.data();value.vertexCount=vertices.size();value.indices=indices.data();value.indexCount=indices.size();
        value.skinned=pass>=12;value.material.hasNormalMap=pass%12>=6;value.material.hasSpecularMap=pass%6>=3;
        value.material.alphaMode=pass%3==1?LegacyMaterialAlphaMode::AlphaMask:pass%3==2?LegacyMaterialAlphaMode::Emissive:LegacyMaterialAlphaMode::Opaque;
        value.material.minimumAlpha=pass%3==1?.37f:0.f;value.material.specularColor={{.3f,.5f,.7f,.2f}};value.material.envIntensity=.4f;
        for(unsigned role=0;role<3;++role)value.textures[role]=&images[role];return value;}
};
ImpostorMaterialSourcePacket packet(Id sourceEpoch=epoch,bool crossNode=true){Fixture data;ImpostorMaterialSourceCapture owner;
    check(owner.begin({frame,sourceEpoch,ticket.resource,ticket.generation},camera(),
        {{801,1,ImpostorMeshSourceNode::noParent,0},{802,1,0,0}}),"pure legacy material profile begins without any PBR permission");
    Id serial=0;
    for(unsigned pass=0;pass<24;++pass)if(pass%3!=2){auto source=data.source(pass);auto child=source;child.resource++;
        if(crossNode)check(owner.appendLegacyPhysical(++serial,pass,{source,child},{0,1},{{13,3},{16,3}},13,6,data.pose(pass),{}),
            "every supported legacy slot preserves both nodes in one exact original physical interval");
        else check(owner.appendLegacyPhysical(++serial,pass,{source},{std::uint16_t(pass>=12)},{{13,3}},13,3,data.pose(pass),{}),
            "one actual legacy physical event retains its complete shader pass identity");}
    data.vertices[0].position[0]=99;data.images[0].mips[0].bytes[0]=0;
    ImpostorMaterialSourcePacket result;check(owner.finish(result)&&result.valid(),"all sixteen legacy source families freeze atomically with owned state");
    check(result.legacy.vertices()[0].position[0]!=99&&result.legacy.textures()[0].mips[0].bytes[0]==255,
        "source geometry and all active material roles outlive the caller arrays");
    check(result.census.legacyRuns==(crossNode?32u:16u)&&result.census.pbrRuns==0&&result.census.physicalDraws==16&&
        result.census.maskRuns==(crossNode?16u:8u)&&result.census.riggedRuns==(crossNode?16u:8u),
        "legacy run/cutout/rigged counts are independent from PBR and physical call counts");
    for(unsigned pass=0;pass<24;++pass)check(result.census.legacyPassRuns[pass]==(pass%3==2?0u:crossNode?2u:1u),
        "all twenty-four pass slots have an exact native-run census including empty emissive slots");
    if(crossNode)check(result.census.crossNodePhysicalDraws==16&&result.nodes[0].physicalDraws==16&&result.nodes[1].physicalDraws==16,
        "cross-node membership is counted once per physical legacy call");
    return result;
}
void stream(){Fixture data;std::array<std::uint16_t,3> elements{{2,0,1}};
    ImpostorMaterialLegacyStreamInput input;input.indices=reinterpret_cast<const std::uint8_t*>(elements.data());input.indexBytes=sizeof(elements);
    input.first=0;input.last=2;input.count=3;input.paletteSize=1;input.rigged=true;
    const auto field=[&](const void* value){const auto offset=static_cast<const std::uint8_t*>(value)-reinterpret_cast<const std::uint8_t*>(data.vertices.data());
        return ImpostorMeshSourceStreamField{static_cast<const std::uint8_t*>(value),sizeof(data.vertices)-std::size_t(offset),sizeof(LegacyMaterialVertex)};};
    input.positions=field(data.vertices[0].position.data());input.normals=field(data.vertices[0].normal.data());input.uvs=field(data.vertices[0].uv[0].data());
    input.normalUV=field(data.vertices[0].uv[1].data());input.specularUV=field(data.vertices[0].uv[2].data());
    input.colors=field(data.vertices[0].color.data());input.tangents=field(data.vertices[0].tangent.data());input.weights=field(data.vertices[0].weights.data());
    for(unsigned maps=0;maps<4;++maps){auto selected=input;selected.hasNormal=(maps&2)!=0;selected.hasSpecular=(maps&1)!=0;
        if(!selected.hasNormal){selected.normalUV={};selected.tangents={};}if(!selected.hasSpecular)selected.specularUV={};
        std::vector<ImpostorMaterialLegacyStreamRun> runs;
        check(captureImpostorMaterialLegacyStream(selected,{{1,0,2,0,3}},runs)&&runs.size()==1,"only the compiled map permutation grants raw UV/tangent reads");
        const auto& vertex=runs[0].vertices[0];check(vertex.position==data.vertices[2].position&&vertex.color==data.vertices[2].color&&
            vertex.weights==data.vertices[2].weights&&vertex.uv[0]==data.vertices[2].uv[0],"compaction preserves first-use triangle order, original COLOR4U, skin and diffuse UV");
        check(vertex.uv[1]==(selected.hasNormal?data.vertices[2].uv[1]:std::array<float,2>{})&&
            vertex.uv[2]==(selected.hasSpecular?data.vertices[2].uv[2]:std::array<float,2>{}),"normal and specular use their separate actual coordinate streams");
    }
    for(unsigned mutation=0;mutation<7;++mutation){auto bad=input;bad.hasNormal=bad.hasSpecular=true;
        auto ranges=std::vector<ImpostorMeshSourceFaceRange>{{1,0,2,0,3}};
        switch(mutation){case 0:bad.indexed=true;break;case 1:bad.normalUV.bytes=1;break;case 2:bad.specularUV={};break;
        case 3:bad.tangents={};break;case 4:ranges[0].offset=1;break;case 5:ranges[0].node=128;break;case 6:bad.weights.bytes=1;break;}
        std::vector<ImpostorMaterialLegacyStreamRun> runs;check(!captureImpostorMaterialLegacyStream(bad,ranges,runs)&&runs.empty(),
            "missing active raw attributes and incomplete ownership partitions never produce partial runs");}
}
void generation(){ImpostorGenerationCaptureFlags flags;flags.materialProfile=true;flags.materialLegacy=true;flags.attachmentDraws=2;
    check(flags.valid(),"pure legacy profile grants no SIMPLE/PBR/old Mesh permission");
    ImpostorGenerationCapture capture(epoch);const auto depth=camera();
    check(capture.arm(frame,backend)&&capture.begin(ticket,cookie,stamp,extent,flags,&depth),"legacy capture starts under one real frame/ticket source envelope");
    auto source=packet(capture.sourceEpoch());
    for(unsigned pass=0;pass<24;++pass){check(capture.beginPass(ImpostorGenerationCapturePass::DeferredLegacyMaterial,nullptr,false,pass),
            "every actual material pool phase is witnessed in exact fullPass order");
        const bool populated=pass%3!=2;
        if(populated){check(capture.reserveReadback(12,65536),"legacy role ownership is reserved before source reads");
            check(capture.materialLegacyPhysicalDraw(cookie,capture.nextPhysicalSerial(),6,6,12,65536,pass),"one cross-node GL call is charged once");}
        check(capture.endPass(populated?1u:0u),"all eight emissive phases are witnessed empty and supported phases have exact physical census");}
    using Pass=ImpostorGenerationCapturePass;
    for(auto pass:{Pass::DeferredRigid,Pass::DeferredBody,Pass::DeferredNoop})check(capture.beginPass(pass)&&capture.endPass(0),"optional classic source passes remain explicitly empty");
    for(auto pass:{Pass::Post0,Pass::Post1})check(capture.beginPass(pass,nullptr,true)&&capture.endPass(0),"both source post passes remain witnessed empty");
    ImpostorGenerationCensus census;census.complete=true;
    check(capture.finish(ticket,cookie,census,nullptr,&source),"complete twenty-four-phase legacy source publishes one owned Material generation");
    ImpostorGenerationSource output;check(capture.take(output)&&output.valid()&&output.variant==ImpostorSourceVariant::Material&&
        output.materialSource.legacy.ready()&&output.materialSource.opaque.draws().empty(),"legacy-only output retains separate typed material payload and neutral PBR banks");
    for(unsigned mutation=0;mutation<7;++mutation){auto bad=source;
        switch(mutation){case 0:bad.legacyDraws[0].pass=2;break;case 1:bad.census.legacyPassRuns[2]=1;break;
        case 2:bad.events.erase(bad.events.begin());break;case 3:bad.legacyDraws[0].firstIndex++;break;
        case 4:bad.nodes[0].physicalDraws++;break;case 5:bad.legacyDraws[0].state.colorWriteMasks[3]=7;break;
        case 6:std::swap(bad.legacyDraws[0].pass,bad.legacyDraws[2].pass);break;}
        check(!bad.valid(),"unsupported emissive/order/physical/coverage mutation is rejected atomically");}
    ImpostorGenerationCapture skipped;check(skipped.arm(frame,backend)&&skipped.begin(ticket,cookie,stamp,extent,flags,&depth),"negative phase fixture arms");
    check(skipped.beginPass(Pass::DeferredLegacyMaterial,nullptr,false,0)&&skipped.endPass(0)&&
        skipped.beginPass(Pass::DeferredLegacyMaterial,nullptr,false,1)&&skipped.endPass(0),"supported phases can genuinely be empty");
    check(!skipped.beginPass(Pass::DeferredLegacyMaterial,nullptr,false,3),"empty emissive phase two cannot be skipped or inferred");
    Fixture data;ImpostorMaterialSourceCapture refused;check(refused.begin({frame,epoch,ticket.resource,ticket.generation},camera(),
        {{801,1,ImpostorMeshSourceNode::noParent,0}}),"negative emission fixture begins");auto emissive=data.source(2);
    check(!refused.appendLegacyPhysical(1,0,{emissive},{0},{{0,3}},0,3,data.pose(2),{}),"emissive alpha mode cannot masquerade as an opaque physical slot");
    ImpostorMaterialSourceCapture bright;check(bright.begin({frame,epoch,ticket.resource,ticket.generation},camera(),
        {{801,1,ImpostorMeshSourceNode::noParent,0}}),"negative brightness fixture begins");auto fullbright=data.source(0);fullbright.material.emissiveBrightness=.5f;
    check(!bright.appendLegacyPhysical(1,0,{fullbright},{0},{{0,3}},0,3,data.pose(0),{}),"non-boolean linked brightness cannot enter the source packet");
}
}
int main(){try{packet();stream();generation();std::cout<<"PASS material legacy source capture "<<checks<<" checks\n";return 0;}
    catch(const std::exception& error){std::cerr<<"FAIL material legacy source capture: "<<error.what()<<'\n';return 1;}}
