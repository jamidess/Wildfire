// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_native_reflection_probe_source_capture.h"
#include "../firedodo_native_reflection_probe_viewer_capture.h"
#include "../firedodo_gl_water_underwater_capture.h"
#include <cstring>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace
{
using namespace firedodo_native;
using Check=ReflectionProbeSourceCheck;
using Pass=ReflectionProbeSourcePass;
unsigned checks=0;
void need(bool value,const char* message)
{
    if(!value) throw std::runtime_error(message);
    ++checks;
}
void ready(Check value,const char* message) { need(value==Check::Ready,message); }

std::array<float,16> identityMatrix()
{ return {{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}}; }
SkyTextureSnapshot asset(SkyTextureRole role)
{
    SkyTextureSnapshot result;
    result.resource=100+static_cast<unsigned>(role); result.revision=7; result.role=role;
    result.mips.push_back({1,1,{255,128,64,255}});
    return result;
}
SkyBodySample body(Id frame)
{
    SkyBodySample result;
    result.frame=frame; result.geometryRevision=7;
    result.geometry.indices={0,2,1,1,2,3}; result.geometry.kind=SkyBodyKind::Sun;
    result.clipGL=result.textureGL=identityMatrix();
    result.current=asset(SkyTextureRole::SunCurrent); result.currentCheck=SkyTextureCheck::Ready;
    result.shaderReady=result.draw=true;
    return result;
}

struct Fixture
{
    ReflectionProbeUpdateIdentity identity{21,22,23,24,25,26};
    ReflectionProbeUpdateConfig config{64,0,true};
    ReflectionProbeSourceCaptureQueue queue;
    bool waterCamera=false;
    ReflectionProbeFaceObservation observation(unsigned index) const
    {
        ReflectionProbeFaceObservation value;
        value.frame=100+index; value.camera=900+index;
        value.face=index%6; value.phase=index<6?ReflectionProbeSourcePhase::Direct:ReflectionProbeSourcePhase::Bounce;
        value.extent=config.sourceExtent(); value.view=value.projection=identityMatrix();
        value.origin={float(index),float(index*3),64.f+float(index)};
        value.nearClip=.1f; value.farClip=512;
        if(waterCamera) {
            value.view[14]=-10.25f;value.projection[10]=-.125f;value.projection[14]=-1.75f;
            value.origin={0,0,10.25f};value.nearClip=2;value.farClip=18;
        }
        value.profile=reflectionProbeSourceProfile(config,value.phase);
        return value;
    }
    void populate(ReflectionProbeSourceScene& scene)
    {
        const auto& observed=scene.observation;
        scene.features.observed=true; scene.features.cubeSnapshot=1;
        scene.features.gbufferFormats={{0x8058,0x8058,0x805b,0x881b,0x81a6}};
        scene.features.sourceHdrFormat=0x881a;
        scene.features.refmapLevel=scene.features.heroProbeCount=scene.features.hasPlanarMirror=0;
        scene.skyPolicy={observed.frame,observed.extent,1,0};
        scene.pbrLighting.frame=observed.frame;
        scene.baseDefaultAmbiance=scene.resetFade=1;
        scene.defaultProbeInfluence.sphere={{0,0,0,4096}};
        scene.defaultProbeInfluence.parameters={{scene.pbrLighting.irradianceScale,scene.pbrLighting.radianceScale,1,-4096}};
        scene.defaultProbeInfluence.index={{0,-1,0,0}};
        scene.pbrLighting.maxProbeLod=float(config.radianceMipLevels()-1);
        ReflectionProbeSourceSkyDomeDraw dome;
        dome.sample.frame=observed.frame; dome.sample.geometryRevision=44;
        dome.sample.modelView=observed.view;dome.sample.projection=observed.projection;
        dome.sample.textures[1]=asset(SkyTextureRole::Rainbow);
        dome.sample.textures[2]=asset(SkyTextureRole::Halo);
        dome.sample.effectiveUniforms=captureSkyUniforms([](const SkyUniformDefinition& definition,
            std::array<float,9>& values) {
            for(unsigned lane=0;lane<skyUniformComponents(definition.type);++lane) values[lane]=1;
            return SkyUniformStatus::Captured;
        });
        SkyGeometrySource geometry;
        geometry.vertices.resize(3); geometry.indices={0,1,2};
        geometry.vertices[1].position[0]=1; geometry.vertices[2].position[1]=1;
        dome.geometry.push_back(geometry); scene.skyDomes.push_back(std::move(dome));
        const GrassIdentity exclusionId{observed.frame,7,88,observed.frame};
        scene.exclusionExtent={320,180}; // independent original mask viewport
        need(scene.exclusion.capture(exclusionId,scene.exclusionExtent,nullptr,0)==GrassCheck::Ready,
            "owned empty original exclusion invocation");
        scene.census.exclusionClearWhite=true;
        for(auto& pass:scene.census.passes) pass={true,true,false,0,0};
        scene.census.pass(Pass::SkyDome).drawn=scene.census.pass(Pass::SkyDome).captured=1;
        scene.census.pass(Pass::Lighting).drawn=scene.census.pass(Pass::Lighting).captured=1;
        if(observed.phase==ReflectionProbeSourcePhase::Direct)
            scene.census.pass(Pass::Clouds)={false,true,true,0,0};
    }
    ReflectionProbeSourceTicket begin(unsigned index,Id generation=1)
    {
        ReflectionProbeSourceTicket ticket;
        const auto result=index ? queue.beginFace(identity.defaultProbe,observation(index),ticket) :
            queue.arm(generation,identity.defaultProbe,observation(index),ticket);
        ready(result,"begin actual default source face");
        auto* scene=queue.scene(ticket); need(scene!=nullptr,"active owned scene builder");
        populate(*scene); return ticket;
    }
};

void appendWater(ReflectionProbeSourceScene& scene,Id revision,bool underwater)
{
    const auto frame=scene.observation.frame;
    std::array<WaterVertex,4> vertices{};
    vertices[0].position={-.5f,-.5f,.25f};vertices[1].position={-.5f,.5f,.25f};
    vertices[2].position={.5f,-.5f,.25f};vertices[3].position={.5f,.5f,.25f};
    for(auto& value:vertices)value.normal={0,0,1};
    const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    auto normal=asset(SkyTextureRole::Environment);normal.format=SkyTextureFormat::LinearRGBA8;
    normal.filter=SkyTextureFilter::Point;normal.u=normal.v=SkyTextureWrap::Repeat;
    WaterDrawSource draw;draw.resource=810;draw.revision=revision;
    draw.vertices=vertices.data();draw.vertexCount=vertices.size();draw.indices=indices.data();draw.indexCount=indices.size();
    WaterParameters parameters;parameters.productionOptics=true;parameters.underwater=underwater;
    parameters.productionLighting=parameters.productionProbeSelection=!underwater;
    parameters.lightDirection={0,0,1};parameters.normalScale={1,1,1};
    parameters.comparisonColorPrecision=WaterColorPrecision::Float16;
    if(underwater) {
        parameters.underwaterFog.captured=true;parameters.underwaterFog.waterPlane={0,0,1,0};
        parameters.underwaterFog.fogColor={.01f,.1f,.15f,0};parameters.underwaterFog.density=.25f;
    }
    ReflectionProbeSourceWaterBatch batch;
    need(batch.snapshot.capture({frame,revision,811,revision},&draw,1,&normal,1,parameters)==WaterCheck::Ready,
        "owned original source water geometry and normal asset");
    std::array<float,16> projection{},modelView{},clip{};
    for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c) {
        projection[r*4+c]=scene.observation.projection[c*4+r];
        modelView[r*4+c]=scene.observation.view[c*4+r];
    }
    for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c)for(unsigned k=0;k<4;++k)
        clip[r*4+c]+=projection[r*4+k]*modelView[k*4+c];
    WaterDrawMatrices matrices;matrices.modelView=modelView;matrices.glModelViewProjection=clip;
    matrices.glClipCaptured=true;matrices.modelViewProjection=clip;
    for(unsigned c=0;c<4;++c)matrices.modelViewProjection[8+c]=.5f*(clip[8+c]+clip[12+c]);
    matrices.normalTransform[0]=matrices.normalTransform[5]=matrices.normalTransform[10]=1;
    batch.view.width=scene.observation.extent.width;batch.view.height=scene.observation.extent.height;
    batch.view.matrices={matrices};
    if(!underwater) {
        auto inverse=identityMatrix();inverse[10]=-8;inverse[11]=-14;
        need(batch.camera.capture(frame,revision,projection,inverse) &&
            batch.camera.matchesProjectionGL(scene.observation.projection) && batch.camera.matchesDraw(modelView,clip),
            "source water camera matches original observed GL projection and draw matrices");
        WaterReflectionPolicy policy;policy.enabled=policy.radianceAvailable=policy.irradianceAvailable=true;
        policy.resolution=64;policy.configuredCapacity=policy.activeMaps=1;policy.maxProbeLod=5;
        WaterAtmosphereParameters atmosphere;
        need(batch.lighting.capture(frame,revision,scene.lighting,policy,&parameters.environmentTransform,&atmosphere)==WaterLightingCheck::Ready,
            "source water owns actual atmospheric scalar metadata");
    }
    scene.water.push_back(std::move(batch));scene.waterCheckpointExtent=scene.exclusionExtent;
    scene.waterCheckpointColorFormat=0x881a;scene.waterCheckpointDepthFormat=0x81a6;
    scene.waterSampling.captured=scene.waterCopySampling.captured=true;scene.waterSampling.depthUnused=underwater;
    scene.census.pass(Pass::Water).drawn=scene.census.pass(Pass::Water).captured=1;
}

