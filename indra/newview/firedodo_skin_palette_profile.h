#ifndef FIREDODO_SKIN_PALETTE_PROFILE_H
#define FIREDODO_SKIN_PALETTE_PROFILE_H

#include "stdtypes.h"

struct FiredodoSkinPaletteRequests
{
    U32 calls = 0;
    U32 sameFrameHits = 0;
    U32 poseReuses = 0;
    U32 rebuilds = 0;
    U32 rebuiltJoints = 0;
};

struct FiredodoSkinPalettePacks
{
    U32 palettes = 0;
    U32 joints = 0;
    U64 elapsedNs = 0;
};

struct FiredodoSkinPaletteProfile
{
    FiredodoSkinPaletteRequests canonicalRequests;
    FiredodoSkinPaletteRequests packedRequests;
    FiredodoSkinPalettePacks eagerPacks;
    FiredodoSkinPalettePacks requestedPacks;
};

// Scope to one synchronous application/fixture invocation; restores the caller's previous probe.
FiredodoSkinPaletteProfile* firedodoExchangeSkinPaletteProfileForTest(FiredodoSkinPaletteProfile* profile) noexcept;

#endif
