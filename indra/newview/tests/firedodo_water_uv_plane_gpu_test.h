// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_cloud_readback.h"

// Opt-in to the independent literal replay, not a production implementation.
// Original retained VS/root/raster are used. A pass-through GS exports primitive
// data, a PS computes another perspective quotient, and neither changes raster
// position nor writes depth. Full-image controls are mandatory before UV claims.
namespace firedodo_uv_plane_test {
using namespace firedodo_literal_test;
using namespace firedodo_native;
static_assert(width==2341 && height==1852,"bounded frame10073 isolated extent");
using Quad=std::array<Packet,4>;
static std::array<std::array<Quad,4>,4> observed{}; // case, stage, quad corner
static std::array<std::array<Packet,4>,4> selected{};
static std::array<std::array<std::array<std::array<float,4>,2>,2>,4> modelDetails{};
static unsigned completeCases=0;
static const char* interfaceSource=R"HLSL(
cbuffer Mode:register(b0){uint mode;uint setup;}
struct Out {float4 position:SV_Position;float4 p0:TEXCOORD0;float2 p1:TEXCOORD1;
noperspective float4 n0:TEXCOORD2;noperspective float4 n1:TEXCOORD3;noperspective float3 basis:TEXCOORD4;};
struct Flat {float4 position:SV_Position;float4 p0:TEXCOORD0;float2 p1:TEXCOORD1;
noperspective float4 n0:TEXCOORD2;noperspective float4 n1:TEXCOORD3;noperspective float3 basis:TEXCOORD4;
nointerpolation float4 c0:TEXCOORD5;nointerpolation float4 c1:TEXCOORD6;nointerpolation float4 c2:TEXCOORD7;
nointerpolation float4 a0:TEXCOORD8;nointerpolation float4 a1:TEXCOORD9;nointerpolation float4 a2:TEXCOORD10;
nointerpolation float2 b0:TEXCOORD11;nointerpolation float2 b1:TEXCOORD12;nointerpolation float2 b2:TEXCOORD13;
nointerpolation uint eligible:TEXCOORD14;
noperspective float4 modelHead:TEXCOORD15;noperspective float3 modelTail:TEXCOORD16;};
float2 windowPoint(float4 clip);
float2 nativeWindowPoint(float4 clip){
    precise float2 ndc=float2(clip.x,-clip.y)/clip.w;
    precise float2 product=ndc*float2(1170.5,926);precise float2 window=product+float2(1170.5,926);
    precise float2 snapped=round(window*256)/256;return float2(snapped.x,1852-snapped.y);
}
bool inside(float4 p){return all(isfinite(p)) && p.w>0 && all(abs(p.xy)<=p.w) && p.z>=0 && p.z<=p.w;}
[maxvertexcount(3)] void gs(triangle Out i[3],inout TriangleStream<Flat> stream){
    uint eligible=inside(i[0].position) && inside(i[1].position) && inside(i[2].position);
    for(uint k=0;k<3;++k){Flat o;
        o.position=i[k].position;o.p0=i[k].p0;o.p1=i[k].p1;o.n0=i[k].n0;o.n1=i[k].n1;o.basis=i[k].basis;
        o.c0=i[0].position;o.c1=i[1].position;o.c2=i[2].position;
        o.a0=i[0].p0;o.a1=i[1].p0;o.a2=i[2].p0;o.b0=i[0].p1;o.b1=i[1].p1;o.b2=i[2].p1;
        o.eligible=eligible;o.modelHead=0;o.modelTail=0;
#ifdef UV_COMPACT
        if(eligible){float2 x0=windowPoint(i[0].position),x1=windowPoint(i[1].position),x2=windowPoint(i[2].position);
            float2 e0=x0-x2,e1=x1-x2;float area=e0.x*e1.y-e0.y*e1.x;
            if(isfinite(area) && abs(area)>1e-10){float2 query=nativeWindowPoint(i[k].position)-x2;
                float l0=(query.x*e1.y-query.y*e1.x)/area,l1=(e0.x*query.y-e0.y*query.x)/area,l2=1-l0-l1;
                float q0=l0/i[0].position.w,q1=l1/i[1].position.w,q2=l2/i[2].position.w;
                o.modelHead=q0*i[0].p0+q1*i[1].p0+q2*i[2].p0;
                o.modelTail=float3(q0*i[0].p1+q1*i[1].p1+q2*i[2].p1,q0+q1+q2);
            }else o.eligible=0;
        }
#endif
        stream.Append(o);
    } stream.RestartStrip();
}
float2 windowPoint(float4 clip){
    precise float2 ndc=clip.xy/clip.w;
    precise float2 product=ndc*float2(1170.5,926);
    precise float2 window=product+float2(1170.5,926);
    precise float2 snapped=round(window*256)/256;
    return snapped;
}
)HLSL";
static const char* pixelSource=R"HLSL(
float4 ps(Flat v):SV_Target {
    // Return the untouched hardware raster packet, not the model, for the
    // whole-image coverage control. No SV_Depth output exists in this shader.
    if(mode==4)return v.position;
    if(mode==5)return float4(windowPoint(v.c0),windowPoint(v.c2));
    float4 head=v.p0;float2 tail=v.p1;float q=v.n1.z;
    float4 numerator=v.n0;float2 last=v.n1.xy;
#ifdef UV_COMPACT
    if(v.eligible && v.modelTail.z>0){head=v.modelHead/v.modelTail.z;tail=v.modelTail.xy/v.modelTail.z;
        q=v.modelTail.z;numerator=v.modelHead;last=v.modelTail.xy;}
    if(mode<5){if(mode==0)return head;if(mode==1)return float4(tail,q,1/v.position.w);
        if(mode==2)return numerator;return float4(last,0,0);}
#endif
    if(v.eligible){
        scalar2 x0=scalar2(windowPoint(v.c0)),x1=scalar2(windowPoint(v.c1)),x2=scalar2(windowPoint(v.c2));
        scalar2 p=scalar2(float2(v.position.x,1852-v.position.y))-x2;
        scalar2 e0=x0-x2,e1=x1-x2;
        scalar area=e0.x*e1.y-e0.y*e1.x;
        if(abs(area)>1e-10){
            scalar l0=(p.x*e1.y-p.y*e1.x)/area;
            scalar l1=(e0.x*p.y-e0.y*p.x)/area;
            scalar l2=1-l0-l1;
            scalar q0=l0/scalar(v.c0.w),q1=l1/scalar(v.c1.w),q2=l2/scalar(v.c2.w);
            scalar sum=q0+q1+q2;
            if(mode==6)return float4(float(area),float(l0),float(l1),float(sum));
            if(sum>0){
                scalar4 a=q0*scalar4(v.a0)+q1*scalar4(v.a1)+q2*scalar4(v.a2);
                scalar2 b=q0*scalar2(v.b0)+q1*scalar2(v.b1)+q2*scalar2(v.b2);
                head=float4(a/sum);tail=float2(b/sum);q=float(sum);numerator=float4(a);last=float2(b);
            }
        }
    }
    if(mode==0)return head;
    if(mode==1)return float4(tail,q,1/v.position.w);
    if(mode==2)return numerator;
    return float4(last,0,0);
}
)HLSL";
static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* r,
    D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after){
    D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};list->ResourceBarrier(1,&b);
}
static Com<ID3DBlob> compile(const std::string& source,const char* entry,const char* profile){
    Com<ID3DBlob> blob,error;const HRESULT hr=D3DCompile(source.data(),source.size(),nullptr,nullptr,nullptr,
        entry,profile,D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_WARNINGS_ARE_ERRORS,0,&blob,&error);
    if(FAILED(hr) && error)std::cerr<<static_cast<const char*>(error->GetBufferPointer());
    require(SUCCEEDED(hr),"UV-plane independent stage compilation");return blob;
}
static void run(ID3D12Device* device,ID3D12CommandQueue* queue,const D3D12_GRAPHICS_PIPELINE_STATE_DESC& original){
    D3D12_FEATURE_DATA_D3D12_OPTIONS options{};
    require(SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS,&options,sizeof(options))) &&
        options.DoublePrecisionFloatShaderOps,"UV-plane double shader feature is available, not skipped agreement");
    const auto gs=compile(interfaceSource,"gs","gs_5_0");
