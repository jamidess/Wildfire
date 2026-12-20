// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual native opaque water haze, followed by the existing native optical
// checkpoint. The haze L/D oracle below is independent of the production
// shader; the optical continuation keeps the existing terminal optics oracle.
#define NOMINMAX
#include <windows.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <vector>
#include "../firedodo_native_water_renderer.h"
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_alpha_blend_scene.h"
#include "../firedodo_native_glow_scene.h"
#include "../firedodo_native_bloom_scene.h"
#include "../firedodo_native_grass_renderer.h"
#include "../firedodo_native_resolved_scene_queue.h"
#include "../firedodo_native_water_scene_inputs.h"
#include "../firedodo_native_water_exclusion.h"
#include "../firedodo_native_water_exclusion_scene.h"
#include "../firedodo_native_water_haze_scene.h"
#include "../firedodo_native_water_scene_recorder.h"

// Include globally every dependency before this reusable, private harness.
// Its unchanged main remains in this namespace and is never called here.
namespace inputs_fixture {
#include "firedodo_native_water_scene_inputs_test.cpp"
}
namespace old=inputs_fixture;
namespace base=inputs_fixture::base;
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
using V4=std::array<float,4>;
using D4=std::array<double,4>;
constexpr unsigned side=base::side;
static void require(bool value,const char* label) { old::require(value,label); }

