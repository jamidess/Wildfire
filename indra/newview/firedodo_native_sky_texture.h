// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_mip_bytes.h"
#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>
#include <cmath>
#include <cstring>
#include <optional>

namespace firedodo_native
{
enum class SkyTextureRole {
    Environment, Rainbow, Halo, CloudCurrent, CloudNext, StarBloom,
    SunCurrent, SunNext, Moon
};
enum class SkyTextureFormat { LinearRGBA8, SRGBA8, LinearRGBA32F };
enum class SkyTextureWrap { Clamp, Repeat, Mirror };
enum class SkyTextureFilter { Point, Linear, Trilinear, NearestMipLinear };
inline bool skyTextureUsesMips(SkyTextureFilter filter)
{ return filter==SkyTextureFilter::Trilinear || filter==SkyTextureFilter::NearestMipLinear; }
enum class SkyTextureCheck { Ready, Missing, InvalidIdentity, Unsupported, Limit, InvalidData };
struct SkyTextureMip
{
    std::uint32_t width=0,height=0;
    MipByteBuffer bytes; // tightly packed rows; row 0 is UV v=0
};
// Portable owned content, not a GPU resource or permission to submit a frame.
// Identity must change when pixels OR sampler interpretation change. Producer
// supplies selected base mip as level 0, never an implicit GL mip/handle.
struct SkyTextureSnapshot
{
    std::uint64_t resource=0,revision=0;
    SkyTextureRole role=SkyTextureRole::Environment;
    SkyTextureFormat format=SkyTextureFormat::LinearRGBA8;
    SkyTextureWrap u=SkyTextureWrap::Clamp,v=SkyTextureWrap::Clamp;
    SkyTextureFilter filter=SkyTextureFilter::Linear;
    // Inclusive last accessible mip, rebased to zero. A producer must state
    // an explicit limit to admit a chain ending before 1x1. Native SRVs must
    // expose exactly this range, not generate additional smaller levels.
    std::optional<std::uint32_t> lastMip;
    std::vector<SkyTextureMip> mips;
    static constexpr std::uint64_t maxBytes=64ull*1024*1024;
    SkyTextureCheck validate() const
    {
        if(!resource || !revision) return SkyTextureCheck::InvalidIdentity;
        if(static_cast<unsigned>(role)>static_cast<unsigned>(SkyTextureRole::Moon)
            || static_cast<unsigned>(format)>static_cast<unsigned>(SkyTextureFormat::LinearRGBA32F)
            || static_cast<unsigned>(u)>static_cast<unsigned>(SkyTextureWrap::Mirror)
            || static_cast<unsigned>(v)>static_cast<unsigned>(SkyTextureWrap::Mirror)
            || static_cast<unsigned>(filter)>static_cast<unsigned>(SkyTextureFilter::NearestMipLinear)) return SkyTextureCheck::Unsupported;
        if(mips.empty()) return SkyTextureCheck::Missing;
        if(mips.size()>14) return SkyTextureCheck::Limit;
        if(lastMip && (*lastMip>=14 || mips.size()!=std::size_t(*lastMip)+1))
            return SkyTextureCheck::InvalidData;
        const std::uint64_t stride=format==SkyTextureFormat::LinearRGBA32F ? 16 : 4;
        std::uint64_t total=0;
        std::uint32_t w=mips[0].width,h=mips[0].height;
        for(std::size_t i=0;i<mips.size();++i)
        {
            const auto& mip=mips[i];
            if(!mip.width || !mip.height) return SkyTextureCheck::InvalidData;
            if(mip.width>8192 || mip.height>8192) return SkyTextureCheck::Limit;
            if(mip.width!=w || mip.height!=h) return SkyTextureCheck::InvalidData;
            const std::uint64_t bytes=std::uint64_t(w)*h*stride;
            if(bytes>maxBytes-total) return SkyTextureCheck::Limit;
            if(mip.bytes.size()!=bytes) return SkyTextureCheck::InvalidData;
            total+=bytes;
            if(format==SkyTextureFormat::LinearRGBA32F)
                for(std::size_t at=0;at<mip.bytes.size();at+=4)
                {
                    float value=0; std::memcpy(&value,mip.bytes.data()+at,4);
                    if(!std::isfinite(value)) return SkyTextureCheck::InvalidData;
                }
            if(w==1 && h==1 && i+1<mips.size()) return SkyTextureCheck::InvalidData;
            w=w>1?w/2:1; h=h>1?h/2:1;
        }
        if(skyTextureUsesMips(filter) && !lastMip && (mips.back().width!=1 || mips.back().height!=1))
            return SkyTextureCheck::InvalidData;
        return SkyTextureCheck::Ready;
    }
};

// Stable revision of the owned interpretation and bytes. The source resource
// identifies the GL object; this revision changes when that object's captured
// sampler state, mip topology or pixels change. It deliberately excludes the
// resource/revision fields themselves.
inline std::uint64_t skyTextureContentRevision(const SkyTextureSnapshot& texture)
{
    std::uint64_t hash=1469598103934665603ull;
    const auto byte=[&](std::uint8_t value) { hash^=value; hash*=1099511628211ull; };
    const auto word=[&](std::uint64_t value) {
        for(unsigned shift=0;shift<64;shift+=8) byte(static_cast<std::uint8_t>(value>>shift));
    };
    word(static_cast<unsigned>(texture.role)); word(static_cast<unsigned>(texture.format));
    word(static_cast<unsigned>(texture.u)); word(static_cast<unsigned>(texture.v));
    word(static_cast<unsigned>(texture.filter)); word(texture.lastMip.has_value());
    word(texture.lastMip ? *texture.lastMip : 0); word(texture.mips.size());
    for(const auto& mip:texture.mips)
    {
        word(mip.width); word(mip.height); word(mip.bytes.size());
        for(const auto value:mip.bytes) byte(value);
    }
    return hash ? hash : 1;
}

inline void shareSkyTextureMips(SkyTextureSnapshot& texture)
{
    for(auto& mip:texture.mips) mip.bytes.share();
}

inline std::uint64_t skyTextureMipBytes(const SkyTextureSnapshot& texture) noexcept
{
    std::uint64_t total=0;
    for(const auto& mip:texture.mips) total+=mip.bytes.size();
    return total;
}

// Per-face GL texture readback cache. Valid only within a single cube-face
// capture scope and cleared whenever the face begins, cancels, or seals.
class GlSkyTextureFaceCache
{
public:
    struct TerrainRevisionEntry
    {
        std::uint32_t role=0;
        std::array<std::uint8_t,4> swizzle{};
        std::uint8_t format=0,u=0,v=0,filter=0;
        bool hasLastMip=false;
        std::uint32_t lastMip=0;
        std::uint64_t revision=0;
    };
    struct Entry
    {
        std::uint32_t texture=0;
        std::int32_t base=0,width0=0,height0=0,internalFormat0=0,srgbDecode=0;
        std::int32_t minFilter=0,magFilter=0,wrapS=0,wrapT=0;
        SkyTextureSnapshot snapshot;
        std::uint64_t totalBytes=0;
        std::uint64_t lastUse=0;
        bool chargedOnFace=false;
        std::vector<TerrainRevisionEntry> terrainRevisions;
    };

