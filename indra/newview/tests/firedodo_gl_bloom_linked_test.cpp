// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Real OpenGL regression for the unchanged effect shaders and viewer's
// default four-pass RGBA8 chain; no generated substitute fragment shader.
#define main firedodo_gl_glow_linked_harness_main
#pragma warning(push)
#pragma warning(disable:4716)
#include "firedodo_gl_glow_linked_test.cpp"
#pragma warning(pop)
#undef main
#include <cmath>

int main()
{
    Context context; Api api;
    const GLuint program=api.glCreateProgram();
    api.attach(program,GL_VERTEX_SHADER,"class1/effects/glowV.glsl","");
    api.attach(program,GL_FRAGMENT_SHADER,"class1/effects/glowF.glsl","");
    api.glLinkProgram(program); GLint linked=0; api.glGetProgramiv(program,GL_LINK_STATUS,&linked);
    if(!linked) { char log[8192]={}; api.glGetProgramInfoLog(program,sizeof(log),nullptr,log); std::cerr<<log; }
    require(linked!=0,"link actual unchanged glowV/glowF effect shaders");
    api.glUseProgram(program);
    const GLint position=api.glGetAttribLocation(program,"position");
    const GLint delta=api.glGetUniformLocation(program,"glowDelta");
    const GLint strength=api.glGetUniformLocation(program,"glowStrength");
    const GLint image=api.glGetUniformLocation(program,"diffuseMap");
    require(position>=0&&delta>=0&&strength>=0&&image>=0,"actual blur program contract");
    api.glUniform1i(image,0); api.glUniform1f(strength,.325f);
    const auto uniform2f=entry<PFNGLUNIFORM2FPROC>("glUniform2f");
    GLuint vao=0,vbo=0,fbo=0;
    api.glGenVertexArrays(1,&vao); api.glBindVertexArray(vao);
    api.glGenBuffers(1,&vbo); api.glBindBuffer(GL_ARRAY_BUFFER,vbo);
    const float vertices[]={-1,-1,0,3,-1,0,-1,3,0};
    api.glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices,GL_STATIC_DRAW);
    api.glVertexAttribPointer(static_cast<GLuint>(position),3,GL_FLOAT,GL_FALSE,3*sizeof(float),nullptr);
    api.glEnableVertexAttribArray(static_cast<GLuint>(position));
    GLuint textures[3]={}; glGenTextures(3,textures); api.glActiveTexture(GL_TEXTURE0);
    const unsigned char initial[]={26,26,26,255},empty[4]={};
    for(unsigned i=0;i<3;++i)
    {
        glBindTexture(GL_TEXTURE_2D,textures[i]);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,i==0?initial:empty);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    }
    api.glGenFramebuffers(1,&fbo); api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
    glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);
    glDisable(GL_DITHER); glDisable(GL_FRAMEBUFFER_SRGB);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glViewport(0,0,1,1);
    const std::array<unsigned,4> expected{{43,71,118,196}};
    unsigned source=0; int normalizedByte=26;
    for(unsigned pass=0;pass<4;++pass)
    {
        const unsigned destination=1+pass%2;
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,textures[destination],0);
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"RGBA8 blur framebuffer");
        glBindTexture(GL_TEXTURE_2D,textures[source]);
        uniform2f(delta,pass%2?0.f:1.3f/512.f,pass%2?1.3f/512.f:0.f);
        glClearColor(0,0,0,0); glClear(GL_COLOR_BUFFER_BIT); glDrawArrays(GL_TRIANGLES,0,3);
        std::array<unsigned char,4> pixel{}; glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel.data());
        for(unsigned channel=0;channel<3;++channel)
            require(std::abs(int(pixel[channel])-int(expected[pass]))<=1,"actual GL stock four-pass default glow preserves moderate energy");
        normalizedByte=static_cast<int>(std::nearbyint(normalizedByte*.325));
        std::cout<<"Stock GL RGBA8 pass "<<pass+1<<": "<<unsigned(pixel[0])<<" bytes"<<std::endl;
        source=destination;
    }
    require(normalizedByte==0,"independent former normalized-kernel chain quantizes moderate glow to zero");
    api.glBindFramebuffer(GL_FRAMEBUFFER,0); api.glDeleteFramebuffers(1,&fbo);
    glDeleteTextures(3,textures); api.glBindVertexArray(0); api.glDeleteVertexArrays(1,&vao);
    api.glDeleteBuffers(1,&vbo); api.glUseProgram(0); api.glDeleteProgram(program);
    require(glGetError()==GL_NO_ERROR&&debugErrors==0,"clean actual GL glow regression retirement");
    std::cout<<"[PASS] Actual unchanged Firestorm effects/glowV+glowF default .325 strength, four RGBA8 passes: 26 -> 43 -> 71 -> 118 -> 196 bytes; former normalized kernel ends at zero; GL debug errors="<<debugErrors<<std::endl;
}
