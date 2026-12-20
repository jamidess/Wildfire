// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "stdtypes.h"

class LLDrawInfo;
class LLMatrix4a;

struct FiredodoMorphRiggedMaskPaletteProof
{
    using Observe = void (*)(void*, const LLDrawInfo&, const LLMatrix4a*, U32, bool, bool) noexcept;
    Observe observe = nullptr;
    void* context = nullptr;
    bool suppress = false;
};

FiredodoMorphRiggedMaskPaletteProof* firedodoExchangeMorphRiggedMaskPaletteProofForTest(
    FiredodoMorphRiggedMaskPaletteProof* proof) noexcept;
