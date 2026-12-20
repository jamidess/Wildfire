// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_impostor_simple_attachment_proof.h"
#include "firedodo_impostor_other_prim_depth_policy.h"
#include <cstdint>
#include <utility>

namespace firedodo_impostor_viewer_detail
{
// The explicit per-face prim packet requires either the viewport-snapped
// source or the mirrored depth-only source proved for the same owned materials.
// Existing shared-texture prim and mesh sources retain their prior raster gate.
inline bool impostorExplicitSelfPerFacePrimRasterAllowed(bool perFacePrim,bool capability,
    bool self,bool currentClaim,std::uint32_t sourceRasterMode)
{
    return !perFacePrim || (capability && self && currentClaim &&
        (sourceRasterMode==1u || sourceRasterMode==3u));
}
// Source preflight, bounds, and capture must use the same claimed request.
// The bridge owns frame/lifetime authorization; the proof still owns every
// actual root, family, physical draw, face, and indexed selector decision.
template<class Bridge>
bool buildImpostorSourceAttachmentProof(LLVOAvatar& avatar,Bridge& bridge,SimpleAttachmentSetProof& output)
{
    const bool otherMixed=bridge.nativeImpostorWorldMixedSourceAllowed(avatar.getID(),&avatar);
    const bool selfMixed=bridge.nativeImpostorSelfMixedSourceAllowed(avatar.getID(),&avatar);
    const bool selfIndexed=avatar.isSelf() && bridge.nativeImpostorSelfSceneSourceActive(avatar.getID(),&avatar);
    const bool otherIndexed=!avatar.isSelf() && bridge.nativeImpostorWorldIndexedSourceAllowed(avatar.getID(),&avatar);
    const bool selfPerFacePrims=avatar.isSelf() && bridge.nativeImpostorSelfPerFacePrimSourceAllowed(avatar.getID(),&avatar);
    const bool otherPerFacePrims=!avatar.isSelf() && bridge.nativeImpostorWorldPerFacePrimSourceAllowed(avatar.getID(),&avatar);
    const bool otherMaskPerFacePrims=!avatar.isSelf() && bridge.nativeImpostorWorldMaskPerFacePrimSourceAllowed(avatar.getID(),&avatar);
    SimpleAttachmentSetProof candidate;
    if(!candidate.build(avatar,otherMixed,selfMixed,selfIndexed,otherIndexed,selfPerFacePrims,otherPerFacePrims,otherMaskPerFacePrims)) {
        output={};
        return false;
    }
    output=std::move(candidate);
    return true;
}
}
