// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_native_regression_compare.h"
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace regression_compare_test
{
using namespace firedodo_native;
static unsigned checks=0;
static void require(bool condition,const char* label) { ++checks; if(!condition) throw std::runtime_error(label); }
struct Pixels
{
    struct Extent { unsigned width=0,height=0; } extent;
    std::array<std::vector<float>,3> colors;
    std::vector<float> depth;
};
static Pixels fixture(unsigned width=2,unsigned height=2)
{
    Pixels result; result.extent={width,height}; const auto count=std::size_t(width)*height;
    for(auto& plane:result.colors) plane.assign(count*4,.25f);
    result.depth.assign(count,.5f);
    for(std::size_t at=0;at<count;++at) result.colors[0][at*4+3]=at%2?0.f:1.f;
    return result;
}
static void unchanged()
{
    const auto input=fixture(); const auto same=compareNativeRegressionSource(input,input);
    require(same.valid&&same.passed&&same.diagnostic.empty()&&same.pixels==4&&!same.coverageMismatches&&
        same.colorMismatchPixels==std::array<std::size_t,3>{}&&same.colorMaxError==std::array<double,3>{}&&
        !same.depthMismatchPixels&&same.depthMaxSteps==0,"unchanged exact independent observations have complete zero-error evidence");
    auto changed=input; changed.colors[0][7]=-0.f;
    require(compareNativeRegressionSource(input,changed).passed,"signed zero is the same absent coverage, without bitwise-image assumptions");
    changed=input; changed.colors[0][7]=std::numeric_limits<float>::denorm_min();
    const auto coverage=compareNativeRegressionSource(input,changed);
    require(coverage.valid&&!coverage.passed&&coverage.coverageMismatches==1&&!coverage.colorMismatchPixels[0]&&
        !coverage.depthMismatchPixels&&!coverage.diagnostic.empty(),"sub-bound zero/nonzero coverage disagreement is reported independently");
    changed=input; changed.colors[0][3]=.999f;
    require(compareNativeRegressionSource(input,changed).passed,"two nonzero alpha samples retain the original material bound");
    const auto maximum=fixture(512,512); const auto full=compareNativeRegressionSource(maximum,maximum);
    require(full.valid&&full.passed&&full.pixels==std::size_t(512)*512,"inclusive maximum extent compares every sample without truncation");
}
static void material()
{
    const auto input=fixture();
    for(unsigned plane=0;plane<3;++plane) for(unsigned lane=0;lane<4;++lane) {
        auto changed=input; changed.colors[plane][8+lane]+=(plane==2?.00012f:.0082f);
        const auto result=compareNativeRegressionSource(input,changed);
        auto expected=std::array<std::size_t,3>{}; expected[plane]=1;
        require(result.valid&&!result.passed&&result.colorMismatchPixels==expected&&result.colorMaxError[plane]>0&&
            !result.coverageMismatches&&!result.depthMismatchPixels&&!result.diagnostic.empty(),
            "each individual RGBA channel in each independent plane has a decisive original-bound control");
    }
    auto changed=input; changed.colors[0][4]+=.1f; changed.colors[0][5]+=.2f; changed.colors[0][12]+=.3f;
    const auto background=compareNativeRegressionSource(input,changed);
    require(background.valid&&!background.passed&&background.colorMismatchPixels[0]==2&&!background.coverageMismatches,
        "all background pixels are compared and multiple bad channels count once per pixel");
    for(unsigned plane=0;plane<3;++plane) {
        auto baseline=input; baseline.colors[plane][0]=0; changed=baseline;
        const float bound=plane==2?.00006f:.0041f;
        changed.colors[plane][0]=std::nextafter(bound,0.f);
        require(compareNativeRegressionSource(baseline,changed).passed,"material value immediately below the original bound passes");
        changed.colors[plane][0]=bound;
        require(!compareNativeRegressionSource(baseline,changed).passed,"material value exactly at the original >= bound fails");
    }
    auto extreme=input; changed=input; extreme.colors[0][0]=-(std::numeric_limits<float>::max)();
    changed.colors[0][0]=(std::numeric_limits<float>::max)();
    const auto huge=compareNativeRegressionSource(extreme,changed);
    require(huge.valid&&!huge.passed&&huge.colorMismatchPixels[0]==1&&std::isfinite(huge.colorMaxError[0]),
        "finite extreme inputs remain valid numeric mismatches with finite double diagnostic maxima");
}
static void depth()
{
    const auto input=fixture();
    for(unsigned pixel=0;pixel<4;++pixel) {
        auto changed=input; changed.depth[pixel]+=.01f;
        const auto result=compareNativeRegressionSource(input,changed);
        require(result.valid&&!result.passed&&result.depthMismatchPixels==1&&result.depthMaxSteps>2&&
            result.colorMismatchPixels==std::array<std::size_t,3>{}&&!result.coverageMismatches,
            "every depth sample is compared, including zero-coverage source background");
    }
    auto baseline=input; baseline.depth[0]=0; auto changed=baseline; const float twoSteps=2.f/16777215.f;
    changed.depth[0]=twoSteps; const auto exact=compareNativeRegressionSource(baseline,changed);
    require(exact.valid&&exact.passed&&!exact.depthMismatchPixels&&std::fabs(exact.depthMaxSteps-2.0)<.000001,
        "original float representation of exactly two D24 steps passes without a wider allowance");
    changed.depth[0]=std::nextafter(twoSteps,1.f);
    require(!compareNativeRegressionSource(baseline,changed).passed,"next float above the original D24 bound fails");
    changed.depth[0]=std::nextafter(twoSteps,0.f);
    require(compareNativeRegressionSource(baseline,changed).passed,"next float below the original D24 bound passes");
    changed=baseline; changed.depth[0]=.01f; changed.colors[0][0]+=.1f; changed.colors[1][0]+=.1f;
    changed.colors[2][0]+=.01f; changed.colors[0][7]=1;
    const auto aggregate=compareNativeRegressionSource(baseline,changed);
    require(aggregate.valid&&!aggregate.passed&&aggregate.pixels==4&&aggregate.coverageMismatches==1&&
        aggregate.colorMismatchPixels==std::array<std::size_t,3>{{2,1,1}}&&aggregate.depthMismatchPixels==1,
        "all independent failures accumulate in one report without an early numeric return");
}
static void invalid()
{
    const auto input=fixture();
    const auto reject=[&](const Pixels& gl,const Pixels& native) {
        const auto result=compareNativeRegressionSource(gl,native);
        require(!result.valid&&!result.passed&&!result.diagnostic.empty()&&!result.pixels&&!result.coverageMismatches&&
            result.colorMismatchPixels==std::array<std::size_t,3>{}&&!result.depthMismatchPixels,
            "invalid source input supplies a reason and no partial comparison or passing status");
    };
    for(unsigned mode=0;mode<4;++mode) {
        auto changed=input;
        if(mode==0) changed.extent.width=0;
        else if(mode==1) changed.extent.height=0;
        else if(mode==2) changed.extent.width=513;
        else changed.extent.height=(std::numeric_limits<unsigned>::max)();
        reject(changed,input); reject(input,changed);
    }
    const auto transpose=fixture(1,4); reject(input,transpose); reject(transpose,input);
    for(unsigned plane=0;plane<4;++plane) for(unsigned extra=0;extra<2;++extra) {
        auto changed=input; auto& values=plane<3?changed.colors[plane]:changed.depth;
        if(extra) values.push_back(0); else values.pop_back();
        reject(changed,input); reject(input,changed);
    }
    for(unsigned plane=0;plane<4;++plane) for(float value:{std::numeric_limits<float>::infinity(),
        -std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}) {
        auto changed=input; auto& values=plane<3?changed.colors[plane]:changed.depth; values.back()=value;
        reject(changed,input); reject(input,changed);
    }
    require(compareNativeRegressionSource(input,input).passed,"rejected input never mutates later independent observations");
}
}

int main()
{
    namespace test=regression_compare_test;
    try {
        test::unchanged(); test::material(); test::depth(); test::invalid();
        std::cout<<"[PASS] Native regression source comparison CPU checks="<<test::checks
            <<" devices=0 GLContexts=0 imageFiltering=0 sampleExclusions=0 originalMaterialBounds=.0041/.00006 originalD24Steps=2\n";
        return 0;
    } catch(const std::exception& error) {
        std::cerr<<"[FAIL] Native regression source comparison: "<<error.what()<<'\n'; return 1;
    }
}
