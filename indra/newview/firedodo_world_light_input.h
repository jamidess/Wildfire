// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "llpointer.h"
#include "stdtypes.h"

#include <span>

class LLDrawable;
struct FiredodoCameraLateralProjection;
struct FiredodoFinalWorldGroups;

struct FiredodoWorldLightInput
{
    std::span<const LLPointer<LLDrawable>> registered;
    bool legacyForTest = false;
};

// The deferred entry provides this view for the synchronous call. A null input
// means a direct caller did not supply registered lights.
bool firedodoRecordNativeD3D12GBufferPass(
    U32 width, U32 height, const FiredodoCameraLateralProjection* camera_projection,
    const FiredodoFinalWorldGroups* final_world_groups, const FiredodoWorldLightInput* light_input) noexcept;

enum class FiredodoWorldLightInputSource : U8
{
    Unobserved,
    Direct,
    Registered,
    Legacy,
};

struct FiredodoWorldLightHandoffProof
{
    bool forceLegacy = false;
    FiredodoWorldLightInputSource source = FiredodoWorldLightInputSource::Unobserved;
    U32 viewerFrame = 0;
    U32 registeredPublications = 0;
    U32 registeredReads = 0;
    U32 legacyPublications = 0;
    U32 legacyReads = 0;
    U32 registeredEntries = 0;
    U32 liveRegisteredVisits = 0;
    U32 acceptedRegistered = 0;
    U32 acceptedObjectList = 0;
    U32 nativeLightCount = 0;
    U32 projectors = 0;
    bool fullObjectListScan = false;
    bool extendedObjectList = false;
    U64 publishedDigest = 14695981039346656037ull;
    U64 consumedDigest = 14695981039346656037ull;
};

FiredodoWorldLightHandoffProof* firedodoExchangeWorldLightHandoffProofForTest(
    FiredodoWorldLightHandoffProof* proof) noexcept;
FiredodoWorldLightHandoffProof* firedodoWorldLightHandoffProofForTest() noexcept;
std::span<LLDrawable* const> firedodoLegacyWorldLightDrawablesForTest() noexcept;
U64 firedodoHashWorldLightDrawable(U64 digest, const LLDrawable* drawable) noexcept;
