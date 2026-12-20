// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_admission.h"
#include "firedodo_native_terrain_deferred_scene.h"
#include "firedodo_native_terrain_lighting.h"

#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <cmath>

namespace firedodo_native
{
// Non-owning view of one fully lit terrain generation and its exact depth.
// Both producers must describe the same immutable frame and extent.  The
// producer owners remain alive until every command-list consumer retires.
class TerrainLitSceneInput
{
    const TerrainLightingDiagnosticFrame* mLighting=nullptr;
    const TerrainDeferredSceneFrame* mDeferred=nullptr;
public:
    bool bind(const TerrainLightingDiagnosticFrame& lighting,
        const TerrainDeferredSceneFrame& deferred)
    {
        if(mLighting || mDeferred || !lighting.valid() || !deferred.valid() ||
           lighting.frame().number!=deferred.frame().number ||
           lighting.coverage()!=deferred.coverage() ||
           lighting.extent().width!=deferred.extent().width ||
           lighting.extent().height!=deferred.extent().height) return false;
        mLighting=&lighting; mDeferred=&deferred; return true;
    }
    bool valid() const
    {
        return mLighting && mDeferred && mLighting->valid() && mDeferred->valid() &&
            mLighting->frame().number==mDeferred->frame().number &&
            mLighting->coverage()==mDeferred->coverage() &&
            mLighting->extent().width==mDeferred->extent().width &&
            mLighting->extent().height==mDeferred->extent().height;
    }
    const Frame& frame() const { return mLighting->frame(); }
    Extent extent() const { return mLighting->extent(); }
    std::uint32_t coverage() const { return valid()?mLighting->coverage():0; }
    ID3D12Resource* color() const { return valid()?mLighting->color():nullptr; }
    ID3D12Resource* depth() const { return valid()?mDeferred->depth():nullptr; }
    // The immutable opaque G-buffer classification is also consumed by native
    // luminance. Forward alpha/water depth must not replace this generation.
    ID3D12Resource* normal() const { return valid()?mDeferred->resource(2):nullptr; }
    bool apply(AdmissionInput& admission) const
    {
        if(!valid() || admission.frame!=frame().number ||
           admission.config.render.width!=extent().width ||
           admission.config.render.height!=extent().height) return false;
        admission.supported|=coverage(); return true;
    }
};

// Frame-bound ordered set of independently owned lit geometry layers. The set
// owns no GPU resources; every producer must outlive recording and retirement.
// Admission coverage is the exact union of its layers.
class LitSceneLayerSet
{
    std::array<const TerrainLitSceneInput*,9> mLayers{};
    Frame mFrame;
    Extent mExtent;
    std::uint32_t mCoverage=0;
    unsigned mCount=0;
public:
    static constexpr unsigned capacity=9;
    bool add(const TerrainLitSceneInput& layer)
    {
        if(!layer.valid() || mCount>=capacity) return false;
        for(unsigned index=0;index<mCount;++index)
            if(mLayers[index]==&layer) return false;
        if(mCount && (layer.frame().number!=mFrame.number ||
           layer.extent().width!=mExtent.width || layer.extent().height!=mExtent.height))
            return false;
        if(!mCount) { mFrame=layer.frame(); mExtent=layer.extent(); }
        mLayers[mCount++]=&layer; mCoverage|=layer.coverage(); return true;
    }
    bool valid() const
    {
        if(!mCount || !mFrame.valid() || !mExtent.valid() || !mCoverage) return false;
        for(unsigned index=0;index<mCount;++index)
        {
            const auto* layer=mLayers[index];
            if(!layer || !layer->valid() || layer->frame().number!=mFrame.number ||
               layer->extent().width!=mExtent.width || layer->extent().height!=mExtent.height)
                return false;
        }
        return true;
    }
    unsigned count() const { return valid()?mCount:0; }
    const TerrainLitSceneInput* layer(unsigned index) const
        { return valid() && index<mCount?mLayers[index]:nullptr; }
    const Frame& frame() const { return mFrame; }
    Extent extent() const { return valid()?mExtent:Extent{}; }
    std::uint32_t coverage() const { return valid()?mCoverage:0; }
    bool apply(AdmissionInput& admission) const
    {
        if(!valid() || admission.frame!=mFrame.number ||
           admission.config.render.width!=mExtent.width ||
           admission.config.render.height!=mExtent.height) return false;
        admission.supported|=mCoverage; return true;
    }
};

// Copies one sparse lit geometry layer into native scene color and depth in a
// single fullscreen pass. Pixels whose exact Viewer depth is 1 are discarded,
// and LESS_EQUAL depth testing preserves any nearer geometry already composed.
// Source color enters/leaves COPY_SOURCE;
// source depth remains shader-readable; destination color/depth remain
// RENDER_TARGET/DEPTH_WRITE. No submission, resolve or presentation occurs.
class TerrainLitSceneComposer
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline;
    Com<ID3D12DescriptorHeap> mSrv,mRtv,mDsv;
    bool mRecorded=false;

    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER barrier={};
        barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
        list->ResourceBarrier(1,&barrier);
    }
    bool sameDevice(ID3D12Resource* resource) const
    {
        if(!resource || !mDevice) return false;
        Com<ID3D12Device> device; Com<IUnknown> identity;
        return SUCCEEDED(resource->GetDevice(IID_PPV_ARGS(&device))) &&
            SUCCEEDED(device.As(&identity)) && identity.Get()==mDevice.Get();
    }
