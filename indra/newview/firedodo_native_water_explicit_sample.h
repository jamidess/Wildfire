// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_wave_probe.h"
#include "firedodo_water_depth_probe.h"
#include "firedodo_water_projection_probe.h"
#include "firedodo_native_water_optics.h"
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <vector>
#include <cstring>
#include <string>
#include <string>

namespace firedodo_native
{
// Tiny private 3x17 raster control, using the renderer's already owned normal
// SRV/sampler. No new normal texture, scene target, geometry or implicit LOD.
// The caller owns submission/retirement and must not map before fence completion.
class WaterExplicitSampleProbe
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
    bool mDepth=false;
    bool mProjection=false;
    bool mFoldedProjection=false;
public:
    static constexpr unsigned maximumPoints=17;
    ID3D12PipelineState* pipeline() const { return mPipeline.Get(); }
    HRESULT create(ID3D12Device* device,bool depth=false,bool projection=false,bool foldedProjection=false)
    {
        if(mPipeline) return mDepth==depth && mProjection==projection && mFoldedProjection==foldedProjection?S_OK:E_INVALIDARG;
        if(!device || (depth && projection) || (foldedProjection && !projection)) return E_INVALIDARG;
        const char* shader=R"(
cbuffer Control : register(b0) { float4 inputs[3]; };
Texture2D<float4> normalMap : register(t0);
SamplerState normalSampler : register(s0);
float4 vs(uint id:SV_VertexID):SV_Position {
    float2 uv=float2((id<<1)&2,id&2); return float4(uv*float2(2,-2)+float2(-1,1),0,1); }
float4 ps(float4 position:SV_Position):SV_Target0 {
    uint wave=min((uint)position.x,2u);
    return float4(normalMap.SampleLevel(normalSampler,inputs[wave].xy,inputs[wave].z).rgb*2-1,1); }
)";
        const char* depthShader=R"(
cbuffer Control : register(b0) { float4 inputs[3]; };
Texture2D<float> depthMap : register(t3);
SamplerState depthSampler : register(s5);
float4 vs(uint id:SV_VertexID):SV_Position {
    float2 uv=float2((id<<1)&2,id&2); return float4(uv*float2(2,-2)+float2(-1,1),0,1); }
float4 ps(float4 position:SV_Position):SV_Target0 {
    uint column=min((uint)position.x,2u);
    return float4(depthMap.SampleLevel(depthSampler,inputs[column].xy,0),
        depthMap.Load(int3((int2)inputs[column].zw,0)),0,1); }
)";
        if(depth) shader=depthShader;
        const std::string projectionShader=std::string(R"(
cbuffer Control : register(b0) { float4 inputs[3]; row_major float4x4 inverseProjection; };
)")+nativeWaterOpticsShader()+R"(
float4 vs(uint id:SV_VertexID):SV_Position {
    float2 uv=float2((id<<1)&2,id&2); return float4(uv*float2(2,-2)+float2(-1,1),0,1); }
float4 ps(float4 position:SV_Position):SV_Target0 {
    uint column=min((uint)position.x,2u); float4 input=inputs[column];
    float3 ndc=input.xyz*2-1; float4 homogeneous=mul(inverseProjection,float4(ndc,1));
#ifdef WATER_WARP_FOLDED_RECONSTRUCTION
    float2 zw=productionWaterFoldedWarpZW(input.xy,input.z,inverseProjection);
    return float4(ndc.z,zw,zw.x/zw.y);
#else
    return float4(ndc.z,homogeneous.zw,productionWaterReconstruct(input.xy,input.z,inverseProjection).z);
#endif
}
)";
        if(projection) shader=projectionShader.c_str();
        const D3D_SHADER_MACRO foldedMacros[]={{"WATER_WARP_FOLDED_RECONSTRUCTION","1"},{nullptr,nullptr}};
        const auto* defines=foldedProjection?foldedMacros:nullptr;
        Com<ID3DBlob> vertex,pixel,serialized,error;
        HRESULT hr=D3DCompile(shader,std::strlen(shader),"water-explicit-normal",defines,nullptr,
            "vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error);
        if(FAILED(hr)) return hr;
        hr=D3DCompile(shader,std::strlen(shader),"water-explicit-normal",defines,nullptr,
            "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);
        if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,0,0,0}};
        if(depth) { ranges[0].BaseShaderRegister=3; ranges[0].OffsetInDescriptorsFromTableStart=3;
            ranges[1].BaseShaderRegister=5; ranges[1].OffsetInDescriptorsFromTableStart=5; }
        D3D12_ROOT_PARAMETER roots[3]={};
        roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        roots[0].Constants={0,0,projection?28u:12u}; roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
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
        desc.Width=3; desc.Height=maximumPoints; desc.DepthOrArraySize=desc.MipLevels=1;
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
        mDepth=depth;
        mProjection=projection;
        mFoldedProjection=foldedProjection;
        return S_OK;
    }
    bool record(ID3D12GraphicsCommandList* list,ID3D12DescriptorHeap* textures,
        ID3D12DescriptorHeap* samplers,const std::vector<WaterExplicitInputs>& points,
        unsigned width=0,unsigned height=0,const std::array<float,16>* inverseProjection=nullptr)
    {
        if(!list || !textures || !samplers || !mPipeline || points.empty() || points.size()>maximumPoints)
            return false;
        for(const auto& point:points)
            if(mProjection?!validWaterProjectionInputs(point):
                (mDepth?!validWaterDepthInputs(point,width,height):!validWaterExplicitPacket(point))) return false;
        if(mProjection) {
            if(!inverseProjection) return false;
            for(float value:*inverseProjection) if(!std::isfinite(value)) return false;
        }
        const auto barrier=[&](D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to) {
            D3D12_RESOURCE_BARRIER b={}; b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition={mTarget.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to}; list->ResourceBarrier(1,&b);
        };
        if(mCopied) barrier(D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        list->SetPipelineState(mPipeline.Get()); list->SetGraphicsRootSignature(mRoot.Get());
        ID3D12DescriptorHeap* heaps[]={textures,samplers}; list->SetDescriptorHeaps(2,heaps);
        list->SetGraphicsRootDescriptorTable(1,textures->GetGPUDescriptorHandleForHeapStart());
        list->SetGraphicsRootDescriptorTable(2,samplers->GetGPUDescriptorHandleForHeapStart());
        if(mProjection) list->SetGraphicsRoot32BitConstants(0,16,inverseProjection->data(),12);
        const auto rtv=mRtv->GetCPUDescriptorHandleForHeapStart(); const float clear[4]={};
        list->ClearRenderTargetView(rtv,clear,0,nullptr); list->OMSetRenderTargets(1,&rtv,FALSE,nullptr);
        D3D12_VIEWPORT viewport={0,0,3,static_cast<float>(maximumPoints),0,1}; list->RSSetViewports(1,&viewport);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        for(unsigned point=0;point<points.size();++point) {
            D3D12_RECT scissor={0,static_cast<LONG>(point),3,static_cast<LONG>(point+1)};
            list->RSSetScissorRects(1,&scissor);
            list->SetGraphicsRoot32BitConstants(0,12,points[point].data(),0); list->DrawInstanced(3,1,0,0);
        }
        barrier(D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D12_TEXTURE_COPY_LOCATION from={},to={}; from.pResource=mTarget.Get();
        from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        to.pResource=mReadback.Get(); to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; to.PlacedFootprint=mFootprint;
        list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        mCount=static_cast<unsigned>(points.size()); mCopied=true; return true;
    }
    HRESULT copy(unsigned point,WaterExplicitSamples& result) const
    {
        result={}; if(!mCopied || point>=mCount) return E_INVALIDARG;
        const void* mapped=nullptr; const D3D12_RANGE range={0,static_cast<SIZE_T>(mBytes)};
        HRESULT hr=mReadback->Map(0,&range,const_cast<void**>(&mapped)); if(FAILED(hr)) return hr;
        WaterExplicitSamples candidate{};
        std::memcpy(candidate.data(),static_cast<const unsigned char*>(mapped)+mFootprint.Offset+
            std::size_t(point)*mFootprint.Footprint.RowPitch,sizeof(candidate));
        const D3D12_RANGE empty={0,0}; mReadback->Unmap(0,&empty);
        if(mProjection?!validWaterProjectionSamples(candidate):
            (mDepth?!validWaterDepthSamples(candidate):!validWaterExplicitPacket(candidate))) return E_FAIL;
        result=candidate; return S_OK;
    }
};
}
