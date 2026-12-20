// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Modern level-zero source lighting is observed from the actual linked eye
// program. GL rasterizes its own source/terminal; no GL atlas pixels enter D3D.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#pragma push_macro("main")
#undef main
#define main modernSourceUnusedPostMain
#include "firedodo_native_impostor_post_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_gl_impostor_lighting_capture.h"
#include "../firedodo_gl_impostor_probe_capture.h"
#include <type_traits>

namespace impostor_modern_source_test
{
namespace post_test=impostor_post_test;
namespace base=impostor_test;
namespace alpha=avatar_alpha_test;
namespace shadow=post_test::shadow_fixture;
namespace contact=post_test::contact_fixture;
namespace gl=base::gl;
using Pixel=base::Pixel;
using Eyes=post_test::Eyes;
using Matrix=std::array<float,16>;
static unsigned cpuChecks=0,atlasPairs=0,terminalPairs=0,lightingReads=0,probeReads=0;
static unsigned rejectedBoundMetadata=0;
static unsigned omittedPixels=0,identityPixels=0,inversePixels=0,classicPixels=0,contactPixels=0,shadowPixels=0;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
static constexpr std::array<float,9> sourceRotation{{0,0,1, 0,1,0, -1,0,0}};
static constexpr std::array<float,9> identityRotation{{1,0,0, 0,1,0, 0,0,1}};
static constexpr std::array<float,9> inverseRotation{{0,0,-1, 0,1,0, 1,0,0}};

struct ObserverApi
{
#define MODERN_GL(type,name) type name=gl::entry<type>(#name);
    MODERN_GL(PFNGLGETPROGRAMIVPROC,glGetProgramiv)
    MODERN_GL(PFNGLGETACTIVEUNIFORMPROC,glGetActiveUniform)
    MODERN_GL(PFNGLGETUNIFORMINDICESPROC,glGetUniformIndices)
    MODERN_GL(PFNGLGETACTIVEUNIFORMSIVPROC,glGetActiveUniformsiv)
    MODERN_GL(PFNGLGETUNIFORMLOCATIONPROC,glGetUniformLocation)
    MODERN_GL(PFNGLGETUNIFORMIVPROC,glGetUniformiv)
    MODERN_GL(PFNGLGETUNIFORMFVPROC,glGetUniformfv)
    MODERN_GL(PFNGLGETUNIFORMBLOCKINDEXPROC,glGetUniformBlockIndex)
    MODERN_GL(PFNGLGETACTIVEUNIFORMBLOCKIVPROC,glGetActiveUniformBlockiv)
    MODERN_GL(PFNGLGETINTEGERI_VPROC,glGetIntegeri_v)
    MODERN_GL(PFNGLGETINTEGER64I_VPROC,glGetInteger64i_v)
    MODERN_GL(PFNGLGETNAMEDBUFFERPARAMETERIVPROC,glGetNamedBufferParameteriv)
    MODERN_GL(PFNGLGETNAMEDBUFFERSUBDATAPROC,glGetNamedBufferSubData)
    MODERN_GL(PFNGLNAMEDBUFFERSUBDATAPROC,glNamedBufferSubData)
    MODERN_GL(PFNGLACTIVETEXTUREPROC,glActiveTexture)
#undef MODERN_GL
    decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
    decltype(&::glGetError) glGetError=&::glGetError;
};

// The old post suite uses REFMAP_LEVEL3 with one sphere. Link the actual
// level-zero permutation explicitly here, retaining all complete stock files.
struct Oracle:post_test::PostOracle
{
    explicit Oracle(bool shadows):PostOracle(shadows)
    {
        api.glDeleteProgram(avatarProgram); avatarProgram=api.glCreateProgram();
        auto macros=prefix(); const std::string before="#define REFMAP_LEVEL 3\n";
        const auto offset=macros.find(before);
        require(offset!=std::string::npos,"modern source oracle locates actual probe-level permutation prefix");
        macros.replace(offset,before.size(),"#define REFMAP_LEVEL 0\n");
        macros+="#define USE_DIFFUSE_TEX 1\n#define IS_AVATAR_SKIN 1\n";
        if(shadows) macros+="#define HAS_SUN_SHADOW 1\n#define SUN_SHADOW 1\n";
        attach(avatarProgram,GL_VERTEX_SHADER,macros+alpha_ssr_test::sourceFile("class1/deferred/alphaV.glsl"));
        attach(avatarProgram,GL_VERTEX_SHADER,macros+alpha_ssr_test::sourceFile("class1/avatar/avatarSkinV.glsl"));
        for(const char* file:{"class1/deferred/globalF.glsl","class1/environment/srgbF.glsl","class1/windlight/atmosphericsVarsF.glsl",
            "class1/windlight/atmosphericsHelpersF.glsl","class1/windlight/gammaF.glsl","class1/windlight/atmosphericsFuncs.glsl",
            "class1/windlight/atmosphericsF.glsl","class1/environment/waterFogF.glsl","class1/deferred/deferredUtil.glsl",
            "class3/deferred/screenSpaceReflUtil.glsl","class3/deferred/reflectionProbeF.glsl","class2/deferred/alphaF.glsl"})
            attach(avatarProgram,GL_FRAGMENT_SHADER,macros+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile(file));
        if(shadows) attach(avatarProgram,GL_FRAGMENT_SHADER,macros+"#define FRAGMENT_SHADER 1\n"+
            alpha_ssr_test::sourceFile("class1/deferred/shadowUtil.glsl"));
        outputLocation(avatarProgram,0,"frag_color"); api.glLinkProgram(avatarProgram);
        GLint linked=0; api.glGetProgramiv(avatarProgram,GL_LINK_STATUS,&linked);
        if(!linked) { char log[16384]={}; api.glGetProgramInfoLog(avatarProgram,sizeof(log),nullptr,log); std::cerr<<log; }
        require(linked!=0,"complete unchanged modern level-zero eye/source shadow shader links");
        const auto block=api.glGetUniformBlockIndex(avatarProgram,"ReflectionProbes"); GLint bytes=0;
        api.glGetActiveUniformBlockiv(avatarProgram,block,GL_UNIFORM_BLOCK_DATA_SIZE,&bytes);
        require(block!=GL_INVALID_INDEX&&bytes==blockSize,"modern source keeps actual complete default-probe std140 provider layout");
        api.glUniformBlockBinding(avatarProgram,block,0);
    }
};

static TerrainPbrLightingSnapshot probe()
{
    auto result=alpha::accepted::probe(); result.environmentTransform=sourceRotation;
    result.irradianceScale=.87f;
    constexpr std::array<Pixel,6> faces{{{{.08f,.62f,.17f,1}},{{.54f,.07f,.39f,1}},
        {{.31f,.45f,.06f,1}},{{.09f,.18f,.66f,1}},{{.43f,.13f,.08f,1}},{{.06f,.38f,.51f,1}}}};
    WaterProbeMip image; image.width=image.height=2; image.rgba.resize(6*4*4);
    for(unsigned face=0;face<6;++face) for(unsigned pixel=0;pixel<4;++pixel)
        std::copy(faces[face].begin(),faces[face].end(),image.rgba.begin()+(face*4+pixel)*4);
    require(result.irradiance.capture(801,1,4612,1,{std::move(image)})==WaterProbeCheck::Ready&&result.validFor(801),
        "independent authored asymmetric six-face default irradiance and source-camera rotation are owned");
    return result;
}

static ImpostorDefaultProbeBindingExpected expectedProbe(const Oracle& oracle,const TerrainPbrLightingSnapshot& pbr,GLuint texture)
{
    ImpostorDefaultProbeBindingExpected result;
    result.irradianceTexture=texture; result.uniformBuffer=oracle.ubo;
    result.uniformBufferBytes=static_cast<std::uint64_t>(oracle.blockSize);
    result.environmentTransform=pbr.environmentTransform;
    result.sphere={{pbr.defaultProbeCenterEye[0],pbr.defaultProbeCenterEye[1],pbr.defaultProbeCenterEye[2],4096}};
    result.parameters={{pbr.irradianceScale,pbr.radianceScale,1,pbr.defaultProbeCenterEye[2]-4096.f}};
    result.index={{0,-1,0,0}}; result.count=1; return result;
}

static void probeDiagnostic(ObserverApi& observer,GLuint program,const ImpostorDefaultProbeBindingExpected& expected,
    const std::string& diagnostic)
{
    std::cerr<<"Modern source real-binding observer failed: "<<diagnostic<<" program="<<program
        <<" expectedUbo="<<expected.uniformBuffer<<" expectedIrradiance="<<expected.irradianceTexture<<std::endl;
    const auto block=observer.glGetUniformBlockIndex(program,"ReflectionProbes");
    if(block!=GL_INVALID_INDEX) {
        GLint bytes=0,binding=-1,buffer=0,bufferBytes=0; GLint64 start=-1,size=-1;
        observer.glGetActiveUniformBlockiv(program,block,GL_UNIFORM_BLOCK_DATA_SIZE,&bytes);
        observer.glGetActiveUniformBlockiv(program,block,GL_UNIFORM_BLOCK_BINDING,&binding);
        if(binding>=0) {
            observer.glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING,static_cast<GLuint>(binding),&buffer);
            observer.glGetInteger64i_v(GL_UNIFORM_BUFFER_START,static_cast<GLuint>(binding),&start);
            observer.glGetInteger64i_v(GL_UNIFORM_BUFFER_SIZE,static_cast<GLuint>(binding),&size);
        }
        observer.glGetNamedBufferParameteriv(expected.uniformBuffer,GL_BUFFER_SIZE,&bufferBytes);
        std::cerr<<"  block="<<block<<" bytes="<<bytes<<" binding="<<binding<<" boundUbo="<<buffer
            <<" indexedStart="<<start<<" indexedSize="<<size<<" actualBufferBytes="<<bufferBytes<<std::endl;
    }
    const char* names[]={"irradianceProbes","env_mat","refSphere[0]","refParams[0]","refIndex[0]","refmapCount"};
    for(const auto* name:names) {
        GLuint index=GL_INVALID_INDEX; observer.glGetUniformIndices(program,1,&name,&index);
        std::cerr<<"  "<<name<<" index="<<index;
        if(index!=GL_INVALID_INDEX) {
            for(GLenum property:{GL_UNIFORM_TYPE,GL_UNIFORM_SIZE,GL_UNIFORM_BLOCK_INDEX,GL_UNIFORM_OFFSET,GL_UNIFORM_ARRAY_STRIDE}) {
                GLint value=0; observer.glGetActiveUniformsiv(program,1,&index,property,&value); std::cerr<<" "<<property<<"="<<value;
            }
        }
        std::cerr<<std::endl;
    }
    std::cerr<<"  diagnosticQueryError="<<glGetError()<<std::endl;
}

