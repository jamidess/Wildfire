// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Native GPU source -> stock-format Gaussian/mips -> irradiance/radiance.
// GL renders its own original source and unchanged stock filtering shaders.
// No GL-generated image is ever an input to a native resource.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <vector>
#include "../firedodo_native_reflection_probe_filter_scene.h"
#include "../firedodo_native_reflection_probe_producer.h"
#include "../firedodo_native_cloud_commands.h"
#include "../firedodo_native_scene_cpu_probe_internal.h"
#pragma warning(push)
#pragma warning(disable:4716)
#define main nativeProbeFilterUnusedGlowMain
#include "firedodo_gl_glow_linked_test.cpp"
#undef main
#pragma warning(pop)

namespace probe_filter_test {
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
constexpr unsigned resolution=64,sourceSize=resolution*4,irradianceSize=16,caseCount=3,controlCount=2;
constexpr unsigned packedBound=1;
static unsigned checks=0;
static void check(bool value,const std::string& message){++checks;::require(value,message);}
static unsigned levelCount(unsigned size){unsigned result=0;while(size>1){++result;size>>=1;}return result;}
static void sourcePipelineDefaults(D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc){auto& blend=desc.BlendState.RenderTarget[0];blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;blend.LogicOp=D3D12_LOGIC_OP_NOOP;desc.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;}
static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after,UINT subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES){if(before==after)return;D3D12_RESOURCE_BARRIER barrier={};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition={resource,subresource,before,after};list->ResourceBarrier(1,&barrier);}
static std::array<float,16> faceMatrix(unsigned face){
    constexpr std::array<std::array<float,3>,6> look{{{{0,0,-1}},{{0,0,1}},{{1,0,0}},{{1,0,0}},{{1,0,0}},{{-1,0,0}}}};
    constexpr std::array<std::array<float,3>,6> up{{{{-1,0,0}},{{1,0,0}},{{0,1,0}},{{0,-1,0}},{{0,0,-1}},{{0,0,1}}}};
    auto cross=[](const auto& a,const auto& b){return std::array<float,3>{{a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]}};};
    const auto& at=look[face];const auto left=cross(up[face],at),last=cross(at,left);
    std::array<float,16> result{};for(unsigned c=0;c<3;++c){result[c*4]=at[c];result[c*4+1]=left[c];result[c*4+2]=last[c];}result[15]=1;return result;
}
static std::vector<std::uint8_t> readFile(const std::filesystem::path& name){std::ifstream input(name,std::ios::binary);check(bool(input),"read original shader/evidence");return {std::istreambuf_iterator<char>(input),{}};}
static std::string shader(const std::string& name){const auto data=readFile(std::filesystem::path("indra/newview/app_settings/shaders")/name);return {data.begin(),data.end()};}
static void writeFile(const std::filesystem::path& name,const std::vector<std::uint8_t>& bytes){std::ofstream output(name,std::ios::binary);check(bool(output),"open create-only evidence file");output.write(reinterpret_cast<const char*>(bytes.data()),std::streamsize(bytes.size()));check(bool(output),"save all original typed pixels");}
static unsigned channel(std::uint32_t word,unsigned component){const unsigned shifts[]={0,11,22},masks[]={2047,2047,1023};return (word>>shifts[component])&masks[component];}
static bool finiteChannel(unsigned bits,unsigned component){return (bits>>(component==2?5:6))!=31;}
static std::uint32_t wordAt(const std::vector<std::uint8_t>& bytes,std::size_t offset){std::uint32_t value=0;std::memcpy(&value,bytes.data()+offset,4);return value;}
static unsigned differences(const std::vector<std::uint8_t>& first,const std::vector<std::uint8_t>& second,unsigned bound){check(first.size()==second.size()&&first.size()%4==0,"same complete packed image for control");unsigned result=0;for(std::size_t offset=0;offset<first.size();offset+=4){bool changed=false;for(unsigned c=0;c<3;++c){const auto a=channel(wordAt(first,offset),c),b=channel(wordAt(second,offset),c);changed|=(a>b?a-b:b-a)>bound;}result+=changed;}return result;}

struct Readback {
    Com<ID3D12Resource> buffer;D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};UINT64 bytes=0;unsigned width=0,height=0,pixelBytes=0;
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* source,UINT subresource=0){const auto desc=source->GetDesc();const unsigned mip=subresource%desc.MipLevels;width=std::max(1u,unsigned(desc.Width)>>mip);height=std::max(1u,desc.Height>>mip);pixelBytes=desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT?8u:desc.Format==DXGI_FORMAT_R11G11B10_FLOAT?4u:0u;check(pixelBytes!=0,"only original half-screen/packed HDR formats are observed");device->GetCopyableFootprints(&desc,subresource,1,0,&footprint,nullptr,nullptr,&bytes);D3D12_HEAP_PROPERTIES heap={};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC bd={};bd.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;bd.Width=bytes;bd.Height=1;bd.DepthOrArraySize=1;bd.MipLevels=1;bd.SampleDesc.Count=1;bd.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;check(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&bd,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&buffer))),"create complete original typed readback");transition(list,source,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE,subresource);D3D12_TEXTURE_COPY_LOCATION src={},dst={};src.pResource=source;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;src.SubresourceIndex=subresource;dst.pResource=buffer.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=footprint;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);transition(list,source,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,subresource);}
    std::vector<std::uint8_t> read(bool retired) const{check(retired&&buffer,"read only authoritatively retired original pixels");D3D12_RANGE range={0,SIZE_T(bytes)};void* mapped=nullptr;check(SUCCEEDED(buffer->Map(0,&range,&mapped))&&mapped,"map complete packed readback");std::vector<std::uint8_t> out(std::size_t(width)*height*pixelBytes);for(unsigned row=0;row<height;++row)std::memcpy(out.data()+std::size_t(row)*width*pixelBytes,static_cast<const unsigned char*>(mapped)+footprint.Offset+std::size_t(row)*footprint.Footprint.RowPitch,std::size_t(width)*pixelBytes);D3D12_RANGE empty={0,0};buffer->Unmap(0,&empty);return out;}
};

static const char* sourceHlsl=R"HLSL(
cbuffer Source:register(b0){uint originalCase;uint originalFace;uint control;uint dimension;};
struct Vertex{float4 position:SV_Position;};
Vertex vs(uint id:SV_VertexID){const float2 corners[4]={float2(-1,-1),float2(1,-1),float2(-1,1),float2(1,1)};Vertex o;o.position=float4(corners[id]*float2(1,-1),0,1);return o;}
float4 ps(Vertex input):SV_Target{
 uint x=(uint)input.position.x,y=(uint)input.position.y,face=originalFace;
 if(control==1&&face<2)face=1-face;
 float3 value;
 if(originalCase==0)value=float3(face+1,7-face,2+((face*3)%7))*.25;
 else if(originalCase==1)value=float3(2+((x/7+3*(y/5)+2*face)%23),3+((2*(x/9)+y/11+5*face)%29),1+((x/13+y/17+face)%19))*.125;
 else {uint tile=((x/13)^(y/11)^face)&1;value=float3(tile?12:1,((x/17+y/19+face)%5)+1,((x/23+face)%7)+1)*.5;}
 if(control==2)value=saturate(value);
 return float4(value,.5);
}
)HLSL";
static const char* sourceGlsl=R"GLSL(
uniform int originalCase;uniform int originalFace;uniform int control;
out vec4 frag_color;
void main(){uint x=uint(gl_FragCoord.x),y=uint(gl_FragCoord.y),face=uint(originalFace);
 if(control==1&&face<2u)face=1u-face;
 vec3 value;
 if(originalCase==0)value=vec3(face+1u,7u-face,2u+((face*3u)%7u))*.25;
 else if(originalCase==1)value=vec3(2u+((x/7u+3u*(y/5u)+2u*face)%23u),3u+((2u*(x/9u)+y/11u+5u*face)%29u),1u+((x/13u+y/17u+face)%19u))*.125;
 else {uint tile=((x/13u)^(y/11u)^face)&1u;value=vec3(tile!=0u?12u:1u,((x/17u+y/19u+face)%5u)+1u,((x/23u+face)%7u)+1u)*.5;}
 if(control==2)value=clamp(value,vec3(0),vec3(1));
 frag_color=vec4(value,.5);}
)GLSL";

