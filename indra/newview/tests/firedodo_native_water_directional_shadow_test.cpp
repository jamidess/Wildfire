// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual owned native casters -> four D32 maps -> unchanged stock water PCF/direct optics.
// Reuse only existing fixture utilities; the water scalar oracle below is independent of production HLSL.
#define NOMINMAX
#include <utility>
#include <algorithm>
#include <array>
#include <memory>
#include <vector>
#include "../firedodo_native_water_renderer.h"
#include "../firedodo_native_cloud_readback.h"
#define main nativeDirectionalFixtureMain
#include "firedodo_native_directional_shadow_test.cpp"
#undef main
namespace coverage_fixture {
#define main coverageFixtureMain
#include "firedodo_water_resolved_coverage_test.cpp"
#undef main
}
using WaterCoverageFixture=coverage_fixture::Fixture;

namespace water_native_shadow_test
{
constexpr unsigned screen=WaterCoverageFixture::width,mapSide=32;
using V3=std::array<float,3>; using V2=std::array<float,2>;
using Maps=std::array<std::vector<float>,4>;
static ID3D12InfoQueue* messages=nullptr;
static std::vector<std::pair<UINT64,UINT64>> samplerRanges,clearRanges;
struct Range {
    std::vector<std::pair<UINT64,UINT64>>& ranges; UINT64 first;
    explicit Range(std::vector<std::pair<UINT64,UINT64>>& r):ranges(r),first(messages->GetNumStoredMessages()) {}
    ~Range() { ranges.emplace_back(first,messages->GetNumStoredMessages()); }
};
static float dot3(const V3& a,const V3& b) { return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; }
static V3 unit(V3 v) { const float l=std::sqrt(dot3(v,v)); for(auto& a:v) a/=l; return v; }
static float linear(float x) { return x<=.04045f?x/12.92f:std::pow((x+.055f)/1.055f,2.4f); }
static V3 wave() { return unit({192.f/255*2-1,96.f/255*2-1,1}); }
static DirectionalShadowParameters params()
{
    auto p=parameters(); p.identity={703,1,79001,1}; p.clip={8,32,96,256};
    p.sunDirection={0,0,1}; p.moonDirection={.6f,0,.8f};
    for(unsigned c=0;c<4;++c) {
        p.cascadeExtent[c]={mapSide,mapSide};
        p.eyeToShadow[c]={{.5f,0,0,.5f+.55f/mapSide,0,.5f,0,.5f,0,0,-.001f,.45f,0,0,0,1}};
    }
    return p;
}
static Casts shapes()
{
    Casts c; c[0].emplace_back(-.65f,-.125f,-.5f,.75f,.25f);
    c[1].emplace_back(-.25f,.45f,-.5f,.5f,.2f);
    c[2].emplace_back(-.875f,-.3f,.2f,.85f,.3f);
    c[3].emplace_back(.1f,.75f,-.8f,.1f,.35f);
    return c;
}
struct Bank { std::unique_ptr<DirectionalShadowRenderer> renderer; Maps expected,actual; };
static Bank makeBank(ID3D12Device* device,ID3D12CommandQueue* queue,DirectionalShadowParameters p,Casts c)
{
    if(!p.enabled) c={};
    auto packet=capture(p,c); Bank bank; bank.renderer=std::make_unique<DirectionalShadowRenderer>(); std::string diagnostic;
    auto hr=bank.renderer->create(device,packet,&diagnostic);
    if(FAILED(hr)) std::cerr<<"native map create "<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr),"water owned native map producer creation");
    for(unsigned i=0;i<4;++i) bank.expected[i]=expectedMap(c[i],bank.renderer->parameters().cascadeExtent[i]);
    c={}; packet.clear(); // No dependency on caster arrays, palette, images or snapshot lifetime.
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"water native cascade command context");
    require(SUCCEEDED(bank.renderer->record(commands.list())),"actual production four native cascade draw pass");
    std::array<CloudReadback,4> reads;
    for(unsigned i=0;i<4;++i) {
        const auto e=bank.renderer->parameters().cascadeExtent[i]; auto* r=bank.renderer->resource(i);
        transition(commands.list(),r,shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(reads[i].create(device,r,e.width,e.height))&&SUCCEEDED(reads[i].record(commands.list(),r)),"native cascade independent readback");
        transition(commands.list(),r,D3D12_RESOURCE_STATE_COPY_SOURCE,shaderRead);
    }
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"native maps retire before water records");
    for(unsigned i=0;i<4;++i) {
        require(SUCCEEDED(reads[i].copyR32f(bank.actual[i]))&&bank.actual[i].size()==bank.expected[i].size(),"read native cascade depth pixels");
        for(std::size_t pixel=0;pixel<bank.expected[i].size();++pixel)
            close(bank.actual[i][pixel],bank.expected[i][pixel],"native caster maps independent full-image geometry oracle",.000003f);
    }
    return bank;
}
static Maps readBank(ID3D12Device* device,ID3D12CommandQueue* queue,const std::array<Com<ID3D12Resource>,4>& resources,const std::array<Extent,4>& extents)
{
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"post-water immutable native-map commands");
    std::array<CloudReadback,4> reads;
    for(unsigned i=0;i<4;++i) {
        transition(commands.list(),resources[i].Get(),shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(reads[i].create(device,resources[i].Get(),extents[i].width,extents[i].height))&&
            SUCCEEDED(reads[i].record(commands.list(),resources[i].Get())),"post-water native-map bytes");
        transition(commands.list(),resources[i].Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,shaderRead);
    }
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"post-water native-map fence"); Maps result;
    for(unsigned i=0;i<4;++i) require(SUCCEEDED(reads[i].copyR32f(result[i])),"decode post-water map bytes"); return result;
}
static void configure(WaterCoverageFixture& f,const DirectionalShadowParameters& p,float depth=10,float clipDepth=.79f,
    bool imported=false,const Maps* map=nullptr,bool contact=false,bool staleDisabledMetadata=false)
{
    f.view.matrices[0].modelView[11]=-depth-.9f;
    f.view.matrices[0].modelViewProjection[10]=clipDepth/.9f;
    auto inv=identity(); inv[11]=-depth-.5f;
    auto clip=p.clip; auto matrices=p.eyeToShadow;
    if(staleDisabledMetadata) { clip={}; for(auto& m:matrices) m={}; }
    WaterShadowCheck result;
    if(imported) {
        require(map!=nullptr,"explicit imported fixture planes"); std::array<WaterShadowCascade,4> cascades;
        for(unsigned c=0;c<4;++c) {
            cascades[c].width=p.cascadeExtent[c].width; cascades[c].height=p.cascadeExtent[c].height;
            cascades[c].depth.resize((*map)[c].size());
            for(unsigned y=0;y<cascades[c].height;++y) for(unsigned x=0;x<cascades[c].width;++x)
                cascades[c].depth[y*cascades[c].width+x]=(*map)[c][(cascades[c].height-y-1)*cascades[c].width+x];
        }
        result=f.shadow.capture(703,1,std::move(cascades),matrices,clip,p.sunDirection,p.moonDirection,{mapSide,mapSide},
            p.bias,p.offset,p.sunUp,contact,p.replaceShadows,p.penumbra,identity(),inv);
    } else result=f.shadow.captureParameters(703,1,p.cascadeExtent,matrices,clip,p.sunDirection,p.moonDirection,{mapSide,mapSide},
        p.bias,p.offset,p.sunUp,contact,p.replaceShadows,p.penumbra,identity(),inv);
    require(result==WaterShadowCheck::Ready&&f.shadow.hasDepth()==imported,"water owned parameter-only or exclusive imported-depth packet");
}
static WaterSnapshot recapture(const WaterSnapshot& original,WaterParameters p,Id frame=703)
{
    WaterDrawSource s; s.resource=original.draws()[0].resource; s.revision=original.draws()[0].revision;
    s.vertices=original.vertices().data(); s.vertexCount=original.vertices().size(); s.indices=original.indices().data(); s.indexCount=original.indices().size();
    auto id=original.identity(); id.frame=frame; WaterSnapshot result;
    require(result.capture(id,&s,1,original.normalTextures().data(),original.normalTextures().size(),p)==WaterCheck::Ready,"owned water parameter/frame recapture"); return result;
}
struct Output { std::array<std::vector<float>,3> mrt; std::array<std::vector<float>,5> terms; std::vector<float> depth; };
static HRESULT createWater(WaterRenderer& renderer,ID3D12Device* device,ID3D12CommandQueue* queue,const WaterCoverageFixture& f,
    const WaterSceneInputSnapshot& input,const DirectionalShadowRenderer* maps,bool terms=true,bool contact=false,
    WaterColorOutput color=WaterColorOutput::DiagnosticFade)
{
    std::string diagnostic; HRESULT hr;
    // These are unchanged normal-map/probe/scene sampler creations. The new native-map producer is outside this range.
    { Range scope(samplerRanges); hr=renderer.create(device,queue,f.config,f.source,&diagnostic,&input,true,
        &f.lighting,&f.probe,&f.local,&f.volume,true,&f.irradiance,&f.shadow,contact,terms,color,maps); }
    if(FAILED(hr)&&hr!=E_INVALIDARG) std::cerr<<"water native create "<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    return hr;
}
static Output finish(WaterRenderer& renderer,ID3D12Device* device,const WaterCoverageFixture& f,bool terms=true,bool stages=false,bool staleRetry=false)
{
    if(staleRetry) {
        auto stale=recapture(f.source,f.source.parameters(),704);
        require(renderer.record(stale,f.view)==E_INVALIDARG,"water rejects later frame retaining exact resource/revision before commands; same-frame retry");
    }
    HRESULT hr;
    // Only unchanged private WaterTargets/WaterTermTargets clear calls can emit baseline clear-value warnings.
    { Range scope(clearRanges); hr=renderer.record(f.source,f.view,false,false,false,false,false,false,false,stages); }
    require(SUCCEEDED(hr),"actual water native-map record and valid retry");
    std::array<CloudReadback,3> colors; std::array<CloudReadback,5> termReads; CloudReadback depth;
    for(unsigned i=0;i<3;++i) require(SUCCEEDED(colors[i].create(device,renderer.output(i),screen,screen))&&
        SUCCEEDED(colors[i].record(renderer.readbackCommands(),renderer.output(i))),"water native shadow MRT readback");
    if(terms) for(unsigned i=0;i<5;++i) require(SUCCEEDED(termReads[i].create(device,renderer.termOutput(i),screen,screen))&&
        SUCCEEDED(termReads[i].record(renderer.readbackCommands(),renderer.termOutput(i))),"water production term readback");
    require(SUCCEEDED(depth.create(device,renderer.depthOutput(),screen,screen))&&
        SUCCEEDED(depth.record(renderer.readbackCommands(),renderer.depthOutput())),"water native shadow D32 readback");
    require(SUCCEEDED(renderer.submit())&&SUCCEEDED(renderer.wait(30000)),"water native-map consumer fence"); Output o;
    for(unsigned i=0;i<3;++i) require(SUCCEEDED(colors[i].copyRgba32f(o.mrt[i])),"decode water native shadow MRT pixels");
    if(terms) for(unsigned i=0;i<5;++i) require(SUCCEEDED(termReads[i].copyRgba32f(o.terms[i])),"decode production water terms");
    require(SUCCEEDED(depth.copyR32f(o.depth)),"decode production water depth"); return o;
}
static Output renderWater(ID3D12Device* device,ID3D12CommandQueue* queue,const WaterCoverageFixture& f,
    const DirectionalShadowRenderer* maps,bool stages=false,float fade=1,bool contact=false,bool resolved=false)
{
    const auto input=f.scene(fade); WaterRenderer r;
    require(SUCCEEDED(createWater(r,device,queue,f,input,maps,!resolved,contact,
        resolved?WaterColorOutput::ResolvedCoverage:WaterColorOutput::DiagnosticFade)),"water native shadow consumer preflight");
    require(r.nativeDirectionalShadows()==(maps!=nullptr)&&r.shadowDepthUploadCount()==(maps?0u:4u),
        "native water owns four SRVs with zero depth-image uploads; imported path retains four uploads");
    return finish(r,device,f,!resolved,stages);
}
static V4 eye(unsigned x,unsigned y,float depth) { return {{(float(x)+.5f)*2/screen-1,1-(float(y)+.5f)*2/screen,-depth,1}}; }
static V2 jitter(unsigned x,unsigned y,float clipDepth) {
    const float denominator=2*clipDepth-1+.2f;
    return {{(((float(x)+.5f)*2/screen-1)/denominator)*.5f+.5f,
        ((1-(float(y)+.5f)*2/screen)/denominator)*.5f+.5f}};
}
// Independent stock water 5-tap/16-tap PCF. No production receiver function or HLSL source is called here.
static float waterPcf(const DirectionalShadowParameters& p,unsigned c,const Maps& maps,V4 position,const V3& normal,
    V2 uv,float scale,bool wrongY=false,bool noRefClamp=false)
{
    auto stc=column(p.eyeToShadow[c],position); for(unsigned k=0;k<3;++k) stc[k]/=stc[3]; stc[2]+=p.bias;
    const auto extent=p.cascadeExtent[c];
    const auto sample=[&](float u,float v,float z) {
        if(!wrongY) v=1-v;
        if(noRefClamp&&(z>1||z<0)) return z>1?0.f:1.f;
        return compareSample(maps[c],extent,u,v,z);
    };
    if(!p.replaceShadows) {
        stc[0]=std::floor(stc[0]*mapSide+fract(uv[1]*mapSide))/mapSide;
        float sum=sample(stc[0],stc[1],stc[2])*4;
        const std::array<V2,4> taps{{{{1.5f,.5f}},{{.5f,-1.5f}},{{-1.5f,-.5f}},{{-.5f,1.5f}}}};
        for(const auto& t:taps) sum+=sample(stc[0]+t[0]/mapSide,stc[1]+t[1]/mapSide,stc[2]);
        return std::clamp(sum*.125f,0.f,1.f);
    }
    static constexpr std::array<V2,16> disk{{
        {{-.94201624f,-.39906216f}},{{.94558609f,-.76890725f}},{{-.094184101f,-.92938870f}},{{.34495938f,.29387760f}},
        {{-.91588581f,.45771432f}},{{-.81544232f,-.87912464f}},{{-.38277543f,.27676845f}},{{.97484398f,.75648379f}},
        {{.44323325f,-.97511554f}},{{.53742981f,-.47373420f}},{{-.26496911f,-.41893023f}},{{.79197514f,.19090188f}},
        {{-.24188840f,.99706507f}},{{-.81409955f,.91437590f}},{{.19984126f,.78641367f}},{{.14383161f,-.14100790f}}}};
    const V3 light=unit(p.sunUp?p.sunDirection:p.moonDirection);
    const float nl=std::max(dot3(normal,light),.001f),slope=std::sqrt(std::max(1-nl*nl,0.f))/nl;
    const float z=stc[2]-std::clamp(slope,0.f,2.5f)*(.75f/mapSide);
    const float angle=fract(52.9829189f*fract(uv[0]*screen*.06711056f+uv[1]*screen*.00583715f))*6.2831853f;
    const float radius=1.25f*std::clamp(p.penumbra,.2f,2.5f)*scale/mapSide; float sum=0;
    for(const auto& d:disk) {
        const float dx=d[0]*std::cos(angle)-d[1]*std::sin(angle),dy=d[0]*std::sin(angle)+d[1]*std::cos(angle);
        sum+=sample(stc[0]+dx*radius,stc[1]+dy*radius,z);
    }
    return sum/16;
}
static float waterVisibility(const DirectionalShadowParameters& p,const Maps& maps,V4 position,V2 uv,bool wrongY=false,bool noRefClamp=false)
{
    if(!p.enabled) return 1;
    const auto normal=wave(),light=unit(p.sunUp?p.sunDirection:p.moonDirection); const float nl=std::max(0.f,dot3(normal,light));
    const float originalZ=position[2]; for(unsigned k=0;k<3;++k) position[k]+=light[k]*(1-nl)*p.offset*2;
    if(position[2]<=-p.clip[3]) return 1;
    float sum=0,weight=0;
    for(unsigned c=0;c<4;++c) {
        if(c==0&&position[2]<=-1.25f*p.clip[0]) continue;
        if(c==3&&position[2]>=-.75f*p.clip[2]) continue;
        if(c>0&&c<3&&(position[2]>=-.75f*p.clip[c-1]||position[2]<=-1.25f*p.clip[c])) continue;
        float w=1;
        if(c<3) w-=std::max(-.75f*p.clip[c]-position[2],0.f)/(.5f*p.clip[c]);
        if(c>0) w-=std::max(position[2]+1.25f*p.clip[c-1],0.f)/(.5f*p.clip[c-1]);
        sum+=waterPcf(p,c,maps,position,normal,uv,c==0?1:(c==1?.85f:(c==2?.65f:.45f)),wrongY,noRefClamp)*w;
        weight+=w;
        if(c==3) sum+=std::max((originalZ+p.clip[2])/(p.clip[2]-p.clip[3])*2-1,0.f);
    }
    return sum/std::max(weight,1e-6f); // Literal stock water has no final clamp, including its far fade.
}
static V3 directOracle(const WaterCoverageFixture& f,V4 position)
{
    const auto& p=f.source.parameters(); const auto& lighting=f.lighting.lighting();
    const auto n=wave(),light=unit(lighting.lightDirection); V3 view{{-position[0],-position[1],-position[2]}}; view=unit(view);
    V3 half{{view[0]+light[0],view[1]+light[1],view[2]+light[2]}}; half=unit(half);
    if(p.productionLighting) {
        V3 directN=n; const float distance=std::sqrt(position[0]*position[0]+position[1]*position[1]+position[2]*position[2]);
        const float vdu=std::clamp(2*view[2],0.f,1.f);
        directN[2]+=std::max(distance,32.f)/32*(1-vdu); directN=unit(directN);
        const auto directLight=unit(p.lightDirection);
        half=unit({view[0]+directLight[0],view[1]+directLight[1],view[2]+directLight[2]});
        const double nl=std::clamp(double(dot3(directN,directLight)),.001,1.0),nv=std::clamp(double(std::abs(dot3(directN,view))),.001,1.0);
        const double nh=std::clamp(double(dot3(directN,half)),0.0,1.0),vh=std::clamp(double(dot3(view,half)),0.0,1.0);
        const double rough=std::max(double(p.blurMultiplier),8.0/255.0),a2=std::pow(rough,4);
        const double gl=2*nl/(nl+std::sqrt(a2+(1-a2)*nl*nl)),gv=2*nv/(nv+std::sqrt(a2+(1-a2)*nv*nv));
        const double distribution=a2/(3.141592653589793*std::pow(nh*nh*(a2-1)+1,2));
        V3 result{},spec{}; for(unsigned k=0;k<3;++k) spec[k]=linear(p.specular[k]);
        const float reflectance90=std::clamp(*std::max_element(spec.begin(),spec.end())*25,0.f,1.f);
        // Independent stock atmosphere and GGX: only direct is shadowed;
        // classic conversion differs from the older diagnostic lighting branch.
        V3 relative{{position[0],position[1],position[2]}};
        if(std::abs(relative[1])>lighting.maxY) { const float s=lighting.maxY/relative[1]; for(auto& v:relative) v*=s; }
        const float distanceRelative=std::sqrt(dot3(relative,relative));
        for(unsigned k=0;k<3;++k) {
            float sun=lighting.sunlight[k]*std::exp(-(lighting.blueDensity[k]+lighting.hazeDensity*.25f)*
                lighting.densityMultiplier*lighting.maxY/std::max(1e-6f,lighting.lightNorm[1]));
            if(lighting.classicMode<1) sun=linear(sun);
            const float atten=std::exp(-std::max(lighting.blueDensity[k]+lighting.hazeDensity,1e-6f)*distanceRelative*
                lighting.densityMultiplier*f.lighting.productionAtmosphere().distanceMultiplier);
            const double fresnel=spec[k]+(reflectance90-spec[k])*std::pow(1-vh,5);
            result[k]=float(std::clamp(fresnel*gl*gv*distribution/(4*nv),0.0,10.0))*sun*lighting.skySunlightScale*atten;
        }
        return result;
    }
    const float nl=std::clamp(dot3(n,light),0.f,1.f),rough=std::clamp(p.blurMultiplier,0.f,1.f);
    const float lobe=std::pow(std::clamp(dot3(n,half),0.f,1.f),128-120*rough),highlight=(.0203f+.9797f*lobe)*nl;
    V3 direct{};
    for(unsigned k=0;k<3;++k) {
        float sun=lighting.sunlight[k]*std::exp(-(lighting.blueDensity[k]+lighting.hazeDensity*.25f)*
            (lighting.densityMultiplier*lighting.maxY)/std::max(1e-6f,lighting.lightNorm[1]));
        if(lighting.classicMode>.5f) sun=linear(sun)*1.35f;
        direct[k]=std::max(0.f,p.specular[k])*sun*lighting.skySunlightScale*highlight*lighting.preExposure;
    }
    return direct;
}
static void check(const Output& o,const WaterCoverageFixture& f,const DirectionalShadowParameters& p,const Maps& maps,
    float depth=10,float clipDepth=.79f,float fade=1)
{
    const auto scene=f.scene(fade);
    unsigned shadowed=0,lit=0;
    for(unsigned y=0;y<screen;++y) for(unsigned x=0;x<screen;++x) {
        const auto pixel=y*screen+x,base=pixel*4; const bool covered=x>=2&&x<14&&y>=2&&y<14;
        close(o.depth[pixel],covered?clipDepth:1.f,"water shadow depth footprint unchanged",.0000002f);
        if(!covered) { for(unsigned k=0;k<4;++k) close(o.mrt[0][base+k],0,"outside water geometry clear",0); continue; }
        const auto position=eye(x,y,depth); const auto uv=jitter(x,y,clipDepth);
        const float visibility=waterVisibility(p,maps,position,uv); const auto direct=directOracle(f,position);
        if(std::abs(o.terms[3][base+3]-visibility)>.007f) std::cerr<<"water case depth="<<depth<<" clip="<<clipDepth<<" poisson="<<p.replaceShadows<<" xy="<<x<<","<<y<<" uv="<<uv[0]<<","<<uv[1]<<" eye="<<position[0]<<","<<position[1]<<","<<position[2]<<std::endl;
        const V2 opticalUv{{std::clamp(uv[0],0.f,.999f),std::clamp(uv[1],0.f,.999f)}};
        const auto sampleX=std::min(scene.width()-1,static_cast<unsigned>(opticalUv[0]*scene.width()));
        const auto sampleY=std::min(scene.height()-1,static_cast<unsigned>(opticalUv[1]*scene.height()));
        const auto samplePixel=sampleY*scene.width()+sampleX;
        const auto scenePosition=column(f.shadow.inverseProjection(),
            V4{{opticalUv[0]*2-1,opticalUv[1]*2-1,scene.depth()[samplePixel]*2-1,1}});
        const float sceneZ=scenePosition[2]/scenePosition[3];
        const float shorelineFade=f.source.parameters().shorelineFade?
            std::clamp((position[2]-sceneZ)/10.f,0.f,1.f):1.f;
        const float effectiveFade=std::min(1.f,shorelineFade*scene.exclusion()[samplePixel]*60.f);
        // Stock optical RGB uses only the mask when SHORELINE_FADE is absent.
        // A foreground optical reference does not determine raster alpha;
        // this legacy diagnostic retains its separate .005 depth policy.
        const float diagnosticAlpha=position[2]<sceneZ-.005f?0.f:effectiveFade;
        close(o.terms[0][base+3],effectiveFade,"water independent foreground/shoreline fade",.000001f);
        close(o.terms[3][base+3],visibility,"water native visibility independent stock cascade/filter/Y/ref-clamp oracle",.007f);
        if(visibility<.25f) ++shadowed; if(visibility>.95f) ++lit;
        for(unsigned k=0;k<3;++k) {
            const float directTolerance=f.source.parameters().productionLighting?
                std::max(1e-9f,std::abs(direct[k])*.0008f):.00002f;
            close(o.terms[3][base+k],direct[k],"independent unshadowed stock water atmospheric direct oracle",directTolerance);
            close(o.terms[1][base+k],direct[k]*visibility,"only direct water lighting receives native directional shadows",
                directTolerance+std::abs(direct[k])*.007f);
            const float refracted=o.terms[0][base+k],reflection=o.terms[2][base+k],fresnel=o.terms[1][base+3];
            const float expected=std::clamp(refracted*(1-effectiveFade)+effectiveFade*(refracted*(1-fresnel)+reflection+direct[k]*visibility),0.f,1.f);
            close(o.mrt[0][base+k],expected,"production water final color reconstructs independent shadowed direct plus unchanged optics",.000035f);
        }
        close(o.mrt[0][base+3],diagnosticAlpha,"water native shadows preserve original shoreline/exclusion alpha",.000001f);
    }
    const bool hasCaster=std::any_of(maps[1].begin(),maps[1].end(),[](float d){return d<1;});
    if(depth==10&&p.enabled&&hasCaster&&p.bias==0) require(shadowed>0&&lit>0,"water fixture includes actual shadowed and fully lit pixels");
}
static void invariant(const Output& a,const Output& b,float fade=1,float minimumDelta=.0002f)
{
    require(a.depth==b.depth&&a.mrt[2]==b.mrt[2]&&a.terms[0]==b.terms[0]&&a.terms[2]==b.terms[2]&&a.terms[4]==b.terms[4],
        "native shadow input leaves water depth/encoded normal/refraction/reflection/direct-normal terms bit-identical");
    float delta=0;
    for(std::size_t i=0;i<a.depth.size();++i) {
        const auto at=i*4; require(a.mrt[0][at+3]==b.mrt[0][at+3],"native shadow input leaves water coverage alpha bit-identical");
        for(unsigned k:{0u,1u,3u}) require(a.mrt[1][at+k]==b.mrt[1][at+k],"native shadow input leaves depth/exclusion/specular alpha channels identical");
        for(unsigned k=0;k<3;++k) { require(a.terms[3][at+k]==b.terms[3][at+k],"unshadowed direct factors independent of native shadows");
            delta=std::max(delta,std::abs(a.mrt[0][at+k]-b.mrt[0][at+k])); }
        const float firstMax=std::max({a.terms[1][at],a.terms[1][at+1],a.terms[1][at+2]});
        const float secondMax=std::max({b.terms[1][at],b.terms[1][at+1],b.terms[1][at+2]});
        close(a.mrt[1][at+2]-b.mrt[1][at+2],firstMax-secondMax,"specular diagnostic B changes by direct-light maximum only",.000002f);
    }
    if(fade>0) {
        if(delta<=minimumDelta) std::cerr<<"water direct RGB control delta="<<delta<<" minimum="<<minimumDelta<<std::endl;
        require(delta>minimumDelta,"native caster maps produce a decisive change in actual water color");
    }
}
static void basicAndOwnership(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto p=params(); auto bank=makeBank(device,queue,p,shapes()); auto empty=makeBank(device,queue,p,{});
    WaterCoverageFixture f; configure(f,p); const auto input=f.scene(1); WaterRenderer retained;
    require(SUCCEEDED(createWater(retained,device,queue,f,input,bank.renderer.get())),"water creates retained native maps");
    require(retained.nativeDirectionalShadows()&&retained.shadowDepthUploadCount()==0,"no captured or re-uploaded GL shadow depth on native water route");
    std::array<Com<ID3D12Resource>,4> resources; for(unsigned c=0;c<4;++c) resources[c]=bank.renderer->resource(c);
    const auto original=bank.actual; bank.renderer.reset();
    auto actual=finish(retained,device,f,true,false,true); check(actual,f,p,bank.expected);
    const auto neutral=renderWater(device,queue,f,empty.renderer.get()); check(neutral,f,p,empty.expected); invariant(actual,neutral);
    require(readBank(device,queue,resources,p.cascadeExtent)==original,"water receiver preserves every native cascade depth bit and read-only state after producer destruction");
    {
        auto soleOwner=makeBank(device,queue,p,shapes()); WaterRenderer onlyConsumer;
        require(SUCCEEDED(createWater(onlyConsumer,device,queue,f,input,soleOwner.renderer.get())),"water sole retained map ownership creation");
        soleOwner.renderer.reset(); // Deliberately no test-side ComPtrs to these four resources.
        const auto owned=finish(onlyConsumer,device,f);
        require(owned.mrt==actual.mrt&&owned.terms==actual.terms&&owned.depth==actual.depth,
            "water sole map references survive complete producer destruction before native consumer records");
    }
    configure(f,p,10,.79f,true,&bank.expected); const auto imported=renderWater(device,queue,f,nullptr);
    require(imported.depth==actual.depth&&imported.mrt[2]==actual.mrt[2],"old imported-depth route raster/depth unchanged");
    for(unsigned target=0;target<3;++target) for(std::size_t i=0;i<actual.mrt[target].size();++i)
        close(imported.mrt[target][i],actual.mrt[target][i],"legacy GL-row depth fixture vs native owned map final water parity",.00001f);
    for(unsigned term=0;term<5;++term) for(std::size_t i=0;i<actual.terms[term].size();++i)
        close(imported.terms[term][i],actual.terms[term][i],"legacy imported PCF/optics path preserved",.00001f);
    std::cout<<"[PASS] Actual native casters -> four D32 maps -> water PCF/direct/final RGB; zero shadow uploads, retained producer lifetime, immutable maps, stale-frame rejection/retry; imported-depth parity"<<std::endl;
}
static void cascadesAndFiltering(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    unsigned cases=0; float yControl=0,screenControl=0,materialControl=0;
    for(bool poisson:{false,true}) {
        auto p=params(); p.replaceShadows=poisson; p.penumbra=1.6f; p.offset=.13f; p.sunUp=!poisson;
        auto bank=makeBank(device,queue,p,shapes());
        for(float depth:{4.f,8.f,10.f,24.f,32.f,80.f,96.f,160.f,250.f,260.f}) {
            WaterCoverageFixture f; configure(f,p,depth,.79f); auto actual=renderWater(device,queue,f,bank.renderer.get());
            check(actual,f,p,bank.expected,depth,.79f); ++cases;
            for(unsigned y=2;y<14;++y) for(unsigned x=2;x<14;++x) {
                const auto pos=eye(x,y,depth); const auto uv=jitter(x,y,.79f); const float correct=waterVisibility(p,bank.expected,pos,uv);
                yControl=std::max(yControl,std::abs(correct-waterVisibility(p,bank.expected,pos,uv,true)));
                screenControl=std::max(screenControl,std::abs(correct-waterVisibility(p,bank.expected,pos,{{(x+.5f)/screen,1-(y+.5f)/screen}})));
                materialControl=std::max(materialControl,std::abs(correct-waterVisibility(p,bank.expected,pos,{{.17f,.83f}})));
            }
        }
    }
    std::cout<<"[CONTROL] Water wrong Y/screen/material jitter deltas="<<yControl<<"/"<<screenControl<<"/"<<materialControl<<std::endl;
    require(yControl>.2f&&screenControl>.05f&&materialControl>.05f,"native water Y-flip/literal GLclipz+.2 jitter decisive negative controls");
    std::cout<<"[PASS] Independent stock water 5/16-tap filtering, sun/moon, four cascades/transitions/far fade, receiver offset and Poisson penumbra; full-image cases="<<cases<<std::endl;
}
static void independentTermsAndClamp(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto p=params(); auto bank=makeBank(device,queue,p,shapes()); auto empty=makeBank(device,queue,p,{});
    for(float fade:{0.f,.25f,.5f,1.f}) {
        WaterCoverageFixture f; configure(f,p); const auto a=renderWater(device,queue,f,bank.renderer.get(),false,fade);
        const auto b=renderWater(device,queue,f,empty.renderer.get(),false,fade); check(a,f,p,bank.expected,10,.79f,fade); invariant(a,b,fade);
        if(fade==0) require(a.mrt[0]==b.mrt[0],"zero-fade final RGB/alpha unchanged by direct shadows; diagnostic direct strength remains informative");
    }
    WaterCoverageFixture classic; auto light=classic.lighting.lighting(); light.classicMode=1;
    const auto classicPolicy=classic.lighting.policy();
    require(classic.lighting.capture(703,1,light,classicPolicy)==WaterLightingCheck::Ready,"classic water atmosphere");
    configure(classic,p); check(renderWater(device,queue,classic,bank.renderer.get()),classic,p,bank.expected);
    // Contact depth stays the same. Identity projection reconstructs sceneZ=0,
    // separated from waterZ=-10, so independent ray test has exactly no occluder.
    configure(classic,p,10,.79f,false,nullptr,true);
    const auto noContact=renderWater(device,queue,classic,bank.renderer.get());
    const auto contact=renderWater(device,queue,classic,bank.renderer.get(),false,1,true);
    require(noContact.mrt==contact.mrt&&noContact.terms==contact.terms&&noContact.depth==contact.depth,"contact depth ray negative control neutral and native directional composition unchanged");
    configure(classic,p); const auto resolved=renderWater(device,queue,classic,bank.renderer.get(),false,1,false,true);
    const auto diagnostic=renderWater(device,queue,classic,bank.renderer.get());
    require(resolved.depth==diagnostic.depth&&resolved.mrt[1]==diagnostic.mrt[1]&&resolved.mrt[2]==diagnostic.mrt[2],"actual resolved coverage preserves water MRT/depth with native maps");
    for(std::size_t i=0;i<resolved.depth.size();++i) for(unsigned k=0;k<3;++k)
        close(resolved.mrt[0][i*4+k],diagnostic.mrt[0][i*4+k],"resolved coverage keeps actual shadowed water RGB",0);
    float refNegative=0;
    for(float bias:{-2.f,2.f}) {
        auto q=p; q.bias=bias; auto control=makeBank(device,queue,q,shapes()); WaterCoverageFixture f; configure(f,q);
        const auto actual=renderWater(device,queue,f,control.renderer.get()); check(actual,f,q,control.expected);
        for(unsigned y=2;y<14;++y) for(unsigned x=2;x<14;++x) {
            const auto pos=eye(x,y,10); const auto uv=jitter(x,y,.9f);
            refNegative=std::max(refNegative,std::abs(waterVisibility(q,control.expected,pos,uv)-waterVisibility(q,control.expected,pos,uv,false,true)));
        }
    }
    require(refNegative>.5f,"D32 comparison reference saturation decisive D24-parity control");
    unsigned productionCases=0;
    for(float mode:{0.f,1.f}) for(float rough:{.02f,.42f,.8f}) {
        WaterCoverageFixture f; auto settings=f.source.parameters(); settings.productionLighting=true;
        settings.lightDirection={0,0,1}; settings.blurMultiplier=rough;
        f.source=recapture(f.source,settings); auto illumination=f.lighting.lighting(); illumination.classicMode=mode;
        illumination.blueDensity={.025f,.04f,.055f}; illumination.hazeDensity=.01f; illumination.densityMultiplier=.02f;
        illumination.maxY=80; WaterAtmosphereParameters atmosphere; atmosphere.distanceMultiplier=.5f;
        const auto policy=f.lighting.policy();
        require(f.lighting.capture(703,1,illumination,policy,nullptr,&atmosphere)==WaterLightingCheck::Ready,
            "actual production water atmosphere/direct GGX fixture");
        configure(f,p); const auto a=renderWater(device,queue,f,bank.renderer.get()); const auto b=renderWater(device,queue,f,empty.renderer.get());
        check(a,f,p,bank.expected); invariant(a,b,1,rough<.1f?1e-7f:.0002f); ++productionCases;
    }
    std::cout<<"[PASS] Native water direct-only shadows: refraction/probe/ambient terms, normal, exclusion, alpha and D32 unchanged; fade0/.25/.5/1, classic, contact-negative, resolved coverage; clamped D24 reference negative delta="<<refNegative<<std::endl;
    std::cout<<"[PASS] Actual production water metallic GGX/Smith/Schlick with atmospheric attenuation, classic/linear sunlight and roughness floor; independent full-image direct/receiver/final oracle cases="<<productionCases<<std::endl;
}
static void admissionDisabled(ID3D12Device* device,ID3D12CommandQueue* queue,ID3D12Device* foreign)
{
    auto p=params(); auto bank=makeBank(device,queue,p,shapes()); WaterCoverageFixture f; configure(f,p); const auto input=f.scene(1);
    WaterRenderer retry; DirectionalShadowRenderer missing,unrecorded;
    auto packet=capture(p,shapes()); std::string diagnostic;
    require(SUCCEEDED(unrecorded.create(device,packet,&diagnostic)),"unrecorded native shadow negative owner");
    require(createWater(retry,device,queue,f,input,nullptr)==E_INVALIDARG&&
        createWater(retry,device,queue,f,input,&missing)==E_INVALIDARG&&
        createWater(retry,device,queue,f,input,&unrecorded)==E_INVALIDARG,"water rejects missing/unrecorded parameter-only maps without poisoning retry");
    auto wrong=p; wrong.identity.frame=704; auto wrongBank=makeBank(device,queue,wrong,shapes());
    require(createWater(retry,device,queue,f,input,wrongBank.renderer.get())==E_INVALIDARG,"water rejects foreign frame native generation");
    wrong=p; for(auto& e:wrong.cascadeExtent) e={16,16}; auto extentBank=makeBank(device,queue,wrong,shapes());
    require(createWater(retry,device,queue,f,input,extentBank.renderer.get())==E_INVALIDARG,"water rejects native generation extent mismatch");
    wrong=p; wrong.eyeToShadow[1][3]+=.1f; auto matrixBank=makeBank(device,queue,wrong,shapes());
    require(createWater(retry,device,queue,f,input,matrixBank.renderer.get())==E_INVALIDARG,"water rejects wrong cascade transform paired with maps");
    wrong=p; wrong.clip[1]=40; auto clipBank=makeBank(device,queue,wrong,shapes());
    require(createWater(retry,device,queue,f,input,clipBank.renderer.get())==E_INVALIDARG,"water rejects wrong native clip planes");
    WaterCoverageFixture imported; configure(imported,p,10,.79f,true,&bank.expected);
    require(createWater(retry,device,queue,imported,input,bank.renderer.get())==E_INVALIDARG,"exclusive native maps reject double imported-depth source");
    Com<ID3D12CommandQueue> foreignQueue; D3D12_COMMAND_QUEUE_DESC desc={};
    require(SUCCEEDED(foreign->CreateCommandQueue(&desc,IID_PPV_ARGS(&foreignQueue))),"foreign device map producer queue");
    auto foreignBank=makeBank(foreign,foreignQueue.Get(),p,{});
    require(createWater(retry,device,queue,f,input,foreignBank.renderer.get())==E_INVALIDARG,"water rejects actually foreign device retained map generation");
    require(SUCCEEDED(createWater(retry,device,queue,f,input,bank.renderer.get())),"all invalid native-map admissions preserve exact valid retry");
    check(finish(retry,device,f),f,p,bank.expected);
    WaterShadowTextureSet set; require(SUCCEEDED(set.create(device,f.shadow,bank.renderer.get()))&&set.shadowDepthUploadCount()==0,"owned native shadow resource bank");
    for(unsigned c=0;c<4;++c) require(set.texture(c)==bank.renderer->resource(c)&&set.aliases(bank.renderer->resource(c)),"exact native map identity and alias guard");
    require(!set.aliases(nullptr),"no false null shadow alias");
    auto disabled=p; disabled.enabled=false; disabled.cascadeExtent={}; auto off=makeBank(device,queue,disabled,{});
    for(unsigned c=0;c<4;++c) require(off.renderer->parameters().cascadeExtent[c].width==1&&
        off.renderer->parameters().cascadeExtent[c].height==1&&off.renderer->resource(c)->GetDesc().Width==1&&
        off.renderer->resource(c)->GetDesc().Height==1,"disabled native producer actually owns neutral1x1 maps");
    // Actual stock disabled metadata can retain the original configured1024 map allocation but all-zero transforms/clip.
    auto configured=disabled; for(auto& e:configured.cascadeExtent) e={1024,1024};
    WaterCoverageFixture disabledWater; configure(disabledWater,configured,10,.79f,false,nullptr,false,true);
    const auto neutral=renderWater(device,queue,disabledWater,off.renderer.get());
    auto empty=makeBank(device,queue,p,{}); WaterCoverageFixture enabledWater; configure(enabledWater,p);
    const auto enabledEmpty=renderWater(device,queue,enabledWater,empty.renderer.get());
    require(neutral.mrt==enabledEmpty.mrt&&neutral.terms==enabledEmpty.terms&&neutral.depth==enabledEmpty.depth,
        "disabled native1x1 generation with stale1024 extent/zero matrices/clip exactly equals unshadowed water");
    configure(enabledWater,p,10,.79f,true,&empty.expected);
    const auto omitted=renderWater(device,queue,enabledWater,nullptr);
    require(omitted.mrt==neutral.mrt&&omitted.terms==neutral.terms&&omitted.depth==neutral.depth,"disabled native maps match omitted pointer plus unchanged neutral imported baseline");
    std::cout<<"[PASS] Native water admission: missing/unrecorded/device/frame/extents/transform/clip/double-source rejection with exact retry; map identities/aliases; disabled1x1 neutral despite configured1024 and zero clip/transforms"<<std::endl;
}
}