static void cpu()
{
    static_assert(!std::is_aggregate<ImpostorModernSourceNativeInputs>::value,
        "Portable source metadata cannot aggregate-initialize a native GPU capability");
    static_assert(!std::is_constructible<ImpostorModernSourceNativeInputs,ReflectionProbeSourceInputs,
        std::shared_ptr<const ReflectionProbePublishedGeneration>,
        std::shared_ptr<const ReflectionProbeGpuSourceInputs>>::value,
        "Only the actual GPU-side factory can seal native probe ownership");
    static_assert(!std::is_constructible<ImpostorRetiredSourceWitness,std::shared_ptr<const void>,
        const ImpostorGenerationSource*>::value,
        "An arbitrary owner and source pointer cannot fabricate authoritative atlas retirement");
    const ImpostorModernSourceNativeInputs absentNative;
    check(absentNative.empty() && !absentNative.valid() && !absentNative.metadata().ready &&
        !absentNative.gpuInputs() && !absentNative.publication() && !absentNative.revision().valid() &&
        absentNative.retainedCpuBytes()==0,
        "default portable native source binding carries no origin, publication, handles or readiness");
    const auto copiedAbsent=absentNative;
    check(copiedAbsent.empty() && !copiedAbsent.valid() && copiedAbsent.samePublication(absentNative),
        "copying an absent native source binding preserves the existing CPU provider state");
    ImpostorGenerationCapture unarmed;
    check(!unarmed.firstNativeSourceInputs(),
        "source capture cannot expose a first native publication before an actual active physical post pass");
    ReflectionProbeGpuSourceInputs noGpuPair;
    auto unsealedPublication=std::make_shared<ReflectionProbePublishedGeneration>();
    unsealedPublication->identity={1,2,3,4,5,6};unsealedPublication->generation=7;unsealedPublication->completedFence=8;
    ImpostorModernSourceNativeInputs failedNative;
    check(!makeImpostorModernSourceNativeInputs(nullptr,noGpuPair,unsealedPublication,failedNative) &&
        failedNative.empty() && !failedNative.valid(),
        "authored publication IDs cannot seal missing native cubes or device before any GPU creation");
    const auto pbr=probe();
    check(pbr.validFor(801)&&pbr.environmentTransform==sourceRotation&&pbr.irradianceScale==.87f,
        "modern default source assets and non-main source rotation remain valid before device creation");
    check(pbr.irradiance.mips()[0].rgba[0]!=pbr.irradiance.mips()[0].rgba[16]&&
        pbr.irradiance.mips()[0].rgba[0]!=pbr.irradiance.mips()[0].rgba[64],
        "positive default irradiance distinguishes opposite and source-rotation-selected faces");
    ImpostorDefaultProbeBindingExpected signedMetadata;
    signedMetadata.irradianceTexture=1; signedMetadata.uniformBuffer=2;
    signedMetadata.uniformBufferBytes=ImpostorDefaultProbeBindingExpected::bufferBytes;
    signedMetadata.environmentTransform=sourceRotation; signedMetadata.sphere={{0,0,0,4096}};
    signedMetadata.parameters={{.87f,1,1,-4096}}; signedMetadata.index={{0,-1,0,0}};
    check(signedMetadata.valid(),"real default provider signed center-eye-minus-radius metadata remains admissible");
    signedMetadata.parameters[3]=std::numeric_limits<float>::quiet_NaN();
    check(!signedMetadata.valid(),"signed default metadata still rejects a nonfinite center-eye-minus-radius value");
    ImpostorLightingObservation observed;
    check(!observed.valid()&&observed.lighting.preExposure==0,"new generic source observation starts inactive");
    observed.captured=true; observed.lighting=alpha::lighting(false);
    check(observed.valid()&&observed.lighting.classicMode==0,"generic packet admits represented modern source branch");
    observed.lighting.classicMode=2; check(!observed.valid(),"generic observation does not accept arbitrary classic-mode integer");
    auto generated=post_test::generation(post_test::body(),post_test::eyes(),false);
    for(auto& pass:generated.avatarPost) pass.pbr=pbr;
    check(generated.valid(),"whole modern system-avatar source retains independently owned default probes for both physical eyes");
    const ImpostorRetiredSourceWitness noRetirement;
    check(noRetirement.empty() && !noRetirement.matches(generated),
        "a valid CPU source packet alone does not prove a retired GPU atlas");
    const NativeImpostorAtlasImage noImage;
    check(noImage.retiredSourceWitness().empty() && !noImage.retiredSourcePacket(),
        "an empty atlas cannot expose a retired source packet or certificate");
    auto missing=generated; missing.avatarPost[0].hasPbr=false;
    check(!missing.valid(),"modern source cannot omit default probe ownership and substitute ambient fallback");
    missing=generated; missing.avatarPost[0].pbr.probesEnabled=false;
    check(!missing.valid(),"modern source cannot disable probes to certify an unported fallback");
    ImpostorGenerationPostInputs inputs; inputs.lighting=generated.avatarPost[0].lighting;
    check(!inputs.valid(801),"modern post input cannot enter collector without owned probes");
    inputs.hasPbr=true; inputs.pbr=pbr;
    check(inputs.valid(801),"modern collector input owns complete enabled default probe packet");
    check(!absentNative.validFor(801,pbr),
        "existing CPU cube payload does not confer sealed native source capability");
    auto metadataOnly=inputs;metadataOnly.pbr.radiance={};metadataOnly.pbr.irradiance={};
    metadataOnly.nativeInputs=failedNative;
    check(!metadataOnly.valid(801),
        "source matrix and scale metadata with empty CPU banks requires actual sealed native ownership");
    auto missingNativePacket=generated;
    for(auto& pass:missingNativePacket.avatarPost) {
        pass.pbr.radiance={};pass.pbr.irradiance={};pass.nativeInputs=failedNative;
    }
    check(!missingNativePacket.valid(),
        "matching source cameras and two empty native markers cannot certify a source generation");
    inputs.pbr.probesEnabled=false;
    check(!inputs.valid(801),"modern collector rejects disabled-probe fallback before ownership");
    auto wrong=generated; ++wrong.avatarPost[1].pbr.frame;
    check(!wrong.valid(),"one stale physical eye probe packet cannot form a complete source generation");
    wrong=generated; wrong.avatarPost[0].pbr.irradiance={};
    check(!wrong.valid(),"missing owned default irradiance fails source validation before native allocation");
    std::cout<<"[PASS] Modern impostor source CPU="<<cpuChecks<<" nativeDevices=0 GLContexts=0"<<std::endl;
}

