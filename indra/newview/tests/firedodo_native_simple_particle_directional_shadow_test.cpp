// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Reuse the established forward-material inputs and owned HDR/D32 readback.
// The shadow oracle below is independently transcribed from stock shadowUtil.
#define main simpleParticleFixtureMain
#include "firedodo_native_particle_alpha_test.cpp"
#undef main
#include "../firedodo_native_directional_shadow_scene.h"

namespace simple_particle_shadow_test
{
constexpr unsigned mapSize=32;
// Keep all sixteen stock jitter phases away from integer-wrap boundaries.
// GL clip z=.58 gives row phases with denominator29 and none exactlyzero.
constexpr float receiverDepth=.79f;
using M4=std::array<float,16>;
static ID3D12InfoQueue* debugMessages=nullptr;
static std::vector<std::pair<UINT64,UINT64>> pbrSamplerRanges;
static std::vector<std::pair<UINT64,UINT64>> fixtureClearRanges,simpleSamplerRanges,legacySamplerRanges;
struct MapShape { bool enabled=true,horizontal=false; };
using Shapes=std::array<MapShape,4>;
using namespace particle_alpha_test;
static M4 identity() { return {{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}}; }
static DirectionalShadowParameters parameters(float distance=1)
{
    DirectionalShadowParameters p; p.identity={801,1,901,1};
    p.inverseProjection=identity(); p.clip={4,8,16,32};
    for(unsigned c=0;c<4;++c) {
        p.cascadeExtent[c]={mapSize,mapSize};
        p.eyeToShadow[c]={{.5f,0,0,.5f,0,.5f,0,.5f,0,0,-.5f/distance,0,0,0,0,1}};
    }
    return p;
}
static std::unique_ptr<DirectionalShadowRenderer> maps(ID3D12Device* device,ID3D12CommandQueue* queue,
    const DirectionalShadowParameters& p,const Shapes& shapes)
{
    std::array<std::array<GrassVertex,4>,4> vertices{};
    const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    std::array<DirectionalShadowCasterSource,4> draw{};
    std::array<DirectionalShadowCascadeSource,4> cascades{};
    for(unsigned c=0;c<4;++c) {
        const float right=shapes[c].horizontal?1.f:0.f,top=shapes[c].horizontal?0.f:1.f;
        const std::array<std::array<float,3>,4> positions{{{{-1,-1,.25f}},{{-1,top,.25f}},{{right,-1,.25f}},{{right,top,.25f}}}};
        for(unsigned v=0;v<4;++v) vertices[c][v].position=positions[v];
        auto& source=draw[c]; source.geometry.resource=910+c; source.geometry.revision=1;
        source.geometry.vertices=vertices[c].data(); source.geometry.vertexCount=4;
        source.geometry.indices=indices.data(); source.geometry.indexCount=6;
        source.matrices.modelViewProjection=source.matrices.modelView=identity(); source.state.cullEnabled=false;
        cascades[c]={true,shapes[c].enabled?&source:nullptr,shapes[c].enabled?1u:0u};
    }
    DirectionalShadowSnapshot packet; GrassCaptureDiagnostic detail;
    require(packet.capture(p,cascades,&detail)==GrassCheck::Ready,"owned four native forward shadow caster tapes");
    auto result=std::make_unique<DirectionalShadowRenderer>(); std::string diagnostic;
    const auto hr=result->create(device,packet,&diagnostic);
    if(FAILED(hr)) std::cerr<<"native forward maps: "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr),"native forward shadow producer create"); packet.clear(); vertices={}; draw={};
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"native forward map commands");
    require(SUCCEEDED(result->record(commands.list())),"actual four native D32 caster maps");
    std::array<CloudReadback,4> readbacks;
    for(unsigned c=0;c<4;++c) {
        D3D12_RESOURCE_BARRIER b={}; b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={result->resource(c),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,directional_shadow_detail::shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE};
        commands.list()->ResourceBarrier(1,&b);
        require(SUCCEEDED(readbacks[c].create(device,result->resource(c),mapSize,mapSize))&&
            SUCCEEDED(readbacks[c].record(commands.list(),result->resource(c))),"four produced forward caster maps readback");
        std::swap(b.Transition.StateBefore,b.Transition.StateAfter); commands.list()->ResourceBarrier(1,&b);
    }
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"native forward map retirement");
    for(unsigned c=0;c<4;++c) for(unsigned y=0;y<mapSize;++y) for(unsigned x=0;x<mapSize;++x) {
        float depth=0; require(SUCCEEDED(readbacks[c].copyR32fPixel(x,y,depth)),"decode produced forward maps");
        const bool covered=shapes[c].enabled&&(shapes[c].horizontal?y>=mapSize/2:x<mapSize/2);
        close(depth,covered?.25f:1.f,"independent native forward caster footprint and top-left Y",.0000001f);
    }
    return result;
}
static float fractional(float value) { return value-std::floor(value); }
static float comparison(const MapShape& shape,float u,float v,float reference)
{
    const float fx=u*mapSize-.5f,fy=v*mapSize-.5f;
    const int ix=int(std::floor(fx)),iy=int(std::floor(fy));
    float value=0;
    for(unsigned y=0;y<2;++y) for(unsigned x=0;x<2;++x) {
        const int px=std::clamp(ix+int(x),0,int(mapSize)-1),py=std::clamp(iy+int(y),0,int(mapSize)-1);
        const bool covered=shape.enabled&&(shape.horizontal?py>=int(mapSize/2):px<int(mapSize/2));
        const float compare=std::clamp(reference,0.f,1.f)<=(covered?.25f:1.f)?1.f:0.f;
        value+=compare*(x?fractional(fx):1-fractional(fx))*(y?fractional(fy):1-fractional(fy));
    }
    return value;
}
static float pcf(const DirectionalShadowParameters& p,const MapShape& shape,unsigned cascade,
    const V4& eye,const std::array<float,2>& diffuseUv)
{
    const auto& m=p.eyeToShadow[cascade]; V4 stc{};
    for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c) stc[r]+=m[r*4+c]*eye[c];
    for(unsigned i=0;i<3;++i) stc[i]/=stc[3]; stc[2]+=p.bias;
    stc[0]=std::floor(stc[0]*mapSize+fractional(diffuseUv[1]*mapSize))/mapSize;
    float sum=4*comparison(shape,stc[0],1-stc[1],stc[2]);
    for(const auto& tap:std::array<std::array<float,2>,4>{{{{1.5f,.5f}},{{.5f,-1.5f}},{{-1.5f,-.5f}},{{-.5f,1.5f}}}})
        sum+=comparison(shape,stc[0]+tap[0]/mapSize,1-stc[1]-tap[1]/mapSize,stc[2]);
    return std::clamp(sum*.125f,0.f,1.f);
}
static float visibility(const DirectionalShadowParameters& p,const Shapes& shapes,unsigned x,unsigned y,
    float distance,const std::array<float,2>& diffuseUv,const V3& originalNormal={{0,0,1}})
{
    if(!p.enabled) return 1;
    V4 eye{{2*(float(x)+.5f)/extent-1,1-2*(float(y)+.5f)/extent,-distance,1}};
    const auto& raw=p.sunUp?p.sunDirection:p.moonDirection;
    float length=0; for(float v:raw) length+=v*v; length=std::sqrt(length);
    float dotNormal=0; for(unsigned i=0;i<3;++i) dotNormal+=static_cast<float>(originalNormal[i])*raw[i]/length;
    const float directional=std::max(dotNormal,0.f);
    const float originalZ=eye[2];
    for(unsigned i=0;i<3;++i) eye[i]+=raw[i]/length*(1-directional)*p.offset*2;
    if(eye[2]<=-p.clip[3]) return 1;
    float sum=0,weight=0;
    for(unsigned c=0;c<4;++c) {
        if(c==0&&eye[2]<=-1.25f*p.clip[0]) continue;
        if(c==3&&eye[2]>=-.75f*p.clip[2]) continue;
        if(c>0&&c<3&&(eye[2]>=-.75f*p.clip[c-1]||eye[2]<=-1.25f*p.clip[c])) continue;
        float w=1;
        if(c<3) w-=std::max(-.75f*p.clip[c]-eye[2],0.f)/(.5f*p.clip[c]);
        if(c>0) w-=std::max(eye[2]+1.25f*p.clip[c-1],0.f)/(.5f*p.clip[c-1]);
        sum+=w*pcf(p,shapes[c],c,eye,diffuseUv); weight+=w;
        if(c==3) sum+=std::max((originalZ+p.clip[2])/(p.clip[2]-p.clip[3])*2-1,0.f);
    }
    return std::clamp(sum/std::max(weight,1e-6f),0.f,1.f);
}


