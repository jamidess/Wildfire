// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Resolve boundary for one native D3D12 whole-frame recording.
//
// The caller presents color, depth and motion in NON_PIXEL_SHADER_RESOURCE and
// resolved in UNORDERED_ACCESS. A resolver must leave all four resources in
// those same states. The surrounding scene owner retains barrier, pass,
// submission and retirement ownership; implementations only append resolve
// commands to the supplied DIRECT command list.
#pragma once
#include "firedodo_native_scene_preprocess.h"
#include "firedodo_native_targets.h"

namespace firedodo_native
{
class SceneResolver
{
public:
    virtual ~SceneResolver()=default;
    virtual HRESULT record(ID3D12GraphicsCommandList* list,Targets& targets,
        Config config,Frame frame,Id reservation)=0;
};

// Exact 1:1 reference resolve used by diagnostics and by the compatibility
// record overloads. It deliberately rejects scaling rather than silently
// substituting a spatial filter for a requested temporal resolve.
class CopySceneResolver final : public SceneResolver
{
    SceneColorPreprocessor mPreprocessor;
    bool mPrepare=false;
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER barrier={};
        barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
        list->ResourceBarrier(1,&barrier);
    }
public:
    HRESULT createPreprocessor(ID3D12Device* device,Extent extent,
        SceneColorPreparation preparation,float skyHdrScale=1.f)
    {
        if(mPrepare) return E_UNEXPECTED;
        const HRESULT hr=mPreprocessor.create(device,extent,preparation,skyHdrScale);
        if(SUCCEEDED(hr)) mPrepare=true;
        return hr;
    }

    HRESULT record(ID3D12GraphicsCommandList* list,Targets& targets,
        Config config,Frame frame,Id reservation) override
    {
        if(!list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !config.valid() ||
           !frame.valid() || config.render.width!=config.output.width ||
           config.render.height!=config.output.height || !targets.color ||
           !targets.depth || !targets.motion || !targets.resolved) return E_INVALIDARG;
        ID3D12Resource* source=targets.color.Get();
        ID3D12Resource* prepared=nullptr;
        HRESULT hr=S_OK;
        if(mPrepare)
        {
            hr=mPreprocessor.recordBefore(list,source,reservation,prepared);
            if(FAILED(hr)) return hr;
            source=prepared;
        }
        transition(list,source,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(list,targets.resolved.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
            D3D12_RESOURCE_STATE_COPY_DEST);
        list->CopyResource(targets.resolved.Get(),source);
        transition(list,source,D3D12_RESOURCE_STATE_COPY_SOURCE,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        transition(list,targets.resolved.Get(),D3D12_RESOURCE_STATE_COPY_DEST,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        if(prepared) hr=mPreprocessor.recordAfter(list,reservation,prepared);
        return hr;
    }

    bool preprocesses() const { return mPrepare; }
};
}
