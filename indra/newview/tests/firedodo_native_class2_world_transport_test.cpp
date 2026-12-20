// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Whole world class2 reflection fallback. Only original CPU images, authored
// geometry and linked GL state enter native producers. GL pixels are witnesses.
#pragma push_macro("main")
#undef main
#define main class2WorldUnusedMaterialSourceMain
#include "firedodo_native_impostor_material_alpha_post_transport_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_native_fullbright_shiny_scene.h"
#include "../firedodo_gl_particle_alpha_capture.h"
#include "../firedodo_gl_fullbright_shiny_capture.h"
#include "../firedodo_native_tree_renderer.h"
#include "../firedodo_native_terrain_renderer.h"

namespace class2_world_test {
namespace material=impostor_material_alpha_post_transport_test;
namespace base=impostor_test;
namespace bind=impostor_pbr_bind_test;
namespace oldLegacy=impostor_legacy_emissive_transport_test;
namespace attachment=impostor_simple_attachment_test;
namespace common=mesh_spatial_test;
namespace accepted=legacy_ssr_test;
namespace frozen=firedodo_native_test;
namespace gl=base::gl;
using namespace firedodo_native;
using Image=base::Image; using Pixel=base::Pixel;
constexpr unsigned side=base::side,caseCount=32;
static unsigned checks=0;
static void check(bool value,const char* message){++checks;require(value,message);}

static TerrainPbrLightingSnapshot environment(const ImpostorMaterialAlphaLighting& original) {
    TerrainPbrLightingSnapshot out; out.frame=801; out.class2CpuSky=true; out.probesEnabled=false;
    out.brdf=original.brdf; out.legacyLightFunc=original.legacyLightFunc;
    out.environmentTransform=original.environmentTransform;
    out.reflectionProbeAmbiance=original.reflectionProbeAmbiance;
    WaterProbeMip mip; mip.width=mip.height=64; mip.rgba.resize(64*64*24);
    for(unsigned face=0;face<6;++face)for(unsigned at=0;at<64*64*4;++at)
        mip.rgba[face*64*64*4+at]=original.skyFaces[face].mips[0].bytes[at]/255.f;
    check(original.skyFaces[0].revision<=std::numeric_limits<std::uint32_t>::max(),"original CPU cube revision is representable without truncation");
    check(out.radiance.capture(801,static_cast<std::uint32_t>(original.skyFaces[0].revision),original.skyFaces[0].resource,1,{mip})==WaterProbeCheck::Ready,
        "class2 world owns only the six unchanged original canonical CPU sky faces");
    check(out.validFor(801)&&out.hasClass2CpuSky()&&out.hasLegacyLightFunc(),"class2 original sky and analytic lookup profile validates without APIs");
    return out;
}
static std::array<float,16> inverseRow(const std::array<float,16>& column) {
    std::array<std::array<double,8>,4> a{};
    for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c){a[r][c]=column[r*4+c];a[r][c+4]=r==c?1:0;}
    for(unsigned c=0;c<4;++c){unsigned pivot=c;for(unsigned r=c+1;r<4;++r)if(std::fabs(a[r][c])>std::fabs(a[pivot][c]))pivot=r;
        check(std::fabs(a[pivot][c])>1e-12,"authored world projection is invertible");std::swap(a[pivot],a[c]);
        const double divisor=a[c][c];for(auto& x:a[c])x/=divisor;
        for(unsigned r=0;r<4;++r)if(r!=c){const auto factor=a[r][c];for(unsigned j=0;j<8;++j)a[r][j]-=factor*a[c][j];}}
    std::array<float,16> result{};for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c)result[c*4+r]=static_cast<float>(a[r][c+4]);return result;
}
static ImpostorMaterialAlphaLighting originalLighting(unsigned phase=0,bool classic=false) {
    auto result=material::lighting(); result.lighting.classicMode=classic?1.f:0.f;
    if(phase) result.environmentTransform={{0,0,1,0,1,0,-1,0,0}};
    return result;
}
static void writeLighting(std::ostream& file,const ImpostorMaterialAlphaLighting& value){
    file<<"{\"values\":";bind::array(file,material::lightValues(value));
    file<<",\"cubeResource\":"<<value.skyFaces[0].resource<<",\"cubeRevision\":"<<value.skyFaces[0].revision<<",\"cubeBytes\":[";
    bool first=true;for(const auto& face:value.skyFaces)for(const auto byte:face.mips[0].bytes){if(!first)file<<',';first=false;file<<static_cast<unsigned>(byte);}file<<']';
    for(unsigned role=0;role<2;++role){const auto& image=role?value.legacyLightFunc:value.brdf;std::vector<float> pixels(image.mips[0].bytes.size()/sizeof(float));std::memcpy(pixels.data(),image.mips[0].bytes.data(),image.mips[0].bytes.size());
        file<<(role?",\"lightFunc\":" : ",\"brdf\":");bind::array(file,pixels);}
    file<<",\"canonicalFaces\":6,\"size\":64,\"rawByteNormalized\":true,\"linearClampLOD0\":true,\"seamless\":true,\"owners\":3}";
}
static void cpu() {
    const auto original=originalLighting(); const auto value=environment(original);
    for(unsigned kind=0;kind<12;++kind){auto bad=value;
        if(kind==0)bad.frame=802;else if(kind==1)bad.probesEnabled=true;
        else if(kind==2)bad.maxProbeLod=1;else if(kind==3)bad.radianceScale=.9f;
        else if(kind==4)bad.irradianceScale=.9f;else if(kind==5)bad.reflectionProbeAmbiance=-.01f;
        else if(kind==6)bad.reflectionProbeAmbiance=10.01f;
        else if(kind==7)bad.reflectionProbeAmbiance=std::numeric_limits<float>::quiet_NaN();
        else if(kind==8)bad.environmentTransform[0]=std::numeric_limits<float>::infinity();
        else if(kind==9)bad.brdf.mips.clear();
        else {WaterProbeMip mip; mip.width=mip.height=kind==10?32u:64u; mip.rgba.assign(mip.width*mip.height*24,kind==10?0.f:.1234567f);
            check(bad.radiance.capture(801,1,110001,1,{mip})==WaterProbeCheck::Ready,"malformed class2 geometry still forms an independently valid generic cube");}
        check(!bad.validFor(801),"world class2 profile refuses stale, rendered-probe, format, byte-provenance, lookup and nonfinite policies");}
    auto none=value;none.class2CpuSky=false;none.radiance.clear();
    check(none.validFor(801)&&!none.hasEnvironment(),"explicit provider None retains its independent old contract");
    check(value.radiance.valueCount()==64*64*24&&pbrLightingProviderMode(value)==3,"owned six-face payload and explicit class2 provider mode retain exact original budgets");
    auto tooMany=value;WaterProbeMip large;large.width=large.height=128;large.rgba.assign(128*128*24,0);
    check(tooMany.radiance.capture(801,1,110001,1,{large})==WaterProbeCheck::Ready&&!tooMany.validFor(801),"generic cube cannot bypass class2 fixed64 and single-mip budget");
    std::cout<<"PASS class2 world CPU checks="<<checks<<" devices=0 GLContexts=0"<<std::endl;
}

struct Artifacts {
    std::filesystem::path folder;unsigned materialPairs=0,hdrPairs=0,controls=0;
    std::vector<std::string> paths,files;std::vector<unsigned> changed,glChanged,maskSuppressed;
    explicit Artifacts(std::filesystem::path out):folder(std::move(out)){
        check(!std::filesystem::exists(folder)&&std::filesystem::create_directories(folder),"new world evidence directory preserves failed attempts");}
    void image(const std::string& name,const Image& image){std::ofstream f(folder/(name+".f32"),std::ios::binary);
        for(const auto& p:image.planes)f.write(reinterpret_cast<const char*>(p.data()),sizeof(p));
        f.write(reinterpret_cast<const char*>(image.depth.data()),sizeof(image.depth));check(f.good(),"all original world material/HDR/D32 pixels saved before comparison");files.push_back(name+".f32");}
    void pair(const std::string& name,const Image& native,const Image& reference,bool hdr=false){image(name+"-native",native);image(name+"-gl",reference);
        for(unsigned p=0;p<4;++p)for(unsigned at=0;at<side*side;++at)for(unsigned c=0;c<4;++c){
            const float bound=hdr?.002f:(p<2?.0041f:(p==2?.00006f:.002f));
            if(!std::isfinite(native.planes[p][at][c])||!std::isfinite(reference.planes[p][at][c])||std::fabs(native.planes[p][at][c]-reference.planes[p][at][c])>=bound)
                std::cerr<<name<<" plane="<<p<<" pixel="<<at<<" channel="<<c<<" native="<<native.planes[p][at][c]<<" GL="<<reference.planes[p][at][c]<<" bound="<<bound<<std::endl;
            check(std::isfinite(native.planes[p][at][c])&&std::isfinite(reference.planes[p][at][c])&&std::fabs(native.planes[p][at][c]-reference.planes[p][at][c])<bound,"actual class2 world retains original material/HDR bounds at every original pixel");}
        for(unsigned at=0;at<side*side;++at)check(std::isfinite(native.depth[at])&&std::isfinite(reference.depth[at])&&std::fabs(native.depth[at]-reference.depth[at])<.00002f,
            "all original class2 world D32 pixels retain the established depth bound");
        hdr?++hdrPairs:++materialPairs;
    }
    void state(const std::string& name,const ImpostorMaterialAlphaLighting& input,const TerrainPbrLightingSnapshot& owned,const char* path,
        const std::vector<unsigned>& masks={},const std::vector<unsigned>& depthWrites={},float ambientOcclusion=1.f,int observedSpecularOcclusion=0,
        const std::vector<float>& observedAmbientOcclusion={}){
        std::ofstream f(folder/(name+"-state.json"));f<<std::setprecision(std::numeric_limits<float>::max_digits10)<<"{\"path\":"<<std::quoted(path)<<",\"sImpostorRender\":false,\"sShadowRender\":false,\"lighting\":";
        writeLighting(f,input);f<<",\"nativeProviderMode\":"<<pbrLightingProviderMode(owned)<<",\"inverseProjection\":";bind::array(f,owned.inverseProjection);
        f<<",\"colorMasks\":";bind::array(f,masks);f<<",\"depthWrites\":";bind::array(f,depthWrites);
        f<<",\"nativeSpecularOcclusion\":"<<(owned.specularOcclusion?"true":"false")<<",\"actualSpecularOcclusion\":"<<observedSpecularOcclusion<<",\"ambientOcclusion\":";
        bind::array(f,std::vector<float>(side*side,ambientOcclusion));f<<",\"actualAmbientOcclusion\":";
        bind::array(f,observedAmbientOcclusion.empty()?std::vector<float>(side*side,1.f):observedAmbientOcclusion);
        f<<",\"actualHasSSAO\":true,\"actualLightMapUnit\":10}\n";check(f.good(),"original world lighting/matrix and physical state tape saved");
        files.push_back(name+"-state.json");paths.push_back(path);
    }
    void report(const char* renderer);
};
static Image raw(const common::Scene& scene){Image out;out.planes=scene.planes;out.depth=scene.depth;return out;}
static Image hdr(const std::array<Pixel,side*side>& color,const std::array<float,side*side>& depth){Image out;out.planes[0]=color;out.depth=depth;return out;}
template<class Producer>static std::unique_ptr<common::Scene> adopt(ID3D12Device* device,ID3D12CommandQueue* queue,Producer& producer,TerrainPbrLightingSnapshot pbr,std::uint32_t coverage){
    auto result=std::make_unique<common::Scene>();result->pbr=std::move(pbr);TerrainOutputSnapshot output;
    check(SUCCEEDED(producer.snapshot(output)),"actual world GBuffer owns all original material and depth resources");
    auto reads=std::make_unique<std::array<CloudReadback,4>>();CloudReadback depth;
    for(unsigned role=0;role<4;++role)check(SUCCEEDED((*reads)[role].create(device,producer.output(role),side,side))&&SUCCEEDED((*reads)[role].record(producer.readbackCommands(),producer.output(role))),"original world typed GBuffer readback");
    check(SUCCEEDED(depth.create(device,producer.depthOutput(),side,side))&&SUCCEEDED(depth.record(producer.readbackCommands(),producer.depthOutput())),"original world D32 readback");
    check(SUCCEEDED(producer.submit())&&SUCCEEDED(producer.wait(30000)),"independent original world geometry producer fence retires");
    for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){for(unsigned role=0;role<4;++role)check(SUCCEEDED((*reads)[role].copyRgbaPixel(x,y,result->planes[role][y*side+x])),"retired original GBuffer pixels");check(SUCCEEDED(depth.copyR32fPixel(x,y,result->depth[y*side+x])),"retired original D32 pixels");}
    TerrainSceneFrameOwner owner;TerrainSceneInput input;Frame frame;frame.number=801;frame.reset=Reset::FirstFrame;
    check(owner.adopt(std::move(output),frame,{side,side},input,coverage),"same-frame world GBuffer adoption preserves typed ownership");
    CloudCommandContext command;check(SUCCEEDED(command.create(device,queue))&&SUCCEEDED(command.begin())&&SUCCEEDED(result->native.record(device,command.list(),input))&&SUCCEEDED(command.submit())&&SUCCEEDED(command.wait(30000)),"actual native world copied GBuffer outlives original producer");return result;
}

