// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water_probe.h"

#include <array>
#include <limits>
#include <utility>

namespace firedodo_native
{
enum class AlphaProbeCheck { Ready, InvalidIdentity, InvalidData, Limit };

// Owned irradiance-only inputs for ordinary modern forward alpha. The volume
// already uses eye space; the environment transform is the captured camera
// rotation, never a per-object model transform. No local radiance is required.
class AlphaProbeSnapshot
{
    Id mFrame=0,mRevision=0;
    std::uint32_t mProbeLevel=0;
    WaterProbeVolumeSnapshot mVolume;
    WaterIrradianceArraySnapshot mIrradiance;
    std::array<float,9> mEnvironmentTransform{{1,0,0,0,1,0,0,0,1}};
public:
    AlphaProbeCheck capture(Id frame,Id revision,std::uint32_t probeLevel,
        WaterProbeVolumeSnapshot volume,WaterIrradianceArraySnapshot irradiance,
        std::array<float,9> environmentTransform={{1,0,0,0,1,0,0,0,1}})
    {
        clear();
        if(!frame || !revision || !volume.ready() || !irradiance.ready() ||
           volume.frame()!=frame || irradiance.frame()!=frame ||
           volume.revision()!=revision || irradiance.revision()!=revision)
            return AlphaProbeCheck::InvalidIdentity;
        if(probeLevel<1 || probeLevel>3 || volume.arrayCubes()!=irradiance.arrayCubes() ||
           volume.influences()[0].index[0]!=0 || volume.influences()[0].index[3]!=0 ||
           irradiance.cubes()[0].cubeIndex!=0)
            return AlphaProbeCheck::InvalidData;
        for(float value:environmentTransform)
            if(!std::isfinite(value)) return AlphaProbeCheck::InvalidData;
        std::array<bool,258> needed{},present{};
        needed[0]=true;
        std::size_t neededCount=1,neighborCount=0;
        for(const auto& influence:volume.influences())
        {
            if(influence.index[3]==std::numeric_limits<std::int32_t>::min())
                return AlphaProbeCheck::InvalidData;
            const auto cube=static_cast<std::size_t>(influence.index[0]);
            if(!needed[cube]) { needed[cube]=true; ++neededCount; }
            neighborCount+=(influence.neighbors.size()+3)&~std::size_t(3);
            if(neighborCount>4096) return AlphaProbeCheck::Limit;
        }
        if(irradiance.cubes().size()!=neededCount) return AlphaProbeCheck::InvalidData;
        for(const auto& cube:irradiance.cubes())
        {
            if(!needed[cube.cubeIndex]) return AlphaProbeCheck::InvalidData;
            present[cube.cubeIndex]=true;
        }
        for(std::size_t cube=0;cube<needed.size();++cube)
            if(needed[cube] && !present[cube]) return AlphaProbeCheck::InvalidData;
        mFrame=frame; mRevision=revision; mProbeLevel=probeLevel;
        mVolume=std::move(volume); mIrradiance=std::move(irradiance);
        mEnvironmentTransform=environmentTransform; return AlphaProbeCheck::Ready;
    }
    void clear()
    {
        mFrame=mRevision=0; mProbeLevel=0; mVolume.clear(); mIrradiance.clear();
        mEnvironmentTransform={{1,0,0,0,1,0,0,0,1}};
    }
    bool ready() const { return mFrame && mRevision && mProbeLevel && mVolume.ready() && mIrradiance.ready(); }
    bool validFor(Id frame) const { return ready() && mFrame==frame; }
    Id frame() const { return mFrame; }
    Id revision() const { return mRevision; }
    std::uint32_t probeLevel() const { return mProbeLevel; }
    const WaterProbeVolumeSnapshot& volume() const { return mVolume; }
    const WaterIrradianceArraySnapshot& irradiance() const { return mIrradiance; }
    const std::array<float,9>& environmentTransform() const { return mEnvironmentTransform; }
};
}