// Independent stock alphaF particle/Simple oracle; never invokes native HLSL.
static V4 shadowOracle(const Particle& input,V3 pos,const TerrainLightingParameters& lighting,
    const TerrainPbrLightingSnapshot& probe,double shadow,bool wrongSimpleMultiply=false,const AlphaBlendAtmosphereParameters* fog=nullptr)
{
    const auto original=input.vertices[0].uv;
    const UV uv{{input.animation[0]*original[0]+input.animation[1]*original[1]+input.animation[3],
        input.animation[4]*original[0]+input.animation[5]*original[1]+input.animation[7]}};
    const auto raw=sample(input.image,uv); V4 tap{};
    for(unsigned c=0;c<4;++c) { const auto sw=input.state.textureSwizzle[c]; tap[c]=sw==0?0:(sw==1?1:raw[sw-6403]); }
    const auto color=input.vertices[0].color; V3 albedo{};
    for(unsigned c=0;c<3;++c) albedo[c]=decode(tap[c]*color[c]/255.);
    const V3 originalNormal{{input.vertices[0].normal[0],input.vertices[0].normal[1],input.vertices[0].normal[2]}};
    V3 normal=unit(originalNormal),direction{{lighting.lightDirection[0],lighting.lightDirection[1],lighting.lightDirection[2]}};
    const bool lit=!input.state.fullbright,particleLit=lit && input.state.particle && input.state.useLitParticles;
    const auto atmospheric=atmos(pos,normal,lit?direction:V3{},lit,lighting,fog);
    V3 irradiance=atmospheric.ambient,result=albedo,sun=atmospheric.sun;
    if(lit) {
        if(lighting.classicMode) sun=scale(sun,1.35);
        // The default ambient probe and atmospheric normal both precede the
        // lit-particle sphere perturbation in stock alphaF.glsl.
        if(input.state.particle && probe.probesEnabled && !lighting.classicMode) {
            const auto value=cubeColor(probe,pos,normal); const double weight=std::min(1.f,probe.irradianceScale);
            for(unsigned c=0;c<3;++c) irradiance[c]=irradiance[c]*(1-weight)+std::max(0.,value[c])*probe.irradianceScale*weight;
        }
        double direct=0;
        if(particleLit) {
            const double x=uv[0]-.5,y=uv[1]-.5,r2=x*x+y*y;
            if(r2<.25) normal=unit({{2*x,2*y,2*std::sqrt(std::max(0.,.25-r2))}});
            const double alignment=bound(dot(unit(scale(pos,-1)),direction));
            direct=bound((dot(normal,direction)+.35)/1.35)+std::pow(alignment,3.5)*.4;
            for(unsigned c=0;c<3;++c) result[c]=(irradiance[c]+direct*shadow*sun[c])*albedo[c];
        } else {
            direct=bound(dot(normal,direction));
            for(unsigned c=0;c<3;++c) result[c]=(lighting.classicMode?
                decode(irradiance[c]*.9+encode(wrongSimpleMultiply?std::pow(direct,1.2)*shadow:std::min(std::pow(direct,1.2),shadow))*sun[c]*.7):irradiance[c]+(wrongSimpleMultiply?direct*shadow:std::min(direct,shadow))*sun[c])*albedo[c];
        }
        if(input.state.particle && input.state.hasLocalLights) {
            const auto local=localColor(input.state.localLights,pos,normal,particleLit,lighting.classicMode!=0,albedo);
            for(unsigned c=0;c<3;++c) result[c]+=local[c];
        }
    }
    if(fog) {
        const auto& plane=input.state.waterPlane;
        const double side=pos[0]*plane[0]+pos[1]*plane[1]+pos[2]*plane[2]+plane[3];
        if(side>0) for(unsigned c=0;c<3;++c) result[c]=result[c]*atmospheric.atten[0]+decode(atmospheric.additive[c]*2)*fog->skyHdrScale;
        else if(fog->waterFogDensity>0) {
            const auto ray=unit(pos); const double es=-dot(ray,{{plane[0],plane[1],plane[2]}}),e0=std::max(-plane[3],0.f);
            const double hit=plane[3]>0?plane[3]/es:0;
            const double thickness=std::max(.1,std::sqrt(dot(pos,pos))-hit);
            const double t1=-fog->waterFogDensity*std::pow(.98,fog->waterFogKS*e0),t2=fog->waterFogDensity+fog->waterFogKS*es;
            const double integral=std::abs(t2)>1e-6?t1/t2*(std::pow(.98,t2*thickness)-1):t1*std::log(.98)*thickness;
            const double scattered=std::pow(bound(integral),1./1.7),transmitted=std::pow(.98,thickness*fog->waterFogDensity);
            for(unsigned c=0;c<3;++c) result[c]=result[c]*transmitted+decode(fog->waterFogColor[c])*scattered;
        }
    }
    V4 value{}; for(unsigned c=0;c<3;++c) value[c]=static_cast<float>(bound(result[c]*lighting.preExposure*(lit && lighting.classicMode?1.1:1),0,65504));
    value[3]=tap[3]*color[3]/255.f; return value;
}

