// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water_exclusion.h"
#include "firedodo_native_shader_cache.h"
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstring>
#include <string>

namespace firedodo_native
{
namespace water_exclusion_detail
{
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
inline bool sameDevice(ID3D12DeviceChild* object,IUnknown* expected)
{
    Com<ID3D12Device> device; Com<IUnknown> identity;
    return object && SUCCEEDED(object->GetDevice(IID_PPV_ARGS(&device))) &&
        SUCCEEDED(device.As(&identity)) && identity.Get()==expected;
}
inline HRESULT buffer(ID3D12Device* device,UINT64 bytes,const void* data,Com<ID3D12Resource>& result)
{
    D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width=bytes;
    desc.Height=desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
        D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&result));
    if(FAILED(hr)) return hr;
    void* mapped=nullptr; D3D12_RANGE read={0,0}; hr=result->Map(0,&read,&mapped);
    if(FAILED(hr)) return hr;
    std::memcpy(mapped,data,static_cast<std::size_t>(bytes)); result->Unmap(0,nullptr); return S_OK;
}
inline void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
    D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
{
    D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
    list->ResourceBarrier(1,&barrier);
}
inline const char* shader()
{
    return R"hlsl(
cbuffer Draw : register(b0) { row_major float4x4 clipMatrix; float4 color; };
float4 vs(float3 position : POSITION) : SV_Position { return mul(clipMatrix,float4(position,1)); }
float ps() : SV_Target0 { return color.x; }
)hlsl";
}
}

