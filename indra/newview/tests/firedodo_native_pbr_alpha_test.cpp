// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Native target/readback boilerplate is shared with the forward legacy tests.
// All PBR color/UV/visibility expectations below use independent scalar stock
// pbralphaV/F + deferredUtil equations, not production shader/string helpers.
#pragma push_macro("main")
#undef main
#define main firedodo_legacy_alpha_harness_main
#pragma warning(push)
#pragma warning(disable:4716)
#include "firedodo_native_legacy_alpha_test.cpp"
#pragma warning(pop)
#undef main
#pragma pop_macro("main")
#include "../firedodo_native_pbr_alpha_scene.h"

namespace pbr_alpha_test
{
using V3=std::array<double,3>;
using UV=std::array<double,2>;
double clamp(double v,double lo=0,double hi=1) { return std::max(lo,std::min(hi,v)); }
double decode(double v) { return v<=.04045?v/12.92:std::pow((v+.055)/1.055,2.4); }
double encode(double v) { return v<=.0031308?v*12.92:1.055*std::pow(v,1./2.4)-.055; }
V3 add(V3 a,V3 b) { for(unsigned c=0;c<3;++c) a[c]+=b[c]; return a; }
V3 scale(V3 a,double f) { for(auto& c:a) c*=f; return a; }
double dot(V3 a,V3 b) { return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; }
V3 unit(V3 a) { return scale(a,1/std::sqrt(dot(a,a))); }
V3 cross(V3 a,V3 b) { return {{a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]}}; }
V3 color(V4 a) { return {{a[0],a[1],a[2]}}; }
V4 tap(const SkyTextureSnapshot& texture,UV uv)
{
    const auto& mip=texture.mips[0];
    const auto coord=[](double uv,unsigned size,SkyTextureWrap wrap) {
        int i=static_cast<int>(std::floor(uv*size)),s=static_cast<int>(size);
        if(wrap==SkyTextureWrap::Clamp) return std::max(0,std::min(s-1,i));
        if(wrap==SkyTextureWrap::Mirror) { i=(i%(2*s)+2*s)%(2*s); return i<s?i:2*s-1-i; }
        return (i%s+s)%s;
    };
    const auto at=coord(uv[1],mip.height,texture.v)*mip.width+coord(uv[0],mip.width,texture.u);
    V4 result{};
    if(texture.format==SkyTextureFormat::LinearRGBA32F) std::memcpy(result.data(),mip.bytes.data()+at*16,16);
    else for(unsigned c=0;c<4;++c) result[c]=mip.bytes[at*4+c]/255.f;
    if(texture.format==SkyTextureFormat::SRGBA8) for(unsigned c=0;c<3;++c) result[c]=static_cast<float>(decode(result[c]));
    return result;
}
UV transformed(UV uv,const std::array<float,8>& khr,const std::array<float,16>& anim)
{
    const double u=anim[0]*uv[0]+anim[1]*uv[1]+anim[3];
    const double v=1-(anim[4]*uv[0]+anim[5]*uv[1]+anim[7]);
    // GLSL mat3 constructor is column-major: positive angle rotates clockwise.
    const double c=std::cos(khr[2]),s=std::sin(khr[2]);
    return {{c*khr[0]*u+s*khr[1]*v+khr[4],1-(-s*khr[0]*u+c*khr[1]*v+khr[5])}};
}
std::array<double,4> transformedTangent(V3 t,V3 n,double sign,
    const std::array<float,8>& khr,const std::array<float,16>& anim)
{
    const auto sgn=[](double value){return value>0?1.:(value<0?-1.:0.);};
    // Inverse KHR rotation and scale signs, then forward SL rotation-scale.
    double x=std::cos(khr[2])*sgn(khr[0]),y=std::sin(khr[2])*sgn(khr[1]);
    const double wx=anim[0]*x+anim[1]*y,wy=anim[4]*x+anim[5]*y;
    x=wx+1-std::abs(sgn(sgn(wx)+.5*sgn(wy))); y=wy;
    const double length=std::sqrt(x*x+y*y); x/=length; y=-y/length;
    const auto b=scale(cross(n,t),sign); const auto result=unit(add(scale(t,x),scale(b,y)));
    return {{result[0],result[1],result[2],sign*sgn(khr[0])*sgn(khr[1])}};
}
struct Punctual { V3 diffuse{},specular{}; double nl=0; };
Punctual punctual(V3 dc,V3 sc,double rough,V3 n,V3 v,V3 l)
{
    constexpr double pi=3.14159265358979323846;
    rough=std::max(rough,8./255); const double a=rough*rough,a2=a*a;
    const auto h=unit(add(l,v)); const double nl=clamp(dot(n,l),.001,1),nv=clamp(std::abs(dot(n,v)),.001,1);
    const double nh=clamp(dot(n,h)),vh=clamp(dot(v,h));
    const double r90=clamp(*std::max_element(sc.begin(),sc.end())*25);
    const double g=(2*nl/(nl+std::sqrt(a2+(1-a2)*nl*nl)))*(2*nv/(nv+std::sqrt(a2+(1-a2)*nv*nv)));
    const double f=(nh*a2-nh)*nh+1,d=a2/(pi*f*f);
    Punctual result; result.nl=nl;
    for(unsigned c=0;c<3;++c) {
        const double fres=sc[c]+(r90-sc[c])*std::pow(1-vh,5);
        result.diffuse[c]=(1-fres)*dc[c]/pi; result.specular[c]=fres*g*d/(4*nl*nv);
    }
    return result;
}
struct PFixture
{
    std::array<PbrMeshVertex,4> vertices{};
    std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    std::array<SkyTextureSnapshot,4> textures;
    PbrAlphaMaterial material;
    AlphaBlendDrawState state;
    GrassDrawMatrices pose=matrices();
    bool skinned=false,hasLights=false;
    PbrAlphaLights lights;
    std::array<float,16> animation{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    PFixture() {
        const std::array<std::array<float,3>,4> positions{{{{-1,-1,.5f}},{{-1,1,.5f}},{{1,-1,.5f}},{{1,1,.5f}}}};
        for(unsigned i=0;i<4;++i) {
            vertices[i].position=positions[i]; vertices[i].normal={{0,0,1}}; vertices[i].tangent={{1,0,0,1}};
            vertices[i].uv={{.1f,.1f}}; vertices[i].color={{102,179,230,128}}; vertices[i].weights={{.25f,1.75f,0,0}};
        }
        textures[0]=texture(6101,{{.8f,.4f,.2f,.5f}}); textures[1]=texture(6102,{{.5f,.5f,1,1}});
        textures[2]=texture(6103,{{.7f,.6f,.4f,1}}); textures[3]=texture(6104,{{.3f,.2f,.1f,1}});
        material.metallicFactor=.8f; material.roughnessFactor=.7f; material.emissiveColor={{.2f,.3f,.4f}};
        state.blendEnabled=false; state.cullMode=AlphaBlendCullMode::None; state.depthWrite=true;
        state.minimumAlpha=.99f; state.waterPlane={{0,0,1,2}};
    }
    PbrAlphaDrawSource source(Id id) const {
        PbrAlphaDrawSource result; result.resource=id; result.revision=1;
        result.vertices=vertices.data(); result.vertexCount=vertices.size(); result.indices=indices.data(); result.indexCount=indices.size();
        result.textureMatrix=animation; result.material=material; result.state=state; result.skinned=skinned;
        result.hasLights=hasLights; result.lights=lights;
        for(unsigned role=0;role<4;++role) result.textures[role]=&textures[role]; return result;
    }
};
PbrAlphaSnapshot pSnapshot(const std::vector<PFixture>& inputs)
{
    std::vector<PbrAlphaDrawSource> sources;
    for(std::size_t index=0;index<inputs.size();++index) sources.push_back(inputs[index].source(6111+index));
    PbrAlphaSnapshot result; std::string diagnostic;
    require(result.capture({801,1,6121,1},sources.data(),sources.size())==GrassCheck::Ready,"PBR forward snapshot"); return result;
}
GrassFrameView pView(const std::vector<PFixture>& inputs)
{
    GrassFrameView result; result.width=result.height=extent; for(const auto& input:inputs) result.matrices.push_back(input.pose); return result;
}
TerrainPbrLightingSnapshot pLighting(bool probes=true)
{
    auto result=probeLighting(probes); result.brdf=texture(6131,{{.65f,.08f,0,1}});
    result.maxProbeLod=1; result.radianceScale=1.3f; result.irradianceScale=.75f;
    for(unsigned role=0;role<2;++role) {
        std::vector<WaterProbeMip> levels;
        const unsigned count=role==0?2:1;
        for(unsigned level=0;level<count;++level) {
            WaterProbeMip mip; mip.width=mip.height=level?1:2; mip.rgba.resize(std::size_t(mip.width)*mip.height*24);
            const V3 value=role==1?V3{{.3,.2,.1}}:(level?V3{{.1,.5,.35}}:V3{{.4,.25,.1}});
            for(std::size_t i=0;i<mip.rgba.size()/4;++i) {
                for(unsigned c=0;c<3;++c) mip.rgba[i*4+c]=static_cast<float>(value[c]); mip.rgba[i*4+3]=1;
            }
            levels.push_back(std::move(mip));
        }
        auto& target=role==0?result.radiance:result.irradiance;
        require(target.capture(801,1,6132+role,1,std::move(levels))==WaterProbeCheck::Ready,"PBR alpha probe mip fixture");
    }
    return result;
}
struct Atmospheric { V3 sun{},ambient{},additive{},atten{}; };
Atmospheric atmosphere(V3 eye,V3 n,const TerrainLightingParameters& lighting,const AlphaBlendAtmosphereParameters* fog)
{
    const V3 direction{{lighting.lightDirection[0],lighting.lightDirection[1],lighting.lightDirection[2]}};
    if(std::abs(eye[1])>lighting.maxY) eye=scale(eye,lighting.maxY/eye[1]);
    const double distance=std::sqrt(dot(eye,eye)); const auto rel=unit(eye);
    double glow=1-dot(rel,V3{{lighting.lightNorm[0],lighting.lightNorm[1],lighting.lightNorm[2]}})*std::max(0.,dot(direction,rel));
    if(fog) glow=(clamp(std::pow(std::max(glow,.001)*fog->glow[0],fog->glow[2]),-100000,100000)+.25)*fog->sunMoonGlowFactor;
    const double opposite=clamp(std::abs(dot(n,direction))),ambientWeight=1-.25*opposite*opposite;
    Atmospheric result;
    for(unsigned c=0;c<3;++c) {
        const double sun=lighting.sunlight[c]*std::exp(-(lighting.blueDensity[c]+lighting.hazeDensity*.25)*
            lighting.densityMultiplier*lighting.maxY/std::max(.000001f,lighting.lightNorm[1]));
        const double cloud=lighting.ambient[c]+(1-lighting.ambient[c])*lighting.cloudShadow*.5;
        result.sun[c]=(lighting.classicMode?sun:decode(sun))*lighting.skySunlightScale*(lighting.classicMode?1.35:1);
        result.ambient[c]=std::pow(std::max(0.,cloud),.9)*.57*ambientWeight;
        if(!lighting.classicMode) result.ambient[c]=decode(result.ambient[c]);
        result.ambient[c]*=lighting.skyAmbientScale;
        const double combined=std::max(.000001,static_cast<double>(lighting.blueDensity[c]+lighting.hazeDensity));
        result.atten[c]=std::exp(-combined*distance*lighting.densityMultiplier*(fog?fog->distanceMultiplier:0));
        if(fog) result.additive[c]=std::min(10.,(fog->blueHorizon[c]*(lighting.blueDensity[c]/combined)*(sun*(1-lighting.cloudShadow)+cloud)+
            fog->hazeHorizon*(lighting.hazeDensity/combined)*(sun*(1-lighting.cloudShadow)*glow+cloud))*(1-result.atten[c]));
    }
    if(!lighting.classicMode) {
        const double gray=result.ambient[0]*.2126+result.ambient[1]*.7152+result.ambient[2]*.0722;
        result.ambient={{gray,gray,gray}};
    }
    return result;
}
V3 pointColor(const PbrAlphaLights& lights,V3 eye,V3 n,V3 v,V3 dc,V3 sc,double rough,bool classic)
{
    V3 result{};
    for(unsigned i=1;i<8;++i) {
        const double size=lights.deferredAttenuation[i][0],falloff=lights.deferredAttenuation[i][1];
        auto lv=V3{{lights.position[i][0]-eye[0],lights.position[i][1]-eye[1],lights.position[i][2]-eye[2]}};
        const double distance=std::sqrt(dot(lv,lv)); if(size<=0 || distance<=0 || distance>size) continue;
        lv=scale(lv,1/distance); const double d=clamp(distance/size),window=std::pow(clamp(1-std::pow(d,4)),2);
        const double attenuation=std::pow(1-clamp((d+falloff)/(1+falloff)),2)*window*2;
        const double spot=std::max(-dot(V3{{lights.direction[i][0],lights.direction[i][1],lights.direction[i][2]}},lv),
            static_cast<double>(lights.attenuation[i][2]));
        const auto light=punctual(dc,sc,rough,n,v,lv);
        for(unsigned c=0;c<3;++c) result[c]+=spot*spot*attenuation*lights.diffuse[i][c]*3*
            clamp(light.nl*(light.diffuse[c]+light.specular[c]),0,10)*(classic?.9:1);
    }
    return result;
}
V3 probeVector(V3 eye,V3 direction,const TerrainPbrLightingSnapshot& pbr)
{
    direction=unit(direction);
    const V3 center{{pbr.defaultProbeCenterEye[0],pbr.defaultProbeCenterEye[1],pbr.defaultProbeCenterEye[2]}};
    const auto delta=add(center,scale(eye,-1)); const double along=dot(delta,direction);
    const double distance=along+std::sqrt(pbr.defaultProbeRadius*pbr.defaultProbeRadius-dot(delta,delta)+along*along);
    const auto local=add(add(eye,scale(direction,distance)),scale(center,-1)); V3 result{};
    for(unsigned row=0;row<3;++row) for(unsigned c=0;c<3;++c) result[row]+=pbr.environmentTransform[row*3+c]*local[c];
    return result;
}
V3 cubeColor(const WaterProbeSnapshot& cube,unsigned level,V3 direction)
{
    const auto x=std::abs(direction[0]),y=std::abs(direction[1]),z=std::abs(direction[2]);
    const unsigned axis=x>=y && x>=z?0:(y>=z?1:2),face=axis*2+(direction[axis]<0?1:0);
    const auto& mip=cube.mips()[level]; const auto index=std::size_t(face)*mip.width*mip.height*4;
    return {{mip.rgba[index],mip.rgba[index+1],mip.rgba[index+2]}};
}
V4 oracle(const PFixture& input,V3 eye,UV uv,V3 n,V3 tangent,bool front,
    const TerrainLightingParameters& lighting,const TerrainPbrLightingSnapshot& pbr,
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
            const double sun=decode(encode(std::pow(light.nl,1.2))*atmosphereValues.sun[c]*.7)*3.14159265358979323846;
            result[c]=decode(encode(ambient)+encode(clamp(sun*(light.diffuse[c]+light.specular[c]),0,10))*1.1);
        } else result[c]+=clamp(light.nl*(light.diffuse[c]+light.specular[c]),0,10)*atmosphereValues.sun[c]*3;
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
Image pRender(ID3D12Device* device,ID3D12CommandQueue* queue,std::vector<PFixture> inputs,
    const TerrainLightingParameters& lighting,const TerrainPbrLightingSnapshot& probe,
    const PbrAlphaLights* lightsInput=nullptr,const AlphaBlendAtmosphereParameters* fogInput=nullptr,
    bool occluder=false,V4 background={{0,0,0,0}})
{
    auto packet=pSnapshot(inputs); auto camera=pView(inputs); auto pbr=probe;
    auto lights=lightsInput?*lightsInput:PbrAlphaLights{}; auto fog=fogInput?*fogInput:AlphaBlendAtmosphereParameters{};
    PbrAlphaSceneRecorder recorder; std::string diagnostic;
    const auto hr=recorder.create(device,packet,camera,lighting,&diagnostic,fogInput?&fog:nullptr,&pbr,lightsInput?&lights:nullptr);
    if(FAILED(hr)) std::cerr<<"create 0x"<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr) && recorder.ready() && !recorder.recorded(),"PBR native owned recorder creation");
    inputs.clear(); inputs.shrink_to_fit(); packet={}; camera={}; pbr={}; lights={}; fog={};
    Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),"PBR native commands");
    target.clear(commands.list(),background,occluder);
    require(FAILED(recorder.recordRange(commands.list(),target.color.Get(),target.depth.Get(),extent,extent,0,0)) &&
        !recorder.recorded(),"PBR invalid range before commands");
    require(SUCCEEDED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"PBR native forward recording");
    require(FAILED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"PBR generation cannot replay");
    return readback(device,target,commands);
}
V3 eye(unsigned x=8,unsigned y=8) { return {{2.*(x+.5)/extent-1,1-2.*(y+.5)/extent,-1}}; }
void checkPixel(const Image& image,const V4& expected,const char* message,unsigned x=8,unsigned y=8,float tolerance=.004f)
{ for(unsigned c=0;c<4;++c) close(image.pixel(x,y)[c],expected[c],message,tolerance); }
void shadingAndAlpha(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto pbr=pLighting(); auto lighting=directLighting(); PFixture input;
    for(float metal:{0.f,.4f,1.f}) for(float rough:{.05f,.6f,1.f}) {
        input.material.metallicFactor=metal; input.material.roughnessFactor=rough;
        for(bool classic:{false,true}) {
            lighting.classicMode=classic?1.f:0.f; lighting.ambient={{.2f,.3f,.4f}}; lighting.preExposure=1.7f;
            const auto image=pRender(device,queue,{input},lighting,pbr);
            checkPixel(image,oracle(input,eye(),{{.1,.1}},{{0,0,1}},{{1,0,0}},true,lighting,pbr),"PBR independent stock GGX/IBL/linear tint/exposure oracle");
        }
    }
    input.material.metallicFactor=2.8f; input.material.roughnessFactor=1.8f;
    lighting=directLighting();
    checkPixel(pRender(device,queue,{input},lighting,pbr),oracle(input,eye(),{{.1,.1}},{{0,0,1}},{{1,0,0}},true,lighting,pbr),
        "forward PBR raw ORM products preserve stock behavior above opaque saturation bounds");
    input=PFixture{}; lighting=directLighting(); lighting.sunlight={{0,0,0}}; pbr=pLighting(false);
    input.textures[0]=texture(6101,{{.8f,.4f,.2f,0}});
    auto image=pRender(device,queue,{input},lighting,pbr);
    close(image.pixel()[3],0,"PBR BLEND zero alpha retains no invented cutoff"); close(image.depth[136],.5f,"PBR BLEND zero alpha writes captured depth");
    input.material.alphaMask=true; input.material.minimumAlpha=.2f;
    for(float alpha:{.199f,.2f,.201f}) {
        input.textures[0]=texture(6101,{{.8f,.4f,.2f,alpha}}); image=pRender(device,queue,{input},lighting,pbr);
        if(alpha<.2f) { close(image.pixel()[0],0,"PBR mask discards sampled base alpha"); close(image.depth[136],1,"PBR mask discarded depth"); }
        else { close(image.pixel()[3],alpha*128/255.f,"PBR mask compares texture alpha before vertex alpha"); close(image.depth[136],.5f,"PBR mask equality survives"); }
    }
    input.material.alphaMask=false; input.material.minimumAlpha=.99f; input.state.blendEnabled=true;
    input.textures[0]=texture(6101,{{.8f,.4f,.2f,.25f}}); const V4 background{{.1f,.2f,.3f,.8f}};
    image=pRender(device,queue,{input},lighting,pbr,nullptr,nullptr,false,background);
    auto expected=oracle(input,eye(),{{.1,.1}},{{0,0,1}},{{1,0,0}},true,lighting,pbr);
    for(unsigned c=0;c<3;++c) expected[c]=expected[c]*expected[3]+background[c]*(1-expected[3]);
    expected[3]=background[3]*(1-expected[3]); checkPixel(image,expected,"PBR sampled alpha times vertex/factor and actual GL blending");
    // Face-coded default probes at an exact face-center ray and a nonconstant
    // point BRDF expose cubemap/environment orientation and BRDF coordinates.
    input=PFixture{}; input.pose.modelView[3]=-.0625f; input.pose.modelView[7]=.0625f;
    lighting=directLighting(); lighting.sunlight={{0,0,0}}; pbr=pLighting();
    pbr.environmentTransform={{0,0,1,0,1,0,-1,0,0}};
    pbr.brdf=texture(6131,{{.1f,.02f,0,1},{.5f,.05f,0,1},{.8f,.08f,0,1},{.3f,.11f,0,1}},2,2);
    pbr.brdf.u=pbr.brdf.v=SkyTextureWrap::Clamp;
    for(unsigned role=0;role<2;++role) {
        std::vector<WaterProbeMip> mips;
        const unsigned levels=role==0?2:1;
        for(unsigned level=0;level<levels;++level) {
            WaterProbeMip mip; mip.width=mip.height=level?1:2; mip.rgba.resize(std::size_t(mip.width)*mip.height*24);
            for(unsigned face=0;face<6;++face) for(unsigned pixel=0;pixel<mip.width*mip.height;++pixel) {
                const auto offset=(face*mip.width*mip.height+pixel)*4;
                mip.rgba[offset]=.05f+.07f*face+.1f*level;
                mip.rgba[offset+1]=.12f+.03f*face+.07f*level;
                mip.rgba[offset+2]=.2f+.02f*face-.05f*level; mip.rgba[offset+3]=1;
            }
            mips.push_back(std::move(mip));
        }
        require((role==0?pbr.radiance:pbr.irradiance).capture(801,1,6140+role,1,std::move(mips))==WaterProbeCheck::Ready,
            "face-coded default probe generation");
    }
    for(float rough:{.7f,1.4f}) {
        input.material.roughnessFactor=rough;
        checkPixel(pRender(device,queue,{input},lighting,pbr),oracle(input,{{0,0,-1}},{{.1,.1}},{{0,0,1}},{{1,0,0}},true,lighting,pbr),
            "nonconstant BRDF lookup and environment-transformed default cube face/mip");
    }
    std::cout<<"[PASS] PBR BLEND independent stock oracle: metallic/roughness GGX, default-probe LOD/BRDF/AO, classic/modern, decode before tint, emissive/exposure, zero alpha and sampled-alpha cutoff"<<std::endl;
}
void transformsAndFacing(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    PFixture input; auto lighting=directLighting(); auto pbr=pLighting();
    input.textures[0]=texture(6101,{{.8f,.4f,.2f,.5f},{.2f,.7f,.3f,.2f},{.1f,.2f,.8f,.75f},{.9f,.8f,.1f,0}},2,2);
    input.textures[1]=texture(6102,{{.5f,.5f,1,1},{1,.5f,.5f,1},{.5f,1,.5f,1},{.5f,.5f,1,1}},2,2);
    input.textures[2]=texture(6103,{{.2f,.2f,.1f,1},{.8f,.8f,.9f,1},{.4f,.6f,.5f,1},{1,1,0,1}},2,2);
    input.textures[3]=texture(6104,{{.1f,.2f,.3f,1},{.6f,.5f,.4f,1},{.9f,.8f,.7f,1},{.2f,.3f,.4f,1}},2,2);
    for(unsigned role=0;role<4;++role) {
        auto variant=input; variant.material.textureTransforms[role][4]=.5f;
        for(float phase:{0.f,.5f}) {
            variant.animation[3]=phase;
            checkPixel(pRender(device,queue,{variant},lighting,pbr),oracle(variant,eye(),{{.1,.1}},{{0,0,1}},{{1,0,0}},true,lighting,pbr),
                "four independent KHR transforms after SL texture animation");
        }
    }
    input.textures[1]=texture(6102,{{.8f,.7f,.9f,1}});
    // Keep the nearest-filter sample away from an exact wrap boundary, where
    // double scalar input .1 and the uploaded float attribute can differ.
    input.animation={{0,-1.5f,0,.7f,2,0,0,-.17f,0,0,1,0,0,0,0,1}};
    input.material.textureTransforms[1]={{-1,1,.6f,0,.1f,.2f,0,0}};
    for(bool front:{true,false}) {
        auto variant=input; if(!front) for(std::size_t i=0;i<variant.indices.size();i+=3) std::swap(variant.indices[i+1],variant.indices[i+2]);
        checkPixel(pRender(device,queue,{variant},lighting,pbr),oracle(variant,eye(),{{.1,.1}},{{0,0,1}},{{1,0,0}},front,lighting,pbr),
            "double-sided mapped normal flips after inverse normal KHR/animation tangent transform");
    }
    input=PFixture{}; input.textures[1]=texture(6102,{{.5f,.8f,.9f,1}});
    input.vertices[1].tangent[3]=-1; lighting.lightDirection={{0,.6f,.8f}};
    // Both GL triangles end at vertex1; their original first vertices have +1.
    // Smooth n/t stay identical, so only the flat last-vertex sign may differ.
    checkPixel(pRender(device,queue,{input},lighting,pbr),oracle(input,eye(),{{.1,.1}},{{0,0,1}},{{1,0,0}},true,lighting,pbr,nullptr,nullptr,-1),
        "flat tangentSign uses GL last provoking vertex after cyclic D3D indices");
    std::cout<<"[PASS] PBR four independent KHR/SL animated UV roles, signed/rotated tangent basis and double-sided mapped normal"<<std::endl;
}
PbrAlphaLights localLight(float strength=1)
{
    PbrAlphaLights result; result.position[1]={{0,0,0,1}}; result.direction[1]={{0,0,-1,0}};
    result.attenuation[1]={{999,999,1,0}}; result.diffuse[1]={{strength,strength*.5f,strength*.25f,0}};
    result.deferredAttenuation[1]={{3,.4f}}; return result;
}
void lightsAndFog(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    PFixture input; auto lighting=directLighting(); lighting.sunlight={{0,0,0}}; auto pbr=pLighting(false); auto lights=localLight();
    checkPixel(pRender(device,queue,{input},lighting,pbr,&lights),oracle(input,eye(),{{.1,.1}},{{0,0,1}},{{1,0,0}},true,lighting,pbr,&lights),
        "PBR actual deferred attenuation size/falloff and hardware light packet");
    input.hasLights=true; input.lights={};
    checkPixel(pRender(device,queue,{input},lighting,pbr,&lights),oracle(input,eye(),{{.1,.1}},{{0,0,1}},{{1,0,0}},true,lighting,pbr,&lights),
        "PBR owned per-draw zero light packet overrides global");
    auto left=input; left.lights=localLight();
    for(auto& v:left.vertices) v.position[0]=(v.position[0]-1)*.5f;
    for(auto& v:input.vertices) v.position[0]=(v.position[0]+1)*.5f;
    const auto split=pRender(device,queue,{left,input},lighting,pbr,&lights);
    checkPixel(split,oracle(left,eye(4,8),{{.1,.1}},{{0,0,1}},{{1,0,0}},true,lighting,pbr,&lights),"PBR first draw owned local light",4,8);
    checkPixel(split,oracle(input,eye(12,8),{{.1,.1}},{{0,0,1}},{{1,0,0}},true,lighting,pbr,&lights),"PBR second draw distinct local lights",12,8);
    input=PFixture{}; AlphaBlendAtmosphereParameters fog; fog.waterFogDensity=2.3f; fog.waterFogKS=.6f;
    fog.waterFogColor={{.3f,.5f,.7f,1}}; input.state.waterPlane={{0,0,1,.25f}}; input.state.waterSign=-1;
    for(bool classic:{false,true}) {
        lighting.classicMode=classic?1.f:0.f; lighting.preExposure=1.8f;
        checkPixel(pRender(device,queue,{input},lighting,pbr,&lights,&fog),oracle(input,eye(),{{.1,.1}},{{0,0,1}},{{1,0,0}},true,lighting,pbr,&lights,&fog),
            "PBR water fog after punctual/emissive and before final scale/exposure");
    }
    input.state.waterSign=1; const auto clipped=pRender(device,queue,{input},lighting,pbr,&lights,&fog);
    close(clipped.pixel()[0],0,"PBR signed water plane clip"); close(clipped.depth[136],1,"PBR water clip leaves depth");
    input=PFixture{}; lighting=directLighting(); lighting.blueDensity={{.2f,.3f,.4f}}; lighting.hazeDensity=.1f;
    lighting.densityMultiplier=.2f; lighting.ambient={{.2f,.3f,.1f}};
    fog.distanceMultiplier=.8f; fog.blueHorizon={{.1f,.3f,.5f}}; fog.hazeHorizon=.2f; fog.skyHdrScale=1.4f;
    checkPixel(pRender(device,queue,{input},lighting,pbr,&lights,&fog),oracle(input,eye(),{{.1,.1}},{{0,0,1}},{{1,0,0}},true,lighting,pbr,&lights,&fog),
        "PBR sky atmospheric attenuation/additive after local light");
    std::cout<<"[PASS] PBR per-draw hardware lights/deferred attenuation and stock sky/water fog ordering, signed water clip, final exposure"<<std::endl;
}
void riggedAndAdmission(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    PFixture input; input.skinned=true; input.pose.modelViewProjection[10]=.25f; input.pose.modelViewProjection[11]=.75f;
    input.pose.skin.joints={{{1,0,0,-.25f,0,1,0,0,0,0,1,0}},{{.5f,0,0,.25f,0,1,0,0,0,0,1,0}}};
    for(auto& v:input.vertices) { v.position[0]*=.5f; v.position[1]*=.5f; v.normal={{1,0,1}}; }
    const auto lighting=directLighting(); const auto pbr=pLighting(); const auto image=pRender(device,queue,{input},lighting,pbr,nullptr,nullptr,true);
    unsigned count=0;
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
        const auto e=eye(x,y); const bool covered=e[0]>-.1875 && e[0]<.4375 && std::abs(e[1])<.5;
        if(covered && x>=extent/2) {
            checkPixel(image,oracle(input,e,{{.1,.1}},{{.625,0,1}},{{.625,0,0}},true,lighting,pbr),"PBR two-joint rigged normal/tangent and analytical silhouette",x,y);
            close(image.depth[y*extent+x],.5f,"PBR rigged captured projection depth"); ++count;
        } else {
            close(image.pixel(x,y)[0],0,"PBR rigged native opaque occlusion/outside silhouette");
            close(image.depth[y*extent+x],x<extent/2?.2f:1.f,"PBR rigged preserved native depth");
        }
    }
    require(count>8,"rigged oracle samples visible deformed hair");
    auto packet=pSnapshot({input}); auto camera=pView({input}); camera.matrices[0].skin.joints.resize(1);
    PbrAlphaSceneRecorder recorder;
    require(FAILED(recorder.create(device,packet,camera,lighting,nullptr,nullptr,&pbr)) && !recorder.ready(),"PBR actual palette reference rejection");
    camera=pView({input}); require(SUCCEEDED(recorder.create(device,packet,camera,lighting,nullptr,nullptr,&pbr)),"PBR failed admission can retry corrected palette");
    auto bad=input; bad.vertices[0].weights={{0,1,0,0}}; auto source=bad.source(6111); packet={};
    require(packet.capture({801,1,6121,1},&source,1)==GrassCheck::InvalidData && !packet.ready(),"PBR integer-only weights reject atomically");
    std::cout<<"[PASS] PBR actual two-joint skin/projection/endpoint normal/tangent, native opaque depth, caller destruction and palette admission"<<std::endl;
}
void interleave(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    PFixture pbrFixture; pbrFixture.state.blendEnabled=true; pbrFixture.state.depthWrite=false;
    const auto lighting=directLighting(); const auto probe=pLighting();
    auto pbr=std::make_unique<PbrAlphaSceneRecorder>();
    require(SUCCEEDED(pbr->create(device,pSnapshot({pbrFixture}),pView({pbrFixture}),lighting,nullptr,nullptr,&probe)),"PBR interleave bank");
    Fixture legacyFixture; legacyFixture.state.blendEnabled=true; legacyFixture.state.depthWrite=false;
    auto legacy=std::make_unique<LegacyAlphaSceneRecorder>();
    require(SUCCEEDED(legacy->create(device,snapshot({legacyFixture}),view({legacyFixture}),lighting)),"legacy interleave bank");
    std::array<GrassVertex,4> vertices{};
    for(unsigned i=0;i<4;++i) {
        vertices[i].position=legacyFixture.vertices[i].position; vertices[i].normal={{0,0,1}};
        vertices[i].uv={{.1f,.1f}}; vertices[i].color={{255,255,255,128}};
    }
    auto tex=texture(6201,{{.1f,.7f,.3f,.4f}}); std::array<AlphaBlendDrawSource,2> sources{};
    for(unsigned i=0;i<2;++i) {
        auto& s=sources[i]; s.geometry.resource=6202+i; s.geometry.revision=1; s.geometry.vertices=vertices.data(); s.geometry.vertexCount=4;
        s.geometry.indices=legacyFixture.indices.data(); s.geometry.indexCount=6; s.geometry.texture=&tex;
        s.state.fullbright=true; s.state.cullMode=AlphaBlendCullMode::None;
    }
    AlphaBlendSnapshot simplePacket; require(simplePacket.capture({801,1,6204,1},sources.data(),2)==GrassCheck::Ready,"simple ordered snapshot");
    GrassFrameView simpleView; simpleView.width=simpleView.height=extent; simpleView.matrices={matrices(),matrices()};
    auto simple=std::make_unique<AlphaBlendSceneRecorder>(); require(SUCCEEDED(simple->create(device,simplePacket,simpleView,lighting)),"simple ordered bank");
    OrderedAlphaSceneRecording ordered;
    require(ordered.append(std::move(simple),std::move(legacy),{{AlphaShaderFamily::Simple,0,1},{AlphaShaderFamily::LegacyMaterial,0,1},
        {AlphaShaderFamily::PbrMaterial,0,1},{AlphaShaderFamily::Simple,1,1}},std::move(pbr)),"Simple-Legacy-PBR-Simple tape");
    Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),"three-family commands");
    const V4 background{{.1f,.2f,.3f,.8f}}; target.clear(commands.list(),background,false);
    require(SUCCEEDED(ordered.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"three-family tape restores all bindings");
    const auto image=readback(device,target,commands); auto expected=background;
    const auto blend=[](V4 source,V4 dest) {
        for(unsigned c=0;c<3;++c) source[c]=source[c]*source[3]+dest[c]*(1-source[3]); source[3]=dest[3]*(1-source[3]); return source;
    };
    const V4 simpleValue{{linear(.1f),linear(.7f),linear(.3f),.4f*128/255.f}};
    expected=blend(simpleValue,expected);
    expected=blend({{linear(.8f),linear(.4f),linear(.2f),.5f}},expected);
    expected=blend(oracle(pbrFixture,eye(),{{.1,.1}},{{0,0,1}},{{1,0,0}},true,lighting,probe),expected);
    expected=blend(simpleValue,expected); checkPixel(image,expected,"three shader families preserve sorted alpha order and independent resource banks");
    std::cout<<"[PASS] Simple-Legacy-PBR-Simple native ordered tape and resource-bank rebinding"<<std::endl;
}
}
int main()
{
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"PBR alpha debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"PBR alpha DXGI factory");
    for(UINT n=0;factory->EnumAdapterByGpuPreference(n,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++n) {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc);
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) && SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    require(device!=nullptr,"PBR alpha hardware device"); Com<ID3D12InfoQueue> messages; require(SUCCEEDED(device.As(&messages)),"PBR debug queue");
    D3D12_COMMAND_QUEUE_DESC qd={}; Com<ID3D12CommandQueue> queue; require(SUCCEEDED(device->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue))),"PBR queue");
    pbr_alpha_test::shadingAndAlpha(device.Get(),queue.Get()); pbr_alpha_test::transformsAndFacing(device.Get(),queue.Get());
    pbr_alpha_test::lightsAndFog(device.Get(),queue.Get()); pbr_alpha_test::riggedAndAdmission(device.Get(),queue.Get());
    pbr_alpha_test::interleave(device.Get(),queue.Get());
    for(UINT64 n=0;n<messages->GetNumStoredMessages();++n) {
        SIZE_T bytes=0; messages->GetMessage(n,nullptr,&bytes); std::vector<unsigned char> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data()); require(SUCCEEDED(messages->GetMessage(n,message,&bytes)),"PBR debug message read");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION) {
            std::cerr<<message->pDescription<<std::endl; require(false,"PBR alpha D3D12 error/corruption");
        }
    }
    std::cout<<"[PASS] PBR alpha D3D12 debug layer: no errors/corruption"<<std::endl;
    return 0;
}
