// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

namespace firedodo_native
{
// Native layer alpha used to carry coverage. Before post-water forward alpha,
// initialize its glow accumulator without changing RGB or native depth.
class GlowAlphaClear
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline;
    Com<ID3D12DescriptorHeap> mRtv;
public:
    HRESULT create(ID3D12Device* device)
    {
        if(!device) return E_INVALIDARG;
        if(mRoot) return E_UNEXPECTED;
        const char shader[]=R"(
float4 vs(uint id:SV_VertexID):SV_Position {
    float2 p[3]={float2(-1,-1),float2(-1,3),float2(3,-1)};
    return float4(p[id],0,1);
}
float4 ps():SV_Target { return 0; }
)";
        Com<ID3DBlob> vertex,pixel,error,serialized;
        HRESULT hr=D3DCompile(shader,sizeof(shader)-1,"native-glow-clear",nullptr,nullptr,
            "vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error);
        if(SUCCEEDED(hr)) hr=D3DCompile(shader,sizeof(shader)-1,"native-glow-clear",nullptr,nullptr,
            "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);
        D3D12_ROOT_SIGNATURE_DESC signature={};
        signature.Flags=D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
        if(SUCCEEDED(hr)) hr=D3D12SerializeRootSignature(&signature,D3D_ROOT_SIGNATURE_VERSION_1,
            &serialized,&error);
        if(SUCCEEDED(hr)) hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),
            serialized->GetBufferSize(),IID_PPV_ARGS(&mRoot));
        if(FAILED(hr)) return hr;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline={};
        pipeline.pRootSignature=mRoot.Get();
        pipeline.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
        pipeline.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        pipeline.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
        pipeline.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        pipeline.RasterizerState.DepthClipEnable=TRUE;
        pipeline.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALPHA;
        pipeline.SampleMask=UINT_MAX; pipeline.SampleDesc.Count=1;
        pipeline.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pipeline.NumRenderTargets=1; pipeline.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;
        hr=device->CreateGraphicsPipelineState(&pipeline,IID_PPV_ARGS(&mPipeline));
        D3D12_DESCRIPTOR_HEAP_DESC heap={};
        heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; heap.NumDescriptors=1;
        if(SUCCEEDED(hr)) hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&mRtv));
        if(SUCCEEDED(hr)) hr=device->QueryInterface(IID_PPV_ARGS(&mDevice));
        return hr;
    }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* color,
        unsigned width,unsigned height)
    {
        if(!mDevice || !mPipeline || !mRtv) return E_UNEXPECTED;
        if(!list || !color || !width || !height || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT)
            return E_INVALIDARG;
        const auto desc=color->GetDesc();
        if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Width!=width ||
            desc.Height!=height || desc.DepthOrArraySize!=1 || desc.MipLevels!=1 ||
            desc.SampleDesc.Count!=1 || desc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT ||
            !(desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)) return E_INVALIDARG;
        Com<ID3D12Device> device,listDevice;
        Com<IUnknown> identity,listIdentity;
        HRESULT hr=color->GetDevice(IID_PPV_ARGS(&device));
        if(SUCCEEDED(hr)) hr=device.As(&identity);
        if(SUCCEEDED(hr)) hr=list->GetDevice(IID_PPV_ARGS(&listDevice));
        if(SUCCEEDED(hr)) hr=listDevice.As(&listIdentity);
        if(FAILED(hr)) return hr;
        if(identity.Get()!=mDevice.Get() || listIdentity.Get()!=mDevice.Get()) return E_INVALIDARG;
        device->CreateRenderTargetView(color,nullptr,mRtv->GetCPUDescriptorHandleForHeapStart());
        const auto rtv=mRtv->GetCPUDescriptorHandleForHeapStart();
        list->OMSetRenderTargets(1,&rtv,FALSE,nullptr);
        list->SetPipelineState(mPipeline.Get()); list->SetGraphicsRootSignature(mRoot.Get());
        D3D12_VIEWPORT viewport={0,0,static_cast<float>(width),static_cast<float>(height),0,1};
        D3D12_RECT scissor={0,0,static_cast<LONG>(width),static_cast<LONG>(height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->DrawInstanced(3,1,0,0);
        return S_OK;
    }
};
}