struct Case
{
    std::vector<base::Fixture> material;
    Eyes eyes;
    std::array<TerrainLightingParameters,2> lighting;
    std::array<DirectionalShadowParameters,2> shadows;
    std::shared_ptr<const DirectionalShadowSnapshot> casters;
    std::array<float,2> screen{{37,29}};
    ImpostorContactShadowParameters contact;
    bool shadowed=false,contacts=false;
};
static Case fixture(bool shadows=false,bool contacts=false)
{
    Case result; result.shadowed=shadows; result.contacts=contacts;
    if(contacts) {
        const auto geometry=contact::fixture(); result.material=geometry.material; result.eyes=geometry.invocations;
        result.shadows=geometry.shadows; result.screen=geometry.linkedScreen; result.contact=geometry.contact;
    } else {
        result.material=post_test::body(); result.eyes=post_test::eyes();
        for(auto& parameters:result.shadows) parameters=shadow::parameters();
    }
    for(unsigned pass=0;pass<2;++pass) {
        result.lighting[pass]=shadows?shadow::lighting(result.shadows[pass]):alpha::lighting(false);
        result.lighting[pass].classicMode=0;
        if(!shadows) { result.lighting[pass].sunlight={{.17f,.23f,.11f}}; result.lighting[pass].ambient={{.24f,.17f,.31f}}; }
    }
    if(shadows) result.casters=shadow::casters(result.shadows[0]);
    return result;
}

