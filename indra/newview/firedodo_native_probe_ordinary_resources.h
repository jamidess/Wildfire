// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Completed-only ordinary bank prepared during capture and packed later on
// the actual caller list. This owner never submits, waits or reads probe pixels.
#pragma once

#include "firedodo_native_spatial_probe_resources.h"

namespace firedodo_native
{
class NativeOrdinaryProbeResources
{
    template<class T>using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Device> mDevice;
    Com<ID3D12CommandQueue> mQueue;
    std::shared_ptr<NativeSpatialProbeResources> mBank;
    std::shared_ptr<const NativeSpatialProbeBinding> mBinding;
    SpatialProbeVolumeSnapshot mSnapshot;
    ReflectionProbeGpuSourceInputs mDefaults;
    D3D12_SHADER_RESOURCE_VIEW_DESC mEmptySrv{};
    bool mRecordAttempted=false;
public:
    NativeOrdinaryProbeResources()=default;
    NativeOrdinaryProbeResources(const NativeOrdinaryProbeResources&)=delete;
    NativeOrdinaryProbeResources& operator=(const NativeOrdinaryProbeResources&)=delete;

    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,
        const ProbeOrdinarySelectionObservation& selection,const std::vector<NativeSpatialProbeElement>& elements)
    {
        if(mBank)return E_UNEXPECTED;
        if(!selection.valid())return E_INVALIDARG;
        auto snapshot=selection.spatial;
        auto bank=std::make_shared<NativeSpatialProbeResources>();
        const HRESULT hr=bank->createOrdinaryMixed(device,queue,selection,elements);
        if(FAILED(hr))return hr;
        ReflectionProbeGpuSourceInputs defaults;
        defaults.radiance=bank->elements()[0].publication.radiance;
        defaults.irradiance=bank->elements()[0].publication.irradiance;
        defaults.radianceScale=snapshot.volume().influences()[0].parameters[1];
        defaults.irradianceScale=snapshot.volume().influences()[0].parameters[0];
        if(!defaults.matchesDevice(device) || !bank->validOrdinaryMixedFor(device,queue,selection.frame))return E_INVALIDARG;
        mSnapshot=std::move(snapshot); mDefaults=std::move(defaults);
        mDevice=device; mQueue=queue; mBank=std::move(bank);
        return S_OK;
    }
    bool ready()const{return mBank && mBank->ready() && mDefaults.valid() && mSnapshot.ready();}
    bool ordinary()const{return ready();}
    ID3D12CommandQueue* queue()const{return mQueue.Get();}
    bool aliases(ID3D12Resource* resource)const
    {
        if(!resource)return false;
        if(mDefaults.aliases(resource))return true;
        Com<IUnknown> target;
        if(FAILED(resource->QueryInterface(IID_PPV_ARGS(&target))))return true;
        // Initial packing reads every retained original pair, in addition to
        // the packed arrays that subsequent shader draws sample directly.
        if(mBank)for(const auto& element:mBank->elements())
            for(auto* value:{element.publication.radiance.resource(),element.publication.irradiance.resource()})
            {
                Com<IUnknown> actual;
                if(!value || FAILED(value->QueryInterface(IID_PPV_ARGS(&actual))) || actual.Get()==target.Get())return true;
            }
        for(auto* value:{localRadiance(),irradiance(),volume()})if(value)
        {
            Com<IUnknown> actual;
            if(FAILED(value->QueryInterface(IID_PPV_ARGS(&actual))) || actual.Get()==target.Get())return true;
        }
        return false;
    }
    bool validFor(ID3D12Device* device,Id frame)const
    {
        return ready() && mSnapshot.validFor(frame) && mDefaults.matchesDevice(device) &&
            mBank->validOrdinaryMixedFor(device,mQueue.Get(),frame);
    }
    const SpatialProbeVolumeSnapshot& snapshot()const{return mSnapshot;}
    const ReflectionProbeGpuSourceInputs& defaultInputs()const{return mDefaults;}
    float maxProbeLod()const{return ready()?static_cast<float>(mDefaults.radiance.info().mipLevels-1):0.f;}
    ID3D12Resource* defaultRadiance()const{return mBank?mBank->defaultRadiance():nullptr;}
    ID3D12Resource* localRadiance()const{return mBank?mBank->localRadiance():nullptr;}
    ID3D12Resource* irradiance()const{return mBank?mBank->irradiance():nullptr;}
    ID3D12Resource* volume()const{return mBank?mBank->volume():nullptr;}
    const D3D12_SHADER_RESOURCE_VIEW_DESC& defaultRadianceSrv()const{return mBank?mBank->defaultRadianceSrv():mEmptySrv;}
    const D3D12_SHADER_RESOURCE_VIEW_DESC& localRadianceSrv()const{return mBank?mBank->localRadianceSrv():mEmptySrv;}
    const D3D12_SHADER_RESOURCE_VIEW_DESC& irradianceSrv()const{return mBank?mBank->irradianceSrv():mEmptySrv;}
    const D3D12_SHADER_RESOURCE_VIEW_DESC& volumeSrv()const{return mBank?mBank->volumeSrv():mEmptySrv;}
    const std::vector<NativeSpatialProbeElement>& elements()const
    {
        static const std::vector<NativeSpatialProbeElement> empty;
        return mBank?mBank->elements():empty;
    }
    std::shared_ptr<const NativeSpatialProbeBinding> binding()const{return mBinding;}

    bool ensureRecorded(ID3D12GraphicsCommandList* list)
    {
        if(!validFor(mDevice.Get(),mSnapshot.frame()) || !list)return false;
        if(mRecordAttempted)
            return mBinding && mBinding->ordinary() && mBinding->validFor(mDevice.Get(),list,mSnapshot.frame());
        // record validates device/list/queue before its first command. A bad
        // caller list does not consume the one valid recording opportunity.
        if(!mBank->record(list,mQueue.Get()))return false;
        mRecordAttempted=true;
        mBinding=mBank->binding(mDefaults.radianceScale,mDefaults.irradianceScale);
        return mBinding && mBinding->ordinary() && mBinding->validFor(mDevice.Get(),list,mSnapshot.frame());
    }
};
}
