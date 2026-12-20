// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// Executes the production velocity fragment shader; encode signed output only
// for readback from the hidden window's UNORM backbuffer.
static void verifySkyVelocity()
{
    const auto createShader=shaderProc<GLuint (APIENTRY*)(GLenum)>("glCreateShader");
    const auto source=shaderProc<void (APIENTRY*)(GLuint,GLsizei,const char* const*,const GLint*)>("glShaderSource");
    const auto compile=shaderProc<void (APIENTRY*)(GLuint)>("glCompileShader");
    const auto shaderStatus=shaderProc<void (APIENTRY*)(GLuint,GLenum,GLint*)>("glGetShaderiv");
    const auto createProgram=shaderProc<GLuint (APIENTRY*)()>("glCreateProgram");
    const auto attach=shaderProc<void (APIENTRY*)(GLuint,GLuint)>("glAttachShader");
    const auto link=shaderProc<void (APIENTRY*)(GLuint)>("glLinkProgram");
    const auto programStatus=shaderProc<void (APIENTRY*)(GLuint,GLenum,GLint*)>("glGetProgramiv");
    const auto use=shaderProc<void (APIENTRY*)(GLuint)>("glUseProgram");
    const auto location=shaderProc<GLint (APIENTRY*)(GLuint,const char*)>("glGetUniformLocation");
    const auto matrix=shaderProc<void (APIENTRY*)(GLint,GLsizei,GLboolean,const GLfloat*)>("glUniformMatrix4fv");
    const auto scalar=shaderProc<void (APIENTRY*)(GLint,GLint)>("glUniform1i");
    const auto scalarFloat=shaderProc<void (APIENTRY*)(GLint,GLfloat)>("glUniform1f");
    const auto vector2=shaderProc<void (APIENTRY*)(GLint,GLfloat,GLfloat)>("glUniform2f");
    const auto deleteShader=shaderProc<void (APIENTRY*)(GLuint)>("glDeleteShader");
    const auto deleteProgram=shaderProc<void (APIENTRY*)(GLuint)>("glDeleteProgram");
    std::ifstream file("indra/newview/app_settings/shaders/class1/deferred/velocityF.glsl");
    require(bool(file),"open production velocity shader"); std::ostringstream text; text<<file.rdbuf();
    auto fragment=text.str(); const auto output=fragment.find("out vec2 frag_data;");
    require(output!=std::string::npos,"velocity output declaration"); fragment.replace(output,19,"vec2 frag_data;");
    fragment="#version 330 compatibility\n#define main velocityMain\n"+fragment+
        "\n#undef main\nuniform float probeGain; out vec4 testColor; void main(){ velocityMain(); testColor=vec4(frag_data*probeGain+.5,0,1); }\n";
    const std::string vertex="#version 330 compatibility\nout vec2 vary_fragcoord; void main(){ gl_Position=gl_Vertex; vary_fragcoord=gl_Vertex.xy*.5+.5; }";
    const auto build=[&](GLenum type,const std::string& code) {
        GLuint s=createShader(type); const char* p=code.c_str(); source(s,1,&p,nullptr); compile(s);
        GLint ok=0; shaderStatus(s,0x8B81,&ok); require(ok!=0,"compile production sky velocity test"); return s;
    };
    const GLuint vs=build(0x8B31,vertex),fs=build(0x8B30,fragment),program=createProgram();
    attach(program,vs); attach(program,fs); link(program); GLint ok=0; programStatus(program,0x8B82,&ok);
    require(ok!=0,"link sky velocity test"); use(program);
    scalarFloat(location(program,"probeGain"),.25f);
    GLuint depth=0; glGenTextures(1,&depth); glBindTexture(GL_TEXTURE_2D,depth);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    scalar(location(program,"depthMap"),0);
    glViewport(0,0,64,64); glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_SCISSOR_TEST); glDisable(GL_CULL_FACE);
    unsigned probes=0;
    for(int axis : {0,1,2}) for(float angle : {0.f,.3f,-.3f}) for(float d : {1.f,.5f}) {
        const float c=std::cos(angle),s=std::sin(angle);
        // Analytic unit-focal projection of directions (x,y,-1): roll,
        // yaw and pitch. Nonconstant W exercises the perspective divide.
        const float roll[]={c,s,0,0,-s,c,0,0,0,0,1,0,0,0,0,1};
        const float yaw[]={c,0,0,s,0,1,0,0,0,0,1,0,-s,0,0,c};
        const float pitch[]={1,0,0,0,0,c,0,-s,0,0,1,0,0,s,0,c};
        const float* sky=axis==0 ? roll : axis==1 ? yaw : pitch;
        const float scene[]={1,0,0,0,0,1,0,0,0,0,1,0,.4f,-.2f,0,1};
        matrix(location(program,"sky_clip_to_prev_clip"),1,GL_FALSE,sky);
        matrix(location(program,"clip_to_prev_clip"),1,GL_FALSE,scene);
        const float pixel[]={d,0,0,1}; glTexImage2D(GL_TEXTURE_2D,0,0x8814,1,1,0,GL_RGBA,GL_FLOAT,pixel);
        glBegin(GL_TRIANGLES); glVertex2f(-1,-1); glVertex2f(3,-1); glVertex2f(-1,3); glEnd();
        for(int x : {8,31,54}) for(int y : {10,35,53}) {
            float actual[4]; glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,actual);
            const float nx=2.f*(x+.5f)/64.f-1.f,ny=2.f*(y+.5f)/64.f-1.f;
            const float px=axis==0 ? c*nx-s*ny : axis==1 ? (c*nx-s)/(s*nx+c) : nx/(c-s*ny);
            const float py=axis==0 ? s*nx+c*ny : axis==1 ? ny/(s*nx+c) : (c*ny+s)/(c-s*ny);
            const float vx=d==1 ? (nx-px)*.5f : -.2f;
            const float vy=d==1 ? (ny-py)*.5f : .1f;
            require(std::fabs(actual[0]-(.5f+.25f*vx))<.006f && std::fabs(actual[1]-(.5f+.25f*vy))<.006f,
                "sky rotation vs scene translation matches independent pixel reference");
            ++probes;
        }
    }
    // Amplify fractional-pixel errors so the UNORM test target can distinguish
    // double compensation from correct cancellation at realistic jitter sizes.
    scalarFloat(location(program,"probeGain"),32.f);
    for(float sign : {-1.f,1.f}) for(float movement : {0.f,.125f,-.125f}) for(float d : {1.f,.5f})
    {
        const float cx=sign*.25f/64.f,cy=-sign*.375f/64.f;
        const float px=-sign*.375f/64.f,py=sign*.125f/64.f;
        const float dx=movement/64.f,dy=-movement/64.f;
        const float transform[]={1,0,0,0,0,1,0,0,0,0,1,0,2*(px-cx+dx),2*(py-cy+dy),0,1};
        matrix(location(program,"clip_to_prev_clip"),1,GL_FALSE,transform);
        matrix(location(program,"sky_clip_to_prev_clip"),1,GL_FALSE,transform);
        vector2(location(program,"current_jitter"),cx,cy);
        vector2(location(program,"prev_jitter"),px,py);
        const float pixel[]={d,0,0,1}; glTexImage2D(GL_TEXTURE_2D,0,0x8814,1,1,0,GL_RGBA,GL_FLOAT,pixel);
        glBegin(GL_TRIANGLES); glVertex2f(-1,-1); glVertex2f(3,-1); glVertex2f(-1,3); glEnd();
        for(int x : {8,31,54}) for(int y : {10,35,53})
        {
            float actual[4]; glReadPixels(x,y,1,1,GL_RGBA,GL_FLOAT,actual);
            require(std::fabs(actual[0]-(.5f-32*dx))<.006f && std::fabs(actual[1]-(.5f-32*dy))<.006f,
                "fractional jitter cancels once while scene motion remains");
        }
    }
    std::cout<<"[PASS] Production velocity jitter: 108 amplified subpixel checks, static and moving, scene and sky"<<std::endl;
    use(0); glBindTexture(GL_TEXTURE_2D,0); glDeleteTextures(1,&depth);
    deleteProgram(program); deleteShader(vs); deleteShader(fs);
    std::cout<<"[PASS] Production sky velocity: roll/yaw/pitch, both signs, zero rotation, scene separation, "<<probes<<" pixels"<<std::endl;
}
