// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_gl_impostor_material_probe_capture.h"

// Independent GL source/reference implementation. The production native
// source shader is never used here. Original GL programs consume their own
// independently filtered cube arrays and original authored asset textures.
// Extra outputs observe triangle ownership and the unchanged legacy provider.
namespace probe_binding_test::modern_material_alpha_test::gl_oracle
{
struct Api:pf::GlApi
{
    PFNGLBINDFRAGDATALOCATIONPROC output=entry<PFNGLBINDFRAGDATALOCATIONPROC>("glBindFragDataLocation");
    PFNGLDRAWBUFFERSPROC buffers=entry<PFNGLDRAWBUFFERSPROC>("glDrawBuffers");
    PFNGLCOLORMASKIPROC mask=entry<PFNGLCOLORMASKIPROC>("glColorMaski");
    PFNGLDISABLEVERTEXATTRIBARRAYPROC disable=entry<PFNGLDISABLEVERTEXATTRIBARRAYPROC>("glDisableVertexAttribArray");
    PFNGLBLENDEQUATIONSEPARATEPROC equation=entry<PFNGLBLENDEQUATIONSEPARATEPROC>("glBlendEquationSeparate");
    PFNGLGETUNIFORMBLOCKINDEXPROC block=entry<PFNGLGETUNIFORMBLOCKINDEXPROC>("glGetUniformBlockIndex");
    PFNGLUNIFORMBLOCKBINDINGPROC blockBinding=entry<PFNGLUNIFORMBLOCKBINDINGPROC>("glUniformBlockBinding");
    PFNGLBINDBUFFERBASEPROC base=entry<PFNGLBINDBUFFERBASEPROC>("glBindBufferBase");
    PFNGLGETUNIFORMINDICESPROC glGetUniformIndices=entry<PFNGLGETUNIFORMINDICESPROC>("glGetUniformIndices");
    PFNGLGETACTIVEUNIFORMSIVPROC glGetActiveUniformsiv=entry<PFNGLGETACTIVEUNIFORMSIVPROC>("glGetActiveUniformsiv");
    PFNGLGETUNIFORMBLOCKINDEXPROC glGetUniformBlockIndex=entry<PFNGLGETUNIFORMBLOCKINDEXPROC>("glGetUniformBlockIndex");
    PFNGLGETACTIVEUNIFORMBLOCKIVPROC glGetActiveUniformBlockiv=entry<PFNGLGETACTIVEUNIFORMBLOCKIVPROC>("glGetActiveUniformBlockiv");
    PFNGLGETINTEGERI_VPROC glGetIntegeri_v=entry<PFNGLGETINTEGERI_VPROC>("glGetIntegeri_v");
    PFNGLGETINTEGER64I_VPROC glGetInteger64i_v=entry<PFNGLGETINTEGER64I_VPROC>("glGetInteger64i_v");
    PFNGLGETNAMEDBUFFERPARAMETERIVPROC glGetNamedBufferParameteriv=entry<PFNGLGETNAMEDBUFFERPARAMETERIVPROC>("glGetNamedBufferParameteriv");
    PFNGLGETNAMEDBUFFERSUBDATAPROC glGetNamedBufferSubData=entry<PFNGLGETNAMEDBUFFERSUBDATAPROC>("glGetNamedBufferSubData");
    PFNGLGETTEXTUREPARAMETERFVPROC glGetTextureParameterfv=entry<PFNGLGETTEXTUREPARAMETERFVPROC>("glGetTextureParameterfv");
    PFNGLGETTEXTURELEVELPARAMETERIVPROC glGetTextureLevelParameteriv=entry<PFNGLGETTEXTURELEVELPARAMETERIVPROC>("glGetTextureLevelParameteriv");
};

struct Targets
{
    // Function addresses are copied by value; an externally held GL result
    // does not borrow the Oracle object's lifetime or any native capability.
    Api functions;
    Api* api=nullptr;
    GLuint fbo=0,depth=0;
    std::array<GLuint,6> colors{};
    ImpostorDepthCamera camera;
    explicit Targets(Api& value,bool source):functions(value),api(&functions)
    {
        api->glGenFramebuffers(1,&fbo);api->glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        const std::array<GLint,6> formats{{source?GL_RGBA8:GL_RGBA16F,GL_RGBA8,
            GL_RGBA16,GL_RGBA16F,GL_RGBA32F,GL_RGBA32F}};
        glGenTextures(static_cast<GLsizei>(colors.size()),colors.data());
        for(unsigned at=0;at<colors.size();++at)
        {
            glBindTexture(GL_TEXTURE_2D,colors[at]);
            glTexImage2D(GL_TEXTURE_2D,0,formats[at],extent,extent,0,GL_RGBA,GL_FLOAT,nullptr);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            api->glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0+at,GL_TEXTURE_2D,colors[at],0);
        }
        glGenTextures(1,&depth);glBindTexture(GL_TEXTURE_2D,depth);
        glTexImage2D(GL_TEXTURE_2D,0,source?GL_DEPTH_COMPONENT24:GL_DEPTH_COMPONENT32F,
            extent,extent,0,GL_DEPTH_COMPONENT,GL_FLOAT,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        api->glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,depth,0);
        const std::array<GLenum,6> outputs{{GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1,
            GL_COLOR_ATTACHMENT2,GL_COLOR_ATTACHMENT3,GL_COLOR_ATTACHMENT4,GL_COLOR_ATTACHMENT5}};
        api->buffers(static_cast<GLsizei>(outputs.size()),outputs.data());
        check(api->glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,
            "independent original GL source has four actual material formats/common D24 and separate observations");
        bind();glClearColor(0,0,0,0);glClearDepth(1);glDepthMask(GL_TRUE);
        for(unsigned at=0;at<6;++at)api->mask(at,GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    }
    void bind() const {api->glBindFramebuffer(GL_FRAMEBUFFER,fbo);glViewport(0,0,extent,extent);}
    std::array<Pixel,extent*extent> plane(unsigned at) const
    {
        bind();std::array<Pixel,extent*extent> bottom{},top{};
        glReadBuffer(GL_COLOR_ATTACHMENT0+at);glReadPixels(0,0,extent,extent,GL_RGBA,GL_FLOAT,bottom.data());
        for(unsigned y=0;y<extent;++y)for(unsigned x=0;x<extent;++x)top[y*extent+x]=bottom[(extent-1-y)*extent+x];
        return top;
    }
    Image read() const
    {
        Image result;for(unsigned at=0;at<4;++at)result.planes[at]=plane(at);
        std::array<float,extent*extent> bottom{};glReadPixels(0,0,extent,extent,GL_DEPTH_COMPONENT,GL_FLOAT,bottom.data());
        for(unsigned y=0;y<extent;++y)for(unsigned x=0;x<extent;++x)result.depth[y*extent+x]=bottom[(extent-1-y)*extent+x];
        return result;
    }
    ~Targets(){if(api){api->glDeleteFramebuffers(1,&fbo);glDeleteTextures(6,colors.data());glDeleteTextures(1,&depth);}}
};

struct Result
{
    Image first{},premask{},image{};
    Geometry geometry{};
    std::array<Geometry,2> legacyGlossObservations{};
    std::shared_ptr<Targets> resources;
    float legacyGlossMax=0;
    unsigned legacyGlossClampedComponents=0;
    unsigned productionBindingCaptures=0,productionBindingRejectedControls=0;
};

struct Oracle
{
    Api api;
    GLuint vao=0,vertices=0,indices=0,ubo=0,program=0,maskProgram=0,planarProgram=0,depthProgram=0;
    std::array<GLuint,10> programs{};
    std::array<float,16> sourceProjectionRows{},sourceInverseRows{};
    GLuint boundBrdf=0,boundLightFunc=0;
    std::vector<GLuint> assets;
    std::vector<std::pair<std::string,std::string>> originals,wrappers;
    explicit Oracle(pf::GlOracle& owner)
    {
        (void)owner;GLint maximum=0;glGetIntegerv(GL_MAX_DRAW_BUFFERS,&maximum);
        check(maximum>=6,"actual GL reference supports four source planes plus two independent observations");
        api.glGenVertexArrays(1,&vao);api.glGenBuffers(1,&vertices);api.glGenBuffers(1,&indices);api.glGenBuffers(1,&ubo);
        api.glClipControl(GL_LOWER_LEFT,GL_NEGATIVE_ONE_TO_ONE);glDepthRange(0,1);
        glDisable(GL_FRAMEBUFFER_SRGB);glDisable(GL_SCISSOR_TEST);glDisable(GL_DITHER);
        glDisable(GL_POLYGON_OFFSET_FILL);glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
        for(unsigned unit=0;unit<12;++unit)api.glBindSampler(unit,0);
        for(unsigned kind=0;kind<programs.size();++kind)programs[kind]=materialProgram(kind);
        maskProgram=link({{"class1/interface/debugV.glsl",GL_VERTEX_SHADER},
            {"class1/interface/debugF.glsl",GL_FRAGMENT_SHADER}},prefix(),false,false);
        planarProgram=link({{"class1/deferred/impostorV.glsl",GL_VERTEX_SHADER},
            {"class1/deferred/globalF.glsl",GL_FRAGMENT_SHADER},{"class1/environment/srgbF.glsl",GL_FRAGMENT_SHADER},
            {"class1/deferred/impostorF.glsl",GL_FRAGMENT_SHADER}},
            prefix()+"#define FIREDODO_IMPOSTOR_PBR 1\n#define HAS_EMISSIVE 1\n",false,true);
        createDepthProgram();
    }
    const auto& originalSources() const {return originals;}
    const auto& observationWrappers() const {return wrappers;}
    static std::string prefix()
    {
        return "#version 450 core\n#define REF_SAMPLE_COUNT 32\n#define REFMAP_LEVEL 0\n"
            "#define MAX_JOINTS_PER_MESH_OBJECT 110\n#define GBUFFER_FLAG_SKIP_ATMOS 0.0\n"
            "#define GBUFFER_FLAG_HAS_ATMOS 0.34\n#define GBUFFER_FLAG_HAS_PBR 0.67\n#define GBUFFER_FLAG_HAS_HDRI 1.0\n"
            "#define GET_GBUFFER_FLAG(data,flag) (abs(data-flag)<0.1)\n"
            "struct GBufferInfo{vec4 albedo;vec4 specular;vec3 normal;vec4 emissive;float gbufferFlag;float envIntensity;};\n";
    }
    std::string source(const std::string& path)
    {
        const auto text=pf::shader(path);const auto full="indra/newview/app_settings/shaders/"+path;
        if(std::none_of(originals.begin(),originals.end(),[&](const auto& item){return item.first==full;}))originals.emplace_back(full,text);
        return text;
    }
    void attach(GLuint target,GLenum stage,const std::string& text)
    {
        const auto shader=api.glCreateShader(stage);const char* bytes=text.c_str();
        api.glShaderSource(shader,1,&bytes,nullptr);api.glCompileShader(shader);GLint okay=0;
        api.glGetShaderiv(shader,GL_COMPILE_STATUS,&okay);
        if(!okay){char log[16384]{};api.glGetShaderInfoLog(shader,sizeof(log),nullptr,log);std::cerr<<log;}
        check(okay!=0,"complete unchanged original class3 material/probe/source shader compiles");
        api.glAttachShader(target,shader);api.glDeleteShader(shader);
    }
    void finish(GLuint target,bool mrt)
    {
        api.output(target,0,mrt?"frag_data":"frag_color");api.glLinkProgram(target);GLint okay=0;
        api.glGetProgramiv(target,GL_LINK_STATUS,&okay);
        if(!okay){char log[16384]{};api.glGetProgramInfoLog(target,sizeof(log),nullptr,log);std::cerr<<log;}
        check(okay!=0,"actual original source fragment links with untouched class3 default provider");
    }
    GLuint link(const std::vector<std::pair<std::string,GLenum>>& files,const std::string& head,bool observe,bool mrt)
    {
        const GLuint target=observe?0:api.glCreateProgram();
        if(!observe)for(const auto& item:files)
        {
            auto text=source(item.first);const bool entrypoint=observe && item.second==GL_FRAGMENT_SHADER &&
                (item.first=="class2/deferred/pbralphaF.glsl"||item.first=="class3/deferred/materialF.glsl");
            const std::string entryHead=entrypoint?"#define main originalMaterialMain\n":"";
            attach(target,item.second,head+(item.second==GL_FRAGMENT_SHADER?"#define FRAGMENT_SHADER 1\n":"")+entryHead+text);
        }
        if(observe)
        {
            const bool pbr=head.find("#define MODERN_PBR_REFERENCE")!=std::string::npos;
            std::string body=R"(
layout(location=4) out vec4 observedGeometry;
layout(location=5) out vec4 observedLegacyGloss;
uniform float triangleBase;
void originalMaterialMain();
void main(){originalMaterialMain();
observedGeometry=vec4(dFdxFine(gl_FragCoord.z),-dFdyFine(gl_FragCoord.z),triangleBase+float(gl_PrimitiveID),1);
observedLegacyGloss=vec4(0);
)";
            if(!pbr)body+=R"(
float gloss=specular_color.a;vec3 norm=getNormal(gloss);vec4 spec=getSpecular();
vec3 sunlit,amblit,additive,atten;
calcAtmosphericVarsLinear(vary_position,norm,sun_up_factor==1?sun_dir:moon_dir,sunlit,amblit,additive,atten);
vec3 ambient=amblit,glossenv,legacyenv;
sampleReflectionProbesLegacy(ambient,glossenv,legacyenv,vary_position.xy*.5+.5,vary_position,norm,gloss,env_intensity*spec.a,true,amblit);
observedLegacyGloss=vec4(glossenv,1);
)";
            body+="}\n";
            // getNormal/getSpecular and vary_position declarations must be in
            // the same compilation unit as the unchanged original fragment.
            const auto path=pbr?"class2/deferred/pbralphaF.glsl":"class3/deferred/materialF.glsl";
            // The unchanged entry and observation belong to one compilation
            // unit; its renamed main still performs the original arithmetic.
            const GLuint complete=api.glCreateProgram();
            for(const auto& item:files)
            {
                const bool entrypoint=item.first==path && item.second==GL_FRAGMENT_SHADER;
                attach(complete,item.second,head+(item.second==GL_FRAGMENT_SHADER?"#define FRAGMENT_SHADER 1\n":"")+
                    (entrypoint?"#define main originalMaterialMain\n":"")+source(item.first)+
                    (entrypoint?"\n#undef main\n"+body:""));
            }
            const auto label=pbr?"class3-pbr-source-observation-wrapper":"class3-legacy-source-observation-wrapper";
            if(std::none_of(wrappers.begin(),wrappers.end(),[&](const auto& item){return item.first==label;}))wrappers.emplace_back(label,body);
            finish(complete,false);return complete;
        }
        finish(target,mrt);return target;
    }
    GLuint materialProgram(unsigned kind)
    {
        const bool pbr=kind>=8,rigged=(kind&1)!=0;const unsigned maps=pbr?3:kind/2;
        std::string head=prefix()+"#define DIFFUSE_ALPHA_MODE 1\n";
        if(rigged)head+="#define HAS_SKIN 1\n";
        if(maps&1)head+="#define HAS_NORMAL_MAP 1\n";
        if(maps&2)head+="#define HAS_SPECULAR_MAP 1\n";
        if(pbr)head+="#define MODERN_PBR_REFERENCE 1\n#define HAS_EMISSIVE_MAP 1\n#define USE_VERTEX_COLOR 1\n";
        std::vector<std::pair<std::string,GLenum>> files;
        for(const char* path:{"class1/windlight/atmosphericsVarsV.glsl","class1/windlight/atmosphericsHelpersV.glsl",
            "class1/environment/srgbF.glsl","class1/windlight/atmosphericsFuncs.glsl","class1/windlight/atmosphericsV.glsl",
            "class1/deferred/textureUtilV.glsl","class1/objects/nonindexedTextureV.glsl"})files.emplace_back(path,GL_VERTEX_SHADER);
        if(rigged)files.emplace_back("class1/avatar/objectSkinV.glsl",GL_VERTEX_SHADER);
        files.emplace_back(pbr?"class1/deferred/pbralphaV.glsl":"class1/deferred/materialV.glsl",GL_VERTEX_SHADER);
        for(const char* path:{"class1/deferred/globalF.glsl","class1/environment/srgbF.glsl",
            "class1/windlight/atmosphericsVarsF.glsl","class1/windlight/atmosphericsHelpersF.glsl",
            "class1/deferred/deferredUtil.glsl","class1/windlight/gammaF.glsl","class1/windlight/atmosphericsFuncs.glsl",
            "class1/windlight/atmosphericsF.glsl","class1/environment/waterFogF.glsl",
            "class3/deferred/screenSpaceReflUtil.glsl","class3/deferred/reflectionProbeF.glsl"})files.emplace_back(path,GL_FRAGMENT_SHADER);
        files.emplace_back(pbr?"class2/deferred/pbralphaF.glsl":"class3/deferred/materialF.glsl",GL_FRAGMENT_SHADER);
        return link(files,head,true,false);
    }
    GLint location(const char* name){return api.glGetUniformLocation(program,name);}
    void f(const char* name,float value){api.glUniform1f(location(name),value);}
    void i(const char* name,int value){api.glUniform1i(location(name),value);}
    void v3(const char* name,const std::array<float,3>& value){api.glUniform3fv(location(name),1,value.data());}
    void v4(const char* name,const std::array<float,4>& value){api.glUniform4fv(location(name),1,value.data());}
    void matrix(const char* name,const std::array<float,16>& value){api.glUniformMatrix4fv(location(name),1,GL_TRUE,value.data());}
    void texture(const char* name,unsigned unit,GLuint object,GLenum target=GL_TEXTURE_2D)
    {api.glActiveTexture(GL_TEXTURE0+unit);glBindTexture(target,object);api.glUniform1i(location(name),static_cast<GLint>(unit));}
    GLuint upload(const SkyTextureSnapshot& image)
    {
        check(image.validate()==SkyTextureCheck::Ready,"GL reference uploads original owned asset/LUT only");
        // Asset creation must not replace a sampler already bound on the
        // current unit (in particular lightFunc before the first diffuse).
        GLint previous=0;glGetIntegerv(GL_TEXTURE_BINDING_2D,&previous);
        GLuint object=0;glGenTextures(1,&object);assets.push_back(object);glBindTexture(GL_TEXTURE_2D,object);
        for(unsigned mip=0;mip<image.mips.size();++mip)
        {
            const auto& value=image.mips[mip];const bool fp=image.format==SkyTextureFormat::LinearRGBA32F;
            glTexImage2D(GL_TEXTURE_2D,static_cast<GLint>(mip),fp?GL_RGBA32F:
                (image.format==SkyTextureFormat::SRGBA8?GL_SRGB8_ALPHA8:GL_RGBA8),value.width,value.height,
                0,GL_RGBA,fp?GL_FLOAT:GL_UNSIGNED_BYTE,value.bytes.data());
        }
        const auto wrap=[](SkyTextureWrap mode){return mode==SkyTextureWrap::Repeat?GL_REPEAT:
            mode==SkyTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE;};
        const auto filter=image.filter==SkyTextureFilter::Point?GL_NEAREST:image.filter==SkyTextureFilter::Trilinear?
            GL_LINEAR_MIPMAP_LINEAR:image.filter==SkyTextureFilter::NearestMipLinear?GL_NEAREST_MIPMAP_LINEAR:GL_LINEAR;
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,filter);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,image.filter==SkyTextureFilter::Point?GL_NEAREST:GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap(image.u));glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap(image.v));
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,static_cast<GLint>(*image.lastMip));
        glBindTexture(GL_TEXTURE_2D,static_cast<GLuint>(previous));return object;
    }
    void environment(const ImpostorMaterialAlphaLighting& captured,GLuint radiance,GLuint irradiance,bool forceMip0)
    {
        const auto& p=captured.modernPbr;
        std::array<std::uint8_t,49248> bytes{};
        const std::array<float,4> sphere{{p.defaultProbeCenterEye[0],p.defaultProbeCenterEye[1],p.defaultProbeCenterEye[2],p.defaultProbeRadius}};
        const std::array<float,4> params{{p.irradianceScale,p.radianceScale,1,p.defaultProbeCenterEye[2]-p.defaultProbeRadius}};
        const std::array<std::int32_t,4> index{{0,-1,0,0}};const std::int32_t count=1;
        std::memcpy(bytes.data()+16448,sphere.data(),sizeof(sphere));std::memcpy(bytes.data()+20544,params.data(),sizeof(params));
        std::memcpy(bytes.data()+24656,index.data(),sizeof(index));std::memcpy(bytes.data()+49232,&count,sizeof(count));
        api.glBindBuffer(GL_UNIFORM_BUFFER,ubo);api.glBufferData(GL_UNIFORM_BUFFER,bytes.size(),bytes.data(),GL_DYNAMIC_DRAW);
        const auto block=api.block(program,"ReflectionProbes");check(block!=GL_INVALID_INDEX,"actual class3 source consumes complete ReflectionProbes block");
        api.blockBinding(program,block,0);api.base(GL_UNIFORM_BUFFER,0,ubo);
        for(const auto& item:std::array<std::pair<const char*,GLuint>,2>{{{"reflectionProbes",radiance},{"irradianceProbes",irradiance}}})
        {
            const unsigned unit=item.first==std::string("reflectionProbes")?6u:7u;
            texture(item.first,unit,item.second,GL_TEXTURE_CUBE_MAP_ARRAY);
            glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MIN_FILTER,unit==6?GL_LINEAR_MIPMAP_LINEAR:GL_LINEAR);
            glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_WRAP_R,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_COMPARE_MODE,GL_NONE);
            glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_BASE_LEVEL,0);
            glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MAX_LEVEL,unit==6&&!forceMip0?static_cast<GLint>(p.maxProbeLod):0);
        }
        f("max_probe_lod",p.maxProbeLod);i("cube_snapshot",0);i("has_planar_mirror",0);f("mirror_flag",0);f("is_mirror",0);
        api.glUniformMatrix3fv(location("env_mat"),1,GL_TRUE,p.environmentTransform.data());matrix("inv_proj",sourceInverseRows);
        boundBrdf=upload(p.brdf);boundLightFunc=upload(p.legacyLightFunc);
        texture("brdfLut",4,boundBrdf);texture("lightFunc",5,boundLightFunc);
        // Stock lightFunc uses POINT minification and LINEAR magnification;
        // restricting its single resource mip does not force magnification.
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    }
    template<class Lights>void lights(const Lights& value)
    {
        api.glUniform4fv(location("light_position"),8,value.position[0].data());
        api.glUniform4fv(location("light_attenuation"),8,value.attenuation[0].data());
        std::array<float,24> direction{},diffuse{};
        for(unsigned at=0;at<8;++at)for(unsigned lane=0;lane<3;++lane)
        {direction[at*3+lane]=value.direction[at][lane];diffuse[at*3+lane]=value.diffuse[at][lane];}
        api.glUniform3fv(location("light_direction"),8,direction.data());api.glUniform3fv(location("light_diffuse"),8,diffuse.data());
    }
    void common(const GrassDrawMatrices& pose,const std::array<float,16>& animation,const AlphaBlendDrawState& state,
        const ImpostorMaterialAlphaLighting& captured,GLuint radiance,GLuint irradiance,bool forceMip0,float triangle)
    {
        auto clip=pose.modelViewProjection;
        for(unsigned col=0;col<4;++col)clip[8+col]=2*pose.modelViewProjection[8+col]-pose.modelViewProjection[12+col];
        matrix(!pose.skin.joints.empty()?"projection_matrix":"modelview_projection_matrix",clip);
        matrix("modelview_matrix",pose.modelView);matrix("texture_matrix0",animation);
        matrix("projection_matrix",sourceProjectionRows);matrix("proj_mat",sourceProjectionRows);
        if(!pose.skin.joints.empty())
        {
            std::vector<std::array<float,12>> palette;for(const auto& joint:pose.skin.joints)palette.push_back(skinJointFromOpenGL(joint));
            api.glUniformMatrix3x4fv(location("matrixPalette"),static_cast<GLsizei>(palette.size()),GL_FALSE,palette[0].data());
        }
        else
        {
            std::array<float,9> normal{};for(unsigned row=0;row<3;++row)for(unsigned col=0;col<3;++col)normal[row*3+col]=pose.normalTransform[row*4+col];
            api.glUniformMatrix3fv(location("normal_matrix"),1,GL_TRUE,normal.data());
        }
        const auto& l=captured.lighting;const auto& a=captured.atmosphere;
        i("classic_mode",0);i("sun_up_factor",1);v3("sun_dir",l.lightDirection);v3("moon_dir",l.lightDirection);
        v3("lightnorm",l.lightNorm);v3("sunlight_color",l.sunlight);v3("moonlight_color",l.sunlight);
        v3("ambient_color",l.ambient);v3("blue_density",l.blueDensity);v3("blue_horizon",a.blueHorizon);v3("glow",a.glow);
        f("haze_density",l.hazeDensity);f("cloud_shadow",l.cloudShadow);f("density_multiplier",l.densityMultiplier);
        f("max_y",l.maxY);f("sky_sunlight_scale",l.skySunlightScale);f("sky_ambient_scale",l.skyAmbientScale);
        f("haze_horizon",a.hazeHorizon);f("distance_multiplier",a.distanceMultiplier);
        f("sun_moon_glow_factor",a.sunMoonGlowFactor);f("sky_hdr_scale",a.skyHdrScale);
        v4("waterPlane",state.waterPlane);v4("waterFogColor",a.waterFogColor);f("waterSign",state.waterSign);
        f("waterFogDensity",a.waterFogDensity);f("waterFogKS",a.waterFogKS);f("minimum_alpha",state.minimumAlpha);
        f("triangleBase",triangle);environment(captured,radiance,irradiance,forceMip0);
        state.depthTest?glEnable(GL_DEPTH_TEST):glDisable(GL_DEPTH_TEST);glDepthFunc(state.depthFunction);glDepthMask(state.depthWrite?GL_TRUE:GL_FALSE);
        state.blendEnabled?glEnable(GL_BLEND):glDisable(GL_BLEND);
        api.glBlendFuncSeparate(state.blendSource,state.blendDestination,state.alphaBlendSource,state.alphaBlendDestination);
        api.equation(state.blendEquationRgb,state.blendEquationAlpha);
        if(state.cullMode==AlphaBlendCullMode::None)glDisable(GL_CULL_FACE);
        else{glEnable(GL_CULL_FACE);glCullFace(state.cullMode==AlphaBlendCullMode::Back?GL_BACK:GL_FRONT);}
        glFrontFace(GL_CCW);glDisable(GL_POLYGON_OFFSET_FILL);
        for(unsigned at=0;at<6;++at)
        {
            const unsigned mask=at==0?state.colorWriteMask:(at==4?(state.depthWrite?15u:0u):(at==5?15u:0u));
            api.mask(at,(mask&1)?GL_TRUE:GL_FALSE,(mask&2)?GL_TRUE:GL_FALSE,(mask&4)?GL_TRUE:GL_FALSE,(mask&8)?GL_TRUE:GL_FALSE);
            if(at>=4)api.glDisablei(GL_BLEND,at);
        }
    }
    template<class Vertex>void geometry(const std::vector<Vertex>& source,const std::vector<std::uint32_t>& elements,
        std::uint32_t firstVertex,std::uint32_t count,std::uint32_t firstIndex,std::uint32_t indexCount,bool pbr)
    {
        api.glBindVertexArray(vao);api.glBindBuffer(GL_ARRAY_BUFFER,vertices);
        api.glBufferData(GL_ARRAY_BUFFER,static_cast<GLsizeiptr>(count*sizeof(Vertex)),source.data()+firstVertex,GL_STREAM_DRAW);
        api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,indices);
        std::vector<std::uint32_t> localIndices;
        for(unsigned at=0;at<indexCount;++at)localIndices.push_back(elements[firstIndex+at]-firstVertex);
        api.glBufferData(GL_ELEMENT_ARRAY_BUFFER,static_cast<GLsizeiptr>(indexCount*sizeof(std::uint32_t)),localIndices.data(),GL_STREAM_DRAW);
        std::vector<GLuint> enabled;
        const auto field=[&](const char* name,int lanes,GLenum type,bool normalized,std::size_t offset)
        {
            const auto at=api.glGetAttribLocation(program,name);if(at<0)return;api.glEnableVertexAttribArray(at);
            api.glVertexAttribPointer(at,lanes,type,normalized?GL_TRUE:GL_FALSE,sizeof(Vertex),reinterpret_cast<const void*>(offset));
            enabled.push_back(static_cast<GLuint>(at));
        };
        field("position",3,GL_FLOAT,false,offsetof(Vertex,position));field("normal",3,GL_FLOAT,false,offsetof(Vertex,normal));
        field("tangent",4,GL_FLOAT,false,offsetof(Vertex,tangent));field("diffuse_color",4,GL_UNSIGNED_BYTE,true,offsetof(Vertex,color));
        field("texcoord0",2,GL_FLOAT,false,offsetof(Vertex,uv));
        if(!pbr){field("texcoord1",2,GL_FLOAT,false,offsetof(Vertex,uv)+8);field("texcoord2",2,GL_FLOAT,false,offsetof(Vertex,uv)+16);}
        field("weight4",4,GL_FLOAT,false,offsetof(Vertex,weights));glDrawElements(GL_TRIANGLES,indexCount,GL_UNSIGNED_INT,nullptr);
        for(auto at:enabled)api.disable(at);
    }
    void observeBinding(const ImpostorMaterialAlphaLighting& captured,GLuint radiance,GLuint irradiance,
        bool pbr,bool rigged,bool forceMip0,Result& result)
    {
        const auto& p=captured.modernPbr;ImpostorMaterialDefaultProbeExpected expected;
        expected.probe.irradianceTexture=irradiance;expected.probe.uniformBuffer=ubo;
        expected.probe.uniformBufferBytes=49248;expected.probe.count=1;
        expected.probe.environmentTransform=p.environmentTransform;
        expected.probe.sphere={{p.defaultProbeCenterEye[0],p.defaultProbeCenterEye[1],p.defaultProbeCenterEye[2],p.defaultProbeRadius}};
        expected.probe.parameters={{p.irradianceScale,p.radianceScale,1,p.defaultProbeCenterEye[2]-p.defaultProbeRadius}};
        expected.probe.index={{0,-1,0,0}};expected.radianceTexture=radiance;expected.maxProbeLod=p.maxProbeLod;
        GLint width=0,layers=0;api.glGetTextureLevelParameteriv(radiance,0,GL_TEXTURE_WIDTH,&width);
        api.glGetTextureLevelParameteriv(radiance,0,GL_TEXTURE_DEPTH,&layers);
        check(width>0 && layers>0 && layers%6==0,"actual original GL radiance cube-array shape is witnessed before observer");
        expected.radianceResolution=static_cast<std::uint32_t>(width);expected.radianceCubeCount=static_cast<std::uint32_t>(layers/6);
        api.glGetTextureLevelParameteriv(irradiance,0,GL_TEXTURE_WIDTH,&width);
        api.glGetTextureLevelParameteriv(irradiance,0,GL_TEXTURE_DEPTH,&layers);
        check(width>0 && layers>0 && layers%6==0,"actual original GL irradiance cube-array shape is witnessed before observer");
        expected.irradianceResolution=static_cast<std::uint32_t>(width);expected.irradianceCubeCount=static_cast<std::uint32_t>(layers/6);
        expected.lookupTexture=pbr?boundBrdf:boundLightFunc;expected.pbr=pbr;expected.rigged=rigged;
        for(unsigned row=0;row<4;++row)for(unsigned column=0;column<4;++column)
        {
            expected.projectionGL[column*4+row]=sourceProjectionRows[row*4+column];
            expected.inverseProjectionGL[column*4+row]=sourceInverseRows[row*4+column];
        }
        ImpostorMaterialDefaultProbeObservation actual;std::string diagnostic;
        const bool admitted=captureImpostorMaterialDefaultProbeBindings(api,program,expected,actual,diagnostic);
        if(forceMip0)
        {
            check(!admitted && diagnostic=="material-default-probe-cube-shape-or-sampling",
                "intentional original GL mip-loss control is rejected by the real production sampler observer");
            ++result.productionBindingRejectedControls;
        }
        else
        {
            if(!admitted)std::cerr<<"Actual class3 production binding observer: "<<diagnostic<<" pbr="<<pbr<<" rigged="<<rigged<<std::endl;
            check(admitted && actual.valid(),"real production material observer admits actual original linked source-eye bindings");
            ++result.productionBindingCaptures;
        }
    }
    Result render(const ImpostorMaterialSourcePacket& input,GLuint radiance,GLuint irradiance,bool forceMip0=false)
    {
        check(input.valid() && radiance && irradiance,"GL source reference takes original CPU geometry and independent GL publication");
        Result result;result.resources=std::make_shared<Targets>(api,true);result.resources->camera=input.depthCamera;
        sourceProjectionRows=input.depthCamera.projection;
        // This fixture owns its authored dyadic native camera, whose original
        // GL clip conversion is exactly representable, unlike inferred live
        // source matrices. The production bridge observes original GL values.
        for(unsigned column=0;column<4;++column)sourceProjectionRows[8+column]=
            2*input.depthCamera.projection[8+column]-input.depthCamera.projection[12+column];
        check(impostorDepthInverse(sourceProjectionRows,sourceInverseRows),"actual authored original GL source projection is invertible");
        for(unsigned sweep=0;sweep<2;++sweep)
        {
            const auto& post=input.alphaPost[sweep];
            for(unsigned phase=0;phase<2;++phase)for(std::size_t event=0;event<post.events.size();++event)
            {
                const auto& item=post.events[event];const bool pbr=item.bank==ImpostorMaterialAlphaBank::Pbr;
                check(pbr||item.bank==ImpostorMaterialAlphaBank::Legacy,"fixed modern reference matrix uses actual lit material alpha banks only");
                const bool rigged=pbr?post.pbr.draws()[item.draw].skinned:post.legacy.draws()[item.draw].skinned;
                if((rigged?0u:1u)!=phase)continue;
                const auto maps=pbr?3u:(post.legacy.draws()[item.draw].material.hasNormalMap?1u:0u)|
                    (post.legacy.draws()[item.draw].material.hasSpecularMap?2u:0u);
                program=programs[pbr?8u+(rigged?1u:0u):maps*2+(rigged?1u:0u)];api.glUseProgram(program);
                const float triangle=static_cast<float>(input.alphaEventTriangleBase(sweep,event));
                if(pbr)
                {
                    const auto& draw=post.pbr.draws()[item.draw];
                    common(post.pbrView.matrices[item.draw],draw.textureMatrix,draw.state,post.litInputs,radiance,irradiance,forceMip0,triangle);
                    for(unsigned role=0;role<4;++role)
                    {
                        const std::array<const char*,4> names{{"diffuseMap","bumpMap","specularMap","emissiveMap"}};
                        texture(names[role],role,upload(post.pbr.textures()[draw.textureIndices[role]]));
                        std::array<GLint,4> swizzle{};std::copy(draw.material.textureSwizzles[role].begin(),draw.material.textureSwizzles[role].end(),swizzle.begin());
                        glTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_RGBA,swizzle.data());
                        const std::array<const char*,4> transform{{"texture_base_color_transform","texture_normal_transform","texture_metallic_roughness_transform","texture_emissive_transform"}};
                        api.glUniform4fv(location(transform[role]),2,draw.material.textureTransforms[role].data());
                    }
                    f("metallicFactor",draw.material.metallicFactor);f("roughnessFactor",draw.material.roughnessFactor);v3("emissiveColor",draw.material.emissiveColor);
                    lights(draw.lights);
                    entry<PFNGLUNIFORM2FVPROC>("glUniform2fv")(location("light_deferred_attenuation"),8,draw.lights.deferredAttenuation[0].data());
                    observeBinding(post.litInputs,radiance,irradiance,true,rigged,forceMip0,result);
                    geometry(post.pbr.vertices(),post.pbr.indices(),draw.firstVertex,draw.vertexCount,draw.firstIndex,draw.indexCount,true);
                }
                else
                {
                    const auto& draw=post.legacy.draws()[item.draw];
                    common(post.legacyView.matrices[item.draw],draw.textureMatrix,draw.state,post.litInputs,radiance,irradiance,forceMip0,triangle);
                    const std::array<const char*,3> names{{"diffuseMap","bumpMap","specularMap"}};
                    for(unsigned role=0;role<3;++role)texture(names[role],role,upload(post.legacy.textures()[draw.textureIndices[role]]));
                    v4("specular_color",draw.material.specularColor);f("env_intensity",draw.material.envIntensity);
                    f("emissive_brightness",draw.material.emissiveBrightness);lights(draw.lights);
                    observeBinding(post.litInputs,radiance,irradiance,false,rigged,forceMip0,result);
                    geometry(post.legacy.vertices(),post.legacy.indices(),draw.firstVertex,draw.vertexCount,draw.firstIndex,draw.indexCount,false);
                }
                check(glGetError()==GL_NO_ERROR,"actual original class3 material source preserves every authored state/asset/pose without GL errors");
            }
            if(!sweep)result.first=result.resources->read();else result.premask=result.resources->read();
            const auto gloss=result.resources->plane(5);
            result.legacyGlossObservations[sweep]=gloss;
            for(const auto& pixel:gloss)for(unsigned lane=0;lane<3;++lane)
            {result.legacyGlossMax=std::max(result.legacyGlossMax,pixel[lane]);if(pixel[3]>0 && pixel[lane]==10)++result.legacyGlossClampedComponents;}
        }
        mask();result.image=result.resources->read();result.geometry=result.resources->plane(4);
        // The GL-only sampler-loss control never leaks its mip restriction to
        // another original program/case, and never changes native resources.
        api.glActiveTexture(GL_TEXTURE0+6);glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,radiance);
        glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MAX_LEVEL,static_cast<GLint>(input.alphaPost[0].litInputs.modernPbr.maxProbeLod));
        check(glGetError()==GL_NO_ERROR,"complete independent source/tape/mask reference remains clean");return result;
    }
    void mask()
    {
        program=maskProgram;api.glUseProgram(program);matrix("modelview_projection_matrix",identity());v4("color",{{1,1,1,1}});
        glEnable(GL_DEPTH_TEST);glDepthFunc(GL_GREATER);glDepthMask(GL_FALSE);glDisable(GL_BLEND);glDisable(GL_CULL_FACE);
        for(unsigned at=0;at<6;++at)api.mask(at,GL_FALSE,GL_FALSE,GL_FALSE,at==0?GL_TRUE:GL_FALSE);
        const std::array<std::array<float,3>,6> corners{{{{-1,-1,impostorMaskClipZ}},{{1,-1,impostorMaskClipZ}},{{-1,1,impostorMaskClipZ}},
            {{-1,1,impostorMaskClipZ}},{{1,-1,impostorMaskClipZ}},{{1,1,impostorMaskClipZ}}}};
        api.glBindVertexArray(vao);api.glBindBuffer(GL_ARRAY_BUFFER,vertices);api.glBufferData(GL_ARRAY_BUFFER,sizeof(corners),corners.data(),GL_STREAM_DRAW);
        const auto at=api.glGetAttribLocation(program,"position");check(at>=0,"actual stock debug mask consumes its source clip vertices");
        api.glEnableVertexAttribArray(at);api.glVertexAttribPointer(at,3,GL_FLOAT,GL_FALSE,sizeof(corners[0]),nullptr);
        glDrawArrays(GL_TRIANGLES,0,6);api.disable(at);
    }
    void createDepthProgram();
    Image terminal(const Result& input,const ImpostorBillboardDraw& draw,bool depth);
    ~Oracle()
    {
        api.glUseProgram(0);for(auto value:programs)api.glDeleteProgram(value);
        for(auto value:{maskProgram,planarProgram,depthProgram})if(value)api.glDeleteProgram(value);
        if(!assets.empty())glDeleteTextures(static_cast<GLsizei>(assets.size()),assets.data());
        api.glDeleteBuffers(1,&vertices);api.glDeleteBuffers(1,&indices);api.glDeleteBuffers(1,&ubo);api.glDeleteVertexArrays(1,&vao);
    }
};

