// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

// Include after the existing isolated stock/avatar fixtures. These observers
// never provide material/depth images to a native producer.
namespace mask_attachment_test
{
struct Draw
{
    mesh::Mesh mesh;
    bool masked=true;
    float cutoff=.5f;
    explicit Draw(unsigned root=0,bool mask=true):mesh(root),masked(mask) {}
    GrassDrawSource source() const { auto result=mesh.draw(); result.alphaCutoff=cutoff; return result; }
};
struct StockPrograms
{
    struct SamplerObjectObservation {
        Id drawResource=0,textureResource=0,revision=0;
        GLuint program=0,texture=0,sampler=0;
        GLint unit=0,boundTexture=0,boundSampler=0,minFilter=0,magFilter=0,wrapU=0,wrapV=0,
            beforeSampler=0,restoredSampler=0,kind=0;
    };
    bool separateSamplerObjects=false;
    // Additive sampling matrix only. All established fixtures retain their old
    // upload/filter path unless this explicit option is selected.
    bool extendedAttachmentSampling=false;
    bool forceNearestMagnification=false;
    GLint extendedAttachmentBaseOverride=-1,extendedAttachmentMaxOverride=-1;
    std::function<void(const SamplerObjectObservation&)> samplerObjectObserver;
    base::Oracle& stock;
    std::array<GLuint,3> programs{};
    PFNGLVERTEXATTRIBI1IPROC integer=vertex::entry<PFNGLVERTEXATTRIBI1IPROC>("glVertexAttribI1i");
    explicit StockPrograms(base::Oracle& owner):stock(owner)
    {
        for(unsigned kind=0;kind<3;++kind) {
            auto& program=programs[kind]; program=stock.api.glCreateProgram(); const auto prefix=stock.prefixSimple();
            stock.attach(program,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile(kind==2?
                "class1/objects/indexedTextureV.glsl":"class1/objects/nonindexedTextureV.glsl"));
            stock.attach(program,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/deferred/diffuseV.glsl"));
            for(const char* file:{"class1/deferred/deferredUtil.glsl","class1/deferred/globalF.glsl"})
                stock.attach(program,GL_FRAGMENT_SHADER,prefix+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile(file));
            const std::string lookup=kind==2?R"(
flat in int vary_texture_index;
uniform sampler2D tex0;
vec4 diffuseLookup(vec2 uv) {
    if(vary_texture_index==0) return texture(tex0,uv);
    return vec4(1,0,1,1);
}
)":"";
            stock.attach(program,GL_FRAGMENT_SHADER,prefix+"#define FRAGMENT_SHADER 1\n"+lookup+
                alpha_ssr_test::sourceFile(kind==0?"class1/deferred/diffuseF.glsl":kind==1?
                    "class1/deferred/diffuseAlphaMaskF.glsl":"class1/deferred/diffuseAlphaMaskIndexedF.glsl"));
            stock.outputLocation(program,0,"frag_data"); stock.link(program,"complete unchanged stock SIMPLE or ordinary alpha-mask fragment with actual vertex program");
        }
    }
    ~StockPrograms() { stock.api.glUseProgram(0); for(auto program:programs) stock.api.glDeleteProgram(program); }
    GLuint image(const SkyTextureSnapshot& source,unsigned unit)
    {
        require((source.format==SkyTextureFormat::LinearRGBA32F || (extendedAttachmentSampling &&
            (source.format==SkyTextureFormat::LinearRGBA8 || source.format==SkyTextureFormat::SRGBA8)))&&
            source.validate()==SkyTextureCheck::Ready,"complete original authored texture and explicit sampler");
        GLuint result=0; glGenTextures(1,&result); stock.api.glActiveTexture(GL_TEXTURE0+unit); glBindTexture(GL_TEXTURE_2D,result);
        const GLint baseLevel=extendedAttachmentSampling?2:0;
        const GLint format=source.format==SkyTextureFormat::LinearRGBA32F?GL_RGBA32F:
            source.format==SkyTextureFormat::SRGBA8?GL_SRGB8_ALPHA8:GL_RGBA8;
        const GLenum type=source.format==SkyTextureFormat::LinearRGBA32F?GL_FLOAT:GL_UNSIGNED_BYTE;
        if(extendedAttachmentSampling) for(GLint level=0;level<baseLevel;++level) {
            const auto side=source.mips[0].width << (baseLevel-level);
            std::vector<base::Pixel> sentinel(std::size_t(side)*side,base::Pixel{{.9375f,.03125f,.8125f,1}});
            std::vector<std::uint8_t> bytes(std::size_t(side)*side*4);
            for(std::size_t at=0;at<bytes.size();at+=4) {bytes[at]=240;bytes[at+1]=8;bytes[at+2]=208;bytes[at+3]=255;}
            const void* pixels=type==GL_FLOAT?static_cast<const void*>(sentinel.data()):static_cast<const void*>(bytes.data());
            glTexImage2D(GL_TEXTURE_2D,level,format,static_cast<GLsizei>(side),static_cast<GLsizei>(side),0,GL_RGBA,type,pixels);
        }
        for(unsigned level=0;level<source.mips.size();++level) { const auto& mip=source.mips[level];
            glTexImage2D(GL_TEXTURE_2D,baseLevel+static_cast<GLint>(level),format,static_cast<GLsizei>(mip.width),static_cast<GLsizei>(mip.height),0,GL_RGBA,type,mip.bytes.data()); }
        if(extendedAttachmentSampling) {
            const auto side=std::max(1u,source.mips.back().width/2);
            std::vector<base::Pixel> sentinel(std::size_t(side)*side,base::Pixel{{.9375f,.03125f,.8125f,1}});
            std::vector<std::uint8_t> bytes(std::size_t(side)*side*4);
            for(std::size_t at=0;at<bytes.size();at+=4) {bytes[at]=240;bytes[at+1]=8;bytes[at+2]=208;bytes[at+3]=255;}
            const void* pixels=type==GL_FLOAT?static_cast<const void*>(sentinel.data()):static_cast<const void*>(bytes.data());
            glTexImage2D(GL_TEXTURE_2D,baseLevel+static_cast<GLint>(source.mips.size()),format,static_cast<GLsizei>(side),static_cast<GLsizei>(side),0,GL_RGBA,type,pixels);
        }
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,source.filter==SkyTextureFilter::Point?GL_NEAREST:source.filter==SkyTextureFilter::Linear?GL_LINEAR:
            source.filter==SkyTextureFilter::NearestMipLinear?GL_NEAREST_MIPMAP_LINEAR:GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,source.filter==SkyTextureFilter::Point||(!extendedAttachmentSampling&&source.filter==SkyTextureFilter::NearestMipLinear)?GL_NEAREST:GL_LINEAR);
        if(source.mips.size()>1||source.filter!=SkyTextureFilter::Point) {
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,baseLevel); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,baseLevel+static_cast<GLint>(source.lastMip.value_or(static_cast<unsigned>(source.mips.size()-1)))); }
        if(extendedAttachmentSampling) {
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,extendedAttachmentBaseOverride>=0?extendedAttachmentBaseOverride:baseLevel);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,extendedAttachmentMaxOverride>=0?extendedAttachmentMaxOverride:
                baseLevel+static_cast<GLint>(source.lastMip.value_or(static_cast<unsigned>(source.mips.size()-1))));
            if(source.format==SkyTextureFormat::SRGBA8) glTexParameteri(GL_TEXTURE_2D,0x8A48,0x8A49);
        }
        const auto wrap=[](SkyTextureWrap value){return value==SkyTextureWrap::Repeat?GL_REPEAT:value==SkyTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE;};
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap(source.u)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap(source.v)); return result;
    }
    void draw(const Draw& input,bool indexed,bool forceOpaque=false)
    {
        const auto& original=input.mesh; auto& api=stock.api;
        const unsigned kind=input.masked&&!forceOpaque?(indexed?2u:1u):0u; const auto program=programs[kind];
        stock.program=program; api.glUseProgram(program); auto clip=original.pose.modelViewProjection;
        for(unsigned lane=0;lane<4;++lane) clip[8+lane]=2*clip[8+lane]-original.pose.modelViewProjection[12+lane];
        stock.matrix(api.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_TRUE,clip.data());
        stock.matrix(api.glGetUniformLocation(program,"modelview_matrix"),1,GL_TRUE,original.pose.modelView.data());
        stock.matrix(api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,original.animation.data());
        std::array<float,9> normal{}; for(unsigned row=0;row<3;++row) for(unsigned lane=0;lane<3;++lane) normal[row*3+lane]=original.pose.normalTransform[row*4+lane];
        api.glUniformMatrix3fv(api.glGetUniformLocation(program,"normal_matrix"),1,GL_TRUE,normal.data());
        const auto texture=image(original.image,5); api.glUniform1i(api.glGetUniformLocation(program,kind==2?"tex0":"diffuseMap"),5);
        SamplerObjectObservation samplerObservation;
        GLuint effectiveSampler=0;
        if(separateSamplerObjects) {
            samplerObservation.drawResource=original.resource; samplerObservation.textureResource=original.image.resource;
            samplerObservation.revision=original.image.revision; samplerObservation.program=program;
            samplerObservation.texture=texture; samplerObservation.kind=static_cast<GLint>(kind);
            glGetIntegerv(GL_SAMPLER_BINDING,&samplerObservation.beforeSampler);
            vertex::entry<PFNGLGENSAMPLERSPROC>("glGenSamplers")(1,&effectiveSampler);
            const auto set=vertex::entry<PFNGLSAMPLERPARAMETERIPROC>("glSamplerParameteri");
            const auto wrap=[](SkyTextureWrap value){return value==SkyTextureWrap::Repeat?GL_REPEAT:
                value==SkyTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE;};
            set(effectiveSampler,GL_TEXTURE_MIN_FILTER,original.image.filter==SkyTextureFilter::Point?GL_NEAREST:
                original.image.filter==SkyTextureFilter::Linear?GL_LINEAR:
                original.image.filter==SkyTextureFilter::NearestMipLinear?GL_NEAREST_MIPMAP_LINEAR:GL_LINEAR_MIPMAP_LINEAR);
            set(effectiveSampler,GL_TEXTURE_MAG_FILTER,original.image.filter==SkyTextureFilter::Point||
                (extendedAttachmentSampling&&forceNearestMagnification)?GL_NEAREST:GL_LINEAR);
            set(effectiveSampler,GL_TEXTURE_WRAP_S,wrap(original.image.u));
            set(effectiveSampler,GL_TEXTURE_WRAP_T,wrap(original.image.v));
            // The explicit source sampler must override these conflicting defaults.
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            vertex::entry<PFNGLBINDSAMPLERPROC>("glBindSampler")(5,effectiveSampler);
            samplerObservation.sampler=effectiveSampler;
            vertex::entry<PFNGLGETUNIFORMIVPROC>("glGetUniformiv")(program,
                api.glGetUniformLocation(program,kind==2?"tex0":"diffuseMap"),&samplerObservation.unit);
            glGetIntegerv(GL_TEXTURE_BINDING_2D,&samplerObservation.boundTexture);
            glGetIntegerv(GL_SAMPLER_BINDING,&samplerObservation.boundSampler);
            const auto get=vertex::entry<PFNGLGETSAMPLERPARAMETERIVPROC>("glGetSamplerParameteriv");
            get(effectiveSampler,GL_TEXTURE_MIN_FILTER,&samplerObservation.minFilter);
            get(effectiveSampler,GL_TEXTURE_MAG_FILTER,&samplerObservation.magFilter);
            get(effectiveSampler,GL_TEXTURE_WRAP_S,&samplerObservation.wrapU);
            get(effectiveSampler,GL_TEXTURE_WRAP_T,&samplerObservation.wrapV);
            require(samplerObservation.unit==5 && samplerObservation.boundTexture==static_cast<GLint>(texture) &&
                samplerObservation.boundSampler==static_cast<GLint>(effectiveSampler),"actual linked physical draw uses its explicit nonzero sampler");
        }
        if(kind) stock.f("minimum_alpha",input.cutoff);
        std::array<GLuint,2> buffers{}; api.glGenBuffers(2,buffers.data()); api.glBindVertexArray(stock.vao);
        api.glBindBuffer(GL_ARRAY_BUFFER,buffers[0]); api.glBufferData(GL_ARRAY_BUFFER,sizeof(original.vertices),original.vertices.data(),GL_STATIC_DRAW);
        api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,buffers[1]); api.glBufferData(GL_ELEMENT_ARRAY_BUFFER,sizeof(original.indices),original.indices.data(),GL_STATIC_DRAW);
        std::vector<GLuint> enabled;
        const auto field=[&](const char* name,unsigned count,GLenum type,bool normalized,std::size_t offset) {
            const auto at=stock.attribute(program,name); require(at>=0,"stock original position/normal/UV/color attribute is active");
            stock.enable(at); stock.pointer(at,count,type,normalized?GL_TRUE:GL_FALSE,sizeof(GrassVertex),reinterpret_cast<const void*>(offset)); enabled.push_back(at);
        };
        field("position",3,GL_FLOAT,false,offsetof(GrassVertex,position)); field("normal",3,GL_FLOAT,false,offsetof(GrassVertex,normal));
        field("texcoord0",2,GL_FLOAT,false,offsetof(GrassVertex,uv)); field("diffuse_color",4,GL_UNSIGNED_BYTE,true,offsetof(GrassVertex,color));
        const auto selector=stock.attribute(program,"texture_index");
        if(kind==2) { require(selector>=0,"actual indexed vertex output is linked to unchanged diffuseAlphaMaskIndexedF"); stock.disable(selector); integer(selector,0); }
        glEnable(GL_DEPTH_TEST); glDepthFunc(original.state.depthFunction); glDepthMask(GL_TRUE); glDisable(GL_BLEND);
        if(original.state.cullEnabled) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
        glCullFace(original.state.cullFace); glFrontFace(original.state.frontFace);
        glDrawElements(GL_TRIANGLES,static_cast<GLsizei>(original.indices.size()),GL_UNSIGNED_INT,nullptr);
        if(separateSamplerObjects) {
            vertex::entry<PFNGLBINDSAMPLERPROC>("glBindSampler")(5,static_cast<GLuint>(samplerObservation.beforeSampler));
            glGetIntegerv(GL_SAMPLER_BINDING,&samplerObservation.restoredSampler);
            require(samplerObservation.restoredSampler==samplerObservation.beforeSampler,"physical source draw restores the prior sampler object");
            if(samplerObjectObserver) samplerObjectObserver(samplerObservation);
            vertex::entry<PFNGLDELETESAMPLERSPROC>("glDeleteSamplers")(1,&effectiveSampler);
        }
        for(auto at:enabled) stock.disable(at); api.glDeleteBuffers(2,buffers.data()); glDeleteTextures(1,&texture);
        require(glGetError()==GL_NO_ERROR,"actual indexed stock source draw has no GL diagnostics");
    }
};