struct NativeSources {
    Com<ID3D12RootSignature> root;Com<ID3D12PipelineState> pipeline;Com<ID3D12DescriptorHeap> rtv;std::array<Com<ID3D12Resource>,6> faces;UINT stride=0;
    explicit NativeSources(ID3D12Device* device){Com<ID3DBlob> vs,ps,error,serialized;check(SUCCEEDED(D3DCompile(sourceHlsl,std::strlen(sourceHlsl),"original-probe-source",nullptr,nullptr,"vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vs,&error)),"compile independent native original source vertex shader");error.Reset();check(SUCCEEDED(D3DCompile(sourceHlsl,std::strlen(sourceHlsl),"original-probe-source",nullptr,nullptr,"ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&ps,&error)),"compile independent native original source geometry");D3D12_ROOT_PARAMETER parameter={};parameter.ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;parameter.Constants.Num32BitValues=4;parameter.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;D3D12_ROOT_SIGNATURE_DESC rd={1,&parameter,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};check(SUCCEEDED(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error))&&SUCCEEDED(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root))),"create independent native source root");D3D12_GRAPHICS_PIPELINE_STATE_DESC pd={};pd.pRootSignature=root.Get();pd.VS={vs->GetBufferPointer(),vs->GetBufferSize()};pd.PS={ps->GetBufferPointer(),ps->GetBufferSize()};pd.SampleMask=UINT_MAX;pd.SampleDesc.Count=1;pd.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;pd.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;pd.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;pd.RasterizerState.DepthClipEnable=TRUE;pd.NumRenderTargets=1;pd.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;pd.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;sourcePipelineDefaults(pd);check(SUCCEEDED(device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&pipeline))),"create independent native source pipeline");D3D12_DESCRIPTOR_HEAP_DESC hd={};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=6;check(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtv))),"create native six-source descriptors");stride=device->GetDescriptorHandleIncrementSize(hd.Type);D3D12_HEAP_PROPERTIES heap={};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc={};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=desc.Height=sourceSize;desc.DepthOrArraySize=1;desc.MipLevels=1;desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;desc.SampleDesc.Count=1;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;for(unsigned face=0;face<6;++face){check(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&faces[face]))),"native source is a fresh GPU render target, never a CPU/GL image upload");auto handle=rtv->GetCPUDescriptorHandleForHeapStart();handle.ptr+=SIZE_T(face)*stride;device->CreateRenderTargetView(faces[face].Get(),nullptr,handle);}}
    void record(ID3D12GraphicsCommandList* list,unsigned ordinal,unsigned control){list->SetGraphicsRootSignature(root.Get());list->SetPipelineState(pipeline.Get());list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);const D3D12_VIEWPORT vp={0,0,float(sourceSize),float(sourceSize),0,1};const D3D12_RECT rect={0,0,LONG(sourceSize),LONG(sourceSize)};list->RSSetViewports(1,&vp);list->RSSetScissorRects(1,&rect);for(unsigned face=0;face<6;++face){auto handle=rtv->GetCPUDescriptorHandleForHeapStart();handle.ptr+=SIZE_T(face)*stride;list->OMSetRenderTargets(1,&handle,FALSE,nullptr);const unsigned constants[]={ordinal,face,control,sourceSize};list->SetGraphicsRoot32BitConstants(0,4,constants,0);list->DrawInstanced(4,1,0,0);transition(list,faces[face].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);}}
};

struct GlApi:Api {
    PFNGLTEXIMAGE3DPROC texImage3D=entry<PFNGLTEXIMAGE3DPROC>("glTexImage3D");
    PFNGLFRAMEBUFFERTEXTURELAYERPROC framebufferLayer=entry<PFNGLFRAMEBUFFERTEXTURELAYERPROC>("glFramebufferTextureLayer");
    PFNGLGETTEXTURESUBIMAGEPROC getSubImage=entry<PFNGLGETTEXTURESUBIMAGEPROC>("glGetTextureSubImage");
    PFNGLUNIFORM2FPROC uniform2f=entry<PFNGLUNIFORM2FPROC>("glUniform2f");
};
struct GlOracle {
    GlApi api;GLuint sourceProgram=0,producerProgram=0,gaussian=0,mipProgram=0,radianceProgram=0,irradianceProgram=0,vao=0,vbo=0,fbo=0,horizontal=0,scratch=0,radiance=0,irradiance=0;std::array<GLuint,6> faces{};
    GLuint compile(GLenum type,const std::string& original){const auto shaderName=api.glCreateShader(type);const std::string data="#version 420 core\n#define PROBE_FILTER_SAMPLES 32\n"+original;const char* ptr=data.c_str();api.glShaderSource(shaderName,1,&ptr,nullptr);api.glCompileShader(shaderName);GLint ok=0;api.glGetShaderiv(shaderName,GL_COMPILE_STATUS,&ok);if(!ok){std::array<char,16384> log{};api.glGetShaderInfoLog(shaderName,GLsizei(log.size()),nullptr,log.data());std::cerr<<log.data();}check(ok!=0,"compile unchanged original stock filter shader");return shaderName;}
    GLuint program(const std::string& vertex,const std::string& fragment){const auto output=api.glCreateProgram(),v=compile(GL_VERTEX_SHADER,vertex),f=compile(GL_FRAGMENT_SHADER,fragment);api.glAttachShader(output,v);api.glAttachShader(output,f);api.glDeleteShader(v);api.glDeleteShader(f);api.glLinkProgram(output);GLint ok=0;api.glGetProgramiv(output,GL_LINK_STATUS,&ok);if(!ok){std::array<char,16384> log{};api.glGetProgramInfoLog(output,GLsizei(log.size()),nullptr,log.data());std::cerr<<log.data();}check(ok!=0,"link unchanged complete original stock filter");return output;}
    GLuint texture2D(unsigned width,GLint format){GLuint texture=0;glGenTextures(1,&texture);glBindTexture(GL_TEXTURE_2D,texture);glTexImage2D(GL_TEXTURE_2D,0,format,GLsizei(width),GLsizei(width),0,GL_RGBA,GL_FLOAT,nullptr);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_MIRRORED_REPEAT);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_MIRRORED_REPEAT);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);return texture;}
    GLuint cube(unsigned width,unsigned levels){GLuint texture=0;glGenTextures(1,&texture);glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,texture);for(unsigned mip=0;mip<levels;++mip){const auto size=std::max(1u,width>>mip);api.texImage3D(GL_TEXTURE_CUBE_MAP_ARRAY,GLint(mip),GL_R11F_G11F_B10F,GLsizei(size),GLsizei(size),6,0,GL_RGB,GL_UNSIGNED_INT_10F_11F_11F_REV,nullptr);}glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MAG_FILTER,GL_LINEAR);for(GLenum axis:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_WRAP_R})glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,axis,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MAX_LEVEL,GLint(levels-1));return texture;}
    GlOracle(){const auto splat=shader("class1/interface/splattexturerectV.glsl");sourceProgram=program(splat,sourceGlsl);gaussian=program(splat,shader("class1/interface/gaussianF.glsl"));mipProgram=program(splat,shader("class1/interface/reflectionmipF.glsl"));radianceProgram=program(shader("class1/interface/radianceGenV.glsl"),shader("class1/interface/radianceGenF.glsl"));irradianceProgram=program(shader("class1/interface/irradianceGenV.glsl"),shader("class2/interface/irradianceGenF.glsl"));api.glGenVertexArrays(1,&vao);api.glBindVertexArray(vao);api.glGenBuffers(1,&vbo);api.glBindBuffer(GL_ARRAY_BUFFER,vbo);const float vertices[]={-1,-1,-1,1,-1,-1,-1,1,-1,1,1,-1};api.glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices,GL_STATIC_DRAW);api.glGenFramebuffers(1,&fbo);horizontal=texture2D(sourceSize,GL_R11F_G11F_B10F);for(auto& face:faces)face=texture2D(sourceSize,GL_RGBA16F);scratch=cube(resolution,levelCount(resolution));radiance=cube(resolution,levelCount(resolution));irradiance=cube(irradianceSize,1);glDisable(GL_DEPTH_TEST);glDepthMask(GL_FALSE);glDisable(GL_BLEND);glDisable(GL_CULL_FACE);glDisable(GL_DITHER);glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);glPixelStorei(GL_PACK_ALIGNMENT,1);}
    void target(GLuint image,unsigned size,int face=-1,unsigned mip=0){api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);if(face<0)api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,image,GLint(mip));else api.framebufferLayer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,image,GLint(mip),face);glDrawBuffer(GL_COLOR_ATTACHMENT0);glReadBuffer(GL_COLOR_ATTACHMENT0);check(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"complete original stock typed target");glViewport(0,0,GLsizei(size),GLsizei(size));}
    void draw(GLuint p,const std::array<float,16>* matrix=nullptr){api.glUseProgram(p);const std::array<float,16> identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};const auto loc=api.glGetUniformLocation(p,matrix?"modelview_matrix":"modelview_projection_matrix");if(loc>=0)api.glUniformMatrix4fv(loc,1,GL_FALSE,matrix?matrix->data():identity.data());api.glBindVertexArray(vao);api.glBindBuffer(GL_ARRAY_BUFFER,vbo);const auto position=api.glGetAttribLocation(p,"position");check(position>=0,"actual stock source/filter vertex position");api.glVertexAttribPointer(GLuint(position),3,GL_FLOAT,GL_FALSE,3*sizeof(float),nullptr);api.glEnableVertexAttribArray(GLuint(position));glDrawArrays(GL_TRIANGLE_STRIP,0,4);}
    std::vector<std::uint8_t> read(GLuint texture,unsigned size,bool half,int face=-1,unsigned mip=0){std::vector<std::uint8_t> out(std::size_t(size)*size*(half?8u:4u));api.getSubImage(texture,GLint(mip),0,0,face<0?0:face,GLsizei(size),GLsizei(size),1,half?GL_RGBA:GL_RGB,half?GL_HALF_FLOAT:GL_UNSIGNED_INT_10F_11F_11F_REV,GLsizei(out.size()),out.data());check(glGetError()==GL_NO_ERROR&&debugErrors==0,"all original stock shader/typed readback pixels have no GL correctness error");return out;}
    void source(unsigned ordinal,unsigned control){api.glUseProgram(sourceProgram);api.glUniform1i(api.glGetUniformLocation(sourceProgram,"originalCase"),GLint(ordinal));api.glUniform1i(api.glGetUniformLocation(sourceProgram,"control"),GLint(control));for(unsigned face=0;face<6;++face){target(faces[face],sourceSize);api.glUniform1i(api.glGetUniformLocation(sourceProgram,"originalFace"),GLint(face));draw(sourceProgram);}}
    void producerSource(unsigned generation,GLuint prior,GLuint fresh,bool bounce){
        static const char* fragment=R"GLSL(
uniform samplerCubeArray priorRadiance;uniform samplerCubeArray freshIrradiance;
uniform int generation;uniform int face;uniform float radianceScale;uniform float irradianceScale;
out vec4 frag_color;
void main(){vec3 directions[6]=vec3[6](vec3(1,0,0),vec3(-1,0,0),vec3(0,1,0),vec3(0,-1,0),vec3(0,0,1),vec3(0,0,-1));
 vec3 value=vec3(face+1,7-face,2+((face*3)%7))*.25+float(generation)*.125;
 value+=textureLod(priorRadiance,vec4(directions[face],0),0).rgb*radianceScale;
 if(irradianceScale>0)value+=textureLod(freshIrradiance,vec4(directions[face],0),0).rgb*irradianceScale;
 frag_color=vec4(value,.5);}
)GLSL";
        if(!producerProgram)producerProgram=program(shader("class1/interface/splattexturerectV.glsl"),fragment);
        api.glUseProgram(producerProgram);api.glUniform1i(api.glGetUniformLocation(producerProgram,"generation"),GLint(generation));
        api.glUniform1i(api.glGetUniformLocation(producerProgram,"priorRadiance"),0);api.glUniform1i(api.glGetUniformLocation(producerProgram,"freshIrradiance"),1);
        api.glUniform1f(api.glGetUniformLocation(producerProgram,"radianceScale"),bounce?1.f:.5f);api.glUniform1f(api.glGetUniformLocation(producerProgram,"irradianceScale"),bounce?1.f:0.f);
        api.glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,prior);api.glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,fresh?fresh:prior);
        for(unsigned face=0;face<6;++face){target(faces[face],sourceSize);api.glUniform1i(api.glGetUniformLocation(producerProgram,"face"),GLint(face));draw(producerProgram);}api.glActiveTexture(GL_TEXTURE0);
    }
    void clearRadiance(){for(unsigned face=0;face<6;++face)for(unsigned mip=0;mip<levelCount(resolution);++mip){target(radiance,resolution>>mip,int(face),mip);glClearColor(0,0,0,0);glClear(GL_COLOR_BUFFER_BIT);}}
    void sourceFace(unsigned face){api.glUseProgram(gaussian);api.glUniform1i(api.glGetUniformLocation(gaussian,"diffuseRect"),0);api.glUniform1f(api.glGetUniformLocation(gaussian,"resScale"),1.f/float(resolution*2));api.glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,faces[face]);target(horizontal,sourceSize);api.uniform2f(api.glGetUniformLocation(gaussian,"direction"),1,0);draw(gaussian);}
    void vertical(unsigned face){api.glUseProgram(gaussian);api.glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,horizontal);target(faces[face],sourceSize);api.uniform2f(api.glGetUniformLocation(gaussian,"direction"),0,1);draw(gaussian);}
    void mips(unsigned face){for(unsigned mip=0;mip<levelCount(resolution);++mip){const unsigned size=resolution>>mip;api.glUseProgram(mipProgram);api.glUniform1i(api.glGetUniformLocation(mipProgram,"diffuseRect"),0);api.glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,mip?mipTemporary:faces[face]);if(mip){const GLuint previous=mipTemporary;const auto next=texture2D(size,GL_R11F_G11F_B10F);target(next,size);glBindTexture(GL_TEXTURE_2D,previous);draw(mipProgram);glDeleteTextures(1,&mipTemporary);mipTemporary=next;}else{mipTemporary=texture2D(size,GL_R11F_G11F_B10F);target(mipTemporary,size);glBindTexture(GL_TEXTURE_2D,faces[face]);draw(mipProgram);}glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,scratch);entry<PFNGLCOPYTEXSUBIMAGE3DPROC>("glCopyTexSubImage3D")(GL_TEXTURE_CUBE_MAP_ARRAY,GLint(mip),0,0,GLint(face),0,0,GLsizei(size),GLsizei(size));}glDeleteTextures(1,&mipTemporary);mipTemporary=0;}
    GLuint mipTemporary=0;
    void convolution(bool diffuse){const auto p=diffuse?irradianceProgram:radianceProgram;api.glUseProgram(p);api.glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,scratch);api.glUniform1i(api.glGetUniformLocation(p,"reflectionProbes"),0);api.glUniform1i(api.glGetUniformLocation(p,"sourceIdx"),0);api.glUniform1f(api.glGetUniformLocation(p,"max_probe_lod"),float(levelCount(resolution)-1));if(!diffuse){api.glUniform1i(api.glGetUniformLocation(p,"u_width"),resolution);api.glUniform1f(api.glGetUniformLocation(p,"probe_strength"),1.f);}for(unsigned mip=0;mip<(diffuse?1u:levelCount(resolution));++mip){const unsigned size=diffuse?irradianceSize:resolution>>mip;if(!diffuse)api.glUniform1f(api.glGetUniformLocation(p,"mipLevel"),float(mip));for(unsigned face=0;face<6;++face){const auto matrix=faceMatrix(face);target(diffuse?irradiance:radiance,size,int(face),mip);draw(p,&matrix);}}}
    ~GlOracle(){api.glUseProgram(0);for(auto p:{sourceProgram,producerProgram,gaussian,mipProgram,radianceProgram,irradianceProgram})if(p)api.glDeleteProgram(p);for(auto image:{horizontal,scratch,radiance,irradiance})glDeleteTextures(1,&image);glDeleteTextures(GLsizei(faces.size()),faces.data());api.glDeleteFramebuffers(1,&fbo);api.glDeleteBuffers(1,&vbo);api.glDeleteVertexArrays(1,&vao);}
};