struct Oracle {
    base::Oracle& stock;material::Oracle linked;bind::Oracle pbr;
    struct Observation:avatar_test::Api{PFNGLGETVERTEXATTRIBIVPROC glGetVertexAttribiv=gl::entry<PFNGLGETVERTEXATTRIBIVPROC>("glGetVertexAttribiv");}observation;
    GLuint soften=0;std::array<GLuint,4> ordinary{};GLuint avatarAlpha=0,fullbright=0;std::array<GLuint,2> shiny{};std::array<GLuint,3> landscape{};
    int observedSpecularOcclusion=0;
    std::vector<float> observedAmbientOcclusion;
    explicit Oracle(base::Oracle& owner):stock(owner),linked(owner),pbr(owner){compile();}
    static std::string prefix(){auto out=alpha_ssr_test::Stock::prefix()+"#undef SSR\n#define HAS_EMISSIVE 1\n";
        const auto at=out.find("#define MAX_JOINTS_PER_MESH_OBJECT 2");check(at!=std::string::npos,"world palette bound is explicit");out.replace(at,std::strlen("#define MAX_JOINTS_PER_MESH_OBJECT 2"),"#define MAX_JOINTS_PER_MESH_OBJECT 110");return out;}
    void providers(GLuint program,const std::string& macros,bool vertex=false){
        const auto stage=vertex?GL_VERTEX_SHADER:GL_FRAGMENT_SHADER;
        const auto pre=macros+(vertex?"#define VERTEX_SHADER 1\n":"#define FRAGMENT_SHADER 1\n");
        if(vertex){for(const char* file:{"class1/windlight/atmosphericsVarsV.glsl","class1/windlight/atmosphericsHelpersV.glsl","class1/environment/srgbF.glsl","class1/windlight/atmosphericsFuncs.glsl","class1/windlight/atmosphericsV.glsl"})stock.attach(program,stage,pre+alpha_ssr_test::sourceFile(file));}
        else for(const char* file:{"class1/deferred/globalF.glsl","class1/environment/srgbF.glsl","class1/windlight/atmosphericsVarsF.glsl","class1/windlight/atmosphericsHelpersF.glsl","class1/windlight/gammaF.glsl","class1/windlight/atmosphericsFuncs.glsl","class1/windlight/atmosphericsF.glsl","class1/environment/waterFogF.glsl","class1/deferred/deferredUtil.glsl","class1/deferred/screenSpaceReflUtil.glsl","class2/deferred/reflectionProbeF.glsl"})stock.attach(program,stage,pre+alpha_ssr_test::sourceFile(file));
    }
    void compile();
    void lighting(GLuint program,const ImpostorMaterialAlphaLighting& input){
        auto dummy=material::authored(false,false,3,0);linked.prepare(dummy,input);stock.program=program;stock.api.glUseProgram(program);
        const auto& l=input.lighting;const auto& f=input.atmosphere;
        stock.api.glUniform1i(stock.api.glGetUniformLocation(program,"classic_mode"),l.classicMode>.5f?1:0);stock.api.glUniform1i(stock.api.glGetUniformLocation(program,"sun_up_factor"),1);
        for(const char* name:{"sun_dir","moon_dir"})linked.v3(name,l.lightDirection);linked.v3("lightnorm",l.lightNorm);
        for(const char* name:{"sunlight_color","moonlight_color"})linked.v3(name,l.sunlight);
        linked.v3("ambient_color",l.ambient);linked.v3("blue_density",l.blueDensity);linked.v3("blue_horizon",f.blueHorizon);linked.v3("glow",f.glow);
        stock.f("haze_density",l.hazeDensity);stock.f("cloud_shadow",l.cloudShadow);stock.f("density_multiplier",l.densityMultiplier);stock.f("max_y",l.maxY);
        stock.f("sky_sunlight_scale",l.skySunlightScale);stock.f("sky_ambient_scale",l.skyAmbientScale);stock.f("haze_horizon",f.hazeHorizon);stock.f("distance_multiplier",f.distanceMultiplier);
        stock.f("sun_moon_glow_factor",f.sunMoonGlowFactor);stock.f("sky_hdr_scale",f.skyHdrScale);stock.f("mirror_flag",0);stock.f("reflection_probe_ambiance",input.reflectionProbeAmbiance);
        stock.api.glUniformMatrix3fv(stock.api.glGetUniformLocation(program,"env_mat"),1,GL_TRUE,input.environmentTransform.data());
        linked.texture("environmentMap",6,linked.cube(input),GL_TEXTURE_CUBE_MAP);linked.texture("brdfLut",8,linked.upload(input.brdf));
        linked.texture("lightFunc",9,linked.upload(input.legacyLightFunc));glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        const std::array<float,4> plane{{0,0,0,1}};stock.vec4(stock.api.glGetUniformLocation(program,"waterPlane"),1,plane.data());
        stock.vec4(stock.api.glGetUniformLocation(program,"waterFogColor"),1,f.waterFogColor.data());stock.f("waterFogDensity",f.waterFogDensity);stock.f("waterFogKS",f.waterFogKS);
        LLPipeline::sShadowRender=LLPipeline::sImpostorRender=false;
    }
    std::unique_ptr<Image> deferred(const Image& source,const TerrainPbrLightingSnapshot& env,const ImpostorMaterialAlphaLighting& input,float ambientOcclusion=1.f){
        // Allocate targets before installing source textures: construction uses
        // the active texture unit and must not replace a witnessed input.
        base::GlTargets target(stock,false);
        lighting(soften,input);const auto pre=prefix();(void)pre;
        auto inverse=env.inverseProjection;for(unsigned c=0;c<4;++c){inverse[8+c]=env.inverseProjection[8+c]*.5f;inverse[12+c]=env.inverseProjection[8+c]*.5f+env.inverseProjection[12+c];}
        stock.matrix(stock.api.glGetUniformLocation(soften,"inv_proj"),1,GL_FALSE,inverse.data());
        const std::array<float,2> resolution{{float(side),float(side)}};stock.vec2(stock.api.glGetUniformLocation(soften,"screen_res"),1,resolution.data());
        for(const char* name:{"volumetric_rays","use_ssgi","use_sss","use_water_caustics","use_cloud_shadows","use_contact_shadows"})stock.api.glUniform1i(stock.api.glGetUniformLocation(soften,name),0);
        const auto specularLocation=stock.api.glGetUniformLocation(soften,"use_specular_occlusion");check(specularLocation>=0,"actual class2 specular occlusion branch remains linked");
        stock.api.glUniform1i(specularLocation,env.specularOcclusion?1:0);stock.observation.glGetUniformiv(soften,specularLocation,&observedSpecularOcclusion);
        check(observedSpecularOcclusion==(env.specularOcclusion?1:0),"actual stock and native saved specular-occlusion flags agree");
        stock.f("ssao_irradiance_scale",input.lighting.ssaoIrradianceScale);stock.f("ssao_irradiance_max",input.lighting.ssaoIrradianceMax);
        const float diagonal=(input.lighting.ssaoEffectValue+2*input.lighting.ssaoEffectSaturation)/3,offDiagonal=(input.lighting.ssaoEffectValue-input.lighting.ssaoEffectSaturation)/3;
        const std::array<float,9> effect{{diagonal,offDiagonal,offDiagonal,offDiagonal,diagonal,offDiagonal,offDiagonal,offDiagonal,diagonal}};
        stock.api.glUniformMatrix3fv(stock.api.glGetUniformLocation(soften,"ssao_effect_mat"),1,GL_TRUE,effect.data());
        std::array<GLuint,6> textures{};glGenTextures(6,textures.data());
        for(unsigned role=0;role<6;++role){const unsigned unit=role==5?10u:role;stock.api.glActiveTexture(GL_TEXTURE0+unit);glBindTexture(GL_TEXTURE_2D,textures[role]);
            if(role<4){std::vector<Pixel> values(side*side);for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x)values[(side-1-y)*side+x]=source.planes[role][y*side+x];
                glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,side,side,0,GL_RGBA,GL_FLOAT,values.data());}
            else if(role==4){std::vector<float> values(side*side);for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x)values[(side-1-y)*side+x]=source.depth[y*side+x];glTexImage2D(GL_TEXTURE_2D,0,GL_R32F,side,side,0,GL_RED,GL_FLOAT,values.data());}
            else{std::vector<Pixel> values(side*side,Pixel{{1,ambientOcclusion,1,1}});glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,side,side,0,GL_RGBA,GL_FLOAT,values.data());}
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            stock.api.glUniform1i(stock.api.glGetUniformLocation(soften,std::array<const char*,6>{{"diffuseRect","specularRect","normalMap","emissiveRect","depthMap","lightMap"}}[role]),static_cast<GLint>(unit));}
        GLint lightMapUnit=0;const auto lightMapLocation=stock.api.glGetUniformLocation(soften,"lightMap");check(lightMapLocation>=0,"actual HAS_SSAO lightMap input remains active");
        stock.observation.glGetUniformiv(soften,lightMapLocation,&lightMapUnit);check(lightMapUnit==10,"actual original AO input uses its witnessed lightMap unit");
        stock.api.glActiveTexture(GL_TEXTURE0+lightMapUnit);std::vector<Pixel> observed(side*side);glGetTexImage(GL_TEXTURE_2D,0,GL_RGBA,GL_FLOAT,observed.data());observedAmbientOcclusion.clear();
        for(const auto& pixel:observed){check(pixel==Pixel{{1,ambientOcclusion,1,1}},"actual stock lightMap preserves every original CPU AO input texel");observedAmbientOcclusion.push_back(pixel[1]);}
        target.bind();glDrawBuffer(GL_COLOR_ATTACHMENT0);glDisable(GL_DEPTH_TEST);glDisable(GL_BLEND);glDisable(GL_CULL_FACE);glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
        glDrawArrays(GL_TRIANGLES,0,3);auto out=std::make_unique<Image>();out->planes[0]=target.read().planes[0];out->depth=source.depth;glDeleteTextures(6,textures.data());return out;
    }
    ~Oracle(){stock.api.glUseProgram(0);for(auto program:ordinary)stock.api.glDeleteProgram(program);for(auto program:shiny)stock.api.glDeleteProgram(program);for(auto program:landscape)stock.api.glDeleteProgram(program);for(auto program:{soften,avatarAlpha,fullbright})stock.api.glDeleteProgram(program);}
};
void Oracle::compile(){
    const auto macros=prefix();soften=stock.api.glCreateProgram();
    stock.attach(soften,GL_VERTEX_SHADER,"#version 420 core\nout vec2 vary_fragcoord;void main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);vary_fragcoord=p;gl_Position=vec4(p*2-1,0,1);}");
    const auto softenMacros=macros+"#define HAS_SSAO 1\n";providers(soften,softenMacros);stock.attach(soften,GL_FRAGMENT_SHADER,softenMacros+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile("class1/deferred/gbufferUtil.glsl"));
    stock.attach(soften,GL_FRAGMENT_SHADER,softenMacros+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile("class3/deferred/softenLightF.glsl"));
    stock.outputLocation(soften,0,"frag_color");stock.link(soften,"actual complete stock softenLightF main links class2 provider and all original GBuffer/atmosphere helpers");
    for(unsigned kind=0;kind<3;++kind){const auto program=stock.api.glCreateProgram();landscape[kind]=program;
        if(kind==2)stock.attach(program,GL_VERTEX_SHADER,macros+alpha_ssr_test::sourceFile("class1/objects/nonindexedTextureV.glsl"));
        stock.attach(program,GL_VERTEX_SHADER,macros+alpha_ssr_test::sourceFile(std::array<const char*,3>{{"class1/deferred/terrainV.glsl","class1/deferred/treeV.glsl","class1/deferred/diffuseV.glsl"}}[kind]));
        stock.attach(program,GL_FRAGMENT_SHADER,macros+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile("class1/deferred/globalF.glsl"));
        stock.attach(program,GL_FRAGMENT_SHADER,macros+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile(std::array<const char*,3>{{"class1/deferred/terrainF.glsl","class1/deferred/treeF.glsl","class1/deferred/diffuseAlphaMaskF.glsl"}}[kind]));
        stock.outputLocation(program,0,"frag_data");stock.link(program,"complete actual stock legacy terrain/classic tree/grass geometry programs");}
    for(unsigned kind=0;kind<8;++kind){const bool avatar=kind==4,fb=kind==5,shine=kind>=6,weighted=(kind&1)!=0;
        const auto p=stock.api.glCreateProgram();const bool indexed=kind<4&&(kind&2)!=0;
        auto permutation=macros+"#define HAS_ALPHA_MASK 1\n";
        if(!avatar)permutation+="#define USE_VERTEX_COLOR 1\n";
        permutation+=indexed?"#define USE_INDEXED_TEX 1\n":"#define USE_DIFFUSE_TEX 1\n";
        if(avatar)permutation+="#define IS_AVATAR_SKIN 1\n";else if(weighted&&!fb)permutation+="#define HAS_SKIN 1\n";
        if(fb)permutation+="#define IS_ALPHA 1\n";
        providers(p,permutation,true);providers(p,permutation);
        stock.attach(p,GL_VERTEX_SHADER,permutation+alpha_ssr_test::sourceFile(indexed?"class1/objects/indexedTextureV.glsl":"class1/objects/nonindexedTextureV.glsl"));
        if(avatar)stock.attach(p,GL_VERTEX_SHADER,permutation+alpha_ssr_test::sourceFile("class1/avatar/avatarSkinV.glsl"));
        else if(weighted&&!fb)stock.attach(p,GL_VERTEX_SHADER,permutation+alpha_ssr_test::sourceFile("class1/avatar/objectSkinV.glsl"));
        stock.attach(p,GL_VERTEX_SHADER,permutation+alpha_ssr_test::sourceFile(shine?"class1/deferred/fullbrightShinyV.glsl":(fb?"class1/deferred/fullbrightV.glsl":"class1/deferred/alphaV.glsl")));
        const std::string lookup=indexed?"#define HAS_DIFFUSE_LOOKUP 1\nflat in int vary_texture_index;uniform sampler2D tex0,tex1;vec4 diffuseLookup(vec2 uv){if(vary_texture_index==0)return texture(tex0,uv);if(vary_texture_index==1)return texture(tex1,uv);return vec4(1,0,1,1);}\n":"";
        stock.attach(p,GL_FRAGMENT_SHADER,permutation+"#define FRAGMENT_SHADER 1\n"+lookup+alpha_ssr_test::sourceFile(shine?"class3/deferred/fullbrightShinyF.glsl":(fb?"class1/deferred/fullbrightF.glsl":"class2/deferred/alphaF.glsl")));
        stock.outputLocation(p,0,"frag_color");stock.link(p,"complete unchanged WORLD ordinary/particle/avatar/fullbright/shiny shader with actual class2 provider");
        if(kind<4)ordinary[kind]=p;else if(avatar)avatarAlpha=p;else if(fb)fullbright=p;else shiny[kind-6]=p;
    }
}