struct HazeMesh {
    std::vector<WaterHazeVertex> vertices;
    std::vector<std::uint32_t> indices;
    WaterHazeDrawState state;
    explicit HazeMesh(bool above=true) {
        if(above) {
            // Raw geometry and a nonidentity COLUMN-vector MVP produce the
            // exact [2,14)^2 patch at .75. There is no optical displacement.
            vertices={{{{-.5f,-.5f,.5f}}},{{{-.5f,.5f,.5f}}},{{{.5f,-.5f,.5f}}},{{{.5f,.5f,.5f}}}};
            indices={0,2,1,2,3,1};
            state.mvp[0]=state.mvp[5]=1.5f; state.mvp[10]=.5f; state.mvp[11]=.5f;
        } else {
            // Actual stock fullscreen GL clip triangle: CCW, BACK culling.
            vertices={{{{-1,-1,0}}},{{{3,-1,0}}},{{{-1,3,0}}}}; indices={0,1,2};
            state.cullEnabled=true; state.cullFace=0x0405; state.frontFace=0x0901;
        }
    }
    WaterHazeDrawSource source(Id id=2300) const {
        WaterHazeDrawSource result; result.resource=id; result.revision=1;
        result.vertices=vertices.data(); result.vertexCount=vertices.size();
        result.indices=indices.data(); result.indexCount=indices.size(); result.state=state; return result;
    }
};
static WaterHazeParameters parameters(bool above=true) {
    base::Fixture optical; base::configure(optical,.75f,13);
    WaterHazeParameters result; result.aboveWater=above?1:-1;
    result.inverseProjection=optical.shadow.inverseProjection();
    result.waterPlane={{0,0,1,above?13.f:-2.f}};
    result.fogColor={{.03f,.35f,.72f,.6f}}; result.density=2.25f; result.ks=.8f;
    result.depthSampler.filter=result.exclusionSampler.filter=WaterSceneFilter::Point;
    return result;
}
static std::shared_ptr<WaterHazeRenderer> hazeRenderer(ID3D12Device* device,
    const WaterHazeParameters& params,Id frame=703,Extent extent={side,side},bool empty=false)
{
    HazeMesh mesh(params.aboveWater>0); auto source=mesh.source(); WaterHazeSnapshot packet;
    const bool noDraw=empty||!params.enabled;
    require(packet.capture({frame,1,2301,1},extent,params,noDraw?nullptr:&source,noDraw?0:1)==GrassCheck::Ready,
        "own actual raw haze tape and scalar packet");
    auto result=std::make_shared<WaterHazeRenderer>(); std::string diagnostic;
    const HRESULT hr=result->create(device,packet,&diagnostic);
    if(FAILED(hr)) std::cerr<<"haze create="<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&result->ready()&&!result->recorded(),"actual native haze shader/PSO create");
    mesh.vertices[0].position={{100,100,100}}; mesh.indices[0]=99; mesh.state.mvp[0]=99;
    packet={}; return result;
}
static double linear(double value) {
    return value<=.04045?value/12.92:std::pow((value+.055)/1.055,2.4);
}
static std::array<double,3> eyeAt(const WaterHazeParameters& params,unsigned x,unsigned y,float depth) {
    const D4 clip{{(double(x)+.5)*2/side-1,1-(double(y)+.5)*2/side,double(depth)*2-1,1}};
    D4 eye{}; for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c)
        eye[r]+=double(params.inverseProjection[r*4+c])*clip[c];
    return {{eye[0]/eye[3],eye[1]/eye[3],eye[2]/eye[3]}};
}
struct FogValue { std::array<double,3> scattered{}; double transmitted=1,opaqueAlpha=1; bool submerged=false; };
// Independent stock waterFogF equations, evaluated in double. Ordinary
// fixtures avoid the zero denominator; density zero uses its clear limit.
static FogValue stockFog(const WaterHazeParameters& params,const std::array<double,3>& eye) {
    FogValue result; double plane=params.waterPlane[3],distance=0;
    for(unsigned c=0;c<3;++c) { plane+=eye[c]*params.waterPlane[c]; distance+=eye[c]*eye[c]; }
    if(plane>0||params.density==0) return result;
    result.submerged=true; distance=std::sqrt(distance);
    std::array<double,3> view{},intersection{}; double es=0;
    for(unsigned c=0;c<3;++c) { view[c]=eye[c]/distance; es-=view[c]*params.waterPlane[c]; }
    if(params.waterPlane[3]>0) for(unsigned c=0;c<3;++c) intersection[c]=view[c]*params.waterPlane[3]/es;
    double thickness=0; for(unsigned c=0;c<3;++c) thickness+=(eye[c]-intersection[c])*(eye[c]-intersection[c]);
    thickness=(std::max)(std::sqrt(thickness),.1);
    const double kd=params.density,ks=params.ks,F=.98;
    const double t1=-kd*std::pow(F,ks*(std::max)(-double(params.waterPlane[3]),0.));
    const double t2=kd+ks*es,t3=std::pow(F,t2*thickness)-1;
    require(std::abs(t2)>1e-4,"independent haze oracle avoids singular integral");
    const double L=std::pow((std::min)(t1/t2*t3,1.),1./1.7);
    result.transmitted=std::pow(F,thickness*kd);
    result.opaqueAlpha=std::pow(result.transmitted,1.7);
    for(unsigned c=0;c<3;++c) result.scattered[c]=linear(params.fogColor[c])*L;
    return result;
}
static bool hazeCovered(const WaterHazeParameters& params,unsigned x,unsigned y,float depth,unsigned char mask,bool empty=false) {
    if(!params.enabled||empty) return false;
    return params.aboveWater<0 || (x>=2&&x<14&&y>=2&&y<14&&mask==255&&.75f<=depth);
}
static D4 opaqueFog(const FogValue& fog,const V4& before,bool forwardExponent=false) {
    const double a=forwardExponent?fog.transmitted:fog.opaqueAlpha; D4 result{};
    for(unsigned c=0;c<3;++c) result[c]=fog.scattered[c]+a*before[c];
    result[3]=a*before[3]; return result;
}
static float endpointUlp(float value) {
    if(value==0) return std::ldexp(1.f,-24);
    int exponent=0; std::frexp(std::abs(value),&exponent);
    return std::ldexp(1.f,(std::max)(-24,exponent-11));
}
static void closeScalar(float actual,double expected,const char* label,unsigned arithmetic=64) {
    // Two endpoint half storage steps plus a standard operation-count gamma.
    // Controls below must differ by more than this same bound, pixel by pixel.
    const float value=static_cast<float>(expected);
    const float bound=2*endpointUlp(value)+base::arithmeticBound(value,arithmetic);
    if(!std::isfinite(actual)||std::abs(double(actual)-expected)>bound) {
        std::cerr<<label<<" actual="<<actual<<" expected="<<expected<<" bound="<<bound<<std::endl;
        require(false,label);
    }
}
struct Counters { unsigned changed=0,unchanged=0,alpha=0,wrongD=0,wrongSrgb=0,twice=0,excluded=0,tie=0; };
static Counters checkHaze(const WaterHazeParameters& params,const base::Output& before,const base::Output& after,
    const std::vector<unsigned char>& mask,bool empty=false)
{
    require(before.depth==after.depth,"opaque haze preserves every original D32 byte"); Counters count;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const unsigned n=y*side+x; V4 src{}; for(unsigned c=0;c<4;++c) src[c]=before.color[0][n*4+c];
        const bool covered=hazeCovered(params,x,y,before.depth[n],mask[n],empty);
        if(params.aboveWater>0&&mask[n]==0&&x>=2&&x<14&&y>=2&&y<14) ++count.excluded;
        if(!covered) {
            for(unsigned c=0;c<4;++c) require(after.color[0][n*4+c]==src[c],"dry/excluded/outside/disabled haze keeps RGBA exact");
            ++count.unchanged; continue;
        }
        const auto fog=stockFog(params,eyeAt(params,x,y,before.depth[n]));
        const auto expected=opaqueFog(fog,src),wrongD=opaqueFog(fog,src,true);
        if(before.depth[n]==.75f) ++count.tie;
        for(unsigned c=0;c<4;++c) {
            const float actual=after.color[0][n*4+c]; closeScalar(actual,expected[c],"opaque haze stock L + D^1.7 blend");
            const double bound=2*endpointUlp(static_cast<float>(expected[c]))+base::arithmeticBound(static_cast<float>(expected[c]),64);
            count.changed+=std::abs(expected[c]-src[c])>bound;
            count.wrongD+=std::abs(expected[c]-wrongD[c])>bound;
            if(c==3) count.alpha+=std::abs(expected[c]-src[c])>bound;
            const double twice=c<3?fog.scattered[c]+fog.opaqueAlpha*expected[c]:fog.opaqueAlpha*expected[c];
            count.twice+=std::abs(expected[c]-twice)>bound;
            if(c<3&&fog.scattered[c]>0) {
                const double noDecode=fog.scattered[c]/linear(params.fogColor[c])*params.fogColor[c]+fog.opaqueAlpha*src[c];
                count.wrongSrgb+=std::abs(expected[c]-noDecode)>bound;
            }
        }
    }
    return count;
}
static void rectCard(base::Card& card,unsigned left,unsigned right) {
    const float l=float(left)*2/side-1,r=float(right)*2/side-1;
    card.vertices[0].position[0]=card.vertices[1].position[0]=l;
    card.vertices[2].position[0]=card.vertices[3].position[0]=r;
    card.state.blendEnabled=false;
}
static void coreCases(ID3D12Device* device,ID3D12CommandQueue* queue) {
    Counters total; unsigned cases=0;
    for(unsigned kind=0;kind<8;++kind) {
        auto params=parameters(kind!=4&&kind!=5); bool empty=kind==6;
        if(kind==1) { params.density=6; params.ks=1.4f; params.fogColor={{.7f,.02f,.15f,1}}; }
        if(kind==1) { params.inverseProjection[3]=.375f; params.inverseProjection[7]=-.25f; }
        if(kind==2) params.density=0;
        if(kind==3) params.enabled=false;
        if(kind==5) { params.density=.7f; params.ks=.3f; params.waterPlane[3]=-5; params.fogColor={{.6f,.1f,.04f,0}}; }
        // At pixel centers this control checks linear filtering/depth ties,
        // readonly-DSV/SRV binding and unchanged D32. It does not uniquely
        // discriminate the hardware guard from the manual sampled guard.
        if(kind==7) params.depthSampler.filter=WaterSceneFilter::Linear;
        auto haze=hazeRenderer(device,params,703,{side,side},empty);
        std::shared_ptr<WaterExclusionRenderer> exclusion=old::exclusionRenderer(device);
        const std::weak_ptr<WaterExclusionRenderer> producer=exclusion;
        base::Target target; target.create(device); CloudCommandContext commands;
        require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"direct haze caller-owned list"); target.clear(commands.list());
        std::array<std::unique_ptr<AlphaBlendSceneRecorder>,4> cards;
        const float depths[]={.5f,.75f,.8125f,.9375f};
        for(unsigned k=0;k<4;++k) {
            base::Card card(2400+10*k,depths[k],{{{.18f+.13f*k,.63f-.11f*k,.09f+.2f*k,.625f}}},true);
            rectCard(card,k*4,(k+1)*4); cards[k]=std::make_unique<AlphaBlendSceneRecorder>();
            base::createCard(device,card,*cards[k]);
            require(SUCCEEDED(cards[k]->record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"actual native asymmetric opaque depth/color producer");
        }
        require(SUCCEEDED(exclusion->record(commands.list())),"actual ordered private-depth mask before haze");
        old::SceneReadback before,after; before.record(device,commands.list(),target.color.Get(),target.depth.Get());
        require(SUCCEEDED(haze->record(commands.list(),target.color.Get(),target.depth.Get(),exclusion->texture(),side,side))&&haze->recorded(),"native raw-water haze exactly once on caller list");
        require(FAILED(haze->record(commands.list(),target.color.Get(),target.depth.Get(),exclusion->texture(),side,side)),"haze cannot duplicate its immutable generation");
        after.record(device,commands.list(),target.color.Get(),target.depth.Get());
        old::BytesReadback mask; base::transition(commands.list(),exclusion->texture(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        mask.record(device,commands.list(),exclusion->texture());
        base::transition(commands.list(),exclusion->texture(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        // The renderer, not these caller handles, must retain sampled/input
        // resources until the terminal readbacks retire.
        target={};
        require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"retire direct haze plus source/mask consumers");
        // The exclusion's upload tape is live until this fence; the haze
        // renderer retains the sampled mask after the producer is released.
        exclusion.reset(); require(producer.expired(),"retired exclusion owner can die while haze retains the sampled mask");
        const auto maskBytes=mask.copy(); require(maskBytes==old::exclusionOracle(old::exclusionTape()).mask,"haze never changes owned exclusion bytes");
        const auto counts=checkHaze(params,before.copy(),after.copy(),maskBytes,empty);
        if(params.enabled&&params.density>0&&!empty) {
            require(counts.changed>0&&counts.alpha>0&&counts.wrongD>0&&counts.wrongSrgb>0&&counts.twice>0,
                "nonvacuous haze rejects omission, forward exponent, encoded fog and duplicate haze");
            if(params.aboveWater<0) require(counts.unchanged==0,"stock CCW BACK-cull underwater fullscreen triangle actually covers all pixels");
            else require(counts.unchanged>0&&counts.excluded>0&&counts.tie>0,"above-water raw patch has exact tie/dry/exclusion controls");
        } else require(counts.changed==0,"zero-density/disabled/empty haze are exact transparent controls");
        total.changed+=counts.changed; total.alpha+=counts.alpha; total.wrongD+=counts.wrongD;
        total.wrongSrgb+=counts.wrongSrgb; total.twice+=counts.twice; ++cases;
        std::cout<<"[PASS] Haze scalar case="<<kind<<" above="<<params.aboveWater<<" enabled="<<params.enabled
            <<" density="<<params.density<<" changed="<<counts.changed<<" alpha="<<counts.alpha<<" wrongD="<<counts.wrongD<<std::endl;
    }
    require(cases==8&&total.changed&&total.alpha&&total.wrongD&&total.wrongSrgb&&total.twice,"complete bounded opaque haze controls");
}

static void cpuCases() {
    auto params=parameters(); HazeMesh mesh; auto source=mesh.source(); WaterHazeSnapshot packet;
    const auto valid=[&] { require(packet.capture({703,1,2301,1},{side,side},params,&source,1)==GrassCheck::Ready,"haze CPU valid retry"); };
    const auto bad=[&] { require(packet.capture({703,1,2301,1},{side,side},params,&source,1)!=GrassCheck::Ready&&!packet.ready()&&
        packet.draws().empty()&&packet.vertices().empty()&&packet.indices().empty(),"invalid haze packet atomically drops old generation"); };
    valid(); params.density=std::numeric_limits<float>::quiet_NaN(); bad(); params=parameters(); valid();
    params.waterPlane[2]=2; bad(); params=parameters(); valid();
    params.inverseProjection[15]=0; bad(); params=parameters(); valid();
    params.depthSampler.filter=static_cast<WaterSceneFilter>(99); bad(); params=parameters(); valid();
    mesh.indices[2]=4; bad(); mesh.indices[2]=1; valid();
    mesh.vertices[0].position[0]=std::numeric_limits<float>::infinity(); bad(); mesh.vertices[0].position[0]=-.5f; valid();
    source.state.frontFace=0; bad(); source=mesh.source(); valid();
    const auto owned=packet.vertices()[0].position; mesh.vertices[0].position={{99,99,99}}; source.state.mvp[0]=99;
    require(packet.vertices()[0].position==owned&&packet.draws()[0].state.mvp[0]==1.5f,"haze owns actual geometry and column MVP after caller mutation");
    params.enabled=false;
    require(packet.capture({703,1,2301,1},{side,side},params,&source,1)==GrassCheck::InvalidData&&!packet.ready(),"disabled haze rejects advertised geometry");
    require(packet.capture({703,1,2301,1},{side,side},params,nullptr,0)==GrassCheck::Ready&&packet.draws().empty(),"disabled explicit empty packet valid");
    std::cout<<"[PASS] Haze CPU capture: finite camera/plane/samplers, actual indexed geometry/MVP ownership, atomic invalid controls and valid retries"<<std::endl;
}

static std::unique_ptr<NativeWaterSceneRecorder> nativeWater(ID3D12Device* device,base::Fixture& f,
    const NativeWaterSceneInputs& inputs,const DirectionalShadowRenderer& shadows,
    std::shared_ptr<WaterExclusionRenderer> exclusion,std::shared_ptr<WaterHazeRenderer> haze,bool terms=false)
{
    auto result=std::make_unique<NativeWaterSceneRecorder>(); std::string diagnostic; auto shadow=old::parameterOnly(f.shadow); HRESULT hr;
    { base::BaselineScope scope(true); hr=result->create(device,f.config,f.source,f.view,inputs,&diagnostic,&f.lighting,&f.probe,
        &f.local,&f.volume,true,&f.irradiance,&shadow,false,&shadows,std::move(exclusion),terms,std::move(haze)); }
    if(FAILED(hr)) std::cerr<<"haze continuation create="<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&result->ready()&&!result->recorded()&&result->sceneUploadCount()==0,"owned native haze/optics continuation create without scene upload"); return result;
}
struct ObservedWater final:WaterSceneRecording {
    NativeWaterSceneRecorder& source; ID3D12Device* device; old::SceneReadback original,hazed,checkpoint,restored;
    explicit ObservedWater(NativeWaterSceneRecorder& value,ID3D12Device* d):source(value),device(d) {}
    bool ready() const override { return source.ready(); } bool recorded() const override { return source.recorded(); }
    bool matchesDevice(ID3D12Device* d) const override { return source.matchesDevice(d); }
    Id frame() const override { return source.frame(); } Extent extent() const override { return source.extent(); }
    HRESULT preflight(ID3D12Resource* c,ID3D12Resource* z) const override { return source.preflight(c,z); }
    HRESULT recordOpaqueHaze(ID3D12GraphicsCommandList* list,ID3D12Resource* c,ID3D12Resource* z,unsigned w,unsigned h) override {
        original.record(device,list,c,z);
        const HRESULT hr=source.recordOpaqueHaze(list,c,z,w,h); if(SUCCEEDED(hr)) hazed.record(device,list,c,z); return hr;
    }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* c,ID3D12Resource* z,unsigned w,unsigned h) override {
        checkpoint.record(device,list,c,z); const HRESULT hr=source.record(list,c,z,w,h);
        if(SUCCEEDED(hr)) restored.record(device,list,c,z); return hr;
    }
    ID3D12Resource* outputColor() const override { return source.outputColor(); }
    ID3D12Resource* outputDepth() const override { return source.outputDepth(); }
};

static void rendererAdmissions(ID3D12Device* device,ID3D12Device* foreign,ID3D12CommandQueue* queue) {
    const auto params=parameters(); auto haze=hazeRenderer(device,params);
    auto mask=old::exclusionRenderer(device),alienMask=old::exclusionRenderer(foreign);
    base::Target target,shortTarget,alien; target.create(device); shortTarget.create(device,{},1,8); alien.create(foreign);
    require(haze->preflight(nullptr,target.depth.Get(),mask->texture())==E_INVALIDARG&&
        haze->preflight(target.color.Get(),target.color.Get(),mask->texture())==E_INVALIDARG&&
        haze->preflight(target.color.Get(),target.depth.Get(),target.color.Get())==E_INVALIDARG&&
        haze->preflight(target.depth.Get(),target.color.Get(),mask->texture())==E_INVALIDARG&&
        haze->preflight(shortTarget.color.Get(),target.depth.Get(),mask->texture())==E_INVALIDARG&&
        haze->preflight(target.color.Get(),shortTarget.depth.Get(),mask->texture())==E_INVALIDARG&&
        haze->preflight(alien.color.Get(),target.depth.Get(),mask->texture())==E_INVALIDARG&&
        haze->preflight(target.color.Get(),alien.depth.Get(),mask->texture())==E_INVALIDARG&&
        haze->preflight(target.color.Get(),target.depth.Get(),alienMask->texture())==E_INVALIDARG&&!haze->recorded(),
        "haze null/aliases/format/extent/canonical device reject before immutable attempt");
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"haze admission caller list");
    target.clear(commands.list()); require(SUCCEEDED(mask->record(commands.list())),"haze admission real owned mask");
    require(haze->record(commands.list(),target.color.Get(),target.depth.Get(),mask->texture(),8,side)==E_INVALIDARG&&!haze->recorded(),"haze wrong dimensions remain retryable");
    require(SUCCEEDED(haze->record(commands.list(),target.color.Get(),target.depth.Get(),mask->texture(),side,side)),"haze valid retry after all failures");
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"retire haze admission valid retry");
    std::cout<<"[PASS] Haze GPU admission: wrong source/device/extent/aliases/dimensions pre-command failure and successful actual retry"<<std::endl;
}

