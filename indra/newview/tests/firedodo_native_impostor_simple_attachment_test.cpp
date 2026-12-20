// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// One explicitly admitted static legacy SIMPLE attachment is drawn by the
// complete stock diffuse shader BEFORE avatar body and both physical eye
// invocations. GL pixels are independent observations, never native inputs.
#pragma push_macro("main")
#undef main
#define main simpleAttachmentUnusedSpatialSourceMain
#include "firedodo_native_impostor_spatial_source_test.cpp"
#undef main
#pragma pop_macro("main")

namespace impostor_simple_attachment_test {
namespace base=impostor_test;
namespace post=impostor_post_test;
namespace spatial=impostor_spatial_source_test;
namespace gl=base::gl;
using Matrix=std::array<float,16>;
using Image=base::Image;
constexpr unsigned side=base::side;
static unsigned cpuChecks=0,atlasPairs=0,planarPairs=0,depthPairs=0,attachmentPixels=0;
static unsigned omittedPixels=0,modelPixels=0,normalPixels=0,uvPixels=0,tintPixels=0,texturePixels=0;
static unsigned orderPixels=0,behindPixels=0,preallocation=0,soleLease=0,noMetadataDepthPairs=0;
struct FailureTrace {
    base::Oracle* stock=nullptr;
    const base::GlTargets* atlas=nullptr;
    const Image* nativeSource=nullptr;
    const Image* glSource=nullptr;
    const ImpostorBillboardDraw* draw=nullptr;
    const ImpostorDepthCamera* sourceCamera=nullptr;
};
static FailureTrace failureTrace;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
static Matrix identity() { return {{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}}; }
static Matrix multiply(const Matrix& a,const Matrix& b) {
    Matrix result{}; for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c)
        for(unsigned k=0;k<4;++k) result[r*4+c]+=a[r*4+k]*b[k*4+c];
    return result;
}
static Matrix projection() { return {{1,0,0,0,0,1,0,0,0,0,-16.f/15.f,-4.f/15.f,0,0,-1,0}}; }
static ImpostorDepthCamera camera(Id frame=801) {
    ImpostorDepthCamera result; result.enabled=true; result.frame=frame; result.extent={side,side};
    result.projection=projection(); result.view=identity(); result.coordinateOrigin={{1048576.25,2097152.5,64}};
    return result;
}
static base::Fixture rectangle(float left,float right,float bottom,float top,float distance,
    const std::array<float,4>& color) {
    auto result=base::flatBody(); result.pose.modelViewProjection=projection(); result.state.minimumAlpha=0; result.state.cullEnabled=false;
    result.image=frozen_pbr::texture(76101,{color});
    const std::array<std::array<float,2>,4> corners{{{{left,bottom}},{{right,bottom}},{{left,top}},{{right,top}}}};
    for(unsigned at=0;at<4;++at) {
        result.vertices[at].position={{corners[at][0]*distance,corners[at][1]*distance,-distance}};
        result.vertices[at].normal={{.28f,.36f,.88994384f}};
    }
    return result;
}
struct Face {
    std::array<GrassVertex,4> vertices{};
    std::array<std::uint32_t,6> indices{{0,1,2,2,1,3}};
    SkyTextureSnapshot image;
    GrassDrawMatrices pose;
    Matrix textureMatrix=identity();
    AvatarDrawState state;
    Id resource=76201;
    Face(unsigned which=0,unsigned phase=0) {
        state.scope=AvatarDrawScope::ImpostorGeneration; state.minimumAlpha=0;
        // The primary authored face has a genuinely nonuniform model scale and
        // inverse-transpose normal transform, rather than a copied MVP normal.
        pose.modelView={{.64f,-.44f,0,-.42f,.48f,.88f,0,.04f,0,0,.75f,-1.25f,0,0,0,1}};
        pose.normalTransform={{1.f,-6.f/11.f,0,0,.75f,8.f/11.f,0,0,0,0,4.f/3.f,0}};
        float left=-.65f,right=.65f,bottom=-.55f,top=.55f;
        if(which) {
            const float distance=which==1?2.75f:2.f;
            pose.modelView=identity(); pose.modelView[11]=-distance;
            pose.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
            left=.05f; right=which==1?1.7f:.9f;
            bottom=which==1?-.8f:.35f; top=which==1?.65f:1.05f;
        }
        pose.modelViewProjection=multiply(projection(),pose.modelView);
        const std::array<std::array<float,2>,4> positions{{{{left,bottom}},{{right,bottom}},{{left,top}},{{right,top}}}};
        for(unsigned at=0;at<4;++at) {
            vertices[at].position={{positions[at][0],positions[at][1],0}};
            vertices[at].normal={{.28f,.36f,.88994384f}};
            vertices[at].uv={{at%2?1.f:0.f,at/2?1.f:0.f}};
            vertices[at].color={{153,204,89,static_cast<std::uint8_t>(which==0?191:(which==1?63:127))}};
        }
        if(phase) textureMatrix={{.73f,.11f,0,.2137f,-.09f,.81f,0,.1731f,0,0,1,0,0,0,0,1}};
        // Source alpha is deliberately nonopaque. PASS_SIMPLE ignores sampled
        // alpha, while vertex alpha remains actual specular/environment data.
        image=frozen_pbr::texture(76301+which,{{.15f,.31f,.47f,0},{.73f,.19f,.37f,.1f},
            {.21f,.59f,.43f,.9f},{.66f,.41f,.17f,1}},2,2);
        resource+=which;
    }
    GrassDrawSource draw() const {
        GrassDrawSource result; result.resource=resource; result.revision=1;
        result.vertices=vertices.data(); result.vertexCount=vertices.size(); result.indices=indices.data();
        result.indexCount=indices.size(); result.texture=&image; result.textureMatrix=textureMatrix;
        result.alphaCutoff=0; return result;
    }
};
struct Case {
    std::vector<Face> faces;
    std::vector<base::Fixture> body;
    post::Eyes eyes;
    explicit Case(unsigned phase=0):faces{Face(0,phase),Face(1,phase),Face(2,phase)},
        body{rectangle(-.3f,.45f,-.65f,.65f,2,{{.19f,.43f,.71f,1}})},eyes(post::eyes()) {
        // post::eyes() belongs to its original full-screen opaque fixture.
        // Give this perspective avatar anatomical eye quads inside its body
        // silhouette, with the same actual deferred rigid source prerequisite
        // that the viewer executes before its two physical post invocations.
        for(auto& invocation:eyes) for(unsigned which=0;which<invocation.size();++which) {
            auto& eye=invocation[which]; eye.pose.modelViewProjection=projection();
            const float left=which?.1f:-.35f,right=which?.4f:-.05f;
            const std::array<std::array<float,2>,4> points{{{{left,.3f}},{{right,.3f}},{{left,.6f}},{{right,.6f}}}};
            for(unsigned at=0;at<4;++at) eye.vertices[at].position={{points[at][0],points[at][1],0}};
        }
        std::vector<base::Fixture> rigidEyes;
        for(const auto& eye:eyes[0]) {
            base::Fixture rigid(false,false); rigid.state.scope=AvatarDrawScope::ImpostorGeneration;
            rigid.state.minimumAlpha=eye.state.minimumAlpha; rigid.state.cullEnabled=false;
            rigid.image=eye.image; rigid.pose.textureMatrix=eye.animation;
            Matrix eyeModel=identity();
            for(unsigned row=0;row<3;++row) for(unsigned column=0;column<4;++column)
                eyeModel[row*4+column]=eye.state.avatarSkin.palette[row*15][column];
            rigid.pose.modelViewProjection=multiply(projection(),eyeModel);
            for(unsigned row=0;row<3;++row) for(unsigned column=0;column<3;++column)
                rigid.pose.normalTransform[row*4+column]=eyeModel[row*4+column];
            for(unsigned at=0;at<4;++at) {
                rigid.vertices[at].position=eye.vertices[at].position; rigid.vertices[at].normal=eye.vertices[at].normal;
                rigid.vertices[at].uv=eye.vertices[at].uv; rigid.vertices[at].weight=0;
            }
            rigidEyes.push_back(std::move(rigid));
        }
        rigidEyes.insert(rigidEyes.end(),body.begin(),body.end()); body=std::move(rigidEyes);
    }
};
static void attach(ImpostorGenerationSource& source,const std::vector<Face>& faces) {
    std::vector<GrassDrawSource> draws; for(const auto& face:faces) draws.push_back(face.draw());
    if(faces.empty()) { source.simpleAttachment={}; source.simpleAttachmentView={}; source.simpleAttachmentStates={}; source.census.simpleAttachmentDraws=0; return; }
    require(source.simpleAttachment.capture({801,1,76401,1},draws.data(),draws.size())==GrassCheck::Ready,
        "attachment packet deep-owns actual indexed static geometry and selected material images");
    source.simpleAttachmentView.width=source.simpleAttachmentView.height=side;
    source.simpleAttachmentView.matrices.clear(); source.simpleAttachmentStates.clear();
    for(const auto& face:faces) { source.simpleAttachmentView.matrices.push_back(face.pose); source.simpleAttachmentStates.push_back(face.state); }
    source.census.simpleAttachmentDraws=faces.size();
}
static ImpostorGenerationSource generation(const Case& selected) {
    auto result=post::generation(selected.body,selected.eyes,true); result.depthCamera=camera();
    attach(result,selected.faces); return result;
}
static void cpu() {
    auto authored=Case(1); auto source=generation(authored);
    check(source.valid()&&source.census.rigidEyeDraws==2&&source.census.opaqueBodyDraws==1,
        "static source SIMPLE precedes complete rigid eyes/body and both owned physical eye invocations");
    authored=Case{}; check(source.valid()&&source.simpleAttachment.vertices()[0].color[3]==191&&
        source.simpleAttachment.draws()[0].textureMatrix[3]==.2137f&&source.simpleAttachment.textures().size()==3,
        "native packet retains selected texture/UV/tint/specular bytes after caller destruction; native multitexture scope exceeds narrower viewer gate");
    for(unsigned mode=0;mode<15;++mode) {
        auto invalid=source;
        switch(mode) {
        case 0: ++invalid.census.simpleAttachmentDraws; break;
        case 1: invalid.simpleAttachment={}; break;
        case 2: invalid.simpleAttachmentView.matrices.pop_back(); break;
        case 3: invalid.simpleAttachmentStates.pop_back(); break;
        case 4: invalid.simpleAttachmentStates[0].scope=AvatarDrawScope::MainOpaque; break;
        case 5: invalid.simpleAttachmentStates[0].depthWrite=false; break;
        case 6: invalid.simpleAttachmentStates[0].depthTest=false; break;
        case 7: invalid.simpleAttachmentStates[0].depthFunction=0x0201; break;
        case 8: invalid.simpleAttachmentStates[0].transparentBody=true; break;
        case 9: invalid.simpleAttachmentStates[0].textureSwizzle[0]=6404; break;
        case 10: invalid.simpleAttachmentStates[0].colorWriteMasks[1]=7; break;
        case 11: invalid.simpleAttachmentView.width=side+1; break;
        case 12: invalid.simpleAttachmentView.matrices[0].skin.joints.push_back({{1,0,0,0,0,1,0,0,0,0,1,0}}); break;
        case 13: invalid.census.attachmentDraws=1; break;
        default: invalid.simpleAttachmentView.matrices[0].modelViewProjection[0]=std::numeric_limits<float>::quiet_NaN(); break;
        }
        check(!invalid.valid()&&source.valid(),"unsupported/incomplete static attachment cannot certify a partially captured whole avatar");
    }
    auto absent=source; attach(absent,{}); check(absent.valid(),"existing attachment-free atlas contract stays valid");
    auto tooMany=Case{}; tooMany.faces.assign(9,Face{});
    check(!generation(tooMany).valid(),"bounded native attachment count rejects ninth physical source draw");
    std::cout<<"[PASS] SIMPLE_ATTACHMENT CPU="<<cpuChecks<<" devices=0 GLContexts=0"<<std::endl;
}

