// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Full stock source alpha/skin/reflection shaders rasterize independent GL
// atlases. Native source probes are owned metadata and authored cube assets;
// no observed GL material, depth, irradiance result or atlas enters D3D.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#pragma push_macro("main")
#undef main
#define main spatialSourceUnusedModernMain
#include "firedodo_native_impostor_modern_source_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_gl_impostor_spatial_probe_capture.h"

namespace impostor_spatial_source_test {
namespace modern=impostor_modern_source_test;
namespace post=impostor_post_test;
namespace base=impostor_test;
namespace alpha=avatar_alpha_test;
namespace ordinary=spatial_alpha_test;
namespace shadow=post::shadow_fixture;
namespace contact=post::contact_fixture;
namespace gl=base::gl;
using Matrix=std::array<float,16>;
using Pixel=base::Pixel;
using Data=ordinary::Data;
using Phases=std::array<Data,2>;
constexpr unsigned side=base::side;
static unsigned cpuChecks=0,atlasPairs=0,terminalPairs=0,depthPairs=0,boundReads=0,lightingReads=0;
static unsigned bindingNegatives=0,admissionNegatives=0,heldPairs=0;
static unsigned omittedComponents=0,rotationComponents=0,remapComponents=0,phaseComponents=0;
static unsigned selectionComponents=0,contactComponents=0,shadowComponents=0,planarDepthPixels=0;
static void check(bool condition,const char* label) { ++cpuChecks; require(condition,label); }
static Matrix identity() { return {{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}}; }

// The old ordinary fixture's Manager is a logical adapter, not the actual UBO.
// Use the complete actual std140 source shape, including inactive hero slots.
struct Manager {
    struct Vec { float mV[4]{}; };
    struct Mat { float mMatrix[4][4]{}; };
    Mat refBox[256]{},heroBox{};
    Vec refSphere[256]{},refParams[256]{},heroSphere{};
    std::int32_t refIndex[256][4]{},refNeighbor[4096]{},refBucket[256][4]{};
    std::int32_t refmapCount=0,heroShape=0,heroMipCount=0,heroProbeCount=0;
    explicit Manager(const Data& data) {
        refmapCount=static_cast<std::int32_t>(data.influences.size());
        for(std::size_t at=0;at<data.influences.size();++at) {
            const auto& influence=data.influences[at];
            std::memcpy(refBox[at].mMatrix,influence.box.data(),sizeof(influence.box));
            std::memcpy(refSphere[at].mV,influence.sphere.data(),sizeof(influence.sphere));
            std::memcpy(refParams[at].mV,influence.parameters.data(),sizeof(influence.parameters));
            std::memcpy(refIndex[at],influence.index.data(),sizeof(influence.index));
            if(influence.index[1]>=0) std::copy(influence.neighbors.begin(),influence.neighbors.end(),
                refNeighbor+static_cast<std::size_t>(influence.index[1])*4);
        }
        for(unsigned at=0;at<256;++at) refBucket[at][0]=data.buckets[at];
    }
};
static_assert(sizeof(Manager)==49248,"actual complete source ReflectionProbes byte size");
static_assert(offsetof(Manager,refSphere)==16448&&offsetof(Manager,refParams)==20544&&
    offsetof(Manager,refIndex)==24656&&offsetof(Manager,refNeighbor)==28752&&
    offsetof(Manager,refBucket)==45136&&offsetof(Manager,refmapCount)==49232,"actual source provider std140 offsets");

enum class Selection { Spheres,Box,Neighbors,Bucket };
static Phases scenario(Selection kind=Selection::Spheres) {
    Phases result;
    for(unsigned phase=0;phase<2;++phase) {
        auto& data=result[phase]; data.environment=modern::sourceRotation; data.faceColor=true;
        data.influences[1].sphere={{-.35f,0,-1.2f,1.05f}};
        data.influences[2].sphere={{.45f,0,-1.2f,1.35f}};
        data.influences[0].parameters[0]=.24f;
        data.influences[1].parameters[0]=phase?.36f:.82f;
        data.influences[2].parameters[0]=phase?1.1f:.61f;
        data.influences[1].parameters[2]=phase?.67f:.9f;
        for(auto& influence:data.influences)
            influence.parameters[3]=influence.sphere[2]-influence.sphere[3];
        if(kind==Selection::Box) {
            auto& box=data.influences[1]; box.index[3]=-1; box.sphere={{0,0,-1,2}};
            constexpr float c=.70710678118f;
            box.box={{c,-c,0,0, c,c,0,0, 0,0,.5f,0, 0,0,.5f,1}};
        } else if(kind==Selection::Neighbors) {
            auto& first=data.influences[1]; first.index[1]=0; first.index[2]=3;
            first.neighbors={2,1,2}; first.parameters[2]=.02f;
        } else if(kind==Selection::Bucket) data.buckets.fill(2);
    }
    return result;
}
static AlphaProbeSnapshot spatial(const Data& data,unsigned level) {
    AlphaProbeSnapshot result;
    require(result.capture(801,1,level,data.volume(),data.irradiance(),data.environment)==AlphaProbeCheck::Ready,
        "owned source volume and sparse original cube identities admit exact active probe level");
    return result;
}
static TerrainPbrLightingSnapshot fallback(const Data& data) {
    auto result=modern::probe(); result.environmentTransform=data.environment;
    result.irradianceScale=data.influences[0].parameters[0];
    result.radianceScale=data.influences[0].parameters[1];
    result.defaultProbeCenterEye={{data.influences[0].sphere[0],data.influences[0].sphere[1],data.influences[0].sphere[2]}};
    auto mips=data.irradiance().cubes()[0].mips;
    require(result.irradiance.capture(801,1,4612,1,std::move(mips))==WaterProbeCheck::Ready&&result.validFor(801),
        "independently owned default fallback matches slot zero of actual spatial source array");
    return result;
}
static post::Eyes distinctEyes() {
    const auto original=post::eyes(); post::Eyes result;
    result[0]={original[0][0]}; result[1]={original[1][1]};
    return result;
}
static ImpostorGenerationSource authored(const Phases& phases,unsigned level,bool contacts=false) {
    const auto selected=contacts?modern::fixture(true,true):modern::fixture();
    auto source=post::generation(selected.material,contacts?selected.eyes:distinctEyes(),false);
    for(unsigned phase=0;phase<2;++phase) {
        auto& input=source.avatarPost[phase]; input.lighting=selected.lighting[phase];
        input.hasPbr=true; input.pbr=fallback(phases[phase]); input.hasSpatialProbes=true; input.spatial=spatial(phases[phase],level);
        if(contacts) {
            input.directionalShadowPermutation=true; input.shadowCasters=selected.casters;
            input.shadowParameters=selected.shadows[phase]; input.shadowScreenResolution=selected.screen; input.contact=selected.contact;
        }
    }
    return source;
}
static void cpu() {
    const auto phases=scenario();
    for(unsigned level:{1u,2u,3u}) {
        const auto source=authored(phases,level);
        check(source.valid(),"modern spatial source owns both independently authored physical post packets at every actual active level");
        check(source.avatarPost[0].spatial.irradiance().cubes()[1].cubeIndex==3&&
            source.avatarPost[0].spatial.irradiance().cubes()[2].cubeIndex==9,
            "source irradiance retains original sparse cube identities rather than assuming dense GL array slots");
    }
    Manager manager(phases[0]); ImpostorSpatialProbeBindingExpected expected; std::string diagnostic;
    check(makeImpostorSpatialProbeBindingExpected(manager,11,12,12,3,phases[0].environment,expected,diagnostic)&&expected.valid(),
        "exact complete source manager builds finite signed metadata and a defined stock selector expectation");
    check(expected.influences.size()==3&&expected.influences[0].parameters[3]==-4096&&
        impostorSpatialProbeDefinedSelector(expected.influences),"bounded three-probe source preserves signed near metadata without trimming selection");
    const auto original=authored(phases,3); auto copy=original;
    const auto hash=copy.avatarPost[0].spatial.irradiance().contentHash();
    auto changed=phases; changed[0].influences.clear();
    check(copy.valid()&&copy.avatarPost[0].spatial.irradiance().contentHash()==hash,
        "source volume/cubes remain deeply owned after independent manager authoring changes");
    for(unsigned mode=0;mode<6;++mode) {
        auto invalid=original;
        if(mode==0) invalid.avatarPost[0].spatial={};
        else if(mode==1) { AlphaProbeSnapshot stale; const auto& d=phases[1];
            require(stale.capture(802,1,3,d.volume(802),d.irradiance(802),d.environment)==AlphaProbeCheck::Ready,"separately valid stale source spatial packet");
            invalid.avatarPost[1].spatial=std::move(stale);
        } else if(mode==2) invalid.avatarPost[0].pbr.environmentTransform=modern::identityRotation;
        else if(mode==3) invalid.avatarPost[0].lighting.classicMode=1;
        else if(mode==4) invalid.avatarPost[0].hasPbr=false;
        else invalid.avatarPost[1].spatial=spatial(phases[1],2);
        check(!invalid.valid()&&original.valid(),"foreign camera/level/lighting/incomplete/stale source spatial admission rejects atomically");
    }
    auto missing=phases[0].irradiance(); auto cubes=missing.cubes(); cubes.pop_back();
    require(missing.capture(801,1,88002,12,std::move(cubes))==WaterIrradianceCheck::Ready,"individually valid sparse array with missing referenced source cube");
    AlphaProbeSnapshot invalid;
    check(invalid.capture(801,1,3,phases[0].volume(),std::move(missing),phases[0].environment)!=AlphaProbeCheck::Ready&&!invalid.ready(),
        "missing selected local cube cannot form a native source spatial packet");
    std::cout<<"[PASS] Spatial impostor source CPU="<<cpuChecks<<" nativeDevices=0 GLContexts=0"<<std::endl;
}

struct Oracle:post::PostOracle {
    unsigned level=0;
    explicit Oracle(unsigned selectedLevel,bool shadows=false):PostOracle(shadows),level(selectedLevel) {
        require(level>=1&&level<=3,"source oracle compiles only actual spatial provider levels");
        api.glDeleteProgram(avatarProgram); avatarProgram=api.glCreateProgram();
        auto macros=prefix(); const std::string before="#define REFMAP_LEVEL 3\n"; const auto at=macros.find(before);
        require(at!=std::string::npos,"full stock source prefix has exact probe-level compile boundary");
        macros.replace(at,before.size(),"#define REFMAP_LEVEL "+std::to_string(level)+"\n");
        macros+="#define USE_DIFFUSE_TEX 1\n#define IS_AVATAR_SKIN 1\n";
        if(shadows) macros+="#define HAS_SUN_SHADOW 1\n#define SUN_SHADOW 1\n";
        attach(avatarProgram,GL_VERTEX_SHADER,macros+alpha_ssr_test::sourceFile("class1/deferred/alphaV.glsl"));
        attach(avatarProgram,GL_VERTEX_SHADER,macros+alpha_ssr_test::sourceFile("class1/avatar/avatarSkinV.glsl"));
        for(const char* file:{"class1/deferred/globalF.glsl","class1/environment/srgbF.glsl","class1/windlight/atmosphericsVarsF.glsl",
            "class1/windlight/atmosphericsHelpersF.glsl","class1/windlight/gammaF.glsl","class1/windlight/atmosphericsFuncs.glsl",
            "class1/windlight/atmosphericsF.glsl","class1/environment/waterFogF.glsl","class1/deferred/deferredUtil.glsl",
            "class3/deferred/screenSpaceReflUtil.glsl","class3/deferred/reflectionProbeF.glsl","class2/deferred/alphaF.glsl"})
            attach(avatarProgram,GL_FRAGMENT_SHADER,macros+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile(file));
        if(shadows) attach(avatarProgram,GL_FRAGMENT_SHADER,macros+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile("class1/deferred/shadowUtil.glsl"));
        outputLocation(avatarProgram,0,"frag_color"); api.glLinkProgram(avatarProgram); GLint linked=0;
        api.glGetProgramiv(avatarProgram,GL_LINK_STATUS,&linked);
        if(!linked) { char log[16384]={}; api.glGetProgramInfoLog(avatarProgram,sizeof(log),nullptr,log); std::cerr<<log; }
        require(linked!=0,"complete unchanged source alpha/skin/local-irradiance/shadow shader links at selected level");
        const auto block=api.glGetUniformBlockIndex(avatarProgram,"ReflectionProbes"); GLint bytes=0;
        api.glGetActiveUniformBlockiv(avatarProgram,block,GL_UNIFORM_BLOCK_DATA_SIZE,&bytes);
        require(block!=GL_INVALID_INDEX&&bytes==static_cast<GLint>(sizeof(Manager)),"actual linked source provider retains exact complete manager byte layout");
        api.glUniformBlockBinding(avatarProgram,block,0);
    }
};

static GLuint bindSpatial(Oracle& oracle,const Data& data) {
    const Manager manager(data);
    oracle.api.glBindBuffer(GL_UNIFORM_BUFFER,oracle.ubo);
    oracle.api.glBufferData(GL_UNIFORM_BUFFER,sizeof(manager),&manager,GL_STATIC_DRAW);
    oracle.api.glBindBufferBase(GL_UNIFORM_BUFFER,0,oracle.ubo);
    const auto assets=data.irradiance(); constexpr unsigned cubeSide=32;
    std::vector<float> pixels(12u*6u*cubeSide*cubeSide*4u,0);
    for(const auto& cube:assets.cubes()) std::copy(cube.mips[0].rgba.begin(),cube.mips[0].rgba.end(),
        pixels.begin()+static_cast<std::size_t>(cube.cubeIndex)*6u*cubeSide*cubeSide*4u);
    GLuint texture=0; glGenTextures(1,&texture); oracle.api.glActiveTexture(GL_TEXTURE4); glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,texture);
    oracle.api.glTexImage3D(GL_TEXTURE_CUBE_MAP_ARRAY,0,GL_RGBA32F,cubeSide,cubeSide,12*6,0,GL_RGBA,GL_FLOAT,pixels.data());
    glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MIN_FILTER,GL_LINEAR); glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MAX_LEVEL,0);
    for(GLenum axis:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_WRAP_R}) glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,axis,GL_CLAMP_TO_EDGE);
    oracle.api.glUniform1i(oracle.api.glGetUniformLocation(oracle.program,"irradianceProbes"),4);
    oracle.api.glUniformMatrix3fv(oracle.api.glGetUniformLocation(oracle.program,"env_mat"),1,GL_TRUE,data.environment.data());
    return texture;
}
static AlphaProbeSnapshot observedSpatial(const ImpostorSpatialProbeBindingObservation& observed,
    const WaterIrradianceArraySnapshot& authoredAssets) {
    std::vector<WaterProbeInfluence> influences;
    for(const auto& input:observed.influences) {
        WaterProbeInfluence influence; influence.box=input.box; influence.sphere=input.sphere;
        influence.parameters=input.parameters; influence.index=input.index; influence.neighbors=input.neighbors;
        if(influence.index[1]==-1) influence.index[2]=0;
        influences.push_back(std::move(influence));
    }
    WaterProbeVolumeSnapshot volume;
    require(volume.capture(801,1,88001,observed.arrayCubes,std::move(influences),observed.buckets)==WaterProbeVolumeCheck::Ready,
        "observed actual source metadata creates owned original-index volume without an image read");
    AlphaProbeSnapshot result;
    require(result.capture(801,1,observed.probeLevel,std::move(volume),authoredAssets,observed.environmentTransform)==AlphaProbeCheck::Ready,
        "actual linked metadata combines only independently authored source irradiance assets");
    return result;
}
static void observeBound(Oracle& oracle,modern::ObserverApi& api,const Data& data,GLuint texture,
    ImpostorSpatialProbeBindingObservation& observed) {
    const Manager manager(data); ImpostorSpatialProbeBindingExpected expected; std::string diagnostic;
    require(makeImpostorSpatialProbeBindingExpected(manager,texture,oracle.ubo,12,oracle.level,data.environment,expected,diagnostic),
        "actual source manager forms bounded exact original-slot metadata expectation");
    oracle.api.glActiveTexture(GL_TEXTURE5);
    const bool captured=captureImpostorSpatialProbeBindings(api,oracle.program,expected,observed,diagnostic);
    if(!captured) std::cerr<<"Spatial source real-binding failure: "<<diagnostic<<" level="<<oracle.level<<std::endl;
    require(captured&&observed.valid(),"actual source linked full spatial UBO/cube/env bindings agree before native replay");
    GLint active=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&active); require(active==GL_TEXTURE5,"spatial source binding observer restores active unit"); ++boundReads;
    const auto reject=[&](ImpostorSpatialProbeBindingExpected wrong,const char* label) {
        auto output=observed;
        require(wrong.valid()&&!captureImpostorSpatialProbeBindings(api,oracle.program,wrong,output,diagnostic)&&
            !output.captured&&!output.valid()&&!diagnostic.empty(),label);
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active); require(active==GL_TEXTURE5,"spatial binding rejection preserves active texture state"); ++bindingNegatives;
    };
    auto wrong=expected; wrong.environmentTransform=modern::identityRotation;
    reject(wrong,"actual source env rotation rejects another valid main-view expectation");
    wrong=expected; wrong.influences[1].parameters[0]*=.5f;
    reject(wrong,"actual full source UBO rejects stale local irradiance metadata");
    wrong=expected; wrong.buckets[7]=wrong.buckets[7]==1?2:1;
    reject(wrong,"actual full source UBO rejects foreign bucket contents even outside current fragments");
}

