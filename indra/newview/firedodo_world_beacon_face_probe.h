// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "stdtypes.h"

#include <array>
#include <vector>

class LLDrawable;

struct FiredodoWorldBeaconFaceProbe
{
    std::array<const LLDrawable*, 2> watched{};
    std::array<S32, 2> frontFace{-1, -1};
    std::vector<U32> order;
    std::array<U32, 2> frontIndices{};
    U32 staticPackets = 0;
    U32 packetIndices = 0;
};

FiredodoWorldBeaconFaceProbe* firedodoExchangeWorldBeaconFaceProbeForTest(
    FiredodoWorldBeaconFaceProbe*) noexcept;
