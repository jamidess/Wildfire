// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <iomanip>
#include "../firedodo_gl_water_term_replay.h"
#include "../firedodo_gl_sky_texture_capture.h"
#include "../firedodo_gl_water_normal_binding.h"
#include "../firedodo_gl_shader_depth_readback.h"
#include "../firedodo_gl_water_probe_capture.h"
#include "firedodo_water_explicit_fixture.h"

#pragma comment(lib,"opengl32.lib")
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"user32.lib")

static void require(bool value,const char* message)
{
    if(!value) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
template<class T> static T entry(const char* name)
{
    const auto address=wglGetProcAddress(name);
    require(address && address!=reinterpret_cast<PROC>(1) && address!=reinterpret_cast<PROC>(2) &&
        address!=reinterpret_cast<PROC>(3) && address!=reinterpret_cast<PROC>(-1),name);
    return reinterpret_cast<T>(address);
}
struct Api
{
#define FIREDODO_WATER_REPLAY_ENTRY(type,name) type name=entry<type>(#name);
    FIREDODO_WATER_REPLAY_GL(FIREDODO_WATER_REPLAY_ENTRY)
    FIREDODO_SHADER_DEPTH_EXTRA_GL(FIREDODO_WATER_REPLAY_ENTRY)
#undef FIREDODO_WATER_REPLAY_ENTRY
    PFNGLGETSHADERINFOLOGPROC glGetShaderInfoLog=entry<PFNGLGETSHADERINFOLOGPROC>("glGetShaderInfoLog");
    PFNGLGENSAMPLERSPROC glGenSamplers=entry<PFNGLGENSAMPLERSPROC>("glGenSamplers");
    PFNGLDELETESAMPLERSPROC glDeleteSamplers=entry<PFNGLDELETESAMPLERSPROC>("glDeleteSamplers");
    PFNGLENABLEVERTEXATTRIBARRAYPROC glEnableVertexAttribArray=entry<PFNGLENABLEVERTEXATTRIBARRAYPROC>("glEnableVertexAttribArray");
    PFNGLVERTEXATTRIBPOINTERPROC glVertexAttribPointer=entry<PFNGLVERTEXATTRIBPOINTERPROC>("glVertexAttribPointer");
    PFNGLGETTEXTUREIMAGEPROC glGetTextureImage=entry<PFNGLGETTEXTUREIMAGEPROC>("glGetTextureImage");
    PFNGLGETTEXTURESUBIMAGEPROC glGetTextureSubImage=entry<PFNGLGETTEXTURESUBIMAGEPROC>("glGetTextureSubImage");
    PFNGLTEXIMAGE3DPROC glTexImage3D=entry<PFNGLTEXIMAGE3DPROC>("glTexImage3D");
    PFNGLGETTEXTUREPARAMETERIVPROC glGetTextureParameteriv=entry<PFNGLGETTEXTUREPARAMETERIVPROC>("glGetTextureParameteriv");
    PFNGLGETTEXTUREPARAMETERFVPROC glGetTextureParameterfv=entry<PFNGLGETTEXTUREPARAMETERFVPROC>("glGetTextureParameterfv");
    PFNGLGETTEXTURELEVELPARAMETERIVPROC glGetTextureLevelParameteriv=entry<PFNGLGETTEXTURELEVELPARAMETERIVPROC>("glGetTextureLevelParameteriv");
    void glGetIntegerv(GLenum name,GLint* value) { ::glGetIntegerv(name,value); }
    GLenum glGetError() { return ::glGetError(); }
    GLuint shader(GLenum type,const std::string& source)
    {
        const GLuint id=glCreateShader(type); const char* text=source.c_str();
        glShaderSource(id,1,&text,nullptr); glCompileShader(id);
        GLint ok=0; glGetShaderiv(id,GL_COMPILE_STATUS,&ok);
        if(!ok) { char log[4096]={}; glGetShaderInfoLog(id,sizeof(log),nullptr,log); std::cerr<<log; }
        require(ok!=0,"compile actual water main/providers"); return id;
    }
};
struct Context
{
    HWND window=nullptr; HDC dc=nullptr; HGLRC context=nullptr;
    Context()
    {
        WNDCLASSW wc={}; wc.style=CS_OWNDC; wc.lpfnWndProc=DefWindowProcW;
        wc.hInstance=GetModuleHandleW(nullptr); wc.lpszClassName=L"FiredodoWaterTermsTest";
        require(RegisterClassW(&wc)!=0,"register hidden GL test");
        window=CreateWindowW(wc.lpszClassName,L"",WS_POPUP,0,0,32,32,nullptr,nullptr,wc.hInstance,nullptr);
        require(window!=nullptr,"create hidden GL test"); dc=GetDC(window);
        PIXELFORMATDESCRIPTOR pf={}; pf.nSize=sizeof(pf); pf.nVersion=1;
        pf.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL; pf.iPixelType=PFD_TYPE_RGBA; pf.cColorBits=32;
        const int format=ChoosePixelFormat(dc,&pf);
        require(format && SetPixelFormat(dc,format,&pf),"GL test pixel format");
        context=wglCreateContext(dc); require(context && wglMakeCurrent(dc,context),"GL test context");
    }
    ~Context()
    {
        wglMakeCurrent(nullptr,nullptr); wglDeleteContext(context); ReleaseDC(window,dc); DestroyWindow(window);
        UnregisterClassW(L"FiredodoWaterTermsTest",GetModuleHandleW(nullptr));
    }
};

static void testShadowProvider(Api& api)
{
    using namespace firedodo_native;
    std::ifstream file("indra/newview/app_settings/shaders/class1/deferred/shadowUtil.glsl");
    require(file.good(),"load actual directional shadow provider");
    const std::string source((std::istreambuf_iterator<char>(file)),{});
    std::string instrumented;
    require(waterShadowProvider(source,instrumented) && source.find("firedodoWaterShadow")==std::string::npos,
        "strict provider clone leaves production source untouched");
    std::string rejected;
    require(!waterShadowProvider(instrumented,rejected) && rejected.empty() &&
        !waterShadowProvider(source+source,rejected) && rejected.empty(),"shadow provider rejects repeated instrumentation and duplicate anchors");
    auto changed=source; const auto anchor=changed.find("pcfShadow(shadowMap0, norm, lpos, 1.0, 1.0, pos_screen, light_dir)*w");
    require(anchor!=std::string::npos,"actual cascade anchor present");
    changed.erase(anchor,1);
    require(!waterShadowProvider(changed,rejected) && rejected.empty(),"shadow provider fails closed on changed cascade arithmetic");
    changed=source;
    const auto rotationAnchor=changed.find("mat2 disk_rot = mat2(cos(rot_angle), sin(rot_angle), -sin(rot_angle), cos(rot_angle));");
    require(rotationAnchor!=std::string::npos,"actual Poisson rotation anchor present"); changed.erase(rotationAnchor,1);
    require(!waterShadowProvider(changed,rejected) && rejected.empty(),"Poisson input transform rejects altered rotation source");
    const std::string vertex="#version 420 compatibility\nvoid main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(p*2-1,0,1);}";
    const std::string mainPrefix="#version 420 compatibility\nuniform vec3 receiver; uniform int testMode; out vec4 frag_color;\n"
        "float sampleDirectionalShadow(vec3 pos,vec3 norm,vec2 pos_screen);\n";
    std::array<GLuint,2> programs{};
    for(unsigned observed=0;observed<2;++observed) {
        programs[observed]=api.glCreateProgram();
        const std::string main=mainPrefix+(observed?"vec4 firedodoWaterShadowPlane(int plane); vec4 firedodoWaterShadowTap(int tap); vec4 firedodoWaterShadowInput(int plane);\n":"")+
            "void main(){float shadow=sampleDirectionalShadow(receiver,vec3(0,0,1),vec2(.4,.6));frag_color=vec4(shadow);"+
            (observed?"if(testMode>0 && testMode<6)frag_color=firedodoWaterShadowPlane(testMode-1); if(testMode>=6 && testMode<22)frag_color=firedodoWaterShadowTap(testMode-6); if(testMode>=22)frag_color=firedodoWaterShadowInput(testMode-22);":"")+"}";
        const std::string provider="#version 420 compatibility\n#define SUN_SHADOW 1\n"+(observed?instrumented:source)+
            "\nfloat getDepth(vec2 p){return 1;} vec4 getPositionWithDepth(vec2 p,float depth){return vec4(0,0,-1,1);}";
        for(const auto& stage:std::array<std::pair<GLenum,std::string>,3>{{
            {GL_VERTEX_SHADER,vertex},{GL_FRAGMENT_SHADER,main},{GL_FRAGMENT_SHADER,provider}}}) {
            const GLuint shader=api.shader(stage.first,stage.second); api.glAttachShader(programs[observed],shader); api.glDeleteShader(shader);
        }
        api.glBindFragDataLocation(programs[observed],0,"frag_color"); api.glLinkProgram(programs[observed]);
        GLint linked=0; api.glGetProgramiv(programs[observed],GL_LINK_STATUS,&linked);
        require(linked!=0,"actual original and instrumented shadow providers link independently");
    }
    GLuint textures[5]={}; glGenTextures(5,textures); GLuint framebuffer=0;
    api.glGenFramebuffers(1,&framebuffer); api.glBindFramebuffer(GL_FRAMEBUFFER,framebuffer);
    for(unsigned c=0;c<5;++c) {
        api.glActiveTexture(GL_TEXTURE0+c); glBindTexture(GL_TEXTURE_2D,textures[c]);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        if(c<4) {
            std::array<float,64> depth{};
            for(unsigned i=0;i<64;++i) depth[i]=((i+c)%5<2)?.4f:.6f;
            glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT32F,8,8,0,GL_DEPTH_COMPONENT,GL_FLOAT,depth.data());
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_MODE,GL_COMPARE_REF_TO_TEXTURE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_FUNC,GL_LEQUAL);
        } else {
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,8,8,0,GL_RGBA,GL_FLOAT,nullptr);
            api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,textures[c],0);
        }
    }
    glDrawBuffer(GL_COLOR_ATTACHMENT0); glReadBuffer(GL_COLOR_ATTACHMENT0);
    require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"shadow provider private test target");
    glViewport(0,0,8,8); glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST);
    const float matrix[16]={0,0,0,0,0,0,0,0,0,0,0,0,.43f,.57f,.5f,1};
    const float clips[4]={8,16,32,128},sun[3]={0,0,1},resolution[2]={8,8},penumbra=1;
    for(unsigned poisson=0;poisson<2;++poisson) for(unsigned contact=0;contact<2;++contact)
        for(float z:{-2.f,-7.f,-15.f,-30.f,-100.f,-200.f}) {
            WaterShadowPacket packet{}; WaterShadowTapPacket taps{}; WaterShadowInputPacket inputs{}; std::array<float,2> original{};
            for(unsigned observed=0;observed<2;++observed) {
                const GLuint program=programs[observed]; api.glUseProgram(program);
                const auto loc=[&](const char* name){return api.glGetUniformLocation(program,name);};
                const float receiver[3]={.2f,-.3f,z}; api.glUniform3fv(loc("receiver"),1,receiver);
                api.glUniform4fv(loc("shadow_clip"),1,clips); api.glUniform3fv(loc("sun_dir"),1,sun);
                api.glUniform2fv(loc("shadow_res"),1,resolution); api.glUniform2fv(loc("screen_res"),1,resolution);
                api.glUniform1i(loc("sun_up_factor"),1); api.glUniform1i(loc("rtx_replace_shadows"),poisson);
                api.glUniform1i(loc("rtx_contact_shadows"),contact); api.glUniform1fv(loc("rtx_shadow_penumbra"),1,&penumbra);
                for(unsigned c=0;c<4;++c) {
                    api.glUniformMatrix4fv(loc(("shadow_matrix["+std::to_string(c)+"]").c_str()),1,GL_FALSE,matrix);
                    api.glUniform1i(loc(("shadowMap"+std::to_string(c)).c_str()),c);
                }
                for(unsigned mode=0;mode<(observed?27u:1u);++mode) {
                    api.glUniform1i(loc("testMode"),mode); glDrawArrays(GL_TRIANGLES,0,3);
                    std::array<float,4> value{}; glReadPixels(3,4,1,1,GL_RGBA,GL_FLOAT,value.data());
                    if(mode==0) original[observed]=value[0]; else if(mode<6) packet[mode-1]=value;
                    else if(mode<22) taps[mode-6]=value; else inputs[mode-22]=value;
                }
            }
            require(glGetError()==GL_NO_ERROR && validWaterShadowPacket(packet) && original[0]==original[1] &&
                packet[4][3]==original[0] && packet[1][3]==float(poisson) && packet[0][2]==z,
                "actual GL provider stages preserve original shadow and branch across cascade/far/contact fixtures");
            if(poisson && packet[2][0]>0) {
                require(validWaterShadowTapPacket(taps),"sixteen actual Poisson coordinates and comparison values are finite");
                float mean=0; for(const auto& tap:taps) mean+=tap[3];
                require(std::abs(mean/16-packet[3][0])<1e-6f,"literal Poisson observations reconstruct actual first-cascade PCF");
                require(validWaterShadowInputPacket(inputs) && inputs[4][3]==original[0],"actual Poisson stage inputs and final factor publish");
                require(inputs[0][0]==.43f && inputs[0][1]==.57f && inputs[0][2]==.5f && inputs[0][3]==1 &&
                    inputs[1][0]==0 && inputs[1][1]==0 && inputs[1][2]==.5f,"independent zero-slope, constant-coordinate and reference-depth oracle");
                require(inputs[2][0]==.4f && inputs[2][1]==.6f && std::abs(inputs[2][2]-3.2f)<1e-6f &&
                    std::abs(inputs[2][3]-4.8f)<1e-6f,"actual screen UV and pixel-space rotation inputs");
                for(unsigned c=0;c<3;++c) require(inputs[4][c]==taps[0][c],"input-stage tap-zero equals independently exported actual sampler coordinates");
                WaterShadowTapInputs reconstructed{};
                require(makeWaterShadowRotationInputs(inputs,inputs,reconstructed),"actual GL baseline admits reconstructed rotation control");
                for(unsigned tap=0;tap<16;++tap) for(unsigned axis=0;axis<3;++axis)
                    require(std::abs(reconstructed[tap][axis]-taps[tap][axis])<=1e-7f,
                        "all reconstructed GL baseline coordinates agree with actually executed sixteen sampler taps");
            } else require(taps[0][3]==-1 && !validWaterShadowInputPacket(inputs),"unsupported cascade/legacy branches retain absent tap/input sentinel");
            const std::array<float,4> nearSplits{{-6,-12,-24,-96}},farSplits{{-10,-20,-40,-160}};
            std::array<float,4> weights{};
            if(z>-128) {
                if(z<nearSplits[2]) weights[3]=1-std::max(z-farSplits[2],0.f)/(nearSplits[2]-farSplits[2]);
                if(z<nearSplits[1] && z>farSplits[2]) weights[2]=1-std::max(z-farSplits[1],0.f)/(nearSplits[1]-farSplits[1])-std::max(nearSplits[2]-z,0.f)/(nearSplits[2]-farSplits[2]);
                if(z<nearSplits[0] && z>farSplits[1]) weights[1]=1-std::max(z-farSplits[0],0.f)/(nearSplits[0]-farSplits[0])-std::max(nearSplits[1]-z,0.f)/(nearSplits[1]-farSplits[1]);
                if(z>farSplits[0]) weights[0]=1-std::max(nearSplits[0]-z,0.f)/(nearSplits[0]-farSplits[0]);
            }
            float sum=0,total=0;
            for(unsigned c=0;c<4;++c) {
                require(std::abs(packet[2][c]-weights[c])<1e-6f,"actual provider cascade weights match independent CPU oracle");
                if(packet[3][c]>=0) sum+=weights[c]*packet[3][c]; total+=weights[c];
            }
            if(z<nearSplits[2] && z>-128) sum+=std::max((z+32)/(32-128)*2-1,0.f);
            const float expected=total>0?sum/total:1;
            require(std::abs(packet[4][2]-expected)<1e-6f && packet[4][2]==packet[4][3],
                "independent weighted PCF plus far fade reconstructs pre-contact result; clear-depth contact is neutral");
        }
    api.glUseProgram(0); api.glBindFramebuffer(GL_FRAMEBUFFER,0); api.glDeleteFramebuffers(1,&framebuffer);
    glDeleteTextures(5,textures); for(GLuint program:programs) api.glDeleteProgram(program); api.glActiveTexture(GL_TEXTURE0);
}

static void testProductionWaterVertexFeedback(Api& api)
{
    using namespace firedodo_native;
    std::ifstream file("indra/newview/app_settings/shaders/class1/environment/waterV.glsl");
    require(file.good(),"load actual production water vertex shader");
    const std::string source((std::istreambuf_iterator<char>(file)),{});
    const GLuint program=api.glCreateProgram();
    const GLuint shader=api.shader(GL_VERTEX_SHADER,"#version 420 compatibility\n"+source+
        "\nvoid calcAtmospherics(vec3 p) {}\n");
    api.glAttachShader(program,shader); api.glDeleteShader(shader);
    api.glBindAttribLocation(program,7,"position");
    const char* names[4]={"gl_Position","refCoord","littleWave","view"};
    api.glTransformFeedbackVaryings(program,4,names,GL_INTERLEAVED_ATTRIBS); api.glLinkProgram(program);
    GLint linked=0; api.glGetProgramiv(program,GL_LINK_STATUS,&linked);
    require(linked!=0,"actual water vertex program links feedback layout"); api.glUseProgram(program);
    const auto loc=[&](const char* name){return api.glGetUniformLocation(program,name);};
    const float matrix[16]={1,0,0,.3f,0,1,0,.1f,0,0,1,0,0,0,.25f,1};
    const float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    const float eye[3]={.25f,-.25f,4},waterHeight=20,time=.5f,direction[2]={.1f,.2f};
    api.glUniformMatrix4fv(loc("modelview_projection_matrix"),1,GL_FALSE,matrix);
    if(loc("modelview_matrix")>=0) api.glUniformMatrix4fv(loc("modelview_matrix"),1,GL_FALSE,identity);
    api.glUniform3fv(loc("eyeVec"),1,eye); api.glUniform1fv(loc("waterHeight"),1,&waterHeight);
    api.glUniform1fv(loc("time"),1,&time); api.glUniform2fv(loc("waveDir1"),1,direction);
    const float direction2[2]={-.2f,.3f}; api.glUniform2fv(loc("waveDir2"),1,direction2);
    const float positions[9]={-.5f,-.5f,0,.5f,-.5f,0,-.5f,.5f,0};
    GLuint vao=0,buffers[2]={},feedback=0;
    api.glGenVertexArrays(1,&vao); api.glBindVertexArray(vao); api.glGenBuffers(2,buffers);
    api.glBindBuffer(GL_ARRAY_BUFFER,buffers[0]); api.glBufferData(GL_ARRAY_BUFFER,sizeof(positions),positions,GL_STATIC_DRAW);
    api.glEnableVertexAttribArray(7); api.glVertexAttribPointer(7,3,GL_FLOAT,GL_FALSE,0,nullptr);
    api.glGenTransformFeedbacks(1,&feedback); api.glBindTransformFeedback(GL_TRANSFORM_FEEDBACK,feedback);
    api.glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,buffers[1]);
    std::vector<WaterVertexObservation> values(3);
    api.glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER,values.size()*sizeof(WaterVertexObservation),nullptr,GL_STREAM_READ);
    api.glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER,0,buffers[1]); glEnable(GL_RASTERIZER_DISCARD);
    api.glBeginTransformFeedback(GL_TRIANGLES); glDrawArrays(GL_TRIANGLES,0,3); api.glEndTransformFeedback();
    api.glGetBufferSubData(GL_TRANSFORM_FEEDBACK_BUFFER,0,values.size()*sizeof(WaterVertexObservation),values.data());
    require(validWaterVertexObservations(values),"actual water vertex feedback is finite and complete");
    for(unsigned i=0;i<3;++i) {
        const double x=positions[i*3],y=positions[i*3+1];
        require(values[i].clip[0]==x && values[i].clip[1]==y && values[i].clip[2]==.25f &&
            std::abs(values[i].clip[3]-(1+double(matrix[3])*x+double(matrix[7])*y))<1e-6 &&
            values[i].reference[0]==values[i].clip[0] && values[i].reference[1]==values[i].clip[1] &&
            values[i].reference[2]==values[i].clip[2]+.2f,"actual GL water clip/ref varying-w independent vertex oracle");
        const double waveX=x+(std::cos(x*.08)+std::sin(y*.02))*6;
        const std::array<double,6> expected{{waveX*.04+direction[0]*time*.055,y*.04+direction[1]*time*.055,
            waveX*.45+direction2[0]*time*.13,y*.9+direction2[1]*time*.13,
            waveX*.1+direction[0]*time*.1,y*.2+direction[1]*time*.1}};
        const auto waves=waterVertexWaveCoordinates(values[i]);
        for(unsigned c=0;c<6;++c) require(std::abs(waves[c]-expected[c])<.000002,
            "actual production vertex exports all three wave UVs with independent phase/direction/transcendental oracle");
    }
    std::string linearSource;
    require(waterInterpolationVertex(source,linearSource),"actual waterV private linear varying transform admitted");
    const GLuint linearProgram=api.glCreateProgram();
    const GLuint linearShader=api.shader(GL_VERTEX_SHADER,"#version 420 compatibility\n"+linearSource+
        "\nvoid calcAtmospherics(vec3 p) {}\n");
    api.glAttachShader(linearProgram,linearShader); api.glDeleteShader(linearShader);
    api.glBindAttribLocation(linearProgram,7,"position");
    const char* linearNames[2]={"firedodoWaveLinear0","firedodoWaveLinear1"};
    api.glTransformFeedbackVaryings(linearProgram,2,linearNames,GL_INTERLEAVED_ATTRIBS); api.glLinkProgram(linearProgram);
    api.glGetProgramiv(linearProgram,GL_LINK_STATUS,&linked); require(linked!=0,"actual waterV linear companion links");
    api.glUseProgram(linearProgram);
    const auto linearLoc=[&](const char* name){return api.glGetUniformLocation(linearProgram,name);};
    api.glUniformMatrix4fv(linearLoc("modelview_projection_matrix"),1,GL_FALSE,matrix);
    api.glUniformMatrix4fv(linearLoc("modelview_matrix"),1,GL_FALSE,identity);
    api.glUniform3fv(linearLoc("eyeVec"),1,eye); api.glUniform1fv(linearLoc("waterHeight"),1,&waterHeight);
    api.glUniform1fv(linearLoc("time"),1,&time); api.glUniform2fv(linearLoc("waveDir1"),1,direction);
    api.glUniform2fv(linearLoc("waveDir2"),1,direction2);
    std::array<std::array<float,8>,3> linearVertices{};
    api.glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER,sizeof(linearVertices),nullptr,GL_STREAM_READ);
    api.glBeginTransformFeedback(GL_TRIANGLES); glDrawArrays(GL_TRIANGLES,0,3); api.glEndTransformFeedback();
    api.glGetBufferSubData(GL_TRANSFORM_FEEDBACK_BUFFER,0,sizeof(linearVertices),linearVertices.data());
    for(unsigned v=0;v<3;++v) {
        const double x=positions[v*3],y=positions[v*3+1],w=1+double(matrix[3])*x+double(matrix[7])*y;
        const double waveX=x+(std::cos(x*.08)+std::sin(y*.02))*6;
        const std::array<double,8> expected={
            (waveX*.04+direction[0]*time*.055)/w,(y*.04+direction[1]*time*.055)/w,
            (waveX*.45+direction2[0]*time*.13)/w,(y*.9+direction2[1]*time*.13)/w,
            (waveX*.1+direction[0]*time*.1)/w,(y*.2+direction[1]*time*.1)/w,1/w,0};
        for(unsigned c=0;c<8;++c) require(std::isfinite(linearVertices[v][c]) &&
            std::abs(double(linearVertices[v][c])-expected[c])<.000003,
            "actual waterV GPU numerator/denominator vertices match independent wave/phase/clip-W oracle");
    }
    api.glUseProgram(0); api.glDeleteProgram(linearProgram);
    glDisable(GL_RASTERIZER_DISCARD); api.glBindTransformFeedback(GL_TRANSFORM_FEEDBACK,0);
    api.glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,0); api.glDeleteTransformFeedbacks(1,&feedback);
    api.glBindBuffer(GL_ARRAY_BUFFER,0); api.glDeleteBuffers(2,buffers); api.glBindVertexArray(0); api.glDeleteVertexArrays(1,&vao);
    api.glUseProgram(0); api.glDeleteProgram(program);
    require(glGetError()==GL_NO_ERROR,"production vertex fixture cleanup");
    std::cout<<"[PASS] Actual waterV.glsl feedback: unchanged clip/reference, all three wave UVs, independent phase/direction/transcendental oracle and emitted layout"<<std::endl;
}

