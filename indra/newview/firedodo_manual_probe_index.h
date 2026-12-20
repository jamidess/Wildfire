// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef LL_FIREDODO_MANUAL_PROBE_INDEX_H
#define LL_FIREDODO_MANUAL_PROBE_INDEX_H

#include "stdtypes.h"

#include <map>

class LLViewerObject;

namespace firedodo_manual_probe
{
using SlotMap = std::map<S32, LLViewerObject*>;

// Live candidates in gObjectList slot order, for synchronous viewer-thread reads.
const SlotMap& currentSlots() noexcept;
}

#endif
