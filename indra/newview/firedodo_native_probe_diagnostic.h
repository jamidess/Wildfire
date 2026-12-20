// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_probe_source_identity.h"
#include "firedodo_native_sky_texture.h"
#include <algorithm>
#include <cstddef>
#include <sstream>
#include <string>

namespace firedodo_native
{
struct ProbeDiagnosticToken
{
    std::string token;
    std::size_t originalBytes=0,retainedBytes=0;
    bool truncated=false;
};
// The fixed bound applies even when a caller requests a larger prefix. Every
// retained byte is reversible; whitespace/control bytes cannot add log keys.
inline ProbeDiagnosticToken probeDiagnosticHex(const std::string& input,
    std::size_t maxOriginalBytes=4096)
{
    constexpr std::size_t hardLimit=4096;
    ProbeDiagnosticToken result;
    result.originalBytes=input.size();
    result.retainedBytes=(std::min)(input.size(),(std::min)(maxOriginalBytes,hardLimit));
    result.truncated=result.retainedBytes!=result.originalBytes;
    result.token.reserve(4+result.retainedBytes*2);result.token="hex:";
    constexpr char digits[]="0123456789abcdef";
    for(std::size_t index=0;index<result.retainedBytes;++index)
    {
        const auto value=static_cast<unsigned char>(input[index]);
        result.token.push_back(digits[value>>4]);result.token.push_back(digits[value&15]);
    }
    return result;
}

inline std::string formatProbeTerrainTextureCaptureFailure(const ProbeSourceContext& source,
    std::uint32_t role,int unit,std::uint32_t binding,SkyTextureCheck check,
    std::size_t remainingSource,std::size_t textureByteBudget,const std::string& originalDiagnostic)
{
    const auto diagnostic=probeDiagnosticHex(originalDiagnostic);
    std::ostringstream out;
    out<<"NativeProbeTerrainTextureCapture FAIL frame="<<source.frame
        <<" sourceSerial="<<source.identity.sourceSerial<<" cube="<<source.identity.cubeIndex
        <<" face="<<source.face<<" bounce="<<(source.phase==ReflectionProbeSourcePhase::Bounce?1:0)
        <<" defaultEnvironment="<<(source.defaultEnvironment?1:0)<<" resolution="<<source.resolution
        <<" sourceWidth="<<source.sourceExtent.width<<" sourceHeight="<<source.sourceExtent.height
        <<" role="<<role<<" unit="<<unit<<" binding="<<binding<<" check="<<static_cast<unsigned>(check)
        <<" remainingSource="<<remainingSource<<" textureByteBudget="<<textureByteBudget
        <<" perImageLimit="<<SkyTextureSnapshot::maxBytes
        <<" diagnosticOriginalBytes="<<diagnostic.originalBytes<<" diagnosticRetainedBytes="<<diagnostic.retainedBytes
        <<" diagnosticTruncated="<<(diagnostic.truncated?1:0)<<" diagnostic="<<diagnostic.token;
    return out.str();
}
}