// One immutable, independently cleared water-exclusion mask. Recording uses
// only the caller's list: no queue, submission, wait or scene-image import.
// Keep this owner through the final consumer fence, not just mask recording.
class WaterExclusionRenderer
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Device> mDevice;
    Com<IUnknown> mDeviceIdentity;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12DescriptorHeap> mRtv,mDsv,mSrv;
    Com<ID3D12Resource> mMask,mDepth,mVertices,mIndices,mConstants;
    Com<ID3D12GraphicsCommandList> mList;
    struct Pipeline { WaterExclusionDrawState state; Com<ID3D12PipelineState> value; };
    std::vector<Pipeline> mPipelines;
    std::vector<unsigned> mDrawPipelines;
    std::vector<WaterExclusionDraw> mDraws;
    GrassIdentity mIdentity;
    Extent mExtent;
    D3D12_VERTEX_BUFFER_VIEW mVertexView{};
    D3D12_INDEX_BUFFER_VIEW mIndexView{};
    bool mAttempted=false,mCreated=false,mRecorded=false;
    static bool samePipeline(const WaterExclusionDrawState& a,const WaterExclusionDrawState& b)
    {
        return a.depthTest==b.depthTest && a.depthWrite==b.depthWrite && a.depthFunction==b.depthFunction &&
            a.depthClamp==b.depthClamp && a.cullEnabled==b.cullEnabled && a.cullFace==b.cullFace && a.frontFace==b.frontFace;
    }
    HRESULT createInternal(ID3D12Device* device,const WaterExclusionSnapshot& snapshot,std::string* diagnostics)
    {
        using namespace water_exclusion_detail;
        mDevice=device; HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&mDeviceIdentity)); if(FAILED(hr)) return hr;
        mIdentity=snapshot.identity(); mExtent=snapshot.extent(); mDraws=snapshot.draws();
        Com<ID3DBlob> vertex,pixel,error,serialized;
        const auto compile=[&](const char* entry,const char* target,Com<ID3DBlob>& result) {
            const HRESULT value=D3DCompile(shader(),std::strlen(shader()),"native-water-exclusion",nullptr,nullptr,
                entry,target,D3DCOMPILE_ENABLE_STRICTNESS,0,&result,&error);
            if(FAILED(value) && diagnostics && error) diagnostics->assign(
                static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
            return value;
        };
        hr=compile("vs","vs_5_0",vertex); if(FAILED(hr)) return hr;
        hr=compile("ps","ps_5_0",pixel); if(FAILED(hr)) return hr;
        D3D12_ROOT_PARAMETER parameter={}; parameter.ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
        parameter.Descriptor={0,0}; parameter.ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        D3D12_ROOT_SIGNATURE_DESC root={1,&parameter,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) { if(diagnostics && error) diagnostics->assign(
            static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize()); return hr; }
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&mRoot));
        if(FAILED(hr)) return hr;
        const D3D12_INPUT_ELEMENT_DESC input={"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0};
        for(const auto& draw:mDraws)
        {
            unsigned index=0;
            for(;index<mPipelines.size();++index) if(samePipeline(draw.state,mPipelines[index].state)) break;
            if(index==mPipelines.size())
            {
                if(mPipelines.size()>=64) return E_INVALIDARG;
                const auto& state=draw.state; D3D12_GRAPHICS_PIPELINE_STATE_DESC desc={};
                desc.pRootSignature=mRoot.Get(); desc.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
                desc.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()}; desc.InputLayout={&input,1};
                desc.SampleMask=UINT_MAX; desc.SampleDesc.Count=1;
                desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                desc.NumRenderTargets=1; desc.RTVFormats[0]=DXGI_FORMAT_R8_UNORM; desc.DSVFormat=DXGI_FORMAT_D32_FLOAT;
                desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
                desc.RasterizerState.DepthClipEnable=state.depthClamp?FALSE:TRUE;
                desc.RasterizerState.FrontCounterClockwise=state.frontFace==0x0901?TRUE:FALSE;
                desc.RasterizerState.CullMode=!state.cullEnabled || state.cullFace==0x0408?D3D12_CULL_MODE_NONE:
                    state.cullFace==0x0405?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT;
                desc.DepthStencilState.DepthEnable=state.depthTest;
                desc.DepthStencilState.DepthWriteMask=state.depthTest && state.depthWrite?D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;
                desc.DepthStencilState.DepthFunc=static_cast<D3D12_COMPARISON_FUNC>(state.depthFunction-0x0200+1);
                auto& blend=desc.BlendState.RenderTarget[0]; blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_RED;
                blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE; blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;
                blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD; blend.LogicOp=D3D12_LOGIC_OP_NOOP;
                Pipeline pipeline; pipeline.state=state;
                hr=device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&pipeline.value)); if(FAILED(hr)) return hr;
                mPipelines.push_back(std::move(pipeline));
            }
            mDrawPipelines.push_back(index);
        }
        if(!mDraws.empty())
        {
            const auto vertexBytes=snapshot.vertices().size()*sizeof(WaterExclusionVertex),indexBytes=snapshot.indices().size()*sizeof(std::uint32_t);
            hr=buffer(device,vertexBytes,snapshot.vertices().data(),mVertices); if(FAILED(hr)) return hr;
            hr=buffer(device,indexBytes,snapshot.indices().data(),mIndices); if(FAILED(hr)) return hr;
            mVertexView={mVertices->GetGPUVirtualAddress(),static_cast<UINT>(vertexBytes),sizeof(WaterExclusionVertex)};
            mIndexView={mIndices->GetGPUVirtualAddress(),static_cast<UINT>(indexBytes),DXGI_FORMAT_R32_UINT};
            std::vector<std::uint8_t> constants(mDraws.size()*256);
            for(std::size_t draw=0;draw<mDraws.size();++draw)
            {
                std::array<float,20> values{}; std::copy(mDraws[draw].state.modelViewProjection.begin(),
                    mDraws[draw].state.modelViewProjection.end(),values.begin()); values[16]=mDraws[draw].state.value;
                std::memcpy(constants.data()+draw*256,values.data(),sizeof(values));
            }
            hr=buffer(device,constants.size(),constants.data(),mConstants); if(FAILED(hr)) return hr;
        }
        D3D12_DESCRIPTOR_HEAP_DESC heapDesc={}; heapDesc.NumDescriptors=1; heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        hr=device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&mRtv)); if(FAILED(hr)) return hr;
        heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        hr=device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&mDsv)); if(FAILED(hr)) return hr;
        heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        hr=device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&mSrv)); if(FAILED(hr)) return hr;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; desc.Width=mExtent.width;
        desc.Height=mExtent.height; desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R8_UNORM; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE clear={}; clear.Format=DXGI_FORMAT_R8_UNORM; clear.Color[0]=clear.Color[1]=clear.Color[2]=clear.Color[3]=1;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,&clear,IID_PPV_ARGS(&mMask));
        if(FAILED(hr)) return hr;
        desc.Format=DXGI_FORMAT_R32_TYPELESS; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        clear={}; clear.Format=DXGI_FORMAT_D32_FLOAT; clear.DepthStencil.Depth=1;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_DEPTH_WRITE,&clear,IID_PPV_ARGS(&mDepth));
        if(FAILED(hr)) return hr;
        device->CreateRenderTargetView(mMask.Get(),nullptr,mRtv->GetCPUDescriptorHandleForHeapStart());
        D3D12_DEPTH_STENCIL_VIEW_DESC dsv={}; dsv.Format=DXGI_FORMAT_D32_FLOAT; dsv.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(mDepth.Get(),&dsv,mDsv->GetCPUDescriptorHandleForHeapStart());
        D3D12_SHADER_RESOURCE_VIEW_DESC srv={}; srv.Format=DXGI_FORMAT_R8_UNORM; srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; srv.Texture2D.MipLevels=1;
        device->CreateShaderResourceView(mMask.Get(),&srv,mSrv->GetCPUDescriptorHandleForHeapStart());
        return S_OK;
    }
