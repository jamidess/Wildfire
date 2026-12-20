// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_sky_texture.h"

#include <array>
#include <limits>

namespace firedodo_native
{
enum class DirectionalShadowMaskFormat { R8, R32Float, SRGBA8 };

// Only the component that controls the stock shadow silhouette. For normal
// alpha this is one byte rather than RGBA. Selected floating-point channels
// retain their exact bits. Selected sRGB color channels retain encoded bytes
// and an sRGB SRV so the original hardware decoder runs BEFORE filtering.
struct DirectionalShadowMaskImage
{
    std::uint64_t resource=0,revision=0;
    std::uint32_t selector=6406;
    DirectionalShadowMaskFormat format=DirectionalShadowMaskFormat::R8;
    SkyTextureWrap u=SkyTextureWrap::Clamp,v=SkyTextureWrap::Clamp;
    SkyTextureFilter filter=SkyTextureFilter::Linear;
    std::optional<std::uint32_t> lastMip;
    std::vector<SkyTextureMip> mips;
    static constexpr std::uint64_t maxBytes=SkyTextureSnapshot::maxBytes;
    unsigned bytesPerPixel() const { return format==DirectionalShadowMaskFormat::R8?1u:4u; }
    std::uint64_t bytes() const { std::uint64_t total=0; for(const auto& mip:mips) total+=mip.bytes.size(); return total; }
    SkyTextureCheck validate() const
    {
        if(!resource || !revision) return SkyTextureCheck::InvalidIdentity;
        if(static_cast<unsigned>(format)>static_cast<unsigned>(DirectionalShadowMaskFormat::SRGBA8) ||
            static_cast<unsigned>(u)>static_cast<unsigned>(SkyTextureWrap::Mirror) ||
            static_cast<unsigned>(v)>static_cast<unsigned>(SkyTextureWrap::Mirror) ||
            static_cast<unsigned>(filter)>static_cast<unsigned>(SkyTextureFilter::NearestMipLinear) ||
            (selector!=0 && selector!=1 && (selector<6403 || selector>6406))) return SkyTextureCheck::Unsupported;
        if(mips.empty()) return SkyTextureCheck::Missing;
        if(mips.size()>14) return SkyTextureCheck::Limit;
        if(lastMip && (*lastMip>=14 || mips.size()!=std::size_t(*lastMip)+1)) return SkyTextureCheck::InvalidData;
        if(format==DirectionalShadowMaskFormat::SRGBA8 && (selector<6403 || selector>6405))
            return SkyTextureCheck::InvalidData;
        std::uint64_t total=0; std::uint32_t width=mips[0].width,height=mips[0].height;
        for(std::size_t level=0;level<mips.size();++level)
        {
            const auto& mip=mips[level];
            if(!mip.width || !mip.height || mip.width!=width || mip.height!=height) return SkyTextureCheck::InvalidData;
            if(width>8192 || height>8192) return SkyTextureCheck::Limit;
            const std::uint64_t count=std::uint64_t(width)*height*bytesPerPixel();
            if(count>maxBytes-total) return SkyTextureCheck::Limit;
            if(count!=mip.bytes.size()) return SkyTextureCheck::InvalidData;
            total+=count;
            if(format==DirectionalShadowMaskFormat::R32Float)
                for(std::size_t at=0;at<mip.bytes.size();at+=4)
                {
                    float value=0; std::memcpy(&value,mip.bytes.data()+at,4);
                    if(!std::isfinite(value)) return SkyTextureCheck::InvalidData;
                }
            if(width==1 && height==1 && level+1<mips.size()) return SkyTextureCheck::InvalidData;
            width=width>1?width/2:1; height=height>1?height/2:1;
        }
        if(skyTextureUsesMips(filter) && !lastMip && (mips.back().width!=1 || mips.back().height!=1))
            return SkyTextureCheck::InvalidData;
        return SkyTextureCheck::Ready;
    }
};

inline std::uint64_t directionalShadowMaskContentRevision(const DirectionalShadowMaskImage& image)
{
    std::uint64_t hash=1469598103934665603ull;
    const auto byte=[&](std::uint8_t value) { hash^=value; hash*=1099511628211ull; };
    const auto word=[&](std::uint64_t value) { for(unsigned shift=0;shift<64;shift+=8) byte(std::uint8_t(value>>shift)); };
    word(image.selector); word(static_cast<unsigned>(image.format)); word(static_cast<unsigned>(image.u));
    word(static_cast<unsigned>(image.v)); word(static_cast<unsigned>(image.filter));
    word(image.lastMip.has_value()); word(image.lastMip?*image.lastMip:0); word(image.mips.size());
    for(const auto& mip:image.mips)
    { word(mip.width); word(mip.height); word(mip.bytes.size()); for(auto value:mip.bytes) byte(value); }
    return hash?hash:1;
}

inline SkyTextureCheck packDirectionalShadowMask(const SkyTextureSnapshot& source,std::uint32_t selector,
    DirectionalShadowMaskImage& output)
{
    output={};
    const auto checked=source.validate(); if(checked!=SkyTextureCheck::Ready) return checked;
    if(source.role!=SkyTextureRole::Environment ||
        (selector!=0 && selector!=1 && (selector<6403 || selector>6406))) return SkyTextureCheck::Unsupported;
    try
    {
        DirectionalShadowMaskImage candidate; candidate.resource=source.resource; candidate.selector=selector;
        candidate.u=source.u; candidate.v=source.v; candidate.filter=source.filter; candidate.lastMip=source.lastMip;
        const bool constant=selector<2; const unsigned channel=constant?0:selector-6403;
        candidate.format=constant?DirectionalShadowMaskFormat::R8:
            source.format==SkyTextureFormat::LinearRGBA32F?DirectionalShadowMaskFormat::R32Float:
            source.format==SkyTextureFormat::SRGBA8 && channel<3?DirectionalShadowMaskFormat::SRGBA8:
                DirectionalShadowMaskFormat::R8;
        for(const auto& sourceMip:source.mips)
        {
            SkyTextureMip mip; mip.width=sourceMip.width; mip.height=sourceMip.height;
            const std::size_t count=std::size_t(mip.width)*mip.height;
            mip.bytes.resize(count*candidate.bytesPerPixel());
            for(std::size_t pixel=0;pixel<count;++pixel)
            {
                if(constant) mip.bytes[pixel]=selector?255:0;
                else if(candidate.format==DirectionalShadowMaskFormat::R8)
                    mip.bytes[pixel]=sourceMip.bytes[pixel*4+channel];
                else if(candidate.format==DirectionalShadowMaskFormat::R32Float)
                    std::memcpy(mip.bytes.data()+pixel*4,sourceMip.bytes.data()+pixel*16+channel*4,4);
                else
                {
                    const auto encoded=sourceMip.bytes[pixel*4+channel];
                    mip.bytes[pixel*4]=mip.bytes[pixel*4+1]=mip.bytes[pixel*4+2]=encoded;
                    mip.bytes[pixel*4+3]=255;
                }
            }
            candidate.mips.push_back(std::move(mip));
        }
        candidate.revision=directionalShadowMaskContentRevision(candidate);
        const auto result=candidate.validate(); if(result!=SkyTextureCheck::Ready) return result;
        output=std::move(candidate); return SkyTextureCheck::Ready;
    }
    catch(...) { return SkyTextureCheck::Limit; }
}
}
