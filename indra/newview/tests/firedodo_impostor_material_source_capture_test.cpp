// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_impostor_generation_capture.h"
#include "../firedodo_impostor_material_source_capture.h"
#include "../firedodo_impostor_material_source_stream.h"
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
SkyTextureSnapshot image(Id id){SkyTextureSnapshot value;value.resource=id;value.revision=1;
    value.mips.push_back({1,1,{255,77,23,211}});return value;}
struct Fixture {
    std::array<SkyTextureSnapshot,4> images{{image(501),image(502),image(503),image(504)}};
    std::array<PbrMeshVertex,3> pbr{};
    std::array<GrassVertex,3> simple{};
    std::array<std::uint32_t,3> indices{{0,1,2}};
    Fixture(){for(unsigned at=0;at<3;++at){
        const std::array<float,3> p{{at==1?.2f:0.f,at==2?.2f:0.f,-2.f}};
        pbr[at].position=p;pbr[at].normal={{0,0,1}};pbr[at].tangent={{1,0,0,-1}};
        pbr[at].uv={{.25f,.75f}};pbr[at].color={{29,61,127,211}};pbr[at].weights={{109.5f,0,0,0}};
        simple[at].position=p;simple[at].normal=pbr[at].normal;simple[at].uv=pbr[at].uv;
        simple[at].color=pbr[at].color;simple[at].weights=pbr[at].weights;
    }}
    GrassDrawMatrices pose(bool rigged) const {GrassDrawMatrices value;value.modelView=identity;value.modelViewProjection=camera().projection;
        value.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
        if(rigged)value.skin.joints.assign(110,{{1,0,0,0,0,1,0,0,0,0,1,0}});return value;}
    PbrMeshDrawSource pbrSource(bool rigged,bool masked) const {PbrMeshDrawSource value;value.resource=701;value.revision=1;
        value.vertices=pbr.data();value.vertexCount=pbr.size();value.indices=indices.data();value.indexCount=indices.size();
        value.skinned=rigged;value.material.minimumAlpha=masked?.37f:-1.f;value.material.emissiveEnabled=true;
        value.material.emissiveColor={{.1f,.2f,.3f}};value.material.metallicFactor=.7f;value.material.roughnessFactor=.4f;
        for(unsigned role=0;role<4;++role)value.textures[role]=&images[role];return value;}
    GrassDrawSource simpleSource(bool rigged,bool masked) const {GrassDrawSource value;value.resource=702;value.revision=1;
        value.vertices=simple.data();value.vertexCount=simple.size();value.indices=indices.data();value.indexCount=indices.size();
        value.skinned=rigged;value.texture=&images[0];value.alphaCutoff=masked?.37f:0.f;return value;}
};
ImpostorGenerationCaptureFlags flags(){ImpostorGenerationCaptureFlags value;value.materialProfile=true;value.attachmentDraws=2;
    value.materialSimple=value.materialPbrOpaque=value.materialPbrMask=value.materialMask=true;return value;}
