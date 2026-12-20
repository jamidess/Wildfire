// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_star_gpu_test.h"
#include <fstream>
#include <iterator>

namespace firedodo_native_test
{
template<class GL> inline std::vector<float> skyStarGLImage(GL& gl,const char* path,
    unsigned width=1024,unsigned height=576,bool forceOpaqueBloom=false)
{
    using namespace firedodo_native;
    std::ifstream stream(path); SkyStarSample sample;
    require(stream && readSkyStarReplay(stream,sample),"star GL replay input");
    if(forceOpaqueBloom) makeSkyStarBloomOpaque(sample);
    const auto source=[](const char* shaderPath) {
        std::ifstream file(shaderPath); require(file.good(),"read production star shader");
        return std::string(std::istreambuf_iterator<char>(file),{});
    };
    auto vertex=source("indra/newview/app_settings/shaders/class1/deferred/starsV.glsl");
    const auto replace=[&](const char* from,const char* to) {
        const auto at=vertex.find(from); require(at!=std::string::npos,"star GLSL vertex input anchor");
        vertex.replace(at,std::strlen(from),to);
    };
    replace("in vec3 position;","vec3 position;");
    replace("in vec4 diffuse_color;","vec4 diffuse_color;");
    replace("in vec2 texcoord0;","vec2 texcoord0;");
    const auto main=vertex.find("void main()"); require(main!=std::string::npos,"star GLSL vertex entry");
    vertex.replace(main,std::strlen("void main()"),"void starOriginalMain()");
    vertex+="\nvoid main(){ position=gl_Vertex.xyz; diffuse_color=gl_Color; texcoord0=gl_MultiTexCoord0.xy; starOriginalMain(); }\n";
    auto fragment=source("indra/newview/app_settings/shaders/class1/deferred/starsF.glsl");
    fragment="#define GBUFFER_FLAG_SKIP_ATMOS 0.0\n"+fragment;
    const GLuint program=gl.program(fragment,vertex); gl.glUseProgram(program);
    gl.glUniformMatrix4fv(gl.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_FALSE,sample.clipGL.data());
    gl.glUniformMatrix4fv(gl.glGetUniformLocation(program,"texture_matrix0"),1,GL_FALSE,sample.textureGL.data());
    gl.glUniform1f(gl.glGetUniformLocation(program,"time"),sample.time);
    gl.glUniform1f(gl.glGetUniformLocation(program,"custom_alpha"),sample.customAlpha);
    const GLint blend=gl.glGetUniformLocation(program,"blend_factor"); if(blend>=0) gl.glUniform1f(blend,sample.blendFactor);
    gl.glUniform1i(gl.glGetUniformLocation(program,"diffuseMap"),0);

    GLuint textures[2]={},fbo=0; glGenTextures(2,textures);
    const auto& bloom=*sample.bloom; gl.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,textures[0]);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,bloom.u==SkyTextureWrap::Repeat?GL_REPEAT:GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,bloom.v==SkyTextureWrap::Repeat?GL_REPEAT:GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,bloom.filter==SkyTextureFilter::Trilinear?GL_LINEAR_MIPMAP_LINEAR:
        bloom.filter==SkyTextureFilter::Point?GL_NEAREST:GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,bloom.filter==SkyTextureFilter::Point?GL_NEAREST:GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,0);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,static_cast<GLint>(bloom.mips.size()-1));
    const GLint internal=bloom.format==SkyTextureFormat::LinearRGBA32F?GL_RGBA32F:
        bloom.format==SkyTextureFormat::SRGBA8?GL_SRGB8_ALPHA8:GL_RGBA8;
    const GLenum type=bloom.format==SkyTextureFormat::LinearRGBA32F?GL_FLOAT:GL_UNSIGNED_BYTE;
    for(unsigned level=0;level<bloom.mips.size();++level) { const auto& mip=bloom.mips[level];
        glTexImage2D(GL_TEXTURE_2D,level,internal,mip.width,mip.height,0,GL_RGBA,type,mip.bytes.data()); }

    gl.glGenFramebuffers(1,&fbo); gl.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
    // Keep the replay bloom bound on sampler unit zero. The attachment uses an
    // otherwise unused unit so setup cannot replace the shader input.
    gl.glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D,textures[1]); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,width,height,0,GL_RGBA,GL_FLOAT,nullptr);
    gl.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,textures[1],0);
    const GLenum attachment=GL_COLOR_ATTACHMENT0; gl.glDrawBuffers(1,&attachment); glReadBuffer(attachment);
    require(gl.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"star GL framebuffer");
    glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_SCISSOR_TEST); glDisable(GL_CULL_FACE);
    glDisable(GL_DITHER); glDisable(GL_FRAMEBUFFER_SRGB); glViewport(0,0,width,height);
    glClearColor(0,0,0,0); glClear(GL_COLOR_BUFFER_BIT); gl.glActiveTexture(GL_TEXTURE0);
    glBegin(GL_TRIANGLES);
    for(const auto& item:sample.geometry.vertices) {
        glColor4fv(item.color); glTexCoord2fv(item.uv); glVertex3fv(item.position);
    }
    glEnd();
    std::vector<float> raw(std::size_t(width)*height*4),result(raw.size());
    glReadPixels(0,0,width,height,GL_RGBA,GL_FLOAT,raw.data());
    for(unsigned y=0;y<height;++y) std::memcpy(result.data()+std::size_t(y)*width*4,
        raw.data()+std::size_t(height-1-y)*width*4,std::size_t(width)*16);
    require(glGetError()==GL_NO_ERROR,"star GL image errors");
    gl.glUseProgram(0); gl.glDeleteProgram(program); gl.glBindFramebuffer(GL_FRAMEBUFFER,0);
    gl.glDeleteFramebuffers(1,&fbo); glDeleteTextures(2,textures); gl.glActiveTexture(GL_TEXTURE0);
    return result;
}

