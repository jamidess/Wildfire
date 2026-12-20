// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Pure adapter-selection predicate shared by the D3D11 transport and D3D12
// native renderer. Native NGX may never cross physical adapter boundaries.
#pragma once

#include <cstdint>

namespace firedodo_native
{
constexpr std::uint32_t nvidiaVendorId=0x10de;
constexpr std::uint32_t amdVendorId=0x1002;
constexpr std::uint32_t intelVendorId=0x8086;
constexpr std::uint32_t microsoftBasicRenderDriverVendorId=0x1414;

struct AdapterIdentity
{
    std::uint32_t low=0;
    std::int32_t high=0;
};

inline bool sameAdapter(AdapterIdentity left,AdapterIdentity right)
{
    return left.low==right.low && left.high==right.high;
}

inline bool eligibleAdapter(std::uint32_t vendor,bool software,
    AdapterIdentity candidate,const AdapterIdentity* required=nullptr)
{
    return vendor==nvidiaVendorId && !software &&
        (!required || sameAdapter(candidate,*required));
}

inline bool eligibleModernD3d12BaseAdapter(std::uint32_t vendor,bool software,
    AdapterIdentity candidate,const AdapterIdentity* required=nullptr) noexcept
{
    return !software && vendor!=0 &&
        vendor!=microsoftBasicRenderDriverVendorId &&
        (!required || sameAdapter(candidate,*required));
}
}

