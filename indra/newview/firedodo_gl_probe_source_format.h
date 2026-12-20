// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Source render-target storage metadata only. Unsized RGBA may represent the
// required RGBA8 storage only after all four actual component sizes/types agree.
#pragma once
#include <array>
#include <cstdint>
#include <string>

namespace firedodo_native
{
struct ProbeSourceTextureFormatObservation
{
    std::uint32_t reportedFormat=0,effectiveFormat=0;
    std::array<int,4> rgbaBits{},rgbaTypes{};
    bool canonicalized=false;
    void clear() { *this={}; }
};

template<class Api>
bool captureProbeSourceTextureFormat(Api& api,std::uint32_t textureName,
    ProbeSourceTextureFormatObservation& output,std::string& diagnostic)
{
    output.clear(); diagnostic.clear();
    const auto fail=[&](const std::string& reason) { diagnostic=reason; return false; };
    if(!textureName) return fail("probe-source-format-zero-texture");
    if(!api.glGetTextureLevelParameteriv || !api.glGetError)
        return fail("probe-source-format-missing-entry-point");
    try
    {
        if(api.glGetError()!=0) return fail("probe-source-format-upstream-error");
        int reported=0;
        api.glGetTextureLevelParameteriv(textureName,0,0x1003,&reported); // INTERNAL_FORMAT
        if(api.glGetError()!=0) return fail("probe-source-format-internal-query-error");
        if(reported<=0) return fail("probe-source-format-invalid-internal-format");
        ProbeSourceTextureFormatObservation result;
        result.reportedFormat=result.effectiveFormat=static_cast<std::uint32_t>(reported);
        if(result.reportedFormat==0x1908) // GL_RGBA, not a sized storage guarantee.
        {
            constexpr std::array<const char*,4> channels{{"red","green","blue","alpha"}};
            for(unsigned channel=0;channel<4;++channel)
            {
                api.glGetTextureLevelParameteriv(textureName,0,0x805c+channel,&result.rgbaBits[channel]);
                api.glGetTextureLevelParameteriv(textureName,0,0x8c10+channel,&result.rgbaTypes[channel]);
                if(api.glGetError()!=0)
                    return fail(std::string("probe-source-format-")+channels[channel]+"-query-error");
            }
            for(unsigned channel=0;channel<4;++channel)
            {
                if(result.rgbaBits[channel]!=8)
                    return fail(std::string("probe-source-format-")+channels[channel]+"-bits="+
                        std::to_string(result.rgbaBits[channel])+"-expected-8");
                if(result.rgbaTypes[channel]!=0x8c17) // GL_UNSIGNED_NORMALIZED
                    return fail(std::string("probe-source-format-")+channels[channel]+"-type="+
                        std::to_string(result.rgbaTypes[channel])+"-expected-unsigned-normalized");
            }
            result.effectiveFormat=0x8058; // GL_RGBA8; keep raw enum and complete storage witness.
            result.canonicalized=true;
        }
        // Sized and other positive enums retain their exact identity. The
        // caller's source-profile gate decides which formats are supported.
        output=result;
        return true;
    }
    catch(...) { return fail("probe-source-format-api-exception"); }
}
}
