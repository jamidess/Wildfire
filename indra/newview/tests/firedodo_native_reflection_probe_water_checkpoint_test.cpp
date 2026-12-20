// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Stock CopyDepth checkpoint oracle and a separate native source-water smoke.
// Every sampled scene image is independently drawn on its own API's GPU.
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
#include <limits>
#include <memory>
#include <string>
#include <vector>
#include "../firedodo_native_reflection_probe_water_checkpoint.h"
#include "../firedodo_native_reflection_probe_producer.h"
#include "../firedodo_native_water_scene_recorder.h"
#include "../firedodo_native_terrain_compose.h"
#include "../firedodo_native_cloud_commands.h"
#pragma warning(push)
#pragma warning(disable:4716)
#define main nativeProbeWaterUnusedGlowMain
#include "firedodo_gl_glow_linked_test.cpp"
#undef main
#pragma warning(pop)

namespace probe_water_checkpoint_test {
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
constexpr unsigned sourceSize=256;
// Fixed before hardware execution. Point copies are bit exact. Linear copies
// admit one destination storage unit per positive half/D24 component.
constexpr unsigned linearHalfBound=1,linearDepthBound=1;
static unsigned checks=0;
static void check(bool ok,const std::string& text){++checks;::require(ok,text);}
static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* image,
    D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
{
    if(before==after)return;
    D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition={image,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};list->ResourceBarrier(1,&b);
}
static std::vector<std::uint8_t> file(const std::string& name)
{
    std::ifstream input(name,std::ios::binary);check(bool(input),"read original shader");
    return {std::istreambuf_iterator<char>(input),{}};
}
static std::string stock(const std::string& name)
{
    const auto value=file("indra/newview/app_settings/shaders/"+name);return {value.begin(),value.end()};
}
static void save(const std::filesystem::path& name,const std::vector<std::uint8_t>& bytes)
{
    std::ofstream output(name,std::ios::binary);check(bool(output),"create original checkpoint artifact");
    output.write(reinterpret_cast<const char*>(bytes.data()),std::streamsize(bytes.size()));
    check(bool(output),"save every checkpoint pixel");
}
static std::uint32_t word(const std::vector<std::uint8_t>& bytes,std::size_t at)
{std::uint32_t value=0;std::memcpy(&value,bytes.data()+at,4);return value;}
static std::uint16_t half(const std::vector<std::uint8_t>& bytes,std::size_t at)
{std::uint16_t value=0;std::memcpy(&value,bytes.data()+at,2);return value;}
static WaterSceneSampling sampling(bool linear)
{
    WaterSceneSampling result;result.captured=true;
    for(auto& value:result.samplers)value.filter=linear?WaterSceneFilter::Linear:WaterSceneFilter::Point;
    return result;
}

struct Readback {
    Com<ID3D12Resource> buffer;D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 allocation=0;unsigned width=0,height=0,pixelBytes=0;
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* image,
        D3D12_RESOURCE_STATES state)
    {
        const auto desc=image->GetDesc();width=unsigned(desc.Width);height=desc.Height;
        pixelBytes=desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT?8u:
            desc.Format==DXGI_FORMAT_R32G32B32A32_FLOAT?16u:desc.Format==DXGI_FORMAT_R8_UNORM?1u:4u;
        check(desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT || desc.Format==DXGI_FORMAT_R24G8_TYPELESS ||
            desc.Format==DXGI_FORMAT_R32_TYPELESS || desc.Format==DXGI_FORMAT_R32_FLOAT ||
            desc.Format==DXGI_FORMAT_R32G32B32A32_FLOAT || desc.Format==DXGI_FORMAT_R8_UNORM,
            "read original half/D24/D32 or private sampling float/R8 storage only");
        device->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&allocation);
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC target{};target.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        target.Width=allocation;target.Height=target.DepthOrArraySize=target.MipLevels=1;
        target.SampleDesc.Count=1;target.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        check(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&target,
            D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&buffer))),"owned complete checkpoint readback");
        transition(list,image,state,D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=image;
        from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;to.pResource=buffer.Get();
        to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;to.PlacedFootprint=footprint;
        list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        transition(list,image,D3D12_RESOURCE_STATE_COPY_SOURCE,state);
    }
    std::vector<std::uint8_t> read(bool retired) const
    {
        check(retired && buffer,"GPU retirement is required before checkpoint map");
        const D3D12_RANGE range={0,SIZE_T(allocation)};void* pointer=nullptr;
        check(SUCCEEDED(buffer->Map(0,&range,&pointer)) && pointer,"map retired checkpoint");
        std::vector<std::uint8_t> result(std::size_t(width)*height*pixelBytes);
        for(unsigned y=0;y<height;++y)std::memcpy(result.data()+std::size_t(y)*width*pixelBytes,
            static_cast<const std::uint8_t*>(pointer)+footprint.Offset+std::size_t(y)*footprint.Footprint.RowPitch,
            std::size_t(width)*pixelBytes);
        const D3D12_RANGE empty{};buffer->Unmap(0,&empty);return result;
    }
};

static void pipelineDefaults(D3D12_GRAPHICS_PIPELINE_STATE_DESC& value)
{
    value.SampleMask=UINT_MAX;value.SampleDesc.Count=1;
    value.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    value.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
    value.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;value.RasterizerState.DepthClipEnable=TRUE;
    auto& blend=value.BlendState.RenderTarget[0];blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;
    blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
    blend.LogicOp=D3D12_LOGIC_OP_NOOP;blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
    auto& depth=value.DepthStencilState;depth.DepthEnable=TRUE;depth.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
    depth.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;depth.FrontFace.StencilFailOp=depth.FrontFace.StencilDepthFailOp=
        depth.FrontFace.StencilPassOp=D3D12_STENCIL_OP_KEEP;depth.FrontFace.StencilFunc=D3D12_COMPARISON_FUNC_ALWAYS;
    depth.BackFace=depth.FrontFace;
}

