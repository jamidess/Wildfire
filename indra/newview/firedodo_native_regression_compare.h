// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <sstream>
#include <string>

namespace firedodo_native
{
// Portable diagnostic comparison, with no renderer, graphics API or image
// dependencies. Both observations must belong to the same source identity
// and use the same bottom-first row order; the caller establishes provenance.
// No sample is filtered, masked, aligned, resampled or used as a render input.
struct NativeRegressionSourceComparison
{
    bool valid=false;
    bool passed=false;
    std::string diagnostic;
    std::size_t pixels=0;
    std::size_t coverageMismatches=0;
    std::array<std::size_t,3> colorMismatchPixels{};
    std::array<double,3> colorMaxError{};
    std::size_t depthMismatchPixels=0;
    double depthMaxSteps=0;
};

template<class Pixels>
NativeRegressionSourceComparison compareNativeRegressionSource(const Pixels& gl,const Pixels& native)
{
    NativeRegressionSourceComparison result;
    const auto shape=[&](const Pixels& input,const char* label) {
        const auto width=static_cast<std::uint64_t>(input.extent.width);
        const auto height=static_cast<std::uint64_t>(input.extent.height);
        if(!width || !height || width>512 || height>512) {
            result.diagnostic=std::string(label)+"-extent-outside-1..512"; return false;
        }
        const auto count=static_cast<std::size_t>(width*height);
        if(input.depth.size()!=count) {
            result.diagnostic=std::string(label)+"-depth-count-mismatch"; return false;
        }
        for(const auto& plane:input.colors) if(plane.size()!=count*4) {
            result.diagnostic=std::string(label)+"-rgba-count-mismatch"; return false;
        }
        return true;
    };
    if(!shape(gl,"gl-source") || !shape(native,"native-source")) return result;
    if(gl.extent.width!=native.extent.width || gl.extent.height!=native.extent.height) {
        result.diagnostic="source-extent-mismatch"; return result;
    }
    const auto finite=[&](const Pixels& input,const char* label) {
        for(const auto value:input.depth) if(!std::isfinite(value)) {
            result.diagnostic=std::string(label)+"-nonfinite-depth"; return false;
        }
        for(const auto& plane:input.colors) for(const auto value:plane) if(!std::isfinite(value)) {
            result.diagnostic=std::string(label)+"-nonfinite-rgba"; return false;
        }
        return true;
    };
    if(!finite(gl,"gl-source") || !finite(native,"native-source")) return result;
    result.valid=true;
    result.pixels=static_cast<std::size_t>(gl.extent.width)*gl.extent.height;
    constexpr std::array<float,3> colorBounds{{.0041f,.0041f,.00006f}};
    constexpr float depthBound=2.f/16777215.f;
    for(std::size_t at=0;at<result.pixels;++at) {
        // Source alpha is a binary coverage witness. An arbitrarily small
        // zero/nonzero change remains visible even below the color bound.
        result.coverageMismatches+=(gl.colors[0][at*4+3]==0)!=(native.colors[0][at*4+3]==0);
        for(std::size_t plane=0;plane<3;++plane) {
            bool mismatched=false;
            for(std::size_t lane=0;lane<4;++lane) {
                const float a=gl.colors[plane][at*4+lane],b=native.colors[plane][at*4+lane];
                // Keep the original compareAtlas float expression and >=
                // operator. Double maxima avoid overflow in diagnostic output
                // for finite but extreme inputs; they do not alter the gate.
                mismatched|=std::fabs(a-b)>=colorBounds[plane];
                result.colorMaxError[plane]=(std::max)(result.colorMaxError[plane],std::fabs(double(a)-double(b)));
            }
            result.colorMismatchPixels[plane]+=mismatched;
        }
        const float a=gl.depth[at],b=native.depth[at];
        // Exactly the existing <= two representable D24 steps contract,
        // including its float representation at the boundary.
        result.depthMismatchPixels+=std::fabs(a-b)>depthBound;
        result.depthMaxSteps=(std::max)(result.depthMaxSteps,std::fabs(double(a)-double(b))*16777215.0);
    }
    result.passed=!result.coverageMismatches && !result.depthMismatchPixels &&
        std::all_of(result.colorMismatchPixels.begin(),result.colorMismatchPixels.end(),[](std::size_t count){return count==0;});
    if(!result.passed) {
        std::ostringstream diagnostic;
        diagnostic<<"source-parity-mismatch coverage="<<result.coverageMismatches
            <<" diffuse="<<result.colorMismatchPixels[0]<<" specular="<<result.colorMismatchPixels[1]
            <<" normal="<<result.colorMismatchPixels[2]<<" depth="<<result.depthMismatchPixels;
        result.diagnostic=diagnostic.str();
    }
    return result;
}
}