void sourceWaterCameras()
{
    Fixture f;f.waterCamera=true;ready(f.queue.reset(f.identity,f.config),"source water camera reset");
    auto ticket=f.begin(0);auto* scene=f.queue.scene(ticket);appendWater(*scene,ticket.serial,false);
    auto& batch=scene->water.front();const auto camera=batch.camera;
    batch.camera={};need(f.queue.seal(ticket)==Check::InvalidScene,"above-water source requires original camera metadata");
    batch.camera=camera;++batch.camera.frame;
    need(f.queue.seal(ticket)==Check::InvalidScene,"source water rejects stale camera frame");
    batch.camera=camera;++batch.camera.revision;
    need(f.queue.seal(ticket)==Check::InvalidScene,"source water rejects stale per-face camera revision");
    auto otherProjection=camera.projection,otherInverse=camera.inverseProjection;
    otherProjection[0]=2;otherInverse[0]=.5f;
    need(batch.camera.capture(camera.frame,camera.revision,otherProjection,otherInverse),"foreign camera pair is independently invertible");
    need(f.queue.seal(ticket)==Check::InvalidScene,"source water rejects a valid camera from another projection");
    batch.camera=camera;const auto originalModelView=batch.view.matrices[0].modelView;
    batch.view.matrices[0].modelView[3]=1;
    need(f.queue.seal(ticket)==Check::InvalidScene,"source water rejects original camera/draw transform mismatch");
    batch.view.matrices[0].modelView=originalModelView;
    ready(f.queue.seal(ticket),"coherent above-water original GL camera packet seals");
    need(f.queue.peek()->water.front().camera.matches(camera.frame,camera.revision),"sealed source camera remains owned");
    f.queue.cancel();ticket=f.begin(0,2);scene=f.queue.scene(ticket);appendWater(*scene,ticket.serial,true);
    need(scene->water.front().camera.empty(),"underwater source keeps unused above-water camera empty");
    scene->water.front().camera=camera;
    need(f.queue.seal(ticket)==Check::InvalidScene,"underwater source rejects mixed above-water camera metadata");
    scene->water.front().camera={};ready(f.queue.seal(ticket),"underwater packet retains original no-camera contract");
}

