// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_spot_lights.h"
#include "firedodo_native_sky_upload.h"
#include "firedodo_native_frame.h"
#include "firedodo_native_cloud_commands.h"
#include <array>
#include <limits>
#include <memory>
#include <string>

namespace firedodo_native
{
// One immutable, frame-scoped projector upload bank. It retains the complete
// producer context and staging resources; destruction performs no implicit
// wait. The bridge must retain it across an uncertain submission. Consumers
// accept only an actually completed producer reservation on the same device.
class TerrainSpotProjectorResources
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    std::array<SkyTextureUpload,TerrainSpotLightSnapshot::maxProjectors> mUploads;
    // A canonical CPU copy makes the normal per-layer match an address check.
    // External diagnostic copies still receive exact content/routing checks.
    std::unique_ptr<const TerrainSpotLightSnapshot> mSnapshot;
    std::shared_ptr<CloudCommandContext> mProducer;
    Com<IUnknown> mDevice;
    Frame mFrame;
    UINT64 mReservation=0;
    std::size_t mMipCopies=0;
    std::uint64_t mUploadBytes=0,mDefaultBytes=0;
    bool mRecorded=false,mFailed=false;

public:
    TerrainSpotProjectorResources()=default;
    TerrainSpotProjectorResources(const TerrainSpotProjectorResources&)=delete;
    TerrainSpotProjectorResources& operator=(const TerrainSpotProjectorResources&)=delete;
    TerrainSpotProjectorResources(TerrainSpotProjectorResources&&)=delete;
    TerrainSpotProjectorResources& operator=(TerrainSpotProjectorResources&&)=delete;

    HRESULT create(ID3D12Device* device,const Frame& frame,
        const TerrainSpotLightSnapshot& packet,std::string* diagnostics=nullptr)
    {
        if(diagnostics) diagnostics->clear();
        if(mSnapshot || mRecorded) return E_UNEXPECTED;
        if(!device || !frame.valid() || !packet.valid()) return E_INVALIDARG;
        TerrainSpotProjectorResources candidate;
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&candidate.mDevice));
        if(FAILED(hr)) return hr;
        try
        {
            candidate.mSnapshot=std::make_unique<const TerrainSpotLightSnapshot>(packet);
            for(std::size_t asset=0;asset<packet.projectorCount();++asset)
            {
                auto& upload=candidate.mUploads[asset];
                hr=upload.create(device,packet.projectorAt(asset));
                if(FAILED(hr)) return hr;
                const auto desc=upload.texture->GetDesc();
                const auto allocation=device->GetResourceAllocationInfo(0,1,&desc);
                const auto stagingBytes=upload.staging->GetDesc().Width;
                if(allocation.SizeInBytes==std::numeric_limits<UINT64>::max() ||
                   allocation.SizeInBytes>std::numeric_limits<UINT64>::max()-candidate.mDefaultBytes ||
                   stagingBytes>std::numeric_limits<UINT64>::max()-candidate.mUploadBytes) return E_FAIL;
                candidate.mDefaultBytes+=allocation.SizeInBytes;
                candidate.mUploadBytes+=stagingBytes;
            }
        }
        catch(...) { return E_OUTOFMEMORY; }
        mUploads=std::move(candidate.mUploads);
        mSnapshot=std::move(candidate.mSnapshot);
        mDevice=std::move(candidate.mDevice);
        mUploadBytes=candidate.mUploadBytes; mDefaultBytes=candidate.mDefaultBytes;
        mFrame=frame;
        return S_OK;
    }

    HRESULT record(std::shared_ptr<CloudCommandContext> producer,
        std::string* diagnostics=nullptr)
    {
        if(diagnostics) diagnostics->clear();
        if(mRecorded) return E_UNEXPECTED;
        if(!mSnapshot || !producer || !producer->created() || producer->poisoned() ||
           !producer->list() || !producer->recordingValue() || !producer->fence()) return E_INVALIDARG;
        auto* list=producer->list();
        if(list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT) return E_INVALIDARG;
        Com<ID3D12Device> listDevice; Com<IUnknown> identity;
        HRESULT hr=list->GetDevice(IID_PPV_ARGS(&listDevice)); if(FAILED(hr)) return hr;
        hr=listDevice.As(&identity); if(FAILED(hr)) return hr;
        if(identity.Get()!=mDevice.Get()) return E_INVALIDARG;
        for(std::size_t asset=0;asset<assetCount();++asset)
            if(!mUploads[asset].texture || !mUploads[asset].staging ||
               mUploads[asset].footprints.empty()) return E_UNEXPECTED;

        // Ownership and reservation are published before the first command.
        // No allocation or reset can occur after this point.
        mReservation=producer->recordingValue();
        mProducer=std::move(producer); mRecorded=true;
        for(std::size_t asset=0;asset<assetCount();++asset)
        {
            if(!mUploads[asset].record(list)) { mFailed=true; return E_FAIL; }
            mMipCopies+=mUploads[asset].footprints.size();
        }
        return S_OK;
    }

    bool prepared() const { return mSnapshot && mDevice && mFrame.valid(); }
    bool valid() const { return prepared() && mRecorded && !mFailed && mProducer && mReservation; }
    HRESULT ready() const
    {
        if(!prepared() || mFailed) return E_UNEXPECTED;
        if(!mRecorded || !mProducer) return E_PENDING;
        if(mProducer->poisoned()) return E_UNEXPECTED;
        const auto completed=mProducer->fence()->GetCompletedValue();
        if(completed==std::numeric_limits<UINT64>::max()) return DXGI_ERROR_DEVICE_REMOVED;
        return mProducer->submitted()>=mReservation && completed>=mReservation?S_OK:E_PENDING;
    }
    const Frame& frame() const { return mFrame; }
    const TerrainSpotLightSnapshot& snapshot() const { return *mSnapshot; }
    bool matchesDevice(ID3D12Device* device) const
    {
        Com<IUnknown> identity;
        return prepared() && device && SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity))) &&
            identity.Get()==mDevice.Get();
    }
    bool matchesPacket(const TerrainSpotLightSnapshot& packet) const
    {
        return mSnapshot && (&packet==mSnapshot.get() || sameTerrainSpotLightSnapshot(*mSnapshot,packet));
    }
    std::size_t assetCount() const { return mSnapshot?mSnapshot->projectorCount():0; }
    std::size_t mipCopyCount() const { return mMipCopies; }
    std::uint64_t uploadBytes() const { return mUploadBytes; }
    std::uint64_t defaultAllocationBytes() const { return mDefaultBytes; }
    ID3D12Resource* resourceAt(std::size_t asset) const
    { return asset<assetCount()?mUploads[asset].texture.Get():nullptr; }
    const D3D12_SHADER_RESOURCE_VIEW_DESC* srvAt(std::size_t asset) const
    { return asset<assetCount()?&mUploads[asset].srv:nullptr; }
    const D3D12_SAMPLER_DESC* samplerAt(std::size_t asset) const
    { return asset<assetCount()?&mUploads[asset].sampler:nullptr; }
};
}