struct SimpleOracle {
    base::Oracle& stock; GLuint program=0;
    explicit SimpleOracle(base::Oracle& owner):stock(owner) {
        program=stock.api.glCreateProgram(); const auto prefix=stock.prefixSimple();
        stock.attach(program,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/objects/nonindexedTextureV.glsl"));
        stock.attach(program,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/deferred/diffuseV.glsl"));
        for(const char* file:{"class1/deferred/deferredUtil.glsl","class1/deferred/globalF.glsl"})
            stock.attach(program,GL_FRAGMENT_SHADER,prefix+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile(file));
        stock.attach(program,GL_FRAGMENT_SHADER,prefix+alpha_ssr_test::sourceFile("class1/deferred/diffuseF.glsl"));
        stock.outputLocation(program,0,"frag_data"); stock.link(program,"complete unchanged static diffuseV/F SIMPLE source shader");
    }
    void draw(const Face& face,unsigned unit=5) {
        auto& api=stock.api; stock.program=program; api.glUseProgram(program);
        auto converted=face.pose.modelViewProjection;
        for(unsigned column=0;column<4;++column) converted[8+column]=2*face.pose.modelViewProjection[8+column]-face.pose.modelViewProjection[12+column];
        stock.matrix(api.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_TRUE,converted.data());
        stock.matrix(api.glGetUniformLocation(program,"modelview_matrix"),1,GL_TRUE,face.pose.modelView.data());
        stock.matrix(api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,face.textureMatrix.data());
        std::array<float,9> normal{}; for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) normal[r*3+c]=face.pose.normalTransform[r*4+c];
        api.glUniformMatrix3fv(api.glGetUniformLocation(program,"normal_matrix"),1,GL_TRUE,normal.data());
        std::array<GLuint,2> images{}; glGenTextures(2,images.data());
        for(unsigned role=0;role<2;++role) {
            api.glActiveTexture(GL_TEXTURE0+(role?unit:0)); glBindTexture(GL_TEXTURE_2D,images[role]);
            const auto& mip=face.image.mips[0]; const std::array<float,4> decoy{{.91f,.07f,.23f,1}};
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,role?static_cast<GLsizei>(mip.width):1,
                role?static_cast<GLsizei>(mip.height):1,0,GL_RGBA,GL_FLOAT,role?static_cast<const void*>(mip.bytes.data()):static_cast<const void*>(decoy.data()));
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            const auto wrap=[](SkyTextureWrap value) { return value==SkyTextureWrap::Repeat?GL_REPEAT:
                (value==SkyTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE); };
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap(face.image.u)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap(face.image.v));
            GLint observedU=0,observedV=0; glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,&observedU); glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,&observedV);
            require(observedU==wrap(face.image.u)&&observedV==wrap(face.image.v),
                "physical stock source texture addressing exactly matches authored/native selected sampler metadata");
        }
        api.glUniform1i(api.glGetUniformLocation(program,"diffuseMap"),static_cast<GLint>(unit));
        GLint observedUnit=-1,observedObject=0; stock.observation.glGetUniformiv(program,api.glGetUniformLocation(program,"diffuseMap"),&observedUnit);
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&observedObject);
        require(observedUnit==static_cast<GLint>(unit)&&static_cast<GLuint>(observedObject)==images[1],
            "physical stock SIMPLE draw selects its actual nonzero diffuse sampler binding, never decoy unit0");
        std::array<GrassVertex,6> vertices{}; for(unsigned at=0;at<6;++at) vertices[at]=face.vertices[face.indices[at]];
        GLuint buffer=0; api.glGenBuffers(1,&buffer); api.glBindVertexArray(stock.vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer);
        api.glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices.data(),GL_STATIC_DRAW);
        std::vector<GLuint> enabled; const auto field=[&](const char* name,unsigned size,GLenum type,bool normalized,std::size_t offset) {
            const auto location=stock.attribute(program,name); if(location<0) return;
            stock.enable(location); stock.pointer(location,size,type,normalized?GL_TRUE:GL_FALSE,sizeof(GrassVertex),reinterpret_cast<const void*>(offset)); enabled.push_back(location);
        };
        field("position",3,GL_FLOAT,false,offsetof(GrassVertex,position)); field("normal",3,GL_FLOAT,false,offsetof(GrassVertex,normal));
        field("texcoord0",2,GL_FLOAT,false,offsetof(GrassVertex,uv)); field("diffuse_color",4,GL_UNSIGNED_BYTE,true,offsetof(GrassVertex,color));
        glEnable(GL_DEPTH_TEST); glDepthFunc(face.state.depthFunction); glDepthMask(face.state.depthWrite?GL_TRUE:GL_FALSE);
        if(face.state.cullEnabled) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
        glCullFace(face.state.cullFace); glFrontFace(face.state.frontFace); glDisable(GL_BLEND);
        glDrawArrays(GL_TRIANGLES,0,6);
        for(auto location:enabled) stock.disable(location); api.glDeleteBuffers(1,&buffer); glDeleteTextures(2,images.data());
        require(glGetError()==GL_NO_ERROR&&gl::errors==0,"independent stock SIMPLE source draw has no GL diagnostics");
    }
    ~SimpleOracle() { stock.api.glUseProgram(0); stock.api.glDeleteProgram(program); }
};
static Image stockGenerate(base::Oracle& deferred,SimpleOracle& simple,post::PostOracle& eyes,
    base::GlTargets& target,Case selected,ImpostorGenerationSource* captured=nullptr,bool wrongOrder=false) {
    target.bind(); if(!wrongOrder) for(const auto& face:selected.faces) simple.draw(face);
    for(const auto& body:selected.body) deferred.draw(body);
    if(wrongOrder) for(const auto& face:selected.faces) simple.draw(face);
    eyes.seed(selected.eyes[0][0].state.avatarSkin.palette); post::TargetApi api;
    for(auto& invocation:selected.eyes) {
        std::array<GLuint,2> cubes{}; eyes.setup(post::alpha::lighting(true),post::alpha::accepted::probe(),nullptr,cubes);
        ImpostorAvatarDrawBufferScope route; require(route.begin(api)&&route.readyForDraw(),"actual post-eye route follows source SIMPLE/body MRT draws");
        for(auto& eye:invocation) eye=eyes.eyeDraw(eye);
        require(route.end(api),"both physical post-eye source invocations restore prior source MRT map"); glDeleteTextures(2,cubes.data());
    }
    post::mask(deferred); if(captured) *captured=generation(selected); return target.read();
}

