// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual GL source-over draws sampling D3D-written imported textures. This
// deliberately isolates ownership/order, not the production lighting shaders.
class CommonReturnImage
{
    GL gl;
    GLuint program=0,fbo=0,color=0;
    unsigned cycle=0;
    static constexpr int side=32;
    const std::array<Face,3> faces={{
        {-.9f,-.9f,.8f,.8f,0,{1,1,1,1}},
        {-.7f,-.7f,.9f,.9f,0,{1,1,1,1}},
        {-.4f,-.4f,.4f,.4f,0,{.2f,1,.1f,.4f}}}};
    void clear()
    {
        gl.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        glViewport(0,0,side,side); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);
        glDisable(GL_SCISSOR_TEST); glDisable(GL_DITHER); glDisable(GL_FRAMEBUFFER_SRGB);
        glEnable(GL_BLEND);
        gl.glBlendFuncSeparate(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_ZERO,GL_ONE_MINUS_SRC_ALPHA);
        glClearColor(.04f,.07f,.1f,1); glClear(GL_COLOR_BUFFER_BIT);
    }
    void draw(unsigned i,GLuint source=0)
    {
        gl.glUseProgram(program); gl.glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D,source);
        gl.glUniform1i(gl.glGetUniformLocation(program,"source"),0);
        gl.glUniform1i(gl.glGetUniformLocation(program,"sampleSource"),source ? 1 : 0);
        const float alpha=i==0 ? 128.f/255.f : i==1 ? 179.f/255.f : .4f;
        const float tint[4]={i==2 ? .2f : float(10+cycle*7)/255.f,
            i==2 ? 1.f : float(20+i*6*17)/255.f,
            i==2 ? .1f : float(200-cycle*3)/255.f,alpha};
        gl.glUniform4fv(gl.glGetUniformLocation(program,"tint"),1,tint);
        quad(faces[i]);
    }
    Pixels pixels()
    {
        Pixels p(side*side*4); glReadPixels(0,0,side,side,GL_RGBA,GL_UNSIGNED_BYTE,p.data());
        return p;
    }
public:
    CommonReturnImage()
    {
        program=gl.program("uniform sampler2D source; uniform int sampleSource; uniform vec4 tint;\n"
            "in vec2 vary_texcoord0; out vec4 fragColor;\n"
            "void main(){fragColor=sampleSource!=0 ? vec4(texture(source,vary_texcoord0).rgb,tint.a) : tint;}");
        gl.glGenFramebuffers(1,&fbo); gl.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        color=texture(GL_RGBA8,side,side,GL_RGBA,GL_UNSIGNED_BYTE);
        gl.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,color,0);
        require(gl.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"common return image FBO");
    }
    void begin(unsigned generation) { cycle=generation; clear(); }
    void composite(unsigned i,GLuint source) { draw(i,source); }
    void finish(unsigned consumed)
    {
        // Only the unconsumed suffix falls back, even after a rejected return.
        for(unsigned i=consumed;i<2;++i) draw(i);
        draw(2); const auto actual=pixels();
        clear(); draw(0); draw(1); draw(2); const auto reference=pixels();
        require(actual==reference,"shared acquire/return preserves ordered alpha plus fallback and following GL draw");
        clear(); draw(1); draw(0); draw(2);
        require(pixels()!=reference,"common return image detects reversed alpha order");
        if(consumed)
        {
            clear(); for(unsigned i=0;i<consumed;++i) draw(i);
            draw(0); draw(1); draw(2);
            require(pixels()!=reference,"common return image detects replay after committed failure");
        }
        gl.glUseProgram(0); glBindTexture(GL_TEXTURE_2D,0);
        require(glGetError()==GL_NO_ERROR,"common return image comparison status");
    }
    ~CommonReturnImage()
    {
        gl.glBindFramebuffer(GL_FRAMEBUFFER,0); gl.glDeleteFramebuffers(1,&fbo);
        glDeleteTextures(1,&color); gl.glDeleteProgram(program);
    }
};