// Exercise the observer used by the live source collector, not a manually set
// captured bit. This fake has no image, buffer or texture mutation entry point.
struct SourceWaterSamplingApi
{
    static constexpr std::uint32_t program=7;
    std::function<void(std::uint32_t,int*)> glGetIntegerv;
    std::function<void(std::uint32_t,std::uint32_t,int*)> glGetProgramiv;
    std::function<void(std::uint32_t,int,const char* const*,std::uint32_t*)> glGetUniformIndices;
    std::function<void(std::uint32_t,int,const std::uint32_t*,std::uint32_t,int*)> glGetActiveUniformsiv;
    std::function<int(std::uint32_t,const char*)> glGetUniformLocation;
    std::function<void(std::uint32_t,int,int*)> glGetUniformiv;
    std::function<void(std::uint32_t)> glActiveTexture;
    std::function<void(std::uint32_t,std::uint32_t,int*)> glGetTexParameteriv;
    std::function<void(std::uint32_t,std::uint32_t,float*)> glGetTexParameterfv;
    std::function<std::uint32_t()> glGetError;
    std::array<std::uint32_t,3> textures{{101,102,103}};
    std::array<int,3> units{{2,4,6}},types{{0x8b5e,0x8b5e,0x8b5e}},sizes{{1,1,1}};
    int active=0x84c9,compare=0;
    std::uint32_t error=0;
    bool depthQueried=false,mixedColorFilter=false;
    int uniform(const char* name)
    {
        if(std::strcmp(name,"screenTex")==0) return 0;
        if(std::strcmp(name,"depthMap")==0) { depthQueried=true;return 1; }
        return std::strcmp(name,"exclusionTex")==0?2:-1;
    }
    int role()
    {
        for(unsigned n=0;n<units.size();++n) if(active==0x84c0+units[n]) return static_cast<int>(n);
        error=0x502;return 0;
    }
    SourceWaterSamplingApi()
    {
        glGetIntegerv=[this](std::uint32_t field,int* out) {
            switch(field) {
            case 0x84e0:*out=active;break;case 0x8b8d:*out=static_cast<int>(program);break;
            case 0x8b4d:*out=16;break;case 0x8069:*out=static_cast<int>(textures[role()]);break;
            case 0x8919:*out=0;break;default:error=0x502;*out=0;break;
            }
        };
        glGetProgramiv=[this](std::uint32_t p,std::uint32_t field,int* out) {
            if(p!=program || field!=0x8b82) error=0x502;
            *out=1;
        };
        glGetUniformIndices=[this](std::uint32_t p,int count,const char* const* names,std::uint32_t* out) {
            if(p!=program) error=0x502;
            for(int n=0;n<count;++n) { const auto location=uniform(names[n]);
                out[n]=location<0?0xffffffffu:static_cast<std::uint32_t>(location); }
        };
        glGetActiveUniformsiv=[this](std::uint32_t p,int count,const std::uint32_t* indices,
            std::uint32_t field,int* out) {
            if(p!=program) error=0x502;
            for(int n=0;n<count;++n) {
                if(indices[n]>=types.size() || (field!=0x8a37 && field!=0x8a38)) {error=0x502;out[n]=0;}
                else out[n]=field==0x8a37?types[indices[n]]:sizes[indices[n]];
            }
        };
        glGetUniformLocation=[this](std::uint32_t p,const char* name) {
            if(p!=program) error=0x502;
            return uniform(name);
        };
        glGetUniformiv=[this](std::uint32_t p,int location,int* out) {
            if(p!=program || location<0 || location>=static_cast<int>(units.size())) {error=0x502;*out=-1;}
            else *out=units[static_cast<std::size_t>(location)];
        };
        glActiveTexture=[this](std::uint32_t unit) {active=static_cast<int>(unit);};
        glGetTexParameteriv=[this](std::uint32_t target,std::uint32_t field,int* out) {
            if(target!=0x0de1) error=0x502;
            const auto current=role();
            switch(field) {
            case 0x2801:*out=current==1?0x2601:0x2600;break;
            case 0x2800:*out=current==1 || (current==0 && mixedColorFilter)?0x2601:0x2600;break;
            case 0x2802:*out=current==0?0x8370:current==1?0x812f:0x2901;break;
            case 0x2803:*out=current==0?0x2901:current==1?0x812f:0x8370;break;
            case 0x813c:*out=0;break;case 0x884c:*out=compare;break;
            default:error=0x502;*out=0;break;
            }
        };
        glGetTexParameterfv=[this](std::uint32_t target,std::uint32_t field,float* out) {
            if(target!=0x0de1 || field!=0x84fe) error=0x502;
            *out=1.f;
        };
        glGetError=[this]() {const auto value=error;error=0;return value;};
    }
    SourceWaterSamplingApi(const SourceWaterSamplingApi&)=delete;
    SourceWaterSamplingApi& operator=(const SourceWaterSamplingApi&)=delete;
};