struct NativeSource {
    Com<ID3D12Resource> color,depth;Com<ID3D12RootSignature> root;Com<ID3D12PipelineState> pipeline;
    Com<ID3D12DescriptorHeap> rtv,dsv;
    explicit NativeSource(ID3D12Device* device)
    {
        const char source[]=R"HLSL(
cbuffer Source:register(b0){uint reverseRows;};
struct V{float4 p:SV_Position;};
V vs(uint id:SV_VertexID){V v;float2 uv=float2((id<<1)&2,id&2);v.p=float4(uv*float2(2,-2)+float2(-1,1),0,1);return v;}
struct P{float4 color:SV_Target;float depth:SV_Depth;};
P ps(V v){uint x=(uint)v.p.x,y=(uint)v.p.y;if(reverseRows)y=255-y;
 P p;p.color=float4(float(1+((x/7+3*(y/11))%19))*.03125,
 float(2+((x/13+5*(y/9))%23))*.03125,float(1+((x/17+y/5)%11))*.0625,.5);
 p.depth=float(2+((x/19+3*(y/23))%11))*.0625;return p;}
)HLSL";
        Com<ID3DBlob> vs,ps,error,serialized;
        check(SUCCEEDED(D3DCompile(source,sizeof(source)-1,"original-checkpoint-source",nullptr,nullptr,"vs","vs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&vs,&error)),"compile independent native source vertex");
        check(SUCCEEDED(D3DCompile(source,sizeof(source)-1,"original-checkpoint-source",nullptr,nullptr,"ps","ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&ps,&error)),"compile independent native source fragment");
        D3D12_ROOT_PARAMETER parameter{};parameter.ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameter.Constants.Num32BitValues=1;parameter.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        const D3D12_ROOT_SIGNATURE_DESC rd={1,&parameter,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        check(SUCCEEDED(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error)) &&
            SUCCEEDED(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
                IID_PPV_ARGS(&root))),"native original source root");
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};pipelineDefaults(pd);pd.pRootSignature=root.Get();
        pd.VS={vs->GetBufferPointer(),vs->GetBufferSize()};pd.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        pd.NumRenderTargets=1;pd.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;pd.DSVFormat=DXGI_FORMAT_D32_FLOAT;
        check(SUCCEEDED(device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&pipeline))),"native original source PSO");
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=desc.Height=sourceSize;
        desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;D3D12_CLEAR_VALUE clear{};clear.Format=desc.Format;
        check(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,
            &clear,IID_PPV_ARGS(&color))),"native source half color");
        desc.Format=DXGI_FORMAT_R32_TYPELESS;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        clear={};clear.Format=DXGI_FORMAT_D32_FLOAT;clear.DepthStencil.Depth=1;
        check(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_DEPTH_WRITE,
            &clear,IID_PPV_ARGS(&depth))),"native source D32 depth");
        D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.NumDescriptors=1;hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        check(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtv))),"original source RTV heap");
        hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        check(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&dsv))),"original source DSV heap");
        device->CreateRenderTargetView(color.Get(),nullptr,rtv->GetCPUDescriptorHandleForHeapStart());
        D3D12_DEPTH_STENCIL_VIEW_DESC dv{};dv.Format=DXGI_FORMAT_D32_FLOAT;dv.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(depth.Get(),&dv,dsv->GetCPUDescriptorHandleForHeapStart());
    }
    void record(ID3D12GraphicsCommandList* list,unsigned reverseRows=0,
        const D3D12_CPU_DESCRIPTOR_HANDLE* externalRtv=nullptr)
    {
        const auto handle=externalRtv?*externalRtv:rtv->GetCPUDescriptorHandleForHeapStart();
        const auto z=dsv->GetCPUDescriptorHandleForHeapStart();list->OMSetRenderTargets(1,&handle,FALSE,&z);
        list->SetGraphicsRootSignature(root.Get());list->SetPipelineState(pipeline.Get());
        list->SetGraphicsRoot32BitConstant(0,reverseRows,0);
        const D3D12_VIEWPORT vp={0,0,float(sourceSize),float(sourceSize),0,1};
        const D3D12_RECT rect={0,0,LONG(sourceSize),LONG(sourceSize)};
        list->RSSetViewports(1,&vp);list->RSSetScissorRects(1,&rect);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);list->DrawInstanced(3,1,0,0);
    }
};