static base::Image stockGenerate(base::Oracle& deferred,Oracle& oracle,post::SourceTargets& target,
    modern::Case selected,const Phases& phases,ImpostorGenerationSource& native) {
    contact::DepthCopy depth(oracle); target.bind(); glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    require(glIsEnabled(GL_TEXTURE_CUBE_MAP_SEAMLESS)!=0,"actual viewer source globally enables seamless cube filtering");
    for(const auto& material:selected.material) deferred.draw(material);
    oracle.seed(selected.eyes[0][0].state.avatarSkin.palette);
    std::unique_ptr<shadow::GlMaps> maps; if(selected.shadowed) maps=std::make_unique<shadow::GlMaps>(oracle);
    modern::ObserverApi observer; post::TargetApi targets; native=post::generation(selected.material,selected.eyes,false);
    for(unsigned phase=0;phase<2;++phase) {
        if(selected.contacts) (void)depth.copy(target);
        oracle.api.glBindFramebuffer(GL_FRAMEBUFFER,target.fbo);
        const auto pbr=fallback(phases[phase]); std::array<GLuint,2> cubes{};
        oracle.setup(selected.lighting[phase],pbr,nullptr,cubes); glDeleteTextures(1,&cubes[1]); cubes[1]=bindSpatial(oracle,phases[phase]);
        if(maps) maps->bind(selected.shadows[phase],selected.screen,false);
        if(selected.contacts) {
            oracle.api.glUniform1i(oracle.api.glGetUniformLocation(oracle.program,"rtx_contact_shadows"),1);
            depth.bind(); oracle.matrix(oracle.api.glGetUniformLocation(oracle.program,"inv_proj"),1,GL_TRUE,selected.contact.inverseProjection.data());
        }
        glFlush(); ImpostorAvatarDrawBufferScope route;
        require(route.begin(targets)&&route.readyForDraw(),"each spatial post invocation narrows writes to defined source diffuse0");
        std::vector<post::Eye> captured;
        for(const auto& eye:selected.eyes[phase]) captured.push_back(oracle.eyeDraw(eye));
        ImpostorLightingObservation light; std::string diagnostic; auto baseline=alpha::lighting(true); baseline.sunlight={{.81f,.09f,.61f}};
        require(captureImpostorPostLighting(observer,oracle.program,baseline,light,diagnostic)&&light.valid()&&
            light.lighting.classicMode==0&&light.lighting.sunlight==selected.lighting[phase].sunlight,
            "actual current source program provides modern selected sun lighting and atmosphere"); ++lightingReads;
        ImpostorSpatialProbeBindingObservation bound; observeBound(oracle,observer,phases[phase],cubes[1],bound);
        auto& output=native.avatarPost[phase]; output.avatar=alpha::snapshot(captured); output.view=alpha::camera(captured);
        output.lighting=light.lighting; output.hasAtmosphere=true; output.atmosphere=light.atmosphere;
        output.hasPbr=true; output.pbr=pbr; output.pbr.environmentTransform=bound.environmentTransform;
        output.hasSpatialProbes=true; output.spatial=observedSpatial(bound,phases[phase].irradiance());
        if(selected.shadowed) {
            output.directionalShadowPermutation=true; output.shadowCasters=selected.casters;
            output.shadowParameters=selected.shadows[phase]; output.shadowScreenResolution=selected.screen;
        }
        if(selected.contacts) output.contact=selected.contact;
        glFlush(); require(route.end(targets),"spatial post invocation restores source MRT routing"); glDeleteTextures(2,cubes.data());
    }
    post::mask(deferred); require(native.valid(),"independent actual observations seal whole spatial native source");
    require(glGetError()==GL_NO_ERROR&&gl::errors==0,"complete spatial GL source and metadata observers are error-free");
    return target.read();
}

