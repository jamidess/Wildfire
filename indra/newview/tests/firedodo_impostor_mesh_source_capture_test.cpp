// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_gl_impostor_mesh_state_capture.h"
#include "../firedodo_impostor_mesh_source_capture.h"
#include "../firedodo_impostor_mesh_source_stream.h"
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>

namespace
{
using namespace firedodo_native;
unsigned checks=0;
void check(bool condition,const char* message) { ++checks; if(!condition) throw std::runtime_error(message); }
constexpr std::array<float,16> identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
struct Mock
{
    std::function<void(std::uint32_t,int*)> glGetIntegerv;
    std::function<void(std::uint32_t,float*)> glGetFloatv;
    std::function<void(std::uint32_t,double*)> glGetDoublev;
    std::function<void(std::uint32_t,unsigned char*)> glGetBooleanv;
    std::function<void(std::uint32_t,std::uint32_t,unsigned char*)> glGetBooleani_v;
    std::function<unsigned char(std::uint32_t)> glIsEnabled;
    std::function<unsigned char(std::uint32_t,std::uint32_t)> glIsEnabledi;
    std::function<int(std::uint32_t,const char*)> glGetUniformLocation;
    std::function<void(std::uint32_t,int,float*)> glGetUniformfv;
    std::function<void(std::uint32_t,int,int*)> glGetUniformiv;
    std::function<void(std::uint32_t,std::uint32_t,int*)> glGetProgramiv;
    std::function<void(std::uint32_t,std::uint32_t,int,int*,int*,std::uint32_t*,char*)> glGetActiveUniform;
    std::function<void(std::uint32_t)> glActiveTexture;
    std::function<unsigned()> glGetError;
    int active=0x84c0+7,current=97,samplerUnit=11,maskPlane=-1,blendPlane=-1;
    bool depth=true,write=true,skinLayout=true;
    std::map<std::string,int> locations{{"modelview_projection_matrix",1},{"projection_matrix",2},
        {"modelview_matrix",3},{"normal_matrix",4},{"texture_matrix0",5},{"minimum_alpha",6},
        {"mirror_flag",7},{"has_planar_mirror",8},{"tex0",9},{"tex1",10}};
    std::array<std::array<float,12>,110> joints{};
    float cutoff=.37f,mirror=0;
    Mock()
    {
        for(std::size_t joint=0;joint<joints.size();++joint)
            joints[joint]={{1,0,0,static_cast<float>(joint),0,1,0,0,0,0,1,0}};
        glGetIntegerv=[&](std::uint32_t field,int* value) {
            switch(field) {
                case 0x8b8d:*value=current;break;
                case 0x0ba2:value[0]=value[1]=0;value[2]=value[3]=16;break;
                case 0x0b74:*value=0x203;break;
                case 0x0b45:*value=0x405;break;
                case 0x0b46:*value=0x901;break;
                case 0x0b40:value[0]=0x1b02;break;
                case 0x9126:*value=1;break;
                case 0x935c:*value=0x8ca1;break;
                case 0x935d:*value=0x935e;break;
                case 0x84e0:*value=active;break;
                case 0x8b4d:*value=16;break;
                case 0x8069:*value=active==0x84c0+11?901:902;break;
                case 0x8919:*value=active==0x84c0+11?17:29;break;
                default:throw std::runtime_error("unexpected mesh source integer query");
            }
        };
        glGetFloatv=[](std::uint32_t,float*) { throw std::runtime_error("no disabled offset float read"); };
        glGetDoublev=[](std::uint32_t field,double* value) {
            check(field==0xb70,"only common effective depth range is read"); value[0]=0;value[1]=1;
        };
        glGetBooleanv=[&](std::uint32_t field,unsigned char* value) {
            check(field==0xb72,"only common depth write is queried"); *value=write?1:0;
        };
        glGetBooleani_v=[&](std::uint32_t field,std::uint32_t plane,unsigned char* value) {
            check(field==0xc23 && plane<4,"each source material write mask is observed");
            std::fill_n(value,4,static_cast<unsigned char>(static_cast<int>(plane)==maskPlane?0:1));
        };
        glIsEnabled=[&](std::uint32_t field) {
            return static_cast<unsigned char>((field==0xb71?depth:field==0xb44)?1:0);
        };
        glIsEnabledi=[&](std::uint32_t field,std::uint32_t plane) {
            check(field==0xbe2 && plane<4,"every indexed blend enable is observed");
            return static_cast<unsigned char>(static_cast<int>(plane)==blendPlane?1:0);
        };
        glGetUniformLocation=[&](std::uint32_t program,const char* name) {
            check(program==97,"actual source shader owns every queried uniform");
            const std::string text(name),prefix="matrixPalette[";
            if(text.compare(0,prefix.size(),prefix)==0) return 1000+std::stoi(text.substr(prefix.size()))*13;
            const auto found=locations.find(text);return found==locations.end()?-1:found->second;
        };
        glGetUniformfv=[&](std::uint32_t program,int location,float* value) {
            check(program==97,"effective source float uniforms use the same linked program");
            if(location>=1000) {
                const auto joint=static_cast<std::size_t>((location-1000)/13);
                check(joint<110 && (location-1000)%13==0,"joint queries use actual noncontiguous locations");
                std::copy(joints[joint].begin(),joints[joint].end(),value);return;
            }
            if(location==4) { const std::array<float,9> normal{{1,0,0,0,1,0,0,0,1}};std::copy(normal.begin(),normal.end(),value); }
            else if(location==6) *value=cutoff;
            else if(location==7) *value=mirror;
            else if(location==8) *value=0;
            else { std::copy(identity.begin(),identity.end(),value);if(location==5) value[12]=.25f; }
        };
        glGetUniformiv=[&](std::uint32_t program,int location,int* value) {
            check(program==97 && (location==9 || location==10),"only selected scalar samplers are read");
            *value=location==9?samplerUnit:3;
        };
        glGetProgramiv=[](std::uint32_t program,std::uint32_t field,int* value) {
            check(program==97,"linked skin metadata retains effective program");
            *value=field==0x8b82?1:field==0x8b86?1:32;
        };
        glGetActiveUniform=[&](std::uint32_t,std::uint32_t,int,int* length,int* count,std::uint32_t* type,char* name) {
            const std::string text="matrixPalette[0]";std::copy(text.begin(),text.end(),name);name[text.size()]=0;
            *length=static_cast<int>(text.size());*count=skinLayout?110:109;*type=0x8b68;
        };
        glActiveTexture=[&](std::uint32_t unit) { active=static_cast<int>(unit); };
        glGetError=[]() { return 0u; };
    }
};
void stateCapture()
{
    Mock api; ImpostorMeshDrawObservation observed;std::string diagnostic;
    const auto capture=[&](bool rigged=false,bool mask=false) {
        return captureImpostorMeshDrawState(api,97,rigged,mask,2,{16,16},observed,diagnostic,true);
    };
    check(capture() && observed.state.scope==AvatarDrawScope::ImpostorGeneration &&
        observed.textures==std::vector<std::uint32_t>{901,902} && observed.samplers==std::vector<std::uint32_t>{17,29} &&
        observed.animation[3]==.25f && api.active==0x84c0+7,"static source owns shuffled effective bindings and animated matrix");
    check(capture(true,true) && observed.pose.skin.joints.size()==110 && observed.state.minimumAlpha==.37f,
        "rigged MASK owns the exact full linked 110-joint bank and cutoff");
    const auto frozen=observed.pose.skin.joints[109];api.joints[109][3]=-91;
    check(observed.pose.skin.joints[109]==frozen,"later palette mutations cannot alter owned source state");
    api.skinLayout=false;check(!capture(true) && observed.textures.empty(),"wrong linked objectSkin extent rejects atomically");api.skinLayout=true;
    api.samplerUnit=16;check(!capture() && api.active==0x84c0+7 && observed.textures.empty(),"late sampler failure restores active unit and exposes no partial result");api.samplerUnit=11;
    api.blendPlane=1;check(!capture(),"source blending is rejected independently per MRT");api.blendPlane=-1;
    api.maskPlane=2;check(!capture(),"partial material plane writes are rejected");api.maskPlane=-1;
    api.mirror=1;check(!capture(),"unrepresented mirror clipping is rejected");api.mirror=0;
    api.write=false;check(!capture(),"missing actual source depth write rejects");api.write=true;
    api.current=12;check(!capture(),"foreign current shader rejects");api.current=97;
    api.locations.erase("normal_matrix");check(capture(true),"objectSkin source does not require optimized-away static normal matrix");
    check(!capture(),"static source still requires actual normal matrix");
}

struct Stream
{
    std::array<std::array<float,4>,12> positions{},weights{};
    std::array<std::array<float,3>,12> normals{};
    std::array<std::array<float,2>,12> uvs{};
    std::array<std::array<std::uint8_t,4>,12> colors{};
    std::array<std::uint16_t,10> indices{{65535,1,2,3,4,5,6,7,8,9}};
    Stream() {
        for(unsigned vertex=0;vertex<12;++vertex) {
            positions[vertex]={{static_cast<float>(vertex)*.05f,.1f,-2,0}};
            normals[vertex]={{0,0,1}};uvs[vertex]={{.2f,.7f}};colors[vertex]={{17,93,211,129}};
            weights[vertex]={{109.5f,0,0,0}};
            const std::uint32_t selector=vertex>=4 && vertex<=6?1u:0u;
            std::memcpy(positions[vertex].data()+3,&selector,4);
        }
        weights[10].fill(std::numeric_limits<float>::quiet_NaN());
    }
    ImpostorMeshSourceStreamInput input() const {
        ImpostorMeshSourceStreamInput value;
        value.positions={reinterpret_cast<const std::uint8_t*>(positions.data()),sizeof(positions),sizeof(positions[0])};
        value.normals={reinterpret_cast<const std::uint8_t*>(normals.data()),sizeof(normals),sizeof(normals[0])};
        value.uvs={reinterpret_cast<const std::uint8_t*>(uvs.data()),sizeof(uvs),sizeof(uvs[0])};
        value.colors={reinterpret_cast<const std::uint8_t*>(colors.data()),sizeof(colors),sizeof(colors[0])};
        value.weights={reinterpret_cast<const std::uint8_t*>(weights.data()),sizeof(weights),sizeof(weights[0])};
        value.indices=reinterpret_cast<const std::uint8_t*>(indices.data());value.indexBytes=sizeof(indices);
        value.first=1;value.last=10;value.offset=1;value.count=9;value.paletteSize=2;value.rigged=true;value.indexed=true;
        return value;
    }
};
void streamCapture()
{
    Stream input;std::vector<SimpleTextureBatch> groups;
    check(captureImpostorMeshSourceStream(input.input(),groups) && groups.size()==3 &&
        groups[0].textureIndex==0 && groups[1].textureIndex==1 && groups[2].textureIndex==0,
        "indexed source keeps contiguous physical 0/1/0 order without coalescing separated runs");
    check(groups[0].vertices.size()==3 && groups[2].vertices.size()==3 && groups[0].vertices[0].weights[0]==109.5f &&
        groups[0].vertices[0].color==std::array<std::uint8_t,4>{{17,93,211,129}},
        "only referenced source corners survive and packed tail-joint weights/COLOR4U remain verbatim");
    input.indices[3]=11;check(!captureImpostorMeshSourceStream(input.input(),groups) && groups.empty(),"outside-range source index refuses without stale groups");input.indices[3]=3;
    auto shortField=input.input();shortField.weights.bytes=16;
    check(!captureImpostorMeshSourceStream(shortField,groups),"truncated effective weight stream refuses");
    auto invalidTriangle=input.input();std::uint32_t selector=1;std::memcpy(input.positions[2].data()+3,&selector,4);
    check(!captureImpostorMeshSourceStream(invalidTriangle,groups),"mixed selector triangle cannot fabricate material ownership");
}

SkyTextureSnapshot image(Id resource)
{
    SkyTextureSnapshot result;result.resource=resource;result.revision=1;result.filter=SkyTextureFilter::Point;
    result.mips.push_back({1,1,{31,79,157,255}});return result;
}
ImpostorDepthCamera camera()
{
    ImpostorDepthCamera result;result.enabled=true;result.frame=1;result.extent={16,16};result.view=identity;
    result.projection={{1.3f,0,0,0,0,1.2f,0,0,0,0,-1.01f,-.101f,0,0,-1,0}};
    check(result.valid(),"portable source fixture owns valid camera metadata");return result;
}
void collectorCapture()
{
    const auto depth=camera();Stream stream;std::vector<SimpleTextureBatch> groups;
    check(captureImpostorMeshSourceStream(stream.input(),groups),"collector fixture uses real contiguous raw stream lowering");
    auto first=image(901),second=image(902);
    GrassDrawMatrices pose;pose.modelView=identity;pose.modelViewProjection=depth.projection;
    pose.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
    pose.skin.joints.assign(110,{{1,0,0,0,0,1,0,0,0,0,1,0}});
    std::vector<GrassDrawSource> sources;
    for(const auto& group:groups) {
        GrassDrawSource source;source.resource=100;source.revision=1;source.skinned=true;
        source.vertices=group.vertices.data();source.vertexCount=group.vertices.size();
        source.indices=group.indices.data();source.indexCount=group.indices.size();
        source.texture=group.textureIndex?&second:&first;source.alphaCutoff=.37f;sources.push_back(source);
    }
    AvatarDrawState state;state.scope=AvatarDrawScope::ImpostorGeneration;state.minimumAlpha=.37f;
    std::vector<ImpostorMeshSourceNode> nodes{{501,1,ImpostorMeshSourceNode::noParent,0},{502,2,0,0}};
    ImpostorMeshSourceCapture capture;ImpostorMeshSourcePacket packet;
    check(capture.begin({1,2,3,4},depth,nodes),"linked mesh source begins independently of classic attachment proof");
    check(capture.appendPhysical(1,1,ImpostorMeshSourceFamily::Mask,sources,pose,state),"one physical rigged MASK owns three consecutive texture runs");
    groups[0].vertices[0].position[0]=91;first.mips[0].bytes[0]=0;pose.skin.joints[109][3]=88;
    check(capture.finish(packet) && packet.valid() && !packet.hasAvatar() && packet.census.physicalDraws==1 &&
        packet.census.nativeRuns==3 && packet.census.riggedRuns==3 && packet.nodes[1].physicalDraws==1,
        "fully mesh-covered avatar publishes complete owned packet without requiring visible classic body");
    check(packet.geometry.vertices()[0].position[0]!=91 && packet.geometry.textures()[0].mips[0].bytes[0]==31 &&
        packet.view.matrices[0].skin.joints[109][3]==0,"packet deeply owns source vertices, authored material and effective joint tail");
    check(!capture.finish(packet) && packet.neutral(),"completed capture cannot be published twice");
    check(capture.begin({1,2,3,4},depth,nodes),"independent retry creates a fresh generation scope");
    check(!capture.appendPhysical(2,1,ImpostorMeshSourceFamily::Mask,sources,pose,state) &&
        !capture.finish(packet) && packet.neutral(),"missing physical source event fails entire packet");
    nodes[1].parent=1;check(!capture.begin({1,2,3,4},depth,nodes),"cycle/non-topological linked tree refuses");nodes[1].parent=0;
    check(capture.begin({1,2,3,4},depth,nodes),"fresh source after topology refusal");
    capture.cancel("unrepresented-source-family");check(!capture.finish(packet) && packet.neutral(),"unrepresented physical source family cannot publish a supported subset");
}
}
int main()
{
    try { stateCapture();streamCapture();collectorCapture();std::cout<<"PASS "<<checks<<" mesh source capture checks\n";return 0; }
    catch(const std::exception& error) { std::cerr<<"FAIL "<<error.what()<<" after "<<checks<<" checks\n";return 1; }
}