void sourceWaterSamplingWitnesses()
{
    Fixture f;f.waterCamera=true;ready(f.queue.reset(f.identity,f.config),"water sampling witness reset");
    auto ticket=f.begin(0);auto* scene=f.queue.scene(ticket);appendWater(*scene,ticket.serial,false);
    scene->waterSampling={};
    need(scene->waterSampling.valid() && !scene->waterSampling.captured,
        "neutral sampler defaults do not prove an actual source observation");
    need(f.queue.seal(ticket)==Check::InvalidScene && f.queue.active() && f.queue.captured()==0,
        "reproduce live nonempty water packet rejection when collector omits sampler witness");
    SourceWaterSamplingApi api;const auto originalActive=api.active;std::string diagnostic;
    need(captureWaterSceneSampling(api,api.program,api.textures,scene->waterSampling,diagnostic) &&
        scene->waterSampling.captured && !scene->waterSampling.depthUnused && scene->waterSampling.valid(),
        "same production observer supplies the complete above-water source sampler witness");
    const auto& samplers=scene->waterSampling.samplers;
    need(samplers[0].filter==WaterSceneFilter::Point && samplers[0].u==WaterSceneAddress::Mirror &&
        samplers[0].v==WaterSceneAddress::Repeat && samplers[1].filter==WaterSceneFilter::Linear &&
        samplers[1].u==WaterSceneAddress::Clamp && samplers[2].u==WaterSceneAddress::Repeat &&
        samplers[2].v==WaterSceneAddress::Mirror && api.depthQueried && api.active==originalActive,
        "distinct actual scene/depth/exclusion sampler roles preserved and original selector restored");
    api.mixedColorFilter=true;
    need(!captureWaterSceneSampling(api,api.program,api.textures,scene->waterSampling,diagnostic) &&
        !scene->waterSampling.captured && api.active==originalActive,
        "mixed min/mag state clears prior witness and restores selector");
    need(f.queue.seal(ticket)==Check::InvalidScene,"rejected observer cannot authorize source sealing");
    api.mixedColorFilter=false;api.compare=0x884e;
    need(!captureWaterSceneSampling(api,api.program,api.textures,scene->waterSampling,diagnostic) &&
        !scene->waterSampling.captured,"comparison sampler cannot stand in for original scalar scene sampling");
    api.compare=0;
    need(captureWaterSceneSampling(api,api.program,api.textures,scene->waterSampling,diagnostic),
        "valid original sampler observation can be recaptured after rejected state");
    ready(f.queue.seal(ticket),"same source packet seals after actual sampler observation");
    need(f.queue.peek()->waterSampling.samplers[0].u==WaterSceneAddress::Mirror,
        "sealed source owns the observed sampler witness");

    f.queue.cancel();ticket=f.begin(0,2);scene=f.queue.scene(ticket);appendWater(*scene,ticket.serial,true);
    scene->waterSampling={};
    need(f.queue.seal(ticket)==Check::InvalidScene,"underwater source also rejects omitted sampler witness");
    SourceWaterSamplingApi underwater;underwater.textures[1]=0;underwater.types[0]=0x1406;
    const auto underwaterActive=underwater.active;
    need(!captureWaterUnderwaterSceneSampling(underwater,underwater.program,underwater.textures,
        scene->waterSampling,diagnostic) && !scene->waterSampling.captured,
        "non-sampler linked type cannot create an underwater witness");
    underwater.types[0]=0x8b5e;underwater.sizes[2]=2;
    need(!captureWaterUnderwaterSceneSampling(underwater,underwater.program,underwater.textures,
        scene->waterSampling,diagnostic) && !scene->waterSampling.captured,
        "sampler array cannot masquerade as one original underwater exclusion binding");
    underwater.sizes[2]=1;
    need(captureWaterUnderwaterSceneSampling(underwater,underwater.program,underwater.textures,
        scene->waterSampling,diagnostic) && scene->waterSampling.captured && scene->waterSampling.depthUnused &&
        !underwater.depthQueried && underwater.active==underwaterActive && underwater.error==0,
        "underwater production observer owns two actual samplers without querying an inactive depth binding");
    ready(f.queue.seal(ticket),"underwater source seals with independently observed depth-unused witness");
}