static void continuationAdmissions(ID3D12Device* device,ID3D12Device* foreign,ID3D12CommandQueue* queue) {
    const auto params=parameters(); auto haze=hazeRenderer(device,params);
    std::shared_ptr<WaterExclusionRenderer> mask=old::exclusionRenderer(device);
    NativeWaterSceneInputs inputs; require(SUCCEEDED(inputs.capture(device,703,1,{side,side},mask->texture(),old::sampling())),"admission pending haze/mask generation");
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"continuation admission list");
    auto shadows=old::neutralShadows(device,commands.list());
    base::Fixture optical; base::configure(optical,.75f,13); optical.config.layout=CloudTargetLayout::ViewerHDR;
    optical.config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT; const auto shadow=old::parameterOnly(optical.shadow);
    const auto rejectFactory=[&](const std::shared_ptr<WaterHazeRenderer>& badHaze,bool includeMask=true) {
        NativeWaterSceneRecorder candidate; std::string diagnostic;
        require(candidate.create(device,optical.config,optical.source,optical.view,inputs,&diagnostic,&optical.lighting,&optical.probe,
            &optical.local,&optical.volume,true,&optical.irradiance,&shadow,false,shadows.get(),includeMask?mask:nullptr,false,badHaze)==E_INVALIDARG&&
            !candidate.ready()&&!candidate.recorded()&&!mask->recorded(),"haze factory stale frame/extent/device/missing owned mask rejects before allocation/attempt");
    };
    rejectFactory(hazeRenderer(device,params,704)); rejectFactory(hazeRenderer(device,params,703,{8,8}));
    rejectFactory(hazeRenderer(foreign,params)); rejectFactory(haze,false);
    auto water=nativeWater(device,optical,inputs,*shadows,mask,haze);
    base::Target target,other; target.create(device); other.create(device); target.clear(commands.list()); other.clear(commands.list());
    require(water->record(commands.list(),target.color.Get(),target.depth.Get(),side,side)==E_INVALIDARG&&
        !mask->recorded()&&!haze->recorded()&&!water->recorded(),"missing required opaque haze stage fails before mask/water commands");
    require(water->recordOpaqueHaze(commands.list(),target.color.Get(),target.depth.Get(),8,side)==E_INVALIDARG&&
        !mask->recorded()&&!haze->recorded(),"bad haze dimensions preserve retryable source generation");
    require(SUCCEEDED(water->recordOpaqueHaze(commands.list(),target.color.Get(),target.depth.Get(),side,side))&&
        mask->recorded()&&haze->recorded()&&!water->recorded(),"valid opaque-stage retry records exactly one mask and haze");
    require(water->recordOpaqueHaze(commands.list(),target.color.Get(),target.depth.Get(),side,side)==E_INVALIDARG,
        "opaque haze stage refuses duplicate invocation");
    CloudCommandContext another; require(SUCCEEDED(another.create(device,queue))&&SUCCEEDED(another.begin()),"independent command-list identity control");
    require(water->record(another.list(),target.color.Get(),target.depth.Get(),side,side)==E_INVALIDARG&&!water->recorded(),
        "optics cannot consume haze on a different unsubmitted list");
    require(water->record(commands.list(),other.color.Get(),target.depth.Get(),side,side)==E_INVALIDARG&&
        water->record(commands.list(),target.color.Get(),other.depth.Get(),side,side)==E_INVALIDARG&&!water->recorded(),
        "optics cannot replace the exact fogged source pair after opaque-stage checkpoint");
    { base::BaselineScope scope(false); require(SUCCEEDED(water->record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),
        "same-list same-source optical valid retry after all checkpoint failures"); }
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"retire continuation admission map/mask/haze/optics generations");
    require(SUCCEEDED(another.submit())&&SUCCEEDED(another.wait(30000)),"retire empty foreign-list control");
    // This failure uses a genuinely completed renderer, rather than a proxy.
    NativeWaterSceneRecorder candidate; std::string diagnostic;
    require(candidate.create(device,optical.config,optical.source,optical.view,inputs,&diagnostic,&optical.lighting,&optical.probe,
        &optical.local,&optical.volume,true,&optical.irradiance,&shadow,false,shadows.get(),mask,false,haze)==E_INVALIDARG,
        "completed haze/mask producer cannot be silently reused by another immutable continuation");
    std::cout<<"[PASS] Haze continuation admission: stale frame/extent/device, missing owned mask/stage, duplicate stage, changed list/source pair; exact generation retry succeeds"<<std::endl;
}