static base::Produced produce(ID3D12Device* device,ID3D12CommandQueue* queue,ImpostorGenerationSource source) {
    NativeImpostorAtlas owner; std::string diagnostic; const auto start=base::accepted::info->GetNumStoredMessages();
    const auto hr=owner.create(device,queue,source,&diagnostic); if(FAILED(hr)) std::cerr<<diagnostic<<std::endl;
    require(SUCCEEDED(hr),"actual spatial atlas owns both source volumes/cubes and native geometry before record");
    base::samplerSpans.emplace_back(start,base::accepted::info->GetNumStoredMessages());
    const auto clear=base::accepted::info->GetNumStoredMessages(); require(SUCCEEDED(owner.record()),"actual spatial source atlas records deferred body, both physical post passes and native mask");
    base::clearSpans.emplace_back(clear,base::accepted::info->GetNumStoredMessages());
    std::array<CloudReadback,3> reads;
    for(unsigned plane=0;plane<3;++plane) {
        auto* resource=owner.output(plane); base::transition(owner.readbackCommands(),resource,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(reads[plane].create(device,resource,side,side))&&SUCCEEDED(reads[plane].record(owner.readbackCommands(),resource)),"source material readback remains observation only");
        base::transition(owner.readbackCommands(),resource,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
    const auto state=owner.depthOutputState(); auto* const nativeDepth=owner.depthOutput();
    if(state!=D3D12_RESOURCE_STATE_COPY_SOURCE) base::transition(owner.readbackCommands(),nativeDepth,state,D3D12_RESOURCE_STATE_COPY_SOURCE);
    base::Depth24Readback depth; depth.record(device,owner.readbackCommands(),nativeDepth);
    if(state!=D3D12_RESOURCE_STATE_COPY_SOURCE) base::transition(owner.readbackCommands(),nativeDepth,D3D12_RESOURCE_STATE_COPY_SOURCE,state);
    Microsoft::WRL::ComPtr<ID3D12Fence> gate;
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1)),"real source queue gate retains spatial upload/metadata ownership");
    const auto camera=source.depthCamera; source={}; require(SUCCEEDED(owner.submit()),"caller source volumes/cube assets expire before source producer retirement");
    require(owner.ready()==E_PENDING&&!owner.image().valid(),"pending source spatial generation cannot publish an atlas lease");
    require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(owner.wait(30000)),"spatial atlas retires only after authoritative producer fence"); ++heldPairs;
    base::Produced result; result.image=owner.image(); require(result.image.valid(),"native spatial atlas publishes one complete retired image");
    if(camera.enabled) require(result.image.depth()==nativeDepth&&result.image.depthCamera().projection==camera.projection,
        "spatial source lease preserves original native D24 allocation and exact source camera");
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) for(unsigned plane=0;plane<3;++plane)
        require(SUCCEEDED(reads[plane].copyRgbaPixel(x,y,result.pixels.planes[plane][y*side+x])),"retired actual source pixels observed independently");
    result.pixels.depth=depth.read(); return result;
}