// Independent GL raster provenance for these authored constant-normal faces.
// The canonical source programs above remain unchanged. Replaying only their
// original triangles against the actual final GL D24, with a distinct authored
// normal/env signature, identifies this fixture's surviving attachment samples.
// This is not a general coplanar-owner proof; dedicated invalidation fixtures
// separately exercise body/eye ties and masked or blended depth writers.
struct SourceGeometry {
    base::Oracle& stock; GLuint texture=0,fbo=0,program=0;
    SourceGeometry(base::Oracle& owner,const base::GlTargets& atlas,const Case& authored):stock(owner) {
        auto& api=stock.api; auto prefix=stock.prefixSimple(); program=api.glCreateProgram();
        prefix.replace(0,prefix.find('\n'),"#version 450 core");
        stock.attach(program,GL_VERTEX_SHADER,prefix+R"(
uniform mat4 sourceMVP;uniform mat3 sourceNormal;
in vec3 position,normal;out vec3 expectedNormal;
void main(){gl_Position=sourceMVP*vec4(position,1);expectedNormal=normalize(sourceNormal*normal);}
)");
        stock.attach(program,GL_FRAGMENT_SHADER,prefix+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile("class1/deferred/globalF.glsl"));
        stock.attach(program,GL_FRAGMENT_SHADER,prefix+R"(
uniform sampler2D sourceNormalMap,sourceDiffuse;uniform float environment;uniform int triangleBase;
in vec3 expectedNormal;out vec4 frag_color;
vec4 encodeNormal(vec3 n,float env,float flag);
void main(){vec2 gradient=vec2(dFdxFine(gl_FragCoord.z),-dFdyFine(gl_FragCoord.z));ivec2 pixel=ivec2(gl_FragCoord.xy);
vec3 observed=texelFetch(sourceNormalMap,pixel,0).xyz;
vec3 expected=encodeNormal(normalize(expectedNormal),environment,GBUFFER_FLAG_HAS_ATMOS).xyz;
if(any(greaterThan(abs(observed-expected),vec3(.00006)))||texelFetch(sourceDiffuse,pixel,0).a<.01)discard;
frag_color=vec4(gradient,float(triangleBase+gl_PrimitiveID),1);}
)");
        stock.outputLocation(program,0,"frag_color"); stock.link(program,"independent authored GL source triangle/depth-gradient ownership");
        glGenTextures(1,&texture); api.glActiveTexture(GL_TEXTURE0+12); glBindTexture(GL_TEXTURE_2D,texture);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,side,side,0,GL_RGBA,GL_FLOAT,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        api.glGenFramebuffers(1,&fbo); api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture,0);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,atlas.depth,0);
        glDrawBuffer(GL_COLOR_ATTACHMENT0); require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,
            "independent geometry target shares only actual GL source D24, never a native image");
        glViewport(0,0,side,side); glDisable(GL_SCISSOR_TEST); glDisable(GL_BLEND);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glClearColor(0,0,0,0); glClear(GL_COLOR_BUFFER_BIT);
        api.glUseProgram(program); stock.program=program;
        for(unsigned role=0;role<2;++role) {
            api.glActiveTexture(GL_TEXTURE0+10+role); glBindTexture(GL_TEXTURE_2D,atlas.colors[role?0:2]);
            api.glUniform1i(api.glGetUniformLocation(program,role?"sourceDiffuse":"sourceNormalMap"),10+role);
        }
        glEnable(GL_DEPTH_TEST); glDepthFunc(GL_EQUAL); glDepthMask(GL_FALSE);
        unsigned triangleBase=1;
        for(const auto& face:authored.faces) {
            const auto color=face.vertices[0].color;
            for(const auto& vertex:face.vertices) require(vertex.normal==face.vertices[0].normal&&vertex.color[3]==color[3],
                "fixture provenance guard uses a known constant authored normal/env signature");
            auto sourceMVP=face.pose.modelViewProjection;
            for(unsigned column=0;column<4;++column) sourceMVP[8+column]=2*sourceMVP[8+column]-sourceMVP[12+column];
            stock.matrix(api.glGetUniformLocation(program,"sourceMVP"),1,GL_TRUE,sourceMVP.data());
            std::array<float,9> normal{};
            for(unsigned row=0;row<3;++row) for(unsigned column=0;column<3;++column) normal[row*3+column]=face.pose.normalTransform[row*4+column];
            api.glUniformMatrix3fv(api.glGetUniformLocation(program,"sourceNormal"),1,GL_TRUE,normal.data());
            stock.f("environment",color[3]/255.f); api.glUniform1i(api.glGetUniformLocation(program,"triangleBase"),static_cast<GLint>(triangleBase));
            std::array<GrassVertex,6> expanded{};
            for(unsigned at=0;at<expanded.size();++at) expanded[at]=face.vertices[face.indices[at]];
            GLuint buffer=0; api.glGenBuffers(1,&buffer); api.glBindVertexArray(stock.vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer);
            api.glBufferData(GL_ARRAY_BUFFER,sizeof(expanded),expanded.data(),GL_STATIC_DRAW);
            const auto position=stock.attribute(program,"position"),normalLocation=stock.attribute(program,"normal");
            require(position>=0&&normalLocation>=0,"independent metadata consumes original source geometry and normal proof");
            stock.enable(position); stock.pointer(position,3,GL_FLOAT,GL_FALSE,sizeof(GrassVertex),reinterpret_cast<const void*>(offsetof(GrassVertex,position)));
            stock.enable(normalLocation); stock.pointer(normalLocation,3,GL_FLOAT,GL_FALSE,sizeof(GrassVertex),reinterpret_cast<const void*>(offsetof(GrassVertex,normal)));
            if(face.state.cullEnabled) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
            glCullFace(face.state.cullFace); glFrontFace(face.state.frontFace); glDrawArrays(GL_TRIANGLES,0,6);
            stock.disable(position); stock.disable(normalLocation); api.glDeleteBuffers(1,&buffer); triangleBase+=2;
        }
        glDepthMask(GL_TRUE); api.glUseProgram(0); api.glBindFramebuffer(GL_FRAMEBUFFER,atlas.fbo);
        require(glGetError()==GL_NO_ERROR&&gl::errors==0,"independent GL provenance has no diagnostics or native uploads");
    }
    ~SourceGeometry() { stock.api.glBindFramebuffer(GL_FRAMEBUFFER,stock.fbo); stock.api.glDeleteFramebuffers(1,&fbo); glDeleteTextures(1,&texture); stock.api.glDeleteProgram(program); }
};

