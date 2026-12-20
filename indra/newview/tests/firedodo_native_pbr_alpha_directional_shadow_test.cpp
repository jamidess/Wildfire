// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Reuse the established forward-material inputs and owned HDR/D32 readback.
// The shadow oracle below is independently transcribed from stock shadowUtil.
#define main pbrAlphaFixtureMain
#include "firedodo_native_pbr_alpha_test.cpp"
#undef main
#include "../firedodo_native_directional_shadow_scene.h"

namespace pbr_forward_shadow_test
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
using namespace pbr_alpha_test;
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
    float distance,const std::array<float,2>& diffuseUv)
{
    if(!p.enabled) return 1;
    V4 eye{{2*(float(x)+.5f)/extent-1,1-2*(float(y)+.5f)/extent,-distance,1}};
    const auto& raw=p.sunUp?p.sunDirection:p.moonDirection;
    float length=0; for(float v:raw) length+=v*v; length=std::sqrt(length);
    const float directional=std::max(raw[2]/length,0.f);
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


// Independent scalar stock pbralphaF/deferredUtil equations. Native HLSL is never called.
static V4 shadowOracle(const PFixture& input,V3 eye,UV uv,V3 n,V3 tangent,bool front,
    const TerrainLightingParameters& lighting,const TerrainPbrLightingSnapshot& pbr,double shadow,
    const PbrAlphaLights* lights=nullptr,const AlphaBlendAtmosphereParameters* fog=nullptr,double tangentSign=1)
{
    std::array<V4,4> samples;
    for(unsigned role=0;role<4;++role) {
        const auto raw=tap(input.textures[role],transformed(uv,input.material.textureTransforms[role],input.animation));
        for(unsigned c=0;c<4;++c) {
            const auto selector=input.material.textureSwizzles[role][c];
            samples[role][c]=selector==0?0:(selector==1?1:raw[selector-6403]);
        }
    }
    n=unit(n); const auto frame=transformedTangent(tangent,n,tangentSign,input.material.textureTransforms[1],input.animation);
    tangent={{frame[0],frame[1],frame[2]}}; const auto binormal=scale(cross(n,tangent),frame[3]);
    auto normal=unit(add(add(scale(tangent,samples[1][0]*2-1),scale(binormal,samples[1][1]*2-1)),scale(n,samples[1][2]*2-1)));
    if(!front) normal=scale(normal,-1);
    V3 albedo{},dc{},sc{},emissive{};
    const double rough=samples[2][1]*input.material.roughnessFactor,metal=samples[2][2]*input.material.metallicFactor,ao=samples[2][0];
    for(unsigned c=0;c<3;++c) {
        albedo[c]=decode(samples[0][c])*(input.vertices[0].color[c]/255.);
        dc[c]=albedo[c]*.96*(1-metal); sc[c]=.04*(1-metal)+albedo[c]*metal;
        emissive[c]=decode(samples[3][c])*input.material.emissiveColor[c];
    }
    auto atmosphereValues=atmosphere(eye,normal,lighting,fog);
    const auto v=unit(scale(eye,-1));
    auto irradiance=atmosphereValues.ambient; V3 radiance{};
    if(pbr.probesEnabled) {
        const double lod=clamp(rough*pbr.maxProbeLod,0,static_cast<double>(pbr.radiance.mips().size()-1));
        const auto low=static_cast<unsigned>(std::floor(lod)),high=std::min(low+1,static_cast<unsigned>(pbr.radiance.mips().size()-1));
        const auto reflection=probeVector(eye,add(scale(v,-1),scale(normal,2*dot(v,normal))),pbr);
        const auto lowColor=cubeColor(pbr.radiance,low,reflection),highColor=cubeColor(pbr.radiance,high,reflection);
        const auto ambientCube=cubeColor(pbr.irradiance,0,probeVector(eye,normal,pbr));
        for(unsigned c=0;c<3;++c) {
            radiance[c]=(lowColor[c]*(1-(lod-low))+highColor[c]*(lod-low))*pbr.radianceScale;
            if(!lighting.classicMode) irradiance[c]=irradiance[c]*(1-std::min(pbr.irradianceScale,1.f))+
                ambientCube[c]*pbr.irradianceScale*std::min(pbr.irradianceScale,1.f);
        }
    }
    const auto light=punctual(dc,sc,rough,normal,v,V3{{lighting.lightDirection[0],lighting.lightDirection[1],lighting.lightDirection[2]}});
    const auto brdf=tap(pbr.brdf,{{clamp(std::abs(dot(normal,v)),.001,1),1-rough}});
    V3 result{};
    for(unsigned c=0;c<3;++c) {
        result[c]=irradiance[c]*dc[c]*ao;
        if(lighting.classicMode) {
            const double ambient=decode(irradiance[c]*.9)*dc[c];
            const double sun=decode(encode(std::min(std::pow(light.nl,1.2),shadow))*atmosphereValues.sun[c]*.7)*3.14159265358979323846;
            result[c]=decode(encode(ambient)+encode(clamp(sun*((light.diffuse[c]+light.specular[c])*shadow),0,10))*1.1);
        } else result[c]+=clamp(light.nl*(light.diffuse[c]+light.specular[c]),0,10)*atmosphereValues.sun[c]*3*shadow;
        result[c]+=radiance[c]*(sc[c]*brdf[0]+brdf[1])*ao+emissive[c];
    }
    const auto* local=input.hasLights?&input.lights:lights;
    if(local) result=add(result,pointColor(*local,eye,normal,v,dc,sc,rough,lighting.classicMode!=0));
    if(fog) {
        const double side=eye[0]*input.state.waterPlane[0]+eye[1]*input.state.waterPlane[1]+eye[2]*input.state.waterPlane[2]+input.state.waterPlane[3];
        if(side>0) for(unsigned c=0;c<3;++c) result[c]=result[c]*atmosphereValues.atten[0]+decode(atmosphereValues.additive[c]*2)*fog->skyHdrScale;
        else if(fog->waterFogDensity>0) {
            const auto view=unit(eye); const double es=-dot(view,V3{{input.state.waterPlane[0],input.state.waterPlane[1],input.state.waterPlane[2]}});
            const double e0=std::max(-static_cast<double>(input.state.waterPlane[3]),0.);
            const auto intersection=input.state.waterPlane[3]>0?scale(view,input.state.waterPlane[3]/es):V3{};
            const auto delta=add(eye,scale(intersection,-1)); const double thickness=std::max(std::sqrt(dot(delta,delta)),.1);
            const double t1=-fog->waterFogDensity*std::pow(.98,fog->waterFogKS*e0),t2=fog->waterFogDensity+fog->waterFogKS*es;
            const double integral=std::abs(t2)>1e-6?t1/t2*(std::pow(.98,t2*thickness)-1):t1*std::log(.98)*thickness;
            const double scattered=std::pow(clamp(integral),1./1.7),transmitted=std::pow(.98,thickness*fog->waterFogDensity);
            for(unsigned c=0;c<3;++c) result[c]=result[c]*transmitted+decode(fog->waterFogColor[c])*scattered;
        }
    }
    V4 value{};
    for(unsigned c=0;c<3;++c) value[c]=static_cast<float>(clamp(result[c]*(lighting.classicMode?1.1:1)*lighting.preExposure,0,65504));
    value[3]=samples[0][3]*input.vertices[0].color[3]/255.f; return value;
}

static PFixture receiver(float alpha=1,float distance=1,bool rigged=false)
{
    PFixture f; f.material.emissiveColor={0,0,0}; f.material.metallicFactor=0; f.material.roughnessFactor=.8f;
    f.textures[0]=texture(6201,{{.8f,.4f,.2f,alpha}}); f.textures[2]=texture(6203,{{1,1,1,1}});
    for(auto& v:f.vertices) { v.position[2]=receiverDepth; v.color={255,255,255,255}; }
    f.state.blendEnabled=true; f.state.depthWrite=false;
    f.state.alphaBlendSource=1; f.state.alphaBlendDestination=0; f.state.waterPlane={0,0,0,1};
    f.pose.modelView[11]=-distance-receiverDepth;
    if(rigged) {
        f.skinned=true; f.pose.skin.joints={{{1,0,0,0,0,1,0,0,0,0,1,0}},{{1,0,0,0,0,1,0,0,0,0,1,0}}};
        f.pose.modelViewProjection[11]=distance+receiverDepth;
    }
    return f;
}
static V3 eyeAt(unsigned x,unsigned y,float distance=1)
{ return {{2.*(x+.5)/extent-1,1-2.*(y+.5)/extent,-distance}}; }
static std::array<float,2> stockJitter(unsigned x,unsigned y,float clipDepth=receiverDepth)
{
    // Stock pbralphaV passes GL clip xyz, then pbralphaF uses xy / z.
    // This differs from both gl_FragCoord/extent and diffuse UV coordinates.
    const float glz=2*clipDepth-1;
    return {{(2*(float(x)+.5f)/extent-1)/glz*.5f+.5f,(1-2*(float(y)+.5f)/extent)/glz*.5f+.5f}};
}
static void fixtureClear(Target& target,ID3D12GraphicsCommandList* list,const V4& background,bool occluder)
{
    const UINT64 before=debugMessages->GetNumStoredMessages(); target.clear(list,background,occluder);
    fixtureClearRanges.emplace_back(before,debugMessages->GetNumStoredMessages());
}
static void samplerRange(UINT64 before,std::vector<std::pair<UINT64,UINT64>>& ranges,unsigned bound)
{
    const UINT64 after=debugMessages->GetNumStoredMessages(); ranges.emplace_back(before,after);
    unsigned baseline=0;
    for(UINT64 i=before;i<after;++i) {
        SIZE_T bytes=0; debugMessages->GetMessage(i,nullptr,&bytes); std::vector<unsigned char> storage(bytes);
        auto* m=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        require(SUCCEEDED(debugMessages->GetMessage(i,m,&bytes)),"bounded existing sampler call diagnostics");
        if(m->Severity==D3D12_MESSAGE_SEVERITY_WARNING&&std::strstr(m->pDescription,
            "ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")) ++baseline;
    }
    require(baseline<=bound,"baseline noncomparison warnings bounded by actual unchanged material descriptors");
}
static Image renderForward(ID3D12Device* device,ID3D12CommandQueue* queue,std::vector<PFixture> inputs,
    DirectionalShadowParameters p,const Shapes& shapes,const TerrainLightingParameters& lighting,
    const TerrainPbrLightingSnapshot& probe,bool supplied=true,V4 background={{.08f,.12f,.16f,.6f}},
    const PbrAlphaLights* local=nullptr,bool occluder=false,bool admission=false)
{
    auto shadowMaps=maps(device,queue,p,shapes); auto packet=pSnapshot(inputs); auto camera=pView(inputs); auto pbr=probe;
    auto lights=local?*local:PbrAlphaLights{}; PbrAlphaSceneRecorder recorder; std::string diagnostic;
    if(admission) {
        auto stale=p; ++stale.identity.frame; auto wrong=maps(device,queue,stale,shapes);
        require(FAILED(recorder.create(device,packet,camera,lighting,&diagnostic,nullptr,&pbr,nullptr,wrong.get()))&&
            !recorder.ready(),"PBR alpha stale map frame rejects before attempt; corrected retry allowed");
        DirectionalShadowRenderer missing;
        require(FAILED(recorder.create(device,packet,camera,lighting,&diagnostic,nullptr,&pbr,nullptr,&missing))&&
            !recorder.ready(),"PBR alpha missing/unrecorded native maps reject before mutation");
    }
    const UINT64 before=debugMessages->GetNumStoredMessages();
    const auto hr=recorder.create(device,packet,camera,lighting,&diagnostic,nullptr,&pbr,local?&lights:nullptr,supplied?shadowMaps.get():nullptr);
    samplerRange(before,pbrSamplerRanges,PbrAlphaSnapshot::maxSamplers);
    if(FAILED(hr)) std::cerr<<"PBR forward shadow create 0x"<<std::hex<<hr<<std::dec<<": "<<diagnostic
        <<" light="<<lighting.valid()<<" probe="<<pbr.validFor(801)<<" packet="<<packet.ready()<<" view="<<camera.valid(inputs.size())<<std::endl;
    require(SUCCEEDED(hr)&&recorder.ready()&&recorder.directionalShadowsEnabled()==(supplied&&p.enabled),"PBR alpha owned native shadow receiver creation");
    // Both uploaded materials/skin and directional parameters/resources must
    // survive caller destruction. The map producer has already retired.
    shadowMaps.reset(); packet={}; camera={}; pbr={}; lights={}; inputs.clear(); inputs.shrink_to_fit();
    Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"PBR forward shadow commands");
    fixtureClear(target,commands.list(),background,occluder);
    require(SUCCEEDED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"PBR alpha native directional forward replay");
    return readback(device,target,commands);
}
static void checkImage(const Image& image,const PFixture& fixture,const TerrainLightingParameters& lighting,
    const TerrainPbrLightingSnapshot& probe,const DirectionalShadowParameters& p,const Shapes& shapes,
    float distance=1,V4 bg={{.08f,.12f,.16f,.6f}},bool shadowed=true,const PbrAlphaLights* lights=nullptr)
{
    const UV uv{{fixture.vertices[0].uv[0],fixture.vertices[0].uv[1]}};
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
        const float shadow=shadowed?visibility(p,shapes,x,y,distance,stockJitter(x,y)):1;
        auto expected=shadowOracle(fixture,eyeAt(x,y,distance),uv,{{0,0,1}},{{1,0,0}},true,lighting,probe,shadow,lights);
        for(unsigned c=0;c<3;++c) {
            const float source=expected[c];
            if(fixture.state.blendEnabled) expected[c]=source*expected[3]+bg[c]*(1-expected[3]);
            close(image.pixel(x,y)[c],expected[c],"full-image independent stock PBR GGX/classic/direct shadow and RGB blend oracle",.004f+std::abs(expected[c])*.001f);
        }
        close(image.pixel(x,y)[3],expected[3],"native directional shadows preserve PBR sampled/vertex alpha and separate blend",.00001f);
        close(image.depth[y*extent+x],fixture.state.depthWrite?receiverDepth:1.f,"native directional receiving preserves captured D32 writes",.0000001f);
    }
}
static void diffuseSpecularAndBlend(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const Shapes shapes{}; const auto p=parameters(); const auto probe=pLighting(false);
    for(float alpha:{1.f,.375f}) for(bool classic:{false,true}) for(float metal:{0.f,1.f}) {
        auto f=receiver(alpha,1,classic); f.material.metallicFactor=metal; f.material.roughnessFactor=metal>.5f?.35f:.8f;
        auto light=directLighting(); light.classicMode=classic?1.f:0.f;
        const auto cast=renderForward(device,queue,{f},p,shapes,light,probe,true,{{.08f,.12f,.16f,.6f}},nullptr,false,true);
        const auto clear=renderForward(device,queue,{f},p,shapes,light,probe,false);
        checkImage(cast,f,light,probe,p,shapes); checkImage(clear,f,light,probe,p,shapes,1,{{.08f,.12f,.16f,.6f}},false);
        require(clear.pixel(3,8)[0]-cast.pixel(3,8)[0]>.007f,"PBR alpha1/partial diffuse and pure-metal direct specular have decisive native shadow contrast");
        close(clear.pixel(12,8)[0],cast.pixel(12,8)[0],"PBR unoccluded direct light bit-identical",0);
        require(cast.depth==clear.depth,"shadow maps cannot alter forward D32 depth behavior");
    }
    auto f=receiver(); f.state.depthWrite=true; const auto light=directLighting();
    checkImage(renderForward(device,queue,{f},p,shapes,light,probe),f,light,probe,p,shapes);
    Target clearTarget; clearTarget.create(device); CloudCommandContext clearCommands;
    require(SUCCEEDED(clearCommands.create(device,queue))&&SUCCEEDED(clearCommands.begin()),"PBR alpha independent occluder clear control");
    fixtureClear(clearTarget,clearCommands.list(),{{.08f,.12f,.16f,.6f}},true); const auto clearOnly=readback(device,clearTarget,clearCommands);
    const auto occluded=renderForward(device,queue,{receiver()},p,shapes,light,probe,true,{{.08f,.12f,.16f,.6f}},nullptr,true);
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent/2;++x) {
        require(occluded.pixel(x,y)==clearOnly.pixel(x,y),"opaque D32 blocks shadowed PBR BLEND exactly against actual clear-only GPU image");
        close(occluded.depth[y*extent+x],.2f,"PBR shadow receiver preserves preceding opaque D32",0);
    }
    std::cout<<"[PASS] PBR alpha native directional: alpha1/partial, classic/modern, diffuse/pure-metal specular, actual normal+skin, full-image scalar stock GGX/PCF/blend, map-owner destruction, retry and D32 write/occlusion"<<std::endl;
}
static void grazingNormalAndIndirect(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const Shapes shapes{}; const auto p=parameters(); auto probe=pLighting(); auto f=receiver(.375f,1,true);
    f.material.metallicFactor=.65f; f.material.roughnessFactor=.65f; f.material.emissiveColor={.3f,.2f,.1f};
    auto light=directLighting(); light.lightDirection={-std::sqrt(1-.689669f*.689669f-.19047f*.19047f),.689669f,.19047f}; light.lightNorm=light.lightDirection;
    light.sunlight={.65548f,.6332f,.557799f}; light.ambient={.243207f,.246893f,.2491f}; light.cloudShadow=.3f;
    light.classicMode=1; light.preExposure=1.25f;
    const auto cast=renderForward(device,queue,{f},p,shapes,light,probe);
    const auto clear=renderForward(device,queue,{f},p,shapes,light,probe,false);
    checkImage(cast,f,light,probe,p,shapes); checkImage(clear,f,light,probe,p,shapes,1,{{.08f,.12f,.16f,.6f}},false);
    require(clear.pixel(3,8)[0]-cast.pixel(3,8)[0]>.005f,"live classic1 grazing NL=.19047 has actual direct PBR shadow contrast");
    // A genuinely tilted sampled normal exercises the retained normal texture,
    // GGX view geometry and independently derived lighting, beyond neutral maps.
    f.textures[1]=texture(6202,{{.8f,.6f,.9f,1}}); light=directLighting(); light.ambient={.2f,.3f,.4f};
    for(float rough:{.3f,.85f}) {
        f.material.roughnessFactor=rough;
        checkImage(renderForward(device,queue,{f},p,shapes,light,probe),f,light,probe,p,shapes);
    }
    light.sunlight={0,0,0}; auto local=localLight();
    for(bool classic:{false,true}) {
        light.classicMode=classic?1.f:0.f;
        const auto indirectCast=renderForward(device,queue,{f},p,shapes,light,probe,true,{{0,0,0,0}},&local);
        const auto indirectClear=renderForward(device,queue,{f},p,shapes,light,probe,false,{{0,0,0,0}},&local);
        require(indirectCast.pixels==indirectClear.pixels&&indirectCast.depth==indirectClear.depth,
            "PBR ambient/IBL/AO/emissive/local light bit-identical with occluding maps when directional light is zero");
        checkImage(indirectCast,f,light,probe,p,shapes,1,{{0,0,0,0}},true,&local);
        require(indirectCast.pixel(3,8)[0]>.03f,"non-directional PBR invariance fixture has visible independent illumination");
    }
    std::cout<<"[PASS] PBR alpha classic1 live NL=.19047, mapped tilted normals/roughness, independent GGX+IBL+emissive oracle, unchanged ambient/AO/default probes/local light"<<std::endl;
}
static void cascadesMoonAndStockJitter(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const auto light=directLighting(); const auto probe=pLighting(false);
    for(unsigned cascade=0;cascade<4;++cascade) {
        const float distance=std::array<float,4>{{1,5.5f,11,24}}[cascade]; Shapes shapes;
        for(unsigned c=0;c<4;++c) shapes[c].enabled=c==cascade;
        shapes[cascade].horizontal=true; const auto p=parameters(distance); const auto f=receiver(1,distance,cascade%2!=0);
        const auto image=renderForward(device,queue,{f},p,shapes,light,probe,true,{{0,0,0,0}});
        checkImage(image,f,light,probe,p,shapes,distance,{{0,0,0,0}});
        require(image.pixel(8,3)[0]-image.pixel(8,12)[0]>.2f,"four actual native PBR cascades shadow correct GL bottom half");
    }
    auto p=parameters(); Shapes shapes; p.sunUp=false; p.sunDirection={1,0,0}; p.moonDirection={0,0,1}; p.offset=.35f;
    auto f=receiver(); checkImage(renderForward(device,queue,{f},p,shapes,light,probe),f,light,probe,p,shapes);
    auto disabled=parameters(); disabled.enabled=false; Shapes empty; for(auto& s:empty) s.enabled=false;
    const auto off=renderForward(device,queue,{f},disabled,empty,light,probe);
    const auto absent=renderForward(device,queue,{f},parameters(),empty,light,probe,false);
    require(off.pixels==absent.pixels&&off.depth==absent.depth,"PBR disabled native maps match omitted pointer bit-for-bit");
    p=parameters(); for(auto& m:p.eyeToShadow) m[3]+=.55f/mapSize;
    auto a=receiver(),b=a; for(auto& v:a.vertices) v.uv={.1f,.2f/mapSize}; for(auto& v:b.vertices) v.uv={.1f,.8f/mapSize};
    const auto first=renderForward(device,queue,{a},p,shapes,light,probe,true,{{0,0,0,0}});
    const auto second=renderForward(device,queue,{b},p,shapes,light,probe,true,{{0,0,0,0}});
    require(first.pixels==second.pixels&&first.depth==second.depth,"PBR PCF jitter is independent of material UV for constant maps");
    checkImage(first,a,light,probe,p,shapes,1,{{0,0,0,0}});
    float wrongScreen=0,wrongMaterial=0;
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
        const float correct=visibility(p,shapes,x,y,1,stockJitter(x,y));
        const float screen=visibility(p,shapes,x,y,1,{{(float(x)+.5f)/extent,1-(float(y)+.5f)/extent}});
        const float material=visibility(p,shapes,x,y,1,{{.1f,.8f/mapSize}});
        wrongScreen=std::max(wrongScreen,std::abs(correct-screen)); wrongMaterial=std::max(wrongMaterial,std::abs(correct-material));
    }
    std::cout<<"[CONTROL] wrong screenUV PCF maximum delta="<<wrongScreen<<", wrong materialUV delta="<<wrongMaterial<<std::endl;
    require(wrongScreen>.05f&&wrongMaterial>.05f,"independent negative screen/material UV controls expose literal GL clip xy/z PCF jitter");
    std::cout<<"[PASS] PBR alpha four cascades/native Y/moon, disabled==omitted, stock interpolated GL clip xyz/clip-z jitter with decisive wrong screenUV and materialUV controls"<<std::endl;
}
static void orderedBanks(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const auto p=parameters(); const Shapes shapes{}; const auto light=directLighting(); auto probe=pLighting(false);
    auto shadowMaps=maps(device,queue,p,shapes); auto f=receiver(.375f,1,true);
    auto packet=pSnapshot({f}); auto camera=pView({f}); auto pbr=std::make_unique<PbrAlphaSceneRecorder>(); std::string diagnostic;
    UINT64 before=debugMessages->GetNumStoredMessages();
    const auto pbrHr=pbr->create(device,packet,camera,light,&diagnostic,nullptr,&probe,nullptr,shadowMaps.get());
    samplerRange(before,pbrSamplerRanges,PbrAlphaSnapshot::maxSamplers);
    require(SUCCEEDED(pbrHr)&&pbr->directionalShadowsEnabled(),"mixed ordered PBR bank owns native maps");
    Fixture legacyInput; legacyInput.material.emissiveBrightness=1;
    legacyInput.textures[0]=texture(6300,{{1,1,0,.25f}}); legacyInput.state.blendEnabled=true; legacyInput.state.depthWrite=false;
    legacyInput.state.alphaBlendSource=1; legacyInput.state.alphaBlendDestination=0;
    auto legacyPacket=snapshot({legacyInput}); auto legacyView=view({legacyInput}); auto legacy=std::make_unique<LegacyAlphaSceneRecorder>();
    before=debugMessages->GetNumStoredMessages();
    const auto legacyHr=legacy->create(device,legacyPacket,legacyView,light,&diagnostic,nullptr,&probe);
    samplerRange(before,legacySamplerRanges,LegacyAlphaSnapshot::maxSamplers);
    require(SUCCEEDED(legacyHr),"mixed ordered fullbright Legacy bank");
    std::array<GrassVertex,4> vertices{};
    for(unsigned v=0;v<4;++v) {
        vertices[v].position=legacyInput.vertices[v].position; vertices[v].normal={0,0,1}; vertices[v].uv={.1f,.1f}; vertices[v].color={255,255,255,255};
    }
    std::array<SkyTextureSnapshot,2> textures{{texture(6310,{{1,0,0,.5f}}),texture(6311,{{0,0,1,.5f}})}};
    std::array<AlphaBlendDrawSource,2> source{};
    for(unsigned i=0;i<2;++i) {
        auto& s=source[i]; s.geometry.resource=6320+i; s.geometry.revision=1; s.geometry.vertices=vertices.data(); s.geometry.vertexCount=4;
        s.geometry.indices=legacyInput.indices.data(); s.geometry.indexCount=6; s.geometry.texture=&textures[i];
        s.state.fullbright=true; s.state.cullMode=AlphaBlendCullMode::None; s.state.alphaBlendSource=1; s.state.alphaBlendDestination=0;
    }
    AlphaBlendSnapshot simplePacket; require(simplePacket.capture({801,1,6330,1},source.data(),2)==GrassCheck::Ready,"PBR ordered Simple snapshot");
    GrassFrameView simpleView; simpleView.width=simpleView.height=extent; simpleView.matrices={matrices(),matrices()};
    auto simple=std::make_unique<AlphaBlendSceneRecorder>(); before=debugMessages->GetNumStoredMessages();
    const auto simpleHr=simple->create(device,simplePacket,simpleView,light,&diagnostic);
    samplerRange(before,simpleSamplerRanges,2); require(SUCCEEDED(simpleHr),"PBR ordered Simple resource bank");
    OrderedAlphaSceneRecording ordered;
    require(ordered.append(std::move(simple),std::move(legacy),{
        {AlphaShaderFamily::Simple,0,1},{AlphaShaderFamily::LegacyMaterial,0,1},{AlphaShaderFamily::PbrMaterial,0,1},{AlphaShaderFamily::Simple,1,1}},std::move(pbr)),
        "Simple-Legacy-shadowed PBR-Simple owned sorted tape");
    packet={}; camera={}; legacyPacket={}; legacyView={}; simplePacket={}; simpleView={}; shadowMaps.reset(); textures={}; vertices={}; source={};
    Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"PBR ordered native commands");
    fixtureClear(target,commands.list(),{{0,0,0,0}},false);
    require(SUCCEEDED(ordered.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"mixed native shadow bank replay");
    const auto image=readback(device,target,commands);
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
        auto expected=shadowOracle(f,eyeAt(x,y),{{.1,.1}},{{0,0,1}},{{1,0,0}},true,light,probe,visibility(p,shapes,x,y,1,stockJitter(x,y)));
        const V4 behind{{.625f,.25f,0,.25f}};
        for(unsigned c=0;c<3;++c) expected[c]=(expected[c]*.375f+behind[c]*.625f)*.5f+(c==2?.5f:0);
        for(unsigned c=0;c<3;++c) close(image.pixel(x,y)[c],expected[c],"independent Simple-Legacy-shadowed PBR-Simple blend/resource bank oracle",.004f);
        close(image.pixel(x,y)[3],.5f,"mixed sorted final Simple alpha preserved",0);
        close(image.depth[y*extent+x],1,"mixed shadow descriptors preserve no-write D32",0);
    }
    std::cout<<"[PASS] Native Simple -> Legacy -> shadowed PBR -> Simple ordered tape, independent blend oracle, retained map resources and distinct descriptor banks"<<std::endl;
}

}
int main()
{
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"PBR forward shadow D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"PBR forward shadow DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc);
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    require(device!=nullptr,"PBR forward shadow hardware device"); Com<ID3D12InfoQueue> messages;
    require(SUCCEEDED(device.As(&messages)),"PBR forward shadow debug info queue"); pbr_forward_shadow_test::debugMessages=messages.Get();
    require(SUCCEEDED(messages->SetMessageCountLimit(100000)),"bounded forward debug diagnostic storage");
    D3D12_COMMAND_QUEUE_DESC qd={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue))),"PBR forward shadow direct queue");
    pbr_forward_shadow_test::diffuseSpecularAndBlend(device.Get(),queue.Get());
    pbr_forward_shadow_test::grazingNormalAndIndirect(device.Get(),queue.Get());

    pbr_forward_shadow_test::cascadesMoonAndStockJitter(device.Get(),queue.Get());
    pbr_forward_shadow_test::orderedBanks(device.Get(),queue.Get());
    unsigned baseline=0,samplerBaseline=0;
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i) {
        SIZE_T bytes=0; messages->GetMessage(i,nullptr,&bytes); std::vector<unsigned char> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        require(SUCCEEDED(messages->GetMessage(i,message,&bytes)),"PBR forward shadow debug message read");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"PBR forward shadow debug error/corruption"); }
        if(message->Severity==D3D12_MESSAGE_SEVERITY_WARNING) {
            const bool fixtureClear=std::any_of(pbr_forward_shadow_test::fixtureClearRanges.begin(),pbr_forward_shadow_test::fixtureClearRanges.end(),[i](const auto& range){return i>=range.first&&i<range.second;});
            if(fixtureClear&&((message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE&&
                std::strstr(message->pDescription,"ClearRenderTargetView"))||
                (message->ID==D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE&&
                std::strstr(message->pDescription,"ClearDepthStencilView")))) ++baseline;
            else if(std::any_of(pbr_forward_shadow_test::pbrSamplerRanges.begin(),pbr_forward_shadow_test::pbrSamplerRanges.end(),[i](const auto& range){return i>=range.first&&i<range.second;})&&
                std::strstr(message->pDescription,"ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")) ++samplerBaseline;
            else if(std::any_of(pbr_forward_shadow_test::simpleSamplerRanges.begin(),pbr_forward_shadow_test::simpleSamplerRanges.end(),[i](const auto& range){return i>=range.first&&i<range.second;})&&
                std::strstr(message->pDescription,"ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")) ++samplerBaseline;
            else if(std::any_of(pbr_forward_shadow_test::legacySamplerRanges.begin(),pbr_forward_shadow_test::legacySamplerRanges.end(),[i](const auto& range){return i>=range.first&&i<range.second;})&&
                std::strstr(message->pDescription,"ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")) ++samplerBaseline;
            else { std::cerr<<message->pDescription<<std::endl; require(false,"PBR forward shadow new/unclassified debug warning"); }
        }
    }
    require(messages->GetNumMessagesDiscardedByMessageCountLimit()==0,"no forward debug diagnostics dropped");
    std::cout<<"[PASS] Native forward PBR directional D3D12 debug: new/unclassified warnings=0, no errors/corruption; unchanged fixture optimized-clear warnings="<<baseline<<", bounded existing512 material sampler warnings="<<samplerBaseline<<std::endl;
    return 0;
}