static std::unique_ptr<TerrainLightingDiagnosticFrame> nativeDeferred(ID3D12Device* device,ID3D12CommandQueue* queue,const common::Scene& scene,
    const ImpostorMaterialAlphaLighting& light,Image& image,bool simple=false,float ambientOcclusion=1.f){
    auto out=std::make_unique<TerrainLightingDiagnosticFrame>();CloudCommandContext command;std::string diagnostic;
    check(SUCCEEDED(command.create(device,queue))&&SUCCEEDED(command.begin()),"native world deferred private commands");
    TerrainAmbientOcclusionSnapshot ao;ao.extent={side,side};ao.texels.assign(side*side,ambientOcclusion);
    const auto hr=out->record(device,command.list(),scene.native,light.lighting,&diagnostic,nullptr,&ao,nullptr,nullptr,nullptr,&scene.pbr,!simple,
        nullptr,nullptr,nullptr,nullptr,nullptr,{},nullptr,nullptr,simple,false);
    if(FAILED(hr))std::cerr<<"world deferred "<<diagnostic<<" hr="<<std::hex<<hr<<std::dec<<std::endl;
    check(SUCCEEDED(hr)&&out->valid()&&!out->spatialProbesEnabled()&&!out->ssrEnabled(),"actual native class2 world deferred records without class3 probes/SSR/imported lighting");
    CloudReadback read;check(SUCCEEDED(read.create(device,out->color(),side,side))&&SUCCEEDED(read.record(command.list(),out->color())),"native world HDR readback");
    check(SUCCEEDED(command.submit())&&SUCCEEDED(command.wait(30000)),"native world class2 consumer fence owns original assets");
    image=hdr(common::readImage(read),scene.depth);return out;
}

