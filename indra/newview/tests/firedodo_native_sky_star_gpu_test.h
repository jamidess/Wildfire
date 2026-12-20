// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_sky_star.h"
#include "../firedodo_native_sky_star_replay.h"
#include "../firedodo_native_sky_star_resources.h"
#include <array>
#include <fstream>

namespace firedodo_native_test
{
inline void makeSkyStarBloomOpaque(firedodo_native::SkyStarSample& sample)
{
    using namespace firedodo_native;
    require(sample.bloom.has_value(),"opaque star diagnostic bloom");
    auto& bloom=*sample.bloom;
    for(auto& mip:bloom.mips) {
        if(bloom.format==SkyTextureFormat::LinearRGBA32F) {
            for(std::size_t at=12;at<mip.bytes.size();at+=16) { const float one=1.f; std::memcpy(mip.bytes.data()+at,&one,4); }
        } else {
            for(std::size_t at=3;at<mip.bytes.size();at+=4) mip.bytes[at]=255;
        }
    }
    bloom.revision=skyTextureContentRevision(bloom);
}

inline void runSkyStarGpu(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using namespace firedodo_native;
    constexpr unsigned width=8,height=8,textureExtent=4;
    const char* shader=R"(
struct V { float3 p:POSITION; float2 uv:TEXCOORD0; float4 color:COLOR0; };
struct P { float4 p:SV_Position; float2 uv:TEXCOORD0; float4 color:COLOR0; precise float2 screenpos:TEXCOORD1; };
cbuffer Transform : register(b0) { row_major float4x4 clip; row_major float4x4 textureMatrix; };
cbuffer Parameters : register(b1) { float time; float customAlpha; float2 padding; };
Texture2D<float4> diffuseMap : register(t0); SamplerState diffuseSampler : register(s0);
P vs(V i) { P o; o.p=mul(clip,float4(i.p,1)); o.p.z=o.p.w;
    precise float t=time-1.25*floor(time/1.25); o.screenpos=i.p.xy*t;
    o.uv=mul(textureMatrix,float4(i.uv,0,1)).xy; o.color=i.color; return o; }
float4 ps(P i):SV_Target { float4 c=diffuseMap.Sample(diffuseSampler,i.uv); c.rgb*=i.color.rgb;
    float t=saturate(customAlpha/.9); float factor=t*t*(3-2*t);
    precise float phase=i.screenpos.x+i.screenpos.y;
    c.a=c.a*factor*32*abs(frac(phase)); return c; }
)";
    auto vs=compile(shader,"vs","vs_5_0"),ps=compile(shader,"ps","ps_5_0");

