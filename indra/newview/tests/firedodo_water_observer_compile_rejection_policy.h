// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <string>
namespace firedodo_native_test {
inline bool observerCompileControlReject=false;
inline bool observerRowCompileControlReject=false;
inline bool observerCompileControlRejectionSource(std::string& shader,bool refraction,bool buffered) {
    const bool row=shader.find("[flatten] if(true && packet.owner.z==1u")!=std::string::npos;
    if(!(observerCompileControlReject || (observerRowCompileControlReject && row)) || !refraction || !buffered ||
        shader.find("uint2 stagePixel=")==std::string::npos ||
        shader.find("waterStageRecords[stageSlot].reference=refractionReference;")==std::string::npos)return true;
    // Offline-only artificial color drift tests the ORIGINAL rejection branch.
    // Dead/zero-export controls are left untouched.
    const std::string marker="return output;";
    const auto at=shader.rfind(marker),ps=shader.find("PSOut ps(VSOut input");
    if(at==std::string::npos || ps==std::string::npos || at<ps)return false;
    shader.insert(at,"output.diffuse.r+=.01;\n");return true;
}
}
#define FIREDODO_WATER_FRAME_TEST_SOURCE_TRANSFORM firedodo_native_test::observerCompileControlRejectionSource