static std::unique_ptr<common::Scene> pbrProducer(ID3D12Device* device,ID3D12CommandQueue* queue,Oracle& oracle,
    bind::Input& input,const bind::Captured& observed,TerrainPbrLightingSnapshot env){
    auto source=input.geometry.source(391001);source.material=observed.material;source.textureMatrix=observed.animation;source.skinned=input.weighted;
    for(unsigned role=0;role<4;++role){const auto found=oracle.pbr.images.find(observed.textures[role]);check(found!=oracle.pbr.images.end(),"world PBR actual binding resolves only independently owned original image bytes");source.textures[role]=found->second;}
    PbrMeshSnapshot snapshot;check(snapshot.capture({801,1,391002,1},&source,1,nullptr,input.masked?PbrMeshMode::AlphaMask:PbrMeshMode::Opaque)==GrassCheck::Ready,"actual world PBR linked factors/images/animation form an owned native packet");
    GrassFrameView view;view.width=view.height=side;view.matrices={observed.pose};TerrainPipelineConfig config;config.layout=CloudTargetLayout::ViewerHDR;config.emissive=true;config.colorFormat=DXGI_FORMAT_R8G8B8A8_UNORM;
    auto producer=std::make_unique<PbrMeshRenderer>();std::string diagnostic;const auto start=accepted::info->GetNumStoredMessages();
    check(SUCCEEDED(producer->create(device,queue,config,snapshot,&diagnostic)),diagnostic.empty()?"world PBR four-target producer":diagnostic.c_str());base::samplerSpans.emplace_back(start,accepted::info->GetNumStoredMessages());
    const auto clear=accepted::info->GetNumStoredMessages();check(SUCCEEDED(producer->record(snapshot,view)),"actual world PBR original geometry records");base::clearSpans.emplace_back(clear,accepted::info->GetNumStoredMessages());
    snapshot={};view={};return adopt(device,queue,*producer,std::move(env),Opaque|Pbr|(input.masked?Alpha:0u));
}
static std::unique_ptr<common::Scene> legacyProducer(ID3D12Device* device,ID3D12CommandQueue* queue,const oldLegacy::Input& input,TerrainPbrLightingSnapshot env){
    auto snapshot=input.geometry.capture(801,input.weighted());GrassFrameView view;view.width=view.height=side;view.matrices={input.pose};
    auto producer=std::make_unique<LegacyMaterialRenderer>();std::string diagnostic;const auto start=accepted::info->GetNumStoredMessages();
    check(SUCCEEDED(producer->create(device,queue,frozen::legacyConfig(CloudTargetLayout::ViewerHDR),snapshot,&diagnostic)),"world legacy four-target producer");base::samplerSpans.emplace_back(start,accepted::info->GetNumStoredMessages());
    const auto clear=accepted::info->GetNumStoredMessages();check(SUCCEEDED(producer->record(snapshot,view)),"world legacy original maps, UV and palette record");base::clearSpans.emplace_back(clear,accepted::info->GetNumStoredMessages());snapshot={};view={};return adopt(device,queue,*producer,std::move(env),Opaque|(input.masked()?Alpha:0u));
}
static std::unique_ptr<Image> simpleGeometry(base::Oracle& stock,material::Oracle& images,const simple_shiny_test::Fixture& input,bool indexed){
    base::GlTargets target(stock,false,GL_RGBA8);
    stock.program=stock.geometryPrograms[(input.rigged?1u:0u)+(indexed?2u:0u)];stock.api.glUseProgram(stock.program);const auto program=stock.program;
    auto clip=input.pose.modelViewProjection;for(unsigned c=0;c<4;++c)clip[8+c]=2*input.pose.modelViewProjection[8+c]-input.pose.modelViewProjection[12+c];
    for(const char* name:{"modelview_projection_matrix","projection_matrix"})stock.matrix(stock.api.glGetUniformLocation(program,name),1,GL_TRUE,clip.data());
    stock.matrix(stock.api.glGetUniformLocation(program,"modelview_matrix"),1,GL_TRUE,input.pose.modelView.data());stock.matrix(stock.api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,input.animation.data());
    std::array<float,9> normal{};for(unsigned r=0;r<3;++r)for(unsigned c=0;c<3;++c)normal[r*3+c]=input.pose.normalTransform[r*4+c];stock.api.glUniformMatrix3fv(stock.api.glGetUniformLocation(program,"normal_matrix"),1,GL_TRUE,normal.data());
    if(input.rigged)stock.palette(stock.api.glGetUniformLocation(program,"matrixPalette"),static_cast<GLsizei>(input.pose.skin.joints.size()),GL_FALSE,input.pose.skin.joints[0].data());
    const auto name=images.upload(input.image);images.texture(indexed?"tex1":"diffuseMap",indexed?1u:0u,name);if(indexed)images.texture("tex0",0,name);
    struct Vertex{GrassVertex value;std::int32_t texture=1;};std::array<Vertex,6> vertices{};for(unsigned at=0;at<6;++at)vertices[at].value=input.vertices[input.indices[at]];
    GLuint buffer=0;stock.api.glGenBuffers(1,&buffer);stock.api.glBindVertexArray(stock.vao);stock.api.glBindBuffer(GL_ARRAY_BUFFER,buffer);stock.api.glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices.data(),GL_STATIC_DRAW);
    std::vector<GLuint> enabled;const auto field=[&](const char* key,unsigned count,GLenum type,bool normalized,std::size_t offset){const auto at=stock.attribute(program,key);if(at<0)return;stock.enable(at);stock.pointer(at,count,type,normalized?GL_TRUE:GL_FALSE,sizeof(Vertex),reinterpret_cast<const void*>(offset));enabled.push_back(at);};
    field("position",3,GL_FLOAT,false,offsetof(Vertex,value)+offsetof(GrassVertex,position));field("normal",3,GL_FLOAT,false,offsetof(Vertex,value)+offsetof(GrassVertex,normal));field("texcoord0",2,GL_FLOAT,false,offsetof(Vertex,value)+offsetof(GrassVertex,uv));field("diffuse_color",4,GL_UNSIGNED_BYTE,true,offsetof(Vertex,value)+offsetof(GrassVertex,color));field("weight4",4,GL_FLOAT,false,offsetof(Vertex,value)+offsetof(GrassVertex,weights));
    const auto at=stock.attribute(program,"texture_index");if(at>=0){stock.enable(at);gl::entry<PFNGLVERTEXATTRIBIPOINTERPROC>("glVertexAttribIPointer")(at,1,GL_INT,sizeof(Vertex),reinterpret_cast<const void*>(offsetof(Vertex,texture)));enabled.push_back(at);}
    target.bind();glDrawArrays(GL_TRIANGLES,0,6);auto out=std::unique_ptr<Image>(new Image(target.read()));
    for(auto location:enabled)stock.disable(location);stock.api.glDeleteBuffers(1,&buffer);return out;
}
struct DeferredCase {
    std::unique_ptr<common::Scene> scene;std::unique_ptr<Image> reference;
    ImpostorMaterialAlphaLighting light;std::string path;bool simple=false;float ambientOcclusion=1.f;
};
static std::unique_ptr<DeferredCase> landscapeCase(unsigned kind,Oracle& oracle,ID3D12Device* device,ID3D12CommandQueue* queue){
    base::GlTargets target(oracle.stock,false,GL_RGBA8);
    auto result=std::make_unique<DeferredCase>();result->light=originalLighting(kind&1);auto env=environment(result->light);env.inverseProjection=inverseRow(attachment::projection());
    struct Vertex{std::array<float,3> position,normal;std::array<float,2> uv,blend;std::array<std::uint8_t,4> color;};
    std::array<Vertex,4> vertices{};const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    for(unsigned i=0;i<4;++i){auto& v=vertices[i];v.position={{i>=2?2.5f:-2.5f,(i&1)?2.5f:-2.5f,-2.8f}};v.normal={{0,0,1}};v.uv={{i>=2?1.f:0.f,(i&1)?1.f:0.f}};v.blend={{1.5f,.5f}};v.color={{128,255,64,255}};}
    auto image=frozen_pbr::texture(120501,{{.31f,.62f,.23f,.1f},{.81f,.17f,.42f,.8f},{.19f,.35f,.74f,1},{.71f,.53f,.11f,.9f}},2,2);
    const auto program=oracle.landscape[kind];auto& stock=oracle.stock;stock.program=program;stock.api.glUseProgram(program);auto clip=attachment::projection();for(unsigned c=0;c<4;++c)clip[8+c]=2*clip[8+c]-clip[12+c];
    const auto identity=attachment::identity();stock.matrix(stock.api.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_TRUE,clip.data());stock.matrix(stock.api.glGetUniformLocation(program,"modelview_matrix"),1,GL_TRUE,identity.data());stock.matrix(stock.api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,identity.data());
    const std::array<float,9> normal{{1,0,0,0,1,0,0,0,1}};stock.api.glUniformMatrix3fv(stock.api.glGetUniformLocation(program,"normal_matrix"),1,GL_TRUE,normal.data());stock.f("minimum_alpha",.5f);stock.f("mirror_flag",0);
    std::array<TerrainTexture,5> terrainImages;TerrainMaterialState material;
    if(kind==0){for(unsigned role=0;role<5;++role){const auto tex=frozen_pbr::texture(120510+role,{Pixel{{role==0?.83f:.13f,role==1?.71f:.27f,role==2?.67f:.19f,role==4?.37f:1.f}}});
            auto& value=terrainImages[role];value.resource=tex.resource;value.role=static_cast<TerrainTextureRole>(role);value.format=TerrainTextureFormat::LinearRGBA32F;value.filter=TerrainTextureFilter::Point;value.u=value.v=TerrainTextureWrap::Clamp;value.mips={{1,1,tex.mips[0].bytes}};value.revision=terrainTextureContentRevision(value);
            oracle.linked.texture(std::array<const char*,5>{{"detail_0","detail_1","detail_2","detail_3","alpha_ramp"}}[role],role,oracle.linked.upload(tex));}
        const std::array<float,4> plane{};stock.vec4(stock.api.glGetUniformLocation(program,"object_plane_s"),1,plane.data());stock.vec4(stock.api.glGetUniformLocation(program,"object_plane_t"),1,plane.data());}
    else oracle.linked.texture("diffuseMap",7,oracle.linked.upload(image));
    GLuint vertexBuffer=0,indexBuffer=0;stock.api.glGenBuffers(1,&vertexBuffer);stock.api.glGenBuffers(1,&indexBuffer);stock.api.glBindVertexArray(stock.vao);stock.api.glBindBuffer(GL_ARRAY_BUFFER,vertexBuffer);stock.api.glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices.data(),GL_STATIC_DRAW);stock.api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,indexBuffer);stock.api.glBufferData(GL_ELEMENT_ARRAY_BUFFER,sizeof(indices),indices.data(),GL_STATIC_DRAW);
    std::vector<GLuint> enabled;const auto bindField=[&](const char* name,unsigned count,GLenum type,bool normalized,std::size_t offset){const auto location=stock.attribute(program,name);if(location<0)return;stock.enable(location);stock.pointer(location,count,type,normalized?GL_TRUE:GL_FALSE,sizeof(Vertex),reinterpret_cast<const void*>(offset));enabled.push_back(location);};
    bindField("position",3,GL_FLOAT,false,offsetof(Vertex,position));bindField("normal",3,GL_FLOAT,false,offsetof(Vertex,normal));bindField("texcoord0",2,GL_FLOAT,false,offsetof(Vertex,uv));bindField("texcoord1",2,GL_FLOAT,false,offsetof(Vertex,blend));bindField("diffuse_color",4,GL_UNSIGNED_BYTE,true,offsetof(Vertex,color));
    target.bind();glDrawElements(GL_TRIANGLES,6,GL_UNSIGNED_INT,nullptr);result->reference=std::unique_ptr<Image>(new Image(target.read()));for(auto at:enabled)stock.disable(at);stock.api.glDeleteBuffers(1,&vertexBuffer);stock.api.glDeleteBuffers(1,&indexBuffer);
    auto config=frozen::legacyConfig(CloudTargetLayout::ViewerHDR);std::string diagnostic;const auto start=accepted::info->GetNumStoredMessages();
    if(kind==0){std::array<TerrainVertex,4> sourceVertices{};for(unsigned i=0;i<4;++i){sourceVertices[i].position=vertices[i].position;sourceVertices[i].normal=vertices[i].normal;sourceVertices[i].uv1=vertices[i].blend;}
        TerrainDrawSource draw;draw.resource=120520;draw.revision=1;draw.vertices=sourceVertices.data();draw.vertexCount=4;draw.indices=indices.data();draw.indexCount=draw.selectedIndexCount=6;
        TerrainSnapshot snapshot;check(snapshot.capture({801,1,120521,1},material,terrainImages.data(),terrainImages.size(),&draw,1)==TerrainCheck::Ready,"original typed legacy terrain owns five actual detail/ramp images");
        TerrainFrameView view;view.width=view.height=side;TerrainDrawMatrices pose;pose.modelViewProjection=attachment::projection();pose.modelView=pose.normalTransform=identity;view.matrices={pose};
        auto producer=std::make_unique<TerrainRenderer>();check(SUCCEEDED(producer->create(device,queue,config,snapshot,&diagnostic)),diagnostic.empty()?"actual class2 terrain producer":diagnostic.c_str());base::samplerSpans.emplace_back(start,accepted::info->GetNumStoredMessages());const auto clear=accepted::info->GetNumStoredMessages();check(SUCCEEDED(producer->record(snapshot,view)),"actual world terrain detail/ramp source records");base::clearSpans.emplace_back(clear,accepted::info->GetNumStoredMessages());result->scene=adopt(device,queue,*producer,env,Opaque|Terrain);result->path="deferred-terrain";
    }else if(kind==1){std::array<TreeVertex,4> sourceVertices{};for(unsigned i=0;i<4;++i){sourceVertices[i].position=vertices[i].position;sourceVertices[i].normal=vertices[i].normal;sourceVertices[i].uv=vertices[i].uv;}
        TreeDrawSource draw;draw.resource=120530;draw.revision=1;draw.vertices=sourceVertices.data();draw.vertexCount=4;draw.indices=indices.data();draw.indexCount=6;draw.model=draw.previousModel=identity;
        TreeGeometrySnapshot geometry;TreeIdentity stamp{801,1,120531,1};check(geometry.capture(stamp,&draw,1)==TreeCheck::Ready,"actual classic tree original indexed geometry");TreeSnapshot snapshot;check(snapshot.capture(stamp,TreeMaterialState{},image,geometry)==TreeCheck::Ready,"actual classic tree original image and cutoff");
        TreeFrameView view;view.width=view.height=side;TreeDrawMatrices pose;pose.modelViewProjection=attachment::projection();pose.modelView=identity;pose.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};view.matrices={pose};
        auto producer=std::make_unique<TreeRenderer>();check(SUCCEEDED(producer->create(device,queue,config,snapshot,&diagnostic)),"actual classic tree class2 fixture producer");base::samplerSpans.emplace_back(start,accepted::info->GetNumStoredMessages());const auto clear=accepted::info->GetNumStoredMessages();check(SUCCEEDED(producer->record(snapshot,view)),"actual world tree source records");base::clearSpans.emplace_back(clear,accepted::info->GetNumStoredMessages());result->scene=adopt(device,queue,*producer,env,Opaque|Alpha);result->path="deferred-tree";
    }else{std::array<GrassVertex,4> sourceVertices{};for(unsigned i=0;i<4;++i){sourceVertices[i].position=vertices[i].position;sourceVertices[i].normal=vertices[i].normal;sourceVertices[i].uv=vertices[i].uv;sourceVertices[i].color=vertices[i].color;}
        GrassDrawSource draw;draw.resource=120540;draw.revision=1;draw.vertices=sourceVertices.data();draw.vertexCount=4;draw.indices=indices.data();draw.indexCount=6;draw.texture=&image;draw.textureMatrix=identity;draw.alphaCutoff=.5f;
        GrassSnapshot snapshot;check(snapshot.capture({801,1,120541,1},&draw,1)==GrassCheck::Ready,"actual world grass alpha-mask original geometry/image");GrassFrameView view;view.width=view.height=side;GrassDrawMatrices pose;pose.modelViewProjection=attachment::projection();pose.modelView=identity;pose.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};view.matrices={pose};
        auto producer=std::make_unique<GrassRenderer>();check(SUCCEEDED(producer->create(device,queue,config,snapshot,&diagnostic)),"actual world grass alpha-mask producer");base::samplerSpans.emplace_back(start,accepted::info->GetNumStoredMessages());const auto clear=accepted::info->GetNumStoredMessages();check(SUCCEEDED(producer->record(snapshot,view)),"actual world grass original mask source records");base::clearSpans.emplace_back(clear,accepted::info->GetNumStoredMessages());result->scene=adopt(device,queue,*producer,env,Opaque|Alpha);result->path="deferred-grass";
    }
    return result;
}
static std::unique_ptr<DeferredCase> deferredCase(unsigned at,Oracle& oracle,ID3D12Device* device,ID3D12CommandQueue* queue){
    if(at>=8&&at<=10)return landscapeCase(at-8,oracle,device,queue);
    auto result=std::make_unique<DeferredCase>();result->light=originalLighting(at&1,at==15);
    auto env=environment(result->light);
    env.specularOcclusion=at==2||at==7;if(env.specularOcclusion)result->ambientOcclusion=.25f;
    if(at<4){auto input=bind::authored((at&1)?2u:0u);input.feature=0;input.emissive=true;input.pose.modelView[11]=-3.2f;
        input.pose.modelViewProjection=input.weighted?attachment::projection():attachment::multiply(attachment::projection(),input.pose.modelView);
        input.geometry.animation[3]+=at>=2?.2137f:0;
        input.geometry.animation[7]+=at>=2?.1731f:0;oracle.pbr.upload(input);auto poison=bind::authored(0,1);oracle.pbr.upload(poison);
        auto observed=oracle.pbr.render(input,poison,0);env.inverseProjection=inverseRow(attachment::projection());
        result->scene=pbrProducer(device,queue,oracle,input,observed.second,env);result->reference=std::unique_ptr<Image>(new Image(std::move(observed.first)));result->path="deferred-PBR";
    }else if(at<8){const unsigned family=at-4,pass=(family&1?6u:0u)+(family&2?3u:0u)+(family==3?12u:0u);
        auto input=oldLegacy::authored(pass,at&1);oracle.linked.oldLegacy.upload(input);base::GlTargets target(oracle.stock,false,GL_RGBA8);target.bind();oracle.linked.oldLegacy.prepare(input);oracle.linked.oldLegacy.capture(input);oracle.linked.oldLegacy.draw(input);
        result->reference=std::unique_ptr<Image>(new Image(target.read()));env.inverseProjection=inverseRow(attachment::projection());result->scene=legacyProducer(device,queue,input,env);result->path="deferred-legacy";
    }else if(at<12){simple_shiny_test::Fixture input(191,(at&1)!=0,false,at>=10?1u:0u);
        input.pose.modelViewProjection=input.rigged?attachment::projection():attachment::multiply(attachment::projection(),input.pose.modelView);
        result->reference=simpleGeometry(oracle.stock,oracle.linked,input,(at&2)!=0);
        env.inverseProjection=inverseRow(attachment::projection());result->scene=std::unique_ptr<common::Scene>(new common::Scene(simple_shiny_test::produce(device,queue,input,env)));result->simple=true;result->path="deferred-SIMPLE";
    }else{avatar_test::Fixture input((at&1)!=0,true,at>=14?1u:0u);input.pose.modelViewProjection=attachment::projection();
        // -3.2 maps these rigid edges to exact opposing GL/D3D pixel-center
        // ownership ties; this original perspective fixture avoids that tie.
        if(!input.pose.body)for(auto& vertex:input.vertices)vertex.position[2]=-3.17f;
        if(at==15)input.activeCloth();input=oracle.stock.avatar_test::Stock::observed(input);
        const auto reference=oracle.stock.avatar_test::Stock::geometry({input});result->reference=std::make_unique<Image>();result->reference->planes=reference.planes;result->reference->depth=reference.depth;
        env.inverseProjection=inverseRow(attachment::projection());result->scene=std::unique_ptr<common::Scene>(new common::Scene(avatar_test::produce(device,queue,{input},env)));result->path="deferred-avatar";}
    return result;
}