void sourceSkyFarClipProjection()
{
    const float sourceNear=.1f,sourceFar=64.f;
    const std::array<float,16> cameraProjection{{1,0,0,0, 0,1,0,0,
        0,0,-(sourceFar+sourceNear)/(sourceFar-sourceNear),-1,
        0,0,-2.f*sourceFar*sourceNear/(sourceFar-sourceNear),0}};
    // Exactly LLGLSquashToFarClip::setProjectionMatrix(layer=0): original
    // column-major float camera, with row Z replaced by .99999f * row W.
    auto skyProjection=cameraProjection;
    for(unsigned column=0;column<4;++column)
        skyProjection[column*4+2]=.99999f*cameraProjection[column*4+3];
    need(reflectionProbeSourceMatrixValid(cameraProjection) &&
        !reflectionProbeSourceMatrixValid(skyProjection),
        "stock far-depth sky projection is singular while its original perspective camera is invertible");
    need(reflectionProbeSourceSkyClipValid(cameraProjection) &&
        reflectionProbeSourceSkyProjectionValid(cameraProjection,cameraProjection),
        "original invertible sky projection remains supported");
    need(reflectionProbeSourceSkyClipValid(skyProjection) &&
        reflectionProbeSourceSkyProjectionValid(skyProjection,cameraProjection),
        "exact original layer-zero far-depth sky projection has a valid forward raster mapping");

    std::array<std::array<float,16>,7> malformed;
    malformed.fill(skyProjection);
    malformed[0][10]=std::nextafter(malformed[0][10],std::numeric_limits<float>::infinity());
    const float otherLayer=.99999f-.0001f;
    for(unsigned column=0;column<4;++column) {
        malformed[1][column*4+2]=otherLayer*skyProjection[column*4+3];
        malformed[2][column*4+2]=malformed[2][column*4+3]=0;
        malformed[3][column*4]=0;
        malformed[4][column*4+1]=malformed[4][column*4];
    }
    malformed[5][0]=std::numeric_limits<float>::quiet_NaN();
    malformed[6][5]=std::numeric_limits<float>::infinity();
    const char* messages[]={"one-ULP incorrect sky depth row is rejected",
        "another squash layer cannot masquerade as original layer zero",
        "zero clip-W row has no valid sky raster mapping",
        "collapsed clip-X row is not a sky projection",
        "dependent clip-X/Y rows do not provide sky raster area",
        "nonfinite NaN sky projection is rejected","nonfinite infinite sky projection is rejected"};
    for(unsigned index=0;index<malformed.size();++index)
        need(!reflectionProbeSourceSkyClipValid(malformed[index]) &&
            !reflectionProbeSourceSkyProjectionValid(malformed[index],cameraProjection),messages[index]);
    auto foreign=skyProjection;foreign[0]=2;
    need(reflectionProbeSourceSkyClipValid(foreign) &&
        !reflectionProbeSourceSkyProjectionValid(foreign,cameraProjection),
        "valid rank-three clip from another camera cannot substitute for the observed dome projection");
    need(!reflectionProbeSourceSkyProjectionValid(skyProjection,skyProjection),
        "sky exception does not permit a singular observed camera");
    const std::array<float,16> bodyModelView{{0,0,-1,0, 0,1,0,0,
        1,0,0,0, 2,-1,-4,1}}; // original affine rotation and translation
    std::array<float,16> bodyClip{};
    for(unsigned column=0;column<4;++column) for(unsigned row=0;row<4;++row)
        for(unsigned k=0;k<4;++k)
            bodyClip[column*4+row]+=skyProjection[k*4+row]*bodyModelView[column*4+k];
    need(reflectionProbeSourceMatrixValid(bodyModelView) && bodyClip!=skyProjection &&
        !reflectionProbeSourceMatrixValid(bodyClip) && reflectionProbeSourceSkyClipValid(bodyClip),
        "actual float sky P times rotated translated model-view retains valid singular body raster clip");
    auto wrongBodyDepth=bodyClip;
    for(unsigned column=0;column<4;++column)
        wrongBodyDepth[column*4+2]=otherLayer*bodyClip[column*4+3];
    need(!reflectionProbeSourceMatrixValid(wrongBodyDepth) &&
        !reflectionProbeSourceSkyClipValid(wrongBodyDepth),
        "wrong transformed body depth remains singular and cannot enter the legacy invertible route");

    Fixture f;ready(f.queue.reset(f.identity,f.config),"stock sky projection source reset");
    auto observed=f.observation(0);observed.projection=skyProjection;
    ReflectionProbeSourceTicket ticket;
    need(f.queue.arm(1,f.identity.defaultProbe,observed,ticket)==Check::InvalidObservation,
        "source observation still rejects a far-squashed projection as its camera");
    observed.projection=cameraProjection;observed.view=skyProjection;
    need(f.queue.arm(1,f.identity.defaultProbe,observed,ticket)==Check::InvalidObservation,
        "source observation still rejects singular camera model-view");
    for(unsigned index=0;index<=6;++index) {
        observed=f.observation(index);observed.projection=cameraProjection;
        const auto result=index?f.queue.beginFace(f.identity.defaultProbe,observed,ticket):
            f.queue.arm(1,f.identity.defaultProbe,observed,ticket);
        ready(result,"begin original camera with separately squashed sky draw");
        auto* scene=f.queue.scene(ticket);need(scene!=nullptr,"far-depth sky source builder");f.populate(*scene);
        auto& dome=scene->skyDomes.front();dome.sample.projection=skyProjection;
        for(auto& vertex:dome.geometry.front().vertices) vertex.position[2]=-2;
        if(index==0) {
            const auto originalModelView=dome.sample.modelView;
            dome.sample.modelView=skyProjection;
            need(f.queue.seal(ticket)==Check::InvalidScene,"sky model-view remains strict despite singular projection admission");
            dome.sample.modelView=originalModelView;
            for(unsigned bad=0;bad<malformed.size();++bad) {
                dome.sample.projection=malformed[bad];
                need(f.queue.seal(ticket)==Check::InvalidScene,messages[bad]);
            }
            dome.sample.projection=foreign;
            need(f.queue.seal(ticket)==Check::InvalidScene,"source sealing rejects a foreign-camera sky squash");
            dome.sample.projection=skyProjection;
            for(auto kind:{SkyBodyKind::Sun,SkyBodyKind::Moon}) {
                auto sample=body(observed.frame);sample.geometry.kind=kind;sample.clipGL=bodyClip;
                sample.current=asset(kind==SkyBodyKind::Sun?SkyTextureRole::SunCurrent:SkyTextureRole::Moon);
                for(unsigned vertex=0;vertex<sample.geometry.vertices.size();++vertex) {
                    sample.geometry.vertices[vertex].position[0]=vertex%2?.5f:-.5f;
                    sample.geometry.vertices[vertex].position[1]=vertex/2?.5f:-.5f;
                    sample.geometry.vertices[vertex].position[2]=-4;
                }
                need(validReflectionProbeSourceBody(sample,observed.frame) && !sample.complete() &&
                    !sample.mainView && !sample.reflection && !sample.hdri,
                    "source sun and moon retain actual cube flags with original far-depth clips");
                sample.clipGL=wrongBodyDepth;
                need(!validReflectionProbeSourceBody(sample,observed.frame),
                    "source sun and moon reject an incorrect transformed far-depth layer");
                for(unsigned bad=0;bad<malformed.size();++bad) {
                    sample.clipGL=malformed[bad];
                    need(!validReflectionProbeSourceBody(sample,observed.frame),messages[bad]);
                }
                sample.clipGL=bodyClip;sample.textureGL=skyProjection;
                need(!validReflectionProbeSourceBody(sample,observed.frame),
                    "body texture transform remains strictly invertible");
                sample.textureGL=identityMatrix();scene->skyBodies.push_back(std::move(sample));
                const auto pass=kind==SkyBodyKind::Sun?Pass::Sun:Pass::Moon;
                scene->census.pass(pass).drawn=scene->census.pass(pass).captured=1;
            }
        }
        if(index==6) {
            auto cloud=dome;cloud.sample.parameters.pass=SkyDomePass::Clouds;
            cloud.sample.textures={};cloud.sample.textures[3]=asset(SkyTextureRole::CloudCurrent);
            cloud.sample.textures[4]=asset(SkyTextureRole::CloudNext);scene->skyDomes.push_back(std::move(cloud));
            scene->census.pass(Pass::Clouds).drawn=scene->census.pass(Pass::Clouds).captured=1;
        }
        ready(f.queue.seal(ticket),"original far-depth haze and bounce-cloud source draws seal");
        const auto sealed=f.queue.peek();
        need(sealed && sealed->observation.projection==cameraProjection &&
            sealed->skyDomes.front().sample.projection==skyProjection,
            "sealed packet preserves original camera and singular sky projection separately");
        if(index==0)
            need(sealed->skyBodies.size()==2 && sealed->skyBodies[0].clipGL==bodyClip &&
                sealed->skyBodies[1].clipGL==bodyClip,
                "both sealed body packets preserve their original rotated translated singular clip");
        if(index==6)
            need(sealed->skyDomes.size()==2 && sealed->skyDomes.back().sample.projection==skyProjection,
                "bounce cloud retains original singular far-depth projection");
        need(f.queue.consume(sealed),"far-depth sky packet ownership retires normally");
    }
}

