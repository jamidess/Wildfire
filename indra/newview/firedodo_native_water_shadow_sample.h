// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_shadow_probe.h"
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <vector>
#include <cstring>

namespace firedodo_native
{
// Tiny private 16x17 raster control, using the renderer's already owned shadow
// SRV/comparison sampler. No new shadow texture, scene target or geometry.
// The caller owns submission/retirement and must not map before fence completion.
class WaterShadowSampleProbe
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline;
    Com<ID3D12Resource> mTarget,mReadback;
    Com<ID3D12DescriptorHeap> mRtv;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT mFootprint{};
    UINT64 mBytes=0;
    unsigned mCount=0;
    bool mCopied=false;
public:
    static constexpr unsigned maximumPoints=17;
    ID3D12PipelineState* pipeline() const { return mPipeline.Get(); }
    HRESULT create(ID3D12Device* device)
    {
        if(mPipeline) return S_OK;
        if(!device) return E_INVALIDARG;
        const char* shader=R"(
cbuffer Control:register(b0) { float4 input; };
Texture2D<float> shadowMap:register(t9);
SamplerComparisonState shadowSampler:register(s3);
float4 vs(uint id:SV_VertexID):SV_Position {
    float2 uv=float2((id<<1)&2,id&2); return float4(uv*float2(2,-2)+float2(-1,1),0,1); }
float4 ps(float4 position:SV_Position):SV_Target0 {
    return float4(shadowMap.SampleCmpLevelZero(shadowSampler,input.xy,input.z),0,0,1); }
)";
        Com<ID3DBlob> vertex,pixel,serialized,error;
        HRESULT hr=D3DCompile(shader,std::strlen(shader),"water-literal-shadow",nullptr,nullptr,
            "vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error);
        if(FAILED(hr)) return hr;
        hr=D3DCompile(shader,std::strlen(shader),"water-literal-shadow",nullptr,nullptr,
            "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);
        if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,9,0,9},
            {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,3,0,3}};
        D3D12_ROOT_PARAMETER roots[3]={};
        roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        roots[0].Constants={0,0,4u}; roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        for(unsigned i=0;i<2;++i) {
            roots[i+1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            roots[i+1].DescriptorTable={1,&ranges[i]};
            roots[i+1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        }
        D3D12_ROOT_SIGNATURE_DESC rootDesc={3,roots,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        hr=D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) return hr;
        Com<ID3D12RootSignature> root;
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root));
        if(FAILED(hr)) return hr;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state={}; state.pRootSignature=root.Get();
        state.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
        state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        state.SampleMask=UINT_MAX; state.SampleDesc.Count=1;
        state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
        state.RasterizerState.CullMode=D3D12_CULL_MODE_NONE; state.RasterizerState.DepthClipEnable=TRUE;
        state.NumRenderTargets=1; state.RTVFormats[0]=DXGI_FORMAT_R32G32B32A32_FLOAT;
        state.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        state.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        Com<ID3D12PipelineState> pipeline;
        hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline)); if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_HEAP_DESC heapDesc={}; heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        heapDesc.NumDescriptors=1; Com<ID3D12DescriptorHeap> rtv;
        hr=device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&rtv)); if(FAILED(hr)) return hr;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=16; desc.Height=maximumPoints; desc.DepthOrArraySize=desc.MipLevels=1;
        desc.SampleDesc.Count=1; desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
        desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        Com<ID3D12Resource> target,readback;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&target)); if(FAILED(hr)) return hr;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{}; UINT64 bytes=0;
        device->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&bytes);
        D3D12_RESOURCE_DESC buffer={}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width=bytes; buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;
        buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        heap.Type=D3D12_HEAP_TYPE_READBACK;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,
            D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)); if(FAILED(hr)) return hr;
        device->CreateRenderTargetView(target.Get(),nullptr,rtv->GetCPUDescriptorHandleForHeapStart());
        mRoot=std::move(root); mPipeline=std::move(pipeline); mRtv=std::move(rtv);
        mTarget=std::move(target); mReadback=std::move(readback); mFootprint=footprint; mBytes=bytes;
        return S_OK;
    }
    bool record(ID3D12GraphicsCommandList* list,ID3D12DescriptorHeap* textures,
        ID3D12DescriptorHeap* samplers,const std::vector<WaterShadowTapInputs>& points)
    {
        if(!list || !textures || !samplers || !mPipeline || points.empty() || points.size()>maximumPoints) return false;
        for(const auto& point:points) if(!validWaterShadowTapInputs(point)) return false;
        const auto barrier=[&](D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to) {
            D3D12_RESOURCE_BARRIER b={}; b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition={mTarget.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to}; list->ResourceBarrier(1,&b);
        };
        if(mCopied) barrier(D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        list->SetPipelineState(mPipeline.Get()); list->SetGraphicsRootSignature(mRoot.Get());
        ID3D12DescriptorHeap* heaps[]={textures,samplers}; list->SetDescriptorHeaps(2,heaps);
        list->SetGraphicsRootDescriptorTable(1,textures->GetGPUDescriptorHandleForHeapStart());
        list->SetGraphicsRootDescriptorTable(2,samplers->GetGPUDescriptorHandleForHeapStart());
        const auto rtv=mRtv->GetCPUDescriptorHandleForHeapStart(); const float clear[4]={};
        list->ClearRenderTargetView(rtv,clear,0,nullptr); list->OMSetRenderTargets(1,&rtv,FALSE,nullptr);
        D3D12_VIEWPORT viewport={0,0,16,static_cast<float>(maximumPoints),0,1}; list->RSSetViewports(1,&viewport);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        for(unsigned point=0;point<points.size();++point) for(unsigned tap=0;tap<16;++tap) {
            D3D12_RECT scissor={static_cast<LONG>(tap),static_cast<LONG>(point),
                static_cast<LONG>(tap+1),static_cast<LONG>(point+1)};
            list->RSSetScissorRects(1,&scissor);
            list->SetGraphicsRoot32BitConstants(0,4,points[point][tap].data(),0);
            list->DrawInstanced(3,1,0,0);
        }
        barrier(D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D12_TEXTURE_COPY_LOCATION from={},to={}; from.pResource=mTarget.Get();
        from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        to.pResource=mReadback.Get(); to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; to.PlacedFootprint=mFootprint;
        list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        mCount=static_cast<unsigned>(points.size()); mCopied=true; return true;
    }
    HRESULT copy(unsigned point,WaterShadowTapSamples& result) const
    {
        result={}; if(!mCopied || point>=mCount) return E_INVALIDARG;
        const void* mapped=nullptr; const D3D12_RANGE range={0,static_cast<SIZE_T>(mBytes)};
        HRESULT hr=mReadback->Map(0,&range,const_cast<void**>(&mapped)); if(FAILED(hr)) return hr;
        WaterShadowTapSamples candidate{};
        std::memcpy(candidate.data(),static_cast<const unsigned char*>(mapped)+mFootprint.Offset+
            std::size_t(point)*mFootprint.Footprint.RowPitch,sizeof(candidate));
        const D3D12_RANGE empty={0,0}; mReadback->Unmap(0,&empty);
        if(!validWaterShadowTapSamples(candidate)) return E_FAIL;
        result=candidate; return S_OK;
    }
};
}
