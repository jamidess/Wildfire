// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Reuse the established forward-material inputs and owned HDR/D32 readback.
// The shadow oracle below is independently transcribed from stock shadowUtil.
#define main legacyAlphaFixtureMain
#include "firedodo_native_legacy_alpha_test.cpp"
#undef main
#include "../firedodo_native_directional_shadow_scene.h"

namespace forward_shadow_test
{
constexpr unsigned mapSize=32;
using M4=std::array<float,16>;
static ID3D12InfoQueue* debugMessages=nullptr;
static std::vector<std::pair<UINT64,UINT64>> legacySamplerRanges;
static std::vector<std::pair<UINT64,UINT64>> fixtureClearRanges,simpleSamplerRanges;
struct MapShape { bool enabled=true,horizontal=false; };
using Shapes=std::array<MapShape,4>;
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
static Fixture receiver(float alpha=1,float distance=1,bool rigged=false)
{
    Fixture result; result.material.emissiveBrightness=0; result.material.envIntensity=0;
    result.material.specularColor={0,0,0,0}; result.textures[0]=texture(501,{{.8f,.4f,.2f,alpha}});
    result.state.blendEnabled=true; result.state.depthWrite=false;
    result.state.alphaBlendSource=1; result.state.alphaBlendDestination=0;
    result.pose.modelView[11]=-distance-.5f;
    if(rigged) {
        result.skinned=true; result.pose.skin.joints={{{1,0,0,0,0,1,0,0,0,0,1,0}}};
        // An invertible projection sends the owned eye-space plane to depth .5.
        result.pose.modelViewProjection[11]=distance+.5f;
    }
    return result;
}
static void fixtureClear(Target& target,ID3D12GraphicsCommandList* list,const V4& background,bool occluder)
{
    const UINT64 before=debugMessages->GetNumStoredMessages();
    target.clear(list,background,occluder);
    fixtureClearRanges.emplace_back(before,debugMessages->GetNumStoredMessages());
}
static Image renderForward(ID3D12Device* device,ID3D12CommandQueue* queue,std::vector<Fixture> inputs,
    DirectionalShadowParameters p,const Shapes& shapes,bool supplied=true,const V4& background={{.08f,.12f,.16f,.6f}},
    bool depthOccluder=false,const TerrainLightingParameters* lightInput=nullptr,
    const LegacyAlphaLights* localInput=nullptr,bool checkAdmission=false)
{
    auto shadows=maps(device,queue,p,shapes); auto packet=snapshot(inputs); auto camera=view(inputs);
    const auto light=lightInput?*lightInput:directLighting(); auto pbr=probeLighting(false);
    LegacyAlphaSceneRecorder recorder; std::string diagnostic;
    if(checkAdmission) {
        auto wrong=p; ++wrong.identity.frame; auto foreignFrame=maps(device,queue,wrong,shapes);
        require(FAILED(recorder.create(device,packet,camera,light,&diagnostic,nullptr,&pbr,localInput,foreignFrame.get()))&&
            !recorder.ready(),"stale forward shadow frame rejected before attempt and corrected retry");
        DirectionalShadowRenderer unrecorded;
        require(FAILED(recorder.create(device,packet,camera,light,&diagnostic,nullptr,&pbr,localInput,&unrecorded))&&
            !recorder.ready(),"missing/unrecorded forward shadow maps rejected before mutation");
    }
    const UINT64 before=debugMessages->GetNumStoredMessages();
    const auto hr=recorder.create(device,packet,camera,light,&diagnostic,nullptr,&pbr,localInput,supplied?shadows.get():nullptr);
    const UINT64 after=debugMessages->GetNumStoredMessages();
    legacySamplerRanges.emplace_back(before,after);
    unsigned oldSamplerWarnings=0;
    for(UINT64 i=before;i<after;++i) {
        SIZE_T bytes=0; debugMessages->GetMessage(i,nullptr,&bytes); std::vector<unsigned char> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        require(SUCCEEDED(debugMessages->GetMessage(i,message,&bytes)),"bounded legacy sampler creation diagnostic read");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_WARNING&&
            std::strstr(message->pDescription,"ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")) ++oldSamplerWarnings;
    }
    // Exactly this existing resource-bank loop fills at most 512 descriptors.
    // The new directional sampler uses a comparison filter and LEQUAL, and
    // no point/noncomparison warning outside these bounded calls is admitted.
    require(oldSamplerWarnings<=LegacyAlphaSnapshot::maxSamplers,"known material sampler warnings stay within unchanged 512-descriptor loop");
    if(FAILED(hr)) std::cerr<<"forward shadow create: 0x"<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&recorder.ready(),"forward legacy recorder receives actual native map owner");
    // The recorder must retain exact maps/parameters, materials and skin poses.
    shadows.reset(); packet={}; camera={}; pbr={}; inputs.clear(); inputs.shrink_to_fit();
    Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"forward shadow scene commands");
    fixtureClear(target,commands.list(),background,depthOccluder);
    require(SUCCEEDED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"forward legacy native shadow draw");
    return readback(device,target,commands);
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
static void diffuseAndBlend(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const Shapes shapes{}; const V4 bg{{.08f,.12f,.16f,.6f}};
    for(float alpha:{1.f,.375f}) for(bool rigged:{false,true}) {
        auto fixture=receiver(alpha,1,rigged); fixture.material.hasNormalMap=true;
        const auto p=parameters(); const auto cast=renderForward(device,queue,{fixture},p,shapes,true,bg,false,nullptr,nullptr,true);
        const auto clear=renderForward(device,queue,{fixture},p,shapes,false,bg);
        for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
            const float shadow=visibility(p,shapes,x,y,1,{{.1f,.1f}});
            for(unsigned c=0;c<3;++c) {
                const float albedo=linear(c==0?.8f:c==1?.4f:.2f);
                close(cast.pixel(x,y)[c],albedo*shadow*alpha+bg[c]*(1-alpha),"forward BLEND diffuse+independent native stock PCF+blend oracle",.003f);
                close(clear.pixel(x,y)[c],albedo*alpha+bg[c]*(1-alpha),"omitted forward shadow input preserves prior lit result",.001f);
            }
            close(cast.pixel(x,y)[3],alpha,"native shadows preserve material alpha including visually opaque BLEND",.00001f);
            close(cast.depth[y*extent+x],1,"native forward shadow leaves no-write D32 untouched",0);
            close(clear.pixel(x,y)[3],cast.pixel(x,y)[3],"shadowing preserves captured separate alpha blend factors",0);
        }
        require(clear.pixel(3,8)[0]-cast.pixel(3,8)[0]>.1f,"alpha1 and partial alpha have decisive native diffuse shadow contrast");
        close(clear.pixel(12,8)[0],cast.pixel(12,8)[0],"unoccluded forward legacy sunlight identical",0);
    }
    auto fixture=receiver(); fixture.state.depthWrite=true;
    const auto written=renderForward(device,queue,{fixture},parameters(),shapes);
    for(float depth:written.depth) close(depth,.5f,"forward shadow preserves explicit D32 write semantics",0);
    Target clearTarget; clearTarget.create(device); CloudCommandContext clearCommands;
    require(SUCCEEDED(clearCommands.create(device,queue))&&SUCCEEDED(clearCommands.begin()),"independent native clear-only control");
    fixtureClear(clearTarget,clearCommands.list(),bg,true);
    const auto clearOnly=readback(device,clearTarget,clearCommands);
    const auto occluded=renderForward(device,queue,{receiver()},parameters(),shapes,true,bg,true);
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent/2;++x) {
        for(unsigned c=0;c<4;++c) close(occluded.pixel(x,y)[c],clearOnly.pixel(x,y)[c],"opaque D32 occludes forward shadowed BLEND bit-exactly vs independent GPU clear",0);
        close(occluded.depth[y*extent+x],.2f,"native opaque D32 preserved under occluded forward draw",0);
    }
    std::cout<<"[PASS] Native forward legacy directional: alpha1/partial BLEND static+rigged normal mapped, full-image independent PCF/diffuse/blend oracle, stale/missing retry, caller/map-owner destruction, unchanged alpha and D32 no-write/write/occlusion"<<std::endl;
}
static void specularFullbrightAndLocal(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const Shapes shapes{}; auto fixture=receiver(); fixture.textures[0]=texture(501,{{0,0,0,.6f}});
    fixture.material.specularColor={1,1,1,1}; fixture.material.hasSpecularMap=true;
    const auto cast=renderForward(device,queue,{fixture},parameters(),shapes),clear=renderForward(device,queue,{fixture},parameters(),shapes,false);
    for(unsigned x:{3u,12u}) for(unsigned y:{3u,8u,12u}) {
        const float ex=2*(float(x)+.5f)/extent-1,ey=1-2*(float(y)+.5f)/extent;
        const float vl=std::sqrt(ex*ex+ey*ey+1),vz=1/vl;
        const float hl=std::sqrt(2+2*vz),nh=(1+vz)/hl,vh=(1+vz)/hl;
        const float fres=std::pow(1-vh,5.f)*.4f+.5f,gt=std::max(0.f,std::min(2*nh*vz/vh,2*nh/vh));
        const float spec=fres*gt/nh,shadow=x<extent/2?0.f:1.f;
        for(unsigned c=0;c<3;++c) {
            close(clear.pixel(x,y)[c],spec*.6f+.4f*(c==0?.08f:c==1?.12f:.16f),"forward direct specular independent stock half-vector/LUT/blend oracle",.003f);
            close(cast.pixel(x,y)[c],spec*shadow*.6f+.4f*(c==0?.08f:c==1?.12f:.16f),"native occlusion suppresses actual forward legacy direct specular",.003f);
        }
        close(clear.pixel(x,y)[3],cast.pixel(x,y)[3],"directional specular does not replace BLEND alpha",0);
    }
    require(clear.pixel(3,8)[0]-cast.pixel(3,8)[0]>.1f,"isolated actual legacy forward specular has decisive shadow contrast");
    auto fullbright=receiver(.375f); fullbright.material.emissiveBrightness=1;
    const auto brightCast=renderForward(device,queue,{fullbright},parameters(),shapes),brightClear=renderForward(device,queue,{fullbright},parameters(),shapes,false);
    require(brightCast.pixels==brightClear.pixels&&brightCast.depth==brightClear.depth,"native forward fullbright exactly independent of directional shadow maps");
    auto dark=directLighting(); dark.sunlight={0,0,0}; auto local=pointLight();
    const auto localCast=renderForward(device,queue,{receiver(.375f)},parameters(),shapes,true,{{0,0,0,0}},false,&dark,&local);
    const auto localClear=renderForward(device,queue,{receiver(.375f)},parameters(),shapes,false,{{0,0,0,0}},false,&dark,&local);
    require(localCast.pixels==localClear.pixels&&localCast.pixel()[0]>0,"native directional shadow leaves actual local lighting unchanged");
    std::cout<<"[PASS] Native forward legacy directional: independent direct-specular scalar oracle, fullbright exact invariance and unaffected actual local light/alpha"<<std::endl;
}
static void classicLiveAngle(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto light=directLighting(); light.classicMode=1;
    light.lightDirection={-std::sqrt(1-.689669f*.689669f-.19047f*.19047f),.689669f,.19047f};
    light.sunlight={1,.976544f,.906177f}; light.ambient={.689674f,.55557f,.411889f}; light.cloudShadow=.71f;
    auto p=parameters(); p.sunDirection=light.lightDirection; const Shapes shapes{};
    const auto gamma=[](float value) { return value<=.0031308f?12.92f*value:1.055f*std::pow(value,1.f/2.4f)-.055f; };
    const float direct=std::pow(.19047f,1.2f),ambientNormal=1-.25f*.19047f*.19047f;
    for(float alpha:{1.f,.375f}) {
        const auto cast=renderForward(device,queue,{receiver(alpha)},p,shapes,true,{{0,0,0,0}},false,&light);
        const auto clear=renderForward(device,queue,{receiver(alpha)},p,shapes,false,{{0,0,0,0}},false,&light);
        for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) for(unsigned c=0;c<3;++c) {
            const float ambient=std::pow(light.ambient[c]+(1-light.ambient[c])*.71f*.5f,.9f)*.57f*ambientNormal;
            const float shadow=visibility(p,shapes,x,y,1,{{.1f,.1f}}),albedo=linear(c==0?.8f:c==1?.4f:.2f);
            const float incident=linear(ambient*.9f+gamma(std::min(direct,shadow))*light.sunlight[c]*1.35f*.7f);
            const float unoccluded=linear(ambient*.9f+gamma(direct)*light.sunlight[c]*1.35f*.7f);
            close(cast.pixel(x,y)[c],incident*albedo*1.1f*alpha,"classic1 live NL=.19047 native shadow independent atmosphere/gamma/diffuse/blend oracle",.002f);
            close(clear.pixel(x,y)[c],unoccluded*albedo*1.1f*alpha,"classic1 live-angle omitted shadow result independent oracle",.002f);
        }
        require(clear.pixel(3,8)[0]-cast.pixel(3,8)[0]>.05f,"classic1 live grazing directional light retains decisive alpha1/partial shadow contrast");
    }
    std::cout<<"[PASS] Native forward legacy directional classic1: actual live NL=.19047, sun/ambient/cloud colors, full-image independent atmosphere + gamma + shadow + blend oracle and decisive alpha1/partial contrast"<<std::endl;
}
static void orderedBanks(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto shadowMaps=maps(device,queue,parameters(),Shapes{});
    std::array<GrassVertex,4> vertices{}; const Fixture base;
    for(unsigned i=0;i<4;++i) {
        vertices[i].position=base.vertices[i].position; vertices[i].normal={0,0,1};
        vertices[i].uv={.1f,.1f}; vertices[i].color={255,255,255,255};
    }
    std::array<SkyTextureSnapshot,2> textures{{texture(951,{{1,0,0,.5f}}),texture(952,{{0,0,1,.5f}})}};
    std::array<AlphaBlendDrawSource,2> source{}; AlphaBlendDrawState state;
    state.fullbright=true; state.cullMode=AlphaBlendCullMode::None;
    state.alphaBlendSource=1; state.alphaBlendDestination=0;
    for(unsigned i=0;i<2;++i) {
        source[i].geometry.resource=961+i; source[i].geometry.revision=1;
        source[i].geometry.vertices=vertices.data(); source[i].geometry.vertexCount=4;
        source[i].geometry.indices=base.indices.data(); source[i].geometry.indexCount=6;
        source[i].geometry.texture=&textures[i]; source[i].state=state;
    }
    AlphaBlendSnapshot simplePacket;
    require(simplePacket.capture({801,1,971,1},source.data(),source.size())==GrassCheck::Ready,"forward shadow ordered Simple packet");
    GrassFrameView simpleView; simpleView.width=simpleView.height=extent; simpleView.matrices={matrices(),matrices()};
    auto simple=std::make_unique<AlphaBlendSceneRecorder>(); std::string diagnostic;
    UINT64 before=debugMessages->GetNumStoredMessages();
    const auto simpleHr=simple->create(device,simplePacket,simpleView,directLighting(),&diagnostic);
    simpleSamplerRanges.emplace_back(before,debugMessages->GetNumStoredMessages());
    require(SUCCEEDED(simpleHr),"forward shadow ordered Simple bank");
    auto middle=receiver(.5f); middle.textures[0]=texture(981,{{0,1,0,.5f}});
    auto legacyPacket=snapshot({middle}); auto legacyView=view({middle}); auto pbr=probeLighting(false);
    auto legacy=std::make_unique<LegacyAlphaSceneRecorder>();
    before=debugMessages->GetNumStoredMessages();
    const auto legacyHr=legacy->create(device,legacyPacket,legacyView,directLighting(),&diagnostic,nullptr,&pbr,nullptr,shadowMaps.get());
    legacySamplerRanges.emplace_back(before,debugMessages->GetNumStoredMessages());
    require(SUCCEEDED(legacyHr)&&legacy->directionalShadowsEnabled(),"native maps retained by sorted Legacy bank");
    OrderedAlphaSceneRecording ordered;
    require(SUCCEEDED(ordered.append(std::move(simple),std::move(legacy),{
        {AlphaShaderFamily::Simple,0,1},{AlphaShaderFamily::LegacyMaterial,0,1},{AlphaShaderFamily::Simple,1,1}})),"forward shadow mixed sorted descriptor tape");
    simplePacket={}; simpleView={}; legacyPacket={}; legacyView={}; pbr={}; shadowMaps.reset(); textures={}; vertices={}; source={}; middle={};
    Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"forward shadow ordered command context");
    fixtureClear(target,commands.list(),{{0,0,0,0}},false);
    require(SUCCEEDED(ordered.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"Simple -> shadowed Legacy -> Simple native replay");
    const auto image=readback(device,target,commands);
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
        close(image.pixel(x,y)[0],.125f,"first Simple red remains behind shadowed Legacy and Simple blue",0);
        close(image.pixel(x,y)[1],.25f*visibility(parameters(),Shapes{},x,y,1,{{.1f,.1f}}),"native shadowed Legacy stays between original Simple runs",.001f);
        close(image.pixel(x,y)[2],.5f,"last Simple blue follows shadow descriptor bank",0);
        close(image.pixel(x,y)[3],.5f,"sorted shadow run leaves final blend alpha unchanged",0);
        close(image.depth[y*extent+x],1,"sorted shadow banks preserve native D32 no-write",0);
    }
    std::cout<<"[PASS] Native Simple -> shadowed Legacy -> Simple ordered tape: exact RGB/alpha/depth, bank/descriptor switches and caller/map-owner destruction"<<std::endl;
}
static void cascadesMoonAndJitter(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    for(unsigned cascade=0;cascade<4;++cascade) {
        const float distance=std::array<float,4>{{1,5.5f,11,24}}[cascade]; Shapes shapes;
        for(unsigned c=0;c<4;++c) shapes[c].enabled=c==cascade;
        shapes[cascade].horizontal=true; auto p=parameters(distance);
        const auto image=renderForward(device,queue,{receiver(1,distance)},p,shapes,true,{{0,0,0,0}});
        for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x)
            close(image.pixel(x,y)[0],linear(.8f)*visibility(p,shapes,x,y,distance,{{.1f,.1f}}),"four selected cascades and exactly one GL-to-native Y flip oracle",.003f);
        require(image.pixel(8,3)[0]-image.pixel(8,12)[0]>.5f,"each actual cascade independently shadows correct bottom half");
    }
    Shapes shapes; auto p=parameters(); p.sunUp=false; p.sunDirection={1,0,0}; p.moonDirection={0,0,1}; p.offset=.35f;
    const auto moon=renderForward(device,queue,{receiver()},p,shapes,true,{{0,0,0,0}});
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x)
        close(moon.pixel(x,y)[0],linear(.8f)*visibility(p,shapes,x,y,1,{{.1f,.1f}}),"actual moon selection avoids displaced sun receiver coordinates",.003f);
    auto disabled=parameters(); disabled.enabled=false; Shapes empty;
    for(auto& shape:empty) shape.enabled=false;
    const auto disabledImage=renderForward(device,queue,{receiver()},disabled,empty,true,{{0,0,0,0}});
    const auto absentImage=renderForward(device,queue,{receiver()},parameters(),empty,false,{{0,0,0,0}});
    require(disabledImage.pixels==absentImage.pixels&&disabledImage.depth==absentImage.depth,"disabled native map producer exactly matches omitted forward input");
    // A fractional light-space X deliberately makes stock diffuse-UV jitter
    // choose different comparison texels. Screen coordinates are unchanged.
    p=parameters(); for(auto& m:p.eyeToShadow) m[3]+=.5f/mapSize;
    auto first=receiver(),second=first;
    for(auto& v:first.vertices) v.uv[0][1]=.2f/mapSize;
    for(auto& v:second.vertices) v.uv[0][1]=.8f/mapSize;
    const auto a=renderForward(device,queue,{first},p,shapes,true,{{0,0,0,0}}),b=renderForward(device,queue,{second},p,shapes,true,{{0,0,0,0}});
    float maximum=0;
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
        close(a.pixel(x,y)[0],linear(.8f)*visibility(p,shapes,x,y,1,{{.1f,.2f/mapSize}}),"stock legacy diffuseUV low fractional PCF jitter",.003f);
        close(b.pixel(x,y)[0],linear(.8f)*visibility(p,shapes,x,y,1,{{.1f,.8f/mapSize}}),"stock legacy diffuseUV high fractional PCF jitter",.003f);
        maximum=std::max(maximum,std::abs(a.pixel(x,y)[0]-b.pixel(x,y)[0]));
    }
    require(maximum>.05f,"diffuseUV PCF jitter has decisive independent negative screenUV control");
    std::cout<<"[PASS] Native forward legacy directional: all four actual cascades, GL/native Y, moon selection and decisive stock diffuseUV PCF jitter rather than screenUV"<<std::endl;
}
}
int main()
{
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"forward shadow D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"forward shadow DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc);
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    require(device!=nullptr,"forward shadow hardware device"); Com<ID3D12InfoQueue> messages;
    require(SUCCEEDED(device.As(&messages)),"forward shadow debug info queue"); forward_shadow_test::debugMessages=messages.Get();
    require(SUCCEEDED(messages->SetMessageCountLimit(100000)),"bounded forward debug diagnostic storage");
    D3D12_COMMAND_QUEUE_DESC qd={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue))),"forward shadow direct queue");
    forward_shadow_test::diffuseAndBlend(device.Get(),queue.Get());
    forward_shadow_test::specularFullbrightAndLocal(device.Get(),queue.Get());
    forward_shadow_test::classicLiveAngle(device.Get(),queue.Get());
    forward_shadow_test::cascadesMoonAndJitter(device.Get(),queue.Get());
    forward_shadow_test::orderedBanks(device.Get(),queue.Get());
    unsigned baseline=0,samplerBaseline=0;
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i) {
        SIZE_T bytes=0; messages->GetMessage(i,nullptr,&bytes); std::vector<unsigned char> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        require(SUCCEEDED(messages->GetMessage(i,message,&bytes)),"forward shadow debug message read");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"forward shadow debug error/corruption"); }
        if(message->Severity==D3D12_MESSAGE_SEVERITY_WARNING) {
            const bool fixtureClear=std::any_of(forward_shadow_test::fixtureClearRanges.begin(),forward_shadow_test::fixtureClearRanges.end(),[i](const auto& range){return i>=range.first&&i<range.second;});
            if(fixtureClear&&((message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE&&
                std::strstr(message->pDescription,"ClearRenderTargetView"))||
                (message->ID==D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE&&
                std::strstr(message->pDescription,"ClearDepthStencilView")))) ++baseline;
            else if(std::any_of(forward_shadow_test::legacySamplerRanges.begin(),forward_shadow_test::legacySamplerRanges.end(),[i](const auto& range){return i>=range.first&&i<range.second;})&&
                std::strstr(message->pDescription,"ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")) ++samplerBaseline;
            else if(std::any_of(forward_shadow_test::simpleSamplerRanges.begin(),forward_shadow_test::simpleSamplerRanges.end(),[i](const auto& range){return i>=range.first&&i<range.second;})&&
                std::strstr(message->pDescription,"ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")) ++samplerBaseline;
            else { std::cerr<<message->pDescription<<std::endl; require(false,"forward shadow new/unclassified debug warning"); }
        }
    }
    require(messages->GetNumMessagesDiscardedByMessageCountLimit()==0,"no forward debug diagnostics dropped");
    std::cout<<"[PASS] Native forward legacy directional D3D12 debug: new/unclassified warnings=0, no errors/corruption; unchanged fixture optimized-clear warnings="<<baseline<<", bounded existing512 material sampler warnings="<<samplerBaseline<<std::endl;
}