static base::Image stockGenerate(base::Oracle& deferred,Oracle& oracle,post_test::SourceTargets& target,
    Case& selected,ImpostorGenerationSource& native,const TerrainPbrLightingSnapshot& pbr)
{
    contact::DepthCopy depth(oracle);
    // Match the viewer global state: cube-array irradiance filters across face seams.
    glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    require(glIsEnabled(GL_TEXTURE_CUBE_MAP_SEAMLESS)==GL_TRUE,
        "modern stock source retains viewer seamless cube sampling");
    target.bind(); for(const auto& material:selected.material) deferred.draw(material);
    oracle.seed(selected.eyes[0][0].state.avatarSkin.palette);
    std::unique_ptr<shadow::GlMaps> maps;
    if(selected.shadowed) maps=std::make_unique<shadow::GlMaps>(oracle);
    ObserverApi observer; post_test::TargetApi drawApi;
    native=post_test::generation(selected.material,selected.eyes,false);
    for(unsigned pass=0;pass<2;++pass) {
        if(selected.contacts) (void)depth.copy(target);
        oracle.api.glBindFramebuffer(GL_FRAMEBUFFER,target.fbo);
        std::array<GLuint,2> cubes{}; oracle.setup(selected.lighting[pass],pbr,nullptr,cubes);
        // The older shared fixture uses -100 in this unused level-zero slot.
        // Author the actual provider's signed center-eye.z-minus-radius value
        // without changing a stock shader or the independently owned faces.
        const auto expected=expectedProbe(oracle,pbr,cubes[1]);
        observer.glNamedBufferSubData(oracle.ubo,ImpostorDefaultProbeBindingExpected::parametersOffset,
            sizeof(expected.parameters),expected.parameters.data());
        if(maps) maps->bind(selected.shadows[pass],selected.screen,false);
        if(selected.contacts) {
            oracle.api.glUniform1i(oracle.api.glGetUniformLocation(oracle.program,"rtx_contact_shadows"),1);
            depth.bind(); oracle.matrix(oracle.api.glGetUniformLocation(oracle.program,"inv_proj"),1,GL_TRUE,selected.contact.inverseProjection.data());
        }
        glFlush(); ImpostorAvatarDrawBufferScope route;
        require(route.begin(drawApi)&&route.readyForDraw(),"modern physical eye invocation routes only source diffuse0");
        std::vector<post_test::Eye> captured;
        for(const auto& eye:selected.eyes[pass]) captured.push_back(oracle.eyeDraw(eye));
        ImpostorLightingObservation light; std::string diagnostic;
        // Deliberately different baseline direction/color proves that active
        // source values come from the current shader rather than main state.
        auto inactive=alpha::lighting(true); inactive.sunlight={{.81f,.09f,.61f}};
        require(captureImpostorPostLighting(observer,oracle.program,inactive,light,diagnostic)&&light.valid()&&
            light.lighting.classicMode==0&&light.lighting.sunlight==selected.lighting[pass].sunlight,
            "actual bound modern alpha shader supplies its selected lighting and atmosphere to native source"); ++lightingReads;
        ImpostorClassicLightingObservation legacy;
        require(!captureImpostorClassicPostLighting(observer,oracle.program,inactive,legacy,diagnostic)&&!legacy.valid(),
            "old classic-only observer cannot silently admit the modern probe branch");
        ImpostorDefaultProbeBindingObservation bound;
        oracle.api.glActiveTexture(GL_TEXTURE5);
        const auto probeCaptured=captureImpostorDefaultProbeBindings(observer,oracle.program,expected,bound,diagnostic);
        if(!probeCaptured||!bound.captured||!bound.valid()) probeDiagnostic(observer,oracle.program,expected,diagnostic);
        require(probeCaptured&&bound.captured&&bound.valid(),
            "actual modern source proves bound default irradiance array, exact UBO payload and linked source environment rotation");
        GLint active=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
        require(active==GL_TEXTURE5&&bound.environmentTransform==sourceRotation,
            "real probe observation restores active texture and retains source-camera rotation"); ++probeReads;
        const auto rejectBound=[&](const ImpostorDefaultProbeBindingExpected& wrong,const char* label) {
            auto rejected=bound;
            require(wrong.valid()&&!captureImpostorDefaultProbeBindings(observer,oracle.program,wrong,rejected,diagnostic)&&
                !rejected.captured&&!rejected.valid()&&!diagnostic.empty(),label);
            glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
            require(active==GL_TEXTURE5,"rejected actual default-probe observation restores prior active texture");
            ++rejectedBoundMetadata;
        };
        auto wrongBound=expected; wrongBound.environmentTransform=identityRotation;
        rejectBound(wrongBound,"actual linked source rotation rejects a valid but foreign main-camera expectation");
        wrongBound=expected; wrongBound.irradianceTexture=cubes[0];
        rejectBound(wrongBound,"actual irradiance sampler rejects another existing cube array object");
        wrongBound=expected; wrongBound.parameters[0]=.25f;
        rejectBound(wrongBound,"actual bound UBO rejects otherwise valid stale default irradiance metadata");
        auto& output=native.avatarPost[pass]; output.avatar=alpha::snapshot(captured); output.view=alpha::camera(captured);
        output.lighting=light.lighting; output.hasAtmosphere=true; output.atmosphere=light.atmosphere;
        output.hasPbr=true; output.pbr=pbr;
        output.pbr.environmentTransform=bound.environmentTransform; output.pbr.irradianceScale=bound.parameters[0];
        if(selected.shadowed) {
            output.directionalShadowPermutation=true; output.shadowCasters=selected.casters;
            output.shadowParameters=selected.shadows[pass]; output.shadowScreenResolution=selected.screen;
        }
        if(selected.contacts) output.contact=selected.contact;
        glFlush(); require(route.end(drawApi),"modern eye invocation restores all original source MRT routing");
        glDeleteTextures(2,cubes.data());
    }
    post_test::mask(deferred); require(native.valid(),"observed modern physical packets seal a complete owned native atlas source");
    require(glGetError()==GL_NO_ERROR&&gl::errors==0,"modern bound observer and complete stock source produce no GL errors");
    return target.read();
}