struct Pair {std::string run,stage;unsigned face=0,mip=0,width=0;bool half=false;Readback native;std::vector<std::uint8_t> reference;};
struct Result {std::array<std::vector<std::uint8_t>,6> sourceNative,sourceGL,radianceNative,radianceGL;};
struct Artifacts {
    std::filesystem::path folder;std::vector<std::string> files,entries;unsigned pairs=0;std::array<unsigned,controlCount> changedNative{},changedGL{};
    explicit Artifacts(const std::filesystem::path& path):folder(path){check(!path.empty()&&!std::filesystem::exists(path)&&std::filesystem::create_directories(path),"reflection probe evidence directory is create-only");}
    void stockCopies(){for(const char* name:{"class1/interface/splattexturerectV.glsl","class1/interface/gaussianF.glsl","class1/interface/reflectionmipF.glsl","class1/interface/radianceGenV.glsl","class1/interface/radianceGenF.glsl","class1/interface/irradianceGenV.glsl","class2/interface/irradianceGenF.glsl"}){const auto output="stock-"+std::filesystem::path(name).filename().string();writeFile(folder/output,readFile(std::filesystem::path("indra/newview/app_settings/shaders")/name));files.push_back(output);}}
    void pair(const Pair& p,const std::vector<std::uint8_t>& actual){check(actual.size()==p.reference.size(),"complete same-format original pixel pair");const auto stem=p.run+"-"+p.stage+"-face"+std::to_string(p.face)+"-mip"+std::to_string(p.mip);for(unsigned api=0;api<2;++api){const auto name=stem+(api?"-gl.bin":"-native.bin");writeFile(folder/name,api?p.reference:actual);files.push_back(name);}const auto bound=p.stage=="source"?0u:packedBound;if(p.half){for(std::size_t offset=0;offset<actual.size();offset+=2){std::uint16_t a=0,b=0;std::memcpy(&a,actual.data()+offset,2);std::memcpy(&b,p.reference.data()+offset,2);check((a&0x7c00)!=0x7c00&&(b&0x7c00)!=0x7c00,"every original half component remains finite");if(p.stage=="source")check(a==b,"independent original GPU source half bits are exact");else{const unsigned difference=a>b?unsigned(a-b):unsigned(b-a);if(difference>packedBound)std::cerr<<stem<<" half component="<<offset/2<<" native="<<a<<" GL="<<b<<std::endl;check(difference<=packedBound,"original half intermediate remains within one representable format step");}}}else for(std::size_t offset=0;offset<actual.size();offset+=4)for(unsigned c=0;c<3;++c){const auto a=channel(wordAt(actual,offset),c),b=channel(wordAt(p.reference,offset),c);check(finiteChannel(a,c)&&finiteChannel(b,c),"every original packed HDR channel remains finite");const unsigned difference=a>b?a-b:b-a;if(difference>bound)std::cerr<<stem<<" pixel="<<offset/4<<" channel="<<c<<" native="<<a<<" GL="<<b<<" bound="<<bound<<std::endl;check(difference<=bound,"all original packed HDR components keep fixed format-aware bound");}std::ostringstream entry;entry<<"{\"run\":"<<std::quoted(p.run)<<",\"stage\":"<<std::quoted(p.stage)<<",\"face\":"<<p.face<<",\"mip\":"<<p.mip<<",\"width\":"<<p.width<<",\"format\":"<<std::quoted(p.half?"RGBA16F":"R11G11B10F")<<",\"boundUnits\":"<<bound<<",\"native\":"<<std::quoted(stem+"-native.bin")<<",\"gl\":"<<std::quoted(stem+"-gl.bin")<<'}';entries.push_back(entry.str());++pairs;}
    void report(const char* renderer){const auto expected=(caseCount+controlCount)*(6u*4u+12u*levelCount(resolution));check(pairs==expected,"all six faces, all stock mip levels and every source/intermediate/output were compared");for(unsigned at=0;at<controlCount;++at)check(changedNative[at]&&changedGL[at],"both APIs respond to each honest original-source loss control");files.push_back("report.json");std::sort(files.begin(),files.end());std::ofstream file(folder/"report.json");file<<"{\"schema\":\"firedodo-native-reflection-probe-filter-v1\",\"status\":\"pass\",\"hardwareGPUExecuted\":true,\"GLRenderer\":"<<std::quoted(renderer)<<",\"resolution\":"<<resolution<<",\"sourceSize\":"<<sourceSize<<",\"irradianceSize\":"<<irradianceSize<<",\"levels\":"<<levelCount(resolution)<<",\"cases\":"<<caseCount<<",\"controls\":"<<controlCount<<",\"pairs\":"<<pairs<<",\"artifacts\":"<<files.size()<<",\"radianceSamples\":32,\"irradianceSamples\":32,\"irradianceLodBias\":2,\"irradianceUWidth\":64,\"sourceHalfBitsExact\":true,\"packedHDRBoundUnits\":"<<packedBound<<",\"halfIntermediateBoundUnits\":"<<packedBound<<",\"allOriginalPixelsCompared\":true,\"croppedPixels\":0,\"excludedPixels\":0,\"boundsChanged\":false,\"sourceNativeGPUGenerated\":true,\"GLImageUploadsToNative\":0,\"defaultSceneProducerClaimed\":false,\"bounceSequenceClaimed\":false,\"liveViewerExecuted\":false,\"nativeSourcesRetainedThroughFence\":true,\"producerFenceHeld\":true,\"controlNames\":[\"face-orientation-loss\",\"HDR-clamp-loss\"],\"nativeControlChangedPixels\":["<<changedNative[0]<<','<<changedNative[1]<<"],\"GLControlChangedPixels\":["<<changedGL[0]<<','<<changedGL[1]<<"],\"runs\":[{\"name\":\"case0\",\"case\":0,\"control\":0},{\"name\":\"case1\",\"case\":1,\"control\":0},{\"name\":\"case2\",\"case\":2,\"control\":0},{\"name\":\"control-face-orientation-loss\",\"case\":1,\"control\":1},{\"name\":\"control-HDR-clamp-loss\",\"case\":1,\"control\":2}],\"pairsData\":[";for(std::size_t at=0;at<entries.size();++at){if(at)file<<',';file<<entries[at];}file<<"],\"files\":[";for(std::size_t at=0;at<files.size();++at){if(at)file<<',';file<<std::quoted(files[at]);}file<<"]}\n";check(bool(file),"completed report published only after full-pixel/debug/control validation");}
};