template<class GL> inline void runCapturedSkyStarImages(ID3D12Device* device,ID3D12CommandQueue* queue,
    GL& gl,const char* path)
{
    constexpr unsigned width=1024,height=576;
    std::vector<float> d3d; runSkyStarReplay(device,queue,path,&d3d);
    const auto ogl=skyStarGLImage(gl,path,width,height);
    require(d3d.size()==ogl.size(),"star GL/D3D image extents");
    constexpr float tolerance=3.f/255.f;
    float maximum=0; double sum=0; unsigned over=0,glCovered=0,d3dCovered=0,common=0;
    std::array<float,4> channelMax={}; std::array<double,4> channelSum={}; std::array<unsigned,4> channelOver={};
    for(std::size_t pixel=0;pixel<std::size_t(width)*height;++pixel) {
        bool glLit=false,d3dLit=false;
        for(unsigned channel=0;channel<4;++channel) {
            const auto at=4*pixel+channel; require(std::isfinite(d3d[at]) && std::isfinite(ogl[at]),"star GL/D3D finite");
            const float error=std::abs(d3d[at]-ogl[at]); maximum=std::max(maximum,error); sum+=error; over+=error>tolerance;
            channelMax[channel]=std::max(channelMax[channel],error); channelSum[channel]+=error;
            channelOver[channel]+=error>tolerance;
            glLit|=std::abs(ogl[at])>1e-7f; d3dLit|=std::abs(d3d[at])>1e-7f;
        }
        glCovered+=glLit; d3dCovered+=d3dLit; common+=glLit&&d3dLit;
    }
    const double mean=sum/d3d.size();
    std::cout<<"Captured star GL/D3D image "<<width<<'x'<<height<<" GL="<<glCovered
        <<" D3D="<<d3dCovered<<" common="<<common<<" max="<<maximum<<" mean="<<mean
        <<" overTolerance="<<over<<" channelMax="<<channelMax[0]<<','<<channelMax[1]<<','<<channelMax[2]<<','<<channelMax[3]
        <<" channelMean="<<channelSum[0]/(width*height)<<','<<channelSum[1]/(width*height)<<','
        <<channelSum[2]/(width*height)<<','<<channelSum[3]/(width*height)
        <<" channelOver="<<channelOver[0]<<','<<channelOver[1]<<','<<channelOver[2]<<','<<channelOver[3]<<std::endl;
    std::vector<float> opaqueD3D; runSkyStarReplay(device,queue,path,&opaqueD3D,true);
    const auto opaqueGL=skyStarGLImage(gl,path,width,height,true); float opaqueAlphaMax=0; unsigned opaqueAlphaOver=0;
    for(std::size_t pixel=0;pixel<std::size_t(width)*height;++pixel) {
        const float error=std::abs(opaqueD3D[4*pixel+3]-opaqueGL[4*pixel+3]);
        opaqueAlphaMax=std::max(opaqueAlphaMax,error); opaqueAlphaOver+=error>tolerance;
    }
    std::cout<<"Captured star opaque-bloom control alphaMax="<<opaqueAlphaMax
        <<" alphaOver="<<opaqueAlphaOver<<std::endl;
    require(glCovered && glCovered==d3dCovered && common==glCovered,
        "captured star GL/D3D exact raster coverage");
    require(channelMax[0]<1e-5f && channelMax[1]<1e-5f && channelMax[2]<1e-5f &&
            channelOver[0]==0 && channelOver[1]==0 && channelOver[2]==0,
        "captured star GL/D3D RGB equivalence");
    // starsF.glsl deliberately applies fract() to an interpolated phase.  A few
    // fragments can therefore land on opposite sides of its discontinuity when
    // GL and D3D rasterizers round the interpolant differently.  Keep this bound
    // local to alpha and to the measured production capture; RGB and coverage
    // remain exact enough to catch texture, matrix, geometry and blend mistakes.
    require(channelMax[3]<0.04f && channelSum[3]/(width*height)<1e-6 && channelOver[3]<=8,
        "captured star GL/D3D bounded twinkle-boundary alpha");
    require(opaqueAlphaMax>channelMax[3] && opaqueAlphaOver>channelOver[3],
        "captured star opaque-bloom control isolates twinkle interpolation");
    std::cout<<"[PASS] Captured star image: exact GL/D3D12 coverage and RGB, bounded production twinkle alpha, actual geometry/matrices/time/bloom mips"<<std::endl;
}
}