static void testReflectionProvider(Api& api)
{
    using namespace firedodo_native;
    std::ifstream file("indra/newview/app_settings/shaders/class3/deferred/reflectionProbeF.glsl");
    require(file.good(),"load actual reflection provider");
    const std::string source((std::istreambuf_iterator<char>(file)),{});
    std::string changed,rejected;
    require(waterReflectionProvider(source,changed) && !waterReflectionProvider(changed,rejected) && rejected.empty(),
        "reflection transform rejects reinstrumentation transactionally");
    require(!waterReflectionProvider(source+source,rejected) && rejected.empty(),"ambiguous reflection provider rejects");
    const auto start=source.find("vec3 sampleProbes(vec3 pos, vec3 dir, float lod)"),end=source.find("vec3 sampleProbeAmbient",start);
    const auto changedStart=changed.find("vec4 firedodoWaterReflection[14];"),changedEnd=changed.find("vec3 sampleProbeAmbient",changedStart);
    const std::string prefix="#version 420 compatibility\nuniform int probeInfluences; uniform bool sample_automatic;\n"
        "int probeIndex[34]; ivec4 refIndex[256]; vec4 refSphere[256];\n"
        "vec3 tapRefMap(vec3 pos,vec3 dir,out float w,out float dw,float lod,vec3 center,int i)"
        "{ w=float(i+1); dw=float(i)*.25; return vec3(float(i)*.1+.2,.3,.4); }\n";
    std::array<GLuint,2> programs{};
    for(unsigned diagnostic=0;diagnostic<2;++diagnostic) {
        programs[diagnostic]=api.glCreateProgram();
        const std::string provider=prefix+(diagnostic?changed.substr(changedStart,changedEnd-changedStart):source.substr(start,end-start))+
            (diagnostic?"vec4 firedodoWaterReflectionPlane(int p){return firedodoWaterReflection[p];}\n":"");
        const std::string main="#version 420 compatibility\nuniform int probeInfluences,testMode; out vec4 frag_color;\n"
            "int probeIndex[34]; ivec4 refIndex[256]; vec4 refSphere[256];\n"
            "vec3 sampleProbes(vec3 p,vec3 d,float lod);\n"+
            std::string(diagnostic?"vec4 firedodoWaterReflectionPlane(int p);\n":"")+
            "void main(){for(int i=0;i<34;++i)probeIndex[i]=i<2?0:i;"
            "for(int i=0;i<256;++i){refIndex[i]=ivec4(0,0,0,i<2?0:1);refSphere[i]=vec4(0);}"
            "frag_color=vec4(sampleProbes(vec3(1,2,-3),vec3(.2,.3,.4),2.5),1);"+
            (diagnostic?"if(testMode>0)frag_color=firedodoWaterReflectionPlane(testMode-1);":"")+"}";
        for(const auto& stage:std::array<std::pair<GLenum,std::string>,3>{{
            {GL_VERTEX_SHADER,"#version 420 compatibility\nvoid main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(p*2-1,0,1);}"},
            {GL_FRAGMENT_SHADER,main},{GL_FRAGMENT_SHADER,provider}}}) {
            const GLuint shader=api.shader(stage.first,stage.second); api.glAttachShader(programs[diagnostic],shader); api.glDeleteShader(shader);
        }
        api.glBindFragDataLocation(programs[diagnostic],0,"frag_color"); api.glLinkProgram(programs[diagnostic]);
        GLint linked=0; api.glGetProgramiv(programs[diagnostic],GL_LINK_STATUS,&linked);
        require(linked!=0,"original and instrumented actual reflection aggregate link");
    }
    GLuint texture=0,framebuffer=0; glGenTextures(1,&texture); glBindTexture(GL_TEXTURE_2D,texture);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,8,8,0,GL_RGBA,GL_FLOAT,nullptr);
    api.glGenFramebuffers(1,&framebuffer); api.glBindFramebuffer(GL_FRAMEBUFFER,framebuffer);
    api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture,0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0); glReadBuffer(GL_COLOR_ATTACHMENT0);
    require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"reflection private target");
    glViewport(0,0,8,8); glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST);
    for(int count:{1,3,34}) {
        std::array<float,4> baseline{}; WaterReflectionObservation observed;
        for(unsigned variant=0;variant<2;++variant) {
            api.glUseProgram(programs[variant]);
            api.glUniform1i(api.glGetUniformLocation(programs[variant],"probeInfluences"),count);
            api.glUniform1i(api.glGetUniformLocation(programs[variant],"sample_automatic"),1);
            for(unsigned pass=0;pass<(variant?15u:1u);++pass) {
                // Plane four is water-main weighted output, not provider data.
                if(pass==5) { observed.packet[4]={0,0,0,1}; continue; }
                api.glUniform1i(api.glGetUniformLocation(programs[variant],"testMode"),pass);
                glDrawArrays(GL_TRIANGLES,0,3);
                glReadPixels(3,3,1,1,GL_RGBA,GL_FLOAT,!variant?baseline.data():
                    pass?observed.packet[pass-1].data():observed.color.data());
            }
        }
        observed.complete=true;
        require(observed.valid() && observed.color==baseline && observed.packet[0]==std::array<float,4>{1,2,-3,2.5f} &&
            observed.packet[1]==std::array<float,4>{.2f,.3f,.4f,float(count)},"reflection exact color/input aggregate gate");
        for(unsigned slot=0;slot<unsigned(count);++slot)
            require(observed.packet[5+slot/4][slot%4]==float(slot<2?0:slot),"ordered reflection list preserves duplicate void and all 34 slots");
        auto invalid=observed; invalid.packet[5][0]=.5f;
        require(!invalid.valid(),"fractional selection ID rejects");
        invalid=observed; invalid.packet[1][3]=35;
        require(!invalid.valid(),"reflection count above bound rejects");
    }
    api.glUseProgram(0); api.glBindFramebuffer(GL_FRAMEBUFFER,0);
    api.glDeleteFramebuffers(1,&framebuffer); glDeleteTextures(1,&texture);
    for(GLuint program:programs) api.glDeleteProgram(program);
    require(glGetError()==GL_NO_ERROR,"reflection provider cleanup");
    std::cout<<"[PASS] Actual reflection provider aggregate: exact color, position/LOD/direction, duplicate ordered IDs through slot 34, strict validation"<<std::endl;
}

#include "firedodo_water_literal_interpolation_test.h"
#include "firedodo_water_shared_depth_gpu_test.h"
#include "firedodo_water_depth_boundary_gpu_test.h"

int main()
{
    using namespace firedodo_native;
    Context context; Api api;
    testWaterDepthBoundary(api);
#ifdef FIREDODO_WATER_DEPTH_BOUNDARY_FOCUSED_TEST
    return 0; // Private tagged fixture only; never starts or modifies the viewer.
#endif
#ifndef FIREDODO_WATER_GL_OWNERSHIP_FOCUSED_TEST
    firedodo_literal_test::run(api);
#ifdef FIREDODO_WATER_LOD_TRIANGLE_FOCUSED_TEST
    return 0; // Isolated captured triangle; no viewer or unrelated source tests.
#endif
    testProductionWaterVertexFeedback(api);
    testShadowProvider(api);
    testReflectionProvider(api);
    {
        GLuint cube=0; glGenTextures(1,&cube); glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,cube);
        const std::vector<float> data(24,.25f);
        api.glTexImage3D(GL_TEXTURE_CUBE_MAP_ARRAY,0,GL_RGBA32F,1,1,6,0,GL_RGBA,GL_FLOAT,data.data());
        glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MAX_LEVEL,0);
        glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        for(GLenum axis:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_WRAP_R})
            glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,axis,GL_CLAMP_TO_EDGE);
        require(glGetError()==GL_NO_ERROR,"radiance provenance fixture initialization");
        WaterProbeSnapshot snapshot; std::string diagnostic; GLCaptureErrors clean(true);
        require(captureWaterDefaultRadiance(api,cube,1,1,1,1,snapshot,&diagnostic,&clean)==WaterProbeCheck::Ready &&
            !clean.failed() && snapshot.ready() && snapshot.mips()[0].rgba==data,"traced clean default radiance unchanged");
        GLint ignored=0; glGetIntegerv(0xffffffffu,&ignored); GLCaptureErrors pending(true);
        require(captureWaterDefaultRadiance(api,cube,1,1,1,1,snapshot,&diagnostic,&pending)==WaterProbeCheck::Unsupported &&
            !snapshot.ready() && pending.first()==GL_INVALID_ENUM && pending.operation()=="entry-pending" &&
            diagnostic.find("reason=upstream-gl-error")!=std::string::npos,"pre-existing GL error is not blamed on texture parameter");
        struct FaultyParameter {
            PFNGLGETTEXTUREPARAMETERIVPROC entryPoint=nullptr;
            explicit operator bool() const { return entryPoint!=nullptr; }
            void operator()(GLuint texture,GLenum name,GLint* value) const {
                entryPoint(texture,name==GL_TEXTURE_WRAP_T?0xffffffffu:name,value);
            }
        };
        struct FaultyApi {
            PFNGLGETTEXTURESUBIMAGEPROC glGetTextureSubImage=nullptr;
            FaultyParameter glGetTextureParameteriv;
            PFNGLGETTEXTURELEVELPARAMETERIVPROC glGetTextureLevelParameteriv=nullptr;
            PFNGLBINDBUFFERPROC glBindBuffer=nullptr;
        } faulty{api.glGetTextureSubImage,{api.glGetTextureParameteriv},api.glGetTextureLevelParameteriv,api.glBindBuffer};
        GLCaptureErrors query(true);
        require(captureWaterDefaultRadiance(faulty,cube,1,1,1,1,snapshot,&diagnostic,&query)==WaterProbeCheck::Unsupported &&
            !snapshot.ready() && query.first()==GL_INVALID_ENUM &&
            query.operation()=="glGetTextureParameteriv/GL_TEXTURE_WRAP_T" &&
            diagnostic.find("reason=parameter-gl-error")!=std::string::npos,"injected parameter error attributed to exact query and rejects");
        require(captureWaterDefaultRadiance(api,cube,1,1,1,1,snapshot,&diagnostic,&query)==WaterProbeCheck::Unsupported &&
            !snapshot.ready(),"later clean capture cannot clear the trace latch");
        GLCaptureErrors recovered(true);
        require(captureWaterDefaultRadiance(api,cube,1,1,1,1,snapshot,&diagnostic,&recovered)==WaterProbeCheck::Ready &&
            snapshot.mips()[0].rgba==data,"fresh independent clean capture still accepted");
        glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,0); glDeleteTextures(1,&cube);
        require(glGetError()==GL_NO_ERROR,"provenance fixture cleanup");
        std::cout<<"[PASS] Actual GL radiance error provenance: pending versus exact parameter query, persistent rejection, unchanged clean capture"<<std::endl;
    }
#endif
    std::ifstream file("indra/newview/app_settings/shaders/class3/environment/waterF.glsl");
    require(file.good(),"load actual production water shader");
    const std::string mainSource((std::istreambuf_iterator<char>(file)),{});
    const std::string vertex=R"GLSL(#version 420 compatibility
in vec3 position;
uniform mat4 testMatrix;
out vec4 refCoord, littleWave, view;
out vec3 vary_position, vary_normal, vary_tangent, vary_light_dir;
void main() {
    gl_Position=testMatrix*vec4(position,1);
    vary_position=vec3(position.xy*2,-2);
    refCoord=vec4(position.xy,1,.2+position.x*.13);
    littleWave=vec4(.2,.3,.4,.5)+vec4(position.xy*vec2(.26,.22),position.xy*vec2(.39,.33));
    view=vec4(vary_position,.3+position.y*.11); vary_normal=vec3(0,0,1);
    vary_tangent=vec3(1,0,0); vary_light_dir=vec3(0,0,1);
})GLSL";
    std::ifstream reflectionFile("indra/newview/app_settings/shaders/class3/deferred/reflectionProbeF.glsl");
    require(reflectionFile.good(),"load actual aggregate for full water clone integration");
    const std::string reflectionSource((std::istreambuf_iterator<char>(reflectionFile)),{});
    const auto reflectionStart=reflectionSource.find("vec3 sampleProbes(vec3 pos, vec3 dir, float lod)"),
        reflectionEnd=reflectionSource.find("vec3 sampleProbeAmbient",reflectionStart);
    require(reflectionStart!=std::string::npos && reflectionEnd!=std::string::npos,"actual reflection aggregate anchors");
    const std::string providers=R"GLSL(#version 420 compatibility
