// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

// Only proven, standalone scalar int/bool uniforms may be ignored. Samplers,
// arrays and unknown locations remain conservative invalidations. Populate
// metadata from linked-program reflection, never from names or assigned values.
class LLSamplerRevision
{
public:
    std::uint64_t value() const { return mRevision; }
    void reset() { ++mRevision; mNonSamplers.clear(); }
    void registerNonSampler(int location)
    {
        if (location >= 0 && std::find(mNonSamplers.begin(),mNonSamplers.end(),location) == mNonSamplers.end())
            mNonSamplers.push_back(location);
    }
    void write(int location, unsigned count = 1)
    {
        if (count != 1 || std::find(mNonSamplers.begin(),mNonSamplers.end(),location) == mNonSamplers.end())
            ++mRevision;
    }
private:
    std::uint64_t mRevision = 0;
    std::vector<int> mNonSamplers;
};
