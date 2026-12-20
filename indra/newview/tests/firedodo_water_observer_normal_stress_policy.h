// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <string>
namespace firedodo_native_test {
inline unsigned observerNormalStressPolicy=0;
inline bool observerNormalStressTransform(std::string& shader,bool refraction,bool buffered) {
    if(!refraction || !buffered)return true;
    const std::string normal="    output.normal=float4(n.xy/f+.5,0,.34);";
    const std::string early="#ifdef WATER_REFRACTION\n[earlydepthstencil]\n#endif\n";
    const std::string before="#ifndef WATER_REFRACTION\n"+normal+"\n#endif\n";
    const std::string after="#ifdef WATER_REFRACTION\n"+normal+"\n#endif\n";
    const auto beforeAt=shader.find(before),afterAt=shader.find(after);
    if(beforeAt==std::string::npos || afterAt==std::string::npos || beforeAt>=afterAt || observerNormalStressPolicy>3)return false;
    if(observerNormalStressPolicy==3)return true; // Integrated candidate, no test rewrite.
    // Restore the exact pre-fix source order for three independent controls.
    shader.erase(afterAt,after.size());shader.replace(beforeAt,before.size(),normal);
    if(!observerNormalStressPolicy)return true;
    const auto at=shader.find(normal),flag=shader.find(early);
    if(at==std::string::npos || flag==std::string::npos || shader.find(normal,at+normal.size())!=std::string::npos)return false;
    if(observerNormalStressPolicy==1)shader.erase(flag,early.size()); // Compile/GPU control only, NOT deployable ownership policy.
    else if(observerNormalStressPolicy==2)shader.replace(at,normal.size(),
        "    precise float2 normalAuditQuotient=n.xy/f; output.normal=float4(normalAuditQuotient+.5,0,.34);");
    else return false;
    return true;
}
}
#define FIREDODO_WATER_FRAME_TEST_SOURCE_TRANSFORM firedodo_native_test::observerNormalStressTransform
