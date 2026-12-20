// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Headless mechanism control using literal post-VS clip positions from
// frame30083. Not a replay of its water VS/PS, optics, GL raster or lighting.
// Stages 5/6/7/8 decompose arithmetic: unsnapped viewport round-trip,
// centered snapped inverse, divide/multiply only, centered unsnapped round-trip.
#define NOMINMAX
#include <windows.h>
#include <d3d12sdklayers.h>
#include <utility>
#include "../firedodo_native_cloud_commands.h"
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_water_vertex_output.h"
#include "firedodo_water_component_control.h"
#include <iostream>
#include <iomanip>
#include <cstdlib>
#include <limits>
#include <algorithm>
#pragma comment(lib,"d3d12.lib")
#pragma comment(lib,"dxgi.lib")
#pragma comment(lib,"d3dcompiler.lib")
#include <d3dcompiler.h>

namespace {
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
constexpr unsigned width=3841,height=1978,anchorX=3334,anchorY=1575;
using Clip=std::array<float,4>;
struct Vertex { Clip clip; float owner; float permit=0; };
constexpr Clip a={77.659347534179688f,54.542438507080078f,95.514808654785156f,95.605484008789062f};
constexpr Clip b={88.461807250976562f,73.641792297363281f,123.00801086425781f,123.09600830078125f};
constexpr Clip c={51.239974975585938f,62.351856231689453f,106.75633239746094f,106.84591674804688f};
constexpr Clip d={114.88117980957031f,65.832374572753906f,111.76648712158203f,111.85557556152344f};
constexpr std::array<Vertex,6> vertices={{{a,1},{b,1},{c,1},{d,2},{b,2},{a,2}}};
void require(bool ok,const char* message) {
    if(!ok) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
Com<ID3DBlob> compile(const std::string& source,const char* entry,const char* profile) {
    Com<ID3DBlob> blob,error;
    const auto hr=D3DCompile(source.data(),source.size(),"private-captured-water-shared-edge",nullptr,nullptr,
        entry,profile,D3DCOMPILE_ENABLE_STRICTNESS,0,&blob,&error);
    if(FAILED(hr) && error) std::cerr<<static_cast<const char*>(error->GetBufferPointer());
    require(SUCCEEDED(hr),"compile independent clip-space coverage/telemetry shader"); return blob;
}
// The inside/compensate expressions are deliberately literal copies of the
// private candidate. This independent harness isolates their edge mechanism;
// it does not replace or expose the renderer's retained shader bytecode.
const std::string shader=R"(
struct VSOut {
    float4 position:SV_Position; float3 original:TEXCOORD0;
    float2 metadata:TEXCOORD1; nointerpolation float4 channels:TEXCOORD2;
};
struct GSOut {
    float4 position:SV_Position; float3 original:TEXCOORD0;
    float2 metadata:TEXCOORD1; nointerpolation float4 channels:TEXCOORD2;
    uint primitive:SV_PrimitiveID;
};
cbuffer PrivateWaterViewport:register(b3) { float2 extent; };
VSOut vs(float4 p:POSITION,float owner:TEXCOORD0,float permit:TEXCOORD1) {
    VSOut v; v.position=p; v.original=float3(p.xy,p.w); v.metadata=0; v.channels=float4(owner,permit,0,0); return v;
}
float4 ps(GSOut v):SV_Target0 {
    return float4(v.channels.x,float(v.primitive+1),0,1);
}
GSOut exportVertex(VSOut value,uint primitive,bool changed) {
    GSOut result; result.position=value.position; result.original=value.original;
    result.metadata=float2(changed?1:0,float(primitive+1)); result.channels=value.channels;
    result.primitive=primitive; return result;
}
bool inside(float4 p) {
    return all(isfinite(p)) && p.w>0 && all(abs(p.xy)<p.w) && p.z>0 && p.z<p.w;
}
float4 compensate(float4 p) {
    precise float2 scale=extent*.5;
    precise float2 ndc=p.xy/p.w;
    precise float2 product=ndc*scale;
    precise float2 window=product+scale;
    precise float2 snapped=round(window*256)/256;
    precise float2 recovered=snapped/scale-1;
    p.xy=recovered*p.w; return p;
}
// Private arithmetic decomposition only, not new renderer candidates.
float4 roundTripOnly(float4 p) {
    precise float2 scale=extent*.5;
    precise float2 ndc=p.xy/p.w;
    precise float2 product=ndc*scale;
    precise float2 window=product+scale;
    precise float2 recovered=window/scale-1;
    p.xy=recovered*p.w; return p;
}
float4 stableInverse(float4 p) {
    precise float2 scale=extent*.5;
    precise float2 ndc=p.xy/p.w;
    precise float2 product=ndc*scale;
    precise float2 window=product+scale;
    precise float2 snapped=round(window*256)/256;
    precise float2 centered=snapped-scale;
    precise float2 recovered=centered/scale;
    p.xy=recovered*p.w; return p;
}
float4 divideMultiplyOnly(float4 p) {
    precise float2 ndc=p.xy/p.w;
    precise float2 recovered=ndc*p.w;
    p.xy=recovered; return p;
}
float4 centeredRoundTrip(float4 p) {
    precise float2 scale=extent*.5;
    precise float2 ndc=p.xy/p.w;
    precise float2 product=ndc*scale;
    precise float2 window=product+scale;
    precise float2 centered=window-scale;
    precise float2 recovered=centered/scale;
    p.xy=recovered*p.w; return p;
}
[maxvertexcount(3)] void passThrough(triangle VSOut values[3],uint primitive:SV_PrimitiveID,
    inout TriangleStream<GSOut> stream) {
    for(uint v=0;v<3;++v) stream.Append(exportVertex(values[v],primitive,false)); stream.RestartStrip();
}
[maxvertexcount(3)] void mixed(triangle VSOut values[3],uint primitive:SV_PrimitiveID,
    inout TriangleStream<GSOut> stream) {
    bool admitted=inside(values[0].position) && inside(values[1].position) && inside(values[2].position);
    for(uint v=0;v<3;++v) { VSOut value=values[v];
        if(admitted) value.position=compensate(value.position);
        stream.Append(exportVertex(value,primitive,admitted)); } stream.RestartStrip();
}
[maxvertexcount(3)] void coherent(triangle VSOut values[3],uint primitive:SV_PrimitiveID,
    inout TriangleStream<GSOut> stream) {
    for(uint v=0;v<3;++v) { VSOut value=values[v]; bool admitted=inside(value.position);
        if(admitted) value.position=compensate(value.position);
        stream.Append(exportVertex(value,primitive,admitted)); } stream.RestartStrip();
}
[maxvertexcount(3)] void componentControl(triangle VSOut values[3],uint primitive:SV_PrimitiveID,
    inout TriangleStream<GSOut> stream) {
    bool admitted=values[0].channels.y==1 && values[1].channels.y==1 && values[2].channels.y==1 &&
        inside(values[0].position) && inside(values[1].position) && inside(values[2].position);
    for(uint v=0;v<3;++v) { VSOut value=values[v];
        if(admitted) value.position=compensate(value.position);
        stream.Append(exportVertex(value,primitive,admitted)); } stream.RestartStrip();
}
[maxvertexcount(3)] void roundTripControl(triangle VSOut values[3],uint primitive:SV_PrimitiveID,
    inout TriangleStream<GSOut> stream) {
    bool admitted=inside(values[0].position) && inside(values[1].position) && inside(values[2].position);
    for(uint v=0;v<3;++v) { VSOut value=values[v];
        if(admitted) value.position=roundTripOnly(value.position);
        stream.Append(exportVertex(value,primitive,admitted)); } stream.RestartStrip();
}
[maxvertexcount(3)] void inverseControl(triangle VSOut values[3],uint primitive:SV_PrimitiveID,
    inout TriangleStream<GSOut> stream) {
    bool admitted=inside(values[0].position) && inside(values[1].position) && inside(values[2].position);
    for(uint v=0;v<3;++v) { VSOut value=values[v];
        if(admitted) value.position=stableInverse(value.position);
        stream.Append(exportVertex(value,primitive,admitted)); } stream.RestartStrip();
}
[maxvertexcount(3)] void divideMultiplyControl(triangle VSOut values[3],uint primitive:SV_PrimitiveID,
    inout TriangleStream<GSOut> stream) {
    bool admitted=inside(values[0].position) && inside(values[1].position) && inside(values[2].position);
    for(uint v=0;v<3;++v) { VSOut value=values[v];
        if(admitted) value.position=divideMultiplyOnly(value.position);
        stream.Append(exportVertex(value,primitive,admitted)); } stream.RestartStrip();
}
[maxvertexcount(3)] void centeredRoundTripControl(triangle VSOut values[3],uint primitive:SV_PrimitiveID,
    inout TriangleStream<GSOut> stream) {
    bool admitted=inside(values[0].position) && inside(values[1].position) && inside(values[2].position);
    for(uint v=0;v<3;++v) { VSOut value=values[v];
        if(admitted) value.position=centeredRoundTrip(value.position);
        stream.Append(exportVertex(value,primitive,admitted)); } stream.RestartStrip();
}
)";
struct Pipelines {
    Com<ID3D12RootSignature> root;
    std::array<Com<ID3D12PipelineState>,9> raster,feedback;
    Pipelines(ID3D12Device* device) {
        D3D12_ROOT_PARAMETER parameter={}; parameter.ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameter.Constants={3,0,2}; parameter.ShaderVisibility=D3D12_SHADER_VISIBILITY_GEOMETRY;
        D3D12_ROOT_SIGNATURE_DESC rs={1,&parameter,0,nullptr,static_cast<D3D12_ROOT_SIGNATURE_FLAGS>(
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT|D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT)};
        Com<ID3DBlob> serialized,error;
        require(SUCCEEDED(D3D12SerializeRootSignature(&rs,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error)) &&
            SUCCEEDED(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root))),
            "private clip control root signature");
        const auto vs=compile(shader,"vs","vs_5_0"),ps=compile(shader,"ps","ps_5_0");
        const char* entries[]={"passThrough","mixed","coherent","componentControl","roundTripControl","inverseControl",
            "divideMultiplyControl","centeredRoundTripControl"};
        const D3D12_INPUT_ELEMENT_DESC layout[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32_FLOAT,0,16,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",1,DXGI_FORMAT_R32_FLOAT,0,20,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        const D3D12_SO_DECLARATION_ENTRY outputs[]={
            {0,"SV_Position",0,0,4,0},{0,"TEXCOORD",0,0,3,0},
            {0,"TEXCOORD",1,0,2,0},{0,"TEXCOORD",2,0,4,0}};
        for(unsigned stage=0;stage<9;++stage) {
            Com<ID3DBlob> gs; if(stage) gs=compile(shader,entries[stage-1],"gs_5_0");
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd={}; pd.pRootSignature=root.Get();
            pd.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; pd.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
            if(gs) pd.GS={gs->GetBufferPointer(),gs->GetBufferSize()};
            pd.InputLayout={layout,3}; pd.SampleMask=UINT_MAX; pd.SampleDesc.Count=1;
            pd.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pd.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
            pd.RasterizerState.DepthClipEnable=TRUE; pd.NumRenderTargets=1;
            pd.RTVFormats[0]=DXGI_FORMAT_R32G32B32A32_FLOAT;
            pd.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
            pd.DSVFormat=DXGI_FORMAT_D32_FLOAT; pd.DepthStencilState.DepthEnable=TRUE;
            pd.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL; pd.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
            const auto rasterHr=device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&raster[stage]));
            if(FAILED(rasterHr)) {
                std::cerr<<"Raster PSO stage="<<stage<<" hr=0x"<<std::hex<<rasterHr<<std::dec<<std::endl;
                Com<ID3D12InfoQueue> info; device->QueryInterface(IID_PPV_ARGS(&info));
                if(info) for(UINT64 messageIndex=0;messageIndex<info->GetNumStoredMessagesAllowedByRetrievalFilter();++messageIndex) {
                    SIZE_T size=0; info->GetMessage(messageIndex,nullptr,&size); std::vector<unsigned char> bytes(size);
                    auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
                    if(SUCCEEDED(info->GetMessage(messageIndex,message,&size))) std::cerr<<message->pDescription<<std::endl;
                }
            }
            require(SUCCEEDED(rasterHr),"shared VS/PS clip-control raster states");
            const UINT stride=sizeof(NativeWaterVertexOutput);
            pd.PS={}; pd.StreamOutput={outputs,4,&stride,1,D3D12_SO_NO_RASTERIZED_STREAM};
            pd.NumRenderTargets=0; pd.RTVFormats[0]=DXGI_FORMAT_UNKNOWN; pd.DSVFormat=DXGI_FORMAT_UNKNOWN; pd.DepthStencilState={};
            require(SUCCEEDED(device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&feedback[stage]))),"same VS/GS post-stage SO companion");
        }
    }
};
Com<ID3D12Resource> buffer(ID3D12Device* device,const void* data,std::size_t bytes) {
    Com<ID3D12Resource> resource; D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width=bytes;
    desc.Height=desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,
        nullptr,IID_PPV_ARGS(&resource))),"private immutable clip/index upload");
    void* mapped=nullptr; const D3D12_RANGE empty={0,0};
    require(SUCCEEDED(resource->Map(0,&empty,&mapped)),"map private clip upload");
    std::memcpy(mapped,data,bytes); resource->Unmap(0,nullptr); return resource;
}
struct Fixture {
    Com<ID3D12Resource> vertex,index,color,depth;
    Com<ID3D12DescriptorHeap> rtvs,dsvs;
    CloudCommandContext commands;
    std::array<Vertex,6> inputs=vertices;
    std::array<std::uint32_t,6> indices{};
    bool copied=false;
    Fixture(ID3D12Device* device,ID3D12CommandQueue* queue,unsigned permutation,bool allInside=false) {
        if(allInside) inputs[3].clip[0]=100; // Distinct control, NOT a captured endpoint.
        const std::vector<water_component_control::Triangle> triangles={
            {inputs[0].clip,inputs[1].clip,inputs[2].clip},{inputs[3].clip,inputs[4].clip,inputs[5].clip}};
        const auto plan=water_component_control::makePlan(triangles,true);
        require(plan.available && plan.component[0]==plan.component[1] &&
            plan.admitted[0]==unsigned(allInside) && plan.admitted[1]==unsigned(allInside),
            "complete-domain exact duplicated-corner planner rejects mixed component, retains all-inside control");
        for(unsigned v=0;v<6;++v) inputs[v].permit=float(plan.admitted[v/3]);
        std::cout<<"WaterComponentPlan allInsideControl="<<allInside<<" admitted="<<plan.admitted[0]<<','<<plan.admitted[1]
            <<" exactSuppliedDomainOnly=1 liveTopologyComplete=0 productionAccepted=0"<<std::endl;
        require(vertices[0].clip==vertices[5].clip && vertices[1].clip==vertices[4].clip,
            "duplicated input corners are bit-identical at different vertex indices");
        for(unsigned p=0;p<2;++p) for(unsigned v=0;v<3;++v)
            indices[p*3+v]=(permutation?1-p:p)*3+(permutation?(v+1)%3:v);
        vertex=buffer(device,inputs.data(),sizeof(inputs)); index=buffer(device,indices.data(),sizeof(indices));
        D3D12_DESCRIPTOR_HEAP_DESC hd={}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors=1;
        require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtvs))),"private coverage RTV");
        hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&dsvs))),"private depth DSV");
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC rd={}; rd.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        rd.Width=width; rd.Height=height; rd.DepthOrArraySize=rd.MipLevels=1; rd.SampleDesc.Count=1;
        rd.Format=DXGI_FORMAT_R32G32B32A32_FLOAT; rd.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE clear={}; clear.Format=rd.Format;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&rd,D3D12_RESOURCE_STATE_RENDER_TARGET,
            &clear,IID_PPV_ARGS(&color))),"full capture-extent coverage target");
        device->CreateRenderTargetView(color.Get(),nullptr,rtvs->GetCPUDescriptorHandleForHeapStart());
        rd.Format=DXGI_FORMAT_R32_TYPELESS; rd.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        clear.Format=DXGI_FORMAT_D32_FLOAT; clear.DepthStencil.Depth=1;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&rd,D3D12_RESOURCE_STATE_DEPTH_WRITE,
            &clear,IID_PPV_ARGS(&depth))),"full capture-extent D32 target");
        D3D12_DEPTH_STENCIL_VIEW_DESC dd={}; dd.Format=DXGI_FORMAT_D32_FLOAT; dd.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(depth.Get(),&dd,dsvs->GetCPUDescriptorHandleForHeapStart());
        require(SUCCEEDED(commands.create(device,queue)),"private queue context");
    }
    void bind(const Pipelines& pipelines) {
        auto* list=commands.list(); list->SetGraphicsRootSignature(pipelines.root.Get());
        const float extent[]={float(width),float(height)}; list->SetGraphicsRoot32BitConstants(0,2,extent,0);
        const D3D12_VERTEX_BUFFER_VIEW vb={vertex->GetGPUVirtualAddress(),sizeof(inputs),sizeof(Vertex)};
        const D3D12_INDEX_BUFFER_VIEW ib={index->GetGPUVirtualAddress(),sizeof(indices),DXGI_FORMAT_R32_UINT};
        list->IASetVertexBuffers(0,1,&vb); list->IASetIndexBuffer(&ib); list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    }
};
struct Image { std::vector<float> color,depth; std::vector<NativeWaterVertexOutput> emitted; };
// Reuse the 13-float SO storage only: reference=original XY/W,
// bigWave=changed flag/submitted ID, littleWave=canonical owner/CPU permit/zero padding.
// These telemetry fields are NOT water UVs or an actual water shader ABI replay.
Image render(ID3D12Device* device,const Pipelines& pipelines,Fixture& fixture,unsigned stage) {
    Image image; NativeWaterVertexOutputBuffer feedback;
    require(SUCCEEDED(feedback.create(device,6)) && SUCCEEDED(fixture.commands.begin(pipelines.feedback[stage].Get())),
        "record actual post-stage corners with count/counter telemetry");
    fixture.bind(pipelines); auto* list=fixture.commands.list();
    feedback.begin(list); list->DrawIndexedInstanced(6,1,0,0,0); feedback.end(list);
    require(SUCCEEDED(fixture.commands.submit()) && SUCCEEDED(fixture.commands.wait(30000)) &&
        SUCCEEDED(feedback.copy(image.emitted)) && image.emitted.size()==6,"SO query/count and all corners retire before reading");
    require(SUCCEEDED(fixture.commands.begin(pipelines.raster[stage].Get())),"retired context can record paired raster");
    fixture.bind(pipelines); list=fixture.commands.list();
    std::array<D3D12_RESOURCE_BARRIER,2> barriers{};
    for(unsigned p=0;p<2;++p) {
        auto& barrier=barriers[p]; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={p?fixture.depth.Get():fixture.color.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_COPY_SOURCE,p?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET};
    }
    if(fixture.copied) list->ResourceBarrier(2,barriers.data());
    const D3D12_VIEWPORT viewport={0,0,float(width),float(height),0,1}; const D3D12_RECT scissor={0,0,LONG(width),LONG(height)};
    list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
    const auto rtv=fixture.rtvs->GetCPUDescriptorHandleForHeapStart(),dsv=fixture.dsvs->GetCPUDescriptorHandleForHeapStart();
    list->OMSetRenderTargets(1,&rtv,FALSE,&dsv); const float clear[4]={}; list->ClearRenderTargetView(rtv,clear,0,nullptr);
    list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr); list->DrawIndexedInstanced(6,1,0,0,0);
    for(auto& barrier:barriers) std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);
    list->ResourceBarrier(2,barriers.data());
    CloudReadback colors,depths;
    require(SUCCEEDED(colors.create(device,fixture.color.Get(),width,height)) && SUCCEEDED(colors.record(list,fixture.color.Get())) &&
        SUCCEEDED(depths.create(device,fixture.depth.Get(),width,height)) && SUCCEEDED(depths.record(list,fixture.depth.Get())),
        "whole typed RGBA/D32 copies, never depth boxes");
    require(SUCCEEDED(fixture.commands.submit()) && SUCCEEDED(fixture.commands.wait(30000)) &&
        SUCCEEDED(colors.copyRgba32f(image.color,true)) && SUCCEEDED(depths.copyR32f(image.depth,true)),
        "same bottom-row-first raster reads retire before publication");
    fixture.copied=true;
    for(std::size_t p=0;p<image.depth.size();++p) {
        const auto i=p*4; require(std::isfinite(image.depth[p]) && image.depth[p]>=0 && image.depth[p]<=1,"finite bounded D32");
        for(unsigned channel=0;channel<4;++channel) require(std::isfinite(image.color[i+channel]),"all coverage channels finite");
        if(image.color[i+3]==0) require(image.depth[p]==1 && image.color[i]==0 && image.color[i+1]==0 && image.color[i+2]==0,
            "uncovered remains all-clear, not ownership of primitive zero");
        else require(image.color[i+3]==1 && (image.color[i]==1 || image.color[i]==2) &&
            (image.color[i+1]==1 || image.color[i+1]==2) && image.color[i+2]==0,"covered canonical and submitted primitive IDs valid");
    }
    return image;
}
bool bits(const std::vector<float>& x,const std::vector<float>& y) {
    return x.size()==y.size() && !x.empty() && std::memcmp(x.data(),y.data(),x.size()*sizeof(float))==0;
}
const NativeWaterVertexOutput& corner(const Image& image,const Fixture& fixture,unsigned source) {
    for(unsigned i=0;i<6;++i) if(fixture.indices[i]==source) return image.emitted[i];
    require(false,"original corner exists in emitted permutation"); return image.emitted[0];
}
void componentCpuControls() {
    using namespace water_component_control;
    const Triangle first={a,b,c},clipped={d,b,a};
    const Clip e={10,20,40,50},f={20,30,50,60},g={30,20,60,70};
    const Triangle singleton={e,f,g};
    const auto selective=makePlan({first,clipped,singleton},true);
    require(selective.available && selective.admitted==std::vector<unsigned>{0,0,1},
        "reject connected mixed pair without globally disabling disconnected inside component");
    const Triangle middle={c,e,f},end={f,g,d};
    const auto chain=makePlan({first,middle,end},true);
    require(chain.available && chain.admitted==std::vector<unsigned>{0,0,0} &&
        chain.component[0]==chain.component[2],"clipped fallback propagates through vertex contact across entire component");
    const auto reordered=makePlan({end,middle,first,singleton},true);
    require(reordered.available && reordered.admitted==std::vector<unsigned>{0,0,0,0},
        "transitive rejection survives submission reorder and newly connected formerly isolated component");
    auto reversed=clipped; std::swap(reversed[0],reversed[2]);
    const auto winding=makePlan({reversed,first,singleton},true);
    require(winding.available && winding.admitted==std::vector<unsigned>{0,0,1},"winding and duplicate vertex indices irrelevant");
    auto insideSecond=clipped; insideSecond[0][0]=100;
    const auto allInside=makePlan({first,insideSecond},true);
    require(allInside.available && allInside.admitted==std::vector<unsigned>{1,1},"inside connected component remains eligible");
    require(!makePlan({first,clipped},false).available && !makePlan({},true).available &&
        !makePlan(std::vector<Triangle>(maxTriangles+1,first),true).available,"incomplete, empty and over-budget domains unavailable");
    const auto bounded=makePlan(std::vector<Triangle>(maxTriangles,first),true);
    require(bounded.available && bounded.admitted.size()==maxTriangles &&
        std::all_of(bounded.admitted.begin(),bounded.admitted.end(),[](unsigned p){return p==1;}),"exact budget boundary supported");
    for(unsigned boundary=0;boundary<7;++boundary) {
        auto edge=first;
        if(boundary<4) edge[2][boundary/2]=(boundary%2?-1.0f:1.0f)*edge[2][3];
        else if(boundary==4) edge[2][2]=0;
        else if(boundary==5) edge[2][2]=edge[2][3];
        else edge[2][3]=0;
        const auto boundaryPlan=makePlan({first,edge},true);
        require(boundaryPlan.available && boundaryPlan.admitted==std::vector<unsigned>{0,0},
            "strict clip-plane equality and nonpositive W propagate component fallback");
    }
    auto invalid=first; invalid[2][0]=std::numeric_limits<float>::quiet_NaN();
    require(!makePlan({first,invalid},true).available,"nonfinite input invalidates entire plan, no partial publication");
    invalid[2][0]=std::numeric_limits<float>::infinity();
    require(!makePlan({first,invalid},true).available,"infinite input unavailable");
    auto zero=singleton; zero[0][0]=0;
    auto minusZero=zero; minusZero[0][0]=-0.0f; minusZero[2][0]=minusZero[2][3];
    const auto signedZero=makePlan({zero,minusZero},true);
    require(signedZero.available && signedZero.admitted==std::vector<unsigned>{0,0},"signed zero must not miss shared geometric corner");
    auto ulp=clipped; ulp[1][0]=std::nextafter(ulp[1][0],INFINITY); ulp[2][0]=std::nextafter(ulp[2][0],INFINITY);
    const auto unmatched=makePlan({first,ulp},true);
    require(unmatched.available && unmatched.admitted==std::vector<unsigned>{1,0},
        "one-ULP endpoints NOT welded: exact-input scope limitation explicit, not geometric safety proof");
    std::cout<<"WaterComponentCpuControls selective=1 transitiveVertexContact=1 reordered=1 winding=1 signedZero=1"
        " unavailableDomainsRejected=1 exactOnlyLimitObserved=1 liveTopologyComplete=0 productionAccepted=0"<<std::endl;
}
void inspect(const Image& image,const Fixture& fixture,unsigned stage,unsigned permutation) {
    for(unsigned i=0;i<6;++i) {
        const auto source=fixture.indices[i]; const auto& input=fixture.inputs[source];
        const auto& original=input.clip; const auto& output=image.emitted[i];
        const bool changed=stage==2?(source<3 || water_component_control::inside(fixture.inputs[3].clip)):
            stage==3?water_component_control::inside(original):stage==4?input.permit==1:false;
        require(output.reference==std::array<float,3>{original[0],original[1],original[3]} &&
            output.littleWave==std::array<float,4>{input.owner,input.permit,0,0},"SO untouched source reference/canonical identity/permit");
        require(output.bigWave[0]==float(changed) && output.bigWave[1]==float(stage?i/3+1:0),"GPU whole-triangle/per-corner classification and original primitive identity");
        require(output.clip[2]==original[2] && output.clip[3]==original[3],"every stage preserves original clip Z/W");
        if(!changed) require(output.clip==original,"unmodified corners preserve all original bits");
        else require(output.clip!=original,"non-vacuous actual GPU compensated corner");
        std::cout<<std::setprecision(17)<<"WaterSharedEdgeCorner permutation="<<permutation<<" stage="<<stage<<" source="<<source
            <<" changed="<<changed<<" gpuClip="<<output.clip[0]<<','<<output.clip[1]<<','<<output.clip[2]<<','<<output.clip[3]<<std::endl;
    }
    const auto ab=corner(image,fixture,0).clip==corner(image,fixture,5).clip;
    const auto bb=corner(image,fixture,1).clip==corner(image,fixture,4).clip;
    const bool equal=stage!=2 || water_component_control::inside(fixture.inputs[3].clip);
    require(ab==equal && bb==equal,"shared endpoints diverge ONLY under mixed gating of captured pair");
    unsigned neighborhood=0; for(unsigned y=anchorY-1;y<=anchorY+1;++y) for(unsigned x=anchorX-1;x<=anchorX+1;++x)
        neighborhood+=image.color[(std::size_t(y)*width+x)*4+3]>0;
    const auto offset=std::size_t(anchorY)*width+anchorX;
    std::cout<<std::setprecision(17)<<"WaterSharedEdgeAnchor permutation="<<permutation<<" stage="<<stage<<" pixel="<<anchorX<<','<<anchorY
        <<" covered="<<(image.color[offset*4+3]>0)<<" canonicalOwner="<<image.color[offset*4]
        <<" depth="<<image.depth[offset]<<" neighborhoodCovered="<<neighborhood<<" sharedEndpointsEqual="<<(ab && bb)
        <<" copiedClipFixtureOnly=1 liveWaterParity=0 productionAccepted=0"<<std::endl;
}
// Pure double-precision location model from observed SO/literal clips. This
// distance does NOT emulate hardware viewport/subpixel quantization or prove
// raster ownership. Pixel Y is bottom-row-first, matching readbacks.
double segmentDistance(unsigned x,unsigned y,const Clip& a0,const Clip& b0) {
    const auto project=[](const Clip& p) {
        return std::array<double,2>{(double(p[0])/p[3]+1)*width*.5,(double(p[1])/p[3]+1)*height*.5};
    };
    const auto a1=project(a0),b1=project(b0);
    const double dx=b1[0]-a1[0],dy=b1[1]-a1[1],px=x+.5-a1[0],py=y+.5-a1[1];
    const double length=dx*dx+dy*dy;
    const double t=length>0?std::clamp((px*dx+py*dy)/length,0.0,1.0):0;
    return std::hypot(px-t*dx,py-t*dy);
}
void arithmeticObservation(const Image& original,const Image& standard,const Image& image,
    const Fixture& fixture,unsigned stage,unsigned permutation) {
    unsigned changedCorners=0;
    for(unsigned i=0;i<6;++i) {
        const auto source=fixture.indices[i]; const auto& input=fixture.inputs[source]; const auto& output=image.emitted[i];
        require(water_component_control::inside(input.clip) && output.bigWave==std::array<float,2>{1,float(i/3+1)} &&
            output.reference==std::array<float,3>{input.clip[0],input.clip[1],input.clip[3]} &&
            output.littleWave==std::array<float,4>{input.owner,input.permit,0,0},"arithmetic-control applied flag and source identity observed");
        require(output.clip[2]==input.clip[2] && output.clip[3]==input.clip[3],"arithmetic controls preserve Z/W");
        const bool changed=std::memcmp(output.clip.data(),input.clip.data(),sizeof(Clip))!=0;
        changedCorners+=changed;
        std::cout<<std::setprecision(17)<<"WaterArithmeticCorner permutation="<<permutation<<" stage="<<stage<<" source="<<source
            <<" applied=1 bitsChanged="<<changed<<" gpuClip="<<output.clip[0]<<','<<output.clip[1]<<','<<output.clip[2]<<','<<output.clip[3]
            <<" gpuShaderOutputOnly=1 hardwareViewportUnobserved=1"<<std::endl;
    }
    require(corner(image,fixture,0).clip==corner(image,fixture,5).clip &&
        corner(image,fixture,1).clip==corner(image,fixture,4).clip,"both arithmetic variants preserve shared endpoint equality");
    std::uint64_t lost=0,added=0,ownerChanged=0,depthChanged=0;
    unsigned logged=0;
    const unsigned edgeSources[][2]={{0,1},{1,2},{2,0},{4,3},{3,5}};
    const char* edgeLabels[]={"shared-AB","outer-BC","outer-CA","outer-BD","outer-DA"};
    for(std::size_t p=0;p<original.depth.size();++p) {
        const bool before=original.color[p*4+3]>0,after=image.color[p*4+3]>0;
        lost+=before && !after; added+=!before && after;
        ownerChanged+=before && after && original.color[p*4]!=image.color[p*4];
        depthChanged+=std::memcmp(&original.depth[p],&image.depth[p],sizeof(float))!=0;
        if(before && !after && logged++<8) {
            const unsigned x=static_cast<unsigned>(p%width),y=static_cast<unsigned>(p/width);
            unsigned nearest=0; double best=std::numeric_limits<double>::infinity();
            for(unsigned edge=0;edge<5;++edge) {
                const auto distance=segmentDistance(x,y,fixture.inputs[edgeSources[edge][0]].clip,fixture.inputs[edgeSources[edge][1]].clip);
                if(distance<best) { best=distance; nearest=edge; }
            }
            std::cout<<std::setprecision(17)<<"WaterArithmeticLostPixel permutation="<<permutation<<" stage="<<stage<<" pixel="<<x<<','<<y
                <<" originalOwner="<<original.color[p*4]<<" originalDepth="<<original.depth[p]<<" candidateDepth="<<image.depth[p]
                <<" nearestOriginalDoubleProjectedSegment="<<edgeLabels[nearest]<<" originalDistancePixels="<<best
                <<" candidateDistancePixels="<<segmentDistance(x,y,corner(image,fixture,edgeSources[nearest][0]).clip,corner(image,fixture,edgeSources[nearest][1]).clip)
                <<" doubleProjectionModelOnly=1 hardwareSubpixelQuantizationUnobserved=1 noGLAdmission=1"<<std::endl;
        }
    }
    std::cout<<"WaterArithmeticCoverage permutation="<<permutation<<" stage="<<stage<<" changedGpuCorners="<<changedCorners
        <<" coverageLost="<<lost<<" coverageAdded="<<added<<" coveredCanonicalOwnerChanged="<<ownerChanged<<" depthBitsChanged="<<depthChanged
        <<" originalRGBAExact="<<bits(original.color,image.color)<<" originalD32Exact="<<bits(original.depth,image.depth)
        <<" standardSnapRGBAExact="<<bits(standard.color,image.color)<<" standardSnapD32Exact="<<bits(standard.depth,image.depth)
        <<" allInsideSyntheticControl=1 productionAccepted=0"<<std::endl;
}
} // namespace
int main() {
    componentCpuControls();
    Com<ID3D12Debug> debug; const bool debugEnabled=SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));
    if(debugEnabled) debug->EnableDebugLayer();
    Com<ID3D12Device> device; Com<ID3D12CommandQueue> queue; Com<ID3D12InfoQueue> info;
    require(SUCCEEDED(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))),"hardware D3D12 clip-edge device");
    D3D12_COMMAND_QUEUE_DESC desc={}; desc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"private direct queue"); device.As(&info);
    Pipelines pipelines(device.Get());
    for(unsigned permutation=0;permutation<2;++permutation) {
        Fixture fixture(device.Get(),queue.Get(),permutation);
        const auto original=render(device.Get(),pipelines,fixture,0); inspect(original,fixture,0,permutation);
        const auto pass=render(device.Get(),pipelines,fixture,1); inspect(pass,fixture,1,permutation);
        require(bits(original.color,pass.color) && bits(original.depth,pass.depth),"full RGBA/D32 exact original/pass-through control");
        const auto mixed=render(device.Get(),pipelines,fixture,2); inspect(mixed,fixture,2,permutation);
        const auto coherent=render(device.Get(),pipelines,fixture,3); inspect(coherent,fixture,3,permutation);
        const auto rejected=render(device.Get(),pipelines,fixture,4); inspect(rejected,fixture,4,permutation);
        require(bits(original.color,rejected.color) && bits(original.depth,rejected.depth),
            "component rejection preserves ENTIRE original coverage, canonical/submitted owners and D32, not just anchor");
        const auto rejectedRepeat=render(device.Get(),pipelines,fixture,4);
        require(bits(rejected.color,rejectedRepeat.color) && bits(rejected.depth,rejectedRepeat.depth) &&
            std::memcmp(rejected.emitted.data(),rejectedRepeat.emitted.data(),6*sizeof(NativeWaterVertexOutput))==0,
            "rejected component repeats full raster and telemetry exactly after retirement");
        std::cout<<"WaterComponentGpuRejection permutation="<<permutation
            <<" fullRGBAAndD32OriginalExact=1 globalCoverageLost=0 canonicalAndSubmittedOwnerPreserved=1"
            " postStageCornersUnchanged=1 repeatExact=1 noWaterColorParity=1 productionAccepted=0"<<std::endl;
        const auto point=std::size_t(anchorY)*width+anchorX;
        require(original.color[point*4+3]==1 && mixed.color[point*4+3]==0 && coherent.color[point*4+3]==1,
            "literal captured lost pixel reproduces only under mixed gate and recovers under coherent edge handling");
        std::uint64_t lost=0,added=0,restored=0,coherentLost=0;
        unsigned loggedLosses=0;
        for(std::size_t p=0;p<original.depth.size();++p) {
            const bool b0=original.color[p*4+3]>0,m=mixed.color[p*4+3]>0,c0=coherent.color[p*4+3]>0;
            lost+=b0 && !m; added+=!b0 && m; restored+=b0 && !m && c0; coherentLost+=b0 && !c0;
            if(b0 && (!m || !c0) && loggedLosses<8) {
                ++loggedLosses;
                std::cout<<std::setprecision(17)<<"WaterSharedEdgeLostPixel permutation="<<permutation
                    <<" pixel="<<p%width<<','<<p/width<<" originalOwner="<<original.color[p*4]
                    <<" mixedCovered="<<m<<" coherentCovered="<<c0<<" originalDepth="<<original.depth[p]
                    <<" mixedDepth="<<mixed.depth[p]<<" coherentDepth="<<coherent.depth[p]
                    <<" copiedClipFixtureOnly=1 productionAccepted=0"<<std::endl;
            }
        }
        std::cout<<"WaterSharedEdgeCoverage permutation="<<permutation<<" originalPassFullBitExact=1 mixedLost="<<lost
            <<" mixedAdded="<<added<<" mixedLostRestored="<<restored<<" coherentGlobalLost="<<coherentLost
            <<" outerBoundaryMovementNotClassified=1 noGLAdmission=1 noWaterVSPSReplay=1 productionAccepted=0"<<std::endl;
        const auto repeat=render(device.Get(),pipelines,fixture,2);
        require(bits(mixed.color,repeat.color) && bits(mixed.depth,repeat.depth) && mixed.emitted.size()==repeat.emitted.size() &&
            std::memcmp(mixed.emitted.data(),repeat.emitted.data(),mixed.emitted.size()*sizeof(NativeWaterVertexOutput))==0,
            "repeated mixed raster and telemetry remain bit-identical after owner reuse");
        const auto restoredOriginal=render(device.Get(),pipelines,fixture,0);
        require(bits(original.color,restoredOriginal.color) && bits(original.depth,restoredOriginal.depth),
            "no-GS original restored exactly after coherent and mixed private controls");
    }
    for(unsigned permutation=0;permutation<2;++permutation) {
        Fixture eligibleFixture(device.Get(),queue.Get(),permutation,true);
        const auto eligibleOriginal=render(device.Get(),pipelines,eligibleFixture,0);
        const auto eligibleMixed=render(device.Get(),pipelines,eligibleFixture,2);
        inspect(eligibleMixed,eligibleFixture,2,permutation);
        const auto eligibleComponent=render(device.Get(),pipelines,eligibleFixture,4);
        inspect(eligibleComponent,eligibleFixture,4,permutation);
        require(bits(eligibleMixed.color,eligibleComponent.color) && bits(eligibleMixed.depth,eligibleComponent.depth) &&
            std::memcmp(eligibleMixed.emitted.data(),eligibleComponent.emitted.data(),6*sizeof(NativeWaterVertexOutput))==0,
            "eligible component matches existing gate full RGBA/D32 and non-vacuous GPU compensated corners");
        const auto restored=render(device.Get(),pipelines,eligibleFixture,0);
        require(bits(eligibleOriginal.color,restored.color) && bits(eligibleOriginal.depth,restored.depth),
            "eligible control does not contaminate restored original");
        std::uint64_t lost=0,added=0,ownerChanged=0,depthChanged=0;
        for(std::size_t p=0;p<eligibleOriginal.depth.size();++p) {
            const bool before=eligibleOriginal.color[p*4+3]>0,after=eligibleComponent.color[p*4+3]>0;
            lost+=before && !after; added+=!before && after;
            ownerChanged+=before && after && eligibleOriginal.color[p*4]!=eligibleComponent.color[p*4];
            depthChanged+=std::memcmp(&eligibleOriginal.depth[p],&eligibleComponent.depth[p],sizeof(float))!=0;
        }
        std::cout<<"WaterComponentGpuEligibility permutation="<<permutation
            <<" modifiedSyntheticOutsideCorner=1 allSixGpuCornersChanged=1 gateFullRGBAAndD32Exact=1"
            <<" originalCoverageLost="<<lost<<" originalCoverageAdded="<<added
            <<" coveredCanonicalOwnerChanged="<<ownerChanged<<" originalDepthBitsChanged="<<depthChanged
            <<" notGlobalDisable=1 originalRestoredExact=1 coveragePreservationNotCertified=1 productionAccepted=0"<<std::endl;
        arithmeticObservation(eligibleOriginal,eligibleMixed,eligibleMixed,eligibleFixture,2,permutation);
        for(unsigned stage=5;stage<9;++stage) {
            const auto arithmetic=render(device.Get(),pipelines,eligibleFixture,stage);
            arithmeticObservation(eligibleOriginal,eligibleMixed,arithmetic,eligibleFixture,stage,permutation);
            const auto repeat=render(device.Get(),pipelines,eligibleFixture,stage);
            require(bits(arithmetic.color,repeat.color) && bits(arithmetic.depth,repeat.depth) &&
                std::memcmp(arithmetic.emitted.data(),repeat.emitted.data(),6*sizeof(NativeWaterVertexOutput))==0,
                "arithmetic raster and GPU corner observations repeat exactly after retirement");
        }
        const auto arithmeticRestore=render(device.Get(),pipelines,eligibleFixture,0);
        require(bits(eligibleOriginal.color,arithmeticRestore.color) && bits(eligibleOriginal.depth,arithmeticRestore.depth),
            "no-GS original restores after all arithmetic controls");
    }
    unsigned errors=0;
    if(info) for(UINT64 i=0;i<info->GetNumStoredMessagesAllowedByRetrievalFilter();++i) {
        SIZE_T size=0; info->GetMessage(i,nullptr,&size); std::vector<unsigned char> bytes(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        require(SUCCEEDED(info->GetMessage(i,message,&size)),"read D3D12 validation message");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION) {
            ++errors; std::cerr<<message->pDescription<<std::endl;
        }
    }
    require(errors==0,"zero D3D12 validation errors");
    std::cout<<"WaterSharedEdgeDebug enabled="<<debugEnabled<<" errors="<<errors<<std::endl;
    std::cout<<"[PASS] Shared-edge/component and arithmetic decomposition controls: observed GPU corners, whole coverage/owner/depth, two index orders and exact retired repeats; no water-color parity or production fix certified"<<std::endl;
}