struct GlOracle {
    Api api;GLuint sourceProgram=0,copyProgram=0,vao=0,vbo=0,fbo=0;
    GLuint sourceColor=0,sourceDepth=0,color=0,depth=0;
    explicit GlOracle(Extent extent,bool linear,unsigned reverseRows)
    {
        const char fragment[]=R"GLSL(
uniform int reverseRows;out vec4 frag_color;
void main(){uint x=uint(gl_FragCoord.x),y=255u-uint(gl_FragCoord.y);if(reverseRows!=0)y=255u-y;
 frag_color=vec4(float(1u+((x/7u+3u*(y/11u))%19u))*.03125,
 float(2u+((x/13u+5u*(y/9u))%23u))*.03125,float(1u+((x/17u+y/5u)%11u))*.0625,.5);
 gl_FragDepth=float(2u+((x/19u+3u*(y/23u))%11u))*.0625;}
)GLSL";
        sourceProgram=program(stock("class1/interface/copyV.glsl"),fragment);
        copyProgram=program(stock("class1/interface/copyV.glsl"),"#define COPY_DEPTH 1\n"+stock("class1/interface/copyF.glsl"));
        api.glGenVertexArrays(1,&vao);api.glBindVertexArray(vao);api.glGenBuffers(1,&vbo);api.glBindBuffer(GL_ARRAY_BUFFER,vbo);
        // Exact original LLPipeline::mScreenTriangleVB vertex order/topology.
        const float positions[]={-1,1,0,-1,-3,0,3,1,0};api.glBufferData(GL_ARRAY_BUFFER,sizeof(positions),positions,GL_STATIC_DRAW);
        api.glGenFramebuffers(1,&fbo);sourceColor=texture({sourceSize,sourceSize},0,linear);
        sourceDepth=texture({sourceSize,sourceSize},1,linear);color=texture(extent,0,false);depth=texture(extent,2,false);
        glDisable(GL_BLEND);glDisable(GL_CULL_FACE);glDisable(GL_DITHER);glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);glDepthFunc(GL_ALWAYS);glPixelStorei(GL_PACK_ALIGNMENT,1);
        target(sourceColor,sourceDepth,{sourceSize,sourceSize});api.glUseProgram(sourceProgram);
        api.glUniform1i(api.glGetUniformLocation(sourceProgram,"reverseRows"),GLint(reverseRows));draw(sourceProgram);
        target(color,depth,extent);api.glUseProgram(copyProgram);
        api.glUniform1i(api.glGetUniformLocation(copyProgram,"diffuseMap"),0);
        api.glUniform1i(api.glGetUniformLocation(copyProgram,"depthMap"),1);
        api.glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,sourceColor);
        api.glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_2D,sourceDepth);draw(copyProgram);
        api.glActiveTexture(GL_TEXTURE0);check(glGetError()==GL_NO_ERROR && debugErrors==0,"original stock copy shaders execute without GL errors");
    }
    GLuint program(const std::string& vertex,const std::string& fragment)
    {
        const auto result=api.glCreateProgram();
        for(const auto& part:{std::make_pair(GL_VERTEX_SHADER,vertex),std::make_pair(GL_FRAGMENT_SHADER,fragment)})
        {
            const auto shader=api.glCreateShader(part.first);const auto text=std::string("#version 420 core\n")+part.second;
            const char* pointer=text.c_str();api.glShaderSource(shader,1,&pointer,nullptr);api.glCompileShader(shader);
            GLint status=0;api.glGetShaderiv(shader,GL_COMPILE_STATUS,&status);
            if(!status){char log[8192]{};api.glGetShaderInfoLog(shader,sizeof(log),nullptr,log);std::cerr<<log;}
            check(status!=0,"compile original stock checkpoint shader");api.glAttachShader(result,shader);api.glDeleteShader(shader);
        }
        api.glLinkProgram(result);GLint status=0;api.glGetProgramiv(result,GL_LINK_STATUS,&status);
        check(status!=0,"link unchanged stock copyV/copyF");return result;
    }
    GLuint texture(Extent extent,unsigned role,bool linear)
    {
        GLuint result=0;glGenTextures(1,&result);glBindTexture(GL_TEXTURE_2D,result);
        const GLint internal=role==0?GL_RGBA16F:role==1?GL_DEPTH_COMPONENT32F:GL_DEPTH24_STENCIL8;
        const GLenum format=role==0?GL_RGBA:role==1?GL_DEPTH_COMPONENT:GL_DEPTH_STENCIL;
        const GLenum type=role==2?GL_UNSIGNED_INT_24_8:GL_FLOAT;
        glTexImage2D(GL_TEXTURE_2D,0,internal,GLsizei(extent.width),GLsizei(extent.height),0,format,type,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,linear?GL_LINEAR:GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,linear?GL_LINEAR:GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);return result;
    }
    void target(GLuint c,GLuint z,Extent extent)
    {
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,c,0);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,z,0);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);glReadBuffer(GL_COLOR_ATTACHMENT0);
        check(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"complete original color/depth checkpoint");
        glViewport(0,0,GLsizei(extent.width),GLsizei(extent.height));
    }
    void draw(GLuint p)
    {
        api.glUseProgram(p);api.glBindVertexArray(vao);api.glBindBuffer(GL_ARRAY_BUFFER,vbo);
        const auto position=api.glGetAttribLocation(p,"position");check(position>=0,"original copy vertex attribute");
        api.glVertexAttribPointer(GLuint(position),3,GL_FLOAT,GL_FALSE,3*sizeof(float),nullptr);
        api.glEnableVertexAttribArray(GLuint(position));glDrawArrays(GL_TRIANGLES,0,3);
    }
    std::vector<std::uint8_t> read(GLuint image,Extent extent,unsigned role)
    {
        const unsigned size=role==0?8u:4u;std::vector<std::uint8_t> raw(std::size_t(extent.width)*extent.height*size),result(raw.size());
        api.glGetTextureImage(image,0,role==0?GL_RGBA:role==1?GL_DEPTH_COMPONENT:GL_DEPTH_STENCIL,
            role==0?GL_HALF_FLOAT:role==1?GL_FLOAT:GL_UNSIGNED_INT_24_8,GLsizei(raw.size()),raw.data());
        for(unsigned y=0;y<extent.height;++y)std::memcpy(result.data()+std::size_t(y)*extent.width*size,
            raw.data()+std::size_t(extent.height-1-y)*extent.width*size,std::size_t(extent.width)*size);
        check(glGetError()==GL_NO_ERROR && debugErrors==0,"original GL storage readback without error");return result;
    }
    ~GlOracle()
    {
        api.glUseProgram(0);api.glDeleteProgram(sourceProgram);api.glDeleteProgram(copyProgram);
        for(auto image:{sourceColor,sourceDepth,color,depth})glDeleteTextures(1,&image);
        api.glDeleteFramebuffers(1,&fbo);api.glDeleteBuffers(1,&vbo);api.glDeleteVertexArrays(1,&vao);
    }
};

#include "firedodo_native_reflection_probe_water_sampling_fixture.h"

