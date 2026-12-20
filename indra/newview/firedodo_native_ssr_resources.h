// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_ssr.h"
#include <d3d12.h>
#include <wrl/client.h>
#include <memory>
#include <string>
#include <utility>

namespace firedodo_native
{
// Immutable native scene copy recorded on the authoritative caller list.
// There is deliberately no queue, submit, fence, CPU image or OpenGL image
// import here. The caller publishes this owner only after that list retires.
class SsrSceneHistory
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice;
    Com<ID3D12Resource> mColor,mDepth,mSourceColor,mSourceDepth;
    Id mFrame=0;
    Extent mExtent;
    float mPreExposure=0;
    bool mRecorded=false;

    static bool stateValid(D3D12_RESOURCE_STATES state,const D3D12_RESOURCE_DESC& desc,bool depth)
    {
        if(state==D3D12_RESOURCE_STATE_COMMON || state==D3D12_RESOURCE_STATE_COPY_SOURCE ||
           state==D3D12_RESOURCE_STATE_COPY_DEST || state==D3D12_RESOURCE_STATE_GENERIC_READ) return true;
        if(state==D3D12_RESOURCE_STATE_RENDER_TARGET)
            return !depth && (desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)!=0;
        if(state==D3D12_RESOURCE_STATE_DEPTH_WRITE)
            return depth && (desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)!=0;
        constexpr auto reads=static_cast<unsigned>(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_DEPTH_READ|
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        const auto bits=static_cast<unsigned>(state);
        return bits && !(bits&~reads) &&
            (!(bits&D3D12_RESOURCE_STATE_DEPTH_READ) ||
                (depth && (desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)!=0));
    }
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
    {
        if(before==after) return;
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
        list->ResourceBarrier(1,&barrier);
    }
public:
    SsrSceneHistory()=default;
    SsrSceneHistory(const SsrSceneHistory&)=delete;
    SsrSceneHistory& operator=(const SsrSceneHistory&)=delete;
    static constexpr D3D12_RESOURCE_STATES readState=static_cast<D3D12_RESOURCE_STATES>(
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

    HRESULT record(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        ID3D12Resource* color,ID3D12Resource* depth,
        D3D12_RESOURCE_STATES colorBeforeState,D3D12_RESOURCE_STATES depthBeforeState,
        Id sourceFrame,Extent extent,float preExposure,std::string* diagnostics=nullptr)
    {
        if(diagnostics) diagnostics->clear();
        if(mRecorded || mColor || mDepth) return E_UNEXPECTED;
        const auto reject=[&](const char* reason)
        { if(diagnostics) *diagnostics=reason; return E_INVALIDARG; };
        if(!device || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
           !color || !depth || color==depth || !sourceFrame || sourceFrame==invalidCompletion ||
           !extent.valid() || !std::isfinite(preExposure) || preExposure<=0 ||
           !std::isfinite(1.f/preExposure)) return reject("ssr-history-source-identity");
        const auto colorDesc=color->GetDesc(),depthDesc=depth->GetDesc();
        const auto shape=[&](const D3D12_RESOURCE_DESC& desc)
        {
            return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
                desc.Width==extent.width && desc.Height==extent.height &&
                desc.DepthOrArraySize==1 && desc.MipLevels==1 && desc.SampleDesc.Count==1 &&
                desc.SampleDesc.Quality==0;
        };
        if(!shape(colorDesc) || !shape(depthDesc) || colorDesc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT ||
           (depthDesc.Format!=DXGI_FORMAT_R32_TYPELESS && depthDesc.Format!=DXGI_FORMAT_R32_FLOAT &&
            depthDesc.Format!=DXGI_FORMAT_D32_FLOAT) ||
           !stateValid(colorBeforeState,colorDesc,false) || !stateValid(depthBeforeState,depthDesc,true))
            return reject("ssr-history-format-extent-state");
        // Canonical source/list/device admission precedes either allocation.
        Com<IUnknown> identity,listIdentity,sourceIdentity;
        Com<ID3D12Device> listDevice,sourceDevice;
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&identity)); if(FAILED(hr)) return hr;
        hr=list->GetDevice(IID_PPV_ARGS(&listDevice)); if(FAILED(hr)) return hr;
        hr=listDevice.As(&listIdentity); if(FAILED(hr)) return hr;
        if(listIdentity.Get()!=identity.Get()) return reject("ssr-history-list-device");
        for(auto* resource:{color,depth})
        {
            sourceDevice.Reset(); sourceIdentity.Reset();
            hr=resource->GetDevice(IID_PPV_ARGS(&sourceDevice)); if(FAILED(hr)) return hr;
            hr=sourceDevice.As(&sourceIdentity); if(FAILED(hr)) return hr;
            if(sourceIdentity.Get()!=identity.Get()) return reject("ssr-history-source-device");
        }
        Com<ID3D12Resource> ownedColor,ownedDepth;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC copy={}; copy.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        copy.Width=extent.width; copy.Height=extent.height; copy.DepthOrArraySize=copy.MipLevels=1;
        copy.SampleDesc.Count=1; copy.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
        copy.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&copy,
            D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&ownedColor)); if(FAILED(hr)) return hr;
        copy.Format=DXGI_FORMAT_R32_TYPELESS;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&copy,
            D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&ownedDepth)); if(FAILED(hr)) return hr;
        // No fallible work or allocation follows the first recorded barrier.
        transition(list,color,colorBeforeState,D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(list,depth,depthBeforeState,D3D12_RESOURCE_STATE_COPY_SOURCE);
        list->CopyResource(ownedColor.Get(),color); list->CopyResource(ownedDepth.Get(),depth);
        transition(list,color,D3D12_RESOURCE_STATE_COPY_SOURCE,colorBeforeState);
        transition(list,depth,D3D12_RESOURCE_STATE_COPY_SOURCE,depthBeforeState);
        transition(list,ownedColor.Get(),D3D12_RESOURCE_STATE_COPY_DEST,readState);
        transition(list,ownedDepth.Get(),D3D12_RESOURCE_STATE_COPY_DEST,readState);
        mSourceColor=color; mSourceDepth=depth;
        mColor=std::move(ownedColor); mDepth=std::move(ownedDepth); mDevice=std::move(identity);
        mFrame=sourceFrame; mExtent=extent; mPreExposure=preExposure; mRecorded=true;
        return S_OK;
    }
    bool valid() const { return mRecorded && mDevice && mColor && mDepth && mFrame && mExtent.valid(); }
    bool matchesDevice(ID3D12Device* device) const
    {
        Com<IUnknown> identity;
        return valid() && device && SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity))) &&
            identity.Get()==mDevice.Get();
    }
    Id frame() const { return valid()?mFrame:0; }
    Extent extent() const { return valid()?mExtent:Extent{}; }
    float preExposure() const { return valid()?mPreExposure:0; }
    ID3D12Resource* color() const { return mColor.Get(); }
    ID3D12Resource* depth() const { return mDepth.Get(); }
};

