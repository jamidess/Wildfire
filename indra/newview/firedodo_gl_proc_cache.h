// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <array>
#include <cstdint>
#include <limits>

// Render-thread-owned WGL entry points. Native handle plus lifecycle revision
// prevent reuse across switches/recreation, including recycled native handles.
// Cache only a complete validated bundle; failed lookups remain retryable.
template<typename Proc, unsigned Count>
class FiredodoGLProcCache
{
public:
    using Procedures = std::array<Proc, Count>;
    enum class Result { Cached, Loaded, Invalid };
    static bool validAddress(Proc proc)
    {
        const auto address = reinterpret_cast<std::uintptr_t>(proc);
        // WGL drivers may report failure as NULL, 1, 2, 3 or -1.
        return address > 3 && address != (std::numeric_limits<std::uintptr_t>::max)();
    }
    template<typename Read>
    Result get(const void* context, std::uint64_t revision, Read read, Procedures& output)
    {
        output = {};
        if (!context) { mValid = false; return Result::Invalid; }
        if (mValid && context == mContext && revision == mRevision)
        {
            output = mProcedures;
            return Result::Cached;
        }
        mValid = false;
        Procedures candidate{};
        read(candidate);
        for (const auto proc : candidate)
            if (!validAddress(proc)) return Result::Invalid;
        mProcedures = candidate;
        mContext = context;
        mRevision = revision;
        mValid = true;
        output = candidate;
        return Result::Loaded;
    }
private:
    bool mValid = false;
    const void* mContext = nullptr;
    std::uint64_t mRevision = 0;
    Procedures mProcedures{};
};
