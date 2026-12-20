// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Value-only admission for the explicitly bounded ordinary scene consumer.
// This is main-view metadata, never a probe source context or feedback pair.
#pragma once

#include "firedodo_native_probe_source_identity.h"
#include "firedodo_native_spatial_probe.h"
#include <cmath>
#include <utility>

namespace firedodo_native
{
inline bool probeOrdinaryViewValid(const std::array<float,16>& view)
{
    // The main-view observation must be finite and invertible. Keep this
    // portable check independent of the considerably wider source-capture API.
    double matrix[4][4]{};
    for(unsigned row=0;row<4;++row)for(unsigned column=0;column<4;++column)
    {
        const float value=view[column*4+row];
        if(!std::isfinite(value))return false;
        matrix[row][column]=value;
    }
    for(unsigned column=0;column<4;++column)
    {
        unsigned pivot=column;
        for(unsigned row=column+1;row<4;++row)
            if(std::abs(matrix[row][column])>std::abs(matrix[pivot][column]))pivot=row;
        if(std::abs(matrix[pivot][column])<1.e-15)return false;
        if(pivot!=column)for(unsigned at=column;at<4;++at)std::swap(matrix[column][at],matrix[pivot][at]);
        for(unsigned row=column+1;row<4;++row)
        {
            const double factor=matrix[row][column]/matrix[column][column];
            for(unsigned at=column;at<4;++at)matrix[row][at]-=factor*matrix[column][at];
        }
    }
    return true;
}

inline bool probeOrdinaryMixedDefaultProfile(const ReflectionProbeUpdateConfig& config)
{
    return config.valid() && config.sourceDomain==ReflectionProbeSourceDomain::DefaultEnvironment &&
        config.probeLevel>=1 && config.probeLevel<=3 && !config.shadows;
}

inline bool probeOrdinaryMixedPublicationProfile(const ReflectionProbeUpdateConfig& defaults,
    const ReflectionProbeUpdateConfig& publication,std::uint32_t cubeIndex)
{
    return probeOrdinaryMixedDefaultProfile(defaults) && publication.valid() &&
        publication.resolution==defaults.resolution && publication.probeLevel==defaults.probeLevel &&
        publication.shadows==defaults.shadows && publication.sourceDomain==(cubeIndex==0?
            ReflectionProbeSourceDomain::DefaultEnvironment:
            ReflectionProbeSourceDomain::BoundedEnvironmentGeometry);
}

struct ProbeOrdinarySelectionObservation
{
    Id frame=0,revision=0,managerEpoch=0;
    std::array<float,16> view{};
    SpatialProbeVolumeSnapshot spatial;
    // Actual manager identities in original influence order. The compact cube
    // order is independently owned by spatial and is never a source identity.
    std::vector<ProbeSourceIdentity> rows;

    bool valid() const
    {
        if(!frame || frame==invalidCompletion || !revision || revision==invalidCompletion ||
            !managerEpoch || managerEpoch==invalidCompletion || !probeOrdinaryViewValid(view) ||
            !spatial.validFor(frame) || spatial.revision()!=revision || spatial.probeLevel()<1 ||
            spatial.probeLevel()>3 || rows.size()!=spatial.volume().influences().size() || rows.empty() ||
            rows[0].cubeIndex!=0 || spatial.cubeIndices().empty() || spatial.cubeIndices()[0]!=0)
            return false;
        for(std::size_t index=0;index<rows.size();++index)
        {
            const auto& row=rows[index]; const auto& influence=spatial.volume().influences()[index];
            // The supported ordinary profile is settled: never Direct's .5/0
            // multipliers or reset-fade source feedback. Ambiance and influence
            // fade retain their original, independently meaningful values.
            if(!row.valid() || row.managerEpoch!=managerEpoch || row.cubeIndex!=influence.index[0] ||
                influence.parameters[0]<0.f || influence.parameters[0]>64.f ||
                influence.parameters[1]!=1.f || influence.parameters[2]<0.f || influence.parameters[2]>1.f)
                return false;
            for(std::size_t prior=0;prior<index;++prior)
                if(rows[prior].sourceSerial==row.sourceSerial || rows[prior].cubeIndex==row.cubeIndex)
                    return false;
        }
        if(rows.size()!=spatial.cubeIndices().size())return false;
        for(std::uint32_t cube:spatial.cubeIndices())
        {
            bool found=false;
            for(const auto& row:rows)if(row.cubeIndex==static_cast<std::int32_t>(cube))found=true;
            if(!found)return false;
        }
        return true;
    }
};
}