    D3D12_DESCRIPTOR_RANGE range={}; range.RangeType=D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    range.NumDescriptors=1; range.BaseShaderRegister=0;
    D3D12_ROOT_PARAMETER roots[3]={};
    roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    roots[0].Constants.Num32BitValues=32; roots[0].Constants.ShaderRegister=0;
    roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
    roots[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    roots[1].Constants.Num32BitValues=4; roots[1].Constants.ShaderRegister=1;
    roots[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
    roots[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    roots[2].DescriptorTable.NumDescriptorRanges=1; roots[2].DescriptorTable.pDescriptorRanges=&range;
    roots[2].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC sampler={}; sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_POINT;
    sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxLOD=D3D12_FLOAT32_MAX; sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC rootDesc={}; rootDesc.NumParameters=3; rootDesc.pParameters=roots;
    rootDesc.NumStaticSamplers=1; rootDesc.pStaticSamplers=&sampler;
    rootDesc.Flags=D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    Com<ID3DBlob> rootBlob,error; require(SUCCEEDED(D3D12SerializeRootSignature(&rootDesc,
        D3D_ROOT_SIGNATURE_VERSION_1,&rootBlob,&error)),"star root serialize");
    Com<ID3D12RootSignature> root; require(SUCCEEDED(device->CreateRootSignature(0,
        rootBlob->GetBufferPointer(),rootBlob->GetBufferSize(),IID_PPV_ARGS(&root))),"star root");
    const D3D12_INPUT_ELEMENT_DESC layout[]={
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(SkyVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(SkyVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(SkyVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pipelineDesc={}; pipelineDesc.pRootSignature=root.Get();
    pipelineDesc.VS={vs->GetBufferPointer(),vs->GetBufferSize()};
    pipelineDesc.PS={ps->GetBufferPointer(),ps->GetBufferSize()}; pipelineDesc.InputLayout={layout,3};
    pipelineDesc.SampleMask=UINT_MAX; pipelineDesc.SampleDesc.Count=1;
    pipelineDesc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
    pipelineDesc.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
    pipelineDesc.RasterizerState.DepthClipEnable=TRUE;
    pipelineDesc.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
    pipelineDesc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pipelineDesc.NumRenderTargets=1; pipelineDesc.RTVFormats[0]=DXGI_FORMAT_R32G32B32A32_FLOAT;
    Com<ID3D12PipelineState> pipeline;
    require(SUCCEEDED(device->CreateGraphicsPipelineState(&pipelineDesc,IID_PPV_ARGS(&pipeline))),"star PSO");

    const auto vertex=[](float x,float y,float u,float v) { SkyVertex out;
        out.position[0]=x; out.position[1]=y; out.uv[0]=u; out.uv[1]=v;
        out.color[0]=.5f; out.color[1]=.25f; out.color[2]=.75f; out.color[3]=1; return out; };
    const std::vector<SkyVertex> vertices={vertex(-1,1,0,0),vertex(1,1,1,0),vertex(-1,-1,0,1),
        vertex(-1,-1,0,1),vertex(1,1,1,0),vertex(1,-1,1,1)};
    SkyGeometry geometry; const SkyGeometryIdentity identity{73,5,7,11};
    require(geometry.capture(identity,SkyGeometryKind::Stars,vertices,{})==SkyGeometryResult::Ready,
        "star GPU geometry");
    SkyTextureSnapshot bloom; bloom.resource=13; bloom.revision=17; bloom.role=SkyTextureRole::StarBloom;
    bloom.format=SkyTextureFormat::LinearRGBA32F; bloom.filter=SkyTextureFilter::Point;
    SkyTextureMip mip; mip.width=mip.height=textureExtent; mip.bytes.resize(textureExtent*textureExtent*16);
    std::array<std::array<float,4>,textureExtent*textureExtent> source{};
    for(unsigned y=0;y<textureExtent;++y) for(unsigned x=0;x<textureExtent;++x) {
        auto& pixel=source[y*textureExtent+x]; pixel={.1f+.2f*x,.05f+.15f*y,.2f+.03f*(x+y),.25f+.04f*(x+2*y)};
        std::memcpy(mip.bytes.data()+(y*textureExtent+x)*16,pixel.data(),16);
    }
    bloom.mips.push_back(std::move(mip)); require(bloom.validate()==SkyTextureCheck::Ready,"star GPU texture");
    SkyStarState state; state.identity=identity; state.viewport={width,height}; state.sourceAlpha=.45f;
    state.customAlpha=.45f; state.time=2.75f; state.bloomResource=bloom.resource;
    state.bloomRevision=bloom.revision; state.mainView=state.shaderReady=state.bloomReady=true;
    SkyStarDrawInput input{state,&geometry,&bloom}; require(input.valid(),"star GPU complete input");

    SkyTextureUpload texture; require(SUCCEEDED(texture.create(device,bloom)),"star texture owner");
    D3D12_DESCRIPTOR_HEAP_DESC srvDesc={}; srvDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvDesc.NumDescriptors=1; srvDesc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    Com<ID3D12DescriptorHeap> srv; require(SUCCEEDED(device->CreateDescriptorHeap(&srvDesc,IID_PPV_ARGS(&srv))),"star SRV heap");
    device->CreateShaderResourceView(texture.texture.Get(),&texture.srv,srv->GetCPUDescriptorHandleForHeapStart());
    D3D12_HEAP_PROPERTIES uploadHeap={}; uploadHeap.Type=D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC bufferDesc={}; bufferDesc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    bufferDesc.Width=vertices.size()*sizeof(SkyVertex); bufferDesc.Height=bufferDesc.DepthOrArraySize=bufferDesc.MipLevels=1;
    bufferDesc.SampleDesc.Count=1; bufferDesc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    Com<ID3D12Resource> vertexBuffer; require(SUCCEEDED(device->CreateCommittedResource(&uploadHeap,D3D12_HEAP_FLAG_NONE,
        &bufferDesc,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&vertexBuffer))),"star vertex buffer");
    void* mapped=nullptr; D3D12_RANGE empty={0,0}; require(SUCCEEDED(vertexBuffer->Map(0,&empty,&mapped)),"star vertex map");
    std::memcpy(mapped,vertices.data(),static_cast<std::size_t>(bufferDesc.Width)); vertexBuffer->Unmap(0,nullptr);
    D3D12_HEAP_PROPERTIES defaultHeap={}; defaultHeap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC targetDesc={}; targetDesc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    targetDesc.Width=width; targetDesc.Height=height; targetDesc.DepthOrArraySize=targetDesc.MipLevels=1;
    targetDesc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT; targetDesc.SampleDesc.Count=1;
    targetDesc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    Com<ID3D12Resource> target; require(SUCCEEDED(device->CreateCommittedResource(&defaultHeap,D3D12_HEAP_FLAG_NONE,
        &targetDesc,D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&target))),"star target");
    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc={}; rtvDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; rtvDesc.NumDescriptors=1;
    Com<ID3D12DescriptorHeap> rtv; require(SUCCEEDED(device->CreateDescriptorHeap(&rtvDesc,IID_PPV_ARGS(&rtv))),"star RTV");
    const auto rtvHandle=rtv->GetCPUDescriptorHandleForHeapStart(); device->CreateRenderTargetView(target.Get(),nullptr,rtvHandle);
    Readback read; read.create(device,target.Get());

    const auto render=[&](float time) {
        Com<ID3D12CommandAllocator> allocator; Com<ID3D12GraphicsCommandList> list;
        require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))) &&
            SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),pipeline.Get(),IID_PPV_ARGS(&list))),
            "star commands");
        require(texture.record(list.Get()),"star texture upload recording");
        const float clear[4]={}; list->ClearRenderTargetView(rtvHandle,clear,0,nullptr); list->OMSetRenderTargets(1,&rtvHandle,FALSE,nullptr);
        list->SetGraphicsRootSignature(root.Get()); ID3D12DescriptorHeap* heaps[]={srv.Get()}; list->SetDescriptorHeaps(1,heaps);
        std::array<float,32> transforms{}; std::copy(state.clip.values.begin(),state.clip.values.end(),transforms.begin());
        std::copy(state.texture.values.begin(),state.texture.values.end(),transforms.begin()+16);
        const float parameters[4]={time,state.customAlpha,0,0};
        list->SetGraphicsRoot32BitConstants(0,32,transforms.data(),0);
        list->SetGraphicsRoot32BitConstants(1,4,parameters,0);
        list->SetGraphicsRootDescriptorTable(2,srv->GetGPUDescriptorHandleForHeapStart());
        D3D12_VIEWPORT viewport={0,0,static_cast<float>(width),static_cast<float>(height),0,1};
        D3D12_RECT scissor={0,0,static_cast<LONG>(width),static_cast<LONG>(height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        D3D12_VERTEX_BUFFER_VIEW vb={vertexBuffer->GetGPUVirtualAddress(),static_cast<UINT>(bufferDesc.Width),sizeof(SkyVertex)};
        list->IASetVertexBuffers(0,1,&vb); list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->DrawInstanced(static_cast<UINT>(vertices.size()),1,0,0);
        transition(list.Get(),target.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        read.copy(list.Get(),target.Get());
        transition(list.Get(),target.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        require(SUCCEEDED(list->Close()),"star command close");
        Com<ID3D12Fence> fence; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),"star fence");
        HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"star event");
        ID3D12CommandList* lists[]={list.Get()}; queue->ExecuteCommandLists(1,lists);
        require(SUCCEEDED(queue->Signal(fence.Get(),1)) && SUCCEEDED(fence->SetEventOnCompletion(1,event)) &&
            WaitForSingleObject(event,5000)==WAIT_OBJECT_0,"star retirement"); CloseHandle(event);
        std::vector<std::array<float,4>> result(width*height);
        for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) result[y*width+x]=read.pixel<std::array<float,4>>(x,y);
        return result;
    };
    const auto actual=render(state.time); unsigned mismatches=0;
    const float factor=skyStarSmoothstep(0,.9f,state.customAlpha);
    for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) {
        const float u=(x+.5f)/width,v=(y+.5f)/height;
        const auto& sample=source[std::min(textureExtent-1,unsigned(u*textureExtent))+
            textureExtent*std::min(textureExtent-1,unsigned(v*textureExtent))];
        const float px=2*u-1,py=1-2*v,t=state.time-1.25f*std::floor(state.time/1.25f);
        const float phase=(px+py)*t,twinkle=phase-std::floor(phase);
        const std::array<float,4> expected={sample[0]*.5f,sample[1]*.25f,sample[2]*.75f,sample[3]*factor*32*twinkle};
        for(unsigned channel=0;channel<4;++channel) mismatches+=std::abs(actual[y*width+x][channel]-expected[channel])>2e-5f;
    }
    require(!mismatches,"star D3D raster matches exact CPU oracle");
    const auto wrong=render(state.time+.31f); unsigned changed=0;
    for(std::size_t n=0;n<actual.size();++n) changed+=std::abs(actual[n][3]-wrong[n][3])>.01f;
    require(changed>width*height/2,"star time negative control detected");
    std::cout<<"[PASS] Native star GPU: effective bloom sampling, tint, far-depth vertex path, smoothstep and twinkle; time negative="
        <<changed<<std::endl;
}