    static constexpr std::uint64_t maxCachedBytes=2048ull*1024ull*1024ull;

private:
    std::unordered_map<std::uint32_t,Entry> mEntries;
    std::uint64_t mCachedBytes=0,mClock=0;
    std::size_t mHits=0,mMisses=0;

    void evictOne(bool allowChargedOnFace) noexcept
    {
        auto victim=mEntries.end();
        for(auto it=mEntries.begin();it!=mEntries.end();++it)
        {
            if(!allowChargedOnFace && it->second.chargedOnFace)continue;
            if(victim==mEntries.end() || it->second.lastUse<victim->second.lastUse)
                victim=it;
        }
        if(victim!=mEntries.end())
        {
            if(mCachedBytes>=victim->second.totalBytes)mCachedBytes-=victim->second.totalBytes;
            else mCachedBytes=0;
            mEntries.erase(victim);
        }
    }

public:
    void clear() noexcept
    {
        mEntries.clear();
        mCachedBytes=0;
        mClock=0;
        mHits=0;
        mMisses=0;
    }
    void clearFaceCharges() noexcept
    {
        for(auto& pair:mEntries)pair.second.chargedOnFace=false;
    }
    void invalidate(std::uint32_t texture) noexcept
    {
        const auto it=mEntries.find(texture);
        if(it!=mEntries.end())
        {
            if(mCachedBytes>=it->second.totalBytes)mCachedBytes-=it->second.totalBytes;
            else mCachedBytes=0;
            mEntries.erase(it);
        }
    }
    Entry* find(std::uint32_t texture) noexcept
    {
        const auto it=mEntries.find(texture);
        if(it==mEntries.end())return nullptr;
        it->second.lastUse=++mClock;
        return &it->second;
    }
    const Entry* find(std::uint32_t texture) const noexcept
    {
        const auto it=mEntries.find(texture);
        return it!=mEntries.end() ? &it->second : nullptr;
    }
    Entry& store(std::uint32_t texture,Entry value)
    {
        invalidate(texture);
        while(!mEntries.empty() && value.totalBytes<=maxCachedBytes &&
            mCachedBytes>maxCachedBytes-value.totalBytes)
        {
            const std::size_t before=mEntries.size();
            evictOne(false);
            if(mEntries.size()==before)evictOne(true);
            if(mEntries.size()==before)break;
        }
        value.lastUse=++mClock;
        mCachedBytes+=value.totalBytes;
        auto& dst=mEntries[texture];
        dst=std::move(value);
        return dst;
    }
    void markCharged(std::uint32_t texture) noexcept
    {
        const auto it=mEntries.find(texture);
        if(it!=mEntries.end())it->second.chargedOnFace=true;
    }
    void recordHit() noexcept { ++mHits; }
    void recordMiss() noexcept { ++mMisses; }
    std::size_t hits() const noexcept { return mHits; }
    std::size_t misses() const noexcept { return mMisses; }
    std::size_t size() const noexcept { return mEntries.size(); }
    std::uint64_t cachedBytes() const noexcept { return mCachedBytes; }
};
}