enum class Family{Legacy,Pbr,Ordinary,Particle,Avatar,Shiny,Fullbright};
static const char* familyName(Family family){switch(family){case Family::Legacy:return "forward-legacy";case Family::Pbr:return "forward-PBR";case Family::Ordinary:return "forward-ordinary";case Family::Particle:return "forward-particle";case Family::Avatar:return "forward-avatar";case Family::Shiny:return "fullbright-shiny";case Family::Fullbright:return "forward-fullbright";}return "invalid";}
struct ForwardDraw {
    Family family=Family::Legacy;material::Input lit;
    avatar_alpha_test::Fixture simple;
    bool weighted=false,indexed=false;
    FullbrightShinyDrawState shinyState;
    material::Captured captured;
};
static ForwardDraw litDraw(bool pbr,bool weighted,unsigned maps,unsigned phase,unsigned node){ForwardDraw out;out.family=pbr?Family::Pbr:Family::Legacy;
    out.lit=material::authored(pbr,weighted,maps,phase,node);out.lit.state.depthWrite=false;out.lit.state.colorWriteMask=7;out.weighted=weighted;return out;}
static ForwardDraw simpleDraw(Family family,bool weighted=false,bool indexed=false,unsigned phase=0){
    ForwardDraw out;out.family=family;out.weighted=weighted;out.indexed=indexed;
    if(family==Family::Avatar){out.simple=avatar_alpha_test::layered();out.simple.pose.modelViewProjection=attachment::projection();out.simple.state.minimumAlpha=.2f;out.simple.state.colorWriteMask=7;out.simple.state.depthWrite=false;out.simple.state.blendEnabled=true;return out;}
    const auto mesh=impostor_fullbright_post_transport_test::authored(weighted?1u:0u,indexed,phase);
    out.simple.vertices.resize(mesh.vertices.size());for(unsigned at=0;at<mesh.vertices.size();++at){const auto& original=mesh.vertices[at];auto& vertex=out.simple.vertices[at];vertex.position=original.position;vertex.uv=original.uv;vertex.color=original.color;vertex.weights=original.weights;}
    out.simple.indices.assign(mesh.indices.begin(),mesh.indices.end());
    for(auto& vertex:out.simple.vertices)vertex.normal={{.21f,.35f,.91f}};
    out.simple.pose=mesh.pose;out.simple.animation=mesh.animation;out.simple.image=mesh.images[1];out.simple.state={};
    auto& state=out.simple.state;state.minimumAlpha=.1f;state.cullMode=AlphaBlendCullMode::None;state.depthWrite=false;state.colorWriteMask=7;state.waterPlane={{0,0,0,1}};
    state.particle=family==Family::Particle;state.useLitParticles=state.particle;state.fullbright=family==Family::Fullbright;state.hasLocalLights=!state.fullbright;
    const auto hardware=material::authored(false,false,3,0).legacyLights;
    for(unsigned i=0;i<8;++i){state.localLights.position[i]=hardware.position[i];state.localLights.attenuation[i]=hardware.attenuation[i];for(unsigned c=0;c<3;++c){state.localLights.direction[i][c]=hardware.direction[i][c];state.localLights.diffuse[i][c]=hardware.diffuse[i][c];}}
    out.shinyState.cullEnabled=false;out.shinyState.blendEnabled=true;out.shinyState.depthWrite=true;out.shinyState.colorWriteMask=7;
    return out;
}
static std::vector<ForwardDraw> forwardDraws(unsigned at){std::vector<ForwardDraw> out;
    if(at<24){out.push_back(litDraw(false,(at&1)!=0,(at-16)/2,at&1,0));return out;}
    if(at<28){out.push_back(litDraw(true,(at&1)!=0,3,(at-24)/2,0));return out;}
    if(at==28){out.push_back(simpleDraw(Family::Ordinary,false,true));out.push_back(simpleDraw(Family::Particle));auto avatar=simpleDraw(Family::Avatar);
        out.push_back(avatar);avatar.simple.state.colorWriteMask=0;avatar.simple.state.depthWrite=true;out.push_back(avatar);avatar.simple.state.colorWriteMask=7;avatar.simple.state.depthWrite=false;out.push_back(avatar);return out;}
    if(at==29){out.push_back(simpleDraw(Family::Shiny));out.push_back(simpleDraw(Family::Shiny,true,false,1));out.push_back(simpleDraw(Family::Fullbright));return out;}
    out.push_back(litDraw(false,false,3,1,0));out.push_back(simpleDraw(Family::Ordinary,true,true,1));out.push_back(litDraw(true,true,3,1,1));out.push_back(simpleDraw(Family::Particle));
    auto avatar=simpleDraw(Family::Avatar);out.push_back(avatar);avatar.simple.state.colorWriteMask=0;avatar.simple.state.depthWrite=true;out.push_back(avatar);avatar.simple.state.colorWriteMask=7;avatar.simple.state.depthWrite=false;out.push_back(avatar);
    out.push_back(simpleDraw(Family::Shiny,true,false,1));out.push_back(simpleDraw(Family::Fullbright));return out;
}
static void raster(const AlphaBlendDrawState& state){if(state.depthTest)glEnable(GL_DEPTH_TEST);else glDisable(GL_DEPTH_TEST);glDepthFunc(state.depthFunction);glDepthMask(state.depthWrite?GL_TRUE:GL_FALSE);
    if(state.blendEnabled)glEnable(GL_BLEND);else glDisable(GL_BLEND);gl::entry<PFNGLBLENDFUNCSEPARATEPROC>("glBlendFuncSeparate")(state.blendSource,state.blendDestination,state.alphaBlendSource,state.alphaBlendDestination);
    gl::entry<PFNGLBLENDEQUATIONSEPARATEPROC>("glBlendEquationSeparate")(state.blendEquationRgb,state.blendEquationAlpha);
    if(state.cullMode==AlphaBlendCullMode::None)glDisable(GL_CULL_FACE);else{glEnable(GL_CULL_FACE);glCullFace(state.cullMode==AlphaBlendCullMode::Back?GL_BACK:GL_FRONT);}
    glFrontFace(GL_CCW);glColorMask((state.colorWriteMask&1)!=0,(state.colorWriteMask&2)!=0,(state.colorWriteMask&4)!=0,(state.colorWriteMask&8)!=0);}
static void worldLit(Oracle& oracle,ForwardDraw& input,const ImpostorMaterialAlphaLighting& light){
    auto& stock=oracle.stock;oracle.linked.prepare(input.lit,light);LLPipeline::sShadowRender=LLPipeline::sImpostorRender=false;
    if(input.family==Family::Pbr){bind::Input bound;bound.geometry.material=input.lit.pbrMaterial;for(unsigned role=0;role<4;++role)bound.textures[role].name=input.lit.names[role];bound.configure();bound.material.mAlphaMode=LLGLTFMaterial::ALPHA_MODE_BLEND;
        LLGLSLShader::sCurBoundShaderPtr=&oracle.linked.shader;LLViewerFetchedTexture::sWhiteImagep=&bound.textures[0];LLViewerFetchedTexture::sFlatNormalImagep=&bound.textures[1];bound.material.bind(nullptr);}
    raster(input.lit.state);std::string diagnostic;auto& observed=input.captured;
    bool captured=false;
    if(input.family==Family::Pbr)captured=capturePbrAlphaBlendDrawState(stock.observation,stock.program,input.weighted,false,observed.pbr,observed.state,observed.pose,observed.animation,observed.textures,observed.samplers,diagnostic,true)&&capturePbrAlphaBlendLights(stock.observation,stock.program,observed.pbrLights,diagnostic);
    else{std::array<GLuint,3> names{},samplers{};captured=captureLegacyAlphaBlendDrawState(stock.observation,stock.program,input.weighted,input.lit.legacyMaterial.hasNormalMap,input.lit.legacyMaterial.hasSpecularMap,observed.legacy,observed.state,observed.pose,observed.animation,names,samplers,diagnostic,true)&&captureLegacyAlphaBlendLights(stock.observation,stock.program,observed.legacyLights,diagnostic);std::copy(names.begin(),names.end(),observed.textures.begin());std::copy(samplers.begin(),samplers.end(),observed.samplers.begin());}
    if(!captured)std::cerr<<"World linked capture family="<<familyName(input.family)<<" diagnostic="<<diagnostic<<std::endl;
    check(captured,diagnostic.empty()?"actual world lit linked state":diagnostic.c_str());
    if(input.weighted){check(captureDirectionalShadowSkinPalette(stock.observation,stock.program,observed.pose.skin,diagnostic),"world actual110 object palette captured");observed.joints=static_cast<unsigned>(observed.pose.skin.joints.size());}
    for(unsigned role=0;role<2;++role){const auto location=stock.api.glGetUniformLocation(stock.program,role?"brdfLut":"lightFunc");if(location<0)continue;GLint unit=0,minimum=0,magnification=0,sampler=0;
        stock.observation.glGetUniformiv(stock.program,location,&unit);stock.api.glActiveTexture(GL_TEXTURE0+unit);glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,&minimum);glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,&magnification);glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
        observed.lookupSamplers[role*3]=static_cast<GLuint>(minimum);observed.lookupSamplers[role*3+1]=static_cast<GLuint>(magnification);observed.lookupSamplers[role*3+2]=static_cast<GLuint>(sampler);}
    check(observed.state.colorWriteMask==input.lit.state.colorWriteMask&&!observed.state.depthWrite&&observed.state.minimumAlpha==0&&observed.state.blendEnabled&&observed.pose.modelView==input.lit.geometry.pose.modelView&&observed.pose.skin.joints==input.lit.geometry.pose.skin.joints,"world lit BLEND observes actual original mask/no depth write/no source alpha cutoff and complete original palette");
    input.lit.state=observed.state;input.lit.geometry.pose=observed.pose;input.lit.geometry.animation=observed.animation;
    if(input.family==Family::Pbr){input.lit.pbrMaterial=observed.pbr;input.lit.pbrLights=observed.pbrLights;}else{input.lit.legacyMaterial=observed.legacy;input.lit.legacyLights=observed.legacyLights;}
    oracle.linked.captureLighting(light);oracle.linked.draw(input.lit);
}
static void worldSimple(Oracle& oracle,ForwardDraw& input,const ImpostorMaterialAlphaLighting& light){
    auto& stock=oracle.stock;auto& value=input.simple;const bool avatar=input.family==Family::Avatar,shiny=input.family==Family::Shiny,fullbright=input.family==Family::Fullbright;
    const auto program=avatar?oracle.avatarAlpha:(shiny?oracle.shiny[input.weighted?1u:0u]:(fullbright?oracle.fullbright:oracle.ordinary[(input.weighted?1u:0u)+(input.indexed?2u:0u)]));oracle.lighting(program,light);
    auto clip=value.pose.modelViewProjection;for(unsigned c=0;c<4;++c)clip[8+c]=2*value.pose.modelViewProjection[8+c]-value.pose.modelViewProjection[12+c];
    for(const char* name:{"projection_matrix","modelview_projection_matrix"})stock.matrix(stock.api.glGetUniformLocation(program,name),1,GL_TRUE,clip.data());
    stock.matrix(stock.api.glGetUniformLocation(program,"modelview_matrix"),1,GL_TRUE,value.pose.modelView.data());stock.matrix(stock.api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,value.animation.data());
    std::array<float,9> normal{};for(unsigned r=0;r<3;++r)for(unsigned c=0;c<3;++c)normal[r*3+c]=value.pose.normalTransform[r*4+c];stock.api.glUniformMatrix3fv(stock.api.glGetUniformLocation(program,"normal_matrix"),1,GL_TRUE,normal.data());
    if(avatar)stock.vec4(stock.api.glGetUniformLocation(program,"matrixPalette"),45,value.state.avatarSkin.palette[0].data());
    else if(input.weighted){std::vector<std::array<float,12>> joints;for(const auto& joint:value.pose.skin.joints)joints.push_back(skinJointFromOpenGL(joint));stock.palette(stock.api.glGetUniformLocation(program,"matrixPalette"),static_cast<GLsizei>(joints.size()),GL_FALSE,joints[0].data());}
    stock.f("minimum_alpha",value.state.minimumAlpha);stock.f("near_clip",value.state.nearClip);stock.f("waterSign",value.state.waterSign);stock.vec4(stock.api.glGetUniformLocation(program,"waterPlane"),1,value.state.waterPlane.data());
    stock.api.glUniform1i(stock.api.glGetUniformLocation(program,"is_particle"),value.state.particle?1:0);stock.api.glUniform1i(stock.api.glGetUniformLocation(program,"use_lit_particles"),value.state.useLitParticles?1:0);
    const auto& lights=value.state.localLights;stock.vec4(stock.api.glGetUniformLocation(program,"light_position"),8,lights.position[0].data());stock.vec4(stock.api.glGetUniformLocation(program,"light_attenuation"),8,lights.attenuation[0].data());
    std::array<float,24> direction{},diffuse{};for(unsigned at=0;at<8;++at)for(unsigned c=0;c<3;++c){direction[at*3+c]=lights.direction[at][c];diffuse[at*3+c]=lights.diffuse[at][c];}stock.vec3(stock.api.glGetUniformLocation(program,"light_direction"),8,direction.data());stock.vec3(stock.api.glGetUniformLocation(program,"light_diffuse"),8,diffuse.data());
    const auto texture=oracle.linked.upload(value.image);oracle.linked.texture(input.indexed?"tex1":"diffuseMap",7,texture);if(input.indexed)oracle.linked.texture("tex0",2,texture);
    auto state=value.state;if(shiny){state.depthWrite=input.shinyState.depthWrite;state.colorWriteMask=input.shinyState.colorWriteMask;state.blendEnabled=input.shinyState.blendEnabled;}raster(state);
    struct Vertex{GrassVertex value;std::int32_t texture=1;};std::vector<Vertex> vertices;for(const auto index:value.indices)vertices.push_back({value.vertices[index],1});
    GLuint buffer=0;stock.api.glGenBuffers(1,&buffer);stock.api.glBindVertexArray(stock.vao);stock.api.glBindBuffer(GL_ARRAY_BUFFER,buffer);stock.api.glBufferData(GL_ARRAY_BUFFER,static_cast<GLsizeiptr>(vertices.size()*sizeof(Vertex)),vertices.data(),GL_STATIC_DRAW);
    std::vector<GLuint> enabled;const auto field=[&](const char* key,unsigned count,GLenum type,bool normalized,std::size_t offset){const auto at=stock.attribute(program,key);if(at<0)return;stock.enable(at);stock.pointer(at,count,type,normalized?GL_TRUE:GL_FALSE,sizeof(Vertex),reinterpret_cast<const void*>(offset));enabled.push_back(at);};
    field("position",3,GL_FLOAT,false,offsetof(Vertex,value)+offsetof(GrassVertex,position));field("normal",3,GL_FLOAT,false,offsetof(Vertex,value)+offsetof(GrassVertex,normal));field("texcoord0",2,GL_FLOAT,false,offsetof(Vertex,value)+offsetof(GrassVertex,uv));field("diffuse_color",4,GL_UNSIGNED_BYTE,true,offsetof(Vertex,value)+offsetof(GrassVertex,color));field(avatar?"weight":"weight4",avatar?1u:4u,GL_FLOAT,false,offsetof(Vertex,value)+offsetof(GrassVertex,weights));
    const auto indexed=stock.attribute(program,"texture_index");if(indexed>=0){stock.enable(indexed);gl::entry<PFNGLVERTEXATTRIBIPOINTERPROC>("glVertexAttribIPointer")(indexed,1,GL_INT,sizeof(Vertex),reinterpret_cast<const void*>(offsetof(Vertex,texture)));enabled.push_back(indexed);}
    GrassDrawMatrices pose;std::array<float,16> animation{};std::vector<std::uint32_t> names,samplers;std::string diagnostic;AlphaBlendDrawState observed;
    bool captured=false;
    if(shiny)captured=captureFullbrightShinyDrawState(oracle.observation,program,input.shinyState,pose,animation,1,names,samplers,diagnostic,input.weighted);
    else if(avatar)captured=captureAvatarAlphaBlendDrawState(oracle.observation,program,observed,pose,animation,names,samplers,diagnostic);
    else if(input.family==Family::Particle)captured=captureParticleAlphaBlendDrawState(oracle.observation,program,fullbright,observed,pose,animation,input.indexed?2u:1u,names,samplers,diagnostic,true);
    else captured=captureSimpleAlphaBlendDrawState(oracle.observation,program,fullbright,observed,pose,animation,input.indexed?2u:1u,names,samplers,diagnostic,input.weighted,false,true);
    if(!captured)std::cerr<<"World linked capture family="<<familyName(input.family)<<" diagnostic="<<diagnostic<<std::endl;
    check(captured,diagnostic.empty()?"actual world simple linked state":diagnostic.c_str());
    if(input.weighted){const bool paletteCaptured=captureDirectionalShadowSkinPalette(oracle.observation,program,pose.skin,diagnostic);
        if(!paletteCaptured)std::cerr<<"World object palette family="<<familyName(input.family)<<" diagnostic="<<diagnostic<<std::endl;
        check(paletteCaptured,"every actual weighted world caller independently captures its complete original110 palette");}
    const bool sameAnimation=animation==value.animation,sameModel=avatar||pose.modelView==value.pose.modelView,samePalette=pose.skin.joints==value.pose.skin.joints;
    if(!sameAnimation||!sameModel||!samePalette)std::cerr<<"World active fields family="<<familyName(input.family)<<" animation="<<sameAnimation<<" model="<<sameModel<<" palette="<<samePalette<<" observedJoints="<<pose.skin.joints.size()<<" originalJoints="<<value.pose.skin.joints.size()<<std::endl;
    check(sameAnimation&&sameModel&&samePalette,"world effective original active animation/model/complete object palette observed");
    if(avatar)check(observed.avatarSkin.enabled&&observed.avatarSkin.palette==value.state.avatarSkin.palette,"actual world avatar keeps the complete original45 eye-space rows while inactive modelView is not fabricated");
    if(!shiny){check(observed.colorWriteMask==value.state.colorWriteMask&&observed.depthWrite==value.state.depthWrite,"world captured physical masks and depth writes match actual chronology");value.state=observed;}
    else{value.state.depthWrite=input.shinyState.depthWrite;value.state.colorWriteMask=input.shinyState.colorWriteMask;value.state.blendEnabled=input.shinyState.blendEnabled;}
    value.pose=pose;value.animation=animation;
    glDrawArrays(GL_TRIANGLES,0,static_cast<GLsizei>(vertices.size()));for(auto at:enabled)stock.disable(at);stock.api.glDeleteBuffers(1,&buffer);
    check(glGetError()==GL_NO_ERROR&&gl::errors==0,"actual whole world source draw and state observation produce no GL errors");
}

