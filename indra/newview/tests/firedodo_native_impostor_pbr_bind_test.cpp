// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Binder foundation only: the actual production method drives real stock GL
// and captured native PBR geometry. No new impostor source/cache admission.
#pragma push_macro("main")
#undef main
#define main pbrBindUnusedImpostorMain
#include "firedodo_native_impostor_mesh_source_test.cpp"
#undef main
#pragma pop_macro("main")
#include "firedodo_gltf_material_bind_fixture.h"
#include "../firedodo_gl_pbr_mesh_capture.h"
#include "../firedodo_gl_directional_shadow_capture.h"
#include <map>

namespace impostor_pbr_bind_test
{
namespace base=impostor_test;namespace gl=base::gl;namespace frozen=firedodo_native_test;
namespace facade=firedodo_gltf_bind_test;namespace accepted=legacy_ssr_test;
using namespace firedodo_native;
using Image=base::Image;using Pixel=base::Pixel;
constexpr unsigned side=base::side;static unsigned checks=0;
static void check(bool value,const char* label){++checks;require(value,label);}
struct Input
{
    frozen::PbrMeshFixture geometry=frozen::meshFixture();
    GrassDrawMatrices pose=frozen::meshMatrices();
    std::array<SkyTextureSnapshot,7> images;
    std::array<LLViewerFetchedTexture,7> textures;
    LLFetchedGLTFMaterial material;
    LLViewerTexture* media=nullptr;
    bool weighted=false,masked=false,emissive=true;
    unsigned feature=0;
    void configure() {
        material.mBaseColorTexture=&textures[0];material.mNormalTexture=&textures[1];
        material.mMetallicRoughnessTexture=&textures[2];material.mEmissiveTexture=&textures[3];
        if(feature==1)textures[1].discard=5;
        if(feature==2){material.mBaseColorTexture=nullptr;material.mNormalTexture=nullptr;material.mMetallicRoughnessTexture=nullptr;material.mEmissiveTexture=nullptr;}
        media=feature==3?&textures[6]:nullptr;
        material.mAlphaMode=masked?LLGLTFMaterial::ALPHA_MODE_MASK:LLGLTFMaterial::ALPHA_MODE_OPAQUE;
        material.mAlphaCutoff=geometry.material.minimumAlpha;
        material.mMetallicFactor=geometry.material.metallicFactor;material.mRoughnessFactor=geometry.material.roughnessFactor;
        std::copy(geometry.material.emissiveColor.begin(),geometry.material.emissiveColor.end(),material.mEmissiveColor.mV);
        for(unsigned role=0;role<4;++role)material.mTextureTransform[role].packed=geometry.material.textureTransforms[role];
    }
    std::array<unsigned,4> selected() const {
        if(feature==2)return {{4,5,4,4}};
        return {{feature==3?6u:0u,feature==1?5u:1u,2,feature==3?6u:3u}};
    }
};
static Input authored(unsigned index,unsigned poison=0)
{
    Input out;out.weighted=(index%4)>=2;out.masked=(index%2)!=0;out.emissive=index<4;out.feature=poison?0u:index%4;
    for(auto& vertex:out.geometry.vertices){vertex.position[0]*=.85f;vertex.position[1]*=.87f;vertex.weights={{.25f,109.75f,0,0}};}
    out.geometry.animation={{.91f,.07f,0,.037f,-.05f,1.03f,0,.079f,0,0,1,0,0,0,0,1}};
    out.geometry.material.minimumAlpha=out.masked?.43f:-1.f;
    out.geometry.material.metallicFactor=poison?(poison==1?.91f:.07f):.37f;
    out.geometry.material.roughnessFactor=poison?(poison==1?.13f:.93f):.63f;
    out.geometry.material.emissiveColor=poison?std::array<float,3>{{.21f*poison,2.7f,.13f}}:std::array<float,3>{{2.3f,.71f,1.17f}};
    for(unsigned role=0;role<4;++role)out.geometry.material.textureTransforms[role]={{
        role==1?-.83f:1.07f+.07f*role,.91f-.03f*role,.13f+.09f*role+(poison?.17f*poison:0.f),0,
        .071f+.043f*role+(poison?.113f*poison:0.f),-.053f+.037f*role,0,0}};
    if(poison){out.masked=true;out.geometry.material.minimumAlpha=.95f;}
    for(unsigned role=0;role<7;++role) {
        auto& image=out.images[role];image.resource=384000+index*100+poison*10000+role;image.revision=1;
        image.role=SkyTextureRole::Environment;image.filter=SkyTextureFilter::Point;image.u=image.v=SkyTextureWrap::Repeat;
        SkyTextureMip mip;mip.width=mip.height=4;mip.bytes.resize(64);
        for(unsigned texel=0;texel<16;++texel) {
            const unsigned x=texel%4,y=texel/4;
            std::array<std::uint8_t,4> value{{static_cast<std::uint8_t>(47+27*x+3*role),static_cast<std::uint8_t>(39+31*y+5*role),static_cast<std::uint8_t>(71+9*x+13*y+3*role),static_cast<std::uint8_t>((x+y)%2?225:93)}};
            if(role==1)value={{static_cast<std::uint8_t>(poison?80+20*x:147+9*x),static_cast<std::uint8_t>(poison?181-13*y:97+8*y),232,255}};
            if(role==2)value={{static_cast<std::uint8_t>(poison?71:213),static_cast<std::uint8_t>(poison?227-7*x:71+13*x),static_cast<std::uint8_t>(poison?39+9*y:191-11*y),255}};
            if(role==4)value={{255,255,255,255}};
            if(role==5)value={{128,128,255,255}};
            if(poison&&role!=4&&role!=5){value[0]=static_cast<std::uint8_t>(value[0]/2+37*poison);value[2]=static_cast<std::uint8_t>(221-19*poison-3*y);}
            std::copy(value.begin(),value.end(),mip.bytes.begin()+texel*4);
        }
        image.mips.push_back(std::move(mip));image.revision=skyTextureContentRevision(image);out.textures[role].name=100+index*100+poison*10000+role;
    }
    if(out.weighted) {
        const std::array<float,12> identity{{1,0,0,0,0,1,0,0,0,0,1,0}};out.pose.skin.joints.resize(110,identity);
        out.pose.skin.joints[0]={{.91f,.03f,0,.027f,-.02f,.95f,0,-.021f,0,0,1,.013f}};
        out.pose.skin.joints[1]={{1,0,0,.67f,0,1,0,-.41f,0,0,1,.19f}};
        out.pose.skin.joints[109]={{1.03f,-.02f,0,-.031f,.01f,.93f,0,.037f,0,0,1,-.017f}};
    }
    return out;
}
static void cpu()
{
    for(unsigned index=0;index<8;++index){auto input=authored(index);input.configure();LLViewerFetchedTexture::sWhiteImagep=&input.textures[4];LLViewerFetchedTexture::sFlatNormalImagep=&input.textures[5];
        LLGLSLShader shader;LLGLSLShader::sCurBoundShaderPtr=&shader;
        LLPipeline::sShadowRender=false;LLPipeline::sImpostorRender=false;input.material.bind(input.media);const auto main=shader.state;
        shader={};LLPipeline::sShadowRender=true;LLPipeline::sImpostorRender=true;input.material.bind(input.media);
        check(shader.calls.size()==12&&facade::sameState(main,shader.state),"actual production bind method has identical complete main/impostor material effects");
        check(shader.state.values[LLShaderMgr::MINIMUM_ALPHA][0]==(input.masked?.43f:-1.f),"actual opaque cutoff stays signed and MASK cutoff authored");
        const auto selected=input.selected();for(unsigned role=0;role<4;++role){const auto uniform=std::array<int,4>{{LLShaderMgr::DIFFUSE_MAP,LLShaderMgr::BUMP_MAP,LLShaderMgr::SPECULAR_MAP,LLShaderMgr::EMISSIVE_MAP}}[role];check(shader.state.textures[uniform]==&input.textures[selected[role]],"actual source binding observes fallback, discard and media policy");}
        if(input.weighted)check(input.pose.skin.joints.size()==110&&input.pose.skin.joints[1]!=input.pose.skin.joints[109],"authored upper joint cannot accidentally pass a two-joint shader");
    }
    LLGLSLShader::sCurBoundShaderPtr=nullptr;LLViewerFetchedTexture::sWhiteImagep=nullptr;LLViewerFetchedTexture::sFlatNormalImagep=nullptr;LLPipeline::sShadowRender=LLPipeline::sImpostorRender=false;
    std::cout<<"PASS actual PBR bind GPU-fixture CPU "<<checks<<" checks devices=0 GLContexts=0"<<std::endl;
}
struct Targets
{
    base::Oracle& stock;GLuint fbo=0,depth=0;std::array<GLuint,4> colors{};unsigned planes=4;
    Targets(base::Oracle& owner,bool emissive):stock(owner),planes(emissive?4u:3u) {
        auto& api=stock.api;api.glGenFramebuffers(1,&fbo);api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);glGenTextures(static_cast<GLsizei>(planes),colors.data());
        api.glActiveTexture(GL_TEXTURE0+15);
        for(unsigned plane=0;plane<planes;++plane){glBindTexture(GL_TEXTURE_2D,colors[plane]);glTexImage2D(GL_TEXTURE_2D,0,plane<2?GL_RGBA8:(plane==2?GL_RGBA16:GL_RGBA16F),side,side,0,GL_RGBA,GL_FLOAT,nullptr);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0+plane,GL_TEXTURE_2D,colors[plane],0);}
        glGenTextures(1,&depth);glBindTexture(GL_TEXTURE_2D,depth);glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT32F,side,side,0,GL_DEPTH_COMPONENT,GL_FLOAT,nullptr);api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,depth,0);
        check(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"binder diagnostic has actual three/four material MRTs and shared D32 formats");
    }
    void bind(){stock.api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);const GLenum buffers[]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1,GL_COLOR_ATTACHMENT2,GL_COLOR_ATTACHMENT3};gl::entry<PFNGLDRAWBUFFERSPROC>("glDrawBuffers")(static_cast<GLsizei>(planes),buffers);
        glViewport(0,0,side,side);glDisable(GL_SCISSOR_TEST);glDisable(GL_BLEND);glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);glDepthMask(GL_TRUE);glEnable(GL_CULL_FACE);glCullFace(GL_BACK);glFrontFace(GL_CCW);glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);glClearColor(0,0,0,0);glClearDepth(1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);}
    Image read(){Image result;std::array<Pixel,side*side> bottom{};for(unsigned plane=0;plane<planes;++plane){glReadBuffer(GL_COLOR_ATTACHMENT0+plane);glReadPixels(0,0,side,side,GL_RGBA,GL_FLOAT,bottom.data());for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x)result.planes[plane][y*side+x]=bottom[(side-1-y)*side+x];}
        std::array<float,side*side> z{};glReadPixels(0,0,side,side,GL_DEPTH_COMPONENT,GL_FLOAT,z.data());for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x)result.depth[y*side+x]=z[(side-1-y)*side+x];check(glGetError()==GL_NO_ERROR&&gl::errors==0,"all original actual stock PBR pixels read without GL diagnostics");return result;}
    ~Targets(){stock.api.glBindFramebuffer(GL_FRAMEBUFFER,stock.fbo);stock.api.glDeleteFramebuffers(1,&fbo);glDeleteTextures(static_cast<GLsizei>(planes),colors.data());glDeleteTextures(1,&depth);}
};
struct Captured
{
    PbrMeshMaterial material;GrassDrawMatrices pose;std::array<float,16> animation{};std::array<GLuint,4> textures{},samplers{};unsigned linkedJoints=0;
};
struct RealSink:facade::Sink
{
    base::Oracle& stock;GLuint program=0;
    PFNGLUNIFORM3FVPROC uniform3=gl::entry<PFNGLUNIFORM3FVPROC>("glUniform3fv");
    PFNGLUNIFORM4FVPROC uniform4=gl::entry<PFNGLUNIFORM4FVPROC>("glUniform4fv");
    explicit RealSink(base::Oracle& owner):stock(owner){}
    void apply(const facade::Call& call) override {
        const auto* name=facade::uniformName(call.uniform);check(name!=nullptr&&program,"actual production body call has a real linked stock destination");const auto location=stock.api.glGetUniformLocation(program,name);
        if(call.kind==facade::CallKind::BindTexture){const auto role=facade::textureRole(call.uniform);check(role>=0&&call.texture&&call.texture->name,"actual texture effect owns a real source GL object");const unsigned unit=std::array<unsigned,4>{{7,3,11,5}}[role];stock.api.glActiveTexture(GL_TEXTURE0+unit);glBindTexture(GL_TEXTURE_2D,call.texture->name);stock.api.glUniform1i(location,static_cast<GLint>(unit));}
        else if(call.kind==facade::CallKind::Uniform1f)stock.uniformFloat(location,call.values[0]);
        else if(call.kind==facade::CallKind::Uniform3fv)uniform3(location,call.count,call.values.data());
        else uniform4(location,call.count,call.values.data());
    }
};
struct Oracle
{
    base::Oracle& stock;RealSink sink;LLGLSLShader shader;std::array<GLuint,4> programs{};std::map<GLuint,const SkyTextureSnapshot*> images;
    PFNGLUNIFORMMATRIX3X4FVPROC palette=gl::entry<PFNGLUNIFORMMATRIX3X4FVPROC>("glUniformMatrix3x4fv");
    explicit Oracle(base::Oracle& owner):stock(owner),sink(owner) {
        shader.sink=&sink;for(unsigned unit:{7u,3u,11u,5u})gl::entry<PFNGLBINDSAMPLERPROC>("glBindSampler")(unit,0);
        for(unsigned at=0;at<4;++at){const bool skin=(at&1)!=0,emissive=(at&2)!=0;auto prefix=alpha_ssr_test::Stock::prefix();const std::string old="#define MAX_JOINTS_PER_MESH_OBJECT 2\n";const auto found=prefix.find(old);check(found!=std::string::npos,"stock fixture joint define is explicitly replaced, never accidentally inherited");prefix.replace(found,old.size(),"#define MAX_JOINTS_PER_MESH_OBJECT 110\n");if(skin)prefix+="#define HAS_SKIN 1\n";if(emissive)prefix+="#define HAS_EMISSIVE 1\n";
            const auto program=stock.api.glCreateProgram();programs[at]=program;stock.attach(program,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/deferred/textureUtilV.glsl"));if(skin)stock.attach(program,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/avatar/objectSkinV.glsl"));stock.attach(program,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/deferred/pbropaqueV.glsl"));
            for(const char* file:{"class1/deferred/globalF.glsl","class1/environment/srgbF.glsl","class1/deferred/deferredUtil.glsl"})stock.attach(program,GL_FRAGMENT_SHADER,prefix+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile(file));stock.attach(program,GL_FRAGMENT_SHADER,prefix+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile("class1/deferred/pbropaqueF.glsl"));stock.outputLocation(program,0,"frag_data");stock.link(program,"complete actual static/rigged and emissive on/off stock pbropaque program");}
    }
    void upload(Input& input){for(unsigned role=0;role<7;++role){GLuint texture=0;glGenTextures(1,&texture);stock.api.glActiveTexture(GL_TEXTURE0+15);glBindTexture(GL_TEXTURE_2D,texture);const auto& mip=input.images[role].mips[0];glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,mip.width,mip.height,0,GL_RGBA,GL_UNSIGNED_BYTE,mip.bytes.data());glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);input.textures[role].name=texture;images.emplace(texture,&input.images[role]);}input.configure();}
    void prepare(const Input& input){const auto program=programs[(input.weighted?1u:0u)+(input.emissive?2u:0u)];stock.api.glUseProgram(program);stock.program=program;sink.program=program;LLGLSLShader::sCurBoundShaderPtr=&shader;
        auto clip=input.pose.modelViewProjection;for(unsigned at=0;at<4;++at)clip[8+at]=2*input.pose.modelViewProjection[8+at]-input.pose.modelViewProjection[12+at];stock.matrix(stock.api.glGetUniformLocation(program,input.weighted?"projection_matrix":"modelview_projection_matrix"),1,GL_TRUE,clip.data());stock.matrix(stock.api.glGetUniformLocation(program,"modelview_matrix"),1,GL_TRUE,input.pose.modelView.data());stock.matrix(stock.api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,input.geometry.animation.data());
        if(!input.weighted){std::array<float,9> normal{};for(unsigned r=0;r<3;++r)for(unsigned c=0;c<3;++c)normal[r*3+c]=input.pose.normalTransform[r*4+c];stock.api.glUniformMatrix3fv(stock.api.glGetUniformLocation(program,"normal_matrix"),1,GL_TRUE,normal.data());}
        else {std::vector<std::array<float,12>> rows;for(const auto& joint:input.pose.skin.joints)rows.push_back(skinJointFromOpenGL(joint));palette(stock.api.glGetUniformLocation(program,"matrixPalette"),static_cast<GLsizei>(rows.size()),GL_FALSE,rows[0].data());}
    }
    Captured capture(const Input& input){Captured result;std::string diagnostic;check(capturePbrMeshDrawState(stock.observation,sink.program,false,input.emissive,result.material,result.pose,result.animation,result.textures,result.samplers,diagnostic,input.weighted),diagnostic.empty()?"actual linked PBR material state captured":diagnostic.c_str());
        if(input.weighted){GLint count=0;stock.api.glGetProgramiv(sink.program,GL_ACTIVE_UNIFORMS,&count);for(GLint at=0;at<count;++at){std::array<char,256> name{};GLsizei length=0;GLint size=0;GLenum type=0;stock.observation.glGetActiveUniform(sink.program,static_cast<GLuint>(at),static_cast<GLsizei>(name.size()),&length,&size,&type,name.data());if(std::string(name.data())=="matrixPalette[0]"||std::string(name.data())=="matrixPalette"){check(type==GL_FLOAT_MAT3x4&&size==110,"real linked stock shader exposes all110 object joints");result.linkedJoints=static_cast<unsigned>(size);}}
            check(result.linkedJoints==110&&captureDirectionalShadowSkinPalette(stock.observation,sink.program,result.pose.skin,diagnostic),"actual linked110-bank supplies native skin state");}
        return result;
    }
    Captured expected(const Input& input) const {Captured result;result.material=input.geometry.material;result.material.doubleSided=false;result.material.emissiveEnabled=input.emissive;result.pose=input.pose;result.animation=input.geometry.animation;result.linkedJoints=input.weighted?110u:0u;const auto selected=input.selected();for(unsigned role=0;role<4;++role)result.textures[role]=input.textures[selected[role]].name;
        if(!input.emissive){result.material.emissiveColor={{0,0,0}};result.material.textureTransforms[3]={{1,1,0,0,0,0,0,0}};result.textures[3]=result.textures[0];}return result;}
    void verify(const Captured& actual,const Captured& wanted){check(samePbrMeshMaterial(actual.material,wanted.material)&&actual.animation==wanted.animation&&actual.textures==wanted.textures&&actual.samplers==wanted.samplers&&actual.linkedJoints==wanted.linkedJoints,"actual GL state equals independently authored subject material, not a second copy of stale captured state");check(actual.pose.modelViewProjection==wanted.pose.modelViewProjection&&actual.pose.modelView==wanted.pose.modelView&&actual.pose.skin.joints==wanted.pose.skin.joints,"actual linked model/projection and upper palette equal independent subject inputs");if(!wanted.linkedJoints)check(actual.pose.normalTransform==wanted.pose.normalTransform,"actual linked static normal transform equals independent subject");}
    void draw(const Input& input){auto& api=stock.api;GLuint buffer=0,elements=0;api.glGenBuffers(1,&buffer);api.glGenBuffers(1,&elements);api.glBindVertexArray(stock.vao);api.glBindBuffer(GL_ARRAY_BUFFER,buffer);api.glBufferData(GL_ARRAY_BUFFER,sizeof(input.geometry.vertices),input.geometry.vertices.data(),GL_STATIC_DRAW);api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,elements);api.glBufferData(GL_ELEMENT_ARRAY_BUFFER,sizeof(input.geometry.indices),input.geometry.indices.data(),GL_STATIC_DRAW);std::vector<GLuint> enabled;
        const auto field=[&](const char* name,unsigned count,GLenum type,bool normalized,std::size_t offset){const auto location=stock.attribute(sink.program,name);if(location<0)return;stock.enable(location);stock.pointer(location,count,type,normalized?GL_TRUE:GL_FALSE,sizeof(PbrMeshVertex),reinterpret_cast<const void*>(offset));enabled.push_back(location);};field("position",3,GL_FLOAT,false,offsetof(PbrMeshVertex,position));field("normal",3,GL_FLOAT,false,offsetof(PbrMeshVertex,normal));field("tangent",4,GL_FLOAT,false,offsetof(PbrMeshVertex,tangent));field("diffuse_color",4,GL_UNSIGNED_BYTE,true,offsetof(PbrMeshVertex,color));field("texcoord0",2,GL_FLOAT,false,offsetof(PbrMeshVertex,uv));field("weight4",4,GL_FLOAT,false,offsetof(PbrMeshVertex,weights));glDrawElements(GL_TRIANGLES,6,GL_UNSIGNED_INT,nullptr);for(auto at:enabled)stock.disable(at);api.glDeleteBuffers(1,&buffer);api.glDeleteBuffers(1,&elements);check(glGetError()==GL_NO_ERROR&&gl::errors==0,"actual stock pbropaque indexed draw is clean");}
    std::pair<Image,Captured> render(Input& input,Input& poison,unsigned mode,bool resetCutoff=false){Targets target(stock,input.emissive);target.bind();prepare(input);LLViewerFetchedTexture::sWhiteImagep=&input.textures[4];LLViewerFetchedTexture::sFlatNormalImagep=&input.textures[5];LLPipeline::sShadowRender=LLPipeline::sImpostorRender=false;poison.material.bind(poison.media);shader.clearCalls();LLPipeline::sShadowRender=mode!=0;LLPipeline::sImpostorRender=mode==1;input.material.bind(input.media);if(resetCutoff)shader.uniform1f(LLShaderMgr::MINIMUM_ALPHA,-1.f);const auto actual=capture(input);if(mode<2){check(shader.calls.size()==12,"both actual full-material paths execute complete production body");verify(actual,expected(input));}draw(input);return {target.read(),actual};}
    Image native(ID3D12Device* device,ID3D12CommandQueue* queue,const Input& input,const Captured& capture){auto source=input.geometry.source(391001);source.material=capture.material;source.textureMatrix=capture.animation;source.skinned=input.weighted;for(unsigned role=0;role<4;++role){const auto found=images.find(capture.textures[role]);check(found!=images.end(),"captured actual GL texture resolves to independently owned original material bytes");source.textures[role]=found->second;}
        PbrMeshSnapshot snapshot;check(snapshot.capture({801,1,391002,1},&source,1,nullptr,input.masked?PbrMeshMode::AlphaMask:PbrMeshMode::Opaque)==GrassCheck::Ready,"actual captured material reaches strict native PBR geometry packet");GrassFrameView view;view.width=view.height=side;view.matrices={capture.pose};TerrainPipelineConfig config;config.layout=CloudTargetLayout::ViewerHDR;config.emissive=true;config.colorFormat=DXGI_FORMAT_R8G8B8A8_UNORM;PbrMeshRenderer renderer;std::string diagnostic;const auto begin=accepted::info->GetNumStoredMessages();check(SUCCEEDED(renderer.create(device,queue,config,snapshot,&diagnostic)),diagnostic.empty()?"actual native four-target PBR producer":diagnostic.c_str());base::samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());const auto clear=accepted::info->GetNumStoredMessages();check(SUCCEEDED(renderer.record(snapshot,view)),"actual native PBR material replay records");base::clearSpans.emplace_back(clear,accepted::info->GetNumStoredMessages());frozen::MeshReads reads;reads.record(device,renderer);snapshot={};view={};check(SUCCEEDED(renderer.submit())&&SUCCEEDED(renderer.wait(30000)),"native PBR owns captured data through authoritative fence");Image out;for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){const auto at=y*side+x;for(unsigned plane=0;plane<4;++plane)check(SUCCEEDED(reads.planes[plane].copyRgbaPixel(x,y,out.planes[plane][at])),"all original native PBR pixels read");check(SUCCEEDED(reads.depth.copyR32fPixel(x,y,out.depth[at])),"all original native PBR depth pixels read");}return out;}
    ~Oracle(){LLGLSLShader::sCurBoundShaderPtr=nullptr;LLViewerFetchedTexture::sWhiteImagep=nullptr;LLViewerFetchedTexture::sFlatNormalImagep=nullptr;LLPipeline::sShadowRender=LLPipeline::sImpostorRender=false;stock.api.glUseProgram(0);for(auto program:programs)stock.api.glDeleteProgram(program);for(const auto& image:images){const auto name=image.first;glDeleteTextures(1,&name);}}
};
static unsigned different(const Image& a,const Image& b,bool depthOnly=false){unsigned count=0;for(unsigned at=0;at<side*side;++at){bool changed=std::fabs(a.depth[at]-b.depth[at])>=.00002f;if(!depthOnly)for(unsigned plane=0;plane<4;++plane)for(unsigned channel=0;channel<4;++channel)changed|=std::fabs(a.planes[plane][at][channel]-b.planes[plane][at][channel])>=(plane<2?.0041f:(plane==2?.00006f:.002f));count+=changed;}return count;}
static void comparePbr(const Image& actual,const Image& reference,bool emissive,bool allowEmpty,const char* label)
{
    unsigned covered=0;
    for(unsigned at=0;at<side*side;++at) {
        check(std::isfinite(actual.depth[at])&&std::isfinite(reference.depth[at])&&
            actual.depth[at]>=0&&actual.depth[at]<=1&&reference.depth[at]>=0&&reference.depth[at]<=1,
            "PBR comparison observes finite original D32 range");
        check(std::fabs(actual.depth[at]-reference.depth[at])<.00002f,
            "PBR comparison retains unchanged original D32 bound");
        const bool geometry=reference.depth[at]<1;
        check((actual.depth[at]<1)==geometry,"PBR comparison preserves every original coverage bit");covered+=geometry;
        for(unsigned plane=0;plane<4;++plane)for(unsigned channel=0;channel<4;++channel) {
            const float bound=plane<2?.0041f:(plane==2?.00006f:.002f);
            const auto a=actual.planes[plane][at][channel],b=reference.planes[plane][at][channel];
            if(std::fabs(a-b)>=bound)std::cerr<<label<<" pixel="<<at<<" plane="<<plane<<" channel="<<channel<<" native="<<a<<" GL="<<b<<" bound="<<bound<<std::endl;
            check(std::isfinite(a)&&std::isfinite(b)&&std::fabs(a-b)<bound,
                "PBR comparison retains unchanged original material-plane bounds");
            if(!geometry)check(a==0&&b==0,"uncovered original PBR pixels retain their actual zero clears");
            if(!emissive&&plane==3)check(a==0&&b==0,"absent GL emissive plane and actual native zero remain explicit");
        }
        if(geometry) {
            check(actual.planes[0][at][3]==0&&reference.planes[0][at][3]==0&&
                actual.planes[1][at][3]==0&&reference.planes[1][at][3]==0,
                "actual PBR diffuse and ORM alpha are zero while ORM RGB remains material data");
            check(std::fabs(actual.planes[2][at][3]-.67f)<.00006f&&
                std::fabs(reference.planes[2][at][3]-.67f)<.00006f,
                "actual PBR source retains the PBR flag rather than classical impostor lighting policy");
        }
    }
    check(covered<side*side&&(allowEmpty||covered>0),"PBR comparison covers original geometry or the explicit stale-cutoff empty control");
    std::cout<<"[PASS] Actual PBR binder "<<label<<" covered="<<covered<<std::endl;
}
template<class T> static void array(std::ostream& file,const T& values){file<<'[';bool first=true;for(const auto& value:values){if(!first)file<<',';first=false;file<<value;}file<<']';}
static void state(std::ostream& file,const Captured& value){std::array<float,32> transforms{};for(unsigned role=0;role<4;++role)std::copy(value.material.textureTransforms[role].begin(),value.material.textureTransforms[role].end(),transforms.begin()+role*8);std::vector<float> joints;for(const auto& joint:value.pose.skin.joints)joints.insert(joints.end(),joint.begin(),joint.end());file<<"{\"minimumAlpha\":"<<value.material.minimumAlpha<<",\"metallicFactor\":"<<value.material.metallicFactor<<",\"roughnessFactor\":"<<value.material.roughnessFactor<<",\"emissiveEnabled\":"<<(value.material.emissiveEnabled?"true":"false")<<",\"emissiveColor\":";array(file,value.material.emissiveColor);file<<",\"textureTransforms\":";array(file,transforms);file<<",\"textureNames\":";array(file,value.textures);file<<",\"samplers\":";array(file,value.samplers);file<<",\"linkedJoints\":"<<value.linkedJoints<<",\"jointRows\":";array(file,joints);file<<'}';}
struct Artifacts
{
    std::filesystem::path folder;unsigned cases=0;std::array<unsigned,2> glChanged{},nativeChanged{};
    explicit Artifacts(const std::filesystem::path& path):folder(path){check(!path.empty()&&!std::filesystem::exists(path)&&std::filesystem::create_directories(path),"binder artifact directory is create-only");}
    void image(const std::string& name,const Image& value){std::ofstream file(folder/(name+".f32"),std::ios::binary);for(const auto& plane:value.planes)file.write(reinterpret_cast<const char*>(plane.data()),sizeof(plane));file.write(reinterpret_cast<const char*>(value.depth.data()),sizeof(value.depth));check(file.good(),"all original material/depth pixels saved before any comparison");}
    void capture(unsigned index,const Captured& main,const Captured& impostor,const Captured& expected){std::ofstream file(folder/("case"+std::to_string(index)+"-state.json"));file<<std::setprecision(std::numeric_limits<float>::max_digits10)<<"{\"main\":";state(file,main);file<<",\"impostor\":";state(file,impostor);file<<",\"authoredExpected\":";state(file,expected);file<<"}\n";check(file.good(),"original actual linked GL state and independent subject expectations saved");}
    void compare(unsigned index,const Image& main,const Image& impostor,const Image& native,bool emissive){const auto name="case"+std::to_string(index);image(name+"-main",main);image(name+"-impostor",impostor);image(name+"-native",native);check(main.planes==impostor.planes&&main.depth==impostor.depth,"different poison materials are completely replaced by both actual full-material paths");comparePbr(native,main,emissive,false,"actual binder captured native PBR all-pixel parity");if(!emissive)for(const auto& pixel:native.planes[3])for(float value:pixel)check(value==0,"actual no-emissive permutation publishes exact native zero without reading a nonexistent GL plane");++cases;}
    void report(const char* renderer){check(cases==8&&glChanged[0]&&glChanged[1]&&nativeChanged[0]&&nativeChanged[1],"all binder GPU cases and actual controls completed");std::ofstream file(folder/"report.json");file<<"{\"schema\":\"firedodo-native-impostor-pbr-bind-v1\",\"status\":\"pass\",\"hardwareGPUExecuted\":true,\"actualProductionBindBody\":true,\"GLRenderer\":"<<std::quoted(renderer)<<",\"width\":16,\"height\":16,\"cases\":8,\"caseOrder\":[\"static-opaque-emissive\",\"static-mask-emissive-normal-fallback\",\"rigged-opaque-emissive-white-fallbacks\",\"rigged-mask-emissive-media\",\"static-opaque-no-emissive\",\"static-mask-no-emissive-normal-fallback\",\"rigged-opaque-no-emissive-white-fallbacks\",\"rigged-mask-no-emissive-media\"],\"GLPlaneCounts\":[4,4,4,4,3,3,3,3],\"nativePlaneCount\":4,\"depthFormat\":\"D32\",\"nativeInput\":\"actual-linked-GL-material-state-and-original-owned-geometry\",\"twoDifferentPoisonMaterials\":true,\"subjectStateEqualsIndependentAuthoredExpected\":true,\"actualLinkedRiggedJoints\":110,\"joint1DiffersFrom109\":true,\"GLControlChangedPixels\":";array(file,glChanged);file<<",\"nativeControlChangedPixels\":";array(file,nativeChanged);file<<",\"retainedMaterialCutoffExplicitlyReset\":true,\"retainedMaterialCoverageChangedPixels\":0,\"allOriginalPixelsCompared\":true,\"boundsChanged\":false,\"croppedPixels\":0,\"excludedPixels\":0,\"GLAtlasUploadsToNative\":0,\"newSourceAdmission\":false,\"nativeCacheUsed\":false,\"liveViewerExecuted\":false,\"liveAdmissionMeasured\":false,\"productionPerformanceMeasured\":false}\n";check(file.good(),"complete binder hardware report written only after debug validation");}
};
static void run(Artifacts& output,Oracle& oracle,ID3D12Device* device,ID3D12CommandQueue* queue)
{
    for(unsigned index=0;index<8;++index){auto input=authored(index),poisonA=authored(index,1),poisonB=authored(index,2);oracle.upload(input);oracle.upload(poisonA);oracle.upload(poisonB);const auto main=oracle.render(input,poisonA,0);const auto impostor=oracle.render(input,poisonB,1);output.capture(index,main.second,impostor.second,oracle.expected(input));const auto native=oracle.native(device,queue,input,impostor.second);output.compare(index,main.first,impostor.first,native,input.emissive);
        if(!index)for(unsigned control=0;control<2;++control){const auto altered=oracle.render(input,poisonB,2,control==1);const auto replay=oracle.native(device,queue,input,altered.second);const auto prefix=std::string("control-")+(control?"retained-full-material":"stale-opaque-cutoff");output.image(prefix+"-gl",altered.first);output.image(prefix+"-native",replay);output.image(prefix+"-reference",main.first);comparePbr(replay,altered.first,input.emissive,control==0,"actual negative material state also reaches native GPU");output.glChanged[control]=different(altered.first,main.first);output.nativeChanged[control]=different(replay,native);check(output.glChanged[control]&&output.nativeChanged[control],"real shadow-only production branch demonstrates visible stale material/cutoff bug");if(control)check(!different(altered.first,main.first,true)&&!different(replay,native,true),"explicit -1 reset isolates retained full material from any coverage loss");else check(different(altered.first,main.first,true)>0&&different(replay,native,true)>0,"stale opaque cutoff causes actual coverage loss on both APIs");}
    }
}
}
int main(int argc,char** argv)
{
    namespace test=impostor_pbr_bind_test;test::cpu();if(argc==2&&!std::strcmp(argv[1],"--cpu-only"))return 0;require(argc==3&&!std::strcmp(argv[1],"--output"),"usage: --cpu-only | --output <new-directory>");
    Microsoft::WRL::ComPtr<ID3D12Debug> debug;require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"actual PBR bind proof requires D3D12 debug layer");debug->EnableDebugLayer();Microsoft::WRL::ComPtr<IDXGIFactory6> factory;Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;Microsoft::WRL::ComPtr<ID3D12Device> device;require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"PBR bind hardware factory");for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at){DXGI_ADAPTER_DESC1 description{};require(SUCCEEDED(adapter->GetDesc1(&description)),"PBR bind adapter description");if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))){std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl;break;}adapter.Reset();}require(device!=nullptr,"PBR bind refuses software adapter");Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"complete PBR bind native diagnostic queue");legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();D3D12_COMMAND_QUEUE_DESC description{};Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"actual PBR bind native queue");mesh_spatial_test::diagnosticDevice=device.Get();mesh_spatial_test::diagnosticQueue=queue.Get();spatial_alpha_test::gl_oracle::Context context;glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);impostor_test::Oracle stock;test::Oracle oracle(stock);const auto* renderer=reinterpret_cast<const char*>(glGetString(GL_RENDERER));require(renderer!=nullptr,"actual independent stock GL renderer");test::Artifacts artifacts(std::filesystem::absolute(std::filesystem::u8path(argv[2])));test::run(artifacts,oracle,device.Get(),queue.Get());impostor_test::validateDebug();artifacts.report(renderer);std::cout<<"PASS actual PBR binder GPU cases=8 realPoisonControls=2 originalPixels=256 GLPlanes=3/4 nativeMRT=4 depth=D32 newSourceAdmission=0"<<std::endl;return 0;
}