struct Gate {Com<ID3D12Fence> fence;bool released=false;Gate(ID3D12Device* device,ID3D12CommandQueue* queue){check(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)))&&SUCCEEDED(queue->Wait(fence.Get(),1)),"actual queue waits behind diagnostic producer gate");}void release(){check(!released&&SUCCEEDED(fence->Signal(1)),"explicitly release held native producer");released=true;}~Gate(){if(!released&&fence)(void)fence->Signal(1);}};
static Result run(Artifacts& output,const std::string& name,unsigned ordinal,unsigned control,ID3D12Device* device,ID3D12CommandQueue* queue){GlOracle oracle;oracle.source(ordinal,control);NativeSources source(device);ReflectionProbeFilterConfig config;config.resolution=resolution;config.hdr=true;std::array<ReflectionProbeFaceInput,6> inputs;for(unsigned face=0;face<6;++face)inputs[face].resource=source.faces[face];auto filter=std::make_unique<NativeReflectionProbeFilter>();check(SUCCEEDED(filter->create(device,config,inputs)),"create actual retained native reflection filtering owner");CloudCommandContext commands;check(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"begin one authoritative native source/filter/readback command list");source.record(commands.list(),ordinal,control);std::vector<Pair> observations;
    auto observe=[&](const std::string& stage,unsigned face,unsigned mip,unsigned size,bool half,ID3D12Resource* resource,UINT subresource,GLuint texture,int glFace=-1){Pair p;p.run=name;p.stage=stage;p.face=face;p.mip=mip;p.width=size;p.half=half;p.native.record(device,commands.list(),resource,subresource);p.reference=oracle.read(texture,size,half,glFace,mip);observations.push_back(std::move(p));};
    for(unsigned face=0;face<6;++face)observe("source",face,0,sourceSize,true,source.faces[face].Get(),0,oracle.faces[face]);
    for(unsigned face=0;face<6;++face){check(filter->recordSourceFace(commands.list(),face),"record actual full native Gaussian and mip source face");oracle.sourceFace(face);observe("gaussianH",face,0,sourceSize,false,filter->gaussianHorizontal(),0,oracle.horizontal);oracle.vertical(face);observe("gaussianV",face,0,sourceSize,true,filter->gaussianVertical(),0,oracle.faces[face]);oracle.mips(face);for(unsigned mip=0;mip<levelCount(resolution);++mip)observe("scratch",face,mip,resolution>>mip,false,filter->scratch(),mip+face*levelCount(resolution),oracle.scratch,int(face));}
    check(filter->recordIrradiance(commands.list()),"record actual unchanged native irradiance generation");oracle.convolution(true);for(unsigned face=0;face<6;++face)observe("irradiance",face,0,irradianceSize,false,filter->irradiance(),face,oracle.irradiance,int(face));check(filter->recordRadiance(commands.list()),"record actual unchanged native radiance roughness chain");oracle.convolution(false);for(unsigned face=0;face<6;++face)for(unsigned mip=0;mip<levelCount(resolution);++mip)observe("radiance",face,mip,resolution>>mip,false,filter->radiance(),mip+face*levelCount(resolution),oracle.radiance,int(face));
    inputs={};source.faces={};Gate held(device,queue);check(SUCCEEDED(commands.submit())&&commands.ready()==E_PENDING,"held producer cannot authorize early pixel reads");held.release();check(SUCCEEDED(commands.wait(30000)),"authoritative fence retires all actual source/filter work");Result result;for(auto& p:observations){auto pixels=p.native.read(true);output.pair(p,pixels);if(p.stage=="source"){result.sourceNative[p.face]=pixels;result.sourceGL[p.face]=p.reference;}if(p.stage=="radiance"&&p.mip==2){result.radianceNative[p.face]=pixels;result.radianceGL[p.face]=p.reference;}}return result;}
