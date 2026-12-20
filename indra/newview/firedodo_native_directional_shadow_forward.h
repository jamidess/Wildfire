// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_directional_shadow_scene.h"

namespace firedodo_native
{
// Preflight is read-only so a foreign or unfinished generation never poisons
// an otherwise reusable forward recorder. Maps are immutable shader inputs.
inline bool directionalShadowForwardInputsValid(ID3D12Device* device,Id frame,
    const DirectionalShadowRenderer* renderer,bool allowUnrecorded=false)
{
    if(!renderer) return true;
    if(!device || !frame || !renderer->ready() || (!allowUnrecorded && !renderer->recorded()) ||
       !renderer->matchesDevice(device) || renderer->frame()!=frame ||
       !renderer->parameters().valid()) return false;
    Microsoft::WRL::ComPtr<IUnknown> identity;
    if(FAILED(device->QueryInterface(IID_PPV_ARGS(&identity)))) return false;
    const auto& parameters=renderer->parameters();
    for(unsigned cascade=0;cascade<4;++cascade)
    {
        auto* resource=renderer->resource(cascade);
        if(!directional_shadow_detail::sameDevice(resource,identity.Get())) return false;
        const auto desc=resource->GetDesc(); const auto extent=parameters.cascadeExtent[cascade];
        if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Width!=extent.width ||
           desc.Height!=extent.height || desc.DepthOrArraySize!=1 || desc.MipLevels!=1 ||
           desc.SampleDesc.Count!=1 || desc.Format!=DXGI_FORMAT_R32_TYPELESS ||
           !(desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)) return false;
    }
    return true;
}

// Only an atlas-local recorder may prepare descriptors before its producer
// map recording. Exact receiver metadata remains separate from caster data.
inline bool directionalShadowForwardReceiverValid(const DirectionalShadowRenderer* renderer,
    const DirectionalShadowParameters* receiver,const std::array<float,2>* screen)
{
    if(!receiver && !screen) return true;
    if(!renderer || !receiver || !screen || !receiver->valid()) return false;
    const auto& bank=renderer->parameters();
    const auto& a=bank.identity; const auto& b=receiver->identity;
    if(a.frame!=b.frame || a.epoch!=b.epoch || a.resource!=b.resource || a.revision!=b.revision) return false;
    for(unsigned map=0;map<4;++map)
        if(bank.cascadeExtent[map].width!=receiver->cascadeExtent[map].width ||
           bank.cascadeExtent[map].height!=receiver->cascadeExtent[map].height) return false;
    for(float value:*screen)
        if(!std::isfinite(value) || value<1 || value>16384 || value!=std::floor(value)) return false;
    return true;
}

// Uses the deferred receiver's b0 layout at the forward pass's b1. Fragment
// eye position is already available; inverseProjection remains unused here.
inline std::array<float,104> directionalShadowForwardConstants(
    const DirectionalShadowRenderer* renderer,Extent extent,
    const DirectionalShadowParameters* receiver=nullptr,const std::array<float,2>* screen=nullptr)
{
    std::array<float,104> constants{};
    constants[100]=screen?(*screen)[0]:static_cast<float>(extent.width);
    constants[101]=screen?(*screen)[1]:static_cast<float>(extent.height);
    if(!renderer) return constants;
    const auto& parameters=receiver?*receiver:renderer->parameters();
    for(unsigned cascade=0;cascade<4;++cascade)
        std::copy(parameters.eyeToShadow[cascade].begin(),parameters.eyeToShadow[cascade].end(),
            constants.begin()+16+cascade*16);
    std::copy(parameters.clip.begin(),parameters.clip.end(),constants.begin()+80);
    std::copy(parameters.sunDirection.begin(),parameters.sunDirection.end(),constants.begin()+84);
    constants[87]=parameters.sunUp?1.f:0.f;
    std::copy(parameters.moonDirection.begin(),parameters.moonDirection.end(),constants.begin()+88);
    constants[92]=static_cast<float>(parameters.cascadeExtent[0].width);
    constants[93]=static_cast<float>(parameters.cascadeExtent[0].height);
    constants[94]=parameters.bias; constants[95]=parameters.offset;
    constants[96]=parameters.penumbra; constants[98]=parameters.replaceShadows?1.f:0.f;
    constants[99]=parameters.enabled?1.f:0.f;
    return constants;
}
}
