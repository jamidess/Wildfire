// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_pbr_probe.h"
#include "firedodo_native_alpha_probe_resources.h"
#include "firedodo_native_water_probe_resources.h"

namespace firedodo_native
{
// No queue or private submission. The containing immutable material recorder
// retains all default/local/irradiance staging and the volume until retirement.
class PbrProbeResources
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice;
    AlphaProbeResources mAmbient;
    WaterProbeTextureUpload mDefaultRadiance;
    WaterProbeArrayTextureUpload mLocalRadiance;
    bool mRecorded=false;
public:
    PbrProbeResources()=default;
    PbrProbeResources(const PbrProbeResources&)=delete;
    PbrProbeResources& operator=(const PbrProbeResources&)=delete;
    bool ready() const { return mDevice && mAmbient.ready() && mDefaultRadiance.ready() && mLocalRadiance.ready(); }
    bool localRadianceEmpty() const { return mLocalRadiance.emptyValidated(); }
    ID3D12Resource* defaultRadiance() const { return mDefaultRadiance.texture(); }
    ID3D12Resource* localRadiance() const { return mLocalRadiance.texture(); }
    ID3D12Resource* irradiance() const { return mAmbient.irradiance(); }
    ID3D12Resource* volume() const { return mAmbient.volume(); }
    const D3D12_SHADER_RESOURCE_VIEW_DESC& defaultRadianceSrv() const { return mDefaultRadiance.srv; }
    const D3D12_SHADER_RESOURCE_VIEW_DESC& localRadianceSrv() const { return mLocalRadiance.srv; }
    const D3D12_SHADER_RESOURCE_VIEW_DESC& irradianceSrv() const { return mAmbient.irradianceSrv; }
    const D3D12_SHADER_RESOURCE_VIEW_DESC& volumeSrv() const { return mAmbient.volumeSrv; }
    HRESULT create(ID3D12Device* device,const PbrProbeSnapshot& source)
    {
        if(mAmbient.ready() || mDefaultRadiance.ready() || mLocalRadiance.ready()) return E_UNEXPECTED;
        if(!device || !source.ready()) return E_INVALIDARG;
        Com<IUnknown> identity;
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&identity)); if(FAILED(hr)) return hr;
        hr=mAmbient.create(device,source.ambient()); if(FAILED(hr)) return hr;
        hr=mDefaultRadiance.create(device,source.defaultRadiance()); if(FAILED(hr)) return hr;
        hr=mLocalRadiance.create(device,source.localRadiance()); if(FAILED(hr)) return hr;
        mDevice=std::move(identity); return S_OK;
    }
    bool record(ID3D12GraphicsCommandList* list)
    {
        if(!ready() || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || mRecorded) return false;
        Com<ID3D12Device> device; Com<IUnknown> identity;
        if(FAILED(list->GetDevice(IID_PPV_ARGS(&device))) ||
           FAILED(device.As(&identity)) || identity.Get()!=mDevice.Get()) return false;
        // Poison an attempted upload rather than replay partially copied data.
        mRecorded=true;
        return mAmbient.record(list) && mDefaultRadiance.record(list) && mLocalRadiance.record(list);
    }
};
}