struct ProducerPipeline {
    Com<ID3D12RootSignature> root;Com<ID3D12PipelineState> pipeline;
    explicit ProducerPipeline(ID3D12Device* device){
        const char* source=R"HLSL(
cbuffer Source:register(b0){uint face;uint generation;float radianceScale;float irradianceScale;};
TextureCube<float4> priorRadiance:register(t0);TextureCube<float4> freshIrradiance:register(t1);SamplerState linearClamp:register(s0);
struct Vertex{float4 position:SV_Position;};
Vertex vs(uint id:SV_VertexID){const float2 corners[4]={float2(-1,-1),float2(1,-1),float2(-1,1),float2(1,1)};Vertex o;o.position=float4(corners[id]*float2(1,-1),0,1);return o;}
float4 ps(Vertex input):SV_Target{const float3 directions[6]={float3(1,0,0),float3(-1,0,0),float3(0,1,0),float3(0,-1,0),float3(0,0,1),float3(0,0,-1)};
 float3 value=float3(face+1,7-face,2+((face*3)%7))*.25+float(generation)*.125;
 value+=priorRadiance.SampleLevel(linearClamp,directions[face],0).rgb*radianceScale;
 if(irradianceScale>0)value+=freshIrradiance.SampleLevel(linearClamp,directions[face],0).rgb*irradianceScale;
 return float4(value,.5);}
)HLSL";
        Com<ID3DBlob> vs,ps,error,serialized;check(SUCCEEDED(D3DCompile(source,std::strlen(source),"original-native-source-with-native-environment",nullptr,nullptr,"vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vs,&error)),"producer original native source vertex shader");error.Reset();check(SUCCEEDED(D3DCompile(source,std::strlen(source),"original-native-source-with-native-environment",nullptr,nullptr,"ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&ps,&error)),"producer source really samples immutable native environment textures");
        D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,2,0,0,0};D3D12_ROOT_PARAMETER params[2]={};params[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;params[0].Constants.Num32BitValues=4;params[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;params[1].DescriptorTable={1,&range};params[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC sampler={};sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;sampler.MaxLOD=D3D12_FLOAT32_MAX;sampler.MaxAnisotropy=1;sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;D3D12_ROOT_SIGNATURE_DESC rd={2,params,1,&sampler,D3D12_ROOT_SIGNATURE_FLAG_NONE};check(SUCCEEDED(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error))&&SUCCEEDED(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root))),"producer source pipeline native cube descriptor root");
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd={};pd.pRootSignature=root.Get();pd.VS={vs->GetBufferPointer(),vs->GetBufferSize()};pd.PS={ps->GetBufferPointer(),ps->GetBufferSize()};pd.SampleMask=UINT_MAX;pd.SampleDesc.Count=1;pd.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;pd.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;pd.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;pd.RasterizerState.DepthClipEnable=TRUE;pd.NumRenderTargets=1;pd.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;pd.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;sourcePipelineDefaults(pd);check(SUCCEEDED(device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&pipeline))),"producer original source pipeline");
    }
};
struct ProducerDraw:ReflectionProbeNativeSourceDraw {
    Com<ID3D12Device> device;std::shared_ptr<ProducerPipeline> pipeline;Com<ID3D12DescriptorHeap> views;Com<ID3D12Resource> capturedTarget;Readback source;
    unsigned generation=0,calls=0;Id priorGeneration=0;bool retainTarget=false;
    UINT capturedSlice=0;
    ProducerDraw(ID3D12Device* d,std::shared_ptr<ProducerPipeline> p,unsigned g):
        ProducerDraw(d,std::move(p),g,g?Id(g)-1:0){}
    ProducerDraw(ID3D12Device* d,std::shared_ptr<ProducerPipeline> p,unsigned g,Id prior,bool retained=false):device(d),pipeline(std::move(p)),generation(g),priorGeneration(prior),retainTarget(retained){}
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* target,D3D12_CPU_DESCRIPTOR_HANDLE rtv,const ReflectionProbeFaceObservation& observation,const ReflectionProbeGpuSourceInputs& environment) override {
        ++calls;const bool bounce=observation.phase==ReflectionProbeSourcePhase::Bounce;
        check(calls==1&&environment.radiance.valid(),"each real producer source callback records once with actual native prior radiance");
        check(environment.radiance.info().generation==priorGeneration&&environment.radianceScale==(bounce?1.f:.5f)&&environment.irradianceScale==(bounce?1.f:0.f),"original direct/bounce generation and environment scale contract");
        if(bounce)check(environment.irradiance.valid()&&environment.irradiance.info().generation==generation&&environment.irradiance.resource()!=environment.radiance.resource(),"bounce samples this generation's separately completed irradiance");
        check(target!=nullptr,"actual native source target");
        const auto targetDesc=target->GetDesc();
        check(targetDesc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT&&targetDesc.Width==sourceSize&&
              targetDesc.Height==sourceSize&&targetDesc.MipLevels==1&&
              (targetDesc.DepthOrArraySize==1||targetDesc.DepthOrArraySize==6)&&observation.face<6,
              "actual native 4R linear HDR source target");
        const UINT slice=targetDesc.DepthOrArraySize==6?observation.face:0;
        D3D12_DESCRIPTOR_HEAP_DESC hd={};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;hd.NumDescriptors=2;check(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&views))),"retained per-source actual native cube views");auto cpu=views->GetCPUDescriptorHandleForHeapStart();auto desc=environment.radiance.srv();device->CreateShaderResourceView(environment.radiance.resource(),&desc,cpu);cpu.ptr+=device->GetDescriptorHandleIncrementSize(hd.Type);desc=environment.irradiance.valid()?environment.irradiance.srv():desc;device->CreateShaderResourceView(environment.irradiance.resource(),&desc,cpu);
        list->SetGraphicsRootSignature(pipeline->root.Get());list->SetPipelineState(pipeline->pipeline.Get());ID3D12DescriptorHeap* heaps[]={views.Get()};list->SetDescriptorHeaps(1,heaps);list->SetGraphicsRootDescriptorTable(1,views->GetGPUDescriptorHandleForHeapStart());struct Constants{unsigned face,generation;float radiance,irradiance;} constants{observation.face,generation,environment.radianceScale,environment.irradianceScale};list->SetGraphicsRoot32BitConstants(0,4,&constants,0);const D3D12_VIEWPORT viewport={0,0,float(sourceSize),float(sourceSize),0,1};const D3D12_RECT scissor={0,0,LONG(sourceSize),LONG(sourceSize)};list->RSSetViewports(1,&viewport);list->RSSetScissorRects(1,&scissor);list->OMSetRenderTargets(1,&rtv,FALSE,nullptr);list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);list->DrawInstanced(4,1,0,0);
        transition(list,target,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,slice);
        source.record(device.Get(),list,target,slice);
        transition(list,target,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET,slice);
        if(retainTarget){capturedTarget=target;capturedSlice=slice;}
        return S_OK;
    }
};
static ReflectionProbeFaceObservation producerObservation(const ReflectionProbeUpdateConfig& config,unsigned generation,unsigned phase,unsigned face){ReflectionProbeFaceObservation value;value.frame=Id(generation)*100+phase*6+face+1;value.camera=value.frame+1000;value.phase=phase?ReflectionProbeSourcePhase::Bounce:ReflectionProbeSourcePhase::Direct;value.face=face;value.extent=config.sourceExtent();value.origin={0,0,3};value.view=faceMatrix(face);const float nearClip=.1f,farClip=64;value.nearClip=nearClip;value.farClip=farClip;value.projection={1,0,0,0,0,1,0,0,0,0,-(farClip+nearClip)/(farClip-nearClip),-1,0,0,-2*farClip*nearClip/(farClip-nearClip),0};value.profile=reflectionProbeSourceProfile(config,value.phase);return value;}
template<class Predicate> static void producerUntil(ReflectionProbeGpuProducer& producer,Predicate condition){const auto start=GetTickCount64();while(!condition()){const auto hr=producer.poll();check(SUCCEEDED(hr)||hr==E_PENDING,"nonblocking actual native producer progress");check(GetTickCount64()-start<30000,"bounded hardware producer stage completion");if(!condition())Sleep(1);}}
struct ProducerFilterCounts
{
    using Phase = firedodo_d3d12_cutover::NativeSceneCpuPhase;
    std::array<unsigned, static_cast<unsigned>(Phase::Count)> calls{};
    bool inFilterJob = false;

    static void observe(void* context, Phase phase, bool begin) noexcept
    {
        auto& counts = *static_cast<ProducerFilterCounts*>(context);
        if (phase == Phase::ProbeFilterJob) counts.inFilterJob = begin;
        if (begin && (counts.inFilterJob || phase == Phase::ProbeSourceArrayAllocate ||
                     phase == Phase::ProbeSourceFaceTargetAllocate ||
                     phase == Phase::ProbeCommandContextCreate || phase == Phase::ProbeCommandContextReuse ||
                     phase == Phase::ProbeCommandContextRetire || phase == Phase::ProbePublishPolicy ||
                     phase == Phase::ProbePublishSourceTargetsRelease || phase == Phase::ProbePublishSourceDrawRelease))
            ++counts.calls[static_cast<unsigned>(phase)];
    }

    void expect(unsigned allocate, unsigned reuse, unsigned irradiance, unsigned radiance,
                const char* message) const
    {
        check(calls[static_cast<unsigned>(Phase::ProbeFilterJob)] == irradiance + radiance &&
              calls[static_cast<unsigned>(Phase::ProbeFilterWorkingAllocate)] == allocate &&
              calls[static_cast<unsigned>(Phase::ProbeFilterWorkingReuse)] == reuse &&
              calls[static_cast<unsigned>(Phase::ProbeFilterIrradianceAllocate)] == irradiance &&
              calls[static_cast<unsigned>(Phase::ProbeFilterRadianceAllocate)] == radiance, message);
    }

    void expectSourceArrays(unsigned arrays) const
    {
        check(calls[static_cast<unsigned>(Phase::ProbeSourceArrayAllocate)] == arrays &&
              calls[static_cast<unsigned>(Phase::ProbeSourceFaceTargetAllocate)] == 0,
              "one target texture per begun source phase and zero individual face targets");
    }

    void expectCommands(unsigned created, unsigned reused, unsigned retired, const char* message) const
    {
        check(calls[static_cast<unsigned>(Phase::ProbeCommandContextCreate)] == created &&
              calls[static_cast<unsigned>(Phase::ProbeCommandContextReuse)] == reused &&
              calls[static_cast<unsigned>(Phase::ProbeCommandContextRetire)] == retired, message);
    }

    unsigned publicationAttempts() const
    {
        return calls[static_cast<unsigned>(Phase::ProbePublishPolicy)];
    }

