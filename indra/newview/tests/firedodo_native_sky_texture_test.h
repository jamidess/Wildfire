// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_sky_texture.h"
static void testNativeSkyTexture()
{
    using namespace firedodo_native;
    SkyTextureSnapshot s;
    require(s.validate()==SkyTextureCheck::InvalidIdentity,"sky texture identity required");
    s.resource=4; s.revision=7;
    require(s.validate()==SkyTextureCheck::Missing,"missing sky pixels not ready");
    s.mips={{4,2,std::vector<std::uint8_t>(32,127)}};
    require(s.validate()==SkyTextureCheck::Ready,"base-only nonmip sky texture");
    const auto revision=skyTextureContentRevision(s);
    auto sameRevision=s;
    require(revision && skyTextureContentRevision(sameRevision)==revision,
        "sky texture content revision is stable for identical captures");
    sameRevision.mips[0].bytes[0]^=1;
    require(skyTextureContentRevision(sameRevision)!=revision,
        "sky texture content revision detects pixel changes");
    sameRevision=s; sameRevision.filter=SkyTextureFilter::Point;
    require(skyTextureContentRevision(sameRevision)!=revision,
        "sky texture content revision detects sampler interpretation changes");
    auto owned=s; s.mips[0].bytes[0]=0;
    require(owned.mips[0].bytes[0]==127,"sky texture snapshot owns pixels");
    s.filter=SkyTextureFilter::Trilinear;
    require(s.validate()==SkyTextureCheck::InvalidData,"trilinear needs full chain");
    s.lastMip=0;
    require(s.validate()==SkyTextureCheck::Ready,"explicit base-only trilinear limit");
    s.lastMip=1;
    require(s.validate()==SkyTextureCheck::InvalidData,"explicit limit cannot excuse missing mip");
    s.lastMip=14;
    require(s.validate()==SkyTextureCheck::InvalidData,"invalid explicit mip range");
    s.lastMip.reset();
    s.mips.push_back({2,1,std::vector<std::uint8_t>(8)});
    s.mips.push_back({1,1,std::vector<std::uint8_t>(4)});
    require(s.validate()==SkyTextureCheck::Ready,"non-square full mip chain");
    s.mips.push_back(s.mips.back());
    require(s.validate()==SkyTextureCheck::InvalidData,"reject duplicate terminal mip");
    s.mips.pop_back(); s.mips[1].width=3;
    require(s.validate()==SkyTextureCheck::InvalidData,"reject mismatched mip extent");
    s=owned; s.mips[0].bytes.pop_back();
    require(s.validate()==SkyTextureCheck::InvalidData,"reject truncated pixels");
    s=owned; s.mips[0].width=8193;
    require(s.validate()==SkyTextureCheck::Limit,"reject oversized texture before allocation");
    s=owned; s.format=SkyTextureFormat::LinearRGBA32F;
    s.mips={{1,1,std::vector<std::uint8_t>(16)}};
    require(s.validate()==SkyTextureCheck::Ready,"finite HDR content");
    const float bad=std::numeric_limits<float>::infinity();
    std::memcpy(s.mips[0].bytes.data(),&bad,4);
    require(s.validate()==SkyTextureCheck::InvalidData,"reject nonfinite HDR");
    s=owned; s.role=static_cast<SkyTextureRole>(99);
    require(s.validate()==SkyTextureCheck::Unsupported,"unknown semantic rejected");
    s=owned; s.u=static_cast<SkyTextureWrap>(99);
    require(s.validate()==SkyTextureCheck::Unsupported,"unknown sampler rejected");
    std::cout<<"[PASS] Native sky textures: owned content, formats, mip chains, sampler and size validation"<<std::endl;
}
