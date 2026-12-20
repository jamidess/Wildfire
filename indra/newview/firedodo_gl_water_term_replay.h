// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_water_term_replay.h"
#include "firedodo_water_normal_control.h"
#include "firedodo_water_vertex_probe.h"
#include "firedodo_water_refraction_projection_probe.h"
#include "firedodo_water_shared_depth_probe.h"
#include <limits>
#include <vector>

// Shared entry-point inventory for the viewer adapter and standalone GL test.
#define FIREDODO_WATER_REPLAY_GL(X) \
    X(PFNGLACTIVETEXTUREPROC,glActiveTexture) \
    X(PFNGLGETATTACHEDSHADERSPROC,glGetAttachedShaders) \
    X(PFNGLGETSHADERIVPROC,glGetShaderiv) \
    X(PFNGLGETSHADERSOURCEPROC,glGetShaderSource) \
    X(PFNGLCREATESHADERPROC,glCreateShader) \
    X(PFNGLSHADERSOURCEPROC,glShaderSource) \
    X(PFNGLCOMPILESHADERPROC,glCompileShader) \
    X(PFNGLDELETESHADERPROC,glDeleteShader) \
    X(PFNGLCREATEPROGRAMPROC,glCreateProgram) \
    X(PFNGLATTACHSHADERPROC,glAttachShader) \
    X(PFNGLGETPROGRAMIVPROC,glGetProgramiv) \
    X(PFNGLGETACTIVEATTRIBPROC,glGetActiveAttrib) \
    X(PFNGLGETATTRIBLOCATIONPROC,glGetAttribLocation) \
    X(PFNGLBINDATTRIBLOCATIONPROC,glBindAttribLocation) \
    X(PFNGLGETFRAGDATALOCATIONPROC,glGetFragDataLocation) \
    X(PFNGLBINDFRAGDATALOCATIONPROC,glBindFragDataLocation) \
    X(PFNGLLINKPROGRAMPROC,glLinkProgram) \
    X(PFNGLDELETEPROGRAMPROC,glDeleteProgram) \
    X(PFNGLUSEPROGRAMPROC,glUseProgram) \
    X(PFNGLGETACTIVEUNIFORMPROC,glGetActiveUniform) \
    X(PFNGLGETUNIFORMLOCATIONPROC,glGetUniformLocation) \
    X(PFNGLGETUNIFORMFVPROC,glGetUniformfv) \
    X(PFNGLGETUNIFORMIVPROC,glGetUniformiv) \
    X(PFNGLGETSAMPLERPARAMETERIVPROC,glGetSamplerParameteriv) \
    X(PFNGLGETSAMPLERPARAMETERFVPROC,glGetSamplerParameterfv) \
    X(PFNGLUNIFORM1IPROC,glUniform1i) \
    X(PFNGLUNIFORM1FVPROC,glUniform1fv) \
    X(PFNGLUNIFORM2FVPROC,glUniform2fv) \
    X(PFNGLUNIFORM3FVPROC,glUniform3fv) \
    X(PFNGLUNIFORM4FVPROC,glUniform4fv) \
    X(PFNGLUNIFORM1IVPROC,glUniform1iv) \
    X(PFNGLUNIFORM2IVPROC,glUniform2iv) \
    X(PFNGLUNIFORM3IVPROC,glUniform3iv) \
    X(PFNGLUNIFORM4IVPROC,glUniform4iv) \
    X(PFNGLUNIFORMMATRIX2FVPROC,glUniformMatrix2fv) \
    X(PFNGLUNIFORMMATRIX3FVPROC,glUniformMatrix3fv) \
    X(PFNGLUNIFORMMATRIX4FVPROC,glUniformMatrix4fv) \
    X(PFNGLGETACTIVEUNIFORMBLOCKIVPROC,glGetActiveUniformBlockiv) \
    X(PFNGLGETACTIVEUNIFORMBLOCKNAMEPROC,glGetActiveUniformBlockName) \
    X(PFNGLGETUNIFORMBLOCKINDEXPROC,glGetUniformBlockIndex) \
    X(PFNGLUNIFORMBLOCKBINDINGPROC,glUniformBlockBinding) \
    X(PFNGLGENFRAMEBUFFERSPROC,glGenFramebuffers) \
    X(PFNGLBINDFRAMEBUFFERPROC,glBindFramebuffer) \
    X(PFNGLDELETEFRAMEBUFFERSPROC,glDeleteFramebuffers) \
    X(PFNGLFRAMEBUFFERTEXTURE2DPROC,glFramebufferTexture2D) \
    X(PFNGLCHECKFRAMEBUFFERSTATUSPROC,glCheckFramebufferStatus) \
    X(PFNGLGETFRAMEBUFFERATTACHMENTPARAMETERIVPROC,glGetFramebufferAttachmentParameteriv) \
    X(PFNGLBLITFRAMEBUFFERPROC,glBlitFramebuffer) \
    X(PFNGLBINDRENDERBUFFERPROC,glBindRenderbuffer) \
    X(PFNGLGETRENDERBUFFERPARAMETERIVPROC,glGetRenderbufferParameteriv) \
    X(PFNGLBINDBUFFERPROC,glBindBuffer) \
    X(PFNGLCLEARBUFFERFVPROC,glClearBufferfv) \
    X(PFNGLTRANSFORMFEEDBACKVARYINGSPROC,glTransformFeedbackVaryings) \
    X(PFNGLGETTRANSFORMFEEDBACKVARYINGPROC,glGetTransformFeedbackVarying) \
    X(PFNGLGENTRANSFORMFEEDBACKSPROC,glGenTransformFeedbacks) \
    X(PFNGLBINDTRANSFORMFEEDBACKPROC,glBindTransformFeedback) \
    X(PFNGLDELETETRANSFORMFEEDBACKSPROC,glDeleteTransformFeedbacks) \
    X(PFNGLBEGINTRANSFORMFEEDBACKPROC,glBeginTransformFeedback) \
    X(PFNGLENDTRANSFORMFEEDBACKPROC,glEndTransformFeedback) \
    X(PFNGLGENBUFFERSPROC,glGenBuffers) \
    X(PFNGLDELETEBUFFERSPROC,glDeleteBuffers) \
    X(PFNGLBUFFERDATAPROC,glBufferData) \
    X(PFNGLBINDBUFFERBASEPROC,glBindBufferBase) \
    X(PFNGLGETBUFFERSUBDATAPROC,glGetBufferSubData) \
    X(PFNGLGENQUERIESPROC,glGenQueries) \
    X(PFNGLDELETEQUERIESPROC,glDeleteQueries) \
    X(PFNGLBEGINQUERYPROC,glBeginQuery) \
    X(PFNGLENDQUERYPROC,glEndQuery) \
    X(PFNGLGETQUERYIVPROC,glGetQueryiv) \
    X(PFNGLGETQUERYOBJECTUIVPROC,glGetQueryObjectuiv)

