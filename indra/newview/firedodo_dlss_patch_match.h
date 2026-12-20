// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <array>
#include <cmath>
#include <limits>

namespace firedodo_dlss
{
constexpr int patchSize=48, patchRadius=4, patchSearch=12;
using ImagePatch=std::array<float,patchSize*patchSize>;
struct PatchMatch
{
    int dx=0,dy=0;
    float mse=0,variance=0,ambiguity=0;
    bool usable=false;
};
// Match current central 9x9 against previous image: displacement is PREVIOUS
// minus CURRENT in input pixels. Integer translation only, not optical flow.
inline PatchMatch matchPatch(const ImagePatch& previous,const ImagePatch& current)
{
    PatchMatch result;
    for(unsigned i=0;i<current.size();++i)
        if(!std::isfinite(current[i]) || !std::isfinite(previous[i])) return result;
    constexpr int center=patchSize/2, samples=81, span=patchSearch*2+1;
    double sum=0,square=0;
    for(int y=-patchRadius;y<=patchRadius;++y) for(int x=-patchRadius;x<=patchRadius;++x)
    {
        const double v=current[(center+y)*patchSize+center+x]; sum+=v; square+=v*v;
    }
    result.variance=static_cast<float>(square/samples-(sum/samples)*(sum/samples));
    if(result.variance<1e-5f) return result;
    std::array<float,span*span> scores{};
    float best=std::numeric_limits<float>::infinity();
    for(int dy=-patchSearch;dy<=patchSearch;++dy) for(int dx=-patchSearch;dx<=patchSearch;++dx)
    {
        double error=0;
        for(int y=-patchRadius;y<=patchRadius;++y) for(int x=-patchRadius;x<=patchRadius;++x)
        {
            const double d=current[(center+y)*patchSize+center+x]
                -previous[(center+y+dy)*patchSize+center+x+dx]; error+=d*d;
        }
        const float score=static_cast<float>(error/samples);
        scores[(dy+patchSearch)*span+dx+patchSearch]=score;
        if(score<best) { best=score; result.dx=dx; result.dy=dy; }
    }
    float alternative=std::numeric_limits<float>::infinity();
    for(int dy=-patchSearch;dy<=patchSearch;++dy) for(int dx=-patchSearch;dx<=patchSearch;++dx)
        if(std::abs(dx-result.dx)>1 || std::abs(dy-result.dy)>1)
            alternative=std::fmin(alternative,scores[(dy+patchSearch)*span+dx+patchSearch]);
    result.mse=best; result.ambiguity=(alternative-best)/result.variance;
    result.usable=std::abs(result.dx)<patchSearch && std::abs(result.dy)<patchSearch
        && best/result.variance<.2f && result.ambiguity>.05f;
    return result;
}
}
