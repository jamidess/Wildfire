// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_reflection_probe_gpu_lease.h"
#include "firedodo_native_water_probe_resources.h"

namespace firedodo_native
{
// An explicit choice between the existing CPU upload and a producer-minted
// immutable native cube. Both retain their dependencies through the consumer
// fence; retire() releases upload staging, never the native image lease.
class ReflectionProbeCubeInput
{
    WaterProbeTextureUpload mCpu;
    ReflectionProbeNativeCube mNative;
    bool mAttempted=false,mRecorded=false;
public:
    ReflectionProbeCubeInput()=default;
    ReflectionProbeCubeInput(const ReflectionProbeCubeInput&)=delete;
    ReflectionProbeCubeInput& operator=(const ReflectionProbeCubeInput&)=delete;
    ReflectionProbeCubeInput(ReflectionProbeCubeInput&&)=default;
    ReflectionProbeCubeInput& operator=(ReflectionProbeCubeInput&&)=default;
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    bool ready() const { return mNative.valid() || mCpu.ready(); }
    bool native() const { return mNative.valid(); }
    bool stagingHeld() const { return !native() && mCpu.ready(); }
    ID3D12Resource* texture() const { return native()?mNative.resource():mCpu.texture(); }
    bool aliases(ID3D12Resource* resource) const { return resource && resource==texture(); }
    HRESULT create(ID3D12Device* device,const WaterProbeSnapshot& source)
    {
        if(mAttempted) return E_UNEXPECTED;
        if(!device || !source.ready()) return E_INVALIDARG;
        mAttempted=true;
        const HRESULT hr=mCpu.create(device,source);
        if(SUCCEEDED(hr)) srv=mCpu.srv;
        return hr;
    }
    HRESULT create(ID3D12Device* device,const ReflectionProbeNativeCube& source)
    {
        if(mAttempted) return E_UNEXPECTED;
        if(!source.matchesDevice(device)) return E_INVALIDARG;
        mAttempted=true; mNative=source; srv=source.srv(); return S_OK;
    }
    bool record(ID3D12GraphicsCommandList* list)
    {
        if(!ready() || !list || mRecorded) return false;
        if(native())
        {
            Microsoft::WRL::ComPtr<ID3D12Device> device;
            if(list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
                FAILED(list->GetDevice(IID_PPV_ARGS(&device))) || !mNative.matchesDevice(device.Get())) return false;
        }
        else if(!mCpu.record(list)) return false;
        mRecorded=true; return true;
    }
    void retire() { if(!native()) mCpu.retire(); }
};
}