// Independent GL re-rasterization against the stock final D24/material winners.
// The original mask texture, UV, color alpha and cutoff execute here too; this
// is not the opaque geometry oracle and never samples a native output.
struct MaskGeometryOracle
{
    base::Oracle& stock; GLuint texture=0,fbo=0,program=0;
    std::array<base::Pixel,base::side*base::side> owners{};
    MaskGeometryOracle(StockPrograms& oracle,const base::GlTargets& atlas,const std::vector<Draw>& draws):stock(oracle.stock)
    {
        auto& api=stock.api; auto prefix=stock.prefixSimple(); prefix.replace(0,prefix.find('\n'),"#version 450 core");
        program=api.glCreateProgram(); stock.attach(program,GL_VERTEX_SHADER,prefix+R"(
uniform mat4 sourceMVP,sourceUV; uniform mat3 sourceNormal;
in vec3 position,normal;in vec2 texcoord0;in vec4 diffuse_color;
out vec3 expectedNormal;out vec2 expectedUV;out vec4 expectedColor;
void main(){gl_Position=sourceMVP*vec4(position,1);expectedNormal=normalize(sourceNormal*normal);
expectedUV=(sourceUV*vec4(texcoord0,0,1)).xy;expectedColor=diffuse_color;}
)");
        stock.attach(program,GL_FRAGMENT_SHADER,prefix+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile("class1/deferred/globalF.glsl"));
        stock.attach(program,GL_FRAGMENT_SHADER,prefix+R"(
uniform sampler2D sourceNormalMap,sourceDiffuse,authoredDiffuse;uniform int masked,triangleBase;uniform float cutoff;
in vec3 expectedNormal;in vec2 expectedUV;in vec4 expectedColor;out vec4 frag_color;
vec4 encodeNormal(vec3 n,float env,float flag);
void main(){vec4 col=texture(authoredDiffuse,expectedUV)*expectedColor;
if(masked!=0&&col.a<cutoff)discard;
ivec2 pixel=ivec2(gl_FragCoord.xy);vec4 actual=texelFetch(sourceDiffuse,pixel,0);
vec3 n=encodeNormal(normalize(expectedNormal),masked!=0?0:expectedColor.a,GBUFFER_FLAG_HAS_ATMOS).xyz;
if(actual.a<.01||any(greaterThanEqual(abs(actual.rgb-max(col.rgb,vec3(0))),vec3(.0041)))||
any(greaterThanEqual(abs(texelFetch(sourceNormalMap,pixel,0).xyz-n),vec3(.00006))))discard;
frag_color=vec4(dFdxFine(gl_FragCoord.z),-dFdyFine(gl_FragCoord.z),float(triangleBase+gl_PrimitiveID),1);}
)");
        stock.outputLocation(program,0,"frag_color"); stock.link(program,"independent masked indexed GL depth/material winner provenance");
        glGenTextures(1,&texture); api.glActiveTexture(GL_TEXTURE0+14); glBindTexture(GL_TEXTURE_2D,texture);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,base::side,base::side,0,GL_RGBA,GL_FLOAT,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        api.glGenFramebuffers(1,&fbo); api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture,0);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,atlas.depth,0); glDrawBuffer(GL_COLOR_ATTACHMENT0);
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"mask geometry oracle shares only independently generated GL D24");
        glViewport(0,0,base::side,base::side); glDisable(GL_SCISSOR_TEST); glDisable(GL_BLEND); glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
        glClearColor(0,0,0,0); glClear(GL_COLOR_BUFFER_BIT); api.glUseProgram(program); stock.program=program;
        for(unsigned role=0;role<2;++role) { api.glActiveTexture(GL_TEXTURE0+10+role); glBindTexture(GL_TEXTURE_2D,atlas.colors[role?0:2]);
            api.glUniform1i(api.glGetUniformLocation(program,role?"sourceDiffuse":"sourceNormalMap"),10+role); }
        glEnable(GL_DEPTH_TEST); glDepthFunc(GL_EQUAL); glDepthMask(GL_FALSE); unsigned triangleBase=1;
        for(const auto& input:draws) {
            const auto& original=input.mesh; auto clip=original.pose.modelViewProjection;
            for(unsigned lane=0;lane<4;++lane) clip[8+lane]=2*clip[8+lane]-original.pose.modelViewProjection[12+lane];
            stock.matrix(api.glGetUniformLocation(program,"sourceMVP"),1,GL_TRUE,clip.data());
            stock.matrix(api.glGetUniformLocation(program,"sourceUV"),1,GL_TRUE,original.animation.data()); std::array<float,9> normal{};
            for(unsigned row=0;row<3;++row) for(unsigned lane=0;lane<3;++lane) normal[row*3+lane]=original.pose.normalTransform[row*4+lane];
            api.glUniformMatrix3fv(api.glGetUniformLocation(program,"sourceNormal"),1,GL_TRUE,normal.data());
            api.glUniform1i(api.glGetUniformLocation(program,"masked"),input.masked?1:0); api.glUniform1i(api.glGetUniformLocation(program,"triangleBase"),triangleBase);
            stock.f("cutoff",input.cutoff); const auto diffuse=oracle.image(original.image,12); api.glUniform1i(api.glGetUniformLocation(program,"authoredDiffuse"),12);
            std::array<GLuint,2> buffers{}; api.glGenBuffers(2,buffers.data()); api.glBindVertexArray(stock.vao);
            api.glBindBuffer(GL_ARRAY_BUFFER,buffers[0]); api.glBufferData(GL_ARRAY_BUFFER,sizeof(original.vertices),original.vertices.data(),GL_STATIC_DRAW);
            api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,buffers[1]); api.glBufferData(GL_ELEMENT_ARRAY_BUFFER,sizeof(original.indices),original.indices.data(),GL_STATIC_DRAW);
            std::vector<GLuint> enabled; const auto field=[&](const char* name,unsigned count,GLenum type,bool normalized,std::size_t offset) {
                const auto at=stock.attribute(program,name); require(at>=0,"independent masked provenance consumes original vertex fields"); stock.enable(at);
                stock.pointer(at,count,type,normalized?GL_TRUE:GL_FALSE,sizeof(GrassVertex),reinterpret_cast<const void*>(offset)); enabled.push_back(at);
            };
            field("position",3,GL_FLOAT,false,offsetof(GrassVertex,position)); field("normal",3,GL_FLOAT,false,offsetof(GrassVertex,normal));
            field("texcoord0",2,GL_FLOAT,false,offsetof(GrassVertex,uv)); field("diffuse_color",4,GL_UNSIGNED_BYTE,true,offsetof(GrassVertex,color));
            if(original.state.cullEnabled) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
            glCullFace(original.state.cullFace); glFrontFace(original.state.frontFace); glDrawElements(GL_TRIANGLES,static_cast<GLsizei>(original.indices.size()),GL_UNSIGNED_INT,nullptr);
            for(auto at:enabled) stock.disable(at); api.glDeleteBuffers(2,buffers.data()); glDeleteTextures(1,&diffuse); triangleBase+=8;
        }
        std::array<float,base::side*base::side*4> bottom{}; glReadBuffer(GL_COLOR_ATTACHMENT0); glReadPixels(0,0,base::side,base::side,GL_RGBA,GL_FLOAT,bottom.data());
        for(unsigned y=0;y<base::side;++y) for(unsigned x=0;x<base::side;++x) for(unsigned lane=0;lane<4;++lane)
            owners[y*base::side+x][lane]=bottom[((base::side-1-y)*base::side+x)*4+lane];
        glDepthMask(GL_TRUE); api.glBindFramebuffer(GL_FRAMEBUFFER,atlas.fbo);
        require(glGetError()==GL_NO_ERROR,"masked geometry oracle never imports native images and has no GL diagnostics");
    }
    ~MaskGeometryOracle(){stock.api.glBindFramebuffer(GL_FRAMEBUFFER,stock.fbo);stock.api.glDeleteFramebuffers(1,&fbo);glDeleteTextures(1,&texture);stock.api.glDeleteProgram(program);}
};
}
