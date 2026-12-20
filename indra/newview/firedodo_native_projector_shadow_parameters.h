// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_directional_shadow.h"
#include "firedodo_native_ambient_occlusion_parameters.h"

namespace firedodo_native
{
// The two selected projector slots are actual light-cull passes, not aliases
// for directional cascades. Receiver metadata is captured from the linked sun
// pass; blur metadata comes from the two real blurLight draws when AO is on.
struct ProjectorShadowParameters
{
    GrassIdentity identity;
    Extent extent;
    std::array<Extent,2> cascadeExtent{};
    std::array<bool,2> activeSlots{{false,false}};
    std::array<std::array<float,16>,2> eyeToShadow{}; // COLUMN, eye -> GL texture
    std::array<float,16> inverseProjection{}; // ROW, native depth [0,1]
    std::array<float,4> clip{};
    float bias=0,offset=0,penumbra=1;
    bool enabled=false,replaceShadows=false,lightMapHdr=true,blurEnabled=false;
    SkyTextureWrap depthWrapU=SkyTextureWrap::Clamp,depthWrapV=SkyTextureWrap::Clamp;
    bool depthLinear=false;
    std::array<AmbientOcclusionBlurParameters,2> blur{};

    bool mapActive(unsigned slot) const { return enabled && slot<2 && activeSlots[slot]; }
    bool validReceiver() const
    {
        if(!identity.valid() || identity.frame==invalidCompletion || !extent.valid() ||
            !std::isfinite(bias) || !std::isfinite(offset) || !std::isfinite(penumbra) ||
            penumbra<0 || penumbra>65536) return false;
        for(auto wrap:{depthWrapU,depthWrapV})
            if(static_cast<unsigned>(wrap)>static_cast<unsigned>(SkyTextureWrap::Mirror)) return false;
        for(float value:inverseProjection) if(!std::isfinite(value)) return false;
        for(float value:clip) if(!std::isfinite(value)) return false;
        const bool active=mapActive(0) || mapActive(1);
        if(!enabled && (activeSlots[0] || activeSlots[1])) return false;
        for(unsigned slot=0;slot<2;++slot) {
            const auto size=cascadeExtent[slot];
            if(size.width>4096 || size.height>4096 ||
                (active && (!size.width || !size.height || size.width!=cascadeExtent[0].width ||
                    size.height!=cascadeExtent[0].height))) return false;
            for(float value:eyeToShadow[slot]) if(!std::isfinite(value)) return false;
            if(mapActive(slot) && !directionalShadowMatrixValid(eyeToShadow[slot])) return false;
        }
        if(active) {
            if(!directionalShadowMatrixValid(inverseProjection)) return false;
            for(unsigned at=0;at<4;++at)
                if(clip[at]<=0 || (at && clip[at]<=clip[at-1])) return false;
        }
        return true;
    }
    bool valid() const
    {
        if(!validReceiver()) return false;
        if(!blurEnabled) return true;
        for(unsigned phase=0;phase<2;++phase) {
            const auto& packet=blur[phase];
            if(!packet.valid(phase) || packet.kernel[0][0]<=0 ||
                packet.frame!=identity.frame || packet.extent.width!=extent.width ||
                packet.extent.height!=extent.height ||
                !waterAbsorptionProjectionMatches(inverseProjection,packet.inverseProjection)) return false;
        }
        return true;
    }
};
}
