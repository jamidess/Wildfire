// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include <windows.h>
#include "../firedodo_native_impostor_material_recorder.h"
#include <cstdlib>
#include <iostream>

namespace material_source_test
{
using namespace firedodo_native;
static unsigned checks=0;
static void need(bool value,const char* label){++checks;if(!value){std::cerr<<"FAIL "<<label<<std::endl;std::exit(1);}}
static std::array<float,16> identity(){return {{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};}
static ImpostorDepthCamera camera(){ImpostorDepthCamera value;value.enabled=true;value.frame=801;value.extent={16,16};value.view=identity();value.projection={{1,0,0,0,0,1,0,0,0,0,-16.f/15.f,-4.f/15.f,0,0,-1,0}};return value;}
static ImpostorMaterialSourcePacket packet(bool emissive=true)
{
    ImpostorMaterialSourcePacket value;value.depthCamera=camera();value.nodes={{1001,1,ImpostorMeshSourceNode::noParent,2},{1002,1,0,4}};
    std::array<SkyTextureSnapshot,4> images;
    for(unsigned role=0;role<4;++role){auto& image=images[role];image.resource=1101+role;image.revision=1;image.role=SkyTextureRole::Environment;image.filter=SkyTextureFilter::Point;image.u=image.v=SkyTextureWrap::Repeat;SkyTextureMip mip;mip.width=mip.height=1;mip.bytes={128,128,255,255};image.mips.push_back(std::move(mip));}
    std::array<PbrMeshVertex,4> vertices;const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    for(unsigned at=0;at<4;++at){vertices[at].position={{at%2?1.f:-1.f,at/2?1.f:-1.f,0}};vertices[at].normal={{0,0,1}};vertices[at].tangent={{1,0,0,1}};vertices[at].uv={{at%2?1.f:0.f,at/2?1.f:0.f}};vertices[at].color={{255,255,255,255}};vertices[at].weights={{.25f,109.75f,0,0}};}
    for(unsigned bank=0;bank<2;++bank){auto& snapshot=bank?value.mask:value.opaque;auto& view=bank?value.maskView:value.opaqueView;auto& proofs=bank?value.maskDraws:value.opaqueDraws;std::array<PbrMeshDrawSource,3> sources;
        view.width=view.height=16;
        for(unsigned at=0;at<3;++at){auto& source=sources[at];source.resource=2100+bank*100+at;source.revision=1;source.vertices=vertices.data();source.vertexCount=vertices.size();source.indices=indices.data();source.indexCount=indices.size();source.material.minimumAlpha=bank?.5f:-1.f;source.material.emissiveEnabled=emissive;source.material.emissiveColor=emissive?std::array<float,3>{{.3f,.7f,1.1f}}:std::array<float,3>{};source.skinned=at==2;for(unsigned role=0;role<4;++role)source.textures[role]=&images[role];
            GrassDrawMatrices pose;pose.modelView=identity();pose.modelView[11]=-3;pose.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
            pose.modelViewProjection=source.skinned?value.depthCamera.projection:impostorDepthMultiply(value.depthCamera.projection,pose.modelView);
            if(source.skinned){pose.skin.joints.resize(110,{{1,0,0,0,0,1,0,0,0,0,1,0}});pose.skin.joints[1][3]=-.2f;pose.skin.joints[109][3]=.1f;}
            view.matrices.push_back(std::move(pose));ImpostorMaterialPbrDraw proof;proof.node=static_cast<std::uint16_t>(at?1:0);proof.physicalSerial=at<2?1:2;proof.firstIndex=at<2?7+at*6:29;proof.indexCount=6;proofs.push_back(proof);
        }
        need(snapshot.capture({801,1,3100+bank,1},sources.data(),sources.size(),nullptr,bank?PbrMeshMode::AlphaMask:PbrMeshMode::Opaque)==GrassCheck::Ready,"owned typed PBR bank capture");
        const auto type=bank?ImpostorMaterialSourceBank::Mask:ImpostorMaterialSourceBank::Opaque;const auto first=value.events.size();for(unsigned at=0;at<3;++at)value.events.push_back({type,at});
        value.physical.push_back({type,1+bank*2,1,7,12,first,2,2});value.physical.push_back({type,2+bank*2,2,29,6,first+2,1,1});
    }
    value.census.complete=true;value.census.physicalDraws=4;value.census.nativeRuns=6;value.census.rootCount=1;value.census.nodeCount=2;value.census.staticRuns=4;value.census.riggedRuns=2;value.census.maskRuns=3;value.census.pbrRuns=6;value.census.crossNodePhysicalDraws=2;value.census.physicalNodeMemberships=6;return value;
}
static void run()
{
    for(bool emissive:{false,true}){
        auto source=packet(emissive);need(source.valid(),"complete opaque/mask static/rigged cross-node Material packet");need(source.frame()==801&&source.extent().width==16,"source camera identity");
        need(!source.neutral()&&source.triangleBase(0)==1&&source.triangleBase(1)==3&&source.triangleBase(5)==11,"one triangle owner space across typed banks");
        for(unsigned mutation=0;mutation<35;++mutation){auto bad=source;switch(mutation){
            case 0:bad.census.complete=false;break;case 1:bad.physical.clear();break;case 2:bad.events.erase(bad.events.begin());break;case 3:std::swap(bad.events[0],bad.events[1]);break;
            case 4:bad.events[1].draw=0;break;case 5:bad.physical[0].firstIndex=8;break;case 6:bad.physical[0].indexCount=9;break;case 7:bad.opaqueDraws[1].firstIndex=14;break;
            case 8:bad.opaqueDraws[1].firstIndex=12;break;case 9:bad.opaqueDraws[1].node=0;break;case 10:bad.nodes[1].physicalDraws=3;break;case 11:bad.census.crossNodePhysicalDraws=1;break;
            case 12:bad.census.physicalNodeMemberships=5;break;case 13:bad.physical[1].serial=1;break;case 14:bad.physical[1].bankSerial=1;break;case 15:bad.physical[0].firstEvent=1;break;
            case 16:bad.physical[0].eventCount=1;break;case 17:bad.physical[0].nodeCount=1;break;case 18:bad.maskDraws[2].physicalSerial=1;break;case 19:bad.opaqueView.matrices[1].modelView[3]=1;break;
            case 20:bad.opaqueDraws[1].state.frontFace=0x0900;break;case 21:bad.opaqueDraws[0].state.blendEnabled=true;break;case 22:bad.opaqueDraws[0].state.colorWriteMasks[3]=0;break;
            case 23:bad.opaqueDraws[0].state.depthWrite=false;break;case 24:bad.opaqueView.matrices[2].skin.joints.resize(2);break;case 25:bad.nodes[1].parent=1;break;case 26:bad.nodes[1].resource=bad.nodes[0].resource;break;
            case 27:bad.depthCamera.frame=802;break;case 28:bad.census.pbrRuns=5;break;case 29:bad.census.staticRuns=5;break;case 30:bad.census.maskRuns=2;break;case 31:bad.events[0].bank=ImpostorMaterialSourceBank::Avatar;break;
            case 32:bad.physical[0].firstIndex=(std::numeric_limits<std::uint32_t>::max)();break;case 33:bad.opaqueView.clear[0]=.1f;break;default:bad.simple.view.width=16;break;
        }need(!bad.valid(),"malformed cross-bank source is refused atomically");}
        std::uint64_t bytes=0;need(source.dynamicBytes(bytes)&&bytes>0,"all dynamic owned banks are charged");const auto before=bytes;source.events.push_back({ImpostorMaterialSourceBank::Avatar,0});need(source.dynamicBytes(bytes)&&bytes==before+sizeof(ImpostorMaterialSourceEvent),"invalid hidden event payload still consumes exact logical bytes");
        source={};need(source.neutral()&&source.dynamicBytes(bytes)&&bytes==0,"neutral profile has no dynamic permission or charge");source.opaqueDraws.push_back({});need(!source.neutral()&&source.dynamicBytes(bytes)&&bytes==sizeof(ImpostorMaterialPbrDraw),"hidden optional proof is not neutral or free");
    }
    std::cout<<"PASS material impostor source CPU "<<checks<<" checks devices=0 GLContexts=0"<<std::endl;
}
}
int main(){material_source_test::run();}
