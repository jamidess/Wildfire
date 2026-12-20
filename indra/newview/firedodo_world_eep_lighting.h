// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "lluuid.h"
#include "stdtypes.h"

#include <array>

struct FiredodoWorldEepLighting
{
    U64 revision = 0;
    S32 classicMode = -1;
    S32 sunUp = -1;
    std::array<float, 3> ambient{};
    std::array<float, 3> blueDensity{};
    std::array<float, 3> lightNorm{};
    float cloudShadow = 0.f;
    float hazeDensity = 0.f;
    float densityMultiplier = 0.f;
    float maxY = 0.f;
    float skySunlightScale = 0.f;
    float skyAmbientScale = 0.f;
    std::array<LLUUID, 3> skyTextureIds; // Cloud, sun, moon from the same completed sky revision.

    bool isCurrent(U64 uniformRevision) const noexcept
    {
        return revision != 0 && revision == uniformRevision &&
            (classicMode == 0 || classicMode == 1) && (sunUp == 0 || sunUp == 1);
    }
};

enum class FiredodoWorldEepLightingSource : U8
{
    Unobserved,
    CompletedPacket,
    PublishedEnvironment,
    RetainedEnvironment,
    ForcedLegacy,
    SettingsFallback,
};

struct FiredodoWorldEepLightingReadProof
{
    bool forceLegacy = false;
    bool ready = false;
    FiredodoWorldEepLightingSource source = FiredodoWorldEepLightingSource::Unobserved;
    U32 viewerFrame = 0;
    U32 legacyLookups = 0;
    U32 legacyFields = 0;
    U64 harvest = 0;
    U64 offeredRevision = 0;
    U64 currentRevision = 0;
    U64 publicationRevision = 0;
    std::array<U32, 17> input{};
    std::array<U32, 27> published{};
};

FiredodoWorldEepLightingReadProof* firedodoExchangeWorldEepLightingReadProofForTest(
    FiredodoWorldEepLightingReadProof* proof) noexcept;

enum class FiredodoWorldEepSkyTextureSource : U8
{
    Unobserved,
    Typed,
    ForcedLegacy,
    StaleCurrent,
    AbsentCurrent,
};

struct FiredodoWorldEepSkyTextureRoleProof
{
    LLUUID requestedId;
    LLUUID selectedId;
    U32 slot = 0;
    U64 key = 0;
    bool registryHit = false;
    bool requestedFetch = false;
    bool legacyLookup = false;
};

struct FiredodoWorldEepSkyTextureProof
{
    bool forceLegacy = false;
    U32 viewerFrame = 0;
    U64 inputRevision = 0;
    U64 currentRevision = 0;
    FiredodoWorldEepSkyTextureSource source = FiredodoWorldEepSkyTextureSource::Unobserved;
    std::array<FiredodoWorldEepSkyTextureRoleProof, 3> roles; // Cloud, sun, moon.
};

FiredodoWorldEepSkyTextureProof* firedodoExchangeWorldEepSkyTextureProofForTest(
    FiredodoWorldEepSkyTextureProof* proof) noexcept;

struct FiredodoCameraLateralProjection;
struct FiredodoFinalWorldGroups;
struct FiredodoWorldLightInput;

bool firedodoRecordNativeD3D12GBufferPass(
    U32 width, U32 height, const FiredodoCameraLateralProjection* camera_projection,
    const FiredodoFinalWorldGroups* final_world_groups, const FiredodoWorldLightInput* light_input,
    const FiredodoWorldEepLighting* eep_lighting) noexcept;