namespace firedodo_native
{
// One-shot GL-only observation. It clones the active linked water program,
// copies live uniforms/block bindings, and snapshots pre-water depth. Only
// private attachments are ever rendered. Viewport/gl_FragCoord stay unchanged.
template<class Api> class WaterGLTermReplay
{
    Api& mApi;
    GLuint mProgram=0,mFramebuffers[2]={},mTextures[3]={};
    GLuint mReconstructionProgram=0;
    GLuint mRawRasterProgram=0;
    GLuint mOwnershipProgram=0;
    GLint mOwnershipMode=-1,mOwnershipRange=-1;
    const char* mOwnershipStage="unprepared";
    GLuint mOwnershipStorageFramebuffer=0,mOwnershipStorageTexture=0;
    GLint mOwnershipStorageFormat=0,mOriginalDrawBuffer=0;
    GLuint mInterpolationProgram=0;
    GLint mInterpolationMode=-1;
    GLuint mReflectionProgram=0;
    GLint mReflectionMode=-1;
    const char* mReflectionStage="unprepared";
    GLint mRawRasterMode=-1;
    const char* mRawRasterStage="unprepared";
    GLuint mVertexProgram=0;
    GLint mVertexMode=-1;
    const char* mVertexStage="unprepared";
    GLuint mShadowProgram=0;
    GLint mShadowMode=-1;
    const char* mShadowStage="unprepared";
    GLuint mObservedDepthTexture=0;
    GLuint mBodyProjectionProgram=0;
    GLint mReconstructionMode=-1;
    const char* mReconstructionStage="unprepared";
    GLint mOriginalProgram=0,mOriginalFramebuffer=0,mMode=-1,mExplicit=-1,mDepth=-1;
    GLint mViewport[4]={};
    bool mReady=false;
    const char* mStage="unprepared";

    struct Restore
    {
        Api& api;
        GLint program=0,draw=0,read=0,texture=0,renderbuffer=0,pack=0,unpack=0;
        GLint scissor[4]={},packing[8]={};
        GLboolean scissorEnabled=0,depthMask=0,colorMask[4]={};
        const GLenum names[8]={GL_PACK_ALIGNMENT,GL_PACK_ROW_LENGTH,GL_PACK_SKIP_ROWS,
            GL_PACK_SKIP_PIXELS,GL_PACK_SWAP_BYTES,GL_PACK_LSB_FIRST,
            GL_PACK_IMAGE_HEIGHT,GL_PACK_SKIP_IMAGES};
        explicit Restore(Api& a):api(a)
        {
            glGetIntegerv(GL_CURRENT_PROGRAM,&program);
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&draw);
            glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);
            glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture);
            glGetIntegerv(GL_RENDERBUFFER_BINDING,&renderbuffer);
            glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&pack);
            glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&unpack);
            glGetIntegerv(GL_SCISSOR_BOX,scissor); scissorEnabled=glIsEnabled(GL_SCISSOR_TEST);
            glGetBooleanv(GL_DEPTH_WRITEMASK,&depthMask);
            glGetBooleanv(GL_COLOR_WRITEMASK,colorMask);
            for(unsigned i=0;i<8;++i) glGetIntegerv(names[i],packing+i);
        }
        ~Restore()
        {
            api.glUseProgram(program);
            api.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,draw);
            api.glBindFramebuffer(GL_READ_FRAMEBUFFER,read);
            glBindTexture(GL_TEXTURE_2D,texture);
            api.glBindRenderbuffer(GL_RENDERBUFFER,renderbuffer);
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER,pack);
            api.glBindBuffer(GL_PIXEL_UNPACK_BUFFER,unpack);
            for(unsigned i=0;i<8;++i) glPixelStorei(names[i],packing[i]);
            glScissor(scissor[0],scissor[1],scissor[2],scissor[3]);
            if(scissorEnabled) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
            glDepthMask(depthMask);
            glColorMask(colorMask[0],colorMask[1],colorMask[2],colorMask[3]);
        }
    };

    bool cloneProgram(bool reconstruction=false,bool shadow=false,bool vertices=false,bool rawRaster=false,bool reflection=false,bool interpolation=false,bool ownership=false,bool bodyProjection=false,
        WaterBodyInstrumentationVariant isolation=WaterBodyInstrumentationVariant::None)
    {
        mStage="clone-attached-sources";
        GLint count=0;
        mApi.glGetProgramiv(mOriginalProgram,GL_ATTACHED_SHADERS,&count);
        if(count<=0 || count>64) return false;
        std::vector<GLuint> shaders(count);
        mApi.glGetAttachedShaders(mOriginalProgram,count,nullptr,shaders.data());
        mProgram=mApi.glCreateProgram();
        unsigned transformed=0,providers=0,transformedVertices=0;
        for(GLuint shader:shaders) {
            GLint type=0,length=0;
            mApi.glGetShaderiv(shader,GL_SHADER_TYPE,&type);
            if((vertices || interpolation || ownership) && type!=GL_VERTEX_SHADER && type!=GL_FRAGMENT_SHADER) return false;
            if(interpolation && type==GL_VERTEX_SHADER) {
                mApi.glGetShaderiv(shader,GL_SHADER_SOURCE_LENGTH,&length);
                if(length<=0 || length>2*1024*1024) return false;
                std::string source(length,'\0'); GLsizei actual=0;
                mApi.glGetShaderSource(shader,length,&actual,source.data()); source.resize(actual);
                std::string diagnostic;
                if(waterInterpolationVertex(source,diagnostic)) {
                    const GLuint replacement=mApi.glCreateShader(GL_VERTEX_SHADER);
                    const char* text=diagnostic.c_str(); mApi.glShaderSource(replacement,1,&text,nullptr);
                    mApi.glCompileShader(replacement); GLint compiled=0;
                    mApi.glGetShaderiv(replacement,GL_COMPILE_STATUS,&compiled);
                    if(compiled) mApi.glAttachShader(mProgram,replacement);
                    mApi.glDeleteShader(replacement);
                    if(!compiled) return false;
                    ++transformedVertices; continue;
                }
            }
            if(type==GL_FRAGMENT_SHADER) {
                mApi.glGetShaderiv(shader,GL_SHADER_SOURCE_LENGTH,&length);
                if(length<=0 || length>2*1024*1024) return false;
                std::string source(length,'\0'); GLsizei actual=0;
                mApi.glGetShaderSource(shader,length,&actual,source.data()); source.resize(actual);
                std::string diagnostic;
                const bool isolating=isolation!=WaterBodyInstrumentationVariant::None;
                const bool main=isolating?waterBodyInstrumentationFragment(source,diagnostic,isolation):
                    waterTermReplayFragment(source,diagnostic,reconstruction,shadow,rawRaster,reflection,interpolation,ownership,bodyProjection);
                const bool provider=!main && ((reconstruction && waterReconstructionProvider(source,diagnostic)) ||
                    (bodyProjection && waterUnconditionalBodyProjectionProvider(source,diagnostic)) ||
                    (isolating && waterBodyInstrumentationProvider(source,diagnostic,isolation)) ||
                    (shadow && waterShadowProvider(source,diagnostic)) ||
                    (reflection && waterReflectionProvider(source,diagnostic)));
                if(main || provider) {
                    mStage="compile-diagnostic-fragment";
                    const GLuint replacement=mApi.glCreateShader(GL_FRAGMENT_SHADER);
                    const char* text=diagnostic.c_str();
                    mApi.glShaderSource(replacement,1,&text,nullptr);
                    mApi.glCompileShader(replacement);
                    GLint compiled=0; mApi.glGetShaderiv(replacement,GL_COMPILE_STATUS,&compiled);
                    if(compiled) mApi.glAttachShader(mProgram,replacement);
                    mApi.glDeleteShader(replacement);
                    if(!compiled) return false;
                    if(main) ++transformed; else ++providers;
                    continue;
                }
            }
            mApi.glAttachShader(mProgram,shader);
        }
        mStage="clone-interface";
        if(transformed!=1 || transformedVertices!=unsigned(interpolation) || providers!=unsigned(reconstruction || bodyProjection || shadow || reflection || isolation!=WaterBodyInstrumentationVariant::None) || mApi.glGetFragDataLocation(mOriginalProgram,"frag_color")!=0)
            return false;
        mApi.glGetProgramiv(mOriginalProgram,GL_TRANSFORM_FEEDBACK_VARYINGS,&count);
        if(count) return false;
        mApi.glGetProgramiv(mOriginalProgram,GL_ACTIVE_ATTRIBUTES,&count);
        if(count<0 || count>64) return false;
        std::vector<std::pair<std::string,GLint>> attributes;
        for(GLint index=0;index<count;++index) {
            char name[1024]={}; GLint size=0; GLenum type=0; GLsizei length=0;
            mApi.glGetActiveAttrib(mOriginalProgram,index,sizeof(name),&length,&size,&type,name);
            if(length<=0 || length>=1023) return false;
            const GLint location=mApi.glGetAttribLocation(mOriginalProgram,name);
            if(location<0) return false;
            attributes.emplace_back(name,location);
            mApi.glBindAttribLocation(mProgram,location,name);
        }
        mApi.glBindFragDataLocation(mProgram,0,"frag_color");
        if(vertices) {
            const char* names[4]={"gl_Position","refCoord","littleWave","view"};
            mApi.glTransformFeedbackVaryings(mProgram,4,names,GL_INTERLEAVED_ATTRIBS);
        }
        mStage="link-diagnostic-program";
        mApi.glLinkProgram(mProgram);
        GLint linked=0; mApi.glGetProgramiv(mProgram,GL_LINK_STATUS,&linked);
        if(!linked) return false;
        if(vertices) {
            mApi.glGetProgramiv(mProgram,GL_TRANSFORM_FEEDBACK_VARYINGS,&count);
            if(count!=4) return false;
            const char* names[4]={"gl_Position","refCoord","littleWave","view"};
            for(unsigned index=0;index<4;++index) {
                char name[64]={}; GLsizei length=0; GLint size=0; GLenum type=0;
                mApi.glGetTransformFeedbackVarying(mProgram,index,sizeof(name),&length,&size,&type,name);
                if(size!=1 || type!=GL_FLOAT_VEC4 || std::string(name)!=names[index]) return false;
            }
        }
        for(const auto& attribute:attributes)
            if(mApi.glGetAttribLocation(mProgram,attribute.first.c_str())!=attribute.second) return false;
        mMode=mApi.glGetUniformLocation(mProgram,"firedodoWaterTermMode");
        mExplicit=mApi.glGetUniformLocation(mProgram,"firedodoWaterExplicitUVLod");
        mDepth=mApi.glGetUniformLocation(mProgram,"firedodoWaterDepthUVTexel");
        return mMode>=0 && mExplicit>=0 && mDepth>=0 && copyUniforms();
    }

    bool copyUniforms()
    {
        mStage="copy-uniform-values";
        mApi.glUseProgram(mProgram);
        GLint count=0; mApi.glGetProgramiv(mProgram,GL_ACTIVE_UNIFORMS,&count);
        if(count<0 || count>4096) return false;
        for(GLint index=0;index<count;++index) {
            char name[1024]={}; GLint size=0; GLenum type=0; GLsizei length=0;
            mApi.glGetActiveUniform(mProgram,index,sizeof(name),&length,&size,&type,name);
            if(length<=0 || length>=1023 || size<=0 || size>1024) return false;
            std::string base=name;
            if(base=="firedodoWaterTermMode" || base=="firedodoWaterExplicitUVLod" ||
               base=="firedodoWaterDepthUVTexel" || base=="firedodoWaterOwnerRange") continue;
            if(mApi.glGetUniformLocation(mProgram,name)<0) continue; // uniform block member
            const auto array=base.find("[0]");
            if(size>1 && array==std::string::npos) return false;
            for(GLint element=0;element<size;++element) {
                std::string field=base;
                if(array!=std::string::npos) field.replace(array,3,"["+std::to_string(element)+"]");
                const GLint from=mApi.glGetUniformLocation(mOriginalProgram,field.c_str());
                const GLint to=mApi.glGetUniformLocation(mProgram,field.c_str());
                if(from<0 || to<0) return false;
                GLfloat f[16]={}; GLint i[4]={};
                switch(type) {
                case GL_FLOAT: case GL_FLOAT_VEC2: case GL_FLOAT_VEC3: case GL_FLOAT_VEC4:
                case GL_FLOAT_MAT2: case GL_FLOAT_MAT3: case GL_FLOAT_MAT4:
                    mApi.glGetUniformfv(mOriginalProgram,from,f); break;
                case GL_INT: case GL_INT_VEC2: case GL_INT_VEC3: case GL_INT_VEC4:
                case GL_BOOL: case GL_BOOL_VEC2: case GL_BOOL_VEC3: case GL_BOOL_VEC4:
                case GL_SAMPLER_2D: case GL_SAMPLER_3D: case GL_SAMPLER_CUBE:
                case GL_SAMPLER_2D_SHADOW: case GL_SAMPLER_2D_ARRAY:
                case GL_SAMPLER_2D_ARRAY_SHADOW: case GL_SAMPLER_CUBE_MAP_ARRAY:
                case GL_SAMPLER_CUBE_MAP_ARRAY_SHADOW:
                    mApi.glGetUniformiv(mOriginalProgram,from,i); break;
                default: return false;
                }
                switch(type) {
                case GL_FLOAT: mApi.glUniform1fv(to,1,f); break;
                case GL_FLOAT_VEC2: mApi.glUniform2fv(to,1,f); break;
                case GL_FLOAT_VEC3: mApi.glUniform3fv(to,1,f); break;
                case GL_FLOAT_VEC4: mApi.glUniform4fv(to,1,f); break;
                case GL_FLOAT_MAT2: mApi.glUniformMatrix2fv(to,1,GL_FALSE,f); break;
                case GL_FLOAT_MAT3: mApi.glUniformMatrix3fv(to,1,GL_FALSE,f); break;
                case GL_FLOAT_MAT4: mApi.glUniformMatrix4fv(to,1,GL_FALSE,f); break;
                case GL_INT_VEC2: case GL_BOOL_VEC2: mApi.glUniform2iv(to,1,i); break;
                case GL_INT_VEC3: case GL_BOOL_VEC3: mApi.glUniform3iv(to,1,i); break;
                case GL_INT_VEC4: case GL_BOOL_VEC4: mApi.glUniform4iv(to,1,i); break;
                default: mApi.glUniform1iv(to,1,i); break;
                }
            }
        }
        mStage="copy-uniform-block-bindings";
        mApi.glGetProgramiv(mProgram,GL_ACTIVE_UNIFORM_BLOCKS,&count);
        if(count<0 || count>64) return false;
        for(GLint index=0;index<count;++index) {
            char name[1024]={}; GLsizei length=0;
            mApi.glGetActiveUniformBlockName(mProgram,index,sizeof(name),&length,name);
            if(length<=0 || length>=1023) return false;
            const GLuint original=mApi.glGetUniformBlockIndex(mOriginalProgram,name);
            if(original==GL_INVALID_INDEX) return false;
            GLint binding=0,size=0,originalSize=0;
            mApi.glGetActiveUniformBlockiv(mOriginalProgram,original,GL_UNIFORM_BLOCK_BINDING,&binding);
            mApi.glGetActiveUniformBlockiv(mOriginalProgram,original,GL_UNIFORM_BLOCK_DATA_SIZE,&originalSize);
            mApi.glGetActiveUniformBlockiv(mProgram,index,GL_UNIFORM_BLOCK_DATA_SIZE,&size);
            if(size!=originalSize) return false;
            mApi.glUniformBlockBinding(mProgram,index,binding);
        }
        return glGetError()==GL_NO_ERROR;
    }