static std::unique_ptr<AlphaSceneRecording> nativeForward(ID3D12Device* device,const ForwardDraw& input,
    const ImpostorMaterialAlphaLighting& light,const TerrainPbrLightingSnapshot& env){
    GrassFrameView view;view.width=view.height=side;std::string diagnostic;HRESULT hr=E_FAIL;
    if(input.family==Family::Legacy){auto source=input.lit.legacySource();LegacyAlphaSnapshot packet;check(packet.capture({801,1,120201,1},&source,1)==GrassCheck::Ready,"world owned legacy original physical draw");view.matrices={input.lit.geometry.pose};
        auto out=std::make_unique<LegacyAlphaSceneRecorder>();hr=out->create(device,packet,view,light.lighting,&diagnostic,&light.atmosphere,&env);check(SUCCEEDED(hr),diagnostic.empty()?"actual class2 world legacy recorder":diagnostic.c_str());return out;}
    if(input.family==Family::Pbr){auto source=input.lit.pbrSource();PbrAlphaSnapshot packet;check(packet.capture({801,1,120202,1},&source,1)==GrassCheck::Ready,"world owned PBR original physical draw");view.matrices={input.lit.geometry.pose};
        auto out=std::make_unique<PbrAlphaSceneRecorder>();hr=out->create(device,packet,view,light.lighting,&diagnostic,&light.atmosphere,&env);check(SUCCEEDED(hr),diagnostic.empty()?"actual class2 world PBR recorder":diagnostic.c_str());return out;}
    auto source=input.simple.draw();source.geometry.skinned=input.weighted;view.matrices={input.simple.pose};
    if(input.family==Family::Shiny){FullbrightShinyDrawSource shiny;shiny.geometry=source.geometry;shiny.state=input.shinyState;FullbrightShinySnapshot packet;
        check(packet.capture({801,1,120203,1},&shiny,1)==GrassCheck::Ready,"world fullbright shiny owns all original bytes and observed physical state");
        auto out=std::make_unique<FullbrightShinySceneRecorder>();hr=out->create(device,packet,view,&diagnostic,&env);check(SUCCEEDED(hr),diagnostic.empty()?"actual class2 world fullbright shiny recorder":diagnostic.c_str());return out;}
    AlphaBlendSnapshot packet;check(packet.capture({801,1,120204,1},&source,1)==GrassCheck::Ready,"world ordinary/particle/avatar original physical draw ownership");
    auto out=std::make_unique<AlphaBlendSceneRecorder>();hr=out->create(device,packet,view,light.lighting,&diagnostic,&light.atmosphere,&env);check(SUCCEEDED(hr),diagnostic.empty()?"actual class2 world ordinary/particle/avatar recorder":diagnostic.c_str());return out;
}
struct ReadStage {
    CloudReadback color,depth;
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,const frozen_pbr::Target& target){
        frozen::meshBarrier(list,target.color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        frozen::meshBarrier(list,target.depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        check(SUCCEEDED(color.create(device,target.color.Get(),side,side))&&SUCCEEDED(color.record(list,target.color.Get()))&&SUCCEEDED(depth.create(device,target.depth.Get(),side,side))&&SUCCEEDED(depth.record(list,target.depth.Get())),"every actual world forward HDR/D32 checkpoint is independently retained");
        frozen::meshBarrier(list,target.color.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        frozen::meshBarrier(list,target.depth.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_DEPTH_WRITE);
    }
    std::unique_ptr<Image> read(){auto out=std::make_unique<Image>();for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){check(SUCCEEDED(color.copyRgbaPixel(x,y,out->planes[0][y*side+x]))&&SUCCEEDED(depth.copyR32fPixel(x,y,out->depth[y*side+x])),"retired actual world forward checkpoint");}return out;}
};
static void glSeed(base::Oracle& stock,base::GlTargets& target,const Image& input){target.bind();glDrawBuffer(GL_COLOR_ATTACHMENT0);
    std::vector<Pixel> color(side*side);std::vector<float> depth(side*side);for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){const auto to=(side-1-y)*side+x,from=y*side+x;color[to]=input.planes[0][from];depth[to]=input.depth[from];}
    stock.api.glActiveTexture(GL_TEXTURE0+15);glBindTexture(GL_TEXTURE_2D,target.colors[0]);glTexSubImage2D(GL_TEXTURE_2D,0,0,0,side,side,GL_RGBA,GL_FLOAT,color.data());
    glBindTexture(GL_TEXTURE_2D,target.depth);glTexSubImage2D(GL_TEXTURE_2D,0,0,0,side,side,GL_DEPTH_COMPONENT,GL_FLOAT,depth.data());
}
static void nativeSeed(ID3D12GraphicsCommandList* list,const frozen_pbr::Target& target,const common::Scene& scene,const TerrainLightingDiagnosticFrame& lighting){
    constexpr auto read=static_cast<D3D12_RESOURCE_STATES>(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    frozen::meshBarrier(list,target.color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_DEST);list->CopyResource(target.color.Get(),lighting.color());frozen::meshBarrier(list,target.color.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_RENDER_TARGET);
    frozen::meshBarrier(list,target.depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_DEST);frozen::meshBarrier(list,scene.native.depth(),read,D3D12_RESOURCE_STATE_COPY_SOURCE);
    list->CopyResource(target.depth.Get(),scene.native.depth());frozen::meshBarrier(list,scene.native.depth(),D3D12_RESOURCE_STATE_COPY_SOURCE,read);frozen::meshBarrier(list,target.depth.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_DEPTH_WRITE);
}
static void writeForwardTape(Artifacts& output,const std::string& name,const std::vector<ForwardDraw>& draws){
    std::ofstream file(output.folder/(name+"-draws.json"));file<<std::setprecision(std::numeric_limits<float>::max_digits10)<<"{\"draws\":[";
    for(unsigned at=0;at<draws.size();++at){if(at)file<<',';const auto& draw=draws[at];file<<"{\"family\":"<<std::quoted(familyName(draw.family))<<",\"indexed\":"<<(draw.indexed?"true":"false")<<",\"objectSkinned\":"<<(draw.weighted?"true":"false");
        if(draw.family==Family::Legacy||draw.family==Family::Pbr){file<<",\"actualLinkedState\":";material::state(file,draw.captured,draw.family==Family::Pbr);file<<",\"expectedLinkedState\":";auto expected=material::expected(draw.lit);material::state(file,expected,draw.family==Family::Pbr);file<<",\"indices\":";bind::array(file,draw.lit.geometry.indices);}
        else{const auto& value=draw.simple;file<<",\"raster\":";const auto& s=value.state;
            bind::array(file,std::array<float,13>{{s.minimumAlpha,s.nearClip,s.depthTest?1.f:0.f,s.depthWrite?1.f:0.f,static_cast<float>(s.depthFunction),static_cast<float>(s.colorWriteMask),s.blendEnabled?1.f:0.f,static_cast<float>(s.blendSource),static_cast<float>(s.blendDestination),static_cast<float>(s.alphaBlendSource),static_cast<float>(s.alphaBlendDestination),s.particle?1.f:0.f,s.avatarSkin.enabled?1.f:0.f}});
            file<<",\"modelView\":";bind::array(file,value.pose.modelView);file<<",\"projection\":";bind::array(file,value.pose.modelViewProjection);file<<",\"animation\":";bind::array(file,value.animation);file<<",\"joints\": [";
            for(unsigned joint=0;joint<value.pose.skin.joints.size();++joint){if(joint)file<<',';bind::array(file,value.pose.skin.joints[joint]);}file<<"],\"avatarPalette\":[";
            for(unsigned joint=0;joint<(s.avatarSkin.enabled?45u:0u);++joint){if(joint)file<<',';bind::array(file,s.avatarSkin.palette[joint]);}file<<"],\"indices\":";bind::array(file,value.indices);file<<",\"originalVertices\":[";
            for(unsigned i=0;i<value.vertices.size();++i){if(i)file<<',';const auto& v=value.vertices[i];std::vector<float> values;material::append(values,v.position);material::append(values,v.normal);material::append(values,v.uv);material::append(values,v.color);material::append(values,v.weights);bind::array(file,values);}file<<']';}
        file<<'}';}
    file<<"]}\n";check(file.good(),"all actual chronological world draw states and original source palettes/geometry saved");output.files.push_back(name+"-draws.json");
}
struct ForwardResult{std::unique_ptr<Image> native,reference;};
static std::unique_ptr<ForwardResult> forwardRun(Artifacts& output,const std::string& name,std::vector<ForwardDraw> draws,Oracle& oracle,
    ID3D12Device* device,ID3D12CommandQueue* queue,const common::Scene& scene,const TerrainLightingDiagnosticFrame& lighting,
    const Image& reference,const ImpostorMaterialAlphaLighting& light){
    auto result=std::make_unique<ForwardResult>();auto env=environment(light);env.inverseProjection=scene.pbr.inverseProjection;
    base::GlTargets target(oracle.stock,false);glSeed(oracle.stock,target,reference);
    auto nativeTarget=std::make_unique<frozen_pbr::Target>();nativeTarget->create(device);CloudCommandContext commands;check(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"one actual class2 world ordered forward caller list");nativeSeed(commands.list(),*nativeTarget,scene,lighting);
    std::vector<std::unique_ptr<AlphaSceneRecording>> recorders;std::vector<std::unique_ptr<ReadStage>> reads;std::vector<std::unique_ptr<Image>> references;
    for(unsigned at=0;at<draws.size();++at){auto& draw=draws[at];target.stock.api.glBindFramebuffer(GL_FRAMEBUFFER,target.fbo);glDrawBuffer(GL_COLOR_ATTACHMENT0);
        if(draw.family==Family::Legacy||draw.family==Family::Pbr)worldLit(oracle,draw,light);else worldSimple(oracle,draw,light);
        auto glImage=std::unique_ptr<Image>(new Image(target.read()));for(unsigned role=1;role<4;++role)glImage->planes[role]={};references.push_back(std::move(glImage));
        const auto start=accepted::info->GetNumStoredMessages();auto recorder=nativeForward(device,draw,light,env);base::samplerSpans.emplace_back(start,accepted::info->GetNumStoredMessages());
        check(recorder->ready()&&recorder->frame()==801&&recorder->drawCount()==1&&SUCCEEDED(recorder->record(commands.list(),nativeTarget->color.Get(),nativeTarget->depth.Get(),side,side)),"actual class2 world native physical chronological run records once");
        auto read=std::make_unique<ReadStage>();read->record(device,commands.list(),*nativeTarget);reads.push_back(std::move(read));recorders.push_back(std::move(recorder));}
    writeForwardTape(output,name,draws);draws.clear();env={};
    Com<ID3D12Fence> fence;check(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)))&&SUCCEEDED(queue->Wait(fence.Get(),1))&&SUCCEEDED(commands.submit()),"native whole world forward held owner fence");
    check(SUCCEEDED(fence->Signal(1))&&SUCCEEDED(commands.wait(30000)),"all original source buffers/cube/LUT owners retire after actual world consumers");
    for(unsigned at=0;at<reads.size();++at){auto native=reads[at]->read();output.pair(name+"-post"+std::to_string(at),*native,*references[at],true);if(at+1==reads.size()){result->native=std::move(native);result->reference=std::move(references[at]);}}
    return result;
}

