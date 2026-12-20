// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <vector>
#include <cstdint>
#include <cmath>

// Used alongside FIREDODO_WATER_REPLAY_GL. This one-shot diagnostic adapter
// samples the source depth exactly as a GL shader does, then reads owned R32F.
#define FIREDODO_SHADER_DEPTH_EXTRA_GL(X) \
    X(PFNGLGENVERTEXARRAYSPROC,glGenVertexArrays) \
    X(PFNGLBINDVERTEXARRAYPROC,glBindVertexArray) \
    X(PFNGLDELETEVERTEXARRAYSPROC,glDeleteVertexArrays) \
    X(PFNGLBINDSAMPLERPROC,glBindSampler) \
    X(PFNGLCLAMPCOLORPROC,glClampColor)

namespace firedodo_alpha_capture
{
// No assumed integer-depth normalization rule or global ULP bias. This reads
// the exact shader texelFetch conversion into a private float attachment. Only
// one-shot comparison diagnostics call it; ordinary viewer rendering is unchanged.
template<class Api>
bool readShaderDepth(Api& api,int& width,int& height,GLuint source,std::vector<float>& pixels)
{
    pixels.clear(); width=height=0;
    struct Owner {
        Api& api;
        GLuint program=0,vertex=0,fragment=0,fbo=0,target=0,vao=0;
        GLint oldProgram=0,draw=0,read=0,active=0,texture=0,sampler=0,oldVao=0,pack=0,unpack=0;
        GLint viewport[4]={},polygon[2]={},packing[8]={},clamp=0;
        GLboolean mask[4]={};
        const GLenum packNames[8]={GL_PACK_ALIGNMENT,GL_PACK_ROW_LENGTH,GL_PACK_SKIP_ROWS,GL_PACK_SKIP_PIXELS,
            GL_PACK_SWAP_BYTES,GL_PACK_LSB_FIRST,GL_PACK_IMAGE_HEIGHT,GL_PACK_SKIP_IMAGES};
        const GLenum capNames[13]={GL_BLEND,GL_DEPTH_TEST,GL_STENCIL_TEST,GL_CULL_FACE,GL_SCISSOR_TEST,
            GL_RASTERIZER_DISCARD,GL_DITHER,GL_FRAMEBUFFER_SRGB,GL_COLOR_LOGIC_OP,GL_POLYGON_OFFSET_FILL,
            GL_SAMPLE_MASK,GL_SAMPLE_COVERAGE,GL_SAMPLE_ALPHA_TO_COVERAGE};
        GLboolean caps[13]={},clips[8]={};
        explicit Owner(Api& a):api(a) {
            glGetIntegerv(GL_CURRENT_PROGRAM,&oldProgram); glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&draw);
            glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read); glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
            glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&oldVao); glGetIntegerv(GL_VIEWPORT,viewport);
            glGetIntegerv(GL_POLYGON_MODE,polygon);
            // Core profiles expose one polygon mode and permit only
            // FRONT_AND_BACK. The second array entry is not written there.
            // Compatibility profiles may retain distinct front/back modes.
            GLint profile=0; glGetIntegerv(GL_CONTEXT_PROFILE_MASK,&profile);
            if(profile&GL_CONTEXT_CORE_PROFILE_BIT) polygon[1]=polygon[0];
            glGetBooleanv(GL_COLOR_WRITEMASK,mask);
            glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&pack); glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&unpack);
            glGetIntegerv(GL_CLAMP_READ_COLOR,&clamp);
            for(unsigned i=0;i<8;++i) { glGetIntegerv(packNames[i],packing+i); clips[i]=glIsEnabled(GL_CLIP_DISTANCE0+i); }
            for(unsigned i=0;i<13;++i) caps[i]=glIsEnabled(capNames[i]);
            api.glActiveTexture(GL_TEXTURE0); glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture);
            glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
        }
        ~Owner() {
            api.glUseProgram(oldProgram); api.glBindVertexArray(oldVao);
            api.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,draw); api.glBindFramebuffer(GL_READ_FRAMEBUFFER,read);
            glBindTexture(GL_TEXTURE_2D,texture); api.glBindSampler(0,sampler); api.glActiveTexture(active);
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER,pack); api.glBindBuffer(GL_PIXEL_UNPACK_BUFFER,unpack);
            for(unsigned i=0;i<8;++i) {
                glPixelStorei(packNames[i],packing[i]);
                if(clips[i]) glEnable(GL_CLIP_DISTANCE0+i); else glDisable(GL_CLIP_DISTANCE0+i);
            }
            for(unsigned i=0;i<13;++i) { if(caps[i]) glEnable(capNames[i]); else glDisable(capNames[i]); }
            glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);
            if(polygon[0]==polygon[1]) glPolygonMode(GL_FRONT_AND_BACK,polygon[0]);
            else { glPolygonMode(GL_FRONT,polygon[0]); glPolygonMode(GL_BACK,polygon[1]); }
            glColorMask(mask[0],mask[1],mask[2],mask[3]); api.glClampColor(GL_CLAMP_READ_COLOR,clamp);
            if(program) api.glDeleteProgram(program);
            if(vertex) api.glDeleteShader(vertex); if(fragment) api.glDeleteShader(fragment);
            if(fbo) api.glDeleteFramebuffers(1,&fbo); if(target) glDeleteTextures(1,&target);
            if(vao) api.glDeleteVertexArrays(1,&vao);
        }
    } owner(api);
    if(!source) return false;
    GLint feedback=0; glGetIntegerv(GL_TRANSFORM_FEEDBACK_ACTIVE,&feedback);
    if(feedback) return false;
    glBindTexture(GL_TEXTURE_2D,source);
    GLint format=0,base=0,compare=0;
    glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_WIDTH,&width);
    glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_HEIGHT,&height);
    glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_INTERNAL_FORMAT,&format);
    glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,&base);
    glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_MODE,&compare);
    if(width<=0 || height<=0 || width>4096 || height>4096 || base || compare!=GL_NONE ||
       (format!=GL_DEPTH_COMPONENT24 && format!=GL_DEPTH24_STENCIL8 &&
        format!=GL_DEPTH_COMPONENT32F && format!=GL_DEPTH32F_STENCIL8)) return false;
    const auto compile=[&](GLenum type,const char* text,GLuint& result) {
        result=api.glCreateShader(type); if(!result) return false;
        api.glShaderSource(result,1,&text,nullptr); api.glCompileShader(result);
        GLint ok=0; api.glGetShaderiv(result,GL_COMPILE_STATUS,&ok); return ok!=0;
    };
    const char* vertex="#version 330 core\nvoid main(){vec2 uv=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(uv*2-1,0,1);}";
    const char* fragment="#version 330 core\nuniform sampler2D sourceDepth;out float result;void main(){result=texelFetch(sourceDepth,ivec2(gl_FragCoord.xy),0).r;}";
    if(!compile(GL_VERTEX_SHADER,vertex,owner.vertex) || !compile(GL_FRAGMENT_SHADER,fragment,owner.fragment)) return false;
    owner.program=api.glCreateProgram(); if(!owner.program) return false;
    api.glAttachShader(owner.program,owner.vertex); api.glAttachShader(owner.program,owner.fragment);
    api.glBindFragDataLocation(owner.program,0,"result"); api.glLinkProgram(owner.program);
    GLint linked=0; api.glGetProgramiv(owner.program,GL_LINK_STATUS,&linked); if(!linked) return false;
    const GLint location=api.glGetUniformLocation(owner.program,"sourceDepth"); if(location<0) return false;
    api.glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0); glGenTextures(1,&owner.target);
    glBindTexture(GL_TEXTURE_2D,owner.target);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D,0,GL_R32F,width,height,0,GL_RED,GL_FLOAT,nullptr);
    api.glGenFramebuffers(1,&owner.fbo); api.glBindFramebuffer(GL_FRAMEBUFFER,owner.fbo);
    api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,owner.target,0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0); glReadBuffer(GL_COLOR_ATTACHMENT0);
    if(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) return false;
    for(GLenum cap:owner.capNames) glDisable(cap);
    for(unsigned i=0;i<8;++i) glDisable(GL_CLIP_DISTANCE0+i);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);
    glViewport(0,0,width,height); api.glGenVertexArrays(1,&owner.vao); api.glBindVertexArray(owner.vao);
    api.glUseProgram(owner.program); api.glUniform1i(location,0);
    glBindTexture(GL_TEXTURE_2D,source); api.glBindSampler(0,0);
    glDrawArrays(GL_TRIANGLES,0,3);
    api.glBindBuffer(GL_PIXEL_PACK_BUFFER,0); api.glClampColor(GL_CLAMP_READ_COLOR,GL_FALSE);
    for(unsigned i=0;i<8;++i) glPixelStorei(owner.packNames[i],i==0?1:0);
    std::vector<float> candidate(std::size_t(width)*height);
    glReadPixels(0,0,width,height,GL_RED,GL_FLOAT,candidate.data());
    if(glGetError()!=GL_NO_ERROR) return false;
    for(float value:candidate) if(!std::isfinite(value) || value<0 || value>1) return false;
    pixels=std::move(candidate); return true;
}
}
