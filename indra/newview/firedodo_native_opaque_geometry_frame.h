// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_terrain_deferred_scene.h"
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <cstring>
#include <string>

namespace firedodo_native
{
namespace opaque_geometry_detail
{
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
constexpr auto shaderRead=static_cast<D3D12_RESOURCE_STATES>(
    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
inline bool sameDevice(ID3D12DeviceChild* object,IUnknown* expected)
{
    Com<ID3D12Device> device; Com<IUnknown> identity;
    return object && SUCCEEDED(object->GetDevice(IID_PPV_ARGS(&device))) &&
        SUCCEEDED(device.As(&identity)) && identity.Get()==expected;
}
inline void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
    D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
{
    D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
    list->ResourceBarrier(1,&barrier);
}
inline HRESULT compile(const char* source,const char* entry,const char* target,
    Com<ID3DBlob>& shader,std::string* diagnostic)
{
    Com<ID3DBlob> error;
    const HRESULT hr=D3DCompile(source,std::strlen(source),"native-opaque-geometry",nullptr,nullptr,
        entry,target,D3DCOMPILE_ENABLE_STRICTNESS,0,&shader,&error);
    if(FAILED(hr) && diagnostic && error) diagnostic->assign(
        static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
    return hr;
}
}

// The same opaque layer order as final composition, before any forward alpha,
// haze or water. Retain all inputs and choose the later layer on LEQUAL ties.
class OpaqueGeometryFrame
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline;
    Com<ID3D12DescriptorHeap> mInputs,mRtv,mDsv,mSrv;
    std::array<Com<ID3D12Resource>,18> mSources{};
    Com<ID3D12Resource> mNormal,mDepth;
    Com<ID3D12GraphicsCommandList> mList;
    Id mFrame=0; Extent mExtent;
    UINT mSrvStep=0;
    bool mAttempted=false,mValid=false;
public:
    static constexpr std::size_t maxLayers=9;
    OpaqueGeometryFrame()=default;
    OpaqueGeometryFrame(const OpaqueGeometryFrame&)=delete;
    OpaqueGeometryFrame& operator=(const OpaqueGeometryFrame&)=delete;
    OpaqueGeometryFrame(OpaqueGeometryFrame&&)=default;
    OpaqueGeometryFrame& operator=(OpaqueGeometryFrame&&)=default;
    bool valid() const { return mValid; }
    Id frame() const { return mFrame; }
    Extent extent() const { return mExtent; }
    ID3D12Resource* normal() const { return mValid?mNormal.Get():nullptr; }
    ID3D12Resource* depth() const { return mValid?mDepth.Get():nullptr; }
    D3D12_CPU_DESCRIPTOR_HANDLE cpuSrv(unsigned index) const
    {
        if(!mValid || index>=2) return {};
        auto result=mSrv->GetCPUDescriptorHandleForHeapStart();
        result.ptr+=SIZE_T(index)*mSrvStep;
        return result;
    }
    bool matchesDevice(ID3D12Device* device) const
    {
        Com<IUnknown> identity; return mValid && device &&
            SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity))) && identity.Get()==mDevice.Get();
    }
    std::array<Com<IUnknown>,28> retainDependencies() const
    {
        // A subsequent pass may outlive this CPU wrapper before submission.
        // Keep the merge's descriptors/PSO and every sampled bank alive too.
        std::array<Com<IUnknown>,28> result{};
        if(!mValid) return result;
        result[0]=mDevice; result[1]=mRoot; result[2]=mPipeline;
        result[3]=mInputs; result[4]=mRtv; result[5]=mDsv; result[6]=mSrv;
        result[7]=mNormal; result[8]=mDepth; result[9]=mList;
        for(unsigned index=0;index<18;++index) result[10+index]=mSources[index];
        return result;
    }
    HRESULT record(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const TerrainDeferredSceneFrame* const* layers,std::size_t count,std::string* diagnostic=nullptr)
    {
        using namespace opaque_geometry_detail;
        if(diagnostic) diagnostic->clear();
        if(mAttempted) return E_UNEXPECTED;
        if(!device || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
            !layers || !count || count>maxLayers || !layers[0] || !layers[0]->valid()) return E_INVALIDARG;
        Com<IUnknown> identity; HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&identity)); if(FAILED(hr)) return hr;
        if(!sameDevice(list,identity.Get())) return E_INVALIDARG;
        const Id frame=layers[0]->frame().number; const Extent extent=layers[0]->extent();
        if(frame==invalidCompletion) return E_INVALIDARG;
        for(std::size_t index=0;index<count;++index) {
            const auto* layer=layers[index];
            if(!layer || !layer->valid() || layer->frame().number!=frame ||
                layer->extent().width!=extent.width || layer->extent().height!=extent.height) return E_INVALIDARG;
            for(unsigned bank=0;bank<2;++bank) {
                auto* source=layer->resource(bank==0?2:3); if(!sameDevice(source,identity.Get())) return E_INVALIDARG;
                const auto desc=source->GetDesc();
                if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Width!=extent.width ||
                    desc.Height!=extent.height || desc.DepthOrArraySize!=1 || desc.MipLevels!=1 ||
                    desc.SampleDesc.Count!=1 || desc.SampleDesc.Quality!=0) return E_INVALIDARG;
                if(bank==0 && desc.Format!=DXGI_FORMAT_R16G16B16A16_UNORM &&
                    desc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT && desc.Format!=DXGI_FORMAT_R32G32B32A32_FLOAT)
                    return E_INVALIDARG;
                if(bank==1 && desc.Format!=DXGI_FORMAT_R32_TYPELESS) return E_INVALIDARG;
            }
        }
        mAttempted=true; OpaqueGeometryFrame candidate;
        candidate.mDevice=identity; candidate.mFrame=frame; candidate.mExtent=extent;
        constexpr const char* shader=R"(