inline void Oracle::createDepthProgram()
{
    // This is the established independent GL geometric continuation, written
    // from source-camera rays/common D24/triangle metadata, not native HLSL.
    const std::string vertex=R"(
uniform mat4 sourceProjection,sourceView,mainProjection,mainView;
in vec2 texcoord0;out vec2 sourceUV;
void main(){sourceUV=texcoord0;vec4 p=inverse(sourceProjection)*vec4(texcoord0*2-1,.5,1);p/=p.w;
p=mainProjection*mainView*inverse(sourceView)*p;gl_Position=vec4(p.xy,0,p.w);}
)";
    const std::string fragment=R"(
uniform mat4 sourceProjection,sourceView,mainProjection,mainView;
uniform sampler2D diffuseMap,specularMap,normalMap,sourceDepth,sourceGeometry,emissiveMap;
uniform float minimum_alpha,maskThreshold;uniform int geometryMode;
in vec2 sourceUV;out vec4 frag_data[4];
vec4 decodeNormal(vec4 norm);vec4 encodeNormal(vec3 n,float env,float flag);
vec4 sourceNormal(vec2 uv,vec4 owner,ivec2 selectedPoint){
ivec2 extent=textureSize(normalMap,0);vec2 position=uv*vec2(extent)-.5;
ivec2 first=ivec2(floor(position));vec2 fraction=fract(position);vec4 sum=vec4(0);float total=0;bool complete=true;
for(int y=0;y<2;++y)for(int x=0;x<2;++x){
ivec2 at=clamp(first+ivec2(x,y),ivec2(0),extent-1);
float a=texelFetch(diffuseMap,at,0).a,z=texelFetch(sourceDepth,at,0).r;
bool covered=a>=minimum_alpha&&!isnan(z)&&!isinf(z)&&z>=0&&z<maskThreshold;
if(owner.w==1){vec4 tap=texelFetch(sourceGeometry,at,0);covered=covered&&tap.w==1&&tap.z==owner.z&&!any(isnan(tap))&&!any(isinf(tap));}
complete=complete&&covered;if(covered){vec2 weights=mix(vec2(1)-fraction,fraction,vec2(x,y));
float weight=weights.x*weights.y;sum+=texelFetch(normalMap,at,0)*weight;total+=weight;}}
if(complete)return texture(normalMap,uv);if(total>0)return sum/total;
ivec2 point=geometryMode!=0?selectedPoint:clamp(ivec2(floor(uv*vec2(extent))),ivec2(0),extent-1);return texelFetch(normalMap,point,0);}
void main(){if(any(lessThan(sourceUV,vec2(0)))||any(greaterThan(sourceUV,vec2(1))))discard;
ivec2 extent=textureSize(sourceDepth,0);vec2 nativeUv=vec2(sourceUV.x,1-sourceUV.y);
ivec2 nativePoint=clamp(ivec2(floor(nativeUv*vec2(extent))),ivec2(0),extent-1);ivec2 point=ivec2(nativePoint.x,extent.y-1-nativePoint.y);
vec4 color=geometryMode!=0?texelFetch(diffuseMap,point,0):texture(diffuseMap,sourceUV);if(color.a<minimum_alpha)discard;
float d=geometryMode!=0?texelFetch(sourceDepth,point,0).r:texture(sourceDepth,sourceUV).r;if(isnan(d)||isinf(d)||d<0||d>=maskThreshold)discard;
vec4 owner=geometryMode!=0?texelFetch(sourceGeometry,point,0):vec4(0);
if(owner.w!=0){if(any(isnan(owner))||any(isinf(owner))||owner.w!=1||owner.z<1||owner.z>16777216||owner.z!=floor(owner.z))discard;
vec2 delta=nativeUv*vec2(extent)-(vec2(nativePoint)+.5);d+=dot(owner.xy,delta);if(isnan(d)||isinf(d)||d<0||d>=1)discard;}
vec4 eye=inverse(sourceProjection)*vec4(sourceUV*2-1,d,1);if(eye.w<=0)discard;eye/=eye.w;
vec4 clip=mainProjection*mainView*inverse(sourceView)*eye;if(clip.w<=0||clip.z<0||clip.z>clip.w)discard;
gl_FragDepth=clip.z/clip.w;vec4 packedNormal=sourceNormal(sourceUV,owner,point);
frag_data[0]=vec4(color.rgb,0);frag_data[1]=texture(specularMap,sourceUV);
float flag=texelFetch(normalMap,point,0).w;bool pbr=abs(flag-GBUFFER_FLAG_HAS_PBR)<.1;
float outputFlag=pbr?flag:GBUFFER_FLAG_HAS_ATMOS;
if(all(equal(packedNormal,vec4(0))))frag_data[2]=vec4(0,0,0,outputFlag);
else{vec3 n=normalize(mat3(mainView*inverse(sourceView))*decodeNormal(packedNormal).xyz);
frag_data[2]=encodeNormal(n,packedNormal.z,outputFlag);}
frag_data[3]=pbr?texture(emissiveMap,sourceUV):vec4(0);}
)";
    wrappers.emplace_back("independent-gl-geometric-terminal-vertex",vertex);
    wrappers.emplace_back("independent-gl-geometric-terminal-fragment",fragment);
    depthProgram=api.glCreateProgram();attach(depthProgram,GL_VERTEX_SHADER,prefix()+vertex);
    attach(depthProgram,GL_FRAGMENT_SHADER,prefix()+"#define FRAGMENT_SHADER 1\n"+source("class1/deferred/globalF.glsl"));
    attach(depthProgram,GL_FRAGMENT_SHADER,prefix()+fragment);finish(depthProgram,true);
}