layout(std140) uniform ReflectionProbes { vec4 testProbe[2]; };
uniform vec3 termTint[2]; uniform ivec2 knobs; uniform bool testFlag;
uniform float testShadow;
uniform mat4 inv_proj;
float sampleDirectionalShadow(vec3 p,vec3 n,vec2 uv) { return testShadow; }
void mirrorClip(vec3 p) {}
vec3 srgb_to_linear(vec3 c) { return c*c; }
void calcAtmosphericVarsLinear(vec3 p,vec3 n,vec3 l,out vec3 sun,out vec3 amb,out vec3 add,out vec3 atten)
{ sun=testProbe[0].rgb; amb=vec3(.1); add=vec3(0); atten=testProbe[1].rgb; }
vec3 getPositionWithNDC(vec3 ndc) {
    vec4 pos = inv_proj * vec4(ndc, 1.0);
    return pos.xyz / pos.w;
}
void calcDiffuseSpecular(vec3 b,float m,inout vec3 d,inout vec3 s) { d=vec3(0); s=b; }
void pbrPunctual(vec3 d,vec3 s,float r,float m,vec3 n,vec3 v,vec3 l,out float nl,out vec3 diff,out vec3 spec)
{ nl=.8; diff=vec3(0); spec=termTint[testFlag?1:0]*float(knobs.x)*(1+r); }
int probeInfluences=2; bool sample_automatic=true;
int probeIndex[34]; ivec4 refIndex[256]; vec4 refSphere[256]; vec3 testReflectionRadiance;
vec3 sampleProbes(vec3 p,vec3 d,float lod);
vec3 tapRefMap(vec3 pos,vec3 dir,out float w,out float dw,float lod,vec3 center,int i)
{ w=1; dw=0; return testReflectionRadiance; }
void sampleReflectionProbesWater(inout vec3 amb,inout vec3 gloss,vec2 tc,vec3 p,vec3 n,float g,vec3 a)
{ amb=a; testReflectionRadiance=vec3(.1,.2,.3)+tc.x*.03+testProbe[0].rgb*.01;
  probeIndex[0]=0; probeIndex[1]=0; refIndex[0]=ivec4(0); refSphere[0]=vec4(0);
  gloss=sampleProbes(p,normalize(reflect(p,n)),(1-g)*6); }
)GLSL"+reflectionSource.substr(reflectionStart,reflectionEnd-reflectionStart)+
        "\nvec3 sampleProbeAmbient(vec3 p,vec3 d,vec3 a){return a;}\n";
    {
        std::string bodyProvider,bodyMain,rejected;
        require(waterBodyProjectionProvider(providers,bodyProvider) && bodyProvider.substr(0,providers.size())==providers,
            "body dispatcher appends only; entire original provider source untouched");
        require(waterTermReplayFragment("#define TRANSPARENT_WATER 1\n"+mainSource,bodyMain,
            false,false,false,false,false,false,true),"body-only main source transform");
        const auto countText=[](const std::string& source,const std::string& token){
            unsigned count=0;for(auto pos=source.find(token);pos!=std::string::npos;pos=source.find(token,pos+token.size()))++count;
            return count;};
        require(countText(bodyMain,"firedodoWaterBodyPositionWithNDC(")==3 &&
            bodyMain.find("vec3 refPos = firedodoWaterBodyPositionWithNDC(vec3(distort*2.0-vec2(1.0), depth*2.0-1.0));")!=std::string::npos &&
            bodyMain.find("refPos = firedodoWaterBodyPositionWithNDC(vec3(distort2 * 2.0 - vec2(1.0), depth * 2.0 - 1.0));")!=std::string::npos &&
            bodyMain.find("vec2 distort = (refCoord.xy/refCoord.z) * 0.5 + 0.5;")!=std::string::npos &&
            bodyProvider.find("if (firedodoWaterTermMode < 27 || firedodoWaterTermMode > 29) return getPositionWithNDC(ndc);")!=std::string::npos,
            "only two body calls dispatched; original inputs and coordinate math unchanged, color/packet path forwards original");
        require(!waterBodyProjectionProvider(bodyProvider,rejected) && rejected.empty(),"already instrumented provider rejected transactionally");
        require(!waterBodyProjectionProvider(providers+providers,rejected) && rejected.empty(),"ambiguous helper rejected");
        std::ifstream actualProviderFile("indra/newview/app_settings/shaders/class1/deferred/deferredUtil.glsl");
        const std::string actualProvider((std::istreambuf_iterator<char>(actualProviderFile)),{});
        require(actualProviderFile.good() || actualProviderFile.eof(),"load actual original reconstruction provider");
        require(!actualProvider.empty() && waterBodyProjectionProvider(actualProvider,bodyProvider) &&
            bodyProvider.substr(0,actualProvider.size())==actualProvider,"actual deferredUtil original source unchanged by dispatcher");
        std::string baseMain;require(waterTermReplayFragment("#define TRANSPARENT_WATER 1\n"+mainSource,baseMain),"base source for isolation");
        std::string unconditional;
        require(waterUnconditionalBodyProjectionProvider(actualProvider,unconditional) &&
            unconditional.substr(0,actualProvider.size())==actualProvider,"v15 full original provider prefix preserved");
        const std::string appended=unconditional.substr(actualProvider.size());
        require(appended.find("firedodoWaterTermMode")==std::string::npos && appended.find("if (")==std::string::npos &&
            countText(appended,"vec4 pos = inv_proj * vec4(ndc, 1.0);")==1 &&
            countText(appended,"return pos.xyz / pos.w;")==1 &&
            countText(appended,"firedodoWaterObservedNdc = ndc; firedodoWaterObservedZW = pos.zw;")==1,
            "v15 copied multiply/divide with unconditional observation, no mode predicate or declaration");
        const std::string originalSignature="vec3 getPositionWithNDC(vec3 ndc)";
        const auto originalStart=actualProvider.find(originalSignature),originalEnd=actualProvider.find('}',originalStart);
        std::string expectedBody=actualProvider.substr(originalStart,originalEnd-originalStart+1);
        const auto originalMultiply=expectedBody.find("vec4 pos = inv_proj * vec4(ndc, 1.0);");
        expectedBody.insert(originalMultiply+std::string("vec4 pos = inv_proj * vec4(ndc, 1.0);").size(),
            "\n    firedodoWaterObservedNdc = ndc; firedodoWaterObservedZW = pos.zw;\n");
        expectedBody.replace(0,originalSignature.size(),"vec3 firedodoWaterBodyPositionWithNDC(vec3 ndc)");
        const auto observedStart=appended.find("vec3 firedodoWaterBodyPositionWithNDC(vec3 ndc)"),observedEnd=appended.find('}',observedStart);
        require(appended.substr(observedStart,observedEnd-observedStart+1)==expectedBody,
            "v15 helper bytes differ only by name and exact observation writes, original arithmetic unchanged");
        for(const auto& invalid:std::array<std::string,8>{"",actualProvider+actualProvider,unconditional,
            "vec3 getPositionWithNDC(vec3 ndc) { return ndc; }",actualProvider+"\nvec3 firedodoWaterCollision;",
            "vec3 getPositionWithNDC(vec3 ndc) { vec4 pos = inv_proj * vec4(ndc, 1.0); return ndc; }",
            "vec3 getPositionWithNDC(vec3 ndc) { vec4 pos = vec4(ndc, 1.0); return pos.xyz / pos.w; }",
            actualProvider+std::string(2*1024*1024,' ')}){
            rejected="stale";require(!waterUnconditionalBodyProjectionProvider(invalid,rejected) && rejected.empty(),
                "v15 missing, ambiguous, already-instrumented and colliding provider rejection clears stale result");
        }
        std::cout<<"[PASS] Body projection v15 source: original prefix unchanged, unconditional copied body, no provider mode predicate, invalid sources withheld"<<std::endl;
        for(unsigned i=1;i<=3;++i){const auto variant=static_cast<WaterBodyInstrumentationVariant>(i);
            require(waterBodyInstrumentationProvider(actualProvider,bodyProvider,variant) &&
                bodyProvider.substr(0,actualProvider.size())==actualProvider,"isolation preserves actual original provider source");
            require(waterBodyInstrumentationFragment("#define TRANSPARENT_WATER 1\n"+mainSource,bodyMain,variant),"isolation main transformed");
            if(i==1)require(bodyMain==baseMain,"unused-provider control leaves base main exactly identical");
            else require(countText(bodyMain,"firedodoWaterBodyPositionWithNDC(")==3 &&
                bodyProvider.find("{ return getPositionWithNDC(ndc); }")!=std::string::npos,
                "forward controls change two calls only and have no observed helper arithmetic");
            if(i==2)require(bodyMain.find("firedodoWaterLastNdc")==std::string::npos &&
                bodyProvider.find("firedodoWaterObserved")==std::string::npos,"forward-only adds no capture globals or export branches");
            if(i==3)require(bodyProvider.find("return vec3(0)")!=std::string::npos &&
                bodyProvider.find("return vec2(0)")!=std::string::npos,"constant exports are not measured NDC/ZW");
        }
        require(!waterBodyInstrumentationProvider(actualProvider,rejected,static_cast<WaterBodyInstrumentationVariant>(255)) &&
            rejected.empty(),"unknown isolation variant rejected");
        for(unsigned i=4;i<=6;++i){const auto variant=static_cast<WaterBodyInstrumentationVariant>(i);
            require(waterBodyInstrumentationProvider(actualProvider,bodyProvider,variant) &&
                bodyProvider.substr(0,actualProvider.size())==actualProvider,"v10 control preserves full original provider");
            require(waterBodyInstrumentationFragment("#define TRANSPARENT_WATER 1\n"+mainSource,bodyMain,variant) &&
                countText(bodyMain,"firedodoWaterBodyPositionWithNDC(")==3,"v10 controls redirect only two refraction calls");
            require(bodyProvider.find("if (firedodoWaterTermMode < 27 || firedodoWaterTermMode > 29)")!=std::string::npos,
                "v10 controls preserve observer mode predicate");
            if(i<6){require(bodyProvider.find("firedodoWaterObserved")==std::string::npos &&
                    bodyProvider.find("return vec3(0)")!=std::string::npos && bodyProvider.find("return vec2(0)")!=std::string::npos &&
                    bodyMain.find("firedodoWaterTermMode == 29")!=std::string::npos,"conditional controls retain constant export main without observation writes");
                require(countText(bodyProvider,"vec4 pos = inv_proj * vec4(ndc, 1.0);")== (i==5?2u:1u),
                    "conditional copy alone duplicates original multiply and divide body");
            }else require(bodyProvider.find("firedodoWaterObservedNdc = ndc; firedodoWaterObservedZW = pos.zw;")!=std::string::npos &&
                    bodyMain.find("firedodoWaterLastNdc")==std::string::npos && bodyMain.find("firedodoWaterTermMode == 29")==std::string::npos,
                    "observed-no-exports retains full observer provider but no NDC/ZW getters in main");
        }
        require(!waterBodyInstrumentationFragment("#define TRANSPARENT_WATER 1\n"+mainSource,rejected,
            static_cast<WaterBodyInstrumentationVariant>(255)) && rejected.empty(),"unknown isolation fragment rejected");
        std::cout<<"[PASS] Body color isolation v10 source: conditional forwarding, conditional copied body, observed provider without exports; original sources unchanged"<<std::endl;
        require(waterBodyInstrumentationProvider(actualProvider,bodyProvider,WaterBodyInstrumentationVariant::ConditionalForwardNoExports) &&
            bodyProvider.substr(0,actualProvider.size())==actualProvider &&
            countText(bodyProvider,"vec4 pos = inv_proj * vec4(ndc, 1.0);")==1 &&
            countText(bodyProvider,"return getPositionWithNDC(ndc);")==2 &&
            bodyProvider.find("if (firedodoWaterTermMode < 27 || firedodoWaterTermMode > 29)")!=std::string::npos &&
            bodyProvider.find("firedodoWaterObserved")==std::string::npos && bodyProvider.find("firedodoWaterLastNdc")==std::string::npos &&
            bodyProvider.find("firedodoWaterLastZW")==std::string::npos,
            "v11 predicate-only provider has no copied arithmetic, globals or getters; original helper on both branches");
        std::string forwardMain;
        require(waterBodyInstrumentationFragment("#define TRANSPARENT_WATER 1\n"+mainSource,forwardMain,WaterBodyInstrumentationVariant::ForwardCalls) &&
            waterBodyInstrumentationFragment("#define TRANSPARENT_WATER 1\n"+mainSource,bodyMain,WaterBodyInstrumentationVariant::ConditionalForwardNoExports) &&
            bodyMain==forwardMain,"v11 predicate control main byte-identical to reduced forward main");
        std::cout<<"[PASS] Body color isolation v11 source: forward versus predicate-only share exact main, no observation globals/getters or duplicated arithmetic"<<std::endl;
        std::string reducedProvider,uniformProvider;
        require(waterBodyInstrumentationProvider(actualProvider,reducedProvider,WaterBodyInstrumentationVariant::ForwardCalls) &&
            waterBodyInstrumentationProvider(actualProvider,uniformProvider,WaterBodyInstrumentationVariant::UniformForwardNoExports) &&
            uniformProvider.substr(0,actualProvider.size())==actualProvider &&
            countText(uniformProvider,"firedodoWaterTermMode")==1 &&
            uniformProvider.find("firedodoWaterObserved")==std::string::npos && uniformProvider.find("firedodoWaterLast")==std::string::npos,
            "v12 declaration-only provider has one unused mode uniform, no predicate or exports");
        const std::string declarationOnly="\nuniform int firedodoWaterTermMode;\n";
        uniformProvider.erase(actualProvider.size(),declarationOnly.size());
        require(uniformProvider==reducedProvider,"v12 uniform provider differs from reduced provider by exact declaration insertion only");
        require(waterBodyInstrumentationFragment("#define TRANSPARENT_WATER 1\n"+mainSource,bodyMain,WaterBodyInstrumentationVariant::UniformForwardNoExports) &&
            bodyMain==forwardMain,"v12 three controls share byte-identical transformed main");
        std::cout<<"[PASS] Body color isolation v12 source: declaration-only forward provider differs by one exact uniform insertion, same main as forward/predicate controls"<<std::endl;
        std::string hoistedProvider;
        require(waterBodyInstrumentationProvider(actualProvider,hoistedProvider,WaterBodyInstrumentationVariant::HoistedConditionalNoExports) &&
            hoistedProvider.substr(0,actualProvider.size())==actualProvider &&
            countText(hoistedProvider,"vec4 pos = inv_proj * vec4(ndc, 1.0);")==1 &&
            countText(hoistedProvider,"getPositionWithNDC(ndc);")==1 && countText(hoistedProvider,"return position;")==2 &&
            hoistedProvider.find("vec3 position = getPositionWithNDC(ndc);")<hoistedProvider.find("if (firedodoWaterTermMode < 27 || firedodoWaterTermMode > 29)") &&
            hoistedProvider.find("firedodoWaterObserved")==std::string::npos && hoistedProvider.find("firedodoWaterLast")==std::string::npos,
            "v14 one original helper evaluation before identical predicate, no copied arithmetic or exports");
        require(waterBodyInstrumentationFragment("#define TRANSPARENT_WATER 1\n"+mainSource,bodyMain,WaterBodyInstrumentationVariant::HoistedConditionalNoExports) &&
            bodyMain==forwardMain,"v14 hoisted/forward/conditional variants retain identical transformed main");
        for(const auto& invalid:{actualProvider+actualProvider,hoistedProvider,std::string()}){
            rejected="stale";require(!waterBodyInstrumentationProvider(invalid,rejected,WaterBodyInstrumentationVariant::HoistedConditionalNoExports) && rejected.empty(),
                "hoisted source controls fail closed and clear stale output");
        }
        std::cout<<"[PASS] Body color isolation v14 source: single original helper evaluation hoisted before unchanged predicate, byte-identical main, no numerical oracle or production source edits"<<std::endl;
        std::string copyProvider,observedProvider,unconditionalProvider;
        require(waterBodyInstrumentationProvider(actualProvider,copyProvider,WaterBodyInstrumentationVariant::UnconditionalCopyNoExports) &&
            waterBodyInstrumentationProvider(actualProvider,observedProvider,WaterBodyInstrumentationVariant::UnconditionalObservedNoExports) &&
            waterUnconditionalBodyProjectionProvider(actualProvider,unconditionalProvider),"v17 unconditional providers generated");
        const std::string observedDeclarations="vec3 firedodoWaterObservedNdc; vec2 firedodoWaterObservedZW;\n";
        const std::string observedWrites="\n    firedodoWaterObservedNdc = ndc; firedodoWaterObservedZW = pos.zw;\n";
        const std::string observedGetters="vec3 firedodoWaterLastNdc() { return firedodoWaterObservedNdc; }\nvec2 firedodoWaterLastZW() { return firedodoWaterObservedZW; }\n";
        require(observedProvider+observedGetters==unconditionalProvider,
            "v17 observed no-export provider is current unconditional observer minus exact getters");
        std::string stripped=observedProvider;
        stripped.erase(stripped.find(observedDeclarations),observedDeclarations.size());
        stripped.erase(stripped.find(observedWrites),observedWrites.size());
        require(stripped==copyProvider,"v17 observed/copy differ only by exact observation declarations/writes");
        for(const auto variant:{WaterBodyInstrumentationVariant::UnconditionalCopyNoExports,WaterBodyInstrumentationVariant::UnconditionalObservedNoExports}){
            std::string generated;
            require(waterBodyInstrumentationProvider(actualProvider,generated,variant) &&
                generated.substr(0,actualProvider.size())==actualProvider &&
                countText(generated,"vec4 pos = inv_proj * vec4(ndc, 1.0);")==2 &&
                countText(generated,"return pos.xyz / pos.w;")==2 &&
                generated.find("firedodoWaterTermMode")==std::string::npos && generated.find("firedodoWaterLast")==std::string::npos,
                "v17 entire original provider plus unconditional copied helper only, no mode uniform or getters");
            require(waterBodyInstrumentationFragment("#define TRANSPARENT_WATER 1\n"+mainSource,bodyMain,variant) && bodyMain==forwardMain,
                "v17 all three no-export variants share byte-identical reduced main");
            for(const auto& invalid:{actualProvider+actualProvider,generated,std::string()}){
                rejected="stale";require(!waterBodyInstrumentationProvider(invalid,rejected,variant) && rejected.empty(),
                    "v17 invalid provider fails closed and clears stale output");
            }
            rejected="stale";require(!waterBodyInstrumentationFragment("invalid",rejected,variant) && rejected.empty(),
                "v17 invalid main fails closed and clears stale output");
        }
        require(copyProvider.find("firedodoWaterObserved")==std::string::npos,"v17 copy control has no observation side effects");
        std::cout<<"[PASS] Body color isolation v17 source: unconditional copied versus observed helper, no getters/predicate/provider mode uniform, exact common reduced main, original provider untouched; unused writes may be optimized away"<<std::endl;
        std::cout<<"[PASS] Body projection v6 source: entire original providers preserved, two refraction dispatches only, unchanged NDC expressions and original color/packet helper path"<<std::endl;
    }
    const GLuint program=api.glCreateProgram();
    for(const auto& stage:std::array<std::pair<GLenum,std::string>,3>{{
        {GL_VERTEX_SHADER,vertex},{GL_FRAGMENT_SHADER,"#version 420 compatibility\n#define TRANSPARENT_WATER 1\n#define HAS_SUN_SHADOW 1\n"+mainSource},
        {GL_FRAGMENT_SHADER,providers}}}) {
        const GLuint shader=api.shader(stage.first,stage.second); api.glAttachShader(program,shader);
        api.glDeleteShader(shader);
    }
    api.glBindAttribLocation(program,7,"position"); api.glBindFragDataLocation(program,0,"frag_color");
    api.glLinkProgram(program); GLint linked=0; api.glGetProgramiv(program,GL_LINK_STATUS,&linked);
    require(linked!=0,"link actual water main with controlled providers"); api.glUseProgram(program);
    const auto loc=[&](const char* name) { return api.glGetUniformLocation(program,name); };
    const float matrix[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    api.glUniformMatrix4fv(loc("testMatrix"),1,GL_FALSE,matrix);
    const float inverse[16]={1,0,0,0,0,1,0,0,0,0,.125f,0,0,0,-3.125f,1};
    api.glUniformMatrix4fv(loc("inv_proj"),1,GL_FALSE,inverse);
    const float tint[6]={.025f,.035f,.045f,.04f,.05f,.06f};
    api.glUniform3fv(loc("termTint[0]"),2,tint); const GLint knobs[2]={2,3};
    api.glUniform2iv(loc("knobs"),1,knobs); api.glUniform1i(loc("testFlag"),1);
    const float testShadow=.25f; api.glUniform1fv(loc("testShadow"),1,&testShadow);
    const float testRoughness=.2f; api.glUniform1fv(loc("blurMultiplier"),1,&testRoughness);
    const float normalScale[3]={1,1,1},lightDir[3]={0,0,1};
    api.glUniform3fv(loc("normScale"),1,normalScale); api.glUniform3fv(loc("lightDir"),1,lightDir);
    const float blend=.3f,fresnelScale=.1f,fresnelOffset=.5f,refScale=.04f;
    api.glUniform1fv(loc("blend_factor"),1,&blend); api.glUniform1fv(loc("fresnelScale"),1,&fresnelScale);
    api.glUniform1fv(loc("fresnelOffset"),1,&fresnelOffset); api.glUniform1fv(loc("refScale"),1,&refScale);
    api.glUniform1i(loc("use_pbr_water_fresnel"),1);
    GLuint buffers[3]={}; api.glGenBuffers(3,buffers);
    api.glBindBuffer(GL_UNIFORM_BUFFER,buffers[0]);
    const float probe[8]={.6f,.7f,.8f,-3.125f,.8f,.7f,.6f,0};
    api.glBufferData(GL_UNIFORM_BUFFER,sizeof(probe),probe,GL_STATIC_DRAW);
    api.glUniformBlockBinding(program,api.glGetUniformBlockIndex(program,"ReflectionProbes"),5);
    api.glBindBufferBase(GL_UNIFORM_BUFFER,5,buffers[0]);
    const float vertices[18]={-1,-1,0,1,-1,0,-1,1,0,-1,1,0,1,-1,0,1,1,0};
    GLuint vao=0; api.glGenVertexArrays(1,&vao); api.glBindVertexArray(vao);
    api.glBindBuffer(GL_ARRAY_BUFFER,buffers[1]); api.glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices,GL_STATIC_DRAW);
    api.glEnableVertexAttribArray(7); api.glVertexAttribPointer(7,3,GL_FLOAT,GL_FALSE,0,nullptr);
    constexpr int width=13,height=11;
    std::vector<float> scene(width*height*4),depth(width*height,1),mask(width*height,1);
    for(int y=0;y<height;++y) for(int x=0;x<width;++x) {
        const auto offset=(y*width+x)*4; scene[offset]=.15f+x*.025f;
        scene[offset+1]=.2f+y*.025f; scene[offset+2]=.35f; scene[offset+3]=1;
        if(x<3 && y<3) depth[y*width+x]=.25f;
    }
    GLuint textures[6]={}; glGenTextures(6,textures);
    const float bump[4]={.55f,.45f,1,1};
    const auto texture=[&](unsigned index,GLint format,int w,int h,GLenum layout,const float* data) {
        glBindTexture(GL_TEXTURE_2D,textures[index]);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D,0,format,w,h,0,layout,GL_FLOAT,data);
    };
    texture(0,GL_RGBA32F,1,1,GL_RGBA,bump); texture(1,GL_RGBA32F,width,height,GL_RGBA,scene.data());
    texture(2,GL_DEPTH_COMPONENT24,width,height,GL_DEPTH_COMPONENT,depth.data());
    texture(3,GL_R32F,width,height,GL_RED,mask.data()); texture(4,GL_RGBA16F,width,height,GL_RGBA,nullptr);
    texture(5,GL_DEPTH_COMPONENT24,width,height,GL_DEPTH_COMPONENT,depth.data());
    GLuint fbo=0; api.glGenFramebuffers(1,&fbo); api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
    api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,textures[4],0);
    api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,textures[5],0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0); glReadBuffer(GL_COLOR_ATTACHMENT0);
    require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"production fixture FBO");
    glViewport(0,0,width,height); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LESS); glDepthMask(GL_TRUE);
    glDisable(GL_BLEND); glDisable(GL_CULL_FACE); glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    glClearColor(.12f,.14f,.16f,0); glClear(GL_COLOR_BUFFER_BIT);
    {
        // Independent GPU witness that modes0/20..26 never update observation
        // globals and that unrelated original helper calls cannot overwrite them.
        const std::string simpleProvider=R"GLSL(#version 420 compatibility
uniform mat4 inv_proj;
vec3 getPositionWithNDC(vec3 ndc) {
    vec4 pos = inv_proj * vec4(ndc, 1.0);
    return pos.xyz / pos.w;
}
)GLSL";
        std::string dispatchProvider;
        require(waterBodyProjectionProvider(simpleProvider,dispatchProvider),"isolated dispatcher GPU provider");
        dispatchProvider+="\nvoid seedObservation() { firedodoWaterObservedNdc=vec3(17,19,23); firedodoWaterObservedZW=vec2(29,31); }\n";
        const std::string dispatchMain=R"GLSL(#version 420 compatibility
out vec4 frag_color;
vec3 getPositionWithNDC(vec3 ndc);
vec3 firedodoWaterBodyPositionWithNDC(vec3 ndc);
vec3 firedodoWaterLastNdc(); vec2 firedodoWaterLastZW(); void seedObservation();
void main() {
    seedObservation();
    vec3 p=firedodoWaterBodyPositionWithNDC(vec3(.125,.25,.5));
    vec3 q=getPositionWithNDC(vec3(.3,.4,.75));
    frag_color=vec4(firedodoWaterLastNdc().z,firedodoWaterLastZW(),p.z+q.z);
}
)GLSL";
        const GLuint isolated=api.glCreateProgram();
        for(const auto& shaderSource:std::array<std::pair<GLenum,std::string>,3>{{
            {GL_VERTEX_SHADER,"#version 420 compatibility\nin vec3 position; void main(){gl_Position=vec4(position,1);}"},
            {GL_FRAGMENT_SHADER,dispatchMain},{GL_FRAGMENT_SHADER,dispatchProvider}}}){
            const GLuint shader=api.shader(shaderSource.first,shaderSource.second);
            api.glAttachShader(isolated,shader);api.glDeleteShader(shader);
        }
        api.glBindAttribLocation(isolated,7,"position");api.glBindFragDataLocation(isolated,0,"frag_color");
        api.glLinkProgram(isolated);api.glGetProgramiv(isolated,GL_LINK_STATUS,&linked);
        require(linked!=0,"link independent mode-isolation witness");api.glUseProgram(isolated);
        api.glUniformMatrix4fv(api.glGetUniformLocation(isolated,"inv_proj"),1,GL_FALSE,matrix);
        const GLint mode=api.glGetUniformLocation(isolated,"firedodoWaterTermMode");require(mode>=0,"live isolation mode uniform");
        glDisable(GL_DEPTH_TEST);glDepthMask(GL_FALSE);
        for(int value: {0,20,21,22,23,24,25,26,27,28,29,30}){
            api.glUniform1i(mode,value);glDrawArrays(GL_TRIANGLES,0,6);
            std::array<float,4> observed{};glReadPixels(9,7,1,1,GL_RGBA,GL_FLOAT,observed.data());
            const auto expected=value>=27 && value<=29?std::array<float,4>{.5f,.5f,1,1.25f}:
                std::array<float,4>{23,29,31,1.25f};
            require(observed==expected,"original forwarding modes preserve sentinels, observation modes capture body, unrelated original call unchanged");
        }
        api.glUseProgram(program);api.glDeleteProgram(isolated);glEnable(GL_DEPTH_TEST);glDepthMask(GL_TRUE);
        glClear(GL_COLOR_BUFFER_BIT);require(glGetError()==GL_NO_ERROR,"isolated dispatcher fixture restored");
        std::cout<<"[PASS] Body projection v6 GPU mode isolation: twelve modes, original color/packet/literal paths do not write observation globals, unrelated original helper call never overwrites captures"<<std::endl;
    }
    {
        const std::string simpleProvider=R"GLSL(#version 420 compatibility
uniform mat4 inv_proj;
vec3 getPositionWithNDC(vec3 ndc) {
    vec4 pos = inv_proj * vec4(ndc, 1.0);
    return pos.xyz / pos.w;
}
)GLSL";
        std::string dispatchProvider;
        require(waterUnconditionalBodyProjectionProvider(simpleProvider,dispatchProvider),"isolated dispatcher GPU provider");
        dispatchProvider+="\nvoid seedObservation() { firedodoWaterObservedNdc=vec3(17,19,23); firedodoWaterObservedZW=vec2(29,31); }\n";
        const std::string dispatchMain=R"GLSL(#version 420 compatibility
