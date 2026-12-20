// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <cstdint>
#include <cstddef>
#include <string>

namespace firedodo_native
{
// One-shot diagnostic boundaries only. Consumed errors remain latched and
// prohibit native submission; checking never turns an invalid capture valid.
class GLCaptureErrors
{
    bool mEnabled=false, mDrainLimit=false;
    std::uint32_t mFirst=0;
    std::size_t mCount=0;
    std::string mStage, mOperation;
public:
    explicit GLCaptureErrors(bool enabled):mEnabled(enabled) {}
    template<class GetError>
    bool checkpoint(const char* stage,const char* operation,GetError getError)
    {
        if(!mEnabled) return true;
        for(unsigned i=0;i<32;++i) {
            const auto error=static_cast<std::uint32_t>(getError());
            if(!error) return !failed();
            if(!mFirst) { mFirst=error; mStage=stage; mOperation=operation; }
            ++mCount;
        }
        mDrainLimit=true; return false;
    }
    bool enabled() const { return mEnabled; }
    bool failed() const { return mFirst!=0 || mDrainLimit; }
    bool drainLimit() const { return mDrainLimit; }
    std::uint32_t first() const { return mFirst; }
    std::size_t count() const { return mCount; }
    const std::string& stage() const { return mStage; }
    const std::string& operation() const { return mOperation; }
};
}