// Independent depth-feature oracle: original camera matrices are inverted in
// GLSL and source GL D24 is sampled directly. No native transform or depth data.
struct DepthOracle {
    base::Oracle& stock; GLuint program=0;
    explicit DepthOracle(base::Oracle& oracle):stock(oracle) {
        program=stock.api.glCreateProgram(); const auto macros=stock.prefixSimple();
        const std::string vertex=R"(
uniform mat4 sourceProjection,sourceView,mainProjection,mainView;
in vec2 texcoord0; out vec2 sourceUV;
void main(){sourceUV=texcoord0;vec4 p=inverse(sourceProjection)*vec4(texcoord0*2-1,.5,1);p/=p.w;
p=mainProjection*mainView*inverse(sourceView)*p;gl_Position=vec4(p.xy,0,p.w);}
)";
        const std::string fragment=R"(
uniform mat4 sourceProjection,sourceView,mainProjection,mainView;
uniform sampler2D diffuseMap,specularMap,normalMap,sourceDepth;
uniform float minimum_alpha,maskThreshold;
in vec2 sourceUV;out vec4 frag_data[4];
vec4 decodeNormal(vec4 norm);vec4 encodeNormal(vec3 n,float env,float flag);
// Reconstruct this new depth feature's normal footprint from the independent
// GL atlas coverage. Cleared atlas texels have no material normal; retain the
// original hardware interpolation whenever all four contributing texels exist.
vec4 coveredSourceNormal(vec2 uv){
ivec2 extent=textureSize(normalMap,0);vec2 pixel=uv*vec2(extent)-vec2(.5);
ivec2 corner=ivec2(floor(pixel));vec2 remainder=fract(pixel);
vec4 sum=vec4(0);float total=0;bool complete=true;
for(int dy=0;dy!=2;++dy)for(int dx=0;dx!=2;++dx){
ivec2 address=clamp(corner+ivec2(dx,dy),ivec2(0),extent-ivec2(1));
float alpha=texelFetch(diffuseMap,address,0).a,z=texelFetch(sourceDepth,address,0).r;
bool exists=alpha>=minimum_alpha&&!isnan(z)&&!isinf(z)&&z>=0&&z<maskThreshold;
complete=complete&&exists;
if(exists){vec2 axisWeight=mix(vec2(1)-remainder,remainder,vec2(dx,dy));
float weight=axisWeight.x*axisWeight.y;sum+=texelFetch(normalMap,address,0)*weight;total+=weight;}}
if(complete)return texture(normalMap,uv);
if(total>0)return sum/total;
ivec2 nearest=clamp(ivec2(floor(uv*vec2(extent))),ivec2(0),extent-ivec2(1));
return texelFetch(normalMap,nearest,0);}
void main(){vec4 color=texture(diffuseMap,sourceUV);if(color.a<minimum_alpha)discard;
float d=texture(sourceDepth,sourceUV).r;if(d<0||d>=maskThreshold)discard;
vec4 eye=inverse(sourceProjection)*vec4(sourceUV*2-1,d,1);if(eye.w<=0)discard;eye/=eye.w;
vec4 clip=mainProjection*mainView*inverse(sourceView)*eye;if(clip.w<=0||clip.z<0||clip.z>clip.w)discard;
gl_FragDepth=clip.z/clip.w;vec4 materialNormal=coveredSourceNormal(sourceUV);
vec3 n=normalize(mat3(mainView*inverse(sourceView))*decodeNormal(materialNormal).xyz);
frag_data[0]=vec4(color.rgb,0);frag_data[1]=texture(specularMap,sourceUV);
frag_data[2]=encodeNormal(n,materialNormal.z,GBUFFER_FLAG_HAS_ATMOS);frag_data[3]=vec4(0);}
)";
        stock.attach(program,GL_VERTEX_SHADER,macros+vertex);
        stock.attach(program,GL_FRAGMENT_SHADER,macros+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile("class1/deferred/globalF.glsl"));
        stock.attach(program,GL_FRAGMENT_SHADER,macros+fragment); stock.outputLocation(program,0,"frag_data");
        stock.link(program,"independent full-camera GL depth feature retains actual stock normal codec");
    }
    void draw(const ImpostorBillboardDraw& input,const base::GlTargets& atlas,const ImpostorDepthCamera& source) {
        stock.program=program; auto& api=stock.api; api.glUseProgram(program);
        for(const auto& entry:std::array<std::pair<const char*,const Matrix*>,4>{{{"sourceProjection",&source.projection},{"sourceView",&source.view},
            {"mainProjection",&input.depthCamera.projection},{"mainView",&input.depthCamera.view}}})
            stock.matrix(api.glGetUniformLocation(program,entry.first),1,GL_TRUE,entry.second->data());
        stock.f("minimum_alpha",input.state.minimumAlpha); stock.f("maskThreshold",impostorMaskWindowZ);
        for(unsigned plane=0;plane<4;++plane) {
            api.glActiveTexture(GL_TEXTURE0+plane); glBindTexture(GL_TEXTURE_2D,plane==3?atlas.depth:atlas.colors[plane]);
            const auto filter=plane==0||plane==3?GL_NEAREST:GL_LINEAR;
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,filter); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,filter);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_MIRRORED_REPEAT); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_MIRRORED_REPEAT);
            const char* names[]={"diffuseMap","specularMap","normalMap","sourceDepth"}; api.glUniform1i(api.glGetUniformLocation(program,names[plane]),static_cast<GLint>(plane));
        }
        glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_TRUE); glDisable(GL_BLEND); glDisable(GL_CULL_FACE);
        GLuint buffer=0; api.glGenBuffers(1,&buffer); api.glBindVertexArray(stock.vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer);
        api.glBufferData(GL_ARRAY_BUFFER,sizeof(input.vertices),input.vertices.data(),GL_STATIC_DRAW);
        const auto location=stock.attribute(program,"texcoord0"); require(location>=0,"depth feature uses actual canonical source ray UVs");
        stock.enable(location); stock.pointer(location,2,GL_FLOAT,GL_FALSE,sizeof(ImpostorBillboardVertex),reinterpret_cast<const void*>(offsetof(ImpostorBillboardVertex,uv)));
        glDrawArrays(GL_TRIANGLES,0,6); stock.disable(location); api.glDeleteBuffers(1,&buffer);
    }
    ~DepthOracle() { stock.api.glUseProgram(0); stock.api.glDeleteProgram(program); }
};
static void depthFollowThrough(base::Oracle& deferred,ID3D12Device* device,ID3D12CommandQueue* queue,
    const base::Produced& source,const base::GlTargets& atlas) {
    auto draw=base::billboard(source.image); draw.depthCamera=source.image.depthCamera(); draw.depthCamera.frame=901;
    draw.modelViewProjection=impostorDepthMultiply(draw.depthCamera.projection,draw.depthCamera.view); draw.state.cullEnabled=false;
    const auto identityUv=identity(); draw.textureMatrix=identityUv;
    DepthOracle stock(deferred); base::GlTargets target(deferred,false); target.bind(); stock.draw(draw,atlas,source.image.depthCamera());
    const auto expected=target.read(),actual=base::consume(device,queue,base::frame({draw}),true);
    base::compareTerminal(actual,expected,"source spatial irradiance and owned native D24 reach actual depth-preserving consumer"); ++depthPairs;
    auto planar=draw; planar.depthCamera.enabled=false;
    for(auto& vertex:planar.vertices) vertex.position={{vertex.uv[0]*.5f-.25f,vertex.uv[1]*.5f-.25f,-1.f}};
    const auto flat=base::consume(device,queue,base::frame({planar}),true);
    for(unsigned at=0;at<side*side;++at) planarDepthPixels+=std::fabs(flat.depth[at]-actual.depth[at])>.00002f;
    require(planarDepthPixels>0,"source spatial depth follow-through is decisive against stock planar proxy depth");
}