inline Image Oracle::terminal(const Result& input,const ImpostorBillboardDraw& draw,bool depth)
{
    check(input.resources && input.resources->camera.valid(),"terminal GL reference retains only its own original GL source/camera");
    Targets output(api,false);program=depth?depthProgram:planarProgram;api.glUseProgram(program);
    for(unsigned at=0;at<6;++at)api.mask(at,GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    if(depth)
    {
        matrix("sourceProjection",input.resources->camera.projection);matrix("sourceView",input.resources->camera.view);
        matrix("mainProjection",draw.depthCamera.projection);matrix("mainView",draw.depthCamera.view);
        f("maskThreshold",impostorMaskWindowZ);i("geometryMode",1);
    }
    else
    {
        auto clip=draw.modelViewProjection;for(unsigned col=0;col<4;++col)clip[8+col]=2*draw.modelViewProjection[8+col]-draw.modelViewProjection[12+col];
        matrix("modelview_projection_matrix",clip);matrix("texture_matrix0",draw.textureMatrix);f("impostor_pbr_materials",1);
    }
    f("minimum_alpha",draw.state.minimumAlpha);
    const std::array<const char*,6> names{{"diffuseMap","specularMap","normalMap","emissiveMap","sourceDepth","sourceGeometry"}};
    for(unsigned at=0;at<names.size();++at)
    {
        const auto object=at==4?input.resources->depth:at==5?input.resources->colors[4]:input.resources->colors[at];
        texture(names[at],at,object);const auto filter=at==0||at>=4?GL_NEAREST:GL_LINEAR;
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,filter);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,filter);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_MIRRORED_REPEAT);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_MIRRORED_REPEAT);
    }
    draw.state.depthTest?glEnable(GL_DEPTH_TEST):glDisable(GL_DEPTH_TEST);
    glDepthFunc(draw.state.depthFunction);glDepthMask(draw.state.depthWrite?GL_TRUE:GL_FALSE);glDisable(GL_BLEND);
    if(depth||!draw.state.cullEnabled)glDisable(GL_CULL_FACE);
    else{glEnable(GL_CULL_FACE);glCullFace(draw.state.cullFace);glFrontFace(draw.state.frontFace);}
    for(unsigned at=0;at<4;++at){const auto mask=draw.state.colorWriteMasks[at];
        api.mask(at,(mask&1)?GL_TRUE:GL_FALSE,(mask&2)?GL_TRUE:GL_FALSE,(mask&4)?GL_TRUE:GL_FALSE,(mask&8)?GL_TRUE:GL_FALSE);}
    api.glBindVertexArray(vao);api.glBindBuffer(GL_ARRAY_BUFFER,vertices);
    api.glBufferData(GL_ARRAY_BUFFER,sizeof(draw.vertices),draw.vertices.data(),GL_STREAM_DRAW);
    std::vector<GLuint> enabled;
    for(const auto& item:std::array<std::pair<const char*,std::size_t>,2>{{{"position",offsetof(ImpostorBillboardVertex,position)},
        {"texcoord0",offsetof(ImpostorBillboardVertex,uv)}}})
    {
        const auto at=api.glGetAttribLocation(program,item.first);if(at<0)continue;api.glEnableVertexAttribArray(at);
        api.glVertexAttribPointer(at,item.first==std::string("position")?3:2,GL_FLOAT,GL_FALSE,
            sizeof(ImpostorBillboardVertex),reinterpret_cast<const void*>(item.second));enabled.push_back(static_cast<GLuint>(at));
    }
    glDrawArrays(GL_TRIANGLES,0,6);for(auto at:enabled)api.disable(at);
    check(glGetError()==GL_NO_ERROR,"actual planar and independent geometric GL terminal reference draw without diagnostics");
    return output.read();
}
}