struct SsrInput
{
    std::shared_ptr<const SsrSceneHistory> history;
    SsrParameters parameters;
    bool validFor(Id frame,Extent expectedExtent) const
    {
        return parameters.valid() && parameters.frame==frame &&
            parameters.extent.width==expectedExtent.width && parameters.extent.height==expectedExtent.height &&
            history && history->valid() && history->frame()<frame &&
            history->extent().width==expectedExtent.width && history->extent().height==expectedExtent.height;
    }
};

// One shared packing contract for production and private shader observers.
// Expected GLSL inputs are independently supplied by their original uniforms.
constexpr unsigned ssrConstantWords=576;
inline std::array<float,ssrConstantWords> ssrShaderConstants(const SsrInput* input)
{
    std::array<float,ssrConstantWords> result{};
    if(!input) return result;
    const auto& parameters=input->parameters;
    result[0]=1; result[1]=parameters.iterationCount; result[2]=parameters.rayStep;
    result[3]=parameters.distanceBias; result[4]=parameters.depthRejectBias;
    result[5]=parameters.glossySampleCount; result[6]=parameters.adaptiveStepMultiplier;
    result[7]=1.f/input->history->preExposure();
    result[8]=static_cast<float>(parameters.extent.width);
    result[9]=static_cast<float>(parameters.extent.height); result[10]=.1f;
    // Depth is explicitly sampled to keep all original projector samplers
    // inside SM5's 16-slot bank. Address in original GL texel coordinates,
    // then flip the addressed row, including exact point-filter boundaries.
    const auto policy=static_cast<unsigned>(parameters.depthWrapU) |
        (static_cast<unsigned>(parameters.depthWrapV)<<2) | (parameters.depthLinear?16u:0u) |
        (parameters.colorLinear?0u:32u) | (static_cast<unsigned>(parameters.colorWrapU)<<6) |
        (static_cast<unsigned>(parameters.colorWrapV)<<8);
    result[11]=static_cast<float>(policy);
    std::copy(parameters.projection.begin(),parameters.projection.end(),result.begin()+12);
    std::copy(parameters.inverseProjection.begin(),parameters.inverseProjection.end(),result.begin()+28);
    std::copy(parameters.inverseModelViewDelta.begin(),parameters.inverseModelViewDelta.end(),result.begin()+44);
    for(unsigned index=0;index<parameters.poisson.size();++index)
        std::copy(parameters.poisson[index].begin(),parameters.poisson[index].end(),result.begin()+60+index*4);
    return result;
}
}
