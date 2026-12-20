// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Owned native sky and depth-gated background for a bounded local probe source.
#pragma once
#include "firedodo_native_probe_environment.h"
#include "firedodo_native_reflection_probe_source_scene.h"

namespace firedodo_native
{
// Sky has its original private D24 ordering. World geometry never inherits that
// depth: WLSky clears it before world pools. This owner retains all uploads and
// the native HDR sky through the producer fence, without any GL image import.
class ProbeEnvironmentSkyFrame
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    reflection_probe_source_detail::SkyTargets mTargets;
    std::vector<std::unique_ptr<reflection_probe_source_detail::Dome>> mDomes;
    std::vector<std::unique_ptr<reflection_probe_source_detail::Body>> mBodies;
    CloudOutputSnapshot mSnapshot;
    CloudEmissiveComposer mComposer;
    SceneColorPreprocessor mDecoder;
    Com<ID3D12Device> mDevice;
    Com<ID3D12Resource> mColor;
    Com<ID3D12DescriptorHeap> mRtv,mComposeViews,mComposeRtv;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline;
    ReflectionProbeFaceObservation mObservation;
    bool mAttempted=false,mRecorded=false,mComposed=false;

    HRESULT createBackgroundPipeline(ID3D12Device* device)
    {
        static constexpr char shader[]=R"(
Texture2D<float4> sky : register(t0);
Texture2D<float> worldDepth : register(t1);
float4 vs(uint id:SV_VertexID):SV_Position {
    float2 uv=float2((id<<1)&2,id&2);
    return float4(uv*float2(2,-2)+float2(-1,1),0,1);
}
float4 ps(float4 position:SV_Position):SV_Target {
    uint2 pixel=uint2(position.xy);
    if(worldDepth.Load(int3(pixel,0))<1.0) discard;
    return sky.Load(int3(pixel,0));
})";
        Com<ID3DBlob> vs,ps,error,serialized;
        HRESULT hr=D3DCompile(shader,sizeof(shader)-1,"native-probe-environment-background",nullptr,nullptr,
            "vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vs,&error);
        if(FAILED(hr))return hr;
        hr=D3DCompile(shader,sizeof(shader)-1,"native-probe-environment-background",nullptr,nullptr,
            "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&ps,&error);
        if(FAILED(hr))return hr;
        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,2,0,0,0};
        D3D12_ROOT_PARAMETER parameter{};parameter.ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameter.DescriptorTable={1,&range};parameter.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC root{1,&parameter,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr))return hr;
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&mRoot));
        if(FAILED(hr))return hr;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline{};pipeline.pRootSignature=mRoot.Get();
        pipeline.VS={vs->GetBufferPointer(),vs->GetBufferSize()};pipeline.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        pipeline.SampleMask=UINT_MAX;pipeline.SampleDesc.Count=1;
        pipeline.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pipeline.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
        pipeline.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;pipeline.RasterizerState.DepthClipEnable=TRUE;
        for(auto& blend:pipeline.BlendState.RenderTarget)
        {
            blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;
            blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;
            blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
        }
        pipeline.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        pipeline.DepthStencilState.StencilReadMask=D3D12_DEFAULT_STENCIL_READ_MASK;
        pipeline.DepthStencilState.StencilWriteMask=D3D12_DEFAULT_STENCIL_WRITE_MASK;
        D3D12_DEPTH_STENCILOP_DESC inactive{};
        inactive.StencilFailOp=inactive.StencilDepthFailOp=inactive.StencilPassOp=D3D12_STENCIL_OP_KEEP;
        inactive.StencilFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        pipeline.DepthStencilState.FrontFace=pipeline.DepthStencilState.BackFace=inactive;
        pipeline.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        pipeline.NumRenderTargets=1;pipeline.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;
        hr=device->CreateGraphicsPipelineState(&pipeline,IID_PPV_ARGS(&mPipeline));if(FAILED(hr))return hr;
        D3D12_DESCRIPTOR_HEAP_DESC heap{};heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heap.NumDescriptors=2;heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&mComposeViews));if(FAILED(hr))return hr;
        heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;heap.NumDescriptors=1;heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        return device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&mComposeRtv));
    }