// Independent camera/depth feature. Metadata is generated above from original
// authored GL triangles; neither native geometry pixels nor native helper math
// are inputs. Metadata0 follows the existing coverage-aware oracle unchanged.
struct DepthOracle {
    base::Oracle& stock; GLuint program=0,geometry=0;
    explicit DepthOracle(base::Oracle& owner,GLuint sourceGeometry=0):stock(owner),geometry(sourceGeometry) {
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
uniform sampler2D diffuseMap,specularMap,normalMap,sourceDepth,sourceGeometry;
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
vec3 n=normalize(mat3(mainView*inverse(sourceView))*decodeNormal(packedNormal).xyz);
frag_data[0]=vec4(color.rgb,0);frag_data[1]=texture(specularMap,sourceUV);
frag_data[2]=encodeNormal(n,packedNormal.z,GBUFFER_FLAG_HAS_ATMOS);frag_data[3]=vec4(0);}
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
        const std::array<const char*,5> names{{"diffuseMap","specularMap","normalMap","sourceDepth","sourceGeometry"}};
        for(unsigned plane=0;plane<5;++plane) {
            api.glActiveTexture(GL_TEXTURE0+plane);
            glBindTexture(GL_TEXTURE_2D,plane==4?geometry:(plane==3?atlas.depth:atlas.colors[plane]));
            if(plane<4||geometry) {
                const auto filter=plane==0||plane>=3?GL_NEAREST:GL_LINEAR;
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
    ~DepthOracle() { stock.api.glUseProgram(0); stock.api.glDeleteProgram(program); }
};
static void traceFailure(unsigned at,const Image& actual,const Image& expected) {
    const auto& trace=failureTrace;
    std::cerr<<"[TRACE] main pixel="<<at%side<<","<<at/side<<" nativeD32="<<actual.depth[at]<<" GLD32="<<expected.depth[at]<<std::endl;
    if(!trace.stock||!trace.atlas||!trace.nativeSource||!trace.glSource||!trace.draw||!trace.sourceCamera) return;
    auto& stock=*trace.stock; const auto program=stock.api.glCreateProgram(); const auto macros=stock.prefixSimple();
    stock.attach(program,GL_VERTEX_SHADER,macros+R"(
uniform mat4 sourceProjection,sourceView,mainProjection,mainView;
in vec2 texcoord0;out vec2 sourceUV;
void main(){sourceUV=texcoord0;vec4 p=inverse(sourceProjection)*vec4(texcoord0*2-1,.5,1);p/=p.w;
p=mainProjection*mainView*inverse(sourceView)*p;gl_Position=vec4(p.xy,0,p.w);}
)");
    stock.attach(program,GL_FRAGMENT_SHADER,macros+R"(
uniform sampler2D diffuseMap,normalMap,sourceDepth;in vec2 sourceUV;out vec4 frag_data[4];
void main(){ivec2 size=textureSize(sourceDepth,0);ivec2 pixel=clamp(ivec2(floor(sourceUV*vec2(size))),ivec2(0),size-1);
frag_data[0]=vec4(sourceUV,texelFetch(diffuseMap,pixel,0).a,texelFetch(sourceDepth,pixel,0).r);
frag_data[1]=texelFetch(diffuseMap,pixel,0);frag_data[2]=texelFetch(normalMap,pixel,0);frag_data[3]=vec4(pixel,0,1);}
)");
    stock.outputLocation(program,0,"frag_data"); stock.link(program,"diagnostic only actual GL source-ray varying and point selection");
    base::GlTargets target(stock,false,GL_RGBA32F); target.bind(); stock.api.glUseProgram(program);
    for(const auto& entry:std::array<std::pair<const char*,const Matrix*>,4>{{{"sourceProjection",&trace.sourceCamera->projection},{"sourceView",&trace.sourceCamera->view},
        {"mainProjection",&trace.draw->depthCamera.projection},{"mainView",&trace.draw->depthCamera.view}}})
        stock.matrix(stock.api.glGetUniformLocation(program,entry.first),1,GL_TRUE,entry.second->data());
    for(unsigned role=0;role<3;++role) {
        stock.api.glActiveTexture(GL_TEXTURE0+role); glBindTexture(GL_TEXTURE_2D,role==0?trace.atlas->colors[0]:(role==1?trace.atlas->colors[2]:trace.atlas->depth));
        stock.api.glUniform1i(stock.api.glGetUniformLocation(program,role==0?"diffuseMap":(role==1?"normalMap":"sourceDepth")),static_cast<GLint>(role));
    }
    GLuint buffer=0; stock.api.glGenBuffers(1,&buffer); stock.api.glBindVertexArray(stock.vao); stock.api.glBindBuffer(GL_ARRAY_BUFFER,buffer);
    stock.api.glBufferData(GL_ARRAY_BUFFER,sizeof(trace.draw->vertices),trace.draw->vertices.data(),GL_STATIC_DRAW);
    const auto location=stock.attribute(program,"texcoord0"); require(location>=0,"diagnostic actual GL source varying is active");
    stock.enable(location); stock.pointer(location,2,GL_FLOAT,GL_FALSE,sizeof(ImpostorBillboardVertex),reinterpret_cast<const void*>(offsetof(ImpostorBillboardVertex,uv)));
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_BLEND); glDrawArrays(GL_TRIANGLES,0,6);
    stock.disable(location); stock.api.glDeleteBuffers(1,&buffer); const auto observed=target.read();
    const auto& ray=observed.planes[0][at]; const int x=static_cast<int>(observed.planes[3][at][0]);
    const int glY=static_cast<int>(observed.planes[3][at][1]);
    std::cerr<<"[TRACE] actualGLSourceUV="<<ray[0]<<","<<ray[1]<<" pointGL="<<x<<","<<glY<<" pointAlpha="<<ray[2]<<" pointD24="<<ray[3]
        <<" mainCull="<<trace.draw->state.cullEnabled<<"/"<<trace.draw->state.cullFace<<"/"<<trace.draw->state.frontFace<<std::endl;
    for(unsigned matrixRole=0;matrixRole<4;++matrixRole) {
        const auto& matrixValue=matrixRole==0?trace.sourceCamera->projection:(matrixRole==1?trace.sourceCamera->view:
            (matrixRole==2?trace.draw->depthCamera.projection:trace.draw->depthCamera.view));
        std::cerr<<"[TRACE] cameraMatrix"<<matrixRole<<"="; for(float value:matrixValue) std::cerr<<value<<","; std::cerr<<std::endl;
    }
    const auto printPixel=[&](const char* name,const Image& image,int px,int py) {
        px=(std::max)(0,(std::min)(px,static_cast<int>(side)-1)); py=(std::max)(0,(std::min)(py,static_cast<int>(side)-1));
        const auto sourceAt=static_cast<unsigned>(static_cast<int>(side)-1-py)*side+static_cast<unsigned>(px);
        std::cerr<<"[TRACE] "<<name<<" pointGL="<<px<<","<<py<<" D24="<<image.depth[sourceAt];
        for(unsigned plane=0;plane<3;++plane) { std::cerr<<" plane"<<plane<<"=("; for(float value:image.planes[plane][sourceAt]) std::cerr<<value<<","; std::cerr<<")"; }
        std::cerr<<std::endl;
    };
    printPixel("native-source",*trace.nativeSource,x,glY); printPixel("GL-source",*trace.glSource,x,glY);
    const int firstX=static_cast<int>(std::floor(ray[0]*side-.5f)),firstY=static_cast<int>(std::floor(ray[1]*side-.5f));
    for(int y=0;y<2;++y) for(int xTap=0;xTap<2;++xTap) {
        printPixel("native-normal-tap",*trace.nativeSource,firstX+xTap,firstY+y);
        printPixel("GL-normal-tap",*trace.glSource,firstX+xTap,firstY+y);
    }
    stock.api.glUseProgram(0); stock.api.glDeleteProgram(program);
}
static void compare(const Image& actual,const Image& expected,const char* label) {
    unsigned covered=0;
    for(unsigned at=0;at<side*side;++at) {
        for(unsigned plane=0;plane<4;++plane) for(unsigned channel=0;channel<4;++channel) {
            const float tolerance=plane==2?.00006f:(plane==3?.002f:.0041f);
            const auto a=actual.planes[plane][at][channel],b=expected.planes[plane][at][channel];
            if(!std::isfinite(a)||!std::isfinite(b)||std::fabs(a-b)>=tolerance) {
                std::cerr<<label<<" pixel="<<at<<" plane="<<plane<<" channel="<<channel<<" actual="<<a<<" expected="<<b<<std::endl;
                traceFailure(at,actual,expected);
                require(false,"attachment terminal preserves original material/normal/emissive bounds with real nonzero specular alpha");
            }
        }
        if(!std::isfinite(actual.depth[at])||std::fabs(actual.depth[at]-expected.depth[at])>=.00002f) {
            traceFailure(at,actual,expected); require(false,"attachment terminal preserves original D32 depth bound");
        }
        covered+=expected.depth[at]<1;
    }
    require(covered>0,label);
}
static unsigned differences(const Image& a,const Image& b) {
    unsigned count=0; for(unsigned at=0;at<side*side;++at) {
        bool changed=std::fabs(a.depth[at]-b.depth[at])>=.00002f;
        for(unsigned plane=0;plane<3;++plane) for(unsigned channel=0;channel<4;++channel)
            changed|=std::fabs(a.planes[plane][at][channel]-b.planes[plane][at][channel])>=(plane==2?.00006f:.0041f);
        count+=changed;
    } return count;
}
static unsigned control(ID3D12Device* device,ID3D12CommandQueue* queue,const Image& expected,Case selected,const char* label) {
    auto packet=generation(selected); require(packet.valid(),"negative attachment control stays within represented valid native inputs");
    const auto actual=spatial::produce(device,queue,std::move(packet)); const auto count=differences(expected,actual.pixels);
    require(count>0,label); return count;
}
static void admission(ID3D12Device* device,ID3D12CommandQueue* queue,const ImpostorGenerationSource& source) {
    NativeImpostorAtlas owner; const auto before=base::accepted::info->GetNumStoredMessages();
    for(unsigned mode=0;mode<4;++mode) {
        auto bad=source;
        if(mode==0) ++bad.census.simpleAttachmentDraws;
        else if(mode==1) bad.simpleAttachmentStates[0].depthWrite=false;
        else if(mode==2) bad.simpleAttachmentView.matrices[0].skin.joints.push_back({{1,0,0,0,0,1,0,0,0,0,1,0}});
        else bad.census.attachmentDraws=1;
        require(!bad.valid()&&owner.create(device,queue,bad)==E_INVALIDARG&&!owner.readbackCommands()&&!owner.image().valid()&&
            base::accepted::info->GetNumStoredMessages()==before,"unsupported attachment rejects before native allocations, commands or diagnostics"); ++preallocation;
    }
}
static void pair(base::Oracle& deferred,SimpleOracle& simple,post::PostOracle& eyes,ID3D12Device* device,ID3D12CommandQueue* queue,unsigned phase) {
    std::cout<<"[CASE] SIMPLE_ATTACHMENT phase="<<phase<<std::endl; const Case authored(phase);
    base::GlTargets atlas(deferred,true),other(deferred,true); ImpostorGenerationSource source;
    const auto expected=stockGenerate(deferred,simple,eyes,atlas,authored,&source);
    require(source.valid(),"stock physical SIMPLE/body/eye draws form a complete native source packet");
    const auto actual=spatial::produce(device,queue,source); base::compareAtlas(actual.pixels,expected,"stock source SIMPLE-before-avatar MRT/D24 atlas"); ++atlasPairs;
    unsigned clearNormalWithCoverage=0;
    for(unsigned at=0;at<side*side;++at) clearNormalWithCoverage+=expected.planes[0][at][3]>=.01f&&expected.depth[at]<impostorMaskWindowZ&&expected.planes[2][at]==base::Pixel{};
    std::cerr<<"[TRACE] source-covered-clear-normal="<<clearNormalWithCoverage<<std::endl;
    require(clearNormalWithCoverage==0&&source.census.rigidEyeDraws==2,
        "complete matching deferred rigid eyes/body provide defined encoded source normals at every actual post-eye-covered pixel");
    for(unsigned at=0;at<side*side;++at) attachmentPixels+=expected.planes[1][at][0]>.01f;
    require(attachmentPixels>0,"source attachment vertex alpha reaches actual specular target rather than being discarded as transparency");
    auto planar=base::billboard(actual.image); planar.state.cullEnabled=false;
    base::GlTargets target(deferred,false); target.bind(); deferred.terminalDraw(planar,atlas);
    compare(base::consume(device,queue,base::frame({planar}),true),target.read(),"complete ordinary planar consumer retains attachment"); ++planarPairs;
    auto depth=planar; depth.depthCamera=camera(901); depth.modelViewProjection=multiply(depth.depthCamera.projection,depth.depthCamera.view);
    failureTrace={&deferred,&atlas,&actual.pixels,&expected,&depth,&source.depthCamera};
    SourceGeometry geometry(deferred,atlas,authored);
    base::compareAtlas(atlas.read(),expected,"independent geometric provenance preserves original GL material planes and source D24");
    require(actual.image.geometry()!=nullptr,"attachment source has separately retained native geometric provenance");
    DepthOracle depthOracle(deferred,geometry.texture); target.bind(); depthOracle.draw(depth,atlas,source.depthCamera);
    compare(base::consume(device,queue,base::frame({depth}),true),target.read(),"source D24 and SIMPLE materials survive actual depth consumer"); ++depthPairs;
    auto rotated=depth; rotated.depthCamera.view={{.98f,0,.19899748f,0,0,1,0,0,-.19899748f,0,.98f,0,0,0,0,1}};
    rotated.modelViewProjection=multiply(rotated.depthCamera.projection,rotated.depthCamera.view);
    failureTrace.draw=&rotated;
    target.bind(); depthOracle.draw(rotated,atlas,source.depthCamera);
    compare(base::consume(device,queue,base::frame({rotated}),true),target.read(),"same-origin changed view rotates attachment ray depth and normal"); ++depthPairs;
    auto wrong=authored; wrong.faces.clear(); omittedPixels+=control(device,queue,expected,wrong,"omitted attachment changes actual whole-avatar atlas");
    wrong=authored; wrong.faces[0].pose.modelView[3]+=.55f; wrong.faces[0].pose.modelViewProjection=multiply(projection(),wrong.faces[0].pose.modelView);
    modelPixels+=control(device,queue,expected,wrong,"wrong source model transform moves visible attachment pixels");
    wrong=authored; wrong.faces[0].pose.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
    normalPixels+=control(device,queue,expected,wrong,"ignoring nonuniform source normal matrix changes actual normal16 material");
    wrong=authored; wrong.faces[0].textureMatrix[3]+=.53f;
    uvPixels+=control(device,queue,expected,wrong,"substituted source UV transform changes selected image texels");
    wrong=authored; for(auto& vertex:wrong.faces[0].vertices) vertex.color={{255,255,255,0}};
    tintPixels+=control(device,queue,expected,wrong,"missing vertex tint and shiny-alpha changes diffuse/specular/normal environment");
    wrong=authored; wrong.faces[0].image=frozen_pbr::texture(76399,{{.91f,.07f,.23f,1}});
    texturePixels+=control(device,queue,expected,wrong,"wrong source texture binding is decisive against nonzero linked unit");
    const auto reordered=stockGenerate(deferred,simple,eyes,other,authored,nullptr,true); const auto orderCount=differences(expected,reordered);
    require(orderCount>0,"actual LEQUAL equal-depth face proves attachment-before-body order matters"); orderPixels+=orderCount;
    wrong=authored; wrong.faces[1].pose.modelView[11]=-.8f; wrong.faces[1].pose.modelViewProjection=multiply(projection(),wrong.faces[1].pose.modelView);
    behindPixels+=control(device,queue,expected,wrong,"real body depth occludes behind-attachment face; moving it in front changes actual atlas");
    admission(device,queue,source);
    if(!phase) {
        auto onlyFrame=[&]() { const auto transient=spatial::produce(device,queue,source); auto draw=depth; draw.image=transient.image; draw.identity=transient.image.identity(); return base::frame({draw}); }();
        failureTrace.draw=&depth; target.bind(); depthOracle.draw(depth,atlas,source.depthCamera); compare(base::consume(device,queue,std::move(onlyFrame),true),target.read(),
            "one actual pending consumer solely retains source attachment uploads, original D24 and camera after producer destruction"); ++soleLease;
        // The optional source-only plane must leave the established avatar-only
        // path unchanged. Keep its original independent GL feature provider.
        auto noAttachment=authored; noAttachment.faces.clear();
        base::GlTargets noAttachmentAtlas(deferred,true); ImpostorGenerationSource noAttachmentSource;
        const auto noAttachmentExpected=stockGenerate(deferred,simple,eyes,noAttachmentAtlas,noAttachment,&noAttachmentSource);
        const auto noAttachmentNative=spatial::produce(device,queue,noAttachmentSource);
        require(noAttachmentNative.image.valid()&&!noAttachmentNative.image.geometry(),"avatar-only D24 source allocates no optional geometric plane");
        base::compareAtlas(noAttachmentNative.pixels,noAttachmentExpected,"avatar-only canonical source remains unchanged without metadata");
        auto noAttachmentDraw=depth; noAttachmentDraw.image=noAttachmentNative.image; noAttachmentDraw.identity=noAttachmentNative.image.identity();
        spatial::DepthOracle originalDepthOracle(deferred); failureTrace={};
        target.bind(); originalDepthOracle.draw(noAttachmentDraw,noAttachmentAtlas,noAttachmentSource.depthCamera);
        compare(base::consume(device,queue,base::frame({noAttachmentDraw}),true),target.read(),"avatar-only depth path retains its original independent GL oracle"); ++noMetadataDepthPairs;
    }
    failureTrace={};
}
}