static unsigned negative(ID3D12Device* device,ID3D12CommandQueue* queue,const base::Image& expected,
    ImpostorGenerationSource source,const char* label) {
    require(source.valid(),"spatial control changes only represented source data, never admission or shader tolerance");
    const auto result=produce(device,queue,std::move(source)); const auto count=post::differences(expected,result.pixels);
    require(count>0,label); return count;
}
static void admission(ID3D12Device* device,ID3D12CommandQueue* queue,const ImpostorGenerationSource& source) {
    NativeImpostorAtlas owner; const auto clean=base::accepted::info->GetNumStoredMessages();
    for(unsigned mode=0;mode<4;++mode) {
        auto invalid=source;
        if(mode==0) invalid.avatarPost[0].spatial={};
        else if(mode==1) invalid.avatarPost[1].hasSpatialProbes=false;
        else if(mode==2) invalid.avatarPost[1].pbr.environmentTransform=modern::identityRotation;
        else invalid.avatarPost[1].lighting.classicMode=1;
        require(!invalid.valid()&&owner.create(device,queue,invalid)==E_INVALIDARG&&!owner.image().valid()&&!owner.readbackCommands()&&
            base::accepted::info->GetNumStoredMessages()==clean,"unsupported spatial source refuses before native allocation or command creation"); ++admissionNegatives;
    }
}
static void pair(base::Oracle& deferred,Oracle& oracle,ID3D12Device* device,ID3D12CommandQueue* queue,
    Selection kind,bool contacts=false,bool sun=false) {
    std::cout<<"[CASE] Spatial source level="<<oracle.level<<" selection="<<static_cast<unsigned>(kind)
        <<" sun="<<sun<<" contact="<<contacts<<std::endl;
    const auto phases=scenario(kind); auto selected=contacts?modern::fixture(true,true):modern::fixture(sun,false);
    if(!contacts) selected.eyes=distinctEyes();
    post::SourceTargets target(deferred,true); ImpostorGenerationSource source;
    const auto expected=stockGenerate(deferred,oracle,target,selected,phases,source);
    if(contacts) {
        source.depthCamera.enabled=true; source.depthCamera.frame=801; source.depthCamera.extent={side,side};
        source.depthCamera.projection=contact::nativeProjection(selected.contact.projection); source.depthCamera.view=identity();
    }
    require(source.valid(),"source spatial metadata and optional actual perspective depth camera are mutually consistent");
    const auto actual=produce(device,queue,source);
    base::compareAtlas(actual.pixels,expected,"complete stock active source-probe selection matches actual native sparse irradiance atlas"); ++atlasPairs;
    modern::terminal(deferred,device,queue,actual,target); ++terminalPairs;
    if(contacts) depthFollowThrough(deferred,device,queue,actual,target);
    auto changed=source; for(auto& input:changed.avatarPost) { input.hasSpatialProbes=false; input.spatial={}; }
    omittedComponents+=negative(device,queue,expected,std::move(changed),"default-only fallback loses actual local source irradiance beyond original material bounds");
    changed=source;
    for(unsigned phase=0;phase<2;++phase) {
        auto wrong=phases[phase]; wrong.environment=modern::identityRotation;
        changed.avatarPost[phase].spatial=spatial(wrong,oracle.level); changed.avatarPost[phase].pbr.environmentTransform=wrong.environment;
    }
    rotationComponents+=negative(device,queue,expected,std::move(changed),"substituting main identity for source camera env rotation changes actual local cube samples");
    changed=source;
    for(unsigned phase=0;phase<2;++phase) {
        auto wrong=phases[phase]; std::swap(wrong.influences[1].index[0],wrong.influences[2].index[0]);
        changed.avatarPost[phase].spatial=spatial(wrong,oracle.level);
    }
    remapComponents+=negative(device,queue,expected,std::move(changed),"wrong sparse local cube identity changes actual source irradiance selection");
    if(!contacts) {
        changed=source; changed.avatarPost[1].spatial=source.avatarPost[0].spatial;
        changed.avatarPost[1].pbr=source.avatarPost[0].pbr;
        phaseComponents+=negative(device,queue,expected,std::move(changed),"reusing first physical source probe packet loses independently captured second-phase lighting");
    }
    changed=source;
    for(unsigned phase=0;phase<2;++phase) {
        auto wrong=phases[phase];
        if(kind==Selection::Bucket) wrong.buckets.fill(1);
        else if(kind==Selection::Neighbors) { wrong.influences[1].index[1]=0; wrong.influences[1].index[2]=0; wrong.influences[1].neighbors.clear(); }
        else for(std::size_t at=1;at<wrong.influences.size();++at) {
            wrong.influences[at].sphere[0]+=30;
            if(wrong.influences[at].index[3]<0) wrong.influences[at].box[12]+=30;
        }
        changed.avatarPost[phase].spatial=spatial(wrong,oracle.level);
    }
    selectionComponents+=negative(device,queue,expected,std::move(changed),"source box/sphere/bucket/ordered-neighbor semantics are decisive beyond existing format bounds");
    if(contacts) {
        changed=source; for(auto& input:changed.avatarPost) input.contact={};
        contactComponents+=negative(device,queue,expected,std::move(changed),"native per-invocation contact shadows remain decisive with local source irradiance");
    }
    if(selected.shadowed) {
        changed=source; for(auto& input:changed.avatarPost) {
            input.contact={}; input.directionalShadowPermutation=false; input.shadowCasters.reset(); input.shadowBankLease={};
            input.shadowParameters={}; input.shadowScreenResolution={};
        }
        shadowComponents+=negative(device,queue,expected,std::move(changed),"native sun/contact source shadow branch remains represented with local irradiance");
    }
    admission(device,queue,source);
}
}