void domainAndNegativeGates()
{
    Fixture f;
    ReflectionProbeSourceTicket ticket;
    need(f.queue.arm(1,f.identity.defaultProbe,f.observation(0),ticket)==Check::InvalidIdentity,
        "unconfigured source cannot arm");
    auto invalid=f.identity; invalid.defaultProbe=0;
    need(f.queue.reset(invalid,f.config)==Check::InvalidIdentity,"identified default only");
    auto config=f.config; config.probeLevel=1;
    need(f.queue.reset(f.identity,config)==Check::Unsupported,"local-dependent source profile rejected");
    ready(f.queue.reset(f.identity,f.config),"source reset");
    need(f.queue.arm(1,999,f.observation(0),ticket)==Check::InvalidIdentity,"other probe cannot arm");
    need(f.queue.arm(1,f.identity.defaultProbe,f.observation(1),ticket)==Check::WrongFace,"cannot start partial direct cube");
    need(f.queue.arm(1,f.identity.defaultProbe,f.observation(6),ticket)==Check::WrongFace,"cannot start at bounce");
    auto observed=f.observation(0); observed.view={};
    need(f.queue.arm(1,f.identity.defaultProbe,observed,ticket)==Check::InvalidObservation,"singular source camera");
    observed=f.observation(0); observed.extent.width/=2;
    need(f.queue.arm(1,f.identity.defaultProbe,observed,ticket)==Check::InvalidObservation,"rescaled source profile rejected");
    ticket=f.begin(0);
    auto* scene=f.queue.scene(ticket);
    need(f.queue.arm(2,f.identity.defaultProbe,f.observation(0),ticket)==Check::Busy,"no implicit competing generation");
    // arm clears the output ticket even on failure; recover no hidden authority.
    need(f.queue.scene(ticket)==nullptr,"failed arm returns no ticket");
    f.queue.cancel(); ticket=f.begin(0,2); scene=f.queue.scene(ticket);
    scene->features.observed=false;
    need(f.queue.seal(ticket)==Check::Unsupported,"unobserved effective source flags");
    scene->features.observed=true; scene->features.cloudShadows=true;
    need(f.queue.seal(ticket)==Check::Unsupported,"active unported source shader branch");
    scene->features.cloudShadows=false; scene->features.gbufferFormats[2]=0x8059;
    need(f.queue.seal(ticket)==Check::Unsupported,"changed normal storage cannot claim native layout");
    scene->features.gbufferFormats[2]=0x805b; scene->features.sourceHdrFormat=0x8058;
    need(f.queue.seal(ticket)==Check::Unsupported,"SDR source cannot masquerade as HDR");
    scene->features.sourceHdrFormat=0x881a; scene->defaultProbeInfluence.parameters[0]=2;
    need(f.queue.seal(ticket)==Check::InvalidScene,"default scalar UBO must match captured lighting");
    scene->defaultProbeInfluence.parameters[0]=scene->pbrLighting.irradianceScale;
    scene->census.exclusionClearWhite=false;
    need(f.queue.seal(ticket)==Check::InvalidCensus,"black exclusion clear is not stock cube source");
    scene->census.exclusionClearWhite=true; scene->census.pass(Pass::Terrain).complete=false;
    need(f.queue.seal(ticket)==Check::InvalidCensus,"missing category completion is not empty geometry");
    scene->census.pass(Pass::Terrain).complete=true; scene->census.pass(Pass::Terrain).drawn=1;
    need(f.queue.seal(ticket)==Check::InvalidCensus,"unowned actual draw rejected");
    scene->census.pass(Pass::Terrain).drawn=0; scene->census.stars=1;
    need(f.queue.seal(ticket)==Check::InvalidCensus,"cube stars rejected");
    scene->census.stars=0; scene->pbrLighting.frame++;
    need(f.queue.seal(ticket)==Check::InvalidScene,"lighting metadata must use actual face frame");
    scene->pbrLighting.frame--;
    scene->observation.origin[0]=999;
    need(f.queue.seal(ticket)==Check::InvalidObservation,"builder cannot change observed camera");
    scene->observation=f.observation(0);
    auto sun=body(scene->observation.frame);
    need(!sun.complete(),"existing main-view body contract still rejects cube flags");
    need(validReflectionProbeSourceBody(sun,sun.frame),"source domain accepts actual cube body flags");
    sun.mainView=true;
    need(!validReflectionProbeSourceBody(sun,sun.frame),"source domain does not fake mainView");
    sun.mainView=false; scene->skyBodies.push_back(sun);
    scene->census.pass(Pass::Sun).drawn=scene->census.pass(Pass::Sun).captured=1;
    ready(f.queue.seal(ticket),"complete owned source seals");
    need(f.queue.captured()==1 && !f.queue.active(),"failed seals never consumed a face");
    need(f.queue.scene(ticket)==nullptr,"sealed ticket loses builder access");
    sun.current->mips[0].bytes[0]=0;
    need(f.queue.peek()->skyBodies[0].current->mips[0].bytes[0]==255,"body assets deeply owned");
}