// Executes the exact owned input captured at the deferred stars draw.  The
// replay is diagnostic input, so this constructs a fresh harness identity and
// never treats the capture's zero session epoch as runtime submission authority.
inline void runSkyStarReplay(ID3D12Device* device,ID3D12CommandQueue* queue,const char* path,
    std::vector<float>* capturedImage=nullptr,bool forceOpaqueBloom=false)
{
    using namespace firedodo_native;
    std::ifstream stream(path); SkyStarSample sample;
    require(stream && readSkyStarReplay(stream,sample),"validated same-draw star replay input");
    if(forceOpaqueBloom) makeSkyStarBloomOpaque(sample);

    constexpr unsigned viewWidth=1024,viewHeight=576,targetWidth=2*viewWidth;
    const SkyGeometryIdentity identity{sample.frame,1,1,sample.geometryRevision};
    SkyGeometry geometry;
    require(geometry.capture(identity,SkyGeometryKind::Stars,sample.geometry.vertices,{})==SkyGeometryResult::Ready,
        "captured star geometry owner");
    SkyStarState state; state.identity=identity; state.viewport={viewWidth,viewHeight};
    state.clip=SkyClipTransform::fromOpenGL(sample.clipGL);
    // Texture matrices do not use clip-space depth conversion; only transpose
    // the captured OpenGL column-major representation for HLSL mul(M,v).
    for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column)
        state.texture.values[row*4+column]=sample.textureGL[column*4+row];
    state.blendFactor=sample.blendFactor; state.sourceAlpha=sample.sourceAlpha;
    state.customAlpha=sample.customAlpha; state.time=sample.time;
    state.bloomResource=sample.bloom->resource; state.bloomRevision=sample.bloom->revision;
    state.mainView=sample.mainView; state.hdri=sample.hdri; state.reflection=sample.reflection;
    state.shaderReady=sample.shaderReady; state.bloomReady=true;
    SkyStarDrawInput input{state,&geometry,&*sample.bloom};
    require(input.valid(),"captured star draw input is coherent");

    SkyStarTexture texture;
    SkyStarGeometryBuffer vertices;
    require(SUCCEEDED(texture.prepare(device,*sample.bloom)) && texture.sampler(),
        "captured star persistent bloom owner");
    require(SUCCEEDED(vertices.prepare(device,geometry)) && vertices.vertices()==sample.geometry.vertices.size(),
        "captured star persistent geometry owner");
    SkyStarPipelineConfig pipelineConfig; pipelineConfig.layout=CloudTargetLayout::FloatDiagnostic;
    pipelineConfig.colorOnly=true; pipelineConfig.blend=false; pipelineConfig.depth=false;
    SkyStarGraphicsPipeline pipeline;
    const auto sampler=makeSkyStarStaticSampler(*texture.sampler());
    std::string pipelineDiagnostic;
    const HRESULT pipelineResult=pipeline.create(device,pipelineConfig,sampler,&pipelineDiagnostic);
    if(FAILED(pipelineResult)) std::cerr<<pipelineDiagnostic<<std::endl;
    require(SUCCEEDED(pipelineResult),"captured star reusable pipeline owner");

    D3D12_HEAP_PROPERTIES defaultHeap={}; defaultHeap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC targetDesc={}; targetDesc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    targetDesc.Width=targetWidth; targetDesc.Height=viewHeight; targetDesc.DepthOrArraySize=targetDesc.MipLevels=1;
    targetDesc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT; targetDesc.SampleDesc.Count=1;
    targetDesc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    Com<ID3D12Resource> target; require(SUCCEEDED(device->CreateCommittedResource(&defaultHeap,D3D12_HEAP_FLAG_NONE,
        &targetDesc,D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&target))),"captured star target");
    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc={}; rtvDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; rtvDesc.NumDescriptors=1;
    Com<ID3D12DescriptorHeap> rtv; require(SUCCEEDED(device->CreateDescriptorHeap(&rtvDesc,IID_PPV_ARGS(&rtv))),"captured star RTV");
    const auto rtvHandle=rtv->GetCPUDescriptorHandleForHeapStart(); device->CreateRenderTargetView(target.Get(),nullptr,rtvHandle);
    Readback read; read.create(device,target.Get());

    Com<ID3D12CommandAllocator> allocator; Com<ID3D12GraphicsCommandList> list;
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))) &&
        SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),pipeline.pipeline(),IID_PPV_ARGS(&list))),
        "captured star commands");
    Com<ID3D12Fence> fence; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),
        "captured star fence");
    require(SUCCEEDED(texture.reserve(fence.Get(),1)) && SUCCEEDED(vertices.reserve(fence.Get(),1)),
        "captured star resource reservation");
    const float clear[4]={}; list->ClearRenderTargetView(rtvHandle,clear,0,nullptr);
    list->OMSetRenderTargets(1,&rtvHandle,FALSE,nullptr); list->SetGraphicsRootSignature(pipeline.root());
    require(SUCCEEDED(texture.record(list.Get())) && SUCCEEDED(vertices.record(list.Get())),
        "captured star resource recording");
    std::array<float,32> transforms{}; std::copy(state.clip.values.begin(),state.clip.values.end(),transforms.begin());
    std::copy(state.texture.values.begin(),state.texture.values.end(),transforms.begin()+16);
    list->SetGraphicsRoot32BitConstants(SkyStarGraphicsPipeline::matrixRoot,32,transforms.data(),0);
    for(unsigned variant=0;variant<2;++variant) {
        const float parameters[4]={state.time+(variant?.31f:0.f),state.customAlpha,state.blendFactor,0};
        list->SetGraphicsRoot32BitConstants(SkyStarGraphicsPipeline::parameterRoot,4,parameters,0);
        D3D12_VIEWPORT viewport={static_cast<float>(variant*viewWidth),0,static_cast<float>(viewWidth),static_cast<float>(viewHeight),0,1};
        D3D12_RECT scissor={static_cast<LONG>(variant*viewWidth),0,static_cast<LONG>((variant+1)*viewWidth),static_cast<LONG>(viewHeight)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        require(SUCCEEDED(vertices.draw(list.Get())),"captured star owner draw");
    }
    transition(list.Get(),target.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
    read.copy(list.Get(),target.Get()); require(SUCCEEDED(list->Close()),"captured star command close");
    HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"captured star event");
    ID3D12CommandList* lists[]={list.Get()}; queue->ExecuteCommandLists(1,lists);
    require(SUCCEEDED(queue->Signal(fence.Get(),1)) && SUCCEEDED(fence->SetEventOnCompletion(1,event)) &&
        WaitForSingleObject(event,5000)==WAIT_OBJECT_0,"captured star retirement"); CloseHandle(event);
    require(SUCCEEDED(texture.retire()) && SUCCEEDED(vertices.retire()) && !texture.stagingHeld(),
        "captured star resource owner retirement");

    if(capturedImage) capturedImage->assign(std::size_t(viewWidth)*viewHeight*4,0.f);
    std::uint64_t hash=1469598103934665603ull; unsigned lit=0,changed=0;
    void* mapped=nullptr; require(SUCCEEDED(read.buffer->Map(0,nullptr,&mapped)),"captured star readback map");
    for(unsigned y=0;y<viewHeight;++y) {
        const auto* row=reinterpret_cast<const std::array<float,4>*>(static_cast<const std::uint8_t*>(mapped)+
            read.footprint.Offset+std::size_t(y)*read.footprint.Footprint.RowPitch);
        for(unsigned x=0;x<viewWidth;++x) {
            const auto& original=row[x]; const auto& control=row[x+viewWidth];
            if(capturedImage) std::memcpy(capturedImage->data()+(std::size_t(y)*viewWidth+x)*4,
                original.data(),sizeof(original));
            bool nonzero=false;
            for(unsigned channel=0;channel<4;++channel) {
                require(std::isfinite(original[channel]) && std::isfinite(control[channel]),"captured star output finite");
                nonzero|=std::abs(original[channel])>1e-7f;
                std::uint32_t bits=0; std::memcpy(&bits,&original[channel],sizeof(bits));
                for(unsigned shift=0;shift<32;shift+=8) { hash^=static_cast<std::uint8_t>(bits>>shift); hash*=1099511628211ull; }
            }
            lit+=nonzero; changed+=std::abs(original[3]-control[3])>1e-6f;
        }
    }
    read.buffer->Unmap(0,nullptr);
    require(lit>0,"captured star replay produces covered pixels");
    require(changed>0,"captured star replay time negative control detected");
    std::cout<<"[PASS] Captured native star D3D12 replay: frame="<<sample.frame
        <<" vertices="<<sample.geometry.vertices.size()<<" bloom="<<sample.bloom->mips[0].width<<'x'<<sample.bloom->mips[0].height
        <<" mips="<<sample.bloom->mips.size()<<" lit="<<lit<<" time-negative="<<changed
        <<" hash=0x"<<std::hex<<hash<<std::dec<<std::endl;
}
}
