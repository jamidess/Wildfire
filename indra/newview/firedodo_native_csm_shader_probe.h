// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

struct ID3D12Resource;

enum class FiredodoNativeCsmProbeRoute : unsigned
{
    BindlessKind0 = 1u,
    BindlessKind1,
    BindlessKind2,
    BindlessKind3,
    BindlessDepthWrite,
    ClassicDepthWrite,
    ClassicKind0,
    ClassicKind1,
    ClassicKind2,
    ClassicKind3
};

// Set before constructing the isolated renderer. Only HDR opaque PS variants are transformed.
using FiredodoNativeCsmShaderProbe = bool (*)(FiredodoNativeCsmProbeRoute, std::string_view, std::string&) noexcept;
FiredodoNativeCsmShaderProbe firedodoExchangeNativeCsmShaderProbeForTest(
    FiredodoNativeCsmShaderProbe probe) noexcept;

ID3D12Resource* firedodoGetCompletedPreWaterHdrForTest(std::uint64_t serial) noexcept;