using Pass=ImpostorGenerationCapturePass;
const std::array<Pass,4> phases{{Pass::DeferredSimple,Pass::DeferredPbrOpaque,Pass::DeferredPbrMask,Pass::DeferredAlphaMask}};
ImpostorMaterialSourcePacket packet(Id sourceEpoch=epoch){
    Fixture data;ImpostorMaterialSourceCapture owner;
    check(owner.begin({frame,sourceEpoch,ticket.resource,ticket.generation},camera(),{{801,1,ImpostorMeshSourceNode::noParent,0},{802,1,0,0}}),
        "new profile begins with canonical linked nodes and an owned source camera");
    Id simpleSerial=0;
    for(unsigned family=0;family<4;++family)for(unsigned rigged=0;rigged<2;++rigged){
        const bool masked=family>=2;const auto pose=data.pose(rigged!=0);
        if(family==0 || family==3){auto source=data.simpleSource(rigged!=0,masked);auto child=source;child.resource++;
            AvatarDrawState state;state.scope=AvatarDrawScope::ImpostorGeneration;state.minimumAlpha=source.alphaCutoff;
            check(owner.appendPhysical(++simpleSerial,masked?ImpostorMeshSourceFamily::Mask:ImpostorMeshSourceFamily::Simple,
                {source,child},{0,1},{{13,3},{16,3}},13,6,pose,state),"mixed SIMPLE/MASK physical draw preserves both exact node intervals");
        }else {auto source=data.pbrSource(rigged!=0,masked);auto child=source;child.resource++;
            check(owner.appendPbrPhysical(rigged+1,masked,{source,child},{0,1},{{23,3},{26,3}},23,6,pose,{}),
                "PBR physical draw owns four roles, signed cutoff, raw streams and common linked bank");}
    }
    data.pbr[0].position[0]=99;data.images[0].mips[0].bytes[0]=0;
    ImpostorMaterialSourcePacket value;check(owner.finish(value)&&value.valid(),"all families freeze as one complete material packet");
    check(value.census.physicalDraws==8 && value.census.nativeRuns==16 && value.census.pbrRuns==8 &&
        value.census.maskRuns==8 && value.census.riggedRuns==8 && value.census.crossNodePhysicalDraws==8 &&
        value.nodes[0].physicalDraws==8 && value.simple.nodes[0].physicalDraws==4,"global and bank-local physical memberships remain distinct");
    check(value.opaque.vertices()[0].position[0]!=99 && value.opaque.textures()[0].mips[0].bytes[0]==255 &&
        value.opaque.vertices()[0].color==std::array<std::uint8_t,4>{{29,61,127,211}} &&
        value.opaque.vertices()[0].tangent[3]==-1 && value.opaqueView.matrices[2].skin.joints.size()==110,
        "deep ownership preserves independent image data, COLOR4U, tangent handedness and all 110 linked joints");
    check(!owner.finish(value),"collector is single-use after freeze");
    // finish clears output on refusal; return a fresh valid packet below.
    check(!value.valid(),"failed second finish cannot expose a stale success packet");
    return {};
}
ImpostorMaterialSourcePacket simplePacket(Id sourceEpoch=epoch){
    Fixture data;ImpostorMaterialSourceCapture owner;
    check(owner.begin({frame,sourceEpoch,ticket.resource,ticket.generation},camera(),{{801,1,ImpostorMeshSourceNode::noParent,0},{802,1,0,0}}),"packet fixture begins");
    Id simpleSerial=0;
    for(unsigned family=0;family<4;++family)for(unsigned rigged=0;rigged<2;++rigged){
        const bool masked=family>=2;const auto pose=data.pose(rigged!=0);
        if(family==0 || family==3){auto source=data.simpleSource(rigged!=0,masked);AvatarDrawState state;
            state.scope=AvatarDrawScope::ImpostorGeneration;state.minimumAlpha=source.alphaCutoff;
            check(owner.appendPhysical(++simpleSerial,masked?ImpostorMeshSourceFamily::Mask:ImpostorMeshSourceFamily::Simple,
                {source},{std::uint16_t(rigged)},{{13,3}},13,3,pose,state),"simple family fixture appends");
        }else {const auto source=data.pbrSource(rigged!=0,masked);
            check(owner.appendPbrPhysical(rigged+1,masked,{source},{std::uint16_t(rigged)},{{23,3}},23,3,pose,{}),"PBR family fixture appends");}
    }
    ImpostorMaterialSourcePacket value;check(owner.finish(value),"mixed material fixture freezes");return value;
}
void stream(){Fixture data;std::array<std::uint16_t,3> elements{{2,0,1}};ImpostorMaterialPbrStreamInput input;
    const auto field=[&](const void* value,std::size_t bytes){return ImpostorMeshSourceStreamField{
        static_cast<const std::uint8_t*>(value),sizeof(data.pbr)-bytes+sizeof(PbrMeshVertex),sizeof(PbrMeshVertex)};};
    // Fields retain the actual interleaved stride and a precise accessible byte tail.
    const auto exact=[&](const void* value){const auto offset=static_cast<const std::uint8_t*>(value)-reinterpret_cast<const std::uint8_t*>(data.pbr.data());
        return ImpostorMeshSourceStreamField{static_cast<const std::uint8_t*>(value),sizeof(data.pbr)-std::size_t(offset),sizeof(PbrMeshVertex)};};
    (void)field;input.positions=exact(data.pbr[0].position.data());input.normals=exact(data.pbr[0].normal.data());
    input.uvs=exact(data.pbr[0].uv.data());input.colors=exact(data.pbr[0].color.data());input.tangents=exact(data.pbr[0].tangent.data());
    input.weights=exact(data.pbr[0].weights.data());input.rigged=true;input.paletteSize=1;input.first=0;input.last=2;input.count=3;
    input.indices=reinterpret_cast<const std::uint8_t*>(elements.data());input.indexBytes=sizeof(elements);
    std::vector<ImpostorMaterialPbrStreamRun> runs;
    check(captureImpostorMaterialPbrStream(input,{{1,0,2,0,3}},runs)&&runs.size()==1&&runs[0].node==1,
        "stream lowering reads exact physical U16 triangle order and attributed node");
    check(runs[0].vertices[0].position==data.pbr[2].position && runs[0].vertices[0].weights==data.pbr[2].weights &&
        runs[0].vertices[0].color==data.pbr[2].color && runs[0].vertices[0].tangent==data.pbr[2].tangent,
        "stream compaction preserves raw color, tangent, weights and referenced first-use order");
    for(unsigned mutation=0;mutation<7;++mutation){auto bad=input;auto ranges=std::vector<ImpostorMeshSourceFaceRange>{{1,0,2,0,3}};
        switch(mutation){case 0:bad.indexed=true;break;case 1:bad.tangents.bytes=1;break;case 2:bad.colors.stride=1;break;
        case 3:ranges[0].offset=1;break;case 4:ranges[0].last=1;break;case 5:bad.paletteSize=2;break;case 6:ranges[0].node=128;break;}
        check(!captureImpostorMaterialPbrStream(bad,ranges,runs)&&runs.empty(),"unsupported or incomplete raw source refuses atomically");}
}
void generation(bool withBody=false){
    const auto profile=flags();check(profile.valid(),"Material grants its own profile only");
    for(unsigned mutation=0;mutation<6;++mutation){auto bad=profile;switch(mutation){case 0:bad.meshProfile=true;break;
        case 1:bad.meshSimple=true;break;case 2:bad.approvedSimpleAttachmentCookies[0]=1;break;
        case 3:bad.materialPbrOpaque=bad.materialPbrMask=false;break;case 4:bad.unsupportedDraws=1;break;
        case 5:bad.attachmentDraws=129;break;}check(!bad.valid(),"old permissions and unsupported draws never widen Material admission");}
    ImpostorGenerationCapture capture(epoch);const auto depth=camera();
    check(capture.arm(frame,backend)&&capture.begin(ticket,cookie,stamp,extent,profile,&depth),"generation arms separate material transaction");
    auto source=simplePacket(capture.sourceEpoch());
    for(auto phase:phases){check(capture.beginPass(phase),"material family opens in real viewer phase order");
        for(unsigned at=0;at<2;++at){check(capture.reserveReadback(4,65536),"frame quota is reserved before source ownership");
            check(capture.materialPhysicalDraw(cookie,capture.nextPhysicalSerial(),3,3,4,65536),"every physical material call is charged once");}
        check(capture.endPass(2),"material source prefix requires exact executed census");}
    check(capture.beginPass(Pass::DeferredRigid)&&capture.endPass(0),"empty rigid prefix is witnessed");
    check(capture.beginPass(Pass::DeferredBody),"body phase opens after every material family");
    std::array<AvatarVertex,3> bodyVertices{};auto bodyImage=image(905);
    std::array<std::uint32_t,3> bodyIndices{{0,1,2}};
    if(withBody){
        for(unsigned at=0;at<3;++at){bodyVertices[at].position={{at==1?.2f:0.f,at==2?.2f:0.f,-2.f}};
            bodyVertices[at].normal={{0,0,1}};bodyVertices[at].uv={{.25f,.75f}};bodyVertices[at].weight=.5f;}
        AvatarDrawMatrices pose;pose.body=true;pose.modelViewProjection=depth.projection;
        pose.hasSourceProjectionGLZ=true;pose.sourceRasterSubpixelBits=8;
        for(unsigned lane=0;lane<4;++lane)pose.sourceProjectionGLZ[lane]=2*depth.projection[8+lane]-depth.projection[12+lane];
        for(unsigned joint=0;joint<15;++joint){pose.palette[joint]={{1,0,0,0}};pose.palette[joint+15]={{0,1,0,0}};
            pose.palette[joint+30]={{0,0,1,0}};}
        AvatarDrawSource body;body.resource=906;body.revision=1;body.vertices=bodyVertices.data();body.vertexCount=bodyVertices.size();
        body.indices=bodyIndices.data();body.indexCount=bodyIndices.size();body.texture=&bodyImage;body.body=true;
        body.state.scope=AvatarDrawScope::ImpostorGeneration;body.state.minimumAlpha=.1f;
        check(capture.deferredDraw(cookie,capture.nextPhysicalSerial(),body,pose),"classic body enters its real physical phase after the complete PBR/SIMPLE event tape");
        bodyVertices[0].position[0]=91;bodyImage.mips[0].bytes[0]=0;
    }
    check(capture.endPass(withBody?1:0),"empty or populated classic body has its own exact physical census");
    check(capture.beginPass(Pass::DeferredNoop)&&capture.endPass(0),"noop phase is explicitly empty");
    check(capture.beginPass(Pass::Post0,nullptr,true)&&capture.endPass(0),"first post is witnessed empty");
    check(capture.beginPass(Pass::Post1,nullptr,true)&&capture.endPass(0),"second post is witnessed empty");
    ImpostorGenerationCensus census;census.complete=true;census.opaqueBodyDraws=withBody?1u:0u;
    check(capture.finish(ticket,cookie,census,nullptr,&source),"complete mixed source publishes Material variant");
    ImpostorGenerationSource frozen;check(capture.take(frozen)&&frozen.valid()&&frozen.variant==ImpostorSourceVariant::Material&&
        frozen.meshSource.neutral()&&frozen.avatar.draws().empty(),"new variant leaves all historical payloads neutral");
    check(frozen.materialSource.hasAvatar()==withBody && frozen.census.opaqueBodyDraws==(withBody?1u:0u),
        "optional body belongs to the Material payload while outer whole-avatar census remains exact");
    if(withBody){const auto& combined=frozen.materialSource;
        check(combined.events.size()==combined.census.nativeRuns+1 && combined.events.back().bank==ImpostorMaterialSourceBank::Avatar &&
            combined.events.back().draw==0 && combined.avatar.draws().size()==1 &&
            combined.avatar.vertices()[0].position[0]!=91 && combined.avatar.textures()[0].mips[0].bytes[0]==255,
            "body suffix is appended exactly once with deeply owned vertices, image and actual source projection");
        auto omitted=combined;omitted.events.pop_back();check(!omitted.valid(),"missing body suffix cannot certify a whole-avatar packet");
        auto reordered=combined;std::swap(reordered.events.front(),reordered.events.back());
        check(!reordered.valid(),"classic body cannot precede or interleave the material physical tape");
    }
    auto bad=source;bad.events.erase(bad.events.begin());check(!bad.valid(),"omitted physical prefix is never inferred");
    bad=source;std::swap(bad.events[1],bad.events[2]);check(!bad.valid(),"PBR bank reordering cannot change physical tape");
    bad=source;bad.opaqueDraws[0].firstIndex++;check(!bad.valid(),"original GL index span cannot gain a gap");
    bad=source;bad.nodes[0].physicalDraws++;check(!bad.valid(),"global node membership census is exact");
    bad=source;bad.opaqueDraws[0].state.colorWriteMasks[3]=7;check(!bad.valid(),"fourth attachment write state is part of the contract");
    ImpostorGenerationCapture early;check(early.arm(frame,backend)&&early.begin(ticket,cookie,stamp,extent,profile,&depth),"rejection fixture arms");
    check(!early.beginPass(Pass::DeferredPbrOpaque),"missing mandatory SIMPLE prefix refuses before PBR admission");
}
}
int main(){try{packet();stream();generation();generation(true);std::cout<<"PASS material source capture "<<checks<<" checks\n";return 0;}
    catch(const std::exception& error){std::cerr<<"FAIL material source capture: "<<error.what()<<'\n';return 1;}}
