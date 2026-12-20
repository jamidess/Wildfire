// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <algorithm>
#include <limits>

// Synthetic, private, globally unique depth tags; not a viewer capture or a
// production sampling fix. GL depth is shader-normalized into the exact R32F
// upload consumed by the existing native D3D12 literal probe.
static bool boundaryTagIndex(const std::vector<float>& sorted,float tag,unsigned& output)
{
    output=0;
    if(!std::isfinite(tag) || tag<0 || tag>1)return false;
    const auto it=std::lower_bound(sorted.begin(),sorted.end(),tag);
    if(it==sorted.end() || std::memcmp(&*it,&tag,sizeof(float))!=0 ||
        (it+1!=sorted.end() && std::memcmp(&*(it+1),&tag,sizeof(float))==0))return false;
    output=static_cast<unsigned>(it-sorted.begin());return true;
}
static void testWaterDepthBoundary(Api& api)
{
    using namespace firedodo_native;
    constexpr unsigned width=2341,height=1852;
    std::cout<<"[OBSERVE] DepthBoundaryGLAdapter renderer="<<glGetString(GL_RENDERER)<<" version="<<glGetString(GL_VERSION)<<'\n';
    unsigned tagIndex=999;
    require(boundaryTagIndex({.125f,.25f,.5f},.25f,tagIndex) && tagIndex==1,"unique exact synthetic tag found");
    for(float invalid:{-.1f,1.1f,std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity(),std::nextafter(.25f,1.f)}){
        tagIndex=999;require(!boundaryTagIndex({.125f,.25f,.5f},invalid,tagIndex) && !tagIndex,"invalid/unknown tags fail closed and clear stale index");
    }
    tagIndex=999;require(!boundaryTagIndex({.125f,.25f,.25f,.5f},.25f,tagIndex) && !tagIndex,
        "repeated depth does not identify a unique synthetic texel");
    const float u=.15949147939682007f,glY=.94114494323730469f,nativeY=.94114488363265991f;
    require(std::nextafter(nativeY,1.f)==glY,"frame27049 warp Y differs by exactly one float32 ULP");
    struct Case {std::string name;std::array<float,4> input;};
    std::vector<Case> cases;
    const auto add=[&](const std::string& name,float x,float y){
        WaterRefractionPacket packet{};packet[0]={x,y,x,y};packet[1]=packet[0];packet[3][3]=1;
        WaterDepthInputs inputs;
        require(makeWaterDepthInputs(packet,width,height,{WaterSceneFilter::Point,WaterSceneAddress::Repeat,WaterSceneAddress::Repeat},inputs),
            "boundary fixture addressed integer control inputs");
        cases.push_back({name,inputs[0]});
    };
    add("frame27049-reference",.15961402654647827f,.94132852554321289f);
    add("frame27049-gl-warp",u,glY);add("frame27049-native-warp",u,nativeY);
    for(int step=-16;step<=16;++step){float y=nativeY;
        for(int i=0;i<std::abs(step);++i)y=std::nextafter(y,step<0?0.f:1.f);
        add("native-y-ulp-"+std::to_string(step),u,y);
    }
    add("lower-row-center",373.5f/width,1742.5f/height);
    add("upper-row-center",373.5f/width,1743.5f/height);
    add("repeat-u-plus-one",u+1.f,glY);add("repeat-u-minus-one",u-1.f,glY);
    for(unsigned i=0;i<3;++i){cases.push_back(cases[2]);cases.back().name="independent-integer-"+std::to_string(i);
        cases.back().input[2]=i==2?374.f:373.f;cases.back().input[3]=i==1?1743.f:1742.f;}
    add("nominal-y-boundary",u,1743.f/height);
    add("literal-gl-duplicate",u,glY);
    require(cases.size()==45,"bounded45 coordinate cases, fifteen three-column packets");
    require(cases[1].input[3]==1743 && cases[2].input[3]==1743,
        "both literal CPU-floor controls are upper row; no assumed sampler correction");
    std::vector<WaterDepthInputs> packets(cases.size()/3);
    for(unsigned i=0;i<cases.size();++i)packets[i/3][i%3]=cases[i].input;
    for(const auto& packet:packets)require(validWaterDepthInputs(packet,width,height),"all boundary packets valid");
    // Save the states this isolated test changes, and release private resources.
    struct Owner {
        Api& api;GLuint program=0,vao=0,fbo=0,source=0,floatSource=0,target=0;
        GLint oldProgram=0,oldVao=0,draw=0,read=0,active=0,texture=0,sampler=0,pack=0,unpack=0,clamp=0;
        GLint viewport[4]{},scissor[4]{},packing[8]{},unpacking[8]{};GLboolean color[4]{};
        const GLenum packNames[8]={GL_PACK_ALIGNMENT,GL_PACK_ROW_LENGTH,GL_PACK_SKIP_ROWS,GL_PACK_SKIP_PIXELS,
            GL_PACK_SWAP_BYTES,GL_PACK_LSB_FIRST,GL_PACK_IMAGE_HEIGHT,GL_PACK_SKIP_IMAGES};
        const GLenum unpackNames[8]={GL_UNPACK_ALIGNMENT,GL_UNPACK_ROW_LENGTH,GL_UNPACK_SKIP_ROWS,GL_UNPACK_SKIP_PIXELS,
            GL_UNPACK_SWAP_BYTES,GL_UNPACK_LSB_FIRST,GL_UNPACK_IMAGE_HEIGHT,GL_UNPACK_SKIP_IMAGES};
        const GLenum capNames[9]={GL_BLEND,GL_DEPTH_TEST,GL_STENCIL_TEST,GL_CULL_FACE,GL_SCISSOR_TEST,
            GL_DITHER,GL_FRAMEBUFFER_SRGB,GL_RASTERIZER_DISCARD,GL_COLOR_LOGIC_OP};GLboolean caps[9]{};
        explicit Owner(Api& value):api(value){
            glGetIntegerv(GL_CURRENT_PROGRAM,&oldProgram);glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&oldVao);
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&draw);glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);
            glGetIntegerv(GL_ACTIVE_TEXTURE,&active);glGetIntegerv(GL_VIEWPORT,viewport);glGetIntegerv(GL_SCISSOR_BOX,scissor);
            glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&pack);glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&unpack);
            glGetIntegerv(GL_CLAMP_READ_COLOR,&clamp);glGetBooleanv(GL_COLOR_WRITEMASK,color);
            for(unsigned i=0;i<8;++i){glGetIntegerv(packNames[i],packing+i);glGetIntegerv(unpackNames[i],unpacking+i);}
            for(unsigned i=0;i<9;++i)caps[i]=glIsEnabled(capNames[i]);
            api.glActiveTexture(GL_TEXTURE0);glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture);glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
        }
        ~Owner(){
            api.glUseProgram(oldProgram);api.glBindVertexArray(oldVao);
            api.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,draw);api.glBindFramebuffer(GL_READ_FRAMEBUFFER,read);
            glBindTexture(GL_TEXTURE_2D,texture);api.glBindSampler(0,sampler);api.glActiveTexture(active);
            api.glBindBuffer(GL_PIXEL_PACK_BUFFER,pack);api.glBindBuffer(GL_PIXEL_UNPACK_BUFFER,unpack);
            for(unsigned i=0;i<8;++i){glPixelStorei(packNames[i],packing[i]);glPixelStorei(unpackNames[i],unpacking[i]);}
            for(unsigned i=0;i<9;++i){if(caps[i])glEnable(capNames[i]);else glDisable(capNames[i]);}
            glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);glScissor(scissor[0],scissor[1],scissor[2],scissor[3]);
            glColorMask(color[0],color[1],color[2],color[3]);api.glClampColor(GL_CLAMP_READ_COLOR,clamp);
            api.glDeleteProgram(program);api.glDeleteVertexArrays(1,&vao);api.glDeleteFramebuffers(1,&fbo);
            glDeleteTextures(1,&source);glDeleteTextures(1,&floatSource);glDeleteTextures(1,&target);
        }
    };
    {
        Owner owner(api);
        api.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);api.glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
        for(unsigned i=0;i<8;++i){glPixelStorei(owner.packNames[i],i==0?1:0);glPixelStorei(owner.unpackNames[i],i==0?1:0);}
        for(GLenum cap:owner.capNames)glDisable(cap);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);api.glClampColor(GL_CLAMP_READ_COLOR,GL_FALSE);
        api.glBindSampler(0,0);api.glGenVertexArrays(1,&owner.vao);api.glBindVertexArray(owner.vao);
        owner.program=api.glCreateProgram();
        const GLuint vs=api.shader(GL_VERTEX_SHADER,"#version 330 core\nvoid main(){vec2 uv=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(uv*2-1,0,1);}");
        const GLuint ps=api.shader(GL_FRAGMENT_SHADER,
            "#version 330 core\nuniform sampler2D depthMap;uniform vec4 inputs[3];out vec4 result;"
            "void main(){int column=min(int(gl_FragCoord.x),2);vec4 p=inputs[column];"
            "result=vec4(textureLod(depthMap,p.xy,0).r,texelFetch(depthMap,ivec2(p.zw),0).r,0,1);}");
        api.glAttachShader(owner.program,vs);api.glAttachShader(owner.program,ps);api.glDeleteShader(vs);api.glDeleteShader(ps);
        api.glBindFragDataLocation(owner.program,0,"result");api.glLinkProgram(owner.program);
        GLint linked=0;api.glGetProgramiv(owner.program,GL_LINK_STATUS,&linked);require(linked!=0,"boundary GL literal program link");
        api.glUseProgram(owner.program);api.glUniform1i(api.glGetUniformLocation(owner.program,"depthMap"),0);
        const GLint inputsLocation=api.glGetUniformLocation(owner.program,"inputs[0]");require(inputsLocation>=0,"boundary exact literal uniform inputs");
        const auto texture=[&](GLuint id,GLint format,GLenum channel,unsigned w,unsigned h,const float* data){
            glBindTexture(GL_TEXTURE_2D,id);glTexImage2D(GL_TEXTURE_2D,0,format,w,h,0,channel,GL_FLOAT,data);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,0);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
        };
        glGenTextures(1,&owner.source);glGenTextures(1,&owner.floatSource);glGenTextures(1,&owner.target);
        texture(owner.target,GL_RGBA32F,GL_RGBA,3,static_cast<unsigned>(packets.size()),nullptr);
        api.glGenFramebuffers(1,&owner.fbo);api.glBindFramebuffer(GL_FRAMEBUFFER,owner.fbo);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,owner.target,0);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);glReadBuffer(GL_COLOR_ATTACHMENT0);
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"boundary sparse RGBA32F target");
        std::vector<float> authored(std::size_t(width)*height);
        // Two D24-code spacing survives upload and shader float conversion;
        // verify global uniqueness AFTER conversion, never assume it.
        for(std::size_t i=0;i<authored.size();++i)authored[i]=.125f+float(i+1)/8388608.f;
        const auto sample=[&](GLuint source){
            api.glUseProgram(owner.program);api.glBindFramebuffer(GL_FRAMEBUFFER,owner.fbo);api.glBindVertexArray(owner.vao);
            glBindTexture(GL_TEXTURE_2D,source);glViewport(0,0,3,static_cast<GLsizei>(packets.size()));glEnable(GL_SCISSOR_TEST);
            for(unsigned i=0;i<packets.size();++i){glScissor(0,i,3,1);api.glUniform4fv(inputsLocation,3,packets[i].data()->data());glDrawArrays(GL_TRIANGLES,0,3);}
            std::vector<WaterDepthSamples> result(packets.size());glReadPixels(0,0,3,static_cast<GLsizei>(packets.size()),GL_RGBA,GL_FLOAT,result.data());
            require(glGetError()==GL_NO_ERROR,"boundary GL literal sample/readback clean");
            for(const auto& packet:result)require(validWaterDepthSamples(packet),"all boundary samples finite/covered");return result;
        };
        for(GLint format:{GL_DEPTH_COMPONENT24,GL_DEPTH_COMPONENT32F}){
            texture(owner.source,format,GL_DEPTH_COMPONENT,width,height,authored.data());
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_MODE,GL_NONE);
            std::vector<float> owned;int w=0,h=0;
            require(firedodo_alpha_capture::readShaderDepth(api,w,h,owner.source,owned) && w==width && h==height,
                "boundary shader-normalized owned depth with exact extent");
            require(owned.size()==authored.size(),"complete tagged upload");
            for(std::size_t i=1;i<owned.size();++i)require(owned[i]>owned[i-1],"every normalized fixture texel globally unique");
            const auto gl=sample(owner.source),again=sample(owner.source);
            require(std::memcmp(gl.data(),again.data(),gl.size()*sizeof(WaterDepthSamples))==0,"GL repeated literal packets bit exact");
            texture(owner.floatSource,GL_R32F,GL_RED,width,height,owned.data());
            const auto glFloat=sample(owner.floatSource);
            const auto native=sharedDepthNativeBatchFixture(width,height,owned,packets);
            require(std::memcmp(gl.data(),glFloat.data(),gl.size()*sizeof(WaterDepthSamples))==0,
                "GL depth versus shader-normalized R32F source exact at all boundary cases");
            require(std::memcmp(gl.data(),native.data(),gl.size()*sizeof(WaterDepthSamples))==0,
                "GL/native same literal coordinates exact all boundary sample/independent fetch lanes");
            const auto index=[&](float tag){unsigned result=0;
                require(boundaryTagIndex(owned,tag,result),"sample matches globally unique owned fixture tag");return result;};
            unsigned nonFloor=0;
            for(unsigned i=0;i<cases.size();++i){const auto& value=gl[i/3][i%3];const auto& c=cases[i];
                const unsigned selected=index(value[0]),fetch=index(value[1]);
                require(fetch==unsigned(c.input[3])*width+unsigned(c.input[2]),"integer fetch independent exact supplied texel");
                nonFloor+=selected!=fetch;
                if(i==0 || i==36 || i==37)require(selected==fetch,"reference and texel-center negatives sample exact addressed texel");
                if(i>=40 && i<=42)require(value[0]==gl[0][2][0],"changing integer fetch does not change native-warp UV sample");
                std::cout<<std::setprecision(17)<<"[OBSERVE] DepthBoundary fixture=tagged-frame27049-v1 format="<<format
                    <<" case="<<i<<" name="<<c.name<<" uv="<<c.input[0]<<','<<c.input[1]
                    <<" product="<<double(c.input[0])*width<<','<<double(c.input[1])*height
                    <<" selected="<<selected%width<<','<<selected/width<<" fetch="<<fetch%width<<','<<fetch/width
                    <<" sampled="<<value[0]<<" fetched="<<value[1]
                    <<" sameUVApiExact=1 globalFixtureTagsUnique=1 syntheticOnly=1 productionAccepted=0 parityCertified=0\n";
            }
            std::cout<<"[PASS] DepthBoundary tagged fixture format="<<format<<" cases="<<cases.size()<<" nonFloor="<<nonFloor
                <<" exactGLDepthR32Native=1 repeats=2 integerControls=3 globallyUniqueSyntheticTags=1 viewerSelectionCertified=0 productionAccepted=0 parityCertified=0\n";
        }
    }
    require(glGetError()==GL_NO_ERROR,"boundary private resources/state cleanup");
}