static constexpr unsigned controlCount=20;
static const std::array<const char*,controlCount> controlNames{{"legacy-sky-loss","legacy-environment-matrix-loss","legacy-lightFunc-loss","legacy-specular-UV-loss","legacy-animation-loss","legacy-upper-joint-loss",
    "PBR-sky-loss","PBR-environment-matrix-loss","PBR-BRDF-loss","PBR-normal-KHR-loss","PBR-metal-KHR-loss","PBR-upper-joint-loss","mixed-sort-reversal","mixed-ambiance-loss","mixed-local-light-loss","mixed-atmosphere-loss","avatar45-palette-loss","avatar-depth-chronology-loss","shiny-sky-loss","shiny-environment-matrix-loss"}};
static constexpr std::array<unsigned,controlCount> controlBases{{22,22,22,22,22,23,26,26,26,26,26,27,30,30,30,30,28,28,29,29}};
static bool changesGeometry(unsigned kind){return kind==5||kind==11||kind==12||kind==16||kind==17;}
static void alter(unsigned kind,std::vector<ForwardDraw>& draws,ImpostorMaterialAlphaLighting& light){
    if(kind==0||kind==6||kind==18){for(auto& image:light.skyFaces){image.resource+=20000+kind;for(auto& mip:image.mips)std::fill(mip.bytes.begin(),mip.bytes.end(),std::uint8_t(0));}}
    else if(kind==1||kind==7||kind==19)light.environmentTransform={{1,0,0,0,1,0,0,0,1}};
    else if(kind==2||kind==8){auto& image=kind==2?light.legacyLightFunc:light.brdf;image.resource+=20000+kind;std::fill(image.mips[0].bytes.begin(),image.mips[0].bytes.end(),std::uint8_t(0));image.revision=skyTextureContentRevision(image);}
    else if(kind==3)for(auto& v:draws[0].lit.legacyVertices){v.uv[2][0]+=.43f;v.uv[2][1]+=.31f;}
    else if(kind==4){draws[0].lit.geometry.animation=attachment::identity();}
    else if(kind==5||kind==11)draws[0].lit.geometry.pose.skin.joints[109]=draws[0].lit.geometry.pose.skin.joints[1];
    else if(kind==9||kind==10){const unsigned role=kind==9?1u:2u;draws[0].lit.pbrMaterial.textureTransforms[role]={{1,1,0,0,0,0,0,0}};}
    else if(kind==12)std::reverse(draws.begin(),draws.end());
    else if(kind==13)light.reflectionProbeAmbiance=0;
    else if(kind==14)for(auto& draw:draws){for(auto* lights:{&draw.lit.legacyLights.diffuse,&draw.lit.pbrLights.diffuse})for(auto& color:*lights)color={};for(auto& color:draw.simple.state.localLights.diffuse)color={};}
    else if(kind==15){light.lighting.densityMultiplier=0;light.atmosphere=AlphaBlendAtmosphereParameters{};}
    else if(kind==16){for(auto& draw:draws)if(draw.family==Family::Avatar)draw.simple.state.avatarSkin.palette[0][3]+=.8f;}
    else if(kind==17)std::swap(draws[2],draws[3]);
}
static unsigned changedPixels(const Image& a,const Image& b){unsigned count=0;for(unsigned pixel=0;pixel<side*side;++pixel){bool changed=false;
    for(unsigned channel=0;channel<4;++channel)changed|=std::fabs(a.planes[0][pixel][channel]-b.planes[0][pixel][channel])>=.002f;
    changed|=std::fabs(a.depth[pixel]-b.depth[pixel])>=.000001f;count+=changed;}return count;}
