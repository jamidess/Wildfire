// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_frame.h"

#include <cmath>
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace firedodo_native
{
enum class WaterProbeCheck { Ready, Missing, InvalidIdentity, InvalidData, Unsupported, Limit };

struct WaterProbeMip
{
    std::uint32_t width=0,height=0;
    // Six faces in OpenGL cube-array layer order, tightly packed RGBA32F.
    std::vector<float> rgba;
};

struct WaterProbeCanonicalization
{
    std::uint64_t nanValues=0;
    std::uint64_t infiniteValues=0;
    std::uint64_t negativeValues=0;

    std::uint64_t total() const
    {
        return nanValues+infiniteValues+negativeValues;
    }
};

// Packed HDR render targets can encode NaN and infinity even though radiance
// is physically finite and nonnegative. Canonicalize only those invalid source
// encodings at the ownership boundary; the published snapshot remains strict.
inline void canonicalizeWaterProbeValue(float& value,float maximum,
    WaterProbeCanonicalization& result)
{
    if(std::isnan(value))
    {
        value=0.f; ++result.nanValues;
    }
    else if(!std::isfinite(value))
    {
        value=std::signbit(value) ? 0.f : maximum;
        ++result.infiniteValues;
    }
    else if(value<0.f)
    {
        value=0.f; ++result.negativeValues;
    }
}

// Read-only ownership boundary for the default/global radiance probe. Local
// influence volumes and the probe UBO deliberately remain outside this gate.
class WaterProbeSnapshot
{
public:
    static constexpr std::uint64_t maxValues=8ull*1024ull*1024ull;

    WaterProbeCheck capture(Id frame,Id revision,Id resource,std::uint32_t arrayCubes,
        std::vector<WaterProbeMip> mips)
    {
        clear();
        if(!frame || !revision || !resource) return WaterProbeCheck::InvalidIdentity;
        if(!arrayCubes || arrayCubes>258 || mips.empty() || mips.size()>14)
            return WaterProbeCheck::InvalidData;
        std::uint64_t values=0;
        std::uint32_t expectedWidth=0,expectedHeight=0;
        for(std::size_t index=0;index<mips.size();++index)
        {
            const auto& mip=mips[index];
            if(!mip.width || !mip.height || mip.width>2048 || mip.height>2048 ||
               mip.width!=mip.height) return WaterProbeCheck::InvalidData;
            if(index && (mip.width!=expectedWidth || mip.height!=expectedHeight))
                return WaterProbeCheck::InvalidData;
            const std::uint64_t count=std::uint64_t(mip.width)*mip.height*6ull*4ull;
            if(count!=mip.rgba.size() || count>maxValues-values)
                return WaterProbeCheck::Limit;
            for(float value:mip.rgba)
                if(!std::isfinite(value) || value<0.f) return WaterProbeCheck::InvalidData;
            values+=count;
            expectedWidth=mip.width>1 ? mip.width/2 : 1;
            expectedHeight=mip.height>1 ? mip.height/2 : 1;
        }
        mFrame=frame; mRevision=revision; mResource=resource;
        mArrayCubes=arrayCubes; mMips=std::move(mips); return WaterProbeCheck::Ready;
    }

    void clear()
    {
        mFrame=mRevision=mResource=0; mArrayCubes=0; mMips.clear();
    }

    bool ready() const { return mFrame && mRevision && mResource && mArrayCubes && !mMips.empty(); }
    Id frame() const { return mFrame; }
    Id revision() const { return mRevision; }
    Id resource() const { return mResource; }
    std::uint32_t arrayCubes() const { return mArrayCubes; }
    const std::vector<WaterProbeMip>& mips() const { return mMips; }
    std::uint64_t valueCount() const
    {
        std::uint64_t count=0; for(const auto& mip:mMips) count+=mip.rgba.size(); return count;
    }
    std::uint64_t contentHash() const
    {
        std::uint64_t hash=1469598103934665603ull;
        const auto bytes=[&](const void* data,std::size_t count)
        {
            const auto* value=static_cast<const std::uint8_t*>(data);
            for(std::size_t index=0;index<count;++index) { hash^=value[index]; hash*=1099511628211ull; }
        };
        bytes(&mFrame,sizeof(mFrame)); bytes(&mRevision,sizeof(mRevision));
        bytes(&mArrayCubes,sizeof(mArrayCubes));
        for(const auto& mip:mMips)
        {
            bytes(&mip.width,sizeof(mip.width)); bytes(&mip.height,sizeof(mip.height));
            bytes(mip.rgba.data(),mip.rgba.size()*sizeof(float));
        }
        return hash;
    }

private:
    Id mFrame=0,mRevision=0,mResource=0;
    std::uint32_t mArrayCubes=0;
    std::vector<WaterProbeMip> mMips;
};

enum class WaterProbeArrayCheck { Ready, Missing, InvalidIdentity, InvalidData, Unsupported, Limit };

struct WaterProbeCubeElement
{
    std::uint32_t cubeIndex=0;
    std::vector<WaterProbeMip> mips;
};

// Read-only ownership boundary for the local radiance elements actually
// referenced by the active influence packet. Default cube zero is excluded.
class WaterProbeArraySnapshot
{
public:
    // Match the supported source-array identity range, independently of the
    // aggregate payload budget. Cube zero remains in the separate default packet.
    static constexpr std::size_t maxCubes=258;
    static constexpr std::uint64_t maxValues=64ull*1024ull*1024ull;

    WaterProbeArrayCheck capture(Id frame,Id revision,Id resource,
        std::uint32_t arrayCubes,std::vector<WaterProbeCubeElement> cubes)
    {
        clear();
        if(!frame || !revision || !resource) return WaterProbeArrayCheck::InvalidIdentity;
        if(!arrayCubes || arrayCubes>258 || cubes.empty()) return WaterProbeArrayCheck::InvalidData;
        if(cubes.size()>maxCubes) return WaterProbeArrayCheck::Limit;
        std::array<bool,258> seen{}; std::uint64_t values=0;
        std::uint32_t referenceWidth=0; std::size_t referenceMipCount=0;
        for(const auto& cube:cubes)
        {
            if(!cube.cubeIndex || cube.cubeIndex>=arrayCubes || seen[cube.cubeIndex] ||
               cube.mips.empty() || cube.mips.size()>14)
                return WaterProbeArrayCheck::InvalidData;
            seen[cube.cubeIndex]=true;
            if(!referenceWidth)
            {
                referenceWidth=cube.mips[0].width; referenceMipCount=cube.mips.size();
            }
            if(cube.mips[0].width!=referenceWidth || cube.mips.size()!=referenceMipCount)
                return WaterProbeArrayCheck::InvalidData;
            std::uint32_t expectedWidth=0,expectedHeight=0;
            for(std::size_t mipIndex=0;mipIndex<cube.mips.size();++mipIndex)
            {
                const auto& mip=cube.mips[mipIndex];
                if(!mip.width || !mip.height || mip.width>2048 || mip.width!=mip.height ||
                   (mipIndex && (mip.width!=expectedWidth || mip.height!=expectedHeight)))
                    return WaterProbeArrayCheck::InvalidData;
                const std::uint64_t count=std::uint64_t(mip.width)*mip.height*6ull*4ull;
                if(count!=mip.rgba.size() || count>maxValues-values)
                    return WaterProbeArrayCheck::Limit;
                for(float value:mip.rgba)
                    if(!std::isfinite(value) || value<0.f) return WaterProbeArrayCheck::InvalidData;
                values+=count; expectedWidth=mip.width>1?mip.width/2:1;
                expectedHeight=mip.height>1?mip.height/2:1;
            }
        }
        mFrame=frame; mRevision=revision; mResource=resource; mArrayCubes=arrayCubes;
        mCubes=std::move(cubes); return WaterProbeArrayCheck::Ready;
    }
    // Explicit metadata-only admission for a source array whose active volume
    // references only the independently owned default cube. An uninitialized
    // packet and an accidental empty ordinary capture remain invalid.
    WaterProbeArrayCheck captureEmpty(Id frame,Id revision,Id resource,
        std::uint32_t arrayCubes)
    {
        clear();
        if(!frame || !revision || !resource) return WaterProbeArrayCheck::InvalidIdentity;
        if(!arrayCubes || arrayCubes>258) return WaterProbeArrayCheck::InvalidData;
        mFrame=frame; mRevision=revision; mResource=resource; mArrayCubes=arrayCubes;
        mEmptyValidated=true; return WaterProbeArrayCheck::Ready;
    }
    void clear()
    {
        mFrame=mRevision=mResource=0; mArrayCubes=0; mCubes.clear(); mEmptyValidated=false;
    }
    bool ready() const
    {
        return mFrame && mRevision && mResource && mArrayCubes &&
            (mEmptyValidated || !mCubes.empty());
    }
    bool emptyValidated() const { return mEmptyValidated; }
    Id frame() const { return mFrame; }
    Id revision() const { return mRevision; }
    Id resource() const { return mResource; }
    std::uint32_t arrayCubes() const { return mArrayCubes; }
    const std::vector<WaterProbeCubeElement>& cubes() const { return mCubes; }
    std::uint64_t valueCount() const
    {
        std::uint64_t count=0; for(const auto& cube:mCubes)
            for(const auto& mip:cube.mips) count+=mip.rgba.size(); return count;
    }
    std::uint64_t contentHash() const
    {
        std::uint64_t hash=1469598103934665603ull;
        const auto bytes=[&](const void* data,std::size_t count)
        {
            const auto* value=static_cast<const std::uint8_t*>(data);
            for(std::size_t index=0;index<count;++index) { hash^=value[index]; hash*=1099511628211ull; }
        };
        bytes(&mFrame,sizeof(mFrame)); bytes(&mRevision,sizeof(mRevision));
        bytes(&mArrayCubes,sizeof(mArrayCubes));
        for(const auto& cube:mCubes)
        {
            bytes(&cube.cubeIndex,sizeof(cube.cubeIndex));
            for(const auto& mip:cube.mips)
            {
                bytes(&mip.width,sizeof(mip.width)); bytes(&mip.height,sizeof(mip.height));
                bytes(mip.rgba.data(),mip.rgba.size()*sizeof(float));
            }
        }
        return hash;
    }

private:
    Id mFrame=0,mRevision=0,mResource=0;
    std::uint32_t mArrayCubes=0;
    std::vector<WaterProbeCubeElement> mCubes;
    bool mEmptyValidated=false;
};

enum class WaterIrradianceCheck { Ready, Missing, InvalidIdentity, InvalidData, Unsupported, Limit };

// Irradiance uses a separate low-resolution cube array and is sampled only at
// LOD zero. Unlike the compact local-radiance packet, element zero is retained
// because it is the default ambient source as well as a normal influence.
class WaterIrradianceArraySnapshot
{
public:
    // Default plus every supported local identity; retain the byte budget below.
    static constexpr std::size_t maxCubes=258;
    static constexpr std::uint64_t maxValues=2ull*1024ull*1024ull;

    WaterIrradianceCheck capture(Id frame,Id revision,Id resource,
        std::uint32_t arrayCubes,std::vector<WaterProbeCubeElement> cubes)
    {
        clear();
        if(!frame || !revision || !resource) return WaterIrradianceCheck::InvalidIdentity;
        if(!arrayCubes || arrayCubes>258 || cubes.empty()) return WaterIrradianceCheck::InvalidData;
        if(cubes.size()>maxCubes) return WaterIrradianceCheck::Limit;
        std::array<bool,258> seen{}; std::uint64_t values=0; std::uint32_t referenceWidth=0;
        for(const auto& cube:cubes)
        {
            if(cube.cubeIndex>=arrayCubes || seen[cube.cubeIndex] || cube.mips.size()!=1)
                return WaterIrradianceCheck::InvalidData;
            seen[cube.cubeIndex]=true; const auto& mip=cube.mips[0];
            if(!mip.width || mip.width!=mip.height || mip.width>256 ||
               (referenceWidth && mip.width!=referenceWidth))
                return WaterIrradianceCheck::InvalidData;
            referenceWidth=mip.width;
            const std::uint64_t count=std::uint64_t(mip.width)*mip.height*6ull*4ull;
            if(count!=mip.rgba.size() || count>maxValues-values)
                return WaterIrradianceCheck::Limit;
            for(float value:mip.rgba)
                if(!std::isfinite(value) || value<0.f) return WaterIrradianceCheck::InvalidData;
            values+=count;
        }
        mFrame=frame; mRevision=revision; mResource=resource; mArrayCubes=arrayCubes;
        mCubes=std::move(cubes); return WaterIrradianceCheck::Ready;
    }
    void clear() { mFrame=mRevision=mResource=0; mArrayCubes=0; mCubes.clear(); }
    bool ready() const { return mFrame && mRevision && mResource && !mCubes.empty(); }
    Id frame() const { return mFrame; }
    Id revision() const { return mRevision; }
    Id resource() const { return mResource; }
    std::uint32_t arrayCubes() const { return mArrayCubes; }
    const std::vector<WaterProbeCubeElement>& cubes() const { return mCubes; }
    std::uint64_t valueCount() const
    {
        std::uint64_t count=0; for(const auto& cube:mCubes) count+=cube.mips[0].rgba.size();
        return count;
    }
    std::uint64_t contentHash() const
    {
        std::uint64_t hash=1469598103934665603ull;
        const auto bytes=[&](const void* data,std::size_t count)
        {
            const auto* value=static_cast<const std::uint8_t*>(data);
            for(std::size_t index=0;index<count;++index) { hash^=value[index]; hash*=1099511628211ull; }
        };
        bytes(&mFrame,sizeof(mFrame)); bytes(&mRevision,sizeof(mRevision));
        bytes(&mArrayCubes,sizeof(mArrayCubes));
        for(const auto& cube:mCubes)
        {
            bytes(&cube.cubeIndex,sizeof(cube.cubeIndex)); const auto& mip=cube.mips[0];
            bytes(&mip.width,sizeof(mip.width)); bytes(&mip.height,sizeof(mip.height));
            bytes(mip.rgba.data(),mip.rgba.size()*sizeof(float));
        }
        return hash;
    }
private:
    Id mFrame=0,mRevision=0,mResource=0; std::uint32_t mArrayCubes=0;
    std::vector<WaterProbeCubeElement> mCubes;
};

enum class WaterProbeVolumeCheck { Ready, Missing, InvalidIdentity, InvalidData, Limit };

struct WaterProbeInfluence
{
    std::array<float,16> box{};
    std::array<float,4> sphere{};
    std::array<float,4> parameters{};
    // cube-array index, ivec4 neighbor block, neighbor count, signed priority.
    std::array<std::int32_t,4> index{};
    std::vector<std::int32_t> neighbors;
};

// Camera-space influence data paired with the live radiance array. Only fields
// consumed by reflectionProbeF are retained; unused box matrices and padding
// from the OpenGL UBO are deliberately not copied.
class WaterProbeVolumeSnapshot
{
public:
    static constexpr std::size_t maxInfluences=256;
    static constexpr std::size_t bucketCount=256;
    static constexpr std::size_t maxNeighborsPerInfluence=64;

    WaterProbeVolumeCheck capture(Id frame,Id revision,Id resource,
        std::uint32_t arrayCubes,std::vector<WaterProbeInfluence> influences,
        std::array<std::int32_t,bucketCount> buckets)
    {
        clear();
        if(!frame || !revision || !resource) return WaterProbeVolumeCheck::InvalidIdentity;
        if(!arrayCubes || arrayCubes>258 || influences.empty() ||
           influences.size()>maxInfluences) return WaterProbeVolumeCheck::InvalidData;
        for(const auto& influence:influences)
        {
            for(float value:influence.sphere) if(!std::isfinite(value))
                return WaterProbeVolumeCheck::InvalidData;
            for(float value:influence.parameters) if(!std::isfinite(value))
                return WaterProbeVolumeCheck::InvalidData;
            if(influence.sphere[3]<=0.f || influence.parameters[0]<0.f ||
               influence.parameters[1]<0.f || influence.parameters[2]<0.f ||
               influence.index[0]<0 ||
               static_cast<std::uint32_t>(influence.index[0])>=arrayCubes)
                return WaterProbeVolumeCheck::InvalidData;
            if(influence.index[3]<0)
                for(float value:influence.box) if(!std::isfinite(value))
                    return WaterProbeVolumeCheck::InvalidData;
            if(influence.index[1]<-1 || influence.index[2]<0 ||
               influence.neighbors.size()>maxNeighborsPerInfluence ||
               influence.neighbors.size()!=static_cast<std::size_t>(influence.index[2]))
                return WaterProbeVolumeCheck::InvalidData;
            if(influence.index[1]<0 && !influence.neighbors.empty())
                return WaterProbeVolumeCheck::InvalidData;
            if(influence.index[1]>=0 &&
               (static_cast<std::uint64_t>(influence.index[1])*4ull+
                influence.neighbors.size()>4096ull))
                return WaterProbeVolumeCheck::Limit;
            for(std::int32_t neighbor:influence.neighbors)
                if(neighbor<0 || static_cast<std::size_t>(neighbor)>=influences.size())
                    return WaterProbeVolumeCheck::InvalidData;
        }
        for(std::int32_t bucket:buckets)
            if(bucket<0 || bucket>static_cast<std::int32_t>(maxInfluences))
                return WaterProbeVolumeCheck::InvalidData;
        mFrame=frame; mRevision=revision; mResource=resource; mArrayCubes=arrayCubes;
        mInfluences=std::move(influences); mBuckets=buckets;
        return WaterProbeVolumeCheck::Ready;
    }

    void clear()
    {
        mFrame=mRevision=mResource=0; mArrayCubes=0; mInfluences.clear(); mBuckets.fill(0);
    }
    bool ready() const { return mFrame && mRevision && mResource && !mInfluences.empty(); }
    Id frame() const { return mFrame; }
    Id revision() const { return mRevision; }
    Id resource() const { return mResource; }
    std::uint32_t arrayCubes() const { return mArrayCubes; }
    const std::vector<WaterProbeInfluence>& influences() const { return mInfluences; }
    const std::array<std::int32_t,bucketCount>& buckets() const { return mBuckets; }
    std::size_t neighborCount() const
    {
        std::size_t count=0; for(const auto& item:mInfluences) count+=item.neighbors.size();
        return count;
    }
    std::uint64_t contentHash() const
    {
        std::uint64_t hash=1469598103934665603ull;
        const auto bytes=[&](const void* data,std::size_t count)
        {
            const auto* value=static_cast<const std::uint8_t*>(data);
            for(std::size_t index=0;index<count;++index) { hash^=value[index]; hash*=1099511628211ull; }
        };
        bytes(&mFrame,sizeof(mFrame)); bytes(&mRevision,sizeof(mRevision));
        bytes(&mArrayCubes,sizeof(mArrayCubes));
        for(const auto& influence:mInfluences)
        {
            bytes(influence.box.data(),influence.box.size()*sizeof(float));
            bytes(influence.sphere.data(),influence.sphere.size()*sizeof(float));
            bytes(influence.parameters.data(),influence.parameters.size()*sizeof(float));
            bytes(influence.index.data(),influence.index.size()*sizeof(std::int32_t));
            bytes(influence.neighbors.data(),influence.neighbors.size()*sizeof(std::int32_t));
        }
        bytes(mBuckets.data(),mBuckets.size()*sizeof(std::int32_t)); return hash;
    }

private:
    Id mFrame=0,mRevision=0,mResource=0;
    std::uint32_t mArrayCubes=0;
    std::vector<WaterProbeInfluence> mInfluences;
    std::array<std::int32_t,bucketCount> mBuckets{};
};
}