#ifdef FIREDODO_WATER_UV_COMPACT_CONTROL_TEST
    const auto compactGs=compile(std::string("#define UV_COMPACT\n")+interfaceSource,"gs","gs_5_0");
    const std::string floatPrefix="#define UV_COMPACT\n";
#else
    const std::string floatPrefix;
#endif
    const auto psFloat=compile(std::string("#define scalar float\n#define scalar2 float2\n#define scalar4 float4\n")+
        floatPrefix+interfaceSource+pixelSource,"ps","ps_5_0");
    const auto psDouble=compile(std::string("#define scalar double\n#define scalar2 double2\n#define scalar4 double4\n")+
        interfaceSource+pixelSource,"ps","ps_5_0");
    auto state=original;state.DepthStencilState.DepthEnable=TRUE;
    state.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
    state.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;state.DSVFormat=DXGI_FORMAT_D32_FLOAT;
    std::array<Com<ID3D12PipelineState>,4> pipeline;
    for(unsigned stage=0;stage<4;++stage){
        if(stage)state.GS={gs->GetBufferPointer(),gs->GetBufferSize()};
        if(stage>=2){auto* p=stage==2?psFloat.Get():psDouble.Get();state.PS={p->GetBufferPointer(),p->GetBufferSize()};}
#ifdef FIREDODO_WATER_UV_COMPACT_CONTROL_TEST
        if(stage==2)state.GS={compactGs->GetBufferPointer(),compactGs->GetBufferSize()};
#endif
        require(SUCCEEDED(device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline[stage]))),"UV-plane PSO");
    }
    // The original VS bytecode is retained in all four pipelines; SO observes
    // all original clip bits after the new GS, not just its source text.
    auto soState=state;soState.PS={};soState.NumRenderTargets=0;soState.RTVFormats[0]=DXGI_FORMAT_UNKNOWN;