static void maskSequence(Artifacts& output,Oracle& oracle,ID3D12Device* device,ID3D12CommandQueue* queue,bool pbr){
    const std::string name=pbr?"auxiliary-mask-PBR":"auxiliary-mask-legacy";
    const Pixel sentinel{{.125f,.1875f,.25f,.625f}};const auto light=originalLighting(1);auto env=environment(light);env.inverseProjection=inverseRow(attachment::projection());
    std::vector<ForwardDraw> draws;std::array<std::unique_ptr<Image>,3> reference;
    base::GlTargets target(oracle.stock,false);target.bind();glDrawBuffer(GL_COLOR_ATTACHMENT0);glClearColor(sentinel[0],sentinel[1],sentinel[2],sentinel[3]);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    for(unsigned at=0;at<3;++at){auto draw=litDraw(pbr,false,3,1,at);draw.lit.state.colorWriteMask=static_cast<std::uint8_t>(at==1?15:7);worldLit(oracle,draw,light);
        reference[at]=std::unique_ptr<Image>(new Image(target.read()));for(unsigned role=1;role<4;++role)reference[at]->planes[role]={};draws.push_back(std::move(draw));}
    writeForwardTape(output,name,draws);
    std::unique_ptr<AlphaSceneRecording> recorder;GrassFrameView view;view.width=view.height=side;std::string diagnostic;
    if(pbr){std::vector<PbrAlphaDrawSource> sources;for(const auto& draw:draws){sources.push_back(draw.lit.pbrSource());view.matrices.push_back(draw.lit.geometry.pose);}PbrAlphaSnapshot packet;
        check(packet.capture({801,1,120701,1},sources.data(),sources.size())==GrassCheck::Ready,"auxiliary PBR owns all three actual mask states in one packet");auto value=std::make_unique<PbrAlphaSceneRecorder>();
        const auto samplerStart=accepted::info->GetNumStoredMessages();const auto created=value->create(device,packet,view,light.lighting,&diagnostic,&light.atmosphere,&env);
        base::samplerSpans.emplace_back(samplerStart,accepted::info->GetNumStoredMessages());
        check(SUCCEEDED(created),"one PBR recorder owns7-15-7 pipeline sequence");recorder=std::move(value);
    }else{std::vector<LegacyAlphaDrawSource> sources;for(const auto& draw:draws){sources.push_back(draw.lit.legacySource());view.matrices.push_back(draw.lit.geometry.pose);}LegacyAlphaSnapshot packet;
        check(packet.capture({801,1,120702,1},sources.data(),sources.size())==GrassCheck::Ready,"auxiliary legacy owns all three actual mask states in one packet");auto value=std::make_unique<LegacyAlphaSceneRecorder>();
        const auto samplerStart=accepted::info->GetNumStoredMessages();const auto created=value->create(device,packet,view,light.lighting,&diagnostic,&light.atmosphere,&env);
        base::samplerSpans.emplace_back(samplerStart,accepted::info->GetNumStoredMessages());
        check(SUCCEEDED(created),"one legacy recorder owns7-15-7 pipeline sequence");recorder=std::move(value);}
    check(recorder->ready()&&recorder->drawCount()==3,"auxiliary mask sequence has one three-draw native recorder");
    auto nativeTarget=std::make_unique<frozen_pbr::Target>();nativeTarget->create(device);CloudCommandContext commands;check(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"auxiliary original CPU sentinel native commands");
    // The reused historical target has an optimized RGBA zero clear. Only
    // this explicit authored sentinel clear differs from that optimization.
    const auto clearStart=accepted::info->GetNumStoredMessages();
    commands.list()->ClearRenderTargetView(nativeTarget->rtv->GetCPUDescriptorHandleForHeapStart(),sentinel.data(),0,nullptr);
    base::clearSpans.emplace_back(clearStart,accepted::info->GetNumStoredMessages());
    commands.list()->ClearDepthStencilView(nativeTarget->dsv->GetCPUDescriptorHandleForHeapStart(),D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
    std::array<std::unique_ptr<ReadStage>,3> reads;for(unsigned at=0;at<3;++at){check(SUCCEEDED(recorder->recordRange(commands.list(),nativeTarget->color.Get(),nativeTarget->depth.Get(),side,side,at,1)),"same native recorder executes actual mask7 then15 then7 without replacement");reads[at]=std::make_unique<ReadStage>();reads[at]->record(device,commands.list(),*nativeTarget);}
    check(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"auxiliary same-recorder mask inputs retire after all three physical runs");
    std::array<std::unique_ptr<Image>,3> actual;for(unsigned at=0;at<3;++at){actual[at]=reads[at]->read();output.pair(name+"-post"+std::to_string(at),*actual[at],*reference[at],true);}
    unsigned suppressed=0;for(unsigned pixel=0;pixel<side*side;++pixel){
        check(actual[0]->planes[0][pixel][3]==sentinel[3]&&reference[0]->planes[0][pixel][3]==sentinel[3],"firstRGB7 keeps original nonzero CPU-authored alpha sentinel exactly");
        check(actual[2]->planes[0][pixel][3]==actual[1]->planes[0][pixel][3]&&reference[2]->planes[0][pixel][3]==reference[1]->planes[0][pixel][3],"finalRGB7 reuses its own mask pipeline and preserves every post15 alpha bit");
        check(actual[0]->depth[pixel]==1&&actual[1]->depth[pixel]==1&&actual[2]->depth[pixel]==1&&reference[0]->depth[pixel]==1&&reference[1]->depth[pixel]==1&&reference[2]->depth[pixel]==1,"mask-only sequence has no invented depth writes");
        suppressed+=sentinel[3]-actual[1]->planes[0][pixel][3]>=.002f&&sentinel[3]-reference[1]->planes[0][pixel][3]>=.002f;}
    check(suppressed>0,"middleRGBA15 must suppress actual nonzero original alpha in BOTH APIs");output.maskSuppressed.push_back(suppressed);
    std::ofstream file(output.folder/(name+"-state.json"));file<<std::setprecision(std::numeric_limits<float>::max_digits10)<<"{\"schema\":\"class2-world-mask-sentinel-v1\",\"family\":"<<std::quoted(pbr?"forward-PBR":"forward-legacy")<<",\"originalCPUUnderlay\":true,\"sentinel\":";bind::array(file,sentinel);
    file<<",\"masks\":[7,15,7],\"depthWrites\":[0,0,0],\"nativeRecorderCount\":1,\"nativeRecorderDraws\":3,\"recordRanges\":[[0,1],[1,1],[2,1]],\"suppressedPixelsBoth\":"<<suppressed<<",\"lighting\":";writeLighting(file,light);file<<"}\n";
    check(file.good(),"auxiliary immutable CPU alpha sentinel and same-recorder provenance saved");output.files.push_back(name+"-state.json");
}
static void assets(Artifacts& output,Oracle& oracle){const auto input=originalLighting();
    for(unsigned role=0;role<3;++role){const auto name=std::array<const char*,3>{{"original-cpu-sky.rgba8","original-BRDF.f32","original-lightFunc.f32"}}[role];std::ofstream f(output.folder/name,std::ios::binary);
        if(!role)for(const auto& face:input.skyFaces){const auto& bytes=face.mips[0].bytes;f.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));}
        else{const auto& bytes=(role==1?input.brdf:input.legacyLightFunc).mips[0].bytes;f.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));}check(f.good(),"unmodified original procedural sky/analytic lookup bytes saved");output.files.push_back(name);}
    const auto witness=material::cubeWitness(oracle.stock,oracle.linked);std::ofstream f(output.folder/"class2-cube-witness-gl.f32",std::ios::binary);f.write(reinterpret_cast<const char*>(witness.data()),sizeof(witness));check(f.good(),"actual unchanged class2 canonical rawLegacy/linearPBR texel-center witness saved");output.files.push_back("class2-cube-witness-gl.f32");
}
static void run(Artifacts& output,Oracle& oracle,ID3D12Device* device,ID3D12CommandQueue* queue){assets(output,oracle);maskSequence(output,oracle,device,queue,false);maskSequence(output,oracle,device,queue,true);unsigned inactive=0;
    for(unsigned at=0;at<caseCount;++at){const auto name="case"+std::to_string(at);std::cout<<"Class2 world "<<name<<std::endl;
        auto input=deferredCase(at<16?at:0,oracle,device,queue);if(at>=16){auto env=environment(originalLighting(1,at==31));env.inverseProjection=input->scene->pbr.inverseProjection;input->scene->pbr=std::move(env);input->light=originalLighting(1,at==31);}
        std::unique_ptr<Image> actualMaterial(new Image(raw(*input->scene)));output.pair(name+"-material",*actualMaterial,*input->reference);
        auto actualHdr=std::make_unique<Image>();auto nativeLighting=nativeDeferred(device,queue,*input->scene,input->light,*actualHdr,input->simple,input->ambientOcclusion);
        auto expected=oracle.deferred(*input->reference,input->scene->pbr,input->light,input->ambientOcclusion);output.pair(name+"-deferred",*actualHdr,*expected,true);
        output.state(name,input->light,input->scene->pbr,at<16?input->path.c_str():(at<24?"forward-legacy":(at<28?"forward-PBR":"world-mixed")),{},{},input->ambientOcclusion,oracle.observedSpecularOcclusion,oracle.observedAmbientOcclusion);
        if(at==2||at==7){const auto stem=std::string("control-")+(at==2?"PBR-specular-occlusion-disabled":"legacy-specular-occlusion-disabled");
            input->scene->pbr.specularOcclusion=false;auto counterfactual=std::make_unique<Image>();auto held=nativeDeferred(device,queue,*input->scene,input->light,*counterfactual,input->simple,input->ambientOcclusion);
            auto glCounterfactual=oracle.deferred(*input->reference,input->scene->pbr,input->light,input->ambientOcclusion);output.pair(stem+"-deferred",*counterfactual,*glCounterfactual,true);
            output.state(stem,input->light,input->scene->pbr,"positive-control",{},{},input->ambientOcclusion,oracle.observedSpecularOcclusion,oracle.observedAmbientOcclusion);
            const auto n=changedPixels(*actualHdr,*counterfactual),g=changedPixels(*expected,*glCounterfactual);output.changed.push_back(n);output.glChanged.push_back(g);++output.controls;
            std::cout<<"Control "<<stem<<" changed[native,GL]="<<n<<','<<g<<std::endl;if(!n||!g){++inactive;std::cerr<<"inactive control="<<stem<<std::endl;}
            check(actualHdr->depth==counterfactual->depth&&expected->depth==glCounterfactual->depth,"specular-occlusion flag-only control preserves every original depth bit");
            input->scene->pbr.specularOcclusion=true;
        }
        if(at<16)continue;
        auto originalDraws=forwardDraws(at);auto result=forwardRun(output,name,originalDraws,oracle,device,queue,*input->scene,*nativeLighting,*expected,input->light);
        for(unsigned kind=0;kind<controlCount;++kind)if(controlBases[kind]==at){std::cout<<"Class2 world control="<<controlNames[kind]<<" baseline="<<at<<std::endl;
            auto draws=forwardDraws(at);auto light=input->light;alter(kind,draws,light);auto env=environment(light);env.inverseProjection=input->scene->pbr.inverseProjection;
            const auto stem="control-"+std::string(controlNames[kind]);output.state(stem,light,env,"positive-control");
            auto counterfactual=forwardRun(output,stem,std::move(draws),oracle,device,queue,*input->scene,*nativeLighting,*expected,light);
            const auto nativeChanged=changedPixels(*result->native,*counterfactual->native),referenceChanged=changedPixels(*result->reference,*counterfactual->reference);output.changed.push_back(nativeChanged);output.glChanged.push_back(referenceChanged);++output.controls;
            std::cout<<"Control "<<controlNames[kind]<<" changed[native,GL]="<<nativeChanged<<','<<referenceChanged<<std::endl;
            if(!nativeChanged||!referenceChanged){++inactive;std::cerr<<"inactive control="<<controlNames[kind]<<std::endl;}
            if(!changesGeometry(kind))check(result->native->depth==counterfactual->native->depth&&result->reference->depth==counterfactual->reference->depth,"pure world sky/light/UV controls preserve exact original depth at every pixel");
        }
    }
    check(!inactive&&output.controls==controlCount+2,"all22 real world loss controls must be independently visible in BOTH APIs before a pass report");
}
void Artifacts::report(const char* renderer){check(materialPairs==32&&hdrPairs==142&&controls==22&&files.size()==446&&maskSuppressed.size()==2,"all original wholeworld32 cases/22 controls plus same-recorder mask auxiliaries are complete");
    std::ofstream f(folder/"report.json");f<<"{\"schema\":\"firedodo-native-class2-world-transport-v1\",\"status\":\"pass\",\"hardwareGPUExecuted\":true,\"GLRenderer\":"<<std::quoted(renderer)
      <<",\"width\":16,\"height\":16,\"cases\":32,\"controls\":22,\"materialPairs\":32,\"HDRPairs\":142,\"stateTapes\":56,\"drawTapes\":38,\"artifacts\":447,\"auxiliaryMaskCases\":2,\"sameRecorderMaskSequences\":true,\"auxiliaryMasks\":[7,15,7],\"auxiliaryAlphaSentinel\":0.625,\"actualSavedSpecularOcclusionBothValues\":true,\"specularOcclusionCPUOriginalAO\":true,\"nativeAOProducerClaimed\":false,\"completeNonWaterClass2\":true,\"waterSeparate\":true,\"HDRCompositionOnly\":true,\"tonePresentationUnchangedCompatibility\":true,\"actualCompleteStockSoftenMain\":true,\"actualWorldForwardPrograms\":true,\"actualWorldRGB7DepthMasks\":true,\"actualWorldAvatar707\":true,\"actualOriginal110And45Palettes\":true,\"actualNativeGBufferAndD32\":true,\"originalCPUSkyCube\":true,\"canonicalCubeFaces\":6,\"cubeFaceSize\":64,\"originalAnalyticLUTs\":true,\"actualClass2ReflectionProbeF\":true,\"originalLookupMINNearestMAGLinear\":true,\"heldNativeConsumerFence\":true,\"materialBounds\":[0.0041,0.0041,0.00006,0.002],\"HDRBound\":0.002,\"depthBound\":0.00002,\"allOriginalPixelsCompared\":true,\"boundsChanged\":false,\"croppedPixels\":0,\"excludedPixels\":0,\"GLAtlasUploadsToNative\":0,\"GLSceneProbeUploadsToNative\":0,\"liveViewerExecuted\":false,\"liveAdmissionMeasured\":false,\"productionPerformanceMeasured\":false,\"controlNames\":[";
    for(unsigned at=0;at<controlCount;++at){if(at)f<<',';f<<std::quoted(controlNames[at]);}f<<",\"PBR-specular-occlusion-disabled\",\"legacy-specular-occlusion-disabled\"],\"controlBaselines\":[";
    for(unsigned at=0;at<controlCount;++at){if(at)f<<',';f<<controlBases[at];}f<<",2,7],\"controlExecutionOrder\":[20,21";
    for(unsigned at=16;at<32;++at)for(unsigned kind=0;kind<controlCount;++kind)if(controlBases[kind]==at)f<<','<<kind;f<<"],\"controlChangedPixels\":";bind::array(f,changed);f<<",\"GLControlChangedPixels\":";bind::array(f,glChanged);f<<",\"maskAlphaSuppressedPixels\":";bind::array(f,maskSuppressed);f<<",\"files\":[";
    for(unsigned at=0;at<files.size();++at){if(at)f<<',';f<<std::quoted(files[at]);}f<<"]}\n";check(f.good(),"whole world nonwater report is published only after all strict native/stock comparisons");}
}

int main(int argc,char** argv){namespace test=class2_world_test;test::cpu();if(argc==2&&!std::strcmp(argv[1],"--cpu-only"))return 0;
    require(argc==3&&!std::strcmp(argv[1],"--output"),"usage: --cpu-only | --output <new-directory>");
    Microsoft::WRL::ComPtr<ID3D12Debug> debug;require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"whole world hardware debug layer");debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<IDXGIFactory6> factory;Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;Microsoft::WRL::ComPtr<ID3D12Device> device;require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"whole world factory");
    for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at){DXGI_ADAPTER_DESC1 desc{};require(SUCCEEDED(adapter->GetDesc1(&desc)),"whole world adapter metadata");if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))){std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl;break;}adapter.Reset();}
    require(device!=nullptr,"whole world refuses software GPU");Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(1000000)),"whole world complete debug evidence");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();mesh_spatial_test::diagnosticDevice=device.Get();
    D3D12_COMMAND_QUEUE_DESC desc{};Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"whole world native queue");mesh_spatial_test::diagnosticQueue=queue.Get();
    spatial_alpha_test::gl_oracle::Context context;glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);impostor_test::Oracle stock;test::Oracle oracle(stock);const auto* renderer=reinterpret_cast<const char*>(glGetString(GL_RENDERER));require(renderer!=nullptr,"whole stock GL renderer");
    test::Artifacts output(std::filesystem::absolute(std::filesystem::u8path(argv[2])));test::run(output,oracle,device.Get(),queue.Get());for(const auto& span:mesh_spatial_test::producerClears)impostor_test::clearSpans.push_back(span);impostor_test::validateDebug();output.report(renderer);
    std::cout<<"PASS class2 world GPU cases=32 controls=22 materialPairs=32 HDRPairs=142 auxiliaryMaskCases=2 artifacts=447 WaterSeparate=1 boundsChanged=0"<<std::endl;return 0;}
