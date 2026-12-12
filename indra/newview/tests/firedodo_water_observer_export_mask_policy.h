#pragma once
#include "../firedodo_water_observer_compile_control.h"
namespace firedodo_native_test {
// Partial masks are compile-only. Runtime exposes only the nonpublishing zero control.
inline bool observerExportMaskSource(std::string& source,unsigned mask) {
    return firedodo_native::waterObserverValueMaskSource(source,mask);
}
}