public:
    const char* stage() const { return mStage; }
    bool rawRasterReady() const { return mReady && mRawRasterProgram; }
    bool ownershipReady() const { return mReady && mOwnershipProgram && mOwnershipStorageFramebuffer; }
    const char* ownershipStage() const { return mOwnershipStage; }
    bool reflectionReady() const { return mReady && mReflectionProgram; }
    const char* reflectionStage() const { return mReflectionStage; }
    const char* rawRasterStage() const { return mRawRasterStage; }
    bool reconstructionReady() const { return mReady && mReconstructionProgram; }
    bool shadowReady() const { return mReady && mShadowProgram; }
    const char* shadowStage() const { return mShadowStage; }
    const char* reconstructionStage() const { return mReconstructionStage; }
    bool vertexReady() const { return mReady && mVertexProgram; }
    const char* vertexStage() const { return mVertexStage; }
    explicit WaterGLTermReplay(Api& api):mApi(api) {}
    WaterGLTermReplay(const WaterGLTermReplay&)=delete;
    WaterGLTermReplay& operator=(const WaterGLTermReplay&)=delete;
    ~WaterGLTermReplay()
    {
        if(mProgram) mApi.glDeleteProgram(mProgram);
        if(mReconstructionProgram) mApi.glDeleteProgram(mReconstructionProgram);
        if(mBodyProjectionProgram) mApi.glDeleteProgram(mBodyProjectionProgram);
        if(mRawRasterProgram) mApi.glDeleteProgram(mRawRasterProgram);
        if(mOwnershipProgram) mApi.glDeleteProgram(mOwnershipProgram);
        mApi.glDeleteFramebuffers(1,&mOwnershipStorageFramebuffer);
        glDeleteTextures(1,&mOwnershipStorageTexture);
        if(mInterpolationProgram) mApi.glDeleteProgram(mInterpolationProgram);
        if(mReflectionProgram) mApi.glDeleteProgram(mReflectionProgram);
        if(mShadowProgram) mApi.glDeleteProgram(mShadowProgram);
        if(mVertexProgram) mApi.glDeleteProgram(mVertexProgram);
        mApi.glDeleteFramebuffers(2,mFramebuffers); glDeleteTextures(3,mTextures);
    }
    bool prepare(bool refractionOnly=false)
    {
        Restore restore(mApi); mReady=false;
        mStage="capture-pre-water-state";
        if(mProgram || mFramebuffers[0] || mFramebuffers[1]) return false; // one-shot owner
        glGetIntegerv(GL_CURRENT_PROGRAM,&mOriginalProgram);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&mOriginalFramebuffer);
        glGetIntegerv(GL_VIEWPORT,mViewport);
        GLint samples=0; glGetIntegerv(GL_SAMPLES,&samples);
        if(!mOriginalProgram || !mOriginalFramebuffer || samples ||
           mViewport[0] || mViewport[1] || mViewport[2]<=0 || mViewport[3]<=0 ||
           mViewport[2]>4096 || mViewport[3]>4096 || glIsEnabled(GL_BLEND) ||
           glIsEnabled(GL_STENCIL_TEST) || glIsEnabled(GL_RASTERIZER_DISCARD)) return false;
        GLint type=0,name=0,format=0,width=0,height=0;
        mApi.glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,
            GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE,&type);
        mApi.glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,
            GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME,&name);
        if(!name) return false;
        if(type==GL_TEXTURE) {
            GLint level=0,layered=0;
            mApi.glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,
                GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL,&level);
            mApi.glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,
                GL_FRAMEBUFFER_ATTACHMENT_LAYERED,&layered);
            if(level || layered) return false;
            glBindTexture(GL_TEXTURE_2D,name);
            glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_INTERNAL_FORMAT,&format);
            glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_WIDTH,&width);
            glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_HEIGHT,&height);
        } else if(type==GL_RENDERBUFFER) {
            mApi.glBindRenderbuffer(GL_RENDERBUFFER,name);
            mApi.glGetRenderbufferParameteriv(GL_RENDERBUFFER,GL_RENDERBUFFER_INTERNAL_FORMAT,&format);
            mApi.glGetRenderbufferParameteriv(GL_RENDERBUFFER,GL_RENDERBUFFER_WIDTH,&width);
            mApi.glGetRenderbufferParameteriv(GL_RENDERBUFFER,GL_RENDERBUFFER_HEIGHT,&height);
        } else return false;
        const bool packed=format==GL_DEPTH24_STENCIL8 || format==GL_DEPTH32F_STENCIL8;
        mStage="validate-depth-format-and-extent";
        if((format!=GL_DEPTH_COMPONENT24 && format!=GL_DEPTH_COMPONENT32F && !packed) ||
           width!=mViewport[2] || height!=mViewport[3] || !cloneProgram()) return false;
        if(!refractionOnly) {
        // Second program shares the private attachments and pre-water depth,
        // but cannot change compilation of the established term/depth controls.
        const GLint mode=mMode,explicitLocation=mExplicit,depthLocation=mDepth;
        const char* priorStage=mStage;
        mReflectionProgram=mProgram; mProgram=0;
        const bool reflectionBuilt=cloneProgram(false,false,false,false,true);
        std::swap(mProgram,mReflectionProgram);
        mReflectionMode=mMode; mMode=mode; mExplicit=explicitLocation; mDepth=depthLocation;
        mReflectionStage=mStage;
        mStage=priorStage;
        if(!reflectionBuilt) { if(mReflectionProgram) mApi.glDeleteProgram(mReflectionProgram); mReflectionProgram=0; }
        // Leave the established term shader and its provider sources unchanged.
        // A separate clone adds only two raw output branches, and must pass its
        // own exact color gate before its observations are interpreted.
        mRawRasterProgram=mProgram; mProgram=0;
        const bool rawRasterBuilt=cloneProgram(false,false,false,true);
        std::swap(mProgram,mRawRasterProgram);
        mRawRasterMode=mMode; mMode=mode; mExplicit=explicitLocation; mDepth=depthLocation;
        mRawRasterStage=mStage; mStage=priorStage;
        if(!rawRasterBuilt) { if(mRawRasterProgram) mApi.glDeleteProgram(mRawRasterProgram); mRawRasterProgram=0; }
        mOwnershipProgram=mProgram; mProgram=0;
        const bool ownershipBuilt=cloneProgram(false,false,false,false,false,false,true);
        std::swap(mProgram,mOwnershipProgram);
        mOwnershipMode=mMode; mMode=mode; mExplicit=explicitLocation; mDepth=depthLocation;
        mOwnershipRange=ownershipBuilt?mApi.glGetUniformLocation(mOwnershipProgram,"firedodoWaterOwnerRange"):-1;
        mOwnershipStage=mStage; mStage=priorStage;
        if(!ownershipBuilt || mOwnershipRange<0) {
            if(mOwnershipProgram) mApi.glDeleteProgram(mOwnershipProgram); mOwnershipProgram=0;
        }
        mInterpolationProgram=mProgram; mProgram=0;
        const bool interpolationBuilt=cloneProgram(false,false,false,false,false,true);
        std::swap(mProgram,mInterpolationProgram);
        mInterpolationMode=mMode; mMode=mode; mExplicit=explicitLocation; mDepth=depthLocation;
        mStage=priorStage;
        if(!interpolationBuilt) { if(mInterpolationProgram) mApi.glDeleteProgram(mInterpolationProgram); mInterpolationProgram=0; }
        mReconstructionProgram=mProgram; mProgram=0;
        const bool reconstructionBuilt=cloneProgram(true);
        std::swap(mProgram,mReconstructionProgram);
        mReconstructionMode=mMode; mMode=mode; mExplicit=explicitLocation; mDepth=depthLocation;
        mReconstructionStage=mStage; mStage=priorStage;
        if(!reconstructionBuilt) {
            if(mReconstructionProgram) mApi.glDeleteProgram(mReconstructionProgram);
            mReconstructionProgram=0;
        }
        // Independent clone: no shadow instrumentation in established probes.
        mShadowProgram=mProgram; mProgram=0;
        const bool shadowBuilt=cloneProgram(false,true);
        std::swap(mProgram,mShadowProgram);
        mShadowMode=mMode; mMode=mode; mExplicit=explicitLocation; mDepth=depthLocation;
        mShadowStage=mStage;
        mStage=priorStage;
        if(!shadowBuilt) { if(mShadowProgram) mApi.glDeleteProgram(mShadowProgram); mShadowProgram=0; }
        // A separately linked reconstruction clone exports unchanged attached
        // vertex shaders. TF linkage can still perturb compiler decisions.
        mVertexProgram=mProgram; mProgram=0;
        const bool vertexBuilt=mApi.glTransformFeedbackVaryings && mApi.glGetTransformFeedbackVarying &&
            cloneProgram(true,false,true);
        std::swap(mProgram,mVertexProgram);
        mVertexMode=mMode; mMode=mode; mExplicit=explicitLocation; mDepth=depthLocation;
        mVertexStage=mStage; mStage=priorStage;
        if(!vertexBuilt) { if(mVertexProgram) mApi.glDeleteProgram(mVertexProgram); mVertexProgram=0; }
        }
        mStage="allocate-private-attachments";
        mApi.glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
        mApi.glGenFramebuffers(2,mFramebuffers); glGenTextures(3,mTextures);
        for(unsigned index=0;index<3;++index) {
            glBindTexture(GL_TEXTURE_2D,mTextures[index]);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            const GLenum layout=index==0?GL_RGBA:packed?GL_DEPTH_STENCIL:GL_DEPTH_COMPONENT;
            const GLenum dataType=index==0?GL_FLOAT:packed?
                (format==GL_DEPTH24_STENCIL8?GL_UNSIGNED_INT_24_8:GL_FLOAT_32_UNSIGNED_INT_24_8_REV):GL_FLOAT;
            glTexImage2D(GL_TEXTURE_2D,0,index==0?GL_RGBA32F:format,width,height,0,layout,dataType,nullptr);
        }
        for(unsigned index=0;index<2;++index) {
            mApi.glBindFramebuffer(GL_FRAMEBUFFER,mFramebuffers[index]);
            mApi.glFramebufferTexture2D(GL_FRAMEBUFFER,packed?GL_DEPTH_STENCIL_ATTACHMENT:GL_DEPTH_ATTACHMENT,
                GL_TEXTURE_2D,mTextures[index+1],0);
            if(index==1) mApi.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,
                GL_TEXTURE_2D,mTextures[0],0);
            glDrawBuffer(index==1?GL_COLOR_ATTACHMENT0:GL_NONE);
            glReadBuffer(index==1?GL_COLOR_ATTACHMENT0:GL_NONE);
            if(mApi.glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) return false;
        }
        mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mOriginalFramebuffer);
        mApi.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,mFramebuffers[0]);
        mStage="snapshot-pre-water-depth";
        glDisable(GL_SCISSOR_TEST);
        mApi.glBlitFramebuffer(0,0,width,height,0,0,width,height,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
        mReady=glGetError()==GL_NO_ERROR;
        if(mReady && (mOwnershipProgram || refractionOnly)) {
            // One-pixel GPU storage conversion, not CPU half/UNorm guesses.
            // It never changes the original framebuffer's read/draw selectors.
            mApi.glBindFramebuffer(GL_FRAMEBUFFER,mOriginalFramebuffer);
            glGetIntegerv(GL_DRAW_BUFFER0,&mOriginalDrawBuffer);
            GLint originalReadBuffer=0; glGetIntegerv(GL_READ_BUFFER,&originalReadBuffer);
            GLint colorType=0,colorName=0,colorLevel=0;
            if(mOriginalDrawBuffer>=GL_COLOR_ATTACHMENT0 && mOriginalDrawBuffer<=GL_COLOR_ATTACHMENT15 &&
               originalReadBuffer==mOriginalDrawBuffer) {
                mApi.glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER,mOriginalDrawBuffer,
                    GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE,&colorType);
                mApi.glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER,mOriginalDrawBuffer,
                    GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME,&colorName);
                if(colorType==GL_TEXTURE && colorName) {
                    mApi.glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER,mOriginalDrawBuffer,
                        GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL,&colorLevel);
                    glBindTexture(GL_TEXTURE_2D,colorName);
                    glGetTexLevelParameteriv(GL_TEXTURE_2D,colorLevel,GL_TEXTURE_INTERNAL_FORMAT,&mOwnershipStorageFormat);
                } else if(colorType==GL_RENDERBUFFER && colorName) {
                    mApi.glBindRenderbuffer(GL_RENDERBUFFER,colorName);
                    mApi.glGetRenderbufferParameteriv(GL_RENDERBUFFER,GL_RENDERBUFFER_INTERNAL_FORMAT,&mOwnershipStorageFormat);
                }
            }
            if(waterColorPrecisionFromGL(mOwnershipStorageFormat)!=WaterColorPrecision::Unspecified) {
                glGenTextures(1,&mOwnershipStorageTexture); glBindTexture(GL_TEXTURE_2D,mOwnershipStorageTexture);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
                glTexImage2D(GL_TEXTURE_2D,0,mOwnershipStorageFormat,1,1,0,GL_RGBA,GL_FLOAT,nullptr);
                mApi.glGenFramebuffers(1,&mOwnershipStorageFramebuffer);
                mApi.glBindFramebuffer(GL_FRAMEBUFFER,mOwnershipStorageFramebuffer);
                mApi.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,mOwnershipStorageTexture,0);
                glDrawBuffer(GL_COLOR_ATTACHMENT0); glReadBuffer(GL_COLOR_ATTACHMENT0);
                if(mApi.glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) {
                    mApi.glDeleteFramebuffers(1,&mOwnershipStorageFramebuffer); mOwnershipStorageFramebuffer=0;
                }
            }
            if(glGetError()!=GL_NO_ERROR) {
                mApi.glDeleteFramebuffers(1,&mOwnershipStorageFramebuffer); mOwnershipStorageFramebuffer=0;
                mOwnershipStage="storage-conversion-rejected";
            }
        }
        if(mReady) mStage="ready";
        return mReady;
    }

    template<class Draw> bool captureVertices(std::size_t expectedVertices,Draw&& draw,
        std::vector<WaterVertexObservation>& output)
    {
        output.clear(); Restore restore(mApi);
        if(!vertexReady() || !expectedVertices || expectedVertices%3 || expectedVertices>waterVertexProbeBound ||
           restore.program!=mOriginalProgram || restore.draw!=mOriginalFramebuffer ||
           !mApi.glGenTransformFeedbacks || !mApi.glBindTransformFeedback || !mApi.glDeleteTransformFeedbacks ||
           !mApi.glBeginTransformFeedback || !mApi.glEndTransformFeedback || !mApi.glGenBuffers ||
           !mApi.glDeleteBuffers || !mApi.glBufferData || !mApi.glBindBufferBase || !mApi.glGetBufferSubData ||
           !mApi.glGenQueries || !mApi.glDeleteQueries || !mApi.glBeginQuery || !mApi.glEndQuery ||
           !mApi.glGetQueryiv || !mApi.glGetQueryObjectuiv) return false;
        GLint active=0,paused=0,query=0,origin=0,depthMode=0;
        glGetIntegerv(GL_TRANSFORM_FEEDBACK_ACTIVE,&active); glGetIntegerv(GL_TRANSFORM_FEEDBACK_PAUSED,&paused);
        mApi.glGetQueryiv(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN,GL_CURRENT_QUERY,&query);
        glGetIntegerv(GL_CLIP_ORIGIN,&origin); glGetIntegerv(GL_CLIP_DEPTH_MODE,&depthMode);
        if(active || paused || query || origin!=GL_LOWER_LEFT || depthMode!=GL_NEGATIVE_ONE_TO_ONE ||
           glIsEnabled(GL_DEPTH_CLAMP) || glGetError()!=GL_NO_ERROR) return false;
        for(unsigned plane=0;plane<8;++plane) if(glIsEnabled(GL_CLIP_DISTANCE0+plane)) return false;
        struct FeedbackRestore {
            Api& api; GLint object=0,buffer=0; GLboolean discard=0;
            GLuint ownObject=0,ownBuffer=0,ownQuery=0; bool recording=false,querying=false;
            explicit FeedbackRestore(Api& a):api(a) {
                glGetIntegerv(GL_TRANSFORM_FEEDBACK_BINDING,&object);
                glGetIntegerv(GL_TRANSFORM_FEEDBACK_BUFFER_BINDING,&buffer);
                discard=glIsEnabled(GL_RASTERIZER_DISCARD); }
            ~FeedbackRestore() {
                if(recording) api.glEndTransformFeedback();
                if(querying) api.glEndQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN);
                api.glBindTransformFeedback(GL_TRANSFORM_FEEDBACK,object);
                api.glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,buffer);
                if(discard) glEnable(GL_RASTERIZER_DISCARD); else glDisable(GL_RASTERIZER_DISCARD);
                if(ownObject) api.glDeleteTransformFeedbacks(1,&ownObject);
                if(ownBuffer) api.glDeleteBuffers(1,&ownBuffer);
                if(ownQuery) api.glDeleteQueries(1,&ownQuery);
            }
        } feedback(mApi);
        std::vector<WaterVertexObservation> candidate(expectedVertices);
        mApi.glGenTransformFeedbacks(1,&feedback.ownObject); mApi.glGenBuffers(1,&feedback.ownBuffer);
        mApi.glGenQueries(1,&feedback.ownQuery);
        if(!feedback.ownObject || !feedback.ownBuffer || !feedback.ownQuery) return false;
        mApi.glBindTransformFeedback(GL_TRANSFORM_FEEDBACK,feedback.ownObject);
        mApi.glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,feedback.ownBuffer);
        mApi.glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER,expectedVertices*sizeof(WaterVertexObservation),nullptr,GL_STREAM_READ);
        mApi.glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER,0,feedback.ownBuffer);
        mApi.glUseProgram(mVertexProgram); mApi.glUniform1i(mVertexMode,0);
        glEnable(GL_RASTERIZER_DISCARD);
        if(glGetError()!=GL_NO_ERROR) return false;
        mApi.glBeginQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN,feedback.ownQuery);
        if(glGetError()!=GL_NO_ERROR) return false; feedback.querying=true;
        mApi.glBeginTransformFeedback(GL_TRIANGLES);
        if(glGetError()!=GL_NO_ERROR) return false; feedback.recording=true;
        draw();
        mApi.glEndTransformFeedback(); feedback.recording=false;
        mApi.glEndQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN); feedback.querying=false;
        GLuint primitives=0; mApi.glGetQueryObjectuiv(feedback.ownQuery,GL_QUERY_RESULT,&primitives);
        if(primitives!=expectedVertices/3 || glGetError()!=GL_NO_ERROR) return false;
        mApi.glGetBufferSubData(GL_TRANSFORM_FEEDBACK_BUFFER,0,candidate.size()*sizeof(WaterVertexObservation),candidate.data());
        if(glGetError()!=GL_NO_ERROR || !validWaterVertexObservations(candidate)) return false;
        output=std::move(candidate); return true;
    }

    template<class Draw> bool observeVertexClone(std::uint32_t x,std::uint32_t y,Draw&& draw,
        std::array<float,4>& color,std::array<float,4>& reference)
    {
        color={}; reference={}; Restore restore(mApi); GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
        if(!vertexReady() || restore.program!=mOriginalProgram || restore.draw!=mOriginalFramebuffer ||
           !std::equal(viewport,viewport+4,mViewport) || x>=unsigned(mViewport[2]) || y>=unsigned(mViewport[3]) ||
           glIsEnabled(GL_BLEND) || glIsEnabled(GL_STENCIL_TEST) || glIsEnabled(GL_RASTERIZER_DISCARD)) return false;
        if(restore.scissorEnabled && (int(x)<restore.scissor[0] || int(y)<restore.scissor[1] ||
           int(x)>=restore.scissor[0]+restore.scissor[2] || int(y)>=restore.scissor[1]+restore.scissor[3])) return false;
        mApi.glUseProgram(mVertexProgram); glEnable(GL_SCISSOR_TEST); glScissor(x,y,1,1);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); mApi.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        for(unsigned i=0;i<8;++i) glPixelStorei(restore.names[i],i?0:1);
        std::array<std::array<float,4>,2> values{};
        const float unset[4]={std::numeric_limits<float>::quiet_NaN(),0,0,0};
        for(unsigned pass=0;pass<2;++pass) {
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[0]);
            mApi.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,mFramebuffers[1]);
            mApi.glBlitFramebuffer(x,y,x+1,y+1,x,y,x+1,y+1,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
            mApi.glClearBufferfv(GL_COLOR,0,unset); mApi.glUniform1i(mVertexMode,pass?32:0); draw();
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[1]);
            glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,values[pass].data());
        }
        if(glGetError()!=GL_NO_ERROR) return false;
        for(const auto& value:values) for(float lane:value) if(!std::isfinite(lane)) return false;
        color=values[0]; reference=values[1]; return true;
    }

    bool shadowBindingMatches(GLuint expected,unsigned width,unsigned height,float* observedAnisotropy=nullptr)
    {
        if(observedAnisotropy) *observedAnisotropy=0;
        if(!expected || !width || !height) return false;
        GLint active=0,units=0,unit=-1,bound=0,samplerObject=0;
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active); glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&units);
        const GLint location=mApi.glGetUniformLocation(mOriginalProgram,"shadowMap0");
        if(location>=0) mApi.glGetUniformiv(mOriginalProgram,location,&unit);
        if(unit<0 || unit>=units) return false;
        mApi.glActiveTexture(GL_TEXTURE0+unit);
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&bound); glGetIntegerv(GL_SAMPLER_BINDING,&samplerObject);
        const auto integer=[&](GLenum name) { GLint value=0;
            if(samplerObject) mApi.glGetSamplerParameteriv(samplerObject,name,&value);
            else glGetTexParameteriv(GL_TEXTURE_2D,name,&value); return value; };
        GLint base=-1,w=0,h=0,format=0;
        glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,&base);
        glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_WIDTH,&w);
        glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_HEIGHT,&h);
        glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_INTERNAL_FORMAT,&format);
        GLfloat anisotropy=0;
        if(samplerObject) mApi.glGetSamplerParameterfv(samplerObject,GL_TEXTURE_MAX_ANISOTROPY_EXT,&anisotropy);
        else glGetTexParameterfv(GL_TEXTURE_2D,GL_TEXTURE_MAX_ANISOTROPY_EXT,&anisotropy);
        const bool matched=static_cast<GLuint>(bound)==expected && base==0 &&
            w==static_cast<GLint>(width) && h==static_cast<GLint>(height) &&
            (format==GL_DEPTH_COMPONENT24 || format==GL_DEPTH_COMPONENT32F) &&
            std::isfinite(anisotropy) && anisotropy>=1 && anisotropy<=16 &&
            integer(GL_TEXTURE_MIN_FILTER)==GL_LINEAR && integer(GL_TEXTURE_MAG_FILTER)==GL_LINEAR &&
            integer(GL_TEXTURE_WRAP_S)==GL_CLAMP_TO_EDGE && integer(GL_TEXTURE_WRAP_T)==GL_CLAMP_TO_EDGE &&
            integer(GL_TEXTURE_COMPARE_MODE)==GL_COMPARE_REF_TO_TEXTURE && integer(GL_TEXTURE_COMPARE_FUNC)==GL_LEQUAL;
        mApi.glActiveTexture(active);
        const bool valid=glGetError()==GL_NO_ERROR && matched;
        if(valid && observedAnisotropy) *observedAnisotropy=anisotropy;
        return valid;
    }
    template<class Draw> bool observeShadow(std::uint32_t x,std::uint32_t y,Draw&& draw,
        WaterShadowObservation& observation,GLuint shadowTexture=0,unsigned shadowWidth=0,unsigned shadowHeight=0)
    {
        observation={}; Restore restore(mApi);
        GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
        if(!mReady || !mShadowProgram || restore.program!=mOriginalProgram || restore.draw!=mOriginalFramebuffer ||
           x>=static_cast<unsigned>(mViewport[2]) || y>=static_cast<unsigned>(mViewport[3]) ||
           !std::equal(viewport,viewport+4,mViewport) || glIsEnabled(GL_BLEND) || glIsEnabled(GL_STENCIL_TEST)) return false;
        if(restore.scissorEnabled && (static_cast<int>(x)<restore.scissor[0] || static_cast<int>(y)<restore.scissor[1] ||
           static_cast<int>(x)>=restore.scissor[0]+restore.scissor[2] || static_cast<int>(y)>=restore.scissor[1]+restore.scissor[3])) return false;
        float anisotropy=0;
        const bool shadowMatched=shadowBindingMatches(shadowTexture,shadowWidth,shadowHeight,&anisotropy);
        mApi.glUseProgram(mShadowProgram); glEnable(GL_SCISSOR_TEST); glScissor(x,y,1,1);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); mApi.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        for(unsigned i=0;i<8;++i) glPixelStorei(restore.names[i],i==0?1:0);
        const float unset[4]={std::numeric_limits<float>::quiet_NaN(),0,0,0};
        WaterShadowObservation candidate;
        candidate.samplerAnisotropy=anisotropy;
        for(unsigned pass=0;pass<6;++pass) {
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[0]);
            mApi.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,mFramebuffers[1]);
            mApi.glBlitFramebuffer(x,y,x+1,y+1,x,y,x+1,y+1,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
            mApi.glClearBufferfv(GL_COLOR,0,unset);
            mApi.glUniform1i(mShadowMode,pass==0?0:36+pass); draw();
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[1]);
            glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,pass==0?candidate.color.data():candidate.packet[pass-1].data());
        }
        if(glGetError()!=GL_NO_ERROR) return false;
        candidate.complete=true;
        if(!candidate.valid()) return false;
        if(shadowMatched && candidate.packet[1][3]==1 && candidate.packet[3][0]>=0 && candidate.packet[2][0]>0) {
            for(unsigned tap=0;tap<16;++tap) {
                mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[0]);
                mApi.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,mFramebuffers[1]);
                mApi.glBlitFramebuffer(x,y,x+1,y+1,x,y,x+1,y+1,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
                mApi.glClearBufferfv(GL_COLOR,0,unset);
                mApi.glUniform1i(mShadowMode,42+tap); draw();
                mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[1]);
                glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,candidate.taps[tap].data());
            }
            candidate.tapsComplete=glGetError()==GL_NO_ERROR && validWaterShadowTapPacket(candidate.taps);
            float reconstructed=0;
            for(const auto& tap:candidate.taps) reconstructed+=tap[3];
            candidate.tapsComplete=candidate.tapsComplete && std::abs(reconstructed/16-candidate.packet[3][0])<=1e-6f;
            for(unsigned plane=0;plane<5;++plane) {
                mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[0]);
                mApi.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,mFramebuffers[1]);
                mApi.glBlitFramebuffer(x,y,x+1,y+1,x,y,x+1,y+1,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
                mApi.glClearBufferfv(GL_COLOR,0,unset); mApi.glUniform1i(mShadowMode,58+plane); draw();
                mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[1]);
                glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,candidate.inputs[plane].data());
            }
            candidate.inputsComplete=glGetError()==GL_NO_ERROR && validWaterShadowInputPacket(candidate.inputs) &&
                std::abs(candidate.inputs[4][3]-candidate.packet[4][3])<=1e-6f;
        }
        observation=candidate; return true;
    }
    template<class Draw> bool observeReflection(std::uint32_t x,std::uint32_t y,Draw&& draw,
        WaterReflectionObservation& observation)
    {
        observation={}; Restore restore(mApi);
        GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
        if(!mReady || !mReflectionProgram || restore.program!=mOriginalProgram || restore.draw!=mOriginalFramebuffer ||
           x>=static_cast<unsigned>(mViewport[2]) || y>=static_cast<unsigned>(mViewport[3]) ||
           !std::equal(viewport,viewport+4,mViewport) || glIsEnabled(GL_BLEND) || glIsEnabled(GL_STENCIL_TEST)) return false;
        if(restore.scissorEnabled && (static_cast<int>(x)<restore.scissor[0] || static_cast<int>(y)<restore.scissor[1] ||
           static_cast<int>(x)>=restore.scissor[0]+restore.scissor[2] || static_cast<int>(y)>=restore.scissor[1]+restore.scissor[3])) return false;
        mApi.glUseProgram(mReflectionProgram); glEnable(GL_SCISSOR_TEST); glScissor(x,y,1,1);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); mApi.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        for(unsigned i=0;i<8;++i) glPixelStorei(restore.names[i],i==0?1:0);
        const float unset[4]={std::numeric_limits<float>::quiet_NaN(),0,0,0};
        WaterReflectionObservation candidate;
        for(unsigned pass=0;pass<15;++pass) {
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[0]);
            mApi.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,mFramebuffers[1]);
            mApi.glBlitFramebuffer(x,y,x+1,y+1,x,y,x+1,y+1,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
            mApi.glClearBufferfv(GL_COLOR,0,unset); mApi.glUniform1i(mReflectionMode,pass?65+pass:0); draw();
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[1]);
            glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,pass?candidate.packet[pass-1].data():candidate.color.data());
        }
        if(glGetError()!=GL_NO_ERROR) return false;
        candidate.complete=true;
        if(!candidate.valid()) return false;
        observation=candidate; return true;
    }
    template<class Draw> bool observeInterpolation(std::uint32_t x,std::uint32_t y,Draw&& draw,
        WaterGLInterpolationObservation& observation)
    {
        observation={}; Restore restore(mApi);
        GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
        if(!mReady || !mInterpolationProgram || restore.program!=mOriginalProgram || restore.draw!=mOriginalFramebuffer ||
           x>=unsigned(mViewport[2]) || y>=unsigned(mViewport[3]) || !std::equal(viewport,viewport+4,mViewport) ||
           glIsEnabled(GL_BLEND) || glIsEnabled(GL_STENCIL_TEST) || glIsEnabled(GL_RASTERIZER_DISCARD)) return false;
        if(restore.scissorEnabled && (int(x)<restore.scissor[0] || int(y)<restore.scissor[1] ||
           int(x)>=restore.scissor[0]+restore.scissor[2] || int(y)>=restore.scissor[1]+restore.scissor[3])) return false;
        mApi.glUseProgram(mInterpolationProgram); glEnable(GL_SCISSOR_TEST); glScissor(x,y,1,1);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); mApi.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        for(unsigned i=0;i<8;++i) glPixelStorei(restore.names[i],i?0:1);
        const float unset[4]={std::numeric_limits<float>::quiet_NaN(),0,0,0};
        WaterGLInterpolationObservation candidate;
        const int modes[7]={0,64,65,7,8,80,81};
        float* rows[7]={candidate.color.data(),candidate.reference.data(),candidate.position.data(),
            candidate.wave[0].data(),candidate.wave[1].data(),candidate.linear[0].data(),candidate.linear[1].data()};
        for(unsigned pass=0;pass<7;++pass) {
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[0]);
            mApi.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,mFramebuffers[1]);
            mApi.glBlitFramebuffer(x,y,x+1,y+1,x,y,x+1,y+1,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
            mApi.glClearBufferfv(GL_COLOR,0,unset); mApi.glUniform1i(mInterpolationMode,modes[pass]); draw();
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[1]);
            glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,rows[pass]);
        }
        if(glGetError()!=GL_NO_ERROR) return false;
        candidate.complete=true;
        if(!candidate.valid(x,y)) return false;
        observation=candidate; return true;
    }
    template<class Draw> bool observeRawRaster(std::uint32_t x,std::uint32_t y,Draw&& draw,
        WaterRawRasterObservation& observation)
    {
        observation={}; Restore restore(mApi);
        GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
        if(!rawRasterReady() || restore.program!=mOriginalProgram || restore.draw!=mOriginalFramebuffer ||
           x>=unsigned(mViewport[2]) || y>=unsigned(mViewport[3]) ||
           !std::equal(viewport,viewport+4,mViewport) || glIsEnabled(GL_BLEND) ||
           glIsEnabled(GL_STENCIL_TEST) || glIsEnabled(GL_RASTERIZER_DISCARD)) return false;
        if(restore.scissorEnabled && (int(x)<restore.scissor[0] || int(y)<restore.scissor[1] ||
           int(x)>=restore.scissor[0]+restore.scissor[2] || int(y)>=restore.scissor[1]+restore.scissor[3])) return false;
        mApi.glUseProgram(mRawRasterProgram); glEnable(GL_SCISSOR_TEST); glScissor(x,y,1,1);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); mApi.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        for(unsigned i=0;i<8;++i) glPixelStorei(restore.names[i],i?0:1);
        const float unset[4]={std::numeric_limits<float>::quiet_NaN(),0,0,0};
        WaterRawRasterObservation candidate;
        for(unsigned pass=0;pass<3;++pass) {
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[0]);
            mApi.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,mFramebuffers[1]);
            mApi.glBlitFramebuffer(x,y,x+1,y+1,x,y,x+1,y+1,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
            mApi.glClearBufferfv(GL_COLOR,0,unset); mApi.glUniform1i(mRawRasterMode,pass?63+pass:0); draw();
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[1]);
            glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,pass==0?candidate.color.data():
                (pass==1?candidate.reference.data():candidate.position.data()));
        }
        if(glGetError()!=GL_NO_ERROR) return false;
        candidate.complete=true;
        if(!candidate.valid(x,y)) return false;
        observation=candidate; return true;
    }
    // Draw callback must bind the provided range before every original indexed
    // triangle draw, in order, and return false on failure. Same mapping is
    // validated again against the native snapshot before any paired inference.
    template<class Draw> bool observeOwnership(std::uint32_t x,std::uint32_t y,
        const std::vector<WaterDraw>& ranges,Draw&& draw,WaterGLFragmentOwnershipObservation& observation)
    {
        observation={}; Restore restore(mApi);
        GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
        if(!ownershipReady() || !validWaterGLDrawRanges(ranges) ||
           !std::all_of(restore.colorMask,restore.colorMask+4,[](GLboolean mask){return mask==GL_TRUE;}) ||
           restore.program!=mOriginalProgram || restore.draw!=mOriginalFramebuffer ||
           x>=unsigned(mViewport[2]) || y>=unsigned(mViewport[3]) ||
           !std::equal(viewport,viewport+4,mViewport) || glIsEnabled(GL_BLEND) ||
           glIsEnabled(GL_STENCIL_TEST) || glIsEnabled(GL_RASTERIZER_DISCARD) || glIsEnabled(GL_COLOR_LOGIC_OP) ||
           glIsEnabled(GL_PRIMITIVE_RESTART) || glIsEnabled(GL_PRIMITIVE_RESTART_FIXED_INDEX)) return false;
        if(restore.scissorEnabled && (int(x)<restore.scissor[0] || int(y)<restore.scissor[1] ||
           int(x)>=restore.scissor[0]+restore.scissor[2] || int(y)>=restore.scissor[1]+restore.scissor[3])) return false;
        mApi.glUseProgram(mOwnershipProgram); glEnable(GL_SCISSOR_TEST); glScissor(x,y,1,1);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); mApi.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        for(unsigned i=0;i<8;++i) glPixelStorei(restore.names[i],i?0:1);
        const float unset[4]={std::numeric_limits<float>::quiet_NaN(),0,0,0};
        WaterGLFragmentOwnershipObservation candidate; candidate.draws=ranges;
        candidate.storageFormat=mOwnershipStorageFormat;
        mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mOriginalFramebuffer);
        GLint readBuffer=0,drawBuffer=0; glGetIntegerv(GL_READ_BUFFER,&readBuffer); glGetIntegerv(GL_DRAW_BUFFER0,&drawBuffer);
        if(readBuffer!=mOriginalDrawBuffer || drawBuffer!=mOriginalDrawBuffer) return false;
        glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,candidate.originalColor.data());
        const int modes[4]={0,64,65,82};
        for(unsigned pass=0;pass<4;++pass) {
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[0]);
            mApi.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,mFramebuffers[1]);
            mApi.glBlitFramebuffer(x,y,x+1,y+1,x,y,x+1,y+1,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
            mApi.glClearBufferfv(GL_COLOR,0,unset); mApi.glUniform1i(mOwnershipMode,modes[pass]);
            const GLint invalid[3]={-1,-1,0}; mApi.glUniform3iv(mOwnershipRange,1,invalid);
            std::size_t next=0; bool mappingValid=true;
            const auto bind=[&](std::size_t index) {
                if(index!=next || index>=ranges.size()) { mappingValid=false; return false; }
                const auto& range=ranges[index];
                const GLint fields[3]={GLint(range.firstIndex/3),GLint(index),GLint(range.indexCount/3)};
                mApi.glUniform3iv(mOwnershipRange,1,fields); ++next; return true;
            };
            if(!draw(bind) || !mappingValid || next!=ranges.size()) return false;
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[1]);
            glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,pass==0?candidate.raster.color.data():
                pass==1?candidate.raster.reference.data():pass==2?candidate.raster.position.data():candidate.packet.data());
            if(pass==0) {
                mApi.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,mOwnershipStorageFramebuffer);
                glDisable(GL_SCISSOR_TEST);
                mApi.glBlitFramebuffer(x,y,x+1,y+1,0,0,1,1,GL_COLOR_BUFFER_BIT,GL_NEAREST);
                mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mOwnershipStorageFramebuffer);
                glReadPixels(0,0,1,1,GL_RGBA,GL_FLOAT,candidate.storedColor.data());
                glEnable(GL_SCISSOR_TEST);
            }
        }
        if(glGetError()!=GL_NO_ERROR) return false;
        candidate.complete=true; candidate.raster.complete=true;
        WaterFragmentOwnership decoded;
        if(!decodeWaterGLFragmentOwnership(candidate,x,y,decoded)) return false;
        observation=std::move(candidate); return true;
    }
    template<class Draw> bool observeReconstruction(std::uint32_t x,std::uint32_t y,Draw&& draw,
        WaterReconstructionObservation& observation)
    {
        observation={}; Restore restore(mApi);
        GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
        if(!reconstructionReady() || restore.program!=mOriginalProgram || restore.draw!=mOriginalFramebuffer ||
           x>=static_cast<unsigned>(mViewport[2]) || y>=static_cast<unsigned>(mViewport[3]) ||
           !std::equal(viewport,viewport+4,mViewport) || glIsEnabled(GL_BLEND) || glIsEnabled(GL_STENCIL_TEST)) return false;
        if(restore.scissorEnabled && (static_cast<int>(x)<restore.scissor[0] || static_cast<int>(y)<restore.scissor[1] ||
           static_cast<int>(x)>=restore.scissor[0]+restore.scissor[2] || static_cast<int>(y)>=restore.scissor[1]+restore.scissor[3])) return false;
        mApi.glUseProgram(mReconstructionProgram); glEnable(GL_SCISSOR_TEST); glScissor(x,y,1,1);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); mApi.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        for(unsigned i=0;i<8;++i) glPixelStorei(restore.names[i],i==0?1:0);
        const float unset[4]={std::numeric_limits<float>::quiet_NaN(),0,0,0};
        WaterReconstructionObservation candidate;
        for(unsigned pass=0;pass<12;++pass) {
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[0]);
            mApi.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,mFramebuffers[1]);
            mApi.glBlitFramebuffer(x,y,x+1,y+1,x,y,x+1,y+1,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
            mApi.glClearBufferfv(GL_COLOR,0,unset);
            mApi.glUniform1i(mReconstructionMode,pass==0?0:(pass==11?63:26+pass)); draw();
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[1]);
            glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,pass==0?candidate.color.data():
                (pass<6?candidate.packet[pass-1].data():(pass<11?
                    candidate.coordinates[pass-6].data():candidate.rasterPosition.data())));
        }
        if(glGetError()!=GL_NO_ERROR) return false;
        candidate.complete=true;
        candidate.coordinatesComplete=validWaterCoordinatePacket(candidate.coordinates);
        candidate.rasterPositionComplete=validWaterRasterPosition(candidate.rasterPosition) &&
            candidate.rasterPosition[0]==float(x)+.5f && candidate.rasterPosition[1]==float(y)+.5f;
        if(!candidate.valid()) return false;
        observation=candidate; return true;
    }
    template<class Draw> bool observeLiteralNormal(std::uint32_t x,std::uint32_t y,Draw&& draw,
        const WaterNormalControlSource& source,const WaterExplicitInputs& inputs,WaterExplicitSamples& samples)
    {
        samples={}; Restore restore(mApi);
        GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
        if(!mReady || !source.valid() || !validWaterExplicitPacket(inputs) ||
           restore.program!=mOriginalProgram || restore.draw!=mOriginalFramebuffer ||
           !std::equal(viewport,viewport+4,mViewport) || glIsEnabled(GL_BLEND) || glIsEnabled(GL_STENCIL_TEST) ||
           x>=static_cast<unsigned>(mViewport[2]) || y>=static_cast<unsigned>(mViewport[3])) return false;
        if(restore.scissorEnabled && (static_cast<int>(x)<restore.scissor[0] || static_cast<int>(y)<restore.scissor[1] ||
           static_cast<int>(x)>=restore.scissor[0]+restore.scissor[2] || static_cast<int>(y)>=restore.scissor[1]+restore.scissor[3])) return false;
        GLint active=0,units=0,unit=-1,bound=0,samplerObject=0;
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active); glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&units);
        const GLint location=mApi.glGetUniformLocation(mOriginalProgram,"bumpMap");
        if(location>=0) mApi.glGetUniformiv(mOriginalProgram,location,&unit);
        if(unit<0 || unit>=units) return false;
        mApi.glActiveTexture(GL_TEXTURE0+unit);
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&bound); glGetIntegerv(GL_SAMPLER_BINDING,&samplerObject);
        bool matched=static_cast<std::uint64_t>(static_cast<GLuint>(bound))==source.resource && !samplerObject;
        const auto integer=[&](GLenum name) { GLint value=0; glGetTexParameteriv(GL_TEXTURE_2D,name,&value); return value; };
        const auto real=[&](GLenum name) { GLfloat value=0; glGetTexParameterfv(GL_TEXTURE_2D,name,&value); return value; };
        if(matched) {
            const GLint base=integer(GL_TEXTURE_BASE_LEVEL),last=integer(GL_TEXTURE_MAX_LEVEL);
            const GLint minFilter=source.filter==SkyTextureFilter::Point?GL_NEAREST:
                source.filter==SkyTextureFilter::Linear?GL_LINEAR:
                source.filter==SkyTextureFilter::NearestMipLinear?0x2702:GL_LINEAR_MIPMAP_LINEAR;
            const auto wrap=[](SkyTextureWrap mode) {
                return mode==SkyTextureWrap::Repeat?GL_REPEAT:
                    mode==SkyTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE;
            };
            matched=base>=0 && base<=13 && last>=base &&
                integer(GL_TEXTURE_MIN_FILTER)==minFilter &&
                integer(GL_TEXTURE_MAG_FILTER)==(source.filter==SkyTextureFilter::Point?GL_NEAREST:GL_LINEAR) &&
                integer(GL_TEXTURE_WRAP_S)==wrap(source.u) &&
                integer(GL_TEXTURE_WRAP_T)==wrap(source.v) &&
                integer(GL_TEXTURE_COMPARE_MODE)==GL_NONE && integer(GL_TEXTURE_SWIZZLE_R)==GL_RED &&
                integer(GL_TEXTURE_SWIZZLE_G)==GL_GREEN && integer(GL_TEXTURE_SWIZZLE_B)==GL_BLUE &&
                integer(GL_TEXTURE_SWIZZLE_A)==GL_ALPHA && real(GL_TEXTURE_LOD_BIAS)==0 &&
                real(GL_TEXTURE_MIN_LOD)<=0 && real(GL_TEXTURE_MAX_LOD)>=13 && real(0x84fe)==1;
            if(matched && skyTextureUsesMips(source.filter)) {
                unsigned naturalLast=0;
                for(unsigned extent=std::max(source.extent[0][0],source.extent[0][1]);extent>1;extent/=2) ++naturalLast;
                matched=source.levels==std::min<unsigned>(static_cast<unsigned>(last-base),naturalLast)+1;
            }
            GLint firstFormat=0;
            for(unsigned level=0;matched && level<source.levels;++level) {
                GLint width=0,height=0,format=0,compressed=0;
                glGetTexLevelParameteriv(GL_TEXTURE_2D,base+level,GL_TEXTURE_WIDTH,&width);
                glGetTexLevelParameteriv(GL_TEXTURE_2D,base+level,GL_TEXTURE_HEIGHT,&height);
                glGetTexLevelParameteriv(GL_TEXTURE_2D,base+level,GL_TEXTURE_INTERNAL_FORMAT,&format);
                glGetTexLevelParameteriv(GL_TEXTURE_2D,base+level,GL_TEXTURE_COMPRESSED,&compressed);
                if(!level) firstFormat=format;
                const bool formatMatched=source.format==SkyTextureFormat::LinearRGBA8?(format==GL_RGBA8 || format==GL_RGB8):
                    source.format==SkyTextureFormat::LinearRGBA32F?(format==GL_RGBA16F || format==GL_RGBA32F):format==GL_SRGB8_ALPHA8;
                matched=!compressed && formatMatched && format==firstFormat &&
                    width==static_cast<GLint>(source.extent[level][0]) && height==static_cast<GLint>(source.extent[level][1]);
            }
            if(matched && source.format==SkyTextureFormat::SRGBA8) matched=integer(0x8a48)==0x8a49;
        }
        mApi.glActiveTexture(active);
        if(!matched || glGetError()!=GL_NO_ERROR) return false;
        mApi.glUseProgram(mProgram); glEnable(GL_SCISSOR_TEST); glScissor(x,y,1,1);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); mApi.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        for(unsigned i=0;i<8;++i) glPixelStorei(restore.names[i],i==0?1:0);
        const float unset[4]={std::numeric_limits<float>::quiet_NaN(),0,0,0};
        WaterExplicitSamples candidate{};
        for(unsigned wave=0;wave<3;++wave) {
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[0]);
            mApi.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,mFramebuffers[1]);
            mApi.glBlitFramebuffer(x,y,x+1,y+1,x,y,x+1,y+1,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
            mApi.glClearBufferfv(GL_COLOR,0,unset);
            mApi.glUniform3fv(mExplicit,1,inputs[wave].data()); mApi.glUniform1i(mMode,17+wave); draw();
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[1]);
            glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,candidate[wave].data());
        }
        if(glGetError()!=GL_NO_ERROR || !validWaterExplicitPacket(candidate)) return false;
        samples=candidate; return true;
    }
    template<class Draw> bool observeLiteralDepth(std::uint32_t x,std::uint32_t y,Draw&& draw,
        WaterLiteralDepthObservation& observation,GLuint expectedDepthTexture=0)
    {
        auto candidate=observation; observation={}; candidate.complete=false; candidate.samples={};
        Restore restore(mApi);
        GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
        const GLuint depthTexture=expectedDepthTexture?expectedDepthTexture:mObservedDepthTexture;
        if(!mReady || !depthTexture || restore.program!=mOriginalProgram || restore.draw!=mOriginalFramebuffer ||
           !std::equal(viewport,viewport+4,mViewport) || glIsEnabled(GL_BLEND) || glIsEnabled(GL_STENCIL_TEST) ||
           x>=static_cast<unsigned>(mViewport[2]) || y>=static_cast<unsigned>(mViewport[3]) ||
           candidate.width!=static_cast<unsigned>(mViewport[2]) || candidate.height!=static_cast<unsigned>(mViewport[3]) ||
           (!candidate.format && !expectedDepthTexture) || !candidate.sampler.valid() || !validWaterDepthInputs(candidate.inputs,candidate.width,candidate.height)) return false;
        if(restore.scissorEnabled && (static_cast<int>(x)<restore.scissor[0] || static_cast<int>(y)<restore.scissor[1] ||
           static_cast<int>(x)>=restore.scissor[0]+restore.scissor[2] || static_cast<int>(y)>=restore.scissor[1]+restore.scissor[3])) return false;
        GLint active=0,units=0,unit=-1,bound=0,samplerObject=0;
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active); glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&units);
        const GLint location=mApi.glGetUniformLocation(mOriginalProgram,"depthMap");
        if(location>=0) mApi.glGetUniformiv(mOriginalProgram,location,&unit);
        GLint format=0,width=0,height=0,minFilter=0,magFilter=0,wrapS=0,wrapT=0,base=0,compare=0;
        GLfloat anisotropy=0;
        if(unit>=0 && unit<units) {
            mApi.glActiveTexture(GL_TEXTURE0+unit);
            glGetIntegerv(GL_TEXTURE_BINDING_2D,&bound); glGetIntegerv(GL_SAMPLER_BINDING,&samplerObject);
            if(bound && !samplerObject) {
                glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_INTERNAL_FORMAT,&format);
                glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_WIDTH,&width);
                glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_HEIGHT,&height);
                glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,&minFilter);
                glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,&magFilter);
                glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,&wrapS);
                glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,&wrapT);
                glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,&base);
                glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_MODE,&compare);
                glGetTexParameterfv(GL_TEXTURE_2D,0x84fe,&anisotropy);
            }
            mApi.glActiveTexture(active);
        }
        WaterSceneSampler sampler;
        // Only the compact caller supplies the immutable capture's actual GL
        // depth handle. No broad observer or persistent identity arming needed.
        if(expectedDepthTexture && !candidate.format &&
           (format==GL_DEPTH_COMPONENT24 || format==GL_DEPTH_COMPONENT32F || format==GL_DEPTH24_STENCIL8))
            candidate.format=static_cast<unsigned>(format);
        if(static_cast<GLuint>(bound)!=depthTexture || samplerObject || !candidate.format || format!=static_cast<GLint>(candidate.format) ||
           width!=static_cast<GLint>(candidate.width) || height!=static_cast<GLint>(candidate.height) ||
           !waterSceneSamplerFromGL(minFilter,magFilter,wrapS,wrapT,base,compare,anisotropy,sampler) ||
           sampler.filter!=candidate.sampler.filter || sampler.u!=candidate.sampler.u || sampler.v!=candidate.sampler.v ||
           glGetError()!=GL_NO_ERROR) return false;
        mApi.glUseProgram(mProgram); glEnable(GL_SCISSOR_TEST); glScissor(x,y,1,1);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); mApi.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        for(unsigned i=0;i<8;++i) glPixelStorei(restore.names[i],i==0?1:0);
        const float unset[4]={std::numeric_limits<float>::quiet_NaN(),0,0,0};
        for(unsigned sample=0;sample<3;++sample) {
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[0]);
            mApi.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,mFramebuffers[1]);
            mApi.glBlitFramebuffer(x,y,x+1,y+1,x,y,x+1,y+1,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
            mApi.glClearBufferfv(GL_COLOR,0,unset);
            mApi.glUniform4fv(mDepth,1,candidate.inputs[sample].data());
            mApi.glUniform1i(mMode,25); draw();
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[1]);
            glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,candidate.samples[sample].data());
        }
        candidate.complete=glGetError()==GL_NO_ERROR;
        if(!candidate.valid()) return false;
        observation=candidate; return true;
    }
    template<class Draw> bool observeSharedDepth(std::uint32_t x,std::uint32_t y,Draw&& draw,
        WaterSharedDepthObservation& observation,GLuint expectedDepthTexture)
    {
        auto candidate=observation;observation={};candidate.complete=false;candidate.draws=0;candidate.afterReplay={};
        const auto reject=[&](const char* stage){observation={};observation.stage=stage;
            observation.draws=candidate.draws;observation.afterReplay=candidate.afterReplay;return false;};
        WaterDepthInputs expected;
        if(!expectedDepthTexture || !candidate.originalGL.complete || !candidate.originalGL.colorExact ||
           !makeWaterSharedDepthInputs(candidate.originalGL.packet,candidate.originalNative,
               candidate.literal.width,candidate.literal.height,candidate.literal.sampler,expected) ||
           std::memcmp(expected.data(),candidate.literal.inputs.data(),sizeof(expected))!=0)return reject("input-rejected");
        const auto countedDraw=[&]{++candidate.draws;draw();};
        if(!observeLiteralDepth(x,y,countedDraw,candidate.literal,expectedDepthTexture))return reject("literal-rejected");
        WaterRefractionObservation after;
        if(!observeRefraction(x,y,countedDraw,after,&candidate.afterReplay,true))return reject("after-replay-rejected");
        if(after.storageFormat!=candidate.originalGL.storageFormat ||
           std::memcmp(after.originalColor.data(),candidate.originalGL.originalColor.data(),sizeof(after.originalColor))!=0)
            return reject("after-replay-changed");
        candidate.stage="accepted";candidate.complete=true;
        if(!candidate.valid())return reject("gl-own-depth-mismatch");
        observation=candidate;return true;
    }
    // Six private one-pixel passes ONLY. Clone color must match the original
    // attachment after GPU storage conversion; no broad term/probe matrix.
    template<class Draw> bool observeRefraction(std::uint32_t x,std::uint32_t y,Draw&& draw,
        WaterRefractionObservation& observation,WaterRefractionReplayAudit* audit=nullptr,bool colorOnly=false)
    {
        WaterRefractionReplayAudit status;
        if(audit)*audit={};
        const auto reject=[&](WaterRefractionReplayStage stage){status.stage=stage;if(audit)*audit=status;return false;};
        observation={}; Restore restore(mApi);
        GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
        if(!mReady || !mOwnershipStorageFramebuffer ||
           restore.program!=mOriginalProgram || restore.draw!=mOriginalFramebuffer ||
           x>=unsigned(mViewport[2]) || y>=unsigned(mViewport[3]) ||
           !std::equal(viewport,viewport+4,mViewport) || glIsEnabled(GL_BLEND) ||
           glIsEnabled(GL_STENCIL_TEST) || glIsEnabled(GL_RASTERIZER_DISCARD) ||
           glIsEnabled(GL_COLOR_LOGIC_OP) || glIsEnabled(GL_FRAMEBUFFER_SRGB) ||
           !std::all_of(restore.colorMask,restore.colorMask+4,[](GLboolean mask){return mask==GL_TRUE;}))return reject(WaterRefractionReplayStage::StateRejected);
        if(restore.scissorEnabled && (int(x)<restore.scissor[0] || int(y)<restore.scissor[1] ||
           int(x)>=restore.scissor[0]+restore.scissor[2] || int(y)>=restore.scissor[1]+restore.scissor[3]))return reject(WaterRefractionReplayStage::ScissorRejected);
        mApi.glUseProgram(mProgram); glEnable(GL_SCISSOR_TEST); glScissor(x,y,1,1);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); mApi.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        for(unsigned i=0;i<8;++i)glPixelStorei(restore.names[i],i?0:1);
        WaterRefractionObservation candidate;candidate.storageFormat=mOwnershipStorageFormat;
        mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mOriginalFramebuffer);
        GLint readBuffer=0,drawBuffer=0;glGetIntegerv(GL_READ_BUFFER,&readBuffer);glGetIntegerv(GL_DRAW_BUFFER0,&drawBuffer);
        if(readBuffer!=mOriginalDrawBuffer || drawBuffer!=mOriginalDrawBuffer)return reject(WaterRefractionReplayStage::BufferRejected);
        glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,candidate.originalColor.data());
        const float unset[4]={std::numeric_limits<float>::quiet_NaN(),0,0,0};
        for(unsigned pass=0;pass<6;++pass){
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[0]);
            mApi.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,mFramebuffers[1]);
            mApi.glBlitFramebuffer(x,y,x+1,y+1,x,y,x+1,y+1,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
            mApi.glClearBufferfv(GL_COLOR,0,unset);mApi.glUniform1i(mMode,pass?19+pass:0);draw();++status.draws;
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[1]);
            glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,pass?candidate.packet[pass-1].data():candidate.cloneColor.data());
            if(!pass){
                // The one-pixel storage target is at0,0, not the scene pixel.
                glDisable(GL_SCISSOR_TEST);
                mApi.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,mOwnershipStorageFramebuffer);
                mApi.glBlitFramebuffer(x,y,x+1,y+1,0,0,1,1,GL_COLOR_BUFFER_BIT,GL_NEAREST);
                mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mOwnershipStorageFramebuffer);
                glReadPixels(0,0,1,1,GL_RGBA,GL_FLOAT,candidate.storedColor.data());
                glEnable(GL_SCISSOR_TEST);glScissor(x,y,1,1);
                if(glGetError()!=GL_NO_ERROR)return reject(WaterRefractionReplayStage::ColorGLError);
                for(float value:candidate.originalColor)if(!std::isfinite(value))return reject(WaterRefractionReplayStage::OriginalColorNonfinite);
                for(float value:candidate.cloneColor)if(!std::isfinite(value))return reject(WaterRefractionReplayStage::CloneColorNonfinite);
                if(std::memcmp(candidate.originalColor.data(),candidate.storedColor.data(),sizeof(candidate.originalColor))!=0)
                    return reject(WaterRefractionReplayStage::StoredColorMismatch);
                candidate.colorExact=true;
                if(colorOnly){status.stage=WaterRefractionReplayStage::Accepted;if(audit)*audit=status;
                    observation=candidate;return true; // complete=false, no packet output or six-pass admission.
                }
            }
        }
        if(glGetError()!=GL_NO_ERROR)return reject(WaterRefractionReplayStage::PacketGLError);
        if(!validWaterRefractionPacket(candidate.packet))return reject(WaterRefractionReplayStage::PacketInvalid);
        candidate.complete=true;status.stage=WaterRefractionReplayStage::Accepted;if(audit)*audit=status;
        observation=candidate;return true;
    }
    template<class Draw> WaterBodyInstrumentationAudit isolateBodyInstrumentation(std::uint32_t x,std::uint32_t y,
        Draw&& draw,GLuint baseProgram,const WaterRefractionObservation& expected)
    {
        WaterBodyInstrumentationAudit audit;audit.started=true;
        Restore restore(mApi);
        struct ProgramRestore {
            WaterGLTermReplay& owner;GLuint program,borrowedBase;GLint mode,explicitLocation,depth;const char* stage;
            ProgramRestore(WaterGLTermReplay& value,GLuint base):owner(value),program(value.mProgram),borrowedBase(base),mode(value.mMode),
                explicitLocation(value.mExplicit),depth(value.mDepth),stage(value.mStage){}
            ~ProgramRestore(){if(owner.mProgram!=program && owner.mProgram!=borrowedBase)owner.mApi.glDeleteProgram(owner.mProgram);
                owner.mProgram=program;owner.mMode=mode;owner.mExplicit=explicitLocation;owner.mDepth=depth;owner.mStage=stage;}
        } programRestore(*this,baseProgram);
        const auto selectBase=[&]{mProgram=baseProgram;
            mMode=mApi.glGetUniformLocation(mProgram,"firedodoWaterTermMode");
            mExplicit=mApi.glGetUniformLocation(mProgram,"firedodoWaterExplicitUVLod");
            mDepth=mApi.glGetUniformLocation(mProgram,"firedodoWaterDepthUVTexel");};
        const auto color=[&](unsigned index){
            mApi.glUseProgram(mOriginalProgram);WaterRefractionObservation point;
            if(observeRefraction(x,y,draw,point,&audit.controls[index],true) &&
                (point.storageFormat!=expected.storageFormat ||
                 std::memcmp(point.originalColor.data(),expected.originalColor.data(),sizeof(point.originalColor))!=0))
                audit.controls[index].stage=WaterRefractionReplayStage::StoredColorMismatch;
        };
        selectBase();color(0);
        if(audit.controls[0].colorAccepted()){
            const std::array<WaterBodyInstrumentationVariant,3> variants={
                WaterBodyInstrumentationVariant::ForwardCalls,
                WaterBodyInstrumentationVariant::UnconditionalCopyNoExports,
                WaterBodyInstrumentationVariant::UnconditionalObservedNoExports};
            for(unsigned i=0;i<3;++i){
                mProgram=0;
                audit.cloneReady[i]=cloneProgram(false,false,false,false,false,false,false,false,
                    variants[i]);
                if(audit.cloneReady[i])color(i+1);
                mApi.glDeleteProgram(mProgram);selectBase();
            }
            color(4);audit.complete=true;
        }
        // Base is borrowed, never delete it when restoring the body program.
        mProgram=programRestore.program;
        return audit;
    }
    // Only one caller-selected equal-depth guard-or-Z discrepancy. Recheck the
    // exact original gate, then an original-body-only observer with the SAME
    // exact gate. No coordinate rewrites or matrix overrides. Maximum16 draws.
    template<class Draw> bool observeRefractionProjection(std::uint32_t x,std::uint32_t y,Draw&& draw,
        WaterRefractionProjectionObservation& observation)
    {
        auto candidate=observation;observation={};candidate.complete=false;candidate.originalBodyExact=false;
        candidate.baseReplay={};candidate.bodyReplay={};
        candidate.instrumentation={};candidate.bodyComparison={};
        candidate.inputs={};candidate.samples={};candidate.matrix={};
        const auto reject=[&](WaterRefractionProjectionStage stage){observation={};observation.stage=stage;
            observation.baseReplay=candidate.baseReplay;observation.bodyReplay=candidate.bodyReplay;
            observation.replayOnly=candidate.replayOnly;observation.originalBodyExact=candidate.originalBodyExact;
            observation.isolateBodyColor=candidate.isolateBodyColor;observation.instrumentation=candidate.instrumentation;
            observation.bodyComparison=candidate.bodyComparison;return false;};
        if((candidate.replayOnly?(!validWaterRefractionPacket(candidate.originalGL.packet) || !validWaterRefractionPacket(candidate.originalNative)):
            !makeWaterRefractionProjectionInputs(candidate.originalGL.packet,candidate.originalNative,candidate.inputs)) ||
            !candidate.originalGL.complete || !candidate.originalGL.colorExact)return reject(WaterRefractionProjectionStage::InputRejected);
        WaterRefractionObservation fresh;
        if(!observeRefraction(x,y,draw,fresh,&candidate.baseReplay))return reject(WaterRefractionProjectionStage::OriginalReplayRejected);
        if(fresh.storageFormat!=candidate.originalGL.storageFormat ||
            std::memcmp(fresh.packet.data(),candidate.originalGL.packet.data(),sizeof(fresh.packet))!=0 ||
            std::memcmp(fresh.originalColor.data(),candidate.originalGL.originalColor.data(),sizeof(fresh.originalColor))!=0)
            return reject(WaterRefractionProjectionStage::OriginalReplayChanged);
        Restore restore(mApi);
        struct ProgramRestore {
            WaterGLTermReplay& owner;GLuint program;GLint mode,explicitLocation,depth;const char* stage;
            explicit ProgramRestore(WaterGLTermReplay& value):owner(value),program(value.mProgram),mode(value.mMode),
                explicitLocation(value.mExplicit),depth(value.mDepth),stage(value.mStage){}
            ~ProgramRestore(){
                if(owner.mProgram!=program && owner.mProgram!=owner.mBodyProjectionProgram)owner.mApi.glDeleteProgram(owner.mProgram);
                owner.mProgram=program;owner.mMode=mode;owner.mExplicit=explicitLocation;owner.mDepth=depth;owner.mStage=stage;
            }
        } programRestore(*this);
        if(!mBodyProjectionProgram){
            if(!cloneProgram(false,false,false,false,false,false,false,true))
                return reject(WaterRefractionProjectionStage::BodyObserverUnavailable);
            mBodyProjectionProgram=mProgram;
        }else{
            mProgram=mBodyProjectionProgram;
            mMode=mApi.glGetUniformLocation(mProgram,"firedodoWaterTermMode");
            mExplicit=mApi.glGetUniformLocation(mProgram,"firedodoWaterExplicitUVLod");
            mDepth=mApi.glGetUniformLocation(mProgram,"firedodoWaterDepthUVTexel");
        }
        mApi.glUseProgram(mOriginalProgram);
        WaterRefractionObservation body;
        if(!observeRefraction(x,y,draw,body,&candidate.bodyReplay)){
            if(candidate.isolateBodyColor && candidate.bodyReplay.stage==WaterRefractionReplayStage::StoredColorMismatch)
                candidate.instrumentation=isolateBodyInstrumentation(x,y,draw,programRestore.program,fresh);
            return reject(WaterRefractionProjectionStage::BodyReplayRejected);
        }
        candidate.bodyComparison=compareWaterBodyReplay(fresh,body);
        if(!candidate.bodyComparison.exact())
            return reject(WaterRefractionProjectionStage::BodyReplayChanged);
        candidate.originalBodyExact=true;
        if(candidate.replayOnly){
            candidate.stage=WaterRefractionProjectionStage::BodyAuditAccepted;
            if(!candidate.validBodyAudit())return reject(WaterRefractionProjectionStage::FinalPacketRejected);
            observation=candidate;return true; // No matrix, projection exports or native authorization.
        }
        const GLint location=mApi.glGetUniformLocation(mOriginalProgram,"inv_proj");
        if(location<0)return reject(WaterRefractionProjectionStage::MatrixUnavailable);
        std::array<float,16> columnMajor{};
        mApi.glGetUniformfv(mOriginalProgram,location,columnMajor.data());
        for(unsigned row=0;row<4;++row)for(unsigned column=0;column<4;++column)
            candidate.matrix[row*4+column]=columnMajor[column*4+row];
        for(float value:candidate.matrix)if(!std::isfinite(value))return reject(WaterRefractionProjectionStage::MatrixInvalid);
        mApi.glUseProgram(mProgram);glEnable(GL_SCISSOR_TEST);glScissor(x,y,1,1);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);mApi.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        for(unsigned i=0;i<8;++i)glPixelStorei(restore.names[i],i?0:1);
        const float unset[4]={std::numeric_limits<float>::quiet_NaN(),0,0,0};
        std::array<std::array<float,4>,3> bodyValues{};
        for(unsigned sample=0;sample<4;++sample){
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[0]);
            mApi.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,mFramebuffers[1]);
            mApi.glBlitFramebuffer(x,y,x+1,y+1,x,y,x+1,y+1,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
            mApi.glClearBufferfv(GL_COLOR,0,unset);
            if(sample==3)mApi.glUniform4fv(mDepth,1,candidate.inputs[2].data());
            mApi.glUniform1i(mMode,sample==3?26:27+sample);draw();
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[1]);
            glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,sample==3?candidate.samples[2].data():bodyValues[sample].data());
        }
        if(glGetError()!=GL_NO_ERROR)return reject(WaterRefractionProjectionStage::GLExecutionError);
        candidate.samples[0]={bodyValues[0][2],bodyValues[2][0],bodyValues[2][1],bodyValues[0][3]};
        candidate.samples[1]={bodyValues[1][2],bodyValues[2][2],bodyValues[2][3],bodyValues[1][3]};
        if(!validWaterProjectionSamples(candidate.samples))return reject(WaterRefractionProjectionStage::SamplesInvalid);
        for(unsigned sample=0;sample<2;++sample)for(unsigned c=0;c<3;++c){
            const float expected=candidate.inputs[sample][c]*2.f-1.f;
            if(std::memcmp(&expected,&bodyValues[sample][c],sizeof(float))!=0)
                return reject(WaterRefractionProjectionStage::BodyNdcMismatch);
        }
        if(std::memcmp(&candidate.samples[0][3],&candidate.originalGL.packet[2][1],sizeof(float))!=0)
            return reject(WaterRefractionProjectionStage::ReferenceZMismatch);
        if(std::memcmp(&candidate.samples[1][3],&candidate.originalGL.packet[2][3],sizeof(float))!=0)
            return reject(WaterRefractionProjectionStage::WarpedZMismatch);
        candidate.complete=true;candidate.stage=WaterRefractionProjectionStage::Accepted;
        if(!candidate.valid())return reject(WaterRefractionProjectionStage::FinalPacketRejected);
        observation=candidate;return true;
    }
    template<class Draw> bool observe(std::uint32_t x,std::uint32_t y,Draw&& draw,
        WaterProductionTermObservation& observation)
    {
        observation={}; Restore restore(mApi);
        GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
        if(!mReady || restore.program!=mOriginalProgram || restore.draw!=mOriginalFramebuffer ||
           x>=static_cast<unsigned>(mViewport[2]) || y>=static_cast<unsigned>(mViewport[3]) ||
           !std::equal(viewport,viewport+4,mViewport) || glIsEnabled(GL_BLEND) ||
           glIsEnabled(GL_STENCIL_TEST)) return false;
        if(restore.scissorEnabled && (static_cast<int>(x)<restore.scissor[0] ||
           static_cast<int>(y)<restore.scissor[1] || static_cast<int>(x)>=restore.scissor[0]+restore.scissor[2] ||
           static_cast<int>(y)>=restore.scissor[1]+restore.scissor[3])) return false;
        mApi.glUseProgram(mProgram); glEnable(GL_SCISSOR_TEST); glScissor(x,y,1,1);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
        mApi.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        for(unsigned i=0;i<8;++i) glPixelStorei(restore.names[i],i==0?1:0);
        const float unset[4]={std::numeric_limits<float>::quiet_NaN(),0,0,0};
        std::array<std::array<float,4>,17> values{};
        for(unsigned mode=0;mode<17;++mode) {
            // Restore this pixel's pre-water depth for each mode, preserving the
            // original depth-write policy and water draw ordering in private storage.
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[0]);
            mApi.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,mFramebuffers[1]);
            mApi.glBlitFramebuffer(x,y,x+1,y+1,x,y,x+1,y+1,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
            mApi.glClearBufferfv(GL_COLOR,0,unset);
            mApi.glUniform1i(mMode,mode); draw();
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[1]);
            glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,values[mode].data());
        }
        if(glGetError()!=GL_NO_ERROR) return false;
        WaterProductionTermObservation candidate;
        candidate.color=values[0]; candidate.terms.refraction=values[1];
        candidate.terms.direct=values[2]; candidate.terms.reflection=values[3];
        candidate.directFactors=values[4];
        candidate.highlight=values[5]; candidate.atmosphere=values[6];
        for(unsigned i=0;i<5;++i) candidate.waves[i]=values[i+7];
        for(unsigned i=0;i<5;++i) candidate.sampling[i]=values[i+12];
        if(makeWaterExplicitInputs(candidate.waves,candidate.sampling,candidate.explicitInputs)) {
            for(unsigned wave=0;wave<3;++wave) {
                mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[0]);
                mApi.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,mFramebuffers[1]);
                mApi.glBlitFramebuffer(x,y,x+1,y+1,x,y,x+1,y+1,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
                mApi.glClearBufferfv(GL_COLOR,0,unset);
                mApi.glUniform3fv(mExplicit,1,candidate.explicitInputs[wave].data());
                mApi.glUniform1i(mMode,17+wave); draw();
                mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[1]);
                glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,candidate.explicitSamples[wave].data());
            }
            if(glGetError()!=GL_NO_ERROR) return false;
        }
        for(unsigned plane=0;plane<5;++plane) {
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[0]);
            mApi.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,mFramebuffers[1]);
            mApi.glBlitFramebuffer(x,y,x+1,y+1,x,y,x+1,y+1,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
            mApi.glClearBufferfv(GL_COLOR,0,unset);
            mApi.glUniform1i(mMode,20+plane); draw();
            mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[1]);
            glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,candidate.refraction[plane].data());
        }
        if(glGetError()!=GL_NO_ERROR) return false;
        // Query the actual sampler-bound scene depth, not the private water
        // depth attachment. Restore the active unit without rebinding anything.
        GLint active=0,units=0,unit=-1,bound=0,samplerObject=0;
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
        glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&units);
        const GLint location=mApi.glGetUniformLocation(mOriginalProgram,"depthMap");
        if(location>=0) mApi.glGetUniformiv(mOriginalProgram,location,&unit);
        WaterSceneSampler sampler;
        GLint format=0,width=0,height=0,minFilter=0,magFilter=0,wrapS=0,wrapT=0,base=0,compare=0;
        GLfloat anisotropy=0;
        if(unit>=0 && unit<units) {
            mApi.glActiveTexture(GL_TEXTURE0+unit);
            glGetIntegerv(GL_TEXTURE_BINDING_2D,&bound); glGetIntegerv(GL_SAMPLER_BINDING,&samplerObject);
            if(bound && !samplerObject) {
                glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_INTERNAL_FORMAT,&format);
                glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_WIDTH,&width);
                glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_HEIGHT,&height);
                glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,&minFilter);
                glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,&magFilter);
                glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,&wrapS);
                glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,&wrapT);
                glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,&base);
                glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_MODE,&compare);
                glGetTexParameterfv(GL_TEXTURE_2D,0x84fe,&anisotropy);
            }
            mApi.glActiveTexture(active);
        }
        candidate.depthFormat=static_cast<unsigned>(format);
        candidate.depthWidth=width>0?static_cast<unsigned>(width):0;
        candidate.depthHeight=height>0?static_cast<unsigned>(height):0;
        if(bound && !samplerObject && width==mViewport[2] && height==mViewport[3] &&
           waterSceneSamplerFromGL(minFilter,magFilter,wrapS,wrapT,base,compare,anisotropy,sampler) &&
           makeWaterDepthInputs(candidate.refraction,candidate.depthWidth,candidate.depthHeight,sampler,candidate.depthInputs)) {
            for(unsigned sample=0;sample<3;++sample) {
                mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[0]);
                mApi.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,mFramebuffers[1]);
                mApi.glBlitFramebuffer(x,y,x+1,y+1,x,y,x+1,y+1,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
                mApi.glClearBufferfv(GL_COLOR,0,unset);
                mApi.glUniform4fv(mDepth,1,candidate.depthInputs[sample].data());
                mApi.glUniform1i(mMode,25); draw();
                mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[1]);
                glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,candidate.depthSamples[sample].data());
            }
            candidate.depthControl=validWaterDepthSamples(candidate.depthSamples);
            if(candidate.depthControl) {
                for(unsigned sample=0;sample<3;++sample) {
                    candidate.projectionInputs[sample]={candidate.depthInputs[sample][0],
                        candidate.depthInputs[sample][1],candidate.depthSamples[sample][0],1};
                    mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[0]);
                    mApi.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,mFramebuffers[1]);
                    mApi.glBlitFramebuffer(x,y,x+1,y+1,x,y,x+1,y+1,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
                    mApi.glClearBufferfv(GL_COLOR,0,unset);
                    mApi.glUniform4fv(mDepth,1,candidate.projectionInputs[sample].data());
                    mApi.glUniform1i(mMode,26); draw();
                    mApi.glBindFramebuffer(GL_READ_FRAMEBUFFER,mFramebuffers[1]);
                    glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,candidate.projectionSamples[sample].data());
                }
                const GLint inverseLocation=mApi.glGetUniformLocation(mOriginalProgram,"inv_proj");
                bool matrixValid=inverseLocation>=0;
                if(matrixValid) {
                    std::array<float,16> columnMajor{};
                    mApi.glGetUniformfv(mOriginalProgram,inverseLocation,columnMajor.data());
                    for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column) {
                        candidate.projectionMatrix[row*4+column]=columnMajor[column*4+row];
                        if(!std::isfinite(columnMajor[column*4+row])) matrixValid=false;
                    }
                }
                candidate.projectionControl=matrixValid && validWaterProjectionInputs(candidate.projectionInputs) &&
                    validWaterProjectionSamples(candidate.projectionSamples);
            }
        }
        if(glGetError()!=GL_NO_ERROR) return false;
        candidate.complete=true;
        if(!candidate.valid()) return false;
        if(candidate.depthControl) mObservedDepthTexture=static_cast<GLuint>(bound);
        observation=candidate; return true;
    }
};
}