int main(int argc,char** argv) {
    namespace test=impostor_spatial_source_test;
    test::cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
    require(argc==1,"spatial source suite accepts only --cpu-only");
    Microsoft::WRL::ComPtr<ID3D12Debug> debug;
    require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"spatial source native debug layer"); debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<IDXGIFactory6> factory; Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter; Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"spatial source DXGI hardware factory");
    for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at) {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"spatial source hardware adapter description");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break;
        }
        adapter.Reset();
    }
    require(device!=nullptr,"spatial source suite requires actual hardware"); Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"spatial source retains full bounded debug evidence");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{}; Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"spatial source producer/consumer queue");
    mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    spatial_alpha_test::gl_oracle::Context context; impostor_test::Oracle deferred;
    test::Oracle level1(1),level2(2),level3(3),shadowed(3,true);
    test::pair(deferred,level1,device.Get(),queue.Get(),test::Selection::Spheres);
    test::pair(deferred,level2,device.Get(),queue.Get(),test::Selection::Spheres);
    test::pair(deferred,shadowed,device.Get(),queue.Get(),test::Selection::Box,false,true);
    test::pair(deferred,level3,device.Get(),queue.Get(),test::Selection::Neighbors);
    test::pair(deferred,level3,device.Get(),queue.Get(),test::Selection::Bucket);
    test::pair(deferred,shadowed,device.Get(),queue.Get(),test::Selection::Spheres,true);
    impostor_test::validateDebug();
    std::cout<<"[PASS] Native impostor SPATIAL_SOURCE CPU="<<test::cpuChecks<<" atlasPairs="<<test::atlasPairs<<" terminalPairs="<<test::terminalPairs
        <<" depthPairs="<<test::depthPairs<<" linkedLighting="<<test::lightingReads<<" linkedSpatial="<<test::boundReads
        <<" bindingNegatives="<<test::bindingNegatives<<" admissionNegatives="<<test::admissionNegatives<<" held="<<test::heldPairs
        <<" omitted="<<test::omittedComponents<<" rotation="<<test::rotationComponents<<" remap="<<test::remapComponents
        <<" phase="<<test::phaseComponents<<" selection="<<test::selectionComponents<<" contacts="<<test::contactComponents
        <<" shadowBranch="<<test::shadowComponents<<" planarDepth="<<test::planarDepthPixels
        <<" originalMaterialBounds=.0041/.00006 originalD24Steps=2 originalD32Bound=.00002 GLAtlasUploadsToNative=0"<<std::endl;
    return 0;
}
