// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water.h"
#include <d3d12.h>
#include <wrl/client.h>

namespace firedodo_native
{
// One native pre-water checkpoint. The exclusion resource is owned at capture;
// color/depth are bound only after the caller has recorded opaque/pre-water
// alpha. All three resources have native top-left rows. State is a caller
// contract (D3D12 cannot query it): color RT, depth DEPTH_WRITE, exclusion PS_READ.
// A recording must retain this packet until its terminal queue fence retires.
class NativeWaterSceneInputs
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice;
    Com<ID3D12Resource> mColor,mDepth,mExclusion;
    Id mFrame=0,mRevision=0;
    Extent mExtent{},mCheckpointExtent{};
    bool mProbeCheckpoint=false;
    WaterSceneSampling mSampling{};

    bool resourceMatches(ID3D12Resource* resource,DXGI_FORMAT format,
        D3D12_RESOURCE_FLAGS required) const
    {
        if(!resource || !mDevice) return false;
        Com<ID3D12Device> device; Com<IUnknown> identity;
        if(FAILED(resource->GetDevice(IID_PPV_ARGS(&device))) || FAILED(device.As(&identity)) ||
            identity.Get()!=mDevice.Get()) return false;
        const auto d=resource->GetDesc();
        return d.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
            d.Width==mCheckpointExtent.width && d.Height==mCheckpointExtent.height &&
            d.DepthOrArraySize==1 && d.MipLevels==1 && d.SampleDesc.Count==1 &&
            d.SampleDesc.Quality==0 && d.Format==format &&
            (d.Flags&required)==required && !(d.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
    }
public:
    HRESULT capture(ID3D12Device* device,Id frame,Id revision,Extent extent,
        ID3D12Resource* exclusion,WaterSceneSampling sampling={})
    {
        *this={};
        if(!device || !frame || !revision || !extent.valid() || extent.width>4096 ||
            extent.height>4096 || !sampling.valid()) return E_INVALIDARG;
        NativeWaterSceneInputs candidate;
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&candidate.mDevice));
        if(FAILED(hr)) return hr;
        candidate.mFrame=frame; candidate.mRevision=revision;
        candidate.mExtent=candidate.mCheckpointExtent=extent; candidate.mSampling=sampling;
        if(!candidate.resourceMatches(exclusion,DXGI_FORMAT_R8_UNORM,
            D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)) return E_INVALIDARG;
        candidate.mExclusion=exclusion;
        *this=std::move(candidate); return S_OK;
    }
    // Cube source rendering retains its square auxiliary viewport while the
    // stock CopyDepth/exclusion checkpoints keep the independent main extent.
    // All resources are native; this does not rescale or import a CPU image.
    HRESULT captureProbeCheckpoint(ID3D12Device* device,Id frame,Id revision,
        Extent renderExtent,Extent checkpointExtent,ID3D12Resource* exclusion,
        WaterSceneSampling sampling={})
    {
        if(renderExtent.width!=renderExtent.height || renderExtent.width<256 ||
            renderExtent.width>2048 || (renderExtent.width&(renderExtent.width-1)))return E_INVALIDARG;
        NativeWaterSceneInputs candidate;
        HRESULT hr=candidate.capture(device,frame,revision,checkpointExtent,exclusion,sampling);
        if(FAILED(hr))return hr;
        candidate.mExtent=renderExtent;candidate.mProbeCheckpoint=true;
        *this=std::move(candidate);return S_OK;
    }
    bool ready() const { return mDevice && mFrame && mRevision && mExtent.valid() && mExclusion; }
    bool bound() const { return ready() && mColor && mDepth; }
    bool matchesDevice(ID3D12Device* device) const
    {
        if(!ready() || !device) return false;
        Com<IUnknown> identity;
        return SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity))) && identity.Get()==mDevice.Get();
    }
    HRESULT preflight(ID3D12Device* device,ID3D12Resource* color,ID3D12Resource* depth) const
    {
        if(!matchesDevice(device) || !color || !depth || color==depth ||
            color==mExclusion.Get() || depth==mExclusion.Get() ||
            (bound() && (color!=mColor.Get() || depth!=mDepth.Get())) ||
            !resourceMatches(color,DXGI_FORMAT_R16G16B16A16_FLOAT,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) ||
            !resourceMatches(depth,mProbeCheckpoint?DXGI_FORMAT_R24G8_TYPELESS:DXGI_FORMAT_R32_TYPELESS,
                D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL))
            return E_INVALIDARG;
        return S_OK;
    }
    HRESULT bind(ID3D12Device* device,ID3D12Resource* color,ID3D12Resource* depth)
    {
        const HRESULT hr=preflight(device,color,depth); if(FAILED(hr)) return hr;
        mColor=color; mDepth=depth; return S_OK;
    }
    Id frame() const { return mFrame; }
    Id revision() const { return mRevision; }
    Extent extent() const { return mExtent; }
    Extent checkpointExtent() const { return mCheckpointExtent; }
    bool probeCheckpoint() const { return mProbeCheckpoint; }
    DXGI_FORMAT depthSrvFormat() const { return mProbeCheckpoint?DXGI_FORMAT_R24_UNORM_X8_TYPELESS:DXGI_FORMAT_R32_FLOAT; }
    const WaterSceneSampling& sampling() const { return mSampling; }
    ID3D12Resource* color() const { return mColor.Get(); }
    ID3D12Resource* depth() const { return mDepth.Get(); }
    ID3D12Resource* exclusion() const { return mExclusion.Get(); }
    bool aliases(ID3D12Resource* resource) const
    { return resource && (resource==mColor.Get() || resource==mDepth.Get() || resource==mExclusion.Get()); }
};
}