struct Pair {std::vector<std::uint8_t> nativeColor,glColor,nativeDepth,glDepth;unsigned maximumHalf=0,maximumDepth=0;};
static Pair run(ID3D12Device* device,ID3D12CommandQueue* queue,Extent extent,bool linear,unsigned control,
    const std::filesystem::path& folder,const std::string& name)
{
    NativeSource source(device);ReflectionProbeWaterCheckpoint checkpoint;std::string diagnostic;
    check(SUCCEEDED(checkpoint.create(device,{sourceSize,sourceSize},extent,sampling(linear),&diagnostic)),"create actual native stock-format water checkpoint");
    CloudCommandContext commands;check(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),"checkpoint caller-list commands");
    source.record(commands.list(),control);Readback sourceColor,sourceDepth,color,depth,aliasColor,aliasDepth;
    sourceColor.record(device,commands.list(),source.color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET);
    sourceDepth.record(device,commands.list(),source.depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE);
    check(checkpoint.record(commands.list(),source.color.Get(),source.color.Get())==E_INVALIDARG && !checkpoint.recorded(),"alias rejects before changing native checkpoint state");
    check(checkpoint.record(commands.list(),checkpoint.color(),source.depth.Get())==E_INVALIDARG && !checkpoint.recorded(),
        "checkpoint cannot sample its own color output, including same-extent source case");
    check(SUCCEEDED(checkpoint.record(commands.list(),source.color.Get(),source.depth.Get())) && checkpoint.recorded(),"actual stock copy checkpoint record");
    aliasColor.record(device,commands.list(),checkpoint.glRowColor(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    aliasDepth.record(device,commands.list(),checkpoint.glRowDepth(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    check(checkpoint.record(commands.list(),source.color.Get(),source.depth.Get())==E_INVALIDARG,"checkpoint descriptor generation cannot be reused");
    color.record(device,commands.list(),checkpoint.color(),D3D12_RESOURCE_STATE_RENDER_TARGET);
    depth.record(device,commands.list(),checkpoint.depth(),D3D12_RESOURCE_STATE_DEPTH_WRITE);
    check(checkpoint.depth()->GetDesc().Format==DXGI_FORMAT_R24G8_TYPELESS,"actual checkpoint retains D24 precision");
    GlOracle gl(extent,linear,control);Pair result;
    result.glColor=gl.read(gl.color,extent,0);result.glDepth=gl.read(gl.depth,extent,2);
    check(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"checkpoint original GPU pixels retire");
    const auto sourceNativeColor=sourceColor.read(true),sourceGlColor=gl.read(gl.sourceColor,{sourceSize,sourceSize},0);
    const auto sourceNativeDepth=sourceDepth.read(true),sourceGlDepth=gl.read(gl.sourceDepth,{sourceSize,sourceSize},1);
    const auto originalAliasColor=aliasColor.read(true),originalAliasDepth=aliasDepth.read(true);
    save(folder/(name+"-source-native-half.bin"),sourceNativeColor);
    save(folder/(name+"-source-gl-half.bin"),sourceGlColor);
    save(folder/(name+"-source-native-d32.bin"),sourceNativeDepth);
    save(folder/(name+"-source-gl-d32.bin"),sourceGlDepth);
    save(folder/(name+"-alias-native-half.bin"),originalAliasColor);
    save(folder/(name+"-alias-native-d32.bin"),originalAliasDepth);
    check(sourceNativeColor==sourceGlColor && sourceNativeDepth==sourceGlDepth,
        "independent native/GL authored source half and D32 bits are exact");
    check(originalAliasColor.size()==sourceNativeColor.size() && originalAliasDepth.size()==sourceNativeDepth.size(),
        "complete original source alias pixel counts");
    for(unsigned row=0;row<sourceSize;++row)
    {
        const auto originalRow=sourceSize-1-row;
        check(std::memcmp(originalAliasColor.data()+std::size_t(row)*sourceSize*8,
            sourceNativeColor.data()+std::size_t(originalRow)*sourceSize*8,sourceSize*8)==0 &&
            std::memcmp(originalAliasDepth.data()+std::size_t(row)*sourceSize*4,
            sourceNativeDepth.data()+std::size_t(originalRow)*sourceSize*4,sourceSize*4)==0,
            "every original alias half/D32 bit equals GPU row-reversed source storage");
    }
    result.nativeColor=color.read(true);result.nativeDepth=depth.read(true);
    check(result.nativeColor.size()==result.glColor.size() && result.nativeDepth.size()==result.glDepth.size(),"complete original checkpoint pixel counts");
    save(folder/(name+"-native-half.bin"),result.nativeColor);save(folder/(name+"-gl-half.bin"),result.glColor);
    save(folder/(name+"-native-d24.bin"),result.nativeDepth);save(folder/(name+"-gl-d24s8.bin"),result.glDepth);
    for(std::size_t at=0;at<result.nativeColor.size();at+=2)
    {
        const auto a=half(result.nativeColor,at),b=half(result.glColor,at);
        check((a&0xfc00)!=0x7c00 && (b&0xfc00)!=0x7c00 && !(a&0x8000) && !(b&0x8000),"positive finite original checkpoint half components");
        const unsigned delta=a>b?unsigned(a-b):unsigned(b-a);result.maximumHalf=std::max(result.maximumHalf,delta);
        check(delta<=(linear?linearHalfBound:0u),"every original half checkpoint component obeys fixed storage bound");
    }
    for(std::size_t at=0;at<result.nativeDepth.size();at+=4)
    {
        const auto a=word(result.nativeDepth,at)&0xffffffu,b=word(result.glDepth,at)>>8;
        const unsigned delta=a>b?a-b:b-a;result.maximumDepth=std::max(result.maximumDepth,delta);
        check(delta<=(linear?linearDepthBound:0u),"every original D24 checkpoint depth obeys fixed storage bound");
    }
    if(!linear && !control)sampleCheckpoint(device,queue,checkpoint,gl,extent,folder,name);
    return result;
}

static std::array<float,16> identity()
{std::array<float,16> value{};for(unsigned i=0;i<4;++i)value[i*5]=1;return value;}

// Independent authored geometry/normal/lighting for the mode11 runtime smoke.
// This is not an oracle for the full linked class3 water shader.
struct SmokeDraw final:ReflectionProbeNativeSourceDraw {
    Com<ID3D12Device> device;NativeSource source;
    ReflectionProbeGpuSourceInputs environment;
    ReflectionProbeWaterCheckpoint checkpoint;
    std::shared_ptr<WaterExclusionRenderer> exclusion;
    std::unique_ptr<NativeWaterSceneRecorder> water;
    WaterSceneComposer composer;Readback output;
    bool called=false;
    explicit SmokeDraw(ID3D12Device* value):device(value),source(value){}
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* target,D3D12_CPU_DESCRIPTOR_HANDLE rtv,
        const ReflectionProbeFaceObservation& observation,const ReflectionProbeGpuSourceInputs& inputs) override
    {
        check(!called && inputs.matchesDevice(device.Get()) && inputs.radiance.valid() &&
            inputs.irradiance.empty() && inputs.irradianceScale==0,
            "actual producer direct callback supplies bootstrap and typed null irradiance");
        called=true;environment=inputs;const Id frame=observation.frame,revision=1;
        const Extent mainExtent{319,181};
        source.record(list,0,&rtv);
        WaterExclusionSnapshot mask;
        check(mask.capture({frame,revision,801,1},mainExtent,nullptr,0)==GrassCheck::Ready,
            "authored empty exclusion invocation explicitly produces a native clear-white mask");
        exclusion=std::make_shared<WaterExclusionRenderer>();
        check(SUCCEEDED(exclusion->create(device.Get(),mask)) && SUCCEEDED(exclusion->record(list)),
            "actual native exclusion producer is recorded on source callback list");
        check(SUCCEEDED(checkpoint.create(device.Get(),{sourceSize,sourceSize},mainExtent,sampling(false))) &&
            SUCCEEDED(checkpoint.record(list,target,source.depth.Get())),
            "actual source callback writes native main-sized color/D24 checkpoint");
        NativeWaterSceneInputs scene;
        check(SUCCEEDED(scene.captureProbeCheckpoint(device.Get(),frame,revision,{sourceSize,sourceSize},
            mainExtent,exclusion->texture(),sampling(false))),"typed source water checkpoint dimensions remain independent");
        check(scene.preflight(device.Get(),target,source.depth.Get())==E_INVALIDARG &&
            scene.preflight(device.Get(),checkpoint.color(),checkpoint.color())==E_INVALIDARG,
            "water checkpoint rejects wrong source dimensions and alias before GPU record");
        std::array<WaterVertex,4> vertices{};
        vertices[0].position={-.75f,-.75f,.25f};vertices[0].uv={0,1};
        vertices[1].position={-.75f,.75f,.25f};vertices[1].uv={0,0};
        vertices[2].position={.75f,-.75f,.25f};vertices[2].uv={1,1};
        vertices[3].position={.75f,.75f,.25f};vertices[3].uv={1,0};
        for(auto& value:vertices)value.normal={0,0,1};
        const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
        SkyTextureSnapshot normal;normal.resource=802;normal.revision=1;normal.role=SkyTextureRole::Environment;
        normal.format=SkyTextureFormat::LinearRGBA8;normal.u=normal.v=SkyTextureWrap::Repeat;
        normal.filter=SkyTextureFilter::Point;normal.mips={{1,1,{192,96,255,255}}};
        normal.revision=skyTextureContentRevision(normal);
        WaterDrawSource draw;draw.resource=803;draw.revision=1;draw.vertices=vertices.data();draw.vertexCount=vertices.size();
        draw.indices=indices.data();draw.indexCount=indices.size();
        WaterParameters parameters;parameters.productionOptics=parameters.productionLighting=parameters.productionProbeSelection=true;
        parameters.productionProbeLevel=0;parameters.comparisonColorPrecision=WaterColorPrecision::Float16;
        parameters.normalScale={1,1,1};parameters.fresnelOffset=.4f;parameters.blurMultiplier=.25f;
        parameters.refScale=.3f;parameters.specular={1,.8f,.6f};parameters.lightDirection={0,0,1};
        parameters.eye={0,0,10.25f};
        WaterSnapshot packet;
        check(packet.capture({frame,revision,804,1},&draw,1,&normal,1,parameters)==WaterCheck::Ready,
            "source-water smoke owns authored original quad and normal asset");
        WaterDrawMatrices matrices;matrices.modelView=identity();matrices.modelView[11]=-10.25f;
        matrices.modelViewProjection=identity();matrices.modelViewProjection[10]=-.0625f;
        matrices.modelViewProjection[11]=.265625f;
        matrices.glModelViewProjection=identity();matrices.glModelViewProjection[10]=-.125f;
        matrices.glModelViewProjection[11]=-.46875f;matrices.glClipCaptured=true;
        matrices.normalTransform[0]=matrices.normalTransform[5]=matrices.normalTransform[10]=1;
        WaterFrameView view;view.width=view.height=sourceSize;view.matrices={matrices};
        TerrainLightingParameters illumination;illumination.sunlight={1,.8f,.6f};illumination.ambient={.1f,.1f,.1f};
        WaterReflectionPolicy policy;policy.enabled=policy.radianceAvailable=true;policy.irradianceAvailable=false;
        policy.resolution=64;policy.configuredCapacity=1;policy.activeMaps=1;policy.maxProbeLod=5;
        WaterAtmosphereParameters atmosphere;WaterLightingSnapshot lighting;
        check(lighting.capture(frame,revision,illumination,policy,&parameters.environmentTransform,&atmosphere)==WaterLightingCheck::Ready,
            "authored scalar atmosphere/lighting without any CPU probe bank");
        WaterProbeArraySnapshot local;
        check(local.captureEmpty(frame,revision,805,1)==WaterProbeArrayCheck::Ready,"native source default sphere has no local CPU cubes");
        WaterProbeInfluence influence;influence.sphere={0,0,0,4096};
        influence.parameters={inputs.irradianceScale,inputs.radianceScale,1,-1000};influence.index={0,-1,0,0};
        std::array<std::int32_t,WaterProbeVolumeSnapshot::bucketCount> buckets{};buckets.fill(1);
        WaterProbeVolumeSnapshot volume;
        check(volume.capture(frame,revision,806,1,{influence},buckets)==WaterProbeVolumeCheck::Ready,
            "native source default sphere retains producer phase factors");
        TerrainPipelineConfig config;config.layout=CloudTargetLayout::ViewerHDR;
        config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
        auto originalProjection=identity(),originalInverse=identity();
        originalProjection[10]=-.125f;originalProjection[11]=-1.75f;
        originalInverse[10]=-8;originalInverse[11]=-14;
        WaterSourceCamera camera;
        check(camera.capture(frame,revision,originalProjection,originalInverse) &&
            camera.matchesProjectionGL(observation.projection) &&
            camera.matchesDraw(matrices.modelView,matrices.glModelViewProjection),
            "source smoke camera is the original GL projection/inverse and actual draw camera");
        std::string createDiagnostic;
        const auto create=[&](NativeWaterSceneRecorder& destination,const ReflectionProbeGpuSourceInputs& lease,
            const WaterProbeSnapshot* cpuProbe,const WaterProbeVolumeSnapshot& influenceVolume,
            const WaterSourceCamera* originalCamera) {
            std::string diagnostic;const auto hr=destination.create(device.Get(),config,packet,view,scene,&diagnostic,&lighting,
                cpuProbe,&local,&influenceVolume,true,nullptr,nullptr,false,nullptr,nullptr,false,nullptr,&lease,originalCamera);
            createDiagnostic=diagnostic;
            if(FAILED(hr) && !diagnostic.empty())std::cerr<<diagnostic<<std::endl;return hr;
        };
        NativeWaterSceneRecorder rejected;WaterProbeSnapshot unusedCpuBank;
        WaterProbeMip cpuMip;cpuMip.width=cpuMip.height=1;cpuMip.rgba.assign(24,.25f);
        check(unusedCpuBank.capture(frame,revision,808,1,{cpuMip})==WaterProbeCheck::Ready,
            "CPU/native mix negative uses a genuinely ready independently authored CPU bank");
        check(create(rejected,inputs,&unusedCpuBank,volume,&camera)==E_INVALIDARG && !rejected.ready(),
            "mode11 rejects a mixed CPU/native probe provider before recording");
        auto invalid=inputs;invalid.irradiance=invalid.radiance;
        check(create(rejected,invalid,nullptr,volume,&camera)==E_INVALIDARG && !rejected.ready(),
            "mode11 rejects wrong-role aliased cube leases before recording");
        auto wrong=influence;wrong.parameters[1]+=1;WaterProbeVolumeSnapshot wrongVolume;
        check(wrongVolume.capture(frame,revision,807,1,{wrong},buckets)==WaterProbeVolumeCheck::Ready &&
            create(rejected,inputs,nullptr,wrongVolume,&camera)==E_INVALIDARG,
            "mode11 rejects mismatching phase-weight metadata");
        auto staleCamera=camera;++staleCamera.revision;
        check(create(rejected,inputs,nullptr,volume,nullptr)==E_INVALIDARG &&
            create(rejected,inputs,nullptr,volume,&staleCamera)==E_INVALIDARG,
            "mode11 requires the exact source camera identity, without a matrix fallback");
        water=std::make_unique<NativeWaterSceneRecorder>();
        const auto created=create(*water,inputs,nullptr,volume,&camera);
        std::cout<<"mode11 positive create hr=0x"<<std::hex<<static_cast<unsigned long>(created)<<std::dec
            <<" diagnostic="<<std::quoted(createDiagnostic)<<" ready="<<water->ready()
            <<" nativeDefaults="<<water->nativeDefaultProbes()<<" defaultProbeUploads="<<water->defaultProbeUploadCount()
            <<" sceneUploads="<<water->sceneUploadCount()<<" nativeShadows="<<water->nativeDirectionalShadows()
            <<" configValid="<<config.valid()<<" colorFormat="<<unsigned(config.format(0))
            <<" sourceCamera="<<camera.matches(frame,revision)<<" inputProbeCheckpoint="<<scene.probeCheckpoint()
            <<" inputDevice="<<scene.matchesDevice(device.Get())<<" sourceView="<<view.valid(packet.draws().size())<<std::endl;
        check(SUCCEEDED(created) && water->nativeDefaultProbes() &&
            water->defaultProbeUploadCount()==0 && water->sceneUploadCount()==0 && !water->nativeDirectionalShadows(),
            "actual source mode11 owns typed bootstrap with zero scene/default-probe uploads");
        check(SUCCEEDED(water->record(list,checkpoint.color(),checkpoint.depth(),sourceSize,sourceSize)) && water->recorded(),
            "actual NativeWaterSceneRecorder source mode11 GPU branch records");
        output.record(device.Get(),list,water->outputColor(),D3D12_RESOURCE_STATE_COPY_SOURCE);
        check(SUCCEEDED(composer.create(device.Get())) && SUCCEEDED(composer.record(list,water->outputColor(),target,
            sourceSize,sourceSize,false,water->outputDepth(),source.depth.Get(),water->outputCoverage())),
            "source smoke composes actual native water into the producer HDR target");
        return S_OK;
    }
};

static void smoke(ID3D12Device* device,ID3D12CommandQueue* queue,const std::filesystem::path& folder)
{
    ReflectionProbeGpuProducer producer;ReflectionProbeUpdateConfig config;config.resolution=64;
    ReflectionProbeUpdateIdentity identityValue;identityValue.backend=901;identityValue.provider=902;
    identityValue.epoch=903;identityValue.defaultProbe=904;
    check(SUCCEEDED(producer.create(device,queue,identityValue,config)),"actual native producer creates immutable bootstrap lease");
    const auto retire=[&] {const auto started=GetTickCount64();while(!producer.retired()) {
        const auto hr=producer.poll();check(SUCCEEDED(hr) || hr==E_PENDING,"source smoke nonblocking producer progress");
        check(GetTickCount64()-started<30000,"source smoke bounded terminal retirement");if(!producer.retired())Sleep(1);}};
    retire();check(SUCCEEDED(producer.poll()) && SUCCEEDED(producer.begin(1)),"actual bootstrap retires before source-water callback");
    ReflectionProbeFaceObservation observation;observation.frame=1001;observation.camera=1002;
    observation.extent=config.sourceExtent();observation.origin={0,0,10.25f};observation.view=identity();
    observation.view[14]=-10.25f;observation.projection=identity();observation.projection[10]=-.125f;
    observation.projection[14]=-1.75f;observation.nearClip=2;observation.farClip=18;
    observation.profile=reflectionProbeSourceProfile(config,ReflectionProbeSourcePhase::Direct);
    Com<ID3D12Fence> held;
    check(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&held))) &&
        SUCCEEDED(queue->Wait(held.Get(),1)),"actual source callback submission is held behind a GPU gate");
    auto draw=std::make_shared<SmokeDraw>(device);std::weak_ptr<SmokeDraw> ownership=draw;
    check(SUCCEEDED(producer.recordFace(observation,draw)) && draw->called,"mode11 receives actual producer-supplied native origin");
    auto readback=draw->output;draw.reset();producer.cancel();
    check(!producer.retired() && !ownership.expired(),"canceled source mode11 descriptors and resources survive caller release until fence");
    check(SUCCEEDED(held->Signal(1)),"release actual source-water terminal GPU gate");
    retire();check(ownership.expired(),"source-water owner releases only after authoritative canceled submission retirement");
    const auto pixels=readback.read(true);unsigned finite=0,nonzeroRgb=0,covered=0;
    for(std::size_t at=0;at<pixels.size();at+=2) {
        const auto value=half(pixels,at);finite+=((value&0x7c00)!=0x7c00);
        if(at%8==6)covered+=(value&0x7fff)!=0;else nonzeroRgb+=(value&0x7fff)!=0;
    }
    check(finite==pixels.size()/2 && nonzeroRgb && covered,"source mode11 smoke has finite nonzero RGB water and actual coverage");
    save(folder/"mode11-native-water-half.bin",pixels);
}

