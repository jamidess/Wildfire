// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_frame.h"
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

namespace firedodo_native
{
// Same-frame pre-water OpenGL inputs are bottom-left; native water is top-left.
// This diagnostic replaces the native background in full, including its depth.
// It does not imply native support for avatars, meshes or post-water alpha.
struct WaterHybridSceneInput
{
    Id frame=0;
    Extent extent;
    Microsoft::WRL::ComPtr<ID3D12Resource> color,depth,waterDepth;

    bool valid() const
    {
        const auto texture=[&](ID3D12Resource* resource,DXGI_FORMAT format) {
            if(!resource) return false;
            const auto desc=resource->GetDesc();
            return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
                desc.Width==extent.width && desc.Height==extent.height &&
                desc.DepthOrArraySize==1 && desc.MipLevels==1 &&
                desc.SampleDesc.Count==1 && desc.Format==format &&
                !(desc.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
        };
        return frame && extent.valid() &&
            texture(color.Get(),DXGI_FORMAT_R32G32B32A32_FLOAT) &&
            texture(depth.Get(),DXGI_FORMAT_R32_FLOAT) &&
            texture(waterDepth.Get(),DXGI_FORMAT_R32_TYPELESS);
    }
    bool matches(Frame value,Extent size) const
    {
        return valid() && frame==value.number && extent.width==size.width &&
            extent.height==size.height;
    }
};

// Background stays PIXEL_SHADER_RESOURCE. Water color/depth enter and leave
// COPY_SOURCE. Destination color/depth stay RENDER_TARGET/DEPTH_WRITE. Resource
// references and descriptors are retained until the scene slot retires.
class WaterHybridSceneComposer
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline;
    Com<ID3D12DescriptorHeap> mSrv,mRtv,mDsv;
    WaterHybridSceneInput mInput;
    Com<ID3D12Resource> mWater;
    bool mRecorded=false;

    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER barrier={};
        barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
        list->ResourceBarrier(1,&barrier);
    }
    bool sameDevice(ID3D12DeviceChild* resource) const
    {
        Com<ID3D12Device> device; Com<IUnknown> identity;
        return resource && SUCCEEDED(resource->GetDevice(IID_PPV_ARGS(&device))) &&
            SUCCEEDED(device.As(&identity)) && identity.Get()==mDevice.Get();
    }
public:
    WaterHybridSceneComposer()=default;
    WaterHybridSceneComposer(const WaterHybridSceneComposer&)=delete;
    WaterHybridSceneComposer& operator=(const WaterHybridSceneComposer&)=delete;
    HRESULT create(ID3D12Device* device)
    {
        if(!device) return E_INVALIDARG;
        if(mPipeline) return E_UNEXPECTED;
        const char shader[]=R"(
Texture2D<float4> waterColor:register(t0);
Texture2D<float4> sceneColor:register(t1);
Texture2D<float> sceneDepth:register(t2);
Texture2D<float> waterDepth:register(t3);
struct V { float4 position:SV_Position; };
V vs(uint id:SV_VertexID) {
    float2 p=float2((id<<1)&2,id&2);
    V o; o.position=float4(p*float2(2,-2)+float2(-1,1),0,1); return o;
}
struct O { float4 color:SV_Target; float depth:SV_Depth; };
O ps(float4 position:SV_Position) {
    int2 pixel=int2(position.xy);
    uint width,height; sceneColor.GetDimensions(width,height);
    int2 glPixel=int2(pixel.x,int(height)-1-pixel.y);
    float4 water=waterColor.Load(int3(pixel,0));
    float alpha=saturate(water.a);
    if(alpha<=0.0001f) alpha=0;
    float3 background=sceneColor.Load(int3(glPixel,0)).rgb;
    O o;
    o.color=float4(clamp(lerp(background,water.rgb,alpha),0,65504),1);
    o.depth=sceneDepth.Load(int3(glPixel,0));
    if(alpha>0) o.depth=min(o.depth,waterDepth.Load(int3(pixel,0)));
    return o;
}
)";
        Com<ID3DBlob> vertex,pixel,error,serialized;
        HRESULT hr=D3DCompile(shader,sizeof(shader)-1,"native-water-hybrid-compose",nullptr,
            nullptr,"vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error);
        if(FAILED(hr)) return hr;
        error.Reset();
        hr=D3DCompile(shader,sizeof(shader)-1,"native-water-hybrid-compose",nullptr,
            nullptr,"ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);
        if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,4,0,0,0};
        D3D12_ROOT_PARAMETER parameter={};
        parameter.ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameter.DescriptorTable={1,&range};
        parameter.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC rootDesc={1,&parameter,0,nullptr,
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
        pipeline.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        pipeline.NumRenderTargets=1;
        pipeline.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;
        pipeline.DSVFormat=DXGI_FORMAT_D32_FLOAT;
        Com<ID3D12PipelineState> pso;
        hr=device->CreateGraphicsPipelineState(&pipeline,IID_PPV_ARGS(&pso));
        if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_HEAP_DESC heap={};
        heap.NumDescriptors=4; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        Com<ID3D12DescriptorHeap> srv,rtv,dsv;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&srv));
        if(FAILED(hr)) return hr;
        heap.NumDescriptors=1; heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&rtv));
        if(FAILED(hr)) return hr;
        heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&dsv));
        if(FAILED(hr)) return hr;
        Com<IUnknown> identity;
        hr=device->QueryInterface(IID_PPV_ARGS(&identity));
        if(FAILED(hr)) return hr;
        mDevice=std::move(identity); mRoot=std::move(root); mPipeline=std::move(pso);
        mSrv=std::move(srv); mRtv=std::move(rtv); mDsv=std::move(dsv);
        return S_OK;
    }

    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* water,
        const WaterHybridSceneInput& input,ID3D12Resource* color,ID3D12Resource* depth)
    {
        if(!mPipeline || mRecorded) return E_UNEXPECTED;
        if(!list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !input.valid() ||
           !sameDevice(list) || !sameDevice(water) || !sameDevice(color) ||
           !sameDevice(depth) || !sameDevice(input.color.Get()) ||
           !sameDevice(input.depth.Get()) || !sameDevice(input.waterDepth.Get())) return E_INVALIDARG;
        const auto texture=[&](ID3D12Resource* resource,DXGI_FORMAT format) {
            const auto desc=resource->GetDesc();
            return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
                desc.Width==input.extent.width && desc.Height==input.extent.height &&
                desc.DepthOrArraySize==1 && desc.MipLevels==1 &&
                desc.SampleDesc.Count==1 && desc.Format==format;
        };
        ID3D12Resource* sources[]={water,input.color.Get(),input.depth.Get(),input.waterDepth.Get()};
        for(auto* source:sources) if(source==color || source==depth) return E_INVALIDARG;
        if(!texture(water,DXGI_FORMAT_R16G16B16A16_FLOAT) ||
           (water->GetDesc().Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) ||
           !texture(color,DXGI_FORMAT_R16G16B16A16_FLOAT) ||
           !texture(depth,DXGI_FORMAT_R32_TYPELESS) ||
           !(color->GetDesc().Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) ||
           !(depth->GetDesc().Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)) return E_INVALIDARG;
        Com<ID3D12Device> device;
        HRESULT hr=water->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
        auto handle=mSrv->GetCPUDescriptorHandleForHeapStart();
        const auto stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        for(unsigned n=0;n<4;++n) {
            D3D12_SHADER_RESOURCE_VIEW_DESC view={};
            view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D; view.Texture2D.MipLevels=1;
            view.Format=n==0?DXGI_FORMAT_R16G16B16A16_FLOAT:
                n==1?DXGI_FORMAT_R32G32B32A32_FLOAT:DXGI_FORMAT_R32_FLOAT;
            device->CreateShaderResourceView(sources[n],&view,handle); handle.ptr+=stride;
        }
        const auto rtv=mRtv->GetCPUDescriptorHandleForHeapStart();
        const auto dsv=mDsv->GetCPUDescriptorHandleForHeapStart();
        device->CreateRenderTargetView(color,nullptr,rtv);
        D3D12_DEPTH_STENCIL_VIEW_DESC depthView={};
        depthView.Format=DXGI_FORMAT_D32_FLOAT;
        depthView.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(depth,&depthView,dsv);
        transition(list,water,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        transition(list,input.waterDepth.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        ID3D12DescriptorHeap* heaps[]={mSrv.Get()}; list->SetDescriptorHeaps(1,heaps);
        list->SetPipelineState(mPipeline.Get()); list->SetGraphicsRootSignature(mRoot.Get());
        list->SetGraphicsRootDescriptorTable(0,mSrv->GetGPUDescriptorHandleForHeapStart());
        const D3D12_VIEWPORT viewport={0,0,static_cast<float>(input.extent.width),
            static_cast<float>(input.extent.height),0,1};
        const D3D12_RECT scissor={0,0,static_cast<LONG>(input.extent.width),static_cast<LONG>(input.extent.height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        list->OMSetRenderTargets(1,&rtv,FALSE,&dsv);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->DrawInstanced(3,1,0,0);
        transition(list,water,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(list,input.waterDepth.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        mInput=input; mWater=water; mRecorded=true; return S_OK;
    }
    void recycle() { mInput={}; mWater.Reset(); mRecorded=false; }
    bool recorded() const { return mRecorded; }
};
}
