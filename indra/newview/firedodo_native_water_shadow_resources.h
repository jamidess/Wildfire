// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water.h"
#include "firedodo_native_water_scene_resources.h"
#include "firedodo_native_directional_shadow_forward.h"

#include <array>
#include <utility>

namespace firedodo_native
{
inline bool waterShadowInputsValid(ID3D12Device* device,const WaterShadowSnapshot* source,
    const DirectionalShadowRenderer* nativeShadows=nullptr)
{
    if(!source) return nativeShadows==nullptr;
    if(!source->ready()) return false;
    if(!nativeShadows) return source->hasDepth();
    if(source->hasDepth() || !directionalShadowForwardInputsValid(device,source->frame(),nativeShadows))
        return false;
    const auto& parameters=nativeShadows->parameters();
    for(unsigned cascade=0;cascade<4;++cascade)
    {
        const auto& input=source->cascades()[cascade];
        const auto extent=parameters.cascadeExtent[cascade];
        if(parameters.enabled && (input.width!=extent.width || input.height!=extent.height)) return false;
    }
    // Water keeps its own receiver bias, filtering and lighting policy, but the
    // maps must describe the same captured light-space geometry generation.
    if(parameters.enabled && (source->matrices()!=parameters.eyeToShadow || source->clip()!=parameters.clip))
        return false;
    return true;
}

// Four independently sized R32_FLOAT textures containing the exact normalized
// depth planes read from Firestorm's directional-shadow targets.  Sampling is
// performed with a comparison sampler in the water pixel shader. The combined
// native path instead retains the already-recorded directional caster maps.
class WaterShadowTextureSet
{
    std::array<WaterFloatTextureUpload,4> mCascades{};
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,4> mNativeCascades{};
    std::array<D3D12_SHADER_RESOURCE_VIEW_DESC,4> mNativeSrv{};
    bool mRecorded=false,mNative=false;
public:
    bool ready() const
    {
        if(mNative)
        {
            for(const auto& cascade:mNativeCascades) if(!cascade) return false;
            return true;
        }
        for(const auto& cascade:mCascades) if(!cascade.ready()) return false;
        return true;
    }
    bool nativeDirectionalShadows() const { return ready() && mNative; }
    unsigned shadowDepthUploadCount() const { return !ready() || mNative?0u:4u; }
    ID3D12Resource* texture(std::size_t index) const
    {
        return index<mCascades.size()?(mNative?mNativeCascades[index].Get():mCascades[index].texture.Get()):nullptr;
    }
    const D3D12_SHADER_RESOURCE_VIEW_DESC& srv(std::size_t index) const
    {
        return mNative?mNativeSrv[index]:mCascades[index].srv;
    }
    bool aliases(ID3D12Resource* resource) const
    {
        if(!resource) return false;
        for(unsigned cascade=0;cascade<4;++cascade) if(texture(cascade)==resource) return true;
        return false;
    }
    HRESULT create(ID3D12Device* device,const WaterShadowSnapshot& source,
        const DirectionalShadowRenderer* nativeShadows=nullptr)
    {
        if(ready()) return E_UNEXPECTED;
        if(!device || !waterShadowInputsValid(device,&source,nativeShadows)) return E_INVALIDARG;
        WaterShadowTextureSet candidate;
        for(std::size_t index=0;index<candidate.mCascades.size();++index)
        {
            if(nativeShadows)
            {
                candidate.mNativeCascades[index]=nativeShadows->resource(static_cast<unsigned>(index));
                auto& srv=candidate.mNativeSrv[index]; srv.Format=DXGI_FORMAT_R32_FLOAT;
                srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
                srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srv.Texture2D.MipLevels=1;
                continue;
            }
            const auto& cascade=source.cascades()[index];
            const HRESULT hr=candidate.mCascades[index].create(device,cascade.width,
                cascade.height,cascade.depth,1);
            if(FAILED(hr)) return hr;
        }
        candidate.mNative=nativeShadows!=nullptr;
        *this=std::move(candidate); return S_OK;
    }
    bool record(ID3D12GraphicsCommandList* list)
    {
        if(!list || !ready() || mRecorded) return false;
        if(!mNative) for(auto& cascade:mCascades) if(!cascade.record(list)) return false;
        mRecorded=true; return true;
    }
    void retire()
    {
        if(!mRecorded) return;
        for(auto& cascade:mCascades) cascade.staging.Reset();
    }
};
}
