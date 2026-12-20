// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <cstdint>

// Native context handles can be reused. Advance before every make-current or
// destruction operation on this thread, including failed operations. Consumers
// must also compare the actual current context. Background threads stay isolated.
namespace llgl_context
{
inline std::uint64_t& revisionStorage()
{
    static thread_local std::uint64_t value = 1;
    return value;
}
inline std::uint64_t revision() { return revisionStorage(); }
inline void invalidate() { ++revisionStorage(); }
}