public:
    HRESULT record(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const ProbeEnvironmentBatch& source,const ReflectionProbeFaceObservation& observation,
        std::string* diagnostic=nullptr)
    {
        if(mAttempted)return E_UNEXPECTED;
        if(!device||!list||list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT||
            !probeEnvironmentBatchValid(source,observation,diagnostic))return E_INVALIDARG;
        Com<ID3D12Device> listDevice;Com<IUnknown> expected,actual;
        if(FAILED(device->QueryInterface(IID_PPV_ARGS(&expected)))||
            FAILED(list->GetDevice(IID_PPV_ARGS(&listDevice)))||FAILED(listDevice.As(&actual))||expected.Get()!=actual.Get())
            return E_INVALIDARG;
        mAttempted=true;mDevice=device;mObservation=observation;
        const auto extent=observation.extent;
        HRESULT hr=mTargets.create(device,extent);if(FAILED(hr))return hr;
        hr=mComposer.create(device);if(FAILED(hr))return hr;
        hr=mDecoder.create(device,extent,SceneColorPreparation::LegacySkyGBuffer,source.skyPolicy.scale());
        if(FAILED(hr))return hr;
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=extent.width;desc.Height=extent.height;desc.DepthOrArraySize=desc.MipLevels=1;
        desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE clear{};clear.Format=desc.Format;clear.Color[3]=1;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,
            &clear,IID_PPV_ARGS(&mColor));if(FAILED(hr))return hr;
        D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=1;
        hr=device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&mRtv));if(FAILED(hr))return hr;
        device->CreateRenderTargetView(mColor.Get(),nullptr,mRtv->GetCPUDescriptorHandleForHeapStart());
        hr=createBackgroundPipeline(device);if(FAILED(hr))return hr;
        for(const auto& draw:source.skyDomes){auto item=std::make_unique<reflection_probe_source_detail::Dome>();
            hr=item->create(device,draw,diagnostic);if(FAILED(hr))return hr;mDomes.push_back(std::move(item));}
        for(const auto& draw:source.skyBodies){auto item=std::make_unique<reflection_probe_source_detail::Body>();
            hr=item->create(device,draw,observation.frame,diagnostic);if(FAILED(hr))return hr;mBodies.push_back(std::move(item));}
        ID3D12Resource* planes[4]{};
        for(unsigned n=0;n<4;++n)planes[n]=mTargets.resources[n].Get();
        hr=mSnapshot.create(device,planes,4);if(FAILED(hr))return hr;
        // No recording happens until input/resource preparation succeeds.
        mTargets.begin(list,extent);
        for(const auto& dome:mDomes)if(!dome->cloud){hr=dome->record(list);if(FAILED(hr))return hr;}
        for(const auto& body:mBodies){hr=body->record(list);if(FAILED(hr))return hr;}
        for(const auto& dome:mDomes)if(dome->cloud){hr=dome->record(list);if(FAILED(hr))return hr;}
        using reflection_probe_source_detail::transition;
        for(unsigned n=0;n<4;++n)
            transition(list,planes[n],D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        hr=mSnapshot.record(list,planes,4);if(FAILED(hr))return hr;
        const float black[]{0,0,0,1};list->ClearRenderTargetView(mRtv->GetCPUDescriptorHandleForHeapStart(),black,0,nullptr);
        hr=mComposer.record(list,mSnapshot,mColor.Get(),extent.width,extent.height);if(FAILED(hr))return hr;
        transition(list,mColor.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        ID3D12Resource* prepared=nullptr;hr=mDecoder.recordBefore(list,mColor.Get(),1,prepared);if(FAILED(hr))return hr;
        transition(list,prepared,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(list,mColor.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
        list->CopyResource(mColor.Get(),prepared);
        transition(list,mColor.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(list,prepared,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        hr=mDecoder.recordAfter(list,1,prepared);if(FAILED(hr))return hr;
        mRecorded=true;return S_OK;
    }
    // World color enters/leaves COPY_SOURCE; depth remains combined shader-read.
    // Only untouched world-depth1 pixels receive sky. Material pixels and the
    // world depth resource remain bit-identical, including masked geometry holes.
    HRESULT compose(ID3D12GraphicsCommandList* list,ID3D12Resource* world,ID3D12Resource* depth)
    {
        if(!mRecorded||mComposed||!list||list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT||!world||!depth||
            world==depth||world==mColor.Get()||depth==mColor.Get())return E_INVALIDARG;
        const auto extent=mObservation.extent;
        Com<IUnknown> expected;HRESULT hr=mDevice.As(&expected);if(FAILED(hr))return hr;
        for(ID3D12DeviceChild* child:{static_cast<ID3D12DeviceChild*>(list),static_cast<ID3D12DeviceChild*>(world),
                static_cast<ID3D12DeviceChild*>(depth)}){Com<ID3D12Device> device;Com<IUnknown> actual;
            if(FAILED(child->GetDevice(IID_PPV_ARGS(&device)))||FAILED(device.As(&actual))||actual.Get()!=expected.Get())return E_INVALIDARG;}
        for(auto* resource:{world,depth}){const auto desc=resource->GetDesc();
            if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||desc.Width!=extent.width||desc.Height!=extent.height||
                desc.DepthOrArraySize!=1||desc.MipLevels!=1||desc.SampleDesc.Count!=1||desc.SampleDesc.Quality||
                (desc.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE))return E_INVALIDARG;}
        const auto colorDesc=world->GetDesc(),depthDesc=depth->GetDesc();
        if(colorDesc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT||!(colorDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)||
            depthDesc.Format!=DXGI_FORMAT_R32_TYPELESS||!(depthDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL))return E_INVALIDARG;
        D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;view.Texture2D.MipLevels=1;
        auto handle=mComposeViews->GetCPUDescriptorHandleForHeapStart();
        mDevice->CreateShaderResourceView(mColor.Get(),&view,handle);
        handle.ptr+=mDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        view.Format=DXGI_FORMAT_R32_FLOAT;mDevice->CreateShaderResourceView(depth,&view,handle);
        const auto rtv=mComposeRtv->GetCPUDescriptorHandleForHeapStart();mDevice->CreateRenderTargetView(world,nullptr,rtv);
        using reflection_probe_source_detail::transition;
        transition(list,mColor.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        transition(list,world,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        list->OMSetRenderTargets(1,&rtv,FALSE,nullptr);list->SetPipelineState(mPipeline.Get());list->SetGraphicsRootSignature(mRoot.Get());
        ID3D12DescriptorHeap* heaps[]{mComposeViews.Get()};list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootDescriptorTable(0,mComposeViews->GetGPUDescriptorHandleForHeapStart());
        const D3D12_VIEWPORT viewport{0,0,float(extent.width),float(extent.height),0,1};
        const D3D12_RECT rect{0,0,LONG(extent.width),LONG(extent.height)};
        list->RSSetViewports(1,&viewport);list->RSSetScissorRects(1,&rect);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);list->DrawInstanced(3,1,0,0);
        transition(list,world,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(list,mColor.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        mComposed=true;return S_OK;
    }
    ID3D12Resource* color() const {return mRecorded?mColor.Get():nullptr;}
};
}