public:
    TerrainLitSceneComposer()=default;
    TerrainLitSceneComposer(const TerrainLitSceneComposer&)=delete;
    TerrainLitSceneComposer& operator=(const TerrainLitSceneComposer&)=delete;
    TerrainLitSceneComposer(TerrainLitSceneComposer&&)=default;
    TerrainLitSceneComposer& operator=(TerrainLitSceneComposer&&)=default;

    HRESULT create(ID3D12Device* device)
    {
        if(!device) return E_INVALIDARG;
        if(mPipeline) return E_UNEXPECTED;
        Com<IUnknown> identity;
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&identity));
        if(FAILED(hr)) return hr;
        const char shader[]=R"(
Texture2D<float4> terrainColor : register(t0);
Texture2D<float> terrainDepth : register(t1);
struct V { float4 position:SV_Position; };
V vs(uint id:SV_VertexID) {
    float2 p=float2((id<<1)&2,id&2);
    V o; o.position=float4(p*float2(2,-2)+float2(-1,1),0,1); return o;
}
struct O { float4 color:SV_Target; float depth:SV_Depth; };
O ps(float4 position:SV_Position) {
    int2 pixel=int2(position.xy);
    float depth=terrainDepth.Load(int3(pixel,0));
    if(depth>=1) discard;
    O o; o.color=terrainColor.Load(int3(pixel,0)); o.depth=depth; return o;
}
)";
        Com<ID3DBlob> vertex,pixel,error,serialized;
        hr=D3DCompile(shader,sizeof(shader)-1,"native-terrain-compose",nullptr,nullptr,
            "vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error);
        if(FAILED(hr)) return hr;
        error.Reset();
        hr=D3DCompile(shader,sizeof(shader)-1,"native-terrain-compose",nullptr,nullptr,
            "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);
        if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,2,0,0,0};
        D3D12_ROOT_PARAMETER rootParameter={};
        rootParameter.ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        rootParameter.DescriptorTable={1,&range};
        rootParameter.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC rootDesc={1,&rootParameter,0,nullptr,
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        hr=D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) return hr;
        Com<ID3D12RootSignature> root;
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
            IID_PPV_ARGS(&root));
        if(FAILED(hr)) return hr;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline={};
        pipeline.pRootSignature=root.Get();
        pipeline.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
        pipeline.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        pipeline.SampleMask=UINT_MAX; pipeline.SampleDesc.Count=1;
        pipeline.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pipeline.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
        pipeline.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        pipeline.RasterizerState.DepthClipEnable=TRUE;
        pipeline.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        pipeline.DepthStencilState.DepthEnable=TRUE;
        pipeline.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
        pipeline.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
        pipeline.NumRenderTargets=1;
        pipeline.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;
        pipeline.DSVFormat=DXGI_FORMAT_D32_FLOAT;
        Com<ID3D12PipelineState> pipelineState;
        hr=device->CreateGraphicsPipelineState(&pipeline,IID_PPV_ARGS(&pipelineState));
        if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_HEAP_DESC heap={};
        heap.NumDescriptors=2; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        Com<ID3D12DescriptorHeap> srv;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&srv)); if(FAILED(hr)) return hr;
        heap.NumDescriptors=1; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        Com<ID3D12DescriptorHeap> rtv;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&rtv)); if(FAILED(hr)) return hr;
        heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        Com<ID3D12DescriptorHeap> dsv;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&dsv)); if(FAILED(hr)) return hr;
        mDevice=std::move(identity); mRoot=std::move(root); mPipeline=std::move(pipelineState);
        mSrv=std::move(srv); mRtv=std::move(rtv); mDsv=std::move(dsv); return S_OK;
    }

    HRESULT record(ID3D12GraphicsCommandList* list,const TerrainLitSceneInput& input,
        ID3D12Resource* destinationColor,ID3D12Resource* destinationDepth,
        unsigned width,unsigned height,const float* clearColor=nullptr)
    {
        if(!mPipeline || mRecorded) return E_UNEXPECTED;
        if(!list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !input.valid() ||
           !destinationColor || !destinationDepth || !width || !height ||
           input.extent().width!=width || input.extent().height!=height) return E_INVALIDARG;
        auto* sourceColor=input.color(); auto* sourceDepth=input.depth();
        if(!sameDevice(sourceColor) || !sameDevice(sourceDepth) ||
           !sameDevice(destinationColor) || !sameDevice(destinationDepth)) return E_INVALIDARG;
        const auto validColor=[&](const D3D12_RESOURCE_DESC& desc) {
            return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
                desc.Width==width && desc.Height==height && desc.DepthOrArraySize==1 &&
                desc.MipLevels==1 && desc.SampleDesc.Count==1 &&
                desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT;
        };
        const auto sourceDepthDesc=sourceDepth->GetDesc();
        const auto destinationDepthDesc=destinationDepth->GetDesc();
        if(!validColor(sourceColor->GetDesc()) || !validColor(destinationColor->GetDesc()) ||
           !(destinationColor->GetDesc().Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) ||
           sourceDepthDesc.Width!=width || sourceDepthDesc.Height!=height ||
           sourceDepthDesc.Format!=DXGI_FORMAT_R32_TYPELESS ||
           destinationDepthDesc.Width!=width || destinationDepthDesc.Height!=height ||
           destinationDepthDesc.Format!=DXGI_FORMAT_R32_TYPELESS ||
           !(destinationDepthDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)) return E_INVALIDARG;
        Com<ID3D12Device> device;
        HRESULT hr=sourceColor->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
        const UINT stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        auto srv=mSrv->GetCPUDescriptorHandleForHeapStart();
        D3D12_SHADER_RESOURCE_VIEW_DESC colorView={};
        colorView.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        colorView.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        colorView.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        colorView.Texture2D.MipLevels=1;
        device->CreateShaderResourceView(sourceColor,&colorView,srv);
        srv.ptr+=stride;
        auto depthView=colorView; depthView.Format=DXGI_FORMAT_R32_FLOAT;
        device->CreateShaderResourceView(sourceDepth,&depthView,srv);
        device->CreateRenderTargetView(destinationColor,nullptr,
            mRtv->GetCPUDescriptorHandleForHeapStart());
        D3D12_DEPTH_STENCIL_VIEW_DESC dsv={};
        dsv.Format=DXGI_FORMAT_D32_FLOAT; dsv.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(destinationDepth,&dsv,
            mDsv->GetCPUDescriptorHandleForHeapStart());
        if(clearColor)
        {
            for(unsigned component=0;component<4;++component)
                if(!std::isfinite(clearColor[component])) return E_INVALIDARG;
            list->ClearRenderTargetView(mRtv->GetCPUDescriptorHandleForHeapStart(),
                clearColor,0,nullptr);
            list->ClearDepthStencilView(mDsv->GetCPUDescriptorHandleForHeapStart(),
                D3D12_CLEAR_FLAG_DEPTH,1.f,0,0,nullptr);
        }
        transition(list,sourceColor,D3D12_RESOURCE_STATE_COPY_SOURCE,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        ID3D12DescriptorHeap* heaps[]={mSrv.Get()}; list->SetDescriptorHeaps(1,heaps);
        list->SetPipelineState(mPipeline.Get()); list->SetGraphicsRootSignature(mRoot.Get());
        list->SetGraphicsRootDescriptorTable(0,mSrv->GetGPUDescriptorHandleForHeapStart());
        const D3D12_VIEWPORT viewport={0,0,static_cast<float>(width),static_cast<float>(height),0,1};
        const D3D12_RECT scissor={0,0,static_cast<LONG>(width),static_cast<LONG>(height)};
        const auto rtv=mRtv->GetCPUDescriptorHandleForHeapStart();
        const auto depthHandle=mDsv->GetCPUDescriptorHandleForHeapStart();
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        list->OMSetRenderTargets(1,&rtv,FALSE,&depthHandle);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->DrawInstanced(3,1,0,0);
        transition(list,sourceColor,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        mRecorded=true; return S_OK;
    }

    HRESULT recycle()
    {
        if(!mPipeline) return E_UNEXPECTED;
        mRecorded=false; return S_OK;
    }
    bool recorded() const { return mRecorded; }
};

// Copies covered pixels of already resolved water RGB before DLSS. The water
// shader has applied the shoreline fade and refraction; applying SRC_ALPHA
// here would fade that result a second time. Above-water alpha is coverage;
// an optional independent coverage plane lets underside water preserve sampled
// scene glow alpha, including zero, while still replaying its raster depth.
// the opaque-glow chain replaces covered destination alpha with zero, matching
// the current GL water shader, while discarded water preserves earlier glow.
class WaterSceneComposer
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline,mDepthPipeline;
    Com<ID3D12DescriptorHeap> mSrv,mRtv,mDsv;
    Com<ID3D12Resource> mSourceColor,mSourceDepth,mSourceCoverage;
    bool mRecorded=false;

    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER barrier={};
        barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
        list->ResourceBarrier(1,&barrier);
    }
    bool sameDevice(ID3D12Resource* resource) const
    {
        if(!resource || !mDevice) return false;
        Com<ID3D12Device> device; Com<IUnknown> identity;
        return SUCCEEDED(resource->GetDevice(IID_PPV_ARGS(&device))) &&
            SUCCEEDED(device.As(&identity)) && identity.Get()==mDevice.Get();
    }
