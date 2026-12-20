// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_AVATAR_REZ_THRESHOLD_PROBE_H
#define FIREDODO_AVATAR_REZ_THRESHOLD_PROBE_H

#include "stdtypes.h"

struct FiredodoAvatarRezThresholdProbe
{
    struct QueryCounts
    {
        U32 full = 0;
        U32 threshold = 0;
    };

    U32 viewerFrame = 0;
    bool w66Enabled = false;
    QueryCounts roster;
    QueryCounts policy;
};

FiredodoAvatarRezThresholdProbe* firedodoExchangeAvatarRezThresholdProbeForTest(
    FiredodoAvatarRezThresholdProbe* probe) noexcept;

#endif
