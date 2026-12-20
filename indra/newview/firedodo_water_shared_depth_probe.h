// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_refraction_projection_probe.h"
#include "firedodo_water_depth_probe.h"

namespace firedodo_native
{
// Independent literal sampling, never projection admission or replacement UVs.
// Roles: original GL reference, original GL pre-guard warp, original native warp.
inline bool makeWaterSharedDepthInputs(const WaterRefractionPacket& gl,const WaterRefractionPacket& native,
    unsigned width,unsigned height,const WaterSceneSampler& sampler,WaterDepthInputs& output)
{
    output={}; WaterDepthInputs g{},n{};
    if(!makeWaterDepthInputs(gl,width,height,sampler,g) ||
       !makeWaterDepthInputs(native,width,height,sampler,n))return false;
    output={{g[0],g[2],n[2]}};return true;
}
struct WaterSharedDepthObservation
{
    WaterRefractionObservation originalGL;
    WaterRefractionPacket originalNative{};
    WaterLiteralDepthObservation literal;
    WaterRefractionReplayAudit afterReplay;
    const char* stage="not-started";
    unsigned draws=0;
    bool complete=false;
    bool valid() const
    {
        WaterDepthInputs expected;
        return complete && std::strcmp(stage,"accepted")==0 && draws==4 && afterReplay.colorAccepted() &&
            originalGL.complete && originalGL.colorExact && literal.valid() &&
            makeWaterSharedDepthInputs(originalGL.packet,originalNative,literal.width,literal.height,literal.sampler,expected) &&
            std::memcmp(expected.data(),literal.inputs.data(),sizeof(expected))==0 &&
            std::memcmp(&literal.samples[0][0],&originalGL.packet[2][0],sizeof(float))==0 &&
            std::memcmp(&literal.samples[1][0],&originalGL.packet[2][2],sizeof(float))==0;
    }
};
struct WaterSharedDepthEvidence
{
    bool nativeOwnDepthExact=false,fetchCpuExact=false;
    unsigned apiSampleExactCount=0;
};
// API sample disagreement is evidence, not a failed collection. Exact integer
// fetch/load/owned-upload witnesses and each API's own original sample are gates.
inline bool waterSharedDepthEvidence(const WaterSharedDepthObservation& gl,const WaterDepthSamples& native,
    const std::vector<float>& uploaded,WaterSharedDepthEvidence& evidence)
{
    evidence={};
    if(!gl.valid() || !validWaterDepthSamples(native) ||
       uploaded.size()!=std::size_t(gl.literal.width)*gl.literal.height)return false;
    WaterSharedDepthEvidence candidate;
    candidate.nativeOwnDepthExact=std::memcmp(&native[2][0],&gl.originalNative[2][2],sizeof(float))==0;
    candidate.fetchCpuExact=true;
    for(unsigned i=0;i<3;++i){const auto& input=gl.literal.inputs[i];
        const float cpu=uploaded[std::size_t(input[3])*gl.literal.width+unsigned(input[2])];
        if(!std::isfinite(cpu) || cpu<0 || cpu>1)return false;
        candidate.fetchCpuExact=candidate.fetchCpuExact &&
            std::memcmp(&cpu,&gl.literal.samples[i][1],sizeof(float))==0 &&
            std::memcmp(&cpu,&native[i][1],sizeof(float))==0;
        candidate.apiSampleExactCount+=std::memcmp(&gl.literal.samples[i][0],&native[i][0],sizeof(float))==0;
    }
    evidence=candidate;
    return candidate.nativeOwnDepthExact && candidate.fetchCpuExact;
}
// CPU-only local value witnesses. Preserve the shared-depth gates; publish all
// three roles transactionally. These are not GPU coordinate tags or global matches.
using WaterDepthNeighborhood=std::array<std::array<WaterDepthSelectionEvidence,2>,3>;
inline bool waterDepthNeighborhood(const WaterSharedDepthObservation& gl,const WaterDepthSamples& native,
    const std::vector<float>& uploaded,WaterDepthNeighborhood& result)
{
    result={};WaterSharedDepthEvidence gates;
    if(!waterSharedDepthEvidence(gl,native,uploaded,gates))return false;
    WaterDepthNeighborhood candidate{};
    for(unsigned i=0;i<3;++i){const auto& input=gl.literal.inputs[i];
        for(unsigned api=0;api<2;++api)if(!waterDepthSelectionEvidence({input[0],input[1]},
            api?native[i][0]:gl.literal.samples[i][0],gl.literal.width,gl.literal.height,
            gl.literal.sampler,uploaded,candidate[i][api]))return false;
    }
    result=candidate;return true;
}
}
