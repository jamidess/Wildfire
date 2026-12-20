// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_RIGGED_ALPHA_HIGHLIGHT_PROOF_H
#define FIREDODO_RIGGED_ALPHA_HIGHLIGHT_PROOF_H

#include "stdtypes.h"
#include <array>

class LLDrawInfo;
class LLMeshSkinInfo;
class LLSpatialGroup;
class LLVOAvatar;

struct FiredodoRiggedAlphaHighlightProof
{
    const LLMeshSkinInfo* skin = nullptr;
    const LLVOAvatar* avatar = nullptr;

    struct Sample
    {
        U32 viewerFrame = 0;
        U32 flatSources = 0;
        U32 groupSources = 0;
        U32 paletteSources = 0;
        U32 packets = 0;
        U32 skinnedRedPackets = 0;
        U32 gpuSkinPackets = 0;
        U32 depthEligiblePackets = 0;
        U32 emittedIndices = 0;
        U32 waterPassMask = 0;
        U64 gpuPoseRevision = 0;
        bool worldCenterValid = false;
        std::array<F32, 3> worldCenter{};
        const LLSpatialGroup* group = nullptr;
        const LLDrawInfo* hiddenSource = nullptr;
        const LLDrawInfo* paletteSource = nullptr;
    } sample;
};

FiredodoRiggedAlphaHighlightProof* firedodoExchangeRiggedAlphaHighlightProofForTest(
    FiredodoRiggedAlphaHighlightProof* proof) noexcept;

#endif
