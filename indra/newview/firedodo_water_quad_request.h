// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <cmath>

namespace firedodo_native {
// Session-only request scheduling, NOT an acceptance or rendering policy.
// The actual production viewport must match the requested parity and be
// unchanged for one second. Legacy callers still request odd height by default.
class WaterQuadRequestGate {
    bool mArmed=false,mConsumed=false,mTracking=false;
    unsigned mWidth=0,mHeight=0;
    bool mRequiredOdd=true;
    double mSince=0;
public:
    struct Result { bool newlyArmed=false,ready=false; };
    Result poll(bool armed,bool eligible,unsigned width,unsigned height,double now,bool requiredOdd=true) {
        if(!armed) { *this={}; return {}; }
        Result result{!mArmed,false}; mArmed=true;
        if(mConsumed)return result;
        if(!eligible || !width || !height || width>4096 || height>4096 ||
           !std::isfinite(now) || now<0) { mTracking=false; return result; }
        if(!mTracking || width!=mWidth || height!=mHeight || now<mSince || requiredOdd!=mRequiredOdd) {
            mTracking=true; mWidth=width; mHeight=height; mSince=now; mRequiredOdd=requiredOdd;
            return result;
        }
        if(((height&1u)!=0)==requiredOdd && now-mSince>=1.0) { mConsumed=true; result.ready=true; }
        return result;
    }
};
}