static void cpu()
{
    ReflectionProbeWaterCheckpoint invalid;
    check(invalid.create(nullptr,{sourceSize,sourceSize},{319,181},sampling(false))==E_INVALIDARG,"missing native device rejects before creation");
    check(!invalid.recorded() && !invalid.color() && !invalid.depth(),"rejected creation owns no image");
    check(sampling(false).valid() && sampling(true).valid() && linearHalfBound==1 && linearDepthBound==1,
        "original point/linear checkpoint policy and fixed per-storage bounds");
    WaterSourceCamera camera;auto projection=identity(),inverse=identity();
    projection[10]=-.125f;projection[11]=-1.75f;inverse[10]=-8;inverse[11]=-14;
    check(camera.empty() && !camera.valid() && camera.capture(7,9,projection,inverse) && camera.matches(7,9),
        "portable original GL camera pair accepts without any device");
    auto columnMajor=projection;for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c)columnMajor[c*4+r]=projection[r*4+c];
    check(camera.matchesProjectionGL(columnMajor) && !camera.matches(7,10),"portable camera binds original GL order and revision");
    auto wrong=columnMajor;wrong[14]+=.125f;
    check(!camera.matchesProjectionGL(wrong) && !camera.matchesProjectionGL(projection),
        "portable camera rejects foreign projection and row/column convention mix");
    auto invalidInverse=inverse;invalidInverse[11]+=.125f;WaterSourceCamera rejected;
    check(!rejected.capture(7,9,projection,invalidInverse) && rejected.empty(),"non-inverse camera pair rejects transactionally");
    auto singular=projection;singular[10]=0;
    check(!rejected.capture(7,9,singular,inverse),"singular original camera projection rejects");
    auto nonfinite=projection;nonfinite[0]=std::numeric_limits<float>::infinity();
    check(!rejected.capture(7,9,nonfinite,inverse) && !rejected.capture(0,9,projection,inverse),
        "nonfinite camera and missing frame reject before GPU work");
    std::cout<<"PASS native water checkpoint CPU checks="<<checks<<" devices=0 GLContexts=0"<<std::endl;
}
} // namespace probe_water_checkpoint_test

