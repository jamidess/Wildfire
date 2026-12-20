// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "../firedodo_gl_impostor_contact_depth.h"

// Positive GL renders the complete current stock alpha/shadow source. Its
// source D24 attachment is independently copied before EACH physical eye
// invocation. Native depth is rasterized from the authored geometry below;
// observed GL source/contact/atlas pixels are never native inputs.
namespace impostor_post_test { namespace contact_fixture
{
using Matrix=std::array<float,16>;
static unsigned cpuChecks=0,pairs=0,contactPixels=0,stalePixels=0,foreignPixels=0;
static unsigned projectionPixels=0,inversePixels=0,ignPixels=0,tangentPixels=0,distancePixels=0;
static unsigned depthCopies=0,changedSecondDepthPixels=0,preallocationChecks=0,heldPairs=0;
static unsigned productionScopeReplays=0,productionScopeEpochs=0,productionScopeDepthPixels=0,productionScopeSecondDepthPixels=0;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
static ImpostorContactShadowParameters parameters(float distance=1.f,float center=0)
{
    constexpr float nearClip=.1f,farClip=128.f;
    const float a=-(farClip+nearClip)/(farClip-nearClip),b=-2*farClip*nearClip/(farClip-nearClip);
    const float f=4*distance;
    ImpostorContactShadowParameters result; result.enabled=true;
    result.projection={{f,0,4*center,0,0,f,0,0,0,0,a,b,0,0,-1,0}};
    result.inverseProjection={{1/f,0,0,center/distance,0,1/f,0,0,0,0,0,-1,0,0,1/b,a/b}};
    result.viewport={{0,0,float(base::side),float(base::side)}}; return result;
}
static Matrix nativeProjection(const Matrix& raw)
{
    auto result=raw; for(unsigned column=0;column<4;++column) result[8+column]=(raw[8+column]+raw[12+column])*.5f;
    return result;
}
static void cpu()
{
    const auto original=parameters(); const Extent size{base::side,base::side};
    check(original.valid(size),"contact metadata owns an actual finite perspective GL projection/inverse and exact zero-origin source viewport");
    for(unsigned mode=0;mode<15;++mode) {
        auto bad=original; auto sourceSize=size;
        if(mode==0) bad.projection[0]=0;
        else if(mode==1) bad.projection[14]=0;
        else if(mode==2) bad.projection[15]=1;
        else if(mode==3) bad.projection[11]=0;
        else if(mode==4) bad.projection[10]=-1;
        else if(mode==5) bad.inverseProjection[0]*=2;
        else if(mode==6) bad.projection[0]=std::numeric_limits<float>::infinity();
        else if(mode==7) bad.inverseProjection[3]=std::numeric_limits<float>::quiet_NaN();
        else if(mode==8) bad.viewport[0]=1;
        else if(mode==9) bad.viewport[1]=-1;
        else if(mode==10) ++bad.viewport[2];
        else if(mode==11) bad.viewport[3]=0;
        else if(mode==12) sourceSize.width=513;
        else if(mode==13) sourceSize.height=0;
        else bad.enabled=false;
        check(!bad.valid(sourceSize)&&original.valid(size),"wrong raw clip convention, singular/unpaired inverse, nonfinite packet, viewport or disabled residue refuses atomically without GPU allocation");
    }
    check(ImpostorContactShadowParameters{}.valid(size),"no-contact default packet remains a canonical all-zero compatible source");
    check(parameters(1,-1).valid(size)&&parameters(33).valid(size),"actual off-center and far source projection packets remain representable without inferred vertex-view replacement");
    std::cout<<"[PASS] Impostor contact CPU="<<cpuChecks<<" nativeDevices=0 GLContexts=0 GLDepthImports=0"<<std::endl;
}
struct Geometry
{
    std::vector<base::Fixture> material;
    Eyes invocations;
    ImpostorContactShadowParameters contact;
    std::array<DirectionalShadowParameters,2> shadows;
    std::array<float,2> linkedScreen{{37,29}};
};
static void rectangle(std::vector<GrassVertex>& vertices,float left,float right,float bottom,float top,float z,
    const std::array<float,3>& normal)
{
    const std::array<std::array<float,3>,4> positions{{{{left,bottom,z}},{{left,top,z}},{{right,bottom,z}},{{right,top,z}}}};
    for(unsigned at=0;at<4;++at) { vertices[at].position=positions[at]; vertices[at].normal=normal; vertices[at].weights={{0,0,0,0}}; }
}
static base::Fixture materialRect(const Matrix& projection,float left,float right,float bottom,float top,float z,Id texture)
{
    auto result=base::flatBody(); result.pose.modelViewProjection=nativeProjection(projection);
    const std::array<std::array<float,3>,4> positions{{{{left,bottom,z}},{{left,top,z}},{{right,bottom,z}},{{right,top,z}}}};
    for(unsigned at=0;at<4;++at) { result.vertices[at].position=positions[at]; result.vertices[at].normal={{0,0,1}}; result.vertices[at].weight=0; }
    result.image=frozen_pbr::texture(texture,{{.32f,.43f,.57f,1}}); return result;
}
static Geometry fixture(float distance=1.f,bool tangent=false)
{
    Geometry result; const float center=tangent?-4.f:0.f;
    result.contact=parameters(distance,center);
    const auto projection=nativeProjection(result.contact.projection);
    const std::array<float,3> direction=tangent?std::array<float,3>{{0,0,1}}:std::array<float,3>{{.70710677f,0,.70710677f}};
    // A strongly off-center source frustum places the visible receiver near
    // eye X=-4. Reconstructed foreground depth can then lie behind its tilted
    // tangent plane despite a valid near ray/depth intersection. NdotL=.7
    // keeps the ordinary normalized forward light decisive without inventing
    // nonunit sunlight or changing any production lighting validator.
    const std::array<float,3> normal=tangent?std::array<float,3>{{-.71414284f,0,.7f}}:direction;
    // Keep the same pixel/world contact scale even for the >32m guard case.
    const float eyeCenter=center,d0=distance+.2f,d1=distance-.05f;
    const float bodyCenter0=center*d0/distance,bodyCenter1=center*d1/distance;
    result.material.push_back(materialRect(result.contact.projection,bodyCenter0-.4f,bodyCenter0+.4f,-.4f,.4f,-d0,4380));
    result.material.push_back(materialRect(result.contact.projection,
        tangent?bodyCenter1-.35f:bodyCenter1-.001f,
        tangent?bodyCenter1:bodyCenter1+.35f,-.35f,tangent?.35f:-.001f,-d1,4381));
    Eye receiver(0); receiver.pose.modelViewProjection=projection;
    for(unsigned joint=0;joint<15;++joint) {
        receiver.state.avatarSkin.palette[joint]={{1,0,0,0}};
        receiver.state.avatarSkin.palette[joint+15]={{0,1,0,0}};
        receiver.state.avatarSkin.palette[joint+30]={{0,0,1,0}};
    }
    rectangle(receiver.vertices,eyeCenter-.23f,eyeCenter+.23f,-.23f,.23f,-distance,normal);
    receiver.state.minimumAlpha=.2f; receiver.state.colorWriteMask=7; receiver.state.depthWrite=true;
    receiver.state.blendEnabled=false; receiver.image=frozen_pbr::texture(4382,{{.72f,.55f,.31f,1}});
    result.invocations[0]={receiver}; result.invocations[1]={receiver};
    if(!tangent) {
        // A real depth-only alpha draw in invocation0 changes the upper strip.
        // Its pixels MUST be visible to the second independent depth snapshot.
        auto later=receiver; later.state.colorWriteMask=0;
        rectangle(later.vertices,bodyCenter1-.001f,bodyCenter1+.35f,.001f,.35f,-d1,normal);
        result.invocations[0].push_back(later);
    }
    for(auto& shadow:result.shadows) {
        shadow=shadow_fixture::parameters(); shadow.sunDirection=direction; shadow.moonDirection=direction;
        shadow.clip={{16,32,64,128}};
        // Every native/GL map comparison is fully lit. A contact contribution
        // cannot be hidden by an already dark directional PCF result.
        for(auto& matrix:shadow.eyeToShadow) matrix={{.01f,0,0,.5f,0,.01f,0,.5f,0,0,.0001f,.05f,0,0,0,1}};
    }
    return result;
}
static ImpostorGenerationSource nativeSource(const Geometry& fixture,
    const std::shared_ptr<const DirectionalShadowSnapshot>& bank,bool contact=true)
{
    auto result=generation(fixture.material,fixture.invocations,true);
    for(unsigned pass=0;pass<2;++pass) {
        auto& post=result.avatarPost[pass]; post.lighting=shadow_fixture::lighting(fixture.shadows[pass]);
        post.directionalShadowPermutation=true; post.shadowCasters=bank; post.shadowParameters=fixture.shadows[pass];
        post.shadowScreenResolution=fixture.linkedScreen; if(contact) post.contact=fixture.contact;
    }
    return result;
}
// Controls alter only a separately linked negative oracle. Positive programs
// execute complete stock alphaF + shadowUtil without source substitution.
enum class ShaderControl { None,Projection,IGN,Tangent,Distance };
struct Oracle:PostOracle
{
    explicit Oracle(ShaderControl control=ShaderControl::None):PostOracle(true)
    {
        if(control==ShaderControl::None) return;
        api.glDeleteProgram(avatarProgram); avatarProgram=api.glCreateProgram();
        const auto macros=prefix()+"#define USE_DIFFUSE_TEX 1\n#define IS_AVATAR_SKIN 1\n#define HAS_SUN_SHADOW 1\n#define SUN_SHADOW 1\n";
        attach(avatarProgram,GL_VERTEX_SHADER,macros+alpha_ssr_test::sourceFile("class1/deferred/alphaV.glsl"));
        attach(avatarProgram,GL_VERTEX_SHADER,macros+alpha_ssr_test::sourceFile("class1/avatar/avatarSkinV.glsl"));
        for(const char* file:{"class1/deferred/globalF.glsl","class1/environment/srgbF.glsl","class1/windlight/atmosphericsVarsF.glsl",
            "class1/windlight/atmosphericsHelpersF.glsl","class1/windlight/gammaF.glsl","class1/windlight/atmosphericsFuncs.glsl",
            "class1/windlight/atmosphericsF.glsl","class1/environment/waterFogF.glsl","class1/deferred/deferredUtil.glsl",
            "class3/deferred/screenSpaceReflUtil.glsl","class3/deferred/reflectionProbeF.glsl","class2/deferred/alphaF.glsl"})
            attach(avatarProgram,GL_FRAGMENT_SHADER,macros+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile(file));
        auto shader=alpha_ssr_test::sourceFile("class1/deferred/shadowUtil.glsl");
        const auto replace=[&](const std::string& from,const std::string& to) {
            const auto at=shader.find(from); require(at!=std::string::npos,"negative-only contact oracle locates exact current stock algorithm expression");
            shader.replace(at,from.size(),to);
        };
        if(control==ShaderControl::Projection) {
            replace("vec4 clip = projection_matrix * vec4(ray_pos, 1.0);","vec4 clip = impostorWrongProjection * vec4(ray_pos, 1.0);");
            replace("projection_matrix[2][2]","impostorWrongProjection[2][2]");
            replace("projection_matrix[3][2]","impostorWrongProjection[3][2]");
            shader="uniform mat4 impostorWrongProjection;\n"+shader;
        } else if(control==ShaderControl::IGN)
            replace("dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))","dot(gl_FragCoord.xy + vec2(7.0,11.0), vec2(0.06711056, 0.00583715))");
        else if(control==ShaderControl::Tangent)
            replace("dot(scene_geom.xyz - pos, norm) > 0.006","true");
        else {
            replace("-pos.z < 32.0","-pos.z < 64.0");
            replace("clamp((32.0 - (-pos.z)) * 0.12, 0.0, 1.0)","1.0");
        }
        attach(avatarProgram,GL_FRAGMENT_SHADER,macros+"#define FRAGMENT_SHADER 1\n"+shader);
        outputLocation(avatarProgram,0,"frag_color"); api.glLinkProgram(avatarProgram); GLint linked=0;
        api.glGetProgramiv(avatarProgram,GL_LINK_STATUS,&linked);
        if(!linked) { char log[16384]={}; api.glGetProgramInfoLog(avatarProgram,sizeof(log),nullptr,log); std::cerr<<log; }
        require(linked!=0,"separate explicit negative contact oracle links complete actual source without affecting positive program");
        const auto block=api.glGetUniformBlockIndex(avatarProgram,"ReflectionProbes");
        require(block!=GL_INVALID_INDEX,"negative contact oracle retains actual reflection provider"); api.glUniformBlockBinding(avatarProgram,block,0);
    }
};
struct DepthCopy
{
    PostOracle& post; GLuint image=0,fbo=0;
    explicit DepthCopy(PostOracle& source):post(source)
    {
        glGenTextures(1,&image); glBindTexture(GL_TEXTURE_2D,image);
        glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT24,base::side,base::side,0,GL_DEPTH_COMPONENT,GL_FLOAT,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_MODE,GL_NONE);
        post.api.glGenFramebuffers(1,&fbo); post.api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        post.api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,image,0); glDrawBuffer(GL_NONE); glReadBuffer(GL_NONE);
        require(post.api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"independent read-only GL contact copy has its own uninitialized D24 resource");
    }
    std::array<float,base::side*base::side> copy(base::GlTargets& source)
    {
        const auto expected=source.read().depth;
        post.api.glBindFramebuffer(GL_READ_FRAMEBUFFER,source.fbo); post.api.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fbo);
        gl::entry<PFNGLBLITFRAMEBUFFERPROC>("glBlitFramebuffer")(0,0,base::side,base::side,0,0,base::side,base::side,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
        post.api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); std::array<float,base::side*base::side> bottom{},copied{};
        glReadPixels(0,0,base::side,base::side,GL_DEPTH_COMPONENT,GL_FLOAT,bottom.data());
        for(unsigned y=0;y<base::side;++y) for(unsigned x=0;x<base::side;++x) {
            const auto at=y*base::side+x; copied[at]=bottom[(base::side-1-y)*base::side+x];
            require(std::fabs(copied[at]-expected[at])<=1.f/16777215.f,"actual GL source D24 attachment is copied exactly to distinct contact image before shader samples it");
        }
        post.api.glBindFramebuffer(GL_FRAMEBUFFER,source.fbo); ++depthCopies; return copied;
    }
    void bind()
    {
        post.api.glActiveTexture(GL_TEXTURE12); glBindTexture(GL_TEXTURE_2D,image);
        post.api.glUniform1i(post.api.glGetUniformLocation(post.program,"depthMap"),12);
    }
    ~DepthCopy() { post.api.glDeleteFramebuffers(1,&fbo); glDeleteTextures(1,&image); }
};
enum class DepthControl { Correct,StaleSecond,Foreign };
static base::Image stockGenerate(base::Oracle& deferred,Oracle& post,SourceTargets& target,const Geometry& input,
    bool contact=true,DepthControl depthControl=DepthControl::Correct,const ImpostorContactShadowParameters* overrideParams=nullptr)
{
    // A deliberately irrelevant empty main-view-like D24 is only a GL negative
    // execution control. Neither this nor copied positive GL depth is imported.
    SourceTargets foreign(deferred,false); foreign.bind(); DepthCopy depth(post);
    target.bind(); for(const auto& material:input.material) deferred.draw(material);
    const auto& params=overrideParams?*overrideParams:input.contact;
    post.seed(input.invocations[0][0].state.avatarSkin.palette); shadow_fixture::GlMaps maps(post); TargetApi api;
    std::array<float,base::side*base::side> first{};
    for(unsigned pass=0;pass<2;++pass) {
        if(pass==0 || depthControl!=DepthControl::StaleSecond) {
            auto& from=depthControl==DepthControl::Foreign?foreign:target;
            post.api.glBindFramebuffer(GL_FRAMEBUFFER,from.fbo); const auto copied=depth.copy(from);
            if(pass==0) first=copied;
            else if(depthControl==DepthControl::Correct) for(unsigned at=0;at<copied.size();++at) changedSecondDepthPixels+=copied[at]!=first[at];
        }
        post.api.glBindFramebuffer(GL_FRAMEBUFFER,target.fbo);
        std::array<GLuint,2> cubes{}; post.setup(shadow_fixture::lighting(input.shadows[pass]),alpha::accepted::probe(),nullptr,cubes);
        maps.bind(input.shadows[pass],input.linkedScreen,false);
        post.api.glUniform1i(post.api.glGetUniformLocation(post.program,"rtx_contact_shadows"),contact?1:0); depth.bind();
        post.matrix(post.api.glGetUniformLocation(post.program,"inv_proj"),1,GL_TRUE,params.inverseProjection.data());
        post.matrix(post.api.glGetUniformLocation(post.program,"impostorWrongProjection"),1,GL_TRUE,params.projection.data());
        glFlush(); ImpostorAvatarDrawBufferScope scope;
        require(scope.begin(api)&&scope.readyForDraw(),"contact source post invocation narrows to defined color0 while D24 copy stays separate from writable DSV");
        for(const auto& eye:input.invocations[pass]) {
            (void)post.eyeDraw(eye);
            const auto location=post.api.glGetUniformLocation(post.program,"inv_proj");
            require(location>=0,"complete contact oracle has a genuinely linked active source inverse");
            std::array<float,16> linked{}; post.observation.glGetUniformfv(post.program,location,linked.data());
            for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column)
                require(linked[column*4+row]==params.inverseProjection[row*4+column],
                    "actual eye draw preserves independently supplied linked contact inverse rather than inferring or overwriting it from vertex pose");
        }
        glFlush(); require(scope.end(api),"contact post invocation restores exact optional-four-MRT route"); ++scopeRestores;
        glDeleteTextures(2,cubes.data());
    }
    mask(deferred); const auto result=target.read();
    require(glGetError()==GL_NO_ERROR&&gl::errors==0,"complete contact oracle has no GL feedback/depth-blit/sampler errors"); return result;
}
// The positive numerical oracle above deliberately uses independent depth
// blits. This additional replay executes the exact production DSA helper, so
// real attachment metadata/copy/state behavior cannot hide behind a mock API.
struct ScopeApi:avatar_test::Api
{
#define CONTACT_SCOPE_GL(type,name) type name=gl::entry<type>(#name);
    CONTACT_SCOPE_GL(PFNGLGETNAMEDFRAMEBUFFERATTACHMENTPARAMETERIVPROC,glGetNamedFramebufferAttachmentParameteriv)
    CONTACT_SCOPE_GL(PFNGLCHECKNAMEDFRAMEBUFFERSTATUSPROC,glCheckNamedFramebufferStatus)
    CONTACT_SCOPE_GL(PFNGLCREATETEXTURESPROC,glCreateTextures)
    CONTACT_SCOPE_GL(PFNGLTEXTURESTORAGE2DPROC,glTextureStorage2D)
    CONTACT_SCOPE_GL(PFNGLTEXTUREPARAMETERIPROC,glTextureParameteri)
    CONTACT_SCOPE_GL(PFNGLCOPYIMAGESUBDATAPROC,glCopyImageSubData)
#undef CONTACT_SCOPE_GL
    decltype(&::glBindTexture) glBindTexture=&::glBindTexture;
    decltype(&::glDeleteTextures) glDeleteTextures=&::glDeleteTextures;
};
struct ScopeTargetState
{
    GLint draw=0,read=0,color=0,depth=0;
    std::array<GLint,4> viewport{},routing{};
    bool operator==(const ScopeTargetState& other) const {
        return draw==other.draw&&read==other.read&&color==other.color&&depth==other.depth&&viewport==other.viewport&&routing==other.routing;
    }
};
static ScopeTargetState scopeTargetState(ScopeApi& api)
{
    ScopeTargetState result; glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&result.draw); glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&result.read);
    glGetIntegerv(GL_VIEWPORT,result.viewport.data());
    for(unsigned at=0;at<4;++at) glGetIntegerv(GL_DRAW_BUFFER0+at,&result.routing[at]);
    api.glGetNamedFramebufferAttachmentParameteriv(static_cast<GLuint>(result.draw),GL_COLOR_ATTACHMENT0,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME,&result.color);
    api.glGetNamedFramebufferAttachmentParameteriv(static_cast<GLuint>(result.draw),GL_DEPTH_ATTACHMENT,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME,&result.depth);
    require(glGetError()==GL_NO_ERROR,"production contact replay reads real draw/read framebuffer, attachments, viewport and all MRT routing cleanly"); return result;
}
static GLint depthUnitBinding(ScopeApi& api,GLint unit)
{
    GLint prior=0,result=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&prior); api.glActiveTexture(GL_TEXTURE0+unit);
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&result); api.glActiveTexture(static_cast<GLenum>(prior));
    require(glGetError()==GL_NO_ERROR,"production contact replay observes selected depth binding without changing caller active unit"); return result;
}
static std::array<float,base::side*base::side> textureDepth(ScopeApi& api,GLuint texture)
{
    std::array<float,base::side*base::side> result{};
    api.glGetTextureImage(texture,0,GL_DEPTH_COMPONENT,GL_FLOAT,static_cast<GLsizei>(sizeof(result)),result.data());
    require(glGetError()==GL_NO_ERROR,"test-only DSA observation reads actual independently produced D24 snapshot without changing framebuffer or texture bindings"); return result;
}
static base::Image productionReplay(base::Oracle& deferred,Oracle& post,const Geometry& input,bool unsizedRgba)
{
    SourceTargets target(deferred,true),foreign(deferred,false); foreign.bind();
    // Viewer source storage can be GL_RGBA with actual 8-bit components. Test
    // both accepted spellings against the same separate RGBA8/blit oracle.
    if(unsizedRgba) {
        glBindTexture(GL_TEXTURE_2D,target.colors[0]);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,base::side,base::side,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
    }
    target.bind(); for(const auto& material:input.material) deferred.draw(material);
    ScopeApi api; ImpostorContactDepthScope contactScope; TargetApi drawApi;
    GLint depthFormat=0,colorFormat=0; api.glGetTextureLevelParameteriv(target.depth,0,GL_TEXTURE_INTERNAL_FORMAT,&depthFormat);
    api.glGetTextureLevelParameteriv(target.colors[0],0,GL_TEXTURE_INTERNAL_FORMAT,&colorFormat);
    require(depthFormat==GL_DEPTH_COMPONENT24&&(colorFormat==GL_RGBA8||colorFormat==GL_RGBA),"production replay owns actual D24 and sized/unsized RGBA source storage");
    for(const GLenum channel:{GL_TEXTURE_RED_SIZE,GL_TEXTURE_GREEN_SIZE,GL_TEXTURE_BLUE_SIZE,GL_TEXTURE_ALPHA_SIZE}) {
        GLint bits=0; api.glGetTextureLevelParameteriv(target.colors[0],0,channel,&bits);
        require(bits==8,"production contact helper is exercised against real 8-bit RGBA component storage");
    }
    post.seed(input.invocations[0][0].state.avatarSkin.palette); shadow_fixture::GlMaps maps(post);
    std::array<float,base::side*base::side> priorSnapshot{}; ImpostorContactDepthProof priorProof;
    constexpr std::uint64_t sourceFrame=4387;
    for(unsigned pass=0;pass<2;++pass) {
        std::array<GLuint,2> cubes{}; post.setup(shadow_fixture::lighting(input.shadows[pass]),alpha::accepted::probe(),nullptr,cubes);
        maps.bind(input.shadows[pass],input.linkedScreen,false);
        post.api.glUniform1i(post.api.glGetUniformLocation(post.program,"rtx_contact_shadows"),1);
        post.matrix(post.api.glGetUniformLocation(post.program,"inv_proj"),1,GL_TRUE,input.contact.inverseProjection.data());
        post.api.glUniform1i(post.api.glGetUniformLocation(post.program,"depthMap"),12);
        api.glActiveTexture(GL_TEXTURE12); glBindTexture(GL_TEXTURE_2D,foreign.depth);
        gl::entry<PFNGLBINDSAMPLERPROC>("glBindSampler")(12,0);
        // Distinct read FBO proves DSA copies source attachment metadata from
        // the actual DRAW framebuffer rather than an accidental read binding.
        post.api.glBindFramebuffer(GL_READ_FRAMEBUFFER,foreign.fbo); api.glActiveTexture(GL_TEXTURE5);
        glFlush(); ImpostorAvatarDrawBufferScope route;
        require(route.begin(drawApi)&&route.readyForDraw(),"production replay narrows actual post-eye MRT routing before contact scope");
        const auto before=scopeTargetState(api); const auto sourceDepth=textureDepth(api,target.depth);
        const auto priorBinding=depthUnitBinding(api,12); GLint active=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
        require(active==GL_TEXTURE5&&priorBinding==static_cast<GLint>(foreign.depth),"real contact scope starts from explicit unrelated prior depth binding and non-depth active unit");
        const bool began=contactScope.begin(api,post.program,sourceFrame,pass);
        if(!began) std::cerr<<"Production GL contact begin: "<<contactScope.diagnostic()<<std::endl;
        require(began&&contactScope.readyForDraw(),"exact production DSA contact begin admits real linked shader, framebuffer and source D24");
        const auto proof=contactScope.proof();
        require(proof.valid()&&proof.frame==sourceFrame&&proof.pass==pass&&proof.program==post.program&&
            proof.sourceFramebuffer==target.fbo&&proof.sourceDepth==target.depth&&proof.snapshotDepth!=target.depth&&
            proof.width==base::side&&proof.height==base::side&&proof.epoch>priorProof.epoch,
            "production contact proof identifies current frame/program/physical pass and fresh monotonically owned snapshot epoch");
        if(pass) require(proof.snapshotDepth==priorProof.snapshotDepth,"same-size production helper reuses its private image allocation but advances copied content epoch");
        const auto copied=textureDepth(api,proof.snapshotDepth);
        for(unsigned at=0;at<copied.size();++at) {
            require(std::fabs(copied[at]-sourceDepth[at])<=1.f/16777215.f,"production CopyImageSubData snapshot matches current source geometry D24 at every pixel");
            ++productionScopeDepthPixels;
            if(pass) productionScopeSecondDepthPixels+=copied[at]!=priorSnapshot[at];
        }
        GLint copyFormat=0; api.glGetTextureLevelParameteriv(proof.snapshotDepth,0,GL_TEXTURE_INTERNAL_FORMAT,&copyFormat);
        GLint afterBeginActive=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&afterBeginActive);
        require(copyFormat==GL_DEPTH_COMPONENT24&&afterBeginActive==active&&scopeTargetState(api)==before&&
            depthUnitBinding(api,12)==static_cast<GLint>(proof.snapshotDepth),
            "production contact begin changes only selected sampler image, preserving actual FBO, read FBO, attachments, viewport, routing and active unit");
        for(const auto& eye:input.invocations[pass]) (void)post.eyeDraw(eye);
        GLint beforeEndActive=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&beforeEndActive);
        const bool ended=contactScope.end(api);
        if(!ended) std::cerr<<"Production GL contact end: "<<contactScope.diagnostic()<<std::endl;
        GLint afterEndActive=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&afterEndActive);
        require(ended&&!contactScope.active()&&!contactScope.readyForDraw()&&!contactScope.proof().valid()&&
            afterEndActive==beforeEndActive&&depthUnitBinding(api,12)==priorBinding&&scopeTargetState(api)==before,
            "exact production contact end restores prior depth-unit image and preserves final caller active unit and full source target state");
        require(route.end(drawApi),"production contact replay restores independent source MRT route after each actual eye invocation");
        priorProof=proof; priorSnapshot=copied; ++productionScopeEpochs; glDeleteTextures(2,cubes.data());
    }
    require(contactScope.release(api)&&!glIsTexture(priorProof.snapshotDepth),"real production contact release deletes only retired private image after both scopes restored");
    mask(deferred); post.api.glBindFramebuffer(GL_READ_FRAMEBUFFER,target.fbo); const auto result=target.read();
    ++productionScopeReplays; return result;
}
static void productionScopeParity(base::Oracle& deferred,Oracle& post,const Geometry& input)
{
    SourceTargets target(deferred,true); const auto independent=stockGenerate(deferred,post,target,input);
    for(bool unsizedRgba:{false,true}) {
        const auto actual=productionReplay(deferred,post,input,unsizedRgba);
        base::compareAtlas(actual,independent,unsizedRgba?"actual production GL DSA contact source with unsized eight-bit RGBA matches independent depth-blit oracle":
            "actual production GL DSA contact source with RGBA8 matches independent depth-blit oracle");
    }
    require(productionScopeReplays==2&&productionScopeEpochs==4&&productionScopeDepthPixels==4*base::side*base::side&&productionScopeSecondDepthPixels>0,
        "actual production GL helper executes both passes in sized/unsized source modes and updates private depth after first-eye writes");
}
static base::Produced pair(base::Oracle& deferred,Oracle& post,ID3D12Device* device,ID3D12CommandQueue* queue,
    const Geometry& geometry,const std::shared_ptr<const DirectionalShadowSnapshot>& bank,bool enabled,const char* label)
{
    SourceTargets target(deferred,true); const auto expected=stockGenerate(deferred,post,target,geometry,enabled);
    auto source=nativeSource(geometry,bank,enabled);
    if(!source.valid()) {
        std::cerr<<"Contact fixture invalid source body="<<source.avatar.ready()<<" bodyView="<<source.view.valid(source.avatar.draws().size())
            <<" census="<<source.census.valid()<<" contactPacket="<<geometry.contact.valid({base::side,base::side})<<std::endl;
        for(unsigned pass=0;pass<2;++pass) { const auto& input=source.avatarPost[pass];
            std::cerr<<" contact pass="<<pass<<" light="<<input.lighting.valid()<<" shadow="<<input.shadowParameters.valid()
                <<" packet="<<input.contact.valid({base::side,base::side})<<" avatar="<<input.avatar.ready()
                <<" view="<<input.view.valid(input.avatar.states().size())
                <<" full="<<input.valid(source.avatar.identity().frame,source.avatar.identity().epoch,{base::side,base::side})<<std::endl;
        }
    }
    require(source.valid(),"complete contact source retains exact raw GL metadata and only authored native caster/body/eye inputs");
    const auto actual=base::produce(device,queue,std::move(source),true); base::compareAtlas(actual.pixels,expected,label);
    auto draw=base::billboard(actual.image); draw.textureMatrix={{.79f,.13f,0,.1731f,-.07f,.83f,0,.2137f,0,0,1,0,0,0,0,1}};
    base::GlTargets terminal(deferred,false); terminal.bind(); deferred.terminalDraw(draw,target);
    base::compareTerminal(base::consume(device,queue,base::frame({draw}),true),terminal.read(),"contact-bearing native source atlas reaches independent complete stock final billboard");
    ++pairs; return actual;
}
static void unchanged(const base::Image& first,const base::Image& second)
{
    require(first.depth==second.depth,"contact metadata never changes chronological native source D24 writes");
    for(unsigned at=0;at<base::side*base::side;++at)
        require(first.planes[0][at][3]==second.planes[0][at][3]&&first.planes[1][at]==second.planes[1][at]&&first.planes[2][at]==second.planes[2][at],
            "contact visibility modifies only post color RGB; exact coverage/specular/normal planes remain unchanged");
}
static void admission(ID3D12Device* device,ID3D12CommandQueue* queue,const Geometry& fixture,
    const std::shared_ptr<const DirectionalShadowSnapshot>& bank)
{
    const auto original=nativeSource(fixture,bank); NativeImpostorAtlas retry;
    const auto clean=base::accepted::info->GetNumStoredMessages();
    for(unsigned mode=0;mode<8;++mode) {
        auto bad=original;
        if(mode==0) bad.avatarPost[0].contact.inverseProjection[0]*=2;
        else if(mode==1) bad.avatarPost[1].contact.viewport[2]+=1;
        else if(mode==2) bad.avatarPost[0].contact.projection[14]=0;
        else if(mode==3) bad.avatarPost[0].contact.enabled=false;
        else if(mode==4) bad.avatarPost[0].contact.projection[10]=std::numeric_limits<float>::quiet_NaN();
        else if(mode==5) bad.avatarPost[0].directionalShadowPermutation=false;
        else if(mode==6) bad.hasAvatarPost=false;
        else { bad.avatarPost[1].contact.viewport[1]=.5f; }
        require(!bad.valid()&&retry.create(device,queue,bad)==E_INVALIDARG&&!retry.image().valid()&&!retry.readbackCommands()&&
            base::accepted::info->GetNumStoredMessages()==clean,"incomplete/foreign viewport/unpaired contact packet rejects before any native allocation or submission");
        ++preallocationChecks;
    }
    const auto begin=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(retry.create(device,queue,original)),"same atlas owner retries corrected typed contact source after atomic negative admissions");
    base::samplerSpans.emplace_back(begin,base::accepted::info->GetNumStoredMessages());
    const auto bytes=retry.transientContactBytes(); require(bytes>0&&bytes<=2ull*1024*1024,"contact atlas accounts for actual bounded allocation of two separate D24 source snapshots");
    const auto clear=base::accepted::info->GetNumStoredMessages(); require(SUCCEEDED(retry.record()),"same atlas producer records geometry, each independent D24 copy, both eyes and final mask");
    base::clearSpans.emplace_back(clear,base::accepted::info->GetNumStoredMessages());
    Com<ID3D12Fence> gate; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&
        SUCCEEDED(queue->Wait(gate.Get(),1))&&SUCCEEDED(retry.submit()),"true atlas producer fence holds source depth snapshots and both eye receivers together");
    require(retry.ready()==E_PENDING&&!retry.image().valid()&&retry.transientContactBytes()==bytes,
        "pending source contact snapshots cannot retire or publish before authoritative atlas producer fence");
    require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(retry.wait(30000))&&retry.image().valid()&&retry.transientContactBytes()==0,
        "source contact resources retire and refund only after genuine shared native producer fence"); ++heldPairs;
}
static void cases(base::Oracle& deferred,ID3D12Device* device,ID3D12CommandQueue* queue)
{
    Oracle positive; const auto geometry=fixture(); auto bank=shadow_fixture::casters(shadow_fixture::parameters());
    const auto enabled=pair(deferred,positive,device,queue,geometry,bank,true,"actual native source D24-before-each-eye contact shadows match full stock GL oracle");
    const auto disabled=pair(deferred,positive,device,queue,geometry,bank,false,"canonical contact-off preserves original same-list sun-shadow source path");
    productionScopeParity(deferred,positive,geometry);
    contactPixels=differences(enabled.pixels,disabled.pixels); require(contactPixels>0,"contact shadow RGB effect is decisive with fully lit PCF, real nearby source geometry and unchanged original bounds");
    unchanged(enabled.pixels,disabled.pixels);
    SourceTargets target(deferred,true); const auto expected=stockGenerate(deferred,positive,target,geometry);
    stalePixels=differences(expected,stockGenerate(deferred,positive,target,geometry,true,DepthControl::StaleSecond));
    foreignPixels=differences(expected,stockGenerate(deferred,positive,target,geometry,true,DepthControl::Foreign));
    require(stalePixels>0&&foreignPixels>0&&changedSecondDepthPixels>0,"wrong reuse of first eye depth and irrelevant main-view-like depth both change actual source contacts beyond original color bounds");
    // The original .4 homogeneous X displacement reconstructs to only .38m
    // at the .95m occluder, still INSIDE the stock .40m geometric guard. A
    // deliberately distant inverse must cross that actual guard, not merely
    // perturb an otherwise accepted position along the positive tangent.
    auto wrong=geometry.contact; wrong.inverseProjection[3]+=4.f;
    inversePixels=differences(expected,stockGenerate(deferred,positive,target,geometry,true,DepthControl::Correct,&wrong));
    require(inversePixels>0,"wrong independently linked GL inverse changes actual contact geometric guard with fixed geometry and depth");
    Oracle projectionControl(ShaderControl::Projection); wrong=parameters(1,-.35f);
    const auto wrongGL=stockGenerate(deferred,projectionControl,target,geometry,true,DepthControl::Correct,&wrong);
    auto wrongSource=nativeSource(geometry,bank); for(auto& post:wrongSource.avatarPost) post.contact=wrong;
    require(wrongSource.valid(),"consistent but independently wrong linked raw projection/inverse remains observable rather than silently inferred from vertex matrices");
    const auto wrongNative=base::produce(device,queue,std::move(wrongSource),true);
    base::compareAtlas(wrongNative.pixels,wrongGL,"actual supplied off-center raw contact projection/inverse overrides do not change native vertex transforms");
    projectionPixels=differences(enabled.pixels,wrongNative.pixels); require(projectionPixels>0,"wrong contact projection is decisive in independently executed GL and native shader controls");
    Oracle ignControl(ShaderControl::IGN); ignPixels=differences(expected,stockGenerate(deferred,ignControl,target,geometry));
    require(ignPixels>0,"wrong viewport-origin IGN phase changes actual ten-step contact color beyond unchanged RGBA8 tolerance");
    const auto tangentGeometry=fixture(1,true); const auto tangent=pair(deferred,positive,device,queue,tangentGeometry,bank,true,"off-center source geometric tangent-plane guard matches unmodified complete stock shader");
    const auto tangentOff=base::produce(device,queue,nativeSource(tangentGeometry,bank,false),true);
    unchanged(tangent.pixels,tangentOff.pixels);
    Oracle tangentControl(ShaderControl::Tangent);
    const auto tangentExpected=stockGenerate(deferred,positive,target,tangentGeometry);
    tangentPixels=differences(tangentExpected,stockGenerate(deferred,tangentControl,target,tangentGeometry));
    require(tangentPixels>0,"removing only the actual stock tangent guard produces decisive false contacts on independently reconstructed source geometry");
    const auto farGeometry=fixture(33); const auto distantResult=pair(deferred,positive,device,queue,farGeometry,bank,true,"source depth outside 32m contact range preserves exact stock distance guard");
    const auto farOff=base::produce(device,queue,nativeSource(farGeometry,bank,false),true);
    require(differences(distantResult.pixels,farOff.pixels)==0,"native source beyond 32m has no contact color modulation even with close occluder in a zoomed source viewport");
    Oracle farControl(ShaderControl::Distance); const auto farExpected=stockGenerate(deferred,positive,target,farGeometry);
    distancePixels=differences(farExpected,stockGenerate(deferred,farControl,target,farGeometry));
    require(distancePixels>0,"removing only distance guard/fade reveals decisive potential contacts, proving far fixture is not trivially unoccluded");
    admission(device,queue,geometry,bank);
    auto sole=[&]() { auto source=nativeSource(geometry,bank); auto generated=base::produce(device,queue,std::move(source),true);
        return base::frame({base::billboard(generated.image)}); }();
    SourceTargets reference(deferred,true); (void)stockGenerate(deferred,positive,reference,geometry);
    auto draw=sole.draws[0]; base::GlTargets terminal(deferred,false); terminal.bind(); deferred.terminalDraw(draw,reference);
    draw={}; bank.reset();
    base::compareTerminal(base::consume(device,queue,std::move(sole),true),terminal.read(),"sole final consumer retains contact-bearing atlas after all source/post/depth producer callers expire"); ++heldPairs;
    std::cout<<"[PASS] Impostor contact GPU atlasPairs="<<pairs<<" contactPixels="<<contactPixels<<" staleFirstDepth="<<stalePixels
        <<" foreignMainDepth="<<foreignPixels<<" wrongProjection="<<projectionPixels<<" wrongInverse="<<inversePixels<<" wrongIGN="<<ignPixels
        <<" tangentGuard="<<tangentPixels<<" distanceGuard="<<distancePixels<<" actualDepthCopies="<<depthCopies
        <<" changedSecondDepthPixels="<<changedSecondDepthPixels<<" productionGLScopeReplays="<<productionScopeReplays
        <<" productionGLEpochs="<<productionScopeEpochs<<" productionGLDepthPixels="<<productionScopeDepthPixels<<" productionGLSecondDepthPixels="<<productionScopeSecondDepthPixels
        <<" preallocationNegatives="<<preallocationChecks<<" heldProducerAndConsumer="<<heldPairs
        <<" sourceOwnedNativeDepth=1 GLDepthOrAtlasUploadsToNative=0 originalBounds=.0041/.00006 D24Steps=2"<<std::endl;
}
} }
