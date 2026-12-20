// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "lluuid.h"

#include <array>

class LLSettingsSky;
class LLViewerFetchedTexture;

struct FiredodoEepSkyTextureWriteProof
{
    bool forceLegacy = false;
    U32 nativePublications = 0;
    U32 legacyPublications = 0;
    U32 nativeAcquisitions = 0;
    // Current and next, in sun, moon, cloud, and bloom order.
    std::array<LLUUID, 8> ids;
    std::array<const LLViewerFetchedTexture*, 8> textures{};
};

bool firedodoOwnActiveEepSkyTextures() noexcept;
void firedodoRefreshActiveEepSkyTextures(const LLSettingsSky* sky);
void firedodoClearActiveEepSkyTextures() noexcept;
void firedodoAddActiveEepSkyTextureStats();
void firedodoPublishLegacyEepSkyTextures(const LLSettingsSky& sky);

FiredodoEepSkyTextureWriteProof* firedodoExchangeEepSkyTextureWriteProofForTest(
    FiredodoEepSkyTextureWriteProof* proof) noexcept;