#include "firedodo_impostor_two_attachment_regression_test.h"

int main(int argc,char** argv) {
    namespace test=impostor_simple_attachment_test; test::cpu(); impostor_two_attachment_test::cpu();
    if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0; require(argc==1,"simple attachment suite accepts only --cpu-only");
    Microsoft::WRL::ComPtr<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"simple attachment actual debug layer"); debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<IDXGIFactory6> factory; Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter; Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"simple attachment hardware factory");
    for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at) {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"simple attachment hardware adapter");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) { std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break; } adapter.Reset();
    }
    require(device!=nullptr,"simple attachment regression requires actual hardware"); Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"complete bounded source attachment diagnostics");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{}; Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"actual attachment source and main queue");
    mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    spatial_alpha_test::gl_oracle::Context context; glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    impostor_test::Oracle deferred; test::SimpleOracle simple(deferred); impostor_post_test::PostOracle eyes;
    test::pair(deferred,simple,eyes,device.Get(),queue.Get(),0); test::pair(deferred,simple,eyes,device.Get(),queue.Get(),1);
    impostor_two_attachment_test::run(deferred,simple,device.Get(),queue.Get());
    impostor_test::validateDebug();
    std::cout<<"[PASS] Native impostor SIMPLE_ATTACHMENT CPU="<<test::cpuChecks<<" atlas="<<test::atlasPairs<<" planar="<<test::planarPairs<<" depth="<<test::depthPairs
        <<" specularPixels="<<test::attachmentPixels<<" omitted="<<test::omittedPixels<<" model="<<test::modelPixels<<" normal="<<test::normalPixels<<" UV="<<test::uvPixels
        <<" tint="<<test::tintPixels<<" texture="<<test::texturePixels<<" order="<<test::orderPixels<<" behind="<<test::behindPixels<<" prealloc="<<test::preallocation<<" soleLease="<<test::soleLease<<" noMetadataDepth="<<test::noMetadataDepthPairs
        <<" originalMaterialBounds=.0041/.00006 originalD24Steps=2 originalD32Bound=.00002 GLAtlasUploadsToNative=0 nativeMultitextureContractNotViewerAdmission=1"<<std::endl;
    return 0;
}