#ifdef FIREDODO_WATER_UV_COMPACT_CONTROL_TEST
    soState.GS={compactGs->GetBufferPointer(),compactGs->GetBufferSize()};
#endif
    soState.DepthStencilState.DepthEnable=FALSE;soState.DSVFormat=DXGI_FORMAT_UNKNOWN;
    const D3D12_SO_DECLARATION_ENTRY entries[]={{0,"SV_Position",0,0,4,0},{0,"TEXCOORD",2,0,4,0},
        {0,"TEXCOORD",3,0,4,0},{0,"TEXCOORD",4,0,1,0}};
    const UINT stride=sizeof(NativeWaterVertexOutput);
    soState.StreamOutput={entries,4,&stride,1,D3D12_SO_NO_RASTERIZED_STREAM};Com<ID3D12PipelineState> so;
    require(SUCCEEDED(device->CreateGraphicsPipelineState(&soState,IID_PPV_ARGS(&so))),"UV-plane retained-VS GS SO");
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC tex{};tex.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;tex.Width=width;tex.Height=height;
    tex.DepthOrArraySize=tex.MipLevels=1;tex.SampleDesc.Count=1;tex.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
    tex.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;Com<ID3D12Resource> color,depth;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&tex,
        D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&color))),"UV-plane color target");
    tex.Format=DXGI_FORMAT_R32_TYPELESS;tex.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&tex,
        D3D12_RESOURCE_STATE_DEPTH_WRITE,nullptr,IID_PPV_ARGS(&depth))),"UV-plane actual D32 target");
    Com<ID3D12DescriptorHeap> rtvHeap,dsvHeap;D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.NumDescriptors=1;
    hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtvHeap))),"UV-plane RTV heap");
    hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&dsvHeap))),"UV-plane DSV heap");
    const auto rtv=rtvHeap->GetCPUDescriptorHandleForHeapStart(),dsv=dsvHeap->GetCPUDescriptorHandleForHeapStart();
    device->CreateRenderTargetView(color.Get(),nullptr,rtv);D3D12_DEPTH_STENCIL_VIEW_DESC dd{};
    dd.Format=DXGI_FORMAT_D32_FLOAT;dd.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
    device->CreateDepthStencilView(depth.Get(),&dd,dsv);
    heap.Type=D3D12_HEAP_TYPE_UPLOAD;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    buffer.Width=sizeof(Vertex)*3;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;
    buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;Com<ID3D12Resource> upload;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,
        D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&upload))),"UV-plane vertex upload");
    const D3D12_VERTEX_BUFFER_VIEW vb={upload->GetGPUVirtualAddress(),UINT(sizeof(Vertex)*3),sizeof(Vertex)};
    CloudCommandContext commands;require(SUCCEEDED(commands.create(device,queue)),"UV-plane fence owner");
    const D3D12_VIEWPORT viewport={0,0,float(width),float(height),0,1};
    const D3D12_RECT full={0,0,LONG(width),LONG(height)};
    const unsigned quadX=capturedPixelX&~1u,quadY=capturedPixelY&~1u;
    for(unsigned c=0;c<7;++c){
        require(commands.ready()==S_OK,"UV-plane upload only after retirement");
        auto data=vertices(fixtures[0],c<4?c:1,true);
        if(c==4)data[0].clip[0]=2*data[0].clip[3]; // genuinely clipped -> pass-through
        if(c==5)for(auto& v:data)v.clip=data[0].clip; // zero area -> no raster agreement
        if(c==6){ // non-thin, perspective control: no captured UV/point coefficient binding
            const std::array<std::array<float,4>,3> clip{{{{-1.8f,-1.8f,1,2}},{{2.85f,-2.7f,1.5f,3}},{{3.6f,3.8f,2,4}}}};
            for(unsigned v=0;v<3;++v){data[v].clip=clip[v];data[v].sourceW=clip[v][3];}
        }
        void* mapped=nullptr;const D3D12_RANGE empty={0,0};
        require(SUCCEEDED(upload->Map(0,&empty,&mapped)),"UV-plane map");
        std::memcpy(mapped,data.data(),sizeof(data));upload->Unmap(0,nullptr);
        NativeWaterVertexOutputBuffer emitted;require(SUCCEEDED(emitted.create(device,3)),"UV-plane SO buffer");
        require(SUCCEEDED(commands.begin(so.Get())),"UV-plane SO begin");auto* list=commands.list();
        list->SetGraphicsRootSignature(original.pRootSignature);list->SetGraphicsRoot32BitConstant(0,0,0);
        list->SetGraphicsRoot32BitConstant(0,0,1);list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->IASetVertexBuffers(0,1,&vb);list->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
        emitted.begin(list);list->DrawInstanced(3,1,0,0);emitted.end(list);
        require(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"UV-plane SO retired");
        std::vector<NativeWaterVertexOutput> corners;
        require(SUCCEEDED(emitted.copy(corners)) && corners.size()==3,"UV-plane SO ordered corners");
        for(unsigned v=0;v<3;++v)require(std::memcmp(corners[v].clip.data(),data[v].clip.data(),16)==0,
            "UV-plane every original clip bit preserved after GS");
        if(c<4)for(unsigned v=0;v<3;++v)require(std::memcmp(&corners[v],nativePayload[0][c][v].data(),sizeof(corners[v]))==0,
            "UV-plane complete retained VS thirteen-float SO packet unchanged after GS");
        CloudReadback baselineColor,baselineDepth,baselineUv;
        std::array<Packet,5> originalPackets{};
        for(unsigned stage=0;stage<4;++stage){
            CloudReadback fullColor,fullDepth,fullUv;WaterSparseReadback sparse,diagnostics;
            require(SUCCEEDED(fullColor.create(device,color.Get(),width,height)) &&
                SUCCEEDED(fullDepth.create(device,depth.Get(),width,height)) && SUCCEEDED(fullUv.create(device,color.Get(),width,height)) &&
                SUCCEEDED(sparse.create(device,5)),"UV-plane fresh readbacks");
            require(SUCCEEDED(commands.begin(pipeline[stage].Get())),"UV-plane stage begin");list=commands.list();
            list->SetGraphicsRootSignature(original.pRootSignature);list->SetGraphicsRoot32BitConstant(0,0,1);
            list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);list->IASetVertexBuffers(0,1,&vb);
            list->RSSetViewports(1,&viewport);list->RSSetScissorRects(1,&full);list->OMSetRenderTargets(1,&rtv,FALSE,&dsv);
            const float clear[4]={0,0,0,0};
            // First compare hardware position/coverage over the complete frame.
            list->SetGraphicsRoot32BitConstant(0,4,0);list->ClearRenderTargetView(rtv,clear,0,nullptr);
            list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);list->DrawInstanced(3,1,0,0);
            transition(list,color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
            require(SUCCEEDED(fullColor.record(list,color.Get())),"UV-plane complete raster packet copy");
            transition(list,color.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
            // Then run the actual UV-correction branch over the full frame.
            // Depth from a branch that merely returned position is NOT enough.
            list->SetGraphicsRoot32BitConstant(0,0,0);list->ClearRenderTargetView(rtv,clear,0,nullptr);
            list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);list->DrawInstanced(3,1,0,0);
            transition(list,color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
            transition(list,depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
            require(SUCCEEDED(fullUv.record(list,color.Get())) && SUCCEEDED(fullDepth.record(list,depth.Get())),"UV-plane actual correction full UV and D32 copies");
            transition(list,color.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
            transition(list,depth.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_DEPTH_WRITE);
            // Selected single-pixel control and full aligned quad in one draw.
            const D3D12_RECT quad={LONG(quadX),LONG(height-quadY-2),LONG(quadX+2),LONG(height-quadY)};
            for(unsigned plane=0;plane<5;++plane){
                list->RSSetScissorRects(1,&quad);list->SetGraphicsRoot32BitConstant(0,plane,0);
                list->ClearRenderTargetView(rtv,clear,0,nullptr);list->DrawInstanced(3,1,0,0);
                transition(list,color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
                for(unsigned point=0;point<4;++point)require(SUCCEEDED(sparse.record(list,color.Get(),point,plane,
                    quadX+point%2,quadY+point/2)),"UV-plane quad readback");
                transition(list,color.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
                const D3D12_RECT pixel={LONG(capturedPixelX),LONG(height-capturedPixelY-1),LONG(capturedPixelX+1),LONG(height-capturedPixelY)};
                list->RSSetScissorRects(1,&pixel);list->ClearRenderTargetView(rtv,clear,0,nullptr);list->DrawInstanced(3,1,0,0);
                transition(list,color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
                require(SUCCEEDED(sparse.record(list,color.Get(),4,plane,capturedPixelX,capturedPixelY)),"UV-plane selected readback");
                transition(list,color.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
            }
            if(c<4 && stage>=2){
                require(SUCCEEDED(diagnostics.create(device,1)),"UV-plane diagnostic packet owner");
                for(unsigned plane=0;plane<2;++plane){
                    list->SetGraphicsRoot32BitConstant(0,5+plane,0);list->ClearRenderTargetView(rtv,clear,0,nullptr);
                    list->DrawInstanced(3,1,0,0);
                    transition(list,color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
                    require(SUCCEEDED(diagnostics.record(list,color.Get(),0,plane,capturedPixelX,capturedPixelY)),"UV-plane independent model diagnostics");
                    transition(list,color.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
                }
            }
            require(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"UV-plane all resources retired before reads or releases");
            bool colorExact=true,depthExact=true;
            if(stage){require(SUCCEEDED(fullColor.comparePixelBits(baselineColor,true,colorExact)) && colorExact &&
                SUCCEEDED(fullDepth.comparePixelBits(baselineDepth,true,depthExact)) && depthExact,
                "UV-plane entire raster packet and D32 pixel bytes unchanged");}
            if(stage==1 || c==4 || c==5){if(stage){bool uvExact=false;
                require(SUCCEEDED(fullUv.comparePixelBits(baselineUv,true,uvExact)) && uvExact,"UV-plane full UV negative/fallback pixel bits exact");}}
            if(!stage){CloudReadbackStats stats{};require(SUCCEEDED(fullColor.inspect(stats)) && stats.finite &&
                ((c==5 && stats.nonzeroPixels==0) || (c!=5 && stats.nonzeroPixels>0)),"UV-plane complete coverage nonvacuity control");
                baselineColor=std::move(fullColor);baselineDepth=std::move(fullDepth);baselineUv=std::move(fullUv);}
            std::array<Packet,5> packets{};
            for(unsigned point=0;point<5;++point)for(unsigned plane=0;plane<5;++plane)
                require(SUCCEEDED(sparse.copy(point,plane,packets[point][plane])),"UV-plane retired packets");
            if(!stage)originalPackets=packets;
            else if(stage==1 || c==4 || c==5)require(std::memcmp(packets.data(),originalPackets.data(),sizeof(packets))==0,
                "UV-plane negative and clipped/empty fallback all packet bits exact");
            for(unsigned point=0;point<4;++point){
                require(std::memcmp(packets[point][4].data(),originalPackets[point][4].data(),16)==0,"UV-plane quad raster packet exact");
                if(packets[point][4][3]==0)require(packets[point]==Packet{},"UV-plane cleared neighbor is not agreement");
            }
            const unsigned selectedCorner=(capturedPixelX-quadX)+2*(capturedPixelY-quadY);
            require(packets[4]==packets[selectedCorner],"UV-plane full-quad versus selected scissor packet exact");
            if(c<4){std::copy_n(packets.begin(),4,observed[c][stage].begin());selected[c][stage]=packets[4];}
            if(c<4 && stage>=2)for(unsigned plane=0;plane<2;++plane)
                require(SUCCEEDED(diagnostics.copy(0,plane,modelDetails[c][stage-2][plane])),"UV-plane retired model diagnostics");
            std::cout<<"UvPlane10073Invariant case="<<c<<" stage="<<stage<<" fullRasterBitsExact="<<colorExact
                <<" fullD32BitsExact="<<depthExact<<" pixels="<<UINT64(width)*height
                <<" SOClipBitsExact=1 negativeOrFallback="<<(stage==1 || c==4 || c==5)
                <<" fullNegativeOrFallbackUVBitsExact="<<(stage==1 || c==4 || c==5)
                <<" actualUVBranchDepthCopied=1 cachedVSRootRetained=1 PSWritesDepth=0 positionEdited=0 perPixelCoefficientsBound=0 productionAccepted=0\n";
        }
        ++completeCases;
    }
}
static std::array<float,6> uv(const Packet& p){return {{p[0][0],p[0][1],p[0][2],p[0][3],p[1][0],p[1][1]}};}
static void verify(const Results& gl,const Results& native){
    require(completeCases==7,"UV-plane all seven independent controls complete");
    unsigned covered=0,uncovered=0;
    for(unsigned c=0;c<4;++c){
        require(selected[c][0]==native[0][c] && selected[c][1]==native[0][c],"UV-plane retained literal original packets exact");
        for(unsigned point=0;point<4;++point){
            const auto& original=observed[c][0][point];const auto& fresh=observed[c][2][point];
            require(original==nativeDetails[0][c].quad[point],"UV-plane unchanged full quad original packets");
            if(original[4][3]==0){++uncovered;continue;}
            ++covered;require(glDetails[0][c].quad[point][4][3]>0,"UV-plane covered neighbor has admitted private GL counterpart");
            const auto target=uv(glDetails[0][c].quad[point]),corrected=uv(fresh);double error=0;
            for(unsigned k=0;k<6;++k)error=std::max(error,std::abs(double(target[k])-corrected[k]));
            std::cout<<"UvPlane10073Neighbor combination="<<c<<" corner="<<point<<" sixUVError="<<error
                <<" privateGLCounterpartCovered=1 originalRasterBitsExact=1 originalNeighborColorUnobserved=1 productionAccepted=0\n";
            require(error<.0001,"UV-plane float model also satisfies covered aligned quad neighbor bound");
        }
        for(unsigned stage=2;stage<4;++stage){
            const auto target=uv(gl[0][c]),base=uv(selected[c][0]),fresh=uv(selected[c][stage]);double before=0,after=0;
            for(unsigned k=0;k<6;++k){require(std::isfinite(fresh[k]),"UV-plane finite corrected coordinate");
                before=std::max(before,std::abs(double(base[k])-target[k]));after=std::max(after,std::abs(double(fresh[k])-target[k]));}
            const bool numericallyAccepted=before>.02 && after<.0001;
            std::cout<<"UvPlane10073Result combination="<<c<<" arithmetic="<<(stage==2?"float":"double")
                <<" originalSixUVError="<<before<<" correctedSixUVError="<<after<<" correctedUV=";
            for(unsigned k=0;k<6;++k)std::cout<<(k?",":"")<<fresh[k];
            std::cout<<" originalHardwareReciprocal="<<selected[c][0][1][3]<<" correctedHardwareReciprocal="<<selected[c][stage][1][3]
                <<" quotientDenominator="<<selected[c][stage][1][2]<<" numericalModelAccepted="<<numericallyAccepted
                <<" fullRasterAndD32Exact=1 originalSceneRGBUnproven=1 productionAccepted=0\n";
            for(unsigned plane=0;plane<2;++plane){std::cout<<"UvPlane10073Model combination="<<c<<" arithmetic="<<(stage==2?"float":"double")<<" plane="<<plane<<" value=";
                for(unsigned k=0;k<4;++k)std::cout<<(k?",":"")<<modelDetails[c][stage-2][plane][k];std::cout<<'\n';}
            require(selected[c][stage][1][3]==selected[c][0][1][3],"UV-plane original hardware reciprocal never replaced by model quotient");
            if(stage==2)require(numericallyAccepted,"UV-plane fixed float model reduces UV error without moving raster depth or coverage");
        }
    }
    require(covered==8 && uncovered==8,"UV-plane all eight covered neighbors checked, eight cleared neighbors not credited");
    std::cout<<"PASS UvPlane10073 cases=7 variants=4 fullImageInvariantComparisons=21 pixelsPerImage="<<UINT64(width)*height
        <<" coveredNeighbors="<<covered<<" uncoveredNeighbors="<<uncovered
        <<" negativeAndFallbackExact=1 floatModelAdmittedOnly=1 doubleModelNotCredited=1 clippedOrEmptyNotCredited=1 testOnly=1 productionAccepted=0 parityCertified=0\n";
}
}
