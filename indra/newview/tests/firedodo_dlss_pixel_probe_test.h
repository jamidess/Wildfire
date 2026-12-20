// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#define GL_PIXEL_PACK_BUFFER 0x88EB
#define GL_PIXEL_PACK_BUFFER_BINDING 0x88ED
#define GL_PACK_IMAGE_HEIGHT 0x806C
#define GL_PACK_SKIP_IMAGES 0x806B
#include "../firedodo_dlss_pixel_probe.h"

static void verifyDLSSPixelProbe()
{
    struct Api
    {
        void (APIENTRY* glGetTextureSubImage)(GLuint,GLint,GLint,GLint,GLint,GLsizei,GLsizei,GLsizei,GLenum,GLenum,GLsizei,void*);
        void (APIENTRY* glBindBuffer)(GLenum,GLuint);
    } api;
    api.glGetTextureSubImage=shaderProc<decltype(api.glGetTextureSubImage)>("glGetTextureSubImage");
    api.glBindBuffer=shaderProc<decltype(api.glBindBuffer)>("glBindBuffer");
    const auto genBuffers=shaderProc<void (APIENTRY*)(GLsizei,GLuint*)>("glGenBuffers");
    const auto deleteBuffers=shaderProc<void (APIENTRY*)(GLsizei,const GLuint*)>("glDeleteBuffers");
    GLuint textures[2]={},buffer=0;
    glGenTextures(2,textures);
    const float vectors[]={.125f,-.25f,.75f,-.5f};
    glBindTexture(GL_TEXTURE_2D,textures[0]);
    glTexImage2D(GL_TEXTURE_2D,0,0x822F /* RG16F, same as viewer */,2,1,0,0x8227 /* RG */,GL_FLOAT,vectors);
    const float depths[]={1.f,.75f};
    glBindTexture(GL_TEXTURE_2D,textures[1]);
    glTexImage2D(GL_TEXTURE_2D,0,0x8CAC /* DEPTH_COMPONENT32F */,2,1,0,GL_DEPTH_COMPONENT,GL_FLOAT,depths);
    genBuffers(1,&buffer); api.glBindBuffer(GL_PIXEL_PACK_BUFFER,buffer);
    const GLenum names[]={GL_PACK_ALIGNMENT,GL_PACK_ROW_LENGTH,GL_PACK_SKIP_ROWS,GL_PACK_SKIP_PIXELS,
        GL_PACK_SWAP_BYTES,GL_PACK_LSB_FIRST,GL_PACK_IMAGE_HEIGHT,GL_PACK_SKIP_IMAGES};
    const GLint poison[]={8,13,2,3,1,1,17,4};
    GLint saved[8]={};
    for(int i=0;i<8;++i) { glGetIntegerv(names[i],&saved[i]); glPixelStorei(names[i],poison[i]); }
    for(int x=0;x<2;++x)
    {
        float mv[2]={},d=0;
        require(firedodo_dlss::readProbePixel(api,textures[0],0x8227,x,0,mv,sizeof(mv)),"read signed RG motion texel");
        require(firedodo_dlss::readProbePixel(api,textures[1],GL_DEPTH_COMPONENT,x,0,&d,sizeof(d)),"read depth texel");
        require(mv[0]==vectors[x*2] && mv[1]==vectors[x*2+1] && d==depths[x],"DSA probe preserves signed values and texel position");
        unsigned short raw[2]={};
        const unsigned short expected[4]={0x3000,0xb400,0x3a00,0xb800};
        require(firedodo_dlss::readProbePixel(api,textures[0],0x8227,x,0,raw,sizeof(raw),0x140B /* HALF_FLOAT */),"read raw half bits");
        require(raw[0]==expected[x*2] && raw[1]==expected[x*2+1],"GL half bits for D3D comparison");
        GLint actual=0;
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&actual); require(actual==GLint(buffer),"restore pixel pack buffer");
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&actual); require(actual==GLint(textures[1]),"preserve texture binding");
        for(int i=0;i<8;++i) { glGetIntegerv(names[i],&actual); require(actual==poison[i],"restore pack state"); }
    }
    float region[4]={};
    require(firedodo_dlss::readProbePixel(api,textures[0],0x8227,0,0,region,sizeof(region),GL_FLOAT,2,1),"read texture region");
    for(int i=0;i<4;++i) require(region[i]==vectors[i],"region dimensions and ordering preserved");
    require(glGetError()==GL_NO_ERROR,"pixel probe GL readback without errors");
    for(int i=0;i<8;++i) glPixelStorei(names[i],saved[i]);
    api.glBindBuffer(GL_PIXEL_PACK_BUFFER,0); deleteBuffers(1,&buffer);
    glBindTexture(GL_TEXTURE_2D,0); glDeleteTextures(2,textures);
    std::cout<<"[PASS] DLSS pixel probe: signed RG16F/depth texels and poisoned pack-state restoration"<<std::endl;
}