public:
    HRESULT create(ID3D12Device* device,const WaterExclusionSnapshot& snapshot,std::string* diagnostics=nullptr)
    {
        if(mAttempted || !device || !snapshot.ready()) return E_INVALIDARG;
        mAttempted=true;
        try { const HRESULT hr=createInternal(device,snapshot,diagnostics); mCreated=SUCCEEDED(hr); return hr; }
        catch(...) { if(diagnostics) *diagnostics="water-exclusion-allocation"; return E_OUTOFMEMORY; }
    }
    HRESULT record(ID3D12Device* device,ID3D12GraphicsCommandList* list)
    {
        using namespace water_exclusion_detail;
        if(!mCreated || mRecorded || !matchesDevice(device) || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
           !sameDevice(list,mDeviceIdentity.Get())) return E_INVALIDARG;
        const auto rtv=mRtv->GetCPUDescriptorHandleForHeapStart(),dsv=mDsv->GetCPUDescriptorHandleForHeapStart();
        const float white[4]={1,1,1,1}; list->ClearRenderTargetView(rtv,white,0,nullptr);
        list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
        list->OMSetRenderTargets(1,&rtv,FALSE,&dsv);
        const D3D12_VIEWPORT viewport={0,0,float(mExtent.width),float(mExtent.height),0,1};
        const D3D12_RECT scissor={0,0,LONG(mExtent.width),LONG(mExtent.height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        list->SetGraphicsRootSignature(mRoot.Get()); list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        if(!mDraws.empty()) { list->IASetVertexBuffers(0,1,&mVertexView); list->IASetIndexBuffer(&mIndexView); }
        for(std::size_t draw=0;draw<mDraws.size();++draw)
        {
            const auto& source=mDraws[draw];
            if(source.state.cullEnabled && source.state.cullFace==0x0408) continue; // GL_FRONT_AND_BACK has no fill coverage.
            list->SetPipelineState(mPipelines[mDrawPipelines[draw]].value.Get());
            list->SetGraphicsRootConstantBufferView(0,mConstants->GetGPUVirtualAddress()+draw*256);
            list->DrawIndexedInstanced(source.indexCount,1,source.firstIndex,static_cast<INT>(source.firstVertex),0);
        }
        transition(list,mMask.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        transition(list,mDepth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        mList=list; mRecorded=true; return S_OK;
    }
    HRESULT record(ID3D12GraphicsCommandList* list) { return record(mDevice.Get(),list); }
    bool ready() const { return mCreated; }
    bool recorded() const { return mRecorded; }
    Id frame() const { return mIdentity.frame; }
    std::size_t drawCount() const { return mDraws.size(); }
    Extent extent() const { return mExtent; }
    bool matchesDevice(ID3D12Device* device) const
    {
        Com<IUnknown> identity; return device && SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity))) && identity.Get()==mDeviceIdentity.Get();
    }
    ID3D12Resource* texture() const { return mCreated?mMask.Get():nullptr; }
    ID3D12Resource* depthOutput() const { return mCreated?mDepth.Get():nullptr; }
    D3D12_CPU_DESCRIPTOR_HANDLE cpuSrv() const { return mCreated?mSrv->GetCPUDescriptorHandleForHeapStart():D3D12_CPU_DESCRIPTOR_HANDLE{}; }
};
}
