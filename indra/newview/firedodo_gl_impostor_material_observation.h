// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_avatar.h"
#include <cstdint>

namespace firedodo_native
{
// Defined by the separately versioned diagnostic material witness. Keeping this
// type dependent lets this read-only helper compile without that writer's
// platform/file dependencies. Include its definition before using the default.
struct ImpostorMaterialRasterObservation;

namespace impostor_material_observation_detail
{
inline constexpr std::uint32_t ditherCapability=0x0bd0u;
inline constexpr std::uint32_t framebufferSrgbCapability=0x8db9u;
struct EnabledObservation { std::uint32_t state=0; bool clean=false; };

template<class Api>
inline EnabledObservation enabled(Api& api,std::uint32_t capability) noexcept
{
    // The caller has just established GL_NO_ERROR. A single glIsEnabled can
    // raise one GL error flag; only its immediately following error read is
    // consumed here. Never drain or clear somebody else's pre-existing errors.
    std::uint32_t value=0;
    try { value=static_cast<std::uint32_t>(api.glIsEnabled(capability)); }
    catch(...) {
        // Real GL entry points do not throw. An injected diagnostic adapter
        // can fail; one bounded read still consumes only this attempted query.
        try { (void)api.glGetError(); return {}; } catch(...) { return {}; }
    }
    std::uint32_t error=0;
    try { error=static_cast<std::uint32_t>(api.glGetError()); }
    catch(...) { return {}; }
    if(error || value>1) return {0,true};
    return {value?2u:1u,true};
}
}

// Optional observation only; never a source-admission result. Values are
// 0 unknown, 1 disabled, 2 enabled. The source scope/frame checks precede ALL
// API access, so main draws and stale/zero frames perform no extra query.
//
// Required precondition when previouslyClean=true: the immediately preceding
// successful mandatory source-state capture ended with glGetError()==0, with
// no intervening GL operation. This helper deliberately does not poll an
// initial error: such a poll would consume an unrelated error. If the caller
// cannot establish that precondition, pass false and retain unknown values.
// Record the returned row only after that physical deferred avatar draw was
// successfully copied; vector order/ownership belongs to the caller.
//
// No enable/disable, framebuffer/texture binding, sampler/state restoration,
// image read or graphics object creation occurs here. Optional query errors
// yield unknown and are never reported as a failed native source capture.
template<class Api,class Observation=ImpostorMaterialRasterObservation>
inline Observation captureImpostorMaterialRasterObservation(Api& api,AvatarDrawScope scope,
    std::uint64_t sourceFrame,std::uint64_t currentFrame,bool previouslyClean=true) noexcept
{
    Observation result{};
    if(scope!=AvatarDrawScope::ImpostorGeneration || !sourceFrame || sourceFrame!=currentFrame || !previouslyClean)
        return result;
    try {
        if(!api.glIsEnabled || !api.glGetError) return result;
        const auto dither=impostor_material_observation_detail::enabled(api,
            impostor_material_observation_detail::ditherCapability);
        result.dither=dither.state;
        if(!dither.clean) return result;
        const auto srgb=impostor_material_observation_detail::enabled(api,
            impostor_material_observation_detail::framebufferSrgbCapability);
        result.framebufferSrgb=srgb.state;
    } catch(...) {
        // Only diagnostic adapter failures can throw; retain any independently
        // completed observation and never alter production source admission.
    }
    return result;
}
}
