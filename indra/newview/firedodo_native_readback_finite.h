// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <dxgiformat.h>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace firedodo_native {
// Preserve the legacy ldexp decoder's float32 bits, including signed zero and
// its canonical signed quiet NaN. All finite half values are exactly representable.
inline float readbackDecodeHalf(std::uint16_t value) {
    const unsigned exponent=(value>>10)&31;unsigned fraction=value&1023;
    std::uint32_t bits=std::uint32_t(value&0x8000u)<<16;
    if(exponent==31)bits|=fraction?0x7fc00000u:0x7f800000u;
    else if(exponent)bits|=((exponent+112u)<<23)|(fraction<<13);
    else if(fraction) {
        unsigned normalizedExponent=113;
        while(!(fraction&0x400u)) {fraction<<=1;--normalizedExponent;}
        bits|=(normalizedExponent<<23)|((fraction&1023u)<<13);
    }
    float result=0;std::memcpy(&result,&bits,sizeof(result));return result;
}

// Exact IEEE exponent test: includes both signs, signaling/quiet NaNs and
// infinities. Subnormals and signed zero stay finite. No float conversion,
// hashing, min/max or approximate comparison is needed for this predicate.
inline bool readbackFiniteRow(DXGI_FORMAT format,const void* data,std::size_t pixels) {
    if(!data || !pixels)return false;
    const auto* bytes=static_cast<const unsigned char*>(data);
    unsigned components=0;
    switch(format) {
    case DXGI_FORMAT_R32G32B32A32_FLOAT: components=4;break;
    case DXGI_FORMAT_R32G32_FLOAT: components=2;break;
    case DXGI_FORMAT_R32_FLOAT:
    case DXGI_FORMAT_R32_TYPELESS: components=1;break;
    case DXGI_FORMAT_R16_FLOAT:
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
        components=format==DXGI_FORMAT_R16_FLOAT?1:4;
        for(std::size_t p=0;p<pixels;++p)for(unsigned c=0;c<components;++c) {
            std::uint16_t bits=0;std::memcpy(&bits,bytes+(p*components+c)*2,2);
            if((bits&0x7c00u)==0x7c00u)return false;
        }
        return true;
    // Every possible encoded UNORM value is finite. Padding is not pixel data.
    case DXGI_FORMAT_R16G16B16A16_UNORM:
    case DXGI_FORMAT_R10G10B10A2_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM: return true;
    default: return false;
    }
    for(std::size_t p=0;p<pixels;++p)for(unsigned c=0;c<components;++c) {
        std::uint32_t bits=0;std::memcpy(&bits,bytes+(p*components+c)*4,4);
        if((bits&0x7f800000u)==0x7f800000u)return false;
    }
    return true;
}
}
