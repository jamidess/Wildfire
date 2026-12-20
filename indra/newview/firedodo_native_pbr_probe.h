// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_alpha_probe.h"

namespace firedodo_native
{
enum class PbrProbeCheck { Ready, InvalidIdentity, InvalidData };

// Owned spatial PBR inputs: compact irradiance and its eye-space volume, the
// independently owned actual default radiance cube, and only referenced local
// radiance elements. Irradiance/radiance array capacities may differ because
// the viewer reserves two extra radiance scratch cubes.
class PbrProbeSnapshot
{
    AlphaProbeSnapshot mAmbient;
    WaterProbeSnapshot mDefaultRadiance;
    WaterProbeArraySnapshot mLocalRadiance;
    float mMaxProbeLod=0;
public:
    PbrProbeCheck capture(AlphaProbeSnapshot ambient,WaterProbeSnapshot defaultRadiance,
        WaterProbeArraySnapshot localRadiance,float maxProbeLod)
    {
        clear();
        if(!ambient.ready() || !defaultRadiance.ready() || !localRadiance.ready() ||
           defaultRadiance.frame()!=ambient.frame() || localRadiance.frame()!=ambient.frame() ||
           defaultRadiance.revision()!=ambient.revision() || localRadiance.revision()!=ambient.revision() ||
           defaultRadiance.resource()!=localRadiance.resource()) return PbrProbeCheck::InvalidIdentity;
        if(!std::isfinite(maxProbeLod) || maxProbeLod<0 || maxProbeLod>16 ||
           defaultRadiance.arrayCubes()!=localRadiance.arrayCubes() ||
           localRadiance.cubes().size()+1!=ambient.irradiance().cubes().size() ||
           (localRadiance.cubes().empty() && !localRadiance.emptyValidated()))
            return PbrProbeCheck::InvalidData;
        for(std::size_t index=0;index<localRadiance.cubes().size();++index)
        {
            const auto& local=localRadiance.cubes()[index];
            if(local.cubeIndex!=ambient.irradiance().cubes()[index+1].cubeIndex ||
               local.mips.size()!=defaultRadiance.mips().size()) return PbrProbeCheck::InvalidData;
            for(std::size_t mip=0;mip<local.mips.size();++mip)
                if(local.mips[mip].width!=defaultRadiance.mips()[mip].width ||
                   local.mips[mip].height!=defaultRadiance.mips()[mip].height)
                    return PbrProbeCheck::InvalidData;
        }
        mAmbient=std::move(ambient); mDefaultRadiance=std::move(defaultRadiance);
        mLocalRadiance=std::move(localRadiance); mMaxProbeLod=maxProbeLod;
        return PbrProbeCheck::Ready;
    }
    void clear()
    {
        mAmbient.clear(); mDefaultRadiance.clear(); mLocalRadiance.clear(); mMaxProbeLod=0;
    }
    bool ready() const { return mAmbient.ready() && mDefaultRadiance.ready() && mLocalRadiance.ready(); }
    bool validFor(Id frame) const { return ready() && mAmbient.validFor(frame); }
    Id frame() const { return mAmbient.frame(); }
    Id revision() const { return mAmbient.revision(); }
    const AlphaProbeSnapshot& ambient() const { return mAmbient; }
    const WaterProbeSnapshot& defaultRadiance() const { return mDefaultRadiance; }
    const WaterProbeArraySnapshot& localRadiance() const { return mLocalRadiance; }
    float maxProbeLod() const { return mMaxProbeLod; }
};
}
