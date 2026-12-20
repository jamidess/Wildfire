// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>

namespace firedodo_native
{
struct ImpostorSourceBounds
{
    std::array<float,3> minimum{},maximum{};
    bool valid() const noexcept {
        for(unsigned axis=0;axis<minimum.size();++axis)
            if(!std::isfinite(minimum[axis]) || !std::isfinite(maximum[axis]) || minimum[axis]>maximum[axis]) return false;
        return true;
    }
};

// Every input is an AABB in the same source world/agent coordinate frame.
// Union the certified roots explicitly: cached avatar extents can omit a new
// attachment or deliberately exclude a large one. Do not clamp or trim it.
inline bool mergeImpostorSourceBounds(const ImpostorSourceBounds& avatarAndHair,
    const ImpostorSourceBounds* attachments,std::size_t count,ImpostorSourceBounds& output) noexcept
{
    if(!avatarAndHair.valid() || count>2 || (count && !attachments)) return false;
    auto candidate=avatarAndHair;
    for(std::size_t at=0;at<count;++at) {
        if(!attachments[at].valid()) return false;
        for(unsigned axis=0;axis<candidate.minimum.size();++axis) {
            candidate.minimum[axis]=(std::min)(candidate.minimum[axis],attachments[at].minimum[axis]);
            candidate.maximum[axis]=(std::max)(candidate.maximum[axis],attachments[at].maximum[axis]);
        }
    }
    output=candidate;
    return true;
}

struct ImpostorSourceFrustumFit
{
    std::array<float,2> halfDimensions{},oldNdcMax{},newNdcMax{};
};

// All eight corners are already in the actual right-handed source eye space,
// looking along -Z. Fit their angular extent, rather than treating the volume
// as a flat rectangle at centerDistance. The source eye and look-at stay fixed.
inline bool fitImpostorSourceFrustum(const std::array<std::array<float,3>,8>& eyeCorners,
    float centerDistance,const std::array<float,2>& inheritedHalfDimensions,
    unsigned width,unsigned height,float nearZ,float farZ,ImpostorSourceFrustumFit& output) noexcept
{
    if(!std::isfinite(centerDistance) || !std::isfinite(nearZ) || !std::isfinite(farZ) ||
       nearZ<=0 || farZ<=nearZ || centerDistance<=nearZ || centerDistance>=farZ ||
       width<3 || height<3 || width>16384 || height>16384) return false;
    for(float half:inheritedHalfDimensions) if(!std::isfinite(half) || half<=0) return false;
    std::array<double,2> slope{};
    for(const auto& corner:eyeCorners) {
        for(float value:corner) if(!std::isfinite(value)) return false;
        const double distance=-double(corner[2]);
        if(distance<=nearZ || distance>=farZ) return false;
        for(unsigned axis=0;axis<2;++axis)
            slope[axis]=(std::max)(slope[axis],std::abs(double(corner[axis]))/distance);
    }
    ImpostorSourceFrustumFit candidate;
    const std::array<unsigned,2> extent{{width,height}};
    for(unsigned axis=0;axis<2;++axis) {
        // NDC spans two units: one whole source pixel at BOTH boundaries.
        const double ndcLimit=1.0-2.0/double(extent[axis]);
        const double angularHalf=double(centerDistance)*slope[axis];
        const double wanted=(std::max)(double(inheritedHalfDimensions[axis]),angularHalf/ndcLimit);
        if(!std::isfinite(wanted) || wanted>std::numeric_limits<float>::max()) return false;
        float half=static_cast<float>(wanted);
        if(double(half)<wanted) half=std::nextafter(half,std::numeric_limits<float>::infinity());
        if(!std::isfinite(half)) return false;
        const double oldMaximum=angularHalf/inheritedHalfDimensions[axis],newMaximum=angularHalf/half;
        if(!std::isfinite(oldMaximum) || oldMaximum>std::numeric_limits<float>::max() ||
           !std::isfinite(newMaximum) || newMaximum>ndcLimit) return false;
        candidate.halfDimensions[axis]=half;
        candidate.oldNdcMax[axis]=static_cast<float>(oldMaximum);
        candidate.newNdcMax[axis]=static_cast<float>(newMaximum);
    }
    output=candidate; return true;
}
}
