// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "stdtypes.h"

#include <array>

enum class FiredodoSkyBeaconSource : U8
{
    None,
    EffectiveEep,
    LegacySky
};

struct FiredodoSkyBeaconBodyProof
{
    std::array<F32, 3> origin{};
    std::array<F32, 3> direction{};
    U32 nativeDraws = 0;
    U32 nativeVertices = 0;
    U32 nativeSubpass = 0;
    U32 nativeTextureName = 0;
    bool nativeBoundRtt = false;
    bool nativeHasViewport = false;
    std::array<F32, 16> nativeMvp{};
    std::array<S32, 4> nativeViewport{};
    std::array<std::array<F32, 3>, 14> nativePositions{};
    std::array<U32, 14> nativeRgba{};
};

struct FiredodoSkyBeaconProof
{
    bool forceLegacy = false;
    bool nativeUi = false;
    U32 calls = 0;
    U32 viewerFrame = 0;
    U32 requestedMask = 0;
    U32 effectiveReads = 0;
    U32 legacyReads = 0;
    FiredodoSkyBeaconSource source = FiredodoSkyBeaconSource::None;
    std::array<FiredodoSkyBeaconBodyProof, 2> bodies{}; // Sun, moon
};

FiredodoSkyBeaconProof* firedodoExchangeSkyBeaconProofForTest(FiredodoSkyBeaconProof* proof) noexcept;

namespace firedodo_sky_beacon
{
// Set only while flushing one observed beacon's immediate-mode vertices.
inline thread_local FiredodoSkyBeaconBodyProof* activeBody = nullptr;
}