public:
    WaterSceneComposer()=default;
    WaterSceneComposer(const WaterSceneComposer&)=delete;
    WaterSceneComposer& operator=(const WaterSceneComposer&)=delete;
    WaterSceneComposer(WaterSceneComposer&&)=default;
    WaterSceneComposer& operator=(WaterSceneComposer&&)=default;

    HRESULT create(ID3D12Device* device)
    {
        if(!device) return E_INVALIDARG;
        if(mPipeline) return E_UNEXPECTED;
        Com<IUnknown> identity;
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&identity));
        if(FAILED(hr)) return hr;
        const char shader[]=R"(
Texture2D<float4> waterColor : register(t0);
Texture2D<float4> waterCoverage : register(t2);
#ifdef WATER_RASTER_DEPTH
Texture2D<float> waterDepth : register(t1);
#endif
cbuffer C : register(b0) { uint clearGlowAlpha; };
struct V { float4 position:SV_Position; };
V vs(uint id:SV_VertexID) {
    float2 p=float2((id<<1)&2,id&2);
    V o; o.position=float4(p*float2(2,-2)+float2(-1,1),0,1); return o;
}
#ifdef WATER_RASTER_DEPTH
struct O { float4 color:SV_Target; float depth:SV_Depth; };
O ps(float4 position:SV_Position) {
#else
float4 ps(float4 position:SV_Position) : SV_Target {
#endif
    int2 pixel=int2(position.xy);
    float4 water=waterColor.Load(int3(pixel,0));
    const bool separateCoverage=(clearGlowAlpha&2u)!=0;
    if((separateCoverage?waterCoverage.Load(int3(pixel,0)).r:water.a)<=0.f) discard;
    if((clearGlowAlpha&1u)!=0 && !separateCoverage) water.a=0.f;
#ifdef WATER_RASTER_DEPTH
    // Coverage distinguishes a valid far-plane fragment from the clear pixel.
    // The shared scene's LEQUAL test decides visibility at this same pixel.
    O result; result.color=water; result.depth=waterDepth.Load(int3(pixel,0)); return result;
#else
    return water;
#endif
}
)";
        Com<ID3DBlob> vertex,pixel,error,serialized;
        hr=D3DCompile(shader,sizeof(shader)-1,"native-water-compose",nullptr,nullptr,
            "vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error);
        if(FAILED(hr)) return hr;
        error.Reset();
        hr=D3DCompile(shader,sizeof(shader)-1,"native-water-compose",nullptr,nullptr,
            "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);
        if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,3,0,0,0};
        D3D12_ROOT_PARAMETER rootParameters[2]={};
        rootParameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        rootParameters[0].DescriptorTable={1,&range};
        rootParameters[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        rootParameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        rootParameters[1].Constants={0,0,1};
        rootParameters[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC rootDesc={2,rootParameters,0,nullptr,
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        hr=D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) return hr;
        Com<ID3D12RootSignature> root;
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
            IID_PPV_ARGS(&root));
        if(FAILED(hr)) return hr;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline={};
        pipeline.pRootSignature=root.Get();
        pipeline.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
        pipeline.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        pipeline.SampleMask=UINT_MAX; pipeline.SampleDesc.Count=1;
        pipeline.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pipeline.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
        pipeline.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        pipeline.RasterizerState.DepthClipEnable=TRUE;
        pipeline.BlendState.RenderTarget[0].BlendEnable=FALSE;
        pipeline.BlendState.RenderTarget[0].LogicOpEnable=FALSE;
        pipeline.BlendState.RenderTarget[0].SrcBlend=D3D12_BLEND_SRC_ALPHA;
        pipeline.BlendState.RenderTarget[0].DestBlend=D3D12_BLEND_INV_SRC_ALPHA;
        pipeline.BlendState.RenderTarget[0].BlendOp=D3D12_BLEND_OP_ADD;
        pipeline.BlendState.RenderTarget[0].SrcBlendAlpha=D3D12_BLEND_ONE;
        pipeline.BlendState.RenderTarget[0].DestBlendAlpha=D3D12_BLEND_ZERO;
        pipeline.BlendState.RenderTarget[0].BlendOpAlpha=D3D12_BLEND_OP_ADD;
        pipeline.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        pipeline.DepthStencilState.DepthEnable=FALSE;
        pipeline.NumRenderTargets=1;
        pipeline.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;
        Com<ID3D12PipelineState> pipelineState;
        hr=device->CreateGraphicsPipelineState(&pipeline,IID_PPV_ARGS(&pipelineState));
        if(FAILED(hr)) return hr;
        const D3D_SHADER_MACRO depthDefines[]={{"WATER_RASTER_DEPTH","1"},{nullptr,nullptr}};
        Com<ID3DBlob> depthPixel;
        error.Reset();
        hr=D3DCompile(shader,sizeof(shader)-1,"native-water-raster-depth-compose",depthDefines,nullptr,
            "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&depthPixel,&error);
        if(FAILED(hr)) return hr;
        pipeline.PS={depthPixel->GetBufferPointer(),depthPixel->GetBufferSize()};
        pipeline.DepthStencilState.DepthEnable=TRUE;
        pipeline.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
        pipeline.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
        pipeline.DSVFormat=DXGI_FORMAT_D32_FLOAT;
        Com<ID3D12PipelineState> depthPipeline;
        hr=device->CreateGraphicsPipelineState(&pipeline,IID_PPV_ARGS(&depthPipeline));
        if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_HEAP_DESC heap={};
        heap.NumDescriptors=3; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        Com<ID3D12DescriptorHeap> srv;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&srv)); if(FAILED(hr)) return hr;
        heap.NumDescriptors=1; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        Com<ID3D12DescriptorHeap> rtv;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&rtv)); if(FAILED(hr)) return hr;
        heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        Com<ID3D12DescriptorHeap> dsv;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&dsv)); if(FAILED(hr)) return hr;
        mDevice=std::move(identity); mRoot=std::move(root); mPipeline=std::move(pipelineState);
        mDepthPipeline=std::move(depthPipeline);
        mSrv=std::move(srv); mRtv=std::move(rtv); mDsv=std::move(dsv); return S_OK;
    }

    bool validInputs(ID3D12Resource* sourceWaterColor,ID3D12Resource* destinationColor,
        unsigned width,unsigned height,ID3D12Resource* sourceWaterDepth=nullptr,
        ID3D12Resource* destinationDepth=nullptr,ID3D12Resource* sourceWaterCoverage=nullptr) const
    {
        if(!mPipeline || !width || !height || !sourceWaterColor || !destinationColor ||
           sourceWaterColor==destinationColor || bool(sourceWaterDepth)!=bool(destinationDepth) ||
           !sameDevice(sourceWaterColor) || !sameDevice(destinationColor)) return false;
        const auto validColor=[&](const D3D12_RESOURCE_DESC& desc) {
            return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
                desc.Width==width && desc.Height==height && desc.DepthOrArraySize==1 &&
                desc.MipLevels==1 && desc.SampleDesc.Count==1 &&
                desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT;
        };
        const auto sourceColorDesc=sourceWaterColor->GetDesc(),colorDesc=destinationColor->GetDesc();
        if(!validColor(sourceColorDesc) || !validColor(colorDesc) ||
           (sourceColorDesc.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) ||
           !(colorDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)) return false;
        const auto validCoverage=[&](const D3D12_RESOURCE_DESC& desc) {
            return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
                desc.Width==width && desc.Height==height && desc.DepthOrArraySize==1 &&
                desc.MipLevels==1 && desc.SampleDesc.Count==1 &&
                desc.Format==DXGI_FORMAT_R8G8B8A8_UNORM;
        };
        if(sourceWaterCoverage && (!sourceWaterDepth || !sameDevice(sourceWaterCoverage) ||
           !validCoverage(sourceWaterCoverage->GetDesc()) ||
           (sourceWaterCoverage->GetDesc().Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) ||
           sourceWaterCoverage==sourceWaterColor || sourceWaterCoverage==destinationColor ||
           sourceWaterCoverage==sourceWaterDepth || sourceWaterCoverage==destinationDepth)) return false;
        if(!sourceWaterDepth) return true;
        if(!mDepthPipeline || !sameDevice(sourceWaterDepth) || !sameDevice(destinationDepth) ||
           sourceWaterDepth==destinationDepth || sourceWaterDepth==sourceWaterColor ||
           sourceWaterDepth==destinationColor || destinationDepth==sourceWaterColor ||
           destinationDepth==destinationColor) return false;
        const auto validDepth=[&](const D3D12_RESOURCE_DESC& desc) {
            return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
                desc.Width==width && desc.Height==height && desc.DepthOrArraySize==1 &&
                desc.MipLevels==1 && desc.SampleDesc.Count==1 &&
                desc.Format==DXGI_FORMAT_R32_TYPELESS &&
                (desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
        };
        const auto sourceDepthDesc=sourceWaterDepth->GetDesc();
        return validDepth(sourceDepthDesc) && validDepth(destinationDepth->GetDesc()) &&
            !(sourceDepthDesc.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
    }

    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* sourceWaterColor,
        ID3D12Resource* destinationColor,unsigned width,unsigned height,bool clearGlowAlpha=false,
        ID3D12Resource* sourceWaterDepth=nullptr,ID3D12Resource* destinationDepth=nullptr,
        ID3D12Resource* sourceWaterCoverage=nullptr)
    {
        if(!mPipeline || mRecorded) return E_UNEXPECTED;
        if(!list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
           !validInputs(sourceWaterColor,destinationColor,width,height,sourceWaterDepth,destinationDepth,sourceWaterCoverage))
            return E_INVALIDARG;
        Com<ID3D12Device> device;
        Com<IUnknown> commandDevice;
        HRESULT hr=list->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
        hr=device.As(&commandDevice); if(FAILED(hr)) return hr;
        if(commandDevice.Get()!=mDevice.Get()) return E_INVALIDARG;
        auto srv=mSrv->GetCPUDescriptorHandleForHeapStart();
        D3D12_SHADER_RESOURCE_VIEW_DESC colorView={};
        colorView.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        colorView.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        colorView.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        colorView.Texture2D.MipLevels=1;
        device->CreateShaderResourceView(sourceWaterColor,&colorView,srv);
        srv.ptr+=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        D3D12_SHADER_RESOURCE_VIEW_DESC depthView={};
        depthView.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        depthView.Format=DXGI_FORMAT_R32_FLOAT;
        depthView.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        depthView.Texture2D.MipLevels=1;
        device->CreateShaderResourceView(sourceWaterDepth,&depthView,srv);
        srv.ptr+=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        auto coverageView=colorView; coverageView.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        device->CreateShaderResourceView(sourceWaterCoverage,&coverageView,srv);
        device->CreateRenderTargetView(destinationColor,nullptr,
            mRtv->GetCPUDescriptorHandleForHeapStart());
        if(sourceWaterDepth)
        {
            D3D12_DEPTH_STENCIL_VIEW_DESC view={}; view.Format=DXGI_FORMAT_D32_FLOAT;
            view.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
            device->CreateDepthStencilView(destinationDepth,&view,mDsv->GetCPUDescriptorHandleForHeapStart());
        }
        // Descriptors do not own resources. Keep this input generation until
        // the scene slot's fence retires and recycle is explicitly called.
        mSourceColor=sourceWaterColor; mSourceDepth=sourceWaterDepth; mSourceCoverage=sourceWaterCoverage;
        transition(list,sourceWaterColor,D3D12_RESOURCE_STATE_COPY_SOURCE,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        if(sourceWaterDepth) transition(list,sourceWaterDepth,D3D12_RESOURCE_STATE_COPY_SOURCE,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        if(sourceWaterCoverage) transition(list,sourceWaterCoverage,D3D12_RESOURCE_STATE_COPY_SOURCE,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        ID3D12DescriptorHeap* heaps[]={mSrv.Get()}; list->SetDescriptorHeaps(1,heaps);
        list->SetPipelineState(sourceWaterDepth?mDepthPipeline.Get():mPipeline.Get());
        list->SetGraphicsRootSignature(mRoot.Get());
        list->SetGraphicsRootDescriptorTable(0,mSrv->GetGPUDescriptorHandleForHeapStart());
        list->SetGraphicsRoot32BitConstant(1,sourceWaterCoverage?2u:clearGlowAlpha?1u:0u,0);
        const D3D12_VIEWPORT viewport={0,0,static_cast<float>(width),static_cast<float>(height),0,1};
        const D3D12_RECT scissor={0,0,static_cast<LONG>(width),static_cast<LONG>(height)};
        const auto rtv=mRtv->GetCPUDescriptorHandleForHeapStart();
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        const auto dsv=mDsv->GetCPUDescriptorHandleForHeapStart();
        list->OMSetRenderTargets(1,&rtv,FALSE,sourceWaterDepth?&dsv:nullptr);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->DrawInstanced(3,1,0,0);
        transition(list,sourceWaterColor,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(sourceWaterDepth) transition(list,sourceWaterDepth,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(sourceWaterCoverage) transition(list,sourceWaterCoverage,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        mRecorded=true; return S_OK;
    }

    HRESULT recycle()
    {
        if(!mPipeline) return E_UNEXPECTED;
        mSourceColor.Reset(); mSourceDepth.Reset(); mSourceCoverage.Reset(); mRecorded=false; return S_OK;
    }
    bool recorded() const { return mRecorded; }
};
}
