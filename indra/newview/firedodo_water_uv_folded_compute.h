// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_water_optics.h"
#include "firedodo_native_shader_cache.h"
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace firedodo_native {
// Private native-only calculation. Owner must retire each command submission
// before prepare/copy/reuse. No GL values or comparison RGB enter this pass.
class WaterUvFoldedCompute {
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline;
    Com<ID3D12DescriptorHeap> mHeap;
    Com<ID3D12Resource> mOutput,mReadback;
    unsigned mWidth=0,mHeight=0;
    bool mShaderState=false;
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to) {
        D3D12_RESOURCE_BARRIER b={}; b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to}; list->ResourceBarrier(1,&b);
    }
public:
    ID3D12PipelineState* pipeline() const { return mPipeline.Get(); }
    D3D12_GPU_VIRTUAL_ADDRESS address() const { return mOutput?mOutput->GetGPUVirtualAddress():0; }
    bool matches(unsigned width,unsigned height) const { return mOutput && width==mWidth && height==mHeight; }
    HRESULT prepare(ID3D12Device* device,ID3D12Resource* warp,ID3D12Resource* depths,ID3D12Resource* scene=nullptr) {
        if(!device || !warp || !depths) return E_INVALIDARG;
        const auto a=warp->GetDesc(),b=depths->GetDesc();
        if(a.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || a.Format!=DXGI_FORMAT_R32G32B32A32_FLOAT ||
            !a.Width || !a.Height || a.Width>4096 || a.Height>4096 || a.SampleDesc.Count!=1 || a.MipLevels!=1 || a.DepthOrArraySize!=1 ||
            b.Dimension!=a.Dimension || b.Format!=a.Format || b.Width!=a.Width || b.Height!=a.Height ||
            b.SampleDesc.Count!=1 || b.MipLevels!=1 || b.DepthOrArraySize!=1) return E_INVALIDARG;
        if(scene) {
            const auto s=scene->GetDesc();
            if(s.Dimension!=a.Dimension || s.Format!=DXGI_FORMAT_R32_FLOAT || s.Width!=a.Width ||
                s.Height!=a.Height || s.SampleDesc.Count!=1 || s.MipLevels!=1 || s.DepthOrArraySize!=1) return E_INVALIDARG;
        }
        HRESULT hr=S_OK;
        if(!mPipeline) {
            const D3D12_DESCRIPTOR_RANGE ranges[]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,3,0,0,0},
                {D3D12_DESCRIPTOR_RANGE_TYPE_UAV,1,0,0,0}};
            D3D12_ROOT_PARAMETER roots[3]={};
            roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; roots[0].DescriptorTable={1,&ranges[0]};
            roots[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; roots[1].DescriptorTable={1,&ranges[1]};
            roots[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; roots[2].Constants={0,0,19};
            D3D12_ROOT_SIGNATURE_DESC desc={3,roots,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
            Com<ID3DBlob> serialized,error,shader; Com<ID3D12RootSignature> root; Com<ID3D12PipelineState> pipeline;
            hr=D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error); if(FAILED(hr)) return hr;
            hr=createCachedRootSignature(device,0,serialized->GetBufferPointer(),serialized->GetBufferSize(),&root); if(FAILED(hr)) return hr;
            const std::string source=std::string("#define WATER_WARP_FOLDED_RECONSTRUCTION 1\n")+nativeWaterOpticsShader()+R"(
Texture2D<float4> warpInput:register(t0);
Texture2D<float4> depthInput:register(t1);
Texture2D<float4> sceneDepthInput:register(t2);
RWByteAddressBuffer foldedOutput:register(u0);
cbuffer NativeFoldedExtent:register(b0) { row_major float4x4 inverseProjection; uint2 extent; uint floorDepth; };
[numthreads(8,8,1)] void cs(uint3 id:SV_DispatchThreadID) {
    if(any(id.xy>=extent)) return;
    float4 depths=depthInput.Load(int3(id.xy,0));
    float4 result=0;
    if(any(depths!=0)) {
        float2 uv=warpInput.Load(int3(id.xy,0)).xy;
        // Only captured POINT/CLAMP scene samplers are admitted by the owner.
        // UV is bottom-origin like the scene upload; MRT id is top-origin.
        precise float2 scaled=saturate(uv)*float2(extent);
        int2 texel=clamp(int2(floor(scaled)),int2(0,0),int2(extent)-1);
        float d=depths.z;
        if(floorDepth!=0) d=sceneDepthInput.Load(int3(texel,0)).x;
        result=float4(productionWaterFoldedWarpZ(uv,d,inverseProjection),d,float2(texel));
    }
    foldedOutput.Store4((id.x+id.y*extent.x)*16,asuint(result));
}
)";
            hr=D3DCompile(source.data(),source.size(),"native-water-uv-folded-compute",nullptr,nullptr,"cs","cs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&shader,&error);
            if(FAILED(hr)) return hr;
            D3D12_COMPUTE_PIPELINE_STATE_DESC state={}; state.pRootSignature=root.Get(); state.CS={shader->GetBufferPointer(),shader->GetBufferSize()};
            hr=createCachedComputePipelineState(device,state,&pipeline); if(FAILED(hr)) return hr;
            mRoot=std::move(root); mPipeline=std::move(pipeline);
        }
        if(!matches(static_cast<unsigned>(a.Width),a.Height)) {
            D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width=a.Width*a.Height*4*sizeof(float); desc.Height=1; desc.DepthOrArraySize=1; desc.MipLevels=1;
            desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
            Com<ID3D12Resource> output,readback; Com<ID3D12DescriptorHeap> descriptors;
            hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,nullptr,IID_PPV_ARGS(&output)); if(FAILED(hr)) return hr;
            heap.Type=D3D12_HEAP_TYPE_READBACK; desc.Flags=D3D12_RESOURCE_FLAG_NONE;
            hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)); if(FAILED(hr)) return hr;
            D3D12_DESCRIPTOR_HEAP_DESC hd={}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors=4; hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            hr=device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&descriptors)); if(FAILED(hr)) return hr;
            mOutput=std::move(output); mReadback=std::move(readback); mHeap=std::move(descriptors);
            mWidth=static_cast<unsigned>(a.Width); mHeight=a.Height; mShaderState=true;
        }
        auto handle=mHeap->GetCPUDescriptorHandleForHeapStart(); const auto step=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        D3D12_SHADER_RESOURCE_VIEW_DESC srv={}; srv.Format=a.Format; srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; srv.Texture2D.MipLevels=1;
        device->CreateShaderResourceView(warp,&srv,handle); handle.ptr+=step;
        device->CreateShaderResourceView(depths,&srv,handle); handle.ptr+=step;
        srv.Format=scene?DXGI_FORMAT_R32_FLOAT:a.Format;
        device->CreateShaderResourceView(scene?scene:depths,&srv,handle); handle.ptr+=step;
        D3D12_UNORDERED_ACCESS_VIEW_DESC uav={}; uav.Format=DXGI_FORMAT_R32_TYPELESS; uav.ViewDimension=D3D12_UAV_DIMENSION_BUFFER;
        uav.Buffer.NumElements=mWidth*mHeight*4; uav.Buffer.Flags=D3D12_BUFFER_UAV_FLAG_RAW;
        device->CreateUnorderedAccessView(mOutput.Get(),nullptr,&uav,handle); return S_OK;
    }
    bool record(ID3D12GraphicsCommandList* list,ID3D12Device* device,ID3D12Resource* warp,ID3D12Resource* depths,const std::array<float,16>& inverse,
        ID3D12Resource* scene=nullptr,bool floorDepth=false) {
        if(!list || !device || !mOutput || !warp || !depths || (floorDepth && !scene)) return false;
        transition(list,warp,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        transition(list,depths,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        if(scene) transition(list,scene,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        if(mShaderState) transition(list,mOutput.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        list->SetComputeRootSignature(mRoot.Get()); ID3D12DescriptorHeap* heaps[]={mHeap.Get()}; list->SetDescriptorHeaps(1,heaps);
        auto gpu=mHeap->GetGPUDescriptorHandleForHeapStart(); list->SetComputeRootDescriptorTable(0,gpu);
        gpu.ptr+=3*device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV); list->SetComputeRootDescriptorTable(1,gpu);
        std::array<std::uint32_t,19> constants{}; std::memcpy(constants.data(),inverse.data(),16*sizeof(float)); constants[16]=mWidth; constants[17]=mHeight; constants[18]=floorDepth?1u:0u;
        list->SetComputeRoot32BitConstants(2,19,constants.data(),0); list->Dispatch((mWidth+7)/8,(mHeight+7)/8,1);
        transition(list,mOutput.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
        list->CopyResource(mReadback.Get(),mOutput.Get());
        transition(list,mOutput.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        transition(list,warp,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(list,depths,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(scene) transition(list,scene,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        mShaderState=true; return true;
    }
    // Bottom-first CPU vector, like the existing full-frame MRT readbacks.
    HRESULT copy(std::vector<float>& result) const {
        result.clear(); if(!mReadback) return E_UNEXPECTED;
        std::vector<float> candidate(std::size_t(mWidth)*mHeight);
        void* mapped=nullptr; D3D12_RANGE range={0,std::size_t(mWidth)*mHeight*4*sizeof(float)};
        const HRESULT hr=mReadback->Map(0,&range,&mapped); if(FAILED(hr)) return hr;
        const auto* values=static_cast<const float*>(mapped);
        for(unsigned y=0;y<mHeight;++y) for(unsigned x=0;x<mWidth;++x)
            candidate[std::size_t(y)*mWidth+x]=values[(std::size_t(mHeight-1-y)*mWidth+x)*4];
        D3D12_RANGE empty={0,0}; mReadback->Unmap(0,&empty); result=std::move(candidate); return S_OK;
    }
    HRESULT copyEvidence(std::vector<std::array<float,4>>& result) const {
        result.clear(); if(!mReadback) return E_UNEXPECTED;
        std::vector<std::array<float,4>> candidate(std::size_t(mWidth)*mHeight);
        void* mapped=nullptr; D3D12_RANGE range={0,std::size_t(mWidth)*mHeight*4*sizeof(float)};
        const HRESULT hr=mReadback->Map(0,&range,&mapped); if(FAILED(hr)) return hr;
        for(unsigned y=0;y<mHeight;++y) std::memcpy(candidate.data()+std::size_t(y)*mWidth,
            static_cast<const std::array<float,4>*>(mapped)+std::size_t(mHeight-1-y)*mWidth,mWidth*4*sizeof(float));
        D3D12_RANGE empty={0,0}; mReadback->Unmap(0,&empty); result=std::move(candidate); return S_OK;
    }
};
}
