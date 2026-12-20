// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "v2math.h"
#include "v3math.h"

#include <array>

class LLFace;

struct FiredodoEmbossDirections
{
    LLVector3 nudgedSun{0.f, 0.f, 1.f};
    LLVector3 rawMoon{0.f, 0.f, 0.f};

    LLVector3 primary() const noexcept
    {
        return nudgedSun.mV[VZ] > 0.f ? nudgedSun : rawMoon;
    }
};

struct FiredodoEmbossDirectionProof
{
    bool forceLegacy = false;
    const LLFace* watchedFace = nullptr;
    U32 nativeReads = 0;
    U32 legacyReads = 0;
    U32 uv1Writes = 0;
    bool overflow = false;
    FiredodoEmbossDirections directions;
    LLVector3 primary;
    std::array<LLVector2, 256> uv1{};
};

LLVector3 firedodoNudgeEmbossSun(const LLVector3& sun_dir_cfr) noexcept;
void firedodoResetEmbossDirections() noexcept;
void firedodoPublishEmbossSun(const LLVector3& nudged) noexcept;
void firedodoPublishEmbossMoon(const LLVector3& raw) noexcept;
LLVector3 firedodoReadEmbossLightDirection(const LLFace* face, FiredodoEmbossDirectionProof*& observed) noexcept;

FiredodoEmbossDirectionProof* firedodoExchangeEmbossDirectionProofForTest(FiredodoEmbossDirectionProof* proof) noexcept;
FiredodoEmbossDirections firedodoExchangeEmbossDirectionsForTest(const FiredodoEmbossDirections& directions) noexcept;
