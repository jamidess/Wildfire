// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Immutable fixtures provide native HDR/D32 plumbing and independent stock
// double-precision equations. No expected value is read from native HLSL.
#pragma push_macro("main")
#undef main
#define main simpleDefaultIrradianceFixtureMain
#include "firedodo_native_simple_alpha_local_light_test.cpp"
#undef main
#pragma pop_macro("main")

namespace simple_alpha_irradiance_test
{
using namespace simple_alpha_local_test;
static ID3D12InfoQueue* info=nullptr;
static std::vector<std::pair<UINT64,UINT64>> clears,samplers;
static unsigned images=0;

static TerrainPbrLightingSnapshot coloredProbe(bool uniform=false)
{
    auto result=probeLighting(); WaterProbeMip mip; mip.width=mip.height=64;
    mip.rgba.resize(6u*64u*64u*4u);
    for(unsigned face=0;face<6;++face) for(unsigned pixel=0;pixel<64u*64u;++pixel) {
        const auto index=(face*64u*64u+pixel)*4u;
        mip.rgba[index]=uniform?.8f:.3f+.41f*static_cast<float>(face);
        mip.rgba[index+1]=uniform?.5f:2.4f-.29f*static_cast<float>(face);
        mip.rgba[index+2]=uniform?1.2f:.2f+.33f*static_cast<float>(face);
        mip.rgba[index+3]=1;
    }
    require(result.irradiance.capture(801,2,8301,1,{mip})==WaterProbeCheck::Ready,
        "strict owned bright direction-coded default irradiance cube");
    require(result.validFor(801),"same-frame complete default-only lighting packet"); return result;
}
static void cpuChecks()
{
    auto packet=coloredProbe(); unsigned rejected=0;
    const auto reject=[&](TerrainPbrLightingSnapshot bad) {
        require(!bad.validFor(801),"strict ordinary default-probe packet rejects invalid present data");
        require(packet.validFor(801),"invalid-copy rejection preserves original valid owned packet"); ++rejected;
    };
    auto bad=packet; bad.frame=802; reject(bad);
    bad=packet; bad.frame=0; reject(bad);
    bad=packet; bad.irradiance.clear(); reject(bad);
    bad=packet; bad.radiance.clear(); reject(bad);
    bad=packet; bad.brdf={}; reject(bad);
    for(float radius:{4095.f,4097.f,std::numeric_limits<float>::infinity()}) {
        bad=packet; bad.defaultProbeRadius=radius; reject(bad);
    }
    for(unsigned c=0;c<3;++c) {
        bad=packet; bad.defaultProbeCenterEye[c]=std::numeric_limits<float>::quiet_NaN(); reject(bad);
    }
    for(unsigned c=0;c<9;++c) {
        bad=packet; bad.environmentTransform[c]=std::numeric_limits<float>::infinity(); reject(bad);
    }
    for(float scaleValue:{-.1f,65.f,std::numeric_limits<float>::quiet_NaN()}) {
        bad=packet; bad.irradianceScale=scaleValue; reject(bad);
    }
    for(float scaleValue:{0.f,.4f,1.f,2.f,64.f}) {
        auto valid=packet; valid.irradianceScale=scaleValue;
        require(valid.validFor(801),"actual zero/raw/HDR probe scales remain valid without clamping");
    }
    bad=packet;
    auto stale=bad.irradiance.mips();
    require(bad.irradiance.capture(802,2,8302,1,std::move(stale))==WaterProbeCheck::Ready,
        "strict stale-cube fixture owns valid data with wrong frame"); reject(bad);
    bad=packet; bad.probesEnabled=false; bad.radiance.clear(); bad.irradiance.clear();
    require(bad.validFor(801),"disabled standalone packet admits empty probe cubes and atmospheric compatibility");
    const auto stable=packet.irradiance.contentHash(); auto owned=packet;
    auto source=packet.irradiance.mips(); source[0].rgba[0]=31;
    packet={}; source.clear(); source.shrink_to_fit();
    require(owned.validFor(801)&&owned.irradiance.contentHash()==stable&&owned.irradiance.mips()[0].rgba[0]==.3f,
        "cube and matrices survive producer destruction as an independent owned snapshot");
    Simple input=riggedSimple(); auto mesh=captureSimple({input}); auto camera=cameraSimple({input});
    const auto vertices=mesh.geometry().vertices(); const auto palette=camera.matrices[0].skin.joints;
    input={};
    require(mesh.ready()&&mesh.geometry().vertices()[0].weights==vertices[0].weights&&
        camera.matrices[0].skin.joints==palette,"ordinary weighted skin and probe owners can retire independently");
    std::cout<<"[PASS] Ordinary default irradiance CPU: "<<rejected
        <<" strict packet rejection controls, exact 4096 sphere, scale endpoints, disabled compatibility and destroyed cube/skin owners"<<std::endl;
}

// Explicit stock ordinary-alpha order: original interpolated varying normal,
// atmosphere -> default irradiance -> sun -> actual locals -> fog -> exposure.
static V4 oracle(const Simple& input,V3 pos,V3 normal,const TerrainLightingParameters& lighting,
    const TerrainPbrLightingSnapshot* probe,const AlphaBlendAtmosphereParameters* fog=nullptr,double shadow=1)
{
    const auto original=input.vertices[0].uv;
    const UV uv{{input.animation[0]*original[0]+input.animation[1]*original[1]+input.animation[3],
        input.animation[4]*original[0]+input.animation[5]*original[1]+input.animation[7]}};
    const auto raw=sample(input.image,uv); V4 tap{};
    for(unsigned c=0;c<4;++c) { const auto sw=input.state.textureSwizzle[c]; tap[c]=sw==0?0:(sw==1?1:raw[sw-6403]); }
    const auto vertex=input.vertices[0].color; V3 albedo{};
    for(unsigned c=0;c<3;++c) albedo[c]=decode(tap[c]*vertex[c]/255.);
    const bool lit=!input.state.fullbright;
    const V3 direction{{lighting.lightDirection[0],lighting.lightDirection[1],lighting.lightDirection[2]}};
    const auto atmosphere=atmos(pos,normal,lit?direction:V3{},lit,lighting,fog);
    V3 ambient=atmosphere.ambient,result=albedo;
    if(lit) {
        if(probe&&probe->probesEnabled&&lighting.classicMode<.5f) {
            const auto value=cubeColor(*probe,pos,normal); const double weight=std::min(1.f,probe->irradianceScale);
            for(unsigned c=0;c<3;++c) ambient[c]=ambient[c]*(1-weight)+std::max(0.,value[c])*probe->irradianceScale*weight;
        }
        const double direct=bound(dot(normal,direction));
        for(unsigned c=0;c<3;++c) result[c]=(lighting.classicMode>=.5f?
            decode(ambient[c]*.9+encode(std::min(std::pow(direct,1.2),shadow))*atmosphere.sun[c]*1.35*.7):
            ambient[c]+std::min(direct,shadow)*atmosphere.sun[c])*albedo[c];
        if(input.state.hasLocalLights) {
            const auto local=localColor(input.state.localLights,pos,normal,false,lighting.classicMode>=.5f,albedo);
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
    for(unsigned c=0;c<3;++c) output[c]=static_cast<float>(bound(result[c]*lighting.preExposure*(lit&&lighting.classicMode>=.5f?1.1:1),0,65504));
    output[3]=tap[3]*vertex[3]/255.f; return output;
}
static Image draw(ID3D12Device* device,ID3D12CommandQueue* queue,std::vector<Simple> inputs,
    const TerrainLightingParameters& lighting,const TerrainPbrLightingSnapshot* source,
    const AlphaBlendAtmosphereParameters* sourceFog=nullptr,bool occluder=false,
    V4 background={{0,0,0,0}},std::unique_ptr<DirectionalShadowRenderer> shadow={})
{
    auto packet=captureSimple(inputs); auto camera=cameraSimple(inputs);
    auto owned=source?*source:TerrainPbrLightingSnapshot{};
    auto fog=sourceFog?*sourceFog:AlphaBlendAtmosphereParameters{};
    AlphaBlendSceneRecorder scene; std::string diagnostic;
    const UINT64 before=info->GetNumStoredMessages();
    const HRESULT hr=scene.create(device,packet,camera,lighting,&diagnostic,sourceFog?&fog:nullptr,source?&owned:nullptr,shadow.get());
    const UINT64 after=info->GetNumStoredMessages(); samplers.emplace_back(before,after);
    unsigned known=0;
    for(UINT64 i=before;i<after;++i) {
        SIZE_T bytes=0; info->GetMessage(i,nullptr,&bytes); std::vector<unsigned char> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        require(SUCCEEDED(info->GetMessage(i,message,&bytes)),"bounded existing sampler diagnostic read");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_WARNING&&std::strstr(message->pDescription,
            "ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")) ++known;
    }
    require(known<=packet.geometry().textures().size(),"known sampler warnings bounded by actual existing texture count");
    if(FAILED(hr)) std::cerr<<"default create=0x"<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&scene.ready()&&!scene.recorded(),"ordinary owned default-irradiance recorder creation");
    std::size_t count=0,rigged=0;
    for(const auto& input:inputs) if(!input.state.fullbright&&!input.state.particle&&source&&
        source->probesEnabled&&lighting.classicMode<.5f) { ++count; rigged+=input.rigged?1:0; }
    require(scene.simpleDefaultIrradianceDrawCount()==count&&scene.riggedSimpleDefaultIrradianceDrawCount()==rigged,
        "modern ordinary probe telemetry excludes fullbright/particle/classic/null/disabled paths");
    inputs.clear(); inputs.shrink_to_fit(); packet={}; camera={}; owned={}; fog={}; shadow.reset();
    Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"owned ordinary probe command generation");
    const UINT64 clearBefore=info->GetNumStoredMessages(); target.clear(commands.list(),background,occluder);
    clears.emplace_back(clearBefore,info->GetNumStoredMessages());
    require(FAILED(scene.recordRange(commands.list(),target.color.Get(),target.depth.Get(),extent,extent,0,0))&&!scene.recorded(),
        "invalid empty range cannot consume probe upload generation");
    require(SUCCEEDED(scene.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"ordinary probe replay after ALL source owners retire");
    require(FAILED(scene.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"one immutable target cannot apply irradiance twice");
    ++images; return readback(device,target,commands);
}
static void check(const Image& image,const Simple& input,const TerrainLightingParameters& lighting,
    const TerrainPbrLightingSnapshot* probe,const char* label,const AlphaBlendAtmosphereParameters* fog=nullptr,
    V4 background={{0,0,0,0}},double shadow=1,bool gradient=false)
{
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
        const V3 normal=gradient?V3{{.8*(1-2.*(x+.5)/extent),0,.6}}:normalSimple(input);
        const auto expected=blend(oracle(input,eyeSimple(input,x,y),normal,lighting,probe,fog,shadow),background,input.state);
        for(unsigned c=0;c<4;++c) close(image.pixel(x,y)[c],expected[c],label,.003f+std::abs(expected[c])*.0015f);
        close(image.depth[y*extent+x],input.state.depthWrite?.5f:1.f,"probe lighting preserves native depth write state",.000001f);
    }
}
static void scaleDirectionSkin(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto probe=coloredProbe(); auto lighting=directLighting(); lighting.sunlight={{.4f,.6f,.8f}};
    lighting.ambient={{.2f,.4f,.6f}}; lighting.preExposure=1.6f;
    for(bool rigged:{false,true}) for(float scaleValue:{0.f,.4f,1.f,2.f}) {
        Simple input=rigged?riggedSimple():Simple{}; probe.irradianceScale=scaleValue;
        check(draw(device,queue,{input},lighting,&probe),input,lighting,&probe,
            "ordinary raw probe scale * min(scale,1), sun, exposure and weighted-skin normal");
    }
    probe.irradianceScale=.4f; lighting.sunlight={{0,0,0}};
    Simple input;
    input.normal({{1,0,0}});
    check(draw(device,queue,{input},lighting,&probe),input,lighting,&probe,"actual +X default cube face");
    input.normal({{0,-1,0}});
    check(draw(device,queue,{input},lighting,&probe),input,lighting,&probe,"actual -Y default cube face");
    input.normal({{0,0,1}}); probe.environmentTransform={{0,0,1,0,1,0,-1,0,0}};
    check(draw(device,queue,{input},lighting,&probe),input,lighting,&probe,"owned nontrivial eye-to-environment cube rotation");
    input.normal({{.8,0,.6}}); probe.environmentTransform={{1,0,0,0,1,0,0,0,1}};
    probe.defaultProbeCenterEye={{3072.75f,0,0}};
    check(draw(device,queue,{input},lighting,&probe),input,lighting,&probe,"actual displaced 4096 sphere shifts ambient cube ray before rotation");
    const auto shifted=oracle(input,eyeSimple(input,8,8),normalSimple(input),lighting,&probe);
    auto centered=probe; centered.defaultProbeCenterEye={{0,0,0}};
    const auto unshifted=oracle(input,eyeSimple(input,8,8),normalSimple(input),lighting,&centered);
    require(std::abs(shifted[0]-unshifted[0])>.01f,"center displacement control changes independent expected face color");
    std::cout<<"[PASS] Ordinary default irradiance: raw scales 0/.4/1/2, static+weighted skin, bright colored cube faces, environment rotation and displaced exact 4096 sphere"<<std::endl;
}
static void compatibility(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto lighting=directLighting(); lighting.preExposure=1.7f; auto probe=coloredProbe();
    for(bool rigged:{false,true}) {
        Simple input=rigged?riggedSimple():Simple{}; lighting.classicMode=1;
        const auto withProbe=draw(device,queue,{input},lighting,&probe);
        const auto absent=draw(device,queue,{input},lighting,nullptr);
        check(withProbe,input,lighting,&probe,"classic skips default irradiance before classic .9/1.35/1.1 arithmetic");
        require(withProbe.pixels==absent.pixels&&withProbe.depth==absent.depth,"classic probe/null compatibility is bit-identical");
    }
    lighting.classicMode=0; Simple input;
    const auto absent=draw(device,queue,{input},lighting,nullptr);
    auto disabled=probe; disabled.probesEnabled=false;
    const auto off=draw(device,queue,{input},lighting,&disabled);
    check(absent,input,lighting,nullptr,"null standalone ordinary packet retains original atmosphere");
    require(absent.pixels==off.pixels&&absent.depth==off.depth,"disabled/null standalone ordinary probe paths are bit-identical");
    input.state.fullbright=true;
    auto bad=probe; bad.frame=0; bad.brdf={}; bad.irradiance.clear(); bad.defaultProbeRadius=-1;
    bad.environmentTransform[8]=std::numeric_limits<float>::quiet_NaN();
    const auto ignored=draw(device,queue,{input},lighting,&bad);
    const auto unlit=draw(device,queue,{input},lighting,nullptr);
    check(ignored,input,lighting,nullptr,"fullbright ignores entirely invalid supplied ambient packet");
    require(ignored.pixels==unlit.pixels&&ignored.depth==unlit.depth,"fullbright invalid/null probe exclusion is bit-identical");
    std::cout<<"[PASS] Ordinary default irradiance compatibility: classic static+skin, null/disabled atmosphere and invalid-packet fullbright exclusion"<<std::endl;
}
static void preservation(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto lighting=directLighting(); lighting.preExposure=1.4f; auto probe=coloredProbe(); probe.irradianceScale=.4f;
    Simple input; addLight(input.state.localLights,1,{{0,0,0}},{{0,0,-1}},4,.9f,true,{{.8,.3,.6}});
    input.image=texture(8361,{{.8f,.6f,.4f,.2f},{.2f,.7f,.5f,.7f},{.3f,.4f,.9f,.4f},{.9f,.2f,.6f,.9f}},2,2);
    input.uv(.1f,.1f); input.state.textureSwizzle={{6405,6404,6403,6406}};
    input.state.depthWrite=true; input.state.blendEnabled=true;
    input.state.alphaBlendSource=1; input.state.alphaBlendDestination=0; const V4 background{{.08f,.12f,.16f,.6f}};
    for(float phase:{0.f,.5f}) {
        input.animation[3]=phase; input.animation[7]=phase;
        check(draw(device,queue,{input},lighting,&probe,nullptr,false,background),input,lighting,&probe,
            "probe/sun/local lighting preserves actual animation, swizzle, separate alpha blending and D32 write",nullptr,background);
    }
    input.state.blendEnabled=false; input.state.depthWrite=false;
    input.state.waterPlane={{0,0,1,0}}; input.state.waterSign=-1;
    AlphaBlendAtmosphereParameters fog; fog.waterFogColor={{.2f,.4f,.6f,1}}; fog.waterFogDensity=12; fog.waterFogKS=.6f;
    check(draw(device,queue,{input},lighting,&probe,&fog),input,lighting,&probe,"probe and local sum precedes native underwater fog",&fog);
    input.state.waterPlane={{0,0,1,2}}; input.state.waterSign=1;
    lighting.blueDensity={{.05f,.09f,.02f}}; lighting.hazeDensity=.03f; lighting.densityMultiplier=.4f;
    fog.blueHorizon={{.3f,.5f,.7f}}; fog.hazeHorizon=.2f; fog.distanceMultiplier=3; fog.skyHdrScale=1.3f;
    check(draw(device,queue,{input},lighting,&probe,&fog),input,lighting,&probe,"probe and local sum precedes native atmospheric fog",&fog);
    lighting=directLighting(); input=Simple{}; input.state.depthWrite=true;
    addLight(input.state.localLights,7,{{0,0,0}},{{0,0,-1}},4,.9f,false,{{.8,.3,.6}});
    check(draw(device,queue,{input},lighting,&probe,nullptr,false,{{0,0,0,0}},solidMaps(device,queue)),
        input,lighting,&probe,"ambient irradiance and local light remain independent of native sun occluder",nullptr,{{0,0,0,0}},0);
    const auto occluded=draw(device,queue,{input},lighting,&probe,nullptr,true);
    close(occluded.pixel(4,8)[0],0,"native opaque D32 still hides probed alpha"); close(occluded.depth[132],.2f,"native opaque D32 unchanged");
    const auto visible=oracle(input,eyeSimple(input,12,8),normalSimple(input),lighting,&probe);
    for(unsigned c=0;c<4;++c) close(occluded.pixel(12,8)[c],visible[c],"unoccluded probed alpha survives authored native depth",.004f);
    std::cout<<"[PASS] Ordinary default irradiance order: animation/swizzle, alpha blending, native depth, sun occlusion, local cones and water/atmospheric fog"<<std::endl;
}
static void interpolatedNormalAndParticle(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto probe=coloredProbe(true); probe.irradianceScale=.4f; auto lighting=directLighting();
    lighting.sunlight={{1,.8f,.6f}}; lighting.preExposure=1.6f; Simple input;
    for(unsigned i=0;i<4;++i) input.vertices[i].normal={{i<2?.8f:-.8f,0,.6f}};
    const auto gradient=draw(device,queue,{input},lighting,&probe);
    check(gradient,input,lighting,&probe,"ordinary fragment keeps original interpolated varying WITHOUT fragment renormalization",nullptr,{{0,0,0,0}},1,true);
    const V3 original{{.8*(1-2.*8.5/extent),0,.6}};
    const auto correct=oracle(input,eyeSimple(input,8,8),original,lighting,&probe);
    const auto incorrect=oracle(input,eyeSimple(input,8,8),unit(original),lighting,&probe);
    require(std::abs(correct[0]-incorrect[0])>.01f,"gradient normal strong scalar control detects inserted fragment normalization");
    input=Simple{}; input.state.particle=true; input.state.useLitParticles=true; input.uv(.95f,.5f);
    input.pose.modelView[3]=-.0625f; input.pose.modelView[7]=.0625f; probe=coloredProbe();
    lighting.sunlight={{0,0,0}}; lighting.ambient={{.3f,.5f,.7f}};
    const auto particle=draw(device,queue,{input},lighting,&probe);
    const auto expected=particle_alpha_test::oracle(input,{{0,0,-1}},lighting,probe);
    for(unsigned c=0;c<4;++c) close(particle.pixel()[c],expected[c],"existing particle ambient keeps billboard normal before spherical volume wrapping",.004f);
    std::cout<<"[PASS] Original normal semantics: vertex-normalized/interpolated ordinary varying, strong no-fragment-renormalization control and unchanged particle pre-wrap ambient normal"<<std::endl;
}
static void admission(ID3D12Device* device)
{
    Simple input; auto mesh=captureSimple({input}); auto camera=cameraSimple({input});
    auto lighting=directLighting(); auto valid=coloredProbe(); unsigned count=0;
    for(unsigned kind=0;kind<4;++kind) {
        auto invalid=valid;
        if(kind==0) invalid.frame=802;
        else if(kind==1) invalid.irradiance.clear();
        else if(kind==2) invalid.environmentTransform[4]=std::numeric_limits<float>::quiet_NaN();
        else invalid.defaultProbeRadius=2048;
        AlphaBlendSceneRecorder recorder; std::string diagnostic;
        const auto before=info->GetNumStoredMessages();
        require(FAILED(recorder.create(device,mesh,camera,lighting,&diagnostic,nullptr,&invalid))&&
            !recorder.ready()&&diagnostic=="simple-lighting-packet-frame"&&info->GetNumStoredMessages()==before,
            "invalid present ordinary packet rejects atomically BEFORE any device resource attempt");
        const auto start=info->GetNumStoredMessages();
        require(SUCCEEDED(recorder.create(device,mesh,camera,lighting,&diagnostic,nullptr,&valid))&&recorder.ready()&&diagnostic.empty(),
            "same recorder permits corrected retry after strict ordinary packet admission");
        samplers.emplace_back(start,info->GetNumStoredMessages()); ++count;
    }
    std::cout<<"[PASS] Ordinary GPU admission: "<<count<<" invalid present frame/cube/matrix/radius packets reject before resources and permit same-owner corrected retry"<<std::endl;
}
static void validateDebug()
{
    unsigned clearWarnings=0,samplerWarnings=0;
    for(UINT64 i=0;i<info->GetNumStoredMessages();++i) {
        SIZE_T bytes=0; info->GetMessage(i,nullptr,&bytes); std::vector<unsigned char> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        require(SUCCEEDED(info->GetMessage(i,message,&bytes)),"ordinary probe debug read retains all evidence");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"ordinary probe D3D12 error/corruption"); }
        if(message->Severity!=D3D12_MESSAGE_SEVERITY_WARNING) continue;
        const auto inside=[i](const auto& ranges) { return std::any_of(ranges.begin(),ranges.end(),[i](const auto& r){return i>=r.first&&i<r.second;}); };
        if(inside(clears)&&(message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE||
            message->ID==D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE)) ++clearWarnings;
        else if(inside(samplers)&&std::strstr(message->pDescription,
            "ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")) ++samplerWarnings;
        else { std::cerr<<message->pDescription<<std::endl; require(false,"ordinary probe new/unclassified D3D12 warning"); }
    }
    require(info->GetNumMessagesDiscardedByMessageCountLimit()==0,"ordinary probe debug evidence is never discarded");
    std::cout<<"[PASS] Ordinary default irradiance D3D12: "<<images<<" native HDR/D32 images, no new warnings/errors/corruption; bounded existing clear="
        <<clearWarnings<<", image-sampler="<<samplerWarnings<<std::endl;
}
}
int main(int argc,char** argv)
{
    simple_alpha_irradiance_test::cpuChecks();
    if(argc==2&&std::strcmp(argv[1],"--cpu-only")==0) return 0;
    require(argc==1,"ordinary default irradiance accepts only optional --cpu-only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"ordinary probe hardware debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"ordinary probe DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc);
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    require(device!=nullptr,"ordinary probe hardware D3D12 device required"); Com<ID3D12InfoQueue> queueInfo;
    require(SUCCEEDED(device.As(&queueInfo))&&SUCCEEDED(queueInfo->SetMessageCountLimit(100000)),"ordinary probe bounded unfiltered debug queue");
    simple_alpha_irradiance_test::info=queueInfo.Get(); D3D12_COMMAND_QUEUE_DESC desc={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"ordinary probe direct command queue");
    simple_alpha_irradiance_test::admission(device.Get());
    simple_alpha_irradiance_test::scaleDirectionSkin(device.Get(),queue.Get());
    simple_alpha_irradiance_test::compatibility(device.Get(),queue.Get());
    simple_alpha_irradiance_test::preservation(device.Get(),queue.Get());
    simple_alpha_irradiance_test::interpolatedNormalAndParticle(device.Get(),queue.Get());
    simple_alpha_irradiance_test::validateDebug(); return 0;
}