void boundedBufferAndRetirement()
{
    Fixture f; ready(f.queue.reset(f.identity,f.config),"buffer reset");
    std::shared_ptr<const ReflectionProbeSourceScene> retained;
    for(unsigned index=0;index<12;++index)
    {
        const auto ticket=f.begin(index);
        if(index==1)
        {
            auto* scene=f.queue.scene(ticket); auto previous=scene->skyDomes[0].sample.frame;
            scene->skyDomes[0].sample.frame=previous-1;
            need(f.queue.seal(ticket)==Check::InvalidScene,"stale draw packet rejected");
            scene->skyDomes[0].sample.frame=previous;
        }
        ready(f.queue.seal(ticket),"seal all12 CPU packets without waiting for native irradiance");
        if(!index) retained=f.queue.peek();
    }
    need(f.queue.complete() && f.queue.captured()==12 && f.queue.queued()==12,"strict bounded12 capture");
    need(retained->observation.origin[0]==0 && retained->observation.camera==900,
        "old camera remains independent of later face eyes");
    ReflectionProbeUpdatePolicy notReadyNative;
    need(!f.queue.peekFor(notReadyNative),"CPU packet cannot assert native GPU readiness");
    ReflectionProbeSourceTicket extra;
    need(f.queue.beginFace(f.identity.defaultProbe,f.observation(12),extra)==Check::Limit,"thirteenth face rejected");
    need(!f.queue.finish(1),"cannot finish before all packets consumed");
    auto copied=std::make_shared<const ReflectionProbeSourceScene>(*retained);
    need(!f.queue.consume(copied),"copied metadata cannot substitute for queued owner");
    std::weak_ptr<const ReflectionProbeSourceScene> last;
    for(unsigned index=0;index<12;++index)
    {
        auto packet=f.queue.peek();
        need(packet && packet->observation.face==index%6 && packet->observation.origin[0]==float(index),
            "ordered immutable source packet");
        if(index==6) need(packet->observation.phase==ReflectionProbeSourcePhase::Bounce,
            "bounce packets preserved while native filter may be pending");
        last=packet; need(f.queue.consume(packet),"consume exact pending owner");
    }
    need(last.expired(),"consumed packet storage released");
    need(!f.queue.peek() && f.queue.queued()==0,"queue drained");
    need(f.queue.finish(1) && !f.queue.armed(),"finish only complete consumed generation");
    need(retained->generation==1 && retained->skyDomes[0].geometry.size()==1,
        "external source owner can outlive queue finish");
    need(f.queue.arm(1,f.identity.defaultProbe,f.observation(0),extra)==Check::StaleTicket,
        "generation number consumed after finish");
}

