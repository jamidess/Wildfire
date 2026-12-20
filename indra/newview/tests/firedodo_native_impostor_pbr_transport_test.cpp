// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Complete optional PBR impostor transport. The GL atlas is a reference only;
// native source/cache inputs are original geometry, images and linked state.
#pragma push_macro("main")
#undef main
#define main pbrTransportUnusedBindMain
#include "firedodo_native_impostor_pbr_bind_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_native_impostor_material_recorder.h"

namespace impostor_pbr_transport_test
{
namespace base=impostor_test;namespace prior=impostor_mesh_source_test;
namespace source=impostor_simple_attachment_test;namespace bind=impostor_pbr_bind_test;
namespace gl=base::gl;namespace accepted=legacy_ssr_test;
using namespace firedodo_native;
using Image=base::Image;using Pixel=base::Pixel;
using Matrix=source::Matrix;
constexpr unsigned side=base::side;static unsigned checks=0;
static void check(bool value,const char* label){++checks;require(value,label);}
struct Authored
{
    std::array<bind::Input,4> pbr;
    std::vector<prior::Draw> simple;
    std::vector<base::Fixture> system;
    unsigned phase=0;
};
static Authored authored(unsigned phase,bool mixed)
{
    Authored out;out.phase=phase;
    for(unsigned at=0;at<4;++at){auto& input=out.pbr[at];input=bind::authored(0);input.weighted=(at&1u)!=0;input.masked=at>=2;input.emissive=true;input.feature=0;
        const float distance=3.8f-.45f*at;
        input.pose.modelView=source::identity();input.pose.modelView[8]=.023f;input.pose.modelView[9]=-.017f;input.pose.modelView[11]=-distance;
        input.pose.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
        input.pose.modelViewProjection=input.weighted?source::projection():source::multiply(source::projection(),input.pose.modelView);
        input.pose.skin.joints.clear();
        input.geometry.indices={{0,1,2,2,1,3}};
        if(input.weighted){input.pose.skin.joints.resize(110,{{1,0,0,0,0,1,0,0,0,0,1,0}});
            input.pose.skin.joints[0]={{.97f,.02f,0,phase?.17f:.03f,0,1.02f,0,-.02f,0,0,1,0}};
            input.pose.skin.joints[1]={{1,0,0,.67f,0,1,0,-.41f,0,0,1,.19f}};
            input.pose.skin.joints[109]={{1.03f,-.01f,0,phase?-.13f:.02f,.02f,.97f,0,.03f,0,0,1,phase?.06f:0.f}};}
        const float left=-.91f+.29f*at,right=.91f-.07f*at;
        for(unsigned vertex=0;vertex<4;++vertex){auto& value=input.geometry.vertices[vertex];value.position={{(vertex%2?right:left)*distance,(vertex/2?.73f:-.73f)*distance,0}};
            value.normal={{.28f,.36f,.88994384f}};value.tangent={{.96f,-.28f,-.17f,1}};value.weights={{.25f,109.75f,0,0}};value.color={{255,255,255,255}};value.uv={{vertex%2?1.f:0.f,vertex/2?1.f:0.f}};}
        input.geometry.material.minimumAlpha=input.masked?.43f:-1.f;
        input.geometry.animation[3]=phase?.2137f:.037f;input.geometry.animation[7]=phase?.1731f:.051f;
        for(unsigned role=0;role<7;++role){input.images[role].resource+=100*at+1000*phase;input.images[role].revision=skyTextureContentRevision(input.images[role]);}
        input.configure();
    }
    if(mixed){auto original=prior::authored(phase,true);out.simple={original.mesh[0],original.mesh[2]};out.system=original.system;
        for(unsigned at=0;at<out.simple.size();++at){auto& draw=out.simple[at];draw.node=static_cast<std::uint16_t>(at);draw.serial=at+1;
            // SIMPLE covers a separate left strip, MASK a separate right strip,
            // so all typed banks and both legacy policies remain observable.
            auto& face=draw.face;face.pose.modelView[11]=at?-1.9f:-3.95f;face.pose.modelViewProjection=source::multiply(source::projection(),face.pose.modelView);
            const float distance=-face.pose.modelView[11],left=at?.60f:-.97f,right=at?.94f:-.68f;
            for(unsigned vertex=0;vertex<4;++vertex)face.vertices[vertex].position={{(vertex%2?right:left)*distance,(vertex/2?.86f:-.86f)*distance,0}};
        }
    }
    return out;
}
static ImpostorGenerationSource packet(const Authored& input,const std::array<bind::Captured,4>* observed=nullptr,Id generation=1)
{
    ImpostorGenerationSource result;result.variant=ImpostorSourceVariant::Material;result.identity={92001,92002,generation,1703};result.census.complete=true;
    auto& out=result.materialSource;out.depthCamera=source::camera(801);
    const auto nodes=input.simple.size()+input.pbr.size();out.nodes.resize(nodes);
    for(std::size_t at=0;at<nodes;++at)out.nodes[at]={94000+at,1,at?std::uint16_t(0):ImpostorMeshSourceNode::noParent,1};
    if(!input.simple.empty()){
        auto& simple=out.simple;simple.depthCamera=out.depthCamera;simple.view.width=simple.view.height=side;simple.nodes=out.nodes;
        for(auto& node:simple.nodes)node.physicalDraws=0;
        std::vector<GrassDrawSource> draws;
        for(std::size_t at=0;at<input.simple.size();++at){const auto& draw=input.simple[at];auto authoredDraw=draw.face.draw();authoredDraw.skinned=false;authoredDraw.alphaCutoff=draw.face.state.minimumAlpha;draws.push_back(authoredDraw);simple.view.matrices.push_back(draw.face.pose);
            simple.draws.push_back({draw.face.state,draw.masked?ImpostorMeshSourceFamily::Mask:ImpostorMeshSourceFamily::Simple,static_cast<std::uint16_t>(at),at+1});
            simple.runSpans.push_back({0,6});simple.physical.push_back({at+1,0,6,at,1,1});++simple.nodes[at].physicalDraws;}
        check(simple.geometry.capture({801,1,94100,1},draws.data(),draws.size())==GrassCheck::Ready,"mixed original SIMPLE/MASK geometry is owned");
        simple.census.complete=true;simple.census.physicalDraws=simple.census.nativeRuns=input.simple.size();simple.census.rootCount=1;simple.census.nodeCount=nodes;simple.census.staticRuns=input.simple.size();simple.census.maskRuns=1;simple.census.physicalNodeMemberships=input.simple.size();
    }
    for(unsigned bank=0;bank<2;++bank){auto& data=bank?out.mask:out.opaque;auto& view=bank?out.maskView:out.opaqueView;auto& proofs=bank?out.maskDraws:out.opaqueDraws;view.width=view.height=side;std::array<PbrMeshDrawSource,2> draws;
        for(unsigned lane=0;lane<2;++lane){const auto at=bank*2+lane;const auto& inputDraw=input.pbr[at];auto& draw=draws[lane];draw=inputDraw.geometry.source(94200+at);draw.skinned=inputDraw.weighted;
            draw.material=observed?(*observed)[at].material:inputDraw.geometry.material;draw.material.emissiveEnabled=true;draw.textureMatrix=observed?(*observed)[at].animation:inputDraw.geometry.animation;
            const auto selected=inputDraw.selected();for(unsigned role=0;role<4;++role)draw.textures[role]=&inputDraw.images[selected[role]];
            view.matrices.push_back(observed?(*observed)[at].pose:inputDraw.pose);ImpostorMaterialPbrDraw proof;proof.node=static_cast<std::uint16_t>(input.simple.size()+at);proof.physicalSerial=lane+1;proof.firstIndex=0;proof.indexCount=6;proofs.push_back(proof);}
        check(data.capture({801,1,94300+bank,1},draws.data(),draws.size(),nullptr,bank?PbrMeshMode::AlphaMask:PbrMeshMode::Opaque)==GrassCheck::Ready,"original material geometry and linked state become an owned typed source bank");}
    const auto event=[&](ImpostorMaterialSourceBank bank,std::size_t draw,Id local){const auto first=out.events.size();out.events.push_back({bank,draw});out.physical.push_back({bank,out.physical.size()+1,local,0,6,first,1,1});};
    if(!input.simple.empty())event(ImpostorMaterialSourceBank::Simple,0,1);
    for(unsigned at=0;at<2;++at)event(ImpostorMaterialSourceBank::Opaque,at,at+1);
    for(unsigned at=0;at<2;++at)event(ImpostorMaterialSourceBank::Mask,at,at+1);
    if(!input.simple.empty())event(ImpostorMaterialSourceBank::Simple,1,2);
    if(!input.system.empty()) {std::vector<AvatarDrawSource> draws;for(std::size_t at=0;at<input.system.size();++at){draws.push_back(input.system[at].draw(94400+at));out.avatarView.matrices.push_back(input.system[at].pose);out.events.push_back({ImpostorMaterialSourceBank::Avatar,at});result.census.opaqueBodyDraws+=input.system[at].pose.body;result.census.rigidEyeDraws+=!input.system[at].pose.body;}
        check(out.avatar.capture({801,1,94499,1},draws.data(),draws.size())==GrassCheck::Ready,"optional original classic rigid/body source is independently owned");out.avatarView.width=out.avatarView.height=side;}
    out.census.complete=true;out.census.physicalDraws=out.census.nativeRuns=nodes;out.census.rootCount=1;out.census.nodeCount=nodes;out.census.staticRuns=2+input.simple.size();out.census.riggedRuns=2;out.census.maskRuns=2+(!input.simple.empty()?1:0);out.census.pbrRuns=4;out.census.physicalNodeMemberships=nodes;
    return result;
}
static void cpu()
{
    for(unsigned phase=0;phase<2;++phase)for(bool mixed:{false,true}){auto value=packet(authored(phase,mixed));check(value.valid(),"complete pure/mixed typed material source is valid without allocating either graphics API");check(value.materialPlaneCount()==4&&value.preservesPbrMaterials()&&value.materialSource.hasAvatar()==mixed,"four material planes and optional classic body are explicit");
        std::uint64_t bytes=0;check(impostorCacheSourceAtlasBytes(value,bytes)&&bytes==std::uint64_t(side)*side*88,"canonical material plus private geometric orientation reserves 88 bytes per pixel");
        for(unsigned mutation=0;mutation<7;++mutation){auto bad=value;switch(mutation){case 0:bad.variant=ImpostorSourceVariant::Mesh;break;case 1:bad.materialSource.census.pbrRuns=0;break;case 2:bad.materialSource.opaqueDraws[0].state.colorWriteMasks[3]=0;break;case 3:bad.materialSource.opaqueView.matrices[1].skin.joints.resize(2);break;case 4:bad.materialSource.events[0].draw=12;break;case 5:bad.materialSource.depthCamera.enabled=false;break;default:bad.materialSource.maskDraws[0].state.blendEnabled=true;break;}check(!bad.valid(),"partial material profiles are refused atomically");}}
    std::cout<<"PASS native PBR transport CPU "<<checks<<" checks devices=0 GLContexts=0"<<std::endl;
}
static void canonicalSource(base::GlTargets& target)
{
    auto& api=target.stock.api;api.glActiveTexture(GL_TEXTURE0+15);glBindTexture(GL_TEXTURE_2D,target.depth);glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT24,side,side,0,GL_DEPTH_COMPONENT,GL_FLOAT,nullptr);
    api.glBindFramebuffer(GL_FRAMEBUFFER,target.fbo);api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,target.depth,0);
    check(target.count==4&&api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"source GL owns four actual canonical material planes and one common D24, never separate D32 composites");
}
struct GeometryOracle
{
    base::Oracle& stock;GLuint fbo=0,texture=0;std::array<GLuint,4> pbr{};std::array<GLuint,2> simple{};
    explicit GeometryOracle(base::Oracle& owner,GLuint depth):stock(owner){auto& api=stock.api;api.glGenFramebuffers(1,&fbo);api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);glGenTextures(1,&texture);api.glActiveTexture(GL_TEXTURE0+15);glBindTexture(GL_TEXTURE_2D,texture);glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,side,side,0,GL_RGBA,GL_FLOAT,nullptr);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture,0);api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,depth,0);check(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"separate independent triangle-gradient reference shares final GL D24");
        for(unsigned at=0;at<4;++at)pbr[at]=program(true,(at&1u)!=0);for(unsigned at=0;at<2;++at)simple[at]=program(false,at!=0);}
    GLuint program(bool material,bool weighted){auto prefix=stock.prefixSimple();const std::string old="#define MAX_JOINTS_PER_MESH_OBJECT 2\n";const auto found=prefix.find(old);if(found!=std::string::npos)prefix.replace(found,old.size(),"#define MAX_JOINTS_PER_MESH_OBJECT 110\n");prefix="#version 450 core\n"+prefix.substr(prefix.find('\n')+1);if(weighted)prefix+="#define HAS_SKIN 1\n";const auto out=stock.api.glCreateProgram();
        stock.attach(out,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile(material?"class1/deferred/textureUtilV.glsl":"class1/objects/nonindexedTextureV.glsl"));if(weighted)stock.attach(out,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/avatar/objectSkinV.glsl"));stock.attach(out,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile(material?"class1/deferred/pbropaqueV.glsl":"class1/deferred/diffuseV.glsl"));
        stock.attach(out,GL_FRAGMENT_SHADER,prefix+"uniform float triangleBase;out vec4 frag_color;void main(){frag_color=vec4(dFdxFine(gl_FragCoord.z),-dFdyFine(gl_FragCoord.z),triangleBase+float(gl_PrimitiveID),1);}\n");stock.outputLocation(out,0,"frag_color");stock.link(out,"independent original triangle D24 gradients and global ownership");return out;}
    void begin(){stock.api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);glDrawBuffer(GL_COLOR_ATTACHMENT0);glViewport(0,0,side,side);glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);glClearColor(0,0,0,0);glClear(GL_COLOR_BUFFER_BIT);glEnable(GL_DEPTH_TEST);glDepthFunc(GL_EQUAL);glDepthMask(GL_FALSE);glDisable(GL_BLEND);glDisable(GL_CULL_FACE);}
    std::array<Pixel,side*side> read(){std::array<Pixel,side*side> bottom{},out{};glReadBuffer(GL_COLOR_ATTACHMENT0);glReadPixels(0,0,side,side,GL_RGBA,GL_FLOAT,bottom.data());for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x)out[y*side+x]=bottom[(side-1-y)*side+x];check(glGetError()==GL_NO_ERROR&&gl::errors==0,"independent original geometry readback is clean");return out;}
    ~GeometryOracle(){stock.api.glBindFramebuffer(GL_FRAMEBUFFER,stock.fbo);stock.api.glDeleteFramebuffers(1,&fbo);glDeleteTextures(1,&texture);for(auto value:pbr)stock.api.glDeleteProgram(value);for(auto value:simple)stock.api.glDeleteProgram(value);}
};
// Original stock SIMPLE shader and original indexed vertex ordering. The
// metadata pass changes only fragment output and fixed EQUAL/write-off state.
static void simpleDraw(base::Oracle& stock,const prior::Draw& input,GLuint program,bool metadata,float first)
{
    const auto& face=input.face;auto& api=stock.api;api.glUseProgram(program);stock.program=program;auto clip=face.pose.modelViewProjection;for(unsigned c=0;c<4;++c)clip[8+c]=2*face.pose.modelViewProjection[8+c]-face.pose.modelViewProjection[12+c];stock.matrix(api.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_TRUE,clip.data());stock.matrix(api.glGetUniformLocation(program,"modelview_matrix"),1,GL_TRUE,face.pose.modelView.data());stock.matrix(api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,face.textureMatrix.data());std::array<float,9> normal{};for(unsigned r=0;r<3;++r)for(unsigned c=0;c<3;++c)normal[r*3+c]=face.pose.normalTransform[r*4+c];api.glUniformMatrix3fv(api.glGetUniformLocation(program,"normal_matrix"),1,GL_TRUE,normal.data());
    GLuint texture=0;if(metadata)stock.f("triangleBase",first);else{stock.f("minimum_alpha",face.state.minimumAlpha);glGenTextures(1,&texture);api.glActiveTexture(GL_TEXTURE5);glBindTexture(GL_TEXTURE_2D,texture);const auto& mip=face.image.mips[0];glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,mip.width,mip.height,0,GL_RGBA,GL_FLOAT,mip.bytes.data());glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);api.glUniform1i(api.glGetUniformLocation(program,"diffuseMap"),5);}
    GLuint buffer=0,elements=0;api.glGenBuffers(1,&buffer);api.glGenBuffers(1,&elements);api.glBindVertexArray(stock.vao);api.glBindBuffer(GL_ARRAY_BUFFER,buffer);api.glBufferData(GL_ARRAY_BUFFER,sizeof(face.vertices),face.vertices.data(),GL_STATIC_DRAW);api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,elements);api.glBufferData(GL_ELEMENT_ARRAY_BUFFER,sizeof(face.indices),face.indices.data(),GL_STATIC_DRAW);std::vector<GLuint> enabled;
    const auto field=[&](const char* name,unsigned size,GLenum type,bool normalized,std::size_t offset){const auto location=stock.attribute(program,name);if(location<0)return;stock.enable(location);stock.pointer(location,size,type,normalized?GL_TRUE:GL_FALSE,sizeof(GrassVertex),reinterpret_cast<const void*>(offset));enabled.push_back(location);};field("position",3,GL_FLOAT,false,offsetof(GrassVertex,position));field("normal",3,GL_FLOAT,false,offsetof(GrassVertex,normal));field("texcoord0",2,GL_FLOAT,false,offsetof(GrassVertex,uv));field("diffuse_color",4,GL_UNSIGNED_BYTE,true,offsetof(GrassVertex,color));glDrawElements(GL_TRIANGLES,6,GL_UNSIGNED_INT,nullptr);for(auto value:enabled)stock.disable(value);api.glDeleteBuffers(1,&buffer);api.glDeleteBuffers(1,&elements);if(texture)glDeleteTextures(1,&texture);check(glGetError()==GL_NO_ERROR&&gl::errors==0,"original independent indexed SIMPLE draw is clean");
}
struct SourceReference{Image image;std::array<Pixel,side*side> geometry{};std::array<bind::Captured,4> captures;};
static SourceReference renderSource(base::Oracle& stock,bind::Oracle& material,prior::MeshOracle& simple,base::GlTargets& atlas,GeometryOracle& geometry,Authored& input)
{
    SourceReference out;atlas.bind();for(auto& draw:input.pbr)material.upload(draw);
    if(!input.simple.empty())simpleDraw(stock,input.simple[0],simple.programs[0],false,0);
    for(unsigned at=0;at<4;++at){auto& draw=input.pbr[at];material.prepare(draw);LLViewerFetchedTexture::sWhiteImagep=&draw.textures[4];LLViewerFetchedTexture::sFlatNormalImagep=&draw.textures[5];LLPipeline::sShadowRender=LLPipeline::sImpostorRender=true;draw.material.bind(draw.media);out.captures[at]=material.capture(draw);material.verify(out.captures[at],material.expected(draw));glEnable(GL_CULL_FACE);glCullFace(GL_BACK);glFrontFace(GL_CCW);material.draw(draw);}
    if(!input.simple.empty()){glDisable(GL_CULL_FACE);simpleDraw(stock,input.simple[1],simple.programs[2],false,0);}
    for(const auto& draw:input.system)stock.draw(draw);impostor_post_test::mask(stock);out.image=atlas.read();
    geometry.begin();float first=1;
    if(!input.simple.empty()){simpleDraw(stock,input.simple[0],geometry.simple[0],true,first);first+=2;}
    for(unsigned at=0;at<4;++at){const auto index=(input.pbr[at].weighted?1u:0u)+2;const auto saved=material.programs[index];material.programs[index]=geometry.pbr[index];material.prepare(input.pbr[at]);stock.f("triangleBase",first);material.draw(input.pbr[at]);material.programs[index]=saved;first+=2;}
    if(!input.simple.empty())simpleDraw(stock,input.simple[1],geometry.simple[0],true,first);
    out.geometry=geometry.read();return out;
}
struct Observation{Image image;std::array<Pixel,side*side> geometry{};};
static NativeImpostorAtlasImage cached(ID3D12Device* device,ID3D12CommandQueue* queue,ImpostorGenerationSource input)
{
    NativeImpostorCache cache;const ImpostorCacheStamp stamp{1,1,1};const auto identity=input.identity;
    check(cache.create(device,queue,1703)==S_OK&&cache.invalidate(identity.avatar,identity.resource,stamp)==S_OK,"independent typed native cache lineage");
    prior::Gate held(device,queue);const auto begin=accepted::info->GetNumStoredMessages();std::string diagnostic;
    const HRESULT hr=cache.request(input,stamp,nullptr,nullptr,&diagnostic);
    base::samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());base::clearSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
    if(hr!=S_OK){std::cerr<<"Material cache request HRESULT=0x"<<std::hex<<static_cast<unsigned long>(hr)<<std::dec<<" diagnostic="<<diagnostic<<std::endl;
        for(UINT64 at=begin;at<accepted::info->GetNumStoredMessages();++at){SIZE_T bytes=0;if(FAILED(accepted::info->GetMessage(at,nullptr,&bytes)))continue;std::vector<unsigned char> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());if(SUCCEEDED(accepted::info->GetMessage(at,message,&bytes)))std::cerr<<"Native diagnostic "<<message->ID<<": "<<message->pDescription<<std::endl;}}
    check(hr==S_OK&&cache.pendingSource(identity,stamp),"complete typed material source enters actual NativeImpostorCache producer");NativeImpostorAtlasImage image;
    check(cache.acquire(identity.avatar,identity.resource,stamp,image)==S_FALSE&&!image.valid(),"held original producer fence forbids early publication");input={};held.release();prior::drain(device,queue);std::size_t published=0,discarded=0;
    check(cache.poll(&published,&discarded)==S_OK&&published==1&&!discarded&&cache.acquire(identity.avatar,identity.resource,stamp,image)==S_OK&&image.valid(),"owned source pixels publish only after authoritative producer retirement");
    check(image.sourceRasterMode()==ImpostorAvatarRasterMode::DepthOnlyMirrored&&image.sourceRasterViewport()==0&&image.sourceYMirrored()&&image.sourceSamplingPolicy()==ImpostorSourceSamplingPolicy::CanonicalReference,"published typed source has explicit mirrored canonical provenance");
    check(cache.close()==S_OK,"consumer-owned material lease survives closed cache owner");return image;
}
struct DepthReference {
    base::Oracle& stock; GLuint program=0,geometry=0;
    explicit DepthReference(base::Oracle& owner,GLuint sourceGeometry=0):stock(owner),geometry(sourceGeometry) {
        const auto prefix=stock.prefixSimple(); program=stock.api.glCreateProgram();
        stock.attach(program,GL_VERTEX_SHADER,prefix+R"(
uniform mat4 sourceProjection,sourceView,mainProjection,mainView;
in vec2 texcoord0;out vec2 sourceUV;
void main(){sourceUV=texcoord0;vec4 p=inverse(sourceProjection)*vec4(texcoord0*2-1,.5,1);p/=p.w;
p=mainProjection*mainView*inverse(sourceView)*p;gl_Position=vec4(p.xy,0,p.w);}
)");
        stock.attach(program,GL_FRAGMENT_SHADER,prefix+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile("class1/deferred/globalF.glsl"));
        stock.attach(program,GL_FRAGMENT_SHADER,prefix+R"(
uniform mat4 sourceProjection,sourceView,mainProjection,mainView;
uniform sampler2D diffuseMap,specularMap,normalMap,sourceDepth,sourceGeometry,emissiveMap;
uniform float minimum_alpha,maskThreshold;uniform int geometryMode;
in vec2 sourceUV;out vec4 frag_data[4];
vec4 decodeNormal(vec4 norm);vec4 encodeNormal(vec3 n,float env,float flag);
vec4 sourceNormal(vec2 uv,vec4 owner,ivec2 selectedPoint){
ivec2 extent=textureSize(normalMap,0);vec2 position=uv*vec2(extent)-.5;
ivec2 first=ivec2(floor(position));vec2 fraction=fract(position);vec4 sum=vec4(0);float total=0;bool complete=true;
for(int y=0;y<2;++y)for(int x=0;x<2;++x){
ivec2 at=clamp(first+ivec2(x,y),ivec2(0),extent-1);
float a=texelFetch(diffuseMap,at,0).a,z=texelFetch(sourceDepth,at,0).r;
bool covered=a>=minimum_alpha&&!isnan(z)&&!isinf(z)&&z>=0&&z<maskThreshold;
if(owner.w==1){vec4 tap=texelFetch(sourceGeometry,at,0);covered=covered&&tap.w==1&&tap.z==owner.z&&!any(isnan(tap))&&!any(isinf(tap));}
complete=complete&&covered;if(covered){vec2 weights=mix(vec2(1)-fraction,fraction,vec2(x,y));
float weight=weights.x*weights.y;sum+=texelFetch(normalMap,at,0)*weight;total+=weight;}}
if(complete)return texture(normalMap,uv);if(total>0)return sum/total;
ivec2 point=geometryMode!=0?selectedPoint:clamp(ivec2(floor(uv*vec2(extent))),ivec2(0),extent-1);return texelFetch(normalMap,point,0);}
void main(){if(any(lessThan(sourceUV,vec2(0)))||any(greaterThan(sourceUV,vec2(1))))discard;
ivec2 extent=textureSize(sourceDepth,0);vec2 nativeUv=vec2(sourceUV.x,1-sourceUV.y);
ivec2 nativePoint=clamp(ivec2(floor(nativeUv*vec2(extent))),ivec2(0),extent-1);
ivec2 point=ivec2(nativePoint.x,extent.y-1-nativePoint.y);
vec4 color=geometryMode!=0?texelFetch(diffuseMap,point,0):texture(diffuseMap,sourceUV);if(color.a<minimum_alpha)discard;
float d=geometryMode!=0?texelFetch(sourceDepth,point,0).r:texture(sourceDepth,sourceUV).r;if(isnan(d)||isinf(d)||d<0||d>=maskThreshold)discard;
vec4 owner=geometryMode!=0?texelFetch(sourceGeometry,point,0):vec4(0);
if(owner.w!=0){if(any(isnan(owner))||any(isinf(owner))||owner.w!=1||owner.z<1||owner.z>16777216||owner.z!=floor(owner.z))discard;
vec2 delta=nativeUv*vec2(extent)-(vec2(nativePoint)+.5);d+=dot(owner.xy,delta);if(isnan(d)||isinf(d)||d<0||d>=1)discard;}
vec4 eye=inverse(sourceProjection)*vec4(sourceUV*2-1,d,1);if(eye.w<=0)discard;eye/=eye.w;
vec4 clip=mainProjection*mainView*inverse(sourceView)*eye;if(clip.w<=0||clip.z<0||clip.z>clip.w)discard;
gl_FragDepth=clip.z/clip.w;vec4 packedNormal=sourceNormal(sourceUV,owner,point);
frag_data[0]=vec4(color.rgb,0);frag_data[1]=texture(specularMap,sourceUV);
float flag=texelFetch(normalMap,point,0).w;bool pbr=abs(flag-GBUFFER_FLAG_HAS_PBR)<.1;
// A fullbright-only source legitimately leaves the whole normal plane clear.
// Its zero encoding lies outside the spherical decoder's domain; preserve it
// explicitly instead of depending on NaN conversion into the UNORM target.
float outputFlag=pbr?flag:GBUFFER_FLAG_HAS_ATMOS;
if(all(equal(packedNormal,vec4(0))))frag_data[2]=vec4(0,0,0,outputFlag);
else{vec3 n=normalize(mat3(mainView*inverse(sourceView))*decodeNormal(packedNormal).xyz);
frag_data[2]=encodeNormal(n,packedNormal.z,outputFlag);}
frag_data[3]=pbr?texture(emissiveMap,sourceUV):vec4(0);}
)");
        stock.outputLocation(program,0,"frag_data"); stock.link(program,"independent GL geometric depth continuation and same-triangle normal support");
    }
    void draw(const ImpostorBillboardDraw& input,const base::GlTargets& atlas,const ImpostorDepthCamera& source) {
        auto& api=stock.api; api.glUseProgram(program); stock.program=program;
        for(const auto& entry:std::array<std::pair<const char*,const Matrix*>,4>{{{"sourceProjection",&source.projection},{"sourceView",&source.view},
            {"mainProjection",&input.depthCamera.projection},{"mainView",&input.depthCamera.view}}})
            stock.matrix(api.glGetUniformLocation(program,entry.first),1,GL_TRUE,entry.second->data());
        stock.f("minimum_alpha",input.state.minimumAlpha); stock.f("maskThreshold",impostorMaskWindowZ);
        api.glUniform1i(api.glGetUniformLocation(program,"geometryMode"),geometry?1:0);
        const std::array<const char*,6> names{{"diffuseMap","specularMap","normalMap","sourceDepth","sourceGeometry","emissiveMap"}};
        for(unsigned plane=0;plane<6;++plane) {
            api.glActiveTexture(GL_TEXTURE0+plane);
            glBindTexture(GL_TEXTURE_2D,plane==5?atlas.colors[3]:(plane==4?geometry:(plane==3?atlas.depth:atlas.colors[plane])));
            if(plane<4||geometry||plane==5) {
                const auto filter=plane==0||plane==3||plane==4?GL_NEAREST:GL_LINEAR;
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,filter); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,filter);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_MIRRORED_REPEAT); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_MIRRORED_REPEAT);
            }
            api.glUniform1i(api.glGetUniformLocation(program,names[plane]),static_cast<GLint>(plane));
        }
        glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_TRUE); glDisable(GL_BLEND); glDisable(GL_CULL_FACE);
        GLuint buffer=0; api.glGenBuffers(1,&buffer); api.glBindVertexArray(stock.vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer);
        api.glBufferData(GL_ARRAY_BUFFER,sizeof(input.vertices),input.vertices.data(),GL_STATIC_DRAW);
        const auto location=stock.attribute(program,"texcoord0"); require(location>=0,"independent geometric depth consumes original source ray UVs");
        stock.enable(location); stock.pointer(location,2,GL_FLOAT,GL_FALSE,sizeof(ImpostorBillboardVertex),reinterpret_cast<const void*>(offsetof(ImpostorBillboardVertex,uv)));
        glDrawArrays(GL_TRIANGLES,0,6); stock.disable(location); api.glDeleteBuffers(1,&buffer);
    }
    ~DepthReference() { stock.api.glUseProgram(0); stock.api.glDeleteProgram(program); }
};
static Observation observe(ID3D12Device* device,ID3D12CommandQueue* queue,const NativeImpostorAtlasImage& image)
{
    check(image.valid()&&image.preservesPbrMaterials()&&image.materialPlaneCount()==4&&image.color(3)&&image.depth()&&image.geometry(),"published typed cache owns four material planes, D24 and separate triangle provenance");CloudCommandContext commands;check(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"independent all-plane cache readback begins");std::array<CloudReadback,4> colors;CloudReadback geometry;base::Depth24Readback depth;
    for(unsigned at=0;at<4;++at){auto* value=image.color(at);base::transition(commands.list(),value,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);check(SUCCEEDED(colors[at].create(device,value,side,side))&&SUCCEEDED(colors[at].record(commands.list(),value)),"all four original native cache material planes are observed");base::transition(commands.list(),value,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);}
    base::transition(commands.list(),image.depth(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);depth.record(device,commands.list(),image.depth());base::transition(commands.list(),image.depth(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    base::transition(commands.list(),image.geometry(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);check(SUCCEEDED(geometry.create(device,image.geometry(),side,side))&&SUCCEEDED(geometry.record(commands.list(),image.geometry())),"independent original geometry readback");base::transition(commands.list(),image.geometry(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);check(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"all cache readbacks retire after authoritative producer fence");Observation out;out.image.depth=depth.read();for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){const auto at=y*side+x;for(unsigned plane=0;plane<4;++plane)check(SUCCEEDED(colors[plane].copyRgbaPixel(x,y,out.image.planes[plane][at])),"original cache material pixel");check(SUCCEEDED(geometry.copyRgbaPixel(x,y,out.geometry[at])),"original cache metadata pixel");}return out;
}
struct PlanarReference
{
    base::Oracle& stock;std::array<GLuint,3> programs{};
    explicit PlanarReference(base::Oracle& owner):stock(owner){for(unsigned control=0;control<3;++control){auto fragment=alpha_ssr_test::sourceFile("class1/deferred/impostorF.glsl");
        if(control){const std::string wanted=control==1?"frag_data[2].w = material_flag;":"frag_data[3] = texture(emissiveMap, vary_texcoord0.xy);";const auto at=fragment.find(wanted);check(at!=std::string::npos,"negative transport control mutates only its explicit tag or emission assignment");fragment.replace(at,wanted.size(),control==1?"frag_data[2].w = GBUFFER_FLAG_HAS_ATMOS;":"frag_data[3] = vec4(0);");}
        const auto prefix=stock.prefixSimple()+"#define FIREDODO_IMPOSTOR_PBR 1\n";auto& program=programs[control];program=stock.api.glCreateProgram();stock.attach(program,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/deferred/impostorV.glsl"));stock.attach(program,GL_FRAGMENT_SHADER,prefix+fragment);stock.outputLocation(program,0,"frag_data");stock.link(program,"actual opt-in stock impostor terminal or explicit loss control");}}
    void draw(const ImpostorBillboardDraw& input,const base::GlTargets& atlas,unsigned control=0,bool enabled=true){auto& api=stock.api;stock.program=programs[control];api.glUseProgram(stock.program);auto clip=input.modelViewProjection;for(unsigned c=0;c<4;++c)clip[8+c]=2*input.modelViewProjection[8+c]-input.modelViewProjection[12+c];stock.matrix(api.glGetUniformLocation(stock.program,"modelview_projection_matrix"),1,GL_TRUE,clip.data());stock.matrix(api.glGetUniformLocation(stock.program,"texture_matrix0"),1,GL_TRUE,input.textureMatrix.data());stock.f("minimum_alpha",input.state.minimumAlpha);stock.f("impostor_pbr_materials",enabled?1.f:0.f);
        const std::array<const char*,4> names{{"diffuseMap","specularMap","normalMap","emissiveMap"}};for(unsigned plane=0;plane<4;++plane){api.glActiveTexture(GL_TEXTURE0+plane);glBindTexture(GL_TEXTURE_2D,atlas.colors[plane]);const auto filter=plane==0?GL_NEAREST:GL_LINEAR;glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,filter);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,filter);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_MIRRORED_REPEAT);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_MIRRORED_REPEAT);api.glUniform1i(api.glGetUniformLocation(stock.program,names[plane]),static_cast<GLint>(plane));}
        glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);glDepthMask(GL_TRUE);glDisable(GL_CULL_FACE);glDisable(GL_BLEND);stock.vertices(input.vertices,true);}
    ~PlanarReference(){stock.api.glUseProgram(0);for(auto program:programs)stock.api.glDeleteProgram(program);}
};
static unsigned changed(const Image& a,const Image& b){return bind::different(a,b);}
static void compare(const Image& actual,const Image& reference,bool atlas,const char* label,bool mixed)
{
    unsigned covered=0,pbr=0,legacy=0,emission=0;
    for(unsigned at=0;at<side*side;++at){const auto a=actual.depth[at],b=reference.depth[at];const float bound=atlas?2.f/16777215.f:.00002f;check(std::isfinite(a)&&std::isfinite(b)&&a>=0&&a<=1&&b>=0&&b<=1&&std::fabs(a-b)<bound,"all original source D24/terminal D32 pixels retain their original depth bound");check((a<1)==(b<1),"every original coverage bit agrees");covered+=b<1;
        for(unsigned plane=0;plane<4;++plane)for(unsigned channel=0;channel<4;++channel){const float tolerance=plane<2?.0041f:(plane==2?.00006f:.002f);const auto av=actual.planes[plane][at][channel],bv=reference.planes[plane][at][channel];if(!std::isfinite(av)||!std::isfinite(bv)||std::fabs(av-bv)>=tolerance)std::cerr<<label<<" pixel="<<at<<" plane="<<plane<<" channel="<<channel<<" actual="<<av<<" GL="<<bv<<" bound="<<tolerance<<std::endl;check(std::isfinite(av)&&std::isfinite(bv)&&std::fabs(av-bv)<tolerance,"all original material samples retain unchanged HDR/spec8/normal16/emissive bounds");}
        if(b<1){const bool typed=std::fabs(reference.planes[2][at][3]-.67f)<.00006f;pbr+=typed;legacy+=!typed;if(typed){check(std::fabs(actual.planes[2][at][3]-.67f)<.00006f,"actual material flag survives native cache and terminal");for(unsigned channel=0;channel<3;++channel)emission+=reference.planes[3][at][channel]>.01f;}else if(!atlas)check(std::fabs(actual.planes[2][at][3]-.34f)<.00006f&&actual.planes[3][at]==Pixel{},"mixed legacy terminal preserves atmosphere and zero-emission contract");}
    }
    if(!(covered>0&&covered<side*side&&pbr>0&&emission>0&&(!mixed||legacy>0)))std::cerr<<"Coverage diagnostic "<<label<<" covered="<<covered<<" pbr="<<pbr<<" legacy="<<legacy<<" emissiveChannels="<<emission<<" requireLegacy="<<mixed<<std::endl;
    check(covered>0&&covered<side*side&&pbr>0&&emission>0&&(!mixed||legacy>0),"full-pixel comparison exercises visible PBR emission and optional legacy pixels");std::cout<<"[PASS] "<<label<<" pixels=256 covered="<<covered<<" PBR="<<pbr<<" legacy="<<legacy<<std::endl;
}
static void compareGeometry(const std::array<Pixel,side*side>& actual,const std::array<Pixel,side*side>& reference)
{
    unsigned owned=0,slanted=0;for(unsigned at=0;at<side*side;++at){for(unsigned channel=0;channel<4;++channel){const auto a=actual[at][channel],b=reference[at][channel];if(channel<2)check(std::isfinite(a)&&std::isfinite(b)&&std::fabs(a-b)<2.f/16777215.f,"original GL triangle gradients match source raster within two D24 quanta");else check(a==b,"every original private triangle owner and validity bit matches independent GL geometry");}owned+=reference[at][3]==1;slanted+=reference[at][3]==1&&(std::fabs(reference[at][0])>1.e-6f||std::fabs(reference[at][1])>1.e-6f);}check(owned>0&&slanted>0,"separate geometry map contains genuine slanted PBR triangles and nonzero depth derivatives");
}
struct Artifacts
{
    std::filesystem::path folder;unsigned sourcePairs=0,terminalPairs=0,geometryPairs=0;std::array<unsigned,2> lossChanged{};unsigned poseChanged=0;
    explicit Artifacts(const std::filesystem::path& value):folder(value){check(!value.empty()&&!std::filesystem::exists(value)&&std::filesystem::create_directories(value),"transport GPU artifact directory is create-only");}
    void image(const std::string& name,const Image& value){std::ofstream file(folder/(name+".f32"),std::ios::binary);for(const auto& plane:value.planes)file.write(reinterpret_cast<const char*>(plane.data()),sizeof(plane));file.write(reinterpret_cast<const char*>(value.depth.data()),sizeof(value.depth));check(file.good(),"all original four-plane and depth pixels are saved before comparison");}
    void geometry(const std::string& name,const std::array<Pixel,side*side>& value){std::ofstream file(folder/(name+".f32"),std::ios::binary);file.write(reinterpret_cast<const char*>(value.data()),sizeof(value));check(file.good(),"all original separate geometry pixels are saved");}
    void pair(const std::string& name,const Image& actual,const Image& reference,bool atlas,bool mixed){image(name+"-native",actual);image(name+"-gl",reference);compare(actual,reference,atlas,name.c_str(),mixed);if(atlas)++sourcePairs;else ++terminalPairs;}
    void states(unsigned index,const std::array<bind::Captured,4>& actual,const bind::Oracle& oracle,const Authored& input){std::ofstream file(folder/("case"+std::to_string(index)+"-state.json"));file<<std::setprecision(std::numeric_limits<float>::max_digits10)<<"{\"draws\":[";for(unsigned at=0;at<4;++at){if(at)file<<',';file<<"{\"observed\":";bind::state(file,actual[at]);file<<",\"authoredExpected\":";bind::state(file,oracle.expected(input.pbr[at]));file<<'}';}file<<"]}\n";check(file.good(),"complete actual material observations and independent authored expectations saved");}
    void report(const char* renderer){check(sourcePairs==3&&terminalPairs==6&&geometryPairs==3&&lossChanged[0]&&lossChanged[1]&&poseChanged,"all material source/cache/terminal cases and visible controls completed");std::ofstream file(folder/"report.json");file<<"{\"schema\":\"firedodo-native-impostor-pbr-transport-v1\",\"status\":\"pass\",\"hardwareGPUExecuted\":true,\"actualProductionBindBody\":true,\"actualNativeCache\":true,\"GLRenderer\":"<<std::quoted(renderer)<<",\"width\":16,\"height\":16,\"cases\":3,\"caseOrder\":[\"pure-pbr-pose0\",\"pure-pbr-pose1\",\"mixed-simple-pbr-mask-classic\"],\"sourcePairs\":3,\"terminalPairs\":6,\"geometryPairs\":3,\"materialPlanes\":4,\"nativeSourceRTs\":5,\"sourceDepth\":\"common-D24\",\"terminalDepth\":\"D32\",\"geometrySeparate\":true,\"sourceVariant\":\"Material\",\"actualStockOptInTerminal\":true,\"terminalPbrUniform\":1,\"independentDepthReference\":true,\"independentOriginalTriangleReference\":true,\"actualLinkedRiggedJoints\":110,\"joint1DiffersFrom109\":true,\"optionalClassicBody\":[false,false,true],\"heldProducerFence\":true,\"heldConsumerFence\":true,\"staleGenerationDiscarded\":true,\"missingGenerationRefused\":true,\"consumerLeaseOutlivesCache\":true,\"emissiveOffRefused\":true,\"uniformZeroLegacyUnchanged\":true,\"lossControlChangedPixels\":";bind::array(file,lossChanged);file<<",\"poseChangedPixels\":"<<poseChanged<<",\"allOriginalPixelsCompared\":true,\"boundsChanged\":false,\"croppedPixels\":0,\"excludedPixels\":0,\"GLAtlasUploadsToNative\":0,\"liveViewerExecuted\":false,\"liveAdmissionMeasured\":false,\"productionPerformanceMeasured\":false}\n";check(file.good(),"complete transport report is written only after graphics diagnostics validation");}
};
static void lifecycle(ID3D12Device* device,ID3D12CommandQueue* queue,const Authored& authoredSource)
{
    NativeImpostorCache cache;const ImpostorCacheStamp initial{1,1,1},changedStamp{2,1,1};check(cache.create(device,queue,1703)==S_OK&&cache.invalidate(92001,92002,initial)==S_OK,"separate typed cache lineage");NativeImpostorAtlasImage absent;check(cache.acquire(92001,92002,initial,absent)==S_FALSE&&!absent.valid(),"missing generation cannot supply a material lease");
    {prior::Gate held(device,queue);const auto start=accepted::info->GetNumStoredMessages();check(cache.request(packet(authoredSource),initial)==S_OK&&cache.invalidate(92001,92002,changedStamp)==S_OK,"held producer generation revoked before retirement");base::samplerSpans.emplace_back(start,accepted::info->GetNumStoredMessages());base::clearSpans.emplace_back(start,accepted::info->GetNumStoredMessages());held.release();prior::drain(device,queue);}
    std::size_t published=0,discarded=0;check(cache.poll(&published,&discarded)==S_OK&&!published&&discarded==1&&cache.acquire(92001,92002,changedStamp,absent)==S_FALSE&&!absent.valid(),"stale typed generation retires by discard and cannot publish a partial material atlas");check(cache.close()==S_OK,"stale cache closes after authoritative retirement");
}
static void run(Artifacts& output,base::Oracle& stock,bind::Oracle& material,prior::MeshOracle& simple,ID3D12Device* device,ID3D12CommandQueue* queue)
{
    PlanarReference planarOracle(stock);std::array<Image,2> poses;Authored first;
    for(unsigned at=0;at<3;++at){const bool mixed=at==2;auto input=authored(at==1?1:0,mixed);if(!at)first=input;base::GlTargets atlas(stock,false,GL_RGBA8);canonicalSource(atlas);GeometryOracle geometry(stock,atlas.depth);const auto reference=renderSource(stock,material,simple,atlas,geometry,input);output.states(at,reference.captures,material,input);auto sourcePacket=packet(input,&reference.captures);check(sourcePacket.valid(),"actual complete linked source is valid before native allocation");const auto camera=sourcePacket.materialSource.depthCamera;input={};auto image=cached(device,queue,std::move(sourcePacket));const auto actual=observe(device,queue,image);const auto name="case"+std::to_string(at);output.pair(name+"-source",actual.image,reference.image,true,mixed);output.geometry(name+"-geometry-native",actual.geometry);output.geometry(name+"-geometry-gl",reference.geometry);compareGeometry(actual.geometry,reference.geometry);++output.geometryPairs;if(at<2)poses[at]=actual.image;
        auto planar=base::billboard(image);planar.state.cullEnabled=false;base::GlTargets target(stock,false);target.bind();planarOracle.draw(planar,atlas);const auto planarReference=target.read();output.pair(name+"-planar",base::consume(device,queue,base::frame({planar}),true),planarReference,false,mixed);
        if(!at){for(unsigned loss=0;loss<2;++loss){target.bind();planarOracle.draw(planar,atlas,loss+1);const auto altered=target.read();output.image("control-"+std::string(loss?"emissive-loss":"tag-loss")+"-gl",altered);output.lossChanged[loss]=changed(altered,planarReference);check(output.lossChanged[loss]>0,"omitted tag and omitted emissive each change actual GPU terminal samples");}target.bind();planarOracle.draw(planar,atlas,0,false);const auto uniformZero=target.read();target.bind();stock.terminalDraw(planar,atlas);const auto legacy=target.read();check(uniformZero.planes==legacy.planes&&uniformZero.depth==legacy.depth,"zero per-draw PBR uniform executes unchanged stock legacy behavior exactly");output.image("control-uniform-zero-gl",uniformZero);output.image("control-legacy-gl",legacy);
            NativeImpostorBillboardFrame rejected;auto config=base::terminalConfig();config.emissive=false;check(rejected.create(device,queue,config,base::frame({planar}))==E_INVALIDARG,"incomplete three-plane consumer refuses a typed material lease atomically");auto mismatched=planar;++mismatched.identity.generation;check(!base::frame({mismatched}).valid(),"consumer refuses generation identity different from its retained material lease");}
        auto depth=planar;depth.depthCamera=source::camera(901);depth.modelViewProjection=source::multiply(depth.depthCamera.projection,depth.depthCamera.view);DepthReference depthOracle(stock,geometry.texture);target.bind();depthOracle.draw(depth,atlas,camera);output.pair(name+"-depth",base::consume(device,queue,base::frame({depth}),true),target.read(),false,mixed);
    }
    output.poseChanged=changed(poses[0],poses[1]);check(output.poseChanged>0,"actual material cache responds to current UV animation and full110 palette");lifecycle(device,queue,first);
}
}
int main(int argc,char** argv)
{
    namespace test=impostor_pbr_transport_test;test::cpu();if(argc==2&&!std::strcmp(argv[1],"--cpu-only"))return 0;require(argc==3&&!std::strcmp(argv[1],"--output"),"usage: --cpu-only | --output <new-directory>");
    Microsoft::WRL::ComPtr<ID3D12Debug> debug;require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"PBR transport requires native debug layer");debug->EnableDebugLayer();Microsoft::WRL::ComPtr<IDXGIFactory6> factory;Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;Microsoft::WRL::ComPtr<ID3D12Device> device;require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"PBR transport hardware factory");for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at){DXGI_ADAPTER_DESC1 description{};require(SUCCEEDED(adapter->GetDesc1(&description)),"hardware adapter description");if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))){std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl;break;}adapter.Reset();}require(device!=nullptr,"PBR transport refuses software D3D12");Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"complete transport native diagnostic queue");legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();D3D12_COMMAND_QUEUE_DESC description{};Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"material transport native queue");mesh_spatial_test::diagnosticDevice=device.Get();mesh_spatial_test::diagnosticQueue=queue.Get();spatial_alpha_test::gl_oracle::Context context;glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);impostor_test::Oracle stock;test::bind::Oracle material(stock);test::prior::MeshOracle simple(stock);const auto* renderer=reinterpret_cast<const char*>(glGetString(GL_RENDERER));require(renderer!=nullptr,"independent stock GL renderer");test::Artifacts output(std::filesystem::absolute(std::filesystem::u8path(argv[2])));test::run(output,stock,material,simple,device.Get(),queue.Get());impostor_test::validateDebug();output.report(renderer);std::cout<<"PASS native PBR transport GPU sourcePairs=3 terminalPairs=6 fourMaterialPlanes=1 commonD24=1 allOriginalPixels=1 GLAtlasUploadsToNative=0"<<std::endl;return 0;
}
