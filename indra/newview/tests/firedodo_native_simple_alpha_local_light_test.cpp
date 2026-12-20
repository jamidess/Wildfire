// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Reuse immutable HDR/D32 fixtures and stock double-precision arithmetic.
// No expected value below is obtained from the native shader or renderer.
#define NOMINMAX
// Parse production locals before the frozen fixture's global `extent` exists.
// This preserves the unchanged headers and their strict /W4 /WX diagnostics.
#include "../firedodo_native_directional_shadow_scene.h"
#pragma push_macro("main")
#undef main
#define main simpleLocalParticleFixtureMain
#pragma warning(push)
#pragma warning(disable:4716)
#include "firedodo_native_particle_alpha_test.cpp"
#pragma warning(pop)
#undef main
#pragma pop_macro("main")
#include "firedodo_native_alpha_blend_capture_test.h"
#include "../firedodo_gl_alpha_lights_capture.h"

namespace simple_alpha_local_test
{
using namespace particle_alpha_test;
using M4=std::array<float,16>;
static ID3D12InfoQueue* messages=nullptr;
static std::vector<std::pair<UINT64,UINT64>> clearRanges,samplerRanges;
static M4 identity() { return {{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}}; }
static bool same(const AlphaBlendLights& a,const AlphaBlendLights& b)
{ return a.position==b.position&&a.direction==b.direction&&a.attenuation==b.attenuation&&a.diffuse==b.diffuse; }

struct Simple:Particle
{
    bool rigged=false;
    Simple() { state.particle=false; state.useLitParticles=false; }
    AlphaBlendDrawSource source(Id id) const {
        auto result=Particle::source(id); result.geometry.skinned=rigged; return result;
    }
};
static void addLight(AlphaBlendLights& lights,unsigned slot,V3 position,V3 direction,
    float radius,float falloff,bool point,V3 color)
{
    for(unsigned c=0;c<3;++c) {
        lights.position[slot][c]=static_cast<float>(position[c]);
        lights.direction[slot][c]=static_cast<float>(direction[c]);
        lights.diffuse[slot][c]=static_cast<float>(color[c]);
    }
    lights.position[slot][3]=1;
    lights.attenuation[slot]={{(12*falloff-9)/radius,falloff,point?1.f:0.f,0}};
}
static AlphaBlendSnapshot captureSimple(const std::vector<Simple>& inputs)
{
    std::vector<AlphaBlendDrawSource> sources;
    for(std::size_t i=0;i<inputs.size();++i) sources.push_back(inputs[i].source(8101+i));
    AlphaBlendSnapshot result;
    require(result.capture({801,1,8100,1},sources.data(),sources.size())==GrassCheck::Ready,
        "ordinary alpha strict owned draw/light capture");
    return result;
}
static GrassFrameView cameraSimple(const std::vector<Simple>& inputs)
{
    GrassFrameView result; result.width=result.height=extent;
    for(const auto& input:inputs) result.matrices.push_back(input.pose);
    return result;
}

static void populate(firedodo_alpha_capture_test::State& s)
{
    for(unsigned i=1;i<8;++i) {
        const float f=static_cast<float>(i);
        const auto suffix="["+std::to_string(i)+"]";
        s.add("light_position"+suffix,{f,.1f*f,-.2f*f,1});
        s.add("light_direction"+suffix,{-.1f*f,.2f*f,-.3f*f});
        s.add("light_attenuation"+suffix,{.03f*f,.8f+.01f*f,i%2?1.f:0.f,.04f*f});
        s.add("light_diffuse"+suffix,{.05f*f,.06f*f,.07f*f});
    }
    // Slot zero is directional, and must not enter the local-light query.
    const float nan=std::numeric_limits<float>::quiet_NaN();
    s.add("light_position[0]",{nan,nan,nan,nan});
    s.add("light_direction[0]",{nan,nan,nan});
    s.add("light_attenuation[0]",{nan,nan,nan,nan});
    s.add("light_diffuse[0]",{nan,nan,nan});
}
static void captureChecks()
{
    using firedodo_alpha_capture_test::State;
    using firedodo_alpha_capture_test::Api;
    State s; populate(s); Api api(s); AlphaBlendLights table; std::string diagnostic;
    unsigned lightLocations=0,slotZero=0;
    const auto originalLocation=api.glGetUniformLocation;
    api.glGetUniformLocation=[&](std::uint32_t program,const char* name) {
        const std::string key=name;
        if(key.find("light_")==0) { ++lightLocations; if(key.find("[0]")!=std::string::npos) ++slotZero; }
        return originalLocation(program,name);
    };
    const auto capture=[&]() { return captureAlphaBlendLights(api,97,table,diagnostic); };
    require(capture()&&table.valid()&&lightLocations==28&&slotZero==0,
        "seven actual local slots query four fields each, never poisoned directional slot zero");
    for(unsigned i=1;i<8;++i) {
        const auto suffix="["+std::to_string(i)+"]";
        for(const auto& pair:std::array<std::pair<const char*,const std::array<float,4>*>,4>{{
            {"light_position",&table.position[i]},{"light_direction",&table.direction[i]},
            {"light_attenuation",&table.attenuation[i]},{"light_diffuse",&table.diffuse[i]}}}) {
            const auto& values=s.uniforms.at(std::string(pair.first)+suffix).values;
            for(std::size_t c=0;c<values.size();++c)
                require((*pair.second)[c]==values[c],"local table owns every actual linked float component");
            if(values.size()==3) require((*pair.second)[3]==0,"vec3 local uniforms retain genuine zero padding");
        }
    }
    const AlphaBlendLights zero;
    require(table.position[0]==zero.position[0]&&table.direction[0]==zero.direction[0]&&
        table.attenuation[0]==zero.attenuation[0]&&table.diffuse[0]==zero.diffuse[0],"ignored directional slot stays zero");
    const auto stable=table;
    s.uniforms.at("light_diffuse[7]").values[1]=4;
    require(table.diffuse[7]==stable.diffuse[7],"capture owns local uniform data beyond GL mutation");
    s=State(); populate(s); s.uniforms.erase("light_direction[3]"); s.uniforms.erase("light_diffuse[4]");
    require(capture()&&table.direction[3]==zero.direction[3]&&table.diffuse[4]==zero.diffuse[4]&&
        table.position[7][0]==7,"optimized-out individual light fields become zero without losing subsequent slots");
    s=State(); require(capture()&&same(table,zero),"fully optimized-out light table represents no local contribution");

    unsigned rejected=0;
    for(const char* field:{"light_position","light_direction","light_attenuation","light_diffuse"})
        for(unsigned slot=1;slot<8;++slot) {
            s=State(); populate(s); const auto name=std::string(field)+"["+std::to_string(slot)+"]";
            s.uniforms.at(name).values.back()=slot%2?std::numeric_limits<float>::infinity():
                std::numeric_limits<float>::quiet_NaN();
            table=stable;
            require(!capture()&&same(table,zero)&&diagnostic=="nonfinite-alpha-light:"+name,
                "every nonfinite active field rejects transactionally even at last slot");
            s.uniforms.at(name).values.back()=.4f;
            require(capture()&&table.valid(),"nonfinite light rejection permits corrected retry"); ++rejected;
            s.failedUniform=name; table=stable;
            require(!capture()&&same(table,zero)&&diagnostic=="alpha-light-query:"+name,
                "every GL light query error rejects with no partial publication");
            s.failedUniform.clear(); require(capture(),"GL light query error permits corrected retry"); ++rejected;
        }
    s=State(); populate(s); s.uniforms.erase("light_diffuse[7]");
    api.glGetUniformLocation=[&](std::uint32_t program,const char* name) {
        const int location=originalLocation(program,name);
        if(std::string(name)=="light_diffuse[7]") s.error=0x502;
        return location;
    };
    table=stable;
    require(!capture()&&same(table,zero)&&diagnostic=="alpha-light-location:light_diffuse[7]",
        "optimized-out location still propagates actual GL error transactionally");
    api.glGetUniformLocation=originalLocation; require(capture(),"late location rejection permits clean retry");
    s=State(); populate(s); s.failedUniform="light_diffuse[7]";
    require(!captureAlphaBlendLights(api,97,table,diagnostic,"particle")&&
        diagnostic=="particle-light-query:light_diffuse[7]","shared helper preserves particle diagnostics");
    s.failedUniform.clear();
    require(!captureAlphaBlendLights(api,0,table,diagnostic)&&same(table,zero),"invalid program rejects before any local query");
    const auto read=api.glGetUniformfv; api.glGetUniformfv={};
    require(!capture()&&same(table,zero),"missing float entry point rejects before GL operations"); api.glGetUniformfv=read;

    AlphaBlendDrawState state; GrassDrawMatrices pose; std::array<float,16> animation{};
    std::vector<std::uint32_t> textures,samplers;
    const auto ordinary=[&](bool fullbright=false,bool rigged=false,bool allowRGBOnly=false) {
        return captureSimpleAlphaBlendDrawState(api,97,fullbright,state,pose,animation,2,textures,samplers,
            diagnostic,rigged,false,allowRGBOnly);
    };
    s=State(); populate(s); const int active=s.active;
    require(ordinary()&&state.hasLocalLights&&!state.particle&&!state.useLitParticles&&
        state.localLights.position[7][0]==7&&textures==std::vector<std::uint32_t>({301,911})&&
        samplers==std::vector<std::uint32_t>({17,29})&&s.active==active,
        "ordinary wrapper owns local lights and unchanged actual indexed sampler/animation/state");
    const auto animationStable=animation; const auto matrixStable=pose.modelView;
    s.failedUniform="light_diffuse[7]";
    require(!ordinary()&&!state.hasLocalLights&&same(state.localLights,zero)&&textures.empty()&&samplers.empty()&&
        animation==std::array<float,16>{}&&pose.modelView==std::array<float,16>{}&&s.active==active,
        "late ordinary light failure empties ALL outputs without changing active texture unit");
    s.failedUniform.clear(); require(ordinary()&&animation==animationStable&&pose.modelView==matrixStable,
        "ordinary capture late failure permits exact corrected retry");
    s=State(); populate(s); s.add("projection_matrix",{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1});
    s.uniforms.erase("normal_matrix");
    require(ordinary(false,true)&&state.hasLocalLights&&s.normalQueries==0,
        "rigged ordinary capture reads actual projection and locals without optimized-out normal query");
    s=State(); populate(s); s.uniforms.erase("normal_matrix");
    unsigned fullbrightLocalQueries=0;
    api.glGetUniformLocation=[&](std::uint32_t program,const char* name) {
        if(std::string(name).find("light_")==0) ++fullbrightLocalQueries;
        return originalLocation(program,name);
    };
    require(ordinary(true)&&state.fullbright&&!state.hasLocalLights&&same(state.localLights,zero)&&
        s.normalQueries==0&&fullbrightLocalQueries==0,"fullbright skips every optimized-out local/normal uniform");
    api.glGetUniformLocation=originalLocation;

    s=State(); populate(s); s.colorMaskAlpha=false;
    require(!captureAlphaBlendDrawState(api,97,false,state,pose,animation,2,textures,samplers,diagnostic) &&
        diagnostic=="unsupported-color-mask:1110" && textures.empty() && samplers.empty(),
        "generic alpha default source API remains RGBA15-only");
    require(!captureSimpleAlphaBlendDrawState(api,97,false,state,pose,animation,2,textures,samplers,diagnostic) &&
        diagnostic=="unsupported-color-mask:1110" && textures.empty() && samplers.empty(),
        "ordinary alpha default source API remains RGBA15-only");
    const auto originalBoolean=api.glGetBooleanv; unsigned observedMask=15;
    api.glGetBooleanv=[&](std::uint32_t name,unsigned char* output) {
        if(name==0xc23) for(unsigned channel=0;channel<4;++channel)
            output[channel]=static_cast<unsigned char>((observedMask>>channel)&1u);
        else originalBoolean(name,output);
    };
    for(bool generic:{false,true}) for(bool fullbright:{false,true}) for(bool rigged:{false,true})
        for(bool allowRGBOnly:{false,true}) for(unsigned mask=0;mask<16;++mask)
    {
        s=State(); populate(s); observedMask=mask;
        s.add("projection_matrix",{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1});
        const bool expectedMask=mask==15 || (allowRGBOnly && mask==7);
        const bool captured=generic?
            captureAlphaBlendDrawState(api,97,fullbright,state,pose,animation,2,textures,samplers,
                diagnostic,rigged,false,allowRGBOnly):ordinary(fullbright,rigged,allowRGBOnly);
        require(captured==expectedMask && s.active==active,
            "generic and ordinary world RGB opt-in admits exactly RGB7 or RGBA15 for static/rigged/fullbright");
        if(captured) require(static_cast<unsigned>(state.colorWriteMask)==mask && diagnostic.empty() &&
            state.fullbright==fullbright && state.minimumAlpha==.004f,
            "generic and ordinary capture preserves actual mask, cutoff and classification");
        else require(diagnostic.find("unsupported-color-mask:")==0 && textures.empty() && samplers.empty(),
            "generic and ordinary opt-in still rejects every malformed channel mask");
    }
    api.glGetBooleanv=originalBoolean;

    Simple first,second;
    addLight(first.state.localLights,1,{{0,0,0}},{{0,0,-1}},3,.9f,true,{{.8,0,0}});
    addLight(second.state.localLights,7,{{1,0,0}},{{-1,0,-1}},4,.85f,false,{{0,.7,.2}});
    std::array<AlphaBlendDrawSource,2> sources{{first.source(8151),second.source(8152)}};
    AlphaBlendSnapshot owned;
    require(owned.capture({801,1,8150,1},sources.data(),2)==GrassCheck::Ready,"CPU two independent ordinary draw light tables");
    const auto firstLights=first.state.localLights,secondLights=second.state.localLights;
    sources[0].state.localLights={}; sources[1].state.localLights={}; first.state.localLights={}; second.state.localLights={};
    first.vertices={}; second.vertices={};
    require(same(owned.states()[0].localLights,firstLights)&&same(owned.states()[1].localLights,secondLights)&&
        owned.geometry().vertices()[0].position[0]==-1,"CPU captured local packets and mesh remain deep-owned per draw");
    first=Simple{}; second=Simple{}; sources={{first.source(8151),second.source(8152)}};
    sources[1].state.localLights.diffuse[7][2]=std::numeric_limits<float>::quiet_NaN();
    GrassCaptureDiagnostic failure;
    require(owned.capture({801,1,8150,1},sources.data(),2,&failure)==GrassCheck::InvalidData&&!owned.ready()&&
        owned.states().empty()&&failure.sourceDraw==1,"late invalid per-draw lights cannot publish a partly owned frame");
    sources[1].state.localLights.diffuse[7][2]=0;
    require(owned.capture({801,1,8150,1},sources.data(),2)==GrassCheck::Ready,"strict frame rejection allows valid retry");
    std::cout<<"[PASS] Ordinary alpha CPU: seven linked slots, slot0 exclusion, optimized fields, "<<rejected
        <<" finite/query rejection+retry controls, late location errors, transactional wrapper, fullbright, rigged and deep per-draw ownership"<<std::endl;
}

// Independent stock alphaF ordinary path. Atmospheric/color/fog expressions
// and the seven-light double kernel come from frozen stock fixture helpers.
// It never turns on the particle/probe branch to manufacture an expectation.
static V4 oracleSimple(const Simple& input,V3 pos,V3 normal,const TerrainLightingParameters& lighting,
    const AlphaBlendAtmosphereParameters* fog=nullptr,double shadow=1)
{
    const auto original=input.vertices[0].uv;
    const UV uv{{input.animation[0]*original[0]+input.animation[1]*original[1]+input.animation[3],
        input.animation[4]*original[0]+input.animation[5]*original[1]+input.animation[7]}};
    const auto raw=sample(input.image,uv); V4 tap{};
    for(unsigned c=0;c<4;++c) { const auto sw=input.state.textureSwizzle[c]; tap[c]=sw==0?0:(sw==1?1:raw[sw-6403]); }
    V3 albedo{}; const auto color=input.vertices[0].color;
    for(unsigned c=0;c<3;++c) albedo[c]=decode(tap[c]*color[c]/255.);
    const bool lit=!input.state.fullbright;
    const V3 direction{{lighting.lightDirection[0],lighting.lightDirection[1],lighting.lightDirection[2]}};
    const auto atmosphere=atmos(pos,normal,lit?direction:V3{},lit,lighting,fog); V3 result=albedo;
    if(lit) {
        const double nl=bound(dot(normal,direction));
        for(unsigned c=0;c<3;++c) result[c]=(lighting.classicMode?
            decode(atmosphere.ambient[c]*.9+encode(std::min(std::pow(nl,1.2),shadow))*atmosphere.sun[c]*1.35*.7):
            atmosphere.ambient[c]+std::min(nl,shadow)*atmosphere.sun[c])*albedo[c];
        if(input.state.hasLocalLights) {
            const auto local=localColor(input.state.localLights,pos,normal,false,lighting.classicMode!=0,albedo);
            for(unsigned c=0;c<3;++c) result[c]+=local[c];
        }
    }
    if(fog) {
        const auto& plane=input.state.waterPlane;
        const double side=pos[0]*plane[0]+pos[1]*plane[1]+pos[2]*plane[2]+plane[3];
        if(side>0) for(unsigned c=0;c<3;++c)
            result[c]=result[c]*atmosphere.atten[0]+decode(atmosphere.additive[c]*2)*fog->skyHdrScale;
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
    V4 output{};
    for(unsigned c=0;c<3;++c) output[c]=static_cast<float>(bound(result[c]*lighting.preExposure*(lit&&lighting.classicMode?1.1:1),0,65504));
    output[3]=tap[3]*color[3]/255.f; return output;
}
static std::array<float,12> skin(const Simple& input)
{
    std::array<float,12> output{}; double total=0;
    for(float value:input.vertices[0].weights) total+=value-std::floor(value);
    require(total>0,"independent skin oracle has actual normalized influence weights");
    for(float value:input.vertices[0].weights) {
        const double weight=(value-std::floor(value))/total; if(weight==0) continue;
        const auto joint=static_cast<std::size_t>(std::floor(value));
        require(joint<input.pose.skin.joints.size(),"independent skin oracle references owned palette");
        for(unsigned c=0;c<12;++c) output[c]+=static_cast<float>(weight*input.pose.skin.joints[joint][c]);
    }
    return output;
}
static V3 eyeSimple(const Simple& input,unsigned x,unsigned y)
{
    const auto& p=input.pose.modelViewProjection;
    const double ndcX=2.*(x+.5)/extent-1,ndcY=1-2.*(y+.5)/extent;
    if(input.rigged) {
        const auto s=skin(input); const double z=s[10]*input.vertices[0].position[2]+s[11];
        return {{(ndcX-p[3])/p[0],(ndcY-p[7])/p[5],input.pose.modelView[10]*z+input.pose.modelView[11]}};
    }
    const V3 object{{(ndcX-p[3])/p[0],(ndcY-p[7])/p[5],input.vertices[0].position[2]}};
    V3 eye{}; for(unsigned r=0;r<3;++r) {
        eye[r]=input.pose.modelView[r*4+3];
        for(unsigned c=0;c<3;++c) eye[r]+=input.pose.modelView[r*4+c]*object[c];
    }
    return eye;
}
static V3 normalSimple(const Simple& input)
{
    const auto& original=input.vertices[0].normal; V3 output{};
    if(input.rigged) {
        const auto s=skin(input); V3 jointNormal{};
        for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) jointNormal[r]+=s[r*4+c]*original[c];
        for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) output[r]+=input.pose.modelView[r*4+c]*jointNormal[c];
    } else for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) output[r]+=input.pose.normalTransform[r*4+c]*original[c];
    return unit(output);
}
static Simple riggedSimple()
{
    Simple input; input.rigged=true; input.normal({{.6,0,.8}});
    for(auto& vertex:input.vertices) vertex.weights={{.25f,1.75f,109,0}};
    input.pose.skin.joints={{{.8f,0,0,.1f,0,1.1f,0,-.2f,0,0,1.3f,.15f}},
        {{1.2f,0,0,-.1f,0,.9f,0,.2f,0,0,.7f,.25f}}};
    input.pose.modelView=identity(); input.pose.modelView[3]=.07f; input.pose.modelView[7]=-.09f;
    input.pose.modelView[11]=-1.5f; input.pose.modelViewProjection=identity();
    input.pose.modelViewProjection[0]=1/1.1f; input.pose.modelViewProjection[3]=-.02f/1.1f;
    input.pose.modelViewProjection[5]=1/.95f; input.pose.modelViewProjection[7]=-.01f/.95f;
    input.pose.modelViewProjection[11]=1.35f; return input;
}
static Image drawSimple(ID3D12Device* device,ID3D12CommandQueue* queue,std::vector<Simple> inputs,
    const TerrainLightingParameters& lighting,const AlphaBlendAtmosphereParameters* fogInput=nullptr,
    bool occluder=false,V4 background={{0,0,0,0}},std::unique_ptr<DirectionalShadowRenderer> maps={})
{
    auto packet=captureSimple(inputs); auto view=cameraSimple(inputs); auto pbr=probeLighting(false);
    auto fog=fogInput?*fogInput:AlphaBlendAtmosphereParameters{}; AlphaBlendSceneRecorder recorder; std::string diagnostic;
    const UINT64 before=messages->GetNumStoredMessages();
    const HRESULT hr=recorder.create(device,packet,view,lighting,&diagnostic,fogInput?&fog:nullptr,&pbr,maps.get());
    const UINT64 after=messages->GetNumStoredMessages(); samplerRanges.emplace_back(before,after);
    unsigned known=0;
    for(UINT64 i=before;i<after;++i) {
        SIZE_T bytes=0; messages->GetMessage(i,nullptr,&bytes); std::vector<unsigned char> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        require(SUCCEEDED(messages->GetMessage(i,message,&bytes)),"ordinary bounded sampler diagnostic read");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_WARNING&&std::strstr(message->pDescription,
            "ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")) ++known;
    }
    require(known<=packet.geometry().textures().size(),"known noncomparison sampler warning bounded by actual existing image count");
    if(FAILED(hr)) std::cerr<<"ordinary create=0x"<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&recorder.ready()&&!recorder.recorded(),"ordinary native recorder owns all source data before commands");
    std::size_t draws=0,spots=0,active=0,rigged=0;
    for(const auto& input:inputs) {
        if(input.state.fullbright||input.state.particle||!input.state.hasLocalLights) continue;
        std::size_t count=0; bool cone=false;
        for(unsigned i=1;i<8;++i) {
            const auto& d=input.state.localLights.diffuse[i];
            if(input.state.localLights.attenuation[i][0]!=0&&(d[0]!=0||d[1]!=0||d[2]!=0)) {
                ++count; cone=cone||input.state.localLights.attenuation[i][2]<1;
            }
        }
        if(count) { ++draws; spots+=cone?1:0; active+=count; rigged+=input.rigged?1:0; }
    }
    require(recorder.simpleLocalLightDrawCount()==draws&&recorder.simpleSpotLightDrawCount()==spots&&
        recorder.simpleActiveLocalLightCount()==active&&recorder.simpleRiggedLocalLightDrawCount()==rigged,
        "ordinary telemetry exactly counts per-draw active slots/cones/skin while excluding particle/fullbright");
    // Destroy all callers before recording. The recorder owns skin, local
    // packets, animated image, atmosphere and native map resources itself.
    inputs.clear(); inputs.shrink_to_fit(); packet={}; view={}; pbr={}; fog={}; maps.reset();
    Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"ordinary native recording context");
    const UINT64 clearBefore=messages->GetNumStoredMessages(); target.clear(commands.list(),background,occluder);
    clearRanges.emplace_back(clearBefore,messages->GetNumStoredMessages());
    require(FAILED(recorder.recordRange(commands.list(),target.color.Get(),target.depth.Get(),extent,extent,0,0))&&
        !recorder.recorded(),"ordinary invalid range rejects before first valid upload");
    require(SUCCEEDED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"ordinary native forward local-light replay");
    require(FAILED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"ordinary immutable generation cannot duplicate local contribution");
    return readback(device,target,commands);
}
static void checkSimple(const Image& image,const Simple& input,const TerrainLightingParameters& lighting,
    const char* label,const AlphaBlendAtmosphereParameters* fog=nullptr,V4 background={{0,0,0,0}},double shadow=1)
{
    const auto normal=normalSimple(input);
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
        const auto source=oracleSimple(input,eyeSimple(input,x,y),normal,lighting,fog,shadow);
        const auto expected=blend(source,background,input.state);
        for(unsigned c=0;c<4;++c) close(image.pixel(x,y)[c],expected[c],label,.003f+std::abs(expected[c])*.0015f);
        close(image.depth[y*extent+x],input.state.depthWrite?.5f:1.f,"local lights preserve authored native depth writes",.000001f);
    }
}
static void pointsConesRadius(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto lighting=directLighting(); lighting.sunlight={{0,0,0}}; lighting.ambient={{.03f,.04f,.02f}};
    lighting.preExposure=1.6f;
    for(bool classic:{false,true}) for(bool rigged:{false,true}) {
        lighting.classicMode=classic?1.f:0.f; Simple input=rigged?riggedSimple():Simple{};
        for(float falloff:{.8f,.9f}) for(float radius:{.65f,1.6f,4.f}) {
            input.state.localLights={};
            addLight(input.state.localLights,1,{{.2,-.1,0}},{{0,0,-1}},radius,falloff,true,{{.8,.4,.6}});
            checkSimple(drawSimple(device,queue,{input},lighting),input,lighting,
                "stock ordinary point radius/falloff reconstruction in modern/classic and static/weighted skin");
        }
        input.state.localLights={};
        addLight(input.state.localLights,7,{{0,0,0}},{{0,0,-1}},4,.9f,false,{{.8,.4,.6}});
        const auto facing=drawSimple(device,queue,{input},lighting);
        checkSimple(facing,input,lighting,"stock ordinary directional cone angular square and seven-slot upper endpoint");
        auto off=input; off.state.localLights.direction[7]={{-1,0,0,0}};
        const auto sideways=drawSimple(device,queue,{off},lighting);
        checkSimple(sideways,off,lighting,"sideways cone strong angular contrast prevents point-light substitution");
        require(facing.pixel(8,8)[0]-sideways.pixel(8,8)[0]>.08f,"independent cone contrast detects ignoring direction/is_pointlight");
        off.state.localLights.attenuation[7][2]=1;
        const auto forcedPoint=drawSimple(device,queue,{off},lighting);
        checkSimple(forcedPoint,off,lighting,"actual is_pointlight flag overrides sideways cone direction");
        require(forcedPoint.pixel(8,8)[0]-sideways.pixel(8,8)[0]>.08f,"point flag override has observed RGB contrast");
        input.state.localLights.direction[7]={{0,0,1,0}};
        checkSimple(drawSimple(device,queue,{input},lighting),input,lighting,
            "stock negative cone dot clamps against zero point flag before squaring");
        input.state.localLights.attenuation[7][2]=-.5f;
        const auto negative=drawSimple(device,queue,{input},lighting);
        checkSimple(negative,input,lighting,"actual negative cone floor is squared without invented positive-cone cutoff");
        require(negative.pixel(8,8)[0]>sideways.pixel(8,8)[0]+.008f,"negative floor numerical control detects cone-clamp rewriting");
        input.state.localLights={};
        for(unsigned i=1;i<8;++i) addLight(input.state.localLights,i,{{.05*i,-.03*i,.1}},
            {{0,0,-1}},3.f+.2f*static_cast<float>(i),.8f+.01f*static_cast<float>(i),i%2!=0,
            {{.05*i,.09*(8-i),.025*i}});
        const auto all=drawSimple(device,queue,{input},lighting);
        checkSimple(all,input,lighting,"all seven independent per-slot colors and point/cone flags accumulate once");
        auto ignored=input; addLight(ignored.state.localLights,0,{{0,0,0}},{{0,0,-1}},5,.9f,true,{{64,32,16}});
        const auto withZero=drawSimple(device,queue,{ignored},lighting);
        require(all.pixels==withZero.pixels&&all.depth==withZero.depth,"slot zero contributes neither local HDR nor native depth");
        input.state.hasLocalLights=false;
        checkSimple(drawSimple(device,queue,{input},lighting),input,lighting,"explicit absent packet contributes no local color");
    }
    std::cout<<"[PASS] Ordinary SIMPLE native local lighting: modern/classic, static+weighted skin, reconstructed radius/falloff, strong cone/point controls, negative cone floor, seven colors and ignored slot0"<<std::endl;
}
static void ownershipAlphaAnimationFog(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto lighting=directLighting(); lighting.sunlight={{.4f,.3f,.2f}}; lighting.ambient={{.1f,.2f,.3f}};
    lighting.preExposure=1.7f; Simple left,right=riggedSimple();
    addLight(left.state.localLights,1,{{0,0,0}},{{0,0,-1}},4,.9f,true,{{.8,0,0}});
    addLight(right.state.localLights,7,{{0,0,0}},{{0,0,-1}},4,.9f,false,{{0,.8,.2}});
    left.pose.modelViewProjection[0]*=.5f; left.pose.modelViewProjection[3]=-.5f;
    right.pose.modelViewProjection[0]*=.5f; right.pose.modelViewProjection[3]=-.5f*.02f/1.1f+.5f;
    const auto split=drawSimple(device,queue,{left,right},lighting);
    for(const auto& part:std::array<std::pair<const Simple*,unsigned>,2>{{{&left,4},{&right,12}}}) {
        const auto expected=oracleSimple(*part.first,eyeSimple(*part.first,part.second,8),normalSimple(*part.first),lighting);
        for(unsigned c=0;c<4;++c) close(split.pixel(part.second,8)[c],expected[c],
            "destroyed static and rigged producers retain distinct per-draw local tables",.004f);
    }
    Simple input;
    addLight(input.state.localLights,1,{{.1,.1,0}},{{0,0,-1}},3,.9f,true,{{.9,.3,.7}});
    addLight(input.state.localLights,7,{{-.2,0,0}},{{0,0,-1}},4,.8f,false,{{.1,.6,.4}});
    input.image=texture(8161,{{.8f,.6f,.4f,.2f},{.2f,.7f,.5f,.7f},{.3f,.4f,.9f,.4f},{.9f,.2f,.6f,.9f}},2,2);
    input.uv(.1f,.1f); input.state.depthWrite=true; input.state.blendEnabled=true;
    input.state.alphaBlendSource=1; input.state.alphaBlendDestination=0;
    const V4 background{{.08f,.12f,.16f,.6f}};
    for(bool classic:{false,true}) for(float phase:{0.f,.5f}) {
        lighting.classicMode=classic?1.f:0.f; input.animation[3]=phase; input.animation[7]=phase;
        checkSimple(drawSimple(device,queue,{input},lighting,nullptr,false,background),input,lighting,
            "animated alpha lookup precedes ordinary local lighting and exact separate blend/depth",nullptr,background);
    }
    lighting.classicMode=0; input.state.textureSwizzle={{6405,6404,6403,6406}};
    checkSimple(drawSimple(device,queue,{input},lighting,nullptr,false,background),input,lighting,
        "authored diffuse swizzle/albedo is shared by local and sun color before blend",nullptr,background);
    input.state.textureSwizzle={{6403,6404,6405,6406}}; input.state.blendEnabled=false;
    input.image=texture(8161,{{.8f,.6f,.4f,.5f}}); const float alpha=.5f*128/255.f;
    const auto keep=drawSimple(device,queue,{input},lighting); close(keep.pixel()[3],alpha,"local light never changes authored final alpha");
    input.state.minimumAlpha=alpha+.01f;
    const auto cut=drawSimple(device,queue,{input},lighting);
    close(cut.pixel()[0],0,"ordinary final-alpha cutoff applies before any local lighting"); close(cut.depth[136],1,"cut local-lit fragment preserves opaque native depth");
    input.state.minimumAlpha=alpha-.01f; input.state.depthWrite=false;
    const auto occluded=drawSimple(device,queue,{input},lighting,nullptr,true);
    close(occluded.pixel(4,8)[0],0,"opaque native D32 occludes local-lit alpha"); close(occluded.depth[132],.2f,"opaque depth remains authoritative");
    const auto foreground=oracleSimple(input,eyeSimple(input,12,8),normalSimple(input),lighting);
    for(unsigned c=0;c<4;++c) close(occluded.pixel(12,8)[c],foreground[c],"unoccluded ordinary local-lit fragment survives",.004f);
    close(occluded.depth[140],1,"ordinary no-depth-write remains unchanged by lights");
    input.state.minimumAlpha=0; input.state.waterPlane={{0,0,1,0}}; input.state.waterSign=-1;
    AlphaBlendAtmosphereParameters fog; fog.waterFogColor={{.2f,.4f,.6f,1}}; fog.waterFogDensity=12; fog.waterFogKS=.6f;
    for(bool classic:{false,true}) {
        lighting.classicMode=classic?1.f:0.f;
        checkSimple(drawSimple(device,queue,{input},lighting,&fog),input,lighting,
            "ordinary seven-light sum precedes native water fog, classic scale and exposure",&fog);
    }
    input.state.waterPlane={{0,0,1,2}}; input.state.waterSign=1; lighting.classicMode=0;
    lighting.blueDensity={{.05f,.09f,.02f}}; lighting.hazeDensity=.03f; lighting.densityMultiplier=.4f; lighting.cloudShadow=.2f;
    fog.blueHorizon={{.3f,.5f,.7f}}; fog.hazeHorizon=.2f; fog.distanceMultiplier=3; fog.skyHdrScale=1.3f;
    checkSimple(drawSimple(device,queue,{input},lighting,&fog),input,lighting,"ordinary sky fog follows local summation before exposure",&fog);
    lighting=directLighting(); input.state.fullbright=true; input.state.depthWrite=true;
    const auto unlit=drawSimple(device,queue,{input},lighting);
    checkSimple(unlit,input,lighting,"fullbright ignores supplied local tables and keeps identical authored RGB/alpha");
    input.state.localLights={}; const auto noLights=drawSimple(device,queue,{input},lighting);
    require(unlit.pixels==noLights.pixels&&unlit.depth==noLights.depth,"fullbright local-light exclusion is bit-identical");
    std::cout<<"[PASS] Ordinary alpha per-draw ownership: animated/swizzled textures, split static+skin tables, authored alpha/cutoff, blend, D32 occlusion/no-write, water/sky fog and fullbright"<<std::endl;
}
static std::unique_ptr<DirectionalShadowRenderer> solidMaps(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    DirectionalShadowParameters p; p.identity={801,1,8200,1}; p.inverseProjection=identity(); p.clip={{4,8,16,32}};
    for(unsigned i=0;i<4;++i) {
        p.cascadeExtent[i]={16,16};
        p.eyeToShadow[i]={{.25f,0,0,.5f,0,.25f,0,.5f,0,0,-.5f,0,0,0,0,1}};
    }
    std::array<GrassVertex,4> vertices{}; const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    for(unsigned i=0;i<4;++i) vertices[i].position={{i>=2?1.f:-1.f,i%2?1.f:-1.f,.25f}};
    DirectionalShadowCasterSource draw; draw.geometry.resource=8201; draw.geometry.revision=1;
    draw.geometry.vertices=vertices.data(); draw.geometry.vertexCount=4; draw.geometry.indices=indices.data(); draw.geometry.indexCount=6;
    draw.matrices.modelView=draw.matrices.modelViewProjection=identity(); draw.state.cullEnabled=false;
    std::array<DirectionalShadowCascadeSource,4> cascades{};
    for(auto& cascade:cascades) { cascade.complete=true; cascade.draws=&draw; cascade.drawCount=1; }
    DirectionalShadowSnapshot packet; require(packet.capture(p,cascades)==GrassCheck::Ready,"independent full-map native sun occluder");
    auto maps=std::make_unique<DirectionalShadowRenderer>(); std::string diagnostic;
    require(SUCCEEDED(maps->create(device,packet,&diagnostic)),"solid native sun-map producer owns casters");
    packet={}; vertices={}; draw={}; cascades={}; CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&
        SUCCEEDED(maps->record(commands.list()))&&SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),
        "native solid sun maps submitted/retired before ordinary local receiver"); return maps;
}
static void sunShadowIndependent(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    Simple input; input.state.depthWrite=true;
    addLight(input.state.localLights,1,{{0,0,0}},{{0,0,-1}},4,.9f,true,{{.8,.3,.6}});
    auto lighting=directLighting(); lighting.ambient={{.1f,.2f,.3f}};
    for(bool classic:{false,true}) {
        lighting.classicMode=classic?1.f:0.f;
        const auto darkSun=drawSimple(device,queue,{input},lighting,nullptr,false,{{0,0,0,0}},solidMaps(device,queue));
        checkSimple(darkSun,input,lighting,"native sun shadow affects direct term while hardware local colors remain independent",nullptr,{{0,0,0,0}},0);
        auto without=input; without.state.localLights={};
        const auto noLocal=drawSimple(device,queue,{without},lighting,nullptr,false,{{0,0,0,0}},solidMaps(device,queue));
        require(darkSun.pixel()[0]-noLocal.pixel()[0]>.08f,"fully shadowed native sun leaves strong independent local-light contribution");
    }
    std::cout<<"[PASS] Ordinary local lights remain independent of fully occluded native directional sun maps, including classic mode and retained map lifetime"<<std::endl;
}
}
int main(int argc,char** argv)
{
    simple_alpha_local_test::captureChecks();
    if(argc==2&&std::strcmp(argv[1],"--cpu-only")==0) return 0;
    require(argc==1,"ordinary alpha local test accepts only optional --cpu-only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"ordinary local D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"ordinary local DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc);
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    require(device!=nullptr,"ordinary local hardware D3D12 device required"); Com<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"ordinary local bounded debug message queue");
    simple_alpha_local_test::messages=info.Get(); D3D12_COMMAND_QUEUE_DESC qd={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue))),"ordinary local direct queue");
    simple_alpha_local_test::pointsConesRadius(device.Get(),queue.Get());
    simple_alpha_local_test::ownershipAlphaAnimationFog(device.Get(),queue.Get());
    simple_alpha_local_test::sunShadowIndependent(device.Get(),queue.Get());
    unsigned clearWarnings=0,samplerWarnings=0;
    for(UINT64 i=0;i<info->GetNumStoredMessages();++i) {
        SIZE_T bytes=0; info->GetMessage(i,nullptr,&bytes); std::vector<unsigned char> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        require(SUCCEEDED(info->GetMessage(i,message,&bytes)),"ordinary local debug diagnostic read");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"ordinary local new D3D12 error/corruption"); }
        if(message->Severity!=D3D12_MESSAGE_SEVERITY_WARNING) continue;
        const auto inRange=[i](const auto& ranges) { return std::any_of(ranges.begin(),ranges.end(),[i](const auto& r){return i>=r.first&&i<r.second;}); };
        if(inRange(simple_alpha_local_test::clearRanges)&&
            (message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE||
             message->ID==D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE)) ++clearWarnings;
        else if(inRange(simple_alpha_local_test::samplerRanges)&&std::strstr(message->pDescription,
            "ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")) ++samplerWarnings;
        else { std::cerr<<message->pDescription<<std::endl; require(false,"ordinary local new/unclassified D3D12 warning"); }
    }
    require(info->GetNumMessagesDiscardedByMessageCountLimit()==0,"ordinary debug validation drops no evidence");
    std::cout<<"[PASS] Ordinary local D3D12: no new warnings/errors/corruption; bounded unchanged fixture clear warnings="
        <<clearWarnings<<", existing image-sampler warnings="<<samplerWarnings<<std::endl;
    return 0;
}
