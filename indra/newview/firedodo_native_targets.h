// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// D3D12-only texture ownership for one immutable offscreen frame generation.
// Caller must retain this object until every submitted consumer has retired.
#pragma once
#include "firedodo_native_frame.h"
#include <d3d12.h>
#include <wrl/client.h>

namespace firedodo_native
{
struct Targets
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> color, depth, motion, resolved, finalColor;
    Targets()=default;
    Targets(const Targets&)=delete;
    Targets& operator=(const Targets&)=delete;
    // No replace/resize API: allocate a new owner only after draining the old
    // generation. Partial allocation failure leaves this owner empty.
    HRESULT create(ID3D12Device* device, Config config, bool withOptimizedClearValues = false)
    {
        if (!device || !config.valid() || color || depth || motion || resolved || finalColor)
            return E_INVALIDARG;
        Com<ID3D12Resource> c,d,m,r,f;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        auto make=[&](Extent size, DXGI_FORMAT format, D3D12_RESOURCE_FLAGS flags,
                      D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* clearVal,
                      Com<ID3D12Resource>& output) {
            D3D12_RESOURCE_DESC desc={};
            desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width=size.width; desc.Height=size.height;
            desc.DepthOrArraySize=1; desc.MipLevels=1; desc.Format=format;
            desc.SampleDesc.Count=1; desc.Flags=flags;
            return device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                state,clearVal,IID_PPV_ARGS(output.GetAddressOf()));
        };
        D3D12_CLEAR_VALUE colorClear{};
        colorClear.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        colorClear.Color[3]=1.0f;
        D3D12_CLEAR_VALUE depthClear{};
        depthClear.Format=DXGI_FORMAT_D32_FLOAT;
        depthClear.DepthStencil.Depth=1.0f;
        depthClear.DepthStencil.Stencil=0;
        D3D12_CLEAR_VALUE motionClear{};
        motionClear.Format=DXGI_FORMAT_R32G32_FLOAT;
        D3D12_CLEAR_VALUE finalClear{};
        finalClear.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        finalClear.Color[0]=0.05f;
        finalClear.Color[1]=0.07f;
        finalClear.Color[2]=0.12f;
        finalClear.Color[3]=1.0f;
        HRESULT hr=make(config.render,DXGI_FORMAT_R16G16B16A16_FLOAT,
            D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,D3D12_RESOURCE_STATE_RENDER_TARGET,
            withOptimizedClearValues ? &colorClear : nullptr,c);
        if (FAILED(hr)) return hr;
        hr=make(config.render,DXGI_FORMAT_R32_TYPELESS,D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL,
            D3D12_RESOURCE_STATE_DEPTH_WRITE,
            withOptimizedClearValues ? &depthClear : nullptr,d);
        if (FAILED(hr)) return hr;
        hr=make(config.render,DXGI_FORMAT_R32G32_FLOAT,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
            D3D12_RESOURCE_STATE_RENDER_TARGET,
            withOptimizedClearValues ? &motionClear : nullptr,m);
        if (FAILED(hr)) return hr;
        hr=make(config.output,DXGI_FORMAT_R16G16B16A16_FLOAT,D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,r);
        if (FAILED(hr)) return hr;
        hr=make(config.output,DXGI_FORMAT_R16G16B16A16_FLOAT,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
            D3D12_RESOURCE_STATE_RENDER_TARGET,
            withOptimizedClearValues ? &finalClear : nullptr,f);
        if (FAILED(hr)) return hr;
        color=std::move(c); depth=std::move(d); motion=std::move(m);
        resolved=std::move(r); finalColor=std::move(f);
        return S_OK;
    }
};
}
