// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_alpha_scene_recording.h"
#include "firedodo_native_water_exclusion_scene.h"
#include "firedodo_native_water_haze_scene.h"
#include <memory>

namespace firedodo_native
{
// Independent opaque haze for a captured scene with no visible optical water
// draw. The caller retains this owner through the scene consumer's fence.
class NativeWaterOpaqueHazeRecording final : public AlphaSceneRecording
{
    Microsoft::WRL::ComPtr<ID3D12Device> mDevice;
    std::shared_ptr<WaterExclusionRenderer> mExclusion;
    std::shared_ptr<WaterHazeRenderer> mHaze;
    bool mAttempted=false,mRecorded=false;
public:
    HRESULT create(ID3D12Device* device,std::shared_ptr<WaterExclusionRenderer> exclusion,
        std::shared_ptr<WaterHazeRenderer> haze)
    {
        if(mDevice || mAttempted) return E_UNEXPECTED;
        if(!device || !exclusion || !haze || !exclusion->ready() || exclusion->recorded() ||
           !haze->ready() || haze->recorded() || !exclusion->matchesDevice(device) ||
           !haze->matchesDevice(device) || exclusion->frame()!=haze->frame() ||
           exclusion->extent().width!=haze->extent().width ||
           exclusion->extent().height!=haze->extent().height) return E_INVALIDARG;
        mDevice=device; mExclusion=std::move(exclusion); mHaze=std::move(haze); return S_OK;
    }
    bool ready() const override
    { return mDevice && !mAttempted && mExclusion && mHaze && mExclusion->ready() &&
        !mExclusion->recorded() && mHaze->ready() && !mHaze->recorded(); }
    bool recorded() const override { return mRecorded; }
    bool matchesDevice(ID3D12Device* device) const override
    { return mExclusion && mHaze && mExclusion->matchesDevice(device) && mHaze->matchesDevice(device); }
    Id frame() const override { return mHaze?mHaze->frame():0; }
    Extent extent() const override { return mHaze?mHaze->extent():Extent{}; }
    std::size_t drawCount() const override { return mHaze?mHaze->drawCount():0; }
    std::size_t fullbrightCount() const override { return 0; }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        std::uint32_t width,std::uint32_t height) override
    {
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        if(!ready() || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
           width!=extent().width || height!=extent().height ||
           FAILED(list->GetDevice(IID_PPV_ARGS(&device))) || !matchesDevice(device.Get()) ||
           color==mExclusion->depthOutput() || depth==mExclusion->depthOutput()) return E_INVALIDARG;
        HRESULT hr=mHaze->preflight(color,depth,mExclusion->texture());
        if(FAILED(hr)) return hr;
        mAttempted=true;
        hr=mExclusion->record(list);
        if(SUCCEEDED(hr)) hr=mHaze->record(list,color,depth,mExclusion->texture(),width,height);
        if(SUCCEEDED(hr)) mRecorded=true;
        return hr;
    }
    HRESULT recordRange(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        std::uint32_t width,std::uint32_t height,std::size_t first,std::size_t count) override
    { return first==0 && count==drawCount()?record(list,color,depth,width,height):E_INVALIDARG; }
};
}