struct Receiver:Particle
{
    bool rigged=false;
    AlphaBlendDrawSource source(Id id) const {
        auto result=Particle::source(id); result.geometry.skinned=rigged; return result;
    }
};
static Receiver receiver(bool particle=false,bool volume=false,float alpha=1,float distance=1,bool rigged=false)
{
    Receiver f; f.rigged=rigged; f.state.particle=particle; f.state.useLitParticles=volume; f.state.hasLocalLights=particle;
    f.state.blendEnabled=true; f.state.alphaBlendSource=1; f.state.alphaBlendDestination=0;
    f.state.waterPlane={0,0,0,1}; f.state.nearClip=.071f;
    f.image=texture(7401,{{.8f,.6f,.4f,alpha}});
    for(auto& v:f.vertices) { v.position[2]=receiverDepth; v.color={255,255,255,255}; v.weights={.25f,1.75f,0,0}; }
    f.pose.modelView[11]=-distance-receiverDepth;
    if(rigged) {
        f.pose.skin.joints={{{1,0,0,0,0,1,0,0,0,0,1,0}},{{1,0,0,0,0,1,0,0,0,0,1,0}}};
        f.pose.modelViewProjection[11]=distance+receiverDepth;
    }
    return f;
}
static AlphaBlendSnapshot packet(const std::vector<Receiver>& inputs)
{
    std::vector<AlphaBlendDrawSource> sources;
    for(unsigned i=0;i<inputs.size();++i) sources.push_back(inputs[i].source(7451+i));
    AlphaBlendSnapshot output; GrassCaptureDiagnostic diagnostic;
    require(output.capture({801,1,7450,1},sources.data(),sources.size(),&diagnostic)==GrassCheck::Ready,"owned Simple/particle shadow packet"); return output;
}
static GrassFrameView poses(const std::vector<Receiver>& inputs)
{
    GrassFrameView camera; camera.width=camera.height=extent; for(const auto& f:inputs) camera.matrices.push_back(f.pose); return camera;
}
static V3 eyeAt(unsigned x,unsigned y,float distance=1)
{ return {{2.*(x+.5)/extent-1,1-2.*(y+.5)/extent,-distance}}; }
static std::array<float,2> stockJitter(unsigned x,unsigned y,float nearClip,float depth=receiverDepth)
{
    const float glz=2*depth-1+nearClip;
    return {{(2*(float(x)+.5f)/extent-1)/glz*.5f+.5f,(1-2*(float(y)+.5f)/extent)/glz*.5f+.5f}};
}
static V3 originalNormal(const Receiver& f)
{ return unit({{f.vertices[0].normal[0],f.vertices[0].normal[1],f.vertices[0].normal[2]}}); }
static void fixtureClear(Target& target,ID3D12GraphicsCommandList* list,const V4& background,bool occluder)
{
    const UINT64 before=debugMessages->GetNumStoredMessages(); target.clear(list,background,occluder);
    fixtureClearRanges.emplace_back(before,debugMessages->GetNumStoredMessages());
}
static void samplerRange(UINT64 before,std::vector<std::pair<UINT64,UINT64>>& ranges,unsigned bound)
{
    const UINT64 after=debugMessages->GetNumStoredMessages(); ranges.emplace_back(before,after); unsigned known=0;
    for(UINT64 i=before;i<after;++i) {
        SIZE_T bytes=0; debugMessages->GetMessage(i,nullptr,&bytes); std::vector<unsigned char> storage(bytes);
        auto* m=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        require(SUCCEEDED(debugMessages->GetMessage(i,m,&bytes)),"bounded existing material sampler call diagnostics");
        if(m->Severity==D3D12_MESSAGE_SEVERITY_WARNING&&std::strstr(m->pDescription,
            "ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")) ++known;
    }
    require(known<=bound,"existing noncomparison warning stays within unchanged texture sampler calls; new comparison sampler excluded");
}
static Image renderForward(ID3D12Device* device,ID3D12CommandQueue* queue,std::vector<Receiver> inputs,
    DirectionalShadowParameters p,const Shapes& shapes,const TerrainLightingParameters& lighting,
    const TerrainPbrLightingSnapshot& probe,bool supplied=true,V4 background={{.08f,.12f,.16f,.6f}},
    bool occluder=false,bool admission=false,ID3D12Device* foreignDevice=nullptr)
{
    auto shadowMaps=maps(device,queue,p,shapes); auto source=packet(inputs); auto camera=poses(inputs); auto pbr=probe;
    AlphaBlendSceneRecorder recorder; std::string diagnostic;
    if(admission) {
        auto stale=p; ++stale.identity.frame; auto wrong=maps(device,queue,stale,shapes);
        require(FAILED(recorder.create(device,source,camera,lighting,&diagnostic,nullptr,&pbr,wrong.get()))&&!recorder.ready(),
            "Simple shadow stale frame rejected before attempt, corrected retry allowed");
        DirectionalShadowRenderer missing;
        require(FAILED(recorder.create(device,source,camera,lighting,&diagnostic,nullptr,&pbr,&missing))&&!recorder.ready(),
            "Simple missing native producer rejected before mutation");
        DirectionalShadowSnapshot empty; std::array<DirectionalShadowCascadeSource,4> emptyTapes{};
        for(auto& c:emptyTapes) c.complete=true;
        require(empty.capture(p,emptyTapes)==GrassCheck::Ready,"ready unrecorded native map source");
        DirectionalShadowRenderer unrecorded; require(SUCCEEDED(unrecorded.create(device,empty,&diagnostic)),"ready unrecorded native map owner");
        require(unrecorded.ready()&&!unrecorded.recorded()&&FAILED(recorder.create(device,source,camera,lighting,&diagnostic,nullptr,&pbr,&unrecorded))&&!recorder.ready(),
            "Simple ready-but-unrecorded native maps rejected before attempt");
        if(foreignDevice) require(FAILED(recorder.create(foreignDevice,source,camera,lighting,&diagnostic,nullptr,&pbr,shadowMaps.get()))&&!recorder.ready(),
            "Simple foreign-device native maps rejected before descriptor mutation");
    }
    const UINT64 before=debugMessages->GetNumStoredMessages();
    const auto hr=recorder.create(device,source,camera,lighting,&diagnostic,nullptr,&pbr,supplied?shadowMaps.get():nullptr);
    samplerRange(before,simpleSamplerRanges,static_cast<unsigned>(source.geometry().textures().size()));
    if(FAILED(hr)) std::cerr<<"Simple/particle shadow create 0x"<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&recorder.ready()&&recorder.directionalShadowsEnabled()==(supplied&&p.enabled),"owned Simple/particle native map recorder creation");
    const auto count=static_cast<std::size_t>(std::count_if(inputs.begin(),inputs.end(),[](const auto& f){return !f.state.fullbright;}));
    const auto particles=static_cast<std::size_t>(std::count_if(inputs.begin(),inputs.end(),[](const auto& f){return !f.state.fullbright&&f.state.particle;}));
    require(recorder.directionalShadowReceiverCount()==(supplied&&p.enabled?count:0)&&
        recorder.directionalShadowParticleCount()==(supplied&&p.enabled?particles:0),"Simple/particle receiver census excludes disabled and fullbright draws");
    Com<ID3D12Resource> alias=shadowMaps->resource(0);
    shadowMaps.reset(); source={}; camera={}; pbr={}; inputs.clear(); inputs.shrink_to_fit();
    Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"Simple/particle shadow commands");
    fixtureClear(target,commands.list(),background,occluder);
    if(admission&&supplied) {
        require(FAILED(recorder.recordRange(commands.list(),target.color.Get(),alias.Get(),extent,extent,0,1))&&!recorder.recorded(),
            "retained native depth shadow map cannot alias forward D32 before commands; valid retry allowed");
        require(FAILED(recorder.recordRange(commands.list(),alias.Get(),target.depth.Get(),extent,extent,0,1))&&!recorder.recorded(),
            "retained native shadow map cannot alias forward color before commands");
    }
    require(SUCCEEDED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"Simple/particle native shadow forward replay");
    return readback(device,target,commands);
}
static void checkImage(const Image& image,const Receiver& f,const TerrainLightingParameters& light,
    const TerrainPbrLightingSnapshot& probe,const DirectionalShadowParameters& p,const Shapes& shapes,float distance=1,
    V4 bg={{.08f,.12f,.16f,.6f}},bool shadowed=true)
{
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
        const float shadow=shadowed?visibility(p,shapes,x,y,distance,stockJitter(x,y,f.state.nearClip),originalNormal(f)):1;
        auto expected=shadowOracle(f,eyeAt(x,y,distance),light,probe,shadow);
        expected=blend(expected,bg,f.state);
        for(unsigned c=0;c<4;++c) close(image.pixel(x,y)[c],expected[c],"full-image independent stock Simple/particle lighting/PCF/blend oracle",.004f+std::abs(expected[c])*.001f);
        close(image.depth[y*extent+x],f.state.depthWrite?receiverDepth:1.f,"native Simple/particle shadows preserve captured D32 writes",.0000001f);
    }
}
static void simpleMinAndOwnership(ID3D12Device* device,ID3D12CommandQueue* queue,ID3D12Device* foreign)
{
    auto p=parameters(); for(auto& m:p.eyeToShadow) m[3]+=.55f/mapSize; const Shapes shapes{}; const auto probe=probeLighting(false);
    auto light=directLighting(); light.lightDirection={std::sqrt(1-.19047f*.19047f),0,.19047f};
    float wrongMaximum=0;
    for(bool classic:{false,true}) for(bool rigged:{false,true}) for(float alpha:{1.f,.375f}) {
        light.classicMode=classic?1.f:0.f; auto f=receiver(false,false,alpha,1,rigged);
        const auto cast=renderForward(device,queue,{f},p,shapes,light,probe,true,{{.08f,.12f,.16f,.6f}},false,!classic&&!rigged&&alpha==1,foreign);
        const auto clear=renderForward(device,queue,{f},p,shapes,light,probe,false);
        checkImage(cast,f,light,probe,p,shapes); checkImage(clear,f,light,probe,p,shapes,1,{{.08f,.12f,.16f,.6f}},false);
        require(clear.pixel(3,8)[0]-cast.pixel(3,8)[0]>.006f,"Simple alpha1/partial native occlusion has actual diffuse contrast");
        require(cast.depth==clear.depth,"native Simple shadows never alter authored depth-write policy");
        for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
            const float shadow=visibility(p,shapes,x,y,1,stockJitter(x,y,f.state.nearClip));
            const auto correct=shadowOracle(f,eyeAt(x,y),light,probe,shadow),wrong=shadowOracle(f,eyeAt(x,y),light,probe,shadow,true);
            wrongMaximum=std::max(wrongMaximum,std::abs(correct[0]-wrong[0]));
        }
    }
    std::cout<<"[CONTROL] wrong Simple multiply instead of stock min maximum RGB delta="<<wrongMaximum<<std::endl;
    require(wrongMaximum>.04f,"independent negative multiply control proves min(powNL,shadow) rather than a conventional product");
    auto f=receiver(); f.state.depthWrite=true; light=directLighting();
    checkImage(renderForward(device,queue,{f},p,shapes,light,probe),f,light,probe,p,shapes);
    Target clearTarget; clearTarget.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"Simple independent clear-only opaque depth control");
    fixtureClear(clearTarget,commands.list(),{{.08f,.12f,.16f,.6f}},true); const auto clearOnly=readback(device,clearTarget,commands);
    const auto blocked=renderForward(device,queue,{receiver()},p,shapes,light,probe,true,{{.08f,.12f,.16f,.6f}},true);
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent/2;++x) {
        require(blocked.pixel(x,y)==clearOnly.pixel(x,y),"preceding native opaque D32 blocks Simple shadow receiver exactly");
        close(blocked.depth[y*extent+x],.2f,"Simple preserves preceding opaque D32",0);
    }
    std::cout<<"[PASS] Simple native directional: alpha1/partial classic0/1 static+rigged, stock min not multiply, full-image oracle, map-owner destruction, missing/unrecorded/foreign frame+device retry, aliases, alpha/blend/D32"<<std::endl;
}
static void particlesAndOriginalNormal(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const auto p=parameters(); const Shapes shapes{}; const auto probe=probeLighting(false);
    auto light=directLighting(); light.lightDirection={std::sqrt(1-.19047f*.19047f),0,.19047f};
    for(bool classic:{false,true}) for(bool volume:{false,true}) for(float u:{.5f,.95f}) {
        auto f=receiver(true,volume,.375f); f.uv(u,.5f); light.classicMode=classic?1.f:0.f;
        const auto cast=renderForward(device,queue,{f},p,shapes,light,probe);
        const auto clear=renderForward(device,queue,{f},p,shapes,light,probe,false);
        checkImage(cast,f,light,probe,p,shapes); checkImage(clear,f,light,probe,p,shapes,1,{{.08f,.12f,.16f,.6f}},false);
        require(clear.pixel(3,8)[0]-cast.pixel(3,8)[0]>.006f,"ordinary and lit-volume particle have actual native directional occlusion");
        require(cast.depth==clear.depth,"particle directional shadows preserve billboard no-write D32");
    }
    auto f=receiver(true,true,1); f.uv(.95f,.5f); light=directLighting(); auto offset=parameters(); offset.offset=.5f;
    const auto cast=renderForward(device,queue,{f},offset,shapes,light,probe,true,{{0,0,0,0}});
    checkImage(cast,f,light,probe,offset,shapes,1,{{0,0,0,0}});
    const V3 sphere=unit({{.9,0,2*std::sqrt(.25-.45*.45)}}); float wrongOffset=0;
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
        const float correct=visibility(offset,shapes,x,y,1,stockJitter(x,y,f.state.nearClip),{{0,0,1}});
        const float wrong=visibility(offset,shapes,x,y,1,stockJitter(x,y,f.state.nearClip),sphere);
        wrongOffset=std::max(wrongOffset,std::abs(correct-wrong));
    }
    require(wrongOffset>.9f,"independent wrong spherical-normal shadow-offset control proves original billboard normal is used first");
    require(cast.pixel(3,8)[0]<.0001f,"volume direct and Mie scatter both extinguished by native occlusion");
    std::cout<<"[PASS] Ordinary/lit-volume particles classic0/1, sphere/wrap/Mie scalar oracle; shadow offset uses original billboard normal before spherical perturbation, wrong-normal visibility delta="<<wrongOffset<<std::endl;
}
static void independentIllumination(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const auto p=parameters(); const Shapes shapes{}; auto light=directLighting(); auto probe=probeLighting();
    light.sunlight={0,0,0}; light.ambient={.3f,.5f,.7f}; probe.irradianceScale=.4f;
    for(bool classic:{false,true}) for(bool particle:{false,true}) {
        light.classicMode=classic?1.f:0.f; auto f=receiver(particle,particle,.375f); f.uv(.95f,.5f);
        if(particle) {
            auto& local=f.state.localLights; local.position[1]={0,0,0,1}; local.direction[1]={0,0,-1,0};
            local.attenuation[1]={.6f,.9f,1,0}; local.diffuse[1]={.7f,.3f,.8f,0};
            local.position[7]={1,0,0,1}; local.direction[7]={-.70710677f,0,-.70710677f,0};
            local.attenuation[7]={.6f,.9f,0,0}; local.diffuse[7]={.2f,.6f,.3f,0};
        }
        const auto cast=renderForward(device,queue,{f},p,shapes,light,probe);
        const auto clear=renderForward(device,queue,{f},p,shapes,light,probe,false);
        require(cast.pixels==clear.pixels&&cast.depth==clear.depth,"Simple ambient and particle ambient/probe/local lights exactly independent of directional maps");
        checkImage(cast,f,light,probe,p,shapes);
        require(cast.pixel(3,8)[0]>.03f,"indirect invariance fixture has visible actual ambient/probe/local contribution");
    }
    light=directLighting();
    for(bool particle:{false,true}) {
        auto f=receiver(particle,particle,.375f,1,!particle); f.state.fullbright=true; f.normal({{.6,0,.8}});
        const auto cast=renderForward(device,queue,{f},p,shapes,light,probe);
        const auto clear=renderForward(device,queue,{f},p,shapes,light,probe,false);
        require(cast.pixels==clear.pixels&&cast.depth==clear.depth,"Simple/particle fullbright ignores native directional shadows bit-exactly");
        checkImage(cast,f,light,probe,p,shapes);
    }
    std::cout<<"[PASS] Simple atmospheric ambient/fullbright and particle fullbright/default irradiance/local7-light contributions remain independent of native directional maps, owned scalar oracle"<<std::endl;
}
static void cascadesMoonAndJitter(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const auto light=directLighting(); const auto probe=probeLighting(false);
    for(unsigned cascade=0;cascade<4;++cascade) {
        const float distance=std::array<float,4>{{1,5.5f,11,24}}[cascade]; Shapes shapes;
        for(unsigned c=0;c<4;++c) shapes[c].enabled=c==cascade; shapes[cascade].horizontal=true;
        const auto p=parameters(distance); const auto f=receiver(cascade%2!=0,false,1,distance,cascade%2==0);
        const auto image=renderForward(device,queue,{f},p,shapes,light,probe,true,{{0,0,0,0}});
        checkImage(image,f,light,probe,p,shapes,distance,{{0,0,0,0}});
        require(image.pixel(8,3)[0]-image.pixel(8,12)[0]>.2f,"all four Simple/particle native cascades shadow correct bottom GL half");
    }
    Shapes shapes; auto p=parameters(); p.sunUp=false; p.sunDirection={1,0,0}; p.moonDirection={0,0,1}; p.offset=.35f;
    auto f=receiver(true,true); checkImage(renderForward(device,queue,{f},p,shapes,light,probe),f,light,probe,p,shapes);
    auto disabled=parameters(); disabled.enabled=false; Shapes empty; for(auto& s:empty) s.enabled=false;
    const auto off=renderForward(device,queue,{f},disabled,empty,light,probe),absent=renderForward(device,queue,{f},parameters(),empty,light,probe,false);
    require(off.pixels==absent.pixels&&off.depth==absent.depth,"disabled native producer exactly matches omitted Simple/particle shadow input");
    p=parameters(); for(auto& m:p.eyeToShadow) m[3]+=.55f/mapSize;
    auto a=receiver(),b=a; a.uv(.1f,.2f/mapSize); b.uv(.1f,.8f/mapSize);
    const auto first=renderForward(device,queue,{a},p,shapes,light,probe,true,{{0,0,0,0}});
    const auto second=renderForward(device,queue,{b},p,shapes,light,probe,true,{{0,0,0,0}});
    require(first.pixels==second.pixels&&first.depth==second.depth,"Simple PCF jitter does not use materialUV for constant textures");
    checkImage(first,a,light,probe,p,shapes,1,{{0,0,0,0}});
    float wrongScreen=0,wrongMaterial=0,wrongNear=0;
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
        const float correct=visibility(p,shapes,x,y,1,stockJitter(x,y,a.state.nearClip));
        const float screen=visibility(p,shapes,x,y,1,{{(float(x)+.5f)/extent,1-(float(y)+.5f)/extent}});
        const float material=visibility(p,shapes,x,y,1,{{.1f,.8f/mapSize}});
        const float missingNear=visibility(p,shapes,x,y,1,stockJitter(x,y,0));
        wrongScreen=std::max(wrongScreen,std::abs(correct-screen)); wrongMaterial=std::max(wrongMaterial,std::abs(correct-material));
        wrongNear=std::max(wrongNear,std::abs(correct-missingNear));
    }
    std::cout<<"[CONTROL] Simple wrong screen/material/missingNear PCF max deltas="<<wrongScreen<<"/"<<wrongMaterial<<"/"<<wrongNear<<std::endl;
    require(wrongScreen>.05f&&wrongMaterial>.05f&&wrongNear>.05f,"literal GLclipz+nearClip has decisive wrong screen/material/ignored-near controls");
    std::cout<<"[PASS] Simple/particle four native cascades/Y/moon/disabled==omitted; exact GLclipxyz+nearClip xy/z jitter with independent negative controls"<<std::endl;
}
static void orderedBanks(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto p=parameters(); for(auto& m:p.eyeToShadow) m[3]+=.55f/mapSize; const Shapes shapes{};
    const auto light=directLighting(); auto probe=probeLighting(false); auto shadowMaps=maps(device,queue,p,shapes);
    auto first=receiver(false,false,.5f,1,true),particle=receiver(true,true,.375f),last=receiver(false,false,.5f);
    first.image=texture(7510,{{1,0,0,.5f}}); particle.image=texture(7511,{{0,1,0,.375f}}); last.image=texture(7512,{{0,0,1,.5f}});
    particle.uv(.95f,.5f); particle.state.nearClip=.117f; last.state.fullbright=true;
    auto simplePacket=packet({first,particle,last}); auto simpleView=poses({first,particle,last});
    auto simple=std::make_unique<AlphaBlendSceneRecorder>(); std::string diagnostic;
    UINT64 before=debugMessages->GetNumStoredMessages();
    const auto simpleHr=simple->create(device,simplePacket,simpleView,light,&diagnostic,nullptr,&probe,shadowMaps.get());
    samplerRange(before,simpleSamplerRanges,3);
    require(SUCCEEDED(simpleHr)&&simple->directionalShadowReceiverCount()==2&&simple->directionalShadowParticleCount()==1,
        "mixed mesh/particle bank retains shadow maps and exact receiver census excluding fullbright");
    Fixture legacyInput; legacyInput.state.blendEnabled=true; legacyInput.state.depthWrite=false;
    legacyInput.state.alphaBlendSource=1; legacyInput.state.alphaBlendDestination=0;
    legacyInput.material.emissiveBrightness=1; legacyInput.textures[0]=texture(7520,{{0,1,1,.25f}});
    auto legacyPacket=snapshot({legacyInput}); auto legacyView=view({legacyInput}); auto legacy=std::make_unique<LegacyAlphaSceneRecorder>();
    before=debugMessages->GetNumStoredMessages(); const auto legacyHr=legacy->create(device,legacyPacket,legacyView,light,&diagnostic,nullptr,&probe);
    samplerRange(before,legacySamplerRanges,LegacyAlphaSnapshot::maxSamplers); require(SUCCEEDED(legacyHr),"mixed independent Legacy descriptor bank");
    std::array<PbrMeshVertex,4> pv{};
    for(unsigned v=0;v<4;++v) {
        pv[v].position=last.vertices[v].position; pv[v].normal={0,0,1}; pv[v].tangent={1,0,0,1}; pv[v].uv={.5f,.5f}; pv[v].color={255,255,255,255};
    }
    std::array<SkyTextureSnapshot,4> materialMaps{{texture(7530,{{0,0,0,.25f}}),texture(7531,{{.5f,.5f,1,1}}),
        texture(7532,{{1,1,0,1}}),texture(7533,{{1,1,0,1}})}};
    PbrAlphaDrawSource ps; ps.resource=7534; ps.revision=1; ps.vertices=pv.data(); ps.vertexCount=pv.size();
    ps.indices=last.indices.data(); ps.indexCount=6; ps.material.emissiveColor={1,1,1}; ps.state=last.state; ps.state.fullbright=false;
    for(unsigned role=0;role<4;++role) ps.textures[role]=&materialMaps[role];
    PbrAlphaSnapshot pbrPacket; require(pbrPacket.capture({801,1,7535,1},&ps,1)==GrassCheck::Ready,"mixed independent PBR packet");
    GrassFrameView pbrView; pbrView.width=pbrView.height=extent; pbrView.matrices={last.pose}; auto pbr=std::make_unique<PbrAlphaSceneRecorder>();
    auto dark=light; dark.sunlight={0,0,0}; before=debugMessages->GetNumStoredMessages();
    const auto pbrHr=pbr->create(device,pbrPacket,pbrView,dark,&diagnostic,nullptr,&probe);
    samplerRange(before,pbrSamplerRanges,PbrAlphaSnapshot::maxSamplers); require(SUCCEEDED(pbrHr),"mixed independent PBR descriptor bank");
    OrderedAlphaSceneRecording ordered;
    require(ordered.append(std::move(simple),std::move(legacy),{
        {AlphaShaderFamily::Simple,0,1},{AlphaShaderFamily::LegacyMaterial,0,1},{AlphaShaderFamily::PbrMaterial,0,1},
        {AlphaShaderFamily::Simple,1,1},{AlphaShaderFamily::Simple,2,1}},std::move(pbr)),"Simple-Legacy-PBR-particle-fullbright original ordered tape");
    simplePacket={}; simpleView={}; legacyPacket={}; legacyView={}; pbrPacket={}; pbrView={}; shadowMaps.reset(); materialMaps={}; pv={}; ps={};
    Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"Simple/particle mixed shadow commands");
    const V4 background{{.08f,.12f,.16f,.6f}}; fixtureClear(target,commands.list(),background,false);
    require(SUCCEEDED(ordered.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"mesh/Legacy/PBR/particle/mesh native descriptor switches");
    const auto image=readback(device,target,commands);
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
        auto expected=blend(shadowOracle(first,eyeAt(x,y),light,probe,visibility(p,shapes,x,y,1,stockJitter(x,y,first.state.nearClip))),background,first.state);
        expected=blend({{0,1,1,.25f}},expected,legacyInput.state); expected=blend({{1,1,0,.25f}},expected,last.state);
        expected=blend(shadowOracle(particle,eyeAt(x,y),light,probe,visibility(p,shapes,x,y,1,stockJitter(x,y,particle.state.nearClip))),expected,particle.state);
        expected=blend({{0,0,1,.5f}},expected,last.state);
        for(unsigned c=0;c<4;++c) close(image.pixel(x,y)[c],expected[c],"independent Simple/Legacy/PBR/particle/fullbright exact ordered blend oracle",.004f);
        close(image.depth[y*extent+x],1,"mixed native shadow receivers preserve D32 no-write",0);
    }
    std::cout<<"[PASS] Simple -> Legacy -> PBR -> volume particle -> fullbright native sorted tape; retained maps, per-draw nearClip+skin switch, original bank order, independent blend oracle and D32"<<std::endl;
}

}
int main()
{
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"Simple/particle forward shadow D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"Simple/particle forward shadow DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc);
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    require(device!=nullptr,"Simple/particle forward shadow hardware device"); Com<ID3D12InfoQueue> messages;
    require(SUCCEEDED(device.As(&messages)),"Simple/particle forward shadow debug info queue"); simple_particle_shadow_test::debugMessages=messages.Get();
    require(SUCCEEDED(messages->SetMessageCountLimit(100000)),"bounded forward debug diagnostic storage");
    D3D12_COMMAND_QUEUE_DESC qd={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue))),"Simple/particle forward shadow direct queue");
    // D3D12 reuses one device identity for repeated creation on the same
    // adapter. A WARP device provides an actually foreign COM identity.
    Com<IDXGIAdapter> foreignAdapter; Com<ID3D12Device> foreignDevice;
    require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&foreignAdapter)))&&
        SUCCEEDED(D3D12CreateDevice(foreignAdapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreignDevice)))&&
        foreignDevice.Get()!=device.Get(),"genuinely foreign native device for atomic admission controls");
    simple_particle_shadow_test::simpleMinAndOwnership(device.Get(),queue.Get(),foreignDevice.Get());
    simple_particle_shadow_test::particlesAndOriginalNormal(device.Get(),queue.Get());

    simple_particle_shadow_test::independentIllumination(device.Get(),queue.Get());
    simple_particle_shadow_test::cascadesMoonAndJitter(device.Get(),queue.Get());
    simple_particle_shadow_test::orderedBanks(device.Get(),queue.Get());

    unsigned baseline=0,samplerBaseline=0;
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i) {
        SIZE_T bytes=0; messages->GetMessage(i,nullptr,&bytes); std::vector<unsigned char> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        require(SUCCEEDED(messages->GetMessage(i,message,&bytes)),"Simple/particle forward shadow debug message read");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"Simple/particle forward shadow debug error/corruption"); }
        if(message->Severity==D3D12_MESSAGE_SEVERITY_WARNING) {
            const bool fixtureClear=std::any_of(simple_particle_shadow_test::fixtureClearRanges.begin(),simple_particle_shadow_test::fixtureClearRanges.end(),[i](const auto& range){return i>=range.first&&i<range.second;});
            if(fixtureClear&&((message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE&&
                std::strstr(message->pDescription,"ClearRenderTargetView"))||
                (message->ID==D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE&&
                std::strstr(message->pDescription,"ClearDepthStencilView")))) ++baseline;
            else if(std::any_of(simple_particle_shadow_test::pbrSamplerRanges.begin(),simple_particle_shadow_test::pbrSamplerRanges.end(),[i](const auto& range){return i>=range.first&&i<range.second;})&&
                std::strstr(message->pDescription,"ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")) ++samplerBaseline;
            else if(std::any_of(simple_particle_shadow_test::simpleSamplerRanges.begin(),simple_particle_shadow_test::simpleSamplerRanges.end(),[i](const auto& range){return i>=range.first&&i<range.second;})&&
                std::strstr(message->pDescription,"ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")) ++samplerBaseline;
            else if(std::any_of(simple_particle_shadow_test::legacySamplerRanges.begin(),simple_particle_shadow_test::legacySamplerRanges.end(),[i](const auto& range){return i>=range.first&&i<range.second;})&&
                std::strstr(message->pDescription,"ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")) ++samplerBaseline;
            else { std::cerr<<message->pDescription<<std::endl; require(false,"Simple/particle forward shadow new/unclassified debug warning"); }
        }
    }
    require(messages->GetNumMessagesDiscardedByMessageCountLimit()==0,"no forward debug diagnostics dropped");
    std::cout<<"[PASS] Native Simple/particle forward directional D3D12 debug: new/unclassified warnings=0, no errors/corruption; unchanged fixture optimized-clear warnings="<<baseline<<", bounded existing material sampler warnings="<<samplerBaseline<<std::endl;
    return 0;
}