static void terminal(base::Oracle& deferred,ID3D12Device* device,ID3D12CommandQueue* queue,
    const base::Produced& actual,base::GlTargets& atlas)
{
    auto draw=base::billboard(actual.image); draw.textureMatrix={{.79f,.13f,0,.1731f,-.07f,.83f,0,.2137f,0,0,1,0,0,0,0,1}};
    base::GlTargets target(deferred,false); target.bind(); deferred.terminalDraw(draw,atlas);
    base::compareTerminal(base::consume(device,queue,base::frame({draw}),true),target.read(),
        "modern observed native atlas reaches ordinary planar billboard against independent complete stock GL consumer"); ++terminalPairs;
}
static void pair(base::Oracle& deferred,Oracle& oracle,ID3D12Device* device,ID3D12CommandQueue* queue,Case selected)
{
    post_test::SourceTargets target(deferred,true); ImpostorGenerationSource input;
    const auto expected=stockGenerate(deferred,oracle,target,selected,input,probe());
    const auto actual=base::produce(device,queue,input,true);
    base::compareAtlas(actual.pixels,expected,"modern level-zero observed source default irradiance stays within original atlas bounds"); ++atlasPairs;
    terminal(deferred,device,queue,actual,target);
    const auto negative=[&](ImpostorGenerationSource altered,const char* label) {
        require(altered.valid(),"modern negative changes represented lighting only, preserving complete source admission");
        const auto image=base::produce(device,queue,altered,true);
        const auto count=post_test::differences(expected,image.pixels); require(count>0,label); return count;
    };
    auto changed=input; for(auto& pass:changed.avatarPost) pass.pbr.irradianceScale=0;
    omittedPixels+=negative(changed,"omitting default irradiance changes actual source pixels beyond original bounds");
    changed=input; for(auto& pass:changed.avatarPost) pass.pbr.environmentTransform=identityRotation;
    identityPixels+=negative(changed,"substituting ordinary main-camera identity for source env rotation is decisive");
    changed=input; for(auto& pass:changed.avatarPost) pass.pbr.environmentTransform=inverseRotation;
    inversePixels+=negative(changed,"transposing the actual source env rotation selects different asymmetric probe faces");
    changed=input; for(auto& pass:changed.avatarPost) pass.lighting.classicMode=1;
    classicPixels+=negative(changed,"classic atmosphere fallback cannot reproduce observed modern source irradiance");
    if(selected.contacts) {
        changed=input; for(auto& pass:changed.avatarPost) pass.contact={};
        contactPixels+=negative(changed,"modern default irradiance retains decisive actual per-invocation native contact shadows");
    } else if(selected.shadowed) {
        changed=input; for(auto& pass:changed.avatarPost) {
            pass.directionalShadowPermutation=false; pass.shadowCasters.reset(); pass.shadowBankLease={};
            pass.shadowParameters={}; pass.shadowScreenResolution={};
        }
        shadowPixels+=negative(changed,"modern default irradiance retains decisive same-list native directional shadow maps");
    }
}
}