Texture2D<float4> normalMap:register(t0);
Texture2D<float> depthMap:register(t1);
float4 vs(uint id:SV_VertexID):SV_Position {
    float2 p=float2((id<<1)&2,id&2); return float4(p*float2(2,-2)+float2(-1,1),0,1);
}
struct Result { float4 normal:SV_Target; float depth:SV_Depth; };
Result ps(float4 position:SV_Position) {
    int2 pixel=int2(position.xy); float depth=depthMap.Load(int3(pixel,0));
    if(depth>=1) discard;
    Result result; result.normal=normalMap.Load(int3(pixel,0)); result.depth=depth; return result;
})";
        Com<ID3DBlob> vertex,pixel,serialized,error;
        hr=compile(shader,"vs","vs_5_0",vertex,diagnostic); if(FAILED(hr)) return hr;
        hr=compile(shader,"ps","ps_5_0",pixel,diagnostic); if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,2,0,0,0};
        D3D12_ROOT_PARAMETER root={}; root.ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        root.DescriptorTable={1,&range}; root.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC rootDesc={1,&root,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        hr=D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) { if(diagnostic && error) diagnostic->assign(
            static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize()); return hr; }
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&candidate.mRoot));
        if(FAILED(hr)) return hr;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso={}; pso.pRootSignature=candidate.mRoot.Get();
        pso.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()}; pso.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        pso.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        pso.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; pso.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        pso.RasterizerState.DepthClipEnable=TRUE;
        pso.DepthStencilState.DepthEnable=TRUE; pso.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
        pso.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
        pso.SampleMask=UINT_MAX; pso.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pso.NumRenderTargets=1; pso.RTVFormats[0]=DXGI_FORMAT_R32G32B32A32_FLOAT;
        pso.DSVFormat=DXGI_FORMAT_D32_FLOAT; pso.SampleDesc.Count=1;
        hr=device->CreateGraphicsPipelineState(&pso,IID_PPV_ARGS(&candidate.mPipeline)); if(FAILED(hr)) return hr;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=extent.width; desc.Height=extent.height; desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE clear={}; clear.Format=desc.Format;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,&clear,
            IID_PPV_ARGS(&candidate.mNormal)); if(FAILED(hr)) return hr;
        desc.Format=DXGI_FORMAT_R32_TYPELESS; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        clear={}; clear.Format=DXGI_FORMAT_D32_FLOAT; clear.DepthStencil.Depth=1.f;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_DEPTH_WRITE,&clear,
            IID_PPV_ARGS(&candidate.mDepth)); if(FAILED(hr)) return hr;
        const auto makeHeap=[&](D3D12_DESCRIPTOR_HEAP_TYPE type,UINT size,bool visible,Com<ID3D12DescriptorHeap>& output) {
            D3D12_DESCRIPTOR_HEAP_DESC config={}; config.Type=type; config.NumDescriptors=size;
            config.Flags=visible?D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE:D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            return device->CreateDescriptorHeap(&config,IID_PPV_ARGS(&output));
        };
        hr=makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV,1,false,candidate.mRtv); if(FAILED(hr)) return hr;
        hr=makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE_DSV,1,false,candidate.mDsv); if(FAILED(hr)) return hr;
        hr=makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,static_cast<UINT>(2*count),true,candidate.mInputs); if(FAILED(hr)) return hr;
        hr=makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,2,false,candidate.mSrv); if(FAILED(hr)) return hr;
        const UINT stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        candidate.mSrvStep=stride;
        const auto rtv=candidate.mRtv->GetCPUDescriptorHandleForHeapStart(),dsv=candidate.mDsv->GetCPUDescriptorHandleForHeapStart();
        device->CreateRenderTargetView(candidate.mNormal.Get(),nullptr,rtv);
        D3D12_DEPTH_STENCIL_VIEW_DESC depthView={}; depthView.Format=DXGI_FORMAT_D32_FLOAT;
        depthView.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D; device->CreateDepthStencilView(candidate.mDepth.Get(),&depthView,dsv);
        D3D12_SHADER_RESOURCE_VIEW_DESC view={}; view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D; view.Texture2D.MipLevels=1;
        auto inputHandle=candidate.mInputs->GetCPUDescriptorHandleForHeapStart();
        for(std::size_t index=0;index<count;++index) for(unsigned bank=0;bank<2;++bank) {
            auto* source=layers[index]->resource(bank==0?2:3); candidate.mSources[2*index+bank]=source;
            view.Format=bank==0?source->GetDesc().Format:DXGI_FORMAT_R32_FLOAT;
            device->CreateShaderResourceView(source,&view,inputHandle); inputHandle.ptr+=stride;
        }
        auto outputHandle=candidate.mSrv->GetCPUDescriptorHandleForHeapStart();
        view.Format=DXGI_FORMAT_R32G32B32A32_FLOAT; device->CreateShaderResourceView(candidate.mNormal.Get(),&view,outputHandle);
        outputHandle.ptr+=stride; view.Format=DXGI_FORMAT_R32_FLOAT;
        device->CreateShaderResourceView(candidate.mDepth.Get(),&view,outputHandle);
        // All admission, allocation and compilation completes before commands.
        const float zero[4]={}; list->ClearRenderTargetView(rtv,zero,0,nullptr);
        list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1.f,0,0,nullptr);
        list->OMSetRenderTargets(1,&rtv,FALSE,&dsv); list->SetPipelineState(candidate.mPipeline.Get());
        list->SetGraphicsRootSignature(candidate.mRoot.Get());
        ID3D12DescriptorHeap* inputHeaps[]={candidate.mInputs.Get()}; list->SetDescriptorHeaps(1,inputHeaps);
        const D3D12_VIEWPORT viewport={0,0,float(extent.width),float(extent.height),0,1};
        const D3D12_RECT scissor={0,0,LONG(extent.width),LONG(extent.height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        auto gpu=candidate.mInputs->GetGPUDescriptorHandleForHeapStart();
        for(std::size_t index=0;index<count;++index) {
            list->SetGraphicsRootDescriptorTable(0,gpu); list->DrawInstanced(3,1,0,0); gpu.ptr+=2*UINT64(stride);
        }
        transition(list,candidate.mNormal.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,shaderRead);
        transition(list,candidate.mDepth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,shaderRead);
        candidate.mList=list; candidate.mAttempted=true; candidate.mValid=true;
        *this=std::move(candidate); return S_OK;
    }
};
}