static void queueCase(ID3D12Device* device,ID3D12CommandQueue* queue) {
    base::Card black(2600,.97f,{{{0,0,0,1}}},true),before(2610,.85f,old::prePixels(),true),after(2620,.85f,{{{.05f,.1f,.7f,.5f}}},false);
    std::vector<V4> dryPixels(side*side);
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x)
        dryPixels[y*side+x]={{.1f,.8f,.25f,x>=9&&x<13&&y>=3&&y<11?.4f:0.f}};
    base::Card dry(2615,.5f,dryPixels,true);
    auto draw=black.source().geometry; GrassSnapshot packet;
    require(packet.capture({703,1,2630,1},&draw,1)==GrassCheck::Ready,"haze queue actual opaque source");
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR;
    GrassRenderer opaque; std::string diagnostic;
    { base::BaselineScope scope(true); require(SUCCEEDED(opaque.create(device,queue,config,packet,&diagnostic,TexturedMeshMode::OpaqueSimple)),"haze queue opaque G-buffer"); }
    { base::BaselineScope scope(false); require(SUCCEEDED(opaque.record(packet,black.view())),"haze queue opaque .97 depth"); }
    TerrainOutputSnapshot output; require(SUCCEEDED(opaque.snapshot(output))&&SUCCEEDED(opaque.submit())&&SUCCEEDED(opaque.wait(30000)),"retire native opaque producer");
    Frame frame; frame.number=703; frame.reset=Reset::FirstFrame; frame.preExposure=1;
    TerrainSceneFrameOwner owner; TerrainSceneInput input;
    require(owner.adopt(std::move(output),frame,{side,side},input,Opaque),"haze queue owns opaque generation");
    CloudCommandContext preparation; require(SUCCEEDED(preparation.create(device,queue))&&SUCCEEDED(preparation.begin()),"haze queue preparation list");
    TerrainDeferredSceneFrame deferred; TerrainLightingDiagnosticFrame lit;
    { base::BaselineScope samplerScope(true); base::BaselineScope clearScope(false);
      require(SUCCEEDED(deferred.record(device,preparation.list(),input))&&SUCCEEDED(lit.record(device,preparation.list(),deferred,TerrainLightingParameters{},&diagnostic)),"haze actual opaque native lighting"); }
    TerrainLitSceneInput litInput; LitSceneLayerSet geometry; require(litInput.bind(lit,deferred)&&geometry.add(litInput),"haze typed opaque layer");
    std::array<base::Target,4> skyTargets; std::array<ID3D12Resource*,4> skyPlanes{};
    for(unsigned n=0;n<4;++n) { skyTargets[n].create(device); skyTargets[n].clear(preparation.list()); skyTargets[n].readState(preparation.list()); skyPlanes[n]=skyTargets[n].color.Get(); }
    CloudOutputSnapshot sky; require(SUCCEEDED(sky.create(device,skyPlanes.data(),4))&&SUCCEEDED(sky.record(preparation.list(),skyPlanes.data(),4)),"haze queue sky source");
    SpecialSceneInput special(frame,{side,side}); require(special.add(SpecialSourceKind::SkyHaze,sky,703,{side,side}),"haze queue typed sky");
    auto shadows=old::neutralShadows(device,preparation.list());
    require(SUCCEEDED(preparation.submit())&&SUCCEEDED(preparation.wait(30000)),"retire queue lighting/sky/maps");
    auto params=parameters(); auto haze=hazeRenderer(device,params);
    std::shared_ptr<WaterExclusionRenderer> exclusion=old::exclusionRenderer(device);
    const std::weak_ptr<WaterExclusionRenderer> maskLife=exclusion; const std::weak_ptr<WaterHazeRenderer> hazeLife=haze;
    NativeWaterSceneInputs inputs; require(SUCCEEDED(inputs.capture(device,703,1,{side,side},exclusion->texture(),old::sampling())),"haze queue pending mask ownership");
    base::Fixture optical; base::configure(optical,.75f,13); optical.config.layout=CloudTargetLayout::ViewerHDR; optical.config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
    auto water=nativeWater(device,optical,inputs,*shadows,exclusion,haze,true);
    inputs={}; exclusion.reset(); haze.reset(); shadows.reset();

    // Actual opaque emissive pass supplies alpha before haze. No synthetic
    // framebuffer clear manufactures glow; RGB remains black throughout it.
    base::Card emissive(2640,.97f,{{{1,1,1,1}}},false);
    for(auto& vertex:emissive.vertices) vertex.color[3]=160;
    GlowDrawSource glowSource; glowSource.geometry=emissive.source().geometry;
    glowSource.state.colorWriteMask=8; glowSource.state.raster.cullMode=AlphaBlendCullMode::None;
    GlowSnapshot glowPacket; require(glowPacket.capture({703,1,2650,1},&glowSource,1)==GrassCheck::Ready,"actual opaque TYPE_EMISSIVE stream");
    GlowSceneRecorder glow; { base::BaselineScope scope(true); require(SUCCEEDED(glow.create(device,glowPacket,emissive.view(),&diagnostic)),"actual opaque glow generation"); }

    // Forward fullbright still applies stock water fog. Capture a physically
    // matching eye transform and D (not D^1.7); source alpha stays .5.
    before.pose.modelView[10]=-16; before.pose.modelView[11]=-1;
    before.state.waterPlane=params.waterPlane; before.state.waterSign=-1;
    dry.pose.modelView[10]=-16; dry.pose.modelView[11]=-1;
    dry.state.waterPlane=params.waterPlane; dry.state.waterSign=1;
    const std::array<AlphaBlendDrawSource,2> preSources{{before.source(),dry.source()}}; AlphaBlendSnapshot alphaPacket;
    require(alphaPacket.capture({703,1,2660,1},preSources.data(),preSources.size())==GrassCheck::Ready,"owned wet/dry real pre-water forward fog source");
    auto preView=before.view(); preView.matrices.push_back(dry.pose);
    AlphaBlendAtmosphereParameters forward; forward.waterFogColor=params.fogColor; forward.waterFogDensity=params.density; forward.waterFogKS=params.ks;
    AlphaBlendSceneRecorder pre,post;
    { base::BaselineScope scope(true); require(SUCCEEDED(pre.create(device,alphaPacket,preView,TerrainLightingParameters{},&diagnostic,&forward)),"actual forward D water fog pre-alpha"); }
    base::createCard(device,after,post);
    Submission timeline; CopySceneResolver resolver; ResolvedSceneQueue resolved; Config whole={{side,side},{side,side}};
    require(SUCCEEDED(timeline.create(device,queue))&&SUCCEEDED(resolved.create(device,timeline,resolver,whole,1)),"actual haze continuation queue");
    BloomParameters bloomParameters; bloomParameters.enabled=false; BloomSceneRecorder postprocess;
    require(SUCCEEDED(postprocess.create(device,703,{side,side},bloomParameters)),"actual disabled bloom preserves opaque glow queue admission contract");
    ObservedWater observed(*water,device); ResolvedSceneSubmission ticket;
    old::WaterAdmissionProxy bad(*water); bad.stale=true;
    require(resolved.begin(special,geometry,ticket,false,nullptr,nullptr,&pre,&post,&postprocess,&glow,nullptr,&bad)==E_INVALIDARG&&
        !ticket.owner&&!ticket.reservation&&!pre.recorded()&&!post.recorded()&&!glow.recorded()&&!water->recorded()&&
        !maskLife.lock()->recorded()&&!hazeLife.lock()->recorded()&&!resolved.poisoned(),"haze queue invalid frame rejected before glow/haze/alpha/reservation");
    { base::BaselineScope scope(false); require(SUCCEEDED(resolved.begin(special,geometry,ticket,false,nullptr,nullptr,&pre,&post,&postprocess,&glow,nullptr,&observed)),
        "actual queue opaque glow -> opaque haze -> forward pre-alpha -> native optics -> water depth -> post-alpha"); }
    require(ticket.reservation==1&&pre.recorded()&&post.recorded()&&glow.recorded()&&water->recorded()&&
        maskLife.lock()->recorded()&&hazeLife.lock()->recorded(),"haze/mask/prealpha each recorded once in reservation1");
    ResolvedSceneRecording recording; require(SUCCEEDED(resolved.recording(ticket,recording)),"borrow haze terminal queue consumer");
    old::SceneReadback waterRead; waterRead.record(device,recording.commands,water->outputColor(),water->outputDepth(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    std::array<CloudReadback,5> termRead;
    for(unsigned n=0;n<5;++n) require(SUCCEEDED(termRead[n].create(device,water->termOutput(n),side,side))&&SUCCEEDED(termRead[n].record(recording.commands,water->termOutput(n))),"read native haze optical terms");
    CloudReadback rgb,z; require(SUCCEEDED(rgb.create(device,recording.finalColor,side,side))&&SUCCEEDED(rgb.record(recording.commands,recording.finalColor)),"read haze queue RGB");
    base::transition(recording.commands,recording.depth,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(z.create(device,recording.depth,side,side))&&SUCCEEDED(z.record(recording.commands,recording.depth)),"read haze queue depth");
    base::transition(recording.commands,recording.depth,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    require(SUCCEEDED(resolved.submit(ticket))&&SUCCEEDED(resolved.wait(ticket,30000)),"retire haze queue and optical consumers");
    const auto opaqueExpected=observed.original.copy(),hazed=observed.hazed.copy(),checkpoint=observed.checkpoint.copy(),restored=observed.restored.copy();
    for(unsigned n=0;n<side*side;++n) {
        require(opaqueExpected.depth[n]==.97f,"actual opaque glow never changes D32");
        for(unsigned c=0;c<3;++c) require(opaqueExpected.color[0][n*4+c]==0,"actual opaque glow preserves black source RGB");
        closeScalar(opaqueExpected.color[0][n*4+3],160./255,"actual TYPE_EMISSIVE supplies owned alpha before haze",8);
    }
    const auto oracle=old::exclusionOracle(old::exclusionTape()); const auto counters=checkHaze(params,opaqueExpected,hazed,oracle.mask);
    require(counters.alpha>0&&counters.wrongD>0,"actual opaque glow alpha is attenuated by opaque D^1.7");
    unsigned wrongForward=0,wrongOrder=0,accepted=0;
    const auto prePixels=old::prePixels();
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const unsigned n=y*side+x,gl=(side-1-y)*side+x;
        const bool wet=prePixels[gl][3]>.01f; const auto texel=wet?prePixels[gl]:dryPixels[gl];
        if(texel[3]>.01f) {
            ++accepted; const float alphaDepth=wet?.85f:.5f; const auto fog=stockFog(params,eyeAt(params,x,y,alphaDepth));
            for(unsigned c=0;c<4;++c) {
                double expected=hazed.color[0][n*4+c]*(1-texel[3]);
                if(c<3) expected+=(linear(texel[c])*fog.transmitted+fog.scattered[c])*texel[3];
                closeScalar(checkpoint.color[0][n*4+c],expected,"forward prealpha uses D once after opaque haze",96);
                const double bound=2*endpointUlp(static_cast<float>(expected))+base::arithmeticBound(static_cast<float>(expected),96);
                if(c<3) {
                    const double badForward=hazed.color[0][n*4+c]*(1-texel[3])+(linear(texel[c])*fog.opaqueAlpha+fog.scattered[c])*texel[3];
                    wrongForward+=std::abs(expected-badForward)>bound;
                    const double badOrder=fog.scattered[c]+fog.opaqueAlpha*expected;
                    wrongOrder+=std::abs(expected-badOrder)>bound;
                }
            }
            require(checkpoint.depth[n]==alphaDepth,"pre-alpha writes its own native depth exactly once");
        } else {
            for(unsigned c=0;c<4;++c) require(checkpoint.color[0][n*4+c]==hazed.color[0][n*4+c],"alpha holes preserve opaque haze/glow");
            require(checkpoint.depth[n]==.97f,"alpha holes preserve original opaque D32");
        }
    }
    require(accepted&&wrongForward&&wrongOrder,"queue discriminator rejects forward D^1.7 and haze-after-alpha/duplicate policies");
    require(checkpoint.depth==restored.depth&&checkpoint.color[0]==restored.color[0],"native optics restores same hazed/pre-alpha RGB and D32 generation");
    auto waterPixels=waterRead.copy(); for(unsigned n=0;n<5;++n) require(SUCCEEDED(termRead[n].copyRgba32f(waterPixels.terms[n])),"decode unchanged optical term inputs");
    // Point refraction samples the checked native post-haze/prealpha pixels.
    // Direct/reflection inputs are observed, as in the original optics suite.
    const auto imported=old::importedReference(checkpoint,oracle,old::sampling());
    // The historical standalone renderer deliberately excludes term targets
    // from RasterCoverage. Native continuation terms were read above; this
    // control needs only the unchanged resolved RGB/depth output.
    const auto control=base::render(optical,imported.scene,device,queue,WaterColorOutput::RasterCoverage);
    old::compareOptics(waterPixels,control,imported,oracle,13,false);
    base::Output final; require(SUCCEEDED(rgb.copyRgba32f(final.color[0]))&&SUCCEEDED(z.copyR32f(final.depth)),"decode haze queue terminal outputs");
    old::checkContinuation(final,checkpoint,waterPixels,true);
    require(SUCCEEDED(resolved.release(ticket))&&!resolved.poisoned()&&resolved.inFlight()==0,"haze queue fenced recycle");
    water.reset(); require(maskLife.expired()&&hazeLife.expired(),"continuation solely retains haze/mask producers through terminal fence");
    std::cout<<"[PASS] Actual native queue: opaque TYPE_EMISSIVE glow -> scalar opaque haze D^1.7 -> actual forward prealpha D once -> same native optical source -> depth composer/postalpha; ordering controls="<<wrongOrder<<" forward exponent controls="<<wrongForward<<std::endl;
}

int main() {
    SYSTEMTIME stamp{}; GetSystemTime(&stamp);
    std::printf("[RUN] Native water haze start UTC %04u-%02u-%02u %02u:%02u:%02u.%03u\n",unsigned(stamp.wYear),unsigned(stamp.wMonth),unsigned(stamp.wDay),unsigned(stamp.wHour),unsigned(stamp.wMinute),unsigned(stamp.wSecond),unsigned(stamp.wMilliseconds));
    cpuCases(); Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"DXGI factory");
    for(UINT n=0;factory->EnumAdapterByGpuPreference(n,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++n) {
        DXGI_ADAPTER_DESC1 desc{}; require(SUCCEEDED(adapter->GetDesc1(&desc)),"adapter metadata");
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl; break;
        }
        adapter.Reset();
    }
    require(device!=nullptr,"actual hardware adapter"); Com<ID3D12InfoQueue> messages;
    require(SUCCEEDED(device.As(&messages)),"D3D12 info queue"); base::debugMessages=messages.Get();
    D3D12_COMMAND_QUEUE_DESC desc{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"native haze direct queue");
    coreCases(device.Get(),queue.Get());
    Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign;
    require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"actual foreign WARP device");
    Com<IUnknown> a,b; require(SUCCEEDED(device.As(&a))&&SUCCEEDED(foreign.As(&b))&&a.Get()!=b.Get(),"actual canonical devices differ");
    rendererAdmissions(device.Get(),foreign.Get(),queue.Get()); continuationAdmissions(device.Get(),foreign.Get(),queue.Get());
    queueCase(device.Get(),queue.Get()); old::checkDebug(messages.Get());
    GetSystemTime(&stamp);
    std::printf("[RUN] Native water haze end UTC %04u-%02u-%02u %02u:%02u:%02u.%03u\n",unsigned(stamp.wYear),unsigned(stamp.wMonth),unsigned(stamp.wDay),unsigned(stamp.wHour),unsigned(stamp.wMinute),unsigned(stamp.wSecond),unsigned(stamp.wMilliseconds));
    return 0;
}
