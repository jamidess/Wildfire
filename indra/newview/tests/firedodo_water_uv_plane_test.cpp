// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Headless UV-only mechanism prototype. Captured clip positions, SYNTHETIC
// six-component wave data. Not actual water VS/PS, GL parity or live rendering.
#define NOMINMAX
#include <windows.h>
#include <d3d12sdklayers.h>
#include <utility>
#include "../firedodo_native_cloud_commands.h"
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_water_vertex_output.h"
#include <d3dcompiler.h>
#include <iostream>
#include <iomanip>
#include <cstdlib>
#pragma comment(lib,"d3d12.lib")
#pragma comment(lib,"dxgi.lib")
#pragma comment(lib,"d3dcompiler.lib")

namespace {
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
constexpr unsigned width=3841,height=1978;
using Clip=std::array<float,4>;
using Waves=std::array<float,6>;
struct Vertex { Clip clip; Waves waves; float owner; };
static_assert(sizeof(Vertex)==44 && offsetof(Vertex,waves)==16 && offsetof(Vertex,owner)==40,"literal UV fixture upload ABI");
constexpr Clip a={77.659347534179688f,54.542438507080078f,95.514808654785156f,95.605484008789062f};
constexpr Clip b={88.461807250976562f,73.641792297363281f,123.00801086425781f,123.09600830078125f};
constexpr Clip c={51.239974975585938f,62.351856231689453f,106.75633239746094f,106.84591674804688f};
constexpr Clip d={114.88117980957031f,65.832374572753906f,111.76648712158203f,111.85557556152344f};
constexpr Waves wa={5.1f,.2f,51,7,12,1},wb={6.2f,.4f,62,9,15,2},wc={3.7f,.3f,39,8,9,1.5f},wd={7.3f,.1f,75,6,18,.5f};
constexpr std::array<Vertex,6> inputVertices={{{a,wa,1},{b,wb,1},{c,wc,1},{d,wd,2},{b,wb,2},{a,wa,2}}};
void require(bool ok,const char* message) {
    if(!ok) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
Com<ID3DBlob> compile(const std::string& source,const char* entry,const char* profile) {
    Com<ID3DBlob> code,error;
    const auto hr=D3DCompile(source.data(),source.size(),"private-water-uv-plane",nullptr,nullptr,entry,profile,
        D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&error);
    if(FAILED(hr) && error) std::cerr<<static_cast<const char*>(error->GetBufferPointer());
    require(SUCCEEDED(hr),"compile independent UV-plane prototype"); return code;
}
const std::string shader=R"(
struct VSOut {
    float4 position:SV_Position; float2 bigWave:TEXCOORD0; float4 littleWave:TEXCOORD1;
    float3 corner:TEXCOORD2;
    nointerpolation float4 originFlag:TEXCOORD3;
    nointerpolation float4 base0:TEXCOORD4; nointerpolation float4 base1:TEXCOORD5;
    nointerpolation float4 dx0:TEXCOORD6; nointerpolation float4 dx1:TEXCOORD7;
    nointerpolation float4 dy0:TEXCOORD8; nointerpolation float4 dy1:TEXCOORD9;
    nointerpolation float4 ids:TEXCOORD10;
};
struct GSOut {
    float4 position:SV_Position; float2 bigWave:TEXCOORD0; float4 littleWave:TEXCOORD1;
    float3 corner:TEXCOORD2;
    nointerpolation float4 originFlag:TEXCOORD3;
    nointerpolation float4 base0:TEXCOORD4; nointerpolation float4 base1:TEXCOORD5;
    nointerpolation float4 dx0:TEXCOORD6; nointerpolation float4 dx1:TEXCOORD7;
    nointerpolation float4 dy0:TEXCOORD8; nointerpolation float4 dy1:TEXCOORD9;
    nointerpolation float4 ids:TEXCOORD10; uint primitive:SV_PrimitiveID;
};
cbuffer PrivateExtent:register(b3) { float2 extent; };
bool inside(float4 p) { return all(isfinite(p)) && p.w>0 && all(abs(p.xy)<p.w) && p.z>0 && p.z<p.w; }
bool validExtent() { return all(isfinite(extent)) && all(extent>0); }
VSOut vs(float4 p:POSITION,float2 big:TEXCOORD0,float4 little:TEXCOORD1,float owner:TEXCOORD2) {
    VSOut v=(VSOut)0; v.position=p; v.bigWave=big; v.littleWave=little; v.ids=float4(owner,0,0,0);
    if(validExtent() && all(isfinite(p)) && p.w>0) {
        precise float2 scale=extent*.5;
        precise float2 ndc=p.xy/p.w;
        precise float2 product=ndc*scale;
        precise float2 window=product+scale;
        v.corner.xy=round(window*256)/256;
    }
    return v;
}
GSOut exportVertex(VSOut v,uint primitive) {
    GSOut o; o.position=v.position; o.bigWave=v.bigWave; o.littleWave=v.littleWave;
    o.corner=v.corner; o.originFlag=v.originFlag; o.base0=v.base0; o.base1=v.base1;
    o.dx0=v.dx0; o.dx1=v.dx1; o.dy0=v.dy0; o.dy1=v.dy1; o.ids=v.ids; o.primitive=primitive; return o;
}
[maxvertexcount(3)] void passThrough(triangle VSOut v[3],uint primitive:SV_PrimitiveID,inout TriangleStream<GSOut> stream) {
    for(uint i=0;i<3;++i) stream.Append(exportVertex(v[i],primitive)); stream.RestartStrip();
}
[maxvertexcount(3)] void wrongOwner(triangle VSOut v[3],uint primitive:SV_PrimitiveID,inout TriangleStream<GSOut> stream) {
    for(uint i=0;i<3;++i) stream.Append(exportVertex(v[i],1-primitive)); stream.RestartStrip();
}
[maxvertexcount(3)] void corrected(triangle VSOut v[3],uint primitive:SV_PrimitiveID,inout TriangleStream<GSOut> stream) {
    bool admitted=validExtent() && inside(v[0].position) && inside(v[1].position) && inside(v[2].position);
    for(uint i=0;i<3;++i) admitted=admitted && all(isfinite(v[i].bigWave)) && all(isfinite(v[i].littleWave)) && all(isfinite(v[i].corner));
    precise float2 q1=v[1].corner.xy-v[0].corner.xy;
    precise float2 q2=v[2].corner.xy-v[0].corner.xy;
    precise float area=q1.x*q2.y-q1.y*q2.x;
    admitted=admitted && isfinite(area) && area!=0;
    float4 base0=0,base1=0,dx0=0,dx1=0,dy0=0,dy1=0;
    if(admitted) {
        precise float4 f00=float4(v[0].bigWave,v[0].littleWave.xy)/v[0].position.w;
        precise float4 f10=float4(v[1].bigWave,v[1].littleWave.xy)/v[1].position.w;
        precise float4 f20=float4(v[2].bigWave,v[2].littleWave.xy)/v[2].position.w;
        precise float4 f01=float4(v[0].littleWave.zw,1,0)/v[0].position.w;
        precise float4 f11=float4(v[1].littleWave.zw,1,0)/v[1].position.w;
        precise float4 f21=float4(v[2].littleWave.zw,1,0)/v[2].position.w;
        base0=f00; base1=f01;
        dx0=((f10-f00)*q2.y-(f20-f00)*q1.y)/area;
        dy0=((f20-f00)*q1.x-(f10-f00)*q2.x)/area;
        dx1=((f11-f01)*q2.y-(f21-f01)*q1.y)/area;
        dy1=((f21-f01)*q1.x-(f11-f01)*q2.x)/area;
        admitted=all(isfinite(base0)) && all(isfinite(base1)) && all(isfinite(dx0)) && all(isfinite(dx1)) && all(isfinite(dy0)) && all(isfinite(dy1));
    }
    for(uint vertexIndex=0;vertexIndex<3;++vertexIndex) {
        GSOut o=exportVertex(v[vertexIndex],primitive);
        if(admitted) {
            o.originFlag=float4(v[0].corner.xy,1,0); o.corner.z=1;
            o.base0=base0; o.base1=base1; o.dx0=dx0; o.dx1=dx1; o.dy0=dy0; o.dy1=dy1;
        }
        // SV_Position, W, raw vertex wave values and primitive association are NEVER rewritten.
        stream.Append(o);
    }
    stream.RestartStrip();
}
struct PSOut { float4 coverage:SV_Target0; float4 uv0:SV_Target1; float4 uv1:SV_Target2; };
PSOut ps(GSOut v) {
    PSOut o; o.coverage=float4(v.ids.x,float(v.primitive+1),0,1);
    o.uv0=float4(v.bigWave,v.littleWave.xy); o.uv1=float4(v.littleWave.zw,0,0);
    if(v.originFlag.z==1) {
        precise float2 pixelLocation=float2(v.position.x,extent.y-v.position.y);
        precise float2 delta=pixelLocation-v.originFlag.xy;
        precise float4 n0=v.base0+v.dx0*delta.x+v.dy0*delta.y;
        precise float4 n1=v.base1+v.dx1*delta.x+v.dy1*delta.y;
        if(all(isfinite(n0)) && all(isfinite(n1)) && n1.z>0) {
            precise float4 uv0=n0/n1.z;
            precise float2 uv1=n1.xy/n1.z;
            if(all(isfinite(uv0)) && all(isfinite(uv1))) { o.uv0=uv0; o.uv1=float4(uv1,1,n1.z); }
        }
    }
    return o;
}
PSOut wrongWave(GSOut v) {
    PSOut o=ps(v);
    if(o.uv1.z==1) o.uv0.x+=1; // deliberate GPU UV error, not a correction
    return o;
}
)";
struct Pipelines {
    Com<ID3D12RootSignature> root;
    std::array<Com<ID3D12PipelineState>,5> raster,feedback;
    Pipelines(ID3D12Device* device) {
        D3D12_ROOT_PARAMETER param={}; param.ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        param.Constants={3,0,2}; param.ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        D3D12_ROOT_SIGNATURE_DESC desc={1,&param,0,nullptr,static_cast<D3D12_ROOT_SIGNATURE_FLAGS>(
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT|D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT)};
        Com<ID3DBlob> serialized,error;
        require(SUCCEEDED(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error)) &&
            SUCCEEDED(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root))),"private UV prototype root");
        const auto vs=compile(shader,"vs","vs_5_0"),ps=compile(shader,"ps","ps_5_0"),badPixel=compile(shader,"wrongWave","ps_5_0");
        const char* entries[]={"passThrough","corrected","wrongOwner"};
        std::array<Com<ID3DBlob>,3> geometry;
        for(unsigned i=0;i<3;++i) geometry[i]=compile(shader,entries[i],"gs_5_0");
        const D3D12_INPUT_ELEMENT_DESC layout[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,16,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",1,DXGI_FORMAT_R32G32B32A32_FLOAT,0,24,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",2,DXGI_FORMAT_R32_FLOAT,0,40,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        const D3D12_SO_DECLARATION_ENTRY output[]={
            {0,"SV_Position",0,0,4,0},{0,"TEXCOORD",2,0,3,0},{0,"TEXCOORD",0,0,2,0},{0,"TEXCOORD",1,0,4,0}};
        for(unsigned stage=0;stage<5;++stage) {
            Com<ID3DBlob> gs; if(stage) gs=geometry[stage==4?1:stage-1];
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd={}; pd.pRootSignature=root.Get();
            pd.VS={vs->GetBufferPointer(),vs->GetBufferSize()};
            const auto& pixel=stage==4?badPixel:ps; pd.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
            if(gs) pd.GS={gs->GetBufferPointer(),gs->GetBufferSize()};
            pd.InputLayout={layout,4}; pd.SampleMask=UINT_MAX; pd.SampleDesc.Count=1;
            pd.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pd.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
            pd.RasterizerState.DepthClipEnable=TRUE; pd.NumRenderTargets=3;
            for(unsigned p=0;p<3;++p) { pd.RTVFormats[p]=DXGI_FORMAT_R32G32B32A32_FLOAT;
                pd.BlendState.RenderTarget[p].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL; }
            pd.DSVFormat=DXGI_FORMAT_D32_FLOAT; pd.DepthStencilState.DepthEnable=TRUE;
            pd.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL; pd.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
            const auto hr=device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&raster[stage]));
            if(FAILED(hr)) {
                std::cerr<<"UV raster PSO stage="<<stage<<" hr=0x"<<std::hex<<hr<<std::dec<<std::endl;
                Com<ID3D12InfoQueue> messages; device->QueryInterface(IID_PPV_ARGS(&messages));
                if(messages) for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i) {
                    SIZE_T size=0; messages->GetMessage(i,nullptr,&size); std::vector<unsigned char> bytes(size);
                    auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
                    if(SUCCEEDED(messages->GetMessage(i,message,&size))) std::cerr<<message->pDescription<<std::endl;
                }
            }
            require(SUCCEEDED(hr),"same VS/PS UV prototype raster companions");
            const UINT stride=sizeof(NativeWaterVertexOutput);
            pd.PS={}; pd.NumRenderTargets=0; for(auto& format:pd.RTVFormats) format=DXGI_FORMAT_UNKNOWN;
            pd.DSVFormat=DXGI_FORMAT_UNKNOWN; pd.DepthStencilState={}; pd.StreamOutput={output,4,&stride,1,D3D12_SO_NO_RASTERIZED_STREAM};
            require(SUCCEEDED(device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&feedback[stage]))),"paired exact VS/GS SO companion");
        }
    }
};
Com<ID3D12Resource> upload(ID3D12Device* device,const void* data,std::size_t bytes) {
    Com<ID3D12Resource> resource; D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width=bytes;
    desc.Height=desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,
        IID_PPV_ARGS(&resource))),"owned immutable vertex/index upload");
    void* mapped=nullptr; const D3D12_RANGE empty={0,0}; require(SUCCEEDED(resource->Map(0,&empty,&mapped)),"map UV fixture upload");
    std::memcpy(mapped,data,bytes); resource->Unmap(0,nullptr); return resource;
}
struct Fixture {
    std::array<Vertex,6> inputs=inputVertices;
    std::array<std::uint32_t,6> indices{};
    Com<ID3D12Resource> vertex,index,depth;
    std::array<Com<ID3D12Resource>,3> colors;
    Com<ID3D12DescriptorHeap> rtvs,dsvs;
    std::array<D3D12_CPU_DESCRIPTOR_HANDLE,3> rtv{};
    CloudCommandContext commands;
    unsigned scenario=0;
    bool copied=false;
    Fixture(ID3D12Device* device,ID3D12CommandQueue* queue,unsigned scenario0,unsigned permutation):scenario(scenario0) {
        if(scenario==1) inputs[3].clip[0]=100; // synthetic all-inside variant
        if(scenario==2) inputs[2]=inputs[1]; // degenerate first triangle, clipped second
        for(unsigned p=0;p<2;++p) for(unsigned v=0;v<3;++v) indices[p*3+v]=(permutation?1-p:p)*3+(permutation?(v+1)%3:v);
        vertex=upload(device,inputs.data(),sizeof(inputs)); index=upload(device,indices.data(),sizeof(indices));
        D3D12_DESCRIPTOR_HEAP_DESC hd={}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors=3;
        require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtvs))),"three UV diagnostic MRTs");
        hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV; hd.NumDescriptors=1;
        require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&dsvs))),"UV prototype DSV");
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC rd={}; rd.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; rd.Width=width; rd.Height=height;
        rd.DepthOrArraySize=rd.MipLevels=1; rd.SampleDesc.Count=1; rd.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
        rd.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET; D3D12_CLEAR_VALUE clear={}; clear.Format=rd.Format;
        const auto start=rtvs->GetCPUDescriptorHandleForHeapStart();
        for(unsigned p=0;p<3;++p) {
            require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&rd,D3D12_RESOURCE_STATE_RENDER_TARGET,&clear,
                IID_PPV_ARGS(&colors[p]))),"full-extent owned UV target");
            rtv[p].ptr=start.ptr+p*device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            device->CreateRenderTargetView(colors[p].Get(),nullptr,rtv[p]);
        }
        rd.Format=DXGI_FORMAT_R32_TYPELESS; rd.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        clear.Format=DXGI_FORMAT_D32_FLOAT; clear.DepthStencil.Depth=1;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&rd,D3D12_RESOURCE_STATE_DEPTH_WRITE,&clear,
            IID_PPV_ARGS(&depth))),"owned D32 depth");
        D3D12_DEPTH_STENCIL_VIEW_DESC dd={}; dd.Format=DXGI_FORMAT_D32_FLOAT; dd.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(depth.Get(),&dd,dsvs->GetCPUDescriptorHandleForHeapStart());
        require(SUCCEEDED(commands.create(device,queue)),"owned queue/fence context");
    }
    void bind(const Pipelines& pipelines) {
        auto* list=commands.list(); list->SetGraphicsRootSignature(pipelines.root.Get());
        const float extent[]={scenario==3?0:float(width),float(height)}; list->SetGraphicsRoot32BitConstants(0,2,extent,0);
        const D3D12_VERTEX_BUFFER_VIEW vb={vertex->GetGPUVirtualAddress(),sizeof(inputs),sizeof(Vertex)};
        const D3D12_INDEX_BUFFER_VIEW ib={index->GetGPUVirtualAddress(),sizeof(indices),DXGI_FORMAT_R32_UINT};
        list->IASetVertexBuffers(0,1,&vb); list->IASetIndexBuffer(&ib); list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    }
};
struct Image { std::array<std::vector<float>,3> color; std::vector<float> depth; std::vector<NativeWaterVertexOutput> corners; };
Image render(ID3D12Device* device,const Pipelines& pipelines,Fixture& fixture,unsigned stage) {
    Image image; NativeWaterVertexOutputBuffer feedback;
    require(SUCCEEDED(feedback.create(device,6)) && SUCCEEDED(fixture.commands.begin(pipelines.feedback[stage].Get())),"record post-stage UV/clip SO");
    fixture.bind(pipelines); auto* list=fixture.commands.list(); feedback.begin(list); list->DrawIndexedInstanced(6,1,0,0,0); feedback.end(list);
    require(SUCCEEDED(fixture.commands.submit()) && SUCCEEDED(fixture.commands.wait(30000)) && SUCCEEDED(feedback.copy(image.corners)) &&
        image.corners.size()==6,"all SO counts/finite corners retire before publication");
    require(SUCCEEDED(fixture.commands.begin(pipelines.raster[stage].Get())),"record retired UV raster");
    fixture.bind(pipelines); list=fixture.commands.list(); std::array<D3D12_RESOURCE_BARRIER,4> barriers{};
    for(unsigned p=0;p<4;++p) {
        barriers[p].Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barriers[p].Transition={p==3?fixture.depth.Get():fixture.colors[p].Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_COPY_SOURCE,p==3?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET};
    }
    if(fixture.copied) list->ResourceBarrier(4,barriers.data());
    const D3D12_VIEWPORT viewport={0,0,float(width),float(height),0,1}; const D3D12_RECT scissor={0,0,LONG(width),LONG(height)};
    list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
    const auto dsv=fixture.dsvs->GetCPUDescriptorHandleForHeapStart(); list->OMSetRenderTargets(3,fixture.rtv.data(),FALSE,&dsv);
    const float clear[4]={}; for(auto handle:fixture.rtv) list->ClearRenderTargetView(handle,clear,0,nullptr);
    list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr); list->DrawIndexedInstanced(6,1,0,0,0);
    for(auto& barrier:barriers) std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);
    list->ResourceBarrier(4,barriers.data()); std::array<CloudReadback,3> colors; CloudReadback depth;
    for(unsigned p=0;p<3;++p) require(SUCCEEDED(colors[p].create(device,fixture.colors[p].Get(),width,height)) &&
        SUCCEEDED(colors[p].record(list,fixture.colors[p].Get())),"record whole UV/owner MRT copies");
    require(SUCCEEDED(depth.create(device,fixture.depth.Get(),width,height)) && SUCCEEDED(depth.record(list,fixture.depth.Get())),"whole D32 copy, never boxes");
    require(SUCCEEDED(fixture.commands.submit()) && SUCCEEDED(fixture.commands.wait(30000)),"retain all resources through retired raster copies");
    for(unsigned p=0;p<3;++p) require(SUCCEEDED(colors[p].copyRgba32f(image.color[p],true)),"bottom-row-first full UV/owner readback");
    require(SUCCEEDED(depth.copyR32f(image.depth,true)),"retired whole D32 readback"); fixture.copied=true; return image;
}
bool bits(const std::vector<float>& a0,const std::vector<float>& b0) {
    return a0.size()==b0.size() && !a0.empty() && std::memcmp(a0.data(),b0.data(),a0.size()*sizeof(float))==0;
}
bool fullExact(const Image& a0,const Image& b0) {
    return bits(a0.color[0],b0.color[0]) && bits(a0.color[1],b0.color[1]) && bits(a0.color[2],b0.color[2]) && bits(a0.depth,b0.depth);
}
double modelWave(const Image& image,const Fixture& fixture,unsigned submitted,unsigned component,unsigned x,unsigned y) {
    const auto i=submitted*3; const auto& p0=image.corners[i].reference; const auto& p1=image.corners[i+1].reference; const auto& p2=image.corners[i+2].reference;
    const double q1x=double(p1[0])-p0[0],q1y=double(p1[1])-p0[1],q2x=double(p2[0])-p0[0],q2y=double(p2[1])-p0[1];
    const double area=q1x*q2y-q1y*q2x; require(std::isfinite(area) && area!=0,"CPU oracle receives only admitted nondegenerate triangle");
    const double dx=x+.5-p0[0],dy=y+.5-p0[1];
    const double l1=(dx*q2y-dy*q2x)/area,l2=(q1x*dy-q1y*dx)/area,l0=1-l1-l2;
    const double lambda[]={l0,l1,l2}; double numerator=0,denominator=0;
    for(unsigned v=0;v<3;++v) {
        const auto& source=fixture.inputs[fixture.indices[i+v]]; const double w=lambda[v]/source.clip[3];
        numerator+=w*source.waves[component]; denominator+=w;
    }
    require(std::isfinite(denominator) && denominator>0,"independent positive perspective denominator");
    return numerator/denominator;
}
void validate(const Image& original,const Image& candidate,const Fixture& fixture,unsigned permutation) {
    require(bits(original.color[0],candidate.color[0]) && bits(original.depth,candidate.depth),"whole coverage, canonical/submitted owners and D32 EXACT original");
    std::array<unsigned,2> planned{};
    for(unsigned i=0;i<6;++i) {
        const auto& input=fixture.inputs[fixture.indices[i]]; const auto& output=candidate.corners[i];
        require(std::memcmp(input.clip.data(),output.clip.data(),sizeof(Clip))==0 &&
            nativeWaterVertexWaveCoordinates(output)==input.waves,"SO preserves original clip ALL bits and six raw vertex waves");
        require(output.reference[2]==float(fixture.scenario<2 && (fixture.scenario==1 || input.owner==1)),"actual GPU strict-inside/degenerate/extent fallback gate");
        planned[i/3]=unsigned(output.reference[2]);
        std::cout<<"WaterUvPlaneCorner scenario="<<fixture.scenario<<" permutation="<<permutation<<" source="<<fixture.indices[i]
            <<" planned="<<output.reference[2]<<" snapped="<<std::setprecision(17)<<output.reference[0]<<','<<output.reference[1]
            <<" clipAllBitsExact=1 rawSixWavesExact=1 privateSOGridOnly=1"<<std::endl;
    }
    std::uint64_t covered=0,applied=0,changed=0,fallback=0; double maxModelError=0,maxWaveChange=0;
    constexpr double modelTolerance=.00025; // independent float-plane fixture bound; NOT live GL/RGB admission
    unsigned logged=0;
    for(std::size_t p=0;p<candidate.depth.size();++p) {
        const auto at=p*4; for(unsigned channel=0;channel<4;++channel) for(unsigned plane=0;plane<3;++plane)
            require(std::isfinite(candidate.color[plane][at+channel]),"every returned UV/owner channel finite");
        require(std::isfinite(candidate.depth[p]),"finite full D32");
        if(candidate.color[0][at+3]==0) {
            require(candidate.depth[p]==1,"uncovered depth remains clear");
            for(unsigned plane=0;plane<3;++plane) for(unsigned channel=0;channel<4;++channel)
                require(candidate.color[plane][at+channel]==0,"uncovered is zero, not ownership or UV agreement");
            continue;
        }
        ++covered; const auto submitted=unsigned(candidate.color[0][at+1])-1;
        require(submitted<2 && candidate.color[0][at]==fixture.inputs[fixture.indices[submitted*3]].owner,"submitted/canonical association valid under reorder");
        const bool used=candidate.color[2][at+2]==1;
        require(candidate.color[2][at+2]==float(planned[submitted]),"planned valid triangles apply; clipped/invalid cases fall back");
        if(!used) { ++fallback; require(std::memcmp(&original.color[1][at],&candidate.color[1][at],4*sizeof(float))==0 &&
            std::memcmp(&original.color[2][at],&candidate.color[2][at],4*sizeof(float))==0,"fallback entire eight UV/metadata floats exact"); continue; }
        ++applied; require(candidate.color[2][at+3]>0,"actual positive GPU denominator");
        double maxError=0,change=0;
        for(unsigned component=0;component<6;++component) {
            const unsigned plane=component<4?1u:2u,channel=component<4?component:component-4;
            const double value=candidate.color[plane][at+channel];
            const double reference=modelWave(candidate,fixture,submitted,component,static_cast<unsigned>(p%width),static_cast<unsigned>(p/width));
            maxError=std::max(maxError,std::abs(value-reference));
            change=std::max(change,std::abs(value-original.color[plane][at+channel]));
        }
        maxModelError=std::max(maxModelError,maxError); maxWaveChange=std::max(maxWaveChange,change); changed+=change>0;
        if(change>0 && logged++<3) std::cout<<std::setprecision(17)<<"WaterUvPlanePoint scenario="<<fixture.scenario<<" permutation="<<permutation
            <<" pixel="<<p%width<<','<<p/width<<" owner="<<candidate.color[0][at]<<" submitted="<<submitted
            <<" maxWaveChange="<<change<<" independentDoubleModelError="<<maxError<<" noGLAdmission=1"<<std::endl;
    }
    std::cout<<std::setprecision(17)<<"WaterUvPlaneSummary scenario="<<fixture.scenario<<" permutation="<<permutation<<" covered="<<covered
        <<" applied="<<applied<<" changedWavePixels="<<changed<<" fallbackExactPixels="<<fallback<<" maxWaveChange="<<maxWaveChange
        <<" maxModelError="<<maxModelError<<" modelTolerance="<<modelTolerance
        <<" fullCoverageAndBothOwnerIDsExact=1 fullD32Exact=1 noHardwareGridOrGLProof=1 noActualWaterVSPS=1 productionAccepted=0"<<std::endl;
    require(covered>0 && maxModelError<=modelTolerance,"nonempty measured raster and independent double barycentric model bound");
    if(fixture.scenario<2) require(applied>0 && changed>0,"non-vacuous six-wave correction on covered pixels");
    else require(applied==0 && fullExact(original,candidate),"invalid/degenerate domain remains exact original");
    if(fixture.scenario==0) require(fallback>0,"clipped triangle fallback actually covers pixels");
    // Original crack and arithmetic-loss anchors MUST stay covered where they existed.
    const unsigned anchors[][2]={{3334,1575},{2947,1569},{3200,1577},{3306,1580}};
    for(const auto& point:anchors) {
        const auto at=(std::size_t(point[1])*width+point[0])*4;
        if(original.color[0][at+3]>0) require(candidate.color[0][at+3]==1,"previous counterexample anchors retain original coverage");
    }
}
void rejectWrongWave(const Image& original,const Image& wrong,const Fixture& fixture,unsigned permutation) {
    require(bits(original.color[0],wrong.color[0]) && bits(original.depth,wrong.depth),"deliberate UV error leaves full coverage/owners/D32 intact");
    std::uint64_t applied=0,rejected=0;
    for(std::size_t p=0;p<wrong.depth.size();++p) if(wrong.color[0][p*4+3]>0 && wrong.color[2][p*4+2]==1) {
        ++applied; const auto submitted=unsigned(wrong.color[0][p*4+1])-1; require(submitted<2,"negative UV control primitive in domain");
        double error=0;
        for(unsigned component=0;component<6;++component) {
            const unsigned plane=component<4?1u:2u,channel=component<4?component:component-4;
            const auto reference=modelWave(wrong,fixture,submitted,component,static_cast<unsigned>(p%width),static_cast<unsigned>(p/width));
            error=std::max(error,std::abs(wrong.color[plane][p*4+channel]-reference));
        }
        rejected+=error>.00025;
    }
    require(applied>0 && rejected==applied,"independent six-wave model rejects every deliberately corrupted GPU packet");
    std::cout<<"WaterUvPlaneNegative scenario="<<fixture.scenario<<" permutation="<<permutation<<" applied="<<applied
        <<" wrongGpuUvPacketsRejected="<<rejected<<" coverageAndOwnersAndD32StillExact=1 actualCorrectionGSBlobShared=1"<<std::endl;
}
} // namespace
int main() {
    Com<ID3D12Debug> debug; const bool enabled=SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));
    if(enabled) debug->EnableDebugLayer();
    Com<ID3D12Device> device; Com<ID3D12CommandQueue> queue; Com<ID3D12InfoQueue> info;
    require(SUCCEEDED(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))),"hardware UV-plane device");
    D3D12_COMMAND_QUEUE_DESC desc={}; desc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"private UV queue"); device.As(&info); Pipelines pipelines(device.Get());
    for(unsigned scenario=0;scenario<4;++scenario) for(unsigned permutation=0;permutation<2;++permutation) {
        Fixture fixture(device.Get(),queue.Get(),scenario,permutation); const auto original=render(device.Get(),pipelines,fixture,0);
        { const auto passImage=render(device.Get(),pipelines,fixture,1); require(fullExact(original,passImage),"all three MRTs/D32 exact original/pass-through"); }
        { const auto candidate=render(device.Get(),pipelines,fixture,2); validate(original,candidate,fixture,permutation);
          const auto repeat=render(device.Get(),pipelines,fixture,2); require(fullExact(candidate,repeat) &&
            std::memcmp(candidate.corners.data(),repeat.corners.data(),6*sizeof(NativeWaterVertexOutput))==0,"full UV raster/SO repeat exact after owner reuse"); }
        { const auto wrong=render(device.Get(),pipelines,fixture,3); require(bits(original.depth,wrong.depth) && !bits(original.color[0],wrong.color[0]),
            "wrong primitive association detected independently of unchanged depth/coverage"); }
        if(scenario<2) { const auto wrongUv=render(device.Get(),pipelines,fixture,4); rejectWrongWave(original,wrongUv,fixture,permutation); }
        { const auto restored=render(device.Get(),pipelines,fixture,0); require(fullExact(original,restored),"original all planes restored after controls"); }
        std::cout<<"WaterUvPlaneRetirement scenario="<<scenario<<" permutation="<<permutation
            <<" originalPassAllPlanesExact=1 candidateRepeatAllPlanesAndSOExact=1 wrongOwnerDetected=1 originalRestoredExact=1"<<std::endl;
    }
    unsigned errors=0;
    if(info) for(UINT64 i=0;i<info->GetNumStoredMessagesAllowedByRetrievalFilter();++i) {
        SIZE_T size=0; info->GetMessage(i,nullptr,&size); std::vector<unsigned char> bytes(size); auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        require(SUCCEEDED(info->GetMessage(i,message,&size)),"read GPU validation messages");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION) { ++errors; std::cerr<<message->pDescription<<std::endl; }
    }
    std::cout<<"WaterUvPlaneDebug enabled="<<enabled<<" errors="<<errors<<std::endl; require(errors==0,"zero D3D12 validation errors");
    std::cout<<"[PASS] UV-only prototype: original clip/coverage/owners/D32, non-vacuous synthetic waves, independent grid-plane model, clipped/degenerate/extent fallback and retired repeats; no live water parity or production fix certified"<<std::endl;
}