out vec4 frag_color;
uniform int firedodoWaterTermMode;
vec3 getPositionWithNDC(vec3 ndc);
vec3 firedodoWaterBodyPositionWithNDC(vec3 ndc);
vec3 firedodoWaterLastNdc(); vec2 firedodoWaterLastZW(); void seedObservation();
void main() {
    seedObservation();
    vec3 p=firedodoWaterBodyPositionWithNDC(vec3(.125,.25,.5));
    vec3 q=getPositionWithNDC(vec3(.3,.4,.75));
    frag_color=vec4(firedodoWaterLastNdc().z,firedodoWaterLastZW(),p.z+q.z+float(firedodoWaterTermMode));
}
)GLSL";
        const GLuint isolated=api.glCreateProgram();
        for(const auto& shaderSource:std::array<std::pair<GLenum,std::string>,3>{{
            {GL_VERTEX_SHADER,"#version 420 compatibility\nin vec3 position; void main(){gl_Position=vec4(position,1);}"},
            {GL_FRAGMENT_SHADER,dispatchMain},{GL_FRAGMENT_SHADER,dispatchProvider}}}){
            const GLuint shader=api.shader(shaderSource.first,shaderSource.second);
            api.glAttachShader(isolated,shader);api.glDeleteShader(shader);
        }
        api.glBindAttribLocation(isolated,7,"position");api.glBindFragDataLocation(isolated,0,"frag_color");
        api.glLinkProgram(isolated);api.glGetProgramiv(isolated,GL_LINK_STATUS,&linked);
        require(linked!=0,"link independent mode-isolation witness");api.glUseProgram(isolated);
        api.glUniformMatrix4fv(api.glGetUniformLocation(isolated,"inv_proj"),1,GL_FALSE,matrix);
        const GLint mode=api.glGetUniformLocation(isolated,"firedodoWaterTermMode");require(mode>=0,"live isolation mode uniform");
        glDisable(GL_DEPTH_TEST);glDepthMask(GL_FALSE);
        for(int value: {0,20,21,22,23,24,25,26,27,28,29,30}){
            api.glUniform1i(mode,value);glDrawArrays(GL_TRIANGLES,0,6);
            std::array<float,4> observed{};glReadPixels(9,7,1,1,GL_RGBA,GL_FLOAT,observed.data());
            const auto expected=std::array<float,4>{.5f,.5f,1,1.25f+static_cast<float>(value)};
            require(observed==expected,"v15 all modes capture body and unrelated original call never overwrites");
        }
        api.glUseProgram(program);api.glDeleteProgram(isolated);glEnable(GL_DEPTH_TEST);glDepthMask(GL_TRUE);
        glClear(GL_COLOR_BUFFER_BIT);require(glGetError()==GL_NO_ERROR,"isolated dispatcher fixture restored");
        std::cout<<"[PASS] Body projection v15 GPU unconditional observation: twelve modes including color/packet/literal, unrelated original helper call never overwrites captures"<<std::endl;
    }
    for(unsigned unit=0;unit<4;++unit) { api.glActiveTexture(GL_TEXTURE0+unit); glBindTexture(GL_TEXTURE_2D,textures[unit]); }
    api.glUniform1i(loc("bumpMap"),0); api.glUniform1i(loc("bumpMap2"),0);
    api.glUniform1i(loc("screenTex"),1); api.glUniform1i(loc("depthMap"),2); api.glUniform1i(loc("exclusionTex"),3);
    std::string bindingDiagnostic;
    require(resolveWaterNormalBinding(api,program,"bumpMap",textures[0],bindingDiagnostic),
        "actual GL normal binding matches production sampler uniform");
    api.glActiveTexture(GL_TEXTURE0);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
    SkyTextureSnapshot capturedNormal; std::string textureDiagnostic;
    require(captureSkyTexture2D(api,textures[0],0,true,SkyTextureRole::Environment,1,
        capturedNormal,&textureDiagnostic)==SkyTextureCheck::Ready && capturedNormal.mips.size()==1 &&
        capturedNormal.filter==SkyTextureFilter::Trilinear &&
        textureDiagnostic.find("anisotropy=1")!=std::string::npos,
        "actual normal capture distinguishes enabled mip filter from resident mip count");
    glTexParameterf(GL_TEXTURE_2D,0x84fe,2);
    require(captureSkyTexture2D(api,textures[0],0,true,SkyTextureRole::Environment,1,
        capturedNormal,&textureDiagnostic)==SkyTextureCheck::Unsupported && capturedNormal.mips.empty() &&
        textureDiagnostic.find("reason=anisotropy")!=std::string::npos,
        "actual unsupported anisotropy fails closed instead of claiming isotropic parity");
    glTexParameterf(GL_TEXTURE_2D,0x84fe,1);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    api.glActiveTexture(GL_TEXTURE3);
    // Nondefault texture/read-FBO/scissor and pixel-pack state exercise restoration.
    api.glBindFramebuffer(GL_READ_FRAMEBUFFER,0);
    glEnable(GL_SCISSOR_TEST); glScissor(0,0,width,height);
    api.glBindBuffer(GL_PIXEL_PACK_BUFFER,buffers[2]); api.glBufferData(GL_PIXEL_PACK_BUFFER,4096,nullptr,GL_STREAM_READ);
    glPixelStorei(GL_PACK_ALIGNMENT,8); glPixelStorei(GL_PACK_ROW_LENGTH,19);
    glPixelStorei(GL_PACK_SKIP_ROWS,2); glPixelStorei(GL_PACK_SKIP_PIXELS,3);
    const auto restored=[&] {
        GLint value=0; GLboolean flag=0;
        glGetIntegerv(GL_CURRENT_PROGRAM,&value); require(value==static_cast<GLint>(program),"restore original program");
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&value); require(value==static_cast<GLint>(fbo),"restore draw FBO");
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&value); require(value==0,"restore distinct read FBO");
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&value); require(value==static_cast<GLint>(textures[3]),"restore texture binding");
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&value); require(value==static_cast<GLint>(buffers[2]),"restore pack PBO");
        glGetIntegerv(GL_PACK_ROW_LENGTH,&value); require(value==19,"restore pack row length");
        glGetIntegerv(GL_PACK_SKIP_ROWS,&value); require(value==2,"restore pack skip rows");
        glGetBooleanv(GL_DEPTH_WRITEMASK,&flag); require(flag==GL_TRUE,"restore depth write policy");
        GLint box[4]={}; glGetIntegerv(GL_SCISSOR_BOX,box);
        require(glIsEnabled(GL_SCISSOR_TEST) && box[2]==width && box[3]==height,"restore scissor policy");
        require(glGetError()==GL_NO_ERROR,"no GL errors or state damage");
    };
    {
        WaterGLTermReplay<Api> minimal(api);
        require(minimal.prepare(true) && !minimal.vertexReady() && !minimal.shadowReady() &&
            !minimal.reflectionReady() && !minimal.rawRasterReady() && !minimal.reconstructionReady() &&
            !minimal.ownershipReady(),"refraction-only prepares one clone, no optional observer matrix");restored();
        glDrawArrays(GL_TRIANGLES,0,6); // Actual production color, after private pre-water snapshot.
        WaterRefractionObservation point;unsigned draws=0;
        require(minimal.observeRefraction(9,7,[&]{++draws;glDrawArrays(GL_TRIANGLES,0,6);},point) &&
            draws==6 && point.complete && point.colorExact && point.storageFormat==GL_RGBA16F &&
            point.originalColor==point.storedColor && validWaterRefractionPacket(point.packet),
            "six private refraction passes require GPU-converted bit-exact original FP16 color");restored();
        require(point.packet[2]==std::array<float,4>{1,-3,1,-3} &&
            point.packet[3]==std::array<float,4>{-2,1,1,1},"minimal refraction independent depth/fade/guard oracle");
        WaterRefractionProjectionObservation projection;
        projection.originalGL=point;projection.originalNative=point.packet;
        projection.originalNative[3][3]=2; // Synthetic control: not a live native packet.
        draws=0;
        require(minimal.observeRefractionProjection(9,7,[&]{++draws;glDrawArrays(GL_TRIANGLES,0,6);},projection) &&
            draws==16 && projection.valid() && projection.originalBodyExact && projection.stage==WaterRefractionProjectionStage::Accepted,
            "shared projection original/body rechecks then four export passes");restored();
        require(projection.baseReplay.accepted() && projection.bodyReplay.accepted(),"both replay audits accepted six draws");
        require(projection.bodyComparison.exact() && projection.bodyComparison.packetComponentExactBits==1048575,
            "v16 strict projection carries evaluated exact body status");
        for(unsigned row=0;row<4;++row)for(unsigned column=0;column<4;++column)
            require(projection.matrix[row*4+column]==inverse[column*4+row],"active original inverse matrix layout exact");
        for(const auto& sample:projection.samples)
            require(sample==std::array<float,4>{1,-3,1,-3},"literal projection independent NDC/homogeneous ZW/divide oracle");
        const auto goodProjection=projection;
        WaterSharedDepthObservation shared;shared.originalGL=point;shared.originalNative=point.packet;
        shared.literal.width=width;shared.literal.height=height;
        shared.literal.sampler={WaterSceneFilter::Point,WaterSceneAddress::Repeat,WaterSceneAddress::Repeat};
        require(makeWaterSharedDepthInputs(point.packet,point.packet,width,height,shared.literal.sampler,shared.literal.inputs),"compact shared literal roles");
        const auto sharedRequest=shared;draws=0;
        require(minimal.observeSharedDepth(9,7,[&]{++draws;glDrawArrays(GL_TRIANGLES,0,6);},shared,textures[2]) &&
            draws==4 && shared.valid() && shared.literal.format==GL_DEPTH_COMPONENT24,
            "compact depth measures bound immutable source without old broad observer and postchecks original color");restored();
        const auto goodShared=shared;
        for(unsigned failure=0;failure<7;++failure){shared=sharedRequest;draws=0;
            if(failure==0)shared.literal.inputs[1][0]=.125f;
            if(failure==1)shared.literal.sampler.filter=WaterSceneFilter::Linear;
            if(failure==2){api.glActiveTexture(GL_TEXTURE2);glBindTexture(GL_TEXTURE_2D,textures[5]);api.glActiveTexture(GL_TEXTURE3);}
            require(!minimal.observeSharedDepth(9,7,[&]{++draws;
                if(failure==3 && draws==2)return;
                if(failure==4 && draws==3)glEnable(0xffffffffu);
                if(failure==5 && draws==4){const float wrong[4]={.25f,.5f,.75f,1};api.glClearBufferfv(GL_COLOR,0,wrong);}
                else glDrawArrays(GL_TRIANGLES,0,6);
            },shared,failure==6?0:textures[2]) && !shared.complete && shared.literal.samples==WaterDepthSamples{},
                "shared compact rejects input/sampler/resource/missingdraw/GLerror/color/zeroidentity without stale numbers");
            if(failure==2){api.glActiveTexture(GL_TEXTURE2);glBindTexture(GL_TEXTURE_2D,textures[2]);api.glActiveTexture(GL_TEXTURE3);}
            restored();
        }
        shared=sharedRequest;
        require(minimal.observeSharedDepth(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},shared,textures[2]) &&
            shared.literal.samples==goodShared.literal.samples,"shared depth failures preserve reusable original clone");restored();
        std::cout<<"[PASS] Compact shared-coordinate depth: three literal samples, original-color postcheck, seven fail-closed controls, no projection admission\n";
        for(unsigned fixture=0;fixture<7;++fixture){projection=goodProjection;projection.isolateBodyColor=true;draws=0;
            if(fixture==1){projection.replayOnly=true;projection.originalNative[2][2]=.5f;}
            require(!minimal.observeRefractionProjection(9,7,[&]{++draws;
                if(draws>=8){GLint active=0,mode=-1;glGetIntegerv(GL_CURRENT_PROGRAM,&active);
                    api.glGetUniformiv(active,api.glGetUniformLocation(active,"firedodoWaterTermMode"),&mode);
                    require(mode==0,"isolation renders color only, never packet or projection export");}
                if(draws==7 || (fixture==1 && draws==9) || (fixture==5 && draws==10) || (fixture==6 && draws==11)){
                    const float wrong[4]={.25f,.5f,.75f,1};api.glClearBufferfv(GL_COLOR,0,wrong);}
                else if(!((fixture==2 && draws==8) || (fixture==3 && draws==12)))glDrawArrays(GL_TRIANGLES,0,6);
                if(fixture==4 && draws==10)glEnable(0xffffffffu);
            },projection) && draws==(fixture==2?8u:12u) && projection.stage==WaterRefractionProjectionStage::BodyReplayRejected &&
                projection.bodyReplay.stage==WaterRefractionReplayStage::StoredColorMismatch && projection.bodyReplay.draws==1 &&
                projection.instrumentation.valid() && projection.instrumentation.started &&
                projection.instrumentation.complete==(fixture!=2) && projection.instrumentation.interpretable()==(fixture<=1 || fixture>=5) &&
                !projection.valid() && !projection.validBodyAudit() && !projection.originalBodyExact &&
                !projection.bodyComparison.evaluated && projection.bodyComparison.valid() &&
                projection.samples==WaterProjectionSamples{} && projection.matrix==std::array<float,16>{},
                "stored-color failure runs bounded mode0 isolation with original before/after gates and no projection admission");restored();
            const unsigned changed=fixture==1?1u:fixture==5?2u:fixture==6?3u:5u;
            if(changed<5)require(projection.instrumentation.controls[changed].stage==WaterRefractionReplayStage::StoredColorMismatch,
                "isolated finite variant difference is status only");
            if(fixture<=1 || fixture>=5)for(unsigned i=0;i<5;++i)if(i!=changed)
                require(projection.instrumentation.controls[i].colorAccepted(),"unchanged isolation controls retain exact stored color");
            if(fixture==2)require(projection.instrumentation.controls[0].stage==WaterRefractionReplayStage::CloneColorNonfinite,
                "missing base-before color rejects entire interpretation");
            if(fixture==3)require(projection.instrumentation.controls[4].stage==WaterRefractionReplayStage::CloneColorNonfinite,
                "missing base-after color rejects entire interpretation");
            if(fixture==4)require(projection.instrumentation.controls[2].stage==WaterRefractionReplayStage::ColorGLError,
                "isolation GL error is not a finite source-change difference");
        }
        projection=goodProjection;projection.isolateBodyColor=true;draws=0;bool thrown=false;
        try{minimal.observeRefractionProjection(9,7,[&]{++draws;
            if(draws==7){const float wrong[4]={.25f,.5f,.75f,1};api.glClearBufferfv(GL_COLOR,0,wrong);}
            else if(draws==9)throw std::runtime_error("injected private isolation draw exception");
            else glDrawArrays(GL_TRIANGLES,0,6);
        },projection);}catch(const std::runtime_error&){thrown=true;}
        require(thrown && draws==9,"isolation exception restores programs and state");restored();
        WaterRefractionObservation afterIsolation;
        require(minimal.observeRefraction(9,7,[]{glDrawArrays(GL_TRIANGLES,0,6);},afterIsolation),
            "borrowed base program survives isolation exception");restored();
        projection=goodProjection;projection.isolateBodyColor=true;draws=0;
        require(minimal.observeRefractionProjection(9,7,[&]{++draws;glDrawArrays(GL_TRIANGLES,0,6);},projection) && draws==16 &&
            !projection.instrumentation.started && projection.instrumentation.valid(),"accepted body does not run isolation or duplicate replay");restored();
        std::cout<<"[PASS] Body color isolation v17 GPU: same-point forward/unconditional-copy/unconditional-observed variants, five mode0-only controls, base-before/after, finite mismatch at each variant, missing draw, GL error, exception-safe borrowed base, maximum12 failure-path draws, no packet/projection/native admission"<<std::endl;
        for(unsigned variant=0;variant<2;++variant){
            projection=goodProjection;projection.replayOnly=true;projection.originalNative[3][3]=1;
            if(variant==0)projection.originalNative[2][2]=.5f;
            const auto expectedNative=projection.originalNative;draws=0;
            require(minimal.observeRefractionProjection(9,7,[&]{++draws;
                GLint active=0,mode=-1;glGetIntegerv(GL_CURRENT_PROGRAM,&active);
                api.glGetUniformiv(active,api.glGetUniformLocation(active,"firedodoWaterTermMode"),&mode);
                const unsigned pass=(draws-1)%6;
                require(draws<=12 && mode==(pass?19+static_cast<GLint>(pass):0),"body-only passes never execute projection export modes");
                glDrawArrays(GL_TRIANGLES,0,6);},projection) &&
                draws==12 && projection.validBodyAudit() && !projection.valid() && !projection.complete &&
                projection.originalGL.packet==goodProjection.originalGL.packet && projection.originalNative==expectedNative &&
                projection.inputs==WaterProjectionInputs{} && projection.samples==WaterProjectionSamples{} &&
                projection.matrix==std::array<float,16>{},"independent body audit accepts unequal depth or no discrepancy without projection exports");restored();
        }
        for(unsigned variant=0;variant<3;++variant){projection=goodProjection;projection.replayOnly=true;draws=0;
            if(variant==0)projection.originalNative[2][2]=2;
            if(variant==1)projection.originalGL.complete=false;
            if(variant==2)projection.originalGL.colorExact=false;
            require(!minimal.observeRefractionProjection(9,7,[&]{++draws;},projection) && draws==0 &&
                projection.stage==WaterRefractionProjectionStage::InputRejected && !projection.originalBodyExact &&
                !projection.bodyReplayExact() && !projection.validBodyAudit() && !projection.bodyComparison.evaluated &&
                projection.bodyComparison.valid(),"independent body audit cannot inherit prior acceptance or comparison masks");restored();
        }
        projection=goodProjection;projection.replayOnly=true;projection.originalGL.packet[0][0]+=.01f;draws=0;
        require(!minimal.observeRefractionProjection(9,7,[&]{++draws;glDrawArrays(GL_TRIANGLES,0,6);},projection) &&
            draws==6 && projection.stage==WaterRefractionProjectionStage::OriginalReplayChanged && !projection.originalBodyExact,
            "independent body audit still requires immutable original packet");restored();
        projection=goodProjection;projection.replayOnly=true;draws=0;
        require(!minimal.observeRefractionProjection(9,7,[&]{if(++draws<=6)glDrawArrays(GL_TRIANGLES,0,6);},projection) &&
            draws==7 && projection.stage==WaterRefractionProjectionStage::BodyReplayRejected &&
            projection.bodyReplay.stage==WaterRefractionReplayStage::CloneColorNonfinite &&
            !projection.originalBodyExact && !projection.validBodyAudit(),"independent audit fails closed on missing body color");restored();
        projection=goodProjection;projection.replayOnly=true;draws=0;
        require(!minimal.observeRefractionProjection(9,7,[&]{if(++draws!=8)glDrawArrays(GL_TRIANGLES,0,6);},projection) &&
            draws==12 && projection.bodyReplay.stage==WaterRefractionReplayStage::PacketInvalid &&
            !projection.originalBodyExact && !projection.validBodyAudit(),"independent audit fails closed on missing body packet");restored();
        projection=goodProjection;projection.replayOnly=true;draws=0;
        require(!minimal.observeRefractionProjection(9,7,[&]{
            ++draws;if(draws==7){const float wrong[4]={.25f,.5f,.75f,1};api.glClearBufferfv(GL_COLOR,0,wrong);}
            else glDrawArrays(GL_TRIANGLES,0,6);
        },projection) && draws==7 && projection.bodyReplay.stage==WaterRefractionReplayStage::StoredColorMismatch &&
            !projection.originalBodyExact && !projection.validBodyAudit(),"independent audit rejects finite stored-color mismatch");restored();
        projection=goodProjection;projection.replayOnly=true;draws=0;
        require(!minimal.observeRefractionProjection(9,7,[&]{++draws;
            if(draws==8){GLint active=0;glGetIntegerv(GL_CURRENT_PROGRAM,&active);
                api.glUniform1i(api.glGetUniformLocation(active,"firedodoWaterTermMode"),21);}
            glDrawArrays(GL_TRIANGLES,0,6);
        },projection) && draws==12 && projection.stage==WaterRefractionProjectionStage::BodyReplayChanged &&
            projection.bodyReplay.accepted() && !projection.originalBodyExact && !projection.validBodyAudit(),
            "independent audit rejects valid but changed body packet");restored();
        require(projection.bodyComparison.valid() && projection.bodyComparison.evaluated &&
            projection.bodyComparison.storageExact && projection.bodyComparison.originalColorExact &&
            projection.bodyComparison.packetPlaneExactBits==30 && !projection.bodyComparison.exact(),
            "v16 post-body mismatch status retained without rejected packet values");
        for(unsigned plane=0;plane<5;++plane)for(unsigned lane=0;lane<4;++lane){
            auto changedPacket=point.packet;
            changedPacket[plane][lane]=std::nextafter(changedPacket[plane][lane],changedPacket[plane][lane]==0.f?1.f:0.f);
            if(plane==3 && lane==3)changedPacket[plane][lane]=2;
            require(validWaterRefractionPacket(changedPacket),"v16 injected body packet stays valid");
            projection=goodProjection;projection.replayOnly=true;draws=0;
            require(!minimal.observeRefractionProjection(9,7,[&]{++draws;glDrawArrays(GL_TRIANGLES,0,6);
                if(draws==8+plane)api.glClearBufferfv(GL_COLOR,0,changedPacket[plane].data());
            },projection) && draws==12 && projection.stage==WaterRefractionProjectionStage::BodyReplayChanged &&
                projection.bodyReplay.accepted() && projection.bodyComparison.valid() && projection.bodyComparison.evaluated &&
                projection.bodyComparison.storageExact && projection.bodyComparison.originalColorExact &&
                projection.bodyComparison.packetPlaneExactBits==(31u^(1u<<plane)) &&
                projection.bodyComparison.packetComponentExactBits==(1048575u^(1u<<(4*plane+lane))) &&
                !projection.originalBodyExact && !projection.validBodyAudit() &&
                projection.originalGL.packet==WaterRefractionPacket{} && projection.samples==WaterProjectionSamples{},
                "v16 each valid changed body lane reports exact masks, preserves rejection and withholds numbers");restored();
        }
        std::cout<<"[PASS] Body postcheck v16 GPU: twenty individual valid packet-lane failures, exact status masks, color/storage distinguished, twelve unchanged passes, rejected numbers withheld and original state restored"<<std::endl;
        projection=goodProjection;
        projection.originalNative[3][3]=1;draws=0;
        require(!minimal.observeRefractionProjection(9,7,[&]{++draws;},projection) && draws==0 && !projection.complete,
            "shared projection excludes equal guard and equal Z before drawing");restored();
        require(projection.stage==WaterRefractionProjectionStage::InputRejected && projection.inputs==WaterProjectionInputs{} &&
            projection.originalGL.packet==WaterRefractionPacket{},"input rejection publishes status only");
        projection=goodProjection;projection.originalNative[3][3]=1;
        projection.originalNative[2][3]=std::nextafter(-3.f,INFINITY);draws=0;
        require(minimal.observeRefractionProjection(9,7,[&]{++draws;glDrawArrays(GL_TRIANGLES,0,6);},projection) &&
            draws==16 && projection.valid(),"same-guard Z discrepancy runs the same bounded GL control");restored();
        require(!waterRefractionProjectionNativeExact(projection,projection.matrix,projection.samples),
            "synthetic native Z perturbation is NOT native projection evidence");
        projection=goodProjection;projection.originalGL.packet[0][0]+=.01f;draws=0;
        require(!minimal.observeRefractionProjection(9,7,[&]{++draws;glDrawArrays(GL_TRIANGLES,0,6);},projection) &&
            draws==6 && !projection.complete,"shared projection rejects changed original packet before literals");restored();
        require(projection.stage==WaterRefractionProjectionStage::OriginalReplayChanged &&
            projection.originalGL.packet==WaterRefractionPacket{},"changed replay publishes status only");
        projection=goodProjection;draws=0;
        require(!minimal.observeRefractionProjection(9,7,[&]{++draws;},projection) && draws==1 &&
            projection.stage==WaterRefractionProjectionStage::OriginalReplayRejected,"missing original draw is distinguished from changed replay");restored();
        projection=goodProjection;draws=0;
        require(!minimal.observeRefractionProjection(9,7,[&]{if(++draws<=12)glDrawArrays(GL_TRIANGLES,0,6);},projection) &&
            draws==16 && !projection.complete && projection.samples==WaterProjectionSamples{},
            "missing literal draw leaves no partial projection output");restored();
        require(projection.stage==WaterRefractionProjectionStage::SamplesInvalid,"missing literal coverage has a distinct status");
        for(unsigned target=0;target<2;++target){projection=goodProjection;draws=0;
            require(minimal.observeRefractionProjection(9,7,[&]{
                ++draws;if(draws==13+target){GLint active=0;glGetIntegerv(GL_CURRENT_PROGRAM,&active);
                    const float altered[4]={.1f,.2f,.5f,1};
                    api.glUniform4fv(api.glGetUniformLocation(active,"firedodoWaterDepthUVTexel"),1,altered);}
                glDrawArrays(GL_TRIANGLES,0,6);
            },projection) && draws==16 && projection.valid() &&
                projection.samples[0]==goodProjection.samples[0] && projection.samples[1]==goodProjection.samples[1],
                "body reference and warp no longer use altered literal uniforms");restored();
        }
        for(unsigned target=0;target<2;++target){projection=goodProjection;draws=0;
            require(!minimal.observeRefractionProjection(9,7,[&]{
                ++draws;GLint active=0;glGetIntegerv(GL_CURRENT_PROGRAM,&active);
                const GLint inverseLocation=api.glGetUniformLocation(active,"inv_proj");
                std::array<float,16> perturbed{};std::copy(inverse,inverse+16,perturbed.begin());perturbed[14]-=.125f;
                if(draws==13+target)api.glUniformMatrix4fv(inverseLocation,1,GL_FALSE,perturbed.data());
                glDrawArrays(GL_TRIANGLES,0,6);
                if(draws==13+target)api.glUniformMatrix4fv(inverseLocation,1,GL_FALSE,inverse);
            },projection) && draws==16 && projection.baseReplay.accepted() && projection.bodyReplay.accepted() &&
                projection.stage==(target==0?WaterRefractionProjectionStage::ReferenceZMismatch:WaterRefractionProjectionStage::WarpedZMismatch) &&
                projection.samples==WaterProjectionSamples{} && projection.matrix==std::array<float,16>{} &&
                projection.bodyReplayExact() && !projection.valid() && !projection.validBodyAudit(),
                "mode isolation cannot waive exact original reference or warped returned-Z");restored();
        }
        projection=goodProjection;draws=0;
        require(!minimal.observeRefractionProjection(9,7,[&]{if(++draws<=6)glDrawArrays(GL_TRIANGLES,0,6);},projection) &&
            draws==7 && projection.stage==WaterRefractionProjectionStage::BodyReplayRejected &&
            projection.samples==WaterProjectionSamples{} && projection.matrix==std::array<float,16>{} &&
            projection.baseReplay.accepted() && projection.bodyReplay.stage==WaterRefractionReplayStage::CloneColorNonfinite &&
            projection.bodyReplay.draws==1,"missing body draw reports nonfinite clone without publishing numerical results");restored();
        projection=goodProjection;draws=0;
        require(!minimal.observeRefractionProjection(9,7,[&]{
            ++draws;if(draws==7){const float wrong[4]={.25f,.5f,.75f,1};api.glClearBufferfv(GL_COLOR,0,wrong);}
            else glDrawArrays(GL_TRIANGLES,0,6);
        },projection) && draws==7 && projection.stage==WaterRefractionProjectionStage::BodyReplayRejected &&
            projection.baseReplay.accepted() && projection.bodyReplay.stage==WaterRefractionReplayStage::StoredColorMismatch &&
            projection.bodyReplay.draws==1 && projection.samples==WaterProjectionSamples{},"finite altered clone color reports exact storage mismatch");restored();
        projection=goodProjection;draws=0;
        require(!minimal.observeRefractionProjection(9,7,[&]{
            if(++draws!=8)glDrawArrays(GL_TRIANGLES,0,6);
        },projection) && draws==12 && projection.stage==WaterRefractionProjectionStage::BodyReplayRejected &&
            projection.baseReplay.accepted() && projection.bodyReplay.stage==WaterRefractionReplayStage::PacketInvalid &&
            projection.bodyReplay.draws==6 && projection.inputs==WaterProjectionInputs{} &&
            projection.originalGL.packet==WaterRefractionPacket{},"missing body plane reports invalid packet, no rejected values");restored();
        projection=goodProjection;draws=0;
        require(!minimal.observeRefractionProjection(9,7,[&]{
            ++draws;glDrawArrays(GL_TRIANGLES,0,6);if(draws==7)glEnable(0xffffffffu);
        },projection) && draws==7 && projection.bodyReplay.stage==WaterRefractionReplayStage::ColorGLError &&
            projection.bodyReplay.draws==1,"body GL color error distinguished from mismatch");restored();
        projection=goodProjection;draws=0;
        require(!minimal.observeRefractionProjection(9,7,[&]{
            ++draws;glDrawArrays(GL_TRIANGLES,0,6);if(draws==8)glEnable(0xffffffffu);
        },projection) && draws==12 && projection.bodyReplay.stage==WaterRefractionReplayStage::PacketGLError &&
            projection.bodyReplay.draws==6,"body GL packet error distinguished from invalid plane");restored();
        WaterRefractionReplayAudit audit;
        glEnable(GL_BLEND);require(!minimal.observeRefraction(9,7,[]{},point,&audit) &&
            audit.stage==WaterRefractionReplayStage::StateRejected && audit.draws==0,"state rejection audit before drawing");
        glDisable(GL_BLEND);restored();
        glScissor(0,0,2,2);require(!minimal.observeRefraction(9,7,[]{},point,&audit) &&
            audit.stage==WaterRefractionReplayStage::ScissorRejected && audit.draws==0,"scissor rejection audit before drawing");
        glScissor(0,0,width,height);restored();
        api.glBindFramebuffer(GL_READ_FRAMEBUFFER,fbo);glReadBuffer(GL_NONE);api.glBindFramebuffer(GL_READ_FRAMEBUFFER,0);
        require(!minimal.observeRefraction(9,7,[]{},point,&audit) &&
            audit.stage==WaterRefractionReplayStage::BufferRejected && audit.draws==0,"buffer rejection audit before drawing");
        api.glBindFramebuffer(GL_READ_FRAMEBUFFER,fbo);glReadBuffer(GL_COLOR_ATTACHMENT0);api.glBindFramebuffer(GL_READ_FRAMEBUFFER,0);restored();
        const float nonfiniteOriginal[4]={std::numeric_limits<float>::quiet_NaN(),0,0,1};
        api.glClearBufferfv(GL_COLOR,0,nonfiniteOriginal);draws=0;
        require(!minimal.observeRefraction(9,7,[&]{++draws;glDrawArrays(GL_TRIANGLES,0,6);},point,&audit) &&
            draws==1 && audit.stage==WaterRefractionReplayStage::OriginalColorNonfinite && audit.draws==1 &&
            point.packet==WaterRefractionPacket{},"nonfinite original storage distinguished from clone coverage");
        glDrawArrays(GL_TRIANGLES,0,6);restored();
        std::cout<<"[PASS] Minimal GL shared projection v7: independent12-pass body color/packet audit, unequal-depth/non-discrepant fixtures, no export modes/native admission, stale success reset, strict16-pass original-body projection, exact own-Z gates, rejected replay subchecks and state restoration"<<std::endl;
        point.complete=true;draws=0;
        require(!minimal.observeRefraction(9,7,[&]{++draws;},point) && draws==1 && !point.complete &&
            point.packet==WaterRefractionPacket{},"missing clone draw rejects before publishing refraction, transactional output");restored();
        require(!minimal.observeRefraction(width,0,[]{},point) && !point.complete,"minimal refraction pixel bound");restored();
        require(!minimal.observeRefraction(1,1,[&]{glDrawArrays(GL_TRIANGLES,0,6);},point) && !point.complete,
            "minimal refraction rejects pre-water occlusion");restored();
        glEnable(GL_BLEND);require(!minimal.observeRefraction(9,7,[]{},point),"minimal blend rejection");glDisable(GL_BLEND);restored();
        glEnable(GL_FRAMEBUFFER_SRGB);require(!minimal.observeRefraction(9,7,[]{},point),"minimal sRGB conversion unsupported");
        glDisable(GL_FRAMEBUFFER_SRGB);restored();
        glColorMask(GL_FALSE,GL_TRUE,GL_TRUE,GL_TRUE);
        require(!minimal.observeRefraction(9,7,[]{},point),"minimal partial color mask rejection");
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);restored();
        glViewport(0,0,width-1,height);require(!minimal.observeRefraction(9,7,[]{},point),"minimal changed viewport rejection");
        glViewport(0,0,width,height);restored();
        glScissor(0,0,2,2);require(!minimal.observeRefraction(9,7,[]{},point),"minimal original scissor exclusion");
        glScissor(0,0,width,height);restored();
        require(!minimal.prepare(true),"minimal owner cannot reuse stale snapshot");restored();
        std::cout<<"[PASS] Minimal GL refraction: six passes, exact GPU-converted FP16 original color, independent depth/guard oracle, transactional rejection and full state restoration"<<std::endl;
    }
    // Restore the exact pre-water fixture, not the production depth written by the minimal test.
    api.glActiveTexture(GL_TEXTURE3);texture(5,GL_DEPTH_COMPONENT24,width,height,GL_DEPTH_COMPONENT,depth.data());
    glBindTexture(GL_TEXTURE_2D,textures[3]);glClear(GL_COLOR_BUFFER_BIT);restored();
    {
        WaterGLTermReplay<Api> replay(api);
        const bool prepared=replay.prepare();
        if(!prepared) std::cerr<<"GL diagnostic preparation stage: "<<replay.stage()<<std::endl;
        require(prepared,"prepare cloned actual production water shader");
        if(!replay.vertexReady()) std::cerr<<"Vertex preparation stage: "<<replay.vertexStage()<<std::endl;
        require(replay.vertexReady(),"separate transform feedback clone links unchanged vertex shader");
        std::vector<WaterVertexObservation> feedback;
        GLuint priorFeedback=0,priorFeedbackBuffer=0;
        api.glGenTransformFeedbacks(1,&priorFeedback); api.glBindTransformFeedback(GL_TRANSFORM_FEEDBACK,priorFeedback);
        api.glGenBuffers(1,&priorFeedbackBuffer); api.glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,priorFeedbackBuffer);
        api.glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER,256,nullptr,GL_STREAM_READ);
        api.glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER,0,priorFeedbackBuffer);
        const auto feedbackRestored=[&] {
            GLint object=0,buffer=0; glGetIntegerv(GL_TRANSFORM_FEEDBACK_BINDING,&object);
            glGetIntegerv(GL_TRANSFORM_FEEDBACK_BUFFER_BINDING,&buffer);
            require(object==GLint(priorFeedback) && buffer==GLint(priorFeedbackBuffer) && !glIsEnabled(GL_RASTERIZER_DISCARD),
                "feedback transaction restores nondefault object/buffer/discard"); restored(); };
        require(replay.captureVertices(6,[&]{glDrawArrays(GL_TRIANGLES,0,6);},feedback) && feedback.size()==6,
            "bounded triangle feedback count and layout are verified");
        for(unsigned i=0;i<6;++i) {
            require(feedback[i].clip[0]==vertices[i*3] && feedback[i].clip[1]==vertices[i*3+1] &&
                feedback[i].clip[2]==0 && feedback[i].clip[3]==1 && feedback[i].reference[0]==vertices[i*3] &&
                feedback[i].reference[1]==vertices[i*3+1] && feedback[i].reference[2]==1,
                "feedback follows actual vertex position/reference in emitted order");
            const auto waves=waterVertexWaveCoordinates(feedback[i]);
            const float x=vertices[i*3],y=vertices[i*3+1];
            const std::array<float,6> expected{{.2f+x*.13f,.3f+y*.11f,.2f+x*.26f,
                .3f+y*.22f,.4f+x*.39f,.5f+y*.33f}};
            for(unsigned c=0;c<6;++c) require(std::abs(waves[c]-expected[c])<.000001f,
                "private feedback exports six independently authored wave coordinates in production packing");
        }
        feedbackRestored();
        // Real failing live frame had 69,120 emitted vertices across eight
        // draws. Use a small valid vertex buffer and a large indexed stream,
        // not an out-of-range glDrawArrays fixture.
        GLint priorElementBuffer=0; glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING,&priorElementBuffer);
        GLuint largeIndexBuffer=0; api.glGenBuffers(1,&largeIndexBuffer);
        api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,largeIndexBuffer);
        std::vector<GLushort> largeIndices(69120);
        for(std::size_t i=0;i<largeIndices.size();++i) largeIndices[i]=GLushort(i%6);
        api.glBufferData(GL_ELEMENT_ARRAY_BUFFER,largeIndices.size()*sizeof(GLushort),largeIndices.data(),GL_STATIC_DRAW);
        require(replay.captureVertices(largeIndices.size(),[&]{glDrawElements(GL_TRIANGLES,GLsizei(largeIndices.size()),GL_UNSIGNED_SHORT,nullptr);},feedback)
            && feedback.size()==largeIndices.size(),"live-size indexed feedback captures all 69120 emitted vertices without truncation");
        for(std::size_t i=0;i<feedback.size();++i) {
            const unsigned inputVertex=unsigned(largeIndices[i]);
            require(feedback[i].clip[0]==vertices[inputVertex*3] && feedback[i].clip[1]==vertices[inputVertex*3+1] &&
                feedback[i].reference[0]==vertices[inputVertex*3] && feedback[i].reference[1]==vertices[inputVertex*3+1],
                "large indexed feedback preserves every emitted vertex's clip and reference order");
        }
        api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,priorElementBuffer); api.glDeleteBuffers(1,&largeIndexBuffer);
        feedbackRestored();
        require(!replay.captureVertices(3,[&]{glDrawArrays(GL_TRIANGLES,0,0);},feedback) && feedback.empty(),
            "feedback count mismatch clears output rather than publishing stale vertices"); feedbackRestored();
        require(!replay.captureVertices(waterVertexProbeBound+3,[]{},feedback) && feedback.empty(),
            "feedback allocation bound rejects before drawing"); feedbackRestored();
        GLuint occupiedQuery=0; api.glGenQueries(1,&occupiedQuery);
        api.glBeginQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN,occupiedQuery);
        bool called=false;
        require(!replay.captureVertices(6,[&]{called=true;},feedback) && !called && feedback.empty(),
            "active feedback query rejects before drawing without ending caller query");
        GLint activeQuery=0; api.glGetQueryiv(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN,GL_CURRENT_QUERY,&activeQuery);
        require(activeQuery==GLint(occupiedQuery),"caller feedback query survives rejection");
        api.glEndQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN); api.glDeleteQueries(1,&occupiedQuery); feedbackRestored();
        glEnable(GL_RASTERIZER_DISCARD);
        require(replay.captureVertices(6,[&]{glDrawArrays(GL_TRIANGLES,0,6);},feedback) && glIsEnabled(GL_RASTERIZER_DISCARD),
            "feedback restores already-enabled rasterizer discard"); glDisable(GL_RASTERIZER_DISCARD);
        GLint originalFeedback=1; api.glGetProgramiv(program,GL_TRANSFORM_FEEDBACK_VARYINGS,&originalFeedback);
        require(originalFeedback==0,"original linked program never acquires feedback varyings");
        api.glBindTransformFeedback(GL_TRANSFORM_FEEDBACK,0); api.glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,0);
        api.glDeleteTransformFeedbacks(1,&priorFeedback); api.glDeleteBuffers(1,&priorFeedbackBuffer);
        restored(); glDrawArrays(GL_TRIANGLES,0,6);
        std::vector<float> beforeColor(width*height*4),beforeDepth(width*height);
        const auto readProduction=[&](std::vector<float>& c,std::vector<float>& d) {
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
            glPixelStorei(GL_PACK_ALIGNMENT,1); glPixelStorei(GL_PACK_ROW_LENGTH,0);
            glPixelStorei(GL_PACK_SKIP_ROWS,0); glPixelStorei(GL_PACK_SKIP_PIXELS,0);
            glBindTexture(GL_TEXTURE_2D,textures[4]); glGetTexImage(GL_TEXTURE_2D,0,GL_RGBA,GL_FLOAT,c.data());
            glBindTexture(GL_TEXTURE_2D,textures[5]); glGetTexImage(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT,GL_FLOAT,d.data());
            glBindTexture(GL_TEXTURE_2D,textures[3]); api.glBindBuffer(GL_PIXEL_PACK_BUFFER,buffers[2]);
            glPixelStorei(GL_PACK_ALIGNMENT,8); glPixelStorei(GL_PACK_ROW_LENGTH,19);
            glPixelStorei(GL_PACK_SKIP_ROWS,2); glPixelStorei(GL_PACK_SKIP_PIXELS,3);
        };
        readProduction(beforeColor,beforeDepth); restored();
        WaterProductionTermObservation observed;
        require(replay.observe(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},observed),"observe private same-pixel GL terms");
        if(!replay.reconstructionReady()) std::cerr<<"Reconstruction preparation stage: "<<replay.reconstructionStage()<<std::endl;
        require(replay.reconstructionReady(),"separate full-expression reconstruction program prepared");
        WaterReconstructionObservation reconstruction;
        require(replay.observeReconstruction(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},reconstruction) && reconstruction.valid(),
            "full-expression provider inputs and outputs are finite and covered");
        restored();
        for(unsigned c=0;c<3;++c) require(std::abs(reconstruction.color[c]-observed.color[c])<1e-6f,
            "instrumented reconstruction color agrees with untouched private program");
        for(unsigned sample=0;sample<2;++sample) {
            const auto& p=reconstruction.packet;
            require(std::abs(p[sample][3]-p[2][sample*2]/p[2][sample*2+1])<1e-6f &&
                std::abs(p[sample][2]-(observed.refraction[2][sample*2]*2-1))<1e-6f,
                "actual provider multiply/divide and sampled depth agree with independent refraction exports");
        }
        require(std::abs(reconstruction.packet[3][3]-observed.refraction[3][0])<1e-6f &&
            reconstruction.packet[3][3]==reconstruction.packet[4][2],
            "interpolated water Z exported without changing guard arithmetic");
        require(reconstruction.coordinatesComplete && validWaterCoordinatePacket(reconstruction.coordinates),
            "actual private GL shader exports all finite staged coordinate planes");
        require(reconstruction.rasterPositionComplete &&
            reconstruction.rasterPosition==std::array<float,4>{9.5f,7.5f,.5f,1},
            "GL raster export retains actual pixel center, depth and reciprocal W for identity projection");
        require(replay.rawRasterReady(),"independent raw-output clone links unchanged providers and vertex shader");
        WaterRawRasterObservation rawRaster;
        require(replay.observeRawRaster(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},rawRaster) &&
            rawRaster.valid(9,7) && rawRaster.color==observed.color &&
            rawRaster.position==std::array<float,4>{9.5f,7.5f,.5f,1},
            "minimal raw export preserves exact term-clone RGBA and actual identity raster position");
        for(unsigned c=0;c<3;++c) require(rawRaster.reference[c]==reconstruction.coordinates[0][c],
            "raw varying is measured without quotient/provider rewriting");
        require(replay.ownershipReady(),"separate actual GL fragment ownership clone links");
        std::string ownerSource,rejectedOwner;
        require(waterTermReplayFragment("#define TRANSPARENT_WATER 1\n"+mainSource,ownerSource,
            false,false,false,false,false,true) && ownerSource.find("gl_PrimitiveID")!=std::string::npos &&
            !waterTermReplayFragment(mainSource,rejectedOwner,true,false,false,false,false,true) && rejectedOwner.empty(),
            "fragment ownership adds only private output and rejects mixed instrumentation");
        // Two indexed draws use the same geometry/color. Primitive IDs must
        // restart per draw; mapping must use each ORIGINAL draw's index range.
        GLint originalElementBuffer=0; glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING,&originalElementBuffer);
        GLuint ownerIndexBuffer=0; api.glGenBuffers(1,&ownerIndexBuffer);
        api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,ownerIndexBuffer);
        const GLushort ownerIndices[12]={0,1,2,3,4,5,0,1,2,3,4,5};
        api.glBufferData(GL_ELEMENT_ARRAY_BUFFER,sizeof(ownerIndices),ownerIndices,GL_STATIC_DRAW);
        std::vector<WaterDraw> ownerRanges(2);
        for(unsigned d=0;d<2;++d) { ownerRanges[d].firstIndex=d*6; ownerRanges[d].indexCount=6; }
        const auto indexedOwnerDraw=[&](const auto& bind) {
            for(unsigned d=0;d<2;++d) {
                if(!bind(d)) return false;
                glDrawElements(GL_TRIANGLES,6,GL_UNSIGNED_SHORT,reinterpret_cast<const void*>(std::uintptr_t(d*6*sizeof(GLushort))));
            }
            return true;
        };
        WaterGLFragmentOwnershipObservation glOwnership;
        WaterFragmentOwnership decodedOwner;
        for(unsigned equal=0;equal<2;++equal) {
            glDepthFunc(equal?GL_LEQUAL:GL_LESS);
            require(replay.observeOwnership(9,7,ownerRanges,indexedOwnerDraw,glOwnership) &&
                admitWaterGLFragmentOwnership(glOwnership,rawRaster,observed.color,9,7,decodedOwner) &&
                decodedOwner.draw==equal && decodedOwner.localPrimitive==1 && decodedOwner.primitive==equal*2+1,
                "actual fragment ID resets for each indexed draw; unchanged color does not choose owner");
            restored();
            std::cout<<"[PASS] GLFragmentOwnership draw="<<decodedOwner.draw<<" local="<<decodedOwner.localPrimitive
                <<" global="<<decodedOwner.primitive<<" depth="<<(equal?"LEQUAL":"LESS")
                <<" exactRGBAReferencePosition=1 exactOriginalStoredRGBA=1 originalStateRestored=1"<<std::endl;
        }
        glDepthFunc(GL_LESS);
        for(unsigned mutation=0;mutation<11;++mutation) {
            auto invalid=glOwnership;
            if(mutation==0) invalid.raster.color[3]=std::nextafter(invalid.raster.color[3],1.f);
            if(mutation==1) invalid.raster.reference[0]=std::nextafter(invalid.raster.reference[0],1.f);
            if(mutation==2) invalid.raster.position[3]=std::nextafter(invalid.raster.position[3],2.f);
            if(mutation==3) invalid.packet[0]+=.5f;
            if(mutation==4) invalid.packet[1]=3;
            if(mutation==5) invalid.packet[2]=3;
            if(mutation==6) invalid.packet[3]=3;
            if(mutation==7) invalid.draws[1].firstIndex=3;
            if(mutation==8) invalid.storedColor[3]=std::nextafter(invalid.storedColor[3],1.f);
            if(mutation==9) invalid.originalColor[0]=std::numeric_limits<float>::quiet_NaN();
            if(mutation==10) invalid.storageFormat=GL_SRGB8_ALPHA8;
            require(!admitWaterGLFragmentOwnership(invalid,rawRaster,observed.color,9,7,decodedOwner) && !decodedOwner.complete,
                "ownership color/coordinate/range/identity mutation fails closed");
        }
        require(waterGLDrawRangesMatch(ownerRanges,ownerRanges),"same native and GL ranges admit mapping");
        auto alteredRanges=ownerRanges; alteredRanges[1].indexCount=3;
        require(!waterGLDrawRangesMatch(ownerRanges,alteredRanges),"different native draw extent rejects mapping");
        require(!replay.observeOwnership(9,7,ownerRanges,[](const auto& bind){return bind(1);},glOwnership) && !glOwnership.complete,
            "out-of-order draw mapping clears previous successful observation"); restored();
        require(!replay.observeOwnership(9,7,ownerRanges,[](const auto& bind){return bind(0);},glOwnership) && !glOwnership.complete,
            "incomplete draw mapping fails closed"); restored();
        require(!replay.observeOwnership(9,7,ownerRanges,[](const auto& bind){return bind(0) && bind(1);},glOwnership) && !glOwnership.complete,
            "uncovered pixel sentinel fails closed even with complete mapping"); restored();
        require(!replay.observeOwnership(width,0,ownerRanges,indexedOwnerDraw,glOwnership) && !glOwnership.complete,
            "ownership outside original viewport rejects"); restored();
        glEnable(GL_PRIMITIVE_RESTART);
        require(!replay.observeOwnership(9,7,ownerRanges,indexedOwnerDraw,glOwnership) && !glOwnership.complete,
            "restart would invalidate local primitive mapping and is rejected"); glDisable(GL_PRIMITIVE_RESTART); restored();
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_FALSE);
        require(!replay.observeOwnership(9,7,ownerRanges,indexedOwnerDraw,glOwnership) && !glOwnership.complete,
            "partial original RGBA write mask rejects, not silently filled with clone alpha");
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); restored();
        glEnable(GL_COLOR_LOGIC_OP);
        require(!replay.observeOwnership(9,7,ownerRanges,indexedOwnerDraw,glOwnership) && !glOwnership.complete,
            "logic operation would invalidate storage color admission and is rejected");
        glDisable(GL_COLOR_LOGIC_OP); restored();
        api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,originalElementBuffer); api.glDeleteBuffers(1,&ownerIndexBuffer);
        std::vector<float> ownerAfterColor(width*height*4),ownerAfterDepth(width*height);
        readProduction(ownerAfterColor,ownerAfterDepth); restored();
        require(ownerAfterColor==beforeColor && ownerAfterDepth==beforeDepth,
            "private owner probes and rejection paths preserve every original color/depth value");
        std::cout<<"[PASS] GLFragmentOwnership exact whole production color/depth, eleven negative mutations,"
            " draw mismatch, order/count/uncovered/bounds/restart/mask/logic failures and state restoration"<<std::endl;
        for(GLint storageFormat:{GL_RGBA32F,GL_RGBA8}) {
            // Existing production fixture above exercises RGBA16F. Fresh
            // clones also compare converted 32F/UNorm RGBA, including alpha.
            glBindTexture(GL_TEXTURE_2D,textures[4]);
            glTexImage2D(GL_TEXTURE_2D,0,storageFormat,width,height,0,GL_RGBA,GL_FLOAT,nullptr);
            glBindTexture(GL_TEXTURE_2D,textures[3]); glDepthFunc(GL_LEQUAL);
            WaterGLTermReplay<Api> storageReplay(api);
            require(storageReplay.prepare() && storageReplay.ownershipReady(),"fresh supported storage probe prepared");
            restored(); glDrawArrays(GL_TRIANGLES,0,6);
            std::vector<WaterDraw> singleRange(1); singleRange[0].indexCount=6;
            WaterGLFragmentOwnershipObservation storageOwner; WaterRawRasterObservation storageRaw;
            require(storageReplay.observeRawRaster(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},storageRaw) &&
                storageReplay.observeOwnership(9,7,singleRange,[&](const auto& bind) {
                    if(!bind(0)) return false; glDrawArrays(GL_TRIANGLES,0,6); return true;
                },storageOwner) && storageOwner.storageFormat==std::uint32_t(storageFormat) &&
                admitWaterGLFragmentOwnership(storageOwner,storageRaw,observed.color,9,7,decodedOwner) &&
                decodedOwner.primitive==1 && decodedOwner.draw==0 && decodedOwner.localPrimitive==1,
                "actual GPU storage conversion matches original stored RGBA exactly at different precisions"); restored();
            std::cout<<"[PASS] GLFragmentOwnership storageFormat="<<storageFormat
                <<" exactOriginalStoredRGBA=1 owner=1,0,1 originalStateRestored=1"<<std::endl;
        }
        glDepthFunc(GL_LESS);
        // Restore original fixture target precision for the nonfocused suite.
        glBindTexture(GL_TEXTURE_2D,textures[4]);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA16F,width,height,0,GL_RGBA,GL_FLOAT,beforeColor.data());
        glBindTexture(GL_TEXTURE_2D,textures[3]); restored();