int main()
{
    using namespace water_native_shadow_test;
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"water native shadows hardware debug"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"water native shadow DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc);
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    require(device!=nullptr,"hardware adapter required"); Com<ID3D12InfoQueue> queueMessages;
    require(SUCCEEDED(device.As(&queueMessages)),"water directional D3D12 debug info queue"); messages=queueMessages.Get();
    require(SUCCEEDED(messages->SetMessageCountLimit(100000)),"water debug bounded storage");
    Com<ID3D12CommandQueue> queue; D3D12_COMMAND_QUEUE_DESC desc={};
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"water native shadow direct queue");
    Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign;
    require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign)))&&foreign.Get()!=device.Get(),"actual foreign native device admission");
    basicAndOwnership(device.Get(),queue.Get()); cascadesAndFiltering(device.Get(),queue.Get());
    independentTermsAndClamp(device.Get(),queue.Get()); admissionDisabled(device.Get(),queue.Get(),foreign.Get());
    unsigned baselineClears=0,baselineSamplers=0;
    // Exact existing WaterResourceSet::create calls: two point normal samplers,
    // one linear probe sampler(s2), three point scene samplers(s4..6). The
    // comparison sampler(s3) is LEQUAL and must generate no such warning.
    constexpr const char* pointWarning="ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.";
    constexpr const char* linearWarning="ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_LINEAR is not a comparison filter.";
    // This runtime diagnostic(1361) postdates the installed22621 enum header.
    constexpr auto ignoredNoncomparison=static_cast<D3D12_MESSAGE_ID>(1361);
    std::vector<std::array<unsigned,2>> samplerCensus(samplerRanges.size());
    const auto inside=[](UINT64 i,const auto& ranges) { return std::any_of(ranges.begin(),ranges.end(),[i](const auto& range){return i>=range.first&&i<range.second;}); };
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i) {
        SIZE_T bytes=0; messages->GetMessage(i,nullptr,&bytes); std::vector<unsigned char> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data()); require(SUCCEEDED(messages->GetMessage(i,message,&bytes)),"read water D3D12 debug message");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"water native shadow debug error/corruption"); }
        if(message->Severity==D3D12_MESSAGE_SEVERITY_WARNING) {
            if(inside(i,clearRanges)&&((message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE&&std::strstr(message->pDescription,"ClearRenderTargetView"))||
                (message->ID==D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE&&std::strstr(message->pDescription,"ClearDepthStencilView")))) ++baselineClears;
            else if(message->ID==ignoredNoncomparison&&inside(i,samplerRanges)&&
                (std::strstr(message->pDescription,pointWarning)||std::strstr(message->pDescription,linearWarning))) {
                ++baselineSamplers;
                for(std::size_t r=0;r<samplerRanges.size();++r) if(i>=samplerRanges[r].first&&i<samplerRanges[r].second)
                    ++samplerCensus[r][std::strstr(message->pDescription,linearWarning)?1:0];
            }
            else { std::cerr<<"message="<<unsigned(message->ID)<<" "<<message->pDescription<<std::endl; require(false,"water native shadow new/unclassified warning"); }
        }
    }
    for(const auto& census:samplerCensus) require((census[0]==0&&census[1]==0)||(census[0]==5&&census[1]==1),
        "bounded baseline water sampler census exactly five point/one linear or preflight zero, no new sampler warning hidden");
    require(messages->GetNumMessagesDiscardedByMessageCountLimit()==0,"no water native shadow diagnostics discarded");
    std::cout<<"[PASS] Water native directional D3D12 debug: new/unclassified warnings=0, errors/corruption=0, discarded=0; bounded unchanged water clear warnings="<<baselineClears<<", sampler warnings="<<baselineSamplers<<std::endl;
    return 0;
}
