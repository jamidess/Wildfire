// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Synthetic independent GL load, never samples the shared D3D textures.
// No readback, error query or flush between enqueue() and acquisition.
class AcquireGLLoad
{
    GL gl;
    GLuint program=0, fbo=0, color=0;
    GLint tintLocation=-1;
    static constexpr unsigned side=1024, draws=64;
public:
    AcquireGLLoad()
    {
        program=gl.program("uniform vec4 tint; out vec4 fragColor; void main(){fragColor=tint;}");
        tintLocation=gl.glGetUniformLocation(program,"tint");
        gl.glGenFramebuffers(1,&fbo); gl.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        color=texture(GL_RGBA8,side,side,GL_RGBA,GL_UNSIGNED_BYTE);
        gl.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,color,0);
        require(gl.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"GL load FBO");
        require(glGetError()==GL_NO_ERROR,"GL load initialization");
    }
    void enqueue(unsigned cycle)
    {
        gl.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glViewport(0,0,side,side);
        glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST);
        glDisable(GL_DITHER); glDisable(GL_FRAMEBUFFER_SRGB); glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
        glClearColor(0,0,0,1); glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_BLEND);
        gl.glBlendFuncSeparate(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_ZERO,GL_ONE);
        gl.glUseProgram(program);
        const float tint[4]={float(40+cycle*3)/255.f,100.f/255.f,180.f/255.f,.5f};
        gl.glUniform4fv(tintLocation,1,tint);
        const Face face={-1,-1,1,1,0,{1,1,1,1}};
        for(unsigned i=0;i<draws;++i) quad(face);
    }
    void validate(unsigned cycle)
    {
        // Deliberately after acquisition/return; never masks the setter cost.
        gl.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        Pixels pixels(side*side*4);
        glReadPixels(0,0,side,side,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
        const int expected[4]={int(40+cycle*3),100,180,255};
        for(unsigned i=0;i<pixels.size();++i)
            require(std::abs(int(pixels[i])-expected[i%4])<=2,"GL load converges to expected color on every pixel");
        gl.glUseProgram(0); glDisable(GL_BLEND);
        require(glGetError()==GL_NO_ERROR,"GL load validation status");
    }
    ~AcquireGLLoad()
    {
        gl.glBindFramebuffer(GL_FRAMEBUFFER,0); gl.glDeleteFramebuffers(1,&fbo);
        glDeleteTextures(1,&color); gl.glDeleteProgram(program);
    }
};
