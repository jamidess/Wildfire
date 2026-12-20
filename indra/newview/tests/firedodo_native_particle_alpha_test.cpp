// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Native target/readback boilerplate is shared with the legacy-alpha suite.
// Particle expectations independently transcribe the stock alphaF.glsl
// particle branch and its classic/modern, local-light and fog expressions.
#pragma push_macro("main")
#undef main
#define main firedodo_particle_legacy_harness_main
#pragma warning(push)
#pragma warning(disable:4716)
#include "firedodo_native_legacy_alpha_test.cpp"
#pragma warning(pop)
#undef main
#pragma pop_macro("main")
#include "../firedodo_native_pbr_alpha_scene.h"
#include <limits>

namespace particle_alpha_test
{
using V3=std::array<double,3>;
using UV=std::array<double,2>;
double bound(double v,double lo=0,double hi=1) { return std::max(lo,std::min(hi,v)); }
double decode(double v) { return v<=.04045?v/12.92:std::pow((v+.055)/1.055,2.4); }
double encode(double v) { return v<=.0031308?v*12.92:1.055*std::pow(v,1./2.4)-.055; }
double dot(V3 a,V3 b) { return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; }
V3 scale(V3 a,double factor) { for(auto& c:a) c*=factor; return a; }
V3 unit(V3 a) { return scale(a,1/std::sqrt(dot(a,a))); }
V3 eye(unsigned x=8,unsigned y=8) { return {{2.*(x+.5)/extent-1,1-2.*(y+.5)/extent,-1}}; }
struct Particle
{
    std::array<GrassVertex,4> vertices{};
    std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    SkyTextureSnapshot image=texture(7101,{{.8f,.6f,.4f,.75f}});
    AlphaBlendDrawState state;
    GrassDrawMatrices pose=matrices();
    std::array<float,16> animation{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    Particle() {
        const std::array<V3,4> positions{{{{-1,-1,.5}},{{-1,1,.5}},{{1,-1,.5}},{{1,1,.5}}}};
        for(unsigned i=0;i<4;++i) {
            for(unsigned c=0;c<3;++c) vertices[i].position[c]=static_cast<float>(positions[i][c]);
            vertices[i].normal={{0,0,1}}; vertices[i].uv={{.5f,.5f}}; vertices[i].color={{179,128,230,128}};
        }
        state.particle=true; state.useLitParticles=true; state.hasLocalLights=true; state.blendEnabled=false;
        state.minimumAlpha=0; state.cullMode=AlphaBlendCullMode::None;
        state.waterPlane={{0,0,1,2}}; state.depthWrite=false;
    }
    void uv(float u,float v) { for(auto& vertex:vertices) vertex.uv={{u,v}}; }
    void normal(V3 n) { for(auto& v:vertices) for(unsigned c=0;c<3;++c) v.normal[c]=static_cast<float>(n[c]); }
    AlphaBlendDrawSource source(Id id) const {
        AlphaBlendDrawSource result; result.state=state; auto& g=result.geometry;
        g.resource=id; g.revision=1; g.vertices=vertices.data(); g.vertexCount=vertices.size();
        g.indices=indices.data(); g.indexCount=indices.size(); g.texture=&image; g.textureMatrix=animation; return result;
    }
};
AlphaBlendSnapshot capture(const std::vector<Particle>& inputs) {
    std::vector<AlphaBlendDrawSource> sources;
    for(std::size_t i=0;i<inputs.size();++i) sources.push_back(inputs[i].source(7201+i));
    AlphaBlendSnapshot result; require(result.capture({801,1,7200,1},sources.data(),sources.size())==GrassCheck::Ready,
        "owned static particle/billboard snapshot"); return result;
}
GrassFrameView camera(const std::vector<Particle>& inputs) {
    GrassFrameView result; result.width=result.height=extent;
    for(const auto& input:inputs) result.matrices.push_back(input.pose); return result;
}
Image draw(ID3D12Device* device,ID3D12CommandQueue* queue,std::vector<Particle> inputs,
    const TerrainLightingParameters& lighting,TerrainPbrLightingSnapshot pbr,
    const AlphaBlendAtmosphereParameters* fogInput=nullptr,bool occluder=false,V4 background={{0,0,0,0}})
{
    auto packet=capture(inputs); auto viewPacket=camera(inputs);
    auto fog=fogInput?*fogInput:AlphaBlendAtmosphereParameters{}; AlphaBlendSceneRecorder recorder; std::string diagnostic;
    const auto hr=recorder.create(device,packet,viewPacket,lighting,&diagnostic,fogInput?&fog:nullptr,&pbr);
    if(FAILED(hr)) std::cerr<<"particle create=0x"<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr) && recorder.ready() && !recorder.recorded(),"owned particle native recorder creation");
    // Draw, transform, normal, image, lights, fog and probe owners disappear
    // before any upload commands; only the recorder may retain their contents.
    inputs.clear(); inputs.shrink_to_fit(); packet={}; viewPacket={}; pbr={}; fog={};
    Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),"particle native commands");
    target.clear(commands.list(),background,occluder);
    require(FAILED(recorder.recordRange(commands.list(),target.color.Get(),target.depth.Get(),extent,extent,0,0)) &&
        !recorder.recorded(),"particle empty range rejected before upload");
    require(SUCCEEDED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"particle native draw");
    require(FAILED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"particle draw generation single use");
    return readback(device,target,commands);
}
V4 sample(const SkyTextureSnapshot& tex,UV uv) {
    const auto& mip=tex.mips[0];
    const auto at=[](double u,unsigned count,SkyTextureWrap wrap) {
        int i=static_cast<int>(std::floor(u*count)),n=static_cast<int>(count);
        if(wrap==SkyTextureWrap::Clamp) return std::max(0,std::min(n-1,i));
        if(wrap==SkyTextureWrap::Mirror) { i=(i%(2*n)+2*n)%(2*n); return i<n?i:2*n-1-i; }
        return (i%n+n)%n;
    };
    const auto index=at(uv[1],mip.height,tex.v)*mip.width+at(uv[0],mip.width,tex.u); V4 result{};
    if(tex.format==SkyTextureFormat::LinearRGBA32F) std::memcpy(result.data(),mip.bytes.data()+index*16,16);
    else for(unsigned c=0;c<4;++c) result[c]=mip.bytes[index*4+c]/255.f;
    if(tex.format==SkyTextureFormat::SRGBA8) for(unsigned c=0;c<3;++c) result[c]=static_cast<float>(decode(result[c]));
    return result;
}
struct Atmosphere { V3 sun{},ambient{},additive{},atten{}; };
Atmosphere atmos(V3 pos,V3 normal,V3 direction,bool lit,const TerrainLightingParameters& lighting,
    const AlphaBlendAtmosphereParameters* fog)
{
    if(std::abs(pos[1])>lighting.maxY) pos=scale(pos,lighting.maxY/pos[1]);
    const double distance=std::sqrt(dot(pos,pos)); const auto rel=unit(pos);
    double haze=1-dot(rel,V3{{lighting.lightNorm[0],lighting.lightNorm[1],lighting.lightNorm[2]}})*std::max(0.,dot(direction,rel));
    if(fog) haze=(bound(std::pow(std::max(haze,.001)*fog->glow[0],fog->glow[2]),-100000,100000)+.25)*fog->sunMoonGlowFactor;
    const double opposite=bound(std::abs(dot(normal,direction))),ambientWeight=lit?1-.25*opposite*opposite:1;
    Atmosphere result;
    for(unsigned c=0;c<3;++c) {
        const double sun=lighting.sunlight[c]*std::exp(-(lighting.blueDensity[c]+lighting.hazeDensity*.25)*
            lighting.densityMultiplier*lighting.maxY/std::max(.000001f,lighting.lightNorm[1]));
        const double cloud=lighting.ambient[c]+(1-lighting.ambient[c])*lighting.cloudShadow*.5;
        result.sun[c]=sun; result.ambient[c]=std::pow(std::max(0.,cloud),.9)*.57*ambientWeight;
        const double combined=std::max(.000001,static_cast<double>(lighting.blueDensity[c]+lighting.hazeDensity));
        result.atten[c]=std::exp(-combined*distance*lighting.densityMultiplier*(fog?fog->distanceMultiplier:0));
        if(fog) result.additive[c]=std::min(10.,(fog->blueHorizon[c]*lighting.blueDensity[c]/combined*(sun*(1-lighting.cloudShadow)+cloud)+
            fog->hazeHorizon*lighting.hazeDensity/combined*(sun*(1-lighting.cloudShadow)*haze+cloud))*(1-result.atten[c]));
        if(lit) {
            if(!lighting.classicMode) { result.sun[c]=decode(result.sun[c]); result.ambient[c]=decode(result.ambient[c]); }
            result.sun[c]*=lighting.skySunlightScale; result.ambient[c]*=lighting.skyAmbientScale;
        }
    }
    if(lit && !lighting.classicMode) {
        const double gray=result.ambient[0]*.2126+result.ambient[1]*.7152+result.ambient[2]*.0722; result.ambient={{gray,gray,gray}};
    }
    return result;
}
V3 localColor(const AlphaBlendLights& lights,V3 pos,V3 normal,bool wrap,bool classic,V3 albedo)
{
    V3 result{};
    for(unsigned i=1;i<8;++i) {
        const double la=lights.attenuation[i][0],fa=lights.attenuation[i][1];
        if(la==0) continue;
        const double radius=(12*fa-9)/la;
        auto lv=V3{{lights.position[i][0]-pos[0],lights.position[i][1]-pos[1],lights.position[i][2]-pos[2]}};
        const double distance=std::sqrt(dot(lv,lv)); if(distance<=0 || radius<=0 || fa==0) continue;
        lv=scale(lv,1/distance);
        const double attenuation=std::pow(bound(1-(distance/radius-(1-fa))/fa),2)*2;
        const double spot=std::max(-dot(V3{{lights.direction[i][0],lights.direction[i][1],lights.direction[i][2]}},lv),
            static_cast<double>(lights.attenuation[i][2]));
        const double nl=dot(normal,lv),angle=std::max(0.,wrap?(nl+.35)/1.35:nl);
        const double power=bound(spot*spot*angle*attenuation)*(classic?.9:1);
        for(unsigned c=0;c<3;++c) result[c]+=power*lights.diffuse[i][c]*albedo[c];
    }
    return result;
}
V3 cubeColor(const TerrainPbrLightingSnapshot& probe,V3 pos,V3 normal) {
    const auto& center=probe.defaultProbeCenterEye;
    const V3 delta{{center[0]-pos[0],center[1]-pos[1],center[2]-pos[2]}};
    const double along=dot(delta,normal),distance=along+std::sqrt(probe.defaultProbeRadius*probe.defaultProbeRadius-dot(delta,delta)+along*along);
    const V3 local{{pos[0]+normal[0]*distance-center[0],pos[1]+normal[1]*distance-center[1],pos[2]+normal[2]*distance-center[2]}};
    V3 direction{}; for(unsigned row=0;row<3;++row) for(unsigned c=0;c<3;++c) direction[row]+=probe.environmentTransform[row*3+c]*local[c];
    const unsigned axis=std::abs(direction[0])>=std::abs(direction[1]) && std::abs(direction[0])>=std::abs(direction[2])?0:
        (std::abs(direction[1])>=std::abs(direction[2])?1:2),face=axis*2+(direction[axis]<0?1:0);
    const auto& mip=probe.irradiance.mips()[0]; const auto index=std::size_t(face)*mip.width*mip.height*4;
    return {{mip.rgba[index],mip.rgba[index+1],mip.rgba[index+2]}};
}
V4 oracle(const Particle& input,V3 pos,const TerrainLightingParameters& lighting,
    const TerrainPbrLightingSnapshot& probe,const AlphaBlendAtmosphereParameters* fog=nullptr)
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
            for(unsigned c=0;c<3;++c) result[c]=(irradiance[c]+direct*sun[c])*albedo[c];
        } else {
            direct=bound(dot(normal,direction));
            for(unsigned c=0;c<3;++c) result[c]=(lighting.classicMode?
                decode(irradiance[c]*.9+encode(std::pow(direct,1.2))*sun[c]*.7):irradiance[c]+direct*sun[c])*albedo[c];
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
void check(const Image& image,const V4& expected,const char* text,unsigned x=8,unsigned y=8,float tolerance=.005f)
{ for(unsigned c=0;c<4;++c) close(image.pixel(x,y)[c],expected[c],text,tolerance); }
void particleLighting(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto lighting=directLighting(); auto pbr=probeLighting(false); Particle input;
    lighting.sunlight={{.7f,.9f,.5f}}; lighting.ambient={{.2f,.3f,.4f}}; lighting.preExposure=1.6f;
    const std::array<UV,4> coordinates{{{{.5,.5}},{{.8,.6}},{{.95,.5}},{{.1,.1}}}};
    for(bool classic:{false,true}) for(bool litParticles:{false,true}) for(const auto& uv:coordinates) {
        lighting.classicMode=classic?1.f:0.f; input.state.useLitParticles=litParticles; input.uv(static_cast<float>(uv[0]),static_cast<float>(uv[1]));
        check(draw(device,queue,{input},lighting,pbr),oracle(input,eye(),lighting,pbr),
            "independent stock particle sphere/wrap/Mie and classic coefficients");
    }
    lighting.classicMode=0; lighting.lightDirection={{.8f,0,-.6f}}; input.uv(.95f,.5f); input.state.useLitParticles=true;
    check(draw(device,queue,{input},lighting,pbr),oracle(input,eye(),lighting,pbr),"negative directional NdotL uses wrapped particle diffuse");
    // A post-animation UV, rather than the original .5/.5, controls sphere
    // shading. All maps remain constant so texture lookup cannot hide an error.
    input.uv(.5f,.5f); input.animation[3]=.4f;
    check(draw(device,queue,{input},lighting,pbr),oracle(input,eye(),lighting,pbr),"sphere normal follows actual animated UV");
    // Different default-cube faces prove that ambient uses the unperturbed
    // billboard normal even where the sphere normal points predominantly X.
    input=Particle{}; input.uv(.95f,.5f); input.pose.modelView[3]=-.0625f; input.pose.modelView[7]=.0625f;
    pbr=probeLighting(); pbr.irradianceScale=.4f; WaterProbeMip mip; mip.width=mip.height=1; mip.rgba.resize(24);
    for(unsigned face=0;face<6;++face) { mip.rgba[face*4]=.1f+.12f*face; mip.rgba[face*4+1]=.5f-.04f*face; mip.rgba[face*4+2]=.2f+.05f*face; mip.rgba[face*4+3]=1; }
    require(pbr.irradiance.capture(801,1,7301,1,{mip})==WaterProbeCheck::Ready,"face-coded particle irradiance");
    lighting=directLighting(); lighting.sunlight={{0,0,0}}; lighting.ambient={{.3f,.5f,.7f}};
    check(draw(device,queue,{input},lighting,pbr),oracle(input,{{0,0,-1}},lighting,pbr),"probe/billboard normal precedes particle sphere perturbation");
    pbr.environmentTransform={{0,0,1,0,1,0,-1,0,0}};
    for(float probeScale:{.4f,1.3f}) {
        pbr.irradianceScale=probeScale;
        check(draw(device,queue,{input},lighting,pbr),oracle(input,{{0,0,-1}},lighting,pbr),
            "owned environment rotation and raw default irradiance scale");
    }
    // Select a displaced sphere whose far hit lies exactly on +Z's face
    // centre: distance=(4096+1)/.8 and center.x=.6*distance. This isolates
    // parallax from seam filtering between this face-coded 1x1 cube's faces.
    pbr.environmentTransform={{1,0,0,0,1,0,0,0,1}}; pbr.defaultProbeCenterEye={{3072.75f,0,0}};
    input.normal({{.6,0,.8}});
    check(draw(device,queue,{input},lighting,pbr),oracle(input,{{0,0,-1}},lighting,pbr),
        "owned displaced default-probe sphere centers ambient cube ray before sphere shading");
    std::cout<<"[PASS] Native particle scalar stock oracle: lit toggle, sphere inside/outside, half-Lambert/backlight/Mie, classic, animation and billboard-normal default irradiance"<<std::endl;
}
void ownedLightsAndFog(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    Particle input; auto lighting=directLighting(); lighting.sunlight={{0,0,0}};
    auto pbr=probeLighting(false); input.state.hasLocalLights=true;
    auto& lights=input.state.localLights; lights.position[1]={{0,0,0,1}}; lights.direction[1]={{0,0,-1,0}};
    lights.attenuation[1]={{.6f,.9f,1,0}}; lights.diffuse[1]={{.7f,.3f,.8f,0}};
    lights.position[7]={{1,0,0,1}}; lights.direction[7]={{-.70710677f,0,-.70710677f,0}};
    lights.attenuation[7]={{.6f,.9f,0,0}}; lights.diffuse[7]={{.2f,.6f,.3f,0}};
    input.uv(.95f,.5f);
    for(bool classic:{false,true}) for(bool litParticles:{false,true}) {
        lighting.classicMode=classic?1.f:0.f; input.state.useLitParticles=litParticles;
        check(draw(device,queue,{input},lighting,pbr),oracle(input,eye(),lighting,pbr),"stock particle local seven-light wrap/spot/classic kernel");
    }
    auto left=input,right=input;
    left.pose.modelViewProjection[0]=right.pose.modelViewProjection[0]=.5f;
    left.pose.modelViewProjection[3]=-.5f; right.pose.modelViewProjection[3]=.5f;
    left.state.localLights.diffuse[1]={{.8f,0,0,0}}; left.state.localLights.diffuse[7]={{0,0,0,0}};
    right.state.localLights.diffuse[1]={{0,.9f,0,0}}; right.state.localLights.diffuse[7]={{0,0,0,0}};
    lighting.classicMode=0; const auto split=draw(device,queue,{left,right},lighting,pbr);
    // Projection-only scaling changes raster positions, while eye positions
    // still come from each original billboard's modelview transform.
    check(split,oracle(left,{{.125,-.0625,-1}},lighting,pbr),"first owned particle local-light packet",4,8);
    check(split,oracle(right,{{.125,-.0625,-1}},lighting,pbr),"second owned particle local-light packet",12,8);
    input.state.useLitParticles=true; lighting.sunlight={{.7f,.5f,.2f}}; lighting.preExposure=2;
    AlphaBlendAtmosphereParameters fog; fog.waterFogColor={{.2f,.4f,.6f,1}}; fog.waterFogDensity=12; fog.waterFogKS=.6f;
    input.state.waterPlane={{0,0,1,0}}; input.state.waterSign=-1;
    check(draw(device,queue,{input},lighting,pbr,&fog),oracle(input,eye(),lighting,pbr,&fog),"water fog follows particle sunlight and local-light summation before exposure");
    input.state.waterPlane={{0,0,1,2}}; input.state.waterSign=1;
    lighting.blueDensity={{.05f,.09f,.02f}}; lighting.hazeDensity=.03f; lighting.densityMultiplier=.4f; lighting.cloudShadow=.2f;
    fog.blueHorizon={{.3f,.5f,.7f}}; fog.hazeHorizon=.2f; fog.distanceMultiplier=3; fog.skyHdrScale=1.3f;
    check(draw(device,queue,{input},lighting,pbr,&fog),oracle(input,eye(),lighting,pbr,&fog),"stock particle sky fog before exposure");
    std::cout<<"[PASS] Native particles own per-draw point/spot lights and preserve seven-light attenuation, fog and exposure ordering"<<std::endl;
}
double blendFactor(std::uint32_t factor,const V4& src,const V4& dst,unsigned c) {
    switch(factor) {
    case 0:return 0; case 1:return 1;
    case 0x0300:return src[c]; case 0x0301:return 1-src[c];
    case 0x0302:return src[3]; case 0x0303:return 1-src[3];
    case 0x0304:return dst[3]; case 0x0305:return 1-dst[3];
    case 0x0306:return dst[c]; case 0x0307:return 1-dst[c];
    case 0x0308:return c==3?1:std::min(src[3],1-dst[3]); default:return 0;
    }
}
V4 blend(V4 src,V4 dst,const AlphaBlendDrawState& state) {
    if(!state.blendEnabled) return src; V4 result{};
    for(unsigned c=0;c<4;++c) {
        const auto equation=c==3?state.blendEquationAlpha:state.blendEquationRgb;
        const double s=src[c]*blendFactor(c==3?state.alphaBlendSource:state.blendSource,src,dst,c);
        const double d=dst[c]*blendFactor(c==3?state.alphaBlendDestination:state.blendDestination,src,dst,c);
        result[c]=static_cast<float>(equation==0x8007?std::min(src[c],dst[c]):equation==0x8008?std::max(src[c],dst[c]):
            equation==0x800A?s-d:equation==0x800B?d-s:s+d);
    }
    return result;
}
void alphaAndBlend(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    Particle input; auto lighting=directLighting(); auto pbr=probeLighting(false);
    input.state.depthWrite=true; input.image=texture(7101,{{.8f,.6f,.4f,.5f}});
    const float finalAlpha=.5f*128/255.f;
    for(bool fullbright:{false,true}) {
        input.state.fullbright=fullbright;
        const float reference=fullbright?.5f:finalAlpha;
        for(float threshold:{reference-.001f,reference,reference+.001f}) {
            input.state.minimumAlpha=threshold; const auto result=draw(device,queue,{input},lighting,pbr);
            if(threshold>reference) { close(result.pixel()[0],0,"particle cutoff invisible RGB"); close(result.depth[136],1,"particle cutoff preserves depth"); }
            else { check(result,oracle(input,eye(),lighting,pbr),"fullbright sample-alpha versus Simple final-alpha cutoff"); close(result.depth[136],.5f,"particle cutoff equality survives"); }
        }
    }
    input.state.fullbright=true; input.state.minimumAlpha=0; input.state.blendEnabled=true;
    const V4 background{{.15f,.35f,.55f,.8f}};
    const std::array<std::array<std::uint32_t,2>,8> factors{{{{0x0302,0x0303}},{{1,1}},{{0x0302,1}},{{1,0x0303}},
        {{0x0306,0}},{{0x0307,0}},{{0,0x0300}},{{0x0308,1}}}};
    for(const auto& pair:factors) {
        input.state.blendSource=pair[0]; input.state.blendDestination=pair[1];
        check(draw(device,queue,{input},lighting,pbr,nullptr,false,background),blend(oracle(input,eye(),lighting,pbr),background,input.state),
            "particle source/destination actual GL blend factors and separate alpha");
    }
    input.image=texture(7101,{{.8f,.6f,.4f,0}}); input.state.blendSource=0; input.state.blendDestination=0x0300;
    const auto result=draw(device,queue,{input},lighting,pbr,nullptr,false,background);
    check(result,blend(oracle(input,eye(),lighting,pbr),background,input.state),"custom particle blend preserves authored zero-alpha fragment at minimumAlpha0");
    close(result.depth[136],.5f,"zero-alpha custom blend actual captured depth write");
    input.image=texture(7101,{{.8f,.6f,.4f,.5f}}); input.state.blendSource=1; input.state.blendDestination=1;
    for(auto equation:{0x8007u,0x8008u,0x800Au,0x800Bu}) {
        input.state.blendEquationRgb=equation;
        check(draw(device,queue,{input},lighting,pbr,nullptr,false,background),blend(oracle(input,eye(),lighting,pbr),background,input.state),
            "particle captured min/max/subtract/reverse-subtract blend equation");
    }
    std::cout<<"[PASS] Native particle sample/final-alpha boundaries, custom zero-alpha threshold and eight GL blend-factor pairs/equations"<<std::endl;
}
void nativeDepthGeometryAndAdmission(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    Particle input; input.state.fullbright=true; auto lighting=directLighting(); auto pbr=probeLighting(false);
    const auto occluded=draw(device,queue,{input},lighting,pbr,nullptr,true);
    close(occluded.pixel(4,8)[0],0,"native opaque depth occludes particle"); close(occluded.depth[8*extent+4],.2f,"opaque depth retained");
    check(occluded,oracle(input,eye(12,8),lighting,pbr),"native opaque depth lets foreground particle survive",12,8);
    close(occluded.depth[8*extent+12],1,"normal particle depthWrite=false retains native D32");
    input.state.waterPlane={{1,0,0,0}};
    for(float sign:{-1.f,1.f}) {
        input.state.waterSign=sign; const auto image=draw(device,queue,{input},lighting,pbr);
        const unsigned keep=sign<0?4:12,cut=sign<0?12:4;
        check(image,oracle(input,eye(keep,8),lighting,pbr),"particle actual pre/post water sign preserves side",keep,8);
        close(image.pixel(cut,8)[0],0,"particle water plane rejects other side"); close(image.depth[8*extent+cut],1,"particle water clip retains depth");
    }
    // A skewed narrow ribbon verifies capture/replay uses its actual native
    // vertices instead of replacing every particle by a screen-aligned quad.
    input=Particle{}; input.state.fullbright=true;
    input.vertices[0].position={{-.7f,-.8f,.5f}}; input.vertices[1].position={{-.3f,.8f,.5f}};
    input.vertices[2].position={{.1f,-.8f,.5f}}; input.vertices[3].position={{.5f,.8f,.5f}};
    const auto ribbon=draw(device,queue,{input},lighting,pbr);
    check(ribbon,oracle(input,eye(8,8),lighting,pbr),"owned native skewed particle ribbon",8,8);
    close(ribbon.pixel(14,8)[0],0,"particle ribbon leaves native background outside actual geometry");
    input=Particle{}; input.state.fullbright=true; std::swap(input.indices[0],input.indices[1]); std::swap(input.indices[3],input.indices[4]);
    check(draw(device,queue,{input},lighting,pbr),oracle(input,eye(),lighting,pbr),"particle cullNone accepts reverse winding");
    input.state.fullbright=false; auto packet=capture({input}); auto viewPacket=camera({input}); AlphaBlendSceneRecorder recorder;
    require(FAILED(recorder.create(device,packet,viewPacket,lighting)) && !recorder.ready(),"lit/simple particle requires exact same-frame probe packet");
    auto wrong=pbr; wrong.frame=802;
    require(FAILED(recorder.create(device,packet,viewPacket,lighting,nullptr,nullptr,&wrong)) && !recorder.ready(),"particle stale probe packet rejected");
    require(SUCCEEDED(recorder.create(device,packet,viewPacket,lighting,nullptr,nullptr,&pbr)),"particle valid retry after parameter admission rejection");
    input.state.hasLocalLights=false; auto missingLights=capture({input}); AlphaBlendSceneRecorder missingRecorder;
    require(FAILED(missingRecorder.create(device,missingLights,viewPacket,lighting,nullptr,nullptr,&pbr)) && !missingRecorder.ready(),
        "non-fullbright particle requires owned hardware-light packet even when lights inactive");
    GrassResourceSet normalBank,extraBank,rejectedBank;
    require(SUCCEEDED(normalBank.create(device,packet.geometry())) && normalBank.srvHeap()->GetDesc().NumDescriptors==1 &&
        normalBank.samplerHeap()->GetDesc().NumDescriptors==1,"default Grass material heaps retain one image and sampler");
    require(SUCCEEDED(extraBank.create(device,packet.geometry(),1)) && extraBank.srvHeap()->GetDesc().NumDescriptors==2 &&
        extraBank.samplerHeap()->GetDesc().NumDescriptors==1 && extraBank.draws()[0].textureIndex==normalBank.draws()[0].textureIndex,
        "particle extra cube SRV preserves material image indices and sampler count");
    require(extraBank.srv(1).ptr-extraBank.srv(0).ptr==device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV),
        "particle cube slot immediately follows material SRVs in same heap");
    require(FAILED(rejectedBank.create(device,packet.geometry(),static_cast<UINT>(GrassSnapshot::maxCaptureTextures+1))) && !rejectedBank.ready(),
        "extra Grass SRV count rejects bounded capacity overflow atomically");
    require(SUCCEEDED(rejectedBank.create(device,packet.geometry(),static_cast<UINT>(GrassSnapshot::maxCaptureTextures))) &&
        rejectedBank.srvHeap()->GetDesc().NumDescriptors==GrassSnapshot::maxCaptureTextures+1 &&
        rejectedBank.samplerHeap()->GetDesc().NumDescriptors==1,"maximum extra SRV admission leaves material sampler heap unchanged");
    input.state.hasLocalLights=true; input.state.localLights.diffuse[1][0]=std::numeric_limits<float>::quiet_NaN();
    auto source=input.source(7401); AlphaBlendSnapshot invalid;
    require(invalid.capture({801,1,7402,1},&source,1)==GrassCheck::InvalidData && !invalid.ready(),"nonfinite owned particle light snapshot rejected atomically");
    std::cout<<"[PASS] Native particle opaque/water-side depth, no depth write, reverse winding, captured ribbon geometry and atomic probe/light admission"<<std::endl;
}
void mixedTape(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto lighting=directLighting(); auto dark=lighting; dark.sunlight={{0,0,0}}; auto probe=probeLighting(false);
    Particle first,particle,last;
    first.state.particle=last.state.particle=false; first.state.useLitParticles=last.state.useLitParticles=false;
    for(auto* input:{&first,&particle,&last}) {
        input->state.blendEnabled=true;
        for(auto& vertex:input->vertices) vertex.color={{255,255,255,128}};
    }
    first.image=texture(7510,{{1,0,0,1}}); particle.image=texture(7511,{{0,1,0,1}}); last.image=texture(7512,{{0,0,1,1}});
    auto simplePacket=capture({first,particle,last}); auto simpleView=camera({first,particle,last});
    auto simple=std::make_unique<AlphaBlendSceneRecorder>();
    require(SUCCEEDED(simple->create(device,simplePacket,simpleView,lighting,nullptr,nullptr,&probe)),"mesh/particle share owned Simple bank");
    Fixture legacyFixture; legacyFixture.state.blendEnabled=true; legacyFixture.state.depthWrite=false;
    legacyFixture.textures[0]=texture(7520,{{0,1,1,.5f}}); legacyFixture.material.emissiveBrightness=1;
    auto legacyPacket=snapshot({legacyFixture}); auto legacyView=view({legacyFixture});
    auto legacy=std::make_unique<LegacyAlphaSceneRecorder>();
    require(SUCCEEDED(legacy->create(device,legacyPacket,legacyView,dark)),"particle mixed legacy bank");
    std::array<PbrMeshVertex,4> pv{};
    for(unsigned i=0;i<4;++i) {
        pv[i].position=first.vertices[i].position; pv[i].normal={{0,0,1}}; pv[i].tangent={{1,0,0,1}};
        pv[i].uv={{.5f,.5f}}; pv[i].color={{255,255,255,255}};
    }
    std::array<SkyTextureSnapshot,4> maps{{texture(7530,{{0,0,0,.5f}}),texture(7531,{{.5f,.5f,1,1}}),
        texture(7532,{{1,1,0,1}}),texture(7533,{{1,1,0,1}})}};
    PbrAlphaDrawSource ps; ps.resource=7534; ps.revision=1; ps.vertices=pv.data(); ps.vertexCount=pv.size();
    ps.indices=first.indices.data(); ps.indexCount=first.indices.size(); ps.material.emissiveColor={{1,1,1}};
    ps.state=first.state; ps.state.particle=false;
    for(unsigned role=0;role<4;++role) ps.textures[role]=&maps[role];
    PbrAlphaSnapshot pbrPacket; require(pbrPacket.capture({801,1,7535,1},&ps,1)==GrassCheck::Ready,"particle mixed PBR snapshot");
    GrassFrameView pbrView; pbrView.width=pbrView.height=extent; pbrView.matrices={matrices()};
    auto pbr=std::make_unique<PbrAlphaSceneRecorder>();
    require(SUCCEEDED(pbr->create(device,pbrPacket,pbrView,dark,nullptr,nullptr,&probe)),"particle mixed PBR bank");
    OrderedAlphaSceneRecording ordered;
    require(ordered.append(std::move(simple),std::move(legacy),{{AlphaShaderFamily::Simple,0,1},{AlphaShaderFamily::LegacyMaterial,0,1},
        {AlphaShaderFamily::PbrMaterial,0,1},{AlphaShaderFamily::Simple,1,1},{AlphaShaderFamily::Simple,2,1}},std::move(pbr)),
        "mesh/Legacy/PBR/particle/mesh tape preserves same-family particle order");
    simplePacket={}; simpleView={}; legacyPacket={}; legacyView={}; pbrPacket={}; pbrView={}; maps={}; probe={};
    Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),"particle mixed tape commands");
    const V4 background{{.1f,.2f,.3f,.8f}}; target.clear(commands.list(),background,false);
    require(SUCCEEDED(ordered.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"particle mixed tape restores independent resource banks");
    auto expected=background; const auto ambientOff=probeLighting(false);
    expected=blend(oracle(first,eye(),lighting,ambientOff),expected,first.state);
    expected=blend({{0,1,1,.5f}},expected,legacyFixture.state); expected=blend({{1,1,0,.5f}},expected,ps.state);
    expected=blend(oracle(particle,eye(),lighting,ambientOff),expected,particle.state);
    expected=blend(oracle(last,eye(),lighting,ambientOff),expected,last.state);
    check(readback(device,target,commands),expected,"Simple/Legacy/PBR/Particle/Simple actual sorted blend order and bank rebinding");
    std::cout<<"[PASS] Simple-Legacy-PBR-Particle-Simple native tape, shader-bank rebinding and owned image destruction"<<std::endl;
}
}
int main()
{
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"particle D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"particle DXGI factory");
    for(UINT n=0;factory->EnumAdapterByGpuPreference(n,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++n) {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc);
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) && SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    require(device!=nullptr,"particle hardware D3D12 device"); Com<ID3D12InfoQueue> messages;
    require(SUCCEEDED(device.As(&messages)),"particle debug queue");
    D3D12_COMMAND_QUEUE_DESC qd={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue))),"particle direct queue");
    particle_alpha_test::particleLighting(device.Get(),queue.Get()); particle_alpha_test::ownedLightsAndFog(device.Get(),queue.Get());
    particle_alpha_test::alphaAndBlend(device.Get(),queue.Get()); particle_alpha_test::nativeDepthGeometryAndAdmission(device.Get(),queue.Get());
    particle_alpha_test::mixedTape(device.Get(),queue.Get());
    for(UINT64 n=0;n<messages->GetNumStoredMessages();++n) {
        SIZE_T bytes=0; messages->GetMessage(n,nullptr,&bytes); std::vector<unsigned char> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data()); require(SUCCEEDED(messages->GetMessage(n,message,&bytes)),"particle debug message read");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION) {
            std::cerr<<message->pDescription<<std::endl; require(false,"particle D3D12 debug error/corruption");
        }
    }
    std::cout<<"[PASS] Native particle alpha D3D12 debug layer: no errors/corruption"<<std::endl;
    return 0;
}
