// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water_probe.h"

#include <cstring>
#include <string>

namespace firedodo_native
{
// The live manager UBO is already in the main camera's eye space. Retain the
// consumed metadata only; ordinary alpha needs irradiance, not local radiance.
// ProbeData has the manager's refSphere/refParams/refBox/refIndex layout.
template<class ProbeData>
WaterProbeVolumeCheck captureAlphaProbeVolume(const ProbeData& source,
    Id frame,Id revision,Id resource,std::uint32_t arrayCubes,
    WaterProbeVolumeSnapshot& output,std::string* diagnostic=nullptr)
{
    output.clear();
    const auto reject=[&](WaterProbeVolumeCheck check,const char* reason) {
        if(diagnostic) *diagnostic=reason;
        return check;
    };
    if(!frame || !revision || !resource)
        return reject(WaterProbeVolumeCheck::InvalidIdentity,"probe-volume-identity");
    if(!arrayCubes || arrayCubes>258 || source.refmapCount<=0 ||
       source.refmapCount>static_cast<std::int32_t>(WaterProbeVolumeSnapshot::maxInfluences))
        return reject(WaterProbeVolumeCheck::InvalidData,"probe-volume-count");
    std::vector<WaterProbeInfluence> influences(static_cast<std::size_t>(source.refmapCount));
    for(std::size_t index=0;index<influences.size();++index)
    {
        auto& target=influences[index];
        std::memcpy(target.sphere.data(),source.refSphere[index].mV,sizeof(target.sphere));
        std::memcpy(target.parameters.data(),source.refParams[index].mV,sizeof(target.parameters));
        std::memcpy(target.index.data(),source.refIndex[index],sizeof(target.index));
        if(target.index[3]<0)
            std::memcpy(target.box.data(),source.refBox[index].mMatrix,sizeof(target.box));
        if(target.index[1]==-1)
        {
            // The manager can leave an old count beside the -1 sentinel. Stock
            // preProbeSample never consumes it; normalize only this unused field.
            target.index[2]=0;
        }
        else
        {
            if(target.index[1]<0 || target.index[2]<0 ||
               target.index[2]>static_cast<std::int32_t>(WaterProbeVolumeSnapshot::maxNeighborsPerInfluence))
                return reject(WaterProbeVolumeCheck::InvalidData,"probe-neighbor-count");
            const std::uint64_t first=static_cast<std::uint64_t>(target.index[1])*4ull;
            const std::uint64_t end=first+static_cast<std::uint32_t>(target.index[2]);
            if(end>4096ull)
                return reject(WaterProbeVolumeCheck::Limit,"probe-neighbor-range");
            target.neighbors.assign(source.refNeighbor+first,source.refNeighbor+end);
        }
    }
    // The stock default append names influence zero, whose cube identity is zero.
    if(influences[0].index[0]!=0 || influences[0].index[3]!=0)
        return reject(WaterProbeVolumeCheck::InvalidData,"probe-default-identity");
    std::array<std::int32_t,WaterProbeVolumeSnapshot::bucketCount> buckets{};
    for(std::size_t index=0;index<buckets.size();++index)
        buckets[index]=source.refBucket[index][0];
    const auto check=output.capture(frame,revision,resource,arrayCubes,std::move(influences),buckets);
    if(diagnostic) *diagnostic=check==WaterProbeVolumeCheck::Ready?"ready":"probe-volume-validation";
    return check;
}

inline std::vector<std::uint32_t> alphaProbeIrradianceCubeIndices(const WaterProbeVolumeSnapshot& volume)
{
    if(!volume.ready()) return {};
    std::array<bool,258> seen{};
    std::vector<std::uint32_t> indices{0}; seen[0]=true;
    for(const auto& influence:volume.influences())
    {
        const auto index=static_cast<std::uint32_t>(influence.index[0]);
        if(!seen[index]) { seen[index]=true; indices.push_back(index); }
    }
    return indices;
}
}
