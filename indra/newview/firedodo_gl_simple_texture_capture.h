// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_grass.h"

#include <utility>

namespace firedodo_native
{
// Read the effective sampler2D bindings immediately after the original GL
// batch. bindFast may have substituted a default texture, and a textureless
// batch may have bound the viewer's white texture. Sparse, unused palette
// entries may be zero; the caller validates only indices used by geometry.
template<class Api>
GrassCheck captureSimpleTextureBindings(Api& api, std::size_t count,
    std::vector<std::uint32_t>& output)
{
    output.clear();
    if(!count) return GrassCheck::Missing;
    if(count>GrassSnapshot::maxTextures) return GrassCheck::Limit;
    if(!api.glGetIntegerv || !api.glActiveTexture) return GrassCheck::Unsupported;

    constexpr std::uint32_t texture0=0x84c0;
    constexpr std::uint32_t activeTexture=0x84e0;
    constexpr std::uint32_t textureBinding2D=0x8069;
    std::vector<std::uint32_t> bindings(count);
    int original=-1;
    api.glGetIntegerv(activeTexture,&original);
    if(original<static_cast<int>(texture0)) return GrassCheck::InvalidData;
    struct RestoreActiveTexture
    {
        Api& api;
        std::uint32_t original;
        ~RestoreActiveTexture() { api.glActiveTexture(original); }
    } restore{api,static_cast<std::uint32_t>(original)};
    for(std::size_t unit=0;unit<count;++unit)
    {
        api.glActiveTexture(texture0+static_cast<std::uint32_t>(unit));
        int name=0;
        api.glGetIntegerv(textureBinding2D,&name);
        bindings[unit]=static_cast<std::uint32_t>(name);
    }
    output=std::move(bindings);
    return GrassCheck::Ready;
}
}
