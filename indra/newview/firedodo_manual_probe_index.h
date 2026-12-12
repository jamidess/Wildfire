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