void cancellationAndIdentity()
{
    Fixture f; ready(f.queue.reset(f.identity,f.config),"cancellation reset");
    const auto stale=f.begin(0);
    f.queue.cancel();
    need(f.queue.seal(stale)==Check::StaleTicket && !f.queue.scene(stale),"cancellation revokes callbacks");
    ReflectionProbeSourceTicket ticket;
    need(f.queue.arm(1,f.identity.defaultProbe,f.observation(0),ticket)==Check::StaleTicket,
        "canceled generation cannot be reused");
    const auto current=f.begin(0,2);
    need(f.queue.seal(stale)==Check::StaleTicket && f.queue.active(),"old seal cannot affect replacement capture");
    ready(f.queue.seal(current),"replacement first face");
    auto old=f.queue.peek();
    auto identity=f.identity; ++identity.epoch;
    ready(f.queue.reset(identity,f.config),"provider epoch reset");
    need(!f.queue.armed() && !f.queue.peek() && !f.queue.consume(old),"old generation removed from capture authority");
    need(old->identity.epoch==f.identity.epoch,"external old packet remains immutable");
    ready(f.queue.arm(1,identity.defaultProbe,f.observation(0),ticket),"new epoch may restart generation sequence");
    auto observed=f.observation(1); observed.frame=1;
    need(f.queue.beginFace(identity.defaultProbe,observed,ticket)==Check::Busy,"one active builder at a time");
    f.queue.cancel();
    need(!f.queue.complete() && f.queue.captured()==0 && f.queue.queued()==0,"cancel clears bounded storage");
}

void viewerSinkOwnership()
{
    Fixture fixture; ReflectionProbeViewerCapture sink;
    ready(sink.queue.reset(fixture.identity,fixture.config),"viewer collector independent queue");
    ReflectionProbeSourceTicket ticket;
    ready(sink.queue.arm(1,fixture.identity.defaultProbe,fixture.observation(0),ticket),"viewer collector actual source ticket");
    need(sink.setTicket(ticket) && sink.active(),"viewer sink binds scoped ticket");
    fixture.populate(*sink.scene());
    auto original=sink.scene()->skyDomes.front();
    sink.scene()->skyDomes.clear(); sink.scene()->census.pass(Pass::SkyDome)={};
    need(sink.wantsDome(SkyDomePass::Haze,100),"source haze has independent admission");
    sink.appendDome(original.sample,original.geometry);
    original.sample.textures[1]->mips[0].bytes[0]=0; original.geometry[0].vertices[0].position[0]=7;
    need(sink.scene()->skyDomes[0].sample.textures[1]->mips[0].bytes[0]==255 &&
        sink.scene()->skyDomes[0].geometry[0].vertices[0].position[0]==0,"viewer sink owns geometry and original assets");
    auto sun=body(100);need(sink.wantsBody(SkyBodyKind::Sun,100),"source body uses dedicated admission");
    sink.appendBody(sun);sun.current->mips[0].bytes[0]=0;
    need(!sink.scene()->skyBodies[0].mainView && sink.scene()->skyBodies[0].current->mips[0].bytes[0]==255,
        "body ownership preserves actual cube-domain flags");
    ready(sink.queue.seal(ticket),"viewer-owned scene can seal");
    need(!sink.active() && !sink.scene(),"sealed scope cannot append later main-view draws");
    sink.queue.cancel();
    ready(sink.queue.arm(2,fixture.identity.defaultProbe,fixture.observation(0),ticket),"next viewer source scope");
    need(sink.setTicket(ticket),"new source ticket clears prior staging");
    sink.beginTerrain(99);sink.beginTerrain(100);
    need(sink.failed && !sink.active() && sink.diagnostic=="default-source-unfinished-terrain-pool",
        "unfinished terrain pool cannot silently overwrite ownership");
    sink.fail("later-error");
    need(sink.diagnostic=="default-source-unfinished-terrain-pool","viewer failure retains first cause");
    sink.queue.cancel();need(!sink.queue.scene(ticket),"cancel revokes failed viewer scope");
}
}

int main()
{
    try
    {
        domainAndNegativeGates(); boundedBufferAndRetirement(); cancellationAndIdentity(); viewerSinkOwnership(); sourceWaterCameras(); sourceWaterSamplingWitnesses(); sourceSkyFarClipProjection();
        std::cout<<"[PASS] Native default probe CPU source capture: "<<checks
            <<" controls; actual default/direct0, immutable original draw packets, completed category census,"
              " bounded12 buffering, native-policy readiness separation and stale epoch rejection; no live parity claim\n";
    }
    catch(const std::exception& error)
    { std::cerr<<"[FAIL] Native default probe CPU source capture: "<<error.what()<<'\n'; return 1; }
}
