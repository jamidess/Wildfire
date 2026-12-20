// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water_probe.h"

#include <cstring>
#include <limits>

namespace firedodo_native
{
enum class SpatialProbeCheck { Ready, InvalidIdentity, InvalidData, Limit };

// An owned camera-space selector and its compact cube mapping. This packet
// contains metadata only; image ownership belongs to a separate typed provider.
// Its raw layout is shared with the existing ordinary spatial probe shaders.
class SpatialProbeVolumeSnapshot
{
    Id mFrame=0,mRevision=0;
    std::uint32_t mProbeLevel=0;
    WaterProbeVolumeSnapshot mVolume;
    std::array<float,9> mEnvironmentTransform{{1,0,0,0,1,0,0,0,1}};
    std::vector<std::uint32_t> mCubeIndices;
    std::vector<std::uint8_t> mVolumeBytes;
public:
    static constexpr std::size_t boxOffset=0,sphereOffset=16384,parameterOffset=20480;
    static constexpr std::size_t indexOffset=24576,neighborOffset=28672,bucketOffset=45056;
    static constexpr std::size_t countOffset=46080,byteSize=46096;

    SpatialProbeCheck capture(Id frame,Id revision,std::uint32_t probeLevel,
        WaterProbeVolumeSnapshot volume,
        std::array<float,9> environmentTransform={{1,0,0,0,1,0,0,0,1}})
    {
        clear();
        if(!frame || !revision || !volume.ready() ||
           volume.frame()!=frame || volume.revision()!=revision)
            return SpatialProbeCheck::InvalidIdentity;
        if(probeLevel<1 || probeLevel>3 || volume.influences()[0].index[0]!=0 ||
           volume.influences()[0].index[3]!=0)
            return SpatialProbeCheck::InvalidData;
        for(float value:environmentTransform)
            if(!std::isfinite(value)) return SpatialProbeCheck::InvalidData;

        std::array<std::int32_t,258> remap{}; remap.fill(-1);
        std::vector<std::uint32_t> cubes{0}; remap[0]=0;
        std::size_t neighborCount=0;
        for(const auto& influence:volume.influences())
        {
            if(influence.index[3]==std::numeric_limits<std::int32_t>::min())
                return SpatialProbeCheck::InvalidData;
            const auto cube=static_cast<std::size_t>(influence.index[0]);
            if(remap[cube]<0)
            {
                remap[cube]=static_cast<std::int32_t>(cubes.size());
                cubes.push_back(static_cast<std::uint32_t>(cube));
            }
            neighborCount+=(influence.neighbors.size()+3)&~std::size_t(3);
            if(neighborCount>4096) return SpatialProbeCheck::Limit;
        }

        std::vector<std::uint8_t> bytes(byteSize,0);
        std::size_t neighborCursor=0;
        for(std::size_t index=0;index<volume.influences().size();++index)
        {
            const auto& influence=volume.influences()[index];
            std::memcpy(bytes.data()+boxOffset+index*16*sizeof(float),
                influence.box.data(),sizeof(influence.box));
            std::memcpy(bytes.data()+sphereOffset+index*4*sizeof(float),
                influence.sphere.data(),sizeof(influence.sphere));
            std::memcpy(bytes.data()+parameterOffset+index*4*sizeof(float),
                influence.parameters.data(),sizeof(influence.parameters));
            auto identity=influence.index;
            identity[0]=remap[static_cast<std::size_t>(identity[0])];
            if(identity[1]<0) { identity[1]=-1; identity[2]=0; }
            else if(influence.neighbors.empty()) identity[1]=0;
            else
            {
                // Neighbors name influence rows, never cube-array elements.
                // Preserve their original order and duplicates while packing.
                identity[1]=static_cast<std::int32_t>(neighborCursor/4);
                std::memcpy(bytes.data()+neighborOffset+neighborCursor*sizeof(std::int32_t),
                    influence.neighbors.data(),influence.neighbors.size()*sizeof(std::int32_t));
                neighborCursor=(neighborCursor+influence.neighbors.size()+3)&~std::size_t(3);
            }
            std::memcpy(bytes.data()+indexOffset+index*4*sizeof(std::int32_t),
                identity.data(),sizeof(identity));
        }
        std::memcpy(bytes.data()+bucketOffset,volume.buckets().data(),sizeof(volume.buckets()));
        const std::array<std::int32_t,4> counts{{
            static_cast<std::int32_t>(volume.influences().size()),
            static_cast<std::int32_t>(probeLevel),static_cast<std::int32_t>(cubes.size()),0}};
        std::memcpy(bytes.data()+countOffset,counts.data(),sizeof(counts));

        mFrame=frame; mRevision=revision; mProbeLevel=probeLevel;
        mVolume=std::move(volume); mEnvironmentTransform=environmentTransform;
        mCubeIndices=std::move(cubes); mVolumeBytes=std::move(bytes);
        return SpatialProbeCheck::Ready;
    }

    void clear()
    {
        mFrame=mRevision=0; mProbeLevel=0; mVolume.clear();
        mEnvironmentTransform={{1,0,0,0,1,0,0,0,1}};
        mCubeIndices.clear(); mVolumeBytes.clear();
    }
    bool ready() const
    {
        return mFrame && mRevision && mProbeLevel && mVolume.ready() &&
            !mCubeIndices.empty() && mVolumeBytes.size()==byteSize;
    }
    bool validFor(Id frame) const { return ready() && mFrame==frame; }
    Id frame() const { return mFrame; }
    Id revision() const { return mRevision; }
    std::uint32_t probeLevel() const { return mProbeLevel; }
    const WaterProbeVolumeSnapshot& volume() const { return mVolume; }
    const std::array<float,9>& environmentTransform() const { return mEnvironmentTransform; }
    const std::vector<std::uint32_t>& cubeIndices() const { return mCubeIndices; }
    const std::vector<std::uint8_t>& volumeBytes() const { return mVolumeBytes; }
};
}