    void expectPublicationReleases(unsigned completed, const char* message) const
    {
        check(calls[static_cast<unsigned>(Phase::ProbePublishSourceTargetsRelease)] == completed &&
              calls[static_cast<unsigned>(Phase::ProbePublishSourceDrawRelease)] == 0, message);
    }
};

struct ProducerEvidence {
    Artifacts& output;std::vector<std::string> entries;unsigned sourceCount=0,outputCount=0,retainedCount=0;unsigned controlNative=0,controlGL=0;
    explicit ProducerEvidence(Artifacts& value):output(value){}
    std::vector<std::uint8_t> pair(unsigned generation,const std::string& phase,const std::string& stage,unsigned face,unsigned mip,unsigned size,const std::vector<std::uint8_t>& native,const std::vector<std::uint8_t>& gl){
        const bool source=stage=="source";check(native.size()==gl.size()&&native.size()==std::size_t(size)*size*(source?8u:4u),"every original producer source/output pixel retained at its actual format");
        if(source){for(const auto* pixels:{&native,&gl})for(std::size_t offset=0;offset<pixels->size();offset+=2){std::uint16_t bits=0;std::memcpy(&bits,pixels->data()+offset,2);check((bits&0x7c00)!=0x7c00,"all original producer source components finite");}++sourceCount;}
        else{for(std::size_t offset=0;offset<native.size();offset+=4)for(unsigned c=0;c<3;++c){const auto a=channel(wordAt(native,offset),c),b=channel(wordAt(gl,offset),c);check(finiteChannel(a,c)&&finiteChannel(b,c),"all original producer filtered HDR components finite");if((a>b?a-b:b-a)>packedBound)std::cerr<<"producer g="<<generation<<" stage="<<stage<<" face="<<face<<" mip="<<mip<<" pixel="<<offset/4<<" channel="<<c<<" native="<<a<<" GL="<<b<<std::endl;check((a>b?a-b:b-a)<=packedBound,"original producer outputs keep the same packed HDR bound");}++outputCount;}
        const auto stem="producer-g"+std::to_string(generation)+"-"+phase+"-"+stage+"-face"+std::to_string(face)+"-mip"+std::to_string(mip);for(unsigned api=0;api<2;++api){const auto name=stem+(api?"-gl.bin":"-native.bin");writeFile(output.folder/name,api?gl:native);output.files.push_back(name);}std::ostringstream entry;entry<<"{\"generation\":"<<generation<<",\"phase\":"<<std::quoted(phase)<<",\"stage\":"<<std::quoted(stage)<<",\"face\":"<<face<<",\"mip\":"<<mip<<",\"width\":"<<size<<",\"format\":"<<std::quoted(source?"RGBA16F":"R11G11B10F")<<",\"comparison\":"<<std::quoted(source?"per-api-exact-dependency-model":"packed-original-pair")<<",\"boundUnits\":"<<(source?0u:packedBound)<<",\"native\":"<<std::quoted(stem+"-native.bin")<<",\"gl\":"<<std::quoted(stem+"-gl.bin")<<'}';entries.push_back(entry.str());return native;
    }
    void report(){check(sourceCount==24&&outputCount==90&&retainedCount==72&&controlNative&&controlGL,"complete two-update direct/bounce, retained generation and missing-bounce control campaign");output.files.push_back("producer.json");std::ofstream file(output.folder/"producer.json");file<<"{\"schema\":\"firedodo-native-reflection-probe-producer-v1\",\"status\":\"pass\",\"updates\":2,\"sourcePairs\":24,\"outputPairs\":90,\"retainedRadianceFiles\":72,\"packedHDRBoundUnits\":1,\"sourceDependencyModelAuditRequired\":true,\"actualNativeCubeSamples\":true,\"wrongPhaseRejected\":true,\"cancelRetainedUntilFence\":true,\"beginRejectedWhileCanceledWorkPending\":true,\"previousPublicationPreserved\":true,\"leasesSurviveProducerDestruction\":true,\"producerSequenceExecuted\":true,\"defaultSceneProducerClaimed\":false,\"noGLImageUploadsToNative\":true,\"missingBounceControlNativeChangedPixels\":"<<controlNative<<",\"missingBounceControlGLChangedPixels\":"<<controlGL<<",\"pairsData\":[";for(std::size_t at=0;at<entries.size();++at){if(at)file<<',';file<<entries[at];}file<<"]}\n";check(bool(file),"publish actual producer lifecycle evidence only after retirement and complete pixels");}
};
static void producerCampaign(Artifacts& output,ID3D12Device* device,ID3D12CommandQueue* queue){
    ProducerFilterCounts filterCounts;
    firedodo_d3d12_cutover::NativeSceneCpuProbe cpuProbe;
    cpuProbe.phase = ProducerFilterCounts::observe;
    cpuProbe.context = &filterCounts;
    firedodo_d3d12_cutover::ActiveNativeSceneCpuProbeScope cpuScope(&cpuProbe);
    ProducerEvidence evidence(output);auto pipeline=std::make_shared<ProducerPipeline>(device);auto producer=std::make_unique<ReflectionProbeGpuProducer>();ReflectionProbeUpdateConfig config;config.resolution=resolution;ReflectionProbeUpdateIdentity requested;requested.backend=11;requested.provider=12;requested.epoch=13;requested.defaultProbe=14;
    {
        Gate held(device, queue);
        check(SUCCEEDED(producer->create(device, queue, requested, config, true,
                  ReflectionProbeGpuProducer::SourceTargetLayout::Array, true)),
              "create actual native producer with array source targets and retired command reuse");
        check(producer->begin(1) == E_PENDING && !producer->retired(),
              "held bootstrap fence prevents a generation from starting");
        filterCounts.expectCommands(1, 0, 0, "held bootstrap commands remain in flight");
        held.release();
    }
    producerUntil(*producer,[&]{return producer->retired();});check(SUCCEEDED(producer->poll()),"native bootstrap installed only after actual completion");
    filterCounts.expectCommands(1, 0, 1, "authoritative bootstrap fence retires the first commands");
    GlOracle bootstrap;bootstrap.clearRadiance();std::unique_ptr<GlOracle> previous;std::array<ReflectionProbeNativeGeneration,2> generations;std::array<std::array<std::vector<std::uint8_t>,36>,2> retained;std::array<ReflectionProbeFaceInput,6> firstDirect;
    std::array<std::array<std::vector<std::uint8_t>, 6>, 2> retainedIrradiance;
    std::array<Com<ID3D12Resource>, 4> sourceTargets;
    for(unsigned generation=1;generation<=2;++generation){
        const Id priorGeneration = generation - 1;
        check(SUCCEEDED(producer->begin(generation)),"begin distinct actual native update generation");const auto submitted=producer->submitted();auto bad=producerObservation(config,generation,1,0);auto rejected=std::make_shared<ProducerDraw>(device,pipeline,generation,priorGeneration);check(producer->recordFace(bad,rejected)==E_INVALIDARG&&rejected->calls==0&&producer->submitted()==submitted,"wrong source phase rejects before recording or submitting any GPU draw");
        auto direct=std::make_unique<GlOracle>(),bounce=std::make_unique<GlOracle>();const auto prior=previous?previous->radiance:bootstrap.radiance;direct->producerSource(generation,prior,previous?previous->irradiance:0,false);std::array<std::array<std::shared_ptr<ProducerDraw>,6>,2> draws;std::array<std::array<std::vector<std::uint8_t>,6>,2> originals;
        filterCounts.expectSourceArrays(2 * (generation - 1));
        for (unsigned face = 0; face < 6; ++face)
        {
            originals[0][face] = direct->read(direct->faces[face], sourceSize, true);
            direct->sourceFace(face);
            direct->vertical(face);
            direct->mips(face);
        }
        direct->convolution(true);
        {
            // Hold the first batch of six native submissions without also holding the GL oracle.
            auto held = generation == 1 ? std::make_unique<Gate>(device, queue) : nullptr;
            for (unsigned face = 0; face < 6; ++face)
            {
                auto& draw = draws[0][face];
                draw = std::make_shared<ProducerDraw>(device, pipeline, generation, priorGeneration, true);
                check(SUCCEEDED(producer->recordFace(producerObservation(config, generation, 0, face), draw)),
                      "record each actual native direct source face in original order");
            }
            if (held)
            {
                check(producer->poll() == E_PENDING && !producer->retired(),
                      "held source faces prevent filtering and command retirement");
                filterCounts.expectCommands(6, 1, 1,
                    "six overlapping faces reuse the retired bootstrap commands once and allocate five fresh contexts");
                held->release();
            }
        }
        filterCounts.expectSourceArrays(2 * generation - 1);
        if (generation == 1)
        {
            // The already submitted source faces can retire while this gate
            // holds the subsequent filter work on the same queue.
            Gate held(device, queue);
            producerUntil(*producer, [&]{ return producer->policy().stage() == ReflectionProbeUpdateStage::AwaitIrradianceFence; });
            check(producer->poll() == E_PENDING && !producer->retired() &&
                  !producer->sourceInputs().irradiance.valid(),
                  "pending irradiance fence keeps the filter alive and its output private");
            filterCounts.expectCommands(6, 2, 7,
                "irradiance reuses a retired source context and remains in flight behind the gate");
            filterCounts.expect(1, 0, 1, 0, "first filter allocates only its working set and irradiance");
            held.release();
        }
        producerUntil(*producer,[&]{return producer->policy().stage()==ReflectionProbeUpdateStage::BounceFaces;});
        filterCounts.expect(1, 2 * (generation - 1), generation, generation - 1,
                            "direct filter allocates only fresh irradiance and reuses retired working storage when available");
        const auto freshIrradiance = producer->sourceInputs().irradiance;
        check(freshIrradiance.valid() && producer->retired(), "bounce uses irradiance only after its actual filter fence");
        if (generation == 1)
            filterCounts.expectCommands(6, 2, 8, "the actual irradiance fence retires its reused context");
        bounce->producerSource(generation,prior,direct->irradiance,true);
        for(unsigned face=0;face<6;++face){originals[1][face]=bounce->read(bounce->faces[face],sourceSize,true);draws[1][face]=std::make_shared<ProducerDraw>(device,pipeline,generation,priorGeneration,true);check(SUCCEEDED(producer->recordFace(producerObservation(config,generation,1,face),draws[1][face])),"bounce follows fresh irradiance completion and samples actual immutable native cube resources");bounce->sourceFace(face);bounce->vertical(face);bounce->mips(face);}bounce->convolution(false);
        filterCounts.expectSourceArrays(2 * generation);
        const auto attemptsBefore = filterCounts.publicationAttempts();
        if (generation == 1)
        {
            // The six submitted bounce faces can retire before the gate blocks radiance.
            Gate held(device, queue);
            producerUntil(*producer, [&]{ return producer->policy().stage() == ReflectionProbeUpdateStage::AwaitPublication; });
            check(filterCounts.publicationAttempts() == attemptsBefore, "radiance submission does not publish");
            filterCounts.expectCommands(11, 4, 14, "radiance reuses a retired source context and remains in flight");
            for (unsigned attempt = 1; attempt <= 2; ++attempt)
            {
                check(producer->poll() == E_PENDING && !producer->retired() &&
                      producer->policy().stage() == ReflectionProbeUpdateStage::AwaitPublication &&
                      producer->policy().faceCount() == 12 && !producer->published().valid(),
                      "held radiance fence preserves the pending faces and prevents first publication");
                check(filterCounts.publicationAttempts() == attemptsBefore + attempt,
                      "a blocked publication attempt is traced on each poll");
                filterCounts.expectPublicationReleases(0, "a blocked attempt cannot clear publication source targets");
            }
            held.release();
        }
        producerUntil(*producer,[&]{return producer->published().valid()&&producer->published().witness->generation==generation&&producer->retired();});auto published=producer->published();check(published.valid()&&published.witness->faces.size()==12,"publish only complete two-phase six-face native generation");generations[generation-1]=published;
        check(filterCounts.publicationAttempts() >= attemptsBefore + (generation == 1 ? 3u : 1u),
              "each completed publication traces a policy attempt after its final fence");
        filterCounts.expectPublicationReleases(generation, "each completed publication clears its source targets once");
        filterCounts.expect(1, 2 * generation - 1, generation, generation,
                            "bounce filter reuses the retired working set and allocates only fresh radiance");
        check(published.irradiance.resource() == freshIrradiance.resource() &&
              published.radiance.resource() != published.irradiance.resource(),
              "publication owns distinct radiance and irradiance textures used by the producer");
        if (generation > 1)
        {
            check(published.radiance.resource() != generations[0].radiance.resource() &&
                  published.irradiance.resource() != generations[0].irradiance.resource(),
                  "each published generation owns fresh radiance and irradiance textures");
        }
        for (unsigned phase = 0; phase < 2; ++phase)
        {
            const auto& target = draws[phase][0]->capturedTarget;
            check(target && target->GetDesc().DepthOrArraySize == 6 &&
                  std::none_of(sourceTargets.begin(), sourceTargets.end(), [&](const auto& priorTarget) {
                      return priorTarget.Get() == target.Get();
                  }), "a fresh six-slice source texture for each phase and generation");
            sourceTargets[2 * (generation - 1) + phase] = target;
            for (unsigned face = 0; face < 6; ++face)
            {
                const auto& draw = draws[phase][face];
                check(draw->capturedTarget.Get() == target.Get() && draw->capturedSlice == face,
                      "every source face uses its own slice of the shared phase texture");
                evidence.pair(generation,phase?"bounce":"direct","source",face,0,sourceSize,
                              draw->source.read(true),originals[phase][face]);
                if (generation == 1 && phase == 0)
                {
                    firstDirect[face].resource = target;
                    firstDirect[face].slice = draw->capturedSlice;
                }
            }
        }
        CloudCommandContext reads;check(SUCCEEDED(reads.create(device,queue))&&SUCCEEDED(reads.begin()),"producer final immutable source/output audit consumer");std::array<Readback,6> ir;std::array<Readback,36> rad;for(unsigned face=0;face<6;++face){ir[face].record(device,reads.list(),published.irradiance.resource(),face);for(unsigned mip=0;mip<levelCount(resolution);++mip)rad[face*6+mip].record(device,reads.list(),published.radiance.resource(),mip+face*6);}check(SUCCEEDED(reads.submit())&&SUCCEEDED(reads.wait(30000)),"authoritative consumer completion before original producer pixels are read");
        for (unsigned face = 0; face < 6; ++face)
        {
            retainedIrradiance[generation - 1][face] = evidence.pair(generation, "direct", "irradiance",
                face, 0, irradianceSize, ir[face].read(true), direct->read(direct->irradiance, irradianceSize, false, int(face)));
            for (unsigned mip = 0; mip < levelCount(resolution); ++mip)
                retained[generation - 1][face * 6 + mip] = evidence.pair(generation, "bounce", "radiance",
                    face, mip, resolution >> mip, rad[face * 6 + mip].read(true), bounce->read(bounce->radiance, resolution >> mip, false, int(face), mip));
        }
        // The next independent stock direct source consumes prior radiance,
        // while its unused prior irradiance remains the preceding direct map.
        std::swap(bounce->irradiance,direct->irradiance);previous=std::move(bounce);
    }
    // A real native counterfactual filters generation one's direct source as
    // radiance, removing the bounce instead of merely relabeling metadata.
    NativeReflectionProbeFilter noBounce;ReflectionProbeFilterConfig filterConfig;filterConfig.resolution=resolution;check(SUCCEEDED(noBounce.create(device,filterConfig,firstDirect)),"missing-bounce control consumes actual native direct GPU sources");CloudCommandContext control;check(SUCCEEDED(control.create(device,queue))&&SUCCEEDED(control.begin())&&noBounce.recordSources(control.list())&&noBounce.recordRadiance(control.list()),"actual GPU counterfactual omits the bounce source sequence");std::array<Readback,6> missing;for(unsigned face=0;face<6;++face)missing[face].record(device,control.list(),noBounce.radiance(),2+face*6);check(SUCCEEDED(control.submit())&&SUCCEEDED(control.wait(30000)),"counterfactual actual GPU completion");GlOracle glMissing;glMissing.producerSource(1,bootstrap.radiance,0,false);for(unsigned face=0;face<6;++face){glMissing.sourceFace(face);glMissing.vertical(face);glMissing.mips(face);}glMissing.convolution(false);for(unsigned face=0;face<6;++face){const auto native=missing[face].read(true),gl=glMissing.read(glMissing.radiance,resolution>>2,false,int(face),2);evidence.pair(1,"missing-bounce","radiance",face,2,resolution>>2,native,gl);evidence.controlNative+=differences(retained[0][face*6+2],native,packedBound);const auto name="producer-g1-bounce-radiance-face"+std::to_string(face)+"-mip2-gl.bin";evidence.controlGL+=differences(readFile(output.folder/name),gl,packedBound);}
    const auto completedAttempts = filterCounts.publicationAttempts();
    check(SUCCEEDED(producer->begin(3)), "begin update whose reused filter storage stays in flight through cancellation");
    for (unsigned face = 0; face < 6; ++face)
    {
        auto draw = std::make_shared<ProducerDraw>(device, pipeline, 3, 2);
        check(SUCCEEDED(producer->recordFace(producerObservation(config, 3, 0, face), draw)),
              "record each direct source face for the canceled filter");
    }
    {
        Gate held(device, queue);
        producerUntil(*producer, [&]{ return producer->policy().stage() == ReflectionProbeUpdateStage::AwaitIrradianceFence; });
        filterCounts.expect(1, 4, 3, 2, "canceled filter owns reused working storage and fresh irradiance");
        producer->cancel();
        check(!producer->retired() && producer->begin(4) == E_PENDING,
              "canceled filter blocks replacement until its real fence");
        filterCounts.expectCommands(26, 10, 35, "cancellation cannot retire a blocked filter context");
        const auto stillPublished = producer->published();
        check(stillPublished.witness == generations[1].witness &&
              stillPublished.radiance.resource() == generations[1].radiance.resource() &&
              stillPublished.irradiance.resource() == generations[1].irradiance.resource(),
              "canceled filter keeps the prior complete publication");
        held.release();
        producerUntil(*producer, [&]{ return producer->retired(); });
        filterCounts.expectCommands(26, 10, 36, "canceled filter context retires after its fence");
    }
    check(SUCCEEDED(producer->begin(4)),
          "begin source cancellation case while previous publication remains immutable");
    {
        Gate held(device, queue);
        auto draw = std::make_shared<ProducerDraw>(device, pipeline, 4, 2);
        const std::weak_ptr<ProducerDraw> canceled = draw;
        check(SUCCEEDED(producer->recordFace(producerObservation(config, 4, 0, 0), draw)),
              "submit real canceled source draw behind held GPU gate");
        draw.reset();
        producer->cancel();
        check(!canceled.expired() && !producer->retired(),
              "cancel retains actual source callback, descriptors and resources until real fence");
        const auto before = GetTickCount64();
        check(SUCCEEDED(producer->poll()) && GetTickCount64() - before < 1000,
              "poll has no hidden wait behind blocked queue");
        check(producer->begin(5) == E_PENDING &&
              producer->published().radiance.resource() == generations[1].radiance.resource(),
              "replacement cannot consume canceled unretired resources or replace prior publication");
        filterCounts.expectCommands(26, 11, 36, "replacement reuses retired filter commands but cannot retire its blocked face");
        held.release();
        producerUntil(*producer, [&]{ return producer->retired(); });
        check(canceled.expired(), "cancel callback is released only after real authoritative retirement");
    }
    filterCounts.expectCommands(26, 11, 37, "all submitted command contexts retire exactly once");
    filterCounts.expect(1, 4, 3, 2, "canceled work retires without allocating or reusing further filter storage");
    filterCounts.expectSourceArrays(6);
    check(filterCounts.publicationAttempts() == completedAttempts, "canceled work does not attempt publication");
    filterCounts.expectPublicationReleases(2, "canceled work does not clear targets through the publication path");
    check(producer->published().witness->generation==2,"cancellation preserves previous complete published generation");producer.reset();
    CloudCommandContext after;
    check(SUCCEEDED(after.create(device, queue)) && SUCCEEDED(after.begin()),
          "consumer retains both published generations after producer destruction");
    std::array<std::array<Readback, 36>, 2> preserved;
    std::array<std::array<Readback, 6>, 2> preservedIrradiance;
    for (unsigned generation = 0; generation < 2; ++generation)
    {
        for (unsigned face = 0; face < 6; ++face)
        {
            preservedIrradiance[generation][face].record(device, after.list(), generations[generation].irradiance.resource(), face);
            for (unsigned mip = 0; mip < 6; ++mip)
                preserved[generation][face * 6 + mip].record(device, after.list(), generations[generation].radiance.resource(), mip + face * 6);
        }
    }
    check(SUCCEEDED(after.submit()) && SUCCEEDED(after.wait(30000)), "retained immutable native generation consumer completes");
    for (unsigned generation = 0; generation < 2; ++generation)
    {
        for (unsigned face = 0; face < 6; ++face)
        {
            check(preservedIrradiance[generation][face].read(true) == retainedIrradiance[generation][face],
                  "every original irradiance pixel remains unchanged across replacement, cancel and producer destruction");
            for (unsigned mip = 0; mip < 6; ++mip)
            {
                const auto pixels = preserved[generation][face * 6 + mip].read(true);
                check(pixels == retained[generation][face * 6 + mip],
                      "every original radiance pixel remains unchanged across replacement, cancel and producer destruction");
                const auto name = "producer-g" + std::to_string(generation + 1) + "-retained-radiance-face" +
                    std::to_string(face) + "-mip" + std::to_string(mip) + "-native.bin";
                writeFile(output.folder / name, pixels);
                output.files.push_back(name);
                ++evidence.retainedCount;
            }
        }
    }
    std::cout << "Probe producer working storage allocations=1 reuses=4 irradianceOutputs=3 radianceOutputs=2 retainedIrradianceFaces=12\n";
    std::cout << "Probe producer source target arrays=6 individualFaceTargets=0\n";
    std::cout << "Probe producer command contexts created=26 reused=11 retired=37\n";
    std::cout << "Probe producer source targets cleared on two completed publications only\n";
    evidence.report();
}
static void cpu(){check(levelCount(64)==6&&levelCount(512)==9,"stock scratch/radiance chain ends at2, not1");for(unsigned size:{64u,128u,256u,512u}){ReflectionProbeFilterConfig config;config.resolution=size;config.hdr=true;check(config.valid(),"all original viewer probe resolutions are representable");}for(unsigned size:{0u,1u,16u,32u,63u,65u,1024u}){ReflectionProbeFilterConfig config;config.resolution=size;check(!config.valid(),"invalid/out-of-viewer-profile resolutions reject before GPU creation");}for(unsigned face=0;face<6;++face){const auto matrix=faceMatrix(face);for(unsigned row=0;row<3;++row){float square=0;for(unsigned col=0;col<3;++col)square+=matrix[col*4+row]*matrix[col*4+row];check(square==1,"independent original cube rotation has unit cardinal axes");}}check(channel(0xffffffffu,0)==2047&&channel(0xffffffffu,1)==2047&&channel(0xffffffffu,2)==1023,"packed R11/G11/B10 channel order is explicit");check(!finiteChannel(1984,0)&&!finiteChannel(1984,1)&&!finiteChannel(992,2),"all packed NaN/infinite channel encodings reject");check(sourceSize==256&&irradianceSize==16&&packedBound==1,"source and filter formats/dimensions/bounds are pinned before hardware execution");std::cout<<"PASS native reflection probe filtering CPU checks="<<checks<<" devices=0 GLContexts=0"<<std::endl;}
} // namespace probe_filter_test