int main(int argc,char** argv)
{
    namespace t=probe_water_checkpoint_test;t::cpu();if(argc==2 && !std::strcmp(argv[1],"--cpu-only"))return 0;
    ::require(argc==3 && !std::strcmp(argv[1],"--output"),"usage: --cpu-only | --output <new-directory>");
    t::Com<ID3D12Debug> debugLayer;::require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debugLayer))),"checkpoint D3D12 debug layer");debugLayer->EnableDebugLayer();
    t::Com<IDXGIFactory6> factory;t::Com<IDXGIAdapter1> adapter;t::Com<ID3D12Device> device;
    ::require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"checkpoint DXGI factory");
    for(UINT index=0;factory->EnumAdapterByGpuPreference(index,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++index)
    {
        DXGI_ADAPTER_DESC1 desc{};::require(SUCCEEDED(adapter->GetDesc1(&desc)),"original hardware adapter identity");
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) && SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))))break;
        adapter.Reset();
    }
    ::require(device!=nullptr,"checkpoint proof refuses software/WARP");
    DXGI_ADAPTER_DESC1 adapterDescription{};
    ::require(adapter && SUCCEEDED(adapter->GetDesc1(&adapterDescription)),"retained actual native adapter identity");
    const int adapterBytes=WideCharToMultiByte(CP_UTF8,0,adapterDescription.Description,-1,nullptr,0,nullptr,nullptr);
    ::require(adapterBytes>0,"native adapter UTF-8 evidence size");
    std::string adapterName(std::size_t(adapterBytes),0);
    ::require(WideCharToMultiByte(CP_UTF8,0,adapterDescription.Description,-1,adapterName.data(),adapterBytes,nullptr,nullptr)>0,
        "native adapter UTF-8 evidence");adapterName.pop_back();
    t::Com<ID3D12InfoQueue> info;::require(SUCCEEDED(device.As(&info)) && SUCCEEDED(info->SetMessageCountLimit(1000000)),"complete checkpoint debug inventory");
    D3D12_COMMAND_QUEUE_DESC qd{};t::Com<ID3D12CommandQueue> queue;
    ::require(SUCCEEDED(device->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue))),"checkpoint native direct queue");
    Context context;const auto folder=std::filesystem::absolute(std::filesystem::u8path(argv[2]));
    ::require(!std::filesystem::exists(folder) && std::filesystem::create_directories(folder),"create-only checkpoint evidence directory");
    for(const auto* shader:{"class1/interface/copyV.glsl","class1/interface/copyF.glsl"})
        t::save(folder/(std::string("stock-")+std::filesystem::path(shader).filename().string()),t::file(std::string("indra/newview/app_settings/shaders/")+shader));
    unsigned maximumHalf=0,maximumDepth=0;std::vector<t::Pair> pairs;
    const std::array<firedodo_native::Extent,3> extents{{{256,256},{319,181},{127,95}}};
    for(unsigned at=0;at<extents.size();++at)for(unsigned linear=0;linear<2;++linear)
    {
        const auto name="case"+std::to_string(at)+(linear?"-linear":"-point");
        auto pair=t::run(device.Get(),queue.Get(),extents[at],linear!=0,0,folder,name);
        maximumHalf=std::max(maximumHalf,pair.maximumHalf);maximumDepth=std::max(maximumDepth,pair.maximumDepth);
        pairs.push_back(std::move(pair));
    }
    const auto control=t::run(device.Get(),queue.Get(),extents[1],false,1,folder,"control-source-row-loss");
    ::require(control.nativeColor!=pairs[2].nativeColor && control.glColor!=pairs[2].glColor,
        "both actual APIs detect honest source row-orientation loss control");
    t::smoke(device.Get(),queue.Get(),folder);
    const auto discarded=info->GetNumMessagesDiscardedByMessageCountLimit();
    ::require(discarded==0,"checkpoint debug inventory not truncated");
    UINT64 warnings=0,errors=0,corruptions=0;
    for(UINT64 at=0;at<info->GetNumStoredMessages();++at)
    {
        SIZE_T size=0;::require(SUCCEEDED(info->GetMessage(at,nullptr,&size)),"checkpoint debug message size");
        std::vector<std::uint8_t> bytes(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        ::require(SUCCEEDED(info->GetMessage(at,message,&size)),"original checkpoint debug message");
        warnings+=message->Severity==D3D12_MESSAGE_SEVERITY_WARNING;
        errors+=message->Severity==D3D12_MESSAGE_SEVERITY_ERROR;
        corruptions+=message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION;
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_WARNING)std::cerr<<message->pDescription<<std::endl;
    }
    ::require(!warnings && !errors && !corruptions,"no unclassified checkpoint GPU warning/error/corruption");
    ::require(glGetError()==GL_NO_ERROR && debugErrors==0,"unchanged checkpoint GL oracle has no correctness errors");
    const auto* glRenderer=reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    ::require(glRenderer!=nullptr,"actual GL renderer evidence");
    std::ofstream report(folder/"report.json");
    report<<"{\"schema\":\"firedodo-native-probe-water-checkpoint-v1\",\"status\":\"pass\",\"hardwareGPUExecuted\":true,\"nativeAdapter\":{\"description\":"
        <<std::quoted(adapterName)<<",\"vendorId\":"<<adapterDescription.VendorId<<",\"deviceId\":"<<adapterDescription.DeviceId
        <<"},\"GLRenderer\":"<<std::quoted(glRenderer)<<",\"nativeDebugMessages\":"<<info->GetNumStoredMessages()
        <<",\"nativeDebugDiscarded\":"<<discarded<<",\"nativeDebugWarnings\":"<<warnings<<",\"nativeDebugErrors\":"<<errors
        <<",\"nativeDebugCorruptions\":"<<corruptions<<",\"GLDebugErrors\":"<<debugErrors
        <<",\"artifacts\":111,\"checkpointEvidenceArtifacts\":74,\"sourceRawArtifacts\":28,\"checkpointRawArtifacts\":28,\"aliasRawArtifacts\":14"
        <<",\"nativeAliasRowsBitExact\":true,\"aliasRowDomain\":\"GL-bottom-row0\",\"checkpointRowDomain\":\"D3D-top-row0\""
        <<",\"cases\":6,\"controls\":1,\"sourceExtent\":[256,256],\"checkpointExtents\":[[256,256],[319,181],[127,95]]"
        <<",\"originalSourceBitsExact\":true,\"pointHalfBoundUnits\":0,\"pointD24BoundUnits\":0,\"linearHalfBoundUnits\":1,\"linearD24BoundUnits\":1"
        <<",\"maximumHalfUnits\":"<<maximumHalf<<",\"maximumD24Units\":"<<maximumDepth
        <<",\"allOriginalPixelsCompared\":true,\"croppedPixels\":0,\"excludedPixels\":0,\"GLImageUploadsToNative\":0,\"liveViewerExecuted\":false"
        <<",\"mode11NativeRuntimeSmokeExecuted\":true,\"mode11DefaultProbeUploads\":0,\"mode11SceneUploads\":0,\"mode11DirectIrradianceAbsent\":true"
        <<",\"samplingArtifacts\":37,\"samplingCases\":9,\"samplingAuthoredUvs\":133,\"samplingPointBoundUnits\":0,\"samplingAllFloatBitsExact\":true"
        <<",\"samplingRenderExtent\":[256,256],\"samplingWrapModes\":[\"clamp\",\"repeat\",\"mirror\"]"
        <<",\"samplingPairLayout\":\"colorRGBA[133] then depth-mask-renderWidth-renderHeight[133]; little-endian float32\""
        <<",\"samplingIndependentMasksBitExact\":true,\"samplingWrongExtentCounterfactualExecuted\":true,\"samplingUnequalExtentRoleControlsDecisive\":true"
        <<",\"samplingOnlyClaimed\":true,\"class3WaterGLParityClaimed\":false}\n";
    ::require(bool(report),"publish complete checkpoint report only after GPU and debug validation");
    std::cout<<"PASS native probe water checkpoint GPU cases=6 controls=1 allOriginalPixels=1"<<std::endl;return 0;
}
