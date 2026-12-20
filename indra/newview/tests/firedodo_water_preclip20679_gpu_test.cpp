// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Isolated intervention, not a replacement shader or a water parity certificate.
#define FIREDODO_WATER_VERTEX_PLANE_EXPORT_TEST
#define FIREDODO_BASISMODEL_REFERENCE_HELPERS_ONLY
#include "firedodo_water_basismodel20679_reference_test.cpp"
#include <memory>
namespace preclip20679 {
using namespace perspective20679;
using namespace firedodo_literal_test;
using namespace firedodo_native;
using raster20679_test::print;
struct Quiet {std::ostringstream stream;std::streambuf* previous=std::cout.rdbuf(stream.rdbuf());~Quiet(){std::cout.rdbuf(previous);}};
struct Input {std::array<float,4> clip,uv;std::array<float,2> tail;std::array<float,4> n0,n1;std::array<float,3> basis;};
static_assert(sizeof(Input)==84 && offsetof(Input,n0)==40 && offsetof(Input,n1)==56 && offsetof(Input,basis)==72,"private pass-through layout");
struct Output {std::array<Packet,4> quad{};std::array<std::array<float,4>,4> basis{};std::array<std::array<float,4>,9> derivative{};};
static_assert(sizeof(Output)==528,"packed diagnostic float output");
static bool exactBits(float a,float b){return std::memcmp(&a,&b,sizeof(float))==0;}
static std::array<float,6> uv(const Packet& p){return {{p[0][0],p[0][1],p[0][2],p[0][3],p[1][0],p[1][1]}};}
static std::array<float,6> numerator(const Packet& p){return {{p[2][0],p[2][1],p[2][2],p[2][3],p[3][0],p[3][1]}};}
static std::array<Input,3> original(unsigned comb,bool native){std::array<Input,3> out{};const auto source=vertices(fixtures[0],comb,native);
    for(unsigned v=0;v<3;++v){auto& r=out[v];r.clip=source[v].clip;r.uv=source[v].uv;r.tail=source[v].tail;
        for(unsigned c=0;c<4;++c)r.n0[c]=planeGLPayload[0][comb][v][4+c];
        for(unsigned c=0;c<4;++c)r.n1[c]=planeGLPayload[0][comb][v][8+c];r.basis[v]=1;
        for(unsigned c=0;c<8;++c)::require(planeGLPayload[0][comb][v][4+c]==nativePayload[0][comb][v][4+c],"actual VS N/D products equal across APIs");
    }return out;
}
static std::vector<Input> clippedInput(unsigned comb,bool native,unsigned root,bool unitW){
    const auto source=setup20679::original(comb),polygon=setup20679::clipped(source,{{0,1,2,3}});const auto in=original(comb,native);
    ::require(polygon.size()==5 && root<5,"bounded exact XY pentagon, all fan roots retained");std::vector<Input> points;
    for(const auto& v:polygon){const auto lambda=basismodel20679::at(source,setup20679::screen(v));Input out{};
        out.clip[0]=rounded(v.clip[0]);out.clip[1]=rounded(v.clip[1]);out.clip[3]=rounded(v.clip[2]);
        Q z=0;for(unsigned j=0;j<3;++j)z+=lambda[j]*exactFloat(in[j].clip[2])/exactFloat(in[j].clip[3]);out.clip[2]=rounded(z*v.clip[2]);
        for(unsigned c=0;c<6;++c){const float f=rounded(v.uv[c]);if(c<4)out.uv[c]=f;else out.tail[c-4]=f;}
        for(unsigned c=0;c<4;++c){Q n0=0,n1=0;for(unsigned j=0;j<3;++j){n0+=lambda[j]*exactFloat(in[j].n0[c]);n1+=lambda[j]*exactFloat(in[j].n1[c]);}
            out.n0[c]=rounded(n0);out.n1[c]=rounded(n1);}
        for(unsigned c=0;c<3;++c)out.basis[c]=rounded(lambda[c]);
        ::require(out.clip[3]>0 && std::abs(out.clip[0])<=out.clip[3] && std::abs(out.clip[1])<=out.clip[3],"rounded preclip vertex stays within XY planes");
        // A separate geometry-only intervention: keep all affine N/D/basis
        // attributes identical, divide the ALREADY rounded clip coordinates,
        // and set W=1. Perspective UV semantics deliberately change; do not
        // interpret its implicit UV/gradient output as a corrective candidate.
        if(unitW){for(unsigned c=0;c<3;++c)out.clip[c]=rounded(exactFloat(out.clip[c])/exactFloat(out.clip[3]));out.clip[3]=1;}
        points.push_back(out);
    }std::vector<Input> out;for(unsigned i=1;i+1<points.size();++i){out.push_back(points[root]);out.push_back(points[(root+i)%5]);out.push_back(points[(root+i+1)%5]);}
    ::require(out.size()==9,"three bounded fan triangles");return out;
}
static const char* glVS=R"GLSL(#version 420 compatibility
layout(location=0) in vec4 clip;layout(location=1) in vec4 uv;layout(location=2) in vec2 tail;
layout(location=3) in vec4 uploadedN0;layout(location=4) in vec4 uploadedN1;layout(location=5) in vec3 uploadedBasis;
out vec4 p0;out vec2 p1;noperspective out vec4 n0;noperspective out vec4 n1;noperspective out vec3 basis;
void main(){gl_Position=clip;p0=uv;p1=tail;n0=uploadedN0;n1=uploadedN1;basis=uploadedBasis;}
)GLSL";
static const char* glPS=R"GLSL(#version 420 compatibility
#extension GL_ARB_derivative_control : require
in vec4 p0;in vec2 p1;noperspective in vec4 n0;noperspective in vec4 n1;noperspective in vec3 basis;
uniform int mode;out vec4 value;
void main(){if(mode==0)value=p0;else if(mode==1)value=vec4(p1,n1.z,gl_FragCoord.w);
else if(mode==2)value=n0;else if(mode==3)value=vec4(n1.xy,0,0);else if(mode==5)value=vec4(basis,1);
else if(mode>=7){if(mode<10)value=mode==7?dFdx(p0):(mode==8?dFdy(p0):vec4(dFdx(p1),dFdy(p1)));
else if(mode<13)value=mode==10?dFdxFine(p0):(mode==11?dFdyFine(p0):vec4(dFdxFine(p1),dFdyFine(p1)));
else value=mode==13?dFdxCoarse(p0):(mode==14?dFdyCoarse(p0):vec4(dFdxCoarse(p1),dFdyCoarse(p1)));}else value=gl_FragCoord;}
)GLSL";
struct GLRunner {
    Api& api;GLuint vs=0,ps=0,program=0,fbo=0,texture=0,vao=0,buffer=0,feedback=0,feedbackBuffer=0,query=0;GLint mode=-1;
    explicit GLRunner(Api& a):api(a){vs=api.shader(GL_VERTEX_SHADER,glVS);ps=api.shader(GL_FRAGMENT_SHADER,glPS);
        program=api.glCreateProgram();api.glAttachShader(program,vs);api.glAttachShader(program,ps);
        const char* names[]={"gl_Position","p0","p1","n0","n1","basis"};api.glTransformFeedbackVaryings(program,6,names,GL_INTERLEAVED_ATTRIBS);
        api.glBindFragDataLocation(program,0,"value");api.glLinkProgram(program);GLint linked=0;api.glGetProgramiv(program,GL_LINK_STATUS,&linked);::require(linked!=0,"pass-through GL link");
        api.glGenTransformFeedbacks(1,&feedback);api.glGenBuffers(1,&feedbackBuffer);api.glGenQueries(1,&query);
        api.glBindTransformFeedback(GL_TRANSFORM_FEEDBACK,feedback);api.glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,feedbackBuffer);
        api.glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER,9*sizeof(Input),nullptr,GL_STREAM_READ);api.glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER,0,feedbackBuffer);
        api.glGenFramebuffers(1,&fbo);glGenTextures(1,&texture);api.glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,texture);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,width,height,0,GL_RGBA,GL_FLOAT,nullptr);api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture,0);glDrawBuffer(GL_COLOR_ATTACHMENT0);glReadBuffer(GL_COLOR_ATTACHMENT0);
        ::require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"private GL FP32 target");
        api.glGenVertexArrays(1,&vao);api.glBindVertexArray(vao);api.glGenBuffers(1,&buffer);api.glBindBuffer(GL_ARRAY_BUFFER,buffer);
        const unsigned sizes[]={4,4,2,4,4,3};const SIZE_T offsets[]={0,16,32,40,56,72};
        for(unsigned i=0;i<6;++i){api.glEnableVertexAttribArray(i);api.glVertexAttribPointer(i,sizes[i],GL_FLOAT,GL_FALSE,sizeof(Input),reinterpret_cast<void*>(offsets[i]));}
        api.glUseProgram(program);mode=api.glGetUniformLocation(program,"mode");::require(mode>=0,"private GL selector");
        glViewport(0,0,width,height);glDisable(GL_DEPTH_TEST);glDisable(GL_CULL_FACE);glDisable(GL_BLEND);glDisable(GL_DITHER);glDisable(GL_FRAMEBUFFER_SRGB);
        glEnable(GL_SCISSOR_TEST);glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);glClearColor(0,0,0,0);
    }
    Output run(const std::vector<Input>& data){::require(data.size()==3 || data.size()==9,"bounded GL intervention input");
        api.glBufferData(GL_ARRAY_BUFFER,GLsizeiptr(data.size()*sizeof(Input)),data.data(),GL_STATIC_DRAW);Output out;
        glScissor(2178,130,2,2);for(unsigned p=0;p<6;++p){glClear(GL_COLOR_BUFFER_BIT);api.glUniform1i(mode,p);glDrawArrays(GL_TRIANGLES,0,GLsizei(data.size()));
            std::array<std::array<float,4>,4> pixels{};glReadPixels(2178,130,2,2,GL_RGBA,GL_FLOAT,pixels.data());for(unsigned c=0;c<4;++c){if(p<5)out.quad[c][p]=pixels[c];else out.basis[c]=pixels[c];}}
        for(unsigned p=0;p<9;++p){glClear(GL_COLOR_BUFFER_BIT);api.glUniform1i(mode,7+p);glDrawArrays(GL_TRIANGLES,0,GLsizei(data.size()));glReadPixels(2178,131,1,1,GL_RGBA,GL_FLOAT,out.derivative[p].data());}
        glScissor(0,0,1,1);glClear(GL_COLOR_BUFFER_BIT);api.glUniform1i(mode,5);glDrawArrays(GL_TRIANGLES,0,GLsizei(data.size()));
        std::array<float,4> negative{};glReadPixels(0,0,1,1,GL_RGBA,GL_FLOAT,negative.data());::require(negative==std::array<float,4>{},"uncovered GL control");
        glEnable(GL_RASTERIZER_DISCARD);api.glBeginQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN,query);api.glBeginTransformFeedback(GL_TRIANGLES);
        glDrawArrays(GL_TRIANGLES,0,GLsizei(data.size()));api.glEndTransformFeedback();api.glEndQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN);glDisable(GL_RASTERIZER_DISCARD);
        GLuint written=0;api.glGetQueryObjectuiv(query,GL_QUERY_RESULT,&written);::require(written==data.size()/3,"bounded GL TF count");
        std::vector<Input> emitted(data.size());api.glGetBufferSubData(GL_TRANSFORM_FEEDBACK_BUFFER,0,GLsizeiptr(emitted.size()*sizeof(Input)),emitted.data());
        ::require(std::memcmp(emitted.data(),data.data(),data.size()*sizeof(Input))==0,"GL same VS pass-through all21 floats exact");
        ::require(glGetError()==GL_NO_ERROR,"private GL error-free");return out;
    }
    ~GLRunner(){glDisable(GL_SCISSOR_TEST);api.glUseProgram(0);api.glBindVertexArray(0);api.glBindFramebuffer(GL_FRAMEBUFFER,0);
        api.glDeleteQueries(1,&query);api.glDeleteTransformFeedbacks(1,&feedback);api.glDeleteBuffers(1,&feedbackBuffer);api.glDeleteBuffers(1,&buffer);
        api.glDeleteVertexArrays(1,&vao);api.glDeleteFramebuffers(1,&fbo);glDeleteTextures(1,&texture);api.glDeleteProgram(program);api.glDeleteShader(vs);api.glDeleteShader(ps);}
};
static const char* hlsl=R"HLSL(
cbuffer Mode:register(b0){uint mode;}
struct In {float4 clip:POSITION;float4 uv:TEXCOORD0;float2 tail:TEXCOORD1;float4 n0:TEXCOORD2;float4 n1:TEXCOORD3;float3 basis:TEXCOORD4;};
struct Out {float4 position:SV_Position;float4 p0:TEXCOORD0;float2 p1:TEXCOORD1;noperspective float4 n0:TEXCOORD2;noperspective float4 n1:TEXCOORD3;noperspective float3 basis:TEXCOORD4;};
Out vs(In v){Out o;o.position=v.clip;o.p0=v.uv;o.p1=v.tail;o.n0=v.n0;o.n1=v.n1;o.basis=v.basis;return o;}
float4 ps(Out v):SV_Target {if(mode==0)return v.p0;if(mode==1)return float4(v.p1,v.n1.z,1/v.position.w);
if(mode==2)return v.n0;if(mode==3)return float4(v.n1.xy,0,0);if(mode==5)return float4(v.basis,1);
if(mode>=7){if(mode<10)return mode==7?ddx(v.p0):(mode==8?-ddy(v.p0):float4(ddx(v.p1),-ddy(v.p1)));
if(mode<13)return mode==10?ddx_fine(v.p0):(mode==11?-ddy_fine(v.p0):float4(ddx_fine(v.p1),-ddy_fine(v.p1)));
return mode==13?ddx_coarse(v.p0):(mode==14?-ddy_coarse(v.p0):float4(ddx_coarse(v.p1),-ddy_coarse(v.p1)));}return v.position;}
)HLSL";
struct NativeRunner {
    Com<ID3D12Device> device;Com<ID3D12InfoQueue> info;Com<ID3D12CommandQueue> queue;CloudCommandContext commands;
    Com<ID3D12RootSignature> root;Com<ID3D12PipelineState> pipeline,feedback,basisFeedback;Com<ID3D12Resource> target,upload;Com<ID3D12DescriptorHeap> descriptors;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv{};D3D12_VERTEX_BUFFER_VIEW vb{};
    NativeRunner(){Com<ID3D12Debug> debug;::require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"private debug interface");debug->EnableDebugLayer();
        Com<IDXGIFactory1> factory;::require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"private DXGI factory");SIZE_T memory=0;
        for(UINT i=0;;++i){Com<IDXGIAdapter1> adapter;const HRESULT hr=factory->EnumAdapters1(i,&adapter);if(hr==DXGI_ERROR_NOT_FOUND)break;::require(SUCCEEDED(hr),"private adapter enumeration");
            DXGI_ADAPTER_DESC1 desc{};::require(SUCCEEDED(adapter->GetDesc1(&desc)),"private adapter identity");if(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE || (device && desc.DedicatedVideoMemory<=memory))continue;
            Com<ID3D12Device> candidate;if(SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&candidate)))){device=std::move(candidate);memory=desc.DedicatedVideoMemory;}}
        ::require(device!=nullptr && SUCCEEDED(device.As(&info)),"hardware native device and debug queue");
        D3D12_COMMAND_QUEUE_DESC q{};::require(SUCCEEDED(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue))) && SUCCEEDED(commands.create(device.Get(),queue.Get())),"fenced private queue");
        D3D12_ROOT_PARAMETER parameter{};parameter.ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;parameter.Constants.Num32BitValues=1;parameter.ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        D3D12_ROOT_SIGNATURE_DESC rd{};rd.NumParameters=1;rd.pParameters=&parameter;rd.Flags=D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT|D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT;
        Com<ID3DBlob> serialized,error,vs,ps;::require(SUCCEEDED(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error)) &&
            SUCCEEDED(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root))),"private root signature");
        for(unsigned s=0;s<2;++s){auto& blob=s?ps:vs;const HRESULT hr=D3DCompile(hlsl,std::strlen(hlsl),nullptr,nullptr,nullptr,s?"ps":"vs",s?"ps_5_0":"vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&blob,&error);
            if(FAILED(hr) && error)std::cerr<<static_cast<const char*>(error->GetBufferPointer());::require(SUCCEEDED(hr),"private HLSL compile");}
        const D3D12_INPUT_ELEMENT_DESC input[]={{"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,16,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},{"TEXCOORD",1,DXGI_FORMAT_R32G32_FLOAT,0,32,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",2,DXGI_FORMAT_R32G32B32A32_FLOAT,0,40,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},{"TEXCOORD",3,DXGI_FORMAT_R32G32B32A32_FLOAT,0,56,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",4,DXGI_FORMAT_R32G32B32_FLOAT,0,72,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state{};state.pRootSignature=root.Get();state.InputLayout={input,6};state.VS={vs->GetBufferPointer(),vs->GetBufferSize()};state.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        state.SampleMask=UINT_MAX;state.SampleDesc.Count=1;state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
        state.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;state.RasterizerState.DepthClipEnable=TRUE;state.NumRenderTargets=1;state.RTVFormats[0]=DXGI_FORMAT_R32G32B32A32_FLOAT;
        state.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;::require(SUCCEEDED(device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline))),"private raster PSO");
        auto fs=state;fs.PS={};fs.NumRenderTargets=0;fs.RTVFormats[0]=DXGI_FORMAT_UNKNOWN;const UINT stride=sizeof(NativeWaterVertexOutput);
        const D3D12_SO_DECLARATION_ENTRY entries[]={{0,"SV_Position",0,0,4,0},{0,"TEXCOORD",2,0,4,0},{0,"TEXCOORD",3,0,4,0},{0,"TEXCOORD",4,0,1,0}};
        fs.StreamOutput={entries,4,&stride,1,D3D12_SO_NO_RASTERIZED_STREAM};::require(SUCCEEDED(device->CreateGraphicsPipelineState(&fs,IID_PPV_ARGS(&feedback))),"same-VS N/D SO");
        const D3D12_SO_DECLARATION_ENTRY be[]={{0,"SV_Position",0,0,4,0},{0,"TEXCOORD",0,0,4,0},{0,"TEXCOORD",1,0,2,0},{0,"TEXCOORD",4,0,3,0}};
        fs.StreamOutput.pSODeclaration=be;::require(SUCCEEDED(device->CreateGraphicsPipelineState(&fs,IID_PPV_ARGS(&basisFeedback))),"same-VS UV/basis SO");
        D3D12_RESOURCE_DESC tex{};tex.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;tex.Width=width;tex.Height=height;tex.DepthOrArraySize=tex.MipLevels=1;
        tex.Format=state.RTVFormats[0];tex.SampleDesc.Count=1;tex.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        ::require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&tex,D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&target))),"private native FP32 target");
        D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=1;::require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&descriptors))),"private RTV");
        rtv=descriptors->GetCPUDescriptorHandleForHeapStart();device->CreateRenderTargetView(target.Get(),nullptr,rtv);
        D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=9*sizeof(Input);buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        heap.Type=D3D12_HEAP_TYPE_UPLOAD;::require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&upload))),"bounded native upload");
        vb={upload->GetGPUVirtualAddress(),UINT(buffer.Width),sizeof(Input)};
    }
    Output run(const std::vector<Input>& data){::require((data.size()==3 || data.size()==9) && commands.ready()==S_OK,"bounded native input after fence");void* mapped=nullptr;const D3D12_RANGE empty{};
        ::require(SUCCEEDED(upload->Map(0,&empty,&mapped)),"native upload map");std::memcpy(mapped,data.data(),data.size()*sizeof(Input));upload->Unmap(0,nullptr);
        WaterSparseReadback readback,basisReadback,derivatives,negative;::require(SUCCEEDED(readback.create(device.Get(),4)) && SUCCEEDED(basisReadback.create(device.Get(),4)) &&
            SUCCEEDED(derivatives.create(device.Get(),9)) && SUCCEEDED(negative.create(device.Get(),1)),"bounded fresh readbacks");
        NativeWaterVertexOutputBuffer emitted,basisEmitted;::require(SUCCEEDED(emitted.create(device.Get(),UINT(data.size()))) && SUCCEEDED(basisEmitted.create(device.Get(),UINT(data.size()))),"fresh bounded SO owners");
        ::require(SUCCEEDED(commands.begin(pipeline.Get())),"native begin");auto* list=commands.list();list->SetGraphicsRootSignature(root.Get());list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->IASetVertexBuffers(0,1,&vb);const D3D12_VIEWPORT viewport={0,0,float(width),float(height),0,1};list->RSSetViewports(1,&viewport);list->OMSetRenderTargets(1,&rtv,FALSE,nullptr);
        const float clear[4]={};const D3D12_RECT quad={2178,height-132,2180,height-130};list->RSSetScissorRects(1,&quad);
        const auto transition=[&](D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={target.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};list->ResourceBarrier(1,&b);};
        for(unsigned p=0;p<6;++p){list->ClearRenderTargetView(rtv,clear,1,&quad);list->SetGraphicsRoot32BitConstant(0,p,0);list->DrawInstanced(UINT(data.size()),1,0,0);
            transition(D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);for(unsigned c=0;c<4;++c){auto& owner=p<5?readback:basisReadback;
                owner.record(list,target.Get(),c,p<5?p:0,2178+(c&1),130+c/2);}transition(D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);}
        for(unsigned p=0;p<9;++p){list->ClearRenderTargetView(rtv,clear,1,&quad);list->SetGraphicsRoot32BitConstant(0,7+p,0);list->DrawInstanced(UINT(data.size()),1,0,0);
            transition(D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);derivatives.record(list,target.Get(),p,0,2178,131);transition(D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);}
        const D3D12_RECT nr={0,height-1,1,height};list->RSSetScissorRects(1,&nr);list->ClearRenderTargetView(rtv,clear,1,&nr);list->SetGraphicsRoot32BitConstant(0,5,0);list->DrawInstanced(UINT(data.size()),1,0,0);
        transition(D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);negative.record(list,target.Get(),0,0,0,0);transition(D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        list->SetPipelineState(feedback.Get());emitted.begin(list);list->DrawInstanced(UINT(data.size()),1,0,0);emitted.end(list);
        list->SetPipelineState(basisFeedback.Get());basisEmitted.begin(list);list->DrawInstanced(UINT(data.size()),1,0,0);basisEmitted.end(list);
        ::require(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"native resources retired before readback/destruction");Output out;
        for(unsigned c=0;c<4;++c){for(unsigned p=0;p<5;++p)::require(SUCCEEDED(readback.copy(c,p,out.quad[c][p])),"native quad copy");::require(SUCCEEDED(basisReadback.copy(c,0,out.basis[c])),"native basis copy");}
        for(unsigned p=0;p<9;++p)::require(SUCCEEDED(derivatives.copy(p,0,out.derivative[p])),"native derivative copy");std::array<float,4> n{};
        ::require(SUCCEEDED(negative.copy(0,0,n)) && n==std::array<float,4>{},"uncovered native control");std::vector<NativeWaterVertexOutput> e,b;
        ::require(SUCCEEDED(emitted.copy(e)) && SUCCEEDED(basisEmitted.copy(b)) && e.size()==data.size() && b.size()==data.size(),"fenced SO counts and bytes");
        for(unsigned v=0;v<data.size();++v){std::array<float,13> ne{},be{};std::memcpy(ne.data(),&e[v],sizeof(e[v]));std::memcpy(be.data(),&b[v],sizeof(b[v]));
            for(unsigned c=0;c<4;++c)::require(exactBits(ne[c],data[v].clip[c]) && exactBits(be[c],data[v].clip[c]) && exactBits(ne[4+c],data[v].n0[c]) && exactBits(ne[8+c],data[v].n1[c]) && exactBits(be[4+c],data[v].uv[c]),"same-VS clip/N/D/UV exports exact");
            for(unsigned c=0;c<2;++c)::require(exactBits(be[8+c],data[v].tail[c]),"same-VS tail exact");for(unsigned c=0;c<3;++c)::require(exactBits(be[10+c],data[v].basis[c]),"same-VS basis exact");::require(exactBits(ne[12],data[v].basis[0]),"first SO basis exact");}
        for(UINT64 i=0;i<info->GetNumStoredMessages();++i){SIZE_T size=0;info->GetMessage(i,nullptr,&size);std::vector<unsigned char> bytes(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
            ::require(SUCCEEDED(info->GetMessage(i,message,&size)),"native debug message");if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)std::cerr<<message->pDescription<<'\n';
            ::require(message->Severity>D3D12_MESSAGE_SEVERITY_ERROR,"native debug errors zero");}return out;
    }
};
static bool same(const Output& a,const Output& b){return std::memcmp(&a,&b,sizeof(Output))==0;}
static bool baseline(const Output& a,const Detail& d,const std::array<std::array<float,4>,4>& b){
    // SV_Position.w differs in representation between APIs; within each API unchanged.
    Output expected;expected.quad=d.quad;expected.basis=b;expected.derivative=d.derivative;return same(a,expected);
}
static void report(unsigned comb,const char* api,int root,bool unitW,const std::vector<Input>& input,const Output& out,const Output& base){
    // Root zero exports the entire pentagon (with its fan repeats). Other roots
    // only reorder these same input bits; all their SO exports are still checked.
    if(root<=0)for(unsigned v=0;v<input.size();++v){const auto& i=input[v];std::cout<<"Preclip20679Vertex combination="<<comb<<" api="<<api<<" root="<<root<<" vertex="<<v<<" count="<<input.size();
        print("clip",i.clip);print("uv",i.uv);print("tail",i.tail);print("N0",i.n0);print("N1",i.n1);print("basis",i.basis);std::cout<<" emittedExact=1\n";}
    for(unsigned c=0;c<4;++c){::require(out.basis[c][3]==1 && out.quad[c][4][3]>0,"intervention quad fully covered");
        std::cout<<"Preclip20679Quad combination="<<comb<<" api="<<api<<" root="<<root<<" corner="<<c;print("rawBasis",out.basis[c]);print("implicitUV",uv(out.quad[c]));print("numerator",numerator(out.quad[c]));
        std::cout<<" denominator="<<out.quad[c][1][2]<<" basisSameBaseline="<<(out.basis[c]==base.basis[c])<<" UVSameBaseline="<<(uv(out.quad[c])==uv(base.quad[c]))
            <<" perspectiveUVMeaningPreserved="<<(!unitW || root<0)<<" covered=1\n";}
    for(unsigned p=0;p<9;++p){std::cout<<"Preclip20679Derivative combination="<<comb<<" api="<<api<<" root="<<root<<" selector="<<p;print("value",out.derivative[p]);std::cout<<" sameBaseline="<<(out.derivative[p]==base.derivative[p])<<'\n';}
}
}
int main(int argc,char** argv){try{
    using namespace preclip20679;using namespace raster20679_test;
    ::require(argc==3 && (std::string(argv[2])=="retainedW" || std::string(argv[2])=="unitW"),"Usage: water-preclip20679-gpu.exe normal-depth.wnrp retainedW|unitW");
    const bool unitW=std::string(argv[2])=="unitW";std::ifstream file(argv[1],std::ios::binary);WaterNormalReplay replay;
    ::require(readWaterNormalReplay(file,replay) && replay.frame==20679 && replay.x==2178 && replay.y==131 && replay.width==width && replay.height==height &&
        replay.primitive==23114 && replay.draw==8 && replay.localPrimitive==74,"original packet identity before allocation");setupOriginalFixture();Context context;Api api;
    exportVertexPlanes=true;{Quiet quiet;runGL(api);runNative();}const auto gd=std::make_unique<Details>(glDetails),nd=std::make_unique<Details>(nativeDetails);
    for(unsigned a=0;a<2;++a)for(unsigned w=0;w<3;++w){const auto& d=a?(*nd)[0][1]:(*gd)[0][0];const auto u=preclip20679::uv(d.quad[2]);const unsigned p=w==2?1:0,c=w==1?2:0;
        ::require(u[2*w]==replay.waves[a][p][c] && u[2*w+1]==replay.waves[a][p][c+1] && gradient(d,w,0)==replay.sampling[a][w],"six original UV/gradient anchors");}
    std::cout<<std::setprecision(17)<<"Preclip20679Input frame=20679 pixel=2178,131 extent=3841,1978 primitive=23114 draw=8 local=74 exactXY=1 childRounding=nearestEven"
        <<" WPolicy="<<argv[2]<<" measuredVSProducts=1 commonPassThroughVS=1 allFanRoots=1 perPixelFit=0 originalNeighborObservation=0 productionAccepted=0\n";
    std::array<std::array<Output,4>,2> base{};std::array<std::array<std::array<Output,5>,4>,2> result{};
    {GLRunner gl(api);for(unsigned comb=0;comb<4;++comb){const auto o=original(comb,false);const std::vector<Input> data(o.begin(),o.end());base[0][comb]=gl.run(data);
        ::require(baseline(base[0][comb],(*gd)[0][comb],planeGLBasis[0][comb]),"GL pass-through baseline equals original raster and basis");report(comb,"GL",-1,unitW,data,base[0][comb],base[0][comb]);
        for(unsigned root=0;root<5;++root){const auto clipped=clippedInput(comb,false,root,unitW);result[0][comb][root]=gl.run(clipped);report(comb,"GL",int(root),unitW,clipped,result[0][comb][root],base[0][comb]);}
        ::require(same(gl.run(data),base[0][comb]),"GL original pass-through restored exactly");}}
    {NativeRunner native;for(unsigned comb=0;comb<4;++comb){const auto o=original(comb,true);const std::vector<Input> data(o.begin(),o.end());base[1][comb]=native.run(data);
        ::require(baseline(base[1][comb],(*nd)[0][comb],planeNativeBasis[0][comb]),"native pass-through baseline equals original raster and basis");report(comb,"D3D12",-1,unitW,data,base[1][comb],base[1][comb]);
        for(unsigned root=0;root<5;++root){const auto clipped=clippedInput(comb,true,root,unitW);result[1][comb][root]=native.run(clipped);report(comb,"D3D12",int(root),unitW,clipped,result[1][comb][root],base[1][comb]);}
        ::require(same(native.run(data),base[1][comb]),"native original pass-through restored exactly");}}
    unsigned apiBasisExact=0,apiUVExact=0,apiGradientExact=0,changedBasis=0,changedUV=0;
    for(unsigned comb=0;comb<4;++comb)for(unsigned root=0;root<5;++root){unsigned b=0,u=0,g=0;
        for(unsigned c=0;c<4;++c){b+=result[0][comb][root].basis[c]==result[1][comb][root].basis[c];u+=preclip20679::uv(result[0][comb][root].quad[c])==preclip20679::uv(result[1][comb][root].quad[c]);
            for(unsigned a=0;a<2;++a){changedBasis+=result[a][comb][root].basis[c]!=base[a][comb].basis[c];changedUV+=preclip20679::uv(result[a][comb][root].quad[c])!=preclip20679::uv(base[a][comb].quad[c]);}}
        for(unsigned p=0;p<9;++p)g+=result[0][comb][root].derivative[p]==result[1][comb][root].derivative[p];apiBasisExact+=b;apiUVExact+=u;apiGradientExact+=g;
        std::cout<<"Preclip20679Summary combination="<<comb<<" root="<<root<<" APIBasisExact="<<b<<" APIUVExact="<<u<<" APIGradientExact="<<g<<" corners=4 selectors=9 noRootSelected=1\n";}
    std::cout<<"PASS preclipDrawCases=48 restoredBaselines=8 originalAnchorWaves=6 passThroughBaselineExact=1 emittedVertexBitsExact=1 debugLayerErrors=0"
        <<" APIBasisExact="<<apiBasisExact<<" APIUVExact="<<apiUVExact<<" APIGradientExact="<<apiGradientExact<<" changedBasisQuads="<<changedBasis<<" changedUVQuads="<<changedUV
        <<" textureNotReplayed=1 hiddenWeightsUnobserved=1 originalObserverNotCertified=1 productionAccepted=0 parityCertified=0\n";return 0;
}catch(const std::exception& error){std::cerr<<"FAIL: preclip intervention: "<<error.what()<<'\n';return 1;}}