int main(int argc,char** argv){namespace t=probe_filter_test;t::cpu();if(argc==2&&!std::strcmp(argv[1],"--cpu-only"))return 0;::require(argc==3&&!std::strcmp(argv[1],"--output"),"usage: --cpu-only | --output <new-directory>");using Microsoft::WRL::ComPtr;ComPtr<ID3D12Debug> debugLayer;::require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debugLayer))),"native probe hardware debug layer");debugLayer->EnableDebugLayer();ComPtr<IDXGIFactory6> factory;ComPtr<IDXGIAdapter1> adapter;ComPtr<ID3D12Device> device;::require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"native probe hardware factory");for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at){DXGI_ADAPTER_DESC1 desc{};::require(SUCCEEDED(adapter->GetDesc1(&desc)),"native probe adapter identity");if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))){std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl;break;}adapter.Reset();}::require(device!=nullptr,"native probe refuses WARP/software hardware proof");ComPtr<ID3D12InfoQueue> info;::require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(1000000)),"native probe complete debug queue");D3D12_COMMAND_QUEUE_DESC queueDesc{};ComPtr<ID3D12CommandQueue> queue;::require(SUCCEEDED(device->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&queue))),"native probe direct queue");Context context;const auto* renderer=reinterpret_cast<const char*>(glGetString(GL_RENDERER));::require(renderer!=nullptr,"actual unchanged stock GL renderer");t::Artifacts output(std::filesystem::absolute(std::filesystem::u8path(argv[2])));output.stockCopies();std::array<t::Result,t::caseCount> baseline;for(unsigned at=0;at<t::caseCount;++at){std::cout<<"Probe filter case"<<at<<std::endl;baseline[at]=t::run(output,"case"+std::to_string(at),at,0,device.Get(),queue.Get());}for(unsigned control=0;control<t::controlCount;++control){const auto name=control?"control-HDR-clamp-loss":"control-face-orientation-loss";std::cout<<"Probe filter "<<name<<std::endl;const auto loss=t::run(output,name,1,control+1,device.Get(),queue.Get());for(unsigned face=0;face<6;++face){output.changedNative[control]+=t::differences(baseline[1].radianceNative[face],loss.radianceNative[face],t::packedBound);output.changedGL[control]+=t::differences(baseline[1].radianceGL[face],loss.radianceGL[face],t::packedBound);}}
    t::producerCampaign(output,device.Get(),queue.Get());::require(info->GetNumMessagesDiscardedByMessageCountLimit()==0,"no discarded native probe debug messages");for(UINT64 at=0;at<info->GetNumStoredMessages();++at){SIZE_T size=0;::require(SUCCEEDED(info->GetMessage(at,nullptr,&size)),"native probe debug size");std::vector<unsigned char> bytes(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());::require(SUCCEEDED(info->GetMessage(at,message,&size)),"native probe complete debug message");if(message->Severity<=D3D12_MESSAGE_SEVERITY_WARNING){std::cerr<<message->pDescription<<std::endl;::require(false,"no new/unclassified native reflection-probe warnings/errors/corruption");}}::require(glGetError()==GL_NO_ERROR&&debugErrors==0,"no original GL correctness errors");output.report(renderer);std::cout<<"PASS native reflection probe filtering GPU cases=3 controls=2 allFaces=6 allStockMipLevels=6 allOriginalPixels=1 boundsChanged=0 GLImageUploadsToNative=0"<<std::endl;return 0;}