#ifdef FIREDODO_WATER_GL_OWNERSHIP_FOCUSED_TEST
        return 0;
#endif
        WaterReflectionObservation reflection;
        require(replay.reflectionReady() && replay.observeReflection(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},reflection) &&
            reflection.valid() && reflection.color==observed.color && reflection.packet[4]==observed.terms.reflection &&
            reflection.packet[1][3]==2 && reflection.packet[5][0]==0 && reflection.packet[5][1]==0,
            "independent reflection provider clone exact RGBA/term and duplicate IDs through full water main");
        restored();
        // Separate retired clones copy fresh authored matrices; no extra VS
        // outputs or geometry stages are introduced for this measurement.
        // The production fixture has already drawn water at .5. These fresh
        // clones snapshot that depth; permit its equal-depth plane privately.
        GLint rasterDepthFunction=0; glGetIntegerv(GL_DEPTH_FUNC,&rasterDepthFunction);
        glDepthFunc(GL_LEQUAL);
        for(unsigned variant=0;variant<2;++variant) {
            std::array<float,16> rasterMatrix{};
            std::copy(matrix,matrix+16,rasterMatrix.begin());
            if(variant==0) {
                rasterMatrix[0]=rasterMatrix[5]=rasterMatrix[10]=rasterMatrix[15]=4;
            } else { rasterMatrix[3]=.3f; rasterMatrix[7]=.1f; }
            api.glUniformMatrix4fv(loc("testMatrix"),1,GL_FALSE,rasterMatrix.data());
            WaterGLTermReplay<Api> rasterReplay(api);
            require(rasterReplay.prepare() && rasterReplay.reconstructionReady(),"fresh constant/varying-W raster clone");
            WaterReconstructionObservation measured;
            for(unsigned repeat=0;repeat<2;++repeat) {
                WaterProductionTermObservation baseline;
                require(rasterReplay.observe(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},baseline) &&
                    rasterReplay.observeRawRaster(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},rawRaster) &&
                    rawRaster.color==baseline.color,"constant/varying-W raw clone exact RGBA across private-target reuse");
                require(rasterReplay.observeReconstruction(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},measured) &&
                    measured.rasterPositionComplete,"GL raw raster packet survives retired target reuse");
                const double expected=variant==0?.25:
                    1.-double(.3f)*((9.5/double(width))*2-1)-double(.1f)*((7.5/double(height))*2-1);
                require(measured.rasterPosition[0]==9.5f && measured.rasterPosition[1]==7.5f &&
                    measured.rasterPosition[2]==.5f && std::abs(double(measured.rasterPosition[3])-expected)<.0001,
                    "actual GL reciprocal W matches independent projective-plane oracle, not native harmonic W");
                require(rawRaster.position==measured.rasterPosition,"independent raw hardware-position export matches projective fixture");
                WaterGLInterpolationObservation interpolation;
                require(rasterReplay.observeInterpolation(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},interpolation) &&
                    interpolation.color==baseline.color && interpolation.reference==rawRaster.reference &&
                    interpolation.position==rawRaster.position && waterInterpolationUV(interpolation.wave)==
                    std::array<float,6>{baseline.waves[0][0],baseline.waves[0][1],baseline.waves[0][2],baseline.waves[0][3],baseline.waves[1][0],baseline.waves[1][1]},
                    "private linear exports retain exact fresh color/reference/position and all six perspective UVs");
                require(std::abs(double(interpolation.linear[1][2])-expected)<.0001 && interpolation.linear[1][3]==0,
                    "constant/varying-W GPU linear denominator matches independent projective-plane oracle");
                const auto freshUV=waterInterpolationUV(interpolation.wave);
                for(unsigned c=0;c<6;++c) {
                    const double numerator=c<4?interpolation.linear[0][c]:interpolation.linear[1][c-4];
                    require(std::abs(numerator/interpolation.linear[1][2]-freshUV[c])<.00001,
                        "GPU linear numerator/denominator reconstruct perspective UV on controlled projective plane");
                }
                restored();
                require(!rasterReplay.observeInterpolation(width,0,[]{},interpolation) && !interpolation.complete,
                    "linear export rejects bounds without stale publication");
                for(unsigned c=0;c<3;++c) require(std::abs(rawRaster.reference[c]-measured.coordinates[0][c])<1e-6f,
                    "constant/varying-W raw reference fixture agrees without staging rewrites");
                restored();
            }
            require(!rasterReplay.observeReconstruction(width,0,[]{},measured) &&
                !measured.rasterPositionComplete && measured.rasterPosition==std::array<float,4>{},
                "invalid sparse raster request clears old publication");
        }
        glDepthFunc(rasterDepthFunction);
        api.glUniformMatrix4fv(loc("testMatrix"),1,GL_FALSE,matrix); restored();
        std::array<float,4> vertexColor{},vertexReference{};
        require(replay.observeVertexClone(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},vertexColor,vertexReference),
            "fresh fragment observation from feedback-linked clone");
        for(unsigned c=0;c<3;++c) require(vertexColor[c]==observed.color[c] &&
            vertexReference[c]==reconstruction.coordinates[0][c],"feedback clone exact color/reference gate");
        restored();
        const auto vertexModel=waterVertexInterpolationModel(feedback,width,height,9,7,8);
        require(vertexModel.complete,"feedback raster model finds unambiguous interior primitive");
        for(unsigned c=0;c<3;++c) require(std::abs(vertexModel.reference[c]-vertexReference[c])<1e-6,
            "independent snapped feedback interpolation matches GL fragment fixture");
        require(!replay.observeVertexClone(width,0,[]{},vertexColor,vertexReference) && vertexColor==std::array<float,4>{},
            "vertex clone invalid bounds clear transaction"); restored();
        const auto& coordinates=reconstruction.coordinates;
        const float coordinateDistance=std::sqrt(coordinates[0][0]*coordinates[0][0]*4+
            coordinates[0][1]*coordinates[0][1]*4+4);
        require(coordinates[0][2]==1 && std::abs(coordinates[0][3]-coordinateDistance)<1e-6f &&
            std::abs(coordinates[2][3]-std::sqrt(coordinateDistance))<1e-6f,
            "GL coordinate reference divisor and raw distance agree with independent vertex fixture");
        for(unsigned axis=0;axis<2;++axis) {
            const float raw=(observed.waves[2][axis]+observed.waves[3][axis]*.4f+observed.waves[4][axis]*.6f)*.5f;
            const float quotient=coordinates[0][axis]/coordinates[0][2];
            const float numerator=raw*3*refScale,offset=numerator/std::max(std::sqrt(coordinateDistance),1.f)*2;
            require(std::abs(coordinates[1][axis]-quotient)<1e-6f &&
                std::abs(coordinates[1][axis+2]-(quotient*.5f+.5f))<1e-6f &&
                std::abs(coordinates[1][axis+2]-observed.refraction[0][axis])<1e-6f &&
                std::abs(coordinates[2][axis]-raw)<1e-6f &&
                std::abs(coordinates[3][axis]-numerator)<1e-6f &&
                std::abs(coordinates[3][axis+2]-offset)<1e-6f &&
                std::abs(coordinates[4][axis]-(coordinates[1][axis+2]+offset))<1e-6f,
                "GL staged quotient, scale, weighted wave, numerator, offset and unclamped sum match independent equations");
        }
        require(observed.projectionControl && validWaterProjectionInputs(observed.projectionInputs) &&
            validWaterProjectionSamples(observed.projectionSamples),"shared literal projection control is finite and covered");
        for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column)
            require(observed.projectionMatrix[row*4+column]==inverse[column*4+row],
                "projection control owns actual active GL inverse uniform in native row-major order");
        for(unsigned sample=0;sample<3;++sample) {
            const auto& input=observed.projectionInputs[sample]; const auto& output=observed.projectionSamples[sample];
            const float ndc=input[2]*2-1;
            require(input[0]==observed.depthInputs[sample][0] && input[1]==observed.depthInputs[sample][1] &&
                input[2]==observed.depthSamples[sample][0] && output[0]==ndc &&
                output[1]==-3.125f+ndc*.125f && output[2]==1 && output[3]==output[1],
                "GL controls retain literal UV/depth, signed NDC and actual helper divide with copied nonidentity matrix");
        }
        restored(); const auto offset=(7*width+9)*4;
        require(observed.depthControl && observed.depthFormat==GL_DEPTH_COMPONENT24 &&
            observed.depthWidth==width && observed.depthHeight==height &&
            validWaterDepthInputs(observed.depthInputs,width,height) && validWaterDepthSamples(observed.depthSamples),
            "actual D24 scene format, extent and literal sample/fetch controls observed");
        for(unsigned sample=0;sample<3;++sample)
            require(observed.depthSamples[sample][0]==observed.depthSamples[sample][1],
                "nearest literal depth sample equals exact GL texel fetch away from boundaries");
        WaterLiteralDepthObservation literal;
        literal.inputs=observed.depthInputs; literal.format=observed.depthFormat;
        literal.width=width; literal.height=height;
        literal.sampler={WaterSceneFilter::Point,WaterSceneAddress::Repeat,WaterSceneAddress::Repeat};
        const auto literalRequest=literal;
        require(replay.observeLiteralDepth(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},literal) &&
            literal.valid() && literal.inputs==literalRequest.inputs && literal.samples==observed.depthSamples,
            "reverse-input GL control agrees with existing literal depth modes and preserves inputs");
        restored();
        auto rejectedLiteral=literalRequest; ++rejectedLiteral.format;
        require(!replay.observeLiteralDepth(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},rejectedLiteral) &&
            !rejectedLiteral.complete && rejectedLiteral.samples==WaterDepthSamples{},
            "reverse-input GL rejects mismatched source format transactionally"); restored();
        rejectedLiteral=literalRequest; rejectedLiteral.sampler.filter=WaterSceneFilter::Linear;
        require(!replay.observeLiteralDepth(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},rejectedLiteral) && !rejectedLiteral.complete,
            "reverse-input GL rejects changed sampler metadata"); restored();
        rejectedLiteral=literalRequest; rejectedLiteral.inputs[0][2]=float(width);
        require(!replay.observeLiteralDepth(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},rejectedLiteral),
            "reverse-input GL rejects out-of-range explicit texel"); restored();
        api.glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D,textures[5]); api.glActiveTexture(GL_TEXTURE3);
        rejectedLiteral=literalRequest;
        require(!replay.observeLiteralDepth(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},rejectedLiteral) && !rejectedLiteral.complete,
            "reverse-input GL rejects a different depth texture with identical format and extent");
        api.glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D,textures[2]); api.glActiveTexture(GL_TEXTURE3); restored();
        rejectedLiteral=literalRequest;
        require(!replay.observeLiteralDepth(1,1,[&]{glDrawArrays(GL_TRIANGLES,0,6);},rejectedLiteral) && !rejectedLiteral.complete,
            "reverse-input GL preserves pre-water occlusion rather than fabricating samples"); restored();
        WaterTermPairError pair;
        const std::array<float,3> measured={beforeColor[offset],beforeColor[offset+1],beforeColor[offset+2]};
        require(compareWaterTermPair(observed,observed.terms,measured,.0005f,pair),
            "actual shader term modes reconstruct mode-zero and measured FP16 production color");
        require(observed.terms.direct[0]>.001f && observed.terms.reflection[2]>0 && observed.terms.refraction[3]==1,
            "array uniforms, integer/bool uniforms, UBO binding and unweighted term packet are observed");
        WaterDirectFactorError factors;
        require(compareWaterDirectFactors(observed,observed.terms,observed.directFactors,factors) &&
            observed.directFactors[3]==testShadow &&
            std::abs(observed.directFactors[0]-.8f*tint[3]*float(knobs[0])*(1+testRoughness)*probe[0]*probe[4])<1e-6f,
            "actual water main exports independent unshadowed light and copied shadow-provider scalar");
        WaterHighlightError highlight;
        require(compareWaterHighlight(observed,observed.highlight,observed.directFactors,highlight) &&
            highlight.normal==std::array<float,3>{} && highlight.bareRed==0 &&
            highlight.nativeAtmosphereRedKnown && std::abs(highlight.atmosphereRedDelta)<1e-6f &&
            std::abs(observed.highlight[3]-.8f*tint[3]*float(knobs[0])*(1+testRoughness))<1e-6f &&
            std::abs(observed.atmosphere[0]-probe[0]*probe[4])<1e-6f &&
            observed.atmosphere[3]==testRoughness,
            "actual normal and pre-atmosphere BRDF export reconstruct copied lighting/roughness inputs");
        const float waveLength=std::sqrt(.1f*.1f+.1f*.1f+1.f);
        const std::array<float,3> expectedNormal={.1f/waveLength,-.1f/waveLength,1.f/waveLength};
        for(unsigned c=0;c<3;++c)
            require(std::abs(observed.highlight[c]-expectedNormal[c])<1e-5f,
                "actual direct normal matches independent constant-wave texture oracle");
        const float ndcX=2*(9.5f/width)-1,ndcY=2*(7.5f/height)-1;
        require(validWaterWavePacket(observed.waves) &&
            std::abs(observed.waves[0][0]-(.2f+ndcX*.13f))<1e-6f &&
            std::abs(observed.waves[0][1]-(.3f+ndcY*.11f))<1e-6f &&
            std::abs(observed.waves[1][0]-(.4f+ndcX*.39f))<1e-6f &&
            std::abs(observed.waves[1][1]-(.5f+ndcY*.33f))<1e-6f &&
            observed.waves[3][3]==1 && observed.waves[4][3]==5,
            "actual wave exports preserve independent UV and flattening fixture");
        for(unsigned wave=0;wave<3;++wave) for(unsigned c=0;c<3;++c)
            require(std::abs(observed.waves[wave+2][c]-(bump[c]*2-1))<1e-6f,
                "actual shader exports each decoded wave before normalization");
        require(validWaterSamplingPacket(observed.sampling),"actual GL sampling packet is finite with explicit coverage marker");
        require(validWaterExplicitPacket(observed.explicitInputs) && validWaterExplicitPacket(observed.explicitSamples),
            "GL literal UV/LOD control is finite with explicit coverage");
        for(const auto& wave:observed.explicitSamples) for(unsigned c=0;c<3;++c)
            require(std::abs(wave[c]-(bump[c]*2-1))<1e-6f,"GL negative LOD samples base content explicitly");
        SkyTextureSnapshot normalSnapshot;
        require(captureSkyTexture2D(api,textures[0],0,true,SkyTextureRole::Environment,textures[0],
            normalSnapshot)==SkyTextureCheck::Ready,"capture existing normal source for reverse literal control");
        WaterNormalControlSource normalSource;
        require(makeWaterNormalControlSource(normalSnapshot,normalSource),"lightweight normal source metadata");
        auto normalRequest=observed.explicitInputs;
        normalRequest[2][0]=13.0969601f; normalRequest[2][1]=40.3422623f; normalRequest[2][2]=2.8359375f;
        const auto normalRequestBefore=normalRequest;
        WaterExplicitSamples normalSamples{};
        require(replay.observeLiteralNormal(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},normalSource,normalRequest,normalSamples) &&
            normalRequest==normalRequestBefore && validWaterExplicitPacket(normalSamples),
            "reverse GL normal control preserves literal native UV/LOD bits and returns covered samples"); restored();
        for(const auto& wave:normalSamples) for(unsigned c=0;c<3;++c)
            require(std::abs(wave[c]-(bump[c]*2-1))<1e-6f,"reverse literal normal returns independent constant-wave oracle");
        auto badNormalSource=normalSource; ++badNormalSource.resource;
        require(!replay.observeLiteralNormal(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},badNormalSource,normalRequest,normalSamples) &&
            normalSamples==WaterExplicitSamples{},"reverse normal rejects wrong texture identity transactionally"); restored();
        badNormalSource=normalSource; badNormalSource.format=SkyTextureFormat::LinearRGBA8;
        require(!replay.observeLiteralNormal(9,7,[]{},badNormalSource,normalRequest,normalSamples),
            "reverse normal rejects mismatched source format"); restored();
        badNormalSource=normalSource; badNormalSource.filter=SkyTextureFilter::Linear;
        require(!replay.observeLiteralNormal(9,7,[]{},badNormalSource,normalRequest,normalSamples),
            "reverse normal rejects changed source filter"); restored();
        auto badNormalInput=normalRequest; badNormalInput[0][2]=std::numeric_limits<float>::infinity();
        require(!replay.observeLiteralNormal(9,7,[]{},normalSource,badNormalInput,normalSamples),
            "reverse normal rejects nonfinite literal LOD"); restored();
        api.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,textures[1]); api.glActiveTexture(GL_TEXTURE3);
        require(!replay.observeLiteralNormal(9,7,[]{},normalSource,normalRequest,normalSamples),
            "reverse normal rejects rebound live sampler unit");
        api.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,textures[0]);
        glTexParameterf(GL_TEXTURE_2D,0x84fe,2); api.glActiveTexture(GL_TEXTURE3);
        require(!replay.observeLiteralNormal(9,7,[]{},normalSource,normalRequest,normalSamples),
            "reverse normal rejects anisotropic policy without modifying it");
        api.glActiveTexture(GL_TEXTURE0); glTexParameterf(GL_TEXTURE_2D,0x84fe,1); api.glActiveTexture(GL_TEXTURE3); restored();
        GLuint normalSampler=0; api.glGenSamplers(1,&normalSampler); api.glBindSampler(0,normalSampler);
        require(!replay.observeLiteralNormal(9,7,[]{},normalSource,normalRequest,normalSamples),
            "reverse normal rejects sampler objects");
        api.glBindSampler(0,0); api.glDeleteSamplers(1,&normalSampler); restored();
        require(!replay.observeLiteralNormal(1,1,[&]{glDrawArrays(GL_TRIANGLES,0,6);},normalSource,normalRequest,normalSamples) &&
            normalSamples==WaterExplicitSamples{},"reverse normal rejects pre-water occlusion"); restored();
        require(!replay.observeLiteralNormal(width,0,[]{},normalSource,normalRequest,normalSamples),
            "reverse normal rejects pixel bounds"); restored();
        for(unsigned wave=0;wave<3;++wave) {
            const float slope=.02f*(wave+1);
            require(std::abs(observed.sampling[wave][0]-slope)<1e-6f &&
                std::abs(observed.sampling[wave][3]-slope)<1e-6f &&
                std::abs(observed.sampling[wave][1])<1e-6f && std::abs(observed.sampling[wave][2])<1e-6f,
                "actual GL derivatives match independent viewport and vertex-gradient oracle");
            const unsigned plane=3+wave/2,component=(wave%2)*2;
            require(observed.sampling[plane][component]==0 &&
                std::abs(observed.sampling[plane][component+1]-std::log2(slope))<.02f,
                "actual GL LOD query preserves base selection and negative implicit LOD");
        }
        require(validWaterRefractionPacket(observed.refraction) &&
            observed.refraction[2]==std::array<float,4>{1,-3,1,-3} &&
            observed.refraction[3]==std::array<float,4>{-2,1,1,1},
            "GL refraction reports actual depth, reconstructed Z, pre-scaled fade and retained guard");
        for(unsigned axis=0;axis<2;++axis) {
            const float uv=axis==0?9.5f/width:7.5f/height;
            const float distance=std::sqrt(ndcX*ndcX*4+ndcY*ndcY*4+4);
            const float wave=bump[axis]*2-1;
            const float warped=std::clamp(uv+wave*3*refScale/std::max(std::sqrt(distance),1.f)*2,0.f,.999f);
            require(std::abs(observed.refraction[0][axis]-uv)<1e-6f &&
                std::abs(observed.refraction[0][axis+2]-warped)<1e-6f &&
                std::abs(observed.refraction[1][axis]-warped)<1e-6f &&
                std::abs(observed.refraction[1][axis+2]-warped)<1e-6f &&
                std::abs(observed.refraction[4][axis]-(warped+(warped-uv)*.08f))<1e-6f &&
                std::abs(observed.refraction[4][axis+2]-(warped-(warped-uv)*.08f))<1e-6f,
                "GL reference, warp, final and chromatic UVs match independent fixture equations");
        }
        std::array<float,8> foregroundProbe{};
        std::copy(probe,probe+8,foregroundProbe.begin()); foregroundProbe[3]=-1.125f;
        api.glBindBuffer(GL_UNIFORM_BUFFER,buffers[0]);
        api.glBufferData(GL_UNIFORM_BUFFER,sizeof(foregroundProbe),foregroundProbe.data(),GL_STATIC_DRAW);
        std::array<float,16> foregroundInverse{};
        std::copy(inverse,inverse+16,foregroundInverse.begin()); foregroundInverse[14]=-1.125f;
        api.glUniformMatrix4fv(loc("inv_proj"),1,GL_FALSE,foregroundInverse.data());
        const auto drawWithInverse=[&](const float* values) {
            GLint activeProgram=0; glGetIntegerv(GL_CURRENT_PROGRAM,&activeProgram);
            api.glUniformMatrix4fv(api.glGetUniformLocation(activeProgram,"inv_proj"),1,GL_FALSE,values);
            glDrawArrays(GL_TRIANGLES,0,6);
        };
        require(replay.observe(9,7,[&]{drawWithInverse(foregroundInverse.data());},observed) &&
            validWaterRefractionPacket(observed.refraction) && observed.refraction[3][3]==2,
            "private GL refraction observes actual foreground fallback branch");
        for(unsigned axis=0;axis<2;++axis)
            require(observed.refraction[1][axis+2]==observed.refraction[0][axis] &&
                observed.refraction[4][axis]==observed.refraction[0][axis] &&
                observed.refraction[4][axis+2]==observed.refraction[0][axis],
                "fallback retains pre-guard warp evidence but samples all colors at reference UV");
        api.glBufferData(GL_UNIFORM_BUFFER,sizeof(probe),probe,GL_STATIC_DRAW);
        api.glUniformMatrix4fv(loc("inv_proj"),1,GL_FALSE,inverse);
        require(replay.observe(9,7,[&]{drawWithInverse(inverse);},observed),"restore private projection fixture after foreground control");
        const float perspectiveInverse[16]={1,0,0,0,0,1,0,0,0,0,0,-4.9998779296875f,0,0,-1,5.0001220703125f};
        api.glUniformMatrix4fv(loc("inv_proj"),1,GL_FALSE,perspectiveInverse);
        require(replay.observe(9,7,[&]{drawWithInverse(perspectiveInverse);},observed) && observed.projectionControl,
            "GL perspective control remains finite at far depth one and small positive homogeneous W");
        require(replay.observeReconstruction(9,7,[&]{drawWithInverse(perspectiveInverse);},reconstruction),
            "full-expression perspective provider exports finite small-W packet");
        for(unsigned sample=0;sample<2;++sample) {
            const auto& p=reconstruction.packet;
            require(p[sample][2]==1 && p[2][sample*2]==-1 &&
                p[2][sample*2+1]==perspectiveInverse[11]+perspectiveInverse[15] &&
                std::abs(p[sample][3]-p[2][sample*2]/p[2][sample*2+1])<.001f,
                "full water expression preserves signed far depth and actual homogeneous divide");
        }
        for(unsigned sample=0;sample<3;++sample) {
            const auto& input=observed.projectionInputs[sample]; const auto& output=observed.projectionSamples[sample];
            const float ndc=input[2]*2-1;
            const float w=perspectiveInverse[11]*ndc+perspectiveInverse[15];
            require(output[0]==ndc && output[1]==-1 && std::abs(output[2]-w)<1e-6f &&
                std::abs(output[3]-output[1]/output[2])<.001f,
                "GL perspective observations separate signed matrix Z/W from actual provider division");
        }
        api.glUniformMatrix4fv(loc("inv_proj"),1,GL_FALSE,inverse);
        require(replay.observe(9,7,[&]{drawWithInverse(inverse);},observed),"perspective fixture restores private matrix");
        restored();
        // Independently exercise actual shader normalization versus CPU float
        // readback for D24 and D32F. Do not demand D24 conversion bit parity:
        // that is precisely what the live control is intended to measure.
        for(GLint format:{GL_DEPTH_COMPONENT24,GL_DEPTH_COMPONENT32F}) {
            std::vector<float> gradient(width*height),cpu(width*height);
            for(unsigned pixel=0;pixel<gradient.size();++pixel) gradient[pixel]=.91f+.0005f*float(pixel);
            api.glActiveTexture(GL_TEXTURE2);
            texture(2,format,width,height,GL_DEPTH_COMPONENT,gradient.data());
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
            glPixelStorei(GL_PACK_ALIGNMENT,1); glPixelStorei(GL_PACK_ROW_LENGTH,0);
            glPixelStorei(GL_PACK_SKIP_ROWS,0); glPixelStorei(GL_PACK_SKIP_PIXELS,0);
            glGetTexImage(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT,GL_FLOAT,cpu.data());
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER,buffers[2]);
            glPixelStorei(GL_PACK_ALIGNMENT,8); glPixelStorei(GL_PACK_ROW_LENGTH,19);
            glPixelStorei(GL_PACK_SKIP_ROWS,2); glPixelStorei(GL_PACK_SKIP_PIXELS,3);
            api.glActiveTexture(GL_TEXTURE3);
            std::vector<float> shaderDepth; int capturedWidth=0,capturedHeight=0;
            require(firedodo_alpha_capture::readShaderDepth(api,capturedWidth,capturedHeight,textures[2],shaderDepth) &&
                capturedWidth==width && capturedHeight==height,"private R32F shader-depth transfer captures actual source extent");
            restored();
            require(replay.observe(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},observed) &&
                observed.depthControl && observed.depthFormat==static_cast<unsigned>(format),
                "literal depth control measures actual gradient scene format without replacing production FBO");
            for(unsigned sample=0;sample<3;++sample) {
                const auto& input=observed.depthInputs[sample]; const auto& result=observed.depthSamples[sample];
                const float readback=cpu[std::size_t(input[3])*width+unsigned(input[2])];
                require(result[1]==shaderDepth[std::size_t(input[3])*width+unsigned(input[2])],
                    "private shader-depth CPU transfer matches independent production GL exact fetch bit-for-bit");
                require(result[0]==result[1] && std::abs(result[1]-readback)<=1.2e-7f,
                    "GL literal nearest sample equals exact gradient fetch; independently read back CPU value within normalization rounding");
                if(format==GL_DEPTH_COMPONENT32F) require(result[1]==readback,"D32F exact texel fetch equals CPU float bytes");
            }
            // Fresh compact owner: old broad observation is NOT used to arm
            // its depth binding. Draw actual original color for this gradient.
            glDepthFunc(GL_LEQUAL);
            WaterGLTermReplay<Api> compact(api);require(compact.prepare(true),"fresh gradient compact clone");
            glDrawArrays(GL_TRIANGLES,0,6);
            WaterRefractionObservation original;
            require(compact.observeRefraction(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},original),"gradient compact exact original packet");
            WaterSharedDepthObservation shared;shared.originalGL=original;shared.originalNative=original.packet;
            // Independent synthetic native role, deliberately a different texel.
            shared.originalNative[1][0]=.125f;shared.originalNative[1][1]=.875f;
            shared.originalNative[2][2]=shaderDepth[9*width+1];
            shared.literal.width=width;shared.literal.height=height;
            shared.literal.sampler={WaterSceneFilter::Point,WaterSceneAddress::Repeat,WaterSceneAddress::Repeat};
            require(makeWaterSharedDepthInputs(original.packet,shared.originalNative,width,height,shared.literal.sampler,shared.literal.inputs),"gradient exact independent role inputs");
            require(shared.literal.inputs[2][2]==1 && shared.literal.inputs[2][3]==9 && shared.literal.inputs[0]!=shared.literal.inputs[2],
                "gradient fixture distinguishes original GL and synthetic native UV texels");
            const auto request=shared;
            require(compact.observeSharedDepth(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},shared,textures[2]) && shared.valid(),
                "gradient compact source metadata/own-context/color postcheck accepted");
            const auto native=sharedDepthNativeFixture(width,height,shaderDepth,shared.literal.inputs);
            WaterSharedDepthEvidence evidence;
            require(waterSharedDepthEvidence(shared,native,shaderDepth,evidence) && evidence.apiSampleExactCount==3,
                "actual GL/native gradient shared coordinates exact sample/fetch/upload, synthetic native-own role expected independently");
            WaterDepthNeighborhood neighborhood;
            require(waterDepthNeighborhood(shared,native,shaderDepth,neighborhood),"owned gradient local evidence without additional GPU calls");
            for(const auto& role:neighborhood)for(const auto& apiRole:role){
                require(apiRole.localCount==9 && apiRole.expectedMatches && apiRole.matchingLocalTexels==1 &&
                    apiRole.uniqueLocalMatch==apiRole.expected,"unique local gradient value, not global selected coordinate certification");
                for(unsigned j=0;j<apiRole.localCount;++j)require(apiRole.localDepths[j]==
                    shaderDepth[std::size_t(apiRole.localTexels[j][1])*width+apiRole.localTexels[j][0]],"all published local values owned upload exact");
            }
            shared=request;shared.originalGL.packet[2][0]=std::nextafter(shared.originalGL.packet[2][0],1.f);
            require(!compact.observeSharedDepth(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},shared,textures[2]) &&
                std::strcmp(shared.stage,"gl-own-depth-mismatch")==0 && shared.literal.samples==WaterDepthSamples{},
                "one ULP original GL sample mismatch withholds all shared numbers");
            glDepthFunc(GL_LESS);
            std::cout<<"[PASS] Compact shared-depth gradient both APIs: format="<<format<<" exact GL/native sample-fetch-upload, independent three-role UVs, retired reuse, own-depth one-ULP negative; synthetic native original, not viewer parity\n";
            restored();
        }
        for(GLint depthFormat:{GL_DEPTH24_STENCIL8,GL_DEPTH_COMPONENT24}) {
            // Upload known raw D24 words, not rounded float input. The source
            // contains endpoints, neighbors of powers of two and spread values.
            std::vector<unsigned> codes{0,1,2,3,4,7,8,15,16,0xfffffe,0xffffff};
            for(unsigned bit=1;bit<24;++bit) for(int delta=-1;delta<=1;++delta)
                codes.push_back(unsigned((1<<bit)+delta));
            unsigned generator=0x13579b;
            while(codes.size()<std::size_t(width)*height) {
                generator=generator*1664525u+1013904223u; codes.push_back(generator&0xffffffu);
            }
            std::vector<unsigned> packed(width*height),encoded(width*height),raw(width*height);
            const bool stencil=depthFormat==GL_DEPTH24_STENCIL8;
            for(unsigned pixel=0;pixel<packed.size();++pixel) {
                packed[pixel]=(codes[pixel]<<8)|(pixel&255);
                encoded[pixel]=stencil?packed[pixel]:(codes[pixel]<<8)|(codes[pixel]>>16);
            }
            const GLenum layout=stencil?GL_DEPTH_STENCIL:GL_DEPTH_COMPONENT;
            const GLenum type=stencil?GL_UNSIGNED_INT_24_8:GL_UNSIGNED_INT;
            api.glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D,textures[2]);
            glTexImage2D(GL_TEXTURE_2D,0,depthFormat,width,height,0,layout,type,encoded.data());
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
            glPixelStorei(GL_PACK_ALIGNMENT,1); glPixelStorei(GL_PACK_ROW_LENGTH,0);
            glPixelStorei(GL_PACK_SKIP_ROWS,0); glPixelStorei(GL_PACK_SKIP_PIXELS,0);
            std::vector<float> cpu(width*height);
            glGetTexImage(GL_TEXTURE_2D,0,layout,type,raw.data());
            glGetTexImage(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT,GL_FLOAT,cpu.data());
            if(stencil) require(raw==packed,"raw D24/stencil readback preserves every supplied integer and stencil byte");
            else for(unsigned pixel=0;pixel<raw.size();++pixel)
                require((raw[pixel]>>8)==codes[pixel],"D24 integer upload/readback retains each controlled 24-bit depth code");
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER,buffers[2]);
            glPixelStorei(GL_PACK_ALIGNMENT,8); glPixelStorei(GL_PACK_ROW_LENGTH,19);
            glPixelStorei(GL_PACK_SKIP_ROWS,2); glPixelStorei(GL_PACK_SKIP_PIXELS,3);
            api.glActiveTexture(GL_TEXTURE3);
            std::vector<float> shaderDepth; int capturedWidth=0,capturedHeight=0;
            require(firedodo_alpha_capture::readShaderDepth(api,capturedWidth,capturedHeight,textures[2],shaderDepth),
                "shader-depth transfer accepts raw D24S8 source without reading stencil as depth");
            restored();
            if(stencil) {
                // Hostile but legal caller state must neither alter the private
                // depth result nor be changed by success or rejected input.
                const GLenum caps[]={GL_BLEND,GL_CULL_FACE,GL_RASTERIZER_DISCARD,GL_FRAMEBUFFER_SRGB,
                    GL_COLOR_LOGIC_OP,GL_POLYGON_OFFSET_FILL,GL_DITHER,GL_CLIP_DISTANCE3,
                    GL_SAMPLE_MASK,GL_SAMPLE_COVERAGE,GL_SAMPLE_ALPHA_TO_COVERAGE};
                GLboolean previous[11]={}; GLint previousClamp=0,previousVao=0;
                glGetIntegerv(GL_CLAMP_READ_COLOR,&previousClamp); glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&previousVao);
                for(unsigned i=0;i<11;++i) { previous[i]=glIsEnabled(caps[i]); glEnable(caps[i]); }
                glViewport(2,3,4,5); glPolygonMode(GL_FRONT,GL_LINE); glPolygonMode(GL_BACK,GL_POINT);
                glColorMask(GL_FALSE,GL_TRUE,GL_FALSE,GL_FALSE); api.glClampColor(GL_CLAMP_READ_COLOR,GL_TRUE);
                GLuint callerSampler=0; api.glGenSamplers(1,&callerSampler); api.glBindSampler(0,callerSampler);
                const auto checkCaller=[&] {
                    for(GLenum cap:caps) require(glIsEnabled(cap)!=0,"shader transfer restores every caller capability");
                    GLint box[4]={},mode[2]={},clamp=0,vertexArray=0; GLboolean mask[4]={};
                    glGetIntegerv(GL_VIEWPORT,box); glGetIntegerv(GL_POLYGON_MODE,mode);
                    glGetIntegerv(GL_CLAMP_READ_COLOR,&clamp); glGetBooleanv(GL_COLOR_WRITEMASK,mask);
                    glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&vertexArray);
                    require(box[0]==2 && box[1]==3 && box[2]==4 && box[3]==5 && mode[0]==GL_LINE && mode[1]==GL_POINT &&
                        clamp==GL_TRUE && vertexArray==previousVao && !mask[0] && mask[1] && !mask[2] && !mask[3],
                        "shader transfer restores viewport, polygon, read clamp, VAO and masked writes");
                    api.glActiveTexture(GL_TEXTURE0); GLint sampler=0; glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
                    require(sampler==static_cast<GLint>(callerSampler),"shader transfer restores unit-zero sampler object");
                    api.glActiveTexture(GL_TEXTURE3); restored();
                };
                std::vector<float> hostile;
                require(firedodo_alpha_capture::readShaderDepth(api,capturedWidth,capturedHeight,textures[2],hostile) &&
                    hostile==shaderDepth,"shader transfer ignores hostile caller raster state and keeps exact float bits");
                checkCaller();
                require(!firedodo_alpha_capture::readShaderDepth(api,capturedWidth,capturedHeight,textures[1],hostile) && hostile.empty(),
                    "unsupported source fails closed under hostile state"); checkCaller();
                api.glBindSampler(0,0); api.glDeleteSamplers(1,&callerSampler);
                for(unsigned i=0;i<11;++i) { if(previous[i]) glEnable(caps[i]); else glDisable(caps[i]); }
                glViewport(0,0,width,height); glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);
                glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); api.glClampColor(GL_CLAMP_READ_COLOR,previousClamp);
                restored();
            }
            unsigned doubleRule=0,floatRule=0,pow2Rule=0,cpuFloatRule=0,cpuDifference=0,independent=0;
            for(unsigned pixel=0;pixel<packed.size();++pixel) {
                const unsigned n=packed[pixel]>>8; const float actual=shaderDepth[pixel];
                doubleRule+=actual!=static_cast<float>(double(n)/16777215.);
                floatRule+=actual!=float(n)*(1.f/16777215.f);
                cpuFloatRule+=cpu[pixel]!=float(n)*(1.f/16777215.f);
                pow2Rule+=actual!=(n==0xffffffu?1.f:float(n)/16777216.f);
                cpuDifference+=actual!=cpu[pixel];
                if(n==0 || n==0xffffffu) require(actual==(n==0?0.f:1.f),"shader depth preserves exact zero/one endpoints");
                const unsigned x=pixel%width,y=pixel/width;
                if(x<3 && y<3) continue; // intentionally occluded production replay fixture
                require(replay.observe(x,y,[&]{glDrawArrays(GL_TRIANGLES,0,6);},observed) && observed.depthControl,
                    "independent production GL replay observes raw integer depth control");
                const auto& control=observed.depthInputs[0];
                require(observed.depthSamples[0][1]==shaderDepth[std::size_t(control[3])*width+unsigned(control[2])],
                    "shader transfer equals independent production texelFetch over full depth range");
                ++independent; restored();
                if(independent==1) {
                    WaterLiteralDepthObservation reverse;
                    reverse.format=static_cast<unsigned>(depthFormat); reverse.width=width; reverse.height=height;
                    reverse.sampler={WaterSceneFilter::Point,WaterSceneAddress::Repeat,WaterSceneAddress::Repeat};
                    // Distinct, caller-supplied literal inputs, including UVs on
                    // either side of a boundary. Floor is an explicit fetch
                    // control, not an assertion about nearest hardware sampling.
                    WaterRefractionPacket packet{};
                    const float edge=5.f/width;
                    packet[0]={std::nextafter(edge,0.f),.35f,std::nextafter(edge,1.f),.65f};
                    packet[1]={.8f,.75f,.8f,.75f}; packet[3]={-2,1,1,1};
                    require(makeWaterDepthInputs(packet,width,height,reverse.sampler,reverse.inputs),
                        "reverse GL request derives bounded addressed texels from distinct native-style UVs");
                    const auto requested=reverse.inputs;
                    require(replay.observeLiteralDepth(x,y,[&]{glDrawArrays(GL_TRIANGLES,0,6);},reverse) && reverse.valid() &&
                        reverse.inputs==requested,"reverse GL controls actual D24 and D24S8 source with unchanged literal input bits");
                    for(unsigned sample=0;sample<3;++sample) require(reverse.samples[sample][1]==
                        shaderDepth[std::size_t(requested[sample][3])*width+unsigned(requested[sample][2])],
                        "reverse GL exact fetch equals shader-exact depth transfer, including near-boundary UVs");
                    restored();
                }
            }
            std::cout<<"[PASS] Raw D24 conversion controls: format="<<depthFormat<<" pixels="<<packed.size()<<" independentGLFetches="<<independent
                <<" shaderVsCpuFloatDifferences="<<cpuDifference<<" candidateMismatches doubleDivide="<<doubleRule
                <<" floatReciprocal="<<floatRule<<" powerOfTwoWithEndpoint="<<pow2Rule
                <<" cpuVsFloatReciprocal="<<cpuFloatRule
                <<"; private shader-depth transfer has exact independent fetch parity"<<std::endl;
            std::vector<float> rejected{1};
            require(!firedodo_alpha_capture::readShaderDepth(api,capturedWidth,capturedHeight,0,rejected) && rejected.empty(),
                "missing shader-depth source rejects transactionally"); restored();
            require(!firedodo_alpha_capture::readShaderDepth(api,capturedWidth,capturedHeight,textures[1],rejected) && rejected.empty(),
                "color source cannot silently masquerade as shader depth"); restored();
        }
        api.glActiveTexture(GL_TEXTURE2); texture(2,GL_DEPTH_COMPONENT24,width,height,GL_DEPTH_COMPONENT,depth.data());
        api.glActiveTexture(GL_TEXTURE3); restored();
        // Same constant wave content across a real mip chain. Only the sampler
        // query changes; the original production attachments are never touched.
        api.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,textures[0]);
        for(int level=0,size=64;size;size/=2,++level) {
            std::vector<float> constant(std::size_t(size)*size*4);
            for(std::size_t pixel=0;pixel<constant.size()/4;++pixel)
                std::copy(bump,bump+4,constant.begin()+pixel*4);
            glTexImage2D(GL_TEXTURE_2D,level,GL_RGBA32F,size,size,0,GL_RGBA,GL_FLOAT,constant.data());
        }
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,6);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        api.glActiveTexture(GL_TEXTURE3);
        require(replay.observe(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},observed) &&
            validWaterSamplingPacket(observed.sampling),"GL sampling diagnostic supports an actual trilinear mip chain");
        restored();
        for(unsigned wave=0;wave<3;++wave) {
            const float expected=std::log2(.02f*(wave+1)*64);
            const unsigned plane=3+wave/2,component=(wave%2)*2;
            require(std::abs(observed.sampling[plane][component]-expected)<.02f &&
                std::abs(observed.sampling[plane][component+1]-expected)<.02f,
                "actual GL query reports positive fractional mip selection from known texture extent and derivatives");
        }
        const auto fixture=firedodo_native_test::waterExplicitFixture();
        api.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,textures[0]);
        for(unsigned level=0;level<fixture.mips.size();++level) {
            const auto& mip=fixture.mips[level];
            glTexImage2D(GL_TEXTURE_2D,level,GL_RGBA8,mip.width,mip.height,0,GL_RGBA,GL_UNSIGNED_BYTE,mip.bytes.data());
        }
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
        api.glActiveTexture(GL_TEXTURE3);
        for(unsigned x:{5u,9u,11u}) {
            require(replay.observe(x,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},observed) &&
                validWaterExplicitPacket(observed.explicitSamples),"GL varying-byte trilinear explicit control");
            for(unsigned wave=0;wave<3;++wave) {
                const auto expected=firedodo_native_test::waterExplicitReference(fixture,observed.explicitInputs[wave]);
                for(unsigned c=0;c<3;++c) require(std::abs(observed.explicitSamples[wave][c]-expected[c])<.01f,
                    "GL textureLod agrees with independent bilinear/mip blend oracle within subtexel precision");
            }
            restored();
            auto reverseTexture=fixture; reverseTexture.resource=textures[0];
            require(makeWaterNormalControlSource(reverseTexture,normalSource),"reverse normal complete varying mip metadata");
            WaterExplicitInputs reverseInputs=observed.explicitInputs;
            reverseInputs[2]={13.0969601f,40.3422623f,2.8359375f,1};
            reverseInputs[0][0]+=1.f/64; reverseInputs[1][2]=99;
            require(replay.observeLiteralNormal(x,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},normalSource,reverseInputs,normalSamples),
                "reverse literal normal refreshes UV/LOD on reused private targets");
            for(unsigned wave=0;wave<3;++wave) {
                const auto expected=firedodo_native_test::waterExplicitReference(fixture,reverseInputs[wave]);
                for(unsigned c=0;c<3;++c) require(std::abs(normalSamples[wave][c]-expected[c])<.01f,
                    "reverse textureLod agrees with independent trilinear/repeat/clamped-mip oracle");
            }
            restored();
        }
        auto lodTexture=firedodo_native_test::waterNativeLodFixture(); lodTexture.resource=textures[0];
        api.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,textures[0]);
        for(unsigned level=0;level<lodTexture.mips.size();++level) {
            const auto& mip=lodTexture.mips[level];
            glTexImage2D(GL_TEXTURE_2D,level,GL_RGBA8,mip.width,mip.height,0,GL_RGBA,GL_UNSIGNED_BYTE,mip.bytes.data());
        }
        api.glActiveTexture(GL_TEXTURE3);
        require(makeWaterNormalControlSource(lodTexture,normalSource),"native-query LOD GL fixture owned mip/source metadata");
        std::array<WaterExplicitSamples,2> lodResults{};
        for(unsigned pass=0;pass<2;++pass) {
            const auto lodInputs=firedodo_native_test::waterNativeLodFixtureInputs(pass!=0);
            require(replay.observeLiteralNormal(9,7,[&]{glDrawArrays(GL_TRIANGLES,0,6);},normalSource,lodInputs,lodResults[pass]),
                "native-query LOD GL literal control reuses private target with unchanged UVs");
            for(unsigned wave=0;wave<3;++wave) {
                const float value=wave==1?2*(lodInputs[wave][2]-1)-1:-1;
                const std::array<float,3> expected{{value,-value,value}};
                // Same analytic endpoints as native, without spatial byte
                // rounding; bound sampler interpolation precision only.
                for(unsigned c=0;c<3;++c) require(std::abs(lodResults[pass][wave][c]-expected[c])<.00002f,
                    "textureLod preserves analytic constant-per-mip one-1/256 LOD oracle");
            }
            restored();
        }
        require(lodResults[0][0]==lodResults[1][0] && lodResults[0][2]==lodResults[1][2] &&
            lodResults[0][1]!=lodResults[1][1],"GL native-query fixture changes only the mip-shift wave, preserving exact negative controls");
        for(unsigned c=0;c<3;++c) require(std::abs((lodResults[1][1][c]-lodResults[0][1][c])-
            (c==1?1.f/128:-1.f/128))<.00004f,"GL mip-only RGB delta follows independent analytic slope");
        std::cout<<"[PASS] Native-query LOD literal GL control: identical UVs, 1.29296875 -> 1.2890625, exact unchanged-wave negatives and restored GL state"<<std::endl;
        require(!replay.observe(1,1,[&]{glDrawArrays(GL_TRIANGLES,0,6);},observed) && !observed.complete,
            "occluded pre-water depth rejects unset terms even though original draw wrote depth elsewhere");
        restored(); require(!replay.observe(width,0,[]{},observed) && !observed.complete,"out-of-bounds rejection");
        require(!replay.observeReconstruction(width,0,[]{},reconstruction) && !reconstruction.complete,
            "reconstruction rejects out-of-bounds transactionally");
        require(!replay.observeReconstruction(1,1,[&]{glDrawArrays(GL_TRIANGLES,0,6);},reconstruction) &&
            !reconstruction.complete,"reconstruction rejects private pre-water occlusion without publishing NaN markers");
        require(!replay.observeRawRaster(width,0,[]{},rawRaster) && !rawRaster.complete &&
            rawRaster.position==std::array<float,4>{},"invalid raw request clears prior publication");
        require(!replay.observeRawRaster(1,1,[&]{glDrawArrays(GL_TRIANGLES,0,6);},rawRaster) && !rawRaster.complete,
            "raw outputs reject occluded pre-water coverage without publishing clear data");
        glEnable(GL_RASTERIZER_DISCARD);
        require(!replay.observeRawRaster(9,7,[]{},rawRaster) && !rawRaster.complete,
            "raw sparse observation rejects rasterizer discard"); glDisable(GL_RASTERIZER_DISCARD);
        restored();
        restored(); std::vector<float> afterColor(width*height*4),afterDepth(width*height);
        readProduction(afterColor,afterDepth);
        require(beforeColor==afterColor && beforeDepth==afterDepth,"private replay never modifies production color/depth");
        glEnable(GL_BLEND);
        WaterGLTermReplay<Api> invalid(api); require(!invalid.prepare(),"unsupported blend state rejects replay");
        glDisable(GL_BLEND); restored();
    }
    {
        // Exercise independent raw/shadow integration even when the optional
        // reconstruction provider cannot be instrumented. This whitespace-only
        // signature change preserves GLSL semantics but defeats its strict anchor.
        auto realProviders=providers;
        const std::string reconstructionSignature="vec3 getPositionWithNDC(vec3 ndc)";
        realProviders.replace(realProviders.find(reconstructionSignature),reconstructionSignature.size(),
            "vec3 getPositionWithNDC( vec3 ndc )");
        const std::string stub="float sampleDirectionalShadow(vec3 p,vec3 n,vec2 uv) { return testShadow; }";
        realProviders.erase(realProviders.find(stub),stub.size());
        std::ifstream shadowFile("indra/newview/app_settings/shaders/class1/deferred/shadowUtil.glsl");
        require(shadowFile.good(),"load attached live shadow provider fixture");
        const std::string shadowSource((std::istreambuf_iterator<char>(shadowFile)),{});
        const GLuint shadowProgram=api.glCreateProgram();
        for(const auto& stage:std::array<std::pair<GLenum,std::string>,4>{{
            {GL_VERTEX_SHADER,vertex},{GL_FRAGMENT_SHADER,"#version 420 compatibility\n#define TRANSPARENT_WATER 1\n#define HAS_SUN_SHADOW 1\n"+mainSource},
            {GL_FRAGMENT_SHADER,realProviders},{GL_FRAGMENT_SHADER,"#version 420 compatibility\n#define SUN_SHADOW 1\n"+shadowSource+
                "\nfloat getDepth(vec2 p){return 1;} vec4 getPositionWithDepth(vec2 p,float depth){return vec4(0,0,-1,1);}"}}}) {
            const GLuint shader=api.shader(stage.first,stage.second); api.glAttachShader(shadowProgram,shader); api.glDeleteShader(shader);
        }
        api.glBindAttribLocation(shadowProgram,7,"position"); api.glBindFragDataLocation(shadowProgram,0,"frag_color");
        api.glLinkProgram(shadowProgram); GLint shadowLinked=0; api.glGetProgramiv(shadowProgram,GL_LINK_STATUS,&shadowLinked);
        require(shadowLinked!=0,"actual water main with real shadow provider links");
        api.glUseProgram(shadowProgram);
        GLint count=0; api.glGetProgramiv(shadowProgram,GL_ACTIVE_UNIFORMS,&count);
        for(GLint index=0;index<count;++index) {
            char name[256]={}; GLint size=0; GLenum type=0;
            api.glGetActiveUniform(shadowProgram,index,sizeof(name),nullptr,&size,&type,name);
            const auto array=std::string(name).find("[0]");
            for(GLint element=0;element<size;++element) {
                std::string field=name;
                if(array!=std::string::npos) field.replace(array,3,"["+std::to_string(element)+"]");
                const GLint from=api.glGetUniformLocation(program,field.c_str()),to=api.glGetUniformLocation(shadowProgram,field.c_str());
                if(from<0 || to<0) continue;
                GLfloat f[16]={}; GLint i[4]={};
                if(type==GL_FLOAT || type==GL_FLOAT_VEC2 || type==GL_FLOAT_VEC3 || type==GL_FLOAT_VEC4 || type==GL_FLOAT_MAT4)
                    api.glGetUniformfv(program,from,f); else api.glGetUniformiv(program,from,i);
                switch(type) {
                case GL_FLOAT: api.glUniform1fv(to,1,f); break;
                case GL_FLOAT_VEC2: api.glUniform2fv(to,1,f); break;
                case GL_FLOAT_VEC3: api.glUniform3fv(to,1,f); break;
                case GL_FLOAT_VEC4: api.glUniform4fv(to,1,f); break;
                case GL_FLOAT_MAT4: api.glUniformMatrix4fv(to,1,GL_FALSE,f); break;
                case GL_INT_VEC2: api.glUniform2iv(to,1,i); break;
                default: api.glUniform1iv(to,1,i); break;
                }
            }
        }
        api.glUniformBlockBinding(shadowProgram,api.glGetUniformBlockIndex(shadowProgram,"ReflectionProbes"),5);
        const auto shadowLoc=[&](const char* name){return api.glGetUniformLocation(shadowProgram,name);};
        const float shadowMatrix[16]={0,0,0,0,0,0,0,0,0,0,0,0,.5f,.5f,.5f,1};
        const float shadowClips[4]={8,16,32,128},shadowResolution[2]={8,8},sun[3]={0,0,1};
        api.glUniform4fv(shadowLoc("shadow_clip"),1,shadowClips);
        api.glUniform2fv(shadowLoc("shadow_res"),1,shadowResolution);
        const float extent[2]={float(width),float(height)}; api.glUniform2fv(shadowLoc("screen_res"),1,extent);
        api.glUniform3fv(shadowLoc("sun_dir"),1,sun); api.glUniform1i(shadowLoc("sun_up_factor"),1);
        api.glUniform1i(shadowLoc("rtx_replace_shadows"),1);
        const float penumbra=1; api.glUniform1fv(shadowLoc("rtx_shadow_penumbra"),1,&penumbra);
        GLuint shadowTextures[4]={}; glGenTextures(4,shadowTextures);
        for(unsigned cascade=0;cascade<4;++cascade) {
            api.glActiveTexture(GL_TEXTURE4+cascade); glBindTexture(GL_TEXTURE_2D,shadowTextures[cascade]);
            std::array<float,64> values{}; values.fill(.6f);
            glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT32F,8,8,0,GL_DEPTH_COMPONENT,GL_FLOAT,values.data());
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_MODE,GL_COMPARE_REF_TO_TEXTURE); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_FUNC,GL_LEQUAL);
            api.glUniformMatrix4fv(shadowLoc(("shadow_matrix["+std::to_string(cascade)+"]").c_str()),1,GL_FALSE,shadowMatrix);
            api.glUniform1i(shadowLoc(("shadowMap"+std::to_string(cascade)).c_str()),4+cascade);
        }
        api.glActiveTexture(GL_TEXTURE0); api.glBindBuffer(GL_PIXEL_PACK_BUFFER,0); api.glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        glDisable(GL_SCISSOR_TEST); glDepthMask(GL_TRUE); glClearDepth(1); glClear(GL_DEPTH_BUFFER_BIT);
        {
            WaterGLTermReplay<Api> replay(api);
            require(replay.prepare() && replay.shadowReady(),"third private shadow clone copies actual uniforms and provider");
            require(!replay.reconstructionReady() && replay.rawRasterReady(),
                "raw output clone stays available when optional reconstruction-provider admission fails");
            WaterProductionTermObservation baseline; WaterShadowObservation shadowObservation;
            const auto draw=[&]{glDrawArrays(GL_TRIANGLES,0,6);};
            require(replay.shadowBindingMatches(shadowTextures[0],8,8) &&
                !replay.shadowBindingMatches(shadowTextures[1],8,8) && !replay.shadowBindingMatches(shadowTextures[0],9,8),
                "literal shadow provenance accepts exact texture/policy and rejects different texture/extent");
            api.glActiveTexture(GL_TEXTURE4);
            glTexParameterf(GL_TEXTURE_2D,GL_TEXTURE_MAX_ANISOTROPY_EXT,4);
            float observedAnisotropy=0;
            require(replay.shadowBindingMatches(shadowTextures[0],8,8,&observedAnisotropy) && observedAnisotropy==4,
                "production shadow anisotropy is retained as a distinct policy difference, not silently matched");
            glTexParameterf(GL_TEXTURE_2D,GL_TEXTURE_MAX_ANISOTROPY_EXT,1);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
            require(!replay.shadowBindingMatches(shadowTextures[0],8,8),"literal shadow rejects unsupported wrap instead of claiming agreement");
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_FUNC,GL_GREATER);
            require(!replay.shadowBindingMatches(shadowTextures[0],8,8),"literal shadow rejects different comparison predicate");
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_FUNC,GL_LEQUAL);
            api.glActiveTexture(GL_TEXTURE0);
            require(replay.observe(9,7,draw,baseline) && replay.observeShadow(9,7,draw,shadowObservation,shadowTextures[0],8,8),
                "integrated GL shadow replay publishes covered finite color and five stages");
            WaterRawRasterObservation rawRaster;
            require(replay.observeRawRaster(9,7,draw,rawRaster) && rawRaster.color==baseline.color &&
                rawRaster.valid(9,7),"independent raw evidence retains exact RGBA despite missing reconstruction clone");
            for(unsigned c=0;c<3;++c) require(std::abs(baseline.color[c]-shadowObservation.color[c])<1e-6f,
                "separate shadow compilation passes original replay color gate");
            require(shadowObservation.packet[4][3]==baseline.directFactors[3] && shadowObservation.packet[3][0]==1 &&
                shadowObservation.packet[2][0]==1,"integrated GL final shadow and known near cascade PCF oracle");
            require(shadowObservation.tapsComplete,"real water program exports all sixteen sampler-gated tap observations");
            require(shadowObservation.inputsComplete && validWaterShadowInputPacket(shadowObservation.inputs),
                "real water program exports cascade-zero coordinate/bias/rotation stages");
            GLint restoredProgram=0,restoredDraw=0,restoredRead=0;
            glGetIntegerv(GL_CURRENT_PROGRAM,&restoredProgram); glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&restoredDraw);
            glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&restoredRead);
            require(restoredProgram==static_cast<GLint>(shadowProgram) && restoredDraw==static_cast<GLint>(fbo) &&
                restoredRead==static_cast<GLint>(fbo) && !glIsEnabled(GL_SCISSOR_TEST),"shadow replay restores program/FBO/scissor state");
            require(!replay.observeShadow(width,0,draw,shadowObservation) && !shadowObservation.complete,
                "integrated shadow replay rejects bounds without stale publication");
        }
        glDeleteTextures(4,shadowTextures); api.glUseProgram(0); api.glDeleteProgram(shadowProgram);
    }
    api.glUseProgram(0); api.glBindFramebuffer(GL_FRAMEBUFFER,0); api.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
    api.glDeleteProgram(program); api.glDeleteFramebuffers(1,&fbo); glDeleteTextures(6,textures);
    api.glDeleteBuffers(3,buffers); api.glDeleteVertexArrays(1,&vao);
    require(glGetError()==GL_NO_ERROR,"GL replay resource cleanup");
    std::cout<<"[PASS] Actual water GL main private replay: cloned sources, FP16 terms, normal/bare-BRDF oracle, actual normal binding/anisotropy gate, UV derivative and negative/positive fractional LOD oracles, refraction coordinate/depth/guard oracles, pre-water occlusion, attachment immutability and state restoration"<<std::endl;
}