int main(int argc,char** argv)
{
    namespace test=impostor_modern_source_test;
    test::cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
    require(argc==1,"modern source test accepts only --cpu-only");
    Microsoft::WRL::ComPtr<ID3D12Debug> debug;
    require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"modern source native debug layer"); debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<IDXGIFactory6> factory; Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter; Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"modern source hardware DXGI factory");
    for(UINT index=0;factory->EnumAdapterByGpuPreference(index,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++index) {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"modern source adapter identity");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break;
        }
        adapter.Reset();
    }
    require(device!=nullptr,"modern source suite requires real hardware"); Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"modern source complete bounded debug queue");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{}; Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"modern source actual producer/consumer queue");
    mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    spatial_alpha_test::gl_oracle::Context context; impostor_test::Oracle deferred;
    test::Oracle unshadowed(false),shadowed(true);
    test::pair(deferred,unshadowed,device.Get(),queue.Get(),test::fixture());
    test::pair(deferred,shadowed,device.Get(),queue.Get(),test::fixture(true,false));
    test::pair(deferred,shadowed,device.Get(),queue.Get(),test::fixture(true,true));
    impostor_test::validateDebug();
    std::cout<<"[PASS] Native impostor MODERN_SOURCE CPU="<<test::cpuChecks<<" atlasPairs="<<test::atlasPairs
        <<" terminalPairs="<<test::terminalPairs<<" linkedLighting="<<test::lightingReads<<" linkedDefaultProbes="<<test::probeReads
        <<" rejectedBoundMetadata="<<test::rejectedBoundMetadata
        <<" omittedIrradiance="<<test::omittedPixels<<" wrongMainRotation="<<test::identityPixels
        <<" inverseRotation="<<test::inversePixels<<" classicFallback="<<test::classicPixels
        <<" shadows="<<test::shadowPixels<<" contacts="<<test::contactPixels
        <<" probeLevel=0 originalMaterialBounds=.0041/.00006 originalD24Steps=2 GLAtlasUploadsToNative=0"<<std::endl;
    return 0;
}
